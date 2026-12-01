// Storage_win.cpp - Stage 13: First level: localStorage file level (only TU touch windows.h)
// It's very small: calculating the path, reading the whole, writing the whole. It does not know what format is in the file (format to js_dom.cpp),
// I don't know if the caller is a page or a self-check. Rule R1: Do not touch any third-party bank source code.
// storage_win.cpp —— 阶段13 第一片：localStorage 的文件那一层（唯一碰 windows.h 的 TU）
// 刻意很小：算路径、读整份、写整份。它不知道文件里是什么格式（格式归 js_dom.cpp），
// 也不知道调用者是页面还是自检。规矩 R1：不动任何第三方库源码。

#include "storage_win.h"

#include <cstdint>
#include <cstdio>
#include <cstring>
#include <string>

#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#endif

namespace
{
// FNV -1a 64 bit: used only to present a directory name as a short file name, without collision resistance
// FNV-1a 64 位：只用来把目录名摊成一个短文件名，不需要抗碰撞
uint64_t fnv1a64(const char *s)
{
    uint64_t h = 1469598103934665603ull;
    if(s)
    {
        for(const char *p = s; *p; ++p)
        {
            h ^= (unsigned char) *p;
            h *= 1099511628211ull;
        }
    }
    return h;
}

#ifdef _WIN32
std::wstring widen(const char *utf8)
{
    if(!utf8 || !utf8[0]) return std::wstring();
    int n = MultiByteToWideChar(CP_UTF8, 0, utf8, -1, nullptr, 0);
    if(n <= 1) return std::wstring();
    std::wstring w((size_t) n - 1, L'\0');
    MultiByteToWideChar(CP_UTF8, 0, utf8, -1, &w[0], n);
    return w;
}

std::string narrow(const std::wstring &w)
{
    if(w.empty()) return std::string();
    int n = WideCharToMultiByte(CP_UTF8, 0, w.c_str(), (int) w.size(), nullptr, 0, nullptr, nullptr);
    std::string s((size_t) n, '\0');
    WideCharToMultiByte(CP_UTF8, 0, w.c_str(), (int) w.size(), &s[0], n, nullptr, nullptr);
    return s;
}
#endif
} // namespace

extern "C" int mini_ele_storage_path(const char *base_dir, char *out, int cap)
{
    if(!out || cap <= 0) return 0;
    out[0] = '\0';
#ifdef _WIN32
    std::wstring dir;
    const wchar_t *lad = _wgetenv(L"LOCALAPPDATA");
    if(lad && lad[0]) dir = lad;
    else
    {
        // No LOCALAPPDATA (extreme environment): return to.webglance, at least run
        // 没有 LOCALAPPDATA（极端环境）：退回当前目录下的 .webglance，至少能跑
        dir = L".";
    }
    dir += L"\\webglance";
    // It doesn't matter if it exists.
    // 已存在会失败，无所谓
    CreateDirectoryW(dir.c_str(), nullptr);
    dir += L"\\storage";
    CreateDirectoryW(dir.c_str(), nullptr);

    char hex[32];
    std::snprintf(hex, sizeof hex, "%016llx", (unsigned long long) fnv1a64(base_dir));
    std::wstring path = dir + L"\\" + widen(hex) + L".dat";
    std::string  utf8 = narrow(path);
    if((int) utf8.size() >= cap) return 0;
    std::memcpy(out, utf8.c_str(), utf8.size() + 1);
    return 1;
#else
    (void) base_dir;
    return 0;
#endif
}

extern "C" int mini_ele_storage_load(const char *utf8_path, char *out, int cap)
{
    if(!utf8_path || !out || cap <= 0) return 0;
#ifdef _WIN32
    FILE *f = _wfopen(widen(utf8_path).c_str(), L"rb");
    // No library file = library, not error
    // 没有库文件 = 空库，不是错误
    if(!f) return 0;
    int n = (int) std::fread(out, 1, (size_t) cap, f);
    std::fclose(f);
    return n;
#else
    (void) utf8_path;
    return 0;
#endif
}

extern "C" int mini_ele_storage_save(const char *utf8_path, const char *text, int len)
{
    if(!utf8_path || !text || len < 0) return 0;
#ifdef _WIN32
    std::wstring path = widen(utf8_path);
    std::wstring tmp  = path + L".tmp";
    FILE        *f    = _wfopen(tmp.c_str(), L"wb");
    if(!f)
    {
        std::fprintf(stderr, "[storage] 打不开临时文件（库未写入）\n");
        return 0;
    }
    size_t n = std::fwrite(text, 1, (size_t) len, f);
    std::fclose(f);
    if(n != (size_t) len)
    {
        std::fprintf(stderr, "[storage] 临时文件只写了 %zu/%d 字节（库未替换）\n", n, len);
        DeleteFileW(tmp.c_str());
        return 0;
    }
    if(!MoveFileExW(tmp.c_str(), path.c_str(), MOVEFILE_REPLACE_EXISTING))
    {
        std::fprintf(stderr, "[storage] 替换库文件失败（错误 %lu）\n", (unsigned long) GetLastError());
        DeleteFileW(tmp.c_str());
        return 0;
    }
    return 1;
#else
    (void) utf8_path;
    (void) len;
    return 0;
#endif
}

// Stage 13, three: the"substitute"of the library. Spell it with final writing time (FILETIME, 100ns) + file size
// A long long long. Write"Temporary File + Change Name"so when someone writes, the time stamp changes.
// Returns 0, which means that there is no file (empty library) - the caller press"Unwritten"for processing.
// 阶段13 第三片：库文件的"代"。用最后写入时间（FILETIME，100ns）+ 文件大小拼成
// 一个 long long。写入走"临时文件 + 改名替换"，所以别人一写，时间戳必然变。
// 返回 0 表示没有文件（空库）——调用方按"还没人写过"处理。
extern "C" long long mini_ele_storage_stamp(const char *utf8_path)
{
    if(!utf8_path || !utf8_path[0]) return 0;
#ifdef _WIN32
    WIN32_FILE_ATTRIBUTE_DATA fad;
    if(!GetFileAttributesExW(widen(utf8_path).c_str(), GetFileExInfoStandard, &fad)) return 0;
    if(fad.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) return 0;
    long long t = ((long long) fad.ftLastWriteTime.dwHighDateTime << 32) | (long long) fad.ftLastWriteTime.dwLowDateTime;
    // Time stamp has reached 100 ns particle scale; it's harder to add size and change files"looks the same"
    // 时间戳已经到 100ns 粒度；再掺进大小，换文件时更不容易"看起来没变"
    t = t * 31 + (long long) fad.nFileSizeLow;
    return t ? t : 1;
#else
    (void) utf8_path;
    return 0;
#endif
}