"""Tests for the runner heartbeat sweeper (Dreamz: runner-heartbeat-sweeper).

Every test builds a real runner state file in the tmp dir (same shape as
/var/lib/teamz-runner/state.json: RunnerState with ProductJob/StageRun
records) and runs the real sweep against it — no mocks of the sweep logic
itself. ``now_ms`` is pinned so ages are deterministic.
"""

import json
import os

import pytest

from mem20ops import cli, runner_sweeper
from mem20ops.runner_sweeper import SweeperError

NOW_MS = 1796366400000  # 2026-12-04 05:00 MST
NOW_S = NOW_MS // 1000
MIN = 60000


def make_run(
    run_id="run-1",
    status="dispatched",
    started_at=NOW_MS - 130 * MIN,
    stage="design",
    agent="agent-x",
    **extra,
):
    run = {
        "id": run_id,
        "jobId": "job-1",
        "stage": stage,
        "agentId": agent,
        "prompt": "do the thing",
        "status": status,
        "output": None,
        "conversationId": "chan-1",
        "messageId": None,
        "startedAt": started_at,
        "finishedAt": None,
        "blockedReason": None,
        "approvalId": None,
        "kind": "prompt",
    }
    run.update(extra)
    return run


def make_job(job_id="job-1", runs=(), status="active", current_stage=0, **extra):
    job = {
        "id": job_id,
        "name": f"job {job_id}",
        "description": "",
        "channelId": "chan-1",
        "managerAgentId": None,
        "stages": [{"stage": "design", "agentId": "agent-x"}],
        "currentStageIndex": current_stage,
        "status": status,
        "schedule": {"kind": "interval", "everyMs": 60000},
        "enabled": True,
        "lastRunAt": None,
        "runs": list(runs),
        "createdAt": NOW_MS - 10**7,
        "updatedAt": NOW_MS - 10**7,
        "cyclesCompleted": 0,
        "lastResetAt": None,
    }
    job.update(extra)
    return job


def make_state(jobs):
    return {
        "version": 1,
        "agents": [],
        "jobs": list(jobs),
        "triggers": [],
        "approvals": [],
        "cronJobs": [],
        "channelMessages": [],
        "rateLimitRescues": [],
        "rateLimitBackoff": {},
        "strandedSweeps": {},
        "triageRecovery": {},
        "unassignedNeeds": [],
        "supervisorQueue": [],
        "judgmentCalls": {},
    }


def write_state(tmp_path, state, mtime_s=NOW_S):
    path = tmp_path / "state.json"
    path.write_text(json.dumps(state, indent=2) + "\n", encoding="utf-8")
    os.utime(path, (mtime_s, mtime_s))
    return path


def read_state(path):
    return json.loads(path.read_text(encoding="utf-8"))


def alive(monkeypatch, value):
    monkeypatch.setattr(runner_sweeper, "check_runner_alive", lambda service: value)


def test_stale_dispatched_run_is_failed_and_tagged(tmp_path, monkeypatch):
    alive(monkeypatch, True)
    job = make_job(runs=[make_run(started_at=NOW_MS - 130 * MIN)])
    path = write_state(tmp_path, make_state([job]))
    report = runner_sweeper.sweep(path, now_ms=NOW_MS, no_audit_log=True)

    assert report["swept_count"] == 1
    assert report["written"] is True
    assert report["mode"] == "stale-backstop"
    run = read_state(path)["jobs"][0]["runs"][0]
    assert run["status"] == "failed"
    assert run["output"].startswith('orphaned: still "dispatched" after 130 min')
    assert "the runner that started it is gone" in run["output"]
    assert run["finishedAt"] == NOW_MS
    swept_job = read_state(path)["jobs"][0]
    assert swept_job["updatedAt"] == NOW_MS
    # The failure path never advances the stage or touches the job status.
    assert swept_job["currentStageIndex"] == 0
    assert swept_job["status"] == "active"


def test_fresh_dispatched_run_is_untouched(tmp_path, monkeypatch):
    alive(monkeypatch, True)
    job = make_job(runs=[make_run(started_at=NOW_MS - 10 * MIN)])
    path = write_state(tmp_path, make_state([job]))
    before = path.read_bytes()
    report = runner_sweeper.sweep(path, now_ms=NOW_MS, no_audit_log=True)

    assert report["swept_count"] == 0
    assert report["written"] is False
    assert path.read_bytes() == before


