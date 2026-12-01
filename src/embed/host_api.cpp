// The minimal Windows implementation of the webglance embedded host.
// Borders:
// - Single process, single UI thread; page rendered to a child HWND in the parent window.
// - Asynchronous navigation will temporarily start a network thread and return the results PostMessage to the sub-window after fetching;
// Pages, DIB, callbacks, and events are still only on the UI thread.
// - The child window comes with a 16 ms timer, which is responsible for the JS timer/drawing the dirty area; the host message loop does not need to know about the page.
// - Currently, there is no process isolation, sandboxing, or inter-process communication IPC.
// webglance 嵌入宿主的最小 Windows 实现。
// 边界：
// - 单进程、单 UI 线程；页面渲染到父窗口里的一个子 HWND。
// - 异步导航会临时起一个网络线程，抓完后把结果 PostMessage 回子窗口；
// 页面、DIB、回调和事件仍然只在 UI 线程。
// - 子窗口自带 16 ms 定时器，负责 JS 定时器/绘制脏区；宿主消息循环不需要知道页面。
// - 目前不做进程隔离、沙箱、跨进程 IPC。

#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#include <windowsx.h>

#include "webglance.h"
#include "page.h"
#include "net_win.h"
#include "text_encoding.h"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <memory>
#include <mutex>
#include <string>
#include <thread>

#ifndef WEBGLANCE_EMBED_EXPORTS
// Defined by CMake when DLL is compiled itself; the host side uses dllimport.
// 在 DLL 自身编译时由 CMake 定义；宿主侧走 dllimport。
#endif

namespace
{
const wchar_t *kChildClass = L"WebGlance.Embed.Child";
const UINT      kNavDone   = WM_APP + 1;
const UINT      kNavProgress = WM_APP + 2;
ATOM            g_child_class = 0;

// Crawling results of asynchronous navigation; background thread writes, UI thread reads.
// 异步导航的抓取结果；后台线程写，UI 线程读。
struct nav_job
{
    HWND        hwnd = nullptr;
    std::string source;
    std::string request;
    int         timeout_ms = 15000;

    std::mutex  mu;
    bool        ok = false;
    int         status = 0;
    std::string html;
    std::string final_url;
    std::string error;

    std::atomic<bool> done{false};
    std::atomic<int>  cancel{0};
    std::atomic<long long> progress_received{0};
    std::atomic<long long> progress_total{0};
    std::atomic<int>       progress_pending{0};
};

struct webglance_impl
{
    HWND       hwnd = nullptr;
    page_t    *page = nullptr;

    int        width = 0;
    int        height = 0;
    bool       full_paint = true;
    bool       mouse_down = false;
    bool       destroying = false;

    HDC        memdc = nullptr;
    HBITMAP    dib = nullptr;
    HBITMAP    old_bitmap = nullptr;
    uint32_t  *pixels = nullptr;

    std::string font_family = "Microsoft YaHei";
    std::string html;
    std::string base_dir;
    std::string document_url;
    std::string last_error;
    std::string title_cache;

    int        console_seen = 0;
    UINT_PTR   timer = 0;

    webglance_event_cb callback = nullptr;
    void              *user = nullptr;

    int        parser = 1;
    uint32_t   background = 0;
    int        default_font_size = 16;
    int        http_timeout_ms = 15000;

