"""Counterfactual memory simulator MCP tools: pure what-if operations.

These tools wrap the sim's own domain functions
(mem20muse.ags.simz.sims.mem20counterfactualmemorysimulatorz.domain, fleetz),
which are pure functions on caller-supplied dicts: no store, no I/O, nothing
persists. Tests exercise the handlers directly: no MCP SDK transport, no live
server, and no store is involved.
"""

from __future__ import annotations

import asyncio
import copy
import importlib.util
import json
import sys
from pathlib import Path

import pytest

MCP_ROOT = Path(__file__).resolve().parents[1]
REPO_ROOT = MCP_ROOT.parent

pytest.importorskip("mcp_types", reason="mcp_types not installed")

MODULE_PATH = MCP_ROOT / "tools" / "mem20counterfactualmemorysimulatorz_tools.py"

DEMO = {"state": {"price": 10, "units": 100}, "base_rate": 0.5, "branch": 0}


def _load_by_path(name: str, path: Path):
    """Load a module by explicit file path.

    Deliberately not `importlib.import_module`: putting the repo's `mcp`
    directory on sys.path shadows the installed `mcp` SDK with this repo's
    own server.py. Loading the canonical file directly makes the module
    under test the same object the running server executes.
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


@pytest.fixture()
def tools():
    """(mixin module, bound mixin server, registered tools dict)."""
    # The live server installs the absorbed-package finder at import time
    # (mcp/server.py calls mem20_absorbed.ensure_import_paths()); without it
    # the status/doctor peer checks cannot resolve their absorbed subsystems.
    # Installing it here mirrors the server environment, it is not a mock.
    absorbed = _load_by_path("mem20_absorbed", REPO_ROOT / "mem20_absorbed.py")
    absorbed.ensure_import_paths()

    module = _load_by_path(
        "mem20counterfactualmemorysimulatorz_tools", MODULE_PATH)

    registered = Recorder()

    class Server(module.CounterfactualMemorySimulatorToolsMixin):
        def __init__(self):
            self.tools = registered

    server = Server()
    server.register_counterfactualmemorysimulatorz_tools()
    yield module, server, registered
    sys.modules.pop("mem20counterfactualmemorysimulatorz_tools", None)
    sys.modules.pop("mem20counterfactualmemorysimulatorz.domain", None)
    sys.modules.pop("mem20counterfactualmemorysimulatorz", None)


def _run(coro):
    return asyncio.run(coro)


def _out(server, handler, args):
    return json.loads(_run(getattr(server, handler)(args)))


class TestRegistration:
    def test_all_seven_tools_registered(self, tools):
        _, _, registered = tools
        expected = {
            "counterfactualmemorysimulatorz_status",
            "counterfactualmemorysimulatorz_doctor",
            "counterfactualmemorysimulatorz_branch",
            "counterfactualmemorysimulatorz_replay",
            "counterfactualmemorysimulatorz_counterfactual",
            "counterfactualmemorysimulatorz_compare",
            "counterfactualmemorysimulatorz_outcome_probability",
        }
        assert set(registered) == expected

    def test_new_tool_schemas_require_their_inputs(self, tools):
        _, _, registered = tools
        assert registered["counterfactualmemorysimulatorz_branch"].input_schema["required"] == ["memory", "change"]
        assert registered["counterfactualmemorysimulatorz_replay"].input_schema["required"] == ["memory", "steps"]
        assert registered["counterfactualmemorysimulatorz_counterfactual"].input_schema["required"] == ["original", "intervention"]
        assert registered["counterfactualmemorysimulatorz_compare"].input_schema["required"] == ["original", "counterfactual_state"]
        assert registered["counterfactualmemorysimulatorz_outcome_probability"].input_schema["required"] == ["memory", "action"]

    def test_counterfactual_report_is_not_exposed_as_a_tool(self, tools):
        _, _, registered = tools
        assert "counterfactualmemorysimulatorz_counterfactual_report" not in registered
        assert "counterfactualmemorysimulatorz_report" not in registered

    def test_descriptions_say_pure_and_no_store(self, tools):
        _, _, registered = tools
        for name in (
            "counterfactualmemorysimulatorz_branch",
            "counterfactualmemorysimulatorz_replay",
            "counterfactualmemorysimulatorz_counterfactual",
            "counterfactualmemorysimulatorz_compare",
            "counterfactualmemorysimulatorz_outcome_probability",
        ):
            desc = registered[name].description
            assert "no store" in desc.lower()
            assert "pure" in desc.lower()
        prob_desc = registered["counterfactualmemorysimulatorz_outcome_probability"].description
        assert "not a model" in prob_desc


class TestBranch:
    def test_branch_increments_branch_and_merges_change(self, tools):
        _, server, _ = tools
        out = _out(server, "_counterfactualmemorysimulatorz_branch",
                   {"memory": copy.deepcopy(DEMO), "change": {"price": 11}})
        assert out["branch"] == 1
        assert out["state"] == {"price": 11, "units": 100}
        assert out["base_rate"] == 0.5

    def test_branch_does_not_mutate_input(self, tools):
        _, server, _ = tools
        memory = copy.deepcopy(DEMO)
        _out(server, "_counterfactualmemorysimulatorz_branch",
             {"memory": memory, "change": {"price": 11}})
        assert memory == DEMO


class TestReplay:
    def test_replay_returns_len_steps_plus_one_states(self, tools):
        _, server, _ = tools
        steps = [{"units": 105}, {"units": 110}]
        out = _out(server, "_counterfactualmemorysimulatorz_replay",
                   {"memory": copy.deepcopy(DEMO), "steps": steps})
        assert len(out) == 3
        assert out[0]["state"] == {"price": 10, "units": 100}
        assert out[1]["state"] == {"price": 10, "units": 105}
        assert out[2]["state"] == {"price": 10, "units": 110}

    def test_replay_with_no_steps_returns_just_the_original(self, tools):
        _, server, _ = tools
        out = _out(server, "_counterfactualmemorysimulatorz_replay",
                   {"memory": copy.deepcopy(DEMO), "steps": []})
        assert len(out) == 1
        assert out[0] == DEMO

    def test_replay_does_not_mutate_input(self, tools):
        _, server, _ = tools
        memory = copy.deepcopy(DEMO)
        _out(server, "_counterfactualmemorysimulatorz_replay",
             {"memory": memory, "steps": [{"units": 105}]})
        assert memory == DEMO


class TestCounterfactual:
    def test_counterfactual_stamps_intervention_and_merges_change(self, tools):
        _, server, _ = tools
        intervention = {"change": {"price": 11}, "effect": 0.1}
        out = _out(server, "_counterfactualmemorysimulatorz_counterfactual",
                   {"original": copy.deepcopy(DEMO), "intervention": intervention})
        assert out["intervention"] == intervention
        assert out["state"] == {"price": 11, "units": 100}
        assert out["branch"] == 0

    def test_counterfactual_without_change_still_stamps_intervention(self, tools):
        _, server, _ = tools
        intervention = {"effect": 0.1}
        out = _out(server, "_counterfactualmemorysimulatorz_counterfactual",
                   {"original": copy.deepcopy(DEMO), "intervention": intervention})
        assert out["intervention"] == intervention
        assert out["state"] == {"price": 10, "units": 100}


class TestCompare:
    def test_compare_diffs_changed_keys(self, tools):
        _, server, _ = tools
        cf = {"state": {"price": 11, "units": 100}, "base_rate": 0.5, "branch": 0}
        out = _out(server, "_counterfactualmemorysimulatorz_compare",
                   {"original": copy.deepcopy(DEMO), "counterfactual_state": cf})
        assert out == {"price": {"original": 10, "counterfactual": 11}}

    def test_compare_identical_states_returns_empty_diff(self, tools):
        _, server, _ = tools
        out = _out(server, "_counterfactualmemorysimulatorz_compare",
                   {"original": copy.deepcopy(DEMO),
                    "counterfactual_state": copy.deepcopy(DEMO)})
        assert out == {}

    def test_compare_reports_keys_missing_on_one_side(self, tools):
        _, server, _ = tools
        cf = {"state": {"price": 10}, "base_rate": 0.5, "branch": 0}
        out = _out(server, "_counterfactualmemorysimulatorz_compare",
                   {"original": copy.deepcopy(DEMO), "counterfactual_state": cf})
        assert out == {"units": {"original": 100, "counterfactual": None}}


class TestOutcomeProbability:
    def test_outcome_probability_adds_effect_to_base_rate(self, tools):
        _, server, _ = tools
        out = _out(server, "_counterfactualmemorysimulatorz_outcome_probability",
                   {"memory": copy.deepcopy(DEMO), "action": {"effect": 0.1}})
        assert out == pytest.approx(0.6)

    def test_outcome_probability_clamps_to_zero_and_one(self, tools):
        _, server, _ = tools
        low = _out(server, "_counterfactualmemorysimulatorz_outcome_probability",
                   {"memory": copy.deepcopy(DEMO), "action": {"effect": -0.9}})
        high = _out(server, "_counterfactualmemorysimulatorz_outcome_probability",
                    {"memory": copy.deepcopy(DEMO), "action": {"effect": 0.9}})
        assert low == 0.0
        assert high == 1.0

    def test_outcome_probability_defaults_base_rate_and_effect(self, tools):
        _, server, _ = tools
        out = _out(server, "_counterfactualmemorysimulatorz_outcome_probability",
                   {"memory": {"state": {}}, "action": {}})
        assert out == pytest.approx(0.5)


class TestStatusAndDoctor:
    def test_status_returns_ok(self, tools):
        _, server, _ = tools
        out = _out(server, "_counterfactualmemorysimulatorz_status", {})
        assert out["ok"] is True

    def test_doctor_returns_ok(self, tools):
        _, server, _ = tools
        out = _out(server, "_counterfactualmemorysimulatorz_doctor", {})
        assert out["ok"] is True
