// Stage 27, part 1: crash diagnostics. See the header comment in crash.h for details.
// Three things, in order:
//   1. install SetUnhandledExceptionFilter (unhandled exceptions on every thread in the process land here);
//   2. the filter writes two things: `crash-<time>-<pid>.txt` (human-readable) and a same-named `.dmp` (MiniDumpWriteDump, MiniDumpNormal: thread stacks + module list + register context);
//   3. leave `pending.txt` pointing at this report; the next startup reads it and shows one line, and `crash_ack()` renames it to `seen.txt`.
// Why so careful: the filter runs on a thread whose stack may already be corrupt, where every allocation and every file IO can blow up again. So:
//   - all buffers are static, no std::string / malloc;
//   - InterlockedExchange guards re-entry (a second thread is let through);
//   - MiniDumpWriteDump is called directly and returns 0 on failure instead of throwing (see below: this GCC/MinGW x64 toolchain does not support C++ __try/__except, so there is no SEH fallback).
// 阶段27 第一片：崩溃诊断。细节见 crash.h 的头注释。
// 三件事，按顺序：
// 1. 装 SetUnhandledExceptionFilter（进程内所有线程的未处理异常都会进来）；
// 2. 过滤器里写两份东西：`crash-<时间>-<pid>.txt`（人读）与同名 `.dmp`
// （MiniDumpWriteDump，MiniDumpNormal：线程栈 + 模块列表 + 寄存器上下文）；
// 3. 留一个 `pending.txt` 指向这次报告；下次启动读到它就给用户一行提示，
// `crash_ack()` 把它改名成 `seen.txt`。
// 为什么要这么小心：过滤器跑在**栈可能已经坏掉**的线程上，里面每一次分配、
// 每一次文件 IO 都可能再爆一次。所以：
// - 缓冲区全是 static，不用 std::string / malloc；
// - 用 InterlockedExchange 防重入（第二次进来的线程直接放行）；
// - MiniDumpWriteDump 直接调用、失败返回 0 而不是抛异常（下面有说明：
// 本工具链 GCC/MinGW x64 不支持 C++ 的 __try/__except，所以没有 SEH 兜底）。

#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <shellapi.h>
#include <dbghelp.h>
#include <psapi.h>
#include <stdarg.h>
#include <stddef.h>
#include <stdio.h>
#include <string.h>
#include "logsink.h"

#include "crash.h"

#define REPORT_CAP       16384
#define MAX_FRAMES       24

static volatile LONG g_in_filter = 0;
// Crash report directory (wide chars, for Win32).
// 崩溃报告目录（宽字符，给 Win32 用）
static WCHAR          g_dir_w[MAX_PATH];
// Path of the main executable module.
// 主模块路径
static WCHAR          g_exe_w[MAX_PATH];
static char           g_exe_utf8[MAX_PATH * 2];
static char           g_cmdline[1024];
static ULONGLONG      g_start_tick = 0;
static char           g_phase[512] = "启动（还没载入页面）";
static int            g_sym_ok = 0;

/* ---------------------------------------------------------------- 小工具 */

static void wide_to_utf8(const WCHAR *in, char *out, int cap)
{
    if(!out || cap <= 0) return;
    out[0] = '\0';
    if(!in) return;
    WideCharToMultiByte(CP_UTF8, 0, in, -1, out, cap, NULL, NULL);
    out[cap - 1] = '\0';
}

static void basename_of(const char *path, char *out, int cap)
{
    if(!out || cap <= 0) return;
    const char *base = path ? path : "";
    for(const char *p = base; *p; ++p)
        if(*p == '\\' || *p == '/') base = p + 1;
    int n = (int) strlen(base);
    if(n > cap - 1) n = cap - 1;
    memcpy(out, base, (size_t) n);
    out[n] = '\0';
}

// Narrow (UTF-8) to wide string. Needed when the filename contains non-ASCII.
// 窄串（UTF-8）→ 宽串。文件名里有中文时靠它。
static void utf8_to_wide(const char *in, WCHAR *out, int cap)
{
    if(!out || cap <= 0) return;
    out[0] = 0;
    if(!in) return;
    MultiByteToWideChar(CP_UTF8, 0, in, -1, out, cap);
    out[cap - 1] = 0;
}

