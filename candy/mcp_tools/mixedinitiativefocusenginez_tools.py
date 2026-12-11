"""MCP tools for mem20mixedinitiativefocusenginez -- NOT IMPLEMENTED (#471).

candy/ is quarantine for long-name mem20*z subsystems: the estate must
not import, discover, test, or register MCP tools from here
(candy/README.md). This module therefore registers no MCP tools and
refuses explicitly instead of pretending to work.

The plain helper functions below are real delegations to the domain at
candy/absorbed/mem20enginez__mem20mixedinitiativefocusenginez/
mem20mixedinitiativefocusenginez/domain.py, kept from the original
module. Because the package is quarantined (not on the estate path),
the import is lazy: if the domain is not importable, each helper
raises NotImplementedError with the reason -- never a fake success.
"""

from __future__ import annotations

__all__ = [
    "PACKAGE",
    "STATUS",
    "register_tools",
    "focus_engine_score",
    "focus_engine_suggest",
    "focus_engine_health",
]

PACKAGE = "mem20mixedinitiativefocusenginez"
STATUS = "not_implemented_quarantined"


def register_tools(*args, **kwargs):
    """Refuse: no MCP tools exist for this quarantined package."""
    raise NotImplementedError(
        f"{PACKAGE}: MCP tools are not implemented; the package is "
        "quarantined under candy/ and the estate must not register "
        "tools from candy/ (see candy/README.md, issue #471)."
    )


def _domain():
    try:
        from mem20mixedinitiativefocusenginez import domain
    except ImportError as exc:
        raise NotImplementedError(
            f"{PACKAGE}: domain is quarantined under candy/absorbed/ "
            "and is not importable from the estate path "
            f"(see candy/README.md, issue #471): {exc}"
        ) from exc
    return domain


def focus_engine_score(context: dict) -> float:
    return _domain().focus_score(context)


def focus_engine_suggest(context: dict, options: list) -> list:
    return _domain().suggest(context, options)


def focus_engine_health(context: dict) -> dict:
    return _domain().focus_health(context)
