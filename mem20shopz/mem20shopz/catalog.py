"""The shop catalog: groups, one-time and subscription pricing.

Prices are data, and this module treats unpriced data as a hard error rather
than a zero. A SKU with no configured amount cannot be bought, and the storefront
says so instead of quietly selling something for the wrong number.

Each SKU carries a ``price_id`` - the Stripe Price it bills against. Until a real
Stripe Price exists, the SKU stays unconfigured: it renders with its name and
description, and checkout refuses it with a reason.
"""

from __future__ import annotations

import json
import os
from dataclasses import dataclass, field
from pathlib import Path
from typing import Any

from . import fresh

CURRENCY = "usd"
# The storefront reads its catalog from here, unless MEM20SHOP_CATALOG_PATH
# points at another file. That is how the second shop (store.mem20.com) runs
# the same code with its own catalog: same package, different catalog file.
CATALOG_PATH = Path(__file__).with_name("catalog.json")


def catalog_path() -> Path:
    """The catalog file, resolved per call so a changed environment or a
    regenerated catalog is picked up without a restart."""
    override = (os.environ.get("MEM20SHOP_CATALOG_PATH") or "").strip()
    return Path(override) if override else CATALOG_PATH

ONE_TIME = "one_time"
SUBSCRIPTION = "subscription"

# The six catalog groups. Display-only metadata; the sellable items live under
# "skus" in catalog.json. The "tiers" group holds the four annual plans of the
# documented v3 house ladder (see docs/pricing/PRICING_DECISION_2026-11-25.md);
# the other five groups are a-la-carte services, priced only when a real price
# for them is documented.
GROUPS = (
    {"id": "foundations", "title": "Foundations", "blurb": "Ship your first mem20 service."},
    {"id": "operations", "title": "Operations", "blurb": "Run and observe it in production."},
    {"id": "intelligence", "title": "Intelligence", "blurb": "Memory, cognition and agents."},
    {"id": "creative", "title": "Creative", "blurb": "3D, game and generative pipelines."},
    {"id": "support", "title": "Support", "blurb": "Hands-on help from the people who built it."},
    {"id": "tiers", "title": "Annual Plans", "blurb": "The documented tier ladder, priced as published."},
)


class CatalogError(ValueError):
    """The catalog on disk does not make sense."""


@dataclass(frozen=True)
class Sku:
    id: str
    group: str
    name: str
    description: str
    kind: str = ONE_TIME
    price_id: str = ""
    amount_cents: int | None = None
    tier: str = ""
    features: tuple[str, ...] = field(default_factory=tuple)

    @property
    def configured(self) -> bool:
        """Sellable only with both a Stripe Price and a real amount.

        Both are required. A price id with no amount would bill the wrong figure,
        and an amount with no price id cannot be charged at all.
        """
        return bool(self.price_id) and isinstance(self.amount_cents, int) and self.amount_cents > 0

    def price_label(self) -> str:
        if not self.configured:
            return "price not set"
        amount = self.amount_cents or 0
        if self.kind == SUBSCRIPTION:
            return f"${amount / 100:,.2f}/mo"
        return f"${amount / 100:,.2f}"

    def unconfigured_reason(self) -> str:
        if not self.price_id:
            return "no Stripe Price is linked to this SKU yet"
        if not isinstance(self.amount_cents, int) or self.amount_cents <= 0:
            return "no price amount is configured for this SKU"
        return ""

    def as_dict(
        self, amounts: dict[str, int | None] | None = None
    ) -> dict[str, Any]:
        # Copy is rendered fresh: counts from docs/surface.json, bundle
        # arithmetic from the catalog amounts themselves (see fresh.py).
        amounts = amounts if amounts is not None else {self.id: self.amount_cents}
        return {
            "id": self.id,
            "group": self.group,
            "tier": self.tier,
            "name": self.name,
            "description": fresh.render(self.description, amounts),
            "docs_url": fresh.docs_url(self.id),
            "kind": self.kind,
            "price_id": self.price_id,
            "amount_cents": self.amount_cents,
            "currency": CURRENCY,
            "configured": self.configured,
            "price_label": self.price_label(),
            "unconfigured_reason": self.unconfigured_reason(),
            "features": [fresh.render(f, amounts) for f in self.features],
        }


