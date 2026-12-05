"""Tests for the mem20patriciaz MCP tools (mcp/tools/patriciaz_tools.py).

The mixin must register its tools on a server-like object and its handlers
must run the real gates/registry logic — including the recreated
``mem20_patricia_status`` tool.
"""

from __future__ import annotations

import asyncio
import importlib.util
import json
from pathlib import Path

import pytest

TOOLS_PATH = Path(__file__).resolve().parents[2] / "mcp" / "tools" / "patriciaz_tools.py"
JUDY_TOOLS_PATH = Path(__file__).resolve().parents[2] / "mcp" / "tools" / "judyz_tools.py"


def _load(path: Path, name: str):
    spec = importlib.util.spec_from_file_location(name, path)
    module = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(module)
    return module


class _FakeServer:
    def __init__(self):
        self.tools = {}


EXPECTED_TOOLS = {
    "mem20_patricia_status", "patricia_gate_a", "patricia_gate_b",
    "patricia_repair", "patricia_register", "patricia_certify",
    "patricia_registry_verify", "patricia_revalidate_deployed",
}


def test_mixin_registers_eight_tools():
    module = _load(TOOLS_PATH, "patriciaz_tools")
    server = _FakeServer()
    module.PatriciazToolsMixin.register_patriciaz_tools(server)
    assert EXPECTED_TOOLS <= set(server.tools)


def _candidate(path: Path, name="mcp-gov") -> Path:
    data = {"name": name, "description": "MCP handler test.",
            "created": "2026-12-04T00:00:00+00:00",
            "phases": [{"name": "design", "status": "planned",
                        "provenance": "ai"}]}
    path.write_text(json.dumps(data), encoding="utf-8")
    return path


def test_patricia_status_tool_matches_export_shape(tmp_path):
    module = _load(TOOLS_PATH, "patriciaz_tools")
    (tmp_path / "roadmaps").mkdir()
    mixin = module.PatriciazToolsMixin()
    status = json.loads(asyncio.run(
        mixin._mem20_patricia_status({"root": str(tmp_path)})))
    assert status["identity"] == "Patricia"
    assert status["roadmap"] == "RCR-1.0"
    assert status["state"] == "complete-governed-roadmap-operator"
    assert status["failures"] == 0


def test_handlers_gate_a_repair_register_certify(tmp_path):
    patricia = _load(TOOLS_PATH, "patriciaz_tools")
    judy = _load(JUDY_TOOLS_PATH, "judyz_tools")
    (tmp_path / "roadmaps").mkdir()
    (tmp_path / "roadmaps" / "README.md").write_text(
        "# Roadmaps Registry\n\n## Roadmap Index\n\n"
        "| Roadmap | File | Status | Phases | Docs |\n"
        "|---------|------|--------|--------|------|\n", encoding="utf-8")
    candidate = _candidate(tmp_path / "cand.json")
    root = str(tmp_path)
    pmixin = patricia.PatriciazToolsMixin()
    jmix = judy.JudyzToolsMixin()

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
