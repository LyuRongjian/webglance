#ifndef UI_SHELL_H
#define UI_SHELL_H

/*
 * 阶段5：Clay 原生外壳层（纯 C）
 *
 * 职责边界（规矩 R2 / R9）：
 *   - 只用 Clay 做布局、只用 render_olive 画像素；
 *   - **不认识 litehtml、不认识 DOM、不认识 JS**，页面层也不知道它的存在；
 *   - 因此两棵树互不干扰：外壳重绘不会触发页面重排，页面重建也不会动外壳状态。
 *
 * 坐标一律是**视口坐标**（与页面层同一个坐标系），y=0 是窗口客户区顶边。
 */

#ifdef __cplusplus
extern "C" {
#endif

#include <stdint.h>

/* 1 = 成功；失败（Clay 内存/字体）返回 0，主循环会退化成"没有外壳"继续跑 */
int  ui_init(int width, int height);
void ui_shutdown(void);
void ui_set_bounds(int width, int height);

/* 顶栏右侧显示的页面状态（由 main 从 page_* 取，外壳不主动问页面） */
void ui_set_status(int doc_height, int scroll_y, int viewport_h);

int  ui_bar_height(void);
int  ui_is_open(void);   /* 有展开面板返回 1 */

/* ------------------------- 阶段15 第三片：标签条 -------------------------
 * 外壳只负责"画出来 + 报告点了谁"，标签的开关/切换由主循环执行（R20）。
 * 标签多于 1 个时才占一行（单标签保持原来的 32px 顶栏，老截图不受影响）。 */
#define UI_TAB_MAX 6

void ui_set_tabs(int count, int active_tab, const char *const *titles);
int  ui_take_tab_click(void);  /* 点了第几个标签；-1 = 没点 */
int  ui_take_tab_close(void);  /* 点了第几个标签的关闭；-1 = 没点 */
int  ui_take_tab_new(void);    /* 1 = 点了末尾的"+" */

/* 只读：上一帧第 i 个标签 / 关闭按钮 / "+" 的矩形（视口坐标）。没排过版返回 0 */
int  ui_tab_bounds(int idx, int *x0, int *y0, int *x1, int *y1);
int  ui_tab_close_bounds(int idx, int *x0, int *y0, int *x1, int *y1);
int  ui_tab_new_bounds(int *x0, int *y0, int *x1, int *y1);

/* 指针事件：返回 1 表示"外壳吃掉了"（主循环不该再把它投给页面） */
int  ui_pointer_move(int x, int y);
int  ui_pointer_down(int x, int y);
int  ui_pointer_up(int x, int y);
int  ui_pointer_leave(void);

/* 取外壳脏区（视口坐标，右下开区间）：1 = 有，并把矩形填好；0 = 没变化 */
int  ui_take_dirty(int *x0, int *y0, int *x1, int *y1);

/* 把外壳画到帧缓冲（叠在页面之上）；调用前先让页面把那块区域重画干净 */
void ui_render(uint32_t *pixels, int width, int height, int stride_px);

/* 验收用：强制打开某个面板（0 视图 / 1 关于），--ui-panel 用 */
void ui_force_panel(int idx);

/* ------------------------- 阶段23 第一片：DevTools 控制台 -------------------------
 * 底部抽屉显示页面层送来的 console/异常行。外壳只负责画和滚，不认识 JS。
 * lines 的所有权仍在调用方；ui_set_console 会复制。 */
void ui_set_console(int open, const char *const *lines, const int *levels, int count);
int  ui_console_is_open(void);
int  ui_console_y0(void);
int  ui_console_height(void);
int  ui_console_scroll(int delta); /* 正数往回翻（看更旧的行），返回 1 = 有变化 */

/* 只读：上一帧面板矩形（视口坐标）。没展开时返回 0 */
int  ui_panel_bounds(int *x0, int *y0, int *x1, int *y1);

/* 只读：上一帧菜单项矩形（视口坐标，0 文件 / 1 视图 / 2 关于）。
 * 验收用：自检要断言"面板左边界 == 被点那一项的左边界"。没排过版返回 0 */
int  ui_menu_item_bounds(int idx, int *x0, int *y0, int *x1, int *y1);

/* 只读：这个点是否被外壳占着（顶栏整条 / 展开的面板矩形）。
 * 纯查询、不改悬停状态——滚轮这类"没有 motion 事件、只有坐标"的输入要靠它判归属，
 * 不能复用"上一次 motion 留下的 over_ui"（R24）。 */
int  ui_hit_test(int x, int y);

/* ------------------------- 阶段6：面板里的可点项 -------------------------
 * 外壳**只报告"用户点了哪一项"**，具体做什么由主循环执行（R20 的分层不许破：
 * 外壳不认识文件、不认识 litehtml，更不许自己退出进程）。 */
enum
{
    UI_ACTION_NONE   = 0,
    UI_ACTION_OPEN   = 1, /* 打开本地 HTML（Ctrl+O） */
    UI_ACTION_RELOAD = 2, /* 重新载入当前页面（F5） */
    UI_ACTION_QUIT   = 3  /* 退出（Ctrl+Q） */
};

/* 取出一个待执行动作并清零；没有动作返回 UI_ACTION_NONE */
int  ui_take_action(void);

/* 只读：上一帧面板行的矩形（0 打开 / 1 重新载入 / 2 退出）。没展开或没排过版返回 0 */
int  ui_panel_row_bounds(int idx, int *x0, int *y0, int *x1, int *y1);

#ifdef __cplusplus
}
#endif

#endif /* UI_SHELL_H */
