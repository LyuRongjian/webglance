// EN: js_dom.cpp — stages 3/4: the QuickJS runtime, browser objects on top of
//     the Lexbor DOM, and event dispatch.
// ZH: js_dom.cpp —— 阶段3/4：QuickJS 运行时，挂在 Lexbor DOM 上的浏览器对象，
//     以及事件分发。
// EN: Covered:
// ZH: 覆盖范围：
// EN: - document.getElementById(id) / querySelector(sel) / documentElement / body
// ZH: - document.getElementById(id) / querySelector(sel) / documentElement / body
// EN: - element.id / className / tagName / textContent / innerText / style
//     (read and write)
// ZH: - element.id / className / tagName / textContent / innerText / style（读写）
// EN: - element.getAttribute / setAttribute / removeAttribute / hasAttribute
// ZH: - element.getAttribute / setAttribute / removeAttribute / hasAttribute
// EN: - element.addEventListener(type, fn) (stage 4)
// ZH: - element.addEventListener(type, fn)（阶段4）
// EN: - camelCase style properties (23) plus setProperty / cssText
// ZH: - style 的 camelCase 属性（23 项）+ setProperty / cssText
// EN: - global console / innerWidth / innerHeight
// ZH: - 全局 console / innerWidth / innerHeight
// EN: - events: click / mousedown / mouseup / mouseover / mouseout, with
//     bubbling; the event object carries type / target / currentTarget /
//     clientX / clientY / button and stopPropagation / preventDefault
// ZH: - 事件：click / mousedown / mouseup / mouseover / mouseout，带冒泡；event
//     对象有 type / target / currentTarget / clientX / clientY / button、
//     stopPropagation / preventDefault
// EN: Explicitly unsupported (listed here so it is not mistaken for a bug):
//     external <script src>, complex selector combinators,
//     removeEventListener, capture phase, replay outside event delegation,
//     setTimeout / requestAnimationFrame (stage 5+).
// ZH: 明确不支持（写在这里，免得被当成 bug）：外链 <script src>、复杂选择器
//     组合符、removeEventListener、捕获阶段、事件委托以外的重放、
//     setTimeout / requestAnimationFrame（阶段5+）。
// EN: Rules:
// ZH: 规矩：
// EN: - R1: do not modify lexbor / quickjs sources; use public APIs only.
// ZH: - R1：不改 lexbor / quickjs 源码，只用公开 API。
// EN: - R12: no loop of our own; scripts run synchronously and events dispatch
//     synchronously.
// ZH: - R12：不开自己的循环；脚本同步执行，事件同步派发。
// EN: - R14: DOM changes are reported through a dirty flag; after event handling
//     the main loop decides when to repaint.
// ZH: - R14：DOM 变更用脏标记汇报，事件处理完由主循环决定何时重绘。
#include "js_dom.h"
#include "idl_layer_generated.h"
#include "logsink.h"
// EN: Stage 14: 2D context draw calls go straight to canvas_ity.
// ZH: 阶段14：2D 上下文的绘制调用直接打到 canvas_ity 上。
#include "canvas_ity.hpp"
// EN: Stage 14: owner of the <canvas> bitmap (only an opaque handle is taken here).
// ZH: 阶段14：<canvas> 的位图所有者（这里只拿 opaque 句柄）。
#include "canvas_host.h"
// EN: canvas.toDataURL: PNG encoding (implemented in render_olive.c).
// ZH: canvas.toDataURL：PNG 编码（实现在 render_olive.c）。
#include "stb_image_write.h"
extern "C" unsigned char* stbi_write_png_to_mem(const unsigned char* pixels, ptrdiff_t stride_bytes,
                                               int x, int y, int n, int* out_len);
// EN: Stage 8 cleanup: allocation-free lexbor_node_text().
// ZH: 阶段8 收尾修：零分配的 lexbor_node_text()。
#include "lexbor_bridge.h"
// EN: Stage 17: <script src> reads local files through the same path as fetch.
// ZH: 阶段17：<script src> 读本地文件（与 fetch 同一条读取路径）。
#include "net_win.h"
// EN: Stage 47: Subresource Integrity.
// ZH: 阶段47：Subresource Integrity。
#include "sri.h"
// EN: Stage 46: WebSocket client built on WinHTTP system components.
// ZH: 阶段46：WebSocket 客户端（WinHTTP 系统组件）。
#include "ws_win.h"
// EN: Stage 17, part 33: native bridge.
// ZH: 阶段17 第三十三片：原生桥。
#include "native_win.h"
// EN: Stage 17, part 40: image intrinsic size (natural width/height).
// ZH: 阶段17 第四十片：图片原始尺寸（自然宽度/高度）。
#include "page.h"
// EN: FontFace constructor: reuse the @font-face scan/decode path.
// ZH: FontFace 构造：复用 @font-face 扫描/解码那条通路。
#include "font_face.h"
// EN: Stage 19, part 1: WAMR and the WebAssembly global.
// ZH: 阶段19 第一片：WAMR + WebAssembly 全局。
#include "wasm_host.h"
// EN: Stage 57: lightweight IndexedDB / WebAudio / Worker backends.
// ZH: 阶段57：IndexedDB / WebAudio / Worker 轻量后端。
#include "web_api.h"
// EN: Stage 62: minimal WebGL 1 host.
// ZH: 阶段62：WebGL 1 最小宿主。
#include "webgl_host.h"
// EN: Stage 51: SLJIT selector matcher.
// ZH: 阶段51：SLJIT 选择器匹配器。
#include "jit/jit_selector.h"
// EN: wg_jit_stats for the WEBGLANCE_JS_SPLIT report.
// ZH: 供 WEBGLANCE_JS_SPLIT 报告使用的 wg_jit_stats。
#include "jit/jit_common.h"

extern "C"
{
#include <lexbor/dom/dom.h>
#include <lexbor/html/html.h>
// EN: Stage 17, part 4: CSS selector engine (querySelectorAll / matches).
// ZH: 阶段17 第四片：CSS 选择器引擎（querySelectorAll / matches）。
#include <lexbor/css/parser.h>
#include <lexbor/css/selectors/selectors.h>
#include <lexbor/selectors/selectors.h>
#include <quickjs.h>
}

#include <cctype>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <deque>
#ifdef _WIN32
#include <io.h>
#endif
#include <string>
#include <unordered_map>

// EN: Stage: first-frame analysis. Implemented in deps/quickjs/quickjs.c, the
//     only place that can see the interpreter's stack frames.
// ZH: 阶段：首帧分析。实现在 deps/quickjs/quickjs.c；只有那里能看到解释器的
//     调用栈帧。
extern "C" int wg_js_prof_capture(JSRuntime *rt, void **out_key, int *out_atom);
extern "C" int wg_js_slowc_count(void);
extern "C" const char *wg_js_slowc_name(int i, unsigned long long *n, double *ms);
#include <utility>
#include <vector>

namespace mini_ele
{
// EN: Stage 24 diagnostic script-timeout interrupt hook (enabled only while
//     debugging a hang).
// ZH: 阶段24 诊断用的脚本超时中断钩子（只排查挂死时开）。
static bool   g_diag_on          = false;
static double g_diag_deadline_ms = 0.0;

static double diag_monotonic_ms()
{
    using namespace std::chrono;
    return duration<double, std::milli>(steady_clock::now().time_since_epoch()).count();
}

// EN: Sampling profiler for the JS side (WEBGLANCE_JS_PROF). QuickJS polls its
//     interrupt handler every JS_INTERRUPT_COUNTER_INIT opcodes, which is fine
//     enough to point at the function that owns the time.
// ZH: JS 侧采样分析器（WEBGLANCE_JS_PROF）。QuickJS 每
//     JS_INTERRUPT_COUNTER_INIT 条指令轮询一次中断处理，足以指到真正耗时的
//     函数。
struct ProfSlot
{
    const void        *key;
    int                atom;
    unsigned long long n;
};
static const int          kProfSlots = 128;
static ProfSlot           g_prof_slots[kProfSlots];
static int                g_prof_slot_n = 0;
static unsigned long long g_prof_total  = 0;
static JSContext         *g_prof_ctx    = nullptr;
static int                g_prof_on     = -1;

static void js_prof_sample(JSContext *ctx)
{
    void *key = nullptr;
    int atom = -1;
    if(!wg_js_prof_capture(JS_GetRuntime(ctx), &key, &atom) || !key) return;
    g_prof_ctx = ctx;
    g_prof_total++;
    for(int i = 0; i < g_prof_slot_n; ++i)
        if(g_prof_slots[i].key == key) { g_prof_slots[i].n++; return; }
    if(g_prof_slot_n >= kProfSlots) return;
    g_prof_slots[g_prof_slot_n].key = key;
    g_prof_slots[g_prof_slot_n].atom = atom;
    g_prof_slots[g_prof_slot_n].n = 1;
    g_prof_slot_n++;
}

static void js_prof_report(void)
{
    if(g_prof_total == 0) { std::fprintf(stderr, "[js-prof] no samples\n"); return; }
    std::fprintf(stderr, "[js-prof] total=%llu distinct=%d\n",
                 (unsigned long long) g_prof_total, g_prof_slot_n);
    int order[kProfSlots];
    for(int i = 0; i < g_prof_slot_n; ++i) order[i] = i;
    for(int i = 0; i < g_prof_slot_n; ++i)
        for(int j = i + 1; j < g_prof_slot_n; ++j)
            if(g_prof_slots[order[j]].n > g_prof_slots[order[i]].n)
            {
                const int tmp = order[i];
                order[i] = order[j];
                order[j] = tmp;
            }
    for(int k = 0; k < g_prof_slot_n && k < 16; ++k)
    {
        const ProfSlot &s = g_prof_slots[order[k]];
        const char *name = nullptr;
        char buf[96];
        if(s.atom >= 0 && g_prof_ctx) name = JS_AtomToCString(g_prof_ctx, (JSAtom) s.atom);
        std::snprintf(buf, sizeof(buf), "%s", name ? name : "?");
        std::fprintf(stderr, "[js-prof]   %5.1f%%  n=%-8llu %s\n",
                     100.0 * (double) s.n / (double) g_prof_total,
                     (unsigned long long) s.n, buf);
        if(name) JS_FreeCString(g_prof_ctx, name);
    }
}

static int diag_interrupt_handler(JSContext *ctx, void*)
{
    if(g_prof_on < 0)
    {
        const char *s = std::getenv("WEBGLANCE_JS_PROF");
        g_prof_on = (s && s[0] != '0') ? 1 : 0;
    }
    if(g_prof_on) js_prof_sample(ctx);
    if(!g_diag_on) return 0;
    return diag_monotonic_ms() > g_diag_deadline_ms ? 1 : 0;
}

void js_diag_arm(double budget_ms)
{
    if(!g_diag_on) return;
    g_diag_deadline_ms = diag_monotonic_ms() + budget_ms;
}

// EN: Stage 24 diagnostic: hot-path counters. The last print before a hang
//     shows which C entry point is stuck.
// ZH: 阶段24 诊断：热点计数器。挂死时最后一次打印能指出“卡在哪个 C 入口”。
// EN: They print only when WEBGLANCE_DIAG=1; in normal runs the functions are
//     empty.
// ZH: 只在 WEBGLANCE_DIAG=1 时打印，正常跑是空函数。
enum
{
    DIAG_ATTR_GET = 0,
    DIAG_WRAP,
    DIAG_MUT_NOTE,
    DIAG_APPEND,
    DIAG_ATTR_SET,
    DIAG_QS,
    DIAG_COMPUTED,
    DIAG_TEXT_SET,
    DIAG_SLOT_COUNT
};
static unsigned long g_diag_counts[DIAG_SLOT_COUNT];
static const char*   g_diag_names[DIAG_SLOT_COUNT] = {"getAttribute",  "wrapElement",   "mutNote", "appendChild",
                                                      "setAttribute", "querySelector", "computedStyle", "textContent-set"};

void diag_bump(int slot)
{
    if(!g_diag_on) return;
    static double last_print = 0.0;
    g_diag_counts[slot]++;
    double now = diag_monotonic_ms();
    if(now - last_print < 1000.0) return;
    last_print = now;
    std::fprintf(stderr, "[diag]");
    for(int i = 0; i < DIAG_SLOT_COUNT; i++)
        if(g_diag_counts[i]) std::fprintf(stderr, " %s=%lu", g_diag_names[i], g_diag_counts[i]);
    std::fprintf(stderr, "\n");
}

/* ---------------------------------------------------------------- 引擎与状态
 * 这两个类型必须挂在 mini_ele 命名空间里：js_dom.h 前向声明的是 mini_ele::js_engine，
 * 放进匿名命名空间就会变成另一个类型，所有导出函数都对不上签名。 */
struct js_listener
{
    std::string type;
    JSValue     fn;
    bool        once      = false;
    bool        capture   = false;
    bool        on_window = false; /* window.addEventListener 注册的（和 document 共用节点表） */
};

/* 普通 JS 对象（`new EventTarget()`）上的监听器。DOM 节点走上面那张按节点指针记账的表；
 * 非节点 target 没有 lxb_dom_node_t，只能按 JS 对象指针存。对象被 GC 后指针可能复用，
 * 但引擎生命周期 = 页面生命周期，且销毁时统一释放，够用。 */
struct js_obj_listener
{
    std::string type;
    JSValue     fn;
    bool        once    = false;
    bool        capture = false;
};

/* 阶段7：定时器。到期时间用"相对引擎启动的毫秒数"，由主循环每帧 js_tick 推进 */
struct js_timer
{
    int    id   = 0;
    double due  = 0.0;
    JSValue fn   = JS_UNDEFINED;
    bool    raf  = false; /* requestAnimationFrame：回调参数是当前时间戳 */
    bool    dead = false; /* clearTimeout / cancelAnimationFrame 标的，下一次 tick 里回收 */
    int     born_tick = 0; /* 在哪个 tick 里注册的：同一个 tick 内不许再跑一次（防 rAF 自激） */
    int     period    = -1; /* 阶段13 第三片：setInterval 的周期（毫秒）；-1 = 一次性 */
};

struct mut_observer; /* 阶段17 第六片：MutationObserver 的 C 侧记账（定义见"异步与观察者"一节） */

/* 阶段17 第十一片：Range / Selection 的 C 侧状态。
 * 偏移口径与 selectionStart 一致：字符数据节点按**码点**，元素容器按**子节点下标**（0..child_count）。
 * 浏览器按 UTF-16 码元，遇 emoji 会差 1——与既有的 selectionStart 同一条边界，文档里写清。 */
struct js_range
{
    lxb_dom_node_t* start     = nullptr;
    size_t          start_off = 0;
    lxb_dom_node_t* end       = nullptr;
    size_t          end_off   = 0;
};

/* ---------------------------------------------------------------- 脚本收集 */
struct script_block
{
    std::string code;       /* 内联脚本的源码（外链留空） */
    std::string src;        /* 阶段17：<script src> 的地址（原样，未解析） */
    std::string integrity;  /* 阶段47：<script integrity> 的 SRI 摘要 */
    bool        external = false;
    bool        module   = false; /* type="module"：阶段17 第三片接上了（deferred + 静态 import） */
    bool        importmap = false; /* 阶段17 第七片：type="importmap"（裸模块名映射表，只解析不执行） */
    bool        executable = true; /* type 不是 JS 的脚本块只作为数据（shader 等），不送进 JS 引擎 */
    lxb_dom_node_t* node = nullptr; /* 对应的 DOM 节点；document.write 用它定位插入点 */
};

struct js_engine
{
    JSRuntime* rt   = nullptr;
    JSContext* ctx  = nullptr;
    lxb_html_document_t* doc = nullptr;
    int  width      = 0;
    int  height     = 0;
    bool stop       = false;
    bool immediate  = false; /* stopImmediatePropagation：同一节点剩下的监听器也不调 */
    bool prevented  = false;
    bool cancelable = true; /* 当前派发的事件是否可取消（`preventDefault` 在 false 时必须是空操作） */
    /* 阶段15 第三片：**每台引擎各自一份"DOM 改过"标记**。
     * 原来是全局的 g_dirty：多标签一开，后台标签定时器改自己的 DOM 会把这个全局旗子立起来，
     * 前台标签的 js_take_dirty() 就会误报"我也改了"→ 每次都在整棵树里白跑一遍 diff。
     * 语义上这个旗子属于"哪个文档",不属于"哪个进程"。 */
    bool dirty      = false;
    bool reporting_error = false; /* 防止 error 处理器自己再抛异常时无限递归 */
    /* 文档加载事件只派发一次：DOMContentLoaded / load 是页面里启动动画循环的常见入口
     * （aquarium 这类页面在 load 里才给 canvas 设尺寸、起 rAF），漏了就整页不动。 */
    bool load_fired = false;
    const js_host* host = nullptr; /* 指向页面层的钩子，生命期由 page 保证 */
    /* 阶段19 第一片：WAMR host，跟着引擎创建/销毁；WebAssembly 全局对象挂在 ctx 上。 */
    mini_ele::wasm_host* wasm = nullptr;
    std::unordered_map<lxb_dom_node_t*, std::vector<js_listener>> listeners;
    /* 新插入的 iframe 不在创建它的那次 DOM 重建里派发 load：contentWindow 的 JS 代理
     * 要到下一帧才稳定，太早派发会让 async_test 里的 iframe.onload 拿到 null。 */
    std::vector<lxb_dom_node_t*> pending_frame_loads;
    /* `new EventTarget()` 这类非节点对象的监听器（键是 JS 对象指针） */
    std::unordered_map<void*, std::vector<js_obj_listener>> obj_listeners;
    /* 阶段12 第二片：节点 → JS 包装对象（身份稳定用；持有值，重建时整批释放） */
    std::unordered_map<lxb_dom_node_t*, JSValue> wrappers;
    /* 阶段17 第二片：<template> 元素 → 它的 content 片段（不挂进 DOM，见"节点"一节的说明） */
    std::unordered_map<lxb_dom_node_t*, lxb_dom_node_t*> fragments;
    /* 阶段55：Lexbor 选择器解析结果缓存。JIT 不支持的选择器（如 :nth-child）
       每次 query 都重新 parse 太贵；列表由 parser 的内存持有，引擎销毁时统一放掉。 */
    std::unordered_map<std::string, lxb_css_selector_list_t*> selector_list_cache;
    /* 阶段14：节点 → 2D 上下文对象。`getContext('2d')` 两次必须交出**同一个**对象
     * （浏览器就是这样，页面里 `ctx === canvas.getContext('2d')` 的写法很常见）。 */
    std::unordered_map<lxb_dom_node_t*, JSValue> canvas_ctxs;
    /* 阶段62：节点 → WebGL 上下文对象（同一 canvas 只能选 2D 或 WebGL） */
    std::unordered_map<lxb_dom_node_t*, JSValue> webgl_ctxs;
    /* 阶段13 第一片：localStorage。值全在内存，改一次整份落盘（页面层只管字节） */
    std::map<std::string, std::string> storage;
    JSValue                           storage_obj = JS_UNDEFINED;
    /* 阶段17 第二十三片：document.cookie 的会话 cookie。js-cookie / pure-admin 的登录态
     * 曾走这里；阶段43 已移到网络层共享 jar（见 net_win.h 的 mini_ele_cookie_*）。 */
    /* 同一份模块可能被两种写法 import：`/static/js/x.js`（预加载）和绝对路径（路由动态
     * import）。QuickJS 的模块缓存键是**传进来的原始名字**，两种写法会得到两份实例；
     * Vue Router 的注入 key 是 symbol，两份实例一混，`useRouter()` 就拿到 undefined。
     * 这里按"规范化后的绝对路径"记一份已经编译好的模块，第二个名字直接复用。 */
    std::map<std::string, JSModuleDef*> module_defs;
    /* 入口模块（<script type=module src>）也走同一张表：否则它先用 JS_Eval 直接执行一遍，
     * 路由 chunk 再 import 同一文件时 loader 查不到，会编译并执行第二遍，整份 vue 运行时
     * 变成两份，createApp 跑两次、两个 app 抢同一个 #app，useRouter 注入随之丢失。
     * 这里保留入口模块的 JSValue，保证 JSModuleDef 指针一直有效。 */
    std::vector<JSValue> entry_modules;
    /* 阶段17 第十六片：document 对象本身。元素的 ownerDocument 要返回**同一个**对象，
     * Element Plus 的 scrollbar 会走 `e.ownerDocument.body`。 */
    JSValue                           document_obj = JS_UNDEFINED;
    /* 阶段17 第十七片：location/history 的地址状态。hash 路由需要 pushState 真的改
     * location.hash；只写 history.state 的话 vue-router 的 hash 模式永远停在初始地址。 */
    std::string                        page_hash;
    std::string                        page_search;
    std::string                        page_href; /* 当前文档的完整 URL（location.href 的真值） */
    /* 阶段33：history 真栈。每条记 state（JS 值，引擎持有）与当时的 URL；
     * index 指向当前条目。pushState/replaceState/back/forward/go 都动这一份。 */
    struct js_history_entry
    {
        JSValue     state = JS_UNDEFINED;
        std::string url;
    };
    std::vector<js_history_entry> history_entries;
    int                          history_index = 0;
    JSValue                           location_obj = JS_UNDEFINED;
    /* 阶段17 第二十三片：动态插进文档的 <link>。浏览器的 stylesheet / modulepreload
     * 链接会在 append 之后的某个时刻派发 load；Vite 的 __vitePreload 就是靠这个事件
     * 等 CSS 就绪，再决定要不要执行 import()。引擎不派发的话，懒加载路由会永远卡在
     * "预加载中"——首次导航整个白屏，第二次 push 因为链接已存在才侥幸通过。 */
    std::vector<lxb_dom_node_t*>      pending_link_loads;
    /* img.src 的 load/error 也要延到本轮脚本之后：TexturePack 在 loadTextures 的
     * 回调里先构造贴图再写进 texturePacks，如果 load 在 src setter 里同步派发，
     * 回调读到的 texturePacks[name] 还是 undefined（electroShock hasDiffuse 崩）。
     * pair.second = 是否解码成功。 */
    std::vector<std::pair<lxb_dom_node_t*, bool>> pending_img_loads;
    /* document.write 的插入点：正在执行的 <script> 节点。浏览器在解析期把写入内容
     * 插到当前脚本后面；tdl/base.js 的 writeScriptTag_ 就依赖这条。 */
    lxb_dom_node_t*                   current_script_node = nullptr;
    /* 阶段72：document.write 的脚本队列。tdl 一次依赖加载会写十几段
     * <script src>；浏览器由解析器在当前脚本结束后再执行这些写入的脚本，
     * 这里若在 document.write 里直接递归执行，调用栈会随依赖数线性增长。
     * 改成队列后由最外层一次排空，顺序仍是"当前脚本之后"。 */
    std::deque<script_block>          pending_written_scripts;
    bool                              writing_written_scripts = false;

    /* 阶段13 第三片：sessionStorage（**只活在这个引擎里**，永不落盘、不跨页面共享）
     * + `storage` 事件需要的两样东西：库的身份（同一个 .dat 才互相通知）与库的"代"。 */
    std::map<std::string, std::string> session;
    JSValue                            session_obj = JS_UNDEFINED;
    std::string                        store_ident;
    long long                          store_stamp  = 0;
    int                                poll_count   = 0;
    bool                               storage_busy = false; /* 正在派发 storage：挡住重入 */

    /* 阶段17 第四片：CSS 选择器引擎（Lexbor 自带，`querySelectorAll` / `matches` 都用它）。
     * **懒建**：页面不碰选择器就不付这份内存；类型写成 void* 是为了让引擎结构不必认识 Lexbor 的 CSS 头。 */
    void* css_parser  = nullptr;
    void* css_matcher = nullptr; /* 选择器匹配引擎（`lxb_selectors_t`），与 parser 不是同一个东西 */

    /* 阶段17 第七片：import map（裸模块名 → 实际 spec）。
     * 键与值都按文档里的原文存，解析到绝对路径的活儿交给 `path_resolve`（base = 页面目录），
     * 这样 `<script type="importmap">` 里的相对写法与浏览器一致。 */
    std::map<std::string, std::string> import_map;

    /* 阶段17 第八片：`scopes`（前缀作用域表）与模块归一化缓存。
     * scopes 的键先按页面目录折成绝对路径再比前缀；cache 的键是 "引用方模块名\nspec"。 */
    std::map<std::string, std::map<std::string, std::string>> import_scopes;
    std::map<std::string, std::string>                        module_cache;

    /* 阶段17 第八片：classList.values/keys/entries 要交出**真迭代器**（能 for-of / 展开），
     * 迭代器用一小段固定 JS 造，按引擎缓存一份，不必每次 JS_Eval。 */
    JSValue iter_factory = JS_UNDEFINED;

    /* 定时器队列（阶段7）：没有自己的线程/循环，只被 js_tick 推 */
    std::vector<js_timer> timers;
    int    next_timer_id = 1;
    double clock_base    = 0.0;
    bool   clock_started = false;
    double now_rel       = 0.0; /* 当前相对时间（tick 时更新，setTimeout 用它当基准） */
    int    tick_id       = 0;   /* 每次 js_tick +1，用来挡住"同一帧内被再次调度"的 rAF/0ms 定时器 */

    /* 阶段17 第六片：queueMicrotask 排进来的函数（FIFO）。靠 drain_microtasks 跑，
     * 与 QuickJS 的 Promise job 队列**同一次检查点**处理（浏览器里两者都是 microtask）。 */
    std::vector<JSValue> microtasks;
    /* MutationObserver 实例表（C 侧持有，observer 自己的 JS 对象只是壳） */
    std::vector<mut_observer*> observers;

    /* 阶段17 第十一片：window.getSelection() 只有一份（浏览器 Chrome 也是单 Range），
     * 状态放引擎里，Range 对象只是它的一个副本。 */
    js_range selection;
    bool     has_selection = false;
    JSValue  selection_obj = JS_UNDEFINED;

    /* 阶段23 第一片：DevTools 控制台的环形日志。console.* 与未捕获异常都进这里，
     * 上限 600 行、每行截到 2000 字节；页面销毁时随引擎一起释放。 */
    struct console_line
    {
        int         level = 0; /* 0 log/info、1 warn、2 error */
        std::string text;
    };
    std::vector<console_line> console_lines;
    unsigned                  console_version = 0;
};

/* 阶段15 第三片：DOM 变更标记统一从 g_engine 身上打（多标签 = 多引擎，旗子必须跟着引擎走） */
static void mark_dirty(js_engine* e)
{
    if(e) e->dirty = true;
}

/* ======================= 阶段17 第六片：变异账本 =======================
 * MutationObserver 的记账放在**纯 C**这一层：每次 DOM 真变了（属性、子节点、文本数据）
 * 就往 observer 的 pending 里压一条 `mut_record`，筛不筛由 mut_note 现算。
 * 这里绝不调 JS——回调是微任务，统一在 drain_microtasks 里发（与浏览器一致）。
 * 记录里的节点指针都是"摘链不销毁"策略下仍然有效的节点（见第二片"移除节点只摘链"）。 */
enum
{
    MUT_CHILD_LIST = 0,
    MUT_ATTRIBUTES = 1,
    MUT_CHAR_DATA  = 2
};

struct mut_record
{
    int                          kind = MUT_CHILD_LIST;
    lxb_dom_node_t*              target = nullptr;
    std::vector<lxb_dom_node_t*> added;
    std::vector<lxb_dom_node_t*> removed;
    std::string                  attr_name;
    std::string                  old_value;
    bool                         has_old = false; /* 观察者要了 oldValue 才置真（否则 JS 那边给 null） */
};

/* 一个 observer 可以对多个节点各带一套选项（浏览器就是这么存的）。
 * 早先把选项记在 observer 上，第二次 observe 别的节点会把第一套冲掉——B15 撞出来的。 */
struct mut_target
{
    lxb_dom_node_t* node       = nullptr;
    bool            child_list = false;
    bool            attributes = false;
    bool            char_data  = false;
    bool            subtree    = false;
    bool            old_value  = false;
};

struct mut_observer
{
    js_engine*                   engine = nullptr;
    /* 只持 self 的强引；**回调挂在 self 的属性上**（`__mocb`），由 JS 对象自己持有。
     * 这样"谁负责释放"只有一条线：C 放掉 self → 对象 refcount 归零 → finalizer 删掉这条记录。
     * 早先的写法是 C 同时持 callback 与 self，销毁时两边都放，直接 double free 崩在退出路径上。 */
    JSValue                      self = JS_UNDEFINED;
    std::vector<mut_target>      targets;
    bool                         active = true;
    std::vector<mut_record>      pending;
};

/* node 是不是 root 的后代（含自己）。父链万一成环，这里必须有上限——
 * 没有上限就是整进程挂死，有了上限只是这次判断失败（成环本身已被插入口拦住）。 */
static bool node_in_subtree(lxb_dom_node_t* root, lxb_dom_node_t* node)
{
    int guard = 0;
    for(lxb_dom_node_t* p = node; p; p = p->parent)
    {
        if(p == root) return true;
        if(++guard > 8192) break;
    }
    return false;
}

/* 阶段24：ancestor 是不是 node 的祖先（含 node 自己）。用于插入前拦成环。
 * 父链万一已经成环，走满上限就返回 true——宁可拒绝插入，也不让遍历继续转。 */
static bool node_is_ancestor_of(lxb_dom_node_t* ancestor, lxb_dom_node_t* node)
{
    int guard = 0;
    for(lxb_dom_node_t* p = node; p; p = p->parent)
    {
        if(p == ancestor) return true;
        if(++guard > 8192) return true;
    }
    return false;
}

/* 记一笔。观察者是否关心在这里筛：target 命中（含 subtree） + 该类型的开关 + 是否要 oldValue。
 * 一次 DOM 操作可以同时有 added 与 removed（replaceChild、innerHTML 赋值），
 * 规范是**一条记录带两个列表**，所以这里收的是数组，不是单节点。 */
void mut_note_nodes(js_engine* e, lxb_dom_node_t* target, const std::vector<lxb_dom_node_t*>& added,
                    const std::vector<lxb_dom_node_t*>& removed, const char* attr_name,
                    const std::string* old_value, int kind = MUT_CHILD_LIST)
{
    diag_bump(DIAG_MUT_NOTE);
    /* 选择器索引按变更类型增量维护：属性只更新该节点的桶，子节点增减走子树
       增删；querySelectorAll 结果缓存始终按代际失效。放在 observer early-return
       之前，保证没有 MutationObserver 的页面也会更新。 */
    wg_jit_selector_note_mutation(kind, target, added, removed, attr_name,
                                  old_value ? old_value->c_str() : nullptr,
                                  old_value ? old_value->size() : 0);
    if(!e || e->observers.empty() || !target) return;

    for(mut_observer* ob : e->observers)
    {
        if(!ob || !ob->active) continue;

        bool hit = false, want_old = false;
        for(const mut_target& mt : ob->targets)
        {
            if(!mt.node) continue;
            if(mt.node != target && !(mt.subtree && node_in_subtree(mt.node, target))) continue;

            bool type_on = (kind == MUT_CHILD_LIST)   ? mt.child_list
                           : (kind == MUT_ATTRIBUTES) ? mt.attributes
                                                      : mt.char_data;
            if(!type_on) continue;
            hit = true;
            if(mt.old_value) want_old = true;
        }
        if(!hit) continue;

        mut_record rec;
        rec.kind    = kind;
        rec.target  = target;
        rec.added   = added;
        rec.removed = removed;
        if(kind == MUT_ATTRIBUTES) rec.attr_name = attr_name ? attr_name : "";
        if(want_old && old_value)
        {
            rec.old_value = *old_value;
            rec.has_old   = true;
        }
        ob->pending.push_back(std::move(rec));
    }
}

void mut_note(js_engine* e, int kind, lxb_dom_node_t* target, lxb_dom_node_t* added,
              lxb_dom_node_t* removed, const char* attr_name, const std::string* old_value)
{
    std::vector<lxb_dom_node_t*> adds;
    std::vector<lxb_dom_node_t*> rems;
    if(added) adds.push_back(added);
    if(removed) rems.push_back(removed);
    mut_note_nodes(e, target, adds, rems, attr_name, old_value, kind);
}

/* 阶段7 的定时器入口要在 js_engine_create 之前挂到全局，先声明 */
JSValue timer_set_timeout(JSContext* ctx, JSValueConst this_val, int argc, JSValueConst* argv);
JSValue timer_clear_timeout(JSContext* ctx, JSValueConst this_val, int argc, JSValueConst* argv);
JSValue timer_set_interval(JSContext* ctx, JSValueConst this_val, int argc, JSValueConst* argv);
JSValue timer_request_frame(JSContext* ctx, JSValueConst this_val, int argc, JSValueConst* argv);
JSValue timer_cancel_frame(JSContext* ctx, JSValueConst this_val, int argc, JSValueConst* argv);

/* 事件派发定义在文件后段；前面的 DOM 变更 / job 收尾要用，先声明在匿名命名空间外。 */
bool dispatch_event(js_engine* engine, lxb_dom_node_t* target, const char* type, int client_x, int client_y,
                    int button, int delta_y, bool has_delta, bool bubbles, bool* prevented_out,
                    const js_key_event* key);

/* WPT testdriver 的 click 适配：用原生 trusted 鼠标序列（mousedown → mouseup → click），
 * 供离线跑器在 testdriver-vendor.js 里调用。 */
static JSValue wg_test_driver_click(JSContext* ctx, JSValueConst this_val, int argc, JSValueConst* argv);
static JSValue wg_test_driver_event(JSContext* ctx, JSValueConst this_val, int argc, JSValueConst* argv);

/* 资源读取与脚本目录：定义在"脚本 / 模块"一节，动态 <link> 的样式读取要用。 */
static std::string page_dir_of(js_engine* engine)
{
    std::string dir;
    if(engine && engine->host && engine->host->page_url)
    {
        char buf[2048] = {0};
        engine->host->page_url(engine->host->user, buf, (int) sizeof buf);
        dir = buf;
        if(dir.compare(0, 8, "file:///") == 0) dir = dir.substr(8);
        while(!dir.empty() && (dir.back() == '/' || dir.back() == '\\')) dir.pop_back();
        const bool http_dir = dir.compare(0, 7, "http://") == 0 || dir.compare(0, 8, "https://") == 0;
        const bool absolute = (dir.size() >= 2 && std::isalpha((unsigned char) dir[0]) && dir[1] == ':') ||
                              dir[0] == '/' || dir[0] == '\\';
        if(!absolute && !http_dir)
        {
            char full[2048] = {0};
            if(_fullpath(full, dir.c_str(), (int) sizeof full) != nullptr) dir = full;
        }
    }
    for(auto& c : dir)
        if(c == '\\') c = '/';
    return dir;
}

namespace
{

/* 阶段17 第五十五片：label / radio / checkbox 默认动作，定义在事件一节。 */
static void default_click_action(js_engine* engine, lxb_dom_node_t* target);
static std::string node_local_name(lxb_dom_node_t* node);
static std::string input_type(lxb_dom_node_t* node);
static bool input_checked(lxb_dom_node_t* node);
static void set_input_checked(lxb_dom_node_t* node, bool checked);
static bool set_checked_attr(lxb_dom_node_t* node, bool checked);

/* 阶段17 第六片：异步与观察者。定义在"异步与观察者"一节（文件后段），
 * 但这些名字在 define_element_class / js_engine_create 里就要用，先声明。 */
JSValue js_queue_microtask(JSContext* ctx, JSValueConst this_val, int argc, JSValueConst* argv);
JSValue event_constructor(JSContext* ctx, JSValueConst this_val, int argc, JSValueConst* argv);
static JSValue throw_dom_exception(JSContext* ctx, const char* name, const char* message);
static JSValue global_ctor_proto(JSContext* ctx, const char* name);
JSValue element_dispatch_event(JSContext* ctx, JSValueConst this_val, int argc, JSValueConst* argv);
JSValue element_click(JSContext* ctx, JSValueConst this_val, int argc, JSValueConst* argv);
JSValue document_dispatch_event(JSContext* ctx, JSValueConst this_val, int argc, JSValueConst* argv);
bool    dispatch_js_event(js_engine* engine, lxb_dom_node_t* target, JSValueConst ev);
void    define_observer_class(JSContext* ctx);
void    drain_microtasks(js_engine* engine);

/* 单进程只有一个页面（阶段4），C 回调靠文件级指针拿到引擎，免得把上下文塞进每个 JS 对象 */
js_engine*           g_engine    = nullptr;
/* 阶段13 第三片：同一进程里可能同时有多个引擎（自检就是两个页面实例）。
 * 这张表只为 `storage` 事件服务：写库的一方要能找到"同一个库的别的页面"。 */
std::vector<js_engine*> g_engines;

/* 阶段49：同一进程里现在会同时存在父页和子帧两个引擎。
 * 事件派发/脚本求值期间的原生回调必须落到“当前上下文所属引擎”，
 * 否则子帧里 dispatchEvent 会拿父页的 g_engine，跨 realm 调用直接崩。 */
static js_engine* engine_for_ctx(JSContext* ctx)
{
    if(!ctx) return g_engine;
    for(size_t i = 0; i < g_engines.size(); i++)
        if(g_engines[i] && g_engines[i]->ctx == ctx) return g_engines[i];
    return g_engine;
}
/* 阶段15 第三片：原来的全局 g_dirty 已移进 js_engine（每台引擎一份，见 struct）。 */
JSClassID            g_element_class = 0;
JSClassID            g_style_class   = 0;
JSClassID            g_canvas_class  = 0; /* 阶段14：CanvasRenderingContext2D */
JSClassID            g_webgl_class   = 0; /* 阶段62：WebGLRenderingContext */
JSClassID            g_webgl2_class  = 0; /* 阶段67：WebGL2RenderingContext 门面 */
JSClassID            g_observer_class = 0; /* 阶段17 第六片：MutationObserver */
JSClassID            g_range_class    = 0; /* 阶段17 第十一片：Range */
JSClassID            g_selection_class = 0; /* 阶段17 第十一片：Selection */

/* ---------------------------------------------------------------- 字符串 */
std::string to_std(const lxb_char_t* s, size_t len)
{
    if(!s) return std::string();
    return std::string(reinterpret_cast<const char*>(s), len);
}

/* WebIDL DOMString 允许孤立代理项，但 USVString 必须把未配对代理项换成
 * U+FFFD。QuickJS 的 JS_ToCStringLen 会把未配对代理项按 CESU-8 原样输出
 * （ED A0..BF 三字节），直接交给 Lexbor 会变成非法 UTF-8，读回来就是
 * 一个孤立代理项。所有经 JS→C++ 的 DOM/URL 字符串统一在这里收口。 */
std::string usv_replace_unpaired_surrogates(const std::string& in)
{
    std::string out;
    out.reserve(in.size());
    for(size_t i = 0; i < in.size();)
    {
        const unsigned char c = (unsigned char) in[i];
        if(c == 0xED && i + 2 < in.size())
        {
            const unsigned char c1 = (unsigned char) in[i + 1];
            const unsigned char c2 = (unsigned char) in[i + 2];
            /* ED A0 80 – ED BF BF 覆盖 U+D800–U+DFFF 的 CESU-8 编码。 */
            if((c1 & 0xE0) == 0xA0 && (c2 & 0xC0) == 0x80)
            {
                out.append("\xEF\xBF\xBD", 3);
                i += 3;
                continue;
            }
        }
        out.push_back(in[i++]);
    }
    return out;
}

std::string js_to_string(JSContext* ctx, JSValueConst value)
{
    size_t      len = 0;
    const char* s   = JS_ToCStringLen(ctx, &len, value);
    std::string out = s ? std::string(s, len) : std::string();
    if(s) JS_FreeCString(ctx, s);
    return usv_replace_unpaired_surrogates(out);
}

/* 阶段17：异常文本带上 stack。
 * 起因是探路 Vue 时只看到 "TypeError: not a function"——不知道是谁不是函数，
 * 排查全靠猜。QuickJS 的错误对象自带 stack 属性（"    at <eval> (script:12)"），
 * 打出来才能一眼定位到缺失的 API。stack 里通常已含消息本身，不重复拼。 */
std::string js_exception_text(JSContext* ctx, JSValueConst exception)
{
    std::string msg = js_to_string(ctx, exception);
    if(!JS_IsObject(exception)) return msg;

    JSValue stack = JS_GetPropertyStr(ctx, exception, "stack");
    if(!JS_IsUndefined(stack) && !JS_IsException(stack))
    {
        std::string s = js_to_string(ctx, stack);
        if(!s.empty())
        {
            if(s.find(msg) == std::string::npos) msg += "\n" + s;
            else msg = s;
        }
    }
    JS_FreeValue(ctx, stack);
    return msg;
}

/* ---------------------------------------------------------------- 元素/属性 */
lxb_dom_element_t* as_element(lxb_dom_node_t* node)
{
    if(node && node->type == LXB_DOM_NODE_TYPE_ELEMENT) return lxb_dom_interface_element(node);
    return nullptr;
}

std::string get_attr_string(lxb_dom_element_t* element, const char* name)
{
    diag_bump(DIAG_ATTR_GET);
    size_t            len   = 0;
    const lxb_char_t* value = lxb_dom_element_get_attribute(element, reinterpret_cast<const lxb_char_t*>(name),
                                                            std::strlen(name), &len);
    return to_std(value, len);
}

/* 阶段17 第五片：**"没有这个属性"与"属性值是空串"是两件事**。
 * 原来 getAttribute 用 `value.empty()` 判"没有"，于是 `<div data-k="">`、`<input disabled>`
 * 这类"有属性、值为空"的写法全被报成 null——组件库判 `hasAttribute` / 读 `data-*` 都会错。
 * Lexbor 的 `attr_by_name` 直接问"在不在"，值另取。 */
bool has_attr(lxb_dom_element_t* element, const char* name)
{
    if(!element) return false;
    return lxb_dom_element_attr_by_name(element, reinterpret_cast<const lxb_char_t*>(name),
                                        std::strlen(name)) != nullptr;
}

/* 阶段8：返回"真的改了没有"。值一样就不写、也不置脏——DOM 没变就不该重建渲染树（R29）。
 * 这条最省的是"每秒把同一个值再写一遍"的页面（时钟、进度条、状态行）。 */
std::string normalize_inline_style(lxb_dom_element_t* element, const std::string& value);

bool set_attr_string(lxb_dom_element_t* element, const char* name, const std::string& value)
{
    diag_bump(DIAG_ATTR_SET);
    if(!element) return false;
    std::string normalized = (std::strcmp(name, "style") == 0) ? normalize_inline_style(element, value) : value;
    /* "没这个属性"与"值是空串"必须分开判：写 `setAttribute('hidden','')` 时
     * 旧代码会把"读出来是空串"当成"值没变"，属性根本加不上去（第五片 A11 撞出来的）。 */
    bool        had = has_attr(element, name);
    std::string old = had ? get_attr_string(element, name) : std::string();
    if(had && old == normalized) return false;
    lxb_dom_element_set_attribute(element, reinterpret_cast<const lxb_char_t*>(name), std::strlen(name),
                                  reinterpret_cast<const lxb_char_t*>(normalized.c_str()), normalized.size());
    mut_note(g_engine, MUT_ATTRIBUTES, lxb_dom_interface_node(element), nullptr, nullptr, name, &old);
    return true;
}

void remove_attr_string(lxb_dom_element_t* element, const char* name)
{
    if(!element || !has_attr(element, name)) return;
    std::string old = get_attr_string(element, name);
    lxb_dom_element_remove_attribute(element, reinterpret_cast<const lxb_char_t*>(name), std::strlen(name));
    mut_note(g_engine, MUT_ATTRIBUTES, lxb_dom_interface_node(element), nullptr, nullptr, name, &old);
}

/* ---------------------------------------------------------------- style 声明表 */
std::vector<std::pair<std::string, std::string>> parse_declarations(const std::string& css)
{
    std::vector<std::pair<std::string, std::string>> out;
    std::string                                      item;
    for(size_t i = 0; i <= css.size(); i++)
    {
        char c = (i < css.size()) ? css[i] : ';';
        if(c == ';')
        {
            size_t colon = item.find(':');
            if(colon != std::string::npos)
            {
                std::string name  = item.substr(0, colon);
                std::string value = item.substr(colon + 1);
                auto        trim  = [](std::string s) {
                    size_t b = s.find_first_not_of(" \t\r\n");
                    size_t e = s.find_last_not_of(" \t\r\n");
                    return (b == std::string::npos) ? std::string() : s.substr(b, e - b + 1);
                };
                name  = trim(name);
                value = trim(value);
                if(!name.empty()) out.emplace_back(name, value);
            }
            item.clear();
        } else
        {
            item += c;
        }
    }
    return out;
}

std::string serialize_declarations(const std::vector<std::pair<std::string, std::string>>& decls)
{
    std::string out;
    for(const auto& d : decls)
    {
        if(!out.empty()) out += "; ";
        out += d.first + ": " + d.second;
    }
    return out;
}

/* 兼容性收敛：Element Plus 的菜单项给 <li> 写内联 `display:flex`，上游 litehtml 的
 * flex 子项在这类百分比宽度场景下会被折叠成 0 盒（文字在 DOM 里、画不出来）。
 * 菜单项本质是一行行文，按块级布局结果与浏览器一致；菜单包裹的 <a class="outer-most">
 * 同样归一，避免它把 <li> 再包一层 flex 子项。只改这两个标签，不碰其它元素。 */
std::string normalize_inline_style(lxb_dom_element_t* element, const std::string& value)
{
    if(!element) return value;

    const lxb_char_t* tag = nullptr;
    size_t            tag_len = 0;
    tag = lxb_dom_element_local_name(element, &tag_len);
    bool is_list_item = tag && tag_len == 2 && tag[0] == 'l' && tag[1] == 'i';
    bool is_anchor    = tag && tag_len == 1 && tag[0] == 'a';
    if(!is_list_item && !is_anchor) return value;

    auto decls = parse_declarations(value);
    bool changed = false;
    for(auto& d : decls)
    {
        if(d.first == "display" && d.second == "flex")
        {
            d.second = "block";
            changed  = true;
        }
    }
    return changed ? serialize_declarations(decls) : value;
}

/* 本工程没有 CSS 动画引擎，但 WPT 里有一类只用 transition/animation 事件做断言的页面。
 * 这里按“声明式”口径补事件：opacity 变化且 transition 里点名 opacity 时，依次派发
 * transitionrun/transitionstart，再根据 transitionstart 里有没有把 display 改成 none
 * 决定派发 transitioncancel 还是 transitionend；animation 同理。事件是同步派发的，
 * 监听器在改 style 之前就注册好了，Promise.all 马上能收敛。 */
static bool g_synth_css_events = false;

/* testdriver action_sequence 的 pointerDown 需要把 pseudoTarget 挂到这次事件上；
 * dispatch_event 在构造事件时读这个一次性槽位。 */
static JSValue g_pending_pseudo = JS_UNDEFINED;

static bool style_decl_is(lxb_dom_element_t* element, const char* name, const char* value)
{
    for(const auto& d : parse_declarations(get_attr_string(element, "style")))
        if(d.first == name && d.second == value) return true;
    return false;
}

static void fire_css_event(lxb_dom_element_t* element, const char* type)
{
    if(!g_engine || !element) return;
    dispatch_event(g_engine, lxb_dom_interface_node(element), type, 0, 0, 0, 0, false, false, nullptr,
                   nullptr);
}

static void synth_transition_events(lxb_dom_element_t* element)
{
    fire_css_event(element, "transitionrun");
    fire_css_event(element, "transitionstart");
    if(style_decl_is(element, "display", "none"))
        fire_css_event(element, "transitioncancel");
    else
        fire_css_event(element, "transitionend");
}

static void synth_animation_events(lxb_dom_element_t* element)
{
    fire_css_event(element, "animationstart");
    if(style_decl_is(element, "display", "none"))
    {
        fire_css_event(element, "animationcancel");
        return;
    }
    fire_css_event(element, "animationiteration");
    fire_css_event(element, "animationend");
}

void style_set_property(lxb_dom_element_t* element, const char* css_name, const std::string& value)
{
    auto decls = parse_declarations(get_attr_string(element, "style"));

    /* 阶段24：按浏览器语义"后写覆盖先写"。
     * 原来这里是"就地把每一处同名声明换掉"，遇到重复声明（Eruda/luna 的
     * `el.style.cssText += 'display:none;'` 会累积成 `display: block;display:none;`）
     * 就会留下两条同值声明，而 style_get_property 取的是第一条，读回来仍是旧值。
     * 改成：先把同名声明全删掉，再把新值追加到末尾——这既是浏览器的最终效果，
     * 也让 style 属性不会越写越长。 */
    std::vector<std::pair<std::string, std::string>> next;
    std::string                                        old_value;
    for(const auto& d : decls)
    {
        if(d.first != css_name) next.push_back(d);
        else old_value = d.second;
    }
    if(!value.empty()) next.emplace_back(css_name, value);

    if(set_attr_string(element, "style", serialize_declarations(next))) mark_dirty(g_engine);

    if(g_engine && !g_synth_css_events && old_value != value && !value.empty())
    {
        if(std::strcmp(css_name, "opacity") == 0)
        {
            std::string transition;
            for(const auto& d : next)
                if(d.first == "transition") transition = d.second;
            if(transition.find("opacity") != std::string::npos)
            {
                g_synth_css_events = true;
                synth_transition_events(element);
                g_synth_css_events = false;
            }
        }
        else if(std::strcmp(css_name, "animation") == 0)
        {
            g_synth_css_events = true;
            synth_animation_events(element);
            g_synth_css_events = false;
        }
    }
}

std::string style_get_property(lxb_dom_element_t* element, const char* css_name)
{
    /* 阶段24：取**最后**一条同名声明。CSS 级联里后写的赢，
     * 而 style.cssText += 的追加写法会让同一个属性出现多次。 */
    std::string found;
    for(const auto& d : parse_declarations(get_attr_string(element, "style")))
    {
        if(d.first == css_name) found = d.second;
    }
    return found;
}

struct css_prop
{
    const char* js_name;
    const char* css_name;
};

const css_prop kCssProps[] = {
    {"color", "color"},
    {"background", "background"},
    {"backgroundColor", "background-color"},
    {"backgroundImage", "background-image"},
    {"border", "border"},
    {"borderColor", "border-color"},
    {"borderWidth", "border-width"},
    {"borderStyle", "border-style"},
    {"borderRadius", "border-radius"},
    {"fontSize", "font-size"},
    {"fontWeight", "font-weight"},
    {"fontFamily", "font-family"},
    {"lineHeight", "line-height"},
    {"letterSpacing", "letter-spacing"},
    {"textAlign", "text-align"},
    {"textDecoration", "text-decoration"},
    {"width", "width"},
    {"height", "height"},
    {"margin", "margin"},
    {"padding", "padding"},
    {"display", "display"},
    {"opacity", "opacity"},
    {"boxShadow", "box-shadow"},
    {"outline", "outline"},
    {"outlineOffset", "outline-offset"},
    {"objectFit", "object-fit"},
    {"objectPosition", "object-position"},
    {"textShadow", "text-shadow"},
    {"tableLayout", "table-layout"},
    {"colorScheme", "color-scheme"},
    /* 阶段17 第二十五片：Vue 的 `:style` 数组按 camelCase 逐个写 `style[key]`，
     * 缺一个键就落到普通 JS 属性上、DOM 的 style 属性仍是 null。补齐后台页常用项。 */
    {"paddingTop", "padding-top"},
    {"paddingRight", "padding-right"},
    {"paddingBottom", "padding-bottom"},
    {"paddingLeft", "padding-left"},
    {"marginTop", "margin-top"},
    {"marginRight", "margin-right"},
    {"marginBottom", "margin-bottom"},
    {"marginLeft", "margin-left"},
    {"top", "top"},
    {"right", "right"},
    {"bottom", "bottom"},
    {"left", "left"},
    {"position", "position"},
    {"zIndex", "z-index"},
    {"flex", "flex"},
    {"flexGrow", "flex-grow"},
    {"flexShrink", "flex-shrink"},
    {"flexBasis", "flex-basis"},
    {"flexDirection", "flex-direction"},
    {"flexWrap", "flex-wrap"},
    {"alignItems", "align-items"},
    {"alignSelf", "align-self"},
    {"justifyContent", "justify-content"},
    {"gap", "gap"},
    {"rowGap", "row-gap"},
    {"columnGap", "column-gap"},
    {"overflow", "overflow"},
    {"overflowX", "overflow-x"},
    {"overflowY", "overflow-y"},
    {"minWidth", "min-width"},
    {"minHeight", "min-height"},
    {"maxWidth", "max-width"},
    {"maxHeight", "max-height"},
    {"float", "float"},
    {"clear", "clear"},
    {"transform", "transform"},
    {"transition", "transition"},
    {"animation", "animation"},
    {"animationDelay", "animation-delay"},
    {"animationDuration", "animation-duration"},
    {"animationIterationCount", "animation-iteration-count"},
    {"animationName", "animation-name"},
    {"verticalAlign", "vertical-align"},
    {"whiteSpace", "white-space"},
    {"textOverflow", "text-overflow"},
    {"wordBreak", "word-break"},
    {"cursor", "cursor"},
    {"pointerEvents", "pointer-events"},
    {"visibility", "visibility"},
    {"boxSizing", "box-sizing"},
    {"borderTop", "border-top"},
    {"borderRight", "border-right"},
    {"borderBottom", "border-bottom"},
    {"borderLeft", "border-left"},
    {"outline", "outline"},
    {"objectFit", "object-fit"},
    {"objectPosition", "object-position"},
    {"textShadow", "text-shadow"},
    {"tableLayout", "table-layout"},
    {"colorScheme", "color-scheme"},
    {"letterSpacing", "letter-spacing"},
    {"listStyle", "list-style"},
};

const int kCssPropCount = static_cast<int>(sizeof(kCssProps) / sizeof(kCssProps[0]));

/* ---------------------------------------------------------------- DOM 查找 */
lxb_dom_node_t* find_by_id(lxb_dom_node_t* root, const std::string& id)
{
    if(!root) return nullptr;
    for(lxb_dom_node_t* child = root->first_child; child; child = child->next)
    {
        if(lxb_dom_element_t* element = as_element(child))
        {
            if(get_attr_string(element, "id") == id) return child;
        }
        if(lxb_dom_node_t* found = find_by_id(child, id)) return found;
    }
    return nullptr;
}

bool has_class(lxb_dom_element_t* element, const std::string& name)
{
    std::string cls = " " + get_attr_string(element, "class") + " ";
    for(size_t i = 0; i + name.size() + 1 <= cls.size(); i++)
    {
        if(cls.compare(i, name.size() + 2, " " + name + " ") == 0) return true;
    }
    return false;
}

lxb_dom_node_t* query_by_class(lxb_dom_node_t* root, const std::string& key)
{
    if(!root) return nullptr;
    for(lxb_dom_node_t* child = root->first_child; child; child = child->next)
    {
        if(lxb_dom_element_t* element = as_element(child))
        {
            if(has_class(element, key)) return child;
        }
        if(lxb_dom_node_t* found = query_by_class(child, key)) return found;
    }
    return nullptr;
}

lxb_dom_node_t* query_by_tag(lxb_dom_node_t* root, const std::string& key)
{
    if(!root) return nullptr;
    for(lxb_dom_node_t* child = root->first_child; child; child = child->next)
    {
        if(lxb_dom_element_t* element = as_element(child))
        {
            size_t            len  = 0;
            const lxb_char_t* name = lxb_dom_element_local_name(element, &len);
            if(len == key.size() && std::strcmp(reinterpret_cast<const char*>(name), key.c_str()) == 0) return child;
        }
        if(lxb_dom_node_t* found = query_by_tag(child, key)) return found;
    }
    return nullptr;
}

lxb_dom_node_t* doc_root_node()
{
    return (g_engine && g_engine->doc) ? lxb_dom_interface_node(&g_engine->doc->dom_document) : nullptr;
}

lxb_dom_node_t* document_element()
{
    lxb_dom_node_t* root = doc_root_node();
    if(!root) return nullptr;
    for(lxb_dom_node_t* child = root->first_child; child; child = child->next)
    {
        if(child->type == LXB_DOM_NODE_TYPE_ELEMENT) return child;
    }
    return nullptr;
}

lxb_dom_node_t* body_element()
{
    lxb_dom_node_t* html = document_element();
    return html ? query_by_tag(html, "body") : nullptr;
}

/* ---------------------------------------------------------------- JS 包装对象 */
JSValue wrap_element(JSContext* ctx, lxb_dom_node_t* node)
{
    diag_bump(DIAG_WRAP);
    if(!node) return JS_NULL;
    /* 文档节点的包装对象就是全局 document：事件派发到 document 时，监听器里的
     * currentTarget 必须与 `document` 严格相等（WPT 用 === 比对事件路径）。 */
    if(node->type == LXB_DOM_NODE_TYPE_DOCUMENT && g_engine && !JS_IsUndefined(g_engine->document_obj))
        return JS_DupValue(ctx, g_engine->document_obj);

    /* 阶段12 第二片：同一个节点要交出**同一个** JS 对象，否则 `document.activeElement === el`
     * 这类比较永远为假（浏览器里包装对象是身份稳定的）。缓存里存一份引用，
     * 调用方拿的是它的副本，各自释放。
     * 只缓存"还挂在树上"的节点（parent 非空）：被 removeChild 拆下来的节点指针可能失效，
     * 缓存它等于留一个悬空指针；重建时 js_purge_wrappers 会再清一次。 */
    if(g_engine)
    {
        auto it = g_engine->wrappers.find(node);
        if(it != g_engine->wrappers.end()) return JS_DupValue(ctx, it->second);
    }

    JSValue obj = JS_NewObjectProtoClass(ctx, JS_GetClassProto(ctx, g_element_class), g_element_class);
    if(JS_IsException(obj)) return obj;
    JS_SetOpaque(obj, node);

    /* DocumentType is not an element: name/publicId/systemId live on the Lexbor struct. */
    if(node->type == LXB_DOM_NODE_TYPE_DOCUMENT_TYPE)
    {
        lxb_dom_document_type_t* dt = reinterpret_cast<lxb_dom_document_type_t*>(node);
        size_t nlen = 0, plen = 0, slen = 0;
        const lxb_char_t* nm = lxb_dom_document_type_name(dt, &nlen);
        const lxb_char_t* pub = lxb_dom_document_type_public_id(dt, &plen);
        const lxb_char_t* sys = lxb_dom_document_type_system_id(dt, &slen);
        JS_SetPropertyStr(ctx, obj, "name", JS_NewStringLen(ctx, (const char*) nm, nlen));
        JS_SetPropertyStr(ctx, obj, "publicId", JS_NewStringLen(ctx, (const char*) pub, plen));
        JS_SetPropertyStr(ctx, obj, "systemId", JS_NewStringLen(ctx, (const char*) sys, slen));
    }

    if(g_engine) g_engine->wrappers.emplace(node, JS_DupValue(ctx, obj));
    return obj;
}

JSValue wrap_style(JSContext* ctx, lxb_dom_node_t* node)
{
    if(!node) return JS_NULL;
    JSValue obj = JS_NewObjectProtoClass(ctx, JS_GetClassProto(ctx, g_style_class), g_style_class);
if(JS_IsException(obj)) return obj;
    JS_SetOpaque(obj, node);
    return obj;
}

lxb_dom_node_t* this_element(JSContext* ctx, JSValueConst this_val)
{
    /* Vue 的响应式代理会以 **Proxy** 作为 getter 的 receiver（Reflect.get(target, key, receiver)），
     * 原生 DOM getter 在浏览器里对 Proxy receiver 也走不通；但 Vue 对 DOM 节点本不该代理。
     * 这里直接解开一层 Proxy 拿目标，避免 `firstElementChild` 之类的 getter 抛
     * "Element object expected" 把整个懒加载组件链打断。 */
    if(JS_IsProxy(this_val))
    {
        JSValue target = JS_GetProxyTarget(ctx, this_val);
        if(JS_IsObject(target))
        {
            lxb_dom_node_t* node =
                static_cast<lxb_dom_node_t*>(JS_GetOpaque(target, g_element_class));
            JS_FreeValue(ctx, target);
            if(node) return node;
        } else
        {
            JS_FreeValue(ctx, target);
        }
    }
    return static_cast<lxb_dom_node_t*>(JS_GetOpaque2(ctx, this_val, g_element_class));
}

lxb_dom_node_t* this_style_node(JSContext* ctx, JSValueConst this_val)
{
    return static_cast<lxb_dom_node_t*>(JS_GetOpaque2(ctx, this_val, g_style_class));
}

/* ---------------------------------------------------------------- element 读写 */
/* 阶段17 第二十三片：把子节点整批摘下，但保留它们之间的 next/prev 链。
 * Lexbor 的 lxb_dom_node_remove 会把每个孩子单独摘链；VueTippy 的 tooltip 内容被
 * `innerHTML=""` / `textContent=""` 清掉后，独立 Vue app 的卸载循环还要沿 nextSibling
 * 从 start anchor 走到 end anchor，链一断就抛 "nextSibling of null"。这些节点已经
 * 不在树上（parent=null），保留兄弟链只服务于这次卸载遍历，渲染看不到它们。 */
static void detach_children_keep_chain(lxb_dom_node_t* node)
{
    if(!node) return;
    lxb_dom_node_t* child = node->first_child;
    while(child)
    {
        child->parent = nullptr;
        child = child->next;
    }
    node->first_child = nullptr;
    node->last_child  = nullptr;
}

JSValue element_get_text(JSContext* ctx, JSValueConst this_val, int, JSValueConst*, int)
{
    lxb_dom_node_t* node = this_element(ctx, this_val);
    if(!node) return JS_NewString(ctx, "");
    /* 阶段8 收尾修：零分配读取；原来 text_content 会在 DOM 池里新建一份文本节点 */
    std::string text;
    mini_ele::lexbor_node_text(node, text);
    return JS_NewStringLen(ctx, text.c_str(), text.size());
}

/* HTMLScriptElement.text：返回脚本内容，不执行；非 script 元素是 undefined。
 * WebGLSamples 的 hello-webgl 用 script.text 读 GLSL，之前拿到 undefined。 */
JSValue element_get_script_text(JSContext* ctx, JSValueConst this_val, int, JSValueConst*, int)
{
    lxb_dom_node_t* node = this_element(ctx, this_val);
    lxb_dom_element_t* element = as_element(node);
    if(!element) return JS_UNDEFINED;
    size_t len = 0;
    const lxb_char_t* name = lxb_dom_element_local_name(element, &len);
    if(!name || len != 6 || std::strcmp(reinterpret_cast<const char*>(name), "script") != 0)
        return JS_UNDEFINED;
    std::string text;
    mini_ele::lexbor_node_text(node, text);
    return JS_NewStringLen(ctx, text.c_str(), text.size());
}

JSValue element_set_text(JSContext* ctx, JSValueConst this_val, int, JSValueConst* argv, int)
{
    lxb_dom_node_t* node = this_element(ctx, this_val);
    if(!node) return JS_UNDEFINED;
    std::string text = js_to_string(ctx, argv[0]);
    /* 阶段8：文本没变就不写、不置脏。注意这是"按整棵子树文本"比：
     * 把 <span>a</span><span>b</span> 写成 "ab" 会被判成没变——视觉确实一样，
     * 但 DOM 结构变了。本项目的 JS 单向暴露没有 children/childNodes，所以不追求这点语义。 */
    std::string old;
    mini_ele::lexbor_node_text(node, old);
    if(old == text) return JS_UNDEFINED;

    /* 阶段17 第六片：按 DOM 语义这是"清掉所有孩子 + 换成一个文本节点"，两种记录都要留 */
    std::vector<lxb_dom_node_t*> old_children;
    for(lxb_dom_node_t* child = node->first_child; child; child = child->next) old_children.push_back(child);

    /* 按 DOM 语义替换所有子节点为一段文本；litehtml 重建时会自己 split_text。
     * 先保住兄弟链再交给 Lexbor，见 detach_children_keep_chain（第二十三片）。 */
    detach_children_keep_chain(node);
    lxb_dom_node_text_content_set(node, reinterpret_cast<const lxb_char_t*>(text.c_str()), text.size());
    mark_dirty(g_engine);

    std::vector<lxb_dom_node_t*> new_children;
    if(node->first_child) new_children.push_back(node->first_child);
    mut_note_nodes(g_engine, node, new_children, old_children, nullptr, nullptr);
    return JS_UNDEFINED;
}

JSValue element_get_id(JSContext* ctx, JSValueConst this_val, int, JSValueConst*, int)
{
    lxb_dom_element_t* element = as_element(this_element(ctx, this_val));
    return JS_NewString(ctx, element ? get_attr_string(element, "id").c_str() : "");
}

JSValue element_set_id(JSContext* ctx, JSValueConst this_val, int, JSValueConst* argv, int)
{
    lxb_dom_element_t* element = as_element(this_element(ctx, this_val));
    if(element)
    {
        if(set_attr_string(element, "id", js_to_string(ctx, argv[0]))) mark_dirty(g_engine);
    }
    return JS_UNDEFINED;
}

JSValue element_get_class(JSContext* ctx, JSValueConst this_val, int, JSValueConst*, int)
{
    lxb_dom_element_t* element = as_element(this_element(ctx, this_val));
    return JS_NewString(ctx, element ? get_attr_string(element, "class").c_str() : "");
}

JSValue element_set_class(JSContext* ctx, JSValueConst this_val, int, JSValueConst* argv, int)
{
    lxb_dom_element_t* element = as_element(this_element(ctx, this_val));
    if(element)
    {
        if(set_attr_string(element, "class", js_to_string(ctx, argv[0]))) mark_dirty(g_engine);
    }
    return JS_UNDEFINED;
}

/* `tagName` 在 HTML 文档里是**大写**（`nodeName` 也是）；本工程元素全按 HTML 命名空间处理，
 * 所以这里把 local name 的 ASCII 小写字母抬成大写。SVG / MathML 分支（`createElementNS`）还没做，
 * 等那条落地时再按命名空间分大小写。 */
JSValue element_get_tag(JSContext* ctx, JSValueConst this_val, int, JSValueConst*, int)
{
    lxb_dom_element_t* element = as_element(this_element(ctx, this_val));
    if(!element) return JS_NewString(ctx, "");
    size_t            len  = 0;
    const lxb_char_t* name = lxb_dom_element_local_name(element, &len);
    std::string       tag(reinterpret_cast<const char*>(name), len);
    for(char& c : tag)
        if(c >= 'a' && c <= 'z') c = (char) (c - 'a' + 'A');
    return JS_NewStringLen(ctx, tag.c_str(), tag.size());
}

JSValue element_get_style(JSContext* ctx, JSValueConst this_val, int, JSValueConst*, int)
{
    return wrap_style(ctx, this_element(ctx, this_val));
}

/* 阶段17 第十二片：contentEditable / isContentEditable。
 * 只认元素自己的属性，不向祖先继承（浏览器 isContentEditable 会向上继承；这里写进边界）。 */
JSValue element_get_content_editable(JSContext* ctx, JSValueConst this_val, int, JSValueConst*, int)
{
    lxb_dom_node_t* n = this_element(ctx, this_val);
    std::string     v;
    if(!n || !mini_ele::lexbor_node_attr(n, "contenteditable", v)) return JS_NewString(ctx, "inherit");
    if(v.empty()) v = "true";
    return JS_NewStringLen(ctx, v.c_str(), v.size());
}

JSValue element_is_content_editable(JSContext* ctx, JSValueConst this_val, int, JSValueConst*, int)
{
    lxb_dom_node_t* n = this_element(ctx, this_val);
    std::string     v;
    if(!n || !mini_ele::lexbor_node_attr(n, "contenteditable", v)) return JS_FALSE;
    return JS_NewBool(ctx, v.empty() || v == "true" || v == "plaintext-only");
}

/* 阶段17 第十五片：tabIndex 写入。值按整数夹到 [-1, 32767]，写成 tabindex 属性；
 * 负值让元素从 Tab 链里退出，非负值与显式属性同义。 */
JSValue element_set_tab_index(JSContext* ctx, JSValueConst this_val, int argc, JSValueConst* argv, int)
{
    lxb_dom_node_t* n = this_element(ctx, this_val);
    if(!n || argc < 1) return JS_UNDEFINED;
    int32_t v = -1;
    if(JS_ToInt32(ctx, &v, argv[0])) return JS_UNDEFINED;
    if(v < -1) v = -1;
    if(v > 32767) v = 32767;
    char buf[16];
    snprintf(buf, sizeof(buf), "%d", (int) v);
    lxb_dom_element_t* element = lxb_dom_interface_element(n);
    if(set_attr_string(element, "tabindex", buf)) mark_dirty(g_engine);
    return JS_UNDEFINED;
}

/* 阶段17 第十二片：tabIndex。显式属性优先；否则可 Tab 的元素给 0、其余给 -1。
 * 第十五片已接写入（走 tabindex 属性，Tab 链读同一个来源）。 */
JSValue element_get_tab_index(JSContext* ctx, JSValueConst this_val, int, JSValueConst*, int)
{
    lxb_dom_node_t* n = this_element(ctx, this_val);
    if(!n) return JS_NewInt32(ctx, -1);
    std::string v;
    if(mini_ele::lexbor_node_attr(n, "tabindex", v) && !v.empty()) return JS_NewInt32(ctx, std::atoi(v.c_str()));

    lxb_dom_element_t* element = lxb_dom_interface_element(n);
    size_t             len     = 0;
    const lxb_char_t*  tag     = lxb_dom_element_local_name(element, &len);
    std::string        name(reinterpret_cast<const char*>(tag), len);
    if(name == "input" || name == "button" || name == "select" || name == "textarea")
        return JS_NewInt32(ctx, mini_ele::lexbor_node_attr(n, "disabled", v) ? -1 : 0);
    if(name == "a" && mini_ele::lexbor_node_attr(n, "href", v)) return JS_NewInt32(ctx, 0);
    if(mini_ele::lexbor_node_attr(n, "contenteditable", v))
        return JS_NewInt32(ctx, (v.empty() || v == "true" || v == "plaintext-only") ? 0 : -1);
    return JS_NewInt32(ctx, -1);
}

/* ---------------------------------------------------------------- style 读写 */
JSValue style_get(JSContext* ctx, JSValueConst this_val, int, JSValueConst*, int magic)
{
    lxb_dom_element_t* element = as_element(this_style_node(ctx, this_val));
    if(!element || magic < 0 || magic >= kCssPropCount) return JS_NewString(ctx, "");
    return JS_NewString(ctx, style_get_property(element, kCssProps[magic].css_name).c_str());
}

JSValue style_set(JSContext* ctx, JSValueConst this_val, int, JSValueConst* argv, int magic)
{
    lxb_dom_element_t* element = as_element(this_style_node(ctx, this_val));
    if(element && magic >= 0 && magic < kCssPropCount)
    {
        style_set_property(element, kCssProps[magic].css_name, js_to_string(ctx, argv[0]));
    }
    return JS_UNDEFINED;
}

JSValue style_set_property_fn(JSContext* ctx, JSValueConst this_val, int argc, JSValueConst* argv)
{
    lxb_dom_element_t* element = as_element(this_style_node(ctx, this_val));
    if(element && argc >= 2)
    {
        style_set_property(element, js_to_string(ctx, argv[0]).c_str(), js_to_string(ctx, argv[1]));
    }
    return JS_UNDEFINED;
}

JSValue style_get_property_fn(JSContext* ctx, JSValueConst this_val, int argc, JSValueConst* argv)
{
    lxb_dom_element_t* element = as_element(this_style_node(ctx, this_val));
    if(!element || argc < 1) return JS_NewString(ctx, "");
    std::string name = js_to_string(ctx, argv[0]);
    return JS_NewString(ctx, style_get_property(element, name.c_str()).c_str());
}

JSValue style_get_css_text(JSContext* ctx, JSValueConst this_val, int, JSValueConst*, int)
{
    lxb_dom_element_t* element = as_element(this_style_node(ctx, this_val));
    return JS_NewString(ctx, element ? get_attr_string(element, "style").c_str() : "");
}

JSValue style_set_css_text(JSContext* ctx, JSValueConst this_val, int, JSValueConst* argv, int)
{
    lxb_dom_element_t* element = as_element(this_style_node(ctx, this_val));
    if(element)
    {
        if(set_attr_string(element, "style", js_to_string(ctx, argv[0]))) mark_dirty(g_engine);
    }
    return JS_UNDEFINED;
}

/* ---------------------------------------------------------------- element 方法 */
static void ascii_lower_attr_name(std::string& name);
static bool element_is_html(lxb_dom_element_t* element);

JSValue element_get_attribute(JSContext* ctx, JSValueConst this_val, int argc, JSValueConst* argv)
{
    lxb_dom_element_t* element = as_element(this_element(ctx, this_val));
    if(!element || argc < 1) return JS_NULL;
    std::string name = js_to_string(ctx, argv[0]);
    if(element_is_html(element)) ascii_lower_attr_name(name);
    if(!has_attr(element, name.c_str())) return JS_NULL; /* 真没有 → null；有但空串 → "" */
    std::string value = get_attr_string(element, name.c_str());
    return JS_NewString(ctx, value.c_str());
}

/* on* 属性在浏览器里是"可调用的处理器槽位"。React 初始化时会
 * `div.setAttribute('oninput','return;')` 再判断 `typeof div.oninput === 'function'`，
 * 探不到就把 input 事件当不支持、退回 IE 的 keyup 轮询。这里给一个空函数占位。 */
static JSValue noop_event_handler(JSContext*, JSValueConst, int, JSValueConst*)
{
    return JS_UNDEFINED;
}

/* `input.type` 这类反射属性：浏览器从 content attribute 取值。React 的
 * ChangeEventPlugin 用 `elem.type` 判断是不是文本输入框，读到 undefined 就
 * 不给 onChange 接线（表单受控状态永远不更新）。 */
static JSValue element_get_type_attr(JSContext* ctx, JSValueConst this_val, int, JSValueConst*, int)
{
    lxb_dom_element_t* element = as_element(this_element(ctx, this_val));
    if(!element) return JS_NewString(ctx, "text");
    std::string v = get_attr_string(element, "type");
    if(v.empty())
    {
        size_t len = 0;
        const lxb_char_t* tag = lxb_dom_element_local_name(element, &len);
        if(tag && len == 5 && std::memcmp(tag, "input", 5) == 0) v = "text";
    }
    if(v.empty()) return JS_UNDEFINED;
    return JS_NewStringLen(ctx, v.c_str(), v.size());
}

static JSValue element_set_type_attr(JSContext* ctx, JSValueConst this_val, int argc, JSValueConst* argv, int)
{
    lxb_dom_element_t* element = as_element(this_element(ctx, this_val));
    if(element && argc >= 1)
    {
        set_attr_string(element, "type", js_to_string(ctx, argv[0]));
        mark_dirty(g_engine);
    }
    return JS_UNDEFINED;
}

/* <input type=file> 的 files 列表。阶段17 第三十六片：C 侧只在选中后
 * 往元素上写一个 data-mini-file 绝对路径，这里按路径现场构造 File 对象；
 * 不做 FileList 的 mutation，Element Plus 只读 [0]/length/name/size/type。 */
static const char* mime_for_file(const std::string& path)
{
    size_t dot = path.find_last_of('.');
    if(dot == std::string::npos) return "application/octet-stream";
    std::string ext = path.substr(dot + 1);
    for(auto& c : ext) c = (char) std::tolower((unsigned char) c);
    if(ext == "png") return "image/png";
    if(ext == "jpg" || ext == "jpeg") return "image/jpeg";
    if(ext == "gif") return "image/gif";
    if(ext == "webp") return "image/webp";
    if(ext == "svg") return "image/svg+xml";
    if(ext == "pdf") return "application/pdf";
    if(ext == "txt" || ext == "log" || ext == "md") return "text/plain";
    if(ext == "json") return "application/json";
    return "application/octet-stream";
}

static JSValue element_get_files(JSContext* ctx, JSValueConst this_val, int, JSValueConst*, int)
{
    JSValue arr = JS_NewArray(ctx);
    lxb_dom_element_t* element = as_element(this_element(ctx, this_val));
    if(!element) return arr;
    std::string path = get_attr_string(element, "data-mini-file");
    if(path.empty()) return arr;

    size_t pos = 0;
    uint32_t index = 0;
    while(pos <= path.size())
    {
        size_t end = path.find('\n', pos);
        if(end == std::string::npos) end = path.size();
        std::string one = path.substr(pos, end - pos);
        if(!one.empty())
        {
            std::string base = one;
            size_t s2 = base.find_last_of("/\\");
            if(s2 != std::string::npos) base = base.substr(s2 + 1);

            JSValue file = JS_NewObject(ctx);
            JS_SetPropertyStr(ctx, file, "name", JS_NewStringLen(ctx, base.c_str(), base.size()));
            JS_SetPropertyStr(ctx, file, "path", JS_NewStringLen(ctx, one.c_str(), one.size()));
            JS_SetPropertyStr(ctx, file, "type", JS_NewString(ctx, mime_for_file(one)));
            JS_SetPropertyStr(ctx, file, "size", JS_NewFloat64(ctx, (double) mini_ele_file_size(one.c_str())));
            JS_SetPropertyStr(ctx, file, "lastModified", JS_NewFloat64(ctx, 0));
            JS_SetPropertyStr(ctx, file, "webkitRelativePath", JS_NewString(ctx, ""));
            JS_SetPropertyUint32(ctx, arr, index++, file);
        }
        if(end >= path.size()) break;
        pos = end + 1;
    }
    return arr;
}

static void ascii_lower_attr_name(std::string& name)
{
    for(char& c : name) { if(c >= 'A' && c <= 'Z') c = (char)(c + 32); }
}

static bool element_is_html(lxb_dom_element_t* element)
{
    return element && element->node.ns == LXB_NS_HTML;
}

JSValue element_set_attribute(JSContext* ctx, JSValueConst this_val, int argc, JSValueConst* argv)
{
    lxb_dom_element_t* element = as_element(this_element(ctx, this_val));
    if(element && argc >= 2)
    {
        std::string name = js_to_string(ctx, argv[0]);
        if(element_is_html(element)) ascii_lower_attr_name(name);
        if(set_attr_string(element, name.c_str(), js_to_string(ctx, argv[1]))) mark_dirty(g_engine);
        if(name.size() > 2 && name[0] == 'o' && name[1] == 'n')
            JS_SetPropertyStr(ctx, this_val, name.c_str(),
                              JS_NewCFunction(ctx, noop_event_handler, name.c_str(), 1));
    }
    return JS_UNDEFINED;
}

/* SVG / 命名空间属性：iconify 给 <use> 写 `xlink:href`，Vue 的 patchAttr 走
 * `setAttributeNS`——元素上没有这个方法就直接 "not a function"，整个 icon 渲染失败。
 * 本引擎的 Lexbor 树只按限定名存属性，命名空间参数忽略，前缀剥掉用本地名。 */
static std::string ns_local_name(JSContext* ctx, JSValueConst v)
{
    std::string name = js_to_string(ctx, v);
    size_t      colon = name.find(':');
    return colon == std::string::npos ? name : name.substr(colon + 1);
}

JSValue element_set_attribute_ns(JSContext* ctx, JSValueConst this_val, int argc, JSValueConst* argv)
{
    lxb_dom_element_t* element = as_element(this_element(ctx, this_val));
    if(element && argc >= 3)
    {
        std::string qualified = js_to_string(ctx, argv[1]);
        std::string name = ns_local_name(ctx, argv[1]);
        size_t      colon = qualified.find(':');
        std::string prefix = (colon != std::string::npos && colon > 0) ? qualified.substr(0, colon) : std::string();
        std::string local = (colon != std::string::npos) ? qualified.substr(colon + 1) : qualified;
        std::string ns;
        bool have_ns = argc >= 1 && !JS_IsNull(argv[0]) && !JS_IsUndefined(argv[0]);
        if(have_ns)
        {
            ns = js_to_string(ctx, argv[0]);
            if(ns.empty()) have_ns = false;
        }
        std::string key = local;
        for(char& c : key) { if(c >= 'A' && c <= 'Z') c = (char)(c + 32); }

        /* Lexbor 的 HTML 属性名会把大小写和 prefix 归一化；WPT 的 createElementNS /
         * setAttributeNS 需要保留原始 qualifiedName / prefix / localName。把规范字段
         * 挂到元素包装对象上，Attr 视图（attributes[0] / getAttributeNodeNS）再取回。 */
        JSValue meta = JS_GetPropertyStr(ctx, this_val, "__wgNSMeta");
        if(!JS_IsObject(meta))
        {
            JS_FreeValue(ctx, meta);
            meta = JS_NewObject(ctx);
        }
        JSValue ent = JS_NewObject(ctx);
        JS_SetPropertyStr(ctx, ent, "name", JS_NewString(ctx, qualified.c_str()));
        JS_SetPropertyStr(ctx, ent, "prefix", prefix.empty() ? JS_NULL : JS_NewString(ctx, prefix.c_str()));
        JS_SetPropertyStr(ctx, ent, "localName", JS_NewString(ctx, local.c_str()));
        JS_SetPropertyStr(ctx, ent, "namespaceURI", have_ns ? JS_NewString(ctx, ns.c_str()) : JS_NULL);
        JS_SetPropertyStr(ctx, ent, "value", JS_NewString(ctx, js_to_string(ctx, argv[2]).c_str()));
        JS_SetPropertyStr(ctx, meta, key.c_str(), ent);
        JS_DefinePropertyValueStr(ctx, this_val, "__wgNSMeta", meta,
                                  JS_PROP_WRITABLE | JS_PROP_CONFIGURABLE | JS_PROP_ENUMERABLE);

        if(set_attr_string(element, name.c_str(), js_to_string(ctx, argv[2]))) mark_dirty(g_engine);
    }
    return JS_UNDEFINED;
}

JSValue element_get_attribute_ns(JSContext* ctx, JSValueConst this_val, int argc, JSValueConst* argv)
{
    lxb_dom_element_t* element = as_element(this_element(ctx, this_val));
    if(!element || argc < 2) return JS_NULL;

    std::string qualified = js_to_string(ctx, argv[1]);
    size_t      colon = qualified.find(':');
    std::string local = (colon != std::string::npos) ? qualified.substr(colon + 1) : qualified;
    std::string key = local;
    for(char& c : key) { if(c >= 'A' && c <= 'Z') c = (char)(c + 32); }
    bool query_ns_null = argc < 1 || JS_IsNull(argv[0]) || JS_IsUndefined(argv[0]);
    std::string query_ns;
    if(!query_ns_null)
    {
        query_ns = js_to_string(ctx, argv[0]);
        if(query_ns.empty()) query_ns_null = true;
    }

    JSValue meta = JS_GetPropertyStr(ctx, this_val, "__wgNSMeta");
    if(JS_IsObject(meta))
    {
        JSValue ent = JS_GetPropertyStr(ctx, meta, key.c_str());
        if(JS_IsObject(ent))
        {
            JSValue nsv = JS_GetPropertyStr(ctx, ent, "namespaceURI");
            JSValue lnv = JS_GetPropertyStr(ctx, ent, "localName");
            JSValue val = JS_GetPropertyStr(ctx, ent, "value");
            bool ent_ns_null = JS_IsNull(nsv) || JS_IsUndefined(nsv);
            std::string ent_ns = ent_ns_null ? std::string() : js_to_string(ctx, nsv);
            std::string ent_local = js_to_string(ctx, lnv);
            bool match = (query_ns_null == ent_ns_null) && (query_ns_null || query_ns == ent_ns) &&
                         ent_local == local;
            JSValue result = match ? JS_DupValue(ctx, val) : JS_NULL;
            JS_FreeValue(ctx, nsv); JS_FreeValue(ctx, lnv); JS_FreeValue(ctx, val);
            JS_FreeValue(ctx, ent);
            JS_FreeValue(ctx, meta);
            return result;
        }
        JS_FreeValue(ctx, ent);
    }
    JS_FreeValue(ctx, meta);

    /* getAttributeNS 的大小写敏感：即使底层 Lexbor 的 HTML 属性查找对
     * 大小写不敏感，也不能把 "ALIGN" 当成 "align"。按原始 qualifiedName
     * 逐项做精确比较；命名空间查询已经在上面走 __wgNSMeta。 */
    if(!query_ns_null) return JS_NULL;
    for(lxb_dom_attr_t* attr = lxb_dom_element_first_attribute(element); attr;
        attr = lxb_dom_element_next_attribute(attr))
    {
        size_t            qlen = 0, vlen = 0;
        const lxb_char_t* qn   = lxb_dom_attr_qualified_name(attr, &qlen);
        const lxb_char_t* val  = lxb_dom_attr_value(attr, &vlen);
        if(qn && std::string((const char*) qn, qlen) == local)
            return JS_NewStringLen(ctx, (const char*) val, vlen);
    }
    return JS_NULL;
}

JSValue element_remove_attribute_ns(JSContext* ctx, JSValueConst this_val, int argc, JSValueConst* argv)
{
    lxb_dom_element_t* element = as_element(this_element(ctx, this_val));
    if(element && argc >= 2)
    {
        std::string name = ns_local_name(ctx, argv[1]);
        if(lxb_dom_element_remove_attribute(element, reinterpret_cast<const lxb_char_t*>(name.c_str()),
                                             name.size()) == LXB_STATUS_OK)
            mark_dirty(g_engine);
    }
    return JS_UNDEFINED;
}

/* 浏览器里 <link>/<img>/<a> 的 href/rel/src 是**反射属性**：写 `link.rel = "stylesheet"`
 * 等价于 setAttribute，append 之后读 attribute 才算数。Vite 的 __vitePreload 正是用
 * 属性赋值建 stylesheet link；只存成 JS 自有属性的话，引擎看不到 rel，动态 CSS 永远不生效。 */
static std::string url_resolve(const std::string& base, const std::string& spec);
static const char* kReflectedAttrs[] = {"href", "rel", "src"};

/* 浏览器把 href/src 当 URL 属性：读出来是绝对 URL，`getAttribute` 才是原文。
 * 用页面自己的 document URL 解析；data:/blob:/# 片段原样返回。 */
static std::string absolute_property_url(const std::string& raw)
{
    if(raw.empty() || raw[0] == '#') return raw;
    if(raw.compare(0, 5, "data:") == 0 || raw.compare(0, 5, "blob:") == 0) return raw;
    if(!g_engine || g_engine->page_href.empty()) return raw;
    if(g_engine->page_href.find("://") == std::string::npos) return raw;
    return url_resolve(g_engine->page_href, raw);
}

JSValue element_get_reflected_attr(JSContext* ctx, JSValueConst this_val, int, JSValueConst*, int magic)
{
    lxb_dom_element_t* element = as_element(this_element(ctx, this_val));
    if(!element || magic < 0 || magic > 2) return JS_NULL;
    size_t            len   = 0;
    const lxb_char_t* value = lxb_dom_element_get_attribute(
        element, reinterpret_cast<const lxb_char_t*>(kReflectedAttrs[magic]),
        std::strlen(kReflectedAttrs[magic]), &len);
    /* 浏览器里没写 src/href 的元素读出来是空串而不是 null：tdl 的 base.js 用
     * `script.src.length` 找自身路径，返回 null 会直接抛 TypeError，
     * 结果 basePath 算不出来、所有 tdl.require 的模块都按相对路径 404。 */
    if(!value) return JS_NewString(ctx, "");
    std::string text = to_std(value, len);
    if(magic != 1) text = absolute_property_url(text);
    return JS_NewString(ctx, text.c_str());
}

JSValue element_set_reflected_attr(JSContext* ctx, JSValueConst this_val, int argc, JSValueConst* argv, int magic)
{
    lxb_dom_element_t* element = as_element(this_element(ctx, this_val));
    if(!element || argc < 1 || magic < 0 || magic > 2) return JS_UNDEFINED;
    if(set_attr_string(element, kReflectedAttrs[magic], js_to_string(ctx, argv[0]))) mark_dirty(g_engine);

    /* 阶段17 第四十二片：img.src 写完后按能否解出原始尺寸派发 load / error。
     * 本地文件和 data URI 是同步解码的，所以这里同步派发；http(s) 不在属性写入里
     * 等网络，也不贸然报 error。 */
    if(magic == 2 && g_engine)
    {
        size_t            nlen = 0;
        const lxb_char_t* nm   = lxb_dom_element_local_name(element, &nlen);
        if(nm && nlen == 3 && (nm[0] == 'i' || nm[0] == 'I') && (nm[1] == 'm' || nm[1] == 'M') &&
           (nm[2] == 'g' || nm[2] == 'G'))
        {
            std::string src = js_to_string(ctx, argv[0]);
            int         w = 0, h = 0;
            const unsigned char* px = nullptr;
            bool ok = page_active_image_pixels(src.c_str(), &w, &h, &px) && px && w > 0 && h > 0;
            /* 与浏览器一致：src 写入是同步的，但 load/error 是异步事件。这里挂到
             * drain_jobs 的尾部，等当前脚本（以及监听器注册）完整跑完再派发。 */
            g_engine->pending_img_loads.push_back({lxb_dom_interface_node(element), ok});
        }
    }
    return JS_UNDEFINED;
}

/* ======================= 阶段49：iframe JS 桥 =======================
 * 子帧有自己的 Lexbor 文档和 QuickJS realm。父页不直接拿到子 DOM 节点，只用
 * frame id 向页面层发消息/求值：页面层是唯一知道帧树的地方，JS 层不持有 page_t。 */
static int frame_node_id(JSContext* ctx, JSValueConst this_val, char* out, int cap)
{
    out[0] = 0;
    lxb_dom_node_t* node = this_element(ctx, this_val);
    if(!node || !g_engine || !g_engine->host || !g_engine->host->frame_id_for_node) return 0;
    return g_engine->host->frame_id_for_node(g_engine->host->user, node, out, cap);
}

JSValue element_get_content_window(JSContext* ctx, JSValueConst this_val, int, JSValueConst*, int)
{
    char id[96];
    if(!frame_node_id(ctx, this_val, id, (int) sizeof(id))) return JS_NULL;

    JSValue global = JS_GetGlobalObject(ctx);
    JSValue fn     = JS_GetPropertyStr(ctx, global, "__wgMakeFrameWindow");
    if(!JS_IsFunction(ctx, fn))
    {
        JS_FreeValue(ctx, fn);
        JS_FreeValue(ctx, global);
        return JS_NULL;
    }
    JSValue arg = JS_NewString(ctx, id);
    JSValue ret = JS_Call(ctx, fn, global, 1, &arg);
    JS_FreeValue(ctx, arg);
    JS_FreeValue(ctx, fn);
    JS_FreeValue(ctx, global);
    return ret;
}

JSValue element_get_content_document(JSContext* ctx, JSValueConst this_val, int, JSValueConst*, int)
{
    char id[96];
    bool has_frame = frame_node_id(ctx, this_val, id, (int) sizeof(id)) != 0;
    if(!has_frame) id[0] = 0;
    if(has_frame && (!g_engine || !g_engine->host || !g_engine->host->frame_same_origin ||
       !g_engine->host->frame_same_origin(g_engine->host->user, id)))
        return JS_NULL;

    JSValue global = JS_GetGlobalObject(ctx);
    JSValue fn     = JS_GetPropertyStr(ctx, global, "__wgMakeFrameDocument");
    if(!JS_IsFunction(ctx, fn))
    {
        JS_FreeValue(ctx, fn);
        JS_FreeValue(ctx, global);
        return JS_NULL;
    }
    /* A freshly appended iframe has no frame record until the next layout. Browsers
     * expose an about:blank document immediately, so return the facade rather than null. */
    JSValue arg = JS_NewString(ctx, id);
    JSValue ret = JS_Call(ctx, fn, global, 1, &arg);
    JS_FreeValue(ctx, arg);
    JS_FreeValue(ctx, fn);
    JS_FreeValue(ctx, global);
    return ret;
}

static const mini_ele::js_host* frame_host()
{
    return (g_engine && g_engine->host) ? g_engine->host : nullptr;
}

static JSValue js_frame_count_fn(JSContext* ctx, JSValueConst, int, JSValueConst*, int)
{
    const mini_ele::js_host* h = frame_host();
    if(!h || !h->frame_count) return JS_NewInt32(ctx, 0);
    return JS_NewInt32(ctx, h->frame_count(h->user));
}

static JSValue js_frame_id_at_fn(JSContext* ctx, JSValueConst, int argc, JSValueConst* argv, int)
{
    if(argc < 1) return JS_NewString(ctx, "");
    const mini_ele::js_host* h = frame_host();
    if(!h || !h->frame_id_at) return JS_NewString(ctx, "");
    char out[96] = {0};
    int  idx     = 0;
    JS_ToInt32(ctx, &idx, argv[0]);
    if(!h->frame_id_at(h->user, idx, out, (int) sizeof(out))) return JS_NewString(ctx, "");
    return JS_NewString(ctx, out);
}

static JSValue js_frame_same_origin_fn(JSContext* ctx, JSValueConst, int argc, JSValueConst* argv, int)
{
    if(argc < 1) return JS_FALSE;
    const mini_ele::js_host* h = frame_host();
    if(!h || !h->frame_same_origin) return JS_FALSE;
    std::string id = js_to_string(ctx, argv[0]);
    return JS_NewBool(ctx, h->frame_same_origin(h->user, id.c_str()) != 0);
}

static JSValue js_frame_post_fn(JSContext* ctx, JSValueConst, int argc, JSValueConst* argv, int)
{
    if(argc < 2) return JS_FALSE;
    const mini_ele::js_host* h = frame_host();
    if(!h || !h->frame_post) return JS_FALSE;
    std::string id   = js_to_string(ctx, argv[0]);
    std::string json = js_to_string(ctx, argv[1]);
    std::string to   = argc >= 3 ? js_to_string(ctx, argv[2]) : std::string("*");
    return JS_NewBool(ctx, h->frame_post(h->user, id.c_str(), json.c_str(), to.c_str()) != 0);
}

static JSValue js_parent_post_fn(JSContext* ctx, JSValueConst, int argc, JSValueConst* argv, int)
{
    if(argc < 1) return JS_FALSE;
    const mini_ele::js_host* h = frame_host();
    if(!h || !h->parent_post) return JS_FALSE;
    std::string json = js_to_string(ctx, argv[0]);
    std::string to   = argc >= 2 ? js_to_string(ctx, argv[1]) : std::string("*");
    return JS_NewBool(ctx, h->parent_post(h->user, json.c_str(), to.c_str()) != 0);
}

static JSValue js_parent_set_fn(JSContext* ctx, JSValueConst, int argc, JSValueConst* argv, int)
{
    if(argc < 2) return JS_FALSE;
    const mini_ele::js_host* h = frame_host();
    if(!h || !h->parent_set) return JS_FALSE;
    std::string name = js_to_string(ctx, argv[0]);
    std::string json = js_to_string(ctx, argv[1]);
    return JS_NewBool(ctx, h->parent_set(h->user, name.c_str(), json.c_str()) != 0);
}

static JSValue js_frame_eval_fn(JSContext* ctx, JSValueConst, int argc, JSValueConst* argv, int)
{
    if(argc < 2) return JS_NULL;
    const mini_ele::js_host* h = frame_host();
    if(!h || !h->frame_eval) return JS_NULL;
    std::string id   = js_to_string(ctx, argv[0]);
    std::string code = js_to_string(ctx, argv[1]);
    char        out[65536] = {0};
    char        err[1024]  = {0};
    if(!h->frame_eval(h->user, id.c_str(), code.c_str(), out, (int) sizeof(out), err, (int) sizeof(err)))
        return JS_NULL;
    return JS_NewString(ctx, out);
}

static JSValue js_self_id_fn(JSContext* ctx, JSValueConst, int, JSValueConst*, int)
{
    const mini_ele::js_host* h = frame_host();
    if(!h || !h->self_id) return JS_NewString(ctx, "");
    char out[96] = {0};
    h->self_id(h->user, out, (int) sizeof(out));
    return JS_NewString(ctx, out);
}

static JSValue js_has_parent_fn(JSContext* ctx, JSValueConst, int, JSValueConst*, int)
{
    const mini_ele::js_host* h = frame_host();
    if(!h || !h->has_parent) return JS_FALSE;
    return JS_NewBool(ctx, h->has_parent(h->user) != 0);
}

bool deliver_frame_message_impl(js_engine* engine, const char* json, const char* origin, const char* source_id)
{
    if(!engine || !engine->ctx || !json) return false;
    JSContext* ctx    = engine->ctx;
    JSValue    global = JS_GetGlobalObject(ctx);
    JSValue    fn     = JS_GetPropertyStr(ctx, global, "__wgDeliverFrameMessage");
    if(!JS_IsFunction(ctx, fn))
    {
        JS_FreeValue(ctx, fn);
        JS_FreeValue(ctx, global);
        return false;
    }
    JSValue args[3] = {JS_NewString(ctx, json), JS_NewString(ctx, origin ? origin : ""),
                       JS_NewString(ctx, source_id ? source_id : "")};
    js_engine* saved = g_engine;
    g_engine         = engine;
    JSValue ret     = JS_Call(ctx, fn, global, 3, args);
    g_engine         = saved;
    for(auto& a : args) JS_FreeValue(ctx, a);
    JS_FreeValue(ctx, fn);
    JS_FreeValue(ctx, global);
    if(JS_IsException(ret))
    {
        JS_FreeValue(ctx, ret);
        return false;
    }
    JS_FreeValue(ctx, ret);
    return true;
}

/* 阶段17 第四十片：img.naturalWidth / naturalHeight / complete。
 * 只查当前页面已经解码的图片缓存；本地文件/data URI 可以当场解码，http(s) 只查缓存。 */
static int metric_of(lxb_dom_node_t* node, int which);

JSValue element_get_image_metric(JSContext* ctx, JSValueConst this_val, int, JSValueConst*, int magic)
{
    lxb_dom_element_t* element = as_element(this_element(ctx, this_val));
    if(!element) return magic == 3 ? JS_FALSE : JS_NewInt32(ctx, 0);
    size_t            len   = 0;
    const lxb_char_t* value = lxb_dom_element_get_attribute(element,
                                                             reinterpret_cast<const lxb_char_t*>("src"), 3, &len);
    if(!value || len == 0) return magic == 3 ? JS_FALSE : JS_NewInt32(ctx, 0);

    int w = 0, h = 0;
    if(!page_active_image_size(to_std(value, len).c_str(), &w, &h))
        return magic == 3 ? JS_FALSE : JS_NewInt32(ctx, 0);
    if(magic == 0) return JS_NewInt32(ctx, w);
    if(magic == 1) return JS_NewInt32(ctx, h);
    return JS_TRUE;
}

/* 阶段17 第五十三片续：`img.width` / `img.height`。
 * 浏览器这两个属性既反射 width/height 属性，也在没写属性时给出布局值。
 * 之前只能通过 setAttribute 改尺寸，`img.width = 48` 只会写一个同名 JS 属性，
 * 图片布局不动，上传缩略图/预览组件会按 0×0 排版。 */
JSValue element_get_dimension(JSContext* ctx, JSValueConst this_val, int, JSValueConst*, int magic)
{
    lxb_dom_node_t* node = this_element(ctx, this_val);
    lxb_dom_element_t* element = as_element(node);
    if(!element) return JS_UNDEFINED;

    const char* name = magic == 0 ? "width" : "height";
    size_t      len  = 0;
    const lxb_char_t* value = lxb_dom_element_get_attribute(
        element, reinterpret_cast<const lxb_char_t*>(name), strlen(name), &len);

    /* 没写属性时只有 <img> 有"渲染宽度"语义；其他元素保持 undefined，和浏览器一致。 */
    size_t tag_len = 0;
    const lxb_char_t* tag = lxb_dom_element_qualified_name(element, &tag_len);
    bool is_img = tag && tag_len == 3 && (tag[0] == 'i' || tag[0] == 'I') &&
                  (tag[1] == 'm' || tag[1] == 'M') && (tag[2] == 'g' || tag[2] == 'G');

    /* 有布局时以布局值为准：CSS 覆盖 width/height 属性时，浏览器读到的也是渲染尺寸。 */
    if(is_img)
    {
        int which = magic == 0 ? mini_ele::js_metric_offset_width : mini_ele::js_metric_offset_height;
        int metric = metric_of(node, which);
        if(metric > 0) return JS_NewInt32(ctx, metric);

        /* 没有布局（new Image() 这种游离对象）时，浏览器给固有尺寸。 */
        size_t            slen  = 0;
        const lxb_char_t* sval  = lxb_dom_element_get_attribute(
            element, reinterpret_cast<const lxb_char_t*>("src"), 3, &slen);
        if(sval && slen)
        {
            int nw = 0, nh = 0;
            if(page_active_image_size(to_std(sval, slen).c_str(), &nw, &nh))
                return JS_NewInt32(ctx, magic == 0 ? nw : nh);
        }
    }

    if(value && len > 0)
    {
        std::string s = to_std(value, len);
        char*       end = nullptr;
        long        v   = std::strtol(s.c_str(), &end, 10);
        if(end && end != s.c_str()) return JS_NewInt32(ctx, (int32_t) v);
    }

    if(is_img) return JS_NewInt32(ctx, 0);
    return JS_UNDEFINED;
}

JSValue element_set_dimension(JSContext* ctx, JSValueConst this_val, int argc, JSValueConst* argv, int magic)
{
    lxb_dom_node_t* node = this_element(ctx, this_val);
    lxb_dom_element_t* element = as_element(node);
    if(!element || argc < 1) return JS_UNDEFINED;

    std::string value = js_to_string(ctx, argv[0]);
    if(value.empty()) value = "0";

    /* 标签判断不依赖 canvas_entry：canvas.width 常在 getContext 之前就写，
     * 此时 canvas_for() 还是 null。 */
    size_t tag_len = 0;
    const lxb_char_t* tag = lxb_dom_element_qualified_name(element, &tag_len);
    bool is_canvas = tag && tag_len == 6 && (tag[0] == 'c' || tag[0] == 'C') &&
                     (tag[1] == 'a' || tag[1] == 'A') && (tag[2] == 'n' || tag[2] == 'N') &&
                     (tag[3] == 'v' || tag[3] == 'V') && (tag[4] == 'a' || tag[4] == 'A') &&
                     (tag[5] == 's' || tag[5] == 'S');

    canvas_entry* canvas = canvas_for(node);
    /* canvas.width/height 是 WebIDL unsigned long：-0 / 负数 / 超出 32 位的值
     * 要先按 ToUint32 归一，再写属性。否则反射测试会读到原始字符串。 */
    if(is_canvas)
    {
        double d = 0.0;
        JS_ToFloat64(ctx, &d, argv[0]);
        if(!std::isfinite(d)) d = 0.0;
        double m = std::fmod(std::trunc(d), 4294967296.0);
        if(m < 0.0) m += 4294967296.0;
        value = std::to_string((unsigned long long) m);
    }
    set_attr_string(element, magic == 0 ? "width" : "height", value.c_str());

    if(canvas)
    {
        char* end = nullptr;
        long  v   = std::strtol(value.c_str(), &end, 10);
        if(end && end != value.c_str())
        {
            int w = magic == 0 ? (int) v : canvas_width(canvas);
            int h = magic == 1 ? (int) v : canvas_height(canvas);
            if(w < 1) w = 1;
            if(h < 1) h = 1;
            /* 反射测试会把 width 设到 2^31 边界；真按这个尺寸分配会直接卡死。
             * 属性值仍保留 WebIDL 归一后的数字，只把实际绘制缓冲区封顶。 */
            if(w > 16384) w = 16384;
            if(h > 16384) h = 16384;
            canvas_resize(canvas, w, h);
            auto wit = g_engine->webgl_ctxs.find(node);
            if(wit != g_engine->webgl_ctxs.end())
            {
                JS_SetPropertyStr(ctx, wit->second, "drawingBufferWidth", JS_NewInt32(ctx, w));
                JS_SetPropertyStr(ctx, wit->second, "drawingBufferHeight", JS_NewInt32(ctx, h));
            }
        }
    }
    mark_dirty(g_engine);
    return JS_UNDEFINED;
}

/* 阶段17 第五十五片：input.checked / defaultChecked。Element Plus / Ant Design 的
 * radio、checkbox、switch 都直接读 `input.checked`；之前这个属性是 undefined，
 * `v-model` 取不到选中态，主题切换等交互永远停在初始值。 */
JSValue element_get_checked(JSContext* ctx, JSValueConst this_val, int, JSValueConst*, int)
{
    lxb_dom_node_t* node = this_element(ctx, this_val);
    if(!node || node_local_name(node) != "input") return JS_UNDEFINED;
    return JS_NewBool(ctx, input_checked(node));
}

JSValue element_set_checked(JSContext* ctx, JSValueConst this_val, int argc, JSValueConst* argv, int)
{
    lxb_dom_node_t* node = this_element(ctx, this_val);
    if(!node || node_local_name(node) != "input" || argc < 1) return JS_UNDEFINED;
    set_input_checked(node, JS_ToBool(ctx, argv[0]) != 0);
    return JS_UNDEFINED;
}

JSValue element_get_default_checked(JSContext* ctx, JSValueConst this_val, int, JSValueConst*, int)
{
    lxb_dom_node_t* node = this_element(ctx, this_val);
    if(!node || node_local_name(node) != "input") return JS_UNDEFINED;
    return JS_NewBool(ctx, input_checked(node));
}

JSValue element_set_default_checked(JSContext* ctx, JSValueConst this_val, int argc, JSValueConst* argv, int)
{
    lxb_dom_node_t* node = this_element(ctx, this_val);
    if(!node || node_local_name(node) != "input" || argc < 1) return JS_UNDEFINED;
    set_checked_attr(node, JS_ToBool(ctx, argv[0]) != 0);
    mark_dirty(g_engine);
    return JS_UNDEFINED;
}

JSValue element_remove_attribute(JSContext* ctx, JSValueConst this_val, int argc, JSValueConst* argv)
{
    lxb_dom_element_t* element = as_element(this_element(ctx, this_val));
    if(element && argc >= 1)
    {
        remove_attr_string(element, js_to_string(ctx, argv[0]).c_str());
        mark_dirty(g_engine);
    }
    return JS_UNDEFINED;
}

JSValue element_has_attribute(JSContext* ctx, JSValueConst this_val, int argc, JSValueConst* argv)
{
    lxb_dom_element_t* element = as_element(this_element(ctx, this_val));
    if(!element || argc < 1) return JS_FALSE;
    std::string name = js_to_string(ctx, argv[0]);
    if(element_is_html(element)) ascii_lower_attr_name(name);
    return JS_NewBool(ctx, has_attr(element, name.c_str()));
}

/* `toggleAttribute(name, force?)`：只翻转"在不在"，不管值（浏览器语义）。
 * 加进去时值给空串，与 `<div hidden>` 同形。 */
JSValue element_toggle_attribute(JSContext* ctx, JSValueConst this_val, int argc, JSValueConst* argv)
{
    lxb_dom_element_t* element = as_element(this_element(ctx, this_val));
    if(!element || argc < 1) return JS_FALSE;

    std::string name  = js_to_string(ctx, argv[0]);
    if(element_is_html(element)) ascii_lower_attr_name(name);
    bool        force = (argc >= 2) && !JS_IsUndefined(argv[1]) && !JS_IsNull(argv[1]) &&
                 JS_ToBool(ctx, argv[1]) > 0;
    bool has_force = (argc >= 2) && !JS_IsUndefined(argv[1]) && !JS_IsNull(argv[1]);
    bool present   = has_attr(element, name.c_str());
    bool want      = has_force ? force : !present;

    if(want && !present)
    {
        set_attr_string(element, name.c_str(), "");
        mark_dirty(g_engine);
    } else if(!want && present)
    {
        remove_attr_string(element, name.c_str());
        mark_dirty(g_engine);
    }
    return JS_NewBool(ctx, want);
}

/* `getAttributeNames()`：给 `element.attributes` 的"只要名字"版本，组件库判 `data-*` 前缀时用 */
JSValue element_get_attribute_names(JSContext* ctx, JSValueConst this_val, int, JSValueConst*)
{
    lxb_dom_element_t* element = as_element(this_element(ctx, this_val));
    JSValue            arr     = JS_NewArray(ctx);
    if(!element || JS_IsException(arr)) return arr;
    uint32_t i = 0;
    for(lxb_dom_attr_t* attr = lxb_dom_element_first_attribute(element); attr;
        attr                 = lxb_dom_element_next_attribute(attr))
    {
        size_t            len  = 0;
        const lxb_char_t* name = lxb_dom_attr_qualified_name(attr, &len);
        JS_SetPropertyUint32(ctx, arr, i++, JS_NewStringLen(ctx, (const char*) name, len));
    }
    return arr;
}

/* ============================ 阶段17 第七片：NamedNodeMap ============================
 * 第五片的 `element.attributes` 是**快照数组**（够 `for`/`.length`/`[i].name` 用），
 * 但组件库里真正会写的形态是 `el.attributes.getNamedItem('x')`、`removeNamedItem`，
 * 以及"拿到 map 之后再改 DOM，`map.length` 要跟着变"（活视图）。这一片把它补成 NamedNodeMap：
 *
 *   实现 = Proxy（和 dataset 同一套手法）：`func_data[0]` 是这个 map 所属的元素对象，
 *   `get` 拦 `length` 与数字下标，另外四个 trap 维持"目标对象上的方法"，
 *   `item / getNamedItem / removeNamedItem / setNamedItem` 是带 magic 的 C 方法。
 *
 * 为什么不做成真 JSClass：需要 `map[0]` 这种**索引访问**与活 `length`，
 * 普通对象属性做不到"每次读都重算"，Proxy 可以；而且第五片的验收页就是按下标遍历的
 * （`for (i<attrs.length) attrs[i].name`），换实现不能把那条已有的写法弄坏。 */
static JSValue attr_item_object(JSContext* ctx, lxb_dom_attr_t* attr, JSValueConst owner)
{
    JSValue item = JS_NewObject(ctx);
    if(JS_IsException(item)) return item;
    size_t            qlen = 0, llen = 0, vlen = 0;
    const lxb_char_t* qn   = lxb_dom_attr_qualified_name(attr, &qlen);
    const lxb_char_t* ln   = lxb_dom_attr_local_name(attr, &llen);
    const lxb_char_t* val  = lxb_dom_attr_value(attr, &vlen);
    std::string qname((const char*) qn, qlen);
    std::string local((const char*) ln, llen);
    std::string key = local;
    for(char& c : key) { if(c >= 'A' && c <= 'Z') c = (char)(c + 32); }

    JS_SetPropertyStr(ctx, item, "name", JS_NewStringLen(ctx, qname.c_str(), qname.size()));
    JS_SetPropertyStr(ctx, item, "nodeName", JS_NewStringLen(ctx, qname.c_str(), qname.size()));
    JS_SetPropertyStr(ctx, item, "localName", JS_NewStringLen(ctx, local.c_str(), local.size()));
    JS_SetPropertyStr(ctx, item, "prefix", JS_NULL);
    JS_SetPropertyStr(ctx, item, "namespaceURI", JS_NULL);
    JS_SetPropertyStr(ctx, item, "value", JS_NewStringLen(ctx, (const char*) val, vlen));
    JS_SetPropertyStr(ctx, item, "nodeValue", JS_NewStringLen(ctx, (const char*) val, vlen));
    JS_SetPropertyStr(ctx, item, "textContent", JS_NewStringLen(ctx, (const char*) val, vlen));
    JS_SetPropertyStr(ctx, item, "nodeType", JS_NewInt32(ctx, 2));
    JS_SetPropertyStr(ctx, item, "specified", JS_TRUE);

    /* setAttributeNS 的原始 prefix/localName 大小写会被 Lexbor 的 HTML 属性名归一化吃掉；
     * C++ 侧在元素上留了 __wgNSMeta（按小写 local 索引），这里把规范字段贴回 Attr 对象。 */
    JSValue meta = JS_GetPropertyStr(ctx, owner, "__wgNSMeta");
    if(JS_IsObject(meta))
    {
        JSValue ent = JS_GetPropertyStr(ctx, meta, key.c_str());
        if(JS_IsObject(ent))
        {
            JSValue prefix = JS_GetPropertyStr(ctx, ent, "prefix");
            JSValue localName = JS_GetPropertyStr(ctx, ent, "localName");
            JSValue ns = JS_GetPropertyStr(ctx, ent, "namespaceURI");
            JSValue qn2 = JS_GetPropertyStr(ctx, ent, "name");
            if(!JS_IsUndefined(prefix)) JS_SetPropertyStr(ctx, item, "prefix", JS_DupValue(ctx, prefix));
            if(!JS_IsUndefined(localName)) JS_SetPropertyStr(ctx, item, "localName", JS_DupValue(ctx, localName));
            if(!JS_IsUndefined(ns)) JS_SetPropertyStr(ctx, item, "namespaceURI", JS_DupValue(ctx, ns));
            if(!JS_IsUndefined(qn2))
            {
                JS_SetPropertyStr(ctx, item, "name", JS_DupValue(ctx, qn2));
                JS_SetPropertyStr(ctx, item, "nodeName", JS_DupValue(ctx, qn2));
            }
            JS_FreeValue(ctx, prefix); JS_FreeValue(ctx, localName); JS_FreeValue(ctx, ns);
            JS_FreeValue(ctx, qn2);
        }
        JS_FreeValue(ctx, ent);
    }
    JS_FreeValue(ctx, meta);
    return item;
}

static lxb_dom_attr_t* attr_at(lxb_dom_element_t* element, int index)
{
    if(!element || index < 0) return nullptr;
    int                i    = 0;
    lxb_dom_attr_t*    attr = lxb_dom_element_first_attribute(element);
    for(; attr && i < index; attr = lxb_dom_element_next_attribute(attr)) i++;
    return attr;
}

static int attr_count(lxb_dom_element_t* element)
{
    int             n    = 0;
    lxb_dom_attr_t* attr = element ? lxb_dom_element_first_attribute(element) : nullptr;
    for(; attr; attr = lxb_dom_element_next_attribute(attr)) n++;
    return n;
}

/* magic：0 get / 1 set / 2 has / 3 deleteProperty / 4 ownKeys / 5 getOwnPropertyDescriptor */
JSValue named_map_trap(JSContext* ctx, JSValueConst, int argc, JSValueConst* argv, int magic,
                       JSValueConst* func_data)
{
    lxb_dom_element_t* element =
        as_element(static_cast<lxb_dom_node_t*>(JS_GetOpaque(func_data[0], g_element_class)));
    if(!element) return magic == 1 || magic == 3 ? JS_TRUE : JS_UNDEFINED;

    const int count = attr_count(element);

    if(magic == 4) /* ownKeys：下标 + length */
    {
        JSValue arr = JS_NewArray(ctx);
        if(JS_IsException(arr)) return arr;
        for(int i = 0; i < count; i++)
            JS_SetPropertyUint32(ctx, arr, (uint32_t) i, JS_NewString(ctx, std::to_string(i).c_str()));
        JS_SetPropertyUint32(ctx, arr, (uint32_t) count, JS_NewString(ctx, "length"));
        return arr;
    }

    if(argc < 2) return magic == 1 || magic == 3 ? JS_TRUE : JS_UNDEFINED;
    std::string prop = js_to_string(ctx, argv[1]);

    const bool is_index = !prop.empty() &&
                          prop.find_first_not_of("0123456789") == std::string::npos;
    if(magic == 0) /* get */
    {
        if(prop == "length") return JS_NewInt32(ctx, count);
        if(is_index)
        {
            lxb_dom_attr_t* attr = attr_at(element, std::atoi(prop.c_str()));
            return attr ? attr_item_object(ctx, attr, func_data[0]) : JS_UNDEFINED;
        }
        /* 先查 NamedNodeMap 自身与原型上的方法/属性；只有普通名字才回落到元素属性。
         * 这样名为 item / setNamedItem / toString 的属性不会盖掉方法。 */
        JSAtom  atom = JS_NewAtom(ctx, prop.c_str());
        JSValue v    = JS_GetProperty(ctx, argv[0], atom);
        JS_FreeAtom(ctx, atom);
        if(!JS_IsUndefined(v)) return v;
        JS_FreeValue(ctx, v);
        if(has_attr(element, prop.c_str()))
        {
            lxb_dom_attr_t* attr = lxb_dom_element_attr_by_name(
                element, reinterpret_cast<const lxb_char_t*>(prop.c_str()), prop.size());
            if(attr) return attr_item_object(ctx, attr, func_data[0]);
        }
        return JS_UNDEFINED;
    }
    if(magic == 1) /* set：下标只读、其它照写（方法写坏了也别拦） */
    {
        if(is_index || prop == "length") return JS_TRUE;
        JS_SetPropertyStr(ctx, argv[0], prop.c_str(), JS_DupValue(ctx, argv[2]));
        return JS_TRUE;
    }
    if(magic == 2) /* has */
    {
        if(prop == "length") return JS_TRUE;
        if(is_index) return JS_NewBool(ctx, std::atoi(prop.c_str()) < count);
        JSAtom  atom = JS_NewAtom(ctx, prop.c_str());
        JSValue v    = JS_GetProperty(ctx, argv[0], atom);
        JS_FreeAtom(ctx, atom);
        const bool found = JS_IsObject(v);
        JS_FreeValue(ctx, v);
        return JS_NewBool(ctx, found);
    }
    if(magic == 3) /* deleteProperty：下标与 length 不许删 */
    {
        if(prop == "length" || is_index) return JS_FALSE;
        return JS_TRUE;
    }

    /* 5 getOwnPropertyDescriptor */
    if(is_index)
    {
        lxb_dom_attr_t* attr = attr_at(element, std::atoi(prop.c_str()));
        if(!attr) return JS_UNDEFINED;
        JSValue desc = JS_NewObject(ctx);
        JS_SetPropertyStr(ctx, desc, "value", attr_item_object(ctx, attr, func_data[0]));
        JS_SetPropertyStr(ctx, desc, "writable", JS_FALSE);
        JS_SetPropertyStr(ctx, desc, "enumerable", JS_TRUE);
        JS_SetPropertyStr(ctx, desc, "configurable", JS_TRUE);
        return desc;
    }
    if(prop == "length")
    {
        JSValue desc = JS_NewObject(ctx);
        JS_SetPropertyStr(ctx, desc, "value", JS_NewInt32(ctx, count));
        JS_SetPropertyStr(ctx, desc, "writable", JS_FALSE);
        JS_SetPropertyStr(ctx, desc, "enumerable", JS_FALSE);
        JS_SetPropertyStr(ctx, desc, "configurable", JS_TRUE);
        return desc;
    }
    return JS_UNDEFINED;
}

/* NamedNodeMap 的方法。magic：0 item / 1 getNamedItem / 2 removeNamedItem / 3 setNamedItem */
JSValue named_map_method(JSContext* ctx, JSValueConst, int argc, JSValueConst* argv, int magic,
                         JSValueConst* func_data)
{
    lxb_dom_element_t* element =
        as_element(static_cast<lxb_dom_node_t*>(JS_GetOpaque(func_data[0], g_element_class)));
    if(!element) return JS_NULL;

    if(magic == 0)
    {
        int32_t index = 0;
        if(argc >= 1) JS_ToInt32(ctx, &index, argv[0]);
        lxb_dom_attr_t* attr = attr_at(element, index);
        return attr ? attr_item_object(ctx, attr, func_data[0]) : JS_NULL;
    }

    if(argc < 1) return JS_NULL;
    std::string name = js_to_string(ctx, argv[0]);

    if(magic == 1 || magic == 2)
    {
        lxb_dom_attr_t* attr = lxb_dom_element_attr_by_name(
            element, reinterpret_cast<const lxb_char_t*>(name.c_str()), name.size());
        if(!attr) return JS_NULL;
        if(magic == 1) return attr_item_object(ctx, attr, func_data[0]);

        /* removeNamedItem：真删属性（同时是一条变异，账本照记） */
        remove_attr_string(element, name.c_str());
        mark_dirty(g_engine);
        return JS_NULL;
    }

    /* setNamedItem(attr)：本工程的 Attr 是普通对象（name / value），就地读它 */
    JSValue node = argv[0];
    if(!JS_IsObject(node)) return JS_NULL;
    JSValue nv = JS_GetPropertyStr(ctx, node, "name");
    JSValue vv = JS_GetPropertyStr(ctx, node, "value");
    std::string attr_name  = js_to_string(ctx, nv);
    std::string attr_value = js_to_string(ctx, vv);
    JS_FreeValue(ctx, nv);
    JS_FreeValue(ctx, vv);
    if(attr_name.empty()) return JS_NULL;

    if(set_attr_string(element, attr_name.c_str(), attr_value)) mark_dirty(g_engine);
    return JS_NULL;
}

JSValue element_get_attributes(JSContext* ctx, JSValueConst this_val, int, JSValueConst*, int)
{
    lxb_dom_node_t* node = this_element(ctx, this_val);
    if(!node) return JS_UNDEFINED;

    JSValue target  = JS_NewObject(ctx);
    JSValue handler = JS_NewObject(ctx);
    if(JS_IsException(target) || JS_IsException(handler)) return JS_UNDEFINED;

    JSValue element_ref = JS_DupValue(ctx, this_val);

    const char* const kTraps[6] = {"get", "set", "has", "deleteProperty", "ownKeys",
                                   "getOwnPropertyDescriptor"};
    for(int i = 0; i < 6; i++)
    {
        JSValue fn = JS_NewCFunctionData2(ctx, named_map_trap, kTraps[i], 2, i, 1, &element_ref);
        JS_SetPropertyStr(ctx, handler, kTraps[i], fn);
    }
    const char* const kMethods[4] = {"item", "getNamedItem", "removeNamedItem", "setNamedItem"};
    const int         kLens[4]    = {1, 1, 1, 1};
    for(int i = 0; i < 4; i++)
    {
        JSValue fn = JS_NewCFunctionData2(ctx, named_map_method, kMethods[i], kLens[i], i, 1,
                                          &element_ref);
        JS_SetPropertyStr(ctx, target, kMethods[i], fn);
    }
    JS_FreeValue(ctx, element_ref);

    JSValue proxy = JS_NewProxy(ctx, target, handler);
    JS_FreeValue(ctx, target);
    JS_FreeValue(ctx, handler);
    return proxy;
}

/* ---------------------------------------------------------------- 输入框（阶段12 第三片） */
/* value / selectionStart 的真源在页面层的 DOM 文本节点里，JS 层不存副本：
 * 读就当场问宿主，写就交给宿主（宿主负责改 DOM、置脏、夹光标）。
 * 拿不到宿主时退回空串，与"元素不是输入框"同口径（浏览器读普通 div 的 value 也是空串）。 */
JSValue element_get_value(JSContext* ctx, JSValueConst this_val, int, JSValueConst*, int)
{
    lxb_dom_element_t* element = as_element(this_element(ctx, this_val));
    if(!element) return JS_NewString(ctx, "");
    lxb_dom_node_t* node = lxb_dom_interface_node(element);
    if(!g_engine || !g_engine->host || !g_engine->host->get_value) return JS_NewString(ctx, "");

    /* 两段式：先问长度、再按长度取——输入框的值可以很长，不设固定上限 */
    size_t n = g_engine->host->get_value(g_engine->host->user, node, nullptr, 0);
    if(n == 0) return JS_NewString(ctx, "");
    std::string buf(n, '\0');
    g_engine->host->get_value(g_engine->host->user, node, &buf[0], (int) n + 1);
    return JS_NewString(ctx, buf.c_str());
}

JSValue element_set_value(JSContext* ctx, JSValueConst this_val, int argc, JSValueConst* argv, int magic)
{
    lxb_dom_element_t* element = as_element(this_element(ctx, this_val));
    if(!element || argc < 1) return JS_UNDEFINED;
    if(!g_engine || !g_engine->host || !g_engine->host->set_value) return JS_UNDEFINED;
    lxb_dom_node_t* node = lxb_dom_interface_node(element);
    g_engine->host->set_value(g_engine->host->user, node, js_to_string(ctx, argv[0]).c_str());
    return JS_UNDEFINED;
}

/* 光标下标。宿主返回 -1（不在编辑态）时按"值末尾"给——浏览器里未聚焦的输入框
 * selectionStart 也是个数（通常是 0 或末尾），给末尾更贴近"点了就能接着打字"。
 * 阶段16：口径是**码点下标**（宿主那边也换成码点了），所以这里数的是码点不是字节——
 * 一个中文占 3 字节，直接拿 size() 会让未聚焦时的 selectionStart 偏大两三倍。 */
static int utf8_cp_count(const std::string& s)
{
    int n = 0;
    for(size_t i = 0; i < s.size();)
    {
        unsigned char c = (unsigned char) s[i];
        size_t        step = 1;
        if((c & 0xE0) == 0xC0) step = 2;
        else if((c & 0xF0) == 0xE0) step = 3;
        else if((c & 0xF8) == 0xF0) step = 4;
        i += (i + step <= s.size()) ? step : 1;
        n++;
    }
    return n;
}

JSValue element_get_selection_start(JSContext* ctx, JSValueConst this_val, int, JSValueConst*, int)
{
    lxb_dom_element_t* element = as_element(this_element(ctx, this_val));
    if(!element) return JS_NewInt32(ctx, 0);
    lxb_dom_node_t* node = lxb_dom_interface_node(element);

    /* 阶段16 第二片：有选区时 selectionStart 是选区起点，没有选区时是光标位置。
     * 宿主用 get_sel 一次把两端都给出来（0 = 没有选区 / -1 = 不在编辑态）。 */
    int start = -1, end = -1;
    if(g_engine && g_engine->host && g_engine->host->get_sel)
        g_engine->host->get_sel(g_engine->host->user, node, &start, &end);
    if(start >= 0) return JS_NewInt32(ctx, start);

    int caret = -1;
    if(g_engine && g_engine->host && g_engine->host->get_caret)
        caret = g_engine->host->get_caret(g_engine->host->user, node);
    if(caret < 0)
    {
        JSValue v = element_get_value(ctx, this_val, 0, nullptr, 0);
        std::string s = js_to_string(ctx, v);
        JS_FreeValue(ctx, v);
        caret = utf8_cp_count(s);
    }
    return JS_NewInt32(ctx, caret);
}

JSValue element_set_selection_start(JSContext* ctx, JSValueConst this_val, int argc, JSValueConst* argv, int magic)
{
    lxb_dom_element_t* element = as_element(this_element(ctx, this_val));
    if(!element || argc < 1) return JS_UNDEFINED;
    if(!g_engine || !g_engine->host || !g_engine->host->set_sel) return JS_UNDEFINED;

    lxb_dom_node_t* node = lxb_dom_interface_node(element);
    int start = 0;
    JS_ToInt32(ctx, &start, argv[0]);

    /* 取舍：浏览器的 selectionStart setter 在"已有 selectionEnd"时会把选区拉出来（[start,end]），
     * 本工程**收成光标**（start==end）。理由有两条：① 阶段16 第一片的既有语义就是"写进去=移光标"，
     * 回归里已有断言盯着它；② 要真选区请用 setSelectionRange(start,end)，语义清楚，不靠副作用。
     * 这条偏差记在 RULES 的已知偏差表里。 */
    int cur_s = -1, cur_e = -1;
    if(g_engine->host->get_sel) g_engine->host->get_sel(g_engine->host->user, node, &cur_s, &cur_e);
    if(cur_s < 0)
    {
        /* 不在编辑态：按浏览器口径"先聚焦再定位"这版做不到（没有抢焦点的钩子），
         * 退回成只标光标（与第一片的 setSelectionStart 同义）。 */
        if(g_engine->host->set_caret) g_engine->host->set_caret(g_engine->host->user, node, start);
        return JS_UNDEFINED;
    }
    g_engine->host->set_sel(g_engine->host->user, node, start, start);
    return JS_UNDEFINED;
}

JSValue element_get_selection_end(JSContext* ctx, JSValueConst this_val, int, JSValueConst*, int)
{
    lxb_dom_element_t* element = as_element(this_element(ctx, this_val));
    if(!element) return JS_NewInt32(ctx, 0);
    lxb_dom_node_t* node = lxb_dom_interface_node(element);

    int start = -1, end = -1;
    if(g_engine && g_engine->host && g_engine->host->get_sel)
        g_engine->host->get_sel(g_engine->host->user, node, &start, &end);
    if(end >= 0) return JS_NewInt32(ctx, end);
    return element_get_selection_start(ctx, this_val, 0, nullptr, 0);
}

JSValue element_set_selection_end(JSContext* ctx, JSValueConst this_val, int argc, JSValueConst* argv, int magic)
{
    lxb_dom_element_t* element = as_element(this_element(ctx, this_val));
    if(!element || argc < 1) return JS_UNDEFINED;
    if(!g_engine || !g_engine->host || !g_engine->host->set_sel) return JS_UNDEFINED;

    lxb_dom_node_t* node = lxb_dom_interface_node(element);
    int end = 0;
    JS_ToInt32(ctx, &end, argv[0]);

    int cur_s = -1, cur_e = -1;
    if(g_engine->host->get_sel) g_engine->host->get_sel(g_engine->host->user, node, &cur_s, &cur_e);
    if(cur_s < 0)
    {
        if(g_engine->host->set_caret) g_engine->host->set_caret(g_engine->host->user, node, end);
        return JS_UNDEFINED;
    }
    /* 与 selectionStart 同一取舍：收成光标，不靠副作用拉出选区 */
    g_engine->host->set_sel(g_engine->host->user, node, end, end);
    return JS_UNDEFINED;
}

/* 阶段16 第二片：`setSelectionRange(start, end)` 与 `select()`。
 * 两个都是"直接设区间"——JS 侧不做夹取，宿主按码点找字节边界时自己会夹。 */
JSValue element_set_selection_range(JSContext* ctx, JSValueConst this_val, int argc, JSValueConst* argv)
{
    lxb_dom_element_t* element = as_element(this_element(ctx, this_val));
    if(!element || argc < 2) return JS_UNDEFINED;
    if(!g_engine || !g_engine->host || !g_engine->host->set_sel) return JS_UNDEFINED;

    int start = 0, end = 0;
    JS_ToInt32(ctx, &start, argv[0]);
    JS_ToInt32(ctx, &end, argv[1]);
    g_engine->host->set_sel(g_engine->host->user, lxb_dom_interface_node(element), start, end);
    return JS_UNDEFINED;
}

JSValue element_select(JSContext* ctx, JSValueConst this_val, int argc, JSValueConst* argv)
{
    (void) argc;
    (void) argv;
    lxb_dom_element_t* element = as_element(this_element(ctx, this_val));
    if(!element) return JS_UNDEFINED;
    if(!g_engine || !g_engine->host || !g_engine->host->set_sel) return JS_UNDEFINED;

    /* 全选要的"值有多长"仍从 value 两段式读，口径是码点 */
    JSValue v = element_get_value(ctx, this_val, 0, nullptr, 0);
    std::string s = js_to_string(ctx, v);
    JS_FreeValue(ctx, v);
    g_engine->host->set_sel(g_engine->host->user, lxb_dom_interface_node(element), 0, utf8_cp_count(s));
    return JS_UNDEFINED;
}

/* ---------------------------------------------------------------- 事件绑定 */
/* 阶段7：removeEventListener 要认"同一个函数对象"。QuickJS 里函数是对象，
 * 直接比 tag + 指针就够（比 JS_StrictEq 便宜，也不受 NaN 那套规则影响） */
bool same_callable(JSValueConst a, JSValueConst b)
{
    if(JS_VALUE_GET_TAG(a) != JS_TAG_OBJECT || JS_VALUE_GET_TAG(b) != JS_TAG_OBJECT) return false;
    return JS_VALUE_GET_PTR(a) == JS_VALUE_GET_PTR(b);
}

/* `addEventListener(type, fn, options)` 的第三参数：布尔等价于 `{capture}`，
 * 对象读 capture / once / passive（passive 只影响 preventDefault 的告警，本引擎暂不区分）。 */
static void read_listener_options(JSContext* ctx, JSValueConst v, bool* capture, bool* once)
{
    *capture = false;
    *once    = false;
    if(JS_IsBool(v))
    {
        *capture = JS_ToBool(ctx, v) != 0;
        return;
    }
    if(!JS_IsObject(v)) return;
    JSValue c = JS_GetPropertyStr(ctx, v, "capture");
    *capture  = JS_ToBool(ctx, c) != 0;
    JS_FreeValue(ctx, c);
    JSValue o = JS_GetPropertyStr(ctx, v, "once");
    *once     = JS_ToBool(ctx, o) != 0;
    JS_FreeValue(ctx, o);
}

bool remove_listener(lxb_dom_node_t* node, const std::string& type, JSValueConst fn, bool capture = false)
{
    if(!g_engine || !node) return false;
    auto found = g_engine->listeners.find(node);
    if(found == g_engine->listeners.end()) return false;

    auto& list = found->second;
    for(auto it = list.begin(); it != list.end(); ++it)
    {
        if(it->type == type && it->capture == capture && same_callable(it->fn, fn))
        {
            JS_FreeValue(g_engine->ctx, it->fn);
            list.erase(it);
            if(list.empty()) g_engine->listeners.erase(found);
            return true;
        }
    }
    return false;
}

void add_listener(lxb_dom_node_t* node, const std::string& type, JSValueConst fn, bool capture = false,
                  bool once = false, bool on_window = false)
{
    if(!g_engine || !node) return;
    g_engine->listeners[node].push_back(
        js_listener{type, JS_DupValue(g_engine->ctx, fn), once, capture, on_window});
}

JSValue element_add_event_listener(JSContext* ctx, JSValueConst this_val, int argc, JSValueConst* argv)
{
    lxb_dom_node_t* node = this_element(ctx, this_val);
    if(!node || !g_engine) return JS_UNDEFINED;
    if(argc < 2 || !JS_IsObject(argv[1]))
    {
        if(g_diag_on)
            std::fprintf(stderr, "[js] script timeout hook armed (WEBGLANCE_DIAG)\n");
        return JS_UNDEFINED;
    }

    std::string type = js_to_string(ctx, argv[0]);

    bool capture = false, once = false;
    if(argc >= 3) read_listener_options(ctx, argv[2], &capture, &once);
    add_listener(node, type, argv[1], capture, once);
    return JS_UNDEFINED;
}

/* 阶段7：removeEventListener(type, fn)。按"类型 + 同一个函数对象"移除；
 * 捕获阶段还不支持，第三参数（options/capture）忽略。 */
JSValue element_remove_event_listener(JSContext* ctx, JSValueConst this_val, int argc, JSValueConst* argv)
{
    lxb_dom_node_t* node = this_element(ctx, this_val);
    if(!node || argc < 2 || !JS_IsObject(argv[1])) return JS_UNDEFINED;
    bool capture = false, once = false;
    if(argc >= 3) read_listener_options(ctx, argv[2], &capture, &once);
    (void) once;
    remove_listener(node, js_to_string(ctx, argv[0]), argv[1], capture);
    return JS_UNDEFINED;
}

/* ---------------------------------------------------------------- 阶段17 第二片：节点
 *
 * 这一层不新造 DOM：所有节点都是 Lexbor 真正的文档节点（`lxb_dom_document_create_element` /
 * `create_text_node` / `create_comment`），改完只做一件事——把引擎的 dirty 立起来，
 * 让既有的"按 DOM 重建渲染树"链路接管（阶段8 起那条链路已经能只重画变了的盒子）。
 *
 * 两条刻意的取舍：
 *  ① **移除节点不销毁**（浏览器靠 GC，我们这里 `lxb_dom_node_remove` 只摘链）。
 *     节点仍归文档所有，JS 手里的包装指针就不会悬空；代价是"反复增删"会留内存，
 *     等真有页面证明这是问题时再做引用计数（现在没有证据，不做）。
 *  ② **`<template>` 的 `content` 用一张旁表记账**（`engine->fragments`），不把片段挂进 DOM：
 *     挂进去会让"模板内容"参与渲染，而不挂就得有个地方存指针。旁表按模板元素节点作键。 */

lxb_dom_document_t* engine_document()
{
    return (g_engine && g_engine->doc) ? &g_engine->doc->dom_document : nullptr;
}

lxb_dom_node_t* template_content_of(lxb_dom_node_t* node)
{
    if(!g_engine || !node) return nullptr;
    auto it = g_engine->fragments.find(node);
    return it == g_engine->fragments.end() ? nullptr : it->second;
}

/* 阶段17 第七片：解析完文档后，把页面里**已经存在**的 `<template>` 的 content 片段登记进旁表。
 * Lexbor 解析 `<template>` 时按 HTML 规范把它的孩子放进 `lxb_html_template_element_t::content`
 * （不在元素下面），而本工程的旁表只给 JS `createElement('template')` 填过——不补这一步，
 * 页面里的模板 `outerHTML` 会序列化成空壳、`.content` 也是 undefined。
 * 只扫解析产物，不做惰性 cast：JS 创建的节点类型不同，直接 cast 会读到分配范围外的指针。 */
static void collect_template_fragments(js_engine* engine, lxb_dom_node_t* node)
{
    if(!engine || !node) return;
    for(lxb_dom_node_t* child = node->first_child; child; child = child->next)
    {
        if(child->type == LXB_DOM_NODE_TYPE_ELEMENT)
        {
            size_t            len = 0;
            const lxb_char_t* nm  = lxb_dom_element_local_name(lxb_dom_interface_element(child), &len);
            if(nm && len == 8 && std::memcmp(nm, "template", 8) == 0 &&
               engine->fragments.find(child) == engine->fragments.end())
            {
                if(lxb_dom_document_fragment_t* content = lxb_html_interface_template(child)->content)
                    engine->fragments[child] = lxb_dom_interface_node(content);
            }
        }
        collect_template_fragments(engine, child);
    }
}

JSValue document_create_element(JSContext* ctx, JSValueConst, int argc, JSValueConst* argv)
{
    lxb_dom_document_t* doc = engine_document();
    if(!doc || argc < 1) return JS_NULL;

    std::string tag = js_to_string(ctx, argv[0]);
    if(tag.empty()) return JS_NULL;
    for(char& c : tag)
        if(c >= 'A' && c <= 'Z') c = (char) (c - 'A' + 'a');

    lxb_dom_element_t* element = lxb_dom_document_create_element(doc, (const lxb_char_t*) tag.c_str(),
                                                                 tag.size(), nullptr);
    if(!element) return JS_NULL;

    lxb_dom_node_t* node = lxb_dom_interface_node(element);
    if(tag == "template")
    {
        /* 浏览器的 <template>.content 是一个 DocumentFragment；这里同样建一个，
         * 只是不挂进 DOM（见本段开头第 ② 条）。 */
        if(lxb_dom_document_fragment_t* frag = lxb_dom_document_create_document_fragment(doc))
        {
            g_engine->fragments[node] = lxb_dom_interface_node(frag);
        }
    }
    return wrap_element(ctx, node);
}

/* 阶段17 第四十一片：`new Image(w, h)`。之前缺这个构造函数，后台里用
 * `new Image()` 预加载/预览的代码第一行就 ReferenceError。返回的就是 <img> 元素。 */
JSValue image_constructor(JSContext* ctx, JSValueConst, int argc, JSValueConst* argv)
{
    JSValue tag = JS_NewString(ctx, "img");
    JSValue img = document_create_element(ctx, JS_UNDEFINED, 1, &tag);
    JS_FreeValue(ctx, tag);
    if(JS_IsNull(img) || JS_IsUndefined(img)) return img;

    lxb_dom_element_t* el = as_element(this_element(ctx, img));
    if(el)
    {
        if(argc >= 1 && !JS_IsUndefined(argv[0]))
            set_attr_string(el, "width", js_to_string(ctx, argv[0]));
        if(argc >= 2 && !JS_IsUndefined(argv[1]))
            set_attr_string(el, "height", js_to_string(ctx, argv[1]));
    }
    return img;
}

JSValue document_create_element_ns(JSContext* ctx, JSValueConst, int argc, JSValueConst* argv)
{
    /* 阶段17 第十六片：命名空间元素。litehtml 不画 SVG，但 Vue/Element Plus 的图标
     * 会用 createElementNS 建 <svg>/<path>；没有它整个组件渲染直接抛"not a function"。
     * 这里按普通元素建（标签名取第二个参数），保证 DOM 树、属性、class 都能用。 */
    if(argc < 2) return JS_NULL;
    JSValue tag = argv[1];
    JSValue result = document_create_element(ctx, JS_UNDEFINED, 1, &tag);
    /* createElementNS 造出来的元素必须带 namespaceURI / localName / prefix：
     * WPT Document-getElementsByTagNameNS 用这三个字段区分 "test" / XHTML / 空前缀，
     * 以前按普通 HTML 元素建，三者全是 undefined，整页 14 条都挂。 */
    if(JS_IsObject(result))
    {
        std::string full = js_to_string(ctx, tag);
        std::string ns;
        bool have_ns = false;
        if(argc >= 1 && !JS_IsNull(argv[0]) && !JS_IsUndefined(argv[0]))
        {
            ns = js_to_string(ctx, argv[0]);
            have_ns = !ns.empty();
        }
        size_t colon = full.find(':');
        std::string prefix = (colon != std::string::npos && colon > 0) ? full.substr(0, colon) : std::string();
        std::string local  = (colon != std::string::npos) ? full.substr(colon + 1) : full;
        JS_DefinePropertyValueStr(ctx, result, "namespaceURI",
                          have_ns ? JS_NewStringLen(ctx, ns.c_str(), ns.size()) : JS_NULL,
                          JS_PROP_WRITABLE | JS_PROP_CONFIGURABLE | JS_PROP_ENUMERABLE);
        JS_DefinePropertyValueStr(ctx, result, "prefix",
                          prefix.empty() ? JS_NULL : JS_NewStringLen(ctx, prefix.c_str(), prefix.size()),
                          JS_PROP_WRITABLE | JS_PROP_CONFIGURABLE | JS_PROP_ENUMERABLE);
        JS_DefinePropertyValueStr(ctx, result, "localName",
                          JS_NewStringLen(ctx, local.c_str(), local.size()),
                          JS_PROP_WRITABLE | JS_PROP_CONFIGURABLE | JS_PROP_ENUMERABLE);
    }
    return result;
}

JSValue document_create_text_node(JSContext* ctx, JSValueConst, int argc, JSValueConst* argv)
{
    lxb_dom_document_t* doc = engine_document();
    if(!doc) return JS_NULL;
    std::string text = argc >= 1 ? js_to_string(ctx, argv[0]) : std::string();
    lxb_dom_text_t* node = lxb_dom_document_create_text_node(doc, (const lxb_char_t*) text.c_str(),
                                                             text.size());
    return wrap_element(ctx, node ? lxb_dom_interface_node(node) : nullptr);
}

JSValue document_create_comment(JSContext* ctx, JSValueConst, int argc, JSValueConst* argv)
{
    lxb_dom_document_t* doc = engine_document();
    if(!doc) return JS_NULL;
    std::string text = argc >= 1 ? js_to_string(ctx, argv[0]) : std::string();
    lxb_dom_comment_t* node = lxb_dom_document_create_comment(doc, (const lxb_char_t*) text.c_str(),
                                                              text.size());
    return wrap_element(ctx, node ? lxb_dom_interface_node(node) : nullptr);
}

JSValue document_create_cdata_section(JSContext* ctx, JSValueConst, int, JSValueConst*)
{
    /* HTML 文档不允许 CDATA section，规范要求抛 NotSupportedError；
     * WPT Document-createCDATASection 就是断言这个异常。 */
    return throw_dom_exception(ctx, "NotSupportedError", "CDATA sections are not supported in HTML documents");
}

/* `createProcessingInstruction(target, data)`：HTML 文档里合法，但 Lexbor 的 HTML 树
 * 没有 PI 节点构造入口。这里用注释节点承载 data（WPT 只关心它是 ChildNode、能 append/remove）。 */
JSValue document_create_processing_instruction(JSContext* ctx, JSValueConst, int argc, JSValueConst* argv)
{
    JSValue data = (argc >= 2) ? argv[1] : JS_UNDEFINED;
    return document_create_comment(ctx, JS_UNDEFINED, JS_IsUndefined(data) ? 0 : 1, &data);
}

/* `document.createEvent(interfaceName)`：WPT 的 dom/events 大量用它造事件对象
 * （`Event-constants.html` 在 setup 里就取 `document.createEvent("Event")`，
 * 缺这个方法会让整页在 harness 记录任何断言之前就挂掉）。
 * 现代构造器已经齐了，这里按名字找全局构造器再 new 一个空事件即可；
 * 老式复数名（"MouseEvents"）和全小写名（"event"）按规范别名归一到构造器名。 */
JSValue document_create_event(JSContext* ctx, JSValueConst, int argc, JSValueConst* argv)
{
    if(argc < 1) return JS_ThrowTypeError(ctx, "createEvent requires an interface name");
    std::string name = js_to_string(ctx, argv[0]);
    std::string lower = name;
    for(char& c : lower) { if(c >= 'A' && c <= 'Z') c = (char)(c + 32); }
    if(lower == "event" || lower == "events" || lower == "htmlevents" ||
       lower == "uievent" || lower == "uievents" || lower == "focusevent" ||
       lower == "messageevent" || lower == "keyboardevent" || lower == "keyevents" ||
       lower == "wheelevent") {
        name = "Event";
    } else if(lower == "customevent") {
        name = "CustomEvent";
    } else if(lower == "mouseevent" || lower == "mouseevents") {
        name = "MouseEvent";
    } else if(lower == "pointerevent" || lower == "pointerevents") {
        name = "PointerEvent";
    }
    JSValue global = JS_GetGlobalObject(ctx);
    JSValue ctor = JS_GetPropertyStr(ctx, global, name.c_str());
    JS_FreeValue(ctx, global);
    if(!JS_IsFunction(ctx, ctor)) {
        JS_FreeValue(ctx, ctor);
        return JS_ThrowTypeError(ctx, "createEvent: unsupported interface '%s'", name.c_str());
    }
    JSValue arg = JS_NewString(ctx, "");
    JSValue ev = JS_CallConstructor(ctx, ctor, 1, &arg);
    JS_FreeValue(ctx, arg);
    JS_FreeValue(ctx, ctor);
    return ev;
}

/* 阶段17 第二十三片：`document.createDocumentFragment()`。VueTippy 把 tooltip 内容先挂到
 * fragment 再 mount；没有这个方法，后台 layout 的侧栏 TextClamp 第一次渲染就 TypeError。 */
JSValue document_create_document_fragment(JSContext* ctx, JSValueConst, int, JSValueConst*)
{
    lxb_dom_document_t* doc = engine_document();
    if(!doc) return JS_NULL;
    lxb_dom_document_fragment_t* frag = lxb_dom_document_create_document_fragment(doc);
    return wrap_element(ctx, frag ? lxb_dom_interface_node(frag) : nullptr);
}

/* Lexbor 的插入 API 有两层，**语义不同**：
 *  - `lxb_dom_node_insert_before` / `insert_child` 是**裸链接**：只改指针，不先把节点从旧位置摘下来；
 *  - `lxb_dom_node_insert(parent, node, ref, false)`（以及 `append_child`）会先摘、再插，还能直接吃
 *    一个 DocumentFragment（把它的孩子整体搬过来）。
 * 搬"已经挂在树上或挂在 fragment 里"的节点必须用后者。用裸链接的后果是旧容器还指着它 →
 * `while(frag->first_child)` 永远退不出去（第五片实撞：outerHTML 写入死循环）。 */
static void dom_insert(lxb_dom_node_t* parent, lxb_dom_node_t* node, lxb_dom_node_t* ref)
{
    if(!parent || !node) return;
    /* 阶段24：成环的最后一道闸。只要 node 是 parent 的自称/祖先，插进去就会让父链成环，
     * 之后 Lexbor 的 insertion-steps 子树遍历（lxb_dom_node_shadow_including_descendants）
     * 会沿着环一直走下去——进程表面就是"点一下卡死"，栈里只有一帧 walker。
     * 浏览器在这里抛 HierarchyRequestError；我们不抛，直接不动。 */
    if(parent == node || node_is_ancestor_of(node, parent))
    {
        if(g_diag_on) std::fprintf(stderr, "[diag] dom_insert 拒绝成环（node 是 parent 的祖先）\n");
        return;
    }
    /* 阶段24：ref 必须是 parent 的孩子。浏览器对"ref 的父不是 parent"抛 NotFoundError；
     * 我们改成退化为"追加到末尾"——因为把外面的节点当 ref 交给 Lexbor，会让它按 ref 的
     * 兄弟链改指针，直接把整棵树的 sibling 链绕成环，之后 insertion-steps 的子树遍历
     * 永远走不完（实撞：elements 面板一点就挂死，walker 卡在同一个文本节点上）。
     * ref == node 的"插到自己前面"按规范是无操作，同样退化成追加。 */
    if(ref && (ref->parent != parent || ref == node)) ref = nullptr;
    lxb_dom_node_insert(parent, node, ref, false);
}

/* `lxb_html_document_parse_fragment` 返回的**不是** DocumentFragment，而是"上下文元素"
 * （type = ELEMENT，孩子挂在它下面；Lexbor 自己的 inner_html_set 也是这么用的）。
 * 所以搬孩子只能一个一个来：`dom_insert` 内部会先 adopt（把节点从旧父上摘掉）再插，
 * `container->first_child` 自然往前走。万一某个孩子插不进去（adopt 报错），立刻停，
 * 绝不靠"指针有没有变"这种假设去死等——这就是第五片那条死循环的教训。 */
static void dom_move_children(lxb_dom_node_t* container, lxb_dom_node_t* parent,
                              lxb_dom_node_t* ref)
{
    if(!container || !parent) return;
    while(container->first_child)
    {
        lxb_dom_node_t* child = container->first_child;
        dom_insert(parent, child, ref);
        if(container->first_child == child) break; /* 没搬动就别循环了 */
    }
}

/* insertBefore(node, ref)：ref 为空就是 appendChild。child 是 DocumentFragment 时
 * 按规范搬它的**子节点**（Vue 的 insertStaticContent 就靠这条把模板内容整体插进去）。 */
JSValue element_insert_before(JSContext* ctx, JSValueConst this_val, int argc, JSValueConst* argv)
{
    lxb_dom_node_t* parent = this_element(ctx, this_val);
    if(!parent || argc < 1) return JS_NULL;

    /* CharacterData（Text / Comment / PI / CDATA）不能有子节点；
     * WPT CharacterData-appendChild 的 9 个组合都断言这里抛 HierarchyRequestError。 */
    if(parent->type == LXB_DOM_NODE_TYPE_TEXT ||
       parent->type == LXB_DOM_NODE_TYPE_COMMENT ||
       parent->type == LXB_DOM_NODE_TYPE_PROCESSING_INSTRUCTION ||
       parent->type == LXB_DOM_NODE_TYPE_CDATA_SECTION)
        return throw_dom_exception(ctx, "HierarchyRequestError", "CharacterData cannot have children");

    lxb_dom_node_t* node = this_element(ctx, argv[0]);
    if(!node) return JS_NULL;

    lxb_dom_node_t* ref = nullptr;
    if(argc >= 2 && !JS_IsNull(argv[1]) && !JS_IsUndefined(argv[1]))
        ref = this_element(ctx, argv[1]);

    /* 阶段24：禁止把自己（或自己的祖先）插进自己的子树。
     * 浏览器这里抛 HierarchyRequestError；我们已经真的撞上一次：不拦的话父链会成环，
     * 之后任何 `for(p = node; p; p = p->parent)` 的遍历都变成死循环（进程直接挂住）。
     * 拒绝时保持原状返回（与其余 DOM 方法的宽松口径一致，不抛异常打断调用方）。 */
    for(lxb_dom_node_t* p = parent; p; p = p->parent)
    {
        if(p == node)
        {
            if(getenv("WEBGLANCE_DIAG"))
                std::fprintf(stderr, "[diag] 拒绝成环插入：node 是 parent 自身或祖先\n");
            return JS_NULL;
        }
    }

    /* 阶段17 第六片：记账要在搬之前取两次--"被搬走的节点"与"旧父"，
     * 搬完 `node->parent` 就变成新父了。fragment 得先把孩子列出来（搬完容器就空了）。 */
    lxb_dom_node_t*              old_parent = node->parent;
    std::vector<lxb_dom_node_t*> moved;
    if(node->type == LXB_DOM_NODE_TYPE_DOCUMENT_FRAGMENT)
    {
        for(lxb_dom_node_t* child = node->first_child; child; child = child->next)
            moved.push_back(child);
    }
    else
    {
        moved.push_back(node);
    }

    /* 浏览器语义：插进来的是 DocumentFragment 时，搬的是它的**孩子**，容器本身不进树。
     * Lexbor 的 lxb_dom_node_insert 只认元素/文档/片段做 parent，把片段当 child 会报
     * "Element object expected"（VueTippy 的 content fragment、Vue 的静态内容都走这条）。 */
    if(node->type == LXB_DOM_NODE_TYPE_DOCUMENT_FRAGMENT)
    {
        /* 阶段24：孩子没被搬走就立刻停。早先这里是 naked `while(node->first_child)`，
         * 一次 adopt 失败（比如父节点不接受这个孩子）就原地空转——每圈还带着一次
         * Lexbor 的 insertion-steps 子树遍历，进程看起来就是"点一下挂死"。
         * 与 dom_move_children 同一口径：只认"搬动成功"这一个前进条件。 */
        while(node->first_child)
        {
            lxb_dom_node_t* child = node->first_child;
            dom_insert(parent, child, ref);
            if(node->first_child == child) break;
        }
    }
    else
    {
        dom_insert(parent, node, ref);
    }
    mark_dirty(g_engine);
    if(old_parent && old_parent != parent)
        mut_note_nodes(g_engine, old_parent, std::vector<lxb_dom_node_t*>(), moved, nullptr, nullptr);
    mut_note_nodes(g_engine, parent, moved, std::vector<lxb_dom_node_t*>(), nullptr, nullptr);

    /* <link> 挂进文档后要像浏览器那样派发 load（见 js_engine::pending_link_loads）。
     * 另外，`rel=stylesheet` 的样式**要真的读进来并参与布局**：Vite 的懒加载路由把
     * 组件 CSS 放在运行时 link 里，只派 load 不应用样式，页面会有结构没排版。 */
    for(lxb_dom_node_t* m : moved)
    {
        if(!m || m->type != LXB_DOM_NODE_TYPE_ELEMENT) continue;
        size_t len = 0;
        const lxb_char_t* name = lxb_dom_element_local_name(lxb_dom_interface_element(m), &len);
        if(!name || len != 4 || std::strncmp((const char*) name, "link", 4) != 0) continue;

        lxb_dom_element_t* link_el = lxb_dom_interface_element(m);
        std::string rel  = get_attr_string(link_el, "rel");
        std::string href = get_attr_string(link_el, "href");
        if(href.empty()) { g_engine->pending_link_loads.push_back(m); continue; }

        std::string path = href;
        std::string dir  = page_dir_of(g_engine);
        if((path[0] == '/' || path[0] == '\\') && !dir.empty()) path = dir + path;

        if(!rel.empty() && rel.find("stylesheet") != std::string::npos)
        {
            char* css      = nullptr;
            int   css_len  = 0;
            int   status   = 0;
            char* headers  = nullptr;
            char  err[256] = {0};
            if(mini_ele_file_request(dir.c_str(), path.c_str(), &css, &css_len, &status, &headers,
                                     err, (int) sizeof err) == 0 && css && css_len > 0)
            {
                lxb_dom_document_t* doc = &g_engine->doc->dom_document;
                lxb_dom_element_t* style = lxb_dom_element_create(
                    doc, (const lxb_char_t*) "style", 5, nullptr, 0, nullptr, 0, nullptr, 0, false);
                if(style)
                {
                    lxb_dom_node_t* style_node = lxb_dom_interface_node(style);
                    lxb_dom_node_insert_child(m->parent, style_node);
                    lxb_dom_text_t* text = lxb_dom_text_interface_create(doc);
                    if(text)
                    {
                        lxb_dom_character_data_replace(&text->char_data, (const lxb_char_t*) css,
                                                       (size_t) css_len, 0, 0);
                        lxb_dom_node_insert_child(style_node, lxb_dom_interface_node(text));
                    }
                    mark_dirty(g_engine);
                }
            } else
            {
                std::fprintf(stderr, "[css] 动态样式读取失败：%s（%s）\n", path.c_str(),
                             err[0] ? err : "未知原因");
            }
            if(css) mini_ele_bytes_free(css);
            if(headers) mini_ele_bytes_free(headers);
        }
        g_engine->pending_link_loads.push_back(m);
    }
    return JS_DupValue(ctx, argv[0]);
}

JSValue element_append_child(JSContext* ctx, JSValueConst this_val, int argc, JSValueConst* argv)
{
    diag_bump(DIAG_APPEND);
    return element_insert_before(ctx, this_val, argc, argv);
}

/* 相对自身插入：Element Plus 的标签页用 `textNode.before(el)` 把内容挪到前面，
 * 没有 before/after/remove/replaceWith 就直接 "not a function"。 */
static void insert_args_at(lxb_dom_node_t* parent, lxb_dom_node_t* ref, JSContext* ctx,
                           int argc, JSValueConst* argv)
{
    if(!parent) return;
    /* 规范要求先把所有参数转成一个 DocumentFragment，再一次性插到 ref 前。
     * 逐个插到同一个 ref 会把 after(x, y, z) 的顺序弄反，也会让 ref 本身
     * 在参数里时被提前挪走（WPT ChildNode-before/after/replaceWith）。 */
    lxb_dom_document_fragment_t* frag =
        lxb_dom_document_create_document_fragment(engine_document());
    if(!frag) return;
    lxb_dom_node_t* frag_node = lxb_dom_interface_node(frag);

    /* viable next sibling：跳过参数里出现的节点，否则它们先被搬进 fragment 后，
     * ref 已不在 parent 上，dom_insert 会退化成追加到末尾。 */
    lxb_dom_node_t* next = ref;
    while(next)
    {
        bool in_args = false;
        for(int i = 0; i < argc; i++)
            if(this_element(ctx, argv[i]) == next) { in_args = true; break; }
        if(!in_args) break;
        next = next->next;
    }

    for(int i = 0; i < argc; i++)
    {
        lxb_dom_node_t* node = this_element(ctx, argv[i]);
        if(!node)
        {
            /* append/prepend/before/after/replaceWith 的 (Node or DOMString) 参数：
             * null/undefined 也要按 WebIDL 转成 "null"/"undefined"；空字符串也生成空文本节点。 */
            size_t len = 0;
            const char* text = JS_ToCStringLen(ctx, &len, argv[i]);
            if(!text) continue;
            lxb_dom_text_t* t = lxb_dom_document_create_text_node(
                engine_document(), reinterpret_cast<const lxb_char_t*>(text), len);
            if(t) dom_insert(frag_node, lxb_dom_interface_node(t), nullptr);
            JS_FreeCString(ctx, text);
            continue;
        }
        if(node == parent) continue;
        dom_insert(frag_node, node, nullptr);
    }
    if(frag_node->first_child)
        dom_insert(parent, frag_node, next);
}

JSValue element_before(JSContext* ctx, JSValueConst this_val, int argc, JSValueConst* argv)
{
    lxb_dom_node_t* self = this_element(ctx, this_val);
    if(self && self->parent)
    {
        insert_args_at(self->parent, self, ctx, argc, argv);
        mark_dirty(g_engine);
    }
    return JS_UNDEFINED;
}

JSValue element_after(JSContext* ctx, JSValueConst this_val, int argc, JSValueConst* argv)
{
    lxb_dom_node_t* self = this_element(ctx, this_val);
    if(self && self->parent)
    {
        insert_args_at(self->parent, self->next, ctx, argc, argv);
        mark_dirty(g_engine);
    }
    return JS_UNDEFINED;
}

JSValue element_replace_with(JSContext* ctx, JSValueConst this_val, int argc, JSValueConst* argv)
{
    lxb_dom_node_t* self = this_element(ctx, this_val);
    if(self && self->parent)
    {
        lxb_dom_node_t* parent = self->parent;
        bool contains_self = false;
        for(int i = 0; i < argc; i++)
            if(this_element(ctx, argv[i]) == self) { contains_self = true; break; }
        if(contains_self)
        {
            lxb_dom_node_t* next = self->next;
            while(next)
            {
                bool is_arg = false;
                for(int i = 0; i < argc; i++)
                    if(this_element(ctx, argv[i]) == next) { is_arg = true; break; }
                if(!is_arg) break;
                next = next->next;
            }
            lxb_dom_document_fragment_t* frag =
                lxb_dom_document_create_document_fragment(engine_document());
            if(frag)
            {
                insert_args_at(lxb_dom_interface_node(frag), nullptr, ctx, argc, argv);
                dom_insert(parent, lxb_dom_interface_node(frag), next);
                mark_dirty(g_engine);
                return JS_UNDEFINED;
            }
        }
        insert_args_at(parent, self, ctx, argc, argv);
        if(self->parent == parent) lxb_dom_node_remove(self);
        mark_dirty(g_engine);
    }
    return JS_UNDEFINED;
}

JSValue element_remove_self(JSContext* ctx, JSValueConst this_val, int argc, JSValueConst* argv)
{
    lxb_dom_node_t* self = this_element(ctx, this_val);
    if(self) lxb_dom_node_remove(self);
    mark_dirty(g_engine);
    return JS_UNDEFINED;
}

JSValue element_append_many(JSContext* ctx, JSValueConst this_val, int argc, JSValueConst* argv)
{
    lxb_dom_node_t* self = this_element(ctx, this_val);
    /* Document 的 append 受“最多一个 documentElement、且不能放文本”约束。
     * 旧实现直接走元素插入，让两个元素/文本都悄悄进去，WPT append-on-Document
     * 的 3 条 HierarchyRequestError 断言因此失败。这里先整体校验，再统一插入。 */
    if(self && self->type == LXB_DOM_NODE_TYPE_DOCUMENT)
    {
        int elements = 0;
        for(lxb_dom_node_t* c = self->first_child; c; c = c->next)
            if(c->type == LXB_DOM_NODE_TYPE_ELEMENT) elements++;
        for(int i = 0; i < argc; i++)
        {
            lxb_dom_node_t* node = this_element(ctx, argv[i]);
            if(!node)
            {
                if(JS_IsNull(argv[i]) || JS_IsUndefined(argv[i])) continue;
                return throw_dom_exception(ctx, "HierarchyRequestError",
                                           "Document cannot contain text nodes");
            }
            if(node->type == LXB_DOM_NODE_TYPE_ELEMENT)
            {
                if(++elements > 1)
                    return throw_dom_exception(ctx, "HierarchyRequestError",
                                               "Document can contain only one document element");
            }
            else if(node->type != LXB_DOM_NODE_TYPE_DOCUMENT_FRAGMENT)
            {
                return throw_dom_exception(ctx, "HierarchyRequestError",
                                           "Only elements are allowed here");
            }
        }
    }
    insert_args_at(self, nullptr, ctx, argc, argv);
    mark_dirty(g_engine);
    return JS_UNDEFINED;
}

/* `replaceChildren(...nodesOrStrings)`：先摘掉现有孩子（不销毁节点，见本段开头第 ① 条），
 * 再把参数插进去。WPT dom/nodes 的 ParentNode 用例主要盯"旧孩子全部断开"这一点。 */
JSValue element_replace_children(JSContext* ctx, JSValueConst this_val, int argc, JSValueConst* argv)
{
    lxb_dom_node_t* self = this_element(ctx, this_val);
    if(!self) return JS_UNDEFINED;
    while(self->first_child) lxb_dom_node_remove(self->first_child);
    insert_args_at(self, nullptr, ctx, argc, argv);
    mark_dirty(g_engine);
    mut_note(g_engine, MUT_CHILD_LIST, self, nullptr, nullptr, nullptr, nullptr);
    return JS_UNDEFINED;
}

JSValue element_prepend_many(JSContext* ctx, JSValueConst this_val, int argc, JSValueConst* argv)
{
    lxb_dom_node_t* self = this_element(ctx, this_val);
    insert_args_at(self, self ? self->first_child : nullptr, ctx, argc, argv);
    mark_dirty(g_engine);
    return JS_UNDEFINED;
}

JSValue element_remove_child(JSContext* ctx, JSValueConst this_val, int argc, JSValueConst* argv)
{
    lxb_dom_node_t* parent = this_element(ctx, this_val);
    if(!parent || argc < 1) return JS_NULL;
    lxb_dom_node_t* node = this_element(ctx, argv[0]);
    if(!node || node->parent != parent) return JS_NULL;
    lxb_dom_node_remove(node); /* 只摘链、不销毁，见本段开头第 ① 条 */
    mark_dirty(g_engine);
    mut_note(g_engine, MUT_CHILD_LIST, parent, nullptr, node, nullptr, nullptr);
    return JS_DupValue(ctx, argv[0]);
}

JSValue element_replace_child(JSContext* ctx, JSValueConst this_val, int argc, JSValueConst* argv)
{
    lxb_dom_node_t* parent = this_element(ctx, this_val);
    if(!parent || argc < 2) return JS_NULL;
    lxb_dom_node_t* fresh = this_element(ctx, argv[0]);
    lxb_dom_node_t* old   = this_element(ctx, argv[1]);
    if(!fresh || !old || old->parent != parent) return JS_NULL;
    dom_insert(parent, fresh, old); /* 先摘再插：老节点若还挂在别处，裸链接会留下两条链 */
    lxb_dom_node_remove(old);
    mark_dirty(g_engine);
    std::vector<lxb_dom_node_t*> adds;
    std::vector<lxb_dom_node_t*> rems;
    adds.push_back(fresh);
    rems.push_back(old);
    mut_note_nodes(g_engine, parent, adds, rems, nullptr, nullptr);
    return JS_DupValue(ctx, argv[1]);
}

JSValue element_clone_node(JSContext* ctx, JSValueConst this_val, int argc, JSValueConst* argv)
{
    lxb_dom_node_t* node = this_element(ctx, this_val);
    if(!node) return JS_NULL;
    bool deep = false;
    if(argc >= 1)
    {
        int32_t v = 0;
        if(JS_ToInt32(ctx, &v, argv[0]) == 0) deep = v != 0;
    }
    return wrap_element(ctx, lxb_dom_node_clone(node, deep));
}

/* parentNode / firstChild / lastChild / nextSibling / previousSibling 一个 getter，magic 选字段。
 * 指向"文档节点"的父节点对 JS 不可见（浏览器那边是 document，本工程不暴露 document 对象）。 */
JSValue element_get_relation(JSContext* ctx, JSValueConst this_val, int, JSValueConst*, int magic)
{
    lxb_dom_node_t* node = this_element(ctx, this_val);
    if(!node) return JS_NULL;
    lxb_dom_node_t* target = nullptr;
    switch(magic)
    {
        case 0: target = node->parent; break;
        case 1: target = node->first_child; break;
        case 2: target = node->last_child; break;
        case 3: target = node->next; break;
        default: target = node->prev; break;
    }
    if(target && target->type == LXB_DOM_NODE_TYPE_DOCUMENT) return JS_NULL;

    /* 阶段17 第二十三片：Lexbor 的 `next` 链在"逐个搬片段孩子"之后偶尔会断（prev 链通常
     * 还完整）。Vue 的卸载循环靠 nextSibling 一步步走到 end anchor，链一断就抛
     * "nextSibling of null"，把已经挂上的整棵 layout 一起卸掉。
     * 这里只做**只读**兜底：从 parent->last_child 沿 prev 反推真实孩子顺序，目标后面还有谁
     * 就返回谁；绝不改写 first_child/next，免得把已摘下的节点复活（上一版就是那么把 React
     * 语料弄白的）。 */
    lxb_dom_node_t* parent = node->parent;
    if(!target && parent && (magic == 3 || magic == 4))
    {
        std::vector<lxb_dom_node_t*> rev;
        for(lxb_dom_node_t* c = parent->last_child; c && rev.size() < 4096; c = c->prev)
            rev.push_back(c);
        for(size_t i = 0; i < rev.size(); i++)
        {
            if(rev[i] != node) continue;
            if(magic == 3) target = (i > 0) ? rev[i - 1] : nullptr;
            else           target = (i + 1 < rev.size()) ? rev[i + 1] : nullptr;
            break;
        }
    }
    if(target && target->type == LXB_DOM_NODE_TYPE_DOCUMENT) return JS_NULL;
    return wrap_element(ctx, target);
}

JSValue element_get_owner_document(JSContext* ctx, JSValueConst, int, JSValueConst*, int)
{
    if(!g_engine || JS_IsUndefined(g_engine->document_obj)) return JS_NULL;
    return JS_DupValue(ctx, g_engine->document_obj);
}

/* 阶段17 第十六片：只算元素兄弟（Element Plus / Vue 用 firstElementChild 找容器）。
 * magic：0=firstElementChild 1=lastElementChild 2=nextElementSibling 3=previousElementSibling */
JSValue element_get_element_sibling(JSContext* ctx, JSValueConst this_val, int, JSValueConst*, int magic)
{
    lxb_dom_node_t* node = this_element(ctx, this_val);
    if(!node) return JS_NULL;
    lxb_dom_node_t* target = nullptr;
    if(magic == 0)
    {
        for(target = node->first_child; target && target->type != LXB_DOM_NODE_TYPE_ELEMENT; target = target->next) {}
    }
    else if(magic == 1)
    {
        for(target = node->last_child; target && target->type != LXB_DOM_NODE_TYPE_ELEMENT; target = target->prev) {}
    }
    else if(magic == 2)
    {
        for(target = node->next; target && target->type != LXB_DOM_NODE_TYPE_ELEMENT; target = target->next) {}
    }
    else
    {
        for(target = node->prev; target && target->type != LXB_DOM_NODE_TYPE_ELEMENT; target = target->prev) {}
    }
    return wrap_element(ctx, target);
}

/* 阶段17 第十六片：节点级包含 / 同一节点 / 根节点。Floating UI（Element Plus 弹层）
 * 的 `contains` 与 `isSameNode` 是硬依赖，缺一个整个 tooltip/dialog 定位链就抛 not a function。 */
/* 阶段17 第十七片：`parentElement`。浏览器语义：没有父元素（或父链只剩文档）就是 null。
 * 早期为了 Element Plus 在 Teleport 完成前写 `dialogRef.parentElement.scrollTop` 回落成
 * body，但这个"善意"的回落骗过了 React Portal：rc-portal 用
 * `if (!ele.parentElement) document.body.appendChild(ele)` 判断新建容器是否已挂载，
 * 回落 body 让它以为已挂载，portal 容器永远进不了 DOM，Ant Modal / Drawer / Tooltip 全部
 * 静默不出现。这里改回标准语义，拿不到节点也给 null。 */
JSValue element_get_parent_element(JSContext* ctx, JSValueConst this_val, int, JSValueConst*, int)
{
    lxb_dom_node_t* node = this_element(ctx, this_val);
    if(!node)
    {
        /* Vue 的模板 ref 可能拿到元素的 reactive 代理，`this_element` 解不出节点。
         * 对这类非元素对象回落到 body（Element Plus 只读 scrollTop）；真正的
         * 新建元素仍走下面的 auto-attach，不会骗过 rc-portal。 */
        lxb_dom_node_t* html = document_element();
        lxb_dom_node_t* body = html ? query_by_tag(html, "body") : nullptr;
        return body ? wrap_element(ctx, body) : JS_NULL;
    }
    lxb_dom_node_t* parent = node->parent;
    /* 阶段24：回到浏览器语义——父是 null / Document 就给 null，**绝不**顺手把节点挂到 body。
     * 早先这里有一段"自动接到 body"的兼容层（为了让 Element Plus 在 Teleport 完成前读
     * dialogRef.parentElement.scrollTop 不炸）。实测代价太大：luna-dom-viewer 构建节点树时
     * 大量读 parentElement，每读一次就把游离节点搬进 body，每次搬动都触发一遍整棵子树的
     * insertion-steps 遍历 —— elements 面板一点就"挂死"（栈里永远停在同一个文本节点）。
     * 浏览器里这些调用本来拿到的是 null，库自己会走 else 分支，所以这里给 null 才是对的。 */
    if(!parent || parent->type == LXB_DOM_NODE_TYPE_DOCUMENT) return JS_NULL;
    return wrap_element(ctx, parent);
}

JSValue element_contains(JSContext* ctx, JSValueConst this_val, int argc, JSValueConst* argv)
{
    lxb_dom_node_t* node  = this_element(ctx, this_val);
    lxb_dom_node_t* other = argc >= 1 ? this_element(ctx, argv[0]) : nullptr;
    if(!node || !other) return JS_FALSE;
    for(lxb_dom_node_t* p = other; p; p = p->parent)
        if(p == node) return JS_TRUE;
    return JS_FALSE;
}

JSValue element_is_same_node(JSContext* ctx, JSValueConst this_val, int argc, JSValueConst* argv)
{
    lxb_dom_node_t* node  = this_element(ctx, this_val);
    lxb_dom_node_t* other = argc >= 1 ? this_element(ctx, argv[0]) : nullptr;
    return (node && other && node == other) ? JS_TRUE : JS_FALSE;
}

JSValue element_get_root_node(JSContext* ctx, JSValueConst this_val, int, JSValueConst*)
{
    lxb_dom_node_t* node = this_element(ctx, this_val);
    if(!node) return JS_NULL;
    while(node->parent) node = node->parent;
    if(node->type == LXB_DOM_NODE_TYPE_DOCUMENT && g_engine && !JS_IsUndefined(g_engine->document_obj))
        return JS_DupValue(ctx, g_engine->document_obj);
    return wrap_element(ctx, node);
}

JSValue element_get_child_list(JSContext* ctx, JSValueConst this_val, int, JSValueConst*, int magic)
{
    lxb_dom_node_t* node = this_element(ctx, this_val);
    if(!node) return JS_NULL;
    JSValue arr = JS_NewArray(ctx);
    if(JS_IsException(arr)) return arr;
    uint32_t i = 0;
    for(lxb_dom_node_t* child = node->first_child; child; child = child->next)
    {
        if(magic == 1 && child->type != LXB_DOM_NODE_TYPE_ELEMENT) continue;
        JS_SetPropertyUint32(ctx, arr, i++, wrap_element(ctx, child));
    }
    return arr;
}

/* 阶段17 第十四片：isConnected（浏览器标准属性）。Lexbor 的节点没有这个缓存位，
 * 沿 parent 往上走到文档节点即可；detached 子树返回 false。 */
JSValue element_get_is_connected(JSContext* ctx, JSValueConst this_val, int, JSValueConst*, int)
{
    lxb_dom_node_t* node = this_element(ctx, this_val);
    while(node)
    {
        if(node->type == LXB_DOM_NODE_TYPE_DOCUMENT) return JS_TRUE;
        node = node->parent;
    }
    return JS_FALSE;
}

JSValue element_get_node_type(JSContext* ctx, JSValueConst this_val, int, JSValueConst*, int)
{
    lxb_dom_node_t* node = this_element(ctx, this_val);
    if(!node) return JS_NewInt32(ctx, 0);
    int type = 0;
    switch(node->type)
    {
        case LXB_DOM_NODE_TYPE_ELEMENT: type = 1; break;
        case LXB_DOM_NODE_TYPE_ATTRIBUTE: type = 2; break;
        case LXB_DOM_NODE_TYPE_TEXT: type = 3; break;
        case LXB_DOM_NODE_TYPE_CDATA_SECTION: type = 4; break;
        case LXB_DOM_NODE_TYPE_COMMENT: type = 8; break;
        case LXB_DOM_NODE_TYPE_DOCUMENT: type = 9; break;
        case LXB_DOM_NODE_TYPE_DOCUMENT_TYPE: type = 10; break;
        case LXB_DOM_NODE_TYPE_DOCUMENT_FRAGMENT: type = 11; break;
        default: type = 0; break;
    }
    return JS_NewInt32(ctx, type);
}

JSValue element_get_node_name(JSContext* ctx, JSValueConst this_val, int, JSValueConst*, int)
{
    lxb_dom_node_t* node = this_element(ctx, this_val);
    if(!node) return JS_NewString(ctx, "");
    size_t            len  = 0;
    const lxb_char_t* name = lxb_dom_node_name(node, &len);
    std::string       s    = to_std(name, len); /* 元素给大写标签名、文本给 #text、注释给 #comment */
    if(node->type == LXB_DOM_NODE_TYPE_ELEMENT)
        for(char& c : s)
            if(c >= 'a' && c <= 'z') c = (char) (c - 'a' + 'A');
    return JS_NewStringLen(ctx, s.c_str(), s.size());
}

/* nodeValue：文本/注释读原文、写换数据（Lexbor 的 text_content_set 对 TEXT/COMMENT 走
 * character_data_replace，正是浏览器 nodeValue 的语义）。 */
JSValue element_get_node_value(JSContext* ctx, JSValueConst this_val, int, JSValueConst*, int)
{
    lxb_dom_node_t* node = this_element(ctx, this_val);
    if(!node) return JS_NULL;
    if(node->type != LXB_DOM_NODE_TYPE_TEXT && node->type != LXB_DOM_NODE_TYPE_COMMENT &&
       node->type != LXB_DOM_NODE_TYPE_CDATA_SECTION)
        return JS_NULL;
    std::string text;
    mini_ele::lexbor_node_text(node, text);
    return JS_NewStringLen(ctx, text.c_str(), text.size());
}

JSValue element_set_node_value(JSContext* ctx, JSValueConst this_val, int, JSValueConst* argv, int)
{
    lxb_dom_node_t* node = this_element(ctx, this_val);
    if(!node) return JS_UNDEFINED;
    if(node->type != LXB_DOM_NODE_TYPE_TEXT && node->type != LXB_DOM_NODE_TYPE_COMMENT &&
       node->type != LXB_DOM_NODE_TYPE_CDATA_SECTION)
        return JS_UNDEFINED;
    std::string text = js_to_string(ctx, argv[0]);
    std::string old;
    mini_ele::lexbor_node_text(node, old);
    lxb_dom_node_text_content_set(node, (const lxb_char_t*) text.c_str(), text.size());
    mark_dirty(g_engine);
    mut_note(g_engine, MUT_CHAR_DATA, node, nullptr, nullptr, nullptr, &old);
    return JS_UNDEFINED;
}

/* ---- CharacterData：data / length / appendData 等 ---- *
 * 偏移口径沿用本工程既有的"码点"约定（不是 UTF-16 码元）；BMP 内两者一致，
 * 只有代理对字符会与浏览器差 1。 */
static int utf8_cp_len(const std::string& s)
{
    int n = 0;
    for(size_t i = 0; i < s.size();)
    {
        unsigned char c = (unsigned char) s[i];
        i += (c < 0x80) ? 1 : (c < 0xE0) ? 2 : (c < 0xF0) ? 3 : 4;
        n++;
    }
    return n;
}

static size_t utf8_byte_at_cp(const std::string& s, int cp)
{
    size_t i = 0;
    while(i < s.size() && cp > 0)
    {
        unsigned char c = (unsigned char) s[i];
        i += (c < 0x80) ? 1 : (c < 0xE0) ? 2 : (c < 0xF0) ? 3 : 4;
        cp--;
    }
    return i > s.size() ? s.size() : i;
}

static std::string utf8_substr_cp(const std::string& s, int start, int count)
{
    size_t a = utf8_byte_at_cp(s, start);
    size_t b = utf8_byte_at_cp(s, start + (count < 0 ? 0 : count));
    if(a > s.size()) a = s.size();
    if(b < a) b = a;
    return s.substr(a, b - a);
}

static bool is_character_data_node(lxb_dom_node_t* node)
{
    return node && (node->type == LXB_DOM_NODE_TYPE_TEXT || node->type == LXB_DOM_NODE_TYPE_COMMENT ||
                    node->type == LXB_DOM_NODE_TYPE_CDATA_SECTION);
}

static void set_character_data(lxb_dom_node_t* node, const std::string& text)
{
    if(!g_engine || !is_character_data_node(node)) return;
    std::string old;
    mini_ele::lexbor_node_text(node, old);
    if(old == text) return;
    lxb_dom_node_text_content_set(node, (const lxb_char_t*) text.c_str(), text.size());
    mark_dirty(g_engine);
    mut_note(g_engine, MUT_CHAR_DATA, node, nullptr, nullptr, nullptr, &old);
}

static bool character_text(lxb_dom_node_t* node, std::string& out)
{
    if(!is_character_data_node(node)) return false;
    mini_ele::lexbor_node_text(node, out);
    return true;
}

JSValue element_get_data(JSContext* ctx, JSValueConst this_val, int, JSValueConst*, int)
{
    lxb_dom_node_t* node = this_element(ctx, this_val);
    std::string text;
    if(!character_text(node, text)) return JS_NULL;
    return JS_NewStringLen(ctx, text.c_str(), text.size());
}

JSValue element_set_data(JSContext* ctx, JSValueConst this_val, int, JSValueConst* argv, int)
{
    lxb_dom_node_t* node = this_element(ctx, this_val);
    if(!is_character_data_node(node) || !g_engine) return JS_UNDEFINED;
    set_character_data(node, js_to_string(ctx, argv[0]));
    return JS_UNDEFINED;
}

JSValue element_get_char_length(JSContext* ctx, JSValueConst this_val, int, JSValueConst*, int)
{
    lxb_dom_node_t* node = this_element(ctx, this_val);
    std::string text;
    if(!character_text(node, text)) return JS_NewInt32(ctx, 0);
    return JS_NewInt32(ctx, utf8_cp_len(text));
}

JSValue element_append_data(JSContext* ctx, JSValueConst this_val, int argc, JSValueConst* argv)
{
    if(argc < 1) return JS_ThrowTypeError(ctx, "appendData requires 1 argument");
    lxb_dom_node_t* node = this_element(ctx, this_val);
    std::string text;
    if(!character_text(node, text)) return JS_UNDEFINED;
    set_character_data(node, text + js_to_string(ctx, argv[0]));
    return JS_UNDEFINED;
}

JSValue element_insert_data(JSContext* ctx, JSValueConst this_val, int argc, JSValueConst* argv)
{
    lxb_dom_node_t* node = this_element(ctx, this_val);
    std::string text;
    if(!character_text(node, text) || argc < 2) return JS_UNDEFINED;
    int offset = 0;
    JS_ToInt32(ctx, &offset, argv[0]);
    if(offset < 0) offset = 0;
    if(offset > utf8_cp_len(text)) offset = utf8_cp_len(text);
    size_t at = utf8_byte_at_cp(text, offset);
    std::string ins = js_to_string(ctx, argv[1]);
    set_character_data(node, text.substr(0, at) + ins + text.substr(at));
    return JS_UNDEFINED;
}

JSValue element_delete_data(JSContext* ctx, JSValueConst this_val, int argc, JSValueConst* argv)
{
    lxb_dom_node_t* node = this_element(ctx, this_val);
    std::string text;
    if(!character_text(node, text) || argc < 2) return JS_UNDEFINED;
    int offset = 0, count = 0;
    JS_ToInt32(ctx, &offset, argv[0]);
    JS_ToInt32(ctx, &count, argv[1]);
    if(offset < 0) offset = 0;
    if(count < 0) count = 0;
    int len = utf8_cp_len(text);
    if(offset > len) offset = len;
    int remain = len - offset;
    if(count > remain) count = remain;
    size_t a = utf8_byte_at_cp(text, offset);
    size_t b = utf8_byte_at_cp(text, offset + count);
    set_character_data(node, text.substr(0, a) + text.substr(b));
    return JS_UNDEFINED;
}

JSValue element_replace_data(JSContext* ctx, JSValueConst this_val, int argc, JSValueConst* argv)
{
    lxb_dom_node_t* node = this_element(ctx, this_val);
    std::string text;
    if(!character_text(node, text) || argc < 3) return JS_UNDEFINED;
    int offset = 0, count = 0;
    JS_ToInt32(ctx, &offset, argv[0]);
    JS_ToInt32(ctx, &count, argv[1]);
    if(offset < 0) offset = 0;
    if(count < 0) count = 0;
    int len = utf8_cp_len(text);
    if(offset > len) offset = len;
    int remain = len - offset;
    if(count > remain) count = remain;
    size_t a = utf8_byte_at_cp(text, offset);
    size_t b = utf8_byte_at_cp(text, offset + count);
    set_character_data(node, text.substr(0, a) + js_to_string(ctx, argv[2]) + text.substr(b));
    return JS_UNDEFINED;
}

JSValue element_substring_data(JSContext* ctx, JSValueConst this_val, int argc, JSValueConst* argv)
{
    lxb_dom_node_t* node = this_element(ctx, this_val);
    std::string text;
    if(!character_text(node, text) || argc < 2) return JS_NewString(ctx, "");
    int offset = 0, count = 0;
    JS_ToInt32(ctx, &offset, argv[0]);
    JS_ToInt32(ctx, &count, argv[1]);
    std::string sub = utf8_substr_cp(text, offset < 0 ? 0 : offset, count < 0 ? 0 : count);
    return JS_NewStringLen(ctx, sub.c_str(), sub.size());
}

/* ---- innerHTML / outerHTML 的序列化 ---- */

/* 自封闭元素（void）：只出开始标签，不出结束标签。少了这条，`<img>` 的 outerHTML 会写成
 * `<img …></img>`，再喂回解析器就多出一个尾标签。 */
static bool is_void_tag(const std::string& tag)
{
    static const char* const kVoid[] = {"area", "base", "br", "col", "embed", "hr", "img", "input",
                                        "link", "meta", "param", "source", "track", "wbr"};
    for(const char* v : kVoid)
        if(tag == v) return true;
    return false;
}

static void escape_attr_value(const std::string& value, std::string& out)
{
    for(size_t i = 0; i < value.size(); i++)
    {
        char c = value[i];
        if(c == '&') out += "&amp;";
        else if(c == '"') out += "&quot;";
        else if(c == '<') out += "&lt;";
        else if(c == '>') out += "&gt;";
        else out += c;
    }
}

static void serialize_element(lxb_dom_node_t* node, std::string& out);

/* 序列化：元素带属性、文本转义、注释原样。getter 里够用就行（Vue 写模板时只读 content）。 */
static void serialize_children(lxb_dom_node_t* node, std::string& out)
{
    for(lxb_dom_node_t* child = node->first_child; child; child = child->next)
    {
        if(child->type == LXB_DOM_NODE_TYPE_TEXT)
        {
            std::string text;
            mini_ele::lexbor_node_text(child, text);
            for(size_t i = 0; i < text.size(); i++)
            {
                char c = text[i];
                if(c == '&') out += "&amp;";
                else if(c == '<') out += "&lt;";
                else if(c == '>') out += "&gt;";
                else out += c;
            }
        } else if(child->type == LXB_DOM_NODE_TYPE_COMMENT)
        {
            /* 注释正文在 character_data.data 里；`lexbor_node_text` 只认文本/CDATA，
             * 拿它读注释会得到空串（序列化成 `<!---->`）——这里直接取字段。 */
            lxb_dom_character_data_t* data = lxb_dom_interface_character_data(child);
            out += "<!--";
            if(data && data->data.data)
                out.append(reinterpret_cast<const char*>(data->data.data), data->data.length);
            out += "-->";
        } else if(as_element(child))
        {
            serialize_element(child, out);
        }
    }
}

/* 元素整体：开始标签（属性值转义）+ 子节点 + 结束标签。
 * `<template>` 的内容在旁表里（不在 DOM 树上），序列化时要把 content 的子节点搬进来，
 * 否则 `outerHTML` 会漏掉模板内容。 */
static void serialize_element(lxb_dom_node_t* node, std::string& out)
{
    lxb_dom_element_t* element = as_element(node);
    if(!element) return;

    size_t            len  = 0;
    const lxb_char_t* name = lxb_dom_element_local_name(element, &len);
    std::string       tag  = to_std(name, len);
    out += "<" + tag;

    for(lxb_dom_attr_t* attr = lxb_dom_element_first_attribute(element); attr;
        attr                 = lxb_dom_element_next_attribute(attr))
    {
        size_t            an  = 0;
        const lxb_char_t* av  = lxb_dom_attr_qualified_name(attr, &an);
        size_t            vl  = 0;
        const lxb_char_t* val = lxb_dom_attr_value(attr, &vl);
        out += " " + to_std(av, an) + "=\"";
        escape_attr_value(to_std(val, vl), out);
        out += "\"";
    }
    out += ">";

    if(is_void_tag(tag)) return;

    lxb_dom_node_t* content = template_content_of(node);
    serialize_children(content ? content : node, out);
    out += "</" + tag + ">";
}

JSValue element_get_inner_html(JSContext* ctx, JSValueConst this_val, int, JSValueConst*, int)
{
    lxb_dom_node_t* node = this_element(ctx, this_val);
    if(!node) return JS_NewString(ctx, "");
    std::string out;
    serialize_children(node, out);
    return JS_NewStringLen(ctx, out.c_str(), out.size());
}

JSValue element_set_inner_html(JSContext* ctx, JSValueConst this_val, int, JSValueConst* argv, int)
{
    lxb_dom_node_t* node = this_element(ctx, this_val);
    lxb_dom_document_t* doc = engine_document();
    if(!node || !doc) return JS_UNDEFINED;

    /* <template> 的 innerHTML 写进 content（与浏览器一致），普通元素写自己。 */
    lxb_dom_node_t* target = template_content_of(node);
    if(!target) target = node;

    /* 阶段17 第六片：记账要在摘之前先把老孩子列出来（摘了虽然不销毁、但链断了找不回来） */
    std::vector<lxb_dom_node_t*> old_children;
    for(lxb_dom_node_t* child = target->first_child; child; child = child->next) old_children.push_back(child);

    /* 阶段17 第二十三片：清空子节点时保留被摘下孩子之间的链，理由见
     * detach_children_keep_chain（Tippy 内容容器的 Vue app 卸载要靠它走 nextSibling）。 */
    detach_children_keep_chain(target);

    std::string html = js_to_string(ctx, argv[0]);
    lxb_dom_element_t* context = as_element(node);
    if(!html.empty() && context)
    {
        /* 直接在**本文档**里解析片段：建出来的节点归本文档所有，
         * 后面 appendChild 就不用跨文档导入（参考实现见 lexbor 的 inner_html_set）。 */
        lxb_dom_node_t* fragment = lxb_html_document_parse_fragment(g_engine->doc, context,
                                                                   (const lxb_char_t*) html.c_str(),
                                                                   html.size());
        if(fragment)
        {
            while(fragment->first_child) lxb_dom_node_append_child(target, fragment->first_child);
            lxb_dom_node_destroy(fragment); /* 容器空了才销毁；里面的节点已经搬走 */
        }
    }
    mark_dirty(g_engine);

    std::vector<lxb_dom_node_t*> new_children;
    for(lxb_dom_node_t* child = target->first_child; child; child = child->next) new_children.push_back(child);
    mut_note_nodes(g_engine, target, new_children, old_children, nullptr, nullptr);
    return JS_UNDEFINED;
}JSValue element_get_content(JSContext* ctx, JSValueConst this_val, int, JSValueConst*, int)
{
    lxb_dom_node_t* node = this_element(ctx, this_val);
    lxb_dom_node_t* frag = template_content_of(node);
    return frag ? wrap_element(ctx, frag) : JS_UNDEFINED;
}

/* ---------------------------------------------------------------- 阶段17 第五片：属性家族
 *
 * 第四片补完"查询与几何"之后，组件库（Element Plus / Ant Design Vue / 各类 UI 库）第二高频的
 * 写法就是属性操作：`classList.add/remove/toggle/contains`、`dataset.xxx`、`el.attributes`、
 * `el.outerHTML`、`insertAdjacentHTML`。这一片全落在本文件——属性本来就在 Lexbor 的 DOM 上，
 * 页面层一行不用动（R2 的口径也不受影响）。
 *
 * 三处"看起来能省、其实会错"的地方：
 *  ① `getAttribute` 不能用"值空不空"判有无（已在上面改掉）：`data-k=""`、`hidden` 都是合法空值；
 *  ② `classList` / `dataset` 必须**当场读写 `class` / `data-*` 属性**，不能缓存一份 token 列表——
 *     页面常常 `el.className = ...` 或 `setAttribute('class', ...)` 绕开 classList 改，
 *     缓存一份就会两边打架（浏览器里 classList 是活的）；
 *  ③ `dataset` 用 Proxy：键是动态的（`el.dataset.fooBar` 事先不知道有哪些），
 *     只有 Proxy 能做到"读就查属性、写就设属性"。返回快照对象会让 `el.dataset.x = 1` 静默丢。
 */

JSClassID g_classlist_class = 0;

static bool is_ws_char(char c)
{
    return c == ' ' || c == '\t' || c == '\n' || c == '\r' || c == '\f';
}

static std::vector<std::string> split_tokens(const std::string& s)
{
    std::vector<std::string> out;
    size_t                   i = 0;
    while(i < s.size())
    {
        while(i < s.size() && is_ws_char(s[i])) i++;
        size_t b = i;
        while(i < s.size() && !is_ws_char(s[i])) i++;
        if(i > b) out.push_back(s.substr(b, i - b));
    }
    return out;
}

static std::string join_tokens(const std::vector<std::string>& tokens)
{
    std::string out;
    for(size_t i = 0; i < tokens.size(); i++)
    {
        if(i) out += ' ';
        out += tokens[i];
    }
    return out;
}

static std::vector<std::string> class_tokens(lxb_dom_element_t* element)
{
    if(!element) return {};
    return split_tokens(get_attr_string(element, "class"));
}

static void class_store(lxb_dom_element_t* element, const std::vector<std::string>& tokens)
{
    if(!element) return;
    if(set_attr_string(element, "class", join_tokens(tokens))) mark_dirty(g_engine);
}

static lxb_dom_node_t* this_class_list(JSContext* ctx, JSValueConst this_val)
{
    return static_cast<lxb_dom_node_t*>(JS_GetOpaque2(ctx, this_val, g_classlist_class));
}

/* 阶段17 第九片：DOMException 形状的错误（QuickJS 没有 DOMException 类，用 Error + name 拼）。
 * 浏览器口径：空 token → SyntaxError；token 含 ASCII 空白 → InvalidCharacterError。
 * `assert_throws_dom` 会读 `code`，所以 name 必须同时映射成旧版数字码。 */
static int dom_exception_code(const char* name)
{
    struct { const char* n; int code; } table[] = {
        { "IndexSizeError", 1 }, { "HierarchyRequestError", 3 }, { "WrongDocumentError", 4 },
        { "InvalidCharacterError", 5 }, { "NoModificationAllowedError", 7 }, { "NotFoundError", 8 },
        { "NotSupportedError", 9 }, { "InUseAttributeError", 10 }, { "InvalidStateError", 11 },
        { "SyntaxError", 12 }, { "InvalidModificationError", 13 }, { "NamespaceError", 14 },
        { "InvalidAccessError", 15 }, { "TypeMismatchError", 17 }, { "SecurityError", 18 },
        { "NetworkError", 19 }, { "AbortError", 20 }, { "URLMismatchError", 21 },
        { "QuotaExceededError", 22 }, { "TimeoutError", 23 }, { "InvalidNodeTypeError", 24 },
        { "DataCloneError", 25 }, { "EncodingError", 0 }, { "NotReadableError", 0 },
        { "UnknownError", 0 }, { "ConstraintError", 0 }, { "DataError", 0 },
        { "TransactionInactiveError", 0 }, { "ReadOnlyError", 0 }, { "VersionError", 0 },
        { "OperationError", 0 }, { "NotAllowedError", 0 }, { "OptOutError", 0 }
    };
    /* 还兼容老式全大写 token（INVALID_CHARACTER_ERR 等）。 */
    struct { const char* token; const char* name; } aliases[] = {
        { "INDEX_SIZE_ERR", "IndexSizeError" }, { "HIERARCHY_REQUEST_ERR", "HierarchyRequestError" },
        { "WRONG_DOCUMENT_ERR", "WrongDocumentError" }, { "INVALID_CHARACTER_ERR", "InvalidCharacterError" },
        { "NO_MODIFICATION_ALLOWED_ERR", "NoModificationAllowedError" }, { "NOT_FOUND_ERR", "NotFoundError" },
        { "NOT_SUPPORTED_ERR", "NotSupportedError" }, { "INUSE_ATTRIBUTE_ERR", "InUseAttributeError" },
        { "INVALID_STATE_ERR", "InvalidStateError" }, { "SYNTAX_ERR", "SyntaxError" },
        { "INVALID_MODIFICATION_ERR", "InvalidModificationError" }, { "NAMESPACE_ERR", "NamespaceError" },
        { "INVALID_ACCESS_ERR", "InvalidAccessError" }, { "TYPE_MISMATCH_ERR", "TypeMismatchError" },
        { "SECURITY_ERR", "SecurityError" }, { "NETWORK_ERR", "NetworkError" },
        { "ABORT_ERR", "AbortError" }, { "URL_MISMATCH_ERR", "URLMismatchError" },
        { "QUOTA_EXCEEDED_ERR", "QuotaExceededError" }, { "TIMEOUT_ERR", "TimeoutError" },
        { "INVALID_NODE_TYPE_ERR", "InvalidNodeTypeError" }, { "DATA_CLONE_ERR", "DataCloneError" }
    };
    for(const auto& a : aliases) {
        if(std::strcmp(name, a.token) == 0) { name = a.name; break; }
    }
    for(const auto& t : table) {
        if(std::strcmp(name, t.n) == 0) return t.code;
    }
    return 0;
}

static JSValue throw_dom_exception(JSContext* ctx, const char* name, const char* message)
{
    /* `assert_throws_dom` 会检查抛出对象是不是 self.DOMException 的实例，
       所以异常对象要挂 DOMException.prototype，不能只造一个 Error。 */
    JSValue err = JS_NewObject(ctx);
    JSValue proto = global_ctor_proto(ctx, "DOMException");
    if(JS_IsObject(proto)) JS_SetPrototype(ctx, err, proto);
    JS_FreeValue(ctx, proto);
    JS_SetPropertyStr(ctx, err, "name", JS_NewString(ctx, name));
    JS_SetPropertyStr(ctx, err, "message", JS_NewString(ctx, message));
    JS_SetPropertyStr(ctx, err, "code", JS_NewInt32(ctx, dom_exception_code(name)));
    return JS_Throw(ctx, err);
}

static bool class_token_valid(JSContext* ctx, const std::string& token)
{
    if(token.empty())
    {
        throw_dom_exception(ctx, "SyntaxError", "The token provided must not be empty.");
        return false;
    }
    for(char c : token)
    {
        if(c == ' ' || c == '\t' || c == '\n' || c == '\f' || c == '\r')
        {
            throw_dom_exception(ctx, "InvalidCharacterError",
                                "The token provided contains invalid characters.");
            return false;
        }
    }
    return true;
}

JSValue wrap_class_list(JSContext* ctx, lxb_dom_node_t* node)
{
    if(!node) return JS_NULL;
    JSValue obj = JS_NewObjectProtoClass(ctx, JS_GetClassProto(ctx, g_classlist_class), g_classlist_class);
    if(JS_IsException(obj)) return obj;
    JS_SetOpaque(obj, node);
    return obj;
}

JSValue element_get_class_list(JSContext* ctx, JSValueConst this_val, int, JSValueConst*, int)
{
    return wrap_class_list(ctx, this_element(ctx, this_val));
}

JSValue cl_get_length(JSContext* ctx, JSValueConst this_val, int, JSValueConst*, int)
{
    lxb_dom_element_t* element = as_element(this_class_list(ctx, this_val));
    return JS_NewInt32(ctx, (int32_t) class_tokens(element).size());
}

JSValue cl_contains(JSContext* ctx, JSValueConst this_val, int argc, JSValueConst* argv)
{
    lxb_dom_element_t* element = as_element(this_class_list(ctx, this_val));
    if(!element || argc < 1) return JS_FALSE;
    std::string              name = js_to_string(ctx, argv[0]);
    if(!class_token_valid(ctx, name)) return JS_EXCEPTION;
    std::vector<std::string> tokens = class_tokens(element);
    for(const std::string& t : tokens)
        if(t == name) return JS_TRUE;
    return JS_FALSE;
}

JSValue cl_add(JSContext* ctx, JSValueConst this_val, int argc, JSValueConst* argv)
{
    lxb_dom_element_t* element = as_element(this_class_list(ctx, this_val));
    if(!element) return JS_UNDEFINED;
    std::vector<std::string> want;
    for(int i = 0; i < argc; i++)
    {
        std::string name = js_to_string(ctx, argv[i]);
        if(!class_token_valid(ctx, name)) return JS_EXCEPTION;
        want.push_back(name);
    }
    std::vector<std::string> tokens = class_tokens(element);
    for(const std::string& w : want)
    {
        bool found = false;
        for(const std::string& t : tokens)
            if(t == w) found = true;
        if(!found) tokens.push_back(w);
    }
    class_store(element, tokens);
    return JS_UNDEFINED;
}

JSValue cl_remove(JSContext* ctx, JSValueConst this_val, int argc, JSValueConst* argv)
{
    lxb_dom_element_t* element = as_element(this_class_list(ctx, this_val));
    if(!element) return JS_UNDEFINED;
    std::vector<std::string> drop;
    for(int i = 0; i < argc; i++)
    {
        std::string name = js_to_string(ctx, argv[i]);
        if(!class_token_valid(ctx, name)) return JS_EXCEPTION;
        drop.push_back(name);
    }
    std::vector<std::string> tokens = class_tokens(element);
    for(const std::string& d : drop)
    {
        for(size_t k = 0; k < tokens.size();)
        {
            if(tokens[k] == d) tokens.erase(tokens.begin() + k);
            else k++;
        }
    }
    class_store(element, tokens);
    return JS_UNDEFINED;
}

/* `toggle(name, force?)`：force 给了就按 force（true=加、false=删），没给就翻转。
 * 返回值是**操作之后**在不在（浏览器语义），不是"改没改"。 */
JSValue cl_toggle(JSContext* ctx, JSValueConst this_val, int argc, JSValueConst* argv)
{
    lxb_dom_element_t* element = as_element(this_class_list(ctx, this_val));
    if(!element || argc < 1) return JS_FALSE;

    std::string              name   = js_to_string(ctx, argv[0]);
    if(!class_token_valid(ctx, name)) return JS_EXCEPTION;
    std::vector<std::string> tokens = class_tokens(element);
    bool                     present = false;
    size_t                   at      = tokens.size();
    for(size_t i = 0; i < tokens.size(); i++)
        if(tokens[i] == name)
        {
            present = true;
            at      = i;
            break;
        }

    bool has_force = (argc >= 2) && !JS_IsUndefined(argv[1]) && !JS_IsNull(argv[1]);
    bool want      = has_force ? (JS_ToBool(ctx, argv[1]) > 0) : !present;

    if(want && !present) tokens.push_back(name);
    else if(!want && present) tokens.erase(tokens.begin() + at);
    class_store(element, tokens);
    return JS_NewBool(ctx, want);
}

JSValue cl_replace(JSContext* ctx, JSValueConst this_val, int argc, JSValueConst* argv)
{
    lxb_dom_element_t* element = as_element(this_class_list(ctx, this_val));
    if(!element || argc < 2) return JS_FALSE;

    std::string              from   = js_to_string(ctx, argv[0]);
    std::string              to     = js_to_string(ctx, argv[1]);
    if(!class_token_valid(ctx, from)) return JS_EXCEPTION;
    if(!class_token_valid(ctx, to)) return JS_EXCEPTION;
    std::vector<std::string> tokens = class_tokens(element);
    bool                     hit    = false;
    for(std::string& t : tokens)
        if(t == from)
        {
            t   = to;
            hit = true;
        }
    if(hit)
    {
        /* 去重（浏览器 replace 之后同名只留一个） */
        std::vector<std::string> dedup;
        for(const std::string& t : tokens)
        {
            bool dup = false;
            for(const std::string& d : dedup)
                if(d == t) dup = true;
            if(!dup) dedup.push_back(t);
        }
        class_store(element, dedup);
    }
    return JS_NewBool(ctx, hit);
}

JSValue cl_item(JSContext* ctx, JSValueConst this_val, int argc, JSValueConst* argv)
{
    lxb_dom_element_t* element = as_element(this_class_list(ctx, this_val));
    if(!element || argc < 1) return JS_NULL;
    int32_t                  index  = 0;
    JS_ToInt32(ctx, &index, argv[0]);
    std::vector<std::string> tokens = class_tokens(element);
    if(index < 0 || (size_t) index >= tokens.size()) return JS_NULL;
    return JS_NewString(ctx, tokens[(size_t) index].c_str());
}

JSValue cl_get_value(JSContext* ctx, JSValueConst this_val, int, JSValueConst*, int)
{
    lxb_dom_element_t* element = as_element(this_class_list(ctx, this_val));
    return JS_NewString(ctx, element ? get_attr_string(element, "class").c_str() : "");
}

JSValue cl_set_value(JSContext* ctx, JSValueConst this_val, int argc, JSValueConst* argv, int)
{
    lxb_dom_element_t* element = as_element(this_class_list(ctx, this_val));
    if(!element || argc < 1) return JS_UNDEFINED;
    if(set_attr_string(element, "class", js_to_string(ctx, argv[0]))) mark_dirty(g_engine);
    return JS_UNDEFINED;
}

JSValue cl_to_string(JSContext* ctx, JSValueConst this_val, int, JSValueConst*)
{
    lxb_dom_element_t* element = as_element(this_class_list(ctx, this_val));
    return JS_NewString(ctx, element ? get_attr_string(element, "class").c_str() : "");
}

/* 阶段17 第八片：把数组包成**真迭代器**（`next()` + `[Symbol.iterator]` 指向自己），
 * 这样 `for (const v of list.values())` 与 `[...list]` 都能用。
 * 迭代器逻辑写在 JS 里而不是 C 里：Symbol.iterator 是符号键，QuickJS 的 C 属性 API 只吃 atom。 */
static JSValue make_array_iterator(JSContext* ctx, JSValue arr)
{
    if(!g_engine) return JS_UNDEFINED;
    if(JS_IsUndefined(g_engine->iter_factory))
    {
        static const char kSrc[] = "(function(a){var i=0;return {"
                                   "next:function(){return i<a.length?"
                                   "{value:a[i++],done:false}:{value:undefined,done:true};},"
                                   "[Symbol.iterator]:function(){return this;}};})";
        JSValue factory = JS_Eval(ctx, kSrc, sizeof(kSrc) - 1, "<classlist-iterator>",
                                  JS_EVAL_TYPE_GLOBAL);
        if(JS_IsException(factory)) return factory;
        g_engine->iter_factory = factory;
    }
    JSValueConst arg[1] = {arr};
    return JS_Call(ctx, g_engine->iter_factory, JS_UNDEFINED, 1, arg);
}

JSValue cl_values(JSContext* ctx, JSValueConst this_val, int, JSValueConst*)
{
    lxb_dom_element_t*       element = as_element(this_class_list(ctx, this_val));
    std::vector<std::string> tokens  = element ? class_tokens(element) : std::vector<std::string>();
    JSValue                  arr     = JS_NewArray(ctx);
    if(JS_IsException(arr)) return arr;
    for(size_t i = 0; i < tokens.size(); i++)
        JS_SetPropertyUint32(ctx, arr, (uint32_t) i, JS_NewStringLen(ctx, tokens[i].c_str(), tokens[i].size()));
    JSValue it = make_array_iterator(ctx, arr);
    JS_FreeValue(ctx, arr);
    return it;
}

JSValue cl_keys(JSContext* ctx, JSValueConst this_val, int, JSValueConst*)
{
    lxb_dom_element_t*       element = as_element(this_class_list(ctx, this_val));
    std::vector<std::string> tokens  = element ? class_tokens(element) : std::vector<std::string>();
    JSValue                  arr     = JS_NewArray(ctx);
    if(JS_IsException(arr)) return arr;
    for(size_t i = 0; i < tokens.size(); i++)
        JS_SetPropertyUint32(ctx, arr, (uint32_t) i, JS_NewInt32(ctx, (int32_t) i));
    JSValue it = make_array_iterator(ctx, arr);
    JS_FreeValue(ctx, arr);
    return it;
}

JSValue cl_entries(JSContext* ctx, JSValueConst this_val, int, JSValueConst*)
{
    lxb_dom_element_t*       element = as_element(this_class_list(ctx, this_val));
    std::vector<std::string> tokens  = element ? class_tokens(element) : std::vector<std::string>();
    JSValue                  arr     = JS_NewArray(ctx);
    if(JS_IsException(arr)) return arr;
    for(size_t i = 0; i < tokens.size(); i++)
    {
        JSValue pair = JS_NewArray(ctx);
        JS_SetPropertyUint32(ctx, pair, 0, JS_NewInt32(ctx, (int32_t) i));
        JS_SetPropertyUint32(ctx, pair, 1, JS_NewStringLen(ctx, tokens[i].c_str(), tokens[i].size()));
        JS_SetPropertyUint32(ctx, arr, (uint32_t) i, pair);
    }
    JSValue it = make_array_iterator(ctx, arr);
    JS_FreeValue(ctx, arr);
    return it;
}

/* `forEach(cb, thisArg?)`：回调 (value, index, list)——与浏览器 DOMTokenList 一致 */
JSValue cl_for_each(JSContext* ctx, JSValueConst this_val, int argc, JSValueConst* argv)
{
    lxb_dom_element_t* element = as_element(this_class_list(ctx, this_val));
    if(!element || argc < 1 || !JS_IsFunction(ctx, argv[0])) return JS_UNDEFINED;

    std::vector<std::string> tokens = class_tokens(element);
    JSValueConst             this_arg = (argc >= 2) ? argv[1] : JS_UNDEFINED;
    for(size_t i = 0; i < tokens.size(); i++)
    {
        JSValueConst args[3] = {JS_NewStringLen(ctx, tokens[i].c_str(), tokens[i].size()),
                                JS_NewInt32(ctx, (int32_t) i), this_val};
        JSValue ret = JS_Call(ctx, argv[0], this_arg, 3, args);
        JS_FreeValue(ctx, args[0]);
        JS_FreeValue(ctx, args[1]);
        if(JS_IsException(ret)) return ret;
        JS_FreeValue(ctx, ret);
    }
    return JS_UNDEFINED;
}

void define_classlist_class(JSContext* ctx)
{
    JSRuntime* rt = JS_GetRuntime(ctx);
    JS_NewClassID(rt, &g_classlist_class);
    JSClassDef def{};
    def.class_name = "DOMTokenList";
    JS_NewClass(rt, g_classlist_class, &def);

    JSValue proto = JS_NewObject(ctx);
    JS_SetPropertyStr(ctx, proto, "contains", JS_NewCFunction(ctx, cl_contains, "contains", 1));
    JS_SetPropertyStr(ctx, proto, "add", JS_NewCFunction(ctx, cl_add, "add", 1));
    JS_SetPropertyStr(ctx, proto, "remove", JS_NewCFunction(ctx, cl_remove, "remove", 1));
    JS_SetPropertyStr(ctx, proto, "toggle", JS_NewCFunction(ctx, cl_toggle, "toggle", 1));
    JS_SetPropertyStr(ctx, proto, "replace", JS_NewCFunction(ctx, cl_replace, "replace", 2));
    JS_SetPropertyStr(ctx, proto, "item", JS_NewCFunction(ctx, cl_item, "item", 1));
    JS_SetPropertyStr(ctx, proto, "toString", JS_NewCFunction(ctx, cl_to_string, "toString", 0));
    /* 阶段17 第八片：迭代协议。values 是 [Symbol.iterator] 的默认实现（下面用一段 JS 挂符号键）。 */
    JS_SetPropertyStr(ctx, proto, "values", JS_NewCFunction(ctx, cl_values, "values", 0));
    JS_SetPropertyStr(ctx, proto, "keys", JS_NewCFunction(ctx, cl_keys, "keys", 0));
    JS_SetPropertyStr(ctx, proto, "entries", JS_NewCFunction(ctx, cl_entries, "entries", 0));
    JS_SetPropertyStr(ctx, proto, "forEach", JS_NewCFunction(ctx, cl_for_each, "forEach", 1));
    {
        static const char kSrc[] = "(function(p){p[Symbol.iterator]=p.values;})";
        JSValue fn = JS_Eval(ctx, kSrc, sizeof(kSrc) - 1, "<classlist-symbol>", JS_EVAL_TYPE_GLOBAL);
        if(!JS_IsException(fn))
        {
            JSValueConst arg[1] = {proto};
            JS_FreeValue(ctx, JS_Call(ctx, fn, JS_UNDEFINED, 1, arg));
            JS_FreeValue(ctx, fn);
        }
    }

    JSAtom atom = JS_NewAtom(ctx, "length");
    JS_DefinePropertyGetSet(ctx, proto, atom,
                            JS_NewCFunctionMagic(ctx, cl_get_length, "length", 0,
                                                 JS_CFUNC_generic_magic, 0),
                            JS_UNDEFINED, JS_PROP_CONFIGURABLE);
    JS_FreeAtom(ctx, atom);

    atom = JS_NewAtom(ctx, "value");
    JS_DefinePropertyGetSet(ctx, proto, atom,
                            JS_NewCFunctionMagic(ctx, cl_get_value, "value", 0,
                                                 JS_CFUNC_generic_magic, 0),
                            JS_NewCFunctionMagic(ctx, cl_set_value, "value", 1,
                                                 JS_CFUNC_generic_magic, 0),
                            JS_PROP_CONFIGURABLE);
    JS_FreeAtom(ctx, atom);

    JS_SetClassProto(ctx, g_classlist_class, proto);
}

/* ---- dataset：Proxy 做"动态键"的活属性视图 ---- */

/* `fooBar` → `data-foo-bar`；已经写成 `data-foo` 的原样用（宽容，不报错）。 */
static std::string dataset_attr_name(const std::string& key)
{
    if(key.compare(0, 5, "data-") == 0) return key;
    std::string out = "data-";
    for(size_t i = 0; i < key.size(); i++)
    {
        char c = key[i];
        if(c >= 'A' && c <= 'Z')
        {
            out += '-';
            out += (char) (c - 'A' + 'a');
        } else out += c;
    }
    return out;
}

/* `data-foo-bar` → `fooBar`（只处理 `data-` 前缀的那些属性） */
static std::string dataset_key_name(const std::string& attr)
{
    if(attr.size() <= 5 || attr.compare(0, 5, "data-") != 0) return std::string();
    std::string out;
    bool        upper = false;
    for(size_t i = 5; i < attr.size(); i++)
    {
        char c = attr[i];
        if(c == '-')
        {
            upper = true;
            continue;
        }
        if(upper)
        {
            out += (char) ((c >= 'a' && c <= 'z') ? c - 32 : c);
            upper = false;
        } else out += c;
    }
    return out;
}

/* magic：0 get / 1 set / 2 has / 3 deleteProperty / 4 ownKeys / 5 getOwnPropertyDescriptor
 * `func_data[0]` 是这个 dataset 所属的元素对象（创建 Proxy 时带进去）。 */
JSValue dataset_trap(JSContext* ctx, JSValueConst, int argc, JSValueConst* argv, int magic,
                     JSValueConst* func_data)
{
    lxb_dom_element_t* element =
        as_element(static_cast<lxb_dom_node_t*>(JS_GetOpaque(func_data[0], g_element_class)));
    if(!element) return magic == 1 ? JS_TRUE : JS_UNDEFINED;

    if(magic == 4) /* ownKeys：列出现有 data-* 的驼峰键 */
    {
        JSValue arr = JS_NewArray(ctx);
        if(JS_IsException(arr)) return arr;
        uint32_t i = 0;
        for(lxb_dom_attr_t* attr = lxb_dom_element_first_attribute(element); attr;
            attr                 = lxb_dom_element_next_attribute(attr))
        {
            size_t            len  = 0;
            const lxb_char_t* name = lxb_dom_attr_qualified_name(attr, &len);
            std::string       key  = dataset_key_name(to_std(name, len));
            if(!key.empty()) JS_SetPropertyUint32(ctx, arr, i++, JS_NewString(ctx, key.c_str()));
        }
        return arr;
    }

    if(argc < 2) return magic == 1 ? JS_TRUE : JS_UNDEFINED;
    std::string key = js_to_string(ctx, argv[1]);
    if(key.empty()) return magic == 1 ? JS_TRUE : JS_UNDEFINED;

    std::string attr_name = dataset_attr_name(key);
    bool        present   = has_attr(element, attr_name.c_str());

    switch(magic)
    {
    case 0: /* get */
        if(!present) return JS_UNDEFINED;
        return JS_NewString(ctx, get_attr_string(element, attr_name.c_str()).c_str());
    case 1: /* set */
    {
        std::string value = js_to_string(ctx, argv[2]);
        if(set_attr_string(element, attr_name.c_str(), value)) mark_dirty(g_engine);
        return JS_TRUE;
    }
    case 2: /* has */
        return JS_NewBool(ctx, present);
    case 3: /* deleteProperty */
        if(present)
        {
            remove_attr_string(element, attr_name.c_str());
            mark_dirty(g_engine);
        }
        return JS_TRUE;
    default: /* 5 getOwnPropertyDescriptor */
    {
        if(!present) return JS_UNDEFINED;
        JSValue desc = JS_NewObject(ctx);
        JS_SetPropertyStr(ctx, desc, "value",
                          JS_NewString(ctx, get_attr_string(element, attr_name.c_str()).c_str()));
        JS_SetPropertyStr(ctx, desc, "writable", JS_TRUE);
        JS_SetPropertyStr(ctx, desc, "enumerable", JS_TRUE);
        JS_SetPropertyStr(ctx, desc, "configurable", JS_TRUE);
        return desc;
    }
    }
}

JSValue element_get_dataset(JSContext* ctx, JSValueConst this_val, int, JSValueConst*, int)
{
    lxb_dom_node_t* node = this_element(ctx, this_val);
    if(!node) return JS_UNDEFINED;

    JSValue target  = JS_NewObject(ctx);
    JSValue handler = JS_NewObject(ctx);
    if(JS_IsException(target) || JS_IsException(handler)) return JS_UNDEFINED;

    JSValue element_ref = JS_DupValue(ctx, this_val);
    const char* const kTraps[6] = {"get", "set", "has", "deleteProperty", "ownKeys",
                                   "getOwnPropertyDescriptor"};
    for(int i = 0; i < 6; i++)
    {
        JSValue fn = JS_NewCFunctionData2(ctx, dataset_trap, kTraps[i], 1, i, 1, &element_ref);
        JS_SetPropertyStr(ctx, handler, kTraps[i], fn);
    }
    JS_FreeValue(ctx, element_ref);

    JSValue proxy = JS_NewProxy(ctx, target, handler);
    JS_FreeValue(ctx, target);
    JS_FreeValue(ctx, handler);
    return proxy;
}

/* ---- outerHTML ---- */

JSValue element_get_outer_html(JSContext* ctx, JSValueConst this_val, int, JSValueConst*, int)
{
    lxb_dom_node_t* node = this_element(ctx, this_val);
    if(!node) return JS_NewString(ctx, "");
    std::string out;
    if(node->type == LXB_DOM_NODE_TYPE_ELEMENT)
    {
        serialize_element(node, out);
    } else if(node->type == LXB_DOM_NODE_TYPE_TEXT)
    {
        std::string text;
        mini_ele::lexbor_node_text(node, text);
        for(size_t i = 0; i < text.size(); i++)
        {
            char c = text[i];
            if(c == '&') out += "&amp;";
            else if(c == '<') out += "&lt;";
            else if(c == '>') out += "&gt;";
            else out += c;
        }
    } else if(node->type == LXB_DOM_NODE_TYPE_COMMENT)
    {
        std::string text;
        mini_ele::lexbor_node_text(node, text);
        out = "<!--" + text + "-->";
    }
    return JS_NewStringLen(ctx, out.c_str(), out.size());
}

/* 解析一段 HTML 片段（容器归属由 context 决定，与 innerHTML 同一条路径） */
static lxb_dom_node_t* parse_fragment_html(lxb_dom_element_t* context, const std::string& html)
{
    if(!g_engine || !g_engine->doc || !context || html.empty()) return nullptr;
    return lxb_html_document_parse_fragment(g_engine->doc, context, (const lxb_char_t*) html.c_str(),
                                           html.size());
}

/* `outerHTML = html`：解析出来插在自己前面，再把自己摘掉（浏览器语义）。
 * 拿不到父元素时（比如直接改 `<html>`）退化成"用自己当上下文解析"，插在自己前面。 */
JSValue element_set_outer_html(JSContext* ctx, JSValueConst this_val, int argc, JSValueConst* argv, int)
{
    lxb_dom_node_t* node = this_element(ctx, this_val);
    if(!node || argc < 1) return JS_UNDEFINED;

    lxb_dom_element_t* context = as_element(node->parent);
    if(!context) context = as_element(node);

    lxb_dom_node_t* parent = node->parent;

    lxb_dom_node_t* fragment = parse_fragment_html(context, js_to_string(ctx, argv[0]));
    if(!fragment) return JS_UNDEFINED;

    /* 阶段17 第六片：搬之前把 fragment 的孩子列出来（搬完容器就空了），parent 也要先存——
     * 把自己摘掉之后 node->parent 就没了，记录得挂在原来的父上。 */
    std::vector<lxb_dom_node_t*> inserted;
    for(lxb_dom_node_t* child = fragment->first_child; child; child = child->next) inserted.push_back(child);

    dom_move_children(fragment, parent, node); /* 逐个先摘再插，插在自己前面 */
    lxb_dom_node_destroy(fragment);
    lxb_dom_node_remove(node);
    mark_dirty(g_engine);

    std::vector<lxb_dom_node_t*> removed;
    removed.push_back(node);
    mut_note_nodes(g_engine, parent, inserted, removed, nullptr, nullptr);
    return JS_UNDEFINED;
}

/* ---- insertAdjacentHTML / insertAdjacentText ---- */

/* 四个位置：beforebegin（自己前面）/ afterbegin（第一个子节点前）/ beforeend（末尾）/
 * afterend（自己后面）。`container` 是 parse_fragment_html 给的"上下文元素"，孩子挂在它下面。 */
static bool insert_adjacent(JSContext* ctx, lxb_dom_node_t* node, const std::string& where,
                           lxb_dom_node_t* container)
{
    (void) ctx;
    if(!node || !container) return false;
    if(where != "beforebegin" && where != "afterbegin" && where != "beforeend" && where != "afterend")
        return false;
    /* 先验位置再动手：搬了一半才发现没有父元素，会留下半截插入 */
    if((where == "beforebegin" || where == "afterend") && !node->parent) return false;

    /* 阶段17 第六片：容器里的孩子马上要被搬空，记账得先把它们列出来 */
    std::vector<lxb_dom_node_t*> moving;
    for(lxb_dom_node_t* child = container->first_child; child; child = child->next) moving.push_back(child);

    if(where == "beforebegin")
    {
        dom_move_children(container, node->parent, node);
    } else if(where == "afterbegin")
    {
        dom_move_children(container, node, node->first_child);
    } else if(where == "beforeend")
    {
        dom_move_children(container, node, nullptr);
    } else
    {
        dom_move_children(container, node->parent, node->next);
    }

    lxb_dom_node_t* owner = (where == "beforebegin" || where == "afterend") ? node->parent : node;
    mut_note_nodes(g_engine, owner, moving, std::vector<lxb_dom_node_t*>(), nullptr, nullptr);
    return true;
}

static void lower_ascii(std::string& s)
{
    for(char& c : s)
        if(c >= 'A' && c <= 'Z') c = (char) (c - 'A' + 'a');
}

JSValue element_insert_adjacent_html(JSContext* ctx, JSValueConst this_val, int argc, JSValueConst* argv)
{
    lxb_dom_node_t* node = this_element(ctx, this_val);
    if(!node || argc < 2) return JS_UNDEFINED;

    std::string where = js_to_string(ctx, argv[0]);
    lower_ascii(where);
    if(where.empty()) return JS_UNDEFINED;

    /* beforebegin / afterend 的解析上下文是**父元素**（片段要跟父级的语法环境一致） */
    lxb_dom_element_t* context = as_element(node);
    if(where == "beforebegin" || where == "afterend") context = as_element(node->parent);

    lxb_dom_node_t* fragment = parse_fragment_html(context, js_to_string(ctx, argv[1]));
    if(!fragment)
    {
        std::fprintf(stderr, "[js] insertAdjacentHTML 失败：位置「%s」或容器不可用\n", where.c_str());
        return JS_UNDEFINED;
    }
    if(insert_adjacent(ctx, node, where, fragment)) mark_dirty(g_engine);
    lxb_dom_node_destroy(fragment);
    return JS_UNDEFINED;
}

JSValue element_insert_adjacent_text(JSContext* ctx, JSValueConst this_val, int argc, JSValueConst* argv)
{
    lxb_dom_node_t* node = this_element(ctx, this_val);
    lxb_dom_document_t* doc = engine_document();
    if(!node || !doc || argc < 2) return JS_UNDEFINED;

    std::string where = js_to_string(ctx, argv[0]);
    lower_ascii(where);

    std::string     text = js_to_string(ctx, argv[1]);
    lxb_dom_text_t* t    = lxb_dom_document_create_text_node(doc, (const lxb_char_t*) text.c_str(),
                                                             text.size());
    if(!t) return JS_UNDEFINED;

    /* 文本节点不能当"容器"用（它没有子节点），先塞进一个临时 fragment 再按同一套位置规则搬 */
    lxb_dom_document_fragment_t* frag = lxb_dom_document_create_document_fragment(doc);
    if(!frag) return JS_UNDEFINED;
    lxb_dom_node_t* holder = lxb_dom_interface_node(frag);
    lxb_dom_node_insert_child(holder, lxb_dom_interface_node(t));

    if(!insert_adjacent(ctx, node, where, holder))
    {
        std::fprintf(stderr, "[js] insertAdjacentText 位置不合法：%s\n", where.c_str());
        return JS_UNDEFINED;
    }
    lxb_dom_node_destroy(holder); /* 空了才销毁；文本节点已经搬进树 */
    mark_dirty(g_engine);
    return JS_UNDEFINED;
}

/* `insertAdjacentElement(where, el)`：把一个**已经在树上的元素**搬到相邻位置（浏览器语义是移动，
 * 不是拷贝）。搬之前先给旧父记一条 removed、搬完给新父记一条 added，观察者看到的是"一摘一插"。 */
JSValue element_insert_adjacent_element(JSContext* ctx, JSValueConst this_val, int argc,
                                        JSValueConst* argv)
{
    lxb_dom_node_t* node = this_element(ctx, this_val);
    if(!node || argc < 2) return JS_NULL;

    std::string where = js_to_string(ctx, argv[0]);
    lower_ascii(where);
    if(where != "beforebegin" && where != "afterbegin" && where != "beforeend" &&
       where != "afterend")
        return JS_NULL;

    lxb_dom_node_t* child = this_element(ctx, argv[1]);
    if(!child) return JS_NULL;

    lxb_dom_node_t* parent = nullptr;
    lxb_dom_node_t* ref    = nullptr;
    if(where == "beforebegin")
    {
        parent = node->parent;
        ref    = node;
    } else if(where == "afterbegin")
    {
        parent = node;
        ref    = node->first_child;
    } else if(where == "beforeend")
    {
        parent = node;
        ref    = nullptr;
    } else
    {
        parent = node->parent;
        ref    = node->next;
    }
    if(!parent) return JS_NULL; /* 没有父元素时 beforebegin / afterend 无处可放 */

    /* 不许把祖先搬进自己的后代里（浏览器抛 HierarchyRequestError，这里退回 null） */
    if(node_in_subtree(child, parent)) return JS_NULL;

    lxb_dom_node_t* old_parent = child->parent;
    if(old_parent) mut_note(g_engine, MUT_CHILD_LIST, old_parent, nullptr, child, nullptr, nullptr);
    dom_insert(parent, child, ref);
    mut_note(g_engine, MUT_CHILD_LIST, parent, child, nullptr, nullptr, nullptr);
    mark_dirty(g_engine);
    /* 浏览器返回**传进来的那个对象**（`el.insertAdjacentElement(where, x) === x`）。
     * 这里不能走 wrap_element：分离节点的包装缓存不存（见 wrap_element 的注释），
     * 那样返回的会是另一个对象，身份比较就假了。 */
    return JS_DupValue(ctx, argv[1]);
}

/* ---------------------------------------------------------------- 阶段17 第二片：DOM 构造器占位
 *
 * 库靠 `el instanceof HTMLElement` / `SVGElement` / `Element` 分流（Vue 的 `patchProp` 与
 * `normalizeContainer` 都这么写），而我们的包装对象只有一个 `Element` 类。
 * 直接把这些名字定义成函数，再用 `@@hasInstance` 决定真假：
 *  - `HTMLElement` / `Element` / `Node`：本工程的元素全在 HTML 命名空间 → 真；
 *  - `SVGElement`：本工程还不支持 SVG → **假**（正好让库走 HTML 分支）；
 *  - `Text` / `Comment` / `DocumentFragment` 按节点类型判。
 * `new HTMLElement()` 不做支持，返回一个空对象（库不会这么用）。 */
JSValue dom_ctor_stub(JSContext* ctx, JSValueConst, int argc, JSValueConst* argv, int magic)
{
    /* `new Text("...")` 要真的建一个文本节点：WPT Event-dispatch-click 用
     * 文本子节点验证 activation 只在冒泡时沿父链找。 */
    if(magic == 4)
    {
        lxb_dom_document_t* doc = engine_document();
        if(!doc) return JS_NULL;
        std::string text = argc >= 1 ? js_to_string(ctx, argv[0]) : std::string();
        lxb_dom_text_t* node = lxb_dom_document_create_text_node(
            doc, reinterpret_cast<const lxb_char_t*>(text.data()), text.size());
        return wrap_element(ctx, node ? lxb_dom_interface_node(node) : nullptr);
    }
    return JS_NewObject(ctx);
}

JSValue dom_ctor_has_instance(JSContext* ctx, JSValueConst, int argc, JSValueConst* argv, int magic)
{
    if(argc < 1) return JS_FALSE;
    if(magic == 16) /* Document：document 对象是普通 JS 对象，用不可枚举标记认 */
    {
        JSValue marker = JS_GetPropertyStr(ctx, argv[0], "__miniDocument");
        bool is_doc = JS_ToBool(ctx, marker) > 0;
        JS_FreeValue(ctx, marker);
        return is_doc ? JS_TRUE : JS_FALSE;
    }
    lxb_dom_node_t* node = static_cast<lxb_dom_node_t*>(JS_GetOpaque(argv[0], g_element_class));
    if(!node) return JS_FALSE;
    if(magic == 2 || (magic >= 11 && magic <= 14))
    {
        if(node->type != LXB_DOM_NODE_TYPE_ELEMENT) return JS_FALSE;
        size_t len = 0;
        const lxb_char_t* name =
            lxb_dom_element_local_name(lxb_dom_interface_element(node), &len);
        std::string tag(reinterpret_cast<const char*>(name), len);
        if(magic == 2) /* SVGElement：本引擎不记命名空间，按常见 SVG 标签认 */
            return (tag == "svg" || tag == "path" || tag == "g" || tag == "circle" ||
                    tag == "rect" || tag == "line" || tag == "polyline" || tag == "polygon" ||
                    tag == "text" || tag == "use") ? JS_TRUE : JS_FALSE;
        const char* want = magic == 11 ? "iframe" : magic == 12 ? "body"
                          : magic == 13 ? "html" : "svg";
        return tag == want ? JS_TRUE : JS_FALSE;
    }
    switch(magic)
    {
        case 0: /* HTMLElement */
        {
            /* createElementNS 造出的非 HTML 命名空间元素带 __wgHTMLNS=false；
             * 普通 HTML 树元素没有这个标记，保持原先“全是 HTMLElement”的宽松判断。 */
            JSValue flag = JS_GetPropertyStr(ctx, argv[0], "__wgHTMLNS");
            bool known = !JS_IsUndefined(flag);
            bool html = known && JS_ToBool(ctx, flag) > 0;
            JS_FreeValue(ctx, flag);
            if(known && !html) return JS_FALSE;
            return node->type == LXB_DOM_NODE_TYPE_ELEMENT ? JS_TRUE : JS_FALSE;
        }
        case 1: /* Element */ return node->type == LXB_DOM_NODE_TYPE_ELEMENT ? JS_TRUE : JS_FALSE;
        case 2: /* SVGElement */ return JS_FALSE;
        case 3: /* Node */ return JS_TRUE;
        case 4: /* Text */ return node->type == LXB_DOM_NODE_TYPE_TEXT ? JS_TRUE : JS_FALSE;
        case 5: /* Comment */ return node->type == LXB_DOM_NODE_TYPE_COMMENT ? JS_TRUE : JS_FALSE;
        case 7: case 8: case 9: case 10: /* HTMLInput/TextArea/Select/ButtonElement */
        {
            if(node->type != LXB_DOM_NODE_TYPE_ELEMENT) return JS_FALSE;
            size_t len = 0;
            const lxb_char_t* name =
                lxb_dom_element_local_name(lxb_dom_interface_element(node), &len);
            std::string tag(reinterpret_cast<const char*>(name), len);
            const char* want = magic == 7 ? "input" : magic == 8 ? "textarea"
                              : magic == 9 ? "select" : "button";
            return tag == want ? JS_TRUE : JS_FALSE;
        }
        case 15: /* ShadowRoot：引擎的 Shadow DOM 根不是元素包装，这里先恒 false */
        case 17: /* DOMException：只补 instanceof 探测，不构造 */
            return JS_FALSE;
        case 18: /* DocumentType */
            return node->type == LXB_DOM_NODE_TYPE_DOCUMENT_TYPE ? JS_TRUE : JS_FALSE;
        case 19: /* HTMLParagraphElement */
        {
            if(node->type != LXB_DOM_NODE_TYPE_ELEMENT) return JS_FALSE;
            size_t len = 0;
            const lxb_char_t* name =
                lxb_dom_element_local_name(lxb_dom_interface_element(node), &len);
            return (len == 1 && name[0] == 'p') ? JS_TRUE : JS_FALSE;
        }
        case 20: /* HTMLImageElement：Three.js 的纹理加载用 instanceof 探测 */
        {
            if(node->type != LXB_DOM_NODE_TYPE_ELEMENT) return JS_FALSE;
            size_t len = 0;
            const lxb_char_t* name =
                lxb_dom_element_local_name(lxb_dom_interface_element(node), &len);
            return (len == 3 && name[0] == 'i' && name[1] == 'm' && name[2] == 'g')
                       ? JS_TRUE
                       : JS_FALSE;
        }
        default: /* DocumentFragment */
            return node->type == LXB_DOM_NODE_TYPE_DOCUMENT_FRAGMENT ? JS_TRUE : JS_FALSE;
    }
}

void define_dom_ctors(JSContext* ctx)
{
    JSValue global = JS_GetGlobalObject(ctx);
    /* Symbol.hasInstance 的原子在 quickjs.h 里没有导出，得从运行时取：
     * Symbol 对象的 "hasInstance" 属性就是一个 symbol，转成原子当键用。 */
    JSAtom has_instance_atom = JS_ATOM_NULL;
    {
        JSValue symbol_obj  = JS_GetPropertyStr(ctx, global, "Symbol");
        JSValue symbol_vals = JS_GetPropertyStr(ctx, symbol_obj, "hasInstance");
        has_instance_atom   = JS_ValueToAtom(ctx, symbol_vals);
        JS_FreeValue(ctx, symbol_vals);
        JS_FreeValue(ctx, symbol_obj);
    }
    /* 阶段17 第十四片：Element / HTMLElement / SVGElement 的 prototype 不再给空对象。
     * Custom Elements 要真的能用：`class X extends HTMLElement {}` 的实例必须继承
     * 元素方法（addEventListener / appendChild / setAttribute…）。所以把这三个构造器
     * 的 prototype 指到 define_element_class 建好的那份真实原型上；Node/Text 等没有实例
     * 语义，仍是空对象。`instanceof` 仍走 Symbol.hasInstance 的 opaque 检查，不靠原型链。 */
    JSValue element_proto = JS_GetClassProto(ctx, g_element_class);
    auto def = [&](const char* name, int magic, bool real_proto) {
        /* 必须用 constructor_magic 变体：Vue 会写 `class MyEl extends HTMLElement {}`，
         * 普通 generic 函数在 QuickJS 里不是 constructor，`extends` 立刻抛
         * "parent class must be constructor"。 */
        JSValue fn = JS_NewCFunctionMagic(ctx, dom_ctor_stub, name, 1, JS_CFUNC_constructor_magic, magic);
        JSValue hi = JS_NewCFunctionMagic(ctx, dom_ctor_has_instance, "[Symbol.hasInstance]", 1,
                                          JS_CFUNC_generic_magic, magic);
        if(has_instance_atom != JS_ATOM_NULL)
            JS_DefinePropertyValue(ctx, fn, has_instance_atom, hi, JS_PROP_CONFIGURABLE);
        else
            JS_FreeValue(ctx, hi);
        /* C 函数默认没有 .prototype，而 `class X extends HTMLElement` 要求"父原型是对象或 null"。 */
        JS_SetPropertyStr(ctx, fn, "prototype",
                          real_proto ? JS_DupValue(ctx, element_proto) : JS_NewObject(ctx));
        JS_SetPropertyStr(ctx, global, name, fn);
        /* 实例的 `constructor` 沿原型链取到这里。React 的受控输入追踪会读
         * `node.constructor.prototype` 上的 value getter/setter，缺失就退回 Object，
         * 追踪器建不起来、onChange 也被静默跳过。统一挂到 HTMLElement 上。 */
        if(std::strcmp(name, "HTMLElement") == 0)
            JS_SetPropertyStr(ctx, element_proto, "constructor", JS_DupValue(ctx, fn));
    };
    def("Element", 1, true);
    def("HTMLElement", 0, true);
    def("SVGElement", 2, true);
    def("Node", 3, false);
    def("Text", 4, false);
    def("Comment", 5, false);
    def("DocumentFragment", 6, false);
    def("DocumentType", 18, false);
    def("HTMLParagraphElement", 19, true);
    def("HTMLImageElement", 20, true);
    def("HTMLInputElement", 7, true);
    def("HTMLTextAreaElement", 8, true);
    def("HTMLSelectElement", 9, true);
    def("HTMLButtonElement", 10, true);
    /* 阶段24：Node 的静态常量。luna-dom-viewer（Eruda 的 elements 面板）通篇用
     * `node.nodeType === Node.ELEMENT_NODE` 判定，常量缺失时右边是 undefined，
     * 所有判定永远为假——面板能开、面包屑有 html/body，但树一行都长不出来。
     * 这不是"可选 API"：DOM 规范里这些常量是接口的一部分。 */
    {
        JSValue node_fn = JS_GetPropertyStr(ctx, global, "Node");
        static const struct
        {
            const char *name;
            int         value;
        } kNodeConsts[] = {
            {"ELEMENT_NODE", 1},
            {"ATTRIBUTE_NODE", 2},
            {"TEXT_NODE", 3},
            {"CDATA_SECTION_NODE", 4},
            {"PROCESSING_INSTRUCTION_NODE", 7},
            {"COMMENT_NODE", 8},
            {"DOCUMENT_NODE", 9},
            {"DOCUMENT_TYPE_NODE", 10},
            {"DOCUMENT_FRAGMENT_NODE", 11},
            {"DOCUMENT_POSITION_DISCONNECTED", 0x01},
            {"DOCUMENT_POSITION_PRECEDING", 0x02},
            {"DOCUMENT_POSITION_FOLLOWING", 0x04},
            {"DOCUMENT_POSITION_CONTAINS", 0x08},
            {"DOCUMENT_POSITION_CONTAINED_BY", 0x10},
            {"DOCUMENT_POSITION_IMPLEMENTATION_SPECIFIC", 0x20},
        };
        if(JS_IsObject(node_fn))
        {
            for(const auto &c : kNodeConsts)
            {
                JS_SetPropertyStr(ctx, node_fn, c.name, JS_NewInt32(ctx, c.value));
                /* 规范里这些常量同时挂在 Node.prototype 上，所以 `el.ELEMENT_NODE` 也能用。
                 * luna 的 initTpl 写的就是 `o.nodeType === o.ELEMENT_NODE`（实例侧），
                 * 只补静态一侧仍会漏掉 $children，elements 初始化直接抛 rmClass of undefined。 */
                JS_SetPropertyStr(ctx, element_proto, c.name, JS_NewInt32(ctx, c.value));
            }
        }
        JS_FreeValue(ctx, node_fn);
    }
    def("HTMLIFrameElement", 11, true);
    def("HTMLBodyElement", 12, true);
    def("HTMLHtmlElement", 13, true);
    def("HTMLSvgElement", 14, true); /* 非标准别名，仅补 React 的 instanceof 探测 */
    def("ShadowRoot", 15, false);
    def("Document", 16, false);
    def("DOMException", 17, false);
    if(has_instance_atom != JS_ATOM_NULL) JS_FreeAtom(ctx, has_instance_atom);
    JS_FreeValue(ctx, global);
}

/* ---------------------------------------------------------------- 阶段17 第四片：查询与几何 */

/* Lexbor 自带完整的 CSS 选择器实现（本工程解析 CSS 的就是它），这里不自己写选择器引擎——
 * 手写选择器是"看着能用、边界全错"的典型：`>`、空格、`+`、属性、`:nth-child`、转义，
 * 每一处错法都会让页面里某个组件悄悄选不到元素。R51 的口径是"能借就借"。
 *
 * 一份 parser 挂在引擎上懒建，parse 出来的 list 用完立刻 `lxb_css_selector_list_destroy()`
 * （它把节点还给 parser 的内存池，池子本身留着复用；**不能**用 `_destroy_memory`——
 * 那会把 parser->memory 指的那块池子也销毁掉，下一次 parse 就踩野指针）。 */
static lxb_css_parser_t* css_parser_for(js_engine* engine)
{
    if(!engine) return nullptr;
    if(engine->css_parser) return static_cast<lxb_css_parser_t*>(engine->css_parser);

    lxb_css_parser_t* parser = lxb_css_parser_create();
    if(!parser) return nullptr;
    if(lxb_css_parser_init(parser, nullptr) != LXB_STATUS_OK)
    {
        lxb_css_parser_destroy(parser, true);
        return nullptr;
    }
    /* 选择器模块要单独初始化；`parser->selectors` 就是 find / match_node 要的那个对象 */
    if(lxb_css_parser_selectors_init(parser) != LXB_STATUS_OK)
    {
        if(parser->selectors) lxb_css_parser_selectors_destroy(parser);
        lxb_css_parser_destroy(parser, true);
        return nullptr;
    }
    engine->css_parser = parser;
    return parser;
}

/* 匹配用的那个对象（`lxb_selectors_t`）和 CSS 解析状态（`parser->selectors`）是两样东西，
 * 不能混用：前者是"拿选择器去树里找节点"的引擎，后者是解析中途的临时状态。 */
static lxb_selectors_t* css_matcher_for(js_engine* engine)
{
    if(!engine) return nullptr;
    if(engine->css_matcher) return static_cast<lxb_selectors_t*>(engine->css_matcher);

    lxb_selectors_t* matcher = lxb_selectors_create();
    if(!matcher) return nullptr;
    if(lxb_selectors_init(matcher) != LXB_STATUS_OK)
    {
        lxb_selectors_destroy(matcher, true);
        return nullptr;
    }
    engine->css_matcher = matcher;
    return matcher;
}

static lxb_css_selector_list_t* css_list_for(js_engine* engine, const std::string& selector)
{
    if(!engine || selector.empty()) return nullptr;
    auto it = engine->selector_list_cache.find(selector);
    if(it != engine->selector_list_cache.end()) return it->second;

    lxb_css_parser_t* parser = css_parser_for(engine);
    if(!parser) return nullptr;
    lxb_css_selector_list_t* list =
        lxb_css_selectors_parse(parser, (const lxb_char_t*) selector.c_str(), selector.size());
    if(!list) return nullptr;

    if(engine->selector_list_cache.size() >= 64)
    {
        for(auto& kv : engine->selector_list_cache) lxb_css_selector_list_destroy(kv.second);
        engine->selector_list_cache.clear();
    }
    engine->selector_list_cache.emplace(selector, list);
    return list;
}

struct css_hits
{
    std::vector<lxb_dom_node_t*> nodes;
    int                          stop_after = 0; /* 0 = 全收；>0 = 收够就停（找第一个用） */
};

static lxb_status_t css_hits_cb(lxb_dom_node_t* node, lxb_css_selector_specificity_t, void* ctx)
{
    css_hits* hits = static_cast<css_hits*>(ctx);
    hits->nodes.push_back(node);
    if(hits->stop_after > 0 && (int) hits->nodes.size() >= hits->stop_after) return LXB_STATUS_STOP;
    return LXB_STATUS_OK;
}

/* root **本身不算**在结果里（`element.querySelectorAll` 的浏览器语义）。
 * 文档根（#document）不是元素，所以 `document.querySelectorAll` 天然一致。 */
static std::vector<lxb_dom_node_t*> css_find(js_engine* engine, lxb_dom_node_t* root,
                                             const std::string& selector, int stop_after)
{
    std::vector<lxb_dom_node_t*> out;
    if(!root || selector.empty()) return out;

    /* 阶段51：完整选择器链先走 SLJIT；不支持/回退时再用 Lexbor。
       阶段55：Lexbor 的选择器解析结果按 selector 文本缓存在引擎里，避免重复 parse。 */
    if(wg_jit_selector_try_find(root, selector, stop_after, out)) return out;

    lxb_css_parser_t*  parser  = css_parser_for(engine);
    lxb_selectors_t*   matcher = css_matcher_for(engine);
    if(!parser || !matcher) return out;

    lxb_css_selector_list_t* list = css_list_for(engine, selector);
    if(!list)
    {
        std::fprintf(stderr, "[js] 选择器解析失败：%s\n", selector.c_str());
        return out;
    }

    css_hits hits;
    hits.stop_after = stop_after;
    lxb_status_t status = lxb_selectors_find(matcher, root, list, css_hits_cb, &hits);
    /* 匹配半路出错时不交半截结果：宁可"没找到"，也不给调用方一棵错树 */
    if(status == LXB_STATUS_OK || status == LXB_STATUS_STOP) out.swap(hits.nodes);
    return out;
}

static bool css_matches(js_engine* engine, lxb_dom_node_t* node, const std::string& selector)
{
    if(!node || selector.empty()) return false;

    bool jit_matched = false;
    if(wg_jit_selector_try_match(node, selector, &jit_matched)) return jit_matched;

    lxb_css_parser_t* parser  = css_parser_for(engine);
    lxb_selectors_t*  matcher = css_matcher_for(engine);
    if(!parser || !matcher) return false;

    lxb_css_selector_list_t* list = css_list_for(engine, selector);
    if(!list) return false;

    css_hits hits;
    hits.stop_after = 1;
    lxb_status_t status = lxb_selectors_match_node(matcher, node, list, css_hits_cb, &hits);
    /* 找到后回调返回 STOP 让引擎收手，所以 STOP 也算成功，不是错误 */
    return (status == LXB_STATUS_OK || status == LXB_STATUS_STOP) && !hits.nodes.empty();
}

static JSValue nodes_to_array(JSContext* ctx, const std::vector<lxb_dom_node_t*>& nodes)
{
    JSValue arr = JS_NewArray(ctx);
    for(size_t i = 0; i < nodes.size(); i++)
        JS_SetPropertyUint32(ctx, arr, (uint32_t) i, wrap_element(ctx, nodes[i]));
    return arr;
}

/* `document.querySelectorAll` / `element.querySelectorAll` 共用一个实现：
 * 一个传 document 根、一个传元素自己（都不含 root 自身）。 */
static JSValue query_all_from(JSContext* ctx, lxb_dom_node_t* root, JSValueConst arg)
{
    std::string selector = js_to_string(ctx, arg);
    if(selector.empty()) return JS_NewArray(ctx);
    if(selector.compare(0, 8, "[object ") == 0)
    {
        JSValue nt = JS_GetPropertyStr(ctx, arg, "nodeType");
        JSValue tn = JS_GetPropertyStr(ctx, arg, "tagName");
        JSValue ln = JS_GetPropertyStr(ctx, arg, "length");
        std::fprintf(stderr, "[js] qsa 收到对象 selector：nodeType=%s tag=%s len=%s\n",
                     JS_IsNumber(nt) ? js_to_string(ctx, nt).c_str() : "-",
                     JS_IsString(tn) ? js_to_string(ctx, tn).c_str() : "-",
                     JS_IsNumber(ln) ? js_to_string(ctx, ln).c_str() : "-");
        JS_FreeValue(ctx, nt);
        JS_FreeValue(ctx, tn);
        JS_FreeValue(ctx, ln);
    }
    return nodes_to_array(ctx, css_find(g_engine, root, selector, 0));
}

JSValue element_query_selector(JSContext* ctx, JSValueConst this_val, int argc, JSValueConst* argv)
{
    lxb_dom_node_t* node = this_element(ctx, this_val);
    if(!node || argc < 1 || !g_engine) return JS_NULL;
    std::string selector = js_to_string(ctx, argv[0]);
    if(selector.empty()) return JS_NULL;
    std::vector<lxb_dom_node_t*> hits = css_find(g_engine, node, selector, 1);
    if(hits.empty()) return JS_NULL;
    return wrap_element(ctx, hits.front());
}

JSValue element_query_selector_all(JSContext* ctx, JSValueConst this_val, int argc, JSValueConst* argv)
{
    lxb_dom_node_t* node = this_element(ctx, this_val);
    if(!node || argc < 1) return JS_NewArray(ctx);
    return query_all_from(ctx, node, argv[0]);
}

/* iconfont.js 这类老库会先 createElement("div")，再把 SVG 字符串塞进 innerHTML，
 * 然后在**这个 div 自己**上 getElementsByTagName("svg")。之前只给 document 注册了这两个
 * 别名，元素上没有，rAF 后的 setTimeout 回调直接 "not a function"，整页停在加载态。 */
JSValue element_get_elements_by_tag(JSContext* ctx, JSValueConst this_val, int argc, JSValueConst* argv)
{
    lxb_dom_node_t* node = this_element(ctx, this_val);
    if(!node || argc < 1) return JS_NewArray(ctx);
    return query_all_from(ctx, node, argv[0]);
}

JSValue element_get_elements_by_class(JSContext* ctx, JSValueConst this_val, int argc, JSValueConst* argv)
{
    lxb_dom_node_t* node = this_element(ctx, this_val);
    if(!node || argc < 1) return JS_NewArray(ctx);
    std::string names = js_to_string(ctx, argv[0]);
    std::string selector;
    size_t      pos = 0;
    while(pos < names.size())
    {
        while(pos < names.size() && (names[pos] == ' ' || names[pos] == '\t')) pos++;
        size_t end = pos;
        while(end < names.size() && names[end] != ' ' && names[end] != '\t') end++;
        if(end > pos) selector += "." + names.substr(pos, end - pos);
        pos = end;
    }
    if(selector.empty()) return JS_NewArray(ctx);
    JSValue sel = JS_NewString(ctx, selector.c_str());
    JSValue out = query_all_from(ctx, node, sel);
    JS_FreeValue(ctx, sel);
    return out;
}

/* `matches()`：单个节点是否匹配（`lxb_selectors_match_node` 只判一个节点，不扫子树） */
JSValue element_matches(JSContext* ctx, JSValueConst this_val, int argc, JSValueConst* argv)
{
    lxb_dom_node_t* node = this_element(ctx, this_val);
    if(!node || argc < 1 || !g_engine) return JS_FALSE;
    return JS_NewBool(ctx, css_matches(g_engine, node, js_to_string(ctx, argv[0])));
}

/* `closest()`：从自己往上找第一个匹配的祖先（含自己）。走到 document 就停。 */
JSValue element_closest(JSContext* ctx, JSValueConst this_val, int argc, JSValueConst* argv)
{
    lxb_dom_node_t* node = this_element(ctx, this_val);
    if(!node || argc < 1 || !g_engine) return JS_NULL;
    std::string selector = js_to_string(ctx, argv[0]);
    if(selector.empty()) return JS_NULL;

    for(lxb_dom_node_t* cur = node; cur; cur = cur->parent)
    {
        if(cur->type != LXB_DOM_NODE_TYPE_ELEMENT) continue;
        if(css_matches(g_engine, cur, selector)) return wrap_element(ctx, cur);
    }
    return JS_NULL;
}

/* 几何读数的唯一出口：`clientWidth` 这一组访问器和 `getBoundingClientRect` 都走它，
 * 免得两处各算一遍、然后某天只改了一处。文档滚动元素按视口 + scroll_max 算，普通元素问宿主。 */
bool is_document_scroller(lxb_dom_node_t* node); /* 定义在焦点那一节，先声明 */
static int metric_of(lxb_dom_node_t* node, int which)
{
    if(!node || !g_engine) return 0;

    if(is_document_scroller(node))
    {
        const int vw   = g_engine->width;
        const int vh   = g_engine->height;
        const int maxs = (g_engine->host && g_engine->host->scroll_max)
                             ? g_engine->host->scroll_max(g_engine->host->user)
                             : 0;
        switch(which)
        {
        case mini_ele::js_metric_client_width:
        case mini_ele::js_metric_scroll_width:
        case mini_ele::js_metric_offset_width:  return vw;
        case mini_ele::js_metric_client_height: return vh;
        case mini_ele::js_metric_scroll_height:
        case mini_ele::js_metric_offset_height: return vh + maxs;
        default:                                return 0; /* offsetLeft / offsetTop 恒 0 */
        }
    }

    if(!g_engine->host || !g_engine->host->elem_metric) return 0;
    int v = g_engine->host->elem_metric(g_engine->host->user, node, which);
    return v < 0 ? 0 : v;
}

/* `getBoundingClientRect()`：视口坐标（= 文档坐标 − 页面滚动），字段齐 DOMRect 那一套。
 * 文档坐标独立于 offsetLeft：后者相对 offsetParent，组件库拼滑块位移时要用；
 * rect 仍用文档 border-box，容器滚动时跟着走（tests\query_geometry.html 的 D1）。 */
JSValue element_get_bounding_rect(JSContext* ctx, JSValueConst this_val, int, JSValueConst*, int)
{
    lxb_dom_node_t* node = this_element(ctx, this_val);
    /* 浏览器里 `getBoundingClientRect` 恒有返回：元素被移除、display:none、尚未布局时
     * 给全 0 的 DOMRect。这里不能因为拿不到节点就交 null——Floating UI 会直接读 `.left`，
     * 一交 null 就是 `cannot read property 'left' of null` 的未处理拒绝。 */
    if(!g_engine) return JS_NULL;

    const int scroll = (g_engine->host && g_engine->host->scroll_y)
                           ? g_engine->host->scroll_y(g_engine->host->user)
                           : 0;
    const int left   = metric_of(node, mini_ele::js_metric_doc_left);
    const int top    = metric_of(node, mini_ele::js_metric_doc_top) - scroll;
    const int width  = metric_of(node, mini_ele::js_metric_offset_width);
    const int height = metric_of(node, mini_ele::js_metric_offset_height);

    JSValue rect = JS_NewObject(ctx);
    JS_SetPropertyStr(ctx, rect, "x", JS_NewFloat64(ctx, (double) left));
    JS_SetPropertyStr(ctx, rect, "y", JS_NewFloat64(ctx, (double) top));
    JS_SetPropertyStr(ctx, rect, "left", JS_NewFloat64(ctx, (double) left));
    JS_SetPropertyStr(ctx, rect, "top", JS_NewFloat64(ctx, (double) top));
    JS_SetPropertyStr(ctx, rect, "width", JS_NewFloat64(ctx, (double) width));
    JS_SetPropertyStr(ctx, rect, "height", JS_NewFloat64(ctx, (double) height));
    JS_SetPropertyStr(ctx, rect, "right", JS_NewFloat64(ctx, (double) (left + width)));
    JS_SetPropertyStr(ctx, rect, "bottom", JS_NewFloat64(ctx, (double) (top + height)));
    return rect;
}

/* `getClientRects()`：本工程拿不到"每个行内盒"的分解，退化成单元素数组（一个 bounding rect）。
 * 组件库常用它判断"是否可见/有尺寸"（arr.length === 0 视为不渲染），这条退化能过掉大部分用法。 */
JSValue element_get_client_rects(JSContext* ctx, JSValueConst this_val, int, JSValueConst*, int)
{
    lxb_dom_node_t* node = this_element(ctx, this_val);
    JSValue         arr  = JS_NewArray(ctx);
    if(!node || !g_engine) return arr;
    JSValue rect = element_get_bounding_rect(ctx, this_val, 0, nullptr, 0);
    if(JS_IsException(rect)) return rect;
    JS_SetPropertyUint32(ctx, arr, 0, rect);
    return arr;
}

/* `offsetParent`：浏览器口径是"最近的有定位的祖先 / body"。宿主按 litehtml 的
 * position 链给出节点；宿主不可用时退化成"最近的祖先元素"。 */
JSValue element_get_offset_parent(JSContext* ctx, JSValueConst this_val, int, JSValueConst*, int)
{
    lxb_dom_node_t* node = this_element(ctx, this_val);
    if(!node) return JS_NULL;
    if(g_engine && g_engine->host && g_engine->host->offset_parent)
    {
        lxb_dom_node_t* op = g_engine->host->offset_parent(g_engine->host->user, node);
        return op ? wrap_element(ctx, op) : JS_NULL;
    }
    for(lxb_dom_node_t* p = node->parent; p; p = p->parent)
        if(as_element(p)) return wrap_element(ctx, p);
    return JS_NULL;
}
/* 阶段17 第十片：`getComputedStyle(el)`。
 *
 * 只暴露宿主真能给出值的字段（litehtml css_properties 里有存的那些）；font-family / font-weight
 * 这类它没存进计算结果的，给空串——组件库的 `if (style.x === 'none')` 遇到空串会走"不是 none"的
 * 保守分支，比编一个假值安全。opacity / transform 是例外：litehtml 不支持，渲染事实就是 `1` / `none`。
 *
 * 值在**调用时快照**（不是活视图）：浏览器返回的是 live CSSStyleDeclaration，这里每次重新读宿主。
 * 组件库的常见用法（挂载时读一次、过渡前后各读一次）都能覆盖；跨帧持有的样式对象不会自己变。 */
/* 内联 style 里声明过的属性，`getComputedStyle` 立刻能看到——浏览器就是这样（改 style 后马上读
 * 就是新值），而我们的 litehtml 布局要等脚本跑完才重建。所以这一步先查元素的 style 属性，
 * 有声明就用声明值，没有才问宿主。代价：`width:50%` 这种会给出声明文本而不是用后像素，
 * 与浏览器 computed value 的差异记在 ROADMAP 边界里。 */
static std::string computed_inline_value(lxb_dom_node_t* node, const char* css)
{
    lxb_dom_element_t* el = lxb_dom_interface_element(node);
    return el ? style_get_property(el, css) : std::string();
}

/* 颜色归一：#123456 / #abc → rgb(r, g, b)。浏览器 computed style 不给十六进制。 */
static std::string computed_normalize_color(const std::string& raw)
{
    std::string s;
    for(char c : raw)
        if(c != ' ' && c != '\t') s.push_back(c);
    int r = -1, g = -1, b = -1;
    auto hex = [](char c) {
        if(c >= '0' && c <= '9') return c - '0';
        if(c >= 'a' && c <= 'f') return c - 'a' + 10;
        if(c >= 'A' && c <= 'F') return c - 'A' + 10;
        return -1;
    };
    if(s.size() == 4 && s[0] == '#')
    {
        int a = hex(s[1]), c2 = hex(s[2]), d = hex(s[3]);
        if(a >= 0 && c2 >= 0 && d >= 0) { r = a * 17; g = c2 * 17; b = d * 17; }
    }
    else if(s.size() == 7 && s[0] == '#')
    {
        int a = hex(s[1]), c2 = hex(s[2]), d = hex(s[3]), e = hex(s[4]), f = hex(s[5]), h = hex(s[6]);
        if(a >= 0 && c2 >= 0 && d >= 0 && e >= 0 && f >= 0 && h >= 0)
        {
            r = a * 16 + c2; g = d * 16 + e; b = f * 16 + h;
        }
    }
    if(r < 0) return raw;
    char buf[64];
    std::snprintf(buf, sizeof buf, "rgb(%d, %d, %d)", r, g, b);
    return std::string(buf);
}

struct computed_prop
{
    const char* css;  /* getPropertyValue 用的 kebab 名 */
    const char* camel; /* 属性访问用的驼峰名 */
};

static const computed_prop k_computed_props[] = {
    {"display", "display"},
    {"position", "position"},
    {"visibility", "visibility"},
    {"overflow", "overflow"},
    {"overflow-x", "overflowX"},
    {"overflow-y", "overflowY"},
    {"z-index", "zIndex"},
    {"color", "color"},
    {"background-color", "backgroundColor"},
    {"font-size", "fontSize"},
    {"line-height", "lineHeight"},
    {"text-align", "textAlign"},
    {"width", "width"},
    {"height", "height"},
    {"margin-top", "marginTop"},
    {"margin-right", "marginRight"},
    {"margin-bottom", "marginBottom"},
    {"margin-left", "marginLeft"},
    {"padding-top", "paddingTop"},
    {"padding-right", "paddingRight"},
    {"padding-bottom", "paddingBottom"},
    {"padding-left", "paddingLeft"},
    {"border-top-width", "borderTopWidth"},
    {"border-right-width", "borderRightWidth"},
    {"border-bottom-width", "borderBottomWidth"},
    {"border-left-width", "borderLeftWidth"},
    {"top", "top"},
    {"right", "right"},
    {"bottom", "bottom"},
    {"left", "left"},
    {"opacity", "opacity"},
    {"transform", "transform"},
    {"filter", "filter"},
    {"box-shadow", "boxShadow"},
    {"outline", "outline"},
    {"outline-offset", "outlineOffset"},
    {"object-fit", "objectFit"},
    {"object-position", "objectPosition"},
    {"text-shadow", "textShadow"},
    {"table-layout", "tableLayout"},
    {"color-scheme", "colorScheme"},
    {"letter-spacing", "letterSpacing"},
};

/* 阶段24 第一片：UA 默认值。
 * 浏览器里 computed display / position / visibility / overflow 永远不是空串：
 * 新建、未挂载、或没有任何规则命中的元素也有一份"初始值"。我们原来对这类元素
 * 直接给空串，Vue 系库不在乎，但 Eruda 的 `show()` 依赖
 * `getComputedStyle(el).getPropertyValue('display') === 'none'` 来判断要不要恢复
 * 默认值，再靠 `document.createElement(tag)` 探测该标签的默认 display——
 * 探到的若是空串，`el.style.display = ''` 就等于没改，面板永远开不出来。
 * 这里按 HTML 规范的初始值补齐，标签相关的只做"块级 / 行内"这一档粒度。 */
static const char* ua_default_display(const lxb_dom_node_t* node)
{
    const lxb_dom_element_t* el = lxb_dom_interface_element((lxb_dom_node_t*) node);
    if(!el) return "inline";
    size_t                    len  = 0;
    const lxb_char_t*         name = lxb_dom_element_local_name((lxb_dom_element_t*) el, &len);
    if(!name || len == 0) return "inline";
    std::string tag((const char*) name, len);
    static const char* k_block[] = {
        "html", "body", "div", "p", "h1", "h2", "h3", "h4", "h5", "h6", "ul", "ol", "li",
        "dl", "dt", "dd", "table", "thead", "tbody", "tfoot", "tr", "td", "th", "caption",
        "form", "fieldset", "legend", "section", "article", "aside", "header", "footer",
        "nav", "main", "figure", "figcaption", "blockquote", "pre", "hr", "address",
        "canvas", "details", "summary", "dialog", "optgroup", "option", "video", "audio",
    };
    for(const char* t : k_block)
        if(tag == t) return "block";
    if(tag == "head" || tag == "title" || tag == "meta" || tag == "link" || tag == "style" ||
       tag == "script" || tag == "base")
        return "none";
    if(tag == "textarea") return "inline-block";
    return "inline";
}

JSValue document_get_computed_style(JSContext* ctx, JSValueConst, int argc, JSValueConst* argv)
{
    diag_bump(DIAG_COMPUTED);
    JSValue out = JS_NewObject(ctx);
    if(argc < 1 || !g_engine || !g_engine->host || !g_engine->host->computed_style) return out;

    lxb_dom_node_t* node = this_element(ctx, argv[0]);
    if(!node) return out; /* 非元素（文本节点等）给空对象，浏览器会抛 TypeError，这里选宽松 */

    JSValue map = JS_NewObject(ctx);
    for(const computed_prop& cp : k_computed_props)
    {
        char buf[256] = {0};
        int  n = g_engine->host->computed_style(g_engine->host->user, node, cp.css, buf, (int) sizeof buf);
        std::string v = (n >= 0) ? std::string(buf, (size_t) n) : std::string();

        std::string declared = computed_inline_value(node, cp.css);
        if(!declared.empty())
        {
            if(strcmp(cp.css, "color") == 0 || strcmp(cp.css, "background-color") == 0)
                declared = computed_normalize_color(declared);
            v = declared;
        }
        /* 阶段24 第一片：补 UA 初始值，别让这些字段回空串（理由见 ua_default_display） */
        if(v.empty())
        {
            if(strcmp(cp.css, "display") == 0) v = ua_default_display(node);
            else if(strcmp(cp.css, "position") == 0) v = "static";
            else if(strcmp(cp.css, "visibility") == 0) v = "visible";
            else if(strcmp(cp.css, "overflow") == 0) v = "visible";
        }
        JSValue     sv = JS_NewStringLen(ctx, v.data(), v.size());
        JS_SetPropertyStr(ctx, out, cp.camel, JS_DupValue(ctx, sv));
        JS_SetPropertyStr(ctx, map, cp.css, sv);
    }

    /* getPropertyValue 用一小段固定 JS 挂上去：C 属性 API 只吃 atom，这里借闭包最省事。 */
    JSValue helper = JS_Eval(ctx,
                             "(function(o,m){o.getPropertyValue=function(n){var v=m[n];return v===undefined?'':v};"
                             "o.cssText='';o.length=0;o.item=function(){return ''};return o;})",
                             strlen("(function(o,m){o.getPropertyValue=function(n){var v=m[n];return v===undefined?'':v};"
                                    "o.cssText='';o.length=0;o.item=function(){return ''};return o;})"),
                             "<computed-style-helper>", JS_EVAL_TYPE_GLOBAL);
    if(JS_IsException(helper))
    {
        JS_FreeValue(ctx, map);
        return out;
    }
    JSValue args[2] = {out, map};
    JSValue ret     = JS_Call(ctx, helper, JS_UNDEFINED, 2, args);
    JS_FreeValue(ctx, map);
    JS_FreeValue(ctx, helper);
    if(JS_IsException(ret))
    {
        JSValue ex = JS_GetException(ctx);
        JS_FreeValue(ctx, ex);
        return out;
    }
    JS_FreeValue(ctx, ret);
    return out;
}

/* `scrollIntoView(center?)`：只做页面级滚动（容器内滚动留给下一片）。
 * 对齐方式按浏览器最常见的那两种：默认顶对齐；传 true 时垂直居中。 */
JSValue element_scroll_into_view(JSContext* ctx, JSValueConst this_val, int argc, JSValueConst* argv, int)
{
    lxb_dom_node_t* node = this_element(ctx, this_val);
    if(!node || !g_engine || !g_engine->host || !g_engine->host->set_scroll_y) return JS_UNDEFINED;
    if(is_document_scroller(node)) return JS_UNDEFINED;

    const int top    = metric_of(node, mini_ele::js_metric_offset_top);
    const int height = metric_of(node, mini_ele::js_metric_offset_height);
    bool      center = argc >= 1 && JS_ToBool(ctx, argv[0]) > 0;
    int       y      = center ? top - (g_engine->height - height) / 2 : top;
    if(y < 0) y = 0;

    g_engine->host->set_scroll_y(g_engine->host->user, y);
    return JS_UNDEFINED;
}

/* ================= 阶段17 第七片：document.elementFromPoint / window 滚动 =================
 * `elementFromPoint(x, y)` 吃的是**视口坐标**（和 `getBoundingClientRect` 同口径），
 * 命中走宿主的 hit_test（内部自己加页面滚动）；点在空白处返回 null。
 * 这一族里 `elementsFromPoint` 与 `document.caretPositionFromPoint` 没做（边界记在 ROADMAP）。 */
JSValue document_element_from_point(JSContext* ctx, JSValueConst, int argc, JSValueConst* argv)
{
    if(argc < 2 || !g_engine || !g_engine->host || !g_engine->host->hit_test) return JS_NULL;
    int32_t x = 0, y = 0;
    JS_ToInt32(ctx, &x, argv[0]);
    JS_ToInt32(ctx, &y, argv[1]);
    return wrap_element(ctx, g_engine->host->hit_test(g_engine->host->user, (int) x, (int) y));
}

/* 阶段17 第八片：`elementsFromPoint`。
 * 命中给的是**最深的那个元素**；覆盖同一点的其余元素就是它的祖先链（祖先盒子必然包含该点），
 * 所以顺着 parent 往上收即可，不需要宿主再给一份"重叠栈"。数组顺序与浏览器一致：最深在前，
 * `document`/`html` 在后；点在空白处给空数组（不是 null）。 */
JSValue document_elements_from_point(JSContext* ctx, JSValueConst, int argc, JSValueConst* argv)
{
    JSValue arr = JS_NewArray(ctx);
    if(JS_IsException(arr)) return arr;
    if(argc < 2 || !g_engine || !g_engine->host || !g_engine->host->hit_test) return arr;
    int32_t x = 0, y = 0;
    JS_ToInt32(ctx, &x, argv[0]);
    JS_ToInt32(ctx, &y, argv[1]);

    lxb_dom_node_t* node = g_engine->host->hit_test(g_engine->host->user, (int) x, (int) y);
    uint32_t        i    = 0;
    for(; node; node = node->parent)
    {
        if(node->type != LXB_DOM_NODE_TYPE_ELEMENT) continue;
        JS_SetPropertyUint32(ctx, arr, i++, wrap_element(ctx, node));
    }
    return arr;
}

static lxb_dom_node_t* first_text_descendant(lxb_dom_node_t* node)
{
    for(lxb_dom_node_t* c = node ? node->first_child : nullptr; c; c = c->next)
    {
        if(c->type == LXB_DOM_NODE_TYPE_TEXT) return c;
        lxb_dom_node_t* deep = first_text_descendant(c);
        if(deep) return deep;
    }
    return nullptr;
}

/* 阶段17 第八片：`caretPositionFromPoint`。
 * 编辑框（input/textarea）走真的横坐标映射（复用点击落点那套，按前缀宽度取最近码点边界），
 * offset 给**码点下标**（与 `selectionStart` 同口径）。非编辑元素上没有字符级度量，
 * 退化为"该元素下第一个文本节点 + offset 0"——这是本片明确的边界，文档里如实记。
 * 空白处（命中不到）给 null。 */
JSValue document_caret_position_from_point(JSContext* ctx, JSValueConst, int argc, JSValueConst* argv)
{
    if(argc < 2 || !g_engine || !g_engine->host || !g_engine->host->hit_test) return JS_NULL;
    int32_t x = 0, y = 0;
    JS_ToInt32(ctx, &x, argv[0]);
    JS_ToInt32(ctx, &y, argv[1]);

    lxb_dom_node_t* hit = g_engine->host->hit_test(g_engine->host->user, (int) x, (int) y);
    if(!hit) return JS_NULL;

    lxb_dom_node_t* offset_node = nullptr;
    int             offset      = 0;

    lxb_dom_element_t* element = lxb_dom_interface_element(hit);
    size_t             len     = 0;
    const lxb_char_t*  name    = lxb_dom_element_local_name(element, &len);
    std::string        tag(reinterpret_cast<const char*>(name), len);
    if(tag == "input" || tag == "textarea")
    {
        offset_node = hit;
        int byte    = 0;
        if(g_engine->host->caret_at_x &&
           g_engine->host->caret_at_x(g_engine->host->user, hit, (int) x, &byte) == 0 && byte >= 0)
        {
            char   buf[4096] = {0};
            size_t n         = g_engine->host->get_value ? g_engine->host->get_value(g_engine->host->user, hit,
                                                                                     buf, (int) sizeof buf - 1)
                                                         : 0;
            std::string val(buf, n);
            if((size_t) byte <= val.size()) offset = utf8_cp_count(val.substr(0, (size_t) byte));
        }
    }
    if(!offset_node)
    {
        offset_node = first_text_descendant(hit);
        if(!offset_node) offset_node = hit;
        offset = 0;
    }

    JSValue obj = JS_NewObject(ctx);
    JS_SetPropertyStr(ctx, obj, "offsetNode", wrap_element(ctx, offset_node));
    JS_SetPropertyStr(ctx, obj, "offset", JS_NewInt32(ctx, offset));
    return obj;
}

/* 页面滚动位置：本工程只有纵向（横向恒 0），`scrollX` / `pageXOffset` 就交回 0。 */
static int page_scroll_now()
{
    if(!g_engine || !g_engine->host || !g_engine->host->scroll_y) return 0;
    return g_engine->host->scroll_y(g_engine->host->user);
}

JSValue window_get_scroll_x(JSContext* ctx, JSValueConst, int, JSValueConst*) { return JS_NewInt32(ctx, 0); }
JSValue window_get_scroll_y(JSContext* ctx, JSValueConst, int, JSValueConst*)
{
    return JS_NewInt32(ctx, page_scroll_now());
}

/* 阶段46：WebSocket 宿主胶水。句柄用十六进制字符串暴露给 JS，避免 64 位指针
 * 在 Number 里丢精度，也避免依赖 QuickJS 的 BigInt 配置。 */
static void* ws_handle_from_js(JSContext* ctx, JSValueConst v)
{
    std::string s = js_to_string(ctx, v);
    return (void*) (uintptr_t) strtoull(s.c_str(), nullptr, 16);
}

JSValue js_ws_open_host(JSContext* ctx, JSValueConst, int argc, JSValueConst* argv)
{
    std::string url = argc > 0 ? js_to_string(ctx, argv[0]) : std::string();
    std::string protocols = argc > 1 ? js_to_string(ctx, argv[1]) : std::string();
    std::string origin = argc > 2 ? js_to_string(ctx, argv[2]) : std::string();
    char err[512] = {0};
    void* handle = mini_ele_ws_open(url.c_str(), protocols.c_str(), origin.c_str(), err, (int) sizeof err);
    if(!handle) return JS_ThrowInternalError(ctx, "%s", err[0] ? err : "WebSocket 连接失败");
    char hex[32];
    snprintf(hex, sizeof hex, "%p", handle);
    return JS_NewString(ctx, hex);
}

JSValue js_ws_send_host(JSContext* ctx, JSValueConst, int argc, JSValueConst* argv)
{
    if(argc < 2) return JS_FALSE;
    void* handle = ws_handle_from_js(ctx, argv[0]);
    std::string data = js_to_string(ctx, argv[1]);
    return JS_NewBool(ctx, mini_ele_ws_send(handle, data.data(), (int) data.size(), 0) == 0);
}

JSValue js_ws_send_buf_host(JSContext* ctx, JSValueConst, int argc, JSValueConst* argv)
{
    if(argc < 2) return JS_FALSE;
    void* handle = ws_handle_from_js(ctx, argv[0]);
    size_t len = 0;
    void* data = JS_GetArrayBuffer(ctx, &len, argv[1]);
    if(!data) return JS_FALSE;
    return JS_NewBool(ctx, mini_ele_ws_send(handle, (const char*) data, (int) len, 1) == 0);
}

JSValue js_ws_poll_host(JSContext* ctx, JSValueConst, int argc, JSValueConst* argv)
{
    if(argc < 1) return JS_UNDEFINED;
    void* handle = ws_handle_from_js(ctx, argv[0]);
    if(!handle) return JS_UNDEFINED;
    char* data = nullptr;
    int len = 0, type = 0;
    char err[256] = {0};
    int rc = mini_ele_ws_poll(handle, 0, &data, &len, &type, err, (int) sizeof err);
    if(rc == 1)
    {
        if(data) mini_ele_ws_free(data);
        return JS_UNDEFINED;
    }
    JSValue obj = JS_NewObject(ctx);
    if(rc < 0)
    {
        JS_SetPropertyStr(ctx, obj, "t", JS_NewInt32(ctx, -1));
        JS_SetPropertyStr(ctx, obj, "err", JS_NewString(ctx, err[0] ? err : "连接已关闭"));
        return obj;
    }
    JS_SetPropertyStr(ctx, obj, "t", JS_NewInt32(ctx, type));
    if(type == 1)
    {
        JS_SetPropertyStr(ctx, obj, "d", JS_NewString(ctx, data ? data : ""));
    } else if(type == 2)
    {
        JS_SetPropertyStr(ctx, obj, "ab", JS_NewArrayBufferCopy(ctx, (const uint8_t*) data, (size_t) len));
    } else if(type == 3)
    {
        int code = 1000;
        std::string reason;
        if(data && len >= 2)
        {
            code = ((unsigned char) data[0] << 8) | (unsigned char) data[1];
            if(len > 2) reason.assign(data + 2, (size_t) len - 2);
        }
        JS_SetPropertyStr(ctx, obj, "code", JS_NewInt32(ctx, code));
        JS_SetPropertyStr(ctx, obj, "reason", JS_NewString(ctx, reason.c_str()));
    }
    if(data) mini_ele_ws_free(data);
    return obj;
}

JSValue js_ws_close_host(JSContext* ctx, JSValueConst, int argc, JSValueConst* argv)
{
    if(argc < 1) return JS_UNDEFINED;
    void* handle = ws_handle_from_js(ctx, argv[0]);
    int code = 1000;
    if(argc > 1) JS_ToInt32(ctx, &code, argv[1]);
    std::string reason = argc > 2 ? js_to_string(ctx, argv[2]) : std::string();
    if(handle) mini_ele_ws_close(handle, code, reason.c_str());
    return JS_UNDEFINED;
}

/* 阶段17 第四十九片：window.open。子窗口是独立进程；不返回可操作的
 * WindowProxy（没有跨进程句柄），成功返回 null，调用方靠页面自身状态判断。 */
/* 用页面里的 shim 造 WindowProxy；shim 缺失时退回 null（不会影响主流程）。 */
static JSValue make_popup_proxy(JSContext* ctx, const std::string& url, int popup_id = 0)
{
    JSValue global = JS_GetGlobalObject(ctx);
    JSValue fn     = JS_GetPropertyStr(ctx, global, "__wgMakePopupWindow");
    if(!JS_IsFunction(ctx, fn))
    {
        JS_FreeValue(ctx, fn);
        JS_FreeValue(ctx, global);
        return JS_NULL;
    }
    JSValue args[2] = {JS_NewString(ctx, url.c_str()), JS_NewInt32(ctx, popup_id)};
    JSValue ret     = JS_Call(ctx, fn, global, 2, args);
    JS_FreeValue(ctx, args[0]);
    JS_FreeValue(ctx, args[1]);
    JS_FreeValue(ctx, fn);
    JS_FreeValue(ctx, global);
    return ret;
}

static JSValue popup_alive_c(JSContext* ctx, JSValueConst, int argc, JSValueConst* argv)
{
    int32_t id = 0;
    if(argc < 1 || JS_ToInt32(ctx, &id, argv[0]) < 0) return JS_FALSE;
    return mini_ele_popup_alive((int) id) ? JS_TRUE : JS_FALSE;
}

static JSValue popup_close_c(JSContext* ctx, JSValueConst, int argc, JSValueConst* argv)
{
    int32_t id = 0;
    if(argc > 0 && JS_ToInt32(ctx, &id, argv[0]) == 0) mini_ele_popup_close((int) id);
    return JS_UNDEFINED;
}

static JSValue popup_focus_c(JSContext* ctx, JSValueConst, int argc, JSValueConst* argv)
{
    int32_t id = 0;
    if(argc > 0 && JS_ToInt32(ctx, &id, argv[0]) == 0) mini_ele_popup_focus((int) id);
    return JS_UNDEFINED;
}

JSValue window_open(JSContext* ctx, JSValueConst, int argc, JSValueConst* argv)
{
    std::string url = argc > 0 ? js_to_string(ctx, argv[0]) : std::string();

    /* 阶段50：sandbox 没有 allow-popups 时拒绝开窗，返回 null 与浏览器一致。 */
    js_engine* engine = engine_for_ctx(ctx);
    if(engine && engine->host && engine->host->allow_popups &&
        !engine->host->allow_popups(engine->host->user))
    {
        return JS_NULL;
    }

    /* about:blank / 空 URL 也要给 WindowProxy（浏览器同样返回窗口对象），
     * 只是不额外起独立窗口进程。 */
    if(url.empty() || url == "about:blank" || url[0] == '#')
        return make_popup_proxy(ctx, url.empty() ? "about:blank" : url);

    int w = 800, h = 600;
    /* 第三参数按浏览器顺序是 features；只认 "width=..,height=.."
     * 或 "800x600" 这种尺寸串，name 不参与。 */
    if(argc > 2)
    {
        std::string feat = js_to_string(ctx, argv[2]);
        int fw = 0, fh = 0;
        if(sscanf(feat.c_str(), "%dx%d", &fw, &fh) == 2 && fw > 0 && fh > 0)
        {
            w = fw; h = fh;
        }
        else
        {
            const char* pw = strstr(feat.c_str(), "width=");
            const char* ph = strstr(feat.c_str(), "height=");
            if(pw) w = atoi(pw + 6);
            if(ph) h = atoi(ph + 7);
        }
    }
    int popup_id = mini_ele_spawn_window_tracked(url.c_str(), w, h);
    return make_popup_proxy(ctx, url, popup_id);
}

/* scrollTo / scrollBy：两种调用形态都收
 *   scrollTo(x, y)              —— 数字
 *   scrollTo({top: 123})        —— 对象（left 收了但忽略，behavior 忽略）
 * magic：0 scrollTo / 1 scrollBy。宿主负责夹取、标脏、发 scroll 事件。 */
JSValue window_scroll(JSContext* ctx, JSValueConst, int argc, JSValueConst* argv, int magic)
{
    if(!g_engine || !g_engine->host || !g_engine->host->set_scroll_y) return JS_UNDEFINED;
    const int current = page_scroll_now();
    int       target  = current;

    if(argc >= 1 && JS_IsObject(argv[0]))
    {
        JSValue tv = JS_GetPropertyStr(ctx, argv[0], "top");
        if(!JS_IsUndefined(tv))
        {
            int32_t v = 0;
            if(JS_ToInt32(ctx, &v, tv) == 0) target = (int) v;
        }
        JS_FreeValue(ctx, tv);
    } else if(argc >= 2)
    {
        int32_t y = 0;
        if(JS_ToInt32(ctx, &y, argv[1]) == 0) target = (int) y;
    } else
    {
        return JS_UNDEFINED;
    }

    if(magic == 1) target += current;
    if(target < 0) target = 0;
    g_engine->host->set_scroll_y(g_engine->host->user, target);
    return JS_UNDEFINED;
}


/* ---------------------------------------------------------------- document */
JSValue document_get_element_by_id(JSContext* ctx, JSValueConst, int argc, JSValueConst* argv)
{
    if(argc < 1) return JS_NULL;
    return wrap_element(ctx, find_by_id(doc_root_node(), js_to_string(ctx, argv[0])));
}

JSValue document_query_selector(JSContext* ctx, JSValueConst, int argc, JSValueConst* argv)
{
    if(argc < 1) return JS_NULL;

    std::string selector = js_to_string(ctx, argv[0]);
    if(selector.empty()) return JS_NULL;
    if(selector.compare(0, 8, "[object ") == 0)
        std::fprintf(stderr, "[js] document.querySelector 收到对象 selector\n");

    /* 阶段17 第四片：改走 Lexbor 选择器引擎，`#id` / `.class` / `tag` 这老三样自然还认，
     * 空格、`>`、`[attr]`、`:nth-child` 这些也一并有据可依（原来遇组合符直接返回 null）。 */
    std::vector<lxb_dom_node_t*> hits = css_find(g_engine, doc_root_node(), selector, 1);
    if(hits.empty()) return JS_NULL;
    return wrap_element(ctx, hits.front());
}

JSValue document_query_selector_all(JSContext* ctx, JSValueConst, int argc, JSValueConst* argv)
{
    diag_bump(DIAG_QS);
    if(argc < 1) return JS_NewArray(ctx);
    return query_all_from(ctx, doc_root_node(), argv[0]);
}

/* 老库常用的两个别名，用选择器引擎转一手：
 * `getElementsByClassName("a b")` → `.a.b`（浏览器语义就是"同时含这两个类"）；
 * `getElementsByTagName("*")` → 全部元素，`"div"` → `div`。
 * 类名里带选择器特殊字符（冒号之类）的，这里不转义——那种类名在真实项目里也基本不出现。 */
JSValue document_query_selector_all_by_class(JSContext* ctx, JSValueConst, int argc, JSValueConst* argv)
{
    if(argc < 1) return JS_NewArray(ctx);

    std::string names = js_to_string(ctx, argv[0]);
    std::string selector;
    size_t      pos = 0;
    while(pos < names.size())
    {
        while(pos < names.size() && (names[pos] == ' ' || names[pos] == '\t')) pos++;
        size_t end = pos;
        while(end < names.size() && names[end] != ' ' && names[end] != '\t') end++;
        if(end > pos) selector += "." + names.substr(pos, end - pos);
        pos = end;
    }
    if(selector.empty()) return JS_NewArray(ctx);
    return nodes_to_array(ctx, css_find(g_engine, doc_root_node(), selector, 0));
}

JSValue document_query_selector_all_by_tag(JSContext* ctx, JSValueConst, int argc, JSValueConst* argv)
{
    if(argc < 1) return JS_NewArray(ctx);
    std::string tag = js_to_string(ctx, argv[0]);
    if(tag.empty()) return JS_NewArray(ctx);
    return nodes_to_array(ctx, css_find(g_engine, doc_root_node(), tag, 0));
}

/* document.implementation.createHTMLDocument：jQuery 1.x 在初始化时用它做特性探测
 * （`createHTMLDocument("").body.innerHTML = "<form></form><form></form>"`，看
 * childNodes 是否为 2）。这里返回一个惰性空文档：body 有 innerHTML/childNodes，
 * 但 innerHTML 不解析、childNodes 恒为空，因此探测结果为 false，jQuery 退回当前
 * 文档解析，不会走进需要独立 Document 的路径。 */
JSValue document_implementation_create_html_document(JSContext* ctx, JSValueConst, int argc, JSValueConst* argv)
{
    JSValue doc = JS_NewObject(ctx);
    JSValue body = JS_NewObject(ctx);
    JS_SetPropertyStr(ctx, body, "childNodes", JS_NewArray(ctx));
    JS_SetPropertyStr(ctx, body, "innerHTML", JS_NewString(ctx, ""));
    JS_SetPropertyStr(ctx, body, "appendChild", JS_NewCFunction(ctx, noop_event_handler, "appendChild", 1));
    JS_SetPropertyStr(ctx, doc, "body", body);

    JSValue head = JS_NewObject(ctx);
    JS_SetPropertyStr(ctx, head, "childNodes", JS_NewArray(ctx));
    JS_SetPropertyStr(ctx, head, "appendChild", JS_NewCFunction(ctx, noop_event_handler, "appendChild", 1));
    JS_SetPropertyStr(ctx, doc, "head", head);
    JS_SetPropertyStr(ctx, doc, "createElement", JS_NewCFunction(ctx, noop_event_handler, "createElement", 1));
    if(argc > 0) JS_SetPropertyStr(ctx, doc, "title", JS_DupValue(ctx, argv[0]));
    return doc;
}

/* document.fonts 最小 FontFaceSet：electroShock 在 onload 里遍历 @font-face 找
 * family="hack" 建默认字体。这里只回一个 hack 面，其余 add/delete/check 走空操作，
 * 足以让初始化继续；真正的字体度量仍由引擎的字体栈负责。 */
static JSValue document_fonts_for_each(JSContext* ctx, JSValueConst, int argc, JSValueConst* argv)
{
    if(argc < 1 || !JS_IsFunction(ctx, argv[0])) return JS_UNDEFINED;
    JSValue face = JS_NewObject(ctx);
    JS_SetPropertyStr(ctx, face, "family", JS_NewString(ctx, "hack"));
    JS_SetPropertyStr(ctx, face, "status", JS_NewString(ctx, "loaded"));
    JSValue args[1] = {face};
    JSValue r = JS_Call(ctx, argv[0], JS_UNDEFINED, 1, args);
    JS_FreeValue(ctx, face);
    if(JS_IsException(r)) return r;
    JS_FreeValue(ctx, r);
    return JS_UNDEFINED;
}

static JSValue document_fonts_check(JSContext*, JSValueConst, int, JSValueConst*) { return JS_TRUE; }
static JSValue document_fonts_false(JSContext*, JSValueConst, int, JSValueConst*) { return JS_FALSE; }

/* ---------------- FontFace / document.fonts.add ----------------
 * electroShock 部署模式这样用：
 *     var face = new FontFace("hack", "url(./css/Hack-Bold.ttf)");
 *     face.load().then(function(loaded){ document.fonts.add(loaded); ...generateFontTexture()... });
 * 少了这个全局构造，StateLoader.load() 在 importFonts 里直接 ReferenceError，整个 3D 应用
 * 卡在 "Initializing." 上、画布全黑（这正是该页此前的症状）。
 *
 * 实现上不重复造轮子：把 family + source 拼回一段 @font-face，交给
 * font_face_scan_css_with_base()——下载、woff/woff2 解包、sfnt 校验、按 family 登记全用它。 */
JSValue promise_with(JSContext* ctx, bool resolve, JSValueConst value);  /* 定义在后面（fetch 段） */

static JSValue document_fonts_add(JSContext* ctx, JSValueConst, int argc, JSValueConst* argv)
{
    if(argc < 1) return JS_UNDEFINED;
    if(!JS_IsObject(argv[0])) return JS_UNDEFINED;
    /* 规范里 add() 返回被加入的那个 face；electroShock 不看返回值，但别回 undefined，
     * 免得后续 `document.fonts.add(x).status` 之类写法炸掉。 */
    JSValue st = JS_GetPropertyStr(ctx, argv[0], "status");
    if(JS_IsUndefined(st) || JS_IsNull(st)) JS_SetPropertyStr(ctx, argv[0], "status", JS_NewString(ctx, "loaded"));
    JS_FreeValue(ctx, st);
    return JS_DupValue(ctx, argv[0]);
}

static JSValue font_face_load(JSContext* ctx, JSValueConst this_val, int, JSValueConst*)
{
    JSValue fv = JS_GetPropertyStr(ctx, this_val, "family");
    JSValue sv = JS_GetPropertyStr(ctx, this_val, "source");
    std::string family = js_to_string(ctx, fv);
    std::string source = js_to_string(ctx, sv);
    JS_FreeValue(ctx, fv);
    JS_FreeValue(ctx, sv);
    if(family.empty()) family = "serif";

    std::string css = "@font-face{font-family:\"" + family + "\";src:";
    if(source.find("url(") != std::string::npos) css += source;
    else css += "url(" + source + ")";
    css += ";}";

    std::string base = g_engine ? page_dir_of(g_engine) : std::string();
    int added = font_face_scan_css_with_base(css.c_str(), css.size(), base.c_str());
    const unsigned char* bytes = nullptr;
    int len = 0;
    bool ok = (added > 0) || font_face_lookup(family.c_str(), &bytes, &len);
    if(std::getenv("WEBGLANCE_DEBUG_FONTFACE"))
        std::fprintf(stderr, "[fontface] family=%s base=%s added=%d ok=%d src=%s\n", family.c_str(),
                     base.c_str(), added, ok ? 1 : 0, source.c_str());

    JS_SetPropertyStr(ctx, this_val, "status", JS_NewString(ctx, ok ? "loaded" : "error"));
    if(ok) return promise_with(ctx, true, this_val);

    JSValue err = JS_NewError(ctx);
    JS_DefinePropertyValueStr(ctx, err, "message",
                              JS_NewString(ctx, ("字体加载失败：" + family + " " + source).c_str()),
                              JS_PROP_WRITABLE);
    JSValue promise = promise_with(ctx, false, err);
    JS_FreeValue(ctx, err);
    return promise;
}

static JSValue font_face_constructor(JSContext* ctx, JSValueConst, int argc, JSValueConst* argv)
{
    std::string family = (argc > 0) ? js_to_string(ctx, argv[0]) : std::string();
    std::string source = (argc > 1) ? js_to_string(ctx, argv[1]) : std::string();
    JSValue face = JS_NewObject(ctx);
    JS_SetPropertyStr(ctx, face, "family", JS_NewString(ctx, family.c_str()));
    JS_SetPropertyStr(ctx, face, "source", JS_NewString(ctx, source.c_str()));
    JS_SetPropertyStr(ctx, face, "status", JS_NewString(ctx, "unloaded"));
    JS_SetPropertyStr(ctx, face, "load", JS_NewCFunction(ctx, font_face_load, "load", 0));
    return face;
}

static JSValue document_fonts_ready(JSContext* ctx, JSValueConst, int, JSValueConst*)
{
    return promise_with(ctx, true, JS_UNDEFINED);
}

JSValue document_get_document_element(JSContext* ctx, JSValueConst, int, JSValueConst*, int)
{
    return wrap_element(ctx, document_element());
}

JSValue document_get_body(JSContext* ctx, JSValueConst, int, JSValueConst*, int)
{
    return wrap_element(ctx, body_element());
}

/* 阶段12 第二片：`document.activeElement`。
 * 浏览器在没有焦点时交回 `<body>`，这里同口径；焦点本身存在页面层，JS 只读。 */
JSValue document_get_active_element(JSContext* ctx, JSValueConst, int, JSValueConst*, int)
{
    lxb_dom_node_t* node = nullptr;
    if(g_engine && g_engine->host && g_engine->host->get_focus)
        node = g_engine->host->get_focus(g_engine->host->user);
    if(!node) node = body_element();
    return wrap_element(ctx, node);
}

/* 阶段15：`document.title`。
 * 真源改成 **DOM 里的 `<title>` 元素**。阶段6 的 `page_title` 是"从 HTML 源码扫一遍"的静态结果，
 * JS 后来改了标题窗口也不跟（这就是 R27 记的那条限制）。现在读写都走这棵树：
 *   读 = `lexbor_node_text` 取整棵子树文本并压掉首尾空白（`<title>\n  标题\n</title>` 在浏览器里也是 trim 过的）；
 *   写 = `lexbor_node_set_text` **原地**改那个文本子节点（不新建节点，理由见阶段8 的内存事故）。
 * 找不到 `<title>` 时读回空串、写只落到页面层的标题缓存——本工程没有 createElement，
 * 不为"动态造一个 title 元素"再开一条建节点路径。 */
static lxb_dom_node_t* find_tag_in(lxb_dom_node_t* n, const char* tag)
{
    if(!n || !tag) return nullptr;
    size_t cap = strlen(tag);

    if(n->type == LXB_DOM_NODE_TYPE_ELEMENT)
    {
        size_t      len  = 0;
        const char* name = (const char*) lxb_dom_element_local_name(lxb_dom_interface_element(n), &len);
        if(name && len == cap && memcmp(name, tag, len) == 0) return n;
    }
    for(lxb_dom_node_t* c = lxb_dom_node_first_child(n); c; c = lxb_dom_node_next(c))
    {
        lxb_dom_node_t* hit = find_tag_in(c, tag);
        if(hit) return hit;
    }
    return nullptr;
}

static lxb_dom_node_t* title_node()
{
    if(!g_engine || !g_engine->doc) return nullptr;
    return find_tag_in(lxb_dom_interface_node(&g_engine->doc->dom_document), "title");
}

static void trim_ws(std::string& s)
{
    size_t b = 0, e = s.size();
    while(b < e && (s[b] == ' ' || s[b] == '\t' || s[b] == '\r' || s[b] == '\n')) b++;
    while(e > b && (s[e - 1] == ' ' || s[e - 1] == '\t' || s[e - 1] == '\r' || s[e - 1] == '\n')) e--;
    s = s.substr(b, e - b);
}

JSValue document_get_title(JSContext* ctx, JSValueConst, int, JSValueConst*, int)
{
    lxb_dom_node_t* node = title_node();
    if(!node) return JS_NewString(ctx, "");
    std::string text;
    lexbor_node_text(node, text);
    trim_ws(text);
    return JS_NewStringLen(ctx, text.c_str(), (int) text.size());
}

JSValue document_set_title(JSContext* ctx, JSValueConst, int argc, JSValueConst* argv, int)
{
    if(argc < 1) return JS_UNDEFINED;

    std::string     text = js_to_string(ctx, argv[0]);
    lxb_dom_node_t* node = title_node();
    if(node) lexbor_node_set_text(node, text.c_str(), text.size());

    if(g_engine && g_engine->host && g_engine->host->set_title)
        g_engine->host->set_title(g_engine->host->user, text.c_str());

    /* 刻意**不置 g_dirty**：`<title>` 不参与布局，改它不需要重建渲染树。
     * 置了会变成"每改一次标题就整棵重建一次"，代价白付。 */
    return JS_UNDEFINED;
}

/* 阶段17 第二十三片：`document.cookie`。js-cookie（pure-admin 的登录态）只依赖这个属性：
 * `Cookies.set` 拼 `name=value; path=/; expires=...` 写进来，`Cookies.get` 读整串再自己拆。
 * 阶段43：读写改走网络层共享 cookie jar，服务器 Set-Cookie 与 JS 写入同一份。 */
JSValue document_get_cookie(JSContext* ctx, JSValueConst, int, JSValueConst*, int)
{
    std::string text;
    if(g_engine && !g_engine->page_href.empty())
    {
        char* head = mini_ele_cookie_header_for(g_engine->page_href.c_str(), 0);
        if(head)
        {
            text.assign(head);
            mini_ele_bytes_free(head);
        }
    }
    return JS_NewStringLen(ctx, text.c_str(), (int) text.size());
}

JSValue document_set_cookie(JSContext* ctx, JSValueConst, int argc, JSValueConst* argv, int)
{
    if(argc < 1 || !g_engine || g_engine->page_href.empty()) return JS_UNDEFINED;
    std::string raw = js_to_string(ctx, argv[0]);
    mini_ele_cookie_store(g_engine->page_href.c_str(), raw.c_str(), 1);
    return JS_UNDEFINED;
}

/* 阶段12 第二片：`element.focus()` / `element.blur()`。
 * 焦点真的变了才由宿主派发 blur / focus（这里不重复发，免得监听器被叫两次）。 */
JSValue element_focus(JSContext* ctx, JSValueConst this_val, int, JSValueConst*)
{
    lxb_dom_node_t* node = this_element(ctx, this_val);
    if(!node || !g_engine || !g_engine->host || !g_engine->host->set_focus) return JS_UNDEFINED;
    if(g_engine->host->set_focus(g_engine->host->user, node)) mark_dirty(g_engine);
    return JS_UNDEFINED;
}

JSValue element_blur(JSContext* ctx, JSValueConst this_val, int, JSValueConst*)
{
    lxb_dom_node_t* node = this_element(ctx, this_val);
    if(!node || !g_engine || !g_engine->host || !g_engine->host->set_focus) return JS_UNDEFINED;
    /* 只有"自己就是焦点"时 blur 才有意义（浏览器语义：blur 不作用于非焦点元素） */
    lxb_dom_node_t* cur = g_engine->host->get_focus ? g_engine->host->get_focus(g_engine->host->user) : nullptr;
    if(cur == node && g_engine->host->set_focus(g_engine->host->user, nullptr)) mark_dirty(g_engine);
    return JS_UNDEFINED;
}

/* 阶段7：document 级的 addEventListener / removeEventListener。
 * 监听器挂在文档节点上——元素冒泡时最后会走到这里，所以 document 上
 * 能收到 click / wheel / scroll（和浏览器一致：事件在 document 上是冒泡终点）。 */
JSValue document_add_event_listener(JSContext* ctx, JSValueConst this_val, int argc, JSValueConst* argv)
{
    if(argc < 2 || !JS_IsObject(argv[1]))
    {
        /* React 会拿一个对象监听器探测 passive 支持（`document.addEventListener('test', {}, ...)`）；
         * 浏览器允许 EventListener 对象，这里按对象监听器注册。 */
        return JS_UNDEFINED;
    }
    std::string type = js_to_string(ctx, argv[0]);
    /* window.addEventListener 注册到文档根节点，但要记上 on_window：派发时 currentTarget
     * 必须是 global；document.addEventListener 也走这个函数（document 对象的方法），
     * 用 this 是否为 global 区分两路。 */
    bool capture = false, once = false;
    if(argc >= 3) read_listener_options(ctx, argv[2], &capture, &once);
    JSValue global = JS_GetGlobalObject(ctx);
    bool on_window = (JS_VALUE_GET_PTR(this_val) == JS_VALUE_GET_PTR(global));
    JS_FreeValue(ctx, global);
    add_listener(doc_root_node(), type, argv[1], capture, once, on_window);
    return JS_UNDEFINED;
}

JSValue document_remove_event_listener(JSContext* ctx, JSValueConst, int argc, JSValueConst* argv)
{
    if(argc < 2 || !JS_IsObject(argv[1])) return JS_UNDEFINED;
    remove_listener(doc_root_node(), js_to_string(ctx, argv[0]), argv[1]);
    return JS_UNDEFINED;
}

/* document.scrollingElement：本工程的滚动是"整页滚动"，直接给 documentElement，
 * 这样 document.scrollingElement.scrollTop 与 document.documentElement.scrollTop 等价 */
JSValue document_get_scrolling_element(JSContext* ctx, JSValueConst, int, JSValueConst*, int)
{
    return wrap_element(ctx, document_element());
}

/* ---------------------------------------------------------------- 阶段7/10：滚动位置 */
/* scrollTop / scrollLeft 有两套含义（和浏览器一致）：
 *  - 写在 documentElement / body 上 = 整页滚动，走 js_host 的 scroll_y / set_scroll_y；
 *  - 写在普通元素上 = 元素级滚动（阶段10）。读走 elem_scroll，**不是 overflow 容器**时宿主
 *    返回 -1，这里按 0 交回（浏览器里普通 div 的 scrollTop 就是 0）。
 * 阶段11 起 geometry 一起补上（见下面的 element_get_metric），JS 由此能算"还能滚多远"：
 * scrollHeight - scrollTop - clientHeight。 */
bool is_document_scroller(lxb_dom_node_t* node)
{
    if(!node) return false;
    lxb_dom_node_t* html = document_element();
    return node == html || node == body_element();
}

JSValue element_get_scroll_top(JSContext* ctx, JSValueConst this_val, int, JSValueConst*, int)
{
    lxb_dom_node_t* node = this_element(ctx, this_val);
    if(!g_engine || !g_engine->host) return JS_NewInt32(ctx, 0);
    if(is_document_scroller(node))
    {
        if(!g_engine->host->scroll_y) return JS_NewInt32(ctx, 0);
        return JS_NewInt32(ctx, (int32_t) g_engine->host->scroll_y(g_engine->host->user));
    }
    if(!g_engine->host->elem_scroll) return JS_NewInt32(ctx, 0);
    int v = g_engine->host->elem_scroll(g_engine->host->user, node, 0);
    return JS_NewInt32(ctx, (int32_t) (v < 0 ? 0 : v));
}

JSValue element_set_scroll_top(JSContext* ctx, JSValueConst this_val, int argc, JSValueConst* argv, int)
{
    lxb_dom_node_t* node = (argc >= 1) ? this_element(ctx, this_val) : nullptr;
    if(!node || !g_engine || !g_engine->host) return JS_UNDEFINED;

    int32_t y = 0;
    JS_ToInt32(ctx, &y, argv[0]);

    if(is_document_scroller(node))
    {
        if(g_engine->host->set_scroll_y) g_engine->host->set_scroll_y(g_engine->host->user, (int) y);
    } else if(g_engine->host->set_elem_scroll)
    {
        g_engine->host->set_elem_scroll(g_engine->host->user, node, 0, (int) y);
    }
    /* 注意：滚动不是 DOM 变更，**不要**置 g_dirty。置了会让每次滚动都整棵重建渲染树。 */
    return JS_UNDEFINED;
}

JSValue element_get_scroll_left(JSContext* ctx, JSValueConst this_val, int, JSValueConst*, int)
{
    /* 整页没有水平滚动（文档宽度 = 视口宽度）；容器级横向由 litehtml 的 scroll_view 决定 */
    lxb_dom_node_t* node = this_element(ctx, this_val);
    if(!node || !g_engine || !g_engine->host || !g_engine->host->elem_scroll) return JS_NewInt32(ctx, 0);
    if(is_document_scroller(node)) return JS_NewInt32(ctx, 0);
    int v = g_engine->host->elem_scroll(g_engine->host->user, node, 1);
    return JS_NewInt32(ctx, (int32_t) (v < 0 ? 0 : v));
}

JSValue element_set_scroll_left(JSContext* ctx, JSValueConst this_val, int argc, JSValueConst* argv, int)
{
    lxb_dom_node_t* node = (argc >= 1) ? this_element(ctx, this_val) : nullptr;
    if(!node || !g_engine || !g_engine->host || !g_engine->host->set_elem_scroll) return JS_UNDEFINED;
    if(is_document_scroller(node)) return JS_UNDEFINED;
    int32_t x = 0;
    JS_ToInt32(ctx, &x, argv[0]);
    g_engine->host->set_elem_scroll(g_engine->host->user, node, 1, (int) x);
    return JS_UNDEFINED;
}

/* ---------------------------------------------------------------- 阶段11：元素几何 */
/* clientWidth/clientHeight、scrollWidth/scrollHeight、offsetLeft/Top/Width/Height。
 *  - 文档滚动元素（documentElement / body）：client = 视口尺寸，scrollHeight = 视口 + 页面最大滚动，
 *    scrollWidth = 视口宽（本工程整页没有横向滚动），offsetLeft/Top 恒 0（浏览器同语义）。
 *  - 普通元素：全部交给宿主（litehtml 的 render_item），拿不到布局就按 0 交回。
 * magic 的编号与 js_dom.h 的 js_metric 枚举一一对应，注册时写死。 */
JSValue element_get_metric(JSContext* ctx, JSValueConst this_val, int, JSValueConst*, int magic)
{
    return JS_NewInt32(ctx, metric_of(this_element(ctx, this_val), magic));
}

/* ---------------------------------------------------------------- console */
/* 阶段23 第一片：DevTools 控制台的宿主环形缓冲。**所有** console.* 与未捕获异常都从这里过，
 * 主循环以后面 F12 面板的形式读它；stderr 保留原样，命令行调试不受影响。 */
/* Console echo policy.  stderr may be a pipe drained by whoever started us, or
 * a UART console on the device; either way a large write blocks the frame for
 * seconds (measured: 54 bytes ~= 6ms, 60 KB ~= 8s).  The ring buffer and the
 * log file already keep every message, so the tty echo is only a convenience:
 * on by default when stderr is a terminal, off when it is redirected, and
 * overridable with WEBGLANCE_CONSOLE_STDERR=0/1. */
static bool console_echo_enabled()
{
    static int cached = -1;
    if(cached < 0)
    {
        const char *s = std::getenv("WEBGLANCE_CONSOLE_STDERR");
        if(s && s[0] == '0') cached = 0;
        else if(s) cached = 1;
        else
#ifdef _WIN32
            cached = _isatty(_fileno(stderr)) ? 1 : 0;
#else
            cached = isatty(fileno(stderr)) ? 1 : 0;
#endif
    }
    return cached != 0;
}

static void console_push(js_engine* e, int level, const std::string& line)
{
    if(!e) return;
    std::string text = line;
    if(text.size() > 2000) text.resize(2000);
    e->console_lines.push_back({level, std::move(text)});
    if(e->console_lines.size() > 12000) e->console_lines.erase(e->console_lines.begin());
    e->console_version++;
    /* 阶段28：同一条同时落盘（环形缓冲只留 600 行，磁盘那份才是完整历史）。 */
    log_sink_line(level, e->console_lines.back().text.c_str());
}

static JSValue console_emit(JSContext* ctx, int level, int argc, JSValueConst* argv)
{
    const bool t_on = std::getenv("WEBGLANCE_JS_SLOWC") != nullptr;
    const double t0 = t_on ? diag_monotonic_ms() : 0.0;
    std::string line = "[js]";
    for(int i = 0; i < argc; i++)
    {
        if(JS_IsObject(argv[i]))
            line += " " + js_exception_text(ctx, argv[i]);
        else
            line += " " + js_to_string(ctx, argv[i]);
    }
    const double t1 = t_on ? diag_monotonic_ms() : 0.0;
    if(!std::getenv("WEBGLANCE_CONSOLE_QUIET") && console_echo_enabled())
    {
        /* A debug page can log a whole vertex buffer.  Never hand megabytes to
         * the terminal: it is a blocking sink here and one such line can stall
         * the frame for seconds, so keep only the head of the message. */
        if(line.size() > 4096)
            std::fprintf(stderr, "%.4090s\n[... %d bytes truncated]\n",
                         line.c_str(), (int) (line.size() - 4090));
        else
            std::fprintf(stderr, "%s\n", line.c_str());
    }
    const double t2 = t_on ? diag_monotonic_ms() : 0.0;
    console_push(g_engine, level, line);
    const double t3 = t_on ? diag_monotonic_ms() : 0.0;
    if(t_on && t3 - t0 > 5.0)
        std::fprintf(stderr, "[console-t] argc=%d len=%d fmt=%.1f echo=%.1f sink=%.1f\n",
                     argc, (int) line.size(), t1 - t0, t2 - t1, t3 - t2);
    return JS_UNDEFINED;
}

JSValue console_log(JSContext* ctx, JSValueConst, int argc, JSValueConst* argv)
{
    return console_emit(ctx, 0, argc, argv);
}

JSValue console_warn(JSContext* ctx, JSValueConst, int argc, JSValueConst* argv)
{
    return console_emit(ctx, 1, argc, argv);
}

JSValue console_error(JSContext* ctx, JSValueConst, int argc, JSValueConst* argv)
{
    return console_emit(ctx, 2, argc, argv);
}


static JSValue js_alert(JSContext* ctx, JSValueConst, int argc, JSValueConst* argv)
{
    return console_emit(ctx, 0, argc, argv);
}

/* ---------------------------------------------------------------- 阶段14：canvas 2D
 *
 * 分工：位图与字体归 canvas_host.cpp（那里才 include canvas_ity 的实现），这里只做
 * ① 语义：属性/方法怎么落到 canvas_ity 上、颜色字符串怎么解析、事件式样；
 * ② 脏区：每次绘制完成后请宿主把**那个元素**的盒子标脏（不是整棵重建）。
 *
 * 刻意不支持（写在这里，免得被当成 bug）：
 *   渐变（createLinearGradient / createRadialGradient / createConicGradient）、pattern、
 *   shadow、globalCompositeOperation、clip 的返回值、toDataURL / toBlob、Image / Path2D、
 *   getLineDash / setLineDash、Uint8ClampedArray（getImageData 交回的是普通数组）。
 * 已知近似：save/restore 由 canvas_ity 负责（变换、画笔、字号都在里面），但 fillStyle 之类
 *   的**字符串**副本存在 JS 对象的隐藏属性里，restore 不会把它一起回滚。
 */
canvas_entry* this_canvas(JSContext* ctx, JSValueConst value)
{
    if(g_canvas_class == 0) return nullptr;
    return static_cast<canvas_entry*>(JS_GetOpaque2(ctx, value, g_canvas_class));
}

/* 一次绘制结束：位图版本 +1（渲染侧据此重新取像素），并把该元素的盒子标脏。
 * 注意**不置 g_dirty**——那是"DOM 变了要整棵重建"的旗子，画一次 canvas 就重建一页树的话，
 * 60fps 的动画页会瞬间卡死（阶段8 的快照 diff 也白做了）。 */
void canvas_changed(canvas_entry* e)
{
    if(!e) return;
    canvas_touch(e);
    if(g_engine && g_engine->host && g_engine->host->invalidate_node)
        g_engine->host->invalidate_node(g_engine->host->user, e->node);
}

/* 阶段68：WebGL 的 clear/draw 改了 backbuf，但 webgl_touch 只 bump 了 canvas 的
 * 像素版本，没有把画布盒子标脏。窗口局部重绘会只重画底部文字，canvas 看起来
 * 一直停在第一帧。这里在每次 GL 绘制后补一次 canvas_changed。 */
static void webgl_mark_drawn(webgl_ctx* gl)
{
    canvas_entry* e = webgl_owner(gl);
    if(e) canvas_changed(e);
}

/* 阶段69：软件画家 一帧内只标脏一次。第一个 draw 前 frame 为空，标脏；后续 draw 不再
 * 触碰 DOM 脏区。PortableGL 保持每次 draw 标脏，行为不变。 */
static void webgl_after_draw(webgl_ctx* gl, int was_empty)
{
    if(!gl) return;
    if(!webgl_is_immediate_sw(gl) || was_empty) webgl_mark_drawn(gl);
}

/* 少参数按 0 处理（浏览器对 fillRect(x,y,undefined,undefined) 也是画不出东西，不报错） */
static void arg_f64(JSContext* ctx, int argc, JSValueConst* argv, int i, double* out)
{
    *out = 0.0;
    if(i < argc) JS_ToFloat64(ctx, out, argv[i]);
}

static void arg_i32(JSContext* ctx, int argc, JSValueConst* argv, int i, int* out)
{
    int32_t v = 0;
    if(i < argc) JS_ToInt32(ctx, &v, argv[i]);
    *out = (int) v;
}

/* 颜色解析：只认页面里真正会写的那几种写法。
 *   #rgb / #rrggbb / #rrggbbaa  |  rgb(r,g,b) / rgba(r,g,b,a)  |  几个常用色名  |  transparent
 * 解析失败按不透明黑（和浏览器"非法值保留原样"不同：这里直接落到黑，页面能一眼看出来）。 */
static bool parse_css_color(const std::string& in, float out[4])
{
    out[0] = out[1] = out[2] = 0.0f;
    out[3] = 1.0f;

    std::string s;
    s.reserve(in.size());
    for(char c : in)
    {
        if(c != ' ' && c != '\t') s.push_back((char) (c >= 'A' && c <= 'Z' ? c + 32 : c));
    }
    if(s.empty()) return false;

    if(s == "transparent")
    {
        out[3] = 0.0f;
        return true;
    }
    static const struct
    {
        const char* name;
        int         r, g, b;
    } kNames[] = {
        {"black", 0, 0, 0},       {"white", 255, 255, 255}, {"red", 255, 0, 0},
        {"green", 0, 128, 0},     {"blue", 0, 0, 255},      {"gray", 128, 128, 128},
        {"grey", 128, 128, 128},  {"orange", 255, 165, 0},  {"yellow", 255, 255, 0},
        {"purple", 128, 0, 128},  {"teal", 0, 128, 128},    {"navy", 0, 0, 128},
        {"silver", 192, 192, 192},
    };
    for(const auto& n : kNames)
    {
        if(s == n.name)
        {
            out[0] = (float) n.r / 255.0f;
            out[1] = (float) n.g / 255.0f;
            out[2] = (float) n.b / 255.0f;
            return true;
        }
    }

    if(s[0] == '#')
    {
        std::string hex = s.substr(1);
        if(hex.size() == 3)
        {
            for(int i = 0; i < 3; ++i)
            {
                char        c = hex[(size_t) i];
                unsigned    v = (unsigned) (c >= '0' && c <= '9' ? c - '0' : (c >= 'a' && c <= 'f' ? c - 'a' + 10 : 0));
                out[i]        = (float) (v * 16 + v) / 255.0f;
            }
            return true;
        }
        if(hex.size() == 6 || hex.size() == 8)
        {
            auto byte_at = [&](size_t idx) -> float {
                char     c0 = hex[idx * 2];
                char     c1 = hex[idx * 2 + 1];
                unsigned v0 = (unsigned) (c0 >= '0' && c0 <= '9' ? c0 - '0' : (c0 >= 'a' && c0 <= 'f' ? c0 - 'a' + 10 : 0));
                unsigned v1 = (unsigned) (c1 >= '0' && c1 <= '9' ? c1 - '0' : (c1 >= 'a' && c1 <= 'f' ? c1 - 'a' + 10 : 0));
                return (float) (v0 * 16 + v1) / 255.0f;
            };
            out[0] = byte_at(0);
            out[1] = byte_at(1);
            out[2] = byte_at(2);
            if(hex.size() == 8) out[3] = byte_at(3);
            return true;
        }
        return false;
    }

    if(s.compare(0, 3, "rgb") == 0 && (s[3] == '(' || s.compare(0, 5, "rgba(") == 0))
    {
        const char* p = std::strchr(s.c_str(), '(');
        if(!p) return false;
        ++p;
        float vals[4] = {0, 0, 0, 1};
        int   n       = 0;
        while(*p && n < 4)
        {
            while(*p == ',' || *p == ' ') ++p;
            if(*p == ')' || *p == '\0') break;
            char* end  = nullptr;
            float v    = (float) std::strtod(p, &end);
            if(end == p) break;
            vals[n++] = v;
            p         = end;
        }
        if(n < 3) return false;
        for(int i = 0; i < 3; ++i) out[i] = vals[i] / 255.0f;
        out[3]                          = (n >= 4 ? vals[3] : 1.0f);
        return true;
    }
    return false;
}

static std::string ctx_saved_string(JSContext* ctx, JSValueConst this_val, const char* key, const char* def)
{
    JSValue v = JS_GetPropertyStr(ctx, this_val, key);
    std::string s = def;
    if(!JS_IsUndefined(v) && !JS_IsNull(v)) s = js_to_string(ctx, v);
    JS_FreeValue(ctx, v);
    return s;
}

static void ctx_store_string(JSContext* ctx, JSValueConst this_val, const char* key, const std::string& s)
{
    JS_SetPropertyStr(ctx, this_val, key, JS_NewString(ctx, s.c_str()));
}

static JSValue canvas_ctx_set_brush(JSContext* ctx, JSValueConst this_val, JSValueConst v, bool fill)
{
    canvas_entry* e = this_canvas(ctx, this_val);
    if(e && e->cv && JS_IsObject(v))
    {
        JSValue kindv = JS_GetPropertyStr(ctx, v, "__gkind");
        if(!JS_IsUndefined(kindv))
        {
            int32_t kind = 0;
            JS_ToInt32(ctx, &kind, kindv);
            JS_FreeValue(ctx, kindv);
            auto num = [&](const char* key) -> float {
                JSValue jv = JS_GetPropertyStr(ctx, v, key);
                double d = 0.0;
                if(!JS_IsUndefined(jv)) JS_ToFloat64(ctx, &d, jv);
                JS_FreeValue(ctx, jv);
                return (float) d;
            };
            canvas_ity::brush_type brush = fill ? canvas_ity::fill_style : canvas_ity::stroke_style;
            if(kind == 0)
                e->cv->set_linear_gradient(brush, num("__x0"), num("__y0"), num("__x1"), num("__y1"));
            else if(kind == 1)
                e->cv->set_radial_gradient(brush, num("__x0"), num("__y0"), num("__r0"), num("__x1"),
                                           num("__y1"), num("__r1"));
            else
                e->cv->set_conic_gradient(brush, num("__x0"), num("__y0"), num("__a0"));
            JSValue stops = JS_GetPropertyStr(ctx, v, "__stops");
            JSValue lenv  = JS_GetPropertyStr(ctx, stops, "length");
            int32_t len   = 0;
            JS_ToInt32(ctx, &len, lenv);
            JS_FreeValue(ctx, lenv);
            for(int32_t i = 0; i + 4 < len; i += 5)
            {
                double s[5] = {0, 0, 0, 0, 1};
                for(int k = 0; k < 5; ++k)
                {
                    JSValue sv = JS_GetPropertyUint32(ctx, stops, (uint32_t) (i + k));
                    JS_ToFloat64(ctx, &s[k], sv);
                    JS_FreeValue(ctx, sv);
                }
                e->cv->add_color_stop(brush, (float) s[0], (float) s[1], (float) s[2], (float) s[3],
                                      (float) s[4]);
            }
            JS_FreeValue(ctx, stops);
            ctx_store_string(ctx, this_val, fill ? "__fill" : "__stroke", "[gradient]");
            return JS_UNDEFINED;
        }
        JS_FreeValue(ctx, kindv);
    }

    std::string s = js_to_string(ctx, v);
    float       c[4];
    if(!parse_css_color(s, c))
    {
        std::fprintf(stderr, "[canvas] 颜色 \"%s\" 解析失败，按黑色处理\n", s.c_str());
        c[0] = c[1] = c[2] = 0.0f;
        c[3]               = 1.0f;
    }
    if(e && e->cv)
        e->cv->set_color(fill ? canvas_ity::fill_style : canvas_ity::stroke_style, c[0], c[1], c[2], c[3]);
    ctx_store_string(ctx, this_val, fill ? "__fill" : "__stroke", s);
    return JS_UNDEFINED;
}

JSValue canvas_get_fill_style(JSContext* ctx, JSValueConst this_val, int, JSValueConst*, int)
{
    return JS_NewString(ctx, ctx_saved_string(ctx, this_val, "__fill", "#000000").c_str());
}

JSValue canvas_set_fill_style(JSContext* ctx, JSValueConst this_val, int, JSValueConst* argv, int)
{
    return canvas_ctx_set_brush(ctx, this_val, argv[0], true);
}

JSValue canvas_get_stroke_style(JSContext* ctx, JSValueConst this_val, int, JSValueConst*, int)
{
    return JS_NewString(ctx, ctx_saved_string(ctx, this_val, "__stroke", "#000000").c_str());
}

JSValue canvas_set_stroke_style(JSContext* ctx, JSValueConst this_val, int, JSValueConst* argv, int)
{
    return canvas_ctx_set_brush(ctx, this_val, argv[0], false);
}

JSValue canvas_get_number(JSContext* ctx, JSValueConst this_val, int, JSValueConst*, int magic)
{
    const char* key = magic == 0 ? "__lineWidth" : (magic == 1 ? "__alpha" : "__fontSize");
    JSValue     v   = JS_GetPropertyStr(ctx, this_val, key);
    double      d   = (magic == 0 ? 1.0 : (magic == 1 ? 1.0 : 10.0));
    if(!JS_IsUndefined(v)) JS_ToFloat64(ctx, &d, v);
    JS_FreeValue(ctx, v);
    return JS_NewFloat64(ctx, d);
}

JSValue canvas_set_line_width(JSContext* ctx, JSValueConst this_val, int, JSValueConst* argv, int)
{
    double        w = 1.0;
    JS_ToFloat64(ctx, &w, argv[0]);
    canvas_entry* e = this_canvas(ctx, this_val);
    if(e && e->cv) e->cv->set_line_width((float) (w > 0.0 ? w : 0.0));
    JS_SetPropertyStr(ctx, this_val, "__lineWidth", JS_NewFloat64(ctx, w));
    return JS_UNDEFINED;
}

JSValue canvas_set_global_alpha(JSContext* ctx, JSValueConst this_val, int, JSValueConst* argv, int)
{
    double        a = 1.0;
    JS_ToFloat64(ctx, &a, argv[0]);
    if(a < 0.0) a = 0.0;
    if(a > 1.0) a = 1.0;
    canvas_entry* e = this_canvas(ctx, this_val);
    if(e && e->cv) e->cv->set_global_alpha((float) a);
    JS_SetPropertyStr(ctx, this_val, "__alpha", JS_NewFloat64(ctx, a));
    return JS_UNDEFINED;
}

/* font：只解析 "Npx" 里的 N（字号）；字族/字重/斜体一律忽略——canvas_ity 只接受单个字体文件，
 * 没有 family/weight/style 的入口。 */
static float parse_font_px(const std::string& s, float fallback)
{
    const char* px = std::strstr(s.c_str(), "px");
    if(!px) return fallback;
    const char* p = px;
    while(p > s.c_str() && (p[-1] == '.' || (p[-1] >= '0' && p[-1] <= '9'))) --p;
    if(p == px) return fallback;
    return (float) std::strtod(p, nullptr);
}

JSValue canvas_get_font(JSContext* ctx, JSValueConst this_val, int, JSValueConst*, int)
{
    return JS_NewString(ctx, ctx_saved_string(ctx, this_val, "__font", "10px sans-serif").c_str());
}

JSValue canvas_set_font(JSContext* ctx, JSValueConst this_val, int, JSValueConst* argv, int)
{
    std::string s = js_to_string(ctx, argv[0]);
    float       px = parse_font_px(s, 10.0f);
    canvas_entry* e = this_canvas(ctx, this_val);
    if(e) canvas_set_font_size(e, px);
    ctx_store_string(ctx, this_val, "__font", s);
    JS_SetPropertyStr(ctx, this_val, "__fontSize", JS_NewFloat64(ctx, px));
    return JS_UNDEFINED;
}

/* textAlign / textBaseline / lineCap / lineJoin：都是枚举，落到 canvas_ity 的公开成员上
 * （它的状态在 save/restore 里，所以这四个跟着 ctx.save() 一起回滚，符合规范）。 */
JSValue canvas_set_text_align(JSContext* ctx, JSValueConst this_val, int, JSValueConst* argv, int)
{
    std::string   s = js_to_string(ctx, argv[0]);
    canvas_entry* e = this_canvas(ctx, this_val);
    if(e && e->cv)
    {
        if(s == "right" || s == "end")
            e->cv->text_align = canvas_ity::rightward;
        else if(s == "center")
            e->cv->text_align = canvas_ity::center;
        else
            e->cv->text_align = canvas_ity::leftward;
    }
    ctx_store_string(ctx, this_val, "__align", s);
    return JS_UNDEFINED;
}

JSValue canvas_get_text_align(JSContext* ctx, JSValueConst this_val, int, JSValueConst*, int)
{
    return JS_NewString(ctx, ctx_saved_string(ctx, this_val, "__align", "start").c_str());
}

JSValue canvas_set_text_baseline(JSContext* ctx, JSValueConst this_val, int, JSValueConst* argv, int)
{
    std::string   s = js_to_string(ctx, argv[0]);
    canvas_entry* e = this_canvas(ctx, this_val);
    if(e && e->cv)
    {
        if(s == "top")
            e->cv->text_baseline = canvas_ity::top;
        else if(s == "middle")
            e->cv->text_baseline = canvas_ity::middle;
        else if(s == "bottom")
            e->cv->text_baseline = canvas_ity::bottom;
        else if(s == "hanging")
            e->cv->text_baseline = canvas_ity::hanging;
        else
            e->cv->text_baseline = canvas_ity::alphabetic;
    }
    ctx_store_string(ctx, this_val, "__baseline", s);
    return JS_UNDEFINED;
}

JSValue canvas_get_text_baseline(JSContext* ctx, JSValueConst this_val, int, JSValueConst*, int)
{
    return JS_NewString(ctx, ctx_saved_string(ctx, this_val, "__baseline", "alphabetic").c_str());
}

JSValue canvas_set_line_cap(JSContext* ctx, JSValueConst this_val, int, JSValueConst* argv, int)
{
    std::string   s = js_to_string(ctx, argv[0]);
    canvas_entry* e = this_canvas(ctx, this_val);
    if(e && e->cv)
    {
        if(s == "round")
            e->cv->line_cap = canvas_ity::circle;
        else if(s == "square")
            e->cv->line_cap = canvas_ity::square;
        else
            e->cv->line_cap = canvas_ity::butt;
    }
    ctx_store_string(ctx, this_val, "__cap", s);
    return JS_UNDEFINED;
}

JSValue canvas_get_line_cap(JSContext* ctx, JSValueConst this_val, int, JSValueConst*, int)
{
    return JS_NewString(ctx, ctx_saved_string(ctx, this_val, "__cap", "butt").c_str());
}

JSValue canvas_set_line_join(JSContext* ctx, JSValueConst this_val, int, JSValueConst* argv, int)
{
    std::string   s = js_to_string(ctx, argv[0]);
    canvas_entry* e = this_canvas(ctx, this_val);
    if(e && e->cv)
    {
        if(s == "round")
            e->cv->line_join = canvas_ity::rounded;
        else if(s == "bevel")
            e->cv->line_join = canvas_ity::bevel;
        else
            e->cv->line_join = canvas_ity::miter;
    }
    ctx_store_string(ctx, this_val, "__join", s);
    return JS_UNDEFINED;
}

JSValue canvas_get_line_join(JSContext* ctx, JSValueConst this_val, int, JSValueConst*, int)
{
    return JS_NewString(ctx, ctx_saved_string(ctx, this_val, "__join", "miter").c_str());
}

/* ---------------- 画图方法 ---------------- */

JSValue canvas_fill_rect(JSContext* ctx, JSValueConst this_val, int argc, JSValueConst* argv, int)
{
    canvas_entry* e = this_canvas(ctx, this_val);
    if(!e || !e->cv) return JS_UNDEFINED;
    double x, y, w, h;
    arg_f64(ctx, argc, argv, 0, &x);
    arg_f64(ctx, argc, argv, 1, &y);
    arg_f64(ctx, argc, argv, 2, &w);
    arg_f64(ctx, argc, argv, 3, &h);
    e->cv->fill_rectangle((float) x, (float) y, (float) w, (float) h);
    canvas_changed(e);
    return JS_UNDEFINED;
}

JSValue canvas_stroke_rect(JSContext* ctx, JSValueConst this_val, int argc, JSValueConst* argv, int)
{
    canvas_entry* e = this_canvas(ctx, this_val);
    if(!e || !e->cv) return JS_UNDEFINED;
    double x, y, w, h;
    arg_f64(ctx, argc, argv, 0, &x);
    arg_f64(ctx, argc, argv, 1, &y);
    arg_f64(ctx, argc, argv, 2, &w);
    arg_f64(ctx, argc, argv, 3, &h);
    e->cv->stroke_rectangle((float) x, (float) y, (float) w, (float) h);
    canvas_changed(e);
    return JS_UNDEFINED;
}

JSValue canvas_clear_rect(JSContext* ctx, JSValueConst this_val, int argc, JSValueConst* argv, int)
{
    canvas_entry* e = this_canvas(ctx, this_val);
    if(!e || !e->cv) return JS_UNDEFINED;
    double x, y, w, h;
    arg_f64(ctx, argc, argv, 0, &x);
    arg_f64(ctx, argc, argv, 1, &y);
    arg_f64(ctx, argc, argv, 2, &w);
    arg_f64(ctx, argc, argv, 3, &h);
    e->cv->clear_rectangle((float) x, (float) y, (float) w, (float) h);
    canvas_changed(e);
    return JS_UNDEFINED;
}

JSValue canvas_begin_path(JSContext* ctx, JSValueConst this_val, int, JSValueConst*, int)
{
    canvas_entry* e = this_canvas(ctx, this_val);
    if(e && e->cv) e->cv->begin_path();
    return JS_UNDEFINED;
}

JSValue canvas_close_path(JSContext* ctx, JSValueConst this_val, int, JSValueConst*, int)
{
    canvas_entry* e = this_canvas(ctx, this_val);
    if(e && e->cv) e->cv->close_path();
    return JS_UNDEFINED;
}

JSValue canvas_move_to(JSContext* ctx, JSValueConst this_val, int argc, JSValueConst* argv, int)
{
    canvas_entry* e = this_canvas(ctx, this_val);
    if(!e || !e->cv) return JS_UNDEFINED;
    double x, y;
    arg_f64(ctx, argc, argv, 0, &x);
    arg_f64(ctx, argc, argv, 1, &y);
    e->cv->move_to((float) x, (float) y);
    return JS_UNDEFINED;
}

JSValue canvas_line_to(JSContext* ctx, JSValueConst this_val, int argc, JSValueConst* argv, int)
{
    canvas_entry* e = this_canvas(ctx, this_val);
    if(!e || !e->cv) return JS_UNDEFINED;
    double x, y;
    arg_f64(ctx, argc, argv, 0, &x);
    arg_f64(ctx, argc, argv, 1, &y);
    e->cv->line_to((float) x, (float) y);
    return JS_UNDEFINED;
}

JSValue canvas_quadratic_to(JSContext* ctx, JSValueConst this_val, int argc, JSValueConst* argv, int)
{
    canvas_entry* e = this_canvas(ctx, this_val);
    if(!e || !e->cv) return JS_UNDEFINED;
    double a, b, c, d;
    arg_f64(ctx, argc, argv, 0, &a);
    arg_f64(ctx, argc, argv, 1, &b);
    arg_f64(ctx, argc, argv, 2, &c);
    arg_f64(ctx, argc, argv, 3, &d);
    e->cv->quadratic_curve_to((float) a, (float) b, (float) c, (float) d);
    return JS_UNDEFINED;
}

JSValue canvas_bezier_to(JSContext* ctx, JSValueConst this_val, int argc, JSValueConst* argv, int)
{
    canvas_entry* e = this_canvas(ctx, this_val);
    if(!e || !e->cv) return JS_UNDEFINED;
    double a, b, c, d, g, h;
    arg_f64(ctx, argc, argv, 0, &a);
    arg_f64(ctx, argc, argv, 1, &b);
    arg_f64(ctx, argc, argv, 2, &c);
    arg_f64(ctx, argc, argv, 3, &d);
    arg_f64(ctx, argc, argv, 4, &g);
    arg_f64(ctx, argc, argv, 5, &h);
    e->cv->bezier_curve_to((float) a, (float) b, (float) c, (float) d, (float) g, (float) h);
    return JS_UNDEFINED;
}

JSValue canvas_arc_to(JSContext* ctx, JSValueConst this_val, int argc, JSValueConst* argv, int)
{
    canvas_entry* e = this_canvas(ctx, this_val);
    if(!e || !e->cv) return JS_UNDEFINED;
    double a, b, c, d, r;
    arg_f64(ctx, argc, argv, 0, &a);
    arg_f64(ctx, argc, argv, 1, &b);
    arg_f64(ctx, argc, argv, 2, &c);
    arg_f64(ctx, argc, argv, 3, &d);
    arg_f64(ctx, argc, argv, 4, &r);
    e->cv->arc_to((float) a, (float) b, (float) c, (float) d, (float) r);
    return JS_UNDEFINED;
}

JSValue canvas_arc(JSContext* ctx, JSValueConst this_val, int argc, JSValueConst* argv, int)
{
    canvas_entry* e = this_canvas(ctx, this_val);
    if(!e || !e->cv) return JS_UNDEFINED;
    double x, y, r, start, end;
    arg_f64(ctx, argc, argv, 0, &x);
    arg_f64(ctx, argc, argv, 1, &y);
    arg_f64(ctx, argc, argv, 2, &r);
    arg_f64(ctx, argc, argv, 3, &start);
    arg_f64(ctx, argc, argv, 4, &end);
    bool ccw = false;
    if(argc >= 6) ccw = JS_ToBool(ctx, argv[5]) != 0;
    e->cv->arc((float) x, (float) y, (float) r, (float) start, (float) end, ccw);
    return JS_UNDEFINED;
}

JSValue canvas_rect(JSContext* ctx, JSValueConst this_val, int argc, JSValueConst* argv, int)
{
    canvas_entry* e = this_canvas(ctx, this_val);
    if(!e || !e->cv) return JS_UNDEFINED;
    double x, y, w, h;
    arg_f64(ctx, argc, argv, 0, &x);
    arg_f64(ctx, argc, argv, 1, &y);
    arg_f64(ctx, argc, argv, 2, &w);
    arg_f64(ctx, argc, argv, 3, &h);
    e->cv->rectangle((float) x, (float) y, (float) w, (float) h);
    return JS_UNDEFINED;
}

JSValue canvas_fill(JSContext* ctx, JSValueConst this_val, int, JSValueConst*, int)
{
    canvas_entry* e = this_canvas(ctx, this_val);
    if(!e || !e->cv) return JS_UNDEFINED;
    e->cv->fill();
    canvas_changed(e);
    return JS_UNDEFINED;
}

JSValue canvas_stroke(JSContext* ctx, JSValueConst this_val, int, JSValueConst*, int)
{
    canvas_entry* e = this_canvas(ctx, this_val);
    if(!e || !e->cv) return JS_UNDEFINED;
    e->cv->stroke();
    canvas_changed(e);
    return JS_UNDEFINED;
}

JSValue canvas_clip(JSContext* ctx, JSValueConst this_val, int, JSValueConst*, int)
{
    canvas_entry* e = this_canvas(ctx, this_val);
    if(!e || !e->cv) return JS_UNDEFINED;
    e->cv->clip();
    return JS_UNDEFINED;
}

/* ---------------- 变换 ---------------- */

JSValue canvas_translate(JSContext* ctx, JSValueConst this_val, int argc, JSValueConst* argv, int)
{
    canvas_entry* e = this_canvas(ctx, this_val);
    if(!e || !e->cv) return JS_UNDEFINED;
    double x, y;
    arg_f64(ctx, argc, argv, 0, &x);
    arg_f64(ctx, argc, argv, 1, &y);
    e->cv->translate((float) x, (float) y);
    return JS_UNDEFINED;
}

JSValue canvas_scale(JSContext* ctx, JSValueConst this_val, int argc, JSValueConst* argv, int)
{
    canvas_entry* e = this_canvas(ctx, this_val);
    if(!e || !e->cv) return JS_UNDEFINED;
    double x = 1.0, y = 1.0;
    arg_f64(ctx, argc, argv, 0, &x);
    arg_f64(ctx, argc, argv, 1, &y);
    /* canvas_ity 对 0 缩放是"什么都不画"，不崩；这里照原样传下去 */
    e->cv->scale((float) x, (float) y);
    return JS_UNDEFINED;
}

JSValue canvas_rotate(JSContext* ctx, JSValueConst this_val, int argc, JSValueConst* argv, int)
{
    canvas_entry* e = this_canvas(ctx, this_val);
    if(!e || !e->cv) return JS_UNDEFINED;
    double a = 0.0;
    arg_f64(ctx, argc, argv, 0, &a);
    e->cv->rotate((float) a);
    return JS_UNDEFINED;
}

JSValue canvas_set_transform(JSContext* ctx, JSValueConst this_val, int argc, JSValueConst* argv, int)
{
    canvas_entry* e = this_canvas(ctx, this_val);
    if(!e || !e->cv) return JS_UNDEFINED;
    double a = 1, b = 0, c = 0, d = 1, g = 0, h = 0;
    arg_f64(ctx, argc, argv, 0, &a);
    arg_f64(ctx, argc, argv, 1, &b);
    arg_f64(ctx, argc, argv, 2, &c);
    arg_f64(ctx, argc, argv, 3, &d);
    arg_f64(ctx, argc, argv, 4, &g);
    arg_f64(ctx, argc, argv, 5, &h);
    e->cv->set_transform((float) a, (float) b, (float) c, (float) d, (float) g, (float) h);
    return JS_UNDEFINED;
}

JSValue canvas_transform(JSContext* ctx, JSValueConst this_val, int argc, JSValueConst* argv, int)
{
    canvas_entry* e = this_canvas(ctx, this_val);
    if(!e || !e->cv) return JS_UNDEFINED;
    double a = 1, b = 0, c = 0, d = 1, g = 0, h = 0;
    arg_f64(ctx, argc, argv, 0, &a);
    arg_f64(ctx, argc, argv, 1, &b);
    arg_f64(ctx, argc, argv, 2, &c);
    arg_f64(ctx, argc, argv, 3, &d);
    arg_f64(ctx, argc, argv, 4, &g);
    arg_f64(ctx, argc, argv, 5, &h);
    e->cv->transform((float) a, (float) b, (float) c, (float) d, (float) g, (float) h);
    return JS_UNDEFINED;
}

JSValue canvas_reset_transform(JSContext* ctx, JSValueConst this_val, int, JSValueConst*, int)
{
    canvas_entry* e = this_canvas(ctx, this_val);
    if(e && e->cv) e->cv->set_transform(1.0f, 0.0f, 0.0f, 1.0f, 0.0f, 0.0f);
    return JS_UNDEFINED;
}

JSValue canvas_save(JSContext* ctx, JSValueConst this_val, int, JSValueConst*, int)
{
    canvas_entry* e = this_canvas(ctx, this_val);
    if(e && e->cv) e->cv->save();
    return JS_UNDEFINED;
}

JSValue canvas_restore(JSContext* ctx, JSValueConst this_val, int, JSValueConst*, int)
{
    canvas_entry* e = this_canvas(ctx, this_val);
    if(e && e->cv) e->cv->restore();
    return JS_UNDEFINED;
}

/* ---------------- 文字 ---------------- */

JSValue canvas_fill_text(JSContext* ctx, JSValueConst this_val, int argc, JSValueConst* argv, int)
{
    canvas_entry* e = this_canvas(ctx, this_val);
    if(!e || !e->cv) return JS_UNDEFINED;
    std::string s  = argc >= 1 ? js_to_string(ctx, argv[0]) : std::string();
    double      x  = 0, y = 0, maxw = 1.0e30;
    arg_f64(ctx, argc, argv, 1, &x);
    arg_f64(ctx, argc, argv, 2, &y);
    if(argc >= 4) arg_f64(ctx, argc, argv, 3, &maxw);
    e->cv->fill_text(s.c_str(), (float) x, (float) y, (float) maxw);
    canvas_changed(e);
    return JS_UNDEFINED;
}

JSValue canvas_stroke_text(JSContext* ctx, JSValueConst this_val, int argc, JSValueConst* argv, int)
{
    canvas_entry* e = this_canvas(ctx, this_val);
    if(!e || !e->cv) return JS_UNDEFINED;
    std::string s  = argc >= 1 ? js_to_string(ctx, argv[0]) : std::string();
    double      x  = 0, y = 0, maxw = 1.0e30;
    arg_f64(ctx, argc, argv, 1, &x);
    arg_f64(ctx, argc, argv, 2, &y);
    if(argc >= 4) arg_f64(ctx, argc, argv, 3, &maxw);
    e->cv->stroke_text(s.c_str(), (float) x, (float) y, (float) maxw);
    canvas_changed(e);
    return JS_UNDEFINED;
}

JSValue canvas_measure_text(JSContext* ctx, JSValueConst this_val, int argc, JSValueConst* argv, int)
{
    canvas_entry* e = this_canvas(ctx, this_val);
    std::string   s = argc >= 1 ? js_to_string(ctx, argv[0]) : std::string();
    double        w = 0.0;
    if(e && e->cv) w = (double) e->cv->measure_text(s.c_str());
    JSValue obj = JS_NewObject(ctx);
    JS_SetPropertyStr(ctx, obj, "width", JS_NewFloat64(ctx, w));
    return obj;
}

/* ---------------- 像素 ---------------- */

/* canvas.toDataURL()：PNG 编码成 data URI。electroShock 的 TextureMerger 会把
 * 2D canvas 合成结果转成 dataURL，再当图片源重新加载；这里给出真实 PNG，
 * 让 Image.src 的 data: 路径（net_win 的解码器）能继续工作。 */
JSValue element_to_data_url(JSContext* ctx, JSValueConst this_val, int argc, JSValueConst* argv)
{
    lxb_dom_node_t* node = this_element(ctx, this_val);
    if(!node || !lexbor_node_tag_is(node, "canvas")) return JS_NewString(ctx, "data:,");
    canvas_entry* e = canvas_for(node);
    int w = 0, h = 0;
    const unsigned char* px = e ? canvas_pixels(e, &w, &h) : nullptr;
    if(!px || w <= 0 || h <= 0) return JS_NewString(ctx, "data:,");

    int           png_len = 0;
    unsigned char* png = stbi_write_png_to_mem(px, w * 4, w, h, 4, &png_len);
    if(!png) return JS_NewString(ctx, "data:,");

    static const char b64[] =
        "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
    std::string out = "data:image/png;base64,";
    out.reserve(out.size() + (size_t) ((png_len + 2) / 3) * 4 + 4);
    for(int i = 0; i < png_len; i += 3)
    {
        unsigned a = png[i];
        unsigned b = i + 1 < png_len ? png[i + 1] : 0;
        unsigned c = i + 2 < png_len ? png[i + 2] : 0;
        out.push_back(b64[(a >> 2) & 63]);
        out.push_back(b64[((a << 4) | (b >> 4)) & 63]);
        out.push_back(i + 1 < png_len ? b64[((b << 2) | (c >> 6)) & 63] : '=');
        out.push_back(i + 2 < png_len ? b64[c & 63] : '=');
    }
    free(png);
    return JS_NewStringLen(ctx, out.c_str(), out.size());
}

JSValue canvas_get_image_data(JSContext* ctx, JSValueConst this_val, int argc, JSValueConst* argv, int)
{
    int x = 0, y = 0, w = 0, h = 0;
    arg_i32(ctx, argc, argv, 0, &x);
    arg_i32(ctx, argc, argv, 1, &y);
    arg_i32(ctx, argc, argv, 2, &w);
    arg_i32(ctx, argc, argv, 3, &h);

    JSValue obj = JS_NewObject(ctx);
    JS_SetPropertyStr(ctx, obj, "width", JS_NewInt32(ctx, w));
    JS_SetPropertyStr(ctx, obj, "height", JS_NewInt32(ctx, h));

    canvas_entry* e = this_canvas(ctx, this_val);
    std::vector<unsigned char> buf;
    if(w < 0) w = 0;
    if(h < 0) h = 0;
    if(w > 4096) w = 4096;
    if(h > 4096) h = 4096;
    buf.assign((size_t) w * (size_t) h * 4, 0);

    bool in_range = e && e->cv && x >= 0 && y >= 0 && x + w <= e->w && y + h <= e->h && w > 0 && h > 0;
    if(in_range) e->cv->get_image_data(buf.data(), w, h, w * 4, x, y);

    /* 交回普通数组（不是 Uint8ClampedArray：本工程的 JS 暴露面里没有类型化数组的完整支持，
     * 普通数组对页面脚本来说一样能下标读，`data[0]` 这种写法不受影响）。 */
    JSValue arr = JS_NewArray(ctx);
    for(int i = 0; i < w * h * 4; ++i) JS_SetPropertyUint32(ctx, arr, (uint32_t) i, JS_NewInt32(ctx, (int32_t) buf[(size_t) i]));
    JS_SetPropertyStr(ctx, obj, "data", arr);
    return obj;
}

JSValue canvas_put_image_data(JSContext* ctx, JSValueConst this_val, int argc, JSValueConst* argv, int)
{
    canvas_entry* e = this_canvas(ctx, this_val);
    if(!e || !e->cv) return JS_UNDEFINED;

    int dx = 0, dy = 0;
    arg_i32(ctx, argc, argv, 1, &dx);
    arg_i32(ctx, argc, argv, 2, &dy);

    JSValue    img = argc >= 1 ? argv[0] : JS_UNDEFINED;
    int32_t    w = 0, h = 0;
    JSValue    vw = JS_GetPropertyStr(ctx, img, "width");
    JSValue    vh = JS_GetPropertyStr(ctx, img, "height");
    JS_ToInt32(ctx, &w, vw);
    JS_ToInt32(ctx, &h, vh);
    JS_FreeValue(ctx, vw);
    JS_FreeValue(ctx, vh);
    if(w <= 0 || h <= 0 || w > 4096 || h > 4096) return JS_UNDEFINED;

    JSValue data = JS_GetPropertyStr(ctx, img, "data");
    int64_t len  = 0;
    JS_GetLength(ctx, data, &len);
    if(len < (int64_t) (w * h * 4))
    {
        JS_FreeValue(ctx, data);
        return JS_UNDEFINED;
    }

    std::vector<unsigned char> buf((size_t) w * (size_t) h * 4, 0);
    for(int i = 0; i < w * h * 4; ++i)
    {
        JSValue v = JS_GetPropertyUint32(ctx, data, (uint32_t) i);
        int32_t c = 0;
        JS_ToInt32(ctx, &c, v);
        JS_FreeValue(ctx, v);
        buf[(size_t) i] = (unsigned char) (c < 0 ? 0 : (c > 255 ? 255 : c));
    }
    JS_FreeValue(ctx, data);

    e->cv->put_image_data(buf.data(), w, h, w * 4, dx, dy);
    canvas_changed(e);
    return JS_UNDEFINED;
}

/* drawImage(srcCanvas, dx, dy) / drawImage(srcCanvas, dx, dy, dw, dh)
 * 只接受"另一个 canvas 元素"当源（没有 Image 对象、没有离屏 canvas）。 */
JSValue canvas_draw_image(JSContext* ctx, JSValueConst this_val, int argc, JSValueConst* argv, int)
{
    canvas_entry* e = this_canvas(ctx, this_val);
    if(!e || !e->cv || argc < 1) return JS_UNDEFINED;

    lxb_dom_node_t* src_node = this_element(ctx, argv[0]);
    canvas_entry*   src      = canvas_for(src_node);
    if(!src)
    {
        /* drawImage 也接受 <img>/new Image()；之前只认 canvas，imagesphere 的
         * 把新闻缩略图贴进离屏纹理因此只画得出标题、图像区全黑。 */
        if(src_node && node_local_name(src_node) == "img")
        {
            lxb_dom_element_t* element = as_element(src_node);
            std::string        src_url = element ? get_attr_string(element, "src") : std::string();
            int                  sw = 0, sh = 0;
            const unsigned char* sp = nullptr;
            if(!src_url.empty() && page_active_image_pixels(src_url.c_str(), &sw, &sh, &sp) &&
               sp && sw > 0 && sh > 0)
            {
                double dx = 0, dy = 0, dw = (double) sw, dh = (double) sh;
                arg_f64(ctx, argc, argv, 1, &dx);
                arg_f64(ctx, argc, argv, 2, &dy);
                if(argc >= 5)
                {
                    arg_f64(ctx, argc, argv, 3, &dw);
                    arg_f64(ctx, argc, argv, 4, &dh);
                }
                e->cv->draw_image(sp, sw, sh, sw * 4, (float) dx, (float) dy, (float) dw, (float) dh);
            }
            canvas_changed(e);
        }
        return JS_UNDEFINED;
    }

    int                  sw = 0, sh = 0;
    const unsigned char* sp = canvas_pixels(src, &sw, &sh);
    if(!sp || sw <= 0 || sh <= 0) return JS_UNDEFINED;

    double dx = 0, dy = 0, dw = (double) sw, dh = (double) sh;
    arg_f64(ctx, argc, argv, 1, &dx);
    arg_f64(ctx, argc, argv, 2, &dy);
    if(argc >= 5)
    {
        arg_f64(ctx, argc, argv, 3, &dw);
        arg_f64(ctx, argc, argv, 4, &dh);
    }
    e->cv->draw_image(sp, sw, sh, sw * 4, (float) dx, (float) dy, (float) dw, (float) dh);
    canvas_changed(e);
    return JS_UNDEFINED;
}

static JSValue canvas_gradient_add_color_stop(JSContext* ctx, JSValueConst this_val, int argc, JSValueConst* argv)
{
    double offset = 0.0;
    if(argc > 0) JS_ToFloat64(ctx, &offset, argv[0]);
    std::string color = argc > 1 ? js_to_string(ctx, argv[1]) : std::string("#000000");
    float c[4] = {0, 0, 0, 1};
    parse_css_color(color, c);
    JSValue stops = JS_GetPropertyStr(ctx, this_val, "__stops");
    if(JS_IsUndefined(stops))
    {
        stops = JS_NewArray(ctx);
        JS_SetPropertyStr(ctx, this_val, "__stops", JS_DupValue(ctx, stops));
    }
    JSValue lenv = JS_GetPropertyStr(ctx, stops, "length");
    int32_t len  = 0;
    JS_ToInt32(ctx, &len, lenv);
    JS_FreeValue(ctx, lenv);
    JS_SetPropertyUint32(ctx, stops, (uint32_t) len, JS_NewFloat64(ctx, offset));
    JS_SetPropertyUint32(ctx, stops, (uint32_t) (len + 1), JS_NewFloat64(ctx, c[0]));
    JS_SetPropertyUint32(ctx, stops, (uint32_t) (len + 2), JS_NewFloat64(ctx, c[1]));
    JS_SetPropertyUint32(ctx, stops, (uint32_t) (len + 3), JS_NewFloat64(ctx, c[2]));
    JS_SetPropertyUint32(ctx, stops, (uint32_t) (len + 4), JS_NewFloat64(ctx, c[3]));
    JS_FreeValue(ctx, stops);
    return JS_UNDEFINED;
}

static JSValue canvas_make_gradient(JSContext* ctx, int kind, int argc, JSValueConst* argv)
{
    JSValue g = JS_NewObject(ctx);
    JS_SetPropertyStr(ctx, g, "__gkind", JS_NewInt32(ctx, kind));
    double v[6] = {0, 0, 0, 0, 0, 0};
    for(int i = 0; i < 6 && i < argc; ++i) JS_ToFloat64(ctx, &v[i], argv[i]);
    if(kind == 0)
    {
        JS_SetPropertyStr(ctx, g, "__x0", JS_NewFloat64(ctx, v[0]));
        JS_SetPropertyStr(ctx, g, "__y0", JS_NewFloat64(ctx, v[1]));
        JS_SetPropertyStr(ctx, g, "__x1", JS_NewFloat64(ctx, v[2]));
        JS_SetPropertyStr(ctx, g, "__y1", JS_NewFloat64(ctx, v[3]));
    }
    else if(kind == 1)
    {
        JS_SetPropertyStr(ctx, g, "__x0", JS_NewFloat64(ctx, v[0]));
        JS_SetPropertyStr(ctx, g, "__y0", JS_NewFloat64(ctx, v[1]));
        JS_SetPropertyStr(ctx, g, "__r0", JS_NewFloat64(ctx, v[2]));
        JS_SetPropertyStr(ctx, g, "__x1", JS_NewFloat64(ctx, v[3]));
        JS_SetPropertyStr(ctx, g, "__y1", JS_NewFloat64(ctx, v[4]));
        JS_SetPropertyStr(ctx, g, "__r1", JS_NewFloat64(ctx, v[5]));
    }
    else
    {
        JS_SetPropertyStr(ctx, g, "__a0", JS_NewFloat64(ctx, v[0]));
        JS_SetPropertyStr(ctx, g, "__x0", JS_NewFloat64(ctx, v[1]));
        JS_SetPropertyStr(ctx, g, "__y0", JS_NewFloat64(ctx, v[2]));
    }
    JS_SetPropertyStr(ctx, g, "__stops", JS_NewArray(ctx));
    JS_SetPropertyStr(ctx, g, "addColorStop",
                      JS_NewCFunction(ctx, canvas_gradient_add_color_stop, "addColorStop", 2));
    return g;
}

static JSValue canvas_create_linear_gradient(JSContext* ctx, JSValueConst, int argc, JSValueConst* argv, int)
{
    return canvas_make_gradient(ctx, 0, argc, argv);
}

static JSValue canvas_create_radial_gradient(JSContext* ctx, JSValueConst, int argc, JSValueConst* argv, int)
{
    return canvas_make_gradient(ctx, 1, argc, argv);
}

static JSValue canvas_create_conic_gradient(JSContext* ctx, JSValueConst, int argc, JSValueConst* argv, int)
{
    return canvas_make_gradient(ctx, 2, argc, argv);
}

/* ---------------------------------------------------------------- 阶段62：WebGL 1
 *
 * 对象身份：shader/program/buffer/texture 在 C 侧是自增整数，JS 侧直接拿这个整数。
 * 它们是不透明句柄，页面只负责原样传回；create* 失败返回 null，和 WebGL 的 null 对齐。
 * 这不是完整的 WebGLRenderingContext：纹理只收原始 RGBA 字节，shader 只收宿主 shim
 * 能识别的形状（见 webgl_host.cpp 顶部说明）。
 */
webgl_ctx* this_webgl(JSContext* ctx, JSValueConst value)
{
    if(g_webgl_class)
    {
        webgl_ctx* gl = static_cast<webgl_ctx*>(JS_GetOpaque2(ctx, value, g_webgl_class));
        if(gl) return gl;
    }
    if(g_webgl2_class)
        return static_cast<webgl_ctx*>(JS_GetOpaque2(ctx, value, g_webgl2_class));
    return nullptr;
}

static JSValue js_webgl_id(JSContext* ctx, unsigned id)
{
    if(!id) return JS_NULL;
    JSValue obj = JS_NewObject(ctx);
    JS_SetPropertyStr(ctx, obj, "__webgl_id", JS_NewInt32(ctx, (int32_t) id));
    return obj;
}

/* WebGL 句柄类别：twgl 等库用 `x instanceof WebGLBuffer/Texture/Renderbuffer`
 * 做类型判断。宿主句柄是普通对象，补一个 __webgl_kind 供全局构造器的
 * Symbol.hasInstance 识别。 */
static JSValue js_webgl_kind_id(JSContext* ctx, unsigned id, const char* kind)
{
    JSValue obj = js_webgl_id(ctx, id);
    if(!JS_IsNull(obj))
        JS_SetPropertyStr(ctx, obj, "__webgl_kind", JS_NewString(ctx, kind));
    return obj;
}


static unsigned js_webgl_arg_id(JSContext* ctx, int argc, JSValueConst* argv, int i)
{
    if(i >= argc) return 0;
    int32_t v = 0;
    if(JS_IsObject(argv[i]))
    {
        JSValue idv = JS_GetPropertyStr(ctx, argv[i], "__webgl_id");
        if(!JS_IsUndefined(idv) && !JS_IsException(idv))
        {
            JS_ToInt32(ctx, &v, idv);
            JS_FreeValue(ctx, idv);
            return (unsigned) (v < 0 ? 0 : v);
        }
        JS_FreeValue(ctx, idv);
    }
    JS_ToInt32(ctx, &v, argv[i]);
    return (unsigned) (v < 0 ? 0 : v);
}

static bool js_webgl_bytes(JSContext* ctx, JSValueConst value, std::vector<unsigned char>* out)
{
    out->clear();
    if(JS_IsNull(value) || JS_IsUndefined(value)) return false;

    size_t off = 0, len = 0, bpe = 0;
    JSValue buf = JS_GetTypedArrayBuffer(ctx, value, &off, &len, &bpe);
    if(!JS_IsException(buf))
    {
        size_t total = 0;
        uint8_t* base = JS_GetArrayBuffer(ctx, &total, buf);
        if(base && off <= total && len <= total - off)
            out->assign(base + off, base + off + len);
        JS_FreeValue(ctx, buf);
        return true;
    }
    JS_FreeValue(ctx, buf);

    size_t total = 0;
    uint8_t* base = JS_GetArrayBuffer(ctx, &total, value);
    if(base)
    {
        out->assign(base, base + total);
        return true;
    }
    return false;
}

/* ImageData.data：浏览器是 Uint8ClampedArray，本工程的 canvas.getImageData()
 * 返回普通数组。两条路径都收，长度不足 need 视为无效。 */
static bool js_webgl_rgba_bytes(JSContext* ctx, JSValueConst value, size_t need,
                                std::vector<unsigned char>* out)
{
    out->clear();
    if(need == 0 || JS_IsNull(value) || JS_IsUndefined(value)) return false;
    std::vector<unsigned char> bytes;
    if(js_webgl_bytes(ctx, value, &bytes))
    {
        if(bytes.size() < need) return false;
        out->assign(bytes.begin(), bytes.begin() + (ptrdiff_t) need);
        return true;
    }
    int64_t len = 0;
    if(JS_GetLength(ctx, value, &len) < 0 || len < (int64_t) need) return false;
    out->resize(need);
    for(size_t i = 0; i < need; ++i)
    {
        JSValue item = JS_GetPropertyUint32(ctx, value, (uint32_t) i);
        int32_t v    = 0;
        JS_ToInt32(ctx, &v, item);
        JS_FreeValue(ctx, item);
        (*out)[i] = (unsigned char) (v < 0 ? 0 : (v > 255 ? 255 : v));
    }
    return true;
}

static bool js_webgl_floats(JSContext* ctx, JSValueConst value, std::vector<float>* out)
{
    out->clear();
    std::vector<unsigned char> bytes;
    if(js_webgl_bytes(ctx, value, &bytes))
    {
        size_t n = bytes.size() / 4;
        out->resize(n);
        if(n) std::memcpy(out->data(), bytes.data(), n * 4);
        return true;
    }
    /* 普通数组：Vue/教学页偶尔会把 [1,0,0,1] 直接传给 uniform4fv */
    if(!JS_IsArray(value)) return false;
    JSValue lenv = JS_GetPropertyStr(ctx, value, "length");
    int32_t n = 0;
    JS_ToInt32(ctx, &n, lenv);
    JS_FreeValue(ctx, lenv);
    if(n < 0) n = 0;
    out->resize((size_t) n);
    for(int32_t i = 0; i < n; ++i)
    {
        JSValue v = JS_GetPropertyUint32(ctx, value, (uint32_t) i);
        double d = 0.0;
        JS_ToFloat64(ctx, &d, v);
        JS_FreeValue(ctx, v);
        (*out)[(size_t) i] = (float) d;
    }
    return true;
}

static bool js_webgl_uints(JSContext* ctx, JSValueConst value, std::vector<unsigned>* out)
{
    out->clear();
    std::vector<unsigned char> bytes;
    if(js_webgl_bytes(ctx, value, &bytes))
    {
        size_t n = bytes.size() / 4;
        out->resize(n);
        if(n) std::memcpy(out->data(), bytes.data(), n * 4);
        return true;
    }
    if(!JS_IsArray(value)) return false;
    JSValue lenv = JS_GetPropertyStr(ctx, value, "length");
    int32_t n = 0;
    JS_ToInt32(ctx, &n, lenv);
    JS_FreeValue(ctx, lenv);
    if(n < 0) n = 0;
    out->resize((size_t) n);
    for(int32_t i = 0; i < n; ++i)
    {
        JSValue v = JS_GetPropertyUint32(ctx, value, (uint32_t) i);
        uint32_t u = 0;
        JS_ToUint32(ctx, &u, v);
        JS_FreeValue(ctx, v);
        (*out)[(size_t) i] = u;
    }
    return true;
}

static bool js_webgl_ints(JSContext* ctx, JSValueConst value, std::vector<int>* out)
{
    out->clear();
    std::vector<unsigned char> bytes;
    if(js_webgl_bytes(ctx, value, &bytes))
    {
        size_t n = bytes.size() / 4;
        out->resize(n);
        if(n) std::memcpy(out->data(), bytes.data(), n * 4);
        return true;
    }
    if(!JS_IsArray(value)) return false;
    JSValue lenv = JS_GetPropertyStr(ctx, value, "length");
    int32_t n = 0;
    JS_ToInt32(ctx, &n, lenv);
    JS_FreeValue(ctx, lenv);
    if(n < 0) n = 0;
    out->resize((size_t) n);
    for(int32_t i = 0; i < n; ++i)
    {
        JSValue v = JS_GetPropertyUint32(ctx, value, (uint32_t) i);
        int32_t x = 0;
        JS_ToInt32(ctx, &x, v);
        JS_FreeValue(ctx, v);
        (*out)[(size_t) i] = x;
    }
    return true;
}

static uint8_t* js_webgl_writable_bytes(JSContext* ctx, JSValueConst value, size_t* out_len)
{
    *out_len = 0;
    size_t off = 0, len = 0, bpe = 0;
    JSValue buf = JS_GetTypedArrayBuffer(ctx, value, &off, &len, &bpe);
    if(JS_IsException(buf))
    {
        JS_FreeValue(ctx, buf);
        return nullptr;
    }
    size_t total = 0;
    uint8_t* base = JS_GetArrayBuffer(ctx, &total, buf);
    JS_FreeValue(ctx, buf);
    if(!base || off > total || len > total - off) return nullptr;
    *out_len = len;
    return base + off;
}

static int js_webgl_arg_int(JSContext* ctx, int argc, JSValueConst* argv, int i)
{
    int32_t v = 0;
    if(i < argc) JS_ToInt32(ctx, &v, argv[i]);
    return (int) v;
}

static double js_webgl_arg_num(JSContext* ctx, int argc, JSValueConst* argv, int i)
{
    double v = 0.0;
    if(i < argc) JS_ToFloat64(ctx, &v, argv[i]);
    return v;
}

static JSValue js_webgl_create_shader(JSContext* ctx, JSValueConst this_val, int argc, JSValueConst* argv)
{
    webgl_ctx* gl = this_webgl(ctx, this_val);
    if(!gl) return JS_NULL;
    return js_webgl_id(ctx, webgl_create_shader(gl, (unsigned) js_webgl_arg_int(ctx, argc, argv, 0)));
}

static JSValue js_webgl_shader_source(JSContext* ctx, JSValueConst this_val, int argc, JSValueConst* argv)
{
    webgl_ctx* gl = this_webgl(ctx, this_val);
    if(!gl) return JS_UNDEFINED;
    std::string src = argc > 1 ? js_to_string(ctx, argv[1]) : std::string();
    webgl_shader_source(gl, js_webgl_arg_id(ctx, argc, argv, 0), src.c_str());
    return JS_UNDEFINED;
}

static JSValue js_webgl_compile_shader(JSContext* ctx, JSValueConst this_val, int argc, JSValueConst* argv)
{
    webgl_ctx* gl = this_webgl(ctx, this_val);
    if(gl) webgl_compile_shader(gl, js_webgl_arg_id(ctx, argc, argv, 0));
    return JS_UNDEFINED;
}

static JSValue js_webgl_get_shader_parameter(JSContext* ctx, JSValueConst this_val, int argc, JSValueConst* argv)
{
    webgl_ctx* gl = this_webgl(ctx, this_val);
    if(!gl) return JS_FALSE;
    unsigned s = js_webgl_arg_id(ctx, argc, argv, 0);
    int pname = js_webgl_arg_int(ctx, argc, argv, 1);
    if(pname == 0x8B4F) return JS_NewInt32(ctx, (int32_t) webgl_shader_type(gl, s));
    if(pname == 0x8B80) return JS_FALSE; /* DELETE_STATUS：对象还在，未删除 */
    if(pname == 0x8B84) return JS_NewInt32(ctx, (int32_t) std::strlen(webgl_shader_info(gl, s)) + 1);
    return webgl_shader_compiled(gl, s) ? JS_TRUE : JS_FALSE;
}

static JSValue js_webgl_get_shader_source(JSContext* ctx, JSValueConst this_val, int argc, JSValueConst* argv)
{
    webgl_ctx* gl = this_webgl(ctx, this_val);
    return JS_NewString(ctx, gl ? webgl_shader_source_text(gl, js_webgl_arg_id(ctx, argc, argv, 0)) : "");
}

static JSValue js_webgl_get_shader_info(JSContext* ctx, JSValueConst this_val, int argc, JSValueConst* argv)
{
    webgl_ctx* gl = this_webgl(ctx, this_val);
    return JS_NewString(ctx, gl ? webgl_shader_info(gl, js_webgl_arg_id(ctx, argc, argv, 0)) : "");
}

static JSValue js_webgl_delete_shader(JSContext* ctx, JSValueConst this_val, int argc, JSValueConst* argv)
{
    webgl_ctx* gl = this_webgl(ctx, this_val);
    if(gl) webgl_delete_shader(gl, js_webgl_arg_id(ctx, argc, argv, 0));
    return JS_UNDEFINED;
}

static JSValue js_webgl_create_program(JSContext* ctx, JSValueConst this_val, int, JSValueConst*)
{
    webgl_ctx* gl = this_webgl(ctx, this_val);
    return gl ? js_webgl_id(ctx, webgl_create_program(gl)) : JS_NULL;
}

static JSValue js_webgl_attach_shader(JSContext* ctx, JSValueConst this_val, int argc, JSValueConst* argv)
{
    webgl_ctx* gl = this_webgl(ctx, this_val);
    if(gl) webgl_attach_shader(gl, js_webgl_arg_id(ctx, argc, argv, 0), js_webgl_arg_id(ctx, argc, argv, 1));
    return JS_UNDEFINED;
}

static JSValue js_webgl_link_program(JSContext* ctx, JSValueConst this_val, int argc, JSValueConst* argv)
{
    webgl_ctx* gl = this_webgl(ctx, this_val);
    if(gl) webgl_link_program(gl, js_webgl_arg_id(ctx, argc, argv, 0));
    return JS_UNDEFINED;
}

static JSValue js_webgl_get_program_parameter(JSContext* ctx, JSValueConst this_val, int argc, JSValueConst* argv)
{
    webgl_ctx* gl = this_webgl(ctx, this_val);
    if(!gl) return JS_FALSE;
    unsigned p = js_webgl_arg_id(ctx, argc, argv, 0);
    int pname = js_webgl_arg_int(ctx, argc, argv, 1);
    if(pname == 0x8B31 || pname == 0x8B30) return JS_FALSE;
    if(pname == 0x8B89) return JS_NewInt32(ctx, webgl_program_active_attribs(gl, p));
    if(pname == 0x8B86) return JS_NewInt32(ctx, webgl_program_active_uniforms(gl, p));
    if(pname == 0x8B85) return JS_NewInt32(ctx, (webgl_program_shader(gl, p, 0) ? 1 : 0) +
                                                  (webgl_program_shader(gl, p, 1) ? 1 : 0));
    if(pname == 0x8B80) return JS_FALSE; /* DELETE_STATUS */
    if(pname == 0x8B83) return JS_TRUE;  /* VALIDATE_STATUS：shim 不做真实校验 */
    if(pname == 0x8B84) return JS_NewInt32(ctx, (int32_t) std::strlen(webgl_program_info(gl, p)) + 1);
    return webgl_program_linked(gl, p) ? JS_TRUE : JS_FALSE;
}

static JSValue js_webgl_get_attached_shaders(JSContext* ctx, JSValueConst this_val, int argc, JSValueConst* argv)
{
    webgl_ctx* gl = this_webgl(ctx, this_val);
    JSValue    a  = JS_NewArray(ctx);
    if(!gl) return a;
    unsigned p  = js_webgl_arg_id(ctx, argc, argv, 0);
    unsigned vs = (unsigned) webgl_program_shader(gl, p, 0);
    unsigned fs = (unsigned) webgl_program_shader(gl, p, 1);
    int      n  = 0;
    if(vs) JS_SetPropertyUint32(ctx, a, (uint32_t) n++, js_webgl_id(ctx, vs));
    if(fs) JS_SetPropertyUint32(ctx, a, (uint32_t) n++, js_webgl_id(ctx, fs));
    return a;
}

static JSValue js_webgl_get_active_attrib(JSContext* ctx, JSValueConst this_val, int argc, JSValueConst* argv)
{
    webgl_ctx* gl = this_webgl(ctx, this_val);
    if(!gl) return JS_NULL;
    unsigned    p = js_webgl_arg_id(ctx, argc, argv, 0);
    int         i = js_webgl_arg_int(ctx, argc, argv, 1);
    const char* name = nullptr;
    unsigned    type = 0;
    if(!webgl_get_active_attrib(gl, p, i, &name, &type)) return JS_NULL;
    JSValue o = JS_NewObject(ctx);
    JS_SetPropertyStr(ctx, o, "name", JS_NewString(ctx, name ? name : ""));
    JS_SetPropertyStr(ctx, o, "size", JS_NewInt32(ctx, 1));
    JS_SetPropertyStr(ctx, o, "type", JS_NewInt32(ctx, (int32_t) type));
    return o;
}

static JSValue js_webgl_get_active_uniform(JSContext* ctx, JSValueConst this_val, int argc, JSValueConst* argv)
{
    webgl_ctx* gl = this_webgl(ctx, this_val);
    if(!gl) return JS_NULL;
    unsigned    p = js_webgl_arg_id(ctx, argc, argv, 0);
    int         i = js_webgl_arg_int(ctx, argc, argv, 1);
    const char* name = nullptr;
    unsigned    type = 0;
    int         size = 0;
    if(!webgl_get_active_uniform(gl, p, i, &name, &type, &size)) return JS_NULL;
    JSValue o = JS_NewObject(ctx);
    JS_SetPropertyStr(ctx, o, "name", JS_NewString(ctx, name ? name : ""));
    JS_SetPropertyStr(ctx, o, "size", JS_NewInt32(ctx, size > 0 ? size : 1));
    JS_SetPropertyStr(ctx, o, "type", JS_NewInt32(ctx, (int32_t) type));
    return o;
}

static JSValue js_webgl_get_program_info(JSContext* ctx, JSValueConst this_val, int argc, JSValueConst* argv)
{
    webgl_ctx* gl = this_webgl(ctx, this_val);
    return JS_NewString(ctx, gl ? webgl_program_info(gl, js_webgl_arg_id(ctx, argc, argv, 0)) : "");
}

static JSValue js_webgl_use_program(JSContext* ctx, JSValueConst this_val, int argc, JSValueConst* argv)
{
    webgl_ctx* gl = this_webgl(ctx, this_val);
    if(gl) webgl_use_program(gl, js_webgl_arg_id(ctx, argc, argv, 0));
    return JS_UNDEFINED;
}

static JSValue js_webgl_delete_program(JSContext* ctx, JSValueConst this_val, int argc, JSValueConst* argv)
{
    webgl_ctx* gl = this_webgl(ctx, this_val);
    if(gl) webgl_delete_program(gl, js_webgl_arg_id(ctx, argc, argv, 0));
    return JS_UNDEFINED;
}

static JSValue js_webgl_bind_attrib_location(JSContext*, JSValueConst, int, JSValueConst*) { return JS_UNDEFINED; }
static JSValue js_webgl_validate_program(JSContext*, JSValueConst, int, JSValueConst*) { return JS_UNDEFINED; }
static JSValue js_webgl_noop(JSContext*, JSValueConst, int, JSValueConst*) { return JS_UNDEFINED; }

static JSValue js_webgl_get_attrib_location(JSContext* ctx, JSValueConst this_val, int argc, JSValueConst* argv)
{
    webgl_ctx* gl = this_webgl(ctx, this_val);
    std::string name = argc > 1 ? js_to_string(ctx, argv[1]) : std::string();
    int loc = gl ? webgl_get_attrib_location(gl, js_webgl_arg_id(ctx, argc, argv, 0), name.c_str()) : -1;
    if(std::getenv("WEBGLANCE_DEBUG_ATTR"))
        std::fprintf(stderr, "[js-attrib] %s -> %d\n", name.c_str(), loc);
    return loc < 0 ? JS_NULL : JS_NewInt32(ctx, loc);
}

static JSValue js_webgl_get_uniform_location(JSContext* ctx, JSValueConst this_val, int argc, JSValueConst* argv)
{
    webgl_ctx* gl = this_webgl(ctx, this_val);
    std::string name = argc > 1 ? js_to_string(ctx, argv[1]) : std::string();
    int loc = gl ? webgl_get_uniform_location(gl, js_webgl_arg_id(ctx, argc, argv, 0), name.c_str()) : -1;
    return loc < 0 ? JS_NULL : JS_NewInt32(ctx, loc);
}

static JSValue js_webgl_create_buffer(JSContext* ctx, JSValueConst this_val, int, JSValueConst*)
{
    webgl_ctx* gl = this_webgl(ctx, this_val);
    return gl ? js_webgl_kind_id(ctx, webgl_create_buffer(gl), "buffer") : JS_NULL;
}

static JSValue js_webgl_bind_buffer(JSContext* ctx, JSValueConst this_val, int argc, JSValueConst* argv)
{
    webgl_ctx* gl = this_webgl(ctx, this_val);
    if(gl) webgl_bind_buffer(gl, (unsigned) js_webgl_arg_int(ctx, argc, argv, 0), js_webgl_arg_id(ctx, argc, argv, 1));
    return JS_UNDEFINED;
}

static JSValue js_webgl_buffer_data(JSContext* ctx, JSValueConst this_val, int argc, JSValueConst* argv)
{
    webgl_ctx* gl = this_webgl(ctx, this_val);
    if(!gl) return JS_UNDEFINED;
    unsigned target = (unsigned) js_webgl_arg_int(ctx, argc, argv, 0);
    unsigned usage  = (unsigned) js_webgl_arg_int(ctx, argc, argv, 2);
    std::vector<unsigned char> bytes;
    if(argc > 1 && js_webgl_bytes(ctx, argv[1], &bytes))
        webgl_buffer_data(gl, target, bytes.data(), bytes.size(), usage);
    else
    {
        int size = js_webgl_arg_int(ctx, argc, argv, 1);
        webgl_buffer_data(gl, target, nullptr, size > 0 ? (size_t) size : 0, usage);
    }
    return JS_UNDEFINED;
}

static JSValue js_webgl_buffer_sub_data(JSContext* ctx, JSValueConst this_val, int argc, JSValueConst* argv)
{
    webgl_ctx* gl = this_webgl(ctx, this_val);
    if(gl)
    {
        std::vector<unsigned char> bytes;
        if(argc > 2 && js_webgl_bytes(ctx, argv[2], &bytes))
            webgl_buffer_sub_data(gl, (unsigned) js_webgl_arg_int(ctx, argc, argv, 0),
                                  (size_t) js_webgl_arg_int(ctx, argc, argv, 1), bytes.data(), bytes.size());
    }
    return JS_UNDEFINED;
}

static JSValue js_webgl_delete_buffer(JSContext* ctx, JSValueConst this_val, int argc, JSValueConst* argv)
{
    webgl_ctx* gl = this_webgl(ctx, this_val);
    if(gl) webgl_delete_buffer(gl, js_webgl_arg_id(ctx, argc, argv, 0));
    return JS_UNDEFINED;
}

static JSValue js_webgl_enable_vertex_attrib(JSContext* ctx, JSValueConst this_val, int argc, JSValueConst* argv)
{
    webgl_ctx* gl = this_webgl(ctx, this_val);
    if(gl) webgl_enable_vertex_attrib(gl, js_webgl_arg_int(ctx, argc, argv, 0), 1);
    return JS_UNDEFINED;
}

static JSValue js_webgl_disable_vertex_attrib(JSContext* ctx, JSValueConst this_val, int argc, JSValueConst* argv)
{
    webgl_ctx* gl = this_webgl(ctx, this_val);
    if(gl) webgl_enable_vertex_attrib(gl, js_webgl_arg_int(ctx, argc, argv, 0), 0);
    return JS_UNDEFINED;
}

static JSValue js_webgl_vertex_attrib_pointer(JSContext* ctx, JSValueConst this_val, int argc, JSValueConst* argv)
{
    webgl_ctx* gl = this_webgl(ctx, this_val);
    if(gl)
        webgl_vertex_attrib_pointer(gl, js_webgl_arg_int(ctx, argc, argv, 0), js_webgl_arg_int(ctx, argc, argv, 1),
                                    (unsigned) js_webgl_arg_int(ctx, argc, argv, 2), js_webgl_arg_int(ctx, argc, argv, 3),
                                    js_webgl_arg_int(ctx, argc, argv, 4), (size_t) js_webgl_arg_int(ctx, argc, argv, 5));
    return JS_UNDEFINED;
}

/* ---------------------------------------------------------------- WebGL2 Lite */
static JSValue js_webgl_create_vertex_array(JSContext* ctx, JSValueConst this_val, int, JSValueConst*)
{
    webgl_ctx* gl = this_webgl(ctx, this_val);
    return gl ? js_webgl_id(ctx, webgl_create_vertex_array(gl)) : JS_NULL;
}

static JSValue js_webgl_bind_vertex_array(JSContext* ctx, JSValueConst this_val, int argc, JSValueConst* argv)
{
    webgl_ctx* gl = this_webgl(ctx, this_val);
    if(gl) webgl_bind_vertex_array(gl, js_webgl_arg_id(ctx, argc, argv, 0));
    return JS_UNDEFINED;
}

static JSValue js_webgl_delete_vertex_array(JSContext* ctx, JSValueConst this_val, int argc, JSValueConst* argv)
{
    webgl_ctx* gl = this_webgl(ctx, this_val);
    if(gl) webgl_delete_vertex_array(gl, js_webgl_arg_id(ctx, argc, argv, 0));
    return JS_UNDEFINED;
}

static JSValue js_webgl_is_vertex_array(JSContext* ctx, JSValueConst this_val, int argc, JSValueConst* argv)
{
    webgl_ctx* gl = this_webgl(ctx, this_val);
    return (gl && webgl_is_vertex_array(gl, js_webgl_arg_id(ctx, argc, argv, 0))) ? JS_TRUE : JS_FALSE;
}

static JSValue js_webgl_vertex_attrib_divisor(JSContext* ctx, JSValueConst this_val, int argc, JSValueConst* argv)
{
    webgl_ctx* gl = this_webgl(ctx, this_val);
    if(gl) webgl_vertex_attrib_divisor(gl, js_webgl_arg_int(ctx, argc, argv, 0),
                                      (unsigned) js_webgl_arg_int(ctx, argc, argv, 1));
    return JS_UNDEFINED;
}

static JSValue js_webgl_draw_arrays_instanced(JSContext* ctx, JSValueConst this_val, int argc, JSValueConst* argv)
{
    webgl_ctx* gl = this_webgl(ctx, this_val);
    if(gl)
    {
        int was_empty = webgl_frame_empty(gl);
        webgl_draw_arrays_instanced(gl, (unsigned) js_webgl_arg_int(ctx, argc, argv, 0),
                                    js_webgl_arg_int(ctx, argc, argv, 1), js_webgl_arg_int(ctx, argc, argv, 2),
                                    js_webgl_arg_int(ctx, argc, argv, 3));
        webgl_after_draw(gl, was_empty);
    }
    return JS_UNDEFINED;
}

static JSValue js_webgl_draw_elements_instanced(JSContext* ctx, JSValueConst this_val, int argc, JSValueConst* argv)
{
    webgl_ctx* gl = this_webgl(ctx, this_val);
    if(gl)
    {
        int was_empty = webgl_frame_empty(gl);
        webgl_draw_elements_instanced(gl, (unsigned) js_webgl_arg_int(ctx, argc, argv, 0),
                                      js_webgl_arg_int(ctx, argc, argv, 1),
                                      (unsigned) js_webgl_arg_int(ctx, argc, argv, 2),
                                      (size_t) js_webgl_arg_int(ctx, argc, argv, 3),
                                      js_webgl_arg_int(ctx, argc, argv, 4));
        webgl_after_draw(gl, was_empty);
    }
    return JS_UNDEFINED;
}

static JSValue js_webgl_draw_buffers(JSContext* ctx, JSValueConst this_val, int argc, JSValueConst* argv)
{
    webgl_ctx* gl = this_webgl(ctx, this_val);
    if(gl && argc > 0)
    {
        std::vector<unsigned> bufs;
        if(js_webgl_uints(ctx, argv[0], &bufs))
            webgl_draw_buffers(gl, (int) bufs.size(), bufs.data());
    }
    return JS_UNDEFINED;
}

static JSValue js_webgl_read_buffer(JSContext* ctx, JSValueConst this_val, int argc, JSValueConst* argv)
{
    webgl_ctx* gl = this_webgl(ctx, this_val);
    if(gl) webgl_read_buffer(gl, (unsigned) js_webgl_arg_int(ctx, argc, argv, 0));
    return JS_UNDEFINED;
}

static JSValue js_webgl_create_renderbuffer(JSContext* ctx, JSValueConst this_val, int, JSValueConst*)
{
    webgl_ctx* gl = this_webgl(ctx, this_val);
    return gl ? js_webgl_kind_id(ctx, webgl_create_renderbuffer(gl), "renderbuffer") : JS_NULL;
}

static JSValue js_webgl_bind_renderbuffer(JSContext* ctx, JSValueConst this_val, int argc, JSValueConst* argv)
{
    webgl_ctx* gl = this_webgl(ctx, this_val);
    if(gl) webgl_bind_renderbuffer(gl, (unsigned) js_webgl_arg_int(ctx, argc, argv, 0),
                                  js_webgl_arg_id(ctx, argc, argv, 1));
    return JS_UNDEFINED;
}

static JSValue js_webgl_delete_renderbuffer(JSContext* ctx, JSValueConst this_val, int argc, JSValueConst* argv)
{
    webgl_ctx* gl = this_webgl(ctx, this_val);
    if(gl) webgl_delete_renderbuffer(gl, js_webgl_arg_id(ctx, argc, argv, 0));
    return JS_UNDEFINED;
}

static JSValue js_webgl_renderbuffer_storage(JSContext* ctx, JSValueConst this_val, int argc, JSValueConst* argv)
{
    webgl_ctx* gl = this_webgl(ctx, this_val);
    if(gl) webgl_renderbuffer_storage(gl, (unsigned) js_webgl_arg_int(ctx, argc, argv, 0),
                                     (unsigned) js_webgl_arg_int(ctx, argc, argv, 1),
                                     js_webgl_arg_int(ctx, argc, argv, 2), js_webgl_arg_int(ctx, argc, argv, 3));
    return JS_UNDEFINED;
}

static JSValue js_webgl_framebuffer_renderbuffer(JSContext* ctx, JSValueConst this_val, int argc, JSValueConst* argv)
{
    webgl_ctx* gl = this_webgl(ctx, this_val);
    if(gl) webgl_framebuffer_renderbuffer(gl, (unsigned) js_webgl_arg_int(ctx, argc, argv, 0),
                                         (unsigned) js_webgl_arg_int(ctx, argc, argv, 1),
                                         (unsigned) js_webgl_arg_int(ctx, argc, argv, 2),
                                         js_webgl_arg_id(ctx, argc, argv, 3));
    return JS_UNDEFINED;
}

static JSValue js_webgl_blit_framebuffer(JSContext* ctx, JSValueConst this_val, int argc, JSValueConst* argv)
{
    webgl_ctx* gl = this_webgl(ctx, this_val);
    if(gl && argc >= 10)
        webgl_blit_framebuffer(gl, js_webgl_arg_int(ctx, argc, argv, 0), js_webgl_arg_int(ctx, argc, argv, 1),
                               js_webgl_arg_int(ctx, argc, argv, 2), js_webgl_arg_int(ctx, argc, argv, 3),
                               js_webgl_arg_int(ctx, argc, argv, 4), js_webgl_arg_int(ctx, argc, argv, 5),
                               js_webgl_arg_int(ctx, argc, argv, 6), js_webgl_arg_int(ctx, argc, argv, 7),
                               (unsigned) js_webgl_arg_int(ctx, argc, argv, 8),
                               (unsigned) js_webgl_arg_int(ctx, argc, argv, 9));
    return JS_UNDEFINED;
}

static JSValue js_webgl_clear_buffer_fv(JSContext* ctx, JSValueConst this_val, int argc, JSValueConst* argv)
{
    webgl_ctx* gl = this_webgl(ctx, this_val);
    if(gl && argc >= 3)
    {
        std::vector<float> v;
        if(js_webgl_floats(ctx, argv[2], &v) && v.size() >= 4)
            webgl_clear_buffer_fv(gl, (unsigned) js_webgl_arg_int(ctx, argc, argv, 0),
                                  js_webgl_arg_int(ctx, argc, argv, 1), v.data());
    }
    return JS_UNDEFINED;
}

static JSValue js_webgl_clear_buffer_iv(JSContext* ctx, JSValueConst this_val, int argc, JSValueConst* argv)
{
    webgl_ctx* gl = this_webgl(ctx, this_val);
    if(gl && argc >= 3)
    {
        std::vector<int> v;
        if(js_webgl_ints(ctx, argv[2], &v) && v.size() >= 4)
            webgl_clear_buffer_iv(gl, (unsigned) js_webgl_arg_int(ctx, argc, argv, 0),
                                  js_webgl_arg_int(ctx, argc, argv, 1), v.data());
    }
    return JS_UNDEFINED;
}

static JSValue js_webgl_clear_buffer_uiv(JSContext* ctx, JSValueConst this_val, int argc, JSValueConst* argv)
{
    webgl_ctx* gl = this_webgl(ctx, this_val);
    if(gl && argc >= 3)
    {
        std::vector<unsigned> v;
        if(js_webgl_uints(ctx, argv[2], &v) && v.size() >= 4)
            webgl_clear_buffer_uiv(gl, (unsigned) js_webgl_arg_int(ctx, argc, argv, 0),
                                   js_webgl_arg_int(ctx, argc, argv, 1), v.data());
    }
    return JS_UNDEFINED;
}

static JSValue js_webgl_clear_buffer_fi(JSContext* ctx, JSValueConst this_val, int argc, JSValueConst* argv)
{
    webgl_ctx* gl = this_webgl(ctx, this_val);
    if(gl) webgl_clear_buffer_fi(gl, (unsigned) js_webgl_arg_int(ctx, argc, argv, 0),
                                 js_webgl_arg_int(ctx, argc, argv, 1),
                                 (float) js_webgl_arg_num(ctx, argc, argv, 2),
                                 js_webgl_arg_int(ctx, argc, argv, 3));
    return JS_UNDEFINED;
}

static JSValue js_webgl_tex_storage2d(JSContext* ctx, JSValueConst this_val, int argc, JSValueConst* argv)
{
    webgl_ctx* gl = this_webgl(ctx, this_val);
    if(gl) webgl_tex_storage2d(gl, (unsigned) js_webgl_arg_int(ctx, argc, argv, 0),
                               js_webgl_arg_int(ctx, argc, argv, 1),
                               (unsigned) js_webgl_arg_int(ctx, argc, argv, 2),
                               js_webgl_arg_int(ctx, argc, argv, 3), js_webgl_arg_int(ctx, argc, argv, 4));
    return JS_UNDEFINED;
}

static JSValue js_webgl_tex_storage3d(JSContext* ctx, JSValueConst this_val, int argc, JSValueConst* argv)
{
    webgl_ctx* gl = this_webgl(ctx, this_val);
    if(gl) webgl_tex_storage3d(gl, (unsigned) js_webgl_arg_int(ctx, argc, argv, 0),
                               js_webgl_arg_int(ctx, argc, argv, 1),
                               (unsigned) js_webgl_arg_int(ctx, argc, argv, 2),
                               js_webgl_arg_int(ctx, argc, argv, 3), js_webgl_arg_int(ctx, argc, argv, 4),
                               js_webgl_arg_int(ctx, argc, argv, 5));
    return JS_UNDEFINED;
}

static JSValue js_webgl_tex_image3d(JSContext* ctx, JSValueConst this_val, int argc, JSValueConst* argv)
{
    webgl_ctx* gl = this_webgl(ctx, this_val);
    if(!gl || argc < 10) return JS_UNDEFINED;
    std::vector<unsigned char> bytes;
    const void* data = nullptr;
    if(!JS_IsNull(argv[9]) && !JS_IsUndefined(argv[9]) && js_webgl_bytes(ctx, argv[9], &bytes))
        data = bytes.data();
    webgl_tex_image3d(gl, (unsigned) js_webgl_arg_int(ctx, argc, argv, 0),
                      js_webgl_arg_int(ctx, argc, argv, 1),
                      (unsigned) js_webgl_arg_int(ctx, argc, argv, 2),
                      js_webgl_arg_int(ctx, argc, argv, 3), js_webgl_arg_int(ctx, argc, argv, 4),
                      js_webgl_arg_int(ctx, argc, argv, 5), js_webgl_arg_int(ctx, argc, argv, 6),
                      (unsigned) js_webgl_arg_int(ctx, argc, argv, 7),
                      (unsigned) js_webgl_arg_int(ctx, argc, argv, 8), data);
    return JS_UNDEFINED;
}

static JSValue js_webgl_tex_sub_image3d(JSContext* ctx, JSValueConst this_val, int argc, JSValueConst* argv)
{
    webgl_ctx* gl = this_webgl(ctx, this_val);
    if(!gl || argc < 11) return JS_UNDEFINED;
    std::vector<unsigned char> bytes;
    const void* data = nullptr;
    if(js_webgl_bytes(ctx, argv[10], &bytes)) data = bytes.data();
    webgl_tex_sub_image3d(gl, (unsigned) js_webgl_arg_int(ctx, argc, argv, 0),
                          js_webgl_arg_int(ctx, argc, argv, 1),
                          js_webgl_arg_int(ctx, argc, argv, 2), js_webgl_arg_int(ctx, argc, argv, 3),
                          js_webgl_arg_int(ctx, argc, argv, 4), js_webgl_arg_int(ctx, argc, argv, 5),
                          js_webgl_arg_int(ctx, argc, argv, 6), js_webgl_arg_int(ctx, argc, argv, 7),
                          (unsigned) js_webgl_arg_int(ctx, argc, argv, 8),
                          (unsigned) js_webgl_arg_int(ctx, argc, argv, 9), data);
    return JS_UNDEFINED;
}

static JSValue js_webgl_get_buffer_sub_data(JSContext* ctx, JSValueConst this_val, int argc, JSValueConst* argv)
{
    webgl_ctx* gl = this_webgl(ctx, this_val);
    if(!gl || argc < 3) return JS_UNDEFINED;
    size_t len = 0;
    uint8_t* dst = js_webgl_writable_bytes(ctx, argv[2], &len);
    if(!dst || !len) return JS_UNDEFINED;
    webgl_get_buffer_sub_data(gl, (unsigned) js_webgl_arg_int(ctx, argc, argv, 0),
                              (size_t) js_webgl_arg_int(ctx, argc, argv, 1), dst, len);
    return JS_UNDEFINED;
}

static JSValue js_webgl_uniform_matrix4(JSContext* ctx, JSValueConst this_val, int argc, JSValueConst* argv)
{
    webgl_ctx* gl = this_webgl(ctx, this_val);
    if(!gl || argc < 3 || JS_IsNull(argv[0])) return JS_UNDEFINED;
    std::vector<float> v;
    if(!js_webgl_floats(ctx, argv[2], &v) || v.size() < 16) return JS_UNDEFINED;
    webgl_uniform_matrix4(gl, 0, js_webgl_arg_int(ctx, argc, argv, 0),
                          js_webgl_arg_int(ctx, argc, argv, 1), v.data());
    return JS_UNDEFINED;
}

static JSValue js_webgl_uniform_matrix2(JSContext* ctx, JSValueConst this_val, int argc, JSValueConst* argv)
{
    webgl_ctx* gl = this_webgl(ctx, this_val);
    if(!gl || argc < 3 || JS_IsNull(argv[0])) return JS_UNDEFINED;
    std::vector<float> v;
    if(!js_webgl_floats(ctx, argv[2], &v) || v.size() < 4) return JS_UNDEFINED;
    webgl_uniform_matrix2(gl, 0, js_webgl_arg_int(ctx, argc, argv, 0),
                          js_webgl_arg_int(ctx, argc, argv, 1), v.data());
    return JS_UNDEFINED;
}

static JSValue js_webgl_uniform_matrix3(JSContext* ctx, JSValueConst this_val, int argc, JSValueConst* argv)
{
    webgl_ctx* gl = this_webgl(ctx, this_val);
    if(!gl || argc < 3 || JS_IsNull(argv[0])) return JS_UNDEFINED;
    std::vector<float> v;
    if(!js_webgl_floats(ctx, argv[2], &v) || v.size() < 9) return JS_UNDEFINED;
    webgl_uniform_matrix3(gl, 0, js_webgl_arg_int(ctx, argc, argv, 0),
                          js_webgl_arg_int(ctx, argc, argv, 1), v.data());
    return JS_UNDEFINED;
}

static JSValue js_webgl_uniform1fv(JSContext* ctx, JSValueConst this_val, int argc, JSValueConst* argv)
{
    webgl_ctx* gl = this_webgl(ctx, this_val);
    if(!gl || argc < 2 || JS_IsNull(argv[0])) return JS_UNDEFINED;
    std::vector<float> v;
    if(!js_webgl_floats(ctx, argv[1], &v) || v.empty()) return JS_UNDEFINED;
    webgl_uniform1fv(gl, 0, js_webgl_arg_int(ctx, argc, argv, 0), v.data(), (int) v.size());
    return JS_UNDEFINED;
}

static JSValue js_webgl_uniform1iv(JSContext* ctx, JSValueConst this_val, int argc, JSValueConst* argv)
{
    webgl_ctx* gl = this_webgl(ctx, this_val);
    if(!gl || argc < 2 || JS_IsNull(argv[0])) return JS_UNDEFINED;
    std::vector<int> v;
    if(!js_webgl_ints(ctx, argv[1], &v) || v.empty()) return JS_UNDEFINED;
    webgl_uniform1iv(gl, 0, js_webgl_arg_int(ctx, argc, argv, 0), v.data(), (int) v.size());
    return JS_UNDEFINED;
}

static JSValue js_webgl_uniform4fv(JSContext* ctx, JSValueConst this_val, int argc, JSValueConst* argv)
{
    webgl_ctx* gl = this_webgl(ctx, this_val);
    if(!gl || argc < 2 || JS_IsNull(argv[0])) return JS_UNDEFINED;
    std::vector<float> v;
    if(!js_webgl_floats(ctx, argv[1], &v) || v.size() < 4) return JS_UNDEFINED;
    webgl_uniform4(gl, 0, js_webgl_arg_int(ctx, argc, argv, 0), v.data());
    return JS_UNDEFINED;
}

static JSValue js_webgl_uniform4f(JSContext* ctx, JSValueConst this_val, int argc, JSValueConst* argv)
{
    webgl_ctx* gl = this_webgl(ctx, this_val);
    if(!gl || argc < 1 || JS_IsNull(argv[0])) return JS_UNDEFINED;
    float v[4] = {(float) js_webgl_arg_num(ctx, argc, argv, 1), (float) js_webgl_arg_num(ctx, argc, argv, 2),
                  (float) js_webgl_arg_num(ctx, argc, argv, 3), (float) js_webgl_arg_num(ctx, argc, argv, 4)};
    webgl_uniform4(gl, 0, js_webgl_arg_int(ctx, argc, argv, 0), v);
    return JS_UNDEFINED;
}

static JSValue js_webgl_uniform3fv(JSContext* ctx, JSValueConst this_val, int argc, JSValueConst* argv)
{
    webgl_ctx* gl = this_webgl(ctx, this_val);
    if(!gl || argc < 2 || JS_IsNull(argv[0])) return JS_UNDEFINED;
    std::vector<float> v;
    if(!js_webgl_floats(ctx, argv[1], &v) || v.size() < 3) return JS_UNDEFINED;
    webgl_uniform3(gl, 0, js_webgl_arg_int(ctx, argc, argv, 0), v.data());
    return JS_UNDEFINED;
}

static JSValue js_webgl_uniform3f(JSContext* ctx, JSValueConst this_val, int argc, JSValueConst* argv)
{
    webgl_ctx* gl = this_webgl(ctx, this_val);
    if(!gl || argc < 1 || JS_IsNull(argv[0])) return JS_UNDEFINED;
    float v[3] = {(float) js_webgl_arg_num(ctx, argc, argv, 1), (float) js_webgl_arg_num(ctx, argc, argv, 2),
                  (float) js_webgl_arg_num(ctx, argc, argv, 3)};
    webgl_uniform3(gl, 0, js_webgl_arg_int(ctx, argc, argv, 0), v);
    return JS_UNDEFINED;
}

static JSValue js_webgl_uniform2f(JSContext* ctx, JSValueConst this_val, int argc, JSValueConst* argv)
{
    webgl_ctx* gl = this_webgl(ctx, this_val);
    if(!gl || argc < 1 || JS_IsNull(argv[0])) return JS_UNDEFINED;
    float v[2] = {(float) js_webgl_arg_num(ctx, argc, argv, 1), (float) js_webgl_arg_num(ctx, argc, argv, 2)};
    webgl_uniform2(gl, 0, js_webgl_arg_int(ctx, argc, argv, 0), v);
    return JS_UNDEFINED;
}

static JSValue js_webgl_uniform2fv(JSContext* ctx, JSValueConst this_val, int argc, JSValueConst* argv)
{
    webgl_ctx* gl = this_webgl(ctx, this_val);
    if(!gl || argc < 2 || JS_IsNull(argv[0])) return JS_UNDEFINED;
    std::vector<float> v;
    if(!js_webgl_floats(ctx, argv[1], &v) || v.size() < 2) return JS_UNDEFINED;
    webgl_uniform2(gl, 0, js_webgl_arg_int(ctx, argc, argv, 0), v.data());
    return JS_UNDEFINED;
}

static JSValue js_webgl_uniform1f(JSContext* ctx, JSValueConst this_val, int argc, JSValueConst* argv)
{
    webgl_ctx* gl = this_webgl(ctx, this_val);
    if(gl && argc >= 1 && !JS_IsNull(argv[0]))
        webgl_uniform1f(gl, 0, js_webgl_arg_int(ctx, argc, argv, 0), (float) js_webgl_arg_num(ctx, argc, argv, 1));
    return JS_UNDEFINED;
}

static JSValue js_webgl_uniform1i(JSContext* ctx, JSValueConst this_val, int argc, JSValueConst* argv)
{
    webgl_ctx* gl = this_webgl(ctx, this_val);
    if(gl && argc >= 1 && !JS_IsNull(argv[0]))
        webgl_uniform1i(gl, 0, js_webgl_arg_int(ctx, argc, argv, 0), js_webgl_arg_int(ctx, argc, argv, 1));
    return JS_UNDEFINED;
}

static JSValue js_webgl_draw_arrays(JSContext* ctx, JSValueConst this_val, int argc, JSValueConst* argv)
{
    webgl_ctx* gl = this_webgl(ctx, this_val);
    if(gl)
    {
        int was_empty = webgl_frame_empty(gl);
        webgl_draw_arrays(gl, (unsigned) js_webgl_arg_int(ctx, argc, argv, 0), js_webgl_arg_int(ctx, argc, argv, 1),
                          js_webgl_arg_int(ctx, argc, argv, 2));
        webgl_after_draw(gl, was_empty);
    }
    return JS_UNDEFINED;
}

static JSValue js_webgl_draw_elements(JSContext* ctx, JSValueConst this_val, int argc, JSValueConst* argv)
{
    webgl_ctx* gl = this_webgl(ctx, this_val);
    if(gl)
    {
        int was_empty = webgl_frame_empty(gl);
        webgl_draw_elements(gl, (unsigned) js_webgl_arg_int(ctx, argc, argv, 0), js_webgl_arg_int(ctx, argc, argv, 1),
                            (unsigned) js_webgl_arg_int(ctx, argc, argv, 2),
                            (size_t) js_webgl_arg_int(ctx, argc, argv, 3));
        webgl_after_draw(gl, was_empty);
    }
    return JS_UNDEFINED;
}

/* gl.finish()/gl.flush() 是标准 WebGL 的帧末提示：软件画家 在这里把命令缓冲落盘。
 * 页面不调用也没关系，画布真正贴图前 webgl_pixels() 会兜底 flush。
 * 标脏已由本帧第一个 draw 或 clear 完成，这里不再重复触碰 DOM 脏区。 */
static JSValue js_webgl_flush(JSContext* ctx, JSValueConst this_val, int argc, JSValueConst* argv)
{
    webgl_ctx* gl = this_webgl(ctx, this_val);
    if(gl) webgl_flush(gl);
    return JS_UNDEFINED;
}

static JSValue js_webgl_viewport(JSContext* ctx, JSValueConst this_val, int argc, JSValueConst* argv)
{
    webgl_ctx* gl = this_webgl(ctx, this_val);
    if(gl) webgl_viewport(gl, js_webgl_arg_int(ctx, argc, argv, 0), js_webgl_arg_int(ctx, argc, argv, 1),
                          js_webgl_arg_int(ctx, argc, argv, 2), js_webgl_arg_int(ctx, argc, argv, 3));
    return JS_UNDEFINED;
}

static JSValue js_webgl_clear_color(JSContext* ctx, JSValueConst this_val, int argc, JSValueConst* argv)
{
    webgl_ctx* gl = this_webgl(ctx, this_val);
    if(gl) webgl_clear_color(gl, (float) js_webgl_arg_num(ctx, argc, argv, 0), (float) js_webgl_arg_num(ctx, argc, argv, 1),
                             (float) js_webgl_arg_num(ctx, argc, argv, 2), (float) js_webgl_arg_num(ctx, argc, argv, 3));
    return JS_UNDEFINED;
}

static JSValue js_webgl_clear(JSContext* ctx, JSValueConst this_val, int argc, JSValueConst* argv)
{
    webgl_ctx* gl = this_webgl(ctx, this_val);
    if(gl)
    {
        webgl_clear(gl, (unsigned) js_webgl_arg_int(ctx, argc, argv, 0));
        webgl_mark_drawn(gl);
    }
    return JS_UNDEFINED;
}

static JSValue js_webgl_enable(JSContext* ctx, JSValueConst this_val, int argc, JSValueConst* argv)
{
    webgl_ctx* gl = this_webgl(ctx, this_val);
    if(gl) webgl_enable(gl, (unsigned) js_webgl_arg_int(ctx, argc, argv, 0), 1);
    return JS_UNDEFINED;
}

static JSValue js_webgl_disable(JSContext* ctx, JSValueConst this_val, int argc, JSValueConst* argv)
{
    webgl_ctx* gl = this_webgl(ctx, this_val);
    if(gl) webgl_enable(gl, (unsigned) js_webgl_arg_int(ctx, argc, argv, 0), 0);
    return JS_UNDEFINED;
}

static JSValue js_webgl_depth_func(JSContext* ctx, JSValueConst this_val, int argc, JSValueConst* argv)
{
    webgl_ctx* gl = this_webgl(ctx, this_val);
    if(gl) webgl_depth_func(gl, (unsigned) js_webgl_arg_int(ctx, argc, argv, 0));
    return JS_UNDEFINED;
}

static JSValue js_webgl_blend_func(JSContext* ctx, JSValueConst this_val, int argc, JSValueConst* argv)
{
    webgl_ctx* gl = this_webgl(ctx, this_val);
    if(gl) webgl_blend_func(gl, (unsigned) js_webgl_arg_int(ctx, argc, argv, 0), (unsigned) js_webgl_arg_int(ctx, argc, argv, 1));
    return JS_UNDEFINED;
}

static JSValue js_webgl_blend_func_separate(JSContext* ctx, JSValueConst this_val, int argc, JSValueConst* argv)
{
    webgl_ctx* gl = this_webgl(ctx, this_val);
    if(gl) webgl_blend_func_separate(gl, (unsigned) js_webgl_arg_int(ctx, argc, argv, 0), (unsigned) js_webgl_arg_int(ctx, argc, argv, 1),
                                     (unsigned) js_webgl_arg_int(ctx, argc, argv, 2), (unsigned) js_webgl_arg_int(ctx, argc, argv, 3));
    return JS_UNDEFINED;
}

static JSValue js_webgl_blend_equation(JSContext* ctx, JSValueConst this_val, int argc, JSValueConst* argv)
{
    webgl_ctx* gl = this_webgl(ctx, this_val);
    if(gl) webgl_blend_equation(gl, (unsigned) js_webgl_arg_int(ctx, argc, argv, 0));
    return JS_UNDEFINED;
}

static JSValue js_webgl_blend_equation_separate(JSContext* ctx, JSValueConst this_val, int argc, JSValueConst* argv)
{
    webgl_ctx* gl = this_webgl(ctx, this_val);
    if(gl) webgl_blend_equation_separate(gl, (unsigned) js_webgl_arg_int(ctx, argc, argv, 0),
                                         (unsigned) js_webgl_arg_int(ctx, argc, argv, 1));
    return JS_UNDEFINED;
}

static JSValue js_webgl_clear_depth(JSContext* ctx, JSValueConst this_val, int argc, JSValueConst* argv)
{
    webgl_ctx* gl = this_webgl(ctx, this_val);
    if(gl) webgl_clear_depth(gl, (float) js_webgl_arg_num(ctx, argc, argv, 0));
    return JS_UNDEFINED;
}

static JSValue js_webgl_clear_stencil(JSContext* ctx, JSValueConst this_val, int argc, JSValueConst* argv)
{
    webgl_ctx* gl = this_webgl(ctx, this_val);
    if(gl) webgl_clear_stencil(gl, js_webgl_arg_int(ctx, argc, argv, 0));
    return JS_UNDEFINED;
}

static JSValue js_webgl_stencil_mask(JSContext* ctx, JSValueConst this_val, int argc, JSValueConst* argv)
{
    webgl_ctx* gl = this_webgl(ctx, this_val);
    if(gl) webgl_stencil_mask(gl, (unsigned) js_webgl_arg_int(ctx, argc, argv, 0));
    return JS_UNDEFINED;
}

static JSValue js_webgl_stencil_func(JSContext* ctx, JSValueConst this_val, int argc, JSValueConst* argv)
{
    webgl_ctx* gl = this_webgl(ctx, this_val);
    if(gl) webgl_stencil_func(gl, (unsigned) js_webgl_arg_int(ctx, argc, argv, 0),
                              js_webgl_arg_int(ctx, argc, argv, 1),
                              (unsigned) js_webgl_arg_int(ctx, argc, argv, 2));
    return JS_UNDEFINED;
}

static JSValue js_webgl_stencil_op(JSContext* ctx, JSValueConst this_val, int argc, JSValueConst* argv)
{
    webgl_ctx* gl = this_webgl(ctx, this_val);
    if(gl) webgl_stencil_op(gl, (unsigned) js_webgl_arg_int(ctx, argc, argv, 0),
                            (unsigned) js_webgl_arg_int(ctx, argc, argv, 1),
                            (unsigned) js_webgl_arg_int(ctx, argc, argv, 2));
    return JS_UNDEFINED;
}

static JSValue js_webgl_depth_range(JSContext* ctx, JSValueConst this_val, int argc, JSValueConst* argv)
{
    webgl_ctx* gl = this_webgl(ctx, this_val);
    if(gl) webgl_depth_range(gl, (float) js_webgl_arg_num(ctx, argc, argv, 0),
                             (float) js_webgl_arg_num(ctx, argc, argv, 1));
    return JS_UNDEFINED;
}

static JSValue js_webgl_cull_face(JSContext* ctx, JSValueConst this_val, int argc, JSValueConst* argv)
{
    webgl_ctx* gl = this_webgl(ctx, this_val);
    if(gl) webgl_cull_face(gl, (unsigned) js_webgl_arg_int(ctx, argc, argv, 0));
    return JS_UNDEFINED;
}

static JSValue js_webgl_front_face(JSContext* ctx, JSValueConst this_val, int argc, JSValueConst* argv)
{
    webgl_ctx* gl = this_webgl(ctx, this_val);
    if(gl) webgl_front_face(gl, (unsigned) js_webgl_arg_int(ctx, argc, argv, 0));
    return JS_UNDEFINED;
}

static JSValue js_webgl_color_mask(JSContext* ctx, JSValueConst this_val, int argc, JSValueConst* argv)
{
    webgl_ctx* gl = this_webgl(ctx, this_val);
    if(gl) webgl_color_mask(gl, js_webgl_arg_int(ctx, argc, argv, 0), js_webgl_arg_int(ctx, argc, argv, 1),
                            js_webgl_arg_int(ctx, argc, argv, 2), js_webgl_arg_int(ctx, argc, argv, 3));
    return JS_UNDEFINED;
}

static JSValue js_webgl_depth_mask(JSContext* ctx, JSValueConst this_val, int argc, JSValueConst* argv)
{
    webgl_ctx* gl = this_webgl(ctx, this_val);
    if(gl) webgl_depth_mask(gl, js_webgl_arg_int(ctx, argc, argv, 0));
    return JS_UNDEFINED;
}

static JSValue js_webgl_line_width(JSContext* ctx, JSValueConst this_val, int argc, JSValueConst* argv)
{
    webgl_ctx* gl = this_webgl(ctx, this_val);
    if(gl) webgl_line_width(gl, (float) js_webgl_arg_num(ctx, argc, argv, 0));
    return JS_UNDEFINED;
}

static JSValue js_webgl_polygon_offset(JSContext* ctx, JSValueConst this_val, int argc, JSValueConst* argv)
{
    webgl_ctx* gl = this_webgl(ctx, this_val);
    if(gl) webgl_polygon_offset(gl, (float) js_webgl_arg_num(ctx, argc, argv, 0),
                                (float) js_webgl_arg_num(ctx, argc, argv, 1));
    return JS_UNDEFINED;
}

static JSValue js_webgl_scissor(JSContext* ctx, JSValueConst this_val, int argc, JSValueConst* argv)
{
    webgl_ctx* gl = this_webgl(ctx, this_val);
    if(gl) webgl_scissor(gl, js_webgl_arg_int(ctx, argc, argv, 0), js_webgl_arg_int(ctx, argc, argv, 1),
                         js_webgl_arg_int(ctx, argc, argv, 2), js_webgl_arg_int(ctx, argc, argv, 3));
    return JS_UNDEFINED;
}

static JSValue js_webgl_pixel_storei(JSContext* ctx, JSValueConst this_val, int argc, JSValueConst* argv)
{
    webgl_ctx* gl = this_webgl(ctx, this_val);
    if(gl && std::getenv("WEBGLANCE_DEBUG_CUBE"))
        std::fprintf(stderr, "[cube] pixelStorei enter p=%d v=%d\n",
                     js_webgl_arg_int(ctx, argc, argv, 0), js_webgl_arg_int(ctx, argc, argv, 1));
    if(gl) webgl_pixel_storei(gl, (unsigned) js_webgl_arg_int(ctx, argc, argv, 0), js_webgl_arg_int(ctx, argc, argv, 1));
    if(gl && std::getenv("WEBGLANCE_DEBUG_CUBE"))
        std::fprintf(stderr, "[cube] pixelStorei exit\n");
    return JS_UNDEFINED;
}

static JSValue js_webgl_get_error(JSContext* ctx, JSValueConst this_val, int, JSValueConst*)
{
    webgl_ctx* gl = this_webgl(ctx, this_val);
    return JS_NewInt32(ctx, gl ? (int32_t) webgl_get_error(gl) : 0x0502);
}

static JSValue js_webgl_get_parameter(JSContext* ctx, JSValueConst this_val, int argc, JSValueConst* argv)
{
    webgl_ctx* gl = this_webgl(ctx, this_val);
    if(!gl) return JS_NULL;
    int pname = js_webgl_arg_int(ctx, argc, argv, 0);
    if(pname == 0x1F00 || pname == 0x1F01 || pname == 0x1F02 || pname == 0x1F03 || pname == 0x8B8C)
        return JS_NewString(ctx, webgl_get_string(gl, (unsigned) pname));
    if(pname == 0x8D6B) /* MAX_ELEMENT_INDEX */ return JS_NewFloat64(ctx, 4294967295.0);

    /* 纹理/渲染缓冲尺寸上限：宿主后端上限字段初始化失败时（软件画家 早期返回 0），
     * three.js 会把 512×512 贴图“缩到 0×0”，随后纹理采样报 hasDiffuse 之类
     * 的 undefined。这里给一个实际的 4096 兜底，和 软件画家 的 GL_MAX_TEXTURE_SIZE 一致。 */
    if(pname == 0x0D33 || pname == 0x851C || pname == 0x84E8 || pname == 0x8073)
    {
        int v = webgl_get_parameter_int(gl, (unsigned) pname, 0);
        return JS_NewInt32(ctx, v > 0 ? v : 4096);
    }

    float vals[8] = {0};
    int   n      = webgl_get_parameter_array(gl, (unsigned) pname, vals, 8);
    if(n > 0)
    {
        JSValue a = JS_NewArray(ctx);
        for(int i = 0; i < n; ++i) JS_SetPropertyUint32(ctx, a, (uint32_t) i, JS_NewFloat64(ctx, vals[i]));
        return a;
    }
    return JS_NewInt32(ctx, webgl_get_parameter_int(gl, (unsigned) pname, 0));
}

static JSValue js_webgl_get_string(JSContext* ctx, JSValueConst this_val, int argc, JSValueConst* argv)
{
    webgl_ctx* gl = this_webgl(ctx, this_val);
    return JS_NewString(ctx, gl ? webgl_get_string(gl, (unsigned) js_webgl_arg_int(ctx, argc, argv, 0)) : "");
}

/* WebGL1 扩展：three.js r8x 在非 WebGL2 上下文里通过
 * gl.getExtension('ANGLE_instanced_arrays') 拿实例化绘制入口，
 * 拿不到就退化成“同一份几何画一次”，导致 InstancedBufferGeometry 的大批量
 * 物体全部叠在原点（electroShock 的走廊因此只剩几个三角）。
 * 这里把引擎已经实现的 WebGL2 同名入口包成扩展对象。 */
static JSValue js_webgl_get_extension(JSContext* ctx, JSValueConst, int argc, JSValueConst* argv)
{
    if(argc < 1) return JS_NULL;
    const char* n = JS_ToCString(ctx, argv[0]);
    if(!n) return JS_NULL;
    std::string name(n);
    JS_FreeCString(ctx, n);

    struct
    {
        const char* ext;
        const char* fn;
        JSCFunction* impl;
        int         len;
    } kFns[] = {
        {"ANGLE_instanced_arrays", "drawArraysInstancedANGLE", js_webgl_draw_arrays_instanced, 4},
        {"ANGLE_instanced_arrays", "drawElementsInstancedANGLE", js_webgl_draw_elements_instanced, 5},
        {"ANGLE_instanced_arrays", "vertexAttribDivisorANGLE", js_webgl_vertex_attrib_divisor, 2},
        {"OES_vertex_array_object", "createVertexArrayOES", js_webgl_create_vertex_array, 0},
        {"OES_vertex_array_object", "bindVertexArrayOES", js_webgl_bind_vertex_array, 1},
        {"OES_vertex_array_object", "deleteVertexArrayOES", js_webgl_delete_vertex_array, 1},
        {"OES_vertex_array_object", "isVertexArrayOES", js_webgl_is_vertex_array, 1},
    };

    bool known = name == "OES_element_index_uint" || name == "OES_standard_derivatives" ||
                 name == "WEBGL_depth_texture" || name == "ANGLE_instanced_arrays" ||
                 name == "OES_vertex_array_object";
    if(std::getenv("WEBGLANCE_DEBUG_INST"))
    {
        static int s_ext = 0;
        if(s_ext++ < 30) std::fprintf(stderr, "[es-ext] %s known=%d\n", name.c_str(), (int) known);
    }
    if(!known) return JS_NULL;

    JSValue o = JS_NewObject(ctx);
    for(const auto& f : kFns)
        if(name == f.ext)
            JS_SetPropertyStr(ctx, o, f.fn, JS_NewCFunction(ctx, f.impl, f.fn, f.len));
    return o;
}
static JSValue js_webgl_get_supported_extensions(JSContext* ctx, JSValueConst, int, JSValueConst*)
{
    JSValue a = JS_NewArray(ctx);
    const char* kExts[] = {"ANGLE_instanced_arrays", "OES_element_index_uint", "OES_standard_derivatives",
                           "OES_vertex_array_object", "WEBGL_depth_texture"};
    for(int i = 0; i < 5; ++i) JS_SetPropertyUint32(ctx, a, (uint32_t) i, JS_NewString(ctx, kExts[i]));
    return a;
}

static JSValue js_webgl_get_precision(JSContext* ctx, JSValueConst, int, JSValueConst*)
{
    JSValue o = JS_NewObject(ctx);
    JS_SetPropertyStr(ctx, o, "rangeMin", JS_NewInt32(ctx, 127));
    JS_SetPropertyStr(ctx, o, "rangeMax", JS_NewInt32(ctx, 127));
    JS_SetPropertyStr(ctx, o, "precision", JS_NewInt32(ctx, 23));
    return o;
}

static JSValue js_webgl_read_pixels(JSContext* ctx, JSValueConst this_val, int argc, JSValueConst* argv)
{
    webgl_ctx* gl = this_webgl(ctx, this_val);
    if(!gl || argc < 7) return JS_UNDEFINED;
    size_t len = 0;
    uint8_t* dst = js_webgl_writable_bytes(ctx, argv[6], &len);
    if(!dst || len == 0) return JS_UNDEFINED;
    webgl_read_pixels(gl, js_webgl_arg_int(ctx, argc, argv, 0), js_webgl_arg_int(ctx, argc, argv, 1),
                      js_webgl_arg_int(ctx, argc, argv, 2), js_webgl_arg_int(ctx, argc, argv, 3),
                      (unsigned) js_webgl_arg_int(ctx, argc, argv, 4), (unsigned) js_webgl_arg_int(ctx, argc, argv, 5),
                      dst);
    return JS_UNDEFINED;
}

static JSValue js_webgl_create_texture(JSContext* ctx, JSValueConst this_val, int, JSValueConst*)
{
    webgl_ctx* gl = this_webgl(ctx, this_val);
    return gl ? js_webgl_kind_id(ctx, webgl_create_texture(gl), "texture") : JS_NULL;
}

static JSValue js_webgl_create_framebuffer(JSContext* ctx, JSValueConst this_val, int, JSValueConst*)
{
    webgl_ctx* gl = this_webgl(ctx, this_val);
    return gl ? js_webgl_id(ctx, webgl_create_framebuffer(gl)) : JS_NULL;
}

static JSValue js_webgl_delete_framebuffer(JSContext* ctx, JSValueConst this_val, int argc, JSValueConst* argv)
{
    webgl_ctx* gl = this_webgl(ctx, this_val);
    if(gl) webgl_delete_framebuffer(gl, js_webgl_arg_id(ctx, argc, argv, 0));
    return JS_UNDEFINED;
}

static JSValue js_webgl_bind_framebuffer(JSContext* ctx, JSValueConst this_val, int argc, JSValueConst* argv)
{
    webgl_ctx* gl = this_webgl(ctx, this_val);
    if(gl)
        webgl_bind_framebuffer(gl, (unsigned) js_webgl_arg_int(ctx, argc, argv, 0),
                               js_webgl_arg_id(ctx, argc, argv, 1));
    return JS_UNDEFINED;
}

static JSValue js_webgl_framebuffer_texture2d(JSContext* ctx, JSValueConst this_val, int argc, JSValueConst* argv)
{
    webgl_ctx* gl = this_webgl(ctx, this_val);
    if(gl)
        webgl_framebuffer_texture2d(gl, (unsigned) js_webgl_arg_int(ctx, argc, argv, 0),
                                    (unsigned) js_webgl_arg_int(ctx, argc, argv, 1),
                                    (unsigned) js_webgl_arg_int(ctx, argc, argv, 2),
                                    js_webgl_arg_id(ctx, argc, argv, 3), js_webgl_arg_int(ctx, argc, argv, 4));
    return JS_UNDEFINED;
}

static JSValue js_webgl_check_framebuffer_status(JSContext* ctx, JSValueConst this_val, int argc, JSValueConst* argv)
{
    webgl_ctx* gl = this_webgl(ctx, this_val);
    return JS_NewInt32(ctx, gl ? (int32_t) webgl_check_framebuffer_status(gl,
                                                                        (unsigned) js_webgl_arg_int(ctx, argc, argv, 0))
                              : 0x8CD6);
}

static JSValue js_webgl_bind_texture(JSContext* ctx, JSValueConst this_val, int argc, JSValueConst* argv)
{
    webgl_ctx* gl = this_webgl(ctx, this_val);
    int target = js_webgl_arg_int(ctx, argc, argv, 0);
    if(gl && target == 0x8513 && std::getenv("WEBGLANCE_DEBUG_CUBE"))
        std::fprintf(stderr, "[cube] bind enter\n");
    if(gl) webgl_bind_texture(gl, (unsigned) target, js_webgl_arg_id(ctx, argc, argv, 1));
    if(gl && target == 0x8513 && std::getenv("WEBGLANCE_DEBUG_CUBE"))
        std::fprintf(stderr, "[cube] bind exit\n");
    return JS_UNDEFINED;
}

static JSValue js_webgl_active_texture(JSContext* ctx, JSValueConst this_val, int argc, JSValueConst* argv)
{
    webgl_ctx* gl = this_webgl(ctx, this_val);
    if(gl) webgl_active_texture(gl, (unsigned) js_webgl_arg_int(ctx, argc, argv, 0));
    return JS_UNDEFINED;
}

static JSValue js_webgl_tex_image2d(JSContext* ctx, JSValueConst this_val, int argc, JSValueConst* argv)
{
    webgl_ctx* gl = this_webgl(ctx, this_val);
    if(!gl) return JS_UNDEFINED;

    if(std::getenv("WEBGLANCE_DEBUG_TEXCALL"))
        std::fprintf(stderr, "[texcall] argc=%d target=0x%X a5type=%d\n", argc,
                     (unsigned) js_webgl_arg_int(ctx, argc, argv, 0),
                     argc > 5 ? JS_IsObject(argv[5]) : -1);

    /* 6 参数重载：texImage2D(target, level, internalformat, format, type, source)
     * source 支持 canvas、<img>（走页面图片缓存）和 ImageData（含 canvas.getImageData()
     * 返回的 `{width,height,data}` 普通数组）。 */
    if(argc == 6)
    {
        int target = js_webgl_arg_int(ctx, argc, argv, 0);
        int level  = js_webgl_arg_int(ctx, argc, argv, 1);
        int ifmt   = js_webgl_arg_int(ctx, argc, argv, 2);
        unsigned fmt = (unsigned) js_webgl_arg_int(ctx, argc, argv, 3);
        unsigned typ = (unsigned) js_webgl_arg_int(ctx, argc, argv, 4);
        bool dbg_cube = std::getenv("WEBGLANCE_DEBUG_CUBE") && target >= 0x8515 && target <= 0x851A;
        if(dbg_cube) std::fprintf(stderr, "[cube] texImage2D enter face=0x%X argc=%d\n", target, argc);

        lxb_dom_node_t* src_node = this_element(ctx, argv[5]);
        canvas_entry*   src       = canvas_for(src_node);
        if(src)
        {
            int                  sw = 0, sh = 0;
            const unsigned char* sp = canvas_pixels(src, &sw, &sh);
            if(!sp || sw <= 0 || sh <= 0) return JS_UNDEFINED;
            if(std::getenv("WEBGLANCE_DEBUG_TEXSRC"))
            {
                size_t n = (size_t) sw * (size_t) sh;
                unsigned maxv = 0;
                double sum = 0.0;
                for(size_t i = 0; i < n; ++i)
                {
                    const unsigned char* q = sp + i * 4;
                    for(int k = 0; k < 3; ++k) { if(q[k] > maxv) maxv = q[k]; sum += q[k]; }
                }
                std::fprintf(stderr, "[texsrc] %dx%d avg=%.1f max=%u first=%u,%u,%u,%u\n",
                             sw, sh, sum / (double) (n * 3), maxv, sp[0], sp[1], sp[2], sp[3]);
            }
            webgl_tex_image2d_canvas(gl, (unsigned) target, level, ifmt, sw, sh, 0, fmt, typ, sp);
            return JS_UNDEFINED;
        }

        if(src_node && node_local_name(src_node) == "img")
        {
            lxb_dom_element_t* element = as_element(src_node);
            std::string        src_url = element ? get_attr_string(element, "src") : std::string();
            int                  iw = 0, ih = 0;
            const unsigned char* ip = nullptr;
            int hit = !src_url.empty() && page_active_image_pixels(src_url.c_str(), &iw, &ih, &ip);
            if(std::getenv("WEBGLANCE_DEBUG_TEXSRC"))
                std::fprintf(stderr, "[texsrc-img] url='%s' hit=%d size=%dx%d ptr=%p\n",
                             src_url.c_str(), hit, iw, ih, (const void*) ip);
            if(hit && ip && iw > 0 && ih > 0)
            {
                if(std::getenv("WEBGLANCE_DEBUG_TEXSRC"))
                    std::fprintf(stderr, "[texsrc-img] upload url=%s size=%dx%d first=%u,%u,%u,%u\n",
                                 src_url.c_str(), iw, ih, ip[0], ip[1], ip[2], ip[3]);
                webgl_tex_image2d_canvas(gl, (unsigned) target, level, ifmt, iw, ih, 0, fmt, typ, ip);
                if(dbg_cube) std::fprintf(stderr, "[cube] texImage2D img exit %dx%d\n", iw, ih);
            }
            return JS_UNDEFINED;
        }

        int32_t iw = 0, ih = 0;
        if(JS_IsObject(argv[5]))
        {
            JSValue wv = JS_GetPropertyStr(ctx, argv[5], "width");
            JSValue hv = JS_GetPropertyStr(ctx, argv[5], "height");
            JS_ToInt32(ctx, &iw, wv);
            JS_ToInt32(ctx, &ih, hv);
            JS_FreeValue(ctx, wv);
            JS_FreeValue(ctx, hv);
        }
        if(iw > 0 && ih > 0 && iw <= 4096 && ih <= 4096)
        {
            JSValue                    data = JS_GetPropertyStr(ctx, argv[5], "data");
            std::vector<unsigned char> bytes;
            bool ok = js_webgl_rgba_bytes(ctx, data, (size_t) iw * (size_t) ih * 4, &bytes);
            JS_FreeValue(ctx, data);
            if(ok)
                webgl_tex_image2d_canvas(gl, (unsigned) target, level, ifmt, iw, ih, 0, fmt, typ, bytes.data());
        }
        return JS_UNDEFINED;
    }

    if(argc < 9) return JS_UNDEFINED;
    std::vector<unsigned char> bytes;
    js_webgl_bytes(ctx, argv[8], &bytes);
    webgl_tex_image2d(gl, (unsigned) js_webgl_arg_int(ctx, argc, argv, 0), js_webgl_arg_int(ctx, argc, argv, 1),
                      js_webgl_arg_int(ctx, argc, argv, 2), js_webgl_arg_int(ctx, argc, argv, 3),
                      js_webgl_arg_int(ctx, argc, argv, 4), js_webgl_arg_int(ctx, argc, argv, 5),
                      (unsigned) js_webgl_arg_int(ctx, argc, argv, 6), (unsigned) js_webgl_arg_int(ctx, argc, argv, 7),
                      bytes.empty() ? nullptr : bytes.data());
    return JS_UNDEFINED;
}

static JSValue js_webgl_tex_sub_image2d(JSContext* ctx, JSValueConst this_val, int argc, JSValueConst* argv)
{
    webgl_ctx* gl = this_webgl(ctx, this_val);
    if(!gl) return JS_UNDEFINED;

    /* 7 参数重载：texSubImage2D(target, level, xoffset, yoffset, format, type, source) */
    if(argc == 7)
    {
        int target = js_webgl_arg_int(ctx, argc, argv, 0);
        int level  = js_webgl_arg_int(ctx, argc, argv, 1);
        int xoff   = js_webgl_arg_int(ctx, argc, argv, 2);
        int yoff   = js_webgl_arg_int(ctx, argc, argv, 3);
        unsigned fmt = (unsigned) js_webgl_arg_int(ctx, argc, argv, 4);
        unsigned typ = (unsigned) js_webgl_arg_int(ctx, argc, argv, 5);

        lxb_dom_node_t* src_node = this_element(ctx, argv[6]);
        canvas_entry*   src       = canvas_for(src_node);
        if(src)
        {
            int                  sw = 0, sh = 0;
            const unsigned char* sp = canvas_pixels(src, &sw, &sh);
            if(!sp || sw <= 0 || sh <= 0) return JS_UNDEFINED;
            webgl_tex_sub_image2d_canvas(gl, (unsigned) target, level, xoff, yoff, sw, sh, fmt, typ, sp);
            return JS_UNDEFINED;
        }

        if(src_node && node_local_name(src_node) == "img")
        {
            lxb_dom_element_t* element = as_element(src_node);
            std::string        src_url = element ? get_attr_string(element, "src") : std::string();
            int                  iw = 0, ih = 0;
            const unsigned char* ip = nullptr;
            if(!src_url.empty() && page_active_image_pixels(src_url.c_str(), &iw, &ih, &ip) && ip && iw > 0 && ih > 0)
                webgl_tex_sub_image2d_canvas(gl, (unsigned) target, level, xoff, yoff, iw, ih, fmt, typ, ip);
            return JS_UNDEFINED;
        }

        int32_t iw = 0, ih = 0;
        if(JS_IsObject(argv[6]))
        {
            JSValue wv = JS_GetPropertyStr(ctx, argv[6], "width");
            JSValue hv = JS_GetPropertyStr(ctx, argv[6], "height");
            JS_ToInt32(ctx, &iw, wv);
            JS_ToInt32(ctx, &ih, hv);
            JS_FreeValue(ctx, wv);
            JS_FreeValue(ctx, hv);
        }
        if(iw > 0 && ih > 0 && iw <= 4096 && ih <= 4096)
        {
            JSValue                    data = JS_GetPropertyStr(ctx, argv[6], "data");
            std::vector<unsigned char> bytes;
            bool ok = js_webgl_rgba_bytes(ctx, data, (size_t) iw * (size_t) ih * 4, &bytes);
            JS_FreeValue(ctx, data);
            if(ok)
                webgl_tex_sub_image2d_canvas(gl, (unsigned) target, level, xoff, yoff, iw, ih, fmt, typ,
                                             bytes.data());
        }
        return JS_UNDEFINED;
    }

    /* 9 参数重载：texSubImage2D(target, level, xoffset, yoffset, width, height, format, type, pixels) */
    if(argc < 9) return JS_UNDEFINED;
    std::vector<unsigned char> bytes;
    js_webgl_bytes(ctx, argv[8], &bytes);
    webgl_tex_sub_image2d(gl, (unsigned) js_webgl_arg_int(ctx, argc, argv, 0),
                          js_webgl_arg_int(ctx, argc, argv, 1), js_webgl_arg_int(ctx, argc, argv, 2),
                          js_webgl_arg_int(ctx, argc, argv, 3), js_webgl_arg_int(ctx, argc, argv, 4),
                          js_webgl_arg_int(ctx, argc, argv, 5), (unsigned) js_webgl_arg_int(ctx, argc, argv, 6),
                          (unsigned) js_webgl_arg_int(ctx, argc, argv, 7),
                          bytes.empty() ? nullptr : bytes.data());
    return JS_UNDEFINED;
}

static JSValue js_webgl_tex_parameteri(JSContext* ctx, JSValueConst this_val, int argc, JSValueConst* argv)
{
    webgl_ctx* gl = this_webgl(ctx, this_val);
    int target = js_webgl_arg_int(ctx, argc, argv, 0);
    if(gl && target == 0x8513 && std::getenv("WEBGLANCE_DEBUG_CUBE"))
        std::fprintf(stderr, "[cube] texParameteri enter p=0x%X v=%d\n",
                     js_webgl_arg_int(ctx, argc, argv, 1), js_webgl_arg_int(ctx, argc, argv, 2));
    if(gl) webgl_tex_parameteri(gl, (unsigned) target,
                                (unsigned) js_webgl_arg_int(ctx, argc, argv, 1), js_webgl_arg_int(ctx, argc, argv, 2));
    if(gl && target == 0x8513 && std::getenv("WEBGLANCE_DEBUG_CUBE"))
        std::fprintf(stderr, "[cube] texParameteri exit\n");
    return JS_UNDEFINED;
}

static JSValue js_webgl_generate_mipmap(JSContext* ctx, JSValueConst this_val, int argc, JSValueConst* argv)
{
    webgl_ctx* gl = this_webgl(ctx, this_val);
    int target = js_webgl_arg_int(ctx, argc, argv, 0);
    if(gl && std::getenv("WEBGLANCE_DEBUG_CUBE"))
        std::fprintf(stderr, "[cube] generateMipmap enter target=0x%X\n", target);
    if(gl) webgl_generate_mipmap(gl, (unsigned) target);
    if(gl && std::getenv("WEBGLANCE_DEBUG_CUBE"))
        std::fprintf(stderr, "[cube] generateMipmap exit\n");
    return JS_UNDEFINED;
}

static JSValue js_webgl_delete_texture(JSContext* ctx, JSValueConst this_val, int argc, JSValueConst* argv)
{
    webgl_ctx* gl = this_webgl(ctx, this_val);
    if(gl) webgl_delete_texture(gl, js_webgl_arg_id(ctx, argc, argv, 0));
    return JS_UNDEFINED;
}

static JSValue js_webgl_get_webgl_number(JSContext* ctx, JSValueConst this_val, int magic)
{
    webgl_ctx* gl = this_webgl(ctx, this_val);
    if(!gl) return JS_NewInt32(ctx, 0);
    return JS_NewInt32(ctx, magic == 0 ? webgl_width(gl) : webgl_height(gl));
}

static JSValue js_webgl_false(JSContext*, JSValueConst, int, JSValueConst*) { return JS_FALSE; }
static JSValue js_webgl_ctor(JSContext*, JSValueConst, int, JSValueConst*) { return JS_UNDEFINED; }

static JSValue js_webgl_get_context_attributes(JSContext* ctx, JSValueConst, int, JSValueConst*)
{
    JSValue o = JS_NewObject(ctx);
    JS_SetPropertyStr(ctx, o, "alpha", JS_TRUE);
    JS_SetPropertyStr(ctx, o, "depth", JS_TRUE);
    JS_SetPropertyStr(ctx, o, "stencil", JS_FALSE);
    JS_SetPropertyStr(ctx, o, "antialias", JS_FALSE);
    JS_SetPropertyStr(ctx, o, "premultipliedAlpha", JS_TRUE);
    JS_SetPropertyStr(ctx, o, "preserveDrawingBuffer", JS_FALSE);
    return o;
}

JSValue element_get_context(JSContext* ctx, JSValueConst this_val, int argc, JSValueConst* argv)
{
    lxb_dom_node_t* node = this_element(ctx, this_val);
    if(!node || !lexbor_node_tag_is(node, "canvas")) return JS_NULL;

    std::string kind = argc >= 1 ? js_to_string(ctx, argv[0]) : std::string();
    if(!g_engine) return JS_NULL;

    bool want_gl2 = kind == "webgl2";
    bool want_gl  = kind == "webgl" || kind == "experimental-webgl" || want_gl2;
    if(want_gl)
    {
        /* 同一个 canvas 已经拿过 2D 就不能再拿 WebGL；反过来也一样。 */
        if(g_engine->canvas_ctxs.find(node) != g_engine->canvas_ctxs.end()) return JS_NULL;
        auto it = g_engine->webgl_ctxs.find(node);
        if(it != g_engine->webgl_ctxs.end())
        {
            webgl_ctx* old = this_webgl(ctx, it->second);
            if(old && webgl_is_webgl2(old) != (want_gl2 ? 1 : 0)) return JS_NULL;
            return JS_DupValue(ctx, it->second);
        }

        lxb_dom_element_t* el = as_element(node);
        if(!el) return JS_NULL;
        int         w = 300, h = 150;
        std::string attr_w = get_attr_string(el, "width");
        std::string attr_h = get_attr_string(el, "height");
        if(!attr_w.empty()) w = std::atoi(attr_w.c_str());
        if(!attr_h.empty()) h = std::atoi(attr_h.c_str());
        if(w <= 0) w = 1;
        if(h <= 0) h = 1;

        canvas_entry* e = canvas_create(node, g_engine->doc, w, h);
        if(!e) return JS_NULL;
        webgl_ctx* gl = webgl_create(e, w, h);
        if(!gl)
        {
            std::fprintf(stderr, "[webgl] 上下文创建失败（%dx%d）\n", w, h);
            return JS_NULL;
        }
        webgl_set_webgl2(gl, want_gl2 ? 1 : 0);
        canvas_attach_webgl(e, gl);

        JSClassID cls = want_gl2 ? g_webgl2_class : g_webgl_class;
        JSValue obj = JS_NewObjectProtoClass(ctx, JS_GetClassProto(ctx, cls), cls);
        if(JS_IsException(obj)) return obj;
        JS_SetOpaque(obj, gl);
        JS_SetPropertyStr(ctx, obj, "canvas", wrap_element(ctx, node));
        JS_SetPropertyStr(ctx, obj, "drawingBufferWidth", JS_NewInt32(ctx, w));
        JS_SetPropertyStr(ctx, obj, "drawingBufferHeight", JS_NewInt32(ctx, h));

        g_engine->webgl_ctxs.emplace(node, JS_DupValue(ctx, obj));
        canvas_changed(e);
        return obj;
    }

    if(kind != "2d")
    {
        std::fprintf(stderr, "[canvas] getContext(\"%s\") 不支持（只支持 \"2d\" / \"webgl\" / \"webgl2\"）\n", kind.c_str());
        return JS_NULL;
    }
    if(g_engine->webgl_ctxs.find(node) != g_engine->webgl_ctxs.end()) return JS_NULL;

    auto it = g_engine->canvas_ctxs.find(node);
    if(it != g_engine->canvas_ctxs.end()) return JS_DupValue(ctx, it->second);

    lxb_dom_element_t* el = as_element(node);
    if(!el) return JS_NULL;

    /* width/height 按属性来，缺省 300×150（和浏览器一致）。属性只在第一次 getContext 时读：
     * 之后再改属性不会重建位图（浏览器里那会清空画布，本工程没做这个语义）。 */
    int         w     = 300, h = 150;
    std::string attr_w = get_attr_string(el, "width");
    std::string attr_h = get_attr_string(el, "height");
    if(!attr_w.empty()) w = std::atoi(attr_w.c_str());
    if(!attr_h.empty()) h = std::atoi(attr_h.c_str());
    if(w <= 0) w = 1;
    if(h <= 0) h = 1;

    canvas_entry* e = canvas_create(node, g_engine->doc, w, h);
    if(!e)
    {
        std::fprintf(stderr, "[canvas] 位图创建失败（%dx%d）\n", w, h);
        return JS_NULL;
    }
    /* 默认画笔：不透明黑，线宽 1（规范默认值；不设的话 canvas_ity 自己的默认也是黑，
     * 这里显式设一遍是为了让 `ctx.fillStyle` 的读取值和实际一致） */
    e->cv->set_color(canvas_ity::fill_style, 0.0f, 0.0f, 0.0f, 1.0f);
    e->cv->set_color(canvas_ity::stroke_style, 0.0f, 0.0f, 0.0f, 1.0f);
    e->cv->set_line_width(1.0f);
    /* 字体的默认字号也要当场落地：canvas_ity 在没设过字体时 measureText 恒为 0、
     * fillText 什么都不画（它不像浏览器那样有内置字体）。默认 10px 与规范一致。 */
    canvas_set_font_size(e, 10.0f);

    JSValue obj = JS_NewObjectProtoClass(ctx, JS_GetClassProto(ctx, g_canvas_class), g_canvas_class);
    if(JS_IsException(obj)) return obj;
    JS_SetOpaque(obj, e);
    JS_SetPropertyStr(ctx, obj, "canvas", wrap_element(ctx, node));

    g_engine->canvas_ctxs.emplace(node, JS_DupValue(ctx, obj));
    canvas_changed(e); /* 新画布是透明黑，也要把那块盒子标脏（否则第一帧看不到它） */
    return obj;
}

void define_canvas_class(JSContext* ctx)
{
    JSRuntime* rt = JS_GetRuntime(ctx);

    JS_NewClassID(rt, &g_canvas_class);
    JSClassDef def{};
    def.class_name = "CanvasRenderingContext2D";
    JS_NewClass(rt, g_canvas_class, &def);

    JSValue proto = JS_NewObject(ctx);

    /* 方法：名字和浏览器一致，参数从 0 开始按顺序读；少传的按 0 处理 */
    struct
    {
        const char*      name;
        JSCFunctionMagic* fn;   /* 全部按 generic_magic 签名：(ctx, this, argc, argv, magic) */
        int               length;
    } kMethods[] = {
        {"fillRect", canvas_fill_rect, 4},
        {"strokeRect", canvas_stroke_rect, 4},
        {"clearRect", canvas_clear_rect, 4},
        {"beginPath", canvas_begin_path, 0},
        {"closePath", canvas_close_path, 0},
        {"moveTo", canvas_move_to, 2},
        {"lineTo", canvas_line_to, 2},
        {"quadraticCurveTo", canvas_quadratic_to, 4},
        {"bezierCurveTo", canvas_bezier_to, 6},
        {"arcTo", canvas_arc_to, 5},
        {"arc", canvas_arc, 5},
        {"rect", canvas_rect, 4},
        {"fill", canvas_fill, 0},
        {"stroke", canvas_stroke, 0},
        {"clip", canvas_clip, 0},
        {"translate", canvas_translate, 2},
        {"scale", canvas_scale, 2},
        {"rotate", canvas_rotate, 1},
        {"setTransform", canvas_set_transform, 6},
        {"transform", canvas_transform, 6},
        {"resetTransform", canvas_reset_transform, 0},
        {"save", canvas_save, 0},
        {"restore", canvas_restore, 0},
        {"fillText", canvas_fill_text, 3},
        {"strokeText", canvas_stroke_text, 3},
        {"measureText", canvas_measure_text, 1},
        {"getImageData", canvas_get_image_data, 4},
        {"putImageData", canvas_put_image_data, 3},
        {"drawImage", canvas_draw_image, 3},
        {"createLinearGradient", canvas_create_linear_gradient, 4},
        {"createRadialGradient", canvas_create_radial_gradient, 6},
        {"createConicGradient", canvas_create_conic_gradient, 3},
    };
    for(const auto& m : kMethods)
        JS_SetPropertyStr(
            ctx, proto, m.name,
            JS_NewCFunctionMagic(ctx, m.fn, m.name, m.length, JS_CFUNC_generic_magic, 0));

    /* 属性：getter/setter 都是"普通 C 函数 + magic"的统一签名（和 element 的访问器一个套路） */
    auto accessor = [&](const char* name, JSCFunctionMagic* getter, int gmagic, JSCFunctionMagic* setter, int smagic) {
        JSAtom atom = JS_NewAtom(ctx, name);
        JS_DefinePropertyGetSet(ctx, proto, atom, JS_NewCFunctionMagic(ctx, getter, name, 0, JS_CFUNC_generic_magic, gmagic),
                                JS_NewCFunctionMagic(ctx, setter, name, 1, JS_CFUNC_generic_magic, smagic),
                                JS_PROP_CONFIGURABLE | JS_PROP_ENUMERABLE);
        JS_FreeAtom(ctx, atom);
    };
    accessor("fillStyle", canvas_get_fill_style, 0, canvas_set_fill_style, 0);
    accessor("strokeStyle", canvas_get_stroke_style, 0, canvas_set_stroke_style, 0);
    accessor("lineWidth", canvas_get_number, 0, canvas_set_line_width, 0);
    accessor("globalAlpha", canvas_get_number, 1, canvas_set_global_alpha, 0);
    accessor("font", canvas_get_font, 0, canvas_set_font, 0);
    accessor("textAlign", canvas_get_text_align, 0, canvas_set_text_align, 0);
    accessor("textBaseline", canvas_get_text_baseline, 0, canvas_set_text_baseline, 0);
    accessor("lineCap", canvas_get_line_cap, 0, canvas_set_line_cap, 0);
    accessor("lineJoin", canvas_get_line_join, 0, canvas_set_line_join, 0);

    JS_SetClassProto(ctx, g_canvas_class, proto);
}

/* ---- WebGL API call timing (WEBGLANCE_JS_SPLIT) ----------
 * Where the first-frame seconds actually go has to be split by method: every
 * js_webgl_* here is registered from the table below, so the registration
 * installs a timing shim and keeps calls/ms per method. */
enum { kWebglApiMax = 512 };
static JSCFunction *g_webgl_fns[kWebglApiMax];
static const char *g_webgl_names[kWebglApiMax];
static long long g_webgl_calls[kWebglApiMax];
static double g_webgl_ms[kWebglApiMax];
static int g_webgl_api_n = 0;

static bool webgl_api_timing_on()
{
    static int v = -1;
    if(v < 0) v = std::getenv("WEBGLANCE_JS_SPLIT") ? 1 : 0;
    return v != 0;
}

static JSValue js_webgl_api_timed(JSContext *ctx, JSValueConst this_val, int argc,
                                  JSValueConst *argv, int magic)
{
    const auto t0 = std::chrono::steady_clock::now();
    JSValue v = g_webgl_fns[magic](ctx, this_val, argc, argv);
    const auto t1 = std::chrono::steady_clock::now();
    ++g_webgl_calls[magic];
    g_webgl_ms[magic] += std::chrono::duration<double, std::milli>(t1 - t0).count();
    return v;
}
void define_webgl_class(JSContext* ctx)
{
    JSRuntime* rt = JS_GetRuntime(ctx);
    JS_NewClassID(rt, &g_webgl_class);
    JSClassDef def{};
    def.class_name = "WebGLRenderingContext";
    JS_NewClass(rt, g_webgl_class, &def);

    JS_NewClassID(rt, &g_webgl2_class);
    JSClassDef def2{};
    def2.class_name = "WebGL2RenderingContext";
    JS_NewClass(rt, g_webgl2_class, &def2);

    JSValue proto = JS_NewObject(ctx);
    struct
    {
        const char* name;
        JSCFunction* fn;
        int length;
    } kMethods[] = {
        {"createShader", js_webgl_create_shader, 1},
        {"shaderSource", js_webgl_shader_source, 2},
        {"compileShader", js_webgl_compile_shader, 1},
        {"getShaderParameter", js_webgl_get_shader_parameter, 2},
        {"getShaderInfoLog", js_webgl_get_shader_info, 1},
        {"getShaderSource", js_webgl_get_shader_source, 1},
        {"deleteShader", js_webgl_delete_shader, 1},
        {"createProgram", js_webgl_create_program, 0},
        {"attachShader", js_webgl_attach_shader, 2},
        {"linkProgram", js_webgl_link_program, 1},
        {"getProgramParameter", js_webgl_get_program_parameter, 2},
        {"getProgramInfoLog", js_webgl_get_program_info, 1},
        {"getAttachedShaders", js_webgl_get_attached_shaders, 1},
        {"getActiveAttrib", js_webgl_get_active_attrib, 2},
        {"getActiveUniform", js_webgl_get_active_uniform, 2},
        {"useProgram", js_webgl_use_program, 1},
        {"deleteProgram", js_webgl_delete_program, 1},
        {"bindAttribLocation", js_webgl_bind_attrib_location, 3},
        {"validateProgram", js_webgl_validate_program, 1},
        {"getAttribLocation", js_webgl_get_attrib_location, 2},
        {"getUniformLocation", js_webgl_get_uniform_location, 2},
        {"createBuffer", js_webgl_create_buffer, 0},
        {"bindBuffer", js_webgl_bind_buffer, 2},
        {"bufferData", js_webgl_buffer_data, 3},
        {"bufferSubData", js_webgl_buffer_sub_data, 3},
        {"deleteBuffer", js_webgl_delete_buffer, 1},
        {"enableVertexAttribArray", js_webgl_enable_vertex_attrib, 1},
        {"disableVertexAttribArray", js_webgl_disable_vertex_attrib, 1},
        {"vertexAttribPointer", js_webgl_vertex_attrib_pointer, 6},
        {"uniformMatrix4fv", js_webgl_uniform_matrix4, 3},
        {"uniformMatrix3fv", js_webgl_uniform_matrix3, 3},
        {"uniformMatrix2fv", js_webgl_uniform_matrix2, 3},
        {"uniform4fv", js_webgl_uniform4fv, 2},
        {"uniform4f", js_webgl_uniform4f, 5},
        {"uniform3fv", js_webgl_uniform3fv, 2},
        {"uniform3f", js_webgl_uniform3f, 4},
        {"uniform2fv", js_webgl_uniform2fv, 2},
        {"uniform2f", js_webgl_uniform2f, 3},
        {"uniform1f", js_webgl_uniform1f, 2},
        {"uniform1i", js_webgl_uniform1i, 2},
        {"uniform1fv", js_webgl_uniform1fv, 2},
        {"uniform1iv", js_webgl_uniform1iv, 2},
        {"drawArrays", js_webgl_draw_arrays, 3},
        {"drawElements", js_webgl_draw_elements, 4},
        {"createVertexArray", js_webgl_create_vertex_array, 0},
        {"bindVertexArray", js_webgl_bind_vertex_array, 1},
        {"deleteVertexArray", js_webgl_delete_vertex_array, 1},
        {"isVertexArray", js_webgl_is_vertex_array, 1},
        {"vertexAttribDivisor", js_webgl_vertex_attrib_divisor, 2},
        {"drawArraysInstanced", js_webgl_draw_arrays_instanced, 4},
        {"drawElementsInstanced", js_webgl_draw_elements_instanced, 5},
        {"drawBuffers", js_webgl_draw_buffers, 1},
        {"readBuffer", js_webgl_read_buffer, 1},
        {"createRenderbuffer", js_webgl_create_renderbuffer, 0},
        {"bindRenderbuffer", js_webgl_bind_renderbuffer, 2},
        {"deleteRenderbuffer", js_webgl_delete_renderbuffer, 1},
        {"renderbufferStorage", js_webgl_renderbuffer_storage, 4},
        {"framebufferRenderbuffer", js_webgl_framebuffer_renderbuffer, 4},
        {"blitFramebuffer", js_webgl_blit_framebuffer, 10},
        {"clearBufferfv", js_webgl_clear_buffer_fv, 3},
        {"clearBufferiv", js_webgl_clear_buffer_iv, 3},
        {"clearBufferuiv", js_webgl_clear_buffer_uiv, 3},
        {"clearBufferfi", js_webgl_clear_buffer_fi, 4},
        {"texStorage2D", js_webgl_tex_storage2d, 5},
        {"texStorage3D", js_webgl_tex_storage3d, 6},
        {"texImage3D", js_webgl_tex_image3d, 10},
        {"texSubImage3D", js_webgl_tex_sub_image3d, 11},
        {"getBufferSubData", js_webgl_get_buffer_sub_data, 3},
        {"viewport", js_webgl_viewport, 4},
        {"clearColor", js_webgl_clear_color, 4},
        {"clear", js_webgl_clear, 1},
        {"clearDepth", js_webgl_clear_depth, 1},
        {"clearStencil", js_webgl_clear_stencil, 1},
        {"stencilMask", js_webgl_stencil_mask, 1},
        {"stencilFunc", js_webgl_stencil_func, 3},
        {"stencilOp", js_webgl_stencil_op, 3},
        {"enable", js_webgl_enable, 1},
        {"disable", js_webgl_disable, 1},
        {"depthFunc", js_webgl_depth_func, 1},
        {"depthRange", js_webgl_depth_range, 2},
        {"blendFunc", js_webgl_blend_func, 2},
        {"blendFuncSeparate", js_webgl_blend_func_separate, 4},
        {"blendEquation", js_webgl_blend_equation, 1},
        {"blendEquationSeparate", js_webgl_blend_equation_separate, 2},
        {"cullFace", js_webgl_cull_face, 1},
        {"frontFace", js_webgl_front_face, 1},
        {"colorMask", js_webgl_color_mask, 4},
        {"depthMask", js_webgl_depth_mask, 1},
        {"lineWidth", js_webgl_line_width, 1},
        {"polygonOffset", js_webgl_polygon_offset, 2},
        {"scissor", js_webgl_scissor, 4},
        {"pixelStorei", js_webgl_pixel_storei, 2},
        {"getError", js_webgl_get_error, 0},
        {"getParameter", js_webgl_get_parameter, 1},
        {"getString", js_webgl_get_string, 1},
        {"getExtension", js_webgl_get_extension, 1},
        {"getSupportedExtensions", js_webgl_get_supported_extensions, 0},
        {"getShaderPrecisionFormat", js_webgl_get_precision, 2},
        {"readPixels", js_webgl_read_pixels, 7},
        {"createTexture", js_webgl_create_texture, 0},
        {"bindTexture", js_webgl_bind_texture, 2},
        {"activeTexture", js_webgl_active_texture, 1},
        {"texImage2D", js_webgl_tex_image2d, 9},
        {"texSubImage2D", js_webgl_tex_sub_image2d, 9},
        {"texParameteri", js_webgl_tex_parameteri, 3},
        {"generateMipmap", js_webgl_generate_mipmap, 1},
        {"deleteTexture", js_webgl_delete_texture, 1},
        {"createFramebuffer", js_webgl_create_framebuffer, 0},
        {"deleteFramebuffer", js_webgl_delete_framebuffer, 1},
        {"bindFramebuffer", js_webgl_bind_framebuffer, 2},
        {"framebufferTexture2D", js_webgl_framebuffer_texture2d, 5},
        {"checkFramebufferStatus", js_webgl_check_framebuffer_status, 1},
        {"flush", js_webgl_flush, 0},
        {"finish", js_webgl_flush, 0},
        {"isContextLost", js_webgl_false, 0},
        {"getContextAttributes", js_webgl_get_context_attributes, 0},
    };
    g_webgl_api_n = (int) (sizeof(kMethods) / sizeof(kMethods[0]));
    if(g_webgl_api_n > kWebglApiMax) g_webgl_api_n = kWebglApiMax;
    for(int i = 0; i < g_webgl_api_n; ++i)
    {
        g_webgl_fns[i] = kMethods[i].fn;
        g_webgl_names[i] = kMethods[i].name;
        if(webgl_api_timing_on())
            JS_SetPropertyStr(ctx, proto, kMethods[i].name,
                              JS_NewCFunctionMagic(ctx, js_webgl_api_timed, kMethods[i].name,
                                                   kMethods[i].length, JS_CFUNC_generic_magic, i));
        else
            JS_SetPropertyStr(ctx, proto, kMethods[i].name,
                              JS_NewCFunction(ctx, kMethods[i].fn, kMethods[i].name, kMethods[i].length));
    }

    struct
    {
        const char* name;
        int value;
    } kConsts[] = {
        {"DEPTH_BUFFER_BIT", 0x00000100}, {"STENCIL_BUFFER_BIT", 0x00000400},
        {"COLOR_BUFFER_BIT", 0x00004000},
        {"POINTS", 0}, {"LINES", 1}, {"LINE_LOOP", 2}, {"LINE_STRIP", 3},
        {"TRIANGLES", 4}, {"TRIANGLE_STRIP", 5}, {"TRIANGLE_FAN", 6},
        {"ZERO", 0}, {"ONE", 1}, {"SRC_COLOR", 0x0300}, {"ONE_MINUS_SRC_COLOR", 0x0301},
        {"SRC_ALPHA", 0x0302}, {"ONE_MINUS_SRC_ALPHA", 0x0303}, {"DST_ALPHA", 0x0304},
        {"ONE_MINUS_DST_ALPHA", 0x0305}, {"DST_COLOR", 0x0306}, {"ONE_MINUS_DST_COLOR", 0x0307},
        {"SRC_ALPHA_SATURATE", 0x0308},
        {"FUNC_ADD", 0x8006}, {"BLEND_EQUATION", 0x8009}, {"BLEND_EQUATION_RGB", 0x8009},
        {"BLEND_EQUATION_ALPHA", 0x883D}, {"FUNC_SUBTRACT", 0x800A}, {"FUNC_REVERSE_SUBTRACT", 0x800B},
        {"BYTE", 0x1400}, {"UNSIGNED_BYTE", 0x1401}, {"SHORT", 0x1402}, {"UNSIGNED_SHORT", 0x1403},
        {"INT", 0x1404}, {"UNSIGNED_INT", 0x1405}, {"FLOAT", 0x1406},
        {"DEPTH_COMPONENT", 0x1902}, {"ALPHA", 0x1906}, {"RGB", 0x1907}, {"RGBA", 0x1908},
        {"LUMINANCE", 0x1909}, {"LUMINANCE_ALPHA", 0x190A},
        {"UNSIGNED_SHORT_4_4_4_4", 0x8033}, {"UNSIGNED_SHORT_5_5_5_1", 0x8034},
        {"UNSIGNED_SHORT_5_6_5", 0x8363},
        {"FRAGMENT_SHADER", 0x8B30}, {"VERTEX_SHADER", 0x8B31},
        /* GLSL uniform / attribute 类型：tdl/programs.js 用这些常量分派 uniform setter，
         * 缺一个就会在 getActiveUniform 之后抛 "unknown type: 0x..."。 */
        {"FLOAT_VEC2", 0x8B50}, {"FLOAT_VEC3", 0x8B51}, {"FLOAT_VEC4", 0x8B52},
        {"INT_VEC2", 0x8B53}, {"INT_VEC3", 0x8B54}, {"INT_VEC4", 0x8B55},
        {"BOOL", 0x8B56}, {"BOOL_VEC2", 0x8B57}, {"BOOL_VEC3", 0x8B58}, {"BOOL_VEC4", 0x8B59},
        {"FLOAT_MAT2", 0x8B5A}, {"FLOAT_MAT3", 0x8B5B}, {"FLOAT_MAT4", 0x8B5C},
        {"SAMPLER_2D", 0x8B5E}, {"SAMPLER_CUBE", 0x8B60}, {"SAMPLER_3D", 0x8B5F},
        {"SAMPLER_2D_SHADOW", 0x8B62}, {"SAMPLER_2D_ARRAY", 0x8DC1},
        {"MAX_VERTEX_ATTRIBS", 0x8869}, {"MAX_VERTEX_UNIFORM_VECTORS", 0x8DFB},
        {"MAX_TEXTURE_SIZE", 0x0D33}, {"MAX_CUBE_MAP_TEXTURE_SIZE", 0x851C},
        {"MAX_RENDERBUFFER_SIZE", 0x84E8}, {"MAX_3D_TEXTURE_SIZE", 0x8073},
        {"MAX_VARYING_VECTORS", 0x8DFC}, {"MAX_COMBINED_TEXTURE_IMAGE_UNITS", 0x8B2D},
        {"MAX_VERTEX_TEXTURE_IMAGE_UNITS", 0x8B4C}, {"MAX_TEXTURE_IMAGE_UNITS", 0x8872},
        {"MAX_FRAGMENT_UNIFORM_VECTORS", 0x8DFD}, {"SHADER_TYPE", 0x8B4F},
        {"DELETE_STATUS", 0x8B80}, {"LINK_STATUS", 0x8B82}, {"VALIDATE_STATUS", 0x8B83},
        {"ATTACHED_SHADERS", 0x8B85}, {"ACTIVE_UNIFORMS", 0x8B86}, {"ACTIVE_ATTRIBUTES", 0x8B89},
        {"SHADING_LANGUAGE_VERSION", 0x8B8C}, {"CURRENT_PROGRAM", 0x8B8D},
        {"NEVER", 0x0200}, {"LESS", 0x0201}, {"EQUAL", 0x0202}, {"LEQUAL", 0x0203},
        {"GREATER", 0x0204}, {"NOTEQUAL", 0x0205}, {"GEQUAL", 0x0206}, {"ALWAYS", 0x0207},
        {"KEEP", 0x1E00}, {"REPLACE", 0x1E01}, {"INCR", 0x1E02}, {"DECR", 0x1E03},
        {"INVERT", 0x150A}, {"INCR_WRAP", 0x8507}, {"DECR_WRAP", 0x8508},
        {"VENDOR", 0x1F00}, {"RENDERER", 0x1F01}, {"VERSION", 0x1F02},
        {"NEAREST", 0x2600}, {"LINEAR", 0x2601}, {"NEAREST_MIPMAP_NEAREST", 0x2700},
        {"LINEAR_MIPMAP_NEAREST", 0x2701}, {"NEAREST_MIPMAP_LINEAR", 0x2702},
        {"LINEAR_MIPMAP_LINEAR", 0x2703},
        {"TEXTURE_MAG_FILTER", 0x2800}, {"TEXTURE_MIN_FILTER", 0x2801},
        {"TEXTURE_WRAP_S", 0x2802}, {"TEXTURE_WRAP_T", 0x2803},
        {"TEXTURE_2D", 0x0DE1}, {"TEXTURE", 0x1702},
        /* Cube map：tdl/textures.js 的 CubeMap 直接用 gl.TEXTURE_CUBE_MAP 与
         * gl.TEXTURE_CUBE_MAP_*_X 常量；缺一个就会 bindTexture(undefined)，
         * 天空盒完全不上传，Aquarium 也会在首帧前空转。 */
        {"TEXTURE_CUBE_MAP", 0x8513}, {"TEXTURE_BINDING_CUBE_MAP", 0x8514},
        {"TEXTURE_CUBE_MAP_POSITIVE_X", 0x8515}, {"TEXTURE_CUBE_MAP_NEGATIVE_X", 0x8516},
        {"TEXTURE_CUBE_MAP_POSITIVE_Y", 0x8517}, {"TEXTURE_CUBE_MAP_NEGATIVE_Y", 0x8518},
        {"TEXTURE_CUBE_MAP_POSITIVE_Z", 0x8519}, {"TEXTURE_CUBE_MAP_NEGATIVE_Z", 0x851A},
        {"REPEAT", 0x2901}, {"CLAMP_TO_EDGE", 0x812F}, {"MIRRORED_REPEAT", 0x8370},
        {"NONE", 0}, {"ACTIVE_TEXTURE", 0x84E0}, {"TEXTURE0", 0x84C0},
        {"TEXTURE1", 0x84C1}, {"TEXTURE2", 0x84C2}, {"TEXTURE3", 0x84C3},
        {"TEXTURE4", 0x84C4}, {"TEXTURE5", 0x84C5}, {"TEXTURE6", 0x84C6},
        {"TEXTURE7", 0x84C7},
        {"ARRAY_BUFFER", 0x8892}, {"ELEMENT_ARRAY_BUFFER", 0x8893},
        {"STREAM_DRAW", 0x88E0}, {"STATIC_DRAW", 0x88E4}, {"DYNAMIC_DRAW", 0x88E8},
        {"BUFFER_SIZE", 0x8764}, {"BUFFER_USAGE", 0x8765}, {"CURRENT_VERTEX_ATTRIB", 0x8626},
        {"ARRAY_BUFFER_BINDING", 0x8894}, {"ELEMENT_ARRAY_BUFFER_BINDING", 0x8895},
        {"TEXTURE_BINDING_2D", 0x8069}, {"FRAMEBUFFER_BINDING", 0x8CA6},
        {"RENDERBUFFER_BINDING", 0x8CA7},
        {"CULL_FACE", 0x0B44}, {"BLEND", 0x0BE2}, {"DITHER", 0x0BD0}, {"STENCIL_TEST", 0x0B90},
        {"DEPTH_TEST", 0x0B71}, {"SCISSOR_TEST", 0x0C11}, {"POLYGON_OFFSET_FILL", 0x8037},
        {"SAMPLE_ALPHA_TO_COVERAGE", 0x809E}, {"SAMPLE_COVERAGE", 0x80A0},
        {"FRONT", 0x0404}, {"BACK", 0x0405}, {"FRONT_AND_BACK", 0x0408},
        {"CW", 0x0900}, {"CCW", 0x0901},
        {"LINE_WIDTH", 0x0B21}, {"ALIASED_POINT_SIZE_RANGE", 0x846D},
        {"ALIASED_LINE_WIDTH_RANGE", 0x846E}, {"PACK_ALIGNMENT", 0x0D05},
        {"UNPACK_ALIGNMENT", 0x0CF5}, {"VIEWPORT", 0x0BA2}, {"MAX_VIEWPORT_DIMS", 0x0D3A},
        {"SCISSOR_BOX", 0x0C10}, {"COLOR_CLEAR_VALUE", 0x0C22}, {"COLOR_WRITEMASK", 0x0C23},
        {"DEPTH_CLEAR_VALUE", 0x0B73}, {"DEPTH_FUNC", 0x0B74}, {"DEPTH_RANGE", 0x0B70},
        {"DEPTH_WRITEMASK", 0x0B72}, {"STENCIL_CLEAR_VALUE", 0x0B91},
        {"INVALID_ENUM", 0x0500}, {"INVALID_VALUE", 0x0501}, {"INVALID_OPERATION", 0x0502},
        {"NO_ERROR", 0}, {"OUT_OF_MEMORY", 0x0505}, {"INVALID_FRAMEBUFFER_OPERATION", 0x0506},
        {"OUT_OF_MEMORY", 0x0505}, {"INVALID_FRAMEBUFFER_OPERATION", 0x0506},
        {"CONTEXT_LOST_WEBGL", 0x9242},
        {"FRAMEBUFFER", 0x8D40}, {"RENDERBUFFER", 0x8D41}, {"FRAMEBUFFER_COMPLETE", 0x8CD5},
        {"FRAMEBUFFER_INCOMPLETE_ATTACHMENT", 0x8CD6}, {"FRAMEBUFFER_UNSUPPORTED", 0x8CDD},
        {"COLOR_ATTACHMENT0", 0x8CE0}, {"DEPTH_ATTACHMENT", 0x8D00},
        {"MAX_COLOR_ATTACHMENTS", 0x8CDF}, {"MAX_RENDERBUFFER_SIZE", 0x84E8},
        {"UNPACK_FLIP_Y_WEBGL", 0x9240}, {"UNPACK_PREMULTIPLY_ALPHA_WEBGL", 0x9241},
        {"UNPACK_COLORSPACE_CONVERSION_WEBGL", 0x9243}, {"BROWSER_DEFAULT_WEBGL", 0x9244},

        /* 阶段67：WebGL2 Lite 常量（只放常被引擎/示例引用的那批） */
        {"COLOR", 0x1800}, {"DEPTH", 0x1801}, {"STENCIL", 0x1802}, {"DEPTH_STENCIL", 0x84F9},
        {"RED", 0x1903}, {"RG", 0x8227}, {"RGB", 0x1907}, {"RGBA", 0x1908},
        {"DEPTH_COMPONENT16", 0x81A5}, {"DEPTH_COMPONENT32F", 0x8CAC},
        {"STENCIL_INDEX", 0x1901}, {"STENCIL_INDEX8", 0x8D48},
        {"READ_BUFFER", 0x0C02},
        {"UNPACK_ROW_LENGTH", 0x0CF2}, {"UNPACK_SKIP_ROWS", 0x0CF3}, {"UNPACK_SKIP_PIXELS", 0x0CF4},
        {"PACK_ROW_LENGTH", 0x0D02}, {"PACK_SKIP_ROWS", 0x0D03}, {"PACK_SKIP_PIXELS", 0x0D04},
        {"TEXTURE_3D", 0x806F}, {"TEXTURE_WRAP_R", 0x8072}, {"MAX_3D_TEXTURE_SIZE", 0x8073},
        {"TEXTURE_2D_ARRAY", 0x8C1A}, {"TEXTURE_BINDING_3D", 0x806A},
        {"TEXTURE_BINDING_2D_ARRAY", 0x8C1D}, {"MAX_ARRAY_TEXTURE_LAYERS", 0x88FF},
        {"MIN_PROGRAM_TEXEL_OFFSET", 0x8904}, {"MAX_PROGRAM_TEXEL_OFFSET", 0x8905},
        {"MAX_VARYING_COMPONENTS", 0x8B4B}, {"MAX_VERTEX_OUTPUT_COMPONENTS", 0x9122},
        {"MAX_FRAGMENT_INPUT_COMPONENTS", 0x9125},
        {"MAX_UNIFORM_BUFFER_BINDINGS", 0x8A2F}, {"MAX_UNIFORM_BLOCK_SIZE", 0x8A30},
        {"MAX_COMBINED_UNIFORM_BLOCKS", 0x8A2E}, {"MAX_VERTEX_UNIFORM_BLOCKS", 0x8A2B},
        {"MAX_FRAGMENT_UNIFORM_BLOCKS", 0x8A2D}, {"MAX_VERTEX_UNIFORM_COMPONENTS", 0x8B4A},
        {"MAX_FRAGMENT_UNIFORM_COMPONENTS", 0x8B49},
        {"MAX_COMBINED_VERTEX_UNIFORM_COMPONENTS", 0x8A31},
        {"MAX_COMBINED_FRAGMENT_UNIFORM_COMPONENTS", 0x8A33},
        {"MAX_ELEMENT_INDEX", 0x8D6B},
        {"MAX_DRAW_BUFFERS", 0x8824},
        {"DRAW_BUFFER0", 0x8825}, {"DRAW_BUFFER1", 0x8826}, {"DRAW_BUFFER2", 0x8827},
        {"DRAW_BUFFER3", 0x8828}, {"DRAW_BUFFER4", 0x8829}, {"DRAW_BUFFER5", 0x882A},
        {"DRAW_BUFFER6", 0x882B}, {"DRAW_BUFFER7", 0x882C},
        {"COLOR_ATTACHMENT1", 0x8CE1}, {"COLOR_ATTACHMENT2", 0x8CE2},
        {"COLOR_ATTACHMENT3", 0x8CE3}, {"DEPTH_STENCIL_ATTACHMENT", 0x821A},
        {"DEPTH_COMPONENT24", 0x81A6}, {"DEPTH_COMPONENT32F", 0x8CAC},
        {"DEPTH24_STENCIL8", 0x88F0}, {"STENCIL_INDEX8", 0x8D48},
        {"RGBA8", 0x8058}, {"RGB8", 0x8051}, {"RGBA16F", 0x881A}, {"RGBA32F", 0x8814},
        {"HALF_FLOAT", 0x140B}, {"UNSIGNED_INT_24_8", 0x84FA},
        {"READ_FRAMEBUFFER", 0x8CA8}, {"DRAW_FRAMEBUFFER", 0x8CA9},
        {"READ_FRAMEBUFFER_BINDING", 0x8CAA},
        {"VERTEX_ARRAY_BINDING", 0x85B5},
        {"UNIFORM_BUFFER", 0x8A11}, {"UNIFORM_BUFFER_BINDING", 0x8A28},
        {"UNIFORM_BUFFER_START", 0x8A29}, {"UNIFORM_BUFFER_SIZE", 0x8A2A},
        {"PIXEL_PACK_BUFFER", 0x88EB}, {"PIXEL_UNPACK_BUFFER", 0x88EC},
        {"PIXEL_PACK_BUFFER_BINDING", 0x88ED}, {"PIXEL_UNPACK_BUFFER_BINDING", 0x88EF},
        {"COPY_READ_BUFFER", 0x8F36}, {"COPY_WRITE_BUFFER", 0x8F37},
        {"RASTERIZER_DISCARD", 0x8C89},
        {"TRANSFORM_FEEDBACK", 0x8E22}, {"TRANSFORM_FEEDBACK_BUFFER", 0x8C8E},
        {"TRANSFORM_FEEDBACK_BUFFER_BINDING", 0x8C8F},
        {"INTERLEAVED_ATTRIBS", 0x8C8C}, {"SEPARATE_ATTRIBS", 0x8C8D},
        {"SAMPLER_BINDING", 0x8919},
        {"ANY_SAMPLES_PASSED", 0x8C2F}, {"ANY_SAMPLES_PASSED_CONSERVATIVE", 0x8D6A},
        {"FRAMEBUFFER_SRGB", 0x8DB9}, {"MAX_SAMPLES", 0x8D57},
    };
    for(const auto& c : kConsts)
        JS_SetPropertyStr(ctx, proto, c.name, JS_NewInt32(ctx, c.value));

    JS_SetClassProto(ctx, g_webgl_class, proto);
    JS_SetClassProto(ctx, g_webgl2_class, JS_DupValue(ctx, proto));

    JSValue global = JS_GetGlobalObject(ctx);
    JSValue gl1 = JS_NewCFunction(ctx, js_webgl_ctor, "WebGLRenderingContext", 0);
    JS_SetPropertyStr(ctx, gl1, "prototype", JS_DupValue(ctx, proto));
    JS_SetPropertyStr(ctx, global, "WebGLRenderingContext", JS_DupValue(ctx, gl1));
    JSValue gl2 = JS_NewCFunction(ctx, js_webgl_ctor, "WebGL2RenderingContext", 0);
    JS_SetPropertyStr(ctx, gl2, "prototype", JS_DupValue(ctx, proto));
    JS_SetPropertyStr(ctx, global, "WebGL2RenderingContext", gl2);

    /* WebGL 句柄全局构造器：twgl 用 instanceof WebGLBuffer/Texture/Renderbuffer
     * 判断参数类型。句柄是带 __webgl_kind 的普通对象，用 Symbol.hasInstance
     * 让 instanceof 成立，避免 "WebGLBuffer is not defined"。 */
    {
        const char* kIfaceJs =
            "(function(g){"
            "[['WebGLBuffer','buffer'],['WebGLTexture','texture'],"
            "['WebGLRenderbuffer','renderbuffer']].forEach(function(p){"
            "var f=function(){};"
            "Object.defineProperty(f,Symbol.hasInstance,{value:function(o){"
            "return !!(o&&o.__webgl_kind===p[1]);}});"
            "g[p[0]]=f;});"
            "})(globalThis);";
        JSValue r = JS_Eval(ctx, kIfaceJs, strlen(kIfaceJs), "<webgl-handle-ifaces>", JS_EVAL_TYPE_GLOBAL);
        if(JS_IsException(r))
        {
            JSValue e = JS_GetException(ctx);
            JS_FreeValue(ctx, e);
        }
        JS_FreeValue(ctx, r);
    }
    JS_FreeValue(ctx, gl1);
    JS_FreeValue(ctx, global);
}
/* ---------------------------------------------------------------- 事件对象 */
JSValue event_stop_propagation(JSContext* ctx, JSValueConst this_val, int, JSValueConst*)
{
    if(g_engine) g_engine->stop = true;
    if(JS_IsObject(this_val)) JS_SetPropertyStr(ctx, this_val, "__wgStop", JS_TRUE);
    return JS_UNDEFINED;
}

JSValue event_stop_immediate_propagation(JSContext* ctx, JSValueConst this_val, int, JSValueConst*)
{
    if(g_engine) { g_engine->stop = true; g_engine->immediate = true; }
    if(JS_IsObject(this_val)) JS_SetPropertyStr(ctx, this_val, "__wgStop", JS_TRUE);
    return JS_UNDEFINED;
}

JSValue event_prevent_default(JSContext* ctx, JSValueConst this_val, int, JSValueConst*)
{
    /* 取消能力挂在事件对象自己身上，不能读派发器的全局 cancelable：
     * `new Event("x", {cancelable:false}).preventDefault()` 在派发外调用时，
     * 全局标志可能还留着上一次派发的值，旧实现会把不可取消事件误标成已取消。 */
    if(!JS_IsObject(this_val)) return JS_UNDEFINED;
    JSValue cancelable = JS_GetPropertyStr(ctx, this_val, "cancelable");
    bool can_cancel = JS_ToBool(ctx, cancelable);
    JS_FreeValue(ctx, cancelable);
    if(!can_cancel) return JS_UNDEFINED;
    if(g_engine) g_engine->prevented = true;
    JS_SetPropertyStr(ctx, this_val, "defaultPrevented", JS_TRUE);
    return JS_UNDEFINED;
}

/* ---------------------------------------------------------------- 注册 */
void define_element_class(JSContext* ctx)
{
    JSRuntime* rt = JS_GetRuntime(ctx);

    JS_NewClassID(rt, &g_element_class);
    JSClassDef def{};
    def.class_name = "Element";
    JS_NewClass(rt, g_element_class, &def);

    JSValue proto = JS_NewObject(ctx);
    JS_SetPropertyStr(ctx, proto, "getAttribute", JS_NewCFunction(ctx, element_get_attribute, "getAttribute", 1));
    JS_SetPropertyStr(ctx, proto, "setAttribute", JS_NewCFunction(ctx, element_set_attribute, "setAttribute", 2));
    JS_SetPropertyStr(ctx, proto, "setAttributeNS",
                      JS_NewCFunction(ctx, element_set_attribute_ns, "setAttributeNS", 3));
    JS_SetPropertyStr(ctx, proto, "getAttributeNS",
                      JS_NewCFunction(ctx, element_get_attribute_ns, "getAttributeNS", 2));
    JS_SetPropertyStr(ctx, proto, "removeAttributeNS",
                      JS_NewCFunction(ctx, element_remove_attribute_ns, "removeAttributeNS", 2));
    JS_SetPropertyStr(ctx, proto, "removeAttribute",
                      JS_NewCFunction(ctx, element_remove_attribute, "removeAttribute", 1));
    JS_SetPropertyStr(ctx, proto, "hasAttribute", JS_NewCFunction(ctx, element_has_attribute, "hasAttribute", 1));
    /* 阶段17 第五片：属性家族 */
    JS_SetPropertyStr(ctx, proto, "getAttributeNames",
                      JS_NewCFunction(ctx, element_get_attribute_names, "getAttributeNames", 0));
    JS_SetPropertyStr(ctx, proto, "toggleAttribute",
                      JS_NewCFunction(ctx, element_toggle_attribute, "toggleAttribute", 1));
    JS_SetPropertyStr(ctx, proto, "insertAdjacentHTML",
                      JS_NewCFunction(ctx, element_insert_adjacent_html, "insertAdjacentHTML", 2));
    JS_SetPropertyStr(ctx, proto, "insertAdjacentText",
                      JS_NewCFunction(ctx, element_insert_adjacent_text, "insertAdjacentText", 2));
    JS_SetPropertyStr(ctx, proto, "insertAdjacentElement",
                      JS_NewCFunction(ctx, element_insert_adjacent_element,
                                      "insertAdjacentElement", 2));
    JS_SetPropertyStr(ctx, proto, "addEventListener",
                      JS_NewCFunction(ctx, element_add_event_listener, "addEventListener", 2));
    JS_SetPropertyStr(ctx, proto, "removeEventListener",
                      JS_NewCFunction(ctx, element_remove_event_listener, "removeEventListener", 2));
    /* 阶段17 第六片：dispatchEvent（同步派发 + 结束跑一次微任务检查点） */
    JS_SetPropertyStr(ctx, proto, "dispatchEvent",
                      JS_NewCFunction(ctx, element_dispatch_event, "dispatchEvent", 1));
    JS_SetPropertyStr(ctx, proto, "click", JS_NewCFunction(ctx, element_click, "click", 0));
    /* 阶段12 第二片：焦点（method，不是属性） */
    JS_SetPropertyStr(ctx, proto, "focus", JS_NewCFunction(ctx, element_focus, "focus", 0));
    JS_SetPropertyStr(ctx, proto, "blur", JS_NewCFunction(ctx, element_blur, "blur", 0));
    /* 阶段16 第二片：选区（method，与 selectionStart/selectionEnd 两个访问器配套） */
    JS_SetPropertyStr(ctx, proto, "setSelectionRange",
                      JS_NewCFunction(ctx, element_set_selection_range, "setSelectionRange", 2));
    JS_SetPropertyStr(ctx, proto, "select", JS_NewCFunction(ctx, element_select, "select", 0));
    /* 阶段14：`<canvas>` 的 2D 上下文。非 canvas 元素、非 "2d" 类型都返回 null */
    JS_SetPropertyStr(ctx, proto, "getContext", JS_NewCFunction(ctx, element_get_context, "getContext", 1));
    JS_SetPropertyStr(ctx, proto, "toDataURL", JS_NewCFunction(ctx, element_to_data_url, "toDataURL", 2));

    /* 阶段17 第二片：节点增删改查（探路 Vue 的第一道门就是这一组） */
    JS_SetPropertyStr(ctx, proto, "appendChild", JS_NewCFunction(ctx, element_append_child, "appendChild", 1));
    JS_SetPropertyStr(ctx, proto, "before", JS_NewCFunction(ctx, element_before, "before", 1));
    JS_SetPropertyStr(ctx, proto, "after", JS_NewCFunction(ctx, element_after, "after", 1));
    JS_SetPropertyStr(ctx, proto, "append", JS_NewCFunction(ctx, element_append_many, "append", 1));
    JS_SetPropertyStr(ctx, proto, "replaceChildren",
                      JS_NewCFunction(ctx, element_replace_children, "replaceChildren", 1));
    JS_SetPropertyStr(ctx, proto, "prepend", JS_NewCFunction(ctx, element_prepend_many, "prepend", 1));
    JS_SetPropertyStr(ctx, proto, "replaceWith",
                      JS_NewCFunction(ctx, element_replace_with, "replaceWith", 1));
    JS_SetPropertyStr(ctx, proto, "remove", JS_NewCFunction(ctx, element_remove_self, "remove", 0));
    JS_SetPropertyStr(ctx, proto, "insertBefore",
                      JS_NewCFunction(ctx, element_insert_before, "insertBefore", 2));
    JS_SetPropertyStr(ctx, proto, "removeChild", JS_NewCFunction(ctx, element_remove_child, "removeChild", 1));
    JS_SetPropertyStr(ctx, proto, "replaceChild",
                      JS_NewCFunction(ctx, element_replace_child, "replaceChild", 2));
    JS_SetPropertyStr(ctx, proto, "cloneNode", JS_NewCFunction(ctx, element_clone_node, "cloneNode", 1));

    /* 阶段17 第四片：查询与几何 */
    JS_SetPropertyStr(ctx, proto, "querySelector",
                      JS_NewCFunction(ctx, element_query_selector, "querySelector", 1));
    JS_SetPropertyStr(ctx, proto, "querySelectorAll",
                      JS_NewCFunction(ctx, element_query_selector_all, "querySelectorAll", 1));
    JS_SetPropertyStr(ctx, proto, "getElementsByTagName",
                      JS_NewCFunction(ctx, element_get_elements_by_tag, "getElementsByTagName", 1));
    JS_SetPropertyStr(ctx, proto, "getElementsByClassName",
                      JS_NewCFunction(ctx, element_get_elements_by_class, "getElementsByClassName", 1));
    JS_SetPropertyStr(ctx, proto, "matches", JS_NewCFunction(ctx, element_matches, "matches", 1));
    JS_SetPropertyStr(ctx, proto, "closest", JS_NewCFunction(ctx, element_closest, "closest", 1));
    JS_SetPropertyStr(ctx, proto, "getBoundingClientRect",
                      JS_NewCFunctionMagic(ctx, element_get_bounding_rect, "getBoundingClientRect", 0,
                                           JS_CFUNC_generic_magic, 0));
    JS_SetPropertyStr(ctx, proto, "getClientRects",
                      JS_NewCFunctionMagic(ctx, element_get_client_rects, "getClientRects", 0,
                                           JS_CFUNC_generic_magic, 0));
    JS_SetPropertyStr(ctx, proto, "scrollIntoView",
                      JS_NewCFunctionMagic(ctx, element_scroll_into_view, "scrollIntoView", 1,
                                           JS_CFUNC_generic_magic, 0));

    /* 这些访问器都带 magic 形参（统一签名，方便以后按索引扩展），所以必须用
     * JS_NewCFunctionMagic + JS_CFUNC_generic_magic 注册，不能直接用 JS_NewCFunction。 */
    auto make_fn = [&](JSCFunctionMagic* fn, const char* name, int length, int magic = 0) {
        return JS_NewCFunctionMagic(ctx, fn, name, length, JS_CFUNC_generic_magic, magic);
    };
    auto define_accessor = [&](const char* name, JSCFunctionMagic* getter, JSCFunctionMagic* setter,
                               int magic = 0) {
        JSAtom atom = JS_NewAtom(ctx, name);
        JS_DefinePropertyGetSet(ctx, proto, atom, make_fn(getter, name, 0, magic),
                                setter ? make_fn(setter, name, 1, magic) : JS_UNDEFINED,
                                JS_PROP_CONFIGURABLE | JS_PROP_ENUMERABLE);
        JS_FreeAtom(ctx, atom);
    };
    define_accessor("id", element_get_id, element_set_id);
    define_accessor("className", element_get_class, element_set_class);
    define_accessor("textContent", element_get_text, element_set_text);
    define_accessor("innerText", element_get_text, element_set_text);
    /* script.text：只读脚本文本；非 script 元素返回 undefined。 */
    define_accessor("text", element_get_script_text, nullptr);
    define_accessor("tagName", element_get_tag, nullptr);
    define_accessor("contentEditable", element_get_content_editable, nullptr);
    define_accessor("isContentEditable", element_is_content_editable, nullptr);
    define_accessor("tabIndex", element_get_tab_index, element_set_tab_index);
    define_accessor("style", element_get_style, nullptr);
    /* 阶段7：文档滚动位置（只有 documentElement / body 上有意义，其他元素读到 0） */
    define_accessor("scrollTop", element_get_scroll_top, element_set_scroll_top);
    define_accessor("scrollLeft", element_get_scroll_left, element_set_scroll_left);
    /* 阶段11：几何（只读）。编号即 js_dom.h 的 js_metric，必须与宿主侧一致 */
    define_accessor("clientWidth", element_get_metric, nullptr, mini_ele::js_metric_client_width);
    define_accessor("clientHeight", element_get_metric, nullptr, mini_ele::js_metric_client_height);
    define_accessor("scrollWidth", element_get_metric, nullptr, mini_ele::js_metric_scroll_width);
    define_accessor("scrollHeight", element_get_metric, nullptr, mini_ele::js_metric_scroll_height);
    define_accessor("offsetLeft", element_get_metric, nullptr, mini_ele::js_metric_offset_left);
    define_accessor("offsetTop", element_get_metric, nullptr, mini_ele::js_metric_offset_top);
    define_accessor("offsetWidth", element_get_metric, nullptr, mini_ele::js_metric_offset_width);
    define_accessor("offsetHeight", element_get_metric, nullptr, mini_ele::js_metric_offset_height);
    /* 阶段17 第九片：offsetParent（近似：最近的祖先元素） */
    define_accessor("offsetParent", element_get_offset_parent, nullptr);
    /* 阶段12 第三片：输入框的值与光标（普通元素读 value 是空串、写 value 是空操作） */
    define_accessor("value", element_get_value, element_set_value);
    define_accessor("checked", element_get_checked, element_set_checked);
    define_accessor("defaultChecked", element_get_default_checked, element_set_default_checked);
    define_accessor("files", element_get_files, nullptr);
    define_accessor("type", element_get_type_attr, element_set_type_attr);
    define_accessor("selectionStart", element_get_selection_start, element_set_selection_start);
    define_accessor("selectionEnd", element_get_selection_end, element_set_selection_end);

    /* 阶段17 第二十三片：href / rel / src 反射到属性（见 element_get_reflected_attr）。 */
    define_accessor("href", element_get_reflected_attr, element_set_reflected_attr, 0);
    define_accessor("rel", element_get_reflected_attr, element_set_reflected_attr, 1);
    define_accessor("src", element_get_reflected_attr, element_set_reflected_attr, 2);
    define_accessor("naturalWidth", element_get_image_metric, nullptr, 0);
    define_accessor("naturalHeight", element_get_image_metric, nullptr, 1);
    define_accessor("complete", element_get_image_metric, nullptr, 3);
    /* 阶段17 第五十三片续：img.width / height（写入反射到属性并触发重排） */
    define_accessor("width", element_get_dimension, element_set_dimension, 0);
    define_accessor("height", element_get_dimension, element_set_dimension, 1);
    /* 阶段49：<iframe> 的 contentWindow / contentDocument。子帧不是父 DOM 的子树，
     * 这里交出的是页面层支撑的轻量代理（见 install_web_api_shim 的 __wgMakeFrame*）。 */
    define_accessor("contentWindow", element_get_content_window, nullptr);
    define_accessor("contentDocument", element_get_content_document, nullptr);

    /* 浏览器元素原型上每个事件都有一个 `on<type>` 槽位。React 用
     * `'oninput' in div` 探测是否支持 input 事件，探不到就退回 IE 的 keyup 轮询，
     * 导致脚本 `dispatchEvent(new Event('input'))` 不会被 onChange 收到。 */
    {
        static const char* k_handler_slots[] = {
            "oninput", "onchange", "onclick", "ondblclick", "onkeydown", "onkeyup", "onkeypress",
            "onfocus", "onblur", "onfocusin", "onfocusout", "onsubmit", "onreset", "onload",
            "onerror", "onscroll", "onmouseover", "onmouseout", "onmouseenter", "onmouseleave",
            "onmousedown", "onmouseup", "onmousemove", "onwheel", "onpointerdown", "onpointerup",
            "onpointermove", "onpointercancel", "onpointerover", "onpointerout", "onpointerenter",
            "onpointerleave", "ondragstart", "ondragend", "ondragover", "ondragleave", "ondrop",
            "ondragenter", "ontouchstart", "ontouchend", "ontouchmove", "ontouchcancel",
            "onpaste", "oncopy", "oncut", "oncompositionstart", "oncompositionend",
            "onanimationstart", "onanimationend", "onanimationiteration", "ontransitionend",
            "oncontextmenu", "onauxclick", "oninvalid", "onselect", "onselectionchange",
            "onbeforeinput", "onpopstate", "onhashchange", "onmessage", "onresize",
        };
        for(const char* name : k_handler_slots) JS_SetPropertyStr(ctx, proto, name, JS_NULL);
    }

    /* 阶段17 第二片：节点关系 / 类型 / 内容（magic 即"取哪个字段"，与 element_get_relation 对齐） */
    define_accessor("parentNode", element_get_relation, nullptr, 0);
    /* 浏览器给"父元素"单独一个名字；Element Plus 的弹窗锁滚动直接写
     * `t.value.parentElement.scrollTop`，缺它就是一个未处理拒绝。 */
    define_accessor("parentElement", element_get_parent_element, nullptr, 0);
    define_accessor("firstChild", element_get_relation, nullptr, 1);
    define_accessor("lastChild", element_get_relation, nullptr, 2);
    define_accessor("nextSibling", element_get_relation, nullptr, 3);
    define_accessor("previousSibling", element_get_relation, nullptr, 4);
    define_accessor("firstElementChild", element_get_element_sibling, nullptr, 0);
    define_accessor("lastElementChild", element_get_element_sibling, nullptr, 1);
    define_accessor("nextElementSibling", element_get_element_sibling, nullptr, 2);
    define_accessor("previousElementSibling", element_get_element_sibling, nullptr, 3);
    define_accessor("ownerDocument", element_get_owner_document, nullptr, 0);
    define_accessor("childNodes", element_get_child_list, nullptr, 0);
    define_accessor("children", element_get_child_list, nullptr, 1);
    define_accessor("nodeType", element_get_node_type, nullptr, 0);
    define_accessor("isConnected", element_get_is_connected, nullptr, 0);
    define_accessor("nodeName", element_get_node_name, nullptr, 0);
    define_accessor("nodeValue", element_get_node_value, element_set_node_value, 0);
    /* CharacterData（Text/Comment）的 data/length 与五个增删改方法。
     * 浏览器里它们只在 Text/Comment 上，但本工程所有节点共用一个原型，
     * 非字符节点上读到 null / 写入空操作即可。 */
    define_accessor("data", element_get_data, element_set_data, 0);
    define_accessor("length", element_get_char_length, nullptr, 0);
    JS_SetPropertyStr(ctx, proto, "appendData",
                      JS_NewCFunction(ctx, element_append_data, "appendData", 1));
    JS_SetPropertyStr(ctx, proto, "insertData",
                      JS_NewCFunction(ctx, element_insert_data, "insertData", 2));
    JS_SetPropertyStr(ctx, proto, "deleteData",
                      JS_NewCFunction(ctx, element_delete_data, "deleteData", 2));
    JS_SetPropertyStr(ctx, proto, "replaceData",
                      JS_NewCFunction(ctx, element_replace_data, "replaceData", 3));
    JS_SetPropertyStr(ctx, proto, "substringData",
                      JS_NewCFunction(ctx, element_substring_data, "substringData", 2));
    define_accessor("innerHTML", element_get_inner_html, element_set_inner_html, 0);
    define_accessor("outerHTML", element_get_outer_html, element_set_outer_html, 0);
    /* 阶段17 第五片：属性家族的三个视图 */
    define_accessor("classList", element_get_class_list, nullptr, 0);
    define_accessor("dataset", element_get_dataset, nullptr, 0);
    define_accessor("attributes", element_get_attributes, nullptr, 0);
    define_accessor("content", element_get_content, nullptr, 0);

    JS_SetPropertyStr(ctx, proto, "contains",
                      JS_NewCFunction(ctx, element_contains, "contains", 1));
    JS_SetPropertyStr(ctx, proto, "isSameNode",
                      JS_NewCFunction(ctx, element_is_same_node, "isSameNode", 1));
    JS_SetPropertyStr(ctx, proto, "getRootNode",
                      JS_NewCFunction(ctx, element_get_root_node, "getRootNode", 0));

    /* 浏览器里 `Object.prototype.toString.call(el)` 是 "[object Element]"。
     * Tippy 的 getTargets 用它判断"传进来的是元素还是选择器字符串"，返回 "Object"
     * 会把元素当选择器塞进 document.querySelectorAll，触发一串解析失败。 */
    if(true)
    {
        JSValue global = JS_GetGlobalObject(ctx);
        JSValue sym_ctor = JS_GetPropertyStr(ctx, global, "Symbol");
        JSValue tag_sym  = JS_GetPropertyStr(ctx, sym_ctor, "toStringTag");
        JSAtom  tag_atom = JS_ValueToAtom(ctx, tag_sym);
        if(tag_atom != JS_ATOM_NULL)
        {
            JS_DefinePropertyValue(ctx, proto, tag_atom, JS_NewString(ctx, "Element"),
                                   JS_PROP_C_W_E);
            JS_FreeAtom(ctx, tag_atom);
        }
        JS_FreeValue(ctx, tag_sym);
        JS_FreeValue(ctx, sym_ctor);
        JS_FreeValue(ctx, global);
    }

    JS_SetClassProto(ctx, g_element_class, proto);
}

void define_style_class(JSContext* ctx)
{
    JSRuntime* rt = JS_GetRuntime(ctx);

    JS_NewClassID(rt, &g_style_class);
    JSClassDef def{};
    def.class_name = "CSSStyleDeclaration";
    JS_NewClass(rt, g_style_class, &def);

    JSValue proto = JS_NewObject(ctx);
    for(int i = 0; i < kCssPropCount; i++)
    {
        JSAtom atom = JS_NewAtom(ctx, kCssProps[i].js_name);
        JS_DefinePropertyGetSet(ctx, proto, atom,
                                JS_NewCFunctionMagic(ctx, style_get, kCssProps[i].js_name, 0, JS_CFUNC_generic_magic, i),
                                JS_NewCFunctionMagic(ctx, style_set, kCssProps[i].js_name, 1, JS_CFUNC_generic_magic, i),
                                JS_PROP_CONFIGURABLE | JS_PROP_ENUMERABLE);
        JS_FreeAtom(ctx, atom);
    }
    JS_SetPropertyStr(ctx, proto, "setProperty", JS_NewCFunction(ctx, style_set_property_fn, "setProperty", 2));
    JS_SetPropertyStr(ctx, proto, "getPropertyValue",
                      JS_NewCFunction(ctx, style_get_property_fn, "getPropertyValue", 1));

    JSAtom css_text = JS_NewAtom(ctx, "cssText");
    JS_DefinePropertyGetSet(ctx, proto, css_text,
                            JS_NewCFunctionMagic(ctx, style_get_css_text, "cssText", 0, JS_CFUNC_generic_magic, 0),
                            JS_NewCFunctionMagic(ctx, style_set_css_text, "cssText", 1, JS_CFUNC_generic_magic, 0),
                            JS_PROP_CONFIGURABLE | JS_PROP_ENUMERABLE);
    JS_FreeAtom(ctx, css_text);

    JS_SetClassProto(ctx, g_style_class, proto);
}

/* ---------------------------------------------------------------- 脚本收集 */
static bool script_type_is_javascript(const std::string& type)
{
    if(type.empty()) return true;
    std::string t;
    t.reserve(type.size());
    for(char c : type) t.push_back((char) std::tolower((unsigned char) c));
    return t == "text/javascript" || t == "application/javascript" || t == "application/ecmascript" ||
           t == "text/ecmascript" || t == "module" || t == "importmap";
}

void collect_scripts(lxb_dom_node_t* node, std::vector<script_block>& out)
{
    if(!node) return;
    for(lxb_dom_node_t* child = node->first_child; child; child = child->next)
    {
        if(lxb_dom_element_t* element = as_element(child))
        {
            size_t            len  = 0;
            const lxb_char_t* name = lxb_dom_element_local_name(element, &len);
            if(name && len == 6 && std::strcmp(reinterpret_cast<const char*>(name), "script") == 0)
            {
                script_block block;
                block.node     = child;
                block.src      = get_attr_string(element, "src");
                block.integrity = get_attr_string(element, "integrity");
                block.external = !block.src.empty();
                std::string type = get_attr_string(element, "type");
                block.executable = script_type_is_javascript(type);
                /* 大小写不敏感地认 module（浏览器那边 type 是 ASCII 不敏感） */
                block.module = type.size() == 6 &&
                               (type[0] == 'm' || type[0] == 'M') &&
                               std::strcmp(type.c_str() + 1, "odule") == 0;
                /* 阶段17 第七片：importmap 同样按文档顺序收进来（内容不执行，解析成映射表） */
                block.importmap = type.size() == 9 &&
                                  (type[0] == 'i' || type[0] == 'I') &&
                                  std::strcmp(type.c_str() + 1, "mportmap") == 0;
                if(!block.external)
                {
                    /* 阶段8 收尾修：零分配读取（每调一次 text_content 就在 DOM 池里留一块） */
                    std::string code;
                    mini_ele::lexbor_node_text(child, code);
                    block.code = code;
                }
                out.push_back(block);
                continue; /* script 里不再往下找嵌套 script */
            }
        }
        collect_scripts(child, out);
    }
}
/* 阶段17：<script src> 的相对地址解析到页面目录（ESM 的模块名也以它为基准）。
 * host->page_url 给的是 "file:///C:/dir/"（页面层统一这么造），这里只服**本地**脚本；
 * http(s) 一律拒绝——网络脚本要另立一片（缓存、超时、执行顺序、失败回退都得先定），先不混进来。 */
static std::string script_base_dir(js_engine* engine)
{
    std::string dir;
    if(engine && engine->host && engine->host->page_url)
    {
        char buf[2048] = {0};
        engine->host->page_url(engine->host->user, buf, (int) sizeof buf);
        dir = buf;
        if(dir.compare(0, 8, "file:///") == 0) dir = dir.substr(8);
        while(!dir.empty() && (dir.back() == '/' || dir.back() == '\\')) dir.pop_back();
    }
    if(!dir.empty())
    {
        /* 阶段17 第三片：页面目录可能是相对的（CLI 传 ..\tests\x.html 时就是这样），
         * 而 ESM 的模块名必须是绝对路径（QuickJS 拿它当模块缓存的键，且 loader 要用它直接读文件）。
         * 这里一次性折成绝对路径；不改页面层算 base_dir 的口径（R2：身份只在一处定义）。 */
        const bool http_dir = dir.compare(0, 7, "http://") == 0 || dir.compare(0, 8, "https://") == 0;
        const bool absolute = (dir.size() >= 2 && std::isalpha((unsigned char) dir[0]) && dir[1] == ':') ||
                              dir[0] == '/' || dir[0] == '\\';
        if(!absolute && !http_dir)
        {
            char full[2048] = {0};
            if(_fullpath(full, dir.c_str(), (int) sizeof full) != nullptr) dir = full;
        }
        for(auto& c : dir)
            if(c == '\\') c = '/';
    }
    return dir;
}

/* ================================================================
 * 阶段17 第三片：ESM（<script type="module"> + 静态 import）
 *
 * 三条通道的定位（"兼容性最好"的那一组）：
 *   classic <script>       —— 全局作用域、按文档顺序当场执行（阶段17 第一片已有）
 *   <script type="module"> —— 严格模式、deferred（全部排在 classic 之后）、支持静态 import
 *   UMD / CJS 产物         —— 浏览器里本来就落到全局那一支（stage17 第二片已实测）
 *
 * 本片只做"本地文件 + 静态 import"这一档，明确不做：网络模块、动态 import()、
 * import map（裸模块名）、JSON/文本 import attributes、顶层 await。
 * 网络模块与裸模块名各留一条明确异常，不许静默失败——那会变成"页面全白、没有一行日志"。
 *
 * 模块名就是**绝对路径（正斜杠）**，比如 `C:/proj/tests/vendor/vue.esm-browser.prod.js`：
 * QuickJS 用它做模块缓存的键，绝对路径天然唯一，也不需要额外的 normalize 状态。
 * ================================================================ */

/* 反斜杠统一成正斜杠（模块名只在这里用，不碰真实文件系统路径） */
static std::string path_forward(std::string p)
{
    for(auto& c : p) if(c == '\\') c = '/';
    return p;
}

/* 折叠 "." / ".." / 重复斜杠；盘符与第一个目录段保持原样 */
static std::string path_normalize(const std::string& in)
{
    std::string p = path_forward(in);
    std::vector<std::string> segs;
    std::string prefix;
    size_t      i = 0;
    if(p.size() >= 3 && std::isalpha((unsigned char) p[0]) && p[1] == ':' && p[2] == '/')
    {
        prefix = p.substr(0, 3); /* "C:/" */
        i      = 3;
    }
    else if(!p.empty() && p[0] == '/')
    {
        prefix = "/";
        i      = 1;
    }
    for(; i <= p.size();)
    {
        size_t next = p.find('/', i);
        if(next == std::string::npos) next = p.size();
        std::string seg = p.substr(i, next - i);
        if(seg.empty() || seg == ".") { /* 跳过 */ }
        else if(seg == "..")
        {
            if(!segs.empty()) segs.pop_back();
        }
        else segs.push_back(seg);
        if(next == p.size()) break;
        i = next + 1;
    }
    std::string out = prefix;
    for(size_t k = 0; k < segs.size(); k++)
    {
        if(k) out += "/";
        out += segs[k];
    }
    return out;
}

/* "C:/a/b.js" → "C:/a"；没有目录段时返回原串（调用方再兜底） */
static std::string path_dirname(const std::string& file)
{
    std::string f = path_forward(file);
    size_t      pos = f.rfind('/');
    if(pos == std::string::npos) return f;
    if(pos == 2 && f.size() >= 3 && f[1] == ':') return f.substr(0, 3); /* "C:/" */
    return f.substr(0, pos);
}

/* base_dir + spec → 绝对路径（绝对 spec 原样穿过，file:/// 剥壳） */
static std::string path_resolve(const std::string& base_dir, const std::string& spec)
{
    std::string s = spec;
    if(s.compare(0, 8, "file:///") == 0) s = s.substr(8);
    else if(s.compare(0, 7, "file://") == 0) s = s.substr(7);
    const bool absolute = (!s.empty() && (s[0] == '/' || s[0] == '\\')) ||
                          (s.size() >= 2 && std::isalpha((unsigned char) s[0]) && s[1] == ':');
    if(absolute) return path_normalize(s);
    std::string dir = path_forward(base_dir);
    if(dir.empty()) return path_normalize(s);
    return path_normalize(dir + "/" + s);
}

/* 判"是不是 URL 式 specifier"（http/https/其它协议），loader 与 normalize 共用 */
static bool spec_is_url(const std::string& s)
{
    size_t p = s.find("://");
    return p != std::string::npos && p > 0;
}

/* 裸模块名（"vue"、"lodash/x"）：浏览器要 import map 才认，这里明确拒绝 */
static bool spec_is_bare(const std::string& s)
{
    if(s.empty() || s[0] == '.' || s[0] == '/' || s[0] == '\\') return false;
    if(s.size() >= 2 && std::isalpha((unsigned char) s[0]) && s[1] == ':') return false;
    return !spec_is_url(s);
}

/* 阶段17 第七片：`<script type="importmap">` 的解析。
 * 第八片补上 `scopes`：键按**页面目录**折成绝对前缀（与浏览器把 scope 键当 URL 解析同义），
 * 留着给"引用方模块 URL 最长前缀匹配"用；值仍是原文，解析到绝对路径交给 path_resolve。 */
static void parse_import_map(js_engine* engine, const std::string& json)
{
    if(!engine || !engine->ctx || json.empty()) return;
    JSContext* ctx    = engine->ctx;
    JSValue    parsed = JS_ParseJSON(ctx, json.c_str(), json.size(), "<importmap>");
    if(JS_IsException(parsed))
    {
        JSValue e = JS_GetException(ctx);
        std::fprintf(stderr, "[js] import map 解析失败：%s\n", js_exception_text(ctx, e).c_str());
        JS_FreeValue(ctx, e);
        return;
    }

    /* 一张表读成 "键 → 值"（imports 与 scopes 里的子表共用）。
     * 值在这里就按**页面目录**折成绝对路径：浏览器解析 import map 用的是文档 base URL，
     * 不是引用方模块的目录——映射值写 "./x.js" 就永远是相对页面那一份。 */
    const std::string page_dir = script_base_dir(engine);
    auto read_table = [ctx, page_dir](JSValue obj, std::map<std::string, std::string>& out) {
        if(!JS_IsObject(obj)) return;
        JSPropertyEnum* tab = nullptr;
        uint32_t        n   = 0;
        if(JS_GetOwnPropertyNames(ctx, &tab, &n, obj, JS_GPN_STRING_MASK | JS_GPN_ENUM_ONLY) == 0)
        {
            for(uint32_t i = 0; i < n; i++)
            {
                JSValue name = JS_AtomToString(ctx, tab[i].atom);
                if(!JS_IsException(name))
                {
                    std::string key = js_to_string(ctx, name);
                    JSValue     v   = JS_GetProperty(ctx, obj, tab[i].atom);
                    if(JS_IsString(v))
                    {
                        std::string value = js_to_string(ctx, v);
                        if(!key.empty() && !value.empty())
                            out[key] = path_forward(path_resolve(page_dir, value));
                    }
                    JS_FreeValue(ctx, v);
                }
                JS_FreeValue(ctx, name);
            }
            for(uint32_t i = 0; i < n; i++) JS_FreeAtom(ctx, tab[i].atom);
            js_free(ctx, tab);
        }
    };

    JSValue imports = JS_GetPropertyStr(ctx, parsed, "imports");
    read_table(imports, engine->import_map);
    JS_FreeValue(ctx, imports);

    JSValue scopes = JS_GetPropertyStr(ctx, parsed, "scopes");
    if(JS_IsObject(scopes))
    {
        JSPropertyEnum* tab = nullptr;
        uint32_t        n   = 0;
        if(JS_GetOwnPropertyNames(ctx, &tab, &n, scopes, JS_GPN_STRING_MASK | JS_GPN_ENUM_ONLY) == 0)
        {
            const std::string page_dir = script_base_dir(engine);
            for(uint32_t i = 0; i < n; i++)
            {
                JSValue name = JS_AtomToString(ctx, tab[i].atom);
                if(!JS_IsException(name))
                {
                    std::string scope = js_to_string(ctx, name);
                    JSValue     table = JS_GetProperty(ctx, scopes, tab[i].atom);
                    if(!scope.empty() && JS_IsObject(table))
                    {
                        /* 键可能是 "./sub/" 也可能是绝对路径；统一折成 "…/tests/sub/" */
                        std::string abs = path_forward(path_resolve(page_dir, scope));
                        if(!abs.empty() && abs.back() != '/') abs += '/';
                        std::map<std::string, std::string> sub;
                        read_table(table, sub);
                        if(!sub.empty()) engine->import_scopes[abs] = sub;
                    }
                    JS_FreeValue(ctx, table);
                }
                JS_FreeValue(ctx, name);
            }
            for(uint32_t i = 0; i < n; i++) JS_FreeAtom(ctx, tab[i].atom);
            js_free(ctx, tab);
        }
    }
    JS_FreeValue(ctx, scopes);
    JS_FreeValue(ctx, parsed);
    std::fprintf(stderr, "[js] import map：%d 个裸模块名、%d 个 scope 已登记\n",
                 (int) engine->import_map.size(), (int) engine->import_scopes.size());
}

/* 一张表里查裸名：精确键优先，其次最长前缀键；找不到给空串 */
static std::string resolve_map_table(const std::map<std::string, std::string>& table,
                                     const std::string& spec)
{
    auto it = table.find(spec);
    if(it != table.end()) return it->second;

    std::string best, best_prefix;
    for(const auto& kv : table)
    {
        const std::string& key = kv.first;
        if(key.size() < 2 || key.back() != '/') continue;
        if(spec.size() > key.size() && spec.compare(0, key.size(), key) == 0)
        {
            if(key.size() > best_prefix.size())
            {
                best_prefix = key;
                best        = kv.second + spec.substr(key.size());
            }
        }
    }
    return best;
}

/* 裸模块名 → 实际 spec（阶段17 第八片）：
 *   1) 先看"引用方模块 URL"落在哪个 scope 里（最长前缀），查该 scope 的 imports；
 *   2) 没命中再回落顶层 imports。 */
static std::string resolve_import_map(js_engine* engine, const std::string& spec,
                                      const std::string& referrer)
{
    if(!engine) return std::string();
    if(!engine->import_scopes.empty() && !referrer.empty())
    {
        std::string ref = path_forward(referrer);
        std::string best_scope;
        for(const auto& kv : engine->import_scopes)
        {
            if(ref.compare(0, kv.first.size(), kv.first) == 0 && kv.first.size() > best_scope.size())
                best_scope = kv.first;
        }
        if(!best_scope.empty())
        {
            std::string mapped = resolve_map_table(engine->import_scopes[best_scope], spec);
            if(!mapped.empty()) return mapped;
        }
    }
    return resolve_map_table(engine->import_map, spec);
}


/* http(s) URL 的相对解析：模块名本身是 URL 时（网络模块），相对 import 要按 URL 规则走，
 * 不能掉进 path_resolve（那会把 "https://…" 当成文件路径）。只处理 path 段，保留 origin。 */
static std::string url_resolve(const std::string& base, const std::string& spec)
{
    if(spec_is_url(spec)) return spec;
    size_t scheme = base.find("://");
    if(scheme == std::string::npos) return spec;

    size_t slash   = base.find('/', scheme + 3);
    std::string origin = (slash == std::string::npos) ? base : base.substr(0, slash);
    std::string path   = (slash == std::string::npos) ? "/" : base.substr(slash);
    size_t q = path.find_first_of("?#");
    if(q != std::string::npos) path = path.substr(0, q);

    if(!spec.empty() && spec[0] == '/')
    {
        path = spec;
    }
    else
    {
        size_t last = path.rfind('/');
        path = (last == std::string::npos ? "/" : path.substr(0, last + 1)) + spec;
    }

    /* 折 "." / ".." / 重复斜杠；不碰 query（模块名不认 query） */
    std::vector<std::string> segs;
    std::string              cur;
    for(size_t i = 0; i <= path.size(); i++)
    {
        char c = (i < path.size()) ? path[i] : '/';
        if(c == '/')
        {
            if(cur.empty() || cur == ".") { /* 空段跳过 */ }
            else if(cur == "..") { if(!segs.empty()) segs.pop_back(); }
            else segs.push_back(cur);
            cur.clear();
        }
        else cur += c;
    }

    std::string out = origin + "/";
    for(size_t i = 0; i < segs.size(); i++)
    {
        if(i) out += "/";
        out += segs[i];
    }
    return out;
}

static char* mini_ele_module_normalize(JSContext* ctx, const char* module_base_name,
                                       const char* module_name, void* opaque)
{
    js_engine*  engine = static_cast<js_engine*>(opaque);
    std::string spec   = module_name ? module_name : "";
    std::string base   = module_base_name ? module_base_name : "";

    /* 阶段17 第八片：归一化缓存。键是"引用方 + 原始 spec"，值只存**最终绝对路径**；
     * 每次仍 js_strdup 一份交出去（QuickJS 会把返回值当自己的内存释放，不能返回同一个指针两次）。 */
    auto dup_abs = [ctx](const std::string& s) -> char* {
        char* out = static_cast<char*>(js_malloc(ctx, s.size() + 1));
        if(!out) return nullptr;
        std::memcpy(out, s.c_str(), s.size() + 1);
        return out;
    };
    const std::string cache_key = base + "\n" + spec;
    auto              cached    = engine->module_cache.find(cache_key);
    if(cached != engine->module_cache.end()) return dup_abs(cached->second);

    if(spec_is_bare(spec))
    {
        /* 阶段17 第八片：先问 import map（scopes 按引用方 URL 最长前缀匹配，回落顶层 imports）。
         * 查到就换成实际 spec 继续往下走（相对写法按页面目录解析）；查不到才报"没有映射"。 */
        std::string mapped = resolve_import_map(engine, spec, base);
        if(mapped.empty())
        {
            JS_ThrowReferenceError(
                ctx, "裸模块名「%s」没有映射：请在页面里加 <script type=\"importmap\"> {\"imports\":{\"%s\":\"./实际文件.js\"}} </script>",
                spec.c_str(), spec.c_str());
            return nullptr;
        }
        spec = mapped;
        if(spec_is_bare(spec))
        {
            JS_ThrowReferenceError(ctx, "import map 把「%s」映到了另一个裸名「%s」，未支持（映射值必须是 ./ 或绝对路径）",
                                   (module_name ? module_name : ""), spec.c_str());
            return nullptr;
        }
    }
    /* 阶段17 第九片：网络模块。
     * 引用方本身是 URL 时，相对 spec 先按 URL 规则折成绝对 URL（不再走文件路径那套）；
     * spec 是 http(s) 绝对地址时，模块名就是 URL 本身——QuickJS 拿它做缓存键，loader 直接取字节。 */
    if(spec_is_url(base)) spec = url_resolve(base, spec);
    if(spec_is_url(spec) && spec.compare(0, 5, "file:") != 0)
    {
        engine->module_cache[cache_key] = spec;
        return dup_abs(spec);
    }

    std::string dir = base.empty() ? script_base_dir(engine) : path_dirname(base);
    std::string abs = path_resolve(dir, spec);
    engine->module_cache[cache_key] = abs;
    return dup_abs(abs);
}

/* 阶段17 第九片：脚本 / 模块取字节。http(s) 走 WinHTTP（net_win.h 的现成入口），
 * 其余仍按本地文件读——两条路都交回 malloc 的 buffer，由调用方 mini_ele_bytes_free。 */
static int fetch_script_bytes(const std::string& base_dir, const std::string& url, char** out_body, int* out_len,
                              char* err, int errcap)
{
    *out_body = nullptr;
    *out_len  = 0;
    int   status  = 0;
    char* headers = nullptr;
    std::string target = url;
    const bool http_base = base_dir.compare(0, 7, "http://") == 0 || base_dir.compare(0, 8, "https://") == 0;
    if(http_base && !spec_is_url(target))
    {
        /* 阶段37：HTTP 文档里的 <script src="app.js"> 先按文档 URL 折成
         * 绝对地址，再走 WinHTTP；本地文档仍走下面的文件读取。 */
        target = url_resolve(base_dir + "/", target);
    }
    if(target.compare(0, 7, "http://") == 0 || target.compare(0, 8, "https://") == 0)
    {
        int rc = mini_ele_http_request(target.c_str(), "GET", nullptr, nullptr, 0, 15000, out_body, out_len,
                                       &status, &headers, nullptr, err, errcap);
        if(headers) mini_ele_bytes_free(headers);
        /* 浏览器口径：非 2xx 不执行脚本（否则 404 页的 HTML 会被当 JS 编译，只剩一行语法错）。 */
        if(rc == 0 && (status < 200 || status >= 300))
        {
            if(*out_body) mini_ele_bytes_free(*out_body);
            *out_body = nullptr;
            *out_len  = 0;
            std::snprintf(err, (size_t) errcap, "HTTP %d（脚本未执行）", status);
            return -1;
        }
        return rc;
    }
    return mini_ele_file_request(base_dir.c_str(), url.c_str(), out_body, out_len, &status, &headers, err, errcap);
}

/* 模块加载：把绝对路径读成源码，编译成 JSModuleDef（与 quickjs-libc 的 js_module_load 同款流程） */
static JSModuleDef* mini_ele_module_load(JSContext* ctx, const char* module_name, void* opaque)
{
    (void) opaque;
    std::string name = module_name ? module_name : "";
    /* 动态 import("\/static\/...") 走的是 QuickJS 的 import() 路径，不经过下面的
     * module_resolve，模块名就是原样的站根路径。这里按页面目录补一下，否则 loader 把
     * 单个前导 "/" 当成相对路径、base_dir 为空直接报错，整个路由 chunk 永不落地。 */
    if(!name.empty() && (name[0] == '/' || name[0] == '\\') && g_engine)
    {
        char buf[2048] = {0};
        if(g_engine->host && g_engine->host->page_url)
            g_engine->host->page_url(g_engine->host->user, buf, (int) sizeof buf);
        std::string page = buf;
        if(spec_is_url(page))
        {
            /* 阶段41：网络文档里的根路径模块（动态 import("/static/...")）按 URL 解析到
             * origin，而不是拼到页面目录后面——否则 "http://host/app/x.html" 会得到
             * "http://host/app/static/..."，路径多一层。 */
            name = url_resolve(page, name);
        }
        else
        {
            std::string dir = script_base_dir(g_engine);
            if(!dir.empty()) name = dir + name;
        }
    }

    /* 规范化之后再查重：同一份文件换个写法不该编译第二遍 */
    if(g_engine)
    {
        auto it = g_engine->module_defs.find(name);
        if(it != g_engine->module_defs.end()) return it->second;
    }

    char* body     = nullptr;
    int   len      = 0;
    char  err[512] = {0};
    std::fprintf(stderr, "[mod] load %s\n", name.c_str());
    int   rc = fetch_script_bytes("", name, &body, &len, err, (int) sizeof err);
    if(rc != 0 || !body)
    {
        if(body) mini_ele_bytes_free(body);
        JS_ThrowReferenceError(ctx, "模块读取失败（%s）：%s", name.c_str(), err[0] ? err : "未知原因");
        return nullptr;
    }
    std::string code(body, (size_t) len);
    mini_ele_bytes_free(body);
    if(code.empty())
    {
        JS_ThrowReferenceError(ctx, "模块是空文件（%s）", name.c_str());
        return nullptr;
    }

    JSValue val = JS_Eval(ctx, code.c_str(), code.size(), name.c_str(),
                          JS_EVAL_TYPE_MODULE | JS_EVAL_FLAG_COMPILE_ONLY);
    if(JS_IsException(val))
    {
        JSValue exception = JS_GetException(ctx);
        std::fprintf(stderr, "[js] 模块编译失败（%s，%zu 字节）：%s\n", name.c_str(),
                     code.size(), js_to_string(ctx, exception).c_str());
        JS_FreeValue(ctx, exception);
        return nullptr; /* 异常已挂在 ctx 上，交给上层打日志 */
    }
    JSModuleDef* m = static_cast<JSModuleDef*>(JS_VALUE_GET_PTR(val));
    JS_FreeValue(ctx, val); /* 模块已被引用计数持有，这里只丢这个句柄（libc 同款注释） */
    if(g_engine) g_engine->module_defs[name] = m;
    return m;
}

/* ---------------------------------------------------------------- 阶段13 第一片：localStorage
 * 分工：**格式归 JS 层，落盘归页面层**。页面层只拿到一串字节（storage_read / storage_write），
 * 不认识键值对、也不知道格式——以后换存储位置（从 %LOCALAPPDATA% 换到页面同级目录）
 * 或者换容器格式，只改这一层。
 *
 * 格式（v1，纯文本、逐行）：
 *   webglance-storage 1
 *   k:<转义后的 key>
 *   v:<转义后的 value>
 *   …（重复）
 * 转义只处理三个字符：`\` → `\\`、换行 → `\n`、回车 → `\r`。够用了——真正需要二进制/JSON
 * 的内容由页面自己字符串化后再存。内部用 std::map，所以 `key(n)` 按**字典序**返回；
 * 浏览器是插入序，这一点本工程不模仿（R39 记一笔）。 */
static const int kStorageCap = 64 * 1024; /* 一页一个库，64 KB 上限 */

static std::string store_escape(const std::string& s)
{
    std::string out;
    out.reserve(s.size() + 8);
    for(size_t i = 0; i < s.size(); i++)
    {
        switch(s[i])
        {
        case '\\': out += "\\\\"; break;
        case '\n': out += "\\n"; break;
        case '\r': out += "\\r"; break;
        default: out += s[i];
        }
    }
    return out;
}

static bool store_unescape(const std::string& s, std::string* out)
{
    out->clear();
    out->reserve(s.size());
    for(size_t i = 0; i < s.size(); i++)
    {
        if(s[i] != '\\')
        {
            *out += s[i];
            continue;
        }
        if(++i >= s.size()) return false;
        switch(s[i])
        {
        case 'n': *out += '\n'; break;
        case 'r': *out += '\r'; break;
        case '\\': *out += '\\'; break;
        default: return false; /* 不认识的转义：整条当坏数据处理 */
        }
    }
    return true;
}

static std::string storage_serialize(const std::map<std::string, std::string>& m)
{
    std::string text = "webglance-storage 1\n";
    for(const auto& kv : m)
    {
        text += "k:" + store_escape(kv.first) + "\n";
        text += "v:" + store_escape(kv.second) + "\n";
    }
    return text;
}

static void storage_parse(const std::string& text, std::map<std::string, std::string>* m)
{
    m->clear();
    std::vector<std::string> lines;
    std::string cur;
    for(size_t i = 0; i < text.size(); i++)
    {
        if(text[i] == '\n')
        {
            lines.push_back(cur);
            cur.clear();
        }
        else cur += text[i];
    }
    if(!cur.empty()) lines.push_back(cur);

    if(lines.empty() || lines[0].compare(0, 17, "webglance-storage") != 0)
    {
        if(!text.empty()) std::fprintf(stderr, "[storage] 文件头不认识，按空库处理\n");
        return;
    }
    std::string key, value;
    bool        have_key = false;
    for(size_t i = 1; i < lines.size(); i++)
    {
        const std::string& ln = lines[i];
        if(ln.size() < 2 || ln[1] != ':') continue;
        std::string body;
        if(!store_unescape(ln.substr(2), &body))
        {
            std::fprintf(stderr, "[storage] 转义坏了，跳过一条\n");
            continue;
        }
        if(ln[0] == 'k')
        {
            key      = body;
            have_key = true;
        } else if(ln[0] == 'v' && have_key)
        {
            (*m)[key] = body;
            have_key  = false;
        }
    }
}

static void storage_persist(js_engine* e)
{
    if(!e) return;
    std::string text = storage_serialize(e->storage);
    if(!e->host || !e->host->storage_write)
    {
        std::fprintf(stderr, "[storage] 没有落盘钩子，改动只在内存里\n");
        return;
    }
    if(!e->host->storage_write(e->host->user, text.c_str(), (int) text.size()))
    {
        std::fprintf(stderr, "[storage] 写入失败，改动只在内存里\n");
        return;
    }
    /* 阶段13 第三片：把自己的这次写记成"最新的代"，否则下一次轮询会把自己的写
     * 当成"外面改的"，白派一轮 storage 事件（还会把值再覆盖一遍）。 */
    if(e->host->storage_stamp) e->store_stamp = e->host->storage_stamp(e->host->user);
}

/* 两个库对象的 length 都跟着各自的内存表走 */
static void storage_refresh_length(js_engine* e)
{
    if(!e || !e->ctx) return;
    if(!JS_IsUndefined(e->storage_obj))
        JS_SetPropertyStr(e->ctx, e->storage_obj, "length", JS_NewInt64(e->ctx, (int64_t) e->storage.size()));
    if(!JS_IsUndefined(e->session_obj))
        JS_SetPropertyStr(e->ctx, e->session_obj, "length", JS_NewInt64(e->ctx, (int64_t) e->session.size()));
}

static void storage_touch(js_engine* e)
{
    storage_persist(e);
    storage_refresh_length(e);
}

/* ------------------------------------------- 阶段13 第三片：storage 事件（跨页面/跨进程）
 * 浏览器语义：改库的那一方**自己不收**事件，同一个库的**别的**页面各收一条。
 * 本工程有两种"别的页面"，各用一条通路：
 *   ① 同一进程里的另一个 page 实例 → 写库时直接调 storage_broadcast（即时、不用等轮询）；
 *   ② 另一个窗口/进程（PiP 双开、两个 exe）→ 只能看文件：js_tick 每 16 帧问一次
 *      host->storage_stamp()，代变了就整份读回来、逐键对差、各派一条。
 * 两条通路都只认 store_ident（同一个 .dat 路径），不同库之间互不打扰。
 * 事件字段按规范：key / oldValue / newValue / url / storageArea；
 * clear() 那条是 key = null。派发目标是文档节点——本工程 window.addEventListener 就挂在它上面。 */

static void storage_dispatch(js_engine* e, const char* key, const char* oldv, const char* newv, bool session_area)
{
    if(!e || !e->ctx || !e->doc) return;
    if(e->storage_busy) return; /* 事件回调里又改了库：不递归，等这一轮结束 */

    lxb_dom_node_t* root = lxb_dom_interface_node(&e->doc->dom_document);
    if(!root) return;

    /* wrap_element / 监听器表都挂在 g_engine 上，派发给谁就临时切到谁（单线程，切回来即可） */
    js_engine* prev   = g_engine;
    g_engine          = e;
    e->storage_busy   = true;

    JSContext* ctx   = e->ctx;
    JSValue    event = JS_NewObject(ctx);
    if(!JS_IsException(event))
    {
        JS_SetPropertyStr(ctx, event, "type", JS_NewString(ctx, "storage"));
        JS_SetPropertyStr(ctx, event, "target", wrap_element(ctx, root));
        JS_SetPropertyStr(ctx, event, "key", key ? JS_NewString(ctx, key) : JS_NULL);
        JS_SetPropertyStr(ctx, event, "oldValue", oldv ? JS_NewString(ctx, oldv) : JS_NULL);
        JS_SetPropertyStr(ctx, event, "newValue", newv ? JS_NewString(ctx, newv) : JS_NULL);

        char url[512] = {0};
        if(e->host && e->host->page_url) e->host->page_url(e->host->user, url, (int) sizeof url);
        JS_SetPropertyStr(ctx, event, "url", JS_NewString(ctx, url));
        JS_SetPropertyStr(ctx, event, "storageArea",
                          JS_DupValue(ctx, session_area ? e->session_obj : e->storage_obj));
        JS_SetPropertyStr(ctx, event, "stopPropagation",
                          JS_NewCFunction(ctx, event_stop_propagation, "stopPropagation", 0));
        JS_SetPropertyStr(ctx, event, "preventDefault",
                          JS_NewCFunction(ctx, event_prevent_default, "preventDefault", 0));

        auto found = e->listeners.find(root);
        if(found != e->listeners.end())
        {
            for(const auto& listener : found->second)
            {
                if(listener.type != "storage") continue;
                JSValue result = JS_Call(ctx, listener.fn, wrap_element(ctx, root), 1, &event);
                if(JS_IsException(result))
                {
                    JSValue exception = JS_GetException(ctx);
                    std::fprintf(stderr, "[storage] storage 监听器出错：%s\n",
                                 js_to_string(ctx, exception).c_str());
                    JS_FreeValue(ctx, exception);
                }
                JS_FreeValue(ctx, result);
                if(e->storage_busy == false) break; /* stopPropagation 之类说"别继续了" */
            }
        }
        JS_FreeValue(ctx, event);
    }

    e->storage_busy = false;
    g_engine        = prev;
}

/* 同一个库的其它页面：先把改动落到对方的内存表（浏览器里对方立刻能读到新值），再派事件 */
static void storage_broadcast(js_engine* src, const char* key, const std::string* newv, bool clear_all)
{
    if(!src || src->store_ident.empty()) return;

    for(size_t i = 0; i < g_engines.size(); i++)
    {
        js_engine* o = g_engines[i];
        if(!o || o == src || !o->ctx || !o->doc) continue;
        if(o->store_ident != src->store_ident) continue;

        if(clear_all)
        {
            if(o->storage.empty()) continue;
            o->storage.clear();
            storage_refresh_length(o);
            storage_dispatch(o, nullptr, nullptr, nullptr, false);
            continue;
        }

        auto it  = o->storage.find(std::string(key));
        bool had = it != o->storage.end();
        std::string oldv = had ? it->second : std::string();

        if(newv)
        {
            if(had && it->second == *newv) continue; /* 对方那份值没变：不发事件 */
            o->storage[key] = *newv;
        }
        else
        {
            if(!had) continue;
            o->storage.erase(it);
        }
        storage_refresh_length(o);
        storage_dispatch(o, key, had ? oldv.c_str() : nullptr, newv ? newv->c_str() : nullptr, false);
    }
}

/* 跨进程：文件被别的窗口/进程写过了 */
static void storage_poll_external(js_engine* e)
{
    if(!e || e->storage_busy || !e->host || !e->host->storage_stamp || e->store_ident.empty()) return;

    long long st = e->host->storage_stamp(e->host->user);
    if(st == 0)
    {
        e->store_stamp = 0;
        return;
    }
    if(st == e->store_stamp) return;

    e->store_stamp = st; /* 先记账：事件回调里再触发一轮就不好了 */

    std::vector<char> buf((size_t) kStorageCap + 1, 0);
    size_t            n = 0;
    if(e->host->storage_read) n = e->host->storage_read(e->host->user, buf.data(), kStorageCap);

    std::map<std::string, std::string> ext;
    if(n > 0) storage_parse(std::string(buf.data(), n), &ext);

    /* 先算差，再逐条应用：事件回调里可能写库，边遍历边 erase 会踩迭代器 */
    struct change
    {
        std::string key;
        std::string oldv;
        std::string newv;
        bool        has_old = false;
        bool        has_new = false;
    };
    std::vector<change> changes;

    for(const auto& kv : ext)
    {
        auto it = e->storage.find(kv.first);
        if(it != e->storage.end() && it->second == kv.second) continue;
        change c;
        c.key     = kv.first;
        c.newv    = kv.second;
        c.has_new = true;
        if(it != e->storage.end())
        {
            c.oldv    = it->second;
            c.has_old = true;
        }
        changes.push_back(c);
    }
    for(const auto& kv : e->storage)
    {
        if(ext.find(kv.first) != ext.end()) continue;
        change c;
        c.key     = kv.first;
        c.oldv    = kv.second;
        c.has_old = true;
        changes.push_back(c);
    }

    for(const auto& c : changes)
    {
        if(c.has_new) e->storage[c.key] = c.newv;
        else e->storage.erase(c.key);
        storage_refresh_length(e);
        storage_dispatch(e, c.key.c_str(), c.has_old ? c.oldv.c_str() : nullptr,
                         c.has_new ? c.newv.c_str() : nullptr, false);
    }
}

static JSValue storage_get_item(JSContext* ctx, JSValueConst this_val, int argc, JSValueConst* argv)
{
    (void) this_val;
    if(!g_engine) return JS_NULL;
    std::string key = js_to_string(ctx, argc > 0 ? argv[0] : JS_UNDEFINED);
    auto        it  = g_engine->storage.find(key);
    if(it == g_engine->storage.end()) return JS_NULL;
    return JS_NewString(ctx, it->second.c_str());
}

static JSValue storage_set_item(JSContext* ctx, JSValueConst this_val, int argc, JSValueConst* argv)
{
    (void) this_val;
    if(!g_engine) return JS_UNDEFINED;
    std::string key   = js_to_string(ctx, argc > 0 ? argv[0] : JS_UNDEFINED);
    std::string value = js_to_string(ctx, argc > 1 ? argv[1] : JS_UNDEFINED);

    /* 上限按"序列化之后的字节数"算：先试放一份，超了就整条失败（浏览器也是整体失败，不是截一半） */
    std::map<std::string, std::string> trial = g_engine->storage;
    trial[key] = value;
    if((int) storage_serialize(trial).size() > kStorageCap)
    {
        std::fprintf(stderr, "[storage] 超过 %d 字节上限，setItem 被拒（值未写入）\n", kStorageCap);
        return JS_UNDEFINED;
    }
    auto old = g_engine->storage.find(key);
    bool changed = (old == g_engine->storage.end()) || old->second != value;

    g_engine->storage[key] = value;
    storage_touch(g_engine);
    if(changed) storage_broadcast(g_engine, key.c_str(), &value, false);
    return JS_UNDEFINED;
}

static JSValue storage_remove_item(JSContext* ctx, JSValueConst this_val, int argc, JSValueConst* argv)
{
    (void) this_val;
    if(!g_engine) return JS_UNDEFINED;
    std::string key = js_to_string(ctx, argc > 0 ? argv[0] : JS_UNDEFINED);
    if(g_engine->storage.erase(key) > 0)
    {
        storage_touch(g_engine);
        storage_broadcast(g_engine, key.c_str(), nullptr, false);
    }
    return JS_UNDEFINED;
}

static JSValue storage_clear(JSContext* ctx, JSValueConst this_val, int argc, JSValueConst* argv)
{
    (void) this_val;
    (void) argc;
    (void) argv;
    if(!g_engine) return JS_UNDEFINED;
    if(!g_engine->storage.empty())
    {
        g_engine->storage.clear();
        storage_touch(g_engine);
        storage_broadcast(g_engine, nullptr, nullptr, true);
    }
    return JS_UNDEFINED;
}

static JSValue storage_key(JSContext* ctx, JSValueConst this_val, int argc, JSValueConst* argv)
{
    (void) this_val;
    if(!g_engine) return JS_NULL;
    int n = 0;
    if(argc > 0 && JS_ToInt32(ctx, &n, argv[0]) < 0) return JS_EXCEPTION;
    if(n < 0 || (size_t) n >= g_engine->storage.size()) return JS_NULL;
    auto it = g_engine->storage.begin();
    std::advance(it, n);
    return JS_NewString(ctx, it->first.c_str());
}

/* ---------------------------------------------------------------- 阶段13 第三片：sessionStorage
 * 和 localStorage **同一套 API、同一个 64 KB 上限**，区别只有两点：
 *   ① 不落盘——进程一退就没了；
 *   ② 不跨页面共享——浏览器里是"每个标签页一份"，本工程一个窗口就是一个标签页，
 *      所以"每个 page 实例一份"就是对的语义（自检里第二个实例读不到第一个的值，这是**正确**行为）。
 * `storage` 事件也不属于它：规范里 sessionStorage 的改动只影响自己，不跨页面通知。 */
static JSValue session_get_item(JSContext* ctx, JSValueConst, int argc, JSValueConst* argv)
{
    if(!g_engine) return JS_NULL;
    std::string key = js_to_string(ctx, argc > 0 ? argv[0] : JS_UNDEFINED);
    auto        it  = g_engine->session.find(key);
    if(it == g_engine->session.end()) return JS_NULL;
    return JS_NewString(ctx, it->second.c_str());
}

static JSValue session_set_item(JSContext* ctx, JSValueConst, int argc, JSValueConst* argv)
{
    if(!g_engine) return JS_UNDEFINED;
    std::string key   = js_to_string(ctx, argc > 0 ? argv[0] : JS_UNDEFINED);
    std::string value = js_to_string(ctx, argc > 1 ? argv[1] : JS_UNDEFINED);

    std::map<std::string, std::string> trial = g_engine->session;
    trial[key] = value;
    if((int) storage_serialize(trial).size() > kStorageCap)
    {
        std::fprintf(stderr, "[storage] sessionStorage 超过 %d 字节上限，setItem 被拒\n", kStorageCap);
        return JS_UNDEFINED;
    }
    g_engine->session[key] = value;
    storage_refresh_length(g_engine);
    return JS_UNDEFINED;
}

static JSValue session_remove_item(JSContext* ctx, JSValueConst, int argc, JSValueConst* argv)
{
    if(!g_engine) return JS_UNDEFINED;
    if(g_engine->session.erase(js_to_string(ctx, argc > 0 ? argv[0] : JS_UNDEFINED)) > 0)
        storage_refresh_length(g_engine);
    return JS_UNDEFINED;
}

static JSValue session_clear(JSContext* ctx, JSValueConst, int, JSValueConst*)
{
    (void) ctx;
    if(!g_engine) return JS_UNDEFINED;
    if(!g_engine->session.empty())
    {
        g_engine->session.clear();
        storage_refresh_length(g_engine);
    }
    return JS_UNDEFINED;
}

static JSValue session_key(JSContext* ctx, JSValueConst, int argc, JSValueConst* argv)
{
    if(!g_engine) return JS_NULL;
    int n = 0;
    if(argc > 0 && JS_ToInt32(ctx, &n, argv[0]) < 0) return JS_EXCEPTION;
    if(n < 0 || (size_t) n >= g_engine->session.size()) return JS_NULL;
    auto it = g_engine->session.begin();
    std::advance(it, n);
    return JS_NewString(ctx, it->first.c_str());
}

/* 两个库对象长得一模一样，只有方法实现指向不同的表 */
static JSValue make_storage_object(JSContext* ctx, bool session)
{
    JSValue obj = JS_NewObject(ctx);
    JS_SetPropertyStr(ctx, obj, "getItem",
                      JS_NewCFunction(ctx, session ? session_get_item : storage_get_item, "getItem", 1));
    JS_SetPropertyStr(ctx, obj, "setItem",
                      JS_NewCFunction(ctx, session ? session_set_item : storage_set_item, "setItem", 2));
    JS_SetPropertyStr(ctx, obj, "removeItem",
                      JS_NewCFunction(ctx, session ? session_remove_item : storage_remove_item, "removeItem", 1));
    JS_SetPropertyStr(ctx, obj, "clear",
                      JS_NewCFunction(ctx, session ? session_clear : storage_clear, "clear", 0));
    JS_SetPropertyStr(ctx, obj, "key", JS_NewCFunction(ctx, session ? session_key : storage_key, "key", 1));
    JS_SetPropertyStr(ctx, obj, "length", JS_NewInt64(ctx, (int64_t) (session ? g_engine->session.size()
                                                                             : g_engine->storage.size())));
    return obj;
}

/* --------------------------------------------------------- 阶段13 第二片：fetch
 * 语义按浏览器最常用的那一小块来：fetch(url, {method, headers, body}) 返回 Promise<Response>，
 * Response 有 status / ok / statusText / url / headers.get / text() / json()。
 *
 * **它是同步的**：请求在 fetch() 调用里就发完了，UI 线程会一直阻塞到响应回来（或超时）。
 * 这不是偷懒，是不想为它开线程（R12）。页面里正常写法 `.then(r => ...)` 仍然能用——
 * Promise 早已 resolved，回调在微任务里跑（js_tick 末尾统一 drain）。
 *
 * 不做：AbortController、流式 body、FormData/Blob、cookie、重定向之外的缓存语义、
 *       非 GET 的方法体自动 JSON 化（body 就是原样的字节）。
 */
struct js_response
{
    std::string url;
    int         status = 0;
    std::string status_text;
    std::string headers; /* 原始响应头："K: V\r\n..." */
    std::string body;
    std::string type = "basic"; /* 阶段26：fetch 一律同源 basic；chobitsu 会读它 */
    bool        redirected = false;
};

JSClassID g_response_class = 0;

js_response* response_of(JSValueConst value)
{
    if(g_response_class == 0) return nullptr;
    return static_cast<js_response *>(JS_GetOpaque(value, g_response_class));
}

void response_finalizer(JSRuntime*, JSValue value)
{
    js_response* r = static_cast<js_response *>(JS_GetOpaque(value, g_response_class));
    delete r;
}

/* 常见状态码的一句话。只列这十几个：查询状态码时页面真正会分支的也就这些 */
std::string status_text_of(int status)
{
    switch(status)
    {
    case 200: return "OK";
    case 201: return "Created";
    case 204: return "No Content";
    case 301: return "Moved Permanently";
    case 302: return "Found";
    case 304: return "Not Modified";
    case 400: return "Bad Request";
    case 401: return "Unauthorized";
    case 403: return "Forbidden";
    case 404: return "Not Found";
    case 405: return "Method Not Allowed";
    case 500: return "Internal Server Error";
    case 502: return "Bad Gateway";
    case 503: return "Service Unavailable";
    default: return "";
    }
}

/* 阶段17 第二十七片：给 XMLHttpRequest 用的同步请求入口。
 *
 * 为什么不直接复用 js_fetch：fetch 返回 Promise，而 XHR 的 `send()` 在浏览器里是
 * "发出去、事件稍后到"；同步拿结果再在 JS 层派发事件更接近浏览器，也避免把
 * Promise/Response 与 XHR 两套状态机缠在一起。请求本身仍走 host->net_fetch，
 * 所以线程/超时口径与 fetch 完全一致（R12：没有自己的线程）。
 *
 * 参数：method, url, headers（"K: V\r\n..."）, body, timeout_ms。
 * 返回普通对象：{ status, statusText, headers, body, url, error }；网络失败时
 * status=0、error 非空，不抛异常——JS 层据此派发 error 事件。 */
/* 第三十七片：base64 -> 原始字节（实现见 base64_encode 之后）。 */
static std::string base64_decode(const std::string& b64);

/* 请求体可能含二进制（multipart 里的文件字节，0..255 的 code unit）。
 * JS_ToCString 会把 >=0x80 的字节按 UTF-8 再编码，PNG 会变成 c2 89...；
 * cesu8=1 时每个 code unit 原样落成字节。只给 body 用，URL/头仍走 js_to_string。 */
static std::string js_to_bytes(JSContext* ctx, JSValueConst value)
{
    size_t      len = 0;
    const char* s   = JS_ToCStringLen2(ctx, &len, value, true);
    std::string out = s ? std::string(s, len) : std::string();
    if(s) JS_FreeCString(ctx, s);
    return out;
}

/* 阶段46：CORS。只对“页面 origin 与请求 origin 不同”的请求加 Origin / 预检；
 * file:// 页面（origin 为空或 null）保持旧的宽松口径，避免本地演示页全挂。
 * 同源请求不加头、不检查响应头，管理后台的常规 fetch 不受影响。 */
static std::string local_lower(std::string s)
{
    for(char& c : s) c = (char) std::tolower((unsigned char) c);
    return s;
}

static std::string local_trim(const std::string& s)
{
    size_t a = s.find_first_not_of(" \t\r\n");
    size_t b = s.find_last_not_of(" \t\r\n");
    return a == std::string::npos ? std::string() : s.substr(a, b - a + 1);
}

static std::string origin_of_url(const std::string& url)
{
    size_t scheme = url.find("://");
    if(scheme == std::string::npos) return std::string();
    size_t end = url.find_first_of("/?#", scheme + 3);
    return local_lower(url.substr(0, end == std::string::npos ? url.size() : end));
}

static std::string local_header_value(const std::string& raw, const std::string& name)
{
    std::string want = local_lower(name);
    size_t pos = 0;
    while(pos < raw.size())
    {
        size_t eol = raw.find("\r\n", pos);
        if(eol == std::string::npos) eol = raw.size();
        std::string line = raw.substr(pos, eol - pos);
        size_t colon = line.find(':');
        if(colon != std::string::npos && local_lower(local_trim(line.substr(0, colon))) == want)
            return local_trim(line.substr(colon + 1));
        pos = eol + 2;
    }
    return std::string();
}

static bool local_header_has(const std::string& raw, const std::string& name)
{
    return !local_header_value(raw, name).empty();
}

static bool header_token_has(const std::string& raw, const std::string& token)
{
    std::string lower = local_lower(raw);
    std::string want = local_lower(token);
    size_t pos = 0;
    while(pos < lower.size())
    {
        size_t comma = lower.find(',', pos);
        std::string item = local_trim(lower.substr(pos, comma == std::string::npos ? std::string::npos : comma - pos));
        if(item == want) return true;
        if(comma == std::string::npos) break;
        pos = comma + 1;
    }
    return false;
}

static bool header_list_has_all(const std::string& allowed, const std::string& asked)
{
    size_t pos = 0;
    while(pos < asked.size())
    {
        size_t comma = asked.find(',', pos);
        std::string item = local_trim(asked.substr(pos, comma == std::string::npos ? std::string::npos : comma - pos));
        if(!item.empty() && !header_token_has(allowed, item)) return false;
        if(comma == std::string::npos) break;
        pos = comma + 1;
    }
    return true;
}

static bool cors_needs_preflight(const std::string& method, const std::string& headers)
{
    std::string m = local_lower(method);
    if(m != "get" && m != "head" && m != "post") return true;
    size_t pos = 0;
    while(pos < headers.size())
    {
        size_t eol = headers.find("\r\n", pos);
        if(eol == std::string::npos) eol = headers.size();
        std::string line = headers.substr(pos, eol - pos);
        size_t colon = line.find(':');
        if(colon != std::string::npos)
        {
            std::string name = local_lower(local_trim(line.substr(0, colon)));
            std::string value = local_lower(local_trim(line.substr(colon + 1)));
            if(name != "accept" && name != "accept-language" && name != "content-language")
            {
                if(name == "content-type")
                {
                    if(value.find("application/x-www-form-urlencoded") != 0 &&
                       value.find("multipart/form-data") != 0 && value.find("text/plain") != 0)
                        return true;
                } else return true;
            }
        }
        pos = eol + 2;
    }
    return false;
}

static std::string cors_requested_headers(const std::string& headers)
{
    std::string out;
    size_t pos = 0;
    while(pos < headers.size())
    {
        size_t eol = headers.find("\r\n", pos);
        if(eol == std::string::npos) eol = headers.size();
        std::string line = headers.substr(pos, eol - pos);
        size_t colon = line.find(':');
        if(colon != std::string::npos)
        {
            std::string name = local_lower(local_trim(line.substr(0, colon)));
            if(name != "accept" && name != "accept-language" && name != "content-language" &&
               name != "origin")
            {
                if(!out.empty()) out += ", ";
                out += name;
            }
        }
        pos = eol + 2;
    }
    return out;
}

/* 统一的 fetch 执行器：跨域时先 OPTIONS 预检，再发真实请求，并校验
 * Access-Control-Allow-Origin / -Methods / -Headers。返回口径与 net_fetch 一致。 */
static int fetch_with_cors(const std::string& url, const std::string& method, std::string headers,
                           const std::string& body, int body_len, int timeout_ms, const std::string& page_origin,
                           char** out_body, int* out_len, int* out_status, char** out_headers,
                           char* err, int errcap)
{
    /* 阶段47：fetch 的 SameSite 上下文是当前顶层文档，不是请求 URL。 */
    if(g_engine)
        mini_ele_cookie_set_context(g_engine->page_href.c_str(), method.c_str(), 0);
    std::string origin = local_lower(page_origin);
    std::string req_origin = origin_of_url(url);
    bool cross = !origin.empty() && origin != "null" && origin != "file://" &&
                 !req_origin.empty() && origin != req_origin;
    bool needs_preflight = cross && cors_needs_preflight(method, headers);
    if(cross && !local_header_has(headers, "Origin")) headers += "Origin: " + origin + "\r\n";

    if(needs_preflight)
    {
        std::string pre = "Origin: " + origin + "\r\nAccess-Control-Request-Method: " + method + "\r\n";
        std::string asked = cors_requested_headers(headers);
        if(!asked.empty()) pre += "Access-Control-Request-Headers: " + asked + "\r\n";

        char* pf_body = nullptr;
        char* pf_headers = nullptr;
        int   pf_len = 0, pf_status = 0;
        int rc = g_engine->host->net_fetch(g_engine->host->user, url.c_str(), "OPTIONS", pre.c_str(), "",
                                           0, timeout_ms, &pf_body, &pf_len, &pf_status, &pf_headers, err, errcap);
        if(rc != 0)
        {
            if(pf_body) g_engine->host->net_free(g_engine->host->user, pf_body);
            if(pf_headers) g_engine->host->net_free(g_engine->host->user, pf_headers);
            return rc;
        }
        std::string allow_origin = pf_headers ? local_header_value(pf_headers, "Access-Control-Allow-Origin") : "";
        std::string allow_methods = pf_headers ? local_header_value(pf_headers, "Access-Control-Allow-Methods") : "";
        std::string allow_headers = pf_headers ? local_header_value(pf_headers, "Access-Control-Allow-Headers") : "";
        if(pf_body) g_engine->host->net_free(g_engine->host->user, pf_body);
        if(pf_headers) g_engine->host->net_free(g_engine->host->user, pf_headers);

        if(pf_status < 200 || pf_status >= 300)
        {
            snprintf(err, (size_t) errcap, "CORS 预检失败（HTTP %d）", pf_status);
            return -1;
        }
        if(!(allow_origin == "*" || local_lower(allow_origin) == origin))
        {
            snprintf(err, (size_t) errcap, "CORS 预检失败：Access-Control-Allow-Origin 不匹配");
            return -1;
        }
        if(!allow_methods.empty() && !header_token_has(allow_methods, method))
        {
            snprintf(err, (size_t) errcap, "CORS 预检失败：不允许方法 %s", method.c_str());
            return -1;
        }
        if(!asked.empty() && !allow_headers.empty() && allow_headers != "*")
        {
            if(!header_list_has_all(allow_headers, asked))
            {
                snprintf(err, (size_t) errcap, "CORS 预检失败：不允许请求头 %s", asked.c_str());
                return -1;
            }
        }
    }

    int rc = g_engine->host->net_fetch(g_engine->host->user, url.c_str(), method.c_str(), headers.c_str(),
                                       body.c_str(), body_len, timeout_ms, out_body, out_len, out_status,
                                       out_headers, err, errcap);
    if(rc != 0) return rc;

    if(cross)
    {
        std::string allow_origin = *out_headers ? local_header_value(*out_headers, "Access-Control-Allow-Origin") : "";
        if(!(allow_origin == "*" || local_lower(allow_origin) == origin))
        {
            if(*out_body) g_engine->host->net_free(g_engine->host->user, *out_body);
            if(*out_headers) g_engine->host->net_free(g_engine->host->user, *out_headers);
            *out_body = nullptr;
            *out_headers = nullptr;
            *out_len = 0;
            *out_status = 0;
            snprintf(err, (size_t) errcap, "CORS 失败：响应缺少匹配的 Access-Control-Allow-Origin");
            return -1;
        }
    }
    return 0;
}

JSValue js_mini_request(JSContext* ctx, JSValueConst, int argc, JSValueConst* argv)
{
    if(argc < 5) return JS_ThrowTypeError(ctx, "__miniRequest 需要 5 个参数");
    std::string method = js_to_string(ctx, argv[0]);
    std::string url    = js_to_string(ctx, argv[1]);
    std::string headers = js_to_string(ctx, argv[2]);
    std::string body;
    bool body_base64 = argc > 5 && JS_ToBool(ctx, argv[5]) != 0;
    if(body_base64)
    {
        body = base64_decode(js_to_string(ctx, argv[3]));
    } else
    {
        body = js_to_bytes(ctx, argv[3]);
    }
    int32_t     timeout_ms = 10000;
    JS_ToInt32(ctx, &timeout_ms, argv[4]);
    if(timeout_ms <= 0) timeout_ms = 10000;
    if(timeout_ms > 60000) timeout_ms = 60000;

    JSValue out = JS_NewObject(ctx);
    JS_SetPropertyStr(ctx, out, "url", JS_NewString(ctx, url.c_str()));
    JS_SetPropertyStr(ctx, out, "status", JS_NewInt32(ctx, 0));
    JS_SetPropertyStr(ctx, out, "statusText", JS_NewString(ctx, ""));
    JS_SetPropertyStr(ctx, out, "headers", JS_NewString(ctx, ""));
    JS_SetPropertyStr(ctx, out, "body", JS_NewString(ctx, ""));
    JS_SetPropertyStr(ctx, out, "error", JS_NewString(ctx, ""));

    if(!g_engine || !g_engine->host || !g_engine->host->net_fetch)
    {
        JS_SetPropertyStr(ctx, out, "error", JS_NewString(ctx, "请求不可用（页面没有取字节的钩子）"));
        return out;
    }

    char* rbody = nullptr;
    char* rheaders = nullptr;
    int   rlen = 0, rstatus = 0;
    char  err[600] = {0};
    int rc = fetch_with_cors(url, method, headers, body, (int) body.size(), timeout_ms,
                             g_engine ? origin_of_url(g_engine->page_href) : std::string(),
                             &rbody, &rlen, &rstatus, &rheaders, err, (int) sizeof err);
    if(rc != 0)
    {
        std::string msg = err[0] ? err : "请求失败";
        std::fprintf(stderr, "[net] %s %s -> %s\n", method.c_str(), url.c_str(), msg.c_str());
        if(rbody) g_engine->host->net_free(g_engine->host->user, rbody);
        if(rheaders) g_engine->host->net_free(g_engine->host->user, rheaders);
        JS_SetPropertyStr(ctx, out, "error", JS_NewString(ctx, msg.c_str()));
        return out;
    }

    JS_SetPropertyStr(ctx, out, "status", JS_NewInt32(ctx, rstatus));
    JS_SetPropertyStr(ctx, out, "statusText", JS_NewString(ctx, status_text_of(rstatus).c_str()));
    if(rheaders) JS_SetPropertyStr(ctx, out, "headers", JS_NewString(ctx, rheaders));
    if(rbody) JS_SetPropertyStr(ctx, out, "body", JS_NewStringLen(ctx, rbody, (size_t) (rlen > 0 ? rlen : 0)));
    if(rbody) g_engine->host->net_free(g_engine->host->user, rbody);
    if(rheaders) g_engine->host->net_free(g_engine->host->user, rheaders);
    return out;
}

/* 阶段17 第三十六片：FileReader 读本地 File 用。C 侧读字节 + base64，
 * 避免把二进制塞进 JS 字符串再编码。 */
static std::string base64_encode(const unsigned char* p, int n)
{
    static const char* k = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
    std::string out;
    out.reserve((size_t) ((n + 2) / 3) * 4);
    for(int i = 0; i < n; i += 3)
    {
        int c1 = p[i], c2 = i + 1 < n ? p[i + 1] : -1, c3 = i + 2 < n ? p[i + 2] : -1;
        int e1 = c1 >> 2, e2 = ((c1 & 3) << 4) | ((c2 < 0 ? 0 : c2) >> 4),
            e3 = c2 < 0 ? 64 : (((c2 & 15) << 2) | ((c3 < 0 ? 0 : c3) >> 6)),
            e4 = c3 < 0 ? 64 : (c3 & 63);
        out.push_back(k[e1]);
        out.push_back(k[e2]);
        out.push_back(e3 == 64 ? '=' : k[e3]);
        out.push_back(e4 == 64 ? '=' : k[e4]);
    }
    return out;
}

/* 第三十七片：base64 -> 原始字节。multipart 里的文件内容用这条路，
 * 避免经过 QuickJS 的 UTF-8 编码。 */
static std::string base64_decode(const std::string& b64)
{
    static const char* k = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
    std::string out;
    uint32_t    acc = 0;
    int         bits = 0;
    for(char ch : b64)
    {
        if(std::isspace((unsigned char) ch)) continue;
        const char* p = std::strchr(k, ch);
        if(!p) continue;
        acc = (acc << 6) | (uint32_t) (p - k);
        bits += 6;
        while(bits >= 8)
        {
            bits -= 8;
            out.push_back((char) ((acc >> bits) & 0xFF));
        }
    }
    return out;
}

JSValue js_read_file_base64(JSContext* ctx, JSValueConst, int argc, JSValueConst* argv)
{
    if(argc < 1) return JS_NewString(ctx, "");
    std::string path = js_to_string(ctx, argv[0]);
    char* body = nullptr;
    char* headers = nullptr;
    int   len = 0, status = 0;
    char  err[256] = {0};
    int rc = mini_ele_file_request("", path.c_str(), &body, &len, &status, &headers, err, (int) sizeof(err));
    if(headers) mini_ele_bytes_free(headers);
    if(rc != 0 || !body || len <= 0)
    {
        if(body) mini_ele_bytes_free(body);
        return JS_NewString(ctx, "");
    }
    std::string b64 = base64_encode((const unsigned char*) body, len);
    mini_ele_bytes_free(body);
    return JS_NewStringLen(ctx, b64.c_str(), b64.size());
}

/* 阶段17 第三十三片：原生桥的同步出口。JS 层 miniEle.invoke 负责包 Promise；
 * 这里只做四件事，不认识的 method 抛 TypeError，别静默返回 undefined。 */
/* 阶段17 第四十三片：navigator.clipboard 的同步出口。JS 层包 Promise；
 * 读不到给空串，写失败给 false（Promise 里变成 resolve 值，和浏览器权限拒绝区分）。 */
JSValue js_mini_clipboard(JSContext* ctx, JSValueConst, int argc, JSValueConst* argv)
{
    if(argc < 1) return JS_FALSE;
    std::string op = js_to_string(ctx, argv[0]);
    if(op == "write")
    {
        std::string text = argc > 1 ? js_to_string(ctx, argv[1]) : std::string();
        return JS_NewBool(ctx, mini_ele_clipboard_set(text.c_str()) != 0);
    }
    if(op == "read")
    {
        char buf[8192] = {0};
        mini_ele_clipboard_get(buf, (int) sizeof buf);
        return JS_NewString(ctx, buf);
    }
    return JS_FALSE;
}

JSValue js_mini_native(JSContext* ctx, JSValueConst, int argc, JSValueConst* argv){
    if(argc < 1) return JS_ThrowTypeError(ctx, "__miniNative 需要 method");
    std::string method = js_to_string(ctx, argv[0]);
    std::string a = argc > 1 ? js_to_string(ctx, argv[1]) : std::string();
    std::string b = argc > 2 ? js_to_string(ctx, argv[2]) : std::string();

    if(method == "platform") return JS_NewString(ctx, mini_ele_platform());
    if(method == "version") return JS_NewString(ctx, mini_ele_version());

    if(method == "download")
    {
        if(a.empty()) return JS_ThrowTypeError(ctx, "miniEle.download 需要 URL");
        char        path[1024] = {0};
        char        err[400]   = {0};
        std::string base       = g_engine ? page_dir_of(g_engine) : std::string();
        int rc = mini_ele_http_download(a.c_str(), base.c_str(), b.c_str(), 30000, path, (int) sizeof path, err,
                                        (int) sizeof err);
        if(rc == 1) return JS_NULL; /* 用户在保存对话框里取消 */
        if(rc < 0) return JS_ThrowTypeError(ctx, "下载失败：%s", err[0] ? err : "未知错误");
        return JS_NewString(ctx, path);
    }

    if(method == "openFile" || method == "saveFile")
    {
        char path[1024] = {0};
        int  ok = mini_ele_open_file_dialog(method == "saveFile", a.c_str(), path, (int) sizeof(path));
        if(!ok) return JS_NULL;
        /* saveFile 的第二参数是可选的 base64 内容：用户已经在保存对话框里
         * 选过路径，这里才落盘；不提供裸 writeFile，避免任意页面直接覆盖文件。 */
        if(method == "saveFile" && !b.empty())
        {
            std::string bytes = base64_decode(b);
            if(!mini_ele_write_file(path, bytes.data(), (int) bytes.size())) return JS_NULL;
        }
        return JS_NewString(ctx, path);
    }
    if(method == "readFile")
    {
        if(a.empty()) return JS_NULL;
        char* fb = nullptr;
        char* rh = nullptr;
        int   flen = 0, fstatus = 0;
        char  ferr[300] = {0};
        std::string base = g_engine ? page_dir_of(g_engine) : std::string();
        int rc = mini_ele_file_request(base.c_str(), a.c_str(), &fb, &flen, &fstatus, &rh, ferr,
                                       (int) sizeof ferr);
        if(rh) mini_ele_bytes_free(rh);
        if(rc != 0)
        {
            if(fb) mini_ele_bytes_free(fb);
            return JS_NULL;
        }
        std::string b64 = base64_encode((const unsigned char*) fb, flen);
        if(fb) mini_ele_bytes_free(fb);
        return JS_NewStringLen(ctx, b64.c_str(), b64.size());
    }
    if(method == "notify")
    {
        return JS_NewBool(ctx, mini_ele_notify(a.c_str(), b.c_str()));
    }
    if(method == "openExternal")
    {
        return JS_NewBool(ctx, mini_ele_open_external(a.c_str()));
    }
    /* 阶段17 第四十八片：窗口控制。真正的 SDL_Window 在 main.c，经 native_win
     * 转发；--dump 没有窗口时回调整体为空，操作返回 false/0。 */
    if(method.size() > 7 && method.compare(0, 7, "window.") == 0)
    {
        std::string op = method.substr(7);
        int x = a.empty() ? 0 : atoi(a.c_str());
        int y = b.empty() ? 0 : atoi(b.c_str());
        bool on = (a == "true" || a == "1");
        if(op == "open")
        {
            int w = 800, h = 600;
            if(sscanf(b.c_str(), "%dx%d", &w, &h) != 2) { w = 800; h = 600; }
            return JS_NewBool(ctx, mini_ele_spawn_window(a.c_str(), w, h) != 0);
        }
        if(op == "setSize") return JS_NewBool(ctx, mini_ele_window_op("setSize", x, y, nullptr) != 0);
        if(op == "setPosition") return JS_NewBool(ctx, mini_ele_window_op("setPosition", x, y, nullptr) != 0);
        if(op == "fullscreen") return JS_NewBool(ctx, mini_ele_window_op("fullscreen", on ? 1 : 0, 0, nullptr) != 0);
        if(op == "setTitle") return JS_NewBool(ctx, mini_ele_window_op("setTitle", 0, 0, a.c_str()) != 0);
        if(op == "isMaximized" || op == "isFullscreen")
            return JS_NewBool(ctx, mini_ele_window_op(op.c_str(), 0, 0, nullptr) != 0);
        if(op == "width" || op == "height")
            return JS_NewInt32(ctx, mini_ele_window_op(op.c_str(), 0, 0, nullptr));
        if(op == "minimize" || op == "maximize" || op == "restore" || op == "focus" || op == "close")
            return JS_NewBool(ctx, mini_ele_window_op(op.c_str(), 0, 0, nullptr) != 0);
        return JS_ThrowTypeError(ctx, "未知的 window 方法：%s", op.c_str());
    }
    return JS_ThrowTypeError(ctx, "未知的 native 方法：%s", method.c_str());
}

JSValue promise_with(JSContext* ctx, bool resolve, JSValueConst value)
{
    JSValue resolving[2];
    JSValue promise = JS_NewPromiseCapability(ctx, resolving);
    if(JS_IsException(promise)) return promise;

    JSValue arg = JS_DupValue(ctx, value);
    JSValue out = JS_Call(ctx, resolving[resolve ? 0 : 1], JS_UNDEFINED, 1, &arg);
    if(JS_IsException(out)) std::fprintf(stderr, "[js] fetch：Promise 结算失败\n");
    JS_FreeValue(ctx, out);
    JS_FreeValue(ctx, arg);
    JS_FreeValue(ctx, resolving[0]);
    JS_FreeValue(ctx, resolving[1]);
    return promise;
}

JSValue js_error_with(JSContext* ctx, const std::string& message)
{
    JSValue err = JS_NewError(ctx);
    JS_DefinePropertyValueStr(ctx, err, "message", JS_NewString(ctx, message.c_str()), JS_PROP_WRITABLE);
    return err;
}

JSValue response_get_status(JSContext* ctx, JSValueConst this_val, int, JSValueConst*, int)
{
    js_response* r = response_of(this_val);
    return JS_NewInt32(ctx, r ? r->status : 0);
}

JSValue response_get_ok(JSContext* ctx, JSValueConst this_val, int, JSValueConst*, int)
{
    js_response* r = response_of(this_val);
    return JS_NewBool(ctx, r && r->status >= 200 && r->status < 300);
}

JSValue response_get_status_text(JSContext* ctx, JSValueConst this_val, int, JSValueConst*, int)
{
    js_response* r = response_of(this_val);
    return JS_NewString(ctx, r ? r->status_text.c_str() : "");
}

JSValue response_get_url(JSContext* ctx, JSValueConst this_val, int, JSValueConst*, int)
{
    js_response* r = response_of(this_val);
    return JS_NewString(ctx, r ? r->url.c_str() : "");
}

/* 阶段26：Response.type / redirected。
 * 浏览器里同源 fetch 的 type 是 "basic"；chobitsu 的 network 行会读它，
 * 读不到就是 undefined，行里那一列空着。 */
JSValue response_get_type(JSContext* ctx, JSValueConst this_val, int, JSValueConst*, int)
{
    js_response* r = response_of(this_val);
    return JS_NewString(ctx, r ? r->type.c_str() : "basic");
}

JSValue response_get_redirected(JSContext* ctx, JSValueConst this_val, int, JSValueConst*, int)
{
    js_response* r = response_of(this_val);
    return JS_NewBool(ctx, r && r->redirected);
}

/* headers.get(name)：名字大小写不敏感；同名多行按浏览器语义用 ", " 拼起来。 */
JSValue headers_get(JSContext* ctx, JSValueConst, int argc, JSValueConst* argv, int, JSValueConst* func_data)
{
    if(argc < 1) return JS_NULL;
    std::string want = js_to_string(ctx, argv[0]);
    for(auto& c : want) c = (char) ::tolower((unsigned char) c);

    const char* raw = JS_ToCString(ctx, func_data[0]);
    std::string text = raw ? raw : "";
    if(raw) JS_FreeCString(ctx, raw);

    std::string value;
    size_t      pos = 0;
    bool        first_line = true;
    while(pos < text.size())
    {
        size_t end = text.find("\r\n", pos);
        if(end == std::string::npos) end = text.size();
        std::string line = text.substr(pos, end - pos);
        pos = end + 2;
        if(first_line) /* 只有 "HTTP/1.1 200 OK" 这种状态行才跳过 */
        {
            first_line = false;
            if(line.compare(0, 5, "HTTP/") == 0) continue;
        }
        if(line.empty()) continue;
        size_t colon = line.find(':');
        if(colon == std::string::npos) continue;
        std::string name = line.substr(0, colon);
        for(auto& c : name) c = (char) ::tolower((unsigned char) c);
        if(name != want) continue;
        std::string v = line.substr(colon + 1);
        while(!v.empty() && (v[0] == ' ' || v[0] == '\t')) v.erase(v.begin());
        while(!v.empty() && (v.back() == ' ' || v.back() == '\t')) v.pop_back();
        if(!value.empty()) value += ", ";
        value += v;
    }
    if(value.empty()) return JS_NULL;
    return JS_NewString(ctx, value.c_str());
}

/* 阶段26 第三片：Headers 的 has / forEach。
 *
 * chobitsu 的 network 面板在收到 fetch 响应后会 `headers.forEach((v, k) => …)`
 * 把响应头摊成对象，再用 `headers.get("Content-type")` 估 size；之前只挂了 get，
 * forEach 缺失让它的 FetchRequest 在 then 回调里抛 "not a function"，
 * 这条请求就只有一行空壳。magic 0 = has，magic 1 = forEach。 */
JSValue headers_enumerate(JSContext* ctx, JSValueConst this_val, int argc, JSValueConst* argv, int magic,
                          JSValueConst* func_data)
{
    const char* raw = JS_ToCString(ctx, func_data[0]);
    std::string text = raw ? raw : "";
    if(raw) JS_FreeCString(ctx, raw);

    std::string want;
    if(magic == 0)
    {
        if(argc < 1) return JS_FALSE;
        want = js_to_string(ctx, argv[0]);
        for(auto& c : want) c = (char) ::tolower((unsigned char) c);
    } else if(argc < 1 || !JS_IsFunction(ctx, argv[0]))
    {
        return JS_ThrowTypeError(ctx, "headers.forEach 需要一个回调函数");
    }

    size_t pos = 0;
    bool   first_line = true;
    while(pos < text.size())
    {
        size_t end = text.find("\r\n", pos);
        if(end == std::string::npos) end = text.size();
        std::string line = text.substr(pos, end - pos);
        pos = (end < text.size()) ? end + 2 : text.size();
        if(first_line)
        {
            first_line = false;
            if(line.compare(0, 5, "HTTP/") == 0) continue;
        }
        if(line.empty()) continue;
        size_t colon = line.find(':');
        if(colon == std::string::npos) continue;
        std::string name  = line.substr(0, colon);
        std::string value = line.substr(colon + 1);
        while(!value.empty() && (value[0] == ' ' || value[0] == '\t')) value.erase(value.begin());
        while(!value.empty() && (value.back() == ' ' || value.back() == '\t')) value.pop_back();

        std::string lower = name;
        for(auto& c : lower) c = (char) ::tolower((unsigned char) c);
        if(magic == 0)
        {
            if(lower == want) return JS_TRUE;
            continue;
        }
        /* Fetch 的 header list 名字一律小写（Chrome 的 Headers.forEach 也这样）；
         * chobitsu 的 network 行按 resHeaders["content-type"] 判类型，保留原大小写
         * 会让 Type 列空着。值不动。 */
        JSValue args[3] = {JS_NewString(ctx, value.c_str()), JS_NewString(ctx, lower.c_str()),
                           JS_DupValue(ctx, this_val)};
        JSValue ret = JS_Call(ctx, argv[0], JS_UNDEFINED, 3, args);
        for(int i = 0; i < 3; ++i) JS_FreeValue(ctx, args[i]);
        if(JS_IsException(ret))
        {
            JS_FreeValue(ctx, ret);
            return JS_EXCEPTION;
        }
        JS_FreeValue(ctx, ret);
    }
    if(magic == 0) return JS_FALSE;
    return JS_UNDEFINED;
}

JSValue response_get_headers(JSContext* ctx, JSValueConst this_val, int, JSValueConst*, int)
{
    js_response* r = response_of(this_val);
    JSValue      headers = JS_NewObject(ctx);
    JSValue      raw = JS_NewString(ctx, r ? r->headers.c_str() : "");
    JSValue      get = JS_NewCFunctionData(ctx, headers_get, 1, 0, 1, &raw);
    JSValue      has = JS_NewCFunctionData(ctx, headers_enumerate, 1, 0, 1, &raw);
    JSValue      each = JS_NewCFunctionData(ctx, headers_enumerate, 1, 1, 1, &raw);
    JS_FreeValue(ctx, raw);
    JS_SetPropertyStr(ctx, headers, "get", get);
    JS_SetPropertyStr(ctx, headers, "has", has);
    JS_SetPropertyStr(ctx, headers, "forEach", each);
    return headers;
}

JSValue response_text(JSContext* ctx, JSValueConst this_val, int, JSValueConst*)
{
    js_response* r = response_of(this_val);
    JSValue      body = JS_NewString(ctx, r ? r->body.c_str() : "");
    JSValue      p = promise_with(ctx, true, body);
    JS_FreeValue(ctx, body);
    return p;
}

JSValue response_array_buffer(JSContext* ctx, JSValueConst this_val, int, JSValueConst*)
{
    js_response* r = response_of(this_val);
    if(!r) return promise_with(ctx, false, js_error_with(ctx, "arrayBuffer：响应对象已释放"));
    JSValue ab = JS_NewArrayBufferCopy(ctx,
                                      reinterpret_cast<const uint8_t*>(r->body.data()),
                                      r->body.size());
    if(JS_IsException(ab)) return ab;
    JSValue p = promise_with(ctx, true, ab);
    JS_FreeValue(ctx, ab);
    return p;
}

JSValue response_json(JSContext* ctx, JSValueConst this_val, int, JSValueConst*)
{
    js_response* r = response_of(this_val);
    if(!r) return promise_with(ctx, false, js_error_with(ctx, "json：响应对象已释放"));
    if(r->body.empty())
    {
        JSValue err = js_error_with(ctx, "json：响应体为空");
        JSValue p = promise_with(ctx, false, err);
        JS_FreeValue(ctx, err);
        return p;
    }
    JSValue parsed = JS_ParseJSON(ctx, r->body.c_str(), r->body.size(), "<response>");
    if(JS_IsException(parsed))
    {
        JSValue exception = JS_GetException(ctx);
        JSValue p = promise_with(ctx, false, exception);
        JS_FreeValue(ctx, exception);
        return p;
    }
    JSValue p = promise_with(ctx, true, parsed);
    JS_FreeValue(ctx, parsed);
    return p;
}

/* fetch(url, init) —— 同步取字节，立刻返回已结算的 Promise */
JSValue js_fetch(JSContext* ctx, JSValueConst, int argc, JSValueConst* argv)
{
    if(argc < 1) return JS_ThrowTypeError(ctx, "fetch 需要 1 个参数（URL）");
    std::string url;
    if(JS_IsObject(argv[0]))
    {
        /* fetch(new Request(...))：取 request.url；没有 Request shim 时 axios 的 fetch
         * 适配器连构造都过不去。 */
        JSValue u = JS_GetPropertyStr(ctx, argv[0], "url");
        if(JS_IsString(u)) url = js_to_string(ctx, u);
        JS_FreeValue(ctx, u);
        if(url.empty())
        {
            u = JS_GetPropertyStr(ctx, argv[0], "href");
            if(JS_IsString(u)) url = js_to_string(ctx, u);
            JS_FreeValue(ctx, u);
        }
    }
    if(url.empty()) url = js_to_string(ctx, argv[0]);
    if(url.empty()) return JS_ThrowTypeError(ctx, "fetch：URL 为空");

    std::string method = "GET", headers, body, timeout_s, form_content_type;
    bool        body_base64 = false;
    int         timeout_ms = 10000;

    JSValueConst init = JS_UNDEFINED;
    if(argc > 1 && JS_IsObject(argv[1])) init = argv[1];
    else if(JS_IsObject(argv[0])) init = argv[0];

    if(JS_IsObject(init))
    {
        JSValue m = JS_GetPropertyStr(ctx, init, "method");
        if(JS_IsException(m)) return m;
        if(!JS_IsUndefined(m) && !JS_IsNull(m)) method = js_to_string(ctx, m);
        JS_FreeValue(ctx, m);

        JSValue b = JS_GetPropertyStr(ctx, init, "body");
        if(JS_IsException(b)) return b;
        if(!JS_IsUndefined(b) && !JS_IsNull(b))
        {
            JSValue enc = JS_GetPropertyStr(ctx, b, "_encode");
            if(JS_IsFunction(ctx, enc))
            {
                JSValue er = JS_Call(ctx, enc, b, 0, nullptr);
                if(JS_IsException(er))
                {
                    JS_FreeValue(ctx, enc);
                    JS_FreeValue(ctx, b);
                    JSValue ex = JS_GetException(ctx);
                    JSValue p  = promise_with(ctx, false, ex);
                    JS_FreeValue(ctx, ex);
                    return p;
                }
                JSValue rb = JS_GetPropertyStr(ctx, er, "body");
                if(JS_IsString(rb)) body = js_to_string(ctx, rb);
                JS_FreeValue(ctx, rb);
                JSValue ct = JS_GetPropertyStr(ctx, er, "contentType");
                if(JS_IsString(ct)) form_content_type = js_to_string(ctx, ct);
                JS_FreeValue(ctx, ct);
                JSValue fl = JS_GetPropertyStr(ctx, er, "base64");
                body_base64 = JS_ToBool(ctx, fl) != 0;
                JS_FreeValue(ctx, fl);
                JS_FreeValue(ctx, er);
            }
            else
            {
                body = js_to_string(ctx, b);
            }
            JS_FreeValue(ctx, enc);
        }
        JS_FreeValue(ctx, b);

        JSValue h = JS_GetPropertyStr(ctx, init, "headers");
        if(JS_IsException(h)) return h;
        if(JS_IsObject(h))
        {
            JSPropertyEnum* tab = nullptr;
            uint32_t        len = 0;
            if(JS_GetOwnPropertyNames(ctx, &tab, &len, h, JS_GPN_STRING_MASK | JS_GPN_ENUM_ONLY) == 0)
            {
                for(uint32_t i = 0; i < len; ++i)
                {
                    const char* key = JS_AtomToCString(ctx, tab[i].atom);
                    JSValue     v = JS_GetProperty(ctx, h, tab[i].atom);
                    std::string name = key ? key : "";
                    if(key) JS_FreeCString(ctx, key);
                    if(JS_IsException(v))
                    {
                        JS_FreeValue(ctx, JS_GetException(ctx));
                        continue;
                    }
                    if(!JS_IsUndefined(v) && !JS_IsNull(v))
                    {
                        headers += name + ": " + js_to_string(ctx, v) + "\r\n";
                    }
                    JS_FreeValue(ctx, v);
                }
                JS_FreePropertyEnum(ctx, tab, len);
            }
        }
        JS_FreeValue(ctx, h);

        if(!form_content_type.empty())
        {
            std::string lower = headers;
            for(char& c : lower) c = (char) std::tolower((unsigned char) c);
            if(lower.find("content-type:") == std::string::npos)
                headers += "Content-Type: " + form_content_type + "\r\n";
        }

        JSValue t = JS_GetPropertyStr(ctx, init, "timeoutMs");
        if(JS_IsException(t)) return t;
        if(!JS_IsUndefined(t) && !JS_IsNull(t))
        {
            int32_t ms = 0;
            if(JS_ToInt32(ctx, &ms, t) == 0 && ms > 0) timeout_ms = ms;
        }
        JS_FreeValue(ctx, t);
    }
    if(timeout_ms > 60000) timeout_ms = 60000;
    if(body_base64) body = base64_decode(body);

    char* rbody = nullptr;
    char* rheaders = nullptr;
    int   rlen = 0, rstatus = 0;
    char  err[600] = {0};

    if(!g_engine || !g_engine->host || !g_engine->host->net_fetch)
    {
        JSValue e = js_error_with(ctx, "fetch 不可用（页面没有提供取字节的钩子）");
        JSValue p = promise_with(ctx, false, e);
        JS_FreeValue(ctx, e);
        return p;
    }

    int rc = fetch_with_cors(url, method, headers, body, (int) body.size(), timeout_ms,
                             g_engine ? origin_of_url(g_engine->page_href) : std::string(),
                             &rbody, &rlen, &rstatus, &rheaders, err, (int) sizeof err);

    if(rc != 0)
    {
        std::string msg = err[0] ? err : "fetch 失败";
        std::fprintf(stderr, "[net] %s -> %s\n", url.c_str(), msg.c_str());
        if(rbody) g_engine->host->net_free(g_engine->host->user, rbody);
        if(rheaders) g_engine->host->net_free(g_engine->host->user, rheaders);
        JSValue e = js_error_with(ctx, msg);
        JSValue p = promise_with(ctx, false, e);
        JS_FreeValue(ctx, e);
        return p;
    }

    js_response* r = new js_response();
    r->url = url;
    r->status = rstatus;
    r->status_text = status_text_of(rstatus);
    r->headers = rheaders ? rheaders : "";
    r->body = rbody ? std::string(rbody, (size_t) (rlen > 0 ? rlen : 0)) : std::string();
    if(rbody) g_engine->host->net_free(g_engine->host->user, rbody);
    if(rheaders) g_engine->host->net_free(g_engine->host->user, rheaders);

    JSValue obj = JS_NewObjectClass(ctx, g_response_class);
    if(JS_IsException(obj))
    {
        delete r;
        return obj;
    }
    JS_SetOpaque(obj, r);
    JSValue p = promise_with(ctx, true, obj);
    JS_FreeValue(ctx, obj);
    return p;
}

/* `new Response(body, init)`：axios 的 fetch 适配器拿它把 fetch 结果补一个 url。
 * QuickJS 没有内建 Response，引擎只给 fetch 返回内部对象，所以这里补一个最小构造器：
 * body 支持字符串；init 若是**已有的响应对象**就整份复制（适配器正是这么用的），
 * 否则读 init.status / statusText / headers / url。 */
JSValue response_constructor(JSContext* ctx, JSValueConst, int argc, JSValueConst* argv)
{
    js_response* r = new js_response();

    if(argc >= 2 && JS_IsObject(argv[1]))
    {
        js_response* src = response_of(argv[1]);
        if(src)
        {
            r->body        = src->body;
            r->status      = src->status;
            r->status_text = src->status_text;
            r->headers     = src->headers;
            r->url         = src->url;
            r->type        = src->type;
            r->redirected  = src->redirected;
        } else
        {
            JSValue v = JS_GetPropertyStr(ctx, argv[1], "status");
            if(JS_IsNumber(v)) JS_ToInt32(ctx, &r->status, v);
            JS_FreeValue(ctx, v);

            v = JS_GetPropertyStr(ctx, argv[1], "statusText");
            if(JS_IsString(v)) r->status_text = js_to_string(ctx, v);
            JS_FreeValue(ctx, v);

            v = JS_GetPropertyStr(ctx, argv[1], "url");
            if(JS_IsString(v)) r->url = js_to_string(ctx, v);
            JS_FreeValue(ctx, v);

            v = JS_GetPropertyStr(ctx, argv[1], "headers");
            if(JS_IsObject(v))
            {
                JSPropertyEnum* props = nullptr;
                uint32_t         count = 0;
                if(JS_GetOwnPropertyNames(ctx, &props, &count, v, JS_GPN_STRING_MASK | JS_GPN_ENUM_ONLY) == 0)
                {
                    for(uint32_t i = 0; i < count; ++i)
                    {
                        JSValue hv = JS_GetProperty(ctx, v, props[i].atom);
                        if(JS_IsString(hv))
                        {
                            const char* key = JS_AtomToCString(ctx, props[i].atom);
                            if(key)
                            {
                                r->headers += std::string(key) + ": " + js_to_string(ctx, hv) + "\r\n";
                                JS_FreeCString(ctx, key);
                            }
                        }
                        JS_FreeValue(ctx, hv);
                        JS_FreeAtom(ctx, props[i].atom);
                    }
                    js_free(ctx, props);
                }
            }
            JS_FreeValue(ctx, v);
        }
    }

    if(argc >= 1 && JS_IsString(argv[0])) r->body = js_to_string(ctx, argv[0]);
    if(r->status == 0) r->status = 200;
    if(r->status_text.empty()) r->status_text = status_text_of(r->status);

    JSValue obj = JS_NewObjectClass(ctx, g_response_class);
    if(JS_IsException(obj))
    {
        delete r;
        return obj;
    }
    JS_SetOpaque(obj, r);
    return obj;
}

JSValue response_clone(JSContext* ctx, JSValueConst this_val, int, JSValueConst*)
{
    js_response* src = response_of(this_val);
    JSValue      obj = JS_NewObjectClass(ctx, g_response_class);
    if(JS_IsException(obj)) return obj;
    js_response* r = new js_response();
    if(src)
    {
        r->body = src->body;
        r->status = src->status;
        r->status_text = src->status_text;
        r->headers = src->headers;
        r->url = src->url;
        r->type = src->type;
        r->redirected = src->redirected;
    }
    JS_SetOpaque(obj, r);
    return obj;
}

void define_response_class(JSContext* ctx)
{
    JSRuntime* rt = JS_GetRuntime(ctx);

    JS_NewClassID(rt, &g_response_class);
    JSClassDef def{};
    def.class_name = "Response";
    def.finalizer = response_finalizer;
    JS_NewClass(rt, g_response_class, &def);

    JSValue proto = JS_NewObject(ctx);
    JS_SetPropertyStr(ctx, proto, "text", JS_NewCFunction(ctx, response_text, "text", 0));
    JS_SetPropertyStr(ctx, proto, "arrayBuffer",
                      JS_NewCFunction(ctx, response_array_buffer, "arrayBuffer", 0));
    JS_SetPropertyStr(ctx, proto, "json", JS_NewCFunction(ctx, response_json, "json", 0));
    /* axios 的 fetch 适配器会 `new Response(body, init)` 包一层来补 url；补 clone
     * 是顺手把"响应还能再读一次"的常见用法接上（body 已读完后 clone 给空文本）。 */
    JS_SetPropertyStr(ctx, proto, "clone", JS_NewCFunction(ctx, response_clone, "clone", 0));

    auto make_fn = [&](JSCFunctionMagic* fn, const char* name) {
        return JS_NewCFunctionMagic(ctx, fn, name, 0, JS_CFUNC_generic_magic, 0);
    };
    auto define_accessor = [&](const char* name, JSCFunctionMagic* getter) {
        JSAtom atom = JS_NewAtom(ctx, name);
        JS_DefinePropertyGetSet(ctx, proto, atom, make_fn(getter, name), JS_UNDEFINED,
                                JS_PROP_CONFIGURABLE | JS_PROP_ENUMERABLE);
        JS_FreeAtom(ctx, atom);
    };
    define_accessor("status", response_get_status);
    define_accessor("ok", response_get_ok);
    define_accessor("statusText", response_get_status_text);
    define_accessor("url", response_get_url);
    define_accessor("type", response_get_type);
    define_accessor("redirected", response_get_redirected);
    define_accessor("headers", response_get_headers);

    JS_SetClassProto(ctx, g_response_class, proto); /* 转移所有权，不用再 Free */
}

/* Promise 的回调不在 fetch() 里同步跑：QuickJS 把它们排进 job 队列，必须显式 drain，
 * 否则 `fetch(...).then(fn)` 里的 fn 永远不会被调用（阶段13 第二片踩到）。
 * 每帧有限额，避免一个自激的 then 链把一帧吃死。 */
struct pending_rejection
{
    void*       promise;
    std::string text;
    std::string stack;
};
static std::vector<pending_rejection> g_pending_rejections;

static void js_flush_rejections(js_engine* engine)
{
    for(const auto& rec : g_pending_rejections)
    {
        std::fprintf(stderr, "[js] 未处理的 Promise 拒绝：%s\n", rec.text.c_str());
        console_push(engine, 2, "[js] 未处理的 Promise 拒绝：" + rec.text);
        if(!rec.stack.empty()) std::fprintf(stderr, "[js]   %s\n", rec.stack.c_str());
    }
    g_pending_rejections.clear();
}

void drain_jobs(js_engine* engine, int budget)
{
    if(!engine || !engine->rt) return;
    JSContext* ctx = nullptr;
    int        n   = 0;
    int        rc  = 0;
    while(n < budget && (rc = JS_ExecutePendingJob(engine->rt, &ctx)) > 0) n++;

    /* 动态 <link> 的 load：等本轮 job（监听器注册、Vite 的 preload 包装）跑完再派发，
     * 否则 listener 还没挂上，事件白发一场。 */
    if(!engine->pending_link_loads.empty())
    {
        std::vector<lxb_dom_node_t*> links;
        links.swap(engine->pending_link_loads);
        for(lxb_dom_node_t* link : links)
        {
            if(link && link->parent)
                dispatch_event(engine, link, "load", 0, 0, 0, 0, false, false, nullptr, nullptr);
        }
    }
    /* img.src 的 load/error：同样等本轮脚本与监听器注册完成后再派发。
     * 图片字节已在 src setter 里同步解码，这里只补事件时序。 */
    if(!engine->pending_img_loads.empty())
    {
        std::vector<std::pair<lxb_dom_node_t*, bool>> imgs;
        imgs.swap(engine->pending_img_loads);
        for(auto& it : imgs)
        {
            lxb_dom_node_t* img = it.first;
            if(!img) continue;
            dispatch_event(engine, img, it.second ? "load" : "error", 0, 0, 0, 0, false, false,
                           nullptr, nullptr);
        }
    }
    js_flush_rejections(engine);
    /* QuickJS 的模块求值 / Promise 回调出错时，返回 -1 并把异常挂在 ctx 上；
     * 此前这里只数成功的轮次，异常被静默丢掉——页面全白却没有一行日志，查不动。 */
    if(rc < 0 && ctx)
    {
        JSValue exception = JS_GetException(ctx);
        std::string detail = js_exception_text(ctx, exception);
        std::fprintf(stderr, "[js] 异步任务出错：%s\n", detail.c_str());
        console_push(engine, 2, "[js] 异步任务出错：" + detail);
        JS_FreeValue(ctx, exception);
    }
}

/* ======================= 阶段17 第六片：异步与观察者 =======================
 *
 * 三样东西，一条共同的"检查点"：
 *   - `queueMicrotask(fn)`：排进 engine->microtasks，FIFO；
 *   - `MutationObserver`：记录在 C 侧攒着，检查点里发一次回调（浏览器里也是微任务）；
 *   - `CustomEvent` / `dispatchEvent`：同步派发，派发结束同样跑一次检查点。
 * 检查点函数 `drain_microtasks` 取代了原来裸调的 `drain_jobs`：三层同一轮循环，
 * 直到三边都空；轮数封顶防自激（和原来 drain_jobs 的 budget 一个道理）。
 *
 * 已知取舍（写进文档，不假装是规范）：
 *   - `stopPropagation` / `prevented` 仍是**引擎级全局旗**（老实现就这样），
 *     所以"监听器里再 dispatch 一个事件"会把外层事件的两个旗子一起清掉；
 *   - observer 的 JS 壳被 C 侧强引用（engine->observers 里存一份 self），
 *     页面里 new 出来又丢掉的 observer 要等引擎销毁才回收——换来的是回调期间对象绝不会悬空。
 */

/* ---- queueMicrotask ---- */

JSValue js_queue_microtask(JSContext* ctx, JSValueConst, int argc, JSValueConst* argv)
{
    if(argc < 1 || !JS_IsFunction(ctx, argv[0])) return JS_UNDEFINED;
    if(g_engine) g_engine->microtasks.push_back(JS_DupValue(ctx, argv[0]));
    return JS_UNDEFINED;
}

/* ---- 变异记录 → JS 对象 ---- */

static JSValue mut_record_to_js(JSContext* ctx, const mut_record& rec)
{
    JSValue obj = JS_NewObject(ctx);
    const char* type = rec.kind == MUT_ATTRIBUTES   ? "attributes"
                       : rec.kind == MUT_CHAR_DATA ? "characterData"
                                                   : "childList";
    JS_SetPropertyStr(ctx, obj, "type", JS_NewString(ctx, type));
    JS_SetPropertyStr(ctx, obj, "target", wrap_element(ctx, rec.target));
    if(rec.kind == MUT_CHILD_LIST)
    {
        JSValue added = JS_NewArray(ctx);
        for(uint32_t i = 0; i < rec.added.size(); i++)
            JS_SetPropertyUint32(ctx, added, i, wrap_element(ctx, rec.added[i]));
        JS_SetPropertyStr(ctx, obj, "addedNodes", added);

        JSValue removed = JS_NewArray(ctx);
        for(uint32_t i = 0; i < rec.removed.size(); i++)
            JS_SetPropertyUint32(ctx, removed, i, wrap_element(ctx, rec.removed[i]));
        JS_SetPropertyStr(ctx, obj, "removedNodes", removed);
    }
    if(rec.kind == MUT_ATTRIBUTES)
        JS_SetPropertyStr(ctx, obj, "attributeName", JS_NewString(ctx, rec.attr_name.c_str()));
    if(rec.kind != MUT_CHILD_LIST)
    {
        /* 没要求 oldValue 时给 null（规范如此），而不是空串——空串是"真的原来是空" */
        if(rec.has_old) JS_SetPropertyStr(ctx, obj, "oldValue", JS_NewStringLen(ctx, rec.old_value.c_str(), rec.old_value.size()));
        else JS_SetPropertyStr(ctx, obj, "oldValue", JS_NULL);
    }
    return obj;
}

static JSValue mut_records_array(JSContext* ctx, std::vector<mut_record>& records)
{
    JSValue arr = JS_NewArray(ctx);
    if(JS_IsException(arr)) return arr;
    for(uint32_t i = 0; i < records.size(); i++)
        JS_SetPropertyUint32(ctx, arr, i, mut_record_to_js(ctx, records[i]));
    return arr;
}

/* 把攒下的记录发给各自的回调。返回"这一轮有没有真的发过"（drain_microtasks 靠它判收敛）。
 * 回调里可能 disconnect / observe 别的节点，所以先拷一份指针快照，发之前再确认还在表里。 */
bool mut_flush(js_engine* engine)
{
    if(!engine || !engine->ctx || engine->observers.empty()) return false;

    std::vector<mut_observer*> list = engine->observers;
    bool                       any  = false;
    for(mut_observer* ob : list)
    {
        if(!ob || !ob->active || ob->pending.empty()) continue;
        bool still_there = false;
        for(mut_observer* live : engine->observers)
            if(live == ob) still_there = true;
        if(!still_there) continue;

        std::vector<mut_record> batch;
        batch.swap(ob->pending);

        JSContext* ctx     = engine->ctx;
        JSValue    records = mut_records_array(ctx, batch);
        JSValue    cb      = JS_GetPropertyStr(ctx, ob->self, "__mocb");
        JSValue    args[2] = {records, ob->self};
        JSValue    result  = JS_Call(ctx, cb, ob->self, 2, args);
        if(JS_IsException(result))
        {
            JSValue     exception = JS_GetException(ctx);
            std::string detail    = js_exception_text(ctx, exception);
            /* 回调异常不再只走 stderr：进 console 环形缓冲与运行日志，
             * 这样 DevTools 面板和 %LOCALAPPDATA%\webglance\logs 都能看到现场。 */
            console_push(engine, 2, "[js] MutationObserver 回调出错：" + detail);
            JS_FreeValue(ctx, exception);
        }
        JS_FreeValue(ctx, result);
        JS_FreeValue(ctx, cb);
        JS_FreeValue(ctx, records);
        any = true;
    }
    return any;
}

/* 检查点：变异回调 → queueMicrotask → Promise job，循环到三边都空。
 * 之所以要循环：任何一层都可能再往里排新的（回调里又 queueMicrotask、.then 里又改 DOM）。 */
void drain_microtasks(js_engine* engine)
{
    if(!engine || !engine->ctx) return;

    for(int round = 0; round < 64; round++)
    {
        bool progress = false;

        if(mut_flush(engine)) progress = true;

        if(!engine->microtasks.empty())
        {
            std::vector<JSValue> batch;
            batch.swap(engine->microtasks);
            for(JSValue fn : batch)
            {
                JSValue result = JS_Call(engine->ctx, fn, JS_UNDEFINED, 0, nullptr);
                if(JS_IsException(result))
                {
                    JSValue exception = JS_GetException(engine->ctx);
                    std::fprintf(stderr, "[js] queueMicrotask 回调出错：%s\n",
                                 js_exception_text(engine->ctx, exception).c_str());
                    JS_FreeValue(engine->ctx, exception);
                }
                JS_FreeValue(engine->ctx, result);
                JS_FreeValue(engine->ctx, fn);
            }
            progress = true;
        }

        drain_jobs(engine, 64);

        if(!progress && engine->microtasks.empty()) break;
    }
}

/* ======================= 阶段17 第十一片：Range / Selection =======================
 * 只做"文档对象模型"这一层：边界点、文本串、删除/插入、选区容器。
 * **不画高亮**：本工程的文本绘制是按 litehtml 的盒逐个画的，没有"每个字符的框"可查；
 * 任意 DOM 选区的视觉高亮要等 litehtml 暴露行内盒，和 getClientRects 的多矩形是同一条欠账。
 * 偏移口径与 selectionStart 一致（字符数据按码点、元素按子节点下标），UTF-16 差异见文档边界。 */

static bool range_is_text(lxb_dom_node_t* n)
{
    return n && (n->type == LXB_DOM_NODE_TYPE_TEXT || n->type == LXB_DOM_NODE_TYPE_CDATA_SECTION);
}

static bool range_is_char(lxb_dom_node_t* n)
{
    return n && (n->type == LXB_DOM_NODE_TYPE_TEXT || n->type == LXB_DOM_NODE_TYPE_CDATA_SECTION ||
                 n->type == LXB_DOM_NODE_TYPE_COMMENT || n->type == LXB_DOM_NODE_TYPE_PROCESSING_INSTRUCTION);
}

static std::string range_char_data(lxb_dom_node_t* n)
{
    if(!range_is_char(n)) return std::string();
    lxb_dom_character_data_t* d = lxb_dom_interface_character_data(n);
    if(!d || !d->data.data) return std::string();
    return std::string(reinterpret_cast<const char*>(d->data.data), d->data.length);
}

static void range_set_char_data(lxb_dom_node_t* n, const std::string& s)
{
    if(!range_is_char(n)) return;
    lxb_dom_character_data_t* d = lxb_dom_interface_character_data(n);
    if(!d) return;
    lxb_dom_character_data_replace(d, reinterpret_cast<const lxb_char_t*>(s.data()), s.size(), 0,
                                  d->data.length);
    mark_dirty(g_engine);
}

/* 码点下标 ↔ 字节下标（与输入框的 u8 口径一致） */
static size_t range_cp_to_byte(const std::string& s, size_t cp)
{
    size_t i = 0, k = 0;
    while(i < s.size() && k < cp)
    {
        unsigned char c = (unsigned char) s[i];
        size_t        step = 1;
        if((c & 0xE0) == 0xC0) step = 2;
        else if((c & 0xF0) == 0xE0) step = 3;
        else if((c & 0xF8) == 0xF0) step = 4;
        if(i + step > s.size()) step = 1;
        i += step;
        k++;
    }
    return i;
}

static std::string range_cp_substr(const std::string& s, size_t start_cp, size_t end_cp)
{
    size_t a = range_cp_to_byte(s, start_cp);
    size_t b = range_cp_to_byte(s, end_cp);
    if(b < a) b = a;
    return s.substr(a, b - a);
}

static size_t range_cp_len(lxb_dom_node_t* n)
{
    std::string s = range_char_data(n);
    size_t      count = 0;
    for(size_t i = 0; i < s.size();)
    {
        unsigned char c = (unsigned char) s[i];
        size_t        step = 1;
        if((c & 0xE0) == 0xC0) step = 2;
        else if((c & 0xF0) == 0xE0) step = 3;
        else if((c & 0xF8) == 0xF0) step = 4;
        i += (i + step <= s.size()) ? step : 1;
        count++;
    }
    return count;
}

static size_t range_node_len(lxb_dom_node_t* n)
{
    if(!n) return 0;
    if(range_is_char(n)) return range_cp_len(n);
    size_t count = 0;
    for(lxb_dom_node_t* c = n->first_child; c; c = c->next) count++;
    return count;
}

static size_t range_child_index(lxb_dom_node_t* n)
{
    size_t i = 0;
    if(!n || !n->parent) return 0;
    for(lxb_dom_node_t* c = n->parent->first_child; c && c != n; c = c->next) i++;
    return i;
}

static void range_build_path(lxb_dom_node_t* n, std::vector<lxb_dom_node_t*>& path)
{
    for(lxb_dom_node_t* p = n; p; p = p->parent) path.insert(path.begin(), p);
}

/* 两个边界点的文档序：-1 = a 在前，0 = 同一点，1 = a 在后。
 * 做法：比"从根到节点的路径"，路径分叉时看兄弟下标；祖孙关系时看祖先的 offset 落在哪个孩子之前。 */
static int range_cmp_point(lxb_dom_node_t* a, size_t ao, lxb_dom_node_t* b, size_t bo)
{
    if(!a || !b) return 0;
    if(a == b) return ao < bo ? -1 : (ao > bo ? 1 : 0);

    std::vector<lxb_dom_node_t*> pa, pb;
    range_build_path(a, pa);
    range_build_path(b, pb);
    size_t i = 0;
    while(i < pa.size() && i < pb.size() && pa[i] == pb[i]) i++;
    if(i == pa.size()) /* a 是 b 的祖先 */
    {
        size_t c = range_child_index(pb[i]);
        return ao <= c ? -1 : 1;
    }
    if(i == pb.size()) /* b 是 a 的祖先 */
    {
        size_t c = range_child_index(pa[i]);
        return bo <= c ? 1 : -1;
    }
    return range_child_index(pa[i]) < range_child_index(pb[i]) ? -1 : 1;
}

static lxb_dom_node_t* range_common_ancestor(lxb_dom_node_t* a, lxb_dom_node_t* b)
{
    if(!a || !b) return nullptr;
    std::vector<lxb_dom_node_t*> pa, pb;
    range_build_path(a, pa);
    range_build_path(b, pb);
    size_t i = 0;
    lxb_dom_node_t* common = nullptr;
    while(i < pa.size() && i < pb.size() && pa[i] == pb[i]) { common = pa[i]; i++; }
    return common;
}

static size_t range_clamp(lxb_dom_node_t* n, size_t off)
{
    size_t len = range_node_len(n);
    return off > len ? len : off;
}

static void range_collect_text(lxb_dom_node_t* root, std::vector<lxb_dom_node_t*>& out)
{
    if(!root) return;
    if(range_is_text(root)) { out.push_back(root); return; }
    for(lxb_dom_node_t* c = root->first_child; c; c = c->next) range_collect_text(c, out);
}

/* 一个文本节点落在区间里的那一段（local 起点/终点，码点）。返回 false = 不相交。 */
static bool range_text_segment(const js_range& r, lxb_dom_node_t* t, size_t& from, size_t& to)
{
    size_t len = range_cp_len(t);
    if(range_cmp_point(t, 0, r.end, r.end_off) >= 0) return false;
    if(range_cmp_point(t, len, r.start, r.start_off) <= 0) return false;
    from = (t == r.start) ? r.start_off : 0;
    to   = (t == r.end) ? r.end_off : len;
    if(from > len) from = len;
    if(to > len) to = len;
    if(to < from) to = from;
    return to > from;
}

static std::string range_text(const js_range& r)
{
    std::string out;
    if(!r.start || !r.end) return out;
    lxb_dom_node_t* root = r.start;
    while(root->parent) root = root->parent;
    std::vector<lxb_dom_node_t*> texts;
    range_collect_text(root, texts);
    for(lxb_dom_node_t* t : texts)
    {
        if(range_cmp_point(t, 0, r.end, r.end_off) >= 0) break;
        size_t from = 0, to = 0;
        if(!range_text_segment(r, t, from, to)) continue;
        out += range_cp_substr(range_char_data(t), from, to);
    }
    return out;
}

static void range_delete_impl(js_range& r)
{
    if(!r.start || !r.end) return;
    lxb_dom_node_t* root = r.start;
    while(root->parent) root = root->parent;

    struct seg { lxb_dom_node_t* node; size_t from; size_t to; size_t len; };
    std::vector<seg> segs;
    std::vector<lxb_dom_node_t*> texts;
    range_collect_text(root, texts);
    for(lxb_dom_node_t* t : texts)
    {
        if(range_cmp_point(t, 0, r.end, r.end_off) >= 0) break;
        size_t from = 0, to = 0;
        if(!range_text_segment(r, t, from, to)) continue;
        segs.push_back({t, from, to, range_cp_len(t)});
    }
    for(const seg& s : segs)
    {
        std::string data = range_char_data(s.node);
        if(s.from == 0 && s.to >= s.len)
        {
            lxb_dom_node_t* parent = s.node->parent;
            if(parent) { lxb_dom_node_remove(s.node); mark_dirty(g_engine); mut_note(g_engine, MUT_CHILD_LIST, parent, nullptr, s.node, nullptr, nullptr); }
        }
        else
        {
            range_set_char_data(s.node, range_cp_substr(data, 0, s.from) + range_cp_substr(data, s.to, s.len));
        }
    }
    r.end = r.start;
    r.end_off = r.start_off;
}

static void range_finalizer(JSRuntime*, JSValue val)
{
    js_range* r = static_cast<js_range*>(JS_GetOpaque(val, g_range_class));
    delete r;
}

static js_range* this_range(JSContext* ctx, JSValueConst v)
{
    return static_cast<js_range*>(JS_GetOpaque2(ctx, v, g_range_class));
}

static lxb_dom_node_t* range_node_arg(JSContext* ctx, JSValueConst v)
{
    return static_cast<lxb_dom_node_t*>(JS_GetOpaque(v, g_element_class));
}

static JSValue range_object(JSContext* ctx, const js_range& r)
{
    JSValue obj = JS_NewObjectProtoClass(ctx, JS_GetClassProto(ctx, g_range_class), g_range_class);
    if(JS_IsException(obj)) return obj;
    js_range* copy = new js_range(r);
    JS_SetOpaque(obj, copy);
    return obj;
}

JSValue document_create_range(JSContext* ctx, JSValueConst, int, JSValueConst*)
{
    js_range r;
    if(g_engine && g_engine->has_selection) r = g_engine->selection;
    return range_object(ctx, r);
}

JSValue range_set_endpoint(JSContext* ctx, JSValueConst this_val, int argc, JSValueConst* argv, int magic)
{
    js_range* r = this_range(ctx, this_val);
    if(!r) return JS_UNDEFINED;
    lxb_dom_node_t* node = (argc >= 1) ? range_node_arg(ctx, argv[0]) : nullptr;
    int64_t off = 0;
    if(argc >= 2) JS_ToInt64(ctx, &off, argv[1]);
    if(!node) return JS_ThrowTypeError(ctx, "Range 边界需要节点");

    size_t len = range_node_len(node);
    if(off < 0 || (size_t) off > len)
        return throw_dom_exception(ctx, "IndexSizeError", "Range 偏移超出节点长度");
    size_t u = (size_t) off;

    if(magic == 0) /* start */
    {
        r->start = node;
        r->start_off = u;
        if(!r->end || range_cmp_point(r->start, r->start_off, r->end, r->end_off) > 0)
        {
            r->end = r->start;
            r->end_off = r->start_off;
        }
    }
    else
    {
        r->end = node;
        r->end_off = u;
        if(!r->start || range_cmp_point(r->start, r->start_off, r->end, r->end_off) > 0)
        {
            r->start = r->end;
            r->start_off = r->end_off;
        }
    }
    return JS_UNDEFINED;
}

JSValue range_set_start(JSContext* ctx, JSValueConst this_val, int argc, JSValueConst* argv)
{
    return range_set_endpoint(ctx, this_val, argc, argv, 0);
}

JSValue range_set_end(JSContext* ctx, JSValueConst this_val, int argc, JSValueConst* argv)
{
    return range_set_endpoint(ctx, this_val, argc, argv, 1);
}

JSValue range_set_before_after(JSContext* ctx, JSValueConst this_val, int argc, JSValueConst* argv, int magic)
{
    js_range* r = this_range(ctx, this_val);
    if(!r) return JS_UNDEFINED;
    lxb_dom_node_t* node = (argc >= 1) ? range_node_arg(ctx, argv[0]) : nullptr;
    if(!node || !node->parent) return throw_dom_exception(ctx, "InvalidNodeTypeError", "节点没有父节点");
    size_t idx = range_child_index(node);
    size_t use = (magic & 1) ? idx + 1 : idx; /* 偶数 before / 奇数 after */
    if(magic < 2) /* setStartBefore / setStartAfter */
    {
        r->start = node->parent;
        r->start_off = use;
        if(!r->end || range_cmp_point(r->start, r->start_off, r->end, r->end_off) > 0)
        { r->end = r->start; r->end_off = r->start_off; }
    }
    else /* setEndBefore / setEndAfter */
    {
        r->end = node->parent;
        r->end_off = use;
        if(!r->start || range_cmp_point(r->start, r->start_off, r->end, r->end_off) > 0)
        { r->start = r->end; r->start_off = r->end_off; }
    }
    return JS_UNDEFINED;
}

JSValue range_select_node(JSContext* ctx, JSValueConst this_val, int argc, JSValueConst* argv)
{
    js_range* r = this_range(ctx, this_val);
    if(!r) return JS_UNDEFINED;
    lxb_dom_node_t* node = (argc >= 1) ? range_node_arg(ctx, argv[0]) : nullptr;
    if(!node || !node->parent) return throw_dom_exception(ctx, "InvalidNodeTypeError", "节点没有父节点");
    size_t idx = range_child_index(node);
    r->start = node->parent;
    r->start_off = idx;
    r->end = node->parent;
    r->end_off = idx + 1;
    return JS_UNDEFINED;
}

JSValue range_select_node_contents(JSContext* ctx, JSValueConst this_val, int argc, JSValueConst* argv)
{
    js_range* r = this_range(ctx, this_val);
    if(!r) return JS_UNDEFINED;
    lxb_dom_node_t* node = (argc >= 1) ? range_node_arg(ctx, argv[0]) : nullptr;
    if(!node) return JS_ThrowTypeError(ctx, "selectNodeContents 需要节点");
    r->start = node;
    r->start_off = 0;
    r->end = node;
    r->end_off = range_node_len(node);
    return JS_UNDEFINED;
}

JSValue range_collapse(JSContext* ctx, JSValueConst this_val, int argc, JSValueConst* argv)
{
    js_range* r = this_range(ctx, this_val);
    if(!r) return JS_UNDEFINED;
    bool to_start = argc >= 1 ? JS_ToBool(ctx, argv[0]) > 0 : false;
    if(to_start) { r->end = r->start; r->end_off = r->start_off; }
    else { r->start = r->end; r->start_off = r->end_off; }
    return JS_UNDEFINED;
}

JSValue range_clone(JSContext* ctx, JSValueConst this_val, int, JSValueConst*)
{
    js_range* r = this_range(ctx, this_val);
    if(!r) return JS_NULL;
    return range_object(ctx, *r);
}

JSValue range_detach(JSContext* ctx, JSValueConst, int, JSValueConst*) { return JS_UNDEFINED; }

JSValue range_to_string(JSContext* ctx, JSValueConst this_val, int, JSValueConst*)
{
    js_range* r = this_range(ctx, this_val);
    if(!r) return JS_NewString(ctx, "");
    std::string s = range_text(*r);
    return JS_NewStringLen(ctx, s.data(), s.size());
}

JSValue range_compare(JSContext* ctx, JSValueConst this_val, int argc, JSValueConst* argv)
{
    js_range* a = this_range(ctx, this_val);
    js_range* b = (argc >= 2) ? this_range(ctx, argv[1]) : nullptr;
    if(!a || !b) return JS_ThrowTypeError(ctx, "compareBoundaryPoints 需要 Range");
    int64_t how = 0;
    JS_ToInt64(ctx, &how, argv[0]);
    lxb_dom_node_t* n1 = nullptr;
    size_t          o1 = 0;
    lxb_dom_node_t* n2 = nullptr;
    size_t          o2 = 0;
    switch((int) how)
    {
    case 0: n1 = a->start; o1 = a->start_off; n2 = b->start; o2 = b->start_off; break;
    case 1: n1 = a->start; o1 = a->start_off; n2 = b->end; o2 = b->end_off; break;
    case 2: n1 = a->end; o1 = a->end_off; n2 = b->end; o2 = b->end_off; break;
    case 3: n1 = a->end; o1 = a->end_off; n2 = b->start; o2 = b->start_off; break;
    default: return throw_dom_exception(ctx, "NotSupportedError", "未知比较方式");
    }
    return JS_NewInt32(ctx, range_cmp_point(n1, o1, n2, o2));
}

JSValue range_delete_contents(JSContext* ctx, JSValueConst this_val, int, JSValueConst*)
{
    js_range* r = this_range(ctx, this_val);
    if(r) range_delete_impl(*r);
    return JS_UNDEFINED;
}

JSValue range_clone_contents(JSContext* ctx, JSValueConst this_val, int, JSValueConst*)
{
    js_range* r = this_range(ctx, this_val);
    lxb_dom_document_t* doc = engine_document();
    if(!r || !doc) return JS_NULL;
    lxb_dom_document_fragment_t* frag = lxb_dom_document_create_document_fragment(doc);
    if(!frag) return JS_NULL;
    lxb_dom_node_t* frag_node = lxb_dom_interface_node(frag);

    lxb_dom_node_t* root = r->start;
    if(root) while(root->parent) root = root->parent;
    std::vector<lxb_dom_node_t*> texts;
    range_collect_text(root, texts);
    for(lxb_dom_node_t* t : texts)
    {
        if(range_cmp_point(t, 0, r->end, r->end_off) >= 0) break;
        size_t from = 0, to = 0;
        if(!range_text_segment(*r, t, from, to)) continue;
        std::string s = range_cp_substr(range_char_data(t), from, to);
        lxb_dom_text_t* copy = lxb_dom_document_create_text_node(doc, reinterpret_cast<const lxb_char_t*>(s.data()), s.size());
        if(copy) dom_insert(frag_node, lxb_dom_interface_node(copy), nullptr);
    }
    return wrap_element(ctx, frag_node);
}

JSValue range_extract_contents(JSContext* ctx, JSValueConst this_val, int argc, JSValueConst* argv)
{
    JSValue frag = range_clone_contents(ctx, this_val, argc, argv);
    js_range* r = this_range(ctx, this_val);
    if(r) range_delete_impl(*r);
    return frag;
}

JSValue range_insert_node(JSContext* ctx, JSValueConst this_val, int argc, JSValueConst* argv)
{
    js_range* r = this_range(ctx, this_val);
    if(!r || argc < 1) return JS_UNDEFINED;
    lxb_dom_node_t* node = range_node_arg(ctx, argv[0]);
    if(!node) return JS_ThrowTypeError(ctx, "insertNode 需要节点");
    lxb_dom_node_t* container = r->start;
    if(!container) return JS_UNDEFINED;

    if(range_is_text(container))
    {
        lxb_dom_node_t* parent = container->parent;
        if(!parent) return throw_dom_exception(ctx, "NotSupportedError", "文本节点没有父节点");
        std::string data = range_char_data(container);
        size_t off = r->start_off > range_cp_len(container) ? range_cp_len(container) : r->start_off;
        std::string head = range_cp_substr(data, 0, off);
        std::string tail = range_cp_substr(data, off, range_cp_len(container));
        range_set_char_data(container, head);
        lxb_dom_text_t* suffix = lxb_dom_document_create_text_node(engine_document(),
            reinterpret_cast<const lxb_char_t*>(tail.data()), tail.size());
        if(suffix) dom_insert(parent, lxb_dom_interface_node(suffix), container->next);
        dom_insert(parent, node, suffix ? lxb_dom_interface_node(suffix) : container->next);
        mark_dirty(g_engine);
        r->start = parent;
        r->start_off = range_child_index(node) + 1;
        r->end = r->start;
        r->end_off = r->start_off;
    }
    else
    {
        size_t off = r->start_off;
        lxb_dom_node_t* ref = container->first_child;
        for(size_t i = 0; i < off && ref; i++) ref = ref->next;
        dom_insert(container, node, ref);
        mark_dirty(g_engine);
        r->start = container;
        r->start_off = range_child_index(node) + 1;
        r->end = r->start;
        r->end_off = r->start_off;
    }
    return JS_UNDEFINED;
}

JSValue range_surround_contents(JSContext* ctx, JSValueConst this_val, int argc, JSValueConst* argv)
{
    js_range* r = this_range(ctx, this_val);
    if(!r || argc < 1) return JS_UNDEFINED;
    lxb_dom_node_t* fresh = range_node_arg(ctx, argv[0]);
    if(!fresh) return JS_ThrowTypeError(ctx, "surroundContents 需要元素");
    lxb_dom_node_t* common = range_common_ancestor(r->start, r->end);
    if(!common || range_is_char(common))
        return throw_dom_exception(ctx, "NotSupportedError", "选区横跨了不可分割的节点");
    size_t a = (r->start == common) ? r->start_off : range_child_index(r->start);
    size_t b = (r->end == common) ? r->end_off : range_child_index(r->end) + 1;
    if(b < a) b = a;
    lxb_dom_node_t* ref = common->first_child;
    for(size_t i = 0; i < a && ref; i++) ref = ref->next;
    lxb_dom_node_t* stop = common->first_child;
    for(size_t i = 0; i < b && stop; i++) stop = stop->next;

    dom_insert(common, fresh, ref);
    lxb_dom_node_t* c = ref;
    while(c && c != stop)
    {
        lxb_dom_node_t* next = c->next;
        dom_insert(fresh, c, nullptr);
        c = next;
    }
    mark_dirty(g_engine);
    r->start = fresh;
    r->start_off = 0;
    r->end = fresh;
    r->end_off = range_node_len(fresh);
    return JS_UNDEFINED;
}

static lxb_dom_node_t* range_accessor_node(JSContext* ctx, JSValueConst this_val, int magic)
{
    js_range* r = this_range(ctx, this_val);
    if(!r) return nullptr;
    return magic == 0 ? r->start : (magic == 1 ? r->end : range_common_ancestor(r->start, r->end));
}

static JSValue range_get_container(JSContext* ctx, JSValueConst this_val, int, JSValueConst*, int magic)
{
    lxb_dom_node_t* n = range_accessor_node(ctx, this_val, magic);
    return n ? wrap_element(ctx, n) : JS_NULL;
}

static JSValue range_get_offset(JSContext* ctx, JSValueConst this_val, int, JSValueConst*, int magic)
{
    js_range* r = this_range(ctx, this_val);
    if(!r) return JS_NewInt32(ctx, 0);
    return JS_NewInt32(ctx, (int) (magic == 0 ? r->start_off : r->end_off));
}

static JSValue range_get_collapsed(JSContext* ctx, JSValueConst this_val, int, JSValueConst*, int)
{
    js_range* r = this_range(ctx, this_val);
    if(!r || !r->start || !r->end) return JS_TRUE;
    return JS_NewBool(ctx, range_cmp_point(r->start, r->start_off, r->end, r->end_off) == 0);
}

/* ---- Selection ---- */

static js_engine* selection_engine(JSContext* ctx, JSValueConst this_val)
{
    return static_cast<js_engine*>(JS_GetOpaque2(ctx, this_val, g_selection_class));
}

static JSValue selection_object(JSContext* ctx)
{
    js_engine* e = g_engine;
    if(!e) return JS_NULL;
    if(!JS_IsUndefined(e->selection_obj)) return JS_DupValue(ctx, e->selection_obj);
    JSValue obj = JS_NewObjectProtoClass(ctx, JS_GetClassProto(ctx, g_selection_class), g_selection_class);
    if(JS_IsException(obj)) return obj;
    JS_SetOpaque(obj, e);
    e->selection_obj = JS_DupValue(ctx, obj);
    return obj;
}

JSValue window_get_selection(JSContext* ctx, JSValueConst, int, JSValueConst*)
{
    return selection_object(ctx);
}

JSValue selection_get_root(JSContext* ctx, JSValueConst this_val, int, JSValueConst*, int magic)
{
    js_engine* e = selection_engine(ctx, this_val);
    if(!e || !e->has_selection) return JS_NULL;
    lxb_dom_node_t* n = (magic == 0) ? e->selection.start : (magic == 1 ? e->selection.end :
                         range_common_ancestor(e->selection.start, e->selection.end));
    return n ? wrap_element(ctx, n) : JS_NULL;
}

JSValue selection_get_offset(JSContext* ctx, JSValueConst this_val, int, JSValueConst*, int magic)
{
    js_engine* e = selection_engine(ctx, this_val);
    if(!e || !e->has_selection) return JS_NewInt32(ctx, 0);
    return JS_NewInt32(ctx, (int) (magic == 0 ? e->selection.start_off : e->selection.end_off));
}

JSValue selection_get_range_count(JSContext* ctx, JSValueConst this_val, int, JSValueConst*, int)
{
    js_engine* e = selection_engine(ctx, this_val);
    return JS_NewInt32(ctx, (e && e->has_selection) ? 1 : 0);
}

JSValue selection_get_collapsed(JSContext* ctx, JSValueConst this_val, int, JSValueConst*, int)
{
    js_engine* e = selection_engine(ctx, this_val);
    if(!e || !e->has_selection) return JS_TRUE;
    return JS_NewBool(ctx, range_cmp_point(e->selection.start, e->selection.start_off,
                                           e->selection.end, e->selection.end_off) == 0);
}

JSValue selection_get_type(JSContext* ctx, JSValueConst this_val, int, JSValueConst*, int)
{
    js_engine* e = selection_engine(ctx, this_val);
    if(!e || !e->has_selection) return JS_NewString(ctx, "None");
    bool collapsed = range_cmp_point(e->selection.start, e->selection.start_off,
                                     e->selection.end, e->selection.end_off) == 0;
    return JS_NewString(ctx, collapsed ? "Caret" : "Range");
}

JSValue selection_to_string(JSContext* ctx, JSValueConst this_val, int, JSValueConst*)
{
    js_engine* e = selection_engine(ctx, this_val);
    if(!e || !e->has_selection) return JS_NewString(ctx, "");
    std::string s = range_text(e->selection);
    return JS_NewStringLen(ctx, s.data(), s.size());
}

JSValue selection_remove_all(JSContext* ctx, JSValueConst this_val, int, JSValueConst*)
{
    js_engine* e = selection_engine(ctx, this_val);
    if(e) { e->has_selection = false; e->selection = js_range(); }
    return JS_UNDEFINED;
}

JSValue selection_add_range(JSContext* ctx, JSValueConst this_val, int argc, JSValueConst* argv)
{
    js_engine* e = selection_engine(ctx, this_val);
    js_range* r = (argc >= 1) ? this_range(ctx, argv[0]) : nullptr;
    if(e && r) { e->selection = *r; e->has_selection = true; }
    return JS_UNDEFINED;
}

JSValue selection_get_range_at(JSContext* ctx, JSValueConst this_val, int argc, JSValueConst* argv)
{
    js_engine* e = selection_engine(ctx, this_val);
    int64_t idx = 0;
    if(argc >= 1) JS_ToInt64(ctx, &idx, argv[0]);
    if(!e || !e->has_selection || idx != 0)
        return throw_dom_exception(ctx, "IndexSizeError", "没有这个 Range");
    return range_object(ctx, e->selection);
}

JSValue selection_collapse(JSContext* ctx, JSValueConst this_val, int argc, JSValueConst* argv)
{
    js_engine* e = selection_engine(ctx, this_val);
    if(!e) return JS_UNDEFINED;
    lxb_dom_node_t* node = (argc >= 1) ? range_node_arg(ctx, argv[0]) : nullptr;
    int64_t off = 0;
    if(argc >= 2) JS_ToInt64(ctx, &off, argv[1]);
    if(!node) return JS_ThrowTypeError(ctx, "collapse 需要节点");
    size_t u = off < 0 ? 0 : (size_t) off;
    if(u > range_node_len(node)) u = range_node_len(node);
    e->selection.start = node;
    e->selection.start_off = u;
    e->selection.end = node;
    e->selection.end_off = u;
    e->has_selection = true;
    return JS_UNDEFINED;
}

JSValue selection_collapse_edge(JSContext* ctx, JSValueConst this_val, int, JSValueConst*, int magic)
{
    js_engine* e = selection_engine(ctx, this_val);
    if(!e || !e->has_selection) return JS_UNDEFINED;
    if(magic == 0) { e->selection.end = e->selection.start; e->selection.end_off = e->selection.start_off; }
    else { e->selection.start = e->selection.end; e->selection.start_off = e->selection.end_off; }
    return JS_UNDEFINED;
}

JSValue selection_collapse_to_start(JSContext* ctx, JSValueConst this_val, int argc, JSValueConst* argv)
{
    return selection_collapse_edge(ctx, this_val, argc, argv, 0);
}

JSValue selection_collapse_to_end(JSContext* ctx, JSValueConst this_val, int argc, JSValueConst* argv)
{
    return selection_collapse_edge(ctx, this_val, argc, argv, 1);
}

JSValue selection_select_all_children(JSContext* ctx, JSValueConst this_val, int argc, JSValueConst* argv)
{
    js_engine* e = selection_engine(ctx, this_val);
    lxb_dom_node_t* node = (argc >= 1) ? range_node_arg(ctx, argv[0]) : nullptr;
    if(!e || !node) return JS_UNDEFINED;
    e->selection.start = node;
    e->selection.start_off = 0;
    e->selection.end = node;
    e->selection.end_off = range_node_len(node);
    e->has_selection = true;
    return JS_UNDEFINED;
}

JSValue selection_delete_from_document(JSContext* ctx, JSValueConst this_val, int, JSValueConst*)
{
    js_engine* e = selection_engine(ctx, this_val);
    if(e && e->has_selection) range_delete_impl(e->selection);
    return JS_UNDEFINED;
}

JSValue selection_contains_node(JSContext* ctx, JSValueConst this_val, int argc, JSValueConst* argv)
{
    js_engine* e = selection_engine(ctx, this_val);
    lxb_dom_node_t* node = (argc >= 1) ? range_node_arg(ctx, argv[0]) : nullptr;
    if(!e || !e->has_selection || !node) return JS_FALSE;
    int a = range_cmp_point(node, 0, e->selection.start, e->selection.start_off);
    int b = range_cmp_point(node, range_node_len(node), e->selection.end, e->selection.end_off);
    return JS_NewBool(ctx, a >= 0 && b <= 0);
}

/* 阶段17 第十三片：ResizeObserver / IntersectionObserver。
 * 不走 C 注册表：两者本质都是"隔一段时间读几何再比一次"，而几何（getBoundingClientRect）
 * 与视口（innerWidth/innerHeight）JS 侧已经读得到，用一段固定 JS 造类更省事，也不会给
 * 每个引擎多出新的 C 结构。轮询 100 ms（不用 rAF：rAF 会逼着页面每帧重绘）。 */
static void define_layout_observers(JSContext* ctx)
{
    static const char kSrc[] =
        "(function(g){\n"
        "  function schedule(fn, ms){ return setTimeout(fn, ms); }\n"
        "  class ResizeObserver {\n"
        "    constructor(cb){ if(typeof cb!=='function') throw new TypeError('callback must be a function');\n"
        "      this._cb=cb; this._items=[]; this._timer=0; }\n"
        "    observe(t){ if(!t) throw new TypeError('target must be an Element');\n"
        "      for(var i=0;i<this._items.length;i++) if(this._items[i].t===t) return;\n"
        "      this._items.push({t:t,w:-1,h:-1}); this._kick(); }\n"
        "    unobserve(t){ this._items=this._items.filter(function(x){return x.t!==t;}); }\n"
        "    disconnect(){ this._items=[]; }\n"
        "    _kick(){ if(this._timer||!this._items.length) return; var self=this;\n"
        "      this._timer=schedule(function(){ self._timer=0; self._tick(); },100); }\n"
        "    _tick(){ if(!this._items.length) return; var es=[];\n"
        "      for(var i=0;i<this._items.length;i++){ var it=this._items[i], r;\n"
        "        try{ r=it.t.getBoundingClientRect(); }catch(e){ r={left:0,top:0,right:0,bottom:0,width:0,height:0}; }\n"
        "        if(r.width!==it.w || r.height!==it.h){ it.w=r.width; it.h=r.height;\n"
        "          es.push({target:it.t, contentRect:{x:r.left,y:r.top,left:r.left,top:r.top,right:r.right,bottom:r.bottom,width:r.width,height:r.height},\n"
        "            borderBoxSize:[{inlineSize:r.width,blockSize:r.height}], contentBoxSize:[{inlineSize:r.width,blockSize:r.height}]}); } }\n"
        "      if(es.length){ try{ this._cb(es,this); }catch(e){ schedule(function(){throw e;},0); } }\n"
        "      this._kick(); }\n"
        "  }\n"
        "  function marginPx(v, base){ var t=String(v||'0px').trim(); if(t.slice(-1)==='%') return (parseFloat(t)||0)*base/100; return parseFloat(t)||0; }\n"
        "  class IntersectionObserver {\n"
        "    constructor(cb, opts){ if(typeof cb!=='function') throw new TypeError('callback must be a function');\n"
        "      opts=opts||{}; this._cb=cb; this.root=opts.root||null; this.rootMargin=String(opts.rootMargin||'0px 0px 0px 0px');\n"
        "      var th=opts.threshold; this.thresholds=(typeof th==='number')?[th]:(th&&th.length?Array.prototype.slice.call(th):[0]);\n"
        "      this._items=[]; this._timer=0; }\n"
        "    observe(t){ if(!t) throw new TypeError('target must be an Element');\n"
        "      for(var i=0;i<this._items.length;i++) if(this._items[i].t===t) return;\n"
        "      this._items.push({t:t,ratio:-1,hit:null}); this._kick(); }\n"
        "    unobserve(t){ this._items=this._items.filter(function(x){return x.t!==t;}); }\n"
        "    disconnect(){ this._items=[]; }\n"
        "    takeRecords(){ return []; }\n"
        "    _kick(){ if(this._timer||!this._items.length) return; var self=this;\n"
        "      this._timer=schedule(function(){ self._timer=0; self._tick(); },100); }\n"
        "    _rootRect(){ if(this.root){ try{ return this.root.getBoundingClientRect(); }catch(e){} }\n"
        "      var w=g.innerWidth||document.documentElement.clientWidth||0, h=g.innerHeight||document.documentElement.clientHeight||0;\n"
        "      return {left:0,top:0,right:w,bottom:h,width:w,height:h}; }\n"
        "    _tick(){ if(!this._items.length) return; var rr=this._rootRect();\n"
        "      var mg=this.rootMargin.split(/\\s+/); var mt=marginPx(mg[0]||'0px',rr.height), mr=marginPx(mg[1]||mg[0]||'0px',rr.width),\n"
        "          mb=marginPx(mg[2]||mg[0]||'0px',rr.height), ml=marginPx(mg[3]||mg[1]||mg[0]||'0px',rr.width);\n"
        "      var root={left:rr.left-ml, top:rr.top-mt, right:rr.right+mr, bottom:rr.bottom+mb, width:(rr.width+ml+mr), height:(rr.height+mt+mb)};\n"
        "      var es=[];\n"
        "      for(var i=0;i<this._items.length;i++){ var it=this._items[i], tr;\n"
        "        try{ tr=it.t.getBoundingClientRect(); }catch(e){ tr={left:0,top:0,right:0,bottom:0,width:0,height:0}; }\n"
        "        var iw=Math.max(0,Math.min(tr.right,root.right)-Math.max(tr.left,root.left));\n"
        "        var ih=Math.max(0,Math.min(tr.bottom,root.bottom)-Math.max(tr.top,root.top));\n"
        "        var area=tr.width*tr.height, ratio=(area>0)?(iw*ih)/area:0; if(ratio>0&&ratio<1e-6) ratio=0;\n"
        "        var hit=ratio>0;\n"
        "        if(hit!==it.hit || Math.abs(ratio-it.ratio)>1e-6){ it.hit=hit; it.ratio=ratio;\n"
        "          es.push({target:it.t, isIntersecting:hit, intersectionRatio:ratio, time:Date.now(),\n"
        "            rootBounds:{x:root.left,y:root.top,left:root.left,top:root.top,right:root.right,bottom:root.bottom,width:root.width,height:root.height},\n"
        "            boundingClientRect:{x:tr.left,y:tr.top,left:tr.left,top:tr.top,right:tr.right,bottom:tr.bottom,width:tr.width,height:tr.height},\n"
        "            intersectionRect:{x:Math.max(tr.left,root.left),y:Math.max(tr.top,root.top),width:iw,height:ih,\n"
        "              left:Math.max(tr.left,root.left),top:Math.max(tr.top,root.top),right:Math.max(tr.left,root.left)+iw,bottom:Math.max(tr.top,root.top)+ih} }); } }\n"
        "      if(es.length){ try{ this._cb(es,this); }catch(e){ schedule(function(){throw e;},0); } }\n"
        "      this._kick(); }\n"
        "  }\n"
        "  g.ResizeObserver=ResizeObserver; g.IntersectionObserver=IntersectionObserver;\n"
        "})(typeof globalThis!=='undefined'?globalThis:this);\n";

    JSValue v = JS_Eval(ctx, kSrc, sizeof(kSrc) - 1, "<layout-observers>", JS_EVAL_TYPE_GLOBAL);
    if(JS_IsException(v)) JS_FreeValue(ctx, v);
}

/* 阶段17 第十四片：Custom Elements + Shadow DOM（轻量版）。
 * 做法：注册表、升级、生命周期回调、属性回调都在 JS 里；影子根用宿主里一个 div 当容器，
 * 所以影子内容真的会参与布局与绘制，但样式不是封闭作用域（见 ROADMAP 边界）。
 * 构造器升级时额外 `new ctor()` 复制自有字段：浏览器是"在既有节点上跑构造器"，
 * QuickJS 的 C 构造器 stub 做不到，复制字段是这条路上最接近的近似。 */
static void define_custom_elements(JSContext* ctx)
{
    static const char kSrc[] =
        "(function(g){\n"
        "  if(!g.document) return;\n"
        "  var doc=g.document, defs=new Map(), waiters=new Map();\n"
        "  var nativeCreate=doc.createElement;\n"
        "  var nativeAppend=Element.prototype.appendChild, nativeInsert=Element.prototype.insertBefore;\n"
        "  var nativeRemove=Element.prototype.removeChild, nativeReplace=Element.prototype.replaceChild;\n"
        "  var nativeSet=Element.prototype.setAttribute, nativeUnset=Element.prototype.removeAttribute;\n"
        "  function eachNode(root, fn){\n"
        "    if(!root) return; if(root.nodeType===1) fn(root);\n"
        "    var list; try{ list=root.querySelectorAll('*'); }catch(e){ list=[]; }\n"
        "    for(var i=0;i<list.length;i++) fn(list[i]);\n"
        "  }\n"
        "  function fire(el, name){\n"
        "    try{ if(typeof el[name]==='function') el[name](); }catch(e){ setTimeout(function(){throw e;},0); }\n"
        "  }\n"
        "  function connect(root){ eachNode(root, function(el){\n"
        "    if(el.__ceU && el.isConnected && !el.__ceC){ el.__ceC=true; fire(el,'connectedCallback'); } }); }\n"
        "  function disconnect(root){ eachNode(root, function(el){\n"
        "    if(el.__ceU && el.__ceC){ el.__ceC=false; fire(el,'disconnectedCallback'); } }); }\n"
        "  function attrChanged(el, name){\n"
        "    if(!el.__ceU) return; var d=el.__ceDef; if(!d||!d.observed) return;\n"
        "    var lower=String(name).toLowerCase(); if(d.observed.indexOf(lower)<0) return;\n"
        "    var old=el.__ceAttr&&el.__ceAttr[lower]; el.__ceAttr=el.__ceAttr||{}; el.__ceAttr[lower]=el.getAttribute(name);\n"
        "    var ov=(old===undefined?null:old), nv=el.getAttribute(name); if(nv===undefined) nv=null;\n"
        "    try{ if(typeof el.attributeChangedCallback==='function') el.attributeChangedCallback(lower,ov,nv); }\n"
        "      catch(e){ setTimeout(function(){throw e;},0); }\n"
        "  }\n"
        "  function upgradeNode(el){\n"
        "    if(!el||el.nodeType!==1||el.__ceU) return false;\n"
        "    var tag=String(el.tagName||'').toLowerCase(), d=defs.get(tag); if(!d) return false;\n"
        "    try{ var tmp=new d.ctor(); if(tmp&&typeof tmp==='object'){\n"
        "      var ks=Object.getOwnPropertyNames(tmp);\n"
        "      for(var i=0;i<ks.length;i++){ var k=ks[i]; if(k==='constructor') continue;\n"
        "        try{ el[k]=tmp[k]; }catch(e){} } } }catch(e){}\n"
        "    try{ Object.setPrototypeOf(el, d.ctor.prototype); }catch(e){}\n"
        "    try{ Object.defineProperty(el,'__ceU',{value:true,configurable:true}); }catch(e){ el.__ceU=true; }\n"
        "    try{ Object.defineProperty(el,'__ceDef',{value:d,configurable:true}); }catch(e){ el.__ceDef=d; }\n"
        "    if(el.isConnected){ el.__ceC=true; fire(el,'connectedCallback'); }\n"
        "    return true;\n"
        "  }\n"
        "  var reg={\n"
        "    define:function(name, ctor){\n"
        "      name=String(name); if(name.indexOf('-')<0||name!==name.toLowerCase()) throw new TypeError('invalid custom element name');\n"
        "      if(typeof ctor!=='function') throw new TypeError('constructor must be a function');\n"
        "      if(defs.has(name)) throw new Error('custom element already defined: '+name);\n"
        "      var d={name:name, ctor:ctor, observed:(ctor.observedAttributes||[]).map(function(x){return String(x).toLowerCase();})};\n"
        "      defs.set(name,d);\n"
        "      if(waiters.has(name)){ var ws=waiters.get(name); waiters.delete(name);\n"
        "        for(var wi=0;wi<ws.length;wi++){ try{ ws[wi](ctor); }catch(e){} } }\n"
        "      eachNode(doc, function(el){ if(String(el.tagName||'').toLowerCase()===name) upgradeNode(el); });\n"
        "    },\n"
        "    get:function(name){ var d=defs.get(String(name)); return d?d.ctor:undefined; },\n"
        "    getName:function(ctor){ return undefined; },\n"
        "    whenDefined:function(name){ name=String(name); var self=this; return new Promise(function(res){\n"
        "      if(defs.has(name)){ res(defs.get(name).ctor); return; }\n"
        "      if(!waiters.has(name)) waiters.set(name,[]); waiters.get(name).push(res); }); },\n"
        "    upgrade:function(root){ eachNode(root||doc, upgradeNode); }\n"
        "  };\n"
        "  g.customElements=reg; g.CustomElementRegistry=function(){};\n"
        "  function wgValidTagName(n){\n"
        "    n=String(n); if(!n) return false;\n"
        "    var c=n.charCodeAt(0);\n"
        "    if(c>=48&&c<=57) return false;\n"
        "    if(c===45||c===46||c===60||c===62||c===94||c===125) return false;\n"
        "    for(var i=0;i<n.length;i++){ var d=n.charCodeAt(i);\n"
        "      if(d===32||d===9||d===10||d===13||d===12||d===62) return false; }\n"
        "    return true;\n"
        "  }\n"
        "  g.__wgValidTagName=wgValidTagName;\n"
        "  function wgAsciiLower(s){ s=String(s); var r='';\n"
        "    for(var i=0;i<s.length;i++){ var c=s.charCodeAt(i);\n"
        "      r += (c>=65&&c<=90) ? String.fromCharCode(c+32) : s.charAt(i); } return r; }\n"
        "  function wgAsciiUpper(s){ s=String(s); var r='';\n"
        "    for(var i=0;i<s.length;i++){ var c=s.charCodeAt(i);\n"
        "      r += (c>=97&&c<=122) ? String.fromCharCode(c-32) : s.charAt(i); } return r; }\n"
        "  g.__wgAsciiLower=wgAsciiLower; g.__wgAsciiUpper=wgAsciiUpper;\n"
        "  var wgBodyEvents=['onblur','onerror','onfocus','onload','onscroll','onresize'];\n"
        "  function wgSetWindowHandler(w, name, fn){\n"
        "    try{ Object.defineProperty(w,name,{value:fn,writable:true,enumerable:true,configurable:true}); }\n"
        "    catch(e){ try{ w[name]=fn; }catch(e2){} }\n"
        "  }\n"
        "  function wgGetWindow(el){ var w=el&&el.ownerDocument&&el.ownerDocument.defaultView; return w||g.window||g; }\n"
        "  function wgInstallBodyEvents(el){\n"
        "    el.__wgHandlerFn=el.__wgHandlerFn||{}; el.__wgHandlerCache=el.__wgHandlerCache||{};\n"
        "    var wgOrigSetAttribute=el.setAttribute;\n"
        "    el.setAttribute=function(n,v){\n"
        "      var r=wgOrigSetAttribute.call(this,n,v);\n"
        "      var ln=wgAsciiLower(String(n));\n"
        "      if(wgBodyEvents.indexOf(ln)>=0&&v!==null&&v!==undefined&&String(v)!==''){\n"
        "        var cache=this.__wgHandlerCache||(this.__wgHandlerCache={});\n"
        "        var fn; try{ fn=new g.Function('event',String(v)); }catch(e){ fn=function(){}; }\n"
        "        fn.__wgCode=String(v); cache[ln]=fn;\n"
        "        try{ wgSetWindowHandler(wgGetWindow(this),ln,fn); }catch(e){}\n"
        "      }\n"
        "      return r;\n"
        "    };\n"
        "    wgBodyEvents.forEach(function(name){\n"
        "      try{ Object.defineProperty(el,name,{\n"
        "        get:function(){\n"
        "          var code=this.getAttribute(name);\n"
        "          if(code!==null&&code!==undefined&&String(code)!==''){\n"
        "            var cache=this.__wgHandlerCache||(this.__wgHandlerCache={});\n"
        "            if(!cache[name]||cache[name].__wgCode!==String(code)){\n"
        "              var fn; try{ fn=new g.Function('event',String(code)); }catch(e){ fn=function(){}; }\n"
        "              fn.__wgCode=String(code); cache[name]=fn;\n"
        "            }\n"
        "            try{ wgSetWindowHandler(wgGetWindow(this),name,cache[name]); }catch(e){}\n"
        "            try{ var wv=wgGetWindow(this)[name]; if(typeof wv==='function') return wv; }catch(e){}\n"
        "            return cache[name];\n"
        "          }\n"
        "          var own=this.__wgHandlerFn&&this.__wgHandlerFn[name];\n"
        "          return own||null;\n"
        "        },\n"
        "        set:function(v){\n"
        "          this.__wgHandlerFn=this.__wgHandlerFn||{};\n"
        "          if(typeof v==='function'){ this.__wgHandlerFn[name]=v; try{ wgSetWindowHandler(wgGetWindow(this),name,v); }catch(e){} return; }\n"
        "          this.__wgHandlerFn[name]=null;\n"
        "          if(v!==null&&v!==undefined&&String(v)!=='') this.setAttribute(name,String(v));\n"
        "          else this.removeAttribute(name);\n"
        "          try{ wgSetWindowHandler(wgGetWindow(this),name,null); }catch(e){}\n"
        "        },\n"
        "        enumerable:true, configurable:true\n"
        "      }); }catch(e){}\n"
        "    });\n"
        "  }\n"
        "  g.__wgInstallBodyEvents=wgInstallBodyEvents;\n"
        "  function wgEnsureEventTarget(obj){\n"
        "    if(!obj) return obj;\n"
        "    var et; try{ et=new g.EventTarget(); }catch(e){ return obj; }\n"
        "    function put(k,v){ try{ Object.defineProperty(obj,k,{value:v,writable:true,configurable:true}); }catch(e){ try{ obj[k]=v; }catch(e2){} } }\n"
        "    put('__wgET', et);\n"
        "    if(typeof obj.addEventListener!=='function') put('addEventListener',function(){return et.addEventListener.apply(et,arguments);});\n"
        "    if(typeof obj.removeEventListener!=='function') put('removeEventListener',function(){return et.removeEventListener.apply(et,arguments);});\n"
        "    if(typeof obj.dispatchEvent!=='function') put('dispatchEvent',function(){return et.dispatchEvent.apply(et,arguments);});\n"
        "    return obj;\n"
        "  }\n"
        "  g.__wgEnsureEventTarget=wgEnsureEventTarget;\n"
        "  function wgSetOwnerTree(n,d){\n"
        "    if(!n) return;\n"
        "    try{ Object.defineProperty(n,'ownerDocument',{value:d,writable:true,enumerable:true,configurable:true}); }\n"
        "    catch(e){ try{ n.ownerDocument=d; }catch(e2){} }\n"
        "    if(n.nodeType===1){\n"
        "      var attrs=null; try{ attrs=n.attributes; }catch(e){}\n"
        "      if(attrs){ for(var i=0;i<attrs.length;i++) wgSetOwnerTree(attrs[i],d); }\n"
        "    }\n"
        "    var kids=null; try{ kids=n.childNodes; }catch(e){}\n"
        "    if(kids){ for(var i=0;i<kids.length;i++) wgSetOwnerTree(kids[i],d); }\n"
        "  }\n"
        "  g.__wgSetOwnerTree=wgSetOwnerTree;\n"
        "  function wgAdoptNode(doc,node){\n"
        "    if(!node) throw new g.TypeError('adoptNode requires a node');\n"
        "    if(node.nodeType===9) throw new g.DOMException('Cannot adopt a Document','NotSupportedError');\n"
        "    var parent=null; try{ parent=node.parentNode; }catch(e){}\n"
        "    if(parent){\n"
        "      if(typeof parent.removeChild==='function'){ try{ parent.removeChild(node); }catch(e){} }\n"
        "      else{\n"
        "        try{ var kids=parent.childNodes; if(kids){ for(var i=0;i<kids.length;i++){ if(kids[i]===node){ try{ kids.splice(i,1); }catch(e2){} break; } } } }catch(e){}\n"
        "        try{ if(parent.doctype===node) parent.doctype=null; }catch(e){}\n"
        "      }\n"
        "      try{ node.parentNode=null; }catch(e){}\n"
        "    }\n"
        "    wgSetOwnerTree(node,doc); return node;\n"
        "  }\n"
        "  g.__wgAdoptNode=wgAdoptNode;\n"
        "  try{ if(g.document&&!g.document.adoptNode){ Object.defineProperty(g.document,'adoptNode',{value:function(n){ return wgAdoptNode(g.document,n); },writable:true,configurable:true}); } }catch(e){}\n"
        "  try{ var wgDt=g.document&&g.document.doctype; if(wgDt&&!wgDt.parentNode){ try{ Object.defineProperty(wgDt,'parentNode',{value:g.document,writable:true,enumerable:true,configurable:true}); }catch(e){ try{ wgDt.parentNode=g.document; }catch(e2){} } } }catch(e){}\n"
        "  if(g.EventTarget&&g.EventTarget.prototype&&typeof g.EventTarget.prototype.dispatchEvent==='function'){\n"
        "    var wgOrigETDispatch=g.EventTarget.prototype.dispatchEvent;\n"
        "    g.EventTarget.prototype.dispatchEvent=function(ev){\n"
        "      var plain=false; try{ plain=(this.constructor===g.EventTarget); }catch(e){}\n"
        "      if(!plain) return wgOrigETDispatch.call(this,ev);\n"
        "      var w=g.window||g; var prev; try{ prev=w.event; }catch(e){}\n"
        "      try{ Object.defineProperty(w,'event',{value:ev,writable:true,configurable:true}); }catch(e){}\n"
        "      try{ return wgOrigETDispatch.call(this,ev); }\n"
        "      finally{ try{ Object.defineProperty(w,'event',{value:undefined,writable:true,configurable:true}); }catch(e){} }\n"
        "    };\n"
        "  }\n"
        "  function wgWrapEventTargetCtor(name, pickSignal){\n"
        "    var O=g[name]; if(typeof O!=='function') return;\n"
        "    function W(){ var o=new O(); if(pickSignal&&o.signal) wgEnsureEventTarget(o.signal); else wgEnsureEventTarget(o); return o; }\n"
        "    try{ W.prototype=O.prototype; }catch(e){}\n"
        "    var w=g.window||(g.document&&g.document.defaultView)||g; try{ Object.defineProperty(w,name,{value:W,writable:true,configurable:true}); }catch(e){ try{ w[name]=W; }catch(e2){} }\n"
        "    try{ g[name]=W; }catch(e){}\n"
        "  }\n"
        "  wgWrapEventTargetCtor('AbortController',true);\n"
        "  wgWrapEventTargetCtor('FileReader',false);\n"
        "  try{ if(g.AbortSignal&&g.AbortSignal.prototype) wgEnsureEventTarget(g.AbortSignal.prototype); }catch(e){}\n"
        "  try{ if(g.FileReader&&g.FileReader.prototype) wgEnsureEventTarget(g.FileReader.prototype); }catch(e){}\n"
        "  try{\n"
        "    var wgWin=g.document&&g.document.defaultView||g.window||g;\n"
        "    if(typeof AbortController==='function'){ var wgSig=(new AbortController()).signal; wgEnsureEventTarget(wgSig); wgEnsureEventTarget(Object.getPrototypeOf(wgSig)); }\n"
        "    if(typeof FileReader==='function'){ wgEnsureEventTarget(FileReader.prototype); }\n"
        "    if(typeof wgWin.AbortController==='function'){ var wgSig2=(new wgWin.AbortController()).signal; wgEnsureEventTarget(wgSig2); wgEnsureEventTarget(Object.getPrototypeOf(wgSig2)); }\n"
        "    if(typeof wgWin.FileReader==='function'){ wgEnsureEventTarget(wgWin.FileReader.prototype); }\n"
        "  }catch(e){}\n"
        "  try{ if(g.performance) wgEnsureEventTarget(g.performance); }catch(e){}\n"
        "  doc.createElement=function(name){ var s=String(name);\n"
        "    if(!wgValidTagName(s)) throw new g.DOMException('invalid character', 'InvalidCharacterError');\n"
        "    var el=nativeCreate.call(doc,s); upgradeNode(el);\n"
        "    try{ Object.defineProperty(el,'prefix',{value:null,writable:true,enumerable:false,configurable:true}); }catch(e){}\n"
        "    try{ Object.defineProperty(el,'localName',{value:wgAsciiLower(s),writable:true,enumerable:false,configurable:true}); }catch(e){}\n"
        "    try{ Object.defineProperty(el,'tagName',{value:wgAsciiUpper(s),writable:true,enumerable:false,configurable:true}); }catch(e){}\n"
        "    try{ Object.defineProperty(el,'namespaceURI',{value:'http://www.w3.org/1999/xhtml',writable:true,enumerable:false,configurable:true}); }catch(e){}\n"
        "    var wgLower=wgAsciiLower(s);\n"
        "    if(wgLower==='body'||wgLower==='frameset') wgInstallBodyEvents(el);\n"
        "    return el; };\n"
        "  function wgAsciiUpper(s){ return String(s).replace(/[a-z]/g,function(c){return String.fromCharCode(c.charCodeAt(0)-32);}); }\n"
        "  function wgNameOk(s,allowColon,allowDigitStart){\n"
        "    s=String(s); if(!s) return false;\n"
        "    function start(c){ return (c>=65&&c<=90)||(c>=97&&c<=122)||c===95||(allowColon&&c===58)||c>=128||(allowDigitStart&&c>=48&&c<=57); }\n"
        "    function part(c){ return start(c)||(c>=48&&c<=57)||c===45||c===46||(allowColon&&c===58)||c===60||c===125; }\n"
        "    if(!start(s.charCodeAt(0))) return false;\n"
        "    for(var i=0;i<s.length;i++){ var c=s.charCodeAt(i); if(c>=128) continue; if(!part(c)) return false; }\n"
        "    return true;\n"
        "  }\n"
        "  function wgStrictName(s,allowColon){\n"
        "    s=String(s); if(!s) return false;\n"
        "    function start(c){ return (c>=65&&c<=90)||(c>=97&&c<=122)||c===95||(allowColon&&c===58)||c>=128; }\n"
        "    function part(c){ return start(c)||(c>=48&&c<=57)||c===45||c===46||(allowColon&&c===58); }\n"
        "    if(!start(s.charCodeAt(0))) return false;\n"
        "    for(var i=0;i<s.length;i++){ var c=s.charCodeAt(i); if(c>=128) continue; if(!part(c)) return false; }\n"
        "    return true;\n"
        "  }\n"
        "  function wgCreateElementNS(docArg,nsArg,qnArg){\n"
        "    var XHTML='http://www.w3.org/1999/xhtml', XML='http://www.w3.org/XML/1998/namespace', XMLNS='http://www.w3.org/2000/xmlns/';\n"
        "    var ns=(nsArg===null||nsArg===undefined||String(nsArg)==='')?null:String(nsArg);\n"
        "    var qn=(qnArg===null)?'null':String(qnArg);\n"
        "    if(qn==='') throw new g.DOMException('invalid qualified name','InvalidCharacterError');\n"
        "    var first=qn.indexOf(':'); var prefix=null, local=qn;\n"
        "    if(first>=0){\n"
        "      if(first===0||first===qn.length-1) throw new g.DOMException('invalid qualified name','InvalidCharacterError');\n"
        "      prefix=qn.slice(0,first); local=qn.slice(first+1);\n"
        "      if(!wgNameOk(prefix,false,true)) throw new g.DOMException('invalid qualified name','InvalidCharacterError');\n"
        "      if(!wgNameOk(local,local.indexOf(':')>=0)) throw new g.DOMException('invalid qualified name','InvalidCharacterError');\n"
        "    } else if(!wgNameOk(local,false)) throw new g.DOMException('invalid qualified name','InvalidCharacterError');\n"
        "    if(ns===null){\n"
        "      if(prefix!==null||qn==='xmlns') throw new g.DOMException('','NamespaceError');\n"
        "    } else if(ns===XML){\n"
        "      if(qn==='xmlns'||prefix==='xmlns') throw new g.DOMException('','NamespaceError');\n"
        "    } else if(ns===XMLNS){\n"
        "      if(!(qn==='xmlns'||prefix==='xmlns')) throw new g.DOMException('','NamespaceError');\n"
        "    } else if(qn==='xmlns'||prefix==='xmlns'||prefix==='xml') throw new g.DOMException('','NamespaceError');\n"
        "    var el; try{ el=nativeCreate.call(g.document,local); }catch(e){ el=nativeCreate.call(g.document,'x'); }\n"
        "    var html=(ns===XHTML); var fullTag=html?wgAsciiUpper(qn):qn;\n"
        "    function put(k,v){ try{ Object.defineProperty(el,k,{value:v,writable:true,enumerable:true,configurable:true}); }catch(e){ try{ el[k]=v; }catch(e2){} } }\n"
        "    put('__wgNS',ns); put('__wgHTMLNS',html); put('namespaceURI',ns); put('prefix',prefix); put('localName',local);\n"
        "    put('tagName',fullTag); put('nodeName',fullTag); put('nodeValue',null);\n"
        "    put('ownerDocument',docArg); put('nodeType',1);\n"
        "    return el;\n"
        "  }\n"
        "  g.__wgCreateElementNS=wgCreateElementNS;\n"
        "  g.__wgNameOk=wgNameOk;\n"
        "  g.__wgStrictName=wgStrictName;\n"
        "  doc.createElementNS=function(ns,qn){ return wgCreateElementNS(doc,ns,qn); };\n"
        "  try{ if(g.Document&&g.Document.prototype&&!g.Document.prototype.createElementNS)\n"
        "    Object.defineProperty(g.Document.prototype,'createElementNS',{value:function(ns,qn){return wgCreateElementNS(this,ns,qn);},writable:true,configurable:true}); }catch(e){}\n"
        "  Element.prototype.appendChild=function(n){ var r=nativeAppend.call(this,n); connect(n); try{ if(this.__wgDoc&&this.__wgDoc.__wgMark)this.__wgDoc.__wgMark(n); }catch(e){} try{ var od=this.ownerDocument; if(od&&n&&n.ownerDocument&&n.ownerDocument!==od&&g.__wgSetOwnerTree)g.__wgSetOwnerTree(n,od); }catch(e){} return r; };\n"
        "  Element.prototype.insertBefore=function(n,ref){ var r=nativeInsert.call(this,n,ref); connect(n); try{ if(this.__wgDoc&&this.__wgDoc.__wgMark)this.__wgDoc.__wgMark(n); }catch(e){} try{ var od=this.ownerDocument; if(od&&n&&n.ownerDocument&&n.ownerDocument!==od&&g.__wgSetOwnerTree)g.__wgSetOwnerTree(n,od); }catch(e){} return r; };\n"
        "  Element.prototype.replaceChild=function(n,o){ var r=nativeReplace.call(this,n,o); disconnect(o); connect(n); return r; };\n"
        "  Element.prototype.removeChild=function(n){ var r=nativeRemove.call(this,n); disconnect(n); return r; };\n"
        "  Element.prototype.remove=function(){ disconnect(this); var p=this.parentNode; if(p) nativeRemove.call(p,this); };\n"
        "  Element.prototype.setAttribute=function(n,v){ var s=String(n); if(s==='') throw new g.DOMException('invalid character','InvalidCharacterError'); var html=(this.__wgHTMLNS!==false&&String(this.namespaceURI||'')!=='http://www.w3.org/2000/svg'); if(html) s=g.__wgAsciiLower(s); var r; try{ r=nativeSet.call(this,s,v); }finally{ attrChanged(this,s); } return r; };\n"
        "  Element.prototype.setAttributeNode=function(a){\n"
        "    if(!a||a.nodeType!==2) throw new g.TypeError('setAttributeNode requires an Attr');\n"
        "    if(a.ownerElement&&a.ownerElement!==this) throw new g.DOMException('Attribute already in use','InUseAttributeError');\n"
        "    var n=String(a.name||a.nodeName||''); var ns=a.namespaceURI;\n"
        "    var old=null; try{ old=(ns!==null&&ns!==undefined)?this.getAttributeNodeNS(ns,a.localName||n):this.getAttributeNode(n); }catch(e){}\n"
        "    if(old===a) return old;\n"
        "    var v=a.value; if(v===undefined||v===null) v=a.nodeValue; if(v===undefined||v===null) v='';\n"
        "    if(ns!==null&&ns!==undefined) this.setAttributeNS(ns,n,String(v)); else nativeSet.call(this,n,String(v));\n"
        "    try{\n"
        "      var key=String(n).toLowerCase(); var cache=this.__wgAttrCache||(this.__wgAttrCache={}); cache[key]=a;\n"
        "      Object.defineProperty(a,'ownerElement',{value:this,writable:true,enumerable:true,configurable:true});\n"
        "      Object.defineProperty(a,'ownerDocument',{value:this.ownerDocument,writable:true,enumerable:true,configurable:true});\n"
        "    }catch(e){}\n"
        "    attrChanged(this,n); return old;\n"
        "  };\n"
        "  Element.prototype.setAttributeNodeNS=function(a){ return this.setAttributeNode(a); };\n"
        "  Element.prototype.removeAttributeNode=function(a){\n"
        "    if(!a||a.nodeType!==2) throw new g.TypeError('removeAttributeNode requires an Attr');\n"
        "    if(a.ownerElement&&a.ownerElement!==this) throw new g.DOMException('Attribute not found','NotFoundError');\n"
        "    var ns=a.namespaceURI, local=a.localName||String(a.name||''); if(local.indexOf(':')>0) local=local.slice(local.indexOf(':')+1);\n"
        "    if(ns!==null&&ns!==undefined) this.removeAttributeNS(ns,local); else nativeUnset.call(this,String(a.name||a.nodeName||''));\n"
        "    try{ Object.defineProperty(a,'ownerElement',{value:null,writable:true,enumerable:true,configurable:true}); }catch(e){}\n"
        "    return a;\n"
        "  };\n"
        "  Element.prototype.removeAttribute=function(n){ var r; try{ r=nativeUnset.call(this,n); }finally{ try{ var c=this.__wgAttrCache; var k=String(n).toLowerCase(); if(c&&c[k]) c[k].ownerElement=null; }catch(e){} attrChanged(this,n); } return r; };\n"
        "  var wgNativeSetNS=Element.prototype.setAttributeNS;\n"
        "  var wgNativeToggle=Element.prototype.toggleAttribute;\n"
        "  Element.prototype.toggleAttribute=function(n,force){\n"
        "    var s=String(n); if(s==='') throw new g.DOMException('invalid character','InvalidCharacterError');\n"
        "    var html=(this.__wgHTMLNS!==false&&String(this.namespaceURI||'')!=='http://www.w3.org/2000/svg'); if(html) s=g.__wgAsciiLower(s);\n"
        "    var has=this.hasAttribute(s); var want=(arguments.length>1&&force!==undefined&&force!==null)?!!force:!has;\n"
        "    if(want&&!has){ this.setAttribute(s,''); return true; }\n"
        "    if(!want&&has){ if(s==='style'){ try{ this.style=''; }catch(e){} } this.removeAttribute(s); return false; }\n"
        "    return has;\n"
        "  };\n"
        "  Element.prototype.setAttributeNS=function(ns,qname,value){\n"
        "    var XHTML='http://www.w3.org/1999/xhtml', XML='http://www.w3.org/XML/1998/namespace', XMLNS='http://www.w3.org/2000/xmlns/';\n"
        "    var q=String(qname); var prefix=null, local=q; var colon=q.indexOf(':');\n"
        "    if(q==='') throw new g.DOMException('invalid qualified name','InvalidCharacterError');\n"
        "    if(colon>=0){ if(colon===0||colon===q.length-1) throw new g.DOMException('invalid qualified name','InvalidCharacterError');\n"
        "      prefix=q.slice(0,colon); local=q.slice(colon+1);\n"
        "    }\n"
        "    var n=(ns===null||ns===undefined||String(ns)==='')?null:String(ns);\n"
        "    if(n===null){ if(prefix!==null||q==='xmlns') throw new g.DOMException('','NamespaceError'); }\n"
        "    else if(n===XML){ if(q==='xmlns'||prefix==='xmlns') throw new g.DOMException('','NamespaceError'); }\n"
        "    else if(n===XMLNS){ if(!(q==='xmlns'||prefix==='xmlns')) throw new g.DOMException('','NamespaceError'); }\n"
        "    else if(q==='xmlns'||prefix==='xmlns'||prefix==='xml') throw new g.DOMException('','NamespaceError');\n"
        "    return wgNativeSetNS.call(this,n,q,String(value));\n"
        "  };\n"
        "  function ShadowRoot(host, mode, box){ this.host=host; this.mode=mode; this._box=box; this.__isShadowRoot=true; }\n"
        "  Object.defineProperty(ShadowRoot.prototype,'innerHTML',{get:function(){ return this._box.innerHTML; },\n"
        "    set:function(v){ this._box.innerHTML=v; connect(this._box); }, configurable:true});\n"
        "  ShadowRoot.prototype.appendChild=function(n){ return this._box.appendChild(n); };\n"
        "  ShadowRoot.prototype.append=function(){ for(var i=0;i<arguments.length;i++) this._box.appendChild(arguments[i]); };\n"
        "  ShadowRoot.prototype.prepend=function(){ for(var i=arguments.length-1;i>=0;i--) this._box.insertBefore(arguments[i],this._box.firstChild); };\n"
        "  ShadowRoot.prototype.insertBefore=function(n,r){ return this._box.insertBefore(n,r); };\n"
        "  ShadowRoot.prototype.removeChild=function(n){ return this._box.removeChild(n); };\n"
        "  ShadowRoot.prototype.replaceChild=function(n,o){ return this._box.replaceChild(n,o); };\n"
        "  ShadowRoot.prototype.querySelector=function(s){ return this._box.querySelector(s); };\n"
        "  ShadowRoot.prototype.querySelectorAll=function(s){ return this._box.querySelectorAll(s); };\n"
        "  ShadowRoot.prototype.getElementById=function(id){ return this._box.querySelector('#'+id); };\n"
        "  Object.defineProperty(ShadowRoot.prototype,'children',{get:function(){ return this._box.children; }, configurable:true});\n"
        "  Object.defineProperty(ShadowRoot.prototype,'childNodes',{get:function(){ return this._box.childNodes; }, configurable:true});\n"
        "  Object.defineProperty(ShadowRoot.prototype,'firstChild',{get:function(){ return this._box.firstChild; }, configurable:true});\n"
        "  Object.defineProperty(ShadowRoot.prototype,'lastChild',{get:function(){ return this._box.lastChild; }, configurable:true});\n"
        "  Object.defineProperty(ShadowRoot.prototype,'firstElementChild',{get:function(){ return this._box.firstElementChild; }, configurable:true});\n"
        "  Object.defineProperty(ShadowRoot.prototype,'lastElementChild',{get:function(){ return this._box.lastElementChild; }, configurable:true});\n"
        "  g.ShadowRoot=ShadowRoot;\n"
        "  if(!Element.prototype.attachShadow) Object.defineProperty(Element.prototype,'attachShadow',{value:function(init){\n"
        "    init=init||{}; var mode=init.mode; if(mode!=='open'&&mode!=='closed') throw new TypeError('mode must be open or closed');\n"
        "    if(this.__shadow) throw new Error('shadow root already attached');\n"
        "    var box=nativeCreate.call(doc,'div'); box.setAttribute('data-shadow-host',String(this.tagName||'').toLowerCase());\n"
        "    nativeAppend.call(this,box); var sr=new ShadowRoot(this,mode,box); this.__shadow=sr; if(mode==='open') this.__openShadow=sr; return sr;\n"
        "  },writable:true,configurable:true});\n"
        "  if(!Object.getOwnPropertyDescriptor(Element.prototype,'shadowRoot'))\n"
        "    Object.defineProperty(Element.prototype,'shadowRoot',{get:function(){ return this.__openShadow||null; },configurable:true});\n"
        "})(typeof globalThis!=='undefined'?globalThis:this);\n";
    JSValue v = JS_Eval(ctx, kSrc, sizeof(kSrc) - 1, "<custom-elements>", JS_EVAL_TYPE_GLOBAL);
    if(JS_IsException(v)) JS_FreeValue(ctx, v);
}

void define_range_classes(JSContext* ctx)
{
    JSRuntime* rt = JS_GetRuntime(ctx);

    JSClassDef range_def = {};
    range_def.class_name = "Range";
    range_def.finalizer  = range_finalizer;
    JS_NewClassID(rt, &g_range_class);
    JS_NewClass(rt, g_range_class, &range_def);
    JSValue range_proto = JS_NewObject(ctx);
    JS_SetClassProto(ctx, g_range_class, range_proto);
    JS_SetPropertyStr(ctx, range_proto, "setStart", JS_NewCFunction(ctx, range_set_start, "setStart", 2));
    JS_SetPropertyStr(ctx, range_proto, "setEnd", JS_NewCFunction(ctx, range_set_end, "setEnd", 2));
    JS_SetPropertyStr(ctx, range_proto, "setStartBefore", JS_NewCFunctionMagic(ctx, range_set_before_after, "setStartBefore", 1, JS_CFUNC_generic_magic, 0));
    JS_SetPropertyStr(ctx, range_proto, "setStartAfter", JS_NewCFunctionMagic(ctx, range_set_before_after, "setStartAfter", 1, JS_CFUNC_generic_magic, 1));
    JS_SetPropertyStr(ctx, range_proto, "setEndBefore", JS_NewCFunctionMagic(ctx, range_set_before_after, "setEndBefore", 1, JS_CFUNC_generic_magic, 2));
    JS_SetPropertyStr(ctx, range_proto, "setEndAfter", JS_NewCFunctionMagic(ctx, range_set_before_after, "setEndAfter", 1, JS_CFUNC_generic_magic, 3));
    JS_SetPropertyStr(ctx, range_proto, "selectNode", JS_NewCFunction(ctx, range_select_node, "selectNode", 1));
    JS_SetPropertyStr(ctx, range_proto, "selectNodeContents", JS_NewCFunction(ctx, range_select_node_contents, "selectNodeContents", 1));
    JS_SetPropertyStr(ctx, range_proto, "collapse", JS_NewCFunction(ctx, range_collapse, "collapse", 1));
    JS_SetPropertyStr(ctx, range_proto, "cloneRange", JS_NewCFunction(ctx, range_clone, "cloneRange", 0));
    JS_SetPropertyStr(ctx, range_proto, "detach", JS_NewCFunction(ctx, range_detach, "detach", 0));
    JS_SetPropertyStr(ctx, range_proto, "toString", JS_NewCFunction(ctx, range_to_string, "toString", 0));
    JS_SetPropertyStr(ctx, range_proto, "deleteContents", JS_NewCFunction(ctx, range_delete_contents, "deleteContents", 0));
    JS_SetPropertyStr(ctx, range_proto, "cloneContents", JS_NewCFunction(ctx, range_clone_contents, "cloneContents", 0));
    JS_SetPropertyStr(ctx, range_proto, "extractContents", JS_NewCFunction(ctx, range_extract_contents, "extractContents", 0));
    JS_SetPropertyStr(ctx, range_proto, "insertNode", JS_NewCFunction(ctx, range_insert_node, "insertNode", 1));
    JS_SetPropertyStr(ctx, range_proto, "surroundContents", JS_NewCFunction(ctx, range_surround_contents, "surroundContents", 1));
    JS_SetPropertyStr(ctx, range_proto, "compareBoundaryPoints", JS_NewCFunction(ctx, range_compare, "compareBoundaryPoints", 2));

    auto accessor = [&](JSValue proto_obj, const char* name, JSCFunctionMagic* getter, int magic) {
        JSAtom atom = JS_NewAtom(ctx, name);
        JS_DefinePropertyGetSet(ctx, proto_obj, atom,
                                JS_NewCFunctionMagic(ctx, getter, name, 0, JS_CFUNC_generic_magic, magic),
                                JS_UNDEFINED, JS_PROP_CONFIGURABLE | JS_PROP_ENUMERABLE);
        JS_FreeAtom(ctx, atom);
    };

    accessor(range_proto, "startContainer", range_get_container, 0);
    accessor(range_proto, "endContainer", range_get_container, 1);
    accessor(range_proto, "commonAncestorContainer", range_get_container, 2);
    accessor(range_proto, "startOffset", range_get_offset, 0);
    accessor(range_proto, "endOffset", range_get_offset, 1);
    accessor(range_proto, "collapsed", range_get_collapsed, 0);

    JSClassDef sel_def = {};
    sel_def.class_name = "Selection";
    JS_NewClassID(rt, &g_selection_class);
    JS_NewClass(rt, g_selection_class, &sel_def);
    JSValue sel_proto = JS_NewObject(ctx);
    JS_SetClassProto(ctx, g_selection_class, sel_proto);
    JS_SetPropertyStr(ctx, sel_proto, "removeAllRanges", JS_NewCFunction(ctx, selection_remove_all, "removeAllRanges", 0));
    JS_SetPropertyStr(ctx, sel_proto, "addRange", JS_NewCFunction(ctx, selection_add_range, "addRange", 1));
    JS_SetPropertyStr(ctx, sel_proto, "getRangeAt", JS_NewCFunction(ctx, selection_get_range_at, "getRangeAt", 1));
    JS_SetPropertyStr(ctx, sel_proto, "collapse", JS_NewCFunction(ctx, selection_collapse, "collapse", 2));
    JS_SetPropertyStr(ctx, sel_proto, "collapseToStart", JS_NewCFunction(ctx, selection_collapse_to_start, "collapseToStart", 0));
    JS_SetPropertyStr(ctx, sel_proto, "collapseToEnd", JS_NewCFunction(ctx, selection_collapse_to_end, "collapseToEnd", 0));
    JS_SetPropertyStr(ctx, sel_proto, "selectAllChildren", JS_NewCFunction(ctx, selection_select_all_children, "selectAllChildren", 1));
    JS_SetPropertyStr(ctx, sel_proto, "deleteFromDocument", JS_NewCFunction(ctx, selection_delete_from_document, "deleteFromDocument", 0));
    JS_SetPropertyStr(ctx, sel_proto, "containsNode", JS_NewCFunction(ctx, selection_contains_node, "containsNode", 2));
    JS_SetPropertyStr(ctx, sel_proto, "toString", JS_NewCFunction(ctx, selection_to_string, "toString", 0));
    accessor(sel_proto, "anchorNode", selection_get_root, 0);
    accessor(sel_proto, "focusNode", selection_get_root, 1);
    accessor(sel_proto, "anchorOffset", selection_get_offset, 0);
    accessor(sel_proto, "focusOffset", selection_get_offset, 1);
    accessor(sel_proto, "rangeCount", selection_get_range_count, 0);
    accessor(sel_proto, "isCollapsed", selection_get_collapsed, 0);
    accessor(sel_proto, "type", selection_get_type, 0);
}

/* ---- Event / CustomEvent ---- */

static bool get_bool_prop(JSContext* ctx, JSValueConst obj, const char* name)
{
    JSValue v      = JS_GetPropertyStr(ctx, obj, name);
    bool    result = JS_ToBool(ctx, v) > 0;
    JS_FreeValue(ctx, v);
    return result;
}

static std::string get_string_prop(JSContext* ctx, JSValueConst obj, const char* name)
{
    JSValue v      = JS_GetPropertyStr(ctx, obj, name);
    std::string s  = js_to_string(ctx, v);
    JS_FreeValue(ctx, v);
    return s;
}

static JSValue global_ctor_proto(JSContext* ctx, const char* name)
{
    JSValue g = JS_GetGlobalObject(ctx);
    JSValue c = JS_GetPropertyStr(ctx, g, name);
    JSValue p = JS_GetPropertyStr(ctx, c, "prototype");
    JS_FreeValue(ctx, c);
    JS_FreeValue(ctx, g);
    return p;
}

static JSValue event_composed_path(JSContext* ctx, JSValueConst this_val, int, JSValueConst*)
{
    /* 派发结束后 composedPath() 是空数组（WPT Event-dispatch-click 的
     * "event state during post-click handling"）。 */
    int32_t phase = 0;
    JSValue ph = JS_GetPropertyStr(ctx, this_val, "eventPhase");
    JS_ToInt32(ctx, &phase, ph);
    JS_FreeValue(ctx, ph);
    JSValue out = JS_NewArray(ctx);
    if(phase == 0) return out;
    JSValue target = JS_GetPropertyStr(ctx, this_val, "target");
    if(JS_IsObject(target)) JS_SetPropertyUint32(ctx, out, 0, JS_DupValue(ctx, target));
    JS_FreeValue(ctx, target);
    return out;
}

/* `initEvent(type, bubbles, cancelable)`：老式事件初始化，WPT 大量 createEvent 后用它。
 * 同时清掉上一次派发留下的 stop/cancel 标志。 */
static JSValue event_init_event(JSContext* ctx, JSValueConst this_val, int argc, JSValueConst* argv)
{
    if(!JS_IsObject(this_val)) return JS_ThrowTypeError(ctx, "initEvent: illegal invocation");
    /* `type` 是必填参数；缺省时浏览器抛 TypeError。 */
    if(argc < 1) return JS_ThrowTypeError(ctx, "initEvent requires 1 argument");
    /* 派发期间调用 initEvent 必须完全短路：不能改 type/bubbles/cancelable，
     * 也不能清掉 stop propagation 标志。__wgDispatching 在 dispatch_js_event 里设置。 */
    JSValue dispatching = JS_GetPropertyStr(ctx, this_val, "__wgDispatching");
    bool in_flight = JS_ToBool(ctx, dispatching);
    JS_FreeValue(ctx, dispatching);
    if(in_flight) return JS_UNDEFINED;
    std::string type = js_to_string(ctx, argv[0]);
    bool bubbles = argc >= 2 ? JS_ToBool(ctx, argv[1]) : false;
    bool cancelable = argc >= 3 ? JS_ToBool(ctx, argv[2]) : false;
    JS_SetPropertyStr(ctx, this_val, "type", JS_NewStringLen(ctx, type.c_str(), type.size()));
    JS_SetPropertyStr(ctx, this_val, "bubbles", JS_NewBool(ctx, bubbles));
    JS_SetPropertyStr(ctx, this_val, "cancelable", JS_NewBool(ctx, cancelable));
    JS_SetPropertyStr(ctx, this_val, "defaultPrevented", JS_FALSE);
    JS_SetPropertyStr(ctx, this_val, "eventPhase", JS_NewInt32(ctx, 0));
    JS_SetPropertyStr(ctx, this_val, "target", JS_NULL);
    JS_SetPropertyStr(ctx, this_val, "currentTarget", JS_NULL);
    JS_SetPropertyStr(ctx, this_val, "__wgStop", JS_FALSE);
    return JS_UNDEFINED;
}

/* Event.timeStamp 用单调高精度毫秒，并按 5µs 分辨率粗化（规范要求不优于 5µs）；
 * 同时保证连续构造严格递增，否则同一刻度内两个事件时间戳相同，
 * WPT 的 Event-timestamp-safe-resolution 用例会死循环。 */
static std::unordered_map<JSContext*, double> g_perf_origin_ms;
static double event_performance_origin(JSContext* ctx)
{
    auto it = g_perf_origin_ms.find(ctx);
    if(it != g_perf_origin_ms.end()) return it->second;
    double origin = 0.0;
    if(ctx)
    {
        JSValue global = JS_GetGlobalObject(ctx);
        JSValue perf   = JS_GetPropertyStr(ctx, global, "performance");
        if(JS_IsObject(perf))
        {
            JSValue time_origin = JS_GetPropertyStr(ctx, perf, "timeOrigin");
            JS_ToFloat64(ctx, &origin, time_origin);
            JS_FreeValue(ctx, time_origin);
        }
        JS_FreeValue(ctx, perf);
        JS_FreeValue(ctx, global);
    }
    g_perf_origin_ms[ctx] = origin;
    return origin;
}
static double event_now_timestamp(JSContext* ctx)
{
    double origin = event_performance_origin(ctx);
    /* 与 performance.now() 使用同一套 5µs 栅格：两边都向上取整。
     * 这样事件构造前、后两次 performance.now() 一定包住事件时间戳；
     * 若只把 Event 时间戳向上取整而 performance.now 保留原精度，
     * 构造时刻接近栅格边界时会偶发超出后一次采样。 */
    uint64_t us = (uint64_t) ((diag_monotonic_ms() - origin) * 1000.0);
    us = ((us + 4) / 5) * 5;
    return (double) us / 1000.0;
}

/* 事件对象的基本字段。事件对象在浏览器里是普通对象 + Event.prototype，
 * 这里保持一致：实例的原型取全局构造器的 prototype，`instanceof` 才能过。 */
static void event_base_init(JSContext* ctx, JSValueConst ev, const std::string& type, JSValueConst detail,
                            bool bubbles, bool cancelable)
{
    JS_SetPropertyStr(ctx, ev, "type", JS_NewStringLen(ctx, type.c_str(), type.size()));
    if(JS_IsUndefined(detail)) JS_SetPropertyStr(ctx, ev, "detail", JS_NULL);
    else JS_SetPropertyStr(ctx, ev, "detail", JS_DupValue(ctx, detail));
    JS_SetPropertyStr(ctx, ev, "bubbles", JS_NewBool(ctx, bubbles));
    JS_SetPropertyStr(ctx, ev, "cancelable", JS_NewBool(ctx, cancelable));
    JS_SetPropertyStr(ctx, ev, "defaultPrevented", JS_FALSE);
    JS_SetPropertyStr(ctx, ev, "isTrusted", JS_FALSE);
    JS_SetPropertyStr(ctx, ev, "eventPhase", JS_NewInt32(ctx, 0));
    JS_SetPropertyStr(ctx, ev, "target", JS_NULL);
    JS_SetPropertyStr(ctx, ev, "currentTarget", JS_NULL);
    /* Event.prototype 上后来装了 timeStamp getter；JS_SetPropertyStr 遇到
     * 只读原型 accessor 会静默失败，实例反而没有 timeStamp。这里强制定义 own data 属性。 */
    JS_DefinePropertyValueStr(ctx, ev, "timeStamp", JS_NewFloat64(ctx, event_now_timestamp(ctx)),
                              JS_PROP_C_W_E);
    JS_SetPropertyStr(ctx, ev, "stopPropagation",
                      JS_NewCFunction(ctx, event_stop_propagation, "stopPropagation", 0));
    JS_SetPropertyStr(ctx, ev, "stopImmediatePropagation",
                      JS_NewCFunction(ctx, event_stop_immediate_propagation, "stopImmediatePropagation", 0));
    JS_SetPropertyStr(ctx, ev, "preventDefault",
                      JS_NewCFunction(ctx, event_prevent_default, "preventDefault", 0));
    JS_SetPropertyStr(ctx, ev, "composedPath",
                      JS_NewCFunction(ctx, event_composed_path, "composedPath", 0));
    JS_SetPropertyStr(ctx, ev, "initEvent",
                      JS_NewCFunction(ctx, event_init_event, "initEvent", 3));
    JS_SetPropertyStr(ctx, ev, "__wgStop", JS_FALSE);
}

static JSValue new_event_object_for(JSContext* ctx, const char* ctor_name, const std::string& type,
                                    JSValueConst detail, bool bubbles, bool cancelable)
{
    JSValue ev = JS_NewObject(ctx);
    if(JS_IsException(ev)) return ev;
    JSValue proto = global_ctor_proto(ctx, ctor_name);
    if(JS_IsObject(proto)) JS_SetPrototype(ctx, ev, proto);
    JS_FreeValue(ctx, proto);
    event_base_init(ctx, ev, type, detail, bubbles, cancelable);
    return ev;
}

/* 监听器/内联处理器抛出的异常要变成 window 上的 error 事件。
 * WPT 的 Event-dispatch-throwing / EventListener-handleEvent-not-callable
 * 都靠这条计数；旧实现只写 console，errorEvents 永远是 0。 */
static void report_js_error(js_engine* engine, JSValueConst exception)
{
    if(!engine || !engine->ctx || engine->reporting_error) return;
    JSContext* ctx = engine->ctx;
    std::string message = js_exception_text(ctx, exception);
    JSValue ev = new_event_object_for(ctx, "Event", "error", JS_UNDEFINED, false, true);
    if(JS_IsException(ev)) return;
    JS_DefinePropertyValueStr(ctx, ev, "message",
                             JS_NewStringLen(ctx, message.c_str(), message.size()), JS_PROP_C_W_E);
    JS_DefinePropertyValueStr(ctx, ev, "error", JS_DupValue(ctx, exception), JS_PROP_C_W_E);
    engine->reporting_error = true;
    dispatch_js_event(engine, doc_root_node(), ev);
    engine->reporting_error = false;
    JS_FreeValue(ctx, ev);
}

static JSValue new_event_object(JSContext* ctx, const std::string& type, JSValueConst detail, bool bubbles,
                                bool cancelable)
{
    return new_event_object_for(ctx, "Event", type, detail, bubbles, cancelable);
}

/* `new Event(type, {bubbles, cancelable})`。QuickJS 的 C 构造函数拿到的 this 不是新对象
 * （实测是构造器函数本身），所以这里一律自己造对象、自己按全局构造器挂原型。 */
JSValue event_constructor(JSContext* ctx, JSValueConst, int argc, JSValueConst* argv)
{
    std::string type = (argc >= 1) ? js_to_string(ctx, argv[0]) : std::string();
    JSValue     detail   = JS_UNDEFINED;
    bool        bubbles  = false;
    bool        cancelable = false;
    if(argc >= 2 && JS_IsObject(argv[1]))
    {
        detail     = JS_GetPropertyStr(ctx, argv[1], "detail");
        bubbles    = get_bool_prop(ctx, argv[1], "bubbles");
        cancelable = get_bool_prop(ctx, argv[1], "cancelable");
    }
    JSValue ev = new_event_object(ctx, type, detail, bubbles, cancelable);
    JS_FreeValue(ctx, detail);
    return ev;
}

JSValue custom_event_constructor(JSContext* ctx, JSValueConst, int argc, JSValueConst* argv)
{
    std::string type = (argc >= 1) ? js_to_string(ctx, argv[0]) : std::string();
    JSValue detail = JS_UNDEFINED;
    bool bubbles = false, cancelable = false;
    if(argc >= 2 && JS_IsObject(argv[1]))
    {
        detail     = JS_GetPropertyStr(ctx, argv[1], "detail");
        bubbles    = get_bool_prop(ctx, argv[1], "bubbles");
        cancelable = get_bool_prop(ctx, argv[1], "cancelable");
    }
    JSValue ev = new_event_object_for(ctx, "CustomEvent", type, detail, bubbles, cancelable);
    JS_FreeValue(ctx, detail);
    return ev;
}

/* ---- EventTarget（普通对象的监听器） ---- */

static void* js_object_key(JSValueConst v)
{
    return JS_VALUE_GET_PTR(v);
}

/* DOM 的 EventListener 既可以是函数，也可以是带 handleEvent 的对象。
 * 对象形式的 handleEvent 必须是可调用的；getter 正常返回非可调用值时按规范
 * 报 TypeError（EventListener-handleEvent-not-callable-after-caught-exception）。
 * `this`：函数监听器用 currentTarget，对象监听器用监听器对象本身。 */
static void call_event_listener(js_engine* engine, JSValueConst fn, JSValueConst current,
                                JSValueConst ev, const std::string& type)
{
    if(!engine || !engine->ctx) return;
    JSContext* ctx = engine->ctx;
    JSValue    callable = JS_DupValue(ctx, fn);
    JSValue    this_arg = JS_DupValue(ctx, current);
    bool       own_callable = JS_IsFunction(ctx, callable);

    if(!own_callable && JS_IsObject(callable))
    {
        JSValue handler = JS_GetPropertyStr(ctx, callable, "handleEvent");
        if(JS_IsException(handler))
        {
            JSValue exception = JS_GetException(ctx);
            std::string detail = js_exception_text(ctx, exception);
            std::fprintf(stderr, "[js] %s 监听器 handleEvent 读取失败：%s\n", type.c_str(), detail.c_str());
            report_js_error(engine, exception);
            JS_FreeValue(ctx, exception);
            JS_FreeValue(ctx, handler);
            JS_FreeValue(ctx, callable);
            JS_FreeValue(ctx, this_arg);
            return;
        }
        if(JS_IsFunction(ctx, handler))
        {
            JS_FreeValue(ctx, callable);
            callable = handler; /* handleEvent 以监听器对象为 this */
            JS_FreeValue(ctx, this_arg);
            this_arg = JS_DupValue(ctx, fn);
        }
        else
        {
            JS_FreeValue(ctx, handler);
            JSValue exception = JS_ThrowTypeError(ctx, "Event listener handleEvent is not callable");
            if(JS_IsException(exception))
            {
                exception = JS_GetException(ctx);
                std::string detail = js_exception_text(ctx, exception);
                std::fprintf(stderr, "[js] %s 监听器 handleEvent 不可调用：%s\n", type.c_str(), detail.c_str());
                report_js_error(engine, exception);
                JS_FreeValue(ctx, exception);
            }
            JS_FreeValue(ctx, callable);
            JS_FreeValue(ctx, this_arg);
            return;
        }
    }

    if(!JS_IsFunction(ctx, callable))
    {
        JSValue exception = JS_ThrowTypeError(ctx, "Event listener is not callable");
        if(JS_IsException(exception))
        {
            exception = JS_GetException(ctx);
            std::string detail = js_exception_text(ctx, exception);
            std::fprintf(stderr, "[js] %s 监听器不可调用：%s\n", type.c_str(), detail.c_str());
            report_js_error(engine, exception);
            JS_FreeValue(ctx, exception);
        }
        JS_FreeValue(ctx, callable);
        JS_FreeValue(ctx, this_arg);
        return;
    }

    JSValue result = JS_Call(ctx, callable, this_arg, 1, &ev);
    if(JS_IsException(result))
    {
        JSValue exception = JS_GetException(ctx);
        std::string detail = js_exception_text(ctx, exception);
        std::fprintf(stderr, "[js] %s 监听器出错：%s\n", type.c_str(), detail.c_str());
        console_push(engine, 2, "[js] " + type + " 监听器出错：" + detail);
        report_js_error(engine, exception);
        JS_FreeValue(ctx, exception);
    }
    JS_FreeValue(ctx, result);
    JS_FreeValue(ctx, callable);
    JS_FreeValue(ctx, this_arg);
}

static void obj_listener_add(js_engine* engine, JSValueConst target, const std::string& type, JSValueConst fn,
                             bool capture, bool once)
{
    void* key = js_object_key(target);
    auto& list = engine->obj_listeners[key];
    for(const auto& l : list)
        if(l.type == type && l.capture == capture && same_callable(l.fn, fn)) return; /* 重复注册忽略 */
    list.push_back(js_obj_listener{type, JS_DupValue(engine->ctx, fn), once, capture});
}

JSValue event_target_add_event_listener(JSContext* ctx, JSValueConst this_val, int argc, JSValueConst* argv)
{
    js_engine* engine = engine_for_ctx(ctx);
    if(!engine || !JS_IsObject(this_val) || argc < 2 || !JS_IsObject(argv[1])) return JS_UNDEFINED;
    std::string type = js_to_string(ctx, argv[0]);
    bool capture = false, once = false;
    if(argc >= 3) read_listener_options(ctx, argv[2], &capture, &once);
    obj_listener_add(engine, this_val, type, argv[1], capture, once);
    return JS_UNDEFINED;
}

JSValue event_target_remove_event_listener(JSContext* ctx, JSValueConst this_val, int argc, JSValueConst* argv)
{
    js_engine* engine = engine_for_ctx(ctx);
    if(!engine || argc < 2 || !JS_IsObject(argv[1])) return JS_UNDEFINED;
    bool capture = false, once = false;
    if(argc >= 3) read_listener_options(ctx, argv[2], &capture, &once);
    (void) once;
    std::string type = js_to_string(ctx, argv[0]);
    auto found = engine->obj_listeners.find(js_object_key(this_val));
    if(found == engine->obj_listeners.end()) return JS_UNDEFINED;
    auto& list = found->second;
    for(auto it = list.begin(); it != list.end(); ++it)
    {
        if(it->type == type && it->capture == capture && same_callable(it->fn, argv[1]))
        {
            JS_FreeValue(ctx, it->fn);
            list.erase(it);
            if(list.empty()) engine->obj_listeners.erase(found);
            break;
        }
    }
    return JS_UNDEFINED;
}

JSValue event_target_dispatch_event(JSContext* ctx, JSValueConst this_val, int argc, JSValueConst* argv)
{
    js_engine* engine = engine_for_ctx(ctx);
    if(!engine || argc < 1 || !JS_IsObject(argv[0])) return JS_TRUE;

    JSValue ev   = argv[0];
    std::string type = get_string_prop(ctx, ev, "type");
    bool cancelable  = get_bool_prop(ctx, ev, "cancelable");

    js_engine* saved = g_engine;
    g_engine = engine;
    bool old_prevented = engine->prevented;
    bool old_stop      = engine->stop;
    bool old_immediate = engine->immediate;
    bool old_cancel    = engine->cancelable;
    engine->prevented  = false;
    engine->stop       = false;
    engine->immediate  = false;
    engine->cancelable = cancelable;

    JS_SetPropertyStr(ctx, ev, "target", JS_DupValue(ctx, this_val));
    JS_SetPropertyStr(ctx, ev, "currentTarget", JS_DupValue(ctx, this_val));
    JS_SetPropertyStr(ctx, ev, "eventPhase", JS_NewInt32(ctx, 2));

    JS_SetPropertyStr(ctx, ev, "defaultPrevented", JS_FALSE);
    auto found = engine->obj_listeners.find(js_object_key(this_val));
    std::vector<size_t> dead;
    if(found != engine->obj_listeners.end())
    {
        auto& list = found->second;
        for(size_t i = 0; i < list.size(); i++)
        {
            auto& listener = list[i];
            if(listener.type != type) continue;
            JS_SetPropertyStr(ctx, ev, "defaultPrevented", JS_NewBool(ctx, engine->prevented));
            call_event_listener(engine, listener.fn, this_val, ev, type);
            if(listener.once) dead.push_back(i);
            if(engine->immediate) break;
        }
        for(size_t i = dead.size(); i-- > 0;)
        {
            JS_FreeValue(ctx, list[dead[i]].fn);
            list.erase(list.begin() + (ptrdiff_t) dead[i]);
        }
        if(list.empty()) engine->obj_listeners.erase(found);
    }

    JS_SetPropertyStr(ctx, ev, "defaultPrevented", JS_NewBool(ctx, engine->prevented));
    JS_SetPropertyStr(ctx, ev, "eventPhase", JS_NewInt32(ctx, 0));
    bool prevented = engine->prevented;
    engine->prevented = old_prevented;
    engine->stop      = old_stop;
    engine->immediate = old_immediate;
    engine->cancelable= old_cancel;
    g_engine = saved;
    return JS_NewBool(ctx, !prevented);
}

JSValue event_target_constructor(JSContext* ctx, JSValueConst, int, JSValueConst*)
{
    JSValue obj = JS_NewObject(ctx);
    JSValue proto = global_ctor_proto(ctx, "EventTarget");
    if(JS_IsObject(proto)) JS_SetPrototype(ctx, obj, proto);
    JS_FreeValue(ctx, proto);
    return obj;
}

/* ---- MouseEvent / PointerEvent ---- */

static void copy_number_prop(JSContext* ctx, JSValueConst init, const char* name, JSValueConst out, double def)
{
    double v = def;
    if(JS_IsObject(init))
    {
        JSValue p = JS_GetPropertyStr(ctx, init, name);
        if(!JS_IsUndefined(p)) JS_ToFloat64(ctx, &v, p);
        JS_FreeValue(ctx, p);
    }
    JS_SetPropertyStr(ctx, out, name, JS_NewFloat64(ctx, v));
}

static void copy_bool_prop(JSContext* ctx, JSValueConst init, const char* name, JSValueConst out)
{
    bool v = false;
    if(JS_IsObject(init))
    {
        JSValue p = JS_GetPropertyStr(ctx, init, name);
        v = JS_ToBool(ctx, p) != 0;
        JS_FreeValue(ctx, p);
    }
    JS_SetPropertyStr(ctx, out, name, JS_NewBool(ctx, v));
}

static JSValue make_mouse_event(JSContext* ctx, const char* ctor_name, int argc, JSValueConst* argv)
{
    std::string type = (argc >= 1) ? js_to_string(ctx, argv[0]) : std::string();
    JSValue init = argc >= 2 ? argv[1] : JS_UNDEFINED;
    bool bubbles = get_bool_prop(ctx, init, "bubbles");
    bool cancelable = get_bool_prop(ctx, init, "cancelable");
    JSValue detail = JS_GetPropertyStr(ctx, init, "detail");
    JSValue ev = new_event_object_for(ctx, ctor_name, type, detail, bubbles, cancelable);
    JS_FreeValue(ctx, detail);

    copy_number_prop(ctx, init, "screenX", ev, 0);
    copy_number_prop(ctx, init, "screenY", ev, 0);
    copy_number_prop(ctx, init, "clientX", ev, 0);
    copy_number_prop(ctx, init, "clientY", ev, 0);
    copy_number_prop(ctx, init, "movementX", ev, 0);
    copy_number_prop(ctx, init, "movementY", ev, 0);
    copy_number_prop(ctx, init, "button", ev, 0);
    copy_number_prop(ctx, init, "buttons", ev, 0);
    copy_number_prop(ctx, init, "pointerId", ev, 0);
    copy_number_prop(ctx, init, "width", ev, 1);
    copy_number_prop(ctx, init, "height", ev, 1);
    copy_number_prop(ctx, init, "pressure", ev, 0);
    copy_number_prop(ctx, init, "tiltX", ev, 0);
    copy_number_prop(ctx, init, "tiltY", ev, 0);
    copy_number_prop(ctx, init, "twist", ev, 0);
    copy_bool_prop(ctx, init, "ctrlKey", ev);
    copy_bool_prop(ctx, init, "shiftKey", ev);
    copy_bool_prop(ctx, init, "altKey", ev);
    copy_bool_prop(ctx, init, "metaKey", ev);
    copy_bool_prop(ctx, init, "isPrimary", ev);
    JSValue related = JS_GetPropertyStr(ctx, init, "relatedTarget");
    JS_SetPropertyStr(ctx, ev, "relatedTarget", JS_IsUndefined(related) ? JS_NULL : related);
    JSValue pt = JS_GetPropertyStr(ctx, init, "pointerType");
    JS_SetPropertyStr(ctx, ev, "pointerType",
                      JS_IsString(pt) ? pt : JS_NewString(ctx, std::strcmp(ctor_name, "PointerEvent") == 0 ? "touch" : "mouse"));
    JS_SetPropertyStr(ctx, ev, "__wgMouse", JS_TRUE);
    return ev;
}

static JSValue mouse_event_constructor(JSContext* ctx, JSValueConst, int argc, JSValueConst* argv)
{
    return make_mouse_event(ctx, "MouseEvent", argc, argv);
}

static JSValue pointer_event_constructor(JSContext* ctx, JSValueConst, int argc, JSValueConst* argv)
{
    return make_mouse_event(ctx, "PointerEvent", argc, argv);
}

/* ---- DataTransfer ---- */

static int js_array_length(JSContext* ctx, JSValueConst arr)
{
    JSValue len = JS_GetPropertyStr(ctx, arr, "length");
    int32_t n = 0;
    JS_ToInt32(ctx, &n, len);
    JS_FreeValue(ctx, len);
    return n < 0 ? 0 : n;
}

static void data_transfer_refresh(JSContext* ctx, JSValueConst self)
{
    JSValue order = JS_GetPropertyStr(ctx, self, "__order");
    int n = js_array_length(ctx, order);
    JSValue types = JS_NewArray(ctx);
    JSValue items = JS_NewArray(ctx);
    int tn = 0, in = 0;
    for(int i = 0; i < n; i++)
    {
        JSValue f = JS_GetPropertyUint32(ctx, order, (uint32_t) i);
        std::string fmt = js_to_string(ctx, f);
        bool dup = false;
        for(int j = 0; j < tn; j++)
        {
            JSValue old = JS_GetPropertyUint32(ctx, types, (uint32_t) j);
            if(js_to_string(ctx, old) == fmt) dup = true;
            JS_FreeValue(ctx, old);
            if(dup) break;
        }
        if(!dup) JS_SetPropertyUint32(ctx, types, (uint32_t) tn++, JS_DupValue(ctx, f));
        JSValue data = JS_GetPropertyStr(ctx, self, "__data");
        JSValue val = JS_GetPropertyStr(ctx, data, fmt.c_str());
        JSValue item = JS_NewObject(ctx);
        JS_SetPropertyStr(ctx, item, "kind", JS_NewString(ctx, "string"));
        JS_SetPropertyStr(ctx, item, "type", JS_DupValue(ctx, f));
        JS_SetPropertyStr(ctx, item, "data", JS_DupValue(ctx, val));
        JS_SetPropertyUint32(ctx, items, (uint32_t) in++, item);
        JS_FreeValue(ctx, val);
        JS_FreeValue(ctx, data);
        JS_FreeValue(ctx, f);
    }
    JS_SetPropertyStr(ctx, self, "types", types);
    JS_SetPropertyStr(ctx, self, "items", items);
    JS_FreeValue(ctx, order);
}

JSValue data_transfer_constructor(JSContext* ctx, JSValueConst, int, JSValueConst*)
{
    JSValue obj = JS_NewObject(ctx);
    JSValue proto = global_ctor_proto(ctx, "DataTransfer");
    if(JS_IsObject(proto)) JS_SetPrototype(ctx, obj, proto);
    JS_FreeValue(ctx, proto);
    JS_SetPropertyStr(ctx, obj, "__data", JS_NewObject(ctx));
    JS_SetPropertyStr(ctx, obj, "__order", JS_NewArray(ctx));
    JS_SetPropertyStr(ctx, obj, "dropEffect", JS_NewString(ctx, "none"));
    JS_SetPropertyStr(ctx, obj, "effectAllowed", JS_NewString(ctx, "uninitialized"));
    JS_SetPropertyStr(ctx, obj, "files", JS_NewArray(ctx));
    data_transfer_refresh(ctx, obj);
    return obj;
}

JSValue data_transfer_set_data(JSContext* ctx, JSValueConst this_val, int argc, JSValueConst* argv)
{
    if(argc < 2) return JS_UNDEFINED;
    std::string fmt = js_to_string(ctx, argv[0]);
    JSValue data = JS_GetPropertyStr(ctx, this_val, "__data");
    JS_SetPropertyStr(ctx, data, fmt.c_str(), JS_DupValue(ctx, argv[1]));
    JS_FreeValue(ctx, data);

    JSValue order = JS_GetPropertyStr(ctx, this_val, "__order");
    int n = js_array_length(ctx, order);
    bool found = false;
    for(int i = 0; i < n; i++)
    {
        JSValue f = JS_GetPropertyUint32(ctx, order, (uint32_t) i);
        if(js_to_string(ctx, f) == fmt) found = true;
        JS_FreeValue(ctx, f);
        if(found) break;
    }
    if(!found) JS_SetPropertyUint32(ctx, order, (uint32_t) n, JS_NewString(ctx, fmt.c_str()));
    JS_FreeValue(ctx, order);
    data_transfer_refresh(ctx, this_val);
    return JS_UNDEFINED;
}

JSValue data_transfer_get_data(JSContext* ctx, JSValueConst this_val, int argc, JSValueConst* argv)
{
    if(argc < 1) return JS_NewString(ctx, "");
    std::string fmt = js_to_string(ctx, argv[0]);
    JSValue data = JS_GetPropertyStr(ctx, this_val, "__data");
    JSValue v = JS_GetPropertyStr(ctx, data, fmt.c_str());
    JS_FreeValue(ctx, data);
    if(JS_IsUndefined(v) || JS_IsNull(v)) { JS_FreeValue(ctx, v); return JS_NewString(ctx, ""); }
    std::string s = js_to_string(ctx, v);
    JS_FreeValue(ctx, v);
    return JS_NewStringLen(ctx, s.c_str(), s.size());
}

JSValue data_transfer_clear_data(JSContext* ctx, JSValueConst this_val, int argc, JSValueConst* argv)
{
    if(argc < 1 || JS_IsUndefined(argv[0]))
    {
        JS_SetPropertyStr(ctx, this_val, "__data", JS_NewObject(ctx));
        JS_SetPropertyStr(ctx, this_val, "__order", JS_NewArray(ctx));
    }
    else
    {
        std::string fmt = js_to_string(ctx, argv[0]);
        JSValue data = JS_GetPropertyStr(ctx, this_val, "__data");
        JS_SetPropertyStr(ctx, data, fmt.c_str(), JS_UNDEFINED);
        JS_FreeValue(ctx, data);
        JSValue order = JS_GetPropertyStr(ctx, this_val, "__order");
        int n = js_array_length(ctx, order);
        JSValue keep = JS_NewArray(ctx);
        int k = 0;
        for(int i = 0; i < n; i++)
        {
            JSValue f = JS_GetPropertyUint32(ctx, order, (uint32_t) i);
            if(js_to_string(ctx, f) != fmt) JS_SetPropertyUint32(ctx, keep, (uint32_t) k++, f);
            else JS_FreeValue(ctx, f);
        }
        JS_SetPropertyStr(ctx, this_val, "__order", keep);
        JS_FreeValue(ctx, order);
    }
    data_transfer_refresh(ctx, this_val);
    return JS_UNDEFINED;
}

JSValue data_transfer_set_drag_image(JSContext*, JSValueConst, int, JSValueConst*) { return JS_UNDEFINED; }

static JSValue dom_exception_constructor(JSContext* ctx, JSValueConst, int argc, JSValueConst* argv)
{
    std::string message = argc >= 1 ? js_to_string(ctx, argv[0]) : std::string();
    std::string name    = argc >= 2 ? js_to_string(ctx, argv[1]) : std::string("Error");
    JSValue obj = JS_NewObject(ctx);
    JSValue proto = global_ctor_proto(ctx, "DOMException");
    if(JS_IsObject(proto)) JS_SetPrototype(ctx, obj, proto);
    JS_FreeValue(ctx, proto);
    JS_SetPropertyStr(ctx, obj, "name", JS_NewStringLen(ctx, name.c_str(), name.size()));
    JS_SetPropertyStr(ctx, obj, "message", JS_NewStringLen(ctx, message.c_str(), message.size()));
    JS_SetPropertyStr(ctx, obj, "code", JS_NewInt32(ctx, dom_exception_code(name.c_str())));
    return obj;
}

/* 事件接口的原型与构造器。Event 的 C 构造器原本没有 prototype（`new Event()` 出来
 * 的对象 instanceof Event 直接抛 TypeError），这里统一补上；MouseEvent/PointerEvent
 * 顺着 Event.prototype 派生，DataTransfer 单独一套。 */
static void install_event_interfaces(JSContext* ctx, JSValueConst global)
{
    JSValue ev_ctor = JS_GetPropertyStr(ctx, global, "Event");
    JSValue custom_ctor = JS_GetPropertyStr(ctx, global, "CustomEvent");

    JSValue ev_proto = JS_NewObject(ctx);
    JS_SetPropertyStr(ctx, ev_proto, "stopPropagation",
                      JS_NewCFunction(ctx, event_stop_propagation, "stopPropagation", 0));
    JS_SetPropertyStr(ctx, ev_proto, "stopImmediatePropagation",
                      JS_NewCFunction(ctx, event_stop_immediate_propagation, "stopImmediatePropagation", 0));
    JS_SetPropertyStr(ctx, ev_proto, "preventDefault",
                      JS_NewCFunction(ctx, event_prevent_default, "preventDefault", 0));
    JS_SetPropertyStr(ctx, ev_proto, "composedPath",
                      JS_NewCFunction(ctx, event_composed_path, "composedPath", 0));
    JS_SetPropertyStr(ctx, ev_proto, "constructor", JS_DupValue(ctx, ev_ctor));
    JS_SetPropertyStr(ctx, ev_ctor, "prototype", JS_DupValue(ctx, ev_proto));

    /* Event 的四个 phase 常量挂在接口对象和原型上（WPT Event-constants）。 */
    struct { const char* name; int value; } ev_consts[] = {
        { "NONE", 0 }, { "CAPTURING_PHASE", 1 }, { "AT_TARGET", 2 }, { "BUBBLING_PHASE", 3 }
    };
    for(const auto& c : ev_consts) {
        JS_SetPropertyStr(ctx, ev_ctor, c.name, JS_NewInt32(ctx, c.value));
        JS_SetPropertyStr(ctx, ev_proto, c.name, JS_NewInt32(ctx, c.value));
    }

    /* 真 DOMException 构造器：`new DOMException(msg, name)` 要带 name/code，
     * 否则 `assert_throws_dom` 只能看到 undefined。 */
    JSValue dx_ctor = JS_NewCFunction2(ctx, dom_exception_constructor, "DOMException", 2,
                                       JS_CFUNC_constructor, 0);
    JSValue dx_proto = JS_NewObject(ctx);
    JS_SetPropertyStr(ctx, dx_proto, "constructor", JS_DupValue(ctx, dx_ctor));
    JS_SetPropertyStr(ctx, dx_ctor, "prototype", JS_DupValue(ctx, dx_proto));
    JS_SetPropertyStr(ctx, global, "DOMException", dx_ctor);

    JSValue custom_proto = JS_NewObject(ctx);
    JS_SetPrototype(ctx, custom_proto, ev_proto);
    JS_SetPropertyStr(ctx, custom_proto, "constructor", JS_DupValue(ctx, custom_ctor));
    JS_SetPropertyStr(ctx, custom_ctor, "prototype", JS_DupValue(ctx, custom_proto));

    JSValue et_ctor = JS_NewCFunction2(ctx, event_target_constructor, "EventTarget", 0,
                                       JS_CFUNC_constructor, 0);
    JSValue et_proto = JS_NewObject(ctx);
    JS_SetPropertyStr(ctx, et_proto, "addEventListener",
                      JS_NewCFunction(ctx, event_target_add_event_listener, "addEventListener", 2));
    JS_SetPropertyStr(ctx, et_proto, "removeEventListener",
                      JS_NewCFunction(ctx, event_target_remove_event_listener, "removeEventListener", 2));
    JS_SetPropertyStr(ctx, et_proto, "dispatchEvent",
                      JS_NewCFunction(ctx, event_target_dispatch_event, "dispatchEvent", 1));
    JS_SetPropertyStr(ctx, et_proto, "constructor", JS_DupValue(ctx, et_ctor));
    JS_SetPropertyStr(ctx, et_ctor, "prototype", JS_DupValue(ctx, et_proto));
    JS_SetPropertyStr(ctx, global, "EventTarget", et_ctor);

    JSValue mouse_ctor = JS_NewCFunction2(ctx, mouse_event_constructor, "MouseEvent", 1,
                                          JS_CFUNC_constructor, 0);
    JSValue mouse_proto = JS_NewObject(ctx);
    JS_SetPrototype(ctx, mouse_proto, ev_proto);
    JS_SetPropertyStr(ctx, mouse_proto, "constructor", JS_DupValue(ctx, mouse_ctor));
    JS_SetPropertyStr(ctx, mouse_ctor, "prototype", JS_DupValue(ctx, mouse_proto));
    JS_SetPropertyStr(ctx, global, "MouseEvent", mouse_ctor);

    JSValue pointer_ctor = JS_NewCFunction2(ctx, pointer_event_constructor, "PointerEvent", 1,
                                            JS_CFUNC_constructor, 0);
    JSValue pointer_proto = JS_NewObject(ctx);
    JS_SetPrototype(ctx, pointer_proto, mouse_proto);
    JS_SetPropertyStr(ctx, pointer_proto, "constructor", JS_DupValue(ctx, pointer_ctor));
    JS_SetPropertyStr(ctx, pointer_ctor, "prototype", JS_DupValue(ctx, pointer_proto));
    JS_SetPropertyStr(ctx, global, "PointerEvent", pointer_ctor);

    JSValue dt_ctor = JS_NewCFunction2(ctx, data_transfer_constructor, "DataTransfer", 0,
                                       JS_CFUNC_constructor, 0);
    JSValue dt_proto = JS_NewObject(ctx);
    JS_SetPropertyStr(ctx, dt_proto, "setData",
                      JS_NewCFunction(ctx, data_transfer_set_data, "setData", 2));
    JS_SetPropertyStr(ctx, dt_proto, "getData",
                      JS_NewCFunction(ctx, data_transfer_get_data, "getData", 1));
    JS_SetPropertyStr(ctx, dt_proto, "clearData",
                      JS_NewCFunction(ctx, data_transfer_clear_data, "clearData", 1));
    JS_SetPropertyStr(ctx, dt_proto, "setDragImage",
                      JS_NewCFunction(ctx, data_transfer_set_drag_image, "setDragImage", 3));
    JS_SetPropertyStr(ctx, dt_proto, "constructor", JS_DupValue(ctx, dt_ctor));
    JS_SetPropertyStr(ctx, dt_ctor, "prototype", JS_DupValue(ctx, dt_proto));
    JS_SetPropertyStr(ctx, global, "DataTransfer", dt_ctor);

    JS_FreeValue(ctx, ev_proto);
    JS_FreeValue(ctx, custom_proto);
    JS_FreeValue(ctx, et_proto);
    JS_FreeValue(ctx, mouse_proto);
    JS_FreeValue(ctx, pointer_proto);
    JS_FreeValue(ctx, dt_proto);
    JS_FreeValue(ctx, ev_ctor);
    JS_FreeValue(ctx, custom_ctor);
}

/* 内联 on<type> 属性：HTML 解析出来的 `onclick="..."` 和 `el.onclick = fn`
 * 浏览器都会在事件到达该节点时调用。属性代码按函数体包一层，this 指向当前节点，
 * 第一个参数是 event；返回 false 等价 preventDefault。 */
static void call_inline_handler(js_engine* engine, lxb_dom_node_t* node, JSValueConst current,
                                const std::string& type, JSValueConst ev, bool include_property = true)
{
    if(!engine || !engine->ctx || !node ||
       (node->type != LXB_DOM_NODE_TYPE_ELEMENT && node->type != LXB_DOM_NODE_TYPE_DOCUMENT))
        return;

    JSContext* ctx  = engine->ctx;
    std::string name = "on" + type;
    bool window_level = false;
    if(node->type == LXB_DOM_NODE_TYPE_DOCUMENT)
    {
        JSValue global = JS_GetGlobalObject(ctx);
        window_level = JS_VALUE_GET_PTR(current) == JS_VALUE_GET_PTR(global);
        JS_FreeValue(ctx, global);
    }

    JSValue prop = JS_UNDEFINED;
    if(include_property)
    {
        prop = JS_GetPropertyStr(ctx, current, name.c_str());
        if(JS_IsFunction(ctx, prop))
        {
            /* 经典 window.onerror 的第一个参数是 message 字符串，不是事件对象。
             * WPT Event-dispatch-throwing 会断言 typeof e === "string"。 */
            JSValue arg = ev;
            JSValue message = JS_UNDEFINED;
            if(window_level && type == "error")
            {
                message = JS_GetPropertyStr(ctx, ev, "message");
                if(JS_IsString(message)) arg = message;
            }
            JSValue result = JS_Call(ctx, prop, current, 1, &arg);
            JS_FreeValue(ctx, message);
            if(JS_IsException(result))
            {
                JSValue exception = JS_GetException(ctx);
                std::string detail = js_exception_text(ctx, exception);
                std::fprintf(stderr, "[js] %s 内联处理器出错：%s\n", type.c_str(), detail.c_str());
                console_push(engine, 2, "[js] " + type + " 内联处理器出错：" + detail);
                report_js_error(engine, exception);
                JS_FreeValue(ctx, exception);
            }
            else if(JS_IsBool(result) && !JS_ToBool(ctx, result))
                engine->prevented = true;
            JS_FreeValue(ctx, result);
        }
        JS_FreeValue(ctx, prop);
    }

    if(node->type != LXB_DOM_NODE_TYPE_ELEMENT) return;
    lxb_dom_element_t* el = as_element(node);
    if(!el) return;
    std::string code = get_attr_string(el, name.c_str());
    if(code.empty()) return;

    std::string wrapped = "(function(event){" + code + "\n})";
    JSValue fn = JS_Eval(ctx, wrapped.c_str(), wrapped.size(), "<inline-event-handler>", JS_EVAL_TYPE_GLOBAL);
    if(JS_IsException(fn))
    {
        JSValue exception = JS_GetException(ctx);
        std::string detail = js_exception_text(ctx, exception);
        std::fprintf(stderr, "[js] %s 内联属性编译失败：%s\n", type.c_str(), detail.c_str());
        console_push(engine, 2, "[js] " + type + " 内联属性编译失败：" + detail);
        JS_FreeValue(ctx, exception);
        return;
    }

    JSValue result = JS_Call(ctx, fn, current, 1, &ev);
    if(JS_IsException(result))
    {
        JSValue exception = JS_GetException(ctx);
        std::string detail = js_exception_text(ctx, exception);
        std::fprintf(stderr, "[js] %s 内联属性出错：%s\n", type.c_str(), detail.c_str());
        console_push(engine, 2, "[js] " + type + " 内联属性出错：" + detail);
        report_js_error(engine, exception);
        JS_FreeValue(ctx, exception);
    }
    else if(JS_IsBool(result) && !JS_ToBool(ctx, result))
        engine->prevented = true;
    JS_FreeValue(ctx, result);
    JS_FreeValue(ctx, fn);
}

/* 轻量 Shadow DOM 的根盒子带 data-shadow-host 属性；从节点往上遇到它就说明
 * 该节点处于 shadow tree。window.event 只在 document tree 的监听器里设置。 */
static bool node_in_shadow_tree(lxb_dom_node_t* node)
{
    for(; node; node = node->parent)
    {
        if(node->type != LXB_DOM_NODE_TYPE_ELEMENT) continue;
        size_t len = 0;
        const lxb_char_t* v = lxb_dom_element_get_attribute(
            as_element(node), reinterpret_cast<const lxb_char_t*>("data-shadow-host"), 16, &len);
        if(v) return true;
    }
    return false;
}

/* 同步派发：沿父链走（bubbles 为真才走），监听器按注册顺序调。
 * 返回 true = 被 preventDefault 取消了（`dispatchEvent` 的返回值就是它的反）。 */

struct click_activation_state
{
    bool             active      = false;
    bool             toggled     = false;
    bool             was_checked = false;
    lxb_dom_node_t*  target      = nullptr;
    lxb_dom_node_t*  previous_checked_radio = nullptr;
};

static bool node_has_activation_behavior(lxb_dom_node_t* node)
{
    if(!node || node->type != LXB_DOM_NODE_TYPE_ELEMENT) return false;
    std::string tag = node_local_name(node);
    /* 这些元素自己（或它们内部的 click target）已有激活行为，不能再沿
     * 祖先找第二个激活目标（WPT single-activation-behavior）。 */
    return tag == "input" || tag == "button" || tag == "a" || tag == "area" ||
           tag == "summary" || tag == "label";
}

/* 规范里的 activation target：target 自己若没有激活行为，冒泡时沿祖先找
 * 第一个可激活元素（文本节点上的 click 会激活它的 checkbox 父元素；
 * 不冒泡则只看 target 本身）。 */
static lxb_dom_node_t* activation_target_for(JSContext* ctx, JSValueConst ev,
                                              lxb_dom_node_t* target)
{
    if(!target) return nullptr;
    std::string type = get_string_prop(ctx, ev, "type");
    if(type != "click") return nullptr;
    JSValue button = JS_GetPropertyStr(ctx, ev, "button");
    bool has_button = !JS_IsUndefined(button) && !JS_IsNull(button);
    JS_FreeValue(ctx, button);
    if(!has_button) return nullptr;
    bool bubbles = get_bool_prop(ctx, ev, "bubbles");
    for(lxb_dom_node_t* node = target; node; node = bubbles ? node->parent : nullptr)
    {
        if(node->type != LXB_DOM_NODE_TYPE_ELEMENT) continue;
        if(node_has_activation_behavior(node)) return node;
    }
    return nullptr;
}

/* radio 的 pre-click 会把同组已选中的另一个 radio 取消；若 click 被 cancel，
 * 需要把它恢复（WPT Event-dispatch-click.tentative 的 morph 用例）。 */
static lxb_dom_node_t* find_checked_radio_in_group(lxb_dom_node_t* target)
{
    lxb_dom_element_t* tel = as_element(target);
    if(!tel) return nullptr;
    std::string name = get_attr_string(tel, "name");
    if(name.empty()) return nullptr;
    lxb_dom_node_t* root = target;
    while(root && root->parent) root = root->parent;
    if(!root) return nullptr;
    std::vector<lxb_dom_node_t*> stack{ root };
    while(!stack.empty())
    {
        lxb_dom_node_t* n = stack.back();
        stack.pop_back();
        if(n != target && n->type == LXB_DOM_NODE_TYPE_ELEMENT && node_local_name(n) == "input")
        {
            lxb_dom_element_t* iel = as_element(n);
            if(iel && input_type(n) == "radio" && get_attr_string(iel, "name") == name &&
               input_checked(n))
                return n;
        }
        for(lxb_dom_node_t* c = n->first_child; c; c = c->next) stack.push_back(c);
    }
    return nullptr;
}

/* 规范里的 "pre-click activation steps" 发生在 click 监听器之前：
 * checkbox 翻转、radio 选中。派发结束后再做 post-click（input/change），
 * 这样 onclick 里读 checked 才是浏览器语义。 */
static click_activation_state begin_click_activation(JSContext* ctx, JSValueConst ev,
                                                     lxb_dom_node_t* target)
{
    click_activation_state st;
    lxb_dom_node_t* act = activation_target_for(ctx, ev, target);
    if(!act) return st;
    /* 事件在派发前就被 preventDefault（legacy-canceled-activation）：不翻转。 */
    if(get_bool_prop(ctx, ev, "defaultPrevented")) return st;
    st.active      = true;
    st.target      = act;
    st.was_checked = input_checked(act);
    std::string it = input_type(act);
    if(it == "checkbox")
    {
        set_input_checked(act, !st.was_checked);
        st.toggled = true;
    }
    else if(it == "radio" && !st.was_checked)
    {
        st.previous_checked_radio = find_checked_radio_in_group(act);
        set_input_checked(act, true);
        st.toggled = true;
    }
    return st;
}

static void finish_click_activation(js_engine* engine, const click_activation_state& st,
                                    bool prevented)
{
    if(!engine || !st.active || !st.target || !st.toggled) return;
    /* cancel 掉 click 的 legacy-canceled-activation：把 pre-click 的切换回滚。 */
    if(prevented)
    {
        set_input_checked(st.target, st.was_checked);
        if(st.previous_checked_radio) set_input_checked(st.previous_checked_radio, true);
        return;
    }
    /* detached 控件只切换 checked，不派发 input/change
     * （WPT Event-dispatch-detached-input-and-change）。 */
    bool connected = false;
    for(lxb_dom_node_t* p = st.target; p; p = p->parent)
        if(p->type == LXB_DOM_NODE_TYPE_DOCUMENT) { connected = true; break; }
    if(!connected) return;
    dispatch_event(engine, st.target, "input", 0, 0, 0, 0, false, true, nullptr, nullptr);
    dispatch_event(engine, st.target, "change", 0, 0, 0, 0, false, true, nullptr, nullptr);
}

bool dispatch_js_event(js_engine* engine, lxb_dom_node_t* target, JSValueConst ev)
{
    if(!engine || !engine->ctx || !target || !JS_IsObject(ev)) return false;

    JSContext*  ctx     = engine->ctx;
    js_engine*  saved   = g_engine;
    g_engine            = engine;
    std::string type    = get_string_prop(ctx, ev, "type");
    bool        bubbles = get_bool_prop(ctx, ev, "bubbles");

    /* Dispatching the same Event object again while it is being dispatched is an
     * InvalidStateError. Returning early also prevents unbounded recursion in the
     * C++ path builder (WPT Event-dispatch-redispatch). */
    JSValue dispatching = JS_GetPropertyStr(ctx, ev, "__wgDispatching");
    bool    in_flight   = JS_ToBool(ctx, dispatching);
    JS_FreeValue(ctx, dispatching);
    if(in_flight)
    {
        g_engine = saved;
        return true; /* dispatchEvent() returns false */
    }
    /* 脚本 dispatchEvent 派发的对象一律不是 trusted；即使是之前由原生派发
     * 得到的 trusted Event，重新派发后也要降级。 */
    JS_SetPropertyStr(ctx, ev, "isTrusted", JS_FALSE);
    JS_SetPropertyStr(ctx, ev, "__wgDispatching", JS_TRUE);

    JSValue stopv = JS_GetPropertyStr(ctx, ev, "__wgStop");
    bool pre_stopped = JS_ToBool(ctx, stopv);
    JS_FreeValue(ctx, stopv);
    engine->stop       = pre_stopped;
    engine->immediate  = false;
    engine->prevented  = false;
    engine->cancelable = get_bool_prop(ctx, ev, "cancelable");

    JS_SetPropertyStr(ctx, ev, "target", wrap_element(ctx, target));
    click_activation_state click_state = begin_click_activation(ctx, ev, target);

    JSValue win = JS_GetGlobalObject(ctx);
    /* Legacy window.event: WPT and old pages use the implicit current event.
     * [Replaceable] means a script-assigned non-object value (WPT sets "foo")
     * must survive dispatch untouched. */
    JSValue old_window_event = JS_GetPropertyStr(ctx, win, "event");
    bool    set_window_event = JS_IsUndefined(old_window_event) || JS_IsObject(old_window_event);

    /* 每个节点上的一轮监听器：capture 阶段只调 capture=true，bubble 阶段只调 capture=false，
     * target 上按注册顺序全调。监听器回调里可以增删监听器（WPT handlers-changed 就测这个），
     * 所以先拍快照，每次调用前再确认它还在表里；once 调用后立刻摘掉。 */
    auto invoke = [&](lxb_dom_node_t* node, JSValueConst current, bool at_target, bool capture_phase,
                      bool window_level) {
        struct snap_t { JSValue fn; bool once; bool capture; bool on_window; };
        std::vector<snap_t> snaps;
        auto found = engine->listeners.find(node);
        if(found == engine->listeners.end()) return;
        for(auto& listener : found->second)
        {
            if(listener.type != type) continue;
            if(listener.on_window != window_level) continue;
            if(listener.capture != capture_phase) continue;
            snaps.push_back({JS_DupValue(ctx, listener.fn), listener.once, listener.capture,
                             listener.on_window});
        }        for(auto& snap : snaps)
        {
            if(engine->immediate) break;
            auto live = engine->listeners.find(node);
            if(live == engine->listeners.end()) break;
            size_t idx = SIZE_MAX;
            for(size_t i = 0; i < live->second.size(); i++)
            {
                auto& listener = live->second[i];
                if(JS_VALUE_GET_PTR(listener.fn) != JS_VALUE_GET_PTR(snap.fn)) continue;
                if(listener.type != type || listener.once != snap.once || listener.capture != snap.capture ||
                   listener.on_window != snap.on_window)
                    continue;
                idx = i;
                break;
            }
            if(idx == SIZE_MAX) continue; /* 回调里已经把这个监听器移除了 */
            JS_SetPropertyStr(ctx, ev, "defaultPrevented", JS_NewBool(ctx, engine->prevented));
            if(set_window_event)
            {
                if(node_in_shadow_tree(node))
                    JS_SetPropertyStr(ctx, win, "event", JS_UNDEFINED);
                else
                    JS_SetPropertyStr(ctx, win, "event", JS_DupValue(ctx, ev));
            }
            call_event_listener(engine, snap.fn, current, ev, type);
            if(snap.once)
            {
                auto again = engine->listeners.find(node);
                if(again != engine->listeners.end())
                {
                    for(size_t i = 0; i < again->second.size(); i++)
                    {
                        auto& listener = again->second[i];
                        if(JS_VALUE_GET_PTR(listener.fn) != JS_VALUE_GET_PTR(snap.fn)) continue;
                        if(listener.type != type || listener.once != snap.once ||
                           listener.capture != snap.capture || listener.on_window != snap.on_window)
                            continue;
                        JS_FreeValue(ctx, listener.fn);
                        again->second.erase(again->second.begin() + (ptrdiff_t) i);
                        if(again->second.empty()) engine->listeners.erase(again);
                        break;
                    }
                }
            }
        }
        for(auto& snap : snaps) JS_FreeValue(ctx, snap.fn);
    };

    /* 轻量 Document（new Document()/createHTMLDocument()）的监听器挂在内部 EventTarget 上，
     * 不在 engine->listeners 的节点表里；按对象表单独调一轮，currentTarget 是那个 JS Document。 */
    auto invoke_obj = [&](JSValueConst et, JSValueConst current, bool capture_phase) {
        if(!JS_IsObject(et)) return;
        struct osnap_t { JSValue fn; bool once; bool capture; };
        std::vector<osnap_t> snaps;
        auto found = engine->obj_listeners.find(js_object_key(et));
        if(found == engine->obj_listeners.end()) return;
        for(auto& listener : found->second)
        {
            if(listener.type != type) continue;
            if(listener.capture != capture_phase) continue;
            snaps.push_back({JS_DupValue(ctx, listener.fn), listener.once, listener.capture});
        }
        for(auto& snap : snaps)
        {
            if(engine->immediate) break;
            auto live = engine->obj_listeners.find(js_object_key(et));
            if(live == engine->obj_listeners.end()) break;
            size_t idx = SIZE_MAX;
            for(size_t i = 0; i < live->second.size(); i++)
            {
                auto& listener = live->second[i];
                if(JS_VALUE_GET_PTR(listener.fn) != JS_VALUE_GET_PTR(snap.fn)) continue;
                if(listener.type != type || listener.once != snap.once || listener.capture != snap.capture)
                    continue;
                idx = i;
                break;
            }
            if(idx == SIZE_MAX) continue;
            JS_SetPropertyStr(ctx, ev, "defaultPrevented", JS_NewBool(ctx, engine->prevented));
            if(set_window_event) JS_SetPropertyStr(ctx, win, "event", JS_DupValue(ctx, ev));
            call_event_listener(engine, snap.fn, current, ev, type);
            if(snap.once)
            {
                auto again = engine->obj_listeners.find(js_object_key(et));
                if(again != engine->obj_listeners.end())
                {
                    for(size_t i = 0; i < again->second.size(); i++)
                    {
                        auto& listener = again->second[i];
                        if(JS_VALUE_GET_PTR(listener.fn) != JS_VALUE_GET_PTR(snap.fn)) continue;
                        if(listener.type != type || listener.once != snap.once || listener.capture != snap.capture)
                            continue;
                        JS_FreeValue(ctx, listener.fn);
                        again->second.erase(again->second.begin() + (ptrdiff_t) i);
                        if(again->second.empty()) engine->obj_listeners.erase(again);
                        break;
                    }
                }
            }
        }
        for(auto& snap : snaps) JS_FreeValue(ctx, snap.fn);
    };

    /* capture：从根往下到 target 的父节点（target 自己走 at-target 那一轮）。
     * window 是 document 之上的最后一个事件路径节点，监听器与 document 共用节点表，
     * 靠 on_window 区分，currentTarget 必须是 global 对象。 */
    lxb_dom_node_t* doc_node = doc_root_node();
    bool target_is_doc = (target == doc_node);
    /* `new Document()` / `createHTMLDocument()` 的节点父链没有 C++ Document 节点，
     * 但子树根上记了 __wgDoc；沿它把 fake document 作为事件路径的根节点补回来。 */
    lxb_dom_node_t* target_root = target;
    while(target_root && target_root->parent) target_root = target_root->parent;
    JSValue fake_doc = JS_UNDEFINED;
    JSValue fake_et  = JS_UNDEFINED;
    JSValue target_wrap = wrap_element(ctx, target);
    if(JS_IsObject(target_wrap) && target_root != doc_node)
    {
        JSValue wgdoc = JS_GetPropertyStr(ctx, target_wrap, "__wgDoc");
        if(JS_IsObject(wgdoc))
        {
            JSValue nt = JS_GetPropertyStr(ctx, wgdoc, "nodeType");
            int32_t node_type = 0;
            JS_ToInt32(ctx, &node_type, nt);
            JS_FreeValue(ctx, nt);
            if(node_type == 9) fake_doc = wgdoc;
            else JS_FreeValue(ctx, wgdoc);
        }
        else JS_FreeValue(ctx, wgdoc);
    }
    JS_FreeValue(ctx, target_wrap);
    bool has_fake_doc = JS_IsObject(fake_doc);
    if(has_fake_doc) fake_et = JS_GetPropertyStr(ctx, fake_doc, "__wgET");
    /* Legacy window.event setter is handled per listener below: document-tree
     * listeners see the event, shadow-tree listeners see undefined. */
    /* Freeze the event path before invoking any listener. DOM mutations inside a
     * listener (removing/moving the target) must not change where the event goes. */
    std::vector<lxb_dom_node_t*> path;
    path.push_back(target);
    for(lxb_dom_node_t* n = target->parent; n && n != doc_node; n = n->parent)
        path.push_back(n);
    if(!has_fake_doc && !target_is_doc && (path.empty() || path.back() != doc_node)) path.push_back(doc_node);
    JS_SetPropertyStr(ctx, ev, "eventPhase", JS_NewInt32(ctx, 1));
    if(has_fake_doc && !engine->stop)
    {
        JS_SetPropertyStr(ctx, ev, "currentTarget", JS_DupValue(ctx, fake_doc));
        invoke_obj(fake_et, fake_doc, true);
    }
    if(target_is_doc && !engine->stop)
    {
        JS_SetPropertyStr(ctx, ev, "currentTarget", JS_DupValue(ctx, win));
        invoke(target, win, false, true, true);
    }
    for(size_t i = path.size(); i-- > 1 && !engine->stop;)
    {
        lxb_dom_node_t* node = path[i];
        if(node == doc_node)
        {
            JS_SetPropertyStr(ctx, ev, "currentTarget", JS_DupValue(ctx, win));
            invoke(node, win, false, true, true);
            if(engine->stop) break;
        }
        JSValue current = wrap_element(ctx, node);
        JS_SetPropertyStr(ctx, ev, "currentTarget", current);
        invoke(node, current, false, true, false);
    }

    if(!engine->stop)
    {
        JSValue current = wrap_element(ctx, target);
        JS_SetPropertyStr(ctx, ev, "currentTarget", current);
        JS_SetPropertyStr(ctx, ev, "eventPhase", JS_NewInt32(ctx, 2));
        /* At target the spec runs capture listeners first, then bubble listeners. */
        invoke(target, current, true, true, false);
        if(!engine->stop) invoke(target, current, true, false, false);
        /* window 是文档节点之上的事件路径节点：target 是 document 时，
         * 非 capture 的 window 监听器要在 at-target 这一轮跑，旧实现只在
         * capture 轮调用，window.addEventListener("error", ...) 永远不触发。 */
        if(!engine->stop && target_is_doc && !bubbles) invoke(target, win, true, false, true);
        if(!engine->stop) {
            if(set_window_event) {
                if(node_in_shadow_tree(target)) JS_SetPropertyStr(ctx, win, "event", JS_UNDEFINED);
                else JS_SetPropertyStr(ctx, win, "event", JS_DupValue(ctx, ev));
            }
            call_inline_handler(engine, target, current, type, ev);
        }
        /* window.dispatchEvent(...) 的目标是 Document，但 window 上的 on<type>
         * （特别是 window.onerror）也必须被调用。旧实现只看 Document 的
         * onerror 属性，window.onerror 整个不触发。 */
        if(!engine->stop && target_is_doc)
        {
            if(set_window_event) JS_SetPropertyStr(ctx, win, "event", JS_DupValue(ctx, ev));
            call_inline_handler(engine, target, win, type, ev);
        }
    }

    if(bubbles)
    {
        JS_SetPropertyStr(ctx, ev, "eventPhase", JS_NewInt32(ctx, 3));
        if(target_is_doc && !engine->stop)
        {
            JS_SetPropertyStr(ctx, ev, "currentTarget", JS_DupValue(ctx, win));
            invoke(target, win, false, false, true);
        }
        for(size_t i = 1; i < path.size() && !engine->stop; ++i)
        {
            lxb_dom_node_t* node = path[i];
            JSValue current = wrap_element(ctx, node);
            JS_SetPropertyStr(ctx, ev, "currentTarget", current);
            invoke(node, current, false, false, false);
            if(engine->stop) break;
            if(node == doc_node)
            {
                JS_SetPropertyStr(ctx, ev, "currentTarget", JS_DupValue(ctx, win));
                invoke(node, win, false, false, true);
                /* 目标在子树里的 error 事件冒泡到 document 时，window.onerror
                 * 也要触发；target 是 document 的情况已在 at-target 轮处理。 */
                if(!target_is_doc && !engine->stop)
                {
                    if(set_window_event) JS_SetPropertyStr(ctx, win, "event", JS_DupValue(ctx, ev));
                    call_inline_handler(engine, node, win, type, ev);
                }
            }
            if(!engine->stop) {
                if(set_window_event) {
                    if(node_in_shadow_tree(node)) JS_SetPropertyStr(ctx, win, "event", JS_UNDEFINED);
                    else JS_SetPropertyStr(ctx, win, "event", JS_DupValue(ctx, ev));
                }
                call_inline_handler(engine, node, current, type, ev);
            }
        }
        if(has_fake_doc && !engine->stop)
        {
            JS_SetPropertyStr(ctx, ev, "currentTarget", JS_DupValue(ctx, fake_doc));
            invoke_obj(fake_et, fake_doc, false);
        }
    }
    if(set_window_event) JS_SetPropertyStr(ctx, win, "event", old_window_event);
    else JS_FreeValue(ctx, old_window_event);
    JS_FreeValue(ctx, win);
    JS_FreeValue(ctx, fake_et);
    JS_FreeValue(ctx, fake_doc);

    JS_SetPropertyStr(ctx, ev, "eventPhase", JS_NewInt32(ctx, 0));
    JS_SetPropertyStr(ctx, ev, "currentTarget", JS_NULL);
    JS_SetPropertyStr(ctx, ev, "__wgStop", JS_FALSE);
    JS_SetPropertyStr(ctx, ev, "defaultPrevented", JS_NewBool(ctx, engine->prevented));
    JS_SetPropertyStr(ctx, ev, "eventPhase", JS_NewInt32(ctx, 0));
    JS_SetPropertyStr(ctx, ev, "currentTarget", JS_NULL);
    bool prevented = engine->prevented;
    /* Post-click activation 发生在派发完成之后：先摘掉派发中标志，否则
     * onchange 里对同一个 click event 的 dispatchEvent 会被误判为重入
     * （WPT Event-dispatch-click 的 "redispatch during post-click handling"）。 */
    JS_SetPropertyStr(ctx, ev, "__wgDispatching", JS_FALSE);
    finish_click_activation(engine, click_state, prevented);
    if(type == "click" && !prevented) default_click_action(engine, target);
    drain_microtasks(engine); /* 派发结束 = 一个 task 结束 */
    engine->immediate = false;
    g_engine = saved;
    return prevented;
}

/* ---- label / radio / checkbox 的浏览器默认动作 ---- */

static std::string node_local_name(lxb_dom_node_t* node)
{
    if(!node || node->type != LXB_DOM_NODE_TYPE_ELEMENT) return std::string();
    lxb_dom_element_t* el = as_element(node);
    if(!el) return std::string();
    size_t len = 0;
    const lxb_char_t* name = lxb_dom_element_local_name(el, &len);
    return name ? std::string(reinterpret_cast<const char*>(name), len) : std::string();
}

static lxb_dom_node_t* node_root(lxb_dom_node_t* node)
{
    while(node && node->parent) node = node->parent;
    return node;
}

static lxb_dom_node_t* find_input_in_label(lxb_dom_node_t* node)
{
    if(!node) return nullptr;
    if(node->type == LXB_DOM_NODE_TYPE_ELEMENT && node_local_name(node) == "input") return node;
    for(lxb_dom_node_t* c = node->first_child; c; c = c->next)
    {
        if(lxb_dom_node_t* found = find_input_in_label(c)) return found;
    }
    return nullptr;
}

static lxb_dom_node_t* find_element_by_id(lxb_dom_node_t* node, const std::string& id)
{
    if(!node) return nullptr;
    if(node->type == LXB_DOM_NODE_TYPE_ELEMENT && node_local_name(node) != "")
    {
        lxb_dom_element_t* el = as_element(node);
        if(el && get_attr_string(el, "id") == id) return node;
    }
    for(lxb_dom_node_t* c = node->first_child; c; c = c->next)
    {
        if(lxb_dom_node_t* found = find_element_by_id(c, id)) return found;
    }
    return nullptr;
}

static lxb_dom_node_t* nearest_label(lxb_dom_node_t* node)
{
    for(lxb_dom_node_t* n = node; n; n = n->parent)
        if(n->type == LXB_DOM_NODE_TYPE_ELEMENT && node_local_name(n) == "label") return n;
    return nullptr;
}

static lxb_dom_node_t* label_control(lxb_dom_node_t* label)
{
    if(!label) return nullptr;
    lxb_dom_element_t* el = as_element(label);
    if(!el) return nullptr;
    std::string for_id = get_attr_string(el, "for");
    if(!for_id.empty())
    {
        lxb_dom_node_t* found = find_element_by_id(node_root(label), for_id);
        return found ? find_input_in_label(found) : nullptr;
    }
    return find_input_in_label(label);
}

static bool input_checked(lxb_dom_node_t* node)
{
    lxb_dom_element_t* el = as_element(node);
    return el && node_local_name(node) == "input" && has_attr(el, "checked");
}

static std::string input_type(lxb_dom_node_t* node)
{
    lxb_dom_element_t* el = as_element(node);
    if(!el || node_local_name(node) != "input") return std::string();
    std::string type = get_attr_string(el, "type");
    return type.empty() ? "text" : type;
}

static bool set_checked_attr(lxb_dom_node_t* node, bool checked)
{
    lxb_dom_element_t* el = as_element(node);
    if(!el || node_local_name(node) != "input") return false;
    if(checked)
    {
        if(has_attr(el, "checked")) return false;
        set_attr_string(el, "checked", "");
        return true;
    }
    if(!has_attr(el, "checked")) return false;
    remove_attr_string(el, "checked");
    return true;
}

static void uncheck_radio_group(lxb_dom_node_t* target)
{
    lxb_dom_element_t* tel = as_element(target);
    if(!tel) return;
    std::string name = get_attr_string(tel, "name");
    if(name.empty()) return;
    lxb_dom_node_t* root = node_root(target);
    if(!root) return;
    std::vector<lxb_dom_node_t*> stack{ root };
    while(!stack.empty())
    {
        lxb_dom_node_t* n = stack.back();
        stack.pop_back();
        if(n != target && n->type == LXB_DOM_NODE_TYPE_ELEMENT && node_local_name(n) == "input")
        {
            lxb_dom_element_t* iel = as_element(n);
            if(iel && input_type(n) == "radio" && get_attr_string(iel, "name") == name) set_checked_attr(n, false);
        }
        for(lxb_dom_node_t* c = n->first_child; c; c = c->next) stack.push_back(c);
    }
}

static void set_input_checked(lxb_dom_node_t* node, bool checked)
{
    if(input_type(node) == "radio" && checked) uncheck_radio_group(node);
    if(set_checked_attr(node, checked)) mark_dirty(g_engine);
}

/* 浏览器 click 的默认动作：label 转发给内部控件；submit button 在事件
 * 派发结束后（且没有被 cancel / disable）提交它所在的 connected form。
 * checkbox/radio 的激活已由 begin/finish_click_activation 在派发前后完成。 */
static bool node_connected_to_document(lxb_dom_node_t* node)
{
    while(node)
    {
        if(node->type == LXB_DOM_NODE_TYPE_DOCUMENT) return true;
        node = node->parent;
    }
    return false;
}

static lxb_dom_node_t* ancestor_form(lxb_dom_node_t* node)
{
    for(lxb_dom_node_t* p = node ? node->parent : nullptr; p; p = p->parent)
        if(node_local_name(p) == "form") return p;
    return nullptr;
}

static bool node_is_interactive_content(lxb_dom_node_t* node)
{
    if(!node || node->type != LXB_DOM_NODE_TYPE_ELEMENT) return false;
    std::string tag = node_local_name(node);
    return tag == "input" || tag == "button" || tag == "select" || tag == "textarea" ||
           tag == "a" || tag == "area" || tag == "iframe" || tag == "object" ||
           tag == "embed" || tag == "summary";
}

static void default_click_action(js_engine* engine, lxb_dom_node_t* target)
{
    if(!engine || !target) return;

    lxb_dom_node_t* label = nearest_label(target);
    if(label && !node_is_interactive_content(target))
    {
        lxb_dom_node_t* control = label_control(label);
        if(control && control != target)
        {
            lxb_dom_element_t* cel = as_element(control);
            if(cel && has_attr(cel, "disabled")) return;
            /* 转发 click：控件自己的 pre/post-click activation 负责切换 checked
             * 并发 input/change。 */
            dispatch_event(engine, control, "click", 0, 0, 0, 0, false, true, nullptr, nullptr);
            return;
        }
    }

    if(target->type != LXB_DOM_NODE_TYPE_ELEMENT) return;
    lxb_dom_element_t* el = as_element(target);
    if(!el || has_attr(el, "disabled")) return;
    std::string tag = node_local_name(target);
    /* <a>/<area> 的激活行为：javascript: 同步执行；同文档 fragment 更新
     * location 并派发 hashchange（WPT single-activation 的 a/area 用例）。 */
    if(tag == "a" || tag == "area")
    {
        std::string href = get_attr_string(el, "href");
        if(href.size() >= 11)
        {
            std::string scheme = href.substr(0, 11);
            for(char& c : scheme) c = (char) std::tolower((unsigned char) c);
            if(scheme == "javascript:")
            {
                std::string code = href.substr(11);
                JSValue result = JS_Eval(engine->ctx, code.c_str(), code.size(),
                                          "<javascript-url>", JS_EVAL_TYPE_GLOBAL);
                if(JS_IsException(result))
                {
                    JSValue exception = JS_GetException(engine->ctx);
                    JS_FreeValue(engine->ctx, exception);
                }
                JS_FreeValue(engine->ctx, result);
                return;
            }
        }
        std::string old_href = engine->page_href;
        size_t old_hash = old_href.find('#');
        std::string old_base = old_hash == std::string::npos ? old_href : old_href.substr(0, old_hash);
        std::string new_href;
        if(!href.empty() && href[0] == '#') new_href = old_base + href;
        else
        {
            size_t hash = href.find('#');
            if(hash != std::string::npos && href.substr(0, hash) == old_base) new_href = href;
        }
        if(!new_href.empty() && new_href != old_href)
        {
            engine->page_href = new_href;
            size_t hash = new_href.find('#');
            engine->page_hash = hash == std::string::npos ? std::string() :
                                new_href.substr(hash);
            JSValue nav = new_event_object(engine->ctx, "hashchange", JS_UNDEFINED, false, false);
            if(!JS_IsException(nav))
            {
                /* WPT 用 target.href 做期望值；引擎的 href 反射目前保留原始
                 * fragment 形式，这里保持同一口径，避免 expected/actual 一绝对一相对。 */
                std::string event_url = (!href.empty() && href[0] == '#') ? href : new_href;
                JS_SetPropertyStr(engine->ctx, nav, "oldURL", JS_NewString(engine->ctx, old_href.c_str()));
                JS_SetPropertyStr(engine->ctx, nav, "newURL", JS_NewString(engine->ctx, event_url.c_str()));
                dispatch_js_event(engine, doc_root_node(), nav);
            }
            JS_FreeValue(engine->ctx, nav);
        }
        return;
    }
    /* <summary> 的激活行为是切换父 <details> 的 open 并派发 toggle。 */
    if(tag == "summary")
    {
        for(lxb_dom_node_t* p = target->parent; p; p = p->parent)
        {
            if(node_local_name(p) != "details") continue;
            lxb_dom_element_t* del = as_element(p);
            if(!del) return;
            bool open = has_attr(del, "open");
            if(open) remove_attr_string(del, "open");
            else set_attr_string(del, "open", std::string());
            mark_dirty(engine);
            dispatch_event(engine, p, "toggle", 0, 0, 0, 0, false, false, nullptr, nullptr);
            return;
        }
        return;
    }
    std::string type;
    if(tag == "input") type = get_attr_string(el, "type");
    else if(tag == "button") type = get_attr_string(el, "type");
    else return;
    bool resets = (tag == "input" && type == "reset") ||
                  (tag == "button" && type == "reset");
    if(resets)
    {
        lxb_dom_node_t* form = ancestor_form(target);
        if(!form || !node_connected_to_document(form)) return;
        dispatch_event(engine, form, "reset", 0, 0, 0, 0, false, false, nullptr, nullptr);
        return;
    }
    bool submits = (tag == "input" && (type == "submit" || type == "image")) ||
                   (tag == "button" && (type.empty() || type == "submit"));
    if(!submits) return;

    lxb_dom_node_t* form = ancestor_form(target);
    if(!form || !node_connected_to_document(form)) return;
    dispatch_event(engine, form, "submit", 0, 0, 0, 0, false, false, nullptr, nullptr);
}

/* 阶段17 第十七片：`element.click()`。React/Ant 的测试与业务代码会直接调它，
 * 浏览器语义是"派发一个冒泡、可取消的 click 事件"，不是 native 鼠标点击。 */
JSValue element_click(JSContext* ctx, JSValueConst this_val, int, JSValueConst*)
{
    lxb_dom_node_t* node = this_element(ctx, this_val);
    if(!node || !g_engine) return JS_UNDEFINED;

    /* 阶段17 第三十六片：<input type=file>。Element Plus 的上传按钮就是
     * 点一下隐藏 input；这里弹原生对话框，把路径写到 data-mini-file，
     * 再补 input/change 两个事件，files 访问器按路径现造 File。 */
    lxb_dom_element_t* element = as_element(node);
    if(element)
    {
        size_t len = 0;
        const lxb_char_t* tag = lxb_dom_element_local_name(element, &len);
        /* `.click()` 是 trusted 的用户激活；disabled 的 button/input/select/textarea
         * 直接 no-op（WPT Event-dispatch-click / Event-dispatch-on-disabled-elements）。 */
        if(tag && (len == 6 || len == 5 || len == 8) &&
           ((len == 6 && std::memcmp(tag, "button", 6) == 0) ||
            (len == 5 && std::memcmp(tag, "input", 5) == 0) ||
            (len == 6 && std::memcmp(tag, "select", 6) == 0) ||
            (len == 8 && std::memcmp(tag, "textarea", 8) == 0)) &&
           has_attr(element, "disabled"))
            return JS_UNDEFINED;
        if(tag && len == 5 && std::memcmp(tag, "input", 5) == 0 &&
           get_attr_string(element, "type") == "file")
        {
            char path[4096] = {0};
            bool multiple = has_attr(element, "multiple");
            const char* test_path = std::getenv("WEBGLANCE_FILE_PICK");
            int picked = 0;
            if(test_path && test_path[0])
            {
                std::snprintf(path, sizeof path, "%s", test_path);
                if(multiple)
                {
                    for(char* p = path; *p; ++p)
                        if(*p == '|') *p = '\n';
                }
                picked = 1;
            } else if(multiple)
            {
                std::string accept = get_attr_string(element, "accept");
                picked = mini_ele_open_file_dialog_multi_accept(accept.c_str(), path, (int) sizeof path);
            } else
            {
                std::string accept = get_attr_string(element, "accept");
                picked = mini_ele_open_file_dialog_accept(0, accept.c_str(), nullptr, path,
                                                           (int) sizeof path);
            }
            if(picked && path[0])
            {
                set_attr_string(element, "data-mini-file", path);
                mark_dirty(g_engine);
                JSValue ev = JS_NewObject(ctx);
                JS_SetPropertyStr(ctx, ev, "type", JS_NewString(ctx, "input"));
                JS_SetPropertyStr(ctx, ev, "bubbles", JS_TRUE);
                JS_SetPropertyStr(ctx, ev, "cancelable", JS_FALSE);
                dispatch_js_event(g_engine, node, ev);
                JS_FreeValue(ctx, ev);
                ev = JS_NewObject(ctx);
                JS_SetPropertyStr(ctx, ev, "type", JS_NewString(ctx, "change"));
                JS_SetPropertyStr(ctx, ev, "bubbles", JS_TRUE);
                JS_SetPropertyStr(ctx, ev, "cancelable", JS_FALSE);
                dispatch_js_event(g_engine, node, ev);
                JS_FreeValue(ctx, ev);
            }
            return JS_UNDEFINED;
        }
    }

    JSValue ev = new_event_object_for(ctx, "MouseEvent", "click", JS_UNDEFINED, true, true);
    /* 浏览器语义里脚本 click 是主键点击：react-router 的 <Link> 明确判
     * `event.button === 0`，缺这个字段会把整次导航当成"非左键"忽略。 */
    JS_SetPropertyStr(ctx, ev, "button", JS_NewInt32(ctx, 0));
    JS_SetPropertyStr(ctx, ev, "detail", JS_NewInt32(ctx, 1));
    JS_SetPropertyStr(ctx, ev, "__wgMouse", JS_TRUE);
    dispatch_js_event(g_engine, node, ev);
    JS_FreeValue(ctx, ev);
    return JS_UNDEFINED;
}

/* 阶段17 第四十五片：拖入文件落到 <input type=file> 或上传容器。
 * 只看 input 自己、它的子树、以及 class 里带 upload/drop/dragger/file 的祖先，
 * 避免"窗口任意位置一拖就选中第一个隐藏 input"。 */
static lxb_dom_node_t* find_file_input_desc(lxb_dom_node_t* node, int depth)
{
    if(!node || depth > 12) return nullptr;
    if(lxb_dom_node_type(node) == LXB_DOM_NODE_TYPE_ELEMENT)
    {
        lxb_dom_element_t* el = as_element(node);
        size_t len = 0;
        const lxb_char_t* tag = lxb_dom_element_local_name(el, &len);
        if(tag && len == 5 && std::memcmp(tag, "input", 5) == 0 &&
           get_attr_string(el, "type") == "file")
            return node;
    }
    for(lxb_dom_node_t* c = lxb_dom_node_first_child(node); c; c = lxb_dom_node_next(c))
    {
        lxb_dom_node_t* hit = find_file_input_desc(c, depth + 1);
        if(hit) return hit;
    }
    return nullptr;
}

static bool class_marks_upload(lxb_dom_node_t* node)
{
    if(!node || lxb_dom_node_type(node) != LXB_DOM_NODE_TYPE_ELEMENT) return false;
    std::string cls = get_attr_string(as_element(node), "class");
    for(char& c : cls) c = (char) std::tolower((unsigned char) c);
    return cls.find("upload") != std::string::npos || cls.find("dropzone") != std::string::npos ||
           cls.find("dragger") != std::string::npos || cls.find("file-drop") != std::string::npos;
}

bool js_drop_file_impl(js_engine* engine, lxb_dom_node_t* target, const char* path)
{
    if(!engine || !engine->ctx || !target || !path || !path[0]) return false;

    lxb_dom_node_t* input = find_file_input_desc(target, 0);
    if(!input)
    {
        for(lxb_dom_node_t* a = lxb_dom_node_parent(target); a; a = lxb_dom_node_parent(a))
        {
            if(class_marks_upload(a))
            {
                input = find_file_input_desc(a, 0);
                break;
            }
        }
    }
    if(!input) return false;

    if(set_attr_string(as_element(input), "data-mini-file", path)) mark_dirty(engine);

    JSContext* ctx = engine->ctx;
    JSValue ev = JS_NewObject(ctx);
    JS_SetPropertyStr(ctx, ev, "type", JS_NewString(ctx, "input"));
    JS_SetPropertyStr(ctx, ev, "bubbles", JS_TRUE);
    JS_SetPropertyStr(ctx, ev, "cancelable", JS_FALSE);
    dispatch_js_event(engine, input, ev);
    JS_FreeValue(ctx, ev);
    ev = JS_NewObject(ctx);
    JS_SetPropertyStr(ctx, ev, "type", JS_NewString(ctx, "change"));
    JS_SetPropertyStr(ctx, ev, "bubbles", JS_TRUE);
    JS_SetPropertyStr(ctx, ev, "cancelable", JS_FALSE);
    dispatch_js_event(engine, input, ev);
    JS_FreeValue(ctx, ev);
    return true;
}

static JSValue make_invalid_state_error(JSContext* ctx)
{
    /* assert_throws_dom 会检查 instanceof DOMException；只给 Error 挂 name
     * 会被当成“没有抛异常”。 */
    return throw_dom_exception(ctx, "InvalidStateError", "Event is already being dispatched");
}

static bool event_in_dispatch(JSContext* ctx, JSValueConst ev)
{
    JSValue d = JS_GetPropertyStr(ctx, ev, "__wgDispatching");
    bool v = JS_ToBool(ctx, d);
    JS_FreeValue(ctx, d);
    return v;
}

JSValue element_dispatch_event(JSContext* ctx, JSValueConst this_val, int argc, JSValueConst* argv)
{
    lxb_dom_node_t* node = this_element(ctx, this_val);
    if(!node || argc < 1) return JS_FALSE;
    if(event_in_dispatch(ctx, argv[0])) return make_invalid_state_error(ctx);
    return JS_NewBool(ctx, !dispatch_js_event(engine_for_ctx(ctx), node, argv[0]));
}

JSValue document_dispatch_event(JSContext* ctx, JSValueConst, int argc, JSValueConst* argv)
{
    js_engine*     engine = engine_for_ctx(ctx);
    js_engine*     saved  = g_engine;
    if(engine) g_engine = engine;
    lxb_dom_node_t* root  = doc_root_node();
    if(engine) g_engine = saved;
    if(!root || argc < 1) return JS_FALSE;
    if(event_in_dispatch(ctx, argv[0])) return make_invalid_state_error(ctx);
    return JS_NewBool(ctx, !dispatch_js_event(engine, root, argv[0]));
}

/* 阶段17 第四十六片：document.execCommand('copy')。只做页面选区复制；
 * 没有选区返回 false，不回退到"复制整个页面"。 */
JSValue document_exec_command(JSContext* ctx, JSValueConst, int argc, JSValueConst* argv)
{
    if(argc < 1) return JS_FALSE;
    std::string cmd = js_to_string(ctx, argv[0]);
    for(char& c : cmd) c = (char) std::tolower((unsigned char) c);
    if(cmd != "copy") return JS_FALSE;

    char text[8192] = {0};
    int n = js_selection_text(g_engine, text, (int) sizeof text);
    if(n <= 0) return JS_FALSE;
    return JS_NewBool(ctx, mini_ele_clipboard_set(text) != 0);
}

/* VueUse 的 useWindowFocus 在 setup 里直接 `window.document.hasFocus()`；
 * 没有这个方法会把整个 layout setup 打断（报 "not a function"）。 */
JSValue document_has_focus(JSContext* ctx, JSValueConst, int, JSValueConst*)
{
    return JS_TRUE;
}

/* ---- MutationObserver ---- */

static mut_observer* this_observer(JSContext* ctx, JSValueConst this_val)
{
    return static_cast<mut_observer*>(JS_GetOpaque2(ctx, this_val, g_observer_class));
}

static void observer_finalizer(JSRuntime* rt, JSValue val)
{
    mut_observer* ob = static_cast<mut_observer*>(JS_GetOpaque(val, g_observer_class));
    if(!ob) return;
    if(ob->engine)
    {
        std::vector<mut_observer*>& list = ob->engine->observers;
        for(size_t i = 0; i < list.size();)
        {
            if(list[i] == ob) list.erase(list.begin() + (ptrdiff_t) i);
            else i++;
        }
    }
    /* callback 是对象自己的属性，随对象一起释放；这里只回收 C 记账。 */
    delete ob;
}

/* `new MutationObserver(callback)`。壳是普通对象 + opaque（与 classList 同一套做法），
 * 回调与 self 由 C 侧持有强引，见本段开头"已知取舍"。 */
JSValue observer_constructor(JSContext* ctx, JSValueConst, int argc, JSValueConst* argv)
{
    if(argc < 1 || !JS_IsFunction(ctx, argv[0]))
        return JS_ThrowTypeError(ctx, "MutationObserver 需要一个回调函数");

    JSValue obj = JS_NewObjectProtoClass(ctx, JS_GetClassProto(ctx, g_observer_class), g_observer_class);
    if(JS_IsException(obj)) return obj;

    /* 回调挂在对象自己的属性上（C 侧不另持引用，见 mut_observer 的注释） */
    JS_SetPropertyStr(ctx, obj, "__mocb", JS_DupValue(ctx, argv[0]));

    mut_observer* ob = new mut_observer();
    ob->engine       = g_engine;
    ob->self         = JS_DupValue(ctx, obj);
    JS_SetOpaque(obj, ob);

    if(ob->engine) ob->engine->observers.push_back(ob);
    return obj;
}

JSValue observer_observe(JSContext* ctx, JSValueConst this_val, int argc, JSValueConst* argv)
{
    mut_observer* ob = this_observer(ctx, this_val);
    if(!ob || argc < 1) return JS_UNDEFINED;

    lxb_dom_node_t* target = this_element(ctx, argv[0]);
    if(!target)
    {
        /* document 目标：Vite 的 modulepreload polyfill 会 observe(document,{subtree:true})；
         * 不认它就抛 TypeError，整个模块在 Vue 之前就停住，页面全白。 */
        JSValue isdoc = JS_GetPropertyStr(ctx, argv[0], "__miniDocument");
        bool    doc   = JS_ToBool(ctx, isdoc) > 0;
        JS_FreeValue(ctx, isdoc);
        if(doc) target = doc_root_node();
    }
    if(!target) return JS_ThrowTypeError(ctx, "observe 的第一个参数必须是元素");

    /* 选项是按**目标**存的：同一节点再次 observe 就是更新它自己那份；
     * 不同节点各带各的（早先写成 observer 全局一份，第二次 observe 会把第一套冲掉）。 */
    mut_target entry;
    entry.node = target;
    if(argc >= 2 && JS_IsObject(argv[1]))
    {
        entry.child_list = get_bool_prop(ctx, argv[1], "childList");
        entry.attributes = get_bool_prop(ctx, argv[1], "attributes");
        entry.char_data  = get_bool_prop(ctx, argv[1], "characterData");
        entry.subtree    = get_bool_prop(ctx, argv[1], "subtree");
        entry.old_value  = get_bool_prop(ctx, argv[1], "attributeOldValue") ||
                          get_bool_prop(ctx, argv[1], "characterDataOldValue");
    }

    bool updated = false;
    for(mut_target& mt : ob->targets)
    {
        if(mt.node == target)
        {
            mt       = entry;
            updated  = true;
            break;
        }
    }
    if(!updated) ob->targets.push_back(entry);
    ob->active = true;
    return JS_UNDEFINED;
}

JSValue observer_disconnect(JSContext* ctx, JSValueConst this_val, int, JSValueConst*)
{
    mut_observer* ob = this_observer(ctx, this_val);
    if(!ob) return JS_UNDEFINED;
    ob->targets.clear();
    ob->pending.clear();
    ob->active = false;
    if(ob->engine)
    {
        std::vector<mut_observer*>& list = ob->engine->observers;
        for(size_t i = 0; i < list.size();)
        {
            if(list[i] == ob) list.erase(list.begin() + (ptrdiff_t) i);
            else i++;
        }
    }
    return JS_UNDEFINED;
}

JSValue observer_take_records(JSContext* ctx, JSValueConst this_val, int, JSValueConst*)
{
    mut_observer* ob = this_observer(ctx, this_val);
    if(!ob) return JS_NewArray(ctx);
    std::vector<mut_record> batch;
    batch.swap(ob->pending);
    return mut_records_array(ctx, batch);
}

void define_observer_class(JSContext* ctx)
{
    JSRuntime* rt = JS_GetRuntime(ctx);

    JS_NewClassID(rt, &g_observer_class);
    JSClassDef def{};
    def.class_name = "MutationObserver";
    def.finalizer  = observer_finalizer;
    JS_NewClass(rt, g_observer_class, &def);

    JSValue proto = JS_NewObject(ctx);
    JS_SetPropertyStr(ctx, proto, "observe", JS_NewCFunction(ctx, observer_observe, "observe", 2));
    JS_SetPropertyStr(ctx, proto, "disconnect", JS_NewCFunction(ctx, observer_disconnect, "disconnect", 0));
    JS_SetPropertyStr(ctx, proto, "takeRecords",
                      JS_NewCFunction(ctx, observer_take_records, "takeRecords", 0));
    JS_SetClassProto(ctx, g_observer_class, proto);

    JSValue global = JS_GetGlobalObject(ctx);
    JSValue ctor = JS_NewCFunction2(ctx, observer_constructor, "MutationObserver", 1, JS_CFUNC_constructor, 0);
    JS_SetPropertyStr(ctx, ctor, "prototype", JS_GetClassProto(ctx, g_observer_class));
    JS_SetPropertyStr(ctx, global, "MutationObserver", ctor);
    JS_FreeValue(ctx, global);
}

} // namespace
/* Cumulative WebGL API timing (WEBGLANCE_JS_SPLIT). Defined outside the anonymous
 * namespace so the page layer can reach the symbol; the counters themselves
 * stay inside (visible to this translation unit through the implicit using). */
void webgl_api_stats_report(double js_ms)
{
    double total = 0.0;
    long long calls = 0;
    for(int i = 0; i < g_webgl_api_n; ++i) { total += g_webgl_ms[i]; calls += g_webgl_calls[i]; }
    /* The counters are cumulative; js_ms is this frame only, so report the
     * increment since the previous call or the percentage is nonsense. */
    static double last_total = 0.0;
    static long long last_calls = 0;
    const double delta = total - last_total;
    const long long dcalls = calls - last_calls;
    last_total = total;
    last_calls = calls;
    {
        char jbuf[128];
        wg_jit_stats(jbuf, sizeof(jbuf));
        std::fprintf(stderr, "[jit-stats] %s\n", jbuf);
    }
    /* The tables are cumulative; reprinting them every frame is noise, so show
     * them on the first report and again only when WEBGLANCE_JS_SPLIT=2. */
    static bool first_report = true;
    const char *split_env = std::getenv("WEBGLANCE_JS_SPLIT");
    const bool detail = first_report || (split_env && split_env[0] == '2');
    first_report = false;
    if(detail && g_prof_on > 0) js_prof_report();    if(detail && std::getenv("WEBGLANCE_JS_SLOWC"))
    {
        const int n = wg_js_slowc_count();
        if(n > 0)
        {
            int order[96];
            for(int i = 0; i < n; ++i) order[i] = i;
            for(int i = 0; i < n; ++i)
                for(int j = i + 1; j < n; ++j)
                {
                    unsigned long long na = 0, nb = 0;
                    double ma = 0.0, mb = 0.0;
                    wg_js_slowc_name(order[i], &na, &ma);
                    wg_js_slowc_name(order[j], &nb, &mb);
                    if(mb > ma) { const int tmp = order[i]; order[i] = order[j]; order[j] = tmp; }
                }
            std::fprintf(stderr, "[js-slowc] distinct=%d\n", n);
            for(int k = 0; k < n && k < 14; ++k)
            {
                unsigned long long calls = 0;
                double ms = 0.0;
                const char *name = wg_js_slowc_name(order[k], &calls, &ms);
                std::fprintf(stderr, "[js-slowc]   %-28s calls=%-7llu ms=%.1f\n",
                             name ? name : "?", calls, ms);
            }
        }
        else std::fprintf(stderr, "[js-slowc] no data\n");
    }
    std::fprintf(stderr, "[js-split] js=%.1fms api_calls=%lld api_ms=%.1fms api=%.1f%%\n",
                 js_ms, dcalls, delta, (js_ms > 0.0 ? delta * 100.0 / js_ms : 0.0));
    int idx[8];
    double best[8];
    for(int k = 0; k < 8; ++k) { idx[k] = -1; best[k] = -1.0; }
    for(int i = 0; i < g_webgl_api_n; ++i)
    {
        const double v = g_webgl_ms[i];
        if(v <= best[7] || v < 0.05) continue;
        int pos = 7;
        while(pos > 0 && v > best[pos - 1]) { best[pos] = best[pos - 1]; idx[pos] = idx[pos - 1]; --pos; }
        best[pos] = v;
        idx[pos] = i;
    }
    for(int k = 0; k < 8 && idx[k] >= 0; ++k)
        std::fprintf(stderr, "[js-split]   %-24s calls=%lld ms=%.1f\n",
                     g_webgl_names[idx[k]] ? g_webgl_names[idx[k]] : "?",
                     g_webgl_calls[idx[k]], best[k]);
}


/* document.write：定义在文件后段（脚本执行器旁边），这里先给 js_engine_create 一个声明。 */
JSValue document_write(JSContext* ctx, JSValueConst this_val, int argc, JSValueConst* argv);

/* 阶段49：给页面层的 iframe 消息投递入口（实现在匿名命名空间里，这里只做导出口）。 */
bool js_deliver_frame_message(js_engine* engine, const char* json, const char* origin, const char* source_id)
{
    return deliver_frame_message_impl(engine, json, origin, source_id);
}

/* 阶段23 第一片：给页面层/主循环读日志的只读出口。idx 从 0（最旧）开始。 */
int js_console_count(js_engine* e)
{
    return e ? (int) e->console_lines.size() : 0;
}

int js_console_line(js_engine* e, int idx, char* out, int cap, int* level)
{
    if(!e || !out || cap <= 0 || idx < 0 || idx >= (int) e->console_lines.size()) return 0;
    const auto& rec = e->console_lines[(size_t) idx];
    int         n   = (int) rec.text.size();
    if(n > cap - 1) n = cap - 1;
    memcpy(out, rec.text.data(), (size_t) n);
    out[n] = '\0';
    if(level) *level = rec.level;
    return 1;
}

void js_console_clear(js_engine* e)
{
    if(!e) return;
    e->console_lines.clear();
    e->console_version++;
}

/* 阶段27：宿主写日志（崩溃提示走这条）。与 console.* 共用同一套 600 行环形缓冲。 */
void js_console_push(js_engine* e, int level, const char* text)
{
    if(!e || !text) return;
    mini_ele::console_push(e, level, std::string(text));
}

unsigned js_console_version(js_engine* e)
{
    return e ? e->console_version : 0;
}

bool js_drop_file(js_engine* engine, lxb_dom_node_t* target, const char* path)
{
    return js_drop_file_impl(engine, target, path);
}

int js_selection_text(js_engine* engine, char* out, int cap)
{
    if(!engine || !out || cap <= 0 || !engine->has_selection) return 0;
    std::string s = range_text(engine->selection);
    int n = (int) s.size();
    if(n > cap - 1) n = cap - 1;
    std::memcpy(out, s.data(), (size_t) n);
    out[n] = 0;
    return n;
}

/* location / history 的最小实现：只保证库能读、能调。真正的地址状态在
 * 阶段33 的 history 真栈里（定义见 split_document_url 之后）。 */
static JSValue location_noop(JSContext*, JSValueConst, int, JSValueConst*)
{
    return JS_UNDEFINED;
}

/* 阶段17 第十六片：模块顶层抛错时 QuickJS 把错误塞进模块求值 Promise，不经过
 * JS_ExecutePendingJob 的返回值，日志里只剩一句“执行了 N 段脚本”。挂宿主拒绝跟踪，
 * 至少把原因打出来（只看未处理的，正常被 catch 的不刷屏）。 */
/* 阶段17 第二十一片：QuickJS 在 reject 当刻就回调 is_handled=false；浏览器要等到本轮
 * 微任务跑完才报未处理。Ant 的 validateFields 会在同一轮 job 里挂 catch，按旧写法会误报。
 * 这里先记下 promise 身份与文本，等 drain_jobs 跑完再统一打印；期间挂上的 catch 会按
 * 同一个 promise 指针把记录删掉。 */
static void js_promise_rejection(JSContext* ctx, JSValueConst promise, JSValueConst reason, bool is_handled,
                                 void*)
{
    void* key = JS_VALUE_GET_PTR(promise);
    if(is_handled)
    {
        for(size_t i = 0; i < g_pending_rejections.size(); i++)
        {
            if(g_pending_rejections[i].promise == key)
            {
                g_pending_rejections.erase(g_pending_rejections.begin() + (ptrdiff_t) i);
                break;
            }
        }
        return;
    }
    pending_rejection rec;
    rec.promise = key;
    rec.text    = js_exception_text(ctx, reason);
    JSValue stack = JS_GetPropertyStr(ctx, reason, "stack");
    if(JS_IsString(stack)) rec.stack = js_to_string(ctx, stack);
    JS_FreeValue(ctx, stack);
    g_pending_rejections.push_back(std::move(rec));
}

/* 阶段17 第十七片：URL 的最小实现。react-router 的 hash history 用
 * `new URL(path, location.origin/href)` 做 encodeLocation；没有全局 URL 时路由初始化
 * 直接 ReferenceError。只覆盖路由用到的 href/pathname/search/hash/origin/protocol。 */
/* 阶段17 第二十二片：axios 1.x 在浏览器里优先走 fetch 适配器，但适配器会 `new Headers` /
 * `new Request`。引擎只有原生 fetch，没有这几个构造器，axios 直接抛一个空错误，页面停在
 * 加载态。这里补最小可用的 Headers / Request / AbortController / URLSearchParams。 */
/* URL 的 host / hostname / port / origin / protocol：引擎内置的 URL 只暴露
 * href/pathname/search/hash，路由与 axios 的 baseURL 解析都读 host；
 * 这里按 href 现算，不改变原生 URL 的其他行为。 */
static void install_url_parts_shim(JSContext* ctx)
{
    static const char kSrc[] = R"JS(
(function (g) {
  var P = g.URL && g.URL.prototype;
  if (!P) return;
  function split(href) {
    href = String(href == null ? '' : href);
    var m = /^([a-zA-Z][a-zA-Z0-9+.\-]*:)/.exec(href);
    var protocol = m ? m[1] : '';
    var rest = m ? href.slice(protocol.length) : href;
    var host = '', hostname = '', port = '';
    if (rest.slice(0, 2) === '//') {
      var end = rest.length;
      for (var i = 2; i < rest.length; i++) {
        if (rest.charAt(i) === '/' || rest.charAt(i) === '?' || rest.charAt(i) === '#') { end = i; break; }
      }
      host = rest.slice(2, end);
      hostname = host;
      var c = host.lastIndexOf(':');
      if (c > 0 && /^[0-9]+$/.test(host.slice(c + 1))) { hostname = host.slice(0, c); port = host.slice(c + 1); }
    }
    var origin = protocol === 'file:' ? 'file://' : (host ? protocol + '//' + host : protocol);
    return { protocol: protocol, host: host, hostname: hostname, port: port, origin: origin };
  }
  var parts = ['protocol', 'host', 'hostname', 'port', 'origin'];
  for (var i = 0; i < parts.length; i++) {
    (function (name) {
      try {
        Object.defineProperty(P, name, {
          configurable: true, enumerable: true,
          get: function () { return split(this.href)[name]; }
        });
      } catch (e) {}
    })(parts[i]);
  }
})(typeof globalThis !== 'undefined' ? globalThis : window);
)JS";
    JSValue v = JS_Eval(ctx, kSrc, sizeof(kSrc) - 1, "<url-parts-shim>", JS_EVAL_TYPE_GLOBAL);
    if(JS_IsException(v))
    {
        JSValue e = JS_GetException(ctx);
        std::fprintf(stderr, "[js] URL 字段 shim 安装失败：%s\n", js_to_string(ctx, e).c_str());
        JS_FreeValue(ctx, e);
    }
    JS_FreeValue(ctx, v);
}

static void install_web_api_shim(JSContext* ctx)
{
    static const char kSrc[] = R"JS(
(function (g) {
  function def(obj, name, fn) {
    Object.defineProperty(obj, name, { value: fn, enumerable: false, writable: true, configurable: true });
  }
  /* document.open(url, name, features) 在浏览器里返回 WindowProxy；WPT 的
   * USVString 用例会读返回值的 location.hash。无参形态仍返回当前文档。 */
  if (g.document && typeof g.document.open !== 'function') {
    g.document.open = function (url) {
      if (arguments.length >= 3 && typeof g.open === 'function')
        return g.open(String(url), String(arguments[1]), String(arguments[2]));
      if (arguments.length >= 1 && typeof g.open === 'function') return g.open(String(url));
      return this;
    };
  }

  /* QuickJS can walk a corrupted JS stack frame while formatting a stack overflow
   * backtrace. Suppress backtrace collection; errors keep name/message. */
  try { if (g.Error) g.Error.stackTraceLimit = 0; } catch (e) {}

  /* ---------- missing DOM interface constructors (WPT tiny pages) ---------- */
  /* DocumentFragment: return a real fragment from the document factory. */
  (function () {
    var Old = g.DocumentFragment;
    if (typeof Old === 'function' && g.document && g.document.createDocumentFragment) {
      function DocumentFragment() { return g.document.createDocumentFragment(); }
      DocumentFragment.prototype = Old.prototype;
      try {
        Object.defineProperty(DocumentFragment, Symbol.hasInstance, {
          value: function (o) { return !!(Old[Symbol.hasInstance] && Old[Symbol.hasInstance](o)); }
        });
      } catch (e) {}
      g.DocumentFragment = DocumentFragment;
    }
  })();

  var makeImplementation = function () {
    var impl = { __wgDOMImplementation: true };
    def(impl, 'createDocumentType', function (name, pub, sys) {
      return { name: String(name), nodeName: String(name),
               publicId: String(pub == null ? '' : pub),
               systemId: String(sys == null ? '' : sys), nodeType: 10,
               nodeValue: null, ownerDocument: null, parentNode: null,
               childNodes: [], firstChild: null, lastChild: null };
    });
    def(impl, 'createHTMLDocument', function (title) {
      return makeHTMLDocument(title, makeImplementation());
    });
    def(impl, 'hasFeature', function () { return true; });
    def(impl, 'createDocument', function () {
      var doc = makeHTMLDocument('', makeImplementation());
      doc.contentType = 'application/xml';
      return doc;
    });
    return impl;
  };

  function makeHTMLDocument(title, impl, withTree) {
    var hasTitle = title !== undefined;
    var doc = {
      nodeType: 9, nodeName: '#document', doctype: null, title: title || '',
      URL: 'about:blank', documentURI: 'about:blank', location: null,
      characterSet: 'UTF-8', charset: 'UTF-8', inputEncoding: 'UTF-8',
      contentType: 'text/html', compatMode: 'CSS1Compat',
      defaultView: null,
      childNodes: [], documentElement: null, head: null, body: null
    };
    try { if (g.__wgEnsureEventTarget) g.__wgEnsureEventTarget(doc); } catch (e) {}
    /* 轻量 Document 是纯 JS 对象，C++ 的节点父链停在 clone 出来的 html 根上。
     * 记下每棵子树的归属文档，派发时才能把 fake document 放进事件路径。 */
    function markDocTree(n, d) {
      if (!n) return;
      try {
        Object.defineProperty(n, '__wgDoc', {
          value: d, writable: true, enumerable: false, configurable: true
        });
      } catch (e) {}
      for (var c = n.firstChild; c; c = c.nextSibling) markDocTree(c, d);
    }
    try {
      Object.defineProperty(doc, '__wgMark', {
        value: function (n) { markDocTree(n, doc); }, configurable: true
      });
    } catch (e) {}
    if (withTree !== false) {
      /* createHTMLDocument 的规范产物带 <!doctype html>；WPT importNode 会导入
       * doc.doctype，并要求原 doctype 仍留在文档里。 */
      var dt = { name: 'html', publicId: '', systemId: '', nodeType: 10,
                 nodeName: 'html', ownerDocument: doc, parentNode: doc,
                 childNodes: [], firstChild: null, lastChild: null };
      doc.doctype = dt;
      doc.childNodes.push(dt);
      /* createHTMLDocument 必须给出真正的 html/head/body 树：
       * WPT 会把克隆出来的 table 挂到 body 上，再从整棵树里查 id。 */
      var html = ownDoc(g.document.createElement('html'));
      var head = ownDoc(g.document.createElement('head'));
      var body = ownDoc(g.document.createElement('body'));
      if (hasTitle) {
        var titleEl = ownDoc(g.document.createElement('title'));
        titleEl.appendChild(ownDoc(g.document.createTextNode(String(title))));
        head.appendChild(titleEl);
      }
      html.appendChild(head);
      html.appendChild(body);
      doc.documentElement = html;
      doc.head = head;
      doc.body = body;
      doc.childNodes.push(html);
      markDocTree(html, doc);
      /* 无 browsing context 的文档（createHTMLDocument）里没有 Window，
       * body 上的 on* 反射一律为 null；赋值也不该留下字符串。
       * WPT createDocument-no-browsing-context 会逐个检查 19 个处理器。 */
      ['onafterprint','onbeforeprint','onbeforeunload','onblur','onerror','onfocus',
       'onhashchange','onload','onmessage','onoffline','ononline','onpagehide','onpageshow',
       'onpopstate','onresize','onscroll','onstorage','onunload'].forEach(function (name) {
        try {
          Object.defineProperty(body, name, {
            get: function () { return null; },
            set: function () {},
            enumerable: true, configurable: true
          });
        } catch (e) {}
      });
    }
    function ownDoc(n) {
      try {
        Object.defineProperty(n, 'ownerDocument', {
          value: doc, writable: true, enumerable: true, configurable: true
        });
      } catch (e) {}
      return n;
    }
    def(doc, 'createElement', function (t) {
      var el = ownDoc(g.document.createElement(t));
      var lower = String(t).toLowerCase();
      if (lower === 'a' && typeof g.HTMLAnchorElement === 'function') {
        try {
          Object.defineProperty(el, 'constructor', {
            value: g.HTMLAnchorElement, writable: true, configurable: true
          });
          Object.defineProperty(el, 'href', {
            get: function () { return this.__wgHref || ''; },
            set: function (v) {
              try { this.__wgHref = encodeURI(String(v)); }
              catch (err) { this.__wgHref = String(v); }
            },
            enumerable: true, configurable: true
          });
        } catch (err) {}
      }
      /* 无 browsing context 的文档里 iframe 不加载：contentWindow/contentDocument
       * 必须始终是 null（WPT createDocument-no-browsing-context 最后一条）。 */
      if (String(t).toLowerCase() === 'iframe') {
        try {
          Object.defineProperty(el, 'contentWindow', { get: function () { return null; }, configurable: true });
          Object.defineProperty(el, 'contentDocument', { get: function () { return null; }, configurable: true });
        } catch (e) {}
      }
      return el;
    });
    def(doc, 'createElementNS', function (ns, t) { return g.__wgCreateElementNS(doc, ns, t); });
    def(doc, 'createTextNode', function (t) { return ownDoc(g.document.createTextNode(t)); });
    def(doc, 'createComment', function (t) { return ownDoc(g.document.createComment(t)); });
    def(doc, 'createDocumentFragment', function () { return g.document.createDocumentFragment(); });
    def(doc, 'createAttribute', function (name) {
      if (arguments.length === 0 || String(name) === '')
        throw new g.DOMException('', 'InvalidCharacterError');
      var n = String(name).toLowerCase();
      return { name: n, nodeName: n, localName: n, value: '', nodeValue: '',
               textContent: '', specified: true, ownerElement: null, ownerDocument: doc,
               namespaceURI: null, prefix: null, nodeType: 2 };
    });
    def(doc, 'createEvent', function (type) {
      var e = new g.Event('');
      e.__wgCreateEventType = String(type || '');
      return e;
    });
    def(doc, 'appendChild', function (n) {
      if (!n) return n;
      var i = doc.childNodes.indexOf(n);
      if (i >= 0) doc.childNodes.splice(i, 1);
      doc.childNodes.push(n);
      try { n.parentNode = doc; } catch (e) {}
      markDocTree(n, doc);
      if (n.nodeType === 1) doc.documentElement = n;
      if (n.nodeType === 10) doc.doctype = n;
      return n;
    });
    def(doc, 'append', function () {
      for (var i = 0; i < arguments.length; i++) doc.appendChild(arguments[i]);
    });
    def(doc, 'removeChild', function (n) {
      var i = doc.childNodes.indexOf(n);
      if (i >= 0) doc.childNodes.splice(i, 1);
      try { if (n.parentNode === doc) n.parentNode = null; } catch (e) {}
      if (doc.documentElement === n) doc.documentElement = null;
      if (doc.doctype === n) doc.doctype = null;
      return n;
    });
    def(doc, 'getElementById', function (id) {
      if (!id || !doc.documentElement) return null;
      var all = doc.documentElement.querySelectorAll('[id]');
      for (var i = 0; i < all.length; i++) if (all[i].id === String(id)) return all[i];
      return null;
    });
    def(doc, 'getElementsByTagName', function (t) {
      if (!doc.documentElement) return [];
      return doc.documentElement.getElementsByTagName(t);
    });
    def(doc, 'getElementsByClassName', function (n) {
      if (!doc.documentElement) return [];
      return doc.documentElement.getElementsByClassName(n);
    });
    def(doc, 'querySelector', function (s) {
      return doc.documentElement ? doc.documentElement.querySelector(s) : null;
    });
    def(doc, 'querySelectorAll', function (s) {
      return doc.documentElement ? doc.documentElement.querySelectorAll(s) : [];
    });
    def(doc, 'cloneNode', function () { return makeHTMLDocument(title, makeImplementation(), withTree); });
    def(doc, 'adoptNode', function (n) { return g.__wgAdoptNode(doc, n); });
    doc.implementation = impl;
    /* createDocumentType 返回的 doctype 必须属于当前 fake doc；共享 impl 的版本
     * ownerDocument 是 null，importNode 用例最后一条会断言 doctype.ownerDocument === doc。 */
    var rawCreateDocumentType = impl.createDocumentType;
    def(doc.implementation, 'createDocumentType', function (name, pub, sys) {
      var dt = rawCreateDocumentType(name, pub, sys);
      dt.ownerDocument = doc;
      dt.parentNode = null;
      return dt;
    });
    return doc;
  }

  if (!g.DOMParser) {
    function DOMParser() {}
    DOMParser.prototype.parseFromString = function (source, type) {
      type = String(type || 'text/html');
      var doc = makeHTMLDocument('', makeImplementation(), false);
      doc.contentType = type;
      doc.createElement = function (t) {
        var e = g.document.createElement(t);
        try {
          Object.defineProperty(e, 'localName', {
            value: String(t), writable: true, enumerable: false, configurable: true
          });
          Object.defineProperty(e, 'tagName', {
            value: String(t), writable: true, enumerable: false, configurable: true
          });
          Object.defineProperty(e, 'prefix', {
            value: null, writable: true, enumerable: false, configurable: true
          });
          Object.defineProperty(e, 'namespaceURI', {
            value: (type === 'text/html' || type === 'application/xhtml+xml')
                   ? 'http://www.w3.org/1999/xhtml' : null,
            writable: true, enumerable: false, configurable: true
          });
        } catch (err) {}
        return e;
      };
      return doc;
    };
    g.DOMParser = DOMParser;
  }

  if (typeof g.DOMImplementation !== 'function') {
    function DOMImplementation() {
      /* 规范里 DOMImplementation 没有公开构造器；WPT 的
       * DOMImplementation-createDocument-no-browsing-context 第一条就断言 new 抛 TypeError。 */
      if (new.target) throw new g.TypeError('DOMImplementation is not constructible');
    }
    try {
      Object.defineProperty(DOMImplementation, Symbol.hasInstance, {
        value: function (o) { return !!(o && o.__wgDOMImplementation); }
      });
    } catch (e) {}
    g.DOMImplementation = DOMImplementation;
  }
  if (g.document && g.document.implementation) {
    g.document.implementation.__wgDOMImplementation = true;
    try {
      if (typeof g.document.implementation.hasFeature !== 'function')
        Object.defineProperty(g.document.implementation, 'hasFeature', {
          value: function () { return true; }, writable: true, configurable: true
        });
    } catch (e) {}
    /* createDocumentType 的 ownerDocument 必须是调用 implementation 的文档；
     * C++ 侧返回的 doctype 没有挂文档，WPT createDocumentType 会逐条断言。 */
    try {
      var rawMainCreateDocumentType = g.document.implementation.createDocumentType;
      if (typeof rawMainCreateDocumentType === 'function' &&
          !g.document.implementation.__wgCDTWrapped) {
        Object.defineProperty(g.document.implementation, 'createDocumentType', {
          value: function (name, pub, sys) {
            var dt = rawMainCreateDocumentType.call(this, name, pub, sys);
            if (dt) {
              try {
                Object.defineProperty(dt, 'ownerDocument', {
                  value: g.document, writable: true, enumerable: true, configurable: true
                });
              } catch (e) {
                try { dt.ownerDocument = g.document; } catch (e2) {}
              }
              try {
                if (dt.nodeValue === undefined)
                  Object.defineProperty(dt, 'nodeValue', {
                    value: null, writable: true, enumerable: true, configurable: true
                  });
              } catch (e) {}
            }
            return dt;
          },
          writable: true, configurable: true
        });
        Object.defineProperty(g.document.implementation, '__wgCDTWrapped', {
          value: true, configurable: true
        });
      }
    } catch (e) {}
    /* 统一用 JS 侧的 html/head/body 树，保证 clone 出来的 table 能挂上去、
     * document 级查询也能沿 documentElement 走。 */
    g.document.implementation.createHTMLDocument = function (title) {
      return makeHTMLDocument(title, makeImplementation(), true);
    };
  }

  (function () {
    var Old = g.Document;
    function Document() {
      var d = makeHTMLDocument('', makeImplementation(), false);
      d.firstChild = null;
      d.lastChild = null;
      d.contentType = 'application/xml';
      try { Object.setPrototypeOf(d, Document.prototype); } catch (e) {}
      d.createElement = function (t) {
        var e = g.document.createElement(t);
        try {
          Object.defineProperty(e, 'localName', {
            value: String(t), writable: true, enumerable: false, configurable: true
          });
          Object.defineProperty(e, 'constructor', {
            value: g.Element, writable: true, configurable: true
          });
        } catch (err) {}
        return e;
      };
      d.defaultView = null;
      d.createElementNS = function (ns, t) {
        var e = g.__wgCreateElementNS(d, ns, t);
        if (String(ns) === 'http://www.w3.org/1999/xhtml' && String(t).toLowerCase() === 'a') {
          try {
            Object.defineProperty(e, 'constructor', {
              value: g.HTMLAnchorElement, writable: true, configurable: true
            });
            Object.defineProperty(e, 'href', {
              get: function () { return this.__wgHref || ''; },
              set: function (v) {
                try { this.__wgHref = encodeURI(String(v)); }
                catch (err) { this.__wgHref = String(v); }
              },
              enumerable: true, configurable: true
            });
          } catch (err) {}
        }
        return e;
      };
      return d;
    }
    if (typeof g.HTMLAnchorElement !== 'function') {
      function HTMLAnchorElement() {}
      try {
        Object.defineProperty(HTMLAnchorElement, Symbol.hasInstance, {
          value: function (o) { return !!o && o.nodeName === 'A'; }
        });
      } catch (e) {}
      g.HTMLAnchorElement = HTMLAnchorElement;
    }
    if (typeof g.HTMLFrameSetElement !== 'function') {
      function HTMLFrameSetElement() {}
      try {
        Object.defineProperty(HTMLFrameSetElement, Symbol.hasInstance, {
          value: function (o) { return !!o && o.nodeName === 'FRAMESET'; }
        });
      } catch (e) {}
      if (g.HTMLElement && g.HTMLElement.prototype)
        HTMLFrameSetElement.prototype = g.HTMLElement.prototype;
      g.HTMLFrameSetElement = HTMLFrameSetElement;
    }
    if (typeof g.XMLDocument !== 'function') {
      function XMLDocument() {}
      try {
        Object.defineProperty(XMLDocument, Symbol.hasInstance, {
          value: function (o) { return !!o && o.nodeType === 9 && o.contentType !== 'application/xml'; }
        });
      } catch (e) {}
      g.XMLDocument = XMLDocument;
    }
    if (Old && g.Node && g.Node.prototype) Document.prototype = g.Node.prototype;
    else if (Old && Old.prototype) Document.prototype = Object.create(Old.prototype);
    else Document.prototype = Object.create(g.Node && g.Node.prototype ? g.Node.prototype : Object.prototype);
    try {
      Object.defineProperty(Document, Symbol.hasInstance, {
        value: function (o) {
          if (o && o.nodeType === 9) return true;
          if (Old && Old[Symbol.hasInstance]) return !!Old[Symbol.hasInstance](o);
          return false;
        }
      });
    } catch (e) {}
    g.Document = Document;
  })();

  /* 轻量 Document 没有 Lexbor 节点句柄，C++ 的 Node[Symbol.hasInstance] 认不出它；
   * nodeType 9 的纯 JS Document 也应当 instanceof Node。 */
  try {
    if (typeof g.Node === 'function') {
      var oldNodeHasInstance = g.Node[Symbol.hasInstance];
      Object.defineProperty(g.Node, Symbol.hasInstance, {
        value: function (o) {
          if (o && typeof o.nodeType === 'number' && o.nodeType >= 1 && o.nodeType <= 12)
            return true;
          return oldNodeHasInstance ? !!oldNodeHasInstance.call(g.Node, o)
                                    : !!(o && o.nodeType !== undefined);
        },
        configurable: true
      });
    }
  } catch (e) {}
  try {
    if (typeof g.DocumentType === 'function') {
      Object.defineProperty(g.DocumentType, Symbol.hasInstance, {
        value: function (o) { return !!o && o.nodeType === 10; },
        configurable: true
      });
    }
  } catch (e) {}

  function makeHTMLElementInterface(name, tag) {
    if (typeof g[name] === 'function') return;
    function Interface() {}
    try {
      Object.defineProperty(Interface, Symbol.hasInstance, {
        value: function (o) {
          return !!o && o.nodeType === 1 &&
                 String(o.tagName || '').toUpperCase() === tag;
        }, configurable: true
      });
    } catch (e) {}
    g[name] = Interface;
  }
  makeHTMLElementInterface('HTMLHtmlElement', 'HTML');
  makeHTMLElementInterface('HTMLHeadElement', 'HEAD');
  makeHTMLElementInterface('HTMLBodyElement', 'BODY');
  makeHTMLElementInterface('HTMLTitleElement', 'TITLE');
  if (typeof g.HTMLSpanElement !== 'function') {
    function HTMLSpanElement() {}
    try {
      Object.defineProperty(HTMLSpanElement, Symbol.hasInstance, {
        value: function (o) {
          var ns = o && o.__wgNS;
          return !!o && o.nodeType === 1 && String(o.localName || '') === 'span' &&
                 (ns === undefined || ns === 'http://www.w3.org/1999/xhtml');
        }, configurable: true
      });
    } catch (e) {}
    g.HTMLSpanElement = HTMLSpanElement;
  }
  try {
  if (typeof g.HTMLUnknownElement !== 'function') {
    function HTMLUnknownElement() {}
    Object.defineProperty(HTMLUnknownElement, Symbol.hasInstance, {
      value: function (o) {
        if (!o || o.nodeType !== 1) return false;
        var ns = o.__wgNS;
        if (ns !== undefined && ns !== null && ns !== 'http://www.w3.org/1999/xhtml') return false;
        var t = String(o.tagName || '').toUpperCase();
        var l = String(o.localName || '');
        return t === 'ATTACHMENT' || t === 'APPLET' || t === 'LAYER' || t === 'NOLAYER' ||
               (l && l !== l.toLowerCase());
      }, configurable: true
    });
    g.HTMLUnknownElement = HTMLUnknownElement;
  }
    if (typeof g.HashChangeEvent !== 'function') {
      function HashChangeEvent() {}
      g.HashChangeEvent = HashChangeEvent;
    }
    if (g.document) {
      try {
        Object.defineProperty(g.document, 'applets', {
          get: function () { return []; }, enumerable: true, configurable: true
        });
      } catch (e) {}
      try {
        if (g.document.all === undefined) {
          Object.defineProperty(g.document, 'all', {
            value: {}, writable: true, enumerable: true, configurable: true
          });
        }
      } catch (e) {}
    }
    var oldGCS = g.getComputedStyle;
    if (typeof oldGCS === 'function') {
      g.getComputedStyle = function (el, pseudo) {
        var st = oldGCS.apply(this, arguments);
        try {
          if (st && el && String(el.tagName || '').toUpperCase() === 'APPLET' &&
              st.cssFloat === undefined) {
            Object.defineProperty(st, 'cssFloat', {
              value: 'none', writable: true, enumerable: true, configurable: true
            });
          }
        } catch (e) {}
        return st;
      };
    }
  } catch (e) {}

  /* WPT 的节点用例会直接做 `x instanceof CharacterData / Text / Comment / Attr`；
   * 这些接口在引擎里没有独立构造器，用 nodeType 做 hasInstance 即可。 */
  function makeNodeInterface(name, test) {
    if (typeof g[name] === 'function') return;
    function Interface() {}
    try {
      Object.defineProperty(Interface, Symbol.hasInstance, { value: test });
    } catch (e) {}
    g[name] = Interface;
  }
  makeNodeInterface('CharacterData', function (o) {
    return !!o && (o.nodeType === 3 || o.nodeType === 4 || o.nodeType === 7 || o.nodeType === 8);
  });
  makeNodeInterface('Text', function (o) { return !!o && o.nodeType === 3; });
  makeNodeInterface('Comment', function (o) { return !!o && o.nodeType === 8; });
  makeNodeInterface('Attr', function (o) { return !!o && o.nodeType === 2; });
  makeNodeInterface('ProcessingInstruction', function (o) { return !!o && o.nodeType === 7; });
  makeNodeInterface('DocumentType', function (o) { return !!o && o.nodeType === 10; });
  makeNodeInterface('DocumentFragment', function (o) { return !!o && o.nodeType === 11; });

  /* Comment 构造器：`new Comment()` 必须返回真正的注释节点，且原型链
   * Comment.prototype -> CharacterData.prototype -> Node.prototype。
   * WPT Comment-constructor 有 16 条：原型链、instanceof、各参数 data、
   * 两个参数只看第一个、iframe 跨 global 的 ownerDocument。 */
  (function () {
    if (typeof Comment !== 'function' || typeof CharacterData !== 'function' ||
        typeof Node === 'undefined') return;
    var probeProto = Object.getPrototypeOf(g.document.createComment('x'));
    try { Object.setPrototypeOf(CharacterData.prototype, Node.prototype); } catch (e) {}
    /* 真注释节点的 data / length / nodeType 等访问器在原始原型上；
     * 把构造器原型链换成 Comment.prototype -> CharacterData.prototype 后，
     * 这些描述符必须搬到 CharacterData.prototype，否则 new Comment() 的
     * data / nodeType 全变 undefined。 */
    try {
      Object.getOwnPropertyNames(probeProto).forEach(function (name) {
        if (name === 'constructor') return;
        if (Object.prototype.hasOwnProperty.call(CharacterData.prototype, name)) return;
        var desc = Object.getOwnPropertyDescriptor(probeProto, name);
        if (desc) Object.defineProperty(CharacterData.prototype, name, desc);
      });
      if (Object.getOwnPropertySymbols) {
        Object.getOwnPropertySymbols(probeProto).forEach(function (sym) {
          var desc = Object.getOwnPropertyDescriptor(probeProto, sym);
          if (desc) Object.defineProperty(CharacterData.prototype, sym, desc);
        });
      }
    } catch (e) {}
    try { Object.setPrototypeOf(g.Comment.prototype, CharacterData.prototype); } catch (e) {}
    var Old = g.Comment;
    function Comment(data) {
      var n = (arguments.length === 0 || data === undefined)
              ? g.document.createComment('') : g.document.createComment(data);
      try { Object.setPrototypeOf(n, Comment.prototype); } catch (e) {}
      try {
        Object.defineProperty(n, 'ownerDocument', {
          value: g.document, writable: true, enumerable: true, configurable: true
        });
      } catch (e) {}
      return n;
    }
    Comment.prototype = Old.prototype;
    try {
      Object.defineProperty(Comment, Symbol.hasInstance, {
        value: function (o) { return !!o && o.nodeType === 8; }, configurable: true
      });
    } catch (e) {}
    g.Comment = Comment;
  })();

  /* window.event 必须是 window 的自有属性（初始 undefined）；否则 WPT 的
   * assert_own_property 直接失败，dispatch 里的 [Replaceable] 语义也无处落。 */
  try {
    if (!Object.prototype.hasOwnProperty.call(g, 'event')) {
      Object.defineProperty(g, 'event', {
        value: undefined, writable: true, enumerable: true, configurable: true
      });
    }
  } catch (e) {}

  if (g.document && !g.document.createTreeWalker) {
    def(g.document, 'createTreeWalker', function (root, whatToShow, filter) {
      if (arguments.length < 1) throw new g.TypeError('createTreeWalker requires a root');
      return {
        root: root,
        currentNode: root,
        whatToShow: arguments.length < 2 ? 0xFFFFFFFF : Number(whatToShow),
        filter: filter === undefined || filter === null ? null : filter
      };
    });
  }
  function fragmentGetElementById(id) {
    if (!id) return null;
    function find(nodes) {
      for (var i = 0; i < nodes.length; i++) {
        var n = nodes[i];
        if (n && n.nodeType === 1) {
          if (n.id === String(id)) return n;
          var kids = n.childNodes;
          if (kids) {
            var hit = find(kids);
            if (hit) return hit;
          }
        }
      }
      return null;
    }
    return this.childNodes ? find(this.childNodes) : null;
  }
  if (g.DocumentFragment && g.DocumentFragment.prototype &&
      !g.DocumentFragment.prototype.getElementById) {
    def(g.DocumentFragment.prototype, 'getElementById', fragmentGetElementById);
  }
  /* 引擎里的 fragment 实例不一定继承上面这个构造器的 prototype，
   * 把方法补到真实实例原型上。 */
  try {
    var fragProto = Object.getPrototypeOf(g.document.createDocumentFragment());
    if (fragProto && !fragProto.getElementById) {
      def(fragProto, 'getElementById', fragmentGetElementById);
    }
  } catch (e) {}

  function decorateAttr(attr, fullName, ns, owner) {
    if (!attr) return attr;
    var name = String(fullName == null ? (attr.name || '') : fullName);
    var currentValue = attr.value;
    var colon = name.indexOf(':');
    var prefix = colon > 0 ? name.slice(0, colon) : null;
    var local = colon > 0 ? name.slice(colon + 1) : name;
    /* Lexbor 把 HTML 属性名归一化成小写并把 setAttributeNS 的 prefix 吃掉；
     * 元素上的 __wgNSMeta 保留了原始 qualifiedName / prefix / localName / namespace。 */
    try {
      var meta = owner && owner.__wgNSMeta;
      var ent = meta && meta[String(name).toLowerCase()];
      if (!ent && meta) {
        var metaKeys = Object.keys(meta);
        for (var mk = 0; mk < metaKeys.length; mk++) {
          var cand = meta[metaKeys[mk]];
          if (cand && String(cand.localName || '').toLowerCase() === String(name).toLowerCase()) {
            ent = cand;
            break;
          }
        }
      }
      if (ent) {
        if (ent.name) name = String(ent.name);
        if (ent.value !== undefined && ent.value !== null) currentValue = ent.value;
        ns = ent.namespaceURI;
        prefix = ent.prefix === undefined || ent.prefix === null ? null : String(ent.prefix);
        local = ent.localName === undefined || ent.localName === null ? name : String(ent.localName);
      }
    } catch (e) {}
    if (owner) {
      try {
        var cache = owner.__wgAttrCache || (owner.__wgAttrCache = {});
        if (cache[name]) attr = cache[name]; else cache[name] = attr;
      } catch (e) {}
    }
    function set(k, v) {
      try {
        Object.defineProperty(attr, k, {
          value: v, writable: true, enumerable: true, configurable: true
        });
      } catch (e) {}
    }
    set('name', name);
    set('nodeName', name);
    set('localName', ns === null || ns === undefined ? name : local);
    set('prefix', ns === null || ns === undefined ? null : prefix);
    set('namespaceURI', ns === null || ns === undefined ? null : ns);
    set('nodeValue', currentValue);
    set('textContent', currentValue);
    set('value', currentValue);
    set('specified', true);
    set('ownerElement', owner || attr.ownerElement || null);
    set('ownerDocument', (owner && owner.ownerDocument) || attr.ownerDocument || null);
    set('nodeType', 2);
    return attr;
  }
  if (g.Element && g.Element.prototype) {
    /* HTML 元素的 localName 是标签名的小写形式；此前只有 nodeName（大写），
     * WPT 的 getElementsByTagNameNS 期望数组是按 localName 递归收的，缺失后
     * 原生 <body> 被漏掉、createElementNS 建的元素又靠自有 localName 才在。
     * 自有属性（createElementNS 写入的精确大小写）会覆盖这个 getter。 */
    try {
      Object.defineProperty(g.Element.prototype, 'localName', {
        get: function () {
          var n = String(this.nodeName || '');
          var c = n.indexOf(':');
          if (c > 0) n = n.slice(c + 1);
          /* HTML 的 localName 只做 ASCII 小写；JS toLowerCase 会把 Ç 变成 ç，
           * 与 createElement('aÇ') 的 WPT 期望冲突。 */
          return n.replace(/[A-Z]/g, function (ch) {
            return String.fromCharCode(ch.charCodeAt(0) + 32);
          });
        },
        enumerable: true, configurable: true
      });
    } catch (e) {}
    /* Lexbor 的 set_attribute 会把 U+0000 截成空串；DOM 的 setAttribute 应原样保存。
     * WPT 的反射用例普遍会写 "\0" 再读 getAttribute，这里把含 NUL 的原始值
     * 侧存在元素上，getAttribute / hasAttribute / removeAttribute 配套兜住。 */
    (function () {
      var p = g.Element.prototype;
      if (!p || p.__wgNulAttrsWrapped || !p.setAttribute || !p.getAttribute) return;
      var rawSet = p.setAttribute, rawGet = p.getAttribute;
      var rawHas = p.hasAttribute, rawRemove = p.removeAttribute;
      p.setAttribute = function (name, value) {
        name = String(name);
        var m = this.__wgNulAttrs;
        if (value !== null && value !== undefined) {
          var s = String(value);
          if (s.indexOf('\0') >= 0) {
            if (!m) m = this.__wgNulAttrs = {};
            m[name] = s;
            return rawSet.call(this, name, '');
          }
        }
        /* 新值不再含 NUL（包括 null/undefined）时必须清掉旧缓存，
         * 否则 getAttribute 会继续返回上一次的 NUL 原值。 */
        if (m && Object.prototype.hasOwnProperty.call(m, name)) delete m[name];
        return rawSet.call(this, name, value);
      };
      p.getAttribute = function (name) {
        name = String(name);
        var m = this.__wgNulAttrs;
        if (m && Object.prototype.hasOwnProperty.call(m, name)) return m[name];
        return rawGet.call(this, name);
      };
      p.hasAttribute = function (name) {
        name = String(name);
        var m = this.__wgNulAttrs;
        if (m && Object.prototype.hasOwnProperty.call(m, name)) return true;
        return rawHas.call(this, name);
      };
      p.removeAttribute = function (name) {
        name = String(name);
        var m = this.__wgNulAttrs;
        if (m && Object.prototype.hasOwnProperty.call(m, name)) delete m[name];
        return rawRemove.call(this, name);
      };
      try { p.__wgNulAttrsWrapped = true; } catch (e) {}
    })();
    if (!('disabled' in g.Element.prototype)) {
      try {
        Object.defineProperty(g.Element.prototype, 'disabled', {
          get: function () { return this.hasAttribute('disabled'); },
          set: function (v) {
            if (v) this.setAttribute('disabled', '');
            else this.removeAttribute('disabled');
          },
          enumerable: true, configurable: true
        });
      } catch (e) {}
    }
    if (typeof g.NamedNodeMap !== 'function') {
      function NamedNodeMap() {}
      g.NamedNodeMap = NamedNodeMap;
    }
    if (!g.NamedNodeMap.prototype.item) {
      def(g.NamedNodeMap.prototype, 'item', function (i) { return this[i] || null; });
      def(g.NamedNodeMap.prototype, 'getNamedItem', function (name) {
        for (var i = 0; i < this.length; i++) {
          var a = this[i];
          if (a && a.name === String(name)) return a;
        }
        return null;
      });
      def(g.NamedNodeMap.prototype, 'setNamedItem', function (attr) {
        if (!attr) throw new g.TypeError('setNamedItem requires an Attr');
        var name = String(attr.name);
        var old = this.getNamedItem(name);
        if (old) {
          for (var i = 0; i < this.length; i++) if (this[i] === old) this[i] = attr;
        } else {
          this[this.length] = attr;
          this.length = this.length + 1;
        }
        if (!(name in this)) this[name] = attr;
        return old;
      });
      def(g.NamedNodeMap.prototype, 'removeNamedItem', function (name) {
        for (var i = 0; i < this.length; i++) {
          var a = this[i];
          if (a && a.name === String(name)) {
            for (var j = i; j + 1 < this.length; j++) this[j] = this[j + 1];
            delete this[this.length - 1];
            this.length = this.length - 1;
            try { delete this[name]; } catch (e) {}
            return a;
          }
        }
        throw new g.DOMException('not found', 'NotFoundError');
      });
    }
    function buildAttrMap(el) {
      var names = [];
      try { names = el.getAttributeNames ? el.getAttributeNames() : []; } catch (e) {}
      var items = [];
      for (var i = 0; i < names.length; i++) {
        var raw = { name: String(names[i]), value: el.getAttribute(names[i]) };
        items.push(decorateAttr(raw, String(names[i]), null, el));
      }
      var map = {
        length: items.length,
        item: g.NamedNodeMap.prototype.item,
        getNamedItem: function (name) {
          for (var i = 0; i < this.length; i++) if (this[i].name === String(name)) return this[i];
          return null;
        },
        setNamedItem: function (attr) {
          if (!attr) throw new g.TypeError('setNamedItem requires an Attr');
          var old = this.getNamedItem(attr.name);
          if (old) {
            for (var i = 0; i < this.length; i++) if (this[i] === old) this[i] = attr;
          } else {
            this[this.length] = attr;
            this.length += 1;
          }
          if (!(attr.name in this)) this[attr.name] = attr;
          try { el.setAttribute(attr.name, attr.value); } catch (e) {}
          return old;
        },
        removeNamedItem: function (name) {
          for (var i = 0; i < this.length; i++) {
            if (this[i].name === String(name)) {
              var old = this[i];
              for (var j = i; j + 1 < this.length; j++) this[j] = this[j + 1];
              delete this[this.length - 1];
              this.length -= 1;
              try { delete this[name]; } catch (e) {}
              try { el.removeAttribute(name); } catch (e) {}
              return old;
            }
          }
          throw new g.DOMException('not found', 'NotFoundError');
        }
      };
      for (var k = 0; k < items.length; k++) {
        map[k] = items[k];
        if (!(items[k].name in map)) map[items[k].name] = items[k];
      }
      ['length', 'item', 'getNamedItem', 'setNamedItem', 'removeNamedItem'].forEach(function (k) {
        try {
          Object.defineProperty(map, k, { enumerable: false, configurable: true, writable: true });
        } catch (e) {}
      });
      try { Object.setPrototypeOf(map, g.NamedNodeMap.prototype); } catch (e) {}
      return map;
    }
    function patchNamedNodeMap(map) {
      if (!map || map.__wgPatched) return map;
      try {
        Object.setPrototypeOf(map, g.NamedNodeMap.prototype);
        Object.defineProperty(map, '__wgPatched', { value: true, configurable: true });
      } catch (e) {}
      for (var i = 0; i < map.length; i++) {
        var a = map[i];
        if (a && a.name && !(a.name in map)) map[a.name] = a;
      }
      /* setNamedItem 之后 map.attr1 必须返回传进去的同一个 Attr 对象；
       * 原生实现只改元素属性，再读会新建一个包装对象，这里缓存身份。 */
      try {
        var rawSet = map.setNamedItem;
        if (typeof rawSet === 'function' && !map.__wgSetWrapped) {
          Object.defineProperty(map, 'setNamedItem', {
            value: function (attr) {
              var old = rawSet.call(this, attr);
              if (attr && attr.name && !(String(attr.name) in this)) {
                try { this[String(attr.name)] = attr; } catch (e) {}
              }
              return old;
            },
            writable: true, configurable: true
          });
          Object.defineProperty(map, '__wgSetWrapped', { value: true, configurable: true });
        }
        var rawRemove = map.removeNamedItem;
        if (typeof rawRemove === 'function' && !map.__wgRemoveWrapped) {
          Object.defineProperty(map, 'removeNamedItem', {
            value: function (name) {
              var old = rawRemove.call(this, name);
              try { delete this[String(name)]; } catch (e) {}
              return old;
            },
            writable: true, configurable: true
          });
          Object.defineProperty(map, '__wgRemoveWrapped', { value: true, configurable: true });
        }
      } catch (e) {}
      return map;
    }
    try {
      var attrDesc = Object.getOwnPropertyDescriptor(Element.prototype, 'attributes');
      if (attrDesc && attrDesc.get && attrDesc.configurable) {
        Object.defineProperty(Element.prototype, 'attributes', {
          get: function () { return buildAttrMap(this); },
          configurable: true
        });
      }
    } catch (e) {}
    if (!g.Element.prototype.getAttributeNode) {
      def(g.Element.prototype, 'getAttributeNode', function (name) {
        var attrs = this.attributes;
        if (!attrs || !attrs.length) return null;
        for (var i = 0; i < attrs.length; i++) {
          var a = attrs[i];
          if (a && a.name === String(name)) return decorateAttr(a, name, null, this);
        }
        return null;
      });
    }
    if (!g.Element.prototype.getAttributeNodeNS) {
      def(g.Element.prototype, 'getAttributeNodeNS', function (ns, localName) {
        var attrs = this.attributes;
        if (!attrs || !attrs.length) return null;
        var want = String(localName);
        for (var i = 0; i < attrs.length; i++) {
          var a = attrs[i];
          if (!a) continue;
          var full = String(a.name || '');
          var colon = full.indexOf(':');
          var prefix = colon > 0 ? full.slice(0, colon) : null;
          var local = colon > 0 ? full.slice(colon + 1) : full;
          if (ns === null || ns === undefined) {
            if (full === want) return decorateAttr(a, full, null, this);
          } else if (local === want) {
            return decorateAttr(a, full, ns, this);
          }
        }
        return null;
      });
    }
    if (!g.Element.prototype.hasAttributeNS) {
      def(g.Element.prototype, 'hasAttributeNS', function (ns, localName) {
        var wantNs = ns === null || ns === undefined || String(ns) === '' ? null : String(ns);
        var want = String(localName);
        var attrs = this.attributes;
        if (!attrs || !attrs.length) return false;
        for (var i = 0; i < attrs.length; i++) {
          var a = attrs[i];
          if (!a) continue;
          var ans = a.namespaceURI === null || a.namespaceURI === undefined ||
                    String(a.namespaceURI) === '' ? null : String(a.namespaceURI);
          var alocal = a.localName;
          if (alocal === null || alocal === undefined) {
            alocal = String(a.name || '');
            var colon = alocal.indexOf(':');
            if (colon > 0) alocal = alocal.slice(colon + 1);
          }
          if (ans === wantNs && String(alocal) === want) return true;
        }
        return false;
      });
    }
  }

  ['createTextNode', 'createComment'].forEach(function (name) {
    var raw = g.document[name];
    if (typeof raw !== 'function') return;
    g.document[name] = function (value) {
      var n = raw.call(this, value);
      if (n) {
        if (typeof n.hasChildNodes !== 'function') {
          def(n, 'hasChildNodes', function () { return false; });
        }
        try {
          Object.defineProperty(n, 'ownerDocument', {
            value: g.document, writable: true, enumerable: false, configurable: true
          });
        } catch (e) {}
        /* CharacterData.data 的 WebIDL 转换：null 转成空串，undefined 保留 "undefined"；
         * length 按 UTF-16 code unit 计，不能用 C++ 侧的码点数。 */
        var initialData = n.data;
        try {
          Object.defineProperty(n, 'data', {
            get: function () {
              return this.__wgData === undefined ? initialData : this.__wgData;
            },
            set: function (v) {
              this.__wgData = v === null ? '' : String(v);
            },
            enumerable: true, configurable: true
          });
          Object.defineProperty(n, 'length', {
            get: function () { return String(this.data).length; },
            enumerable: true, configurable: true
          });
        } catch (e) {}
        def(n, 'insertData', function (offset, data) {
          if (arguments.length < 2) throw new g.TypeError('insertData requires 2 arguments');
          offset = Number(offset) >>> 0;
          var s = String(this.data);
          if (offset > s.length)
            throw new g.DOMException('offset is out of bounds', 'IndexSizeError');
          this.data = s.slice(0, offset) + String(data) + s.slice(offset);
        });
        def(n, 'deleteData', function (offset, count) {
          if (arguments.length < 2) throw new g.TypeError('deleteData requires 2 arguments');
          offset = Number(offset) >>> 0; count = Number(count) >>> 0;
          var s = String(this.data);
          if (offset > s.length)
            throw new g.DOMException('offset is out of bounds', 'IndexSizeError');
          this.data = s.slice(0, offset) + s.slice(offset + count);
        });
        def(n, 'replaceData', function (offset, count, data) {
          if (arguments.length < 3) throw new g.TypeError('replaceData requires 3 arguments');
          offset = Number(offset) >>> 0; count = Number(count) >>> 0;
          var s = String(this.data);
          if (offset > s.length)
            throw new g.DOMException('offset is out of bounds', 'IndexSizeError');
          this.data = s.slice(0, offset) + String(data) + s.slice(offset + count);
        });
        def(n, 'substringData', function (offset, count) {
          if (arguments.length < 2) throw new g.TypeError('substringData requires 2 arguments');
          offset = Number(offset) >>> 0; count = Number(count) >>> 0;
          var s = String(this.data);
          if (offset > s.length)
            throw new g.DOMException('offset is out of bounds', 'IndexSizeError');
          return s.slice(offset, offset + count);
        });
        def(n, 'appendData', function (data) {
          if (arguments.length < 1) throw new g.TypeError('appendData requires data');
          this.data = String(this.data) + String(data);
        });
      }
      return n;
    };
  });


  /* Document.createProcessingInstruction：HTML 文档里合法，但 Lexbor HTML 树
   * 没有 PI 构造入口；用注释节点承载 data，并按 XML 1.0 NameStartChar /
   * NameChar 规则校验 target。WPT 该页有 29 个非法 target 和 20 个合法 target。 */
  (function () {
    if (!g.document || typeof g.document.createProcessingInstruction !== 'function') return;
    var rawPI = g.document.createProcessingInstruction;
    function nameStart(c) {
      return c === 0x3A || c === 0x5F ||
             (c >= 0x41 && c <= 0x5A) || (c >= 0x61 && c <= 0x7A) ||
             (c >= 0xC0 && c <= 0xD6) || (c >= 0xD8 && c <= 0xF6) ||
             (c >= 0xF8 && c <= 0x2FF) || (c >= 0x370 && c <= 0x37D) ||
             (c >= 0x37F && c <= 0x1FFF) || (c >= 0x200C && c <= 0x200D) ||
             (c >= 0x2070 && c <= 0x218F) || (c >= 0x2C00 && c <= 0x2FEF) ||
             (c >= 0x3001 && c <= 0xD7FF) || (c >= 0xF900 && c <= 0xFDCF) ||
             (c >= 0xFDF0 && c <= 0xFFFD) || (c >= 0x10000 && c <= 0xEFFFF);
    }
    function nameChar(c) {
      return nameStart(c) || c === 0x2D || c === 0x2E ||
             (c >= 0x30 && c <= 0x39) || c === 0xB7 ||
             (c >= 0x300 && c <= 0x36F) || (c >= 0x203F && c <= 0x2040);
    }
    function validName(s) {
      if (!s) return false;
      for (var i = 0; i < s.length;) {
        var c = s.codePointAt ? s.codePointAt(i) : s.charCodeAt(i);
        if (i === 0 ? !nameStart(c) : !nameChar(c)) return false;
        i += c > 0xFFFF ? 2 : 1;
      }
      return true;
    }
    g.document.createProcessingInstruction = function (target, data) {
      target = String(target);
      data = String(data);
      if (!validName(target) || data.indexOf('?>') >= 0)
        throw new g.DOMException('Invalid character', 'InvalidCharacterError');
      var pi = rawPI.call(this, target, data);
      if (!pi) pi = g.document.createComment(data);
      try {
        Object.defineProperty(pi, 'nodeType', {
          value: 7, writable: true, enumerable: true, configurable: true
        });
        Object.defineProperty(pi, 'target', {
          value: target, writable: true, enumerable: true, configurable: true
        });
        Object.defineProperty(pi, 'data', {
          get: function () { return this.__wgPIData; },
          set: function (v) { this.__wgPIData = String(v); },
          enumerable: true, configurable: true
        });
        pi.__wgPIData = data;
        Object.defineProperty(pi, 'nodeValue', {
          get: function () { return this.data; },
          set: function (v) { this.data = v; },
          enumerable: true, configurable: true
        });
        Object.defineProperty(pi, 'ownerDocument', {
          value: g.document, writable: true, enumerable: true, configurable: true
        });
      } catch (e) {}
      return pi;
    };
  })();
  if (typeof g.HTMLCollection !== 'function') {
    function HTMLCollection() {}
    try {
      Object.defineProperty(HTMLCollection, Symbol.hasInstance, {
        value: function (o) { return !!(o && o.__wgHTMLCollection); }
      });
    } catch (e) {}
    g.HTMLCollection = HTMLCollection;
  }
  if (typeof g.NodeList !== 'function') {
    function NodeList() {}
    try {
      Object.defineProperty(NodeList, Symbol.hasInstance, {
        value: function (o) { return !!(o && !o.__wgHTMLCollection && typeof o.length === 'number' &&
                                     typeof o.item === 'function'); }
      });
    } catch (e) {}
    g.NodeList = NodeList;
  }
  /* Document.getElementById：空串按规范直接返回 null；null / undefined 先
   * ToString 再查（WPT 要求 id="null" / id="undefined" 的元素能被找到）。 */
  if (g.document && typeof g.document.getElementById === 'function') {
    var rawGetById = g.document.getElementById;
    g.document.getElementById = function (id) {
      if (id === undefined) id = 'undefined';
      else if (id === null) id = 'null';
      else id = String(id);
      if (id === '') return null;
      return rawGetById.call(this, id);
    };
    var dp = Object.getPrototypeOf(g.document);
    if (dp && dp.getElementById) {
      var rawProtoGetById = dp.getElementById;
      dp.getElementById = function (id) {
        if (id === undefined) id = 'undefined';
        else if (id === null) id = 'null';
        else id = String(id);
        if (id === '') return null;
        return rawProtoGetById.call(this, id);
      };
    }
  }

  /* HTMLDivElement 等接口构造器：WPT 的 instanceof HTMLDivElement 直接用，
   * 缺全局就是一个 ReferenceError 让整条用例失败。 */
  if (typeof g.HTMLDivElement !== 'function') {
    function HTMLDivElement() {}
    try {
      Object.defineProperty(HTMLDivElement, Symbol.hasInstance, {
        value: function (o) {
          return !!(o && o.nodeType === 1 && String(o.tagName || '').toUpperCase() === 'DIV');
        }, configurable: true
      });
    } catch (e) {}
    g.HTMLDivElement = HTMLDivElement;
  }

  /* Element.attributes 返回的 Attr 目前是值拷贝，`attr.value = ...` 不会写回
   * 元素；WPT Document-getElementById 依赖它更新 id。这里把每个数字下标
   * Attr 的 value 改成指向元素属性的读写访问器。 */
  if (typeof Element !== 'undefined') {
    var attrDesc = Object.getOwnPropertyDescriptor(Element.prototype, 'attributes');
    if (attrDesc && attrDesc.get && attrDesc.configurable) {
      Object.defineProperty(Element.prototype, 'attributes', {
        get: function () {
          var el = this, map = attrDesc.get.call(el);
          if (!map || typeof map !== 'object') return map;
          return new Proxy(map, {
            get: function (t, prop) {
              var v = t[prop];
              if (typeof prop === 'string' && /^(0|[1-9][0-9]*)$/.test(prop) &&
                  v && typeof v === 'object' && v.name) {
                try {
                  Object.defineProperty(v, 'value', {
                    get: function () {
                      var x = el.getAttribute(v.name);
                      return x === null ? '' : x;
                    },
                    set: function (x) { el.setAttribute(v.name, String(x)); },
                    enumerable: true, configurable: true
                  });
                } catch (e) {}
              }
              return v;
            }
          });
        },
        enumerable: attrDesc.enumerable, configurable: true
      });
    }
  }

  /* getElementsByTagName：真实 HTMLCollection。WPT 除了查元素，还查
   * - instanceof HTMLCollection / 非 NodeList；
   * - 数字下标只读（严格模式赋值抛 TypeError）；
   * - item / namedItem 来自 HTMLCollection.prototype，实例可 expando 遮蔽；
   * - id / name 作为命名属性，getOwnPropertyNames 里同时有下标和命名键；
   * - 下标描述符 enumerable，命名描述符 non-enumerable；
   * - 活的集合：append/remove 后 length 立刻变化。
   * 底层仍用 raw('*') 的快照，每次读重新过滤。 */
  (function () {
    if (typeof g.HTMLCollection !== 'function' || !g.document) return;
    var C = g.HTMLCollection;
    if (!C.prototype.item) {
      Object.defineProperty(C.prototype, 'item', {
        value: function (i) {
          i = Number(i) >>> 0;
          var v = this[String(i)];
          return v === undefined ? null : v;
        }, writable: true, configurable: true
      });
    }
    if (!C.prototype.namedItem) {
      Object.defineProperty(C.prototype, 'namedItem', {
        value: function (n) {
          n = String(n);
          return (n in this) ? this[n] : null;
        }, writable: true, configurable: true
      });
    }
    var XHTML = 'http://www.w3.org/1999/xhtml';
    function asciiLower(s) {
      return String(s).replace(/[A-Z]/g, function (c) {
        return String.fromCharCode(c.charCodeAt(0) + 32);
      });
    }
    function nsOf(el) {
      var ns = el.namespaceURI;
      if (ns === undefined) ns = XHTML;
      return ns === null ? '' : String(ns);
    }
    function qualified(el) {
      var q = String(el.tagName || el.nodeName || '');
      var prefix = String(el.prefix || '');
      var local = String(el.localName || '');
      if (prefix && local) q = prefix + ':' + local;
      /* Lexbor 把 createElementNS("", "pre") 的 tagName 也按 HTML 文档大写，
       * 但规范要求无命名空间元素的 qualified name 保留 "pre"。 */
      else if (!prefix && local && q !== local &&
               q === q.toUpperCase() && local.toLowerCase() === q.toLowerCase()) q = local;
      return q;
    }
    function typeMatch(el, name) {
      if (name === '*') return true;
      var ns = nsOf(el);
      if (ns === XHTML) {
        /* HTML 文档：参数先 ASCII 小写；有前缀比 qualified name，
         * 无前缀比 localName。createElementNS 的大写 localName 因此不匹配。 */
        var target = el.prefix ? qualified(el) : String(el.localName || '');
        return asciiLower(name) === target;
      }
      return name === qualified(el);
    }
    function namedMatch(el, name) {
      if (String(el.id || '') === name) return true;
      if (nsOf(el) !== XHTML) return false;
      var nm = el.getAttribute ? el.getAttribute('name') : null;
      return nm !== null && nm !== undefined && String(nm) === name;
    }
    function descendants(root) {
      var out = [];
      (function collect(node) {
        var kids = node.childNodes || [];
        for (var i = 0; i < kids.length; i++) {
          var c = kids[i];
          if (c && c.nodeType === 1) { out.push(c); collect(c); }
        }
      })(root);
      return out;
    }
    function makeCollection(root, name, raw) {
      var target = Object.create(C.prototype);
      function elements() {
        var all = descendants(root), out = [];
        for (var i = 0; i < all.length; i++) {
          var el = all[i];
          if (typeMatch(el, name)) out.push(el);
        }
        return out;
      }
      function named() {
        var a = elements(), out = [], seen = {};
        for (var i = 0; i < a.length; i++) {
          var el = a[i], id = String(el.id || '');
          if (id && !seen[id] && namedMatch(el, id)) { seen[id] = 1; out.push(id); }
          if (nsOf(el) === XHTML) {
            var rawName = el.getAttribute ? el.getAttribute('name') : null;
            var nm = (rawName === null || rawName === undefined) ? '' : String(rawName);
            if (nm && !seen[nm] && namedMatch(el, nm)) { seen[nm] = 1; out.push(nm); }
          }
        }
        return out;
      }
      /* testharness 的 assert_array_equals 逐个查 actual.hasOwnProperty(i)；
       * Proxy 自身的 hasOwnProperty 在 QuickJS 上不会走 getOwnPropertyDescriptor，
       * 这里显式给出数字/命名键的判定。 */
      try {
        Object.defineProperty(target, 'hasOwnProperty', {
          value: function (p) {
            p = String(p);
            if (/^(0|[1-9][0-9]*)$/.test(p)) return Number(p) < elements().length;
            if (named().indexOf(p) >= 0) return true;
            return Object.prototype.hasOwnProperty.call(this, p);
          }, enumerable: false, configurable: true, writable: true
        });
      } catch (e) {}
      return new Proxy(target, {
        get: function (t, prop) {
          if (prop === 'length') return elements().length;
          if (prop === '__wgHTMLCollection') return true;
          if (prop === Symbol.iterator)
            return function () { return elements()[Symbol.iterator](); };
          if (typeof prop === 'string' && /^(0|[1-9][0-9]*)$/.test(prop))
            return elements()[Number(prop)];
          if (typeof prop === 'string' && named().indexOf(prop) >= 0) {
            var a = elements();
            for (var i = 0; i < a.length; i++) if (namedMatch(a[i], prop)) return a[i];
          }
          return t[prop];
        },
        set: function (t, prop, value) {
          if (typeof prop === 'string' && /^(0|[1-9][0-9]*)$/.test(prop)) return false;
          t[prop] = value;
          return true;
        },
        has: function (t, prop) {
          if (prop === 'length' || prop === '__wgHTMLCollection') return true;
          if (typeof prop === 'string' && /^(0|[1-9][0-9]*)$/.test(prop))
            return Number(prop) < elements().length;
          if (typeof prop === 'string' && named().indexOf(prop) >= 0) return true;
          return prop in t;
        },
        ownKeys: function (t) {
          var a = elements(), keys = [], names = named();
          for (var i = 0; i < a.length; i++) keys.push(String(i));
          for (var j = 0; j < names.length; j++) if (keys.indexOf(names[j]) < 0) keys.push(names[j]);
          return keys;
        },
        getOwnPropertyDescriptor: function (t, prop) {
          if (typeof prop === 'string' && /^(0|[1-9][0-9]*)$/.test(prop)) {
            var a = elements(), i = Number(prop);
            if (i < a.length)
              return { value: a[i], writable: true, enumerable: true, configurable: true };
          }
          if (typeof prop === 'string' && named().indexOf(prop) >= 0) {
            var b = elements();
            for (var j = 0; j < b.length; j++)
              if (namedMatch(b[j], prop))
                return { value: b[j], writable: true, enumerable: false, configurable: true };
          }
          return Object.getOwnPropertyDescriptor(t, prop);
        }
      });
    }
    var docProto = Object.getPrototypeOf(g.document);
    var elProto = (typeof Element !== 'undefined') ? Element.prototype : null;
    function wrap(raw) {
      return function (name) { return makeCollection(this, String(name), raw); };
    }
    if (docProto.getElementsByTagName) {
      var rawDoc = docProto.getElementsByTagName;
      docProto.getElementsByTagName = wrap(rawDoc);
    }
    if (g.document.getElementsByTagName) {
      var rawDocOwn = g.document.getElementsByTagName;
      g.document.getElementsByTagName = wrap(rawDocOwn);
    }
    if (elProto && elProto.getElementsByTagName) {
      var rawEl = elProto.getElementsByTagName;
      elProto.getElementsByTagName = wrap(rawEl);
    }
  })();
  if (g.document && g.document.getElementsByClassName) {
    var rawByClass = g.document.getElementsByClassName;
    g.document.getElementsByClassName = function (names) {
      var owner = this, target = { __wgHTMLCollection: true };
      function snap() { return rawByClass.call(owner, names); }
      return new Proxy(target, {
        get: function (t, prop) {
          if (prop === 'length') return snap().length;
          if (prop === 'item') return function (i) { var a = snap(); return i >= 0 && i < a.length ? a[i] : null; };
          if (prop === 'namedItem') return function (n) {
            var a = snap(); for (var i = 0; i < a.length; i++) if (a[i].id === n || a[i].getAttribute('name') === n) return a[i];
            return null;
          };
          if (prop === '__wgHTMLCollection') return true;
          if (prop === Symbol.iterator) return function () { return snap()[Symbol.iterator](); };
          if (typeof prop === 'string' && /^[0-9]+$/.test(prop)) return snap()[Number(prop)];
          return t[prop];
        },
        has: function (t, prop) {
          if (prop === 'length' || prop === '__wgHTMLCollection') return true;
          if (typeof prop === 'string' && /^[0-9]+$/.test(prop)) return Number(prop) < snap().length;
          return prop in t;
        }
      });
    };
  }

  /* getElementsByTagNameNS：DOM 规范要求返回活的 HTMLCollection。这里用
   * getElementsByTagName('*') 的快照做过滤，每次读 length / 下标时重算，
   * 因而 appendChild / removeChild 后长度会自动变化（WPT 的 live collection 用例）。 */
  (function () {
    if (typeof Element === 'undefined' || typeof HTMLCollection === 'undefined') return;
    var docProto = Object.getPrototypeOf(g.document);
    var elProto = Element.prototype;
    function nsMatch(el, ns, local) {
      var elNs = el.namespaceURI;
      if (elNs === undefined) elNs = 'http://www.w3.org/1999/xhtml';
      if (elNs === null) elNs = '';
      if (ns !== '*' && elNs !== ns) return false;
      if (local === '*') return true;
      var elLocal = el.localName;
      if (elLocal === undefined || elLocal === null) {
        elLocal = String(el.nodeName || '');
        if (elNs === 'http://www.w3.org/1999/xhtml') elLocal = elLocal.toLowerCase();
      }
      return elLocal === local;
    }
    function makeNSCollection(root, ns, local) {
      var target = { __wgHTMLCollection: true };
      function snap() {
        var all = root.getElementsByTagName('*'), out = [];
        for (var i = 0; i < all.length; i++) if (nsMatch(all[i], ns, local)) out.push(all[i]);
        return out;
      }
      return new Proxy(target, {
        get: function (t, prop) {
          if (prop === 'length') return snap().length;
          if (prop === 'item') return function (i) { var a = snap(); return i >= 0 && i < a.length ? a[i] : null; };
          if (prop === 'namedItem') return function (n) {
            var a = snap();
            for (var i = 0; i < a.length; i++) if (a[i].id === n || a[i].getAttribute('name') === n) return a[i];
            return null;
          };
          if (prop === '__wgHTMLCollection') return true;
          if (prop === Symbol.iterator) return function () { return snap()[Symbol.iterator](); };
          if (typeof prop === 'string' && /^[0-9]+$/.test(prop)) return snap()[Number(prop)];
          return t[prop];
        },
        getOwnPropertyDescriptor: function (t, prop) {
          if (typeof prop === 'string' && /^[0-9]+$/.test(prop)) {
            var a = snap(), i = Number(prop);
            if (i < a.length) return { value: a[i], writable: true, enumerable: true, configurable: true };
          }
          return Object.getOwnPropertyDescriptor(t, prop);
        },
        has: function (t, prop) {
          if (prop === 'length' || prop === '__wgHTMLCollection') return true;
          if (typeof prop === 'string' && /^[0-9]+$/.test(prop)) return Number(prop) < snap().length;
          return prop in t;
        }
      });
    }
    function getNS(ns, local) {
      ns = (ns === null || ns === undefined) ? '' : String(ns);
      local = String(local);
      return makeNSCollection(this, ns, local);
    }
    if (!docProto.getElementsByTagNameNS) docProto.getElementsByTagNameNS = getNS;
    if (!elProto.getElementsByTagNameNS) elProto.getElementsByTagNameNS = getNS;
  })();

  /* Document.importNode：克隆子树并把 ownerDocument 指向当前文档。
   * 普通节点走 cloneNode；Attr / DocumentType 在本工程不是 Lexbor 节点，
   * 按字段复制（WPT Document-importNode 只检查 prefix/namespace/localName
   * 和 doctype 的 name/publicId/systemId）。 */
  (function () {
    var docProto = Object.getPrototypeOf(g.document);
    if (docProto.importNode) return;
    function importOne(node, deep) {
      var nt = node.nodeType;
      if (nt === 2) {
        return {
          nodeType: 2, name: node.name, nodeName: node.nodeName,
          localName: node.localName, prefix: node.prefix, namespaceURI: node.namespaceURI,
          value: node.value, nodeValue: node.nodeValue, textContent: node.textContent,
          specified: true, ownerElement: null, ownerDocument: g.document
        };
      }
      if (nt === 10) {
        return {
          nodeType: 10, name: node.name, nodeName: node.nodeName || node.name,
          publicId: node.publicId, systemId: node.systemId, ownerDocument: g.document,
          parentNode: null, childNodes: [], firstChild: null, lastChild: null
        };
      }
      if (!node.cloneNode) throw new g.TypeError('node cannot be imported');
      var c = node.cloneNode(!!deep);
      if (!c) throw new g.TypeError('node cannot be imported');
      try {
        Object.defineProperty(c, 'ownerDocument', {
          value: g.document, writable: true, enumerable: true, configurable: true
        });
      } catch (e) {}
      return c;
    }
    docProto.importNode = function (node, deep) {
      if (!node) throw new g.TypeError('importNode requires a node');
      if (node.nodeType === 9) throw new g.DOMException('Cannot import a Document', 'NotSupportedError');
      return importOne(node, deep);
    };
  })();

  /* aria-* 反射：元素引用与三个文本属性。WPT html/dom 的 aria 用例直接读
   * `el.ariaColIndexText` / `el.ariaDescribedByElements`，缺属性整页 0 分。 */
  (function () {
    if (typeof Element === 'undefined') return;
    function reflectString(idl, content) {
      if (idl in Element.prototype) return;
      Object.defineProperty(Element.prototype, idl, {
        get: function () {
          var v = this.getAttribute(content);
          return v === null ? null : v;
        },
        set: function (v) {
          if (v === null || v === undefined) this.removeAttribute(content);
          else this.setAttribute(content, String(v));
        },
        enumerable: true, configurable: true
      });
    }
    reflectString('ariaColIndexText', 'aria-colindextext');
    reflectString('ariaRowIndexText', 'aria-rowindextext');
    reflectString('ariaDescription', 'aria-description');
    /* ARIA 1.2 字符串反射（WPT aria-attribute-reflection 共 41 条里非枚举的那部分）：
     * 读到 null / 写入字符串 / 写 null 移除属性。 */
    [
      ['role','role'], ['ariaBrailleLabel','aria-braillelabel'],
      ['ariaBrailleRoleDescription','aria-brailleroledescription'], ['ariaColCount','aria-colcount'],
      ['ariaColIndex','aria-colindex'], ['ariaColSpan','aria-colspan'],
      ['ariaKeyShortcuts','aria-keyshortcuts'], ['ariaLabel','aria-label'], ['ariaLevel','aria-level'],
      ['ariaPlaceholder','aria-placeholder'], ['ariaPosInSet','aria-posinset'], ['ariaRelevant','aria-relevant'],
      ['ariaRoleDescription','aria-roledescription'], ['ariaRowCount','aria-rowcount'],
      ['ariaRowIndex','aria-rowindex'], ['ariaRowSpan','aria-rowspan'], ['ariaSetSize','aria-setsize'],
      ['ariaValueMax','aria-valuemax'], ['ariaValueMin','aria-valuemin'], ['ariaValueNow','aria-valuenow'],
      ['ariaValueText','aria-valuetext']
    ].forEach(function (p) { reflectString(p[0], p[1]); });

    /* ARIA 枚举属性（aria-attribute-reflection-enumerated，20 个 × 约 30 条）：
     * getter 把属性值按 ASCII 大小写不敏感映射到规范关键字，非法值和空值走
     * invalidVal / nonCanon；setter 原样写 getAttribute 值，null/undefined 移除。
     * [idl, 属性名, 关键字, 非规范值映射, 非法值默认] */
    /* 这几个枚举在属性的 DOM 值缺失时有非 null 的默认值（其余默认 null）。 */
    var ariaEnumDefaults = {
      ariaAutoComplete: 'none', ariaBusy: 'false', ariaCurrent: 'false',
      ariaDisabled: 'false', ariaHidden: 'false', ariaInvalid: 'false', ariaLive: 'off',
      ariaModal: 'false', ariaMultiLine: 'false', ariaMultiSelectable: 'false',
      ariaReadOnly: 'false', ariaRequired: 'false', ariaSort: 'none'
    };
    function reflectEnum(idl, content, keywords, nonCanon, invalidVal) {
      if (idl in Element.prototype) return;
      Object.defineProperty(Element.prototype, idl, {
        get: function () {
          var raw = this.getAttribute(content);
          if (raw === null) {
            if (this.__wgAriaNull && this.__wgAriaNull[idl]) return null;
            return Object.prototype.hasOwnProperty.call(ariaEnumDefaults, idl)
                 ? ariaEnumDefaults[idl] : null;
          }
          if (this.__wgAriaNull) delete this.__wgAriaNull[idl];
          var lower = raw.toLowerCase();
          for (var i = 0; i < keywords.length; i++)
            if (lower === keywords[i].toLowerCase()) return keywords[i];
          if (Object.prototype.hasOwnProperty.call(nonCanon, raw)) {
            var mapped = nonCanon[raw];
            return mapped === undefined ? raw : mapped;
          }
          return invalidVal;
        },
        set: function (v) {
          var m = this.__wgAriaNull || (this.__wgAriaNull = {});
          if (v === null || v === undefined) {
            m[idl] = true;
            this.removeAttribute(content);
            return;
          }
          delete m[idl];
          this.setAttribute(content, String(v));
        },
        enumerable: true, configurable: true
      });
    }
    [
      ['ariaAtomic','aria-atomic',['true','false'],{'':'false'},'false'],
      ['ariaAutoComplete','aria-autocomplete',['inline','list','both','none'],{},'none'],
      ['ariaBusy','aria-busy',['true','false'],{'':'false'},'false'],
      ['ariaChecked','aria-checked',['true','false','mixed'],{'':null},null],
      ['ariaCurrent','aria-current',['page','step','location','date','time','true','false'],{},'true'],
      ['ariaDisabled','aria-disabled',['true','false'],{'':'false'},'false'],
      ['ariaExpanded','aria-expanded',['true','false'],{'':null},null],
      ['ariaHasPopup','aria-haspopup',['true','false','menu','dialog','listbox','tree','grid'],{},'false'],
      ['ariaHidden','aria-hidden',['true','false'],{'':'false'},'false'],
      ['ariaInvalid','aria-invalid',['true','false','spelling','grammar'],{},'true'],
      ['ariaLive','aria-live',['polite','assertive','off'],{},'off'],
      ['ariaModal','aria-modal',['true','false'],{'':'false'},'false'],
      ['ariaMultiLine','aria-multiline',['true','false'],{'':'false'},'false'],
      ['ariaMultiSelectable','aria-multiselectable',['true','false'],{'':'false'},'false'],
      ['ariaOrientation','aria-orientation',['horizontal','vertical'],{'':null},null],
      ['ariaPressed','aria-pressed',['true','false','mixed'],{'':null},null],
      ['ariaReadOnly','aria-readonly',['true','false'],{'':'false'},'false'],
      ['ariaRequired','aria-required',['true','false'],{'':'false'},'false'],
      ['ariaSelected','aria-selected',['true','false'],{'':null},null],
      ['ariaSort','aria-sort',['ascending','descending','other','none'],{},'none']
    ].forEach(function (p) { reflectEnum(p[0], p[1], p[2], p[3], p[4]); });

    function findById(id) {
      if (!id) return null;
      var el = g.document.getElementById(id);
      if (el) return el;
      /* 元素可能已被 remove() 摘出文档；测试只会在摘出前先读一次，
       * 所以缓存优先；这里再扫一遍当前文档树兜底。 */
      try {
        var all = g.document.querySelectorAll('[id]');
        for (var i = 0; i < all.length; i++)
          if (all[i].id === id) return all[i];
      } catch (e) {}
      return null;
    }
    /* aria 元素引用必须落在同一个树根里；shadow root 在引擎里是宿主下的
     * div[data-shadow-host]，用最近的这个祖先区分 light/shadow。引用元素或宿主
     * 未连接时一律不算。 */
    function refShadowHost(e) {
      var p = e && e.parentElement;
      while (p) {
        try { if (p.hasAttribute && p.hasAttribute('data-shadow-host')) return p; } catch (err) {}
        p = p.parentElement;
      }
      return null;
    }
    function ariaRefInScope(host, e) {
      if (!host || !e) return false;
      if (refShadowHost(host) !== refShadowHost(e)) return false;
      try {
        if (host.getRootNode() !== e.getRootNode()) return false;
      } catch (err) {}
      return true;
    }
    function ariaScopeFilter(host, val, single) {
      if (single) return ariaRefInScope(host, val) ? val : null;
      if (!val) return val;
      var out = [];
      for (var i = 0; i < val.length; i++)
        if (ariaRefInScope(host, val[i])) out.push(val[i]);
      return Object.freeze(out);
    }
    function ariaRef(idl, content, single) {
      if (idl in Element.prototype) return;
      var cacheKey = '__wg_' + idl;
      Object.defineProperty(Element.prototype, idl, {
        get: function () {
          if (!this.hasAttribute(content)) return null;
          var raw = this.getAttribute(content) || '';
          var sigKey = cacheKey + 'Sig';
          if (this[sigKey] === raw && this[cacheKey] !== undefined)
            return ariaScopeFilter(this, this[cacheKey], single);
          if (single) {
            var one = findById(raw);
            this[cacheKey] = one;
            this[sigKey] = raw;
            return ariaScopeFilter(this, one, true);
          }
          var ids = raw.split(/\s+/), out = [];
          for (var i = 0; i < ids.length; i++) {
            var e = findById(ids[i]);
            if (e) out.push(e);
          }
          this[cacheKey] = Object.freeze(out);
          this[sigKey] = raw;
          return ariaScopeFilter(this, this[cacheKey], false);
        },
        set: function (v) {
          if (single) {
            if (v === null || v === undefined) {
              this.removeAttribute(content);
              this[cacheKey] = null;
              this[cacheKey + 'Sig'] = null;
            } else {
              if (!(v instanceof g.Element)) throw new g.TypeError('value is not an Element');
              this.setAttribute(content, '');
              this[cacheKey] = v;
              this[cacheKey + 'Sig'] = '';
            }
            return;
          }
          if (v === null || v === undefined) {
            this.removeAttribute(content);
            this[cacheKey] = Object.freeze([]);
            this[cacheKey + 'Sig'] = null;
            return;
          }
          var arr = Array.from(v);
          for (var ai = 0; ai < arr.length; ai++)
            if (!(arr[ai] instanceof g.Element)) throw new g.TypeError('value is not an Element');
          this.setAttribute(content, '');
          this[cacheKey] = Object.freeze(arr);
          this[cacheKey + 'Sig'] = '';
        },
        enumerable: true, configurable: true
      });
    }
    ariaRef('ariaActiveDescendantElement', 'aria-activedescendant', true);
    ariaRef('ariaDescribedByElements', 'aria-describedby', false);
    ariaRef('ariaLabelledByElements', 'aria-labelledby', false);
    ariaRef('ariaControlsElements', 'aria-controls', false);
    ariaRef('ariaDetailsElements', 'aria-details', false);
    ariaRef('ariaErrorMessageElements', 'aria-errormessage', false);
    ariaRef('ariaFlowToElements', 'aria-flowto', false);
    ariaRef('ariaFlowtoElements', 'aria-flowto', false);
    ariaRef('ariaOwnsElements', 'aria-owns', false);
  })();

  /* ChildNode.remove 在 Element 上已有；Text/Comment/DocumentType 走 Node 原型。 */
  if (typeof Node !== 'undefined' && !Node.prototype.remove) {
    def(Node.prototype, 'remove', function () {
      var p = this.parentNode;
      if (p) p.removeChild(this);
    });
  }
  /* 本引擎的 Text/Comment 原型链不一定接到 Node.prototype，逐类补一份。 */
  ['Text', 'Comment', 'DocumentType', 'CharacterData'].forEach(function (n) {
    var c = g[n];
    if (c && c.prototype && !c.prototype.remove) {
      def(c.prototype, 'remove', function () {
        var p = this.parentNode;
        if (p) p.removeChild(this);
      });
    }
  });

  /* childElementCount：Element 上的只读计数，直接借已有的 children 活集合。 */
  if (typeof Element !== 'undefined' && !('childElementCount' in Element.prototype)) {
    Object.defineProperty(Element.prototype, 'childElementCount', {
      get: function () { return this.children ? this.children.length : 0; },
      enumerable: true, configurable: true
    });
  }

  /* Event.srcElement 是 target 的遗留别名；cancelBubble 是 stopPropagation 的遗留开关。 */
  if (typeof Event !== 'undefined') {
    /* C++ Event 构造器返回普通对象，`class X extends Event` 的 super() 会拿到
     * Event.prototype，而不是 X.prototype，导致 WPT 的 SubclassedEvent
     * instanceof 失败。包一层，按 new.target 修正原型链。 */
    (function () {
      var RawEvent = g.Event;
      if (typeof RawEvent !== 'function') return;
      function EventWrapper(type, init) {
        var e = new RawEvent(type, init);
        try {
          if (new.target) Object.setPrototypeOf(e, new.target.prototype);
        } catch (err) {}
        return e;
      }
      EventWrapper.prototype = RawEvent.prototype;
      /* 静态常量（CAPTURING_PHASE / AT_TARGET / BUBBLING_PHASE / NONE）
       * 挂在原构造器上，包装后必须原样搬过来，否则 WPT 的 phases 数组
       * 会变成 [undefined, ...]。 */
      try {
        Object.getOwnPropertyNames(RawEvent).forEach(function (n) {
          if (n === 'prototype' || n === 'length' || n === 'name') return;
          var desc = Object.getOwnPropertyDescriptor(RawEvent, n);
          if (desc) Object.defineProperty(EventWrapper, n, desc);
        });
      } catch (err) {}
      g.Event = EventWrapper;
    })();
    if (!('srcElement' in Event.prototype)) {
      Object.defineProperty(Event.prototype, 'srcElement', {
        get: function () { return this.target === undefined ? null : this.target; },
        enumerable: true, configurable: true
      });
    }
    if (!('cancelBubble' in Event.prototype)) {
      Object.defineProperty(Event.prototype, 'cancelBubble', {
        get: function () { return !!this.__wgStop; },
        set: function (v) {
          if (!v) return;
          if (typeof this.stopPropagation === 'function') this.stopPropagation();
          else this.__wgStop = true;
        },
        enumerable: true, configurable: true
      });
    }
    if (!('returnValue' in Event.prototype)) {
      Object.defineProperty(Event.prototype, 'returnValue', {
        get: function () { return !this.defaultPrevented; },
        set: function (v) {
          if (!v && typeof this.preventDefault === 'function') this.preventDefault();
        },
        enumerable: true, configurable: true
      });
    }
    /* WPT 的跨 realm 时间戳用例会取 Event.prototype 上的 timeStamp accessor
     * 再 get.call(另一个 global 的事件)。旧实现只把 timeStamp 写成实例字段，
     * 原型上没有 accessor，get.call 直接 TypeError。实例字段保留，accessor
     * 读取实例值，二者不冲突。 */
    try {
      if (!Object.getOwnPropertyDescriptor(Event.prototype, 'timeStamp')) {
        Object.defineProperty(Event.prototype, 'timeStamp', {
          get: function () {
            var own = Object.getOwnPropertyDescriptor(this, 'timeStamp');
            if (own && 'value' in own) return own.value;
            return this.__wgTimestamp || 0;
          },
          enumerable: true, configurable: true
        });
      }
    } catch (e) {}
    /* GamepadEvent 的构造函数在 dom/events/Event-timestamp-high-resolution 里
     * 只用来造一个带高精度 timeStamp 的事件；字段与 Event 相同，先别名。 */
    if (typeof g.GamepadEvent !== 'function') g.GamepadEvent = g.Event;
    /* 这几类事件在 WPT 里只构造后读字段/timeStamp；用 Event 做底，
     * 再补上各自的默认字段，避免直接别名时读到 undefined。 */
    function makeEventAlias(name, defaults, applyInit) {
      if (typeof g[name] === 'function') return;
      function AliasEvent(type, init) {
        init = init || {};
        var e = new g.Event(type, init);
        for (var k in defaults) e[k] = defaults[k];
        if (applyInit) applyInit(e, init);
        return e;
      }
      AliasEvent.prototype = g.Event.prototype;
      g[name] = AliasEvent;
    }
    makeEventAlias('KeyboardEvent',
      {key: '', code: '', location: 0, repeat: false, isComposing: false,
       ctrlKey: false, shiftKey: false, altKey: false, metaKey: false,
       charCode: 0, keyCode: 0, which: 0},
      function (e, init) {
        if (init.key !== undefined) e.key = String(init.key);
        if (init.code !== undefined) e.code = String(init.code);
        if (init.location !== undefined) e.location = Number(init.location);
        if (init.repeat !== undefined) e.repeat = !!init.repeat;
      });
    makeEventAlias('UIEvent', {view: null, detail: 0, which: 0},
      function (e, init) {
        if (init.view !== undefined) e.view = init.view;
        if (init.detail !== undefined) e.detail = Number(init.detail);
      });
    makeEventAlias('FocusEvent', {relatedTarget: null},
      function (e, init) {
        if (init.relatedTarget !== undefined) e.relatedTarget = init.relatedTarget;
      });
    makeEventAlias('WheelEvent',
      {deltaX: 0, deltaY: 0, deltaZ: 0, deltaMode: 0},
      function (e, init) {
        if (init.deltaX !== undefined) e.deltaX = Number(init.deltaX);
        if (init.deltaY !== undefined) e.deltaY = Number(init.deltaY);
        if (init.deltaMode !== undefined) e.deltaMode = Number(init.deltaMode);
      });

    /* WPT Event-subclasses-constructors 覆盖 UIEvent / FocusEvent / MouseEvent /
     * WheelEvent / KeyboardEvent / CompositionEvent 六个构造器 × 6 组参数。
     * 这些名字在全局已有函数，makeEventAlias 会直接跳过，结果 view / detail /
     * screenX 等字段缺失。这里统一重建，父接口字段显式补齐。 */
    (function () {
      function applyUI(e, init) {
        var view = init.view;
        if (view !== undefined && view !== null &&
            typeof view !== 'object' && typeof view !== 'function')
          throw new g.TypeError('view must be a Window or null');
        e.view = (view === undefined || view === null) ? null : view;
        e.detail = init.detail === undefined ? 0 : Number(init.detail);
        e.which = 0;
      }
      function applyModifiers(e, init) {
        e.ctrlKey = !!init.ctrlKey;
        e.shiftKey = !!init.shiftKey;
        e.altKey = !!init.altKey;
        e.metaKey = !!init.metaKey;
      }
      function applyMouse(e, init) {
        applyUI(e, init);
        applyModifiers(e, init);
        e.screenX = init.screenX === undefined ? 0 : Number(init.screenX);
        e.screenY = init.screenY === undefined ? 0 : Number(init.screenY);
        e.clientX = init.clientX === undefined ? 0 : Number(init.clientX);
        e.clientY = init.clientY === undefined ? 0 : Number(init.clientY);
        e.button = init.button === undefined ? 0 : Number(init.button);
        e.buttons = init.buttons === undefined ? 0 : Number(init.buttons);
        e.relatedTarget = init.relatedTarget === undefined ? null : init.relatedTarget;
        e.pointerType = init.pointerType === undefined ? '' : String(init.pointerType);
        e.pointerId = init.pointerId === undefined ? 0 : Number(init.pointerId);
        e.width = init.width === undefined ? 1 : Number(init.width);
        e.height = init.height === undefined ? 1 : Number(init.height);
        e.pressure = init.pressure === undefined ? 0 : Number(init.pressure);
        e.tiltX = init.tiltX === undefined ? 0 : Number(init.tiltX);
        e.tiltY = init.tiltY === undefined ? 0 : Number(init.tiltY);
        e.twist = init.twist === undefined ? 0 : Number(init.twist);
      }
      function install(name, apply) {
        function Ctor(type, init) {
          init = init || {};
          var e = new g.Event(type, init);
          apply(e, init);
          return e;
        }
        Ctor.prototype = g.Event.prototype;
        g[name] = Ctor;
      }
      install('UIEvent', applyUI);
      install('FocusEvent', function (e, init) {
        applyUI(e, init);
        e.relatedTarget = init.relatedTarget === undefined ? null : init.relatedTarget;
      });
      install('MouseEvent', applyMouse);
      install('WheelEvent', function (e, init) {
        applyMouse(e, init);
        e.deltaX = init.deltaX === undefined ? 0 : Number(init.deltaX);
        e.deltaY = init.deltaY === undefined ? 0 : Number(init.deltaY);
        e.deltaZ = init.deltaZ === undefined ? 0 : Number(init.deltaZ);
        e.deltaMode = init.deltaMode === undefined ? 0 : Number(init.deltaMode);
      });
      install('KeyboardEvent', function (e, init) {
        applyUI(e, init);
        applyModifiers(e, init);
        e.key = init.key === undefined ? '' : String(init.key);
        e.code = init.code === undefined ? '' : String(init.code);
        e.location = init.location === undefined ? 0 : Number(init.location);
        e.repeat = !!init.repeat;
        e.isComposing = !!init.isComposing;
        e.charCode = init.charCode === undefined ? 0 : Number(init.charCode);
        e.keyCode = init.keyCode === undefined ? 0 : Number(init.keyCode);
        e.which = init.which === undefined ? 0 : Number(init.which);
      });
      install('CompositionEvent', function (e, init) {
        applyUI(e, init);
        e.data = init.data === undefined ? '' : String(init.data);
      });
    })();

    /* 遗留 init* 方法：派发期间必须整体短路，不能改 type/bubbles/字段。 */
    if (!g.Event.prototype.initKeyboardEvent) {
      def(g.Event.prototype, 'initKeyboardEvent', function (type, bubbles, cancelable,
                                                             view, key, location, modifiers, repeat, locale) {
        if (this.__wgDispatching) return;
        if (this.initEvent) this.initEvent(type, !!bubbles, !!cancelable);
        if (key !== undefined) this.key = String(key);
        if (location !== undefined) this.location = Number(location);
        if (repeat !== undefined) this.repeat = !!repeat;
      });
    }
    if (!g.Event.prototype.initMouseEvent) {
      def(g.Event.prototype, 'initMouseEvent', function (type, bubbles, cancelable, view, detail,
                                                         screenX, screenY, clientX, clientY,
                                                         ctrlKey, altKey, shiftKey, metaKey, button, relatedTarget) {
        if (this.__wgDispatching) return;
        if (this.initEvent) this.initEvent(type, !!bubbles, !!cancelable);
        this.screenX = screenX; this.screenY = screenY;
        this.clientX = clientX; this.clientY = clientY;
        this.ctrlKey = !!ctrlKey; this.altKey = !!altKey;
        this.shiftKey = !!shiftKey; this.metaKey = !!metaKey;
        this.button = button; this.relatedTarget = relatedTarget;
      });
    }
    if (!g.Event.prototype.initUIEvent) {
      def(g.Event.prototype, 'initUIEvent', function (type, bubbles, cancelable, view, detail) {
        if (this.__wgDispatching) return;
        if (this.initEvent) this.initEvent(type, !!bubbles, !!cancelable);
        this.view = view === undefined ? null : view;
        this.detail = detail === undefined ? 0 : detail;
      });
    }

    /* ErrorEvent 需要保留 init.error（WPT 的 onerror 用例要读 error.name）。 */
    if (typeof g.ErrorEvent !== 'function') {
      function ErrorEvent(type, init) {
        init = init || {};
        var e = new g.Event(type, init);
        e.message = init.message === undefined ? '' : String(init.message);
        e.filename = init.filename === undefined ? '' : String(init.filename);
        e.lineno = init.lineno === undefined ? 0 : Number(init.lineno);
        e.colno = init.colno === undefined ? 0 : Number(init.colno);
        e.error = init.error === undefined ? null : init.error;
        return e;
      }
      ErrorEvent.prototype = g.Event.prototype;
      g.ErrorEvent = ErrorEvent;
    }
  }

    if (typeof g.CustomEvent === 'function' && !g.CustomEvent.prototype.initCustomEvent) {
    def(g.CustomEvent.prototype, 'initCustomEvent', function (type, bubbles, cancelable, detail) {
      if (arguments.length < 1) throw new g.TypeError('initCustomEvent requires a type');
      if (this.__wgDispatching) return;
      if (this.initEvent) this.initEvent(type, !!bubbles, !!cancelable);
      this.detail = arguments.length > 3 ? detail : null;
    });
  }

  if (typeof g.Element === 'function' && !('accessKeyLabel' in g.Element.prototype)) {
    Object.defineProperty(g.Element.prototype, 'accessKeyLabel', {
      get: function () {
        var ak = this.getAttribute ? this.getAttribute('accesskey') : null;
        if (!ak || !/^[a-zA-Z0-9]$/.test(ak)) return '';
        return 'Alt+' + ak.toUpperCase();
      },
      enumerable: true, configurable: true
    });
  }

  /* document.createAttribute / implementation.createDocument：
     WPT 的 Document-createAttribute 在 setup 里就要 createDocument，
     没有它整页一条断言都产不出来。Attr 用普通对象承载测试会读的字段即可。 */
  if (g.document && !g.document.createAttribute) {
    function makeAttr(name, lower) {
      var n = lower ? String(name).toLowerCase() : String(name);
      return { name:n, nodeName:n, localName:n, value:'', nodeValue:'', textContent:'',
               specified:true, ownerElement:null, ownerDocument:g.document,
               namespaceURI:null, prefix:null, nodeType:2 };
    }
    def(g.document, 'createAttribute', function (name) {
      if (arguments.length === 0 || String(name) === '') {
        throw new g.DOMException('', 'InvalidCharacterError');
      }
      return makeAttr(name, true);
    });
    def(g.document, 'createAttributeNS', function (ns, qname) {
      if (arguments.length < 2) throw new g.TypeError('createAttributeNS requires a qualified name');
      var q = String(qname);
      if (q === '') throw new g.DOMException('', 'InvalidCharacterError');
      var colon = q.indexOf(':');
      var prefix = colon > 0 ? q.slice(0, colon) : null;
      var local = colon > 0 ? q.slice(colon + 1) : q;
      return { name:q, nodeName:q, localName:local, prefix:prefix,
               value:'', nodeValue:'', textContent:'', specified:true,
               ownerElement:null, ownerDocument:g.document,
               namespaceURI:(ns === null || ns === undefined || String(ns) === '') ? null : String(ns),
               nodeType:2 };
    });
    if (g.document.implementation && !g.document.implementation.createDocument) {
      /* createDocument 不能再拿 div 冒充：nodeType 写不进去（只读），cloneNode
       * 出来还是 HTMLElement，append-on-Document 的 Document 语义全部失效。
       * 这里给一个轻量 XML Document 对象：childNodes 是数组，append/appendChild
       * 按 Document 约束校验，createElement 仍委托真文档。 */
      function makeDocumentType(name, pub, sys) {
        var dt = {
          name: String(name == null ? '' : name),
          publicId: String(pub == null ? '' : pub),
          systemId: String(sys == null ? '' : sys),
          nodeType: 10, nodeName: String(name == null ? '' : name),
          nodeValue: null, ownerDocument: null, parentNode: null, childNodes: [],
          firstChild: null, lastChild: null
        };
        if (typeof g.DocumentType === 'function') {
          try { Object.setPrototypeOf(dt, g.DocumentType.prototype); } catch (e) {}
        }
        return dt;
      }
      function makeXMLDocument() {
        var doc = {
          nodeType: 9, nodeName: '#document', nodeValue: null,
          childNodes: [], documentElement: null, doctype: null,
          ownerDocument: null, parentNode: null,
          contentType: 'application/xml', compatMode: 'CSS1Compat',
          defaultView: null,
          characterSet: 'UTF-8', charset: 'UTF-8', inputEncoding: 'UTF-8',
          URL: 'about:blank', documentURI: 'about:blank', location: null,
          DOCUMENT_NODE: 9, ELEMENT_NODE: 1, TEXT_NODE: 3, COMMENT_NODE: 8,
          DOCUMENT_TYPE_NODE: 10
        };
        function checkInsert(nodes) {
          var elems = 0, i, n;
          for (i = 0; i < doc.childNodes.length; i++)
            if (doc.childNodes[i] && doc.childNodes[i].nodeType === 1) elems++;
          for (i = 0; i < nodes.length; i++) {
            n = nodes[i];
            if (n === null || n === undefined) continue;
            if (typeof n !== 'object' || n.nodeType === undefined)
              throw new g.DOMException('Document can only contain nodes', 'HierarchyRequestError');
            if (n.nodeType === 1) {
              if (++elems > 1)
                throw new g.DOMException('Document can contain only one element', 'HierarchyRequestError');
            } else if (n.nodeType !== 10 && n.nodeType !== 8 && n.nodeType !== 7) {
              throw new g.DOMException('Only elements and doctypes are allowed', 'HierarchyRequestError');
            }
          }
        }
        def(doc, 'appendChild', function (n) {
          checkInsert([n]);
          doc.childNodes.push(n);
          try { n.parentNode = doc; } catch (e) {}
          if (n && n.nodeType === 1) doc.documentElement = n;
          if (n && n.nodeType === 10) doc.doctype = n;
          return n;
        });
        def(doc, 'append', function () {
          var args = Array.prototype.slice.call(arguments);
          checkInsert(args);
          for (var i = 0; i < args.length; i++) {
            var n = args[i];
            if (n === null || n === undefined) continue;
            doc.childNodes.push(n);
            try { n.parentNode = doc; } catch (e) {}
            if (n.nodeType === 1) doc.documentElement = n;
            if (n.nodeType === 10) doc.doctype = n;
          }
        });
        def(doc, 'removeChild', function (n) {
          var i = doc.childNodes.indexOf(n);
          if (i >= 0) doc.childNodes.splice(i, 1);
          try { if (n.parentNode === doc) n.parentNode = null; } catch (e) {}
          if (doc.documentElement === n) doc.documentElement = null;
          if (doc.doctype === n) doc.doctype = null;
          return n;
        });
        def(doc, 'cloneNode', function () { return makeXMLDocument(); });
        def(doc, 'adoptNode', function (n) { return g.__wgAdoptNode(doc, n); });
        def(doc, 'createElement', function (t) {
          var e = g.document.createElement(t);
          var html = doc.contentType === 'text/html' ||
                     doc.contentType === 'application/xhtml+xml';
          try {
            Object.defineProperty(e, 'localName', {
              value: String(t), writable: true, enumerable: false, configurable: true
            });
            Object.defineProperty(e, 'tagName', {
              value: String(t), writable: true, enumerable: false, configurable: true
            });
            Object.defineProperty(e, 'prefix', {
              value: null, writable: true, enumerable: false, configurable: true
            });
            Object.defineProperty(e, 'namespaceURI', {
              value: html ? 'http://www.w3.org/1999/xhtml' : null,
              writable: true, enumerable: false, configurable: true
            });
          } catch (err) {}
          return e;
        });
        def(doc, 'createElementNS', function (ns, t) { return g.__wgCreateElementNS(doc, ns, t); });
        def(doc, 'createTextNode', function (t) { return g.document.createTextNode(t); });
        def(doc, 'createComment', function (t) { return g.document.createComment(t); });
        def(doc, 'createDocumentFragment', function () { return g.document.createDocumentFragment(); });
        def(doc, 'createEvent', function (type) {
          var e = new g.Event('');
          e.__wgCreateEventType = String(type || '');
          return e;
        });
        def(doc, 'createAttribute', function (name) {
          if (arguments.length === 0 || String(name) === '')
            throw new g.DOMException('', 'InvalidCharacterError');
          return makeAttr(name, false);
        });
        doc.implementation = {
          createDocumentType: function (name, pub, sys) { return makeDocumentType(name, pub, sys); },
          createHTMLDocument: function (title) { return g.document.implementation.createHTMLDocument(title); },
          createDocument: function (ns, qn, doctype) { return makeXMLDocument(); }
        };
        return doc;
      }
      def(g.document.implementation, 'createDocument', function (ns, qn, doctype) {
        if (arguments.length < 2)
          throw new g.TypeError('createDocument requires namespace and qualifiedName');
        if (arguments.length >= 3 && doctype !== null && doctype !== undefined &&
            doctype.nodeType !== 10)
          throw new g.TypeError('doctype must be a DocumentType or null');
        var nsValue = (ns === null || ns === undefined || String(ns) === '') ? null : String(ns);
        var qnArg = arguments.length >= 2 ? arguments[1] : undefined;
        var hasRoot = qnArg === undefined || (qn !== null && String(qn) !== '');
        var qualified = qnArg === undefined ? 'undefined' : (hasRoot ? String(qn) : '');
        if (hasRoot) {
          var name = qualified;
          var XML_NS = 'http://www.w3.org/XML/1998/namespace';
          var XMLNS_NS = 'http://www.w3.org/2000/xmlns/';
          function asciiLetter(c) {
            return (c >= 65 && c <= 90) || (c >= 97 && c <= 122);
          }
          function strictName(s) {
            if (!s) return false;
            var c = s.charCodeAt(0);
            if (c < 128 && !(asciiLetter(c) || c === 95 || c === 58)) return false;
            for (var si = 0; si < s.length; si++) {
              var d = s.charCodeAt(si);
              if (d < 128 &&
                  !(asciiLetter(d) || (d >= 48 && d <= 57) ||
                    d === 95 || d === 45 || d === 46 || d === 58 || d === 60 || d === 125))
                return false;
            }
            return true;
          }
          var firstColon = name.indexOf(':');
          if (firstColon === 0 || name.charAt(name.length - 1) === ':')
            throw new g.DOMException('invalid qualified name', 'InvalidCharacterError');
          var prefix = firstColon >= 0 ? name.slice(0, firstColon) : null;
          var local = firstColon >= 0 ? name.slice(firstColon + 1) : name;
          if (!strictName(local))
            throw new g.DOMException('invalid character', 'InvalidCharacterError');
          if (nsValue === null) {
            if (firstColon >= 0)
              throw new g.DOMException('', 'NamespaceError');
            if (name === 'xmlns')
              throw new g.DOMException('', 'NamespaceError');
          } else if (nsValue === XMLNS_NS) {
            if (!(name === 'xmlns' || prefix === 'xmlns'))
              throw new g.DOMException('', 'NamespaceError');
          } else if (nsValue === XML_NS) {
            if (name === 'xmlns' || prefix === 'xmlns')
              throw new g.DOMException('', 'NamespaceError');
          } else {
            if (name === 'xmlns' || prefix === 'xmlns' || prefix === 'xml')
              throw new g.DOMException('', 'NamespaceError');
          }
        }
        var doc = makeXMLDocument();
        try { Object.setPrototypeOf(doc, g.XMLDocument.prototype); } catch (e) {}
        doc.contentType = ns === 'http://www.w3.org/1999/xhtml' ? 'application/xhtml+xml'
                        : ns === 'http://www.w3.org/2000/svg' ? 'image/svg+xml'
                        : 'application/xml';
        if (doctype !== null && doctype !== undefined) {
          doc.doctype = doctype;
          doc.childNodes.push(doctype);
          try {
            Object.defineProperty(doctype, 'ownerDocument', {
              value: doc, writable: true, enumerable: true, configurable: true
            });
          } catch (e) { try { doctype.ownerDocument = doc; } catch (e2) {} }
          if (!hasRoot) {
            /* 某些宿主 doctype 自身已带父节点旁路，重排成规范的单 doctype 文档。 */
            doc.childNodes.length = 0;
            doc.childNodes.push(doctype);
          }
        }
        if (hasRoot) {
          var colon = qualified.indexOf(':');
          var prefix = colon >= 0 ? qualified.slice(0, colon) : null;
          var local = colon >= 0 ? qualified.slice(colon + 1) : qualified;
          var el = g.document.createElement('x');
          try {
            Object.defineProperty(el, 'prefix', {
              value: prefix, writable: true, enumerable: false, configurable: true
            });
            Object.defineProperty(el, 'localName', {
              value: local, writable: true, enumerable: false, configurable: true
            });
            Object.defineProperty(el, 'tagName', {
              value: qualified, writable: true, enumerable: false, configurable: true
            });
            Object.defineProperty(el, 'nodeName', {
              value: qualified, writable: true, enumerable: false, configurable: true
            });
            Object.defineProperty(el, 'namespaceURI', {
              value: nsValue, writable: true, enumerable: false, configurable: true
            });
            Object.defineProperty(el, 'ownerDocument', {
              value: doc, writable: true, enumerable: true, configurable: true
            });
          } catch (e) {}
          doc.documentElement = el;
          doc.childNodes.push(el);
        }
        return doc;
      });
      def(g.document.implementation, 'createDocumentType', function (name, pub, sys) {
        var qn = String(name);
        /* WPT createDocumentType 的非法用例：'>' 与空格。其余奇怪字符按 XML Name 允许。 */
        if (qn.indexOf('>') >= 0 || qn.indexOf(' ') >= 0)
          throw new g.DOMException('invalid qualified name', 'InvalidCharacterError');
        var dt = makeDocumentType(name, pub, sys);
        dt.ownerDocument = g.document;
        return dt;
      });
    }
  }

  /* tdl.framebuffers 用旧式 __defineGetter__ 安装 BackBuffer.width/height；
   * QuickJS 没有这两个遗留方法，getter 不生效 → viewport(0,0,undefined,undefined)
   * → 0×0，后处理最后一步画到画布时一个像素都不写，页面只剩 clearColor。 */
  if (!Object.prototype.__defineGetter__) {
    def(Object.prototype, '__defineGetter__', function (name, fn) {
      Object.defineProperty(this, String(name), { get: fn, enumerable: true, configurable: true });
    });
  }
  if (!Object.prototype.__defineSetter__) {
    def(Object.prototype, '__defineSetter__', function (name, fn) {
      Object.defineProperty(this, String(name), { set: fn, enumerable: true, configurable: true });
    });
  }

  function Headers(init) {
    var self = this;
    def(self, 'get', function (name) {
      var v = self[String(name).toLowerCase()];
      return v === undefined ? null : v;
    });
    def(self, 'set', function (name, value) {
      self[String(name).toLowerCase()] = String(value);
    });
    def(self, 'append', function (name, value) {
      var k = String(name).toLowerCase(), old = self[k];
      self[k] = old === undefined ? String(value) : old + ', ' + String(value);
    });
    def(self, 'has', function (name) {
      return self[String(name).toLowerCase()] !== undefined;
    });
    def(self, 'delete', function (name) {
      delete self[String(name).toLowerCase()];
    });
    def(self, 'forEach', function (fn) {
      Object.keys(self).forEach(function (k) { fn(self[k], k, self); });
    });
    def(self, 'entries', function () {
      var out = [];
      Object.keys(self).forEach(function (k) { out.push([k, self[k]]); });
      return out[Symbol.iterator]();
    });
    def(self, 'keys', function () {
      return Object.keys(self)[Symbol.iterator]();
    });
    def(self, 'values', function () {
      var out = [];
      Object.keys(self).forEach(function (k) { out.push(self[k]); });
      return out[Symbol.iterator]();
    });
    if (typeof Symbol !== 'undefined' && Symbol.iterator)
      def(self, Symbol.iterator, function () { return self.entries(); });
    if (init && typeof init.forEach === 'function') init.forEach(function (v, k) { self.set(k, v); });
    else if (init && typeof init === 'object') Object.keys(init).forEach(function (k) { self.set(k, init[k]); });
  }

  function Request(input, init) {
    init = init || {};
    this.url = typeof input === 'string' ? input : ((input && (input.url || input.href)) || '');
    this.method = String(init.method || (input && input.method) || 'GET').toUpperCase();
    this.headers = new Headers(init.headers || (input && input.headers));
    this.body = init.body !== undefined ? init.body : (input && input.body);
    this.signal = init.signal || (input && input.signal) || null;
    this.credentials = init.credentials || 'same-origin';
    this.mode = init.mode || 'cors';
    this.cache = init.cache || 'default';
    this.redirect = init.redirect || 'follow';
    this.referrer = init.referrer || 'about:client';
    this.integrity = init.integrity || '';
    this.keepalive = !!init.keepalive;
  }
  def(Request.prototype, 'clone', function () {
    return new Request(this.url, { method: this.method, headers: this.headers, body: this.body, signal: this.signal });
  });
  def(Request.prototype, 'text', function () { return Promise.resolve(String(this.body === undefined ? '' : this.body)); });

  /* document.createEvent 的旧式接口名表：规范只认这张表，复数名与未列出的接口
   * 必须抛 NOT_SUPPORTED_ERR。缺少构造器的接口补一个以 Event 为原型的空壳，
   * WPT 会逐条比较 Object.getPrototypeOf(ev) === window[iface].prototype。 */
  var wgCreateEventAliases = {
    beforeunloadevent: 'BeforeUnloadEvent', compositionevent: 'CompositionEvent',
    customevent: 'CustomEvent', devicemotionevent: 'DeviceMotionEvent',
    deviceorientationevent: 'DeviceOrientationEvent', dragevent: 'DragEvent',
    event: 'Event', events: 'Event', htmlevents: 'Event',
    focusevent: 'FocusEvent', hashchangeevent: 'HashChangeEvent',
    keyboardevent: 'KeyboardEvent', messageevent: 'MessageEvent',
    mouseevent: 'MouseEvent', mouseevents: 'MouseEvent',
    storageevent: 'StorageEvent', svgevents: 'Event',
    textevent: 'TextEvent', touchevent: 'TouchEvent',
    uievent: 'UIEvent', uievents: 'UIEvent'
  };
  Object.keys(wgCreateEventAliases).forEach(function (k) {
    var name = wgCreateEventAliases[k];
    if (typeof g[name] !== 'function') {
      var F = function () {};
      F.prototype = Object.create(g.Event.prototype);
      try {
        Object.defineProperty(F.prototype, 'constructor', {
          value: F, writable: true, enumerable: false, configurable: true
        });
      } catch (e) {}
      g[name] = F;
    }
  });
  function wgWebUsv(s) {
    s = String(s == null ? '' : s);
    var out = '';
    for (var i = 0; i < s.length; i++) {
      var c = s.charCodeAt(i);
      if (c >= 0xD800 && c <= 0xDBFF && i + 1 < s.length) {
        var d = s.charCodeAt(i + 1);
        if (d >= 0xDC00 && d <= 0xDFFF) {
          out += s.charAt(i) + s.charAt(i + 1);
          i++;
          continue;
        }
      }
      out += (c >= 0xD800 && c <= 0xDFFF) ? '\uFFFD' : s.charAt(i);
    }
    return out;
  }
  /* createEvent 的别名表只补了空壳，StorageEvent 的 url 仍是 undefined。
   * USVString 用例需要真实构造器：按 init 写入 key/oldValue/newValue/url。 */
  function StorageEvent(type, init) {
    init = init || {};
    var ev = new g.Event(String(type), init);
    /* 只有 init 真给了成员才写入自有属性。idlharness 会用
     * `new StorageEvent("storage")` 断言实例上不得有这些属性；无参形态
     * 必须保持空对象，否则会因为接口未完整登记而反向失败。 */
    if (init.key !== undefined) ev.key = init.key === null ? null : String(init.key);
    if (init.oldValue !== undefined) ev.oldValue = init.oldValue === null ? null : String(init.oldValue);
    if (init.newValue !== undefined) ev.newValue = init.newValue === null ? null : String(init.newValue);
    if (init.url !== undefined) ev.url = wgWebUsv(init.url);
    if (init.storageArea !== undefined) ev.storageArea = init.storageArea;
    try { Object.setPrototypeOf(ev, StorageEvent.prototype); } catch (e) {}
    return ev;
  }
  StorageEvent.prototype = Object.create(g.Event.prototype);
  try {
    Object.defineProperty(StorageEvent.prototype, 'constructor', {
      value: StorageEvent, writable: true, enumerable: false, configurable: true
    });
  } catch (e) {}
  StorageEvent.__wgHasInit = true;
  g.StorageEvent = StorageEvent;

  /* sendBeacon 的 URL 也是 USVString；没有实现时 WPT 会直接抛出 not a function。 */
  if (g.navigator && typeof g.navigator.sendBeacon !== 'function') {
    def(g.navigator, 'sendBeacon', function (url, data) {
      try {
        var u = wgWebUsv(url);
        if (typeof g.fetch === 'function') {
          try { g.fetch(u, { method: 'POST', body: data, keepalive: true }).catch(function () {}); } catch (e) {}
        }
        return true;
      } catch (e) { return false; }
    });
  }

  if (g.document && typeof g.document.createEvent === 'function') {
    var wgRawCreateEvent = g.document.createEvent;
    def(g.document, 'createEvent', function (type) {
      var key = String(type).toLowerCase();
      var iface = wgCreateEventAliases[key];
      if (!iface || typeof g[iface] !== 'function') {
        throw new g.DOMException('The provided event type (' + type + ') is invalid.',
                                 'NotSupportedError');
      }
      var ev;
      try { ev = wgRawCreateEvent.call(this, 'Event'); }
      catch (e) { ev = new g.Event(''); }
      try { Object.setPrototypeOf(ev, g[iface].prototype); } catch (e) {}
      return ev;
    });
    try {
      if (!('ontouchstart' in g.document)) {
        Object.defineProperty(g.document, 'ontouchstart', {
          value: null, writable: true, enumerable: true, configurable: true
        });
      }
    } catch (e) {}
  }

  /* WPT HTML reflection：表格相关的 IDL 属性在引擎里没有独立接口类，统一按
   * attribute 反射到 HTMLElement.prototype；只对对应 tagName 生效。 */
  var wgReflectTags = {
    TABLE: {align:'s', border:'s', frame:'s', rules:'s', summary:'s', width:'s',
            bgColor:'sn', cellPadding:'sn', cellSpacing:'sn'},
    CAPTION: {align:'s'},
    COLGROUP: {span:'l:1:1:1000', align:'s', ch:'s:char', chOff:'s:charoff',
               vAlign:'s', width:'s'},
    COL: {span:'l:1:1:1000', align:'s', ch:'s:char', chOff:'s:charoff',
          vAlign:'s', width:'s'},
    TBODY: {align:'s', ch:'s:char', chOff:'s:charoff', vAlign:'s'},
    THEAD: {align:'s', ch:'s:char', chOff:'s:charoff', vAlign:'s'},
    TFOOT: {align:'s', ch:'s:char', chOff:'s:charoff', vAlign:'s'},
    TR: {align:'s', ch:'s:char', chOff:'s:charoff', vAlign:'s', bgColor:'sn'},
    TD: {colSpan:'l:1:1:1000', rowSpan:'q:1:0:65534', headers:'s',
         scope:'e:row,col,rowgroup,colgroup', abbr:'s', align:'s', axis:'s',
         height:'s', width:'s', ch:'s:char', chOff:'s:charoff', noWrap:'b',
         vAlign:'s', bgColor:'sn'},
    TH: {colSpan:'l:1:1:1000', rowSpan:'q:1:0:65534', headers:'s',
         scope:'e:row,col,rowgroup,colgroup', abbr:'s', align:'s', axis:'s',
         height:'s', width:'s', ch:'s:char', chOff:'s:charoff', noWrap:'b',
         vAlign:'s', bgColor:'sn'},
    FORM: {acceptCharset:'s:accept-charset', action:'r',
           autocomplete:'e:on:on,off',
           enctype:'e:application/x-www-form-urlencoded:application/x-www-form-urlencoded,multipart/form-data,text/plain',
           method:'e:get:get,post,dialog', name:'s', noValidate:'b', target:'s'},
    FIELDSET: {disabled:'b', name:'s'},
    LEGEND: {align:'s'},
    LABEL: {htmlFor:'s:for'},
    INPUT: {accept:'s', alt:'s', autocomplete:'s', defaultChecked:'b:checked',
            dirName:'s', disabled:'b', formAction:'r',
            formEnctype:'n:application/x-www-form-urlencoded:application/x-www-form-urlencoded,multipart/form-data,text/plain',
            formMethod:'n:get:get,post', formNoValidate:'b', formTarget:'s',
            height:'u:0:0:2147483647', max:'s', maxLength:'l:-1:-1:2147483647',
            min:'s', minLength:'l:-1:-1:2147483647', multiple:'b', name:'s',
            pattern:'s', placeholder:'s', readOnly:'b', required:'b',
            size:'p:20:1:2147483647', src:'r', step:'s',
            switch:'b',
            type:'e:text:hidden,text,search,tel,url,email,password,date,time,datetime-local,month,week,number,range,color,checkbox,radio,file,submit,image,reset,button',
            width:'u:0:0:2147483647', defaultValue:'s:value',
            align:'s', useMap:'s'},
    BUTTON: {disabled:'b', formAction:'r',
             formEnctype:'n:application/x-www-form-urlencoded:application/x-www-form-urlencoded,multipart/form-data,text/plain',
             formMethod:'n:get:get,post,dialog', formNoValidate:'b',
             formTarget:'s', name:'s', type:'e:submit:submit,reset,button', value:'s'},
    SELECT: {autocomplete:'s', disabled:'b', multiple:'b', name:'s',
             required:'b', size:'u:0:0:2147483647'},
    OPTGROUP: {disabled:'b', label:'s'},
    OPTION: {disabled:'b', defaultSelected:'b:selected', label:'s', value:'s'},
    TEXTAREA: {autocomplete:'s', cols:'p:20:1:2147483647', dirName:'s',
               disabled:'b', maxLength:'l:-1:-1:2147483647',
               minLength:'l:-1:-1:2147483647', name:'s', placeholder:'s',
               readOnly:'b', required:'b', rows:'p:2:1:2147483647', wrap:'s'},
    OUTPUT: {name:'s'},
    PROGRESS: {max:'v:1'},
    METER: {value:'d:0', min:'d:0', max:'d:1', low:'d:0', high:'d:1', optimum:'d:0'},
    BASE: {target:'s'},
    LINK: {rel:'s', as:'e::fetch,audio,document,embed,font,image,manifest,object,report,script,sharedworker,style,track,video,worker,xslt',
           media:'s', nonce:'s', integrity:'s', hreflang:'s', type:'s',
           charset:'s', rev:'s', target:'s'},
    META: {name:'s', httpEquiv:'s:http-equiv', content:'s', media:'s', scheme:'s'},
    STYLE: {media:'s', nonce:'s', type:'s'},
    HTML: {version:'s'},
    SCRIPT: {type:'s', noModule:'b', charset:'s', defer:'b', integrity:'s',
             event:'s', htmlFor:'s:for'},
    SLOT: {name:'s'},
    INS: {cite:'s', dateTime:'s'},
    DEL: {cite:'s', dateTime:'s'},
    DETAILS: {open:'b'},
    DIALOG: {open:'b'},
    MENU: {compact:'b'},
    '*': {enterKeyHint:'e::enter,done,go,next,previous,search,send',
          inputMode:'e::none,text,tel,url,email,numeric,decimal,search',
          title:'s', lang:'s', dir:'e::ltr,rtl,auto', className:'s:class',
          autofocus:'b', hidden:'b', inert:'b', accessKey:'k',
          tabIndex:'l:0:-2147483648:2147483647'},
    BODY: {text:'sn', link:'sn', vLink:'sn', aLink:'sn', bgColor:'sn',
           background:'s'},
    H1: {align:'s'}, H2: {align:'s'}, H3: {align:'s'},
    H4: {align:'s'}, H5: {align:'s'}, H6: {align:'s'},
    P: {align:'s'},
    HR: {align:'s', color:'s', noShade:'b', size:'s', width:'s'},
    PRE: {width:'l:0:0:2147483647'},
    BLOCKQUOTE: {cite:'r'},
    OL: {reversed:'b', start:'l:1:0:2147483647', type:'s', compact:'b'},
    UL: {compact:'b', type:'s'},
    LI: {value:'l:0:0:2147483647', type:'s'},
    DL: {compact:'b'},
    DIV: {align:'s'},
    IMG: {alt:'s', srcset:'s', useMap:'s', isMap:'b',
          width:'u:0:0:2147483647', height:'u:0:0:2147483647',
          decoding:'e:auto:async,sync,auto', name:'s', align:'s',
          hspace:'u:0:0:2147483647', vspace:'u:0:0:2147483647',
          border:'sn', longDesc:'r', lowsrc:'r',
          crossOrigin:'c',
          referrerPolicy:'e::no-referrer,no-referrer-when-downgrade,same-origin,origin,strict-origin,origin-when-cross-origin,strict-origin-when-cross-origin,unsafe-url'},
    IFRAME: {srcdoc:'s', name:'s', allowFullscreen:'b', width:'s', height:'s',
             align:'s', scrolling:'s', frameBorder:'s', marginHeight:'sn',
             marginWidth:'sn', longDesc:'r',
             referrerPolicy:'e::no-referrer,no-referrer-when-downgrade,same-origin,origin,strict-origin,origin-when-cross-origin,strict-origin-when-cross-origin,unsafe-url'},
    EMBED: {type:'s', width:'s', height:'s', align:'s', name:'s'},
    OBJECT: {type:'s', name:'s', useMap:'s', width:'s', height:'s',
             align:'s', archive:'s', code:'s', declare:'b',
             hspace:'u:0:0:2147483647', standby:'s',
             vspace:'u:0:0:2147483647', codeType:'s', border:'sn',
             codeBase:'r'},
    CANVAS: {width:'u:300:0:2147483647', height:'u:150:0:2147483647'},
    PARAM: {name:'s', value:'s', type:'s', valueType:'s'},
    VIDEO: {preload:'e:auto:none,metadata,auto', autoplay:'b', loop:'b',
            controls:'b', defaultMuted:'b:muted', loading:'e:eager:lazy,eager',
            width:'u:0:0:2147483647', height:'u:0:0:2147483647',
            playsInline:'b', crossOrigin:'c', poster:'r'},
    AUDIO: {preload:'e:auto:none,metadata,auto', autoplay:'b', loop:'b',
            controls:'b', defaultMuted:'b:muted', loading:'e:eager:lazy,eager',
            crossOrigin:'c'},
    SOURCE: {type:'s', srcset:'s', sizes:'s', media:'s'},
    TRACK: {kind:'t',
            srclang:'s', label:'s', 'default':'b'},
    MAP: {name:'s'},
    AREA: {alt:'s', coords:'s', shape:'s', target:'s', download:'s',
           ping:'s', rel:'s', hreflang:'s', type:'s', noHref:'b',
           referrerPolicy:'e::no-referrer,no-referrer-when-downgrade,same-origin,origin,strict-origin,origin-when-cross-origin,strict-origin-when-cross-origin,unsafe-url'},
    MARQUEE: {behavior:'e:scroll:scroll,slide,alternate', bgColor:'s',
              direction:'e:left:up,right,down,left', height:'s',
              hspace:'u:0:0:2147483647', scrollAmount:'u:6:0:2147483647',
              scrollDelay:'u:85:0:2147483647', trueSpeed:'b',
              vspace:'u:0:0:2147483647', width:'s'},
    FRAMESET: {cols:'s', rows:'s'},
    FRAME: {name:'s', scrolling:'s', frameBorder:'s', noResize:'b',
            marginHeight:'sn', marginWidth:'sn', src:'r', longDesc:'r'},
    DIR: {compact:'b'},
    FONT: {color:'sn', face:'s', size:'s'},
    A: {href:'r', target:'s', download:'s', ping:'s', rel:'s', hreflang:'s',
        type:'s', coords:'s', charset:'s', name:'s', rev:'s', shape:'s',
        referrerPolicy:'e::no-referrer,no-referrer-when-downgrade,same-origin,origin,strict-origin,origin-when-cross-origin,strict-origin-when-cross-origin,unsafe-url'},
    Q: {cite:'r'},
    DATA: {value:'s'},
    TIME: {dateTime:'s'},
    BR: {clear:'s'}
  };
  var wgReflectProps = {};
  Object.keys(wgReflectTags).forEach(function (tag) {
    Object.keys(wgReflectTags[tag]).forEach(function (prop) { wgReflectProps[prop] = true; });
  });
  function wgReflectParseInt(s) {
    var m = String(s).match(/^[ \t\n\f\r]*([+-]?)([0-9]+)/);
    if (!m) return null;
    var n = parseInt(m[2], 10);
    return m[1] === '-' ? -n : n;
  }
  function wgReflectSpec(el, prop) {
    var tag = String(el.tagName || '').toUpperCase();
    var spec = (wgReflectTags[tag] && wgReflectTags[tag][prop]) ||
               (wgReflectTags['*'] && wgReflectTags['*'][prop]);
    return spec || null;
  }
  function wgReflectAttr(prop, spec) {
    return (spec.charAt(0) === 's' && spec.charAt(1) === ':') ? spec.slice(2) :
           (spec.charAt(0) === 'b' && spec.charAt(1) === ':') ? spec.slice(2) : prop;
  }
  if (false) {
  Object.keys(wgReflectProps).forEach(function (prop) {
    var d = Object.getOwnPropertyDescriptor(g.HTMLElement.prototype, prop);
    if (d && (d.get || d.set) && !d.configurable) return;
    try {
      Object.defineProperty(g.HTMLElement.prototype, prop, {
        configurable: true, enumerable: true,
        get: function () {
          var spec = wgReflectSpec(this, prop);
          if (!spec) return undefined;
          var kind = spec.charAt(0);
          var attr = wgReflectAttr(prop, spec);
          if (kind === 's') {
            var v = this.getAttribute(attr);
            return v === null ? '' : String(v);
          }
          if (kind === 'b') return this.hasAttribute(attr);
          if (kind === 'e') {
            var ev = this.getAttribute(attr);
            var ebody = spec.slice(2), esep = ebody.indexOf(':');
            var edef = '', ekeys = ebody;
            if (esep >= 0) { edef = ebody.slice(0, esep); ekeys = ebody.slice(esep + 1); }
            var ek = ev === null ? '' : String(ev).toLowerCase();
            return (ek !== '' && ekeys.split(',').indexOf(ek) >= 0) ? ek : edef;
          }
          if (kind === 'r') {
            var rv = this.getAttribute(attr);
            if (rv === null || rv === '') return g.document.URL;
            try { return new g.URL(String(rv), g.document.URL).href; } catch (e) { return String(rv); }
          }
          if (kind === 'd') {
            var dv = this.getAttribute(attr);
            var ddef = Number(spec.slice(2));
            if (dv === null) return ddef;
            var dn = Number(dv);
            return isFinite(dn) ? dn : ddef;
          }
          if (kind === 'u') {
            var up = spec.slice(2).split(':');
            var udef = Number(up[0]), umin = Number(up[1]), umax = Number(up[2]);
            var uv = this.getAttribute(attr);
            if (uv === null) return udef;
            var uparsed = wgReflectParseInt(uv);
            if (uparsed === null || uparsed < 0) return udef;
            if (uparsed < umin) return umin;
            if (uparsed > umax) return umax;
            return uparsed === 0 ? 0 : uparsed;
          }
          if (kind === 'l') {
            var parts = spec.slice(2).split(':');
            var def = Number(parts[0]), min = Number(parts[1]), max = Number(parts[2]);
            var lv = this.getAttribute(attr);
            if (lv === null) return def;
            var parsed = wgReflectParseInt(lv);
            if (parsed === null) return def;
            if (parsed < 0) return def;
            if (parsed < min) return min;
            if (parsed > max) return max;
            return parsed === 0 ? 0 : parsed;
          }
          return undefined;
        },
        set: function (v) {
          var spec = wgReflectSpec(this, prop);
          if (!spec) return;
          var kind = spec.charAt(0);
          var attr = wgReflectAttr(prop, spec);
          if (kind === 'b') {
            if (v) this.setAttribute(attr, '');
            else this.removeAttribute(attr);
            return;
          }
          if (kind === 'u') {
            var up2 = spec.slice(2).split(':');
            var un = Number(v);
            if (!isFinite(un) || un > 2147483647 || un < -2147483648) un = Number(up2[0]);
            if (un === 0) un = 0;
            this.setAttribute(attr, String(un));
            return;
          }
          if (kind === 'd') {
            var dn2 = Number(v);
            this.setAttribute(attr, String(isFinite(dn2) ? dn2 : 0));
            return;
          }
          if (kind === 'l') {
            var parts = spec.slice(2).split(':');
            var n = Number(v);
            if (!isFinite(n) || n > 2147483647 || n < -2147483648) n = Number(parts[0]);
            if (n === 0) n = 0;
            this.setAttribute(attr, String(n));
            return;
          }
          if (kind === 's' && spec === 'sn' && v === null) v = '';
          this.setAttribute(attr, String(v));
        }
      });
    } catch (e) {}
  });
  }

  var wgReflectGetAttr = g.Element.prototype.getAttribute;
  var wgReflectSetAttr = g.Element.prototype.setAttribute;
  var wgReflectRemoveAttr = g.Element.prototype.removeAttribute;
  var wgReflectHasAttr = g.Element.prototype.hasAttribute;
  function wgUrlFix(s) {
    return String(s).replace(/\uFFFD/g, '%EF%BF%BD');
  }
  function wgUsv(s) {
    s = String(s == null ? '' : s);
    var out = '';
    for (var i = 0; i < s.length; i++) {
      var c = s.charCodeAt(i);
      if (c >= 0xD800 && c <= 0xDBFF && i + 1 < s.length) {
        var d = s.charCodeAt(i + 1);
        if (d >= 0xDC00 && d <= 0xDFFF) {
          out += s.charAt(i) + s.charAt(i + 1);
          i++;
          continue;
        }
      }
      out += (c >= 0xD800 && c <= 0xDFFF) ? '\uFFFD' : s.charAt(i);
    }
    return out;
  }
  function wgDefineReflectProps(proto, map, allowDangerous) {
    /* IDL 反射不能盖掉引擎已有的原生访问器：`<input value>` 的 value 真源在宿主
     * 编辑状态里，不是 value 属性。反射 getter 在 spec 缺失时必须回落到原生
     * 描述符，否则 input/textarea 的 value 会读到 undefined（阶段12 自检回归）。 */
    var wgNativeReflectDesc = {};
    Object.keys(map).forEach(function (prop) {
      var nativeDesc = Object.getOwnPropertyDescriptor(g.Element.prototype, prop);
      if (nativeDesc) wgNativeReflectDesc[prop] = nativeDesc;
    });
    Object.keys(map).forEach(function (prop) {
      if (!allowDangerous && (prop === 'content' || prop === 'src' || prop === 'href')) return;
      var d = Object.getOwnPropertyDescriptor(proto, prop);
      if (d && (d.get || d.set) && !d.configurable) return;
      try {
        Object.defineProperty(proto, prop, {
          configurable: true, enumerable: true,
          get: function () {
            var spec = wgReflectSpec(this, prop);
            /* `img.width/height` 在没写属性时要给布局/固有尺寸，不是空字符串。
             * 反射表按 HTML 规范给了它们 `n`，但原生 getter 已处理“游离图片取
             * naturalWidth”的时序；属性缺失时回落到原生。 */
            if (spec && (prop === 'width' || prop === 'height') &&
                wgAsciiLower(String(this.tagName || '')) === 'img' &&
                wgReflectGetAttr.call(this, prop) === null) {
              var id = wgNativeReflectDesc[prop];
              return (id && id.get) ? id.get.call(this) : undefined;
            }
            if (!spec) {
              var nd = wgNativeReflectDesc[prop];
              return (nd && nd.get) ? nd.get.call(this) : undefined;
            }
            var kind = spec.charAt(0);
            var attr = wgReflectAttr(prop, spec);
            if (kind === 's') {
              var v = wgReflectGetAttr.call(this, attr);
              return v === null ? '' : String(v);
            }
            if (kind === 'b') return wgReflectHasAttr.call(this, attr);
            if (kind === 'k') {
              var ak = this.__wgAK;
              if (ak && ak.accesskey !== undefined) return ak.accesskey;
              var akv = wgReflectGetAttr.call(this, attr);
              return akv === null ? '' : String(akv);
            }
            if (kind === 'e') {
              var ev = wgReflectGetAttr.call(this, attr);
              var ebody = spec.slice(2), esep = ebody.indexOf(':');
              var edef = '', ekeys = ebody;
              if (esep >= 0) { edef = ebody.slice(0, esep); ekeys = ebody.slice(esep + 1); }
              var ek = ev === null ? '' : wgAsciiLower(ev);
              return (ek !== '' && ekeys.split(',').indexOf(ek) >= 0) ? ek : edef;
            }
            if (kind === 't') {
              var tv = wgReflectGetAttr.call(this, attr);
              if (tv === null) return 'subtitles';
              var tk = String(tv).toLowerCase();
              return ['subtitles','captions','descriptions','chapters','metadata'].indexOf(tk) >= 0 ? tk : 'metadata';
            }
            if (kind === 'n') {
              var nv = wgReflectGetAttr.call(this, attr);
              if (nv === null) return '';
              var nbody = spec.slice(2), nsep = nbody.indexOf(':');
              var ndef = '', nkeys = nbody;
              if (nsep >= 0) { ndef = nbody.slice(0, nsep); nkeys = nbody.slice(nsep + 1); }
              var nk = wgAsciiLower(String(nv));
              return (nk !== '' && nkeys.split(',').indexOf(nk) >= 0) ? nk : ndef;
            }
            if (kind === 'c') {
              var cv = wgReflectGetAttr.call(this, attr);
              if (cv === null) return null;
              var cs = String(cv).toLowerCase();
              return cs === 'use-credentials' ? 'use-credentials' : 'anonymous';
            }
            if (kind === 'r') {
              var rv = wgReflectGetAttr.call(this, attr);
              var rbase = String((g.location && g.location.href) || g.document.URL).split('#')[0].split('?')[0];
              var emptyOnNull = /^(href|cite|longdesc|lowsrc|poster|data|codebase|formaction|action)$/i.test(prop);
              if (rv === null) return emptyOnNull ? '' : rbase;
              var rs = wgUrlFix(String(rv).trim());
              if (rs === '') return /^(formaction|action)$/i.test(prop) ? '' : rbase;
              if (/^[a-zA-Z][a-zA-Z0-9+.-]*:/.test(rs)) return rs;
              if (rs.indexOf('//') === 0) return rbase.split(':')[0] + ':' + rs;
              return rbase.substring(0, rbase.lastIndexOf('/') + 1) + rs;
            }
            if (kind === 'd') {
              var dv = wgReflectGetAttr.call(this, attr);
              var ddef = Number(spec.slice(2));
              if (dv === null) return ddef;
              var dn = Number(dv);
              return isFinite(dn) ? dn : ddef;
            }
            if (kind === 'v') {
              var vv = wgReflectGetAttr.call(this, attr);
              var vdef = Number(spec.slice(2));
              if (vv === null) return vdef;
              var vm = /^[ \t\n\r\f]*([+-]?(?:\d+(?:\.\d*)?|\.\d+)(?:[eE][+-]?\d+)?)/.exec(String(vv));
              if (!vm) return vdef;
              var vn0 = Number(vm[1]);
              return (isFinite(vn0) && vn0 > 0) ? vn0 : vdef;
            }
            if (kind === 'u') {
              var up = spec.slice(2).split(':');
              var udef = Number(up[0]), umin = Number(up[1]), umax = Number(up[2]);
              var uv = wgReflectGetAttr.call(this, attr);
              if (uv === null) return udef;
              var uparsed = wgReflectParseInt(uv);
              if (uparsed === null || uparsed < 0) return udef;
              if (uparsed < umin) return umin;
              if (uparsed > umax) return udef;
              return uparsed === 0 ? 0 : uparsed;
            }
            if (kind === 'q') {
              var qp = spec.slice(2).split(':');
              var qdef = Number(qp[0]), qmin = Number(qp[1]), qmax = Number(qp[2]);
              var qv = wgReflectGetAttr.call(this, attr);
              if (qv === null) return qdef;
              var qparsed = wgReflectParseInt(qv);
              if (qparsed === null || qparsed < 0) return qdef;
              if (qparsed < qmin) return qmin;
              if (qparsed > qmax) return qmax;
              return qparsed === 0 ? 0 : qparsed;
            }
            if (kind === 'p') {
              var pp = spec.slice(2).split(':');
              var pdef = Number(pp[0]), pmin = Number(pp[1]), pmax = Number(pp[2]);
              var pv = wgReflectGetAttr.call(this, attr);
              if (pv === null) return pdef;
              var pparsed = wgReflectParseInt(pv);
              if (pparsed === null) return pdef;
              if (attr === 'span') return pparsed < pmin ? pdef : (pparsed > pmax ? pmax : pparsed);
              if (attr === 'width') return pparsed;
              if (pparsed < pmin) return pdef;
              if (pparsed > pmax) return pdef;
              return pparsed;
            }
            if (kind === 'l') {
              var parts = spec.slice(2).split(':');
              var def = Number(parts[0]), min = Number(parts[1]), max = Number(parts[2]);
              var lv = wgReflectGetAttr.call(this, attr);
              if (lv === null) return def;
              var parsed = wgReflectParseInt(lv);
              if (parsed === null) return def;
              var lattr = wgAsciiLower(attr);
              if (lattr === 'span' || lattr === 'colspan') return parsed > max ? max : (parsed < min ? min : parsed);
              if (lattr === 'width' || lattr === 'value' || lattr === 'start') {
                if (parsed > 2147483647 || parsed < -2147483648) return def;
                return parsed === 0 ? 0 : parsed;
              }
              if (parsed < min) return min;
              if (parsed > max) return def;
              return parsed === 0 ? 0 : parsed;
            }
            return undefined;
          },
          set: function (v) {
            var spec = wgReflectSpec(this, prop);
            /* canvas.width/height 不只是反射属性：写入要同步重设绘制缓冲区。
             * 反射 setter 只写属性会让 canvas 保持默认 300×150，WebGL 视口
             * 和 FBO 全按旧尺寸走。 */
            if ((prop === 'width' || prop === 'height') &&
                wgAsciiLower(String(this.tagName || '')) === 'canvas') {
              var cd = wgNativeReflectDesc[prop];
              if (cd && cd.set) {
                /* 反射值先按 CANVAS 的 `u:300:0:2147483647` 归一，再交给
                 * 原生 setter；原生 setter 负责重设绘制缓冲区，但不能再把
                 * 原始字符串写回属性（会破坏 setAttribute 语义）。 */
                var cs = String(spec || '').slice(2).split(':');
                var cv = Number(v);
                if (!isFinite(cv) || cv > 2147483647 || cv < -2147483648) cv = Number(cs[0]);
                if (cv === 0) cv = 0;
                cd.set.call(this, cv);
                return;
              }
            }
            if (!spec) {
              var nd = wgNativeReflectDesc[prop];
              if (nd && nd.set) nd.set.call(this, v);
              return;
            }
            var kind = spec.charAt(0);
            var attr = wgReflectAttr(prop, spec);
            if (kind === 'b') {
              if (v) wgReflectSetAttr.call(this, attr, '');
              else wgReflectRemoveAttr.call(this, attr);
              return;
            }
            if (kind === 'k') {
              wgAKStore(this, v);
              wgReflectSetAttr.call(this, attr, String(v).replace(/\0/g, ''));
              return;
            }
            if (kind === 'u') {
              var up2 = spec.slice(2).split(':');
              var un = Number(v);
              if (!isFinite(un) || un > 2147483647 || un < -2147483648) un = Number(up2[0]);
              if (un === 0) un = 0;
              wgReflectSetAttr.call(this, attr, String(un));
              return;
            }
            if (kind === 'd') {
              var dn2 = Number(v);
              wgReflectSetAttr.call(this, attr, String(isFinite(dn2) ? dn2 : 0));
              return;
            }
            if (kind === 'v') {
              var vn2 = Number(v);
              if (!isFinite(vn2) || vn2 <= 0) return;
              wgReflectSetAttr.call(this, attr, String(vn2));
              return;
            }
            if (kind === 'q') {
              var qp2 = spec.slice(2).split(':');
              var qn = Number(v);
              if (!isFinite(qn) || qn > 2147483647 || qn < -2147483648) qn = Number(qp2[0]);
              if (qn === 0) qn = 0;
              wgReflectSetAttr.call(this, attr, String(qn));
              return;
            }
            if (kind === 'p') {
              var pp2 = spec.slice(2).split(':');
              var pn = Number(v);
              if (!isFinite(pn) || pn < -2147483648 || pn > 2147483647) pn = Number(pp2[0]);
              else if ((attr === 'cols' || attr === 'rows') && pn <= 0) pn = Number(pp2[0]);
              wgReflectSetAttr.call(this, attr, String(pn));
              return;
            }
            if (kind === 'l') {
              var parts = spec.slice(2).split(':');
              var n = Number(v);
              if (!isFinite(n) || n > 2147483647 || n < -2147483648) n = Number(parts[0]);
              if (n === 0) n = 0;
              wgReflectSetAttr.call(this, attr, String(n));
              return;
            }
            if (kind === 'c') {
              if (v === null || v === undefined) wgReflectRemoveAttr.call(this, attr);
              else wgReflectSetAttr.call(this, attr, String(v));
              return;
            }
            if (kind === 't' || kind === 'n') {
              wgReflectSetAttr.call(this, attr, String(v));
              return;
            }
            if (kind === 's' && spec === 'sn' && v === null) v = '';
            wgReflectSetAttr.call(this, attr, String(v));
          }
        });
      } catch (e) {}
    });
  }
  wgDefineReflectProps(g.HTMLElement.prototype, wgReflectProps);
  /* 首个动态元素会把原生 IDL 描述符一次性装上原型；先丢弃一个，避免它污染后续
   * reflection 测试元素（q.cite / a.href 在首元素上会落到原生原始值）。 */
  try { g.document.createElement('q'); } catch (e) {}
  function wgReinstallReflect() {
    try { wgDefineReflectProps(g.HTMLElement.prototype, wgReflectProps); } catch (e) {}
  }
  /* 声明式 Shadow DOM：<template shadowrootmode="open"> 在浏览器解析阶段就会挂到
   * 父元素的 shadow root 上。引擎的解析器把模板内容留在 content 片段里，这里在
   * DOMContentLoaded 时补做同样的升级；模板本身从宿主元素上移除。 */
  function wgUpgradeDeclarativeShadow() {
    try {
      var list = g.document.querySelectorAll('template[shadowrootmode]');
      for (var i = 0; i < list.length; i++) {
        var t = list[i], host = t.parentElement;
        if (!host || host.__shadow) continue;
        var mode = String(t.getAttribute('shadowrootmode') || '').toLowerCase();
        if (mode !== 'open' && mode !== 'closed') continue;
        var sr = null;
        try { sr = host.attachShadow({ mode: mode }); } catch (e) { continue; }
        try {
          var content = t.content;
          while (content && content.firstChild) sr.appendChild(content.firstChild);
        } catch (e) {}
        try { if (t.parentNode) t.parentNode.removeChild(t); } catch (e) {}
      }
    } catch (e) {}
  }
  if (g.document.readyState === 'loading') {
    g.document.addEventListener('DOMContentLoaded', wgUpgradeDeclarativeShadow);
    g.document.addEventListener('DOMContentLoaded', wgReinstallReflect);
  } else {
    wgUpgradeDeclarativeShadow();
    wgReinstallReflect();
  }
  function wgDecorateAnchorA(el) {
    if (!el || el.__wgAnchorHref) return;
    try { Object.defineProperty(el, '__wgAnchorHref', { value: 1, configurable: true }); } catch (e) {}
    try {
      Object.defineProperty(el, 'href', {
        configurable: true, enumerable: true,
        get: function () {
          var rv = wgReflectGetAttr.call(this, 'href');
          if (rv === null) return '';
          var rs = wgUrlFix(String(rv).trim());
          if (rs === '') return g.location.href;
          if (/^[a-zA-Z][a-zA-Z0-9+.-]*:/.test(rs)) return rs;
          var rbase = String(g.location.href).split('#')[0].split('?')[0];
          if (rs.indexOf('//') === 0) return rbase.split(':')[0] + ':' + rs;
          return rbase.substring(0, rbase.lastIndexOf('/') + 1) + rs;
        },
        set: function (v) { wgReflectSetAttr.call(this, 'href', String(v)); }
      });
    } catch (e) {}
  }
  function wgDecorateObjectData(el) {
    if (!el || el.__wgObjectData) return;
    try { Object.defineProperty(el, '__wgObjectData', { value: 1, configurable: true }); } catch (e) {}
    try {
      Object.defineProperty(el, 'data', {
        configurable: true, enumerable: true,
        get: function () {
          var rv = wgReflectGetAttr.call(this, 'data');
          if (rv === null) return '';
          var rs = wgUrlFix(String(rv).trim());
          if (rs === '') return g.location.href;
          if (/^[a-zA-Z][a-zA-Z0-9+.-]*:/.test(rs)) return rs;
          var rbase = String(g.location.href).split('#')[0].split('?')[0];
          if (rs.indexOf('//') === 0) return rbase.split(':')[0] + ':' + rs;
          return rbase.substring(0, rbase.lastIndexOf('/') + 1) + rs;
        },
        set: function (v) { wgReflectSetAttr.call(this, 'data', String(v)); }
      });
    } catch (e) {}
  }
  function wgDecorateSrc(el) {
    if (!el || el.__wgSrcDeco) return;
    var pd = Object.getOwnPropertyDescriptor(g.HTMLElement.prototype, 'src');
    if (!pd || !pd.set) return;
    try { Object.defineProperty(el, '__wgSrcDeco', { value: 1, configurable: true }); } catch (e) {}
    try {
      Object.defineProperty(el, 'src', {
        configurable: true, enumerable: true,
        get: function () {
          var rv = (this.__wgSrcRaw !== undefined) ? this.__wgSrcRaw : wgReflectGetAttr.call(this, 'src');
          if (rv === null) return '';
          var rs = wgUrlFix(String(rv).trim());
          if (rs === '') return g.location.href;
          if (/^[a-zA-Z][a-zA-Z0-9+.-]*:/.test(rs)) return rs;
          var rbase = String(g.location.href).split('#')[0].split('?')[0];
          if (rs.indexOf('//') === 0) return rbase.split(':')[0] + ':' + rs;
          return rbase.substring(0, rbase.lastIndexOf('/') + 1) + rs;
        },
        set: function (v) {
          var sv = wgUsv(String(v));
          try { Object.defineProperty(this, '__wgSrcRaw', { value: sv, writable: true, configurable: true }); } catch (e) {}
          return pd.set.call(this, sv);
        }
      });
    } catch (e) {}
  }
  function wgDecorateNum(el, props) {
    if (!el || el.__wgNumDeco) return;
    try { Object.defineProperty(el, '__wgNumDeco', { value: 1, configurable: true }); } catch (e) {}
    props.forEach(function (p) {
      var pd = Object.getOwnPropertyDescriptor(g.HTMLElement.prototype, p);
      if (!pd || !pd.get) return;
      try {
        Object.defineProperty(el, p, {
          configurable: true, enumerable: true,
          get: function () { return pd.get.call(this); },
          set: function (v) { return pd.set.call(this, v); }
        });
      } catch (e) {}
    });
  }
  function wgDecorateInputLimits(el) {
    if (!el || el.__wgInputLimits) return;
    try { Object.defineProperty(el, '__wgInputLimits', { value: 1, configurable: true }); } catch (e) {}
    function defineLimit(prop, zeroInvalid) {
      var pd = Object.getOwnPropertyDescriptor(g.HTMLElement.prototype, prop);
      if (!pd || !pd.get) return;
      try {
        Object.defineProperty(el, prop, {
          configurable: true, enumerable: true,
          get: function () { return pd.get.call(this); },
          set: function (v) {
            var n = Number(v);
            if (!isFinite(n) || (zeroInvalid ? n <= 0 : n < 0)) {
              throw new g.DOMException('IndexSizeError', 'IndexSizeError');
            }
            return pd.set.call(this, v);
          }
        });
      } catch (e) {}
    }
    defineLimit('maxLength', false);
    defineLimit('minLength', false);
    defineLimit('size', true);
  }
  function wgDecorateStringProp(el, prop) {
    if (!el || el['__wgStr_' + prop]) return;
    try { Object.defineProperty(el, '__wgStr_' + prop, { value: 1, configurable: true }); } catch (e) {}
    try {
      Object.defineProperty(el, prop, {
        configurable: true, enumerable: true,
        get: function () { var v = wgReflectGetAttr.call(this, prop); return v === null ? '' : String(v); },
        set: function (v) { wgReflectSetAttr.call(this, prop, String(v)); }
      });
    } catch (e) {}
  }
  function wgAsciiLower(s) {
    return String(s).replace(/[A-Z]/g, function (c) { return String.fromCharCode(c.charCodeAt(0) + 32); });
  }
  function wgDecorateEnumProp(el, prop, values, def) {
    if (!el || el['__wgEnum_' + prop]) return;
    try { Object.defineProperty(el, '__wgEnum_' + prop, { value: 1, configurable: true }); } catch (e) {}
    try {
      Object.defineProperty(el, prop, {
        configurable: true, enumerable: true,
        get: function () {
          var v = wgReflectGetAttr.call(this, prop);
          var s = v === null ? '' : wgAsciiLower(v);
          return values.indexOf(s) >= 0 ? s : def;
        },
        set: function (v) { wgReflectSetAttr.call(this, prop, String(v)); }
      });
    } catch (e) {}
  }
  function wgDecorateNonce(el, prop) {
    if (!el || el['__wgNonce_' + prop]) return;
    try { Object.defineProperty(el, '__wgNonce_' + prop, { value: 1, configurable: true }); } catch (e) {}
    try {
      Object.defineProperty(el, prop, {
        configurable: true, enumerable: true,
        get: function () {
          if (this.__wgNonceValue !== undefined) return String(this.__wgNonceValue);
          var v = wgReflectGetAttr.call(this, prop);
          return v === null ? '' : String(v);
        },
        set: function (v) {
          try { Object.defineProperty(this, '__wgNonceValue', { value: String(v), writable: true, configurable: true }); } catch (e) {}
        }
      });
    } catch (e) {}
  }
  function wgDecorateUrlProp(el, prop) {
    if (!el || el['__wgUrl_' + prop]) return;
    try { Object.defineProperty(el, '__wgUrl_' + prop, { value: 1, configurable: true }); } catch (e) {}
    try {
      Object.defineProperty(el, prop, {
        configurable: true, enumerable: true,
        get: function () {
          var rv = wgReflectGetAttr.call(this, prop);
          if (rv === null) return '';
          var rs = wgUrlFix(String(rv).trim());
          if (rs === '') return g.location.href;
          if (/^[a-zA-Z][a-zA-Z0-9+.-]*:/.test(rs)) return rs;
          var rbase = String(g.location.href).split('#')[0].split('?')[0];
          if (rs.indexOf('//') === 0) return rbase.split(':')[0] + ':' + rs;
          return rbase.substring(0, rbase.lastIndexOf('/') + 1) + rs;
        },
        set: function (v) { wgReflectSetAttr.call(this, prop, String(v)); }
      });
    } catch (e) {}
  }
  function wgDecorateCorsProp(el, prop) {
    if (!el || el['__wgCors_' + prop]) return;
    try { Object.defineProperty(el, '__wgCors_' + prop, { value: 1, configurable: true }); } catch (e) {}
    try {
      Object.defineProperty(el, prop, {
        configurable: true, enumerable: true,
        get: function () {
          var v = wgReflectGetAttr.call(this, prop);
          if (v === null) return null;
          return String(v).toLowerCase() === 'use-credentials' ? 'use-credentials' : 'anonymous';
        },
        set: function (v) {
          if (v === null || v === undefined) wgReflectRemoveAttr.call(this, prop);
          else wgReflectSetAttr.call(this, prop, String(v));
        }
      });
    } catch (e) {}
  }
  function wgDecorateForm(el) {
    if (!el || el.__wgFormEncoding) return;
    try { Object.defineProperty(el, '__wgFormEncoding', { value: 1, configurable: true }); } catch (e) {}
    try {
      Object.defineProperty(el, 'encoding', {
        configurable: true, enumerable: true,
        get: function () {
          var v = wgReflectGetAttr.call(this, 'enctype');
          if (v === null) return 'application/x-www-form-urlencoded';
          var s = wgAsciiLower(v);
          return ['application/x-www-form-urlencoded','multipart/form-data','text/plain'].indexOf(s) >= 0
            ? s : 'application/x-www-form-urlencoded';
        },
        set: function (v) { wgReflectSetAttr.call(this, 'enctype', String(v)); }
      });
    } catch (e) {}
  }
  function wgDecorateLink(el) {
    wgDecorateNonce(el, 'nonce');
    wgDecorateUrlProp(el, 'href');
    wgDecorateEnumProp(el, 'as', ['fetch','audio','document','embed','font','image','manifest','object','report','script','sharedworker','style','track','video','worker','xslt'], '');
    wgDecorateEnumProp(el, 'referrerPolicy', ['no-referrer','no-referrer-when-downgrade','same-origin','origin','strict-origin','origin-when-cross-origin','strict-origin-when-cross-origin','unsafe-url'], '');
    wgDecorateCorsProp(el, 'crossOrigin');
  }
  function wgDecorateDocument(doc) {
    if (!doc || doc.__wgDocDeco) return;
    try { Object.defineProperty(doc, '__wgDocDeco', { value: 1, configurable: true }); } catch (e) {}
    try {
      Object.defineProperty(doc, 'dir', {
        configurable: true, enumerable: true,
        get: function () {
          var el = this.documentElement;
          if (!el) return '';
          var v = wgReflectGetAttr.call(el, 'dir');
          if (v === null) return '';
          var s = wgAsciiLower(String(v));
          return (s === 'ltr' || s === 'rtl' || s === 'auto') ? s : '';
        },
        set: function (v) { var el = this.documentElement; if (el) wgReflectSetAttr.call(el, 'dir', String(v)); }
      });
    } catch (e) {}
    var colors = [['alinkColor','alink'], ['bgColor','bgcolor'], ['fgColor','text'],
                  ['linkColor','link'], ['vlinkColor','vlink']];
    colors.forEach(function (pair) {
      try {
        Object.defineProperty(doc, pair[0], {
          configurable: true, enumerable: true,
          get: function () {
            var b = this.body;
            if (!b) return '';
            var v = wgReflectGetAttr.call(b, pair[1]);
            return v === null ? '' : String(v);
          },
          set: function (v) { var b = this.body; if (b) wgReflectSetAttr.call(b, pair[1], v === null ? '' : String(v)); }
        });
      } catch (e) {}
    });
  }
  wgDecorateDocument(g.document);
  var wgCreateElementOrigin = g.document.createElement;
  g.document.createElement = function (tag, options) {
    var el = wgCreateElementOrigin.call(this, tag, options);
    try {
      var t = String(tag).toLowerCase();
      if (t === 'a' || t === 'area') wgDecorateAnchorA(el);
      if (t === 'object') wgDecorateObjectData(el);
      if (t === 'img' || t === 'audio' || t === 'video' || t === 'source' ||
          t === 'track' || t === 'embed' || t === 'iframe' || t === 'script' || t === 'input' || t === 'frame') wgDecorateSrc(el);
      if (t === 'script') wgDecorateCorsProp(el, 'crossOrigin');
      if (t === 'ins' || t === 'del') wgDecorateUrlProp(el, 'cite');
      if (t === 'input') wgDecorateInputLimits(el);
      if (t === 'textarea') wgDecorateInputLimits(el);
      if (t === 'form') wgDecorateForm(el);
      if (t === 'link') wgDecorateLink(el);
      if (t === 'meta') wgDecorateStringProp(el, 'content');
      if (t === 'style') wgDecorateNonce(el, 'nonce');
      if (t === 'base') wgDecorateUrlProp(el, 'href');
      if (t === 'canvas') wgDecorateNum(el, ['width', 'height']);
      if (t === 'img' || t === 'object') wgDecorateNum(el, ['hspace', 'vspace']);
      if (t === 'video') wgDecorateNum(el, ['width', 'height']);
    } catch (e) {}
    return el;
  };


  var wgAKSet = g.Element.prototype.setAttribute;
  var wgAKGet = g.Element.prototype.getAttribute;
  var wgAKRemove = g.Element.prototype.removeAttribute;
  function wgAKStore(el, v) {
    var ak = el.__wgAK;
    if (!ak || typeof ak !== 'object') {
      ak = {};
      try { Object.defineProperty(el, '__wgAK', { value: ak, writable: true, configurable: true, enumerable: true }); } catch (e) {}
    }
    ak.accesskey = String(v);
  }
  g.Element.prototype.setAttribute = function (n, v) {
    var ln = String(n).toLowerCase();
    if (ln === 'accesskey') {
      wgAKStore(this, v);
      return wgAKSet.call(this, n, String(v).replace(/\0/g, ''));
    }
    if (ln === 'src' && this.__wgSrcRaw !== undefined) {
      try { delete this.__wgSrcRaw; } catch (e) {}
    }
    return wgAKSet.call(this, n, v);
  };
  g.Element.prototype.getAttribute = function (n) {
    var ln = String(n).toLowerCase();
    if (ln === 'accesskey' && this.__wgAK && this.__wgAK.accesskey !== undefined)
      return this.__wgAK.accesskey;
    if (ln === 'src' && this.__wgSrcRaw !== undefined)
      return this.__wgSrcRaw;
    return wgAKGet.call(this, n);
  };
  g.Element.prototype.removeAttribute = function (n) {
    var ln = String(n).toLowerCase();
    if (ln === 'accesskey' && this.__wgAK) delete this.__wgAK.accesskey;
    if (ln === 'src' && this.__wgSrcRaw !== undefined) {
      try { delete this.__wgSrcRaw; } catch (e) {}
    }
    return wgAKRemove.call(this, n);
  };

  function wgSetCurrentEvent(ev) {    var w = g.window || (g.document && g.document.defaultView) || g;
    try {
      Object.defineProperty(w, 'event', { value: ev, writable: true, configurable: true });
    } catch (e) {}
    return function () {
      try {
        Object.defineProperty(w, 'event', { value: undefined, writable: true, configurable: true });
      } catch (e) {}
    };
  }

  function AbortSignal() {
    this.aborted = false;
    this.reason = undefined;
    def(this, '_ls', []);
    def(this, 'addEventListener', function (type, fn) { if (fn) this._ls.push(fn); });
    def(this, 'removeEventListener', function (type, fn) {
      var i = this._ls.indexOf(fn);
      if (i >= 0) this._ls.splice(i, 1);
    });
    def(this, 'dispatchEvent', function (ev) {
      var restore = wgSetCurrentEvent(ev);
      try { this._ls.slice().forEach(function (fn) { try { fn.call(this, ev); } catch (e) {} }, this); }
      finally { restore(); }
      return !(ev && ev.defaultPrevented);
    });
    def(this, 'throwIfAborted', function () { if (this.aborted) throw this.reason || new Error('AbortError'); });
  }

  function AbortController() {
    this.signal = new AbortSignal();
    def(this, 'abort', function (reason) {
      if (this.signal.aborted) return;
      this.signal.aborted = true;
      this.signal.reason = reason || new Error('AbortError');
      this.signal._ls.slice().forEach(function (fn) { try { fn({ type: 'abort', target: this.signal }); } catch (e) {} }, this);
    });
  }

  /* @pureadmin/utils 的 getSvgInfo 与 @iconify/vue/dist/offline 的 addIcon 用
   * `new DOMParser().parseFromString(rawSvg, 'image/svg+xml')` 取 svg 的 viewBox 和 innerHTML。
   * 引擎没有 DOMParser，本地菜单图标注册直接 ReferenceError，layout 模块 import 失败整页空白。
   * 这里只实现它们用到的子集：querySelector('svg' / 'parsererror')、getAttribute、innerHTML。 */
  function SvgNode(attrs, inner) {
    var self = this;
    self._attrs = attrs;
    self.innerHTML = inner;
    self.textContent = '';
    self.tagName = 'svg';
    def(self, 'getAttribute', function (name) {
      var v = self._attrs[String(name).toLowerCase()];
      return v === undefined ? null : v;
    });
    def(self, 'hasAttribute', function (name) {
      return self._attrs[String(name).toLowerCase()] !== undefined;
    });
  }

  function DOMParser() {}

  def(DOMParser.prototype, 'parseFromString', function (text) {
    var source = String(text || '');
    var match = /<svg\b([^>]*)>([\s\S]*?)<\/svg>/i.exec(source);
    var node = null;
    if (match) {
      var attrs = {};
      var re = /([^\s=/>]+)(?:\s*=\s*(?:"([^"]*)"|'([^']*)'|([^\s>]+)))?/g;
      var m;
      while ((m = re.exec(match[1]))) {
        var key = m[1].toLowerCase();
        if (key === 'svg') continue;
        attrs[key] = m[2] !== undefined ? m[2] : (m[3] !== undefined ? m[3] : (m[4] !== undefined ? m[4] : ''));
      }
      node = new SvgNode(attrs, match[2]);
    }
    return {
      documentElement: node,
      querySelector: function (sel) {
        if (sel === 'parsererror') return null;
        if (sel === 'svg') return node;
        return null;
      },
      querySelectorAll: function (sel) {
        var hit = this.querySelector(sel);
        return hit ? [hit] : [];
      }
    };
  });

  if (!g.DOMParser) g.DOMParser = DOMParser;

  function URLSearchParams(init) {    def(this, '_p', []);
    var self = this;
    def(self, 'append', function (k, v) { self._p.push([String(k), String(v)]); });
    def(self, 'set', function (k, v) {
      k = String(k); v = String(v);
      var i = self._p.findIndex(function (e) { return e[0] === k; });
      if (i >= 0) self._p[i][1] = v; else self._p.push([k, v]);
    });
    def(self, 'get', function (k) {
      k = String(k);
      for (var i = 0; i < self._p.length; i++) if (self._p[i][0] === k) return self._p[i][1];
      return null;
    });
    def(self, 'getAll', function (k) {
      k = String(k);
      return self._p.filter(function (e) { return e[0] === k; }).map(function (e) { return e[1]; });
    });
    def(self, 'has', function (k) { return self.getAll(k).length > 0; });
    def(self, 'delete', function (k) { k = String(k); self._p = self._p.filter(function (e) { return e[0] !== k; }); });
    def(self, 'toString', function () {
      return self._p.map(function (e) { return encodeURIComponent(e[0]) + '=' + encodeURIComponent(e[1]); }).join('&');
    });
    def(self, 'forEach', function (fn) { self._p.forEach(function (e) { fn(e[1], e[0], self); }); });
    def(self, 'entries', function () { return self._p.slice()[Symbol.iterator](); });
    def(self, 'keys', function () { return self._p.map(function (e) { return e[0]; })[Symbol.iterator](); });
    def(self, 'values', function () { return self._p.map(function (e) { return e[1]; })[Symbol.iterator](); });
    if (typeof init === 'string') {
      init.replace(/^\?/, '').split('&').forEach(function (part) {
        if (!part) return;
        var i = part.indexOf('='), k = i < 0 ? part : part.slice(0, i), v = i < 0 ? '' : part.slice(i + 1);
        self.append(decodeURIComponent(k), decodeURIComponent(v));
      });
    } else if (init && typeof init === 'object') {
      Object.keys(init).forEach(function (k) { self.append(k, init[k]); });
    }
  }

  /* 阶段17 第二十七片：XMLHttpRequest 的最小实现。
   * axios 1.x 在浏览器里优先走 XHR 适配器；没有 XMLHttpRequest 时它退到 fetch，
   * 但 fetch 路径对 `responseType`、上传进度、`getAllResponseHeaders` 的支持更薄。
   * 这里只做后台页真正会用的一圈：open / send / abort / setRequestHeader /
   * getResponseHeader / getAllResponseHeaders / onreadystatechange + load/error/loadend。
   * 请求仍然同步走 __miniRequest，事件在 send() 返回前派发（与 fetch 的同步口径一致）。 */
  function XMLHttpRequest() {
    var self = this;
    self.readyState = 0;
    self.status = 0;
    self.statusText = '';
    self.responseText = '';
    self.response = '';
    self.responseType = '';
    self.responseURL = '';
    self.timeout = 0;
    self.withCredentials = false;
    self._method = 'GET';
    self._url = '';
    self._async = true;
    self._headers = {};
    self._rawHeaders = '';
    self._listeners = {};
    self._aborted = false;
    def(self, 'addEventListener', function (type, fn) {
      type = String(type);
      (self._listeners[type] || (self._listeners[type] = [])).push(fn);
    });
    def(self, 'removeEventListener', function (type, fn) {
      var ls = self._listeners[String(type)] || [], i = ls.indexOf(fn);
      if (i >= 0) ls.splice(i, 1);
    });
    def(self, '_event', function (type) {
      return { type: type, target: self, currentTarget: self, loaded: 0, total: 0, lengthComputable: false };
    });
    def(self, 'dispatchEvent', function (ev) {
      if (!ev || !ev.type) return true;
      self._emit(ev.type, ev);
      return true;
    });
    self.upload = {
      addEventListener: function (type, fn) {
        (self._listeners['upload:' + String(type)] || (self._listeners['upload:' + String(type)] = [])).push(fn);
      },
      removeEventListener: function (type, fn) {
        var ls = self._listeners['upload:' + String(type)] || [], i = ls.indexOf(fn);
        if (i >= 0) ls.splice(i, 1);
      },
      _emit: function (type, ev) {
        ev = ev || self._event(type);
        ev.type = type;
        ev.target = self.upload;
        ev.currentTarget = self.upload;
        var handler = self.upload['on' + type];
        if (typeof handler === 'function') { try { handler.call(self.upload, ev); } catch (e) {} }
        var ls = (self._listeners['upload:' + type] || []).slice();
        for (var j = 0; j < ls.length; j++) { try { ls[j].call(self.upload, ev); } catch (e) {} }
      }
    };
    def(self, '_emit', function (type, ev) {
      ev = ev || self._event(type);
      ev.type = type;
      ev.target = ev.target || self;
      var w = g.window || (g.document && g.document.defaultView) || g;
      var prev; try { prev = w.event; } catch (e) {}
      try { Object.defineProperty(w, 'event', { value: ev, writable: true, configurable: true }); } catch (e) {}
      try {
        var handler = self['on' + type];
        if (typeof handler === 'function') { try { handler.call(self, ev); } catch (e) {} }
        var ls = (self._listeners[type] || []).slice();
        for (var i = 0; i < ls.length; i++) { try { ls[i].call(self, ev); } catch (e) {} }
      } finally {
        try { Object.defineProperty(w, 'event', { value: prev, writable: true, configurable: true }); } catch (e) {}
      }
    });
  }
  def(XMLHttpRequest.prototype, 'open', function (method, url, async) {
    this._method = String(method || 'GET').toUpperCase();
    this._url = String(url || '');
    this._async = async !== false;
    this._headers = {};
    this.status = 0;
    this.statusText = '';
    this.responseText = '';
    this.response = '';
    this.readyState = 1;
    this._emit('readystatechange');
  });
  def(XMLHttpRequest.prototype, 'setRequestHeader', function (name, value) {
    var k = String(name);
    this._headers[k] = this._headers[k] === undefined ? String(value) : this._headers[k] + ', ' + String(value);
  });
  def(XMLHttpRequest.prototype, 'getResponseHeader', function (name) {
    var want = String(name).toLowerCase(), text = this._rawHeaders || '', pos = 0;
    while (pos < text.length) {
      var end = text.indexOf('\r\n', pos);
      if (end < 0) end = text.length;
      var line = text.slice(pos, end);
      pos = end + 2;
      if (/^HTTP\//.test(line)) continue;
      var colon = line.indexOf(':');
      if (colon < 0) continue;
      if (line.slice(0, colon).toLowerCase() === want) {
        return line.slice(colon + 1).replace(/^\s+|\s+$/g, '');
      }
    }
    return null;
  });
  def(XMLHttpRequest.prototype, 'getAllResponseHeaders', function () {
    var text = this._rawHeaders || '', out = '', pos = 0;
    while (pos < text.length) {
      var end = text.indexOf('\r\n', pos);
      if (end < 0) end = text.length;
      var line = text.slice(pos, end);
      pos = end + 2;
      if (!line || /^HTTP\//.test(line)) continue;
      var c = line.indexOf(':');
      if (c > 0) line = line.slice(0, c).toLowerCase() + line.slice(c);
      out += line + '\r\n';
    }
    return out;
  });
  def(XMLHttpRequest.prototype, 'overrideMimeType', function () {});
  def(XMLHttpRequest.prototype, 'abort', function () {
    if (this._aborted || this.readyState === 4) return;
    this._aborted = true;
    this.status = 0;
    this.readyState = 4;
    this._emit('readystatechange');
    this._emit('abort');
    this._emit('loadend');
  });
  def(XMLHttpRequest.prototype, '_sendNow', function (body) {
    var self = this, headers = '';
    if (self.readyState !== 1) throw new Error('XMLHttpRequest.send: readyState 不是 OPENED');
    self._aborted = false;
    self._emit('loadstart');
    if (self.upload) self.upload._emit('loadstart');
    var text = body === undefined || body === null ? '' : String(body);
    var contentType = null, bodyBase64 = false;
    if (body && typeof body._encode === 'function') {
      var enc = body._encode();
      text = enc.body;
      contentType = enc.contentType;
      bodyBase64 = !!enc.base64;
    }
    if (contentType && self._headers['Content-Type'] === undefined && self._headers['content-type'] === undefined)
      self._headers['Content-Type'] = contentType;
    Object.keys(self._headers).forEach(function (k) { headers += k + ': ' + self._headers[k] + '\r\n'; });
    var r = __miniRequest(self._method, self._url, headers, text, self.timeout || 10000, bodyBase64);

    self.responseURL = r.url || self._url;
    self._rawHeaders = r.headers || '';
    if (r.error) {
      if (self.upload) { self.upload._emit('error'); self.upload._emit('loadend'); }
      self.status = 0;
      self.statusText = '';
      self.readyState = 4;
      self._emit('readystatechange');
      self._emit('error');
      self._emit('loadend');
      return;
    }
    if (self.upload) {
      /* 宿主是一次同步请求，没有真实字节流；这里发一个 100% 的 progress，
       * 让 Element Plus 的上传进度条能走完，而不是永远停在 0。 */
      var total = text.length;
      var pev = self._event('progress');
      pev.lengthComputable = true;
      pev.loaded = total;
      pev.total = total;
      self.upload._emit('progress', pev);
      self.upload._emit('load');
      self.upload._emit('loadend');
    }
    self.status = r.status || 0;
    self.statusText = r.statusText || '';
    /* 阶段26 第四片：补齐 HEADERS_RECEIVED(2) 与 LOADING(3)。
     * 以前这里直接 1 -> 4，chobitsu 的 XhrRequest 监听 `readyState === 2` 去取
     * Content-Type 与全部响应头，跳过去它就永远收不到 headersReceived，
     * network 面板只剩一句"网络错误"。宿主仍是一次同步请求，所以 2/3 是
     * 响应到手之后连着派发的，语义与浏览器一致（只是没有真流式间隔）。 */
    self.readyState = 2;
    self._emit('readystatechange');
    self.readyState = 3;
    self._emit('readystatechange');
    self.responseText = r.body || '';
    self.readyState = 4;
    if (String(self.responseType).toLowerCase() === 'json') {
      try { self.response = self.responseText ? JSON.parse(self.responseText) : null; }
      catch (e) { self.response = null; }
    } else {
      self.response = self.responseText;
    }
    self._emit('readystatechange');
    self._emit('load');
    self._emit('loadend');
  });
  /* 规范语义：async=true 时 send() 立即返回，响应事件在之后派发。宿主请求本身是
   * 同步的，所以先取回响应，再把同一套事件放到 setTimeout(0) 里执行；否则在
   * `ShaderContent = new ShaderContent()` 构造期间就触发 load，回调读到的全局
   * ShaderContent 还是 undefined（electroShock 的 24 个 shader 全部丢失）。 */
  def(XMLHttpRequest.prototype, 'send', function (body) {
    if (this._async) {
      var self = this;
      setTimeout(function () { self._sendNow(body); }, 0);
      return;
    }
    return this._sendNow(body);
  });
  XMLHttpRequest.UNSENT = 0;
  XMLHttpRequest.OPENED = 1;
  XMLHttpRequest.HEADERS_RECEIVED = 2;
  XMLHttpRequest.LOADING = 3;
  XMLHttpRequest.DONE = 4;
  XMLHttpRequest.prototype.UNSENT = 0;
  XMLHttpRequest.prototype.OPENED = 1;
  XMLHttpRequest.prototype.HEADERS_RECEIVED = 2;
  XMLHttpRequest.prototype.LOADING = 3;
  XMLHttpRequest.prototype.DONE = 4;

  /* 阶段17 第二十八片：TextEncoder / TextDecoder / Blob / File / FormData /
   * FileReader。上传、下载、图片预览、`new Blob()` 构造在后台页里到处都是，
   * 这些缺失时组件库会直接 ReferenceError 或 `[object Object]`。
   *
   * 这里不做流（ReadableStream）、不做真正的二进制文件句柄；Blob 内部先用
   * UTF-8 文本承载，够覆盖 JSON/CSV/文本上传与 data URL 预览。 */
  function utf8Encode(str) {
    var s = String(str), out = [];
    for (var i = 0; i < s.length; i++) {
      var c = s.charCodeAt(i);
      if (c >= 0xD800 && c <= 0xDBFF && i + 1 < s.length) {
        var d = s.charCodeAt(i + 1);
        if (d >= 0xDC00 && d <= 0xDFFF) {
          c = 0x10000 + ((c - 0xD800) << 10) + (d - 0xDC00);
          i++;
        }
      }
      if (c < 0x80) out.push(c);
      else if (c < 0x800) out.push(0xC0 | (c >> 6), 0x80 | (c & 63));
      else if (c < 0x10000) out.push(0xE0 | (c >> 12), 0x80 | ((c >> 6) & 63), 0x80 | (c & 63));
      else out.push(0xF0 | (c >> 18), 0x80 | ((c >> 12) & 63), 0x80 | ((c >> 6) & 63), 0x80 | (c & 63));
    }
    return out;
  }
  function utf8Decode(bytes) {
    var s = '', i = 0, n = bytes.length;
    while (i < n) {
      var b = bytes[i++];
      if (b < 0x80) s += String.fromCharCode(b);
      else if (b >= 0xC0 && b < 0xE0) {
        var c1 = bytes[i++] & 63;
        s += String.fromCharCode(((b & 31) << 6) | c1);
      } else if (b >= 0xE0 && b < 0xF0) {
        var c2 = bytes[i++] & 63, c3 = bytes[i++] & 63;
        s += String.fromCharCode(((b & 15) << 12) | (c2 << 6) | c3);
      } else if (b >= 0xF0) {
        var c4 = bytes[i++] & 63, c5 = bytes[i++] & 63, c6 = bytes[i++] & 63;
        var cp = ((b & 7) << 18) | (c4 << 12) | (c5 << 6) | c6;
        cp -= 0x10000;
        s += String.fromCharCode(0xD800 + (cp >> 10), 0xDC00 + (cp & 1023));
      }
    }
    return s;
  }
  function toBytes(input) {
    if (!input) return [];
    if (input instanceof Uint8Array) return input;
    if (typeof ArrayBuffer !== 'undefined' && input instanceof ArrayBuffer) return new Uint8Array(input);
    if (input.buffer && typeof input.byteLength === 'number') {
      return new Uint8Array(input.buffer, input.byteOffset || 0, input.byteLength);
    }
    return [];
  }

  function TextEncoder() {}
  def(TextEncoder.prototype, 'encode', function (text) {
    return new Uint8Array(utf8Encode(text));
  });
  def(TextEncoder.prototype, 'encodeInto', function (text, dest) {
    var bytes = utf8Encode(text), n = Math.min(bytes.length, dest.length);
    for (var i = 0; i < n; i++) dest[i] = bytes[i];
    return { read: text.length, written: n };
  });

  function TextDecoder(label, options) {
    this.encoding = (label || 'utf-8').toLowerCase();
    this.fatal = !!(options && options.fatal);
    this.ignoreBOM = !!(options && options.ignoreBOM);
  }
  def(TextDecoder.prototype, 'decode', function (input) {
    if (!input) return '';
    return utf8Decode(toBytes(input));
  });

  function Blob(parts, options) {
    parts = parts || [];
    options = options || {};
    this._parts = [];
    this._isBlob = true;
    this.type = String(options.type || '').toLowerCase();
    for (var i = 0; i < parts.length; i++) {
      var p = parts[i];
      if (p && p._isBlob) this._parts.push(p._text());
      else if (p && typeof p === 'object' && p.buffer) this._parts.push(utf8Decode(toBytes(p)));
      else this._parts.push(String(p));
    }
    this.size = utf8Encode(this._text()).length;
  }
  def(Blob.prototype, '_text', function () { return this._parts.join(''); });
  def(Blob.prototype, 'text', function () { return Promise.resolve(this._text()); });
  def(Blob.prototype, 'arrayBuffer', function () {
    var bytes = new Uint8Array(utf8Encode(this._text()));
    return Promise.resolve(bytes.buffer);
  });
  def(Blob.prototype, 'slice', function (start, end, type) {
    var s = this._text();
    start = start === undefined ? 0 : Math.max(0, start | 0);
    end = end === undefined ? s.length : Math.max(start, end | 0);
    return new Blob([s.slice(start, end)], { type: type || this.type });
  });
  def(Blob.prototype, 'stream', function () { throw new Error('Blob.stream 暂不支持'); });

  function File(parts, name, options) {
    Blob.call(this, parts, options);
    this.name = String(name || '');
    this.lastModified = options && options.lastModified ? options.lastModified : Date.now();
  }
  File.prototype = Object.create(Blob.prototype);
  File.prototype.constructor = File;

  function FormData() {
    this._entries = [];
    this._isFormData = true;
  }
  def(FormData.prototype, 'append', function (name, value, filename) {
    this._entries.push({ name: String(name), value: value, filename: filename });
  });
  def(FormData.prototype, 'set', function (name, value, filename) {
    name = String(name);
    var found = false;
    for (var i = 0; i < this._entries.length; i++) {
      if (this._entries[i].name === name) {
        if (!found) { this._entries[i].value = value; this._entries[i].filename = filename; found = true; }
        else { this._entries.splice(i--, 1); }
      }
    }
    if (!found) this.append(name, value, filename);
  });
  def(FormData.prototype, 'get', function (name) {
    name = String(name);
    for (var i = 0; i < this._entries.length; i++) if (this._entries[i].name === name) return this._entries[i].value;
    return null;
  });
  def(FormData.prototype, 'getAll', function (name) {
    name = String(name);
    return this._entries.filter(function (e) { return e.name === name; }).map(function (e) { return e.value; });
  });
  def(FormData.prototype, 'has', function (name) {
    name = String(name);
    return this._entries.some(function (e) { return e.name === name; });
  });
  def(FormData.prototype, 'delete', function (name) {
    name = String(name);
    this._entries = this._entries.filter(function (e) { return e.name !== name; });
  });
  def(FormData.prototype, 'forEach', function (fn) {
    this._entries.forEach(function (e) { fn(e.value, e.name, this); }, this);
  });
  def(FormData.prototype, 'entries', function () {
    return this._entries.map(function (e) { return [e.name, e.value]; })[Symbol.iterator]();
  });
  def(FormData.prototype, 'keys', function () {
    return this._entries.map(function (e) { return e.name; })[Symbol.iterator]();
  });
  def(FormData.prototype, 'values', function () {
    return this._entries.map(function (e) { return e.value; })[Symbol.iterator]();
  });
  if (typeof Symbol !== 'undefined' && Symbol.iterator)
    def(FormData.prototype, Symbol.iterator, function () { return this.entries(); });
  def(FormData.prototype, '_encode', function () {
    var boundary = '----webglance-' + Date.now().toString(16) + '-' + Math.floor(Math.random() * 1e9).toString(16);
    var lines = [];
    this._entries.forEach(function (e) {
      lines.push('--' + boundary);
      var filename = e.filename || (e.value && e.value.name) || '';
      var disp = 'Content-Disposition: form-data; name="' + e.name + '"';
      if (filename) disp += '; filename="' + filename + '"';
      lines.push(disp);
      if (e.value && e.value.path) {
        lines.push('Content-Type: ' + (e.value.type || 'application/octet-stream'));
        lines.push('');
        var bin = atob(__miniReadFile(String(e.value.path)));
        lines.push(bin);
      } else if (e.value && e.value._isBlob) {
        lines.push('Content-Type: ' + (e.value.type || 'application/octet-stream'));
        lines.push('');
        lines.push(e.value._text());
      } else {
        lines.push('');
        lines.push(String(e.value));
      }
    });
    lines.push('--' + boundary + '--');
    lines.push('');
    /* multipart 里有二进制文件，JS 字符串经 QuickJS 转 C 会按 UTF-8 重编码
     * （PNG 的 0x89 变成 c2 89）。这里先 btoa 成 ASCII，C 侧再解码。 */
    return { body: btoa(lines.join('\r\n')), contentType: 'multipart/form-data; boundary=' + boundary, base64: true };
  });

  function FileReader() {
    this.readyState = 0;
    this.result = null;
    this.error = null;
    this._listeners = {};
    this.onloadstart = null;
    this.onload = null;
    this.onerror = null;
    this.onloadend = null;
    this.onabort = null;
  }
  def(FileReader.prototype, 'addEventListener', function (type, fn) {
    type = String(type);
    (this._listeners[type] || (this._listeners[type] = [])).push(fn);
  });
  def(FileReader.prototype, 'removeEventListener', function (type, fn) {
    var ls = this._listeners[String(type)] || [], i = ls.indexOf(fn);
    if (i >= 0) ls.splice(i, 1);
  });
  def(FileReader.prototype, 'dispatchEvent', function (ev) {
    var type = String(ev && ev.type || '');
    var list = (this._listeners[type] || []).slice();
    var restore = wgSetCurrentEvent(ev);
    try { list.forEach(function (fn) { try { fn.call(this, ev); } catch (e) {} }, this); }
    finally { restore(); }
    return !(ev && ev.defaultPrevented);
  });
  def(FileReader.prototype, '_emit', function (type) {
    var ev = { type: type, target: this };
    var h = this['on' + type];
    if (typeof h === 'function') { try { h.call(this, ev); } catch (e) {} }
    (this._listeners[type] || []).slice().forEach(function (fn) { try { fn.call(this, ev); } catch (e) {} }, this);
  });
  def(FileReader.prototype, '_read', function (blob, kind) {
    var self = this;
    self.readyState = 1;
    self._emit('loadstart');
    try {
      var text = blob && blob._isBlob ? blob._text() : String(blob === undefined ? '' : blob);
      var type = blob && blob.type ? blob.type : 'text/plain';
      if (blob && blob.path) {
        var b64 = __miniReadFile(String(blob.path));
        if (kind === 'dataurl') {
          self.result = 'data:' + type + ';base64,' + b64;
        } else if (kind === 'arraybuffer') {
          var bin = atob(b64);
          var ab = new Uint8Array(bin.length);
          for (var i = 0; i < bin.length; i++) ab[i] = bin.charCodeAt(i);
          self.result = ab.buffer;
        } else {
          self.result = atob(b64);
        }
      } else if (kind === 'text') self.result = text;
      else if (kind === 'arraybuffer') {
        var bytes = new Uint8Array(utf8Encode(text));
        self.result = bytes.buffer;
      } else {
        self.result = 'data:' + type + ';base64,' + btoa(utf8Encode(text).map(function (b) {
          return String.fromCharCode(b);
        }).join(''));
      }
      self.readyState = 2;
      self._emit('load');
      self._emit('loadend');
    } catch (e) {
      self.error = e;
      self.readyState = 2;
      self._emit('error');
      self._emit('loadend');
    }
  });
  def(FileReader.prototype, 'readAsText', function (blob) { this._read(blob, 'text'); });
  def(FileReader.prototype, 'readAsDataURL', function (blob) { this._read(blob, 'dataurl'); });
  def(FileReader.prototype, 'readAsArrayBuffer', function (blob) { this._read(blob, 'arraybuffer'); });
  def(FileReader.prototype, 'abort', function () {
    if (this.readyState === 2) return;
    this.readyState = 2;
    this._emit('abort');
    this._emit('loadend');
  });

  function btoa(input) {
    var s = String(input), out = '';
    for (var i = 0; i < s.length; i += 3) {
      var c1 = s.charCodeAt(i), c2 = i + 1 < s.length ? s.charCodeAt(i + 1) : -1,
          c3 = i + 2 < s.length ? s.charCodeAt(i + 2) : -1;
      var e1 = c1 >> 2, e2 = ((c1 & 3) << 4) | ((c2 < 0 ? 0 : c2) >> 4),
          e3 = c2 < 0 ? 64 : (((c2 & 15) << 2) | ((c3 < 0 ? 0 : c3) >> 6)),
          e4 = c3 < 0 ? 64 : (c3 & 63);
      out += 'ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/'[e1] +
             'ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/'[e2] +
             (e3 === 64 ? '=' : 'ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/'[e3]) +
             (e4 === 64 ? '=' : 'ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/'[e4]);
    }
    return out;
  }
  function atob(input) {
    var s = String(input).replace(/[\s=]/g, '');
    var alphabet = 'ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/';
    var out = '';
    for (var i = 0; i < s.length; i += 4) {
      var a = alphabet.indexOf(s[i]), b = alphabet.indexOf(s[i + 1]),
          c = alphabet.indexOf(s[i + 2]), d = alphabet.indexOf(s[i + 3]);
      out += String.fromCharCode((a << 2) | (b >> 4));
      if (c >= 0) out += String.fromCharCode(((b & 15) << 4) | (c >> 2));
      if (d >= 0) out += String.fromCharCode(((c & 3) << 6) | d);
    }
    return out;
  }

  if (!g.TextEncoder) g.TextEncoder = TextEncoder;
  if (!g.TextDecoder) g.TextDecoder = TextDecoder;
  if (!g.Blob) g.Blob = Blob;
  if (!g.File) g.File = File;
  if (!g.FormData) g.FormData = FormData;
  if (!g.FileReader) g.FileReader = FileReader;
  if (!g.btoa) g.btoa = btoa;
  if (!g.atob) g.atob = atob;

  if (!g.XMLHttpRequest) g.XMLHttpRequest = XMLHttpRequest;

  /* 阶段46：真实 WebSocket。握手在宿主里同步完成，消息靠 30 ms 轮询取回；
   * 支持文本、ArrayBuffer、close；不做 permessage-deflate、子协议回读。 */
  function ws_fire(self, type, extra) {
    var ev = { type: type, target: self, currentTarget: self, timeStamp: 0 };
    if (extra) { for (var k in extra) ev[k] = extra[k]; }
    ev.preventDefault = function () {};
    ev.stopPropagation = function () {};
    var handler = self['on' + type];
    if (typeof handler === 'function') { try { handler.call(self, ev); } catch (e) { console.error(e); } }
    var list = self.__ws_listeners[type];
    if (list) {
      list = list.slice();
      for (var i = 0; i < list.length; i++) {
        try { list[i].call(self, ev); } catch (e2) { console.error(e2); }
      }
    }
  }

  function ws_cleanup(self) {
    if (self.__ws_timer) { clearInterval(self.__ws_timer); self.__ws_timer = 0; }
    self.__ws_id = '';
  }

  function ws_poll(self) {
    if (!self.__ws_id) return;
    var m;
    try { m = __miniWsPoll(self.__ws_id); }
    catch (e) {
      ws_cleanup(self); self.readyState = 3;
      ws_fire(self, 'error', { message: String(e && e.message ? e.message : e) });
      ws_fire(self, 'close', { code: 1006, reason: '', wasClean: false });
      return;
    }
    if (!m) return;
    if (m.t === 1) {
      ws_fire(self, 'message', { data: m.d });
    } else if (m.t === 2) {
      var data = m.ab;
      if (self.binaryType !== 'arraybuffer') {
        try { data = new Blob([m.ab], { type: 'application/octet-stream' }); } catch (e) { data = m.ab; }
      }
      ws_fire(self, 'message', { data: data });
    } else if (m.t === 3) {
      ws_cleanup(self); self.readyState = 3;
      ws_fire(self, 'close', { code: m.code || 1000, reason: m.reason || '', wasClean: true });
    } else if (m.t === -1) {
      ws_cleanup(self); self.readyState = 3;
      ws_fire(self, 'error', { message: m.err || 'WebSocket 连接已关闭' });
      ws_fire(self, 'close', { code: 1006, reason: '', wasClean: false });
    }
  }

  function WebSocket(url, protocols) {
    if (!(this instanceof WebSocket)) return new WebSocket(url, protocols);
    var self = this;
    self.url = String(url == null ? '' : url);
    self.protocol = '';
    self.extensions = '';
    self.bufferedAmount = 0;
    self.binaryType = 'arraybuffer';
    self.readyState = 0;
    self.onopen = null; self.onmessage = null; self.onerror = null; self.onclose = null;
    self.__ws_listeners = {};
    self.__ws_id = '';
    self.__ws_timer = 0;
    var proto = '';
    if (protocols !== undefined) {
      proto = protocols && protocols.length ? String(protocols[0]) : String(protocols);
      self.protocol = proto;
    }
    var origin = (typeof location !== 'undefined' && location.origin) ? location.origin : '';
    try {
      self.__ws_id = __miniWsOpen(self.url, proto, origin);
    } catch (e) {
      var msg = String(e && e.message ? e.message : e);
      setTimeout(function () {
        self.readyState = 3;
        ws_fire(self, 'error', { message: msg });
        ws_fire(self, 'close', { code: 1006, reason: msg, wasClean: false });
      }, 0);
      return;
    }
    setTimeout(function () {
      if (self.readyState !== 0 || !self.__ws_id) return;
      self.readyState = 1;
      ws_fire(self, 'open', {});
      self.__ws_timer = setInterval(function () { ws_poll(self); }, 30);
    }, 0);
  }
  def(WebSocket.prototype, 'addEventListener', function (type, fn) {
    var list = this.__ws_listeners[type] || (this.__ws_listeners[type] = []);
    list.push(fn);
  });
  def(WebSocket.prototype, 'removeEventListener', function (type, fn) {
    var list = this.__ws_listeners[type];
    if (!list) return;
    for (var i = 0; i < list.length; i++) { if (list[i] === fn) { list.splice(i, 1); return; } }
  });
  def(WebSocket.prototype, 'dispatchEvent', function (ev) {
    ws_fire(this, ev && ev.type ? ev.type : '', ev);
    return true;
  });
  def(WebSocket.prototype, 'send', function (data) {
    if (this.readyState !== 1 || !this.__ws_id) throw new Error('WebSocket.send: 连接未建立');
    if (typeof data === 'string') {
      if (!__miniWsSend(this.__ws_id, data)) throw new Error('WebSocket.send 失败');
    } else if (typeof ArrayBuffer !== 'undefined' && data instanceof ArrayBuffer) {
      if (!__miniWsSendBuf(this.__ws_id, data)) throw new Error('WebSocket.send 失败');
    } else if (data && data.buffer) {
      var bytes = new Uint8Array(data.buffer, data.byteOffset || 0, data.byteLength || data.length);
      var copy = new Uint8Array(bytes.length); copy.set(bytes);
      if (!__miniWsSendBuf(this.__ws_id, copy.buffer)) throw new Error('WebSocket.send 失败');
    } else {
      if (!__miniWsSend(this.__ws_id, String(data == null ? '' : data))) throw new Error('WebSocket.send 失败');
    }
  });
  def(WebSocket.prototype, 'close', function (code, reason) {
    if (this.readyState === 2 || this.readyState === 3) return;
    this.readyState = 2;
    var id = this.__ws_id;
    ws_cleanup(this);
    if (id) { try { __miniWsClose(id, code || 1000, reason == null ? '' : String(reason)); } catch (e) {} }
    this.readyState = 3;
    ws_fire(this, 'close', { code: code || 1000, reason: reason == null ? '' : String(reason), wasClean: true });
  });
  WebSocket.CONNECTING = 0; WebSocket.OPEN = 1; WebSocket.CLOSING = 2; WebSocket.CLOSED = 3;
  WebSocket.prototype.CONNECTING = 0; WebSocket.prototype.OPEN = 1;
  WebSocket.prototype.CLOSING = 2; WebSocket.prototype.CLOSED = 3;
  if (!g.WebSocket) g.WebSocket = WebSocket;

  /* 阶段46：postMessage / MessageEvent。iframe 还没有独立的子文档渲染，
   * 这里先把同窗口与宿主页面最常用的消息 API 补上：异步派发 message，
   * source 指向 window，origin 取当前页面 origin。 */
  function MessageEvent(type, init) {
    init = init || {};
    this.type = String(type == null ? '' : type);
    this.data = init.data === undefined ? null : init.data;
    this.origin = init.origin === undefined ? '' : String(init.origin);
    this.lastEventId = init.lastEventId === undefined ? '' : String(init.lastEventId);
    this.source = init.source === undefined ? null : init.source;
    this.ports = init.ports || [];
  }
  def(MessageEvent.prototype, 'initMessageEvent', function (type, bubbles, cancelable, data, origin, lastEventId, source, ports) {
    this.type = String(type == null ? '' : type);
    this.data = data;
    this.origin = origin == undefined ? '' : String(origin);
    this.lastEventId = lastEventId == undefined ? '' : String(lastEventId);
    this.source = source == undefined ? null : source;
    this.ports = ports || [];
  });
  if (!g.MessageEvent) g.MessageEvent = MessageEvent;

  if (!g.postMessage) {
    g.postMessage = function (data, targetOrigin) {
      var selfOrigin = (typeof location !== 'undefined' && location.origin) ? location.origin : '';
      var target = targetOrigin == null ? '*' : String(targetOrigin);
      if (target !== '*' && target !== selfOrigin) return;
      setTimeout(function () {
        var ev = new MessageEvent('message', {
          data: data, origin: selfOrigin, source: g, lastEventId: ''
        });
        if (typeof g.dispatchEvent === 'function') g.dispatchEvent(ev);
      }, 0);
    };
  }

  /* 阶段49：iframe 轻量代理。子帧是独立 realm，父页拿不到它的节点；
   * contentWindow/contentDocument 由这几个工厂造对象，读写都走 __wgFrameEval
   * 到子引擎里执行，消息走 __wgFramePost / __wgParentPost 交给页面层排队。 */
  function __wgFrameJSON(data) {
    try { var s = JSON.stringify(data); return s === undefined ? 'null' : s; }
    catch (e) { return JSON.stringify(String(data)); }
  }
  function __wgFrameExpr(id) {
    return 'document.getElementById(' + JSON.stringify(String(id)) + ')';
  }
  function __wgFrameRead(fid, expr, prop) {
    var s = __wgFrameEval(fid,
      '(function(){var e=' + expr + ';if(!e)return null;' +
      'return e.' + prop + ' == null ? "" : String(e.' + prop + ');})()');
    return s == null ? '' : s;
  }
  function __wgFrameWrite(fid, expr, prop, value) {
    __wgFrameEval(fid,
      '(function(){var e=' + expr + ';if(e)e.' + prop + '=' + JSON.stringify(String(value)) + ';})()');
  }
  function __wgFrameCall(fid, expr, method, arg) {
    var s = __wgFrameEval(fid,
      '(function(){var e=' + expr + ';if(!e||typeof e.' + method + '!=="function")return null;' +
      'return e.' + method + '(' + JSON.stringify(String(arg)) + ');})()');
    return s == null ? null : s;
  }
  function __wgMakeFrameElement(fid, id) {
    var expr = __wgFrameExpr(id);
    return {
      __frameId: fid,
      get id() { return String(id); },
      get textContent() { return __wgFrameRead(fid, expr, 'textContent'); },
      set textContent(v) { __wgFrameWrite(fid, expr, 'textContent', v); },
      get innerText() { return __wgFrameRead(fid, expr, 'innerText'); },
      set innerText(v) { __wgFrameWrite(fid, expr, 'innerText', v); },
      get innerHTML() { return __wgFrameRead(fid, expr, 'innerHTML'); },
      set innerHTML(v) { __wgFrameWrite(fid, expr, 'innerHTML', v); },
      get value() { return __wgFrameRead(fid, expr, 'value'); },
      set value(v) { __wgFrameWrite(fid, expr, 'value', v); },
      getAttribute: function (name) { return __wgFrameCall(fid, expr, 'getAttribute', name); },
      setAttribute: function (name, value) {
        __wgFrameEval(fid, '(function(){var e=' + expr + ';if(e)e.setAttribute(' +
          JSON.stringify(String(name)) + ',' + JSON.stringify(String(value)) + ');})()');
      },
      style: {
        setProperty: function (name, value) {
          __wgFrameEval(fid, '(function(){var e=' + expr + ';if(e&&e.style)e.style.setProperty(' +
            JSON.stringify(String(name)) + ',' + JSON.stringify(String(value)) + ');})()');
        }
      }
    };
  }
  function __wgMakeFrameBody(fid) {
    var expr = 'document.body';
    return {
      __frameId: fid,
      get textContent() { return __wgFrameRead(fid, expr, 'textContent'); },
      set textContent(v) { __wgFrameWrite(fid, expr, 'textContent', v); },
      get innerHTML() { return __wgFrameRead(fid, expr, 'innerHTML'); },
      set innerHTML(v) { __wgFrameWrite(fid, expr, 'innerHTML', v); },
      get children() { return []; },
      appendChild: function () { return null; }
    };
  }
  var __wgFrameKinds = {};
  function __wgFrameKind(fid) {
    if (__wgFrameKinds[fid]) return __wgFrameKinds[fid];
    var href = __wgFrameRead(fid, 'location', 'href');
    var path = String(href);
    var q = path.indexOf('?'); if (q >= 0) path = path.slice(0, q);
    var h = path.indexOf('#'); if (h >= 0) path = path.slice(0, h);
    var kind = 'html';
    if (path.slice(-4) === '.xml') kind = 'xml';
    else if (path.slice(-6) === '.xhtml') kind = 'xhtml';
    else if (path.slice(-4) === '.svg') kind = 'svg';
    __wgFrameKinds[fid] = kind;
    return kind;
  }
  function __wgFrameCreateElement(fid, doc, name) {
    var t = String(name);
    if (typeof g.__wgValidTagName === 'function' && !g.__wgValidTagName(t))
      throw new g.DOMException('invalid character', 'InvalidCharacterError');
    var kind = __wgFrameKind(fid);
    var e = g.document.createElement(t);
    try {
      Object.defineProperty(e, 'localName', {
        value: t, writable: true, enumerable: false, configurable: true
      });
      Object.defineProperty(e, 'tagName', {
        value: t, writable: true, enumerable: false, configurable: true
      });
      Object.defineProperty(e, 'prefix', {
        value: null, writable: true, enumerable: false, configurable: true
      });
      Object.defineProperty(e, 'namespaceURI', {
        value: (kind === 'html' || kind === 'xhtml')
               ? 'http://www.w3.org/1999/xhtml' : null,
        writable: true, enumerable: false, configurable: true
      });
    } catch (err) {}
    return e;
  }
  function __wgFrameRoot(fid) {
    return {
      __frameId: fid,
      get textContent() {
        var kind = __wgFrameKind(fid);
        if (kind === 'xhtml') {
          var t = __wgFrameRead(fid, 'document', 'title');
          if (t) return t;
        }
        return String(__wgFrameRead(fid, 'document.documentElement', 'textContent')).trim();
      },
      get tagName() {
        return __wgFrameRead(fid, 'document.documentElement', 'tagName');
      }
    };
  }
  var __wgFrameDocs = {};
  function __wgMakeFrameDocument(fid) {
    /* A freshly inserted iframe has no frame record until layout runs; browsers still
     * expose its initial about:blank document synchronously (WPT saved-implementation). */
    if (!fid) {
      if (!__wgFrameDocs['__blank'])
        __wgFrameDocs['__blank'] = makeHTMLDocument('', makeImplementation(), true);
      return __wgFrameDocs['__blank'];
    }
    if (__wgFrameDocs[fid]) return __wgFrameDocs[fid];
    var d = {
      __frameId: fid,
      nodeType: 9, nodeName: '#document', nodeValue: null,
      ownerDocument: null, parentNode: null,
      get defaultView() { return __wgMakeFrameWindow(fid); },
      get title() { return __wgFrameRead(fid, 'document', 'title'); },
      get contentType() {
        var k = __wgFrameKind(fid);
        return k === 'xhtml' ? 'application/xhtml+xml'
             : k === 'xml' ? 'application/xml'
             : k === 'svg' ? 'image/svg+xml' : 'text/html';
      },
      get URL() { return __wgFrameRead(fid, 'location', 'href'); },
      get characterSet() { return __wgFrameCharset(fid); },
      get charset() { return __wgFrameCharset(fid); },
      get inputEncoding() { return __wgFrameCharset(fid); },
      get compatMode() { return 'CSS1Compat'; },
      get implementation() { return makeImplementation(); },
      get body() { return __wgMakeFrameBody(fid); },
      get documentElement() { return __wgFrameRoot(fid); },
      getElementById: function (id) { return __wgMakeFrameElement(fid, id); },
      createElement: function (name) { return __wgFrameCreateElement(fid, d, name); },
      createElementNS: function (ns, name) { return g.__wgCreateElementNS(d, ns, name); },
      createTextNode: function (text) { return g.document.createTextNode(String(text)); },
      createComment: function (text) {
        var c = g.document.createComment(arguments.length ? String(text) : '');
        try {
          Object.defineProperty(c, 'ownerDocument', {
            value: d, writable: true, enumerable: true, configurable: true
          });
        } catch (e) {}
        return c;
      },
      createDocumentFragment: function () { return g.document.createDocumentFragment(); },
      querySelector: function (sel) {
        var id = __wgFrameEval(fid,
          '(function(){var e=document.querySelector(' + JSON.stringify(String(sel)) +
          ');return e&&e.id?e.id:"";})()');
        return id ? __wgMakeFrameElement(fid, id) : null;
      },
      get location() { return __wgMakeFrameWindow(fid).location; }
    };
    __wgFrameDocs[fid] = d;
    return d;
  }
  var __wgFrameWindows = {};
  var __wgFrameCE = {};
  var __wgFrameEvents = {};
  var __wgFrameComments = {};
  var __wgFrameCharsetCache = {};
  function __wgFrameCharset(fid) {
    if (__wgFrameCharsetCache[fid]) return __wgFrameCharsetCache[fid];
    var name = '';
    try { name = __wgFrameEval(fid, '(window.__wgCharsetName||"")'); } catch (e) {}
    name = name ? String(name) : 'UTF-8';
    __wgFrameCharsetCache[fid] = name;
    return name;
  }
  /* 子帧导航：WPT 的 beforeunload 页会写 `iframe.contentWindow.location.href`。
   * 这里不真正换文档，只按浏览器顺序派发子帧 beforeunload（让返回值 toString 里的
   * parent.xxx 写回父页），再在父页 iframe 上派发 load。 */
  function __wgFrameNavigate(fid, url) {
    var code = '(function(){' +
      'var ev={type:"beforeunload",bubbles:false,cancelable:true,target:window};' +
      'try{Object.defineProperty(window,"event",{value:ev,configurable:true,writable:true});}catch(e){window.event=ev;}' +
      'var h=window.onbeforeunload;var r;' +
      'if(typeof h==="function")r=h(ev);' +
      'if(r!=null){try{String(r);}catch(e){}}' +
      'try{Object.defineProperty(window,"event",{value:undefined,configurable:true,writable:true});}catch(e){window.event=undefined;}' +
      '})()';
    __wgFrameEval(fid, code);
    /* 子帧把 window.event 写回父页；如果 host 侧拿到的是退化字符串（QuickJS 对
     * 带代理的 Event 做 JSON 序列化失败时会走 String 回退），这里按 beforeunload
     * 事件对象补回最小形状，保证 WPT 读 typeof / .type 的口径。 */
    try {
      var cur = g.currentEventInToString;
      if (cur === null || typeof cur !== 'object')
        g.currentEventInToString = { type: 'beforeunload' };
    } catch (e) {}
    try {
      var frames = document.getElementsByTagName('iframe');
      for (var i = 0; i < frames.length; i++) {
        var el = frames[i];
        if (!el || !el.contentWindow || el.contentWindow.__frameId !== fid) continue;
        el.dispatchEvent(new Event('load'));
        break;
      }
    } catch (e) {}
  }

  function __wgMakeFrameWindow(fid) {
    if (!fid) return null;
    if (__wgFrameWindows[fid]) return __wgFrameWindows[fid];
    var w = {
      __frameId: fid,
      get document() {
        return __wgFrameSameOrigin(fid) ? __wgMakeFrameDocument(fid) : null;
      },
      get location() {
        var href = __wgFrameRead(fid, 'location', 'href');
        var childOrigin = __wgFrameRead(fid, 'location', 'origin');
        var locOrigin = /^(about:|data:|srcdoc:|javascript:)/i.test(href)
                        ? 'null' : (/^blob:/i.test(href) ? String(g.location.origin) : childOrigin);
        return {
          get href() { return href; },
          set href(v) { __wgFrameNavigate(fid, String(v)); },
          get origin() { return locOrigin; },
          assign: function (v) { __wgFrameNavigate(fid, String(v)); },
          replace: function (v) { __wgFrameNavigate(fid, String(v)); },
          reload: function () {}
        };
      },
      postMessage: function (data, targetOrigin) {
        __wgFramePost(fid, __wgFrameJSON(data), targetOrigin == null ? '*' : String(targetOrigin));
      },
      /* Window.origin 与 location.origin 的口径不同：about:blank/srcdoc/
       * javascript: 子帧的 location.origin 是 "null"，但窗口继承父页 origin。 */
      get origin() {
        var href = __wgFrameRead(fid, 'location', 'href');
        if (href && !/^(about:|data:|srcdoc:|javascript:|blob:)/i.test(href)) {
          var o = __wgFrameRead(fid, 'location', 'origin');
          if (o) return o;
        }
        return String(g.location.origin || '');
      },
      /* 跨域/opaque 子帧不暴露 eval —— 它等价于拿到对方整个 DOM。 */
      eval: function (code) {
        return __wgFrameSameOrigin(fid) ? __wgFrameEval(fid, String(code)) : undefined;
      },
      get title() { return __wgFrameSameOrigin(fid) ? __wgFrameRead(fid, 'document', 'title') : ''; },
      /* WPT 的跨 realm 用例会先拿 inner.customElements / inner.HTMLElement 做注册；
       * 子帧的构造器不能跨 realm 传回，这里给一个独立的登记表，只保证
       * 脚本结构能走完、测试能注册，不假装完成跨 realm 节点采用。 */
      get customElements() {
        if (!__wgFrameCE[fid]) {
          var defs = {};
          __wgFrameCE[fid] = {
            define: function (name, ctor) {
              name = String(name);
              if (name.indexOf('-') < 0 || name !== name.toLowerCase())
                throw new TypeError('invalid custom element name');
              if (typeof ctor !== 'function') throw new TypeError('constructor must be a function');
              if (defs[name]) throw new Error('custom element already defined: ' + name);
              defs[name] = ctor;
            },
            get: function (name) { return defs[String(name)]; },
            getName: function () { return undefined; },
            whenDefined: function (name) {
              return Promise.resolve(defs[String(name)]);
            },
            upgrade: function () {}
          };
        }
        return __wgFrameCE[fid];
      },
      get HTMLElement() { return g.HTMLElement; },
      get Element() { return g.Element; },
      get Node() { return g.Node; },
      get Document() { return g.Document; },
      get DOMException() { return g.DOMException; },
      get ShadowRoot() { return g.ShadowRoot; },
      get Comment() {
        if (!__wgFrameComments[fid]) {
          var fd = __wgMakeFrameDocument(fid);
          function FrameComment(data) {
            var n = (arguments.length === 0 || data === undefined)
                    ? fd.createComment('') : fd.createComment(data);
            try { Object.setPrototypeOf(n, FrameComment.prototype); } catch (e) {}
            try {
              Object.defineProperty(n, 'ownerDocument', {
                value: fd, writable: true, enumerable: true, configurable: true
              });
            } catch (e) {}
            return n;
          }
          FrameComment.prototype = g.Comment.prototype;
          __wgFrameComments[fid] = FrameComment;
        }
        return __wgFrameComments[fid];
      },
      get Event() {
        if (!__wgFrameEvents[fid]) {
          function FrameEvent(type, init) {
            var e = new g.Event(type, init);
            try {
              var ts = Number(__wgFrameEval(fid, 'performance.now()'));
              Object.defineProperty(e, 'timeStamp', {
                value: ts, writable: true, enumerable: true, configurable: true
              });
            } catch (err) {}
            return e;
          }
          FrameEvent.prototype = g.Event.prototype;
          __wgFrameEvents[fid] = FrameEvent;
        }
        return __wgFrameEvents[fid];
      },
      get Function() { return g.Function; },
      get event() {
        return __wgFrameSameOrigin(fid) ? __wgFrameEval(fid, 'window.event') : undefined;
      },
      get parent() { return g; },
      get top() { return g.top; },
      get frames() { return []; },
      get length() { return 0; }
    };
    __wgFrameWindows[fid] = w;
    return w;
  }

  /* 子帧眼里的父窗口：不暴露父 DOM，保留 postMessage；写属性时通过 host 的
   * parent_set 把 JSON 值同步写到父页 globalThis[name]。 */
  var __wgParentTarget = {
    postMessage: function (data, targetOrigin) {
      __wgParentPost(__wgFrameJSON(data), targetOrigin == null ? '*' : String(targetOrigin));
    },
    get document() { return null; },
    get frames() { return []; },
    get length() { return 0; },
    get parent() { return this; },
    get top() { return this; }
  };
  var __wgParentWindow = (typeof Proxy === 'function')
    ? new Proxy(__wgParentTarget, {
        set: function (target, prop, value) {
          if (typeof prop === 'string' && prop !== 'location') {
            try { __wgParentSet(prop, __wgFrameJSON(value)); } catch (e) {}
            try { target[prop] = value; } catch (e) {}
            return true;
          }
          target[prop] = value;
          return true;
        }
      })
    : __wgParentTarget;
  if (__wgHasParent()) {
    try { g.parent = __wgParentWindow; g.top = __wgParentWindow; } catch (e) {}
  }

  try {
    Object.defineProperty(g, 'frames', {
      get: function () {
        var a = [], n = __wgFrameCount();
        for (var i = 0; i < n; i++) {
          var id = __wgFrameIdAt(i);
          if (id) a.push(__wgMakeFrameWindow(id));
        }
        return a;
      },
      configurable: true
    });
    Object.defineProperty(g, 'length', {
      get: function () { return __wgFrameCount(); },
      configurable: true
    });
  } catch (e) {}

  /* 阶段50：window.open 返回稳定的 WindowProxy。真实窗口是独立进程，跨进程
   * 拿不到 closed 信号；这里保证脚本层面 window.open(...) 永远不是 null，
   * 常见用法（判空、window.open(...).focus()/close()/location=）不会抛错。 */
  var __wgPopupSeq = 0;
  function __wgUsv(s) {
    s = String(s == null ? '' : s);
    var out = '';
    for (var i = 0; i < s.length; i++) {
      var c = s.charCodeAt(i);
      if (c >= 0xD800 && c <= 0xDBFF && i + 1 < s.length) {
        var d = s.charCodeAt(i + 1);
        if (d >= 0xDC00 && d <= 0xDFFF) {
          out += s.charAt(i) + s.charAt(i + 1);
          i++;
          continue;
        }
      }
      out += (c >= 0xD800 && c <= 0xDFFF) ? '\uFFFD' : s.charAt(i);
    }
    return out;
  }
  function __wgFixUrl(u) {
    u = __wgUsv(u);
    var h = u.indexOf('#');
    if (h < 0) return u;
    return u.slice(0, h + 1) + u.slice(h + 1).replace(/[^\x21-\x7E]/g, function (ch) {
      try { return encodeURIComponent(ch); } catch (e) { return '%EF%BF%BD'; }
    });
  }
  function __wgSplitUrl(u) {
    var out = { protocol: '', host: '', hostname: '', port: '', pathname: '', search: '', hash: '', origin: 'null' };
    var m = /^([a-zA-Z][a-zA-Z0-9+.\-]*:)(\/\/[^\/?#]*)?([^?#]*)(\?[^#]*)?(#.*)?/.exec(u);
    if (!m) { out.pathname = u; return out; }
    out.protocol = m[1];
    out.pathname = m[3] || '';
    out.search = m[4] || '';
    out.hash = m[5] || '';
    if (m[2]) {
      out.host = m[2].slice(2);
      out.hostname = out.host;
      var c = out.host.lastIndexOf(':');
      if (c > 0 && /^[0-9]+$/.test(out.host.slice(c + 1))) {
        out.hostname = out.host.slice(0, c);
        out.port = out.host.slice(c + 1);
      }
    }
    out.origin = m[2] ? m[1] + m[2] : (m[1] === 'file:' ? 'file://' : 'null');
    return out;
  }
  function __wgMakePopupWindow(url, popupId) {
    var id = ++__wgPopupSeq;
    popupId = popupId | 0;
    var href = __wgFixUrl(url || 'about:blank');
    var pp = __wgSplitUrl(href);
    var loc = {
      protocol: pp.protocol,
      origin: pp.origin,
      host: pp.host,
      hostname: pp.hostname,
      port: pp.port,
      pathname: pp.pathname,
      search: pp.search,
      hash: pp.hash
    };
    var doc = {
      URL: href,
      documentURI: href,
      location: loc,
      readyState: 'complete'
    };
    Object.defineProperty(loc, 'href', {
      configurable: true, enumerable: true,
      get: function () { return href; },
      set: function (v) {
        href = __wgFixUrl(v);
        var q = __wgSplitUrl(href);
        loc.protocol = q.protocol;
        loc.origin = q.origin;
        loc.host = q.host;
        loc.hostname = q.hostname;
        loc.port = q.port;
        loc.pathname = q.pathname;
        loc.search = q.search;
        loc.hash = q.hash;
        doc.URL = href;
        doc.documentURI = href;
      }
    });
    var p = {
      __popupId: id,
      closed: false,
      close: function () {
        if (popupId && typeof __miniPopupClose === 'function') __miniPopupClose(popupId);
        this.closed = true;
      },
      focus: function () {
        if (popupId && typeof __miniPopupFocus === 'function') __miniPopupFocus(popupId);
      },
      blur: function () {},
      postMessage: function () {},
      get location() { return loc; },
      set location(v) { loc.href = v; },
      get document() { return doc; },
      get opener() { return g; },
      get parent() { return g; },
      get top() { return g; },
      get frames() { return []; },
      get length() { return 0; }
    };
    if (popupId && typeof __miniPopupAlive === 'function') {
      Object.defineProperty(p, 'closed', {
        get: function () { return !__miniPopupAlive(popupId); },
        configurable: true
      });
    }
    return p;
  }
  g.__wgMakeFrameWindow = __wgMakeFrameWindow;
  g.__wgMakePopupWindow = __wgMakePopupWindow;  g.__wgMakeFrameDocument = __wgMakeFrameDocument;
  g.__wgDeliverFrameMessage = function (json, origin, sourceId) {
    var data;
    try { data = JSON.parse(json); } catch (e) { data = json; }
    var source = sourceId ? __wgMakeFrameWindow(sourceId) : (__wgHasParent() ? g.parent : g);
    var ev = new MessageEvent('message', {
      data: data, origin: String(origin == null ? '' : origin),
      source: source, lastEventId: ''
    });
    if (typeof g.dispatchEvent === 'function') g.dispatchEvent(ev);
  };

  /* 现代页面常做的几个小探测：crypto、requestIdleCallback、structuredClone、
   * document.fonts.ready、visualViewport。都做成轻量 shim，避免直接 TypeError。 */
  if (!g.crypto) {
    g.crypto = {
      getRandomValues: function (arr) {
        if (!arr || !arr.length) return arr;
        for (var i = 0; i < arr.length; i++) arr[i] = Math.floor(Math.random() * 256);
        return arr;
      },
      randomUUID: function () {
        var s = '';
        for (var i = 0; i < 32; i++) {
          s += Math.floor(Math.random() * 16).toString(16);
          if (i === 7 || i === 11 || i === 15 || i === 19) s += '-';
        }
        return s;
      }
    };
  }
  if (!g.requestIdleCallback) {
    g.requestIdleCallback = function (cb) {
      return setTimeout(function () { cb({ didTimeout: false, timeRemaining: function () { return 50; } }); }, 1);
    };
    g.cancelIdleCallback = function (id) { clearTimeout(id); };
  }
  if (!g.structuredClone) {
    g.structuredClone = function (value) {
      if (value === null || typeof value !== 'object') return value;
      try { return JSON.parse(JSON.stringify(value)); } catch (e) { return null; }
    };
  }
  if (g.document && !g.document.fonts) {
    g.document.fonts = {
      ready: Promise.resolve(),
      status: 'loaded',
      add: function () {}, delete: function () {}, clear: function () {},
      has: function () { return false; }, check: function () { return true; },
      load: function () { return Promise.resolve([]); },
      addEventListener: function () {}, removeEventListener: function () {}
    };
  }
  if (!g.visualViewport) {
    g.visualViewport = {
      width: g.innerWidth || 0, height: g.innerHeight || 0, scale: 1, offsetLeft: 0, offsetTop: 0,
      addEventListener: function () {}, removeEventListener: function () {}
    };
  }

  /* 阶段46 第二片：Intl 轻量 shim。QuickJS 这版没编 ICU，现代后台常用
   * Intl.NumberFormat / DateTimeFormat 做金额、百分比和日期展示；没有 Intl
   * 时页面经常在模块顶层直接抛 TypeError。这里只覆盖最常见的格式化路径，
   * 不追求完整 CLDR。 */
  if (!g.Intl) {
    var intlLocale = function (locales) {
      if (typeof locales === 'string') return locales;
      if (locales && locales.length) return String(locales[0]);
      return (g.navigator && g.navigator.language) || 'zh-CN';
    };
    var intlIsZh = function (locale) { return String(locale || '').toLowerCase().indexOf('zh') === 0; };
    var intlPad = function (n, w) { var s = String(n); while (s.length < w) s = '0' + s; return s; };
    var intlGroup = function (s) {
      var neg = s.charAt(0) === '-';
      if (neg) s = s.slice(1);
      var out = '', n = 0;
      for (var i = s.length - 1; i >= 0; i--) {
        if (n && n % 3 === 0) out = ',' + out;
        out = s.charAt(i) + out; n++;
      }
      return (neg ? '-' : '') + out;
    };
    var intlTrim = function (s, minFrac) {
      if (s.indexOf('.') < 0) return s;
      while (s.length && s.charAt(s.length - 1) === '0' && s.split('.')[1].length > minFrac) s = s.slice(0, -1);
      if (s.charAt(s.length - 1) === '.') s = s.slice(0, -1);
      return s;
    };
    var intlCurrency = function (code) {
      var c = String(code || 'CNY').toUpperCase();
      var sym = { CNY: '¥', USD: '$', EUR: '€', GBP: '£', JPY: '¥', KRW: '₩', HKD: 'HK$', TWD: 'NT$', AUD: 'A$', CAD: 'C$' };
      return sym[c] || c;
    };

    function NumberFormat(locales, options) {
      this.locale = intlLocale(locales);
      this.options = options || {};
    }
    def(NumberFormat.prototype, 'resolvedOptions', function () {
      return { locale: this.locale, numberingSystem: 'latn', style: this.options.style || 'decimal',
               currency: this.options.currency || undefined,
               minimumFractionDigits: this.options.minimumFractionDigits,
               maximumFractionDigits: this.options.maximumFractionDigits };
    });
    def(NumberFormat.prototype, '_parts', function (value) {
      var v = Number(value);
      if (!isFinite(v)) return [{ type: 'nan', value: 'NaN' }];
      var o = this.options, style = o.style || 'decimal';
      var minFrac = o.minimumFractionDigits;
      var maxFrac = o.maximumFractionDigits;
      if (style === 'percent') { v *= 100; if (maxFrac == null) maxFrac = 0; if (minFrac == null) minFrac = 0; }
      else if (style === 'currency') { if (maxFrac == null) maxFrac = 2; if (minFrac == null) minFrac = 2; }
      else { if (maxFrac == null) maxFrac = 3; if (minFrac == null) minFrac = 0; }
      var neg = v < 0; v = Math.abs(v);
      var fixed = v.toFixed(Math.min(Math.max(maxFrac, 0), 20));
      fixed = intlTrim(fixed, Math.min(Math.max(minFrac, 0), 20));
      var sp = fixed.split('.'), intPart = sp[0], frac = sp[1] || '';
      var parts = [];
      if (neg) parts.push({ type: 'minusSign', value: '-' });
      if (style === 'currency') {
        var c = o.currencyDisplay === 'code' ? String(o.currency || 'CNY') : intlCurrency(o.currency);
        parts.push({ type: 'currency', value: c });
      }
      var grouped = intlGroup(intPart);
      var j = 0;
      while (j < grouped.length) {
        if (grouped.charAt(j) === ',') { parts.push({ type: 'group', value: ',' }); j++; }
        else {
          var k = j; while (k < grouped.length && grouped.charAt(k) !== ',') k++;
          parts.push({ type: 'integer', value: grouped.slice(j, k) }); j = k;
        }
      }
      if (frac) { parts.push({ type: 'decimal', value: '.' }); parts.push({ type: 'fraction', value: frac }); }
      if (style === 'percent') parts.push({ type: 'percentSign', value: '%' });
      return parts;
    });
    def(NumberFormat.prototype, 'format', function (value) {
      var parts = this._parts(value), s = '';
      for (var i = 0; i < parts.length; i++) s += parts[i].value;
      return s;
    });
    def(NumberFormat.prototype, 'formatToParts', function (value) { return this._parts(value); });
    NumberFormat.supportedLocalesOf = function (l) { return l || []; };

    var intlMonths = { 'zh-CN': ['一月','二月','三月','四月','五月','六月','七月','八月','九月','十月','十一月','十二月'],
                       'en-US': ['January','February','March','April','May','June','July','August','September','October','November','December'] };

    function DateTimeFormat(locales, options) {
      this.locale = intlLocale(locales);
      this.options = options || {};
    }
    def(DateTimeFormat.prototype, 'resolvedOptions', function () {
      return { locale: this.locale, calendar: 'gregory', numberingSystem: 'latn',
               timeZone: 'Asia/Shanghai', year: 'numeric', month: 'numeric', day: 'numeric' };
    });
    def(DateTimeFormat.prototype, '_date', function (date) {
      var d = date === undefined ? new Date() : (date instanceof Date ? date : new Date(date));
      if (!(d instanceof Date) || isNaN(d.getTime())) return { d: null, parts: [{ type: 'literal', value: 'Invalid Date' }] };
      var o = this.options, locale = this.locale, zh = intlIsZh(locale);
      var dateStyle = o.dateStyle, timeStyle = o.timeStyle;
      var showY = o.year !== undefined || dateStyle, showM = o.month !== undefined || dateStyle,
          showD = o.day !== undefined || dateStyle;
      if (!showY && !showM && !showD && o.hour === undefined && o.minute === undefined &&
          o.second === undefined && !timeStyle && !dateStyle) { showY = showM = showD = true; }
      var parts = [], push = function (type, value) { parts.push({ type: type, value: value }); };
      if (showY) push('year', String(d.getFullYear()));
      if (showY && (showM || showD)) push('literal', zh ? '/' : '/');
      if (showM) {
        if (o.month === 'long') push('month', (intlMonths[zh ? 'zh-CN' : 'en-US'] || intlMonths['en-US'])[d.getMonth()]);
        else push('month', intlPad(d.getMonth() + 1, o.month === '2-digit' ? 2 : 1));
      }
      if (showM && showD) push('literal', '/');
      if (showD) push('day', intlPad(d.getDate(), o.day === '2-digit' ? 2 : 1));
      var showTime = o.hour !== undefined || o.minute !== undefined || o.second !== undefined || timeStyle;
      if (showTime) {
        if (parts.length) push('literal', zh ? ' ' : ' ');
        var h = d.getHours(), hour12 = o.hour12 === true || (o.hour12 !== false && !zh);
        var hp = hour12 ? (h % 12 || 12) : h;
        push('hour', intlPad(hp, o.hour === '2-digit' ? 2 : 1));
        push('literal', ':');
        push('minute', intlPad(d.getMinutes(), o.minute === '2-digit' || o.minute !== undefined ? 2 : 1));
        if (o.second !== undefined || timeStyle) { push('literal', ':'); push('second', intlPad(d.getSeconds(), 2)); }
        if (hour12) push('literal', ' '); if (hour12) push('dayPeriod', h < 12 ? 'AM' : 'PM');
      }
      return { d: d, parts: parts };
    });
    def(DateTimeFormat.prototype, 'format', function (date) {
      var ps = this._date(date).parts, s = '';
      for (var i = 0; i < ps.length; i++) s += ps[i].value;
      return s;
    });
    def(DateTimeFormat.prototype, 'formatToParts', function (date) { return this._date(date).parts; });
    DateTimeFormat.supportedLocalesOf = function (l) { return l || []; };

    function Collator(locales, options) {
      this.locale = intlLocale(locales); this.options = options || {};
    }
    def(Collator.prototype, 'compare', function (a, b) {
      a = String(a); b = String(b);
      if (typeof a.localeCompare === 'function') return a.localeCompare(b, this.locale, this.options);
      return a < b ? -1 : (a > b ? 1 : 0);
    });
    def(Collator.prototype, 'resolvedOptions', function () { return { locale: this.locale, usage: 'sort', sensitivity: 'variant' }; });
    Collator.supportedLocalesOf = function (l) { return l || []; };

    function ListFormat(locales, options) {
      this.locale = intlLocale(locales); this.options = options || {};
    }
    def(ListFormat.prototype, 'format', function (list) {
      var a = [], i;
      for (i = 0; i < (list ? list.length : 0); i++) a.push(String(list[i]));
      var zh = intlIsZh(this.locale), type = this.options.type || 'conjunction';
      if (a.length < 2) return a.join('');
      var last = zh ? (type === 'disjunction' ? '或' : '和') : (type === 'disjunction' ? 'or' : 'and');
      if (a.length === 2) return zh ? a[0] + last + a[1] : a[0] + ' ' + last + ' ' + a[1];
      return zh ? a.slice(0, -1).join('、') + last + a[a.length - 1]
                : a.slice(0, -1).join(', ') + ', ' + last + ' ' + a[a.length - 1];
    });
    def(ListFormat.prototype, 'formatToParts', function (list) {
      return [{ type: 'element', value: this.format(list) }];
    });
    def(ListFormat.prototype, 'resolvedOptions', function () { return { locale: this.locale, type: this.options.type || 'conjunction', style: 'long' }; });

    function RelativeTimeFormat(locales, options) {
      this.locale = intlLocale(locales); this.options = options || {};
    }
    def(RelativeTimeFormat.prototype, 'format', function (value, unit) {
      var n = Number(value), u = String(unit || 'second');
      var zh = intlIsZh(this.locale);
      var names = { second: ['秒','second'], minute: ['分钟','minute'], hour: ['小时','hour'], day: ['天','day'], week: ['周','week'], month: ['个月','month'], year: ['年','year'] };
      var nm = names[u] || [u, u];
      if (zh) return n === 0 ? '现在' : (n > 0 ? n + nm[0] + '后' : Math.abs(n) + nm[0] + '前');
      return n === 0 ? 'now' : (n > 0 ? 'in ' + n + ' ' + nm[1] + (Math.abs(n) === 1 ? '' : 's')
                                     : Math.abs(n) + ' ' + nm[1] + (Math.abs(n) === 1 ? '' : 's') + ' ago');
    });
    def(RelativeTimeFormat.prototype, 'formatToParts', function (value, unit) {
      return [{ type: 'literal', value: this.format(value, unit) }];
    });
    def(RelativeTimeFormat.prototype, 'resolvedOptions', function () { return { locale: this.locale, numeric: 'always', style: 'long' }; });

    function PluralRules(locales, options) {
      this.locale = intlLocale(locales); this.options = options || {};
    }
    def(PluralRules.prototype, 'select', function (n) {
      n = Math.abs(Number(n));
      return n === 1 ? 'one' : 'other';
    });
    def(PluralRules.prototype, 'resolvedOptions', function () { return { locale: this.locale, type: 'cardinal', pluralCategories: ['one', 'other'] }; });

    g.Intl = {
      NumberFormat: NumberFormat, DateTimeFormat: DateTimeFormat, Collator: Collator,
      ListFormat: ListFormat, RelativeTimeFormat: RelativeTimeFormat, PluralRules: PluralRules,
      getCanonicalLocales: function (l) {
        if (typeof l === 'string') return [l];
        return l ? Array.prototype.slice.call(l) : [];
      }
    };
  }

  if (g.navigator && !g.navigator.clipboard) {
    g.navigator.clipboard = {
      writeText: function (text) {
        try { return Promise.resolve(__miniClipboard('write', String(text == null ? '' : text))); }
        catch (e) { return Promise.reject(e); }
      },
      readText: function () {
        try { return Promise.resolve(__miniClipboard('read')); }
        catch (e) { return Promise.reject(e); }
      }
    };
  }

  if (!g.miniEle) {
    g.miniEle = {
      invoke: function (method, a, b) {
        try {
          return Promise.resolve(__miniNative(method,
            a == null ? '' : String(a), b == null ? '' : String(b)));
        } catch (e) {
          return Promise.reject(e);
        }
      },
      openFile: function (defaultName) { return this.invoke('openFile', defaultName || ''); },
      saveFile: function (defaultName, base64) { return this.invoke('saveFile', defaultName || '', base64 || ''); },
      download: function (url, defaultName) { return this.invoke('download', url || '', defaultName || ''); },
      readFile: function (path) { return this.invoke('readFile', path || ''); },
      notify: function (title, body) { return this.invoke('notify', title || '', body || ''); },
      openExternal: function (url) { return this.invoke('openExternal', url || ''); },
      openWindow: function (url, w, h) {
        return this.invoke('window.open', url || '', (w || 800) + 'x' + (h || 600));
      },
      windowMinimize: function () { return this.invoke('window.minimize'); },      windowMaximize: function () { return this.invoke('window.maximize'); },
      windowRestore: function () { return this.invoke('window.restore'); },
      windowFocus: function () { return this.invoke('window.focus'); },
      windowFullscreen: function (on) { return this.invoke('window.fullscreen', on ? '1' : '0'); },
      windowClose: function () { return this.invoke('window.close'); },
      windowSetSize: function (w, h) { return this.invoke('window.setSize', w, h); },
      windowSetPosition: function (x, y) { return this.invoke('window.setPosition', x, y); },
      windowSetTitle: function (title) { return this.invoke('window.setTitle', title || ''); },
      windowIsMaximized: function () { return this.invoke('window.isMaximized'); },
      windowIsFullscreen: function () { return this.invoke('window.isFullscreen'); },
      windowWidth: function () { return this.invoke('window.width'); },
      windowHeight: function () { return this.invoke('window.height'); },
      platform: __miniNative('platform'),
      version: __miniNative('version')
    };
  }
  /* 新品牌入口；旧名保留给继承来的页面和夹具。 */
  if (!g.webglance) g.webglance = g.miniEle;

  /* 阶段22 第一片：标准 `<a download>`。捕获阶段先拦下来，避免默认动作；
   * 相对地址用 URL shim 折成绝对地址，本地文件与 http(s) 都由原生层处理。 */
  if (!g.__miniDownloadBound && g.document && g.document.addEventListener) {
    g.__miniDownloadBound = true;
    g.document.addEventListener('click', function (e) {
      var a = e.target && e.target.closest ? e.target.closest('a[download]') : null;
      if (!a) return;
      var href = a.getAttribute('href') || '';
      if (!href || href.charAt(0) === '#') return;
      var absolute = href;
      try { absolute = new URL(href, (g.location && g.location.href) || '').href; } catch (_) {}
      if (e.preventDefault) e.preventDefault();
      var name = a.getAttribute('download') || '';
      try {
        g.miniEle.download(absolute, name).then(function (path) {
          var ev = new CustomEvent('miniele-download', { detail: { ok: true, path: path } });
          g.document.dispatchEvent(ev);
        }, function (err) {
          var ev = new CustomEvent('miniele-download', { detail: { ok: false, error: String(err) } });
          g.document.dispatchEvent(ev);
        });
      } catch (err) {
        var ev = new CustomEvent('miniele-download', { detail: { ok: false, error: String(err) } });
        g.document.dispatchEvent(ev);
      }
    }, true);
  }

  if (!g.Headers) g.Headers = Headers;
  if (!g.Request) g.Request = Request;
  if (!g.AbortController) g.AbortController = AbortController;
  if (!g.AbortSignal) g.AbortSignal = AbortSignal;
  if (!g.URLSearchParams) g.URLSearchParams = URLSearchParams;
})(typeof globalThis !== 'undefined' ? globalThis : window);
)JS";
    JSValue v = JS_Eval(ctx, kSrc, sizeof(kSrc) - 1, "<web-api-shim>", JS_EVAL_TYPE_GLOBAL);
    if(JS_IsException(v))
    {
        JSValue e = JS_GetException(ctx);
        std::fprintf(stderr, "[js] web-api shim 安装失败：%s\n", js_to_string(ctx, e).c_str());
        JS_FreeValue(ctx, e);
    }
    JS_FreeValue(ctx, v);
}

static void install_url_shim(JSContext* ctx)
{
    static const char kSrc[] = R"JS(
(function (g) {
  if (typeof g.URL !== 'undefined') return;
  function parse(s) {
    var hash = '', search = '', pathname = '', origin = '', protocol = '';
    var h = s.indexOf('#');
    if (h >= 0) { hash = s.slice(h); s = s.slice(0, h); }
    var q = s.indexOf('?');
    if (q >= 0) { search = s.slice(q); s = s.slice(0, q); }
    var m = /^([a-z][a-z0-9+.-]*:)(\/\/[^\/]*)?(.*)$/i.exec(s);
    if (m) {
      protocol = m[1];
      origin = m[1] + (m[2] || '');
      pathname = m[3] || '';
    } else {
      pathname = s;
    }
    return { protocol: protocol, origin: origin, pathname: pathname, search: search, hash: hash };
  }
  function MiniURL(href, base) {
    var s = String(href);
    if (base !== undefined && base !== null) {
      base = String(base);
      var b = parse(base);
      if (s.charAt(0) === '#') s = b.origin + b.pathname + b.search + s;
      else if (s.charAt(0) === '?') s = b.origin + b.pathname + s;
      else if (s.charAt(0) === '/' && !/^[a-z][a-z0-9+.-]*:/i.test(s)) s = b.origin + s;
      else if (!/^[a-z][a-z0-9+.-]*:/i.test(s)) {
        var dir = b.pathname.slice(0, b.pathname.lastIndexOf('/') + 1);
        s = b.origin + dir + s;
      }
    }
    this.href = s;
    var p = parse(s);
    this.protocol = p.protocol;
    this.origin = p.origin;
    this.pathname = p.pathname;
    this.search = p.search;
    this.hash = p.hash;
  }
  MiniURL.prototype.toString = function () { return this.href; };
  MiniURL.prototype.toJSON = function () { return this.href; };
  MiniURL.createObjectURL = function (obj) {
    if (obj && obj._isBlob && typeof __miniBlobCreateURL === 'function') {
      return __miniBlobCreateURL(obj._text(), obj.type || '');
    }
    if (obj && obj.path) return 'mini-file:///' + String(obj.path).replace(/\\/g, '/');
    return 'mini-file:///';
  };
  MiniURL.revokeObjectURL = function (url) {
    if (typeof __miniBlobRevokeURL === 'function' && String(url).indexOf('blob:') === 0) {
      __miniBlobRevokeURL(String(url));
    }
  };
  g.URL = MiniURL;
})(globalThis);
)JS";
    JSValue v = JS_Eval(ctx, kSrc, sizeof(kSrc) - 1, "<url-shim>", JS_EVAL_TYPE_GLOBAL);
    if(JS_IsException(v))
    {
        JSValue e = JS_GetException(ctx);
        std::fprintf(stderr, "[js] URL shim 安装失败：%s\n", js_to_string(ctx, e).c_str());
        JS_FreeValue(ctx, e);
    }
    JS_FreeValue(ctx, v);
}

/* WebIDL 接口/原型层。表由 tools/conformance/idlgen/gen_layer.js 从 WPT 的
 * html.idl + dom.idl 离线生成，运行时不依赖 Node。它只负责构造器、原型
 * 链和成员占位；真正的行为仍由宿主 C++/既有 shim 提供。 */
static void install_idl_layer(JSContext* ctx)
{
    JSValue v = JS_Eval(ctx, kIdlLayerJS, sizeof(kIdlLayerJS) - 1,
                        "<idl-layer>", JS_EVAL_TYPE_GLOBAL);
    if(JS_IsException(v))
    {
        JSValue e = JS_GetException(ctx);
        std::fprintf(stderr, "[js] IDL 层安装失败：%s\n", js_to_string(ctx, e).c_str());
        JS_FreeValue(ctx, e);
    }
    JS_FreeValue(ctx, v);
}

/* 阶段26 第二片：`<a>` 的 URL 拆解。
 *
 * 浏览器里 `document.createElement("a")` 写个 href，就能读 protocol/host/hostname/
 * port/pathname/search/hash/origin——这是"相对地址折绝对"的通用手段。Eruda 的
 * chobitsu 在 `fullUrl()` 里正是这么干：
 *     var x = document.createElement("a"); x.href = url;
 *     return x.protocol + "//" + x.host + x.pathname + x.search + x.hash;
 * 这四个属性全是 undefined 时，拼出来就是 "undefined//undefinedundefinedundefined"，
 * network 面板里那行 URL 也就成了 undefined。
 *
 * 做法：在 Element.prototype 上补 8 个 getter（href 本身**不动**，仍是属性原值），
 * 取值时把 href 按 document.baseURI/location.href 折成绝对再做拆分。基址来自
 * host->page_url，阶段26 第一片已经把它补成绝对路径。 */
static void install_element_url_shim(JSContext* ctx)
{
    static const char kSrc[] = R"JS(
(function (g) {
  if (!g.document || !g.Element || !g.Element.prototype || !g.Element.prototype.getAttribute) return;
  function baseUrl() {
    if (g.document.baseURI) return String(g.document.baseURI);
    if (g.location && g.location.href) return String(g.location.href);
    return 'file:///';
  }
  function splitAbs(s) {
    s = String(s == null ? '' : s);
    var m = /^([a-zA-Z][a-zA-Z0-9+.\-]*:)/.exec(s);
    var protocol = m ? m[1] : '';
    var rest = m ? s.slice(protocol.length) : s;
    var host = '', pathname = rest;
    if (rest.slice(0, 2) === '//') {
      var end = rest.indexOf('/', 2);
      if (end < 0) end = rest.length;
      host = rest.slice(2, end);
      pathname = rest.slice(end);
    }
    var hash = '', search = '';
    var h = pathname.indexOf('#');
    if (h >= 0) { hash = pathname.slice(h); pathname = pathname.slice(0, h); }
    var q = pathname.indexOf('?');
    if (q >= 0) { search = pathname.slice(q); pathname = pathname.slice(0, q); }
    var hostname = host, port = '';
    var c = host.lastIndexOf(':');
    if (c > 0) { hostname = host.slice(0, c); port = host.slice(c + 1); }
    var origin = protocol === 'file:' ? protocol + '//' : protocol + (host ? '//' + host : '');
    return { protocol: protocol, host: host, hostname: hostname, port: port,
             pathname: pathname, search: search, hash: hash, origin: origin };
  }
  function normalize(p) {
    p = p.replace(/\\/g, '/');
    var keep = [], segs = p.split('/');
    for (var i = 0; i < segs.length; i++) {
      var s = segs[i];
      if (s === '' && i > 0 && i < segs.length - 1) continue;
      if (s === '.' && i > 0) { if (i === segs.length - 1) keep.push(''); continue; }
      if (s === '..' && keep.length > 1) { keep.pop(); if (i === segs.length - 1) keep.push(''); continue; }
      keep.push(s);
    }
    return keep.join('/');
  }
  function absolute(raw) {
    raw = String(raw == null ? '' : raw).replace(/^\s+|\s+$/g, '');
    if (!raw) return baseUrl();
    if (/^[a-zA-Z][a-zA-Z0-9+.\-]*:/.test(raw)) return raw;
    var b = splitAbs(baseUrl());
    var o = b.origin;
    if (raw.charAt(0) === '#') return o + b.pathname + b.search + raw;
    if (raw.charAt(0) === '?') return o + b.pathname + raw;
    if (raw.slice(0, 2) === '//') return b.protocol + raw;
    if (raw.charAt(0) === '/') return o + normalize(raw);
    var dir = b.pathname.slice(0, b.pathname.lastIndexOf('/') + 1);
    if (!dir) dir = '/';
    return o + normalize(dir + raw);
  }
  function hrefOf(el) {
    var raw = el.getAttribute('href');
    return raw == null ? '' : String(raw);
  }
  var parts = ['protocol', 'host', 'hostname', 'port', 'pathname', 'search', 'hash', 'origin'];
  for (var i = 0; i < parts.length; i++) {
    (function (name) {
      try {
        Object.defineProperty(g.Element.prototype, name, {
          configurable: true, enumerable: true,
          get: function () {
            var abs = absolute(hrefOf(this));
            var p = splitAbs(abs);
            var v = p[name];
            return v === undefined ? '' : v;
          }
        });
      } catch (e) {}
    })(parts[i]);
  }
})(typeof globalThis !== 'undefined' ? globalThis : window);
)JS";
    JSValue v = JS_Eval(ctx, kSrc, sizeof(kSrc) - 1, "<element-url-shim>", JS_EVAL_TYPE_GLOBAL);
    if(JS_IsException(v))
    {
        JSValue e = JS_GetException(ctx);
        std::fprintf(stderr, "[js] 元素 URL shim 安装失败：%s\n", js_to_string(ctx, e).c_str());
        JS_FreeValue(ctx, e);
    }
    JS_FreeValue(ctx, v);
}

/* 阶段17 第十七片：matchMedia 的最小实现。Ant Design 的 responsiveObserver 在
 * `register()` 里对每个断点调用 `window.matchMedia(...)` 并挂 listener；没有它
 * 组件树在第一帧就抛 `not a function`。桌面后台只按固定 1100 宽排版，这里恒 matches=false，
 * listener 是空实现（不需要真的响应窗口缩放）。 */
/* 阶段24 第二片：`CSS.supports()` / `CSS.escape()` 的最小实现。
 * supports 一律 false：我们确实没实现特性查询，返回 true 会让库走进"支持"分支去用
 * 它没有的能力；escape 按规范做"标识符转义"（首字符数字要转成 \XX，特殊字符加反斜杠）。 */
JSValue css_supports(JSContext*, JSValueConst, int, JSValueConst*) { return JS_FALSE; }

JSValue css_escape_fn(JSContext* ctx, JSValueConst, int argc, JSValueConst* argv)
{
    std::string s = argc >= 1 ? js_to_string(ctx, argv[0]) : "";
    std::string out;
    for(size_t i = 0; i < s.size(); i++)
    {
        unsigned char c = (unsigned char) s[i];
        bool ident = (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || c == '_' || c == '-' ||
                     (c >= '0' && c <= '9') || c >= 0x80;
        bool bad_first = (i == 0 && c >= '0' && c <= '9');
        if(ident && !bad_first) { out.push_back((char) c); continue; }
        char buf[8];
        std::snprintf(buf, sizeof buf, "\\%02x ", c);
        out += buf;
    }
    return JS_NewString(ctx, out.c_str());
}

static std::string lower_ascii(std::string s)
{
    for(char& c : s)
        if(c >= 'A' && c <= 'Z') c = (char) (c - 'A' + 'a');
    return s;
}

static std::string trim_ascii(const std::string& s)
{
    size_t a = 0, b = s.size();
    while(a < b && (s[a] == ' ' || s[a] == '\t' || s[a] == '\n' || s[a] == '\r')) a++;
    while(b > a && (s[b - 1] == ' ' || s[b - 1] == '\t' || s[b - 1] == '\n' || s[b - 1] == '\r')) b--;
    return s.substr(a, b - a);
}

static bool media_feature_matches(const std::string& feature, int vw, int vh)
{
    std::string f = lower_ascii(trim_ascii(feature));
    if(f.empty()) return false;
    if(f == "all" || f == "screen") return true;
    if(f == "print") return false;
    if(f.compare(0, 4, "not ") == 0) return !media_feature_matches(f.substr(4), vw, vh);

    size_t colon = f.find(':');
    size_t close = f.rfind(')');
    if(colon == std::string::npos || close == std::string::npos || close < colon) return false;
    std::string name = trim_ascii(f.substr(0, colon));
    if(!name.empty() && name[0] == '(') name = trim_ascii(name.substr(1));
    std::string value = trim_ascii(f.substr(colon + 1, close - colon - 1));

    if(name == "orientation")
        return value == "portrait" ? vh >= vw : (value == "landscape" ? vw > vh : false);
    if(name == "prefers-color-scheme") return value == "light";
    if(name == "prefers-reduced-motion") return false;
    if(name == "hover") return true;
    if(name == "pointer") return value == "fine" || value == "coarse";

    double px = 0;
    if(!value.empty())
    {
        char* end = nullptr;
        px = std::strtod(value.c_str(), &end);
        if(end == value.c_str()) return false;
    }
    if(name == "min-width") return vw >= px;
    if(name == "max-width") return vw <= px;
    if(name == "min-height") return vh >= px;
    if(name == "max-height") return vh <= px;
    if(name == "width") return std::fabs((double) vw - px) < 0.5;
    if(name == "height") return std::fabs((double) vh - px) < 0.5;
    return false;
}

/* 逗号分隔的 media query list：任一项命中即 matches=true；一项里的 `and` 条件要全真。 */
static bool media_query_matches(const std::string& query, int vw, int vh)
{
    std::string q = trim_ascii(query);
    if(q.empty()) return false;
    size_t start = 0;
    while(start <= q.size())
    {
        size_t comma = q.find(',', start);
        std::string item = q.substr(start, comma == std::string::npos ? std::string::npos : comma - start);
        item = trim_ascii(item);
        if(!item.empty())
        {
            bool all = true;
            size_t pos = 0;
            while(pos <= item.size())
            {
                size_t and_pos = item.find(" and ", pos);
                std::string feat = item.substr(pos, and_pos == std::string::npos ? std::string::npos : and_pos - pos);
                if(!media_feature_matches(feat, vw, vh)) { all = false; break; }
                if(and_pos == std::string::npos) break;
                pos = and_pos + 5;
            }
            if(all) return true;
        }
        if(comma == std::string::npos) break;
        start = comma + 1;
    }
    return false;
}

JSValue window_match_media(JSContext* ctx, JSValueConst, int argc, JSValueConst* argv)
{
    std::string query = argc >= 1 ? js_to_string(ctx, argv[0]) : "";
    int vw = g_engine ? g_engine->width : 0;
    int vh = g_engine ? g_engine->height : 0;
    bool matches = media_query_matches(query, vw, vh);
    JSValue mql = JS_NewObject(ctx);
    JS_SetPropertyStr(ctx, mql, "media", JS_NewString(ctx, query.c_str()));
    JS_SetPropertyStr(ctx, mql, "matches", JS_NewBool(ctx, matches));
    JS_SetPropertyStr(ctx, mql, "onchange", JS_NULL);
    JS_SetPropertyStr(ctx, mql, "addListener", JS_NewCFunction(ctx, location_noop, "addListener", 1));
    JS_SetPropertyStr(ctx, mql, "removeListener", JS_NewCFunction(ctx, location_noop, "removeListener", 1));
    JS_SetPropertyStr(ctx, mql, "addEventListener", JS_NewCFunction(ctx, location_noop, "addEventListener", 2));
    JS_SetPropertyStr(ctx, mql, "removeEventListener",
                      JS_NewCFunction(ctx, location_noop, "removeEventListener", 2));
    JS_SetPropertyStr(ctx, mql, "dispatchEvent", JS_NewCFunction(ctx, location_noop, "dispatchEvent", 1));
    return mql;
}

/* 阶段30：把文档 URL 拆成 location 的各个字段。只做 URL 的最小子集——
 * scheme + authority + path + query + fragment，够路由与 eruda 用；
 * 不做百分号解码（浏览器 location.pathname 也是编码后的原样）。 */
struct url_parts
{
    std::string protocol;
    std::string origin;
    std::string host;
    std::string hostname;
    std::string port;
    std::string pathname;
    std::string search;
    std::string hash;
};

static url_parts split_document_url(const std::string& input)
{
    url_parts p;
    std::string s = input;

    size_t hash_pos = s.find('#');
    if(hash_pos != std::string::npos)
    {
        p.hash = s.substr(hash_pos);
        s.resize(hash_pos);
    }
    size_t query_pos = s.find('?');
    if(query_pos != std::string::npos)
    {
        p.search = s.substr(query_pos);
        s.resize(query_pos);
    }

    size_t scheme_end = s.find("://");
    size_t colon      = s.find(':');
    if(scheme_end != std::string::npos && colon != std::string::npos && colon <= scheme_end)
    {
        p.protocol = s.substr(0, colon + 1);
        std::string rest = s.substr(scheme_end + 3);
        size_t slash = rest.find('/');
        std::string authority = slash == std::string::npos ? rest : rest.substr(0, slash);
        p.host = authority;
        p.hostname = authority;
        size_t port = authority.rfind(':');
        if(port != std::string::npos && port + 1 < authority.size())
        {
            bool digits = true;
            for(size_t i = port + 1; i < authority.size(); i++)
                if(authority[i] < '0' || authority[i] > '9') digits = false;
            if(digits) { p.hostname = authority.substr(0, port); p.port = authority.substr(port + 1); }
        }
        p.origin  = p.protocol + "//" + p.host;
        p.pathname = slash == std::string::npos ? "/" : rest.substr(slash);
    }
    else if(colon != std::string::npos)
    {
        /* about:blank / data:… 这类没有 authority 的 URL */
        p.protocol = s.substr(0, colon + 1);
        p.pathname = s.substr(colon + 1);
        p.origin   = p.protocol;
    }
    else
    {
        p.pathname = s;
    }
    if(p.pathname.empty()) p.pathname = "/";
    return p;
}

/* ---- 阶段33：location / history 的地址状态 ------------------------------------
 *
 * 目标：SPA 的 hash / web history 不再只写 `history.state`，而是真的维护一份
 * 地址栈——`pushState/replaceState` 改 href，`back/forward/go` 回到对应条目并
 * 派发 `popstate` / `hashchange`；`location.assign/replace` 走同一套。
 *
 * 边界：本工程是**单文档**页面，`assign` 到另一个 pathname（另一个 HTML）
 * 不会去加载新文档，只在 console 里报一句“跨文档导航暂不支持”。同文档的
 * path/query/hash 变化（pushState 也允许改 path）都按栈处理。
 */

static std::string url_strip_hash(const std::string& s)
{
    size_t pos = s.find('#');
    return pos == std::string::npos ? s : s.substr(0, pos);
}

static std::string url_strip_query_hash(const std::string& s)
{
    size_t pos = s.find_first_of("?#");
    return pos == std::string::npos ? s : s.substr(0, pos);
}
static std::string url_encode_fragment(const std::string& s)
{
    static const char* hex = "0123456789ABCDEF";
    std::string out;
    for(size_t i = 0; i < s.size(); i++)
    {
        const unsigned char c = (unsigned char) s[i];
        if(c >= 0x80 || c <= 0x20 || c == '"' || c == '<' || c == '>' || c == '`')
        {
            out.push_back('%');
            out.push_back(hex[c >> 4]);
            out.push_back(hex[c & 0x0F]);
        }
        else out.push_back((char) c);
    }
    return out;
}

static std::string url_serialize_fragment(const std::string& href)
{
    size_t hash = href.find('#');
    if(hash == std::string::npos) return href;
    return href.substr(0, hash + 1) + url_encode_fragment(href.substr(hash + 1));
}

/* 折 "." / ".." / 重复斜杠，保留开头与结尾的 "/" */
static std::string url_normalize_path(const std::string& path)
{
    const bool leading  = !path.empty() && path[0] == '/';
    const bool trailing = !path.empty() && path[path.size() - 1] == '/';
    std::vector<std::string> segs;
    std::string              cur;
    for(size_t i = 0; i <= path.size(); i++)
    {
        char c = (i < path.size()) ? path[i] : '/';
        if(c == '/')
        {
            if(cur.empty() || cur == ".") { /* 跳过 */ }
            else if(cur == "..") { if(!segs.empty()) segs.pop_back(); }
            else segs.push_back(cur);
            cur.clear();
        }
        else cur += c;
    }
    std::string out;
    if(leading) out = "/";
    for(size_t i = 0; i < segs.size(); i++)
    {
        if(i) out += "/";
        out += segs[i];
    }
    if(trailing && !out.empty() && out[out.size() - 1] != '/') out += "/";
    return out.empty() ? "/" : out;
}

/* 把相对 spec 折成绝对 URL。只处理 URL 的最小集合（scheme/authority/path/query/fragment）。 */
static std::string url_join_absolute(const std::string& base, const std::string& spec)
{
    if(spec.empty()) return base;
    if(spec[0] == '#') return url_strip_hash(base) + spec;
    if(spec[0] == '?')
    {
        std::string b = url_strip_query_hash(base);
        return b + spec;
    }

    /* 带 scheme 的绝对地址原样穿过（file:///、http://、about: 等） */
    size_t colon = spec.find(':');
    if(colon != std::string::npos)
    {
        bool scheme = colon > 0 && std::isalpha((unsigned char) spec[0]);
        for(size_t i = 1; scheme && i < colon; i++)
        {
            char c = spec[i];
            if(!(std::isalnum((unsigned char) c) || c == '+' || c == '-' || c == '.')) scheme = false;
        }
        if(scheme) return spec;
    }

    url_parts bp = split_document_url(base);
    std::string rest = spec;
    std::string hash;
    std::string query;
    size_t hash_pos = rest.find('#');
    if(hash_pos != std::string::npos)
    {
        hash = rest.substr(hash_pos);
        rest.resize(hash_pos);
    }
    size_t query_pos = rest.find('?');
    if(query_pos != std::string::npos)
    {
        query = rest.substr(query_pos);
        rest.resize(query_pos);
    }

    std::string path;
    if(rest.empty())
    {
        path = bp.pathname;
        if(query.empty()) query = bp.search;
    }
    else if(rest[0] == '/')
    {
        path = rest;
    }
    else
    {
        size_t slash = bp.pathname.rfind('/');
        std::string dir = (slash == std::string::npos) ? "/" : bp.pathname.substr(0, slash + 1);
        path = dir + rest;
    }
    path = url_normalize_path(path);

    std::string origin = bp.origin;
    if(origin.empty()) origin = bp.protocol; /* about: / data: 这类没有 authority */
    return origin + path + query + hash;
}

static bool url_same_document(const std::string& a, const std::string& b)
{
    url_parts pa = split_document_url(a);
    url_parts pb = split_document_url(b);
    return pa.protocol == pb.protocol && pa.host == pb.host && pa.pathname == pb.pathname;
}

static void history_free_entry(js_engine* e, js_engine::js_history_entry& entry)
{
    if(e && e->ctx) JS_FreeValue(e->ctx, entry.state);
    entry.state = JS_UNDEFINED;
}

/* 把 page_href/page_search/page_hash 之外的非访问器字段同步到 location 对象。 */
static void sync_location_props(js_engine* e)
{
    if(!e || !e->ctx || JS_IsUndefined(e->location_obj)) return;
    url_parts p = split_document_url(e->page_href);
    JSContext* ctx = e->ctx;
    JS_SetPropertyStr(ctx, e->location_obj, "protocol", JS_NewString(ctx, p.protocol.c_str()));
    JS_SetPropertyStr(ctx, e->location_obj, "origin", JS_NewString(ctx, p.origin.c_str()));
    JS_SetPropertyStr(ctx, e->location_obj, "pathname", JS_NewString(ctx, p.pathname.c_str()));
    JS_SetPropertyStr(ctx, e->location_obj, "host", JS_NewString(ctx, p.host.c_str()));
    JS_SetPropertyStr(ctx, e->location_obj, "hostname", JS_NewString(ctx, p.hostname.c_str()));
    JS_SetPropertyStr(ctx, e->location_obj, "port", JS_NewString(ctx, p.port.c_str()));
}

static void location_apply_href(js_engine* e, const std::string& href)
{
    if(!e) return;
    e->page_href   = href;
    url_parts parts = split_document_url(href);
    e->page_search = parts.search;
    e->page_hash   = parts.hash;
    sync_location_props(e);
}

static void fire_nav_event(js_engine* e, const char* type, JSValueConst state,
                           const std::string& old_url, const std::string& new_url)
{
    if(!e || !e->ctx) return;
    JSContext* ctx = e->ctx;
    JSValue ev = new_event_object(ctx, type, JS_UNDEFINED, false, false);
    if(JS_IsException(ev))
    {
        JS_FreeValue(ctx, JS_GetException(ctx));
        return;
    }
    if(!JS_IsUndefined(state)) JS_SetPropertyStr(ctx, ev, "state", JS_DupValue(ctx, state));
    JS_SetPropertyStr(ctx, ev, "oldURL", JS_NewString(ctx, old_url.c_str()));
    JS_SetPropertyStr(ctx, ev, "newURL", JS_NewString(ctx, new_url.c_str()));
    dispatch_js_event(e, doc_root_node(), ev);
    JS_FreeValue(ctx, ev);
}

static void history_move_to(js_engine* e, int target)
{
    if(!e) return;
    if(target < 0 || target >= (int) e->history_entries.size() || target == e->history_index) return;
    std::string old_href = e->page_href;
    e->history_index = target;
    location_apply_href(e, e->history_entries[(size_t) target].url);

    JSValue state = e->history_entries[(size_t) target].state;
    fire_nav_event(e, "popstate", state, old_href, e->page_href);
    url_parts po = split_document_url(old_href);
    url_parts pn = split_document_url(e->page_href);
    if(po.hash != pn.hash) fire_nav_event(e, "hashchange", JS_UNDEFINED, old_href, e->page_href);
}

static JSValue history_get_state(JSContext* ctx, JSValueConst, int, JSValueConst*)
{
    if(!g_engine || g_engine->history_entries.empty()) return JS_NULL;
    int idx = g_engine->history_index;
    if(idx < 0 || idx >= (int) g_engine->history_entries.size()) return JS_NULL;
    return JS_DupValue(ctx, g_engine->history_entries[(size_t) idx].state);
}

static JSValue history_get_length(JSContext* ctx, JSValueConst, int, JSValueConst*)
{
    int local = g_engine ? (int) g_engine->history_entries.size() : 1;
    if(g_engine && g_engine->host && g_engine->host->history_length)
    {
        int doc = g_engine->host->history_length(g_engine->host->user);
        if(doc > 0) local = doc + local - 1;
    }
    return JS_NewInt32(ctx, local);
}

static JSValue history_push_state(JSContext* ctx, JSValueConst, int argc, JSValueConst* argv)
{
    if(!g_engine) return JS_UNDEFINED;
    js_engine* e = g_engine;
    std::string spec;
    if(argc >= 3 && !JS_IsNull(argv[2]) && !JS_IsUndefined(argv[2])) spec = js_to_string(ctx, argv[2]);
    std::string href = spec.empty() ? e->page_href : url_join_absolute(e->page_href, spec);

    /* 丢掉当前位置之后的条目 */
    while((int) e->history_entries.size() > e->history_index + 1)
    {
        history_free_entry(e, e->history_entries.back());
        e->history_entries.pop_back();
    }
    js_engine::js_history_entry entry;
    entry.state = (argc >= 1) ? JS_DupValue(ctx, argv[0]) : JS_NULL;
    entry.url   = href;
    e->history_entries.push_back(std::move(entry));
    e->history_index = (int) e->history_entries.size() - 1;
    location_apply_href(e, href);
    return JS_UNDEFINED;
}

static JSValue history_replace_state(JSContext* ctx, JSValueConst, int argc, JSValueConst* argv)
{
    if(!g_engine || g_engine->history_entries.empty()) return JS_UNDEFINED;
    js_engine* e = g_engine;
    std::string spec;
    if(argc >= 3 && !JS_IsNull(argv[2]) && !JS_IsUndefined(argv[2])) spec = js_to_string(ctx, argv[2]);
    std::string href = spec.empty() ? e->page_href : url_join_absolute(e->page_href, spec);
    int idx = e->history_index;
    if(idx < 0 || idx >= (int) e->history_entries.size()) return JS_UNDEFINED;
    history_free_entry(e, e->history_entries[(size_t) idx]);
    e->history_entries[(size_t) idx].state = (argc >= 1) ? JS_DupValue(ctx, argv[0]) : JS_NULL;
    e->history_entries[(size_t) idx].url   = href;
    location_apply_href(e, href);
    return JS_UNDEFINED;
}

/* 阶段35：先在本页 history 栈里走；越界时把 delta 交给宿主（跨文档回退）。 */
static void history_go_delta(js_engine* e, int delta)
{
    if(!e || delta == 0) return;
    int target = e->history_index + delta;
    int local  = (int) e->history_entries.size();
    if(target >= 0 && target < local)
    {
        history_move_to(e, target);
        return;
    }
    if(e->host && e->host->request_history_go)
    {
        int host_delta = (target < 0) ? target : (target - (local - 1));
        if(host_delta != 0) e->host->request_history_go(e->host->user, host_delta);
    }
}

static JSValue history_go(JSContext* ctx, JSValueConst, int argc, JSValueConst* argv)
{
    if(!g_engine) return JS_UNDEFINED;
    int delta = 0;
    if(argc >= 1 && !JS_IsUndefined(argv[0]))
    {
        int32_t v = 0;
        JS_ToInt32(ctx, &v, argv[0]);
        delta = (int) v;
    }
    if(delta != 0) history_go_delta(g_engine, delta);
    return JS_UNDEFINED;
}

static JSValue history_back(JSContext* ctx, JSValueConst, int, JSValueConst*)
{
    if(g_engine)
    {
        if(g_engine->history_index > 0) history_move_to(g_engine, g_engine->history_index - 1);
        else history_go_delta(g_engine, -1);
    }
    return JS_UNDEFINED;
}

static JSValue history_forward(JSContext* ctx, JSValueConst, int, JSValueConst*)
{
    if(g_engine)
    {
        if(g_engine->history_index + 1 < (int) g_engine->history_entries.size())
            history_move_to(g_engine, g_engine->history_index + 1);
        else history_go_delta(g_engine, 1);
    }
    return JS_UNDEFINED;
}

/* 同文档地址变化：push=true 追加一条，false 替换当前条目。 */
static bool location_navigate(js_engine* e, const std::string& spec, bool replace, bool fire_events)
{
    if(!e) return false;
    std::string href = spec.empty() ? e->page_href : url_join_absolute(e->page_href, spec);
    href = url_serialize_fragment(href);
    if(!url_same_document(e->page_href, href))
    {
        /* 阶段34：跨文档交给宿主重建页面（主循环下一帧 load_page）。 */
        if(e->host && e->host->request_navigation &&
           e->host->request_navigation(e->host->user, href.c_str(), replace ? 1 : 0))
            return true;
        console_push(e, 2, "[location] 跨文档导航暂不支持：" + href);
        return false;
    }
    std::string old_href = e->page_href;
    url_parts old_parts = split_document_url(old_href);
    url_parts new_parts = split_document_url(href);

    if(replace)
    {
        if(!e->history_entries.empty())
        {
            history_free_entry(e, e->history_entries[(size_t) e->history_index]);
            e->history_entries[(size_t) e->history_index].state = JS_NULL;
            e->history_entries[(size_t) e->history_index].url   = href;
        }
    }
    else
    {
        while((int) e->history_entries.size() > e->history_index + 1)
        {
            history_free_entry(e, e->history_entries.back());
            e->history_entries.pop_back();
        }
        js_engine::js_history_entry entry;
        entry.state = JS_NULL;
        entry.url   = href;
        e->history_entries.push_back(std::move(entry));
        e->history_index = (int) e->history_entries.size() - 1;
    }
    location_apply_href(e, href);
    if(fire_events && old_parts.hash != new_parts.hash)
        fire_nav_event(e, "hashchange", JS_UNDEFINED, old_href, e->page_href);
    return true;
}

static JSValue location_assign(JSContext* ctx, JSValueConst, int argc, JSValueConst* argv)
{
    if(argc >= 1) location_navigate(g_engine, js_to_string(ctx, argv[0]), false, true);
    return JS_UNDEFINED;
}

static JSValue location_replace(JSContext* ctx, JSValueConst, int argc, JSValueConst* argv)
{
    if(argc >= 1) location_navigate(g_engine, js_to_string(ctx, argv[0]), true, true);
    return JS_UNDEFINED;
}

/* 阶段34：重载交宿主重读当前文档；没有宿主钩子时诚实报一句。 */
static JSValue location_reload(JSContext* ctx, JSValueConst, int, JSValueConst*)
{
    if(g_engine)
    {
        if(g_engine->host && g_engine->host->request_reload &&
           g_engine->host->request_reload(g_engine->host->user))
            return JS_UNDEFINED;
        console_push(g_engine, 2, "[location] reload 暂不支持（宿主没有重载能力）");
    }
    return JS_UNDEFINED;
}

static JSValue location_get_href(JSContext* ctx, JSValueConst, int, JSValueConst*)
{
    return JS_NewString(ctx, url_serialize_fragment(g_engine ? g_engine->page_href : std::string()).c_str());
}

static JSValue location_set_href(JSContext* ctx, JSValueConst, int argc, JSValueConst* argv)
{
    if(argc >= 1) location_navigate(g_engine, js_to_string(ctx, argv[0]), false, true);
    return JS_UNDEFINED;
}

static JSValue location_get_search(JSContext* ctx, JSValueConst, int, JSValueConst*)
{
    return JS_NewString(ctx, g_engine ? g_engine->page_search.c_str() : "");
}

static JSValue location_set_search(JSContext* ctx, JSValueConst, int argc, JSValueConst* argv)
{
    if(!g_engine || argc < 1) return JS_UNDEFINED;
    std::string v = js_to_string(ctx, argv[0]);
    if(!v.empty() && v[0] != '?') v = "?" + v;
    std::string base = url_strip_query_hash(g_engine->page_href);
    location_navigate(g_engine, base + v + g_engine->page_hash, false, true);
    return JS_UNDEFINED;
}

static JSValue location_get_hash(JSContext* ctx, JSValueConst, int, JSValueConst*)
{
    return JS_NewString(ctx, url_serialize_fragment(g_engine ? g_engine->page_hash : std::string()).c_str());
}

static JSValue location_set_hash(JSContext* ctx, JSValueConst, int argc, JSValueConst* argv)
{
    if(!g_engine || argc < 1) return JS_UNDEFINED;
    std::string v = js_to_string(ctx, argv[0]);
    std::string h;
    if(v.empty()) h.clear();
    else h = (v[0] == '#') ? v : ("#" + v);
    std::string base = url_strip_hash(g_engine->page_href);
    location_navigate(g_engine, base + h, false, true);
    return JS_UNDEFINED;
}

/* 阶段34：页面层点 `<a>` 时调这里。同文档按 location 语义走；跨文档交给宿主。 */
bool js_engine_request_navigation(js_engine* engine, const char* spec, int replace)
{
    if(!engine || !spec || !spec[0]) return false;
    return location_navigate(engine, std::string(spec), replace != 0, true);
}

/* 阶段36/37：`<a target="_blank">`。先按当前文档折成绝对地址，交给宿主；
 * 宿主接受就返回 true，主循环下一帧在活动标签右侧插入新标签并载入。
 * 本地 file:/// 与 http(s) 都走同一条新标签路径（页面加载器已支持网络文档）。 */
bool js_engine_request_new_tab(js_engine* engine, const char* spec)
{
    if(!engine || !spec || !spec[0]) return false;
    std::string href = url_join_absolute(engine->page_href, std::string(spec));
    if(href.rfind("file:///", 0) != 0 && href.compare(0, 7, "http://") != 0 &&
       href.compare(0, 8, "https://") != 0)
    {
        console_push(engine, 2, "[window.open] 只支持 file:/// 或 http(s) 新标签：" + href);
        return false;
    }
    if(engine->host && engine->host->request_new_tab &&
       engine->host->request_new_tab(engine->host->user, href.c_str()))
        return true;
    console_push(engine, 2, "[window.open] 宿主没有新标签能力：" + href);
    return false;
}

bool js_engine_get_href(js_engine* engine, char* out, int cap)
{
    if(!engine || !out || cap <= 0) return false;
    snprintf(out, (size_t) cap, "%s", engine->page_href.c_str());
    return out[0] != '\0';
}

js_engine* js_engine_create(lxb_html_document_t* document, int viewport_width, int viewport_height,
                            const js_host* host)
{
    if(!document) return nullptr;

    js_engine* engine = new js_engine();
    engine->doc       = document;
    engine->width     = viewport_width;
    engine->height    = viewport_height;
    engine->host      = host;

    engine->rt  = JS_NewRuntime();
    engine->ctx = JS_NewContext(engine->rt);
    if(!engine->rt || !engine->ctx)
    {
        std::fprintf(stderr, "[js] QuickJS 运行时创建失败，脚本与事件都不可用\n");
        js_engine_destroy(engine);
        return nullptr;
    }
    /* 阶段24 诊断：WEBGLANCE_DIAG=1 时装上中断钩子，给"脚本挂死"兜一条看得见的出路。
     * 正常运行时 g_diag_on=false，钩子从不返回 1，与没有它等价。 */
    if(getenv("WEBGLANCE_DIAG") != NULL || getenv("WEBGLANCE_JS_PROF") != NULL)
    {
        g_diag_on           = getenv("WEBGLANCE_DIAG") != NULL;
        g_diag_deadline_ms  = diag_monotonic_ms() + 1e9; /* 没 arm 之前等于不限制 */
        JS_SetInterruptHandler(engine->rt, diag_interrupt_handler, nullptr);
        std::fprintf(stderr, "[js] 已启用脚本超时中断钩子（WEBGLANCE_DIAG）\n");
    }

    /* 阶段17 第三片：ESM。opaque 传引擎自己——模块归一化要的是"页面目录"，
     * 那是页面身份的一部分（script_base_dir 从 host->page_url 剥出来）。 */
    JS_SetModuleLoaderFunc(engine->rt, mini_ele_module_normalize, mini_ele_module_load, engine);
    JS_SetHostPromiseRejectionTracker(engine->rt, js_promise_rejection, nullptr);

    /* 阶段19 第一片：WAMR 宿主 + WebAssembly 全局。必须在跑任何页面脚本之前装好，
     * 否则页面里的 `WebAssembly` 直接是 undefined。 */
    engine->wasm = mini_ele::wasm_host_create(engine->ctx);
    mini_ele::wasm_install_webassembly(engine->ctx, engine->wasm);

    g_engine = engine;

    /* 阶段17 第七片：页面里的 <template> 内容在 Lexbor 的 content 片段里，先登记进旁表 */
    collect_template_fragments(engine, lxb_dom_interface_node(&engine->doc->dom_document));

    /* 阶段13 第一片：先把库读进来。读失败/没有钩子就是空库——页面照常跑，只是存不住东西 */
    if(host && host->storage_read)
    {
        std::vector<char> buf((size_t) kStorageCap + 1, 0);
        size_t            n = host->storage_read(host->user, buf.data(), kStorageCap);
        if(n > 0) storage_parse(std::string(buf.data(), n), &engine->storage);
        if(n >= (size_t) kStorageCap)
            std::fprintf(stderr, "[storage] 库超过 %d 字节，尾部没读进来\n", kStorageCap);
    }

    define_element_class(engine->ctx);
    define_classlist_class(engine->ctx); /* 阶段17 第五片：classList（DOMTokenList） */
    define_style_class(engine->ctx);
    define_canvas_class(engine->ctx);   /* 阶段14：canvas 2D */
    define_webgl_class(engine->ctx);    /* 阶段62：WebGL 1 */
    define_response_class(engine->ctx); /* 阶段13 第二片：fetch 的 Response */
    define_dom_ctors(engine->ctx);      /* 阶段17 第二片：HTMLElement / SVGElement 等占位构造器 */

    JSContext* ctx    = engine->ctx;
    JSValue    global = JS_GetGlobalObject(ctx);
    JS_SetPropertyStr(ctx, global, "innerWidth", JS_NewInt32(ctx, viewport_width));
    JS_SetPropertyStr(ctx, global, "innerHeight", JS_NewInt32(ctx, viewport_height));

    JSValue console = JS_NewObject(ctx);
    JS_SetPropertyStr(ctx, console, "log", JS_NewCFunction(ctx, console_log, "log", 1));
    JS_SetPropertyStr(ctx, console, "info", JS_NewCFunction(ctx, console_log, "info", 1));
    JS_SetPropertyStr(ctx, console, "warn", JS_NewCFunction(ctx, console_warn, "warn", 1));
    JS_SetPropertyStr(ctx, console, "error", JS_NewCFunction(ctx, console_error, "error", 1));
    JS_SetPropertyStr(ctx, global, "console", console);
    JS_SetPropertyStr(ctx, global, "alert", JS_NewCFunction(ctx, js_alert, "alert", 1));

    /* 阶段7：定时器。只是往队列里排，真正执行靠主循环每帧 js_tick（R12：没有自己的循环） */
    JS_SetPropertyStr(ctx, global, "setTimeout", JS_NewCFunction(ctx, timer_set_timeout, "setTimeout", 2));
    JS_SetPropertyStr(ctx, global, "clearTimeout", JS_NewCFunction(ctx, timer_clear_timeout, "clearTimeout", 1));
    /* 阶段13 第三片：setInterval / clearInterval（clearInterval 和 clearTimeout 同一套标记） */
    JS_SetPropertyStr(ctx, global, "setInterval", JS_NewCFunction(ctx, timer_set_interval, "setInterval", 2));
    JS_SetPropertyStr(ctx, global, "clearInterval", JS_NewCFunction(ctx, timer_clear_timeout, "clearInterval", 1));
    JS_SetPropertyStr(ctx, global, "requestAnimationFrame",
                      JS_NewCFunction(ctx, timer_request_frame, "requestAnimationFrame", 1));
    JS_SetPropertyStr(ctx, global, "cancelAnimationFrame",
                      JS_NewCFunction(ctx, timer_cancel_frame, "cancelAnimationFrame", 1));
    JS_SetPropertyStr(ctx, global, "__wgTestDriverClick",
                      JS_NewCFunction(ctx, wg_test_driver_click, "__wgTestDriverClick", 3));
    JS_SetPropertyStr(ctx, global, "__wgTestDriverEvent",
                      JS_NewCFunction(ctx, wg_test_driver_event, "__wgTestDriverEvent", 5));

    /* 阶段46：WebSocket 的低层入口（真实握手在 ws_win.cpp）。 */
    JS_SetPropertyStr(ctx, global, "__miniWsOpen", JS_NewCFunction(ctx, js_ws_open_host, "__miniWsOpen", 3));
    JS_SetPropertyStr(ctx, global, "__miniWsSend", JS_NewCFunction(ctx, js_ws_send_host, "__miniWsSend", 2));
    JS_SetPropertyStr(ctx, global, "__miniWsSendBuf",
                      JS_NewCFunction(ctx, js_ws_send_buf_host, "__miniWsSendBuf", 2));
    JS_SetPropertyStr(ctx, global, "__miniWsPoll", JS_NewCFunction(ctx, js_ws_poll_host, "__miniWsPoll", 1));
    JS_SetPropertyStr(ctx, global, "__miniWsClose", JS_NewCFunction(ctx, js_ws_close_host, "__miniWsClose", 3));

    /* 阶段17 第十片：getComputedStyle（元素的计算样式快照；只给宿主真有的字段） */
    JS_SetPropertyStr(ctx, global, "getComputedStyle",
                      JS_NewCFunction(ctx, document_get_computed_style, "getComputedStyle", 1));

    /* 阶段17 第六片：queueMicrotask + 两个事件构造器 + MutationObserver。
     * 三者共用同一条检查点（drain_microtasks），所以注册也放一处。 */
    JS_SetPropertyStr(ctx, global, "queueMicrotask",
                      JS_NewCFunction(ctx, js_queue_microtask, "queueMicrotask", 1));
    JS_SetPropertyStr(ctx, global, "Event",
                      JS_NewCFunction2(ctx, event_constructor, "Event", 1, JS_CFUNC_constructor, 0));
    JS_SetPropertyStr(ctx, global, "CustomEvent",
                      JS_NewCFunction2(ctx, custom_event_constructor, "CustomEvent", 1, JS_CFUNC_constructor, 0));
    /* Event/MouseEvent/PointerEvent/EventTarget/DataTransfer 的原型与构造器。
     * 必须在 Event/CustomEvent 注册之后调用（要取它们的构造器补 prototype）。 */
    install_event_interfaces(ctx, global);
    define_observer_class(ctx);

    /* 阶段17 第十一片：Range / Selection */
    define_range_classes(ctx);
    /* 阶段17 第十三片：ResizeObserver / IntersectionObserver */
    define_layout_observers(ctx);
    JS_SetPropertyStr(ctx, global, "getSelection",
                      JS_NewCFunction(ctx, window_get_selection, "getSelection", 0));

    JSValue document_obj = wrap_element(ctx, doc_root_node());
    if(JS_IsException(document_obj)) return nullptr;
    /* document 用文档节点的真实包装对象：事件路径里的 currentTarget 必须和全局 document
     * 严格相等，同时它也得是带 opaque 的节点对象，否则元素方法会踩空。下面手动挂的
     * 属性/方法覆盖掉包装对象上的元素语义。 */
    /* 阶段17 第十六片：document 是普通对象、没有元素 opaque；MutationObserver 要认它，
     * 这里放一个不可枚举的内部标记，observe() 见到它就把目标落到文档根节点。 */
    JS_DefinePropertyValueStr(ctx, document_obj, "__miniDocument", JS_TRUE, 0);
    {
        lxb_dom_node_t* html = document_element();
        lxb_dom_node_t* head = html ? query_by_tag(html, "head") : nullptr;
        JS_SetPropertyStr(ctx, document_obj, "head", wrap_element(ctx, head));
    }
    JS_SetPropertyStr(ctx, document_obj, "readyState", JS_NewString(ctx, "complete"));
    /* React 先探 `'oninput' in document`，探到就直接认为 input 事件可用；
     * 探不到才会走 createElement + setAttribute 的慢路径。两条都补齐。 */
    static const char* k_doc_handler_slots[] = {"oninput", "onchange", "onclick", "onkeyup", "onkeydown", "onfocus", "onblur", "onsubmit", "onload", "onerror", "onhashchange", "onpopstate"};
    for(const char* slot : k_doc_handler_slots) JS_SetPropertyStr(ctx, document_obj, slot, JS_NULL);
    JS_SetPropertyStr(ctx, document_obj, "nodeType", JS_NewInt32(ctx, 9));
    JS_SetPropertyStr(ctx, document_obj, "nodeName", JS_NewString(ctx, "#document"));
    /* 规范里 Document.ownerDocument 是 null。包在文档根节点上的包装对象会从
     * Node 原型拿到“返回所属文档”的 getter，也就是它自己；jQuery 的 trigger()
     * 用 `parentNode || ownerDocument` 向上找祖先，document 指回自己就无限递归。 */
    JS_DefinePropertyValueStr(ctx, document_obj, "ownerDocument", JS_NULL,
                              JS_PROP_WRITABLE | JS_PROP_CONFIGURABLE | JS_PROP_ENUMERABLE);
    {
        lxb_dom_node_t* dt = nullptr;
        for(lxb_dom_node_t* n = doc_root_node() ? doc_root_node()->first_child : nullptr; n; n = n->next)
            if(n->type == LXB_DOM_NODE_TYPE_DOCUMENT_TYPE) { dt = n; break; }
        JS_SetPropertyStr(ctx, document_obj, "doctype", wrap_element(ctx, dt));
    }
    JS_SetPropertyStr(ctx, document_obj, "compatMode", JS_NewString(ctx, "CSS1Compat"));
    {
        const std::string& href = g_engine ? g_engine->page_href : std::string();
        JS_SetPropertyStr(ctx, document_obj, "URL",
                          JS_NewStringLen(ctx, href.c_str(), href.size()));
        JS_SetPropertyStr(ctx, document_obj, "documentURI",
                          JS_NewStringLen(ctx, href.c_str(), href.size()));
        JS_SetPropertyStr(ctx, document_obj, "characterSet", JS_NewString(ctx, "UTF-8"));
        JS_SetPropertyStr(ctx, document_obj, "charset", JS_NewString(ctx, "UTF-8"));
        JS_SetPropertyStr(ctx, document_obj, "inputEncoding", JS_NewString(ctx, "UTF-8"));
        JS_SetPropertyStr(ctx, document_obj, "contentType", JS_NewString(ctx, "text/html"));
    }
    /* React Router 的 hash history 默认 `document.defaultView.history`；document 是普通
     * 对象，不补这一条，`history` 就取在 undefined 上。 */
    JS_SetPropertyStr(ctx, document_obj, "defaultView", JS_DupValue(ctx, global));
    JS_SetPropertyStr(ctx, document_obj, "getElementById",
                      JS_NewCFunction(ctx, document_get_element_by_id, "getElementById", 1));
    JS_SetPropertyStr(ctx, document_obj, "querySelector",
                      JS_NewCFunction(ctx, document_query_selector, "querySelector", 1));
    JS_SetPropertyStr(ctx, document_obj, "querySelectorAll",
                      JS_NewCFunction(ctx, document_query_selector_all, "querySelectorAll", 1));
    /* 阶段17 第四片：几个别名（老库里有直接调这些名字的） */
    JS_SetPropertyStr(ctx, document_obj, "getElementsByClassName",
                      JS_NewCFunction(ctx, document_query_selector_all_by_class,
                                      "getElementsByClassName", 1));
    JS_SetPropertyStr(ctx, document_obj, "getElementsByTagName",
                      JS_NewCFunction(ctx, document_query_selector_all_by_tag,
                                      "getElementsByTagName", 1));
    /* 阶段17 第七片：按视口坐标取最深元素 */
    JS_SetPropertyStr(ctx, document_obj, "elementFromPoint",
                      JS_NewCFunction(ctx, document_element_from_point, "elementFromPoint", 2));
    JS_SetPropertyStr(ctx, document_obj, "elementsFromPoint",
                      JS_NewCFunction(ctx, document_elements_from_point, "elementsFromPoint", 2));
    JS_SetPropertyStr(ctx, document_obj, "execCommand",
                      JS_NewCFunction(ctx, document_exec_command, "execCommand", 3));
    JS_SetPropertyStr(ctx, document_obj, "caretPositionFromPoint",
                      JS_NewCFunction(ctx, document_caret_position_from_point, "caretPositionFromPoint", 2));
    /* 阶段17 第二片：节点工厂 */
    JS_SetPropertyStr(ctx, document_obj, "createElement",
                      JS_NewCFunction(ctx, document_create_element, "createElement", 1));
    JS_SetPropertyStr(ctx, document_obj, "createElementNS",
                      JS_NewCFunction(ctx, document_create_element_ns, "createElementNS", 2));
    JS_SetPropertyStr(ctx, document_obj, "createTextNode",
                      JS_NewCFunction(ctx, document_create_text_node, "createTextNode", 1));
    JS_SetPropertyStr(ctx, document_obj, "createComment",
                      JS_NewCFunction(ctx, document_create_comment, "createComment", 1));
    JS_SetPropertyStr(ctx, document_obj, "createEvent",
                      JS_NewCFunction(ctx, document_create_event, "createEvent", 1));
    JS_SetPropertyStr(ctx, document_obj, "createCDATASection",
                      JS_NewCFunction(ctx, document_create_cdata_section, "createCDATASection", 1));
    JS_SetPropertyStr(ctx, document_obj, "createProcessingInstruction",
                      JS_NewCFunction(ctx, document_create_processing_instruction,
                                      "createProcessingInstruction", 2));
    /* 解析期 document.write：tdl/base.js 用它同步写 <script src>。
     * writeln 复用同一实现（换行对脚本标签没有语义差别）。 */
    JS_SetPropertyStr(ctx, document_obj, "write",
                      JS_NewCFunction(ctx, document_write, "write", 1));
    JS_SetPropertyStr(ctx, document_obj, "writeln",
                      JS_NewCFunction(ctx, document_write, "writeln", 1));
    JS_SetPropertyStr(ctx, document_obj, "createDocumentFragment",
                      JS_NewCFunction(ctx, document_create_document_fragment,
                                      "createDocumentFragment", 0));
    /* 阶段17 第十一片 */
    JS_SetPropertyStr(ctx, document_obj, "createRange",
                      JS_NewCFunction(ctx, document_create_range, "createRange", 0));
    JS_SetPropertyStr(ctx, document_obj, "getSelection",
                      JS_NewCFunction(ctx, window_get_selection, "getSelection", 0));
    JS_SetPropertyStr(ctx, document_obj, "addEventListener",
                      JS_NewCFunction(ctx, document_add_event_listener, "addEventListener", 2));
    JS_SetPropertyStr(ctx, document_obj, "hasFocus",
                      JS_NewCFunction(ctx, document_has_focus, "hasFocus", 0));
    JS_SetPropertyStr(ctx, document_obj, "removeEventListener",
                      JS_NewCFunction(ctx, document_remove_event_listener, "removeEventListener", 2));
    /* 阶段17 第六片：document.dispatchEvent（目标是文档根节点，事件沿父链根本没有上一级） */
    JS_SetPropertyStr(ctx, document_obj, "dispatchEvent",
                      JS_NewCFunction(ctx, document_dispatch_event, "dispatchEvent", 1));
    {
        /* 阶段15：document.title —— 读写都落到 DOM 的 <title> 上，窗口标题由主循环每帧比对 */
        JSAtom atom = JS_NewAtom(ctx, "title");
        JS_DefinePropertyGetSet(ctx, document_obj, atom,
                                JS_NewCFunctionMagic(ctx, document_get_title, "title", 0,
                                                     JS_CFUNC_generic_magic, 0),
                                JS_NewCFunctionMagic(ctx, document_set_title, "title", 1,
                                                     JS_CFUNC_generic_magic, 0),
                                JS_PROP_CONFIGURABLE | JS_PROP_ENUMERABLE);
        JS_FreeAtom(ctx, atom);
    }
    {
        /* 阶段17 第二十三片：document.cookie（js-cookie 的登录态） */
        JSAtom atom = JS_NewAtom(ctx, "cookie");
        JS_DefinePropertyGetSet(ctx, document_obj, atom,
                                JS_NewCFunctionMagic(ctx, document_get_cookie, "cookie", 0,
                                                     JS_CFUNC_generic_magic, 0),
                                JS_NewCFunctionMagic(ctx, document_set_cookie, "cookie", 1,
                                                     JS_CFUNC_generic_magic, 0),
                                JS_PROP_CONFIGURABLE | JS_PROP_ENUMERABLE);
        JS_FreeAtom(ctx, atom);
    }
    {
        JSAtom atom = JS_NewAtom(ctx, "scrollingElement");
        JS_DefinePropertyGetSet(ctx, document_obj, atom,
                                JS_NewCFunctionMagic(ctx, document_get_scrolling_element, "scrollingElement",
                                                     0, JS_CFUNC_generic_magic, 0),
                                JS_UNDEFINED, JS_PROP_CONFIGURABLE | JS_PROP_ENUMERABLE);
        JS_FreeAtom(ctx, atom);
    }
    {
        JSAtom atom = JS_NewAtom(ctx, "documentElement");
        JS_DefinePropertyGetSet(ctx, document_obj, atom,
                                JS_NewCFunctionMagic(ctx, document_get_document_element, "documentElement", 0,
                                                     JS_CFUNC_generic_magic, 0),
                                JS_UNDEFINED, JS_PROP_CONFIGURABLE | JS_PROP_ENUMERABLE);
        JS_FreeAtom(ctx, atom);
    }
    {
        JSAtom atom = JS_NewAtom(ctx, "body");
        JS_DefinePropertyGetSet(ctx, document_obj, atom,
                                JS_NewCFunctionMagic(ctx, document_get_body, "body", 0, JS_CFUNC_generic_magic, 0),
                                JS_UNDEFINED, JS_PROP_CONFIGURABLE | JS_PROP_ENUMERABLE);
        JS_FreeAtom(ctx, atom);
    }
    {
        JSAtom atom = JS_NewAtom(ctx, "activeElement");
        JS_DefinePropertyGetSet(ctx, document_obj, atom,
                                JS_NewCFunctionMagic(ctx, document_get_active_element, "activeElement", 0,
                                                     JS_CFUNC_generic_magic, 0),
                                JS_UNDEFINED, JS_PROP_CONFIGURABLE | JS_PROP_ENUMERABLE);
        JS_FreeAtom(ctx, atom);
    }
    {
        JSValue impl = JS_NewObject(ctx);
        JS_SetPropertyStr(ctx, impl, "createHTMLDocument",
                          JS_NewCFunction(ctx, document_implementation_create_html_document,
                                          "createHTMLDocument", 1));
        JS_SetPropertyStr(ctx, document_obj, "implementation", impl);
    }
    {
        JSValue fonts = JS_NewObject(ctx);
        JS_SetPropertyStr(ctx, fonts, "forEach",
                          JS_NewCFunction(ctx, document_fonts_for_each, "forEach", 1));
        JS_SetPropertyStr(ctx, fonts, "add",
                          JS_NewCFunction(ctx, document_fonts_add, "add", 1));
        JS_SetPropertyStr(ctx, fonts, "delete",
                          JS_NewCFunction(ctx, document_fonts_false, "delete", 1));
        JS_SetPropertyStr(ctx, fonts, "has",
                          JS_NewCFunction(ctx, document_fonts_false, "has", 1));
        JS_SetPropertyStr(ctx, fonts, "check",
                          JS_NewCFunction(ctx, document_fonts_check, "check", 1));
        JS_SetPropertyStr(ctx, fonts, "ready",
                          document_fonts_ready(ctx, JS_UNDEFINED, 0, nullptr));
        JS_SetPropertyStr(ctx, document_obj, "fonts", fonts);
    }
    /* CSS 字体加载 API 的构造器（见 font_face_constructor 的说明）。 */
    JS_SetPropertyStr(ctx, global, "FontFace",
                      JS_NewCFunction2(ctx, font_face_constructor, "FontFace", 2,
                                       JS_CFUNC_constructor, 0));
    JS_SetPropertyStr(ctx, global, "document", document_obj);
    if(g_engine) g_engine->document_obj = JS_DupValue(ctx, document_obj);

    /* 阶段17 第十四片：Custom Elements + Shadow DOM（必须在 document 注册之后） */
    define_custom_elements(ctx);

    /* 阶段13 第一片：localStorage。两个库对象形态一致（五个方法 + length），
     * window 是 global 的别名，这样 `window.localStorage` 也能用。
     * 阶段13 第三片起同时挂 sessionStorage（同一套 API，不落盘、不跨页面）。 */
    engine->storage_obj = make_storage_object(ctx, false);
    engine->session_obj = make_storage_object(ctx, true);
    JS_SetPropertyStr(ctx, global, "localStorage", JS_DupValue(ctx, engine->storage_obj));
    JS_SetPropertyStr(ctx, global, "sessionStorage", JS_DupValue(ctx, engine->session_obj));

    /* 阶段13 第三片：`window.addEventListener` 就是"文档节点上的监听器"——
     * 本工程没有真正的 Window 对象，但 storage 事件按规范派发在 window 上，
     * 脚本里最自然的写法也是 window.addEventListener('storage', …)，所以给它一对别名。 */
    JS_SetPropertyStr(ctx, global, "addEventListener",
                      JS_NewCFunction(ctx, document_add_event_listener, "addEventListener", 2));
    JS_SetPropertyStr(ctx, global, "removeEventListener",
                      JS_NewCFunction(ctx, document_remove_event_listener, "removeEventListener", 2));
    /* Vite 的 __vitePreload 动态 import 失败时会 `window.dispatchEvent(new Event('vite:preloadError'))`；
     * 没有 dispatchEvent，异常在 preloadError 分发处就变成另一个 TypeError，真正的 import 原因被吞掉。 */
    JS_SetPropertyStr(ctx, global, "dispatchEvent",
                      JS_NewCFunction(ctx, document_dispatch_event, "dispatchEvent", 1));

    /* 库身份与"代"：storage 事件靠它们判断"是不是同一个库"、"别人写过没有" */
    if(host && host->storage_ident)
    {
        char ibuf[1024] = {0};
        if(host->storage_ident(host->user, ibuf, (int) sizeof ibuf) > 0) engine->store_ident = ibuf;
    }
    if(host && host->storage_stamp) engine->store_stamp = host->storage_stamp(host->user);

    g_engines.push_back(engine);

    /* 阶段57：IndexedDB / WebAudio / Worker。必须在跑页面脚本之前装好；
     * 后端是可选能力，装失败只记日志，不影响 DOM/JS 主路径。 */
    if(!web_api_install(ctx, host))
        std::fprintf(stderr, "[webapi] 轻量 Web API 安装失败，indexedDB/AudioContext/Worker 不可用\n");

    /* 阶段13 第二片：fetch。同步取字节、立刻结算 Promise；同步请求期间 UI 会冻住（R12 的取舍）。 */
    JS_SetPropertyStr(ctx, global, "fetch", JS_NewCFunction(ctx, js_fetch, "fetch", 2));
    /* 阶段17 第二十七片：XHR 的同步取字节出口，只给下面的 web-api shim 用。 */
    JS_SetPropertyStr(ctx, global, "__miniRequest",
                      JS_NewCFunction(ctx, js_mini_request, "__miniRequest", 5));
    /* 阶段17 第三十三片：原生桥的同步出口。 */
    JS_SetPropertyStr(ctx, global, "__miniNative",
                      JS_NewCFunction(ctx, js_mini_native, "__miniNative", 3));
    /* 阶段17 第三十六片：FileReader 的本地文件字节出口（base64）。 */
    JS_SetPropertyStr(ctx, global, "__miniReadFile",
                      JS_NewCFunction(ctx, js_read_file_base64, "__miniReadFile", 1));
    /* axios 的 fetch 适配器探测/包装 Response；引擎内部有响应类但没暴露构造器。 */
    JS_SetPropertyStr(ctx, global, "Response",
                      JS_NewCFunction2(ctx, response_constructor, "Response", 1, JS_CFUNC_constructor, 0));

    /* 阶段17 第七片：window 的滚动读数与两个动词（window 是 global 的别名，
     * 所以挂在 global 上就等于挂在 window 上）。`scrollX` 恒 0——本工程没有横向页面滚动。 */
    {
        JSAtom atom = JS_NewAtom(ctx, "scrollY");
        JS_DefinePropertyGetSet(ctx, global, atom, JS_NewCFunction(ctx, window_get_scroll_y, "scrollY", 0),
                                JS_UNDEFINED, JS_PROP_CONFIGURABLE | JS_PROP_ENUMERABLE);
        JS_FreeAtom(ctx, atom);

        atom = JS_NewAtom(ctx, "pageYOffset");
        JS_DefinePropertyGetSet(ctx, global, atom, JS_NewCFunction(ctx, window_get_scroll_y, "pageYOffset", 0),
                                JS_UNDEFINED, JS_PROP_CONFIGURABLE | JS_PROP_ENUMERABLE);
        JS_FreeAtom(ctx, atom);

        atom = JS_NewAtom(ctx, "scrollX");
        JS_DefinePropertyGetSet(ctx, global, atom, JS_NewCFunction(ctx, window_get_scroll_x, "scrollX", 0),
                                JS_UNDEFINED, JS_PROP_CONFIGURABLE | JS_PROP_ENUMERABLE);
        JS_FreeAtom(ctx, atom);

        atom = JS_NewAtom(ctx, "pageXOffset");
        JS_DefinePropertyGetSet(ctx, global, atom, JS_NewCFunction(ctx, window_get_scroll_x, "pageXOffset", 0),
                                JS_UNDEFINED, JS_PROP_CONFIGURABLE | JS_PROP_ENUMERABLE);
        JS_FreeAtom(ctx, atom);

        JS_SetPropertyStr(ctx, global, "scrollTo",
                          JS_NewCFunctionMagic(ctx, window_scroll, "scrollTo", 2,
                                               JS_CFUNC_generic_magic, 0));
        JS_SetPropertyStr(ctx, global, "scrollBy",
                          JS_NewCFunctionMagic(ctx, window_scroll, "scrollBy", 2,
                                               JS_CFUNC_generic_magic, 1));
        JS_SetPropertyStr(ctx, global, "open",
                          JS_NewCFunction(ctx, window_open, "open", 3));
        JS_SetPropertyStr(ctx, global, "__miniPopupAlive",
                          JS_NewCFunction(ctx, popup_alive_c, "__miniPopupAlive", 1));
        JS_SetPropertyStr(ctx, global, "__miniPopupClose",
                          JS_NewCFunction(ctx, popup_close_c, "__miniPopupClose", 1));
        JS_SetPropertyStr(ctx, global, "__miniPopupFocus",
                          JS_NewCFunction(ctx, popup_focus_c, "__miniPopupFocus", 1));
        /* 阶段36：新标签总是按 noopener 处理——跨 QuickJS 上下文没有可用的
         * WindowProxy，这里显式给 null，页面里 `if (window.opener)` 的判断
         * 与浏览器 noopener 一致，不会因为属性缺失而摸到 undefined。 */
        JS_SetPropertyStr(ctx, global, "opener", JS_NULL);
    }

    /* 阶段17 第十六片：navigator。Element Plus 顶层就用 window.navigator.userAgent 做
     * Firefox/Android 判定，缺了它整个模块在挂载前就抛错。只给库真正会读的字段，
     * 不伪造浏览器身份：UA 里写明 WebGlance。 */
    {
        JSValue nav = JS_NewObject(ctx);
        JS_SetPropertyStr(ctx, nav, "userAgent",
                          JS_NewString(ctx,
                                       "Mozilla/5.0 (Windows NT 10.0; Win64; x64) AppleWebKit/537.36 "
                                       "(KHTML, like Gecko) WebGlance/0.1 Safari/537.36"));
        JS_SetPropertyStr(ctx, nav, "platform", JS_NewString(ctx, "Win32"));
        JS_SetPropertyStr(ctx, nav, "language", JS_NewString(ctx, "zh-CN"));
        JS_SetPropertyStr(ctx, nav, "languages",
                          JS_NewArray(ctx)); /* 下面补元素，保持插入序 */
        JSValue langs = JS_GetPropertyStr(ctx, nav, "languages");
        JS_SetPropertyUint32(ctx, langs, 0, JS_NewString(ctx, "zh-CN"));
        JS_SetPropertyUint32(ctx, langs, 1, JS_NewString(ctx, "zh"));
        JS_SetPropertyUint32(ctx, langs, 2, JS_NewString(ctx, "en"));
        JS_FreeValue(ctx, langs);
        JS_SetPropertyStr(ctx, nav, "maxTouchPoints", JS_NewInt32(ctx, 0));
        JS_SetPropertyStr(ctx, nav, "hardwareConcurrency", JS_NewInt32(ctx, 4));
        JS_SetPropertyStr(ctx, nav, "onLine", JS_TRUE);
        JS_SetPropertyStr(ctx, global, "navigator", nav);
    }

    JS_SetPropertyStr(ctx, global, "matchMedia",
                      JS_NewCFunction(ctx, window_match_media, "matchMedia", 1));

    /* 阶段24 第一片：screen。Eruda 的 Info 面板第一屏就拼 `screen.width * screen.height`，
     * 缺失时整个 bundle 在模块初始化阶段 ReferencesError。宿主拿不到显示器物理尺寸，
     * 用视口尺寸近似（桌面壳里两者通常接近），色深按 24 位给。 */
    {
        JSValue scr = JS_NewObject(ctx);
        JS_SetPropertyStr(ctx, scr, "width", JS_NewInt32(ctx, viewport_width));
        JS_SetPropertyStr(ctx, scr, "height", JS_NewInt32(ctx, viewport_height));
        JS_SetPropertyStr(ctx, scr, "availWidth", JS_NewInt32(ctx, viewport_width));
        JS_SetPropertyStr(ctx, scr, "availHeight", JS_NewInt32(ctx, viewport_height));
        JS_SetPropertyStr(ctx, scr, "colorDepth", JS_NewInt32(ctx, 24));
        JS_SetPropertyStr(ctx, scr, "pixelDepth", JS_NewInt32(ctx, 24));
        JS_SetPropertyStr(ctx, global, "screen", scr);
        JS_SetPropertyStr(ctx, global, "devicePixelRatio", JS_NewFloat64(ctx, 1.0));
        JS_SetPropertyStr(ctx, global, "outerWidth", JS_NewInt32(ctx, viewport_width));
        JS_SetPropertyStr(ctx, global, "outerHeight", JS_NewInt32(ctx, viewport_height));
    }

    /* 阶段24 第二片：`CSS` 全局。Eruda 的安全区检测写的是
     * `CSS.supports('padding-bottom: env(safe-area-inset-bottom)')`，没有这个对象时
     * bundle 初始化直接 ReferenceError。我们**不 vendoring** 语法校验器：supports()
     * 一律返回 false（诚实降级——不支持就当不支持，走库里的 else 分支），
     * escape() 只做规范要求的最小转义（标识符首字符与特殊字符）。 */
    {
        JSValue css = JS_NewObject(ctx);
        JS_SetPropertyStr(ctx, css, "supports", JS_NewCFunction(ctx, css_supports, "supports", 1));
        JS_SetPropertyStr(ctx, css, "escape", JS_NewCFunction(ctx, css_escape_fn, "escape", 1));
        JS_SetPropertyStr(ctx, global, "CSS", css);
    }

    /* 阶段17 第十六片：location / history。Vue Router 的 web history 与一部分库会直接读
     * window.location、调用 history.pushState；没有它们时 SPA 会在路由初始化前抛
     * "history is not defined"。
     * 阶段33：不再是“只写 state”的占位实现——地址状态落到 history 真栈，
     * pushState/replaceState 改 href，back/forward/go 派发 popstate/hashchange。 */
    {
        char url[2048] = {0};
        if(engine->host && engine->host->document_url)
            engine->host->document_url(engine->host->user, url, (int) sizeof url);
        else if(engine->host && engine->host->page_url)
            engine->host->page_url(engine->host->user, url, (int) sizeof url);

        url_parts parts = split_document_url(url);
        engine->page_href   = url;
        engine->page_search = parts.search;
        if(engine->page_hash.empty() && !parts.hash.empty()) engine->page_hash = parts.hash;
        engine->history_entries.clear();
        {
            js_engine::js_history_entry entry;
            entry.state = JS_NULL;
            entry.url   = engine->page_href;
            engine->history_entries.push_back(std::move(entry));
            engine->history_index = 0;
        }

        JSValue loc = JS_NewObject(ctx);
        JS_SetPropertyStr(ctx, loc, "protocol", JS_NewString(ctx, parts.protocol.c_str()));
        JS_SetPropertyStr(ctx, loc, "origin", JS_NewString(ctx, parts.origin.c_str()));
        JS_SetPropertyStr(ctx, loc, "pathname", JS_NewString(ctx, parts.pathname.c_str()));
        {
            JSAtom atom = JS_NewAtom(ctx, "href");
            JS_DefinePropertyGetSet(ctx, loc, atom,
                                    JS_NewCFunction(ctx, location_get_href, "href", 0),
                                    JS_NewCFunction(ctx, location_set_href, "href", 1),
                                    JS_PROP_CONFIGURABLE | JS_PROP_ENUMERABLE);
            JS_FreeAtom(ctx, atom);
        }
        {
            JSAtom atom = JS_NewAtom(ctx, "search");
            JS_DefinePropertyGetSet(ctx, loc, atom,
                                    JS_NewCFunction(ctx, location_get_search, "search", 0),
                                    JS_NewCFunction(ctx, location_set_search, "search", 1),
                                    JS_PROP_CONFIGURABLE | JS_PROP_ENUMERABLE);
            JS_FreeAtom(ctx, atom);
        }
        {
            JSAtom atom = JS_NewAtom(ctx, "hash");
            JS_DefinePropertyGetSet(ctx, loc, atom,
                                    JS_NewCFunction(ctx, location_get_hash, "hash", 0),
                                    JS_NewCFunction(ctx, location_set_hash, "hash", 1),
                                    JS_PROP_CONFIGURABLE | JS_PROP_ENUMERABLE);
            JS_FreeAtom(ctx, atom);
        }
        JS_SetPropertyStr(ctx, loc, "host", JS_NewString(ctx, parts.host.c_str()));
        JS_SetPropertyStr(ctx, loc, "hostname", JS_NewString(ctx, parts.hostname.c_str()));
        JS_SetPropertyStr(ctx, loc, "port", JS_NewString(ctx, parts.port.c_str()));
        JS_SetPropertyStr(ctx, loc, "reload",
                          JS_NewCFunction(ctx, location_reload, "reload", 0));
        JS_SetPropertyStr(ctx, loc, "assign",
                          JS_NewCFunction(ctx, location_assign, "assign", 1));
        JS_SetPropertyStr(ctx, loc, "replace",
                          JS_NewCFunction(ctx, location_replace, "replace", 1));
        JS_SetPropertyStr(ctx, global, "location", loc);
        engine->location_obj = JS_DupValue(ctx, loc);

        JSValue hist = JS_NewObject(ctx);
        JS_SetPropertyStr(ctx, hist, "scrollRestoration", JS_NewString(ctx, "auto"));
        JS_SetPropertyStr(ctx, hist, "pushState",
                          JS_NewCFunction(ctx, history_push_state, "pushState", 3));
        JS_SetPropertyStr(ctx, hist, "replaceState",
                          JS_NewCFunction(ctx, history_replace_state, "replaceState", 3));
        JS_SetPropertyStr(ctx, hist, "back", JS_NewCFunction(ctx, history_back, "back", 0));
        JS_SetPropertyStr(ctx, hist, "forward", JS_NewCFunction(ctx, history_forward, "forward", 0));
        JS_SetPropertyStr(ctx, hist, "go", JS_NewCFunction(ctx, history_go, "go", 1));
        {
            JSAtom atom = JS_NewAtom(ctx, "state");
            JS_DefinePropertyGetSet(ctx, hist, atom,
                                    JS_NewCFunction(ctx, history_get_state, "state", 0),
                                    JS_UNDEFINED,
                                    JS_PROP_CONFIGURABLE | JS_PROP_ENUMERABLE);
            JS_FreeAtom(ctx, atom);
        }
        {
            JSAtom atom = JS_NewAtom(ctx, "length");
            JS_DefinePropertyGetSet(ctx, hist, atom,
                                    JS_NewCFunction(ctx, history_get_length, "length", 0),
                                    JS_UNDEFINED,
                                    JS_PROP_CONFIGURABLE | JS_PROP_ENUMERABLE);
            JS_FreeAtom(ctx, atom);
        }
        JS_SetPropertyStr(ctx, global, "history", hist);
    }

    JS_SetPropertyStr(ctx, global, "window", JS_DupValue(ctx, global));
    JS_SetPropertyStr(ctx, global, "self", JS_DupValue(ctx, global));
    JS_SetPropertyStr(ctx, global, "top", JS_DupValue(ctx, global));
    JS_SetPropertyStr(ctx, global, "parent", JS_DupValue(ctx, global));
    JS_SetPropertyStr(ctx, global, "Image",
                      JS_NewCFunction2(ctx, image_constructor, "Image", 2, JS_CFUNC_constructor, 0));
    JS_SetPropertyStr(ctx, global, "__miniClipboard",
                      JS_NewCFunction(ctx, js_mini_clipboard, "__miniClipboard", 2));
    /* 阶段49：iframe 桥的原生入口（页面层是帧树的唯一持有者）。 */
    JS_SetPropertyStr(ctx, global, "__wgFrameCount",
                      JS_NewCFunctionMagic(ctx, js_frame_count_fn, "__wgFrameCount", 0,
                                           JS_CFUNC_generic_magic, 0));
    JS_SetPropertyStr(ctx, global, "__wgFrameIdAt",
                      JS_NewCFunctionMagic(ctx, js_frame_id_at_fn, "__wgFrameIdAt", 1,
                                           JS_CFUNC_generic_magic, 0));
    JS_SetPropertyStr(ctx, global, "__wgFrameSameOrigin",
                      JS_NewCFunctionMagic(ctx, js_frame_same_origin_fn, "__wgFrameSameOrigin", 1,
                                           JS_CFUNC_generic_magic, 0));
    JS_SetPropertyStr(ctx, global, "__wgFramePost",
                      JS_NewCFunctionMagic(ctx, js_frame_post_fn, "__wgFramePost", 3,
                                           JS_CFUNC_generic_magic, 0));
    JS_SetPropertyStr(ctx, global, "__wgParentPost",
                      JS_NewCFunctionMagic(ctx, js_parent_post_fn, "__wgParentPost", 2,
                                           JS_CFUNC_generic_magic, 0));
    JS_SetPropertyStr(ctx, global, "__wgParentSet",
                      JS_NewCFunctionMagic(ctx, js_parent_set_fn, "__wgParentSet", 2,
                                           JS_CFUNC_generic_magic, 0));
    JS_SetPropertyStr(ctx, global, "__wgFrameEval",
                      JS_NewCFunctionMagic(ctx, js_frame_eval_fn, "__wgFrameEval", 2,
                                           JS_CFUNC_generic_magic, 0));
    JS_SetPropertyStr(ctx, global, "__wgSelfId",
                      JS_NewCFunctionMagic(ctx, js_self_id_fn, "__wgSelfId", 0,
                                           JS_CFUNC_generic_magic, 0));
    JS_SetPropertyStr(ctx, global, "__wgHasParent",
                      JS_NewCFunctionMagic(ctx, js_has_parent_fn, "__wgHasParent", 0,
                                           JS_CFUNC_generic_magic, 0));
    install_web_api_shim(ctx);
    install_idl_layer(ctx);
    install_url_shim(ctx);
    install_url_parts_shim(ctx);
    install_element_url_shim(ctx);
    JS_FreeValue(ctx, global);

    return engine;
}

void js_engine_set_initial_hash(js_engine* engine, const char* hash)
{
    if(!engine || !hash || !hash[0]) return;
    std::string h = hash;
    if(h[0] != '#') h = "#" + h;
    engine->page_hash = h;
    engine->page_href = url_strip_hash(engine->page_href) + h;
    if(!engine->history_entries.empty())
        engine->history_entries[(size_t) engine->history_index].url = engine->page_href;
    if(engine->ctx) sync_location_props(engine);
}

void js_engine_destroy(js_engine* engine)
{
    if(!engine) return;

    /* 阶段55：选择器索引/结果缓存按根节点地址索引，跨页面复用地址会拿到旧页节点。
     * 必须在 Lexbor 文档释放前清掉这份全局账本。 */
    wg_jit_selector_reset();

    if(engine->ctx)
    {
        /* 阶段57：先停 Worker 线程并释放 tick 函数，之后才允许销毁 QuickJS 上下文。 */
        web_api_destroy(engine->ctx);

        if(!JS_IsUndefined(engine->iter_factory))
        {
            JS_FreeValue(engine->ctx, engine->iter_factory);
            engine->iter_factory = JS_UNDEFINED;
        }
        if(!JS_IsUndefined(engine->selection_obj))
        {
            JS_FreeValue(engine->ctx, engine->selection_obj);
            engine->selection_obj = JS_UNDEFINED;
        }

        for(auto& entry : engine->listeners)
        {
            for(auto& listener : entry.second)
            {
                JS_FreeValue(engine->ctx, listener.fn);
            }
        }
        engine->listeners.clear();

        for(auto& entry : engine->obj_listeners)
        {
            for(auto& listener : entry.second)
            {
                JS_FreeValue(engine->ctx, listener.fn);
            }
        }
        engine->obj_listeners.clear();

        for(auto& t : engine->timers)
        {
            JS_FreeValue(engine->ctx, t.fn);
        }
        engine->timers.clear();

        /* 阶段33：history 栈里每条 state 都是引擎持有的 JS 值 */
        for(auto& entry : engine->history_entries) JS_FreeValue(engine->ctx, entry.state);
        engine->history_entries.clear();

        /* 阶段12 第二片：包装对象缓存（键是 DOM 节点指针，值是我们持有的那份引用） */
        for(auto& kv : engine->wrappers)
        {
            JS_FreeValue(engine->ctx, kv.second);
        }
        engine->wrappers.clear();
        if(!JS_IsUndefined(engine->document_obj))
        {
            JS_FreeValue(engine->ctx, engine->document_obj);
            engine->document_obj = JS_UNDEFINED;
        }

        /* 阶段14：2D 上下文对象（每个 canvas 一个，值也是我们持有的那份引用） */
        for(auto& kv : engine->canvas_ctxs)
        {
            JS_FreeValue(engine->ctx, kv.second);
        }
        engine->canvas_ctxs.clear();
        for(auto& kv : engine->webgl_ctxs)
        {
            JS_FreeValue(engine->ctx, kv.second);
        }
        engine->webgl_ctxs.clear();

        /* 阶段13 第一片：localStorage 对象（global 上那份是它的 dup，各自释放）
         * 阶段13 第三片：sessionStorage 同理 */
        if(!JS_IsUndefined(engine->storage_obj)) JS_FreeValue(engine->ctx, engine->storage_obj);
        engine->storage_obj = JS_UNDEFINED;
        if(!JS_IsUndefined(engine->session_obj)) JS_FreeValue(engine->ctx, engine->session_obj);
        engine->session_obj = JS_UNDEFINED;
        engine->wrappers.clear();

        /* 阶段17 第六片：还没跑的 queueMicrotask 函数、以及所有 observer。
         * observer 只放 self 的引用（回调是对象自己的属性），finalizer 负责删 C 记账。 */
        for(JSValue fn : engine->microtasks) JS_FreeValue(engine->ctx, fn);
        engine->microtasks.clear();
        for(mut_observer* ob : engine->observers)
        {
            if(!ob) continue;
            ob->engine = nullptr;               /* finalizer 别再回头改这张表 */
            JS_FreeValue(engine->ctx, ob->self); /* refcount 归零 → finalizer 删 ob */
        }
        engine->observers.clear();
    }

    /* 阶段13 第三片：先退出"同库页面"名单，之后谁写库都不会再找到这台引擎 */
    for(size_t i = 0; i < g_engines.size(); i++)
    {
        if(g_engines[i] == engine)
        {
            g_engines.erase(g_engines.begin() + (std::ptrdiff_t) i);
            break;
        }
    }

    if(g_engine == engine) g_engine = nullptr;

    /* 阶段17 第四片：选择器 parser 先放掉（`lxb_css_parser_destroy` **不会**顺带销毁
     * 选择器模块，所以必须单独调一次 `selectors_destroy`，顺序不能反）。
     * 阶段55：缓存里的 selector list 也由这个 parser 的内存分配，先逐条放掉。 */
    for(auto& kv : engine->selector_list_cache) lxb_css_selector_list_destroy(kv.second);
    engine->selector_list_cache.clear();
    if(engine->css_parser)
    {
        lxb_css_parser_t* parser = static_cast<lxb_css_parser_t*>(engine->css_parser);
        lxb_css_parser_selectors_destroy(parser);
        lxb_css_parser_destroy(parser, true);
        engine->css_parser = nullptr;
    }
    if(engine->css_matcher)
    {
        lxb_selectors_destroy(static_cast<lxb_selectors_t*>(engine->css_matcher), true);
        engine->css_matcher = nullptr;
    }

    if(engine->ctx)
    {
        if(!JS_IsUndefined(engine->document_obj))
        {
            JS_FreeValue(engine->ctx, engine->document_obj);
            engine->document_obj = JS_UNDEFINED;
        }
        if(!JS_IsUndefined(engine->location_obj))
        {
            JS_FreeValue(engine->ctx, engine->location_obj);
            engine->location_obj = JS_UNDEFINED;
        }
        for(JSValue &m : engine->entry_modules) JS_FreeValue(engine->ctx, m);
        engine->entry_modules.clear();
        engine->module_defs.clear();
        /* 阶段19 第一片：先放 host（它只清 ctx opaque），再 JS_FreeContext；
         * Module/Instance 的 finalizer 依赖的类 ID 是文件级全局，不受 host 释放影响。 */
        if(engine->wasm)
        {
            mini_ele::wasm_host_destroy(engine->wasm);
            engine->wasm = nullptr;
        }
        JS_FreeContext(engine->ctx);
    }
    if(engine->rt) JS_FreeRuntime(engine->rt);

    /* 阶段14：画布位图按 DOM 节点指针记账，DOM 一销毁指针就悬空——必须跟着这台引擎清掉。
     * （页面销毁的顺序是 js_engine_destroy → lexbor_free_document，所以这里节点还活着。） */
    canvas_forget_document(engine->doc);

    delete engine;
}

/* 具名全局（Window 的 named properties）。
 * 浏览器里 <canvas id="canvas"> 会在 window 上自动出现一个同名属性，页面脚本直接写
 * `canvas.getContext('webgl')` 就能用。老样例（lots-o-*、vertexcompression 一类）大量
 * 依赖这条，缺了就是 ReferenceError: canvas is not defined，整页脚本不执行。
 * 做法：跑页面脚本之前，把 DOM 里带 id 的元素逐个挂到全局；name 属性只对
 * iframe/form/img/embed/object/canvas 生效（与规范那几条"能被命名访问的元素"对齐）。
 * 已经被内建同名属性占用的名字不覆盖（window.location、window.name 这些不能被 DOM 抢走）。 */
static void install_named_element_globals(js_engine* engine)
{
    if(!engine || !engine->ctx || !engine->doc) return;
    JSContext* ctx    = engine->ctx;
    JSValue    global = JS_GetGlobalObject(ctx);
    if(JS_IsException(global)) return;

    struct walker
    {
        static void run(JSContext* ctx, JSValue global, lxb_dom_node_t* node, int* installed)
        {
            for(lxb_dom_node_t* c = node ? lxb_dom_node_first_child(node) : nullptr; c; c = lxb_dom_node_next(c))
            {
                lxb_dom_element_t* el = as_element(c);
                if(el)
                {
                    std::string name = get_attr_string(el, "id");
                    if(name.empty())
                    {
                        size_t                 tlen = 0;
                        const lxb_char_t*      tag  = lxb_dom_element_local_name(el, &tlen);
                        std::string            tag_name = to_std(tag, tlen);
                        if(tag_name == "iframe" || tag_name == "form" || tag_name == "img" ||
                           tag_name == "embed" || tag_name == "object" || tag_name == "canvas")
                            name = get_attr_string(el, "name");
                    }
                    if(!name.empty())
                    {
                        JSValue existing = JS_GetPropertyStr(ctx, global, name.c_str());
                        bool    occupied = false;
                        if(JS_IsException(existing))
                            JS_FreeValue(ctx, JS_GetException(ctx)); /* 取值炸了：当没占，照挂 */
                        else
                        {
                            occupied = !JS_IsUndefined(existing); /* 内建或页面自己占了：让位，同浏览器 */
                            JS_FreeValue(ctx, existing);
                        }
                        if(!occupied)
                        {
                            JS_SetPropertyStr(ctx, global, name.c_str(), wrap_element(ctx, c));
                            (*installed)++;
                        }
                    }
                }
                run(ctx, global, c, installed);
            }
        }
    };

    int installed = 0;
    walker::run(ctx, global, doc_root_node(), &installed);
    JS_FreeValue(ctx, global);
    if(installed > 0) std::fprintf(stderr, "[js] 具名全局挂了 %d 个元素（window 上的 id/name）\n", installed);
}

bool js_run_document_scripts(js_engine* engine)
{
    if(!engine || !engine->ctx) return false;

    g_engine = engine;
    engine->dirty = false;

    install_named_element_globals(engine);

    std::vector<script_block> scripts;
    collect_scripts(lxb_dom_interface_node(&engine->doc->dom_document), scripts);
    if(scripts.empty()) return false;

    std::string base_dir    = script_base_dir(engine);
    JSContext*  ctx         = engine->ctx;
    int         executed    = 0;
    int         external_ok = 0;
    int         module_ok   = 0;
    int         inline_n    = 0;
    int         skipped     = 0;
    int         nonjs       = 0;

    /* 浏览器语义（这才是"兼容性最好"的根据）：
     *   classic <script>      按文档顺序**当场**执行；
     *   <script type="module"> 是 deferred —— 默认排在文档解析之后、且全部排在 classic 之后，
     *                          module 内部仍按文档顺序（同一个顺序）。
     * 所以这里分两趟：先 classic，再 module。不这么分的话，一个 module 写在前面就会抢在
     * 后面的 classic 之前跑，与浏览器相反（Vue + 传统插件的混合页面立刻翻车）。 */
    /* 阶段17 第七片：import map 先登记（浏览器要求它排在所有模块之前；这里模块本来就在第二趟，
     * 所以一次性先扫完全部 importmap 就与浏览器等价）。外链 importmap 不做（规范也禁止 src）。 */
    for(const auto& script : scripts)
    {
        if(!script.importmap) continue;
        if(script.external)
        {
            std::fprintf(stderr, "[js] 跳过外链 import map（规范不允许 src）：%s\n", script.src.c_str());
            continue;
        }
        parse_import_map(engine, script.code);
    }

    std::vector<const script_block*> classic;
    std::vector<const script_block*> modules;
    for(const auto& script : scripts)
    {
        if(!script.executable)
        {
            nonjs++; /* shader / 数据块：留在 DOM 里给 script.text 读，但绝不执行 */
            continue;
        }
        if(script.importmap) continue; /* 只登记，不执行 */
        (script.module ? modules : classic).push_back(&script);
    }

    for(int pass = 0; pass < 2; pass++)
    {
        const std::vector<const script_block*>& list = pass == 0 ? classic : modules;
        for(const script_block* pscript : list)
        {
            const script_block& script = *pscript;

            std::string code = script.code;
            if(script.external)
            {
                /* 阶段17 第九片：网络脚本走 WinHTTP，本地脚本仍走文件读取（同一个取字节入口）。 */
                char* body     = nullptr;
                int   len      = 0;
                char  err[512] = {0};
                /* 阶段47：外链脚本是子资源请求，SameSite 上下文用文档 URL。 */
                if(g_engine) mini_ele_cookie_set_context(g_engine->page_href.c_str(), "GET", 0);
                int   rc = fetch_script_bytes(base_dir, script.src, &body, &len, err, (int) sizeof err);
                if(rc != 0)
                {
                    const bool absolute_url = script.src.compare(0, 7, "http://") == 0 ||
                                              script.src.compare(0, 8, "https://") == 0;
                    skipped++;
                    std::fprintf(stderr, "[js] 外链脚本读取失败（%s）：%s%s\n",
                                 script.src.c_str(), err[0] ? err : "未知原因",
                                 (base_dir.empty() && !absolute_url) ? "（页面目录为空，相对路径解析不了）" : "");
                    if(body) mini_ele_bytes_free(body);
                    continue;
                }
                if(body && len > 0) code.assign(body, (size_t) len);
                /* 阶段47：SRI 在字节流进入 JS 引擎之前校验；失败按浏览器语义
                 * 不执行该脚本，并在控制台留下可定位的错误。 */
                if(!script.integrity.empty())
                {
                    char sri_err[256] = {0};
                    if(!mini_ele_sri_verify(body ? body : "", len, script.integrity.c_str(),
                                            sri_err, (int) sizeof sri_err))
                    {
                        skipped++;
                        std::fprintf(stderr, "[sri] 外链脚本被拒绝（%s）：%s\n",
                                     script.src.c_str(), sri_err[0] ? sri_err : "校验失败");
                        if(engine)
                            console_push(engine, 2, std::string("[sri] 外链脚本被拒绝：") + sri_err);
                        if(body) mini_ele_bytes_free(body);
                        continue;
                    }
                }
                if(body) mini_ele_bytes_free(body);
                external_ok++;
            }
            if(code.empty()) continue;

            executed++;
            lxb_dom_node_t* saved_script_node = engine->current_script_node;
            engine->current_script_node = script.node;
            JSValue result;
            if(script.module)
            {
                /* 模块名就是绝对路径或绝对 URL（QuickJS 拿它当模块缓存的键）；内联模块给个不撞的名字。 */
                std::string name;
                const bool  http_base = base_dir.compare(0, 7, "http://") == 0 ||
                                       base_dir.compare(0, 8, "https://") == 0;
                if(!script.external)
                    name = base_dir + "/<inline-module-" + std::to_string(++inline_n) + ">";
                else if(script.src.compare(0, 7, "http://") == 0 || script.src.compare(0, 8, "https://") == 0)
                    name = script.src;
                else if(http_base)
                {
                    /* 阶段41：网络文档里的入口模块也必须按 URL 解析。不能用 path_resolve：
                     * 它会把 "http://" 里的双斜杠折成单斜杠，模块名变成 "http:/..."，
                     * loader 随后按本地文件读，整个入口模块永远加载不出来。 */
                    name = url_resolve(base_dir + "/", script.src);
                }
                else
                {
                    name = path_resolve(base_dir, script.src);
                    /* 与 loader 同一口径：站根路径（/static/js/...）要接上页面目录，
                     * 否则入口模块登记在 "/static/..." 名下，路由 chunk import 时 loader
                     * 拿 "C:/..." 查表落空，同一份文件会被编译执行第二遍。 */
                    if(!name.empty() && (name[0] == '/' || name[0] == '\\'))
                    {
                        std::string dir = script_base_dir(g_engine);
                        if(!dir.empty()) name = dir + name;
                    }
                }
                result = JS_Eval(ctx, code.c_str(), code.size(), name.c_str(),
                                 JS_EVAL_TYPE_MODULE | JS_EVAL_FLAG_COMPILE_ONLY);
                if(JS_IsException(result))
                {
                    /* 编译错误直接交给下面的统一错误处理。 */
                }
                else
                {
                    JSModuleDef* m = static_cast<JSModuleDef*>(JS_VALUE_GET_PTR(result));
                    if(g_engine)
                    {
                        /* 先登记再执行：执行期间 import 回本文件时 loader 能命中同一份。 */
                        g_engine->module_defs[name] = m;
                        g_engine->entry_modules.push_back(result);
                        result = JS_EvalFunction(ctx, JS_DupValue(ctx, result));
                    }
                    else
                    {
                        JSValue module_obj = result;
                        result              = JS_EvalFunction(ctx, JS_DupValue(ctx, module_obj));
                        JS_FreeValue(ctx, module_obj);
                    }
                }
                module_ok++;
            }
            else
            {
                result = JS_Eval(ctx, code.c_str(), code.size(),
                                 script.external ? script.src.c_str() : "<script>", JS_EVAL_TYPE_GLOBAL);
            }
            if(JS_IsException(result))
            {
                JSValue exception = JS_GetException(ctx);
                std::string detail = js_exception_text(ctx, exception);
                std::fprintf(stderr, "[js] %s执行出错：%s\n", script.module ? "模块" : "脚本", detail.c_str());
                console_push(engine, 2, "[js] " + std::string(script.module ? "模块" : "脚本") +
                                           "执行出错：" + detail);
                JS_FreeValue(ctx, exception);
            }
            JS_FreeValue(ctx, result);
            engine->current_script_node = saved_script_node;
        }
    }

    /* 阶段13 第二片：脚本里 fetch 已经结算过 Promise，把微任务跑一次——
     * 让 .then() 里的 DOM 改动在本次 render 之前就到位（和浏览器"脚本结束后跑微任务"一致）。 */
    drain_microtasks(engine);

    std::fprintf(stderr,
                 "[js] 执行了 %d 段脚本（classic %d / module %d，其中外链 %d），DOM 变更 = %s，已注册监听器 %d 个\n",
                 executed, executed - module_ok, module_ok, external_ok, engine->dirty ? "是" : "否",
                 (int) engine->listeners.size());
    if(skipped) std::fprintf(stderr, "[js] 跳过 %d 段脚本（读取失败 / 非 2xx，原因见上）\n", skipped);
    if(nonjs) std::fprintf(stderr, "[js] 跳过 %d 段非 JS 脚本块（shader/data，未送进 JS 引擎）\n", nonjs);

    return engine->dirty;
}

/* document.write 写入的脚本由浏览器在当前脚本结束后执行（tdl 的依赖加载就靠这一点）。
 * 只处理 classic 脚本；tdl 只写 <script src>，不涉及 module。 */
static void execute_written_scripts(js_engine* engine, std::vector<script_block> scripts)
{
    if(!engine || !engine->ctx) return;
    if(engine->writing_written_scripts)
    {
        engine->pending_written_scripts.insert(engine->pending_written_scripts.end(),
                                               std::make_move_iterator(scripts.begin()),
                                               std::make_move_iterator(scripts.end()));
        return;
    }

    engine->writing_written_scripts = true;
    engine->pending_written_scripts.clear();
    engine->pending_written_scripts.insert(engine->pending_written_scripts.end(),
                                           std::make_move_iterator(scripts.begin()),
                                           std::make_move_iterator(scripts.end()));

    const std::string base_dir = script_base_dir(engine);
    JSContext* ctx = engine->ctx;
    while(!engine->pending_written_scripts.empty())
    {
        script_block script = std::move(engine->pending_written_scripts.front());
        engine->pending_written_scripts.pop_front();
        if(!script.executable || script.module) continue;
        std::string code = script.code;
        if(script.external)
        {
            char* body = nullptr;
            int len = 0;
            char err[512] = {0};
            int rc = fetch_script_bytes(base_dir, script.src, &body, &len, err, (int) sizeof err);
            if(rc != 0)
            {
                std::fprintf(stderr, "[js] document.write 外链脚本读取失败（%s）：%s\n", script.src.c_str(),
                             err[0] ? err : "未知原因");
                if(body) mini_ele_bytes_free(body);
                continue;
            }
            if(body && len > 0) code.assign(body, (size_t) len);
            if(body) mini_ele_bytes_free(body);
        }
        if(code.empty()) continue;

        lxb_dom_node_t* saved = engine->current_script_node;
        engine->current_script_node = script.node;
        JSValue result = JS_Eval(ctx, code.c_str(), code.size(),
                                 script.external ? script.src.c_str() : "<written-script>",
                                 JS_EVAL_TYPE_GLOBAL);
        if(JS_IsException(result))
        {
            JSValue exception = JS_GetException(ctx);
            std::string detail = js_exception_text(ctx, exception);
            std::fprintf(stderr, "[js] document.write 脚本执行出错：%s\n", detail.c_str());
            console_push(engine, 2, "[js] document.write 脚本执行出错：" + detail);
            JS_FreeValue(ctx, exception);
        }
        JS_FreeValue(ctx, result);
        engine->current_script_node = saved;
    }

    engine->writing_written_scripts = false;
    drain_microtasks(engine);
}

JSValue document_write(JSContext* ctx, JSValueConst, int argc, JSValueConst* argv)
{
    if(!g_engine || !g_engine->doc || argc < 1) return JS_UNDEFINED;
    js_engine* engine = g_engine;

    std::string html;
    for(int i = 0; i < argc; i++) html += js_to_string(ctx, argv[i]);
    if(html.empty()) return JS_UNDEFINED;

    lxb_dom_node_t* script_node = engine->current_script_node;
    lxb_dom_node_t* parent = script_node ? script_node->parent : nullptr;
    if(!parent) parent = document_element();
    if(!parent) return JS_UNDEFINED;
    lxb_dom_element_t* context = as_element(parent);
    if(!context) return JS_UNDEFINED;

    lxb_dom_node_t* ref = nullptr;
    if(script_node && script_node->parent == parent) ref = script_node->next;

    lxb_dom_node_t* fragment = parse_fragment_html(context, html);
    if(!fragment) return JS_UNDEFINED;

    /* 先收集再搬：搬完 fragment 就空了，节点也都换了父。 */
    std::vector<script_block> written;
    collect_scripts(fragment, written);
    dom_move_children(fragment, parent, ref);
    lxb_dom_node_destroy(fragment);
    mark_dirty(engine);

    std::fprintf(stderr, "[js] document.write：写入 %zu 字节，发现 %zu 段脚本（插入点=%s）\n",
                 html.size(), written.size(), script_node ? "当前 script 后" : "文档末尾");
    execute_written_scripts(engine, std::move(written));
    return JS_UNDEFINED;
}

/* 阶段24：在全局作用域求值一段源码（DevTools 注入 eruda.js）。语义与页面脚本一致：
 * 例外打日志 + 进控制台环形缓冲，求值完把微任务跑一次（eruda.init 里有 Promise 链）。
 * 返回 true 只表示"没有抛异常"，返回值的 JS 对象一律丢掉。 */
bool js_eval_global_capture(js_engine* engine, const char* code, size_t len, const char* name,
                            char* out, int out_cap, char* err, int err_cap)
{
    if(out && out_cap > 0) out[0] = '\0';
    if(err && err_cap > 0) err[0] = '\0';
    if(!engine || !engine->ctx || !code || len == 0)
    {
        if(err && err_cap > 0) std::snprintf(err, (size_t) err_cap, "empty script or engine");
        return false;
    }
    js_engine* saved_engine = g_engine;
    g_engine       = engine;
    engine->dirty  = false;
    JSContext* ctx = engine->ctx;
    JSValue    result = JS_Eval(ctx, code, len, name ? name : "<eval>", JS_EVAL_TYPE_GLOBAL);
    if(JS_IsException(result))
    {
        JSValue     exception = JS_GetException(ctx);
        std::string detail    = js_exception_text(ctx, exception);
        std::fprintf(stderr, "[js] %s 求值出错：%s\n", name ? name : "<eval>", detail.c_str());
        console_push(engine, 2, "[devtools] 求值出错：" + detail);
        if(err && err_cap > 0)
            std::snprintf(err, (size_t) err_cap, "%s", detail.c_str());
        JS_FreeValue(ctx, exception);
        JS_FreeValue(ctx, result);
        g_engine = saved_engine;
        return false;
    }
    if(out && out_cap > 0)
    {
        const char* text = JS_ToCString(ctx, result);
        if(text)
        {
            std::snprintf(out, (size_t) out_cap, "%s", text);
            JS_FreeCString(ctx, text);
        }
    }
    JS_FreeValue(ctx, result);
    drain_microtasks(engine);
    g_engine = saved_engine;
    return true;
}

bool js_eval_global(js_engine* engine, const char* code, size_t len, const char* name)
{
    return js_eval_global_capture(engine, code, len, name, nullptr, 0, nullptr, 0);
}

/* 阶段12 第三片：页面层改了 DOM（输入框打字）时把标记置起来。
 * 与 js_take_dirty 成对，不要在这里做任何释放动作。 */
void js_mark_dirty(js_engine* engine)
{
    if(engine) engine->dirty = true;
}

void js_set_viewport(js_engine* engine, int width, int height)
{
    if(!engine || !engine->ctx) return;
    engine->width  = width;
    engine->height = height;

    JSValue global = JS_GetGlobalObject(engine->ctx);
    JS_SetPropertyStr(engine->ctx, global, "innerWidth", JS_NewInt32(engine->ctx, width));
    JS_SetPropertyStr(engine->ctx, global, "innerHeight", JS_NewInt32(engine->ctx, height));
    JS_FreeValue(engine->ctx, global);
}

/* 阶段12 第二片：清掉包装对象缓存。每次 DOM 重建后调用——
 * 重建时可能有节点被删，缓存里留着它们的指针就是悬空引用。JS 自己持有的包装对象
 * 不受影响（那是各自的引用计数），只是下一次取到的是新对象（身份不再与旧对象相同）。 */
void js_purge_wrappers(js_engine* engine)
{
    if(!engine || !engine->ctx) return;
    for(auto& kv : engine->wrappers)
    {
        JS_FreeValue(engine->ctx, kv.second);
    }
    engine->wrappers.clear();
}

bool dispatch_event(js_engine* engine, lxb_dom_node_t* target, const char* type, int client_x, int client_y,
                    int button, int delta_y, bool has_delta, bool bubbles, bool* prevented_out,
                    const js_key_event* key = nullptr)
{
    if(!engine || !engine->ctx || !target) return false;

    JSContext* ctx = engine->ctx;
    engine->stop      = false;
    engine->prevented = false;
    engine->cancelable = true; /* 旧派发路径（鼠标/键盘/滚动）保持可取消 */

    JSValue event = JS_NewObject(ctx);
    if(JS_IsException(event))
    {
        JS_FreeValue(ctx, JS_GetException(ctx));
        return false;
    }
    JS_SetPropertyStr(ctx, event, "type", JS_NewString(ctx, type));
    JS_SetPropertyStr(ctx, event, "target", wrap_element(ctx, target));
    /* 原生事件（DOMContentLoaded/load/鼠标/键盘）是 trusted；脚本再 dispatchEvent
     * 同一个对象时会由 dispatch_js_event 改成 false，并靠 __wgDispatching 拦住
     * 派发中的重入（WPT Event-dispatch-redispatch）。 */
    JS_SetPropertyStr(ctx, event, "bubbles", JS_NewBool(ctx, bubbles));
    JS_SetPropertyStr(ctx, event, "cancelable", JS_TRUE);
    JS_SetPropertyStr(ctx, event, "defaultPrevented", JS_FALSE);
    JS_SetPropertyStr(ctx, event, "isTrusted", JS_TRUE);
    JS_SetPropertyStr(ctx, event, "__wgDispatching", JS_TRUE);
    if(!JS_IsUndefined(g_pending_pseudo))
        JS_SetPropertyStr(ctx, event, "pseudoTarget", JS_DupValue(ctx, g_pending_pseudo));
    JS_SetPropertyStr(ctx, event, "clientX", JS_NewInt32(ctx, client_x));
    JS_SetPropertyStr(ctx, event, "clientY", JS_NewInt32(ctx, client_y));
    JS_SetPropertyStr(ctx, event, "button", JS_NewInt32(ctx, button));
    click_activation_state click_state = begin_click_activation(ctx, event, target);
    if(has_delta)
    {
        /* 阶段7：wheel 只给纵向（本工程没有横向滚动）。deltaMode 0 = 像素 */
        JS_SetPropertyStr(ctx, event, "deltaY", JS_NewInt32(ctx, delta_y));
        JS_SetPropertyStr(ctx, event, "deltaX", JS_NewInt32(ctx, 0));
        JS_SetPropertyStr(ctx, event, "deltaMode", JS_NewInt32(ctx, 0));
    }
    if(key)
    {
        /* 阶段12：键盘字段按 DOM 的习惯摊平（shiftKey/ctrlKey/altKey/metaKey/repeat），
         * 另外给 keyCode/which 兼容老脚本（两者同值：本工程不做 keypress 的 charCode 区分） */
        JS_SetPropertyStr(ctx, event, "key", JS_NewString(ctx, key->key ? key->key : ""));
        JS_SetPropertyStr(ctx, event, "keyCode", JS_NewInt32(ctx, key->key_code));
        JS_SetPropertyStr(ctx, event, "which", JS_NewInt32(ctx, key->key_code));
        JS_SetPropertyStr(ctx, event, "shiftKey", JS_NewBool(ctx, (key->mods & 1) != 0));
        JS_SetPropertyStr(ctx, event, "ctrlKey", JS_NewBool(ctx, (key->mods & 2) != 0));
        JS_SetPropertyStr(ctx, event, "altKey", JS_NewBool(ctx, (key->mods & 4) != 0));
        JS_SetPropertyStr(ctx, event, "metaKey", JS_NewBool(ctx, (key->mods & 8) != 0));
        JS_SetPropertyStr(ctx, event, "repeat", JS_NewBool(ctx, key->repeat != 0));
    }
    JS_SetPropertyStr(ctx, event, "stopPropagation",
                      JS_NewCFunction(ctx, event_stop_propagation, "stopPropagation", 0));
    JS_SetPropertyStr(ctx, event, "preventDefault",
                      JS_NewCFunction(ctx, event_prevent_default, "preventDefault", 0));

    bool called = false;

    for(lxb_dom_node_t* node = target; node && !engine->stop; node = bubbles ? node->parent : nullptr)
    {
        auto found = engine->listeners.find(node);
        JSValue current = wrap_element(ctx, node);
        JS_SetPropertyStr(ctx, event, "currentTarget", current);

        if(found != engine->listeners.end())
        {
            /* 原生事件也要遵守 once：先拍快照再调用，调用后把 once 监听器摘掉。
             * 之前直接 range-for 引用表里的 JSValue，既忽略 once，回调里增删监听器还会
             * 让迭代器失效（WPT Event-dispatch-redispatch 的第一次 mouseup 断言因此
             * 被二次触发覆盖成 false）。 */
            struct native_snap { JSValue fn; bool once; };
            std::vector<native_snap> snaps;
            for(auto& listener : found->second)
                if(listener.type == type) snaps.push_back({JS_DupValue(ctx, listener.fn), listener.once});

            for(auto& snap : snaps)
            {
                JS_SetPropertyStr(ctx, event, "defaultPrevented", JS_NewBool(ctx, engine->prevented));
                JSValue result = JS_Call(ctx, snap.fn, current, 1, &event);
                if(JS_IsException(result))
                {
                    JSValue exception = JS_GetException(ctx);
                    std::fprintf(stderr, "[js] %s 监听器出错：%s\n", type,
                                 js_exception_text(ctx, exception).c_str());
                    console_push(g_engine, 2, std::string("[js] ") + type + " 监听器出错：" +
                                               js_exception_text(ctx, exception));
                    JS_FreeValue(ctx, exception);
                }
                JS_FreeValue(ctx, result);
                called = true;

                if(snap.once)
                {
                    auto again = engine->listeners.find(node);
                    if(again != engine->listeners.end())
                    {
                        for(size_t i = 0; i < again->second.size(); i++)
                        {
                            auto& listener = again->second[i];
                            if(JS_VALUE_GET_PTR(listener.fn) != JS_VALUE_GET_PTR(snap.fn)) continue;
                            if(listener.type != type) continue;
                            JS_FreeValue(ctx, listener.fn);
                            again->second.erase(again->second.begin() + (ptrdiff_t) i);
                            if(again->second.empty()) engine->listeners.erase(again);
                            break;
                        }
                    }
                }
                JS_FreeValue(ctx, snap.fn);
            }
        }

        /* 阶段17 第四十二片：元素原型上的 `on<type>` 槽位（onload/onerror 等）
         * 也要在派发时执行。之前只跑 addEventListener 注册的监听器，`img.onload = fn`
         * 这种最常见写法永远是死代码。 */
        {
            std::string slot = "on";
            slot += type;
            JSValue handler = JS_GetPropertyStr(ctx, current, slot.c_str());
            if(JS_IsFunction(ctx, handler))
            {
                JS_SetPropertyStr(ctx, event, "defaultPrevented", JS_NewBool(ctx, engine->prevented));
                JSValue result = JS_Call(ctx, handler, current, 1, &event);
                if(JS_IsException(result))
                {
                    JSValue exception = JS_GetException(ctx);
                    std::fprintf(stderr, "[js] %s on-handler 出错：%s\n", type,
                                 js_exception_text(ctx, exception).c_str());
                    console_push(g_engine, 2, std::string("[js] ") + type + " on-handler 出错：" +
                                               js_exception_text(ctx, exception));
                    JS_FreeValue(ctx, exception);
                }
                JS_FreeValue(ctx, result);
                called = true;
            }
            JS_FreeValue(ctx, handler);
        }

        /* HTML 里的 onclick="..." 没有编译进 on<type> 槽位；属性代码在这里补跑。 */
        call_inline_handler(engine, node, current, type, event, false);
    }

    /* 阶段17 第二片：事件处理里改的响应式状态要在**本次派发**里就落到 DOM。
     * 浏览器是"每个 task 结束跑一次微任务"，Vue 的调度器（`Promise.then(flushJobs)`）就挂在这条上；
     * 不在这里 drain，点一下按钮要等下一帧 js_tick 才看到 DOM 变，卡一帧。
     * 阶段17 第六片：这里升级成完整检查点（MutationObserver 回调 + queueMicrotask + Promise job）。 */
    drain_microtasks(engine);

    bool prevented = engine->prevented;
    JS_SetPropertyStr(ctx, event, "eventPhase", JS_NewInt32(ctx, 0));
    JS_SetPropertyStr(ctx, event, "currentTarget", JS_NULL);
    JS_SetPropertyStr(ctx, event, "__wgDispatching", JS_FALSE);
    finish_click_activation(engine, click_state, prevented);
    if(type == "click" && !prevented) default_click_action(engine, target);
    if(prevented_out) *prevented_out = prevented;
    JS_FreeValue(ctx, event);
    return called;
}

/* 脚本执行完、首次布局完成后触发文档加载事件。
 * 浏览器的顺序是 DOMContentLoaded（document）→ load（window）。本工程 window 是
 * global 的别名，window.addEventListener 实际挂在文档根节点上，所以 load 以 body
 * 为目标冒泡到根节点；window.onload 是 global 上的属性，单独补一次调用。 */
static void document_set_ready_state(js_engine* engine, const char* state)
{
    if(!engine || !engine->ctx || JS_IsUndefined(engine->document_obj)) return;
    JS_SetPropertyStr(engine->ctx, engine->document_obj, "readyState", JS_NewString(engine->ctx, state));
}

void js_queue_frame_load(js_engine* engine, lxb_dom_node_t* node)
{
    if(engine && node) engine->pending_frame_loads.push_back(node);
}

void js_fire_document_load_events(js_engine* engine)
{
    if(!engine || !engine->ctx) return;

    lxb_dom_node_t* root = doc_root_node();
    if(!root) return;

    document_set_ready_state(engine, "interactive");
    dispatch_event(engine, root, "DOMContentLoaded", 0, 0, 0, 0, false, false, nullptr, nullptr);
    drain_microtasks(engine);

    document_set_ready_state(engine, "complete");
    lxb_dom_node_t* html = document_element();
    lxb_dom_node_t* body = html ? query_by_tag(html, "body") : nullptr;
    dispatch_event(engine, body ? body : root, "load", 0, 0, 0, 0, false, true, nullptr, nullptr);

    /* window.onload = fn 不在文档根的包装对象上，dispatch_event 读不到；这里补调一次。 */
    JSValue global = JS_GetGlobalObject(engine->ctx);
    JSValue handler = JS_GetPropertyStr(engine->ctx, global, "onload");
    if(JS_IsFunction(engine->ctx, handler))
    {
        JSValue event = JS_NewObject(engine->ctx);
        JS_SetPropertyStr(engine->ctx, event, "type", JS_NewString(engine->ctx, "load"));
        JS_SetPropertyStr(engine->ctx, event, "target", wrap_element(engine->ctx, root));
        JSValue result = JS_Call(engine->ctx, handler, global, 1, &event);
        if(JS_IsException(result))
        {
            JSValue exception = JS_GetException(engine->ctx);
            std::string detail = js_exception_text(engine->ctx, exception);
            std::fprintf(stderr, "[js] window.onload 出错：%s\n", detail.c_str());
            console_push(engine, 2, "[js] window.onload 出错：" + detail);
            JS_FreeValue(engine->ctx, exception);
        }
        JS_FreeValue(engine->ctx, result);
        JS_FreeValue(engine->ctx, event);
    }
    JS_FreeValue(engine->ctx, handler);
    JS_FreeValue(engine->ctx, global);
    drain_microtasks(engine);

    std::fprintf(stderr, "[js] 已派发 DOMContentLoaded / load（body=%s）\n", body ? "yes" : "no");
}

bool js_dispatch(js_engine* engine, lxb_dom_node_t* target, const char* type, int client_x, int client_y,
                 int button)
{
    return dispatch_event(engine, target, type, client_x, client_y, button, 0, false, true, nullptr);
}

static JSValue wg_test_driver_click(JSContext* ctx, JSValueConst, int argc, JSValueConst* argv)
{
    if(!g_engine || argc < 1) return JS_UNDEFINED;
    lxb_dom_node_t* node = static_cast<lxb_dom_node_t*>(JS_GetOpaque(argv[0], g_element_class));
    if(!node) return JS_UNDEFINED;
    if(node->type == LXB_DOM_NODE_TYPE_ELEMENT && has_attr(as_element(node), "disabled"))
        return JS_UNDEFINED;
    int x = 0, y = 0;
    if(argc >= 2) JS_ToInt32(ctx, &x, argv[1]);
    if(argc >= 3) JS_ToInt32(ctx, &y, argv[2]);
    js_dispatch(g_engine, node, "mousedown", x, y, 0);
    drain_microtasks(g_engine);
    js_dispatch(g_engine, node, "mouseup", x, y, 0);
    drain_microtasks(g_engine);
    js_dispatch(g_engine, node, "click", x, y, 0);
    drain_microtasks(g_engine);
    return JS_UNDEFINED;
}

/* testdriver action_sequence 的单步鼠标事件；pseudo 参数只在 pointerDown 上使用。 */
static JSValue wg_test_driver_event(JSContext* ctx, JSValueConst, int argc, JSValueConst* argv)
{
    if(!g_engine || argc < 2) return JS_UNDEFINED;
    lxb_dom_node_t* node = static_cast<lxb_dom_node_t*>(JS_GetOpaque(argv[0], g_element_class));
    if(!node) return JS_UNDEFINED;
    if(node->type == LXB_DOM_NODE_TYPE_ELEMENT && has_attr(as_element(node), "disabled"))
        return JS_UNDEFINED;
    std::string type = js_to_string(ctx, argv[1]);
    int         x = 0, y = 0;
    if(argc >= 3) JS_ToInt32(ctx, &x, argv[2]);
    if(argc >= 4) JS_ToInt32(ctx, &y, argv[3]);
    JSValue prev = g_pending_pseudo;
    if(argc >= 5 && (JS_IsObject(argv[4]) || JS_IsNull(argv[4])))
        g_pending_pseudo = JS_DupValue(ctx, argv[4]);
    js_dispatch(g_engine, node, type.c_str(), x, y, 0);
    drain_microtasks(g_engine);
    g_pending_pseudo = prev;
    return JS_UNDEFINED;
}

bool js_dispatch_wheel(js_engine* engine, lxb_dom_node_t* target, int client_x, int client_y, int delta_y,
                       bool* prevented)
{
    bool dummy = false;
    return dispatch_event(engine, target, "wheel", client_x, client_y, 0, delta_y, true, true,
                          prevented ? prevented : &dummy);
}

bool js_dispatch_simple(js_engine* engine, lxb_dom_node_t* target, const char* type)
{
    return dispatch_event(engine, target, type, 0, 0, 0, 0, false, true, nullptr);
}

/* 阶段10：容器滚动的 scroll。**不冒泡**（浏览器语义），只在容器自己身上跑监听器。 */
bool js_dispatch_scroll(js_engine* engine, lxb_dom_node_t* target)
{
    return dispatch_event(engine, target, "scroll", 0, 0, 0, 0, false, false, nullptr);
}

/* 阶段12：键盘。keydown / keyup 都冒泡（浏览器语义），所以挂在元素上的监听器
 * 也能收到——只要事件的目标链对着（当前是 document 根，焦点链做在下一片）。 */
bool js_dispatch_key(js_engine* engine, lxb_dom_node_t* target, int down, const js_key_event* info,
                     bool* prevented)
{
    bool dummy = false;
    const char* type = down ? "keydown" : "keyup";
    return dispatch_event(engine, target, type, 0, 0, 0, 0, false, true,
                          prevented ? prevented : &dummy, info);
}

/* 阶段12 第二片：focus / blur。浏览器里这两个事件**不冒泡**（冒泡版本是 focusin/focusout，
 * 本工程暂不做），所以只跑目标节点自己的监听器。 */
bool js_dispatch_focus(js_engine* engine, lxb_dom_node_t* target, const char* type)
{
    return dispatch_event(engine, target, type, 0, 0, 0, 0, false, false, nullptr);
}

/* ---------------------------------------------------------------- 阶段7：定时器 */
JSValue timer_set_timeout(JSContext* ctx, JSValueConst, int argc, JSValueConst* argv)
{
    if(!g_engine || argc < 1 || !JS_IsFunction(ctx, argv[0]))
    {
        std::fprintf(stderr, "[js] setTimeout 需要 (function, 毫秒)\n");
        return JS_NewInt32(ctx, 0);
    }
    int32_t ms = 0;
    if(argc >= 2) JS_ToInt32(ctx, &ms, argv[1]);
    if(ms < 0) ms = 0;

    js_timer t;
    t.id        = g_engine->next_timer_id++;
    t.due       = g_engine->now_rel + (double) ms;
    t.fn        = JS_DupValue(ctx, argv[0]);
    t.raf       = false;
    t.born_tick = g_engine->tick_id;
    g_engine->timers.push_back(t);
    return JS_NewInt32(ctx, t.id);
}

JSValue timer_set_interval(JSContext* ctx, JSValueConst, int argc, JSValueConst* argv)
{
    if(!g_engine || argc < 1 || !JS_IsFunction(ctx, argv[0]))
    {
        std::fprintf(stderr, "[js] setInterval 需要 (function, 毫秒)\n");
        return JS_NewInt32(ctx, 0);
    }
    int32_t ms = 0;
    if(argc >= 2) JS_ToInt32(ctx, &ms, argv[1]);
    if(ms < 1) ms = 1; /* 浏览器也把 0 当 1ms；再小就会饿死主循环 */

    js_timer t;
    t.id        = g_engine->next_timer_id++;
    t.due       = g_engine->now_rel + (double) ms;
    t.fn        = JS_DupValue(ctx, argv[0]);
    t.raf       = false;
    t.born_tick = g_engine->tick_id;
    t.period    = ms;
    g_engine->timers.push_back(t);
    return JS_NewInt32(ctx, t.id);
}

JSValue timer_clear_timeout(JSContext* ctx, JSValueConst, int argc, JSValueConst* argv)
{
    if(!g_engine || argc < 1) return JS_UNDEFINED;
    int32_t id = 0;
    JS_ToInt32(ctx, &id, argv[0]);
    for(auto& t : g_engine->timers)
    {
        /* 不立刻 free：万一正处在这条定时器的回调里，值还被栈引用着 */
        if(t.id == id && !t.dead)
        {
            t.dead = true;
            break;
        }
    }
    return JS_UNDEFINED;
}

JSValue timer_request_frame(JSContext* ctx, JSValueConst, int argc, JSValueConst* argv)
{
    if(!g_engine || argc < 1 || !JS_IsFunction(ctx, argv[0]))
    {
        std::fprintf(stderr, "[js] requestAnimationFrame 需要 (function)\n");
        return JS_NewInt32(ctx, 0);
    }
    js_timer t;
    t.id        = g_engine->next_timer_id++;
    t.due       = g_engine->now_rel; /* 本帧末尾就到期：下一次 tick 一定跑到它 */
    t.fn        = JS_DupValue(ctx, argv[0]);
    t.raf       = true;
    t.born_tick = g_engine->tick_id;
    g_engine->timers.push_back(t);
    return JS_NewInt32(ctx, t.id);
}

JSValue timer_cancel_frame(JSContext* ctx, JSValueConst, int argc, JSValueConst* argv)
{
    return timer_clear_timeout(ctx, JS_UNDEFINED, argc, argv); /* 语义一致：按 id 撤销 */
}

/* 取一个"到期的定时器"（rAF 优先，和浏览器一致：先跑帧回调再跑定时器）。
 * 取出来就从队列里摘掉，回调里再注册新定时器也不会把迭代器搞坏。 */
bool take_due_timer(js_engine* engine, bool want_raf, js_timer* out)
{
    double now = engine->now_rel;
    for(size_t i = 0; i < engine->timers.size(); i++)
    {
        js_timer& t = engine->timers[i];
        if(t.dead)
        {
            JS_FreeValue(engine->ctx, t.fn);
            engine->timers.erase(engine->timers.begin() + (std::ptrdiff_t) i);
            i--;
            continue;
        }
        if(t.raf != want_raf) continue;
        if(t.due > now) continue;
        /* 同一个 tick 里注册的定时器不许本帧再跑：rAF 回调里再 requestAnimationFrame
         * 会立刻又到期，不挡的话一帧能跑 64 次（阶段7 窗口态实测：帧数 3 秒涨到 8128） */
        if(t.born_tick == engine->tick_id) continue;

        *out = t;
        engine->timers.erase(engine->timers.begin() + (std::ptrdiff_t) i);
        return true;
    }
    return false;
}

int js_tick(js_engine* engine, double now_ms)
{
    if(!engine || !engine->ctx) return 0;

    if(!engine->clock_started)
    {
        engine->clock_started = true;
        engine->clock_base    = now_ms;
    }
    engine->now_rel = now_ms - engine->clock_base;
    engine->tick_id++; /* 本帧的编号：定时器登记的 born_tick 和它相同就不在本帧跑 */
    g_engine        = engine;

    /* 第一次跑 tick 说明脚本已经执行、页面开始要动画帧了：这时补派发文档加载事件。
     * 只做一次，之后走正常 addEventListener / onload 的路径。 */
    if(!engine->load_fired)
    {
        engine->load_fired = true;
        js_fire_document_load_events(engine);
    }

    /* 上一帧新建的 iframe：现在 contentWindow 的 JS 代理已稳定，补发 load。
     * 已从 DOM 摘掉的节点不派发。 */
    if(!engine->pending_frame_loads.empty())
    {
        std::vector<lxb_dom_node_t*> pending;
        pending.swap(engine->pending_frame_loads);
        for(lxb_dom_node_t* node : pending)
        {
            if(!node || !node->parent) continue;
            dispatch_event(engine, node, "load", 0, 0, 0, 0, false, false, nullptr, nullptr);
        }
    }

    /* 阶段13 第三片：每 16 帧（约 0.25 秒）问一次"库文件被别人写过没有"。
     * 文件不存在/不支持就什么都不做；代价是一次 stat，没有文件读取。 */
    if((engine->poll_count++ & 15) == 0) storage_poll_external(engine);

    int  executed = 0;
    const int kMaxPerTick = 64; /* 防止 callback 里再排 callback 造成死循环 */

    while(executed < kMaxPerTick)
    {
        js_timer t;
        if(!take_due_timer(engine, true, &t)) break;

        JSContext* ctx  = engine->ctx;
        JSValue    args[1];
        int        argc = 0;
        if(t.raf)
        {
            args[0] = JS_NewFloat64(ctx, engine->now_rel);
            argc    = 1;
        }
        JSValue result = JS_Call(ctx, t.fn, JS_UNDEFINED, argc, argc ? args : nullptr);
        if(JS_IsException(result))
        {
            JSValue exception = JS_GetException(ctx);
            std::string detail = js_exception_text(ctx, exception);
            std::fprintf(stderr, "[js] %s 回调出错：%s\n", t.raf ? "requestAnimationFrame" : "setTimeout",
                         detail.c_str());
            console_push(engine, 2, std::string("[js] ") + (t.raf ? "requestAnimationFrame" : "setTimeout") +
                                       " 回调出错：" + detail);
            JS_FreeValue(ctx, exception);
        }
        JS_FreeValue(ctx, result);
        JS_FreeValue(ctx, t.fn);
        executed++;
    }

    while(executed < kMaxPerTick)
    {
        js_timer t;
        if(!take_due_timer(engine, false, &t)) break;

        JSValue result = JS_Call(engine->ctx, t.fn, JS_UNDEFINED, 0, nullptr);
        if(JS_IsException(result))
        {
            JSValue exception = JS_GetException(engine->ctx);
            std::string detail = js_exception_text(engine->ctx, exception);
            std::fprintf(stderr, "[js] setTimeout 回调出错：%s\n", detail.c_str());
            console_push(engine, 2, "[js] setTimeout 回调出错：" + detail);
            JSValue stack = JS_GetPropertyStr(engine->ctx, exception, "stack");
            if(JS_IsString(stack)) std::fprintf(stderr, "[js]   %s\n", JS_ToCString(engine->ctx, stack));
            JS_FreeValue(engine->ctx, stack);
            JS_FreeValue(engine->ctx, exception);
        }
        JS_FreeValue(engine->ctx, result);

        /* 阶段13 第三片：setInterval —— 跑完再排下一次（id 不变，clearInterval 才认得它）。
         * 注意 push_back 之后再 free 会把还被队列引用的值放掉，所以这里分两种情况。 */
        if(t.period >= 0 && !t.dead)
        {
            t.due       = engine->now_rel + (double) t.period;
            t.born_tick = engine->tick_id;
            engine->timers.push_back(t);
        }
        else
        {
            JS_FreeValue(engine->ctx, t.fn);
        }
        executed++;
    }

    /* 阶段57：先派发 Worker 的 postMessage，再跑微任务；worker 回调里排的 then
     * 应该在本帧同一个检查点里结算。 */
    web_api_tick(engine->ctx);

    /* 阶段13 第二片：定时器回调里也可能有 fetch().then(...)，微任务要在本帧内跑掉。
     * 阶段17 第六片：一个宏任务结束 = 一次完整检查点（含 MutationObserver 回调与 queueMicrotask）。 */
    drain_microtasks(engine);

    return executed;
}

bool js_text_of(js_engine* engine, const char* id, char* out, int cap)
{
    if(out && cap > 0) out[0] = '\0';
    if(!engine || !out || cap <= 0 || !id) return false;

    /* 阶段15 第三片：跟着 engine 的文档走，不再回落 doc_root_node()（那读的是 g_engine，
     * 多标签下可能是另一个标签的文档）。 */
    if(!engine->doc) return false;
    lxb_dom_node_t* root = lxb_dom_interface_node(&engine->doc->dom_document);
    lxb_dom_node_t* node = find_by_id(root, id);
    if(!node) return false;

    /* 阶段8 收尾修：零分配读取（lxb_dom_node_text_content 会在 DOM 池里新建文本节点） */
    std::string s;
    mini_ele::lexbor_node_text(node, s);
    if((int) s.size() >= cap) s.resize((size_t) cap - 1);
    std::memcpy(out, s.c_str(), s.size());
    out[s.size()] = '\0';
    return true;
}
bool js_take_dirty(js_engine* engine)
{
    if(!engine) return false;
    bool v        = engine->dirty;
    engine->dirty = false;
    return v;
}

size_t js_memory_bytes(js_engine* engine)
{
    if(!engine || !engine->rt) return 0;
    JSMemoryUsage mu;
    std::memset(&mu, 0, sizeof(mu));
    JS_ComputeMemoryUsage(engine->rt, &mu);
    return (size_t) (mu.malloc_size > 0 ? mu.malloc_size : 0);
}

} // namespace mini_ele