// dir + "\\" + name, each truncated to MAX_PATH. Do not use swprintf: MinGW's wide printf interprets `%s` as a narrow string (MSVCRT semantics), so passing a wide string gets cut at the first byte -- the first version turned the path into "C\" this way.
// dir + "\\" + name，各自按 MAX_PATH 截断。
// 不用 swprintf：MinGW 的宽字符 printf 里 `%s` 按窄串解释（MSVCRT 语义），
// 传宽串进去会被截成第一个字节——第一版就是这么把路径变成 "C\" 的。
static void wpath_join(WCHAR *out, const WCHAR *dir, const WCHAR *name)
{
    if(!out) return;
    out[0] = 0;
    if(dir)
    {
        wcsncpy(out, dir, MAX_PATH - 1);
        out[MAX_PATH - 1] = 0;
    }
    size_t n = wcslen(out);
    if(n < MAX_PATH - 1)
    {
        out[n++] = L'\\';
        out[n]    = 0;
    }
    if(name) wcsncat(out, name, MAX_PATH - 1 - n);
    out[MAX_PATH - 1] = 0;
}

// Append a line to the report buffer; term is the current length, and overflow drops the rest (never writes past the end).
// 追加一行到报告缓冲；term 是当前长度，满了就丢掉后面的内容（不让它越界）。
static void app(char *buf, size_t cap, size_t *len, const char *fmt, ...)
{
    if(*len >= cap) return;
    va_list ap;
    va_start(ap, fmt);
    int n = vsnprintf(buf + *len, cap - *len, fmt, ap);
    va_end(ap);
    if(n < 0) return;
    *len += ((size_t) n < cap - *len) ? (size_t) n : (cap - *len);
    if(*len > cap - 1) *len = cap - 1;
}

static const char *exception_name(DWORD code)
{
    switch(code)
    {
    case 0xC0000005: return "ACCESS_VIOLATION（非法内存访问）";
    case 0xC000001D: return "ILLEGAL_INSTRUCTION（非法指令）";
    case 0xC0000025: return "NONCONTINUABLE_EXCEPTION";
    case 0xC00000FD: return "STACK_OVERFLOW（栈溢出）";
    case 0xC0000094: return "INT_DIVIDE_BY_ZERO（整数除零）";
    case 0xC0000095: return "INT_OVERFLOW（整数溢出）";
    case 0xC0000096: return "PRIV_INSTRUCTION（特权指令）";
    case 0xC0000409: return "STACK_BUFFER_OVERRUN / FAST_FAIL（快速失败）";
    case 0xC0000374: return "HEAP_CORRUPTION（堆损坏）";
    case 0x80000003: return "BREAKPOINT（断点）";
    case 0xE06D7363: return "MSVC C++ 异常（0xE06D7363）";
    case 0x40000015: return "FATAL_APP_EXIT（abort / exit 异常）";
    default:         return "未知代码";
    }
}

// Translate an absolute address into `module+offset`; fall back to the raw address when that fails.
// 把绝对地址翻成“模块名+偏移”；翻不出来就报裸地址。
static void resolve_addr(ULONG64 addr, char *out, int cap)
{
    out[0] = '\0';
    HMODULE mod = NULL;
    if(GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS |
                          GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                          (LPCWSTR)(ULONG_PTR) addr, &mod) && mod)
    {
        MODULEINFO mi;
        memset(&mi, 0, sizeof mi);
        if(GetModuleInformation(GetCurrentProcess(), mod, &mi, sizeof mi))
        {
            WCHAR path[MAX_PATH];
            if(GetModuleFileNameW(mod, path, MAX_PATH))
            {
                char utf8[MAX_PATH * 2];
                wide_to_utf8(path, utf8, (int) sizeof utf8);
                char base[260];
                basename_of(utf8, base, (int) sizeof base);
                snprintf(out, (size_t) cap, "%s+0x%llX", base,
                         (unsigned long long)(addr - (ULONG64)(ULONG_PTR) mi.lpBaseOfDll));
                return;
            }
        }
    }
    snprintf(out, (size_t) cap, "0x%llX（不属于任何已加载模块）", (unsigned long long) addr);
}

