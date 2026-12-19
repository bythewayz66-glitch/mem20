"""Customer login for the shared hosted mem20.

These endpoints are the front door to the account store (``mem20accountz``):
a customer logs in with a username and password and gets a signed session
token plus the entitlements their purchases grant them. The token is checked
on every call to ``/api/accounts/me`` — a bad, expired, or disabled-account
token gets a 401 and nothing else.

Deliberate refusals, stated plainly:

* A wrong password and an unknown username both return 401 with the same
  message. Telling the caller which one was wrong would let anyone probe
  for real usernames.
* A locked account (five wrong passwords in a row) returns 423, because the
  caller needs to know waiting will help and guessing will not.
* Nothing here ever returns a password hash, and nothing logs a password.
"""

from __future__ import annotations

import os
from typing import Any

from fastapi import APIRouter, Body, Header, HTTPException

from mem20accountz import domains as domains_mod
from mem20accountz import entitlements as entitlements_mod
from mem20accountz import mapping as mapping_mod
from mem20accountz import sessions
from mem20accountz import accounts as accounts_mod
from mem20accountz.accounts import AccountError, AccountStore, validate_email
from mem20accountz.grants import PendingGrantStore

from . import fresh

router = APIRouter(prefix="/api/accounts", tags=["accounts"])

_store: AccountStore | None = None
_grants_store: PendingGrantStore | None = None


def account_store() -> AccountStore:
    global _store
    if _store is None:
        _store = AccountStore()
    return _store


def grants_store() -> PendingGrantStore:
    global _grants_store
    if _grants_store is None:
        _grants_store = PendingGrantStore()
    return _grants_store


def _bearer(authorization: str | None) -> str:
    if not authorization or not authorization.startswith("Bearer "):
        raise HTTPException(status_code=401, detail="a session token is required")
    token = authorization[len("Bearer "):].strip()
    if not token:
        raise HTTPException(status_code=401, detail="a session token is required")
    return token


@router.post("/login")
def login(payload: dict[str, Any] = Body(default_factory=dict)) -> dict[str, Any]:  # noqa: B008
    username = str(payload.get("username", "") or "")
    password = str(payload.get("password", "") or "")
    if not username or not password:
        raise HTTPException(
            status_code=400, detail="username and password are required"
        )
    store = account_store()
    result = store.authenticate(username, password)
    if result.reason == "locked":
        raise HTTPException(
            status_code=423,
            detail="account locked after too many wrong passwords; try again later",
        )
    if not result.ok:
        raise HTTPException(
            status_code=401, detail="invalid username or password"
        )
    account = store.get(result.username)
    if account is None:  # pragma: no cover - authenticate just found it
        raise HTTPException(status_code=401, detail="invalid username or password")
    return {
        "username": account["username"],
        "token": sessions.issue(account["username"], store_dir=store.store_dir),
        "entitlements": account["entitlements"],
    }


@router.get("/me")
def me(authorization: str | None = Header(default=None)) -> dict[str, Any]:
    store = account_store()
    username = sessions.verify(
        _bearer(authorization), store=store, store_dir=store.store_dir
    )
    if username is None:
        raise HTTPException(status_code=401, detail="invalid or expired session")
    account = store.get(username)
    if account is None:  # pragma: no cover - verify just found it
        raise HTTPException(status_code=401, detail="invalid or expired session")
    return account


