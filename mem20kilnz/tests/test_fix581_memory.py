"""#581: engine memory must plateau over a long session.

Before the fix every mutating op pushed a full JSON DOM snapshot of
the scene onto an unlimited undo stack: RSS went 8 MB -> 744 MB
after 10 small loft solids, 3,058 MB after 20, OOM before 30.
Snapshots are now zlib-compressed CBOR with disk spill over a RAM
budget, so undo stays total (P16) while RSS grows only with the
live scene plus bounded snapshot bytes.
"""
from __future__ import annotations

import os


def _rss_mb(pid: int) -> float:
    with open(f"/proc/{pid}/status") as f:
        for line in f:
            if line.startswith("VmRSS"):
                return int(line.split()[1]) / 1024.0
    return -1.0


def _build_solid(kiln, i: int) -> None:
    for j, z in enumerate((0.0, 0.5, 1.0)):
        kiln.op({"op": "nurbs_circle", "name": f"S{i}C{j}",
                 "radius": 0.4, "center": [i * 1.5, 0, z]})
    kiln.op({"op": "loft", "name": f"Solid{i}",
             "profiles": [f"S{i}C0", f"S{i}C1", f"S{i}C2"], "nu": 18})
    kiln.op({"op": "select", "name": f"Solid{i}"})
    kiln.op({"op": "shade_smooth"})
    kiln.op({"op": "color", "color": [0.8, 0.3, 0.2]})
    kiln.op({"op": "uv_box"})


def test_rss_plateaus_over_long_session(kiln):
    if not os.path.exists("/proc/self/status"):
        return  # RSS sampling is Linux-only; CI runs Linux
    pid = kiln._proc.pid
    start = _rss_mb(pid)
    for i in range(30):
        _build_solid(kiln, i)
    after30 = _rss_mb(pid)
    # Pre-fix this point measured ~4.8 GB (25 solids) heading for
    # OOM. Post-fix the whole session must stay in the low hundreds
    # of MB: live scene + compressed snapshots.
    assert after30 < 600, f"RSS {after30:.0f} MB after 30 solids (start {start:.0f})"
    for i in range(30, 60):
        _build_solid(kiln, i)
    after60 = _rss_mb(pid)
    # Growth from 30 -> 60 solids is live-scene growth only, not
    # quadratic snapshot retention.
    assert after60 - after30 < 300, (
        f"RSS grew {after60 - after30:.0f} MB from 30 to 60 solids")
    assert after60 < 900, f"RSS {after60:.0f} MB after 60 solids"


def test_undo_total_across_long_session(kiln):
    for i in range(15):
        _build_solid(kiln, i)
    # 15 solids x 7 mutating ops (select may or may not push);
    # undo until the engine says nothing left, then redo back.
    undos = 0
    while True:
        try:
            kiln.op({"op": "undo"})
            undos += 1
        except Exception:
            break
        assert undos < 500
    assert undos >= 15 * 6
    redos = 0
    while True:
        try:
            kiln.op({"op": "redo"})
            redos += 1
        except Exception:
            break
        assert redos < 500
    assert redos == undos
