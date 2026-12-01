#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <commdlg.h>
#include <shellapi.h>

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "native_win.h"
#include "tray.h"

#define NATIVE_VERSION "0.1.0"

static void utf8_to_wide(const char *src, wchar_t *dst, int cap)
{
    if(!dst || cap <= 0) return;
    dst[0] = 0;
    if(!src) return;
    MultiByteToWideChar(CP_UTF8, 0, src, -1, dst, cap);
    dst[cap - 1] = 0;
}

static void wide_to_utf8(const wchar_t *src, char *dst, int cap)
{
    if(!dst || cap <= 0) return;
    dst[0] = 0;
    if(!src) return;
    WideCharToMultiByte(CP_UTF8, 0, src, -1, dst, cap, NULL, NULL);
    dst[cap - 1] = 0;
}

// Component 44: Press <input accept> to spell OPENFILENAMEW.lpstrFilter.
// Accept is a commas-separated MIME / extension; this is only an extension map that the Windows dialogue box understands.
// 第四十四片：按 <input accept> 拼 OPENFILENAMEW.lpstrFilter。
// accept 是逗号分隔的 MIME/扩展名；这里只做 Windows 对话框能理解的扩展名映射。
// Adds a text that does not move past the end of '0'; adds it continuously in the same paragraph.
// 追加一段文字，不移动过结尾的 '\0'；同一段内连续追加用它。
static void wput(wchar_t *out, int cap, int *pos, const wchar_t *text)
{
    int n = (int) wcslen(text);
    if(*pos + n + 1 >= cap) return;
    memcpy(out + *pos, text, (size_t) n * sizeof(wchar_t));
    *pos += n;
    out[*pos] = 0;
}

// Adds a separate segment '0 ' to the end; IpstrFilter uses it to create multiple segments.
// 追加一个 '\0' 分隔的段，位置移到结尾之后；lpstrFilter 用它拼多段。
static void wseg(wchar_t *out, int cap, int *pos, const wchar_t *text)
{
    wput(out, cap, pos, text);
    (*pos)++;
}

static void wadd_pattern(wchar_t *out, int cap, int *pos, const wchar_t *pat)
{
    if(*pos > 0) wput(out, cap, pos, L";");
    wput(out, cap, pos, pat);
}

