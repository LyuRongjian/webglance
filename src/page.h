#ifndef PAGE_H
#define PAGE_H

/*
 * 页面层对外契约（纯 C，规矩 R2：唯一的 C/C++ 边界）
 * 主程序只认识这几个函数，永远看不到 litehtml / C++ 类型。
 */

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef struct page page_t;

typedef struct {
    const char *font_path;         /* NULL：按系统字体自动选择 */
    const char *font_family;       /* NULL："Microsoft YaHei" */
    const char *base_dir;          /* 图片/相对资源根目录，可为 NULL */
    int         default_font_size; /* 0：默认 16 */
    int         bold_font;         /* 预留，0 */
    uint32_t    background;        /* 0xAABBGGRR；0 表示白色 */
    int         parser;            /* 0 = litehtml 内置 gumbo；1 = Lexbor（阶段3 起默认） */
    const char *initial_hash;      /* 页面 URL 的 #片段（含 #）；NULL/空 = 无 */
    /* 阶段17 第二十九片：请求基准（"http://host:port" 或带尾斜杠的目录）。
     * 页面仍是 file:/// 打开的本地文件，但 fetch/XHR 的相对 URL 以它为基准解析；
     * NULL/空 = 沿用 base_dir（本地文件语义）。 */
    const char *request_base;
    /* 阶段29：文档自身的绝对 URL（"file:///C:/dir/page.html"）。
     * 与 base_dir 分开：base_dir / page_url 是"目录"（相对资源、storage 身份、
     * 锚点解析都用它），而浏览器的 location.href 是**文档** URL。
     * Eruda 的 sources 面板用 ajax GET location.href 取源码，给目录它只能报
     * "unable to fetch source code"。NULL/空 = 退回 page_url（保持旧行为）。 */
    const char *document_url;
    int         doc_history_len;   /* 阶段35：本标签文档级历史条数（含本文档），0 = 未知 */
    /* 阶段50：sandbox 无 allow-scripts 的子帧不建 JS 引擎，也不跑文档脚本。
     * 父页/普通页面保持 0。 */
    int         disable_scripts;
    /* 阶段50：sandbox 在建页前传入，脚本执行时 allow-popups 等已经生效。 */
    int         sandbox_present;
    unsigned    sandbox_flags;
} page_options;

page_t *page_create(const char *html, int width, int height, const page_options *opts);
void    page_destroy(page_t *p);

/* 视口变化时调用（触发重排） */
void page_set_viewport(page_t *p, int width, int height);

/* 把当前文档绘制到 RGBA 缓冲（0xAABBGGRR）；成功返回 0 */
int page_render(page_t *p, uint32_t *pixels, int width, int height, int stride_px);

/* 只重绘脏区域（阶段4.5）：成功返回 0；返回 1 表示没有任何脏区、缓冲区内容仍然有效。
 * 脏区由鼠标入口自己累积（litehtml 的 redraw_box），resize / 重新暴露时用 page_invalidate 打全屏脏。 */
int  page_render_dirty(page_t *p, uint32_t *pixels, int width, int height, int stride_px);
void page_invalidate(page_t *p);
/* 只把一块视口矩形标脏（阶段5 给 Clay 外壳用：菜单条/面板下面那一条页面要重画干净） */
void page_invalidate_rect(page_t *p, int x, int y, int w, int h);

/* 阶段15 第二片：滚动搬像素（blit-scroll）。
 * top_inset = 窗口顶部不可搬的行数（有 Clay 顶栏时就是 bar_height，没有就是 0）。
 * 只影响**纵向整页滚动**：滚动时把缓冲区里的页面像素按位移整体搬一次，
 * 只重画露出来的那条边。搬之前会核对"上次渲染的 scroll_y / 缓冲尺寸"，
 * 任何一条对不上就退回整屏重绘——搬错的代价是画面错位，宁可多画。
 * 由 main 在初始化后调一次即可。 */
void page_set_top_inset(page_t *p, int top_inset);

