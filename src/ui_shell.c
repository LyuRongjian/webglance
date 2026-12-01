#define CLAY_IMPLEMENTATION
#include "clay.h"

#include "render_olive.h"
#include "ui_shell.h"

#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

// Stage 5 Shell: Top menu + Lower Pull Panel.
// Only Clay's layout tree and render_olive drawing calls, completely unknown to the page level,
// It is not known on the page (two trees don't interfere with each other).
// 阶段5 外壳：顶部菜单条 + 下拉面板。
// 整套 UI 只有 Clay 的布局树和 render_olive 的绘制调用，完全不认识页面层，
// 页面层也不知道它存在（两棵树互不干扰）。

#define UI_BAR_H       32
// Stage 15: The height of the row of the label (only at > 1)
// 阶段15 第三片：标签条那一行的高度（只在标签 > 1 时存在）
#define UI_TAB_H       26
#define UI_FONT_SIZE   13
#define UI_PANEL_W     320
#define UI_ITEM_COUNT  3
#define UI_ROW_COUNT   3

// Colours: The shell itself has nothing to do with the page CSS
// 配色：外壳自己一套，和页面 CSS 无关
#define CL_BAR_BG       31, 35, 41
#define CL_BAR_BG_HOVER 49, 55, 67
#define CL_BAR_LINE     58, 64, 74
#define CL_BAR_TEXT     232, 234, 237
#define CL_BAR_DIM      169, 176, 188
#define CL_PANEL_BG     247, 248, 250
#define CL_PANEL_TEXT   29, 33, 41
#define CL_PANEL_DIM    107, 114, 128
#define CL_PANEL_LINE   201, 205, 212
#define CL_ROW_BG_HOVER 235, 238, 242

static void *g_clay_mem = NULL;
static int   g_w = 0, g_h = 0;

static render_font_t      *g_font = NULL;
static render_font_metrics g_metrics;

// Pointer position (point of view)
// 指针位置（视口坐标）
static int g_px = 0, g_py = 0;
// Is the left button pressed?
// 左键是否按着
static int g_down = 0;

// Which menu items in this frame have been suspended (Clay back in place)
// 本帧哪些菜单项被悬停（Clay 回调里置位）
static int g_hover[UI_ITEM_COUNT];
// Expand Panel: 1 None; 0 File / 1 View / 2 About
// 展开的面板：-1 无；0 文件 / 1 视图 / 2 关于
static int g_open = -1;

static float g_panel_x0 = 0, g_panel_y0 = 0, g_panel_x1 = 0, g_panel_y1 = 0;
static float g_item_x0[UI_ITEM_COUNT], g_item_y0[UI_ITEM_COUNT], g_item_x1[UI_ITEM_COUNT], g_item_y1[UI_ITEM_COUNT];
static int   g_item_valid[UI_ITEM_COUNT];
// Which menu item to press?
// 按下时踩在哪个菜单项上（松开还在同一项才算出点击）
static int   g_press_item = -1;

// Stage 6: Panel Row (open / reload / exit). The rectangle also has to wait for the layout to run.
// 阶段6：面板行（打开 / 重新载入 / 退出）。矩形同样要等布局跑完才知道。
static float g_row_x0[UI_ROW_COUNT], g_row_y0[UI_ROW_COUNT], g_row_x1[UI_ROW_COUNT], g_row_y1[UI_ROW_COUNT];
static int   g_row_valid[UI_ROW_COUNT];
static int   g_row_action[UI_ROW_COUNT];
// What line do you press?
// 按下时踩在哪一行
static int   g_press_row = -1;
static int   g_pending_action = UI_ACTION_NONE;
// It's a frame, Clay. It's called back.
// 本帧 Clay 回调写进来的
static int   g_row_hover_now  = -1;
// The value of the previous frame, used for the colour.
// 上一帧的值，用来上色（Clay 回调与配置同帧，差一帧）
static int   g_row_hover_prev = -1;

// Panel left boundary: Follow the one where ** was called ** (the normal behaviour of the menu).
// The anchor comes from a menu item rectangle of the previous frame, so ui_render has done an anchor recalibration to reset the front frame/resize.
// 面板左边界：跟着**被点的那一项**走（菜单的常规行为）。
// 锚点来自上一帧的菜单项矩形，所以 ui_render 里做一次"锚点校正"重排兜住首帧/换项/resize。
static int g_panel_anchor = 10;

// Stage 15: Label status. The shell only has"copy of the string used for display",
// The real name of the page, whether alive or not, is unknown (R2/R20).
// 阶段15 第三片：标签条状态。外壳只存"显示用的字符串副本"，
// 页面的真名叫什么、活没活着，它一概不知道（R2/R20）。
static int  g_tab_count  = 0;
static int  g_tab_active = 0;
static char g_tab_title[UI_TAB_MAX][48];

static float g_tab_x0[UI_TAB_MAX], g_tab_y0[UI_TAB_MAX], g_tab_x1[UI_TAB_MAX], g_tab_y1[UI_TAB_MAX];
static int   g_tab_valid[UI_TAB_MAX];
static float g_tab_cx0[UI_TAB_MAX], g_tab_cy0[UI_TAB_MAX], g_tab_cx1[UI_TAB_MAX], g_tab_cy1[UI_TAB_MAX];
static int   g_tab_cvalid[UI_TAB_MAX];
static float g_tabn_x0, g_tabn_y0, g_tabn_x1, g_tabn_y1;
static int   g_tabn_valid = 0;
// Width of each label in this frame (window width before layout)
// 本帧每个标签分到的宽度（布局前按窗口宽算）
static int   g_tab_w      = 0;

// On which label do you press?
// 按下时踩在哪个标签上
static int g_press_tab   = -1;
// Which button to press?
// 按下时踩在哪个关闭按钮上
static int g_press_close = -1;
// Step on"+"when pressing
// 按下时踩在 "+" 上
static int g_press_new   = 0;
static int g_pending_tab   = -1;
static int g_pending_close = -1;
static int g_pending_new   = 0;

// Labels account for one line more than one; only one page topbar is 32px
// 标签多于一个时才占一行；只有一页时顶栏就是 32px（老窗口截图不必重拍）
static int ui_chrome_h(void)
{
    return UI_BAR_H + (g_tab_count > 1 ? UI_TAB_H : 0);
}

static int g_status_doc = 0, g_status_scroll = 0, g_status_vp = 0;
static char g_status_buf[128];

static int g_dirty = 1;
static int g_dirty_x0 = 0, g_dirty_y0 = 0, g_dirty_x1 = 0, g_dirty_y1 = 0;

// Did you really draw the panel in the last frame? The panel rectangular (g_panel_ *) is only given after this frame has been printed.
// It's still old, so"where the panel covers"must be asked with this flag, not with g_open.
// 上一帧**真画过**面板吗？面板矩形（g_panel_*）只在这一帧排过版之后才准，
// 收起之后它还是旧值，所以"面板盖住哪儿"必须用这个旗子问，不能用 g_open。
static int g_panel_drawn = 0;

// Phase 23 First: DevTools Console drawer.
// Only a copy of the display is available: maximum 600 lines, 500 bytes per line; scrolled = 0 indicates a bottom view of the latest line.
// 阶段23 第一片：DevTools 控制台抽屉。
// 只存显示副本：最多 600 行、每行 500 字节；scrolled=0 表示贴底看最新一行。
#define UI_CONSOLE_MAX       600
#define UI_CONSOLE_LINE_SIZE 500
#define UI_CONSOLE_MIN_H     150
#define UI_CONSOLE_MAX_H     300

static int  g_con_open   = 0;
static int  g_con_scroll = 0;
static int  g_con_count  = 0;
static char g_con_lines[UI_CONSOLE_MAX][UI_CONSOLE_LINE_SIZE];
static int  g_con_level[UI_CONSOLE_MAX];
// Height from the previous frame.
// 上一帧排出来的高度
static int  g_con_h = 0;
// Top of the line.
// 上一帧排出来的顶边（视口坐标）
static int  g_con_y0 = 0;
// The last frame really drew a drawer.
// 上一帧真的画过抽屉
static int  g_con_drawn = 0;
static char g_con_title[128];
static char g_con_empty[] = "（暂无 console 输出）";

