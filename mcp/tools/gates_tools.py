"""Fleetz governance-gate MCP tools — Judy attests, Patricia registers.

Inline merge Dec 17, 2026 (Jesse): Judy FSMER attestation and Patricia
Gate A/B + repair + sole-registry authority live natively in fleetz
(mem20muse: ``judy_attest``, ``patricia_gates``, ``patricia_repair``,
``patricia_registry``, ``gates_model``, CLI ``mem20muse.gates_cli``,
domain doc ``docs/gates.md`` in that repo). These MCP tools are the
mem20 server's window onto those fleetz gates — every call exercises
the same checks the fleetz CLI and tests do. Registry mutations go
through fleetz ``Registry`` only; no tool writes to ``roadmaps/``
directly. Tool names and handler names are unchanged from before the
merge (identity preserved); the old standalone subsystem directories
are gone, with no shims.

Tools:

- ``judy_attest``             — attest a roadmap candidate (fresh ID, never reused)
- ``judy_verify_attestation`` — verify an attestation against a live candidate
- ``judy_status``             — attestation store status
- ``mem20_patricia_status``       — live Patricia status (identity, roadmap,
  state, failures), recreated from the export's live-tool evidence
- ``patricia_gate_a``             — Gate A: 100% QA/accounting coverage
- ``patricia_gate_b``             — Gate B: planned-vs-implemented vs live evidence
- ``patricia_repair``             — repair-to-100% a candidate toward Gate A
- ``patricia_register``           — register a candidate (needs a Judy attestation)
- ``patricia_certify``            — certify a registered roadmap (Gate A + B)
- ``patricia_registry_verify``    — roadmaps/ vs Patricia's manifest
- ``patricia_revalidate_deployed``— Judy re-attestation + Patricia revalidation
  against the exact deployed checksum; failure reopens the stage

Fleetz resolution (first hit wins): ``$MEM20MUSE_HOME`` (a checkout or
deploy root containing the ``mem20muse`` package), an already-importable
``mem20muse``, a sibling ``../mem20muse`` checkout beside this repo, or
``/opt/mem20muse`` (the jnet1 deploy). The import is lazy and guarded:
a host without fleetz still gets the status tools reporting the
absence, rather than a server that fails to start.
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


def _fleetz_on_path() -> None:
    """Put the fleetz (mem20muse) checkout/deploy root on sys.path."""
    candidates = []
    home = os.environ.get("MEM20MUSE_HOME")
    if home:
        candidates.append(home)
    candidates.append(os.path.join(os.path.dirname(_REPO_ROOT), "mem20muse"))
    candidates.append("/opt/mem20muse")
    for cand in candidates:
        if os.path.isdir(os.path.join(cand, "mem20muse")):
            if cand not in sys.path:
                sys.path.insert(0, cand)
            return


def _judy_gate():
    """Import the fleetz Judy gate."""
    _fleetz_on_path()
    from mem20muse import judy_attest as attest
    from mem20muse.gates_model import find_estate_root
    return attest, find_estate_root


def _patricia_gate():
    """Import the fleetz Patricia gate."""
    _fleetz_on_path()
    from mem20muse import patricia_gates as gates
    from mem20muse import patricia_registry as registry
    from mem20muse.gates_model import find_estate_root
    from mem20muse.patricia_repair import repair_to_gate_a
    return gates, registry, repair_to_gate_a, find_estate_root


def _root(arguments: Dict[str, Any]):
    _, find_estate_root = _judy_gate()
    root = arguments.get("root")
    return find_estate_root(root) if root else find_estate_root()


def _registry(arguments: Dict[str, Any]):
    _, registry, _, _ = _patricia_gate()
    return registry.Registry(_root(arguments))


class JudyGatesToolsMixin:
    """Judy gate tools (fleetz-backed) for the mem20 MCP server."""

    def register_judy_gates_tools(self):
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
            attest, _ = _judy_gate()
            record = attest.attest_candidate(arguments["candidate"], _root(arguments))
        except Exception as exc:  # noqa: BLE001
            return json.dumps({"ok": False, "error": f"{type(exc).__name__}: {exc}"},
                              indent=2)
        return json.dumps({"ok": record.verdict == "pass",
                           "attestation": record.as_dict()}, indent=2)

    async def _judy_verify_attestation(self, arguments: Dict[str, Any]) -> str:
        try:
            attest, _ = _judy_gate()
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
            attest, _ = _judy_gate()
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


class PatriciaGatesToolsMixin:
    """Patricia gate tools (fleetz-backed) for the mem20 MCP server."""

    def register_patricia_gates_tools(self):
        if not MCP_SDK_AVAILABLE:  # pragma: no cover
            return
        self.tools["mem20_patricia_status"] = mt.Tool(
            name="mem20_patricia_status",
            title="Patricia Status",
            description=(
                "Live Patricia status: identity, roadmap (RCR-1.0), state, "
                "failures count, governed roadmaps, certifications — read "
                "from the real registry state."
            ),
            inputSchema={
                "type": "object",
                "properties": {
                    "root": {"type": "string",
                             "description": "Estate root (default: walk up to roadmaps/)"},
                },
            },
        )
        self.tools["patricia_gate_a"] = mt.Tool(
            name="patricia_gate_a",
            title="Patricia Gate A",
            description=(
                "Gate A: normalized, execution-ready roadmap at 100% "
                "QA/accounting coverage. Passes only at 100%."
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
        self.tools["patricia_gate_b"] = mt.Tool(
            name="patricia_gate_b",
            title="Patricia Gate B",
            description=(
                "Gate B: planned-vs-implemented reconciliation against live "
                "evidence — implemented files on disk, tracked and committed "
                "in git, listed tests run and passing, evidence present. "
                "Passing Gate A never substitutes for Gate B."
            ),
            inputSchema={
                "type": "object",
                "properties": {
                    "roadmap": {"type": "string",
                                "description": "Path to the roadmap JSON"},
                    "deployed_path": {"type": "string",
                                      "description": "Deployed artifact path, if any"},
                    "deployed_sha256": {"type": "string",
                                        "description": "Expected deployed checksum, if any"},
                    "root": {"type": "string",
                             "description": "Estate root (default: walk up to roadmaps/)"},
                },
                "required": ["roadmap"],
            },
        )
        self.tools["patricia_repair"] = mt.Tool(
            name="patricia_repair",
            title="Patricia Repair-to-100%",
            description=(
                "Repair a roadmap candidate toward Gate A, recording every "
                "change. Patricia never blocks execution; she repairs until "
                "the gates pass and records what she changed."
            ),
            inputSchema={
                "type": "object",
                "properties": {
                    "candidate": {"type": "string",
                                  "description": "Path to the roadmap candidate JSON"},
                    "out": {"type": "string",
                            "description": "Where to write the repaired candidate"},
                    "root": {"type": "string",
                             "description": "Estate root (default: walk up to roadmaps/)"},
                },
                "required": ["candidate", "out"],
            },
        )
        self.tools["patricia_register"] = mt.Tool(
            name="patricia_register",
            title="Register a Roadmap (Patricia Only)",
            description=(
                "Register a roadmap candidate into roadmaps/. Requires a "
                "Judy attestation bound to the exact candidate bytes and "
                "Gate A at 100%. The attestation is consumed by the mutation."
            ),
            inputSchema={
                "type": "object",
                "properties": {
                    "candidate": {"type": "string",
                                  "description": "Path to the candidate JSON"},
                    "attestation_id": {"type": "string",
                                       "description": "Judy attestation ID, e.g. JUDY-..."},
                    "builder": {"type": "string", "default": "unknown",
                                "description": "Who built the candidate"},
                    "root": {"type": "string",
                             "description": "Estate root (default: walk up to roadmaps/)"},
                },
                "required": ["candidate", "attestation_id"],
            },
        )
        self.tools["patricia_certify"] = mt.Tool(
            name="patricia_certify",
            title="Certify a Registered Roadmap",
            description=(
                "Certify a registered roadmap: Judy attestation + Gate A + "
                "Gate B, all re-run here. The record carries the Judy "
                "attestation ID and the Patricia certification ID."
            ),
            inputSchema={
                "type": "object",
                "properties": {
                    "roadmap": {"type": "string",
                                "description": "Registered roadmap name"},
                    "attestation_id": {"type": "string",
                                       "description": "Judy attestation ID, e.g. JUDY-..."},
                    "deployed_path": {"type": "string",
                                      "description": "Deployed artifact path, if any"},
                    "deployed_sha256": {"type": "string",
                                        "description": "Expected deployed checksum, if any"},
                    "root": {"type": "string",
                             "description": "Estate root (default: walk up to roadmaps/)"},
                },
                "required": ["roadmap", "attestation_id"],
            },
        )
        self.tools["patricia_registry_verify"] = mt.Tool(
            name="patricia_registry_verify",
            title="Verify Registry Integrity",
            description=(
                "Compare roadmaps/ against Patricia's manifest. Files that "
                "appeared or changed without Patricia are reported as "
                "unregistered or drifted."
            ),
            inputSchema={
                "type": "object",
                "properties": {
                    "root": {"type": "string",
                             "description": "Estate root (default: walk up to roadmaps/)"},
                },
            },
        )
        self.tools["patricia_revalidate_deployed"] = mt.Tool(
            name="patricia_revalidate_deployed",
            title="Revalidate a Deployment",
            description=(
                "Judy re-attestation + Patricia revalidation against the "
                "exact deployed checksum. If either fails, the stage reopens "
                "instead of staying falsely complete."
            ),
            inputSchema={
                "type": "object",
                "properties": {
                    "roadmap": {"type": "string",
                                "description": "Registered roadmap name"},
                    "deployed_path": {"type": "string",
                                      "description": "Deployed artifact path"},
                    "deployed_sha256": {"type": "string",
                                        "description": "Expected deployed checksum"},
                    "root": {"type": "string",
                             "description": "Estate root (default: walk up to roadmaps/)"},
                },
                "required": ["roadmap", "deployed_path", "deployed_sha256"],
            },
        )

    # ------------------------------------------------------------- handlers
    async def _mem20_patricia_status(self, arguments: Dict[str, Any]) -> str:
        try:
            result = _registry(arguments).status()
        except Exception as exc:  # noqa: BLE001
            return json.dumps({"ok": False, "available": False,
                               "error": f"{type(exc).__name__}: {exc}"}, indent=2)
        return json.dumps({"ok": result["ok"], **result}, indent=2)

    async def _patricia_gate_a(self, arguments: Dict[str, Any]) -> str:
        try:
            gates, _, _, _ = _patricia_gate()
            result = gates.gate_a(arguments["candidate"], _root(arguments))
        except Exception as exc:  # noqa: BLE001
            return json.dumps({"ok": False, "error": f"{type(exc).__name__}: {exc}"},
                              indent=2)
        return json.dumps({"ok": result.passed, **result.as_dict()}, indent=2)

    async def _patricia_gate_b(self, arguments: Dict[str, Any]) -> str:
        try:
            gates, _, _, _ = _patricia_gate()
            result = gates.gate_b(arguments["roadmap"], _root(arguments),
                                  deployed_path=arguments.get("deployed_path"),
                                  deployed_sha256=arguments.get("deployed_sha256"))
        except Exception as exc:  # noqa: BLE001
            return json.dumps({"ok": False, "error": f"{type(exc).__name__}: {exc}"},
                              indent=2)
        return json.dumps({"ok": result.passed, **result.as_dict()}, indent=2)

    async def _patricia_repair(self, arguments: Dict[str, Any]) -> str:
        try:
            _, _, repair_to_gate_a, _ = _patricia_gate()
            report = repair_to_gate_a(arguments["candidate"], _root(arguments),
                                      arguments["out"])
        except Exception as exc:  # noqa: BLE001
            return json.dumps({"ok": False, "error": f"{type(exc).__name__}: {exc}"},
                              indent=2)
        return json.dumps({"ok": report.passed, **report.as_dict()}, indent=2)

    async def _patricia_register(self, arguments: Dict[str, Any]) -> str:
        try:
            _, registry, _, _ = _patricia_gate()
            result = registry.Registry(_root(arguments)).register(
                arguments["candidate"], arguments["attestation_id"],
                builder=arguments.get("builder", "unknown"))
        except registry.RegistryError as exc:
            return json.dumps({"ok": False, "refused": str(exc)}, indent=2)
        except Exception as exc:  # noqa: BLE001
            return json.dumps({"ok": False, "error": f"{type(exc).__name__}: {exc}"},
                              indent=2)
        return json.dumps({"ok": True, **result}, indent=2)

    async def _patricia_certify(self, arguments: Dict[str, Any]) -> str:
        try:
            _, registry, _, _ = _patricia_gate()
            result = registry.Registry(_root(arguments)).certify(
                arguments["roadmap"], arguments["attestation_id"],
                deployed_path=arguments.get("deployed_path"),
                deployed_sha256=arguments.get("deployed_sha256"))
        except registry.RegistryError as exc:
            return json.dumps({"ok": False, "refused": str(exc)}, indent=2)
        except Exception as exc:  # noqa: BLE001
            return json.dumps({"ok": False, "error": f"{type(exc).__name__}: {exc}"},
                              indent=2)
        return json.dumps({"ok": True, **result}, indent=2)

    async def _patricia_registry_verify(self, arguments: Dict[str, Any]) -> str:
        try:
            result = _registry(arguments).verify_integrity()
        except Exception as exc:  # noqa: BLE001
            return json.dumps({"ok": False, "error": f"{type(exc).__name__}: {exc}"},
                              indent=2)
        return json.dumps({"ok": result["ok"], **result}, indent=2)

    async def _patricia_revalidate_deployed(self, arguments: Dict[str, Any]) -> str:
        try:
            _, registry, _, _ = _patricia_gate()
            result = registry.Registry(_root(arguments)).revalidate_deployed(
                arguments["roadmap"], arguments["deployed_path"],
                arguments["deployed_sha256"])
        except registry.RegistryError as exc:
            return json.dumps({"ok": False, "refused": str(exc)}, indent=2)
        except Exception as exc:  # noqa: BLE001
            return json.dumps({"ok": False, "error": f"{type(exc).__name__}: {exc}"},
                              indent=2)
        return json.dumps({"ok": result["ok"], **result}, indent=2)
