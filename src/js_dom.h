// EN: js_dom.h — QuickJS runtime, DOM bindings, event dispatch, and timers.
// ZH: js_dom.h —— QuickJS 运行时、DOM 绑定、事件分发和定时器。
// EN: Design notes:
// ZH: 设计要点：
// EN: - The mutable DOM lives in a Lexbor tree; litehtml only lays out and paints.
// ZH: - 可变 DOM 用 Lexbor 树承载，litehtml 只负责布局和绘制。
// EN: - After JS mutates the DOM, the caller rebuilds the whole litehtml document
//     (litehtml keeps rebuild_render_tree private).
// ZH: - JS 改完 DOM 后由调用方整棵重建 litehtml 文档（litehtml 的
//     rebuild_render_tree 是私有的）。
// EN: - Since stage 4 the runtime outlives script execution: callbacks registered
//     by addEventListener must live until the page ends, otherwise clicks do
//     nothing. The engine lifetime therefore equals the page lifetime.
// ZH: - 阶段4 起运行时不再随脚本结束销毁：addEventListener 注册的回调要活到
//     页面结束，否则点一下什么都没发生。所以引擎生命期 = page 生命期。
// EN: - Since stage 7 the engine also owns the timer queue (setTimeout /
//     requestAnimationFrame). It has no thread or loop of its own; the main loop
//     calls js_tick once per frame (R12 still holds).
// ZH: - 阶段7 起引擎还持有定时器队列（setTimeout / requestAnimationFrame）。
//     它没有自己的线程或循环，由主循环每帧调 js_tick 推一次（R12 照旧成立）。
// EN: - This file does not touch SDL or the framebuffer (R2), and does not modify
//     third-party sources (R1).
// ZH: - 本文件不碰 SDL、不碰帧缓冲（R2），也不改任何第三方源码（R1）。
// EN: - Scroll position belongs to the page layer; JS reads and writes it only
//     through js_host callbacks (the JS layer does not know litehtml).
// ZH: - 滚动位置属于页面层，JS 只能通过 js_host 回调读写它（JS 层不认识
//     litehtml）。
#ifndef WEBGLANCE_JS_DOM_H
#define WEBGLANCE_JS_DOM_H

#include <cstddef>

struct lxb_html_document;
typedef struct lxb_html_document lxb_html_document_t;
struct lxb_dom_node;
typedef struct lxb_dom_node lxb_dom_node_t;

namespace mini_ele
{
// EN: Element geometry selector (the `which` argument of `elem_metric`).
// ZH: 元素几何取值项（`elem_metric` 的 `which` 参数）。
// EN: The order is fixed: JS accessors pass the same number as a magic value,
//     so both sides must stay in sync.
// ZH: 顺序固定：JS 层的访问器用同一个编号当 magic 传下来，两边必须一致。
enum js_metric
{
    js_metric_client_width = 0,
    js_metric_client_height,
    js_metric_scroll_width,
    js_metric_scroll_height,
    js_metric_offset_left,
    js_metric_offset_top,
    js_metric_offset_width,
    js_metric_offset_height,
    js_metric_doc_left,
    js_metric_doc_top
};

// EN: Host hooks for page scroll position (implemented in page_litehtml.cpp;
//     the JS layer only calls these function pointers).
// ZH: 页面滚动位置的宿主钩子（由 page_litehtml.cpp 实现，JS 层只调这几个
//     函数指针）。
struct js_host
{
    void *user;
    // EN: Current scroll offset in pixels.
    // ZH: 当前滚动位置（px）。
    int (*scroll_y)(void *user);
    // EN: Maximum scroll offset in pixels.
    // ZH: 最大滚动位置（px）。
    int (*scroll_max)(void *user);
    // EN: Set the absolute offset (the host clamps it, marks dirty, and dispatches
    //     the scroll event).
    // ZH: 设绝对位置（宿主负责夹取、标脏、发 scroll 事件）。
    void (*set_scroll_y)(void *user, int y);

    // EN: Stage 10: element-level scrolling for `overflow: auto/scroll`
    //     containers.
    // ZH: 阶段10：元素级滚动（`overflow: auto/scroll` 容器）。
    // EN: Read: horizontal = 0 returns scrollTop, 1 returns scrollLeft, and -1
    //     means the node is not a scroll container (JS then returns 0, matching
    //     a plain div whose scrollTop is always 0).
    // ZH: 读：horizontal = 0 取 scrollTop、1 取 scrollLeft，返回当前偏移；
    //     不是滚动容器返回 -1（JS 层据此按 0 返回，和浏览器“普通 div 的
    //     scrollTop 恒为 0”一致）。
    // EN: Write: absolute value; the host clamps it, dirties only the container
    //     box, and dispatches scroll on the container itself.
    // ZH: 写：绝对值，宿主负责夹取、只脏容器盒子、并在容器自己身上派发
    //     scroll 事件。
    int (*elem_scroll)(void *user, lxb_dom_node_t *node, int horizontal);
    void (*set_elem_scroll)(void *user, lxb_dom_node_t *node, int horizontal, int value);

