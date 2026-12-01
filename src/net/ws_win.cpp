// WebSocket Client: Phase 47 starts with IXWebSocket (BSD -3-Clause) to replace WinHTTP upper level API.
// Reason: WinHttpWebSocket * Not passed RSV1 / Sec- WebSocket -Extensions, service-end Back
// Direct failure when permessage-deflate CompleteUpgrade; IXWebSocket self-band RFC7692
// Compression (zlib) is the same code as mbed TLS, Windows/Android.
// Receiving is still in IXWebSocket on your own thread, message to queue in this document, page JS per 30 ms
// Poll once, without blocking UI.
// WebSocket 客户端：阶段47 起用 IXWebSocket（BSD-3-Clause）替换 WinHTTP 高层 API。
// 原因：WinHttpWebSocket* 不透传 RSV1 / Sec-WebSocket-Extensions，服务端回
// permessage-deflate 时 CompleteUpgrade 直接失败；IXWebSocket 自带 RFC7692
// 压缩（zlib）与 mbedTLS，Windows/Android 同一套代码。
// 接收仍在 IXWebSocket 自己的线程里回调，消息进本文件的队列，页面 JS 每 30 ms
// poll 一次，不阻塞 UI。

#include "ws_win.h"

#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <chrono>
#include <condition_variable>
#include <deque>
#include <mutex>
#include <string>

#include "IXWebSocket.h"

namespace
{
struct ws_message
{
    std::string data;
    // Opcode one is text, two binary, three close
    // 操作码 1 文本、2 二进制、3 关闭
    int         type = 0;
    int         code = 1000;
    std::string reason;
};

struct ws_conn
{
    ix::WebSocket socket;
    bool          opened = false;
    bool          stop   = false;
    bool          closed = false;
    std::string   error;

    std::mutex               mutex;
    std::condition_variable  cv;
    std::deque<ws_message>   queue;
};

void set_err(char *err, int cap, const char *msg)
{
    if(err && cap > 0) snprintf(err, (size_t) cap, "%s", msg ? msg : "");
}

void push_message(ws_conn *c, ws_message m)
{
    std::lock_guard<std::mutex> lock(c->mutex);
    c->queue.push_back(std::move(m));
    while(c->queue.size() > 64) c->queue.pop_front();
}

} // namespace

