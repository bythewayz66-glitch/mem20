"""Retry circuit breaker for Teamz job stages.

Dreamz invention ``retry-circuit-breaker`` (dream-20261204-035002-cfff01):
the stage ``design`` of job ``job-dreamwork-jobstatesnapshotcapturer`` failed
three consecutive times while the runner blindly retried it, because nothing
distinguished a transient failure from a persistent one. This module is the
missing piece: a small stateful service that listens for stage-failure
events, maintains a sliding window of failures per (job, stage), and after a
configurable threshold trips the breaker — it emits an
``intervention-required`` event to the orchestration log and halts further
retries for that (job, stage) until a human resets it.

State is persisted as JSON (atomic write) so a trip survives a restart, and
events are appended as JSON lines so the orchestration log has a real audit
trail. Time is injected through ``clock`` so tests drive it deterministically
while live callers get wall-clock behaviour.
"""

from __future__ import annotations

import json
import os
import threading
import time
from datetime import datetime, timezone
from pathlib import Path
from typing import Any, Callable, Dict, List, Optional

__all__ = [
    "DEFAULT_THRESHOLD",
    "DEFAULT_WINDOW_SECONDS",
    "RetryCircuitBreaker",
    "default_state_dir",
]

DEFAULT_THRESHOLD = 3
DEFAULT_WINDOW_SECONDS = 600

_ENV_STATE_PATH = "MEM20_RETRY_BREAKER_STATE_PATH"
_ENV_EVENTS_PATH = "MEM20_RETRY_BREAKER_EVENTS_PATH"


def default_state_dir() -> Path:
    """Directory holding the breaker's state and event files."""
    return Path.home() / ".mem20" / "retrycircuitbreakerz"


def _iso(epoch: float) -> str:
    return datetime.fromtimestamp(epoch, tz=timezone.utc).isoformat()


def _validate_key(job: str, stage: str) -> None:
    if not isinstance(job, str) or not job.strip():
        raise ValueError("job must be a non-empty string")
    if not isinstance(stage, str) or not stage.strip():
        raise ValueError("stage must be a non-empty string")