/* 已经搬过多少次像素（自检/日志用） */
int  page_blit_count(page_t *p);
/* 当前累积的脏矩形个数（自检用；0 表示没有脏区） */
int  page_dirty_rect_count(page_t *p);

/* 文档总高度（用于后续滚动） */
int page_document_height(page_t *p);

/* 阶段6：文档标题（来自 `<title>`，没写就返回空串）。窗口标题跟着它走。
 * 阶段15 起是**活**的：JS 改 `document.title` 之后，下一次读就已经是新值
 * （主循环每帧比一次，变了就 SDL_SetWindowTitle，见 R27 的解除记录）。 */
const char *page_title(page_t *p);

/* -------------------------------- 阶段4：输入 --------------------------------
 * 坐标都是**视口坐标（像素）**。返回 1 表示页面状态变了、需要重绘；0 表示没变化。
 * 事件顺序按 SDL 来：move → down → up；wheel 单独一条。
 */
int page_mouse_move(page_t *p, int x, int y);
int page_mouse_leave(page_t *p);
int page_mouse_down(page_t *p, int x, int y, int button);

/* 阶段17 第十二片：带点击次数版本。clicks>=2 选词、>=3 选整行（浏览器双击/三击语义）。 */
int page_mouse_down_clicks(page_t *p, int x, int y, int button, int clicks);
int page_mouse_up(page_t *p, int x, int y, int button);

/* 滚轮：delta_y > 0 表示向下滚（内容上移），内部已夹在 [0, 文档高-视口高] */
int page_scroll(page_t *p, int delta_y);
int page_scroll_y(page_t *p);
/* 阶段15：设绝对滚动位置（负数按 0、超出按最大值夹取）。重载/切页恢复位置用它，
 * 内部走 page_scroll 的增量接口，所以照样标脏并给 JS 派发 scroll。 */
void page_scroll_to(page_t *p, int y);

/* 阶段7：滚轮入口。先投 wheel 事件给 JS，回调 preventDefault 了就不滚；
 * 返回 1 表示状态变了、需要重绘。 */
int page_wheel(page_t *p, int x, int y, int delta_y);

/* 阶段12：键盘。down = 1 按下 / 0 抬起；key 是 DOM 的 key 值（"a" / "Enter" / "ArrowDown"…），
 * key_code 是 DOM keyCode（Enter 13 / Esc 27 / Backspace 8 …），mods 位：1 Shift / 2 Ctrl / 4 Alt / 8 Meta，
 * repeat 是"按住不放的重复触发"（event.repeat）。
 * 事件投给 JS（keydown / keyup，都会冒泡）。返回 1 表示回调改了 DOM、需要重绘。
 * prevented 非空时回传"页面是否 preventDefault 了"——Tab 走焦点要用它（拦住了就不走）。 */
int page_key(page_t *p, int down, const char *key, int key_code, int mods, int repeat, int *prevented);

/* 阶段16 第一片：文本输入（Unicode / IME）。
 * 浏览器里"插字"走的是 composition / textInput（insertText）这条通道，键盘事件只负责
 * Backspace/Delete/方向键这类**动作**。这里照同一口径切分：
 *   page_text_input   —— 一段**已提交**的 UTF-8 文本插到光标处（SDL_EVENT_TEXT_INPUT 的落点）；
 *   page_text_editing —— IME 组合态（SDL_EVENT_TEXT_EDITING），**只显示、不写 DOM**；
 *                        传空串表示组合结束（提交的文本另走 page_text_input）；
 *   page_editing      —— 1 = 焦点正落在可编辑控件上（主程序据此开关 SDL 文本输入、摆候选窗）；
 *   page_caret_rect   —— 光标矩形（**视口坐标**），给 SDL_SetTextInputArea 用。
 * 前三个返回 1 表示需要重绘。 */
int page_text_input(page_t *p, const char *utf8);
int page_text_editing(page_t *p, const char *utf8, int sel_start, int sel_len);
int page_editing(page_t *p);
int page_caret_rect(page_t *p, int *x, int *y, int *w, int *h);

