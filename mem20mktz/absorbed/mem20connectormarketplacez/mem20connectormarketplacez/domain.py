"""Least-connections load balancing with health withdrawal.

Domain research: least-connections rather than round-robin, because it
self-corrects when a backend is slow. A slow backend accumulates in-flight
requests and stops receiving new ones. Health is explicit: a backend that
reports unhealthy must receive zero traffic, and saying so is a testable
property rather than a comment.
"""

from __future__ import annotations

import threading
import time
from pathlib import Path

from memory_engine import EngineConfig, MemoryEngine
from toolchest.catalog import load_inventory
import mem20path
from mem20webhooksupernetworkz.domain import DeliveryLedger
from mem20mixedinitiativefocusenginez.domain import focus_score


class ConnectorMarketplace:
    def __init__(self, backends=None):
        self._lock = threading.Lock()
        self._conns = {b: 0 for b in (backends or [])}
        self._healthy = {b: True for b in self._conns}
        self._sticky = {}

    def add(self, backend):
        with self._lock:
            self._conns.setdefault(backend, 0)
            self._healthy.setdefault(backend, True)

    def set_healthy(self, backend, healthy):
        with self._lock:
            self._healthy[backend] = bool(healthy)
            if not healthy:
                self._sticky.pop(backend, None)

    def pick(self, key=None):
        """Choose a backend. Returns None when nothing is healthy."""
        with self._lock:
            healthy = [b for b in self._conns if self._healthy.get(b, True)]
            if not healthy:
                return None
            if key is not None:
                prev = self._sticky.get(key)
                if prev is not None and self._healthy.get(prev, True):
                    b = prev
                else:
                    b = min(healthy, key=lambda x: (self._conns[x], x))
                    self._sticky[key] = b
            else:
                b = min(healthy, key=lambda x: (self._conns[x], x))
            self._conns[b] += 1
            return b

    def release(self, backend):
        with self._lock:
            if backend in self._conns and self._conns[backend] > 0:
                self._conns[backend] -= 1

    @property
    def in_flight(self):
        return dict(self._conns)


def _toolchest_inventory_path() -> Path:
    # Walk up to the ancestor that actually contains
    # toolchest/inventory.json; a fixed parents[2] lands inside the
    # absorbed tree, where no inventory exists.
    here = Path(__file__).resolve()
    for ancestor in here.parents:
        p = ancestor / "toolchest" / "inventory.json"
        if p.exists():
            return p
    return here.parents[2] / "toolchest" / "inventory.json"


def estate_context(store_path: str | Path | None = None) -> dict:
    scripts = mem20path.discover_scripts()
    inv = load_inventory(_toolchest_inventory_path())
    ledger = DeliveryLedger(max_entries=4)
    ledger.add("cnm-probe")
    score = focus_score({"priority": 1, "distractions": 0})
    ctx = {
        "path_scripts": len(scripts) if isinstance(scripts, dict) else 0,
        "toolchest_total": int(inv.get("total", 0)) if isinstance(inv, dict) else 0,
        "dedup_probe_seen": "cnm-probe" in ledger,
        "focus_probe": float(score),
    }
    if store_path is not None:
        cfg = EngineConfig(store_path=Path(store_path).expanduser().resolve())
        eng = MemoryEngine(cfg)
        _ = eng.config
        ctx["engine_status_checked"] = True
    return ctx
