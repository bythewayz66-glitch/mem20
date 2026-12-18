"""Tool domains come from the toolchest inventory, not from a copy."""

from __future__ import annotations

import json
import os

import pytest

from mem20accountz import domains


@pytest.fixture(autouse=True)
def _fresh_cache():
    domains.reset_cache()
    yield
    domains.reset_cache()


def _inventory_entries():
    path = os.path.join(
        os.path.dirname(os.path.dirname(os.path.abspath(__file__))),
        "..",
        "toolchest",
        "inventory.json",
    )
    with open(os.path.normpath(path), encoding="utf-8") as handle:
        return json.load(handle)["entries"]


def test_surface_counts_match_the_inventory():
    assert len(domains.all_tools()) == 546
    assert len(domains.all_domains()) == 138


def test_every_live_tool_name_has_a_domain():
    names = {e["name"] for e in _inventory_entries() if e["kind"] == "mcp"}
    assert set(domains.all_tools()) == names
    for name in names:
        assert domains.tool_domain(name) is not None


def test_mcp_other_tools_map_to_their_mixin_module():
    assert domains.tool_domain("kilnz_budget") == "kilnz"
    assert domains.tool_domain("lie_feed_audio") == "lie"
    assert domains.tool_domain("dreamz_status") == "dreamz"
    assert domains.tool_domain("mem20schoolz_create_course") == "mem20schoolz"
    assert domains.tool_domain("toolchest_inventory") == "toolchest"
    # Native AGS inventory sources carry a parenthetical home
    # ('mcp/ags-studioz (mem20muse.ags.studioz)_tools.py'); the domain is
    # the stem before it, matching the entitlement mapping.
    assert domains.tool_domain("studioz_status") == "ags-studioz"
    assert domains.tool_domain("simz_status") == "ags-simz"


def test_named_subcategories_map_to_themselves():
    assert domains.tool_domain("memory_store") == "memory"
    assert domains.tool_domain("cog_reason") == "cognitive"
    assert domains.tool_domain("dev_execute_python") == "dev"
    assert domains.tool_domain("vcs_git_log") == "version-control"


def test_unknown_tool_and_domain_are_none_and_empty():
    assert domains.tool_domain("no_such_tool") is None
    assert domains.domain_tools("no_such_domain") == []
    assert not domains.is_known_domain("no_such_domain")
    assert not domains.is_known_tool("no_such_tool")


def test_domain_tools_cover_every_tool_exactly_once():
    seen: list[str] = []
    for domain in domains.all_domains():
        seen.extend(domains.domain_tools(domain))
    assert sorted(seen) == domains.all_tools()
    assert len(seen) == len(set(seen))
