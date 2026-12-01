#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <shellapi.h>

#include "tray.h"
#include "tray_icon.h"

#include <stdio.h>
#include <string.h>

// Tray icon: Independent thread + a non-showable window receives messages.
// And SDL relationship:** not relevant**. [ ] Without trays API, trays can only go Shell_NotifyIcon,
// And the flashback of the tray must be sent to a process that belongs to our own window. So here's a line.
// RegisterClassEx / CreateWindowEx (WS_POPUP, never ShowWindow), yourself GetMessage,
// The main thread only reads three atoms in the main cycle. No pointer (R20 layer discipline) is shared.
// Volume cost: only systems user32/shell32, exe only dozens more bytes of imported tables without any third-party source code (R1).
// 托盘图标：独立线程 + 一个不显示的窗口收消息。
// 和 SDL 的关系：**没有关系**。SDL3 不带托盘 API，托盘只能走 Shell_NotifyIcon，
// 而托盘的回调消息必须发给一个属于我们自己窗口过程的 HWND。于是这里起一个线程，
// 自己 RegisterClassEx / CreateWindowEx（WS_POPUP，从不 ShowWindow），自己 GetMessage，
// 主线程只在主循环里读三个原子标志。两边不共享任何指针（R20 分层纪律）。
// 体积代价：只用系统 user32/shell32，exe 只多几十字节导入表，不进任何第三方源码（R1）。

#define TRAY_CB_MSG (WM_APP + 1)
#define TRAY_UID    1

#define IDM_SHOW 1001
#define IDM_HIDE 1002
#define IDM_EXIT 1003

static volatile LONG g_want_show = 0;
static volatile LONG g_want_hide = 0;
static volatile LONG g_want_quit = 0;

// Status: zero pending, one success, minus one failure
// 状态：0 未完成、1 成功、-1 失败
static volatile LONG g_add_ok = 0;

static HANDLE g_thread   = NULL;
// Cross-lined range PostMessage used; valid until thread exits
// 跨线程 PostMessage 用；线程退出前保持有效
static HWND   g_msg_hwnd = NULL;
// Phase 15: Self-drawing markers, linear construction, linear destruction
// 阶段15 第四片：自绘图标，线程建、线程销毁
static HICON  g_icon     = NULL;
static int    g_inited   = 0;

// A HICON : DIB section (32bpp, topdown) + CreateIconIndirect.
// No pallets, no resources, no changes to third-party source codes; sizes by system small icon indicator, 120/150% DPI
// Directly paints 20/24 pixels, instead of condensing 32 hard.
// 用自绘像素做一个 HICON：DIB section（32bpp、自顶向下）+ CreateIconIndirect。
// 不落盘、不编资源、不改第三方源码；尺寸按系统小图标指标取，120%/150% DPI 下
// 直接画 20/24 像素，而不是把 32 硬缩下去。
static HICON tray_make_icon(void)
{
    int size = (int) GetSystemMetrics(SM_CXSMICON);
    if(size < 16) size = 16;
    if(size > 48) size = 48;

    unsigned char rgba[48 * 48 * 4];
    if(!tray_icon_rgba(size, rgba)) return NULL;

    BITMAPINFO bi;
    memset(&bi, 0, sizeof bi);
    bi.bmiHeader.biSize        = sizeof bi.bmiHeader;
    bi.bmiHeader.biWidth       = size;
    // Negative number = line order from top down, consistent with tray_icon_rgba
    // 负数 = 自顶向下，和 tray_icon_rgba 的行序一致
    bi.bmiHeader.biHeight      = -size;
    bi.bmiHeader.biPlanes      = 1;
    bi.bmiHeader.biBitCount    = 32;
    bi.bmiHeader.biCompression = BI_RGB;

    void   *bits  = NULL;
    HBITMAP color = CreateDIBSection(NULL, &bi, DIB_RGB_COLORS, &bits, NULL, 0);
    if(!color || !bits)
    {
        if(color) DeleteObject(color);
        fprintf(stderr, "[tray] 自绘图标：CreateDIBSection 失败（%lu）\n", (unsigned long) GetLastError());
        return NULL;
    }

    unsigned char *dst = (unsigned char *) bits;
    for(int i = 0; i < size * size; ++i)
    {
        dst[i * 4 + 0] = rgba[i * 4 + 2]; /* B */
        dst[i * 4 + 1] = rgba[i * 4 + 1]; /* G */
        dst[i * 4 + 2] = rgba[i * 4 + 0]; /* R */
        dst[i * 4 + 3] = rgba[i * 4 + 3]; /* A */
    }

    // Mask All 0: Transparency to Alpha Channel (shell after Vista)
    // 掩码全 0：透明度全部交给 alpha 通道（Vista 之后的 shell 都认）
    HBITMAP mask = CreateBitmap(size, size, 1, 1, NULL);

    ICONINFO ii;
    memset(&ii, 0, sizeof ii);
    ii.fIcon    = TRUE;
    ii.hbmColor = color;
    ii.hbmMask  = mask;
    HICON icon  = CreateIconIndirect(&ii);

    DeleteObject(color);
    if(mask) DeleteObject(mask);
    if(!icon) fprintf(stderr, "[tray] 自绘图标：CreateIconIndirect 失败（%lu）\n", (unsigned long) GetLastError());
    return icon;
}