static void add_accept_token(wchar_t *patterns, int cap, int *pos, const char *token)
{
    while(*token == ' ' || *token == '\t' || *token == '\r' || *token == '\n') token++;
    const char *end = token + strlen(token);
    while(end > token && (end[-1] == ' ' || end[-1] == '\t' || end[-1] == '\r' || end[-1] == '\n')) end--;
    if(end <= token) return;

    char t[128];
    int n = (int) (end - token);
    if(n >= (int) sizeof(t)) n = (int) sizeof(t) - 1;
    memcpy(t, token, (size_t) n);
    t[n] = 0;

    // Amage/*, video/*, audio/*, text/*: a common extension.
    // image/*、video/*、audio/*、text/*：展开成常见扩展名。
    if(_stricmp(t, "image/*") == 0)
    {
        wadd_pattern(patterns, cap, pos, L"*.png");
        wadd_pattern(patterns, cap, pos, L"*.jpg");
        wadd_pattern(patterns, cap, pos, L"*.jpeg");
        wadd_pattern(patterns, cap, pos, L"*.gif");
        wadd_pattern(patterns, cap, pos, L"*.bmp");
        wadd_pattern(patterns, cap, pos, L"*.webp");
        wadd_pattern(patterns, cap, pos, L"*.svg");
        return;
    }
    if(_stricmp(t, "video/*") == 0)
    {
        wadd_pattern(patterns, cap, pos, L"*.mp4");
        wadd_pattern(patterns, cap, pos, L"*.mov");
        wadd_pattern(patterns, cap, pos, L"*.avi");
        wadd_pattern(patterns, cap, pos, L"*.mkv");
        wadd_pattern(patterns, cap, pos, L"*.webm");
        return;
    }
    if(_stricmp(t, "audio/*") == 0)
    {
        wadd_pattern(patterns, cap, pos, L"*.mp3");
        wadd_pattern(patterns, cap, pos, L"*.wav");
        wadd_pattern(patterns, cap, pos, L"*.ogg");
        wadd_pattern(patterns, cap, pos, L"*.flac");
        wadd_pattern(patterns, cap, pos, L"*.m4a");
        return;
    }
    if(_stricmp(t, "text/*") == 0)
    {
        wadd_pattern(patterns, cap, pos, L"*.txt");
        wadd_pattern(patterns, cap, pos, L"*.csv");
        wadd_pattern(patterns, cap, pos, L"*.json");
        wadd_pattern(patterns, cap, pos, L"*.md");
        return;
    }

    // Common MIME suffix cannot only take '/ ' behind (text/ plain - > plain is wrong).
    // 常见 MIME 的后缀不能只取 '/' 后面那段（text/plain -> plain 是错的）。
    if(_stricmp(t, "text/plain") == 0)
    {
        wadd_pattern(patterns, cap, pos, L"*.txt");
        return;
    }
    if(_stricmp(t, "text/csv") == 0)
    {
        wadd_pattern(patterns, cap, pos, L"*.csv");
        return;
    }
    if(_stricmp(t, "application/json") == 0)
    {
        wadd_pattern(patterns, cap, pos, L"*.json");
        return;
    }
    if(_stricmp(t, "application/xml") == 0)
    {
        wadd_pattern(patterns, cap, pos, L"*.xml");
        return;
    }
    if(_stricmp(t, "application/pdf") == 0)
    {
        wadd_pattern(patterns, cap, pos, L"*.pdf");
        return;
    }
    if(_stricmp(t, "application/zip") == 0)
    {
        wadd_pattern(patterns, cap, pos, L"*.zip");
        return;
    }
    if(_stricmp(t, "image/svg+xml") == 0)
    {
        wadd_pattern(patterns, cap, pos, L"*.svg");
        return;
    }

    // This is already a wildcard (*.png).
    // 已经是通配符（*.png）就直接用。
    if(strchr(t, '*'))
    {
        wchar_t w[128];
        utf8_to_wide(t, w, 128);
        wadd_pattern(patterns, cap, pos, w);
        return;
    }
    // .png / image/png / application/pdf: take the last / or... extension.
    // .png / image/png / application/pdf：取最后一个 / 或 . 后的扩展名。
    const char *ext = NULL;
    if(t[0] == '.') ext = t + 1;
    else
    {
        const char *slash = strrchr(t, '/');
        if(slash) ext = slash + 1;
    }
    if(ext && *ext && strchr(ext, '*') == NULL)
    {
        wchar_t w[64];
        w[0] = L'*';
        w[1] = L'.';
        utf8_to_wide(ext, w + 2, 62);
        wadd_pattern(patterns, cap, pos, w);
    }
}

static void build_accept_filter(const char *accept, wchar_t *out, int cap)
{
    wchar_t patterns[1024];
    patterns[0] = 0;
    int plen = 0;
    int any = 0;

    if(accept && accept[0])
    {
        const char *p = accept;
        while(*p)
        {
            const char *comma = strchr(p, ',');
            char token[128];
            int n = comma ? (int) (comma - p) : (int) strlen(p);
            if(n >= (int) sizeof(token)) n = (int) sizeof(token) - 1;
            memcpy(token, p, (size_t) n);
            token[n] = 0;
            if(token[0])
            {
                add_accept_token(patterns, 1024, &plen, token);
                any = 1;
            }
            if(!comma) break;
            p = comma + 1;
        }
    }
    if(!any || !patterns[0])
    {
        wput(patterns, 1024, &plen, L"*.*");
    }

    int pos = 0;
    out[0] = 0;
    wseg(out, cap, &pos, L"可选");
    wseg(out, cap, &pos, patterns);
    wseg(out, cap, &pos, L"所有文件");
    wseg(out, cap, &pos, L"*.*");
    wseg(out, cap, &pos, L"");
}

