"""阶段31 的本地回显服务：给 tests/s30_net_post.html 验 POST data 与响应体。

file:// 页面不能发 POST，所以探针页 POST 到 http://127.0.0.1:18765/echo。
这个服务只监听回环地址，把 method / path / content-type / X-Probe / body
原样回成 JSON，并带 CORS 头；不读磁盘、不写日志。

用法（仓库根目录）：
    python tools/net_echo.py
"""
import http.server
import json


class Echo(http.server.BaseHTTPRequestHandler):
    def _send(self):
        n = int(self.headers.get('Content-Length') or 0)
        body = self.rfile.read(n) if n else b''
        payload = json.dumps({
            'method': self.command,
            'path': self.path,
            'contentType': self.headers.get('Content-Type') or '',
            'probe': self.headers.get('X-Probe') or '',
            'body': body.decode('utf-8', 'replace'),
        }, ensure_ascii=False).encode('utf-8')
        self.send_response(200)
        self.send_header('Content-Type', 'application/json; charset=utf-8')
        self.send_header('Content-Length', str(len(payload)))
        self.send_header('Access-Control-Allow-Origin', '*')
        self.send_header('Access-Control-Allow-Headers', 'Content-Type, X-Probe')
        self.end_headers()
        self.wfile.write(payload)

    do_GET = _send
    do_POST = _send
    do_OPTIONS = _send

    def log_message(self, fmt, *args):
        pass


if __name__ == '__main__':
    http.server.HTTPServer(('127.0.0.1', 18765), Echo).serve_forever()
