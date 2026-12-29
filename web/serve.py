#!/usr/bin/env python3
"""Serve julie-46's browser preview (build/web, made by web/build.py).

    python3 web/serve.py            # http://localhost:8767
    python3 web/serve.py --port 9000

AudioWorklet needs a secure context: http://localhost counts, file:// does not.
Every response is no-store: the page, the worklet and app.wasm are built
together and a browser running yesterday's worklet.js against today's app.wasm
measures a program that does not exist.
"""
import argparse
import functools
import http.server
import pathlib
import socketserver
import sys

ROOT = pathlib.Path(__file__).resolve().parents[1]
HERE = ROOT / "build" / "web"
WASM = HERE / "emu" / "app.wasm"
MIME = {".html": "text/html; charset=utf-8", ".js": "text/javascript; charset=utf-8",
        ".wasm": "application/wasm", ".css": "text/css; charset=utf-8",
        ".json": "application/json; charset=utf-8", ".woff2": "font/woff2"}


class Handler(http.server.SimpleHTTPRequestHandler):
    def _root(self):
        if self.path in ("/", ""):           # the preview is emu/, the page's ../fonts and ../words
            self.send_response(302)
            self.send_header("Location", "/emu/")
            self.end_headers()
            return True
        return False

    def do_GET(self):
        if not self._root():
            super().do_GET()

    def do_HEAD(self):
        if not self._root():
            super().do_HEAD()

    def end_headers(self):
        self.send_header("Cache-Control", "no-store, no-cache, must-revalidate")
        self.send_header("Pragma", "no-cache")
        super().end_headers()

    def log_message(self, fmt, *args):
        sys.stderr.write("  %s\n" % (fmt % args))


Handler.guess_type = lambda self, p: MIME.get(pathlib.Path(p).suffix, http.server.SimpleHTTPRequestHandler.guess_type(self, p))


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--port", type=int, default=8767)
    a = ap.parse_args()
    if not WASM.exists():
        raise SystemExit(f"no {WASM}: run `just web` (or `python3 web/build.py`) first")
    socketserver.TCPServer.allow_reuse_address = True
    with socketserver.TCPServer(("127.0.0.1", a.port), functools.partial(Handler, directory=str(HERE))) as httpd:
        print(f"serve.py: http://localhost:{a.port}/  (julie-46 in the browser, from {HERE})")
        print("          ctrl-c to stop")
        try:
            httpd.serve_forever()
        except KeyboardInterrupt:
            pass


if __name__ == "__main__":
    main()
