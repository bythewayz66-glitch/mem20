"""Orphan-runner detector — watchdog for dispatched Teamz runs whose runner is gone.

Dream invention ``orphan-runner-detector`` (dream-20261204-035002-cfff01):
the estate had orchestration but no lightweight watchdog that could detect
"dispatched but orphaned" runners in real time and fail the stage at once
instead of waiting for a timeout. The seed case was
job-dreamwork-jobstatesnapshotcapturer, still "dispatched" after 22 minutes
because the runner that started it had disappeared.

How it works against the real runner state
-------------------------------------------
The Teamz runner on jnet1 keeps its state in
``/var/lib/teamz-runner/state.json`` — a JSON object with a ``jobs`` list.
Every job carries epoch-millisecond ``updatedAt`` / ``lastRunAt`` stamps, and
every job carries a ``runs`` list whose records carry ``status``
(``dispatched`` / ``ok`` / ``failed``), ``startedAt`` and ``finishedAt``
(epoch ms, ``finishedAt`` null while a run is in flight). There is no
heartbeat field in the state file, so the runner's heartbeat is its freshest
write: the newest of the state file's mtime and any job's ``updatedAt`` /
``lastRunAt`` / ``lastCompletedRun``.

The orphan rule, verified against live state on 2026-12-04: a run that is
``dispatched`` and old is *not* by itself orphaned — 70+ dispatched runs
were live at once while the runner was healthy, one of them 7 minutes old.
A dispatched run is orphaned only when the runner itself has gone silent:
no state write for longer than the heartbeat timeout (60 seconds by
default). Then every unfinished dispatched run can never complete, because
the process that would observe its completion is gone, so each one is
reported with reason ``runner-lost``.

What this module provides:

- ``RunnerWatchdog`` — the in-memory map from the spec: it records
  heartbeat events per runner (``record_heartbeat``) and dispatches
  (``record_dispatch``) and ``check()`` emits a ``runner-lost`` event for
  every runner silent longer than the timeout, listing its jobs.
- ``find_orphans`` / ``check_orphans`` — a read-only sweep of the runner
  state file that applies the orphan rule and returns the report. The sweep
  never writes to the state file.
- ``run_watchdog`` / ``main`` — the daemon: polls the state file, feeds
  heartbeat observations into a ``RunnerWatchdog``, and emits a
  ``runner-lost`` event (JSON line) on the alive-to-lost transition and a
  ``runner-recovered`` event on the way back.
- ``OrphanRunnerDetectorToolsMixin`` — the MCP surface: one tool,
  ``check-orphans``, returning the sweep report (orphaned job IDs plus the
  evidence: runner last-seen age, timeout, per-run dispatch age).

Wiring (not done by this module — the server registry is shared):
add ``["tools.orphan_runner_detector_tools",
"OrphanRunnerDetectorToolsMixin"]`` to ``_MIXIN_SPECS`` in ``mcp/server.py``
and add ``OrphanRunnerDetectorToolsMixin`` to the static
``Mem20MCPServer`` base-class list in the same file, or call
``register(server)`` from an already-wired mixin. The module is fully
usable unwired: the watchdog, the sweep and the daemon need no server.
"""

from __future__ import annotations

import argparse
import json
import logging
import os
import sys
import time
from typing import Any, Callable, Dict, List, Optional

try:
    from mcp.server import Server  # noqa: F401
    from mcp.server.lowlevel.server import ServerRequestContext  # noqa: F401
    import mcp_types as mt
    MCP_SDK_AVAILABLE = True
    MCP_SDK_IMPORT_ERROR = None
except ImportError as _mcp_sdk_exc:  # pragma: no cover - only without the SDK
    # Never sys.exit() at import time: pytest imports this module during
    # collection and a SystemExit aborts the whole session instead of
    # reporting one collection error. Full note in mcp/server.py.
    MCP_SDK_AVAILABLE = False
    MCP_SDK_IMPORT_ERROR = _mcp_sdk_exc

_REPO_ROOT = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
if _REPO_ROOT not in sys.path:
    sys.path.insert(0, _REPO_ROOT)

