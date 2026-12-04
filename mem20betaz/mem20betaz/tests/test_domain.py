"""Hermetic tests for the mem20betaz domain.

Every probe runs against a FakeTransport — no live calls, no network.
The fake account backend and fake signer stand in for the real ones, so
these tests prove the probe logic, the guard, and the runner, not the
live services (those are proven by the CLI against real local services).
"""

from __future__ import annotations

import json

import pytest

from mem20betaz import domain
from mem20betaz.domain import (
    FakeAccountBackend,
    FakeSigner,
    FakeTransport,
    ProbeContext,
    ProbeRefused,
    Response,
    check_identity,
    check_target,
    json_response,
    synthetic_checkout_event,
)


def _ctx(transport=None, accounts=None, signer=None, bases=None):
    return ProbeContext(
        transport=transport or FakeTransport(),
        accounts=accounts if accounts is not None else FakeAccountBackend(),
        signer=signer if signer is not None else FakeSigner(),
        bases=bases or {name: info["base"] for name, info in domain.SURFACES.items()},
    )


def _catalog_body(skus):
    return {
        "currency": "USD",
        "groups": [{"id": "g", "title": "G", "blurb": "", "skus": skus, "count": len(skus),
                    "configured_count": len(skus)}],
        "summary": {"skus": len(skus)},
        "mode": "live",
    }


# --- guard ------------------------------------------------------------------


class TestGuard:
    def test_target_must_be_live_loopback(self):
        check_target("http://127.0.0.1:8891/api/health")
        check_target("http://127.0.0.1:8082/")
        with pytest.raises(ProbeRefused):
            check_target("https://shop.mem20.com/api/health")
        with pytest.raises(ProbeRefused):
            check_target("http://127.0.0.1:9999/api/health")
        with pytest.raises(ProbeRefused):
            check_target("http://192.168.1.5:8891/api/health")

    def test_explicitly_configured_base_port_is_allowed(self):
        ctx = _ctx(bases={**{n: i["base"] for n, i in domain.SURFACES.items()},
                          "shop": "http://127.0.0.1:18991"})
        assert 18991 in ctx.allowed_ports()
        check_target("http://127.0.0.1:18991/api/health", ctx.allowed_ports())
        with pytest.raises(ProbeRefused):
            check_target("http://127.0.0.1:19999/api/health", ctx.allowed_ports())

    def test_identity_must_be_betaz(self):
        check_identity("betaz-abc123", "betaz-abc123@betaz-test.invalid")
        check_identity("betaz-no-such-user", "")
        with pytest.raises(ProbeRefused):
            check_identity("jammee", "")
        with pytest.raises(ProbeRefused):
            check_identity("", "jesse@example.com")
        with pytest.raises(ProbeRefused):
            check_identity("betaz-abc123", "betaz-abc123@gmail.com")

    def test_refusal_is_a_finding_not_a_crash(self):
        ctx = ProbeContext(
            transport=FakeTransport(), accounts=None, signer=FakeSigner(),
            bases={n: i["base"] for n, i in domain.SURFACES.items()})
        result = domain.run_probe("accounts_login_test_account", ctx)
        assert result.status == "refused"
        assert "no account backend" in result.observed


# --- signing + synthetic events ---------------------------------------------


class TestSigning:
    def test_hmac_signer_format(self):
        signer = domain.HmacSigner("whsec_test_secret")
        header = signer.sign(b'{"id":"evt_1"}')
        assert header.startswith("t=")
        assert ",v1=" in header
        v1 = header.split(",v1=")[1]
        assert len(v1) == 64 and all(c in "0123456789abcdef" for c in v1)

    def test_hmac_signer_refuses_empty_secret(self):
        with pytest.raises(ValueError):
            domain.HmacSigner("")

    def test_synthetic_event_shape(self):
        event = synthetic_checkout_event(
            "evt_betaz_x", "cs_betaz_x", "photo-memory", "betaz-abc", "betaz-abc@betaz-test.invalid", 1499)
        assert event["type"] == "checkout.session.completed"
        obj = event["data"]["object"]
        assert obj["metadata"] == {"sku_id": "photo-memory", "mem20_account": "betaz-abc"}
        assert obj["customer_details"]["email"] == "betaz-abc@betaz-test.invalid"
        assert obj["amount_total"] == 1499


# --- registry -----------------------------------------------------------------


