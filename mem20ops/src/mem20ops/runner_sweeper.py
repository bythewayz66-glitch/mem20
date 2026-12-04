"""Sweep orphaned dispatched runs out of the Teamz runner state file.

Dreamz invention ``runner-heartbeat-sweeper`` (dream-20261204-035002-cfff01):
jobs get stuck in ``dispatched`` when the runner that started them disappears,
and the runner skips any job with a dispatched run, so the job is skipped
forever. This module fails those runs so the stage can retry.

Ground facts (read from the Teamz runner source, not assumed):

* The job store is ``/var/lib/teamz-runner/state.json`` — a ``RunnerState``
  object whose ``jobs`` list holds ``ProductJob`` records; each job's ``runs``
  list holds ``StageRun`` records with ``status`` in ``dispatched`` / ``ok`` /
  ``failed`` / ``blocked``, a ``startedAt`` epoch-ms timestamp, a ``finishedAt``
  epoch-ms timestamp (null while dispatched), and an ``output`` string (null
  while dispatched). See ``teamz/src/lib/jobs.ts``.
* The runner records NO heartbeat anywhere — no per-runner heartbeat field,
  no last-seen timestamp. Runner liveness is therefore derived from what
  actually exists: the ``teamz-runner`` systemd service state on the host,
  plus how long the state file has been quiet (the runner checkpoint-saves
  after every dispatch and merge-saves at tick end when jobs fired).
* The runner already has an in-process reaper (``teamz/scripts/runner-rhythm.ts``,
  ``reapOrphanedRuns``, ``ORPHAN_RUN_MAX_AGE_MS = 2h``) that fails dispatched
  runs older than two hours on every tick and reaps every dispatched run at
  boot. This sweeper is the out-of-band backstop for the case the in-process
  reaper cannot cover: the runner process itself is dead, so no tick runs and
  no boot reaper fires until somebody restarts it. It deliberately does NOT
  park the job or send it to Dreamz — that decision belongs to the live
  runner on its next tick (see ``processDueWithRhythm``).
* Threshold evidence: the runner's own orphan bound is 2h
  ("No stage legitimately stays ``dispatched`` this long (dispatch budget
  330s, slot waits < 1h)"), and a single dispatch may take up to
  ``DISPATCH_TIMEOUT_MS = 600_000`` (10 min). A 5-minute threshold — the
  dream's example number — would false-positive on legitimate slow
  dispatches, so the default stale threshold is 120 minutes, matching the
  runner's own bound. When the runner is confirmed dead, any age qualifies:
  nothing can be in flight in a process that is not running (the same
  reasoning as the runner's boot reaper, which uses min age 0).

Sweep rules
-----------
* Dead-runner mode: the systemd service is not active AND the state file has
  been quiet for at least ``dead_after_seconds`` — every ``dispatched`` run
  is an orphan, whatever its age.
* Stale-backstop mode (runner alive, or liveness unknown because there is no
  systemd on this host): only ``dispatched`` runs older than
  ``stale_after_minutes`` qualify.
* The transition mirrors the runner's own ``completeStageRun`` failure path
  exactly: run ``status`` -> ``failed``, ``output`` set to the ``orphaned:``
  note (same wording as the in-process reaper, so the fleet log tells one
  story), ``finishedAt`` set to now, job ``updatedAt`` set to now. The job
  status, stage index and approval are untouched — a failed run does not
  consume a gated stage's approval and the stage does not advance, so the
  next tick retries the same stage.
* Runs with a missing or non-numeric ``startedAt`` are never swept; they are
  reported as ``skipped_invalid``. Runs dated in the future (clock skew) are
  never swept either.
* Write safety: the state is re-read immediately before writing, decisions
  are re-applied only to runs still ``dispatched`` with the same
  ``startedAt``, and the write is aborted (then retried once) if the file
  changed underfoot — the runner merge-saves on overlapping ticks, so a
  blind overwrite could clobber a run that just completed. The write itself
  is atomic (temp file + rename), in the runner's own format
  (``json.dumps(state, indent=2) + "\\n"``).
* Every sweep appends a JSONL audit record per swept run plus a summary
  record (default ``runner-heartbeat-sweeper-audit.jsonl`` next to the state
  file). ``--dry-run`` changes nothing on disk and writes no audit log.
* No MCP tool is exposed for this: failing runs is a destructive ops action
  that belongs to cron/systemd only. The read-only ``check-orphans`` MCP
  tool from the sibling ``orphan-runner-detector`` invention is the
  detection surface; this module is the sweep that acts on it.
"""

