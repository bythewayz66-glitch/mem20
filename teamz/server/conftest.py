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
if _mod is not None:
    _paths = [os.path.abspath(p) for p in getattr(_mod, "__path__", []) or []]
    if _SERVER_ROOT not in _paths:
        # Either a namespace portion from elsewhere, or a plain server.py
        # module (bridge/, mcp/, mem20labz/ each carry one and the estate
        # root conftest puts every project root on sys.path). Either way it
        # is not this package: in a whole-estate run it shadows
        # server.app and all six test files error at collection.
        del sys.modules["server"]
        for _name in [n for n in sys.modules if n.startswith("server.")]:
            del sys.modules[_name]


# Bind the real package now, while teamz/ leads sys.path. The estate root
# conftest re-inserts project parents at sys.path[0] on every collectstart;
# a parent carrying its own server.py would otherwise win the next
# `import server` even with teamz/server a regular package. A bound
# sys.modules entry makes the test modules' imports a cache hit.
import server as _server_pkg  # noqa: E402,F401

# Hermetic vs the host proxy environment. These tests use httpx
# MockTransport and loopback only; no real egress. A sandbox NO_PROXY
# carrying bracketed IPv6 entries ("[::1]") makes httpx raise
# InvalidURL: Invalid port ':1]' while merely constructing a client, and
# ambient HTTP(S)_PROXY would route mock traffic at a real proxy. Pin a
# loopback-only no_proxy and drop proxy vars for this suite.
for _var in ("HTTP_PROXY", "HTTPS_PROXY", "ALL_PROXY",
             "http_proxy", "https_proxy", "all_proxy"):
    os.environ.pop(_var, None)
os.environ["NO_PROXY"] = "localhost,127.0.0.1"
os.environ["no_proxy"] = "localhost,127.0.0.1"
