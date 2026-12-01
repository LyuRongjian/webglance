// Main.c - Only C master (rule R2/R12: only have main cycle and frame buffer here)
// main.c —— 唯一的 C 主程序（规矩 R2 / R12：只在这里拥有主循环和帧缓冲）

#define SDL_MAIN_HANDLED
#include <SDL3/SDL.h>

#include "page.h"
#include "render_olive.h"
#include "tray.h"
#include "ui_shell.h"
#include "native_win.h"
#include "net_win.h"
#include "crash.h"
#include "logsink.h"
#include "text_encoding.h"
#include "jit/jit_common.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <psapi.h>
#endif

#define DEFAULT_WIDTH 900
#define DEFAULT_HEIGHT 700

// Stage 17 48: the host side controlled by the original bridge window. SDL_Window Only in main.c,
// Js_dom Operation it through the forward call of native_win.
// 阶段17 第四十八片：原生桥窗口控制的宿主侧。SDL_Window 只在 main.c 里，
// js_dom 通过 native_win 的转发回调操作它。
static SDL_Window *g_bridge_win = NULL;

static int bridge_window_op(const char *op, int a, int b, const char *text)
{
    if(!g_bridge_win || !op) return 0;
    if(strcmp(op, "minimize") == 0) { SDL_MinimizeWindow(g_bridge_win); return 1; }
    if(strcmp(op, "maximize") == 0) { SDL_MaximizeWindow(g_bridge_win); return 1; }
    if(strcmp(op, "restore") == 0) { SDL_RestoreWindow(g_bridge_win); return 1; }
    if(strcmp(op, "focus") == 0) { SDL_RaiseWindow(g_bridge_win); return 1; }
    if(strcmp(op, "fullscreen") == 0)
        return SDL_SetWindowFullscreen(g_bridge_win, a ? SDL_WINDOW_FULLSCREEN : 0) == 0;
    if(strcmp(op, "setSize") == 0)
    {
        if(a <= 0 || b <= 0) return 0;
        return SDL_SetWindowSize(g_bridge_win, a, b) == 0;
    }
    if(strcmp(op, "setPosition") == 0)
        return SDL_SetWindowPosition(g_bridge_win, a, b) == 0;
    if(strcmp(op, "setTitle") == 0) { SDL_SetWindowTitle(g_bridge_win, text); return 1; }
    if(strcmp(op, "close") == 0)
    {
        SDL_Event ev;
        SDL_zero(ev);
        ev.type = SDL_EVENT_QUIT;
        return SDL_PushEvent(&ev) == 1;
    }
    if(strcmp(op, "isMaximized") == 0)
        return (SDL_GetWindowFlags(g_bridge_win) & SDL_WINDOW_MAXIMIZED) != 0;
    if(strcmp(op, "isFullscreen") == 0)
        return (SDL_GetWindowFlags(g_bridge_win) & SDL_WINDOW_FULLSCREEN) != 0;
    if(strcmp(op, "width") == 0 || strcmp(op, "height") == 0)
    {
        int w = 0, h = 0;
        SDL_GetWindowSize(g_bridge_win, &w, &h);
        return strcmp(op, "width") == 0 ? w : h;
    }
    return 0;
}

// Logs are produced in a single byte UTF -8 (source file: UTF -8, rule RULES.md).
// But the default code page for the Windows console is GBK (936), which does not match the time Chinese will show confusion Code
// (Practical phenomenon:"[main] document height = 1651 px"is shown as"[main] tracking Zippox = 1651 px".
// Three points in the process are shared with the same console.
// So if you cut the output code page once on startup, the entire process log can be read.
// 日志统一用 UTF-8 字节流输出（源文件即 UTF-8，规矩见 RULES.md）。
// 但 Windows 控制台默认代码页是 GBK(936)，两者对不上时中文会显示成乱码
// （实测现象："[main] 文档高度 = 1651 px" 被显示成 "[main] 追踪 榬榚害 = 1651 px"）。
// 进程里三处 printf/fprintf（main.c / page_litehtml.cpp / render_olive.c）共用同一个控制台，
// 所以只要在启动时切一次输出代码页，全进程的日志都可读。
static void log_init_console(void)
{
#ifdef _WIN32
    HWND con = GetConsoleWindow();
    if(con != NULL)
    {
        // Distribution: The control counter system will have its own black box when double-clicked exe.
        // GetConsoleProcessList Only one process (self) indicates that it was not started from shell,
        // Hides directly; from PowerShell /cmd at startup n > = 2, keep output.
        // 分发片：双击 exe 时控制台子系统会带一个只有自己的黑框。
        // GetConsoleProcessList 只有 1 个进程（自己）就说明不是从 shell 启动，
        // 直接隐藏；从 PowerShell/cmd 启动时 n>=2，保留输出。
        DWORD pids[8];
        DWORD n = GetConsoleProcessList(pids, 8);
        if(n <= 1) ShowWindow(con, SW_HIDE);
        SetConsoleOutputCP(CP_UTF8);
    }
#endif
}

// Diagnosis: Current Process Work Set (MB). Prints only --churn memory trends.
// 诊断用：当前进程工作集（MB）。只给 --churn 的内存走势打印用。
static double rss_mb(void)
{
#ifdef _WIN32
    PROCESS_MEMORY_COUNTERS pmc;
    if(GetProcessMemoryInfo(GetCurrentProcess(), &pmc, sizeof(pmc)))
        return (double) pmc.WorkingSetSize / 1048576.0;
#endif
    return 0.0;
}

static char *read_file(const char *path)
{
    FILE *f = fopen(path, "rb");
    if(!f) return NULL;
    fseek(f, 0, SEEK_END);
    long sz = ftell(f);
    fseek(f, 0, SEEK_SET);
    if(sz <= 0)
    {
        fclose(f);
        return NULL;
    }
    char *buf = (char *) malloc((size_t) sz + 1);
    if(!buf)
    {
        fclose(f);
        return NULL;
    }
    size_t got = fread(buf, 1, (size_t) sz, f);
    fclose(f);
    buf[got] = '\0';
    return buf;
}

// Stage 37: Top level documents may also come from http(s). Local files still go read_file; network documents Come on.
// Net_win An off-the-shelf WinHTTP entrance, where only a C string ending with a '0' copy of the response is used
// (page_create The reference is the C string). Timeout and script/fetch share 15 seconds.
// 阶段37：顶层文档也可能来自 http(s)。本地文件仍走 read_file；网络文档走
// net_win 现成的 WinHTTP 入口，这里只负责把响应体抄成以 '\0' 结尾的 C 字符串
// （page_create 的入参就是 C 字符串）。超时和脚本/fetch 共用 15 秒。
static int is_http_url(const char *s)
{
    return s && (strncmp(s, "http://", 7) == 0 || strncmp(s, "https://", 8) == 0);
}

static int ascii_lower(int c)
{
    return (c >= 'A' && c <= 'Z') ? c + ('a' - 'A') : c;
}

static int ci_word_at(const char *s, int len, int at, const char *word)
{
    int n = (int) strlen(word);
    if(at < 0 || at + n > len) return 0;
    for(int i = 0; i < n; i++)
        if(ascii_lower((unsigned char) s[at + i]) != word[i]) return 0;
    return 1;
}

