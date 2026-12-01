#ifndef PAGE_H
#define PAGE_H

// Page level external contract (pure C, rule R2: only C/C++ border)
// The main program knows only these functions, and can never see the type lithtml/ C++.
// 页面层对外契约（纯 C，规矩 R2：唯一的 C/C++ 边界）
// 主程序只认识这几个函数，永远看不到 litehtml / C++ 类型。

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef struct page page_t;

typedef struct {
    // NULL : Automatic selection by system font
    // NULL：按系统字体自动选择
    const char *font_path;
    // NULL means Microsoft YaHei
    // NULL 表示微软雅黑
    const char *font_family;
    // Pictures/relative resource root catalogue, available as NULL
    // 图片/相对资源根目录，可为 NULL
    const char *base_dir;
    // Zero means the default size sixteen
    // 0 表示默认字号 16
    int         default_font_size;
    // Reserved field, always zero
    // 保留字段，固定为 0
    int         bold_font;
    // Color format 0xAABBGGRR; zero means white
    // 颜色格式 0xAABBGGRR；0 表示白色
    uint32_t    background;
    // 0 = litehtml built-in gumbo; 1 = Lexbor
    // 0 = litehtml 内置 gumbo；1 = Lexbor（阶段3 起默认）
    int         parser;
    // Page URL #session (include #); NULL / empty = none
    // 页面 URL 的 #片段（含 #）；NULL/空 = 无
    const char *initial_hash;
    // Stage 17 Film XXIX: Request baseline ("http://host:port"or a table of contents with tail slash).
    // The page is still file:/// open local file, but the relative URL of fitch/ XHR is analyzed using it as the baseline;
    // NULL / Empty = Follow base_dir (local file syntax).
    // 阶段17 第二十九片：请求基准（"http://host:port" 或带尾斜杠的目录）。
    // 页面仍是 file:/// 打开的本地文件，但 fetch/XHR 的相对 URL 以它为基准解析；
    // NULL/空 = 沿用 base_dir（本地文件语义）。
    const char *request_base;
    // Stage 29: The document itself is absolute URL ("file:///C:/dir/page.html"）。
    // Separate from base_dir : base_dir / page_url is a"catalogue"(relative resource, source identity,
    // The anchor resolution is used), while the browser 's location.href is** document** URL.
    // Eruda's source panel uses ajax GET location.href to extract the source code, which can only be reported in the directory
    // "unable to fitch source code". NULL / Empty = returned page_url (maintaining old behaviour).
    // 阶段29：文档自身的绝对 URL（"file:///C:/dir/page.html"）。
    // 与 base_dir 分开：base_dir / page_url 是"目录"（相对资源、storage 身份、
    // 锚点解析都用它），而浏览器的 location.href 是**文档** URL。
    // Eruda 的 sources 面板用 ajax GET location.href 取源码，给目录它只能报
    // "unable to fetch source code"。NULL/空 = 退回 page_url（保持旧行为）。
    const char *document_url;
    // Stage 35: Number of historical bars (including this document), 0 = unknown
    // 阶段35：本标签文档级历史条数（含本文档），0 = 未知
    int         doc_history_len;
    // Stage 50: sandbox does not build JS engines without allow-scripts and does not run document scripts.
    // The parent/normal page remains zero.
    // 阶段50：sandbox 无 allow-scripts 的子帧不建 JS 引擎，也不跑文档脚本。
    // 父页/普通页面保持 0。
    int         disable_scripts;
    // Stage 50: sandbox is entered before the page is built and allow-popups, etc., are in effect at the time the script is executed.
    // 阶段50：sandbox 在建页前传入，脚本执行时 allow-popups 等已经生效。
    int         sandbox_present;
    unsigned    sandbox_flags;
} page_options;

page_t *page_create(const char *html, int width, int height, const page_options *opts);
void    page_destroy(page_t *p);

// Call on change of vision (trigger reorder)
// 视口变化时调用（触发重排）
void page_set_viewport(page_t *p, int width, int height);

// Draw current document to RGBA buffer (0x AABBGGRR); successfully returned 0
// 把当前文档绘制到 RGBA 缓冲（0xAABBGGRR）；成功返回 0
int page_render(page_t *p, uint32_t *pixels, int width, int height, int stride_px);

