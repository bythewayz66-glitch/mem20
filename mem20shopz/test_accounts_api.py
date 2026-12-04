"""Customer login endpoints: real accounts, real tokens, real refusals."""

from __future__ import annotations

import sys
from pathlib import Path

import pytest

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))


@pytest.fixture(autouse=True)
def shop_env(monkeypatch, tmp_path):
    monkeypatch.setenv("STRIPE_SECRET_KEY", "sk_test_placeholder")
    monkeypatch.setenv("STRIPE_PUBLISHABLE_KEY", "pk_test_placeholder")
    monkeypatch.setenv("STRIPE_WEBHOOK_SECRET", "whsec_test")
    monkeypatch.delenv("STRIPE_MODE", raising=False)
    monkeypatch.setattr("mem20shopz.config.SECRETS_FILE", str(tmp_path / "absent.env"))

    from mem20accountz.accounts import AccountStore
    from mem20shopz import accounts_api, app, events

    # Throwaway account store and event ledger: no test touches the live ones.
    accounts_api._store = AccountStore(str(tmp_path / "accounts"))
    app._store = events.EventStore(str(tmp_path / "e.sqlite3"))
    return app


@pytest.fixture()
def client(shop_env):
    from fastapi.testclient import TestClient

    return TestClient(shop_env.app)


@pytest.fixture()
def jammee(shop_env):
    from mem20shopz import accounts_api

    store = accounts_api.account_store()
    store.create("Jammee", "a-good-password-1")
    store.grant_all("Jammee")
    return store


def _login(client, username, password):
    return client.post(
        "/api/accounts/login", json={"username": username, "password": password}
    )


def test_login_returns_a_token_and_all_46_entitlements(client, jammee):
    response = _login(client, "Jammee", "a-good-password-1")
    assert response.status_code == 200
    body = response.json()
    assert body["username"] == "Jammee"
    assert isinstance(body["token"], str) and body["token"]
    assert len(body["entitlements"]) == 46
    assert "team" in body["entitlements"]
    assert "hosted-personal" in body["entitlements"]


def test_me_returns_the_account_for_a_valid_token(client, jammee):
    token = _login(client, "Jammee", "a-good-password-1").json()["token"]
    response = client.get("/api/accounts/me", headers={"Authorization": f"Bearer {token}"})
    assert response.status_code == 200
    body = response.json()
    assert body["username"] == "Jammee"
    assert len(body["entitlements"]) == 46


def test_wrong_password_is_401_and_unknown_user_is_the_same_401(client, jammee):
    wrong = _login(client, "Jammee", "wrong-password-1")
    assert wrong.status_code == 401
    assert wrong.json()["detail"] == "invalid username or password"
    unknown = _login(client, "Nobody", "wrong-password-1")
    assert unknown.status_code == 401
    assert unknown.json()["detail"] == "invalid username or password"


def test_me_without_a_token_is_401_and_with_a_bad_token_is_401(client, jammee):
    assert client.get("/api/accounts/me").status_code == 401
    response = client.get(
        "/api/accounts/me", headers={"Authorization": "Bearer not-a-real-token"}
    )
    assert response.status_code == 401


def test_five_wrong_passwords_lock_the_account(client, jammee):
    for _ in range(5):
        assert _login(client, "Jammee", "wrong-password-1").status_code == 401
    locked = _login(client, "Jammee", "a-good-password-1")
    assert locked.status_code == 423


def test_login_with_no_password_is_400(client, jammee):
    response = client.post("/api/accounts/login", json={"username": "Jammee"})
    assert response.status_code == 400


def test_entitlements_endpoint_lists_the_real_catalog(client):
    response = client.get("/api/accounts/entitlements")
    assert response.status_code == 200
    body = response.json()
    assert body["count"] == 46
    ids = {e["id"] for e in body["entitlements"]}
    assert {"team", "business", "scale", "enterprise", "hosted-personal"} <= ids


def test_entitlements_endpoint_names_what_each_product_unlocks(client):
    response = client.get("/api/accounts/entitlements")
    assert response.status_code == 200
    by_id = {e["id"]: e for e in response.json()["entitlements"]}
    for entry in by_id.values():
        assert isinstance(entry["domains"], list)
        assert isinstance(entry["tool_count"], int) and entry["tool_count"] >= 0
    team = by_id["team"]
    assert team["domains"] and team["tool_count"] > 0
    enterprise = by_id["enterprise"]
    assert enterprise["tool_count"] > team["tool_count"]
    # Enterprise unlocks every domain: its domain list is the union over all.
    all_domains = {d for e in by_id.values() for d in e["domains"]}
    assert set(enterprise["domains"]) == all_domains


def test_mcp_endpoint_names_the_server_and_says_when_it_is_not_public(
    client, monkeypatch
):
    monkeypatch.delenv("MEM20SHOP_MCP_URL", raising=False)
    monkeypatch.delenv("MEM20SHOP_MCP_PUBLIC_URL", raising=False)
    response = client.get("/api/accounts/mcp")
    assert response.status_code == 200
    body = response.json()
    assert body["transport"] == "streamable-http"
    assert body["path"] == "/"
    assert body["endpoint"].startswith("http://")
    assert body["public_endpoint"] is None
    assert "no public" in body["note"].lower()


def test_mcp_endpoint_reports_a_configured_public_address(client, monkeypatch):
    monkeypatch.setenv("MEM20SHOP_MCP_URL", "http://100.87.46.34:8082")
    monkeypatch.setenv("MEM20SHOP_MCP_PUBLIC_URL", "https://mcp.mem20.com")
    body = client.get("/api/accounts/mcp").json()
    assert body["endpoint"] == "http://100.87.46.34:8082"
    assert body["public_endpoint"] == "https://mcp.mem20.com"
