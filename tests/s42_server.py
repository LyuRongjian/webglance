import gzip
import http.server
import posixpath
import socketserver
import sys

PORT = 8132
ROOT = "tests"


def gz(data):
    return gzip.compress(data, compresslevel=6)


HTML = """<!doctype html>
<html><head><meta charset="utf-8"><title>阶段42 gzip 响应</title>
<link rel="stylesheet" href="./s42.css">
<script src="./s42.js"></script>
</head><body>
<h1>阶段42 gzip 响应</h1>
<p>页面：<b id="out">等待</b></p>
<p>fetch：<b id="data">等待</b></p>
<p>如果三处都显示 ok，说明 HTML、CSS、JS、fetch JSON 都走了解压路径。</p>
</body></html>
""".encode("utf-8")

CSS = b"""body { background: #eef3ff; color: #222; margin: 24px; }
h1 { color: #123f8f; font-size: 28px; }
b { color: #146c43; }
"""

JS = b"""document.getElementById('out').textContent = 'gzip-ok';
fetch('./s42_data.json').then(function (r) { return r.json(); }).then(function (d) {
  document.getElementById('data').textContent = d.value;
}).catch(function (e) {
  document.getElementById('data').textContent = 'gzip-fail: ' + e;
});
"""

JSON = b'{"value":"json-ok"}'


class Handler(http.server.BaseHTTPRequestHandler):
    def log_message(self, fmt, *args):
        sys.stderr.write("%s %s\n" % (self.client_address[0], fmt % args))

    def do_GET(self):
        accept = self.headers.get("Accept-Encoding", "")
        print("%s %s accept-encoding=%r" % (self.command, self.path, accept), flush=True)
        path = self.path.split("?", 1)[0]
        path = posixpath.normpath(path)
        if not path.startswith("/"):
            path = "/" + path
        if path == "/s42_page.html":
            body = HTML
            ctype = "text/html; charset=utf-8"
        elif path == "/s42.css":
            body = CSS
            ctype = "text/css; charset=utf-8"
        elif path == "/s42.js":
            body = JS
            ctype = "text/javascript; charset=utf-8"
        elif path == "/s42_data.json":
            body = JSON
            ctype = "application/json; charset=utf-8"
        else:
            self.send_error(404)
            return
        packed = gz(body)
        self.send_response(200)
        self.send_header("Content-Type", ctype)
        self.send_header("Content-Encoding", "gzip")
        self.send_header("Content-Length", str(len(packed)))
        self.send_header("Cache-Control", "no-store")
        self.end_headers()
        self.wfile.write(packed)


if __name__ == "__main__":
    socketserver.TCPServer.allow_reuse_address = True
    with socketserver.TCPServer(("127.0.0.1", PORT), Handler) as httpd:
        print("listening 127.0.0.1:%d" % PORT, flush=True)
        httpd.serve_forever()
