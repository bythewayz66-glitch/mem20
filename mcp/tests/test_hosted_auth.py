"""Tests for mcp/hosted_auth.py — optional Bearer-token auth.

The point of these tests is the contract the task states: no token means
anonymous and exactly today's behaviour; a good token resolves to the
account's entitlements; a bad token is refused, never silently treated
as anonymous; and the filtering follows the real entitlement map.

The MCP tool registry itself needs the SDK and a live transport, which
is explicitly out of scope for unit tests here (see
test_operational_surface.py); the end-to-end proof is the live
verification against the running server. What *is* tested here is every
piece the handlers depend on, plus a static check that the shipped
server.py actually wires those pieces in.
"""

from __future__ import annotations

import asyncio
import sys
from pathlib import Path

import pytest

pytestmark = pytest.mark.unit

MCP_ROOT = Path(__file__).resolve().parents[1]
REPO_ROOT = MCP_ROOT.parent

sys.path.insert(0, str(MCP_ROOT))
sys.path.insert(0, str(REPO_ROOT / "mem20accountz"))

import hosted_auth  # noqa: E402
from hosted_auth import (  # noqa: E402
    AuthIdentity,
    HostedAuthMiddleware,
    InvalidTokenError,
    get_identity,
    resolve_bearer,
    tool_allowed,
)
from mem20accountz import accounts, domains, entitlements, sessions  # noqa: E402


@pytest.fixture(autouse=True)
def _fresh_caches():
    domains.reset_cache()
    entitlements.reset_cache()
    yield
    domains.reset_cache()
    entitlements.reset_cache()


@pytest.fixture()
def store(tmp_path):
    return accounts.AccountStore(store_dir=str(tmp_path))


@pytest.fixture()
def photo_user(store):
    store.create("photo-user", "correct horse battery staple")
    store.grant("photo-user", "photo-memory")
    return store


@pytest.fixture()
def photo_token(photo_user, tmp_path):
    return sessions.issue("photo-user", store_dir=str(tmp_path))


# --- token resolution -------------------------------------------------


def test_no_header_is_anonymous(store):
    assert resolve_bearer(None, store=store) is None
    assert resolve_bearer("", store=store) is None


def test_good_token_resolves_to_the_account_and_its_domains(store, photo_token):
    identity = resolve_bearer(f"Bearer {photo_token}", store=store)
    assert identity is not None
    assert identity.username == "photo-user"
    assert identity.entitlements == frozenset({"photo-memory"})
    assert identity.domains == frozenset({"memory", "mem20sensorymemoryingestz"})


def test_bad_token_is_refused_not_downgraded(store, photo_token):
    with pytest.raises(InvalidTokenError):
        resolve_bearer("Bearer this-is-not-a-token", store=store)
    with pytest.raises(InvalidTokenError):
        resolve_bearer(f"Bearer {photo_token}tampered", store=store)


def test_expired_token_is_refused(store, photo_user, tmp_path):
    token = sessions.issue("photo-user", store_dir=str(tmp_path), ttl=-10)
    with pytest.raises(InvalidTokenError):
        resolve_bearer(f"Bearer {token}", store=store)


def test_disabled_account_is_refused(store, tmp_path):
    store.create("locked-user", "correct horse battery staple")
    store.grant("locked-user", "photo-memory")
    store.set_disabled("locked-user", True)
    token = sessions.issue("locked-user", store_dir=str(tmp_path))
    with pytest.raises(InvalidTokenError):
        resolve_bearer(f"Bearer {token}", store=store)


def test_non_bearer_header_is_refused(store):
    with pytest.raises(InvalidTokenError):
        resolve_bearer("Basic dXNlcjpwYXNz", store=store)
    with pytest.raises(InvalidTokenError):
        resolve_bearer("Bearer", store=store)


def test_all_entitlements_resolve_to_the_full_surface(store, tmp_path):
    store.create("full-user", "correct horse battery staple")
    store.grant_all("full-user")
    token = sessions.issue("full-user", store_dir=str(tmp_path))
    identity = resolve_bearer(f"Bearer {token}", store=store)
    assert identity is not None
    assert len(identity.domains) == 138


# --- filtering --------------------------------------------------------


