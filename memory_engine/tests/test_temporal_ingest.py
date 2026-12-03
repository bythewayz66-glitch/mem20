"""Temporal ingest: atomic splits, relative dates, window state, preferences.

Deterministic, no LLM: relative-date resolution, sentence splitting,
event-date fallback, atomic ingest with shared session/turn ids and
sub_fact_idx, batched window ingestion with running session-date state,
and the pattern-based preference detector (MemBench implicit-preference
aggregation).
"""

from __future__ import annotations

import importlib
import sys
from datetime import date

import pytest

sys.path.insert(0, __import__("os").path.dirname(
    __import__("os").path.dirname(__import__("os").path.abspath(__file__))))


@pytest.fixture()
def mem(tmp_path, monkeypatch):
    """A memory module bound to an isolated store, reloaded per test."""
    monkeypatch.setenv("MEM20_STORE_PATH", str(tmp_path / "store"))
    for mod in [m for m in list(sys.modules) if m == "memory"]:
        del sys.modules[mod]
    sys.path.insert(0, __import__("os").path.dirname(
        __import__("os").path.dirname(__import__("os").path.abspath(__file__))))
    module = importlib.import_module("memory")
    yield module
    for name in [m for m in list(sys.modules) if m == "memory"]:
        del sys.modules[name]


@pytest.fixture()
def ti():
    """The temporal_ingest module (resolves the engine lazily per call)."""
    for mod in [m for m in list(sys.modules) if m == "temporal_ingest"]:
        del sys.modules[mod]
    module = importlib.import_module("temporal_ingest")
    yield module
    for name in [m for m in list(sys.modules) if m == "temporal_ingest"]:
        del sys.modules[name]


ANCHOR = date(2024, 3, 12)  # a Tuesday


class TestResolveRelativeDate:
    def test_today_yesterday_tomorrow(self, ti):
        assert ti.resolve_relative_date("today", ANCHOR) == date(2024, 3, 12)
        assert ti.resolve_relative_date("yesterday", ANCHOR) == date(2024, 3, 11)
        assert ti.resolve_relative_date("tomorrow", ANCHOR) == date(2024, 3, 13)

    def test_last_and_next_weekday(self, ti):
        # Anchor is a Tuesday: last Monday is yesterday, next Friday is
        # three days out; "last Tuesday" is a full week back, never today.
        assert ti.resolve_relative_date("last Monday", ANCHOR) == date(2024, 3, 11)
        assert ti.resolve_relative_date("next Friday", ANCHOR) == date(2024, 3, 15)
        assert ti.resolve_relative_date("last Tuesday", ANCHOR) == date(2024, 3, 5)
        assert ti.resolve_relative_date("next Tuesday", ANCHOR) == date(2024, 3, 19)

    def test_n_units_ago(self, ti):
        assert ti.resolve_relative_date("two weeks ago", ANCHOR) == date(2024, 2, 27)
        assert ti.resolve_relative_date("3 days ago", ANCHOR) == date(2024, 3, 9)
        assert ti.resolve_relative_date("a month ago", ANCHOR) == date(2024, 2, 12)

    def test_last_next_week_month_year(self, ti):
        assert ti.resolve_relative_date("last week", ANCHOR) == date(2024, 3, 5)
        assert ti.resolve_relative_date("next month", ANCHOR) == date(2024, 4, 12)
        assert ti.resolve_relative_date("last year", ANCHOR) == date(2023, 3, 12)

    def test_in_n_units(self, ti):
        assert ti.resolve_relative_date("in 3 days", ANCHOR) == date(2024, 3, 15)
        assert ti.resolve_relative_date("in two weeks", ANCHOR) == date(2024, 3, 26)

    def test_explicit_date_wins_over_relative(self, ti):
        assert ti.resolve_relative_date(
            "on 2024-01-05, yesterday", ANCHOR) == date(2024, 1, 5)

    def test_unanchored_relative_phrase_returns_none(self, ti):
        # "Two weeks after the move" names no date for "the move": no
        # anchor is guessed, so the resolver returns None and the fact
        # falls back to the session date.
        assert ti.resolve_relative_date(
            "two weeks after the move we painted", ANCHOR) is None
        assert ti.resolve_relative_date("after the move", ANCHOR) is None

    def test_no_time_phrase_returns_none(self, ti):
        assert ti.resolve_relative_date("we met for lunch", ANCHOR) is None


class TestEventDateForText:
    def test_relative_then_session_fallback(self, ti):
        assert ti.event_date_for_text("we met yesterday", ANCHOR) == "2024-03-11"
        assert ti.event_date_for_text("we met", ANCHOR) == "2024-03-12"

    def test_no_session_date_returns_none(self, ti):
        assert ti.event_date_for_text("we met", None) is None


