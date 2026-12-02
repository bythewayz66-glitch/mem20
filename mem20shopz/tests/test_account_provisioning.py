"""Stripe purchase -> account/entitlement provisioning, end to end.

Signatures are produced by the real Stripe SDK's own
``generate_signature_header``, so these exercise the same HMAC construction
Stripe uses. The Stripe API itself is never called: checkout sessions are
created against a recording fake client, and webhook events are signed
locally and posted to the real handler.
"""

from __future__ import annotations

import json
import sys
import time
from pathlib import Path
from types import SimpleNamespace

import pytest
import stripe

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))

WEBHOOK_SECRET = "whsec_test_secret_for_offline_verification"
HOSTING_PRICE = "price_1UggwVHgWvC5wL6JfE5zc261"  # hosting-monthly, shop catalog


@pytest.fixture(autouse=True)
def shop_env(monkeypatch, tmp_path):
    """Isolate every test from the real estate secrets, stores, and Stripe."""
    monkeypatch.setenv("STRIPE_SECRET_KEY", "sk_test_placeholder")
    monkeypatch.setenv("STRIPE_PUBLISHABLE_KEY", "pk_test_placeholder")
    monkeypatch.setenv("STRIPE_WEBHOOK_SECRET", WEBHOOK_SECRET)
    monkeypatch.delenv("STRIPE_MODE", raising=False)
    monkeypatch.setattr("mem20shopz.config.SECRETS_FILE", str(tmp_path / "absent.env"))

    from mem20accountz.accounts import AccountStore
    from mem20accountz.grants import PendingGrantStore
    from mem20shopz import account_provisioning, accounts_api, app, events, provisioning

    # Throwaway account + grants stores: no test touches the live ones.
    # The handler's module-level singletons are patched, not the defaults.
    account_provisioning._account_store = AccountStore(str(tmp_path / "accounts"))
    account_provisioning._grants_store = PendingGrantStore(str(tmp_path / "accounts"))
    accounts_api._store = AccountStore(str(tmp_path / "accounts"))
    accounts_api._grants_store = PendingGrantStore(str(tmp_path / "accounts"))
    # Both store objects point at the same directory on purpose: the shop
    # and the store are two processes sharing one account store live, and
    # the tests must see the same sharing.
    assert accounts_api._store.path == account_provisioning._account_store.path

    original_handlers = list(provisioning._HANDLERS)
    monkeypatch.setattr(provisioning, "_HANDLERS", original_handlers)

    app._store = events.EventStore(str(tmp_path / "e.sqlite3"))
    return app


@pytest.fixture()
def client(shop_env):
    from fastapi.testclient import TestClient

    return TestClient(shop_env.app)


def signed(payload: dict, secret: str = WEBHOOK_SECRET) -> tuple[bytes, str]:
    body = json.dumps(payload).encode()
    header = stripe.WebhookSignature.generate_signature_header(
        body.decode(), secret, int(time.time())
    )
    return body, header


def completed_event(
    event_id: str = "evt_test_1",
    email: str = "buyer@example.test",
    sku_id: str = "foundation-single",
    account: str = "",
    subscription: str = "",
) -> dict:
    metadata: dict[str, str] = {"sku_id": sku_id, "sku_kind": "one_time"}
    if account:
        metadata["mem20_account"] = account
    obj: dict = {
        "id": "cs_test_123",
        "customer": "cus_test_123",
        "customer_details": {"email": email},
        "amount_total": 150000,
        "currency": "usd",
        "metadata": metadata,
    }
    if subscription:
        obj["subscription"] = subscription
        metadata["sku_kind"] = "subscription"
    return {"id": event_id, "type": "checkout.session.completed", "data": {"object": obj}}


def invoice_paid_event(
    event_id: str = "evt_inv_1",
    email: str = "buyer@example.test",
    subscription: str = "sub_test_1",
    price_id: str = HOSTING_PRICE,
) -> dict:
    return {
        "id": event_id,
        "type": "invoice.paid",
        "data": {
            "object": {
                "id": "in_test_1",
                "customer": "cus_test_123",
                "customer_email": email,
                "subscription": subscription,
                "amount_paid": 150000,
                "currency": "usd",
                "lines": {"data": [{"price": {"id": price_id}}]},
            }
        },
    }


def subscription_deleted_event(
    subscription: str = "sub_test_1", price_id: str = HOSTING_PRICE
) -> dict:
    return {
        "id": f"evt_del_{subscription}",
        "type": "customer.subscription.deleted",
        "data": {
            "object": {
                "id": subscription,
                "customer": "cus_test_123",
                "items": {"data": [{"price": {"id": price_id}}]},
            }
        },
    }


def _handle(shop_env, payload):
    from mem20shopz import webhooks

    body, header = signed(payload)
    return webhooks.handle(body, header, shop_env._store)


def _buyer(shop_env, username="Buyer", email="buyer@example.test"):
    from mem20shopz import accounts_api

    store = accounts_api.account_store()
    store.create(username, "a-good-password-1", email=email)
    return store


# --- logged-in purchase ----------------------------------------------------


