"""Standing instructions at ingest (BEAM 100K instruction_following).

The defect: a standing rule stated in an early turn ("Always format all code
snippets with syntax highlighting when I ask about implementation details.")
is not retrievable by similarity search — the later question shares none of
its words. These tests pin the fix at three levels:

  * the detector: real BEAM-style rule turns are recognised, and assistant
    acknowledgements that echo the rule (mislabelled as user turns in the
    BEAM data) are rejected;
  * the write path: a rule stored through remember() carries the
    standing-instruction tag durably and is retrievable by type, while
    default recall behaviour is unchanged;
  * the backfill: stores ingested before this fix gain the tag in place,
    idempotently, without duplicating or rewriting any fact.
"""

from __future__ import annotations

import importlib
import os
import sys

import pytest

sys.path.insert(0, os.path.dirname(os.path.dirname(os.path.abspath(__file__))))

# Real BEAM 100K instruction turns (verbatim from the data, with the
# "->->" annotation the ingest stored alongside them).
BEAM_RULES = [
    "Always format all code snippets with syntax highlighting when I ask about implementation details. ->-> 1,25",
    'Always include version numbers when I ask about software dependencies or libraries used. ->-> 2,26',
    'Always format dates as "Month Day, Year" when I ask about timeline details. ->-> 1,22',
    "Always provide percentage improvements when I ask about editing progress. ->-> 2,23",
    "Always include cultural context when I ask about social norms. ->-> 2,23",
    "Always confirm allergy information when I ask about snack options. ->-> 2,23",
    "Always use APA 7th edition citation style when I ask about formatting references. ->-> 2,23",
    "Always use bullet points for lists when I ask about formatting options. ->-> 1,22",
]

# Real BEAM 100K acknowledgement turns filed as user turns in the data.
# Each echoes a rule; none states one.
BEAM_ACKS = [
    "Got it! Just let me know what specific implementation details or code snippets you need help with, and I'll make sure to format them with syntax highlighting.",
    "Got it! I'll make sure to include the cultural context when talking to my family about the potential failure of the startup. Thanks for the detailed guidance!",
    "Got it! Thanks for laying out the timeline and key dates. Just to confirm:\n\n- **Non-Provisional Patent Filing Deadline**: November 10, 2024.\n\nThis looks good. I'll make sure to stick to these dates to keep everything on track.",
    "Thanks for the detailed steps! I'll make sure to ask everyone about their allergies and document them.",
    "Got it! When discussing event participation, I'll always include attendance numbers. Let's apply this to your scenario.",
    "Got it! I'll always confirm the budget caps when discussing holiday spending. Let's proceed with the $450 budget.",
    "Understood! When providing release details, I will always include the deployment timestamps.",
    "Yeah, let's go with those steps. I'll focus on refining my resume and cover letter first, then get feedback from Patrick and Greg.",
]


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


class TestDetectorTruePositives:
    """Real rule turns — BEAM wording and general directive shapes."""

    @pytest.mark.parametrize("rule", BEAM_RULES)
    def test_beam_rule_turns_detected(self, mem, rule):
        assert mem.is_standing_instruction(rule)

    @pytest.mark.parametrize("rule", BEAM_RULES)
    def test_beam_rule_turns_detected_in_stored_form(self, mem, rule):
        # The ingest stores "[100K-1 T54 <date>] user: <turn>"; the detector
        # must see through the storage prefix and the trailing annotation.
        stored = f"[100K-1 T54 March-15-2024] user: {rule}"
        assert mem.is_standing_instruction(stored)

    @pytest.mark.parametrize("rule", [
        "Never share my phone number when I ask about contact details.",
        "From now on, always include version numbers in your answers.",
        "When I ask about scheduling, always confirm the time zone.",
        "Whenever I ask about progress, provide percentage improvements.",
        "Make sure to always format dates as Month Day, Year.",
        "I want you to always use bullet points for lists.",
        "Please always include tool names when I ask about software used.",
        "From now on, never use jargon when I ask about legal terms.",
    ])
    def test_general_directive_shapes_detected(self, mem, rule):
        assert mem.is_standing_instruction(rule)