static BOOL ensure_dir(void)
{
    // %LOCALAPPDATA%\webglance\crash, CreateDirectory both levels, ignore ERROR_ALREADY_EXISTS.
    // %LOCALAPPDATA%\webglance\crash，两级都 CreateDirectory，已存在就忽略 ERROR_ALREADY_EXISTS
    WCHAR parent[MAX_PATH];
    wcsncpy(parent, g_dir_w, MAX_PATH - 1);
    parent[MAX_PATH - 1] = 0;
    WCHAR *slash = wcsrchr(parent, L'\\');
    if(slash)
    {
        *slash = 0;
        CreateDirectoryW(parent, NULL);
    }
    return CreateDirectoryW(g_dir_w, NULL) || GetLastError() == ERROR_ALREADY_EXISTS;
}

static BOOL write_bytes(const WCHAR *path, const void *data, DWORD size)
{
    HANDLE h = CreateFileW(path, GENERIC_WRITE, 0, NULL, CREATE_ALWAYS,
                           FILE_ATTRIBUTE_NORMAL, NULL);
    if(h == INVALID_HANDLE_VALUE) return FALSE;
    DWORD wrote = 0;
    BOOL  ok    = WriteFile(h, data, size, &wrote, NULL) && wrote == size;
    FlushFileBuffers(h);
    CloseHandle(h);
    return ok;
}

/* ---------------------------------------------------------------- 过滤器 */

