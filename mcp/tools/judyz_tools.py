"""mem20judyz MCP tools — Judy / FSMER attestation.

Exposes Judy's checksum-bound attestation to any MCP host. Every tool
routes through ``mem20judyz``, so a call from a client exercises the same
checks the CLI and the tests do.

Tools:

- ``judy_attest``             — attest a roadmap candidate (fresh ID, never reused)
- ``judy_verify_attestation`` — verify an attestation against a live candidate
- ``judy_status``             — attestation store status

The import is lazy and guarded: a host that has not installed the package
still gets ``judy_status`` reporting the absence, rather than a server that
fails to start.
"""
from __future__ import annotations

import json
import os
import sys
from typing import Any, Dict

try:
    from mcp.server import Server
    from mcp.server.lowlevel.server import ServerRequestContext
    import mcp_types as mt
    MCP_SDK_AVAILABLE = True
    MCP_SDK_IMPORT_ERROR = None
except ImportError as _mcp_sdk_exc:  # pragma: no cover - only without the SDK
    # Never sys.exit() at import time: pytest imports this module during
    # collection and a SystemExit aborts the whole session instead of
    # reporting one collection error. Full note in mcp/server.py.
    MCP_SDK_AVAILABLE = False
    MCP_SDK_IMPORT_ERROR = _mcp_sdk_exc

_REPO_ROOT = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
if _REPO_ROOT not in sys.path:
    sys.path.insert(0, _REPO_ROOT)


def _judyz():
    """Import mem20judyz, preferring the project directory."""
    project = os.path.join(_REPO_ROOT, "mem20judyz")
    if project not in sys.path:
        sys.path.insert(0, project)
    from mem20judyz import attest  # type: ignore[import-not-found]
    from mem20judyz.model import find_estate_root  # type: ignore[import-not-found]
    return attest, find_estate_root


def _root(arguments: Dict[str, Any]):
    _, find_estate_root = _judyz()
    root = arguments.get("root")
    return find_estate_root(root) if root else find_estate_root()


class JudyzToolsMixin:
    """mem20judyz tools for the mem20 MCP server."""

    def register_judyz_tools(self):
        if not MCP_SDK_AVAILABLE:  # pragma: no cover
            return
        self.tools["judy_attest"] = mt.Tool(
            name="judy_attest",
            title="Attest a Roadmap Candidate (Judy/FSMER)",
            description=(
                "Judy / FSMER attestation: audit a roadmap candidate against "
                "the governance rules and issue a checksum-bound attestation. "
                "The attestation is per-candidate and never reused."
            ),
            inputSchema={
                "type": "object",
                "properties": {
                    "candidate": {"type": "string",
                                  "description": "Path to the roadmap candidate JSON"},
                    "root": {"type": "string",
                             "description": "Estate root (default: walk up to roadmaps/)"},
                },
                "required": ["candidate"],
            },
        )
        self.tools["judy_verify_attestation"] = mt.Tool(
            name="judy_verify_attestation",
            title="Verify a Judy Attestation",
            description=(
                "Verify a Judy attestation against a live candidate: the "
                "candidate checksum must match the one the attestation was "
                "bound to, and the attestation verdict must be pass."
            ),
            inputSchema={
                "type": "object",
                "properties": {
                    "attestation_id": {"type": "string",
                                       "description": "Attestation ID, e.g. JUDY-..."},
                    "candidate": {"type": "string",
                                  "description": "Path to the candidate JSON"},
                    "root": {"type": "string",
                             "description": "Estate root (default: walk up to roadmaps/)"},
                },
                "required": ["attestation_id", "candidate"],
            },
        )
        self.tools["judy_status"] = mt.Tool(
            name="judy_status",
            title="Judy Attestation Store Status",
            description="Report the Judy / FSMER attestation store status.",
            inputSchema={
                "type": "object",
                "properties": {
                    "root": {"type": "string",
                             "description": "Estate root (default: walk up to roadmaps/)"},
                },
            },
        )

    # ------------------------------------------------------------- handlers
    async def _judy_attest(self, arguments: Dict[str, Any]) -> str:
        try:
            attest, _ = _judyz()
            record = attest.attest_candidate(arguments["candidate"], _root(arguments))
        except Exception as exc:  # noqa: BLE001
            return json.dumps({"ok": False, "error": f"{type(exc).__name__}: {exc}"},
                              indent=2)
        return json.dumps({"ok": record.verdict == "pass",
                           "attestation": record.as_dict()}, indent=2)

    async def _judy_verify_attestation(self, arguments: Dict[str, Any]) -> str:
        try:
            attest, _ = _judyz()
            root = _root(arguments)
            result = attest.verify_attestation(
                attest.attestation_store_dir(root),
                arguments["attestation_id"], arguments["candidate"])
        except Exception as exc:  # noqa: BLE001
            return json.dumps({"ok": False, "error": f"{type(exc).__name__}: {exc}"},
                              indent=2)
        return json.dumps({"ok": result.ok, **result.as_dict()}, indent=2)

    async def _judy_status(self, arguments: Dict[str, Any]) -> str:
        try:
            attest, _ = _judyz()
            root = _root(arguments)
            store = attest.attestation_store_dir(root)
            records = []
            if store.is_dir():
                for path in sorted(store.glob("JUDY-*.json")):
                    try:
                        records.append(attest.load_attestation(store, path.stem))
                    except (OSError, ValueError, KeyError):
                        continue
            passed = sum(1 for r in records if r.verdict == "pass")
        except Exception as exc:  # noqa: BLE001
            return json.dumps({"ok": False, "available": False,
                               "error": f"{type(exc).__name__}: {exc}"}, indent=2)
        return json.dumps({
            "ok": True, "available": True, "attestor": "judy/fsmer",
            "store": str(store), "total": len(records), "passed": passed,
            "attestations": [r.as_dict() for r in records],
        }, indent=2)
