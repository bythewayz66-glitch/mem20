"""Root package shim for mem20ccorpz. Implementation in mem20ccorpz.mem20ccorpz."""
from __future__ import annotations
import os as _os
# ensure inner package dir is on path for submodule resolution (cli, domain, etc.)
_inner = _os.path.join(_os.path.dirname(__file__), "mem20ccorpz")
__path__ = [_inner] + list(__path__)  # type: ignore

# re-export common API from inner package
try:
    from mem20ccorpz.mem20ccorpz import *  # noqa: F401,F403
    from mem20ccorpz.mem20ccorpz import __all__ as _inner_all  # noqa: F401
    __all__ = list(_inner_all)
except Exception:
    __all__ = []
