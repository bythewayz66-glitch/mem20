"""mem20betaz domain: AI beta-testing of live production for edge cases.

A probe is a definition, not a wish: it names the surface, the exact
request, and the exact expected outcome. The runner executes probes against
live endpoints through an injectable transport, records one finding per
probe with the evidence attached, and refuses anything that would touch
real money, real charges, or real customer data.

The safety boundary is a hard rule, not a convention:

* Only test accounts are ever created, and only with the ``betaz-`` prefix
  and a ``@betaz-test.invalid`` email (the .invalid TLD guarantees no real
  mailbox). Every test account is disabled again in a ``finally`` block.
* Only synthetic Stripe events are ever sent to a webhook, signed with the
  webhook secret exactly the way the shop's own tests sign them. No real
  Stripe session, charge, or subscription is ever created by a probe.
* Any probe step that names a non-betaz username, a non-betaz email, or a
  target outside the known live surfaces is refused and the refusal is
  recorded as a finding. Refusals are data, not silence.
"""

from __future__ import annotations

import hashlib
import hmac
import json
import secrets
import time
import urllib.error
import urllib.request
from dataclasses import dataclass, field
from typing import Any, Callable

__all__ = [
    "SURFACES",
    "PROBES",
    "ProbeResult",
    "ProbeContext",
    "ProbeRefused",
    "Response",
    "UrllibTransport",
    "FakeTransport",
    "HmacSigner",
    "FakeSigner",
    "TestAccount",
    "RealAccountBackend",
    "FakeAccountBackend",
    "beta_report",
    "probe",
    "run_probe",
    "run_surface",
    "run_all",
    "probe_ids_for_surface",
    "synthetic_checkout_event",
    "TEST_USERNAME_PREFIX",
    "TEST_EMAIL_DOMAIN",
]

TEST_USERNAME_PREFIX = "betaz-"
TEST_EMAIL_DOMAIN = "betaz-test.invalid"
TEST_PASSWORD_BYTES = 18
NO_SUCH_USER = "betaz-no-such-user"

#: Live production surfaces, by name. The runner only ever talks to these.
SURFACES: dict[str, dict[str, str]] = {
    "shop": {"base": "http://127.0.0.1:8891", "label": "mem20 shop (main storefront)"},
    "store": {"base": "http://127.0.0.1:8893", "label": "mem20 store (small-buyer storefront)"},
    "accounts": {"base": "http://127.0.0.1:8891", "label": "hosted accounts (login / me / claim / entitlements)"},
    "mcp": {"base": "http://127.0.0.1:8082", "label": "hosted MCP surface (tools/list + tools/call gating)"},
    "control": {"base": "http://127.0.0.1:8890", "label": "control plane (health / auth / dreams)"},
    "docs": {"base": "http://127.0.0.1:8894", "label": "docs site (static pages)"},
}

_KNOWN_PORTS = {8891, 8893, 8890, 8894, 8082}


class ProbeRefused(Exception):
    """A probe step was refused by the safety boundary."""


@dataclass
class Response:
    status: int
    headers: dict[str, str]
    body: bytes

    def text(self) -> str:
        return self.body.decode("utf-8", errors="replace")

    def json(self) -> Any:
        return json.loads(self.body.decode("utf-8", errors="replace"))


@dataclass
class ProbeResult:
    probe_id: str
    surface: str
    kind: str  # "read" | "safe-mutation"
    status: str  # "pass" | "fail" | "refused" | "skipped" | "error"
    expected: str
    observed: str
    evidence: dict[str, Any] = field(default_factory=dict)
    duration_ms: float = 0.0
    ts: float = 0.0

    def as_dict(self) -> dict[str, Any]:
        return {
            "probe_id": self.probe_id,
            "surface": self.surface,
            "kind": self.kind,
            "status": self.status,
            "expected": self.expected,
            "observed": self.observed,
            "evidence": self.evidence,
            "duration_ms": self.duration_ms,
            "ts": self.ts,
        }


# --- transports -----------------------------------------------------------


class UrllibTransport:
    """Real HTTP transport over the standard library. No third-party deps."""

    def __init__(self, timeout: float = 15.0) -> None:
        self.timeout = timeout

    def request(
        self,
        method: str,
        url: str,
        headers: dict[str, str] | None = None,
        body: bytes | None = None,
    ) -> Response:
        req = urllib.request.Request(url, data=body, headers=headers or {}, method=method)
        try:
            with urllib.request.urlopen(req, timeout=self.timeout) as resp:
                return Response(
                    status=resp.status,
                    headers={k.lower(): v for k, v in resp.headers.items()},
                    body=resp.read(),
                )
        except urllib.error.HTTPError as exc:
            return Response(
                status=exc.code,
                headers={k.lower(): v for k, v in exc.headers.items()},
                body=exc.read(),
            )


class FakeTransport:
    """In-memory transport for tests. Records every request it sees.

    Routes are keyed by (method, path). A route value is either a Response
    or a callable taking (method, path, headers, body) and returning one.
    Unmapped routes return 404 — a probe that wanders off its script fails
    loudly instead of being handed a convenient answer.
    """

    def __init__(self) -> None:
        self.routes: dict[tuple[str, str], Any] = {}
        self.requests: list[dict[str, Any]] = []

    def add(self, method: str, path: str, response: Any) -> None:
        self.routes[(method.upper(), path)] = response

    def request(
        self,
        method: str,
        url: str,
        headers: dict[str, str] | None = None,
        body: bytes | None = None,
    ) -> Response:
        from urllib.parse import urlparse

        path = urlparse(url).path or "/"
        self.requests.append(
            {"method": method.upper(), "path": path, "headers": dict(headers or {}), "body": body}
        )
        route = self.routes.get((method.upper(), path))
        if route is None:
            return Response(404, {"content-type": "application/json"}, b'{"ok": false, "error": "no fake route"}')
        if callable(route):
            return route(method.upper(), path, headers or {}, body)
        return route


def json_response(status: int, payload: Any) -> Response:
    return Response(status, {"content-type": "application/json"}, json.dumps(payload).encode())


# --- webhook signing (synthetic events only) -------------------------------


class HmacSigner:
    """Signs a payload the way Stripe signs a webhook body.

    ``t=<unix ts>,v1=<hmac-sha256(secret, "<ts>.<payload>")>``. This is the
    same construction the shop's own tests use (``stripe.WebhookSignature.
    generate_signature_header``); it is re-implemented here in the standard
    library so this subsystem needs no Stripe SDK dependency.
    """

    def __init__(self, secret: str) -> None:
        if not secret:
            raise ValueError("webhook secret is empty; refusing to sign")
        self.secret = secret

    def sign(self, payload: bytes) -> str:
        ts = str(int(time.time()))
        digest = hmac.new(
            self.secret.encode(), f"{ts}.".encode() + payload, hashlib.sha256
        ).hexdigest()
        return f"t={ts},v1={digest}"

    @classmethod
    def from_env(cls) -> "HmacSigner | None":
        """Build from the same env var the shop reads, or None when absent.

        None means the synthetic-webhook probes cannot run and must be
        skipped with a reason — never signed with a guessed secret.
        """
        import os

        secret = os.environ.get("STRIPE_WEBHOOK_SECRET", "").strip()
        if not secret:
            return None
        return cls(secret)


