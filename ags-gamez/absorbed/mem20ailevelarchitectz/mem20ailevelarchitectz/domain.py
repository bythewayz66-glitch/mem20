"""AI level architect: layout generation, difficulty curve, pacing."""

from __future__ import annotations

import math
import random
from pathlib import Path

from memory_engine import EngineConfig, MemoryEngine
from toolchest.catalog import load_inventory
import mem20path
from mem20webhooksupernetworkz.domain import DeliveryLedger
from mem20mixedinitiativefocusenginez.domain import focus_score


def generate_layout(width, height, rooms=5, seed=0):
    """Generate a simple room-based level layout."""
    rng = random.Random(seed)
    rooms_out = []
    for i in range(rooms):
        w = rng.randint(3, 8)
        h = rng.randint(3, 8)
        x = rng.randint(0, max(1, width - w))
        y = rng.randint(0, max(1, height - h))
        rooms_out.append({"id": f"room_{i}", "x": x, "y": y, "w": w, "h": h})
    return {"width": width, "height": height, "rooms": rooms_out}


def difficulty_curve(levels, base=1.0, growth=1.15):
    """Compute difficulty values across levels."""
    return [round(base * (growth ** i), 3) for i in range(levels)]


def place_enemies(layout, density=0.3, seed=0):
    """Place enemies in rooms based on density."""
    rng = random.Random(seed)
    placements = []
    for room in layout.get("rooms", []):
        area = room["w"] * room["h"]
        count = max(0, int(area * density))
        for _ in range(count):
            placements.append({
                "room": room["id"],
                "x": rng.randint(room["x"], room["x"] + room["w"] - 1),
                "y": rng.randint(room["y"], room["y"] + room["h"] - 1),
            })
    return placements


def pacing_profile(total_time, segments=4):
    """Split total time into pacing segments (intro, rise, climax, outro)."""
    weights = [0.15, 0.35, 0.35, 0.15]
    s = sum(weights)
    weights = [w / s for w in weights]
    times = [round(total_time * w, 2) for w in weights]
    labels = ["intro", "rise", "climax", "outro"]
    return [{"label": l, "duration": t} for l, t in zip(labels, times)]


def validate_level(layout):
    """Validate a level layout."""
    if not layout.get("rooms"):
        return {"valid": False, "reason": "no rooms"}
    if layout["width"] <= 0 or layout["height"] <= 0:
        return {"valid": False, "reason": "invalid dimensions"}
    return {"valid": True, "room_count": len(layout["rooms"])}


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
    ledger.add("aila-probe")
    score = focus_score({"priority": 1, "distractions": 0})
    ctx = {
        "path_scripts": len(scripts) if isinstance(scripts, dict) else 0,
        "toolchest_total": int(inv.get("total", 0)) if isinstance(inv, dict) else 0,
        "dedup_probe_seen": "aila-probe" in ledger,
        "focus_probe": float(score),
    }
    if store_path is not None:
        cfg = EngineConfig(store_path=Path(store_path).expanduser().resolve())
        eng = MemoryEngine(cfg)
        _ = eng.config
        ctx["engine_status_checked"] = True
    return ctx
