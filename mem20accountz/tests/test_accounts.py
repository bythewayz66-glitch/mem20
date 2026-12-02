"""Accounts: creation, authentication, grants, lockout, and the store file."""

from __future__ import annotations

import json
import os
import stat
import time

import pytest

from mem20accountz.accounts import (
    LOCKOUT_SECONDS,
    MAX_FAILED_ATTEMPTS,
    AccountError,
    AccountStore,
)
from mem20accountz.passwords import PasswordError


@pytest.fixture()
def store(tmp_path):
    return AccountStore(str(tmp_path / "accounts"))


def test_create_and_authenticate(store):
    account = store.create("Jammee", "a-good-password-1")
    assert account["username"] == "Jammee"
    assert account["entitlements"] == []
    assert store.authenticate("Jammee", "a-good-password-1").ok
    assert not store.authenticate("Jammee", "wrong-password-1").ok


def test_store_file_holds_hashes_not_passwords(store, tmp_path):
    store.create("Jammee", "a-good-password-1")
    raw = json.load(open(store.path, encoding="utf-8"))
    record = raw["accounts"]["Jammee"]
    assert "a-good-password-1" not in json.dumps(raw)
    assert record["password_hash"].startswith("scrypt$")
    assert stat.S_IMODE(os.stat(store.path).st_mode) == 0o600
    assert stat.S_IMODE(os.stat(store.store_dir).st_mode) == 0o700


def test_duplicate_username_is_refused_case_insensitively(store):
    store.create("Jammee", "a-good-password-1")
    with pytest.raises(AccountError):
        store.create("jammee", "another-password-1")


def test_bad_usernames_and_passwords_are_refused(store):
    for bad in ("ab", "has space", "bad!", "x" * 65):
        with pytest.raises(AccountError):
            store.create(bad, "a-good-password-1")
    with pytest.raises(PasswordError):
        store.create("Goodname", "short")


def test_unknown_user_authenticates_as_no_such_user(store):
    result = store.authenticate("Nobody", "whatever-password-1")
    assert not result.ok and result.reason == "no_such_user"


def test_grant_revoke_and_grant_all(store):
    store.create("Jammee", "a-good-password-1")
    store.grant("Jammee", "team")
    assert store.has_entitlement("Jammee", "team")
    assert not store.has_entitlement("Jammee", "business")
    store.revoke("Jammee", "team")
    assert not store.has_entitlement("Jammee", "team")
    account = store.grant_all("Jammee")
    assert len(account["entitlements"]) == 46
    assert "team" in account["entitlements"]
    assert "hosted-personal" in account["entitlements"]


def test_granting_an_unknown_entitlement_is_refused(store):
    store.create("Jammee", "a-good-password-1")
    with pytest.raises(AccountError):
        store.grant("Jammee", "not-a-real-sku")


def test_account_operations_on_a_missing_account_are_refused(store):
    with pytest.raises(AccountError):
        store.grant("Nobody", "team")
    with pytest.raises(AccountError):
        store.grant_all("Nobody")
    with pytest.raises(AccountError):
        store.revoke("Nobody", "team")


def test_five_wrong_passwords_lock_the_account(store, monkeypatch):
    store.create("Jammee", "a-good-password-1")
    for _ in range(MAX_FAILED_ATTEMPTS):
        result = store.authenticate("Jammee", "wrong-password-1")
        assert not result.ok
    locked = store.authenticate("Jammee", "a-good-password-1")
    assert not locked.ok and locked.reason == "locked"
    now = time.time()
    monkeypatch.setattr(time, "time", lambda: now + LOCKOUT_SECONDS + 1)
    assert store.authenticate("Jammee", "a-good-password-1").ok


def test_a_correct_password_clears_the_failure_count(store):
    store.create("Jammee", "a-good-password-1")
    store.authenticate("Jammee", "wrong-password-1")
    store.authenticate("Jammee", "wrong-password-1")
    assert store.authenticate("Jammee", "a-good-password-1").ok
    raw = json.load(open(store.path, encoding="utf-8"))
    assert raw["accounts"]["Jammee"]["failed_attempts"] == 0


def test_disabled_account_cannot_authenticate(store):
    store.create("Jammee", "a-good-password-1")
    store.set_disabled("Jammee", True)
    result = store.authenticate("Jammee", "a-good-password-1")
    assert not result.ok and result.reason == "disabled"
    store.set_disabled("Jammee", False)
    assert store.authenticate("Jammee", "a-good-password-1").ok


def test_set_password_replaces_the_old_one(store):
    store.create("Jammee", "a-good-password-1")
    store.set_password("Jammee", "a-new-password-2")
    assert not store.authenticate("Jammee", "a-good-password-1").ok
    assert store.authenticate("Jammee", "a-new-password-2").ok


def test_list_accounts_never_exposes_hashes(store):
    store.create("Jammee", "a-good-password-1")
    store.create("Jesse", "another-password-1")
    listed = store.list_accounts()
    assert [a["username"] for a in listed] == ["Jammee", "Jesse"]
    assert "password_hash" not in json.dumps(listed)


def test_email_is_recorded_lowercased_and_findable(store):
    account = store.create("Jammee", "a-good-password-1", email="Jammee@Example.test")
    assert account["email"] == "jammee@example.test"
    found = store.find_by_email("JAMMEE@example.test")
    assert found is not None and found["username"] == "Jammee"
    assert store.find_by_email("nobody@example.test") is None


def test_email_is_empty_when_not_given_and_settable_later(store):
    account = store.create("Jammee", "a-good-password-1")
    assert account["email"] == ""
    updated = store.set_email("Jammee", "Jammee@Example.test")
    assert updated["email"] == "jammee@example.test"
    assert store.find_by_email("jammee@example.test")["username"] == "Jammee"


def test_a_bad_email_is_refused_at_create_and_at_set(store):
    with pytest.raises(AccountError):
        store.create("Jammee", "a-good-password-1", email="not-an-email")
    store.create("Jammee", "a-good-password-1")
    with pytest.raises(AccountError):
        store.set_email("Jammee", "also-not-an-email")
    assert store.get("Jammee")["email"] == ""