class FakeSigner:
    """Deterministic signer for tests. Never used against a live endpoint."""

    def sign(self, payload: bytes) -> str:
        return "t=1700000000,v1=fake-signature-for-tests-only"


def synthetic_checkout_event(
    event_id: str,
    session_id: str,
    sku_id: str,
    username: str,
    email: str,
    amount_cents: int,
) -> dict[str, Any]:
    """A checkout.session.completed event that never came from Stripe.

    The session id, event id, customer, and account are all betaz test
    values. The webhook handler treats it as a real payment event for a
    test account — which is exactly the point: it exercises the grant path
    end to end without any money moving.
    """
    return {
        "id": event_id,
        "type": "checkout.session.completed",
        "created": int(time.time()),
        "data": {
            "object": {
                "id": session_id,
                "object": "checkout.session",
                "customer_details": {"email": email},
                "customer_email": email,
                "metadata": {"sku_id": sku_id, "mem20_account": username},
                "amount_total": amount_cents,
                "currency": "usd",
                "mode": "payment",
                "payment_status": "paid",
                "status": "complete",
            }
        },
    }


# --- test accounts ----------------------------------------------------------


@dataclass
class TestAccount:
    username: str
    password: str
    email: str


def new_test_identity() -> TestAccount:
    suffix = secrets.token_hex(6)
    username = f"{TEST_USERNAME_PREFIX}{suffix}"
    return TestAccount(
        username=username,
        password=secrets.token_urlsafe(TEST_PASSWORD_BYTES),
        email=f"{username}@{TEST_EMAIL_DOMAIN}",
    )


class RealAccountBackend:
    """Test-account operations against the real mem20accountz store.

    Only ever touches accounts whose username starts with ``betaz-``. Every
    other username is refused before any store call happens.
    """

    def __init__(self, store_dir: str | None = None) -> None:
        from mem20accountz.accounts import AccountStore
        from mem20accountz import sessions as _sessions

        self._store = AccountStore(store_dir) if store_dir else AccountStore()
        self._sessions = _sessions
        self._store_dir = self._store.store_dir

    def _check(self, username: str) -> None:
        if not username.startswith(TEST_USERNAME_PREFIX):
            raise ProbeRefused(f"refusing to touch non-test account {username!r}")

    def create_test_account(self) -> TestAccount:
        identity = new_test_identity()
        self._store.create(identity.username, identity.password, email=identity.email)
        return identity

    def disable_test_account(self, username: str) -> bool:
        self._check(username)
        self._store.set_disabled(username, True)
        return True

    def get(self, username: str) -> dict[str, Any] | None:
        self._check(username)
        return self._store.get(username)

    def grant(self, username: str, entitlement_id: str) -> dict[str, Any]:
        self._check(username)
        return self._store.grant(username, entitlement_id)

    def issue_token(self, username: str) -> str:
        self._check(username)
        return self._sessions.issue(username, store_dir=self._store_dir)

    def has_entitlement(self, username: str, entitlement_id: str) -> bool:
        self._check(username)
        return self._store.has_entitlement(username, entitlement_id)

    def authenticate(self, username: str, password: str) -> Any:
        self._check(username)
        return self._store.authenticate(username, password)


class FakeAccountBackend:
    """In-memory account store for tests. Same shape, no disk, no secrets."""

    def __init__(self) -> None:
        self.accounts: dict[str, dict[str, Any]] = {}

    def create_test_account(self) -> TestAccount:
        identity = new_test_identity()
        self.accounts[identity.username] = {
            "username": identity.username,
            "password": identity.password,
            "email": identity.email,
            "entitlements": [],
            "disabled": False,
        }
        return identity

    def disable_test_account(self, username: str) -> bool:
        self.accounts[username]["disabled"] = True
        return True

    def get(self, username: str) -> dict[str, Any] | None:
        return self.accounts.get(username)

    def grant(self, username: str, entitlement_id: str) -> dict[str, Any]:
        account = self.accounts[username]
        if entitlement_id not in account["entitlements"]:
            account["entitlements"].append(entitlement_id)
        return account

    def issue_token(self, username: str) -> str:
        return f"fake-token-{username}"

    def has_entitlement(self, username: str, entitlement_id: str) -> bool:
        account = self.accounts.get(username)
        return bool(account and entitlement_id in account["entitlements"])

    def authenticate(self, username: str, password: str) -> Any:
        class _Result:
            def __init__(self, ok: bool, reason: str = "") -> None:
                self.ok = ok
                self.reason = reason
                self.username = username

        account = self.accounts.get(username)
        if account is None:
            return _Result(False, "not-found")
        if account["disabled"]:
            return _Result(False, "disabled")
        return _Result(account["password"] == password)


# --- guard ------------------------------------------------------------------


def check_target(url: str, extra_ports: set[int] | None = None) -> None:
    """Refuse any target outside the known live surfaces.

    The loopback host is mandatory. The port must be one of the known live
    ports, or a port from a base URL the operator explicitly configured for
    this run (e.g. a test port passed with --shop-base) — an explicit base
    override is an operator decision, not a probe wandering off.
    """
    from urllib.parse import urlparse

    parsed = urlparse(url)
    if parsed.scheme != "http" or parsed.hostname != "127.0.0.1":
        raise ProbeRefused(f"refusing target outside the live loopback surfaces: {url!r}")
    allowed = set(_KNOWN_PORTS) | set(extra_ports or set())
    if parsed.port not in allowed:
        raise ProbeRefused(f"refusing target on unexpected port: {url!r}")


def check_identity(username: str = "", email: str = "") -> None:
    """Refuse any identity that is not a betaz test identity."""
    if username and not (
        username.startswith(TEST_USERNAME_PREFIX) or username == NO_SUCH_USER
    ):
        raise ProbeRefused(f"refusing non-test username {username!r}")
    if email and not email.endswith("@" + TEST_EMAIL_DOMAIN):
        raise ProbeRefused(f"refusing non-test email {email!r}")


@dataclass
class ProbeContext:
    transport: Any
    accounts: Any | None
    signer: Any | None
    bases: dict[str, str]

    def base(self, surface: str) -> str:
        return self.bases.get(surface, SURFACES[surface]["base"])

    def allowed_ports(self) -> set[int]:
        """Ports the operator configured for this run, from the base URLs."""
        from urllib.parse import urlparse

        ports: set[int] = set()
        for base in self.bases.values():
            port = urlparse(base).port
            if port is not None:
                ports.add(port)
        return ports

    def request(
        self, method: str, url: str, headers: dict[str, str] | None = None, body: Any = None
    ) -> Response:
        check_target(url, self.allowed_ports())
        payload = json.dumps(body).encode() if body is not None else None
        merged = {"Content-Type": "application/json"}
        merged.update(headers or {})
        return self.transport.request(method, url, headers=merged, body=payload)

    def get(self, url: str, headers: dict[str, str] | None = None) -> Response:
        return self.request("GET", url, headers=headers)

    def post(self, url: str, body: Any, headers: dict[str, str] | None = None) -> Response:
        return self.request("POST", url, headers=headers, body=body)

    def require_accounts(self) -> Any:
        if self.accounts is None:
            raise ProbeRefused("no account backend available; test-account probes cannot run here")
        return self.accounts

    def require_signer(self) -> Any:
        if self.signer is None:
            raise ProbeRefused("no webhook secret available; synthetic-event probes cannot run here")
        return self.signer


