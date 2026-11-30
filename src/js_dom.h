/*
 * js_dom.h —— 阶段3/4/7：QuickJS 运行时 + DOM 绑定 + 事件分发 + 定时器
 *
 * 设计要点：
 *  - 可变 DOM 用 Lexbor 树承载，litehtml 只负责布局与绘制。
 *  - JS 改完 DOM 后由调用方整棵重建 litehtml 文档（litehtml 的 rebuild_render_tree 是私有的）。
 *  - 阶段4 起运行时**不再随脚本结束销毁**：addEventListener 注册的回调要活到页面结束，
 *    否则点一下什么都没发生。所以引擎的生命期 = page 的生命期。
 *  - 阶段7 起引擎还持有定时器队列（setTimeout / requestAnimationFrame）。它**没有自己的线程或循环**，
 *    由主循环每帧调 js_tick 推一次（R12 照旧成立）。
 *  - 本文件不碰 SDL、不碰帧缓冲（R2），也不改任何第三方源码（R1）。
 *  - 滚动位置属于页面层，JS 只能通过 js_host 回调读写它（JS 层不认识 litehtml）。
 */
#ifndef WEBGLANCE_JS_DOM_H
#define WEBGLANCE_JS_DOM_H

#include <cstddef>

struct lxb_html_document;
typedef struct lxb_html_document lxb_html_document_t;
struct lxb_dom_node;
typedef struct lxb_dom_node lxb_dom_node_t;

namespace mini_ele
{
/* 阶段11：元素几何的取值项（`elem_metric` 的 which 参数）。
 * 顺序固定：JS 层的访问器用同一个编号当 magic 传下来，两边必须一致。 */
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

/* 页面滚动位置的宿主钩子（由 page_litehtml.cpp 实现，JS 层只调这几个函数指针） */
struct js_host
{
    void *user;
    int (*scroll_y)(void *user);             /* 当前滚动位置（px） */
    int (*scroll_max)(void *user);           /* 最大滚动位置（px） */
    void (*set_scroll_y)(void *user, int y); /* 设绝对位置（宿主负责夹取、标脏、发 scroll 事件） */

    /* 阶段10：元素级滚动（`overflow: auto/scroll` 容器）。
     * 读：horizontal = 0 取 scrollTop、1 取 scrollLeft，返回当前偏移；**不是滚动容器返回 -1**
     *     （JS 层据此按 0 返回，和浏览器"普通 div 的 scrollTop 恒为 0"一致）。
     * 写：绝对值，宿主负责夹取、只脏容器盒子、并在容器自己身上派发 scroll 事件。 */
    int (*elem_scroll)(void *user, lxb_dom_node_t *node, int horizontal);
    void (*set_elem_scroll)(void *user, lxb_dom_node_t *node, int horizontal, int value);

    /* 阶段11：元素几何（clientWidth/clientHeight、scrollWidth/scrollHeight、offsetLeft/Top/Width/Height）。
     * which 取上面的 js_metric_*；**拿不到布局（不是元素/没有 render_item）返回 -1**，JS 层按 0 交回。
     * 文档滚动元素（documentElement / body）不用这个钩子，JS 层自己用视口尺寸 + scroll_max 算。 */
    int (*elem_metric)(void *user, lxb_dom_node_t *node, int which);

    /* offsetParent：浏览器口径是"最近的定位祖先 / body"。返回 NULL 表示没有
     * （fixed 元素、或节点不在布局树里），JS 层据此给 null。 */
    lxb_dom_node_t *(*offset_parent)(void *user, lxb_dom_node_t *node);

    /* 阶段17 第七片：按视口坐标命中（`document.elementFromPoint` 用）。
     * x/y 是**视口坐标**（与 getBoundingClientRect 同口径），宿主自己加页面滚动。
     * 命中不到返回 NULL（点在空白处）。 */
    lxb_dom_node_t *(*hit_test)(void *user, int x, int y);