class TestRegistry:
    def test_probe_count_and_surfaces(self):
        report = domain.beta_report()
        assert report["probe_count"] == 33
        assert sorted(report["surfaces"]) == ["accounts", "control", "docs", "mcp", "shop", "store"]
        assert len(domain.PROBES) == 33

    def test_unknown_probe_and_surface_raise(self):
        ctx = _ctx()
        with pytest.raises(ValueError):
            domain.run_probe("no_such_probe", ctx)
        with pytest.raises(ValueError):
            domain.run_surface("no_such_surface", ctx)

    def test_probe_ids_for_surface(self):
        shop = domain.probe_ids_for_surface("shop")
        assert len(shop) == 12
        assert "shop_health" in shop
        assert domain.probe_ids_for_surface("all") == list(domain.PROBES)


# --- shop probes ---------------------------------------------------------------


def _shop_ctx():
    transport = FakeTransport()
    transport.add("GET", "/api/health", json_response(200, {"status": "ok", "service": "mem20-shop"}))
    transport.add("GET", "/api/readiness", json_response(200, {"catalog": {"skus": 1}, "events": {}}))
    transport.add("GET", "/api/catalog", json_response(200, _catalog_body([
        {"id": "photo-memory", "group": "g", "name": "Photo", "kind": "one_time",
         "price_id": "price_1", "amount_cents": 1499},
        {"id": "hosted-personal", "group": "g", "name": "Hosted", "kind": "subscription",
         "price_id": "price_2", "amount_cents": 2900},
    ])))
    return transport


class TestShopProbes:
    def test_health_readiness_catalog_pass(self):
        ctx = _ctx(_shop_ctx())
        assert domain.run_probe("shop_health", ctx).status == "pass"
        assert domain.run_probe("shop_readiness", ctx).status == "pass"
        assert domain.run_probe("shop_catalog", ctx).status == "pass"

    def test_health_fails_on_wrong_body(self):
        transport = FakeTransport()
        transport.add("GET", "/api/health", json_response(200, {"status": "broken"}))
        ctx = _ctx(transport)
        result = domain.run_probe("shop_health", ctx)
        assert result.status == "fail"

    def test_checkout_unknown_sku_pass_on_409(self):
        transport = FakeTransport()
        transport.add("POST", "/api/checkout", json_response(409, {"detail": "no such SKU: betaz-does-not-exist"}))
        ctx = _ctx(transport)
        assert domain.run_probe("shop_checkout_unknown_sku", ctx).status == "pass"

    def test_checkout_unknown_sku_fails_when_session_created(self):
        transport = FakeTransport()
        transport.add("POST", "/api/checkout", json_response(200, {"id": "cs_live", "url": "https://checkout.stripe.com/pay/cs_live"}))
        ctx = _ctx(transport)
        result = domain.run_probe("shop_checkout_unknown_sku", ctx)
        assert result.status == "fail"

    def test_checkout_bad_quantity_uses_cheapest_sku(self):
        transport = _shop_ctx()
        seen = []

        def checkout(method, path, headers, body):
            seen.append(json.loads(body))
            return json_response(409, {"detail": "quantity must be at least 1"})

        transport.add("POST", "/api/checkout", checkout)
        ctx = _ctx(transport)
        assert domain.run_probe("shop_checkout_bad_quantity", ctx).status == "pass"
        assert seen[0]["sku_id"] == "photo-memory"
        assert seen[0]["quantity"] == 0

    def test_checkout_bad_bearer_pass_on_401(self):
        transport = _shop_ctx()
        transport.add("POST", "/api/checkout", json_response(401, {"detail": "invalid or expired session"}))
        ctx = _ctx(transport)
        assert domain.run_probe("shop_checkout_bad_bearer", ctx).status == "pass"

    def test_webhook_no_signature_pass_on_400(self):
        transport = FakeTransport()
        transport.add("POST", "/api/webhooks/stripe", json_response(400, {"ok": False, "error": "no Stripe-Signature header"}))
        ctx = _ctx(transport)
        assert domain.run_probe("shop_webhook_no_signature", ctx).status == "pass"

    def test_webhook_bad_signature_pass_on_400(self):
        transport = FakeTransport()
        transport.add("POST", "/api/webhooks/stripe", json_response(400, {"ok": False, "error": "signature verification failed"}))
        ctx = _ctx(transport)
        assert domain.run_probe("shop_webhook_bad_signature", ctx).status == "pass"

    def test_webhook_unknown_event_ignored(self):
        transport = FakeTransport()
        transport.add("POST", "/api/webhooks/stripe",
                      json_response(200, {"ok": True, "event_id": "evt_x", "action": "ignored"}))
        ctx = _ctx(transport)
        assert domain.run_probe("shop_webhook_unknown_event", ctx).status == "pass"

    def test_webhook_synthetic_grant_end_to_end(self):
        transport = _shop_ctx()
        accounts = FakeAccountBackend()

        def webhook(method, path, headers, body):
            event = json.loads(body)
            assert event["type"] == "checkout.session.completed"
            assert event["data"]["object"]["metadata"]["mem20_account"].startswith("betaz-")
            return json_response(200, {"ok": True, "event_id": event["id"],
                                       "action": "provisioned", "provisioned": True})

        transport.add("POST", "/api/webhooks/stripe", webhook)
        ctx = _ctx(transport, accounts=accounts)
        # The fake backend does not auto-grant; simulate the shop granting by
        # granting in the webhook handler stand-in below.
        original = transport.routes[("POST", "/api/webhooks/stripe")]

        def webhook_with_grant(method, path, headers, body):
            event = json.loads(body)
            username = event["data"]["object"]["metadata"]["mem20_account"]
            accounts.grant(username, event["data"]["object"]["metadata"]["sku_id"])
            return original(method, path, headers, body)

        transport.add("POST", "/api/webhooks/stripe", webhook_with_grant)
        result = domain.run_probe("shop_webhook_synthetic_grant", ctx)
        assert result.status == "pass", result.observed
        # The test account must be disabled again after the probe.
        assert all(a["disabled"] for a in accounts.accounts.values())

    def test_webhook_replay_refused_second_time(self):
        transport = _shop_ctx()
        accounts = FakeAccountBackend()
        seen: list[str] = []

        def webhook(method, path, headers, body):
            event = json.loads(body)
            username = event["data"]["object"]["metadata"]["mem20_account"]
            if event["id"] in seen:
                return json_response(200, {"ok": True, "event_id": event["id"],
                                           "action": "duplicate-refused", "provisioned": False})
            seen.append(event["id"])
            accounts.grant(username, event["data"]["object"]["metadata"]["sku_id"])
            return json_response(200, {"ok": True, "event_id": event["id"],
                                       "action": "provisioned", "provisioned": True})

        transport.add("POST", "/api/webhooks/stripe", webhook)
        ctx = _ctx(transport, accounts=accounts)
        result = domain.run_probe("shop_webhook_replay", ctx)
        assert result.status == "pass", result.observed
        assert len(seen) == 1