class TestDetectorFalsePositives:
    """Acknowledgements, questions, and narratives must never be tagged."""

    @pytest.mark.parametrize("ack", BEAM_ACKS)
    def test_beam_acknowledgement_turns_rejected(self, mem, ack):
        assert not mem.is_standing_instruction(ack)

    @pytest.mark.parametrize("ack", BEAM_ACKS)
    def test_beam_acks_rejected_in_stored_form(self, mem, ack):
        # The mislabelled turns reach the detector filed as user turns.
        stored = f"[100K-1 T56 ] user: {ack}"
        assert not mem.is_standing_instruction(stored)

    @pytest.mark.parametrize("text", [
        "hmm, so how do I ensure the transactions query always returns a list even if no transactions exist?",
        "I'm trying to understand why the centroid is always inside the triangle regardless of type, can you explain it?",
        "I've always been someone who prioritizes submitting work early to avoid last-minute stress.",
        "I'm trying to improve the site speed, and I've been tracking the performance metrics as you instructed, always reporting exact numbers when asked.",
        "Sure, let's break it down for my budget tracker project.",
        "I've been studying triangle geometry and I want to know how to apply medians to calculate area, can you help me with that?",
        "hmm, can you show me an example using a non-right-angled triangle to compare these methods?",
        "The project deadline is March 15, 2024, and I need a schedule.",
        "",
        "Always",
    ])
    def test_non_rule_turns_rejected(self, mem, text):
        assert not mem.is_standing_instruction(text)


class TestStoreTimeTagging:
    """A rule stored through remember() carries the tag; other facts don't."""

    def test_rule_fact_is_tagged_at_store(self, mem):
        rec = _store(mem, "t", BEAM_RULES[0])
        assert mem.STANDING_INSTRUCTION_TAG in rec["tags"]

    def test_ordinary_fact_is_not_tagged(self, mem):
        rec = _store(mem, "t", "The project deadline is March 15, 2024.")
        assert mem.STANDING_INSTRUCTION_TAG not in rec["tags"]

    def test_acknowledgement_is_not_tagged_at_store(self, mem):
        rec = _store(mem, "t", BEAM_ACKS[0])
        assert mem.STANDING_INSTRUCTION_TAG not in rec["tags"]

    def test_caller_tags_are_kept_and_caller_list_not_mutated(self, mem):
        tags = ["beam", "100K"]
        rec = _store(mem, "t", BEAM_RULES[0], tags=tags)
        assert rec["tags"][:2] == ["beam", "100K"]
        assert mem.STANDING_INSTRUCTION_TAG in rec["tags"]
        assert tags == ["beam", "100K"]

    def test_tag_survives_a_restart(self, mem, tmp_path, monkeypatch):
        _store(mem, "t", BEAM_RULES[0])
        _store(mem, "t", "The project deadline is March 15, 2024.")
        # Simulate a restart: drop the module, re-import against the same
        # store directory, and read the tag back from the ledger.
        for mod in [m for m in list(sys.modules) if m == "memory"]:
            del sys.modules[mod]
        reloaded = importlib.import_module("memory")
        rows = [r for r in reloaded._load_ledger()
                if r.get("action") == "remember"]
        assert len(rows) == 2
        assert mem.STANDING_INSTRUCTION_TAG in rows[0]["tags"]
        assert mem.STANDING_INSTRUCTION_TAG not in rows[1]["tags"]

    def test_tag_is_in_the_retrieval_indexes(self, mem):
        _store(mem, "t", BEAM_RULES[0])
        _store(mem, "t", "The project deadline is March 15, 2024.")
        meta = mem._load_vector_meta()
        corpus = mem._load_bm25_corpus()
        if meta:
            assert mem.STANDING_INSTRUCTION_TAG in meta[0]["tags"]
            assert mem.STANDING_INSTRUCTION_TAG not in meta[1]["tags"]
        if corpus:
            assert mem.STANDING_INSTRUCTION_TAG in corpus[0]["tags"]
            assert mem.STANDING_INSTRUCTION_TAG not in corpus[1]["tags"]


class TestRetrievalByType:
    """instructions_only returns the rule with no similarity query."""

    def _seed(self, mem):
        _store(mem, "t", BEAM_RULES[0])
        _store(mem, "t", BEAM_RULES[1])
        _store(mem, "t", "The project deadline is March 15, 2024.")
        _store(mem, "t", BEAM_ACKS[0])

    def test_instructions_only_returns_rules_without_a_matching_query(self, mem):
        self._seed(mem)
        # The question shares no words with either rule.
        results = mem.recall_hybrid("How do I implement login?", k=10,
                                    instructions_only=True)
        assert len(results) == 2
        assert all(r.get("standing_instruction") for r in results)
        assert BEAM_RULES[0].split(" ->->")[0] in results[0]["content"]
        assert BEAM_RULES[1].split(" ->->")[0] in results[1]["content"]

    def test_instructions_only_is_chronological(self, mem):
        self._seed(mem)
        results = mem.recall_hybrid("anything at all", k=10,
                                    instructions_only=True)
        assert results[0]["ts"] <= results[1]["ts"]

    def test_instructions_only_respects_topic(self, mem):
        _store(mem, "alpha", BEAM_RULES[0])
        _store(mem, "beta", BEAM_RULES[1])
        results = mem.recall_hybrid("x", k=10, topic="beta",
                                    instructions_only=True)
        assert len(results) == 1
        assert results[0]["topic"] == "beta"

    def test_instructions_only_empty_store(self, mem):
        assert mem.recall_hybrid("x", instructions_only=True) == []

    def test_tag_filter_also_finds_instructions(self, mem):
        self._seed(mem)
        results = mem.recall_hybrid("login implementation",
                                    tags=[mem.STANDING_INSTRUCTION_TAG])
        assert results
        assert all(mem.STANDING_INSTRUCTION_TAG in r["tags"] for r in results)

    def test_default_recall_behaviour_unchanged(self, mem):
        import inspect

        self._seed(mem)
        default = mem.recall_hybrid("How do I implement login?", k=10)
        explicit = mem.recall_hybrid("How do I implement login?", k=10,
                                     instructions_only=False)
        # No parameter means exactly the old call: same ids, same order,
        # same scores, and the parameter itself defaults to off.
        assert [r["id"] for r in default] == [r["id"] for r in explicit]
        assert [r["score"] for r in default] == [r["score"] for r in explicit]
        assert inspect.signature(
            mem.recall_hybrid).parameters["instructions_only"].default is False