// Redraw only the dirty area (phase 4.5): Successfully returned 0; return 1 indicates that there are no dirty areas and that the contents of the buffer zone remain valid.
// The dirty areas are accumulated by the mouse entry (litehtml ' s redraw_box), reese / re-exposure with page_invalidate full screen.
// 只重绘脏区域（阶段4.5）：成功返回 0；返回 1 表示没有任何脏区、缓冲区内容仍然有效。
// 脏区由鼠标入口自己累积（litehtml 的 redraw_box），resize / 重新暴露时用 page_invalidate 打全屏脏。
int  page_render_dirty(page_t *p, uint32_t *pixels, int width, int height, int stride_px);
void page_invalidate(page_t *p);
// Only a piece of the retrospect mark is dirty.
// 只把一块视口矩形标脏（阶段5 给 Clay 外壳用：菜单条/面板下面那一条页面要重画干净）
void page_invalidate_rect(page_t *p, int x, int y, int w, int h);

// Phase 15: Rolling pixels.
// Top_inset = the number of lines that cannot be moved at the top of the window (when there is Clay's top bar it is bar_height, none is 0).
// It only affects ** longitudinal whole-page scroll**: move the page pixels in the buffer zone as a whole once in a scroll.
// It's just the other side. Before moving, check the last refilled scroll_y / buffer dimension.
// Any one of them goes back to the whole screen — the cost of the wrong move is the wrong image, rather than drawing more.
// By main after initialization just once.
// 阶段15 第二片：滚动搬像素（blit-scroll）。
// top_inset = 窗口顶部不可搬的行数（有 Clay 顶栏时就是 bar_height，没有就是 0）。
// 只影响**纵向整页滚动**：滚动时把缓冲区里的页面像素按位移整体搬一次，
// 只重画露出来的那条边。搬之前会核对"上次渲染的 scroll_y / 缓冲尺寸"，
// 任何一条对不上就退回整屏重绘——搬错的代价是画面错位，宁可多画。
// 由 main 在初始化后调一次即可。
void page_set_top_inset(page_t *p, int top_inset);

// How many pixels have been moved (self-checking/ log)
// 已经搬过多少次像素（自检/日志用）
int  page_blit_count(page_t *p);
// Current accumulation of dirty rectangles (self-censorship; 0 means no dirty areas)
// 当前累积的脏矩形个数（自检用；0 表示没有脏区）
int  page_dirty_rect_count(page_t *p);

// Total height of document (for subsequent scroll)
// 文档总高度（用于后续滚动）
int page_document_height(page_t *p);

// Stage 6: Document title (from `<title>`, return empty string without writing). window header follows it.
// Phase 15 is ** alive**: JS modified `document.title` and the next reading is already new
// (Main cycle against frame once, change SDL_SetWindowTitle, see R27 de-record).
// 阶段6：文档标题（来自 `<title>`，没写就返回空串）。窗口标题跟着它走。
// 阶段15 起是**活**的：JS 改 `document.title` 之后，下一次读就已经是新值
// （主循环每帧比一次，变了就 SDL_SetWindowTitle，见 R27 的解除记录）。
const char *page_title(page_t *p);

// - - - - - - - Phase 4: Inputs - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
// The coordinates are ** visual mouth coordinates (pixels)**. returns 1 which indicates that the page status has changed and needs to be redrawn; 0 which indicates no change.
// The sequence of events follows SDL : move down up; Wheel is a separate article.
// -------------------------------- 阶段4：输入 --------------------------------
// 坐标都是**视口坐标（像素）**。返回 1 表示页面状态变了、需要重绘；0 表示没变化。
// 事件顺序按 SDL 来：move → down → up；wheel 单独一条。
int page_mouse_move(page_t *p, int x, int y);
int page_mouse_leave(page_t *p);
int page_mouse_down(page_t *p, int x, int y, int button);

// Stage 17 Twelfth: A number of hits. clicks > = 2 words, > = 3 rows (breather double click/tri click syntax).
// 阶段17 第十二片：带点击次数版本。clicks>=2 选词、>=3 选整行（浏览器双击/三击语义）。
int page_mouse_down_clicks(page_t *p, int x, int y, int button, int clicks);
int page_mouse_up(page_t *p, int x, int y, int button);

