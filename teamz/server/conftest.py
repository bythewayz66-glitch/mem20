"""Package conftest: make ``import server.app`` resolve in a bare clone.

The server package is ``teamz/server/`` (namespace package; the real code
is ``server.app``), so ``teamz/`` must be on ``sys.path`` for the tests'
``from server.app...`` imports to resolve. Nothing put it there: this
package declares its own pytest rootdir in ``pyproject.toml``, so the
estate root conftest never loads for these tests, and collection failed
with ``ModuleNotFoundError: No module named 'server'``. Lead with the
``teamz/`` directory and evict any ``server`` namespace portion cached
from somewhere else.
"""

import os
import sys

_SERVER_ROOT = os.path.dirname(os.path.abspath(__file__))
_TEAMZ_ROOT = os.path.dirname(_SERVER_ROOT)

if _TEAMZ_ROOT not in sys.path:
    sys.path.insert(0, _TEAMZ_ROOT)

_mod = sys.modules.get("server")
if _mod is not None and getattr(_mod, "__file__", None) is None:
    _paths = [os.path.abspath(p) for p in getattr(_mod, "__path__", []) or []]
    if _SERVER_ROOT not in _paths:
        del sys.modules["server"]
        for _name in [n for n in sys.modules if n.startswith("server.")]:
            del sys.modules[_name]
