"""The second shop (store.mem20.com): its catalog definitions, its catalog
file override, its branding, and the checkout contract the Buy button relies
on (POST with a sku_id — a GET answers 405, which is what the old button did).
"""

from __future__ import annotations

import json
import sys
from pathlib import Path
from types import SimpleNamespace

import pytest

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))

STORE_PRODUCTS = Path(__file__).resolve().parents[1] / "store-products.json"


@pytest.fixture(autouse=True)
def shop_env(monkeypatch, tmp_path):
    monkeypatch.setenv("STRIPE_SECRET_KEY", "sk_test_placeholder")
    monkeypatch.setenv("STRIPE_PUBLISHABLE_KEY", "pk_test_placeholder")
    monkeypatch.setenv("STRIPE_WEBHOOK_SECRET", "whsec_test")
    monkeypatch.delenv("STRIPE_MODE", raising=False)
    monkeypatch.delenv("MEM20SHOP_CATALOG_PATH", raising=False)
    monkeypatch.delenv("MEM20SHOP_BRAND", raising=False)
    monkeypatch.delenv("MEM20SHOP_TITLE", raising=False)
    monkeypatch.delenv("MEM20SHOP_HERO_TITLE", raising=False)
    monkeypatch.delenv("MEM20SHOP_HERO_LEDE", raising=False)
    monkeypatch.delenv("MEM20SHOP_META", raising=False)
    monkeypatch.setattr("mem20shopz.config.SECRETS_FILE", str(tmp_path / "absent.env"))

    from mem20shopz import app, events

    app._store = events.EventStore(str(tmp_path / "e.sqlite3"))
    return app


@pytest.fixture()
def client(shop_env):
    from fastapi.testclient import TestClient

    return TestClient(shop_env.app)


# --- the store catalog definitions ----------------------------------------


def _definitions():
    return json.loads(STORE_PRODUCTS.read_text(encoding="utf-8"))


def test_store_definitions_expand_what_each_product_offers():
    """Every store product says what the buyer actually gets: a description
    of at least two sentences and at least four 'What you get' features. The
    storefront renders the features, so a thin entry would be a thin card."""
    for sku in _definitions()["skus"]:
        assert len(sku["description"]) >= 100, sku["id"]
        assert len(sku["features"]) >= 4, sku["id"]


def test_store_definitions_have_27_products_in_the_price_band():
    data = _definitions()
    skus = data["skus"]
    assert len(skus) == 27
    assert len({s["id"] for s in skus}) == 27
    for sku in skus:
        assert 1499 <= sku["amount_cents"] <= 19900, sku["id"]
        assert sku["kind"] in {"one_time", "subscription"}
        assert sku["features"], sku["id"]
    assert {s["id"] for s in skus if s["kind"] == "subscription"} == {
        "team-agent",
        "hosted-personal",
    }


def test_store_definitions_have_four_packages_and_a_hosted_option():
    data = _definitions()
    by_group = {}
    for sku in data["skus"]:
        by_group.setdefault(sku["group"], []).append(sku)
    assert len(by_group["packages"]) == 4
    assert len(by_group["hosted"]) == 1
    assert by_group["hosted"][0]["id"] == "hosted-personal"
    assert {g["id"] for g in data["groups"]} == {
        "personal", "developers", "teams", "creative", "packages", "hosted",
    }
    for sku in data["skus"]:
        assert sku["group"] in {g["id"] for g in data["groups"]}


def test_store_bundles_are_genuinely_cheaper_than_their_members():
    data = _definitions()
    by_id = {s["id"]: s for s in data["skus"]}
    members = {
        "pack-solo": ["personal-vault", "journal-memory", "reading-memory"],
        "pack-developer": ["mcp-starter", "code-memory", "agent-template-pack", "prompt-pack"],
        "pack-team": ["team-namespace", "team-onboarding", "team-graph"],
        "pack-creator": ["kiln-starter", "zcorps-comics", "photo-memory"],
    }
    for pack_id, member_ids in members.items():
        total = sum(by_id[m]["amount_cents"] for m in member_ids)
        assert by_id[pack_id]["amount_cents"] < total, pack_id
        for member_id in member_ids:
            assert by_id[member_id]["name"] in by_id[pack_id]["features"], (pack_id, member_id)


def test_generated_store_catalog_matches_its_definitions():
    """catalog-store.json is generated from store-products.json by
    scripts/create-store-prices.py: same SKUs, same amounts, real price_ids."""
    generated_path = Path(__file__).resolve().parents[1] / "mem20shopz" / "catalog-store.json"
    if not generated_path.exists():
        pytest.skip("catalog-store.json is generated when the store prices are created")
    generated = json.loads(generated_path.read_text(encoding="utf-8"))
    definitions = _definitions()
    by_id = {s["id"]: s for s in generated["skus"]}
    assert len(generated["skus"]) == len(definitions["skus"]) == 27
    assert [g["id"] for g in generated["groups"]] == [g["id"] for g in definitions["groups"]]
    for sku in definitions["skus"]:
        made = by_id[sku["id"]]
        assert made["price_id"].startswith("price_"), sku["id"]
        assert made["amount_cents"] == sku["amount_cents"], sku["id"]
        assert made["kind"] == sku["kind"], sku["id"]


# --- catalog file override + declared groups -------------------------------


