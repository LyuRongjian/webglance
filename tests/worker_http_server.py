import sys
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer

FILES = {
    "/worker_http.js": "importScripts('/worker_dep.js');"
                       "self.onmessage = function (e) { postMessage({ http: e.data.n + self.depValue }); };",
    "/worker_dep.js": "self.depValue = 11;",
    "/worker_mod.js": "import { mul } from './worker_mod_dep.js';"
                      "self.onmessage = function (e) { postMessage({ mod: mul(e.data.n) }); };",
    "/worker_mod_dep.js": "export function mul(x) { return x * 2; }",
}

class Handler(BaseHTTPRequestHandler):
    def do_GET(self):
        body = FILES.get(self.path)
        if body is None:
            self.send_error(404)
            return
        data = body.encode("utf-8")
        self.send_response(200)
        self.send_header("Content-Type", "text/javascript; charset=utf-8")
        self.send_header("Content-Length", str(len(data)))
        self.end_headers()
        self.wfile.write(data)

    def log_message(self, fmt, *args):
        sys.stderr.write("[worker-http] " + (fmt % args) + "\n")


if __name__ == "__main__":
    port = int(sys.argv[1]) if len(sys.argv) > 1 else 8124
    ThreadingHTTPServer(("127.0.0.1", port), Handler).serve_forever()
