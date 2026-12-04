"""Runner-gone event hook (Dreamz invention: runner-gone-event-hook).

When a runner process terminates unexpectedly, nothing in the estate emits an
event for it, so the jobs it had dispatched sit orphaned until some periodic
sweep notices. This module closes that gap at the source:

- ``Registry`` extends runner registration with a PID and a heartbeat key.
  The record is persisted as JSON, so the watcher and the runner need not
  share a process or a lifetime.
- ``RunnerGoneWatcher`` checks every registered runner for death. On Linux
  a local runner is dead when its PID no longer exists (``os.kill(pid, 0)``);
  a runner on another host, or one registered without a PID, is dead when its
  heartbeat goes stale past ``heartbeat_timeout_seconds``. There is no
  kqueue/inotify subscription here: Linux has no per-PID death event a
  bystander process can subscribe to, so periodic PID liveness checking is
  the honest mechanism.
- On death the watcher emits a ``runner-gone`` event (JSON-lines sink by
  default) and invokes cleanup for that runner's jobs through a job store.
  ``TeamzStateFileJobStore`` is the concrete store for the Teamz runner's
  state file (``/var/lib/teamz-runner/state.json`` on jnet1): a JSON list of
  jobs with ``id`` and ``status``. It transitions the dead runner's
  ``dispatched`` jobs to ``failed`` with an ``orphaned`` error, and leaves
  every other job untouched.

This module is the event hook only. It does not sweep for stale jobs on a
timer and it does not decide whether a stage should retry: those belong to
the heartbeat sweeper and the retry circuit-breaker. The watcher only says
"this runner is gone" and cleans up that runner's jobs, once, at the moment
of detection.

Wiring (not done here — ``mcp/surface.py`` is shared registry surface):
``register(registry_path, state_path, events_path)`` returns MCP tool
descriptors for ``runner_register``, ``runner_heartbeat`` and
``runner_check_gone``; the MCP host adds them to its server the same way it
adds any other tool module. The fleet manager still has to call
``runner_register`` when it spawns a runner and ``runner_heartbeat`` on each
tick — until it does, a runner has no record here and the watcher cannot see
it. The CLI subcommand ``runner-gone`` exposes the same operations for the
fleet manager to call from a shell.
"""

from __future__ import annotations

import json
import os
import secrets
import socket
import tempfile
import time
from dataclasses import dataclass, field
from datetime import UTC, datetime
from pathlib import Path


class RegistryError(RuntimeError):
    """Bad registration input or an unusable registry file."""


class JobStoreError(RuntimeError):
    """The job store could not be read or written."""


DEFAULT_HEARTBEAT_TIMEOUT_SECONDS = 120.0


def _iso_utc(moment: datetime) -> str:
    return moment.astimezone(UTC).isoformat().replace("+00:00", "Z")


def _now_iso() -> str:
    return _iso_utc(datetime.now(UTC))


def _atomic_write_json(path: Path, payload: dict) -> None:
    """Write JSON via a temp file in the same directory, then rename."""
    path.parent.mkdir(parents=True, exist_ok=True)
    fd, tmp_name = tempfile.mkstemp(prefix=path.name + ".", dir=str(path.parent))
    try:
        with os.fdopen(fd, "w", encoding="utf-8") as fh:
            json.dump(payload, fh, indent=2)
            fh.write("\n")
        os.replace(tmp_name, path)
    except BaseException:
        try:
            os.unlink(tmp_name)
        except OSError:
            pass
        raise


def pid_alive(pid: int | None) -> bool:
    """True if a process with this PID exists right now.

    ``os.kill(pid, 0)`` performs no kill; it only asks the kernel whether
    the PID exists and whether we may signal it. ``ProcessLookupError``
    means the PID is gone; ``PermissionError`` means it exists but belongs
    to someone else — still alive. A PID that was never valid (<= 0) is
    not alive.
    """
    if pid is None or not isinstance(pid, int) or isinstance(pid, bool):
        return False
    if pid < 1:
        return False
    try:
        os.kill(pid, 0)
    except ProcessLookupError:
        return False
    except PermissionError:
        return True
    except OSError:
        return True
    return True


