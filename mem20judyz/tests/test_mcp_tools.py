"""Tests for the mem20judyz MCP tools (mcp/tools/judyz_tools.py).

The mixin must register its tools on a server-like object and its handlers
must run the real attestation logic against real files.
"""

from __future__ import annotations

import asyncio
import importlib.util
import json
from pathlib import Path

import pytest

TOOLS_PATH = Path(__file__).resolve().parents[2] / "mcp" / "tools" / "judyz_tools.py"


def _load_tools():
    spec = importlib.util.spec_from_file_location("judyz_tools", TOOLS_PATH)
    module = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(module)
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
    module.JudyzToolsMixin.register_judyz_tools(server)
    assert {"judy_attest", "judy_verify_attestation",
            "judy_status"} <= set(server.tools)


def test_handlers_attest_and_verify(tmp_path):
    module = _load_tools()
    server = _FakeServer()
    module.JudyzToolsMixin.register_judyz_tools(server)
    root = tmp_path
    (root / "roadmaps").mkdir()
    candidate = _candidate(tmp_path / "cand.json")
    mixin = module.JudyzToolsMixin()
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