/* ------------------------------- 内部工具 ------------------------------- */

static void ui_mark_dirty(int x0, int y0, int x1, int y1)
{
    if(x0 < 0) x0 = 0;
    if(y0 < 0) y0 = 0;
    if(g_w > 0 && x1 > g_w) x1 = g_w;
    if(g_h > 0 && y1 > g_h) y1 = g_h;
    if(x1 <= x0 || y1 <= y0) return;

    if(!g_dirty)
    {
        g_dirty    = 1;
        g_dirty_x0 = x0;
        g_dirty_y0 = y0;
        g_dirty_x1 = x1;
        g_dirty_y1 = y1;
        return;
    }
    if(x0 < g_dirty_x0) g_dirty_x0 = x0;
    if(y0 < g_dirty_y0) g_dirty_y0 = y0;
    if(x1 > g_dirty_x1) g_dirty_x1 = x1;
    if(y1 > g_dirty_y1) g_dirty_y1 = y1;
}

// The bottom boundary covered by the shell: the top bar (+ tab), or ** the panel of which the previous frame is genuine** Bottom Side
// 外壳覆盖到的最下边界：顶栏（+标签条），或**上一帧真画过**的面板底边
static int ui_bottom(void)
{
    int bottom = ui_chrome_h();
    if(g_panel_drawn)
    {
        int py = (int) (g_panel_y1 + 1.0f);
        if(py > bottom) bottom = py;
    }
    return bottom;
}

// The height of the redraw when the panel closes / switches / closes.
// Phase 15, before the fourth piece, was"Windows": panel heights wait until the layout is over.
// But two things don't really need it:
// 1) The panel is ** non-transparent** and is expanded with a clean page pixel that does not need to be painted again;
// 2) The"removed panel"part must be returned to the page when it closes and its rectangle has already been measured (g_panel_ *).
// So the strip = the panel rectangle of the top bar (with labels) on the frame. This is much smaller than the whole screen when the window is high.
// And the caliber is"clean when you're done": no cross-reference compensation.
// 面板开合 / 切换 / 收起时该重画多高的一条带。
// 阶段15 第四片之前的做法是"整窗脏"：面板高度要等布局跑完才知道。
// 但两件事其实不需要它：
// 1) 面板是**不透明**的，展开时往下盖住的是上一帧还干净的页面像素，没必要让页面再画一遍；
// 2) 收起时"被撤销的面板"那块必须还给页面，而它的矩形上一帧已经量过了（g_panel_*）。
// 所以条带 = 顶栏（含标签条）∪ 上一帧的面板矩形。窗口很高时这比整屏小得多，
// 而且口径还是"渲染完就干净"：没有任何跨帧补偿。
static void ui_mark_chrome_band(void)
{
    int bottom = ui_chrome_h();
    if(g_panel_drawn)
    {
        int pb = (int) (g_panel_y1 + 1.0f);
        if(pb > bottom) bottom = pb;
    }
    ui_mark_dirty(0, 0, g_w, bottom);
}

// Whether or not the cursor falls within the area actually occupied by the shell (topbar/ tab/ panel rectangle)
// 光标是否落在外壳真正占用的区域（顶栏 / 标签条 / 面板矩形）
static int ui_hit(int x, int y)
{
    if(y >= 0 && y < ui_chrome_h() && x >= 0 && x < g_w) return 1;
    if(g_open >= 0 && x >= (int) g_panel_x0 && x < (int) (g_panel_x1 + 1.0f) && y >= (int) g_panel_y0 &&
       y < (int) (g_panel_y1 + 1.0f))
        return 1;
    if(g_con_open && y >= g_con_y0 && y < g_h && x >= 0 && x < g_w) return 1;
    return 0;
}

static uint32_t to_rgba(Clay_Color c)
{
    return MKE_RGBA((int) c.r, (int) c.g, (int) c.b, (int) c.a);
}

static Clay_String clay_string(const char *utf8)
{
    Clay_String s;
    s.isStaticallyAllocated = false;
    s.length                = (int32_t) strlen(utf8);
    s.chars                 = utf8;
    return s;
}

static Clay_Dimensions measure_text(Clay_StringSlice text, Clay_TextElementConfig *config, void *userData)
{
    (void) config;
    (void) userData;
    char buf[512];
    int  n = text.length < 511 ? text.length : 511;
    memcpy(buf, text.chars, (size_t) n);
    buf[n] = '\0';
    float w = 0;
    if(g_font) w = (float) render_text_width(g_font, buf);
    Clay_Dimensions d = {w, (float) g_metrics.height};
    return d;
}

static void clay_error(Clay_ErrorData data)
{
    fprintf(stderr, "[ui] Clay 错误(%d)：%.*s\n", (int) data.errorType, (int) data.errorText.length,
            data.errorText.chars);
}

// Menu items are suspended back to back: they are only for the suspended slot (for colour above).
// Click ** not ** Clay RELEASED_THIS_FRAME : it's only reported one frame late and the first one will be reported once.
// (Clay's internal pointerdown last-day opening) It's gonna be like,"No point, no panel / point a frame to respond."
// Clicking is always determined by ui_pointer_down / ui_pointer_up yourself by the menu item rectangle.
// 菜单项悬停回调：只负责置悬停位（上色用）。
// 点击**不**走 Clay 的 RELEASED_THIS_FRAME：实测它晚一帧才报，而且第一帧还会凭空报一次
// （Clay 内部的 pointerDown 上一态初值），用它会出现"没点也弹面板 / 点一下隔帧才响应"。
// 点击一律由 ui_pointer_down / ui_pointer_up 自己按菜单项矩形判定。
static void menu_hover(Clay_ElementId id, Clay_PointerData pointer, void *userData)
{
    (void) id;
    (void) pointer;
    int idx = (int) (intptr_t) userData;
    if(idx >= 0 && idx < UI_ITEM_COUNT) g_hover[idx] = 1;
}

// Panel line suspended: also set only in the turnback (for the top colour with the value of the previous frame, see g_row_hover_prev)
// 面板行悬停：同样只在回调里置位（上色用上一帧的值，见 g_row_hover_prev）
static void row_hover(Clay_ElementId id, Clay_PointerData pointer, void *userData)
{
    (void) id;
    (void) pointer;
    int idx = (int) (intptr_t) userData;
    if(idx >= 0 && idx < UI_ROW_COUNT) g_row_hover_now = idx;
}

/* ------------------------------- 生命周期 ------------------------------- */

int ui_init(int width, int height)
{
    g_w = width;
    g_h = height;

    // Only regular: msyh.ttc pages are already in use, walking the same font_blob cache,
    // No extra pull of 16 MB (R17 volume/RAM)
    // 只用 regular：msyh.ttc 页面本来就在用，走的同一份 font_blob 缓存，
    // 外壳不额外拉 16 MB 的 msyhbd.ttc（R17 体积/内存都省）
    g_font = render_font_load(NULL, UI_FONT_SIZE, 0);
    if(!g_font)
    {
        fprintf(stderr, "[ui] 外壳字体加载失败，阶段5 外壳不可用\n");
        return 0;
    }
    render_font_get_metrics(g_font, &g_metrics);

    // Clay defaults to set aside 8192 elements asna (approximately 5.5 MB). There are only a dozen elements in the shell.
    // The upper limit was increased to hundreds on a real scale, and the upper limit was reduced immediately to hundreds KB (R17 sizes are not tight on memory).
    // Clay 默认按 8192 个元素预留 arena（约 5.5 MB）。外壳只有十几个元素，
    // 按实际规模把上限调到几百，arena 立刻缩到几百 KB（R17 体积靠内存也不吃紧）。
    Clay_SetMaxElementCount(512);
    Clay_SetMaxMeasureTextCacheWordCount(2048);

    uint32_t   clay_bytes = Clay_MinMemorySize();
    Clay_Arena arena;
    g_clay_mem = malloc(clay_bytes);
    if(!g_clay_mem)
    {
        fprintf(stderr, "[ui] Clay 内存分配失败（%u 字节）\n", clay_bytes);
        render_font_free(g_font);
        g_font = NULL;
        return 0;
    }
    arena = Clay_CreateArenaWithCapacityAndMemory(clay_bytes, g_clay_mem);

    Clay_ErrorHandler handler;
    handler.errorHandlerFunction = clay_error;
    handler.userData             = NULL;
    Clay_Initialize(arena, (Clay_Dimensions) {(float) width, (float) height}, handler);
    Clay_SetMeasureTextFunction(measure_text, NULL);

    fprintf(stderr, "[ui] Clay 外壳已就绪：arena %u 字节，字体 %dpx，顶栏 %dpx\n", clay_bytes, UI_FONT_SIZE,
            UI_BAR_H);
    return 1;
}

