"""CLI and HTTP surface for mem20ccorpz (preserves legacy --members/--version)."""
from __future__ import annotations
import argparse, json, os, sqlite3, sys, threading, time
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer
from pathlib import Path
from urllib.parse import urlparse
from . import domain
def _pkg_meta():
    try:
        from . import MEMBERS, __version__
        return MEMBERS, __version__
    except Exception:
        return (), "0.1.0"
MEMBERS, __version__ = _pkg_meta()
_WEB_DIR = Path(__file__).resolve().parent / "web"
_CT = {".html": "text/html; charset=utf-8", ".js": "text/javascript; charset=utf-8", ".css": "text/css; charset=utf-8", ".json": "application/json"}
ENV = "MEM20_CCORPZ_STORE"; PORT = 8841; NAME = "mem20ccorpz"
def default_store_path():
    e = os.environ.get(ENV)
    return Path(e).expanduser() if e else Path.home() / ".mem20" / NAME / "state.sqlite3"
class EventStore:
    def __init__(self, path):
        self.path = str(path)
        Path(self.path).parent.mkdir(parents=True, exist_ok=True)
        self._lock = threading.RLock()
        with self._db() as db:
            db.execute("PRAGMA journal_mode=WAL")
            db.execute("CREATE TABLE IF NOT EXISTS events(seq INTEGER PRIMARY KEY AUTOINCREMENT,ts REAL,type TEXT,payload TEXT)")
    def _db(self):
        db = sqlite3.connect(self.path, timeout=10)
        db.row_factory = sqlite3.Row
        return db
    def append(self, typ, payload):
        with self._lock, self._db() as db:
            db.execute("INSERT INTO events(ts,type,payload) VALUES(?,?,?)", (time.time(), typ, json.dumps(payload, default=str)))
    def list(self, since=0, limit=100):
        with self._db() as db:
            rows = db.execute("SELECT * FROM events WHERE seq>? ORDER BY seq DESC LIMIT ?", (int(since), int(limit))).fetchall()
        return [{"seq": r["seq"], "ts": r["ts"], "type": r["type"], "payload": json.loads(r["payload"])} for r in rows]
class Service:
    def __init__(self, store_path=None):
        self.store = EventStore(store_path or default_store_path())
    def status(self, **kw):
        r = domain.corps_report()
        self.store.append("report", {"ok": r.get("ok")})
        return r
    def doctor(self):
        r = domain.probe()
        self.store.append("doctor", {"ok": r.get("ok")})
        return r
    def simulate(self):
        r = {"ok": bool(domain.corps_report().get("ok") and domain.probe().get("ok"))}
        self.store.append("simulate", r)
        return r
    def members(self):
        r = {"ok": True, "members": domain.list_members()}
        self.store.append("members", {"count": len(r["members"])})
        return r
    def lint(self, root=None):
        r = domain.lint_duplicates([root] if root else None)
        self.store.append("lint", {"ok": r.get("ok"), "checked": r.get("checked")})
        return r
    def surface(self, name=NAME):
        r = domain.surface_map(name)
        self.store.append("surface", {"name": name})
        return r
    def checklist(self, member):
        r = domain.absorb_checklist(member)
        self.store.append("checklist", {"member": member, "ok": r.get("ok")})
        return r
