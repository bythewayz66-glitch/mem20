"""Behavioural tests for mem20retrycircuitbreakerz.

Time is driven by an explicit fake clock so window sliding, trips, and
expiry are deterministic; no test depends on wall-clock timing.
"""

from __future__ import annotations

import json

import pytest

from mem20retrycircuitbreakerz.breaker import RetryCircuitBreaker


class FakeClock:
    """Deterministic clock: tests advance it explicitly."""

    def __init__(self, start: float = 1_000_000.0) -> None:
        self.now = start

    def __call__(self) -> float:
        return self.now

    def advance(self, seconds: float) -> None:
        self.now += seconds


@pytest.fixture()
def breaker(tmp_path):
    clock = FakeClock()
    instance = RetryCircuitBreaker(
        state_path=tmp_path / "state.json",
        events_path=tmp_path / "events.jsonl",
        clock=clock,
    )
    return instance, clock


def _events(tmp_path):
    path = tmp_path / "events.jsonl"
    if not path.exists():
        return []
    return [json.loads(line) for line in path.read_text().splitlines() if line.strip()]


class TestBelowThreshold:
    def test_two_failures_do_not_trip(self, breaker):
        instance, clock = breaker
        first = instance.record_failure("job-1", "design", error="boom")
        assert first["tripped"] is False
        assert first["open"] is False
        assert first["failures_in_window"] == 1
        assert first["should_retry"] is True
        clock.advance(60)
        second = instance.record_failure("job-1", "design", error="boom again")
        assert second["tripped"] is False
        assert second["failures_in_window"] == 2
        assert instance.should_retry("job-1", "design") is True

    def test_no_event_below_threshold(self, breaker, tmp_path):
        instance, clock = breaker
        instance.record_failure("job-1", "design", error="boom")
        assert _events(tmp_path) == []


class TestTrip:
    def test_third_failure_in_window_trips(self, breaker, tmp_path):
        instance, clock = breaker
        instance.record_failure("job-1", "design", error="first")
        clock.advance(60)
        instance.record_failure("job-1", "design", error="second")
        clock.advance(60)
        third = instance.record_failure("job-1", "design", error="third")
        assert third["tripped"] is True
        assert third["open"] is True
        assert third["should_retry"] is False
        assert third["failures_in_window"] == 3
        assert instance.should_retry("job-1", "design") is False

    def test_trip_emits_intervention_required_event(self, breaker, tmp_path):
        instance, clock = breaker
        for i in range(3):
            instance.record_failure("job-1", "design", error=f"fail {i}")
            clock.advance(10)
        events = _events(tmp_path)
        assert len(events) == 1
        event = events[0]
        assert event["type"] == "intervention-required"
        assert event["job"] == "job-1"
        assert event["stage"] == "design"
        assert event["failure_count"] == 3
        assert event["threshold"] == 3
        assert [f["error"] for f in event["failures"]] == ["fail 0", "fail 1", "fail 2"]
        assert event["tripped_at_epoch"] == 1_000_020.0

    def test_no_duplicate_event_while_open(self, breaker, tmp_path):
        instance, clock = breaker
        for _ in range(3):
            instance.record_failure("job-1", "design", error="x")
        clock.advance(10)
        fourth = instance.record_failure("job-1", "design", error="x again")
        assert fourth["tripped"] is False
        assert fourth["open"] is True
        assert len(_events(tmp_path)) == 1

    def test_custom_threshold(self, tmp_path):
        clock = FakeClock()
        instance = RetryCircuitBreaker(
            threshold=2,
            window_seconds=60,
            state_path=tmp_path / "state.json",
            events_path=tmp_path / "events.jsonl",
            clock=clock,
        )
        instance.record_failure("job-1", "design")
        assert instance.should_retry("job-1", "design") is True
        result = instance.record_failure("job-1", "design")
        assert result["tripped"] is True
        assert instance.should_retry("job-1", "design") is False


class TestWindowSliding:
    def test_old_failures_expire_out_of_window(self, breaker):
        instance, clock = breaker
        instance.record_failure("job-1", "design", error="old-0")
        clock.advance(100)
        instance.record_failure("job-1", "design", error="old-1")
        clock.advance(550)  # now 1_000_650; window starts 1_000_050
        result = instance.record_failure("job-1", "design", error="new")
        # Only the failures at 1_000_100 and 1_000_650 are inside the window.
        assert result["failures_in_window"] == 2
        assert result["tripped"] is False
        assert result["should_retry"] is True

    def test_failures_can_trip_again_after_expiry(self, breaker):
        instance, clock = breaker
        instance.record_failure("job-1", "design", error="a")
        clock.advance(100)
        instance.record_failure("job-1", "design", error="b")
        clock.advance(550)
        instance.record_failure("job-1", "design", error="c")
        clock.advance(50)
        result = instance.record_failure("job-1", "design", error="d")
        # Window now holds failures at 1_000_650 and 1_000_700 plus this one.
        assert result["failures_in_window"] == 3
        assert result["tripped"] is True