static void write_report(EXCEPTION_POINTERS *ep, const char *stem, ULONGLONG dump_size)
{
    static char buf[REPORT_CAP];
    size_t len = 0;
    SYSTEMTIME st;
    GetLocalTime(&st);

    EXCEPTION_RECORD *er = ep ? ep->ExceptionRecord : NULL;
    CONTEXT          *ctx = ep ? ep->ContextRecord : NULL;
    DWORD code = er ? er->ExceptionCode : 0;

    app(buf, sizeof buf, &len,
        "webglance 崩溃报告\r\n"
        "====================================================================\r\n"
        "生成时间: %04d-%02d-%02d %02d:%02d:%02d.%03d\r\n"
        "进程: %s (pid %lu)\r\n"
        "命令行: %s\r\n",
        st.wYear, st.wMonth, st.wDay, st.wHour, st.wMinute, st.wSecond, st.wMilliseconds,
        g_exe_utf8, (unsigned long) GetCurrentProcessId(), g_cmdline);

    ULONGLONG uptime = g_start_tick ? (GetTickCount64() - g_start_tick) : 0;
    app(buf, sizeof buf, &len, "存活: %.2f 秒\r\n", (double) uptime / 1000.0);
    app(buf, sizeof buf, &len, "阶段: %s\r\n", g_phase);
    // Stage 28: the report keeps only the scene; history and context live in the log file -- write the path so users do not have to guess.
    // 阶段28：报告只留现场，历史和上下文在日志文件里——把路径写上，用户不用猜。
    app(buf, sizeof buf, &len, "日志文件: %s\r\n",
        log_sink_path()[0] ? log_sink_path() : "（本轮日志未落盘）");

    app(buf, sizeof buf, &len,
        "异常代码: 0x%08lX (%s)\r\n",
        (unsigned long) code, exception_name(code));

    // Main module base: the `+0x...` offsets in the report are converted back to link-time addresses with it; tooling in tools\crash_symbolize.ps1.
    // 主模块基址：报告里的 `+0x偏移` 要靠它换回链接期地址，工具见 tools\crash_symbolize.ps1
    {
        MODULEINFO mi;
        memset(&mi, 0, sizeof mi);
        if(GetModuleInformation(GetCurrentProcess(), GetModuleHandleW(NULL), &mi, sizeof mi))
            app(buf, sizeof buf, &len, "主模块基址: 0x%llX（0x%llX 字节）\r\n",
                (unsigned long long)(ULONG_PTR) mi.lpBaseOfDll,
                (unsigned long long) mi.SizeOfImage);
    }

    if(er && er->NumberParameters > 0)
    {
        ULONG64 a0 = (ULONG64) er->ExceptionInformation[0];
        ULONG64 a1 = er->NumberParameters > 1 ? (ULONG64) er->ExceptionInformation[1] : 0;
        if(code == 0xC0000005)
        {
            const char *what = a0 == 0 ? "读" : (a0 == 1 ? "写" : "执行");
            char        where[256];
            resolve_addr(a1, where, (int) sizeof where);
            app(buf, sizeof buf, &len, "故障: %s %s\r\n", what, where);
        } else
        {
            app(buf, sizeof buf, &len,
                "参数: [0]=0x%llX [1]=0x%llX\r\n",
                (unsigned long long) a0, (unsigned long long) a1);
        }
    }

    if(er)
    {
        char where[256];
        resolve_addr((ULONG64)(ULONG_PTR) er->ExceptionAddress, where, (int) sizeof where);
        app(buf, sizeof buf, &len, "异常地址: 0x%llX (%s)\r\n",
            (unsigned long long)(ULONG_PTR) er->ExceptionAddress, where);
    }

    app(buf, sizeof buf, &len, "线程: tid %lu（崩溃发生在这个线程上）\r\n",
        (unsigned long) GetCurrentThreadId());

    if(ctx)
    {
        app(buf, sizeof buf, &len,
            "寄存器:\r\n"
            "  RIP=0x%016llX  RSP=0x%016llX  RBP=0x%016llX\r\n"
            "  RAX=0x%016llX  RBX=0x%016llX  RCX=0x%016llX  RDX=0x%016llX\r\n"
            "  RSI=0x%016llX  RDI=0x%016llX  R8 =0x%016llX  R9 =0x%016llX\r\n"
            "  R10=0x%016llX  R11=0x%016llX  R12=0x%016llX  R13=0x%016llX\r\n"
            "  R14=0x%016llX  R15=0x%016llX  EFLAGS=0x%08lX\r\n",
            (unsigned long long) ctx->Rip, (unsigned long long) ctx->Rsp,
            (unsigned long long) ctx->Rbp, (unsigned long long) ctx->Rax,
            (unsigned long long) ctx->Rbx, (unsigned long long) ctx->Rcx,
            (unsigned long long) ctx->Rdx, (unsigned long long) ctx->Rsi,
            (unsigned long long) ctx->Rdi, (unsigned long long) ctx->R8,
            (unsigned long long) ctx->R9, (unsigned long long) ctx->R10,
            (unsigned long long) ctx->R11, (unsigned long long) ctx->R12,
            (unsigned long long) ctx->R13, (unsigned long long) ctx->R14,
            (unsigned long long) ctx->R15, (unsigned long) ctx->EFlags);
    }

    app(buf, sizeof buf, &len, "调用栈:\r\n");

    int frames = 0;
    if(ctx && g_sym_ok)
    {
        // StackWalk64 walks frames from the exception context using module unwind info (not frame pointers), so -O2 dropping frame pointers does not matter; on failure fall back to CaptureStackBackTrace.
        // StackWalk64 从异常上下文里逐帧展开，用的是模块的 unwind info（不是帧指针），
        // 所以 -O2 掉的帧指针也不影响；失败就退回到 CaptureStackBackTrace。
        CONTEXT walk_ctx = *ctx;
        STACKFRAME64 sf;
        memset(&sf, 0, sizeof sf);
        sf.AddrPC.Offset    = walk_ctx.Rip;
        sf.AddrPC.Mode      = AddrModeFlat;
        sf.AddrStack.Offset = walk_ctx.Rsp;
        sf.AddrStack.Mode   = AddrModeFlat;
        sf.AddrFrame.Offset = walk_ctx.Rbp;
        sf.AddrFrame.Mode   = AddrModeFlat;

        for(int i = 0; i < MAX_FRAMES; i++)
        {
            if(!StackWalk64(IMAGE_FILE_MACHINE_AMD64, GetCurrentProcess(), GetCurrentThread(),
                            &sf, &walk_ctx, NULL, SymFunctionTableAccess64,
                            SymGetModuleBase64, NULL))
                break;
            if(sf.AddrPC.Offset == 0) break;
            char where[256];
            resolve_addr(sf.AddrPC.Offset, where, (int) sizeof where);
            app(buf, sizeof buf, &len, "  #%02d 0x%016llX  %s\r\n", i,
                (unsigned long long) sf.AddrPC.Offset, where);
            frames++;
        }
    }

    if(frames == 0)
    {
        // Fallback: return addresses only, no symbols. The first frame is this function, skip it.
        // 退路：只拿返回地址，不带符号。第一个是本函数，跳过。
        void *stack[MAX_FRAMES + 2];
        USHORT n = CaptureStackBackTrace(2, MAX_FRAMES, stack, NULL);
        for(USHORT i = 0; i < n; i++)
        {
            char where[256];
            resolve_addr((ULONG64)(ULONG_PTR) stack[i], where, (int) sizeof where);
            app(buf, sizeof buf, &len, "  #%02d 0x%016llX  %s\r\n", (int) i,
                (unsigned long long)(ULONG_PTR) stack[i], where);
            frames++;
        }
        if(frames == 0) app(buf, sizeof buf, &len, "  （取不到——栈或 unwind 信息已损坏）\r\n");
    }

    char dump_name[MAX_PATH];
    snprintf(dump_name, sizeof dump_name, "%s.dmp", stem);
    app(buf, sizeof buf, &len, "\r\n内存转储: %s", dump_name);
    if(dump_size)
        app(buf, sizeof buf, &len, "（%llu 字节）\r\n", (unsigned long long) dump_size);
    else
        app(buf, sizeof buf, &len, "（写入失败或不支持）\r\n");

    app(buf, sizeof buf, &len,
        "\r\n怎么用这份报告：先看「阶段」——它是崩溃前最后一次写下的动作；\r\n"
        "再把调用栈里 `webglance.exe+0x…` 的偏移交给 tools\\crash_symbolize.ps1\r\n"
        "（它读同一次构建留下的 build\\webglance.map，把偏移翻成函数名 + 源文件）。\r\n");

    WCHAR path[MAX_PATH], name_w[MAX_PATH];
    char  name_a[MAX_PATH];
    snprintf(name_a, sizeof name_a, "%s.txt", stem);
    utf8_to_wide(name_a, name_w, MAX_PATH);
    wpath_join(path, g_dir_w, name_w);
    write_bytes(path, buf, (DWORD)(len + 1));
}

