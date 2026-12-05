"""Behavioural tests for the runner-gone event hook.

Assertions run against real PIDs and real files: a live PID is the test
process itself, a dead PID is a subprocess that has genuinely exited, and
cleanup runs against a Teamz-format state file on disk.
"""

from __future__ import annotations

import json
import os
import subprocess
import sys

import pytest

from mem20_orchestration import runner_events
from mem20_orchestration.cli import main
from mem20_orchestration.runner_events import (
    JobStoreError,
    JsonLinesEventSink,
    Registry,
    RegistryError,
    RunnerGoneWatcher,
    TeamzStateFileJobStore,
    pid_alive,
)


def _dead_pid() -> int:
    """Spawn a process, wait for it to exit, return its genuinely dead PID."""
    proc = subprocess.Popen([sys.executable, "-c", "pass"])
    proc.wait()
    assert proc.returncode == 0
    assert not pid_alive(proc.pid)
    return proc.pid


def _teamz_state(path, jobs) -> None:
    path.write_text(json.dumps(jobs), encoding="utf-8")


class TestPidAlive:
    def test_live_pid_is_alive(self):
        assert pid_alive(os.getpid())

    def test_dead_pid_is_not_alive(self):
        assert not pid_alive(_dead_pid())

    def test_none_and_bad_pids_are_not_alive(self):
        assert not pid_alive(None)
        assert not pid_alive(0)
        assert not pid_alive(-5)
        assert not pid_alive("123")


class TestRegistry:
    def test_register_issues_key_and_persists(self, tmp_path):
        reg = Registry(tmp_path / "runners.json")
        record = reg.register("runner-a", pid=os.getpid())
        assert record.runner_id == "runner-a"
        assert record.pid == os.getpid()
        assert record.heartbeat_key
        assert record.host
        reloaded = Registry(tmp_path / "runners.json")
        assert reloaded.get("runner-a").heartbeat_key == record.heartbeat_key

    def test_register_defaults_pid_to_none(self, tmp_path):
        reg = Registry(tmp_path / "runners.json")
        record = reg.register("runner-b")
        assert record.pid is None

    def test_register_rejects_duplicate(self, tmp_path):
        reg = Registry(tmp_path / "runners.json")
        reg.register("runner-a")
        with pytest.raises(RegistryError):
            reg.register("runner-a")

    def test_register_rejects_bad_pid(self, tmp_path):
        reg = Registry(tmp_path / "runners.json")
        with pytest.raises(RegistryError):
            reg.register("runner-a", pid=0)
        with pytest.raises(RegistryError):
            reg.register("runner-a", pid="12")

    def test_heartbeat_updates_with_right_key(self, tmp_path):
        reg = Registry(tmp_path / "runners.json")
        record = reg.register("runner-a", now=1000.0)
        updated = reg.heartbeat("runner-a", record.heartbeat_key, now=2000.0)
        assert updated.last_heartbeat == 2000.0

    def test_heartbeat_rejects_wrong_key(self, tmp_path):
        reg = Registry(tmp_path / "runners.json")
        reg.register("runner-a", now=1000.0)
        with pytest.raises(RegistryError):
            reg.heartbeat("runner-a", "wrong-key", now=2000.0)
        assert reg.get("runner-a").last_heartbeat == 1000.0

    def test_heartbeat_unknown_runner_rejected(self, tmp_path):
        reg = Registry(tmp_path / "runners.json")
        with pytest.raises(RegistryError):
            reg.heartbeat("nope", "key")

    def test_assign_job_tracks_jobs(self, tmp_path):
        reg = Registry(tmp_path / "runners.json")
        reg.register("runner-a")
        reg.assign_job("runner-a", "job-1")
        reg.assign_job("runner-a", "job-1")
        assert reg.get("runner-a").jobs == ["job-1"]

    def test_deregister_removes(self, tmp_path):
        reg = Registry(tmp_path / "runners.json")
        reg.register("runner-a")
        assert reg.deregister("runner-a") is True
        assert reg.deregister("runner-a") is False
        assert reg.get("runner-a") is None

    def test_corrupt_registry_rejected(self, tmp_path):
        path = tmp_path / "runners.json"
        path.write_text("{not json", encoding="utf-8")
        with pytest.raises(RegistryError):
            Registry(path)