extern "C" {

void *mini_ele_ws_open(const char *url, const char *protocols, const char *origin,
                       char *err, int errcap)
{
    if(err && errcap > 0) err[0] = '\0';
    if(!url || !url[0])
    {
        set_err(err, errcap, "WebSocket URL 为空");
        return nullptr;
    }
    std::string raw = url;
    if(raw.compare(0, 5, "ws://") != 0 && raw.compare(0, 6, "wss://") != 0)
    {
        set_err(err, errcap, "只支持 ws:// 或 wss://");
        return nullptr;
    }

    ws_conn *c = new ws_conn();
    c->socket.setUrl(raw);
    c->socket.disableAutomaticReconnection();
    c->socket.setHandshakeTimeout(5);
    c->socket.enablePerMessageDeflate();

    // Android does not have a system root certificate library; the host can use WEBGLANCE_TLS_CA_FILE to point to PEM.
    // Windows/ other platforms with a system library maintain default SYSTEM.
    // Android 没有系统根证书库；宿主可用 WEBGLANCE_TLS_CA_FILE 指向 PEM。
    // Windows/其它有系统库的平台保持默认 SYSTEM。
    if(raw.compare(0, 6, "wss://") == 0)
    {
        ix::SocketTLSOptions tls;
        const char* ca = std::getenv("WEBGLANCE_TLS_CA_FILE");
        if(ca && *ca) tls.caFile = ca;
        c->socket.setTLSOptions(tls);
    }

    if(protocols && protocols[0])
    {
        std::string list = protocols;
        size_t pos = 0;
        while(pos < list.size())
        {
            size_t comma = list.find(',', pos);
            std::string item = list.substr(pos, comma == std::string::npos ? std::string::npos : comma - pos);
            // Trim surrounding ASCII spaces
            // 去掉首尾 ASCII 空格
            size_t a = 0, b = item.size();
            while(a < b && item[a] == ' ') ++a;
            while(b > a && item[b - 1] == ' ') --b;
            if(b > a) c->socket.addSubProtocol(item.substr(a, b - a));
            if(comma == std::string::npos) break;
            pos = comma + 1;
        }
    }
    if(origin && origin[0])
    {
        ix::WebSocketHttpHeaders headers;
        headers["Origin"] = origin;
        c->socket.setExtraHeaders(headers);
    }

    c->socket.setOnMessageCallback([c](const ix::WebSocketMessagePtr& msg) {
        if(!msg) return;
        switch(msg->type)
        {
            case ix::WebSocketMessageType::Open:
            {
                std::lock_guard<std::mutex> lock(c->mutex);
                c->opened = true;
                c->cv.notify_all();
                break;
            }
            case ix::WebSocketMessageType::Message:
            {
                ws_message m;
                m.type = msg->binary ? 2 : 1;
                m.data = msg->str;
                push_message(c, std::move(m));
                break;
            }
            case ix::WebSocketMessageType::Close:
            {
                ws_message m;
                m.type   = 3;
                m.code   = (int) msg->closeInfo.code;
                m.reason = msg->closeInfo.reason;
                push_message(c, std::move(m));
                {
                    std::lock_guard<std::mutex> lock(c->mutex);
                    c->stop = true;
                    c->cv.notify_all();
                }
                break;
            }
            case ix::WebSocketMessageType::Error:
            {
                std::lock_guard<std::mutex> lock(c->mutex);
                c->error = msg->errorInfo.reason.empty() ? "WebSocket 连接失败" : msg->errorInfo.reason;
                c->stop  = true;
                c->cv.notify_all();
                break;
            }
            default:
                // Ping/Pong/Fragment processed internally by IXWebSocket
                // Ping/Pong/Fragment 由 IXWebSocket 内部处理
                break;
        }
    });

    c->socket.start();

    // Start() is stept; wait until Open or Error returns and maintains the old C API sync syntax.
    // start() 是异步的；等 Open 或 Error 再返回，保持旧 C API 的同步语义。
    std::unique_lock<std::mutex> lock(c->mutex);
    bool ready = c->cv.wait_for(lock, std::chrono::seconds(6), [c] { return c->opened || c->stop; });
    if(!ready || !c->opened)
    {
        std::string why = c->error.empty() ? "WebSocket 握手超时" : c->error;
        lock.unlock();
        set_err(err, errcap, why.c_str());
        c->socket.stop();
        delete c;
        return nullptr;
    }
    lock.unlock();
    return c;
}

int mini_ele_ws_send(void *handle, const char *data, int len, int binary)
{
    ws_conn *c = (ws_conn *) handle;
    if(!c || !c->opened || c->closed) return -1;
    if(len < 0 || (len > 0 && !data)) return -1;
    ix::WebSocketSendInfo info = c->socket.send(std::string(data ? data : "", (size_t) len), binary != 0);
    if(!info.success || info.compressionError)
    {
        std::lock_guard<std::mutex> lock(c->mutex);
        c->error = info.compressionError ? "permessage-deflate 压缩失败" : "WebSocket 发送失败";
        return -1;
    }
    return 0;
}

int mini_ele_ws_poll(void *handle, int timeout_ms, char **out_data, int *out_len, int *out_type,
                     char *err, int errcap)
{
    if(out_data) *out_data = nullptr;
    if(out_len) *out_len = 0;
    if(out_type) *out_type = 0;
    ws_conn *c = (ws_conn *) handle;
    if(!c) return -1;

    // IXWebSocket Receiving threads are already running, only queued snapshots are taken.
    // IXWebSocket 接收线程已经在跑，这里只取队列快照。
    (void) timeout_ms;
    std::unique_lock<std::mutex> lock(c->mutex);
    if(c->queue.empty())
    {
        if(c->stop && !c->error.empty())
        {
            if(err) snprintf(err, (size_t) errcap, "%s", c->error.c_str());
            return -1;
        }
        return 1;
    }

    ws_message m = std::move(c->queue.front());
    c->queue.pop_front();
    lock.unlock();

    if(m.type == 3 && m.data.empty())
    {
        m.data.resize(2);
        m.data[0] = (char) ((m.code >> 8) & 0xff);
        m.data[1] = (char) (m.code & 0xff);
        m.data += m.reason;
    }

    if(out_data) *out_data = (char *) malloc(m.data.size() + 1);
    if(!*out_data)
    {
        if(err) snprintf(err, (size_t) errcap, "WebSocket 消息内存不足");
        return -1;
    }
    memcpy(*out_data, m.data.data(), m.data.size());
    (*out_data)[m.data.size()] = '\0';
    if(out_len) *out_len = (int) m.data.size();
    if(out_type) *out_type = m.type;
    if(m.type == 3 && err)
        snprintf(err, (size_t) errcap, "%d|%s", m.code, m.reason.c_str());
    return 0;
}

void mini_ele_ws_close(void *handle, int code, const char *reason)
{
    ws_conn *c = (ws_conn *) handle;
    if(!c) return;
    {
        std::lock_guard<std::mutex> lock(c->mutex);
        c->stop = true;
    }
    if(!c->closed)
    {
        c->socket.stop((uint16_t) code, reason ? reason : "");
        c->closed = true;
    }
    delete c;
}

void mini_ele_ws_free(char *p) { free(p); }

// End of the extern C linkage block
// extern "C" 链接块结束
}
