// Example of webglance embedded in a host.
// Normal Operation: Displays a parent window, fills the client area with the child window created by webglance.dll, and loads index.html.
// --selftest: Does not display the window, loads the page, runs a short message loop, reads the title and executes document.title, and exits with 0 on success.
// --selftest-url: Same as above, but use webglance_navigate to fetch HTTP document.
// --selftest-url-async: Go to webglance_navigate_async and wait until is_loading is cleared before checking.
// --selftest-url-cancel: Immediately cancel after starting asynchronous navigation for slow responses, and verify that the error returns to the UI thread.
// --selftest-url-progress: Capture 256 KB responses and verify that LOAD_PROGRESS receives 100%.
// --selftest-input: Sends mouse/character messages to the child window to verify point-and-click focus, input, and button clicks.
// --selftest-cookie: Verify that document.cookie shares jars, HttpOnly, 302 redirects, and deletions with the network layer.
// --selftest-cookie-read: Read-only echo in a separate process to verify that the cookie is written to disk across processes.
// --capture: Do not display the window, save the current frame of the child window as BMP; --capture-url goes to HTTP.
// This file only depends on the C ABI in include/webglance.h; it proves the path"external host + DLL + sub- HWND",
// Not a browser window launched by webglance.exe itself.
// webglance 嵌入宿主示例。
// 普通运行：显示一个父窗口，把 webglance.dll 创建的子窗口铺满客户区，并加载 index.html。
// --selftest：不显示窗口，加载页面、跑一小段消息循环、读标题并执行 document.title，成功退出 0。
// --selftest-url：同上，但走 webglance_navigate 抓 HTTP 文档。
// --selftest-url-async：走 webglance_navigate_async，等到 is_loading 清零再检查。
// --selftest-url-cancel：对慢响应启动异步导航后立刻取消，验证错误回到 UI 线程。
// --selftest-url-progress：抓 256 KB 响应，验证 LOAD_PROGRESS 收到 100%。
// --selftest-input：向子窗口发鼠标/字符消息，验证点选聚焦、输入和按钮点击。
// --selftest-cookie：验证 document.cookie 与网络层共享 jar、HttpOnly、302 跳转和删除。
// --selftest-cookie-read：另起进程只读回显，验证 cookie 跨进程落盘。
// --capture：不显示窗口，把子窗口当前帧保存为 BMP；--capture-url 走 HTTP。
// 这个文件只依赖 include/webglance.h 的 C ABI；它证明“外部宿主 + DLL + 子 HWND”这条路径，
// 不是 webglance.exe 自己启动的浏览器窗口。

#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#include <shellapi.h>

#include "webglance.h"

#include <cstdio>
#include <cstring>
#include <cstdlib>
#include <string>
#include <vector>

static std::string utf8_from_wide(const wchar_t *text)
{
    if(!text || !text[0]) return std::string();
    int len = WideCharToMultiByte(CP_UTF8, 0, text, -1, nullptr, 0, nullptr, nullptr);
    if(len <= 0) return std::string();
    std::string out((size_t) len, '\0');
    WideCharToMultiByte(CP_UTF8, 0, text, -1, out.data(), len, nullptr, nullptr);
    out.resize((size_t) len - 1);
    return out;
}

static std::wstring wide_from_utf8(const std::string &text)
{
    if(text.empty()) return std::wstring();
    int len = MultiByteToWideChar(CP_UTF8, 0, text.c_str(), -1, nullptr, 0);
    if(len <= 0) return std::wstring();
    std::wstring out((size_t) len, L'\0');
    MultiByteToWideChar(CP_UTF8, 0, text.c_str(), -1, out.data(), len);
    out.resize((size_t) len - 1);
    return out;
}

static std::string absolute_path_utf8(const std::string &path)
{
    std::wstring wide = wide_from_utf8(path);
    wchar_t full[1024];
    DWORD n = GetFullPathNameW(wide.c_str(), (DWORD) (sizeof(full) / sizeof(full[0])), full, nullptr);
    return n > 0 ? utf8_from_wide(full) : path;
}

static bool is_http_url_text(const std::string &text)
{
    return text.compare(0, 7, "http://") == 0 || text.compare(0, 8, "https://") == 0;
}

static webglance_t *g_page = nullptr;
static int           g_selftest = 0;
static int           g_progress_count = 0;
static int           g_progress_percent = -1;
static long long     g_progress_received = 0;
static long long     g_progress_total = 0;

static void on_event(void *user, int type, int code, const char *text)
{
    (void) user;
    const char *name = "?";
    switch(type)
    {
    case WEBGLANCE_EVENT_LOAD_STARTED: name = "load-start"; break;
    case WEBGLANCE_EVENT_LOAD_FINISHED: name = "load-finish"; break;
    case WEBGLANCE_EVENT_TITLE_CHANGED: name = "title"; break;
    case WEBGLANCE_EVENT_CONSOLE: name = "console"; break;
    case WEBGLANCE_EVENT_NAVIGATION: name = "navigate"; break;
    case WEBGLANCE_EVENT_NEW_TAB: name = "new-tab"; break;
    case WEBGLANCE_EVENT_ERROR: name = "error"; break;
    case WEBGLANCE_EVENT_LOAD_PROGRESS:
        name = "progress";
        ++g_progress_count;
        g_progress_percent = code;
        if(text) std::sscanf(text, "%lld/%lld", &g_progress_received, &g_progress_total);
        break;
    default: break;
    }
    std::fprintf(stderr, "[host] %s code=%d %s\n", name, code, text ? text : "");
}

static LRESULT CALLBACK host_proc(HWND hwnd, UINT msg, WPARAM wparam, LPARAM lparam)
{
    switch(msg)
    {
    case WM_SIZE:
        if(g_page && wparam != SIZE_MINIMIZED)
            webglance_resize(g_page, LOWORD(lparam), HIWORD(lparam));
        return 0;
    case WM_DESTROY:
        PostQuitMessage(0);
        return 0;
    }
    return DefWindowProcW(hwnd, msg, wparam, lparam);
}

static HWND make_parent(int width, int height, int visible)
{
    WNDCLASSEXW wc;
    std::memset(&wc, 0, sizeof(wc));
    wc.cbSize        = sizeof(wc);
    wc.lpfnWndProc   = host_proc;
    wc.hInstance     = GetModuleHandleW(nullptr);
    wc.hCursor       = LoadCursor(nullptr, IDC_ARROW);
    wc.hbrBackground = (HBRUSH) (COLOR_WINDOW + 1);
    wc.lpszClassName = L"WebGlanceEmbedHost";
    RegisterClassExW(&wc);

    DWORD style = WS_OVERLAPPEDWINDOW;
    if(!visible) style = WS_POPUP;
    RECT rc = {0, 0, width, height};
    AdjustWindowRect(&rc, style, FALSE);
    return CreateWindowExW(0, wc.lpszClassName, L"webglance embed host", style,
                           80, 80, rc.right - rc.left, rc.bottom - rc.top,
                           nullptr, nullptr, wc.hInstance, nullptr);
}

static void pump_for(DWORD ms)
{
    DWORD end = GetTickCount() + ms;
    while(GetTickCount() < end)
    {
        MSG msg;
        while(PeekMessageW(&msg, nullptr, 0, 0, PM_REMOVE))
        {
            if(msg.message == WM_QUIT) return;
            TranslateMessage(&msg);
            DispatchMessageW(&msg);
        }
        Sleep(1);
    }
}

