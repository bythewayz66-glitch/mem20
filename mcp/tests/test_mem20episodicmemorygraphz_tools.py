"""mem20episodicmemorygraphz MCP tools: status and doctor must report real state.

Exercises the mixin methods directly: no MCP SDK transport, no live server.
All state lives under a temp MEM20_STORE_PATH; the real store is never touched.
"""

from __future__ import annotations

import asyncio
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
        "mem20episodicmemorygraphz_tools",
        MCP_ROOT / "tools" / "mem20episodicmemorygraphz_tools.py",
    )

    registered = Recorder()

    class Server(module.EpisodicMemoryGraphToolsMixin):
        def __init__(self):
            self.tools = registered

    server = Server()
    server.register_episodicmemorygraphz_tools()
    yield module, server, registered
    sys.modules.pop("mem20episodicmemorygraphz_tools", None)


def _run(coro):
    return asyncio.run(coro)


class TestEpisodicMemoryGraphToolsRegistered:
    def test_both_tools_registered_with_correct_names(self, tools):
        _, _, registered = tools
        assert set(registered) == {
            "episodicmemorygraphz_status",
            "episodicmemorygraphz_doctor",
        }

    def test_both_tools_take_no_input(self, tools):
        _, _, registered = tools
        for name in ("episodicmemorygraphz_status", "episodicmemorygraphz_doctor"):
            assert registered[name].input_schema == {"type": "object", "properties": {}}


class TestEpisodicMemoryGraphStatus:
    def test_status_returns_ok_true(self, tools):
        _, server, _ = tools
        out = _run(server._episodicmemorygraphz_status({}))
        data = json.loads(out)
        assert data["ok"] is True, out

    def test_status_reports_service_and_probe(self, tools):
        _, server, _ = tools
        out = _run(server._episodicmemorygraphz_status({}))
        data = json.loads(out)
        assert "status" in data
        assert "probe" in data


class TestEpisodicMemoryGraphDoctor:
    def test_doctor_returns_ok_true(self, tools):
        _, server, _ = tools
        out = _run(server._episodicmemorygraphz_doctor({}))
        data = json.loads(out)
        assert data["ok"] is True, out
