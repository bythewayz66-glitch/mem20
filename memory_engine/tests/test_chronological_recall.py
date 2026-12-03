"""Chronological recall mode (BEAM 100K event_ordering).

The defect: the evidence for "in what order did I bring up X?" is a few
turns scattered across a ~290-turn conversation. A single verbatim
similarity query at k=10 finds almost none of it (recall 7.9% on the BEAM
100K event_ordering set), and what it finds comes back in similarity order,
not time order. The harness-only re-test proved k=40 + chronological sort
is a real partial lever (nugget 7.8 -> 17.5, recall 7.9% -> 27.4%).

These tests pin the engine half of the fix:

  * chronological mode returns facts oldest first by ledger sequence, with
    ordering metadata (sequence / turn id / turn date) on every result;
  * the wider breadth actually retrieves evidence a k=10 call misses;
  * a plain call (no parameter, or chronological=False) is unchanged —
    same ids, same order, same scores, no new keys;
  * turns with no date anchor, and turns with no storage prefix at all,
    still order correctly, because the key is the ledger sequence, not the
    date or the turn id;
  * the breadth ceiling (50) holds.
"""

from __future__ import annotations

import importlib
import os
import sys

import pytest

sys.path.insert(0, os.path.dirname(os.path.dirname(os.path.abspath(__file__))))