class TestSplitTurnIntoFacts:
    def test_multi_sentence_turn(self, ti):
        assert ti.split_turn_into_facts(
            "I bought apples. I bought oranges.") == [
            "I bought apples.", "I bought oranges."]

    def test_pipe_and_newline_separators(self, ti):
        assert ti.split_turn_into_facts(
            "first fact here | second fact here\nthird fact here") == [
            "first fact here", "second fact here", "third fact here"]

    def test_fragments_dropped_text_kept_verbatim(self, ti):
        assert ti.split_turn_into_facts("I bought apples! K.") == [
            "I bought apples!"]
        assert ti.split_turn_into_facts("... --- ...") == []

    def test_empty_turn(self, ti):
        assert ti.split_turn_into_facts("") == []


class TestParseTurnHeader:
    def test_bracketed_header(self, ti):
        parsed = ti.parse_turn_header("[S4 2024-03-12] Alice: hello there.")
        assert parsed == {"session_id": "S4", "session_date": "2024-03-12",
                          "speaker": "Alice", "body": "hello there."}

    def test_bare_speaker(self, ti):
        parsed = ti.parse_turn_header("user: just a fact.")
        assert parsed["speaker"] == "user"
        assert parsed["body"] == "just a fact."
        assert parsed["session_id"] is None

    def test_bare_body(self, ti):
        parsed = ti.parse_turn_header("just a fact.")
        assert parsed == {"session_id": None, "session_date": None,
                          "speaker": None, "body": "just a fact."}


class TestDetectTimeQuery:
    def test_time_words(self, ti):
        assert ti.detect_time_query("in what order did I bring up X") is True
        assert ti.detect_time_query("when did I first mention the budget") is True
        assert ti.detect_time_query("what is the timeline for the launch") is True
        assert ti.detect_time_query("what happened before the move") is True

    def test_plain_question_is_not_a_time_query(self, ti):
        assert ti.detect_time_query("what is the budget tracker") is False
        assert ti.detect_time_query("how much did I spend") is False


class TestDetectOrderingQuery:
    def test_ordering_cues(self, ti):
        assert ti.detect_ordering_query("in what order did I bring up X") is True
        assert ti.detect_ordering_query("what is the timeline for the launch") is True
        assert ti.detect_ordering_query("list the events in sequence") is True
        assert ti.detect_ordering_query("in what order did I mention the budget") is True

    def test_temporal_arithmetic_is_not_ordering(self, ti):
        # BEAM 100K v6: forcing these to chronological k=45 scored 5.0
        # vs 16.9 for plain k=40 — they need date arithmetic, not 45
        # oldest-first facts, so they must not force.
        assert ti.detect_ordering_query(
            "how many days passed between X and Y") is False
        assert ti.detect_ordering_query("when did I start the challenge") is False
        assert ti.detect_ordering_query("what happened before the move") is False
        assert ti.detect_ordering_query("how many weeks between X and Y") is False
        assert ti.detect_ordering_query("what is the budget tracker") is False


class TestDetectUpdateQuery:
    def test_update_cues(self, ti):
        assert ti.detect_update_query("what changed") is True
        assert ti.detect_update_query("the deadline is now March 15") is True
        assert ti.detect_update_query("I used to take the bus") is True
        assert ti.detect_update_query("corrected version of the plan") is True

    def test_no_cue(self, ti):
        assert ti.detect_update_query("what is the budget") is False


class TestDetectPreferenceQuery:
    def test_preference_seeking(self, ti):
        assert ti.detect_preference_query(
            "what do you recommend for dinner") is True
        assert ti.detect_preference_query("what do I usually eat") is True
        assert ti.detect_preference_query("what should I read next") is True
        assert ti.detect_preference_query("my habits") is True

    def test_not_preference_seeking(self, ti):
        assert ti.detect_preference_query("what is the budget") is False
        assert ti.detect_preference_query("when did I mention the budget") is False


class TestDetectPreference:
    def test_positive_patterns(self, ti):
        assert ti.detect_preference("Alice dislikes spicy food") is True
        assert ti.detect_preference("Bob prefers morning meetings") is True
        assert ti.detect_preference("I prefer tea over coffee") is True
        assert ti.detect_preference("I love morning runs") is True
        assert ti.detect_preference("My favourite food is sushi") is True
        assert ti.detect_preference("Alice always takes morning meetings") is True

    def test_one_off_mentions_do_not_tag(self, ti):
        assert ti.detect_preference("I ate spicy food yesterday") is False
        assert ti.detect_preference("I went to the store yesterday") is False
        assert ti.detect_preference("Alice always takes the bus yesterday") is False

    def test_questions_and_acknowledgements_do_not_tag(self, ti):
        assert ti.detect_preference("Do you like spicy food?") is False
        assert ti.detect_preference("What is Alice's favourite food?") is False
        assert ti.detect_preference("Got it, thanks") is False
        assert ti.detect_preference("OK") is False