static LONG WINAPI crash_filter(EXCEPTION_POINTERS *ep)
{
    // Only the first thread gets in; concurrent crashing threads are let through so two reports cannot overwrite each other.
    // 只接第一个进来的线程；并发崩溃的其余线程直接放行，避免两份报告互相覆盖。
    if(InterlockedExchange(&g_in_filter, 1) != 0) return EXCEPTION_EXECUTE_HANDLER;

    SYSTEMTIME st;
    GetLocalTime(&st);
    char stem[MAX_PATH];
    snprintf(stem, sizeof stem, "crash-%04d%02d%02d-%02d%02d%02d-%lu",
             st.wYear, st.wMonth, st.wDay, st.wHour, st.wMinute, st.wSecond,
             (unsigned long) GetCurrentProcessId());

    ensure_dir();

    // Write the dump first: it is the most expensive and the most likely to fail on exhausted memory/handles -- the text report is still written if it does. Note: GCC (MinGW x64 here) does not support C++ __try/__except, so there is no SEH fallback; rely on (1) the re-entry gate admitting one thread and (2) every failure path returning 0 instead of throwing.
    // 先落 dump：它最贵，也最可能因为内存/句柄耗尽而失败——失败了文本报告照样写。
    // 注意：GCC（本工具链 MinGW x64）不支持 C++ 里的 __try/__except，所以这里没有 SEH 兜底；
    // 靠的是 ① 重入闸门只放一个线程 ② 失败路径全部返回 0 而不是抛异常。
    ULONGLONG dump_size = 0;
    {
        WCHAR dpath[MAX_PATH], name_w[MAX_PATH];
        char  name_a[MAX_PATH];
        snprintf(name_a, sizeof name_a, "%s.dmp", stem);
        utf8_to_wide(name_a, name_w, MAX_PATH);
        wpath_join(dpath, g_dir_w, name_w);

        HANDLE h = CreateFileW(dpath, GENERIC_WRITE, 0, NULL, CREATE_ALWAYS,
                               FILE_ATTRIBUTE_NORMAL, NULL);
        if(h != INVALID_HANDLE_VALUE)
        {
            MINIDUMP_EXCEPTION_INFORMATION mei;
            mei.ThreadId          = GetCurrentThreadId();
            mei.ExceptionPointers = ep;
            mei.ClientPointers    = FALSE;
            if(MiniDumpWriteDump(GetCurrentProcess(), GetCurrentProcessId(), h, MiniDumpNormal,
                                 ep ? &mei : NULL, NULL, NULL))
            {
                LARGE_INTEGER sz;
                if(GetFileSizeEx(h, &sz) && sz.QuadPart > 0)
                    dump_size = (ULONGLONG) sz.QuadPart;
            }
            CloseHandle(h);
        }
    }

    write_report(ep, stem, dump_size);

    // pending.txt: holds only the filename; the next startup uses it to show the notice.
    // pending.txt：只放文件名，下次启动照着它给提示。
    {
        WCHAR ppath[MAX_PATH];
        wpath_join(ppath, g_dir_w, L"pending.txt");
        ppath[MAX_PATH - 1] = 0;
        char name[MAX_PATH];
        snprintf(name, sizeof name, "%s.txt", stem);
        write_bytes(ppath, name, (DWORD) strlen(name));
    }

    // Ask the working set manager to flush these two files to disk before dying.
    // 让工作组把这两个文件刷到磁盘再死。
    return EXCEPTION_EXECUTE_HANDLER;
}

