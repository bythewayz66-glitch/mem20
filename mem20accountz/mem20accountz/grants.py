"""Pending purchase grants and the subscription ledger.

When a buyer pays without being logged in, the webhook cannot know which
account the purchase belongs to. The grant is parked here, keyed by the
Stripe customer email, until an account claims it with that same email.
A grant is consumed exactly once: claiming attaches the entitlement and
removes the parked grant, and granting is set semantics, so even a crash
between the two cannot hand out a second copy.

Subscriptions are tracked the same way: a subscription id maps to the
account and SKU it pays for. That is what lets a later
``customer.subscription.deleted`` revoke exactly the entitlement that
subscription bought — and only when no other live subscription still pays
for the same entitlement on that account.

Storage is one JSON file next to the account store::

    <store>/grants.json
        {"version": 1,
         "pending": [{"email", "sku_id", "session_id", "event_id",
                      "kind", "created_at"}],
         "subscriptions": {"sub_...": {"username", "sku_id", "email",
                                       "created_at"}}}

Same durability rules as the account store: atomic temp+rename writes under
an exclusive ``fcntl`` lock on a sibling lock file, because the shop and the
store are two processes sharing one account store. The file holds no
passwords and no secrets — only emails, SKU ids, and Stripe ids.
"""

from __future__ import annotations

import fcntl
import json
import os
from contextlib import contextmanager
from datetime import datetime, timezone
from typing import Any, Iterator

from . import estate

GRANTS_FILE = "grants.json"
GRANTS_LOCK_FILE = "grants.lock"


class GrantError(ValueError):
    """A grant operation was refused."""


def _now() -> str:
    return datetime.now(timezone.utc).isoformat()