    // EN: Stage 11: element geometry (clientWidth/clientHeight,
    //     scrollWidth/scrollHeight, offsetLeft/Top/Width/Height).
    // ZH: 阶段11：元素几何（clientWidth/clientHeight、
    //     scrollWidth/scrollHeight、offsetLeft/Top/Width/Height）。
    // EN: `which` is one of the js_metric_* values above; -1 means no layout
    //     (not an element, or no render_item), and JS reports 0.
    // ZH: which 取上面的 js_metric_*；拿不到布局（不是元素/没有 render_item）
    //     返回 -1，JS 层按 0 交回。
    // EN: Document scrolling elements (documentElement / body) do not use this
    //     hook; JS computes them from the viewport size and scroll_max.
    // ZH: 文档滚动元素（documentElement / body）不用这个钩子，JS 层自己用
    //     视口尺寸 + scroll_max 算。
    int (*elem_metric)(void *user, lxb_dom_node_t *node, int which);

    // EN: offsetParent: the browser rule is "nearest positioned ancestor /
    //     body". NULL means there is none (fixed elements, or nodes outside the
    //     layout tree), and JS returns null.
    // ZH: offsetParent：浏览器口径是“最近的定位祖先 / body”。返回 NULL 表示
    //     没有（fixed 元素、或节点不在布局树里），JS 层据此给 null。
    lxb_dom_node_t *(*offset_parent)(void *user, lxb_dom_node_t *node);

    // EN: Stage 17, part 7: viewport-coordinate hit test for
    //     `document.elementFromPoint`.
    // ZH: 阶段17 第七片：按视口坐标命中（`document.elementFromPoint` 用）。
    // EN: x/y are viewport coordinates (same convention as
    //     getBoundingClientRect); the host adds page scroll itself. NULL means
    //     the point hit empty space.
    // ZH: x/y 是视口坐标（与 getBoundingClientRect 同口径），宿主自己加页面
    //     滚动。命中不到返回 NULL（点在空白处）。
    lxb_dom_node_t *(*hit_test)(void *user, int x, int y);

    // EN: Stage 17, part 8: used by `caretPositionFromPoint`. x is the viewport
    //     x coordinate and node is the editable box (input/textarea).
    // ZH: 阶段17 第八片：`caretPositionFromPoint` 用。x 是视口横坐标；node 是
    //     编辑框（input/textarea）。
    // EN: On success it writes the byte offset of the nearest code-point
    //     boundary into *byte_offset and returns 0; on failure it returns -1.
    // ZH: 成功时把“离 x 最近的码点边界”的字节下标写进 *byte_offset 并返回 0，
    //     失败返回 -1。
    int (*caret_at_x)(void *user, lxb_dom_node_t *node, int x, int *byte_offset);

    // EN: Stage 17, part 10: read path for `getComputedStyle`. prop is a
    //     kebab-case CSS name such as "font-size".
    // ZH: 阶段17 第十片：`getComputedStyle` 的读取口。prop 是 kebab-case 的
    //     CSS 名（"font-size"）。
    // EN: On success it writes the value into buf (UTF-8, NUL-terminated) and
    //     returns the length; an unsupported name returns -1. Only fields that
    //     litehtml css_properties actually stores are exposed: font-family,
    //     font-weight, opacity, and transform are not stored, so the host
    //     returns -1 and JS reports an empty string instead of inventing a value.
    // ZH: 成功把值写进 buf（UTF-8，NUL 结尾）并返回写入长度；不支持的名字
    //     返回 -1。只看 litehtml css_properties 真有的字段：font-family /
    //     font-weight / opacity / transform 这些它没存，宿主如实返回 -1，
    //     JS 层给空串，不编值。
    int (*computed_style)(void *user, lxb_dom_node_t *node, const char *prop, char *buf, int cap);

    // EN: Stage 12, part 2: focus chain. Focus state lives in the page layer
    //     (page::focus_node); the JS layer only reads it or asks to change it.
    // ZH: 阶段12 第二片：焦点链。焦点状态存在页面层（page::focus_node），
    //     JS 层只是读它/请它改。
    // EN: get_focus: returns the current focus node, or NULL when nothing is
    //     focused (JS then reports document.body as activeElement).
    // ZH: get_focus：返回当前焦点节点，没有焦点返回 NULL（JS 层据此把
    //     activeElement 交回 body）。
    // EN: set_focus: sets focus; NULL means blur. Returns 1 only when focus
    //     actually changed. The host dispatches blur (old) and focus (new); the
    //     JS layer does not dispatch them itself, avoiding double events.
    // ZH: set_focus：设焦点，node 传 NULL 表示失焦（blur）。返回 1 表示焦点
    //     真的变了；宿主负责派发 blur（旧）/ focus（新），JS 层不自己发事件
    //     （避免两边各发一次）。
    lxb_dom_node_t *(*get_focus)(void *user);
    int (*set_focus)(void *user, lxb_dom_node_t *node);

    // EN: Stage 12, part 3: input value and caret. The source of truth for
    //     value is the DOM text child; the host reads and writes it.
    // ZH: 阶段12 第三片：输入框的值与光标。value 的真源在 DOM 文本子节点里，
    //     宿主负责读写。
    // EN: The JS layer only moves `element.value` and `selectionStart`; it does
    //     not store the value itself.
    // ZH: JS 层只做 `element.value` / `selectionStart` 两个属性的搬运，不自己
    //     存值。
    size_t (*get_value)(void *user, lxb_dom_node_t *node, char *out, int cap);
    void (*set_value)(void *user, lxb_dom_node_t *node, const char *text);
    // EN: Caret index in bytes; -1 when the node is not editable.
    // ZH: 光标下标（字节）；不在编辑态返回 -1。
    int (*get_caret)(void *user, lxb_dom_node_t *node);
    void (*set_caret)(void *user, lxb_dom_node_t *node, int caret);

