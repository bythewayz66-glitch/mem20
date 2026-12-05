"""Outer package shim for mem20judyz.

The live MCP server runs with only the repo root on ``sys.path``, so this
outer project directory must be a real package that re-exports the
submodules of the inner ``mem20judyz.mem20judyz`` package. The explicit
imports bind the submodule names on this package, and the ``sys.modules``
aliases make the dotted imports the MCP tools use
(``from mem20judyz.model import ...``) resolve to the same module objects
the inner package provides. Without this shim the outer directory resolves
as a namespace package and ``mem20judyz.attest`` / ``mem20judyz.model``
do not exist, which is exactly the live failure the MCP tools hit.
"""

from __future__ import annotations

import sys as _sys

from mem20judyz.mem20judyz import attest, cli, model

_sys.modules[__name__ + ".attest"] = attest
_sys.modules[__name__ + ".cli"] = cli
_sys.modules[__name__ + ".model"] = model

__all__ = ["attest", "cli", "model"]
