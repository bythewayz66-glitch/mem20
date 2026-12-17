"""Tests for the fleetz governance-gate MCP tools (mcp/tools/gates_tools.py).

Inline merge Dec 17, 2026: Judy attestation + Patricia gates/registry
live natively in fleetz (mem20muse); these mixins are the mem20 MCP
server's window onto them. The mixins must register their 11 tools on
a server-like object and their handlers must run the real fleetz gate
logic against real files — including the recreated
``mem20_patricia_status`` tool. Tool names/handlers unchanged.

Fleetz resolution in the tools: $MEM20MUSE_HOME, importable mem20muse,
sibling ../mem20muse, /opt/mem20muse. If no fleetz gates are reachable
the handler tests skip with that reason stated, never fake-pass.
"""

from __future__ import annotations

import asyncio
import importlib.util
import json
from pathlib import Path

import pytest

TOOLS_PATH = Path(__file__).resolve().parents[1] / "tools" / "gates_tools.py"


def _load_tools():
    spec = importlib.util.spec_from_file_location("gates_tools", TOOLS_PATH)
    module = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(module)
    try:
        module._judy_gate()
        module._patricia_gate()
    except Exception as exc:  # fleetz not reachable from this checkout
        pytest.skip(f"fleetz gates not reachable: {type(exc).__name__}: {exc}")
    return module


class _FakeServer:
    def __init__(self):
        self.tools = {}


def _candidate(path: Path) -> Path:
    data = {"name": "mcp-test", "description": "MCP handler test.",
            "created": "2026-12-04T00:00:00+00:00",
            "phases": [{"name": "design", "status": "planned",
                        "provenance": "ai"}]}
    path.write_text(json.dumps(data), encoding="utf-8")
    return path


def test_mixin_registers_three_tools():
    module = _load_tools()
    server = _FakeServer()
    module.JudyGatesToolsMixin.register_judy_gates_tools(server)
    assert {"judy_attest", "judy_verify_attestation",
            "judy_status"} <= set(server.tools)


def test_handlers_attest_and_verify(tmp_path):
    module = _load_tools()
    server = _FakeServer()
    module.JudyGatesToolsMixin.register_judy_gates_tools(server)
    root = tmp_path
    (root / "roadmaps").mkdir()
    candidate = _candidate(tmp_path / "cand.json")
    mixin = module.JudyGatesToolsMixin()
    attested = json.loads(asyncio.run(
        mixin._judy_attest({"candidate": str(candidate), "root": str(root)})))
    assert attested["ok"]
    attestation_id = attested["attestation"]["id"]
    verified = json.loads(asyncio.run(mixin._judy_verify_attestation(
        {"attestation_id": attestation_id, "candidate": str(candidate),
         "root": str(root)})))
    assert verified["ok"]
    status = json.loads(asyncio.run(mixin._judy_status({"root": str(root)})))
    assert status["available"] and status["total"] == 1 and status["passed"] == 1
    assert status["attestor"] == "judy/fsmer"


EXPECTED_TOOLS = {
    "mem20_patricia_status", "patricia_gate_a", "patricia_gate_b",
    "patricia_repair", "patricia_register", "patricia_certify",
    "patricia_registry_verify", "patricia_revalidate_deployed",
}


def test_mixin_registers_eight_tools():
    module = _load_tools()
    server = _FakeServer()
    module.PatriciaGatesToolsMixin.register_patricia_gates_tools(server)
    assert EXPECTED_TOOLS <= set(server.tools)


def _patricia_candidate(path: Path, name="mcp-gov") -> Path:
    data = {"name": name, "description": "MCP handler test.",
            "created": "2026-12-04T00:00:00+00:00",
            "phases": [{"name": "design", "status": "planned",
                        "provenance": "ai"}]}
    path.write_text(json.dumps(data), encoding="utf-8")
    return path


def test_patricia_status_tool_matches_export_shape(tmp_path):
    module = _load_tools()
    (tmp_path / "roadmaps").mkdir()
    mixin = module.PatriciaGatesToolsMixin()
    status = json.loads(asyncio.run(
        mixin._mem20_patricia_status({"root": str(tmp_path)})))
    assert status["identity"] == "Patricia"
    assert status["roadmap"] == "RCR-1.0"
    assert status["state"] == "complete-governed-roadmap-operator"
    assert status["failures"] == 0


def test_handlers_gate_a_repair_register_certify(tmp_path):
    module = _load_tools()
    (tmp_path / "roadmaps").mkdir()
    (tmp_path / "roadmaps" / "README.md").write_text(
        "# Roadmaps Registry\n\n## Roadmap Index\n\n"
        "| Roadmap | File | Status | Phases | Docs |\n"
        "|---------|------|--------|--------|------|\n", encoding="utf-8")
    candidate = _patricia_candidate(tmp_path / "cand.json")
    root = str(tmp_path)
    pmixin = module.PatriciaGatesToolsMixin()
    jmix = module.JudyGatesToolsMixin()

    gate_a = json.loads(asyncio.run(
        pmixin._patricia_gate_a({"candidate": str(candidate), "root": root})))
    assert gate_a["ok"]

    attested = json.loads(asyncio.run(
        jmix._judy_attest({"candidate": str(candidate), "root": root})))
    attestation_id = attested["attestation"]["id"]

    registered = json.loads(asyncio.run(pmixin._patricia_register(
        {"candidate": str(candidate), "attestation_id": attestation_id,
         "builder": "mcp-test", "root": root})))
    assert registered["ok"], registered
    assert (tmp_path / "roadmaps" / "mcp-gov.json").is_file()

    verified = json.loads(asyncio.run(
        pmixin._patricia_registry_verify({"root": root})))
    assert verified["ok"], verified

    cert_attested = json.loads(asyncio.run(
        jmix._judy_attest({"candidate": str(tmp_path / "roadmaps" / "mcp-gov.json"),
                           "root": root})))
    certified = json.loads(asyncio.run(pmixin._patricia_certify(
        {"roadmap": "mcp-gov",
         "attestation_id": cert_attested["attestation"]["id"], "root": root})))
    assert certified["ok"], certified
    assert certified["certification_id"].startswith("PAT-")
    assert certified["record"]["judy_attestation_id"] == \
        cert_attested["attestation"]["id"]