void ui_shutdown(void)
{
    if(g_font)
    {
        render_font_free(g_font);
        g_font = NULL;
    }
    free(g_clay_mem);
    g_clay_mem = NULL;
}

void ui_set_bounds(int width, int height)
{
    g_w = width;
    g_h = height;
    ui_mark_dirty(0, 0, width, height);
}

void ui_set_status(int doc_height, int scroll_y, int viewport_h)
{
    if(doc_height == g_status_doc && scroll_y == g_status_scroll && viewport_h == g_status_vp) return;
    g_status_doc    = doc_height;
    g_status_scroll = scroll_y;
    g_status_vp     = viewport_h;
    ui_mark_dirty(0, 0, g_w, ui_chrome_h());
}

/* ------------------------- 阶段15 第三片：标签条 ------------------------- */

// The label name is intercepted by UTF -8 character boundary to 12 characters (exceeded by ellipsis).
// Bytes split the steps in half, reproducing a string of tofu.
// 标签名按 UTF-8 字符边界截到 12 个字符（超了补省略号）。
// 按字节截会把"阶"劈成半个，渲染出来是一串豆腐块。
static void tab_set_title(int i, const char *title)
{
    if(i < 0 || i >= UI_TAB_MAX) return;
    if(!title) title = "";
    int chars = 0, n = 0;
    int len = (int) strlen(title);
    while(n < len && chars < 8)
    {
        unsigned char c = (unsigned char) title[n];
        if(c < 0x80)
            n += 1;
        else if((c >> 5) == 0x6)
            n += 2;
        else if((c >> 4) == 0xE)
            n += 3;
        else
            n += 4;
        chars++;
    }
    if(n > len) n = len;
    int more = (n < len);
    // Give the elliptical a position.
    // 给省略号腾一个位置
    if(more && n > 2) n -= 3;
    memcpy(g_tab_title[i], title, (size_t) n);
    g_tab_title[i][n] = '\0';
    if(more) strncat(g_tab_title[i], "…", sizeof g_tab_title[i] - (size_t) n - 1);
    if(g_tab_title[i][0] == '\0') snprintf(g_tab_title[i], sizeof g_tab_title[i], "标签 %d", i + 1);
}

void ui_set_tabs(int count, int active_tab, const char *const *titles)
{
    if(count < 0) count = 0;
    if(count > UI_TAB_MAX) count = UI_TAB_MAX;

    int changed = (count != g_tab_count) || (active_tab != g_tab_active);
    g_tab_count  = count;
    g_tab_active = (count > 0) ? active_tab : 0;
    if(g_tab_active < 0) g_tab_active = 0;
    if(g_tab_active >= count && count > 0) g_tab_active = count - 1;

    char before[UI_TAB_MAX][48];
    memcpy(before, g_tab_title, sizeof before);
    for(int i = 0; i < count; ++i) tab_set_title(i, titles ? titles[i] : NULL);
    if(memcmp(before, g_tab_title, sizeof before) != 0) changed = 1;

    // The change in the height of the label will affect the page visible area, press the whole window.
    // 标签条高度变化会影响页面可见区，按整窗记
    if(changed) ui_mark_dirty(0, 0, g_w, g_h);
}

int ui_take_tab_click(void)
{
    int v = g_pending_tab;
    g_pending_tab = -1;
    return v;
}

int ui_take_tab_close(void)
{
    int v = g_pending_close;
    g_pending_close = -1;
    return v;
}

int ui_take_tab_new(void)
{
    int v = g_pending_new;
    g_pending_new = 0;
    return v;
}

int ui_tab_bounds(int idx, int *x0, int *y0, int *x1, int *y1)
{
    if(idx < 0 || idx >= UI_TAB_MAX || !g_tab_valid[idx]) return 0;
    if(x0) *x0 = (int) g_tab_x0[idx];
    if(y0) *y0 = (int) g_tab_y0[idx];
    if(x1) *x1 = (int) (g_tab_x1[idx] + 1.0f);
    if(y1) *y1 = (int) (g_tab_y1[idx] + 1.0f);
    return 1;
}

int ui_tab_close_bounds(int idx, int *x0, int *y0, int *x1, int *y1)
{
    if(idx < 0 || idx >= UI_TAB_MAX || !g_tab_cvalid[idx]) return 0;
    if(x0) *x0 = (int) g_tab_cx0[idx];
    if(y0) *y0 = (int) g_tab_cy0[idx];
    if(x1) *x1 = (int) (g_tab_cx1[idx] + 1.0f);
    if(y1) *y1 = (int) (g_tab_cy1[idx] + 1.0f);
    return 1;
}

int ui_tab_new_bounds(int *x0, int *y0, int *x1, int *y1)
{
    if(!g_tabn_valid) return 0;
    if(x0) *x0 = (int) g_tabn_x0;
    if(y0) *y0 = (int) g_tabn_y0;
    if(x1) *x1 = (int) (g_tabn_x1 + 1.0f);
    if(y1) *y1 = (int) (g_tabn_y1 + 1.0f);
    return 1;
}

void ui_force_panel(int idx)
{
    if(idx != g_open)
    {
        g_open = idx;
        ui_mark_dirty(0, 0, g_w, g_h);
    }
}

int ui_bar_height(void)
{
    return ui_chrome_h();
}

int ui_is_open(void)
{
    return g_open >= 0;
}

/* ---------------------- 阶段23 第一片：控制台抽屉 API ---------------------- */

static int console_visible_lines(void)
{
    int h = g_con_h > 0 ? g_con_h : UI_CONSOLE_MIN_H;
    // Title Line + Top-Down Margin
    // 标题行 + 上下内边距
    int inner = h - 30;
    int n = inner / 16;
    return n > 0 ? n : 1;
}