@dataclass
class RunnerRecord:
    runner_id: str
    pid: int | None
    heartbeat_key: str
    host: str | None
    registered_at: float
    last_heartbeat: float
    jobs: list[str] = field(default_factory=list)

    def as_dict(self) -> dict:
        return {
            "runner_id": self.runner_id,
            "pid": self.pid,
            "heartbeat_key": self.heartbeat_key,
            "host": self.host,
            "registered_at": self.registered_at,
            "last_heartbeat": self.last_heartbeat,
            "jobs": list(self.jobs),
        }

    @classmethod
    def from_dict(cls, data: dict) -> RunnerRecord:
        return cls(
            runner_id=str(data["runner_id"]),
            pid=data.get("pid"),
            heartbeat_key=str(data["heartbeat_key"]),
            host=data.get("host"),
            registered_at=float(data["registered_at"]),
            last_heartbeat=float(data["last_heartbeat"]),
            jobs=[str(j) for j in data.get("jobs", [])],
        )


class Registry:
    """JSON-file-backed runner registration.

    One record per runner: id, PID, heartbeat key, host, timestamps, and
    the job ids assigned to it. The file is the shared state between the
    fleet manager (which registers and heartbeats) and the watcher (which
    reads it). Writes are atomic so a concurrent reader never sees a
    half-written file.
    """

    def __init__(self, path: str | Path) -> None:
        self.path = Path(path)
        self._records: dict[str, RunnerRecord] = {}
        self._load()

    def _load(self) -> None:
        if not self.path.exists():
            return
        try:
            with open(self.path, encoding="utf-8") as fh:
                data = json.load(fh)
        except (OSError, json.JSONDecodeError) as exc:
            raise RegistryError(f"cannot read registry {self.path}: {exc}") from exc
        if not isinstance(data, dict) or not isinstance(data.get("runners"), list):
            raise RegistryError(f"registry {self.path} has no 'runners' list")
        for item in data["runners"]:
            try:
                record = RunnerRecord.from_dict(item)
            except (KeyError, TypeError, ValueError) as exc:
                raise RegistryError(
                    f"registry {self.path} has a bad runner record: {exc}"
                ) from exc
            self._records[record.runner_id] = record

    def _save(self) -> None:
        payload = {"runners": [r.as_dict() for r in self._records.values()]}
        _atomic_write_json(self.path, payload)

    def register(
        self,
        runner_id: str,
        pid: int | None = None,
        heartbeat_key: str | None = None,
        host: str | None = None,
        now: float | None = None,
    ) -> RunnerRecord:
        """Register a runner. Returns the record (with the heartbeat key the
        runner must present on every heartbeat). Re-registering an existing
        id is refused: deregister first."""
        if not runner_id or not isinstance(runner_id, str):
            raise RegistryError("runner_id must be a non-empty string")
        if runner_id in self._records:
            raise RegistryError(f"runner {runner_id!r} is already registered")
        if pid is not None and (
            not isinstance(pid, int) or isinstance(pid, bool) or pid < 1
        ):
            raise RegistryError(f"pid must be a positive int or None, got {pid!r}")
        if heartbeat_key is not None and not heartbeat_key:
            raise RegistryError("heartbeat_key must be non-empty when given")
        stamp = time.time() if now is None else now
        record = RunnerRecord(
            runner_id=runner_id,
            pid=pid,
            # Hex, not urlsafe: a urlsafe token can start with '-' and then
            # break `--key <value>` parsing on the CLI.
            heartbeat_key=heartbeat_key or secrets.token_hex(24),
            host=host if host is not None else socket.gethostname(),
            registered_at=stamp,
            last_heartbeat=stamp,
        )
        self._records[runner_id] = record
        self._save()
        return record

    def heartbeat(
        self, runner_id: str, heartbeat_key: str, now: float | None = None
    ) -> RunnerRecord:
        """Record a heartbeat. The key must match the one issued at
        registration; a wrong key is refused and changes nothing."""
        record = self._records.get(runner_id)
        if record is None:
            raise RegistryError(f"unknown runner {runner_id!r}")
        if heartbeat_key != record.heartbeat_key:
            raise RegistryError(f"bad heartbeat key for runner {runner_id!r}")
        record.last_heartbeat = time.time() if now is None else now
        self._save()
        return record

    def deregister(self, runner_id: str) -> bool:
        """Remove a runner. Returns True if a record existed."""
        if runner_id in self._records:
            del self._records[runner_id]
            self._save()
            return True
        return False

    def assign_job(self, runner_id: str, job_id: str) -> RunnerRecord:
        """Record that a job was dispatched to this runner, so cleanup knows
        which jobs belong to it when the runner dies."""
        record = self._records.get(runner_id)
        if record is None:
            raise RegistryError(f"unknown runner {runner_id!r}")
        if not job_id:
            raise RegistryError("job_id must be a non-empty string")
        if job_id not in record.jobs:
            record.jobs.append(job_id)
            self._save()
        return record

    def get(self, runner_id: str) -> RunnerRecord | None:
        return self._records.get(runner_id)

    def all_runners(self) -> list[RunnerRecord]:
        return sorted(self._records.values(), key=lambda r: r.runner_id)


