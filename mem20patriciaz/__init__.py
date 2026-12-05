"""Outer package shim for mem20patriciaz.

The live MCP server runs with only the repo root on ``sys.path``, so this
outer project directory must be a real package that re-exports the
submodules of the inner ``mem20patriciaz.mem20patriciaz`` package. The
explicit imports bind the submodule names on this package, and the
``sys.modules`` aliases make the dotted imports the MCP tools use
(``from mem20patriciaz.repair import ...``) resolve to the same module
objects the inner package provides. Without this shim the outer directory
resolves as a namespace package and ``mem20patriciaz.gates`` /
``mem20patriciaz.registry`` / ``mem20patriciaz.repair`` do not exist,
which is exactly the live failure the MCP tools hit.
"""

from __future__ import annotations

import sys as _sys

from mem20patriciaz.mem20patriciaz import cli, gates, registry, repair

_sys.modules[__name__ + ".cli"] = cli
_sys.modules[__name__ + ".gates"] = gates
_sys.modules[__name__ + ".registry"] = registry
_sys.modules[__name__ + ".repair"] = repair

__all__ = ["cli", "gates", "registry", "repair"]
