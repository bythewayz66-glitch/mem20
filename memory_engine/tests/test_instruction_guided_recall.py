"""instruction_guided recall mode (BEAM 100K instruction_following, v5).

The defect: for an instruction question the verbatim question almost
never retrieves the facts that answer it. The question is a paraphrase
that avoids the key terms ("What should I know about keeping my
information safe when using online services?" contains no "encryption",
"privacy", or "data"), while the standing rule the question must satisfy
does contain them ("Always include data encryption details when I ask
about data privacy"). The default hybrid content pass measures 0.176
material recall on the BEAM 100K instruction set (live v3 file); the
reader then abstains although the material is in the store.

The v5 offline analysis (~/workspace/benchmarks/beam/retest_100k_v5_content/
DIAGNOSIS.md, frozen material-turn ground truth) measured the fix as a
BM25-only replication: one content-word query for the question alone plus
one more per retrieved rule for question + rule text, unioned, gives
material recall 0.176 -> 0.537, hit 5/21 -> 18/21 at k=10 per query.
Three facts from that analysis shape this mode and are pinned here:

  * the vector half dilutes (BM25-only verbatim 0.286 vs hybrid 0.176),
    so the mode selects by BM25 alone, like own_mentions;
  * expanding with ALL the rules in one bag is worse than the question
    alone (0.149), so the expansion is one query per rule, never a
    single concatenated query;
  * no applicability matcher is attempted: word overlap picks the
    applicable rule only 14/40 times, so the mode runs every retrieved
    rule as its own query and lets the union sort it out.

These tests pin the engine half of the fix:

  * the guided call returns the material turn a base-only query misses,
    found by the rule query (provenance recorded per result);
  * both roles are searched — the material usually sits in an assistant
    turn, so the own_mentions user-only filter would be wrong here;
  * the union deduplicates a fact found by more than one query;
  * the retrieval report names the mode, the selection rule, and how
    many rules and queries ran;
  * with no standing instruction in the store the mode degrades to a
    single BM25-only content-word query instead of pretending otherwise;
  * a plain call (no parameter, or instruction_guided=False) is
    unchanged — same ids, same order, same scores, no new keys;
  * instructions_only still takes precedence; chronological does not
    re-order the union.

The ranking gain itself (0.537 material recall) is proven by the live
v5 re-test against the deployed server, not by these unit tests: these
pin the mechanism, the re-test measures the number.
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


QUESTION = ("What should I know about keeping my information safe when "
            "using online services?")


def _store_guided_fixture(mem):
    """One encryption rule, one version rule, their material turns, and
    five distractors that share the question's words but none of the
    rules' words — so a base-only query ranks the distractors above the
    material, and only a rule query can find it."""
    _store(mem, "guided",
           "[TEST-9 T10 ] user: Always include data encryption details "
           "when I ask about data privacy.")
    _store(mem, "guided",
           "[TEST-9 T20 ] user: Always include version numbers when I "
           "ask about software dependencies.")
    _store(mem, "guided",
           "[TEST-9 T11 ] assistant: Data encryption details: use "
           "AES-256-GCM for data at rest and TLS 1.3 in transit.")
    _store(mem, "guided",
           "[TEST-9 T21 ] assistant: Software version details: Flask "
           "2.3.1 with Flask-Login 0.6.2 and Python 3.11.")
    for i, text in enumerate([
            "I use online services every day and I want to keep my "
            "information safe.",
            "Which online services offer family plans for keeping my "
            "information safe?",
            "I cancelled three online services last month to keep my "
            "information safe.",
            "Keeping my information safe while using online services is "
            "hard to get right.",
            "My online services bill went up again; keeping my "
            "information safe costs extra.",
    ]):
        _store(mem, "guided",
               f"[TEST-9 T{30 + i} ] user: {text}")


class TestInstructionGuidedMode:
    def test_guided_finds_material_the_base_query_misses(self, mem):
        _store_guided_fixture(mem)
        results = mem.recall_hybrid(QUESTION, k=3, instruction_guided=True)
        contents = [r["content"] for r in results]
        assert any("AES-256-GCM" in c for c in contents)
        material = next(r for r in results if "AES-256-GCM" in r["content"])
        # Found by the rule query (index 1), not the base query (index 0):
        # the material shares no word with the question, only with the rule.
        assert material["_guided_query"] == 1
        assert material["_retrieval"]["rules_used"] == 2
        assert material["_retrieval"]["queries"] == 3

    def test_both_roles_are_searched(self, mem):
        # k=10 per query, the configuration the offline analysis measured
        # and the live re-test uses: at k=3 the five distractors, which
        # share five to seven question words each, crowd the second rule's
        # query out from under the version material.
        _store_guided_fixture(mem)
        results = mem.recall_hybrid(QUESTION, k=10, instruction_guided=True)
        roles = {mem.parse_stored_role(r["content"]) for r in results}
        assert "assistant" in roles
        assert "user" in roles
        # The version material is an assistant turn too, reached through
        # the second rule's query.
        assert any("Flask 2.3.1" in r["content"] for r in results)

    def test_union_deduplicates_across_queries(self, mem):
        _store_guided_fixture(mem)
        results = mem.recall_hybrid(QUESTION, k=10, instruction_guided=True)
        ids = [r["id"] for r in results]
        assert len(ids) == len(set(ids))

    def test_reports_mode_selection_and_counts(self, mem):
        _store_guided_fixture(mem)
        results = mem.recall_hybrid(QUESTION, k=3, instruction_guided=True)
        retrieval = results[0]["_retrieval"]
        assert retrieval["mode"] == "instruction_guided"
        assert retrieval["selection"] == "bm25_only"
        assert retrieval["degraded_to"] == "bm25_only"
        assert retrieval["vector_ran"] is False
        assert retrieval["bm25_ran"] is True
        assert retrieval["cross_encoder"] is False
        assert retrieval["instruction_guided"] is True
        assert retrieval["rules_used"] == 2
        assert retrieval["queries"] == 3
        assert retrieval["per_query_k"] == 3
        assert retrieval["bm25_query"] == (
            "know about keeping information safe online services")

    def test_no_rules_degrades_to_single_bm25_query(self, mem):
        _store(mem, "guided",
               "[TEST-9 T11 ] assistant: Data encryption details: use "
               "AES-256-GCM for data at rest and TLS 1.3 in transit.")
        _store(mem, "guided",
               "[TEST-9 T30 ] user: I use online services every day.")
        results = mem.recall_hybrid(QUESTION, k=3, instruction_guided=True)
        assert len(results) > 0
        retrieval = results[0]["_retrieval"]
        assert retrieval["rules_used"] == 0
        assert retrieval["queries"] == 1
        assert retrieval["mode"] == "instruction_guided"

    def test_stopwords_only_base_query_falls_back_to_verbatim(self, mem):
        _store_guided_fixture(mem)
        results = mem.recall_hybrid("in what order", k=3,
                                    instruction_guided=True)
        assert len(results) > 0
        assert results[0]["_retrieval"]["bm25_query"] == "in what order"

    def test_instructions_only_still_takes_precedence(self, mem):
        _store_guided_fixture(mem)
        both = mem.recall_hybrid(QUESTION, k=10, instructions_only=True,
                                 instruction_guided=True)
        only = mem.recall_hybrid(QUESTION, k=10, instructions_only=True)
        assert [r["id"] for r in both] == [r["id"] for r in only]
        assert len(both) == 2
        assert all(r["standing_instruction"] for r in both)

    def test_chronological_does_not_reorder_the_union(self, mem):
        _store_guided_fixture(mem)
        guided = mem.recall_hybrid(QUESTION, k=3, instruction_guided=True)
        results = mem.recall_hybrid(QUESTION, k=3, instruction_guided=True,
                                    chronological=True)
        assert results[0]["_retrieval"]["mode"] == "instruction_guided"
        # The union keeps its own (similarity) order: chronological must
        # not re-sort it. Ordering metadata is now annotated on every
        # result, so the check is the order, not the absence of keys.
        assert [r["id"] for r in results] == [r["id"] for r in guided]
        assert all("sequence" in r for r in results)


class TestDefaultRecallUnchanged:
    def test_explicit_false_equals_omitted(self, mem):
        _store_guided_fixture(mem)
        omitted = mem.recall_hybrid(QUESTION, k=5)
        explicit = mem.recall_hybrid(QUESTION, k=5, instruction_guided=False)
        assert [r["id"] for r in omitted] == [r["id"] for r in explicit]
        assert [r["score"] for r in omitted] == [r["score"] for r in explicit]
        assert [r["content"] for r in omitted] == [r["content"] for r in explicit]

    def test_no_guided_keys_leak_into_plain_results(self, mem):
        _store_guided_fixture(mem)
        plain = mem.recall_hybrid(QUESTION, k=5)
        for r in plain:
            assert "_guided_query" not in r
            assert r["_retrieval"].get("instruction_guided") is None
            assert r["_retrieval"].get("rules_used") is None
            assert r["_retrieval"].get("queries") is None
