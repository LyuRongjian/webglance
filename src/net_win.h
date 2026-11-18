#ifndef WEBGLANCE_NET_WIN_H
#define WEBGLANCE_NET_WIN_H

/*
 * 阶段13 第二片：fetch 的"取字节"最小接口（纯 C，规矩 R2）。
 *
 * 和 storage_win 同样的理由单独一个 TU：windows.h / winhttp.h 不能进 page_litehtml.cpp
 * （`mouse_event` 与 litehtml 同名、`far`/`near`/`interface` 是空宏，见 R39）。
 *
 * 这里只回答一个问题："这个 URL 的字节是什么"。http(s) 走 WinHTTP，其余按本地文件读。
 * **不认识 JS**：状态码/响应头原样交回，怎么变成 Response 对象是 js_dom.cpp 的事。
 *
 * 所有字符串一律 UTF-8。返回的 buffer 由 malloc 分配，必须用 mini_ele_bytes_free 释放。
 */

#ifdef __cplusplus
extern "C" {
#endif

/* HTTP(S) 请求。返回 0 = 拿到了响应（任何状态码都算成功），-1 = 请求本身失败。
 * out_body/out_len：响应体（可能为空，指针仍非 NULL 或为 NULL 均可）；
 * out_status：HTTP 状态码；out_headers：原始响应头（"K: V\r\n" 形式）。
 * out_final_url：跟随重定向后的最终 URL（UTF-8，调用方用 mini_ele_bytes_free 释放；
 * 不关心时传 NULL）。timeout_ms 同时用于连接/发送/接收。响应体上限 8 MB（超了返回 -1）。 */
int mini_ele_http_request(const char *url, const char *method, const char *headers, const char *body,
                          int body_len, int timeout_ms, char **out_body, int *out_len, int *out_status,
                          char **out_headers, char **out_final_url, char *err, int errcap);

/* 可取消版本：is_canceled(ctx) 返回非 0 时尽早返回 -2。
 * 连接/发送/接收本身的阻塞不会被打断，最长仍受 timeout_ms 约束；读响应体的
 * 64 KB 循环里会检查。on_progress 可为 NULL；total=0 表示服务器没给
 * Content-Length。正常完成仍返回 0。 */
int mini_ele_http_request_cancelable(const char *url, const char *method, const char *headers,
                                     const char *body, int body_len, int timeout_ms,
                                     char **out_body, int *out_len, int *out_status,
                                     char **out_headers, char **out_final_url,
                                     char *err, int errcap,
                                     int (*is_canceled)(void *ctx), void *cancel_ctx,
                                     void (*on_progress)(void *ctx, long long received, long long total),
                                     void *progress_ctx);

/* 本地文件。url 可以是 "file:///C:/x/y.html"、绝对路径 "C:/x/y.html"，或相对 base_dir 的
 * "data/a.json"。成功返回 0 并填状态码（恒 200）与一个推断出来的 content-type。
 * 失败返回 -1，err 里写清是哪个路径、什么原因。 */
int mini_ele_file_request(const char *base_dir, const char *url, char **out_body, int *out_len,
                          int *out_status, char **out_headers, char *err, int errcap);

/* 阶段22 第一片：流式下载。http(s) 走 WinHTTP，本地路径按 base_dir 解析后复制。
 * 先询问保存位置，再边读边写；成功返回 0，用户取消返回 1，失败返回 -1。
 * out_path 成功时写用户选定的绝对路径（UTF-8）。
 * 环境变量 WEBGLANCE_TEST_DOWNLOAD_DIR 只用于自动化验收：设置后跳过保存对话框，
 * 直接写进该目录；页面脚本无法设置进程环境变量。 */
int mini_ele_http_download(const char *url, const char *base_dir, const char *default_name,
                           int timeout_ms, char *out_path, int out_cap, char *err, int errcap);

/* 释放上面两个函数交回的 buffer（传 NULL 是合法的空操作）。 */
void mini_ele_bytes_free(char *p);

/* ---------------- cookie jar ----------------
 * 网络层与 document.cookie 共用同一份进程级 jar（按 host/path 匹配）。
 * mini_ele_cookie_header_for：返回某 URL 可见的 "a=1; b=2"（malloc，调用方用
 * mini_ele_bytes_free 释放）；include_http_only=1 用于发请求，0 用于 document.cookie。
 * mini_ele_cookie_store：写入一行 Set-Cookie 或 document.cookie；from_script=1 时
 * 忽略 HttpOnly 属性。返回 0 成功，-1 URL/格式不接受。 */
char *mini_ele_cookie_header_for(const char *url, int include_http_only);
/* 阶段47：带 SameSite 上下文的请求头版本。top_level_url 是发起请求的文档 URL；
 * is_navigation=1 表示顶层导航（Lax 只在这种情况下允许跨站 GET/HEAD）。
 * 旧接口没有上下文，保持“全部可见 cookie”的旧行为。 */
char *mini_ele_cookie_header_for_ex(const char *url, int include_http_only, const char *top_level_url,
                                    const char *method, int is_navigation);
/* 设置当前线程的 SameSite 上下文（top_level_url/method/is_navigation），
 * 供后续 mini_ele_cookie_header_for 使用。传空 top_level_url 恢复旧行为。 */
void mini_ele_cookie_set_context(const char *top_level_url, const char *method, int is_navigation);
int   mini_ele_cookie_store(const char *url, const char *set_cookie, int from_script);
void  mini_ele_cookie_clear(void);

#ifdef __cplusplus
}
#endif

#endif /* WEBGLANCE_NET_WIN_H */
