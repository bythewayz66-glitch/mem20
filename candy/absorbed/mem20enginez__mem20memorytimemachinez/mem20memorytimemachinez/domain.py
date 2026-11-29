"""Memory time machine: snapshots, rewind, replay, diff, timeline over state dicts.

Small pure functions over state dicts. The ledger-backed temporal helpers
live in memory_engine.temporal (different signatures and semantics: they
diff ledger states between instants); only the engine-health check inside
snapshot() and the temporal_health() call inside timemachine_report()
delegate there.
"""
from __future__ import annotations

import argparse
import json
import sys
from pathlib import Path

# Install the absorbed-package finder (same bootstrap as mcp/server.py) so
# `import mem20memorytimemachinez` — and the absorbed peers used by
# estate_context() — resolve to their canonical absorbed locations even
# when the caller never called mem20_absorbed.ensure_import_paths().
# Under plain pytest the test module is reached through the dotted parent
# chain (candy.absorbed...mem20memorytimemachinez.domain) before the test
# file's own top-level import runs, so installing the finder here is what
# makes that top-level import resolve.
try:
    _repo = Path(__file__).resolve().parents[4]
    if str(_repo) not in sys.path:
        sys.path.insert(0, str(_repo))
    import mem20_absorbed

    mem20_absorbed.ensure_import_paths()
except Exception:
    pass

from memory_engine import EngineConfig, MemoryEngine
from toolchest.catalog import load_inventory
import mem20path

__all__ = [
    "snapshot",
    "rewind",
    "replay",
    "diff",
    "timeline",
    "checkpoint_series",
    "estate_context",
    "main",
    "timemachine_report",
    "probe",
]


def _engine_health(store_path) -> dict:
    """Health of a MemoryEngine built on store_path, per memory_engine.temporal.snapshot."""
    try:
        cfg = EngineConfig(store_path=Path(store_path).expanduser().resolve())
        eng = MemoryEngine(cfg)
        health = eng.index_health()
        return health if isinstance(health, dict) else {"ok": True, "raw": str(health)}
    except Exception as exc:
        return {"ok": False, "error": f"{type(exc).__name__}: {exc}"}


def snapshot(state, label="", store_path=None):
    """Snapshot a state dict, optionally with engine health for a store path."""
    snap = {"state": dict(state), "label": label}
    if store_path is not None:
        snap["engine_health"] = _engine_health(store_path)
    return snap


def rewind(snaps, index):
    """The state dict at index, or None when out of range."""
    if not isinstance(index, int) or isinstance(index, bool):
        return None
    if index < 0 or index >= len(snaps):
        return None
    snap = snaps[index]
    return snap["state"] if isinstance(snap, dict) else snap


def replay(snaps):
    """List of states, in order."""
    return [s["state"] if isinstance(s, dict) else s for s in snaps]


def diff(old, new):
    """Per-key {key: {"from": old_val, "to": new_val}} for changed keys.

    Added keys report {"from": None, "to": new_val}; removed keys report
    {"from": old_val, "to": None} (the symmetric choice).
    """
    out = {}
    for key in set(old) | set(new):
        if old.get(key) != new.get(key):
            out[key] = {"from": old.get(key), "to": new.get(key)}
    return out


def timeline(snaps):
    """List of {"label": ...} entries, in order."""
    return [{"label": s.get("label", "") if isinstance(s, dict) else ""} for s in snaps]


def checkpoint_series(initial_state, updates):
    """[initial, ...updates] as snapshots; states merge cumulatively."""
    current = dict(initial_state)
    snaps = [snapshot(current)]
    for update in updates:
        current = {**current, **dict(update)}
        snaps.append(snapshot(current))
    return snaps


def _toolchest_inventory_path():
    # Walk up from this file to the repo root (the first ancestor holding
    # toolchest/inventory.json). The absorbed-package layout puts this file
    # five levels below the root, so a fixed parents[2] would land in
    # candy/absorbed and miss the inventory file.
    for parent in Path(__file__).resolve().parents:
        candidate = parent / "toolchest" / "inventory.json"
        if candidate.exists():
            return candidate
    return Path(__file__).resolve().parents[4] / "toolchest" / "inventory.json"


def _ensure_absorbed_paths():
    # Same bootstrap as mcp/server.py: put the repo root on sys.path and
    # install the absorbed-package finder, so the absorbed peers below
    # resolve to their canonical locations even when the caller never did.
    try:
        import sys

        repo = Path(__file__).resolve().parents[4]
        if str(repo) not in sys.path:
            sys.path.insert(0, str(repo))
        import mem20_absorbed

        mem20_absorbed.ensure_import_paths()
    except Exception:
        pass


def estate_context(store_path=None):
    """Real cross-module integration context, standard estate shape."""
    _ensure_absorbed_paths()
    from mem20mixedinitiativefocusenginez.domain import focus_score
    from mem20webhooksupernetworkz.domain import DeliveryLedger

    scripts = mem20path.discover_scripts()
    inv = load_inventory(_toolchest_inventory_path())
    ledger = DeliveryLedger(max_entries=4)
    ledger.add("timemachine-probe")
    score = focus_score({"priority": 1, "distractions": 0})
    ctx = {
        "path_scripts": len(scripts) if isinstance(scripts, dict) else 0,
        "toolchest_total": int(inv.get("total", 0)) if isinstance(inv, dict) else 0,
        "dedup_probe_seen": "timemachine-probe" in ledger,
        "focus_probe": float(score),
    }
    if store_path is not None:
        _ = _engine_health(store_path)
        ctx["engine_status_checked"] = True
    return ctx


def _self_check():
    """Snapshot/rewind/replay/diff/timeline checks on sample states."""
    s0 = snapshot({"a": 1}, label="s0")
    s1 = snapshot({"a": 2, "b": 3}, label="s1")
    return {
        "snapshot": s0["state"] == {"a": 1} and s0["label"] == "s0",
        "rewind": rewind([s0, s1], 0) == {"a": 1} and rewind([s0, s1], 9) is None,
        "replay": replay([s0, s1]) == [{"a": 1}, {"a": 2, "b": 3}],
        "diff": diff({"a": 1}, {"a": 2, "b": 3})
        == {"a": {"from": 1, "to": 2}, "b": {"from": None, "to": 3}},
        "timeline": [t["label"] for t in timeline([s0, s1])] == ["s0", "s1"],
    }


def timemachine_report():
    """Real checks: pure-function self-check plus memory_engine temporal health."""
    from memory_engine.temporal import temporal_health

    checks = _self_check()
    health = temporal_health()
    ok = all(checks.values()) and bool(health.get("ok"))
    return {"ok": ok, "checks": checks, "temporal_health": health}


def probe():
    """Same self-check as timemachine_report()."""
    return timemachine_report()


def main(argv=None):
    """CLI: main(["snapshot", "--label", "t", "--state", '{"n":1}']) prints JSON, returns 0."""
    parser = argparse.ArgumentParser(prog="mem20memorytimemachinez")
    sub = parser.add_subparsers(dest="command", required=True)
    snap_parser = sub.add_parser("snapshot")
    snap_parser.add_argument("--label", default="")
    snap_parser.add_argument("--state", default="{}")
    snap_parser.add_argument("--store-path", default=None)
    args = parser.parse_args(argv)
    if args.command == "snapshot":
        state = json.loads(args.state)
        result = snapshot(state, label=args.label, store_path=args.store_path)
        print(json.dumps(result))
        return 0
    parser.error(f"unknown command: {args.command}")
    return 2
