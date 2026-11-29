"""Chronological recall mode at the MCP tool boundary.

The engine retrieves wider and returns oldest first; an agent reaches
memory through these tools, not through the engine. These tests pin the
tool surface:

  * memory_recall_hybrid accepts chronological, renders the facts oldest
    first with their turn labels visible, and reports the effective
    breadth in its header;
  * a plain call renders exactly as before — no turn labels, Hybrid
    Recall header;
  * a chronological call still requires a query.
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


def _store_turns(server, n=12):
    _make_namespace(server)
    for i in range(n):
        if i == 0:
            text = (f"[TEST-9 T{i} March-15-2024] quokka ledger alpha "
                    f"turn {i} about budget tracker.")
        else:
            text = (f"[TEST-9 T{i} ] quokka ledger alpha turn {i} "
                    f"about budget tracker.")
        _store(server, text)


class TestChronologicalSchema:
    def test_schema_declares_chronological(self, tools):
        _, _, registered = tools
        schema = registered["memory_recall_hybrid"].input_schema
        prop = schema["properties"]["chronological"]
        assert prop["type"] == "boolean"
        assert prop["default"] is False
        assert schema["properties"]["k"]["maximum"] == 50


class TestChronologicalOutput:
    def test_returns_turns_oldest_first_with_labels(self, tools):
        _, server, _ = tools
        _store_turns(server)
        out = _run(server._memory_recall_hybrid(
            {"query": "quokka ledger alpha budget tracker", "k": 10,
             "chronological": True}))
        assert "Chronological Recall" in out
        assert "oldest first" in out
        assert "40 retrieved" in out
        positions = [out.index(f"[T{i} March-15-2024]") if i == 0
                     else out.index(f"[T{i}]") for i in range(12)]
        assert positions == sorted(positions)
        assert "[T0 March-15-2024]" in out
        assert "[T5]" in out

    def test_dateless_turn_renders_without_a_date(self, tools):
        _, server, _ = tools
        _store_turns(server, n=3)
        out = _run(server._memory_recall_hybrid(
            {"query": "quokka ledger alpha budget tracker", "k": 5,
             "chronological": True}))
        assert "[T1]" in out
        assert "[T2]" in out
        assert "March-15-2024" in out  # only the dated turn carries one

    def test_plain_call_output_has_no_turn_labels(self, tools):
        _, server, _ = tools
        _store_turns(server)
        out = _run(server._memory_recall_hybrid(
            {"query": "quokka ledger alpha budget tracker", "k": 5}))
        assert out.startswith("**Hybrid Recall:")
        assert "[T0]" not in out
        assert "[T5]" not in out
        assert "Chronological Recall" not in out

    def test_chronological_call_still_requires_a_query(self, tools):
        _, server, _ = tools
        out = _run(server._memory_recall_hybrid(
            {"k": 10, "chronological": True}))
        assert "Error" in out
        assert "query is required" in out

    def test_prefixless_fact_renders_with_sequence_label(self, tools):
        _, server, _ = tools
        _make_namespace(server)
        _store(server, "quokka first bare fact about budget tracker.")
        _store(server, "quokka second bare fact about budget tracker.")
        out = _run(server._memory_recall_hybrid(
            {"query": "quokka budget tracker", "k": 5,
             "chronological": True}))
        assert "Chronological Recall" in out
        assert "[seq " in out
        first = out.index("first bare fact")
        second = out.index("second bare fact")
        assert first < second