#: Where the Teamz runner on jnet1 keeps its state. Overridable with
#: ``MEM20_TEAMZ_RUNNER_STATE`` and with the ``state_path`` tool argument.
DEFAULT_STATE_PATH = "/var/lib/teamz-runner/state.json"
STATE_PATH_ENV = "MEM20_TEAMZ_RUNNER_STATE"

#: Seconds without a runner heartbeat before its dispatched runs are orphans.
#: Matches the invention spec (60 seconds) and the runner's 30-second tick.
DEFAULT_HEARTBEAT_TIMEOUT_SECONDS = 60

#: Identifier used for the single runner this estate runs.
RUNNER_ID = "teamz-runner"

logger = logging.getLogger(__name__)


class OrphanDetectorError(Exception):
    """The runner state could not be read or understood."""


def _now_ms(now_ms: Optional[float] = None) -> int:
    if now_ms is None:
        return int(time.time() * 1000)
    return int(now_ms)


def _as_ms(value: Any) -> int:
    """An epoch-millisecond stamp, or 0 for anything that is not one."""
    if isinstance(value, bool):
        return 0
    if isinstance(value, (int, float)):
        return int(value)
    return 0


def default_state_path() -> str:
    """The runner state path: env override wins, then the jnet1 default."""
    return os.environ.get(STATE_PATH_ENV, DEFAULT_STATE_PATH)


class RunnerWatchdog:
    """Map of dispatched runners to jobs, driven by heartbeat events.

    The daemon side of the invention: callers feed it ``record_heartbeat``
    whenever a runner is observed alive (with the jobs it currently has
    dispatched) and ``record_dispatch`` when a runner takes a job. ``check``
    returns one ``runner-lost`` event per runner whose last heartbeat is
    older than ``timeout_seconds``. A runner that reports in again clears
    its lost state, so a later silence raises a fresh event.
    """

    def __init__(self) -> None:
        self._last_heartbeat_ms: Dict[str, int] = {}
        self._jobs: Dict[str, Dict[str, Optional[str]]] = {}
        self._lost: set = set()

    def record_heartbeat(
        self,
        runner_id: str,
        job_ids: List[str],
        now_ms: Optional[float] = None,
    ) -> None:
        """A heartbeat from ``runner_id``: it is alive, with these jobs out."""
        stamp = _now_ms(now_ms)
        self._last_heartbeat_ms[runner_id] = stamp
        self._jobs.setdefault(runner_id, {})
        for job_id in job_ids:
            self._jobs[runner_id].setdefault(job_id, None)
        self._lost.discard(runner_id)

    def record_dispatch(
        self,
        runner_id: str,
        job_id: str,
        run_id: Optional[str] = None,
        now_ms: Optional[float] = None,
    ) -> None:
        """``runner_id`` took ``job_id`` (run ``run_id``); heartbeat implied."""
        stamp = _now_ms(now_ms)
        self._last_heartbeat_ms[runner_id] = stamp
        self._jobs.setdefault(runner_id, {})[job_id] = run_id
        self._lost.discard(runner_id)

    def check(
        self,
        now_ms: Optional[float] = None,
        timeout_seconds: int = DEFAULT_HEARTBEAT_TIMEOUT_SECONDS,
    ) -> List[Dict[str, Any]]:
        """``runner-lost`` events for runners silent longer than the timeout."""
        now = _now_ms(now_ms)
        events: List[Dict[str, Any]] = []
        for runner_id, last_seen in self._last_heartbeat_ms.items():
            silent_seconds = (now - last_seen) / 1000.0
            if silent_seconds <= timeout_seconds or runner_id in self._lost:
                continue
            self._lost.add(runner_id)
            jobs = self._jobs.get(runner_id, {})
            events.append({
                "event": "runner-lost",
                "runner_id": runner_id,
                "last_heartbeat_ms": last_seen,
                "silent_seconds": round(silent_seconds, 1),
                "job_ids": sorted(jobs),
                "run_ids": sorted(r for r in jobs.values() if r),
            })
        return events

    def tracked_runners(self) -> List[str]:
        """Runner IDs this watchdog has ever heard from, sorted."""
        return sorted(self._last_heartbeat_ms)