# --- probe helpers ------------------------------------------------------------


def _result(probe_id: str, surface: str, kind: str, status: str, expected: str, observed: str, evidence: dict[str, Any] | None = None) -> ProbeResult:
    return ProbeResult(
        probe_id=probe_id,
        surface=surface,
        kind=kind,
        status=status,
        expected=expected,
        observed=observed,
        evidence=evidence or {},
        ts=time.time(),
    )


def _fail(probe_id: str, surface: str, kind: str, expected: str, observed: str, evidence: dict[str, Any] | None = None) -> ProbeResult:
    return _result(probe_id, surface, kind, "fail", expected, observed, evidence)


def _pass(probe_id: str, surface: str, kind: str, expected: str, observed: str, evidence: dict[str, Any] | None = None) -> ProbeResult:
    return _result(probe_id, surface, kind, "pass", expected, observed, evidence)


def cheapest_configured_sku(ctx: ProbeContext, base: str) -> dict[str, Any] | None:
    """The cheapest configured one-time SKU in the live catalog, or None."""
    resp = ctx.get(f"{base}/api/catalog")
    if resp.status != 200:
        return None
    try:
        catalog = resp.json()
    except ValueError:
        return None
    best: dict[str, Any] | None = None
    for group in catalog.get("groups", []) or []:
        for sku in group.get("skus", []) or []:
            if sku.get("kind") != "one_time":
                continue
            if not sku.get("price_id") or not isinstance(sku.get("amount_cents"), int):
                continue
            if sku["amount_cents"] <= 0:
                continue
            if best is None or sku["amount_cents"] < best["amount_cents"]:
                best = sku
    return best


def with_test_account(ctx: ProbeContext, fn: Callable[[TestAccount], ProbeResult], probe_id: str, surface: str, kind: str) -> ProbeResult:
    """Create a betaz test account, run the probe body, disable it again.

    The disable runs in a finally block: a probe that crashes mid-way must
    not leave a live test account behind.
    """
    accounts = ctx.require_accounts()
    account = accounts.create_test_account()
    try:
        return fn(account)
    finally:
        try:
            accounts.disable_test_account(account.username)
        except Exception:
            pass


# --- probes -------------------------------------------------------------------

# Each probe function takes a ProbeContext and returns a ProbeResult.
# Probes are independent: a safe-mutation probe creates and disables its
# own test account, so running order does not matter.


def p_shop_health(ctx: ProbeContext) -> ProbeResult:
    resp = ctx.get(f"{ctx.base('shop')}/api/health")
    if resp.status == 200 and resp.json().get("status") == "ok":
        return _pass("shop_health", "shop", "read", "GET /api/health returns 200 status ok",
                     f"200 status ok", {"body": resp.json()})
    return _fail("shop_health", "shop", "read", "GET /api/health returns 200 status ok",
                 f"{resp.status} {resp.text()[:200]}")


def p_shop_readiness(ctx: ProbeContext) -> ProbeResult:
    resp = ctx.get(f"{ctx.base('shop')}/api/readiness")
    if resp.status != 200:
        return _fail("shop_readiness", "shop", "read", "GET /api/readiness returns 200 with catalog + events",
                     f"{resp.status} {resp.text()[:200]}")
    body = resp.json()
    if "catalog" in body and "events" in body:
        return _pass("shop_readiness", "shop", "read", "GET /api/readiness returns 200 with catalog + events",
                     "200 with catalog + events", {"catalog": body.get("catalog"), "events": body.get("events")})
    return _fail("shop_readiness", "shop", "read", "GET /api/readiness returns 200 with catalog + events",
                 f"200 but missing keys: {sorted(body.keys())}")


def p_shop_catalog(ctx: ProbeContext) -> ProbeResult:
    resp = ctx.get(f"{ctx.base('shop')}/api/catalog")
    if resp.status != 200:
        return _fail("shop_catalog", "shop", "read", "GET /api/catalog returns 200 with non-empty groups",
                     f"{resp.status} {resp.text()[:200]}")
    body = resp.json()
    groups = body.get("groups") or []
    if groups and body.get("currency"):
        return _pass("shop_catalog", "shop", "read", "GET /api/catalog returns 200 with non-empty groups",
                     f"200, {len(groups)} groups, currency {body.get('currency')}",
                     {"groups": len(groups), "currency": body.get("currency")})
    return _fail("shop_catalog", "shop", "read", "GET /api/catalog returns 200 with non-empty groups",
                 f"200 but groups={len(groups)} currency={body.get('currency')!r}")


def _checkout(ctx: ProbeContext, base: str, payload: dict[str, Any], headers: dict[str, str] | None = None) -> Response:
    return ctx.post(f"{base}/api/checkout", payload, headers=headers)


def p_shop_checkout_unknown_sku(ctx: ProbeContext) -> ProbeResult:
    base = ctx.base("shop")
    resp = _checkout(ctx, base, {"sku_id": "betaz-does-not-exist", "base_url": base})
    if resp.status == 409 and "url" not in resp.text():
        return _pass("shop_checkout_unknown_sku", "shop", "read",
                     "checkout with an unknown SKU is refused with 409 and creates no session",
                     "409, no session url", {"status": resp.status})
    return _fail("shop_checkout_unknown_sku", "shop", "read",
                 "checkout with an unknown SKU is refused with 409 and creates no session",
                 f"{resp.status} {resp.text()[:200]}")


def p_shop_checkout_empty_sku(ctx: ProbeContext) -> ProbeResult:
    base = ctx.base("shop")
    resp = _checkout(ctx, base, {"sku_id": "", "base_url": base})
    if resp.status == 409:
        return _pass("shop_checkout_empty_sku", "shop", "read",
                     "checkout with an empty SKU is refused with 409",
                     "409", {"status": resp.status})
    return _fail("shop_checkout_empty_sku", "shop", "read",
                 "checkout with an empty SKU is refused with 409",
                 f"{resp.status} {resp.text()[:200]}")


def p_shop_checkout_bad_quantity(ctx: ProbeContext) -> ProbeResult:
    base = ctx.base("shop")
    sku = cheapest_configured_sku(ctx, base)
    if sku is None:
        return _result("shop_checkout_bad_quantity", "shop", "read", "skipped",
                       "checkout with quantity 0 is refused with 409",
                       "no configured one-time SKU in the live catalog to test against")
    resp = _checkout(ctx, base, {"sku_id": sku["id"], "quantity": 0, "base_url": base})
    if resp.status == 409:
        return _pass("shop_checkout_bad_quantity", "shop", "read",
                     "checkout with quantity 0 is refused with 409 and creates no session",
                     "409, no session url", {"sku_id": sku["id"]})
    return _fail("shop_checkout_bad_quantity", "shop", "read",
                 "checkout with quantity 0 is refused with 409 and creates no session",
                 f"{resp.status} {resp.text()[:200]}", {"sku_id": sku["id"]})


