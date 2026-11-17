#!/usr/bin/env python3
"""最小 WebSocket 回显服务，用于 webglance 的 WebSocket 验收。

只实现 RFC6455 的文本/二进制回显和 close；不做分片、压缩、子协议。
用法：python tests/ws_fixture.py --port 18125
"""

import argparse
import base64
import hashlib
import socket
import socketserver
import struct
import sys

GUID = "258EAFA5-E914-47DA-95CA-C5AB0DC85B11"


def recv_exact(sock, n):
    buf = b""
    while len(buf) < n:
        chunk = sock.recv(n - len(buf))
        if not chunk:
            raise ConnectionError("peer closed")
        buf += chunk
    return buf


def read_frame(sock):
    b1, b2 = struct.unpack("!BB", recv_exact(sock, 2))
    opcode = b1 & 0x0F
    masked = b2 & 0x80
    length = b2 & 0x7F
    if length == 126:
        length = struct.unpack("!H", recv_exact(sock, 2))[0]
    elif length == 127:
        length = struct.unpack("!Q", recv_exact(sock, 8))[0]
    mask = recv_exact(sock, 4) if masked else b"\0\0\0\0"
    payload = recv_exact(sock, length) if length else b""
    if masked:
        payload = bytes(payload[i] ^ mask[i % 4] for i in range(len(payload)))
    return opcode, payload


def send_frame(sock, opcode, payload):
    header = struct.pack("!BB", 0x80 | opcode, len(payload) if len(payload) < 126 else 126)
    if len(payload) >= 126:
        header = struct.pack("!BBH", 0x80 | opcode, 126, len(payload))
    sock.sendall(header + payload)


class Handler(socketserver.BaseRequestHandler):
    def handle(self):
        try:
            data = b""
            while b"\r\n\r\n" not in data:
                chunk = self.request.recv(4096)
                if not chunk:
                    return
                data += chunk
            headers = {}
            for line in data.decode("latin-1").split("\r\n")[1:]:
                if ":" in line:
                    k, v = line.split(":", 1)
                    headers[k.strip().lower()] = v.strip()
            key = headers.get("sec-websocket-key", "")
            accept = base64.b64encode(hashlib.sha1((key + GUID).encode()).digest()).decode()
            self.request.sendall(
                ("HTTP/1.1 101 Switching Protocols\r\n"
                 "Upgrade: websocket\r\n"
                 "Connection: Upgrade\r\n"
                 "Sec-WebSocket-Accept: %s\r\n\r\n" % accept).encode()
            )
            while True:
                opcode, payload = read_frame(self.request)
                if opcode == 8:  # close
                    send_frame(self.request, 8, b"")
                    return
                if opcode in (1, 2):
                    send_frame(self.request, opcode, payload)
        except Exception as exc:  # noqa: BLE001 - fixture 只记录并断开
            sys.stderr.write("[ws] %s\n" % exc)


class Server(socketserver.ThreadingTCPServer):
    allow_reuse_address = True
    daemon_threads = True


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("--port", type=int, default=18125)
    args = parser.parse_args()
    server = Server(("127.0.0.1", args.port), Handler)
    print("ws fixture listening on ws://127.0.0.1:%d/echo" % args.port, flush=True)
    server.serve_forever()


if __name__ == "__main__":
    main()