#pragma pack(push, 1)
struct BmpFileHeader
{
    uint16_t type;
    uint32_t size;
    uint16_t reserved1;
    uint16_t reserved2;
    uint32_t off_bits;
};
struct BmpInfoHeader
{
    uint32_t size;
    int32_t  width;
    int32_t  height;
    uint16_t planes;
    uint16_t bit_count;
    uint32_t compression;
    uint32_t size_image;
    int32_t  x_pels;
    int32_t  y_pels;
    uint32_t clr_used;
    uint32_t clr_important;
};
#pragma pack(pop)

static bool save_bmp(const char *path, int width, int height, const uint32_t *pixels)
{
    FILE *f = _wfopen(wide_from_utf8(path).c_str(), L"wb");
    if(!f) return false;
    BmpFileHeader fh = {0x4D42, 0, 0, 0, 54};
    BmpInfoHeader ih = {40, width, height, 1, 32, 0, (uint32_t) (width * height * 4), 2835, 2835, 0, 0};
    fh.size = 54 + ih.size_image;
    fwrite(&fh, sizeof(fh), 1, f);
    fwrite(&ih, sizeof(ih), 1, f);
    // BMP Default is bottom-up; DIB is top-down, so write the lines in reverse order.
    // BMP 默认 bottom-up；DIB 是 top-down，所以倒着写行。
    for(int y = height - 1; y >= 0; y--)
        fwrite(pixels + (size_t) y * width, sizeof(uint32_t), (size_t) width, f);
    fclose(f);
    return true;
}

static int run_capture(const char *path, const char *out_path, bool remote)
{
    HWND parent = make_parent(1000, 700, 0);
    if(!parent) return 2;

    webglance_options opts;
    std::memset(&opts, 0, sizeof(opts));
    opts.width  = 1000;
    opts.height = 700;
    opts.background = 0xFFFFFFFFu;

    g_page = webglance_create(parent, &opts, on_event, nullptr);
    if(!g_page) return 3;
    int load_rc = remote ? webglance_navigate(g_page, path) : webglance_load_file(g_page, path);
    if(load_rc != 0)
    {
        std::fprintf(stderr, "[host] capture load failed: %s\n", webglance_last_error(g_page));
        webglance_destroy(g_page);
        g_page = nullptr;
        DestroyWindow(parent);
        return 4;
    }
    pump_for(1200);

    HWND child = (HWND) webglance_hwnd(g_page);
    webglance_repaint(g_page);
    pump_for(100);

    RECT rc;
    GetClientRect(child, &rc);
    int width = rc.right - rc.left;
    int height = rc.bottom - rc.top;

    HDC screen = GetDC(child);
    HDC mem = CreateCompatibleDC(screen);
    BITMAPINFO bi;
    std::memset(&bi, 0, sizeof(bi));
    bi.bmiHeader.biSize        = sizeof(BITMAPINFOHEADER);
    bi.bmiHeader.biWidth       = width;
    bi.bmiHeader.biHeight      = -height;
    bi.bmiHeader.biPlanes      = 1;
    bi.bmiHeader.biBitCount    = 32;
    bi.bmiHeader.biCompression = BI_RGB;

    void *bits = nullptr;
    HBITMAP dib = CreateDIBSection(screen, &bi, DIB_RGB_COLORS, &bits, nullptr, 0);
    HGDIOBJ old = SelectObject(mem, dib);
    SendMessageW(child, WM_PRINTCLIENT, (WPARAM) mem, PRF_CLIENT);

    bool saved = save_bmp(out_path, width, height, reinterpret_cast<const uint32_t *>(bits));
    SelectObject(mem, old);
    DeleteObject(dib);
    DeleteDC(mem);
    ReleaseDC(child, screen);

    std::printf("capture=%s width=%d height=%d saved=%d\n", out_path, width, height, saved ? 1 : 0);
    webglance_destroy(g_page);
    g_page = nullptr;
    DestroyWindow(parent);
    return saved ? 0 : 6;
}

static bool eval_rect(webglance_t *page, const char *js, int *x, int *y)
{
    char out[256] = {0};
    char err[256] = {0};
    if(webglance_eval(page, js, out, (int) sizeof(out), err, (int) sizeof(err)) != 0) return false;
    int left = 0, top = 0, width = 0, height = 0;
    if(std::sscanf(out, "%d %d %d %d", &left, &top, &width, &height) != 4) return false;
    *x = left + width / 2;
    *y = top + height / 2;
    return true;
}

static void click_child(HWND child, int x, int y)
{
    SendMessageW(child, WM_MOUSEMOVE, 0, MAKELPARAM(x, y));
    SendMessageW(child, WM_LBUTTONDOWN, MK_LBUTTON, MAKELPARAM(x, y));
    SendMessageW(child, WM_LBUTTONUP, 0, MAKELPARAM(x, y));
}

static int run_selftest_input(void)
{
    HWND parent = make_parent(900, 600, 0);
    if(!parent) return 2;

    webglance_options opts;
    std::memset(&opts, 0, sizeof(opts));
    opts.width  = 900;
    opts.height = 600;
    opts.background = 0xFFFFFFFFu;

    g_page = webglance_create(parent, &opts, on_event, nullptr);
    if(!g_page)
    {
        DestroyWindow(parent);
        return 3;
    }

    const char *html =
        "<!doctype html><html><head><style>"
        "input{position:absolute;left:40px;top:40px;width:240px;height:36px}"
        "button{position:absolute;left:40px;top:100px;width:120px;height:36px}"
        "</style></head><body>"
        "<input id=\"name\" value=\"\">"
        "<button id=\"btn\" onclick=\"document.getElementById('out').textContent='clicked'\">go</button>"
        "<p id=\"out\">idle</p></body></html>";
    if(webglance_load_html(g_page, html, nullptr, "https://embed.test/input") != 0)
    {
        webglance_destroy(g_page);
        g_page = nullptr;
        DestroyWindow(parent);
        return 4;
    }
    pump_for(200);
    HWND child = (HWND) webglance_hwnd(g_page);

    int x = 0, y = 0;
    int rect_ok = eval_rect(g_page,
        "var r=document.getElementById('name').getBoundingClientRect();"
        "Math.round(r.left)+' '+Math.round(r.top)+' '+Math.round(r.width)+' '+Math.round(r.height)",
        &x, &y);
    int clicked = 0;
    if(rect_ok)
    {
        click_child(child, x, y);
        pump_for(80);
        SendMessageW(child, WM_CHAR, 'a', 0);
        SendMessageW(child, WM_CHAR, 'b', 0);
        pump_for(80);
        clicked = 1;
    }

    char state[256] = {0};
    char serr[256] = {0};
    int  state_rc = webglance_eval(g_page,
        "(document.getElementById('name').value||'')+'|'+(document.activeElement?document.activeElement.id:'')",
        state, (int) sizeof(state), serr, (int) sizeof(serr));
    int text_ok = clicked && state_rc == 0 && std::strcmp(state, "ab|name") == 0;

    int bx = 0, by = 0;
    int button_rect = eval_rect(g_page,
        "var r=document.getElementById('btn').getBoundingClientRect();"
        "Math.round(r.left)+' '+Math.round(r.top)+' '+Math.round(r.width)+' '+Math.round(r.height)",
        &bx, &by);
    if(button_rect)
    {
        char hit[256] = {0};
        char herr[256] = {0};
        std::string hit_js =
            "var e=document.elementFromPoint(" + std::to_string(bx) + "," + std::to_string(by) +
            ");e?(e.id||e.tagName):'none'";
        webglance_eval(g_page, hit_js.c_str(), hit, (int) sizeof(hit), herr, (int) sizeof(herr));
        std::printf("button-center=%d,%d hit=%s\n", bx, by, hit[0] ? hit : herr);
        click_child(child, bx, by);
        pump_for(80);
    }
    char out_text[256] = {0};
    int  out_rc = webglance_eval(g_page, "document.getElementById('out').textContent",
                                 out_text, (int) sizeof(out_text), serr, (int) sizeof(serr));
    int button_ok = button_rect && out_rc == 0 && std::strcmp(out_text, "clicked") == 0;

    std::printf("input-rect=%s click=%d state=%s\n", rect_ok ? "ok" : "FAIL", clicked,
                state_rc == 0 ? state : serr);
    std::printf("button-rect=%s out=%s\n", button_rect ? "ok" : "FAIL",
                out_rc == 0 ? out_text : serr);
    std::printf("check input-text=%s\n", text_ok ? "ok" : "FAIL");
    std::printf("check input-button=%s\n", button_ok ? "ok" : "FAIL");

    webglance_destroy(g_page);
    g_page = nullptr;
    DestroyWindow(parent);
    return (text_ok && button_ok) ? 0 : 5;
}

