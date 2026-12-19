"""Create the store.mem20.com Stripe Products and Prices, idempotently.

Reads mem20shopz/store-products.json (the human source of truth), creates a
Stripe Product and Price for each SKU in the shop's Stripe account, and writes
mem20shopz/catalog-store.json with the real price_ids filled in.

Run ON jnet1, where the shop's Stripe secret already lives in
/opt/mem20/secrets/.env. The key is never printed, never written to a file,
and never leaves that machine. Only price ids (which the catalog publishes
anyway) are printed.

Idempotent: a Product is matched by name + metadata (store + sku_id); a Price
is matched by product + amount + billing interval. Re-running creates nothing
new, it just rewrites catalog-store.json from what Stripe already has.

Also ensures the store's webhook endpoint
(https://store.mem20.com/api/webhooks/stripe, checkout.session.completed). At
creation the signing secret is written straight into the store env file
(/opt/mem20/secrets/store.env, root-only) and never printed: Stripe shows it
once, and a printed secret would land in logs. If the endpoint already exists
this script says so and touches nothing, because Stripe cannot show the secret
again.

Usage:
    python3 scripts/create-store-prices.py [--products PATH] [--out PATH] [--env-out PATH]
"""

from __future__ import annotations

import argparse
import json
import os
import sys
from pathlib import Path

HERE = Path(__file__).resolve().parent
REPO_SHOP = HERE.parent
DEFAULT_PRODUCTS = REPO_SHOP / "store-products.json"
DEFAULT_OUT = REPO_SHOP / "mem20shopz" / "catalog-store.json"
SECRETS_FILE = Path("/opt/mem20/secrets/.env")
STORE = "store.mem20.com"
WEBHOOK_URL = "https://store.mem20.com/api/webhooks/stripe"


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


def main(argv: list[str] | None = None) -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--products", type=Path, default=DEFAULT_PRODUCTS)
    parser.add_argument("--out", type=Path, default=DEFAULT_OUT)
    parser.add_argument("--env-out", type=Path, default=Path("/opt/mem20/secrets/store.env"))
    args = parser.parse_args(argv)

    import stripe

    key = _read_secret_key()
    if not key:
        print("STRIPE_SECRET_KEY is not set and is not in /opt/mem20/secrets/.env; refusing.", file=sys.stderr)
        return 1
    live = key.startswith(("sk_live_", "rk_live_"))
    print(f"Stripe mode: {'live' if live else 'test'} (from the key prefix)")
    if not live:
        print("Refusing to create store prices against a test key.", file=sys.stderr)
        return 1

    definitions = json.loads(args.products.read_text(encoding="utf-8"))
    skus = definitions["skus"]
    # Catalog copy carries fresh tokens (counts, bundle arithmetic). Stripe
    # gets the rendered text; the written catalog keeps the tokens so the
    # shop re-renders from source data on every request.
    sys.path.insert(0, str(REPO_SHOP))
    from mem20shopz import fresh

    amounts = {s["id"]: s.get("amount_cents") for s in skus}
    groups = definitions["groups"]
    client = stripe.StripeClient(api_key=key)

    existing_products = list(client.v1.products.list({"limit": 100}).auto_paging_iter())
    by_key = {}
    for p in existing_products:
        # StripeObject metadata is not a dict: convert it before .get.
        meta = p.metadata.to_dict() if p.metadata else {}
        by_key[(p.name, meta.get("store"), meta.get("sku_id"))] = p

    out_skus = []
    created_products = 0
    created_prices = 0
    for sku in skus:
        rendered_description = fresh.render(sku["description"], amounts)
        match = by_key.get((sku["name"], STORE, sku["id"]))
        if match is None:
            product = client.v1.products.create(
                {
                    "name": sku["name"],
                    "description": rendered_description,
                    "metadata": {"store": STORE, "sku_id": sku["id"]},
                }
            )
            created_products += 1
            print(f"created product {sku['id']}: {product.id}")
        else:
            product = match
            print(f"reusing product {sku['id']}: {product.id}")
            # Keep Stripe's copy of the description honest: the catalog
            # definitions are the source of truth, and checkout shows it.
            if (product.description or "") != rendered_description:
                product = client.v1.products.update(
                    product.id, {"description": rendered_description}
                )
                print(f"updated description {sku['id']}")

        want_recurring = {"interval": "month"} if sku["kind"] == "subscription" else None
        price = None
        for candidate in client.v1.prices.list({"product": product.id, "limit": 100}).auto_paging_iter():
            candidate_recurring = (
                {"interval": candidate.recurring.interval} if candidate.recurring else None
            )
            if candidate.unit_amount == sku["amount_cents"] and candidate_recurring == want_recurring:
                price = candidate
                break
        if price is None:
            payload: dict = {
                "currency": "usd",
                "unit_amount": sku["amount_cents"],
                "product": product.id,
                "metadata": {"store": STORE, "sku_id": sku["id"]},
            }
            if want_recurring is not None:
                payload["recurring"] = want_recurring
            price = client.v1.prices.create(payload)
            created_prices += 1
            print(f"created price {sku['id']}: {price.id} (${sku['amount_cents'] / 100:,.2f})")
        else:
            print(f"reusing price {sku['id']}: {price.id}")

        out_skus.append({**sku, "price_id": price.id})

    webhook_secret = None
    webhook_status = "exists"
    for endpoint in client.v1.webhook_endpoints.list({"limit": 100}).auto_paging_iter():
        if endpoint.url == WEBHOOK_URL:
            break
    else:
        endpoint = client.v1.webhook_endpoints.create(
            {
                "url": WEBHOOK_URL,
                "enabled_events": ["checkout.session.completed"],
                "description": "store.mem20.com checkout webhook",
            }
        )
        webhook_status = "created"
        webhook_secret = endpoint.secret
        # The secret is shown once by Stripe and never printed: write it
        # straight to the store env file (root-only) and say only where.
        args.env_out.parent.mkdir(parents=True, exist_ok=True)
        existing = args.env_out.read_text(encoding="utf-8") if args.env_out.exists() else ""
        if "STRIPE_WEBHOOK_SECRET=" not in existing:
            with open(args.env_out, "a", encoding="utf-8") as handle:
                handle.write(f"STRIPE_WEBHOOK_SECRET={webhook_secret}\n")
            os.chmod(args.env_out, 0o600)
            print(f"webhook secret saved to {args.env_out} (not printed)")
        else:
            print(f"webhook secret NOT saved: {args.env_out} already has one; "
                  "rotate the endpoint in Stripe if it is not the new secret")

    catalog = {
        "_comment": [
            "store.mem20.com catalog. Generated by scripts/create-store-prices.py",
            "from store-products.json. Every SKU carries a real Stripe Price.",
            "Do not hand-edit price_ids: re-run the script instead.",
        ],
        "groups": groups,
        "skus": out_skus,
    }
    args.out.write_text(json.dumps(catalog, indent=2) + "\n", encoding="utf-8")
    print(f"wrote {args.out}: {len(out_skus)} SKUs, "
          f"{sum(1 for s in out_skus if s['kind'] == 'subscription')} subscriptions")
    print(f"products created: {created_products}, prices created: {created_prices}")
    print(f"webhook endpoint {WEBHOOK_URL}: {webhook_status}")
    return 0


if __name__ == "__main__":
    sys.exit(main())