void ui_set_console(int open, const char *const *lines, const int *levels, int count)
{
    int was_open = g_con_open;
    int old_h = g_con_h > 0 ? g_con_h : UI_CONSOLE_MIN_H;

    g_con_open = open ? 1 : 0;
    g_con_count = 0;
    if(open && lines)
    {
        int n = count;
        if(n > UI_CONSOLE_MAX) n = UI_CONSOLE_MAX;
        for(int i = 0; i < n; ++i)
        {
            const char *src = lines[i] ? lines[i] : "";
            size_t len = strlen(src);
            if(len >= UI_CONSOLE_LINE_SIZE) len = UI_CONSOLE_LINE_SIZE - 1;
            memcpy(g_con_lines[i], src, len);
            g_con_lines[i][len] = 0;
            // Lines with bars in abnormal text: one row of drawers, folding into full-angle spacing, and not allowing a log to eat two rows.
            // 异常文本里带栈的换行：抽屉一行一格，折成全角间隔，别让一条日志吃掉两行。
            for(size_t k = 0; k < len; ++k)
                if(g_con_lines[i][k] == '\r' || g_con_lines[i][k] == '\n') g_con_lines[i][k] = ' ';
            g_con_level[i] = levels ? levels[i] : 0;
            g_con_count++;
        }
    }
    if(!open) g_con_scroll = 0;

    int maxs = g_con_count > console_visible_lines() ? g_con_count - console_visible_lines() : 0;
    if(g_con_scroll > maxs) g_con_scroll = maxs;
    if(g_con_scroll < 0) g_con_scroll = 0;

    snprintf(g_con_title, sizeof g_con_title, "DevTools 控制台  %d 行   滚轮翻页 / F12 关闭", g_con_count);

    if(!was_open && !open) return;
    if(!was_open && open)
    {
        // Expand: The new drawer is not transparent and the old pixels are covered; but first let the main cycle redraw the whole wall.
        // Avoid the fallout from the bottom of the frame.
        // 展开：新抽屉不透明，旧页面像素会被盖住；但先让主循环把它盖住的整条重画一遍，
        // 避免从"上一帧底部"滚上来的残影。
        int h = g_con_h > 0 ? g_con_h : UI_CONSOLE_MIN_H;
        if(!g_con_drawn) g_con_y0 = g_h - h;
        ui_mark_dirty(0, g_h - h, g_w, g_h);
    } else if(was_open && !open)
    {
        ui_mark_dirty(0, g_h - old_h, g_w, g_h);
    } else if(open)
    {
        int h = g_con_h > 0 ? g_con_h : UI_CONSOLE_MIN_H;
        ui_mark_dirty(0, g_h - h, g_w, g_h);
    }
}

int ui_console_is_open(void)
{
    return g_con_open;
}

int ui_console_height(void)
{
    return g_con_h > 0 ? g_con_h : UI_CONSOLE_MIN_H;
}

int ui_console_y0(void)
{
    if(!g_con_open) return g_h;
    if(g_con_drawn) return g_con_y0;
    return g_h - ui_console_height();
}

int ui_console_scroll(int delta)
{
    if(!g_con_open || delta == 0) return 0;
    int visible = console_visible_lines();
    int maxs    = g_con_count > visible ? g_con_count - visible : 0;
    int next    = g_con_scroll + delta;
    if(next < 0) next = 0;
    if(next > maxs) next = maxs;
    if(next == g_con_scroll) return 0;
    g_con_scroll = next;
    ui_mark_dirty(0, ui_console_y0(), g_w, g_h);
    return 1;
}

int ui_panel_bounds(int *x0, int *y0, int *x1, int *y1)
{
    if(g_open < 0) return 0;
    if(x0) *x0 = (int) g_panel_x0;
    if(y0) *y0 = (int) g_panel_y0;
    if(x1) *x1 = (int) (g_panel_x1 + 1.0f);
    if(y1) *y1 = (int) (g_panel_y1 + 1.0f);
    return 1;
}

int ui_menu_item_bounds(int idx, int *x0, int *y0, int *x1, int *y1)
{
    if(idx < 0 || idx >= UI_ITEM_COUNT || !g_item_valid[idx]) return 0;
    if(x0) *x0 = (int) g_item_x0[idx];
    if(y0) *y0 = (int) g_item_y0[idx];
    if(x1) *x1 = (int) (g_item_x1[idx] + 1.0f);
    if(y1) *y1 = (int) (g_item_y1[idx] + 1.0f);
    return 1;
}

int ui_panel_row_bounds(int idx, int *x0, int *y0, int *x1, int *y1)
{
    if(idx < 0 || idx >= UI_ROW_COUNT || !g_row_valid[idx]) return 0;
    if(x0) *x0 = (int) g_row_x0[idx];
    if(y0) *y0 = (int) g_row_y0[idx];
    if(x1) *x1 = (int) (g_row_x1[idx] + 1.0f);
    if(y1) *y1 = (int) (g_row_y1[idx] + 1.0f);
    return 1;
}

int ui_take_action(void)
{
    int a            = g_pending_action;
    g_pending_action = UI_ACTION_NONE;
    return a;
}

/* ------------------------------- 指针 ------------------------------- */

// Read-only query: with ui_pointer_move is the same rectangle but does not move any suspension
// 只读命中查询：与 ui_pointer_move 用的是同一套矩形，但不动任何悬停状态
int ui_hit_test(int x, int y)
{
    return ui_hit(x, y);
}

// Panel left boundary extraction value: The left boundary of the menu entry (with a better contraction within 4px) is caught and the panel is not allowed out of the right boundary.
// Returns the default 10px to the left when the menu item rectangle is unknown (front frame, or not painted once).
// 面板左边界取值：菜单项左边界（含 4px 内缩好看一点），并夹住不让面板出右边界。
// 菜单项矩形未知（首帧、或还没画过一次）时返回默认左边的 10px。
static int panel_anchor_for(int idx, int width)
{
    int ax = 10;
    if(idx >= 0 && idx < UI_ITEM_COUNT && g_item_valid[idx]) ax = (int) g_item_x0[idx];
    if(ax < 0) ax = 0;
    if(width > 0 && ax + UI_PANEL_W > width - 4) ax = width - 4 - UI_PANEL_W;
    if(ax < 0) ax = 0;
    return ax;
}

// Which menu item does the cursor fall on?
// 光标落在哪个菜单项上（用上一帧的矩形），没有就是 -1
static int hit_menu_item(int x, int y)
{
    for(int i = 0; i < UI_ITEM_COUNT; ++i)
    {
        if(!g_item_valid[i]) continue;
        if(x >= (int) g_item_x0[i] && x < (int) (g_item_x1[i] + 1.0f) && y >= (int) g_item_y0[i] &&
           y < (int) (g_item_y1[i] + 1.0f))
            return i;
    }
    return -1;
}

// Which line does the cursor fall on?
// 光标落在哪一"行"上（文件面板的三个动作行），没有就是 -1
static int hit_row(int x, int y)
{
    if(g_open != 0) return -1;
    for(int i = 0; i < UI_ROW_COUNT; ++i)
    {
        if(!g_row_valid[i] || g_row_action[i] == UI_ACTION_NONE) continue;
        if(x >= (int) g_row_x0[i] && x < (int) (g_row_x1[i] + 1.0f) && y >= (int) g_row_y0[i] &&
           y < (int) (g_row_y1[i] + 1.0f))
            return i;
    }
    return -1;
}

// Which label does the cursor fall on?
// 光标落在哪个标签上（上一帧矩形），没有就是 -1
static int hit_tab(int x, int y)
{
    for(int i = 0; i < g_tab_count; ++i)
    {
        if(!g_tab_valid[i]) continue;
        if(x >= (int) g_tab_x0[i] && x < (int) (g_tab_x1[i] + 1.0f) && y >= (int) g_tab_y0[i] &&
           y < (int) (g_tab_y1[i] + 1.0f))
            return i;
    }
    return -1;
}

static int hit_tab_close(int x, int y)
{
    for(int i = 0; i < g_tab_count; ++i)
    {
        if(!g_tab_cvalid[i]) continue;
        if(x >= (int) g_tab_cx0[i] && x < (int) (g_tab_cx1[i] + 1.0f) && y >= (int) g_tab_cy0[i] &&
           y < (int) (g_tab_cy1[i] + 1.0f))
            return i;
    }
    return -1;
}

static int hit_tab_new(int x, int y)
{
    if(!g_tabn_valid) return 0;
    return x >= (int) g_tabn_x0 && x < (int) (g_tabn_x1 + 1.0f) && y >= (int) g_tabn_y0 &&
           y < (int) (g_tabn_y1 + 1.0f);
}

static void toggle_panel(int idx)
{
    // First, the old panel strips re-cut: both new and old pieces have to be redrawn when switching the panel.
    // The old one must be returned to the page.
    // 先算"旧面板"的条带再切状态：切换面板时新旧两块都得重画（新的那块不透明，盖住即可；
    // 旧的必须还给页面）。
    ui_mark_chrome_band();
    g_open = (g_open == idx) ? -1 : idx;
}

int ui_pointer_move(int x, int y)
{
    g_px = x;
    g_py = y;
    if(ui_hit(x, y))
    {
        ui_mark_dirty(0, 0, g_w, ui_bottom());
        return 1;
    }
    return 0;
}

