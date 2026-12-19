"""Fresh rendering: counts, bundle arithmetic, links and policy numbers
come from source data at request time, never from copied prose."""

from __future__ import annotations

import json
import os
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

    app._store = events.EventStore(str(tmp_path / "e.sqlite3"))
    return app


@pytest.fixture()
def client(shop_env):
    from fastapi.testclient import TestClient

    return TestClient(shop_env.app)


def test_surface_counts_render_from_the_pin(tmp_path, monkeypatch):
    from mem20shopz import fresh

    pin = tmp_path / "surface.json"
    pin.write_text(json.dumps({"tools": 602, "domains": 146}))
    monkeypatch.setenv("MEM20SHOP_SURFACE_PATH", str(pin))
    assert fresh.render("{{tools}} tools / {{domains}} domains", {}) == (
        "602 tools / 146 domains"
    )
    # A changed pin is live on the next render: no restart, no cache.
    pin.write_text(json.dumps({"tools": 603, "domains": 147}))
    assert fresh.render("{{tools}}/{{domains}}", {}) == "603/147"
    assert fresh.surface_counts()["tools"] == 603


def test_missing_surface_never_invents_a_count(tmp_path, monkeypatch):
    from mem20shopz import fresh

    monkeypatch.setenv("MEM20SHOP_SURFACE_PATH", str(tmp_path / "absent.json"))
    assert fresh.surface_counts() is None
    assert fresh.render("{{tools}}-tool catalog", {}) == "live-counted-tool catalog"


def test_bundle_arithmetic_renders_from_catalog_amounts():
    from mem20shopz import fresh

    amounts = {"pack": 7499, "a": 4900, "b": 1499, "c": 2999}
    text = "{{sum:a+b+c}} of memory for {{price:pack}}, saves {{saves:pack:a+b+c}}"
    assert fresh.render(text, amounts) == "$93.98 of memory for $74.99, saves $18.99"
    amounts["a"] = 5900
    assert fresh.render(text, amounts).startswith("$103.98")


def test_unknown_token_or_sku_is_a_loud_error():
    from mem20shopz import fresh

    with pytest.raises(fresh.FreshError):
        fresh.render("{{price:nope}}", {})
    with pytest.raises(fresh.FreshError):
        fresh.render("{{bogus}}", {})


def test_catalog_copy_has_no_hardcoded_counts_or_bundle_prices():
    root = Path(__file__).resolve().parents[1]
    for rel in ("store-products.json", "mem20shopz/catalog-store.json",
                "mem20shopz/catalog.json"):
        text = (root / rel).read_text(encoding="utf-8")
        assert "602" not in text, rel
        for stale in ("$93.98", "$162.98", "$59.97", "$267", "$18.99",
                      "$33.98", "$10.97", "$68.00"):
            assert stale not in text, (rel, stale)


def test_store_catalog_api_renders_counts_and_bundles(client, monkeypatch):
    store_catalog = (
        Path(__file__).resolve().parents[1] / "mem20shopz" / "catalog-store.json"
    )
    monkeypatch.setenv("MEM20SHOP_CATALOG_PATH", str(store_catalog))
    pin = json.loads(
        (Path(__file__).resolve().parents[2] / "docs" / "surface.json").read_text()
    )
    body = client.get("/api/catalog").json()
    assert body["surface"]["tools"] == pin["tools"]
    assert body["surface"]["domains"] == pin["domains"]
    assert body["operator"]["name"] == "Sandy"
    skus = {s["id"]: s for g in body["groups"] for s in g["skus"]}
    assert f"{pin['tools']}-tool catalog across {pin['domains']} domains" in skus["mcp-starter"]["description"]
    assert "$93.98 of creative memory for $74.99" in skus["pack-creator"]["description"]
    assert "saves $18.99" in skus["pack-creator"]["features"][-1]
    assert skus["mcp-starter"]["docs_url"] == "https://docs.mem20.com/mcp-starter/"
    assert "{{" not in json.dumps(body)


def test_tier_ladder_prices_unchanged(client):
    body = client.get("/api/catalog").json()
    skus = {s["id"]: s for g in body["groups"] for s in g["skus"]}
    assert skus["team"]["amount_cents"] == 600_000
    assert skus["business"]["amount_cents"] == 1_800_000
    assert skus["scale"]["amount_cents"] == 3_600_000
    assert skus["enterprise"]["amount_cents"] == 8_000_000


def test_can_sell_requires_the_webhook_secret(client, monkeypatch, tmp_path):
    monkeypatch.delenv("STRIPE_WEBHOOK_SECRET", raising=False)
    monkeypatch.setattr(
        "mem20shopz.config.SECRETS_FILE", str(tmp_path / "absent.env")
    )
    body = client.get("/api/readiness").json()
    assert body["can_sell"] is False
    assert body["can_provision"] is False
    assert any("WEBHOOK" in reason for reason in body["blocking_reasons"])


def test_policy_numbers_come_from_server_constants(client):
    from mem20accountz import accounts, sessions

    body = client.get("/api/accounts/policy").json()
    assert body == {
        "max_failed_attempts": accounts.MAX_FAILED_ATTEMPTS,
        "lockout_seconds": accounts.LOCKOUT_SECONDS,
        "session_ttl_seconds": sessions.SESSION_TTL_SECONDS,
    }
    login = client.get("/login").text
    assert "15 minutes" not in login
    assert "30 days" not in login


def test_entitlements_render_fresh_and_carry_docs_url(client):
    body = client.get("/api/accounts/entitlements").json()
    assert body["count"] == 46
    by_id = {e["id"]: e for e in body["entitlements"]}
    pin = json.loads(
        (Path(__file__).resolve().parents[2] / "docs" / "surface.json").read_text()
    )
    assert f"{pin['tools']}-tool catalog across {pin['domains']} domains" in by_id["mcp-starter"]["description"]
    assert by_id["team"]["docs_url"] == "https://docs.mem20.com/team/"
    assert "{{" not in json.dumps(body)


def test_entitlement_catalog_rereads_a_changed_file(tmp_path):
    from mem20accountz import entitlements

    shop = tmp_path / "catalog.json"
    store = tmp_path / "catalog-store.json"
    shop.write_text(json.dumps({"skus": [
        {"id": "a", "name": "A", "group": "g", "kind": "one_time",
         "amount_cents": 100, "description": "first"},
    ]}))
    store.write_text(json.dumps({"skus": []}))
    # Exercise the cached (default-path) branch against throwaway files.
    from mem20accountz import estate

    original = estate.default_catalog_paths
    estate.default_catalog_paths = lambda: [str(shop), str(store)]
    try:
        entitlements.reset_cache()
        assert entitlements.load_catalog()[0].description == "first"
        shop.write_text(json.dumps({"skus": [
            {"id": "a", "name": "A", "group": "g", "kind": "one_time",
             "amount_cents": 200, "description": "second, longer"},
        ]}))
        os.utime(shop, None)
        fresh_items = entitlements.load_catalog()
        assert fresh_items[0].description == "second, longer"
        assert fresh_items[0].amount_cents == 200
    finally:
        estate.default_catalog_paths = original
        entitlements.reset_cache()