def test_already_failed_run_is_untouched(tmp_path, monkeypatch):
    alive(monkeypatch, True)
    job = make_job(
        runs=[make_run(status="failed", output="boom", started_at=NOW_MS - 200 * MIN)]
    )
    job["runs"][0]["finishedAt"] = NOW_MS - 190 * MIN
    path = write_state(tmp_path, make_state([job]))
    report = runner_sweeper.sweep(path, now_ms=NOW_MS, no_audit_log=True)

    assert report["swept_count"] == 0
    run = read_state(path)["jobs"][0]["runs"][0]
    assert run["status"] == "failed"
    assert run["output"] == "boom"


def test_already_ok_and_blocked_runs_are_untouched(tmp_path, monkeypatch):
    alive(monkeypatch, True)
    runs = [
        make_run("run-ok", status="ok", output="done", started_at=NOW_MS - 200 * MIN),
        make_run("run-blocked", status="blocked", started_at=NOW_MS - 200 * MIN),
    ]
    path = write_state(tmp_path, make_state([make_job(runs=runs)]))
    report = runner_sweeper.sweep(path, now_ms=NOW_MS, no_audit_log=True)

    assert report["swept_count"] == 0
    after = read_state(path)["jobs"][0]["runs"]
    assert [r["status"] for r in after] == ["ok", "blocked"]


def test_dry_run_changes_nothing(tmp_path, monkeypatch):
    alive(monkeypatch, True)
    job = make_job(runs=[make_run(started_at=NOW_MS - 130 * MIN)])
    path = write_state(tmp_path, make_state([job]))
    before = path.read_bytes()
    report = runner_sweeper.sweep(path, now_ms=NOW_MS, dry_run=True)

    assert report["dry_run"] is True
    assert report["swept_count"] == 1
    assert report["written"] is False
    assert path.read_bytes() == before
    assert not (tmp_path / runner_sweeper.AUDIT_FILENAME).exists()


def test_dead_runner_sweeps_young_run(tmp_path, monkeypatch):
    alive(monkeypatch, False)
    job = make_job(runs=[make_run(started_at=NOW_MS - 2 * MIN)])
    # State quiet for 600s (> default dead_after_seconds=300) + service dead.
    path = write_state(tmp_path, make_state([job]), mtime_s=NOW_S - 600)
    report = runner_sweeper.sweep(path, now_ms=NOW_MS, no_audit_log=True)

    assert report["mode"] == "dead-runner"
    assert report["swept_count"] == 1
    run = read_state(path)["jobs"][0]["runs"][0]
    assert run["status"] == "failed"
    assert run["output"].startswith('orphaned: still "dispatched" after 2 min')


def test_dead_runner_refused_when_state_fresh(tmp_path, monkeypatch):
    alive(monkeypatch, False)
    job = make_job(runs=[make_run(started_at=NOW_MS - 2 * MIN)])
    path = write_state(tmp_path, make_state([job]), mtime_s=NOW_S)
    report = runner_sweeper.sweep(path, now_ms=NOW_MS, no_audit_log=True)

    # Service says dead but the state was just written — a tick may still be
    # in flight, so only the conservative threshold applies.
    assert report["mode"] == "stale-backstop"
    assert report["swept_count"] == 0


def test_unknown_liveness_uses_stale_threshold_only(tmp_path):
    job = make_job(
        runs=[
            make_run("run-young", started_at=NOW_MS - 10 * MIN),
            make_run("run-old", started_at=NOW_MS - 130 * MIN),
        ]
    )
    path = write_state(tmp_path, make_state([job]))
    report = runner_sweeper.sweep(
        path, now_ms=NOW_MS, check_service=False, no_audit_log=True
    )

    assert report["runner_alive"] is None
    assert report["mode"] == "stale-backstop"
    assert [r["run_id"] for r in report["swept"]] == ["run-old"]


def test_run_missing_started_at_is_skipped_and_reported(tmp_path, monkeypatch):
    alive(monkeypatch, True)
    bad = make_run("run-bad", started_at=NOW_MS - 130 * MIN)
    del bad["startedAt"]
    good = make_run("run-good", started_at=NOW_MS - 130 * MIN)
    path = write_state(tmp_path, make_state([make_job(runs=[bad, good])]))
    report = runner_sweeper.sweep(path, now_ms=NOW_MS, no_audit_log=True)

    assert report["swept_count"] == 1
    assert [r["run_id"] for r in report["swept"]] == ["run-good"]
    assert len(report["skipped_invalid"]) == 1
    assert report["skipped_invalid"][0]["run_id"] == "run-bad"
    runs = read_state(path)["jobs"][0]["runs"]
    assert runs[0]["status"] == "dispatched"  # never guessed at
    assert runs[1]["status"] == "failed"


