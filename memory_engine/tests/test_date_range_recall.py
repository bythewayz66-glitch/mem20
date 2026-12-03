"""Date-range filter, time-aware routing, and the preference boost.

event_date_from / event_date_to filter candidates by event_date BEFORE
the top-k cut; time_aware=True routes a time/ordering query to
chronological k=45; a preference-seeking query adds a fixed +0.005 RRF
bonus to preference-tagged candidates, and a non-preference query gets
exactly zero boost.
"""

from __future__ import annotations

import importlib
import sys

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


def _store(mem, content, event_date=None, topic="dates", **kw):
    return mem.remember(topic=topic, content=content,
                        epistemic_status="user_stated",
                        event_date=event_date, **kw)


def _store_dated(mem):
    _store(mem, "quokka ledger january note.", "2024-01-10")
    _store(mem, "quokka ledger february note.", "2024-02-10")
    _store(mem, "quokka ledger march note.", "2024-03-10")


class TestDateRangeFilter:
    def test_in_range_kept_out_of_range_dropped(self, mem):
        _store_dated(mem)
        results = mem.recall_hybrid(
            "quokka ledger", k=10,
            event_date_from="2024-02-01", event_date_to="2024-02-29")
        assert len(results) == 1
        assert "february" in results[0]["content"]
        assert results[0]["event_date"] == "2024-02-10"

    def test_open_ended_bounds(self, mem):
        _store_dated(mem)
        after = mem.recall_hybrid("quokka ledger", k=10,
                                  event_date_from="2024-02-01")
        assert {r["event_date"] for r in after} == {"2024-02-10", "2024-03-10"}
        before = mem.recall_hybrid("quokka ledger", k=10,
                                   event_date_to="2024-01-31")
        assert [r["event_date"] for r in before] == ["2024-01-10"]

    def test_empty_range_returns_no_facts(self, mem):
        _store_dated(mem)
        results = mem.recall_hybrid(
            "quokka ledger", k=10,
            event_date_from="2025-01-01", event_date_to="2025-12-31")
        assert results == []

    def test_date_from_date_to_aliases(self, mem):
        _store_dated(mem)
        results = mem.recall_hybrid(
            "quokka ledger", k=10,
            date_from="2024-02-01", date_to="2024-02-29")
        assert len(results) == 1
        assert "february" in results[0]["content"]

    def test_invalid_range_raises(self, mem):
        _store_dated(mem)
        with pytest.raises(ValueError):
            mem.recall_hybrid("quokka ledger", k=10,
                              event_date_from="not-a-date")
        with pytest.raises(ValueError):
            mem.recall_hybrid("quokka ledger", k=10,
                              event_date_from="2024-03-01",
                              event_date_to="2024-01-01")

    def test_filter_applies_before_the_top_k_cut(self, mem):
        # Five out-of-range facts outrank the one in-range fact on
        # similarity; with k=2 and a February range the in-range fact
        # must still surface, because the range narrows the pool first.
        for i in range(5):
            _store(mem, f"quokka ledger alpha alpha alpha report {i}.",
                   "2024-01-01")
        target = _store(mem, "quokka ledger note.", "2024-02-10")
        plain = mem.recall_hybrid("quokka ledger alpha", k=2)
        assert target["id"] not in [r["id"] for r in plain]
        ranged = mem.recall_hybrid(
            "quokka ledger alpha", k=2,
            event_date_from="2024-02-01", event_date_to="2024-02-29")
        assert [r["id"] for r in ranged] == [target["id"]]

    def test_no_range_changes_nothing(self, mem):
        _store_dated(mem)
        plain = mem.recall_hybrid("quokka ledger", k=10)
        assert len(plain) == 3
        assert plain[0]["_retrieval"].get("date_filtered_out") is None