// Block file dialogue box. JS Promise does not redraw until it returns.
// 阻塞式文件对话框。JS 的 Promise 在返回后才 resolve，调用期间 UI 不重绘。
static int open_file_dialog_impl(int save, const char *accept, const char *default_name,
                                 char *out_path, int out_cap)
{
    if(!out_path || out_cap <= 0) return 0;
    out_path[0] = 0;

    wchar_t file[1024];
    file[0] = 0;
    if(default_name && default_name[0]) utf8_to_wide(default_name, file, 1024);

    wchar_t filter[2048];
    build_accept_filter(accept, filter, 2048);

    OPENFILENAMEW ofn;
    memset(&ofn, 0, sizeof(ofn));
    ofn.lStructSize = sizeof(ofn);
    ofn.hwndOwner   = NULL;
    ofn.lpstrFile   = file;
    ofn.nMaxFile    = 1024;
    ofn.lpstrFilter = filter;
    ofn.nFilterIndex = 1;
    ofn.lpstrDefExt  = save ? L"txt" : NULL;
    ofn.Flags = OFN_NOCHANGEDIR | OFN_PATHMUSTEXIST |
                (save ? OFN_OVERWRITEPROMPT : (OFN_FILEMUSTEXIST | OFN_HIDEREADONLY));

    BOOL ok = save ? GetSaveFileNameW(&ofn) : GetOpenFileNameW(&ofn);
    if(!ok) return 0;
    wide_to_utf8(file, out_path, out_cap);
    return out_path[0] ? 1 : 0;
}

int mini_ele_open_file_dialog(int save, const char *default_name, char *out_path, int out_cap)
{
    return open_file_dialog_impl(save, NULL, default_name, out_path, out_cap);
}

int mini_ele_open_file_dialog_accept(int save, const char *accept, const char *default_name,
                                     char *out_path, int out_cap)
{
    return open_file_dialog_impl(save, accept, default_name, out_path, out_cap);
}

// Only for testing: spell build_accept_filter '0 ' into a readable"a|b|c"string,
// Do not touch any windows to avoid headless testing being stuck in the original dialogue box.
// 只用于测试：把 build_accept_filter 的 '\0' 分段拼成可读的 "a|b|c" 字符串，
// 不碰任何窗口，避免无头测试被原生对话框卡住。
int mini_ele_accept_filter_preview(const char *accept, char *out, int cap)
{
    if(!out || cap <= 0) return 0;
    out[0] = 0;
    wchar_t filter[2048];
    build_accept_filter(accept, filter, 2048);

    int used = 0;
    const wchar_t *p = filter;
    while(*p)
    {
        char seg[512] = {0};
        wide_to_utf8(p, seg, (int) sizeof seg);
        int n = (int) strlen(seg);
        if(used + n + 3 >= cap) break;
        if(used) out[used++] = '|';
        memcpy(out + used, seg, (size_t) n);
        used += n;
        out[used] = 0;
        p += wcslen(p) + 1;
    }
    return used;
}

