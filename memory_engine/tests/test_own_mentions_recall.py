"""own_mentions recall mode (BEAM 100K event_ordering, v3).

The defect: the evidence for "in what order did I bring up X?" is a few
user turns scattered across a ~290-turn conversation, and assistant turns
are half the corpus while never being evidence (all 230/230 source turns
in the BEAM 100K event_ordering set are user turns). Searching assistant
turns only lets them outrank true sources, and the question's stopwords
add nothing but noise to BM25. The v3 offline analysis measured the fix
as a BM25-only replication: user-only + content-words-only at k=40 gives
recall 26.9% -> 52.6%, hit 75% -> 95% (ANALYSIS.md, candidate (e6)).

These tests pin the engine half of the fix:

  * parse_stored_role reads the role label off a stored turn, or None
    when the fact carries no label;
  * content_words strips exactly the measured stopword list (length >= 3);
  * own_mentions returns only user-role facts (unlabelled facts kept),
    oldest first when combined with chronological, selects by BM25
    alone (the vector half is skipped — the v3 re-test measured it
    costing 11.3 points of recall), and reports the content-word BM25
    query it actually ran;
  * a plain call (no parameter, or own_mentions=False) is unchanged —
    same ids, same order, same scores, no new keys;
  * a query of stopwords only falls back to the verbatim query instead
    of scoring every fact 0.

The ranking gain itself (52.6% recall) is proven by the live v3 re-test
against the deployed server, not by these unit tests: these pin the
mechanism, the re-test measures the number.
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


def _store_role_turns(mem, n_each=12):
    """24 turns in ledger order, alternating user / assistant, sharing
    one rare token set — so a plain similarity call returns both roles
    and only the role filter can separate them."""
    for i in range(n_each):
        _store(mem, "own",
               f"[TEST-9 T{2 * i} ] user: quokka ledger budget tracker "
               f"note number {2 * i}.")
        _store(mem, "own",
               f"[TEST-9 T{2 * i + 1} ] assistant: quokka ledger budget "
               f"tracker note number {2 * i + 1}.")


class TestParseStoredRole:
    def test_beam_prefix_user(self, mem):
        assert mem.parse_stored_role(
            "[100K-1 T54 March-15-2024] user: hello") == "user"

    def test_beam_prefix_assistant(self, mem):
        assert mem.parse_stored_role("[100K-1 T1 ] assistant: hello") == "assistant"

    def test_beam_prefix_system(self, mem):
        assert mem.parse_stored_role("[100K-1 T1 ] system: hello") == "system"

    def test_bare_label(self, mem):
        assert mem.parse_stored_role("user: just a plain fact.") == "user"
        assert mem.parse_stored_role("assistant: just a plain fact.") == "assistant"

    def test_no_label_is_none_not_guessed(self, mem):
        assert mem.parse_stored_role(
            "[TEST-9 T7 ] quokka first dated turn.") is None
        assert mem.parse_stored_role("quokka first bare fact.") is None
        assert mem.parse_stored_role("") is None

    def test_label_is_case_insensitive(self, mem):
        assert mem.parse_stored_role("[TEST-9 T1 ] User: hello") == "user"


class TestContentWords:
    def test_beam_ordering_question(self, mem):
        assert mem.content_words(
            "In what order did I bring up different aspects of my "
            "personal budget tracker") == [
                "bring", "personal", "budget", "tracker"]

    def test_second_beam_question_shape(self, mem):
        assert mem.content_words(
            "In what order did I bring up different aspects of my "
            "patent process") == ["bring", "patent", "process"]

    def test_stopwords_only_is_empty(self, mem):
        assert mem.content_words("in what order") == []

    def test_short_tokens_dropped(self, mem):
        assert mem.content_words("I did it on AI") == []


class TestOwnMentionsMode:
    def test_returns_only_user_facts_oldest_first(self, mem):
        _store_role_turns(mem)
        results = mem.recall_hybrid("quokka ledger budget tracker", k=10,
                                    chronological=True, own_mentions=True)
        assert len(results) == 12
        assert all(r["role"] == "user" for r in results)
        assert [r["turn_id"] for r in results] == list(range(0, 24, 2))
        assert [r["sequence"] for r in results] == sorted(
            r["sequence"] for r in results)

    def test_plain_chronological_returns_both_roles(self, mem):
        _store_role_turns(mem)
        results = mem.recall_hybrid("quokka ledger budget tracker", k=10,
                                    chronological=True)
        assert len(results) == 24
        # Ordering metadata is now annotated on every result, so the mix
        # is checked via the role key itself, not via stored content.
        assert {r["role"] for r in results} == {"user", "assistant"}
        contents = " ".join(r["content"] for r in results)
        assert contents.count("user: quokka") == 12
        assert contents.count("assistant: quokka") == 12

    def test_reports_content_word_bm25_query_and_mode(self, mem):
        _store_role_turns(mem)
        results = mem.recall_hybrid("quokka ledger budget tracker", k=10,
                                    chronological=True, own_mentions=True)
        retrieval = results[0]["_retrieval"]
        assert retrieval["mode"] == "chronological+own_mentions"
        assert retrieval["own_mentions"] is True
        assert retrieval["role_filter"] == "user"
        assert retrieval["bm25_query"] == "quokka ledger budget tracker"
        assert retrieval["effective_k"] == 40
        # Renamed with the BEAM ordering + contradiction fix: the key is
        # the event_sequence (the ledger position, same basis).
        assert retrieval["ordering"] == "event-sequence"

    def test_vector_half_is_skipped_in_own_mentions(self, mem):
        """The v3 re-test measured the vector half costing 11.3 points of
        recall on the BEAM ordering set (BM25-alone 0.5235 vs hybrid
        0.4105, same 40 questions), so the mode selects by BM25 alone.
        The skip must be visible in the retrieval report, not silent —
        and the plain hybrid next to it must still run both halves."""
        _store_role_turns(mem)
        own = mem.recall_hybrid("quokka ledger budget tracker", k=10,
                                chronological=True, own_mentions=True)
        retrieval = own[0]["_retrieval"]
        assert retrieval["selection"] == "bm25_only"
        assert retrieval["degraded_to"] == "bm25_only"
        assert retrieval["vector_ran"] is False
        assert retrieval["bm25_ran"] is True
        plain = mem.recall_hybrid("quokka ledger budget tracker", k=10,
                                  chronological=True)
        assert plain[0]["_retrieval"]["vector_ran"] is True
        assert plain[0]["_retrieval"]["bm25_ran"] is True
        assert plain[0]["_retrieval"]["degraded_to"] == "both"

    def test_standalone_without_chronological(self, mem):
        _store_role_turns(mem)
        results = mem.recall_hybrid("quokka ledger budget tracker", k=5,
                                    own_mentions=True)
        assert len(results) == 5
        assert all(r["role"] == "user" for r in results)
        assert results[0]["_retrieval"]["mode"] == "own_mentions"
        assert results[0]["_retrieval"]["bm25_query"] == (
            "quokka ledger budget tracker")

    def test_unlabelled_facts_are_kept(self, mem):
        _store_role_turns(mem)
        for i in range(3):
            _store(mem, "own",
                   f"quokka ledger budget tracker bare note {i}.")
        results = mem.recall_hybrid("quokka ledger budget tracker", k=10,
                                    chronological=True, own_mentions=True)
        assert len(results) == 15  # 12 user turns + 3 bare facts
        assert sum(1 for r in results if r["role"] is None) == 3
        assert all(r["role"] in ("user", None) for r in results)

    def test_stopwords_only_query_falls_back_to_verbatim(self, mem):
        _store_role_turns(mem)
        results = mem.recall_hybrid("in what order", k=10,
                                    chronological=True, own_mentions=True)
        assert len(results) > 0
        assert results[0]["_retrieval"]["bm25_query"] == "in what order"


class TestDefaultRecallUnchanged:
    def test_explicit_false_equals_omitted(self, mem):
        _store_role_turns(mem)
        omitted = mem.recall_hybrid("quokka ledger budget tracker", k=10,
                                    chronological=True)
        explicit = mem.recall_hybrid("quokka ledger budget tracker", k=10,
                                     chronological=True, own_mentions=False)
        assert [r["id"] for r in omitted] == [r["id"] for r in explicit]
        assert [r["score"] for r in omitted] == [r["score"] for r in explicit]
        assert [r["content"] for r in omitted] == [r["content"] for r in explicit]

    def test_plain_hybrid_unchanged(self, mem):
        _store_role_turns(mem)
        omitted = mem.recall_hybrid("quokka ledger budget tracker", k=10)
        explicit = mem.recall_hybrid("quokka ledger budget tracker", k=10,
                                     own_mentions=False)
        assert [r["id"] for r in omitted] == [r["id"] for r in explicit]
        assert [r["score"] for r in omitted] == [r["score"] for r in explicit]

    def test_no_own_mentions_keys_leak_into_plain_results(self, mem):
        _store_role_turns(mem)
        plain = mem.recall_hybrid("quokka ledger budget tracker", k=10,
                                  chronological=True)
        for r in plain:
            # Ordering metadata (role included) is annotated on every
            # result now; only the own_mentions mode keys stay out.
            assert "role" in r
            assert r["_retrieval"].get("own_mentions") is None
            assert r["_retrieval"].get("bm25_query") is None
            assert r["_retrieval"].get("role_filter") is None
        assert plain[0]["_retrieval"]["mode"] == "chronological"

    def test_instructions_only_still_takes_precedence(self, mem):
        _store(mem, "beta",
               "Always format all code snippets with syntax highlighting "
               "when I ask about implementation details.")
        _store(mem, "beta", "The project deadline is March 15, 2024.")
        both = mem.recall_hybrid("anything at all", k=10,
                                 instructions_only=True, chronological=True,
                                 own_mentions=True)
        only = mem.recall_hybrid("anything at all", k=10,
                                 instructions_only=True)
        assert [r["id"] for r in both] == [r["id"] for r in only]
        assert len(both) == 1
        assert both[0]["standing_instruction"] is True