class TestWatcher:
    def test_live_pid_not_flagged(self, tmp_path):
        reg = Registry(tmp_path / "runners.json")
        reg.register("alive", pid=os.getpid())
        watcher = RunnerGoneWatcher(reg)
        assert watcher.check_once() == []
        assert reg.get("alive") is not None

    def test_dead_pid_emits_runner_gone_and_deregisters(self, tmp_path):
        reg = Registry(tmp_path / "runners.json")
        reg.register("dead", pid=_dead_pid())
        events_path = tmp_path / "events.jsonl"
        watcher = RunnerGoneWatcher(reg, event_sink=JsonLinesEventSink(events_path))
        events = watcher.check_once()
        assert len(events) == 1
        event = events[0]
        assert event.type == "runner-gone"
        assert event.runner_id == "dead"
        assert event.reason == "pid-dead"
        assert reg.get("dead") is None
        assert watcher.check_once() == []
        written = json.loads(events_path.read_text(encoding="utf-8").strip())
        assert written["type"] == "runner-gone"
        assert written["runner_id"] == "dead"

    def test_dead_pid_cleans_up_dispatched_jobs(self, tmp_path):
        state_path = tmp_path / "state.json"
        _teamz_state(
            state_path,
            [
                {
                    "id": "job-1",
                    "status": "dispatched",
                    "currentStageIndex": 1,
                    "cyclesCompleted": 0,
                },
                {
                    "id": "job-2",
                    "status": "completed",
                    "currentStageIndex": 3,
                    "cyclesCompleted": 2,
                },
                {
                    "id": "job-3",
                    "status": "dispatched",
                    "currentStageIndex": 0,
                    "cyclesCompleted": 0,
                },
            ],
        )
        reg = Registry(tmp_path / "runners.json")
        reg.register("dead", pid=_dead_pid())
        reg.assign_job("dead", "job-1")
        reg.assign_job("dead", "job-2")
        watcher = RunnerGoneWatcher(reg, job_store=TeamzStateFileJobStore(state_path))
        events = watcher.check_once()
        assert events[0].jobs_cleaned == ["job-1"]
        jobs = json.loads(state_path.read_text(encoding="utf-8"))
        by_id = {j["id"]: j for j in jobs}
        assert by_id["job-1"]["status"] == "failed"
        assert "orphaned" in by_id["job-1"]["error"]
        assert "dead" in by_id["job-1"]["error"]
        assert by_id["job-1"]["failed_at"]
        assert by_id["job-2"]["status"] == "completed"
        assert by_id["job-3"]["status"] == "dispatched"

    def test_remote_runner_with_stale_heartbeat_is_gone(self, tmp_path):
        reg = Registry(tmp_path / "runners.json")
        reg.register("remote", pid=None, host="some-other-host", now=1000.0)
        watcher = RunnerGoneWatcher(
            reg, heartbeat_timeout_seconds=120.0, local_hostname="this-host"
        )
        events = watcher.check_once(now=1000.0 + 121.0)
        assert len(events) == 1
        assert events[0].reason == "heartbeat-stale"

    def test_remote_runner_with_fresh_heartbeat_survives(self, tmp_path):
        reg = Registry(tmp_path / "runners.json")
        reg.register("remote", pid=None, host="some-other-host", now=1000.0)
        watcher = RunnerGoneWatcher(
            reg, heartbeat_timeout_seconds=120.0, local_hostname="this-host"
        )
        assert watcher.check_once(now=1000.0 + 60.0) == []

    def test_no_job_store_records_cleanup_skipped(self, tmp_path):
        reg = Registry(tmp_path / "runners.json")
        reg.register("dead", pid=_dead_pid())
        reg.assign_job("dead", "job-1")
        watcher = RunnerGoneWatcher(reg, job_store=None)
        events = watcher.check_once()
        assert events[0].jobs_cleaned == []
        assert events[0].cleanup_skipped is not None
        assert "no job store" in events[0].cleanup_skipped

    def test_unreadable_state_file_records_cleanup_error(self, tmp_path):
        reg = Registry(tmp_path / "runners.json")
        reg.register("dead", pid=_dead_pid())
        reg.assign_job("dead", "job-1")
        watcher = RunnerGoneWatcher(
            reg, job_store=TeamzStateFileJobStore(tmp_path / "missing.json")
        )
        events = watcher.check_once()
        assert events[0].cleanup_error is not None
        assert events[0].jobs_cleaned == []

    def test_watch_runs_bounded_passes(self, tmp_path):
        reg = Registry(tmp_path / "runners.json")
        reg.register("alive", pid=os.getpid())
        watcher = RunnerGoneWatcher(reg)
        assert (
            watcher.watch(interval_seconds=0, max_passes=3, sleep=lambda s: None) == 0
        )


