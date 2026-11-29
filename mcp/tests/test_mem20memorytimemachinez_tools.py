"""mem20memorytimemachinez MCP tools: status, doctor, and as-of recall.

Exercises the mixin methods directly: no MCP SDK transport, no live server.
All state lives under a temp MEM20_STORE_PATH; the real store is never touched.
The as-of test seeds one grounded fact into the temp store (the same
remember()/recall_at() pattern as memory_engine/tests/test_recall_at_bitemporal.py)
and verifies the tool returns it.
"""

from __future__ import annotations

import asyncio
import importlib
import importlib.util
import json
import sys
from pathlib import Path

import pytest

MCP_ROOT = Path(__file__).resolve().parents[1]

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
    """A dict that also keeps every value assigned into it, for later lookup."""

    def __setitem__(self, key, value):
        super().__setitem__(key, value)


@pytest.fixture()
def tools(tmp_path, monkeypatch):
    """(mixin module, bound mixin server, registered tools dict)."""
    store = tmp_path / "store"
    store.mkdir()
    monkeypatch.setenv("MEM20_STORE_PATH", str(store))

    module = _load_by_path(
        "mem20memorytimemachinez_tools",
        MCP_ROOT / "tools" / "mem20memorytimemachinez_tools.py",
    )

    registered = Recorder()

    class Server(module.MemoryTimeMachineToolsMixin):
        def __init__(self):
            self.tools = registered

    server = Server()
    server.register_memorytimemachinez_tools()
    yield module, server, registered
    sys.modules.pop("mem20memorytimemachinez_tools", None)


@pytest.fixture()
def seeded(tmp_path, monkeypatch):
    """tools fixture plus one grounded fact in the temp store.

    The fact is seeded through memory_engine.memory.remember -- the same
    module object the tool's recall_at reads through. memory_engine/memory.py
    captures STORE_DIR once at import time (line 136), so seeding through the
    top-level `memory` module would write to a different store object than
    recall_at reads when the engine was already imported by an earlier test.
    """
    store = tmp_path / "store"
    store.mkdir()
    monkeypatch.setenv("MEM20_STORE_PATH", str(store))
    monkeypatch.syspath_prepend(str(MCP_ROOT.parent))
    from memory_engine import memory as mem

    mem.remember(
        topic="timemachine.test",
        content="timemachine as-of seed fact",
        epistemic_status="observed",
    )

    module = _load_by_path(
        "mem20memorytimemachinez_tools",
        MCP_ROOT / "tools" / "mem20memorytimemachinez_tools.py",
    )

    registered = Recorder()

    class Server(module.MemoryTimeMachineToolsMixin):
        def __init__(self):
            self.tools = registered

    server = Server()
    server.register_memorytimemachinez_tools()
    yield module, server, registered
    sys.modules.pop("mem20memorytimemachinez_tools", None)


def _run(coro):
    return asyncio.run(coro)


class TestMemoryTimeMachineToolsRegistered:
    def test_all_three_tools_registered_with_correct_names(self, tools):
        _, _, registered = tools
        assert set(registered) == {
            "memorytimemachinez_status",
            "memorytimemachinez_doctor",
            "memorytimemachinez_as_of",
        }

    def test_status_and_doctor_take_no_input(self, tools):
        _, _, registered = tools
        for name in ("memorytimemachinez_status", "memorytimemachinez_doctor"):
            assert registered[name].input_schema == {"type": "object", "properties": {}}

    def test_as_of_schema_matches_temporal_as_of(self, tools):
        _, _, registered = tools
        schema = registered["memorytimemachinez_as_of"].input_schema
        props = schema["properties"]
        assert set(props) == {"when", "topic", "tags", "k", "include_simulated"}
        assert props["when"]["type"] == "string"
        assert props["tags"]["type"] == "array"
        assert props["k"]["default"] == 20
        assert props["include_simulated"]["default"] is False


class TestMemoryTimeMachineStatus:
    def test_status_returns_ok_true(self, tools):
        _, server, _ = tools
        out = _run(server._memorytimemachinez_status({}))
        data = json.loads(out)
        assert data["ok"] is True, out

    def test_status_reports_checks_and_temporal_health(self, tools):
        _, server, _ = tools
        out = _run(server._memorytimemachinez_status({}))
        data = json.loads(out)
        assert "checks" in data
        assert "temporal_health" in data


class TestMemoryTimeMachineDoctor:
    def test_doctor_returns_ok_true(self, tools):
        _, server, _ = tools
        out = _run(server._memorytimemachinez_doctor({}))
        data = json.loads(out)
        assert data["ok"] is True, out


class TestMemoryTimeMachineAsOf:
    def test_as_of_recall_returns_seeded_fact(self, seeded):
        _, server, _ = seeded
        out = _run(server._memorytimemachinez_as_of({"topic": "timemachine.test"}))
        data = json.loads(out)
        assert data["ok"] is True, out
        assert data["count"] >= 1
        assert any(
            "timemachine as-of seed fact" in str(f.get("content"))
            for f in data["facts"]
        ), out

    def test_as_of_on_empty_topic_returns_no_facts(self, tools):
        _, server, _ = tools
        out = _run(server._memorytimemachinez_as_of({"topic": "timemachine.nope"}))
        data = json.loads(out)
        assert data["ok"] is True, out
        assert data["count"] == 0
        assert data["facts"] == []

    def test_as_of_rejects_non_integer_k(self, tools):
        _, server, _ = tools
        out = _run(server._memorytimemachinez_as_of({"k": "twenty"}))
        data = json.loads(out)
        assert data["ok"] is False
        assert "k must be an integer" in data["error"]
