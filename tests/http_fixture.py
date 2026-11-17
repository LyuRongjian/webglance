#!/usr/bin/env python3
"""webglance 宿主导航验收用本地 HTTP 站点。

只依赖标准库。用法：
  python tests/http_fixture.py --port 18123

路由：
  /             UTF-8 文档，含相对图片 pixel.png
  /redirect     302 -> /final
  /final        重定向目标，title=redirect-title
  /gbk          Content-Type: text/html; charset=gbk
  /gbk-meta     无 charset 响应头，文档内 <meta charset="gbk">
  /slow         延迟 1 秒返回，用于验证异步导航取消
  /big          256 KB 响应，用于验证 LOAD_PROGRESS
  /cookie-page  JS 写 document.cookie，再经 /cookie-server、/cookie-redirect 验证共享 jar
  /cookie-read-page 只读回显，用于验证重启进程后 cookie 仍在
  /cookie-server 响应带 HttpOnly Set-Cookie
  /cookie-redirect 302 + Set-Cookie -> /final-cookie
  /echo-cookie  回显请求里的 Cookie 头
"""

COOKIE_PAGE = (
    "<!doctype html><html><head><meta charset=\"utf-8\"><title>cookie-title</title></head>"
    "<body><p id=\"p\">cookie-body</p><script>"
    "document.cookie='client=js; Path=/';"
    "fetch('/cookie-server').then(r=>r.text())"
    ".then(()=>fetch('/cookie-redirect')).then(r=>r.text())"
    ".then(()=>fetch('/echo-cookie')).then(r=>r.text())"
    ".then(t=>{window.__cookie=t});"
    "</script></body></html>"
).encode("utf-8")

COOKIE_READ_PAGE = (
    "<!doctype html><html><head><meta charset=\"utf-8\"><title>cookie-read-title</title></head>"
    "<body><p id=\"p\">cookie-read-body</p><script>"
    "fetch('/echo-cookie').then(r=>r.text()).then(t=>{window.__cookie=t});"
    "</script></body></html>"
).encode("utf-8")

import argparse
import gzip
import sys
import time
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer

ROOT = (
    "<!doctype html><html><head><meta charset=\"utf-8\"><title>http-title</title></head>"
    "<body><h1 id=\"h\">http-body</h1><img id=\"pic\" src=\"pixel.png\"></body></html>"
).encode("utf-8")

FINAL = (
    "<!doctype html><html><head><title>redirect-title</title></head>"
    "<body><p id=\"p\">redirect-body</p></body></html>"
).encode("utf-8")

GBK = (
    "<!doctype html><html><head><title>中文标题</title></head>"
    "<body><p id=\"p\">中文正文</p></body></html>"
).encode("gbk")

GBK_META = (
    "<!doctype html><html><head><meta charset=\"gbk\"><title>meta标题</title></head>"
    "<body><p id=\"p\">meta正文</p></body></html>"
).encode("gbk")

BIG = (
    "<!doctype html><html><head><title>big-title</title></head><body><p>big-body</p>"
    + ("x" * (256 * 1024))
    + "</body></html>"
).encode("utf-8")

# 1x1 transparent PNG.
PIXEL = bytes.fromhex(
    "89504e470d0a1a0a0000000d49484452000000010000000108060000001f15c489"
    "0000000d49444154789c6360000000020001e221bc330000000049454e44ae426082"
)


class Handler(BaseHTTPRequestHandler):
    protocol_version = "HTTP/1.1"

    def log_message(self, fmt, *args):
        sys.stderr.write("[fixture] " + (fmt % args) + "\n")

    def send_bytes(self, body, content_type, status=200, extra=None):
        self.send_response(status)
        self.send_header("Content-Type", content_type)
        self.send_header("Content-Length", str(len(body)))
        if extra:
            for key, value in extra.items():
                self.send_header(key, value)
        self.end_headers()
        self.wfile.write(body)

    def send_cookie_server(self):
        body = b"<html><body>server-cookie</body></html>"
        self.send_response(200)
        self.send_header("Content-Type", "text/html; charset=utf-8")
        self.send_header("Content-Length", str(len(body)))
        self.send_header("Set-Cookie", "auth=server; Path=/; HttpOnly")
        self.send_header("Set-Cookie", "theme=dark; Path=/")
        self.end_headers()
        self.wfile.write(body)

    def send_cookie_redirect(self):
        self.send_response(302)
        self.send_header("Location", "/final-cookie")
        self.send_header("Set-Cookie", "hop=one; Path=/")
        self.send_header("Content-Length", "0")
        self.end_headers()

    def do_GET(self):
        path = self.path.split("?", 1)[0]
        if path == "/":
            self.send_bytes(ROOT, "text/html; charset=utf-8")
        elif path == "/redirect":
            self.send_bytes(b"", "text/plain", status=302,
                            extra={"Location": "/final"})
        elif path == "/final":
            self.send_bytes(FINAL, "text/html; charset=utf-8")
        elif path == "/gbk":
            self.send_bytes(GBK, "text/html; charset=gbk")
        elif path == "/gbk-meta":
            self.send_bytes(GBK_META, "text/html")
        elif path == "/pixel.png":
            self.send_bytes(PIXEL, "image/png")
        elif path == "/gzip":
            packed = gzip.compress(ROOT)
            self.send_bytes(packed, "text/html; charset=utf-8",
                            extra={"Content-Encoding": "gzip"})
        elif path == "/cookie-page":
            self.send_bytes(COOKIE_PAGE, "text/html; charset=utf-8")
        elif path == "/cookie-read-page":
            self.send_bytes(COOKIE_READ_PAGE, "text/html; charset=utf-8")
        elif path == "/cookie-server":
            self.send_cookie_server()
        elif path == "/cookie-redirect":
            self.send_cookie_redirect()
        elif path == "/final-cookie":
            self.send_bytes(b"final-cookie", "text/plain; charset=utf-8")
        elif path == "/echo-cookie":
            text = "cookie=" + self.headers.get("Cookie", "") + "\n"
            self.send_bytes(text.encode("utf-8"), "text/plain; charset=utf-8")
        elif path == "/slow":
            time.sleep(1.0)
            self.send_bytes(
                b"<!doctype html><html><head><title>slow-title</title></head>"
                b"<body><p>slow-body</p></body></html>",
                "text/html; charset=utf-8")
        elif path == "/big":
            self.send_bytes(BIG, "text/html; charset=utf-8")
        else:
            self.send_bytes(b"<h1>not found</h1>", "text/html; charset=utf-8", status=404)


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("--port", type=int, default=18123)
    args = parser.parse_args()
    server = ThreadingHTTPServer(("127.0.0.1", args.port), Handler)
    print("fixture listening on http://127.0.0.1:%d" % args.port, flush=True)
    server.serve_forever()


if __name__ == "__main__":
    main()
