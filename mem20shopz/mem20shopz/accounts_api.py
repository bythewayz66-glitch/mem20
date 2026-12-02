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

from typing import Any

from fastapi import APIRouter, Body, Header, HTTPException

from mem20accountz import entitlements as entitlements_mod
from mem20accountz import sessions
from mem20accountz.accounts import AccountStore

router = APIRouter(prefix="/api/accounts", tags=["accounts"])

_store: AccountStore | None = None


def account_store() -> AccountStore:
    global _store
    if _store is None:
        _store = AccountStore()
    return _store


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


@router.get("/entitlements")
def list_entitlements() -> dict[str, Any]:
    items = entitlements_mod.load_catalog()
    return {"count": len(items), "entitlements": [e.as_dict() for e in items]}
