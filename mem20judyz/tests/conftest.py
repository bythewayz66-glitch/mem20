"""Package conftest: make ``import mem20judyz`` resolve to the real package.

The repository root holds the outer project directory ``mem20judyz/`` (no
``__init__.py``). When pytest puts that root on ``sys.path``, Python matches
the outer directory as a namespace package and the real package is never
found. Lead with this project root and drop the repository root so it
cannot contribute a namespace portion (same repair as the repo-root
conftest and ``mem20muse.dreamz/conftest.py``).
"""

import os
import sys

_PROJECT_ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
_ESTATE_ROOT = os.path.dirname(_PROJECT_ROOT)

sys.path[:] = [p for p in sys.path if p not in ("", ".", _ESTATE_ROOT)]

if _PROJECT_ROOT not in sys.path:
    sys.path.insert(0, _PROJECT_ROOT)

_mod = sys.modules.get("mem20judyz")
if (_mod is not None and getattr(_mod, "__file__", None) is None
        and getattr(_mod, "__path__", None) is not None):
    del sys.modules["mem20judyz"]
