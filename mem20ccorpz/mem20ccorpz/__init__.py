"""mem20 Creative Corps master subsystem.

Wave 0: the Corps registry is empty on purpose. No member has been moved yet;
the registry, the duplicate lint, and the surface map are the Wave 0 scope.
Members arrive in later waves, one at a time, each through the done gate.
"""

from __future__ import annotations

__version__ = "0.1.0"


def _discover_members():
    try:
        from pathlib import Path as _P
        _mdir = _P(__file__).resolve().parent / "members"
        if _mdir.is_dir():
            return tuple(sorted(p.name for p in _mdir.iterdir() if p.is_dir() and p.name.startswith("mem20") and p.name.endswith("z")))
    except Exception:
        pass
    return ()


MEMBERS = _discover_members()
__all__ = ["__version__", "MEMBERS"]