/* 阶段16 第二片：选区 + 点选落点。
 * 浏览器里"点进输入框"是两条默认动作：聚焦 + 按点击的 x 定光标；按住左键拖过去
 * 则是"锚点不动、活动端跟手"，这就是选区。所以这里的分工是：
 *   page_mouse_down   —— 命中 `<input>`（或它的子节点）就聚焦，并按 x 定光标；点别处失焦；
 *   page_mouse_drag   —— 左键按住期间每次移动调一次，按 x 移动选区的**活动端**（锚点不动）；
 *   page_sel_cp       —— 测试用只读：当前选区的**码点**区间（起 <= 止）。有选区返回 1，
 *                       没有选区/不在编辑态返回 0（两端都写 0）；
 *   page_sel_text     —— 测试用只读：把当前选区的原文（UTF-8）拷进 out，返回字节数。
 * 选区只做单行 `<input>`，四个动作都能用：Shift+方向键/Home/End 扩选、Ctrl+A 全选、
 * 鼠标拖动选字、以及"有选区时输入替换整段 / Backspace·Delete 删整段"。 */
int page_mouse_drag(page_t *p, int x, int y);
int page_sel_cp(page_t *p, int *start, int *end);
int page_sel_text(page_t *p, char *out, int cap);

/* 阶段17 第十五片：页面级 Selection（window.getSelection()）的纯文本。
 * 和编辑框选区是两回事：编辑框优先，编辑框没选区时才用它。返回字节数（0 = 没有选区）。 */
int page_selection_text(page_t *p, char *out, int cap);

/* 阶段12 第二片：焦点链。
 * page_focus_step：Tab（backwards=0）/ Shift+Tab（backwards=1）走一格，按 DOM 文档顺序、
 * 只在"可 Tab 聚焦"的元素之间移动（`[tabindex]>=0`、`a[href]`、`button`、`input`、`select`、`textarea`），
 * 到头回绕。返回 1 表示焦点变了（已派发 blur/focus）。
 * page_focus_id：测试用只读——当前焦点元素的 id，没有焦点给空串（`activeElement` 会回落 body）。 */
int  page_focus_step(page_t *p, int backwards);
int  page_focus_id(page_t *p, char *out, int cap);

/* 阶段7：定时器（setTimeout / requestAnimationFrame）。主循环每帧调一次，
 * now_ms 是单调毫秒时钟。返回 1 表示回调改了 DOM、需要重绘。 */
int page_tick(page_t *p, double now_ms);

/* 阶段7：测试用只读——取某个 id 元素的 textContent（UTF-8）。找到返回 1。 */
int page_element_text(page_t *p, const char *id, char *out, int cap);

/* 阶段17 第四十片：当前页面里一张图片的原始尺寸（img.naturalWidth / naturalHeight）。
 * src 按页面目录解析；文件/data URI 同步解码并缓存，http(s) 只查已加载缓存。
 * 返回 1 表示拿到尺寸。 */
int page_active_image_size(const char *src, int *out_w, int *out_h);

/* 阶段64：取当前页面里一张图片的已解码 RGBA8 像素（左上原点、非预乘、stride=w*4）。
 * 指针归页面图片缓存所有，调用方不得释放。返回 1 表示拿到像素。 */
int page_active_image_pixels(const char *src, int *out_w, int *out_h, const unsigned char **out_rgba);

/* 阶段17 第四十五片：把拖入的文件路径交给落点处的上传控件。
 * x/y 是窗口坐标（和 page_mouse_down 同口径）。返回 1 表示落点确实是上传区并已派发事件。 */
int page_drop_file(page_t *p, const char *path, int x, int y);

/* 阶段34：JS 发来的跨文档导航意图（`location.assign/replace` 或 `<a>` 点击）。
 * JS 层不销毁页面；主循环每帧调一次，取到就按 F5/Ctrl+O 同一条路重建。
 *  out 是本地文件路径（file:/// 已还原成 C:\…）；url_out 是折完的绝对 URL（含 ?query#hash），
 *  主循环用它当新文档的 location.href。返回 1 表示取到并已清空。 */