static int run_selftest_frame()
{
    HWND parent = make_parent(1000, 700, 0);
    if(!parent) return 2;

    webglance_options opts;
    std::memset(&opts, 0, sizeof(opts));
    opts.width       = 1000;
    opts.height      = 700;
    opts.background  = 0xFFFFFFFFu;

    g_page = webglance_create(parent, &opts, on_event, nullptr);
    if(!g_page)
    {
        DestroyWindow(parent);
        return 3;
    }

    const char *html =
        R"HTML(<!doctype html><html><head><meta charset='utf-8'><title>frame-selftest</title>
<style>body{margin:0}iframe{position:absolute;left:20px;top:20px;width:400px;height:300px;border:0}</style>
</head><body>
<iframe id='f1' width='400' height='300' srcdoc="&lt;!doctype html&gt;&lt;html&gt;&lt;body style='margin:0'&gt;
&lt;button id='b' style='position:absolute;left:20px;top:20px;width:120px;height:36px'
onclick='document.getElementById(&quot;out&quot;).textContent=&quot;child-click&quot;'&gt;go&lt;/button&gt;
&lt;input id='inp' style='position:absolute;left:20px;top:70px;width:200px;height:30px'&gt;
&lt;div id='out' style='position:absolute;left:20px;top:120px'&gt;idle&lt;/div&gt;
&lt;/body&gt;&lt;/html&gt;"></iframe>
<div id='out'>idle</div></body></html>)HTML";

    if(webglance_load_html(g_page, html, nullptr, "file:///C:/webglance/selftest-frame.html") != 0)
    {
        webglance_destroy(g_page);
        g_page = nullptr;
        DestroyWindow(parent);
        return 4;
    }
    pump_for(400);

    int left = 0, top = 0;
    int rect_ok = eval_rect(g_page,
        "var r=document.getElementById('f1').getBoundingClientRect();"
        "Math.round(r.left)+' '+Math.round(r.top)+' '+Math.round(r.width)+' '+Math.round(r.height)",
        &left, &top);

    // Stage 50: eval_rect Internally, left/top will be changed to the center point, and the original geometry will be retrieved separately again.
    // Prevent future misidentification of 220,170 as an offset. iframe CSS left/top=20, width/height=400/300.
    // 阶段50：eval_rect 内部会把 left/top 换成中心点，单独再取一次原始几何，
    // 防止以后又把 220,170 误判成偏移。iframe CSS left/top=20，width/height=400/300。
    char raw_rect[128] = {0};
    char raw_err[128]  = {0};
    webglance_eval(g_page,
        "var r=document.getElementById('f1').getBoundingClientRect();"
        "Math.round(r.left)+' '+Math.round(r.top)+' '+Math.round(r.width)+' '+Math.round(r.height)",
        raw_rect, (int) sizeof(raw_rect), raw_err, (int) sizeof(raw_err));
    int gl = 0, gt = 0, gw = 0, gh = 0;
    std::sscanf(raw_rect, "%d %d %d %d", &gl, &gt, &gw, &gh);
    int geom_ok = (gl == 20 && gt == 20 && gw == 400 && gh == 300);
    std::printf("frame-geom=%s raw=%s\n", geom_ok ? "ok" : "FAIL", raw_rect);

    char cr[256]  = {0};
    char cerr[256] = {0};
    int  crc = webglance_eval(g_page,
        R"JS(var f=document.getElementById('f1');f.contentWindow.eval("JSON.stringify((function(){var r=document.getElementById('b').getBoundingClientRect();return [Math.round(r.left),Math.round(r.top),Math.round(r.width),Math.round(r.height)];})())"))JS",
        cr, (int) sizeof(cr), cerr, (int) sizeof(cerr));
    int cl = 0, ct = 0, cw = 0, ch = 0;
    if(crc != 0 || std::sscanf(cr, "[%d,%d,%d,%d]", &cl, &ct, &cw, &ch) != 4 ||
        cw <= 0 || ch <= 0)
    {
        std::printf("child-rect=%s err=%s\n", crc == 0 ? cr : "FAIL", cerr);
        rect_ok = 0;
    }

    HWND child = (HWND) webglance_hwnd(g_page);
    // The iframe is fixed at left/top=20 in CSS. frame_at is also targeted based on this box; do not use it.
    // Get the iframe result of BoundingClientRect, which is not reliable at an early stage with the rendering box.
    // iframe 在 CSS 里固定 left/top=20，frame_at 也按这个盒子命中；不要用
    // getBoundingClientRect 的 iframe 结果，它和渲染盒子在早期阶段并不可靠。
    if(rect_ok) click_child(child, 20 + cl + cw / 2, 20 + ct + ch / 2);
    pump_for(200);

    char text[256] = {0};
    char err[256]  = {0};
    int  rc = webglance_eval(g_page,
        "var f=document.getElementById('f1');"
        "var d=f?f.contentDocument:null;"
        "d?d.getElementById('out').textContent:'no-doc'",
        text, (int) sizeof(text), err, (int) sizeof(err));
    std::printf("frame-rect=%s click=1 child-out=%s\n", rect_ok ? "ok" : "FAIL", rc == 0 ? text : err);
    int ok = geom_ok && rect_ok && rc == 0 && std::strcmp(text, "child-click") == 0;

    // Subframe input: Click"Input"(subframe local 20, 70, 200×30), then send two WM_CHAR.
    // 子帧输入：点 input（子帧本地 20,70，200×30），再发两个 WM_CHAR。
    char ivalue[256] = {0};
    if(rect_ok)
    {
        click_child(child, 20 + 20 + 100, 20 + 70 + 15);
        pump_for(80);
        SendMessageW(child, WM_CHAR, 'a', 0);
        SendMessageW(child, WM_CHAR, 'b', 0);
        pump_for(120);
        int irc = webglance_eval(g_page,
            "var f=document.getElementById('f1');var d=f?f.contentDocument:null;"
            "var i=d?d.getElementById('inp'):null;i?i.value:'no-input'",
            ivalue, (int) sizeof(ivalue), err, (int) sizeof(err));
        std::printf("frame-input=%s\n", irc == 0 ? ivalue : err);
        ok = ok && irc == 0 && std::strcmp(ivalue, "ab") == 0;
    }

    webglance_destroy(g_page);
    g_page = nullptr;
    DestroyWindow(parent);
    return ok ? 0 : 5;
}