class PendingGrantStore:
    """The JSON grants file, with locked atomic writes."""

    def __init__(self, store_dir: str | None = None) -> None:
        self.store_dir = estate.resolve_store_dir(store_dir)
        self.path = os.path.join(self.store_dir, GRANTS_FILE)
        self.lock_path = os.path.join(self.store_dir, GRANTS_LOCK_FILE)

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
            return {"version": 1, "pending": [], "subscriptions": {}}
        try:
            with open(self.path, encoding="utf-8") as handle:
                data = json.load(handle)
        except (OSError, ValueError) as exc:
            raise GrantError(f"grants store {self.path} is unreadable: {exc}") from exc
        if (
            not isinstance(data, dict)
            or not isinstance(data.get("pending"), list)
            or not isinstance(data.get("subscriptions"), dict)
        ):
            raise GrantError(f"grants store {self.path} has the wrong shape")
        return data

    def _write_unlocked(self, data: dict[str, Any]) -> None:
        tmp = f"{self.path}.tmp.{os.getpid()}"
        with open(tmp, "w", encoding="utf-8") as handle:
            json.dump(data, handle, indent=2, sort_keys=True)
            handle.write("\n")
        os.chmod(tmp, 0o600)
        os.replace(tmp, self.path)
        os.chmod(self.path, 0o600)

    # --- pending grants ----------------------------------------------------

    def record_pending(
        self,
        email: str,
        sku_id: str,
        session_id: str = "",
        event_id: str = "",
        kind: str = "one_time",
    ) -> dict[str, Any]:
        """Park a grant for the buyer at this email.

        Idempotent on (email, sku_id, session_id): a retried webhook that
        parks the same purchase twice leaves one grant, not two.
        """
        if not email or not sku_id:
            raise GrantError("a pending grant needs an email and a sku_id")
        normalised = email.strip().lower()
        with self._locked(exclusive=True):
            data = self._read_unlocked()
            for existing in data["pending"]:
                if (
                    existing.get("email") == normalised
                    and existing.get("sku_id") == sku_id
                    and existing.get("session_id") == session_id
                ):
                    return dict(existing)
            grant = {
                "email": normalised,
                "sku_id": sku_id,
                "session_id": session_id,
                "event_id": event_id,
                "kind": kind,
                "created_at": _now(),
            }
            data["pending"].append(grant)
            self._write_unlocked(data)
            return dict(grant)

    def pending_for(self, email: str) -> list[dict[str, Any]]:
        wanted = email.strip().lower()
        with self._locked(exclusive=False):
            return [
                dict(g)
                for g in self._read_unlocked()["pending"]
                if g.get("email") == wanted
            ]

    def consume_pending(
        self, email: str, sku_ids: list[str] | None = None
    ) -> list[dict[str, Any]]:
        """Remove parked grants for this email and return what was consumed.

        With no sku_ids every parked grant for the email is consumed; with a
        list only those SKUs are. A grant that was never parked cannot be
        consumed, so a second claim finds nothing to attach.
        """
        wanted = email.strip().lower()
        with self._locked(exclusive=True):
            data = self._read_unlocked()
            kept: list[dict[str, Any]] = []
            consumed: list[dict[str, Any]] = []
            for grant in data["pending"]:
                if grant.get("email") == wanted and (
                    sku_ids is None or grant.get("sku_id") in sku_ids
                ):
                    consumed.append(dict(grant))
                else:
                    kept.append(grant)
            if consumed:
                data["pending"] = kept
                self._write_unlocked(data)
            return consumed

    # --- subscriptions -----------------------------------------------------

    def record_subscription(
        self, subscription_id: str, username: str, sku_id: str, email: str = ""
    ) -> dict[str, Any]:
        """Remember that this subscription pays for this SKU on this account.

        Upsert: a renewal invoice re-records the same mapping, which must
        not create a second entry. A subscription recorded for a guest
        (empty username) is re-pointed at the claiming account later.
        """
        if not subscription_id or not sku_id:
            raise GrantError("a subscription record needs an id and a sku_id")
        with self._locked(exclusive=True):
            data = self._read_unlocked()
            record = {
                "username": username,
                "sku_id": sku_id,
                "email": email.strip().lower(),
                "created_at": _now(),
            }
            data["subscriptions"][subscription_id] = record
            self._write_unlocked(data)
            return dict(record)

    def subscription(self, subscription_id: str) -> dict[str, Any] | None:
        with self._locked(exclusive=False):
            record = self._read_unlocked()["subscriptions"].get(subscription_id)
            return dict(record) if record is not None else None

    def remove_subscription(self, subscription_id: str) -> dict[str, Any] | None:
        with self._locked(exclusive=True):
            data = self._read_unlocked()
            record = data["subscriptions"].pop(subscription_id, None)
            if record is not None:
                self._write_unlocked(data)
                return dict(record)
            return None

    def active_subscriptions(self, username: str, sku_id: str) -> list[str]:
        """Live subscription ids paying for this SKU on this account."""
        with self._locked(exclusive=False):
            return sorted(
                sub_id
                for sub_id, record in self._read_unlocked()["subscriptions"].items()
                if record.get("username") == username and record.get("sku_id") == sku_id
            )

    def reassign_subscriptions(self, email: str, username: str) -> list[str]:
        """Point guest-recorded subscriptions at the account that claimed them.

        A subscription first seen on a guest invoice has no username yet.
        When that buyer claims with the same email, the mapping moves to
        their account so a later cancellation revokes from the right place.
        """
        wanted = email.strip().lower()
        with self._locked(exclusive=True):
            data = self._read_unlocked()
            moved: list[str] = []
            for sub_id, record in data["subscriptions"].items():
                if record.get("email") == wanted and not record.get("username"):
                    record["username"] = username
                    moved.append(sub_id)
            if moved:
                self._write_unlocked(data)
            return sorted(moved)

    # --- status ------------------------------------------------------------

    def counts(self) -> dict[str, int]:
        with self._locked(exclusive=False):
            data = self._read_unlocked()
            return {
                "pending": len(data["pending"]),
                "subscriptions": len(data["subscriptions"]),
            }


__all__ = ["GrantError", "PendingGrantStore"]
