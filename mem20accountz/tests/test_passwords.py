"""Password hashing: scrypt, per-user salt, constant-time verification."""

from __future__ import annotations

import pytest

from mem20accountz.passwords import (
    PasswordError,
    hash_password,
    validate_password,
    verify_password,
)


def test_hash_verifies_and_wrong_password_fails():
    stored = hash_password("correct horse battery staple")
    assert verify_password("correct horse battery staple", stored)
    assert not verify_password("wrong horse battery staple", stored)


def test_hashes_differ_per_user_even_for_the_same_password():
    first = hash_password("same-password-123")
    second = hash_password("same-password-123")
    assert first != second
    assert verify_password("same-password-123", first)
    assert verify_password("same-password-123", second)


def test_stored_form_is_scrypt_with_params_and_hex():
    stored = hash_password("another-password-1")
    scheme, params, salt, derived = stored.split("$")
    assert scheme == "scrypt"
    assert "n=16384" in params and "r=8" in params and "p=1" in params
    assert len(bytes.fromhex(salt)) == 16
    assert len(bytes.fromhex(derived)) == 32


def test_too_short_password_is_refused():
    with pytest.raises(PasswordError):
        hash_password("short")


def test_blank_and_padded_passwords_are_refused():
    for bad in ("", "   ", "  padded-password-1  "):
        with pytest.raises(PasswordError):
            validate_password(bad)


def test_malformed_stored_hash_verifies_false_instead_of_raising():
    for stored in ("", "not-a-hash", "scrypt$bad", "scrypt$n=1$r=1$p=1$zz$zz"):
        assert not verify_password("whatever-password-1", stored)