class Handler(BaseHTTPRequestHandler):
    server_version = NAME
    @property
    def service(self) -> Service:
        return self.server.service  # type: ignore
    def _send(self, st, body, ct):
        self.send_response(st)
        self.send_header("Content-Type", ct)
        self.send_header("Content-Length", str(len(body)))
        self.send_header("Access-Control-Allow-Origin", "*")
        self.end_headers()
        self.wfile.write(body)
    def _json(self, p, st=200):
        self._send(st, json.dumps(p, default=str).encode(), "application/json")
    def _body(self):
        n = int(self.headers.get("Content-Length", 0) or 0)
        p = json.loads(self.rfile.read(n).decode() or "{}") if n else {}
        if not isinstance(p, dict):
            raise ValueError("JSON body must be an object")
        return p
    def _static(self, route):
        rel = "index.html" if route in ("", "/") else route.lstrip("/")
        cand = (_WEB_DIR / rel).resolve()
        if _WEB_DIR.resolve() not in cand.parents and cand != _WEB_DIR.resolve():
            self._json({"ok": False}, 400)
            return
        if not cand.is_file():
            self._json({"ok": False}, 404)
            return
        self._send(200, cand.read_bytes(), _CT.get(cand.suffix, "application/octet-stream"))
    def do_OPTIONS(self):
        self._send(204, b"", "text/plain")  # noqa
    def do_GET(self):  # noqa
        route = urlparse(self.path).path
        try:
            if not route.startswith("/api/"):
                self._static(route)
                return
            if route == "/api/health":
                self._json({"ok": True})
            elif route == "/api/status":
                self._json(self.service.status())
            elif route == "/api/doctor":
                self._json(self.service.doctor())
            elif route == "/api/events":
                self._json({"ok": True, "events": self.service.store.list()})
            elif route == "/api/members":
                self._json(self.service.members())
            elif route == "/api/lint":
                self._json(self.service.lint())
            elif route == "/api/surface":
                from urllib.parse import parse_qs
                name = parse_qs(urlparse(self.path).query).get("name", [NAME])[0]
                self._json(self.service.surface(name))
            else:
                self._json({"ok": False}, 404)
        except Exception as e:
            self._json({"ok": False, "error": f"{type(e).__name__}: {e}"}, 500)
    def do_POST(self):  # noqa
        route = urlparse(self.path).path
        try:
            p = self._body()
            if route == "/api/status":
                self._json(self.service.status(**p))
            elif route == "/api/doctor":
                self._json(self.service.doctor())
            elif route == "/api/simulate":
                self._json(self.service.simulate())
            elif route == "/api/members":
                self._json(self.service.members())
            elif route == "/api/lint":
                self._json(self.service.lint(p.get("root")))
            elif route == "/api/surface":
                self._json(self.service.surface(p.get("name", NAME)))
            elif route == "/api/checklist":
                self._json(self.service.checklist(p.get("member", "")))
            else:
                self._json({"ok": False}, 404)
        except Exception as e:
            self._json({"ok": False, "error": f"{type(e).__name__}: {e}"}, 400)
    def log_message(self, *a):
        pass
def make_server(host="127.0.0.1", port=0, store_path=None):
    h = ThreadingHTTPServer((host, port), Handler)
    h.service = Service(store_path)  # type: ignore
    return h
def serve(host="127.0.0.1", port=PORT, store_path=None):
    h = make_server(host, port, store_path)
    print(f"http://{host}:{h.server_port}", flush=True)
    try:
        h.serve_forever()
    except KeyboardInterrupt:
        pass
    finally:
        h.server_close()
def main(argv=None):
    argv = list(argv) if argv is not None else sys.argv[1:]
    if argv and argv[0] in ("--version", "-V"):
        print(f"mem20ccorpz {__version__}")
        return 0
    if argv and argv[0] == "--members":
        for m in MEMBERS:
            print(m)
        return 0
    ap = argparse.ArgumentParser(prog=NAME)
    ap.add_argument("--store")
    ap.add_argument("--version", action="store_true")
    ap.add_argument("--members", action="store_true")
    sub = ap.add_subparsers(dest="cmd")
    s = sub.add_parser("serve")
    s.add_argument("--host", default="127.0.0.1")
    s.add_argument("--port", type=int, default=PORT)
    sub.add_parser("status")
    sub.add_parser("doctor")
    sub.add_parser("simulate")
    sub.add_parser("members")
    l = sub.add_parser("lint")
    l.add_argument("--root", default=None)
    sf = sub.add_parser("surface")
    sf.add_argument("name", nargs="?", default=NAME)
    ck = sub.add_parser("checklist")
    ck.add_argument("member")
    args = ap.parse_args(argv)
    if args.version:
        print(f"mem20ccorpz {__version__}")
        return 0
    if args.members:
        for m in MEMBERS:
            print(m)
        return 0
    svc = Service(args.store)
    if args.cmd == "serve":
        serve(args.host, args.port, args.store)
    elif args.cmd == "status":
        print(json.dumps(svc.status(), indent=2, default=str))
    elif args.cmd == "doctor":
        print(json.dumps(svc.doctor(), indent=2, default=str))
    elif args.cmd == "simulate":
        print(json.dumps(svc.simulate(), indent=2, default=str))
    elif args.cmd == "members":
        print(json.dumps(svc.members(), indent=2, default=str))
    elif args.cmd == "lint":
        print(json.dumps(svc.lint(args.root), indent=2, default=str))
    elif args.cmd == "surface":
        print(json.dumps(svc.surface(args.name), indent=2, default=str))
    elif args.cmd == "checklist":
        print(json.dumps(svc.checklist(args.member), indent=2, default=str))
    else:
        ap.print_help()
    return 0
if __name__ == "__main__":
    sys.exit(main())