int ui_pointer_down(int x, int y)
{
    g_px = x;
    g_py = y;
    if(ui_hit(x, y))
    {
        g_down       = 1;
        g_press_item = hit_menu_item(x, y);
        // Press some action line on the panel.
        // 按在面板的某个动作行上（没有就是 -1）
        g_press_row  = hit_row(x, y);
        g_press_tab   = hit_tab(x, y);
        g_press_close = hit_tab_close(x, y);
        g_press_new   = hit_tab_new(x, y);
        ui_mark_dirty(0, 0, g_w, ui_bottom());
        return 1;
    }
    // Panel is open when empty = closed panel, this is not given to the page (the normal behaviour of the menu)
    // 面板开着时点空白处 = 关面板，这一下不给页面（菜单的常规行为）
    if(g_open >= 0)
    {
        g_open = -1;
        ui_mark_chrome_band();
        return 1;
    }
    return 0;
}

int ui_pointer_up(int x, int y)
{
    int was_down = g_down;
    g_px = x;
    g_py = y;
    g_down = 0;

    // Press and release on the same menu item.
    // 在同一个菜单项上按下并松开 → 算一次点击；按下后拖到别处松开不算
    int idx = hit_menu_item(x, y);
    if(was_down && idx >= 0 && idx == g_press_item) toggle_panel(idx);

    // Panel action lines: Press both in the same line before counting points (only one action is generated, execution is given to the main cycle)
    // 面板动作行：按下与松开都在同一行才算点了（只产生一个动作，执行交给主循环）
    if(was_down && g_press_row >= 0 && hit_row(x, y) == g_press_row)
    {
        int action = g_row_action[g_press_row];
        if(action != UI_ACTION_NONE)
        {
            g_pending_action = action;
            // Wrap Panel: Only the old panel will be returned to the page Noodles.
            // 收面板：只把旧面板那条还给页面
            ui_mark_chrome_band();
            // Close the panel when you have done so.
            // 点完就收面板（菜单的常规行为）
            g_open           = -1;
        }
    }
    g_press_item = -1;
    g_press_row  = -1;

    // Stage 15, three: Label Click / Close /"+". It's the same thing as"pull and release"to count.
    // Turns off the buttons in preference to the label body (the one in which the two rectangles overlap, first down).
    // 阶段15 第三片：标签点击 / 关闭 / "+"。同样是"按下与松开在同一块"才算，
    // 关闭按钮优先于标签本体（两个矩形有重叠，先判小的那个）。
    if(was_down)
    {
        int tc = hit_tab_close(x, y);
        if(g_press_close >= 0 && tc == g_press_close)
        {
            g_pending_close = g_press_close;
            ui_mark_dirty(0, 0, g_w, ui_chrome_h());
        } else
        {
            int tt = hit_tab(x, y);
            if(g_press_tab >= 0 && tt == g_press_tab && g_press_close < 0)
            {
                g_pending_tab = g_press_tab;
                ui_mark_dirty(0, 0, g_w, ui_chrome_h());
            }
        }
        if(g_press_new && hit_tab_new(x, y))
        {
            g_pending_new = 1;
            ui_mark_dirty(0, 0, g_w, ui_chrome_h());
        }
    }
    g_press_tab   = -1;
    g_press_close = -1;
    g_press_new   = 0;

    if(ui_hit(x, y))
    {
        ui_mark_dirty(0, 0, g_w, ui_bottom());
        return 1;
    }
    // Click from the topbar and release from the outside: count the drag of the shell, the page should not be received
    // 从顶栏按下、在外面松开：算外壳的拖动，页面不该收到 click
    if(was_down) return 1;
    return 0;
}

int ui_pointer_leave(void)
{
    if(ui_hit(g_px, g_py)) ui_mark_dirty(0, 0, g_w, ui_bottom());
    return 0;
}

int ui_take_dirty(int *x0, int *y0, int *x1, int *y1)
{
    if(!g_dirty) return 0;
    if(x0) *x0 = g_dirty_x0;
    if(y0) *y0 = g_dirty_y0;
    if(x1) *x1 = g_dirty_x1;
    if(y1) *y1 = g_dirty_y1;
    g_dirty = 0;
    return 1;
}

/* ------------------------------- 布局 ------------------------------- */

static void build_menu_item(int idx, const char *label)
{
    int  active = (g_hover[idx] || g_open == idx);
    Clay_Color bg;
    bg.r = active ? 49 : 31;
    bg.g = active ? 55 : 35;
    bg.b = active ? 67 : 41;
    bg.a = 255;

    CLAY(CLAY_IDI("MenuItem", idx),
         {
             .layout = {.sizing = {CLAY_SIZING_FIT(0), CLAY_SIZING_FIT(0)},
                        .padding = {.left = 10, .right = 10, .top = 6, .bottom = 6},
                        .childAlignment = {.y = CLAY_ALIGN_Y_CENTER}},
             .backgroundColor = bg,
             .cornerRadius    = {.topLeft = 4, .topRight = 4, .bottomLeft = 4, .bottomRight = 4},
         })
    {
        Clay_OnHover(menu_hover, (void *) (intptr_t) idx);
        CLAY_TEXT(clay_string(label), {.fontSize = UI_FONT_SIZE, .textColor = {CL_BAR_TEXT, 255}});
    }
}

static void panel_row(const char *text, int dim, int action, int row_idx)
{
    // Note: No"dim"? CL_PANEL_DIM : CL_PANEL_TEXT"-- the two macros themselves have commas,
    // When you expand the initialised list of brackets, the comma will use the three-dollar expression as a comma operator.
    // So the color was broken down into this string.
    // 注意：不能用 "dim ? CL_PANEL_DIM : CL_PANEL_TEXT" —— 那两个宏本身带逗号，
    // 展开进花括号初始化列表后，逗号会把三元表达式当成逗号运算符，
    // 于是颜色被拆成 {128, 33, 41, 255} 这种串色（实测过，R128 G33 B41）。
    Clay_Color col;
    col.r = dim ? 107 : 29;
    col.g = dim ? 114 : 33;
    col.b = dim ? 128 : 41;
    col.a = 255;

    // Line Background: Suspended Highlights can only be done by point; Lines cannot always be used in panel base colours (no transparent colour written).
    // Because render_fill_rect without alpha mix, alpha = 0 will be painted black block)
    // 行背景：可点行才有悬停高亮；不可点行一直用面板底色（不写透明色，
    // 因为 render_fill_rect 不做 alpha 混合，alpha=0 会画成黑块）
    int       hover = (action != UI_ACTION_NONE && g_row_hover_prev == row_idx);
    Clay_Color row_bg;
    row_bg.r = hover ? 235 : 247;
    row_bg.g = hover ? 238 : 248;
    row_bg.b = hover ? 242 : 250;
    row_bg.a = 255;

    CLAY(CLAY_IDI("PanelRowItem", (action != UI_ACTION_NONE) ? row_idx : 100 + row_idx),
         {
             .layout = {.sizing = {CLAY_SIZING_GROW(0), CLAY_SIZING_FIT(0)},
                        .padding = {.left = 8, .right = 8, .top = 4, .bottom = 4},
                        .childAlignment = {.y = CLAY_ALIGN_Y_CENTER}},
             .backgroundColor = row_bg,
             .cornerRadius    = {.topLeft = 4, .topRight = 4, .bottomLeft = 4, .bottomRight = 4},
         })
    {
        if(action != UI_ACTION_NONE) Clay_OnHover(row_hover, (void *) (intptr_t) row_idx);
        CLAY_TEXT(clay_string(text), {.fontSize = 12, .textColor = col, .wrapMode = CLAY_TEXT_WRAP_NONE});
    }

    if(row_idx >= 0 && row_idx < UI_ROW_COUNT) g_row_action[row_idx] = action;
}