// Rolling wheel: delta_y > 0 means rolling down (move content up) and is contained internally in [0, document high-vision high]
// 滚轮：delta_y > 0 表示向下滚（内容上移），内部已夹在 [0, 文档高-视口高]
int page_scroll(page_t *p, int delta_y);
int page_scroll_y(page_t *p);
// Stage 15: Set absolute scroll position (negative number by 0, exceeding by maximum value). Reload / cut back with it,
// Internal walk page_scroll incremental interface, so the pattern is dirty and sent to JS scroll.
// 阶段15：设绝对滚动位置（负数按 0、超出按最大值夹取）。重载/切页恢复位置用它，
// 内部走 page_scroll 的增量接口，所以照样标脏并给 JS 派发 scroll。
void page_scroll_to(page_t *p, int y);

// Phase 7: Roller entrance. First throw the wheel event to JS and return to preventDefault instead;
// Returns 1 which indicates that the state has changed and needs to be redrawn.
// 阶段7：滚轮入口。先投 wheel 事件给 JS，回调 preventDefault 了就不滚；
// 返回 1 表示状态变了、需要重绘。
int page_wheel(page_t *p, int x, int y, int delta_y);

// Stage 12: Keyboard. Down = 1 press / 0 to lift; key is the key value of DOM ("a"/"Enter"/"ArrowDown"...),
// Key_code Yes DOM KeyCode (Enter 13 / Esc 27 / Backspace 8...) at 1 Shift / 2 Ctrl / 4 Alt / 8 Meta,
// Repeat is"hold on undisclosed repetition triggers"(event.repeat).
// Event to JS (keydown/keyup, all bubbles). returns 1 which indicates that the caller has changed DOM and needs to be redrawn.
// "Does the page prevetDefault"- Tab go to focus (stopping).
// 阶段12：键盘。down = 1 按下 / 0 抬起；key 是 DOM 的 key 值（"a" / "Enter" / "ArrowDown"…），
// key_code 是 DOM keyCode（Enter 13 / Esc 27 / Backspace 8 …），mods 位：1 Shift / 2 Ctrl / 4 Alt / 8 Meta，
// repeat 是"按住不放的重复触发"（event.repeat）。
// 事件投给 JS（keydown / keyup，都会冒泡）。返回 1 表示回调改了 DOM、需要重绘。
// prevented 非空时回传"页面是否 preventDefault 了"——Tab 走焦点要用它（拦住了就不走）。
int page_key(page_t *p, int down, const char *key, int key_code, int mods, int repeat, int *prevented);

// Phase 16 First: Text input (Unicode / IME).
// The"plug-in"in the browser is going through the channel where only keyboard events are performed
// Backspace/Delete/Keys ** Actions**. Here's the same caliber:
// Page_text_input - a paragraph** submitted** UTF -8 text inserted at cursor (SDL_EVENT_TEXT_INPUT);
// Page_text_editing IME Combination (SDL_EVENT_TEXT_EDITING),** shown and not written DOM **;
// Empty string indicates the end of a combination (screw text to go page_text_input;
// Page_editing — 1 = Focusing on editable controls (the main program switch on this basis SDL Text input, candidate window);
// Page_caret_rect — Cursor rectangles (** point of view**), given to SDL_SetTextInputArea.
// The first three returns 1 indicating the need to redraw.
// 阶段16 第一片：文本输入（Unicode / IME）。
// 浏览器里"插字"走的是 composition / textInput（insertText）这条通道，键盘事件只负责
// Backspace/Delete/方向键这类**动作**。这里照同一口径切分：
// page_text_input   —— 一段**已提交**的 UTF-8 文本插到光标处（SDL_EVENT_TEXT_INPUT 的落点）；
// page_text_editing —— IME 组合态（SDL_EVENT_TEXT_EDITING），**只显示、不写 DOM**；
// 传空串表示组合结束（提交的文本另走 page_text_input）；
// page_editing      —— 1 = 焦点正落在可编辑控件上（主程序据此开关 SDL 文本输入、摆候选窗）；
// page_caret_rect   —— 光标矩形（**视口坐标**），给 SDL_SetTextInputArea 用。
// 前三个返回 1 表示需要重绘。
int page_text_input(page_t *p, const char *utf8);
int page_text_editing(page_t *p, const char *utf8, int sel_start, int sel_len);
int page_editing(page_t *p);
int page_caret_rect(page_t *p, int *x, int *y, int *w, int *h);

