"""superseded_by reverse link + the conservative update check.

supersede() stamps superseded_by + valid_to onto the OLD record itself
(via _stamp_grounded_record), so read-time code can label it without a
ledger scan. The update check (find_update_conflicts /
store_with_update_check) supersedes only on an exact update_key match
or on the same entity + same attribute with a different value; an
entity-only match must NOT supersede.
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


def _store(mem, content, topic="t", **kw):
    return mem.remember(topic=topic, content=content,
                        epistemic_status="user_stated", **kw)


def _remember_row(mem, fact_id):
    rows = [r for r in mem._load_ledger()
            if r.get("action") == "remember" and r.get("id") == fact_id]
    assert len(rows) == 1
    return rows[0]


class TestSupersedeStampsOldRecord:
    def test_old_record_carries_superseded_by_and_valid_to(self, mem):
        old = _store(mem, "Alice's phone number is 555-1234.")
        new = mem.supersede(old["id"], "Alice's phone number is 555-9999.",
                            epistemic_status="user_stated")
        assert new["id"] != old["id"]
        stamped = _remember_row(mem, old["id"])
        assert stamped["superseded_by"] == new["id"]
        assert stamped["valid_to"] is not None
        assert stamped["valid_to"] >= old["ts"]

    def test_valid_to_uses_new_facts_event_date(self, mem):
        old = _store(mem, "Alice's phone number is 555-1234.")
        new = mem.supersede(old["id"], "Alice's phone number is 555-9999.",
                            epistemic_status="user_stated",
                            event_date="2024-03-12")
        stamped = _remember_row(mem, old["id"])
        assert stamped["valid_to"] == "2024-03-12T00:00:00+00:00"
        assert new["event_date"] == "2024-03-12"

    def test_default_recall_excludes_old_new_is_returned(self, mem):
        old = _store(mem, "Alice's phone number is 555-1234.")
        new = mem.supersede(old["id"], "Alice's phone number is 555-9999.",
                            epistemic_status="user_stated")
        current = mem.recall(topic="t", k=10)
        assert [r["id"] for r in current] == [new["id"]]
        assert "555-9999" in current[0]["content"]

    def test_recall_at_before_supersede_still_returns_old(self, mem):
        old = _store(mem, "Alice's phone number is 555-1234.")
        mem.supersede(old["id"], "Alice's phone number is 555-9999.",
                      epistemic_status="user_stated")
        before = mem.recall_at(as_of=old["ts"], topic="t", k=10)
        assert [r["id"] for r in before] == [old["id"]]
        assert "555-1234" in before[0]["content"]


class TestUpdateKey:
    def test_same_update_key_supersedes(self, mem):
        old = mem.store_with_update_check(
            topic="t", content="Alice's phone number is 555-1234.",
            epistemic_status="user_stated", update_key="alice-phone")
        new = mem.store_with_update_check(
            topic="t", content="Alice's phone number is 555-9999.",
            epistemic_status="user_stated", update_key="alice-phone")
        assert _remember_row(mem, old["id"])["superseded_by"] == new["id"]
        assert [r["id"] for r in mem.recall(topic="t", k=10)] == [new["id"]]

    def test_tag_only_update_key_matches(self, mem):
        # A harness caller that can only set tags (not the field) still
        # gets the supersede: the "update:<key>" tag is matched too.
        old = _store(mem, "Alice's phone number is 555-1234.",
                     tags=["update:alice-phone"])
        new = mem.store_with_update_check(
            topic="t", content="Alice's phone number is 555-9999.",
            epistemic_status="user_stated", update_key="alice-phone")
        assert _remember_row(mem, old["id"])["superseded_by"] == new["id"]

    def test_different_update_key_does_not_supersede(self, mem):
        first = mem.store_with_update_check(
            topic="t", content="Alice's phone number is 555-1234.",
            epistemic_status="user_stated", update_key="alice-phone")
        second = mem.store_with_update_check(
            topic="t", content="Bob's phone number is 555-0000.",
            epistemic_status="user_stated", update_key="bob-phone")
        assert [r["id"] for r in mem.recall(topic="t", k=10)] == [
            second["id"], first["id"]]


class TestAttributeMatcher:
    def test_same_entity_same_attribute_different_value_supersedes(self, mem):
        old = mem.store_with_update_check(
            topic="t", content="Alice's phone number is 555-1234.",
            epistemic_status="user_stated")
        new = mem.store_with_update_check(
            topic="t", content="Alice's phone number is 555-9999.",
            epistemic_status="user_stated")
        assert _remember_row(mem, old["id"])["superseded_by"] == new["id"]
        assert [r["id"] for r in mem.recall(topic="t", k=10)] == [new["id"]]

    def test_my_attribute_form_supersedes(self, mem):
        old = mem.store_with_update_check(
            topic="t", content="My phone number is 555-1234.",
            epistemic_status="user_stated")
        new = mem.store_with_update_check(
            topic="t", content="My phone number is 555-9999.",
            epistemic_status="user_stated")
        assert _remember_row(mem, old["id"])["superseded_by"] == new["id"]

    def test_entity_only_match_does_not_supersede(self, mem):
        # Same person, different attribute: distinct facts, both live.
        # An entity-only match must never supersede, or facts about one
        # person would overwrite each other and tank single-hop recall.
        first = mem.store_with_update_check(
            topic="t", content="Alice's phone number is 555-1234.",
            epistemic_status="user_stated")
        second = mem.store_with_update_check(
            topic="t", content="Alice's email is alice@example.com.",
            epistemic_status="user_stated")
        assert [r["id"] for r in mem.recall(topic="t", k=10)] == [
            second["id"], first["id"]]
        assert _remember_row(mem, first["id"])["superseded_by"] is None

    def test_same_value_does_not_supersede(self, mem):
        first = mem.store_with_update_check(
            topic="t", content="Alice's phone number is 555-1234.",
            epistemic_status="user_stated")
        second = mem.store_with_update_check(
            topic="t", content="Alice's phone number is 555-1234.",
            epistemic_status="user_stated")
        assert len(mem.recall(topic="t", k=10)) == 2
        assert _remember_row(mem, first["id"])["superseded_by"] is None
        assert _remember_row(mem, second["id"])["superseded_by"] is None

    def test_free_text_update_is_not_detected(self, mem):
        # Outside the closed patterns both facts stay live; the recency
        # rule handles it at read time.
        first = mem.store_with_update_check(
            topic="t", content="We decided to meet on Fridays from now on.",
            epistemic_status="user_stated")
        second = mem.store_with_update_check(
            topic="t", content="We decided to meet on Mondays instead.",
            epistemic_status="user_stated")
        assert len(mem.recall(topic="t", k=10)) == 2


class TestPreferenceUpdate:
    def test_old_preference_superseded_and_not_recalled(self, mem):
        # MemBench stale-preference case: a preference update flows
        # through the same update path as any other fact. The old
        # preference is stamped superseded_by and default recall never
        # returns it alongside the new one.
        import temporal_ingest as ti

        old_recs = ti.ingest_atomic_turn(
            topic="prefs", turn_text="[S1 2024-03-10] Alice: Alice dislikes spicy food.",
            session_date="2024-03-10", session_id="S1", turn_id=1,
            role="user", tags=[], actor="agent",
            epistemic_status="user_stated", update_key="alice-food-pref")
        new_recs = ti.ingest_atomic_turn(
            topic="prefs", turn_text="[S1 2024-03-12] Alice: Alice prefers mild food.",
            session_date="2024-03-12", session_id="S1", turn_id=2,
            role="user", tags=[], actor="agent",
            epistemic_status="user_stated", update_key="alice-food-pref")
        assert len(old_recs) == 1 and len(new_recs) == 1
        stamped = _remember_row(mem, old_recs[0]["id"])
        assert stamped["superseded_by"] == new_recs[0]["id"]
        assert stamped["valid_to"] is not None
        current = mem.recall(topic="prefs", k=10)
        assert [r["id"] for r in current] == [new_recs[0]["id"]]
        assert "preference" in new_recs[0]["tags"]
        assert "mild food" in current[0]["content"]
        assert not any("spicy food" in r["content"] for r in current)
