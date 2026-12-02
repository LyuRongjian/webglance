#!/usr/bin/env python3
"""本地 WPT 缓存代理 + 结果上报替换。

用法:
    python tools/conformance/wpt_proxy.py --port 8124 --cache build/_suites/wptcache

请求 /<path> 时:
  - /resources/testharnessreport.js  -> 返回本目录下的 wpt_report.js（把结果打进 console）
  - 其余路径 -> 命中 cache 直接返回；未命中则从 https://wpt.live/<path> 拉取并落盘
这样引擎只要访问 127.0.0.1 就能跑官方 wpt.live 上的任何 testharness 用例。
"""
import argparse
import http.client
import http.server
import json
import os
import socketserver
import sys
import time
import urllib.error
import urllib.parse
import urllib.request

UPSTREAM = "https://wpt.live"
HERE = os.path.dirname(os.path.abspath(__file__))
REPORT_JS = os.path.join(HERE, "wpt_report.js")
VENDOR_JS = os.path.join(HERE, "testdriver_vendor.js")
try:
    with open(os.path.join(HERE, "encoding_labels.json"), "r", encoding="utf-8") as f:
        ENCODING_LABELS = json.load(f)
except OSError:
    ENCODING_LABELS = {}

CONTENT_TYPES = {
    ".html": "text/html; charset=utf-8",
    ".js": "text/javascript; charset=utf-8",
    ".css": "text/css; charset=utf-8",
    ".json": "application/json; charset=utf-8",
    ".svg": "image/svg+xml",
    ".png": "image/png",
    ".woff2": "font/woff2",
    ".txt": "text/plain; charset=utf-8",
}


def fetch_upstream(url, fallback_type, retry):
    request = urllib.request.Request(url, headers={"User-Agent": "webglance-wpt-proxy/1.0"})
    deadline = time.monotonic() + 12
    for attempt in range(3 if retry else 1):
        try:
            with urllib.request.urlopen(request, timeout=max(0.1, deadline - time.monotonic())) as response:
                return response.read(), response.headers.get("Content-Type") or fallback_type
        except urllib.error.HTTPError as error:
            if error.code not in (502, 503, 504) or not retry or attempt == 2:
                raise
        except (urllib.error.URLError, OSError, http.client.HTTPException):
            if not retry or attempt == 2:
                raise
        if time.monotonic() + 0.25 >= deadline:
            raise TimeoutError("WPT upstream retry deadline exceeded")
        sys.stderr.write(f"[proxy] retry {attempt + 1} {url}\n")
        time.sleep(0.25)


class Handler(http.server.BaseHTTPRequestHandler):
    cache = ""
    proto_version = "HTTP/1.1"

    def log_message(self, fmt, *args):
        pass

    def _send(self, body, ctype, code=200):
        self.send_response(code)
        self.send_header("Content-Type", ctype)
        self.send_header("Content-Length", str(len(body)))
        self.send_header("Cache-Control", "no-store")
        self.end_headers()
        try:
            self.wfile.write(body)
        except (BrokenPipeError, ConnectionResetError):
            pass

    def do_GET(self):
        parsed = urllib.parse.urlparse(self.path)
        if parsed.path == "/common/redirect.py":
            loc = urllib.parse.parse_qs(parsed.query).get("location", [""])[0]
            if loc:
                self.send_response(302)
                self.send_header("Location", loc)
                self.send_header("Content-Length", "0")
                self.send_header("Cache-Control", "no-store")
                self.end_headers()
                return
        path = parsed.path
        if path == "/resources/testharnessreport.js":
            with open(REPORT_JS, "rb") as f:
                return self._send(f.read(), "text/javascript; charset=utf-8")
        if path == "/resources/testdriver-vendor.js":
            with open(VENDOR_JS, "rb") as f:
                return self._send(f.read(), "text/javascript; charset=utf-8")
        if path == "/__ping":
            return self._send(b"ok", "text/plain")
        # WPT The encoding.py is a dynamic script: press ?label= returns 37 bytes
        # `<!doctype html><meta charset="label">` Upstream static stations don't have Content-Type.
        # And 105 labels will drag CharacterSet pages to 130s+, which is directly synthesized.
        # WPT 的 encoding.py 是动态脚本：按 ?label= 返回 37 字节的
        # `<!doctype html><meta charset="label">`。上游静态站不带 Content-Type，
        # 且 105 个 label 逐个回源会把 CharacterSet 页拖到 130s+，这里直接合成。
        if path == "/dom/nodes/encoding.py":
            label = urllib.parse.parse_qs(parsed.query).get("label", [""])[0]
            canonical = ENCODING_LABELS.get(label.strip().lower(), label)
            body = ('<!doctype html><meta charset="%s">'
                    '<script>window.__wgCharsetName=%s;</script>'
                    % (label, json.dumps(canonical))).encode("utf-8")
            return self._send(body, "text/html; charset=utf-8")

        rel = path.lstrip("/")
        if not rel:
            rel = "index.html"
        local = os.path.join(self.cache, rel.replace("/", os.sep))
        if rel.endswith("/"):
            rel = rel + "__index.html"
            local = os.path.join(self.cache, rel.replace("/", os.sep))
        # The request with query (encoding.py ?label=...) cannot press the path cache,
        # Otherwise 105 different labels will overwhelm each other; go straight back to the source and do not drop the disc.
        # 带 query 的请求（encoding.py?label=... 这类）不能按 path 缓存，
        # 否则 105 个不同 label 会互相覆盖；直接回源，不落盘。
        if not parsed.query and os.path.isfile(local):
            with open(local, "rb") as f:
                body = f.read()
            return self._send(body, CONTENT_TYPES.get(os.path.splitext(rel)[1].lower(), "application/octet-stream"))

        url = UPSTREAM + "/" + rel
        if parsed.query:
            url += "?" + parsed.query
        try:
            body, ctype = fetch_upstream(
                url, CONTENT_TYPES.get(os.path.splitext(rel)[1].lower(), "application/octet-stream"),
                not parsed.query and os.path.splitext(rel)[1].lower() in CONTENT_TYPES)
        except urllib.error.HTTPError as e:
            sys.stderr.write(f"[proxy] HTTP {e.code} {rel}\n")
            return self._send(b"upstream error" if e.code >= 500 else b"not found", "text/plain", e.code)
        except (urllib.error.URLError, OSError, http.client.HTTPException) as e:
            sys.stderr.write(f"[proxy] ERR {rel}: {e}\n")
            return self._send(b"upstream error", "text/plain", 502)

        if not parsed.query:
            os.makedirs(os.path.dirname(local), exist_ok=True)
            with open(local, "wb") as f:
                f.write(body)
        return self._send(body, ctype)


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--port", type=int, default=8124)
    ap.add_argument("--cache", default=os.path.join("build", "_suites", "wptcache"))
    a = ap.parse_args()
    Handler.cache = os.path.abspath(a.cache)
    os.makedirs(Handler.cache, exist_ok=True)
    socketserver.TCPServer.allow_reuse_address = True
    with socketserver.ThreadingTCPServer(("127.0.0.1", a.port), Handler) as httpd:
        sys.stderr.write(f"[proxy] listening on 127.0.0.1:{a.port}, cache={Handler.cache}\n")
        httpd.serve_forever()


if __name__ == "__main__":
    main()