static void tray_build_nid(NOTIFYICONDATAW *nid, HWND hwnd)
{
    memset(nid, 0, sizeof *nid);
    nid->cbSize           = sizeof *nid;
    nid->hWnd             = hwnd;
    nid->uID              = TRAY_UID;
    nid->uFlags           = NIF_MESSAGE | NIF_ICON | NIF_TIP;
    nid->uCallbackMessage = TRAY_CB_MSG;
    // Stage 15: Self-drawing markers; return system default in case of failure IDI_APPLICATION
    // 阶段15 第四片：自绘图标；万一建不起来才退回系统默认 IDI_APPLICATION
    nid->hIcon = g_icon ? g_icon : LoadIconW(NULL, (LPCWSTR) IDI_APPLICATION);
    // SzTip Maximum 128 wchar(includes 0), leave enough here
    // szTip 最长 128 个 wchar（含 0），这里留够余量
    wcsncpy(nid->szTip, L"webglance（litehtml + olive.c）", 127);
}

// The only reason to rob the front desk: the tray menu"see, do not move"is here.
// We can't do this without two preconditions.
// 1) The window must be"visible"(even if only 1x1 outside the screen): hidden window SetForegroundWindow must fail;
// 2) If you want to borrow input queues (AttachThreadInput) of the front line, Windows refuses to hand over the front desk to this process.
// Test symptoms: The window is valid at the front desk Timepoint menu; the window hides/de-focused later, the item is highlighted but not executed (R22 Supplement).
// 抢前台：托盘菜单"看得见、点不动"的唯一原因就是这里。
// 两个前提缺一不可——
// 1) 窗口必须是"可见"的（哪怕只是屏幕外 1x1）：隐藏窗口 SetForegroundWindow 一定失败；
// 2) 要借前台线程的输入队列（AttachThreadInput），否则 Windows 拒绝把前台交给本进程。
// 实测症状：窗口在前台时点菜单有效；窗口隐藏/失焦后再点，项高亮但不执行（R22 补充条）。
static void tray_grab_foreground(HWND hwnd)
{
    HWND  fg     = GetForegroundWindow();
    DWORD fg_tid = fg ? GetWindowThreadProcessId(fg, NULL) : 0;
    DWORD my_tid = GetCurrentThreadId();
    int   attached = 0;

    if(fg_tid && fg_tid != my_tid) attached = AttachThreadInput(my_tid, fg_tid, TRUE) ? 1 : 0;

    SetForegroundWindow(hwnd);
    BringWindowToTop(hwnd);

    // Leave a line of logs only when the robbery fails: the success is silent, the failure is the scene where the menu can see and do nothing.
    // 只在抢失败时留一行日志：成功了不出声，失败就是"菜单看得见、点不动"的现场
    HWND after = GetForegroundWindow();
    if(after != hwnd)
        fprintf(stderr, "[tray] 抢前台失败（attached=%d，抢之后 fg=%p，本窗口 %p）：菜单可能点不动\n", attached,
                (void *) after, (void *) hwnd);

    if(attached) AttachThreadInput(my_tid, fg_tid, FALSE);
}