    /* 阶段17 第八片：`caretPositionFromPoint` 用。x 是视口横坐标；node 是编辑框（input/textarea）。
     * 成功时把"离 x 最近的码点边界"的**字节下标**写进 *byte_offset 并返回 0，失败返回 -1。 */
    int (*caret_at_x)(void *user, lxb_dom_node_t *node, int x, int *byte_offset);

    /* 阶段17 第十片：`getComputedStyle` 的读取口。prop 是 kebab-case 的 CSS 名（"font-size"）。
     * 成功把值写进 buf（UTF-8，NUL 结尾）并返回写入长度；不支持的名字返回 -1。
     * **只看 litehtml css_properties 真有的字段**：font-family / font-weight / opacity / transform
     * 这些它没存，宿主如实返回 -1，JS 层给空串，不编值。 */
    int (*computed_style)(void *user, lxb_dom_node_t *node, const char *prop, char *buf, int cap);

    /* 阶段12 第二片：焦点链。焦点状态存在页面层（page::focus_node），JS 层只是读它/请它改。
     *  get_focus：返回当前焦点节点，**没有焦点返回 NULL**（JS 层据此把 activeElement 交回 body）。
     *  set_focus：设焦点，node 传 NULL 表示失焦（blur）。**返回 1 表示焦点真的变了**；
     *             宿主负责派发 blur（旧）/ focus（新），JS 层不自己发事件（避免两边各发一次）。 */
    lxb_dom_node_t *(*get_focus)(void *user);
    int (*set_focus)(void *user, lxb_dom_node_t *node);

    /* 阶段12 第三片：输入框的值与光标。value 的真源在 DOM 文本子节点里，宿主负责读写；
     * JS 层只做 `element.value` / `selectionStart` 两个属性的搬运，不自己存值。 */
    size_t (*get_value)(void *user, lxb_dom_node_t *node, char *out, int cap); /* 返回值的字节数 */
    void (*set_value)(void *user, lxb_dom_node_t *node, const char *text);
    int (*get_caret)(void *user, lxb_dom_node_t *node); /* 光标下标（字节）；不在编辑态返回 -1 */
    void (*set_caret)(void *user, lxb_dom_node_t *node, int caret);

    /* 阶段16 第二片：选区。两端都是**码点下标**（与 selectionStart/selectionEnd 同口径）。
     *  get_sel：有选区返回 1 并把起止写进 start/end（起 <= 止）；没有选区返回 0、两端都写成
     *           光标位置；**不在编辑态返回 -1**（JS 层按"值为同一点"处理）。
     *  set_sel：按码点下标设选区；start == end 表示只挪光标、清掉选区。 */
    int (*get_sel)(void *user, lxb_dom_node_t *node, int *start, int *end);
    void (*set_sel)(void *user, lxb_dom_node_t *node, int start, int end);

    /* 阶段13 第一片：localStorage 落盘。**序列化格式由 JS 层定**，页面层只负责"把这串字节
     * 读出来 / 存进去"——它不认识键值对，也不知道格式（换存储位置/换文件不影响格式）。
     *  storage_read：把整个库的文本读进 out，返回字节数；没有库/读失败返回 0。
     *  storage_write：整体覆盖写，返回 1 成功。**每次改动都整份写**（库通常几十字节到几 KB，
     *                不做增量、不做防抖：一防抖就得为"进程被杀前最后一次写"再设计一套 flush）。 */
    size_t (*storage_read)(void *user, char *out, int cap);
    int (*storage_write)(void *user, const char *text, int len);