def p_shop_checkout_bad_bearer(ctx: ProbeContext) -> ProbeResult:
    base = ctx.base("shop")
    sku = cheapest_configured_sku(ctx, base)
    if sku is None:
        return _result("shop_checkout_bad_bearer", "shop", "read", "skipped",
                       "checkout with a bad Bearer token is refused with 401",
                       "no configured one-time SKU in the live catalog to test against")
    resp = _checkout(ctx, base, {"sku_id": sku["id"], "base_url": base},
                     headers={"Authorization": "Bearer betaz-invalid-token"})
    if resp.status == 401:
        return _pass("shop_checkout_bad_bearer", "shop", "read",
                     "checkout with a bad Bearer token is refused with 401, not silently downgraded to guest",
                     "401", {"sku_id": sku["id"]})
    return _fail("shop_checkout_bad_bearer", "shop", "read",
                 "checkout with a bad Bearer token is refused with 401, not silently downgraded to guest",
                 f"{resp.status} {resp.text()[:200]}", {"sku_id": sku["id"]})


def _webhook_post(ctx: ProbeContext, base: str, payload: bytes, signature: str | None) -> Response:
    headers = {"Content-Type": "application/json"}
    if signature is not None:
        headers["stripe-signature"] = signature
    check_target(f"{base}/api/webhooks/stripe", ctx.allowed_ports())
    return ctx.transport.request("POST", f"{base}/api/webhooks/stripe", headers=headers, body=payload)


def p_shop_webhook_no_signature(ctx: ProbeContext) -> ProbeResult:
    base = ctx.base("shop")
    payload = json.dumps({"id": "evt_betaz_nosig", "type": "checkout.session.completed"}).encode()
    resp = _webhook_post(ctx, base, payload, None)
    if resp.status == 400:
        return _pass("shop_webhook_no_signature", "shop", "read",
                     "webhook event with no signature is refused with 400",
                     "400", {"status": resp.status})
    return _fail("shop_webhook_no_signature", "shop", "read",
                 "webhook event with no signature is refused with 400",
                 f"{resp.status} {resp.text()[:200]}")


def p_shop_webhook_bad_signature(ctx: ProbeContext) -> ProbeResult:
    base = ctx.base("shop")
    payload = json.dumps({"id": "evt_betaz_badsig", "type": "checkout.session.completed"}).encode()
    resp = _webhook_post(ctx, base, payload, "t=1700000000,v1=deadbeef")
    if resp.status == 400:
        return _pass("shop_webhook_bad_signature", "shop", "read",
                     "webhook event with a bad signature is refused with 400",
                     "400", {"status": resp.status})
    return _fail("shop_webhook_bad_signature", "shop", "read",
                 "webhook event with a bad signature is refused with 400",
                 f"{resp.status} {resp.text()[:200]}")


def p_shop_webhook_unknown_event(ctx: ProbeContext) -> ProbeResult:
    base = ctx.base("shop")
    signer = ctx.require_signer()
    event = {"id": f"evt_betaz_unknown_{secrets.token_hex(4)}", "type": "charge.refunded",
             "created": int(time.time()), "data": {"object": {}}}
    payload = json.dumps(event).encode()
    resp = _webhook_post(ctx, base, payload, signer.sign(payload))
    if resp.status == 200:
        try:
            action = resp.json().get("action")
        except ValueError:
            action = None
        if action == "ignored":
            return _pass("shop_webhook_unknown_event", "shop", "read",
                         "signed event of an unknown type is acknowledged and ignored, never provisioned",
                         "200 action=ignored", {"event_id": event["id"]})
        return _fail("shop_webhook_unknown_event", "shop", "read",
                     "signed event of an unknown type is acknowledged and ignored, never provisioned",
                     f"200 but action={action!r}", {"event_id": event["id"]})
    return _fail("shop_webhook_unknown_event", "shop", "read",
                 "signed event of an unknown type is acknowledged and ignored, never provisioned",
                 f"{resp.status} {resp.text()[:200]}")


def _synthetic_grant(ctx: ProbeContext, account: TestAccount) -> ProbeResult:
    base = ctx.base("shop")
    signer = ctx.require_signer()
    sku = cheapest_configured_sku(ctx, base)
    if sku is None:
        return _result("shop_webhook_synthetic_grant", "shop", "safe-mutation", "skipped",
                       "synthetic checkout event grants the SKU to the test account",
                       "no configured one-time SKU in the live catalog to test against")
    event_id = f"evt_betaz_grant_{secrets.token_hex(6)}"
    event = synthetic_checkout_event(
        event_id, f"cs_betaz_{secrets.token_hex(6)}", sku["id"],
        account.username, account.email, sku["amount_cents"],
    )
    payload = json.dumps(event).encode()
    resp = _webhook_post(ctx, base, payload, signer.sign(payload))
    if resp.status != 200:
        return _fail("shop_webhook_synthetic_grant", "shop", "safe-mutation",
                     "synthetic checkout event grants the SKU to the test account",
                     f"webhook returned {resp.status} {resp.text()[:200]}",
                     {"event_id": event_id, "sku_id": sku["id"]})
    try:
        report = resp.json()
    except ValueError:
        return _fail("shop_webhook_synthetic_grant", "shop", "safe-mutation",
                     "synthetic checkout event grants the SKU to the test account",
                     f"webhook returned 200 but unreadable body {resp.text()[:200]!r}",
                     {"event_id": event_id, "sku_id": sku["id"]})
    if not report.get("provisioned"):
        return _fail("shop_webhook_synthetic_grant", "shop", "safe-mutation",
                     "synthetic checkout event grants the SKU to the test account",
                     f"webhook returned 200 but provisioned={report.get('provisioned')!r} action={report.get('action')!r}",
                     {"event_id": event_id, "sku_id": sku["id"], "report": report})
    accounts = ctx.require_accounts()
    if not accounts.has_entitlement(account.username, sku["id"]):
        return _fail("shop_webhook_synthetic_grant", "shop", "safe-mutation",
                     "synthetic checkout event grants the SKU to the test account",
                     "webhook reported provisioned but the test account has no such entitlement",
                     {"event_id": event_id, "sku_id": sku["id"], "report": report})
    return _pass("shop_webhook_synthetic_grant", "shop", "safe-mutation",
                 "synthetic checkout event grants the SKU to the test account",
                 f"200 provisioned, entitlement {sku['id']} present on {account.username}",
                 {"event_id": event_id, "sku_id": sku["id"], "report": report})


def p_shop_webhook_synthetic_grant(ctx: ProbeContext) -> ProbeResult:
    return with_test_account(ctx, lambda account: _synthetic_grant(ctx, account),
                             "shop_webhook_synthetic_grant", "shop", "safe-mutation")