from __future__ import annotations

import json
import os
import subprocess
import sys
import time
from pathlib import Path
from typing import Any

DEFAULT_STATE_PATH = "/var/lib/teamz-runner/state.json"
DEFAULT_RUNNER_SERVICE = "teamz-runner"
# Matches the runner's own ORPHAN_RUN_MAX_AGE_MS (teamz/scripts/runner-rhythm.ts).
DEFAULT_STALE_AFTER_MINUTES = 120
DEFAULT_DEAD_AFTER_SECONDS = 300
AUDIT_FILENAME = "runner-heartbeat-sweeper-audit.jsonl"
ORPHAN_OUTPUT_TEMPLATE = (
    'orphaned: still "dispatched" after {age_min} min — '
    "the runner that started it is gone; failed so the stage retries"
)


class SweeperError(RuntimeError):
    """The sweep could not run safely or its evidence trail could not be written."""


def _is_number(value: Any) -> bool:
    return isinstance(value, (int, float)) and not isinstance(value, bool)


def load_state(path: str | Path) -> tuple[dict[str, Any], os.stat_result]:
    """Load and strictly validate a runner state file.

    Returns the parsed state and the file's stat (for the write guard).
    Raises SweeperError on a missing, unparsable, or wrong-shaped file —
    never sweep a state file whose shape is not understood.
    """
    path = Path(path)
    try:
        raw = path.read_text(encoding="utf-8")
    except FileNotFoundError:
        raise SweeperError(f"runner state file not found: {path}") from None
    except OSError as exc:
        raise SweeperError(f"cannot read runner state file {path}: {exc}") from exc
    try:
        state = json.loads(raw)
    except json.JSONDecodeError as exc:
        raise SweeperError(
            f"runner state file {path} is not valid JSON: {exc}"
        ) from exc
    if not isinstance(state, dict):
        raise SweeperError(f"runner state file {path} is not a JSON object")
    jobs = state.get("jobs")
    if not isinstance(jobs, list):
        raise SweeperError(f"runner state file {path} has no 'jobs' list")
    return state, path.stat()


def check_runner_alive(service: str, _run: Any = subprocess.run) -> bool | None:
    """Ask systemd whether the runner service is active.

    Returns True (active or activating — a starting runner may still have a
    tick in flight), False (inactive, failed, or deactivating), or None
    (systemd is unavailable or the unit does not exist, so liveness is
    unknown and must not be guessed).
    """
    try:
        proc = _run(
            ["systemctl", "show", "--property=ActiveState", "--value", service],
            capture_output=True,
            text=True,
            timeout=10,
        )
    except FileNotFoundError:
        return None
    except (OSError, subprocess.TimeoutExpired):
        return None
    if proc.returncode != 0:
        return None
    state = proc.stdout.strip()
    if state in ("active", "activating"):
        return True
    if state in ("inactive", "failed", "deactivating"):
        return False
    return None


def find_orphans(
    state: dict[str, Any],
    now_ms: int,
    stale_after_ms: int,
    dead_runner: bool,
) -> tuple[list[dict[str, Any]], list[dict[str, Any]]]:
    """Find dispatched runs that qualify for sweeping.

    Returns ``(orphans, skipped_invalid)``. An orphan record carries the job
    and run ids plus the age in whole minutes; a skipped record carries the
    reason it was left alone.
    """
    orphans: list[dict[str, Any]] = []
    skipped: list[dict[str, Any]] = []
    for job in state.get("jobs", []):
        if not isinstance(job, dict):
            continue
        runs = job.get("runs")
        if not isinstance(runs, list):
            continue
        for run in runs:
            if not isinstance(run, dict) or run.get("status") != "dispatched":
                continue
            started = run.get("startedAt")
            if not _is_number(started):
                skipped.append(
                    {
                        "job_id": job.get("id"),
                        "job": job.get("name"),
                        "run_id": run.get("id"),
                        "stage": run.get("stage"),
                        "reason": "startedAt missing or not a number",
                    }
                )
                continue
            age_ms = now_ms - int(started)
            if age_ms < 0:
                skipped.append(
                    {
                        "job_id": job.get("id"),
                        "job": job.get("name"),
                        "run_id": run.get("id"),
                        "stage": run.get("stage"),
                        "reason": "startedAt is in the future (clock skew)",
                    }
                )
                continue
            if not dead_runner and age_ms < stale_after_ms:
                continue
            orphans.append(
                {
                    "job_id": job.get("id"),
                    "job": job.get("name"),
                    "stage": run.get("stage"),
                    "run_id": run.get("id"),
                    "agent_id": run.get("agentId"),
                    "started_at_ms": int(started),
                    "age_min": age_ms // 60000,
                }
            )
    return orphans, skipped


