"""Fresh rendering: every count, price and link the shops publish is
rendered at request time from its source of truth, never copied into prose.

Sources of truth, re-read on every call (no process-lifetime cache, so a
changed file is live on the next request without a restart):

* Tool/domain counts — ``docs/surface.json`` in the estate root, generated
  from the live MCP ``tools/list`` response by ``scripts/surface_manifest.py``
  and drift-gated in CI. Override with ``MEM20SHOP_SURFACE_PATH``.
* Prices — the catalog files themselves (``catalog.json`` /
  ``catalog-store.json``). Bundle copy uses tokens (below) so a component
  price change rewrites the bundle arithmetic everywhere it appears.
* Operator/gates — ``operator.json`` beside this module.
* Documentation links — ``MEM20SHOP_DOCS_BASE`` (default
  ``https://docs.mem20.com``) plus the SKU id.

Catalog copy tokens, substituted by :func:`render`:

* ``{{tools}}`` / ``{{domains}}`` — live surface counts. When the surface
  file is unavailable the token renders as ``live-counted``: an honest
  absence, never a remembered number.
* ``{{price:<sku-id>}}`` — that SKU's catalog amount, e.g. ``$74.99``.
* ``{{sum:<sku-id>+<sku-id>...}}`` — the summed catalog amounts.
* ``{{saves:<bundle-id>:<sku-id>+<sku-id>...}}`` — sum minus bundle price.

An unknown token or SKU is a catalog authoring error and raises
:class:`FreshError` rather than publishing a guess.
"""

from __future__ import annotations

import json
import os
import re
from pathlib import Path
from typing import Any

_TOKEN = re.compile(r"\{\{([^{}]+)\}\}")
_PACKAGE_DIR = Path(__file__).resolve().parent
# mem20shopz/mem20shopz/fresh.py -> estate root is two levels up
# (/opt/mem20 on jnet1, the repo root in a checkout).
_ESTATE_ROOT = _PACKAGE_DIR.parents[1]


class FreshError(ValueError):
    """Catalog copy references a count or price that cannot be resolved."""


def surface_path() -> Path:
    override = (os.environ.get("MEM20SHOP_SURFACE_PATH") or "").strip()
    if override:
        return Path(override)
    return _ESTATE_ROOT / "docs" / "surface.json"


def surface_counts() -> dict[str, Any] | None:
    """The live tool/domain counts, or None when the pin is unavailable."""
    try:
        raw = json.loads(surface_path().read_text(encoding="utf-8"))
    except (OSError, ValueError):
        return None
    tools, domains = raw.get("tools"), raw.get("domains")
    if not isinstance(tools, int) or not isinstance(domains, int):
        return None
    if tools <= 0 or domains <= 0:
        return None
    return {
        "tools": tools,
        "domains": domains,
        "source": "docs/surface.json (generated from the live MCP tools/list)",
    }


def operator() -> dict[str, Any]:
    """Who runs the shops and which decisions stay with Jesse.

    Read from ``operator.json`` on every call so the published line tracks
    the file, not a copy of it in code or HTML.
    """
    try:
        raw = json.loads((_PACKAGE_DIR / "operator.json").read_text(encoding="utf-8"))
    except (OSError, ValueError):
        return {}
    return raw if isinstance(raw, dict) else {}


def docs_url(sku_id: str) -> str:
    base = (os.environ.get("MEM20SHOP_DOCS_BASE") or "https://docs.mem20.com").strip()
    return f"{base.rstrip('/')}/{sku_id}/"


def money(cents: int) -> str:
    """``$74.99``, and ``$129`` rather than ``$129.00`` in running prose."""
    text = f"${cents / 100:,.2f}"
    return text.removesuffix(".00")


def _amount(amounts: dict[str, int | None], sku_id: str) -> int:
    if sku_id not in amounts:
        raise FreshError(f"catalog copy references unknown SKU {sku_id!r}")
    cents = amounts[sku_id]
    if not isinstance(cents, int) or cents <= 0:
        raise FreshError(f"catalog copy prices unconfigured SKU {sku_id!r}")
    return cents


def render(text: str, amounts: dict[str, int | None]) -> str:
    """Substitute fresh tokens in catalog copy from live source data."""
    if "{{" not in text:
        return text
    counts = surface_counts()

    def substitute(match: re.Match[str]) -> str:
        token = match.group(1).strip()
        if token in ("tools", "domains"):
            return str(counts[token]) if counts else "live-counted"
        kind, _, rest = token.partition(":")
        if kind == "price" and rest:
            return money(_amount(amounts, rest))
        if kind == "sum" and rest:
            return money(sum(_amount(amounts, s) for s in rest.split("+")))
        if kind == "saves" and rest:
            bundle, _, members = rest.partition(":")
            if bundle and members:
                saved = sum(_amount(amounts, s) for s in members.split("+"))
                return money(saved - _amount(amounts, bundle))
        raise FreshError(f"unknown fresh token {{{{{token}}}}} in catalog copy")

    return _TOKEN.sub(substitute, text)
