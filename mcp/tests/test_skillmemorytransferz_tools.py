"""Tests for the mem20skillmemorytransferz MCP tools.

Exercises the mixin methods directly: no MCP SDK transport, no live
server. The mixin module is loaded by explicit file path (the pattern in
test_epistemic_labeling_tools.py), and every test runs against a temp
MEM20_STORE_PATH so the real store at ~/.mem20/store and the real ledger
are never touched.

Note on status/doctor: the fixed _load() now resolves the absorbed domain
instead of failing with ModuleNotFoundError, and both tools return real
peer-judgement reports. Their overall ``ok`` is still false in this
checkout because three of the six peers cannot pass: episodic_memory and
memory_timemachine have no domain.py anywhere in the repo (domain-less
systems), and transfer_containment hits a circular import inside the
absorbed faultcontainmentcellsz package. Those are peer-subsystem defects,
not loader defects, so the tests assert the loader error is gone and the
report structure is real rather than asserting ok:true.
"""

from __future__ import annotations

import asyncio
import importlib.util
import json
import sys
from pathlib import Path

import pytest

MCP_ROOT = Path(__file__).resolve().parents[1]
REPO_ROOT = MCP_ROOT.parent

pytest.importorskip("mcp_types", reason="mcp_types not installed")

SKILL = {
    "name": "round-trip-skill",
    "description": "a skill for the round-trip test",
    "steps": ["step one", "step two"],
    "preconditions": {"needs": "a store"},
    "effects": {"produces": "a result"},
    "category": "testcat",
}


def _load_by_path(name: str, path: Path):
    """Load a module by explicit file path (see test_epistemic_labeling_tools)."""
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
    # The engine reads MEM20_STORE_PATH at import time; make sure no stale
    # import from an earlier test pins the real store.
    for name in list(sys.modules):
        if name == "memory_engine" or name.startswith("memory_engine."):
            sys.modules.pop(name, None)

    module = _load_by_path(
        "mem20skillmemorytransferz_tools_under_test",
        MCP_ROOT / "tools" / "mem20skillmemorytransferz_tools.py",
    )

    registered = Recorder()

    class Server(module.SkillMemoryTransferToolsMixin):
        def __init__(self):
            self.tools = registered

    server = Server()
    server.register_skillmemorytransferz_tools()
    yield module, server, registered
    sys.modules.pop("mem20skillmemorytransferz_tools_under_test", None)
    for name in list(sys.modules):
        if name == "memory_engine" or name.startswith("memory_engine."):
            sys.modules.pop(name, None)


def _run(coro):
    return asyncio.run(coro)


def _parse(out: str):
    return json.loads(out)


NEW_TOOLS = [
    "skillmemorytransferz_export",
    "skillmemorytransferz_import",
    "skillmemorytransferz_transfer",
    "skillmemorytransferz_list",
    "skillmemorytransferz_health",
]


class TestRegistration:
    def test_all_five_new_tools_registered(self, tools):
        _, _, registered = tools
        for name in NEW_TOOLS:
            assert name in registered, f"{name} not registered"
        assert "skillmemorytransferz_status" in registered
        assert "skillmemorytransferz_doctor" in registered

    def test_schemas_require_the_right_args(self, tools):
        _, _, registered = tools
        assert registered["skillmemorytransferz_export"].input_schema["required"] == ["name"]
        assert registered["skillmemorytransferz_import"].input_schema["required"] == ["skill"]
        assert registered["skillmemorytransferz_transfer"].input_schema["required"] == ["name"]
        assert registered["skillmemorytransferz_list"].input_schema["properties"]["k"]["default"] == 50
        assert registered["skillmemorytransferz_health"].input_schema.get("required") in (None, [])

    def test_import_description_discloses_the_write(self, tools):
        _, _, registered = tools
        desc = registered["skillmemorytransferz_import"].description
        assert "WRITE" in desc
        assert "observed" in desc
        assert "silently overwrites" in desc
        assert "preconditions" in desc and "effects" in desc and "category" in desc


class TestStatusAndDoctor:
    def test_status_returns_a_real_peer_report_not_a_loader_error(self, tools):
        _, server, _ = tools
        out = _run(server._skillmemorytransferz_status({}))
        result = _parse(out)
        assert "ModuleNotFoundError" not in out
        assert "mem20skillmemorytransferz" not in str(result.get("error", ""))
        assert result["health"]["ok"] is True
        assert result["health"]["backend"] == "procedural+ledger"
        assert set(result["peers"]) == {
            "skill_graph", "episodic_memory", "memory_timemachine",
            "transfer_events", "transfer_routing", "transfer_containment",
        }

    def test_doctor_returns_real_peer_checks_not_a_loader_error(self, tools):
        _, server, _ = tools
        out = _run(server._skillmemorytransferz_doctor({}))
        result = _parse(out)
        assert "ModuleNotFoundError" not in out
        assert set(result["checks"]) == {
            "skill_graph", "episodic_memory", "memory_timemachine",
            "transfer_events", "transfer_routing", "transfer_containment",
        }
        assert result["checks"]["skill_graph"]["ok"] is True


