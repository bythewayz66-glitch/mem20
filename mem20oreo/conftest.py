"""Package conftest: make `import mem20oreo` resolve to the real package.

The estate root holds the outer project directory ``mem20oreo/`` (no
``__init__.py``). When pytest runs with the estate root on sys.path,
Python matches that outer directory as a namespace package and it
shadows the real package (``mem20oreo/mem20oreo/``), so
``import mem20oreo.parser`` fails with "No module named
'mem20oreo.parser'" from a bare checkout. Mirrors
``mem20agentz/conftest.py``: drop the estate root from sys.path, lead
with this project root, purge any cached namespace entry, and pre-bind
the real package so pytest's per-module path insertion cannot shadow
it again during collection.
"""

import importlib
import os
import sys

_PROJECT_ROOT = os.path.dirname(os.path.abspath(__file__))
_ESTATE_ROOT = os.path.dirname(_PROJECT_ROOT)


def _pin_real_package() -> None:
    sys.path[:] = [p for p in sys.path if p not in ("", ".", _ESTATE_ROOT)]
    if _PROJECT_ROOT in sys.path:
        sys.path.remove(_PROJECT_ROOT)
    sys.path.insert(0, _PROJECT_ROOT)
    _mod = sys.modules.get("mem20oreo")
    if (_mod is not None and getattr(_mod, "__file__", None) is None
            and getattr(_mod, "__path__", None) is not None):
        del sys.modules["mem20oreo"]
    importlib.import_module("mem20oreo")


_pin_real_package()


def pytest_collectstart(collector):  # noqa: ARG001 - pytest hook signature
    """Re-pin before each module import: pytest re-inserts paths."""
    _pin_real_package()
