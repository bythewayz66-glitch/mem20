"""The entitlement catalog, derived from the real shop catalogs.

Every sellable SKU in the main shop (``catalog.json``) and the store
(``catalog-store.json``) is one entitlement, identified by the SKU id itself.
There is no separate entitlement list to drift: when a product is added to a
catalog it becomes grantable, and when a SKU disappears its entitlement stops
being listed. A SKU id that appears in both catalogs with different names is
a hard error — one id must mean one thing, or a grant would be ambiguous.

The catalog is cached against the files' (mtime, size) signature and
re-read whenever either catalog changes on disk, so a regenerated catalog
is live without a restart.
"""

from __future__ import annotations

import json
import os
from dataclasses import dataclass

from . import estate


class CatalogError(ValueError):
    """The entitlement catalog cannot be built from the shop catalogs."""


@dataclass(frozen=True)
class Entitlement:
    id: str
    name: str
    source: str  # "shop" (catalog.json) or "store" (catalog-store.json)
    group: str
    kind: str  # "one_time" or "subscription"
    amount_cents: int | None
    description: str

    def as_dict(self) -> dict[str, object]:
        return {
            "id": self.id,
            "name": self.name,
            "source": self.source,
            "group": self.group,
            "kind": self.kind,
            "amount_cents": self.amount_cents,
            "description": self.description,
        }


_CACHED: list[Entitlement] | None = None
_CACHED_SIGNATURE: tuple | None = None


def _load_one(path: str, source: str) -> list[Entitlement]:
    if not os.path.isfile(path):
        raise CatalogError(f"entitlement catalog file is missing: {path}")
    try:
        with open(path, encoding="utf-8") as handle:
            raw = json.load(handle)
    except (OSError, ValueError) as exc:
        raise CatalogError(f"{path} cannot be read as JSON: {exc}") from exc
    if not isinstance(raw, dict) or not isinstance(raw.get("skus"), list):
        raise CatalogError(f"{path} does not hold a catalog object with 'skus'")
    out: list[Entitlement] = []
    for entry in raw["skus"]:
        if not isinstance(entry, dict) or not entry.get("id") or not entry.get("name"):
            raise CatalogError(f"SKU {entry!r} in {path} needs an id and a name")
        out.append(
            Entitlement(
                id=str(entry["id"]),
                name=str(entry["name"]),
                source=source,
                group=str(entry.get("group", "")),
                kind=str(entry.get("kind", "one_time")),
                amount_cents=entry.get("amount_cents"),
                description=str(entry.get("description", "")),
            )
        )
    return out


def load_catalog(catalog_paths: list[str] | None = None) -> list[Entitlement]:
    """All entitlements from the shop and store catalogs, sorted by id."""
    global _CACHED, _CACHED_SIGNATURE
    global _CACHED
    if catalog_paths is None:
        paths = estate.default_catalog_paths()
        signature = tuple(
            (path, os.stat(path).st_mtime_ns, os.stat(path).st_size)
            if os.path.isfile(path)
            else (path, None, None)
            for path in paths
        )
        if _CACHED is not None and signature == _CACHED_SIGNATURE:
            return list(_CACHED)
        sources = ["shop", "store"]
        if len(paths) != 2:
            raise CatalogError(
                "expected exactly two catalog paths (shop and store); "
                f"got {len(paths)}"
            )
    else:
        paths = catalog_paths
        sources = ["shop" if "catalog-store" not in p else "store" for p in paths]
    seen: dict[str, Entitlement] = {}
    for path, source in zip(paths, sources):
        for item in _load_one(path, source):
            if item.id in seen and seen[item.id].name != item.name:
                raise CatalogError(
                    f"entitlement id {item.id!r} means {seen[item.id].name!r} "
                    f"in one catalog and {item.name!r} in another"
                )
            seen.setdefault(item.id, item)
    result = [seen[key] for key in sorted(seen)]
    if catalog_paths is None:
        _CACHED = result
        _CACHED_SIGNATURE = signature
    return list(result)


def reset_cache() -> None:
    global _CACHED, _CACHED_SIGNATURE
    _CACHED = None
    _CACHED_SIGNATURE = None


def all_entitlement_ids(catalog_paths: list[str] | None = None) -> list[str]:
    return [e.id for e in load_catalog(catalog_paths)]


def is_known(entitlement_id: str, catalog_paths: list[str] | None = None) -> bool:
    return entitlement_id in {e.id for e in load_catalog(catalog_paths)}
