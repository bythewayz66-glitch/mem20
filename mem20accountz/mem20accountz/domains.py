"""Tool domains: which domain each MCP tool belongs to.

A "domain" is the unit an entitlement unlocks. It is derived from the
toolchest inventory (``toolchest/inventory.json``), the estate's own
runtime-checked registry, never from a list copied here:

* a tool whose inventory subcategory is not ``mcp-other`` belongs to that
  subcategory (``memory``, ``cognitive``, ``dev``, ...);
* a tool in ``mcp-other`` belongs to the mixin module that registers it
  (``mem20kilnz_tools`` -> ``kilnz``, ``lie_tools`` -> ``lie``), because
  the mixin is the subsystem that owns the tool.

That rule gives 138 domains over 546 tools, and it matches the live
server exactly — the inventory's tool names are checked against a fresh
``tools/list`` on deploy, so a stale inventory is caught, not trusted.

The inventory is read from disk on first use and cached for the life of
the process, the same staleness the shop catalog has: a restart picks up
a regenerated inventory.
"""

from __future__ import annotations

import json
import os
from typing import Any

from . import estate

INVENTORY_RELATIVE = os.path.join("toolchest", "inventory.json")


class DomainError(ValueError):
    """The tool domain inventory cannot be built."""


_CACHED: dict[str, Any] | None = None


def _inventory_path() -> str:
    override = os.environ.get("MEM20ACCOUNTZ_INVENTORY")
    if override:
        return override
    return os.path.join(estate.ESTATE_ROOT, INVENTORY_RELATIVE)


def _domain_of(entry: dict[str, Any]) -> str:
    subcategory = str(entry.get("subcategory", ""))
    if subcategory and subcategory != "mcp-other":
        return subcategory
    source = str(entry.get("source", ""))
    stem = os.path.basename(source)
    if stem.endswith("_tools.py"):
        stem = stem[: -len("_tools.py")]
    elif stem.endswith(".py"):
        stem = stem[: -len(".py")]
    # Inventory sources for native AGS domains carry a parenthetical home,
    # e.g. 'ags-studioz (mem20muse.ags.studioz)'; the domain is the stem
    # before it, matching the entitlement mapping's names.
    stem = stem.split(" (", 1)[0].strip()
    if not stem:
        raise DomainError(f"tool entry {entry.get('name')!r} has no domain")
    return stem


def _load() -> dict[str, Any]:
    global _CACHED
    if _CACHED is not None:
        return _CACHED
    path = _inventory_path()
    if not os.path.isfile(path):
        raise DomainError(f"tool domain inventory is missing: {path}")
    try:
        with open(path, encoding="utf-8") as handle:
            raw = json.load(handle)
    except (OSError, ValueError) as exc:
        raise DomainError(f"{path} cannot be read as JSON: {exc}") from exc
    if not isinstance(raw, dict) or not isinstance(raw.get("entries"), list):
        raise DomainError(f"{path} does not hold an inventory with 'entries'")
    tool_domain: dict[str, str] = {}
    domain_tools: dict[str, list[str]] = {}
    for entry in raw["entries"]:
        if not isinstance(entry, dict) or entry.get("kind") != "mcp":
            continue
        name = str(entry.get("name", ""))
        if not name:
            raise DomainError(f"inventory entry without a name: {entry!r}")
        if name in tool_domain:
            raise DomainError(f"tool {name!r} appears twice in the inventory")
        domain = _domain_of(entry)
        tool_domain[name] = domain
        domain_tools.setdefault(domain, []).append(name)
    if not tool_domain:
        raise DomainError(f"{path} holds no MCP tools")
    _CACHED = {
        "tool_domain": tool_domain,
        "domain_tools": {k: sorted(v) for k, v in domain_tools.items()},
    }
    return _CACHED


def reset_cache() -> None:
    global _CACHED
    _CACHED = None


def tool_domain(tool_name: str) -> str | None:
    """The domain a tool belongs to, or None when it is not on the surface."""
    return _load()["tool_domain"].get(tool_name)


def domain_tools(domain: str) -> list[str]:
    """The tools in a domain, sorted by name (empty list when unknown)."""
    return list(_load()["domain_tools"].get(domain, []))


def all_domains() -> list[str]:
    """Every domain on the surface, sorted."""
    return sorted(_load()["domain_tools"])


def all_tools() -> list[str]:
    """Every tool on the surface, sorted by name."""
    return sorted(_load()["tool_domain"])


def is_known_domain(domain: str) -> bool:
    return domain in _load()["domain_tools"]


def is_known_tool(tool_name: str) -> bool:
    return tool_name in _load()["tool_domain"]
