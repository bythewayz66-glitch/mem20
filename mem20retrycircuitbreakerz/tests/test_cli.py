"""CLI tests for mem20retrycircuitbreakerz.

Drives the real ``python -m mem20retrycircuitbreakerz`` entry point in a
subprocess against throwaway state files, so the exit codes a runner would
gate on are verified end to end.
"""

from __future__ import annotations

import json
import os
import subprocess
import sys
from pathlib import Path

import pytest

_PROJECT_ROOT = Path(__file__).resolve().parent.parent


@pytest.fixture()
def cli_env(tmp_path):
    return tmp_path


def _run_with_env(cli_env, *args):
    env = dict(os.environ)
    env["MEM20_RETRY_BREAKER_STATE_PATH"] = str(cli_env / "state.json")
    env["MEM20_RETRY_BREAKER_EVENTS_PATH"] = str(cli_env / "events.jsonl")
    env["PYTHONPATH"] = str(_PROJECT_ROOT)
    return subprocess.run(
        [sys.executable, "-m", "mem20retrycircuitbreakerz", *args],
        capture_output=True,
        text=True,
        env=env,
        check=False,
    )


def test_should_retry_exit_codes(cli_env):
    ok = _run_with_env(cli_env, "should-retry", "--job", "job-1", "--stage", "design")
    assert ok.returncode == 0
    assert json.loads(ok.stdout)["should_retry"] is True

    for _ in range(3):
        failed = _run_with_env(
            cli_env, "record-failure", "--job", "job-1", "--stage", "design", "--error", "boom"
        )
        assert failed.returncode == 0
    halted = _run_with_env(cli_env, "should-retry", "--job", "job-1", "--stage", "design")
    assert halted.returncode == 3
    assert json.loads(halted.stdout)["should_retry"] is False

    reset = _run_with_env(cli_env, "reset", "--job", "job-1", "--stage", "design", "--reason", "fixed")
    assert reset.returncode == 0
    assert json.loads(reset.stdout)["reset"] is True
    ok_again = _run_with_env(cli_env, "should-retry", "--job", "job-1", "--stage", "design")
    assert ok_again.returncode == 0


def test_status_and_events_commands(cli_env):
    _run_with_env(cli_env, "record-failure", "--job", "job-1", "--stage", "design")
    status = _run_with_env(cli_env, "status")
    assert status.returncode == 0
    assert json.loads(status.stdout)["tracked_keys"] == 1
    events = _run_with_env(cli_env, "events")
    assert events.returncode == 0
    assert json.loads(events.stdout) == []


def test_record_failure_reports_trip(cli_env):
    for _ in range(2):
        _run_with_env(cli_env, "record-failure", "--job", "job-1", "--stage", "design")
    third = _run_with_env(cli_env, "record-failure", "--job", "job-1", "--stage", "design")
    assert third.returncode == 0
    payload = json.loads(third.stdout)
    assert payload["tripped"] is True
    assert payload["event"]["type"] == "intervention-required"