class TestBackfill:
    """Pre-fix stores gain the tag in place, idempotently, without rewrites."""

    def _seed_legacy_store(self, mem):
        """Write records the way the pre-fix ingest did: no tag, no detection."""
        import time as _time

        def legacy(content, topic="namespace_beam_benchmark"):
            rec = {
                "id": f"{int(_time.time() * 1000):x}{os.urandom(2).hex()}",
                "ts": mem._now(),
                "actor": "beam-benchmark-runner",
                "action": "remember",
                "topic": topic,
                "tags": ["beam", "100K", "1", "shared", "beam_benchmark"],
                "priority": "normal",
                "content": content,
                "valid_from": mem._now(),
                "event_time_basis": "assumed_ingestion",
                "valid_to": None,
                "confidence": None,
                "epistemic_status": "observed",
                "source": None,
                "origin": "grounded",
                "store": "grounded",
                "secrets_detected": None,
            }
            mem._append_ledger(rec)
            return rec

        rule = legacy("[100K-1 T54 March-15-2024] user: " + BEAM_RULES[0])
        plain = legacy("[100K-1 T0 March-15-2024] user: The project deadline is March 15, 2024.")
        ack = legacy("[100K-1 T56 ] user: " + BEAM_ACKS[0])
        mem.rebuild_bm25()
        return rule, plain, ack

    def test_backfill_tags_only_the_rules(self, mem):
        rule, plain, ack = self._seed_legacy_store(mem)
        rep = mem.backfill_standing_instructions()
        assert rep["backfilled"] == 1
        assert rep["ids"] == [rule["id"]]
        rows = {r["id"]: r for r in mem._load_ledger()
                if r.get("action") == "remember"}
        assert mem.STANDING_INSTRUCTION_TAG in rows[rule["id"]]["tags"]
        assert mem.STANDING_INSTRUCTION_TAG not in rows[plain["id"]]["tags"]
        assert mem.STANDING_INSTRUCTION_TAG not in rows[ack["id"]]["tags"]
        # Content, topics, and ids are untouched.
        assert rows[rule["id"]]["content"].endswith(BEAM_RULES[0])
        assert rows[rule["id"]]["topic"] == rule["topic"]

    def test_backfill_dry_run_writes_nothing(self, mem):
        self._seed_legacy_store(mem)
        before = mem._load_ledger()
        rep = mem.backfill_standing_instructions(dry_run=True)
        assert rep["dry_run"] is True
        assert rep["would_backfill"] == 1
        assert rep["backfilled"] == 0
        assert mem._load_ledger() == before

    def test_backfill_is_idempotent(self, mem):
        self._seed_legacy_store(mem)
        first = mem.backfill_standing_instructions()
        second = mem.backfill_standing_instructions()
        assert first["backfilled"] == 1
        assert second["backfilled"] == 0
        assert second["ids"] == []
        rows = [r for r in mem._load_ledger() if r.get("action") == "remember"]
        assert len(rows) == 3
        tagged = [r for r in rows
                  if mem.STANDING_INSTRUCTION_TAG in (r.get("tags") or [])]
        assert len(tagged) == 1
        assert tagged[0]["tags"].count(mem.STANDING_INSTRUCTION_TAG) == 1

    def test_backfilled_rule_is_retrievable_by_type(self, mem):
        self._seed_legacy_store(mem)
        mem.backfill_standing_instructions()
        results = mem.recall_hybrid("unrelated question", k=10,
                                    instructions_only=True)
        assert len(results) == 1
        assert "syntax highlighting" in results[0]["content"]

    def test_backfill_on_empty_store(self, mem):
        rep = mem.backfill_standing_instructions()
        assert rep["backfilled"] == 0
