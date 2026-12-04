"""The /login page: it exists, it is the shop's login front door, and its
script is served. The behaviour — posting to /api/accounts/login and
rendering the account's entitlements — lives in login.js and is exercised
through the account API tests and a live browser check; these tests pin
the page itself in place so a deploy cannot silently lose it.
"""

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

    from mem20shopz import app, events

    # Point the app at a throwaway store instead of patching the class, so no
    # test can touch the real estate event ledger.
    app._store = events.EventStore(str(tmp_path / "e.sqlite3"))
    return app


@pytest.fixture()
def client(shop_env):
    from fastapi.testclient import TestClient

    return TestClient(shop_env.app)


def test_login_page_serves_the_form_and_the_my_products_shell(client):
    response = client.get("/login")
    assert response.status_code == 200
    assert "text/html" in response.headers["content-type"]
    body = response.text
    assert 'id="login-form"' in body
    assert 'id="login-password"' in body
    assert 'id="products-section"' in body
    assert 'id="connect-panel"' in body
    assert 'id="claim-form"' in body
    assert "/static/login.js" in body


def test_login_script_is_served_and_calls_the_login_api(client):
    response = client.get("/static/login.js")
    assert response.status_code == 200
    assert "javascript" in response.headers["content-type"]
    assert "/api/accounts/login" in response.text
    assert "/api/accounts/me" in response.text
    assert "sessionStorage" in response.text


def test_catalog_links_to_the_login_page(client):
    response = client.get("/")
    assert response.status_code == 200
    assert 'href="/login"' in response.text