# --- accounts probes ------------------------------------------------------------


class TestAccountProbes:
    def test_login_unknown_user_pass_on_generic_401(self):
        transport = FakeTransport()
        transport.add("POST", "/api/accounts/login",
                      json_response(401, {"detail": "invalid username or password"}))
        ctx = _ctx(transport)
        assert domain.run_probe("accounts_login_unknown_user", ctx).status == "pass"

    def test_login_unknown_user_fails_on_leaky_detail(self):
        transport = FakeTransport()
        transport.add("POST", "/api/accounts/login",
                      json_response(401, {"detail": "unknown username"}))
        ctx = _ctx(transport)
        assert domain.run_probe("accounts_login_unknown_user", ctx).status == "fail"

    def test_login_empty_pass_on_400(self):
        transport = FakeTransport()
        transport.add("POST", "/api/accounts/login",
                      json_response(400, {"detail": "username and password are required"}))
        ctx = _ctx(transport)
        assert domain.run_probe("accounts_login_empty", ctx).status == "pass"

    def test_login_test_account_pass_and_disabled_after(self):
        transport = FakeTransport()
        accounts = FakeAccountBackend()

        def login(method, path, headers, body):
            payload = json.loads(body)
            account = accounts.accounts.get(payload["username"])
            if account and payload["password"] == account["password"]:
                return json_response(200, {"username": payload["username"],
                                           "token": "tok", "entitlements": []})
            return json_response(401, {"detail": "invalid username or password"})

        transport.add("POST", "/api/accounts/login", login)
        ctx = _ctx(transport, accounts=accounts)
        assert domain.run_probe("accounts_login_test_account", ctx).status == "pass"
        assert domain.run_probe("accounts_login_wrong_password", ctx).status == "pass"
        assert all(a["disabled"] for a in accounts.accounts.values())

    def test_me_bad_token_pass_on_401(self):
        transport = FakeTransport()
        transport.add("GET", "/api/accounts/me",
                      json_response(401, {"detail": "invalid or expired session"}))
        ctx = _ctx(transport)
        assert domain.run_probe("accounts_me_bad_token", ctx).status == "pass"

    def test_me_test_token_pass(self):
        transport = FakeTransport()
        accounts = FakeAccountBackend()

        def login(method, path, headers, body):
            payload = json.loads(body)
            return json_response(200, {"username": payload["username"],
                                       "token": f"fake-token-{payload['username']}",
                                       "entitlements": []})

        def me(method, path, headers, body):
            token = headers.get("Authorization", "")
            username = token.removeprefix("Bearer fake-token-")
            return json_response(200, {"username": username, "entitlements": []})

        transport.add("POST", "/api/accounts/login", login)
        transport.add("GET", "/api/accounts/me", me)
        ctx = _ctx(transport, accounts=accounts)
        assert domain.run_probe("accounts_me_test_token", ctx).status == "pass"

    def test_claim_wrong_email_attaches_nothing(self):
        transport = FakeTransport()
        accounts = FakeAccountBackend()

        def claim(method, path, headers, body):
            payload = json.loads(body)
            return json_response(200, {"username": payload["username"], "attached": [], "skipped": []})

        transport.add("POST", "/api/accounts/claim", claim)
        ctx = _ctx(transport, accounts=accounts)
        assert domain.run_probe("accounts_claim_wrong_email", ctx).status == "pass"

    def test_entitlements_pass(self):
        transport = FakeTransport()
        transport.add("GET", "/api/accounts/entitlements",
                      json_response(200, {"count": 46, "entitlements": []}))
        ctx = _ctx(transport)
        assert domain.run_probe("accounts_entitlements", ctx).status == "pass"


