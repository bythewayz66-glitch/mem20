"""Pending grants and the subscription ledger: park, claim once, track subs."""

from __future__ import annotations

import pytest

from mem20accountz.grants import GrantError, PendingGrantStore


@pytest.fixture()
def grants(tmp_path):
    return PendingGrantStore(str(tmp_path / "accounts"))


def test_pending_grant_is_parked_and_found_by_email(grants):
    grant = grants.record_pending(
        "Buyer@Example.test", "photo-memory", session_id="cs_1", event_id="evt_1"
    )
    assert grant["email"] == "buyer@example.test"
    found = grants.pending_for("BUYER@example.test")
    assert [g["sku_id"] for g in found] == ["photo-memory"]


def test_parking_the_same_purchase_twice_leaves_one_grant(grants):
    grants.record_pending("buyer@example.test", "photo-memory", session_id="cs_1", event_id="evt_1")
    grants.record_pending("buyer@example.test", "photo-memory", session_id="cs_1", event_id="evt_1")
    assert len(grants.pending_for("buyer@example.test")) == 1


def test_consume_removes_only_what_was_claimed(grants):
    grants.record_pending("buyer@example.test", "photo-memory", session_id="cs_1")
    grants.record_pending("buyer@example.test", "voice-memory", session_id="cs_2")
    consumed = grants.consume_pending("buyer@example.test", ["photo-memory"])
    assert [g["sku_id"] for g in consumed] == ["photo-memory"]
    assert [g["sku_id"] for g in grants.pending_for("buyer@example.test")] == ["voice-memory"]
    # A second claim finds nothing left to attach.
    assert grants.consume_pending("buyer@example.test", ["photo-memory"]) == []


def test_consume_with_no_sku_list_takes_everything_for_the_email(grants):
    grants.record_pending("buyer@example.test", "photo-memory", session_id="cs_1")
    grants.record_pending("buyer@example.test", "voice-memory", session_id="cs_2")
    grants.record_pending("other@example.test", "photo-memory", session_id="cs_3")
    assert len(grants.consume_pending("buyer@example.test")) == 2
    assert [g["sku_id"] for g in grants.pending_for("other@example.test")] == ["photo-memory"]


def test_pending_grant_needs_an_email_and_a_sku(grants):
    with pytest.raises(GrantError):
        grants.record_pending("", "photo-memory")
    with pytest.raises(GrantError):
        grants.record_pending("buyer@example.test", "")


def test_subscription_ledger_records_repoints_and_removes(grants):
    assert grants.subscription("sub_1") is None
    grants.record_subscription("sub_1", "", "hosted-personal", "buyer@example.test")
    record = grants.subscription("sub_1")
    assert record["sku_id"] == "hosted-personal" and record["username"] == ""
    # The guest claims: the mapping moves to their account.
    moved = grants.reassign_subscriptions("buyer@example.test", "Buyer")
    assert moved == ["sub_1"]
    assert grants.subscription("sub_1")["username"] == "Buyer"
    # A renewal re-records the same mapping, not a second entry.
    grants.record_subscription("sub_1", "Buyer", "hosted-personal", "buyer@example.test")
    assert grants.counts()["subscriptions"] == 1
    removed = grants.remove_subscription("sub_1")
    assert removed["username"] == "Buyer"
    assert grants.subscription("sub_1") is None


def test_active_subscriptions_lists_only_live_ones_for_the_pair(grants):
    grants.record_subscription("sub_1", "Buyer", "hosted-personal")
    grants.record_subscription("sub_2", "Buyer", "hosted-personal")
    grants.record_subscription("sub_3", "Buyer", "team-agent")
    grants.record_subscription("sub_4", "Other", "hosted-personal")
    assert grants.active_subscriptions("Buyer", "hosted-personal") == ["sub_1", "sub_2"]
    grants.remove_subscription("sub_1")
    assert grants.active_subscriptions("Buyer", "hosted-personal") == ["sub_2"]


def test_grants_file_holds_no_secrets(grants, tmp_path):
    grants.record_pending("buyer@example.test", "photo-memory", session_id="cs_1")
    raw = (tmp_path / "accounts" / "grants.json").read_text(encoding="utf-8")
    assert "password" not in raw and "secret" not in raw
    assert grants.counts() == {"pending": 1, "subscriptions": 0}