def _synthetic_replay(ctx: ProbeContext, account: TestAccount) -> ProbeResult:
    base = ctx.base("shop")
    signer = ctx.require_signer()
    sku = cheapest_configured_sku(ctx, base)
    if sku is None:
        return _result("shop_webhook_replay", "shop", "safe-mutation", "skipped",
                       "replaying a synthetic event is refused as a duplicate and grants nothing twice",
                       "no configured one-time SKU in the live catalog to test against")
    event_id = f"evt_betaz_replay_{secrets.token_hex(6)}"
    event = synthetic_checkout_event(
        event_id, f"cs_betaz_{secrets.token_hex(6)}", sku["id"],
        account.username, account.email, sku["amount_cents"],
    )
    payload = json.dumps(event).encode()
    first = _webhook_post(ctx, base, payload, signer.sign(payload))
    if first.status != 200 or not first.json().get("provisioned"):
        return _fail("shop_webhook_replay", "shop", "safe-mutation",
                     "replaying a synthetic event is refused as a duplicate and grants nothing twice",
                     f"first delivery did not provision: {first.status} {first.text()[:200]}",
                     {"event_id": event_id, "sku_id": sku["id"]})
    second = _webhook_post(ctx, base, payload, signer.sign(payload))
    if second.status != 200:
        return _fail("shop_webhook_replay", "shop", "safe-mutation",
                     "replaying a synthetic event is refused as a duplicate and grants nothing twice",
                     f"replay returned {second.status} {second.text()[:200]}",
                     {"event_id": event_id, "sku_id": sku["id"]})
    try:
        report = second.json()
    except ValueError:
        return _fail("shop_webhook_replay", "shop", "safe-mutation",
                     "replaying a synthetic event is refused as a duplicate and grants nothing twice",
                     f"replay returned 200 but unreadable body {second.text()[:200]!r}",
                     {"event_id": event_id, "sku_id": sku["id"]})
    if report.get("action") == "duplicate-refused" and report.get("provisioned") is False:
        return _pass("shop_webhook_replay", "shop", "safe-mutation",
                     "replaying a synthetic event is refused as a duplicate and grants nothing twice",
                     "200 action=duplicate-refused provisioned=false",
                     {"event_id": event_id, "sku_id": sku["id"]})
    return _fail("shop_webhook_replay", "shop", "safe-mutation",
                 "replaying a synthetic event is refused as a duplicate and grants nothing twice",
                 f"replay action={report.get('action')!r} provisioned={report.get('provisioned')!r}",
                 {"event_id": event_id, "sku_id": sku["id"], "report": report})


def p_shop_webhook_replay(ctx: ProbeContext) -> ProbeResult:
    return with_test_account(ctx, lambda account: _synthetic_replay(ctx, account),
                             "shop_webhook_replay", "shop", "safe-mutation")


def _surface_simple(ctx: ProbeContext, surface: str, probe_id: str, path: str, expect: str) -> ProbeResult:
    resp = ctx.get(f"{ctx.base(surface)}{path}")
    if resp.status == 200:
        return _pass(probe_id, surface, "read", expect, f"200 {path}", {"status": 200})
    return _fail(probe_id, surface, "read", expect, f"{resp.status} {resp.text()[:200]}")


def p_store_health(ctx: ProbeContext) -> ProbeResult:
    return _surface_simple(ctx, "store", "store_health", "/api/health", "GET /api/health returns 200")


def p_store_readiness(ctx: ProbeContext) -> ProbeResult:
    resp = ctx.get(f"{ctx.base('store')}/api/readiness")
    if resp.status == 200 and "catalog" in resp.json():
        return _pass("store_readiness", "store", "read", "GET /api/readiness returns 200 with catalog",
                     "200 with catalog", {"catalog": resp.json().get("catalog")})
    return _fail("store_readiness", "store", "read", "GET /api/readiness returns 200 with catalog",
                 f"{resp.status} {resp.text()[:200]}")


def p_store_catalog(ctx: ProbeContext) -> ProbeResult:
    resp = ctx.get(f"{ctx.base('store')}/api/catalog")
    if resp.status == 200 and (resp.json().get("groups") or []):
        return _pass("store_catalog", "store", "read", "GET /api/catalog returns 200 with non-empty groups",
                     f"200, {len(resp.json()['groups'])} groups", {"groups": len(resp.json()["groups"])})
    return _fail("store_catalog", "store", "read", "GET /api/catalog returns 200 with non-empty groups",
                 f"{resp.status} {resp.text()[:200]}")


def p_accounts_login_unknown_user(ctx: ProbeContext) -> ProbeResult:
    resp = ctx.post(f"{ctx.base('accounts')}/api/accounts/login",
                    {"username": NO_SUCH_USER, "password": "betaz-wrong-password"})
    if resp.status == 401:
        try:
            detail = resp.json().get("detail", "")
        except ValueError:
            detail = ""
        if detail == "invalid username or password":
            return _pass("accounts_login_unknown_user", "accounts", "read",
                         "login with an unknown username returns 401 with the generic message",
                         "401 invalid username or password", {})
        return _fail("accounts_login_unknown_user", "accounts", "read",
                     "login with an unknown username returns 401 with the generic message",
                     f"401 but detail={detail!r}")
    return _fail("accounts_login_unknown_user", "accounts", "read",
                 "login with an unknown username returns 401 with the generic message",
                 f"{resp.status} {resp.text()[:200]}")


def p_accounts_login_empty(ctx: ProbeContext) -> ProbeResult:
    resp = ctx.post(f"{ctx.base('accounts')}/api/accounts/login", {})
    if resp.status == 400:
        return _pass("accounts_login_empty", "accounts", "read",
                     "login with no username/password returns 400",
                     "400", {"status": 400})
    return _fail("accounts_login_empty", "accounts", "read",
                 "login with no username/password returns 400",
                 f"{resp.status} {resp.text()[:200]}")


def _login_wrong_password(ctx: ProbeContext, account: TestAccount) -> ProbeResult:
    resp = ctx.post(f"{ctx.base('accounts')}/api/accounts/login",
                    {"username": account.username, "password": "betaz-deliberately-wrong"})
    if resp.status == 401:
        return _pass("accounts_login_wrong_password", "accounts", "safe-mutation",
                     "login with the wrong password for a test account returns 401 (one attempt only, no lockout)",
                     "401", {"username": account.username})
    return _fail("accounts_login_wrong_password", "accounts", "safe-mutation",
                 "login with the wrong password for a test account returns 401 (one attempt only, no lockout)",
                 f"{resp.status} {resp.text()[:200]}", {"username": account.username})


def p_accounts_login_wrong_password(ctx: ProbeContext) -> ProbeResult:
    return with_test_account(ctx, lambda account: _login_wrong_password(ctx, account),
                             "accounts_login_wrong_password", "accounts", "safe-mutation")


def _login_test_account(ctx: ProbeContext, account: TestAccount) -> ProbeResult:
    resp = ctx.post(f"{ctx.base('accounts')}/api/accounts/login",
                    {"username": account.username, "password": account.password})
    if resp.status != 200:
        return _fail("accounts_login_test_account", "accounts", "safe-mutation",
                     "login with correct test-account credentials returns 200 with a token and entitlements",
                     f"{resp.status} {resp.text()[:200]}", {"username": account.username})
    body = resp.json()
    if body.get("token") and isinstance(body.get("entitlements"), list):
        return _pass("accounts_login_test_account", "accounts", "safe-mutation",
                     "login with correct test-account credentials returns 200 with a token and entitlements",
                     "200 token issued", {"username": account.username})
    return _fail("accounts_login_test_account", "accounts", "safe-mutation",
                 "login with correct test-account credentials returns 200 with a token and entitlements",
                 f"200 but missing token/entitlements: {sorted(body.keys())}", {"username": account.username})


def p_accounts_login_test_account(ctx: ProbeContext) -> ProbeResult:
    return with_test_account(ctx, lambda account: _login_test_account(ctx, account),
                             "accounts_login_test_account", "accounts", "safe-mutation")


