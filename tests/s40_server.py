#!/usr/bin/env python3
"""阶段40：cookie / 会话验收服务器（127.0.0.1:8130）。

路由：
  /s40_cookie.html  200 + Set-Cookie: sid=abc123; Path=/
                    页面 600ms 后跳到 /s40_check.html
  /s40_check.html   回显请求里的 Cookie
  /s40_asset.html   页面里带一张 /s40_pixel_cookie.png 图片，图片路由回显 Cookie
  /s40_redir        302 -> /s40_redir2，同时 Set-Cookie: hop=one; Path=/
  /s40_redir2       302 -> /s40_after，同时 Set-Cookie: hop2=two; Path=/
  /s40_after        回显请求里的 Cookie
"""
import http.server
import os
import sys

ROOT = os.path.dirname(os.path.abspath(__file__))
PORT = 8130


def page(title, body, script=""):
    return (
        "<!doctype html><html lang=zh-CN><head><meta charset=utf-8><title>"
        + title
        + "</title><style>body{font-family:'Microsoft YaHei',sans-serif;margin:24px}"
        + "h1{color:#0b63b6}p{font-size:18px}</style></head><body><h1>"
        + title
        + "</h1><p>"
        + body
        + "</p>"
        + script
        + "</body></html>"
    ).encode("utf-8")


class Handler(http.server.BaseHTTPRequestHandler):
    protocol_version = "HTTP/1.1"

    def log_message(self, fmt, *args):
        sys.stderr.write("[s40] %s cookie=%s\n" % (self.path, self.headers.get("Cookie", "(none)")))

    def send(self, status, body=b"", headers=None):
        self.send_response(status)
        self.send_header("Content-Type", "text/html; charset=utf-8")
        self.send_header("Content-Length", str(len(body)))
        self.send_header("Cache-Control", "no-store")
        for k, v in (headers or []):
            self.send_header(k, v)
        self.end_headers()
        if body:
            self.wfile.write(body)

    def do_GET(self):
        path = self.path.split("?")[0]
        cookie = self.headers.get("Cookie", "(none)")

        if path == "/s40_cookie.html":
            body = page(
                "阶段40 cookie 起点",
                "服务端已下发 sid=abc123；下面图片请求应自动带上它。"
                '<br><a href="/s40_check.html">去检查页</a>',
                '<img src="/s40_pixel_cookie.png" width="48" height="48">',
            )
            self.send(200, body, [("Set-Cookie", "sid=abc123; Path=/; HttpOnly")])
            return

        if path == "/s40_check.html":
            body = page("阶段40 cookie 已带上", "Cookie: " + cookie)
            self.send(200, body)
            return

        if path == "/s40_asset.html":
            body = page(
                "阶段40 资源请求带 cookie",
                "下面这张图片的请求也应带 sid。",
                '<img src="/s40_pixel_cookie.png" width="48" height="48">',
            )
            self.send(200, body)
            return

        if path == "/s40_pixel_cookie.png":
            png = os.path.join(ROOT, "s38_pixel.png")
            data = open(png, "rb").read()
            self.send_response(200)
            self.send_header("Content-Type", "image/png")
            self.send_header("Content-Length", str(len(data)))
            self.send_header("Cache-Control", "no-store")
            self.end_headers()
            self.wfile.write(data)
            return

        if path == "/s40_redir":
            self.send(302, b"", [("Location", "/s40_redir2"), ("Set-Cookie", "hop=one; Path=/")])
            return
        if path == "/s40_redir2":
            self.send(302, b"", [("Location", "/s40_after"), ("Set-Cookie", "hop2=two; Path=/")])
            return
        if path == "/s40_after":
            body = page("阶段40 302 链 cookie", "Cookie: " + cookie)
            self.send(200, body)
            return

        self.send(404, page("404", "not found"))


if __name__ == "__main__":
    httpd = http.server.ThreadingHTTPServer(("127.0.0.1", PORT), Handler)
    print("s40 server on http://127.0.0.1:%d/" % PORT, flush=True)
    httpd.serve_forever()
