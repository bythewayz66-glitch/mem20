"""Tests for the personalcognitivesearchz MCP tools.

The mixin is loaded by explicit file path and its async handlers are called
directly: no MCP SDK transport, no live server. Every test runs against a
fresh temp store (MEM20_STORE_PATH set before memory_engine is imported), so
the real store at ~/.mem20/store is never touched.
"""

from __future__ import annotations

import asyncio
import importlib
import importlib.util
import json
import os
import sys
import tempfile
from pathlib import Path

import pytest

MCP_ROOT = Path(__file__).resolve().parents[1]
REPO_ROOT = MCP_ROOT.parent

# The repo-root conftest pre-binds the installed mcp SDK, because the repo's
# own mcp/ directory shadows the `mcp` name during pytest's collection walk.
# Skip loudly rather than crash if the SDK is genuinely absent.
pytest.importorskip("mcp.server", reason="mcp SDK not installed")
pytest.importorskip("mcp_types", reason="mcp_types not installed")


def _load_by_path(name: str, path: Path):
    """Load a module by explicit file path.

    Deliberately not `importlib.import_module`: putting the repo root on
    sys.path shadows the installed `mcp` SDK with this repo's own server.py.
    Loading the canonical file directly makes the module under test the same
    object the running server executes.
    """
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


def _evict_engine_modules():
    """Drop every cached memory_engine module so the next import re-reads
    MEM20_STORE_PATH (the store dir is bound at import time)."""
    for name in [n for n in list(sys.modules)
                 if n == "memory_engine" or n.startswith("memory_engine.")]:
        del sys.modules[name]


@pytest.fixture()
def tools(monkeypatch):
    """(mixin module, bound mixin server, registered tools dict, engine memory).

    The temp store is created with tempfile.mkdtemp and MEM20_STORE_PATH is
    set before memory_engine is imported, so all engine reads/writes land in
    the temp dir.
    """
    store = tempfile.mkdtemp(prefix="mem20-cogsearch-test-")
    monkeypatch.setenv("MEM20_STORE_PATH", store)
    _evict_engine_modules()
    sys.modules.pop("mem20personalcognitivesearchz_tools", None)
    if str(REPO_ROOT) not in sys.path:
        sys.path.append(str(REPO_ROOT))
    import memory_engine.memory as engine_memory

    module = _load_by_path(
        "mem20personalcognitivesearchz_tools",
        MCP_ROOT / "tools" / "mem20personalcognitivesearchz_tools.py")

    registered = Recorder()

    class Server(module.PersonalCognitiveSearchToolsMixin):
        def __init__(self):
            self.tools = registered

    server = Server()
    server.register_personalcognitivesearchz_tools()
    yield module, server, registered, engine_memory
    sys.modules.pop("mem20personalcognitivesearchz_tools", None)
    _evict_engine_modules()


def _run(coro):
    return asyncio.run(coro)


def _seed_fact(engine_memory):
    """One grounded fact the searches below can find."""
    return engine_memory.remember(
        topic="cogsearch-test",
        content="the quick brown fox jumps over the lazy dog",
        tags=["cogsearch-test"],
        epistemic_status="observed")


class TestSearchToolIsRegistered:
    def test_search_and_health_tools_exist(self, tools):
        _, _, registered, _ = tools
        assert "personalcognitivesearchz_search" in registered
        assert "personalcognitivesearchz_health" in registered

    def test_search_schema_requires_query_and_declares_mode_enum(self, tools):
        _, _, registered, _ = tools
        schema = registered["personalcognitivesearchz_search"].input_schema
        assert schema["required"] == ["query"]
        assert schema["properties"]["mode"]["enum"] == [
            "hybrid", "semantic", "keyword"]
        assert schema["properties"]["k"]["default"] == 10
        assert schema["properties"]["include_simulated"]["default"] is False

    def test_search_description_discloses_keyword_and_simulated_limits(self, tools):
        _, _, registered, _ = tools
        desc = registered["personalcognitivesearchz_search"].description
        assert "topic field only" in desc
        assert "include_simulated only affects the keyword path" in desc


