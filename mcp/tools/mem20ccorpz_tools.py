"""mem20ccorpz MCP tools."""
from __future__ import annotations
import json, os, sys
from typing import Any, Dict
try:
    import mcp_types as mt
    MCP_SDK_AVAILABLE = True
except ImportError:
    MCP_SDK_AVAILABLE = False
    mt = None  # type: ignore
_REPO_ROOT = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))


def _load():
    p = os.path.join(_REPO_ROOT, "mem20ccorpz")
    if p not in sys.path:
        sys.path.insert(0, p)
    import mem20ccorpz.domain as domain  # type: ignore
    return domain


def _d(v):
    return json.dumps(v, indent=2, default=str)


class CcorpzToolsMixin:
    def register_ccorpz_tools(self):
        if not MCP_SDK_AVAILABLE:
            return
        self.tools["ccorpz_status"] = mt.Tool(
            name="ccorpz_status", title="Ccorpz Status",
            description="Report with 6 peer judgements.",
            inputSchema={"type": "object", "properties": {}})
        self.tools["ccorpz_members"] = mt.Tool(
            name="ccorpz_members", title="Ccorpz Members",
            description="Members currently homed in the Creative Corps.",
            inputSchema={"type": "object", "properties": {}})
        self.tools["ccorpz_lint"] = mt.Tool(
            name="ccorpz_lint", title="Ccorpz Duplicate Lint",
            description="Enforce the one-copy rule: fail when one implementation hash has two homes.",
            inputSchema={"type": "object", "properties": {}})

    async def _ccorpz_status(self, args: Dict[str, Any]) -> str:
        try:
            return _d(_load().corps_report())
        except Exception as e:
            return _d({"ok": False, "error": str(e)})

    async def _ccorpz_members(self, args: Dict[str, Any]) -> str:
        try:
            return _d({"ok": True, "members": _load().list_members()})
        except Exception as e:
            return _d({"ok": False, "error": str(e)})

    async def _ccorpz_lint(self, args: Dict[str, Any]) -> str:
        try:
            return _d(_load().lint_duplicates())
        except Exception as e:
            return _d({"ok": False, "error": str(e)})
