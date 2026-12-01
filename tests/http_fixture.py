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
  /sjis         Shift_JIS（响应头声明）
  /sjis-meta    无 charset 响应头，文档内 <meta charset="shift_jis">
  /big5         Big5（响应头声明）
  /gb18030      GB18030（响应头声明）
  /cp1252       windows-1252（响应头声明）
  /utf16le      UTF-16LE（响应头声明）
  /unknown-meta 响应头 charset=x-bogus，回退文档内 <meta charset="gbk">
  /bad-gbk      GBK 流里夹一个非法字节，验证 U+FFFD 替换
  /slow         延迟 1 秒返回，用于验证异步导航取消
  /big          256 KB 响应，用于验证 LOAD_PROGRESS
  /cookie-page  JS 写 document.cookie，再经 /cookie-server、/cookie-redirect 验证共享 jar
  /cookie-read-page 只读回显，用于验证重启进程后 cookie 仍在
  /cookie-server 响应带 HttpOnly Set-Cookie
  /cookie-redirect 302 + Set-Cookie -> /final-cookie
  /echo-cookie  回显请求里的 Cookie 头
  /frame-page   父页 + 同源 iframe（src=/frame-child）
  /frame-child  子帧 HTML，验证子帧渲染与嵌套浏览上下文
  /frame-srcdoc srcdoc 内联子帧
  /frame-post-page / /frame-post-child  跨帧 postMessage 双向队列
  /frame-document-url  iframe 空响应与重定向 URL 回归
  /redirect-empty     302 -> /empty
  /empty              零字节 HTML（HTTP 200）
