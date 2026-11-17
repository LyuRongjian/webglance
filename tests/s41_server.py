import http.server
import os
import sys

ROOT = os.path.dirname(os.path.abspath(__file__))


class Handler(http.server.SimpleHTTPRequestHandler):
    def __init__(self, *args, **kwargs):
        super().__init__(*args, directory=ROOT, **kwargs)

    def log_message(self, fmt, *args):
        sys.stderr.write("[s41] " + (fmt % args) + "\n")
        sys.stderr.flush()


def main():
    server = http.server.ThreadingHTTPServer(("127.0.0.1", 8131), Handler)
    print("s41 server http://127.0.0.1:8131", flush=True)
    server.serve_forever()


if __name__ == "__main__":
    main()