// Thirty-six: Multiple selection of documents. GetOpenFileNameW lpstrFile Yes
// "Direct \file2...
// 第三十六片补：多选文件。GetOpenFileNameW 多选时 lpstrFile 是
// "目录\0文件1\0文件2\0...\0\0"；这里拼成 '\n' 分隔的绝对路径。
int mini_ele_open_file_dialog_multi_accept(const char *accept, char *out_paths, int out_cap)
{
    if(!out_paths || out_cap <= 0) return 0;
    out_paths[0] = 0;

    wchar_t file[8192];
    file[0] = 0;
    wchar_t filter[2048];
    build_accept_filter(accept, filter, 2048);

    OPENFILENAMEW ofn;
    memset(&ofn, 0, sizeof(ofn));
    ofn.lStructSize = sizeof(ofn);
    ofn.hwndOwner   = NULL;
    ofn.lpstrFile   = file;
    ofn.nMaxFile    = 8192;
    ofn.lpstrFilter = filter;
    ofn.nFilterIndex = 1;
    ofn.Flags = OFN_NOCHANGEDIR | OFN_PATHMUSTEXIST | OFN_FILEMUSTEXIST |
                OFN_HIDEREADONLY | OFN_ALLOWMULTISELECT | OFN_EXPLORER;

    if(!GetOpenFileNameW(&ofn)) return 0;

    wchar_t* first = file;
    wchar_t* next  = first + wcslen(first) + 1;
    if(*next == 0)
    {
        wide_to_utf8(first, out_paths, out_cap);
        return out_paths[0] ? 1 : 0;
    }

    int used = 0;
    while(*next)
    {
        wchar_t full[2048];
        _snwprintf(full, 2048, L"%s\\%s", first, next);
        char line[1024] = {0};
        wide_to_utf8(full, line, (int) sizeof line);
        int n = (int) strlen(line);
        if(n > 0 && used + n + 2 < out_cap)
        {
            if(used) out_paths[used++] = '\n';
            memcpy(out_paths + used, line, (size_t) n);
            used += n;
            out_paths[used] = 0;
        }
        next += wcslen(next) + 1;
    }
    return used ? 1 : 0;
}

int mini_ele_open_file_dialog_multi(char *out_paths, int out_cap)
{
    return mini_ele_open_file_dialog_multi_accept(NULL, out_paths, out_cap);
}

// The file input box File.size : returns bytes if the handle opens, and returns 0 if you fail.
// 文件输入框的 File.size：句柄能打开就返回字节数，失败返回 0。
long long mini_ele_file_size(const char *path)
{
    if(!path || !path[0]) return 0;
    wchar_t wpath[1024];
    utf8_to_wide(path, wpath, 1024);
    WIN32_FILE_ATTRIBUTE_DATA data;
    if(!GetFileAttributesExW(wpath, GetFileExInfoStandard, &data)) return 0;
    return ((long long) data.nFileSizeHigh << 32) | (long long) data.nFileSizeLow;
}

// Original Bridge WriteFile: Overwrite. returns 1 for full writing, 0 for opening/writing failure.
// 原生桥 writeFile：覆盖写。返回 1 表示写满，0 表示打开/写失败。
int mini_ele_write_file(const char *path, const void *data, int len)
{
    if(!path || !path[0] || len < 0) return 0;
    wchar_t wpath[1024];
    utf8_to_wide(path, wpath, 1024);
    HANDLE h = CreateFileW(wpath, GENERIC_WRITE, 0, NULL, CREATE_ALWAYS,
                           FILE_ATTRIBUTE_NORMAL, NULL);
    if(h == INVALID_HANDLE_VALUE) return 0;
    DWORD written = 0;
    BOOL  ok = len == 0 ? TRUE : WriteFile(h, data, (DWORD) len, &written, NULL);
    CloseHandle(h);
    return ok && (int) written == len;
}

// Clipboard Plain Text. WriteText/readText walks here, without going through SDL, avoiding grabping the clipboard with the main window.
// 剪贴板纯文本。writeText/readText 走这里，不经过 SDL，避免和主窗口抢剪贴板。
int mini_ele_clipboard_set(const char *utf8)
{
    if(!utf8) utf8 = "";
    size_t n = strlen(utf8);
    HGLOBAL mem = GlobalAlloc(GMEM_MOVEABLE, (n + 1) * sizeof(wchar_t));
    if(!mem) return 0;
    wchar_t *w = (wchar_t *) GlobalLock(mem);
    if(!w)
    {
        GlobalFree(mem);
        return 0;
    }
    MultiByteToWideChar(CP_UTF8, 0, utf8, -1, w, (int) (n + 1));
    w[n] = 0;
    GlobalUnlock(mem);

    if(!OpenClipboard(NULL))
    {
        GlobalFree(mem);
        return 0;
    }
    EmptyClipboard();
    if(!SetClipboardData(CF_UNICODETEXT, mem))
    {
        GlobalFree(mem);
        CloseClipboard();
        return 0;
    }
    // SetClipboardData Successful ownership system
    // SetClipboardData 成功后所有权归系统
    CloseClipboard();
    return 1;
}