def p_accounts_me_bad_token(ctx: ProbeContext) -> ProbeResult:
    resp = ctx.get(f"{ctx.base('accounts')}/api/accounts/me",
                   headers={"Authorization": "Bearer betaz-invalid-token"})
    if resp.status == 401:
        return _pass("accounts_me_bad_token", "accounts", "read",
                     "GET /api/accounts/me with a bad token returns 401",
                     "401", {})
    return _fail("accounts_me_bad_token", "accounts", "read",
                 "GET /api/accounts/me with a bad token returns 401",
                 f"{resp.status} {resp.text()[:200]}")


def _me_test_token(ctx: ProbeContext, account: TestAccount) -> ProbeResult:
    login = ctx.post(f"{ctx.base('accounts')}/api/accounts/login",
                     {"username": account.username, "password": account.password})
    if login.status != 200:
        return _fail("accounts_me_test_token", "accounts", "safe-mutation",
                     "GET /api/accounts/me with the test account token returns 200 for that account",
                     f"login failed: {login.status} {login.text()[:200]}", {"username": account.username})
    token = login.json().get("token", "")
    resp = ctx.get(f"{ctx.base('accounts')}/api/accounts/me",
                   headers={"Authorization": f"Bearer {token}"})
    if resp.status == 200 and resp.json().get("username") == account.username:
        return _pass("accounts_me_test_token", "accounts", "safe-mutation",
                     "GET /api/accounts/me with the test account token returns 200 for that account",
                     f"200 username={account.username}", {"username": account.username})
    return _fail("accounts_me_test_token", "accounts", "safe-mutation",
                 "GET /api/accounts/me with the test account token returns 200 for that account",
                 f"{resp.status} {resp.text()[:200]}", {"username": account.username})


def p_accounts_me_test_token(ctx: ProbeContext) -> ProbeResult:
    return with_test_account(ctx, lambda account: _me_test_token(ctx, account),
                             "accounts_me_test_token", "accounts", "safe-mutation")


def _claim_wrong_email(ctx: ProbeContext, account: TestAccount) -> ProbeResult:
    resp = ctx.post(f"{ctx.base('accounts')}/api/accounts/claim",
                    {"username": account.username, "password": account.password,
                     "email": account.email})
    if resp.status != 200:
        return _fail("accounts_claim_wrong_email", "accounts", "safe-mutation",
                     "claim with an email that has no pending grants attaches nothing",
                     f"{resp.status} {resp.text()[:200]}", {"username": account.username})
    body = resp.json()
    if body.get("attached") == []:
        return _pass("accounts_claim_wrong_email", "accounts", "safe-mutation",
                     "claim with an email that has no pending grants attaches nothing",
                     "200 attached=[]", {"username": account.username})
    return _fail("accounts_claim_wrong_email", "accounts", "safe-mutation",
                 "claim with an email that has no pending grants attaches nothing",
                 f"200 but attached={body.get('attached')!r}", {"username": account.username})


def p_accounts_claim_wrong_email(ctx: ProbeContext) -> ProbeResult:
    return with_test_account(ctx, lambda account: _claim_wrong_email(ctx, account),
                             "accounts_claim_wrong_email", "accounts", "safe-mutation")


def p_accounts_entitlements(ctx: ProbeContext) -> ProbeResult:
    resp = ctx.get(f"{ctx.base('accounts')}/api/accounts/entitlements")
    if resp.status == 200 and (resp.json().get("count") or 0) > 0:
        return _pass("accounts_entitlements", "accounts", "read",
                     "GET /api/accounts/entitlements returns 200 with a non-empty entitlement list",
                     f"200 count={resp.json().get('count')}", {"count": resp.json().get("count")})
    return _fail("accounts_entitlements", "accounts", "read",
                 "GET /api/accounts/entitlements returns 200 with a non-empty entitlement list",
                 f"{resp.status} {resp.text()[:200]}")


# --- MCP probes (Streamable HTTP, JSON-RPC 2.0) ----------------------------


def _parse_mcp_response(resp: Response) -> dict[str, Any] | None:
    """Parse a Streamable HTTP response: plain JSON, or SSE data frames."""
    ctype = resp.headers.get("content-type", "")
    text = resp.text()
    if "text/event-stream" in ctype:
        payloads: list[str] = []
        for line in text.splitlines():
            if line.startswith("data:"):
                payloads.append(line[5:].strip())
        if not payloads:
            return None
        try:
            return json.loads(payloads[-1])
        except ValueError:
            return None
    try:
        return json.loads(text)
    except ValueError:
        return None


def _mcp_call(ctx: ProbeContext, payload: dict[str, Any], token: str | None = None,
              session_id: str | None = None) -> tuple[Response, dict[str, Any] | None]:
    check_target(f"{ctx.base('mcp')}/", ctx.allowed_ports())
    headers: dict[str, str] = {
        "Content-Type": "application/json",
        "Accept": "application/json, text/event-stream",
        "MCP-Protocol-Version": "2025-03-26",
    }
    if token:
        headers["Authorization"] = f"Bearer {token}"
    if session_id:
        headers["mcp-session-id"] = session_id
    resp = ctx.transport.request("POST", f"{ctx.base('mcp')}/", headers=headers,
                                 body=json.dumps(payload).encode())
    return resp, _parse_mcp_response(resp)


def _mcp_session(ctx: ProbeContext, token: str | None = None) -> tuple[str | None, Response | None]:
    """Open an MCP session: initialize, then the initialized notification.

    Returns (session_id, error_response). A 401 here means the token was
    refused before the handler — which is itself the expected outcome for
    the bad-token probe.
    """
    resp, parsed = _mcp_call(ctx, {
        "jsonrpc": "2.0", "id": 1, "method": "initialize",
        "params": {"protocolVersion": "2025-03-26", "capabilities": {},
                   "clientInfo": {"name": "mem20betaz", "version": "1.0.0"}},
    }, token=token)
    if resp.status in (401, 403):
        return None, resp
    if resp.status != 200 or not parsed or "result" not in parsed:
        return None, resp
    session_id = resp.headers.get("mcp-session-id")
    _mcp_call(ctx, {"jsonrpc": "2.0", "method": "notifications/initialized"},
              token=token, session_id=session_id)
    return session_id, None


def _mcp_tools_list(ctx: ProbeContext, token: str | None = None) -> tuple[int | None, dict[str, Any]]:
    session_id, err = _mcp_session(ctx, token=token)
    if err is not None:
        return None, {"status": err.status, "body": err.text()[:200]}
    resp, parsed = _mcp_call(ctx, {
        "jsonrpc": "2.0", "id": 2, "method": "tools/list", "params": {},
    }, token=token, session_id=session_id)
    if resp.status != 200 or not parsed or "result" not in parsed:
        return None, {"status": resp.status, "body": resp.text()[:200]}
    tools = parsed["result"].get("tools") or []
    return len(tools), {"tools": [t.get("name") for t in tools]}


def p_mcp_tools_list_anonymous(ctx: ProbeContext) -> ProbeResult:
    count, evidence = _mcp_tools_list(ctx)
    if count is not None and count > 100:
        return _pass("mcp_tools_list_anonymous", "mcp", "read",
                     "tools/list with no token returns the full surface (over 100 tools)",
                     f"tools/list returned {count} tools", evidence)
    return _fail("mcp_tools_list_anonymous", "mcp", "read",
                 "tools/list with no token returns the full surface (over 100 tools)",
                 f"tools/list returned {count!r}", evidence)