def test_logged_in_checkout_grants_the_sku_to_that_account(shop_env):
    _buyer(shop_env)
    report = _handle(shop_env, completed_event(account="Buyer"))
    assert report["action"] == "provisioned"
    assert report["provisioned"] is True
    assert any("granted foundation-single to Buyer" in s for s in report["steps"])
    from mem20shopz import accounts_api

    assert accounts_api.account_store().get("Buyer")["entitlements"] == [
        "foundation-single"
    ]


def test_checkout_naming_a_missing_account_parks_a_pending_grant(shop_env):
    report = _handle(
        shop_env, completed_event(account="Ghost", email="buyer@example.test")
    )
    assert report["provisioned"] is True
    assert any("does not exist" in s for s in report["steps"])
    from mem20shopz import accounts_api

    assert accounts_api.grants_store().pending_for("buyer@example.test") != []


def test_checkout_with_an_unknown_sku_grants_nothing(shop_env):
    _buyer(shop_env)
    report = _handle(shop_env, completed_event(sku_id="not-a-real-sku"))
    assert report["provisioned"] is False
    from mem20shopz import accounts_api

    assert accounts_api.account_store().get("Buyer")["entitlements"] == []
    assert accounts_api.grants_store().pending_for("buyer@example.test") == []


def test_replayed_checkout_grants_exactly_once(shop_env):
    _buyer(shop_env)
    first = _handle(shop_env, completed_event())
    second = _handle(shop_env, completed_event())
    assert first["action"] == "provisioned"
    assert second["action"] == "duplicate-refused"
    from mem20shopz import accounts_api

    assert accounts_api.account_store().get("Buyer")["entitlements"] == [
        "foundation-single"
    ]


# --- guest purchase + claim -------------------------------------------------


def test_guest_checkout_parks_a_pending_grant_and_claim_attaches_it_once(
    shop_env, client
):
    report = _handle(
        shop_env, completed_event(sku_id="photo-memory", email="guest@example.test")
    )
    assert report["provisioned"] is True
    assert any("pending grant" in s for s in report["steps"])

    response = client.post(
        "/api/accounts/claim",
        json={
            "username": "Guest",
            "password": "a-good-password-1",
            "email": "guest@example.test",
        },
    )
    assert response.status_code == 200
    body = response.json()
    assert body["attached"] == ["photo-memory"]
    assert body["entitlements"] == ["photo-memory"]
    assert body["email"] == "guest@example.test"

    # A second claim finds nothing left to attach.
    again = client.post(
        "/api/accounts/claim",
        json={
            "username": "Guest",
            "password": "a-good-password-1",
            "email": "guest@example.test",
        },
    )
    assert again.status_code == 200
    assert again.json()["attached"] == []


def test_claim_with_the_wrong_email_attaches_nothing(shop_env, client):
    _handle(shop_env, completed_event(sku_id="photo-memory", email="guest@example.test"))
    response = client.post(
        "/api/accounts/claim",
        json={
            "username": "Guest",
            "password": "a-good-password-1",
            "email": "someone-else@example.test",
        },
    )
    assert response.status_code == 200
    assert response.json()["attached"] == []
    from mem20shopz import accounts_api

    assert len(accounts_api.grants_store().pending_for("guest@example.test")) == 1


def test_claim_with_the_wrong_password_is_401(shop_env, client):
    _handle(shop_env, completed_event(sku_id="photo-memory", email="guest@example.test"))
    _buyer(shop_env, username="Guest", email="guest@example.test")
    response = client.post(
        "/api/accounts/claim",
        json={
            "username": "Guest",
            "password": "wrong-password-1",
            "email": "guest@example.test",
        },
    )
    assert response.status_code == 401


def test_claim_refuses_an_account_that_already_has_another_email(
    shop_env, client
):
    _handle(shop_env, completed_event(sku_id="photo-memory", email="guest@example.test"))
    _buyer(shop_env, username="Guest", email="already@example.test")
    response = client.post(
        "/api/accounts/claim",
        json={
            "username": "Guest",
            "password": "a-good-password-1",
            "email": "guest@example.test",
        },
    )
    assert response.status_code == 409


def test_claim_logs_into_an_existing_account_with_a_matching_email(
    shop_env, client
):
    _handle(shop_env, completed_event(sku_id="photo-memory", email="guest@example.test"))
    _buyer(shop_env, username="Guest", email="guest@example.test")
    response = client.post(
        "/api/accounts/claim",
        json={
            "username": "Guest",
            "password": "a-good-password-1",
            "email": "guest@example.test",
        },
    )
    assert response.status_code == 200
    assert response.json()["attached"] == ["photo-memory"]


# --- subscriptions ----------------------------------------------------------


def test_invoice_paid_ensures_the_entitlement_and_records_the_subscription(
    shop_env,
):
    _buyer(shop_env)
    report = _handle(shop_env, invoice_paid_event())
    assert report["provisioned"] is True
    from mem20shopz import accounts_api

    assert "hosting-monthly" in accounts_api.account_store().get("Buyer")["entitlements"]
    record = accounts_api.grants_store().subscription("sub_test_1")
    assert record is not None and record["username"] == "Buyer"
    assert record["sku_id"] == "hosting-monthly"


