"""Password hashing and verification, stdlib only.

Passwords are hashed with scrypt (per-user random salt) and stored in a
parseable modular form::

    scrypt$n=16384,r=8,p=1$<salt hex>$<derived-key hex>

No plaintext password is ever written to disk, logged, or returned. A stored
hash that does not parse verifies as False rather than raising: a corrupt
record must lock the account out, not crash the login path.
"""

from __future__ import annotations

import hashlib
import hmac
import secrets

_SCRYPT_N = 16384
_SCRYPT_R = 8
_SCRYPT_P = 1
_SALT_BYTES = 16
_DKLEN = 32
MIN_PASSWORD_LENGTH = 8


class PasswordError(ValueError):
    """The password (or the stored hash) is not usable."""


def validate_password(password: str) -> None:
    if not isinstance(password, str) or not password:
        raise PasswordError("password must not be empty")
    if len(password) < MIN_PASSWORD_LENGTH:
        raise PasswordError(
            f"password must be at least {MIN_PASSWORD_LENGTH} characters"
        )
    if password.strip() != password or not password.strip():
        raise PasswordError("password must not be blank or padded with whitespace")


def hash_password(password: str) -> str:
    validate_password(password)
    salt = secrets.token_bytes(_SALT_BYTES)
    derived = hashlib.scrypt(
        password.encode("utf-8"),
        salt=salt,
        n=_SCRYPT_N,
        r=_SCRYPT_R,
        p=_SCRYPT_P,
        dklen=_DKLEN,
    )
    params = f"n={_SCRYPT_N},r={_SCRYPT_R},p={_SCRYPT_P}"
    return f"scrypt${params}${salt.hex()}${derived.hex()}"


def verify_password(password: str, stored: str) -> bool:
    try:
        parts = stored.split("$")
        if len(parts) != 4 or parts[0] != "scrypt":
            return False
        params = dict(
            item.split("=", 1) for item in parts[1].split(",") if "=" in item
        )
        salt = bytes.fromhex(parts[2])
        expected = bytes.fromhex(parts[3])
        derived = hashlib.scrypt(
            password.encode("utf-8"),
            salt=salt,
            n=int(params["n"]),
            r=int(params["r"]),
            p=int(params["p"]),
            dklen=len(expected),
        )
    except (ValueError, KeyError, TypeError):
        return False
    return hmac.compare_digest(derived, expected)
