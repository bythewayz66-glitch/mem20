#!/usr/bin/env python3
"""Private premium origin for creative.mem20.com (jnet1 only).

Serves premium files from /opt/mem20cp-premium/files ONLY to requests carrying
the shared secret header the Cloudflare Worker sends. No secret, no file.
Binds localhost; reachable publicly only through the Cloudflare tunnel, and
even then only with the secret. Range requests supported for audio/video.
"""
import hmac, os, pathlib
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer
from urllib.parse import unquote, urlparse

ROOT = pathlib.Path(os.environ.get("PREMIUM_ROOT", "/opt/mem20cp-premium/files"))
SECRET = os.environ["PREMIUM_ORIGIN_SECRET"]
TYPES = {".pdf": "application/pdf", ".cbz": "application/vnd.comicbook+zip",
         ".mp3": "audio/mpeg", ".mp4": "video/mp4"}

class Handler(BaseHTTPRequestHandler):
    def log_message(self, *a):
        pass
    def _handle(self, head=False):
        if not hmac.compare_digest(self.headers.get("x-premium-origin-secret", ""), SECRET):
            self.send_response(403); self.end_headers(); self.wfile.write(b"forbidden\n"); return
        rel = unquote(urlparse(self.path).path).lstrip("/")
        target = (ROOT / rel).resolve()
        if ROOT.resolve() not in target.parents or target.suffix.lower() not in TYPES or not target.is_file():
            self.send_response(404); self.end_headers(); self.wfile.write(b"not found\n"); return
        size = target.stat().st_size
        start, end = 0, size - 1
        rng = self.headers.get("range", "")
        if rng.startswith("bytes="):
            try:
                a, _, b = rng[6:].partition("-")
                start = int(a) if a else max(0, size - int(b))
                end = int(b) if (a and b) else size - 1
                end = min(end, size - 1)
                if start > end: raise ValueError
            except ValueError:
                self.send_response(416); self.end_headers(); return
            self.send_response(206)
            self.send_header("content-range", f"bytes {start}-{end}/{size}")
        else:
            self.send_response(200)
        self.send_header("content-type", TYPES[target.suffix.lower()])
        self.send_header("content-length", str(end - start + 1))
        self.send_header("accept-ranges", "bytes")
        self.send_header("cache-control", "private, no-store")
        self.end_headers()
        if head: return
        with target.open("rb") as fh:
            fh.seek(start); remaining = end - start + 1
            while remaining > 0:
                chunk = fh.read(min(1024 * 256, remaining))
                if not chunk: break
                self.wfile.write(chunk); remaining -= len(chunk)
    def do_GET(self): self._handle()
    def do_HEAD(self): self._handle(head=True)

if __name__ == "__main__":
    ThreadingHTTPServer(("127.0.0.1", int(os.environ.get("PREMIUM_PORT", "8897"))), Handler).serve_forever()