def test_subscription_deleted_revokes_only_when_no_live_subscription_remains(
    shop_env,
):
    _buyer(shop_env)
    _handle(shop_env, invoice_paid_event(subscription="sub_test_1"))
    _handle(
        shop_env,
        invoice_paid_event(event_id="evt_inv_2", subscription="sub_test_2"),
    )
    from mem20shopz import accounts_api

    assert "hosting-monthly" in accounts_api.account_store().get("Buyer")["entitlements"]

    first = _handle(shop_env, subscription_deleted_event("sub_test_1"))
    assert first["provisioned"] is True
    assert "hosting-monthly" in accounts_api.account_store().get("Buyer")["entitlements"]

    second = _handle(shop_env, subscription_deleted_event("sub_test_2"))
    assert second["provisioned"] is True
    assert "hosting-monthly" not in accounts_api.account_store().get("Buyer")[
        "entitlements"
    ]


def test_subscription_deleted_never_touches_a_one_time_purchase(shop_env):
    _buyer(shop_env)
    _handle(shop_env, completed_event(account="Buyer", sku_id="foundation-single"))
    _handle(shop_env, invoice_paid_event())
    _handle(shop_env, subscription_deleted_event("sub_test_1"))
    from mem20shopz import accounts_api

    entitlements = accounts_api.account_store().get("Buyer")["entitlements"]
    assert "foundation-single" in entitlements
    assert "hosting-monthly" not in entitlements


def test_subscription_deleted_for_an_unrecorded_subscription_revokes_nothing(
    shop_env,
):
    _buyer(shop_env)
    report = _handle(shop_env, subscription_deleted_event("sub_never_seen"))
    assert report["provisioned"] is False
    assert any("never recorded" in s for s in report["steps"])
    from mem20shopz import accounts_api

    assert accounts_api.account_store().get("Buyer")["entitlements"] == []


def test_invoice_with_an_unresolvable_price_grants_nothing(shop_env):
    _buyer(shop_env)
    report = _handle(
        shop_env, invoice_paid_event(price_id="price_not_in_any_catalog")
    )
    assert report["provisioned"] is False
    from mem20shopz import accounts_api

    assert accounts_api.account_store().get("Buyer")["entitlements"] == []


def test_subscription_checkout_records_the_mapping_for_later_invoices(shop_env):
    _buyer(shop_env)
    report = _handle(
        shop_env,
        completed_event(
            event_id="evt_sub_checkout",
            sku_id="hosting-monthly",
            account="Buyer",
            subscription="sub_test_9",
        ),
    )
    assert report["provisioned"] is True
    from mem20shopz import accounts_api

    record = accounts_api.grants_store().subscription("sub_test_9")
    assert record is not None and record["username"] == "Buyer"


# --- checkout with a session token ------------------------------------------


class _FakeSessions:
    def __init__(self) -> None:
        self.created: list[dict] = []

    def create(self, payload: dict):
        self.created.append(payload)
        return SimpleNamespace(id="cs_test_abc", url="https://checkout.stripe.test/pay/cs_test_abc")


class _FakeStripeClient:
    def __init__(self) -> None:
        self.checkout = SimpleNamespace(sessions=_FakeSessions())


@pytest.fixture()
def fake_stripe(monkeypatch):
    fake = _FakeStripeClient()
    monkeypatch.setattr("mem20shopz.checkout._client", lambda: fake)
    return fake


def test_checkout_with_a_valid_token_records_the_account(
    shop_env, client, fake_stripe
):
    from mem20accountz import sessions
    from mem20shopz import accounts_api

    _buyer(shop_env)
    token = sessions.issue(
        "Buyer", store_dir=accounts_api.account_store().store_dir
    )
    response = client.post(
        "/api/checkout",
        json={"sku_id": "foundation-single", "base_url": "https://shop.mem20.com"},
        headers={"Authorization": f"Bearer {token}"},
    )
    assert response.status_code == 200
    assert fake_stripe.checkout.sessions.created[0]["metadata"]["mem20_account"] == "Buyer"
    assert fake_stripe.checkout.sessions.created[0]["metadata"]["sku_id"] == "foundation-single"


def test_checkout_without_a_token_stays_a_guest_purchase(
    shop_env, client, fake_stripe
):
    response = client.post(
        "/api/checkout",
        json={"sku_id": "foundation-single", "base_url": "https://shop.mem20.com"},
    )
    assert response.status_code == 200
    assert "mem20_account" not in fake_stripe.checkout.sessions.created[0]["metadata"]


def test_checkout_with_an_invalid_token_is_401_and_calls_no_stripe(
    shop_env, client, fake_stripe
):
    response = client.post(
        "/api/checkout",
        json={"sku_id": "foundation-single", "base_url": "https://shop.mem20.com"},
        headers={"Authorization": "Bearer not-a-real-token"},
    )
    assert response.status_code == 401
    assert fake_stripe.checkout.sessions.created == []