def load_runner_state(state_path: str) -> Dict[str, Any]:
    """Read and parse a Teamz runner state file.

    The real shape is a JSON object with a ``jobs`` list; a bare JSON list
    of jobs is accepted too. Raises ``OrphanDetectorError`` on a missing
    file, unparseable JSON, or a shape with no jobs in it.
    """
    try:
        with open(state_path, "r", encoding="utf-8") as handle:
            raw = json.load(handle)
    except FileNotFoundError:
        raise OrphanDetectorError(f"runner state file not found: {state_path}")
    except json.JSONDecodeError as exc:
        raise OrphanDetectorError(
            f"runner state file is not valid JSON: {state_path}: {exc}"
        )
    except OSError as exc:
        raise OrphanDetectorError(
            f"cannot read runner state file {state_path}: {exc}"
        )
    if isinstance(raw, list):
        return {"jobs": raw}
    if isinstance(raw, dict) and isinstance(raw.get("jobs"), list):
        return raw
    raise OrphanDetectorError(
        f"runner state file has no jobs list: {state_path}"
    )


def runner_last_seen_ms(state: Dict[str, Any], file_mtime_ms: int = 0) -> int:
    """Freshest evidence the runner was alive, as epoch ms.

    The runner writes state whenever a job transitions, so the newest of
    the state file's mtime and any job's ``updatedAt`` / ``lastRunAt`` /
    ``lastCompletedRun`` is the last moment it was observed working.
    """
    last_seen = int(file_mtime_ms)
    for job in state.get("jobs", []):
        if not isinstance(job, dict):
            continue
        for key in ("updatedAt", "lastRunAt", "lastCompletedRun"):
            last_seen = max(last_seen, _as_ms(job.get(key)))
    return last_seen


def dispatched_runs(state: Dict[str, Any]) -> List[Dict[str, Any]]:
    """Unfinished dispatched runs: status ``dispatched``, no ``finishedAt``.

    A run with ``finishedAt`` set is done even if its status field was
    never updated, so it is never reported as orphaned.
    """
    found: List[Dict[str, Any]] = []
    for job in state.get("jobs", []):
        if not isinstance(job, dict):
            continue
        for run in job.get("runs") or []:
            if not isinstance(run, dict):
                continue
            if run.get("status") != "dispatched":
                continue
            if run.get("finishedAt") is not None:
                continue
            found.append({
                "job_id": run.get("jobId") or job.get("id"),
                "run_id": run.get("id"),
                "stage": run.get("stage"),
                "agent_id": run.get("agentId"),
                "dispatched_at_ms": _as_ms(run.get("startedAt")),
            })
    return found


def find_orphans(
    state: Dict[str, Any],
    now_ms: Optional[float] = None,
    heartbeat_timeout_seconds: int = DEFAULT_HEARTBEAT_TIMEOUT_SECONDS,
    file_mtime_ms: int = 0,
) -> Dict[str, Any]:
    """Apply the orphan rule to parsed runner state and return the report.

    The runner is alive when its last-seen evidence is within the timeout;
    while it is alive its dispatched runs are its own responsibility and
    none are orphans. Once it has been silent longer than the timeout, the
    process that would observe those runs completing is gone, so every
    unfinished dispatched run is orphaned with reason ``runner-lost``.
    """
    now = _now_ms(now_ms)
    last_seen = runner_last_seen_ms(state, file_mtime_ms)
    silent_seconds = (now - last_seen) / 1000.0 if last_seen else float("inf")
    alive = silent_seconds <= heartbeat_timeout_seconds
    dispatched = dispatched_runs(state)
    orphans: List[Dict[str, Any]] = []
    if not alive:
        for run in dispatched:
            orphaned_seconds = (now - run["dispatched_at_ms"]) / 1000.0
            orphans.append({
                **run,
                "reason": "runner-lost",
                "orphaned_seconds": round(max(orphaned_seconds, 0.0), 1),
            })
    return {
        "ok": True,
        "runner_alive": alive,
        "runner_last_seen_ms": last_seen if last_seen else None,
        "runner_silent_seconds": (
            round(silent_seconds, 1) if silent_seconds != float("inf") else None
        ),
        "heartbeat_timeout_seconds": heartbeat_timeout_seconds,
        "checked_at_ms": now,
        "dispatched_job_ids": sorted({r["job_id"] for r in dispatched if r["job_id"]}),
        "orphaned_job_ids": sorted({o["job_id"] for o in orphans if o["job_id"]}),
        "orphans": orphans,
    }


