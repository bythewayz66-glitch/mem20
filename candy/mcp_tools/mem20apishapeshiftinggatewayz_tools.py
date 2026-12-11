"""MCP tools for mem20apishapeshiftinggatewayz -- NOT IMPLEMENTED (quarantined, #471).

candy/ is quarantine for long-name mem20*z subsystems: the estate must
not import, discover, test, or register MCP tools from here
(candy/README.md). This module therefore registers nothing and refuses
explicitly instead of pretending to work. The the real gateway MCP tools already live in the estate at mcp/tools/shapeshift_tools.py; this quarantined module must not duplicate them.

Implementing real MCP tools for this package means doing it in its
estate host (or removing this file by product decision) -- tracked in
the follow-up issue filed from #471. Until then, any attempt to use
this module fails loudly; it never returns a fake success.
"""

from __future__ import annotations

__all__ = ["PACKAGE", "STATUS", "register_tools"]

PACKAGE = "mem20apishapeshiftinggatewayz"
STATUS = "not_implemented_quarantined"


def register_tools(*args, **kwargs):
    """Refuse: no MCP tools exist for this quarantined package."""
    raise NotImplementedError(
        f"{PACKAGE}: MCP tools are not implemented; the package is "
        "quarantined under candy/ and the estate must not register "
        "tools from candy/ (see candy/README.md, issue #471)."
    )