def test_future_started_at_is_skipped(tmp_path, monkeypatch):
    alive(monkeypatch, True)
    job = make_job(runs=[make_run(started_at=NOW_MS + 5 * MIN)])
    path = write_state(tmp_path, make_state([job]))
    report = runner_sweeper.sweep(path, now_ms=NOW_MS, no_audit_log=True)

    assert report["swept_count"] == 0
    assert len(report["skipped_invalid"]) == 1
    assert "future" in report["skipped_invalid"][0]["reason"]


def test_malformed_state_is_error_and_untouched(tmp_path):
    path = tmp_path / "state.json"
    path.write_text("{not json", encoding="utf-8")
    before = path.read_bytes()
    with pytest.raises(SweeperError):
        runner_sweeper.sweep(path, now_ms=NOW_MS, check_service=False)
    assert path.read_bytes() == before

    path.write_text(json.dumps({"version": 1}), encoding="utf-8")
    with pytest.raises(SweeperError):
        runner_sweeper.sweep(path, now_ms=NOW_MS, check_service=False)


def test_missing_state_file_is_error(tmp_path):
    with pytest.raises(SweeperError):
        runner_sweeper.sweep(
            tmp_path / "absent.json", now_ms=NOW_MS, check_service=False
        )


def test_audit_log_records_swept_runs(tmp_path, monkeypatch):
    alive(monkeypatch, True)
    job = make_job(runs=[make_run(started_at=NOW_MS - 130 * MIN)])
    path = write_state(tmp_path, make_state([job]))
    report = runner_sweeper.sweep(path, now_ms=NOW_MS)

    audit_path = tmp_path / runner_sweeper.AUDIT_FILENAME
    assert report["audit_written"] is True
    assert report["audit_log"] == str(audit_path)
    lines = [
        json.loads(line) for line in audit_path.read_text(encoding="utf-8").splitlines()
    ]
    assert [line["type"] for line in lines] == ["run_swept", "sweep-summary"]
    assert lines[0]["run_id"] == "run-1"
    assert lines[0]["job_id"] == "job-1"
    assert lines[0]["age_min"] == 130
    assert lines[0]["mode"] == "stale-backstop"
    assert lines[1]["swept_count"] == 1
    assert lines[1]["swept_run_ids"] == ["run-1"]


def test_no_audit_log_writes_nothing(tmp_path, monkeypatch):
    alive(monkeypatch, True)
    job = make_job(runs=[make_run(started_at=NOW_MS - 130 * MIN)])
    path = write_state(tmp_path, make_state([job]))
    report = runner_sweeper.sweep(path, now_ms=NOW_MS, no_audit_log=True)

    assert report["audit_written"] is False
    assert not (tmp_path / runner_sweeper.AUDIT_FILENAME).exists()


def test_write_if_unchanged_refuses_changed_file(tmp_path):
    path = write_state(tmp_path, make_state([make_job()]))
    state, stat = runner_sweeper.load_state(path)
    path.write_text(
        json.dumps(make_state([make_job(job_id="job-2")]), indent=2) + "\n",
        encoding="utf-8",
    )
    assert runner_sweeper.write_if_unchanged(path, state, stat) is False
    assert read_state(path)["jobs"][0]["id"] == "job-2"


def test_deferred_when_state_changes_underfoot(tmp_path, monkeypatch):
    alive(monkeypatch, True)
    job = make_job(runs=[make_run(started_at=NOW_MS - 130 * MIN)])
    path = write_state(tmp_path, make_state([job]))
    before = path.read_bytes()
    monkeypatch.setattr(runner_sweeper, "write_if_unchanged", lambda *args: False)
    report = runner_sweeper.sweep(path, now_ms=NOW_MS, no_audit_log=True)

    assert report["deferred"] is True
    assert report["swept_count"] == 0
    assert report["written"] is False
    assert path.read_bytes() == before


def test_sweep_preserves_unrelated_state(tmp_path, monkeypatch):
    alive(monkeypatch, True)
    stale = make_run("run-stale", started_at=NOW_MS - 130 * MIN)
    fresh = make_run("run-fresh", started_at=NOW_MS - 10 * MIN)
    other = make_job("job-2", runs=[make_run("run-other", started_at=NOW_MS - 5 * MIN)])
    other["runs"][0]["jobId"] = "job-2"
    state = make_state([make_job(runs=[stale, fresh]), other])
    state["approvals"] = [
        {
            "id": "appr-1",
            "jobId": "job-1",
            "stage": "design",
            "status": "approved",
            "requestedAt": NOW_MS - 1000,
            "decidedAt": NOW_MS - 900,
            "consumedAt": None,
            "expiredAt": None,
        }
    ]
    path = write_state(tmp_path, state)
    before = read_state(path)
    report = runner_sweeper.sweep(path, now_ms=NOW_MS, no_audit_log=True)

    assert report["swept_count"] == 1
    after = read_state(path)
    assert after["approvals"] == before["approvals"]
    assert after["jobs"][1] == before["jobs"][1]
    assert after["jobs"][0]["runs"][1] == before["jobs"][0]["runs"][1]
    changed_run = after["jobs"][0]["runs"][0]
    assert changed_run["status"] == "failed"
    assert changed_run["agentId"] == before["jobs"][0]["runs"][0]["agentId"]
    assert changed_run["prompt"] == before["jobs"][0]["runs"][0]["prompt"]
    assert changed_run["startedAt"] == before["jobs"][0]["runs"][0]["startedAt"]
    assert after["jobs"][0]["updatedAt"] == NOW_MS
    assert before["jobs"][0]["updatedAt"] != NOW_MS


