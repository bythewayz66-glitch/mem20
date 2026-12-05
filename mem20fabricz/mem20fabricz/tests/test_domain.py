"""Domain tests for mem20fabricz (Option C preflight gate G1/G2/G5).

Covers the fabric registry in domain.py: member discovery, the absorbed
map, path rebasing, member presence checks, dispatch planning and the
report summary. Boundary cases are exercised explicitly: empty input,
a single member, exact threshold behaviour, and duplicate/idempotent
discovery.
"""
from pathlib import Path

import pytest

from mem20fabricz import domain
from mem20fabricz.domain import (
    ESTATE_ROOT,
    MEMBERS,
    DispatchPlan,
    FabricReport,
    MemberStatus,
    _absorbed_map,
    _discover_absorbed,
    _ensure_paths,
    _is_absorbed,
    _member_dir,
    _rebase,
    check_member,
    dispatch_plan,
    probe_members,
    summarize,
)


def test_members_non_empty_and_unique():
    assert isinstance(MEMBERS, tuple)
    assert len(MEMBERS) > 0
    assert len(set(MEMBERS)) == len(MEMBERS), "duplicate member names in MEMBERS"
    for name in MEMBERS:
        assert name.startswith("mem20") and name.endswith("z"), name


def test_discover_absorbed_is_idempotent():
    first = _discover_absorbed()
    second = _discover_absorbed()
    assert isinstance(first, tuple)
    assert first == second, "discovery must be deterministic when run twice"


def test_absorbed_map_returns_dict():
    result = _absorbed_map()
    assert isinstance(result, dict)
    for key, value in result.items():
        assert isinstance(key, str) and isinstance(value, str)


def test_rebase_existing_dir_passes_through():
    assert _rebase(str(ESTATE_ROOT)) == ESTATE_ROOT


def test_rebase_path_without_marker_is_unchanged():
    loc = "/nonexistent/nowhere/memberz"
    assert _rebase(loc) == Path(loc)


def test_rebase_opt_mem20_path_onto_this_checkout():
    # Boundary: the exact "/mem20/" marker. A recorded /opt/mem20/<dir>
    # path for a dir that exists in this checkout rebases onto it.
    loc = "/opt/mem20/mem20fabricz"
    rebased = _rebase(loc)
    assert rebased == ESTATE_ROOT / "mem20fabricz"


def test_member_dir_returns_none_for_unknown_member():
    assert _member_dir("mem20definitelynotamemberz") is None


def test_member_dir_finds_repo_root_member():
    found = _member_dir("mem20fabricz")
    assert found is not None
    assert found == ESTATE_ROOT / "mem20fabricz"


def test_is_absorbed_false_for_unknown_member():
    assert _is_absorbed("mem20definitelynotamemberz") is False


def test_ensure_paths_puts_estate_root_on_syspath():
    import sys

    _ensure_paths()
    assert str(ESTATE_ROOT) in sys.path


def test_check_member_single_known_member():
    status = check_member("mem20fabricz")
    assert isinstance(status, MemberStatus)
    assert status.name == "mem20fabricz"
    assert status.present is True
    assert status.importable is True
    assert status.version == "0.1.0"


def test_check_member_unknown_member_reports_error():
    status = check_member("mem20definitelynotamemberz")
    assert status.importable is False
    assert status.present is False
    assert status.error is not None


def test_probe_members_single_member_list():
    statuses = probe_members(["mem20fabricz"])
    assert len(statuses) == 1
    assert statuses[0].name == "mem20fabricz"


def test_probe_members_empty_list_falls_back_to_all_members():
    # An empty list is falsy, so probe_members probes the whole registry.
    statuses = probe_members([])
    assert len(statuses) == len(MEMBERS)
    assert {s.name for s in statuses} == set(MEMBERS)


def test_dispatch_plan_selects_members_and_disjoint_fallbacks():
    plan = dispatch_plan("integrate event gateway")
    assert isinstance(plan, DispatchPlan)
    assert len(plan.selected) >= 1
    assert len(plan.selected) <= 5
    assert set(plan.selected) <= set(MEMBERS)
    assert not set(plan.fallbacks) & set(plan.selected)
    assert 0 < plan.confidence <= 1
    assert any("integrate" in r for r in plan.reasons)


def test_dispatch_plan_nonsense_intent_still_selects_deterministically():
    # Boundary: an intent matching no member tokens still yields a
    # non-empty selection (never empty), and the selection is
    # deterministic across repeated calls.
    first = dispatch_plan("zzzzqqqx no such thing")
    second = dispatch_plan("zzzzqqqx no such thing")
    assert len(first.selected) >= 1
    assert set(first.selected) <= set(MEMBERS)
    assert not set(first.fallbacks) & set(first.selected)
    assert first.selected == second.selected
    assert 0 < first.confidence <= 1


def test_summarize_empty_statuses_is_empty_report():
    report = summarize([])
    assert isinstance(report, FabricReport)
    assert report.members == 0
    assert report.importable == 0
    assert report.unavailable == 0
    assert report.statuses == []


def test_summarize_counts_add_up():
    statuses = probe_members(["mem20fabricz", "mem20definitelynotamemberz"])
    report = summarize(statuses)
    assert report.members == 2
    assert report.importable + report.unavailable == report.members
    assert report.importable == 1
    assert report.unavailable == 1


def test_package_reexports_members():
    from mem20fabricz import MEMBERS as pkg_members

    assert pkg_members == MEMBERS