static void tray_popup_menu(HWND hwnd)
{
    HMENU menu = CreatePopupMenu();
    if(!menu) return;
    AppendMenuW(menu, MF_STRING, IDM_SHOW, L"显示窗口");
    AppendMenuW(menu, MF_STRING, IDM_HIDE, L"隐藏窗口");
    AppendMenuW(menu, MF_SEPARATOR, 0, NULL);
    AppendMenuW(menu, MF_STRING, IDM_EXIT, L"退出 webglance");

    // The location of the bullet menu: the actual position of the cursor.
    // Can't use GetMessagePos - Trayback is sent by expler, the coordinates stored in the message queue may be (0,0),
    // The field menu will go to the top left corner of the screen. GetCursorPos At the right moment is the icon position, the most steady.
    // 弹菜单的位置：用光标实际位置。
    // 不能用 GetMessagePos——托盘回调是 explorer 转发的，消息队列里存的坐标可能是 (0,0)，
    // 实测菜单会弹到屏幕左上角。GetCursorPos 在右键那一刻就是图标位置，最稳。
    POINT pt;
    if(!GetCursorPos(&pt))
    {
        DWORD pos = GetMessagePos();
        pt.x = (LONG) (short) LOWORD(pos);
        pt.y = (LONG) (short) HIWORD(pos);
    }

    tray_grab_foreground(hwnd);
    int cmd = (int) TrackPopupMenu(menu, TPM_RETURNCMD | TPM_RIGHTBUTTON, pt.x, pt.y, 0, hwnd, NULL);
    // Focus patch from history: Disperse the menu completely
    // 历史遗留的焦点补丁：让菜单彻底散掉
    PostMessageW(hwnd, WM_NULL, 0, 0);

    if(cmd == IDM_SHOW)
    {
        InterlockedExchange(&g_want_show, 1);
        fprintf(stderr, "[tray] 菜单：显示窗口\n");
    }
    else if(cmd == IDM_HIDE)
    {
        InterlockedExchange(&g_want_hide, 1);
        fprintf(stderr, "[tray] 菜单：隐藏窗口\n");
    }
    else if(cmd == IDM_EXIT)
    {
        InterlockedExchange(&g_want_quit, 1);
        fprintf(stderr, "[tray] 菜单：退出 webglance\n");
    }

    DestroyMenu(menu);
}

static LRESULT CALLBACK tray_wndproc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp)
{
    (void) wp;
    switch(msg)
    {
    case TRAY_CB_MSG:
        if(LOWORD(lp) == WM_LBUTTONUP)
        {
            // Left Point Icon = Call out the window
            // 左键点图标 = 叫出窗口
            InterlockedExchange(&g_want_show, 1);
            return 0;
        }
        if(LOWORD(lp) == WM_RBUTTONUP || LOWORD(lp) == WM_CONTEXTMENU)
        {
            tray_popup_menu(hwnd);
            return 0;
        }
        return 0;

    case WM_CLOSE: {
        NOTIFYICONDATAW nid;
        tray_build_nid(&nid, hwnd);
        Shell_NotifyIconW(NIM_DELETE, &nid);
        if(g_icon)
        {
            DestroyIcon(g_icon);
            g_icon = NULL;
        }
        DestroyWindow(hwnd);
        return 0;
    }

    case WM_DESTROY:
        PostQuitMessage(0);
        return 0;

    default:
        break;
    }
    return DefWindowProcW(hwnd, msg, wp, lp);
}