static int run_selftest_frame_dynamic(void)
{
    HWND parent = make_parent(1000, 700, 0);
    if(!parent) return 2;
    webglance_options opts;
    std::memset(&opts, 0, sizeof(opts));
    opts.width = 1000;
    opts.height = 700;
    opts.background = 0xFFFFFFFFu;
    g_page = webglance_create(parent, &opts, on_event, nullptr);
    if(!g_page)
    {
        DestroyWindow(parent);
        return 3;
    }
    if(webglance_load_html(g_page, "<!doctype html><html><body><div id='host'>seed</div></body></html>", nullptr,
                           "file:///C:/webglance/selftest-frame-dynamic.html") != 0)
    {
        webglance_destroy(g_page);
        DestroyWindow(parent);
        return 4;
    }
    auto tick_for = [](int ms) {
        DWORD end = GetTickCount() + (DWORD) ms;
        while(GetTickCount() < end)
        {
            webglance_tick(g_page, (double) GetTickCount64());
            pump_for(5);
        }
    };
    char out[512] = {0};
    char err[256] = {0};
    int  ok = 1;

    // Dynamic addition: srcdoc iframe.
    // 动态新增：srcdoc 子帧。
    webglance_eval(g_page,
        R"JS(var f=document.createElement('iframe');f.id='d1';f.setAttribute('width','300');
        f.setAttribute('height','200');f.setAttribute('srcdoc','<body><div id="x">one</div></body>');
        document.body.appendChild(f);'created')JS",
        out, (int) sizeof(out), err, (int) sizeof(err));
    tick_for(300);
    webglance_eval(g_page,
        "var f=document.getElementById('d1');var d=f&&f.contentDocument;"
        "d?d.getElementById('x').textContent:'no-doc'", out, (int) sizeof(out), err, (int) sizeof(err));
    std::printf("dynamic-create=%s\n", out);
    ok = ok && std::strcmp(out, "one") == 0;

    // Dynamically change srcdoc: The same iframe record is retained, and the sub-page is reloaded.
    // 动态改 srcdoc：同一个 iframe 记录保留，子 page 重载。
    webglance_eval(g_page,
        R"JS(var f=document.getElementById('d1');f.setAttribute('srcdoc','<body><div id="x">two</div></body>');'changed')JS",
        out, (int) sizeof(out), err, (int) sizeof(err));
    tick_for(300);
    webglance_eval(g_page,
        "var f=document.getElementById('d1');var d=f&&f.contentDocument;"
        "d?d.getElementById('x').textContent:'no-doc'", out, (int) sizeof(out), err, (int) sizeof(err));
    std::printf("dynamic-srcdoc=%s\n", out);
    ok = ok && std::strcmp(out, "two") == 0;

    // Dynamic removal: Child page destroyed, window.length back to 0.
    // 动态移除：子 page 销毁，window.length 回到 0。
    webglance_eval(g_page, "document.getElementById('d1').remove();'removed'", out, (int) sizeof(out), err,
                   (int) sizeof(err));
    tick_for(300);
    webglance_eval(g_page, "String(document.querySelectorAll('iframe').length)+'|'+String(window.length)", out,
                   (int) sizeof(out), err, (int) sizeof(err));
    std::printf("dynamic-remove=%s\n", out);
    ok = ok && std::strcmp(out, "0|0") == 0;

    // Sandbox without allow-same-origin: contentDocument must be null;
    // Readable only with allow-same-origin.
    // sandbox 无 allow-same-origin：contentDocument 必须是 null；
    // 带 allow-same-origin 时才可读。
    webglance_eval(g_page,
        R"JS(var f=document.createElement('iframe');f.id='s1';f.setAttribute('sandbox','allow-scripts');
        f.setAttribute('srcdoc','<body><div id="x">opaque</div></body>');document.body.appendChild(f);'s1')JS",
        out, (int) sizeof(out), err, (int) sizeof(err));
    tick_for(250);
    webglance_eval(g_page, "String(document.getElementById('s1').contentDocument)", out, (int) sizeof(out), err,
                   (int) sizeof(err));
    std::printf("sandbox-opaque=%s\n", out);
    ok = ok && std::strcmp(out, "null") == 0;

    webglance_eval(g_page,
        R"JS(var f=document.createElement('iframe');f.id='s2';
        f.setAttribute('sandbox','allow-scripts allow-same-origin');
        f.setAttribute('srcdoc','<body><div id="x">same</div></body>');document.body.appendChild(f);'s2')JS",
        out, (int) sizeof(out), err, (int) sizeof(err));
    tick_for(250);
    webglance_eval(g_page,
        "var f=document.getElementById('s2');var d=f&&f.contentDocument;"
        "d?d.getElementById('x').textContent:'no-doc'", out, (int) sizeof(out), err, (int) sizeof(err));
    std::printf("sandbox-same-origin=%s\n", out);
    ok = ok && std::strcmp(out, "same") == 0;

    // Sandbox script gate: The<script>in an empty sandbox does not execute; it only executes with allow-scripts.
    // The child page cannot read the parent DOM, so it uses postMessage to send"I executed"back to the parent page.
    // sandbox 脚本闸门：空 sandbox 的 <script> 不执行，allow-scripts 才执行。
    // 子页不能读父 DOM，所以用 postMessage 把"我执行了"送回父页。
    webglance_eval(g_page,
        "window.__sb='';window.addEventListener('message',function(e){window.__sb=String(e.data);});'armed'",
        out, (int) sizeof(out), err, (int) sizeof(err));
    webglance_eval(g_page,
        R"JS(var f=document.createElement('iframe');f.id='s3';f.setAttribute('sandbox','');
        f.setAttribute('srcdoc','<body><script>parent.postMessage("ran","*")</script></body>');
        document.body.appendChild(f);'s3')JS",
        out, (int) sizeof(out), err, (int) sizeof(err));
    tick_for(350);
    webglance_eval(g_page, "String(window.__sb)", out, (int) sizeof(out), err, (int) sizeof(err));
    std::printf("sandbox-no-scripts=%s\n", out);
    ok = ok && std::strcmp(out, "") == 0;

    webglance_eval(g_page,
        R"JS(var f=document.createElement('iframe');f.id='s4';f.setAttribute('sandbox','allow-scripts');
        f.setAttribute('srcdoc','<body><script>parent.postMessage("ran","*")</script></body>');
        document.body.appendChild(f);'s4')JS",
        out, (int) sizeof(out), err, (int) sizeof(err));
    tick_for(350);
    webglance_eval(g_page, "String(window.__sb)", out, (int) sizeof(out), err, (int) sizeof(err));
    std::printf("sandbox-allow-scripts=%s\n", out);
    ok = ok && std::strcmp(out, "ran") == 0;

    // Window.open 's WindowProxy: Top-level page is never null; without allow-popups
    // Must be null in the sandbox subframe.
    // window.open 的 WindowProxy：顶层页永不为 null；没有 allow-popups 的
    // sandbox 子帧里必须为 null。
    webglance_eval(g_page, "var p=window.open();String(p)+'|'+String(p&&p.closed)", out, (int) sizeof(out), err,
                   (int) sizeof(err));
    std::printf("window-open-proxy=%s\n", out);
    ok = ok && std::strcmp(out, "[object Object]|false") == 0;

    webglance_eval(g_page, "window.__sb='';'armed'", out, (int) sizeof(out), err, (int) sizeof(err));
    webglance_eval(g_page,
        R"JS(var f=document.createElement('iframe');f.id='s5';f.setAttribute('sandbox','allow-scripts');
        f.setAttribute('srcdoc','<body><script>parent.postMessage(String(window.open()),"*")</script></body>');
        document.body.appendChild(f);'s5')JS",
        out, (int) sizeof(out), err, (int) sizeof(err));
    tick_for(350);
    webglance_eval(g_page, "String(window.__sb)", out, (int) sizeof(out), err, (int) sizeof(err));
    std::printf("sandbox-no-popups=%s\n", out);
    ok = ok && std::strcmp(out, "null") == 0;

    // Subframe independent scrollbar: Create a 300x200 iframe with content 1200px high;
    // Press the mouse on the parent page and drag it to the bottom on the overlay scrollbar on the right side of the iframe, then read the scrollY of the sub-frame.
    // 子帧独立滚动条：造一个 300x200 的 iframe，内容 1200px 高；
    // 把父页鼠标按在 iframe 右侧 overlay 滚动条上拖到底，读子帧 scrollY。
    webglance_eval(g_page,
        R"JS(var f=document.createElement('iframe');f.id='fsc';f.setAttribute('width','300');
        f.setAttribute('height','200');
        f.setAttribute('srcdoc','<style>body{margin:0}div{height:1200px;background:#dde}</style><div></div>');
        document.body.appendChild(f);'fsc')JS",
        out, (int) sizeof(out), err, (int) sizeof(err));
    tick_for(350);
    char rect[256] = {0};
    webglance_eval(g_page,
        "var r=document.getElementById('fsc').getBoundingClientRect();"
        "Math.round(r.left)+' '+Math.round(r.top)+' '+Math.round(r.width)+' '+Math.round(r.height)",
        rect, (int) sizeof(rect), err, (int) sizeof(err));
    int rx = 0, ry = 0, rw = 0, rh = 0;
    std::sscanf(rect, "%d %d %d %d", &rx, &ry, &rw, &rh);
    std::printf("frame-scroll-rect=%s\n", rect);
    webglance_eval(g_page,
        "var f=document.getElementById('fsc');"
        "f.contentWindow.eval(\"String(document.documentElement.scrollHeight)+'|'+String(window.innerHeight)\")",
        out, (int) sizeof(out), err, (int) sizeof(err));
    std::printf("frame-scroll-doc=%s\n", out);
    std::fflush(stdout);

    HWND child = (HWND) webglance_hwnd(g_page);
    int  bx = rx + rw - 6;
    int  by = ry + 8;
    SendMessageW(child, WM_LBUTTONDOWN, MK_LBUTTON, MAKELPARAM(bx, by));
    SendMessageW(child, WM_MOUSEMOVE, MK_LBUTTON, MAKELPARAM(bx, ry + rh - 6));
    SendMessageW(child, WM_LBUTTONUP, 0, MAKELPARAM(bx, ry + rh - 6));
    tick_for(250);
    webglance_eval(g_page,
        "var f=document.getElementById('fsc');f.contentWindow.eval('String(Math.round(window.scrollY))')", out,
        (int) sizeof(out), err, (int) sizeof(err));
    std::printf("frame-scroll-y=%s\n", out);
    std::fflush(stdout);
    int sy = std::atoi(out);
    ok = ok && sy > 0;

    webglance_destroy(g_page);
    g_page = nullptr;
    DestroyWindow(parent);
    return ok ? 0 : 5;
}