def apply_sweep(
    state: dict[str, Any], orphans: list[dict[str, Any]], now_ms: int
) -> tuple[dict[str, Any], list[dict[str, Any]]]:
    """Return a copy of ``state`` with the orphaned runs failed, plus records.

    Only runs still ``dispatched`` with the same ``startedAt`` the decision
    was made on are touched — a run completed by a concurrent tick between
    the decision and this call is left alone. Mirrors the runner's
    ``completeStageRun`` failure path: status, output, finishedAt, and the
    job's updatedAt change; nothing else does.
    """
    import copy

    new_state = copy.deepcopy(state)
    by_id = {
        job.get("id"): job for job in new_state.get("jobs", []) if isinstance(job, dict)
    }
    records: list[dict[str, Any]] = []
    for orphan in orphans:
        job = by_id.get(orphan["job_id"])
        if job is None:
            continue
        runs = job.get("runs")
        if not isinstance(runs, list):
            continue
        run = next(
            (
                r
                for r in runs
                if isinstance(r, dict) and r.get("id") == orphan["run_id"]
            ),
            None,
        )
        if run is None or run.get("status") != "dispatched":
            continue
        if run.get("startedAt") != orphan.get("started_at_ms"):
            continue
        age_min = orphan["age_min"]
        run["status"] = "failed"
        run["output"] = ORPHAN_OUTPUT_TEMPLATE.format(age_min=age_min)
        run["finishedAt"] = now_ms
        job["updatedAt"] = now_ms
        records.append({**orphan, "output": run["output"]})
    return new_state, records


def _atomic_write_json(path: Path, state: dict[str, Any]) -> None:
    tmp = path.with_name(f".{path.name}.sweeper-tmp")
    tmp.write_text(json.dumps(state, indent=2) + "\n", encoding="utf-8")
    os.replace(tmp, path)


def write_if_unchanged(
    path: Path, new_state: dict[str, Any], expected: os.stat_result
) -> bool:
    """Atomically write ``new_state`` unless the file changed since ``expected``.

    Returns True when the write happened, False when the file changed
    underfoot (mtime or size differ) and nothing was written.
    """
    try:
        current = path.stat()
    except OSError:
        return False
    if (current.st_mtime_ns, current.st_size) != (
        expected.st_mtime_ns,
        expected.st_size,
    ):
        return False
    _atomic_write_json(path, new_state)
    return True


def append_audit_log(
    path: Path, records: list[dict[str, Any]], summary: dict[str, Any]
) -> None:
    """Append one JSONL record per swept run plus a summary record."""
    lines = []
    for record in records:
        lines.append(json.dumps({"type": "run_swept", **record}, default=str))
    lines.append(json.dumps({"type": "sweep-summary", **summary}, default=str))
    with path.open("a", encoding="utf-8") as handle:
        handle.write("\n".join(lines) + "\n")


def default_audit_path(state_path: str | Path) -> Path:
    return Path(state_path).with_name(AUDIT_FILENAME)