    std::shared_ptr<nav_job> nav;
    std::thread              nav_thread;
};

static webglance_impl *handle_of(HWND hwnd)
{
    return reinterpret_cast<webglance_impl *>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
}

static void emit(webglance_impl *h, int type, int code, const char *text)
{
    if(h && h->callback) h->callback(h->user, type, code, text ? text : "");
}

static void set_error(webglance_impl *h, const char *text)
{
    if(!h) return;
    h->last_error = text ? text : "";
    if(!h->last_error.empty()) emit(h, WEBGLANCE_EVENT_ERROR, -1, h->last_error.c_str());
}

static bool ensure_backbuffer(webglance_impl *h)
{
    if(!h || !h->hwnd || h->width <= 0 || h->height <= 0) return false;
    if(h->dib && h->memdc && h->pixels) return true;

    HDC screen = GetDC(h->hwnd);
    if(!screen) return false;

    h->memdc = CreateCompatibleDC(screen);
    if(!h->memdc)
    {
        ReleaseDC(h->hwnd, screen);
        return false;
    }

    BITMAPINFO bi;
    std::memset(&bi, 0, sizeof(bi));
    bi.bmiHeader.biSize        = sizeof(BITMAPINFOHEADER);
    bi.bmiHeader.biWidth       = h->width;
    // Top-down, consistent with the row direction of page_render
    // top-down，和 page_render 的行方向一致
    bi.bmiHeader.biHeight      = -h->height;
    bi.bmiHeader.biPlanes      = 1;
    bi.bmiHeader.biBitCount    = 32;
    bi.bmiHeader.biCompression = BI_RGB;

    void *bits = nullptr;
    h->dib = CreateDIBSection(screen, &bi, DIB_RGB_COLORS, &bits, nullptr, 0);
    ReleaseDC(h->hwnd, screen);
    if(!h->dib || !bits)
    {
        if(h->dib) DeleteObject(h->dib);
        h->dib = nullptr;
        DeleteDC(h->memdc);
        h->memdc = nullptr;
        return false;
    }

    h->pixels = reinterpret_cast<uint32_t *>(bits);
    h->old_bitmap = reinterpret_cast<HBITMAP>(SelectObject(h->memdc, h->dib));
    h->full_paint = true;
    return true;
}

static void release_backbuffer(webglance_impl *h)
{
    if(!h) return;
    if(h->memdc && h->old_bitmap) SelectObject(h->memdc, h->old_bitmap);
    if(h->dib) DeleteObject(h->dib);
    if(h->memdc) DeleteDC(h->memdc);
    h->memdc       = nullptr;
    h->dib         = nullptr;
    h->old_bitmap  = nullptr;
    h->pixels      = nullptr;
    h->full_paint  = true;
}

// -------- Split Timing (WEBGLANCE_STAGE_STATS) --------
// Whether the frame time is spent on JS/timer, page rendering, or window rendering can only be determined by looking at the raster on the GL side.
// Here, each of the three unique exits is clocked once, and a line is drawn every 10 frames to determine the performance budget.
// -------- 分阶段计时（WEBGLANCE_STAGE_STATS） --------
// 帧时间到底花在 JS/定时器、页面绘制还是窗口呈现，只看 GL 侧的 raster 分不出来。
// 这里在三个唯一出口各记一次钟，每 10 帧打一行，用来定性能预算。
static double    g_stage_tick  = 0.0;
static double    g_stage_paint = 0.0;
static double    g_stage_blit  = 0.0;
static long long g_stage_frames = 0;
static bool stage_stats_on()
{
    static int on = -1;
    if(on < 0) on = std::getenv("WEBGLANCE_STAGE_STATS") ? 1 : 0;
    return on == 1;
}
static double stage_now_ms()
{
    return std::chrono::duration<double, std::milli>(
               std::chrono::steady_clock::now().time_since_epoch()).count();
}

static void render(webglance_impl *h, HDC target)
{
    if(!h || !target || !h->page) return;
    if(!ensure_backbuffer(h)) return;

    int  rc;
    double t0 = stage_stats_on() ? stage_now_ms() : 0.0;
    if(h->full_paint)
    {
        rc = page_render(h->page, h->pixels, h->width, h->height, h->width);
        if(rc == 0) h->full_paint = false;
    }
    else
    {
        rc = page_render_dirty(h->page, h->pixels, h->width, h->height, h->width);
        // Rc==1 indicates that there is no dirty area, and the buffer is still valid; rc==0 indicates that it has been updated. Both are blit.
        // rc==1 表示没有脏区，缓冲区仍然有效；rc==0 表示已经更新。两种都 blit。
    }
    if(stage_stats_on()) g_stage_paint += stage_now_ms() - t0;
    if(rc != 0 && rc != 1)
    {
        // When rendering fails, at least paint the buffer with the page background to avoid displaying old frames.
        // 渲染失败时至少把缓冲区涂成页面背景，避免显示旧帧。
        uint32_t bg = h->background ? h->background : 0xFFFFFFFFu;
        for(int i = 0; i < h->width * h->height; i++) h->pixels[i] = bg;
    }
    double tb = stage_stats_on() ? stage_now_ms() : 0.0;
    BitBlt(target, 0, 0, h->width, h->height, h->memdc, 0, 0, SRCCOPY);
    if(stage_stats_on())
    {
        g_stage_blit += stage_now_ms() - tb;
        if(++g_stage_frames % 10 == 0)
            std::fprintf(stderr, "[host-stage] n=%lld tick=%.1fms paint=%.1fms blit=%.1fms\n",
                         g_stage_frames, g_stage_tick, g_stage_paint, g_stage_blit);
        g_stage_tick = g_stage_paint = g_stage_blit = 0.0;
    }
}

static void resize_internal(webglance_impl *h, int width, int height)
{
    if(!h) return;
    if(width < 1) width = 1;
    if(height < 1) height = 1;
    if(h->width == width && h->height == height) return;

    h->width  = width;
    h->height = height;
    release_backbuffer(h);
    if(h->page) page_set_viewport(h->page, width, height);
    h->full_paint = true;
    if(h->hwnd) InvalidateRect(h->hwnd, nullptr, FALSE);
}

static bool create_page(webglance_impl *h, const std::string &html, const std::string &base_dir,
                        const std::string &document_url, std::string *error)
{
    if(!h) return false;

    page_options opts;
    std::memset(&opts, 0, sizeof(opts));
    opts.font_family       = h->font_family.c_str();
    opts.default_font_size = h->default_font_size > 0 ? h->default_font_size : 16;
    opts.background        = h->background;
    opts.parser            = h->parser;
    opts.base_dir          = base_dir.empty() ? nullptr : base_dir.c_str();
    opts.document_url      = document_url.empty() ? nullptr : document_url.c_str();

    page_t *page = page_create(html.c_str(), h->width, h->height, &opts);
    if(!page)
    {
        if(error) *error = "page_create failed";
        return false;
    }

    if(h->page) page_destroy(h->page);
    h->page = page;
    h->console_seen = 0;
    h->full_paint = true;
    return true;
}

static void emit_load_finished(webglance_impl *h, bool ok, const std::string &error)
{
    emit(h, WEBGLANCE_EVENT_LOAD_FINISHED, ok ? 0 : -1, ok ? "" : error.c_str());
    if(ok)
    {
        const char *title = page_title(h->page);
        if(title && title[0] && h->title_cache != title)
        {
            h->title_cache = title;
            emit(h, WEBGLANCE_EVENT_TITLE_CHANGED, 0, title);
        }
        InvalidateRect(h->hwnd, nullptr, FALSE);
    }
}

static int load_html_internal(webglance_impl *h, const std::string &html,
                              const std::string &base_dir, const std::string &document_url,
                              bool notify_start)
{
    if(!h)
    {
        return -1;
    }

    h->last_error.clear();
    if(notify_start)
        emit(h, WEBGLANCE_EVENT_LOAD_STARTED, 0,
             document_url.empty() ? "about:blank" : document_url.c_str());
    h->html         = html;
    h->base_dir     = base_dir;
    h->document_url = document_url;

    std::string error;
    if(!create_page(h, h->html, h->base_dir, h->document_url, &error))
    {
        set_error(h, error.c_str());
        emit_load_finished(h, false, error);
        return -1;
    }
    emit_load_finished(h, true, "");
    return 0;
}

static std::string dir_of(const std::string &path)
{
    size_t slash = path.find_last_of("\\/");
    return slash == std::string::npos ? std::string() : path.substr(0, slash);
}

static std::wstring utf8_to_wide(const char *text)
{
    if(!text || !text[0]) return std::wstring();
    int len = MultiByteToWideChar(CP_UTF8, 0, text, -1, nullptr, 0);
    if(len <= 0) return std::wstring();
    std::wstring out((size_t) len, L'\0');
    MultiByteToWideChar(CP_UTF8, 0, text, -1, out.data(), len);
    out.resize((size_t) len - 1);
    return out;
}

static bool is_http_url(const char *text)
{
    return text && (_strnicmp(text, "http://", 7) == 0 || _strnicmp(text, "https://", 8) == 0);
}

static char ascii_lower(char c)
{
    return (c >= 'A' && c <= 'Z') ? (char) (c + ('a' - 'A')) : c;
}

static bool ci_word_at(const char *text, int len, int at, const char *word)
{
    int n = (int) std::strlen(word);
    if(at < 0 || at + n > len) return false;
    for(int i = 0; i < n; i++)
        if(ascii_lower(text[at + i]) != word[i]) return false;
    return true;
}

// Extract the charset from the response header or<meta>. Output is uniformly lowercase; if not found, return false.
// 从响应头或 <meta> 里抠 charset。输出统一小写，找不到返回 false。
static bool find_charset(const char *text, int len, std::string *out)
{
    if(!text || len <= 0 || !out) return false;
    for(int i = 0; i + 7 <= len; i++)
    {
        if(!ci_word_at(text, len, i, "charset")) continue;
        int j = i + 7;
        while(j < len && (text[j] == ' ' || text[j] == '\t')) j++;
        if(j >= len || text[j] != '=') continue;
        j++;
        while(j < len && (text[j] == ' ' || text[j] == '\t' || text[j] == '"' || text[j] == '\'')) j++;
        std::string value;
        while(j < len)
        {
            char c = ascii_lower(text[j]);
            if(!((c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '-' || c == '_' || c == '.'))
                break;
            value.push_back(c);
            j++;
        }
        if(value.size() >= 2)
        {
            *out = value;
            return true;
        }
    }
    return false;
}

// Convert non- UTF -8 document bytes to UTF -8; return an empty string on failure, and the caller retains the original bytes.
// 把非 UTF-8 的文档字节转成 UTF-8；失败返回空串，调用方保留原始字节。
static std::string decode_document_charset(const char *body, int len, const std::string &charset)
{
    if(!body || len <= 0) return std::string();

    int  out_len = 0;
    char err[128] = {0};
    char *utf8 = webglance_text_to_utf8(body, len, charset.c_str(), &out_len, err, (int) sizeof(err));
    if(!utf8)
    {
        if(err[0]) std::fprintf(stderr, "[host] 字符集解码失败（%s）：%s\n", charset.c_str(), err);
        return std::string();
    }

    std::string result(utf8, (size_t) out_len);
    std::free(utf8);
    std::fprintf(stderr, "[host] HTTP 文档按 %s 解码（%d → %d 字节）\n", charset.c_str(), len, out_len);
    return result;
}

// The directory of document URL used as the relative resource base; query strings/fragments are not included.
// 文档 URL 的目录，用于相对资源基准；查询串/片段不参与。
static std::string url_dir(const std::string &url)
{
    size_t end = url.find_first_of("?#");
    if(end == std::string::npos) end = url.size();
    size_t slash = url.rfind('/', end ? end - 1 : 0);
    const char *scheme = std::strstr(url.c_str(), "://");
    if(scheme && slash != std::string::npos && slash >= (size_t) (scheme - url.c_str()) + 3)
        return url.substr(0, slash);
    return url.substr(0, end);
}

// The background thread only performs fetching and charset decoding; it does not touch HWND, page, or callbacks.
// 后台线程只做抓取和 charset 解码；不碰 HWND、page、回调。
static int nav_is_canceled(void *ctx)
{
    return static_cast<nav_job *>(ctx)->cancel.load() ? 1 : 0;
}

// The background thread only records the latest progress and merges it into a single message. The callback is still sent on the UI thread.
// 后台线程只记录最新进度，合并成一条消息，回调仍在 UI 线程发。
static void nav_on_progress(void *ctx, long long received, long long total)
{
    nav_job *job = static_cast<nav_job *>(ctx);
    job->progress_received.store(received);
    job->progress_total.store(total);
    if(job->progress_pending.exchange(1) == 0) PostMessageW(job->hwnd, kNavProgress, 0, 0);
}

static void perform_nav_job(std::shared_ptr<nav_job> job)
{
    char *body = nullptr;
    char *headers = nullptr;
    char *final_raw = nullptr;
    int   len = 0;
    int   status = 0;
    char  request_error[256] = {0};

    int rc = mini_ele_http_request_cancelable(job->request.c_str(), "GET", nullptr, nullptr, 0,
                                              job->timeout_ms, &body, &len, &status, &headers,
                                              &final_raw, request_error, (int) sizeof(request_error),
                                              nav_is_canceled, job.get(), nav_on_progress, job.get());

    std::string html;
    std::string final_url;
    std::string error;
    bool ok = false;

    if(rc != 0 || status < 200 || status >= 300 || !body || len < 0)
    {
        char buf[512];
        if(rc == -2)
            std::snprintf(buf, sizeof(buf), "navigate: canceled (%s)", job->source.c_str());
        else
            std::snprintf(buf, sizeof(buf), "navigate: %s (HTTP %d, %s)", job->source.c_str(),
                          status, request_error[0] ? request_error : "request failed");
        error = buf;
    }
    else
    {
        final_url = (final_raw && final_raw[0]) ? final_raw : job->request;
        size_t fragment_at = job->source.find('#');
        if(fragment_at != std::string::npos && final_url.find('#') == std::string::npos)
            final_url += job->source.substr(fragment_at);

        std::string charset;
        bool declared = find_charset(headers, headers ? (int) std::strlen(headers) : 0, &charset);
        if(!declared || !webglance_text_encoding_supported(charset.c_str()))
        {
            int scan = len < 4096 ? len : 4096;
            declared = find_charset(body, scan, &charset);
        }

        if(declared && charset != "utf-8" && charset != "utf8")
        {
            std::string decoded = decode_document_charset(body, len, charset);
            if(!decoded.empty()) html.swap(decoded);
        }
        if(html.empty()) html.assign(body, (size_t) len);
        ok = true;
    }

    if(body) mini_ele_bytes_free(body);
    if(headers) mini_ele_bytes_free(headers);
    if(final_raw) mini_ele_bytes_free(final_raw);

    {
        std::lock_guard<std::mutex> lock(job->mu);
        job->ok        = ok;
        job->status    = status;
        job->html      = std::move(html);
        job->final_url = std::move(final_url);
        job->error     = std::move(error);
    }
    job->done.store(true);
    PostMessageW(job->hwnd, kNavDone, 0, 0);
}

// UI thread processes the crawl results. At this point, nav_thread has ended or is nearing its end.
// UI 线程处理抓取结果。此时 nav_thread 已经结束或已接近结束。
static void apply_nav_job(webglance_impl *h, const std::shared_ptr<nav_job> &job)
{
    std::string html;
    std::string final_url;
    std::string error;
    bool ok = false;
    int  status = 0;
    {
        std::lock_guard<std::mutex> lock(job->mu);
        ok        = job->ok;
        status    = job->status;
        html      = job->html;
        final_url = job->final_url;
        error     = job->error;
    }

    if(!ok)
    {
        if(error.empty())
        {
            char buf[512];
            std::snprintf(buf, sizeof(buf), "navigate: %s (HTTP %d)", job->source.c_str(), status);
            error = buf;
        }
        set_error(h, error.c_str());
        emit_load_finished(h, false, h->last_error);
        return;
    }

    if(html.empty()) html = "<html><body></body></html>";
    std::fprintf(stderr, "[host] 异步 HTTP 文档最终 URL：%s\n", final_url.c_str());
    load_html_internal(h, html, url_dir(final_url), final_url, false);
}

static std::string file_url_of(const std::string &path)
{
    if(path.size() >= 7 && _strnicmp(path.c_str(), "file://", 7) == 0) return path;
    std::string out = path;
    for(size_t i = 0; i < out.size(); i++) if(out[i] == '\\') out[i] = '/';
    if(out.size() >= 2 && out[1] == ':') return "file:///" + out;
    return "file:///" + out;
}

static int tick_events(webglance_impl *h, double now_ms)
{
    if(!h || !h->page) return 0;

    double t_tick = stage_stats_on() ? stage_now_ms() : 0.0;
    int dirty = page_tick(h->page, now_ms);
    if(stage_stats_on()) g_stage_tick += stage_now_ms() - t_tick;

    const char *title = page_title(h->page);
    if(title && h->title_cache != title)
    {
        h->title_cache = title ? title : "";
        emit(h, WEBGLANCE_EVENT_TITLE_CHANGED, 0, h->title_cache.c_str());
    }

    int count = page_console_count(h->page);
    if(count < h->console_seen) h->console_seen = 0;
    for(int i = h->console_seen; i < count; i++)
    {
        char line[2048];
        int  level = 0;
        if(page_console_line(h->page, i, line, (int) sizeof(line), &level))
            emit(h, WEBGLANCE_EVENT_CONSOLE, level, line);
    }
    h->console_seen = count;

    char nav_path[2048];
    char nav_url[2048];
    int  replace = 0;
    if(page_take_navigation(h->page, nav_path, (int) sizeof(nav_path), &replace, nav_url, (int) sizeof(nav_url)))
        emit(h, WEBGLANCE_EVENT_NAVIGATION, replace, nav_url[0] ? nav_url : nav_path);

    char reload_url[2048];
    if(page_take_reload(h->page, reload_url, (int) sizeof(reload_url)))
        emit(h, WEBGLANCE_EVENT_NAVIGATION, 2, reload_url);

    char new_tab[2048];
    if(page_take_new_tab(h->page, new_tab, (int) sizeof(new_tab)))
        emit(h, WEBGLANCE_EVENT_NEW_TAB, 0, new_tab);

    return dirty ? 1 : 0;
}

static void key_event(webglance_impl *h, WPARAM vk, bool down, LPARAM lp)
{
    if(!h || !h->page) return;

    char key[32] = {0};
    int  code = 0;
    switch(vk)
    {
    case VK_RETURN: key[0] = '\0'; std::strcpy(key, "Enter"); code = 13; break;
    case VK_ESCAPE: std::strcpy(key, "Escape"); code = 27; break;
    case VK_BACK:   std::strcpy(key, "Backspace"); code = 8; break;
    case VK_TAB:    std::strcpy(key, "Tab"); code = 9; break;
    case VK_DELETE: std::strcpy(key, "Delete"); code = 46; break;
    case VK_HOME:   std::strcpy(key, "Home"); code = 36; break;
    case VK_END:    std::strcpy(key, "End"); code = 35; break;
    case VK_PRIOR:  std::strcpy(key, "PageUp"); code = 33; break;
    case VK_NEXT:   std::strcpy(key, "PageDown"); code = 34; break;
    case VK_LEFT:   std::strcpy(key, "ArrowLeft"); code = 37; break;
    case VK_UP:     std::strcpy(key, "ArrowUp"); code = 38; break;
    case VK_RIGHT:  std::strcpy(key, "ArrowRight"); code = 39; break;
    case VK_DOWN:   std::strcpy(key, "ArrowDown"); code = 40; break;
    case VK_SPACE:  std::strcpy(key, " "); code = 32; break;
    default:
        if(vk >= 'A' && vk <= 'Z')
        {
            key[0] = (char) (vk + ('a' - 'A'));
            key[1] = '\0';
            code = (int) vk;
        }
        else if(vk >= '0' && vk <= '9')
        {
            key[0] = (char) vk;
            key[1] = '\0';
            code = (int) vk;
        }
        else
        {
            return;
        }
    }

    int mods = 0;
    if(GetKeyState(VK_SHIFT) & 0x8000) mods |= 1;
    if(GetKeyState(VK_CONTROL) & 0x8000) mods |= 2;
    if(GetKeyState(VK_MENU) & 0x8000) mods |= 4;
    if(GetKeyState(VK_LWIN) & 0x8000 || GetKeyState(VK_RWIN) & 0x8000) mods |= 8;
    int repeat = (lp & 0x40000000) ? 1 : 0;

    int prevented = 0;
    int changed = page_key(h->page, down ? 1 : 0, key, code, mods, repeat, &prevented);
    if(changed || prevented) InvalidateRect(h->hwnd, nullptr, FALSE);

    if(down && vk == VK_TAB && !prevented)
    {
        if(page_focus_step(h->page, (mods & 1) ? 1 : 0)) InvalidateRect(h->hwnd, nullptr, FALSE);
    }
}

static void char_event(webglance_impl *h, WPARAM wparam)
{
    if(!h || !h->page) return;
    wchar_t wc = (wchar_t) wparam;
    char    utf8[16] = {0};
    int     n = WideCharToMultiByte(CP_UTF8, 0, &wc, 1, utf8, (int) sizeof(utf8) - 1, nullptr, nullptr);
    if(n <= 0) return;
    utf8[n] = '\0';
    if(page_text_input(h->page, utf8)) InvalidateRect(h->hwnd, nullptr, FALSE);
}

static LRESULT CALLBACK child_proc(HWND hwnd, UINT msg, WPARAM wparam, LPARAM lparam)
{
    webglance_impl *h = handle_of(hwnd);
    if(msg == WM_NCCREATE)
    {
        CREATESTRUCTW *cs = reinterpret_cast<CREATESTRUCTW *>(lparam);
        SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(cs->lpCreateParams));
        h = reinterpret_cast<webglance_impl *>(cs->lpCreateParams);
    }

    switch(msg)
    {
    case WM_ERASEBKGND:
        return 1;

    case kNavDone:
        if(h && h->nav && h->nav->done.load())
        {
            if(h->nav_thread.joinable()) h->nav_thread.join();
            std::shared_ptr<nav_job> job = h->nav;
            h->nav.reset();
            apply_nav_job(h, job);
        }
        return 0;

    case kNavProgress:
        if(h && h->nav)
        {
            h->nav->progress_pending.store(0);
            long long received = h->nav->progress_received.load();
            long long total    = h->nav->progress_total.load();
            int percent = -1;
            if(total > 0)
            {
                percent = (int) (received * 100 / total);
                if(percent > 100) percent = 100;
                if(percent < 0) percent = 0;
            }
            char text[64];
            std::snprintf(text, sizeof(text), "%lld/%lld", received, total);
            emit(h, WEBGLANCE_EVENT_LOAD_PROGRESS, percent, text);
        }
        return 0;

    case WM_PAINT:
    {
        PAINTSTRUCT ps;
        HDC dc = BeginPaint(hwnd, &ps);
        render(h, dc);
        EndPaint(hwnd, &ps);
        return 0;
    }

    // Host screenshots/prints go here; PrintWindow (PW_CLIENTONLY) and WM_PRINTCLIENT will both be sent.
    // 宿主抓图/打印走这里；PrintWindow(PW_CLIENTONLY) 和 WM_PRINTCLIENT 都会到。
    case WM_PRINT:
    case WM_PRINTCLIENT:
        if(h) render(h, reinterpret_cast<HDC>(wparam));
        return 0;

    case WM_SIZE:
        if(h)
        {
            int w = LOWORD(lparam);
            int ht = HIWORD(lparam);
            if(w > 0 && ht > 0) resize_internal(h, w, ht);
        }
        return 0;

    case WM_TIMER:
        if(h)
        {
            int changed = tick_events(h, (double) GetTickCount64());
            if(changed) InvalidateRect(hwnd, nullptr, FALSE);
        }
        return 0;

    case WM_MOUSEMOVE:
        if(h && h->page)
        {
            int x = GET_X_LPARAM(lparam);
            int y = GET_Y_LPARAM(lparam);
            int changed = h->mouse_down ? page_mouse_drag(h->page, x, y) : page_mouse_move(h->page, x, y);
            if(changed) InvalidateRect(hwnd, nullptr, FALSE);

            TRACKMOUSEEVENT tme;
            tme.cbSize = sizeof(tme);
            tme.dwFlags = TME_LEAVE;
            tme.hwndTrack = hwnd;
            tme.dwHoverTime = 0;
            TrackMouseEvent(&tme);
        }
        return 0;

    case WM_MOUSELEAVE:
        if(h && h->page && page_mouse_leave(h->page)) InvalidateRect(hwnd, nullptr, FALSE);
        return 0;

    case WM_LBUTTONDOWN:
    case WM_LBUTTONDBLCLK:
    case WM_RBUTTONDOWN:
    case WM_MBUTTONDOWN:
        if(h && h->page)
        {
            SetFocus(hwnd);
            SetCapture(hwnd);
            h->mouse_down = true;
            int button = (msg == WM_RBUTTONDOWN) ? 2 : (msg == WM_MBUTTONDOWN ? 1 : 0);
            int clicks = (msg == WM_LBUTTONDBLCLK) ? 2 : 1;
            if(page_mouse_down_clicks(h->page, GET_X_LPARAM(lparam), GET_Y_LPARAM(lparam), button, clicks))
                InvalidateRect(hwnd, nullptr, FALSE);
        }
        return 0;

    case WM_LBUTTONUP:
    case WM_RBUTTONUP:
    case WM_MBUTTONUP:
        if(h && h->page)
        {
            int button = (msg == WM_RBUTTONUP) ? 2 : (msg == WM_MBUTTONUP ? 1 : 0);
            h->mouse_down = false;
            ReleaseCapture();
            if(page_mouse_up(h->page, GET_X_LPARAM(lparam), GET_Y_LPARAM(lparam), button))
                InvalidateRect(hwnd, nullptr, FALSE);
        }
        return 0;

    case WM_MOUSEWHEEL:
        if(h && h->page)
        {
            POINT pt;
            pt.x = GET_X_LPARAM(lparam);
            pt.y = GET_Y_LPARAM(lparam);
            ScreenToClient(hwnd, &pt);
            int delta = GET_WHEEL_DELTA_WPARAM(wparam);
            if(page_wheel(h->page, pt.x, pt.y, delta)) InvalidateRect(hwnd, nullptr, FALSE);
        }
        return 0;

    case WM_KEYDOWN:
    case WM_SYSKEYDOWN:
        if(wparam != VK_PROCESSKEY) key_event(h, wparam, true, lparam);
        return 0;

    case WM_KEYUP:
    case WM_SYSKEYUP:
        key_event(h, wparam, false, lparam);
        return 0;

    case WM_CHAR:
        char_event(h, wparam);
        return 0;

    case WM_SETCURSOR:
        if(h && h->page && LOWORD(lparam) == HTCLIENT)
        {
            int cursor = page_cursor(h->page);
            SetCursor(LoadCursor(nullptr, cursor == 1 ? IDC_HAND : (cursor == 2 ? IDC_IBEAM : IDC_ARROW)));
            return TRUE;
        }
        break;

    case WM_NCDESTROY:
        if(h) h->hwnd = nullptr;
        SetWindowLongPtrW(hwnd, GWLP_USERDATA, 0);
        return DefWindowProcW(hwnd, msg, wparam, lparam);
    }
    return DefWindowProcW(hwnd, msg, wparam, lparam);
}

static bool register_child_class()
{
    if(g_child_class) return true;
    WNDCLASSEXW wc;
    std::memset(&wc, 0, sizeof(wc));
    wc.cbSize        = sizeof(wc);
    wc.style         = CS_HREDRAW | CS_VREDRAW | CS_DBLCLKS;
    wc.lpfnWndProc   = child_proc;
    wc.hInstance     = GetModuleHandleW(nullptr);
    wc.hCursor       = LoadCursor(nullptr, IDC_ARROW);
    wc.hbrBackground = nullptr;
    wc.lpszClassName = kChildClass;
    g_child_class    = RegisterClassExW(&wc);
    return g_child_class != 0;
}
} // namespace