class TestSuccessAndReset:
    def test_success_clears_failure_window(self, breaker):
        instance, clock = breaker
        instance.record_failure("job-1", "design", error="a")
        instance.record_failure("job-1", "design", error="b")
        cleared = instance.record_success("job-1", "design")
        assert cleared["failures_in_window"] == 0
        assert cleared["open"] is False
        instance.record_failure("job-1", "design", error="c")
        instance.record_failure("job-1", "design", error="d")
        assert instance.should_retry("job-1", "design") is True

    def test_success_does_not_close_open_breaker(self, breaker):
        instance, clock = breaker
        for _ in range(3):
            instance.record_failure("job-1", "design", error="x")
        assert instance.should_retry("job-1", "design") is False
        instance.record_success("job-1", "design")
        assert instance.should_retry("job-1", "design") is False
        assert instance.state("job-1", "design")["open"] is True

    def test_reset_reopens_and_emits_reset_event(self, breaker, tmp_path):
        instance, clock = breaker
        for _ in range(3):
            instance.record_failure("job-1", "design", error="x")
        clock.advance(5)
        reset = instance.reset("job-1", "design", reason="fixed upstream")
        assert reset["reset"] is True
        assert reset["open"] is False
        assert reset["should_retry"] is True
        assert reset["failures_in_window"] == 0
        events = _events(tmp_path)
        assert len(events) == 2
        assert events[0]["type"] == "intervention-required"
        assert events[1]["type"] == "breaker-reset"
        assert events[1]["reason"] == "fixed upstream"

    def test_reset_when_closed_is_a_noop(self, breaker, tmp_path):
        instance, clock = breaker
        reset = instance.reset("job-1", "design", reason="nothing to fix")
        assert reset["reset"] is False
        assert reset["open"] is False
        assert _events(tmp_path) == []

    def test_breaker_can_trip_again_after_reset(self, breaker):
        instance, clock = breaker
        for _ in range(3):
            instance.record_failure("job-1", "design", error="x")
        instance.reset("job-1", "design")
        for _ in range(2):
            instance.record_failure("job-1", "design", error="y")
        assert instance.should_retry("job-1", "design") is True
        third = instance.record_failure("job-1", "design", error="y")
        assert third["tripped"] is True
        assert instance.state("job-1", "design")["trip_count"] == 2


class TestIsolation:
    def test_other_stage_and_job_unaffected(self, breaker):
        instance, clock = breaker
        for _ in range(3):
            instance.record_failure("job-1", "design", error="x")
        assert instance.should_retry("job-1", "design") is False
        assert instance.should_retry("job-1", "build") is True
        assert instance.should_retry("job-2", "design") is True
        assert instance.state("job-1", "build")["failures_in_window"] == 0

    def test_status_lists_open_breakers(self, breaker):
        instance, clock = breaker
        for _ in range(3):
            instance.record_failure("job-1", "design", error="x")
        instance.record_failure("job-2", "build", error="y")
        summary = instance.status()
        assert summary["open_breakers"] == 1
        assert summary["tracked_keys"] == 2
        assert len(summary["open"]) == 1
        assert summary["open"][0]["job"] == "job-1"
        assert summary["open"][0]["stage"] == "design"
        assert summary["open"][0]["tripped_at"] is not None


class TestPersistence:
    def test_state_survives_new_instance(self, breaker, tmp_path):
        instance, clock = breaker
        for _ in range(3):
            instance.record_failure("job-1", "design", error="x")
        reopened = RetryCircuitBreaker(
            state_path=tmp_path / "state.json",
            events_path=tmp_path / "events.jsonl",
            clock=clock,
        )
        assert reopened.should_retry("job-1", "design") is False
        assert reopened.state("job-1", "design")["trip_count"] == 1

    def test_events_survive_new_instance(self, breaker, tmp_path):
        instance, clock = breaker
        for _ in range(3):
            instance.record_failure("job-1", "design", error="x")
        reopened = RetryCircuitBreaker(
            state_path=tmp_path / "state.json",
            events_path=tmp_path / "events.jsonl",
            clock=clock,
        )
        events = reopened.recent_events()
        assert len(events) == 1
        assert events[0]["type"] == "intervention-required"

    def test_corrupt_state_file_starts_empty(self, tmp_path):
        (tmp_path / "state.json").write_text("{not json", encoding="utf-8")
        instance = RetryCircuitBreaker(
            state_path=tmp_path / "state.json",
            events_path=tmp_path / "events.jsonl",
        )
        assert instance.all_states() == {}
        assert instance.status()["tracked_keys"] == 0
        assert instance.should_retry("job-1", "design") is True


class TestValidation:
    def test_empty_job_or_stage_rejected(self, breaker):
        instance, _ = breaker
        with pytest.raises(ValueError):
            instance.record_failure("", "design")
        with pytest.raises(ValueError):
            instance.record_failure("job-1", "  ")
        with pytest.raises(ValueError):
            instance.should_retry("job-1", "")

    def test_bad_threshold_or_window_rejected(self, tmp_path):
        with pytest.raises(ValueError):
            RetryCircuitBreaker(threshold=0, state_path=tmp_path / "s.json")
        with pytest.raises(ValueError):
            RetryCircuitBreaker(window_seconds=0, state_path=tmp_path / "s.json")
        with pytest.raises(ValueError):
            RetryCircuitBreaker(threshold=2.5, state_path=tmp_path / "s.json")

    def test_bad_event_limit_rejected(self, breaker):
        instance, _ = breaker
        with pytest.raises(ValueError):
            instance.recent_events(limit=0)
