/**
 * @file webglance.h
 * @brief Public host embedding API for webglance.
 *        webglance 宿主嵌入 API。
 *
 * @details
 * EN: Design constraints:
 * - C ABI; hosts may be C, C++, Rust, or C# through P/Invoke into webglance.dll.
 * - The parent window is passed as an opaque void* so callers do not need Windows headers.
 * - Every function must run on the UI thread that created the parent window.
 * - The page renders into its own child window; the host keeps its own message loop.
 * - There is no process isolation, sandbox, or cross-process IPC yet; treat content as
 *   trusted or semi-trusted.
 * ZH: 设计口径：
 * - C ABI；宿主可以是 C/C++/Rust/C#，通过 P/Invoke 加载 webglance.dll。
 * - 父窗口只以不透明 void* 传入，调用方不需要 Windows 头文件。
 * - 所有函数必须在创建父窗口的同一个 UI 线程调用。
 * - 页面渲染到自己的子窗口；宿主继续拥有自己的消息循环。
 * - 当前没有进程隔离、沙箱和跨进程 IPC；加载内容按“可信/半可信”处理。
 */

#ifndef WEBGLANCE_H
#define WEBGLANCE_H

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

/**
 * @brief Event types delivered to the host callback on the UI thread.
 *        在 UI 线程投递给宿主回调的事件类型。
 *
 * @note The `text` pointer is valid only until the callback returns.
 *       `text` 指针只在回调返回前有效。
 */
enum
{
    WEBGLANCE_EVENT_LOAD_STARTED = 1, /**< EN: text = URL/path. ZH: text = URL/路径。 */
    WEBGLANCE_EVENT_LOAD_FINISHED = 2, /**< EN: code = 0 success, -1 failure; text = error or empty.
                                            ZH: code = 0 成功、-1 失败；text = 错误或空。 */
    WEBGLANCE_EVENT_TITLE_CHANGED = 3, /**< EN: text = new title. ZH: text = 新标题。 */
    WEBGLANCE_EVENT_CONSOLE = 4,      /**< EN: code = 0 log, 1 warn, 2 error; text = one line.
                                           ZH: code = 0 log、1 warn、2 error；text = 一行。 */
    WEBGLANCE_EVENT_NAVIGATION = 5,   /**< EN: Page requested navigation; text = URL, code = 1 means replace.
                                           ZH: 页面请求导航；text = URL，code = 1 表示 replace。 */
    WEBGLANCE_EVENT_NEW_TAB = 6,      /**< EN: Page requested a new tab; text = URL.
                                           ZH: 页面请求新标签；text = URL。 */
    WEBGLANCE_EVENT_ERROR = 7,       /**< EN: Host-level error; text = description.
                                          ZH: 宿主级错误；text = 说明。 */
    WEBGLANCE_EVENT_LOAD_PROGRESS = 8 /**< EN: Async download progress; code = percent (-1 if total is unknown),
                                           text = "received/total" bytes.
                                           ZH: 异步导航下载进度；code = 百分比（total 未知时 -1），
                                           text = "received/total" 字节数。 */
};

typedef void (*webglance_event_cb)(void *user, int type, int code, const char *text);

/**
 * @brief Engine creation options.
 *        引擎创建选项。
 */
typedef struct webglance_options
{
    int         width;             /**< EN: 0 = 800. ZH: 0 = 800。 */
    int         height;            /**< EN: 0 = 600. ZH: 0 = 600。 */
    const char *font_family;       /**< EN: NULL = Microsoft YaHei. ZH: NULL = 微软雅黑。 */
    int         default_font_size; /**< EN: 0 = 16. ZH: 0 = 16。 */
    uint32_t    background;        /**< EN: 0xAABBGGRR; 0 = page default. ZH: 0xAABBGGRR；0 = 页面默认背景。 */
    int         parser;            /**< EN: 0/1 = Lexbor (default), 2 = litehtml built-in.
                                        ZH: 0/1 = Lexbor（默认），2 = litehtml 内置。 */
    int         http_timeout_ms;   /**< EN: 0 = 15000; async navigate only; minimum 1000.
                                        ZH: 0 = 15000；仅异步导航使用，最小 1000。 */
} webglance_options;

/**
 * @brief Create the child window and initialize the page.
 *        创建子窗口并初始化页面。
 *
 * @param parent_hwnd Window created on this UI thread.
 *                    必须是本线程创建的窗口。
 * @param options     Creation options; NULL uses defaults.
 *                    创建选项；NULL 使用默认值。
 * @param callback    Event callback; may be NULL.
 *                    事件回调；可为 NULL。
 * @param user        Opaque pointer passed back to the callback.
 *                    原样传回回调的用户指针。
 * @return A handle on success, or NULL on failure.
 *         成功返回句柄，失败返回 NULL。
 */