// Stage 16, II: Constituency + Point Droppoint.
// The dot input box in the browser is two default actions: focus + click on the x cursor; hold the left button down.
// It's called"no anchor, no movement, no movement."This is the constituency. So here's the division:
// Page_mouse_down - Hit `<input>` (or its subpoint) focuses and sets the cursor by x; points lose focus elsewhere;
// Page_mouse_drag — Press x to move the ** active end of the constituency** during each move of the left button while holding;
// Page_sel_cp — Test with read-only: ** Code Point** of the current constituency (start < = end). There are constituency returns 1,
// No constituency/do not edit returns 0 (both end 0);
// Page_sel_text - Test read-only: Copy the original (UTF -8) of the current constituency out and return the bytes.
// The selection is done in one line only `<input>` and can be used for four actions: Shift+Sign/ Home/End amplification, Ctrl+A All,
// Mouse drags the selected text and"Inputs to replace the entire paragraph / Backspace Delete deletes when there are constituencies".
// 阶段16 第二片：选区 + 点选落点。
// 浏览器里"点进输入框"是两条默认动作：聚焦 + 按点击的 x 定光标；按住左键拖过去
// 则是"锚点不动、活动端跟手"，这就是选区。所以这里的分工是：
// page_mouse_down   —— 命中 `<input>`（或它的子节点）就聚焦，并按 x 定光标；点别处失焦；
// page_mouse_drag   —— 左键按住期间每次移动调一次，按 x 移动选区的**活动端**（锚点不动）；
// page_sel_cp       —— 测试用只读：当前选区的**码点**区间（起 <= 止）。有选区返回 1，
// 没有选区/不在编辑态返回 0（两端都写 0）；
// page_sel_text     —— 测试用只读：把当前选区的原文（UTF-8）拷进 out，返回字节数。
// 选区只做单行 `<input>`，四个动作都能用：Shift+方向键/Home/End 扩选、Ctrl+A 全选、
// 鼠标拖动选字、以及"有选区时输入替换整段 / Backspace·Delete 删整段"。
int page_mouse_drag(page_t *p, int x, int y);
int page_sel_cp(page_t *p, int *start, int *end);
int page_sel_text(page_t *p, char *out, int cap);

// Stage 17 Film XV: Page-level Solid Text(window.getSelection ()).
// There is a difference with the editorial box selection: the editing box first, which is used when the edit box does not have a constituency. Returns bytes (0 = no constituency).
// 阶段17 第十五片：页面级 Selection（window.getSelection()）的纯文本。
// 和编辑框选区是两回事：编辑框优先，编辑框没选区时才用它。返回字节数（0 = 没有选区）。
int page_selection_text(page_t *p, char *out, int cap);

// Stage 12: Focus chain.
// Page_focus_step : Tab(backwards=0) / Shift+Tab(backwards=1) by DOM document order,
// Only move between elements (`[tabindex]>=0`, `a[href]`, `button`, `input`, `select`, `textarea`,
// Turn around. returns 1 indicating a change of focus (brour/focus distributed).
// Page_focus_id : Test read-only -- id of the current focus element, no focus to empty string (`activeElement` will fall body.
// 阶段12 第二片：焦点链。
// page_focus_step：Tab（backwards=0）/ Shift+Tab（backwards=1）走一格，按 DOM 文档顺序、
// 只在"可 Tab 聚焦"的元素之间移动（`[tabindex]>=0`、`a[href]`、`button`、`input`、`select`、`textarea`），
// 到头回绕。返回 1 表示焦点变了（已派发 blur/focus）。
// page_focus_id：测试用只读——当前焦点元素的 id，没有焦点给空串（`activeElement` 会回落 body）。
int  page_focus_step(page_t *p, int backwards);
int  page_focus_id(page_t *p, char *out, int cap);

// Stage 7: Timer (setTimeout/ request AnimationFrame). The main cycle is fixed once.
// Now_ms is a single millisecond clock. returns 1 which indicates that the caller has changed DOM and needs to be redrawn.
// 阶段7：定时器（setTimeout / requestAnimationFrame）。主循环每帧调一次，
// now_ms 是单调毫秒时钟。返回 1 表示回调改了 DOM、需要重绘。
int page_tick(page_t *p, double now_ms);