@router.post("/claim")
def claim(payload: dict[str, Any] = Body(default_factory=dict)) -> dict[str, Any]:  # noqa: B008
    """Claim guest purchases for an account, by the email they were bought with.

    A buyer who paid without logging in has their purchase parked as a
    pending grant keyed by the Stripe customer email. Claiming creates the
    account (or logs into it, with the same password check as /login) and
    attaches every parked grant for that email, consuming each one exactly
    once. A claim with a different email attaches nothing: the grant stays
    parked for the email that actually paid.

    The account's email is set from the claim when it has none, and must
    match when it already has one — otherwise a buyer could claim another
    buyer's purchase into their own account by naming the right email.
    """
    username = str(payload.get("username", "") or "")
    password = str(payload.get("password", "") or "")
    email = str(payload.get("email", "") or "")
    if not username or not password or not email:
        raise HTTPException(
            status_code=400, detail="username, password, and email are required"
        )
    try:
        normalised = validate_email(email)
    except AccountError as exc:
        raise HTTPException(status_code=400, detail=str(exc)) from exc

    store = account_store()
    existing = store.get(username)
    if existing is None:
        account = store.create(username, password, email=normalised)
    else:
        result = store.authenticate(username, password)
        if result.reason == "locked":
            raise HTTPException(
                status_code=423,
                detail="account locked after too many wrong passwords; try again later",
            )
        if not result.ok:
            raise HTTPException(status_code=401, detail="invalid username or password")
        account = existing
        current = str(account.get("email") or "")
        if current and current.lower() != normalised:
            raise HTTPException(
                status_code=409,
                detail="this account already has a different email",
            )
        if not current:
            account = store.set_email(username, normalised)

    grants = grants_store()
    attached: list[str] = []
    skipped: list[dict[str, str]] = []
    for grant in grants.pending_for(normalised):
        try:
            store.grant(username, grant["sku_id"])
        except AccountError as exc:
            skipped.append({"sku_id": grant["sku_id"], "reason": str(exc)})
            continue
        attached.append(grant["sku_id"])
    if attached:
        grants.consume_pending(normalised, attached)
    grants.reassign_subscriptions(normalised, username)
    return {
        **store.get(username),
        "attached": attached,
        "skipped": skipped,
    }


@router.get("/policy")
def policy() -> dict[str, Any]:
    """The account numbers the login page prints, from the constants the
    server actually enforces — never copied into the page."""
    return {
        "max_failed_attempts": accounts_mod.MAX_FAILED_ATTEMPTS,
        "lockout_seconds": accounts_mod.LOCKOUT_SECONDS,
        "session_ttl_seconds": sessions.SESSION_TTL_SECONDS,
    }


@router.get("/entitlements")
def list_entitlements() -> dict[str, Any]:
    """The public entitlement catalog, with what each product unlocks.

    ``domains`` is the sorted list of tool domains the entitlement opens on
    the hosted MCP surface and ``tool_count`` is how many tools that is,
    both computed from the same mapping the MCP server enforces
    (``mem20accountz/mapping.py``) — never copied into this file, so the
    page cannot drift from what the server actually allows.
    """
    entries = entitlements_mod.load_catalog()
    amounts = {entry.id: entry.amount_cents for entry in entries}
    items: list[dict[str, Any]] = []
    for entry in entries:
        record = entry.as_dict()
        record["description"] = fresh.render(entry.description, amounts)
        record["docs_url"] = fresh.docs_url(entry.id)
        entry_domains = mapping_mod.domains_for_entitlement(entry.id)
        record["domains"] = entry_domains
        record["tool_count"] = sum(
            len(domains_mod.domain_tools(domain)) for domain in entry_domains
        )
        items.append(record)
    return {"count": len(items), "entitlements": items}


@router.get("/mcp")
def mcp_endpoint() -> dict[str, Any]:
    """Where the hosted MCP server answers, and whether it is public yet.

    The hosted mem20 is used over MCP (Streamable HTTP: POST initialize at
    the root path) with the account's session token as a Bearer token.
    ``endpoint`` is the address that answers today; ``public_endpoint`` is
    the public address when one is configured. Until a public address
    exists the response says so plainly instead of pointing the customer
    at a URL that does not answer.
    """
    endpoint = (
        os.environ.get("MEM20SHOP_MCP_URL") or "http://100.87.46.34:8082"
    ).strip().rstrip("/")
    public = (os.environ.get("MEM20SHOP_MCP_PUBLIC_URL") or "").strip() or None
    return {
        "endpoint": endpoint,
        "public_endpoint": public,
        "transport": "streamable-http",
        "path": "/",
        "note": (
            "The hosted MCP server answers on the Tailscale network at this "
            "address. No public MCP endpoint is configured for this shop."
            if public is None
            else "The hosted MCP server answers at the public address."
        ),
    }
