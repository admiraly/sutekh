#!/usr/bin/env python3
# SPDX-FileCopyrightText: 2026 admiraly
# SPDX-License-Identifier: LicenseRef-PolyForm-Perimeter-1.0.1
"""Runs test_http against a server on this machine: test_http.py PATH-TO-test_http. Exit code 77: skipped."""
import http.server
import subprocess
import sys
import tempfile
import threading
import time

FILE = bytes(((i * 2654435761) & 0xFFFFFFFF) >> 24 for i in range(300000))
ranges = 0


class Handler(http.server.BaseHTTPRequestHandler):
    protocol_version = "HTTP/1.1"

    def log_message(self, *args):
        pass

    def answer(self, code, body=b"", headers=(), length=None):
        self.send_response(code)
        for name, value in headers:
            self.send_header(name, value)
        if code != 204:
            self.send_header("Content-Length", str(len(body) if length is None else length))
        self.end_headers()
        if self.command != "HEAD":
            self.wfile.write(body)

    def do_GET(self):
        global ranges
        path, _, query = self.path.partition("?")
        if path == "/":
            self.answer(200, b"root")
        elif path == "/hello":
            text = ("hello " + query).encode()
            self.answer(200, text, [("Content-Type", "text/plain; charset=utf-8"), ("ETag", '"v1"')])
        elif path == "/missing":
            self.answer(404, b"no such thing")
        elif path == "/nothing":
            self.answer(204)
        elif path == "/redirect":
            self.answer(302, b"", [("Location", "/")])
        elif path == "/ranges":
            self.answer(200, str(ranges).encode())
        elif path == "/file":
            wanted = self.headers.get("Range")
            if wanted is None:
                self.answer(200, FILE)
                return
            ranges += 1
            start = int(wanted[len("bytes="):-1])
            if start >= len(FILE):
                self.answer(416, b"", [("Content-Range", "bytes */%d" % len(FILE))])
            else:
                self.answer(206, FILE[start:],
                            [("Content-Range", "bytes %d-%d/%d" % (start, len(FILE) - 1, len(FILE)))])
        elif path in ("/breaks", "/short"):
            self.answer(200, FILE[:100000], length=len(FILE))
            self.close_connection = True
        elif path == "/endless":
            self.send_response(200)
            self.send_header("Connection", "close")
            self.end_headers()
            self.close_connection = True
            for _ in range(1000):
                self.wfile.write(b"x" * 1000)
        elif path == "/slow":
            time.sleep(6)
            self.answer(200, b"late")
        else:
            self.answer(500, b"unexpected path")

    do_HEAD = do_GET

    def do_POST(self):
        body = self.rfile.read(int(self.headers.get("Content-Length", "0")))
        parts = [self.command, self.headers.get("X-Game-Token", ""), self.headers.get("Content-Type", ""),
                 self.headers.get("User-Agent", "")]
        self.answer(200, "|".join(parts).encode() + b"|" + body)

    do_PUT = do_POST


class Server(http.server.ThreadingHTTPServer):
    daemon_threads = True

    def handle_error(self, request, client_address):
        pass  # clients that hang up are part of the test


def main():
    server = Server(("127.0.0.1", 0), Handler)
    threading.Thread(target=server.serve_forever, daemon=True).start()
    with tempfile.TemporaryDirectory(prefix="sutekh-http-") as folder:
        code = subprocess.run([sys.argv[1], "http://127.0.0.1:%d" % server.server_address[1], folder], timeout=100).returncode
    server.shutdown()
    return code


if __name__ == "__main__":
    sys.exit(main())