WEBGLANCE_API webglance_t *webglance_create(void *parent_hwnd, const webglance_options *options,
                                            webglance_event_cb callback, void *user);

/**
 * @brief Destroy the page and the child window.
 *        销毁页面和子窗口。
 *
 * @param handle Valid engine handle.
 *               有效的引擎句柄。
 * @note The handle must not be used after this call.
 *       调用后句柄不可再使用。
 */
WEBGLANCE_API void webglance_destroy(webglance_t *handle);

/**
 * @brief Return the internal child-window HWND as void*.
 *        返回内部子窗口 HWND（void* 形式）。
 *
 * @param handle Valid engine handle.
 *               有效的引擎句柄。
 * @return Child-window handle for focus or visibility control.
 *         子窗口句柄，可用于焦点或可见性控制。
 */
WEBGLANCE_API void *webglance_hwnd(webglance_t *handle);

/**
 * @brief Load HTML from memory.
 *        从内存加载 HTML。
 *
 * @param handle       Valid engine handle.
 *                     有效的引擎句柄。
 * @param html         UTF-8 HTML source.
 *                     UTF-8 HTML 源码。
 * @param base_dir     Relative resource root; NULL is allowed.
 *                     相对资源根目录；可为 NULL。
 * @param document_url Absolute URL used for location.href; NULL is allowed.
 *                     用于 location.href 的绝对 URL；可为 NULL。
 * @return 0 on success, -1 on failure.
 *         成功返回 0，失败返回 -1。
 */
WEBGLANCE_API int webglance_load_html(webglance_t *handle, const char *html,
                                      const char *base_dir, const char *document_url);

/**
 * @brief Load a local file as UTF-8.
 *        以 UTF-8 加载本地文件。
 *
 * @param handle Valid engine handle.
 *               有效的引擎句柄。
 * @param path   UTF-8 file path.
 *               UTF-8 文件路径。
 * @return 0 on success, -1 on failure.
 *         成功返回 0，失败返回 -1。
 * @note base_dir defaults to the file directory; document_url becomes a file:/// URL.
 *       base_dir 自动取文件所在目录；document_url 自动生成 file:/// URL。
 */
WEBGLANCE_API int webglance_load_file(webglance_t *handle, const char *path);

/**
 * @brief Navigate synchronously to an http(s) document.
 *        同步导航到 http(s) 文档。
 *
 * @param handle Valid engine handle.
 *               有效的引擎句柄。
 * @param url    Absolute http(s) URL.
 *               绝对 http(s) URL。
 * @return 0 on success, -1 on failure.
 *         成功返回 0，失败返回 -1。
 * @note Runs on the UI thread: fetch, follow redirects, decode by response or meta charset,
 *       then rebuild the page. The timeout is webglance_options.http_timeout_ms.
 *       在 UI 线程执行：抓取、跟随 302、按响应头或 meta charset 解码，然后重建页面。
 *       超时由 webglance_options.http_timeout_ms 控制。
 */
WEBGLANCE_API int webglance_navigate(webglance_t *handle, const char *url);

/**
 * @brief Start an asynchronous navigation.
 *        启动异步导航。
 *
 * @param handle Valid engine handle.
 *               有效的引擎句柄。
 * @param url    Absolute http(s) URL.
 *               绝对 http(s) URL。
 * @return 0 if started, -1 on bad arguments or an in-flight navigation.
 *         已开始返回 0；参数错误或已有导航在途返回 -1。
 * @note The network fetch runs on a background thread; LOAD_FINISHED returns to the
 *       creating thread before the page is rebuilt. Only one async navigation may be
 *       active per handle; a synchronous navigate in flight also rejects the request.
 *       LOAD_PROGRESS is emitted during download; use webglance_cancel_navigation to cancel.
 *       Destroying the handle waits for the background fetch, up to one timeout period.
 *       网络在后台线程抓取；LOAD_FINISHED 回到创建线程后重建页面。
 *       同一句柄同一时间只允许一个异步导航；同步 navigate 在途时也会拒绝。
 *       下载过程中会发 LOAD_PROGRESS；可用 webglance_cancel_navigation 取消。
 *       销毁句柄会等待后台抓取结束，最长一个超时周期。
 */
WEBGLANCE_API int webglance_navigate_async(webglance_t *handle, const char *url);