int page_take_navigation(page_t *p, char *out, int cap, int *replace, char *url_out, int url_cap);
/* 阶段34：`location.reload()` 的意图。返回 1 表示取到并已清空。
 * url_out 拿到重载前的 location.href（含 ?query#hash），主循环据此重读同一 URL。 */
int page_take_reload(page_t *p, char *url_out, int url_cap);

/* 阶段35：`history.back/forward/go` 跨出本页栈时的意图。返回 1 表示取到并已清空；
 * delta 是相对当前文档的条数（-1 = 上一文档）。 */
int page_take_history(page_t *p, int *delta);
/* 阶段35：把标签的文档级历史条数告诉页面，供 history.length 使用。 */
void page_set_doc_history_len(page_t *p, int len);
/* 阶段35：file:/// URL → Windows 路径（与跨文档导航同一套解码）。成功返回 1。 */
int page_url_to_path(const char *url, char *out, int cap);
/* 阶段35：取当前文档的 location.href（含 ?query#hash），给 F5 保留完整 URL。 */
int page_get_href(page_t *p, char *out, int cap);

/* 阶段36：`<a target="_blank">` 的新标签意图。返回 1 表示取到并已清空；
 * url_out 是折完的绝对 file:/// 地址。主循环负责插标签并在下一帧载入。 */
int page_take_new_tab(page_t *p, char *url_out, int url_cap);

/* 诊断用只读（阶段8 收尾）：QuickJS 分配器当前占用字节数。
 * 只给 --churn 这类内存走势诊断用，产品路径不调。 */
size_t page_js_memory(page_t *p);

/* 阶段43：宿主侧求值。返回 0 = 成功、-1 = 脚本异常（异常文本写进 err）。
 * out 是 JS_ToCString 的结果；对象只会得到 `[object Object]`，这是给宿主做轻量探针用的，
 * 不是完整 CDP。 */
int page_eval(page_t *p, const char *code, char *out, int out_cap, char *err, int err_cap);

/* 阶段23 第一片：DevTools 控制台。页面里 console.* 与未捕获异常都进环形缓冲，
 * idx 从 0（最旧）开始；level：0 log/info、1 warn、2 error。返回 1 表示取到。 */
int      page_console_count(page_t *p);
int      page_console_line(page_t *p, int idx, char *out, int cap, int *level);
void     page_console_clear(page_t *p);
/* 阶段27：宿主往控制台环形缓冲里写一行（level 0/1/2 = log/warn/error）。
 * 用于"上次崩溃"这类宿主侧消息——它们不属于页面，但用户要在同一个面板里看到。 */
void     page_console_push(page_t *p, const char *text, int level);
unsigned page_console_version(page_t *p);

/* 阶段24：Eruda DevTools（内嵌 3.4.3）。首次 toggle / show 才把 eruda.js 注入页面，
 * 之后 show/hide 只切显示。返回值 = 面板当前是否可见（1 可见 / 0 不可见或不可用）。 */
int page_devtools_toggle(page_t *p);
int page_devtools_show(page_t *p);
int page_devtools_hide(page_t *p);

/* 诊断用（阶段8 收尾）：脱离 JS/事件/diff，纯粹重复"建树 + render + 丢旧树" N 次。
 * render_flag = 0 时只建树不 render。只给 --build N 用，产品路径不调。 */
int page_rebuild_bench(page_t *p, int n);
int page_build_only_bench(page_t *p, int n);

/* 诊断用只读：对照表里的元素个数（每棵树的规模） */
size_t page_element_count(page_t *p);

/* 当前 CSS cursor：0 = 箭头，1 = 手型（pointer），2 = 文本（text） */
int page_cursor(page_t *p);

#ifdef __cplusplus
}
#endif

#endif /* PAGE_H */
