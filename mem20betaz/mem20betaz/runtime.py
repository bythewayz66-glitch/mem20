"""CLI and HTTP surface for mem20betaz.

The service runs probes against live production, stores every finding in
a SQLite WAL database, and serves a JSON API plus a small web cockpit.
Probe runs are the only operations that touch the network; status, doctor,
and report only read local state and peer modules.
"""
from __future__ import annotations

import argparse
import json
import os
import sqlite3
import sys
import threading
import time
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer
from pathlib import Path
from typing import Any
from urllib.parse import urlparse

from . import domain
from .domain import ProbeContext, ProbeResult, UrllibTransport

try:
    from . import MEMBERS, __version__
except Exception:  # noqa: BLE001 - __init__ may not have loaded yet in odd layouts
    MEMBERS, __version__ = ("mem20betaz",), "0.1.0"

_WEB_DIR = Path(__file__).resolve().parent / "web"
_CT = {
    ".html": "text/html; charset=utf-8",
    ".js": "text/javascript; charset=utf-8",
    ".css": "text/css; charset=utf-8",
    ".json": "application/json",
}
ENV = "MEM20_BETAZ_STORE"
PORT = 8838
NAME = "mem20betaz"


def default_store_path() -> Path:
    env = os.environ.get(ENV)
    return Path(env).expanduser() if env else Path.home() / ".mem20" / NAME / "state.sqlite3"


class FindingsStore:
    """SQLite WAL store: one row per probe run, one row per finding."""

    def __init__(self, path: str | Path) -> None:
        self.path = str(path)
        Path(self.path).parent.mkdir(parents=True, exist_ok=True)
        self._lock = threading.RLock()
        with self._db() as db:
            db.execute("PRAGMA journal_mode=WAL")
            db.execute(
                "CREATE TABLE IF NOT EXISTS runs("
                "id INTEGER PRIMARY KEY AUTOINCREMENT, started_at REAL, finished_at REAL,"
                " target TEXT, total INTEGER, passed INTEGER, failed INTEGER,"
                " refused INTEGER, skipped INTEGER, errors INTEGER)"
            )
            db.execute(
                "CREATE TABLE IF NOT EXISTS findings("
                "id INTEGER PRIMARY KEY AUTOINCREMENT, run_id INTEGER, ts REAL,"
                " probe_id TEXT, surface TEXT, kind TEXT, status TEXT,"
                " expected TEXT, observed TEXT, evidence TEXT, duration_ms REAL)"
            )

    def _db(self) -> sqlite3.Connection:
        db = sqlite3.connect(self.path, timeout=10)
        db.row_factory = sqlite3.Row
        return db

    def record_run(self, target: str, results: list[ProbeResult]) -> int:
        counts = {"pass": 0, "fail": 0, "refused": 0, "skipped": 0, "error": 0}
        for result in results:
            counts[result.status] = counts.get(result.status, 0) + 1
        started = min((r.ts for r in results), default=time.time())
        with self._lock, self._db() as db:
            cursor = db.execute(
                "INSERT INTO runs(started_at, finished_at, target, total, passed, failed,"
                " refused, skipped, errors) VALUES(?,?,?,?,?,?,?,?,?)",
                (started, time.time(), target, len(results), counts["pass"], counts["fail"],
                 counts["refused"], counts["skipped"], counts["error"]),
            )
            run_id = cursor.lastrowid
            for result in results:
                db.execute(
                    "INSERT INTO findings(run_id, ts, probe_id, surface, kind, status,"
                    " expected, observed, evidence, duration_ms) VALUES(?,?,?,?,?,?,?,?,?,?)",
                    (run_id, result.ts, result.probe_id, result.surface, result.kind,
                     result.status, result.expected, result.observed,
                     json.dumps(result.evidence, default=str), result.duration_ms),
                )
        return int(run_id)

    def latest_run(self) -> dict | None:
        with self._db() as db:
            row = db.execute("SELECT * FROM runs ORDER BY id DESC LIMIT 1").fetchone()
        return dict(row) if row is not None else None

    def get_run(self, run_id: int) -> dict | None:
        with self._db() as db:
            row = db.execute("SELECT * FROM runs WHERE id=?", (run_id,)).fetchone()
        return dict(row) if row is not None else None

    def findings(self, run_id: int | None = None, limit: int = 100) -> list[dict]:
        with self._db() as db:
            if run_id is None:
                rows = db.execute(
                    "SELECT * FROM findings ORDER BY id DESC LIMIT ?", (int(limit),)
                ).fetchall()
            else:
                rows = db.execute(
                    "SELECT * FROM findings WHERE run_id=? ORDER BY id ASC LIMIT ?",
                    (run_id, int(limit)),
                ).fetchall()
        out = []
        for row in rows:
            item = dict(row)
            try:
                item["evidence"] = json.loads(item["evidence"] or "{}")
            except ValueError:
                item["evidence"] = {}
            out.append(item)
        return out

    def failing(self, limit: int = 50) -> list[dict]:
        with self._db() as db:
            rows = db.execute(
                "SELECT * FROM findings WHERE status IN ('fail','error') ORDER BY id DESC LIMIT ?",
                (int(limit),),
            ).fetchall()
        out = []
        for row in rows:
            item = dict(row)
            try:
                item["evidence"] = json.loads(item["evidence"] or "{}")
            except ValueError:
                item["evidence"] = {}
            out.append(item)
        return out

    def counts(self) -> dict[str, int]:
        with self._db() as db:
            runs = db.execute("SELECT COUNT(*) FROM runs").fetchone()[0]
            findings = db.execute("SELECT COUNT(*) FROM findings").fetchone()[0]
            failing = db.execute(
                "SELECT COUNT(*) FROM findings WHERE status IN ('fail','error')"
            ).fetchone()[0]
        return {"runs": runs, "findings": findings, "failing": failing}