class RetryCircuitBreaker:
    """Per-(job, stage) retry circuit breaker with a sliding failure window.

    Closed: failures are recorded and retries proceed. Once ``threshold``
    failures land inside ``window_seconds`` for the same (job, stage), the
    breaker trips (opens): :meth:`should_retry` returns ``False`` and an
    ``intervention-required`` event is written to the event log. The breaker
    stays open until :meth:`reset` is called by a human — a later success
    does not close it, and further failures while open are recorded for the
    audit trail but never re-emit the trip event.
    """

    def __init__(
        self,
        threshold: int = DEFAULT_THRESHOLD,
        window_seconds: int = DEFAULT_WINDOW_SECONDS,
        state_path: Optional[str | Path] = None,
        events_path: Optional[str | Path] = None,
        clock: Optional[Callable[[], float]] = None,
    ) -> None:
        if not isinstance(threshold, int) or isinstance(threshold, bool) or threshold < 1:
            raise ValueError("threshold must be an integer >= 1")
        if not isinstance(window_seconds, (int, float)) or isinstance(window_seconds, bool) or window_seconds <= 0:
            raise ValueError("window_seconds must be a number > 0")
        self.threshold = threshold
        self.window_seconds = float(window_seconds)
        self._clock = clock or time.time
        state_dir = default_state_dir()
        self.state_path = Path(
            state_path or os.environ.get(_ENV_STATE_PATH) or state_dir / "state.json"
        )
        self.events_path = Path(
            events_path or os.environ.get(_ENV_EVENTS_PATH) or state_dir / "events.jsonl"
        )
        self._lock = threading.Lock()
        self._state: Dict[str, Dict[str, Any]] = self._load()

    # -- persistence -----------------------------------------------------

    def _load(self) -> Dict[str, Dict[str, Any]]:
        try:
            raw = self.state_path.read_text(encoding="utf-8")
        except FileNotFoundError:
            return {}
        except OSError:
            return {}
        try:
            data = json.loads(raw)
        except json.JSONDecodeError:
            return {}
        if not isinstance(data, dict):
            return {}
        return {k: v for k, v in data.items() if isinstance(v, dict)}

    def _save(self) -> None:
        self.state_path.parent.mkdir(parents=True, exist_ok=True)
        tmp = self.state_path.with_suffix(".tmp")
        tmp.write_text(json.dumps(self._state, indent=2, sort_keys=True), encoding="utf-8")
        os.replace(tmp, self.state_path)

    def _emit(self, event: Dict[str, Any]) -> Dict[str, Any]:
        self.events_path.parent.mkdir(parents=True, exist_ok=True)
        with self.events_path.open("a", encoding="utf-8") as fh:
            fh.write(json.dumps(event, sort_keys=True) + "\n")
        return event

    # -- internals -------------------------------------------------------

    @staticmethod
    def _key(job: str, stage: str) -> str:
        return f"{job}\x1f{stage}"

    def _entry(self, job: str, stage: str) -> Dict[str, Any]:
        key = self._key(job, stage)
        entry = self._state.get(key)
        if entry is None:
            entry = {
                "job": job,
                "stage": stage,
                "failures": [],
                "open": False,
                "tripped_at": None,
                "trip_count": 0,
            }
            self._state[key] = entry
        return entry

    def _prune(self, entry: Dict[str, Any], now: float) -> None:
        cutoff = now - self.window_seconds
        entry["failures"] = [f for f in entry["failures"] if f["at"] >= cutoff]

    def _public(self, entry: Dict[str, Any], now: float) -> Dict[str, Any]:
        self._prune(entry, now)
        failures = entry["failures"]
        return {
            "job": entry["job"],
            "stage": entry["stage"],
            "open": bool(entry["open"]),
            "failures_in_window": len(failures),
            "threshold": self.threshold,
            "window_seconds": self.window_seconds,
            "should_retry": not entry["open"],
            "tripped_at": entry["tripped_at"],
            "trip_count": int(entry["trip_count"]),
            "last_failure_at": failures[-1]["at"] if failures else None,
            "last_failure_iso": _iso(failures[-1]["at"]) if failures else None,
            "failures": [
                {"at": f["at"], "iso": _iso(f["at"]), "error": f["error"]}
                for f in failures
            ],
        }

    # -- public API ------------------------------------------------------

    def record_failure(
        self, job: str, stage: str, error: str = "", at: Optional[float] = None
    ) -> Dict[str, Any]:
        """Record one stage failure; trip the breaker if the threshold is hit.

        Returns the public state for (job, stage) plus ``tripped`` (True only
        on the call that opens the breaker) and, when tripped, the emitted
        ``intervention-required`` event under ``event``.
        """
        _validate_key(job, stage)
        now = at if at is not None else self._clock()
        with self._lock:
            entry = self._entry(job, stage)
            self._prune(entry, now)
            entry["failures"].append({"at": now, "error": str(error)})
            tripped = False
            event = None
            if not entry["open"] and len(entry["failures"]) >= self.threshold:
                entry["open"] = True
                entry["tripped_at"] = _iso(now)
                entry["trip_count"] += 1
                tripped = True
                event = self._emit(
                    {
                        "type": "intervention-required",
                        "job": job,
                        "stage": stage,
                        "tripped_at": entry["tripped_at"],
                        "tripped_at_epoch": now,
                        "failure_count": len(entry["failures"]),
                        "threshold": self.threshold,
                        "window_seconds": self.window_seconds,
                        "failures": [
                            {"at": f["at"], "iso": _iso(f["at"]), "error": f["error"]}
                            for f in entry["failures"]
                        ],
                    }
                )
            self._save()
            result = self._public(entry, now)
            result["tripped"] = tripped
            if event is not None:
                result["event"] = event
            return result

    def record_success(
        self, job: str, stage: str, at: Optional[float] = None
    ) -> Dict[str, Any]:
        """Record one stage success.

        A success clears the failure window — the threshold counts
        *consecutive* failures — but it never closes an open breaker; only a
        manual :meth:`reset` does that.
        """
        _validate_key(job, stage)
        now = at if at is not None else self._clock()
        with self._lock:
            entry = self._entry(job, stage)
            entry["failures"] = []
            self._save()
            return self._public(entry, now)

    def should_retry(
        self, job: str, stage: str, at: Optional[float] = None
    ) -> bool:
        """True when a retry of (job, stage) is allowed right now."""
        _validate_key(job, stage)
        now = at if at is not None else self._clock()
        with self._lock:
            entry = self._entry(job, stage)
            self._prune(entry, now)
            return not entry["open"]

    def reset(
        self, job: str, stage: str, reason: str = "", at: Optional[float] = None
    ) -> Dict[str, Any]:
        """Manually close an open breaker and clear its failure window.

        Emits a ``breaker-reset`` event. Returns the public state plus
        ``reset`` (True only when a breaker was actually open).
        """
        _validate_key(job, stage)
        now = at if at is not None else self._clock()
        with self._lock:
            entry = self._entry(job, stage)
            was_open = bool(entry["open"])
            entry["open"] = False
            entry["tripped_at"] = None
            entry["failures"] = []
            event = None
            if was_open:
                event = self._emit(
                    {
                        "type": "breaker-reset",
                        "job": job,
                        "stage": stage,
                        "reset_at": _iso(now),
                        "reset_at_epoch": now,
                        "reason": str(reason),
                    }
                )
            self._save()
            result = self._public(entry, now)
            result["reset"] = was_open
            if event is not None:
                result["event"] = event
            return result

    def state(
        self, job: str, stage: str, at: Optional[float] = None
    ) -> Dict[str, Any]:
        """Public state for one (job, stage), with the window pruned to now."""
        _validate_key(job, stage)
        now = at if at is not None else self._clock()
        with self._lock:
            return self._public(self._entry(job, stage), now)

    def all_states(self, at: Optional[float] = None) -> Dict[str, Any]:
        """Public state for every tracked (job, stage), keyed ``job/stage``."""
        now = at if at is not None else self._clock()
        with self._lock:
            return {
                f"{e['job']}/{e['stage']}": self._public(e, now)
                for e in self._state.values()
            }

    def status(self, at: Optional[float] = None) -> Dict[str, Any]:
        """Estate-wide summary: thresholds, open breakers, tracked keys."""
        now = at if at is not None else self._clock()
        with self._lock:
            states = [
                self._public(e, now) for e in self._state.values()
            ]
        open_states = [s for s in states if s["open"]]
        return {
            "ok": True,
            "threshold": self.threshold,
            "window_seconds": self.window_seconds,
            "tracked_keys": len(states),
            "open_breakers": len(open_states),
            "open": [
                {"job": s["job"], "stage": s["stage"], "tripped_at": s["tripped_at"]}
                for s in open_states
            ],
            "state_path": str(self.state_path),
            "events_path": str(self.events_path),
        }

    def recent_events(self, limit: int = 50) -> List[Dict[str, Any]]:
        """Most recent events from the orchestration log, oldest first."""
        if not isinstance(limit, int) or isinstance(limit, bool) or limit < 1:
            raise ValueError("limit must be an integer >= 1")
        try:
            lines = self.events_path.read_text(encoding="utf-8").splitlines()
        except FileNotFoundError:
            return []
        events: List[Dict[str, Any]] = []
        for line in lines[-limit:]:
            line = line.strip()
            if not line:
                continue
            try:
                parsed = json.loads(line)
            except json.JSONDecodeError:
                continue
            if isinstance(parsed, dict):
                events.append(parsed)
        return events