static void build_tab(int i)
{
    Clay_Color bg;
    if(i == g_tab_active)
    {
        bg.r = 56;
        bg.g = 63;
        bg.b = 76;
    } else
    {
        bg.r = 38;
        bg.g = 42;
        bg.b = 49;
    }
    bg.a = 255;

    // Under the action label is a 2px bright line: no triangulation, no animation, one can see which page
    // 活动标签底下一条 2px 亮线：不做三角缺口、不做动画，一眼能看出在哪一页
    Clay_Color edge;
    edge.r = (i == g_tab_active) ? 74 : 56;
    edge.g = (i == g_tab_active) ? 144 : 63;
    edge.b = (i == g_tab_active) ? 226 : 76;
    edge.a = 255;

    Clay_Color fg;
    fg.r = (i == g_tab_active) ? 232 : 150;
    fg.g = (i == g_tab_active) ? 234 : 158;
    fg.b = (i == g_tab_active) ? 237 : 170;
    fg.a = 255;

    CLAY(CLAY_IDI("TabItem", i),
         {
             .layout = {.sizing = {CLAY_SIZING_FIXED((float) g_tab_w), CLAY_SIZING_FIXED(UI_TAB_H - 6)},
                        .padding = {.left = 8, .right = 2, .top = 0, .bottom = 0},
                        .childGap = 4,
                        .childAlignment = {.y = CLAY_ALIGN_Y_CENTER},
                        .layoutDirection = CLAY_LEFT_TO_RIGHT},
             .backgroundColor = bg,
             .cornerRadius    = {.topLeft = 4, .topRight = 4, .bottomLeft = 2, .bottomRight = 2},
             .border          = {.color = edge, .width = {.bottom = (uint16_t) ((i == g_tab_active) ? 2 : 0)}},
         })
    {
        CLAY_TEXT(clay_string(g_tab_title[i]),
                  {.fontSize = 12, .textColor = fg, .wrapMode = CLAY_TEXT_WRAP_NONE});
        CLAY(CLAY_IDI("TabGap", i), {.layout = {.sizing = {CLAY_SIZING_GROW(0), CLAY_SIZING_FIXED(1)}}}) {}
        // Turn off the button only on the active label: each with an"x"when the label is too many, the title is gone.
        // 关闭按钮只画在活动标签上：标签多了以后每个都塞一个"x"，标题就没地方了
        if(g_tab_count > 1 && i == g_tab_active)
        {
            CLAY(CLAY_IDI("TabClose", i),
                 {
                     .layout = {.sizing = {CLAY_SIZING_FIXED(16), CLAY_SIZING_FIXED(16)},
                                .childAlignment = {.x = CLAY_ALIGN_X_CENTER, .y = CLAY_ALIGN_Y_CENTER}},
                     .backgroundColor = {.r = 74, .g = 82, .b = 96, .a = 255},
                     .cornerRadius    = {.topLeft = 3, .topRight = 3, .bottomLeft = 3, .bottomRight = 3},
                 })
            {
                CLAY_TEXT(CLAY_STRING("x"),
                          {.fontSize = 11, .textColor = {.r = 232, .g = 234, .b = 237, .a = 255},
                           .wrapMode = CLAY_TEXT_WRAP_NONE});
            }
        }
    }
}

static void build_tab_strip(void)
{
    if(g_tab_count <= 1) return;

    CLAY(CLAY_ID("TabStrip"),
         {
             .layout = {.sizing = {CLAY_SIZING_GROW(0), CLAY_SIZING_FIXED(UI_TAB_H)},
                        .padding = {.left = 6, .right = 6, .top = 0, .bottom = 0},
                        .childGap = 4,
                        .childAlignment = {.y = CLAY_ALIGN_Y_CENTER},
                        .layoutDirection = CLAY_LEFT_TO_RIGHT},
             .backgroundColor = {.r = 38, .g = 42, .b = 49, .a = 255},
             .border          = {.color = {.r = 58, .g = 64, .b = 74, .a = 255}, .width = {.bottom = 1}},
         })
    {
        for(int i = 0; i < g_tab_count; ++i) build_tab(i);

        CLAY(CLAY_ID("TabNew"),
             {
                 .layout = {.sizing = {CLAY_SIZING_FIXED(24), CLAY_SIZING_FIXED(UI_TAB_H - 8)},
                            .childAlignment = {.x = CLAY_ALIGN_X_CENTER, .y = CLAY_ALIGN_Y_CENTER}},
                 .backgroundColor = {.r = 45, .g = 50, .b = 60, .a = 255},
                 .cornerRadius    = {.topLeft = 4, .topRight = 4, .bottomLeft = 4, .bottomRight = 4},
             })
        {
            CLAY_TEXT(CLAY_STRING("+"),
                      {.fontSize = 12, .textColor = {.r = 169, .g = 176, .b = 188, .a = 255},
                       .wrapMode = CLAY_TEXT_WRAP_NONE});
        }
    }
}

static void build_panel(int idx)
{
    static char s_vp[64], s_doc[64], s_scroll[64];

    CLAY(CLAY_ID("PanelRow"),
         {.layout = {.sizing = {CLAY_SIZING_GROW(0), CLAY_SIZING_FIT(0)},
                     .padding = {.left = g_panel_anchor, .right = 10, .top = 0, .bottom = 0}}})
    {
        CLAY(CLAY_ID("Panel"),
             {
                 .layout = {.sizing = {CLAY_SIZING_FIXED(UI_PANEL_W), CLAY_SIZING_FIT(0)},
                            .padding      = {.left = 14, .right = 14, .top = 12, .bottom = 12},
                            .childGap     = 6,
                            .layoutDirection = CLAY_TOP_TO_BOTTOM},
                 .backgroundColor = {CL_PANEL_BG, 255},
                 .cornerRadius    = {.topLeft = 0, .topRight = 0, .bottomLeft = 8, .bottomRight = 8},
                 .border = {.color = {CL_PANEL_LINE, 255},
                            .width = {.left = 1, .right = 1, .top = 1, .bottom = 1}},
             })
        {
            if(idx == 0)
            {
                panel_row("打开本地 HTML…（Ctrl+O）", 0, UI_ACTION_OPEN, 0);
                panel_row("重新载入（F5）", 0, UI_ACTION_RELOAD, 1);
                panel_row("退出（Ctrl+Q）", 0, UI_ACTION_QUIT, 2);
            } else if(idx == 1)
            {
                snprintf(s_vp, sizeof s_vp, "视口 %d x %d px", g_w, g_h);
                snprintf(s_doc, sizeof s_doc, "文档高度 %d px", g_status_doc);
                snprintf(s_scroll, sizeof s_scroll, "滚动位置 %d px", g_status_scroll);
                panel_row("视图", 0, UI_ACTION_NONE, 0);
                panel_row(s_vp, 1, UI_ACTION_NONE, 1);
                panel_row(s_doc, 1, UI_ACTION_NONE, 2);
                panel_row(s_scroll, 1, UI_ACTION_NONE, 3);
                panel_row("重绘：脏矩形局部更新", 1, UI_ACTION_NONE, 4);
            } else
            {
                panel_row("关于 webglance", 0, UI_ACTION_NONE, 0);
                panel_row("litehtml + olive.c + SDL3 + stb", 1, UI_ACTION_NONE, 1);
                panel_row("原生外壳：Clay 0.14（MIT）", 1, UI_ACTION_NONE, 2);
                panel_row("菜单条与页面渲染完全隔离", 1, UI_ACTION_NONE, 3);
            }
        }
    }
}

/* ------------------------------- 绘制 ------------------------------- */

static Clay_Color console_line_color(int level)
{
    Clay_Color c;
    if(level >= 2)
    {
        c.r = 255;
        c.g = 112;
        c.b = 112;
    } else if(level == 1)
    {
        c.r = 244;
        c.g = 191;
        c.b = 79;
    } else
    {
        c.r = 206;
        c.g = 212;
        c.b = 221;
    }
    c.a = 255;
    return c;
}