static int run_selftest(const char *path)
{
    HWND parent = make_parent(1000, 700, 0);
    if(!parent)
    {
        std::fprintf(stderr, "[host] selftest: parent window failed\n");
        return 2;
    }

    webglance_options opts;
    std::memset(&opts, 0, sizeof(opts));
    opts.width  = 1000;
    opts.height = 700;
    opts.background = 0xFFFFFFFFu;

    g_page = webglance_create(parent, &opts, on_event, nullptr);
    if(!g_page)
    {
        std::fprintf(stderr, "[host] selftest: webglance_create failed\n");
        DestroyWindow(parent);
        return 3;
    }

    if(webglance_load_file(g_page, path) != 0)
    {
        std::fprintf(stderr, "[host] selftest: load failed: %s\n", webglance_last_error(g_page));
        webglance_destroy(g_page);
        DestroyWindow(parent);
        return 4;
    }

    pump_for(1200);

    const char *title = webglance_title(g_page);
    char        result[512] = {0};
    char        error[512] = {0};
    int         eval_ok = webglance_eval(g_page,
        "JSON.stringify({title:document.title||'',body:(document.body?document.body.textContent.length:0)})",
        result, (int) sizeof(result), error, (int) sizeof(error));
    std::printf("title=%s\n", title ? title : "");
    std::printf("eval=%s\n", eval_ok == 0 ? result : error);
    std::printf("child=%p\n", webglance_hwnd(g_page));

    // Build/index.html does not have<title>. It is normal for the title to be empty. The body must be non-empty to be verified.
    // HTML has been resolved, DOM has been established, QuickJS can read document.body.
    // build/index.html 没有 <title>，标题为空是正常的；必须有非空正文，才能证明
    // HTML 已解析、DOM 已建立、QuickJS 能读到 document.body。
    int body_ok = eval_ok == 0 && result[0] && std::strstr(result, "\"body\":0") == nullptr;
    int ok = body_ok ? 0 : 5;
    std::printf("check body-text=%s\n", body_ok ? "ok" : "FAIL");

    // Evaluation return value: The number must be retrievable.
    // 求值返回值：数字必须能拿回来。
    char num[64] = {0};
    char nerr[256] = {0};
    int  num_ok = webglance_eval(g_page, "1+1", num, (int) sizeof(num), nerr, (int) sizeof(nerr));
    int  num_good = (num_ok == 0 && std::strcmp(num, "2") == 0);
    std::printf("check eval-number=%s (%s)\n", num_good ? "ok" : "FAIL", num_ok == 0 ? num : nerr);
    if(!num_good) ok = 5;

    // Exceptions must return -1 and err must not be empty; it cannot be swallowed as an empty string.
    // 异常必须返回 -1 且 err 非空，不能被吞成空字符串。
    char throw_err[256] = {0};
    int  throw_rc = webglance_eval(g_page, "throw new Error('embed-boom')", nullptr, 0,
                                   throw_err, (int) sizeof(throw_err));
    int  throw_good = (throw_rc == -1 && throw_err[0]);
    std::printf("check eval-error=%s (%s)\n", throw_good ? "ok" : "FAIL", throw_err);
    if(!throw_good) ok = 5;

    // The page viewport must change after zooming.
    // 缩放后页面视口必须跟着变。
    webglance_resize(g_page, 800, 600);
    pump_for(60);
    char dims[128] = {0};
    char derr[256] = {0};
    int  dim_rc = webglance_eval(g_page,
        "document.documentElement.clientWidth+'x'+document.documentElement.clientHeight",
        dims, (int) sizeof(dims), derr, (int) sizeof(derr));
    int  dim_good = (dim_rc == 0 && std::strcmp(dims, "800x600") == 0);
    std::printf("check resize=%s (%s)\n", dim_good ? "ok" : "FAIL", dim_rc == 0 ? dims : derr);
    if(!dim_good) ok = 5;

    // Memory HTML + Title must follow the same page path.
    // 内存 HTML + 标题必须走同一条页面路径。
    const char *inline_html =
        "<!doctype html><html><head><title>inline-title</title></head>"
        "<body><p id=\"x\">inline-body</p></body></html>";
    int inline_rc = webglance_load_html(g_page, inline_html, nullptr, "https://embed.test/inline");
    pump_for(120);
    char inline_title[128] = {0};
    char inline_body[128] = {0};
    char ierr[256] = {0};
    int  inline_eval = webglance_eval(g_page, "document.getElementById('x').textContent",
                                      inline_body, (int) sizeof(inline_body), ierr, (int) sizeof(ierr));
    std::snprintf(inline_title, sizeof(inline_title), "%s", webglance_title(g_page));
    int inline_good = (inline_rc == 0 && std::strcmp(inline_title, "inline-title") == 0 &&
                       inline_eval == 0 && std::strcmp(inline_body, "inline-body") == 0);
    std::printf("check load-html=%s (title=%s body=%s)\n", inline_good ? "ok" : "FAIL",
                inline_title, inline_eval == 0 ? inline_body : ierr);
    if(!inline_good) ok = 5;

    webglance_destroy(g_page);
    g_page = nullptr;
    DestroyWindow(parent);
    return ok;
}