"""

CODEC_PAGE = (
    "<!doctype html><html><head><meta charset=\"utf-8\"><title>codec-wait</title></head>"
    "<body><p id=\"p\">codec-body</p><script>"
    "Promise.all([fetch('/deflate').then(r=>r.text()),fetch('/br').then(r=>r.text())])"
    ".then(v=>{document.title='codec-'+v[0].length+'-'+v[1].length;"
    "document.getElementById('p').textContent='codec-'+v[0].length+'-'+v[1].length;})"
    ".catch(e=>{document.title='codec-fail';document.getElementById('p').textContent='codec-fail:'+e.message;});"
    "</script></body></html>"
).encode("utf-8")

CACHE_PAGE = (
    "<!doctype html><html><head><meta charset=\"utf-8\"><title>cache-wait</title></head>"
    "<body><p id=\"p\">cache-body</p><script>"
    "fetch('/cache').then(r=>r.text()).then(t=>fetch('/cache').then(r=>r.text()).then(t2=>{"
    "document.title='cache-'+t+'-'+t2;document.getElementById('p').textContent='cache-'+t+'-'+t2;}))"
    ".catch(e=>{document.title='cache-fail';document.getElementById('p').textContent='cache-fail:'+e.message;});"
    "</script></body></html>"
).encode("utf-8")

CORS_PAGE = (
    "<!doctype html><html><head><meta charset=\"utf-8\"><title>cors-wait</title></head>"
    "<body><p id=\"p\">cors-body</p><script>"
    "fetch('http://127.0.0.1:18124/cors-data',{headers:{'X-Test':'1'}})"
    ".then(r=>r.text()).then(t=>{document.title='cors-'+t;document.getElementById('p').textContent='cors-'+t;})"
    ".catch(e=>{document.title='cors-fail';document.getElementById('p').textContent='cors-fail:'+e.message;});"
    "</script></body></html>"
).encode("utf-8")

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


FRAME_CHILD = (
    "<!doctype html><html><head><meta charset=\"utf-8\"><title>frame-child-title</title>"
    "<style>body{margin:8px;background:#eef7ff}</style></head>"
    "<body><h3>子帧 HTTP</h3><p id=\"p\">frame-child-body</p></body></html>"
).encode("utf-8")

FRAME_PAGE = (
    "<!doctype html><html><head><meta charset=\"utf-8\"><title>frame-parent-title</title></head>"
    "<body><h2>父页 HTTP iframe</h2>"
    "<iframe id=\"f1\" src=\"/frame-child\" width=\"420\" height=\"200\"></iframe>"
    "<p id=\"out\">frame-parent-body</p></body></html>"
).encode("utf-8")

FRAME_SRCDOC = (
    "<!doctype html><html><head><meta charset=\"utf-8\"><title>srcdoc-parent</title></head>"
    "<body><h2>srcdoc 父页</h2>"
    "<iframe id=\"f1\" width=\"420\" height=\"200\" "
    "srcdoc=\"&lt;!doctype html&gt;&lt;html&gt;&lt;body style='background:#eef7ff'&gt;"
    "&lt;p id='p'&gt;srcdoc-child-body&lt;/p&gt;&lt;/body&gt;&lt;/html&gt;\"></iframe>"
    "<p id=\"out\">srcdoc-parent-body</p></body></html>"
).encode("utf-8")

FRAME_POST_CHILD = (
    "<!doctype html><html><head><meta charset=\"utf-8\"><title>post-child-title</title></head>"
    "<body><p id=\"p\">post-child-wait</p><script>"
    "window.addEventListener('message',function(e){var d=e.data||{};"
    "if(d.kind==='ping'){document.getElementById('p').textContent='post-child-got';"
    "e.source.postMessage({kind:'pong',title:document.title},'*');}});"
    "</script></body></html>"
).encode("utf-8")

FRAME_POST_PAGE = (
    "<!doctype html><html><head><meta charset=\"utf-8\"><title>post-parent-title</title></head>"
    "<body><h2>postMessage 父页</h2>"
    "<iframe id=\"f1\" src=\"/frame-post-child\" width=\"420\" height=\"200\"></iframe>"
    "<p id=\"out\">post-parent-wait</p><script>"
    "window.addEventListener('message',function(e){var d=e.data||{};"
    "if(d.kind==='pong'){document.getElementById('out').textContent='post-parent-'+d.title;}});"
    "setTimeout(function(){document.getElementById('f1').contentWindow.postMessage({kind:'ping'},'*');},50);"
    "</script></body></html>"
).encode("utf-8")


def legacy_page(codec, charset, title, body, sample):
    html = (
        "<!doctype html><html><head><meta charset=\"%s\"><title>%s</title></head>"
        "<body><p id=\"p\">%s</p><p>%s</p></body></html>" % (charset, title, body, sample)
    )
    return html.encode(codec)


SJIS_PAGE = legacy_page("shift_jis", "shift_jis", "sjis-ok", "sjis-body", "シフトJIS 日本語")
SJIS_META_PAGE = legacy_page("shift_jis", "shift_jis", "sjis-meta-ok", "sjis-meta-body", "メタ宣言")
BIG5_PAGE = legacy_page("big5", "big5", "big5-ok", "big5-body", "繁體中文 測試")
GB18030_PAGE = legacy_page("gb18030", "gb18030", "gb18030-ok", "gb18030-body", "中文𠀀")
CP1252_PAGE = legacy_page("cp1252", "windows-1252", "cp1252-ok", "cp1252-body", "café €")
UTF16LE_PAGE = legacy_page("utf-16le", "utf-16le", "utf16le-ok", "utf16le-body", "UTF-16LE 中文")
UNKNOWN_META_PAGE = legacy_page("gbk", "gbk", "unknown-meta-ok", "unknown-meta-body", "回退成功")
BAD_GBK_PAGE = (
    b"<!doctype html><html><head><meta charset=\"gbk\"><title>bad-gbk-ok</title></head>"
    b"<body><p id=\"p\">bad-gbk-body</p><p>\x81</p></body></html>"
)

import argparse
import gzip
import os
import sys
import time
import zlib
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

# 1x1 transparent PNG, used as the smallest image fixture.
# 1x1 透明 PNG，用作最小图片夹具。
PIXEL = bytes.fromhex(
    "89504e470d0a1a0a0000000d49484452000000010000000108060000001f15c489"
    "0000000d49444154789c6360000000020001e221bc330000000049454e44ae426082"
)


class Handler(BaseHTTPRequestHandler):
    protocol_version = "HTTP/1.1"
    cache_hits = 0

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

    def do_OPTIONS(self):
        self.send_response(204)
        self.send_header("Access-Control-Allow-Origin", self.headers.get("Origin", "*"))
        self.send_header("Access-Control-Allow-Methods", "GET, POST, PUT, DELETE, PATCH, OPTIONS")
        self.send_header("Access-Control-Allow-Headers", "Content-Type, X-Test, Authorization")
        self.send_header("Access-Control-Max-Age", "600")
        self.send_header("Content-Length", "0")
        self.end_headers()

    def do_GET(self):
        path = self.path.split("?", 1)[0]
        if path == "/":
            self.send_bytes(ROOT, "text/html; charset=utf-8")
        elif path == "/cors-page":
            self.send_bytes(CORS_PAGE, "text/html; charset=utf-8")
        elif path == "/cache-page":
            self.send_bytes(CACHE_PAGE, "text/html; charset=utf-8")
        elif path == "/codec-page":
            self.send_bytes(CODEC_PAGE, "text/html; charset=utf-8")
        elif path == "/deflate":
            packed = zlib.compress(ROOT)
            self.send_bytes(packed, "text/html; charset=utf-8",
                            extra={"Content-Encoding": "deflate"})
        elif path == "/br":
            sample = os.path.join(os.path.dirname(__file__), "br_sample.bin")
            with open(sample, "rb") as fh:
                packed = fh.read()
            self.send_bytes(packed, "application/json",
                            extra={"Content-Encoding": "br"})
        elif path == "/cache":
            Handler.cache_hits += 1
            if self.headers.get("If-None-Match") == '"v1"':
                self.send_response(304)
                self.send_header("ETag", '"v1"')
                self.send_header("Cache-Control", "max-age=60")
                self.send_header("Content-Length", "0")
                self.end_headers()
            else:
                self.send_bytes(("cache-%d" % Handler.cache_hits).encode(), "text/plain; charset=utf-8",
                                extra={"ETag": '"v1"', "Cache-Control": "max-age=60"})
        elif path == "/cors-data":
            self.send_bytes(b"cors-ok", "text/plain; charset=utf-8",
                            extra={"Access-Control-Allow-Origin": self.headers.get("Origin", "*")})
        elif path == "/redirect":
            self.send_bytes(b"", "text/plain", status=302,
                            extra={"Location": "/final"})
        elif path == "/final":
            self.send_bytes(FINAL, "text/html; charset=utf-8")
        elif path == "/redirect-empty":
            self.send_bytes(b"", "text/plain", status=302,
                            extra={"Location": "/empty"})
        elif path == "/empty":
            self.send_bytes(b"", "text/html; charset=utf-8")
        elif path == "/gbk":
            self.send_bytes(GBK, "text/html; charset=gbk")
        elif path == "/gbk-meta":
            self.send_bytes(GBK_META, "text/html")
        elif path == "/sjis":
            self.send_bytes(SJIS_PAGE, "text/html; charset=shift_jis")
        elif path == "/sjis-meta":
            self.send_bytes(SJIS_META_PAGE, "text/html")
        elif path == "/big5":
            self.send_bytes(BIG5_PAGE, "text/html; charset=big5")
        elif path == "/gb18030":
            self.send_bytes(GB18030_PAGE, "text/html; charset=gb18030")
        elif path == "/cp1252":
            self.send_bytes(CP1252_PAGE, "text/html; charset=windows-1252")
        elif path == "/utf16le":
            self.send_bytes(UTF16LE_PAGE, "text/html; charset=utf-16le")
        elif path == "/unknown-meta":
            self.send_bytes(UNKNOWN_META_PAGE, "text/html; charset=x-bogus")
        elif path == "/bad-gbk":
            self.send_bytes(BAD_GBK_PAGE, "text/html; charset=gbk")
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
        elif path == "/frame-page":
            self.send_bytes(FRAME_PAGE, "text/html; charset=utf-8")
        elif path == "/frame-document-url":
            with open(os.path.join(os.path.dirname(__file__), "frame_document_url.html"), "rb") as fh:
                self.send_bytes(fh.read(), "text/html; charset=utf-8")
        elif path == "/frame-child":
            self.send_bytes(FRAME_CHILD, "text/html; charset=utf-8")
        elif path == "/frame-srcdoc":
            self.send_bytes(FRAME_SRCDOC, "text/html; charset=utf-8")
        elif path == "/frame-post-page":
            self.send_bytes(FRAME_POST_PAGE, "text/html; charset=utf-8")
        elif path == "/frame-post-child":
            self.send_bytes(FRAME_POST_CHILD, "text/html; charset=utf-8")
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