// Phase 23 First: Bottom console drawer. Paste Root Bottom Left with Clay Float and do not participate at all in the page layout.
// 阶段23 第一片：底部控制台抽屉。用 Clay 浮层贴 Root 左下角，完全不参与页面布局。
static void build_console_pane(int width, int height)
{
    if(!g_con_open) return;

    int h = height * 42 / 100;
    if(h < UI_CONSOLE_MIN_H) h = UI_CONSOLE_MIN_H;
    if(h > UI_CONSOLE_MAX_H) h = UI_CONSOLE_MAX_H;
    if(h > height - 60) h = height - 60;
    if(h < 80) h = 80;
    g_con_h  = h;
    g_con_y0 = height - h;

    int visible = (h - 30) / 16;
    if(visible < 1) visible = 1;
    int start = g_con_count - visible - g_con_scroll;
    if(start < 0) start = 0;

    Clay_Color bg = {20, 23, 29, 246};
    Clay_Color line = {72, 79, 92, 255};

    CLAY(CLAY_ID("ConsolePane"),
         {
             .layout = {.sizing = {CLAY_SIZING_FIXED((float) width), CLAY_SIZING_FIXED((float) h)},
                        .padding = {.left = 12, .right = 12, .top = 7, .bottom = 7},
                        .childGap = 1,
                        .layoutDirection = CLAY_TOP_TO_BOTTOM},
             .backgroundColor = bg,
             .border = {.color = line, .width = {.top = 1}},
             .floating = {.attachTo = CLAY_ATTACH_TO_ROOT,
                          .attachPoints = {.element = CLAY_ATTACH_POINT_LEFT_BOTTOM,
                                           .parent = CLAY_ATTACH_POINT_LEFT_BOTTOM},
                          .zIndex = 20},
         })
    {
        CLAY(CLAY_ID("ConsoleHead"),
             {.layout = {.sizing = {CLAY_SIZING_GROW(0), CLAY_SIZING_FIXED(22)},
                         .childAlignment = {.y = CLAY_ALIGN_Y_CENTER}}})
        {
            CLAY_TEXT(clay_string(g_con_title),
                      {.fontSize = 12, .textColor = {238, 241, 245, 255}, .wrapMode = CLAY_TEXT_WRAP_NONE});
        }
        CLAY(CLAY_ID("ConsoleList"),
             {.layout = {.sizing = {CLAY_SIZING_GROW(0), CLAY_SIZING_GROW(0)},
                         .layoutDirection = CLAY_TOP_TO_BOTTOM},
              .clip = {.horizontal = true, .vertical = true}})
        {
            if(g_con_count <= 0)
            {
                CLAY_TEXT(clay_string(g_con_empty),
                          {.fontSize = 12, .textColor = {140, 148, 160, 255}, .wrapMode = CLAY_TEXT_WRAP_NONE});
            } else
            {
                for(int i = 0; i < visible; ++i)
                {
                    int idx = start + i;
                    if(idx >= g_con_count) break;
                    CLAY_TEXT(clay_string(g_con_lines[idx]),
                              {.fontSize = 11, .textColor = console_line_color(g_con_level[idx]),
                               .wrapMode = CLAY_TEXT_WRAP_NONE});
                }
            }
        }
    }
}

