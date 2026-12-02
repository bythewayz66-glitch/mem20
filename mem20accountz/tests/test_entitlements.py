"""The entitlement catalog is the real shop + store catalogs, nothing else."""

from __future__ import annotations

import json
import os

import pytest

from mem20accountz import entitlements


@pytest.fixture(autouse=True)
def _fresh_cache():
    entitlements.reset_cache()
    yield
    entitlements.reset_cache()


def test_catalog_holds_every_shop_and_store_sku():
    items = entitlements.load_catalog()
    assert len(items) == 46
    by_source = {}
    for item in items:
        by_source.setdefault(item.source, []).append(item.id)
    assert len(by_source["shop"]) == 19
    assert len(by_source["store"]) == 27


def test_every_sku_id_is_unique_and_known():
    items = entitlements.load_catalog()
    ids = [item.id for item in items]
    assert len(set(ids)) == len(ids)
    for sku_id in ("team", "business", "scale", "enterprise", "hosted-personal",
                   "hosting-monthly", "personal-vault", "pack-team"):
        assert entitlements.is_known(sku_id)
    assert not entitlements.is_known("no-such-sku")


def test_catalog_matches_the_catalog_files_on_disk():
    from mem20accountz import estate

    items = {e.id: e for e in entitlements.load_catalog()}
    for rel in ("mem20shopz/mem20shopz/catalog.json",
                "mem20shopz/mem20shopz/catalog-store.json"):
        raw = json.load(open(os.path.join(estate.ESTATE_ROOT, rel), encoding="utf-8"))
        for sku in raw["skus"]:
            assert items[sku["id"]].name == sku["name"]
            assert items[sku["id"]].amount_cents == sku["amount_cents"]


def test_missing_catalog_file_fails_closed(tmp_path):
    with pytest.raises(entitlements.CatalogError):
        entitlements.load_catalog([str(tmp_path / "nope.json")])


def test_duplicate_id_with_a_different_name_fails_closed(tmp_path):
    first = tmp_path / "a.json"
    second = tmp_path / "b.json"
    first.write_text(json.dumps({"skus": [{"id": "dup", "name": "One"}]}))
    second.write_text(json.dumps({"skus": [{"id": "dup", "name": "Two"}]}))
    with pytest.raises(entitlements.CatalogError):
        entitlements.load_catalog([str(first), str(second)])