static DWORD WINAPI tray_thread(LPVOID arg)
{
    (void) arg;

    WNDCLASSEXW wc;
    memset(&wc, 0, sizeof wc);
    // Return directly without cbSize RegisterClassEx ERROR_INVALID_PARAMETER (87)
    // 不填 cbSize RegisterClassEx 直接返回 ERROR_INVALID_PARAMETER(87)
    wc.cbSize        = sizeof wc;
    wc.lpfnWndProc   = tray_wndproc;
    wc.hInstance     = GetModuleHandleW(NULL);
    wc.lpszClassName = L"mini_ele_tray_wnd";

    if(!RegisterClassExW(&wc))
    {
        fprintf(stderr, "[tray] RegisterClassEx 失败（%lu）\n", (unsigned long) GetLastError());
        InterlockedExchange(&g_add_ok, -1);
        return 1;
    }

    // Do not show top-level windows: Tray pairs HWND_MESSAGE (pure message windows) support instability, normal windows are the most stable.
    // But it has to be"visible"- 1x1 (WS_EX_TOOLWINDOW not in taskbar, not in Alt-Tab), and it has to be on screen.
    // Otherwise, SetForegroundWindow will fail forever and the tray menu will become"see, do not move".
    // 不显示的顶层窗口：托盘对 HWND_MESSAGE（纯消息窗口）支持不稳定，普通窗口最稳。
    // 但必须"可见"——放到屏幕外 1x1（WS_EX_TOOLWINDOW 不进任务栏、不进 Alt-Tab），
    // 否则 SetForegroundWindow 永远失败，托盘菜单会变成"看得见、点不动"。
    HWND hwnd = CreateWindowExW(WS_EX_TOOLWINDOW, wc.lpszClassName, L"webglance tray", WS_POPUP, -100, -100, 1, 1,
                                NULL, NULL, wc.hInstance, NULL);
    if(!hwnd)
    {
        fprintf(stderr, "[tray] CreateWindowEx 失败（%lu）\n", (unsigned long) GetLastError());
        InterlockedExchange(&g_add_ok, -1);
        return 1;
    }
    // 1x1 outside the screen. Users can't see; just take the"visible"identity.
    // 屏幕外 1x1，用户看不到；只是拿"可见"这个身份
    ShowWindow(hwnd, SW_SHOWNOACTIVATE);
    g_msg_hwnd = hwnd;

    // Stage 15, part four: icons built in this thread and destroyed in this thread (coline deletion of GDI object most economical)
    // 阶段15 第四片：图标在这条线程里建、也在这条线程里销毁（同线程建删 GDI 对象最省心）
    g_icon = tray_make_icon();
    if(g_icon)
        fprintf(stderr, "[tray] 自绘托盘图标：%dx%d 已生成（CreateIconIndirect）\n", (int) GetSystemMetrics(SM_CXSMICON),
                (int) GetSystemMetrics(SM_CYSMICON));
    else
        fprintf(stderr, "[tray] 自绘图标失败，退回系统默认 IDI_APPLICATION\n");

    NOTIFYICONDATAW nid;
    tray_build_nid(&nid, hwnd);
    BOOL ok = Shell_NotifyIconW(NIM_ADD, &nid);
    InterlockedExchange(&g_add_ok, ok ? 1 : -1);
    if(ok)
        fprintf(stderr, "[tray] 托盘图标已添加（Shell_NotifyIcon NIM_ADD 成功）\n");
    else
        fprintf(stderr, "[tray] 托盘图标添加失败：Shell_NotifyIcon 返回 FALSE（多半是当前会话没有 explorer）\n");

    MSG msg;
    while(GetMessageW(&msg, NULL, 0, 0) > 0)
    {
        TranslateMessage(&msg);
        DispatchMessageW(&msg);
    }

    UnregisterClassW(wc.lpszClassName, wc.hInstance);
    g_msg_hwnd = NULL;
    return 0;
}

int tray_notify(const char *title, const char *body)
{
    if(!g_inited || !g_msg_hwnd) return 0;

    NOTIFYICONDATAW nid;
    tray_build_nid(&nid, g_msg_hwnd);
    nid.uFlags      = NIF_INFO;
    nid.dwInfoFlags = NIIF_INFO;
    nid.szInfoTitle[0] = 0;
    nid.szInfo[0]      = 0;

    if(title)
    {
        wchar_t w[64];
        MultiByteToWideChar(CP_UTF8, 0, title, -1, w, 63);
        w[63] = 0;
        wcsncpy(nid.szInfoTitle, w, 63);
    }
    if(body)
    {
        wchar_t w[256];
        MultiByteToWideChar(CP_UTF8, 0, body, -1, w, 255);
        w[255] = 0;
        wcsncpy(nid.szInfo, w, 255);
    }
    return Shell_NotifyIconW(NIM_MODIFY, &nid) ? 1 : 0;
}