class Service:
    def __init__(
        self,
        store_path: str | Path | None = None,
        transport: Any | None = None,
        accounts: Any | None = None,
        signer: Any | None = None,
        bases: dict[str, str] | None = None,
    ) -> None:
        self.store = FindingsStore(store_path or default_store_path())
        self._transport = transport
        self._accounts = accounts
        self._signer = signer
        self._bases = bases

    def _context(self) -> ProbeContext:
        transport = self._transport if self._transport is not None else UrllibTransport()
        accounts = self._accounts
        if accounts is None:
            try:
                from .domain import RealAccountBackend

                accounts = RealAccountBackend()
            except Exception:
                accounts = None
        signer = self._signer
        if signer is None:
            signer = domain.HmacSigner.from_env()
        bases = {name: info["base"] for name, info in domain.SURFACES.items()}
        if self._bases:
            bases.update(self._bases)
            # The accounts API lives on the shop service, so a shop base
            # override moves it too unless it was overridden on its own.
            if "shop" in self._bases and "accounts" not in self._bases:
                bases["accounts"] = bases["shop"]
        return ProbeContext(transport=transport, accounts=accounts, signer=signer, bases=bases)

    def status(self, **kw: Any) -> dict:
        from . import ecosystem

        peers = ecosystem.probe()
        counts = self.store.counts()
        latest = self.store.latest_run()
        return {
            "ok": peers.get("ok", False),
            "subsystem": NAME,
            "peers": peers.get("checks", {}),
            "stored": counts,
            "latest_run": latest,
            "probes": domain.beta_report()["probe_count"],
        }

    def doctor(self) -> dict:
        from . import ecosystem

        peers = ecosystem.probe()
        ctx = self._context()
        return {
            "ok": peers.get("ok", False),
            "peers": peers.get("checks", {}),
            "transport": type(ctx.transport).__name__,
            "accounts_available": ctx.accounts is not None,
            "signer_available": ctx.signer is not None,
            "bases": ctx.bases,
        }

    def probe(self, target: str = "all", **kw: Any) -> dict:
        ctx = self._context()
        if target in domain.PROBES:
            results = [domain.run_probe(target, ctx)]
        else:
            results = domain.run_surface(target, ctx)
        run_id = self.store.record_run(target, results)
        counts = {"pass": 0, "fail": 0, "refused": 0, "skipped": 0, "error": 0}
        for result in results:
            counts[result.status] = counts.get(result.status, 0) + 1
        return {
            "ok": counts["fail"] == 0 and counts["error"] == 0,
            "run_id": run_id,
            "target": target,
            "total": len(results),
            "counts": counts,
            "results": [r.as_dict() for r in results],
        }

    def report(self, run_id: int | None = None) -> dict:
        run = self.store.get_run(run_id) if run_id is not None else self.store.latest_run()
        if run is None:
            return {"ok": True, "run": None, "findings": [], "failing": []}
        findings = self.store.findings(run["id"])
        return {
            "ok": run["failed"] == 0 and run["errors"] == 0,
            "run": run,
            "findings": findings,
            "failing": [f for f in findings if f["status"] in ("fail", "error")],
        }