// Queue charset values from the response header or <meta>, and move to lowercase. returns 1 = found.
// 从响应头或 <meta> 里抠 charset 值，统一转小写。返回 1 = 找到。
static int find_charset(const char *s, int len, char *out, int cap)
{
    if(!s || len <= 0 || cap <= 1) return 0;
    for(int i = 0; i + 7 <= len; i++)
    {
        if(!ci_word_at(s, len, i, "charset")) continue;
        int j = i + 7;
        while(j < len && (s[j] == ' ' || s[j] == '\t')) j++;
        if(j >= len || s[j] != '=') continue;
        j++;
        while(j < len && (s[j] == ' ' || s[j] == '\t' || s[j] == '"' || s[j] == '\'')) j++;
        int n = 0;
        while(j < len && n < cap - 1)
        {
            char c = (char) ascii_lower((unsigned char) s[j]);
            if(!((c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '-' || c == '_' || c == '.'))
                break;
            out[n++] = c;
            j++;
        }
        out[n] = '\0';
        return n >= 2;
    }
    return 0;
}

// Converts the non- UTF -8 document bytes to UTF -8. Failed to return NULL, caller keeps original bytes.
// 把非 UTF-8 文档字节转成 UTF-8。失败返回 NULL，调用方保留原始字节。
static char *decode_document_charset(const char *body, int len, const char *charset)
{
    if(!body || len <= 0 || !charset || !charset[0]) return NULL;

    int  out_len = 0;
    char err[128] = {0};
    char *u = webglance_text_to_utf8(body, len, charset, &out_len, err, (int) sizeof(err));
    if(!u)
    {
        if(err[0]) fprintf(stderr, "[main] 字符集解码失败（%s）：%s\n", charset, err);
        return NULL;
    }
    fprintf(stderr, "[main] HTTP 文档按 %s 解码（%d → %d 字节）\n", charset, len, out_len);
    return u;
}

static char *read_document(const char *loc, int *out_is_http, char *out_final, int final_cap)
{
    if(out_is_http) *out_is_http = 0;
    if(out_final && final_cap > 0) out_final[0] = '\0';
    if(!loc || !loc[0]) return NULL;
    if(!is_http_url(loc)) return read_file(loc);

    char *body    = NULL;
    char *headers = NULL;
    char *final_raw = NULL;
    int   len     = 0;
    int   status  = 0;
    char  err[256] = {0};
    // HTTP Requests cannot be accompanied by #sessions; document URL retains full string to location.href.
    // HTTP 请求不能带 #片段；文档 URL 仍保留完整串给 location.href。
    char req[2048] = {0};
    snprintf(req, sizeof req, "%s", loc);
    char *frag = strchr(req, '#');
    if(frag) *frag = '\0';
    // Stage 47: Command line top level navigation also carries SameSite context.
    // 阶段47：命令行顶层导航也带 SameSite 上下文。
    mini_ele_cookie_set_context(req, "GET", 1);
    int rc = mini_ele_http_request(req, "GET", NULL, NULL, 0, 15000, &body, &len, &status, &headers,
                                   &final_raw, err, (int) sizeof err);
    if(out_is_http) *out_is_http = 1;

    if(rc != 0 || status < 200 || status >= 300 || !body || len < 0)
    {
        fprintf(stderr, "[main] HTTP 文档读取失败：%s（%s，HTTP %d）\n", loc,
                err[0] ? err : "未知错误", status);
        if(body) mini_ele_bytes_free(body);
        if(headers) mini_ele_bytes_free(headers);
        if(final_raw) mini_ele_bytes_free(final_raw);
        return NULL;
    }

    // Phase 38: The final URL after reorientation is the location.href relative resource baseline of the document.
    // WinHTTP Swallow #sessions, where the original #1 is replaced (redirected target itself # not added).
    // 阶段38：重定向后的最终 URL 才是文档的 location.href 与相对资源基准。
    // WinHTTP 吞掉 #片段，这里把原 URL 的片段补回去（重定向目标自己带 # 时不补）。
    const char *hash = strchr(loc, '#');
    const char *final = (final_raw && final_raw[0]) ? final_raw : req;
    if(out_final && final_cap > 1)
    {
        if(hash && !strchr(final, '#'))
            snprintf(out_final, (size_t) final_cap, "%s%s", final, hash);
        else
            snprintf(out_final, (size_t) final_cap, "%s", final);
    }

    // Stage 38: Content-Type priority; read the <meta charset> before document 4 KB without it.
    // Only clear non- UTF -8 code transcodes, and unknown code keeps the original byte to avoid error.
    // 阶段38：Content-Type 优先；没有就看文档前 4 KB 的 <meta charset>。
    // 只对明确的非 UTF-8 编码转码，未知编码保留原字节，避免猜错。
    char charset[64] = {0};
    int  found       = find_charset(headers, headers ? (int) strlen(headers) : 0, charset, (int) sizeof charset);
    if(!found || !webglance_text_encoding_supported(charset))
    {
        int scan = len < 4096 ? len : 4096;
        found = find_charset(body, scan, charset, (int) sizeof charset);
    }
    if(found && strcmp(charset, "utf-8") != 0 && strcmp(charset, "utf8") != 0)
    {
        char *converted = decode_document_charset(body, len, charset);
        if(converted)
        {
            mini_ele_bytes_free(body);
            body = converted;
            len  = (int) strlen(body);
        }
    }

    char *buf = (char *) malloc((size_t) len + 1);
    if(!buf)
    {
        mini_ele_bytes_free(body);
        if(headers) mini_ele_bytes_free(headers);
        if(final_raw) mini_ele_bytes_free(final_raw);
        return NULL;
    }
    memcpy(buf, body, (size_t) len);
    buf[len] = '\0';
    mini_ele_bytes_free(body);
    if(headers) mini_ele_bytes_free(headers);
    if(final_raw) mini_ele_bytes_free(final_raw);
    fprintf(stderr, "[main] HTTP 文档最终 URL：%s（charset=%s）\n",
            (out_final && out_final[0]) ? out_final : req, charset[0] ? charset : "未声明");
    return buf;
}

static const char *FALLBACK_HTML =
    "<html><body style=\"margin:0;padding:24px;background:#f5f6f8;\">"
    "<div style=\"background:#ffffff;border-radius:10px;padding:20px;\">"
    "<h1 style=\"margin:0 0 12px 0;font-size:28px;color:#1f2329;\">webglance</h1>"
    "<p style=\"margin:0;font-size:16px;color:#4e5969;\">"
    "litehtml + olive.c + SDL3 渲染管线已启动。找不到 index.html，这是内置的兜底页面。"
    "</p></div></body></html>";

// Phase 6: Load a HTML and build a page. Window Start, F5 Reload, Ctrl+O Opens a common path.
// In case you write one in three places page_options (a field is missing and there's this weird thing like"reload and change".
// Successfully returns page,* html_out hands over source code (possessed after page resolution, caller responsible for release after page destruction).
// 阶段6：载入一份 HTML 并建页面。窗口启动、F5 重载、Ctrl+O 打开共用这一条路径，
// 免得三处各写一份 page_options（漏一个字段就会出现"重载后字体变了"这种怪事）。
// 成功返回 page，*html_out 交出源码（页面解析后仍持有它，调用方负责在销毁页面后释放）。
// Phase 6 / Phase 15, Film 3: Page Options are filled out here only once.
// Window start, F5 reload, Ctrl+O open, new tabs go, so there's no one to write.
// Page_options (missing a field leads to a strange"reloading of fonts.")
// 阶段6 / 阶段15 第三片：页面选项只在这里填一次。
// 窗口启动、F5 重载、Ctrl+O 打开、新标签页都走它，免得几处各写一份
// page_options（漏一个字段就会出现"重载后字体变了"这种怪事）。
// --hash specified initial #session (include #)
// --hash 指定的初始 #片段（含 #）
static char g_start_hash[256];
// --base-url specified baseline for the request (http(s)://host[:port])
// --base-url 指定的请求基准（http(s)://host[:port]）
static char g_start_base[512];

static void fill_page_options(page_options *opts, const char *path, int parser)
{
    memset(opts, 0, sizeof(*opts));
    // Automatically search system fonts
    // 自动查找系统字体
    opts->font_path         = NULL;
    opts->font_family       = "Microsoft YaHei";
    opts->default_font_size = 16;
    opts->background        = MKE_RGB(0xF5, 0xF6, 0xF8);
    opts->parser            = parser;

    // Stage 13, part two: Hand over the directory to the page layer. It wasn't filled in before, so...
    // 1 Relative picture cannot be solved at all; 2 fitch("data.json") this relative URL does not have a base directory.
    // Purely interconnected page rendering is the same (six old baseline runbacks verify this).
    // 阶段13 第二片：把 HTML 所在目录交给页面层。以前这条没填，导致
    // ① 相对图片根本解析不出来；② fetch("data.json") 这种相对 URL 没有基准目录。
    // 纯内联页面渲染不变（六张老基线复跑会验证这一点）。
    // Every page is too wasteful; the caller is"building the page first, running out."
    // 每页一份太浪费；调用方都是"先建成页，马上用完"
    static char base_dir_buf[512];
    base_dir_buf[0] = '\0';
    if(path && path[0])
    {
        if(is_http_url(path))
        {
            // HTTP The"directory"of the document is the last paragraph of URL before the query string/session does not count the path.
            // Example: http://host/a/b.html?x=1#h → http://host/a。
            // HTTP 文档的“目录”是 URL 的最后一段之前，查询串/片段不算路径。
            // 例：http://host/a/b.html?x=1#h → http://host/a。
            size_t      end    = strcspn(path, "?#");
            const char *scheme = strstr(path, "://");
            const char *slash  = NULL;
            for(const char *q = path; q < path + end; q++)
                if(*q == '/') slash = q;
            if(scheme && slash && slash >= scheme + 3)
            {
                size_t n = (size_t)(slash - path);
                if(n > 0 && n < sizeof base_dir_buf) memcpy(base_dir_buf, path, n);
            }
        }
        else
        {
            // Windows path separator: backslash
            // Windows 路径分隔符：反斜杠
            const char *slash_win   = strrchr(path, 0x5C);
            // Path separator: forward slash
            // 路径分隔符：正斜杠
            const char *slash_posix = strrchr(path, 0x2F);

            const char *slash = slash_posix;
            if(slash_win && (!slash || slash_win > slash)) slash = slash_win;
            if(slash)
            {
                size_t n = (size_t)(slash - path);
                if(n > 0 && n < sizeof base_dir_buf) memcpy(base_dir_buf, path, n);
            }
        }
    }
    if(base_dir_buf[0]) opts->base_dir = base_dir_buf;
    // Stage 29: The document itself is absolute URL for location.href uses (Eruda sources by which the source code is extracted).
    // Base_dir remains a directory, with two separate items; path is empty (pure interlink/self-check).
    // Stage 37: HTTP Documents to be kept in full URL, not to be folded from fullpath
    // "http://host/a.html"becomes"C:... \http: \host\ a.html").
    // 阶段29：文档自身的绝对 URL，给 location.href 用（Eruda sources 靠它取源码）。
    // base_dir 仍是目录，两件事分开；path 为空（纯内联/自检）就不填。
    // 阶段37：HTTP 文档直接保留完整 URL，不再拿 _fullpath 去折（那会把
    // "http://host/a.html" 变成 "C:\...\http:\host\a.html"）。
    static char doc_url_buf[2048];
    doc_url_buf[0] = '\0';
    if(path && path[0])
    {
        if(is_http_url(path))
        {
            snprintf(doc_url_buf, sizeof doc_url_buf, "%s", path);
            opts->document_url = doc_url_buf;
        }
        else
        {
            char abs[900] = {0};
            if(_fullpath(abs, path, (int) sizeof abs) != NULL)
            {
                char *q = abs;
                while(*q)
                {
                    if(*q == '\\') *q = '/';
                    q++;
                }
                snprintf(doc_url_buf, sizeof doc_url_buf, "file:///%s", abs);
                opts->document_url = doc_url_buf;
            }
        }
    }
    // --hash only works on the first page after start-up; follow-up navigation/reload by document URL with its own # clip,
    // Otherwise, #/foo on page A will be forced into page B (phase 34 actually stepped on).
    // --hash 只作用于启动后的第一页；后续导航/重载由文档 URL 自己带 #片段，
    // 否则 A 页的 #/foo 会被硬塞进 B 页（阶段34 实测踩到）。
    static char initial_hash_buf[256];
    initial_hash_buf[0] = '\0';
    if(g_start_hash[0])
    {
        snprintf(initial_hash_buf, sizeof initial_hash_buf, "%s", g_start_hash);
        g_start_hash[0] = '\0';
    }
    opts->initial_hash = initial_hash_buf[0] ? initial_hash_buf : NULL;
    opts->request_base = g_start_base[0] ? g_start_base : NULL;
}

// Window-state-to-state crash alert (see value conditions in Main)
// 窗口态才弹原生崩溃提示（见 main 里的赋值条件）
static int g_crash_gui = 0;
// --crash-test-late: When the page is loaded and the spontaneous collapse is used to verify that the"stage"in the crash report is updated
// --crash-test-late：等页面加载完再主动崩，用来验证崩溃报告里的「阶段」会更新
static int crash_late = 0;

static page_t *load_page(const char *path, int width, int height, int parser, char **html_out);

// Stage 34: and load_page same path, but replace location.href with the completeness of navigation URL
// (preserve ? query#hash; page layer will itself remove search/hash).
// 阶段34：和 load_page 同一条路，但把 location.href 换成导航带来的完整 URL
// （保留 ?query#hash；page 层会自己拆出 search/hash）。
static page_t *load_page_doc(const char *path, int width, int height, int parser,
                             const char *document_url, int doc_history_len, char **html_out)
{
    char final_url[2048] = {0};
    char *html = read_document(path, NULL, final_url, (int) sizeof final_url);
    if(!html) fprintf(stderr, "[main] 读取 %s 失败，改用内置兜底页面\n", path ? path : "(空)");

    const char *text = html ? html : FALLBACK_HTML;
    const char *effective = final_url[0] ? final_url : path;

    page_options opts;
    fill_page_options(&opts, effective, parser);
    // Phase 38: HTTP Redirected final_url overwhelming the raw URL navigational intake;
    // Local document is still complete with the caller document_url (retain ? query#hash).
    // 阶段38：HTTP 重定向后的 final_url 覆盖导航传入的原始 URL；
    // 本地文档仍用调用方给的完整 document_url（保留 ?query#hash）。
    if(final_url[0]) opts.document_url = final_url;
    else if(document_url && document_url[0]) opts.document_url = document_url;
    opts.doc_history_len = doc_history_len;

    page_t *page = page_create(text, width, height, &opts);
    if(!page)
    {
        free(html);
        return NULL;
    }
    if(html_out) *html_out = html;
    else free(html);
    fprintf(stderr, "[main] 载入 %s（标题：%s，URL：%s）\n", effective ? effective : "(空)", page_title(page),
            opts.document_url && opts.document_url[0] ? opts.document_url : "(默认)");
    return page;
}

static page_t *load_page(const char *path, int width, int height, int parser, char **html_out)
{
    char final_url[2048] = {0};
    char *html = read_document(path, NULL, final_url, (int) sizeof final_url);
    if(!html) fprintf(stderr, "[main] 读取 %s 失败，改用内置兜底页面\n", path ? path : "(空)");

    const char *text = html ? html : FALLBACK_HTML;
    const char *effective = final_url[0] ? final_url : path;

    page_options opts;
    fill_page_options(&opts, effective, parser);

    page_t *page = page_create(text, width, height, &opts);
    if(!page)
    {
        free(html);
        return NULL;
    }
    if(html_out) *html_out = html;
    else free(html);
    fprintf(stderr, "[main] 载入 %s（标题：%s）\n", effective ? effective : "(空)", page_title(page));

    // Phase 27: Crash diagnosis -1 Put"where to stop now"in the context of the report;
    // 2 Each process only hints at the last crash (check, report in its own form).
    // 阶段27：崩溃诊断——① 把"现在停在哪个页面"写进报告上下文；
    // ② 每个进程只提示一次上次崩溃（提示完就 ack，报告本体留着）。
    {
        char phase[600];
        snprintf(phase, sizeof phase, "页面已加载：%s", path && path[0] ? path : "（内置兜底页）");
        crash_set_phase(phase);
    }
    {
        static int notice_done = 0;
        if(!notice_done)
        {
            notice_done = 1;
            char name[260];
            if(crash_pending(name, (int) sizeof name))
            {
                char line[480];
                snprintf(line, sizeof line,
                         "[崩溃] 上次异常退出留下的报告：%s（--crash-last 查看全文）", name);
                page_console_push(page, line, 2);
                fprintf(stderr, "%s\n", line);
                if(g_crash_gui) crash_notice_gui(name);
                crash_ack();
            }
        }
    }
    // --crash-test-late: all pages are loaded before collapse.
    // --crash-test-late：页面都加载完了才崩，报告里的「阶段」应该是下面这一行
    if(crash_late) crash_test_null();

    return page;
}

// Phase 6: Window title follows `<title>`; go; without title --title or"webglance"
// 阶段6：窗口标题跟着 `<title>` 走；没写标题就用 --title 或 "webglance"
static void apply_window_title(SDL_Window *win, page_t *page, const char *fallback)
{
    const char *t = page ? page_title(page) : "";
    SDL_SetWindowTitle(win, (t && t[0]) ? t : fallback);
}

// - -------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------
// Multiple labels = multiple pages, each page carries its own JS engine (which is already the case).
// Activity labels are always represented by three variables, more than 100 places in the window cycle
// Page * (page,...) does not have to change the sentence - toggle the label only to change the three variables.
// ------------------------- 阶段15 第三片：多标签 -------------------------
// 多标签 = 多个 page，每个 page 自带一套 JS 引擎（本来就是这样）。
// 活动标签始终由 page/html/cur_path 三个变量指代，窗口循环里那一百多处
// page_*(page, ...) 一句都不必改——切换标签只是把这三个变量换个指法。

// New tab: Inside one page, no disk. Ctrl+T /"+"when new,
// The new label does not depend on the existence of a file in the work directory.
// 新标签页：内置一页，不读磁盘。Ctrl+T / "+" 新建时用它，
// 免得"新建标签"要依赖工作目录里恰好存在某个文件。
static const char *k_blank_page =
    "<!DOCTYPE html><html><head><meta charset=\"utf-8\"><title>新标签页</title>"
    "<style>body{margin:0;background:#20242b;color:#c9d1d9;font-family:\"Microsoft YaHei\",sans-serif}"
    ".wrap{max-width:660px;margin:90px auto;padding:0 24px}"
    "h1{font-size:24px;margin:0 0 14px}p{font-size:14px;line-height:1.9;color:#8b949e}"
    "kbd{background:#30363d;border:1px solid #444c56;border-radius:3px;padding:1px 5px;font-size:12px;color:#c9d1d9}"
    ".box{margin-top:28px;padding:18px;border:1px dashed #444c56;border-radius:8px;color:#8b949e;font-size:13px}"
    "</style></head><body><div class=\"wrap\"><h1>新标签页</h1>"
    "<p>把一个 HTML 文件拖进窗口，它会在新标签里打开。</p>"
    "<p>Ctrl+T 新建　Ctrl+W 关闭当前　Ctrl+Tab 轮换　F5 重载　Ctrl+Q 退出</p>"
    "<div class=\"box\">这一页是程序内置的，不来自磁盘。所以哪怕拖进来的文件读失败，窗口里也总有东西可看。</div>"
    "</div></body></html>";

#define TAB_MAX 6

typedef struct tab_slot
{
    page_t *page;
    // Source code for this page (F5 parsing); path is empty = embedded blank page
    // 这一页的源码（F5 重新解析用）；path 为空 = 内置空白页
    char   *html;
    char    path[1024];
    // Stage 35: Mark your own document-level history (cross-document back/forward).
    // Only URL; the history.state of the old document follows JS engine destruction, not recovery across the document.
    // 阶段35：标签自己的文档级历史（跨文档 back/forward 用）。
    // 只存 URL；旧文档的 history.state 随 JS 引擎销毁，不跨文档恢复。
    int     hist_count;
    int     hist_index;
    char    hist_urls[16][2048];
} tab_slot;

static void tab_slot_drop(tab_slot *s)
{
    if(!s) return;
    if(s->page) page_destroy(s->page);
    free(s->html);
    s->page = NULL;
    s->html = NULL;
    s->path[0] = '\0';
}

// Inserts a label at the att position (relation) Full of 0, callers are responsible for destroying the unplugged.
// 在第 at 个位置插一个标签（后面的顺移）。满了返回 0，调用方负责销毁没插进去的那个。
static int tab_insert(tab_slot *tabs, int *count, int at, page_t *page, char *html, const char *path)
{
    if(!tabs || !count || !page) return 0;
    if(*count >= TAB_MAX) return 0;
    if(at < 0) at = 0;
    if(at > *count) at = *count;
    for(int i = *count; i > at; --i) tabs[i] = tabs[i - 1];
    tabs[at].page = page;
    tabs[at].html = html;
    snprintf(tabs[at].path, sizeof tabs[at].path, "%s", path ? path : "");
    tabs[at].hist_count = 0;
    tabs[at].hist_index = 0;
    (*count)++;
    return 1;
}

// Delete the idx. returns the new activity subscript; returns -1 (one blank page added by the caller) is deleted.
// 删第 idx 个。返回新的活动下标；删空了返回 -1（调用方补一个空白页）。
static int tab_remove(tab_slot *tabs, int *count, int idx, int active)
{
    if(!tabs || !count || idx < 0 || idx >= *count) return active;

    tab_slot_drop(&tabs[idx]);
    for(int i = idx; i + 1 < *count; ++i) tabs[i] = tabs[i + 1];
    (*count)--;
    tabs[*count].page = NULL;
    tabs[*count].html = NULL;
    tabs[*count].path[0] = '\0';

    if(*count == 0) return -1;
    if(active > idx) active--;
    if(active >= *count) active = *count - 1;
    if(active < 0) active = 0;
    return active;
}

// Stage 35: Document-level history stack operation. Stack only URL, separate by label; cap 16,
// Full of old ones. index points to the current document.
// 阶段35：文档级历史的栈操作。栈只存 URL，按标签独立；上限 16，
// 满了丢最旧一条。index 指向当前文档。
static void doc_url_for_path(const char *path, char *out, int cap)
{
    out[0] = '\0';
    if(!path || !path[0]) return;
    if(is_http_url(path))
    {
        snprintf(out, (size_t) cap, "%s", path);
        return;
    }
    char abs[900] = {0};
    if(_fullpath(abs, path, (int) sizeof abs) == NULL) return;
    char *q = abs;
    while(*q)
    {
        if(*q == '\\') *q = '/';
        q++;
    }
    snprintf(out, (size_t) cap, "file:///%s", abs);
}

// Stage 37: The document URL is stored in the historical stack/new label, and is no longer used as a local path.
// Http(s) as it is handed over to load_page_doc; file:/// is only left page_url_to_path to solve the cost path.
// 阶段37：历史栈/新标签里存的是文档 URL，不再一律当本地路径。
// http(s) 原样交给 load_page_doc；file:/// 才走 page_url_to_path 解成本地路径。
static int doc_target_for_url(const char *url, char *out, int cap)
{
    if(!url || !url[0]) return 0;
    if(is_http_url(url))
    {
        snprintf(out, (size_t) cap, "%s", url);
        return 1;
    }
    return page_url_to_path(url, out, cap);
}

static void hist_reset(tab_slot *t, const char *url)
{
    if(!t) return;
    t->hist_count = 0;
    t->hist_index = 0;
    if(url && url[0])
    {
        snprintf(t->hist_urls[0], sizeof t->hist_urls[0], "%s", url);
        t->hist_count = 1;
    }
}

static void hist_replace_current(tab_slot *t, const char *url)
{
    if(!t || !url || !url[0]) return;
    if(t->hist_count <= 0)
    {
        hist_reset(t, url);
        return;
    }
    if(t->hist_index < 0 || t->hist_index >= t->hist_count) t->hist_index = t->hist_count - 1;
    snprintf(t->hist_urls[t->hist_index], sizeof t->hist_urls[0], "%s", url);
}

static void hist_push(tab_slot *t, const char *url, int replace)
{
    if(!t || !url || !url[0]) return;
    if(t->hist_count <= 0)
    {
        hist_reset(t, url);
        return;
    }
    if(replace)
    {
        hist_replace_current(t, url);
        // New Navigator Drop Forward Entry
        // 新导航丢掉前进条目
        t->hist_count = t->hist_index + 1;
        return;
    }
    // New Navigator Drop Forward Entry
    // 新导航丢掉前进条目
    t->hist_count = t->hist_index + 1;
    if(t->hist_count >= (int) (sizeof t->hist_urls / sizeof t->hist_urls[0]))
    {
        memmove(t->hist_urls[0], t->hist_urls[1], sizeof t->hist_urls[0] * 15);
        t->hist_count = 15;
        if(t->hist_index > 0) t->hist_index--;
    }
    snprintf(t->hist_urls[t->hist_count], sizeof t->hist_urls[0], "%s", url);
    t->hist_count++;
    t->hist_index = t->hist_count - 1;
}

static int hist_move(tab_slot *t, int delta)
{
    if(!t || delta == 0 || t->hist_count <= 1) return 0;
    int target = t->hist_index + delta;
    if(target < 0 || target >= t->hist_count) return 0;
    t->hist_index = target;
    return 1;
}

static page_t *make_blank_page(int width, int height, int parser, char **html_out)
{
    char *html = (char *) malloc(strlen(k_blank_page) + 1);
    if(!html) return NULL;
    memcpy(html, k_blank_page, strlen(k_blank_page) + 1);

    page_options opts;
    fill_page_options(&opts, NULL, parser);
    page_t *p = page_create(k_blank_page, width, height, &opts);
    if(!p)
    {
        free(html);
        return NULL;
    }
    if(html_out) *html_out = html;
    else free(html);
    return p;
}

// Phase 12: SDL Key key key key key key with keycode.
// SDL3 Keycode of letters/numbers is ASCII (SDLK_A = = 'a'), so printable characters need not be listed individually;
// Special keys (Enter/Esc/Performance...) press the name DOM for the old number of the keyCode for the browser.
// Return value points to the static buffer,** only to the next call** (deactivated caller).
// 阶段12：SDL 键 → DOM 的 key 名与 keyCode。
// SDL3 里字母/数字的 keycode 就是 ASCII（SDLK_A == 'a'），所以可打印字符不必逐个列举；
// 特殊键（Enter/Esc/方向键/功能键…）按 DOM 的命名来，keyCode 取浏览器那套老编号。
// 返回值指向静态缓冲，**只保留到下一次调用**（调用方用完即弃）。
static const char *dom_key_name(SDL_Keycode k, int *code_out)
{
    static char buf[8];
    static char one[2];

    *code_out = 0;
    switch(k)
    {
    case SDLK_RETURN:
    case SDLK_KP_ENTER: *code_out = 13; return "Enter";
    case SDLK_ESCAPE: *code_out = 27; return "Escape";
    case SDLK_BACKSPACE: *code_out = 8; return "Backspace";
    case SDLK_TAB: *code_out = 9; return "Tab";
    case SDLK_SPACE: *code_out = 32; return " ";
    case SDLK_DELETE: *code_out = 46; return "Delete";
    case SDLK_LEFT: *code_out = 37; return "ArrowLeft";
    case SDLK_UP: *code_out = 38; return "ArrowUp";
    case SDLK_RIGHT: *code_out = 39; return "ArrowRight";
    case SDLK_DOWN: *code_out = 40; return "ArrowDown";
    case SDLK_HOME: *code_out = 36; return "Home";
    case SDLK_END: *code_out = 35; return "End";
    case SDLK_PAGEUP: *code_out = 33; return "PageUp";
    case SDLK_PAGEDOWN: *code_out = 34; return "PageDown";
    case SDLK_LSHIFT:
    case SDLK_RSHIFT: *code_out = 16; return "Shift";
    case SDLK_LCTRL:
    case SDLK_RCTRL: *code_out = 17; return "Control";
    case SDLK_LALT:
    case SDLK_RALT: *code_out = 18; return "Alt";
    default: break;
    }

    if(k >= SDLK_F1 && k <= SDLK_F12)
    {
        int n = (int) (k - SDLK_F1) + 1;
        snprintf(buf, sizeof buf, "F%d", n);
        // F1 key code number is 112
        // F1 键码为 112
        *code_out = 111 + n;
        return buf;
    }
    // Small keyboard: Hand it to dom_key_from_keypad (where the sentence is to be awarded NumLock, see the note to the function).
    // This used to be the"k > = SDLK_KP_0 & k & & & & & & & < SDLK_KP_9"scope judgement -- SDLK_KP_1 KP_9 is 0x59 ~ 0x61,
    // And SDLK_KP_0 is 0x62,** reverse**, so 1-9 is all missed, only 0 is available, all small keyboard numbers are unnamed.
    // 小键盘：交给 dom_key_from_keypad（那里要判 NumLock，见该函数的注释）。
    // 曾经这里是 "k >= SDLK_KP_0 && k <= SDLK_KP_9" 的范围判断——SDLK_KP_1..KP_9 是 0x59~0x61，
    // 而 SDLK_KP_0 是 0x62，**倒序**，于是 1~9 全被漏掉、只剩 0 能进，小键盘数字一律 Unidentified。
    if(k >= 'a' && k <= 'z')
    {
        one[0] = (char) k;
        one[1] = '\0';
        *code_out = 'A' + (int) (k - 'a');
        return one;
    }
    if(k >= '0' && k <= '9')
    {
        one[0] = (char) k;
        one[1] = '\0';
        *code_out = (int) k;
        return one;
    }
    // Punctuation: Directly when key is used, keycode does not guess.
    // 标点：直接当 key 用，keyCode 不猜（浏览器给的是 VK 那套，不强求）
    if(k > 0x20 && k < 0x7f)
    {
        one[0] = (char) k;
        one[1] = '\0';
        return one;
    }
    return "Unidentified";
}

// Stage 12, three: small keyboard. Two rules:
// 1 SDLK_KP_0. KP_9 is in reverse** (KP_1 = 0x59... KP_9 = 0x61, KP_0 = 0x62),
// Using"k > = SDLK_KP_0 & k < = SDLK_KP_9", the range judgement will leave 1 ~9 completely out -- and replace it with a visible table.
// 2 NumLock Small keyboards when closed are not numbers, but direction/editing keys (browsers of the same calibre). So here's the place to read.
// And it has to be decided before dom_key_name.
// The"down/left"injected was actually KP_2 / KP_4, and the table was turned correctly.
// 阶段12 第三片：小键盘。两条规矩：
// ① SDLK_KP_0..KP_9 的数值是**倒序**的（KP_1=0x59 … KP_9=0x61，KP_0=0x62），
// 用 "k >= SDLK_KP_0 && k <= SDLK_KP_9" 这种范围判断会把 1~9 全漏掉——改成显式表。
// ② NumLock 关着时小键盘不是数字，而是方向键/编辑键（浏览器同口径）。所以这里要读修饰位，
// 而且必须在 dom_key_name 之前判（那边一律把 KP_x 当数字）。
// 顺带解决验收工具的老问题：CU 注入的 "down/left" 其实就是 KP_2/KP_4，走这张表才翻得对。
static const char *dom_key_from_keypad(SDL_Keycode k, int *code_out)
{
    static const struct
    {
        SDL_Keycode kc;
        const char *digit;
        int         dcode;
        const char *nav;
        int         ncode;
    } m[] = {
        {SDLK_KP_0, "0", 48, "Insert", 45},
        {SDLK_KP_1, "1", 49, "End", 35},
        {SDLK_KP_2, "2", 50, "ArrowDown", 40},
        {SDLK_KP_3, "3", 51, "PageDown", 34},
        {SDLK_KP_4, "4", 52, "ArrowLeft", 37},
        {SDLK_KP_5, "5", 53, "Unidentified", 0},
        {SDLK_KP_6, "6", 54, "ArrowRight", 39},
        {SDLK_KP_7, "7", 55, "Home", 36},
        {SDLK_KP_8, "8", 56, "ArrowUp", 38},
        {SDLK_KP_9, "9", 57, "PageUp", 33},
    };
    for(size_t i = 0; i < sizeof m / sizeof m[0]; i++)
    {
        if(m[i].kc != k) continue;
        if(SDL_GetModState() & SDL_KMOD_NUM)
        {
            *code_out = m[i].dcode;
            return m[i].digit;
        }
        *code_out = m[i].ncode;
        return m[i].nav;
    }
    return NULL;
}
// Phase 12: Turn one SDL keyboard event to DOM key.
// Press Keycode to flip (normal keyboard); press **physical scancode** under -
// Auto-injecting (the virtual key code is not in the map of SDL) and some input methods will make Keycode become
// No point 0, the first window check hit it: the"Unidentified".
// 阶段12：把一次 SDL 键盘事件翻成 DOM 的 key。
// 先按 keycode 翻（正常键盘走这条）；翻不出来时按**物理 scancode** 兜底——
// 自动化注入（SendInput 的虚拟键码不在 SDL 的映射表里）与某些输入法会让 keycode 变成
// 无意义的 0，第一次窗口验收就撞上了：方向键报 "Unidentified"。
static const char *dom_key_from_sdl(const SDL_KeyboardEvent *ke, int *code_out)
{
    // The small keyboard turns first: NumLock When it closes it is not a number, it is a directional/editing key (the browser is of the same calibre).
    // 小键盘先翻：NumLock 关着时它不是数字，而是方向键/编辑键（浏览器同口径）。
    {
        const char *kp = dom_key_from_keypad(ke->key, code_out);
        if(kp) return kp;
    }

    const char *n = dom_key_name(ke->key, code_out);
    if(strcmp(n, "Unidentified") != 0) return n;

    switch(ke->scancode)
    {
    case SDL_SCANCODE_UP: *code_out = 38; return "ArrowUp";
    case SDL_SCANCODE_DOWN: *code_out = 40; return "ArrowDown";
    case SDL_SCANCODE_LEFT: *code_out = 37; return "ArrowLeft";
    case SDL_SCANCODE_RIGHT: *code_out = 39; return "ArrowRight";
    case SDL_SCANCODE_HOME: *code_out = 36; return "Home";
    case SDL_SCANCODE_END: *code_out = 35; return "End";
    case SDL_SCANCODE_PAGEUP: *code_out = 33; return "PageUp";
    case SDL_SCANCODE_PAGEDOWN: *code_out = 34; return "PageDown";
    case SDL_SCANCODE_INSERT: *code_out = 45; return "Insert";
    case SDL_SCANCODE_DELETE: *code_out = 46; return "Delete";
    case SDL_SCANCODE_KP_ENTER: *code_out = 13; return "Enter";
    default: break;
    }
    if(ke->scancode >= SDL_SCANCODE_F1 && ke->scancode <= SDL_SCANCODE_F12)
        return dom_key_name(SDLK_F1 + (ke->scancode - SDL_SCANCODE_F1), code_out);

    // I can't really turn it out: leave a one-time log, so that every time I press a button, I don't brush it.
    // 真的翻不出来：留一次性日志，免得每次按键都刷屏，也方便下次一眼看出是哪个键
    {
        static SDL_Keycode last = 0;
        if(ke->key != last)
        {
            last = ke->key;
            fprintf(stderr, "[main] 未知键：keycode 0x%x scancode %d（JS 收到 Unidentified）\n",
                    (unsigned) ke->key, (int) ke->scancode);
        }
    }
    *code_out = 0;
    return "Unidentified";
}

// Stage 12: The key (F5/Ctrl+O / Ctrl+Q) which the shell ate itself will be swallowed together with its keyup.
// If you don't swallow it, the page will receive"keyup without keydown"-- this is not going to happen in the browser.
// Only the most recent 8 buttons are saved: the key is paired and the depth does not exceed the number of keys held in hand.
// 阶段12：外壳自己吃掉的按键（F5 / Ctrl+O / Ctrl+Q），要连它的 keyup 一起吞掉。
// 不吞的话页面会收到"没有 keydown 的 keyup"——浏览器里不会出现这种不成对的事件。
// 只存最近 8 个按下的键就够：按键成对来，深度不会超过手上按住的键数。
static SDL_Keycode g_swallow[8];
static int         g_swallow_n = 0;

static void swallow_key(SDL_Keycode k)
{
    if(g_swallow_n < (int) (sizeof g_swallow / sizeof g_swallow[0])) g_swallow[g_swallow_n++] = k;
}

static int swallow_consume(SDL_Keycode k)
{
    for(int i = 0; i < g_swallow_n; i++)
    {
        if(g_swallow[i] != k) continue;
        g_swallow[i] = g_swallow[--g_swallow_n];
        return 1;
    }
    return 0;
}

// Stage 6: Ctrl+O / Panel"Open"go file dialogue box (SDL3 native, stepback)
// The echo only saves the path, and the real load is done in the main cycle -- not in the event pump.
// 阶段6：Ctrl+O / 面板"打开" 走的文件对话框（SDL3 原生，异步回调）
// 回调只把路径存起来，真正的重载在主循环里做——不在事件泵里重建页面。
static char g_pick_path[1024];
// Phase 34: JS Completeness brought by navigation URL (no space)
// 阶段34：JS 导航带来的完整 URL（无则空）
static char g_pick_document_url[2048];

static void pick_file_cb(void *userdata, const char *const *filelist, int filter)
{
    (void) userdata;
    (void) filter;
    if(!filelist || !filelist[0])
    {
        fprintf(stderr, "[main] 打开文件：已取消\n");
        return;
    }
    snprintf(g_pick_path, sizeof g_pick_path, "%s", filelist[0]);
    g_pick_document_url[0] = '\0';
}

static const SDL_DialogFileFilter k_html_filters[] = {{"HTML 页面", "html;htm;xhtml"}, {"所有文件", "*"}};

static void usage(const char *argv0)
{
    printf("用法: %s [--html <file>] [--dump <out.png>] [--width N] [--height N] [--title 文本]\n", argv0);
    printf("            [--parser gumbo|lexbor] [--ui] [--ui-panel N]\n");
    printf("  --version  打印版本并退出\n");
    printf("  --dump     离屏渲染一帧并导出 PNG（不需要显示器，用于验收）\n");
    printf("  --dump-text ID  离屏前把 #ID 的文本打到 stdout（布局诊断页用）\n");
    printf("  --dump-log      离屏前把页面的 console/异常环形缓冲打到 stdout\n");
    printf("  --ui-console    离屏导出时把 DevTools 控制台抽屉也画上（配 --ui 用）\n");
    printf("  --devtools      载入即打开 Eruda DevTools 面板（窗口里 F12 也能开关）\n");
    printf("  --settle N 离屏前用假时钟推进 N 毫秒，让异步页面（语料 smoke）跑到稳定态\n");
    printf("  --base-url U  fetch/XHR 的相对 URL 以 U 为基准（如 http://127.0.0.1:8123）\n");
    printf("  --parser   HTML 解析器：lexbor（默认）/ gumbo（litehtml 内置，只用于回退对照）\n");
    printf("  --ui       导出的 PNG 里叠加 Clay 原生外壳（阶段5 验收用）\n");
    printf("  --ui-panel 展开某个外壳面板：0 文件 / 1 视图 / 2 关于（配合 --ui）\n");
    printf("  --ime-demo <组合串>  离屏画一遍 IME 组合态（Tab 进第一个输入框 + 设 preedit，取证用）\n");
    printf("  --selftest-ui    外壳自检（不开窗口，退出码 0 = 全通过）\n");
    printf("  --selftest-tray  托盘自检（真去 Shell_NotifyIcon 注册一次再撤掉）\n");
    printf("  --selftest-js    JS 能力自检（scrollTop / wheel / setTimeout / rAF / removeEventListener）\n");
    printf("  --selftest-tabs  多标签自检（建/插/删/删空，不开窗口）\n");
    printf("  --test-drop F    把 F 当成拖进窗口的文件（压一条 SDL_EVENT_DROP_FILE）\n");
    printf("  --churn N        诊断：不开窗口空推 N 次定时器 + 局部重绘，每 200 帧打一行 JS/RSS\n");
    printf("  --bench N        诊断：脱离 JS 反复重建 N 次（建树 + render），每 200 次打一行 RSS\n");
    printf("  --bench-only N   诊断：只建树不 render，其余同上\n");
    printf("  --crash-test     崩溃自检：主动写 0x10 造访问违例，落报告 + minidump 后退出\n");
    printf("  --crash-test-late  同上，但等页面加载完再崩（验报告里的「阶段」会更新）\n");
    printf("  --crash-last     打印最近一份崩溃报告全文（没有则退出码 1）\n");
    printf("  --crash-ack      把 pending.txt 改名 seen.txt（下次启动不再提示）\n");
    printf("  --log-path       打印本次运行期日志文件路径（console 全量落盘，1 MiB 滚动）\n");
}

// Phase 23 First: Move the log ring buffer of the page layer into the shell drawer.
// Only tunes when F12 is open, version number changes, switch active pages - the shell does not question itself.
// 阶段23 第一片：把页面层的日志环形缓冲搬进外壳抽屉。
// 只在 F12 打开、版本号变化、切换活动页时调 —— 外壳自己不轮询。
static void console_to_ui(page_t *p, int open)
{
    static char        storage[600][512];
    static const char *ptrs[600];
    int                levels[600];
    int                n = page_console_count(p);
    if(n > 600) n = 600;
    for(int i = 0; i < n; ++i)
    {
        levels[i] = 0;
        if(!page_console_line(p, i, storage[i], 512, &levels[i]))
        {
            storage[i][0] = 0;
            levels[i]     = 0;
        }
        ptrs[i] = storage[i];
    }
    ui_set_console(open, ptrs, levels, n);
}

int main(int argc, char **argv)
{
    log_init_console();
    // Default to remove the original texture raster (pixel-by-pixel sampling paste + depth test).
    // The Zdog shape is used only for the experimental branch: to make it visible WEBGLANCE_ZDOG = 1.
    // Note here** can't ** again automatically putenv_s Open it -- all the raster intercepts when they're defaulted to open
    // It's actually a colored version that doesn't match the original page.
    // 默认走原始纹理光栅（逐像素采样贴图 + 深度测试）。
    // Zdog 形状化那套只作实验分支：要它得显式 WEBGLANCE_ZDOG=1。
    // 注意这里**不能**再自动 _putenv_s 打开它——默认开着时所有"光栅"截图
    // 其实都还是色块版，和示例页原貌完全对不上。
    // Phase 27: The collapse diagnosis was first loaded - the collapse of the parameter resolution period was also reported.
    // 阶段27：崩溃诊断最先装——参数解析期的崩溃也得留下报告。
    crash_install();
    // Stage 28: Following the log file, even the pre-crash console has a history of falling.
    // 阶段28：紧随其后开日志文件，这样连崩溃前的 console 也有落盘历史。
    log_sink_init();
    crash_set_phase("启动：解析参数");

    const char *html_path = "index.html";
    const char *dump_path = NULL;
    const char *title     = "webglance";
    int         width     = DEFAULT_WIDTH;
    int         height    = DEFAULT_HEIGHT;
    // 0 = gumbo, 1 = lexbor (phase 3 default Lexbor: script needs variable DOM)
    // 0 = gumbo，1 = lexbor（阶段3 起默认 Lexbor：脚本需要可变 DOM）
    int         parser    = 1;
    int         selftest_dirty = 0;
    // Phase 5: Self-inspection of the shell, no windows
    // 阶段5：外壳自检，不开窗口
    int         selftest_ui    = 0;
    // Phase 5: Tray self-check
    // 阶段5：托盘自检
    int         selftest_tray  = 0;
    // Phase 7: JS Capacity self-examination
    // 阶段7：JS 能力自检
    int         selftest_js    = 0;
    // Stage 15, third: self-checking of labels (building/inserting/deleting/opening, no windows)
    // 阶段15 第三片：标签表自检（建/插/删/开，不开窗口）
    int         selftest_tabs  = 0;
    // Diagnosis: no windows, empty push N timers + local redraw, volume memory movement
    // 诊断：不开窗口，空推 N 次定时器 + 局部重绘，量内存走势
    int         churn          = 0;
    // Self-examination: insert one in the event queue SDL_EVENT_DROP_FILE
    // 自检：往事件队列里塞一条 SDL_EVENT_DROP_FILE
    const char *test_drop      = NULL;
    // Diagnosis: Disengage JS, repeat"+render"+ throw old tree N
    // 诊断：脱离 JS，纯重复"建树(+render)+丢旧树" N 次
    int         bench          = 0;
    // --bench-only: build only trees
    // --bench-only：只建树不 render
    int         bench_render   = 1;
    // --ui: superimpose shell when chart
    // --ui：导图时叠加外壳
    int         ui_dump        = 0;
    // --ui-panel: which panel to expand
    // --ui-panel：展开哪个面板
    int         ui_panel       = -1;
    // Offscreen IME composition demo for evidence
    // 离屏演示一遍 IME 组合态，用于取证
    const char *ime_demo       = NULL;
    // --dump-text <id> : beat element text to stdout
    // --dump-text <id>：离屏前把元素文本打到 stdout
    const char *dump_text_id   = NULL;
    // --dump-log: prescreen console loop buffer to stdout
    // --dump-log：离屏前把 console 环形缓冲打到 stdout
    int         dump_log       = 0;
    // --ui-console: Draw the console drawer when off screen
    // --ui-console：离屏导出时把控制台抽屉画上
    int         ui_console     = 0;
    // --devtools: Load to open the Eruda panel (F12 still switches)
    // --devtools：载入即打开 Eruda 面板（F12 仍是开关）
    int         devtools       = 0;
    // --settle <ms> : false clock to push a different script to the specified time
    // --settle <ms>：离屏前用假时钟把异步脚本推到指定时刻
    int         settle_ms      = 0;

    for(int i = 1; i < argc; ++i)
    {
        if(strcmp(argv[i], "--version") == 0)
        {
            printf("webglance 0.1.0\n");
            return 0;
        }
        /* ---- 阶段27：崩溃诊断的三个命令行口子（都不开窗口） ---- */
        if(strcmp(argv[i], "--crash-test") == 0)
        {
            fprintf(stderr, "[crash] 自检：主动制造访问违例（写 0x10），进程立即结束；报告目录 %s\n",
                    crash_dir());
            // Do not return from this path
            // 这条路径不返回
            crash_test_null();
        }
        /* ---- 阶段28：日志落盘的口子 ---- */
        if(strcmp(argv[i], "--log-path") == 0)
        {
            printf("%s\n", log_sink_path()[0] ? log_sink_path() : "（本轮日志未落盘）");
            return 0;
        }
        // Same --crash-test, but when the page is loaded and collapses -- the line used to verify the"stage"really updates
        // 同 --crash-test，但等页面加载完再崩——用来验证「阶段」这一行真的会更新
        if(strcmp(argv[i], "--crash-test-late") == 0)
        {
            crash_late = 1;
            // Don't fall down the"-html"chain, or it'll be considered unknown.
            // 别掉进下面的 "--html" 链，否则会被当成未知参数
            continue;
        }
        if(strcmp(argv[i], "--crash-last") == 0)
        {
            static char report[16384];
            int n = crash_read_last(report, (int) sizeof report);
            if(n <= 0)
            {
                printf("（没有崩溃报告；目录 %s）\n", crash_dir());
                return 1;
            }
            // The report is CRLF (for notebooks) \r to be removed from the console before each line is empty
            // 报告是 CRLF（给记事本用），打到控制台时去掉 \r，免得每行都多一条空行
            for(const char *s = report; *s; ++s)
                if(*s != '\r') putchar(*s);
            putchar('\n');
            return 0;
        }
        if(strcmp(argv[i], "--crash-ack") == 0)
        {
            crash_ack();
            printf("已把 pending 标记改成 seen.txt，报告本体保留：%s\n", crash_dir());
            return 0;
        }
        if(strcmp(argv[i], "--html") == 0 && i + 1 < argc)
        {
            html_path = argv[++i];
        } else if(strcmp(argv[i], "--hash") == 0 && i + 1 < argc)
        {
            snprintf(g_start_hash, sizeof g_start_hash, "%s", argv[++i]);
        } else if(strcmp(argv[i], "--base-url") == 0 && i + 1 < argc)
        {
            snprintf(g_start_base, sizeof g_start_base, "%s", argv[++i]);
        } else if(strcmp(argv[i], "--dump") == 0 && i + 1 < argc)
        {
            dump_path = argv[++i];
        } else if(strcmp(argv[i], "--dump-text") == 0 && i + 1 < argc)
        {
            dump_text_id = argv[++i];
        } else if(strcmp(argv[i], "--dump-log") == 0)
        {
            dump_log = 1;
        } else if(strcmp(argv[i], "--ui-console") == 0)
        {
            ui_console = 1;
        } else if(strcmp(argv[i], "--devtools") == 0)
        {
            devtools = 1;
        } else if(strcmp(argv[i], "--ime-demo") == 0 && i + 1 < argc)
        {
            ime_demo = argv[++i];
        } else if(strcmp(argv[i], "--settle") == 0 && i + 1 < argc)
        {
            settle_ms = atoi(argv[++i]);
        } else if(strcmp(argv[i], "--width") == 0 && i + 1 < argc)
        {
            width = atoi(argv[++i]);
        } else if(strcmp(argv[i], "--height") == 0 && i + 1 < argc)
        {
            height = atoi(argv[++i]);
        } else if(strcmp(argv[i], "--title") == 0 && i + 1 < argc)
        {
            title = argv[++i];
        } else if(strcmp(argv[i], "--parser") == 0 && i + 1 < argc)
        {
            const char *name = argv[++i];
            if(strcmp(name, "gumbo") == 0)
            {
                parser = 0;
            } else if(strcmp(name, "lexbor") == 0)
            {
                parser = 1;
            } else
            {
                fprintf(stderr, "--parser 只能是 gumbo 或 lexbor，收到：%s\n", name);
                return 2;
            }
        } else if(strcmp(argv[i], "--selftest-dirty") == 0)
        {
            selftest_dirty = 1;
        } else if(strcmp(argv[i], "--selftest-ui") == 0)
        {
            selftest_ui = 1;
        } else if(strcmp(argv[i], "--selftest-tray") == 0)
        {
            selftest_tray = 1;
        } else if(strcmp(argv[i], "--selftest-js") == 0)
        {
            selftest_js = 1;
#ifdef _WIN32
            _putenv_s("WEBGLANCE_JIT_JS", "1");
#endif
        } else if(strcmp(argv[i], "--selftest-tabs") == 0)
        {
            selftest_tabs = 1;
        } else if(strcmp(argv[i], "--test-drop") == 0 && i + 1 < argc)
        {
            test_drop = argv[++i];
        } else if(strcmp(argv[i], "--churn") == 0 && i + 1 < argc)
        {
            churn = atoi(argv[++i]);
        } else if(strcmp(argv[i], "--bench") == 0 && i + 1 < argc)
        {
            bench        = atoi(argv[++i]);
            bench_render = 1;
        } else if(strcmp(argv[i], "--bench-only") == 0 && i + 1 < argc)
        {
            bench        = atoi(argv[++i]);
            bench_render = 0;
        } else if(strcmp(argv[i], "--ui") == 0)
        {
            ui_dump = 1;
        } else if(strcmp(argv[i], "--ui-panel") == 0 && i + 1 < argc)
        {
            ui_panel = atoi(argv[++i]);
        } else if(strcmp(argv[i], "--help") == 0 || strcmp(argv[i], "-h") == 0)
        {
            usage(argv[0]);
            return 0;
        } else
        {
            fprintf(stderr, "未知参数：%s\n", argv[i]);
            usage(argv[0]);
            return 2;
        }
    }

    if(width < 64) width = 64;
    if(height < 64) height = 64;

    // (a) Crash alerts only when the real window is open and not self-check/departure;
    // Nobody says"yes"from the screen script. It'll just kill the automation.
    // 只有在真开窗口、又不是自检/离屏导出时，崩溃提示才弹原生对话框；
    // 离屏脚本没人点"确定"，弹出来只会把自动化卡死。
    g_crash_gui = (dump_path == NULL && !ui_dump && !selftest_ui && !selftest_tray &&
                   !selftest_js && !selftest_tabs && !selftest_dirty && churn == 0 && bench == 0 &&
                   !crash_late);

    /* ---------------------- 阶段5 自检：托盘（不需要窗口） ---------------------- */
    if(selftest_tray)
    {
        int ok = tray_selftest();
        printf("[tray-selftest] %s  Shell_NotifyIcon(NIM_ADD) 注册→撤销\n", ok ? "OK  " : "FAIL");
        if(!ok) printf("[tray-selftest] 提示：没有 explorer 的会话（部分远程/服务会话）注册不了托盘图标\n");
        printf("[tray-selftest] 结果：%s\n", ok ? "通过" : "环境不支持或失败");
        return ok ? 0 : 1;
    }

    /* ------------------- 阶段5 自检：外壳的事件路由/脏区/绘制（不需要窗口） ------------------- */
    if(selftest_ui)
    {
        int fail = 0;
#define UI_CHECK(cond, msg)                                                                      \
    do {                                                                                         \
        if(cond)                                                                                 \
            printf("[ui-selftest] OK   %s\n", msg);                                              \
        else                                                                                     \
        {                                                                                        \
            printf("[ui-selftest] FAIL %s\n", msg);                                              \
            fail = 1;                                                                            \
        }                                                                                        \
    } while(0)

        uint32_t *buf = (uint32_t *) malloc((size_t) width * (size_t) height * 4);
        if(!buf)
        {
            fprintf(stderr, "[ui-selftest] 帧缓冲分配失败\n");
            return 1;
        }
        // Think of it as"the page is covered in white."
        // 当成"页面已铺满白底"
        memset(buf, 0xFF, (size_t) width * (size_t) height * 4);

        int ready = ui_init(width, height);
        UI_CHECK(ready == 1, "ui_init 成功（Clay arena + 字体）");
        if(!ready)
        {
            free(buf);
            return 1;
        }

        int x0 = 0, y0 = 0, x1 = 0, y1 = 0;
        ui_render(buf, width, height, width);
        uint32_t bar_px = buf[16 * width + 450];
        UI_CHECK((bar_px & 0xFF) == 31 && ((bar_px >> 8) & 0xFF) == 35 && ((bar_px >> 16) & 0xFF) == 41,
                 "顶栏背景色 = #1F2329");
        uint32_t page_px = buf[300 * width + 600];
        UI_CHECK((page_px & 0xFF) == 0xFF && (page_px >> 8 & 0xFF) == 0xFF, "顶栏以外不涂色（页面像素原样）");

        // Phase 6: The last line of the top bar is 1px partition (Clay border bottom)
        // 阶段6：顶栏最后一行是 1px 分隔线（Clay border bottom）
        uint32_t line_px = buf[31 * width + 450];
        printf("[ui-selftest] 顶栏第 31 行像素 = %02X%02X%02X\n", (line_px >> 16) & 0xFF, (line_px >> 8) & 0xFF,
               line_px & 0xFF);
        UI_CHECK((line_px & 0xFF) == 58 && ((line_px >> 8) & 0xFF) == 64 && ((line_px >> 16) & 0xFF) == 74,
                 "顶栏底部 1px 分隔线 = #3A404A");
        uint32_t above_px = buf[30 * width + 450];
        UI_CHECK((above_px & 0xFF) == 31, "分隔线上面仍是顶栏底色");

        // Suspended: pointer to top bar.
        // 悬停：指针进顶栏 → 事件被吃掉，脏区只到顶栏高度
        UI_CHECK(ui_pointer_move(80, 16) == 1, "顶栏移动事件被外壳吃掉");
        ui_take_dirty(&x0, &y0, &x1, &y1);
        UI_CHECK(y0 == 0 && y1 == 32, "顶栏悬停的脏区只有顶栏那一条");
        ui_render(buf, width, height, width);
        UI_CHECK(ui_take_dirty(&x0, &y0, &x1, &y1) == 0, "刚重绘过，脏区应清空");

        // Dot"file"(repeated rectangle x 70.95): Press the button, release the two frames and come out.
        // 点"文件"（项矩形 x≈70..95）：按下 → 松开，两帧内面板就该出来
        ui_pointer_move(80, 16);
        ui_pointer_down(80, 16);
        ui_render(buf, width, height, width);
        ui_pointer_up(80, 16);
        // Stage 15, part four: Open panel only the one on the dirty top.
        // 阶段15 第四片：开面板只脏顶栏那一条（面板不透明，往下盖住的页面像素仍是干净的）
        {
            int dx0 = 0, dy0 = 0, dx1 = 0, dy1 = 0;
            int got = ui_take_dirty(&dx0, &dy0, &dx1, &dy1);
            printf("[ui-selftest] 开面板脏区 = (%d,%d)-(%d,%d)\n", dx0, dy0, dx1, dy1);
            UI_CHECK(got && dy0 == 0 && dy1 == 32 && dx1 == width, "开面板只脏顶栏那一条（不再整窗）");
        }
        ui_render(buf, width, height, width);
        UI_CHECK(ui_is_open() == 1, "点一次菜单 → 面板展开");
        int pb[4] = {0, 0, 0, 0};
        int have_pb = ui_panel_bounds(&pb[0], &pb[1], &pb[2], &pb[3]);
        printf("[ui-selftest] 面板矩形 = (%d,%d)-(%d,%d)\n", pb[0], pb[1], pb[2], pb[3]);
        UI_CHECK(have_pb && pb[1] >= 32 && pb[2] > pb[0] && pb[3] > pb[1], "面板矩形有效且挂在顶栏下方");

        // Panel follows the one at the point: left boundary = left boundary of this menu entry
        // 面板要跟着被点的那一项走：左边界 == 该菜单项左边界
        int ib[4] = {0, 0, 0, 0};
        int have_ib = ui_menu_item_bounds(0, &ib[0], &ib[1], &ib[2], &ib[3]);
        printf("[ui-selftest] 文件项矩形 = (%d,%d)-(%d,%d)\n", ib[0], ib[1], ib[2], ib[3]);
        UI_CHECK(have_ib && pb[0] == ib[0], "面板左边界对齐被点的\"文件\"项");
        UI_CHECK(pb[2] <= width, "面板右边界不超出窗口");

        UI_CHECK(ui_pointer_move(100, 60) == 1, "面板矩形内的事件被吃掉");
        UI_CHECK(ui_pointer_move(600, 300) == 0, "面板外的页面区域照常收到事件");

        ui_take_dirty(&x0, &y0, &x1, &y1);
        UI_CHECK(y1 > 32, "面板打开后脏区越过顶栏下沿");

        // Clicking the same item collapses it
        // 再点同一条则收起
        ui_pointer_move(80, 16);
        ui_pointer_down(80, 16);
        ui_render(buf, width, height, width);
        ui_pointer_up(80, 16);
        // Stage 15, part four: The panel is only dirty to the bottom of the original panel, not the whole window.
        // 阶段15 第四片：收面板只脏到"原面板底边"，不是整窗
        {
            int dx0 = 0, dy0 = 0, dx1 = 0, dy1 = 0;
            int got = ui_take_dirty(&dx0, &dy0, &dx1, &dy1);
            printf("[ui-selftest] 收面板脏区 = (%d,%d)-(%d,%d)（原面板底边 %d）\n", dx0, dy0, dx1, dy1, pb[3]);
            UI_CHECK(got && dy0 == 0 && dy1 >= pb[3] && dy1 <= pb[3] + 1 && dy1 < height,
                     "收面板只脏到原面板底边（不再整窗）");
        }
        ui_render(buf, width, height, width);
        UI_CHECK(ui_is_open() == 0, "再点一次 → 面板收起");

        // When closed, the original panel covered the page area should no longer be eaten.
        // 收起后，原来面板盖住的页面区域不该再被吃事件
        UI_CHECK(ui_pointer_move(100, 60) == 0, "收起后原面板区域还给页面");

        // Phase 6: File Panel Three Action Lines - The shell only reports action and does not execute it itself (R20 Layer)
        // 阶段6：文件面板三个动作行 —— 外壳只报动作，自己不执行（R20 分层）
        {
            int mx = (ib[0] + ib[2] - 1) / 2, my = (ib[1] + ib[3] - 1) / 2;
            ui_pointer_move(mx, my);
            ui_pointer_down(mx, my);
            ui_render(buf, width, height, width);
            ui_pointer_up(mx, my);
            ui_render(buf, width, height, width);
            UI_CHECK(ui_is_open() == 1, "重开文件面板（动作行验收）");

            int r0[4] = {0, 0, 0, 0};
            int have_r0 = ui_panel_row_bounds(0, &r0[0], &r0[1], &r0[2], &r0[3]);
            printf("[ui-selftest] 首行动作矩形 = (%d,%d)-(%d,%d)\n", r0[0], r0[1], r0[2], r0[3]);
            UI_CHECK(have_r0 && r0[1] >= pb[1] && r0[3] <= pb[3] && r0[2] > r0[0], "动作行矩形落在面板里");

            for(int a = 0; a < 3 && have_r0; ++a)
            {
                int r[4] = {0, 0, 0, 0};
                if(!ui_panel_row_bounds(a, &r[0], &r[1], &r[2], &r[3]))
                {
                    UI_CHECK(0, "取不到第 a 行动作矩形");
                    break;
                }
                int cx = (r[0] + r[2] - 1) / 2, cy = (r[1] + r[3] - 1) / 2;
                ui_pointer_move(cx, cy);
                ui_pointer_down(cx, cy);
                ui_render(buf, width, height, width);
                ui_pointer_up(cx, cy);
                ui_render(buf, width, height, width);

                const char *name = (a == 0) ? "打开本地 HTML" : (a == 1 ? "重新载入" : "退出");
                if(a == 0) UI_CHECK(ui_take_action() == UI_ACTION_OPEN, "点\"打开本地 HTML\" → 只报 UI_ACTION_OPEN");
                if(a == 1) UI_CHECK(ui_take_action() == UI_ACTION_RELOAD, "点\"重新载入\" → 只报 UI_ACTION_RELOAD");
                if(a == 2) UI_CHECK(ui_take_action() == UI_ACTION_QUIT, "点\"退出\" → 只报 UI_ACTION_QUIT");
                UI_CHECK(ui_is_open() == 0, "点完动作行 → 面板收起");
                (void) name;

                // We need to open the panel again in the next two lines.
                // 后面两行还要再开一次面板
                if(a < 2)
                {
                    ui_pointer_move(mx, my);
                    ui_pointer_down(mx, my);
                    ui_render(buf, width, height, width);
                    ui_pointer_up(mx, my);
                    ui_render(buf, width, height, width);
                }
            }
        }

        // Blank on top bar (title text area) is not a menu entry: dot it should not be on the surface Board
        // 顶栏上的空白（标题文字区）不是菜单项：点它不该弹面板
        ui_pointer_move(40, 16);
        ui_pointer_down(40, 16);
        ui_render(buf, width, height, width);
        ui_pointer_up(40, 16);
        ui_render(buf, width, height, width);
        UI_CHECK(ui_is_open() == 0, "点标题文字区不弹面板");

        // Point View (x106106.146) spread; point outside the panel blanks → Close the panel and not give this down Page Noodles.
        // 点"视图"（x≈106..146）→ 展开；再点面板外空白 → 关面板且这一下不给页面
        ui_pointer_move(125, 16);
        ui_pointer_down(125, 16);
        ui_render(buf, width, height, width);
        ui_pointer_up(125, 16);
        ui_render(buf, width, height, width);
        UI_CHECK(ui_is_open() == 1, "展开第二块面板（视图）");

        // The panel will be moved to the right after the change, not"forever in the first position."
        // 换项之后面板要跟着右移，不是"永远停在第一个位置"
        int vb[4] = {0, 0, 0, 0}, i1[4] = {0, 0, 0, 0};
        int have_vb = ui_panel_bounds(&vb[0], &vb[1], &vb[2], &vb[3]);
        int have_i1 = ui_menu_item_bounds(1, &i1[0], &i1[1], &i1[2], &i1[3]);
        printf("[ui-selftest] 视图面板 = (%d,%d)-(%d,%d)，视图项 = (%d,%d)-(%d,%d)\n", vb[0], vb[1], vb[2], vb[3],
               i1[0], i1[1], i1[2], i1[3]);
        UI_CHECK(have_vb && have_i1 && vb[0] == i1[0], "换到\"视图\"项，面板左边界跟着对齐");
        UI_CHECK(vb[0] > pb[0], "面板确实右移了（不是固定停在左边）");

        // Third"about": coordinate dynamic extraction.
        // 第三项"关于"：坐标动态取（写死数字会在改布局时白挂）
        int a2[4] = {0, 0, 0, 0};
        if(ui_menu_item_bounds(2, &a2[0], &a2[1], &a2[2], &a2[3]))
        {
            int cx = (a2[0] + a2[2] - 1) / 2, cy = (a2[1] + a2[3] - 1) / 2;
            ui_pointer_move(cx, cy);
            ui_pointer_down(cx, cy);
            ui_render(buf, width, height, width);
            ui_pointer_up(cx, cy);
            ui_render(buf, width, height, width);
            int ab[4] = {0, 0, 0, 0};
            int have_ab = ui_panel_bounds(&ab[0], &ab[1], &ab[2], &ab[3]);
            printf("[ui-selftest] 关于面板 = (%d,%d)-(%d,%d)，关于项 = (%d,%d)-(%d,%d)\n", ab[0], ab[1], ab[2],
                   ab[3], a2[0], a2[1], a2[2], a2[3]);
            UI_CHECK(ui_is_open() == 1 && have_ab && ab[0] == a2[0], "第三块面板同样对齐\"关于\"项");
            UI_CHECK(ab[2] <= width, "第三块面板不超出窗口右边界");
        } else
        {
            UI_CHECK(0, "取不到\"关于\"项矩形");
        }

        int ate = ui_pointer_down(700, 400);
        UI_CHECK(ate == 1 && ui_is_open() == 0, "点面板外空白 → 关面板且这一下不给页面");

        // Roller: The pointer skips by the caller on the top bar. Only hits are verified here.
        // 滚轮：指针在顶栏上由调用方跳过，这里只验证命中判定
        UI_CHECK(ui_pointer_move(450, 200) == 0, "页面中部不被外壳拦截");

        // Stage 15: Labels. Two labels in one line, afore height/repector/cut, and then a single tag.
        // 阶段15 第三片：标签条。两个标签才占一行，先验高度/矩形/命中，再回单标签验"不占行"
        const char *tt[2] = {"第一个标签", "第二个标签：这个标题长到必须被截断才行"};
        ui_set_tabs(2, 0, tt);
        ui_render(buf, width, height, width);
        UI_CHECK(ui_bar_height() == 58, "两个标签 → 顶栏 + 标签条 = 58px");
        int tb0[4] = {0, 0, 0, 0}, tb1[4] = {0, 0, 0, 0};
        int cb0[4] = {0, 0, 0, 0}, cb1[4] = {0, 0, 0, 0}, nb[4] = {0, 0, 0, 0};
        int have_t0 = ui_tab_bounds(0, &tb0[0], &tb0[1], &tb0[2], &tb0[3]);
        int have_t1 = ui_tab_bounds(1, &tb1[0], &tb1[1], &tb1[2], &tb1[3]);
        printf("[ui-selftest] 标签矩形 = (%d,%d)-(%d,%d) / (%d,%d)-(%d,%d)\n", tb0[0], tb0[1], tb0[2], tb0[3],
               tb1[0], tb1[1], tb1[2], tb1[3]);
        UI_CHECK(have_t0 && have_t1, "两个标签矩形都拿得到");
        UI_CHECK(tb0[1] >= 32 && tb0[3] <= 58, "标签落在顶栏下面那 26 行里");
        UI_CHECK(tb1[0] >= tb0[2], "第二个标签排在第一个右边");
        UI_CHECK(ui_tab_close_bounds(0, &cb0[0], &cb0[1], &cb0[2], &cb0[3]) == 1 &&
                     ui_tab_close_bounds(1, &cb1[0], &cb1[1], &cb1[2], &cb1[3]) == 0,
                 "关闭按钮只画在活动标签上");
        UI_CHECK(ui_tab_new_bounds(&nb[0], &nb[1], &nb[2], &nb[3]) == 1, "末尾的 + 拿得到矩形");

        // The label has its own base colour (line 40, leftmost 3px not covered by the label body)
        // 标签条自己一条底色（第 40 行最左边 3px 没有被标签本体盖住）
        uint32_t strip_px = buf[40 * width + 3];
        printf("[ui-selftest] 标签条像素 = %02X%02X%02X\n", (strip_px >> 16) & 0xFF, (strip_px >> 8) & 0xFF,
               strip_px & 0xFF);
        UI_CHECK((strip_px & 0xFF) == 38 && ((strip_px >> 8) & 0xFF) == 42 && ((strip_px >> 16) & 0xFF) == 49,
                 "标签条底色 = #262A31");

        // Point inactivity tags, poignant shell only"point number one"without moving any page status.
        // 点非活动标签 → 外壳只报"点了第几个"，不动任何页面状态
        int cy = 45;
        UI_CHECK(ui_pointer_down((tb1[0] + tb1[2]) / 2, cy) == 1, "点标签条 → 外壳吃掉");
        ui_pointer_up((tb1[0] + tb1[2]) / 2, cy);
        UI_CHECK(ui_take_tab_click() == 1, "点第二个标签 → 报切到 1（不是 0）");

        // The x-ray on the point action label closes
        // 点活动标签上的 × → 报关闭
        ui_set_tabs(2, 0, tt);
        ui_render(buf, width, height, width);
        ui_tab_close_bounds(0, &cb0[0], &cb0[1], &cb0[2], &cb0[3]);
        int ccx = (cb0[0] + cb0[2]) / 2, ccy = (cb0[1] + cb0[3]) / 2;
        UI_CHECK(ui_pointer_down(ccx, ccy) == 1, "点 × → 外壳吃掉");
        ui_pointer_up(ccx, ccy);
        UI_CHECK(ui_take_tab_close() == 0, "点活动标签的 × → 报关第 0 个");
        UI_CHECK(ui_take_tab_click() == -1, "点 × 不能同时报成「切换标签」");

        // There's only one label left: the labels don't hold, the window layout goes back to what it looked like before phase 14.
        // 只剩一个标签：标签条不占行，窗口版式回到阶段14 之前的样子
        const char *one[1] = {"只有一个"};
        ui_set_tabs(1, 0, one);
        ui_render(buf, width, height, width);
        UI_CHECK(ui_bar_height() == 32, "一个标签 → 标签条不占行，顶栏回到 32px");
        UI_CHECK(ui_hit_test(450, 40) == 0, "单标签时第 40 行还给页面");

        // Phase 23 First: Bottom console drawer. Switches, hits, wheel turns pages, line ceilings.
        // 阶段23 第一片：底部控制台抽屉。开关、命中、滚轮翻页、行数上限。
        {
            static char        st[40][256];
            static const char *sp[40];
            int                lv[40];
            for(int i = 0; i < 40; ++i)
            {
                snprintf(st[i], sizeof st[i], "line-%02d %s", i, i % 7 == 0 ? "（错误行）" : "");
                sp[i] = st[i];
                lv[i] = (i % 7 == 0) ? 2 : 0;
            }
            ui_set_console(1, sp, lv, 40);
            ui_render(buf, width, height, width);
            UI_CHECK(ui_console_is_open() == 1, "抽屉打开");
            int con_y = ui_console_y0();
            int con_h = ui_console_height();
            printf("[ui-selftest] 抽屉 = 顶边 %d、高 %d\n", con_y, con_h);
            UI_CHECK(con_h >= 80 && con_y + con_h == height, "抽屉贴底，高度合理");
            UI_CHECK(ui_hit_test(450, height - 20) == 1, "抽屉区域由外壳吃掉");
            UI_CHECK(ui_hit_test(450, 200) == 0, "抽屉上面的页面区域不被拦截");

            // Wheel: Roll one = Turn back a line; stop at the end
            // 滚轮：往里滚一格 = 往回翻一行；到头就停
            int before = ui_console_scroll(1);
            UI_CHECK(before == 1, "滚轮能翻页");
            for(int i = 0; i < 60; ++i) ui_console_scroll(1);
            UI_CHECK(ui_console_scroll(1) == 0, "翻到最旧一行后不再动");
            for(int i = 0; i < 60; ++i) ui_console_scroll(-1);
            UI_CHECK(ui_console_scroll(-1) == 0, "翻回最新一行后不再动");

            // Line limit: 700 rows, drawer only 600
            // 行数上限：给 700 行，抽屉只留 600
            static char        big[700][64];
            static const char *bp[700];
            int                bl[700];
            for(int i = 0; i < 700; ++i)
            {
                snprintf(big[i], sizeof big[i], "bulk-%03d", i);
                bp[i] = big[i];
                bl[i] = 0;
            }
            ui_set_console(1, bp, bl, 700);
            ui_render(buf, width, height, width);
            UI_CHECK(1, "700 行输入不崩（内部截到 600）");

            ui_set_console(0, NULL, NULL, 0);
            ui_render(buf, width, height, width);
            UI_CHECK(ui_console_is_open() == 0, "抽屉能关");
            UI_CHECK(ui_hit_test(450, height - 20) == 0, "关掉后底部还给页面");
        }

        printf("[ui-selftest] 结果：%s\n", fail ? "失败" : "全部通过");
        ui_shutdown();
        free(buf);
        return fail ? 1 : 0;
#undef UI_CHECK
    }

    /* ------------------- 阶段7 自检：JS 能力（不开窗口，用假时钟推 page_tick） ------------------- */
    if(selftest_js)
    {
        int fail = 0;
#define JS_CHECK(cond, msg)                                                                      \
    do {                                                                                         \
        if(cond)                                                                                 \
            printf("[js-selftest] OK   %s\n", msg);                                              \
        else                                                                                     \
        {                                                                                        \
            printf("[js-selftest] FAIL %s\n", msg);                                              \
            fail = 1;                                                                            \
        }                                                                                        \
    } while(0)

        // Acclaim read-only DOM text and scroll numbers without looking at pixels-pixels in --selffix-dirty, here only semantics
        // 断言只读 DOM 文本与滚动数字，不看像素——像素断言在 --selftest-dirty 里，这里只要语义
        static const char *k_js_page =
            "<html><body>"
            "<div id=\"t\">初始</div>"
            "<div id=\"s\">0</div>"
            "<div id=\"w\">0</div>"
            "<div style=\"height:1200px\">超高占位</div>"
            "<script>"
            "setTimeout(function(){ document.getElementById('t').textContent = '定时器到'; }, 300);"
            "var cleared = setTimeout(function(){ document.getElementById('t').textContent = '被clear了'; }, 500);"
            "clearTimeout(cleared);"
            "requestAnimationFrame(function(ts){ document.getElementById('s').textContent = '帧回调'; });"
            "function onWheel(e){ document.getElementById('w').textContent = '滚轮' + e.deltaY;"
            "  if(e.deltaY > 0) e.preventDefault(); }"
            "document.addEventListener('wheel', onWheel);"
            "setTimeout(function(){"
            "  document.documentElement.scrollTop = 400;"
            "  document.getElementById('s').textContent = '滚动' + document.documentElement.scrollTop;"
            "}, 800);"
            "setTimeout(function(){ document.removeEventListener('wheel', onWheel); }, 1000);"
            "</script></body></html>";

        page_options opts;
        memset(&opts, 0, sizeof(opts));
        opts.font_family       = "Microsoft YaHei";
        opts.default_font_size = 16;
        opts.background        = MKE_RGB(0xF5, 0xF6, 0xF8);
        // Scripts and events exist only on the Lexbor path
        // 脚本与事件只在 Lexbor 路径可用（R18）
        opts.parser            = 1;

        page_t *jp = page_create(k_js_page, 400, 300, &opts);
        if(!jp)
        {
            printf("[js-selftest] FAIL 页面创建失败（Lexbor 路径不可用）\n");
            return 1;
        }

        char text[256];

        // One: initial state before any input
        // 1. 初始状态
        JS_CHECK(page_element_text(jp, "t", text, sizeof(text)) && strcmp(text, "初始") == 0,
                 "脚本执行后 #t 是初始文本");

        // 2. request AnimationFrame : first tick run (due = current moment)
        // 2. requestAnimationFrame：第一次 tick 就跑（due = 当前时刻）
        int ran = page_tick(jp, 0.0);
        JS_CHECK(ran == 1, "第一帧 tick 有回调执行并报告需要重绘");
        JS_CHECK(page_element_text(jp, "s", text, sizeof(text)) && strcmp(text, "帧回调") == 0,
                 "requestAnimationFrame 在第一帧执行");

        // SetTimeout(300): 150 ms not yet available
        // 3. setTimeout(300)：150ms 还没到
        ran = page_tick(jp, 150.0);
        JS_CHECK(ran == 0, "150ms 时没有到期回调（不算重绘）");
        JS_CHECK(page_element_text(jp, "t", text, sizeof(text)) && strcmp(text, "初始") == 0,
                 "150ms 时 #t 仍是初始文本");

        // The timer to 350 ms:300 ms ran away
        // 4. 到 350ms：300ms 的定时器跑了
        ran = page_tick(jp, 350.0);
        JS_CHECK(ran == 1, "350ms 时定时器执行");
        JS_CHECK(page_element_text(jp, "t", text, sizeof(text)) && strcmp(text, "定时器到") == 0,
                 "setTimeout(300) 在 350ms 执行");

        // 5. ClearTimeout 500 ms. Timer cannot run
        // 5. clearTimeout 掉的 500ms 定时器不能跑
        page_tick(jp, 600.0);
        JS_CHECK(page_element_text(jp, "t", text, sizeof(text)) && strcmp(text, "定时器到") == 0,
                 "clearTimeout 撤销的定时器没有执行");

        // Six: write scrollTop and read it back
        // 6. 写入 scrollTop 后读回同一值
        ran = page_tick(jp, 900.0);
        JS_CHECK(page_scroll_y(jp) == 400, "JS 写 documentElement.scrollTop=400 → 页面滚动位置 400");
        JS_CHECK(page_element_text(jp, "s", text, sizeof(text)) && strcmp(text, "滚动400") == 0,
                 "回读 scrollTop 得到 400");
        JS_CHECK(ran == 1, "改 scrollTop 的定时器回调报告需要重绘");

        // 7. Wheel input JS : listener received effective
        // 7. wheel 投进 JS：监听器收到 deltaY，preventDefault 生效 → 不滚
        int need = page_wheel(jp, 10, 10, 60);
        JS_CHECK(page_element_text(jp, "w", text, sizeof(text)) && strcmp(text, "滚轮60") == 0,
                 "wheel 事件带 deltaY 到达 document 监听器");
        JS_CHECK(page_scroll_y(jp) == 400, "preventDefault 后页面没有滚（仍在 400）");
        JS_CHECK(need >= 0, "page_wheel 返回可用的重绘标记");

        // 8. Remove EventListener : when cancelled, sheel, listener no longer performed; no one prevent, roller effective
        // 8. removeEventListener：撤销之后再 wheel，监听器不再执行；也没人 prevent，滚轮生效
        page_tick(jp, 1100.0);
        need = page_wheel(jp, 10, 10, -60);
        JS_CHECK(page_scroll_y(jp) == 340, "removeEventListener 生效后滚轮把页面滚到 340（400-60）");
        JS_CHECK(page_element_text(jp, "w", text, sizeof(text)) && strcmp(text, "滚轮60") == 0,
                 "撤销后的监听器没有再被调用（#w 未变）");

        // Phase 10: Packaging rolling side JS (scroll event + element level scrolltop)
        // In a special page: #box is an overflow:auto container (content 600 px) with 200x100.
        // Below are a few read-only status lines that assert that they all go page_element_text without pixels.
        // ---------------- 阶段10：容器滚动的 JS 侧（scroll 事件 + 元素级 scrollTop） ----------------
        // 用一个专门的页面：#box 是 200x100 的 overflow:auto 容器（内容 600 px），
        // 下面挂几个只读的状态行，断言全部走 page_element_text，不看像素。
        static const char *k_scroll_page =
            "<html><body style=\"margin:0\">"
            "<div id=\"box\" style=\"width:200px;height:100px;overflow:auto\">"
            "<div style=\"height:600px;background:#4a90e2\">容器内容</div></div>"
            "<div id=\"cnt\">ev0</div>"
            "<div id=\"top\">top0</div>"
            "<div id=\"doc\">doc0</div>"
            "<div id=\"set\">set0</div>"
            "<div id=\"p\">p0</div>"
            "<div id=\"geo\">geo0</div>"
            "<div id=\"plain\" style=\"height:100px;overflow:hidden\">普通块</div>"
            "<div style=\"height:1200px\">占位</div>"
            "<script>"
            "var bx = document.getElementById('box');"
            "var n = 0;"
            "bx.addEventListener('scroll', function(){"
            "  n = n + 1;"
            "  document.getElementById('cnt').textContent = 'ev' + n;"
            "  document.getElementById('top').textContent = 'top' + bx.scrollTop;"
            "});"
            "document.addEventListener('scroll', function(){"
            "  document.getElementById('doc').textContent = 'doc';"
            "});"
            "setTimeout(function(){"
            "  bx.scrollTop = 300;"
            "  document.getElementById('set').textContent = 'set' + bx.scrollTop;"
            "}, 300);"
            "setTimeout(function(){"
            "  var pl = document.getElementById('plain');"
            "  pl.scrollTop = 50;"
            "  document.getElementById('p').textContent = 'p' + pl.scrollTop;"
            "}, 500);"
            // Phase 11: Geometric reading. Scanf on the side of C with:
            // Cw/ch/sh/ow/ot | plain sh/ch | documentElement sh/ch | roll-out
            // 阶段11：几何读数。一行里按固定顺序塞数字，C 侧用 sscanf 取：
            // 容器 cw/ch/sh/ow/ot | plain sh/ch | documentElement sh/ch | 滚到底的 scrollTop/最大滚动
            "setTimeout(function(){"
            "  var bx = document.getElementById('box');"
            "  var pl = document.getElementById('plain');"
            "  var de = document.documentElement;"
            "  var g = bx.clientWidth + '/' + bx.clientHeight + '/' + bx.scrollHeight"
            "        + '/' + bx.offsetWidth + '/' + bx.offsetTop;"
            "  g = g + '|' + pl.scrollHeight + '/' + pl.clientHeight;"
            "  g = g + '|' + de.scrollHeight + '/' + de.clientHeight;"
            "  var mx = de.scrollHeight - de.clientHeight;"
            "  de.scrollTop = 999999;"
            "  g = g + '|' + de.scrollTop + '/' + mx;"
            "  document.getElementById('geo').textContent = g;"
            "}, 700);"
            "</script></body></html>";

        page_t *sp = page_create(k_scroll_page, 400, 300, &opts);
        if(!sp)
        {
            printf("[js-selftest] FAIL 容器滚动自检页创建失败\n");
            return 1;
        }

        // The timer's reference time is"first tick"(see js_tick engagement), then push the frame and nail the benchmark to 0,
        // Otherwise, the timer for 300 ms will not expire until 650 when the absolute time goes by.
        // 定时器的基准时刻是"第一次 tick"（见 js_tick 的约定），先推一帧把基准钉在 0，
        // 否则后面用 350 / 600 当绝对时间去推，300ms 的定时器要等到 650 才会到期
        page_tick(sp, 0.0);

        // The wheel is in the container.
        // 9. 滚轮压在容器里 → 容器自己滚 60，整页不动
        page_wheel(sp, 50, 50, 60);
        JS_CHECK(page_element_text(sp, "top", text, sizeof(text)) && strcmp(text, "top60") == 0,
                 "滚轮压在容器上 → 容器 scrollTop = 60");
        JS_CHECK(page_scroll_y(sp) == 0, "容器吃掉滚轮时整页没有动（仍是 0）");

        // 10. Packaging rolling sends out a scroll event (received by the container ' s own listening device)
        // 10. 容器滚动派发了 scroll 事件（容器自己的监听器收到了）
        JS_CHECK(page_element_text(sp, "cnt", text, sizeof(text)) && strcmp(text, "ev1") == 0,
                 "容器滚动派发 scroll 事件（容器监听器收到第 1 次）");

        // 11. Scroll listener on document** shouldn't ** roll-on by container
        // 11. document 上的 scroll 监听器**不该**被容器滚动触发（scroll 不冒泡）
        JS_CHECK(page_element_text(sp, "doc", text, sizeof(text)) && strcmp(text, "doc0") == 0,
                 "容器 scroll 不冒泡到 document（document 监听器没被触发）");

        // 12. Roll again: add position to 120 and count events to 2
        // 12. 再滚一次：位置累加到 120，事件计数累加到 2
        page_wheel(sp, 50, 50, 60);
        JS_CHECK(page_element_text(sp, "top", text, sizeof(text)) && strcmp(text, "top120") == 0,
                 "第二次滚轮把容器滚到 120");
        JS_CHECK(page_element_text(sp, "cnt", text, sizeof(text)) && strcmp(text, "ev2") == 0,
                 "第二次滚动又派发了一次 scroll（计数 2）");

        // 13. JS Write box.scrollTop = 300 → Real effective (element level scrolltop written)
        // 13. JS 写 box.scrollTop = 300 → 真的生效（元素级 scrollTop 可写）
        page_tick(sp, 350.0);
        JS_CHECK(page_element_text(sp, "set", text, sizeof(text)) && strcmp(text, "set300") == 0,
                 "JS 写容器 scrollTop=300 生效并回读到 300");

        // 14. Scroll-scroll (speecher semantics) for program-based scrolling, to count to 3
        // 14. 程序化滚动同样派发 scroll（浏览器语义），计数变成 3
        JS_CHECK(page_element_text(sp, "cnt", text, sizeof(text)) && strcmp(text, "ev3") == 0,
                 "JS 写 scrollTop 也派发 scroll 事件（计数 3）");

        // 15. ScrollTop for non-roller containers (overflow:hidden) is permanently 0, unwritten and unreported Wrong.
        // 15. 非滚动容器（overflow:hidden）的 scrollTop 恒为 0，写不进去也不报错
        page_tick(sp, 600.0);
        JS_CHECK(page_element_text(sp, "p", text, sizeof(text)) && strcmp(text, "p0") == 0,
                 "overflow:hidden 的 div 写 scrollTop 无效（回读仍是 0）");

        // 16. After the container rolls to the bottom, the extra wheel chain falls to the entire page.
        // 16. 容器滚到底之后，多出来的滚轮链式落到整页（R33 的"链式是特性"）
        page_wheel(sp, 50, 50, 300);
        int top_now = 0;
        if(page_element_text(sp, "top", text, sizeof(text)) && strncmp(text, "top", 3) == 0)
            top_now = atoi(text + 3);
        JS_CHECK(top_now >= 480 && top_now <= 500, "滚到底后容器停在最大位置（约 500）");
        page_wheel(sp, 50, 50, 60);
        JS_CHECK(page_scroll_y(sp) == 60, "容器到底后滚轮链式滚整页（页面到 60）");
        JS_CHECK(page_element_text(sp, "doc", text, sizeof(text)) && strcmp(text, "doc") == 0,
                 "整页滚动时 document 收到了 scroll（与容器不冒泡成对照）");

        // 17. Geometric readings (phase 11): JS :
        // 17. 几何读数（阶段11）：JS 靠 scrollHeight - scrollTop - clientHeight 算"还能滚多远"
        page_tick(sp, 700.0);
        int g_cw = 0, g_ch = 0, g_sh = 0, g_ow = 0, g_ot = -1;
        int g_psh = 0, g_pch = 0, g_dsh = 0, g_dch = 0, g_dt = 0, g_dm = 0;
        bool geo_ok = page_element_text(sp, "geo", text, sizeof(text)) &&
                      sscanf(text, "%d/%d/%d/%d/%d|%d/%d|%d/%d|%d/%d", &g_cw, &g_ch, &g_sh, &g_ow, &g_ot,
                             &g_psh, &g_pch, &g_dsh, &g_dch, &g_dt, &g_dm) == 11;
        JS_CHECK(geo_ok, "几何读数能取到（11 个数都解析出来）");
        JS_CHECK(g_cw == 200 && g_ch == 100 && g_ow == 200,
                 "容器 clientWidth/clientHeight 与 offsetWidth = 200x100");
        JS_CHECK(g_sh == 600, "容器 scrollHeight = 600（内容高度，与 v_scroll 夹取口径自洽）");
        JS_CHECK(g_ot == 0, "容器 offsetTop = 0（文档坐标）");
        JS_CHECK(g_psh == 100 && g_pch == 100,
                 "overflow:hidden 的 scrollHeight = clientHeight（没有 scroll_view，按盒子高度交回）");
        JS_CHECK(g_dch == 300 && g_dsh >= 1200, "documentElement.clientHeight = 300、scrollHeight >= 1200");
        JS_CHECK(g_dt == g_dm && g_dm > 0,
                 "整页滚到底 scrollTop = scrollHeight - clientHeight（两者口径一致）");

        page_destroy(sp);

        // 18-20: Click → JS to write a headless version of the path of the container scrollTop.
        // A single page where the button is located (top left 120 x 40) and does not depend on a layout.
        // 18~20：点击 → JS 写容器 scrollTop（窗口态里"点按钮"这条路径的无头版本）。
        // 单独一页，让按钮的位置是确定的（左上角 120x40），不依赖排版推算。
        static const char *k_click_page =
            "<html><body style=\"margin:0\">"
            "<div id=\"b\" style=\"width:120px;height:40px;background:#4a90e2;color:#fff\">按钮</div>"
            "<div id=\"box\" style=\"width:200px;height:100px;overflow:auto\">"
            "<div style=\"height:600px\">容器内容</div></div>"
            "<div id=\"a\">a0</div>"
            "<script>"
            "document.getElementById('b').addEventListener('click', function(){"
            "  var bx = document.getElementById('box');"
            "  bx.scrollTop = 300;"
            "  document.getElementById('a').textContent = 'a' + bx.scrollTop;"
            "});"
            "</script></body></html>";

        page_t *cp = page_create(k_click_page, 400, 300, &opts);
        if(!cp)
        {
            printf("[js-selftest] FAIL 点击自检页创建失败\n");
            return 1;
        }
        page_mouse_move(cp, 60, 20);
        page_mouse_down(cp, 60, 20, 1);
        page_mouse_up(cp, 60, 20, 1);
        JS_CHECK(page_element_text(cp, "a", text, sizeof(text)) && strcmp(text, "a300") == 0,
                 "点按钮 → 监听器把容器 scrollTop 写成 300，回读 300");
        JS_CHECK(page_scroll_y(cp) == 0, "点按钮改容器滚动时整页没有动（仍是 0）");
        // Click at the same location again: The value is the same. No more scrolls.
        // 同一个位置再点一次：值相同 → 不该再派发 scroll（没动就没事件，浏览器同语义）
        page_mouse_down(cp, 60, 20, 1);
        page_mouse_up(cp, 60, 20, 1);
        JS_CHECK(page_element_text(cp, "a", text, sizeof(text)) && strcmp(text, "a300") == 0,
                 "重复点击写同一个值仍稳定（300）");
        page_destroy(cp);

        // 21-27: Stage 12 keyboard. Keydown/keyup on document must receive Key, KeyCode and Modifier keys;
        // When there's no focus, the event target is the document root, so the keydown monitor ** should not be triggered.
        // 21~27：阶段12 键盘。document 上的 keydown/keyup 必须收到 key、keyCode 与修饰键；
        // 没有焦点时事件目标是 document 根，所以挂在普通元素上的 keydown 监听器**不该**被触发。
        static const char *k_key_page =
            "<html><body style=\"margin:0\">"
            "<div id=\"k\">k</div>"
            "<div id=\"m\">m</div>"
            "<div id=\"ku\">ku0</div>"
            "<div id=\"el\">el0</div>"
            "<div id=\"pv\">pv0</div>"
            "<script>"
            "document.addEventListener('keydown', function(e){"
            "  if(e.key === 'Enter'){ e.preventDefault();"
            "    document.getElementById('pv').textContent = 'pv'; return; }"
            "  document.getElementById('k').textContent = e.type + ':' + e.key + e.keyCode;"
            "  document.getElementById('m').textContent = 's' + (e.shiftKey ? 1 : 0)"
            "    + 'c' + (e.ctrlKey ? 1 : 0) + 'a' + (e.altKey ? 1 : 0);"
            "});"
            "document.addEventListener('keyup', function(e){"
            "  var n = parseInt(document.getElementById('ku').textContent.slice(2)) + 1;"
            "  document.getElementById('ku').textContent = 'ku' + n;"
            "});"
            "document.getElementById('el').addEventListener('keydown', function(){"
            "  document.getElementById('el').textContent = 'elHit';"
            "});"
            "</script></body></html>";

        page_t *kp = page_create(k_key_page, 400, 300, &opts);
        if(!kp)
        {
            printf("[js-selftest] FAIL 键盘自检页创建失败\n");
            return 1;
        }
        int kneed = page_key(kp, 1, "a", 65, 0, 0, NULL);
        JS_CHECK(page_element_text(kp, "k", text, sizeof(text)) && strcmp(text, "keydown:a65") == 0,
                 "keydown 到达 document 监听器，带 key=a 与 keyCode=65");
        JS_CHECK(page_element_text(kp, "m", text, sizeof(text)) && strcmp(text, "s0c0a0") == 0,
                 "无修饰键时 shiftKey/ctrlKey/altKey 均为 false");
        JS_CHECK(kneed == 1, "键盘回调改了 DOM → page_key 报告需要重绘");

        // Press the Shift key
        // 按下 Shift 键
        page_key(kp, 1, "S", 83, 1, 0, NULL);
        JS_CHECK(page_element_text(kp, "m", text, sizeof(text)) && strcmp(text, "s1c0a0") == 0,
                 "Shift 按下时 shiftKey = true");
        // Press the Ctrl key
        // 按下 Ctrl 键
        page_key(kp, 1, "S", 83, 2, 0, NULL);
        JS_CHECK(page_element_text(kp, "m", text, sizeof(text)) && strcmp(text, "s0c1a0") == 0,
                 "Ctrl 按下时 ctrlKey = true");

        page_key(kp, 0, "a", 65, 0, 0, NULL);
        JS_CHECK(page_element_text(kp, "ku", text, sizeof(text)) && strcmp(text, "ku1") == 0,
                 "keyup 到达 document 监听器（计数 1）");

        page_key(kp, 1, "Enter", 13, 0, 0, NULL);
        JS_CHECK(page_element_text(kp, "pv", text, sizeof(text)) && strcmp(text, "pv") == 0,
                 "keydown 上可以调用 preventDefault（Enter 分支执行了）");

        // Prevented (phase 12, second phase): page preventDefault returns 1
        // prevented 外传（阶段12 第二片新形参）：页面 preventDefault 了就回传 1
        {
            int pv = 0;
            page_key(kp, 1, "Enter", 13, 0, 0, &pv);
            JS_CHECK(pv == 1, "preventDefault 的结果从 page_key 回传给外壳（prevented=1）");
        }

        JS_CHECK(page_element_text(kp, "el", text, sizeof(text)) && strcmp(text, "el0") == 0,
                 "没有焦点时元素上的 keydown 监听器不触发（事件目标是 document 根）");
        page_destroy(kp);

        // Stage 12: Focus chain. Three things together - active Element Reading, Tab/ Shift+Tab Step,
        // Focus element becomes the target of the keyboard event (keydown monitor on the element ** must be triggered at this time**).
        // 阶段12 第二片：焦点链。三件事一起验——activeElement 读数、Tab/Shift+Tab 步进、
        // 焦点元素成为键盘事件目标（元素上的 keydown 监听器这时**必须**触发）。
        static const char *k_focus_page =
            "<html><body style=\"margin:0\">"
            "<div id=\"a\" tabindex=\"0\">a</div>"
            "<div id=\"b\" tabindex=\"0\">b</div>"
            "<a id=\"c\" href=\"#x\">c</a>"
            "<div id=\"n\">n</div>"
            "<div id=\"ae\">ae</div>"
            "<div id=\"ev\">ev</div>"
            "<script>"
            "var ae = document.getElementById('ae'), ev = document.getElementById('ev');"
            "function upd(){ ae.textContent = (document.activeElement === document.body)"
            "  ? 'body' : document.activeElement.id; }"
            "upd();"
            "['a','b','c'].forEach(function(id){"
            "  var el = document.getElementById(id);"
            "  el.addEventListener('focus', function(){ ev.textContent = 'focus:' + id; upd(); });"
            "  el.addEventListener('blur',  function(){ ev.textContent = 'blur:' + id; upd(); });"
            "  el.addEventListener('keydown', function(e){"
            "    ev.textContent = 'key:' + id + ':' + e.key;"
            "    if(e.key === 'Escape'){ el.blur(); }"
            "  });"
            "});"
            "</script></body></html>";

        page_t *fp = page_create(k_focus_page, 400, 300, &opts);
        if(!fp)
        {
            printf("[js-selftest] FAIL 焦点自检页创建失败\n");
            return 1;
        }
        JS_CHECK(page_element_text(fp, "ae", text, sizeof(text)) && strcmp(text, "body") == 0,
                 "没有焦点时 document.activeElement 交回 body（浏览器同口径）");
        JS_CHECK(page_focus_id(fp, text, sizeof(text)) == 0,
                 "没有焦点时 page_focus_id 返回空（README 里的 '无焦点' 状态可判定）");

        JS_CHECK(page_focus_step(fp, 0) == 1, "Tab 走一格：焦点真的变了（返回 1）");
        {
            char fid[64] = {0};
            JS_CHECK(page_focus_id(fp, fid, sizeof(fid)) == 1 && strcmp(fid, "a") == 0,
                     "第一个 Tab 落到 #a（DOM 文档顺序第一个 [tabindex]）");
        }
        JS_CHECK(page_element_text(fp, "ev", text, sizeof(text)) && strcmp(text, "focus:a") == 0,
                 "换焦点时旧元素派 blur、新元素派 focus（这里没有旧焦点，只有 focus:a）");
        JS_CHECK(page_element_text(fp, "ae", text, sizeof(text)) && strcmp(text, "a") == 0,
                 "activeElement 跟着变成 #a");

        // Focus Drive Keyboard Target: The same key, now the element monitor must receive
        // 焦点驱动键盘目标：同一个按键，现在元素监听器必须收到
        page_key(fp, 1, "x", 88, 0, 0, NULL);
        JS_CHECK(page_element_text(fp, "ev", text, sizeof(text)) && strcmp(text, "key:a:x") == 0,
                 "有焦点时键盘事件目标是焦元素（#a 上的 keydown 监听器收到 key=x）");

        // Tab is driven by page_key (shells are"Tab"only, not focus)
        // Tab 由 page_key 驱动（外壳只传 'Tab'，不自己算焦点）
        page_key(fp, 1, "Tab", 9, 0, 0, NULL);
        {
            char fid[64] = {0};
            JS_CHECK(page_focus_id(fp, fid, sizeof(fid)) == 1 && strcmp(fid, "b") == 0,
                     "键盘 Tab（key=Tab）经 page_key 走到下一个可聚焦元素 #b");
        }
        JS_CHECK(page_element_text(fp, "ev", text, sizeof(text)) && strcmp(text, "focus:b") == 0,
                 "从 #a 走到 #b 时先派 blur:a 再派 focus:b（ev 最后是 focus:b）");

        page_key(fp, 1, "Tab", 9, 1, 0, NULL); /* Shift+Tab */
        {
            char fid[64] = {0};
            JS_CHECK(page_focus_id(fp, fid, sizeof(fid)) == 1 && strcmp(fid, "a") == 0,
                     "Shift+Tab（mods&1）反向走回 #a");
        }

        // Element.blur : Focus element blur, focus clear, activity Element return body
        // element.blur()：焦点元素自己调 blur → 焦点清空、activeElement 回落 body
        page_key(fp, 1, "Escape", 27, 0, 0, NULL);
        JS_CHECK(page_element_text(fp, "ae", text, sizeof(text)) && strcmp(text, "body") == 0,
                 "element.blur() 清掉焦点后 activeElement 回落 body");
        JS_CHECK(page_element_text(fp, "ev", text, sizeof(text)) && strcmp(text, "blur:a") == 0,
                 "blur 事件派发到元素本身（不冒泡，但目标就是它）");

        // Turn around: blur and no focus after → Tab goes in a, b, c (#n is not a focus element, never enters)
        // 回绕：blur 之后没有焦点 → Tab 依次落到 a、b、c（#n 不是可聚焦元素，永远进不去）
        page_key(fp, 1, "Tab", 9, 0, 0, NULL);
        page_key(fp, 1, "Tab", 9, 0, 0, NULL);
        page_key(fp, 1, "Tab", 9, 0, 0, NULL);
        {
            char fid[64] = {0};
            page_focus_id(fp, fid, sizeof(fid));
            JS_CHECK(strcmp(fid, "c") == 0,
                     "连续 Tab 只经过 a/b/c 三个可聚焦元素，#n（无 tabindex）被跳过（第三个落在 #c）");
        }
        page_key(fp, 1, "Tab", 9, 0, 0, NULL);
        {
            char fid[64] = {0};
            page_focus_id(fp, fid, sizeof(fid));
            JS_CHECK(strcmp(fid, "a") == 0, "Tab 到队尾回绕到第一个（#c → #a）");
        }
        page_destroy(fp);

        // Page preventDefault Tab: Focus Do Not Move
        // 页面 preventDefault 了 Tab：焦点不许动（浏览器语义，也是 R36 里记的那条）
        static const char *k_focus_block_page =
            "<html><body style=\"margin:0\">"
            "<div id=\"a\" tabindex=\"0\">a</div>"
            "<div id=\"b\" tabindex=\"0\">b</div>"
            "<script>"
            "document.addEventListener('keydown', function(e){"
            "  if(e.key === 'Tab'){ e.preventDefault(); }"
            "});"
            "document.getElementById('a').focus();"
            "</script></body></html>";

        page_t *bp = page_create(k_focus_block_page, 400, 300, &opts);
        if(!bp)
        {
            printf("[js-selftest] FAIL 焦点拦截自检页创建失败\n");
            return 1;
        }
        {
            int pv = 0;
            char fid[64] = {0};
            page_focus_id(bp, fid, sizeof(fid));
            JS_CHECK(strcmp(fid, "a") == 0, "脚本里的 element.focus() 生效（activeElement 是 #a）");
            page_key(bp, 1, "Tab", 9, 0, 0, &pv);
            JS_CHECK(pv == 1, "Tab 被页面 preventDefault → prevented 回传 1");
            page_focus_id(bp, fid, sizeof(fid));
            JS_CHECK(strcmp(fid, "a") == 0, "Tab 被 preventDefault 后焦点不动（仍在 #a）");
        }
        page_destroy(bp);

        // Stage 12, three: Single-line input box. Six things.
        // The opening value of 1 `<input value="abc">` has been entered DOM (or the first painting is empty);
        // 2 Typing, Backspace/Delete delete characters; 3 Direction keys/Home/End migration cursor;
        // 4 `input` each value changes;5 leave the input box and the value changes `change`;
        // 6 Programmatic writing `element.value` will change DOM, but will not be issued `input` (browsers of the same calibre).
        // 阶段12 第三片：单行输入框。验六件事——
        // ① `<input value="abc">` 的初值进了 DOM（否则第一次画出来是空框）；
        // ② 打字插入、Backspace/Delete 删字符；③ 方向键/Home/End 移光标；
        // ④ `input` 事件每次值变都发；⑤ 离开输入框且值变过 → `change`；
        // ⑥ 程序化写 `element.value` 会改 DOM 但不发 `input`（浏览器同口径）。
        static const char *k_input_page =
            "<html><body style=\"margin:0\">"
            "<input id=\"ti\" type=\"text\" value=\"abc\">"
            "<input id=\"t2\" type=\"text\">"
            "<div id=\"v\">v:</div>"
            "<div id=\"c\">c:</div>"
            "<div id=\"ie\">i0</div>"
            "<div id=\"ce\">ch0</div>"
            "<div id=\"w\">w:</div>"
            "<script>"
            "var ti=document.getElementById('ti'), t2=document.getElementById('t2');"
            "var v=document.getElementById('v'), c=document.getElementById('c');"
            "var ie=document.getElementById('ie'), ce=document.getElementById('ce'), w=document.getElementById('w');"
            "var ni=0, nc=0;"
            "function paint(){"
            "  v.textContent='v:'+ti.value;"
            "  c.textContent='c:'+ti.selectionStart;"
            "  ie.textContent='i'+ni;"
            "  ce.textContent='ch'+nc;"
            "}"
            "ti.addEventListener('input', function(){ ni++; paint(); });"
            "ti.addEventListener('keyup', function(){ paint(); });"
            "ti.addEventListener('focus', function(){ paint(); });"
            "ti.addEventListener('change', function(){ nc++; paint(); });"
            "document.addEventListener('keydown', function(e){"
            "  if(e.key === 'F3'){ t2.value='中文'; w.textContent='w:'+t2.value+'/'+t2.selectionStart; }"
            "  if(e.key === 'F4'){ ti.selectionStart = 2; }"
            "});"
            "ti.focus(); paint();"
            "</script></body></html>";

        page_t *ip = page_create(k_input_page, 400, 300, &opts);
        if(!ip)
        {
            printf("[js-selftest] FAIL 输入框自检页创建失败\n");
            return 1;
        }
        JS_CHECK(page_element_text(ip, "v", text, sizeof(text)) && strcmp(text, "v:abc") == 0,
                 "<input value=\"abc\"> 的初值搬进 DOM 文本（第一帧画出来就有值）");
        JS_CHECK(page_element_text(ip, "c", text, sizeof(text)) && strcmp(text, "c:3") == 0,
                 "焦点进入输入框后光标在末尾（selectionStart = 值长度 3）");

        page_key(ip, 1, "d", 68, 0, 0, NULL);
        page_key(ip, 0, "d", 68, 0, 0, NULL);
        JS_CHECK(page_element_text(ip, "v", text, sizeof(text)) && strcmp(text, "v:abcd") == 0,
                 "打字 d 插到光标处：值变成 abcd");
        JS_CHECK(page_element_text(ip, "c", text, sizeof(text)) && strcmp(text, "c:4") == 0,
                 "插入后光标跟着前进到 4");
        JS_CHECK(page_element_text(ip, "ie", text, sizeof(text)) && strcmp(text, "i1") == 0,
                 "值变一次就派一次 input（i1）");

        page_key(ip, 1, "Backspace", 8, 0, 0, NULL);
        page_key(ip, 0, "Backspace", 8, 0, 0, NULL);
        JS_CHECK(page_element_text(ip, "v", text, sizeof(text)) && strcmp(text, "v:abc") == 0,
                 "Backspace 删掉光标前一个字符：回到 abc");
        JS_CHECK(page_element_text(ip, "ie", text, sizeof(text)) && strcmp(text, "i2") == 0,
                 "删除也算一次 input（i2）");

        // Move cursor + plugin: abc cursor 3 → ← ← Z abZc, cursor 3
        // 移光标 + 插字：abc 光标 3 → ← 到 2 → 插 Z → abZc、光标 3
        page_key(ip, 1, "ArrowLeft", 37, 0, 0, NULL);
        page_key(ip, 0, "ArrowLeft", 37, 0, 0, NULL);
        JS_CHECK(page_element_text(ip, "c", text, sizeof(text)) && strcmp(text, "c:2") == 0,
                 "← 把光标移到 2（只移光标，不发 input）");
        // Shift+Z:key continues to have lowercase caliber, but the character is Z ASCII
        // Shift+Z：key 仍给小写口径，但字符是 Z 的 ASCII
        page_key(ip, 1, "Z", 90, 1, 0, NULL);
        page_key(ip, 0, "Z", 90, 1, 0, NULL);
        JS_CHECK(page_element_text(ip, "v", text, sizeof(text)) && strcmp(text, "v:abZc") == 0,
                 "在光标处插入 Z：abZc（插入位置跟着光标走，不是只追加到末尾）");

        page_key(ip, 1, "Delete", 46, 0, 0, NULL);
        page_key(ip, 0, "Delete", 46, 0, 0, NULL);
        JS_CHECK(page_element_text(ip, "v", text, sizeof(text)) && strcmp(text, "v:abZ") == 0,
                 "Delete 删掉光标后一个字符：abZ（光标没动，删的是后面的 c）");

        page_key(ip, 1, "Home", 36, 0, 0, NULL);
        page_key(ip, 0, "Home", 36, 0, 0, NULL);
        JS_CHECK(page_element_text(ip, "c", text, sizeof(text)) && strcmp(text, "c:0") == 0,
                 "Home 把光标移到 0");
        page_key(ip, 1, "End", 35, 0, 0, NULL);
        page_key(ip, 0, "End", 35, 0, 0, NULL);
        JS_CHECK(page_element_text(ip, "c", text, sizeof(text)) && strcmp(text, "c:3") == 0,
                 "End 把光标移到末尾 3");

        // Stage 16, first line: Chinese can only go TEXT_INPUT this channel.
        // The value changed from"abZ"to"abZ"and the cursor is ** code ** subscript 5 (by 9) -- two things are tested here.
        // 阶段16 第一片：中文只能走 TEXT_INPUT 这条通道（按键给不出汉字）。
        // 值从 "abZ" 变 "abZ汉字"，光标是**码点**下标 5（字节是 9）——这里同时验了两件事。
        page_text_input(ip, "汉字");
        JS_CHECK(page_element_text(ip, "v", text, sizeof(text)) && strcmp(text, "v:abZ汉字") == 0,
                 "TEXT_INPUT 插中文：值变成 abZ汉字");
        JS_CHECK(page_element_text(ip, "c", text, sizeof(text)) && strcmp(text, "c:5") == 0,
                 "selectionStart 是码点下标 5（不是字节 9）");
        JS_CHECK(page_element_text(ip, "ie", text, sizeof(text)) && strcmp(text, "i5") == 0,
                 "中文插入也派 input（i5）");

        page_key(ip, 1, "Backspace", 8, 0, 0, NULL);
        page_key(ip, 0, "Backspace", 8, 0, 0, NULL);
        JS_CHECK(page_element_text(ip, "v", text, sizeof(text)) && strcmp(text, "v:abZ汉") == 0,
                 "Backspace 删的是**一个码点**（删掉「字」，不是删掉三个字节里的一个）");
        JS_CHECK(page_element_text(ip, "c", text, sizeof(text)) && strcmp(text, "c:4") == 0,
                 "删完一个码点，光标回到 4");

        page_key(ip, 1, "ArrowLeft", 37, 0, 0, NULL);
        page_key(ip, 0, "ArrowLeft", 37, 0, 0, NULL);
        JS_CHECK(page_element_text(ip, "c", text, sizeof(text)) && strcmp(text, "c:3") == 0,
                 "← 一次跨过一个中文字符（码点 4 → 3）");

        // Cross-character: insert an e (U+00E9,2 bytes) with a note in front of Han, by code point Fine.
        // 跨字符混排：在「汉」前面插一个带音标的 e（U+00E9，2 字节），位置按码点算
        page_text_input(ip, "\xC3\xA9");
        JS_CHECK(page_element_text(ip, "v", text, sizeof(text)) && strcmp(text, "v:abZé汉") == 0,
                 "多字节非 ASCII（é）也走 TEXT_INPUT，插在光标处");

        // JS Speculation Start is also code point subscript: set 2 → Cursor in front of Z and insert X
        // JS 侧写 selectionStart 也是码点下标：set 2 → 光标落在 Z 前面，再插 X
        page_key(ip, 1, "F4", 117, 0, 0, NULL);
        page_key(ip, 0, "F4", 117, 0, 0, NULL);
        page_text_input(ip, "X");
        JS_CHECK(page_element_text(ip, "v", text, sizeof(text)) && strcmp(text, "v:abXZé汉") == 0,
                 "JS 设 selectionStart=2 后插 X：abXZé汉（码点下标换算成字节落点是对的）");

        // Programmatic grant: Change DOM, interface will be rebuilt, but** not sent**
        // 程序化赋值：改 DOM、界面会重建，但**不发 input**
        page_key(ip, 1, "F3", 114, 0, 0, NULL);
        page_key(ip, 0, "F3", 114, 0, 0, NULL);
        JS_CHECK(page_element_text(ip, "w", text, sizeof(text)) && strcmp(text, "w:中文/2") == 0,
                 "程序化 t2.value='中文' 生效，且未聚焦时 selectionStart 也是码点 2（不是字节 6）");
        JS_CHECK(page_element_text(ip, "ie", text, sizeof(text)) && strcmp(text, "i8") == 0,
                 "程序化赋值不发 input（计数仍是 i8 —— 前面 d/Backspace/Z/Delete/汉字/Backspace/é/X 各一次）");

        // Tab leaving: value changed → sent change, then blur; focus on next input box t2
        // Tab 离开：值变过 → 先派 change，再 blur；焦点落到下一个输入框 t2
        page_key(ip, 1, "Tab", 9, 0, 0, NULL);
        JS_CHECK(page_element_text(ip, "ce", text, sizeof(text)) && strcmp(text, "ch1") == 0,
                 "离开输入框且值变过 → change 派发一次（ch1）");
        {
            char fid[64] = {0};
            page_focus_id(ip, fid, sizeof(fid));
            JS_CHECK(strcmp(fid, "t2") == 0, "Tab 从 #ti 走到下一个输入框 #t2");
        }
        // New input box is empty: cursor 0, type at 0 bit
        // 新输入框是空值：光标 0，打字就插在第 0 位
        page_key(ip, 1, "a", 65, 0, 0, NULL);
        page_key(ip, 0, "a", 65, 0, 0, NULL);
        {
            char dv[64] = {0};
            JS_CHECK(page_element_text(ip, "v", text, sizeof(text)) && strcmp(text, "v:abXZé汉") == 0,
                     "焦点换到 #t2 后，往旧框打字不会改旧框的值（ti 仍是 abXZé汉）");
            (void) dv;
        }
        page_destroy(ip);

        // --------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------
        // Seven things.
        // 1 Click the input box to focus (only Tab and JS were previously able to enter);
        // 2 Press the click x for the nearest ** character boundary** (not"point entry box to end");
        // 3 Shift+ Orientation Key amplifier, clear the constituency without calling Shift; 4 Ctrl+A is all selected;
        // 5 Type the entire paragraph off and Backspace/Delete delete when there are constituencies;
        // 6 Left to drag to change the campaign end of the constituency (the anchor is not moved and the drop back into the cursor);
        // 7 JS side setSelectionRange() / select() calibration of code points for self-impositionStart/End.
        // Good coordinates: body margin 0, input on left, no border/pading, font-size 14,
        // So the x is"how many pixels to the right"and the nearest border is the end when the text is beyond the width.
        // ------------------ 阶段16 第二片：点选落点 + 选区 ------------------
        // 验七件事——
        // ① 点击输入框才聚焦（此前只有 Tab 与 JS 的 focus() 能进来）；
        // ② 落点按点击的 x 找最近的**字符边界**（不是"点进框就跳到末尾"）；
        // ③ Shift+方向键扩选、不按 Shift 移动就清选区；④ Ctrl+A 全选；
        // ⑤ 有选区时打字顶掉整段、Backspace / Delete 删整段；
        // ⑥ 左键拖动改选区活动端（锚点不动，拖回原处退化成光标）；
        // ⑦ JS 侧 setSelectionRange() / select() 与 selectionStart/End 的码点口径。
        // 坐标好算：body margin 0、input 贴在左上、无 border/padding、font-size 14，
        // 所以 x 就是"文字往右多少像素"，x 超出文字宽度时最近边界是末尾。
        static const char *k_sel_page =
            "<html><body style=\"margin:0\">"
            "<input id=\"ti\" type=\"text\" value=\"abcdef\" "
            "style=\"width:200px;height:30px;padding:0;border:0;font-size:14px\">"
            "<div id=\"s\">s:</div><div id=\"v\">v:</div><div id=\"c\">c:</div>"
            "<script>"
            "var ti=document.getElementById('ti');"
            "var s=document.getElementById('s'), v=document.getElementById('v'), c=document.getElementById('c');"
            "function paint(){"
            "  s.textContent='s:'+ti.selectionStart+'-'+ti.selectionEnd;"
            "  v.textContent='v:'+ti.value;"
            "  c.textContent='c:'+ti.selectionEnd;"
            "}"
            "ti.addEventListener('keyup',paint);ti.addEventListener('input',paint);"
            "ti.addEventListener('focus',paint);ti.addEventListener('blur',paint);"
            "ti.addEventListener('click',paint);"
            "document.addEventListener('keydown',function(e){"
            "  if(e.key==='F3'){ ti.select(); paint(); }"
            "  if(e.key==='F6'){ ti.value='abcdef'; ti.setSelectionRange(1,4); paint(); }"
            "  if(e.key==='F7'){ ti.setSelectionRange(0,2); paint(); }"
            "});"
            "</script></body></html>";

        page_t *slp = page_create(k_sel_page, 400, 300, &opts);
        if(!slp)
        {
            printf("[js-selftest] FAIL 选区自检页创建失败\n");
            return 1;
        }
        JS_CHECK(page_editing(slp) == 0,
                 "新建页面没有焦点（不再靠页脚 focus() 兜底：点进去才算进去）");

        // 1 Click Focus + 2 Point leftmost = Cursor 0.
        // First mouse move: the MOTION of the SDL in the real window is always before the key is pressed, and the litehtml hits
        // Press the currently suspended element (p->doc-> get_over_element()) to hit empty when there is no motion.
        // This sequence is followed in the self-inspection to measure the true sequence of events, not the shortcut that is unique to self-censorship.
        // ① 点击聚焦 + ② 点最左边 = 光标 0。
        // 先来一次鼠标移动：真实窗口里 SDL 的 MOTION 总在按键之前，而 litehtml 的命中
        // 靠"当前悬停元素"（p->doc->get_over_element()），没有 motion 时按下会命中空。
        // 自检里照这个顺序走，才测的是真实事件序列，不是自检特有的捷径。
        page_mouse_move(slp, 1, 5);
        page_mouse_down(slp, 1, 5, 1);
        page_mouse_up(slp, 1, 5, 1);
        JS_CHECK(page_editing(slp) == 1, "点击输入框 → 聚焦（page_editing = 1）");
        {
            char fid[64] = {0};
            page_focus_id(slp, fid, sizeof(fid));
            JS_CHECK(strcmp(fid, "ti") == 0, "点击聚焦后 activeElement 是 #ti");
        }
        JS_CHECK(page_element_text(slp, "c", text, sizeof(text)) && strcmp(text, "c:0") == 0,
                 "点在文字最左边 → 光标落在码点 0");

        // Point to the right blank (x=199, end of text)
        // 点在右侧空白（x=199，已过文字末尾）→ 最近边界是末尾 6
        page_mouse_move(slp, 199, 5);
        page_mouse_down(slp, 199, 5, 1);
        page_mouse_up(slp, 199, 5, 1);
        JS_CHECK(page_element_text(slp, "c", text, sizeof(text)) && strcmp(text, "c:6") == 0,
                 "点在文字右边空白 → 光标落到末尾 6（按最近字符边界，不是「点了就末尾」）");

        // Point in the middle (x = 20): It has to be between 0 and 6. Prove that the drop point is real x
        // 点在中间（x=20）：必须落在 0 与 6 之间，证明落点真的看了 x
        page_mouse_move(slp, 20, 5);
        page_mouse_down(slp, 20, 5, 1);
        page_mouse_up(slp, 20, 5, 1);
        {
            int cp = -1;
            if(page_element_text(slp, "c", text, sizeof(text))) sscanf(text, "c:%d", &cp);
            JS_CHECK(cp > 0 && cp < 6, "点在文字中间 → 光标落在 0 与 6 之间（落点按 x 算）");
        }

        // 3 Shift+← Twice: from 6 to [4,6], original constituency ef
        // ③ Shift+← 两次：从 6 扩到 [4,6]，选区原文 ef
        page_mouse_move(slp, 199, 5);
        page_mouse_down(slp, 199, 5, 1);
        page_mouse_up(slp, 199, 5, 1);
        page_key(slp, 1, "ArrowLeft", 37, 1, 0, NULL);
        page_key(slp, 0, "ArrowLeft", 37, 1, 0, NULL);
        page_key(slp, 1, "ArrowLeft", 37, 1, 0, NULL);
        page_key(slp, 0, "ArrowLeft", 37, 1, 0, NULL);
        {
            int a = 0, b = 0;
            JS_CHECK(page_sel_cp(slp, &a, &b) == 1 && a == 4 && b == 6,
                     "Shift+← 两次：选区是码点 [4,6]（锚点在 6 不动，活动端跟手）");
            char sbuf[64] = {0};
            JS_CHECK(page_sel_text(slp, sbuf, sizeof(sbuf)) == 2 && strcmp(sbuf, "ef") == 0,
                     "选区原文是 ef（按 UTF-8 字节切，不切开多字节字符）");
        }
        JS_CHECK(page_element_text(slp, "s", text, sizeof(text)) && strcmp(text, "s:4-6") == 0,
                 "JS 侧 selectionStart/End 跟着选区走（4-6）");

        // Do not press Shift Press ←: Cursor down to the left of the constituency and the constituency disappears
        // 不按 Shift 按 ←：光标落到选区左端，选区消失
        page_key(slp, 1, "ArrowLeft", 37, 0, 0, NULL);
        page_key(slp, 0, "ArrowLeft", 37, 0, 0, NULL);
        {
            int a = 0, b = 0;
            JS_CHECK(page_sel_cp(slp, &a, &b) == 0, "不按 Shift 移动 → 选区清掉");
        }
        JS_CHECK(page_element_text(slp, "c", text, sizeof(text)) && strcmp(text, "c:4") == 0,
                 "有选区时按 ←：光标落到选区**左端**（4，不是往左再退一格）");

        // Four: Ctrl plus A selects all
        // ④ Ctrl+A 全选
        page_key(slp, 1, "a", 65, 2, 0, NULL);
        page_key(slp, 0, "a", 65, 2, 0, NULL);
        {
            int a = 0, b = 0;
            JS_CHECK(page_sel_cp(slp, &a, &b) == 1 && a == 0 && b == 6,
                     "Ctrl+A 全选：码点 [0,6]（它不该被「Ctrl 组合一律放行」那道闸挡掉）");
        }
        JS_CHECK(page_element_text(slp, "s", text, sizeof(text)) && strcmp(text, "s:0-6") == 0,
                 "全选后 selectionStart/End = 0-6");

        // 5 Typing = whole paragraph replacement when selection is available
        // ⑤ 有选区时打字 = 整段替换
        page_key(slp, 1, "Q", 81, 0, 0, NULL);
        page_key(slp, 0, "Q", 81, 0, 0, NULL);
        JS_CHECK(page_element_text(slp, "v", text, sizeof(text)) && strcmp(text, "v:Q") == 0,
                 "有选区时打字 → 顶掉整段（abcdef 变成 Q）");
        JS_CHECK(page_element_text(slp, "c", text, sizeof(text)) && strcmp(text, "c:1") == 0,
                 "替换后光标在 Q 之后（1），选区清掉");
        {
            int a = 0, b = 0;
            JS_CHECK(page_sel_cp(slp, &a, &b) == 0, "替换后没有选区");
        }

        // 7 JS side set SelectionRange : value abcdef
        // ⑦ JS 侧 setSelectionRange：值 abcdef 上选 [1,4]
        page_key(slp, 1, "F6", 117, 0, 0, NULL);
        page_key(slp, 0, "F6", 117, 0, 0, NULL);
        JS_CHECK(page_element_text(slp, "s", text, sizeof(text)) && strcmp(text, "s:1-4") == 0,
                 "JS 调 setSelectionRange(1,4) 生效（selectionStart/End = 1-4）");
        {
            int a = 0, b = 0;
            char sbuf[64] = {0};
            JS_CHECK(page_sel_cp(slp, &a, &b) == 1 && a == 1 && b == 4,
                     "setSelectionRange 落到宿主的选区上（码点 [1,4]）");
            JS_CHECK(page_sel_text(slp, sbuf, sizeof(sbuf)) == 3 && strcmp(sbuf, "bcd") == 0,
                     "选区原文是 bcd");
        }

        // Five: Backspace deletes the selection
        // ⑤ Backspace 有选区时删除整段
        page_key(slp, 1, "Backspace", 8, 0, 0, NULL);
        page_key(slp, 0, "Backspace", 8, 0, 0, NULL);
        JS_CHECK(page_element_text(slp, "v", text, sizeof(text)) && strcmp(text, "v:aef") == 0,
                 "Backspace 有选区：删掉 bcd，值变成 aef（不是只删掉 f 一个字符）");

        // 5 Delete has a constituency and delete the entire section.
        // ⑤ Delete 有选区 → 同样删整段（F7 再选 [0,2]）
        page_key(slp, 1, "F7", 118, 0, 0, NULL);
        page_key(slp, 0, "F7", 118, 0, 0, NULL);
        page_key(slp, 1, "Delete", 46, 0, 0, NULL);
        page_key(slp, 0, "Delete", 46, 0, 0, NULL);
        JS_CHECK(page_element_text(slp, "v", text, sizeof(text)) && strcmp(text, "v:f") == 0,
                 "Delete 有选区：删掉 ae，值变成 f");

        // Seven: calling select selects all
        // ⑦ select() 全选
        page_key(slp, 1, "F3", 114, 0, 0, NULL);
        page_key(slp, 0, "F3", 114, 0, 0, NULL);
        JS_CHECK(page_element_text(slp, "s", text, sizeof(text)) && strcmp(text, "s:0-1") == 0,
                 "JS 调 select() 全选：selectionStart/End = 0-1（当前值只有一个字符）");

        // 6 Mouse Drag: value to abcdef, from head to end
        // ⑥ 鼠标拖动：值换回 abcdef，从头拖到尾
        page_key(slp, 1, "F6", 117, 0, 0, NULL);
        page_key(slp, 0, "F6", 117, 0, 0, NULL);
        page_mouse_move(slp, 1, 5);
        page_mouse_down(slp, 1, 5, 1);
        page_mouse_up(slp, 1, 5, 1);
        JS_CHECK(page_mouse_drag(slp, 199, 5) == 1, "按住左键拖到右边 → 需要重画（选区跟着长）");
        {
            int a = 0, b = 0;
            char sbuf[64] = {0};
            JS_CHECK(page_sel_cp(slp, &a, &b) == 1 && a == 0 && b == 6,
                     "拖动选字：锚点 0 不动，活动端跟到 6（码点 [0,6]）");
            JS_CHECK(page_sel_text(slp, sbuf, sizeof(sbuf)) == 6 && strcmp(sbuf, "abcdef") == 0,
                     "拖出来的选区原文是 abcdef");
        }
        // Drag it back: Not"cancelled drag,"but the constituency shrunk. Indicators
        // 拖回原处：不是"取消拖动"，是选区缩没了 → 退化回光标
        JS_CHECK(page_mouse_drag(slp, 1, 5) == 1, "拖回起点 → 仍要重画（选区缩回去）");
        {
            int a = 0, b = 0;
            JS_CHECK(page_sel_cp(slp, &a, &b) == 0, "拖回原处 → 选区塌掉（退化成光标，不是取消拖动）");
        }

        // Point to outside input box → lost focus (blur in musedown phase)
        // 点到输入框以外 → 失焦（浏览器在 mousedown 阶段就 blur）
        page_mouse_move(slp, 250, 80);
        page_mouse_down(slp, 250, 80, 1);
        page_mouse_up(slp, 250, 80, 1);
        JS_CHECK(page_editing(slp) == 0, "点到输入框以外 → 失焦（page_editing 回 0）");
        page_destroy(slp);

        /* ------------------ 阶段17 第十二片：contenteditable / textarea / 表单约束 ------------------ */
        static const char *k_edit_page =
            "<html><body style=\"margin:0;font-size:14px\">"
            "<div id=\"ed\" contenteditable=\"true\" "
            "style=\"width:200px;height:28px;padding:0;border:0\">abc</div>"
            "<textarea id=\"ta\" style=\"width:200px;height:50px;padding:0;border:0\">l1\nl2</textarea>"
            "<input id=\"ro\" readonly value=\"fix\" "
            "style=\"width:200px;height:28px;padding:0;border:0\">"
            "<input id=\"ml\" maxlength=\"3\" value=\"ab\" "
            "style=\"width:200px;height:28px;padding:0;border:0\">"
            "<div id=\"w\" contenteditable=\"true\" "
            "style=\"width:200px;height:28px;padding:0;border:0\">one two</div>"
            "<div id=\"cnt\">cnt:0</div>"
            "<script>"
            "var n=0;"
            "document.getElementById('ed').addEventListener('input',function(){"
            " n++; document.getElementById('cnt').textContent='cnt:'+n; });"
            "</script></body></html>";

        page_t *edp = page_create(k_edit_page, 400, 300, &opts);
        if(!edp)
        {
            printf("[js-selftest] FAIL contenteditable 自检页创建失败\n");
            return 1;
        }
        page_mouse_move(edp, 5, 5);
        page_mouse_down(edp, 5, 5, 1);
        page_mouse_up(edp, 5, 5, 1);
        JS_CHECK(page_editing(edp) == 1, "点 contenteditable → 进入编辑态（page_editing = 1）");
        {
            char fid[64] = {0};
            page_focus_id(edp, fid, sizeof(fid));
            JS_CHECK(strcmp(fid, "ed") == 0, "contenteditable 获得焦点（activeElement = #ed）");
        }
        page_key(edp, 1, "End", 35, 0, 0, NULL);
        page_key(edp, 0, "End", 35, 0, 0, NULL);
        page_key(edp, 1, "d", 68, 0, 0, NULL);
        page_key(edp, 0, "d", 68, 0, 0, NULL);
        JS_CHECK(page_element_text(edp, "ed", text, sizeof(text)) && strcmp(text, "abcd") == 0,
                 "contenteditable 打字追加：abc → abcd");
        page_key(edp, 1, "Backspace", 8, 0, 0, NULL);
        page_key(edp, 0, "Backspace", 8, 0, 0, NULL);
        JS_CHECK(page_element_text(edp, "ed", text, sizeof(text)) && strcmp(text, "abc") == 0,
                 "contenteditable Backspace 删一个码点：abcd → abc");
        JS_CHECK(page_element_text(edp, "cnt", text, sizeof(text)) && strcmp(text, "cnt:2") == 0,
                 "contenteditable 每次改动都派发 input（计数 2）");

        // Textarea: Tab past (coordinate clicks will be influenced by line height, instead of keyboard focus)
        // textarea：Tab 过去（坐标点击会受行高影响，改用键盘走焦点）
        page_key(edp, 1, "Tab", 9, 0, 0, NULL);
        page_key(edp, 0, "Tab", 9, 0, 0, NULL);
        {
            char fid[64] = {0};
            page_focus_id(edp, fid, sizeof(fid));
            JS_CHECK(strcmp(fid, "ta") == 0, "Tab 到 textarea（activeElement = #ta）");
        }
        page_key(edp, 1, "End", 35, 0, 0, NULL);
        page_key(edp, 0, "End", 35, 0, 0, NULL);
        page_key(edp, 1, "Enter", 13, 0, 0, NULL);
        page_key(edp, 0, "Enter", 13, 0, 0, NULL);
        page_key(edp, 1, "z", 90, 0, 0, NULL);
        page_key(edp, 0, "z", 90, 0, 0, NULL);
        page_element_text(edp, "ta", text, sizeof(text));
        JS_CHECK(page_element_text(edp, "ta", text, sizeof(text)) && strcmp(text, "l1\nl2\nz") == 0,
                 "textarea 里 Enter 插换行、再打 z：l1\\nl2\\nz");
        page_key(edp, 1, "ArrowUp", 38, 0, 0, NULL);
        page_key(edp, 0, "ArrowUp", 38, 0, 0, NULL);
        page_key(edp, 1, "q", 81, 0, 0, NULL);
        page_key(edp, 0, "q", 81, 0, 0, NULL);
        JS_CHECK(page_element_text(edp, "ta", text, sizeof(text)) && strcmp(text, "l1\nlq2\nz") == 0,
                 "textarea ArrowUp 回到上一行同列（q 插在 l 后 → l1\\nlq2\\nz）");

        // Once more from texturea
        // readonly：从 textarea 再 Tab 一次
        page_key(edp, 1, "Tab", 9, 0, 0, NULL);
        page_key(edp, 0, "Tab", 9, 0, 0, NULL);
        {
            char fid[64] = {0};
            page_focus_id(edp, fid, sizeof(fid));
            JS_CHECK(strcmp(fid, "ro") == 0, "Tab 到 readonly 输入框（activeElement = #ro）");
        }
        page_key(edp, 1, "q", 81, 0, 0, NULL);
        page_key(edp, 0, "q", 81, 0, 0, NULL);
        JS_CHECK(page_element_text(edp, "ro", text, sizeof(text)) && strcmp(text, "fix") == 0,
                 "readonly 输入框拒绝打字（仍是 fix）");
        page_key(edp, 1, "Tab", 9, 0, 0, NULL);
        page_key(edp, 0, "Tab", 9, 0, 0, NULL);
        {
            char fid[64] = {0};
            page_focus_id(edp, fid, sizeof(fid));
            JS_CHECK(strcmp(fid, "ml") == 0, "Tab 到 maxlength 输入框（activeElement = #ml）");
        }
        page_key(edp, 1, "End", 35, 0, 0, NULL);
        page_key(edp, 0, "End", 35, 0, 0, NULL);
        page_key(edp, 1, "c", 67, 0, 0, NULL);
        page_key(edp, 0, "c", 67, 0, 0, NULL);
        JS_CHECK(page_element_text(edp, "ml", text, sizeof(text)) && strcmp(text, "abc") == 0,
                 "maxlength=3：ab + c → abc（刚好到上限）");
        page_key(edp, 1, "d", 68, 0, 0, NULL);
        page_key(edp, 0, "d", 68, 0, 0, NULL);
        JS_CHECK(page_element_text(edp, "ml", text, sizeof(text)) && strcmp(text, "abc") == 0,
                 "maxlength=3：再打 d 被拒（仍是 abc）");

        // Double-click the word / triple-click the line (contenteditable)
        // 双击选词 / 三击选行（contenteditable 里）
        page_key(edp, 1, "Tab", 9, 0, 0, NULL);
        page_key(edp, 0, "Tab", 9, 0, 0, NULL);
        page_mouse_down_clicks(edp, 199, 120, 1, 2);
        {
            char sbuf[64] = {0};
            JS_CHECK(page_sel_text(edp, sbuf, sizeof(sbuf)) == 3 && strcmp(sbuf, "two") == 0,
                     "双击选词：one two 末尾双击选中 two");
        }
        page_mouse_down_clicks(edp, 199, 120, 1, 3);
        {
            char sbuf[64] = {0};
            JS_CHECK(page_sel_text(edp, sbuf, sizeof(sbuf)) == 7 && strcmp(sbuf, "one two") == 0,
                     "三击选整行：选中整段 one two");
        }
        page_destroy(edp);

        /* ------------------ 阶段17 第十三片：ResizeObserver / IntersectionObserver ------------------ */
        static const char *k_obs_page =
            "<html><body style=\"margin:0;font-size:14px\">"
            "<div id=\"ob\" style=\"width:200px;height:50px;background:#ccd\"></div>"
            "<div id=\"op\">n=0,w=0</div>"
            "<div id=\"op2\">hit=?</div>"
            "<script>"
            "var n=0;"
            "var ro=new ResizeObserver(function(es){ n++;"
            "  var e=document.getElementById('op');"
            "  e.textContent='n='+n+',w='+es[0].contentRect.width; });"
            "ro.observe(document.getElementById('ob'));"
            "var io=new IntersectionObserver(function(es){"
            "  document.getElementById('op2').textContent='hit='+es[0].isIntersecting; });"
            "io.observe(document.getElementById('ob'));"
            "setTimeout(function(){ document.getElementById('ob').style.width='300px'; },100);"
            "</script></body></html>";

        page_t *obp = page_create(k_obs_page, 400, 300, &opts);
        if(!obp)
        {
            printf("[js-selftest] FAIL 观察者自检页创建失败\n");
            return 1;
        }
        // First round: two observers line up once each 100 ms
        // 首轮：两个观察者各自排一次 100 ms 轮询
        page_tick(obp, 0);
        // Queries first 200, then syle 300.
        // 轮询先看到 200，随后 style 改 300
        page_tick(obp, 150);
        // Force a reconstruction, get BoundingClientRect read the new width
        // 逼一次重建，让 getBoundingClientRect 读到新宽
        page_document_height(obp);
        // Second round of inquiry delivery 300
        // 第二轮轮询交付 300
        page_tick(obp, 350);
        JS_CHECK(page_element_text(obp, "op", text, sizeof(text)) != 0,
                 "观察者自检页有读数（#op）");
        JS_CHECK(strstr(text, "w=300") != NULL, "ResizeObserver 在重建后交付新宽 300");
        JS_CHECK(strstr(text, "n=2") != NULL, "ResizeObserver 首轮 200 + 次轮 300 = 两次");
        JS_CHECK(page_element_text(obp, "op2", text, sizeof(text)) != 0 &&
                     strstr(text, "hit=true") != NULL,
                 "IntersectionObserver 视口内 isIntersecting=true");
        page_destroy(obp);

        // Phase 13 First: localStorage (value / landing / cap / cross page examples)
        // The library file is located by base_dir hash, so self-inspection uses the false directory"selftest__", separate from the library of the real page.
        // It's all about text reading, not pixels: it's about"values, not discs"and what's behind it.
        // ------------------ 阶段13 第一片：localStorage（值 / 落盘 / 上限 / 跨页面实例） ------------------
        // 库文件按 base_dir 散列定位，所以自检用 "__selftest__" 这个假目录，跟真实页面的库隔开。
        // 断言全看文本读数，不看像素：这一片要验的是"值对不对、写没写盘"，画出来什么样是后面 dirty 的事。
        static const char *k_storage_page =
            "<html><body style=\"margin:0\">"
            "<div id=\"r1\">r1:</div><div id=\"r2\">r2:</div><div id=\"r3\">r3:</div>"
            "<div id=\"r4\">r4:</div><div id=\"r5\">r5:</div><div id=\"r6\">r6:</div>"
            "<div id=\"r7\">r7:</div><div id=\"r8\">r8:</div><div id=\"r9\">r9:</div>"
            "<div id=\"r10\">r10:</div>"
            "<script>"
            "function s(id, v){ document.getElementById(id).textContent = id + ':' + v; }"
            "localStorage.clear();"
            "localStorage.setItem('alpha', '1');"
            "s('r1', localStorage.getItem('alpha'));"
            "localStorage.setItem('beta', 'two');"
            "s('r2', localStorage.length);"
            "s('r3', localStorage.key(0) + '/' + localStorage.key(1));"
            "localStorage.setItem('alpha', 'one');"
            "s('r4', localStorage.length + '/' + localStorage.getItem('alpha'));"
            "localStorage.removeItem('beta');"
            "s('r5', localStorage.length + '/' + localStorage.getItem('beta'));"
            // Line Break/ Backslash from CharCode spell without C string and JS string transtracts from each other
            // 换行/反斜杠用 fromCharCode 拼，免得 C 字符串和 JS 字符串两层转义互相踩
            "var nl=String.fromCharCode(10), bs=String.fromCharCode(92);"
            "var escv='a'+nl+'b'+bs+'c';"
            "localStorage.setItem('esc', escv);"
            "s('r6', localStorage.getItem('esc') === escv ? 'OK' : 'bad');"
            "localStorage.setItem('num', 123);"
            "s('r7', localStorage.getItem('num'));"
            "s('r8', window.localStorage === localStorage ? 'same' : 'diff');"
            "var big=''; for(var i=0;i<70000;i++) big+='x';"
            "localStorage.setItem('big', big);"
            "s('r9', String(localStorage.getItem('big')));"
            "localStorage.clear();"
            "localStorage.setItem('keep', 'yes');"
            "s('r10', localStorage.length + '/' + localStorage.getItem('keep'));"
            "</script></body></html>";

        static const char *k_storage_page2 =
            "<html><body style=\"margin:0\"><div id=\"p\">p:</div>"
            "<script>"
            "document.getElementById('p').textContent = 'p:' + localStorage.getItem('keep');"
            // End: Clean up the self-inspection library and don't leave test data in the user directory
            // 收尾：把自检库清干净，别把测试数据留在用户目录里
            "localStorage.clear();"
            "</script></body></html>";

        page_options sopts;
        memset(&sopts, 0, sizeof(sopts));
        sopts.font_family       = "Microsoft YaHei";
        sopts.default_font_size = 16;
        sopts.background        = MKE_RGB(0xF5, 0xF6, 0xF8);
        sopts.parser            = 1;
        sopts.base_dir          = "__selftest__";

        page_t *stp = page_create(k_storage_page, 400, 300, &sopts);
        if(!stp)
        {
            printf("[js-selftest] FAIL localStorage 自检页创建失败\n");
            return 1;
        }
        JS_CHECK(page_element_text(stp, "r1", text, sizeof(text)) && strcmp(text, "r1:1") == 0,
                 "setItem/getItem 往返：alpha = 1");
        JS_CHECK(page_element_text(stp, "r2", text, sizeof(text)) && strcmp(text, "r2:2") == 0,
                 "写两条后 length = 2");
        JS_CHECK(page_element_text(stp, "r3", text, sizeof(text)) && strcmp(text, "r3:alpha/beta") == 0,
                 "key(n) 按字典序返回（key(0)=alpha、key(1)=beta）");
        JS_CHECK(page_element_text(stp, "r4", text, sizeof(text)) && strcmp(text, "r4:2/one") == 0,
                 "覆盖已有的键：length 不涨（仍是 2）、值是新的 one");
        JS_CHECK(page_element_text(stp, "r5", text, sizeof(text)) && strcmp(text, "r5:1/null") == 0,
                 "removeItem 之后 length 减一、再读返回 null");
        JS_CHECK(page_element_text(stp, "r6", text, sizeof(text)) && strcmp(text, "r6:OK") == 0,
                 "值里的换行与反斜杠能原样往返（转义没吃掉字符）");
        JS_CHECK(page_element_text(stp, "r7", text, sizeof(text)) && strcmp(text, "r7:123") == 0,
                 "非字符串值按浏览器语义转成字符串（123 存成 \"123\"）");
        JS_CHECK(page_element_text(stp, "r8", text, sizeof(text)) && strcmp(text, "r8:same") == 0,
                 "window.localStorage 与 localStorage 是同一个对象");
        JS_CHECK(page_element_text(stp, "r9", text, sizeof(text)) && strcmp(text, "r9:null") == 0,
                 "超过 64 KB 的单条 setItem 整条失败（读回来是 null，没有截一半）");
        JS_CHECK(page_element_text(stp, "r10", text, sizeof(text)) && strcmp(text, "r10:1/yes") == 0,
                 "clear 之后只剩收尾写的那一条（length = 1）");
        page_destroy(stp);

        // Cross page example: open a new page to read the same library and see the keep left on the previous page.
        // 跨页面实例：新开一个 page 读同一个库，能看到上一页留下的 keep（这就是"落盘"的证明）
        page_t *stp2 = page_create(k_storage_page2, 400, 300, &sopts);
        if(!stp2)
        {
            printf("[js-selftest] FAIL localStorage 第二个自检页创建失败\n");
            return 1;
        }
        JS_CHECK(page_element_text(stp2, "p", text, sizeof(text)) && strcmp(text, "p:yes") == 0,
                 "换一个页面实例读同一个库，仍能取到上一次写的 keep = yes（落盘生效）");
        page_destroy(stp2);

        /* ---------- 阶段13 第二片：fetch（本地文件路径，脱网也能跑） ---------- */
        static const char *k_fetch_page =
            "<html><body style=\"margin:0\">"
            "<div id=\"r1\">r1:</div><div id=\"r2\">r2:</div><div id=\"r3\">r3:</div>"
            "<div id=\"r4\">r4:</div><div id=\"r5\">r5:</div><div id=\"r6\">r6:</div>"
            "<script>"
            "function s(id, v){ document.getElementById(id).textContent = id + ':' + v; }"
            "s('r6', typeof fetch);"
            "fetch('fetch_data.json').then(function(r){ s('r1', r.status + '/' + r.ok); return r.json(); })"
            "  .then(function(j){ s('r2', j.n + '/' + j.s + '/' + j.arr[2]); })"
            "  .catch(function(e){ s('r2', 'ERR:' + e.message); });"
            "fetch('fetch_data.json').then(function(r){ return r.text(); })"
            "  .then(function(t){ s('r3', (t.indexOf('\"n\":7') >= 0 ? 'json' : 'no') + '/' +"
            " (t.length > 40 ? 'len-ok' : 'len-bad')); })"
            "  .catch(function(e){ s('r3', 'ERR'); });"
            "fetch('no_such_file.json').then(function(r){ s('r4', 'ok:' + r.status); })"
            "  .catch(function(e){ s('r4', 'rejected'); });"
            "fetch('fetch_data.json').then(function(r){ return r.headers.get('content-type'); })"
            "  .then(function(ct){ s('r5', ct); })"
            "  .catch(function(e){ s('r5', 'ERR'); });"
            "</script></body></html>";

        page_options fopts;
        memset(&fopts, 0, sizeof(fopts));
        fopts.font_family       = "Microsoft YaHei";
        fopts.default_font_size = 16;
        fopts.background        = MKE_RGB(0xF5, 0xF6, 0xF8);
        fopts.parser            = 1;
        fopts.base_dir          = "..\\tests";

        page_t *fnp = page_create(k_fetch_page, 400, 300, &fopts);
        if(!fnp)
        {
            printf("[js-selftest] FAIL fetch 自检页创建失败\n");
            return 1;
        }
        JS_CHECK(page_element_text(fnp, "r6", text, sizeof(text)) && strcmp(text, "r6:function") == 0,
                 "fetch 是全局函数");
        JS_CHECK(page_element_text(fnp, "r1", text, sizeof(text)) && strcmp(text, "r1:200/true") == 0,
                 "本地文件 fetch：status = 200、ok = true");
        JS_CHECK(page_element_text(fnp, "r2", text, sizeof(text)) && strcmp(text, "r2:7/ok/3") == 0,
                 "json() 解析出 n = 7、s = ok、arr[2] = 3");
        JS_CHECK(page_element_text(fnp, "r3", text, sizeof(text)) && strcmp(text, "r3:json/len-ok") == 0,
                 "text() 拿到完整正文（长度大于 40 字节）");
        JS_CHECK(page_element_text(fnp, "r4", text, sizeof(text)) && strcmp(text, "r4:rejected") == 0,
                 "不存在的文件让 Promise reject（不是静默成功）");
        JS_CHECK(page_element_text(fnp, "r5", text, sizeof(text)) && strcmp(text, "r5:application/json") == 0,
                 "响应头能按名字取回（content-type = application/json）");
        /* ---------- 阶段13 第三片：sessionStorage 与 storage 事件 ---------- */
        static const char *k_session_page =
            "<html><body style=\"margin:0\">"
            "<div id=\"s1\">s1:</div><div id=\"s2\">s2:</div><div id=\"s3\">s3:</div>"
            "<div id=\"s4\">s4:</div><div id=\"s5\">s5:</div>"
            "<script>"
            "function s(id, v){ document.getElementById(id).textContent = id + ':' + v; }"
            "localStorage.clear();"
            "localStorage.setItem('L', 'one');"
            "sessionStorage.clear();"
            "sessionStorage.setItem('S', 'sess');"
            "s('s1', sessionStorage.getItem('S') + '/' + sessionStorage.length);"
            "s('s2', localStorage.length + '/' + localStorage.getItem('L'));"
            "sessionStorage.setItem('S2', 'x');"
            "s('s3', sessionStorage.length + '/' + sessionStorage.key(0) + ',' + sessionStorage.key(1));"
            "s('s4', window.sessionStorage === sessionStorage ? 'same' : 'diff');"
            "var big=''; for(var i=0;i<70000;i++) big+='y';"
            "sessionStorage.setItem('big', big);"
            "s('s5', String(sessionStorage.getItem('big')) + '/' + sessionStorage.length);"
            "</script></body></html>";

        // The second example of a page: sessionStorage should be empty (it does not drop the disc and does not cross the page).
        // And the localStorage L is still there.
        // 第二个页面实例：sessionStorage 应该是空的（它不落盘、也不跨页面），
        // 而 localStorage 的 L 还在（那是落盘的）。
        static const char *k_session_page2 =
            "<html><body style=\"margin:0\"><div id=\"p\">p:</div>"
            "<script>"
            "document.getElementById('p').textContent = 'p:' + String(sessionStorage.getItem('S')) +"
            " '/' + sessionStorage.length + '/' + String(localStorage.getItem('L'));"
            "localStorage.clear();"
            "</script></body></html>";

        // Receiver of storage event: listen on window (= document node)
        // storage 事件的接收方：监听 window（= 文档节点）上的 storage，把最后一次事件写成一行读数
        static const char *k_storage_evt_page =
            "<html><body style=\"margin:0\"><div id=\"e1\">e1:</div><div id=\"e2\">e2:</div>"
            "<script>"
            "window.__n = 0;"
            "window.addEventListener('storage', function(ev){"
            "  window.__n++;"
            "  document.getElementById('e1').textContent ="
            "    'e1:' + ev.key + '|' + String(ev.oldValue) + '|' + String(ev.newValue);"
            "  document.getElementById('e2').textContent = 'e2:' + window.__n + '|' +"
            "    (ev.storageArea === localStorage ? 'local' : 'other') + '|' + ev.url;"
            "});"
            "</script></body></html>";

        // Launcher of the story event: Write one in the same library (same process, another page example)
        // storage 事件的发起方：同一个库里写一条（同一个进程、另一个页面实例）
        static const char *k_storage_writer_page =
            "<html><body style=\"margin:0\"><div id=\"w\">w:</div>"
            "<script>"
            "localStorage.setItem('evt', 'v1');"
            "document.getElementById('w').textContent = 'w:' + localStorage.getItem('evt');"
            "</script></body></html>";

        page_t *ssp = page_create(k_session_page, 400, 300, &sopts);
        if(!ssp)
        {
            printf("[js-selftest] FAIL sessionStorage 自检页创建失败\n");
            return 1;
        }
        JS_CHECK(page_element_text(ssp, "s1", text, sizeof(text)) && strcmp(text, "s1:sess/1") == 0,
                 "sessionStorage 往返：写 S = sess、length = 1");
        JS_CHECK(page_element_text(ssp, "s2", text, sizeof(text)) && strcmp(text, "s2:1/one") == 0,
                 "sessionStorage 的写不碰 localStorage（它那份仍是 1 条 / one）");
        JS_CHECK(page_element_text(ssp, "s3", text, sizeof(text)) && strcmp(text, "s3:2/S,S2") == 0,
                 "sessionStorage 也有 length / key(n)（字典序 S、S2）");
        JS_CHECK(page_element_text(ssp, "s4", text, sizeof(text)) && strcmp(text, "s4:same") == 0,
                 "window.sessionStorage 与 sessionStorage 是同一个对象");
        JS_CHECK(page_element_text(ssp, "s5", text, sizeof(text)) && strcmp(text, "s5:null/2") == 0,
                 "sessionStorage 同样有 64 KB 上限（超限那条整条失败，length 仍 2）");
        page_destroy(ssp);

        page_t *ssp2 = page_create(k_session_page2, 400, 300, &sopts);
        if(!ssp2)
        {
            printf("[js-selftest] FAIL sessionStorage 第二个自检页创建失败\n");
            return 1;
        }
        JS_CHECK(page_element_text(ssp2, "p", text, sizeof(text)) && strcmp(text, "p:null/0/one") == 0,
                 "换一个页面实例：sessionStorage 是空的（不落盘）、localStorage 的 L 还在（落盘了）");
        page_destroy(ssp2);

        // Process event: build first the receiver (mode first) and then create the sponsor to write the same Library
        // storage 事件：先建接收方（监听器先挂上），再建发起方写同一份库
        page_t *evp = page_create(k_storage_evt_page, 400, 300, &sopts);
        if(!evp)
        {
            printf("[js-selftest] FAIL storage 事件接收页创建失败\n");
            return 1;
        }
        page_t *wvp = page_create(k_storage_writer_page, 400, 300, &sopts);
        if(!wvp)
        {
            printf("[js-selftest] FAIL storage 事件发起页创建失败\n");
            return 1;
        }
        JS_CHECK(page_element_text(evp, "e1", text, sizeof(text)) &&
                     strcmp(text, "e1:evt|null|v1") == 0,
                 "另一个页面实例改库，这一页收到 storage 事件（key = evt、oldValue = null、newValue = v1）");
        // Phase 26: page_url Add absolute path (consistent with the calibre of browser location.href,
        // The expectations in the self-censorship are now counted and can no longer be written in relative form.
        // 阶段26：page_url 补成绝对路径（与浏览器 location.href 的口径一致），
        // 自检里的期望值也现算一份，不能再写死相对形式。
        {
            char expect_url[600] = {0};
            char full[480] = {0};
            if(_fullpath(full, "__selftest__", (int) sizeof full) != NULL)
            {
                for(char *c = full; *c; ++c)
                    if(*c == '\\') *c = '/';
                snprintf(expect_url, sizeof expect_url, "e2:1|local|file:///%s/", full);
            }
            JS_CHECK(page_element_text(evp, "e2", text, sizeof(text)) && expect_url[0] &&
                         strcmp(text, expect_url) == 0,
                     "事件字段齐全：storageArea 就是 localStorage、url 是文档 URL");
        }
        // SetInterval:"Write a book every second"on the screen.
        // setInterval：屏幕上"每秒写一笔"这类页面全靠它（storage_events.html 就是）
        static const char *k_interval_page =
            "<html><body style=\"margin:0\"><div id=\"c\">c:0</div><div id=\"i\">i:</div>"
            "<script>"
            "var n = 0;"
            "var id = setInterval(function(){"
            "  n++; document.getElementById('c').textContent = 'c:' + n;"
            "}, 100);"
            "document.getElementById('i').textContent = 'i:' + typeof clearInterval;"
            "</script></body></html>";

        page_t *ivp = page_create(k_interval_page, 400, 300, &sopts);
        if(!ivp)
        {
            printf("[js-selftest] FAIL setInterval 自检页创建失败\n");
            return 1;
        }
        // The first frame only sets the baseline.
        // 第一帧只立基准
        page_tick(ivp, 0.0);
        page_tick(ivp, 150.0);
        JS_CHECK(page_element_text(ivp, "c", text, sizeof(text)) && strcmp(text, "c:1") == 0,
                 "setInterval 到点跑一次（150ms 时计数 = 1）");
        page_tick(ivp, 250.0);
        JS_CHECK(page_element_text(ivp, "c", text, sizeof(text)) && strcmp(text, "c:2") == 0,
                 "setInterval 会自己接着排（再推 100ms，计数 = 2）");
        JS_CHECK(page_element_text(ivp, "i", text, sizeof(text)) && strcmp(text, "i:function") == 0,
                 "clearInterval 也是全局函数");
        page_destroy(ivp);

        /* ---------- 阶段14：canvas 2D ---------- */
        static const char *k_canvas_page =
            "<html><head><style>"
            "canvas{display:block;background:#FFFFFF}"
            "#cv{width:160px;height:60px}#cv2{width:40px;height:20px}"
            "</style></head><body style=\"margin:0\">"
            "<div id=\"a\">a:</div><div id=\"b\">b:</div><div id=\"c\">c:</div>"
            "<div id=\"d\">d:</div><div id=\"e\">e:</div><div id=\"f\">f:</div><div id=\"g\">g:</div>"
            "<canvas id=\"cv\" width=\"80\" height=\"60\"></canvas>"
            "<canvas id=\"cv2\" width=\"20\" height=\"20\"></canvas>"
            "<div id=\"notcv\">x</div>"
            "<script>"
            "function s(id, v){ document.getElementById(id).textContent = id + ':' + v; }"
            "var cv = document.getElementById('cv'), x = cv.getContext('2d');"
            "var cv2 = document.getElementById('cv2'), y = cv2.getContext('2d');"
            "s('a', typeof x + '/' + (x === cv.getContext('2d')));"
            "s('b', String(cv.getContext('webgl')) + '/' + String(document.getElementById('notcv').getContext('2d')));"
            "s('c', x.canvas.tagName);"
            "x.fillStyle = '#E74C3C'; s('d', x.fillStyle);"
            "x.fillRect(0, 0, 40, 40);"
            "var p1 = x.getImageData(10, 10, 1, 1).data;"
            "y.fillStyle = '#27AE60'; y.fillRect(0, 0, 10, 10);"
            "var p2 = y.getImageData(5, 5, 1, 1).data;"
            "x.drawImage(cv2, 50, 0);"
            "var p3 = x.getImageData(55, 5, 1, 1).data;"
            "s('e', p1[0] + '/' + p1[1] + '/' + p1[2] + '|' + p2[0] + '/' + p2[1] + '/' + p2[2] +"
            " '|' + p3[0] + '/' + p3[1] + '/' + p3[2]);"
            "var all = x.getImageData(0, 0, 80, 60);"
            "s('f', all.width + 'x' + all.height + ':' + all.data.length);"
            "s('g', x.measureText('abc').width > 0 ? 'pos' : 'bad');"
            "</script></body></html>";

        page_t *cnp = page_create(k_canvas_page, 400, 300, &sopts);
        if(!cnp)
        {
            printf("[js-selftest] FAIL canvas 自检页创建失败\n");
            return 1;
        }
        JS_CHECK(page_element_text(cnp, "a", text, sizeof(text)) && strcmp(text, "a:object/true") == 0,
                 "getContext('2d') 交出对象，且两次调用是同一个对象");
        JS_CHECK(page_element_text(cnp, "b", text, sizeof(text)) && strcmp(text, "b:null/null") == 0,
                 "getContext('webgl') 与非 canvas 元素的 getContext 都是 null");
        JS_CHECK(page_element_text(cnp, "c", text, sizeof(text)) && strcmp(text, "c:CANVAS") == 0,
                 "ctx.canvas 就是那个 canvas 元素（tagName 与浏览器一致，HTML 下大写）");
        JS_CHECK(page_element_text(cnp, "d", text, sizeof(text)) && strcmp(text, "d:#E74C3C") == 0,
                 "fillStyle 读回原字符串");
        JS_CHECK(page_element_text(cnp, "e", text, sizeof(text)) &&
                     strcmp(text, "e:231/76/60|39/174/96|39/174/96") == 0,
                 "像素按 R/G/B 读回正确，两块画布状态互不影响，drawImage 把绿块拼了过去");
        JS_CHECK(page_element_text(cnp, "f", text, sizeof(text)) && strcmp(text, "f:80x60:19200") == 0,
                 "画布尺寸取自 width/height 属性，getImageData 交回 w*h*4 个通道");
        JS_CHECK(page_element_text(cnp, "g", text, sizeof(text)) && strcmp(text, "g:pos") == 0,
                 "measureText 给出正宽度（字体已加载）");

        // Render side: Canvas must really be in the frame buffer. It's done by counting the pixels in the whole frame buffer.
        // — net red for canvas CSS dimensions 160x60, content 20x20, which should be several thousand pixels after double.
        // 渲染侧：canvas 必须真的落到帧缓冲里。做法是在整屏帧缓冲里数"红块那个颜色"的像素个数
        // ——画布 CSS 尺寸 160×60、内容 20×20 的纯红，放大两倍后应当有几千个红像素。
        {
            int       cw = 400, ch = 300;
            uint32_t *buf = (uint32_t *) malloc((size_t) cw * ch * 4);
            if(buf)
            {
                page_render(cnp, buf, cw, ch, cw);
                int red = 0;
                for(int i = 0; i < cw * ch; i++)
                {
                    uint32_t v = buf[i];
                    // 0x AABBGGRR : Low byte is R
                    // 0xAABBGGRR：低字节是 R
                    if((v & 0x00FFFFFFu) == 0x003C4CE7u) red++;
                }

                JS_CHECK(red > 3000, "画布内容贴进了帧缓冲（红色像素数 > 3000）");
                JS_CHECK(page_render_dirty(cnp, buf, cw, ch, cw) == 1, "画完一帧后没有脏区，局部重绘直接返回 1");
                free(buf);
            }
        }
        // Animation: setInterval only canvas without touching DOM. [ ] Must return to one because the canvas is dirty.
        // Otherwise the main cycle will stop on the"no change"judgment and the animation will never move.
        // 动画：setInterval 里只画 canvas，不碰 DOM。page_tick 必须因为"画布脏了"而返回 1，
        // 否则主循环会停在"没有变化"的判断上，画布动画就永远不动。
        static const char *k_canvas_anim_page =
            "<html><head><style>canvas{display:block}#k{width:32px;height:32px}</style></head><body style=\"margin:0\">"
            "<canvas id=\"k\" width=\"32\" height=\"32\"></canvas>"
            "<script>"
            "var ax = document.getElementById('k').getContext('2d');"
            "var n = 0;"
            "setInterval(function(){ n++; ax.fillStyle = '#0000FF'; ax.fillRect(n % 24, 0, 8, 8); }, 100);"
            "</script></body></html>";

        page_t *anp = page_create(k_canvas_anim_page, 200, 200, &sopts);
        if(!anp)
        {
            printf("[js-selftest] FAIL canvas 动画自检页创建失败\n");
            return 1;
        }
        JS_CHECK(page_tick(anp, 0.0) == 1, "刚画过的画布带着待贴图内容：第一帧就要重绘（定时器这一帧还没跑）");
        JS_CHECK(page_tick(anp, 150.0) == 1, "canvas 变了（DOM 没变）也要返回 1：定时器画一次就得重绘");
        JS_CHECK(page_tick(anp, 250.0) == 1, "下一个间隔继续返回 1（画布动画不会停在第一帧）");

        // Frame buffer: The picture is different between frames.
        // 帧缓冲：两帧之间画面确实不同（说明贴图路径真的把新像素带上去了）
        {
            int       aw = 200, ah = 200;
            uint32_t *f1 = (uint32_t *) malloc((size_t) aw * ah * 4);
            uint32_t *f2 = (uint32_t *) malloc((size_t) aw * ah * 4);
            if(f1 && f2)
            {
                unsigned long long h1 = 0, h2 = 0;
                page_tick(anp, 350.0);
                page_render(anp, f1, aw, ah, aw);
                for(int i = 0; i < aw * ah; i++) h1 = (h1 ^ (unsigned long long) f1[i]) * 1099511628211ULL;
                page_tick(anp, 450.0);
                page_render(anp, f2, aw, ah, aw);
                for(int i = 0; i < aw * ah; i++) h2 = (h2 ^ (unsigned long long) f2[i]) * 1099511628211ULL;
                JS_CHECK(h1 != h2, "两帧的帧缓冲 hash 不同：动画像素确实被贴进了画面");
            }
            free(f1);
            free(f2);
        }
        page_destroy(anp);
        page_destroy(cnp);

        /* ---------- 阶段15：document.title 跟随 + 滚动位置恢复 ---------- */
        // Title Page: Read the old title in the script and then change it to a new title, both paragraphs returning to DOM for assertion.
        // "Read the old":"Read the new values"and"accessors are not connected."
        // 标题页：脚本里先读一次旧标题，再改成新标题，两段都写回 DOM 供断言。
        // 之所以要"读一次旧的"：只测写的话，分不清"读回来的就是新值"与"存取器根本没接上"。
        static const char *k_title_page =
            "<html><head><title>旧标题</title></head><body style=\"margin:0\">"
            "<div id=\"t\">t:</div>"
            "<script>"
            "var t0 = document.title;"
            "document.title = '新标题 甲';"
            "document.getElementById('t').textContent = 't:' + t0 + '|' + document.title;"
            "</script></body></html>";

        page_t *tp = page_create(k_title_page, 400, 200, &sopts);
        if(!tp)
        {
            printf("[js-selftest] FAIL 标题自检页创建失败\n");
            return 1;
        }
        // Script ran away when the page was created: DOM with a new title, page: :title should also be updated by hook
        // 脚本在页面创建时已经跑过：DOM 里是新标题，page::title 也应被钩子更新
        JS_CHECK(page_title(tp)[0] && strcmp(page_title(tp), "新标题 甲") == 0,
                 "document.title = '新标题 甲' → page_title 立刻是新值（窗口标题不用等重建）");
        {
            char tbuf[128] = {0};
            page_element_text(tp, "t", tbuf, sizeof tbuf);
            JS_CHECK(strcmp(tbuf, "t:旧标题|新标题 甲") == 0,
                     "document.title 读回旧值、写后读回新值（存取器两边都通）");
        }
        page_destroy(tp);

        // Rollback: The same HTML page is constructed twice, the second using page_scroll_to returns to the previous position.
        // This is the F5 reload path (keep_scroll keep_scroll page_scroll_to in the main.c, and just put it in self-censorship.
        // 滚动恢复：同一份 HTML 建两次页面，第二次用 page_scroll_to 回到上次的位置。
        // 这就是 F5 重载的路径（main.c 里 keep_scroll → page_scroll_to），只是把它搬到自检里。
        static const char *k_keep_scroll_page =
            "<html><body style=\"margin:0\">"
            "<div style=\"height:200px;background:#EEEEEE\">一</div>"
            "<div style=\"height:200px;background:#DDDDDD\">二</div>"
            "<div style=\"height:200px;background:#CCCCCC\">三</div>"
            "<div style=\"height:200px;background:#BBBBBB\">四</div>"
            "</body></html>";

        page_t *r1 = page_create(k_keep_scroll_page, 400, 200, &sopts);
        page_t *r2 = page_create(k_keep_scroll_page, 400, 200, &sopts);
        if(!r1 || !r2)
        {
            printf("[js-selftest] FAIL 滚动自检页创建失败\n");
            return 1;
        }
        JS_CHECK(page_document_height(r1) > 400, "滚动自检页比视口高（有地方可滚）");
        page_scroll_to(r1, 300);
        JS_CHECK(page_scroll_y(r1) == 300, "page_scroll_to(300) 把页面设到 300");
        page_scroll_to(r2, page_scroll_y(r1));
        JS_CHECK(page_scroll_y(r2) == 300, "新页面按旧页面的位置恢复 → 300（重载后位置保持）");
        page_scroll_to(r2, -50);
        JS_CHECK(page_scroll_y(r2) == 0, "page_scroll_to 负数按 0 夹取");
        page_scroll_to(r2, 1 << 20);
        JS_CHECK(page_scroll_y(r2) == page_document_height(r2) - 200,
                 "page_scroll_to 超大值夹到最大滚动位置（不会停在文档外）");
        page_scroll_to(r2, 0);
        JS_CHECK(page_scroll_y(r2) == 0, "page_scroll_to(0) 回顶");
        page_destroy(r1);
        page_destroy(r2);

        /* ---------- 阶段51：共用 SLJIT 后端（正则 JIT + 简单选择器 JIT） ---------- */
        static const char *k_jit_page =
            "<html><body style=\"margin:0\">"
            "<div id=\"r\">r</div>"
            "<div id=\"e0\"></div>"
            "<ul><li class=\"x\" data-k=\"1\">a</li><li class=\"x y\">b</li><li id=\"z\">c</li></ul>"
            "<ul id=\"u2\"><li class=\"q\">d<ul><li class=\"q\">e</li></ul></li><li class=\"q\">f</li></ul>"
            "<script>"
            "var out=[];"
            "function ck(n,got,want){ out.push(n+':'+(got===want?'ok':'got='+String(got))); }"
            "ck('re1', /abc/.test('xxabcxx'), true);"
            "ck('re2', /[a-c]+/.exec('zzabcz')[0], 'abc');"
            "ck('re3', /^abc$/.exec('abc')[0], 'abc');"
            "ck('re4', /a|b/.test('b'), true);"
            // Capture_count = 2 → Reverted interpreter
            // capture_count=2 → 必须回退解释器
            "ck('re5', /(a)/.exec('a')[1], 'a');"
            // \d Now reword to [0-9] In JIT
            // \\d 现在改写成 [0-9] 进 JIT
            "ck('re6', /\\d/.test('5'), true);"
            "var rg=/abc/g; rg.lastIndex=2; ck('re7', rg.exec('xxabcxx').index, 2);"
            "var ry=/abc/y; ry.lastIndex=3; ck('re8', ry.test('xxabcxx'), false);"
            "var ry2=/abc/y; ry2.lastIndex=2; ck('re9', ry2.test('xxabcxx'), true);"
            "ck('re10', /a*/.exec('bbb')[0], '');"
            "ck('re11', /\\d+/.exec('a123b')[0], '123');"
            "ck('re12', /\\w+/.exec('--ab_1--')[0], 'ab_1');"
            "var sp='a \\t\\nb'; ck('re13', /\\s+/.exec(sp)[0].length, 3);"
            // 8-bit NBSP also counts \\s
            // 8-bit NBSP 也算 \\s
            "ck('re14', /\\s/.test('\\u00a0'), true);"
            "ck('re15', /[a-c]+/i.exec('ZZABCZ')[0], 'ABC');"
            "ck('re16', /Twain/i.test('tWAIN'), true);"
            "ck('re17', /^\\d{4}-\\d{2}-\\d{2}$/.test('2026-11-18'), true);"
            "ck('re18', /[^\\s]/.test(' '), false);"
            // Prefix prefiltration: no z directly veto
            // 前缀预过滤：无 z 直接否决
            "ck('re19', /zzzz/.test('aaaaaaaaaaaaaaaa'), false);"
            "var rg2=/Twain/g; rg2.lastIndex=3; ck('re20', rg2.exec('xxTwainTwain').index, 7);"
            "var ry3=/Twain/y; ry3.lastIndex=2; ck('re21', ry3.test('xxTwain'), true);"
            "ck('re22', /^Twain/.test('xTwain'), false);"
            "ck('re23', /[a-f]+/i.exec('XXABCDEFYY')[0], 'ABCDEF');"
            "ck('re24', /[^a-z]/i.test('A'), false);"
            "ck('re25', /[\\d_]+/.exec('x_12')[0], '_12');"
            "ck('re26', /[^\\w]/.test('a'), false);"
            "ck('re27', /[\\s]/.test('\\t'), true);"
            "ck('sel1', document.querySelectorAll('.x').length, 2);"
            "ck('sel2', document.querySelectorAll('li.x.y').length, 1);"
            "ck('sel3', document.querySelectorAll('#z').length, 1);"
            "ck('sel4', document.querySelector('li.x.y').textContent, 'b');"
            // Match the selector sub-chain as one group
            // 把选择器子链作为一个组合匹配
            "ck('sel5', document.querySelectorAll('div span').length, 0);"
            "ck('sel6', document.querySelector('li.q').matches('li.q'), true);"
            "var qs=document.querySelectorAll('li.q');"
            // Pointer prefix: Embedded node cannot be missed/weighted
            // 指针式先序：嵌套节点不能漏/重
            "ck('sel7', qs.length, 3);"
            // Document order: Father before son
            // document order：父在子前
            "ck('sel8', qs[0].textContent, 'de');"
            "ck('sel9', qs[1].textContent, 'e');"
            "ck('sel10', document.querySelectorAll('#u2 li').length, 3);"
            "ck('sel11', qs[2].textContent, 'f');"
            // Phase 55: Group sub-units, properties, pseudo-classes, list of selectors, index/result cache.
            // 阶段55：组合子、属性、伪类、选择器列表、索引/结果缓存。
            "ck('sel12', document.querySelectorAll('ul > li').length, 6);"
            "ck('sel13', document.querySelectorAll('ul li').length, 6);"
            "ck('sel14', document.querySelectorAll('li + li').length, 3);"
            "ck('sel15', document.querySelectorAll('li ~ li').length, 3);"
            "ck('sel16', document.querySelectorAll('[data-k=\"1\"]').length, 1);"
            "ck('sel17', document.querySelectorAll('ul li:first-child').length, 3);"
            "ck('sel18', document.querySelectorAll('li:not(.x)').length, 4);"
            "ck('sel19', document.querySelectorAll(':is(#z, .y)').length, 2);"
            "ck('sel20', document.querySelectorAll('li.x, #z').length, 3);"
            "ck('sel21', document.querySelector('#z').matches('ul li'), true);"
            "ck('sel22', document.querySelectorAll('li.q ul li').length, 1);"
            // Lexbor parser result cache
            // Lexbor 解析结果缓存
            "ck('sel24', document.querySelectorAll('li:nth-child(2)').length, 2);"
            "ck('sel25', document.querySelectorAll('li:last-child').length, 3);"
            "ck('sel26', document.querySelectorAll('[class^=\"x\"]').length, 2);"
            "ck('sel27', document.querySelectorAll('li[data-k]').length, 1);"
            "ck('sel28', document.querySelectorAll('div:empty').length, 1);"
            "ck('sel29', document.querySelectorAll(':root').length, 1);"
            "var cache1=document.querySelectorAll('ul li').length;"
            "var extra=document.createElement('li'); extra.className='x';"
            "document.querySelector('#u2').appendChild(extra);"
            "var cache2=document.querySelectorAll('ul li').length;"
            "extra.parentNode.removeChild(extra);"
            "var cache3=document.querySelectorAll('ul li').length;"
            "ck('sel23', cache1 + '|' + cache2 + '|' + cache3, '6|7|6');"
            // Stage 52: Values/local variables/cycling subsets to QuickJS baseline JIT.
            // JitLoop / JitCond / JitArith must be called several times to cross the heat threshold;
            // JitBad intentionally uses string parameters to verify that JIT returns while running and the results are still given by the interpreter.
            // 阶段52：数值/局部变量/循环子集交给 QuickJS baseline JIT。
            // jitLoop / jitCond / jitArith 必须被多次调用才会越过热度阈值；
            // jitBad 故意用字符串参数，验证 JIT 在运行时回退且结果仍由解释器给出。
            "function jitLoop(n){var i=0,s=0;for(i=0;i<n;i=i+1){s=s+i;}return s;}"
            "function jitCond(n){var i=0,s=0;while(i<n){if(i<5){s=s+i;}i=i+1;}return s;}"
            "function jitArith(a,b,c){var t=a+b;t=t*c;t=t-a;return t;}"
            "function jitBad(x){return x+1;}"
            "function jitCalc(a,b){var x=a+b;x=x-b;x=x*2;x=x/2;x=x%5;x=x|0;x=x&7;x=x^3;x=x<<1;x=x>>1;x=x**2;return x;}"
            "function jitCmp(a,b){var r=0;if(a<b){r=r+1;}if(a<=b){r=r+2;}if(a>b){r=r+4;}if(a>=b){r=r+8;}if(a===b){r=r+16;}if(a!==b){r=r+32;}return r;}"
            "var jr=0,k=0;for(k=0;k<60;k=k+1){jr=jitLoop(10);}ck('js1', jr, 45);"
            "var jc=0;for(k=0;k<60;k=k+1){jc=jitCond(10);}ck('js2', jc, 10);"
            "var ja=0;for(k=0;k<60;k=k+1){ja=jitArith(1,2,3);}ck('js3', ja, 8);"
            "var jb='';for(k=0;k<10;k=k+1){jb=jitBad('s');}ck('js4', jb, 's1');"
            "var jx=0;for(k=0;k<60;k=k+1){jx=jitCalc(1,2);}ck('js5', jx, 4);"
            "var jy=0;for(k=0;k<60;k=k+1){jy=jitCalc(5,2);}ck('js6', jy, 9);"
            "var jz=0;for(k=0;k<60;k=k+1){jz=jitCmp(2,3);}ck('js7', jz, 35);"
            "document.getElementById('r').textContent=out.join('|');"
            "</script></body></html>";

        page_t *jitp = page_create(k_jit_page, 400, 200, &sopts);
        if(!jitp)
        {
            printf("[js-selftest] FAIL JIT 自检页创建失败\n");
            return 1;
        }
        {
            char jitout[1024];
            char jitstats[256];
            page_element_text(jitp, "r", jitout, sizeof(jitout));
            printf("[js-selftest] jit = %s\n", jitout);
            printf("[js-selftest] %s\n", wg_jit_stats(jitstats, sizeof(jitstats)));
            JS_CHECK(strstr(jitout, ":got=") == NULL, "正则/选择器 JIT 结果与解释器一致（无 got=）");
            JS_CHECK(strstr(jitout, "re1:ok") != NULL && strstr(jitout, "re3:ok") != NULL,
                     "字面量/锚点正则走 JIT 且结果正确");
            JS_CHECK(strstr(jitout, "sel1:ok") != NULL && strstr(jitout, "sel2:ok") != NULL,
                     "选择器 JIT（组合子/属性/伪类/缓存）走 JIT 且结果正确");
            JS_CHECK(strstr(jitout, "js1:ok") != NULL && strstr(jitout, "js2:ok") != NULL &&
                     strstr(jitout, "js3:ok") != NULL && strstr(jitout, "js4:ok") != NULL &&
                     strstr(jitout, "js5:ok") != NULL && strstr(jitout, "js6:ok") != NULL &&
                     strstr(jitout, "js7:ok") != NULL,
                     "JS baseline JIT 的循环/条件/算术/位运算结果与解释器一致");
            const char *selenv = getenv("WEBGLANCE_JIT_SELECTOR");
            bool selector_off = selenv && selenv[0] == '0' && selenv[1] == '\0';
            JS_CHECK(wg_jit_hit_count(WG_JIT_REGEX) > 0 || !wg_jit_enabled(),
                     "正则 JIT 至少命中一次（不是全回退）");
            JS_CHECK(wg_jit_hit_count(WG_JIT_SELECTOR) > 0 || !wg_jit_enabled() || selector_off,
                     "选择器 JIT 至少命中一次（不是全回退）");
            JS_CHECK(wg_jit_hit_count(WG_JIT_JS) > 0 || !wg_jit_enabled(),
                     "JS JIT 至少命中一次（不是全回退）");
        }
        page_destroy(jitp);

        page_destroy(wvp);
        page_destroy(evp);        printf("[js-selftest] 结果：%s\n", fail ? "失败" : "全部通过");
        page_destroy(jp);
        return fail ? 1 : 0;
#undef JS_CHECK
    }

    char   *html = NULL;
    page_t *page = load_page(html_path, width, height, parser, &html);
    if(!page) return 1;
    printf("[main] 文档高度 = %d px，视口 %dx%d\n", page_document_height(page), width, height);

    /* ------------------- 阶段4.5 自检：脏区重绘必须等于整屏重绘 ------------------- */
    // Phase III: Self-checking of labels (no window) -- -- -- -- -- -- -- -- -- 15 -- -- -- -- -- --
    // All additions and deletions to labels are in tab_insert / tab_remove, both paths (plus"tow open"substance)
    // Reader builder page insertion) ran through, and the click/fast key set in the window simply brought in the parameters.
    // ------------------- 阶段15 第三片：标签表自检（不开窗口） -------------------
    // 标签的增删切全在 tab_insert / tab_remove 里，这两条路径（加上"拖拽打开"实质的
    // 读盘→建页→插入）跑通了，窗口里那套点击/快捷键就只是把参数传进来而已。
    if(selftest_tabs)
    {
        int fail = 0;
#define TAB_CHECK(cond, msg)                                                                     \
    do {                                                                                         \
        if(cond)                                                                                 \
            printf("[tabs-selftest] OK   %s\n", msg);                                            \
        else                                                                                     \
        {                                                                                        \
            printf("[tabs-selftest] FAIL %s\n", msg);                                            \
            fail = 1;                                                                            \
        }                                                                                        \
    } while(0)

        tab_slot tabs[TAB_MAX];
        memset(tabs, 0, sizeof tabs);
        int   count  = 0;
        int   active = 0;
        char *h[4]   = {NULL, NULL, NULL, NULL};

        // 1) Three enclosed blank pages
        // 1) 连开三张内置空白页
        for(int i = 0; i < 3; ++i)
        {
            page_t *p = make_blank_page(900, 700, parser, &h[i]);
            TAB_CHECK(p != NULL, "内置空白页创建成功");
            if(p) TAB_CHECK(tab_insert(tabs, &count, count, p, h[i], "") == 1, "追加标签成功");
        }
        TAB_CHECK(count == 3, "三张空白页 → 标签数 3");
        TAB_CHECK(strcmp(page_title(tabs[0].page), "新标签页") == 0, "空白页标题 = 新标签页");

        // 2) Insert in the middle: the following shift
        // 2) 中间插入：后面的顺移
        page_t *third = tabs[2].page;
        page_t *extra = make_blank_page(900, 700, parser, &h[3]);
        TAB_CHECK(extra != NULL && tab_insert(tabs, &count, 1, extra, h[3], "(插入)") == 1,
                  "在第 1 位插入成功");
        TAB_CHECK(count == 4 && strcmp(tabs[1].path, "(插入)") == 0, "新标签落在第 1 位");
        TAB_CHECK(tabs[3].page == third, "原来第 3 个顺移到第 4 位（同一页指针）");

        // 3) Delete activity labels: activity slots are stopped under the same subscript (point to the original next)
        // 3) 删掉活动标签：活动位停在同一下标（指向原下一个）
        page_t *expect = tabs[2].page;
        int     na     = tab_remove(tabs, &count, 1, 1);
        TAB_CHECK(na == 1 && count == 3, "删掉活动标签 → 下标仍是 1");
        TAB_CHECK(tabs[1].page == expect, "删掉活动标签后指向原下一个");

        // 4) Delete the previous label: Move active position left
        // 4) 删掉前面的标签：活动位左移
        expect = tabs[2].page;
        na     = tab_remove(tabs, &count, 0, 2);
        TAB_CHECK(na == 1, "删掉前面的标签 → 活动位左移到 1");
        TAB_CHECK(tabs[1].page == expect, "活动标签还是原来那一页");

        // 5) Delete: returns -1, the main cycle adds a blank Page
        // 5) 删空：返回 -1，主循环据此补一张空白页
        while(count > 0) na = tab_remove(tabs, &count, 0, 0);
        TAB_CHECK(na == -1 && count == 0, "删到最后一个标签返回 -1");

        // 6)"Draw open"substance: read disks, build pages, insert labels
        // 6) "拖拽打开"的实质：读盘 → 建页 → 插成标签
        char   *nh = NULL;
        page_t *dp = load_page("..\\tests\\title.html", 900, 700, parser, &nh);
        TAB_CHECK(dp != NULL, "载入 tests\\title.html 成功");
        if(dp)
        {
            TAB_CHECK(tab_insert(tabs, &count, 0, dp, nh, "..\\tests\\title.html") == 1,
                      "把它插成第 1 个标签");
            TAB_CHECK(count == 1 && tabs[0].page == dp, "插入后它就是当前唯一标签");
            TAB_CHECK(strlen(page_title(tabs[0].page)) > 3, "标签名来自 document.title");
            printf("[tabs-selftest] 标签名 = %s\n", page_title(tabs[0].page));
        }

        // 7) Full strength: after filling the ceiling, insert one more which must be rejected without change
        // 7) 满员：补到上限后，再插一个必须被拒且不改变 count
        while(count < TAB_MAX)
        {
            char   *hh = NULL;
            page_t *pp = make_blank_page(900, 700, parser, &hh);
            if(!pp) break;
            tab_insert(tabs, &count, count, pp, hh, "");
        }
        {
            char   *hh = NULL;
            page_t *pp = make_blank_page(900, 700, parser, &hh);
            TAB_CHECK(pp != NULL && tab_insert(tabs, &count, count, pp, hh, "(溢出)") == 0,
                      "满员后插入被拒");
            if(pp)
            {
                page_destroy(pp);
                free(hh);
            }
        }
        TAB_CHECK(count == TAB_MAX, "满员后标签数仍是上限");
        printf("[tabs-selftest] 标签数 = %d / 上限 %d\n", count, TAB_MAX);

        for(int i = 0; i < count; ++i) tab_slot_drop(&tabs[i]);
        printf("[tabs-selftest] 结果：%s\n", fail ? "失败" : "全部通过");
        return fail ? 1 : 0;
#undef TAB_CHECK
    }

    if(selftest_dirty)
    {
        size_t    px_count = (size_t) width * (size_t) height;
        uint32_t *a        = (uint32_t *) malloc(px_count * 4);
        uint32_t *b        = (uint32_t *) malloc(px_count * 4);
        if(!a || !b)
        {
            fprintf(stderr, "[selftest] 帧缓冲分配失败\n");
            free(a);
            free(b);
            page_destroy(page);
            free(html);
            return 1;
        }

        // Baseline: one full screen draw
        // 基准：整屏画一次
        page_render(page, a, width, height, width);

        int cases = 0, bad = 0, worst = 0, worst_x = 0, worst_y = 0;
        int drew = 0, nodraw = 0, hover_seen = 0;
        int btn_x = -1, btn_y = -1;

        // First paragraph: Suspended scanning. Cursor = 1 points on.btn / #inner, triggers: cover color change.
        // Each location has the"dirty area redraw"and"screen repainting"one by one.
        // 第一段：悬停扫描。cursor = 1 的点落在 .btn / #inner 上，会触发 :hover 换色。
        // 每个位置都把"脏区重绘"和"整屏重绘"各画一遍，逐个像素比对。
        for(int gy = 30; gy < (height < 500 ? height : 500); gy += 30)
        {
            for(int gx = 30; gx < width - 20; gx += 30)
            {
                page_mouse_move(page, gx, gy);
                // Repainted only (cumulative to a)
                // 只重绘脏区（累积到 a）
                int rc = page_render_dirty(page, a, width, height, width);
                // Rewrite whole screen under the same state to b
                // 同一状态下整屏重画到 b
                page_render(page, b, width, height, width);

                if(page_cursor(page) == 1)
                {
                    ++hover_seen;
                    if(btn_x < 0)
                    {
                        btn_x = gx;
                        btn_y = gy;
                    }
                }
                if(rc == 0) ++drew;
                else ++nodraw;

                int diff = 0;
                for(size_t i = 0; i < px_count; ++i)
                {
                    if(a[i] != b[i]) ++diff;
                }
                ++cases;
                if(diff)
                {
                    ++bad;
                    if(diff > worst)
                    {
                        worst   = diff;
                        worst_x = gx;
                        worst_y = gy;
                    }
                }
            }
        }

        // Second paragraph: Click. JS Change DOM → whole reconstruction phase 8 only redraw changed boxes, still consistent with full-screen redraw pixels
        // 第二段：点击。JS 改 DOM → 整棵重建 → 阶段8 起只重画变了的盒子，仍要和整屏重绘逐像素一致
        int click_cases = 0;
        if(btn_x >= 0)
        {
            for(int n = 0; n < 3; ++n)
            {
                page_mouse_down(page, btn_x, btn_y, 1);
                page_mouse_up(page, btn_x, btn_y, 1);
                page_render_dirty(page, a, width, height, width);
                page_render(page, b, width, height, width);
                int diff = 0;
                int dx0 = -1, dy0 = -1, dx1 = -1, dy1 = -1;
                for(size_t i = 0; i < px_count; ++i)
                {
                    if(a[i] != b[i])
                    {
                        ++diff;
                        int px = (int) (i % (size_t) width), py = (int) (i / (size_t) width);
                        if(dx0 < 0 || px < dx0) dx0 = px;
                        if(dx1 < 0 || px > dx1) dx1 = px;
                        if(dy0 < 0 || py < dy0) dy0 = py;
                        if(dy1 < 0 || py > dy1) dy1 = py;
                    }
                }
                if(diff)
                    printf("[selftest] 点击第 %d 次差异 %d 像素，范围 %d,%d..%d,%d\n", n + 1, diff, dx0, dy0, dx1,
                           dy1);
                ++cases;
                ++click_cases;
                if(diff)
                {
                    ++bad;
                    if(diff > worst)
                    {
                        worst   = diff;
                        worst_x = btn_x;
                        worst_y = btn_y;
                    }
                }
            }
        }

        // Paragraph 3: Rolling. The whole screen has to be smoothed. The dirty section has to be full screen, or the lower half will leave the old screen.
        // 第三段：滚动。整屏内容平移，脏区必须给全屏，不然下半屏会留旧内容
        int scroll_cases = 0;
        for(int n = 0; n < 3; ++n)
        {
            page_scroll(page, 120);
            page_render_dirty(page, a, width, height, width);
            page_render(page, b, width, height, width);
            int diff = 0;
            for(size_t i = 0; i < px_count; ++i)
            {
                if(a[i] != b[i]) ++diff;
            }
            ++cases;
            ++scroll_cases;
            if(diff)
            {
                ++bad;
                if(diff > worst) worst = diff;
            }
        }

        // Paragraph 4: Timer/r AF renumber DOM (phase 8). If there's a settimeout on the page changing the text,
        // Each frame is a"rebuilding + local redraw"path that used to be the whole screen and now has to be priced the whole screen.
        // When there was no timer on the page, the frames were not dirty, and the comparison was zero.
        // Because a is already the last full screen pixel.
        // 第四段：定时器/rAF 改 DOM（阶段8）。页面里只要有 setTimeout 在改文字，
        // 每推一帧就是一次"重建 + 局部重绘"，这条路径以前是整屏，现在必须与整屏等价。
        // 页面上没有定时器时这几帧本来就没有脏区，比对自然也是 0（不会假通过，
        // 因为 a 里已经是上一次整屏的像素）。
        int tick_cases = 0;
        {
            double now = 250.0;
            for(int n = 0; n < 3; ++n)
            {
                now += 250.0;
                page_tick(page, now);
                page_render_dirty(page, a, width, height, width);
                page_render(page, b, width, height, width);
                int diff = 0;
                for(size_t i = 0; i < px_count; ++i)
                {
                    if(a[i] != b[i]) ++diff;
                }
                ++cases;
                ++tick_cases;
                if(diff)
                {
                    ++bad;
                    if(diff > worst)
                    {
                        worst   = diff;
                        worst_x = (int) now;
                        worst_y = n;
                    }
                }
            }
        }

        // Paragraph 5: Packaging stage scrolling (Phase 9). The pointer is in an overflow container. The container must eat this scroll itself.
        // (pages scroll_y do not change, change"pages rolling") The dirty area covers only container boxes and corresponds to the whole screen redrawing pixels.
        // The point used (240,200) falls in the container of tests\ overflow.html; there is no container on the other page, this part
        // It's natural to turn into a full-page scroll, and then it's only"local = whole screen"equivalent.
        // 第五段：容器级滚动（阶段9）。指针压在 overflow 容器里滚轮：容器必须自己吃掉这次滚动
        // （页面 scroll_y 不许变，变了就是"整页在滚"），脏区只覆盖容器盒子，且与整屏重绘逐像素一致。
        // 用的点 (240, 200) 落在 tests\overflow.html 的容器里；在别的页面上没有容器，这一段
        // 会自然退化成整页滚动，照样只做"局部 == 整屏"的等价性比对。
        int wheel_cases = 0, wheel_contained = 0, wheel_still = 0;
        {
            // The third section has rolled the entire page down, 360 px, and then the container rolls out of the front of the visual mouth. Points
            // Leave it on the page instead of in the container. Pull back to the top and redraw a redraw the container to that point.
            // 第三段已经把整页滚下去了 360 px，容器这时滚出视口上方，(240,200) 这个点
            // 落在页面上而不是容器里。先拉回顶部、并把 a 重画一次，容器才重新回到那个点上。
            page_scroll(page, -100000);
            page_render_dirty(page, a, width, height, width);

            // In the fifth paragraph, there is an additional"pre-roll"image: it's more than"dirty repainting = full-screen repainting".
            // The empty operation that didn't roll at all was completely consistent.
            // 第五段要多一份"滚之前"的画面：只比"脏区重绘 == 整屏重绘"的话，
            // 一次什么都没滚的空操作也是完全一致的，测不出"容器到底动没动"。
            uint32_t *prev = (uint32_t *) malloc(px_count * 4);
            memcpy(prev, a, px_count * 4);

            // Scrolling with page in the direction caliber: positive = down (see main loop in wheel_dy + = - e.wheel.y *60).
            // First, three times (moving the contents of the container up), and last time, to verify that the side of"roll back to the top"does not leak dirty areas.
            // 方向口径同页面滚动：正数 = 向下滚（见 main loop 里 wheel_dy += -e.wheel.y * 60）。
            // 先向下三次（容器内容上移），最后一次向上，用来验证"滚回顶"这条边也不会漏脏区。
            int wx = 240, wy = 200;
            int wd[4] = {120, 120, 120, -120};
            for(int n = 0; n < 4; ++n)
            {
                int before = page_scroll_y(page);
                page_wheel(page, wx, wy, wd[n]);
                int after = page_scroll_y(page);
                if(before == after) ++wheel_contained;

                page_render_dirty(page, a, width, height, width);
                page_render(page, b, width, height, width);
                int diff = 0, moved = 0;
                for(size_t i = 0; i < px_count; ++i)
                {
                    if(a[i] != b[i]) ++diff;
                    if(a[i] != prev[i]) ++moved;
                }
                memcpy(prev, a, px_count * 4);
                if(!moved) ++wheel_still;

                ++cases;
                ++wheel_cases;
                if(diff)
                {
                    ++bad;
                    if(diff > worst)
                    {
                        worst   = diff;
                        worst_x = wx;
                        worst_y = wy;
                    }
                }
            }
            free(prev);
        }

        // - - paragraph 6: Stage 15, second polyretail dirty area + blit-scroll - -
        // A. Two distant rectangles must be dirty simultaneously: the number of dirty areas must be 2 (old writing combined with 1 union),
        // The result of the repainting is still consistent with the entire repainting pixels.
        // B. Scroll-out of the entire page: the bottom/top after moving the pixels will be paired and the whole body will remain the same as the whole screen;
        // And make sure that the blit is really gone (page_blit_count Add), not quietly back to the whole screen.
        // C. When there is a penthouse inset: no one pixel in the rows of the top bar is allowed to be passive and the page area remains correct.
        // ---------------- 第六段：阶段15 第二片 多矩形脏区 + blit-scroll ----------------
        // A. 两个远隔的矩形同时标脏：脏区个数必须是 2（老写法会并成 1 个 union），
        // 重绘结果仍要和整屏重绘逐像素一致。
        // B. 整页滚动：搬像素之后底部/顶部那条要补对，整体仍和整屏重绘一致；
        // 并且要确认 blit 真的走了（page_blit_count 增加），不是悄悄退回整屏。
        // C. 有顶栏 inset 时：顶栏那几行一个像素都不许被动，页面区仍要正确。
        int multi_cases = 0, multi_rect2 = 0, blit_used = 0, inset_cases = 0;
        {
            // A: Two separate dirty areas
            // A：两块远隔的脏区
            page_scroll(page, -100000);
            // Benchmark (write the blit account to top)
            // 基准（顺便把 blit 账本对齐到顶）
            page_render(page, a, width, height, width);
            page_invalidate_rect(page, 20, 100, 100, 60);
            page_invalidate_rect(page, width - 140, height - 160, 120, 80);
            int rects = page_dirty_rect_count(page);
            if(rects == 2) ++multi_rect2;
            page_render_dirty(page, a, width, height, width);
            page_render(page, b, width, height, width);
            int diff = 0;
            for(size_t i = 0; i < px_count; ++i)
                if(a[i] != b[i]) ++diff;
            ++cases;
            ++multi_cases;
            if(diff)
            {
                ++bad;
                if(diff > worst)
                {
                    worst   = diff;
                    worst_x = 20;
                    worst_y = 100;
                }
            }

            // B: Four shifts of the entire page scroll (down / up / above the visible high jump / down)
            // B：整页滚动的四种位移（下 / 上 / 超过可见高的巨跳 / 小回退）
            int base = page_blit_count(page);
            int deltas[4] = { 120, -240, 100000, -60 };
            for(int n = 0; n < 4; ++n)
            {
                page_scroll(page, deltas[n]);
                page_render_dirty(page, a, width, height, width);
                int used = page_blit_count(page);
                if(used > base) ++blit_used;
                base = used;
                page_render(page, b, width, height, width);

                diff = 0;
                for(size_t i = 0; i < px_count; ++i)
                    if(a[i] != b[i]) ++diff;
                ++cases;
                if(diff)
                {
                    ++bad;
                    if(diff > worst)
                    {
                        worst   = diff;
                        worst_x = 0;
                        worst_y = n;
                    }
                }
                // Let a go back to the"right screen"and go back to the next round.
                // 让 a 回到"整屏正确"的状态再进下一轮
                memcpy(a, b, px_count * 4);
            }

            // C: Topbar inset = 32. It's only possible to say"no passive top"when it's really gone.
            // When you return the whole screen repainting, the whole window will be painted on the page (the shell inside the real window will then redraw the topbar).
            // That's normal behavior, not wrong.
            // C：顶栏 inset = 32。只有在"真的走了 blit"时才能断言"顶栏没被动"——
            // 退回整屏重绘时页面会把整窗涂一遍（真实窗口里外壳随后会重画顶栏），
            // 那是正常行为，不算错。
            {
                int top = 32;
                uint32_t *prev = (uint32_t *) malloc(px_count * 4);
                if(prev)
                {
                    page_set_top_inset(page, top);
                    page_render(page, a, width, height, width);
                    page_render(page, b, width, height, width);
                    memcpy(prev, a, px_count * 4);

                    int before_blit = page_blit_count(page);
                    page_scroll(page, 120);
                    page_render_dirty(page, a, width, height, width);
                    int used = page_blit_count(page) > before_blit;
                    page_render(page, b, width, height, width);

                    if(used)
                    {
                        int bar_diff = 0, page_diff = 0;
                        for(int y = 0; y < height; ++y)
                            for(int x = 0; x < width; ++x)
                            {
                                uint32_t av = a[(size_t) y * width + x];
                                if(y < top)
                                {
                                    if(av != prev[(size_t) y * width + x]) ++bar_diff;
                                } else if(av != b[(size_t) y * width + x]) ++page_diff;
                        }
                        if(bar_diff) ++bad;
                        if(page_diff) ++bad;
                        ++cases;
                        ++inset_cases;
                        if(bar_diff || page_diff)
                        {
                            if(bar_diff + page_diff > worst)
                            {
                                worst   = bar_diff + page_diff;
                                worst_x = bar_diff;
                                worst_y = page_diff;
                            }
                        }
                    }
                    // Keep pressing"no shell"at the end.
                    // 后面的收尾按"没有外壳"继续
                    page_set_top_inset(page, 0);
                    free(prev);
                }
            }
        }

        printf("[selftest] %d 个用例（悬停扫描 %d、点击重建 %d、滚动 %d、定时器重建 %d、容器滚动 %d、"
               "多矩形/blit %d、顶栏 inset %d，"
               "其中容器吃掉 %d 次、容器没动 %d 次；可悬停位置 %d 个，局部重绘 %d 次、无脏区 %d 次），"
               "与整屏重绘不一致 %d 个",
               cases, cases - click_cases - scroll_cases - tick_cases - wheel_cases - multi_cases - inset_cases,
               click_cases, scroll_cases, tick_cases, wheel_cases, multi_cases, inset_cases, wheel_contained,
               wheel_still, hover_seen, drew, nodraw, bad);
        printf("\n[selftest] 多矩形：2 块脏区成立 %d 次；blit：真搬 %d/4 次\n", multi_rect2, blit_used);
        if(bad) printf("（最大 %d 像素，位置 %d,%d）", worst, worst_x, worst_y);
        printf("\n");

        free(a);
        free(b);
        page_destroy(page);
        free(html);
        return bad == 0 ? 0 : 1;
    }

    /* --------------------- 诊断：空推定时器看内存走势（阶段8 收尾） --------------------- */
    if(churn > 0)
    {
        size_t    px_count = (size_t) width * (size_t) height;
        uint32_t *a        = (uint32_t *) malloc(px_count * 4);
        if(!a)
        {
            fprintf(stderr, "[churn] 帧缓冲分配失败\n");
            page_destroy(page);
            free(html);
            return 1;
        }
        page_render(page, a, width, height, width);

        double now = 0.0;
        printf("[churn] 起始 JS=%.2f MB RSS=%.2f MB\n", (double) page_js_memory(page) / 1048576.0, rss_mb());
        for(int i = 1; i <= churn; ++i)
        {
            now += 250.0;
            page_tick(page, now);
            page_render_dirty(page, a, width, height, width);
            if(i % 200 == 0)
            {
                printf("[churn] tick=%d JS=%.2f MB RSS=%.2f MB\n", i, (double) page_js_memory(page) / 1048576.0,
                       rss_mb());
                fflush(stdout);
            }
        }
        free(a);
        page_destroy(page);
        free(html);
        return 0;
    }

    /* ------------- 诊断：脱离 JS 反复重建，把"建树/render/丢树"单独称重 ------------- */
    if(bench > 0)
    {
        printf("[bench] 元素 %zu 个，%s，起始 RSS=%.2f MB\n", page_element_count(page),
               bench_render ? "建树 + render" : "只建树", rss_mb());
        fflush(stdout);
        for(int i = 1; i <= bench; ++i)
        {
            if(bench_render)
                page_rebuild_bench(page, 1);
            else
                page_build_only_bench(page, 1);
            if(i % 200 == 0)
            {
                printf("[bench] 第 %d 次 RSS=%.2f MB\n", i, rss_mb());
                fflush(stdout);
            }
        }
        page_destroy(page);
        free(html);
        return 0;
    }

    /* --------------------------- 离屏导出（验收用） --------------------------- */
    if(dump_path)
    {
        uint32_t *pixels = (uint32_t *) malloc((size_t) width * (size_t) height * 4);
        if(!pixels)
        {
            fprintf(stderr, "[main] 帧缓冲分配失败\n");
            page_destroy(page);
            free(html);
            return 1;
        }
        memset(pixels, 0xFF, (size_t) width * (size_t) height * 4);
        if(ime_demo)
        {
            // Stage 16 First forensic: real machine MS spell only TEXT_INPUT, no hair TEXT_EDITING
            // (see RULES R47), so the combination is fed directly here, drawing the preedit pixels.
            // Page itself `ti.focus()` over, the focus is on #ti, a combination of strings will draw at its cursor.
            // 阶段16 第一片取证用：真机 MS 拼音只提交 TEXT_INPUT、不发 TEXT_EDITING
            // （见 RULES R47），所以组合态靠这里直接喂一条，把 preedit 的像素画出来。
            // 页面自己 `ti.focus()` 过，焦点就在 #ti，组合串会画在它的光标处。
            page_text_editing(page, ime_demo, 0, (int) strlen(ime_demo));
            fprintf(stderr, "[main] --ime-demo：组合串 \"%s\" 已设进页面\n", ime_demo);
        }
        if(test_drop)
        {
            if(page_drop_file(page, test_drop, 1, 1))
                fprintf(stderr, "[main] --test-drop：已交给页面里的上传控件（%s）\n", test_drop);
            else
                fprintf(stderr, "[main] --test-drop：落点 (1,1) 不是上传区（%s）\n", test_drop);
        }
        int rc = 0;
        // Stage 24: Effective when exported from the screen `--devtools` as well.
        // The injection was put before the settle so that eruda's tree-building step would be pushed by the fake clock together.
        // 阶段24：离屏导出时 `--devtools` 也要生效（验收取证全靠它）——
        // 注入放在 settle 之前，好让 eruda 建树的异步步骤一起被假时钟推完。
        if(devtools) page_devtools_show(page);
        if(settle_ms > 0)
        {
            int diag = getenv("WEBGLANCE_DIAG") != NULL;
            if(diag) fprintf(stderr, "[diag] settle 开始\n");
            for(int t = 50; t <= settle_ms; t += 50)
            {
                page_tick(page, (double) t);
                if(diag) fprintf(stderr, "[diag] tick %d\n", t);
            }
            if(diag) fprintf(stderr, "[diag] settle 结束\n");
        }
        if(dump_log)
        {
            int n = page_console_count(page);
            for(int i = 0; i < n; ++i)
            {
                char line[2048] = {0};
                int  level      = 0;
                if(page_console_line(page, i, line, sizeof line, &level))
                    printf("[console:%d] %s\n", level, line);
            }
            fflush(stdout);
        }
        if(dump_text_id)
        {
            char text[16384];
            if(page_element_text(page, dump_text_id, text, sizeof text))
                printf("[text:%s]\n%s\n", dump_text_id, text);
            else
            {
                fprintf(stderr, "[main] --dump-text 找不到 #%s 的文本\n", dump_text_id);
                rc = 1;
            }
            fflush(stdout);
        }
        if(getenv("WEBGLANCE_DIAG")) fprintf(stderr, "[diag] 进入 page_render\n");
        rc = page_render(page, pixels, width, height, width);
        if(getenv("WEBGLANCE_DIAG")) fprintf(stderr, "[diag] page_render 返回 %d\n", rc);
        if(rc == 0 && ui_dump)
        {
            // Phase 5 Receiving and Inspection: the bottom of the page, the shell, and one layer -- in the same order as the synthesis in the window
            // 阶段5 验收：页面先垫底，外壳再叠一层 —— 和窗口里的合成顺序一致
            if(ui_init(width, height))
            {
                ui_set_status(page_document_height(page), 0, height);
                if(ui_console) console_to_ui(page, 1);
                if(ui_panel >= 0) ui_force_panel(ui_panel);
                ui_render(pixels, width, height, width);
                ui_shutdown();
            } else
            {
                fprintf(stderr, "[ui] 外壳初始化失败，本轮只导出页面\n");
            }
        }
        if(rc == 0)
        {
            if(render_dump_png(dump_path, pixels, width, height, width))
            {
                printf("[main] 已导出 %s (%dx%d)\n", dump_path, width, height);
                if(getenv("WEBGLANCE_JIT_STATS"))
                {
                    char jbuf[160];
                    wg_jit_stats(jbuf, sizeof(jbuf));
                    printf("[jit-stats] %s\n", jbuf);
                }
            } else
            {
                fprintf(stderr, "[main] 导出 PNG 失败\n");
                rc = 1;
            }
        }
        free(pixels);
        page_destroy(page);
        free(html);
        return rc == 0 ? 0 : 1;
    }

    /* ------------------------------ 窗口模式 ------------------------------ */
    // Stage 6 (practical step): Default SDL will be completed when the last window is closed SDL_EVENT_QUIT.
    // Our word for closing is back to the tray, the window is just hidden, the process should not be out -- turn off this default.
    // Exits only the tray menu and Ctrl+Q two paths.
    // 阶段6（实测踩到）：默认 SDL 在"最后一个窗口被关掉"时会补发 SDL_EVENT_QUIT。
    // 我们的关窗语义是"退到托盘"，窗口只是隐藏，进程不该退出——把这条默认关掉，
    // 退出只留托盘菜单和 Ctrl+Q 两条路。
    SDL_SetHint(SDL_HINT_QUIT_ON_LAST_WINDOW_CLOSE, "0");
    if(!SDL_Init(SDL_INIT_VIDEO))
    {
        fprintf(stderr, "[main] SDL_Init 失败：%s\n", SDL_GetError());
        page_destroy(page);
        free(html);
        return 1;
    }

    SDL_Window *win = SDL_CreateWindow(title, width, height, SDL_WINDOW_RESIZABLE);
    if(!win)
    {
        fprintf(stderr, "[main] 创建窗口失败：%s\n", SDL_GetError());
        SDL_Quit();
        page_destroy(page);
        free(html);
        return 1;
    }
    g_bridge_win = win;
    mini_ele_set_window_op(bridge_window_op);
    // Stage 6: Title priority for document own `<title>` (-title only as bottom)
    // 阶段6：标题优先用文档自己的 `<title>`（--title 只当兜底）
    apply_window_title(win, page, title);

    SDL_Renderer *ren = SDL_CreateRenderer(win, NULL);
    if(!ren)
    {
        fprintf(stderr, "[main] 创建渲染器失败：%s\n", SDL_GetError());
        SDL_DestroyWindow(win);
        SDL_Quit();
        page_destroy(page);
        free(html);
        return 1;
    }

    int       buf_w = width, buf_h = height;
    uint32_t *pixels = (uint32_t *) malloc((size_t) buf_w * (size_t) buf_h * 4);
    if(!pixels)
    {
        fprintf(stderr, "[main] 帧缓冲分配失败\n");
        SDL_DestroyRenderer(ren);
        SDL_DestroyWindow(win);
        SDL_Quit();
        page_destroy(page);
        free(html);
        return 1;
    }

    SDL_Texture *tex = SDL_CreateTexture(ren, SDL_PIXELFORMAT_RGBA32, SDL_TEXTUREACCESS_STREAMING, buf_w, buf_h);
    if(!tex)
    {
        fprintf(stderr, "[main] 创建纹理失败：%s\n", SDL_GetError());
        free(pixels);
        SDL_DestroyRenderer(ren);
        SDL_DestroyWindow(win);
        SDL_Quit();
        page_destroy(page);
        free(html);
        return 1;
    }

    int running = 1;
    // R14: Only present, not redraw
    // 规矩 R14：静止时只 present，不重绘
    int dirty   = 1;
    // Stage 16: Whether the left key is pressed on the page.
    // 阶段16 第二片：左键是否压在页面上（拖选区要靠它区分"拖动"与"只是移动"）
    int mouse_left_down = 0;

    // Phase 6: Current document path (F5 to reload) and mark"to load"
    // 阶段6：当前文档路径（F5 重载要用）与"待重载"标志
    char cur_path[1024];
    snprintf(cur_path, sizeof cur_path, "%s", html_path);
    int want_reload = 0;
    // Stage 35: This reconstruction is location.replace (replaces the current article of the document history)
    // 阶段35：这次重建是 location.replace（替换文档历史当前条）
    int nav_replace_pending = 0;
    // Phase 35: This reconstruction comes from the cross-document back/forward, no more lashing
    // 阶段35：这次重建来自跨文档 back/forward，不再压栈
    int hist_hop = 0;

    // Stage 15: Labels. Activity label is the three variables page / html / cur_path.
    // So the page * call line in the window cycle does not change.
    // 阶段15 第三片：标签表。活动标签就是 page / html / cur_path 这三个变量，
    // 所以窗口循环里的 page_* 调用一行都不用改。
    tab_slot tabs[TAB_MAX];
    int      tab_count  = 1;
    int      tab_active = 0;
    memset(tabs, 0, sizeof tabs);
    tabs[0].page = page;
    tabs[0].html = html;
    snprintf(tabs[0].path, sizeof tabs[0].path, "%s", html_path);
    {
        char init_url[2048];
        doc_url_for_path(html_path, init_url, (int) sizeof init_url);
        hist_reset(&tabs[0], init_url);
        if(tabs[0].page) page_set_doc_history_len(tabs[0].page, tabs[0].hist_count);
    }

    // The incident pump only remembers"what to do."
    // 事件泵只记"想干什么"，真正动 tabs[] 的地方只有循环里那一段
    int  want_new_tab   = 0;
    int  want_close_tab = 0;
    int  want_cycle     = 0;
    // Phase 36: `<a target="_blank">` to be marked URL. The incident pump is only intended.
    // The true plug-in label is still in the"move tabs[]"section, reset to the next frame g_pick_path.
    // 阶段36：`<a target="_blank">` 的待开新标签 URL。事件泵只记意图，
    // 真正插标签仍在“动 tabs[]”的那一段，载入复用下一帧的 g_pick_path。
    char new_tab_url[2048] = {0};
    int  new_tab_pending   = 0;
    // New tab first loaded: document history starts from 1 instead of 2
    // 新标签第一次载入：文档历史从 1 开始，不是 +2
    int  fresh_tab_pending = 0;
    char drop_path[1024] = {0};
    int  drop_pending    = 0;
    float drop_x = 0.0f, drop_y = 0.0f;

    // Stage 15:"The last setup"in the window title. Every frame compared to page_title() once,
    // Changed talent SDL_SetWindowTitle -- so JS change document.title to reflect immediately in the title bar (deactivate R27).
    // 阶段15：窗口标题的"上次设过的那份"。每帧跟 page_title() 比一次，
    // 变了才 SDL_SetWindowTitle——这样 JS 改 document.title 能立刻反映到标题栏（解掉 R27）。
    char last_title[256];
    snprintf(last_title, sizeof last_title, "%s", page_title(page));

    // Phase 5: Clay's original shell (pure C, not bound to the page layer). When initialization fails, it turns into"pages only."
    // 阶段5：Clay 原生外壳（纯 C，与页面层无耦合）。初始化失败就退化成"只有页面"
    int ui_ready = ui_init(buf_w, buf_h);
    if(!ui_ready) fprintf(stderr, "[ui] 外壳不可用，本窗口只显示页面\n");
    // Phase 23 First: DevTools Switches in the control desk drawer. The log body is on the page layer and only a copy of the display is stored in the shell.
    // 阶段23 第一片：DevTools 控制台抽屉的开关状态。日志本体在页面层，外壳只存显示副本。
    int      console_open    = ui_console ? 1 : 0;
    unsigned console_version = 0xFFFFFFFFu;
    page_t  *console_page    = NULL;
    // Stage 15: Tell the page layer"How many lines do not belong to it"-- when rolling pixels, these lines don't move.
    // Otherwise the top level UI pixels will be removed from the page. The entire window was not moved when the panel was extended (inset to full height).
    // 阶段15 第二片：告诉页面层"顶部多少行不属于它"——滚动搬像素时这些行不参与搬运，
    // 否则顶层 UI 的像素会被页面内容当场搬走。面板展开时整窗都不搬（inset 拉到满高）。
    page_set_top_inset(page, ui_ready ? (console_open ? buf_h : ui_bar_height()) : 0);
    // Phase 24: `--devtools` - Load to open the Eruda panel (export evidence from the screen or the user wants to"take it as soon as possible DevTools").
    // F12 remains a switch; it is only pressed once for the user on start-up.
    // 阶段24：`--devtools` —— 载入即把 Eruda 面板打开（离屏导出取证、或用户想要"一开就带 DevTools"）。
    // F12 仍是开关；这里只是在启动时替用户按一次。
    if(devtools) page_devtools_show(page);
    // Whether the pointer falls on the topbar/panel (roller and cursor to follow)
    // 指针是否落在顶栏/面板上（滚轮与光标要跟着走）
    int over_ui = 0;

    // Phase 16 First: Text input status.
    // The window of SDL 3 will be closed by default TEXT_INPUT, but this is still a significant switch once -- only when the focus enters the input box.
    // Could not close temporary folder: %s ime_x / ime_y Remember"Last time the candidate window"
    // The cursor does not move and does not resonate.
    // 阶段16 第一片：文本输入状态。
    // SDL 3 的窗口默认就收 TEXT_INPUT，但这里仍显式开关一次——只在焦点落进输入框时开，
    // 免得 IME 在没输入框的页面上弹候选窗。ime_x/ime_y 记"上次摆过的候选窗位置"，
    // 光标没动就不反复调 SDL_SetTextInputArea（那会让候选窗每次闪一下）。
    int text_input_on = 0;
    int ime_x = -99999, ime_y = -99999;

    // Phase 5: Tray icon. Failures are just without trays, not affecting windows.
    // 阶段5：托盘图标。失败只是没有托盘，不影响窗口（R16：降级要留日志）
    int tray_ready = tray_init();
    if(!tray_ready) fprintf(stderr, "[tray] 托盘不可用，本窗口只在任务栏里出现\n");

    // Phase 4: CSS Cursor → SDL Cursor. Only three (Arrow / Hand / Text) to verify set_cursor pass
    // 阶段4：CSS cursor → SDL 光标。只做三种（箭头 / 手型 / 文本），够验证 set_cursor 通了
    SDL_Cursor *cur_arrow = SDL_CreateSystemCursor(SDL_SYSTEM_CURSOR_DEFAULT);
    SDL_Cursor *cur_hand  = SDL_CreateSystemCursor(SDL_SYSTEM_CURSOR_POINTER);
    SDL_Cursor *cur_text  = SDL_CreateSystemCursor(SDL_SYSTEM_CURSOR_TEXT);
    int         cur_id    = 0;
    int         drop_pushed = 0;

    while(running)
    {
        // Self-test: OS drag needs a human, but the event-to-new-tab path can be driven synthetically
        // 自检：OS 级拖拽必须真人手拖，但“事件 → 抄路径 → 新标签”这段可以自己塞一条事件跑通
        if(test_drop && !drop_pushed)
        {
            SDL_Event dev;
            SDL_zero(dev);
            dev.type      = SDL_EVENT_DROP_FILE;
            dev.drop.data = test_drop;
            SDL_PushEvent(&dev);
            drop_pushed = 1;
            fprintf(stderr, "[main] 自检：压入一条 SDL_EVENT_DROP_FILE（%s）\n", test_drop);
        }

        // Stage 35: history.length Document level base follows active tags
        // 阶段35：history.length 的文档级基数跟着活动标签走
        page_set_doc_history_len(page, tabs[tab_active].hist_count);
        // Pushstate/hash will change location.href : sync back to the current document entry,
        // This way cross document back can restore the last URL (state still does not cross document) when you return to this page.
        // 同文档 pushState/hash 会改 location.href：同步回当前文档条目，
        // 这样跨文档 back 回到本页时能恢复最后一次 URL（state 仍不跨文档）。
        if(tabs[tab_active].hist_count > 0 && tabs[tab_active].hist_index >= 0 &&
           tabs[tab_active].hist_index < tabs[tab_active].hist_count)
        {
            char href[2048];
            if(page_get_href(page, href, (int) sizeof href))
                snprintf(tabs[tab_active].hist_urls[tabs[tab_active].hist_index],
                         sizeof tabs[tab_active].hist_urls[0], "%s", href);
        }

        SDL_Event e;
        // Stage 4.5: Multiple movements within a frame recognize only the last
        // 阶段4.5：一帧内的多次移动只认最后一个
        SDL_Event motion_e;
        int       has_motion = 0;
        // Roller plus: Doug can't just recognize the last.
        // 滚轮累加：多格不能只认最后一格，要加起来
        int       wheel_dy   = 0;
        // Position of the pointer attached to the wheel event (framebuffer coordinate)
        // 滚轮事件自带的指针位置（帧缓冲坐标）
        int       wheel_x    = 0;
        int       wheel_y    = 0;
        int       have_wheel_pos = 0;

        while(SDL_PollEvent(&e))
        {
            if(e.type == SDL_EVENT_QUIT)
            {
                running = 0;
                break;
            }
            // Stage 6: Close the window = Back to the tray, do not exit the process. The only way out is the tray menu and the Ctrl+Q.
            // 阶段6：关窗 = 退到托盘，不退出进程。真退出只有托盘菜单和 Ctrl+Q 两条路
            if(e.type == SDL_EVENT_WINDOW_CLOSE_REQUESTED)
            {
                SDL_HideWindow(win);
                fprintf(stderr, "[main] 关窗请求 → 隐藏到托盘（退出请用托盘菜单或 Ctrl+Q）\n");
                continue;
            }
            if(e.type == SDL_EVENT_WINDOW_PIXEL_SIZE_CHANGED || e.type == SDL_EVENT_WINDOW_RESIZED ||
               e.type == SDL_EVENT_WINDOW_EXPOSED)
            {
                page_invalidate(page);
                dirty = 1;
            }

            // Stage 15, three: Drag HTML files into windows = New tab.
            // Only the path is taken in the event, which is actually loaded in the second half of the cycle (no page reconstruction in the incident pump).
            // 阶段15 第三片：把 HTML 文件拖进窗口 = 新开一个标签。
            // 事件里只抄路径，真正的载入放到循环下半段（事件泵里不许重建页面）。
            if(e.type == SDL_EVENT_DROP_FILE)
            {
                if(e.drop.data && e.drop.data[0])
                {
                    snprintf(drop_path, sizeof drop_path, "%s", e.drop.data);
                    drop_x = e.drop.x;
                    drop_y = e.drop.y;
                    drop_pending = 1;
                    fprintf(stderr, "[main] 拖入文件：%s\n", drop_path);
                }
                continue;
            }

            // The mouse moves first, and this round of events is handled and tested once.
            // 鼠标移动先攒着，本轮事件都处理完再统一命中测试一次
            if(e.type == SDL_EVENT_MOUSE_MOTION)
            {
                motion_e   = e;
                has_motion = 1;
                continue;
            }

            // Enter event: Window coordinates → Frame buffer coordinates (which may be different at HiDPI)
            // 输入事件：窗口坐标 → 帧缓冲坐标（HiDPI 时两者可能不同）
            int   ww = 0, wh = 0;
            float scale_x = 1.0f, scale_y = 1.0f;
            SDL_GetWindowSize(win, &ww, &wh);
            if(ww > 0 && wh > 0 && buf_w > 0 && buf_h > 0)
            {
                scale_x = (float) buf_w / (float) ww;
                scale_y = (float) buf_h / (float) wh;
            }

            if(e.type == SDL_EVENT_MOUSE_BUTTON_DOWN && e.button.button == SDL_BUTTON_LEFT)
            {
                int mx = (int) (e.button.x * scale_x);
                int my = (int) (e.button.y * scale_y);
                // Phase 5: The shell first. The menubar/panel ate clicks no longer cast to the page (rule: two-storey hits)
                // 阶段5：外壳先吃。菜单条/面板吃掉的点击不再投给页面（规矩：两层各管各的命中）
                if(ui_ready && ui_pointer_down(mx, my))
                {
                    if(getenv("WEBGLANCE_DIAG")) fprintf(stderr, "[diag] LDN %d,%d 外壳吃掉\n", mx, my);
                    dirty = 1;
                } else if(page_mouse_down_clicks(page, mx, my - (ui_ready ? ui_bar_height() : 0),
                                                 (int) e.button.button, (int) e.button.clicks))
                {
                    if(getenv("WEBGLANCE_DIAG")) fprintf(stderr, "[diag] LDN %d,%d 页面接住\n", mx, my);
                    dirty = 1;
                    // Stage 16: Remember,"The left key is still on the page,"and it's the one that decides not to drag the constituency.
                    // 阶段16 第二片：记住"左键还压在页面上"，MOTION 里靠它决定拖不拖选区
                    mouse_left_down = 1;
                }
            } else if(e.type == SDL_EVENT_MOUSE_BUTTON_UP && e.button.button == SDL_BUTTON_LEFT)
            {
                int mx = (int) (e.button.x * scale_x);
                int my = (int) (e.button.y * scale_y);
                mouse_left_down = 0;
                if(ui_ready && ui_pointer_up(mx, my))
                {
                    dirty = 1;
                } else if(page_mouse_up(page, mx, my - (ui_ready ? ui_bar_height() : 0), (int) e.button.button))
                {
                    dirty = 1;
                }
            } else if(e.type == SDL_EVENT_MOUSE_WHEEL)
            {
                // A rolling wheel scale ≈60px, negative: SDL in y>0 is up.
                // And the loads in the same frame shall be added, and the cycle shall be rolled only once and the screen shall be redrawn.
                // 一个滚轮刻度 ≈ 60px，负号：SDL 里 y>0 是向上。
                // 同一帧里的多格先累加，出循环只滚一次、只整屏重绘一次。
                wheel_dy += -(int) e.wheel.y * 60;
                // The wheel carries its own coordinates. Don't use"over_ui from last move."
                // When the pointer was on top of the top, the motion was probably a long time ago.
                // 滚轮自带坐标，别用"上一次 motion 留下的 over_ui"判归属：
                // 指针压在顶栏上不动只滚轮时，那次 motion 可能是很久以前的了（R24）
                wheel_x = (int) (e.wheel.mouse_x * scale_x);
                wheel_y = (int) (e.wheel.mouse_y * scale_y);
                have_wheel_pos = 1;
            } else if(e.type == SDL_EVENT_WINDOW_MOUSE_LEAVE)
            {
                if(ui_ready) ui_pointer_leave();
                if(page_mouse_leave(page)) dirty = 1;
            } else if(e.type == SDL_EVENT_KEY_DOWN)
            {
                // Stage 6: Ctrl+O Open / F5 Reload / Ctrl+Q exit.
                // Use SDL_KMOD_CTRL instead of just looking at Keycode's"o"so that Ctrl+O does not mix with Shift+O.
                // 阶段6 快捷键：Ctrl+O 打开 / F5 重载 / Ctrl+Q 退出。
                // 用 SDL_KMOD_CTRL 而不是只看 keycode 的 "o"，这样 Ctrl+O 与 Shift+O 不会混。
                int ctrl    = (e.key.mod & SDL_KMOD_CTRL) != 0;
                int handled = 1;
                if(e.key.key == SDLK_F12)
                {
                    // Phase 24: F12 from"Clay Console drawer"to **Eruda DevTools **.
                    // The drawer shows only the last line N in the ring buffer (the log is enough).
                    // And Eruda is the real inspector.
                    // The drawer was not deleted: Ctrl+Shift+D is still open as a light portal to the"just want to take a look."
                    // 阶段24：F12 从"Clay 控制台抽屉"改成**Eruda DevTools**。
                    // 抽屉只显示环形缓冲里的最后 N 行（看日志够用），
                    // 而 Eruda 是真正的 inspector（console / elements / network / sources / settings）。
                    // 抽屉没删：Ctrl+Shift+D 还能开，作为"只想扫一眼日志"的轻量入口。
                    int shown = page_devtools_toggle(page);
                    if(shown)
                    {
                        // Eruda drew herself on the page, and the drawers had to be put away, not on two sides.
                        // Eruda 自己画在页面里，抽屉要收起来，别两层面板叠着。
                        if(console_open)
                        {
                            console_open = 0;
                            if(ui_ready)
                            {
                                ui_set_console(0, NULL, NULL, 0);
                                page_set_top_inset(page, ui_bar_height());
                            }
                        }
                    }
                    page_invalidate(page);
                    dirty = 1;
                } else if(e.key.key == SDLK_D && ctrl && (e.key.mod & SDLK_LSHIFT))
                {
                    // Stage 24: Clay Console drawer (light log view) for Ctrl+Shift+D switch phase 23.
                    // 阶段24：Ctrl+Shift+D 开关阶段23 的 Clay 控制台抽屉（轻量日志视图）。
                    console_open = !console_open;
                    if(ui_ready)
                    {
                        if(console_open)
                        {
                            console_version = 0xFFFFFFFFu;
                            console_page    = NULL;
                        } else
                        {
                            ui_set_console(0, NULL, NULL, 0);
                        }
                    }
                    if(ui_ready) page_set_top_inset(page, console_open ? buf_h : ui_bar_height());
                    page_invalidate(page);
                    dirty = 1;
                    fprintf(stderr, "[devtools] 控制台面板 %s\n", console_open ? "打开" : "关闭");
                } else if(e.key.key == SDLK_ESCAPE && console_open)
                {
                    console_open = 0;
                    if(ui_ready)
                    {
                        ui_set_console(0, NULL, NULL, 0);
                        page_set_top_inset(page, ui_bar_height());
                    }
                    page_invalidate(page);
                    dirty = 1;
                } else if(e.key.key == SDLK_F5)
                {
                    char href[2048];
                    if(page_get_href(page, href, (int) sizeof href))
                        snprintf(g_pick_document_url, sizeof g_pick_document_url, "%s", href);
                    want_reload = 1;
                } else if(e.key.key == SDLK_T && ctrl)
                {
                    want_new_tab = 1;
                } else if(e.key.key == SDLK_W && ctrl)
                {
                    want_close_tab = 1;
                } else if(e.key.key == SDLK_TAB && ctrl)
                {
                    // Ctrl+Tab Back, Ctrl+Shift+Tab Forward: Same as Browser
                    // Ctrl+Tab 往后、Ctrl+Shift+Tab 往前：和浏览器一致
                    want_cycle = (e.key.mod & SDL_KMOD_SHIFT) ? -1 : 1;
                } else if(e.key.key == SDLK_O && ctrl)
                {
                    SDL_ShowOpenFileDialog(pick_file_cb, NULL, win, k_html_filters,
                                           (int) (sizeof k_html_filters / sizeof k_html_filters[0]), NULL, false);
                } else if(e.key.key == SDLK_C && ctrl)
                {
                    // Stage 17, 12: Ctrl+C in the editing box; 15: Back when the editing box did not have a constituency
                    // Page LevelSelect(window.getSelection ()). Clipboard goes SDL.
                    // 阶段17 第十二片：编辑框内 Ctrl+C；第十五片：编辑框没选区时回落到
                    // 页面级 Selection（window.getSelection()）。剪贴板走 SDL。
                    char sbuf[8192] = {0};
                    int  n          = 0;
                    if(page_editing(page)) n = page_sel_text(page, sbuf, (int) sizeof sbuf);
                    if(n == 0) n = page_selection_text(page, sbuf, (int) sizeof sbuf);
                    if(n > 0)
                    {
                        SDL_SetClipboardText(sbuf);
                        fprintf(stderr, "[clip] 复制 %d 字节\n", n);
                    }
                    handled = 1;
                } else if(e.key.key == SDLK_V && ctrl && page_editing(page))
                {
                    const char *clip = SDL_GetClipboardText();
                    if(clip && clip[0])
                    {
                        page_text_input(page, clip);
                        fprintf(stderr, "[clip] 粘贴 %d 字节\n", (int) strlen(clip));
                    }
                    handled = 1;
                } else if(e.key.key == SDLK_Q && ctrl)
                {
                    fprintf(stderr, "[main] Ctrl+Q → 退出\n");
                    running = 0;
                    break;
                } else
                {
                    handled = 0;
                }
                // The key that is eaten by the shell is written down and its keyup is swallowed.
                // 被外壳吃掉的键记下来，它的 keyup 也要吞（免得页面收到不成对的 keyup）
                if(handled) swallow_key(e.key.key);

                // Phase 12: Keys are always given to JS (keydown) outside the shell ' s own shortcut.
                // The sequence is"shell first, page after page"-- on the side of the browser: the web page cannot stop Ctrl+Q.
                // 阶段12：外壳自己的快捷键之外，按键一律投给 JS（keydown）。
                // 顺序是"外壳先、页面后"——与浏览器同侧：网页拦不住 Ctrl+Q 这类快捷键。
                if(!handled)
                {
                    int         code = 0;
                    const char *kn   = dom_key_from_sdl(&e.key, &code);
                    int mods = 0;
                    if(e.key.mod & SDL_KMOD_SHIFT) mods |= 1;
                    if(e.key.mod & SDL_KMOD_CTRL) mods |= 2;
                    if(e.key.mod & SDL_KMOD_ALT) mods |= 4;
                    if(e.key.mod & SDL_KMOD_GUI) mods |= 8;
                    if(page_key(page, 1, kn, code, mods, e.key.repeat ? 1 : 0, NULL)) dirty = 1;
                }
            } else if(e.type == SDL_EVENT_KEY_UP)
            {
                // Keyup for shell shortcuts: The page should not know (Swallow it, keep keydown/keyup pair)
                // 外壳快捷键的 keyup：页面不该知道（吞掉它，保持 keydown/keyup 成对）
                if(!swallow_consume(e.key.key))
                {
                    int         code = 0;
                    const char *kn   = dom_key_from_sdl(&e.key, &code);
                    int mods = 0;
                    if(e.key.mod & SDL_KMOD_SHIFT) mods |= 1;
                    if(e.key.mod & SDL_KMOD_CTRL) mods |= 2;
                    if(e.key.mod & SDL_KMOD_ALT) mods |= 4;
                    if(e.key.mod & SDL_KMOD_GUI) mods |= 8;
                    if(page_key(page, 0, kn, code, mods, 0, NULL)) dirty = 1;
                }
            } else if(e.type == SDL_EVENT_TEXT_INPUT)
            {
                // Phase 16, first line: **real characters** come in from here. Letters in Chinese, full-angle points, emoji, with soundmarks
                // This is the only channel (the characters cannot be given by the key). ASCII There will be one at the same time.
                // The heavy rule is in page_text_input (the same key is inserted only once, whichever is the case).
                // 阶段16 第一片：**真正的字符**从这里进来。中文、全角标点、emoji、带音标的字母
                // 都只走这条通道（按键那边给不出这些字符）。ASCII 也会同时来一条，
                // 去重规则在 page_text_input 里（同一次按键只插一次，大小写以这里为准）。
                if(page_text_input(page, e.text.text)) dirty = 1;
            } else if(e.type == SDL_EVENT_TEXT_EDITING)
            {
                // IME Grouping state: Show only (paint in cursor, underlined), do not write DOM.
                // There is an empty string of events that means"assembly end/cancell"and then clear the preedit.
                // IME 组合态：只显示（画在光标处、带下划线），不写 DOM。
                // 有一条空串事件表示"组合结束/取消"，这时把 preedit 清掉。
                if(page_text_editing(page, e.edit.text, e.edit.start, e.edit.length)) dirty = 1;
            }
        }
        if(!running) break;

        if(has_motion)
        {
            int   ww = 0, wh = 0;
            float scale_x = 1.0f, scale_y = 1.0f;
            SDL_GetWindowSize(win, &ww, &wh);
            if(ww > 0 && wh > 0 && buf_w > 0 && buf_h > 0)
            {
                scale_x = (float) buf_w / (float) ww;
                scale_y = (float) buf_h / (float) wh;
            }
            int mx = (int) (motion_e.motion.x * scale_x);
            int my = (int) (motion_e.motion.y * scale_y);
            if(ui_ready && ui_pointer_move(mx, my))
            {
                // Pointer in the shell area: this side of the page needs to clear the last suspension.
                // 指针进了外壳区域：页面这边要清掉上一次的悬停高亮
                if(!over_ui) page_mouse_leave(page);
                over_ui = 1;
                dirty   = 1;
            } else
            {
                over_ui = 0;
                int page_y_dy = ui_ready ? ui_bar_height() : 0;
                if(page_mouse_move(page, mx, my - page_y_dy)) dirty = 1;
                // Stage 16, second: Left key drags on page = Pull electoral area (no anchor, no movement end, no hand).
                // It's only when it's on the page, so it doesn't have to be on the top.
                // 阶段16 第二片：左键压着在页面上拖动 = 拉选区（锚点不动、活动端跟手）。
                // 只在"按下那一下就是页面吃掉的"时候拖，免得在顶栏里划一下也改选区。
                if(mouse_left_down && page_mouse_drag(page, mx, my - page_y_dy)) dirty = 1;
            }
        }

        if(wheel_dy != 0)
        {
            // Attribution is now calculated by coordinates: the whole piece is eaten on top of the wall or on the panel (pages are not moved, redrawn)
            // 归属按坐标现算：落在顶栏或展开的面板上就整颗吃掉（页面不动、不重绘）
            int over = have_wheel_pos && ui_ready ? ui_hit_test(wheel_x, wheel_y) : over_ui;
            if(over && ui_ready && ui_console_is_open() && wheel_y >= ui_console_y0())
            {
                // Rolling in drawers: a row of scale. Positive = look back at older lines.
                // 抽屉里滚动：一个刻度一行。正数 = 往回翻看更旧的行。
                if(ui_console_scroll(-wheel_dy / 60)) dirty = 1;
            } else if(!over && page_wheel(page, wheel_x, wheel_y - (ui_ready ? ui_bar_height() : 0), wheel_dy))
            {
                // Stage 7: Roll wheel first against Wheel event to JS (preventDefault does not roll), then to page scroll
                // 阶段7：滚轮先投 wheel 事件给 JS（preventDefault 就不滚），再落到页面滚动
                dirty = 1;
            }
            wheel_dy       = 0;
            have_wheel_pos = 0;
        }

        // Stage 16: IME Candidate windows follow the cursor.
        // The page coordinates are of the same calibre as the window coordinates (the top bar is a laminate, not a page layout, see ARCHITECTURE 2.9),
        // The only thing to replace is HiDPI : frame buffer pixels pixels.
        // 阶段16 第一片：IME 候选窗跟着光标走。
        // 页面坐标与窗口坐标同口径（顶栏是覆盖层，不占页面布局，见 ARCHITECTURE 2.9），
        // 唯一要换的是 HiDPI：帧缓冲像素 → 窗口像素。
        if(page && page_editing(page))
        {
            if(!text_input_on)
            {
                SDL_StartTextInput(win);
                text_input_on = 1;
                fprintf(stderr, "[ime] 焦点进入输入框 → 打开 SDL 文本输入\n");
            }
            int cx = 0, cy = 0, cw = 0, chh = 0;
            if(page_caret_rect(page, &cx, &cy, &cw, &chh))
            {
                int   ww = 0, wh = 0;
                float sx = 1.0f, sy = 1.0f;
                SDL_GetWindowSize(win, &ww, &wh);
                if(ww > 0 && wh > 0 && buf_w > 0 && buf_h > 0)
                {
                    sx = (float) ww / (float) buf_w;
                    sy = (float) wh / (float) buf_h;
                }
                int wx = (int) (cx * sx), wy = (int) (cy * sy);
                if(wx != ime_x || wy != ime_y)
                {
                    SDL_Rect r;
                    r.x = wx;
                    r.y = wy;
                    r.w = (cw > 1) ? (int) (cw * sx) : 2;
                    r.h = (chh > 1) ? (int) (chh * sy) : 16;
                    SDL_SetTextInputArea(win, &r, 0);
                    ime_x = wx;
                    ime_y = wy;
                }
            }
        } else if(text_input_on)
        {
            SDL_StopTextInput(win);
            text_input_on = 0;
            ime_x = ime_y = -99999;
        }

        // Stage 5: Tray events (other linear writing, reading here, not sharing pointers). Show/ hide both SDL, do not touch HWND
        // 阶段5：托盘事件（另一个线程写、这里读，不共享指针）。显示/隐藏都走 SDL，不碰 HWND
        if(tray_ready)
        {
            int t_show = 0, t_hide = 0, t_quit = 0;
            if(tray_poll(&t_show, &t_hide, &t_quit))
            {
                if(t_show)
                {
                    SDL_ShowWindow(win);
                    SDL_RestoreWindow(win);
                    SDL_RaiseWindow(win);
                    page_invalidate(page);
                    dirty = 1;
                    fprintf(stderr, "[tray] 用户点了托盘图标 → 显示窗口\n");
                }
                if(t_hide)
                {
                    SDL_HideWindow(win);
                    fprintf(stderr, "[tray] 用户选了\"隐藏窗口\"\n");
                }
                if(t_quit)
                {
                    fprintf(stderr, "[tray] 用户选了\"退出 webglance\"\n");
                    running = 0;
                    break;
                }
            }
        }

        // Phase 6: action in the shell panel. The shell only says,"Doesn't you order anything?"
        // 阶段6：外壳面板里的动作。外壳只报"点了哪一项"，具体做什么永远在这里执行（R20 分层）
        int tab_click = -1, tab_close = -1;
        if(ui_ready)
        {
            int action = ui_take_action();
            if(action == UI_ACTION_OPEN)
            {
                fprintf(stderr, "[main] 动作：打开本地 HTML\n");
                SDL_ShowOpenFileDialog(pick_file_cb, NULL, win, k_html_filters,
                                       (int) (sizeof k_html_filters / sizeof k_html_filters[0]), NULL, false);
            } else if(action == UI_ACTION_RELOAD)
            {
                fprintf(stderr, "[main] 动作：重新载入（F5 等价）\n");
                {
                    char href[2048];
                    if(page_get_href(page, href, (int) sizeof href))
                        snprintf(g_pick_document_url, sizeof g_pick_document_url, "%s", href);
                }
                want_reload = 1;
            } else if(action == UI_ACTION_QUIT)
            {
                fprintf(stderr, "[main] 动作：退出（Ctrl+Q 等价）\n");
                running = 0;
                break;
            }

            // Stage 15, three: labels only say"which labels have been ordered / which have been closed / +"
            // All additions and deletions will be executed by the following paragraph (shell unknown page_t)
            // 阶段15 第三片：标签条只报"点了哪个标签 / 哪个关闭 / 点了+"，
            // 增删切换一律由下面那段执行（外壳不认识 page_t）
            tab_click = ui_take_tab_click();
            tab_close = ui_take_tab_close();
            if(ui_take_tab_new()) want_new_tab = 1;
        }

        // Ctrl+W takes the"intentional"route, and it's only here that it's off which: off the current activity label.
        // It was just a flag set up, no one consumed it, no Ctrl+W in the real window, no reaction -- the first real shot was shown.
        // Ctrl+W 走的是"意图"这条路，到这里才落成"关哪个"：关的就是当前活动标签。
        // （原来只把旗子置起来、没人消费，真窗口里按 Ctrl+W 毫无反应——头一次实拍才露出来）
        if(want_close_tab)
        {
            want_close_tab = 0;
            if(tab_count > 0) tab_close = tab_active;
        }

        // Phase 34: JS sent cross-document navigation / reloading intent. and Ctrl+O share g_pick_path,
        // The real page_destroy / page_create is still in the section below, and the incident pump does not recreate the page.
        // 阶段34：JS 发来的跨文档导航 / 重载意图。和 Ctrl+O 共用 g_pick_path，
        // 真正的 page_destroy/page_create 仍在下面那一段，事件泵里不重建页面。
        if(!g_pick_path[0])
        {
            char nav_path[1024];
            char nav_url[2048];
            int  nav_replace = 0;
            if(page_take_navigation(page, nav_path, (int) sizeof nav_path, &nav_replace,
                                    nav_url, (int) sizeof nav_url))
            {
                snprintf(g_pick_path, sizeof g_pick_path, "%s", nav_path);
                snprintf(g_pick_document_url, sizeof g_pick_document_url, "%s", nav_url);
                nav_replace_pending = nav_replace;
                fprintf(stderr, "[main] JS 导航 → %s（%s）\n", nav_url,
                        nav_replace ? "replace" : "assign");
            }
        }
        // Stage 35: history.back /forward/go crosses out of this page stack and jumps historically by tag document.
        // Target URL for new documents only location.href; path decode and navigation sharing doc_target_for_url.
        // 阶段35：history.back/forward/go 跨出本页栈 → 按标签文档历史跳转。
        // 目标 URL 只用于新文档的 location.href；路径解码和导航共用 doc_target_for_url。
        if(!g_pick_path[0])
        {
            int hist_delta = 0;
            if(page_take_history(page, &hist_delta))
            {
                if(hist_move(&tabs[tab_active], hist_delta))
                {
                    const char *target = tabs[tab_active].hist_urls[tabs[tab_active].hist_index];
                    if(doc_target_for_url(target, g_pick_path, (int) sizeof g_pick_path))
                    {
                        snprintf(g_pick_document_url, sizeof g_pick_document_url, "%s", target);
                        hist_hop = 1;
                        fprintf(stderr, "[main] 历史跳转 %+d → %s（文档 %d/%d）\n", hist_delta, target,
                                tabs[tab_active].hist_index + 1, tabs[tab_active].hist_count);
                    }
                    else
                    {
                        fprintf(stderr, "[main] 历史跳转目标不是可载入的文档 URL：%s\n", target);
                    }
                }
                else fprintf(stderr, "[main] 历史跳转越界：delta=%d（文档 %d/%d）\n", hist_delta,
                              tabs[tab_active].hist_index + 1, tabs[tab_active].hist_count);
            }
        }
        {
            char reload_url[2048];
            if(page_take_reload(page, reload_url, (int) sizeof reload_url))
            {
                want_reload = 1;
                if(!g_pick_document_url[0] && reload_url[0])
                    snprintf(g_pick_document_url, sizeof g_pick_document_url, "%s", reload_url);
            }
        }
        // Phase 36: `<a target="_blank">` New label intent. Only move here URL and insert the label below
        // “only this section moves atbs[]; load g_pick_path of the next frame.
        // 阶段36：`<a target="_blank">` 的新标签意图。这里只挪 URL，插标签在下面
        // “只有这一段动 tabs[]”的位置；载入走下一帧的 g_pick_path。
        {
            char nt_url[2048];
            if(page_take_new_tab(page, nt_url, (int) sizeof nt_url) && nt_url[0])
            {
                snprintf(new_tab_url, sizeof new_tab_url, "%s", nt_url);
                new_tab_pending = 1;
                fprintf(stderr, "[main] target=_blank → %s\n", nt_url);
            }
        }

        // Stage 6: Reload / Open new files - page reconstruction is done only here, not in incident pumps
        // 阶段6：重载 / 打开新文件 —— 页面重建只在这一处做，事件泵里不许重建
        if(want_reload || g_pick_path[0])
        {
            const char *use = g_pick_path[0] ? g_pick_path : cur_path;
            // Stage 15: The scroll position is reserved only for"reloading of the same file".
            // Change files (Ctrl+O opens another page) must start at the top -- otherwise the new document stops in half-stop.
            // The location must be read before page_destroy and destroyed after the old page scroll_y is gone.
            // 阶段15：只在"同一个文件重载"时保留滚动位置。
            // 换文件（Ctrl+O 打开另一页）必须从顶上开始——否则新文档莫名其妙停在半截。
            // 位置要在 page_destroy 之前读，销毁后旧 page 的 scroll_y 就没了。
            int keep_scroll = (strcmp(use, cur_path) == 0) ? page_scroll_y(page) : 0;
            int was_reload  = want_reload && !g_pick_path[0];
            // Stage 35: Scripts inside the page will run in page_create, history.length at that moment
            // When you see the right number of document levels, you figure out how much this page will be.
            // 阶段35：页内脚本在 page_create 里就会跑，history.length 要在那一刻
            // 就看到正确的文档级条数，所以先算出"这一页建成后会是多少"传进去。
            int anticipated = tabs[tab_active].hist_count;
            if(fresh_tab_pending)
            {
                // Phase 36: Empty label first loaded, hist_count or 0; just as one was built.
                // 阶段36：空标签第一次载入，hist_count 还是 0；建成后恰好压一条。
                anticipated = 1;
            }
            else if(!hist_hop && !was_reload && use && use[0])
            {
                if(nav_replace_pending) anticipated = tabs[tab_active].hist_index + 1;
                else anticipated = tabs[tab_active].hist_index + 2;
                if(anticipated > 16) anticipated = 16;
            }
            char       *nh  = NULL;
            // Blank Label (cur_path is empty) Reload = Recreate a page with an empty page and cannot read the disk with an empty path
            // 空白标签（cur_path 为空）重载 = 重新造一页内置空白页，不能拿空路径去读盘
            page_t     *np  = (use && use[0]) ? load_page_doc(use, buf_w, buf_h, parser,
                                                              g_pick_document_url[0] ? g_pick_document_url : NULL,
                                                              anticipated, &nh)
                                             : make_blank_page(buf_w, buf_h, parser, &nh);
            if(np)
            {
                page_destroy(page);
                free(html);
                page = np;
                html = nh;
                snprintf(cur_path, sizeof cur_path, "%s", use);
                tabs[tab_active].page = page;
                tabs[tab_active].html = html;
                snprintf(tabs[tab_active].path, sizeof tabs[tab_active].path, "%s", use);
                // Stage 35: Maintenance of the label document stack.
                // Hist_hop = cross-document back/forward, index has been moved at consumption and is no longer laminated;
                // Was_reload = Reload, replace current article URL (maintain query/hash), move forward retain;
                // The rest = New Navigator, Assign Wall / Replace replaces the current article and stops moving forward.
                // 阶段35：维护标签的文档栈。
                // hist_hop   = 跨文档 back/forward，index 已在消费时移好，不再压栈；
                // was_reload = 重载，替换当前条 URL（保住 query/hash），前进条保留；
                // 其余       = 新导航，assign 压栈 / replace 替换当前条并截断前进。
                if(hist_hop)
                {
                    hist_hop = 0;
                }
                else if(use && use[0])
                {
                    char entered[2048];
                    const char *hu = g_pick_document_url[0] ? g_pick_document_url : NULL;
                    if(!hu || !hu[0])
                    {
                        doc_url_for_path(use, entered, (int) sizeof entered);
                        hu = entered;
                    }
                    if(was_reload) hist_replace_current(&tabs[tab_active], hu);
                    else hist_push(&tabs[tab_active], hu, nav_replace_pending);
                }
                page_set_doc_history_len(page, tabs[tab_active].hist_count);
                over_ui = 0;
                // Restoring position to walk page_scroll_to : grab, mark, send scroll is done in one place.
                // When the new document is shorter than the old document, it will trap itself to maximum value and will not stop outside the document.
                // 恢复位置要走 page_scroll_to：夹取、标脏、给 JS 派发 scroll 都由它一处完成。
                // 新文档比旧文档矮时它会自己夹到最大值，不会停在文档外。
                if(keep_scroll > 0)
                {
                    page_scroll_to(page, keep_scroll);
                    fprintf(stderr, "[main] 已恢复滚动位置 %d px（新文档高度 %d px，实际 %d px）\n",
                            keep_scroll, page_document_height(page), page_scroll_y(page));
                }
                if(ui_ready) ui_set_status(page_document_height(page), page_scroll_y(page), buf_h);
                page_invalidate(page);
                dirty = 1;
                apply_window_title(win, page, title);
                snprintf(last_title, sizeof last_title, "%s", page_title(page));
                fprintf(stderr, "[main] 已切换页面：%s（文档高度 %d px）\n", cur_path,
                        page_document_height(page));
            }
            g_pick_path[0] = '\0';
            g_pick_document_url[0] = '\0';
            want_reload    = 0;
            nav_replace_pending = 0;
            hist_hop = 0;
            fresh_tab_pending = 0;
        }

        // Stage 15, three: labels added and deleted - only this part of the program is used.
        // The order is"to turn on/to switch off/to switch"and when the last label is closed, a blank page is added.
        // So the page must have pointed to a living page before the next rendering.
        // 阶段15 第三片：标签增删切 —— 全程序只有这一段动 tabs[]。
        // 顺序是"先开/后关/再切换"，关完最后一个标签会补一页空白页，
        // 所以下面渲染之前 page 一定指向一个活着的页面。
        if(want_cycle != 0 && tab_count > 1)
        {
            int next = (tab_active + (want_cycle > 0 ? 1 : tab_count - 1)) % tab_count;
            tab_click = next;
        }
        want_cycle = 0;

        // Phase 36: `<a target="_blank">` - Insert a blank label on the right side of the current label and cut it;
        // Objective URL Write g_pick_path / g_pick_document_url with the next frame contained in the only reconstruction section.
        // The new label hist_count starts from 0 and loads with anticipated = 1, the first article of history is it.
        // 阶段36：`<a target="_blank">` —— 在当前标签右侧插一个空白标签并切过去；
        // 目标 URL 写进 g_pick_path / g_pick_document_url，下一帧由唯一的重建段载入。
        // 新标签的 hist_count 从 0 开始，载入时 anticipated=1，历史条第一条就是它。
        if(new_tab_pending)
        {
            new_tab_pending = 0;
            if(tab_count >= TAB_MAX)
            {
                fprintf(stderr, "[main] 标签已满（上限 %d 个），target=_blank 未打开\n", TAB_MAX);
            }
            else if(g_pick_path[0] || !doc_target_for_url(new_tab_url, g_pick_path, (int) sizeof g_pick_path))
            {
                fprintf(stderr, "[main] target=_blank 目标不是可载入的文档 URL：%s\n", new_tab_url);
            }
            else
            {
                char   *nh = NULL;
                page_t *np = make_blank_page(buf_w, buf_h, parser, &nh);
                if(np && tab_insert(tabs, &tab_count, tab_active + 1, np, nh, ""))
                {
                    tab_active++;
                    page = np;
                    html = nh;
                    cur_path[0] = '\0';
                    snprintf(g_pick_document_url, sizeof g_pick_document_url, "%s", new_tab_url);
                    fresh_tab_pending = 1;
                    over_ui = 0;
                    page_invalidate(page);
                    apply_window_title(win, page, title);
                    snprintf(last_title, sizeof last_title, "%s", page_title(page));
                    dirty = 1;
                    tab_click = -1;
                    fprintf(stderr, "[main] 已开新标签 %d/%d（target=_blank），下一帧载入 %s\n",
                            tab_active + 1, tab_count, new_tab_url);
                }
                else if(np)
                {
                    page_destroy(np);
                    free(nh);
                    g_pick_path[0] = '\0';
                }
            }
        }

        if(want_new_tab)
        {
            want_new_tab = 0;
            if(tab_count >= TAB_MAX)
            {
                fprintf(stderr, "[main] 标签已满（上限 %d 个），不再新建\n", TAB_MAX);
            } else
            {
                char   *nh = NULL;
                page_t *np = make_blank_page(buf_w, buf_h, parser, &nh);
                if(np)
                {
                    if(tab_insert(tabs, &tab_count, tab_active + 1, np, nh, ""))
                    {
                        tab_click = tab_active + 1;
                        fprintf(stderr, "[main] 新建标签（共 %d 个）\n", tab_count);
                    } else
                    {
                        page_destroy(np);
                        free(nh);
                    }
                }
            }
        }

        if(drop_pending)
        {
            drop_pending = 0;

            // Let's see if the drop point is an upload area; it's not the old rule that makes HTML a new label.
            // 先看落点是不是上传区；不是才按老规矩把 HTML 开成新标签。
            int   dw = 0, dh = 0;
            float dsx = 1.0f, dsy = 1.0f;
            SDL_GetWindowSize(win, &dw, &dh);
            if(dw > 0 && dh > 0 && buf_w > 0 && buf_h > 0)
            {
                dsx = (float) buf_w / (float) dw;
                dsy = (float) buf_h / (float) dh;
            }
            int dx = (int) (drop_x * dsx);
            int dy = (int) (drop_y * dsy);
            if(page_drop_file(page, drop_path, dx, dy - (ui_ready ? ui_bar_height() : 0)))
            {
                fprintf(stderr, "[main] 拖入的文件已交给上传控件：%s\n", drop_path);
                dirty = 1;
            } else if(tab_count >= TAB_MAX)
            {
                fprintf(stderr, "[main] 标签已满（上限 %d 个），拖入的文件改用当前标签打开\n", TAB_MAX);
                // The next frame goes that way.
                // 下一帧走重载那条路
                snprintf(g_pick_path, sizeof g_pick_path, "%s", drop_path);
                g_pick_document_url[0] = '\0';
            } else
            {
                char   *nh = NULL;
                page_t *np = load_page(drop_path, buf_w, buf_h, parser, &nh);
                if(np)
                {
                    if(tab_insert(tabs, &tab_count, tab_active + 1, np, nh, drop_path))
                    {
                        tab_click = tab_active + 1;
                        fprintf(stderr, "[main] 拖入的文件已开成新标签（共 %d 个）\n", tab_count);
                    } else
                    {
                        page_destroy(np);
                        free(nh);
                    }
                }
            }
            drop_path[0] = '\0';
        }

        if(tab_close >= 0 && tab_close < tab_count)
        {
            int na = tab_remove(tabs, &tab_count, tab_close, tab_active);
            if(na < 0)
            {
                // The last label was closed: a blank page was added and the window was not left with the shell
                // 最后一个标签被关了：补一页空白页，窗口不至于只剩外壳
                char   *nh = NULL;
                page_t *np = make_blank_page(buf_w, buf_h, parser, &nh);
                if(np && tab_insert(tabs, &tab_count, 0, np, nh, ""))
                {
                    na = 0;
                    fprintf(stderr, "[main] 最后一个标签被关 → 自动新建一张空白页\n");
                } else if(np)
                {
                    page_destroy(np);
                    free(nh);
                }
            }
            if(na >= 0)
            {
                tab_active = na;
                tab_click  = -1;
                page       = tabs[tab_active].page;
                html       = tabs[tab_active].html;
                snprintf(cur_path, sizeof cur_path, "%s", tabs[tab_active].path);
                over_ui = 0;
                page_invalidate(page);
                apply_window_title(win, page, title);
                snprintf(last_title, sizeof last_title, "%s", page_title(page));
                dirty = 1;
                fprintf(stderr, "[main] 关闭标签 → 剩 %d 个，当前是第 %d 个（%s）\n", tab_count,
                        tab_active + 1, cur_path[0] ? cur_path : "空白页");
            }
        }

        if(tab_click >= 0 && tab_click < tab_count && tab_click != tab_active)
        {
            tab_active = tab_click;
            page       = tabs[tab_active].page;
            html       = tabs[tab_active].html;
            snprintf(cur_path, sizeof cur_path, "%s", tabs[tab_active].path);
            over_ui = 0;
            page_invalidate(page);
            apply_window_title(win, page, title);
            snprintf(last_title, sizeof last_title, "%s", page_title(page));
            dirty = 1;
            if(ui_ready) ui_set_status(page_document_height(page), page_scroll_y(page), buf_h);
            fprintf(stderr, "[main] 切到标签 %d/%d：%s（文档高度 %d px）\n", tab_active + 1, tab_count,
                    cur_path[0] ? cur_path : "空白页", page_document_height(page));
        }

        // Phase 23 First: A drawer is open and a new log (or an active page has just been cut) has been produced and synchronized once.
        // Version numbers are maintained by the page layer; the pointer changes when cutting a page, even if the version number is the same.
        // 阶段23 第一片：抽屉开着且页面产出了新日志（或刚切了活动页），同步一次。
        // 版本号由页面层维护；切页时指针变了，即便版本号相同也要重新拉。
        if(ui_ready && console_open && (console_page != page || console_version != page_console_version(page)))
        {
            console_version = page_console_version(page);
            console_page    = page;
            console_to_ui(page, 1);
            dirty = 1;
        }

        // Phase 15: Window title and `document.title` go.
        // Put it on every frame instead of"JS"and turn back on every change SDL": the page level does not know the window (R2),
        // And this covers the"script run to the headline."
        // 阶段15：窗口标题跟 `document.title` 走。
        // 放在每帧一次而不是"JS 每次改就回调 SDL"：页面层不认识窗口（R2），
        // 而且这样连"脚本跑完标题才定"的载入时序也一起覆盖了。
        {
            const char *want_title = page_title(page);
            if(strcmp(want_title, last_title) != 0)
            {
                snprintf(last_title, sizeof last_title, "%s", want_title);
                apply_window_title(win, page, title);
                fprintf(stderr, "[main] 窗口标题更新为：%s\n",
                        want_title[0] ? want_title : title);
            }
        }

        // Stage 15: Label content follows the page title.
        // One time per frame, match in the shell (heading unchanged) so JS reset document.title
        // Then the label name and the window title are changed in the same frame.
        // 阶段15 第三片：标签条内容跟着页面标题走。
        // 每帧调一次、壳里自己比对（标题没变就不重排），这样 JS 改 document.title
        // 之后标签名和窗口标题是同一帧变的。
        if(ui_ready && tab_count > 0)
        {
            const char *titles[TAB_MAX];
            for(int i = 0; i < tab_count; ++i) titles[i] = page_title(tabs[i].page);
            ui_set_tabs(tab_count, tab_active, titles);
        }

        int pw = 0, ph = 0;
        SDL_GetWindowSizeInPixels(win, &pw, &ph);
        if(pw > 0 && ph > 0 && (pw != buf_w || ph != buf_h))
        {
            buf_w = pw;
            buf_h = ph;
            uint32_t *np = (uint32_t *) realloc(pixels, (size_t) buf_w * (size_t) buf_h * 4);
            if(np)
            {
                pixels = np;
                SDL_DestroyTexture(tex);
                tex = SDL_CreateTexture(ren, SDL_PIXELFORMAT_RGBA32, SDL_TEXTUREACCESS_STREAMING, buf_w, buf_h);
                page_set_viewport(page, buf_w, buf_h);
                // Stage 15, three: **All labels** will have to be changed.
                // The page is also lined with old widths and scroll bars.
                // 阶段15 第三片：**所有标签**的视口都要跟着改，否则切回去时
                // 那一页还按旧宽度换行、滚动条也不对。
                for(int i = 0; i < tab_count; ++i)
                    if(tabs[i].page && tabs[i].page != page) page_set_viewport(tabs[i].page, buf_w, buf_h);
            }
            page_invalidate(page);
            if(ui_ready) ui_set_bounds(buf_w, buf_h);
            dirty = 1;
        }

        // The cursor follows CSS Cursor goes; multiple moves in the same frame only once. When the pointer is on the shell, it's always an arrow.
        // 光标跟着 CSS cursor 走；同一帧里多次 move 只换一次。指针在外壳上时一律箭头
        int want = over_ui ? 0 : page_cursor(page);
        if(want != cur_id)
        {
            SDL_Cursor *c = (want == 1) ? cur_hand : (want == 2 ? cur_text : cur_arrow);
            if(c) SDL_SetCursor(c);
            fprintf(stderr, "[main] 光标 = %s\n", want == 1 ? "pointer" : (want == 2 ? "text" : "default"));
            cur_id = want;
        }

        // Stage 7: One push per frame JS timer (setTimeout / request AnimationFrame).
        // Engines do not open their own circuits and do not circulate (R12), and time is rotated by the main.
        // 阶段7：每帧推一次 JS 定时器（setTimeout / requestAnimationFrame）。
        // 引擎自己不开线程也不循环（R12），时间由主循环给。
        Uint64 perf_loop0 = SDL_GetTicks();
        if(page_tick(page, (double) SDL_GetTicks())) dirty = 1;
        Uint64 perf_tick = SDL_GetTicks();

        // Phase 5: Crusts = range to be redrawn (page bottom first, shell folded)
        // 阶段5：外壳脏区 = 页面要重画的范围（页面先垫底，外壳再叠上去）
        int ui_need = 0;
        if(ui_ready)
        {
            int ux0 = 0, uy0 = 0, ux1 = 0, uy1 = 0;
            if(ui_take_dirty(&ux0, &uy0, &ux1, &uy1))
            {
                page_invalidate_rect(page, ux0, uy0, ux1 - ux0, uy1 - uy0);
                ui_need = 1;
                dirty   = 1;
            }
        }

        if(dirty && tex)
        {
            // Stage 15: The entire pixels of the page are not to be moved when the panel is expanded (the panel is to be removed).
            // So each frame presses"the panel is open"to reset the top wall height.
            // 阶段15 第二片：面板展开时页面像素整块不可搬（会把面板搬花），
            // 所以每帧按"面板开没开"重设一次顶栏高度。
            if(ui_ready) page_set_top_inset(page, ui_is_open() ? buf_h : ui_bar_height());
            // Stage 4.5: Redraw only dirty areas. Return 0 means that new pixels already exist in the buffer zone and need to be on screen
            // 阶段4.5：只重绘脏区。返回 0 表示缓冲区里已经有新像素，需要上屏
            int rc = page_render_dirty(page, pixels, buf_w, buf_h, buf_w);
            Uint64 perf_after_repaint = SDL_GetTicks();
            // The page redraws = the top bars and the panel in the buffer zone were also covered with pixels.
            // The shell must be highlighted. Phase 7
            // ♪ Repaint the whole page ♪
            // 页面重画 = 缓冲区里顶栏与面板那几块像素也被页面盖掉了，
            // 外壳必须跟着重画一遍。阶段7 实测：js_gap.html 每 250ms 改一次 DOM
            // → 页面整屏重绘 → 开着面板会被页面当场涂掉（面板再也不出现）
            if(rc == 0 && ui_ready) ui_need = 1;
            if(rc == 0 || ui_need)
            {
                if(ui_ready)
                {
                    ui_set_status(page_document_height(page), page_scroll_y(page), buf_h);
                    ui_render(pixels, buf_w, buf_h, buf_w);
                }
                SDL_UpdateTexture(tex, NULL, pixels, buf_w * 4);
                SDL_RenderClear(ren);
                SDL_RenderTexture(ren, tex, NULL, NULL);
                SDL_RenderPresent(ren);
            }
            if(getenv("WEBGLANCE_FRAME_STATS"))
            {
                static Uint64 last_fs = 0;
                Uint64 now_fs = SDL_GetTicks();
                fprintf(stderr, "[main-split] gap=%llums tick=%llums repaint=%llums total=%llums\n",
                        (unsigned long long)(last_fs ? now_fs - last_fs : 0),
                        (unsigned long long)(perf_tick - perf_loop0),
                        (unsigned long long)(perf_after_repaint - perf_tick),
                        (unsigned long long)(now_fs - perf_loop0));
                last_fs = now_fs;
            }
            dirty = 0;
        }
        SDL_Delay(8);
    }

    SDL_DestroyTexture(tex);
    SDL_DestroyRenderer(ren);
    SDL_DestroyWindow(win);
    SDL_DestroyCursor(cur_arrow);
    SDL_DestroyCursor(cur_hand);
    SDL_DestroyCursor(cur_text);
    if(tray_ready) tray_shutdown();
    if(ui_ready) ui_shutdown();
    SDL_Quit();
    free(pixels);
    // Stage 15, three: The page and source code for each label are in tabs[], received individually.
    // Can't write page_destroy (page) -- page points to the tabs[ ].
    // 阶段15 第三片：每个标签的页面与源码都在 tabs[] 里，逐个收。
    // 这里不能再写 page_destroy(page) —— page 指向的就是 tabs[] 里那一份。
    for(int i = 0; i < tab_count; ++i) tab_slot_drop(&tabs[i]);
    return 0;
}