    // EN: Stage 16, part 2: selection. Both ends are code-point indices (same
    //     convention as selectionStart/selectionEnd).
    // ZH: 阶段16 第二片：选区。两端都是码点下标（与
    //     selectionStart/selectionEnd 同口径）。
    // EN: get_sel: returns 1 with start/end when a selection exists (start <=
    //     end); returns 0 and writes both ends at the caret when there is no
    //     selection; returns -1 when the node is not editable (JS treats it as
    //     a collapsed caret).
    // ZH: get_sel：有选区返回 1 并把起止写进 start/end（起 <= 止）；没有选区
    //     返回 0、两端都写成光标位置；不在编辑态返回 -1（JS 层按“值为同一
    //     点”处理）。
    // EN: set_sel: sets a selection by code-point indices; start == end moves
    //     the caret and clears the selection.
    // ZH: set_sel：按码点下标设选区；start == end 表示只挪光标、清掉选区。
    int (*get_sel)(void *user, lxb_dom_node_t *node, int *start, int *end);
    void (*set_sel)(void *user, lxb_dom_node_t *node, int start, int end);

    // EN: Stage 13, part 1: persist localStorage. The serialization format is
    //     defined by the JS layer; the page layer only reads and writes the byte
    //     string and neither knows the key-value pairs nor the format.
    // ZH: 阶段13 第一片：localStorage 落盘。序列化格式由 JS 层定，页面层只
    //     负责“把这串字节读出来 / 存进去”，它不认识键值对，也不知道格式
    //     （换存储位置/换文件不影响格式）。
    // EN: storage_read: reads the whole store into out and returns the byte
    //     count; 0 means no store or a read failure.
    // ZH: storage_read：把整个库的文本读进 out，返回字节数；没有库/读失败
    //     返回 0。
    // EN: storage_write: overwrites the whole store and returns 1 on success.
    //     Every change writes the full store (usually tens of bytes to a few KB)
    //     with no incremental path and no debounce: debouncing would require a
    //     separate flush design for "last write before the process is killed".
    // ZH: storage_write：整体覆盖写，返回 1 成功。每次改动都整份写（库通常
    //     几十字节到几 KB，不做增量、不做防抖：一防抖就得为“进程被杀前最后
    //     一次写”再设计一套 flush）。
    size_t (*storage_read)(void *user, char *out, int cap);
    int (*storage_write)(void *user, const char *text, int len);

    // EN: Stage 13, part 3: the localStorage `storage` event must go to
    //     *other* pages that share the same store.
    // ZH: 阶段13 第三片：localStorage 的 `storage` 事件要“发给同一个库的
    //     别的页面”。
    // EN: storage_ident: returns the same string for the same store (the page
    //     layer can simply use the path). 0 means the page layer provides no
    //     identity, so the hook is treated as absent in this process.
    // ZH: storage_ident：同一份库（同一个 .dat 文件）返回同一串（页面层直接
    //     给路径即可）。返回 0 = 页面层不提供身份 → 只在本进程内按“钩子不
    //     存在”处理。
    // EN: storage_stamp: the store generation; a change means another window or
    //     process wrote it. Our own write must also advance the generation,
    //     otherwise the next tick would treat our write as an outside change.
    //     0 means there is no store file.
    // ZH: storage_stamp：库的“代”，变了说明别人写过（另一个窗口/进程）；自己
    //     写完也要能反映新的代，否则下一次 tick 会把自己的写当成“外面改
    //     的”。返回 0 = 没有库文件。
    // EN: page_url: the document URL for the storage event's url field, shaped
    //     like "file:///…/". An empty string is used when unavailable.
    // ZH: page_url：document 的 URL（storage 事件的 url 字段用），形如
    //     "file:///…/"。拿不到就给空串（事件里 url 就是 ""）。
    size_t (*storage_ident)(void *user, char *out, int cap);
    long long (*storage_stamp)(void *user);
    size_t (*page_url)(void *user, char *out, int cap);
    // EN: Stage 29: the *document's* absolute URL ("file:///C:/dir/page.html"),
    //     used by location.href.
    // ZH: 阶段29：文档自身的绝对 URL（"file:///C:/dir/page.html"），给
    //     location.href 用。
    // EN: Difference from page_url: page_url is the directory (the base for
    //     relative resources, anchors, and storage identity), while the browser's
    //     location.href is the document path. Eruda's sources feature performs
    //     an ajax GET of location.href to fetch source code; a directory yields
    //     "unable to fetch source code". An empty hook falls back to page_url.
    // ZH: 与 page_url 的区别：page_url 是目录（相对资源/锚点/storage 身份都以
    //     它为基），浏览器的 location.href 却是文档路径。Eruda sources 用 ajax
    //     GET location.href 取源码，给目录只会得到 "unable to fetch source
    //     code"。钩子为空 → 退回 page_url。
    size_t (*document_url)(void *user, char *out, int cap);