@dataclass
class RunnerGoneEvent:
    type: str = "runner-gone"
    runner_id: str = ""
    pid: int | None = None
    host: str | None = None
    detected_at: str = ""
    reason: str = ""
    jobs_cleaned: list[str] = field(default_factory=list)
    cleanup_error: str | None = None
    cleanup_skipped: str | None = None

    def as_dict(self) -> dict:
        payload: dict = {
            "type": self.type,
            "runner_id": self.runner_id,
            "pid": self.pid,
            "host": self.host,
            "detected_at": self.detected_at,
            "reason": self.reason,
            "jobs_cleaned": list(self.jobs_cleaned),
        }
        if self.cleanup_error is not None:
            payload["cleanup_error"] = self.cleanup_error
        if self.cleanup_skipped is not None:
            payload["cleanup_skipped"] = self.cleanup_skipped
        return payload


class JsonLinesEventSink:
    """Append each event as one JSON line to a file."""

    def __init__(self, path: str | Path) -> None:
        self.path = Path(path)

    def __call__(self, event: dict) -> None:
        self.path.parent.mkdir(parents=True, exist_ok=True)
        with open(self.path, "a", encoding="utf-8") as fh:
            fh.write(json.dumps(event) + "\n")


class TeamzStateFileJobStore:
    """Cleanup for the Teamz runner's state file.

    The file is a JSON list of jobs; each job is an object with at least
    ``id`` and ``status``. ``cleanup_runner_jobs`` transitions the named
    runner's jobs that are still ``dispatched`` to ``failed`` with an
    ``orphaned`` error naming the runner, and writes the file back
    atomically. Jobs in any other status, jobs belonging to other runners,
    and job ids the file does not contain are left untouched. Returns the
    ids that were actually transitioned.
    """

    def __init__(self, path: str | Path) -> None:
        self.path = Path(path)

    def _load_jobs(self) -> list[dict]:
        try:
            with open(self.path, encoding="utf-8") as fh:
                data = json.load(fh)
        except OSError as exc:
            raise JobStoreError(f"cannot read job state {self.path}: {exc}") from exc
        except json.JSONDecodeError as exc:
            raise JobStoreError(
                f"job state {self.path} is not valid JSON: {exc}"
            ) from exc
        if not isinstance(data, list) or not all(isinstance(j, dict) for j in data):
            raise JobStoreError(f"job state {self.path} is not a JSON list of jobs")
        return data

    def cleanup_runner_jobs(
        self, runner_id: str, job_ids: list[str], reason: str, now: float | None = None
    ) -> list[str]:
        if not job_ids:
            return []
        wanted = set(job_ids)
        jobs = self._load_jobs()
        stamp = (
            _now_iso() if now is None else _iso_utc(datetime.fromtimestamp(now, tz=UTC))
        )
        cleaned: list[str] = []
        for job in jobs:
            if job.get("id") in wanted and job.get("status") == "dispatched":
                job["status"] = "failed"
                job["error"] = f"orphaned: runner {runner_id} gone ({reason})"
                job["failed_at"] = stamp
                cleaned.append(str(job["id"]))
        _atomic_write_json(self.path, jobs)
        return cleaned


