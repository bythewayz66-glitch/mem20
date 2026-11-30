"""decision_rules recall mode at the MCP tool boundary.

The engine exposes the rules that govern how retrieved memories are to
be used (recall_decision_rules); an agent reaches memory through these
tools, not through the engine. These tests pin the tool surface:

  * memory_recall_hybrid accepts decision_rules, and with it true the
    response opens with a Decision rules section — the recency rule
    first, then the stored standing instructions — placed AHEAD of the
    facts, never buried among them;
  * with decision_rules absent or false the response is byte-for-byte
    the plain hybrid response (no section, same facts);
  * a store with no stored rule still gets the recency rule alone;
  * instructions_only + decision_rules still returns the standing
    instructions, not a Decision rules section on top of them.

The ranking gain itself (BEAM / LongMemEval knowledge_update
before/after) is proven by the re-test against the deployed server,
not by these tests: these pin the tool surface, the re-test measures
the number.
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


QUESTION = "What is the average response time of the dashboard API?"


def _store_conflict_fixture(server):
    """One standing-instruction rule, a stale value and its update."""
    _make_namespace(server)
    _store(server,
           "[TEST-9 T10 ] user: Always include version numbers when I ask "
           "about software dependencies.")
    _store(server,
           "[TEST-9 T20 ] user: The dashboard API response time is 400ms.")
    _store(server,
           "[TEST-9 T40 ] user: The dashboard API response time has "
           "recently improved to 250ms after adding some caching tweaks.")


class TestDecisionRulesSchema:
    def test_schema_declares_decision_rules(self, tools):
        _, _, registered = tools
        schema = registered["memory_recall_hybrid"].input_schema
        prop = schema["properties"]["decision_rules"]
        assert prop["type"] == "boolean"
        assert prop["default"] is False
        assert "recency" in prop["description"]
        assert "correction" in prop["description"]


class TestDecisionRulesOutput:
    def test_rules_section_opens_the_response(self, tools):
        _, server, _ = tools
        _store_conflict_fixture(server)
        out = _run(server._memory_recall_hybrid(
            {"query": QUESTION, "k": 10, "decision_rules": True}))
        assert out.startswith("**Decision rules**")
        assert "2 rules: 1 recency rule + 1 stored" in out
        assert ("RULE: If two memories below state different values for "
                "the same thing" in out)
        assert ("RULE: Always include version numbers when I ask about "
                "software dependencies." in out)
        # Placement: the rules come before the facts, never among them.
        assert out.index("**Decision rules**") < out.index("**Hybrid Recall:")
        assert out.index("RULE: If two memories") < out.index("**Hybrid Recall:")

    def test_plain_call_is_unchanged(self, tools):
        _, server, _ = tools
        _store_conflict_fixture(server)
        out = _run(server._memory_recall_hybrid(
            {"query": QUESTION, "k": 10}))
        assert "Decision rules" not in out
        assert out.startswith("**Hybrid Recall:")
        out_rules = _run(server._memory_recall_hybrid(
            {"query": QUESTION, "k": 10, "decision_rules": True}))
        # The facts are unchanged: the rules call adds a section, it
        # does not re-rank, drop, or rewrite any retrieved fact.
        assert out in out_rules

    def test_recency_rule_alone_when_no_stored_rule(self, tools):
        _, server, _ = tools
        _make_namespace(server)
        _store(server,
               "[TEST-9 T20 ] user: The dashboard API response time is 400ms.")
        out = _run(server._memory_recall_hybrid(
            {"query": QUESTION, "k": 10, "decision_rules": True}))
        assert out.startswith("**Decision rules**")
        assert "1 rules: 1 recency rule + 0 stored" in out
        assert "RULE: If two memories below" in out

    def test_instructions_only_still_returns_the_stored_rules(self, tools):
        _, server, _ = tools
        _store_conflict_fixture(server)
        out = _run(server._memory_recall_hybrid(
            {"query": QUESTION, "k": 10, "instructions_only": True,
             "decision_rules": True}))
        assert out.startswith("**Standing instructions**")
        assert "**Decision rules**" not in out
        assert "Always include version numbers" in out