/**
 * @brief Return whether an async navigation is in flight.
 *        返回是否有异步导航在途。
 *
 * @param handle Valid engine handle.
 *               有效的引擎句柄。
 * @return Non-zero while loading, including the window where the fetch is done but the
 *         UI thread has not processed the result yet.
 *         在途时返回非 0，包含已抓完、等待 UI 线程处理结果的短暂窗口。
 */
WEBGLANCE_API int webglance_is_loading(webglance_t *handle);

/**
 * @brief Request cancellation of the current async navigation.
 *        请求取消当前异步导航。
 *
 * @param handle Valid engine handle.
 *               有效的引擎句柄。
 * @return 0 if cancellation was marked, -1 if no navigation is in flight.
 *         已标记取消返回 0；没有在途导航返回 -1。
 * @note Cancellation is cooperative: a blocked connect, send, or receive is not interrupted
 *       immediately and may take up to http_timeout_ms. The result still arrives as
 *       LOAD_FINISHED(-1) on the creating thread.
 *       取消是协作式的：已经阻塞在连接/发送/接收时不会立刻打断，最长等一个
 *       http_timeout_ms；取消结果仍通过 LOAD_FINISHED(-1) 回到创建线程。
 */
WEBGLANCE_API int webglance_cancel_navigation(webglance_t *handle);

/**
 * @brief Resize the child window and the page viewport.
 *        调整子窗口和页面视口。
 *
 * @param handle Valid engine handle.
 *               有效的引擎句柄。
 * @param width  New width in pixels.
 *               新宽度，单位像素。
 * @param height New height in pixels.
 *               新高度，单位像素。
 * @return 0 on success.
 *         成功返回 0。
 */
WEBGLANCE_API int webglance_resize(webglance_t *handle, int width, int height);

/**
 * @brief Pump one frame of JS, timers, and dirty-region painting.
 *        推一帧 JS、定时器和绘制脏区。
 *
 * @param handle Valid engine handle.
 *               有效的引擎句柄。
 * @param now_ms Current time in milliseconds.
 *               当前时间，单位毫秒。
 * @return 1 if page state changed and the host should repaint the child window.
 *         页面状态变化过、建议宿主重绘子窗口时返回 1。
 * @note Hosts usually do not call this; the child window has its own 16 ms timer.
 *       宿主通常不用调用；子窗口自带 16ms 定时器。
 */
WEBGLANCE_API int webglance_tick(webglance_t *handle, double now_ms);

/**
 * @brief Execute script in the page global scope.
 *        在页面全局作用域执行脚本。
 *
 * @param handle  Valid engine handle.
 *                有效的引擎句柄。
 * @param code    Script source.
 *                脚本源码。
 * @param out     Buffer for the JS_ToCString result; may be NULL.
 *                接收 JS_ToCString 结果的缓冲区；可为 NULL。
 * @param out_cap Capacity of out.
 *                out 的容量。
 * @param err     Buffer for exception text; may be NULL.
 *                接收异常文本的缓冲区；可为 NULL。
 * @param err_cap Capacity of err.
 *                err 的容量。
 * @return 0 on success, -1 when the script throws.
 *         成功返回 0，脚本异常返回 -1。
 * @note Object results stringify as `[object Object]`; this is not full CDP.
 *       对象结果为 `[object Object]`，不是完整 CDP。
 */
WEBGLANCE_API int webglance_eval(webglance_t *handle, const char *code,
                                 char *out, int out_cap, char *err, int err_cap);

/**
 * @brief Return the current page title.
 *        返回当前页面标题。
 *
 * @param handle Valid engine handle.
 *               有效的引擎句柄。
 * @return Internal pointer that may become invalid after the next load.
 *         内部指针，下一次 load 后可能失效。
 */
WEBGLANCE_API const char *webglance_title(webglance_t *handle);

/**
 * @brief Return the most recent failure description.
 *        返回最近一次失败说明。
 *
 * @param handle Valid engine handle.
 *               有效的引擎句柄。
 * @return Internal pointer that may become invalid after the next load.
 *         内部指针，下一次 load 后可能失效。
 */
WEBGLANCE_API const char *webglance_last_error(webglance_t *handle);

/**
 * @brief Request a full-window repaint.
 *        请求一次整窗重绘。
 *
 * @param handle Valid engine handle.
 *               有效的引擎句柄。
 * @note Useful when the host changes the parent-window theme.
 *       宿主改变父窗口主题时使用。
 */
WEBGLANCE_API void webglance_repaint(webglance_t *handle);

#ifdef __cplusplus
}
#endif

#endif /* WEBGLANCE_H */