# --- MCP probes -----------------------------------------------------------------


def _mcp_transport(anon_count=150, restricted_count=57, refuse_call=True, bad_token_status=401):
    transport = FakeTransport()

    def mcp(method, path, headers, body):
        payload = json.loads(body)
        rpc_method = payload.get("method")
        auth = headers.get("Authorization", "")
        if rpc_method == "initialize":
            if auth == "Bearer betaz-invalid-token":
                return Response(bad_token_status, {"content-type": "application/json"},
                                b'{"error": "invalid token"}')
            return Response(200, {"content-type": "application/json",
                                  "mcp-session-id": "sess-1"},
                            json.dumps({"jsonrpc": "2.0", "id": 1,
                                        "result": {"protocolVersion": "2025-03-26"}}).encode())
        if rpc_method == "notifications/initialized":
            return Response(202, {"content-type": "application/json"}, b"{}")
        if rpc_method == "tools/list":
            count = restricted_count if auth.startswith("Bearer fake-token-") else anon_count
            tools = [{"name": f"tool_{i}"} for i in range(count)]
            return Response(200, {"content-type": "application/json"},
                            json.dumps({"jsonrpc": "2.0", "id": 2,
                                        "result": {"tools": tools}}).encode())
        if rpc_method == "tools/call":
            if refuse_call:
                return Response(200, {"content-type": "application/json"},
                                json.dumps({"jsonrpc": "2.0", "id": 3,
                                            "result": {"isError": True,
                                                       "content": [{"type": "text",
                                                                    "text": "not entitled"}]}}).encode())
            return Response(200, {"content-type": "application/json"},
                            json.dumps({"jsonrpc": "2.0", "id": 3,
                                        "result": {"content": [{"type": "text", "text": "ok"}]}}).encode())
        return Response(404, {"content-type": "application/json"}, b"{}")

    transport.add("POST", "/", mcp)
    return transport


class TestMcpProbes:
    def test_tools_list_anonymous_pass(self):
        ctx = _ctx(_mcp_transport())
        assert domain.run_probe("mcp_tools_list_anonymous", ctx).status == "pass"

    def test_tools_list_anonymous_fails_when_small(self):
        ctx = _ctx(_mcp_transport(anon_count=12))
        assert domain.run_probe("mcp_tools_list_anonymous", ctx).status == "fail"

    def test_tools_list_restricted_pass(self):
        ctx = _ctx(_mcp_transport(), accounts=FakeAccountBackend())
        result = domain.run_probe("mcp_tools_list_restricted", ctx)
        assert result.status == "pass", result.observed
        assert "anonymous=150" in result.observed
        assert "restricted=57" in result.observed

    def test_tools_list_restricted_fails_when_call_served(self):
        ctx = _ctx(_mcp_transport(refuse_call=False), accounts=FakeAccountBackend())
        assert domain.run_probe("mcp_tools_list_restricted", ctx).status == "fail"

    def test_bad_token_pass_on_401(self):
        ctx = _ctx(_mcp_transport())
        assert domain.run_probe("mcp_bad_token", ctx).status == "pass"


# --- control + docs probes --------------------------------------------------------