class TestExport:
    def test_export_of_missing_skill_returns_ok_false(self, tools):
        _, server, _ = tools
        result = _parse(_run(server._skillmemorytransferz_export({"name": "no-such-skill"})))
        assert result == {"ok": False, "error": "missing", "name": "no-such-skill"}

    def test_export_after_import_returns_the_skill(self, tools):
        _, server, _ = tools
        imported = _parse(_run(server._skillmemorytransferz_import({"skill": dict(SKILL)})))
        assert imported["ok"] is True
        result = _parse(_run(server._skillmemorytransferz_export({"name": "round-trip-skill"})))
        assert result["ok"] is True
        assert result["skill"]["name"] == "round-trip-skill"
        assert result["skill"]["steps"] == ["step one", "step two"]


class TestImport:
    def test_import_without_a_skill_is_ok_false(self, tools):
        _, server, _ = tools
        result = _parse(_run(server._skillmemorytransferz_import({})))
        assert result["ok"] is False
        assert "name" in result["error"]

    def test_import_without_a_name_is_ok_false(self, tools):
        _, server, _ = tools
        result = _parse(_run(server._skillmemorytransferz_import({"skill": {"description": "nameless"}})))
        assert result == {"ok": False, "error": "skill needs name"}

    def test_import_happy_path_persists_by_default(self, tools):
        _, server, _ = tools
        result = _parse(_run(server._skillmemorytransferz_import({"skill": dict(SKILL)})))
        assert result == {"ok": True, "name": "round-trip-skill", "persisted": True}

    def test_import_procedural_copy_keeps_preconditions_effects_category(self, tools):
        # import_skill passes preconditions/effects/category through to
        # procedural_add_skill (memory_engine/skills.py), so the procedural
        # copy an export reads back keeps them — same as the ledger copy.
        _, server, _ = tools
        _run(server._skillmemorytransferz_import({"skill": dict(SKILL)}))
        exported = _parse(_run(server._skillmemorytransferz_export({"name": "round-trip-skill"})))
        assert exported["skill"]["preconditions"] == {"needs": "a store"}
        assert exported["skill"]["effects"] == {"produces": "a result"}
        assert exported["skill"]["category"] == "testcat"
        listed = _parse(_run(server._skillmemorytransferz_list({})))
        assert listed[0]["preconditions"] == {"needs": "a store"}
        assert listed[0]["effects"] == {"produces": "a result"}
        assert listed[0]["category"] == "testcat"


class TestTransfer:
    def test_transfer_of_missing_skill_returns_ok_false(self, tools):
        _, server, _ = tools
        result = _parse(_run(server._skillmemorytransferz_transfer({"name": "no-such-skill"})))
        assert result["ok"] is False
        assert result["error"] == "missing"

    def test_transfer_round_trips_into_the_ledger(self, tools):
        _, server, _ = tools
        _run(server._skillmemorytransferz_import({"skill": dict(SKILL), "persist": False}))
        assert _parse(_run(server._skillmemorytransferz_list({}))) == []
        result = _parse(_run(server._skillmemorytransferz_transfer({"name": "round-trip-skill"})))
        assert result == {"ok": True, "name": "round-trip-skill", "persisted": True}
        listed = _parse(_run(server._skillmemorytransferz_list({})))
        assert [row["name"] for row in listed] == ["round-trip-skill"]


class TestListAndHealth:
    def test_list_is_empty_on_a_fresh_store(self, tools):
        _, server, _ = tools
        assert _parse(_run(server._skillmemorytransferz_list({}))) == []

    def test_list_export_round_trip(self, tools):
        _, server, _ = tools
        _run(server._skillmemorytransferz_import({"skill": dict(SKILL)}))
        listed = _parse(_run(server._skillmemorytransferz_list({})))
        assert len(listed) == 1
        assert listed[0]["name"] == "round-trip-skill"
        assert "_fact_id" in listed[0]
        exported = _parse(_run(server._skillmemorytransferz_export({"name": "round-trip-skill"})))
        assert exported["ok"] is True
        assert exported["skill"]["description"] == "a skill for the round-trip test"

    def test_health_reports_ok_and_transfer_count(self, tools):
        _, server, _ = tools
        health = _parse(_run(server._skillmemorytransferz_health({})))
        assert health == {"ok": True, "transferred": 0, "backend": "procedural+ledger"}
        _run(server._skillmemorytransferz_import({"skill": dict(SKILL)}))
        health = _parse(_run(server._skillmemorytransferz_health({})))
        assert health["ok"] is True
        assert health["transferred"] == 1
