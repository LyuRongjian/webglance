/* WebSocket 客户端：只复用 Windows 自带 WinHTTP WebSocket API。
 *
 * 握手在 open 里完成；接收放在独立线程阻塞等待，消息进队列，页面 JS 每 30 ms
 * poll 一次取队列，避免把 UI 线程卡在 WinHttpWebSocketReceive 上。 */

#include "ws_win.h"

#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <algorithm>
#include <deque>
#include <mutex>
#include <random>
#include <string>
#include <thread>
#include <vector>

#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <winhttp.h>

namespace
{
struct ws_message
{
    std::string data;
    int         type = 0; /* 1 文本、2 二进制、3 close */
    int         code = 1000;
    std::string reason;
};

struct ws_conn
{
    HINTERNET session = nullptr;
    HINTERNET connect = nullptr;
    HINTERNET socket  = nullptr;
    bool      closed  = false;
    bool      stop    = false;
    std::string error;

    std::thread              worker;
    std::mutex               mutex;
    std::deque<ws_message>   queue;
};

std::wstring widen(const char *utf8)
{
    if(!utf8 || !utf8[0]) return std::wstring();
    int n = MultiByteToWideChar(CP_UTF8, 0, utf8, -1, nullptr, 0);
    if(n <= 1) return std::wstring();
    std::wstring w((size_t) n - 1, L'\0');
    MultiByteToWideChar(CP_UTF8, 0, utf8, -1, &w[0], n);
    return w;
}

std::string narrow(const wchar_t *w, int len)
{
    if(!w || len <= 0) return std::string();
    int n = WideCharToMultiByte(CP_UTF8, 0, w, len, nullptr, 0, nullptr, nullptr);
    if(n <= 0) return std::string();
    std::string s((size_t) n, '\0');
    WideCharToMultiByte(CP_UTF8, 0, w, len, &s[0], n, nullptr, nullptr);
    return s;
}

std::string base64(const unsigned char *data, size_t len)
{
    static const char tab[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
    std::string out;
    out.reserve((len + 2) / 3 * 4);
    for(size_t i = 0; i < len; i += 3)
    {
        unsigned v = (unsigned) data[i] << 16;
        int n = 1;
        if(i + 1 < len) { v |= (unsigned) data[i + 1] << 8; n = 2; }
        if(i + 2 < len) { v |= (unsigned) data[i + 2]; n = 3; }
        out.push_back(tab[(v >> 18) & 63]);
        out.push_back(tab[(v >> 12) & 63]);
        out.push_back(n >= 2 ? tab[(v >> 6) & 63] : '=');
        out.push_back(n >= 3 ? tab[v & 63] : '=');
    }
    return out;
}

std::string make_key()
{
    unsigned char bytes[16];
    std::random_device rd;
    for(auto &b : bytes) b = (unsigned char) (rd() & 0xff);
    return base64(bytes, sizeof bytes);
}

void set_err(char *err, int cap, const char *msg)
{
    if(err && cap > 0) snprintf(err, (size_t) cap, "%s", msg ? msg : "");
}

std::string winhttp_error(const char *where)
{
    char buf[256];
    snprintf(buf, sizeof buf, "%s 失败（WinHTTP 错误 %lu）", where, (unsigned long) GetLastError());
    return buf;
}

/* 接收线程：WinHttpWebSocketReceive 在同步句柄上是阻塞的。把阻塞放在单独线程，
 * JS 侧只从队列取消息，页面事件循环不会被按住。 */
void ws_reader(ws_conn *c)
{
    std::vector<char> buf(64 * 1024);
    std::string       message;
    int               kind = 0;
    for(;;)
    {
        {
            std::lock_guard<std::mutex> lock(c->mutex);
            if(c->stop) break;
        }

        DWORD bytes = 0;
        WINHTTP_WEB_SOCKET_BUFFER_TYPE type = WINHTTP_WEB_SOCKET_UTF8_MESSAGE_BUFFER_TYPE;
        DWORD rc = WinHttpWebSocketReceive(c->socket, buf.data(), (DWORD) buf.size(), &bytes, &type);
        if(rc != ERROR_SUCCESS)
        {
            DWORD e = rc;
            {
                std::lock_guard<std::mutex> lock(c->mutex);
                if(c->stop) break;
                c->error = "WebSocket 接收失败（WinHTTP 错误 " + std::to_string((unsigned long) e) + "）";
                c->stop  = true;
            }
            break;
        }
        if(bytes == 0) continue;

        if(type == WINHTTP_WEB_SOCKET_CLOSE_BUFFER_TYPE)
        {
            ws_message m;
            m.type = 3;
            if(bytes >= 2)
            {
                m.code = ((unsigned char) buf[0] << 8) | (unsigned char) buf[1];
                if(bytes > 2) m.reason.assign(buf.data() + 2, bytes - 2);
            }
            std::lock_guard<std::mutex> lock(c->mutex);
            c->queue.push_back(std::move(m));
            c->stop = true;
            break;
        }

        if(type == WINHTTP_WEB_SOCKET_UTF8_FRAGMENT_BUFFER_TYPE ||
           type == WINHTTP_WEB_SOCKET_BINARY_FRAGMENT_BUFFER_TYPE)
        {
            message.append(buf.data(), bytes);
            kind = (type == WINHTTP_WEB_SOCKET_UTF8_FRAGMENT_BUFFER_TYPE) ? 1 : 2;
            continue;
        }

        if(type == WINHTTP_WEB_SOCKET_UTF8_MESSAGE_BUFFER_TYPE)
        {
            message.append(buf.data(), bytes);
            if(kind == 0) kind = 1;
        } else if(type == WINHTTP_WEB_SOCKET_BINARY_MESSAGE_BUFFER_TYPE)
        {
            message.append(buf.data(), bytes);
            if(kind == 0) kind = 2;
        } else
        {
            std::lock_guard<std::mutex> lock(c->mutex);
            c->error = "WebSocket 收到未知帧类型";
            c->stop  = true;
            break;
        }

        ws_message m;
        m.type = kind;
        m.data.swap(message);
        message.clear();
        kind = 0;
        {
            std::lock_guard<std::mutex> lock(c->mutex);
            c->queue.push_back(std::move(m));
            /* 页面不取消息时别无限攒内存。 */
            while(c->queue.size() > 64) c->queue.pop_front();
        }
    }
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
    bool        tls = false;
    std::wstring wurl;
    if(raw.compare(0, 5, "ws://") == 0)
    {
        wurl = widen(("http://" + raw.substr(5)).c_str());
    } else if(raw.compare(0, 6, "wss://") == 0)
    {
        tls  = true;
        wurl = widen(("https://" + raw.substr(6)).c_str());
    } else
    {
        set_err(err, errcap, "只支持 ws:// 或 wss://");
        return nullptr;
    }
    if(wurl.empty())
    {
        set_err(err, errcap, "WebSocket URL 解析失败");
        return nullptr;
    }

    URL_COMPONENTS uc;
    ZeroMemory(&uc, sizeof uc);
    uc.dwStructSize     = sizeof uc;
    uc.dwHostNameLength = (DWORD) -1;
    uc.dwUrlPathLength  = (DWORD) -1;
    uc.dwExtraInfoLength = (DWORD) -1;
    if(!WinHttpCrackUrl(wurl.c_str(), (DWORD) wurl.size(), 0, &uc))
    {
        set_err(err, errcap, "WebSocket URL 不合法");
        return nullptr;
    }

    std::wstring host(uc.lpszHostName, uc.dwHostNameLength);
    std::wstring path(uc.lpszUrlPath, uc.dwUrlPathLength);
    std::wstring extra(uc.lpszExtraInfo ? uc.lpszExtraInfo : L"", uc.dwExtraInfoLength);
    if(path.empty()) path = L"/";
    if(!extra.empty()) path += extra;
    INTERNET_PORT port = uc.nPort;

    ws_conn *c = new ws_conn();
    c->session = WinHttpOpen(L"webglance-ws/0.1", WINHTTP_ACCESS_TYPE_DEFAULT_PROXY,
                             WINHTTP_NO_PROXY_NAME, WINHTTP_NO_PROXY_BYPASS, 0);
    if(!c->session)
    {
        set_err(err, errcap, winhttp_error("WinHttpOpen").c_str());
        delete c;
        return nullptr;
    }
    WinHttpSetTimeouts(c->session, 5000, 5000, 5000, 5000);

    c->connect = WinHttpConnect(c->session, host.c_str(), port, 0);
    if(!c->connect)
    {
        set_err(err, errcap, winhttp_error("WinHttpConnect").c_str());
        mini_ele_ws_close(c, 1000, "connect failed");
        return nullptr;
    }

    DWORD flags = tls ? WINHTTP_FLAG_SECURE : 0;
    HINTERNET request = WinHttpOpenRequest(c->connect, L"GET", path.c_str(), nullptr, WINHTTP_NO_REFERER,
                                           WINHTTP_DEFAULT_ACCEPT_TYPES, flags);
    if(!request)
    {
        set_err(err, errcap, winhttp_error("WinHttpOpenRequest").c_str());
        mini_ele_ws_close(c, 1000, "request failed");
        return nullptr;
    }
    WinHttpSetOption(request, WINHTTP_OPTION_UPGRADE_TO_WEB_SOCKET, nullptr, 0);

    std::wstring headers = L"Connection: Upgrade\r\nUpgrade: websocket\r\nSec-WebSocket-Version: 13\r\n"
                           L"Sec-WebSocket-Key: " + widen(make_key().c_str()) + L"\r\n";
    if(origin && origin[0]) headers += L"Origin: " + widen(origin) + L"\r\n";
    if(protocols && protocols[0]) headers += L"Sec-WebSocket-Protocol: " + widen(protocols) + L"\r\n";
    headers += L"\r\n";

    BOOL ok = WinHttpSendRequest(request, headers.c_str(), (DWORD) headers.size(), WINHTTP_NO_REQUEST_DATA, 0,
                                 0, 0);
    if(!ok)
    {
        set_err(err, errcap, winhttp_error("WebSocket 握手发送").c_str());
        WinHttpCloseHandle(request);
        mini_ele_ws_close(c, 1000, "handshake send failed");
        return nullptr;
    }
    if(!WinHttpReceiveResponse(request, nullptr))
    {
        set_err(err, errcap, winhttp_error("WebSocket 握手接收").c_str());
        WinHttpCloseHandle(request);
        mini_ele_ws_close(c, 1000, "handshake receive failed");
        return nullptr;
    }

    DWORD status = 0;
    DWORD status_len = sizeof status;
    WinHttpQueryHeaders(request, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER,
                        WINHTTP_HEADER_NAME_BY_INDEX, &status, &status_len, WINHTTP_NO_HEADER_INDEX);
    if(status != 101)
    {
        char msg[128];
        snprintf(msg, sizeof msg, "WebSocket 握手被拒绝（HTTP %lu）", (unsigned long) status);
        set_err(err, errcap, msg);
        WinHttpCloseHandle(request);
        mini_ele_ws_close(c, 1000, "upgrade rejected");
        return nullptr;
    }

    HINTERNET socket = WinHttpWebSocketCompleteUpgrade(request, 0);
    WinHttpCloseHandle(request);
    if(!socket)
    {
        set_err(err, errcap, winhttp_error("WebSocket 升级").c_str());
        mini_ele_ws_close(c, 1000, "upgrade failed");
        return nullptr;
    }
    c->socket = socket;

    /* 接收放在独立线程里阻塞等待；句柄用无限超时，避免 1 ms/500 ms 超时把
     * 同步 receive 变成 ERROR_IO_PENDING。 */
    WinHttpSetTimeouts(c->session, 0, 0, 0, 0);
    c->worker = std::thread(ws_reader, c);
    return c;
}

int mini_ele_ws_send(void *handle, const char *data, int len, int binary)
{
    ws_conn *c = (ws_conn *) handle;
    if(!c || !c->socket || c->closed) return -1;
    if(len < 0 || (len > 0 && !data)) return -1;
    DWORD rc = WinHttpWebSocketSend(c->socket, binary ? WINHTTP_WEB_SOCKET_BINARY_MESSAGE_BUFFER_TYPE
                                                      : WINHTTP_WEB_SOCKET_UTF8_MESSAGE_BUFFER_TYPE,
                                    (PVOID) data, (DWORD) len);
    return rc == ERROR_SUCCESS ? 0 : -1;
}

int mini_ele_ws_poll(void *handle, int timeout_ms, char **out_data, int *out_len, int *out_type,
                     char *err, int errcap)
{
    if(out_data) *out_data = nullptr;
    if(out_len) *out_len = 0;
    if(out_type) *out_type = 0;
    ws_conn *c = (ws_conn *) handle;
    if(!c) return -1;

    (void) timeout_ms; /* 接收线程已经在等，这里只取队列快照。 */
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
    if(c->socket && !c->closed)
    {
        std::string reason_utf8 = reason ? reason : "";
        WinHttpWebSocketClose(c->socket, (USHORT) code, reason_utf8.empty() ? nullptr : (PVOID) reason_utf8.data(),
                              (DWORD) reason_utf8.size());
        c->closed = true;
    }
    if(c->worker.joinable()) c->worker.join();
    if(c->socket) WinHttpCloseHandle(c->socket);
    if(c->connect) WinHttpCloseHandle(c->connect);
    if(c->session) WinHttpCloseHandle(c->session);
    delete c;
}

void mini_ele_ws_free(char *p) { free(p); }

} /* extern "C" */

