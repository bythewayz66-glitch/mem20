"""Machine-readable docs: features/usage/docs_index (Jesse, Dec 12, 2026).

Docs are for agents only. features.json is generated from the live op
surface with a drift guard; usage.json workflows execute against the
built engine — no untested instructions.
"""
import json
import subprocess
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent


def test_features_match_live_surface(kiln):
    data = json.loads((ROOT / "features.json").read_text(encoding="utf-8"))
    assert data["schema"] == "kilnz.features/1"
    assert data["op_count"] == len(data["ops"])
    names = {o["op"] for o in data["ops"]}
    assert len(names) == data["op_count"]
    for op in data["ops"]:
        assert op["dsl_verb"] == op["op"]
        assert op["documented_in_rpc_table"]
    assert data["ai_only_north_star"] == 1000


def test_machine_docs_no_drift():
    out = subprocess.run(
        [sys.executable, str(ROOT / "tools/gen_machine_docs.py"), "--check"],
        capture_output=True, text=True)
    assert out.returncode == 0, out.stdout + out.stderr


def test_usage_workflows_execute(binary):
    out = subprocess.run(
        [sys.executable, str(ROOT / "tools/verify_usage.py"), binary],
        capture_output=True, text=True, timeout=300)
    assert out.returncode == 0, out.stdout + out.stderr
    assert "0 failures" in out.stdout
