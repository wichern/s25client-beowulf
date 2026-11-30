#!/usr/bin/env python3
"""Serve the progress dashboard, regenerated on demand (at most every MIN_AGE_S seconds).

    ./analysis/serve_dashboard.py [--host 0.0.0.0] [--port 8765]

Started by `jobs/jobs.py serve`. Every request for the page regenerates it if it is older than
MIN_AGE_S, so the page (which reloads itself every 15 s) is always current, also between jobs.
Standard library only.
"""
from __future__ import annotations

import argparse
import functools
import subprocess
import sys
import threading
import time
from http.server import SimpleHTTPRequestHandler, ThreadingHTTPServer
from pathlib import Path

BEOWULF_DIR = Path(__file__).resolve().parents[1]
PAGE_DIR = BEOWULF_DIR / ".tmp" / "progress"
MIN_AGE_S = 10
_lock = threading.Lock()


def regenerate_if_old() -> None:
    page = PAGE_DIR / "index.html"
    with _lock:
        if page.exists() and time.time() - page.stat().st_mtime < MIN_AGE_S:
            return
        subprocess.run([sys.executable, str(BEOWULF_DIR / "analysis" / "progress_dashboard.py")], cwd=BEOWULF_DIR,
                       stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL, check=False)


class Handler(SimpleHTTPRequestHandler):
    def do_GET(self):
        if self.path in ("/", "/index.html") or self.path.startswith("/?"):
            regenerate_if_old()
        super().do_GET()

    def end_headers(self):
        self.send_header("Cache-Control", "no-store")
        super().end_headers()

    def log_message(self, *_args):
        pass


def main() -> int:
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--host", default="127.0.0.1")
    ap.add_argument("--port", type=int, default=8765)
    args = ap.parse_args()
    PAGE_DIR.mkdir(parents=True, exist_ok=True)
    regenerate_if_old()
    server = ThreadingHTTPServer((args.host, args.port), functools.partial(Handler, directory=str(PAGE_DIR)))
    print(f"serving http://{args.host}:{args.port}/", flush=True)
    server.serve_forever()
    return 0


if __name__ == "__main__":
    sys.exit(main())