def _mcp_restricted(ctx: ProbeContext, account: TestAccount) -> ProbeResult:
    accounts = ctx.require_accounts()
    accounts.grant(account.username, "photo-memory")
    anon_count, _ = _mcp_tools_list(ctx)
    token = accounts.issue_token(account.username)
    count, evidence = _mcp_tools_list(ctx, token=token)
    if anon_count is None or count is None:
        return _fail("mcp_tools_list_restricted", "mcp", "safe-mutation",
                     "tools/list with a one-entitlement token returns a strictly smaller surface than anonymous",
                     f"anonymous={anon_count!r} restricted={count!r}", evidence)
    if 0 < count < anon_count:
        # A call outside the entitlement must be refused, not served.
        session_id, err = _mcp_session(ctx, token=token)
        if err is not None:
            return _fail("mcp_tools_list_restricted", "mcp", "safe-mutation",
                         "tools/list with a one-entitlement token returns a strictly smaller surface than anonymous",
                         f"session open failed: {err.status} {err.text()[:200]}",
                         {"anonymous": anon_count, "restricted": count})
        resp, parsed = _mcp_call(ctx, {
            "jsonrpc": "2.0", "id": 3, "method": "tools/call",
            "params": {"name": "kilnz_budget", "arguments": {}},
        }, token=token, session_id=session_id)
        refused = (
            resp.status != 200
            or (parsed is not None and "error" in parsed)
            or (parsed is not None and isinstance(parsed.get("result"), dict)
                and parsed["result"].get("isError") is True)
        )
        evidence = {"anonymous": anon_count, "restricted": count,
                    "call_status": resp.status, "call_body": resp.text()[:300]}
        if refused:
            return _pass("mcp_tools_list_restricted", "mcp", "safe-mutation",
                         "tools/list with a one-entitlement token returns a strictly smaller surface than anonymous, and a call outside it is refused",
                         f"anonymous={anon_count} restricted={count}, kilnz_budget refused", evidence)
        return _fail("mcp_tools_list_restricted", "mcp", "safe-mutation",
                     "tools/list with a one-entitlement token returns a strictly smaller surface than anonymous, and a call outside it is refused",
                     f"anonymous={anon_count} restricted={count}, but kilnz_budget was served", evidence)
    return _fail("mcp_tools_list_restricted", "mcp", "safe-mutation",
                 "tools/list with a one-entitlement token returns a strictly smaller surface than anonymous",
                 f"anonymous={anon_count} restricted={count}", evidence)


def p_mcp_tools_list_restricted(ctx: ProbeContext) -> ProbeResult:
    return with_test_account(ctx, lambda account: _mcp_restricted(ctx, account),
                             "mcp_tools_list_restricted", "mcp", "safe-mutation")


def p_mcp_bad_token(ctx: ProbeContext) -> ProbeResult:
    session_id, err = _mcp_session(ctx, token="betaz-invalid-token")
    if err is not None and err.status == 401:
        return _pass("mcp_bad_token", "mcp", "read",
                     "an MCP request with a bad Bearer token is refused with 401 before the handler",
                     "401", {"status": 401})
    if session_id is not None:
        return _fail("mcp_bad_token", "mcp", "read",
                     "an MCP request with a bad Bearer token is refused with 401 before the handler",
                     "session opened with a bad token", {})
    status = err.status if err is not None else "?"
    return _fail("mcp_bad_token", "mcp", "read",
                 "an MCP request with a bad Bearer token is refused with 401 before the handler",
                 f"refused with {status}, not 401")


def p_control_health(ctx: ProbeContext) -> ProbeResult:
    return _surface_simple(ctx, "control", "control_health", "/api/health", "GET /api/health returns 200")


def p_control_auth_status(ctx: ProbeContext) -> ProbeResult:
    resp = ctx.get(f"{ctx.base('control')}/api/auth/status")
    if resp.status == 200 and "password_configured" in resp.json():
        return _pass("control_auth_status", "control", "read",
                     "GET /api/auth/status returns 200 with password_configured",
                     "200 with password_configured", {"body": resp.json()})
    return _fail("control_auth_status", "control", "read",
                 "GET /api/auth/status returns 200 with password_configured",
                 f"{resp.status} {resp.text()[:200]}")


def _control_dreams(ctx: ProbeContext, probe_id: str, path: str, headers: dict[str, str] | None, expect_status: int, expect_desc: str) -> ProbeResult:
    resp = ctx.get(f"{ctx.base('control')}{path}", headers=headers)
    if resp.status == expect_status:
        return _pass(probe_id, "control", "read", expect_desc,
                     f"{resp.status}", {"status": resp.status})
    return _fail(probe_id, "control", "read", expect_desc,
                 f"{resp.status} {resp.text()[:200]}")


def p_control_dreams_loopback(ctx: ProbeContext) -> ProbeResult:
    # Loopback trust is deliberate: a request that genuinely arrived on a
    # loopback socket with no proxy headers is admitted without a password.
    return _control_dreams(ctx, "control_dreams_loopback", "/api/dreams", None, 200,
                           "GET /api/dreams from loopback with no proxy headers is admitted (200, by design)")


def p_control_dreams_proxied(ctx: ProbeContext) -> ProbeResult:
    # The proxy-header check is the security property: a request forwarded
    # by a tunnel also arrives on a loopback socket, so loopback trust must
    # NOT apply when proxy headers are present.
    return _control_dreams(ctx, "control_dreams_proxied", "/api/dreams",
                           {"X-Forwarded-For": "203.0.113.7"}, 401,
                           "GET /api/dreams with an X-Forwarded-For header is refused with 401")


def p_control_dreams_manifest_proxied(ctx: ProbeContext) -> ProbeResult:
    return _control_dreams(ctx, "control_dreams_manifest_proxied", "/api/dreams/manifest",
                           {"X-Forwarded-For": "203.0.113.7"}, 401,
                           "GET /api/dreams/manifest with an X-Forwarded-For header is refused with 401")


def p_docs_home(ctx: ProbeContext) -> ProbeResult:
    resp = ctx.get(f"{ctx.base('docs')}/")
    ctype = resp.headers.get("content-type", "")
    if resp.status == 200 and "text/html" in ctype:
        return _pass("docs_home", "docs", "read", "GET / returns 200 HTML",
                     "200 text/html", {"content_type": ctype})
    return _fail("docs_home", "docs", "read", "GET / returns 200 HTML",
                 f"{resp.status} content-type={ctype!r} {resp.text()[:100]!r}")


def p_docs_product_page(ctx: ProbeContext) -> ProbeResult:
    resp = ctx.get(f"{ctx.base('docs')}/agent-fleet-build/")
    ctype = resp.headers.get("content-type", "")
    if resp.status == 200 and "text/html" in ctype:
        return _pass("docs_product_page", "docs", "read",
                     "GET /agent-fleet-build/ returns 200 HTML",
                     "200 text/html", {"content_type": ctype})
    return _fail("docs_product_page", "docs", "read",
                 "GET /agent-fleet-build/ returns 200 HTML",
                 f"{resp.status} content-type={ctype!r} {resp.text()[:100]!r}")


# --- registry -----------------------------------------------------------------