@pytest.fixture()
def mem(tmp_path, monkeypatch):
    """A memory module bound to an isolated store, reloaded per test."""
    monkeypatch.setenv("MEM20_STORE_PATH", str(tmp_path / "store"))
    for mod in [m for m in list(sys.modules) if m == "memory"]:
        del sys.modules[mod]
    sys.path.insert(0, os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
    module = importlib.import_module("memory")
    yield module
    for name in [m for m in list(sys.modules) if m == "memory"]:
        del sys.modules[name]


def _store(mem, topic, content, **kw):
    return mem.remember(topic=topic, content=content,
                        epistemic_status="user_stated", **kw)


def _store_scattered(mem, n=45):
    """45 facts sharing one rare token, stored in order, in three BM25 tiers.

    Tier A (turns 3-12, 10 facts) matches all three query words, twice over,
    so a k=10 similarity call returns exactly them. Tier B (turns 0-2 and
    13-39, 30 facts) matches two query words: below the k=10 cut, inside
    the k=40 cut — the scattered evidence a narrow call misses, including
    the three earliest turns. Tier C (turns 40-44, 5 facts) matches no query
    word at all, so it stays below the k=40 cut and the wider call returns
    exactly the 40 facts that match.
    """
    for i in range(n):
        if i < 3:
            text = f"[TEST-9 T{i} ] quokka ledger wandering note number {i}."
        elif i < 13:
            text = (f"[TEST-9 T{i} ] quokka ledger alpha record number {i} "
                    f"about budget tracker milestone {i} quokka ledger alpha.")
        elif i < 40:
            text = (f"[TEST-9 T{i} ] quokka ledger record number {i} "
                    f"about budget tracker milestone {i}.")
        else:
            text = f"[TEST-9 T{i} ] solitary note number {i} about weather."
        _store(mem, "chrono", text)


class TestParseStoredTurn:
    def test_dated_prefix(self, mem):
        parsed = mem.parse_stored_turn(
            "[100K-1 T54 March-15-2024] user: hello")
        assert parsed == {"conversation": "100K-1", "turn_id": 54,
                          "turn_date": "March-15-2024"}

    def test_dateless_prefix(self, mem):
        parsed = mem.parse_stored_turn("[100K-1 T1 ] assistant: hello")
        assert parsed["conversation"] == "100K-1"
        assert parsed["turn_id"] == 1
        assert parsed["turn_date"] is None

    def test_bare_content_has_no_turn(self, mem):
        parsed = mem.parse_stored_turn("user: just a plain fact.")
        assert parsed == {"conversation": None, "turn_id": None,
                          "turn_date": None}

    def test_empty_content_has_no_turn(self, mem):
        parsed = mem.parse_stored_turn("")
        assert parsed["turn_id"] is None
        assert parsed["turn_date"] is None


class TestChronologicalMode:
    def test_returns_facts_oldest_first(self, mem):
        _store_scattered(mem)
        results = mem.recall_hybrid("quokka ledger alpha", k=10,
                                    chronological=True)
        seqs = [r["sequence"] for r in results]
        assert seqs == sorted(seqs)
        tids = [r["turn_id"] for r in results]
        assert tids == sorted(tids)

    def test_ordering_metadata_present(self, mem):
        _store_scattered(mem)
        results = mem.recall_hybrid("quokka ledger alpha", k=10,
                                    chronological=True)
        assert len(results) == 40
        for r in results:
            assert isinstance(r["sequence"], int)
            assert isinstance(r["turn_id"], int)
            # Only the first stored turn carries a date in this fixture's
            # data shape; the rest are dateless, and that is reported, not
            # hidden.
            assert r["turn_date"] is None or isinstance(r["turn_date"], str)
        assert results[0]["_retrieval"]["mode"] == "chronological"
        assert results[0]["_retrieval"]["effective_k"] == 40
        assert results[0]["_retrieval"]["requested_k"] == 10
        # Renamed with the BEAM ordering + contradiction fix: the key is
        # the event_sequence (the ledger position, same basis).
        assert results[0]["_retrieval"]["ordering"] == "event-sequence"

    def test_wider_breadth_retrieves_what_k10_misses(self, mem):
        _store_scattered(mem)
        plain = mem.recall_hybrid("quokka ledger alpha", k=10)
        chrono = mem.recall_hybrid("quokka ledger alpha", k=10,
                                   chronological=True)
        assert len(plain) == 10
        assert len(chrono) == 40
        plain_ids = {r["id"] for r in plain}
        chrono_ids = {r["id"] for r in chrono}
        # Same scoring, wider cut: the wider set must strictly contain
        # evidence the narrow call never saw.
        assert len(chrono_ids - plain_ids) >= 20
        # The three earliest, token-only facts are the scattered evidence a
        # k=10 call misses; the chronological call finds all of them.
        early = [r for r in chrono if r["turn_id"] in (0, 1, 2)]
        assert len(early) == 3
        assert not any(r.get("turn_id") in (0, 1, 2) for r in plain)

    def test_same_k_same_evidence_different_order(self, mem):
        _store_scattered(mem)
        plain40 = mem.recall_hybrid("quokka ledger alpha", k=40)
        chrono = mem.recall_hybrid("quokka ledger alpha", k=10,
                                   chronological=True)
        assert len(plain40) == len(chrono) == 40
        assert {r["id"] for r in plain40} == {r["id"] for r in chrono}
        assert [r["id"] for r in plain40] != [r["id"] for r in chrono]
        assert [r["sequence"] for r in chrono] == sorted(
            r["sequence"] for r in chrono)

    def test_scores_preserved(self, mem):
        _store_scattered(mem)
        plain40 = {r["id"]: r["score"] for r in
                   mem.recall_hybrid("quokka ledger alpha", k=40)}
        chrono = mem.recall_hybrid("quokka ledger alpha", k=10,
                                   chronological=True)
        for r in chrono:
            assert r["score"] == plain40[r["id"]]

    def test_breadth_ceiling_is_50(self, mem):
        _store_scattered(mem)
        results = mem.recall_hybrid("quokka ledger alpha", k=100,
                                    chronological=True)
        assert results[0]["_retrieval"]["effective_k"] == 50
        assert len(results) == 45  # only 45 facts exist in this store
        results50 = mem.recall_hybrid("quokka ledger alpha", k=50,
                                      chronological=True)
        assert results50[0]["_retrieval"]["effective_k"] == 50


class TestDefaultRecallUnchanged:
    def test_plain_call_is_similarity_order(self, mem):
        _store_scattered(mem)
        results = mem.recall_hybrid("quokka ledger alpha", k=10)
        scores = [r["score"] for r in results]
        assert scores == sorted(scores, reverse=True)

    def test_explicit_false_equals_omitted(self, mem):
        _store_scattered(mem)
        omitted = mem.recall_hybrid("quokka ledger alpha", k=10)
        explicit = mem.recall_hybrid("quokka ledger alpha", k=10,
                                     chronological=False)
        assert [r["id"] for r in omitted] == [r["id"] for r in explicit]
        assert [r["score"] for r in omitted] == [r["score"] for r in explicit]
        assert [r["content"] for r in omitted] == [r["content"] for r in explicit]

    def test_ordering_keys_present_in_plain_results(self, mem):
        # BEAM ordering + contradiction fix: every recall_hybrid result
        # carries ordering metadata now, not just chronological ones.
        # Plain results keep similarity order and scores; only additive
        # keys appear.
        _store_scattered(mem)
        results = mem.recall_hybrid("quokka ledger alpha", k=10)
        scores = [r["score"] for r in results]
        assert scores == sorted(scores, reverse=True)
        for r in results:
            assert isinstance(r["sequence"], int)
            assert r["sequence"] == r["event_sequence"]
            assert isinstance(r["turn_id"], int)
            assert "event_date" in r
            assert "valid_from" in r
            assert "valid_to" in r
            assert "superseded_by" in r
            assert "session_id" in r
            assert "role" in r
            assert r["_retrieval"].get("mode") is None

    def test_instructions_only_still_takes_precedence(self, mem):
        _store(mem, "beta",
               "Always format all code snippets with syntax highlighting "
               "when I ask about implementation details.")
        _store(mem, "beta", "The project deadline is March 15, 2024.")
        both = mem.recall_hybrid("anything at all", k=10,
                                 instructions_only=True, chronological=True)
        only = mem.recall_hybrid("anything at all", k=10,
                                 instructions_only=True)
        assert [r["id"] for r in both] == [r["id"] for r in only]
        assert len(both) == 1
        assert both[0]["standing_instruction"] is True


class TestDatelessAndPrefixlessTurns:
    def test_dateless_turns_order_by_ledger_sequence(self, mem):
        _store(mem, "chrono", "[TEST-9 T7 March-15-2024] quokka first dated turn.")
        _store(mem, "chrono", "[TEST-9 T8 ] quokka second dateless turn.")
        _store(mem, "chrono", "[TEST-9 T9 ] quokka third dateless turn.")
        results = mem.recall_hybrid("quokka", k=5, chronological=True)
        assert [r["turn_id"] for r in results] == [7, 8, 9]
        assert [r["turn_date"] for r in results] == [
            "March-15-2024", None, None]
        assert [r["sequence"] for r in results] == sorted(
            r["sequence"] for r in results)

    def test_prefixless_facts_still_order(self, mem):
        _store(mem, "chrono", "quokka first bare fact.")
        _store(mem, "chrono", "quokka second bare fact.")
        _store(mem, "chrono", "quokka third bare fact.")
        results = mem.recall_hybrid("quokka", k=5, chronological=True)
        assert len(results) == 3
        assert [r["turn_id"] for r in results] == [None, None, None]
        assert [r["turn_date"] for r in results] == [None, None, None]
        assert [r["content"] for r in results] == [
            "quokka first bare fact.",
            "quokka second bare fact.",
            "quokka third bare fact.",
        ]
        assert [r["sequence"] for r in results] == sorted(
            r["sequence"] for r in results)

    def test_mixed_prefix_and_bare_interleave_in_store_order(self, mem):
        _store(mem, "chrono", "[TEST-9 T2 ] quokka prefixed turn.")
        _store(mem, "chrono", "quokka bare fact between turns.")
        _store(mem, "chrono", "[TEST-9 T5 ] quokka later prefixed turn.")
        results = mem.recall_hybrid("quokka", k=5, chronological=True)
        assert [r["turn_id"] for r in results] == [2, None, 5]
        assert [r["sequence"] for r in results] == sorted(
            r["sequence"] for r in results)
