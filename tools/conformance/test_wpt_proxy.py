import http.server
import io
import tempfile
import threading
import unittest
import urllib.error
import urllib.request
from unittest.mock import patch

from wpt_proxy import Handler, fetch_upstream


class ProxyFetchTests(unittest.TestCase):
    @staticmethod
    def http_error(status):
        return urllib.error.HTTPError("https://wpt.live/test.js", status, "failure", {}, None)

    def test_retries_transient_failures_and_returns_response(self):
        response = io.BytesIO(b"script")
        response.headers = {"Content-Type": "text/javascript"}
        with patch("wpt_proxy.urllib.request.urlopen",
                   side_effect=[self.http_error(502), urllib.error.URLError("reset"), response]) as open_url, \
             patch("wpt_proxy.time.sleep"):
            self.assertEqual(fetch_upstream("https://wpt.live/test.js", "text/plain", True),
                             (b"script", "text/javascript"))
        self.assertEqual(open_url.call_count, 3)

    def test_permanent_failure_and_dynamic_requests_are_not_retried(self):
        for status, retry in [(404, True), (502, False)]:
            with self.subTest(status=status, retry=retry), \
                 patch("wpt_proxy.urllib.request.urlopen", side_effect=self.http_error(status)) as open_url:
                with self.assertRaises(urllib.error.HTTPError) as caught:
                    fetch_upstream("https://wpt.live/test.js", "text/plain", retry)
                self.assertEqual(caught.exception.code, status)
                self.assertEqual(open_url.call_count, 1)

    def test_exhausted_retries_preserve_failure(self):
        with patch("wpt_proxy.urllib.request.urlopen", side_effect=self.http_error(503)) as open_url, \
             patch("wpt_proxy.time.sleep"):
            with self.assertRaises(urllib.error.HTTPError) as caught:
                fetch_upstream("https://wpt.live/test.js", "text/plain", True)
        self.assertEqual(caught.exception.code, 503)
        self.assertEqual(open_url.call_count, 3)

    def test_deadline_prevents_another_attempt(self):
        with patch("wpt_proxy.urllib.request.urlopen", side_effect=self.http_error(502)) as open_url, \
             patch("wpt_proxy.time.monotonic", side_effect=[0, 0, 12]):
            with self.assertRaises(TimeoutError):
                fetch_upstream("https://wpt.live/test.js", "text/plain", True)
        self.assertEqual(open_url.call_count, 1)

    def test_proxy_caches_success_after_upstream_error(self):
        class Upstream(http.server.BaseHTTPRequestHandler):
            requests = 0

            def log_message(self, fmt, *args):
                pass

            def do_GET(self):
                type(self).requests += 1
                status = 502 if type(self).requests == 1 or self.path.startswith("/dynamic") else 200
                body = b"retry" if status == 502 else b"script"
                self.send_response(status)
                self.send_header("Content-Length", str(len(body)))
                self.end_headers()
                self.wfile.write(body)

        with tempfile.TemporaryDirectory() as directory, \
             http.server.ThreadingHTTPServer(("127.0.0.1", 0), Upstream) as upstream, \
             http.server.ThreadingHTTPServer(("127.0.0.1", 0), Handler) as proxy, \
             patch.object(Handler, "cache", directory), \
             patch("wpt_proxy.UPSTREAM", f"http://127.0.0.1:{upstream.server_port}"):
            threads = [threading.Thread(target=server.serve_forever) for server in (upstream, proxy)]
            for thread in threads:
                thread.start()
            try:
                url = f"http://127.0.0.1:{proxy.server_port}/test.js"
                for _ in range(2):
                    with urllib.request.urlopen(url, timeout=5) as response:
                        self.assertEqual(response.read(), b"script")
                self.assertEqual(Upstream.requests, 2)
                for path in ("/dynamic.py", "/dynamic.js?x=1"):
                    with self.assertRaises(urllib.error.HTTPError) as caught:
                        urllib.request.urlopen(f"http://127.0.0.1:{proxy.server_port}{path}", timeout=5)
                    self.assertEqual(caught.exception.code, 502)
                self.assertEqual(Upstream.requests, 4)
            finally:
                proxy.shutdown()
                upstream.shutdown()
                for thread in threads:
                    thread.join()


if __name__ == "__main__":
    unittest.main()
