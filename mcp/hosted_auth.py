"""Optional Bearer-token auth for the hosted MCP surface.

A hosted customer logs in through the shop and gets a mem20accountz
session token. When a request to the MCP server carries that token as
``Authorization: Bearer <token>``, this module resolves it to an
identity — the account plus the tool domains its entitlements unlock —
and the server filters ``tools/list`` and refuses ``tools/call`` outside
those domains.

Three rules, all deliberate:

* **No token means anonymous, exactly as today.** Teamz agents connect
  without tokens and must keep working untouched; anonymous requests
  see the full surface and call anything.
* **A bad token is refused, never silently treated as anonymous.** A
  token that does not decode, has a bad signature, has expired, or
  belongs to a missing or disabled account gets an HTTP 401 before the
  request reaches the MCP handler. Silently downgrading a bad token to
  anonymous would hand the full surface to anyone holding a stale token.
* **Auth must never take the server down.** If mem20accountz cannot be
  imported, the module still loads, anonymous traffic works exactly as
  before, and any Bearer token is refused (it cannot be verified).

The identity travels on a :class:`contextvars.ContextVar` set by the
ASGI middleware that wraps the Starlette app, so the MCP handlers read
it with :func:`get_identity` without the MCP SDK needing to know about
HTTP headers at all.
"""

from __future__ import annotations

import contextvars
import logging
from dataclasses import dataclass

log = logging.getLogger(__name__)

try:
    from mem20accountz import accounts as _accounts
    from mem20accountz import mapping as _mapping
    from mem20accountz import sessions as _sessions

    _ACCOUNTZ_AVAILABLE = True
except Exception:  # noqa: BLE001 - auth is optional; see module docstring
    _accounts = None  # type: ignore[assignment]
    _mapping = None  # type: ignore[assignment]
    _sessions = None  # type: ignore[assignment]
    _ACCOUNTZ_AVAILABLE = False


class InvalidTokenError(ValueError):
    """A Bearer token was presented and cannot be accepted."""


@dataclass(frozen=True)
class AuthIdentity:
    """A resolved hosted customer: who they are and what they may use."""

    username: str
    entitlements: frozenset
    domains: frozenset


#: The identity for the request being handled, or None for anonymous.
AUTH_IDENTITY: contextvars.ContextVar[AuthIdentity | None] = contextvars.ContextVar(
    "mem20_hosted_auth_identity", default=None
)


def get_identity() -> AuthIdentity | None:
    """The identity resolved for this request, or None when anonymous."""
    return AUTH_IDENTITY.get()


def tool_allowed(tool_name: str, identity: AuthIdentity | None) -> bool:
    """Whether a tool may be listed or called for an identity.

    Anonymous (None) may use everything on the surface — today's
    behaviour. An authenticated identity may use only the tools in its
    unlocked domains. A tool that is not on the surface at all is never
    allowed, for anyone: an unmapped tool cannot be proven entitled.
    """
    from mem20accountz import domains as _domains

    domain = _domains.tool_domain(tool_name)
    if domain is None:
        return False
    if identity is None:
        return True
    return domain in identity.domains


def resolve_bearer(authorization: str | None, store: object = None) -> AuthIdentity | None:
    """Resolve an Authorization header value to an identity.

    Returns None when no token was presented (anonymous). Raises
    :class:`InvalidTokenError` when a token was presented and cannot be
    accepted.
    """
    if not authorization:
        return None
    parts = authorization.strip().split(None, 1)
    if len(parts) != 2 or parts[0].lower() != "bearer" or not parts[1].strip():
        raise InvalidTokenError("Authorization header is not a Bearer token")
    token = parts[1].strip()
    if not _ACCOUNTZ_AVAILABLE:
        raise InvalidTokenError("hosted auth is unavailable on this server")
    account_store = store if store is not None else _accounts.AccountStore()
    # The secret lives in the store directory, so verify must read it from
    # the same directory the store object points at — otherwise a token
    # issued for one store would be checked against another store's secret.
    store_dir = getattr(account_store, "store_dir", None)
    username = _sessions.verify(token, store=account_store, store_dir=store_dir)
    if username is None:
        raise InvalidTokenError("invalid or expired session token")
    account = account_store.get(username)
    if account is None or account.get("disabled"):
        raise InvalidTokenError("invalid or expired session token")
    entitlements = frozenset(account.get("entitlements", []))
    return AuthIdentity(
        username=username,
        entitlements=entitlements,
        domains=frozenset(_mapping.domains_for_entitlements(entitlements)),
    )


def _header_value(headers: object) -> str | None:
    """The Authorization value from ASGI headers or a plain mapping."""
    if headers is None:
        return None
    if isinstance(headers, dict):
        for key, value in headers.items():
            if str(key).lower() == "authorization":
                return str(value)
        return None
    for key, value in headers:  # ASGI: list of (bytes, bytes)
        if isinstance(key, bytes):
            key = key.decode("latin-1")
        if isinstance(value, bytes):
            value = value.decode("latin-1")
        if str(key).lower() == "authorization":
            return str(value)
    return None


class HostedAuthMiddleware:
    """Pure ASGI middleware: resolve the Bearer token, set the identity.

    Only HTTP scopes are touched, and only to read the Authorization
    header. There is no buffering: the inner app is awaited in the same
    task, so the contextvar is visible to the MCP handlers. A bad token
    is answered with 401 here and never reaches the MCP handler.
    """

    def __init__(self, app, store: object = None) -> None:
        self.app = app
        self.store = store

    async def __call__(self, scope, receive, send):
        if scope.get("type") != "http":
            await self.app(scope, receive, send)
            return
        try:
            identity = resolve_bearer(
                _header_value(scope.get("headers", [])), store=self.store
            )
        except InvalidTokenError as exc:
            body = b'{"error": "invalid or expired session token"}'
            log.warning("hosted auth refused a request: %s", exc)
            await send(
                {
                    "type": "http.response.start",
                    "status": 401,
                    "headers": [
                        (b"content-type", b"application/json"),
                        (b"content-length", str(len(body)).encode("ascii")),
                    ],
                }
            )
            await send({"type": "http.response.body", "body": body})
            return
        token = AUTH_IDENTITY.set(identity)
        try:
            await self.app(scope, receive, send)
        finally:
            AUTH_IDENTITY.reset(token)


def wrap_app(app, store: object = None):
    """Wrap an ASGI app with hosted auth. Returns the app unchanged when
    mem20accountz is unavailable — anonymous traffic must keep working."""
    if not _ACCOUNTZ_AVAILABLE:
        log.warning(
            "mem20accountz is unavailable; hosted auth is off and every "
            "request is anonymous"
        )
        return app
    return HostedAuthMiddleware(app, store=store)