    // EN: Stage 13, part 2: fetch. It fetches bytes *synchronously*: the calling
    //     script blocks until the response arrives.
    // ZH: 阶段13 第二片：fetch。同步取一次字节——调用它的脚本会阻塞到响应
    //     回来为止。
    // EN: This is a deliberate trade-off: no threads, so R12 (no loop or thread
    //     of its own) still holds. The cost is a frozen UI during the request,
    //     bounded only by timeout_ms (default 10 seconds). Real concurrency
    //     would need a request queue pumped once per frame.
    // ZH: 这是刻意的取舍：不开线程，R12（没有自己的循环/线程）才继续成立；
    //     代价是请求期间 UI 冻住，只靠 timeout_ms（默认 10 秒）兜底。真要并发
    //     再谈“请求队列 + 每帧推一个”。
    // EN: The URL is passed to the page layer unchanged: http(s) goes through
    //     WinHTTP, everything else is read as a local file under base_dir.
    // ZH: url 原样交给页面层判断：http(s) 走 WinHTTP，其余按 base_dir 读本地
    //     文件。
    // EN: Return 0 means a response was received (any status code, including
    //     404); -1 means the request itself failed (timeout, parse failure, or
    //     missing file).
    // ZH: 返回 0 = 拿到了响应（任何状态码都算成功，404 也是响应），-1 =
    //     请求本身失败（超时/解析失败/文件不存在）。
    // EN: The page layer mallocs out_body and out_headers; the JS layer must call
    //     net_free when done and never frees them across modules.
    // ZH: out_body / out_headers 由页面层 malloc，JS 层用完必须调 net_free
    //     释放（不跨模块 free）。
    int (*net_fetch)(void *user, const char *url, const char *method, const char *headers, const char *body,
                     int body_len, int timeout_ms, char **out_body, int *out_len, int *out_status,
                     char **out_headers, char *err, int errcap);
    void (*net_free)(void *user, char *p);

    // EN: Stage 14: after a canvas paints, only that element's box should be
    //     marked dirty.
    // ZH: 阶段14：canvas 画完一下就要只把那个元素的盒子标脏。
    // EN: Do not reuse the DOM dirty flag, which rebuilds the whole render tree:
    //     a 60 fps canvas animation would relayout the page sixty times per
    //     second. The host finds the render_item by node, takes its current box
    //     in document coordinates, and converts it to a viewport dirty rect.
    // ZH: 不能借用 DOM 脏标记（那会整棵重建渲染树）：一个 60fps 的画布动画会
    //     把整页重排六十次。宿主实现：按节点找到 render_item、取它当前的盒子
    //     （文档坐标），换算成视口脏区。
    void (*invalidate_node)(void *user, lxb_dom_node_t *node);

    // EN: Stage 15: after `document.title = "…"`, tell the page layer that the
    //     window title should change.
    // ZH: 阶段15：`document.title = "…"` 改完之后告诉页面层“窗口标题该换
    //     了”。
    // EN: The page layer only stores the string in page::title; the main loop
    //     calls SDL_SetWindowTitle (R2: the page layer does not know SDL). An
    //     empty string means the title was cleared and the main loop falls back
    //     to --title / "webglance".
    // ZH: 页面层只把这串文字存进 page::title，真正调 SDL_SetWindowTitle 的是
    //     主循环（R2：页面层不认识 SDL）。传空串表示“标题被清空”，由主循环
    //     回落到 --title / "webglance"。
    void (*set_title)(void *user, const char *title);

    // EN: Stage 34: cross-document navigation and reload. The JS layer only
    //     expresses intent; it must never destroy the page itself.
    // ZH: 阶段34：跨文档导航 / 重载。JS 层只发意图，不许自己销毁页面。
    // EN: The real load_page runs in the main loop on the next frame, along the
    //     same path as Ctrl+O and F5.
    // ZH: 真正的 load_page 由主循环在下一帧做，和 Ctrl+O / F5 同一条路。
    // EN: request_navigation: url is the resolved absolute address
    //     (file:///…); replace=1 means replace. The host returns 1 when accepted;
    //     http(s) and unknown schemes return 0 and JS reports unsupported.
    // ZH: request_navigation：url 是折完的绝对地址（file:///…）；replace=1
    //     表示 replace。宿主接受返回 1；http(s) / 不认识的形式返回 0，JS 层
    //     报不支持。
    // EN: request_reload: re-read the current document; the host returns 1 when
    //     accepted.
    // ZH: request_reload：重读当前文档；宿主接受返回 1。
    int (*request_navigation)(void *user, const char *url, int replace);
    int (*request_reload)(void *user);

    // EN: Stage 35: document-level back/forward. When the JS history stack
    //     reaches this page's boundary, it hands the delta to the host.
    // ZH: 阶段35：文档级后退/前进。JS 的 history 栈走到本页边界时，把 delta
    //     交给宿主。
    // EN: The host rebuilds across documents in the main loop; the JS layer does
    //     not destroy itself. Return 1 means the host accepted the cross-document
    //     move.
    // ZH: 宿主跨文档回退由主循环重建，JS 层不销毁自己。返回 1 表示宿主接受
    //     了跨界。
    int (*request_history_go)(void *user, int delta);
    // EN: Stage 35: number of document-level history entries for the current tab
    //     (including this document). history.length uses it plus the same-document
    //     entry count minus 1. <= 0 means the host has no document-level history,
    //     so the same-document count is used.
    // ZH: 阶段35：当前标签的文档级历史条数（含当前文档）。history.length 用它
    //     + 本页同文档条数 - 1 计算。返回 <=0 表示宿主没有文档级历史，退回
    //     本页条数。
    int (*history_length)(void *user);

