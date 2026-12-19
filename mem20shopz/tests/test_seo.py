"""SEO surface tests: the sitemap and robots each shop serves.

A sitemap may only list URLs on its own host, so each shop instance
serves its own one-URL sitemap (the storefront is a single page; the
catalog is rendered by JavaScript, not separate URLs). The public base
must never be a loopback address: the main shop's unit used to carry
MEM20SHOP_PUBLIC_URL=http://127.0.0.1:8891, which would have put a
localhost URL in front of every crawler.
"""

from __future__ import annotations

import sys
import xml.etree.ElementTree as ET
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


def _locs(body: str) -> list[str]:
    root = ET.fromstring(body)
    ns = {"s": "http://www.sitemaps.org/schemas/sitemap/0.9"}
    return [el.text or "" for el in root.findall("s:url/s:loc", ns)]


def test_sitemap_uses_the_configured_public_url(client, monkeypatch):
    monkeypatch.setenv("MEM20SHOP_PUBLIC_URL", "https://shop.mem20.com")
    res = client.get("/sitemap.xml")
    assert res.status_code == 200
    assert "application/xml" in res.headers["content-type"]
    assert _locs(res.text) == ["https://shop.mem20.com/", "https://shop.mem20.com/login"]


def test_sitemap_never_emits_a_loopback_url(client, monkeypatch):
    monkeypatch.setenv("MEM20SHOP_PUBLIC_URL", "http://127.0.0.1:8891")
    res = client.get("/sitemap.xml")
    assert res.status_code == 200
    locs = _locs(res.text)
    assert len(locs) == 2
    assert all("127.0.0.1" not in loc for loc in locs)
    assert locs[0].endswith("/")


def test_robots_names_the_sitemap(client, monkeypatch):
    monkeypatch.setenv("MEM20SHOP_PUBLIC_URL", "https://store.mem20.com")
    res = client.get("/robots.txt")
    assert res.status_code == 200
    assert "User-agent: *" in res.text
    assert "Sitemap: https://store.mem20.com/sitemap.xml" in res.text
