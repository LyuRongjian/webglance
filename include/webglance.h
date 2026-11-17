#ifndef WEBGLANCE_H
#define WEBGLANCE_H

/*
 * webglance 宿主嵌入 API（阶段 1 最小闭环）
 *
 * 设计口径：
 *   - C ABI；宿主可以是 C/C++/Rust/C#（通过 P/Invoke 加载 webglance.dll）。
 *   - 只接受父窗口 HWND 的 void* 形式，不把 Windows 头文件塞进调用方。
 *   - 所有函数必须在创建该父窗口的同一个 UI 线程调用。
 *   - 页面渲染到自己的子窗口；宿主继续拥有自己的消息循环。
 *   - 当前没有进程隔离、沙箱和跨进程 IPC；加载内容按“可信/半可信”处理。
 */

#include <stdint.h>

#ifdef _WIN32
#  ifdef WEBGLANCE_EMBED_EXPORTS
#    define WEBGLANCE_API __declspec(dllexport)
#  else
#    define WEBGLANCE_API __declspec(dllimport)
#  endif
#else
#  define WEBGLANCE_API
#endif

#ifdef __cplusplus
extern "C" {
#endif

typedef struct webglance webglance_t;

/* 事件类型。回调在 UI 线程触发，text 的生命周期只到回调返回。 */
enum
{
    WEBGLANCE_EVENT_LOAD_STARTED = 1, /* text = URL/路径 */
    WEBGLANCE_EVENT_LOAD_FINISHED = 2, /* code = 0 成功 / -1 失败；text = 错误或空 */
    WEBGLANCE_EVENT_TITLE_CHANGED = 3, /* text = 新标题 */
    WEBGLANCE_EVENT_CONSOLE = 4,      /* code = 0 log / 1 warn / 2 error；text = 一行 */
    WEBGLANCE_EVENT_NAVIGATION = 5,   /* 页面请求导航；text = URL，code = 1 表示 replace */
    WEBGLANCE_EVENT_NEW_TAB = 6,      /* 页面请求新标签；text = URL */
    WEBGLANCE_EVENT_ERROR = 7,       /* 宿主级错误；text = 说明 */
    WEBGLANCE_EVENT_LOAD_PROGRESS = 8 /* 异步导航下载进度；code = 百分比（total 未知时 -1），
                                        text = "received/total" 字节数 */
};

typedef void (*webglance_event_cb)(void *user, int type, int code, const char *text);

typedef struct webglance_options
{
    int         width;             /* 0 = 800 */
    int         height;            /* 0 = 600 */
    const char *font_family;       /* NULL = Microsoft YaHei */
    int         default_font_size; /* 0 = 16 */
    uint32_t    background;        /* 0xAABBGGRR；0 = 页面默认背景 */
    int         parser;            /* 0/1 = Lexbor（默认）；2 = litehtml 内置 */
    int         http_timeout_ms;   /* 0 = 15000；仅 webglance_navigate 使用，最小 1000 */
} webglance_options;

/* 创建子窗口并初始化页面。parent_hwnd 必须是本线程创建的窗口。
 * 返回 NULL 表示失败。 */
WEBGLANCE_API webglance_t *webglance_create(void *parent_hwnd, const webglance_options *options,
                                            webglance_event_cb callback, void *user);

/* 销毁页面和子窗口。之后句柄不可再用。 */
WEBGLANCE_API void webglance_destroy(webglance_t *handle);

/* 返回内部子窗口 HWND（void* 形式）；宿主可用它做焦点/可见性控制。 */
WEBGLANCE_API void *webglance_hwnd(webglance_t *handle);

/* 加载内存中的 HTML。base_dir 是相对资源根目录，可为 NULL；
 * document_url 是 location.href 用的绝对 URL，可为 NULL。返回 0 成功、-1 失败。 */
WEBGLANCE_API int webglance_load_html(webglance_t *handle, const char *html,
                                      const char *base_dir, const char *document_url);

/* 加载本地文件（文件内容按 UTF-8 解释，path 也按 UTF-8 解释）。
 * base_dir 自动取文件所在目录，document_url 自动生成 file:/// URL。
 * 返回 0 成功、-1 失败。 */
WEBGLANCE_API int webglance_load_file(webglance_t *handle, const char *path);

/* 导航到 http(s) 文档。当前版本同步执行：在 UI 线程抓取、跟随 302、按响应头/
 * <meta> charset 解码，然后重建页面。返回 0 成功、-1 失败；超时由
 * webglance_options.http_timeout_ms 控制（默认 15 秒）。 */
WEBGLANCE_API int webglance_navigate(webglance_t *handle, const char *url);

/* 异步导航：立即返回，网络在后台线程抓取，结果通过 LOAD_FINISHED 事件回到
 * 创建线程后重建页面。返回 0 表示已开始，-1 表示参数错误或已有导航在途；
 * 同一句柄同一时间只允许一个异步导航（同步 navigate 在途时也会拒绝）。
 * 下载过程中会发 LOAD_PROGRESS；可用 webglance_cancel_navigation 取消。
 * 销毁句柄会等待后台抓取结束（最长一个超时周期）。 */
WEBGLANCE_API int webglance_navigate_async(webglance_t *handle, const char *url);

/* 是否有异步导航在途（含已抓完、等待 UI 线程处理结果的短暂窗口）。 */
WEBGLANCE_API int webglance_is_loading(webglance_t *handle);

/* 请求取消当前异步导航。返回 0 表示已标记取消，-1 表示没有在途导航。
 * 取消是协作式的：已经阻塞在连接/发送/接收时不会立刻打断，最长等一个
 * http_timeout_ms；取消结果仍通过 LOAD_FINISHED(-1) 回到创建线程。 */
WEBGLANCE_API int webglance_cancel_navigation(webglance_t *handle);

/* 调整子窗口和页面视口。返回 0 成功。 */
WEBGLANCE_API int webglance_resize(webglance_t *handle, int width, int height);

/* 推一帧 JS/定时器/绘制脏区。宿主通常不用调：子窗口自带 16ms 定时器。
 * 返回 1 表示页面状态变化过，建议宿主让子窗口重绘。 */
WEBGLANCE_API int webglance_tick(webglance_t *handle, double now_ms);

/* 在页面全局作用域执行脚本。成功返回 0，out 收到 JS_ToCString 文本；
 * 脚本异常返回 -1，err 收到异常文本。对象结果为 `[object Object]`，不是完整 CDP。 */
WEBGLANCE_API int webglance_eval(webglance_t *handle, const char *code,
                                 char *out, int out_cap, char *err, int err_cap);

/* 当前页面标题；返回内部指针，下一次 load 后可能失效。 */
WEBGLANCE_API const char *webglance_title(webglance_t *handle);

/* 最近一次失败说明；返回内部指针，下一次 load 后可能失效。 */
WEBGLANCE_API const char *webglance_last_error(webglance_t *handle);

/* 请求一次整窗重绘（例如宿主改变了父窗口主题）。 */
WEBGLANCE_API void webglance_repaint(webglance_t *handle);

#ifdef __cplusplus
}
#endif

#endif /* WEBGLANCE_H */