    // EN: Stage 36: `<a target="_blank">` opens a new tab. url is the resolved
    //     absolute address.
    // ZH: 阶段36：`<a target="_blank">` 开新标签。url 是折完的绝对地址。
    // EN: The host accepts only local file:/// URLs and returns 1 when accepted;
    //     the main loop creates and loads the tab on the next frame. The JS layer
    //     still never creates or destroys pages.
    // ZH: 宿主只接受本地 file:///，接受返回 1，主循环下一帧建标签并载入。JS
    //     层仍然不自己建/销毁页面。
    int (*request_new_tab)(void *user, const char *url);

    // EN: Stage 49: iframe bridge. The page layer owns the child-frame tree; the
    //     JS layer only sends messages and evaluates by frame id.
    // ZH: 阶段49：iframe 桥。页面层持有子帧树，JS 层只按 frame id 发消息/求值。
    // EN: frame_count: number of *direct* child frames (window.length /
    //     window.frames).
    // ZH: frame_count：当前页面的直接子帧数（对应 window.length /
    //     window.frames）。
    // EN: frame_id_at: stable id ("frame-…") of the index-th child; 0 when out
    //     of range.
    // ZH: frame_id_at：第 index 个子帧的稳定 id（"frame-…"）；越界返回 0。
    // EN: frame_id_for_node: given an <iframe> node in the parent DOM, returns
    //     its child-frame id; 0 when the iframe is not loaded (contentWindow then
    //     returns null).
    // ZH: frame_id_for_node：给定父 DOM 里的 <iframe> 节点，返回它对应的子帧
    //     id；不是已加载的 iframe 返回 0（contentWindow 据此给 null）。
    // EN: frame_same_origin: 1 when the child has the same origin as this page
    //     (contentDocument is exposed only for same-origin children).
    // ZH: frame_same_origin：子帧与当前页同源返回 1（contentDocument 只在同源
    //     时给对象）。
    // EN: frame_eval: evaluates in the same-origin child's global scope and
    //     writes the result to out; on failure writes the exception to err and
    //     returns 0.
    // ZH: frame_eval：在同源子帧的全局作用域求值，结果写 out；失败把异常写
    //     err 返回 0。
    // EN: frame_post: posts a message to the child (json is already serialized
    //     structured data; "*" in target_origin means no origin check).
    // ZH: frame_post：向子帧投递消息（json 是已序列化的结构化数据；
    //     target_origin 里 "*" 表示不校验）。
    // EN: parent_post: posts a message to the parent page (a top-level call
    //     returns 0 and JS treats it as having no parent).
    // ZH: parent_post：向父页投递消息（顶层调用返回 0，JS 层按无父处理）。
    // EN: self_id: this page's frame id inside its parent; top-level returns
    //     0/empty.
    // ZH: self_id：当前页在父页里的 frame id；顶层返回 0/空串。
    // EN: has_parent: 1 when this page is a child frame.
    // ZH: has_parent：当前页是子帧返回 1。
    int (*frame_count)(void *user);
    int (*frame_id_at)(void *user, int index, char *out, int cap);
    int (*frame_id_for_node)(void *user, lxb_dom_node_t *node, char *out, int cap);
    int (*frame_same_origin)(void *user, const char *frame_id);
    int (*frame_eval)(void *user, const char *frame_id, const char *code, char *out, int out_cap,
                      char *err, int err_cap);
    int (*frame_post)(void *user, const char *frame_id, const char *json, const char *target_origin);
    int (*parent_post)(void *user, const char *json, const char *target_origin);
    // EN: A child writes `parent.name = value`: write the JSON value into the
    //     parent's globalThis[name].
    // ZH: 子帧写 `parent.name = value`：把 JSON 值写到父页 globalThis[name]。
    // EN: Used by WPT to expose window.event and callbacks; 0 when there is no
    //     parent page.
    // ZH: 用于 WPT 的 window.event / callback 暴露；没有父页返回 0。
    int (*parent_set)(void *user, const char *name, const char *json);
    int (*self_id)(void *user, char *out, int cap);
    int (*has_parent)(void *user);
    // EN: Stage 50: window.open returns null when a sandbox lacks
    //     allow-popups.
    // ZH: 阶段50：sandbox 没有 allow-popups 时 window.open 返回 null。
    // EN: Non-sandboxed pages, or pages without this hook, are treated as
    //     allowed.
    // ZH: 非 sandbox 页面/没提供钩子时按允许处理。
    int (*allow_popups)(void *user);
};

struct js_engine;

// EN: Create the engine (internally builds runtime/context and attaches
//     document/element/style/console/timers).
// ZH: 建引擎（内部建 runtime/context 并挂好
//     document/element/style/console/定时器）。
// EN: host may be NULL; scrollTop is then always 0 and writes are ignored.
// ZH: host 可以为 NULL，此时 scrollTop 恒为 0、写入被忽略。
js_engine *js_engine_create(lxb_html_document_t *document, int viewport_width, int viewport_height,
                            const js_host *host);

// EN: Stage 17, part 23: set the initial location.hash (the #fragment in the
//     page URL) before scripts run.
// ZH: 阶段17 第二十三片：脚本执行前设置 location.hash 的初始值（页面 URL 里
//     的 #片段）。
// EN: A hash-routed SPA must see it before the first navigation; setting it
//     later leaves the app on an empty "/" route.
// ZH: hash 路由的 SPA 在第一次导航前就要看到它，晚于脚本设置会停在 "/"
//     上空路由。
void js_engine_set_initial_hash(js_engine *engine, const char *hash);

// EN: Stage 34: the page layer forwards `<a href>` clicks to the JS layer
//     (resolves relative addresses and decides whether it is same-document).
// ZH: 阶段34：页面层把 `<a href>` 的点击转给 JS 层（解析相对地址、判同文档）。
// EN: Same-document clicks go through history/hashchange; cross-document clicks
//     go to the host's request_navigation. spec may be "#x", "a.html", or an
//     absolute address. Returns true when the address is accepted.
// ZH: 同文档走 history/hashchange；跨文档交给宿主的 request_navigation。spec
//     可以是 "#x"、"a.html" 或绝对地址。返回 true 表示地址被接受。
bool js_engine_request_navigation(js_engine *engine, const char *spec, int replace);

// EN: Stage 36: called by the page layer when `<a target="_blank">` is clicked.
//     spec is resolved against the current location; only local file:/// URLs
//     are handed to the host, while http(s) and others are reported unsupported.
// ZH: 阶段36：页面层点 `<a target="_blank">` 时调这里。spec 按当前 location
//     折成绝对地址，只把本地 file:/// 交给宿主开新标签；http(s) 等仍报不
//     支持。
// EN: Returns true when the host accepts.
// ZH: 返回 true 表示宿主接受。
bool js_engine_request_new_tab(js_engine *engine, const char *spec);

// EN: Stage 34: let the host read the current location.href (reload uses it to
//     preserve ?query#hash instead of falling back to the startup arguments).
// ZH: 阶段34：给宿主读当前 location.href（reload 用它保住 ?query#hash，而不
//     是回到启动参数）。
bool js_engine_get_href(js_engine *engine, char *out, int cap);

// EN: Destroy the engine: release all function objects held by listeners and
//     timers first, then release the context/runtime.
// ZH: 销毁引擎：先释放所有监听器/定时器持有的函数对象，再释放
//     context/runtime。
void js_engine_destroy(js_engine *engine);

// EN: Execute all inline `<script>` elements in document order. Returns true
//     when the DOM was modified.
// ZH: 执行文档里所有内联 <script>（按文档顺序）。返回 true 表示 DOM 被改过。
// EN: The runtime stays alive, so registered event callbacks remain.
// ZH: 运行时保持存活，注册的事件回调留在这里。
bool js_run_document_scripts(js_engine *engine);

// EN: Dispatch DOMContentLoaded / load after scripts run and the first layout
//     completes.
// ZH: 脚本执行完、首次布局完成后派发 DOMContentLoaded / load。
// EN: Covers window.addEventListener, document.addEventListener, body onload,
//     and window.onload.
// ZH: 覆盖 window.addEventListener、document.addEventListener、body onload 和
//     window.onload。
void js_fire_document_load_events(js_engine *engine);
// EN: A dynamically inserted iframe dispatches load on the next frame (its
//     contentWindow proxy is stable only after one frame).
// ZH: 动态插入的 iframe 在下一帧补派发 load（contentWindow 的代理对象要过
//     一帧才稳定）。
void js_queue_frame_load(js_engine *engine, lxb_dom_node_t *node);

// EN: Update innerWidth/innerHeight when the viewport size changes.
// ZH: 视口尺寸变化时更新 innerWidth/innerHeight。
void js_set_viewport(js_engine *engine, int width, int height);

// EN: Stage 23, part 1: DevTools console ring buffer (console.* and uncaught
//     exceptions).
// ZH: 阶段23 第一片：DevTools 控制台环形日志（console.* 与未捕获异常）。
// EN: idx starts at 0 (oldest); the buffer holds at most 600 lines.
// ZH: idx 从 0（最旧）开始；count 上限 600 行。
int      js_console_count(js_engine *engine);
int      js_console_line(js_engine *engine, int idx, char *out, int cap, int *level);
void     js_console_clear(js_engine *engine);
// EN: Stage 27: let the host write one line into the same ring buffer (crash
//     notices and host-side warnings use this path).
// ZH: 阶段27：让宿主往同一个环形缓冲里写一行（崩溃提示、宿主侧告警走这条）。
// EN: level follows the console.* convention: 0 log/info, 1 warn, 2 error.
// ZH: level 与 console.* 同口径：0 log/info、1 warn、2 error。
void     js_console_push(js_engine *engine, int level, const char *text);
unsigned js_console_version(js_engine *engine);

// EN: Dispatch a mouse event to target (it bubbles). Returns true when at least
//     one listener ran.
// ZH: 向 target 派发一个鼠标事件（会冒泡）。返回 true 表示至少有一个监听器
//     被执行。
// EN: type is e.g. "click" / "mousedown" / "mouseup" / "mouseover" /
//     "mouseout".
// ZH: type 例如 "click" / "mousedown" / "mouseup" / "mouseover" / "mouseout"。
bool js_dispatch(js_engine *engine, lxb_dom_node_t *target, const char *type, int client_x, int client_y,
                 int button);

// EN: Stage 17, part 45: hand a dropped file path to the hit `<input
//     type=file>` (or its upload container), write data-mini-file, and dispatch
//     input/change. Returns true when the drop target is a file-upload area.
// ZH: 阶段17 第四十五片：把拖入的文件路径交给命中的 <input type=file>（或它
//     的上传容器），写 data-mini-file 并补 input/change。返回 true 表示这个
//     落点确实是文件上传区。
bool js_drop_file(js_engine *engine, lxb_dom_node_t *target, const char *path);

// EN: Dispatch wheel (stage 7) with deltaY. Returns true when someone handled
//     it; *prevented reports whether preventDefault was called.
// ZH: 派发 wheel（阶段7）：带 deltaY。返回 true 表示有人处理；*prevented 回传
//     是否被 preventDefault。
bool js_dispatch_wheel(js_engine *engine, lxb_dom_node_t *target, int client_x, int client_y, int delta_y,
                       bool *prevented);

// EN: Dispatch a simple event without coordinates (stage 7 uses this for
//     "scroll"): it bubbles and returns whether anyone handled it.
// ZH: 派发不带坐标的简单事件（阶段7 用于 "scroll"）：会冒泡，返回是否有人
//     处理。
bool js_dispatch_simple(js_engine *engine, lxb_dom_node_t *target, const char *type);

// EN: Stage 17, part 15: plain text of the page-level Selection (same source as
//     window.getSelection().toString()).
// ZH: 阶段17 第十五片：页面级 Selection 的纯文本（window.getSelection().
//     toString() 同源）。
// EN: Returns the byte count; 0 when there is no selection; truncates when out
//     is too short.
// ZH: 返回字节数；没有选区返回 0；out 不够长时截断。
int js_selection_text(js_engine *engine, char *out, int cap);

// EN: Stage 10: scroll event for a container. It does **not** bubble -- in a
//     browser, scroll on an element never reaches document; bubbling would make
//     code listening on document scroll think the whole page is scrolling.
// ZH: 阶段10：容器滚动的 scroll 事件。不冒泡——浏览器里元素上的 scroll 不会
//     冒到 document，冒了会让“监听 document scroll”的代码以为整页在滚。
// EN: Returns whether anyone handled it.
// ZH: 返回是否有人处理。
bool js_dispatch_scroll(js_engine *engine, lxb_dom_node_t *target);

// EN: Stage 12: keyboard event fields (filled by the host; the JS layer attaches
//     them to the event object unchanged).
// ZH: 阶段12：键盘事件的字段（宿主填好，JS 层原样挂到 event 对象上）。
// EN: mods bits: 1 = Shift, 2 = Ctrl, 4 = Alt, 8 = Meta.
// ZH: mods 位：1 = Shift，2 = Ctrl，4 = Alt，8 = Meta。
// EN: key uses DOM key values ("a" / "Enter" / "ArrowDown" / "Backspace" / " " /
//     "F5" …), **not** SDL keycodes; the shell (main.c) does the mapping and the
//     JS layer does not know SDL (R2).
// ZH: key 用 DOM 的 key 值（"a" / "Enter" / "ArrowDown" / "Backspace" / " " /
//     "F5" …），不是 SDL 的 keycode——映射在外壳层（main.c）做完，JS 层不认
//     SDL（R2）。
struct js_key_event
{
    const char *key;
    // EN: DOM keyCode values: Enter 13 / Esc 27 / Backspace 8 / Tab 9 / Arrows 37~40 …
    // ZH: DOM keyCode 取值：Enter 13 / Esc 27 / Backspace 8 / Tab 9 / Arrows 37~40 …
    int         key_code;
    int         mods;
    // EN: Repeated trigger while the key is held down.
    // ZH: 按住不放的重复触发。
    int         repeat;
};

// EN: Dispatch keydown / keyup (down = 1 means pressed). It bubbles and returns
//     whether anyone handled it; *prevented reports whether preventDefault was
//     called (the shell uses it to decide whether to run its own shortcut).
// ZH: 派发 keydown / keyup（down = 1 为按下）。会冒泡，返回是否有人处理；
//     *prevented 回传是否被 preventDefault（外壳据此决定是否还要执行自己的
//     快捷键）。
bool js_dispatch_key(js_engine *engine, lxb_dom_node_t *target, int down, const js_key_event *info,
                     bool *prevented);

// EN: Dispatch focus / blur (stage 12, part 2). It does **not** bubble -- focus
//     and blur do not bubble in browsers either; bubbling semantics require
//     focusin/focusout, which this project does not implement yet.
// ZH: 派发 focus / blur（阶段12 第二片）。不冒泡——浏览器里 focus/blur 也不
//     冒泡，要冒泡语义得用 focusin/focusout，本工程暂不做。
// EN: Returns whether anyone handled it.
// ZH: 返回是否有人处理。
bool js_dispatch_focus(js_engine *engine, lxb_dom_node_t *target, const char *type);

// EN: Stage 12, part 2: the same DOM node must yield the same JS object so that
//     `activeElement === el` holds.
// ZH: 阶段12 第二片：同一个 DOM 节点重复取到同一个 JS 对象（`activeElement
//     === el` 才成立）。
// EN: After a DOM rebuild the page layer calls this to clear the cache; deleted
//     node pointers must not remain there.
// ZH: DOM 重建后由页面层调它清缓存（删掉的节点指针不能留在里面）。
void js_purge_wrappers(js_engine *engine);

// EN: Advance the timer queue (stage 7): now_ms is a monotonic millisecond
//     clock.
// ZH: 推进定时器队列（阶段7）：now_ms 是单调毫秒时钟。
// EN: The first call uses it as baseline 0; later calls use deltas. Returns the
//     number of callbacks actually run this time (at most 64 per frame).
// ZH: 第一次调用会把它当基准 0，之后按差值计算。返回本次真正执行的回调个数
//     （上限 64 个/帧）。
int js_tick(js_engine *engine, double now_ms);

// EN: Take and clear the "DOM changed" flag: after an event callback changes
//     textContent/style, the caller must rebuild the litehtml document or the
//     screen will not update.
// ZH: 取走并清空“DOM 已变”标记：事件回调里改了 textContent/style 之后，调用
//     方要据此重建 litehtml 文档，否则画面不会动。
bool js_take_dirty(js_engine *engine);

// EN: Stage 12, part 3: when an external edit (the page layer's input editing)
//     changes the DOM, set the "DOM changed" flag here.
// ZH: 阶段12 第三片：外部（页面层的输入框编辑）改了 DOM 时，用它把“DOM 已
//     变”标记置起来。
// EN: Without it, values written by the page layer would not trigger a rebuild:
//     the screen would still show old text while JS reads the new value.
// ZH: 没有它，页面层写进去的值不会触发重建——画面停在旧文字上，而 JS 读到的
//     却是新值。
void js_mark_dirty(js_engine *engine);

// EN: Read-only for tests: copy the textContent of an element by id into out
//     (UTF-8). Returns false when not found.
// ZH: 测试用只读：取某个 id 元素的 textContent 到 out（UTF-8）。找不到返回
//     false。
bool js_text_of(js_engine *engine, const char *id, char *out, int cap);

// EN: Read-only diagnostic: bytes currently held by the QuickJS allocator
//     (malloc_size from JS_ComputeMemoryUsage).
// ZH: 诊断用只读：QuickJS 分配器当前占用的字节数（JS_ComputeMemoryUsage 的
//     malloc_size）。
// EN: Splits "memory growth caused by rebuild" into "JS heap" and "C++ side";
//     not used on the product path.
// ZH: 用来把“重建导致的内存增长”分成“JS 堆”与“C++ 侧”两半，产品路径不用。
size_t js_memory_bytes(js_engine *engine);

// EN: Stage 24 diagnostic: install a "maximum budget" (milliseconds) for the
//     next script execution.
// ZH: 阶段24 诊断：给下一次脚本执行立一个“最长预算”（毫秒）。
// EN: The interrupt hook is installed only when WEBGLANCE_DIAG is set; on
//     timeout QuickJS throws and the caller can see which segment is stuck,
//     instead of the whole process hanging until killed. Not called on the
//     product path (0 = no limit).
// ZH: 只有开了 WEBGLANCE_DIAG 环境变量才真的装中断钩子；超时后 QuickJS 抛
//     异常中断当前 JS，让调用方看见是哪一段卡住，而不是整进程挂死等外部
//     杀。产品路径不调用（默认一直是 0 = 不限制）。
void js_diag_arm(double budget_ms);

// EN: Diagnostic: per-method WebGL call timing (WEBGLANCE_JS_SPLIT). js_ms is
//     the js_tick total for this tick, used to show what share crossing into the
//     host takes; the top methods are listed too. Not called on the product
//     path.
// ZH: 诊断：按方法统计 WebGL 调用耗时（WEBGLANCE_JS_SPLIT）。js_ms 是本帧
//     js_tick 的总耗时，用来显示跨到宿主那部分的占比；也会列出耗时最高的
//     方法。产品路径不调用。
void webgl_api_stats_report(double js_ms);

// EN: Stage 24: evaluate source in the page global scope (DevTools injects
//     eruda.js this way).
// ZH: 阶段24：在页面全局作用域里求值一段源码（DevTools 注入 eruda.js 用）。
// EN: Returns true when evaluation succeeds (exceptions are logged and pushed
//     into the console ring buffer).
// ZH: 返回 true = 求值成功（异常已经打日志并进控制台环形缓冲）。
// EN: Why it exists: the page layer only has js_engine, while JS_Eval was
//     originally used only inside js_dom.cpp.
// ZH: 为什么需要它：页面层只能拿到 js_engine，而 JS_Eval 原本只在 js_dom.cpp
//     内部用。
bool js_eval_global(js_engine *engine, const char *code, size_t len, const char *name);

// EN: Stage 43: the host's `webglance_eval` needs the expression result. out/err
//     are caller-provided buffers.
// ZH: 阶段43：宿主 `webglance_eval` 需要拿到表达式结果。out/err 由调用方给
//     缓冲。
// EN: On success out is the JS_ToCString text (objects become
//     `[object Object]`); on failure err is the exception text.
// ZH: 成功时 out 是 JS_ToCString 的文本（对象是 `[object Object]`），失败时
//     err 是异常文本。
bool js_eval_global_capture(js_engine *engine, const char *code, size_t len, const char *name,
                            char *out, int out_cap, char *err, int err_cap);

// EN: Stage 49: dispatch a message posted by a parent or child frame to this
//     page's window (the message event).
// ZH: 阶段49：把父/子帧投递过来的消息派发给本页 window（message 事件）。
// EN: json is JSON text (the JS side JSON.parse's it into event.data); origin is
//     the sender's origin; source_id is the sender's frame id, empty for the
//     parent (top level). The page layer calls this while draining the inbox in
//     page_tick.
// ZH: json 是 JSON 文本（JS 侧 JSON.parse 后作为 event.data）；origin 是发送方
//     origin；source_id 是发送方 frame id，空串表示父页（顶层）。页面层在
//     page_tick 里排空 inbox 时调。
bool js_deliver_frame_message(js_engine *engine, const char *json, const char *origin,
                              const char *source_id);
}

#endif