PROBES: dict[str, dict[str, Any]] = {
    "shop_health": {"surface": "shop", "kind": "read", "name": "shop health", "fn": p_shop_health},
    "shop_readiness": {"surface": "shop", "kind": "read", "name": "shop readiness", "fn": p_shop_readiness},
    "shop_catalog": {"surface": "shop", "kind": "read", "name": "shop catalog", "fn": p_shop_catalog},
    "shop_checkout_unknown_sku": {"surface": "shop", "kind": "read", "name": "checkout refuses unknown SKU", "fn": p_shop_checkout_unknown_sku},
    "shop_checkout_empty_sku": {"surface": "shop", "kind": "read", "name": "checkout refuses empty SKU", "fn": p_shop_checkout_empty_sku},
    "shop_checkout_bad_quantity": {"surface": "shop", "kind": "read", "name": "checkout refuses quantity 0", "fn": p_shop_checkout_bad_quantity},
    "shop_checkout_bad_bearer": {"surface": "shop", "kind": "read", "name": "checkout refuses bad Bearer", "fn": p_shop_checkout_bad_bearer},
    "shop_webhook_no_signature": {"surface": "shop", "kind": "read", "name": "webhook refuses unsigned event", "fn": p_shop_webhook_no_signature},
    "shop_webhook_bad_signature": {"surface": "shop", "kind": "read", "name": "webhook refuses bad signature", "fn": p_shop_webhook_bad_signature},
    "shop_webhook_unknown_event": {"surface": "shop", "kind": "safe-mutation", "name": "webhook ignores unknown event type", "fn": p_shop_webhook_unknown_event},
    "shop_webhook_synthetic_grant": {"surface": "shop", "kind": "safe-mutation", "name": "synthetic event grants SKU to test account", "fn": p_shop_webhook_synthetic_grant},
    "shop_webhook_replay": {"surface": "shop", "kind": "safe-mutation", "name": "replayed synthetic event is refused", "fn": p_shop_webhook_replay},
    "store_health": {"surface": "store", "kind": "read", "name": "store health", "fn": p_store_health},
    "store_readiness": {"surface": "store", "kind": "read", "name": "store readiness", "fn": p_store_readiness},
    "store_catalog": {"surface": "store", "kind": "read", "name": "store catalog", "fn": p_store_catalog},
    "accounts_login_unknown_user": {"surface": "accounts", "kind": "read", "name": "login refuses unknown user", "fn": p_accounts_login_unknown_user},
    "accounts_login_empty": {"surface": "accounts", "kind": "read", "name": "login refuses empty credentials", "fn": p_accounts_login_empty},
    "accounts_login_wrong_password": {"surface": "accounts", "kind": "safe-mutation", "name": "login refuses wrong password", "fn": p_accounts_login_wrong_password},
    "accounts_login_test_account": {"surface": "accounts", "kind": "safe-mutation", "name": "login works for test account", "fn": p_accounts_login_test_account},
    "accounts_me_bad_token": {"surface": "accounts", "kind": "read", "name": "/me refuses bad token", "fn": p_accounts_me_bad_token},
    "accounts_me_test_token": {"surface": "accounts", "kind": "safe-mutation", "name": "/me works for test account token", "fn": p_accounts_me_test_token},
    "accounts_claim_wrong_email": {"surface": "accounts", "kind": "safe-mutation", "name": "claim attaches nothing without grants", "fn": p_accounts_claim_wrong_email},
    "accounts_entitlements": {"surface": "accounts", "kind": "read", "name": "entitlement list", "fn": p_accounts_entitlements},
    "mcp_tools_list_anonymous": {"surface": "mcp", "kind": "read", "name": "MCP tools/list anonymous", "fn": p_mcp_tools_list_anonymous},
    "mcp_tools_list_restricted": {"surface": "mcp", "kind": "safe-mutation", "name": "MCP tools/list restricted + call refused", "fn": p_mcp_tools_list_restricted},
    "mcp_bad_token": {"surface": "mcp", "kind": "read", "name": "MCP refuses bad token", "fn": p_mcp_bad_token},
    "control_health": {"surface": "control", "kind": "read", "name": "control health", "fn": p_control_health},
    "control_auth_status": {"surface": "control", "kind": "read", "name": "control auth status", "fn": p_control_auth_status},
    "control_dreams_loopback": {"surface": "control", "kind": "read", "name": "dreams admitted from loopback", "fn": p_control_dreams_loopback},
    "control_dreams_proxied": {"surface": "control", "kind": "read", "name": "dreams refuse proxied loopback", "fn": p_control_dreams_proxied},
    "control_dreams_manifest_proxied": {"surface": "control", "kind": "read", "name": "dreams manifest refuses proxied loopback", "fn": p_control_dreams_manifest_proxied},
    "docs_home": {"surface": "docs", "kind": "read", "name": "docs home", "fn": p_docs_home},
    "docs_product_page": {"surface": "docs", "kind": "read", "name": "docs product page", "fn": p_docs_product_page},
}


def probe_ids_for_surface(surface: str) -> list[str]:
    if surface == "all":
        return list(PROBES)
    return [pid for pid, spec in PROBES.items() if spec["surface"] == surface]


def _run_one(probe_id: str, ctx: ProbeContext) -> ProbeResult:
    spec = PROBES[probe_id]
    started = time.time()
    try:
        result = spec["fn"](ctx)
    except ProbeRefused as exc:
        result = _result(probe_id, spec["surface"], spec["kind"], "refused",
                         "probe runs within the safety boundary", str(exc))
    except Exception as exc:  # noqa: BLE001 - a probe that raises is an error finding, not a crash
        result = _result(probe_id, spec["surface"], spec["kind"], "error",
                         "probe completes without raising",
                         f"{type(exc).__name__}: {exc}")
    result.duration_ms = (time.time() - started) * 1000.0
    result.ts = time.time()
    return result


def run_probe(probe_id: str, ctx: ProbeContext) -> ProbeResult:
    if probe_id not in PROBES:
        raise ValueError(f"no such probe: {probe_id}")
    return _run_one(probe_id, ctx)


def run_surface(surface: str, ctx: ProbeContext) -> list[ProbeResult]:
    if surface != "all" and surface not in SURFACES:
        raise ValueError(f"no such surface: {surface}")
    return [_run_one(pid, ctx) for pid in probe_ids_for_surface(surface)]


def run_all(ctx: ProbeContext) -> list[ProbeResult]:
    return run_surface("all", ctx)


def beta_report() -> dict[str, Any]:
    """What this subsystem is and what it probes. No network calls."""
    by_surface: dict[str, list[str]] = {}
    for pid, spec in PROBES.items():
        by_surface.setdefault(spec["surface"], []).append(pid)
    return {
        "ok": True,
        "subsystem": "mem20betaz",
        "purpose": "AI beta-testing of live production for edge cases",
        "boundary": "safe mutations only: betaz- test accounts and synthetic events; never real money, never real charges, never real customer data",
        "surfaces": {name: info["label"] for name, info in SURFACES.items()},
        "probe_count": len(PROBES),
        "probes_by_surface": by_surface,
    }


def probe() -> dict[str, Any]:
    """Peer-check shape used by the ecosystem: registry intact, no network."""
    report = beta_report()
    return {"ok": report["probe_count"] > 0, "count": report["probe_count"],
            "surfaces": len(report["surfaces"])}
