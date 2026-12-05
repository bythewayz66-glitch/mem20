"""mem20 integration fabric runtime (assimilated)."""
from __future__ import annotations

__version__ = "0.1.0"

try:
    from .domain import MEMBERS
except Exception:
    MEMBERS = ()

# The James / Port Authority evidence collector is part of this package's
# public surface: importing it here (it needs only the standard library)
# means ``from mem20fabricz import port_authority`` works whichever way
# ``mem20fabricz`` itself resolves — the outer project shim (repo root on
# sys.path, as the MCP server runs) re-exports it via ``import *``, and the
# inner package (project root on sys.path, as the test harness runs) has it
# directly. One spelling, both layouts.
from . import port_authority, port_registry  # noqa: E402,F401

__all__ = ["__version__", "MEMBERS", "port_authority", "port_registry"]