def check_orphans(
    state_path: Optional[str] = None,
    heartbeat_timeout_seconds: int = DEFAULT_HEARTBEAT_TIMEOUT_SECONDS,
    now_ms: Optional[float] = None,
) -> Dict[str, Any]:
    """Sweep the runner state file and return the orphan report.

    Read-only: the state file is never written. Failures to read or parse
    the file are reported in the returned dict, never raised, so the MCP
    tool always answers with JSON.
    """
    path = state_path or default_state_path()
    try:
        state = load_runner_state(path)
    except OrphanDetectorError as exc:
        return {"ok": False, "error": str(exc), "state_path": path}
    try:
        file_mtime_ms = int(os.path.getmtime(path) * 1000)
    except OSError:
        file_mtime_ms = 0
    report = find_orphans(
        state,
        now_ms=now_ms,
        heartbeat_timeout_seconds=heartbeat_timeout_seconds,
        file_mtime_ms=file_mtime_ms,
    )
    report["state_path"] = path
    return report


def run_watchdog(
    state_path: Optional[str] = None,
    interval_seconds: float = 30.0,
    heartbeat_timeout_seconds: int = DEFAULT_HEARTBEAT_TIMEOUT_SECONDS,
    emit: Callable[[Dict[str, Any]], None] | None = None,
    stop_after: Optional[int] = None,
) -> None:
    """Poll the runner state file and emit ``runner-lost`` events.

    Each poll feeds the runner's observed liveness into a ``RunnerWatchdog``
    (heartbeat while the state is fresh, silence otherwise) and emits the
    watchdog's ``runner-lost`` events merged with the sweep's current
    dispatched list, so the event names the jobs orphaned right now, not
    just the ones known at the last heartbeat. A ``runner-recovered``
    event is emitted when a lost runner is observed alive again.
    ``stop_after`` caps the number of polls (for tests); otherwise this
    runs until the process is stopped.
    """
    path = state_path or default_state_path()
    emit_event = emit or (lambda event: print(json.dumps(event), flush=True))
    watchdog = RunnerWatchdog()
    lost = False
    polls = 0
    while stop_after is None or polls < stop_after:
        polls += 1
        now = _now_ms()
        try:
            report = check_orphans(
                state_path=path,
                heartbeat_timeout_seconds=heartbeat_timeout_seconds,
                now_ms=now,
            )
        except Exception as exc:  # noqa: BLE001 - a failed poll must not kill the daemon
            logger.error("orphan-runner-detector poll failed: %s", exc)
            time.sleep(interval_seconds)
            continue
        if not report.get("ok"):
            logger.error("orphan-runner-detector poll failed: %s", report.get("error"))
            time.sleep(interval_seconds)
            continue
        if report["runner_alive"]:
            watchdog.record_heartbeat(
                RUNNER_ID, report["dispatched_job_ids"], now_ms=now
            )
            if lost:
                lost = False
                emit_event({
                    "event": "runner-recovered",
                    "runner_id": RUNNER_ID,
                    "runner_last_seen_ms": report["runner_last_seen_ms"],
                    "checked_at_ms": now,
                })
        elif RUNNER_ID not in watchdog.tracked_runners():
            # The runner was already silent when the daemon started, so the
            # watchdog has no heartbeat baseline yet. Seed it with the last
            # heartbeat the state file evidences, so this loss still raises
            # one runner-lost event instead of going unreported.
            last_seen = report["runner_last_seen_ms"]
            if last_seen is None:
                last_seen = now - (heartbeat_timeout_seconds + 1) * 1000
            watchdog.record_heartbeat(
                RUNNER_ID, report["dispatched_job_ids"], now_ms=last_seen
            )
        for event in watchdog.check(now_ms=now, timeout_seconds=heartbeat_timeout_seconds):
            lost = True
            current = report["dispatched_job_ids"]
            event["job_ids"] = sorted(set(event["job_ids"]) | set(current))
            event["orphaned_job_ids"] = event["job_ids"]
            event["state_path"] = path
            emit_event(event)
        if stop_after is None or polls < stop_after:
            time.sleep(interval_seconds)


