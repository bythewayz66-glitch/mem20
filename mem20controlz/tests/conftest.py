"""Make sibling monorepo packages importable (issues #33 / #34)."""
from __future__ import annotations

import sys
from pathlib import Path

_ROOT = Path(__file__).resolve().parents[2]
for rel in ("mem20ops", "mem20ops/src"):
    p = _ROOT / rel
    if p.is_dir():
        s = str(p if rel.endswith("src") else _ROOT / rel.split("/")[0])
        if s not in sys.path:
            sys.path.insert(0, s)
ops_src = _ROOT / "mem20ops" / "src"
if ops_src.is_dir() and str(ops_src) not in sys.path:
    sys.path.insert(0, str(ops_src))

# Dream engine is fleetz native (mem20muse.dreamz, merge item 6).
import os as _os
for _cand in (_os.environ.get("MEM20MUSE_PATH"), "/opt/mem20muse",
              _os.path.expanduser("~/workspace/mem20muse")):
    if _cand and (_os.path.isdir(_os.path.join(_cand, "mem20muse", "dreamz"))):
        if _cand not in sys.path:
            sys.path.insert(0, _cand)
        break
