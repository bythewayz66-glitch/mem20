"""Package conftest: make `import mem20fabricz` resolve to the real package.

The estate root holds the outer project directory ``mem20fabricz/``,
which has an ``__init__.py`` shim that re-exports the inner package.
When pytest runs with the estate root on sys.path, Python matches that
outer directory as the real package and it shadows the inner one. The
estate root conftest fixes this globally, but it only loads when the
estate root is the pytest rootdir. This package declares its own
rootdir (see ``[tool.pytest.ini_options]`` in pyproject.toml), so apply
the same correction here: drop the estate root from sys.path and lead
with this project root.

One more trap: pytest imports this conftest as ``mem20fabricz.conftest``,
which first imports the parent ``mem20fabricz`` -- and because the outer
directory has an ``__init__.py``, pytest roots that dotted name at the
estate root, so the parent resolves to the OUTER shim, which then pulls
the inner tree in as ``mem20fabricz.mem20fabricz.*``. The sys.path fix
above makes a fresh import resolve to the real (inner) package, but only
if those stale entries are evicted first. The old purge handled only
namespace packages (``__file__`` is None); the outer shim has a real
``__file__``, so evict it -- and the subpackage tree it dragged in --
too. The real inner package (``__file__`` under ``mem20fabricz/``) is
never evicted.
"""

import os
import sys

_PROJECT_ROOT = os.path.dirname(os.path.abspath(__file__))
_ESTATE_ROOT = os.path.dirname(_PROJECT_ROOT)

sys.path[:] = [p for p in sys.path if p not in ("", ".", _ESTATE_ROOT)]

if _PROJECT_ROOT not in sys.path:
    sys.path.insert(0, _PROJECT_ROOT)

_OUTER_INIT = os.path.join(_PROJECT_ROOT, "__init__.py")

# 1. Evict the inner tree cached as a subpackage of the outer shim.
for _name in [n for n in sys.modules if n.startswith("mem20fabricz.mem20fabricz")]:
    if not _name.endswith(".conftest"):
        del sys.modules[_name]

# 2. If `mem20fabricz` itself is cached as the outer shim (or as a
#    namespace-package shadow of it), drop it and re-import so it resolves
#    to the real (inner) package via the fixed sys.path. The re-import must
#    happen here, inside the conftest: pytest finishes importing this
#    conftest as `mem20fabricz.conftest` by looking the parent up in
#    sys.modules, so the name must be bound to the real package by then.
_mod = sys.modules.get("mem20fabricz")
_file = getattr(_mod, "__file__", "") or ""
if _mod is not None and (_file == _OUTER_INIT or not _file):
    del sys.modules["mem20fabricz"]
    import mem20fabricz  # noqa: F401  (binds the real inner package)