extern "C" {

WEBGLANCE_API webglance_t *webglance_create(void *parent_hwnd, const webglance_options *options,
                                            webglance_event_cb callback, void *user)
{
    if(!parent_hwnd || !IsWindow(reinterpret_cast<HWND>(parent_hwnd))) return nullptr;
    if(!register_child_class()) return nullptr;

    webglance_impl *h = new webglance_impl();
    h->callback = callback;
    h->user     = user;
    h->width    = (options && options->width > 0) ? options->width : 800;
    h->height   = (options && options->height > 0) ? options->height : 600;
    h->parser   = (options && options->parser == 2) ? 0 : 1;
    h->background = options ? options->background : 0;
    h->default_font_size = (options && options->default_font_size > 0) ? options->default_font_size : 16;
    h->http_timeout_ms = (options && options->http_timeout_ms > 0) ? options->http_timeout_ms : 15000;
    if(h->http_timeout_ms < 1000) h->http_timeout_ms = 1000;
    if(options && options->font_family && options->font_family[0]) h->font_family = options->font_family;

    h->hwnd = CreateWindowExW(0, kChildClass, L"webglance", WS_CHILD | WS_VISIBLE | WS_CLIPCHILDREN | WS_TABSTOP,
                              0, 0, h->width, h->height, reinterpret_cast<HWND>(parent_hwnd), nullptr,
                              GetModuleHandleW(nullptr), h);
    if(!h->hwnd)
    {
        delete h;
        return nullptr;
    }

    h->timer = SetTimer(h->hwnd, 1, 16, nullptr);
    h->full_paint = true;
    return reinterpret_cast<webglance_t *>(h);
}

WEBGLANCE_API void webglance_destroy(webglance_t *handle)
{
    webglance_impl *h = reinterpret_cast<webglance_impl *>(handle);
    if(!h) return;
    h->destroying = true;
    if(h->timer && h->hwnd) KillTimer(h->hwnd, h->timer);
    // Background fetching cannot touch the released impl; wait for a maximum of one http_timeout_ms.
    // 后台抓取不能碰已释放的 impl；最多等一个 http_timeout_ms。
    if(h->nav_thread.joinable()) h->nav_thread.join();
    h->nav.reset();
    if(h->hwnd) DestroyWindow(h->hwnd);
    if(h->page) page_destroy(h->page);
    h->page = nullptr;
    release_backbuffer(h);
    delete h;
}

WEBGLANCE_API void *webglance_hwnd(webglance_t *handle)
{
    webglance_impl *h = reinterpret_cast<webglance_impl *>(handle);
    return h ? (void *) h->hwnd : nullptr;
}

WEBGLANCE_API int webglance_load_html(webglance_t *handle, const char *html,
                                      const char *base_dir, const char *document_url)
{
    webglance_impl *h = reinterpret_cast<webglance_impl *>(handle);
    if(!h || !html)
    {
        set_error(h, "load_html: null handle or html");
        return -1;
    }
    return load_html_internal(h, std::string(html), base_dir ? base_dir : "",
                              document_url ? document_url : "", true);
}

WEBGLANCE_API int webglance_load_file(webglance_t *handle, const char *path)
{
    webglance_impl *h = reinterpret_cast<webglance_impl *>(handle);
    if(!h || !path || !path[0])
    {
        set_error(h, "load_file: null handle or path");
        return -1;
    }

    std::string text;
    FILE *f = _wfopen(utf8_to_wide(path).c_str(), L"rb");
    if(!f)
    {
        char err[512];
        std::snprintf(err, sizeof(err), "load_file: cannot open %s", path);
        set_error(h, err);
        return -1;
    }
    char buf[64 * 1024];
    size_t n;
    while((n = fread(buf, 1, sizeof(buf), f)) > 0) text.append(buf, n);
    fclose(f);

    std::string base = dir_of(path);
    std::string url  = file_url_of(path);
    return webglance_load_html(reinterpret_cast<webglance_t *>(h), text.c_str(),
                               base.empty() ? nullptr : base.c_str(), url.c_str());
}

WEBGLANCE_API int webglance_navigate_async(webglance_t *handle, const char *url)
{
    webglance_impl *h = reinterpret_cast<webglance_impl *>(handle);
    if(!h || !url || !url[0])
    {
        set_error(h, "navigate_async: null handle or url");
        return -1;
    }
    if(h->nav)
    {
        set_error(h, "navigate_async: an async navigation is already in flight");
        return -1;
    }
    if(!is_http_url(url))
    {
        char err[512];
        std::snprintf(err, sizeof(err), "navigate_async: only http(s), got %s", url);
        set_error(h, err);
        return -1;
    }

    std::string source(url);
    size_t fragment_at = source.find('#');
    std::shared_ptr<nav_job> job = std::make_shared<nav_job>();
    job->hwnd       = h->hwnd;
    job->source     = source;
    job->request    = fragment_at == std::string::npos ? source : source.substr(0, fragment_at);
    job->timeout_ms = h->http_timeout_ms;

    try
    {
        h->nav = job;
        h->nav_thread = std::thread(perform_nav_job, job);
    }
    catch(...)
    {
        h->nav.reset();
        set_error(h, "navigate_async: cannot start network thread");
        return -1;
    }

    emit(h, WEBGLANCE_EVENT_LOAD_STARTED, 0, source.c_str());
    return 0;
}

WEBGLANCE_API int webglance_is_loading(webglance_t *handle)
{
    webglance_impl *h = reinterpret_cast<webglance_impl *>(handle);
    return (h && h->nav) ? 1 : 0;
}

WEBGLANCE_API int webglance_cancel_navigation(webglance_t *handle)
{
    webglance_impl *h = reinterpret_cast<webglance_impl *>(handle);
    if(!h || !h->nav) return -1;
    h->nav->cancel.store(1);
    return 0;
}

WEBGLANCE_API int webglance_navigate(webglance_t *handle, const char *url)
{
    webglance_impl *h = reinterpret_cast<webglance_impl *>(handle);
    if(!h || !url || !url[0])
    {
        set_error(h, "navigate: null handle or url");
        return -1;
    }
    if(h->nav)
    {
        set_error(h, "navigate: an async navigation is already in flight");
        return -1;
    }
    if(!is_http_url(url))
    {
        char err[512];
        std::snprintf(err, sizeof(err), "navigate: only http(s), got %s", url);
        set_error(h, err);
        return -1;
    }

    std::string source(url);
    size_t fragment_at = source.find('#');
    std::string fragment = fragment_at == std::string::npos ? "" : source.substr(fragment_at);
    std::string request = fragment_at == std::string::npos ? source : source.substr(0, fragment_at);

    emit(h, WEBGLANCE_EVENT_LOAD_STARTED, 0, source.c_str());

    char *body = nullptr;
    char *headers = nullptr;
    char *final_raw = nullptr;
    int   len = 0;
    int   status = 0;
    char  request_error[256] = {0};
    // Stage 47: The top-level navigation also has the SameSite context, otherwise Strict/Lax cookies will be treated as
    // No context = full access"processing is inconsistent with behavior when not navigating.
    // 阶段47：顶层导航也带 SameSite 上下文，否则 Strict/Lax cookie 会按
    // “无上下文 = 全放行”处理，和不导航时行为不一致。
    mini_ele_cookie_set_context(request.c_str(), "GET", 1);
    int   rc = mini_ele_http_request(request.c_str(), "GET", nullptr, nullptr, 0,
                                     h->http_timeout_ms, &body, &len, &status, &headers,
                                     &final_raw, request_error, (int) sizeof(request_error));

    if(rc != 0 || status < 200 || status >= 300 || !body || len < 0)
    {
        char err[512];
        std::snprintf(err, sizeof(err), "navigate: %s (HTTP %d, %s)", url, status,
                      request_error[0] ? request_error : "request failed");
        set_error(h, err);
        emit_load_finished(h, false, h->last_error);
        if(body) mini_ele_bytes_free(body);
        if(headers) mini_ele_bytes_free(headers);
        if(final_raw) mini_ele_bytes_free(final_raw);
        return -1;
    }

    std::string final_url = (final_raw && final_raw[0]) ? final_raw : request;
    if(!fragment.empty() && final_url.find('#') == std::string::npos)
        final_url += fragment;

    std::string charset;
    bool declared = find_charset(headers, headers ? (int) std::strlen(headers) : 0, &charset);
    if(!declared || !webglance_text_encoding_supported(charset.c_str()))
    {
        int scan = len < 4096 ? len : 4096;
        declared = find_charset(body, scan, &charset);
    }

    std::string html;
    if(declared && charset != "utf-8" && charset != "utf8")
    {
        std::string decoded = decode_document_charset(body, len, charset);
        if(!decoded.empty()) html.swap(decoded);
    }
    if(html.empty()) html.assign(body, (size_t) len);

    mini_ele_bytes_free(body);
    if(headers) mini_ele_bytes_free(headers);
    if(final_raw) mini_ele_bytes_free(final_raw);

    std::fprintf(stderr, "[host] HTTP 文档最终 URL：%s（charset=%s）\n",
                 final_url.c_str(), charset.empty() ? "未声明" : charset.c_str());
    return load_html_internal(h, html, url_dir(final_url), final_url, false);
}

WEBGLANCE_API int webglance_resize(webglance_t *handle, int width, int height)
{
    webglance_impl *h = reinterpret_cast<webglance_impl *>(handle);
    if(!h || !h->hwnd) return -1;
    if(width <= 0 || height <= 0) return -1;
    SetWindowPos(h->hwnd, nullptr, 0, 0, width, height, SWP_NOMOVE | SWP_NOZORDER | SWP_NOACTIVATE);
    resize_internal(h, width, height);
    return 0;
}

WEBGLANCE_API int webglance_tick(webglance_t *handle, double now_ms)
{
    webglance_impl *h = reinterpret_cast<webglance_impl *>(handle);
    if(!h || !h->page) return 0;
    return tick_events(h, now_ms);
}

WEBGLANCE_API int webglance_eval(webglance_t *handle, const char *code,
                                 char *out, int out_cap, char *err, int err_cap)
{
    webglance_impl *h = reinterpret_cast<webglance_impl *>(handle);
    if(!h || !h->page)
    {
        if(err && err_cap > 0) std::snprintf(err, (size_t) err_cap, "no page loaded");
        return -1;
    }
    int rc = page_eval(h->page, code, out, out_cap, err, err_cap);
    if(rc == 0) InvalidateRect(h->hwnd, nullptr, FALSE);
    return rc;
}

WEBGLANCE_API const char *webglance_title(webglance_t *handle)
{
    webglance_impl *h = reinterpret_cast<webglance_impl *>(handle);
    return (h && h->page) ? page_title(h->page) : "";
}

WEBGLANCE_API const char *webglance_last_error(webglance_t *handle)
{
    webglance_impl *h = reinterpret_cast<webglance_impl *>(handle);
    return h ? h->last_error.c_str() : "";
}

WEBGLANCE_API void webglance_repaint(webglance_t *handle)
{
    webglance_impl *h = reinterpret_cast<webglance_impl *>(handle);
    if(!h) return;
    h->full_paint = true;
    if(h->hwnd) InvalidateRect(h->hwnd, nullptr, FALSE);
}

// End of the extern C linkage block
// extern "C" 链接块结束
}
