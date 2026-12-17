"""MCP tools for the James / Port Authority evidence collector.

Thin by design: the socket census, the SHA-256 evidence chain, the
deny-by-default audit and the SQLite recording all live in
``mem20muse.fabricz.port_authority`` (harvested from ChatGPT
export block 47, Aug 7 2026). These tools are a door onto that code so an
agent can collect the live port census, re-audit captured evidence, verify
an evidence dir's integrity, or read the canonical port map without
shelling out.

``port_authority_collect`` runs the LIVE scan on the host the MCP server
runs on: it inventories real listening sockets, so on the mem20 host it
reports the real estate, and on any other host it honestly reports that
host's sockets (and BLOCKS on unclassified listeners, exactly as the
collector does from the CLI). It never claims the mem20 host is clean
when it scanned a different machine.
"""
import json
from pathlib import Path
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


class PortAuthorityToolsMixin:
    """MCP tools exposing the James / Port Authority evidence collector."""

    def register_port_authority_tools(self):
        self.tools["port_authority_collect"] = mt.Tool(
            name="port_authority_collect",
            title="Collect Port Authority Evidence",
            description=(
                "Run the James / Port Authority evidence collector on this host: "
                "scan all listening sockets live, classify every listener against "
                "the canonical port map, hash the evidence, and record the census "
                "in the evidence DB. Returns PASSED with the evidence dir and "
                "hashes, or BLOCKED (exit_code 2) with the unclassified listeners "
                "or missing required listeners — the database is never written on "
                "a BLOCKED run. Runs on the MCP server's host; on the mem20 host "
                "that is the live estate census."
            ),
            inputSchema={
                "type": "object",
                "properties": {
                    "evidence_root": {"type": "string", "description": "Evidence dir root (default ~/.mem20/port-authority/evidence)."},
                    "db": {"type": "string", "description": "Evidence DB path (default ~/.mem20/port-authority/port-authority.sqlite3)."},
                    "host_scope": {"type": "string", "description": "Host scope label recorded in the census."},
                },
                "required": [],
            },
        )
        self.tools["port_authority_audit"] = mt.Tool(
            name="port_authority_audit",
            title="Audit Port Authority Evidence",
            description=(
                "Re-audit a prior Port Authority evidence dir from its captured "
                "raw scan: re-run classification, re-check required listeners, "
                "and re-verify artifact hashes. Use before treating a collected "
                "census as evidence."
            ),
            inputSchema={
                "type": "object",
                "properties": {
                    "evidence_dir": {"type": "string", "description": "Path to a port-authority-<stamp> evidence dir."},
                },
                "required": ["evidence_dir"],
            },
        )
        self.tools["port_authority_verify"] = mt.Tool(
            name="port_authority_verify",
            title="Verify Port Authority Evidence Integrity",
            description=(
                "Integrity check of an evidence dir: re-hash every artifact and "
                "compare against the hashes recorded inside the artifacts. "
                "Reports tampered or missing artifacts; a mismatch means the "
                "evidence cannot be trusted as collected."
            ),
            inputSchema={
                "type": "object",
                "properties": {
                    "evidence_dir": {"type": "string", "description": "Path to a port-authority-<stamp> evidence dir."},
                },
                "required": ["evidence_dir"],
            },
        )
        self.tools["port_authority_registry"] = mt.Tool(
            name="port_authority_registry",
            title="Port Authority Canonical Port Map",
            description=(
                "Return the canonical port map Port Authority audits against: "
                "every registered (protocol, port) -> service, the required "
                "listeners that must be present, the runtime-managed process "
                "rules for ephemeral ports, and the allocation-policy SHA-256 "
                "the census receipts name."
            ),
            inputSchema={"type": "object", "properties": {}, "required": []},
        )

    # ------------------------------------------------------------- handlers
    def _port_authority(self):
        # Single-level import, the repo's established spelling for this
        # package (cf. ``from mem20muse.fabricz.domain import ...`` in the
        # absorbed ecosystem): in the server runtime ``mem20muse.fabricz``
        # resolves to the inner package, and ``port_authority`` is its
        # module. The double-level spelling only works where the repo root
        # outranks the project root on sys.path, which the server does not
        # guarantee.
        import os as _os, sys as _sys
        _muse = _os.environ.get("MEM20MUSE_ROOT", "/opt/mem20muse")
        if _muse not in _sys.path:
            _sys.path.insert(0, _muse)  # fabricz native in fleetz (item 12)
        from mem20muse.fabricz import port_authority

        return port_authority

    async def _port_authority_collect(self, args: Dict[str, Any]) -> str:
        port_authority = self._port_authority()
        result = port_authority.collect(
            evidence_root=Path(args["evidence_root"]) if args.get("evidence_root") else None,
            db_path=Path(args["db"]) if args.get("db") else None,
            host_scope=args.get("host_scope") or "mem20-primary",
        )
        return json.dumps(result, indent=2, sort_keys=True, default=str)

    async def _port_authority_audit(self, args: Dict[str, Any]) -> str:
        port_authority = self._port_authority()
        return json.dumps(
            port_authority.audit_evidence(Path(args["evidence_dir"])),
            indent=2,
            sort_keys=True,
            default=str,
        )

    async def _port_authority_verify(self, args: Dict[str, Any]) -> str:
        port_authority = self._port_authority()
        return json.dumps(
            port_authority.verify_evidence(Path(args["evidence_dir"])),
            indent=2,
            sort_keys=True,
            default=str,
        )

    async def _port_authority_registry(self, args: Dict[str, Any]) -> str:
        port_authority = self._port_authority()
        return json.dumps(
            port_authority.registry_report(), indent=2, sort_keys=True, default=str
        )
