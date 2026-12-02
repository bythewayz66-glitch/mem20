"""The accountz provisioning handler: a verified payment becomes entitlements.

Registered by the shop service at import (``app.py``) — this service IS the
deployment that owns account grants. The handler runs inside
``provisioning.provision()``, after the webhook signature has been verified
and the event id claimed, so a replayed event never reaches it twice. Grant
itself is set semantics, so even a second delivery that did reach it could
not hand out a second copy.

Three event types, three honest outcomes:

* ``checkout.session.completed`` — grant the purchased SKU to the logged-in
  account named in the session metadata, or to the account whose email
  matches the Stripe customer, or park it as a pending grant for that email
  until an account claims it.
* ``invoice.paid`` — a subscription payment. Ensure the entitlement is held
  and record the subscription -> account mapping, so a later cancellation
  knows what to take away.
* ``customer.subscription.deleted`` — revoke the entitlement that
  subscription bought, but only when no other live subscription still pays
  for it on that account. One-time purchases are never touched by this path.

Two deliberate limits, stated here so nobody has to discover them:

* A cancellation revokes from the account the ledger names. The ledger only
  ever holds subscriptions this handler itself recorded, so a revoke can
  only fire for a real subscriber — never for an account that merely holds
  the same entitlement through a manual grant. The reverse is not tracked:
  an account that was manually granted every entitlement and also pays for
  a subscription would lose that one entitlement on cancellation, and the
  operator would need to re-grant it.
* A subscription that was created before this handler existed has no ledger
  entry, so its cancellation revokes nothing. The step says so; the
  operator re-grants or revokes by hand.
"""

from __future__ import annotations

import logging
from typing import Any

from mem20accountz.accounts import AccountError, AccountStore
from mem20accountz.entitlements import is_known, load_catalog
from mem20accountz.grants import PendingGrantStore

from . import catalog
from .provisioning import ProvisionRequest, ProvisionResult

log = logging.getLogger("mem20shopz.account_provisioning")

HANDLER_NAME = "accountz"

_account_store: AccountStore | None = None
_grants_store: PendingGrantStore | None = None


def account_store() -> AccountStore:
    global _account_store
    if _account_store is None:
        _account_store = AccountStore()
    return _account_store


def grants_store() -> PendingGrantStore:
    global _grants_store
    if _grants_store is None:
        _grants_store = PendingGrantStore()
    return _grants_store


def _sku_kind(sku_id: str) -> str:
    for item in load_catalog():
        if item.id == sku_id:
            return item.kind
    return catalog.ONE_TIME


def _resolve_sku(request: ProvisionRequest) -> str:
    """The SKU this event paid for: metadata first, then the Stripe Price."""
    if request.sku_id:
        return request.sku_id
    if request.price_id:
        sku = catalog.get_sku_by_price(request.price_id)
        if sku is not None:
            return sku.id
    return ""


def _grant(
    store: AccountStore, username: str, sku_id: str
) -> tuple[bool, str]:
    """Grant, or report that it is already held. Never raises for a held grant."""
    account = store.get(username)
    if account is None:
        return False, f"account {username!r} does not exist; nothing granted"
    if sku_id in account.get("entitlements", []):
        return True, f"{sku_id} already held by {username}"
    store.grant(username, sku_id)
    note = f"granted {sku_id} to {username}"
    if account.get("disabled"):
        note += " (account is disabled; sessions stay refused until re-enabled)"
    return True, note


def _park_pending(request: ProvisionRequest, sku_id: str) -> tuple[bool, str]:
    email = (request.customer_email or "").strip().lower()
    if not email:
        return False, "no account and no customer email; nothing granted or parked"
    grants_store().record_pending(
        email,
        sku_id,
        session_id=request.session_id,
        event_id=request.event_id,
        kind=_sku_kind(sku_id),
    )
    return True, (
        f"no account for {email}; parked a pending grant for {sku_id} "
        "to be claimed by that email"
    )


def _account_for_email(email: str) -> str:
    """The username registered with this email, or '' when there is none."""
    if not email:
        return ""
    found = account_store().find_by_email(email)
    return str(found["username"]) if found else ""


def _handle_checkout(request: ProvisionRequest) -> ProvisionResult:
    steps: list[str] = []
    sku_id = _resolve_sku(request)
    if not sku_id:
        return ProvisionResult(
            provisioned=False,
            handler=HANDLER_NAME,
            detail="checkout has no SKU in metadata and no resolvable price",
            steps=["no SKU on the event; nothing granted"],
        )
    if not is_known(sku_id):
        return ProvisionResult(
            provisioned=False,
            handler=HANDLER_NAME,
            detail=f"{sku_id!r} is not a known entitlement",
            steps=[f"{sku_id!r} is not in the entitlement catalog; nothing granted"],
        )

    username = ""
    if request.account_username:
        if account_store().get(request.account_username) is not None:
            username = request.account_username
        else:
            steps.append(
                f"checkout named account {request.account_username!r}, "
                "which does not exist; falling back to the customer email"
            )
    if not username:
        username = _account_for_email(request.customer_email)

    if username:
        granted, step = _grant(account_store(), username, sku_id)
        steps.append(step)
        if request.subscription_id:
            grants_store().record_subscription(
                request.subscription_id, username, sku_id, request.customer_email
            )
            steps.append(
                f"recorded subscription {request.subscription_id} "
                f"paying for {sku_id} on {username}"
            )
        return ProvisionResult(
            provisioned=granted, handler=HANDLER_NAME, steps=steps
        )

    parked, step = _park_pending(request, sku_id)
    steps.append(step)
    if parked and request.subscription_id:
        grants_store().record_subscription(
            request.subscription_id, "", sku_id, request.customer_email
        )
        steps.append(
            f"recorded subscription {request.subscription_id} for "
            f"{sku_id} with no account yet; the claim will point it at one"
        )
    return ProvisionResult(provisioned=parked, handler=HANDLER_NAME, steps=steps)