/* ---------------------------------------------------------------- 对外 API */

void crash_install(void)
{
    WCHAR local[MAX_PATH];
    local[0] = 0;
    if(!GetEnvironmentVariableW(L"LOCALAPPDATA", local, MAX_PATH) || !local[0])
    {
        // Extreme environments (service accounts / trimmed images) may lack LOCALAPPDATA: fall back to the exe directory.
        // 极端环境（服务账号 / 精简镜像）拿不到 LOCALAPPDATA：退到 exe 同目录
        GetModuleFileNameW(NULL, g_exe_w, MAX_PATH);
        WCHAR *slash = wcsrchr(g_exe_w, L'\\');
        if(slash)
        {
            *slash = 0;
            wcsncpy(local, g_exe_w, MAX_PATH - 1);
            local[MAX_PATH - 1] = 0;
        }
        wpath_join(g_dir_w, local, L"crash");
    } else
    {
        WCHAR mid[MAX_PATH];
        wpath_join(mid, local, L"webglance");
        wpath_join(g_dir_w, mid, L"crash");
    }
    g_dir_w[MAX_PATH - 1] = 0;

    GetModuleFileNameW(NULL, g_exe_w, MAX_PATH);
    wide_to_utf8(g_exe_w, g_exe_utf8, (int) sizeof g_exe_utf8);
    wide_to_utf8(GetCommandLineW(), g_cmdline, (int) sizeof g_cmdline);

    g_start_tick = GetTickCount64();

    // dbghelp: initialize once; never do this during a crash (it builds symbol tables and file mappings).
    // dbghelp：只初始化一次，崩溃时不再走这步（它要建符号表和文件映射）。
    SymSetOptions(SYMOPT_UNDNAME | SYMOPT_DEFERRED_LOADS);
    // fInvadeProcess = TRUE: enumerate loaded modules so StackWalk64 can get unwind info.
    // fInvadeProcess = TRUE：枚举已加载模块，StackWalk64 才拿得到 unwind 信息
    g_sym_ok = SymInitializeW(GetCurrentProcess(), NULL, TRUE) ? 1 : 0;

    SetUnhandledExceptionFilter(crash_filter);
}

void crash_set_phase(const char *text)
{
    if(!text) text = "";
    size_t n = strlen(text);
    if(n > sizeof g_phase - 1) n = sizeof g_phase - 1;
    memcpy(g_phase, text, n);
    g_phase[n] = '\0';
}

int crash_pending(char *out, int cap)
{
    WCHAR ppath[MAX_PATH];
    wpath_join(ppath, g_dir_w, L"pending.txt");
    ppath[MAX_PATH - 1] = 0;

    HANDLE h = CreateFileW(ppath, GENERIC_READ, FILE_SHARE_READ, NULL, OPEN_EXISTING,
                           FILE_ATTRIBUTE_NORMAL, NULL);
    if(h == INVALID_HANDLE_VALUE) return 0;

    char buf[512];
    DWORD got = 0;
    ReadFile(h, buf, (DWORD) sizeof buf - 1, &got, NULL);
    CloseHandle(h);
    buf[got] = '\0';

    if(out && cap > 0)
    {
        int n = (int) got;
        if(n > cap - 1) n = cap - 1;
        memcpy(out, buf, (size_t) n);
        out[n] = '\0';
    }
    return 1;
}