void ui_render(uint32_t *pixels, int width, int height, int stride_px)
{
    if(!g_font || !g_clay_mem || !pixels) return;

    g_w = width;
    g_h = height;
    snprintf(g_status_buf, sizeof g_status_buf, "%d x %d   文档 %d px   滚动 %d px", width, height, g_status_doc,
             g_status_scroll);

    Clay_SetLayoutDimensions((Clay_Dimensions) {(float) width, (float) height});
    Clay_SetPointerState((Clay_Vector2) {(float) g_px, (float) g_py}, g_down != 0);

    // Label width: averaged by window (with left or left padding,"+"and spacing), between 96.190.
    // Do not pull the label in its entirety when it is less, and you can drop at least 8 characters when the label is longer.
    // 标签宽度：按窗口宽平均分（留出左右 padding、"+" 与间隔），夹在 96..190 之间。
    // 标签少时别拉成一整条，标签多时至少还能放下 8 个汉字。
    if(g_tab_count > 1)
    {
        int avail = width - 12 - 24 - 4 * g_tab_count;
        int w     = avail / g_tab_count;
        if(w < 96) w = 96;
        if(w > 190) w = 190;
        g_tab_w = w;
    } else
    {
        g_tab_w = 0;
    }

    Clay_RenderCommandArray cmds;
    g_row_hover_now = -1;
    for(int pass = 0; pass < 2; ++pass)
    {
        for(int i = 0; i < UI_ITEM_COUNT; ++i) g_hover[i] = 0;
        for(int i = 0; i < UI_ROW_COUNT; ++i) g_row_valid[i] = 0;
        for(int i = 0; i < UI_TAB_MAX; ++i)
        {
            g_tab_valid[i]  = 0;
            g_tab_cvalid[i] = 0;
        }
        g_tabn_valid = 0;

        Clay_BeginLayout();

        CLAY(CLAY_ID("Root"),
             {.layout = {.sizing = {CLAY_SIZING_GROW(0), CLAY_SIZING_GROW(0)}, .layoutDirection = CLAY_TOP_TO_BOTTOM}})
        {
            CLAY(CLAY_ID("Bar"),
                 {
                     .layout = {.sizing = {CLAY_SIZING_GROW(0), CLAY_SIZING_FIXED(UI_BAR_H)},
                                .padding = {.left = 10, .right = 10, .top = 0, .bottom = 0},
                                .childGap = 2,
                                .childAlignment = {.y = CLAY_ALIGN_Y_CENTER},
                                .layoutDirection = CLAY_LEFT_TO_RIGHT},
                     .backgroundColor = {CL_BAR_BG, 255},
                     // Stage 6: 1px dividing line between the top bar and the page. It's not an extra one.
                     // So it's a top-bar layout, dirty areas and redrawing follow it.
                     // 阶段6：顶栏与页面之间的 1px 分隔线。用 Clay 的 border 而不是额外画一条，
                     // 这样它属于顶栏的布局，脏区和重绘都跟着顶栏走。
                     .border = {.color = {CL_BAR_LINE, 255}, .width = {.bottom = 1}},
                 })
            {
                CLAY_TEXT(CLAY_STRING("webglance"),
                          {.fontSize = 12, .textColor = {CL_BAR_DIM, 255}, .wrapMode = CLAY_TEXT_WRAP_NONE});
                CLAY(CLAY_ID("Gap"), {.layout = {.sizing = {CLAY_SIZING_FIXED(10), CLAY_SIZING_FIT(0)}}}) {}

                build_menu_item(0, "文件");
                build_menu_item(1, "视图");
                build_menu_item(2, "关于");

                // Spring: Push the status text to the right
                // 弹簧：把状态文字推到右边
                CLAY(CLAY_ID("Spacer"),
                     {.layout = {.sizing = {CLAY_SIZING_GROW(0), CLAY_SIZING_FIXED(1)}}}) {}

                CLAY_TEXT(clay_string(g_status_buf),
                          {.fontSize = 12, .textColor = {CL_BAR_DIM, 255}, .wrapMode = CLAY_TEXT_WRAP_NONE});
            }

            // Stage 15, three: Labels (label > 1 is a line, single label remains the same)
            // 阶段15 第三片：标签条（标签 > 1 才占一行，单标签保持原样）
            build_tab_strip();

            if(g_open >= 0) build_panel(g_open);
            build_console_pane(width, height);
        }

        cmds = Clay_EndLayout(0.0f);

        // Is the drawer really painted?
        // 抽屉是否真的画了（命中测试与脏区要用）
        Clay_ElementData pane = Clay_GetElementData(CLAY_ID("ConsolePane"));
        g_con_drawn           = pane.found;
        if(pane.found)
        {
            g_con_y0 = (int) pane.boundingBox.y;
            g_con_h  = (int) pane.boundingBox.height;
        }

        // Note the rectangle below (for hit testing)
        // 记下面板矩形（供命中测试用）
        Clay_ElementData panel = Clay_GetElementData(CLAY_ID("Panel"));
        if(panel.found)
        {
            g_panel_x0 = panel.boundingBox.x;
            g_panel_y0 = panel.boundingBox.y;
            g_panel_x1 = panel.boundingBox.x + panel.boundingBox.width;
            g_panel_y1 = panel.boundingBox.y + panel.boundingBox.height;
        }

        // Menu item rectangle also: Click to judge (without Clay's pointer status machine)
        // 菜单项矩形也要记：点击判定用（不依赖 Clay 的指针状态机）
        for(int i = 0; i < UI_ITEM_COUNT; ++i)
        {
            Clay_ElementData d = Clay_GetElementData(CLAY_IDI("MenuItem", i));
            g_item_valid[i]    = d.found;
            if(d.found)
            {
                g_item_x0[i] = d.boundingBox.x;
                g_item_y0[i] = d.boundingBox.y;
                g_item_x1[i] = d.boundingBox.x + d.boundingBox.width;
                g_item_y1[i] = d.boundingBox.y + d.boundingBox.height;
            }
        }

        // Stage 15, three: labels, off buttons,"+"rectangle.
        // 阶段15 第三片：标签、关闭按钮、"+" 的矩形（同样是等布局跑完再取）
        for(int i = 0; i < g_tab_count; ++i)
        {
            Clay_ElementData d = Clay_GetElementData(CLAY_IDI("TabItem", i));
            g_tab_valid[i]     = d.found;
            if(d.found)
            {
                g_tab_x0[i] = d.boundingBox.x;
                g_tab_y0[i] = d.boundingBox.y;
                g_tab_x1[i] = d.boundingBox.x + d.boundingBox.width;
                g_tab_y1[i] = d.boundingBox.y + d.boundingBox.height;
            }
            Clay_ElementData c2 = Clay_GetElementData(CLAY_IDI("TabClose", i));
            g_tab_cvalid[i]     = c2.found;
            if(c2.found)
            {
                g_tab_cx0[i] = c2.boundingBox.x;
                g_tab_cy0[i] = c2.boundingBox.y;
                g_tab_cx1[i] = c2.boundingBox.x + c2.boundingBox.width;
                g_tab_cy1[i] = c2.boundingBox.y + c2.boundingBox.height;
            }
        }
        if(g_tab_count > 1)
        {
            Clay_ElementData d = Clay_GetElementData(CLAY_ID("TabNew"));
            g_tabn_valid       = d.found;
            if(d.found)
            {
                g_tabn_x0 = d.boundingBox.x;
                g_tabn_y0 = d.boundingBox.y;
                g_tabn_x1 = d.boundingBox.x + d.boundingBox.width;
                g_tabn_y1 = d.boundingBox.y + d.boundingBox.height;
            }
        }

        // Panel action line rectangle (open / reload / exit): Same layout to be retrieved after running
        // 面板动作行矩形（打开 / 重新载入 / 退出）：同样等布局跑完再取
        for(int i = 0; i < UI_ROW_COUNT; ++i)
        {
            Clay_ElementData d = Clay_GetElementData(CLAY_IDI("PanelRowItem", i));
            g_row_valid[i]     = d.found;
            if(d.found)
            {
                g_row_x0[i] = d.boundingBox.x;
                g_row_y0[i] = d.boundingBox.y;
                g_row_x1[i] = d.boundingBox.x + d.boundingBox.width;
                g_row_y1[i] = d.boundingBox.y + d.boundingBox.height;
            }
        }

        // Altitude correction: Panel position to be set in the layout, and the menu item is unknown before layout.
        // So,"Play the anchor once, grab the frame rectangular and line again."
        // Run once more only when this anchor is changed (opening/ changing menu items/resize) and normality shrinks once.
        // 锚点校正：面板位置要在布局里定，布局前还不知道菜单项在哪。
        // 于是"先按上一帧锚点排一次 → 拿到本帧项矩形 → 不一致就再排一次"。
        // 只在本帧锚点变化时多跑一次（首帧展开 / 换菜单项 / resize），常态一次就收敛。
        if(g_open < 0) break;
        int want = panel_anchor_for(g_open, width);
        if(want == g_panel_anchor) break;
        g_panel_anchor = want;
    }
    // Suspend one frame of colour difference (Clay is in the same frame as the element configuration)
    // 悬停上色差一帧（Clay 回调与元素配置在同一帧里）
    g_row_hover_prev = g_row_hover_now;

    render_ctx_t *ctx = render_create(pixels, width, height, stride_px);
    if(!ctx) return;

    for(int i = 0; i < cmds.length; ++i)
    {
        Clay_RenderCommand *c = &cmds.internalArray[i];
        Clay_BoundingBox    b = c->boundingBox;
        int                 x = (int) b.x, y = (int) b.y;
        int                 w = (int) b.width, h = (int) b.height;
        if(w <= 0 || h <= 0) continue;

        switch(c->commandType)
        {
        case CLAY_RENDER_COMMAND_TYPE_RECTANGLE: {
            Clay_RectangleRenderData *r  = &c->renderData.rectangle;
            Clay_CornerRadius         cr = r->cornerRadius;
            uint32_t                  col = to_rgba(r->backgroundColor);
            if(cr.topLeft > 0 || cr.topRight > 0 || cr.bottomLeft > 0 || cr.bottomRight > 0)
            {
                render_corner corners[4] = {{cr.topLeft, cr.topLeft},
                                            {cr.topRight, cr.topRight},
                                            {cr.bottomLeft, cr.bottomLeft},
                                            {cr.bottomRight, cr.bottomRight}};
                render_fill_rounded_rect(ctx, x, y, w, h, corners, col);
            } else
            {
                render_fill_rect(ctx, x, y, w, h, col);
            }
            break;
        }
        case CLAY_RENDER_COMMAND_TYPE_BORDER: {
            Clay_BorderRenderData *r  = &c->renderData.border;
            uint32_t               col = to_rgba(r->color);
            render_stroke_sides(ctx, x, y, w, h, (int) r->width.left, (int) r->width.top, (int) r->width.right,
                                (int) r->width.bottom, col, col, col, col);
            break;
        }
        case CLAY_RENDER_COMMAND_TYPE_TEXT: {
            Clay_TextRenderData *r = &c->renderData.text;
            char                 buf[512];
            int                  n = r->stringContents.length < 511 ? r->stringContents.length : 511;
            memcpy(buf, r->stringContents.chars, (size_t) n);
            buf[n] = '\0';
            int baseline = y + g_metrics.ascent;
            render_draw_text(ctx, g_font, buf, x, baseline, to_rgba(r->textColor));
            break;
        }
        case CLAY_RENDER_COMMAND_TYPE_SCISSOR_START:
            render_push_clip(ctx, x, y, w, h);
            break;
        case CLAY_RENDER_COMMAND_TYPE_SCISSOR_END:
            render_pop_clip(ctx);
            break;
        default:
            break;
        }
    }

    render_destroy(ctx);

    // Note: Panel rectangles are known after layout runs. Phase 15, beginning with the opening/release of the window.
    // "Pedestbar ∪ a really painted panel"strip (ui_mark_chrome_band) -- the panel is not transparent,
    // No page redraws are required to expand; the page is returned with a rectangle measured in a frame. There are still no scavenging areas.
    // "Clean when you're done."This is the only place to write down this frame for the next frame.
    // 注：面板矩形在布局跑完后才知道。阶段15 第四片起，开合/收起不再整窗记脏，而是
    // "顶栏 ∪ 上一帧真画过的面板"这一条带（ui_mark_chrome_band）——面板不透明，
    // 展开时无需页面重画；收起时用上一帧量到的矩形把页面还回去。仍然没有跨帧补脏区，
    // "渲染完就干净"的约定不动。这里只负责把"这一帧到底画没画面板"记下来给下一帧用。
    g_panel_drawn = (g_open >= 0) ? 1 : 0;
}
