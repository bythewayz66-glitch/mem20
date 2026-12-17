"""Where the account store and the catalogs live.

The account store is estate state, not code: password hashes and entitlement
grants live under the estate store directory and must never be committed to
git. Resolution order, mirroring mem20muse.dreamz:

1. ``MEM20ACCOUNTZ_STORE_DIR`` — explicit override, used by tests and by any
   host that keeps its store somewhere unusual.
2. ``<estate>/store/accounts`` — the checkout this package lives in, when it
   looks like an estate (``llm.py`` at its root), otherwise the historical
   host path ``/opt/mem20``.
3. ``~/.mem20/store/accounts`` — last resort, for a lone checkout with no
   estate around it.

The entitlement catalog is read from the real shop catalogs, never from a
snapshot copied into this package: a copied list would drift the moment a
price changed, and an entitlement that no longer matches a sellable product
is a lie. ``MEM20ACCOUNTZ_CATALOGS`` overrides the paths (comma-separated);
otherwise the two catalog files shipped with mem20shopz are read from the
estate root.
"""

from __future__ import annotations

import os

ENV_STORE_DIR = "MEM20ACCOUNTZ_STORE_DIR"
ENV_ESTATE_ROOT = "MEM20ACCOUNTZ_ESTATE_ROOT"
ENV_CATALOGS = "MEM20ACCOUNTZ_CATALOGS"

STORE_DIR_NAME = "accounts"
ACCOUNTS_FILE = "accounts.json"
SESSION_SECRET_FILE = "session_secret"
LOCK_FILE = "accounts.lock"

SHOP_CATALOG = os.path.join("mem20shopz", "mem20shopz", "catalog.json")
STORE_CATALOG = os.path.join("mem20shopz", "mem20shopz", "catalog-store.json")


def _resolve_estate_root() -> str:
    override = os.environ.get(ENV_ESTATE_ROOT)
    if override:
        return override
    here = os.path.dirname(os.path.abspath(__file__))
    checkout = os.path.dirname(os.path.dirname(here))
    if os.path.isfile(os.path.join(checkout, "llm.py")):
        return checkout
    return "/opt/mem20" if os.path.isdir("/opt/mem20") else checkout


ESTATE_ROOT = _resolve_estate_root()


def default_store_dir() -> str:
    override = os.environ.get(ENV_STORE_DIR)
    if override:
        return override
    return os.path.join(ESTATE_ROOT, "store", STORE_DIR_NAME)


def resolve_store_dir(store_dir: str | None = None) -> str:
    if store_dir:
        return store_dir
    return default_store_dir()


def default_catalog_paths() -> list[str]:
    override = os.environ.get(ENV_CATALOGS)
    if override:
        return [p.strip() for p in override.split(",") if p.strip()]
    return [
        os.path.join(ESTATE_ROOT, SHOP_CATALOG),
        os.path.join(ESTATE_ROOT, STORE_CATALOG),
    ]
