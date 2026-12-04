"""Retry-circuit-breaker MCP tools: registration and trip behaviour.

Exercises the mixin methods directly: no MCP SDK transport, no live server.
State and events live in tmp paths so no real breaker state is touched.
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
    state_path = tmp_path / "state.json"
    events_path = tmp_path / "events.jsonl"
    monkeypatch.setenv("MEM20_RETRY_BREAKER_STATE_PATH", str(state_path))
    monkeypatch.setenv("MEM20_RETRY_BREAKER_EVENTS_PATH", str(events_path))
    # Drop any namespace-package shadow of the subsystem (repo root on
    # sys.path matches the outer dir as a namespace package) and lead with
    # the project root, mirroring mem20retrycircuitbreakerz/conftest.py.
    project_root = str(MCP_ROOT / "mem20retrycircuitbreakerz")
    repo_root = str(MCP_ROOT)
    sys.path[:] = [p for p in sys.path if p not in ("", ".", repo_root)]
    if project_root not in sys.path:
        sys.path.insert(0, project_root)
    mod = sys.modules.get("mem20retrycircuitbreakerz")
    if mod is not None and getattr(mod, "__file__", None) is None:
        del sys.modules["mem20retrycircuitbreakerz"]

    module = _load_by_path(
        "mem20retrycircuitbreakerz_tools",
        MCP_ROOT / "tools" / "mem20retrycircuitbreakerz_tools.py",
    )
    module._breaker = None

    registered = Recorder()

    class Server(module.RetryCircuitBreakerzToolsMixin):
        def __init__(self):
            self.tools = registered

    server = Server()
    server.register_retrycircuitbreakerz_tools()
    yield module, server, registered
    sys.modules.pop("mem20retrycircuitbreakerz_tools", None)


def _run(coro):
    return asyncio.run(coro)


JOB = "job-dreamwork-jobstatesnapshotcapturer"
STAGE = "design"


class TestRegistration:
    def test_all_six_tools_registered(self, tools):
        _, _, registered = tools
        assert set(registered) == {
            "retrycircuitbreakerz_record_failure",
            "retrycircuitbreakerz_record_success",
            "retrycircuitbreakerz_should_retry",
            "retrycircuitbreakerz_state",
            "retrycircuitbreakerz_reset",
            "retrycircuitbreakerz_status",
        }

    def test_tool_schemas(self, tools):
        _, _, registered = tools
        failure = registered["retrycircuitbreakerz_record_failure"]
        assert failure.name == "retrycircuitbreakerz_record_failure"
        assert set(failure.input_schema["properties"]) == {"job", "stage", "error"}
        assert failure.input_schema["required"] == ["job", "stage"]
        status = registered["retrycircuitbreakerz_status"]
        assert status.input_schema["properties"] == {}

    def test_register_function_wires_the_tools(self, tools):
        module, _, _ = tools
        registered = Recorder()

        class Server(module.RetryCircuitBreakerzToolsMixin):
            def __init__(self):
                self.tools = registered

        module.register(Server())
        assert "retrycircuitbreakerz_record_failure" in registered


class TestTripBehaviour:
    def test_three_failures_trip_and_halt_retries(self, tools, tmp_path):
        _, server, _ = tools
        for i in range(2):
            out = json.loads(_run(server._retrycircuitbreakerz_record_failure(
                {"job": JOB, "stage": STAGE, "error": f"boom {i}"})))
            assert out["tripped"] is False
            assert out["open"] is False
        out = json.loads(_run(server._retrycircuitbreakerz_record_failure(
            {"job": JOB, "stage": STAGE, "error": "boom 2"})))
        assert out["tripped"] is True
        assert out["open"] is True
        assert out["event"]["type"] == "intervention-required"

        retry = json.loads(_run(server._retrycircuitbreakerz_should_retry(
            {"job": JOB, "stage": STAGE})))
        assert retry["should_retry"] is False

        state = json.loads(_run(server._retrycircuitbreakerz_state(
            {"job": JOB, "stage": STAGE})))
        assert state["open"] is True
        assert state["trip_count"] == 1

        events = (tmp_path / "events.jsonl").read_text(encoding="utf-8").splitlines()
        assert len(events) == 1
        assert json.loads(events[0])["type"] == "intervention-required"

    def test_reset_reopens_and_status_reports_open(self, tools):
        _, server, _ = tools
        for _ in range(3):
            _run(server._retrycircuitbreakerz_record_failure(
                {"job": JOB, "stage": STAGE, "error": "boom"}))
        status = json.loads(_run(server._retrycircuitbreakerz_status({})))
        assert status["open_breakers"] == 1
        assert status["open"][0]["job"] == JOB

        reset = json.loads(_run(server._retrycircuitbreakerz_reset(
            {"job": JOB, "stage": STAGE, "reason": "fixed upstream"})))
        assert reset["reset"] is True
        assert reset["open"] is False

        retry = json.loads(_run(server._retrycircuitbreakerz_should_retry(
            {"job": JOB, "stage": STAGE})))
        assert retry["should_retry"] is True

    def test_success_clears_window_but_never_closes_open_breaker(self, tools):
        _, server, _ = tools
        for _ in range(2):
            _run(server._retrycircuitbreakerz_record_failure(
                {"job": JOB, "stage": STAGE, "error": "boom"}))
        _run(server._retrycircuitbreakerz_record_success({"job": JOB, "stage": STAGE}))
        state = json.loads(_run(server._retrycircuitbreakerz_state(
            {"job": JOB, "stage": STAGE})))
        assert state["failures_in_window"] == 0
        for _ in range(3):
            _run(server._retrycircuitbreakerz_record_failure(
                {"job": JOB, "stage": STAGE, "error": "boom"}))
        _run(server._retrycircuitbreakerz_record_success({"job": JOB, "stage": STAGE}))
        state = json.loads(_run(server._retrycircuitbreakerz_state(
            {"job": JOB, "stage": STAGE})))
        assert state["open"] is True