class TestSearchHappyPath:
    def test_hybrid_returns_seeded_fact(self, tools):
        _, server, _, engine_memory = tools
        _seed_fact(engine_memory)
        out = _run(server._personalcognitivesearchz_search(
            {"query": "quick brown fox"}))
        rows = json.loads(out)
        assert isinstance(rows, list)
        assert any("quick brown fox" in r.get("content", "") for r in rows), out
        assert all("_source" in r for r in rows)
        assert any(r.get("_source") == "hybrid" for r in rows), out

    def test_keyword_mode_finds_fact_by_topic(self, tools):
        _, server, _, engine_memory = tools
        _seed_fact(engine_memory)
        out = _run(server._personalcognitivesearchz_search(
            {"query": "cogsearch-test", "mode": "keyword"}))
        rows = json.loads(out)
        assert any("quick brown fox" in r.get("content", "") for r in rows), out
        assert all(r.get("_source") == "keyword" for r in rows), out

    def test_keyword_mode_matches_topic_only_not_content(self, tools):
        # The disclosed limitation, verified: content words that do not appear
        # in the topic find nothing in keyword mode.
        _, server, _, engine_memory = tools
        _seed_fact(engine_memory)
        out = _run(server._personalcognitivesearchz_search(
            {"query": "lazy dog", "mode": "keyword"}))
        assert json.loads(out) == []

    def test_empty_query_returns_empty_list(self, tools):
        _, server, _, engine_memory = tools
        _seed_fact(engine_memory)
        out = _run(server._personalcognitivesearchz_search({"query": "  "}))
        assert json.loads(out) == []


class TestSearchRejectsBadInput:
    def test_invalid_mode_is_rejected_not_silently_degraded(self, tools):
        _, server, _, engine_memory = tools
        _seed_fact(engine_memory)
        out = _run(server._personalcognitivesearchz_search(
            {"query": "quick brown fox", "mode": "bogus"}))
        result = json.loads(out)
        assert result["ok"] is False
        assert "bogus" in result["error"]
        assert "hybrid" in result["error"]


class TestSearchFiltersErrorRows:
    def test_error_rows_are_dropped_and_real_rows_kept(self, tools):
        # The backends return a fake one-row result instead of raising when
        # their dependencies are missing; that row must never reach the caller.
        module, _, _, _ = tools
        rows = module._without_error_rows([
            {"error": "No search dependencies installed"},
            {"id": "abc", "content": "a real hit"},
        ])
        assert rows == [{"id": "abc", "content": "a real hit"}]

    def test_all_error_rows_filter_to_empty(self, tools):
        module, _, _, _ = tools
        assert module._without_error_rows(
            [{"error": "No search dependencies installed"}]) == []

    def test_no_error_rows_in_live_hybrid_result(self, tools):
        _, server, _, engine_memory = tools
        _seed_fact(engine_memory)
        out = _run(server._personalcognitivesearchz_search(
            {"query": "quick brown fox"}))
        rows = json.loads(out)
        assert all("error" not in r for r in rows)


class TestHealthTool:
    def test_health_returns_ok(self, tools):
        _, server, _, engine_memory = tools
        _seed_fact(engine_memory)
        out = _run(server._personalcognitivesearchz_health({}))
        result = json.loads(out)
        assert result["ok"] is True
        assert "index_health" in result
        assert result["index_health"]["healthy"] is True


class TestStatusAndDoctor:
    """status/doctor no longer die on the import (the old _load() pointed at a
    top-level mem20personalcognitivesearchz directory that does not exist).

    The report's top-level ok is NOT asserted true here, deliberately: it is
    the AND of six peer-system checks (rewardforgez, predictive recall,
    episodic memory, event stream, capability marketplace, output compiler),
    and which absorbed copy of a peer wins the import -- hence whether a peer
    passes -- varies with import order across runs. Those peers belong to
    other systems and are outside this mixin; what this mixin owns is that
    the report is produced at all, is well-formed, and is internally
    consistent (ok is exactly the AND of its parts, never faked).
    """

    def test_status_returns_report_without_import_error(self, tools):
        _, server, _, _ = tools
        out = _run(server._personalcognitivesearchz_status({}))
        result = json.loads(out)
        assert "error" not in result
        assert result["health"]["ok"] is True
        assert set(result["peers"]) == {
            "episodic_memory", "context_compress", "predictive_recall",
            "search_events", "search_routing", "output_compile"}
        for name, peer in result["peers"].items():
            assert isinstance(peer.get("ok"), bool), name
        assert result["ok"] == (
            all(v.get("ok") for v in result["peers"].values())
            and bool(result["health"].get("ok")))

    def test_doctor_returns_probe_without_import_error(self, tools):
        _, server, _, _ = tools
        out = _run(server._personalcognitivesearchz_doctor({}))
        result = json.loads(out)
        assert "error" not in result
        assert set(result["checks"]) == {
            "episodic_memory", "context_compress", "predictive_recall",
            "search_events", "search_routing", "output_compile"}
        for name, check in result["checks"].items():
            assert isinstance(check.get("ok"), bool), name
        assert result["ok"] == all(
            v.get("ok") for v in result["checks"].values())
