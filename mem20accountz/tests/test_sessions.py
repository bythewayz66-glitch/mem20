"""Session tokens: signed, expiring, and killed by disabling the account."""

from __future__ import annotations

import os
import stat
import time

import pytest

from mem20accountz.accounts import AccountStore
from mem20accountz import sessions


@pytest.fixture()
def store(tmp_path):
    store_dir = str(tmp_path / "accounts")
    store = AccountStore(store_dir)
    store.create("Jammee", "a-good-password-1")
    return store, store_dir


def test_issue_and_verify_round_trips(store):
    account_store, store_dir = store
    token = sessions.issue("Jammee", store_dir=store_dir)
    assert sessions.verify(token, store=account_store, store_dir=store_dir) == "Jammee"


def test_tampered_token_is_rejected(store):
    account_store, store_dir = store
    token = sessions.issue("Jammee", store_dir=store_dir)
    tampered = token[:-2] + ("AA" if token[-2:] != "AA" else "BB")
    assert sessions.verify(tampered, store=account_store, store_dir=store_dir) is None


def test_token_with_junk_appended_after_the_padding_is_rejected(store):
    # urlsafe_b64decode silently discards anything after the padding, so
    # without a canonical round-trip check this would verify as the
    # original token.
    account_store, store_dir = store
    token = sessions.issue("Jammee", store_dir=store_dir)
    assert sessions.verify(
        token + "tampered", store=account_store, store_dir=store_dir
    ) is None


def test_expired_token_is_rejected(store, monkeypatch):
    account_store, store_dir = store
    token = sessions.issue("Jammee", store_dir=store_dir, ttl=60)
    now = time.time()
    monkeypatch.setattr(time, "time", lambda: now + 61)
    assert sessions.verify(token, store=account_store, store_dir=store_dir) is None


def test_token_for_a_disabled_account_is_rejected(store):
    account_store, store_dir = store
    token = sessions.issue("Jammee", store_dir=store_dir)
    account_store.set_disabled("Jammee", True)
    assert sessions.verify(token, store=account_store, store_dir=store_dir) is None


def test_token_for_a_deleted_account_is_rejected(store):
    account_store, store_dir = store
    token = sessions.issue("Ghost", store_dir=store_dir)
    assert sessions.verify(token, store=account_store, store_dir=store_dir) is None


def test_secret_file_is_created_once_and_stays_secret(store):
    _, store_dir = store
    sessions.issue("Jammee", store_dir=store_dir)
    secret_path = os.path.join(store_dir, "session_secret")
    assert os.path.isfile(secret_path)
    assert stat.S_IMODE(os.stat(secret_path).st_mode) == 0o600
    first = open(secret_path, "rb").read()
    sessions.issue("Jammee", store_dir=store_dir)
    assert open(secret_path, "rb").read() == first


def test_garbage_token_is_rejected(store):
    account_store, store_dir = store
    for bad in ("", "not-a-token", "!!!", "a.b.c"):
        assert sessions.verify(bad, store=account_store, store_dir=store_dir) is None