class TestTimeAwareRouting:
    def _store_scattered(self, mem, n=12):
        for i in range(n):
            _store(mem, f"[TEST-9 T{i} ] quokka ledger alpha turn {i} "
                        f"about budget tracker.", topic="chrono")

    def test_time_query_forces_chronological_k45(self, mem):
        self._store_scattered(mem)
        results = mem.recall_hybrid(
            "in what order did I bring up quokka ledger alpha", k=5,
            time_aware=True)
        assert len(results) == 12
        assert results[0]["_retrieval"]["mode"] == "chronological"
        assert results[0]["_retrieval"]["effective_k"] == 45
        assert results[0]["_retrieval"]["chronological_forced_by_time_query"] is True
        assert results[0]["_retrieval"]["time_query"] is True
        assert results[0]["_retrieval"]["ordering_query"] is True
        seqs = [r["event_sequence"] for r in results]
        assert seqs == sorted(seqs)

    def test_temporal_arithmetic_query_not_forced_by_time_aware(self, mem):
        # BEAM 100K v6 retest: time_aware forcing chronological k=45 on
        # temporal-arithmetic questions scored 5.0 vs 16.9 for plain
        # k=40, so forcing is ordering-only. A "when did I start" / "how
        # many days between" question with time_aware=True must return
        # plain recall, even though it IS a time query.
        self._store_scattered(mem)
        plain = mem.recall_hybrid(
            "when did I start quokka ledger alpha", k=5)
        aware = mem.recall_hybrid(
            "when did I start quokka ledger alpha", k=5, time_aware=True)
        assert [r["id"] for r in plain] == [r["id"] for r in aware]
        assert aware[0]["_retrieval"].get("mode") is None
        assert aware[0]["_retrieval"]["time_query"] is True
        assert aware[0]["_retrieval"]["ordering_query"] is False
        assert aware[0]["_retrieval"]["chronological_forced_by_time_query"] is False
        between = mem.recall_hybrid(
            "how many days passed between quokka ledger alpha and beta",
            k=5, time_aware=True)
        assert between[0]["_retrieval"].get("mode") is None
        assert between[0]["_retrieval"]["chronological_forced_by_time_query"] is False

    def test_non_time_query_unchanged_by_time_aware(self, mem):
        self._store_scattered(mem)
        plain = mem.recall_hybrid("quokka ledger alpha budget tracker", k=5)
        aware = mem.recall_hybrid("quokka ledger alpha budget tracker", k=5,
                                  time_aware=True)
        assert [r["id"] for r in plain] == [r["id"] for r in aware]
        assert aware[0]["_retrieval"].get("mode") is None
        assert aware[0]["_retrieval"]["time_query"] is False
        assert aware[0]["_retrieval"]["chronological_forced_by_time_query"] is False

    def test_time_query_without_time_aware_is_not_forced(self, mem):
        self._store_scattered(mem)
        results = mem.recall_hybrid(
            "in what order did I bring up quokka ledger alpha", k=5)
        assert results[0]["_retrieval"].get("mode") is None
        assert results[0]["_retrieval"]["time_query"] is False


class TestPreferenceBoost:
    def _store_pair(self, mem):
        tagged = _store(
            mem, "Alice dislikes spicy food quokka ledger dinner.",
            topic="boost", tags=["preference"])
        untagged = _store(
            mem, "quokka ledger dinner dinner dinner food food food "
                 "quokka ledger report.", topic="boost")
        return tagged, untagged

    def test_boost_moves_tagged_fact_above_near_tied_untagged(self, mem):
        tagged, untagged = self._store_pair(mem)
        plain = mem.recall_hybrid("quokka ledger dinner food", k=2,
                                  topic="boost")
        assert [r["id"] for r in plain] == [untagged["id"], tagged["id"]]
        assert plain[0]["_retrieval"]["preference_boost_applied"] is False
        assert plain[0]["_retrieval"]["preference_boost"] == 0.0
        boosted = mem.recall_hybrid(
            "recommend quokka ledger dinner food", k=2, topic="boost")
        assert [r["id"] for r in boosted] == [tagged["id"], untagged["id"]]
        assert boosted[0]["_retrieval"]["preference_boost_applied"] is True
        assert boosted[0]["_retrieval"]["preference_boost"] == 0.005
        assert boosted[0]["_retrieval"]["preference_boosted"] == 1

    def test_boost_is_zero_on_non_preference_query(self, mem):
        tagged, untagged = self._store_pair(mem)
        plain = mem.recall_hybrid("quokka ledger dinner food", k=2,
                                  topic="boost")
        scored = {r["id"]: r["score"] for r in plain}
        again = mem.recall_hybrid("quokka ledger dinner food", k=2,
                                  topic="boost")
        assert {r["id"]: r["score"] for r in again} == scored
        assert again[0]["_retrieval"]["preference_boost"] == 0.0
        assert again[0]["_retrieval"]["preference_boosted"] == 0
