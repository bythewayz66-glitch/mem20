"""Package conftest: make ``import mem20patriciaz`` resolve to the real package.

Same namespace-shadow repair as ``mem20muse.dreamz/conftest.py``: lead with
this project root and drop the repository root so the outer project
directory cannot contribute a namespace portion. The sibling package
``mem20judyz`` (which Patricia imports) resolves via its own project
root, added here so the suite also runs standalone from this directory.
"""

import os
import sys

_PROJECT_ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
_ESTATE_ROOT = os.path.dirname(_PROJECT_ROOT)

sys.path[:] = [p for p in sys.path if p not in ("", ".", _ESTATE_ROOT)]

if _PROJECT_ROOT not in sys.path:
    sys.path.insert(0, _PROJECT_ROOT)

_JUDY_ROOT = os.path.join(_ESTATE_ROOT, "mem20judyz")
if os.path.isdir(_JUDY_ROOT) and _JUDY_ROOT not in sys.path:
    sys.path.insert(0, _JUDY_ROOT)

for _name in ("mem20patriciaz", "mem20judyz"):
    _mod = sys.modules.get(_name)
    if (_mod is not None and getattr(_mod, "__file__", None) is None
            and getattr(_mod, "__path__", None) is not None):
        del sys.modules[_name]
