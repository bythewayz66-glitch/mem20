"""Runtime tests: Service commands and the HTTP cockpit, served for real."""
import json
import threading
import urllib.request

from mem20ccorpz.runtime import Service, make_server


def test_service_status_members_lint(tmp_path):
    svc = Service(tmp_path / "state.sqlite3")
    status = svc.status()
    assert len(status["peers"]) == 6
    assert svc.members() == {"ok": True, "members": []}
    lint = svc.lint(str(tmp_path))
    assert lint["ok"] is True
    assert lint["checked"] == 0
    surface = svc.surface("mem20simz")
    assert surface["gateway_registered"] is True
    checklist = svc.checklist("mem20dynamicnarrativeenginez")
    assert checklist["items"]["code_present"] is True
    events = svc.store.list()
    assert {e["type"] for e in events} >= {
        "report", "members", "lint", "surface", "checklist",
    }


def test_http_health_and_status(tmp_path):
    server = make_server("127.0.0.1", 0, tmp_path / "state.sqlite3")
    thread = threading.Thread(target=server.serve_forever, daemon=True)
    thread.start()
    try:
        base = f"http://127.0.0.1:{server.server_address[1]}"
        with urllib.request.urlopen(base + "/api/health", timeout=10) as resp:
            assert json.loads(resp.read()) == {"ok": True}
        with urllib.request.urlopen(base + "/api/members", timeout=10) as resp:
            assert json.loads(resp.read())["members"] == []
        with urllib.request.urlopen(base + "/", timeout=10) as resp:
            assert b"Ccorpz" in resp.read()
    finally:
        server.shutdown()
        server.server_close()
        thread.join(timeout=10)
