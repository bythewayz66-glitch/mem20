"""Customer accounts: creation, password checks, entitlement grants.

Storage is one JSON file in the estate store directory::

    <store>/accounts.json
        {"version": 1, "accounts": {"Jammee": {...}, ...}}

The file holds scrypt password hashes only — never a plaintext password —
and it is never committed to git. Writes are atomic (temp file + rename)
under an exclusive ``fcntl`` lock on a sibling lock file, because the shop
and the store are two processes sharing one account store. Reads take the
shared lock, so a login never sees a half-written file.

Brute-force protection is part of the record, not an afterthought: five
consecutive wrong passwords lock the account for fifteen minutes. A correct
password clears the counter. Lockout state lives in the same file, so it
survives a service restart.
"""

from __future__ import annotations

import fcntl
import json
import os
import re
import time
from contextlib import contextmanager
from dataclasses import dataclass
from datetime import datetime, timezone
from typing import Any, Iterator

from . import estate
from .passwords import PasswordError, hash_password, validate_password, verify_password

MAX_FAILED_ATTEMPTS = 5
LOCKOUT_SECONDS = 900

_USERNAME_RE = re.compile(r"^[A-Za-z0-9][A-Za-z0-9._-]{2,63}$")
_EMAIL_RE = re.compile(r"^[^@\s]+@[^@\s]+\.[^@\s]+$")


class AccountError(ValueError):
    """An account operation was refused."""


def validate_email(email: str) -> str:
    """The normalised email, or a refusal.

    An email is how a guest purchase finds its account, so a malformed one
    must be refused at the point it is recorded — not stored and then
    silently never matched. Normalised to lowercase: Stripe and the claim
    path both compare case-insensitively.
    """
    if not isinstance(email, str) or not _EMAIL_RE.match(email.strip()):
        raise AccountError(f"not a valid email address: {email!r}")
    return email.strip().lower()


@dataclass(frozen=True)
class AuthResult:
    ok: bool
    reason: str  # "ok" | "no_such_user" | "wrong_password" | "locked" | "disabled"
    username: str = ""


def validate_username(username: str) -> None:
    if not isinstance(username, str) or not _USERNAME_RE.match(username):
        raise AccountError(
            "username must be 3-64 characters, starting with a letter or digit, "
            "and contain only letters, digits, '.', '_' or '-'"
        )


def _public(record: dict[str, Any]) -> dict[str, Any]:
    return {
        "username": record["username"],
        "email": record.get("email", ""),
        "entitlements": sorted(record.get("entitlements", [])),
        "created_at": record.get("created_at", ""),
        "disabled": bool(record.get("disabled", False)),
    }