def sweep(
    state_path: str | Path = DEFAULT_STATE_PATH,
    *,
    now_ms: int | None = None,
    stale_after_minutes: int = DEFAULT_STALE_AFTER_MINUTES,
    dead_after_seconds: int = DEFAULT_DEAD_AFTER_SECONDS,
    runner_service: str = DEFAULT_RUNNER_SERVICE,
    check_service: bool = True,
    dry_run: bool = False,
    audit_log: str | Path | None = None,
    no_audit_log: bool = False,
) -> dict[str, Any]:
    """Sweep orphaned dispatched runs from a runner state file.

    Returns a report dict. Raises SweeperError when the state cannot be
    read or written, or when the audit trail cannot be recorded after a
    real sweep (the state change already happened in that case, and the
    error message says so).
    """
    if stale_after_minutes <= 0:
        raise SweeperError("stale-after-minutes must be > 0")
    if dead_after_seconds < 0:
        raise SweeperError("dead-after-seconds must be >= 0")
    state_path = Path(state_path)
    now_ms = time.time_ns() // 1_000_000 if now_ms is None else now_ms
    stale_after_ms = stale_after_minutes * 60000

    alive: bool | None = None
    if check_service:
        alive = check_runner_alive(runner_service)

    # Two attempts: if the state file changes underfoot between the read
    # and the write, reload fresh and decide again; a second collision
    # defers the sweep to the next run instead of overwriting a live tick.
    swept: list[dict[str, Any]] = []
    skipped: list[dict[str, Any]] = []
    mode = "stale-backstop"
    deferred = False
    written = False
    checked_jobs = 0
    checked_runs = 0
    dispatched_runs = 0
    for _attempt in range(2):
        state, stat = load_state(state_path)
        state_mtime_ms = int(stat.st_mtime_ns // 1_000_000)
        quiet_ms = now_ms - state_mtime_ms
        dead_runner = alive is False and quiet_ms >= dead_after_seconds * 1000
        mode = "dead-runner" if dead_runner else "stale-backstop"
        checked_jobs = len(state["jobs"])
        checked_runs = sum(
            len(job["runs"])
            for job in state["jobs"]
            if isinstance(job, dict) and isinstance(job.get("runs"), list)
        )
        dispatched_runs = sum(
            1
            for job in state["jobs"]
            if isinstance(job, dict) and isinstance(job.get("runs"), list)
            for run in job["runs"]
            if isinstance(run, dict) and run.get("status") == "dispatched"
        )
        orphans, skipped = find_orphans(state, now_ms, stale_after_ms, dead_runner)
        if dry_run:
            swept = [
                {**o, "output": ORPHAN_OUTPUT_TEMPLATE.format(age_min=o["age_min"])}
                for o in orphans
            ]
            break
        if not orphans:
            break
        new_state, records = apply_sweep(state, orphans, now_ms)
        if not records:
            break
        if write_if_unchanged(state_path, new_state, stat):
            swept = records
            written = True
            break
        # The file changed underfoot; loop once more with a fresh read.
    else:
        # Both attempts collided with a live tick — defer to the next run.
        deferred = True

    if deferred:
        swept = []

    report: dict[str, Any] = {
        "state_path": str(state_path),
        "runner_alive": alive,
        "mode": mode,
        "dry_run": dry_run,
        "checked_jobs": checked_jobs,
        "checked_runs": checked_runs,
        "dispatched_runs": dispatched_runs,
        "swept": swept,
        "swept_count": len(swept),
        "skipped_invalid": skipped,
        "written": written,
        "deferred": deferred,
        "audit_log": None,
        "audit_written": False,
    }
    if dry_run or deferred or not swept:
        return report

    audit_path = (
        None
        if no_audit_log
        else (Path(audit_log) if audit_log else default_audit_path(state_path))
    )
    if audit_path is not None:
        summary = {
            "ts_ms": now_ms,
            "state_path": str(state_path),
            "runner_alive": alive,
            "mode": mode,
            "swept_count": len(swept),
            "swept_run_ids": [r["run_id"] for r in swept],
        }
        audit_records = [
            {
                "ts_ms": now_ms,
                "state_path": str(state_path),
                "runner_alive": alive,
                "mode": mode,
                **r,
            }
            for r in swept
        ]
        try:
            append_audit_log(audit_path, audit_records, summary)
        except OSError as exc:
            for record in audit_records:
                print(
                    f"audit record (log unwritable): {json.dumps(record, default=str)}",
                    file=sys.stderr,
                )
            print(
                f"audit summary (log unwritable): {json.dumps(summary, default=str)}",
                file=sys.stderr,
            )
            raise SweeperError(
                f"swept {len(swept)} run(s) and WROTE the state file, but the audit log "
                f"{audit_path} could not be written: {exc} — records printed to stderr"
            ) from exc
        report["audit_log"] = str(audit_path)
        report["audit_written"] = True
    return report
