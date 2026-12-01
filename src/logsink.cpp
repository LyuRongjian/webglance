#include "logsink.h"

#include <windows.h>
#include <stdio.h>
#include <string.h>
#include <mutex>
#include <string>

namespace {

// Log file size limit is one MiB
// 日志文件大小上限为 1 MiB
const long long kRotateAt = 1024 * 1024;
const char *kBaseName  = "webglance.log";

std::mutex  g_mu;
FILE       *g_fp      = nullptr;
long long   g_size    = 0;
char        g_dir_u8[512];
char        g_path_u8[600];
bool        g_tried    = false;

void utf16_to_utf8(const wchar_t *in, char *out, int cap)
{
    out[0] = 0;
    if(!in) return;
    int n = WideCharToMultiByte(CP_UTF8, 0, in, -1, out, cap - 1, nullptr, nullptr);
    if(n <= 0) out[0] = 0;
}

void join_w(wchar_t *out, int cap, const wchar_t *a, const wchar_t *b)
{
    out[0] = 0;
    if(!a || !b) return;
    wcsncpy(out, a, (size_t)cap - 1);
    out[cap - 1] = 0;
    size_t used = wcslen(out);
    wcsncat(out, b, (size_t)cap - 1 - used);
}

bool ensure_dir_w(const wchar_t *dir)
{
    if(!dir || !dir[0]) return false;
    if(CreateDirectoryW(dir, nullptr) == 0 && GetLastError() != ERROR_ALREADY_EXISTS)
        return false;
    return true;
}

// 1 MiB When it arrives, push the current file down one position: .1 →.2, current →.1, then reopen.
// 1 MiB 到了就把当前文件往下推一位：.1 → .2，当前 → .1，然后重开。
void rotate_locked(const wchar_t *dir)
{
    if(g_fp) { fclose(g_fp); g_fp = nullptr; }
    wchar_t cur[MAX_PATH], one[MAX_PATH], two[MAX_PATH];
    wchar_t suffix[MAX_PATH];
    suffix[0] = 0;
    wcsncpy(suffix, L"\\", 2); suffix[1] = 0;
    wcsncat(suffix, L"webglance.log", 32);
    join_w(cur, MAX_PATH, dir, suffix);
    suffix[0] = 0;
    wcsncpy(suffix, L"\\webglance.1.log", 32);
    join_w(one, MAX_PATH, dir, suffix);
    suffix[0] = 0;
    wcsncpy(suffix, L"\\webglance.2.log", 32);
    join_w(two, MAX_PATH, dir, suffix);

    DeleteFileW(two);
    MoveFileW(one, two);
    MoveFileW(cur, one);
    g_size = 0;
}

} // namespace

void log_sink_init(void)
{
    std::lock_guard<std::mutex> lk(g_mu);
    if(g_tried) return;
    g_tried = true;

    wchar_t dir[MAX_PATH];
    DWORD n = GetEnvironmentVariableW(L"LOCALAPPDATA", dir, MAX_PATH);
    if(n == 0 || n >= MAX_PATH)
    {
        GetModuleFileNameW(nullptr, dir, MAX_PATH);
        wchar_t *slash = wcsrchr(dir, L'\\');
        if(slash) *slash = 0;
        else dir[0] = 0;
    }
    wchar_t base[MAX_PATH];
    join_w(base, MAX_PATH, dir, L"\\webglance");
    wchar_t logs[MAX_PATH];
    join_w(logs, MAX_PATH, base, L"\\logs");
    if(!ensure_dir_w(base) || !ensure_dir_w(logs))
        return;

    utf16_to_utf8(logs, g_dir_u8, sizeof(g_dir_u8));
    wchar_t file[MAX_PATH];
    join_w(file, MAX_PATH, logs, L"\\webglance.log");
    utf16_to_utf8(file, g_path_u8, sizeof(g_path_u8));

    g_fp = _wfopen(file, L"ab");
    if(!g_fp)
    {
        g_path_u8[0] = 0;
        return;
    }
    _fseeki64(g_fp, 0, SEEK_END);
    g_size = _ftelli64(g_fp);
    if(g_size >= kRotateAt)
    {
        rotate_locked(logs);
        g_fp = _wfopen(file, L"ab");
        if(!g_fp) g_path_u8[0] = 0;
    }
}

void log_sink_close(void)
{
    std::lock_guard<std::mutex> lk(g_mu);
    if(g_fp) { fclose(g_fp); g_fp = nullptr; }
}

void log_sink_line(int level, const char *text)
{
    std::lock_guard<std::mutex> lk(g_mu);
    if(!g_fp || !text) return;

    // One log entry per line: Line breaks in the exception stack are replaced with"↵", otherwise people reading the log line by line will be tripped up by the line continuation.
    // 一条日志占一行：异常栈里的换行折成 " ↵ "，否则按行读日志的人会被续行绊住。
    std::string line;
    for(const char *p = text; *p; p++)
    {
        if(*p == '\r') continue;
        if(*p == '\n') line += " \xE2\x86\xB5 ";
        else line += *p;
    }

    SYSTEMTIME st;
    GetLocalTime(&st);
    int wrote = fprintf(g_fp, "%04d-%02d-%02d %02d:%02d:%02d.%03d [console:%d] %s\n",
                        st.wYear, st.wMonth, st.wDay, st.wHour, st.wMinute, st.wSecond,
                        st.wMilliseconds, level, line.c_str());
    fflush(g_fp);
    if(wrote <= 0) return;
    g_size += wrote;
    if(g_size >= kRotateAt)
    {
        wchar_t logs[MAX_PATH];
        MultiByteToWideChar(CP_UTF8, 0, g_dir_u8, -1, logs, MAX_PATH);
        rotate_locked(logs);
        wchar_t file[MAX_PATH];
        join_w(file, MAX_PATH, logs, L"\\webglance.log");
        g_fp = _wfopen(file, L"ab");
        if(g_fp) { _fseeki64(g_fp, 0, SEEK_END); g_size = _ftelli64(g_fp); }
        else { g_path_u8[0] = 0; }
    }
}

const char *log_sink_path(void) { return g_path_u8; }
const char *log_sink_dir(void)  { return g_dir_u8; }
