"""Decision rules at the decision point (Decision Context, arXiv 2611.08644).

The defect: a correction arrives in the store as one more fact, competing
with the stale fact it corrects. Handed both values with no rule for which
wins, the BEAM knowledge_update reader abstained on 82/180 questions (46%),
and in 48 of those the updated turn WAS in the retrieved top 10. The fix is
placement, not more retrieval: the rules that govern how the retrieved
memories are to be used arrive FIRST, as instructions at the decision point.

These tests pin the engine half:

  * recall_decision_rules always returns the standing recency rule first,
    even in a store with no stored rule at all;
  * the stored standing instructions follow it, oldest first, with the
    storage prefix stripped, and a topic filter applies to the stored
    rules only — the recency rule governs every topic;
  * calling it changes nothing in the store: no fact is created, tagged,
    or rewritten, and default recall behaviour is unchanged.

The measured number (BEAM / LongMemEval knowledge_update before/after)
is proven by the re-test against the deployed server, not by these tests:
these pin the surface, the re-test measures the number.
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


RULE_A = ("Always format all code snippets with syntax highlighting when I "
          "ask about implementation details.")
RULE_B = ("Always include version numbers when I ask about software "
          "dependencies or libraries used.")


class TestRecencyRuleAlwaysPresent:
    def test_empty_store_still_returns_the_recency_rule(self, mem):
        rules = mem.recall_decision_rules()
        assert len(rules) == 1
        assert rules[0]["rule_kind"] == "recency"
        assert "later turn or session is the current value" in rules[0]["rule"]
        assert "do not abstain merely because" in rules[0]["rule"]

    def test_recency_rule_text_is_the_engine_constant(self, mem):
        assert mem.recall_decision_rules()[0]["rule"] == mem.DECISION_RULE_RECENCY


class TestStoredRulesFollow:
    def test_stored_instructions_follow_oldest_first(self, mem):
        _store(mem, "t", RULE_A)
        _store(mem, "t", "The project deadline is March 15, 2024.")
        _store(mem, "t", RULE_B)
        rules = mem.recall_decision_rules()
        assert [r["rule_kind"] for r in rules] == [
            "recency", "standing_instruction", "standing_instruction"]
        assert rules[1]["rule"] == RULE_A
        assert rules[2]["rule"] == RULE_B

    def test_stored_rule_body_is_stripped_of_the_storage_prefix(self, mem):
        _store(mem, "t", "[100K-1 T54 March-15-2024] user: " + RULE_A)
        rules = mem.recall_decision_rules()
        assert rules[1]["rule"] == RULE_A
        assert rules[1]["rule_kind"] == "standing_instruction"
        assert rules[1]["standing_instruction"] is True

    def test_topic_filter_applies_to_stored_rules_only(self, mem):
        # Topics "alpha"/"beta" share no substring: the engine's topic
        # filter is a substring match, so a one-letter topic would match
        # both and prove nothing.
        _store(mem, "beta", RULE_A)
        rules = mem.recall_decision_rules(topic="alpha")
        assert len(rules) == 1
        assert rules[0]["rule_kind"] == "recency"
        rules = mem.recall_decision_rules(topic="beta")
        assert len(rules) == 2

    # NOTE: no supersede test here. supersede() appends a marker row but
    # never rewrites the original ledger record, so the superseded rule is
    # still returned by type-based recall — verified live while writing
    # these tests (the replacement also inherits the old tags). That is a
    # pre-existing ledger-semantics question, not this change: fixing it
    # would change what supersede means for every caller, so it needs its
    # own decision and issue rather than riding along with decision rules.



class TestNoSideEffects:
    def test_calling_it_writes_nothing(self, mem):
        _store(mem, "t", RULE_A)
        _store(mem, "t", "The project deadline is March 15, 2024.")
        before = [dict(r) for r in mem._load_ledger()]
        mem.recall_decision_rules()
        mem.recall_decision_rules(topic="t")
        after = [dict(r) for r in mem._load_ledger()]
        assert before == after

    def test_default_recall_is_unchanged(self, mem):
        _store(mem, "t", RULE_A)
        _store(mem, "t", "The project deadline is March 15, 2024.")
        results = mem.recall_hybrid("deadline", k=5)
        assert results
        assert not any(r.get("decision_rule") for r in results)
        assert not any("later turn or session" in (r.get("content") or "")
                       for r in results)
