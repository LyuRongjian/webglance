"""第三十六片/第三十七片：上传二进制验收用的本地 HTTP 服务。

POST /upload 把原始 body 写到 build/_upload_body.bin，返回 {"ok":true,"len":N}。
"""
import os
import sys
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
OUT = os.path.join(ROOT, "build", "_upload_body.bin")


class H(BaseHTTPRequestHandler):
    def do_POST(self):
        n = int(self.headers.get("Content-Length", "0") or "0")
        body = self.rfile.read(n)
        with open(OUT, "wb") as f:
            f.write(body)
        ctype = self.headers.get("Content-Type", "")
        boundary = ""
        for part in ctype.split(";"):
            if part.strip().startswith("boundary="):
                boundary = part.strip().split("=", 1)[1].strip('"')
        file_len = 0
        if boundary:
            marker = ("--" + boundary).encode()
            chunks = body.split(marker)
            for ch in chunks:
                if b"filename=" in ch:
                    head_end = ch.find(b"\r\n\r\n")
                    if head_end >= 0:
                        data = ch[head_end + 4:]
                        if data.endswith(b"\r\n"):
                            data = data[:-2]
                        file_len = len(data)
                        break
        print("upload len=%d file=%d" % (len(body), file_len), flush=True)
        payload = ('{"ok":true,"len":%d,"fileLen":%d}' % (len(body), file_len)).encode()
        self.send_response(200)
        self.send_header("Content-Type", "application/json")
        self.send_header("Content-Length", str(len(payload)))
        self.end_headers()
        self.wfile.write(payload)

    def log_message(self, *args):
        pass


if __name__ == "__main__":
    port = int(sys.argv[1]) if len(sys.argv) > 1 else 8124
    ThreadingHTTPServer(("127.0.0.1", port), H).serve_forever()