int mini_ele_clipboard_get(char *out, int cap)
{
    if(out && cap > 0) out[0] = 0;
    if(!out || cap <= 0) return 0;
    if(!OpenClipboard(NULL)) return 0;
    int ok = 0;
    HGLOBAL mem = GetClipboardData(CF_UNICODETEXT);
    if(mem)
    {
        const wchar_t *w = (const wchar_t *) GlobalLock(mem);
        if(w)
        {
            wide_to_utf8(w, out, cap);
            GlobalUnlock(mem);
            ok = out[0] != 0;
        }
    }
    CloseClipboard();
    return ok;
}

int mini_ele_notify(const char *title, const char *body){
    return tray_notify(title, body);
}

int mini_ele_open_external(const char *url)
{
    if(!url || !url[0]) return 0;
    wchar_t wurl[2048];
    utf8_to_wide(url, wurl, 2048);
    HINSTANCE r = ShellExecuteW(NULL, L"open", wurl, NULL, NULL, SW_SHOWNORMAL);
    return ((INT_PTR) r > 32) ? 1 : 0;
}

const char *mini_ele_platform(void) { return "windows"; }
const char *mini_ele_version(void) { return NATIVE_VERSION; }

// Window control forwarding: The real SDL_Window is in main.c, native_win does not depend SDL.
// 窗口控制转发：真正的 SDL_Window 在 main.c，native_win 不依赖 SDL。
static mini_ele_window_op_fn g_window_op = NULL;

void mini_ele_set_window_op(mini_ele_window_op_fn fn) { g_window_op = fn; }

int mini_ele_window_op(const char *op, int a, int b, const char *text)
{
    if(!g_window_op || !op) return 0;
    return g_window_op(op, a, b, text ? text : "");
}

// Stage 17, 49: multiple windows with"one window, one process". Every window has its own.
// Page_t / JS Context / Renderer, not shared memory; subprocesses remain the same exe.
// 阶段17 第四十九片：多窗口采用"一个窗口一个进程"。每扇窗有自己的
// page_t / JS 上下文 / 渲染器，互不共享内存；子进程仍是同一个 exe。
static int build_spawn_command(const char *url, int width, int height,
                               wchar_t *cmd, int cap)
{
    if(!url || !url[0] || cap <= 0) return 0;
    if(strchr(url, '"') != NULL) return 0;
    if(width < 200) width = 200;
    if(height < 150) height = 150;
    if(width > 4096) width = 4096;
    if(height > 4096) height = 4096;

    wchar_t exe[2048];
    if(GetModuleFileNameW(NULL, exe, 2048) <= 0) return 0;
    wchar_t wurl[4096];
    utf8_to_wide(url, wurl, 4096);
    int n = _snwprintf(cmd, (size_t) cap,
                      L"\"%ls\" --html \"%ls\" --width %d --height %d",
                      exe, wurl, width, height);
    return n > 0 && n < cap;
}

int mini_ele_spawn_command_preview(const char *url, int width, int height, char *out, int cap)
{
    if(!out || cap <= 0) return 0;
    out[0] = 0;
    wchar_t cmd[8192];
    if(!build_spawn_command(url, width, height, cmd, 8192)) return 0;
    wide_to_utf8(cmd, out, cap);
    return out[0] != 0;
}

int mini_ele_spawn_window(const char *url, int width, int height)
{
    // A page with a maximum of 8 windows to avoid script loops window.open fills the machine.
    // 一个页面最多拉 8 扇子窗，避免脚本循环 window.open 把机器打满。
    static int spawned = 0;
    if(spawned >= 8) return 0;
    wchar_t cmd[8192];
    if(!build_spawn_command(url, width, height, cmd, 8192)) return 0;

    STARTUPINFOW        si;
    PROCESS_INFORMATION pi;
    ZeroMemory(&si, sizeof si);
    si.cb = sizeof si;
    ZeroMemory(&pi, sizeof pi);
    // Subprocesses do not grab windows of the current process; failure returns only 0 and does not click the error box.
    // 子进程不抢占当前进程的窗口；失败只返回 0，不弹错误框。
    BOOL ok = CreateProcessW(NULL, cmd, NULL, NULL, FALSE,
                             CREATE_NEW_PROCESS_GROUP | CREATE_UNICODE_ENVIRONMENT,
                             NULL, NULL, &si, &pi);
    if(!ok) return 0;
    CloseHandle(pi.hThread);
    CloseHandle(pi.hProcess);
    spawned++;
    return 1;
}