def _ingest(mem, ti, turn_text, session_date=ANCHOR, session_id="S4",
            turn_id=3, role="user", tags=None, update_key=None):
    return ti.ingest_atomic_turn(
        topic="ing", turn_text=turn_text, session_date=session_date,
        session_id=session_id, turn_id=turn_id, role=role,
        tags=tags or ["locomo"], actor="agent",
        epistemic_status="user_stated", update_key=update_key)


class TestIngestAtomicTurn:
    def test_one_fact_per_sentence_with_shared_ids(self, mem, ti):
        recs = _ingest(mem, ti, "[S4 2024-03-12] Alice: I bought apples. I bought oranges.")
        assert len(recs) == 2
        for rec in recs:
            assert rec["session_id"] == "S4"
            assert rec["turn_id"] == 3
            assert rec["event_date"] == "2024-03-12"
            assert rec["valid_from"] == "2024-03-12T00:00:00+00:00"
            assert rec["event_time_basis"] == "declared"
            assert "session:S4" in rec["tags"]
            assert "turn:3" in rec["tags"]
            assert "locomo" in rec["tags"]
        assert [r["sub_fact_idx"] for r in recs] == [0, 1]
        seqs = [r["event_sequence"] for r in recs]
        assert seqs == sorted(seqs) and len(set(seqs)) == 2

    def test_content_prefix_and_context_header(self, mem, ti):
        recs = _ingest(mem, ti, "[S4 2024-03-12] Alice: I bought apples.")
        content = recs[0]["content"]
        assert content.startswith("[S4 T3 2024-03-12] Alice: ")
        assert "[S4 2024-03-12 | Alice]" in content
        assert content.endswith("I bought apples.")
        parsed = mem.parse_stored_turn(content)
        assert parsed == {"conversation": "S4", "turn_id": 3,
                          "turn_date": "2024-03-12"}

    def test_relative_dates_resolved_per_sentence(self, mem, ti):
        recs = _ingest(mem, ti, "[S4 2024-03-12] Alice: I met Bob yesterday. I will call him tomorrow.")
        assert [r["event_date"] for r in recs] == ["2024-03-11", "2024-03-13"]
        assert [r["valid_from"] for r in recs] == [
            "2024-03-11T00:00:00+00:00", "2024-03-13T00:00:00+00:00"]

    def test_unanchored_phrase_falls_back_to_session_date(self, mem, ti):
        recs = _ingest(mem, ti, "[S4 2024-03-12] Alice: Two weeks after the move we painted.")
        assert len(recs) == 1
        assert recs[0]["event_date"] == "2024-03-12"

    def test_preference_fact_carries_preference_tag(self, mem, ti):
        recs = _ingest(mem, ti, "[S4 2024-03-12] Alice: Alice dislikes spicy food.")
        assert "preference" in recs[0]["tags"]
        recs = _ingest(mem, ti, "[S4 2024-03-12] Alice: I ate spicy food yesterday.",
                       turn_id=4)
        assert "preference" not in recs[0]["tags"]

    def test_attribute_update_supersedes_via_ingest(self, mem, ti):
        _ingest(mem, ti, "[S4 2024-03-12] Alice: Alice's phone number is 555-1234.",
                turn_id=1)
        _ingest(mem, ti, "[S4 2024-03-12] Alice: Alice's phone number is 555-9999.",
                turn_id=2)
        rows = {r["id"]: r for r in mem._load_ledger()
                if r.get("action") == "remember"}
        live = [r for r in rows.values() if not r.get("superseded_by")]
        assert len(live) == 1
        assert "555-9999" in live[0]["content"]
        old = [r for r in rows.values() if r.get("superseded_by")]
        assert len(old) == 1
        assert old[0]["superseded_by"] == live[0]["id"]
        assert "555-1234" in old[0]["content"]
        current = mem.recall(topic="ing", k=10)
        assert len(current) == 1
        assert "555-9999" in current[0]["content"]


class TestIngestAtomicWindow:
    def test_running_session_date_state(self, mem, ti):
        recs = ti.ingest_atomic_window([
            {"text": "[S1 2024-03-10] Alice: First fact here.",
             "session_date": "2024-03-10", "session_id": "S1", "turn_id": 1,
             "role": "user"},
            {"text": "[S1] Alice: Second fact here.",
             "session_id": "S1", "turn_id": 2, "role": "user"},
            {"text": "[S2 2024-03-15] Alice: Third fact here.",
             "session_date": "2024-03-15", "session_id": "S2", "turn_id": 1,
             "role": "user"},
            {"text": "[S2] Alice: Fourth fact here.",
             "session_id": "S2", "turn_id": 2, "role": "user"},
        ], topic="ing", tags=["locomo"])
        assert [r["event_date"] for r in recs] == [
            "2024-03-10", "2024-03-10", "2024-03-15", "2024-03-15"]
        assert [r["session_id"] for r in recs] == ["S1", "S1", "S2", "S2"]
        assert [r["sub_fact_idx"] for r in recs] == [0, 0, 0, 0]
