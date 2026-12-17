#!/usr/bin/env python3
"""Serve the mem20 product docs (docs.mem20.com) on jnet1.

Stdlib-only static server for the generated site/ next to this file:
one page per product sold on the shops, plus the index and sitemap.
No Node needed on the server.

Binds 0.0.0.0:8894 by default, like the other public frontends on
this server (teamz-ui, cueliez); the Cloudflare tunnel carries it to
docs.mem20.com. The site is public documentation with no secrets and
no write paths, so there is nothing here to keep loopback-only.

Env overrides: MEM20DOCS_DIR (default: site/ next to this file),
MEM20DOCS_HOST (default 0.0.0.0), MEM20DOCS_PORT (default 8894).
"""

import os
import sys
from http.server import SimpleHTTPRequestHandler, ThreadingHTTPServer
from urllib.parse import urlsplit

HERE = os.path.dirname(os.path.abspath(__file__))
SITE = os.environ.get("MEM20DOCS_DIR", os.path.join(HERE, "site"))
HOST = os.environ.get("MEM20DOCS_HOST", "0.0.0.0")
PORT = int(os.environ.get("MEM20DOCS_PORT", "8894"))


class Handler(SimpleHTTPRequestHandler):
    def __init__(self, *args, **kwargs):
        super().__init__(*args, directory=SITE, **kwargs)

    def send_response(self, code, message=None):
        super().send_response(code, message)
        # Docs pages must be revalidated on every load (a corrected
        # claim must reach the reader, not sit in a cache); the CSS is
        # versioned with the deploy, so a short cache is safe.
        if code != 200:
            return
        p = urlsplit(self.path).path
        if p == "/" or p.endswith("/") or p.endswith(".html"):
            self.send_header("Cache-Control", "no-cache")
        elif p.endswith(".css"):
            self.send_header("Cache-Control", "public, max-age=3600")

    def list_directory(self, path):
        # No directory listings on a docs server.
        self.send_error(404, "Not found")

    def log_message(self, fmt, *args):
        sys.stderr.write("%s - %s\n" % (self.address_string(), fmt % args))


if __name__ == "__main__":
    if not os.path.isfile(os.path.join(SITE, "index.html")):
        sys.stderr.write("docs site not found at %s\n" % SITE)
        sys.exit(1)
    ThreadingHTTPServer((HOST, PORT), Handler).serve_forever()
