"""Cross-subsystem wiring for mem20ccorpz (6 peers).

Peers are the creative hosts plus the dream engine as an invention source.
Each adapter calls a real function on the peer and reports ok:false with the
error on failure; no adapter ever raises.
"""
from __future__ import annotations
import os
import pathlib
import sys

__all__ = ["studio_host", "sim_host", "pipe_host", "lab_host",
           "engine_host", "dream_host", "probe"]

_REPO_ROOT = pathlib.Path(__file__).resolve().parents[2]


def _purge_inner_shadows():
    """Drop cached top-level mem20* modules that resolved to a hollow inner
    copy (``<estate>/<name>/<name>/__init__.py``) while the real outer
    package (``<estate>/<name>/__init__.py``) exists.

    A peer host's own bootstrap reorders sys.path and can put a project
    root first; the next ``import mem20pipez`` then resolves to the hollow
    inner package and the bad module stays cached in sys.modules, so a
    later import in this process keeps failing even after sys.path is
    fixed. Purging the cache entry makes the next import re-resolve
    through the corrected path. Only the shadow copy is dropped: a module
    that resolved to the outer package is left alone, and anything that
    already bound attributes from the shadow keeps its own reference.
    """
    for name, module in list(sys.modules.items()):
        if "." in name or not name.startswith("mem20"):
            continue
        f = getattr(module, "__file__", None)
        if not f:
            continue
        inner = str(_REPO_ROOT / name / name / "__init__.py")
        outer = str(_REPO_ROOT / name / "__init__.py")
        if os.path.isfile(outer) and os.path.abspath(f) == os.path.abspath(inner):
            del sys.modules[name]


def _ensure_absorbed_finder():
    """Install the estate absorbed-package finder so peer subsystems resolve.

    Peers live in candy/absorbed and are only importable through the finder
    (see _mem20_absorbed_finder.py at the repo root). Without this, every
    peer call that touches an absorbed package returns ok=False.
    """
    try:
        import _mem20_absorbed_finder  # noqa: F401
        return
    except Exception:
        pass
    try:
        import importlib.util
        for par in pathlib.Path(__file__).resolve().parents:
            candidate = par / "_mem20_absorbed_finder.py"
            if candidate.is_file():
                if str(par) not in sys.path:
                    sys.path.insert(0, str(par))
                try:
                    import _mem20_absorbed_finder  # noqa: F401
                except Exception:
                    spec = importlib.util.spec_from_file_location(
                        "_mem20_absorbed_finder", candidate)
                    if spec and spec.loader:
                        mod = importlib.util.module_from_spec(spec)
                        spec.loader.exec_module(mod)
                        sys.modules.setdefault("_mem20_absorbed_finder", mod)
                return
    except Exception:
        pass


def _bootstrap():
    _ensure_absorbed_finder()
    # The estate root goes FIRST. Project roots must not precede it: the
    # hosts this module imports (mem20labz, mem20pipez, mem20enginez,
    # mem20muse.dreamz) all have hollow inner packages that shadow the real outer
    # package whenever a project root comes first, so `import mem20labz`
    # would resolve to an inner package with no domain.py. With the estate
    # root first, the outer real/shim package wins. The old project-root
    # loop that every host copies is the defect, not the fix.
    r = str(_REPO_ROOT)
    if r in sys.path:
        sys.path.remove(r)
    sys.path.insert(0, r)
    for parent in (_REPO_ROOT / "mem20sitemapz" / "src",
                   _REPO_ROOT / "toolchest" / "src",
                   _REPO_ROOT / "mem20core"):
        if parent.is_dir() and str(parent) not in sys.path:
            sys.path.insert(1, str(parent))
    _purge_inner_shadows()


_bootstrap()


def _fail(subsystem: str, exc: Exception) -> dict:
    return {"ok": False, "subsystem": subsystem,
            "error": f"{type(exc).__name__}: {exc}"}


def studio_host() -> dict:
    _bootstrap()
    try:
        from mem20studioz.domain import studio_report
        r = studio_report()
        return {"ok": bool(r.get("ok")), "subsystem": "mem20studioz",
                "peers": len(r.get("peers", {}))}
    except Exception as exc:
        return _fail("mem20studioz", exc)


def sim_host() -> dict:
    _bootstrap()
    try:
        from mem20simz.domain import sim_report
        r = sim_report()
        return {"ok": bool(r.get("ok")), "subsystem": "mem20simz",
                "peers": len(r.get("peers", {}))}
    except Exception as exc:
        return _fail("mem20simz", exc)


def pipe_host() -> dict:
    _bootstrap()
    try:
        from mem20pipez.mem20pipez.ecosystem import probe as pipe_probe
        r = pipe_probe(include_member_ecosystems=False)
        return {"ok": bool(r.get("ok")), "subsystem": "mem20pipez",
                "count": r.get("count"), "core_count": r.get("core_count")}
    except Exception as exc:
        return _fail("mem20pipez", exc)


def lab_host() -> dict:
    _bootstrap()
    try:
        from mem20labz.domain import probe_all
        r = probe_all()
        return {"ok": bool(r.get("ok")), "subsystem": "mem20labz",
                "members": r.get("total"), "healthy": r.get("healthy")}
    except Exception as exc:
        return _fail("mem20labz", exc)


def engine_host() -> dict:
    _bootstrap()
    try:
        from mem20enginez.mem20enginez.domain import compatibility
        r = compatibility()
        return {"ok": bool(r.get("ok")), "subsystem": "mem20enginez",
                "members": r.get("members")}
    except Exception as exc:
        return _fail("mem20enginez", exc)


def dream_host() -> dict:
    _bootstrap()
    try:
        for _cand in (os.environ.get("MEM20MUSE_PATH"), "/opt/mem20muse",
                      os.path.expanduser("~/workspace/mem20muse")):
            if _cand and os.path.isdir(os.path.join(_cand, "mem20muse", "dreamz")):
                if _cand not in sys.path:
                    sys.path.insert(0, _cand)
                break
        from mem20muse.dreamz.estate import estate_report
        r = estate_report()
        installed = r.get("installed_count", 0)
        return {"ok": installed > 0, "subsystem": "mem20muse.dreamz",
                "installed": installed}
    except Exception as exc:
        return _fail("mem20muse.dreamz", exc)


def probe() -> dict:
    checks = {
        "studio_host": studio_host(),
        "sim_host": sim_host(),
        "pipe_host": pipe_host(),
        "lab_host": lab_host(),
        "engine_host": engine_host(),
        "dream_host": dream_host(),
    }
    return {"ok": all(v.get("ok") for v in checks.values()), "checks": checks}
