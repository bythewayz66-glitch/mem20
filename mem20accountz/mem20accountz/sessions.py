"""Session tokens: HMAC-signed, expiring, no server-side session table.

A token is ``base64url(username.expiry.nonce.signature)`` where the
signature is HMAC-SHA256 over ``username.expiry.nonce`` with the session
secret. Verification needs only the secret, so either shop process can
accept a token the other one issued, and a restart does not log anyone out.

The secret comes from ``MEM20ACCOUNTZ_SESSION_SECRET`` when set; otherwise
a secret file is created once in the store directory (32 random bytes, mode
0600) and reused. The secret file is estate state, never committed. A token
stays valid for 30 days unless the account is disabled — ``verify`` checks
the account through the store, so disabling an account kills its sessions
without a revocation list.
"""

from __future__ import annotations

import base64
import binascii
import hashlib
import hmac
import os
import secrets
import time
from typing import TYPE_CHECKING

from . import estate

if TYPE_CHECKING:
    from .accounts import AccountStore

SESSION_TTL_SECONDS = 30 * 24 * 3600
ENV_SESSION_SECRET = "MEM20ACCOUNTZ_SESSION_SECRET"


class SessionError(ValueError):
    """A session token is unusable."""


def _secret(store_dir: str | None = None) -> bytes:
    env = os.environ.get(ENV_SESSION_SECRET)
    if env:
        return env.encode("utf-8")
    directory = estate.resolve_store_dir(store_dir)
    os.makedirs(directory, mode=0o700, exist_ok=True)
    path = os.path.join(directory, estate.SESSION_SECRET_FILE)
    if os.path.isfile(path):
        with open(path, "rb") as handle:
            return handle.read().strip()
    value = secrets.token_hex(32).encode("utf-8")
    tmp = f"{path}.tmp.{os.getpid()}"
    with open(tmp, "wb") as handle:
        handle.write(value)
    os.chmod(tmp, 0o600)
    os.replace(tmp, path)
    return value


def issue(username: str, store_dir: str | None = None, ttl: int = SESSION_TTL_SECONDS) -> str:
    expiry = int(time.time()) + int(ttl)
    nonce = secrets.token_hex(8)
    payload = f"{username}.{expiry}.{nonce}"
    signature = hmac.new(
        _secret(store_dir), payload.encode("utf-8"), hashlib.sha256
    ).hexdigest()
    raw = f"{payload}.{signature}".encode("utf-8")
    return base64.urlsafe_b64encode(raw).decode("ascii")


def verify(
    token: str, store: "AccountStore | None" = None, store_dir: str | None = None
) -> str | None:
    """The username the token belongs to, or None when it is not valid.

    A token is invalid when it does not decode, its signature does not match,
    it has expired, or its account no longer exists or is disabled.
    """
    try:
        raw = base64.urlsafe_b64decode(token.encode("ascii")).decode("utf-8")
        # Reject non-canonical tokens: urlsafe_b64decode silently discards
        # anything after the padding, so a token with junk appended would
        # otherwise verify as the original token. Tokens are issued by
        # issue(), which always produces canonical base64, so a legitimate
        # token always round-trips exactly.
        if base64.urlsafe_b64encode(raw.encode("utf-8")).decode("ascii") != token:
            return None
        # Split from the right: usernames may contain dots, the trailing
        # three fields never do.
        username, expiry, _nonce, signature = raw.rsplit(".", 3)
        payload = f"{username}.{expiry}.{_nonce}"
    except (ValueError, binascii.Error, UnicodeDecodeError):
        return None
    expected = hmac.new(
        _secret(store_dir), payload.encode("utf-8"), hashlib.sha256
    ).hexdigest()
    if not hmac.compare_digest(signature, expected):
        return None
    try:
        if int(expiry) < int(time.time()):
            return None
    except ValueError:
        return None
    if store is not None:
        account = store.get(username)
        if account is None or account.get("disabled"):
            return None
    return username
