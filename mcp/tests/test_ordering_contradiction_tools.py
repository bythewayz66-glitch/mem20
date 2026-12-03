"""Ordering + contradiction fix at the MCP tool boundary.

  * memory_shared_store accepts event_date / valid_from / valid_to /
    session_id / turn_id / role and they land on the ledger record;
    update_key supersedes the previous fact with the same key;
  * memory_recall_hybrid accepts event_date_from / event_date_to /
    time_aware and returns the new ordering fields on hits;
  * decision_rules auto-enables on an update cue and says so;
  * a superseded fact renders [HISTORICAL / OVERWRITTEN on <date>].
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
    sys.modules.pop("temporal_ingest", None)
    engine = importlib.import_module("memory")  # engine, isolated by MEM20_STORE_PATH

    module = _load_by_path("memory_tools", MCP_ROOT / "memory_tools.py")

    registered = Recorder()

    class Server(module.MemoryToolsMixin):
        def __init__(self):
            self.tools = registered

    server = Server()
    server.register_memory_tools()
    yield module, server, registered, engine
    sys.modules.pop("memory_tools", None)
    sys.modules.pop("temporal_ingest", None)
    sys.modules.pop("memory", None)


def _run(coro):
    return asyncio.run(coro)


def _make_namespace(server, namespace="ns", actor="agent"):
    out = _run(server._memory_namespace_create(
        {"namespace": namespace, "owner": actor, "actor": actor}))
    assert "created" in out.lower() or "already" in out.lower(), out


def _store(server, content, namespace="ns", **kw):
    args = {"namespace": namespace, "content": content, "actor": "agent",
            "epistemic_status": "user_stated"}
    args.update(kw)
    return _run(server._memory_shared_store(args))


def _ledger_rows(engine, topic):
    return [r for r in engine._load_ledger()
            if r.get("action") == "remember" and r.get("topic") == topic]


class TestSharedStoreSchema:
    def test_schema_declares_new_fields(self, tools):
        _, _, registered, _ = tools
        props = registered["memory_shared_store"].input_schema["properties"]
        for field in ("event_date", "valid_from", "valid_to", "session_id",
                      "turn_id", "role", "update_key"):
            assert field in props, field
        assert props["event_date"]["type"] == "string"
        assert props["turn_id"]["type"] == "integer"
        # The original fields are exactly as before.
        assert props["namespace"]["type"] == "string"
        assert props["content"]["type"] == "string"
        assert props["epistemic_status"]["enum"] == [
            "observed", "inferred", "imagined", "user_stated",
            "hypothesis", "agent_generated", "unlabeled"]

    def test_recall_schema_declares_new_filters(self, tools):
        _, _, registered, _ = tools
        props = registered["memory_recall_hybrid"].input_schema["properties"]
        for field in ("event_date_from", "event_date_to", "date_from",
                      "date_to", "time_aware"):
            assert field in props, field
        assert props["event_date_from"]["type"] == "string"
        assert props["time_aware"]["type"] == "boolean"
        assert props["time_aware"]["default"] is False


class TestSharedStoreFieldsLand:
    def test_event_fields_land_on_the_ledger_record(self, tools):
        _, server, _, engine = tools
        _make_namespace(server)
        out = _run(server._memory_shared_store({
            "namespace": "ns", "content": "quokka ledger dated fact.",
            "actor": "agent", "epistemic_status": "user_stated",
            "event_date": "2024-02-10",
            "valid_from": "2024-02-10T00:00:00+00:00",
            "valid_to": "2024-03-10T00:00:00+00:00",
            "session_id": "S4", "turn_id": 7, "role": "user"}))
        assert "Stored in shared namespace" in out
        rows = _ledger_rows(engine, "namespace_ns")
        assert len(rows) == 1
        rec = rows[0]
        assert rec["event_date"] == "2024-02-10"
        assert rec["valid_from"] == "2024-02-10T00:00:00+00:00"
        assert rec["valid_to"] == "2024-03-10T00:00:00+00:00"
        assert rec["session_id"] == "S4"
        assert rec["turn_id"] == 7
        assert rec["role"] == "user"
        assert rec["sub_fact_idx"] == 0
        assert rec["superseded_by"] is None
        assert isinstance(rec["event_sequence"], int)

    def test_update_key_supersedes_previous_fact(self, tools):
        _, server, _, engine = tools
        _make_namespace(server)
        _store(server, "Alice's phone number is 555-1234.",
               update_key="alice-phone")
        _store(server, "Alice's phone number is 555-9999.",
               update_key="alice-phone")
        rows = _ledger_rows(engine, "namespace_ns")
        assert len(rows) == 2
        old, new = rows[0], rows[1]
        assert old["superseded_by"] == new["id"]
        assert old["valid_to"] is not None
        assert new["superseded_by"] is None
        current = engine.recall(topic="namespace_ns", k=10)
        assert [r["id"] for r in current] == [new["id"]]

    def test_bad_event_date_is_refused_not_stored(self, tools):
        _, server, _, engine = tools
        _make_namespace(server)
        out = _store(server, "quokka ledger bad date fact.",
                     event_date="not-a-date")
        assert "Error storing in shared memory" in out
        assert _ledger_rows(engine, "namespace_ns") == []


class TestRecallHybridNewParams:
    def _store_dated(self, server):
        _make_namespace(server)
        _store(server, "quokka ledger january note.",
               event_date="2024-01-10")
        _store(server, "quokka ledger february note.",
               event_date="2024-02-10")
        _store(server, "quokka ledger march note.",
               event_date="2024-03-10")

    def test_date_filter_narrows_tool_output(self, tools):
        _, server, _, _ = tools
        self._store_dated(server)
        out = _run(server._memory_recall_hybrid({
            "query": "quokka ledger", "k": 10,
            "event_date_from": "2024-02-01",
            "event_date_to": "2024-02-29"}))
        assert "february note" in out
        assert "january note" not in out
        assert "march note" not in out

    def test_date_aliases_accepted(self, tools):
        _, server, _, _ = tools
        self._store_dated(server)
        out = _run(server._memory_recall_hybrid({
            "query": "quokka ledger", "k": 10,
            "date_from": "2024-02-01", "date_to": "2024-02-29"}))
        assert "february note" in out
        assert "january note" not in out

    def test_invalid_date_range_is_an_error_not_silent(self, tools):
        _, server, _, _ = tools
        self._store_dated(server)
        out = _run(server._memory_recall_hybrid({
            "query": "quokka ledger", "k": 10,
            "event_date_from": "2024-03-01",
            "event_date_to": "2024-01-01"}))
        assert "Error in hybrid recall" in out

    def test_time_aware_routes_to_chronological(self, tools):
        _, server, _, _ = tools
        _make_namespace(server)
        for i in range(3):
            _store(server, f"[TEST-9 T{i} ] quokka ledger alpha turn {i} "
                           f"about budget tracker.")
        out = _run(server._memory_recall_hybrid({
            "query": "in what order did I bring up quokka ledger alpha",
            "k": 5, "time_aware": True}))
        assert "Chronological Recall" in out
        assert "time-aware routing" in out
        positions = [out.index(f"turn {i} about budget tracker")
                     for i in range(3)]
        assert positions == sorted(positions)

    def test_ordering_fields_on_engine_hits(self, tools):
        _, server, _, engine = tools
        _make_namespace(server)
        _store(server, "[S4 T3 2024-02-10] user: quokka ledger dated turn.",
               event_date="2024-02-10", session_id="S4", turn_id=3,
               role="user")
        results = engine.recall_hybrid("quokka ledger dated turn", k=5,
                                       topic="namespace_ns")
        assert len(results) == 1
        hit = results[0]
        for field in ("sequence", "event_sequence", "session_id",
                      "turn_id", "turn_date", "event_date", "valid_from",
                      "valid_to", "superseded_by", "role"):
            assert field in hit, field
        assert hit["session_id"] == "S4"
        assert hit["turn_id"] == 3
        assert hit["event_date"] == "2024-02-10"
        assert hit["role"] == "user"
        assert hit["superseded_by"] is None

    def test_decision_rules_auto_enable_on_update_cue(self, tools):
        _, server, _, _ = tools
        _make_namespace(server)
        _store(server, "Alice's phone number is 555-1234.")
        out = _run(server._memory_recall_hybrid({
            "query": "what changed with Alice's phone number now",
            "k": 5}))
        assert "Decision rules" in out
        assert "[auto-enabled: the query carries an update cue]" in out

    def test_no_auto_enable_without_update_cue(self, tools):
        _, server, _, _ = tools
        _make_namespace(server)
        _store(server, "Alice's phone number is 555-1234.")
        out = _run(server._memory_recall_hybrid({
            "query": "what is Alice's phone number", "k": 5}))
        assert "Decision rules" not in out


class TestFactLineHistorical:
    def test_superseded_fact_renders_historical(self, tools):
        module, _, _, _ = tools
        line = module._fact_line({
            "ts": "2024-03-12T10:00:00+00:00", "topic": "t",
            "priority": "normal", "epistemic_status": "user_stated",
            "content": "Alice's phone number is 555-1234.",
            "superseded_by": "deadbeef",
            "valid_to": "2024-03-12T00:00:00+00:00"})
        assert "[HISTORICAL / OVERWRITTEN on 2024-03-12]" in line

    def test_live_fact_renders_without_historical(self, tools):
        module, _, _, _ = tools
        line = module._fact_line({
            "ts": "2024-03-12T10:00:00+00:00", "topic": "t",
            "priority": "normal", "epistemic_status": "user_stated",
            "content": "Alice's phone number is 555-9999.",
            "superseded_by": None, "valid_to": None})
        assert "HISTORICAL" not in line