class RunnerGoneWatcher:
    """Check registered runners for death and emit ``runner-gone`` events.

    A runner is gone when its PID is dead (local runner with a PID) or its
    heartbeat is stale (remote runner, or a runner registered without a
    PID). Each gone runner is handled exactly once: the event is emitted,
    its jobs are cleaned up, and the record is deregistered, so a later
    pass does not re-emit.
    """

    def __init__(
        self,
        registry: Registry,
        job_store: TeamzStateFileJobStore | None = None,
        event_sink=None,
        heartbeat_timeout_seconds: float = DEFAULT_HEARTBEAT_TIMEOUT_SECONDS,
        local_hostname: str | None = None,
    ) -> None:
        self.registry = registry
        self.job_store = job_store
        self.event_sink = event_sink
        self.heartbeat_timeout_seconds = heartbeat_timeout_seconds
        self._local_hostname = local_hostname or socket.gethostname()

    def _is_gone(self, record: RunnerRecord, now: float) -> str | None:
        """Return the death reason, or None if the runner looks alive."""
        is_local = record.host is None or record.host == self._local_hostname
        if is_local and record.pid is not None:
            return None if pid_alive(record.pid) else "pid-dead"
        if now - record.last_heartbeat > self.heartbeat_timeout_seconds:
            return "heartbeat-stale"
        return None

    def check_once(self, now: float | None = None) -> list[RunnerGoneEvent]:
        """One pass over the registry. Returns the events emitted."""
        stamp = time.time() if now is None else now
        events: list[RunnerGoneEvent] = []
        for record in self.registry.all_runners():
            reason = self._is_gone(record, stamp)
            if reason is None:
                continue
            event = RunnerGoneEvent(
                runner_id=record.runner_id,
                pid=record.pid,
                host=record.host,
                detected_at=_iso_utc(datetime.fromtimestamp(stamp, tz=UTC)),
                reason=reason,
            )
            if self.job_store is None:
                event.cleanup_skipped = (
                    "no job store configured; the fleet manager must wire "
                    "a job store for cleanup to run"
                )
            elif record.jobs:
                try:
                    event.jobs_cleaned = self.job_store.cleanup_runner_jobs(
                        record.runner_id, record.jobs, reason, now=stamp
                    )
                except JobStoreError as exc:
                    event.cleanup_error = str(exc)
            self.registry.deregister(record.runner_id)
            if self.event_sink is not None:
                self.event_sink(event.as_dict())
            events.append(event)
        return events

    def watch(
        self,
        interval_seconds: float = 30.0,
        max_passes: int | None = None,
        sleep=time.sleep,
    ) -> int:
        """Loop ``check_once`` forever (or for ``max_passes`` passes).
        Returns the number of runner-gone events emitted."""
        passes = 0
        emitted = 0
        while max_passes is None or passes < max_passes:
            emitted += len(self.check_once())
            passes += 1
            if max_passes is None or passes < max_passes:
                sleep(interval_seconds)
        return emitted


def register(
    registry_path: str | Path,
    state_path: str | Path | None = None,
    events_path: str | Path | None = None,
    heartbeat_timeout_seconds: float = DEFAULT_HEARTBEAT_TIMEOUT_SECONDS,
) -> list[dict]:
    """MCP tool descriptors for the runner-gone event hook.

    Returns descriptors of the form ``{"name", "description", "handler"}``
    where each handler takes a dict of parameters and returns a dict. An
    MCP host wires them into its server; the wiring itself lives in the
    host (``mcp/surface.py``), not here. ``state_path`` is the Teamz runner
    state file; when it is None, cleanup is skipped and the event says so.
    """
    registry = Registry(registry_path)
    job_store = TeamzStateFileJobStore(state_path) if state_path else None
    sink = JsonLinesEventSink(events_path) if events_path else None

    def _runner_register(params: dict) -> dict:
        record = registry.register(
            params["runner_id"],
            pid=params.get("pid"),
            heartbeat_key=params.get("heartbeat_key"),
            host=params.get("host"),
        )
        return {"registered": record.as_dict()}

    def _runner_heartbeat(params: dict) -> dict:
        record = registry.heartbeat(params["runner_id"], params["heartbeat_key"])
        return {"runner_id": record.runner_id, "last_heartbeat": record.last_heartbeat}

    def _runner_check_gone(params: dict) -> dict:
        watcher = RunnerGoneWatcher(
            registry,
            job_store=job_store,
            event_sink=sink,
            heartbeat_timeout_seconds=float(
                params.get("heartbeat_timeout_seconds", heartbeat_timeout_seconds)
            ),
        )
        events = watcher.check_once()
        return {"events": [e.as_dict() for e in events]}

    return [
        {
            "name": "runner_register",
            "description": (
                "Register a runner with its PID and heartbeat key "
                "so the runner-gone watcher can detect its death."
            ),
            "handler": _runner_register,
        },
        {
            "name": "runner_heartbeat",
            "description": (
                "Record a heartbeat for a registered runner. The "
                "heartbeat key issued at registration is required."
            ),
            "handler": _runner_heartbeat,
        },
        {
            "name": "runner_check_gone",
            "description": (
                "Check registered runners for death (dead PID, or "
                "stale heartbeat) and emit runner-gone events with "
                "cleanup of that runner's dispatched jobs."
            ),
            "handler": _runner_check_gone,
        },
    ]


__all__ = [
    "DEFAULT_HEARTBEAT_TIMEOUT_SECONDS",
    "JobStoreError",
    "JsonLinesEventSink",
    "Registry",
    "RegistryError",
    "RunnerGoneEvent",
    "RunnerGoneWatcher",
    "RunnerRecord",
    "TeamzStateFileJobStore",
    "pid_alive",
    "register",
]
