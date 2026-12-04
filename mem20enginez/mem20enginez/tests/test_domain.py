"""Hermetic tests for the mem20enginez domain.

Tests the member registry, absorbed-location probing, and dispatch planning
in mem20enginez/mem20enginez/domain.py directly. No live calls, no network:
member presence is resolved against the checkout on disk and the finder map
(.mem20-absorbed-map.json).
"""

from __future__ import annotations

import importlib
from pathlib import Path

from mem20enginez import domain
from mem20enginez.domain import MEMBERS

# The ccorpz-absorbed member: lives in mem20ccorpz/members/, which has no
# "absorbed" path segment. _is_absorbed() used to require that segment and
# reported this member as not-absorbed.
CCORPZ_MEMBER = "mem20dynamicnarrativeenginez"
# A member in the canonical candy/absorbed/ home.
CANDY_MEMBER = "mem20runtimebugpredictionenginez"
UNKNOWN_MEMBER = "mem20nosuchmemberz"


def _domain():
    return importlib.import_module("mem20enginez.domain")


def test_members_tuple():
    assert isinstance(MEMBERS, tuple)
    assert len(MEMBERS) == 31
    assert len(set(MEMBERS)) == len(MEMBERS)
    assert CCORPZ_MEMBER in MEMBERS
    assert "mem20mixedinitiativefocusenginez" in MEMBERS
    assert "mem20webhooksupernetworkz" in MEMBERS


def test_member_registry_all_absorbed():
    reg = domain.member_registry(MEMBERS)
    assert len(reg) == len(MEMBERS)
    assert all(m.absorbed for m in reg)
    assert all(m.package == m.name for m in reg)
    assert all(m.kind == "engine" for m in reg)


def test_is_absorbed_ccorpz_member():
    # Regression: the member is absorbed into mem20ccorpz/members/, not
    # candy/absorbed/, so a literal "absorbed" path-segment check missed it.
    assert domain._is_absorbed(CCORPZ_MEMBER) is True


def test_is_absorbed_candy_member():
    assert domain._is_absorbed(CANDY_MEMBER) is True


def test_is_absorbed_unknown_is_false():
    assert domain._is_absorbed(UNKNOWN_MEMBER) is False


def test_member_dir_known_and_unknown():
    p = domain._member_dir(CCORPZ_MEMBER)
    assert p is not None
    assert Path(p).is_dir()
    assert domain._member_dir(UNKNOWN_MEMBER) is None


def test_member_registry_empty_falls_back_to_all():
    # An empty list is falsy, so the registry falls back to the full MEMBERS.
    assert domain.member_registry([]) == domain.member_registry()
    assert len(domain.member_registry([])) == len(MEMBERS)


def test_member_registry_single():
    reg = domain.member_registry([CCORPZ_MEMBER])
    assert len(reg) == 1
    assert reg[0].name == CCORPZ_MEMBER
    assert reg[0].absorbed is True


def test_member_registry_duplicate_names_kept():
    # The registry does not dedupe: the same name twice yields two entries.
    reg = domain.member_registry([CCORPZ_MEMBER, CCORPZ_MEMBER])
    assert len(reg) == 2
    assert reg[0].name == reg[1].name == CCORPZ_MEMBER


def test_check_member_known():
    st = domain.check_member(CCORPZ_MEMBER)
    assert st.name == CCORPZ_MEMBER
    assert st.present is True
    assert st.absorbed is True
    assert st.path is not None
    st2 = domain.check_member(CANDY_MEMBER)
    assert st2.present is True
    assert st2.absorbed is True


def test_check_member_unknown():
    st = domain.check_member(UNKNOWN_MEMBER)
    assert st.present is False
    assert st.importable is False
    assert st.absorbed is False
    assert st.error is not None
    assert "ModuleNotFoundError" in st.error


def test_summarize_counts():
    statuses = [
        domain.check_member(CCORPZ_MEMBER),
        domain.check_member(CANDY_MEMBER),
        domain.check_member(UNKNOWN_MEMBER),
    ]
    rep = domain.summarize(statuses)
    assert rep.members_total == 3
    assert rep.members_present == 2
    assert rep.absorbed_total == 2
    # Not ok: one member is missing, so the set is incomplete.
    assert rep.ok is False


def test_summarize_empty_and_all_present_boundary():
    # Empty: no members at all, so not ok.
    assert domain.summarize([]).ok is False
    assert domain.summarize([]).members_total == 0
    # Exact boundary: every member present means ok.
    statuses = [domain.check_member(n) for n in MEMBERS]
    rep = domain.summarize(statuses)
    assert rep.members_total == len(MEMBERS)
    assert rep.members_present == len(MEMBERS)
    assert rep.absorbed_total == len(MEMBERS)
    assert rep.ok is True


def test_rebase_maps_jnet1_path_onto_this_checkout():
    base = domain.ESTATE_ROOT
    loc = "/opt/mem20/mem20ccorpz/mem20ccorpz/members/" + CCORPZ_MEMBER
    rebased = domain._rebase(loc, base)
    assert rebased == base / ("mem20ccorpz/mem20ccorpz/members/" + CCORPZ_MEMBER)
    assert rebased.is_dir()
    # A path that already exists on disk is returned unchanged.
    assert domain._rebase(str(rebased), base) == rebased


def test_dispatch_plan_scores_intent():
    plan = domain.dispatch_plan("predictive recall")
    assert plan.members[0] == "mem20predictiverecallenginez"
    assert "mem20runtimebugpredictionenginez" in plan.members
    assert len(plan.steps) == len(plan.members)
    assert plan.steps[0]["member"] == plan.members[0]
    assert plan.steps[0]["intent"] == "predictive recall"
    assert plan.signals["total_members"] == len(MEMBERS)


def test_dispatch_plan_falls_back_when_no_token_matches():
    plan = domain.dispatch_plan("zzzzqqq")
    assert plan.members == list(MEMBERS[:12])
    assert len(plan.steps) == 12


def test_engine_member_and_status_to_dict():
    m = domain.member_registry([CCORPZ_MEMBER])[0]
    d = m.to_dict()
    assert d["name"] == CCORPZ_MEMBER
    assert d["absorbed"] is True
    st = domain.check_member(CCORPZ_MEMBER)
    sd = st.to_dict()
    assert sd["name"] == CCORPZ_MEMBER
    assert sd["present"] is True


def test_compatibility_reports_all_members():
    result = domain.compatibility()
    assert result["members"] == len(MEMBERS)
    assert result["ok"] is True
    assert "report" in result
    assert result["report"]["members_total"] == len(MEMBERS)
