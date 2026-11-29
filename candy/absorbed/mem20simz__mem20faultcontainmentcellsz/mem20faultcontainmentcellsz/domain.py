"""Fault containment cells: circuit breaker + containment report.

The circuit breaker is fresh code, specified by tests/test_domain.py. The
report/probe checks delegate to the subsystem's own runtime.Engine: its
simulator() replays the failure scenarios and metrics_snapshot() reports
executions/errors/retries/failovers.
"""

from __future__ import annotations

import json
import tempfile
import threading
import time
from pathlib import Path

from memory_engine import EngineConfig, MemoryEngine
from toolchest.catalog import load_inventory
import mem20path

try:
    from mem20mixedinitiativefocusenginez.domain import focus_score
    from mem20webhooksupernetworkz.domain import DeliveryLedger
except ImportError:
    # Plain pytest runs without the absorbed-package finder installed, so
    # the sibling absorbed packages are not yet importable. Install the
    # repo's own finder (the same call mcp/server.py makes) and retry.
    import mem20_absorbed

    mem20_absorbed.ensure_import_paths()
    from mem20mixedinitiativefocusenginez.domain import focus_score
    from mem20webhooksupernetworkz.domain import DeliveryLedger

from .runtime import Engine

__all__ = [
    "CircuitOpen",
    "FaultContainmentCells",
    "containment_report",
    "probe",
    "estate_context",
]


class CircuitOpen(RuntimeError):
    """Raised when a call is refused because the circuit is open."""


class FaultContainmentCells:
    """Fail-fast circuit breaker around a dependency.

    Closed: calls pass through. After ``threshold`` consecutive failures the
    circuit opens and calls fail fast with :class:`CircuitOpen` without
    touching the dependency. Once ``cool_down`` seconds have passed, a probe
    call is allowed (half-open): success closes the circuit, failure opens
    it again. ``now`` is an explicit clock reading in seconds; when omitted
    the breaker tracks real elapsed time, so tests can drive time
    deterministically while live callers get wall-clock behaviour.
    """

    def __init__(self, threshold: int = 5, cool_down: float = 30.0):
        if threshold < 1:
            raise ValueError("threshold must be >= 1")
        self.threshold = int(threshold)
        self.cool_down = float(cool_down)
        self._failures = 0
        self._opened_at: float | None = None
        self._state = "closed"
        self._lock = threading.Lock()
        self._wall_base = time.monotonic()
        self._virtual_now = 0.0

    def _now(self, now: float | None = None) -> float:
        if now is not None:
            self._virtual_now = float(now) - (time.monotonic() - self._wall_base)
            return float(now)
        return self._virtual_now + (time.monotonic() - self._wall_base)

    @property
    def state(self) -> str:
        with self._lock:
            if self._state == "open" and self._opened_at is not None:
                if self._now() - self._opened_at >= self.cool_down:
                    self._state = "half-open"
            return self._state

    def call(self, fn, now: float | None = None, *args, **kwargs):
        t = self._now(now)
        if self.state == "open":
            raise CircuitOpen("circuit open; fail-fast")
        was_half_open = self._state == "half-open"
        try:
            result = fn(*args, **kwargs)
        except Exception:
            with self._lock:
                self._failures += 1
                if self._failures >= self.threshold or was_half_open:
                    self._state = "open"
                    self._opened_at = t
            raise
        with self._lock:
            self._failures = 0
            self._state = "closed"
            self._opened_at = None
        return result


def _engine_config() -> dict:
    path = Path(__file__).resolve().parents[1] / "CAPABILITY.json"
    return json.loads(path.read_text())


def _simulator_run() -> tuple[dict, dict]:
    """Run Engine.simulator() against a throwaway store.

    Returns (scenarios, metrics_snapshot). The store is discarded with the
    temp dir, so each run starts from a clean slate.
    """
    cfg = _engine_config()
    with tempfile.TemporaryDirectory(prefix="fault-containment-") as d:
        eng = Engine(cfg, db_path=Path(d) / "fault.sqlite3")
        scenarios = eng.simulator()
        metrics = eng.metrics_snapshot()
    return scenarios, metrics


def probe() -> dict:
    """Containment probe.

    There is no ecosystem.py peer module for this subsystem, so the six
    Engine.simulator() scenarios (success, malformed, disconnection,
    overload, provider-loss, restart-recovery) serve as the checks.
    """
    scenarios, _metrics = _simulator_run()
    return {
        "ok": all(s.get("ok") for s in scenarios.values()),
        "checks": scenarios,
    }


def containment_report() -> dict:
    """Containment report from real checks: simulator() scenarios, Engine
    metrics, and memory_engine containment health. The simulator()
    scenarios are the checks (see probe())."""
    from memory_engine.containment import containment_health

    scenarios, metrics = _simulator_run()
    health = containment_health()
    ok = all(s.get("ok") for s in scenarios.values()) and bool(health.get("ok"))
    return {
        "ok": ok,
        "subsystem": "mem20faultcontainmentcellsz",
        "health": health,
        "metrics": metrics,
        "checks": scenarios,
    }


def _toolchest_inventory_path() -> Path:
    for parent in Path(__file__).resolve().parents:
        p = parent / "toolchest" / "inventory.json"
        if p.exists():
            return p
    return Path(__file__).resolve().parents[4] / "toolchest" / "inventory.json"


def estate_context(store_path: str | Path | None = None) -> dict:
    scripts = mem20path.discover_scripts()
    inv = load_inventory(_toolchest_inventory_path())
    ledger = DeliveryLedger(max_entries=4)
    ledger.add("faultcontainmentcellsz-probe")
    score = focus_score({"priority": 1, "distractions": 0})
    ctx = {
        "path_scripts": len(scripts) if isinstance(scripts, dict) else 0,
        "toolchest_total": int(inv.get("total", 0)) if isinstance(inv, dict) else 0,
        "dedup_probe_seen": "faultcontainmentcellsz-probe" in ledger,
        "focus_probe": float(score),
    }
    if store_path is not None:
        cfg = EngineConfig(store_path=Path(store_path).expanduser().resolve())
        eng = MemoryEngine(cfg)
        _ = eng.config
        ctx["engine_status_checked"] = True
    return ctx