// Stage 7: Test with read-only - textContent (UTF -8). Found returns 1.
// 阶段7：测试用只读——取某个 id 元素的 textContent（UTF-8）。找到返回 1。
int page_element_text(page_t *p, const char *id, char *out, int cap);

// Stage 17 40: Original dimensions (img.naturalWidth / natural Height) of a picture on the current page.
// Src parsing by page directory; file/data URI synchronized decoding and cacheing, http(s) only checking loaded caches.
// Returns 1 which means you get the dimensions.
// 阶段17 第四十片：当前页面里一张图片的原始尺寸（img.naturalWidth / naturalHeight）。
// src 按页面目录解析；文件/data URI 同步解码并缓存，http(s) 只查已加载缓存。
// 返回 1 表示拿到尺寸。
int page_active_image_size(const char *src, int *out_w, int *out_h);

// Stage 64: Decoded RGBA8 pixels (top left, non-pre-multiplier, stride=w*4) from a picture on the current page.
// The pointer belongs to the page picture cache and the caller cannot release it. Returns 1 to get pixels.
// 阶段64：取当前页面里一张图片的已解码 RGBA8 像素（左上原点、非预乘、stride=w*4）。
// 指针归页面图片缓存所有，调用方不得释放。返回 1 表示拿到像素。
int page_active_image_pixels(const char *src, int *out_w, int *out_h, const unsigned char **out_rgba);

// Stage 17, step 45: Hand over the towed file path to the upload control at the drop point.
// X/y is the window coordinates (and page_mouse_down calibre). Return 1 indicates that the drop point is indeed an upload area and an incident has been dispatched.
// 阶段17 第四十五片：把拖入的文件路径交给落点处的上传控件。
// x/y 是窗口坐标（和 page_mouse_down 同口径）。返回 1 表示落点确实是上传区并已派发事件。
int page_drop_file(page_t *p, const char *path, int x, int y);

// Phase 34: JS cross-document navigational intent (`location.assign/replace` or `<a>` click).
// JS Layers do not destroy pages; the main cycle is rotated once, and is rebuilt on the same route as F5/Ctrl+O.
// Out is the local file path (file:/// restored to C:\...); url_out is the absolute URL (inclusive of ?query#hash),
// The main cycle is used as the location.href of the new document. returns 1 which indicates that it has been retrieved and emptied.
// 阶段34：JS 发来的跨文档导航意图（`location.assign/replace` 或 `<a>` 点击）。
// JS 层不销毁页面；主循环每帧调一次，取到就按 F5/Ctrl+O 同一条路重建。
// out 是本地文件路径（file:/// 已还原成 C:\…）；url_out 是折完的绝对 URL（含 ?query#hash），
// 主循环用它当新文档的 location.href。返回 1 表示取到并已清空。
int page_take_navigation(page_t *p, char *out, int cap, int *replace, char *url_out, int url_cap);
// Phase 34: `location.reload()` intent. returns 1 which indicates that it has been retrieved and emptied.
// Url_out Get the location.href (including ?query#hash) before the reload, whereby the main cycle reads the same URL.
// 阶段34：`location.reload()` 的意图。返回 1 表示取到并已清空。
// url_out 拿到重载前的 location.href（含 ?query#hash），主循环据此重读同一 URL。
int page_take_reload(page_t *p, char *url_out, int url_cap);

// Stage 35: `history.back/forward/go` the intention when crossing out of this stack. returns 1 which is retrieved and emptied;
// Delta is the number of bars relative to the current document (-1 = previous document).
// 阶段35：`history.back/forward/go` 跨出本页栈时的意图。返回 1 表示取到并已清空；
// delta 是相对当前文档的条数（-1 = 上一文档）。
int page_take_history(page_t *p, int *delta);
// Stage 35: Tell the document-level history of the label to the page for use in history.length.
// 阶段35：把标签的文档级历史条数告诉页面，供 history.length 使用。
void page_set_doc_history_len(page_t *p, int len);
// Stage 35: file:/// URL Windows Path (the same decoder as cross-document navigation). Returns successfully 1.
// 阶段35：file:/// URL → Windows 路径（与跨文档导航同一套解码）。成功返回 1。
int page_url_to_path(const char *url, char *out, int cap);
// Stage 35: Take the location.href of the current document (including ?query#hash) and keep the full of F5 URL.
// 阶段35：取当前文档的 location.href（含 ?query#hash），给 F5 保留完整 URL。
int page_get_href(page_t *p, char *out, int cap);