    /* 阶段13 第三片：localStorage 的 `storage` 事件要"发给同一个库的**别的**页面"。
     *  storage_ident：同一份库（同一个 .dat 文件）返回同一串（页面层直接给路径即可）。
     *                返回 0 = 页面层不提供身份 → 只在本进程内按"钩子不存在"处理。
     *  storage_stamp：库的"代"，变了说明别人写过（另一个窗口/进程）；自己写完也要能反映新的代，
     *                否则下一次 tick 会把自己的写当成"外面改的"。返回 0 = 没有库文件。
     *  page_url：document 的 URL（storage 事件的 url 字段用），形如 "file:///…/"。
     *            拿不到就给空串（事件里 url 就是 ""）。 */
    size_t (*storage_ident)(void *user, char *out, int cap);
    long long (*storage_stamp)(void *user);
    size_t (*page_url)(void *user, char *out, int cap);
    /* 阶段29：**文档**自身的绝对 URL（"file:///C:/dir/page.html"），给 location.href 用。
     * 与 page_url 的区别：page_url 是目录（相对资源/锚点/storage 身份都以它为基），
     * 浏览器的 location.href 却是文档路径。Eruda sources 用 ajax GET location.href 取源码，
     * 给目录只会得到 "unable to fetch source code"。钩子为空 → 退回 page_url。 */
    size_t (*document_url)(void *user, char *out, int cap);

    /* 阶段13 第二片：fetch。**同步**取一次字节——调用它的脚本会阻塞到响应回来为止。
     * 这是刻意的取舍：不开线程，R12（没有自己的循环/线程）才继续成立；代价是请求期间 UI 冻住，
     * 只靠 timeout_ms（默认 10 秒）兜底。真要并发再谈"请求队列 + 每帧推一个"。
     *
     *  url 原样交给页面层判断：http(s) 走 WinHTTP，其余按 base_dir 读本地文件。
     *  返回 0 = 拿到了响应（**任何状态码都算成功**，404 也是响应），-1 = 请求本身失败（超时/解析失败/文件不存在）。
     *  out_body / out_headers 由页面层 malloc，JS 层用完必须调 net_free 释放（不跨模块 free）。 */
    int (*net_fetch)(void *user, const char *url, const char *method, const char *headers, const char *body,
                     int body_len, int timeout_ms, char **out_body, int *out_len, int *out_status,
                     char **out_headers, char *err, int errcap);
    void (*net_free)(void *user, char *p);

    /* 阶段14：canvas 画完一下就要"只把那个元素的盒子标脏"。
     * 不能借用 DOM 脏标记（那会整棵重建渲染树）：一个 60fps 的画布动画会把整页重排六十次。
     * 宿主实现：按节点找到 render_item、取它当前的盒子（文档坐标），换算成视口脏区。 */
    void (*invalidate_node)(void *user, lxb_dom_node_t *node);

    /* 阶段15：`document.title = "…"` 改完之后告诉页面层"窗口标题该换了"。
     * 页面层只把这串文字存进 page::title，真正调 SDL_SetWindowTitle 的是主循环（R2：页面层不认识 SDL）。
     * 传空串表示"标题被清空"，由主循环回落到 --title / "webglance"。 */
    void (*set_title)(void *user, const char *title);

    /* 阶段34：跨文档导航 / 重载。JS 层只发意图，**不许自己销毁页面**——
     * 真正的 load_page 由主循环在下一帧做（和 Ctrl+O / F5 同一条路）。
     *  request_navigation：url 是折完的绝对地址（file:///…）；replace=1 表示 replace。
     *                       宿主接受返回 1；http(s) / 不认识的形式返回 0，JS 层报不支持。
     *  request_reload：重读当前文档；宿主接受返回 1。 */
    int  (*request_navigation)(void *user, const char *url, int replace);
    int  (*request_reload)(void *user);

    /* 阶段35：文档级后退/前进。JS 的 history 栈走到本页边界时，把 delta 交给宿主；
     * 宿主跨文档回退由主循环重建，JS 层不销毁自己。返回 1 表示宿主接受了跨界。 */
    int  (*request_history_go)(void *user, int delta);
    /* 阶段35：当前标签的文档级历史条数（含当前文档）。history.length 用它 + 本页
     * 同文档条数 - 1 计算。返回 <=0 表示宿主没有文档级历史，退回本页条数。 */
    int  (*history_length)(void *user);

    /* 阶段36：`<a target="_blank">` 开新标签。url 是折完的绝对地址；
     * 宿主只接受本地 file:///，接受返回 1，主循环下一帧建标签并载入。
     * JS 层仍然不自己建/销毁页面。 */
    int  (*request_new_tab)(void *user, const char *url);