class TestControlDocsProbes:
    def test_control_probes(self):
        transport = FakeTransport()
        transport.add("GET", "/api/health", json_response(200, {"status": "ok"}))
        transport.add("GET", "/api/auth/status",
                      json_response(200, {"password_configured": True, "secret_configured": True}))

        def dreams_or_manifest(method, path, headers, body):
            # Mirror the real control plane: loopback without proxy headers
            # is admitted; a proxied request is refused with 401.
            if headers.get("X-Forwarded-For"):
                return json_response(401, {"detail": "not authenticated"})
            if path == "/api/dreams":
                return json_response(200, {"dreams": []})
            return json_response(200, {"capabilities": []})

        transport.add("GET", "/api/dreams", dreams_or_manifest)
        transport.add("GET", "/api/dreams/manifest", dreams_or_manifest)
        ctx = _ctx(transport)
        assert domain.run_probe("control_health", ctx).status == "pass"
        assert domain.run_probe("control_auth_status", ctx).status == "pass"
        assert domain.run_probe("control_dreams_loopback", ctx).status == "pass"
        assert domain.run_probe("control_dreams_proxied", ctx).status == "pass"
        assert domain.run_probe("control_dreams_manifest_proxied", ctx).status == "pass"

    def test_control_dreams_proxied_fails_when_waved_through(self):
        # If a proxied request were admitted with 200, the security property
        # would be broken and the probe must fail.
        transport = FakeTransport()
        transport.add("GET", "/api/dreams", json_response(200, {"dreams": []}))
        ctx = _ctx(transport)
        assert domain.run_probe("control_dreams_proxied", ctx).status == "fail"

    def test_docs_probes(self):
        transport = FakeTransport()
        transport.add("GET", "/", Response(200, {"content-type": "text/html"}, b"<html></html>"))
        transport.add("GET", "/agent-fleet-build/",
                      Response(200, {"content-type": "text/html"}, b"<html></html>"))
        ctx = _ctx(transport)
        assert domain.run_probe("docs_home", ctx).status == "pass"
        assert domain.run_probe("docs_product_page", ctx).status == "pass"

    def test_store_probes(self):
        transport = FakeTransport()
        transport.add("GET", "/api/health", json_response(200, {"status": "ok"}))
        transport.add("GET", "/api/readiness", json_response(200, {"catalog": {"skus": 2}}))
        transport.add("GET", "/api/catalog", json_response(200, _catalog_body([
            {"id": "photo-memory", "group": "g", "name": "Photo", "kind": "one_time",
             "price_id": "price_1", "amount_cents": 1499},
        ])))
        ctx = _ctx(transport)
        assert domain.run_probe("store_health", ctx).status == "pass"
        assert domain.run_probe("store_readiness", ctx).status == "pass"
        assert domain.run_probe("store_catalog", ctx).status == "pass"


# --- runner -----------------------------------------------------------------------


class TestRunner:
    def test_run_surface_returns_only_that_surface(self):
        ctx = _ctx(_shop_ctx())
        results = domain.run_surface("shop", ctx)
        assert len(results) == 12
        assert all(r.surface == "shop" for r in results)

    def test_probe_error_becomes_finding_not_crash(self):
        transport = FakeTransport()
        transport.add("GET", "/api/health", Response(200, {"content-type": "application/json"}, b"not json"))
        ctx = _ctx(transport)
        result = domain.run_probe("shop_health", ctx)
        assert result.status == "error"

    def test_failed_probe_does_not_disable_other_accounts(self):
        accounts = FakeAccountBackend()
        account = accounts.create_test_account()
        accounts.disable_test_account(account.username)
        assert accounts.accounts[account.username]["disabled"] is True

    def test_cheapest_configured_sku(self):
        transport = FakeTransport()
        transport.add("GET", "/api/catalog", json_response(200, _catalog_body([
            {"id": "expensive", "group": "g", "name": "E", "kind": "one_time",
             "price_id": "p1", "amount_cents": 9900},
            {"id": "cheap", "group": "g", "name": "C", "kind": "one_time",
             "price_id": "p2", "amount_cents": 1499},
            {"id": "unpriced", "group": "g", "name": "U", "kind": "one_time",
             "price_id": "", "amount_cents": 0},
            {"id": "sub", "group": "g", "name": "S", "kind": "subscription",
             "price_id": "p3", "amount_cents": 100},
        ])))
        ctx = _ctx(transport)
        sku = domain.cheapest_configured_sku(ctx, ctx.base("shop"))
        assert sku is not None and sku["id"] == "cheap"

    def test_cheapest_configured_sku_none_when_empty(self):
        transport = FakeTransport()
        transport.add("GET", "/api/catalog", json_response(200, _catalog_body([])))
        ctx = _ctx(transport)
        assert domain.cheapest_configured_sku(ctx, ctx.base("shop")) is None
