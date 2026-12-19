"""Sync the main shop's Stripe product descriptions from catalog.json.

The shop page is the primary surface, but Stripe Checkout shows the product
description too, so the two must agree. This script is description-only: it
never creates products or prices and never touches amounts. For each SKU in
mem20shopz/catalog.json that has a price_id, it retrieves the price, finds its
product, and updates the product's description when it differs from the
catalog. Idempotent — re-running changes nothing when they already match.

Run ON jnet1, where the shop's Stripe secret already lives in
/opt/mem20/secrets/.env. The key is never printed and never leaves that
machine.

Usage:
    python3 scripts/sync-shop-descriptions.py [--catalog PATH]
"""

from __future__ import annotations

import argparse
import json
import os
import sys
from pathlib import Path

HERE = Path(__file__).resolve().parent
REPO_SHOP = HERE.parent
DEFAULT_CATALOG = REPO_SHOP / "mem20shopz" / "catalog.json"
SECRETS_FILE = Path("/opt/mem20/secrets/.env")


def _read_secret_key() -> str:
    key = (os.environ.get("STRIPE_SECRET_KEY") or "").strip()
    if key:
        return key
    try:
        for line in SECRETS_FILE.read_text(encoding="utf-8").splitlines():
            line = line.strip()
            if not line or line.startswith("#") or "=" not in line:
                continue
            name, _, value = line.partition("=")
            if name.strip() == "STRIPE_SECRET_KEY":
                return value.strip().strip('"').strip("'")
    except OSError:
        pass
    return ""


def main() -> int:
    parser = argparse.ArgumentParser()
    parser.add_argument("--catalog", type=Path, default=DEFAULT_CATALOG)
    args = parser.parse_args()

    key = _read_secret_key()
    if not key:
        print("no Stripe secret key found (STRIPE_SECRET_KEY or /opt/mem20/secrets/.env)")
        return 1

    try:
        import stripe
    except ImportError:
        print("stripe-python is not installed in this environment")
        return 1

    client = stripe.StripeClient(key)
    catalog = json.loads(args.catalog.read_text(encoding="utf-8"))
    # Render fresh tokens (counts, bundle arithmetic) before syncing, so
    # Stripe checkout copy matches what the shop serves today.
    sys.path.insert(0, str(REPO_SHOP))
    from mem20shopz import fresh

    amounts = {s["id"]: s.get("amount_cents") for s in catalog["skus"]}
    updated = 0
    checked = 0
    for sku in catalog["skus"]:
        price_id = (sku.get("price_id") or "").strip()
        if not price_id:
            continue
        price = client.v1.prices.retrieve(price_id)
        product = client.v1.products.retrieve(price.product)
        checked += 1
        rendered = fresh.render(sku["description"], amounts)
        if (product.description or "") != rendered:
            client.v1.products.update(product.id, {"description": rendered})
            print(f"updated {sku['id']}: {product.id}")
            updated += 1
    print(f"checked {checked} priced SKUs, updated {updated} descriptions")
    return 0


if __name__ == "__main__":
    sys.exit(main())