def _handle_invoice(request: ProvisionRequest) -> ProvisionResult:
    steps: list[str] = []
    sku_id = _resolve_sku(request)
    if not sku_id:
        return ProvisionResult(
            provisioned=False,
            handler=HANDLER_NAME,
            detail="invoice has no resolvable SKU",
            steps=["no SKU on the invoice; nothing granted"],
        )
    if not is_known(sku_id):
        return ProvisionResult(
            provisioned=False,
            handler=HANDLER_NAME,
            detail=f"{sku_id!r} is not a known entitlement",
            steps=[f"{sku_id!r} is not in the entitlement catalog; nothing granted"],
        )

    username = ""
    if request.subscription_id:
        record = grants_store().subscription(request.subscription_id)
        if record is not None and record.get("username"):
            username = str(record["username"])
    if not username:
        username = _account_for_email(request.customer_email)

    if not username:
        parked, step = _park_pending(request, sku_id)
        steps.append(step)
        return ProvisionResult(provisioned=parked, handler=HANDLER_NAME, steps=steps)

    granted, step = _grant(account_store(), username, sku_id)
    steps.append(step)
    if request.subscription_id:
        grants_store().record_subscription(
            request.subscription_id, username, sku_id, request.customer_email
        )
        steps.append(
            f"recorded subscription {request.subscription_id} "
            f"paying for {sku_id} on {username}"
        )
    return ProvisionResult(provisioned=granted, handler=HANDLER_NAME, steps=steps)


def _handle_subscription_deleted(request: ProvisionRequest) -> ProvisionResult:
    steps: list[str] = []
    subscription_id = request.subscription_id or request.session_id
    record = (
        grants_store().subscription(subscription_id) if subscription_id else None
    )
    if record is None:
        return ProvisionResult(
            provisioned=False,
            handler=HANDLER_NAME,
            detail=f"subscription {subscription_id or 'unknown'} was never recorded",
            steps=[
                "no ledger entry for this subscription; it was never recorded "
                "by this handler (it predates it or was never granted through "
                "it); nothing revoked"
            ],
        )

    username = str(record.get("username") or "")
    sku_id = str(record.get("sku_id") or "")
    grants_store().remove_subscription(subscription_id)
    steps.append(f"removed subscription {subscription_id} from the ledger")
    if not username:
        return ProvisionResult(
            provisioned=False,
            handler=HANDLER_NAME,
            detail="subscription had no account; nothing to revoke",
            steps=steps
            + ["the subscription was recorded for a guest and never claimed"],
        )

    remaining = grants_store().active_subscriptions(username, sku_id)
    if remaining:
        return ProvisionResult(
            provisioned=True,
            handler=HANDLER_NAME,
            detail=f"{sku_id} still held via another live subscription",
            steps=steps
            + [
                f"{username} still has {sku_id} via {', '.join(remaining)}; "
                "nothing revoked"
            ],
        )

    store = account_store()
    account = store.get(username)
    if account is None:
        return ProvisionResult(
            provisioned=False,
            handler=HANDLER_NAME,
            detail=f"account {username!r} no longer exists",
            steps=steps + [f"account {username!r} is gone; nothing to revoke"],
        )
    if sku_id not in account.get("entitlements", []):
        return ProvisionResult(
            provisioned=True,
            handler=HANDLER_NAME,
            detail=f"{username} did not hold {sku_id}",
            steps=steps + [f"{username} did not hold {sku_id}; nothing to revoke"],
        )
    store.revoke(username, sku_id)
    return ProvisionResult(
        provisioned=True,
        handler=HANDLER_NAME,
        detail=f"revoked {sku_id} from {username}",
        steps=steps
        + [f"revoked {sku_id} from {username}; subscription {subscription_id} ended"],
    )


def handle(request: ProvisionRequest) -> ProvisionResult:
    """Grant, ensure, or revoke entitlements for one verified payment event."""
    if request.event_type == "checkout.session.completed":
        return _handle_checkout(request)
    if request.event_type == "invoice.paid":
        return _handle_invoice(request)
    if request.event_type == "customer.subscription.deleted":
        return _handle_subscription_deleted(request)
    return ProvisionResult(
        provisioned=False,
        handler=HANDLER_NAME,
        detail=f"accountz does not handle {request.event_type}",
        steps=[f"event type {request.event_type} is not an accountz event"],
    )


__all__ = ["HANDLER_NAME", "account_store", "grants_store", "handle"]
