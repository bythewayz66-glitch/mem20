"""The standing-instruction fix at the MCP tool boundary.

The engine tags rules at ingest, but an agent reaches memory through these
tools, not through the engine. These tests pin the tool surface:

  * memory_shared_store reports when a stored fact was detected as a
    standing instruction, and its output is byte-identical to before for
    every non-instruction fact;
  * memory_recall_hybrid accepts instructions_only, needs no query for it,
    and renders each returned rule as a standing instruction a reader can
    apply — while a plain call still requires a query.
"""

from __future__ import annotations

import asyncio
import importlib
import importlib.util
import sys
from pathlib import Path

import pytest

MCP_ROOT = Path(__file__).resolve().parents[1]
ENGINE_ROOT = MCP_ROOT.parent / "memory_engine"

pytest.importorskip("mcp.server", reason="mcp SDK not installed")
pytest.importorskip("mcp_types", reason="mcp_types not installed")

RULE = "Always format all code snippets with syntax highlighting when I ask about implementation details."
RULE_2 = "Always include version numbers when I ask about software dependencies or libraries used."
ACK = "Got it! Just let me know what specific implementation details or code snippets you need help with, and I'll make sure to format them with syntax highlighting."
PLAIN = "The project deadline is March 15, 2024."


def _load_by_path(name: str, path: Path):
    spec = importlib.util.spec_from_file_location(name, path)
    if spec is None or spec.loader is None:  # pragma: no cover
        raise ImportError(f"cannot load {path}")
    module = importlib.util.module_from_spec(spec)
    sys.modules[name] = module
    spec.loader.exec_module(module)
    return module


class Recorder(dict):
    def __setitem__(self, key, value):
        super().__setitem__(key, value)


@pytest.fixture()
def tools(tmp_path, monkeypatch):
    """(memory_tools module, bound mixin server, registered tools dict)."""
    store = tmp_path / "store"
    store.mkdir()
    monkeypatch.setenv("MEM20_STORE_PATH", str(store))
    monkeypatch.syspath_prepend(str(ENGINE_ROOT))
    sys.modules.pop("memory", None)
    importlib.import_module("memory")  # engine, isolated by MEM20_STORE_PATH

    module = _load_by_path("memory_tools", MCP_ROOT / "memory_tools.py")

    registered = Recorder()

    class Server(module.MemoryToolsMixin):
        def __init__(self):
            self.tools = registered

    server = Server()
    server.register_memory_tools()
    yield module, server, registered
    sys.modules.pop("memory_tools", None)
    sys.modules.pop("memory", None)


def _run(coro):
    return asyncio.run(coro)


def _make_namespace(server, namespace="ns", actor="agent"):
    out = _run(server._memory_namespace_create(
        {"namespace": namespace, "owner": actor, "actor": actor}))
    assert "created" in out.lower() or "already" in out.lower(), out


def _store(server, content, namespace="ns"):
    return _run(server._memory_shared_store(
        {"namespace": namespace, "content": content, "actor": "agent",
         "epistemic_status": "user_stated"}))


class TestSharedStoreReportsDetection:
    def test_rule_store_reports_the_tag(self, tools):
        _, server, _ = tools
        _make_namespace(server)
        out = _store(server, RULE)
        assert "Stored in shared namespace: ns" in out
        assert "standing-instruction" in out
        assert "Detected as a standing instruction" in out

    def test_plain_fact_output_is_unchanged(self, tools):
        _, server, _ = tools
        _make_namespace(server)
        out = _store(server, PLAIN)
        assert out == ("✅ Stored in shared namespace: ns\nActor: agent\n"
                       "Tags: []\nEpistemic status: user_stated")
        assert "standing-instruction" not in out

    def test_acknowledgement_is_not_reported_as_a_rule(self, tools):
        _, server, _ = tools
        _make_namespace(server)
        out = _store(server, ACK)
        assert "standing-instruction" not in out
        assert "Detected as a standing instruction" not in out


class TestRecallHybridInstructionsOnly:
    def test_schema_declares_instructions_only(self, tools):
        _, _, registered = tools
        schema = registered["memory_recall_hybrid"].input_schema
        assert schema["properties"]["instructions_only"]["type"] == "boolean"
        assert schema["properties"]["instructions_only"]["default"] is False
        assert "query" not in schema["required"]

    def test_returns_rule_with_no_matching_query(self, tools):
        _, server, _ = tools
        _make_namespace(server)
        _store(server, RULE)
        _store(server, RULE_2)
        _store(server, PLAIN)
        _store(server, ACK)
        # Zero word overlap between this question and either rule.
        out = _run(server._memory_recall_hybrid(
            {"query": "How do I implement login?", "k": 10,
             "instructions_only": True}))
        assert "Standing instructions" in out
        assert "syntax highlighting" in out
        assert "version numbers" in out
        assert "March 15, 2024" not in out
        assert out.count("[STANDING INSTRUCTION]") == 2

    def test_needs_no_query_at_all(self, tools):
        _, server, _ = tools
        _make_namespace(server)
        _store(server, RULE)
        out = _run(server._memory_recall_hybrid(
            {"k": 10, "instructions_only": True}))
        assert "[STANDING INSTRUCTION]" in out
        assert "syntax highlighting" in out

    def test_empty_store_says_so_plainly(self, tools):
        _, server, _ = tools
        out = _run(server._memory_recall_hybrid(
            {"k": 10, "instructions_only": True}))
        assert "No standing instructions found" in out

    def test_plain_call_still_requires_a_query(self, tools):
        _, server, _ = tools
        out = _run(server._memory_recall_hybrid({}))
        assert "Error" in out
        assert "query is required" in out

    def test_normal_recall_marks_instructions_it_finds(self, tools):
        _, server, _ = tools
        _make_namespace(server)
        _store(server, RULE)
        out = _run(server._memory_recall_hybrid(
            {"query": "code snippets syntax highlighting implementation",
             "k": 5}))
        assert "syntax highlighting" in out
        assert "[STANDING INSTRUCTION]" in out