static int run_selftest_url_cancel(const char *url)
{
    HWND parent = make_parent(1000, 700, 0);
    if(!parent) return 2;

    webglance_options opts;
    std::memset(&opts, 0, sizeof(opts));
    opts.width  = 1000;
    opts.height = 700;
    opts.background = 0xFFFFFFFFu;

    g_page = webglance_create(parent, &opts, on_event, nullptr);
    if(!g_page)
    {
        DestroyWindow(parent);
        return 3;
    }

    if(webglance_navigate_async(g_page, url) != 0)
    {
        std::fprintf(stderr, "[host] cancel-selftest: start failed: %s\n", webglance_last_error(g_page));
        webglance_destroy(g_page);
        g_page = nullptr;
        DestroyWindow(parent);
        return 4;
    }
    int cancel_rc = webglance_cancel_navigation(g_page);
    DWORD started = GetTickCount();
    while(webglance_is_loading(g_page) && GetTickCount() - started < 5000)
        pump_for(50);

    const char *err = webglance_last_error(g_page);
    int still_loading = webglance_is_loading(g_page);
    int canceled_ok = cancel_rc == 0 && !still_loading && err && std::strstr(err, "cancel") != nullptr;

    std::printf("url=%s\n", url);
    std::printf("cancel-return=%d\n", cancel_rc);
    std::printf("is-loading-after=%d\n", still_loading);
    std::printf("last-error=%s\n", err[0] ? err : "(empty)");
    std::printf("check url-cancel=%s\n", canceled_ok ? "ok" : "FAIL");

    webglance_destroy(g_page);
    g_page = nullptr;
    DestroyWindow(parent);
    return canceled_ok ? 0 : 5;
}

static int run_selftest_url_progress(const char *url)
{
    HWND parent = make_parent(1000, 700, 0);
    if(!parent) return 2;

    webglance_options opts;
    std::memset(&opts, 0, sizeof(opts));
    opts.width  = 1000;
    opts.height = 700;
    opts.background = 0xFFFFFFFFu;

    g_progress_count = 0;
    g_progress_percent = -1;
    g_progress_received = 0;
    g_progress_total = 0;

    g_page = webglance_create(parent, &opts, on_event, nullptr);
    if(!g_page)
    {
        DestroyWindow(parent);
        return 3;
    }
    if(webglance_navigate_async(g_page, url) != 0)
    {
        std::fprintf(stderr, "[host] progress-selftest: start failed: %s\n", webglance_last_error(g_page));
        webglance_destroy(g_page);
        g_page = nullptr;
        DestroyWindow(parent);
        return 4;
    }
    DWORD started = GetTickCount();
    while(webglance_is_loading(g_page) && GetTickCount() - started < 10000)
        pump_for(30);

    char title[256] = {0};
    char terr[256] = {0};
    int  title_rc = webglance_eval(g_page, "document.title", title, (int) sizeof(title),
                                   terr, (int) sizeof(terr));
    int progress_ok = g_progress_count >= 1 && g_progress_total > 0 &&
                      g_progress_received >= g_progress_total && g_progress_percent == 100;

    std::printf("url=%s\n", url);
    std::printf("progress-count=%d percent=%d bytes=%lld/%lld\n", g_progress_count,
                g_progress_percent, g_progress_received, g_progress_total);
    std::printf("title=%s\n", title_rc == 0 ? title : terr);
    std::printf("check url-progress=%s\n", progress_ok ? "ok" : "FAIL");

    webglance_destroy(g_page);
    g_page = nullptr;
    DestroyWindow(parent);
    return progress_ok ? 0 : 5;
}