def test_anonymous_may_use_everything():
    assert tool_allowed("memory_store", None)
    assert tool_allowed("kilnz_budget", None)
    # An unknown tool cannot be proven entitled, even for anonymous.
    assert not tool_allowed("no_such_tool", None)


def test_restricted_identity_sees_a_strict_subset(store, photo_token):
    identity = resolve_bearer(f"Bearer {photo_token}", store=store)
    assert identity is not None
    assert tool_allowed("memory_store", identity)
    assert tool_allowed("memory_recall", identity)
    assert not tool_allowed("kilnz_budget", identity)
    assert not tool_allowed("memory_engine_namespace", identity)
    assert not tool_allowed("no_such_tool", identity)


def test_enterprise_identity_may_use_everything(store, tmp_path):
    store.create("ent-user", "correct horse battery staple")
    store.grant("ent-user", "enterprise")
    token = sessions.issue("ent-user", store_dir=str(tmp_path))
    identity = resolve_bearer(f"Bearer {token}", store=store)
    assert identity is not None
    assert tool_allowed("memory_store", identity)
    assert tool_allowed("kilnz_budget", identity)
    assert not tool_allowed("no_such_tool", identity)


# --- the ASGI middleware ----------------------------------------------


def _scope(authorization: str | None):
    headers = []
    if authorization is not None:
        headers.append((b"authorization", authorization.encode("latin-1")))
    return {"type": "http", "headers": headers}


def _run_middleware(middleware, scope):
    seen: dict = {}
    sent: list = []

    async def inner_app(inner_scope, receive, send):
        seen["identity"] = get_identity()
        await send({"type": "http.response.start", "status": 200, "headers": []})
        await send({"type": "http.response.body", "body": b"ok"})

    async def receive():
        return {"type": "http.request", "body": b""}

    async def send(message):
        sent.append(message)

    asyncio.run(middleware(inner_app)(scope, receive, send))
    return seen, sent


def test_middleware_passes_anonymous_through(store):
    seen, sent = _run_middleware(
        lambda app: HostedAuthMiddleware(app, store=store), _scope(None)
    )
    assert seen["identity"] is None
    assert sent[0]["status"] == 200


def test_middleware_sets_the_identity_for_a_good_token(store, photo_token):
    seen, sent = _run_middleware(
        lambda app: HostedAuthMiddleware(app, store=store),
        _scope(f"Bearer {photo_token}"),
    )
    assert seen["identity"] is not None
    assert seen["identity"].username == "photo-user"
    assert sent[0]["status"] == 200
    # The contextvar is reset after the request: nothing leaks out.
    assert get_identity() is None


def test_middleware_refuses_a_bad_token_with_401_and_never_calls_the_app(store):
    called = []

    async def inner_app(scope, receive, send):
        called.append(True)

    async def receive():
        return {"type": "http.request", "body": b""}

    sent = []

    async def send(message):
        sent.append(message)

    asyncio.run(
        HostedAuthMiddleware(inner_app, store=store)(
            _scope("Bearer garbage"), receive, send
        )
    )
    assert called == []
    assert sent[0]["status"] == 401
    assert b"invalid or expired session token" in sent[1]["body"]


def test_middleware_passes_non_http_scopes_through(store):
    seen, sent = _run_middleware(
        lambda app: HostedAuthMiddleware(app, store=store),
        {"type": "lifespan", "headers": []},
    )
    assert seen["identity"] is None
    assert sent[0]["status"] == 200


# --- the shipped server actually wires it in --------------------------


def test_server_wires_hosted_auth_into_both_handlers_and_the_http_app():
    src = (MCP_ROOT / "server.py").read_text(encoding="utf-8")
    assert "import hosted_auth" in src
    # tools/list filters to the identity's tools.
    assert "tools = [t for t in tools if hosted_auth.tool_allowed(t.name, identity)]" in src
    # tools/call refuses a non-entitled tool with a clear error.
    assert "is not available to account" in src
    assert "hosted_auth.tool_allowed(tool_name, identity)" in src
    # The HTTP app is wrapped so the middleware resolves the token.
    assert "http_app = hosted_auth.wrap_app(http_app)" in src
    # And the wiring is fail-closed on a missing module, not a crash.
    assert "hosted_auth is not None" in src
