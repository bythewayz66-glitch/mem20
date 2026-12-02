"""The entitlement -> domain map is complete, grounded, and honest."""

from __future__ import annotations

import pytest

from mem20accountz import domains, mapping
from mem20accountz.entitlements import load_catalog


@pytest.fixture(autouse=True)
def _fresh_caches():
    from mem20accountz import entitlements

    domains.reset_cache()
    entitlements.reset_cache()
    yield
    domains.reset_cache()
    entitlements.reset_cache()


def test_mapping_validates_clean():
    assert mapping.validate_mapping() == []


def test_every_entitlement_maps_to_at_least_one_real_domain():
    for item in load_catalog():
        unlocked = mapping.domains_for_entitlement(item.id)
        assert unlocked, f"{item.id} unlocks nothing"
        for domain in unlocked:
            assert domains.is_known_domain(domain), f"{item.id} -> {domain}"


def test_all_entitlements_together_are_the_full_surface():
    ids = [e.id for e in load_catalog()]
    assert len(mapping.domains_for_entitlements(ids)) == 138
    assert len(mapping.tools_for_entitlements(ids)) == 546


def test_enterprise_alone_is_the_full_surface():
    assert len(mapping.domains_for_entitlement("enterprise")) == 138
    assert len(mapping.tools_for_entitlements(["enterprise"])) == 546


def test_tiers_are_cumulative_in_the_catalogs_own_words():
    team = set(mapping.domains_for_entitlement("team"))
    business = set(mapping.domains_for_entitlement("business"))
    scale = set(mapping.domains_for_entitlement("scale"))
    assert team < business < scale
    assert set(mapping.domains_for_entitlement("enterprise")) > scale


def test_tier_unions_match_the_products_their_descriptions_name():
    team = set(mapping.domains_for_entitlement("team"))
    fleet = set(mapping.domains_for_entitlement("agent-fleet-build"))
    intel = set(mapping.domains_for_entitlement("intelligence-monthly"))
    support = set(mapping.domains_for_entitlement("priority-support-monthly"))
    assert set(mapping.domains_for_entitlement("business")) == (
        team | fleet | intel | support
    )
    studio = set(mapping.domains_for_entitlement("studio-monthly"))
    game = set(mapping.domains_for_entitlement("game-vertical"))
    audit = set(mapping.domains_for_entitlement("ops-audit"))
    assert set(mapping.domains_for_entitlement("scale")) == (
        set(mapping.domains_for_entitlement("business")) | studio | game | audit
    )


def test_bundles_are_the_union_of_the_members_the_catalog_names():
    def union(*ids: str) -> set[str]:
        out: set[str] = set()
        for entitlement_id in ids:
            out.update(mapping.domains_for_entitlement(entitlement_id))
        return out

    assert set(mapping.domains_for_entitlement("pack-solo")) == union(
        "personal-vault", "journal-memory", "reading-memory"
    )
    assert set(mapping.domains_for_entitlement("pack-developer")) == union(
        "mcp-starter", "code-memory", "agent-template-pack", "prompt-pack"
    )
    assert set(mapping.domains_for_entitlement("pack-team")) == union(
        "team-namespace", "team-onboarding", "team-graph"
    )
    assert set(mapping.domains_for_entitlement("pack-creator")) == union(
        "kiln-starter", "zcorps-comics", "photo-memory"
    )


def test_restricted_entitlement_is_a_strict_subset():
    photo = mapping.tools_for_entitlements(["photo-memory"])
    assert 0 < len(photo) < 546
    assert "memory_store" in photo
    assert "memory_recall" in photo
    assert "kilnz_budget" not in photo
    assert "memory_engine_namespace" not in photo


def test_tool_allowed_follows_the_mapping():
    assert mapping.tool_allowed("memory_store", ["photo-memory"])
    assert not mapping.tool_allowed("kilnz_budget", ["photo-memory"])
    assert mapping.tool_allowed("kilnz_budget", ["enterprise"])
    assert mapping.tool_allowed("kilnz_budget", ["kiln-starter"])
    # A tool that is not on the surface is never allowed.
    assert not mapping.tool_allowed("no_such_tool", ["enterprise"])
    assert not mapping.tool_allowed("memory_store", ["no_such_entitlement"])


def test_mcp_starter_does_not_unlock_the_surface():
    tools = mapping.tools_for_entitlements(["mcp-starter"])
    assert len(tools) == 5
    assert "toolchest_inventory" in tools
    assert "gateway_admission" in tools
    assert "memory_store" not in tools