void crash_ack(void)
{
    WCHAR from[MAX_PATH], to[MAX_PATH];
    wpath_join(from, g_dir_w, L"pending.txt");
    wpath_join(to, g_dir_w, L"seen.txt");
    from[MAX_PATH - 1] = 0;
    to[MAX_PATH - 1] = 0;
    MoveFileExW(from, to, MOVEFILE_REPLACE_EXISTING);
}

int crash_read_last(char *out, int cap)
{
    if(!out || cap <= 0) return 0;
    out[0] = '\0';

    WCHAR pattern[MAX_PATH];
    wpath_join(pattern, g_dir_w, L"crash-*.txt");
    pattern[MAX_PATH - 1] = 0;

    WIN32_FIND_DATAW fd;
    HANDLE h = FindFirstFileW(pattern, &fd);
    if(h == INVALID_HANDLE_VALUE) return 0;

    WCHAR best[MAX_PATH];
    best[0] = 0;
    do
    {
        // Filenames carry a timestamp; the lexicographically largest is the newest.
        // 文件名带时间戳，字典序最大 = 最新
        if(fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) continue;
        if(!best[0] || wcscmp(fd.cFileName, best) > 0)
            wcsncpy(best, fd.cFileName, MAX_PATH - 1);
    } while(FindNextFileW(h, &fd));
    FindClose(h);
    if(!best[0]) return 0;

    WCHAR path[MAX_PATH];
    wpath_join(path, g_dir_w, best);
    path[MAX_PATH - 1] = 0;

    HANDLE f = CreateFileW(path, GENERIC_READ, FILE_SHARE_READ, NULL, OPEN_EXISTING,
                           FILE_ATTRIBUTE_NORMAL, NULL);
    if(f == INVALID_HANDLE_VALUE) return 0;

    int   total = 0;
    DWORD got   = 0;
    while(total < cap - 1 &&
          ReadFile(f, out + total, (DWORD)(cap - 1 - total), &got, NULL) && got > 0)
        total += (int) got;
    CloseHandle(f);
    out[total] = '\0';
    return total;
}

const char *crash_dir(void)
{
    static char utf8[MAX_PATH * 2];
    wide_to_utf8(g_dir_w, utf8, (int) sizeof utf8);
    return utf8;
}

void crash_notice_gui(const char *name)
{
    // Windowed mode has no console, so users cannot see the stderr line -- add a native dialog here. Show it once (the caller already gates once per process in load_page).
    // 窗口态没有控制台，stderr 那行用户看不见——这里补一个原生对话框。
    // 只弹一次（调用方在 load_page 里已经做了"每进程一次"的闸门）。
    WCHAR name_w[MAX_PATH];
    utf8_to_wide(name && name[0] ? name : "crash-*.txt", name_w, MAX_PATH);

    WCHAR msg[MAX_PATH * 2];
    wcscpy(msg, L"上次运行异常退出，留下了崩溃报告：\r\n\r\n");
    wcsncat(msg, name_w, MAX_PATH);
    wcscat(msg, L"\r\n\r\n");
    wcscat(msg, L"报告目录：\r\n");
    wcsncat(msg, g_dir_w, MAX_PATH);
    wcscat(msg, L"\r\n\r\n现在打开这个目录吗？（--crash-last 可直接看全文）");

    int r = MessageBoxW(NULL, msg, L"webglance：崩溃诊断", MB_ICONWARNING | MB_YESNO | MB_SETFOREGROUND);
    if(r == IDYES && g_dir_w[0])
        ShellExecuteW(NULL, L"open", g_dir_w, NULL, NULL, SW_SHOWNORMAL);
}

void crash_test_null(void)
{
    // Write address 0x10: guaranteed crash (ACCESS_VIOLATION on write), and the compiler cannot optimize it away.
    // 写地址 0x10：必崩（ACCESS_VIOLATION 写），且不会被编译器优化掉
    *(volatile int *)(ULONG_PTR) 0x10 = 0x1E11E;
    // A real crash never reaches here; noreturn avoids a compiler warning.
    // 真崩了不会走到这里；写了 noreturn 免得编译告警
    for(;;) Sleep(1);
}
