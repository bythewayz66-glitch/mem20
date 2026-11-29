"""Package conftest: make `import mem20simz` resolve to the real package.

The estate root /opt/mem20 holds the outer project directory
``mem20simz/`` (no ``__init__.py``). When pytest runs with the estate
root on sys.path, Python matches that outer directory as a namespace
package and it shadows the real installed package. The estate root
conftest fixes this globally, but it only loads when the estate root
is the pytest rootdir. This package declares its own rootdir (see
``[tool.pytest.ini_options]`` in pyproject.toml), so apply the same
correction here: drop the estate root from sys.path and lead with this
project root.
"""

import os
import sys

_PROJECT_ROOT = os.path.dirname(os.path.abspath(__file__))
_ESTATE_ROOT = os.path.dirname(_PROJECT_ROOT)

sys.path[:] = [p for p in sys.path if p not in ("", ".", _ESTATE_ROOT)]

if _PROJECT_ROOT not in sys.path:
    sys.path.insert(0, _PROJECT_ROOT)

_mod = sys.modules.get("mem20simz")
if (_mod is not None and getattr(_mod, "__file__", None) is None
        and getattr(_mod, "__path__", None) is not None):
    del sys.modules["mem20simz"]

# Sibling projects mem20simz imports (estate_context probes mem20sitemapz
# and others) live at the estate root, several in src/ layout. The
# estate-root conftest puts each project's package parent on sys.path, but
# it only loads when the estate root is the pytest rootdir. Standalone runs
# use this package as rootdir, so mirror that step here: for each sibling
# project directory, add its package parent (src/<name> first, else
# <name>) so `from mem20sitemapz.policy import ...` resolves the same way
# it does from the repo root. The simz project root stays first.
_SKIP = {".git", ".venv", "venv", "node_modules", "__pycache__",
         "site-packages", "secrets", "backups", "data", "store", "build",
         "dist", "docs"}

for _name in sorted(os.listdir(_ESTATE_ROOT)):
    if _name in _SKIP or _name.startswith("."):
        continue
    _project = os.path.join(_ESTATE_ROOT, _name)
    if not os.path.isdir(_project):
        continue
    _mod_name = _name.replace("-", "_")
    for _candidate in (os.path.join(_project, "src", _mod_name),
                       os.path.join(_project, _mod_name)):
        if os.path.isfile(os.path.join(_candidate, "__init__.py")):
            _parent = os.path.dirname(_candidate)
            if _parent not in sys.path:
                sys.path.append(_parent)
            break
