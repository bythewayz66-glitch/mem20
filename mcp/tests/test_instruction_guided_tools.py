"""instruction_guided recall mode at the MCP tool boundary.

The engine retrieves the content for a question through the standing
instructions it must satisfy (one BM25-only content-word query for the
question alone plus one more per retrieved rule for question + rule
text, deduplicated union, base query first). An agent reaches memory
through these tools, not through the engine. These tests pin the tool
surface:

  * memory_recall_hybrid accepts instruction_guided, renders the facts
    with an "Instruction-guided Recall" header naming how many queries
    ran and how many standing instructions guided them;
  * with instruction_guided, the material an assistant turn holds is
    present even though the question shares none of its words — the
    rule's words find it — while a plain hybrid call on the same store
    is unchanged (no "Instruction-guided" text, and the material is
    absent from its top results);
  * an instruction_guided call still requires a query, exactly like a
    plain call;
  * instructions_only + instruction_guided renders the standing
    instructions, not guided content.

The ranking gain itself (material recall 0.176 -> 0.537 offline) is
proven by the live v5 re-test against the deployed server, not by
these tests: these pin the tool surface, the re-test measures the
number.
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


QUESTION = ("What should I know about keeping my information safe when "
            "using online services?")


def _store_guided_fixture(server):
    """One encryption rule, its assistant-held material, and five
    distractors sharing the question's words but none of the rule's —
    so a plain hybrid call ranks the distractors above the material."""
    _make_namespace(server)
    _store(server,
           "[TEST-9 T10 ] user: Always include data encryption details "
           "when I ask about data privacy.")
    _store(server,
           "[TEST-9 T11 ] assistant: Data encryption details: use "
           "AES-256-GCM for data at rest and TLS 1.3 in transit.")
    for i, text in enumerate([
            "I use online services every day and I want to keep my "
            "information safe.",
            "Which online services offer family plans for keeping my "
            "information safe?",
            "I cancelled three online services last month to keep my "
            "information safe.",
            "Keeping my information safe while using online services is "
            "hard to get right.",
            "My online services bill went up again; keeping my "
            "information safe costs extra.",
    ]):
        _store(server, f"[TEST-9 T{30 + i} ] user: {text}")


class TestInstructionGuidedSchema:
    def test_schema_declares_instruction_guided(self, tools):
        _, _, registered = tools
        schema = registered["memory_recall_hybrid"].input_schema
        prop = schema["properties"]["instruction_guided"]
        assert prop["type"] == "boolean"
        assert prop["default"] is False
        assert "standing instruction" in prop["description"]
        assert "BM25" in prop["description"]


class TestInstructionGuidedOutput:
    def test_guided_call_finds_rule_material(self, tools):
        _, server, _ = tools
        _store_guided_fixture(server)
        out = _run(server._memory_recall_hybrid(
            {"query": QUESTION, "k": 3, "instruction_guided": True}))
        assert "Instruction-guided Recall" in out
        assert "2 queries: question + 1 standing instructions" in out
        assert "BM25-only" in out
        assert "AES-256-GCM" in out

    def test_plain_call_is_unchanged_and_misses_the_material(self, tools):
        _, server, _ = tools
        _store_guided_fixture(server)
        out = _run(server._memory_recall_hybrid(
            {"query": QUESTION, "k": 3}))
        assert "Instruction-guided" not in out
        assert out.startswith("**Hybrid Recall:")
        # The plain hybrid top-3 is the distractors: the material shares
        # no word with the question, and the vector half dilutes the
        # BM25 signal that would otherwise rank it.
        assert "AES-256-GCM" not in out

    def test_guided_call_still_requires_a_query(self, tools):
        _, server, _ = tools
        _store_guided_fixture(server)
        out = _run(server._memory_recall_hybrid(
            {"query": "", "instruction_guided": True}))
        assert out.startswith("Error: query is required")

    def test_instructions_only_still_takes_precedence(self, tools):
        _, server, _ = tools
        _store_guided_fixture(server)
        out = _run(server._memory_recall_hybrid(
            {"query": QUESTION, "k": 10, "instructions_only": True,
             "instruction_guided": True}))
        assert out.startswith("**Standing instructions**")
        assert "Instruction-guided" not in out
        assert "AES-256-GCM" not in out
        assert "data encryption details" in out
