#!/usr/bin/env python3
"""Predogled spletnega vmesnika na računalniku. Isti C++ API kot na napravi (tests/api_cli).
Uporaba: ./tests/run.sh && python3 tests/dev_server.py  -> http://localhost:8765"""
import subprocess
import sys
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
CLI = ROOT / "tests" / "out" / "api_cli"
DATA = ROOT / "tests" / "out" / "data"


class Handler(BaseHTTPRequestHandler):
    def reply(self, code, kind, body):
        self.send_response(code)
        self.send_header("Content-Type", kind)
        self.send_header("Content-Length", str(len(body)))
        self.end_headers()
        self.wfile.write(body)

    def handle_any(self):
        if self.path == "/":
            return self.reply(200, "text/html; charset=utf-8", (ROOT / "main/web/index.html").read_bytes())
        if not self.path.startswith("/api/"):
            return self.reply(404, "text/plain", b"")
        body = self.rfile.read(int(self.headers.get("Content-Length") or 0))
        out = subprocess.run([CLI, DATA, self.command, self.path], input=body, capture_output=True).stdout
        code, _, payload = out.partition(b"\n")
        self.reply(int(code or 500), "application/json", payload)

    do_GET = do_PUT = do_POST = handle_any

    def log_message(self, *args):
        pass


if __name__ == "__main__":
    DATA.mkdir(parents=True, exist_ok=True)
    port = int(sys.argv[1]) if len(sys.argv) > 1 else 8765
    ThreadingHTTPServer(("127.0.0.1", port), Handler).serve_forever()