static int run_selftest_cookie(const char *url)
{
    HWND parent = make_parent(1000, 700, 0);
    if(!parent) return 2;

    webglance_options opts;
    std::memset(&opts, 0, sizeof(opts));
    opts.width  = 1000;
    opts.height = 700;
    opts.background = 0xFFFFFFFFu;

    g_page = webglance_create(parent, &opts, on_event, nullptr);
    if(!g_page) return 3;
    if(webglance_navigate_async(g_page, url) != 0) return 4;

    DWORD started = GetTickCount();
    while(webglance_is_loading(g_page) && GetTickCount() - started < 6000) pump_for(50);

    // The page script contains three consecutive fetches: Set-Cookie -> 302 Set-Cookie -> Echo. Allow time for the Promise chain.
    // 页面脚本里串了三次 fetch：Set-Cookie -> 302 Set-Cookie -> 回显。给 Promise 链留时间。
    pump_for(3000);

    char doc[2048] = {0};
    char echo[4096] = {0};
    char derr[512] = {0};
    int  doc_rc  = webglance_eval(g_page, "document.cookie", doc, (int) sizeof(doc),
                                  derr, (int) sizeof(derr));
    int  echo_rc = webglance_eval(g_page, "window.__cookie||''", echo, (int) sizeof(echo),
                                  derr, (int) sizeof(derr));

    int doc_js    = doc_rc == 0 && std::strstr(doc, "client=js") != nullptr;
    // HttpOnly Should not be exposed
    // HttpOnly 不该暴露
    int doc_auth  = doc_rc == 0 && std::strstr(doc, "auth=server") != nullptr;
    int echo_js   = echo_rc == 0 && std::strstr(echo, "client=js") != nullptr;
    int echo_auth = echo_rc == 0 && std::strstr(echo, "auth=server") != nullptr;
    int echo_hop  = echo_rc == 0 && std::strstr(echo, "hop=one") != nullptr;

    std::printf("cookie-doc=%s\n", doc);
    std::printf("cookie-echo=%s\n", echo);
    std::printf("check cookie-doc-js=%s\n", doc_js ? "ok" : "FAIL");
    std::printf("check cookie-doc-httponly-hidden=%s\n", (!doc_auth) ? "ok" : "FAIL");
    std::printf("check cookie-echo-js=%s\n", echo_js ? "ok" : "FAIL");
    std::printf("check cookie-echo-httponly-sent=%s\n", echo_auth ? "ok" : "FAIL");
    std::printf("check cookie-echo-redirect=%s\n", echo_hop ? "ok" : "FAIL");

    int ok = doc_js && !doc_auth && echo_js && echo_auth && echo_hop;

    // HttpOnly cookie cannot be overwritten by document.cookie; scripts with the same name should be rejected.
    // HttpOnly cookie 不能被 document.cookie 覆盖；脚本写同名应被拒绝。
    char protect_err[512] = {0};
    webglance_eval(g_page, "document.cookie='auth=evil; Path=/'", nullptr, 0,
                   protect_err, (int) sizeof(protect_err));
    char protect_echo[4096] = {0};
    webglance_eval(g_page, "window.__protect='';fetch('/echo-cookie').then(r=>r.text())"
                           ".then(t=>{window.__protect=t})", nullptr, 0,
                   protect_err, (int) sizeof(protect_err));
    pump_for(800);
    webglance_eval(g_page, "window.__protect||''", protect_echo, (int) sizeof(protect_echo),
                   protect_err, (int) sizeof(protect_err));
    int protected_ok = std::strstr(protect_echo, "auth=server") != nullptr &&
                       std::strstr(protect_echo, "auth=evil") == nullptr;
    std::printf("check cookie-httponly-protect=%s\n", protected_ok ? "ok" : "FAIL");
    if(!protected_ok) ok = 0;

    // The same-key overwrite of regular cookies should take effect (theme dark -> light).
    // 普通 cookie 的同 key 覆盖应当生效（theme dark -> light）。
    char theme_err[512] = {0};
    webglance_eval(g_page, "document.cookie='theme=light; Path=/'", nullptr, 0,
                   theme_err, (int) sizeof(theme_err));
    char theme_echo[4096] = {0};
    webglance_eval(g_page, "window.__theme='';fetch('/echo-cookie').then(r=>r.text())"
                           ".then(t=>{window.__theme=t})", nullptr, 0,
                   theme_err, (int) sizeof(theme_err));
    pump_for(800);
    webglance_eval(g_page, "window.__theme||''", theme_echo, (int) sizeof(theme_echo),
                   theme_err, (int) sizeof(theme_err));
    int theme_ok = std::strstr(theme_echo, "theme=light") != nullptr &&
                   std::strstr(theme_echo, "theme=dark") == nullptr;
    std::printf("check cookie-replace=%s\n", theme_ok ? "ok" : "FAIL");
    if(!theme_ok) ok = 0;

    // Also check the delete path: After writing Max-Age=0, neither the read nor subsequent requests should have a client.
    // 删除路径也验一次：document.cookie 写 Max-Age=0 后，读与后续请求都不该再有 client。
    char delerr[512] = {0};
    webglance_eval(g_page, "document.cookie='client=; Max-Age=0; Path=/'", nullptr, 0,
                   delerr, (int) sizeof(delerr));
    pump_for(1000);
    char doc2[2048] = {0};
    char echo2[4096] = {0};
    int  d2 = webglance_eval(g_page, "document.cookie", doc2, (int) sizeof(doc2),
                             delerr, (int) sizeof(delerr));
    int  e2 = webglance_eval(g_page, "window.__cookie2='';fetch('/echo-cookie').then(r=>r.text())"
                                      ".then(t=>{window.__cookie2=t})", nullptr, 0,
                             delerr, (int) sizeof(delerr));
    (void) e2;
    pump_for(800);
    webglance_eval(g_page, "window.__cookie2||''", echo2, (int) sizeof(echo2),
                   delerr, (int) sizeof(delerr));
    int deleted = d2 == 0 && std::strstr(doc2, "client=") == nullptr &&
                  std::strstr(echo2, "client=") == nullptr;
    std::printf("check cookie-delete=%s\n", deleted ? "ok" : "FAIL");
    if(!deleted) ok = 0;

    webglance_destroy(g_page);
    g_page = nullptr;
    DestroyWindow(parent);
    return ok ? 0 : 5;
}

static int run_selftest_cookie_read(const char *url)
{
    HWND parent = make_parent(1000, 700, 0);
    if(!parent) return 2;

    webglance_options opts;
    std::memset(&opts, 0, sizeof(opts));
    opts.width  = 1000;
    opts.height = 700;
    opts.background = 0xFFFFFFFFu;

    g_page = webglance_create(parent, &opts, on_event, nullptr);
    if(!g_page) return 3;
    if(webglance_navigate_async(g_page, url) != 0) return 4;

    DWORD started = GetTickCount();
    while(webglance_is_loading(g_page) && GetTickCount() - started < 6000) pump_for(50);
    pump_for(1500);

    char doc[2048] = {0};
    char echo[4096] = {0};
    char err[512] = {0};
    int  doc_rc  = webglance_eval(g_page, "document.cookie", doc, (int) sizeof(doc),
                                  err, (int) sizeof(err));
    int  echo_rc = webglance_eval(g_page, "window.__cookie||''", echo, (int) sizeof(echo),
                                  err, (int) sizeof(err));

    int auth_kept  = echo_rc == 0 && std::strstr(echo, "auth=server") != nullptr;
    int hop_kept   = echo_rc == 0 && std::strstr(echo, "hop=one") != nullptr;
    int hidden     = doc_rc == 0 && std::strstr(doc, "auth=server") == nullptr;

    std::printf("cookie-read-doc=%s\n", doc);
    std::printf("cookie-read-echo=%s\n", echo);
    std::printf("check cookie-persist-auth=%s\n", auth_kept ? "ok" : "FAIL");
    std::printf("check cookie-persist-hop=%s\n", hop_kept ? "ok" : "FAIL");
    std::printf("check cookie-persist-httponly=%s\n", hidden ? "ok" : "FAIL");

    int ok = auth_kept && hop_kept && hidden;
    webglance_destroy(g_page);
    g_page = nullptr;
    DestroyWindow(parent);
    return ok ? 0 : 5;
}