def main(argv: Optional[List[str]] = None) -> int:
    """CLI: ``--once`` prints one sweep report; otherwise run the daemon."""
    parser = argparse.ArgumentParser(
        description="Detect Teamz runs orphaned by a lost runner."
    )
    parser.add_argument(
        "--state-path", default=None,
        help=f"runner state file (default: $MEM20_TEAMZ_RUNNER_STATE or {DEFAULT_STATE_PATH})",
    )
    parser.add_argument(
        "--timeout", type=int, default=DEFAULT_HEARTBEAT_TIMEOUT_SECONDS,
        help="seconds without a runner heartbeat before runs are orphans (default 60)",
    )
    parser.add_argument(
        "--interval", type=float, default=30.0,
        help="seconds between daemon polls (default 30)",
    )
    parser.add_argument(
        "--once", action="store_true",
        help="print one sweep report as JSON and exit (0: no orphans, 1: orphans, 2: state unreadable)",
    )
    args = parser.parse_args(argv)
    if args.once:
        report = check_orphans(
            state_path=args.state_path,
            heartbeat_timeout_seconds=args.timeout,
        )
        print(json.dumps(report, indent=2))
        if not report.get("ok"):
            return 2
        return 1 if report["orphans"] else 0
    run_watchdog(
        state_path=args.state_path,
        interval_seconds=args.interval,
        heartbeat_timeout_seconds=args.timeout,
    )
    return 0


class OrphanRunnerDetectorToolsMixin:
    """Orphan-runner detector tools for the mem20 MCP server."""

    def register_orphan_runner_detector_tools(self):
        self.tools["check-orphans"] = mt.Tool(
            name="check-orphans",
            title="Check for Orphaned Runs",
            description=(
                "List Teamz runs orphaned by a lost runner: runs still "
                "'dispatched' in the runner state while the runner itself "
                "has not written state for longer than the heartbeat "
                "timeout (60 seconds by default). Returns the orphaned job "
                "IDs with the evidence (runner last-seen age, per-run "
                "dispatch age). Read-only: the runner state file is never "
                "written. While the runner is alive there are no orphans, "
                "because a dispatched run that is merely old is the live "
                "runner's responsibility, not a lost one."
            ),
            inputSchema={
                "type": "object",
                "properties": {
                    "state_path": {
                        "type": "string",
                        "description": (
                            "Runner state file to sweep (default: "
                            "$MEM20_TEAMZ_RUNNER_STATE or "
                            "/var/lib/teamz-runner/state.json)."
                        ),
                    },
                    "heartbeat_timeout_seconds": {
                        "type": "integer",
                        "description": (
                            "Seconds without a runner heartbeat before its "
                            "dispatched runs count as orphaned (default 60)."
                        ),
                    },
                },
            },
        )

    async def _check_orphans(self, args: Dict[str, Any]) -> str:
        timeout = args.get("heartbeat_timeout_seconds")
        try:
            timeout = int(timeout) if timeout is not None else DEFAULT_HEARTBEAT_TIMEOUT_SECONDS
        except (TypeError, ValueError):
            return json.dumps({
                "ok": False,
                "error": "heartbeat_timeout_seconds must be an integer",
            }, indent=2)
        if timeout <= 0:
            return json.dumps({
                "ok": False,
                "error": "heartbeat_timeout_seconds must be positive",
            }, indent=2)
        report = check_orphans(
            state_path=args.get("state_path") or None,
            heartbeat_timeout_seconds=timeout,
        )
        return json.dumps(report, indent=2)


def register(server: Any) -> None:
    """Wire the orphan-runner detector tools onto an MCP server instance.

    The sibling modules expose ``register_<name>_tools`` on their mixin;
    this is the same registration as a plain function for hosts that wire
    tools without subclassing the mixin.
    """
    server.register_orphan_runner_detector_tools()


if __name__ == "__main__":
    raise SystemExit(main())
