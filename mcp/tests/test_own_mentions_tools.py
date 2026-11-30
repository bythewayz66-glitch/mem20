"""own_mentions recall mode at the MCP tool boundary.

The engine restricts the corpus to user-role facts and feeds the BM25
half the query's content words only; an agent reaches memory through
these tools, not through the engine. These tests pin the tool surface:

  * memory_recall_hybrid accepts own_mentions, renders the facts oldest
    first with their turn labels visible, and says "user turns only" in
    its header;
  * with own_mentions, assistant turns are absent from the rendering
    even when they share every query word, while user turns are present;
  * a plain chronological call still returns both roles, and a plain
    call renders exactly as before — no "user turns only" text;
  * an own_mentions call still requires a query.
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


def _store_role_turns(server, n_each=6):
    """12 turns in ledger order, alternating user / assistant, sharing
    one rare token set — so only the role filter can separate them."""
    _make_namespace(server)
    for i in range(n_each):
        _store(server, f"[TEST-9 T{2 * i} ] user: quokka ledger budget "
                       f"tracker turn {2 * i}.")
        _store(server, f"[TEST-9 T{2 * i + 1} ] assistant: quokka ledger "
                       f"budget tracker turn {2 * i + 1}.")


class TestOwnMentionsSchema:
    def test_schema_declares_own_mentions(self, tools):
        _, _, registered = tools
        schema = registered["memory_recall_hybrid"].input_schema
        prop = schema["properties"]["own_mentions"]
        assert prop["type"] == "boolean"
        assert prop["default"] is False
        assert "chronological" in prop["description"]


class TestOwnMentionsOutput:
    def test_chronological_own_mentions_returns_user_turns_only(self, tools):
        _, server, _ = tools
        _store_role_turns(server)
        out = _run(server._memory_recall_hybrid(
            {"query": "In what order did I bring up different aspects of "
                      "my personal budget tracker", "k": 10,
             "chronological": True, "own_mentions": True}))
        assert "Chronological Recall" in out
        assert "user turns only" in out
        assert "assistant: quokka" not in out
        assert "[T1]" not in out  # the first assistant turn's label
        assert "[T3]" not in out
        for i in range(0, 12, 2):
            assert f"[T{i}]" in out
            assert f"user: quokka ledger budget tracker turn {i}." in out
        positions = [out.index(f"[T{i}]") for i in range(0, 12, 2)]
        assert positions == sorted(positions)

    def test_plain_chronological_returns_both_roles(self, tools):
        _, server, _ = tools
        _store_role_turns(server)
        out = _run(server._memory_recall_hybrid(
            {"query": "quokka ledger budget tracker", "k": 10,
             "chronological": True}))
        assert "user turns only" not in out
        assert "assistant: quokka" in out
        assert "user: quokka" in out
        assert "[T1]" in out
        assert "[T11]" in out

    def test_own_mentions_without_chronological(self, tools):
        _, server, _ = tools
        _store_role_turns(server)
        out = _run(server._memory_recall_hybrid(
            {"query": "quokka ledger budget tracker", "k": 5,
             "own_mentions": True}))
        assert out.startswith("**Hybrid Recall:")
        assert "assistant: quokka" not in out
        assert "user: quokka" in out

    def test_plain_call_output_unchanged(self, tools):
        _, server, _ = tools
        _store_role_turns(server)
        out = _run(server._memory_recall_hybrid(
            {"query": "quokka ledger budget tracker", "k": 5}))
        assert out.startswith("**Hybrid Recall:")
        assert "user turns only" not in out
        assert "assistant: quokka" in out

    def test_own_mentions_call_still_requires_a_query(self, tools):
        _, server, _ = tools
        out = _run(server._memory_recall_hybrid(
            {"k": 10, "chronological": True, "own_mentions": True}))
        assert "Error" in out
        assert "query is required" in out