class AccountStore:
    """The JSON account file, with locked atomic writes."""

    def __init__(self, store_dir: str | None = None) -> None:
        self.store_dir = estate.resolve_store_dir(store_dir)
        self.path = os.path.join(self.store_dir, estate.ACCOUNTS_FILE)
        self.lock_path = os.path.join(self.store_dir, estate.LOCK_FILE)

    # --- storage -----------------------------------------------------------

    def _ensure_dir(self) -> None:
        os.makedirs(self.store_dir, mode=0o700, exist_ok=True)
        os.chmod(self.store_dir, 0o700)

    @contextmanager
    def _locked(self, exclusive: bool) -> Iterator[None]:
        self._ensure_dir()
        with open(self.lock_path, "a+", encoding="utf-8") as handle:
            fcntl.flock(
                handle.fileno(),
                fcntl.LOCK_EX if exclusive else fcntl.LOCK_SH,
            )
            try:
                yield
            finally:
                fcntl.flock(handle.fileno(), fcntl.LOCK_UN)

    def _read_unlocked(self) -> dict[str, Any]:
        if not os.path.isfile(self.path):
            return {"version": 1, "accounts": {}}
        try:
            with open(self.path, encoding="utf-8") as handle:
                data = json.load(handle)
        except (OSError, ValueError) as exc:
            raise AccountError(f"account store {self.path} is unreadable: {exc}") from exc
        if not isinstance(data, dict) or not isinstance(data.get("accounts"), dict):
            raise AccountError(f"account store {self.path} has the wrong shape")
        return data

    def _write_unlocked(self, data: dict[str, Any]) -> None:
        tmp = f"{self.path}.tmp.{os.getpid()}"
        with open(tmp, "w", encoding="utf-8") as handle:
            json.dump(data, handle, indent=2, sort_keys=True)
            handle.write("\n")
        os.chmod(tmp, 0o600)
        os.replace(tmp, self.path)
        os.chmod(self.path, 0o600)

    def _find(self, data: dict[str, Any], username: str) -> dict[str, Any] | None:
        lowered = username.lower()
        for name, record in data["accounts"].items():
            if name.lower() == lowered:
                return record
        return None

    # --- accounts ----------------------------------------------------------

    def create(self, username: str, password: str, email: str = "") -> dict[str, Any]:
        validate_username(username)
        validate_password(password)
        normalised_email = validate_email(email) if email else ""
        with self._locked(exclusive=True):
            data = self._read_unlocked()
            if self._find(data, username) is not None:
                raise AccountError(f"account {username!r} already exists")
            record = {
                "username": username,
                "email": normalised_email,
                "password_hash": hash_password(password),
                "entitlements": [],
                "created_at": datetime.now(timezone.utc).isoformat(),
                "failed_attempts": 0,
                "locked_until": None,
                "disabled": False,
            }
            data["accounts"][username] = record
            self._write_unlocked(data)
            return _public(record)

    def get(self, username: str) -> dict[str, Any] | None:
        with self._locked(exclusive=False):
            record = self._find(self._read_unlocked(), username)
            return _public(record) if record is not None else None

    def list_accounts(self) -> list[dict[str, Any]]:
        with self._locked(exclusive=False):
            data = self._read_unlocked()
            return [
                _public(data["accounts"][name])
                for name in sorted(data["accounts"])
            ]

    def find_by_email(self, email: str) -> dict[str, Any] | None:
        """The account registered with this email, or None.

        Case-insensitive: the email on a Stripe customer record and the one
        a buyer types at claim time are the same address in different cases
        often enough that an exact match would strand real purchases.
        """
        wanted = email.strip().lower()
        with self._locked(exclusive=False):
            data = self._read_unlocked()
            for record in data["accounts"].values():
                if str(record.get("email", "")).lower() == wanted and wanted:
                    return _public(record)
            return None

    def set_email(self, username: str, email: str) -> dict[str, Any]:
        normalised = validate_email(email)
        with self._locked(exclusive=True):
            data = self._read_unlocked()
            record = self._find(data, username)
            if record is None:
                raise AccountError(f"no such account: {username!r}")
            record["email"] = normalised
            self._write_unlocked(data)
            return _public(record)

    def set_disabled(self, username: str, disabled: bool) -> dict[str, Any]:
        with self._locked(exclusive=True):
            data = self._read_unlocked()
            record = self._find(data, username)
            if record is None:
                raise AccountError(f"no such account: {username!r}")
            record["disabled"] = bool(disabled)
            self._write_unlocked(data)
            return _public(record)

    # --- authentication ----------------------------------------------------

    def authenticate(self, username: str, password: str) -> AuthResult:
        with self._locked(exclusive=True):
            data = self._read_unlocked()
            record = self._find(data, username)
            if record is None:
                return AuthResult(False, "no_such_user", username)
            if record.get("disabled"):
                return AuthResult(False, "disabled", username)
            locked_until = record.get("locked_until")
            if locked_until is not None and time.time() < float(locked_until):
                return AuthResult(False, "locked", username)
            if not verify_password(password, record.get("password_hash", "")):
                record["failed_attempts"] = int(record.get("failed_attempts", 0)) + 1
                if record["failed_attempts"] >= MAX_FAILED_ATTEMPTS:
                    record["locked_until"] = time.time() + LOCKOUT_SECONDS
                    record["failed_attempts"] = 0
                self._write_unlocked(data)
                return AuthResult(False, "wrong_password", username)
            record["failed_attempts"] = 0
            record["locked_until"] = None
            self._write_unlocked(data)
            return AuthResult(True, "ok", record["username"])

    # --- entitlements ------------------------------------------------------

    def grant(self, username: str, entitlement_id: str) -> dict[str, Any]:
        from .entitlements import is_known

        if not is_known(entitlement_id):
            raise AccountError(f"unknown entitlement: {entitlement_id!r}")
        with self._locked(exclusive=True):
            data = self._read_unlocked()
            record = self._find(data, username)
            if record is None:
                raise AccountError(f"no such account: {username!r}")
            granted = set(record.get("entitlements", []))
            granted.add(entitlement_id)
            record["entitlements"] = sorted(granted)
            self._write_unlocked(data)
            return _public(record)

    def grant_all(self, username: str) -> dict[str, Any]:
        from .entitlements import all_entitlement_ids

        with self._locked(exclusive=True):
            data = self._read_unlocked()
            record = self._find(data, username)
            if record is None:
                raise AccountError(f"no such account: {username!r}")
            record["entitlements"] = sorted(all_entitlement_ids())
            self._write_unlocked(data)
            return _public(record)

    def revoke(self, username: str, entitlement_id: str) -> dict[str, Any]:
        with self._locked(exclusive=True):
            data = self._read_unlocked()
            record = self._find(data, username)
            if record is None:
                raise AccountError(f"no such account: {username!r}")
            record["entitlements"] = [
                e for e in record.get("entitlements", []) if e != entitlement_id
            ]
            self._write_unlocked(data)
            return _public(record)

    def has_entitlement(self, username: str, entitlement_id: str) -> bool:
        with self._locked(exclusive=False):
            record = self._find(self._read_unlocked(), username)
            if record is None:
                return False
            return entitlement_id in set(record.get("entitlements", []))

    # --- password change ---------------------------------------------------

    def set_password(self, username: str, password: str) -> dict[str, Any]:
        validate_password(password)
        with self._locked(exclusive=True):
            data = self._read_unlocked()
            record = self._find(data, username)
            if record is None:
                raise AccountError(f"no such account: {username!r}")
            record["password_hash"] = hash_password(password)
            record["failed_attempts"] = 0
            record["locked_until"] = None
            self._write_unlocked(data)
            return _public(record)


__all__ = [
    "AccountError",
    "AccountStore",
    "AuthResult",
    "MAX_FAILED_ATTEMPTS",
    "LOCKOUT_SECONDS",
    "PasswordError",
    "validate_email",
    "validate_username",
]