class Handler(BaseHTTPRequestHandler):
    server_version = NAME

    @property
    def service(self) -> Service:
        return self.server.service  # type: ignore[attr-defined]

    def _send(self, status: int, body: bytes, content_type: str) -> None:
        self.send_response(status)
        self.send_header("Content-Type", content_type)
        self.send_header("Content-Length", str(len(body)))
        self.send_header("Access-Control-Allow-Origin", "*")
        self.end_headers()
        self.wfile.write(body)

    def _json(self, payload: Any, status: int = 200) -> None:
        self._send(status, json.dumps(payload, default=str).encode(), "application/json")

    def _body(self) -> dict:
        length = int(self.headers.get("Content-Length", 0) or 0)
        parsed = json.loads(self.rfile.read(length).decode() or "{}") if length else {}
        if not isinstance(parsed, dict):
            raise ValueError("JSON body must be an object")
        return parsed

    def _static(self, route: str) -> None:
        rel = "index.html" if route in ("", "/") else route.lstrip("/")
        candidate = (_WEB_DIR / rel).resolve()
        if _WEB_DIR.resolve() not in candidate.parents and candidate != _WEB_DIR.resolve():
            self._json({"ok": False}, 400)
            return
        if not candidate.is_file():
            self._json({"ok": False}, 404)
            return
        self._send(200, candidate.read_bytes(), _CT.get(candidate.suffix, "application/octet-stream"))

    def do_OPTIONS(self) -> None:  # noqa: N802
        self._send(204, b"", "text/plain")

    def do_GET(self) -> None:  # noqa: N802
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
            elif route == "/api/report":
                self._json(self.service.report())
            elif route == "/api/findings":
                self._json({"ok": True, "findings": self.service.store.findings()})
            elif route == "/api/failing":
                self._json({"ok": True, "failing": self.service.store.failing()})
            else:
                self._json({"ok": False}, 404)
        except Exception as exc:  # noqa: BLE001 - HTTP handler must answer, not crash
            self._json({"ok": False, "error": f"{type(exc).__name__}: {exc}"}, 500)

    def do_POST(self) -> None:  # noqa: N802
        route = urlparse(self.path).path
        try:
            payload = self._body()
            if route == "/api/probe":
                self._json(self.service.probe(str(payload.get("target", "all"))))
            elif route == "/api/report":
                run_id = payload.get("run_id")
                self._json(self.service.report(int(run_id) if run_id is not None else None))
            elif route == "/api/status":
                self._json(self.service.status(**payload))
            elif route == "/api/doctor":
                self._json(self.service.doctor())
            else:
                self._json({"ok": False}, 404)
        except Exception as exc:  # noqa: BLE001 - HTTP handler must answer, not crash
            self._json({"ok": False, "error": f"{type(exc).__name__}: {exc}"}, 400)

    def log_message(self, *args: Any) -> None:
        pass  # noqa: D102 - keep the server quiet


def make_server(host: str = "127.0.0.1", port: int = 0, store_path: str | Path | None = None) -> ThreadingHTTPServer:
    server = ThreadingHTTPServer((host, port), Handler)
    server.service = Service(store_path)  # type: ignore[attr-defined]
    return server


def serve(host: str = "127.0.0.1", port: int = PORT, store_path: str | Path | None = None) -> None:
    server = make_server(host, port, store_path)
    print(f"http://{host}:{server.server_port}", flush=True)
    try:
        server.serve_forever()
    except KeyboardInterrupt:
        pass
    finally:
        server.server_close()


def _base_overrides(args: argparse.Namespace) -> dict[str, str]:
    overrides: dict[str, str] = {}
    for surface in ("shop", "store", "mcp", "control", "docs"):
        value = getattr(args, f"{surface}_base", None)
        if value:
            overrides[surface] = value
    return overrides


def main(argv: list[str] | None = None) -> int:
    argv = list(argv) if argv is not None else sys.argv[1:]
    if argv and argv[0] in ("--version", "-V"):
        print(f"mem20betaz {__version__}")
        return 0
    parser = argparse.ArgumentParser(prog=NAME)
    parser.add_argument("--store")
    parser.add_argument("--version", action="store_true")
    parser.add_argument("--shop-base")
    parser.add_argument("--store-base")
    parser.add_argument("--mcp-base")
    parser.add_argument("--control-base")
    parser.add_argument("--docs-base")
    sub = parser.add_subparsers(dest="cmd")
    serve_cmd = sub.add_parser("serve")
    serve_cmd.add_argument("--host", default="127.0.0.1")
    serve_cmd.add_argument("--port", type=int, default=PORT)
    probe_cmd = sub.add_parser("probe")
    probe_cmd.add_argument("target", nargs="?", default="all",
                           help="a probe id, a surface (shop/store/accounts/mcp/control/docs), or all")
    report_cmd = sub.add_parser("report")
    report_cmd.add_argument("--run-id", type=int, default=None)
    sub.add_parser("status")
    sub.add_parser("doctor")
    args = parser.parse_args(argv)
    if args.version:
        print(f"mem20betaz {__version__}")
        return 0
    service = Service(args.store, bases=_base_overrides(args))
    if args.cmd == "serve":
        serve(args.host, args.port, args.store)
    elif args.cmd == "status":
        print(json.dumps(service.status(), indent=2, default=str))
    elif args.cmd == "doctor":
        print(json.dumps(service.doctor(), indent=2, default=str))
    elif args.cmd == "probe":
        print(json.dumps(service.probe(args.target), indent=2, default=str))
    elif args.cmd == "report":
        print(json.dumps(service.report(args.run_id), indent=2, default=str))
    else:
        parser.print_help()
    return 0


if __name__ == "__main__":
    sys.exit(main())