def test_gated_approval_is_not_consumed(tmp_path, monkeypatch):
    alive(monkeypatch, True)
    run = make_run(started_at=NOW_MS - 130 * MIN)
    run["approvalId"] = "appr-1"
    state = make_state([make_job(runs=[run])])
    state["approvals"] = [
        {
            "id": "appr-1",
            "jobId": "job-1",
            "stage": "design",
            "status": "approved",
            "requestedAt": NOW_MS - 1000,
            "decidedAt": NOW_MS - 900,
            "consumedAt": None,
            "expiredAt": None,
        }
    ]
    path = write_state(tmp_path, state)
    runner_sweeper.sweep(path, now_ms=NOW_MS, no_audit_log=True)

    assert read_state(path)["approvals"][0]["consumedAt"] is None


def test_check_runner_alive_maps_systemd_states():
    def fake_run(states):
        def _run(cmd, **kwargs):
            class Proc:
                returncode = 0
                stdout = states.pop(0) + "\n"

            return Proc()

        return _run

    run = fake_run(["active", "activating", "inactive", "failed", "deactivating", ""])
    assert runner_sweeper.check_runner_alive("teamz-runner", _run=run) is True
    assert runner_sweeper.check_runner_alive("teamz-runner", _run=run) is True
    assert runner_sweeper.check_runner_alive("teamz-runner", _run=run) is False
    assert runner_sweeper.check_runner_alive("teamz-runner", _run=run) is False
    assert runner_sweeper.check_runner_alive("teamz-runner", _run=run) is False
    assert runner_sweeper.check_runner_alive("teamz-runner", _run=run) is None

    def missing(_cmd, **_kwargs):
        raise FileNotFoundError("no systemctl")

    assert runner_sweeper.check_runner_alive("teamz-runner", _run=missing) is None


def test_cli_runner_sweep_dry_run_json(tmp_path, capsys):
    job = make_job(runs=[make_run(started_at=NOW_MS - 130 * MIN)])
    path = write_state(tmp_path, make_state([job]))
    code = cli.main(
        [
            "--json",
            "runner-sweep",
            "--state",
            str(path),
            "--dry-run",
            "--no-service-check",
            "--no-audit-log",
        ]
    )
    captured = capsys.readouterr()

    assert code == cli.EXIT_OK
    payload = json.loads(captured.out)
    assert payload["swept_count"] == 1
    assert payload["dry_run"] is True
    assert payload["written"] is False
    assert read_state(path)["jobs"][0]["runs"][0]["status"] == "dispatched"


def test_cli_runner_sweep_real_run(tmp_path, capsys):
    job = make_job(runs=[make_run(started_at=NOW_MS - 130 * MIN)])
    path = write_state(tmp_path, make_state([job]))
    code = cli.main(["runner-sweep", "--state", str(path), "--no-service-check"])
    captured = capsys.readouterr()

    assert code == cli.EXIT_OK
    assert "failed job job-1 / design run run-1 (" in captured.out
    assert "min old, agent agent-x" in captured.out
    assert read_state(path)["jobs"][0]["runs"][0]["status"] == "failed"
    assert (tmp_path / runner_sweeper.AUDIT_FILENAME).exists()


def test_cli_missing_state_returns_fail(capsys):
    code = cli.main(
        ["runner-sweep", "--state", "/nonexistent/state.json", "--no-service-check"]
    )
    assert code == cli.EXIT_FAIL
    assert "not found" in capsys.readouterr().err


def test_cli_zero_stale_threshold_returns_fail(tmp_path, capsys):
    job = make_job(runs=[make_run()])
    path = write_state(tmp_path, make_state([job]))
    code = cli.main(
        [
            "runner-sweep",
            "--state",
            str(path),
            "--stale-after-minutes",
            "0",
            "--no-service-check",
        ]
    )
    assert code == cli.EXIT_FAIL