int tray_init(void)
{
    if(g_inited) return 1;

    g_thread = CreateThread(NULL, 0, tray_thread, NULL, 0, NULL);
    if(!g_thread)
    {
        fprintf(stderr, "[tray] 创建托盘线程失败（%lu）\n", (unsigned long) GetLastError());
        return 0;
    }
    g_inited = 1;

    // And when the icons are registered, avoid,"I don't really see them."
    // 等图标注册的结果，避免"看着起来了其实没加上"
    for(int i = 0; i < 25; ++i)
    {
        if(InterlockedCompareExchange(&g_add_ok, 0, 0) != 0) break;
        Sleep(20);
    }
    return InterlockedCompareExchange(&g_add_ok, 0, 0) == 1 ? 1 : 0;
}

void tray_shutdown(void)
{
    if(!g_inited) return;

    if(g_msg_hwnd) PostMessageW(g_msg_hwnd, WM_CLOSE, 0, 0);
    if(g_thread)
    {
        WaitForSingleObject(g_thread, 500);
        CloseHandle(g_thread);
        g_thread = NULL;
    }
    g_msg_hwnd = NULL;
    g_inited   = 0;
}

int tray_poll(int *want_show, int *want_hide, int *want_quit)
{
    int any = 0;
    int s   = (int) InterlockedExchange(&g_want_show, 0);
    int h   = (int) InterlockedExchange(&g_want_hide, 0);
    int q   = (int) InterlockedExchange(&g_want_quit, 0);

    if(s) any = 1;
    if(h) any = 1;
    if(q) any = 1;

    if(want_show) *want_show = s;
    if(want_hide) *want_hide = h;
    if(want_quit) *want_quit = q;
    return any;
}

