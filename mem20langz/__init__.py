"""Root package shim for mem20langz. Implementation in mem20langz.mem20langz."""
from __future__ import annotations
import os as _os
# ensure inner package dir is on path for submodule resolution (cli, domain, etc.)
_inner = _os.path.join(_os.path.dirname(__file__), "mem20langz")
__path__ = [_inner] + list(__path__)  # type: ignore

# re-export common API from inner package
try:
    from mem20langz.mem20langz import *  # noqa: F401,F403
    from mem20langz.mem20langz import __all__ as _inner_all  # noqa: F401
    __all__ = list(_inner_all)
    # Alias inner submodules under the shim name so exception/class identity
    # holds: mem20langz.types must be the SAME module object as
    # mem20langz.mem20langz.types, or assertRaises(LangzError) misses.
    import importlib as _il
    import pkgutil as _pkgutil
    import sys as _sys
    for _m in _pkgutil.iter_modules([_inner]):
        if _m.name == "tests":
            continue
        try:
            _mod = _il.import_module(f"mem20langz.mem20langz.{_m.name}")
        except Exception:
            continue
        _sys.modules.setdefault(f"mem20langz.{_m.name}", _mod)
except Exception:
    __all__ = []
