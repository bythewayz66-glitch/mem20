"""Package conftest: make ``import mem20corez`` resolve to the real package.

The real package lives at ``mem20corez/mem20corez/``; the outer project
directory also carries an ``__init__.py`` (shared-core version marker only),
so when pytest puts the repository root on ``sys.path`` the outer directory
wins and submodules such as ``mem20corez.mlp`` are reported missing even
though they exist in the inner package. The root conftest repairs this for
whole-repository runs, but it does not load when this package is the pytest
rootdir (it declares its own ``testpaths`` in ``pyproject.toml``).

Pytest imports this conftest as ``mem20corez.conftest``, which first imports
the parent -- the outer directory -- so evict that binding (and anything it
dragged in as ``mem20corez.mem20corez.*``), drop the repository root from
``sys.path``, lead with this project root, and re-import so the name binds
to the real inner package before pytest finishes loading this conftest.
"""

import os
import sys

_PROJECT_ROOT = os.path.dirname(os.path.abspath(__file__))
_ESTATE_ROOT = os.path.dirname(_PROJECT_ROOT)

sys.path[:] = [p for p in sys.path if p not in ("", ".", _ESTATE_ROOT)]

if _PROJECT_ROOT not in sys.path:
    sys.path.insert(0, _PROJECT_ROOT)

_OUTER_INIT = os.path.join(_PROJECT_ROOT, "__init__.py")

for _name in [n for n in sys.modules if n.startswith("mem20corez.mem20corez")]:
    if not _name.endswith(".conftest"):
        del sys.modules[_name]

_mod = sys.modules.get("mem20corez")
_file = getattr(_mod, "__file__", "") or ""
if _mod is not None and (_file == _OUTER_INIT or not _file):
    del sys.modules["mem20corez"]
    import mem20corez  # noqa: F401  (binds the real inner package)