// The ICO container from the drawing is self-checked: the structure is field-by-field, and a collection of build\ webglance.ico evidence is dropped.
// Just check the bytes we wrote (without any Win32 solver), so headless can run.
// 自绘图标的 ICO 容器自检：结构逐字段验一遍，并落盘一份 build\webglance.ico 取证。
// 只验我们写出来的字节（不依赖任何 Win32 解析器），所以 headless 也能跑。
static int tray_selftest_ico(void)
{
    unsigned char buf[24 * 1024];
    int                   sizes[4] = {16, 24, 32, 48};
    int                   n        = tray_icon_ico(sizes, 4, buf, (int) sizeof buf);
    int                   ok       = 1;

    if(n <= 0)
    {
        printf("[tray-selftest] FAIL  ICO 容器生成失败（返回 %d）\n", n);
        return 0;
    }
    printf("[tray-selftest] ICO 容器 = %d 字节（16/24/32/48 四张 32bpp DIB）\n", n);

#define ICO_CHECK(cond, what)                                                                                          \
    do                                                                                                                 \
    {                                                                                                                  \
        if(cond)                                                                                                       \
            printf("[tray-selftest] OK    %s\n", what);                                                                \
        else                                                                                                           \
        {                                                                                                              \
            printf("[tray-selftest] FAIL  %s\n", what);                                                                \
            ok = 0;                                                                                                    \
        }                                                                                                              \
    } while(0)

    unsigned short reserved = (unsigned short) (buf[0] | (buf[1] << 8));
    unsigned short type     = (unsigned short) (buf[2] | (buf[3] << 8));
    unsigned short count    = (unsigned short) (buf[4] | (buf[5] << 8));
    printf("[tray-selftest] 头部 reserved=%u type=%u count=%u\n", reserved, type, count);
    ICO_CHECK(reserved == 0 && type == 1 && count == 4, "ICONDIR：reserved=0 / type=1 / count=4");

    int cursor = 6 + 16 * (int) count;
    for(int i = 0; i < (int) count && i < 4; ++i)
    {
        const unsigned char *e   = buf + 6 + 16 * i;
        int                  bw  = e[0] == 0 ? 256 : e[0];
        int                  bh  = e[1] == 0 ? 256 : e[1];
        int                  pl  = e[4] | (e[5] << 8);
        int                  bpp = e[6] | (e[7] << 8);
        unsigned             len = (unsigned) e[8] | ((unsigned) e[9] << 8) | ((unsigned) e[10] << 16) |
                              ((unsigned) e[11] << 24);
        int off = (int) ((unsigned) e[12] | ((unsigned) e[13] << 8) | ((unsigned) e[14] << 16) |
                         ((unsigned) e[15] << 24));

        char what[160];
        snprintf(what, sizeof what, "第 %d 张：%dx%d / %d 平面 / %d bpp / %u 字节 / 偏移 %d（与顺序一致）", i + 1, bw, bh, pl,
                 bpp, len, off);
        ICO_CHECK(bw == sizes[i] && bh == sizes[i] && pl == 1 && bpp == 32 && off == cursor && (int) len > 0, what);

        // DIB Head by field (BITMAPINFOHEADER): biHeight must be 2x long (XOR + AND combined in a chart)
        // DIB 头逐字段（BITMAPINFOHEADER）：biHeight 必须是 2×边长（XOR + AND 合在一张图里）
        const unsigned char *hdr = buf + off;
        unsigned bi_size   = (unsigned) hdr[0] | ((unsigned) hdr[1] << 8) | ((unsigned) hdr[2] << 16) | ((unsigned) hdr[3] << 24);
        int      bi_w      = (int) ((unsigned) hdr[4] | ((unsigned) hdr[5] << 8) | ((unsigned) hdr[6] << 16) | ((unsigned) hdr[7] << 24));
        int      bi_h      = (int) ((unsigned) hdr[8] | ((unsigned) hdr[9] << 8) | ((unsigned) hdr[10] << 16) | ((unsigned) hdr[11] << 24));
        int      bi_bpp    = hdr[14] | (hdr[15] << 8);
        snprintf(what, sizeof what, "第 %d 张 DIB：biSize=%u / %dx%d（高 = 2 倍）/ %d bpp", i + 1, bi_size, bi_w, bi_h, bi_bpp);
        ICO_CHECK(bi_size == 40 && bi_w == sizes[i] && bi_h == 2 * sizes[i] && bi_bpp == 32, what);

        cursor += (int) len;
    }
    ICO_CHECK(cursor == n, "各条目首尾相接，总长 = 文件长（没有空洞也没有截断）");

    // Pixels: 48 Centers and Opaque Angles
    // 像素层验一眼：48 那张的中心（页眉蓝）和不透明角（深色底）
    {
        const unsigned char *e   = buf + 6 + 16 * 3;
        int off = (int) ((unsigned) e[12] | ((unsigned) e[13] << 8) | ((unsigned) e[14] << 16) | ((unsigned) e[15] << 24));
        const unsigned char *px  = buf + off + 40;
        int s = 48;
        // DIB Lines up from top: Line 36 (v≈0.75, white page, no text line) = DIB Line 48-1-36
        // DIB 行序自下而上：自顶向下第 36 行（v≈0.75，白色页面里、不压文本线）= DIB 第 48-1-36 行
        int top_row = 36;
        int dib_row = s - 1 - top_row;
        const unsigned char *p = px + ((size_t) dib_row * (size_t) s + 24) * 4;
        printf("[tray-selftest] 48px 取样（自顶向下第 %d 行）= B%d G%d R%d A%d\n", top_row, p[0], p[1], p[2], p[3]);
        ICO_CHECK(p[3] == 255 && p[2] > 200 && p[1] > 200 && p[0] > 200, "48px 页面中部不透明且偏白（BGRA 行序没写反）");
    }

    FILE *f = fopen("webglance.ico", "wb");
    if(!f)
    {
        printf("[tray-selftest] FAIL  落盘 webglance.ico 打不开\n");
        ok = 0;
    } else
    {
        int wrote = (int) fwrite(buf, 1, (size_t) n, f);
        fclose(f);
        printf("[tray-selftest] 落盘 webglance.ico（%d 字节）\n", wrote);
        ICO_CHECK(wrote == n, "webglance.ico 落盘完整（供取证 / 也可直接当品牌图标用）");
    }
#undef ICO_CHECK
    return ok;
}

int tray_selftest(void)
{
    int ico_ok = tray_selftest_ico();

    HICON probe = tray_make_icon();
    if(probe)
    {
        printf("[tray-selftest] OK    自绘图标 → HICON（%dx%d）\n", (int) GetSystemMetrics(SM_CXSMICON),
               (int) GetSystemMetrics(SM_CYSMICON));
        DestroyIcon(probe);
    } else
        printf("[tray-selftest] FAIL  自绘图标 → HICON 失败\n");

    int ok = tray_init();
    tray_shutdown();
    return (ico_ok && probe != NULL && ok) ? 1 : 0;
}
