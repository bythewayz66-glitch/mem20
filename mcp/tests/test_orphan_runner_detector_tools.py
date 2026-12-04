"""Orphan-runner detector MCP tools: watchdog, sweep, daemon, registration.

Exercises the mixin methods directly: no MCP SDK transport, no live server,
no live runner state. Synthetic state files use the real
``/var/lib/teamz-runner/state.json`` shape observed on jnet1 2026-12-04:
a JSON object with a ``jobs`` list; jobs carry epoch-millisecond
``updatedAt`` / ``lastRunAt`` (nullable) and a ``runs`` list whose records
carry ``status`` (``dispatched`` / ``ok`` / ``failed``), ``startedAt`` and
``finishedAt`` (epoch ms, ``finishedAt`` null while in flight).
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
        "orphan_runner_detector_tools",
        MCP_ROOT / "tools" / "orphan_runner_detector_tools.py",
    )

    registered = Recorder()

    class Server(module.OrphanRunnerDetectorToolsMixin):
        def __init__(self):
            self.tools = registered

    server = Server()
    server.register_orphan_runner_detector_tools()
    yield module, server, registered
    sys.modules.pop("orphan_runner_detector_tools", None)


def _run(coro):
    return asyncio.run(coro)


NOW = 1796386200000  # fixed "now" for deterministic ages (epoch ms)


def _job(job_id, updated_at, runs=None, last_run_at=None):
    return {
        "id": job_id,
        "status": "active",
        "currentStageIndex": 0,
        "cyclesCompleted": 1,
        "updatedAt": updated_at,
        "lastRunAt": last_run_at if last_run_at is not None else updated_at,
        "runs": runs or [],
    }


def _run_record(run_id, job_id, status, started_at, finished_at=None, stage="design"):
    return {
        "id": run_id,
        "jobId": job_id,
        "stage": stage,
        "agentId": "agent-backend-architect",
        "kind": "prompt",
        "status": status,
        "startedAt": started_at,
        "finishedAt": finished_at,
    }


def _write_state(tmp_path, state, mtime_ms=NOW):
    """Write a state fixture and pin its mtime to the fixture frame, so the
    runner-heartbeat evidence (file mtime counts) stays self-consistent."""
    import os

    path = tmp_path / "state.json"
    path.write_text(json.dumps(state), encoding="utf-8")
    os.utime(path, (mtime_ms / 1000.0, mtime_ms / 1000.0))
    return str(path)


class TestRegistration:
    def test_check_orphans_registered(self, tools):
        _, _, registered = tools
        assert set(registered) == {"check-orphans"}

    def test_tool_schema(self, tools):
        _, _, registered = tools
        tool = registered["check-orphans"]
        assert tool.name == "check-orphans"
        props = tool.input_schema["properties"]
        assert set(props) == {"state_path", "heartbeat_timeout_seconds"}
        assert tool.input_schema.get("required", []) == []

    def test_register_function_wires_the_tool(self, tools):
        module, _, _ = tools
        registered = Recorder()

        class Server(module.OrphanRunnerDetectorToolsMixin):
            def __init__(self):
                self.tools = registered

        module.register(Server())
        assert "check-orphans" in registered


class TestRunnerWatchdog:
    def test_fresh_heartbeat_produces_no_event(self, tools):
        module, _, _ = tools
        watchdog = module.RunnerWatchdog()
        watchdog.record_heartbeat("teamz-runner", ["job-a"], now_ms=NOW)
        assert watchdog.check(now_ms=NOW + 30_000) == []

    def test_silence_past_timeout_emits_runner_lost(self, tools):
        module, _, _ = tools
        watchdog = module.RunnerWatchdog()
        watchdog.record_dispatch(
            "teamz-runner", "job-a", run_id="run-1", now_ms=NOW
        )
        watchdog.record_dispatch(
            "teamz-runner", "job-b", run_id="run-2", now_ms=NOW
        )
        events = watchdog.check(now_ms=NOW + 61_000)
        assert len(events) == 1
        event = events[0]
        assert event["event"] == "runner-lost"
        assert event["runner_id"] == "teamz-runner"
        assert event["job_ids"] == ["job-a", "job-b"]
        assert event["run_ids"] == ["run-1", "run-2"]
        assert event["silent_seconds"] == pytest.approx(61.0)

    def test_lost_event_fires_once_until_recovery(self, tools):
        module, _, _ = tools
        watchdog = module.RunnerWatchdog()
        watchdog.record_heartbeat("teamz-runner", ["job-a"], now_ms=NOW)
        assert len(watchdog.check(now_ms=NOW + 61_000)) == 1
        assert watchdog.check(now_ms=NOW + 300_000) == []
        watchdog.record_heartbeat("teamz-runner", ["job-a"], now_ms=NOW + 300_000)
        assert len(watchdog.check(now_ms=NOW + 361_000)) == 1

    def test_heartbeat_at_the_boundary_is_not_lost(self, tools):
        module, _, _ = tools
        watchdog = module.RunnerWatchdog()
        watchdog.record_heartbeat("teamz-runner", ["job-a"], now_ms=NOW)
        assert watchdog.check(now_ms=NOW + 60_000) == []

    def test_unknown_runner_produces_no_event(self, tools):
        module, _, _ = tools
        assert module.RunnerWatchdog().check(now_ms=NOW) == []


class TestFindOrphans:
    def test_live_runner_old_dispatched_runs_are_not_orphans(self, tools):
        """The seed's trap: dispatched + old alone is not orphaned while
        the runner is alive — 70+ dispatched runs were live at once."""
        module, _, _ = tools
        state = {"jobs": [
            _job("job-a", NOW - 10_000, runs=[
                _run_record("run-1", "job-a", "dispatched", NOW - 420_000),
            ]),
        ]}
        report = module.find_orphans(state, now_ms=NOW)
        assert report["runner_alive"] is True
        assert report["orphans"] == []
        assert report["orphaned_job_ids"] == []
        assert report["dispatched_job_ids"] == ["job-a"]

    def test_silent_runner_orphans_every_dispatched_run(self, tools):
        module, _, _ = tools
        state = {"jobs": [
            _job("job-a", NOW - 300_000, runs=[
                _run_record("run-1", "job-a", "dispatched", NOW - 1_320_000, stage="design"),
            ]),
            _job("job-b", NOW - 300_000, runs=[
                _run_record("run-2", "job-b", "dispatched", NOW - 600_000, stage="build"),
            ]),
        ]}
        report = module.find_orphans(state, now_ms=NOW)
        assert report["runner_alive"] is False
        assert report["runner_silent_seconds"] == pytest.approx(300.0)
        assert report["orphaned_job_ids"] == ["job-a", "job-b"]
        by_job = {o["job_id"]: o for o in report["orphans"]}
        assert by_job["job-a"]["reason"] == "runner-lost"
        assert by_job["job-a"]["run_id"] == "run-1"
        assert by_job["job-a"]["stage"] == "design"
        assert by_job["job-a"]["orphaned_seconds"] == pytest.approx(1320.0)

    def test_finished_and_failed_runs_are_never_orphans(self, tools):
        module, _, _ = tools
        state = {"jobs": [
            _job("job-a", NOW - 300_000, runs=[
                _run_record("run-1", "job-a", "dispatched", NOW - 600_000, finished_at=NOW - 500_000),
                _run_record("run-2", "job-a", "ok", NOW - 600_000, finished_at=NOW - 590_000),
                _run_record("run-3", "job-a", "failed", NOW - 600_000, finished_at=NOW - 590_000),
            ]),
        ]}
        report = module.find_orphans(state, now_ms=NOW)
        assert report["orphans"] == []
        assert report["dispatched_job_ids"] == []

    def test_null_timestamps_do_not_crash(self, tools):
        module, _, _ = tools
        state = {"jobs": [
            {"id": "job-a", "updatedAt": None, "lastRunAt": None, "runs": [
                _run_record("run-1", "job-a", "dispatched", NOW - 600_000),
            ]},
        ]}
        report = module.find_orphans(state, now_ms=NOW)
        assert report["runner_alive"] is False
        assert report["orphaned_job_ids"] == ["job-a"]

    def test_bare_list_state_is_accepted(self, tools, tmp_path):
        module, _, _ = tools
        path = _write_state(tmp_path, [
            _job("job-a", NOW - 300_000, runs=[
                _run_record("run-1", "job-a", "dispatched", NOW - 600_000),
            ]),
        ], mtime_ms=NOW - 300_000)
        state = module.load_runner_state(path)
        report = module.find_orphans(state, now_ms=NOW)
        assert report["orphaned_job_ids"] == ["job-a"]


class TestCheckOrphans:
    def test_sweep_reads_a_real_state_file(self, tools, tmp_path):
        module, _, _ = tools
        path = _write_state(tmp_path, {"jobs": [
            _job("job-a", NOW - 300_000, runs=[
                _run_record("run-1", "job-a", "dispatched", NOW - 1_320_000),
            ]),
        ]}, mtime_ms=NOW - 300_000)
        report = module.check_orphans(state_path=path, now_ms=NOW)
        assert report["ok"] is True
        assert report["state_path"] == path
        assert report["orphaned_job_ids"] == ["job-a"]

    def test_missing_file_reports_an_error(self, tools, tmp_path):
        module, _, _ = tools
        report = module.check_orphans(state_path=str(tmp_path / "absent.json"))
        assert report["ok"] is False
        assert "not found" in report["error"]

    def test_malformed_json_reports_an_error(self, tools, tmp_path):
        module, _, _ = tools
        path = tmp_path / "state.json"
        path.write_text("{not json", encoding="utf-8")
        report = module.check_orphans(state_path=str(path))
        assert report["ok"] is False
        assert "not valid JSON" in report["error"]

    def test_jobless_state_reports_an_error(self, tools, tmp_path):
        module, _, _ = tools
        path = _write_state(tmp_path, {"version": 1})
        report = module.check_orphans(state_path=str(path))
        assert report["ok"] is False
        assert "no jobs list" in report["error"]

    def test_bare_list_file_is_accepted(self, tools, tmp_path):
        module, _, _ = tools
        path = _write_state(tmp_path, [
            _job("job-a", NOW - 300_000, runs=[
                _run_record("run-1", "job-a", "dispatched", NOW - 600_000),
            ]),
        ], mtime_ms=NOW - 300_000)
        report = module.check_orphans(state_path=path, now_ms=NOW)
        assert report["orphaned_job_ids"] == ["job-a"]

    def test_env_override_selects_state_path(self, tools, tmp_path, monkeypatch):
        module, _, _ = tools
        path = _write_state(tmp_path, {"jobs": [
            _job("job-a", NOW - 300_000, runs=[
                _run_record("run-1", "job-a", "dispatched", NOW - 600_000),
            ]),
        ]}, mtime_ms=NOW - 300_000)
        monkeypatch.setenv("MEM20_TEAMZ_RUNNER_STATE", path)
        report = module.check_orphans(now_ms=NOW)
        assert report["state_path"] == path
        assert report["orphaned_job_ids"] == ["job-a"]


class TestHandler:
    def test_handler_returns_orphan_report_as_json(self, tools, tmp_path):
        module, server, _ = tools
        path = _write_state(tmp_path, {"jobs": [
            _job("job-a", NOW - 300_000, runs=[
                _run_record("run-1", "job-a", "dispatched", NOW - 600_000),
            ]),
        ]}, mtime_ms=NOW - 300_000)
        text = _run(server._check_orphans({
            "state_path": path,
            "heartbeat_timeout_seconds": 60,
        }))
        report = json.loads(text)
        assert report["orphaned_job_ids"] == ["job-a"]

    def test_handler_rejects_bad_timeout(self, tools):
        _, server, _ = tools
        text = _run(server._check_orphans({"heartbeat_timeout_seconds": 0}))
        assert json.loads(text)["ok"] is False

    def test_handler_missing_file_is_json_not_a_raise(self, tools, tmp_path):
        _, server, _ = tools
        text = _run(server._check_orphans({
            "state_path": str(tmp_path / "absent.json"),
        }))
        report = json.loads(text)
        assert report["ok"] is False


class TestDaemon:
    def test_daemon_emits_runner_lost_once(self, tools, tmp_path):
        module, _, _ = tools
        path = _write_state(tmp_path, {"jobs": [
            _job("job-a", NOW - 300_000, runs=[
                _run_record("run-1", "job-a", "dispatched", NOW - 600_000),
            ]),
        ]}, mtime_ms=NOW - 300_000)
        events: list = []
        module.run_watchdog(
            state_path=path,
            interval_seconds=0,
            heartbeat_timeout_seconds=60,
            emit=events.append,
            stop_after=2,
        )
        lost = [e for e in events if e["event"] == "runner-lost"]
        assert len(lost) == 1
        assert lost[0]["orphaned_job_ids"] == ["job-a"]

    def test_daemon_emits_nothing_while_runner_alive(self, tools, tmp_path, monkeypatch):
        module, _, _ = tools
        path = _write_state(tmp_path, {"jobs": [
            _job("job-a", NOW - 10_000, runs=[
                _run_record("run-1", "job-a", "dispatched", NOW - 420_000),
            ]),
        ]})
        # Freeze "now" at the state's frame so the runner reads as alive.
        monkeypatch.setattr(module.time, "time", lambda: NOW / 1000.0)
        events: list = []
        module.run_watchdog(
            state_path=path,
            interval_seconds=0,
            heartbeat_timeout_seconds=60,
            emit=events.append,
            stop_after=1,
        )
        assert events == []

    def test_once_cli_exit_codes(self, tools, tmp_path, capsys):
        module, _, _ = tools
        path = _write_state(tmp_path, {"jobs": [
            _job("job-a", NOW - 300_000, runs=[
                _run_record("run-1", "job-a", "dispatched", NOW - 600_000),
            ]),
        ]}, mtime_ms=NOW - 300_000)
        # State is stale relative to real wall-clock now, so orphans exist.
        assert module.main(["--once", "--state-path", path]) == 1
        out = json.loads(capsys.readouterr().out)
        assert out["orphaned_job_ids"] == ["job-a"]