def _write_catalog(tmp_path, payload):
    path = tmp_path / "catalog-store.json"
    path.write_text(json.dumps(payload), encoding="utf-8")
    return path


def test_catalog_path_env_overrides_the_catalog_file(tmp_path, monkeypatch):
    from mem20shopz import catalog

    path = _write_catalog(
        tmp_path,
        {
            "groups": [{"id": "tiny", "title": "Tiny", "blurb": "A tiny shop."}],
            "skus": [
                {
                    "id": "one",
                    "group": "tiny",
                    "name": "One",
                    "description": "Just one.",
                    "kind": "one_time",
                    "price_id": "price_1",
                    "amount_cents": 1499,
                    "features": ["one thing"],
                }
            ],
        },
    )
    monkeypatch.setattr(catalog, "CATALOG_PATH", path)
    groups = catalog.groups()
    assert [g["id"] for g in groups] == ["tiny"]
    assert groups[0]["skus"][0]["id"] == "one"
    assert catalog.summary() == {
        "currency": "usd",
        "groups": 1,
        "skus": 1,
        "configured": 1,
        "unconfigured": 0,
        "subscriptions": 0,
        "sellable": True,
    }


def test_catalog_rejects_a_declared_group_without_a_title(tmp_path, monkeypatch):
    from mem20shopz import catalog

    path = _write_catalog(tmp_path, {"groups": [{"id": "tiny"}], "skus": []})
    monkeypatch.setattr(catalog, "CATALOG_PATH", path)
    with pytest.raises(catalog.CatalogError):
        catalog.load_groups()


def test_catalog_rejects_a_duplicate_declared_group(tmp_path, monkeypatch):
    from mem20shopz import catalog

    path = _write_catalog(
        tmp_path,
        {
            "groups": [
                {"id": "tiny", "title": "Tiny"},
                {"id": "tiny", "title": "Tiny again"},
            ],
            "skus": [],
        },
    )
    monkeypatch.setattr(catalog, "CATALOG_PATH", path)
    with pytest.raises(catalog.CatalogError):
        catalog.load_groups()


# --- storefront branding ----------------------------------------------------


def test_storefront_renders_the_main_shop_brand_by_default(client):
    response = client.get("/")
    assert response.status_code == 200
    assert 'mem20<span class="brand-dim">.shop</span>' in response.text
    assert "<title>mem20 shop</title>" in response.text
    assert "A working agent fleet" in response.text


def test_storefront_links_to_the_sister_shop_by_default(client):
    """The main shop points at the store, so a small buyer finds it."""
    response = client.get("/")
    assert response.status_code == 200
    assert "https://store.mem20.com" in response.text
    assert "For individuals and small teams" in response.text


def test_storefront_links_back_to_the_main_shop_from_the_environment(
    client, monkeypatch
):
    """The store points back at the main shop, so a company finds it."""
    monkeypatch.setenv("MEM20SHOP_SISTER_URL", "https://shop.mem20.com")
    monkeypatch.setenv("MEM20SHOP_SISTER_LABEL", "For companies and corps ↗")
    response = client.get("/")
    assert response.status_code == 200
    assert "https://shop.mem20.com" in response.text
    assert "For companies and corps" in response.text


def test_storefront_renders_the_store_brand_from_the_environment(client, monkeypatch):
    monkeypatch.setenv("MEM20SHOP_BRAND", "mem20.store")
    monkeypatch.setenv("MEM20SHOP_TITLE", "mem20 store")
    monkeypatch.setenv(
        "MEM20SHOP_HERO_TITLE",
        'Memory that remembers you, <span class="grad">not just your company.</span>',
    )
    monkeypatch.setenv(
        "MEM20SHOP_HERO_LEDE",
        "Every product here is real mem20 memory, priced for one person or a small team.",
    )
    response = client.get("/")
    assert response.status_code == 200
    assert 'mem20<span class="brand-dim">.store</span>' in response.text
    assert "<title>mem20 store</title>" in response.text
    assert "Memory that remembers you" in response.text
    assert "A working agent fleet" not in response.text


# --- the checkout contract the Buy button relies on ------------------------


def test_checkout_get_is_not_a_route(client):
    """The Buy button must POST with a sku_id: a GET answers 405."""
    assert client.get("/api/checkout").status_code == 405


def test_checkout_post_creates_a_session_for_a_configured_sku(client, monkeypatch):
    from mem20shopz import checkout

    created = {}

    def fake_create(payload):
        created.update(payload)
        return SimpleNamespace(id="cs_test_123", url="https://checkout.stripe.com/pay/cs_test_123")

    fake = SimpleNamespace(checkout=SimpleNamespace(sessions=SimpleNamespace(create=fake_create)))
    monkeypatch.setattr(checkout, "_client", lambda: fake)
    response = client.post(
        "/api/checkout",
        json={"sku_id": "team", "base_url": "https://store.mem20.com"},
    )
    assert response.status_code == 200
    body = response.json()
    assert body["url"] == "https://checkout.stripe.com/pay/cs_test_123"
    assert body["sku_id"] == "team"
    assert created["line_items"] == [{"price": "price_1UfvTjHgWvC5wL6JxxeNkxFH", "quantity": 1}]
    assert created["success_url"] == "https://store.mem20.com/checkout/success"
    assert created["metadata"] == {"sku_id": "team", "sku_kind": "one_time"}