    /* 阶段49：iframe 桥。页面层持有子帧树，JS 层只按 frame id 发消息/求值。
     *  frame_count：当前页面的**直接**子帧数（对应 window.length / window.frames）。
     *  frame_id_at：第 index 个子帧的稳定 id（"frame-…"）；越界返回 0。
     *  frame_id_for_node：给定父 DOM 里的 <iframe> 节点，返回它对应的子帧 id；不是已加载的
     *                     iframe 返回 0（contentWindow 据此给 null）。
     *  frame_same_origin：子帧与当前页同源返回 1（contentDocument 只在同源时给对象）。
     *  frame_eval：在同源子帧的全局作用域求值，结果写 out；失败把异常写 err 返回 0。
     *  frame_post：向子帧投递消息（json 是已序列化的结构化数据；target_origin 里 "*" 表示不校验）。
     *  parent_post：向父页投递消息（顶层调用返回 0，JS 层按无父处理）。
     *  self_id：当前页在父页里的 frame id；顶层返回 0/空串。
     *  has_parent：当前页是子帧返回 1。 */
    int  (*frame_count)(void *user);
    int  (*frame_id_at)(void *user, int index, char *out, int cap);
    int  (*frame_id_for_node)(void *user, lxb_dom_node_t *node, char *out, int cap);
    int  (*frame_same_origin)(void *user, const char *frame_id);
    int  (*frame_eval)(void *user, const char *frame_id, const char *code, char *out, int out_cap,
                       char *err, int err_cap);
    int  (*frame_post)(void *user, const char *frame_id, const char *json, const char *target_origin);
    int  (*parent_post)(void *user, const char *json, const char *target_origin);
    /* 子帧写 `parent.name = value`：把 JSON 值写到父页 globalThis[name]。
     * 用于 WPT 的 window.event / callback 暴露；没有父页返回 0。 */
    int  (*parent_set)(void *user, const char *name, const char *json);
    int  (*self_id)(void *user, char *out, int cap);
    int  (*has_parent)(void *user);
    /* 阶段50：sandbox 没有 allow-popups 时 window.open 返回 null。
     * 非 sandbox 页面/没提供钩子时按允许处理。 */
    int  (*allow_popups)(void *user);
};

struct js_engine;

/* 建引擎（内部建 runtime/context 并挂好 document/element/style/console/定时器）。
 * host 可以为 NULL，此时 scrollTop 恒为 0、写入被忽略。 */
js_engine *js_engine_create(lxb_html_document_t *document, int viewport_width, int viewport_height,
                            const js_host *host);

/* 阶段17 第二十三片：脚本执行前设置 location.hash 的初始值（页面 URL 里的 #片段）。
 * hash 路由的 SPA 在第一次导航前就要看到它，晚于脚本设置会停在 "/" 上空路由。 */
void js_engine_set_initial_hash(js_engine *engine, const char *hash);

/* 阶段34：页面层把 `<a href>` 的点击转给 JS 层（解析相对地址、判同文档）。
 * 同文档走 history/hashchange；跨文档交给宿主的 request_navigation。
 * spec 可以是 "#x"、"a.html" 或绝对地址。返回 true 表示地址被接受。 */
bool js_engine_request_navigation(js_engine *engine, const char *spec, int replace);

/* 阶段36：页面层点 `<a target="_blank">` 时调这里。spec 按当前 location 折成绝对地址，
 * 只把本地 file:/// 交给宿主开新标签；http(s) 等仍报不支持。返回 true 表示宿主接受。 */
bool js_engine_request_new_tab(js_engine *engine, const char *spec);

/* 阶段34：给宿主读当前 location.href（reload 用它保住 ?query#hash，而不是回到启动参数） */
bool js_engine_get_href(js_engine *engine, char *out, int cap);

/* 销毁引擎：先释放所有监听器/定时器持有的函数对象，再释放 context/runtime */
void js_engine_destroy(js_engine *engine);

/* 执行文档里所有内联 <script>（按文档顺序）。返回 true 表示 DOM 被改过。
 * 运行时保持存活，注册的事件回调留在这里。 */
bool js_run_document_scripts(js_engine *engine);

/* 脚本执行完、首次布局完成后派发 DOMContentLoaded / load。
 * 覆盖 window.addEventListener、document.addEventListener、body onload 和 window.onload。 */
void js_fire_document_load_events(js_engine *engine);
/* 动态插入的 iframe 在下一帧补派发 load（contentWindow 的代理对象要过一帧才稳定）。 */
void js_queue_frame_load(js_engine *engine, lxb_dom_node_t *node);

/* 视口尺寸变化时更新 innerWidth/innerHeight */
void js_set_viewport(js_engine *engine, int width, int height);

/* 阶段23 第一片：DevTools 控制台环形日志（console.* 与未捕获异常）。
 * idx 从 0（最旧）开始；count 上限 600 行。 */
int      js_console_count(js_engine *engine);
int      js_console_line(js_engine *engine, int idx, char *out, int cap, int *level);
void     js_console_clear(js_engine *engine);
/* 阶段27：让宿主往同一个环形缓冲里写一行（崩溃提示、宿主侧告警走这条）。
 * level 与 console.* 同口径：0 log/info、1 warn、2 error。 */
void     js_console_push(js_engine *engine, int level, const char *text);
unsigned js_console_version(js_engine *engine);

/* 向 target 派发一个鼠标事件（会冒泡）。返回 true 表示至少有一个监听器被执行。
 * type 例如 "click" / "mousedown" / "mouseup" / "mouseover" / "mouseout"。 */
bool js_dispatch(js_engine *engine, lxb_dom_node_t *target, const char *type, int client_x, int client_y,
                 int button);

/* 阶段17 第四十五片：把拖入的文件路径交给命中的 <input type=file>（或它的上传容器），
 * 写 data-mini-file 并补 input/change。返回 true 表示这个落点确实是文件上传区。 */
bool js_drop_file(js_engine *engine, lxb_dom_node_t *target, const char *path);

/* 派发 wheel（阶段7）：带 deltaY。返回 true 表示有人处理；*prevented 回传是否被 preventDefault。 */
bool js_dispatch_wheel(js_engine *engine, lxb_dom_node_t *target, int client_x, int client_y, int delta_y,
                       bool *prevented);

/* 派发不带坐标的简单事件（阶段7 用于 "scroll"）：会冒泡，返回是否有人处理。 */
bool js_dispatch_simple(js_engine *engine, lxb_dom_node_t *target, const char *type);

/* 阶段17 第十五片：页面级 Selection 的纯文本（window.getSelection().toString() 同源）。
 * 返回字节数；没有选区返回 0；out 不够长时截断。 */
int js_selection_text(js_engine *engine, char *out, int cap);

/* 阶段10：容器滚动的 scroll 事件。**不冒泡**——浏览器里元素上的 scroll 不会冒到
 * document，冒了会让"监听 document scroll"的代码以为整页在滚。返回是否有人处理。 */
bool js_dispatch_scroll(js_engine *engine, lxb_dom_node_t *target);

/* 阶段12：键盘事件的字段（宿主填好，JS 层原样挂到 event 对象上）。
 *  mods 位：1 = Shift，2 = Ctrl，4 = Alt，8 = Meta。
 *  key 用 DOM 的 key 值（"a" / "Enter" / "ArrowDown" / "Backspace" / " " / "F5" …），
 *  **不是** SDL 的 keycode——映射在外壳层（main.c）做完，JS 层不认 SDL（R2）。 */
struct js_key_event
{
    const char *key;
    int         key_code; /* DOM keyCode：Enter 13 / Esc 27 / Backspace 8 / Tab 9 / Arrows 37~40 … */
    int         mods;
    int         repeat; /* 按住不放的重复触发 */
};

/* 派发 keydown / keyup（down = 1 为按下）。会冒泡，返回是否有人处理；
 * *prevented 回传是否被 preventDefault（外壳据此决定是否还要执行自己的快捷键）。 */
bool js_dispatch_key(js_engine *engine, lxb_dom_node_t *target, int down, const js_key_event *info,
                     bool *prevented);

/* 派发 focus / blur（阶段12 第二片）：**不冒泡**（浏览器里 focus/blur 也不冒泡，
 * 要冒泡语义得用 focusin/focusout，本工程暂不做）。返回是否有人处理。 */
bool js_dispatch_focus(js_engine *engine, lxb_dom_node_t *target, const char *type);

/* 阶段12 第二片：同一个 DOM 节点重复取到同一个 JS 对象（`activeElement === el` 才成立）。
 * DOM 重建后由页面层调它清缓存（删掉的节点指针不能留在里面）。 */
void js_purge_wrappers(js_engine *engine);

/* 推进定时器队列（阶段7）：now_ms 是单调毫秒时钟。
 * 第一次调用会把它当基准 0，之后按差值计算。返回本次真正执行的回调个数（上限 64 个/帧）。 */
int js_tick(js_engine *engine, double now_ms);

/* 取走并清空"DOM 已变"标记：事件回调里改了 textContent/style 之后，
 * 调用方要据此重建 litehtml 文档，否则画面不会动。 */
bool js_take_dirty(js_engine *engine);

/* 阶段12 第三片：外部（页面层的输入框编辑）改了 DOM 时，用它把"DOM 已变"标记置起来。
 * 没有它，页面层写进去的值不会触发重建——画面停在旧文字上，而 JS 读到的却是新值。 */
void js_mark_dirty(js_engine *engine);

/* 测试用只读：取某个 id 元素的 textContent 到 out（UTF-8）。找不到返回 false。 */
bool js_text_of(js_engine *engine, const char *id, char *out, int cap);

/* 诊断用只读：QuickJS 分配器当前占用的字节数（JS_ComputeMemoryUsage 的 malloc_size）。
 * 用来把"重建导致的内存增长"分成"JS 堆"与"C++ 侧"两半，产品路径不用。 */
size_t js_memory_bytes(js_engine *engine);

/* 阶段24 诊断：给下一次脚本执行立一个"最长预算"（毫秒）。只有开了 WEBGLANCE_DIAG 环境变量
 * 才真的装中断钩子；超时后 QuickJS 抛异常中断当前 JS，让调用方看见是哪一段卡住，
 * 而不是整进程挂死等外部杀。产品路径不调用（默认一直是 0 = 不限制）。 */
void js_diag_arm(double budget_ms);

/* Diagnostic: per-method WebGL call timing (WEBGLANCE_JS_SPLIT). js_ms is the
 * js_tick total for this tick, used to show what share crossing into the host
 * takes; the top methods are listed too. Not called on the product path. */
void webgl_api_stats_report(double js_ms);

/* 阶段24：在页面全局作用域里求值一段源码（DevTools 注入 eruda.js 用）。
 * 返回 true = 求值成功（异常已经打日志并进控制台环形缓冲）。
 * 为什么需要它：页面层只能拿到 js_engine，而 JS_Eval 原本只在 js_dom.cpp 内部用。 */
bool js_eval_global(js_engine *engine, const char *code, size_t len, const char *name);

/* 阶段43：宿主 `webglance_eval` 需要拿到表达式结果。out/err 由调用方给缓冲，
 * 成功时 out 是 JS_ToCString 的文本（对象是 `[object Object]`），失败时 err 是异常文本。 */
bool js_eval_global_capture(js_engine *engine, const char *code, size_t len, const char *name,
                            char *out, int out_cap, char *err, int err_cap);

/* 阶段49：把父/子帧投递过来的消息派发给本页 window（message 事件）。
 * json 是 JSON 文本（JS 侧 JSON.parse 后作为 event.data）；origin 是发送方 origin；
 * source_id 是发送方 frame id，空串表示父页（顶层）。页面层在 page_tick 里排空 inbox 时调。 */
bool js_deliver_frame_message(js_engine *engine, const char *json, const char *origin,
                              const char *source_id);
} // namespace mini_ele

#endif // WEBGLANCE_JS_DOM_H
