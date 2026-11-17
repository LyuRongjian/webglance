"""阶段22 第一片：文件下载验收用的本地 HTTP 服务。

GET /plain.bin    1 MiB 定长字节，无 Content-Disposition
GET /named.bin    64 KiB，带 Content-Disposition: attachment; filename="server-name-2026.bin"
GET /redirect.bin 302 到 /plain.bin
GET /missing.bin  404
GET /big.bin      12 MiB，用来证明不是走 fetch 的 8 MB 内存上限
"""
import os
import sys
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer

PLAIN_SIZE = 1024 * 1024
NAMED_SIZE = 64 * 1024
BIG_SIZE = 12 * 1024 * 1024


def pattern(n, seed):
    return bytes(((i * 31 + seed) & 0xFF) for i in range(n))


PLAIN = pattern(PLAIN_SIZE, 7)
NAMED = pattern(NAMED_SIZE, 11)
BIG = pattern(BIG_SIZE, 13)


class H(BaseHTTPRequestHandler):
    def do_GET(self):
        path = self.path.split("?", 1)[0]
        if path == "/plain.bin":
            self._send(PLAIN, None)
        elif path == "/named.bin":
            self._send(NAMED, 'attachment; filename="server-name-2026.bin"')
        elif path == "/named-star.bin":
            self._send(NAMED, "attachment; filename*=UTF-8''server%2Dstar.bin")
        elif path == "/big.bin":
            self._send(BIG, None)
        elif path == "/redirect.bin":
            self.send_response(302)
            self.send_header("Location", "/plain.bin")
            self.end_headers()
        elif path == "/missing.bin":
            self.send_response(404)
            self.send_header("Content-Length", "0")
            self.end_headers()
        else:
            self.send_response(404)
            self.send_header("Content-Length", "0")
            self.end_headers()

    def _send(self, data, disposition):
        self.send_response(200)
        self.send_header("Content-Type", "application/octet-stream")
        self.send_header("Content-Length", str(len(data)))
        if disposition:
            self.send_header("Content-Disposition", disposition)
        self.end_headers()
        self.wfile.write(data)

    def log_message(self, *args):
        pass


if __name__ == "__main__":
    port = int(sys.argv[1]) if len(sys.argv) > 1 else 8765
    ThreadingHTTPServer(("127.0.0.1", port), H).serve_forever()
