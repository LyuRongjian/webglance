#!/usr/bin/env python3
"""阶段38 HTTP 元数据验收服务器（只监听 127.0.0.1:8124）。

路由：
  /old/s38_redirect.html  -> 302 /new/s38_final.html?from=redirect
  /new/s38_final.html     -> UTF-8 最终页（相对 CSS / 图片 / fetch）
  /s38_gbk.html           -> GBK 字节，响应头带 charset=gbk
  /s38_meta_gbk.html      -> GBK 字节，响应头不带 charset，文档内 <meta charset=gbk>
"""

import os
import sys
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer
from urllib.parse import urlparse

ROOT = os.path.dirname(os.path.abspath(__file__))
PORT = 8124

FINAL_HTML = """<!doctype html>
<html lang="zh-CN">
<head>
<meta charset="utf-8">
<title>阶段38 重定向最终 URL</title>
<link rel="stylesheet" href="s38_style.css">
</head>
<body>
<h1>阶段38 重定向最终 URL</h1>
<p id="loc">location: 计算中</p>
<img src="s38_pixel.png" width="48" height="48" alt="pixel">
<p id="fetch">fetch: 等待</p>
<script>
document.getElementById('loc').textContent =
  'location: ' + location.href + ' | search=' + location.search + ' | length=' + history.length;
fetch('s38_data.json').then(function (r) { return r.text(); }).then(function (t) {
  document.getElementById('fetch').textContent = 'fetch: ' + t;
});
</script>
</body>
</html>
"""

GBK_HTML = """<!doctype html>
<html lang="zh-CN">
<head>
<meta charset="gbk">
<title>阶段38 GBK 文档</title>
</head>
<body>
<h1>中文标题：阶段38 GBK 文档</h1>
<p>这一行是 GBK 编码的中文，用来验证解码后不是乱码。</p>
<p id="loc">location: 计算中</p>
<script>
document.getElementById('loc').textContent = 'location: ' + location.href;
</script>
</body>
</html>
"""

META_GBK_HTML = """<!doctype html>
<html lang="zh-CN">
<head>
<title>阶段38 META GBK 文档</title>
</head>
<body>
<h1>中文标题：阶段38 META GBK 文档</h1>
<p>这一行靠文档里的 meta charset=gbk 识别。</p>
</body>
</html>
"""


class Handler(BaseHTTPRequestHandler):
    def log_message(self, fmt, *args):
        sys.stderr.write("%s - %s\n" % (self.address_string(), fmt % args))

    def send_bytes(self, body, content_type, status=200):
        self.send_response(status)
        self.send_header("Content-Type", content_type)
        self.send_header("Content-Length", str(len(body)))
        self.end_headers()
        self.wfile.write(body)

    def do_GET(self):
        path = urlparse(self.path).path
        if path == "/old/s38_redirect.html":
            self.send_response(302)
            self.send_header("Location", "/new/s38_final.html?from=redirect")
            self.send_header("Content-Length", "0")
            self.end_headers()
            return
        if path == "/s38_gbk.html":
            self.send_bytes(GBK_HTML.encode("gbk"), "text/html; charset=gbk")
            return
        if path == "/s38_meta_gbk.html":
            # Deliberately not writing charset, leaving the client only to judge from <meta>.
            # 故意不写 charset，让客户端只能从 <meta> 判断。
            self.send_bytes(META_GBK_HTML.encode("gbk"), "text/html")
            return

        if path == "/new/s38_final.html":
            self.send_bytes(FINAL_HTML.encode("utf-8"), "text/html; charset=utf-8")
            return

        file_map = {
            "/new/s38_style.css": ("s38_style.css", "text/css; charset=utf-8"),
            "/new/s38_data.json": ("s38_data.json", "application/json; charset=utf-8"),
            "/new/s38_pixel.png": ("s38_pixel.png", "image/png"),
        }
        if path in file_map:
            name, ctype = file_map[path]
            with open(os.path.join(ROOT, name), "rb") as f:
                self.send_bytes(f.read(), ctype)
            return
        if path == "/s38_final.html":
            self.send_bytes(FINAL_HTML.encode("utf-8"), "text/html; charset=utf-8")
            return

        self.send_bytes(b"not found", "text/plain; charset=utf-8", 404)


if __name__ == "__main__":
    ThreadingHTTPServer(("127.0.0.1", PORT), Handler).serve_forever()
