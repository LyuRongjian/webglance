import json
import sys
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer


class Handler(BaseHTTPRequestHandler):
    def _reply(self, code, payload):
        data = json.dumps(payload, ensure_ascii=False).encode("utf-8")
        self.send_response(code)
        self.send_header("Content-Type", "application/json; charset=utf-8")
        self.send_header("Content-Length", str(len(data)))
        self.send_header("X-Server", "webglance-xhr")
        self.end_headers()
        self.wfile.write(data)

    def do_GET(self):
        if self.path.startswith("/missing"):
            self._reply(404, {"error": "missing"})
            return
        if self.path.startswith("/platform-config.json"):
            self._reply(200, {
                "Version": "6.2.0",
                "Title": "PureAdmin",
                "FixedHeader": True,
                "HiddenSideBar": False,
                "MultiTagsCache": False,
                "KeepAlive": True,
                "Layout": "vertical",
                "Theme": "light",
                "DarkMode": False,
                "OverallStyle": "light",
                "Grey": False,
                "Weak": False,
                "HideTabs": False,
                "HideFooter": False,
                "Stretch": False,
                "SidebarStatus": True,
                "EpThemeColor": "#409EFF",
                "ShowLogo": True,
                "ShowModel": "smart",
                "MenuArrowIconNoTransition": False,
                "CachingAsyncRoutes": False,
                "TooltipEffect": "light",
                "ResponsiveStorageNameSpace": "responsive-",
                "MenuSearchHistory": 6,
            })
            return
        if self.path.startswith("/get-async-routes"):
            self._reply(200, {"success": True, "data": []})
            return
        self._reply(200, {
            "method": "GET",
            "path": self.path,
            "x-test": self.headers.get("X-Test", ""),
        })

    def do_POST(self):
        length = int(self.headers.get("Content-Length", "0") or 0)
        body = self.rfile.read(length).decode("utf-8", "replace") if length else ""
        if self.path.startswith("/login"):
            self._reply(200, {
                "success": True,
                "data": {
                    "avatar": "",
                    "username": "admin",
                    "nickname": "Admin",
                    "roles": ["admin"],
                    "permissions": ["*:*:*"],
                    "accessToken": "mock-access-token",
                    "refreshToken": "mock-refresh-token",
                    "expires": "2026/12/31 00:00:00",
                },
            })
            return
        if self.path.startswith("/refresh-token"):
            self._reply(200, {
                "success": True,
                "data": {
                    "accessToken": "mock-access-token-2",
                    "refreshToken": "mock-refresh-token-2",
                    "expires": "2026/12/31 00:00:00",
                },
            })
            return
        self._reply(200, {
            "method": "POST",
            "path": self.path,
            "body": body,
            "content-type": self.headers.get("Content-Type", ""),
            "x-test": self.headers.get("X-Test", ""),
        })

    def log_message(self, fmt, *args):
        sys.stderr.write("[xhr-server] " + (fmt % args) + "\n")


if __name__ == "__main__":
    port = int(sys.argv[1]) if len(sys.argv) > 1 else 8123
    ThreadingHTTPServer(("127.0.0.1", port), Handler).serve_forever()
