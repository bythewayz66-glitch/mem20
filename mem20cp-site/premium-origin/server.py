#!/usr/bin/env python3
"""Private premium origin for creative.mem20.com (jnet1 only).

Serves premium files from /opt/mem20cp-premium/files ONLY to requests carrying
the shared secret header the Cloudflare Worker sends. No secret, no file.
Binds localhost; reachable publicly only through the Cloudflare tunnel, and
even then only with the secret. Range requests supported for audio/video.
"""
import hmac, json, os, pathlib, re, time, urllib.request
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer
from urllib.parse import parse_qs, unquote, urlparse

ROOT = pathlib.Path(os.environ.get("PREMIUM_ROOT", "/opt/mem20cp-premium/files"))
SECRET = os.environ["PREMIUM_ORIGIN_SECRET"]
TYPES = {".pdf": "application/pdf", ".cbz": "application/vnd.comicbook+zip",
         ".mp3": "audio/mpeg", ".mp4": "video/mp4"}
COMIC_SLUGS = {"the-z-corps", "the-private-three", "gabes-night-out",
               "clauds-curser", "o-pen-code", "hermes",
               "muse-keeps-the-ledger", "dreamz", "kimi-and-grok",
               "the-zs", "longcat", "slot-23-the-white"}
_sub_cache = {}


def _stripe_key():
    """Stripe secret stays on jnet1: env var, else the shop env file."""
    key = os.environ.get("STRIPE_SECRET_KEY", "")
    if key:
        return key
    env_file = pathlib.Path(os.environ.get(
        "STRIPE_ENV_FILE", "/opt/mem20/secrets/.env"))
    try:
        for line in env_file.read_text().splitlines():
            if line.startswith("STRIPE_SECRET_KEY="):
                return line.split("=", 1)[1].strip().strip('"').strip("'")
    except OSError:
        pass
    return ""


def _stripe_get(path):
    key = _stripe_key()
    if not key:
        return None
    req = urllib.request.Request(
        "https://api.stripe.com/v1/" + path,
        headers={"Authorization": "Bearer " + key})
    try:
        with urllib.request.urlopen(req, timeout=15) as resp:
            return json.load(resp)
    except Exception:
        return None


def _period_end(sub):
    if sub.get("current_period_end"):
        return sub["current_period_end"]
    items = (sub.get("items") or {}).get("data") or []
    return items[0].get("current_period_end") if items else None


def subscription_state(sub_id):
    """(scope, period_end) if the Stripe subscription is live, else None.
    Cached 5 minutes; renewals/cancellations land within that window."""
    now = time.time()
    hit = _sub_cache.get(sub_id)
    if hit and hit[0] > now:
        return hit[1]
    state = None
    if re.fullmatch(r"sub_[A-Za-z0-9_]+", sub_id or ""):
        sub = _stripe_get("subscriptions/" + sub_id)
        if sub and sub.get("status") in ("active", "trialing"):
            scope = (sub.get("metadata") or {}).get("scope", "")
            if scope:
                state = (scope, _period_end(sub))
    _sub_cache[sub_id] = (now + 300, state)
    return state


def scope_allows_path(scope, rel):
    if scope == "comics:all":
        return rel.split("/")[0] in COMIC_SLUGS
    if scope.startswith("series:"):
        return rel.startswith(scope.split(":", 1)[1] + "/")
    return False

class Handler(BaseHTTPRequestHandler):
    def log_message(self, *a):
        pass
    def _json(self, code, obj):
        body = json.dumps(obj).encode()
        self.send_response(code)
        self.send_header("content-type", "application/json")
        self.send_header("content-length", str(len(body)))
        self.send_header("cache-control", "private, no-store")
        self.end_headers()
        self.wfile.write(body)

    def _verify_subscription(self, query):
        """Worker-only: verify a Stripe checkout session is a live
        subscription; return its scope/subscription/period-end."""
        session_id = (parse_qs(query).get("session_id") or [""])[0]
        if not re.fullmatch(r"cs_[A-Za-z0-9_]+", session_id):
            return self._json(400, {"error": "bad session"})
        sess = _stripe_get("checkout/sessions/" + session_id)
        if not sess or sess.get("mode") != "subscription" or not sess.get("subscription"):
            return self._json(403, {"error": "not a subscription session"})
        if sess.get("payment_status") not in ("paid", "no_payment_required"):
            return self._json(403, {"error": "not paid"})
        state = subscription_state(sess["subscription"])
        if not state:
            # Scope may live on the session if subscription metadata lagged.
            scope = (sess.get("metadata") or {}).get("scope", "")
            sub = _stripe_get("subscriptions/" + sess["subscription"])
            if scope and sub and sub.get("status") in ("active", "trialing"):
                state = (scope, _period_end(sub))
        if not state or not state[1]:
            return self._json(403, {"error": "subscription not active"})
        return self._json(200, {"scope": state[0],
                                "subscription": sess["subscription"],
                                "expires": state[1]})

    def _handle(self, head=False):
        if not hmac.compare_digest(self.headers.get("x-premium-origin-secret", ""), SECRET):
            self.send_response(403); self.end_headers(); self.wfile.write(b"forbidden\n"); return
        parsed = urlparse(self.path)
        if parsed.path == "/__verify-subscription":
            return self._verify_subscription(parsed.query)
        if parsed.path == "/__verify-subscription-id":
            # Worker-only: account entitlement renewal check by
            # subscription id (the account already proved ownership via
            # the checkout-session return). Live Stripe status decides.
            sub_id = (parse_qs(parsed.query).get("subscription") or [""])[0]
            state = subscription_state(sub_id)
            if not state or not state[1]:
                return self._json(403, {"error": "subscription not active"})
            return self._json(200, {"scope": state[0],
                                    "subscription": sub_id,
                                    "expires": state[1]})
        rel = unquote(parsed.path).lstrip("/")
        sub_id = self.headers.get("x-mcp-subscription", "")
        if sub_id:
            # Subscription unlock: re-verify live status + scope per serve.
            state = subscription_state(sub_id)
            if (not state or state[0] != self.headers.get("x-mcp-scope", "")
                    or not scope_allows_path(state[0], rel)):
                self.send_response(403); self.end_headers()
                self.wfile.write(b"subscription not active\n"); return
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
