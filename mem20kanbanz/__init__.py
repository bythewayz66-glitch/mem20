"""Root package for mem20kanbanz. Implementation in mem20kanbanz/ (inner).

The outer directory is the project root; the real package lives one level
down. Extend __path__ to the inner package and alias the inner name to this
module, so ``mem20kanbanz.door`` and ``mem20kanbanz.mem20kanbanz.door`` are
the *same* module object. Re-exporting through the inner name instead loaded
door.py twice under two names, giving two distinct DoorError classes: the
migrator raised one and callers catching the exported one never caught it.
"""
from __future__ import annotations

import os as _os
import sys as _sys

_inner = _os.path.join(_os.path.dirname(__file__), "mem20kanbanz")
__path__ = [_inner] + list(__path__)  # type: ignore

_sys.modules.setdefault("mem20kanbanz.mem20kanbanz", _sys.modules[__name__])

__version__ = "0.1.0"

from .door import DEFAULT_DOOR, Board, Card, CapacityFull, Column, Door, DoorError, NotFound  # noqa: E402
from .migrate import MigrationReport, inspect, migrate_file, read_foreign_boards, sha256  # noqa: E402

__all__ = [
    "__version__",
    "DEFAULT_DOOR",
    "Board",
    "Card",
    "CapacityFull",
    "Column",
    "Door",
    "DoorError",
    "NotFound",
    "MigrationReport",
    "inspect",
    "migrate_file",
    "read_foreign_boards",
    "sha256",
]
