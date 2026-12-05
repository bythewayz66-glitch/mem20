"""mem20fabricz runtime: CLI + JSON/HTTP API + static cockpit (assimilated)."""
from __future__ import annotations
import argparse, json, mimetypes, sys
from http.server import BaseHTTPRequestHandler, HTTPServer
from pathlib import Path
from urllib.parse import urlparse
from . import __version__, MEMBERS
from .service import FabricService

WEB = Path(__file__).resolve().parent / "web"
SVC = FabricService()

def build_parser() -> argparse.ArgumentParser:
    p = argparse.ArgumentParser(prog="mem20fabricz", description="mem20 integration fabric runtime (assimilated).")
    p.add_argument("--version", action="store_true", help="Print the version and exit.")
    p.add_argument("--members", action="store_true", help="List member systems and exit.")
    sub = p.add_subparsers(dest="cmd")
    sub.add_parser("status", help="Member registry/import status")
    sub.add_parser("doctor", help="Member + peer health probe")
    d = sub.add_parser("dispatch", help="Plan/dispatch an integration intent")
    d.add_argument("--intent", default="integrate")
    d.add_argument("--payload", default="{}")
    s = sub.add_parser("serve", help="HTTP API + cockpit")
    s.add_argument("--host", default="127.0.0.1")
    s.add_argument("--port", type=int, default=8791)
    sub.add_parser("probe", help="Probe members and peers")
    pa = sub.add_parser("port-authority", help="James / Port Authority evidence collection (harvested from ChatGPT export block 47)")
    pa_sub = pa.add_subparsers(dest="pa_cmd")
    c = pa_sub.add_parser("collect", help="Collect the live socket census, audit it against the canonical port map, and record the evidence")
    c.add_argument("--evidence-root", default=None, help="Evidence dir root (default ~/.mem20/port-authority/evidence)")
    c.add_argument("--db", default=None, help="Evidence DB path (default ~/.mem20/port-authority/port-authority.sqlite3)")
    c.add_argument("--tcp-file", default=None, help="Replay captured `ss -H -ltnp` output instead of scanning live")
    c.add_argument("--udp-file", default=None, help="Replay captured `ss -H -lunp` output instead of scanning live")
    c.add_argument("--systemctl-file", default=None, help="Replay captured `systemctl show` output (== <service> sections) instead of querying systemd")
    c.add_argument("--host-scope", default="mem20-primary")
    a = pa_sub.add_parser("audit", help="Re-audit a prior evidence dir from its captured scan")
    a.add_argument("evidence_dir")
    v = pa_sub.add_parser("verify", help="Verify an evidence dir's artifact hashes and policy")
    v.add_argument("evidence_dir")
    pa_sub.add_parser("registry", help="Print the canonical port map and its policy hash")
    return p

def _out(obj):
    print(json.dumps(obj, indent=2, default=str)); return 0

def main(argv=None) -> int:
    args = build_parser().parse_args(argv)
    if args.version:
        print(f"mem20fabricz {__version__}")
        if not args.cmd and not args.members: return 0
    if args.members:
        for m in MEMBERS: print(m)
        if not args.cmd and not args.version: return 0
    if args.version or args.members: return 0
    cmd = args.cmd or "status"
    if cmd == "status": return _out(SVC.status())
    if cmd == "doctor": return _out(SVC.doctor())
    if cmd == "probe": return _out(SVC.probe(include_signals=True))
    if cmd == "dispatch":
        try: payload = json.loads(args.payload)
        except Exception: payload = {"raw": args.payload}
        return _out(SVC.dispatch(args.intent, payload))
    if cmd == "serve":
        serve(args.host, args.port); return 0
    if cmd == "port-authority":
        from . import port_authority as pa_mod
        pa_cmd = args.pa_cmd or "registry"
        if pa_cmd == "registry":
            return _out(pa_mod.registry_report())
        if pa_cmd == "collect":
            tcp = Path(args.tcp_file).read_text(encoding="utf-8") if args.tcp_file else None
            udp = Path(args.udp_file).read_text(encoding="utf-8") if args.udp_file else None
            units = None
            if args.systemctl_file:
                units = pa_mod.parse_systemctl_sections(Path(args.systemctl_file).read_text(encoding="utf-8"))
            result = pa_mod.collect(
                evidence_root=Path(args.evidence_root) if args.evidence_root else None,
                db_path=Path(args.db) if args.db else None,
                tcp_text=tcp,
                udp_text=udp,
                systemctl_text_by_unit=units,
                host_scope=args.host_scope,
            )
            print(json.dumps(result, indent=2, sort_keys=True, default=str))
            return int(result["exit_code"])
        if pa_cmd == "audit":
            result = pa_mod.audit_evidence(Path(args.evidence_dir))
            print(json.dumps(result, indent=2, sort_keys=True, default=str))
            return int(result["exit_code"])
        if pa_cmd == "verify":
            result = pa_mod.verify_evidence(Path(args.evidence_dir))
            print(json.dumps(result, indent=2, sort_keys=True, default=str))
            return 0 if result["ok"] else 2
        return _out({"error": f"unknown port-authority command: {pa_cmd}"})
    return _out(SVC.status())

def serve(host, port):
    svc = SVC
    class H(BaseHTTPRequestHandler):
        def _json(self, code, obj):
            b = json.dumps(obj, default=str).encode(); self.send_response(code)
            self.send_header('Content-Type','application/json'); self.send_header('Content-Length',str(len(b))); self.end_headers(); self.wfile.write(b)
        def _static(self, path):
            rel = 'index.html' if path in ('/','') else path.lstrip('/')
            f = (WEB/rel).resolve()
            try: f.relative_to(WEB.resolve())
            except Exception: return False
            if not f.is_file(): return False
            ct = mimetypes.guess_type(str(f))[0] or 'application/octet-stream'
            if ct.startswith('text/') or ct=='application/javascript': ct += '; charset=utf-8'
            b = f.read_bytes(); self.send_response(200); self.send_header('Content-Type',ct); self.send_header('Content-Length',str(len(b))); self.end_headers(); self.wfile.write(b); return True
        def do_GET(self):
            u = urlparse(self.path)
            if u.path in ('/','/index.html','/style.css','/app.js'): return None if self._static(u.path) else self._json(404,{'error':'missing'})
            if u.path == '/health': return self._json(200, {'ok': True, 'version': __version__, 'members': len(MEMBERS)})
            if u.path == '/status': return self._json(200, svc.status())
            if u.path == '/doctor': return self._json(200, svc.doctor())
            return self._json(404, {'error': 'not found'})
        def do_POST(self):
            u = urlparse(self.path); n = int(self.headers.get('Content-Length','0') or 0)
            try: body = json.loads(self.rfile.read(n) or b'{}')
            except Exception: body = {}
            if u.path == '/dispatch': return self._json(200, svc.dispatch(body.get('intent','integrate'), body.get('payload') or {}))
            return self._json(404, {'error': 'not found'})
        def log_message(self, *a): pass
    print(f"mem20fabricz serving on http://{host}:{port}")
    HTTPServer((host, port), H).serve_forever()

if __name__ == "__main__":
    raise SystemExit(main())
