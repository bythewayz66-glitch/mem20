"""mem20faultcontainmentcellsz MCP tools: status and doctor must report real state.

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
        "mem20faultcontainmentcellsz_tools",
        MCP_ROOT / "tools" / "mem20faultcontainmentcellsz_tools.py",
    )

    registered = Recorder()

    class Server(module.FaultContainmentCellsToolsMixin):
        def __init__(self):
            self.tools = registered

    server = Server()
    server.register_faultcontainmentcellsz_tools()
    yield module, server, registered
    sys.modules.pop("mem20faultcontainmentcellsz_tools", None)


def _run(coro):
    return asyncio.run(coro)


class TestFaultContainmentCellsToolsRegistered:
    def test_both_tools_registered_with_correct_names(self, tools):
        _, _, registered = tools
        assert set(registered) == {
            "faultcontainmentcellsz_status",
            "faultcontainmentcellsz_doctor",
        }

    def test_both_tools_take_no_input(self, tools):
        _, _, registered = tools
        for name in ("faultcontainmentcellsz_status", "faultcontainmentcellsz_doctor"):
            assert registered[name].input_schema == {"type": "object", "properties": {}}


class TestFaultContainmentCellsStatus:
    def test_status_returns_ok_true(self, tools):
        _, server, _ = tools
        out = _run(server._faultcontainmentcellsz_status({}))
        data = json.loads(out)
        assert data["ok"] is True, out

    def test_status_reports_health_and_checks(self, tools):
        _, server, _ = tools
        out = _run(server._faultcontainmentcellsz_status({}))
        data = json.loads(out)
        assert "health" in data
        assert "checks" in data


class TestFaultContainmentCellsDoctor:
    def test_doctor_returns_ok_true(self, tools):
        _, server, _ = tools
        out = _run(server._faultcontainmentcellsz_doctor({}))
        data = json.loads(out)
        assert data["ok"] is True, out