def _load_raw() -> dict[str, Any]:
    path = catalog_path()
    if not path.exists():
        return {}
    try:
        raw = json.loads(path.read_text(encoding="utf-8"))
    except json.JSONDecodeError as exc:
        raise CatalogError(f"{path} is not valid JSON: {exc}") from exc
    if not isinstance(raw, dict):
        raise CatalogError(f"{path} must hold a JSON object")
    return raw


def load_groups() -> list[dict[str, Any]]:
    """The catalog's groups: the file's own "groups" when it declares them,
    otherwise the six default groups below.

    A catalog that declares groups owns its grouping (store.mem20.com does);
    a catalog without the key keeps the original six, so the main shop's
    catalog.json needs no change.
    """
    raw = _load_raw()
    declared = raw.get("groups")
    if not declared:
        return [dict(g) for g in GROUPS]
    seen: set[str] = set()
    out: list[dict[str, Any]] = []
    for entry in declared:
        if not isinstance(entry, dict) or not entry.get("id") or not entry.get("title"):
            raise CatalogError(f"group {entry!r} needs an id and a title")
        if entry["id"] in seen:
            raise CatalogError(f"duplicate group {entry['id']!r}")
        seen.add(entry["id"])
        out.append(
            {"id": entry["id"], "title": entry["title"], "blurb": entry.get("blurb", "")}
        )
    return out


def _load() -> list[Sku]:
    raw = _load_raw()
    known = {g["id"] for g in load_groups()}
    skus: list[Sku] = []
    for entry in raw.get("skus", []):
        missing = [f for f in ("id", "group", "name") if not entry.get(f)]
        if missing:
            raise CatalogError(f"SKU {entry!r} is missing {', '.join(missing)}")
        if entry["group"] not in known:
            raise CatalogError(f"SKU {entry['id']!r} has unknown group {entry['group']!r}")
        kind = entry.get("kind", ONE_TIME)
        if kind not in (ONE_TIME, SUBSCRIPTION):
            raise CatalogError(f"SKU {entry['id']!r} has unknown kind {kind!r}")
        amount = entry.get("amount_cents")
        if amount is not None and not isinstance(amount, int):
            raise CatalogError(f"SKU {entry['id']!r} amount_cents must be an integer")
        skus.append(
            Sku(
                id=entry["id"],
                group=entry["group"],
                name=entry["name"],
                description=entry.get("description", ""),
                kind=kind,
                price_id=entry.get("price_id", "") or "",
                amount_cents=amount,
                tier=entry.get("tier", "") or "",
                features=tuple(entry.get("features", [])),
            )
        )
    return skus


def all_skus() -> list[Sku]:
    return sorted(_load(), key=lambda s: (s.group, s.id))


def get_sku(sku_id: str) -> Sku | None:
    return next((s for s in all_skus() if s.id == sku_id), None)


def get_sku_by_price(price_id: str) -> Sku | None:
    """The SKU billed by this Stripe Price, or None.

    Invoice and subscription events carry price ids, not SKU ids, so the
    subscription lifecycle resolves what was bought this way. A price id
    that matches no SKU in this shop's catalog is None, not a guess — the
    other shop's prices legitimately do not resolve here.
    """
    if not price_id:
        return None
    return next((s for s in all_skus() if s.price_id == price_id), None)


def groups() -> list[dict[str, Any]]:
    """The catalog's groups, each with its SKUs and how many are actually sellable."""
    skus = all_skus()
    amounts = {s.id: s.amount_cents for s in skus}
    out: list[dict[str, Any]] = []
    for group in load_groups():
        members = [s for s in skus if s.group == group["id"]]
        out.append(
            {
                **group,
                "skus": [s.as_dict(amounts) for s in members],
                "count": len(members),
                "configured_count": sum(1 for s in members if s.configured),
            }
        )
    return out


def is_configured() -> bool:
    """True when at least one SKU is genuinely sellable."""
    return any(s.configured for s in all_skus())


def summary() -> dict[str, Any]:
    skus = all_skus()
    return {
        "currency": CURRENCY,
        "groups": len(load_groups()),
        "skus": len(skus),
        "configured": sum(1 for s in skus if s.configured),
        "unconfigured": sum(1 for s in skus if not s.configured),
        "subscriptions": sum(1 for s in skus if s.kind == SUBSCRIPTION),
        "sellable": is_configured(),
    }