// Phase 36: `<a target="_blank">` New label intent. returns 1 which is retrieved and emptied;
// Url_out is the full absolute file:/// address. The main cycle is for tagging and loading on the next frame.
// 阶段36：`<a target="_blank">` 的新标签意图。返回 1 表示取到并已清空；
// url_out 是折完的绝对 file:/// 地址。主循环负责插标签并在下一帧载入。
int page_take_new_tab(page_t *p, char *url_out, int url_cap);

// Diagnosis is read-only (phase 8 end): QuickJS currently occupied bytes for the dispenser.
// Only --churn, which is the type of memory dynamic that is diagnosed, does not match the product path.
// 诊断用只读（阶段8 收尾）：QuickJS 分配器当前占用字节数。
// 只给 --churn 这类内存走势诊断用，产品路径不调。
size_t page_js_memory(page_t *p);

// Stage 43: Host side request value. returns 0 = success, 1 = script anomaly (abnormal text in err).
// Out is the result of JS_ToCString; the object will only get `[object Object]`, which is for light probes for the host,
// Not complete CDP.
// 阶段43：宿主侧求值。返回 0 = 成功、-1 = 脚本异常（异常文本写进 err）。
// out 是 JS_ToCString 的结果；对象只会得到 `[object Object]`，这是给宿主做轻量探针用的，
// 不是完整 CDP。
int page_eval(page_t *p, const char *code, char *out, int out_cap, char *err, int err_cap);

// Phase 23 First phase: DevTools Console. On the page, console.* and uncaptured anomalies enter the ring buffer.
// Idx starts with 0 (oldest); level: 0 log/info, 1 warn, 2 error. Returns 1 to pick up.
// 阶段23 第一片：DevTools 控制台。页面里 console.* 与未捕获异常都进环形缓冲，
// idx 从 0（最旧）开始；level：0 log/info、1 warn、2 error。返回 1 表示取到。
int      page_console_count(page_t *p);
int      page_console_line(page_t *p, int idx, char *out, int cap, int *level);
void     page_console_clear(page_t *p);
// Stage 27: Host writes a line to the console ring buffer (level 0/1/2 = log/warn/error).
// For host side messages like"last crash"-- they don't belong to the page, but the user needs to see them in the same panel.
// 阶段27：宿主往控制台环形缓冲里写一行（level 0/1/2 = log/warn/error）。
// 用于"上次崩溃"这类宿主侧消息——它们不属于页面，但用户要在同一个面板里看到。
void     page_console_push(page_t *p, const char *text, int level);
unsigned page_console_version(page_t *p);

// Phase 24: Eruda DevTools (inlined 3.4.3). The first toggle / show just injected eruda.js into the page,
// Show/hide only after. Returns value = whether the panel is currently visible (1 visible/ 0 invisible or not).
// 阶段24：Eruda DevTools（内嵌 3.4.3）。首次 toggle / show 才把 eruda.js 注入页面，
// 之后 show/hide 只切显示。返回值 = 面板当前是否可见（1 可见 / 0 不可见或不可用）。
int page_devtools_toggle(page_t *p);
int page_devtools_show(page_t *p);
int page_devtools_hide(page_t *p);

// Diagnosis (phase 8 end): exit from JS / event/diff, simply repeat"build tree + render + throw old tree"N times.
// Render_flag = 0 = only render. Only for --build N, product path unmodified.
// 诊断用（阶段8 收尾）：脱离 JS/事件/diff，纯粹重复"建树 + render + 丢旧树" N 次。
// render_flag = 0 时只建树不 render。只给 --build N 用，产品路径不调。
int page_rebuild_bench(page_t *p, int n);
int page_build_only_bench(page_t *p, int n);

// Diagnosis read-only: number of elements in comparison table (scale per tree)
// 诊断用只读：对照表里的元素个数（每棵树的规模）
size_t page_element_count(page_t *p);

// Current CSS Cursor: 0 = arrow, 1 = hand (pointer), 2 = text (text)
// 当前 CSS cursor：0 = 箭头，1 = 手型（pointer），2 = 文本（text）
int page_cursor(page_t *p);

#ifdef __cplusplus
}
#endif

#endif /* PAGE_H */