// Phase 60: window.open WindowProxy needs to know if the subprocess is still alive.
// Keeps 8 handles, id from 1; closed/close/focus is checked according to this table.
// 阶段60：window.open 的 WindowProxy 需要知道子进程是否还活着。
// 保留 8 个句柄，id 从 1 开始；closed/close/focus 都按这个表查。
#define WG_POPUP_MAX 8
static HANDLE g_popup_proc[WG_POPUP_MAX];
static DWORD  g_popup_pid[WG_POPUP_MAX];
static int    g_popup_count = 0;

int mini_ele_spawn_window_tracked(const char *url, int width, int height)
{
    if(g_popup_count >= WG_POPUP_MAX) return 0;
    wchar_t cmd[8192];
    if(!build_spawn_command(url, width, height, cmd, 8192)) return 0;

    STARTUPINFOW        si;
    PROCESS_INFORMATION pi;
    ZeroMemory(&si, sizeof si);
    si.cb = sizeof si;
    ZeroMemory(&pi, sizeof pi);
    BOOL ok = CreateProcessW(NULL, cmd, NULL, NULL, FALSE,
                             CREATE_NEW_PROCESS_GROUP | CREATE_UNICODE_ENVIRONMENT,
                             NULL, NULL, &si, &pi);
    if(!ok) return 0;
    CloseHandle(pi.hThread);
    g_popup_proc[g_popup_count] = pi.hProcess;
    g_popup_pid[g_popup_count]  = pi.dwProcessId;
    g_popup_count++;
    return g_popup_count; /* 1-based */
}

int mini_ele_popup_alive(int id)
{
    if(id < 1 || id > g_popup_count) return 0;
    HANDLE h = g_popup_proc[id - 1];
    if(!h) return 0;
    DWORD code = 0;
    if(!GetExitCodeProcess(h, &code)) return 0;
    if(code != STILL_ACTIVE)
    {
        CloseHandle(h);
        g_popup_proc[id - 1] = NULL;
        return 0;
    }
    return 1;
}

int mini_ele_popup_close(int id)
{
    if(id < 1 || id > g_popup_count) return 0;
    HANDLE h = g_popup_proc[id - 1];
    if(!h) return 0;
    if(mini_ele_popup_alive(id))
    {
        TerminateProcess(h, 0);
        WaitForSingleObject(h, 500);
        CloseHandle(h);
        g_popup_proc[id - 1] = NULL;
    }
    return 1;
}

static DWORD g_focus_pid = 0;
static HWND  g_focus_hwnd = NULL;

static BOOL CALLBACK focus_enum_proc(HWND hwnd, LPARAM lparam)
{
    DWORD pid = 0;
    GetWindowThreadProcessId(hwnd, &pid);
    if(pid == g_focus_pid && IsWindowVisible(hwnd))
    {
        g_focus_hwnd = hwnd;
        return FALSE;
    }
    return TRUE;
}

int mini_ele_popup_focus(int id)
{
    if(id < 1 || id > g_popup_count) return 0;
    if(!mini_ele_popup_alive(id)) return 0;
    g_focus_pid  = g_popup_pid[id - 1];
    g_focus_hwnd = NULL;
    EnumWindows(focus_enum_proc, 0);
    if(!g_focus_hwnd) return 0;
    ShowWindow(g_focus_hwnd, SW_RESTORE);
    SetForegroundWindow(g_focus_hwnd);
    return 1;
}