class TestJobStore:
    def test_cleanup_with_no_jobs_is_noop(self, tmp_path):
        state_path = tmp_path / "state.json"
        _teamz_state(state_path, [{"id": "job-1", "status": "dispatched"}])
        store = TeamzStateFileJobStore(state_path)
        assert store.cleanup_runner_jobs("r", [], "pid-dead") == []
        assert (
            json.loads(state_path.read_text(encoding="utf-8"))[0]["status"]
            == "dispatched"
        )

    def test_cleanup_rejects_non_list_state(self, tmp_path):
        state_path = tmp_path / "state.json"
        state_path.write_text(json.dumps({"not": "a list"}), encoding="utf-8")
        store = TeamzStateFileJobStore(state_path)
        with pytest.raises(JobStoreError):
            store.cleanup_runner_jobs("r", ["job-1"], "pid-dead")


class TestRegisterDescriptors:
    def test_register_returns_three_tools(self, tmp_path):
        tools = runner_events.register(
            tmp_path / "runners.json",
            state_path=tmp_path / "state.json",
            events_path=tmp_path / "events.jsonl",
        )
        assert [t["name"] for t in tools] == [
            "runner_register",
            "runner_heartbeat",
            "runner_check_gone",
        ]

    def test_tool_handlers_roundtrip(self, tmp_path):
        _teamz_state(tmp_path / "state.json", [{"id": "job-1", "status": "dispatched"}])
        tools = runner_events.register(
            tmp_path / "runners.json",
            state_path=tmp_path / "state.json",
            events_path=tmp_path / "events.jsonl",
        )
        by_name = {t["name"]: t["handler"] for t in tools}
        registered = by_name["runner_register"]({"runner_id": "r1", "pid": _dead_pid()})
        key = registered["registered"]["heartbeat_key"]
        assert (
            by_name["runner_heartbeat"]({"runner_id": "r1", "heartbeat_key": key})[
                "runner_id"
            ]
            == "r1"
        )
        result = by_name["runner_check_gone"]({})
        assert len(result["events"]) == 1
        assert result["events"][0]["type"] == "runner-gone"


class TestCLI:
    def test_runner_gone_check_no_events(self, tmp_path, capsys):
        reg_path = tmp_path / "runners.json"
        reg = Registry(reg_path)
        reg.register("alive", pid=os.getpid())
        assert main(["runner-gone", "--registry", str(reg_path), "check"]) == 0
        assert "runner-gone" not in capsys.readouterr().out

    def test_runner_gone_check_dead_runner(self, tmp_path, capsys):
        reg_path = tmp_path / "runners.json"
        reg = Registry(reg_path)
        reg.register("dead", pid=_dead_pid())
        assert (
            main(
                [
                    "runner-gone",
                    "--registry",
                    str(reg_path),
                    "--events",
                    str(tmp_path / "events.jsonl"),
                    "check",
                ]
            )
            == 0
        )
        out = capsys.readouterr().out
        assert "runner-gone" in out
        assert "dead" in out

    def test_runner_gone_register_and_heartbeat(self, tmp_path, capsys):
        reg_path = tmp_path / "runners.json"
        assert (
            main(
                [
                    "runner-gone",
                    "--registry",
                    str(reg_path),
                    "register",
                    "cli-runner",
                    "--pid",
                    str(os.getpid()),
                ]
            )
            == 0
        )
        record = Registry(reg_path).get("cli-runner")
        assert (
            main(
                [
                    "runner-gone",
                    "--registry",
                    str(reg_path),
                    "heartbeat",
                    "cli-runner",
                    "--key",
                    record.heartbeat_key,
                ]
            )
            == 0
        )
        assert "heartbeat" in capsys.readouterr().out.lower()

    def test_runner_gone_check_empty_registry_is_ok(self, tmp_path):
        assert (
            main(["runner-gone", "--registry", str(tmp_path / "nope.json"), "check"])
            == 0
        )
