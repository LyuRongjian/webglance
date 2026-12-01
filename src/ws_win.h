#ifndef WEBGLANCE_WS_WIN_H
#define WEBGLANCE_WS_WIN_H

// Minimum WebSocket client (WinHTTP WebSocket API, Windows 8+ system component).
// Design trade-offs: handshakes and incoming and outgoings are done within the line of call, without a thread. JS Short side cycle Poll
// Get the message back and avoid blocking the page event cycle completely. Only ws/wss, text/binary,
// Closes;does not do permessage-deflate, proxy authentication, sub-agreement consultation back.
// 最小 WebSocket 客户端（WinHTTP WebSocket API，Windows 8+ 系统组件）。
// 设计取舍：握手和收发都在调用线程里做，不建线程。JS 侧用短周期 poll
// 把消息取回，避免把页面事件循环完全堵住。只支持 ws/wss、文本/二进制、
// close；不做 permessage-deflate、代理认证、子协议协商回读。

#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

// Returns the untransparent connection handle; failed to return NULL and write the cause in err. Protocols can be NULL,
// Origin can be used for NULL (transmit page origin, the service will do the Origin check).
// 返回不透明连接句柄；失败返回 NULL 并把原因写进 err。protocols 可为 NULL，
// origin 可为 NULL（传页面 origin，服务端会做 Origin 校验）。
void *mini_ele_ws_open(const char *url, const char *protocols, const char *origin,
                       char *err, int errcap);

// Send a complete message. returns 0 success, 1 failure.
// 发送一条完整消息。返回 0 成功，-1 失败。
int mini_ele_ws_send(void *handle, const char *data, int len, int binary);

// Get a message: Successfully returns 0 and fill out_data / out_len / out_type;
// 1 = no current message (overtime); 1 = closed/mistaken.
// Out_type 1: Text, 2 binary, 3 close frame. out_data Require mini_ele_ws_free.
// 取一条消息：成功返回 0 并填 out_data/out_len/out_type；
// 1 = 当前没消息（超时）；-1 = 已关闭/出错。
// out_type：1 文本，2 二进制，3 close 帧。out_data 需要 mini_ele_ws_free。
int mini_ele_ws_poll(void *handle, int timeout_ms, char **out_data, int *out_len,
                     int *out_type, char *err, int errcap);

// Active close frame and release connection (repeated call secure).
// 主动发 close 帧并释放连接（重复调用安全）。
void mini_ele_ws_close(void *handle, int code, const char *reason);

void mini_ele_ws_free(char *p);

#ifdef __cplusplus
}
#endif

#endif /* WEBGLANCE_WS_WIN_H */