static int run_selftest_url(const char *url, const char *expect_href,

                            const char *expect_title, const char *expect_body,
                            bool async_nav)
{
    HWND parent = make_parent(1000, 700, 0);
    if(!parent)
    {
        std::fprintf(stderr, "[host] url-selftest: parent window failed\n");
        return 2;
    }

    webglance_options opts;
    std::memset(&opts, 0, sizeof(opts));
    opts.width  = 1000;
    opts.height = 700;
    opts.background = 0xFFFFFFFFu;

    g_page = webglance_create(parent, &opts, on_event, nullptr);
    if(!g_page)
    {
        std::fprintf(stderr, "[host] url-selftest: webglance_create failed\n");
        DestroyWindow(parent);
        return 3;
    }

    int nav = async_nav ? webglance_navigate_async(g_page, url)
                        : webglance_navigate(g_page, url);
    if(nav != 0)
    {
        std::fprintf(stderr, "[host] url-selftest: navigate failed: %s\n", webglance_last_error(g_page));
        webglance_destroy(g_page);
        g_page = nullptr;
        DestroyWindow(parent);
        return 4;
    }
    if(async_nav)
    {
        DWORD started = GetTickCount();
        while(webglance_is_loading(g_page) && GetTickCount() - started < 5000)
            pump_for(50);
        if(webglance_is_loading(g_page))
        {
            std::fprintf(stderr, "[host] url-selftest: async navigation still loading\n");
            webglance_destroy(g_page);
            g_page = nullptr;
            DestroyWindow(parent);
            return 4;
        }
    }
    else
    {
        pump_for(1200);
    }

    char title[512] = {0};
    char href[1024] = {0};
    char body[512] = {0};
    char body_text[1024] = {0};
    char image[1024] = {0};
    char err[512] = {0};
    int title_rc = webglance_eval(g_page, "document.title", title, (int) sizeof(title),
                                  err, (int) sizeof(err));
    int href_rc = webglance_eval(g_page, "location.href", href, (int) sizeof(href),
                                 err, (int) sizeof(err));
    int body_rc = webglance_eval(g_page, "document.body?document.body.textContent.length:0",
                                 body, (int) sizeof(body), err, (int) sizeof(err));
    int text_rc = webglance_eval(g_page, "document.body?document.body.textContent:''",
                                 body_text, (int) sizeof(body_text), err, (int) sizeof(err));
    int image_rc = webglance_eval(g_page,
        "document.getElementById('pic')?document.getElementById('pic').src:''",
        image, (int) sizeof(image), err, (int) sizeof(err));

    // Relative fetch is direct evidence of base_dir; it only runs when there is actually a relative image on the page.
    // 相对 fetch 是 base_dir 的直接证据；只有页面里真的有相对图片时才跑。
    char relfetch[256] = {0};
    int relfetch_rc = 0;
    if(image_rc == 0 && image[0])
    {
        relfetch_rc = webglance_eval(g_page,
            "window.__relfetch='pending';fetch('pixel.png')"
            ".then(r=>{window.__relfetch=r.status+' '+r.headers.get('content-type')})"
            ".catch(e=>{window.__relfetch='ERR:'+e})",
            nullptr, 0, err, (int) sizeof(err));
        pump_for(400);
        int read_rc = webglance_eval(g_page, "window.__relfetch||'pending'",
                                     relfetch, (int) sizeof(relfetch), err, (int) sizeof(err));
        if(read_rc != 0) relfetch[0] = '\0';
    }

    int href_ok = href_rc == 0 && std::strncmp(href, "http", 4) == 0;
    if(expect_href && expect_href[0] && std::strstr(href, expect_href) == nullptr)
        href_ok = 0;
    int body_ok = body_rc == 0 && std::strcmp(body, "0") != 0;
    if(expect_body && expect_body[0] && std::strstr(body_text, expect_body) == nullptr)
        body_ok = 0;
    int title_ok = title_rc == 0 && title[0] != '\0';
    if(expect_title && expect_title[0] && std::strstr(title, expect_title) == nullptr)
        title_ok = 0;
    // Img.src is URL attribute: The browser returns the absolute URL, and getAttribute is the original text.
    // img.src 是 URL 属性：浏览器返回绝对 URL，getAttribute 才是原文。
    int image_ok = image_rc == 0 &&
                   (image[0] == '\0' ||
                    (std::strncmp(image, "http", 4) == 0 && std::strstr(image, "pixel.png") != nullptr));
    int rel_ok = image_rc == 0 && (image[0] == '\0' ||
                                   (relfetch_rc == 0 && std::strstr(relfetch, "200")));
    int ok = (title_ok && href_ok && body_ok && image_ok && rel_ok) ? 0 : 5;

    std::printf("url=%s\n", url);
    std::printf("title=%s\n", title_rc == 0 ? title : err);
    std::printf("href=%s\n", href_rc == 0 ? href : err);
    std::printf("body-length=%s\n", body_rc == 0 ? body : err);
    std::printf("body-text=%s\n", text_rc == 0 ? body_text : err);
    std::printf("image-src=%s\n", image_rc == 0 ? image : err);
    std::printf("relative-fetch=%s\n", relfetch[0] ? relfetch : "(none)");
    std::printf("check url-title=%s\n", title_ok ? "ok" : "FAIL");
    std::printf("check url-href=%s\n", href_ok ? "ok" : "FAIL");
    std::printf("check url-body=%s\n", body_ok ? "ok" : "FAIL");
    std::printf("check url-image=%s\n", image_ok ? "ok" : "FAIL");
    std::printf("check url-relative-fetch=%s\n", rel_ok ? "ok" : "FAIL");

    webglance_destroy(g_page);
    g_page = nullptr;
    DestroyWindow(parent);
    return ok;
}

static std::vector<std::string> command_line_args()
{
    int argc = 0;
    LPWSTR *wide = CommandLineToArgvW(GetCommandLineW(), &argc);
    std::vector<std::string> args;
    if(!wide) return args;
    for(int i = 0; i < argc; i++) args.push_back(utf8_from_wide(wide[i]));
    LocalFree(wide);
    return args;
}

int main(int, char **)
{
    std::vector<std::string> args = command_line_args();
    std::string path = "index.html";

    if(args.size() >= 4 && args[1] == "--capture")
    {
        std::string full = absolute_path_utf8(args[2]);
        return run_capture(full.c_str(), args[3].c_str(), false);
    }

    if(args.size() >= 4 && args[1] == "--capture-url")
    {
        return run_capture(args[2].c_str(), args[3].c_str(), true);
    }

    if(args.size() >= 3 && args[1] == "--selftest-url")
    {
        return run_selftest_url(args[2].c_str(),
                                args.size() >= 4 ? args[3].c_str() : "",
                                args.size() >= 5 ? args[4].c_str() : "",
                                args.size() >= 6 ? args[5].c_str() : "",
                                false);
    }

    if(args.size() >= 3 && args[1] == "--selftest-url-async")
    {
        return run_selftest_url(args[2].c_str(),
                                args.size() >= 4 ? args[3].c_str() : "",
                                args.size() >= 5 ? args[4].c_str() : "",
                                args.size() >= 6 ? args[5].c_str() : "",
                                true);
    }

    if(args.size() >= 3 && args[1] == "--selftest-cookie")
    {
        return run_selftest_cookie(args[2].c_str());
    }

    if(args.size() >= 3 && args[1] == "--selftest-cookie-read")
    {
        return run_selftest_cookie_read(args[2].c_str());
    }

    if(args.size() >= 3 && args[1] == "--selftest-url-cancel")
    {
        return run_selftest_url_cancel(args[2].c_str());
    }

    if(args.size() >= 3 && args[1] == "--selftest-url-progress")
    {
        return run_selftest_url_progress(args[2].c_str());
    }

    if(args.size() >= 2 && args[1] == "--selftest-input")
    {
        return run_selftest_input();
    }

    if(args.size() >= 2 && args[1] == "--selftest-frame")
    {
        return run_selftest_frame();
    }

    if(args.size() >= 2 && args[1] == "--selftest-frame-dynamic")
    {
        return run_selftest_frame_dynamic();
    }

    if(args.size() >= 3 && args[1] == "--selftest")
    {
        g_selftest = 1;
        path = args[2];
    }
    else if(args.size() >= 2 && args[1] == "--selftest")
    {
        g_selftest = 1;
    }
    else if(args.size() >= 2)
    {
        path = args[1];
    }

    if(!is_http_url_text(path)) path = absolute_path_utf8(path);
    if(g_selftest) return run_selftest(path.c_str());

    HWND parent = make_parent(1000, 700, 1);
    if(!parent) return 2;

    webglance_options opts;
    std::memset(&opts, 0, sizeof(opts));
    opts.width  = 1000;
    opts.height = 700;
    opts.background = 0xFFFFFFFFu;

    g_page = webglance_create(parent, &opts, on_event, nullptr);
    if(!g_page) return 3;
    int load_rc = is_http_url_text(path)
        ? webglance_navigate_async(g_page, path.c_str())
        : webglance_load_file(g_page, path.c_str());
    if(load_rc != 0)
        std::fprintf(stderr, "[host] load failed: %s\n", webglance_last_error(g_page));

    ShowWindow(parent, SW_SHOW);
    UpdateWindow(parent);

    MSG msg;
    while(GetMessageW(&msg, nullptr, 0, 0) > 0)
    {
        TranslateMessage(&msg);
        DispatchMessageW(&msg);
    }

    webglance_destroy(g_page);
    g_page = nullptr;
    return 0;
}
