"""v6 slice 9 — quality capstone.

34 new own-design ops: 1192 -> 1226, AI-only 922 -> 956 of 1,000.
Golden-model regression: pin measured whole-model metrics,
drift named metric by metric, waivers with reasons and expiry,
budgets, recorded runs with trend/regression, cross-family
rollup, release-readiness verdicts with named blockers,
audit/gate, hygiene repairs with before/after numbers.
Metrics are measured from live scene state; the score is a
stated weighted formula, not a perceptual judgement.

Acceptance: a pinned cube scene compares clean; adding a
second cube is a planted regression — drift names the changed
metrics, the run fails, readiness blocks; waiving every
drifted metric with reasons restores the gate; accepting drift
repins to version 2 and compares clean again.
"""

from __future__ import annotations

import pytest

from mem20kilnz.errors import OpFailed

CAPSTONE_OPS = (
    "golden_list", "golden_inspect", "golden_compare_report",
    "golden_drift_report", "quality_score_report",
    "quality_family_rollup_report", "quality_trend_report",
    "quality_regression_report", "quality_budget_report",
    "release_readiness_report", "quality_coverage_report",
    "golden_staleness_report", "quality_waiver_report",
    "quality_outlier_report", "quality_consistency_report",
    "quality_evidence_report", "capstone_audit", "capstone_gate",
    "golden_declare", "golden_declare_from_metrics",
    "golden_remove", "golden_copy", "golden_repin",
    "golden_accept_drift", "golden_tolerance_set",
    "quality_budget_set", "quality_run_record",
    "quality_waiver_grant", "quality_waiver_revoke",
    "release_candidate_declare", "quality_name_repair",
    "quality_orphan_prune", "quality_material_repair",
    "capstone_repair_pass",
)


def op(kiln, payload):
    return kiln.op(payload)["data"]


def _pinned(kiln):
    kiln.reset()
    kiln.op({"op": "create", "primitive": "cube", "name": "Hero",
             "size": [2.0, 2.0, 2.0]})
    return op(kiln, {"op": "golden_declare", "name": "HeroV1",
                     "created_by": "lead", "tolerance": 0.05})


def test_op_surface_is_1226(kiln):
    assert kiln.ping()["ops"] == 1226
    names = kiln.op_names()
    for name in CAPSTONE_OPS:
        assert name in names


def test_pin_compare_clean_and_score_formula(kiln):
    pin = _pinned(kiln)
    assert pin["metrics_pinned"] == 24
    assert pin["metrics"]["mesh_nodes"] == 1
    assert pin["metrics"]["faces"] == 6
    assert pin["metrics"]["degenerate_faces"] == 0
    cmp_ = op(kiln, {"op": "golden_compare_report", "golden": "HeroV1"})
    assert cmp_["within_tolerance"] is True
    assert cmp_["unwaived_drift"] == 0
    score = op(kiln, {"op": "quality_score_report"})
    expect = (0.35 * score["topology"] + 0.30 * score["completeness"]
              + 0.20 * score["hygiene"] + 0.15 * score["presence"])
    assert score["score"] == pytest.approx(expect)
    assert score["topology"] == 1.0
    roll = op(kiln, {"op": "quality_family_rollup_report"})
    fams = {f["family"]: f for f in roll["families"]}
    assert fams["geometry"]["present"] is True
    assert fams["water_bodies"]["present"] is False
    assert 0 < roll["coverage"] < 1


def test_planted_regression_drift_waiver_accept(kiln):
    _pinned(kiln)
    run = op(kiln, {"op": "quality_run_record", "golden": "HeroV1",
                    "threshold": 0.5})
    assert run["verdict"] == "pass"
    # Planted regression: a second cube doubles the geometry.
    kiln.op({"op": "create", "primitive": "cube", "name": "Extra",
             "size": [1.0, 1.0, 1.0]})
    drift = op(kiln, {"op": "golden_drift_report", "golden": "HeroV1"})
    assert drift["unwaived_drift"] > 0
    assert "faces" in drift["drifted_metrics"]
    assert "mesh_nodes" in drift["drifted_metrics"]
    assert drift["worst_severity"] > 1
    reg = op(kiln, {"op": "quality_regression_report",
                    "golden": "HeroV1"})
    assert reg["regressed"] is True
    ready = op(kiln, {"op": "release_readiness_report",
                      "golden": "HeroV1", "threshold": 0.5})
    assert ready["verdict"] == "blocked"
    assert "unwaived_drift" in ready["blockers"]
    run2 = op(kiln, {"op": "quality_run_record", "golden": "HeroV1",
                     "threshold": 0.5})
    assert run2["verdict"] == "fail"
    assert run2["drift_count"] == drift["unwaived_drift"]
    # Waive every drifted metric with a reason: gate clears,
    # evidence stays.
    for metric in drift["drifted_metrics"]:
        op(kiln, {"op": "quality_waiver_grant", "golden": "HeroV1",
                  "metric": metric, "reason": "intentional second cube",
                  "granted_by": "lead", "ttl_ticks": 100})
    cmp_ = op(kiln, {"op": "golden_compare_report", "golden": "HeroV1"})
    assert cmp_["within_tolerance"] is True
    assert cmp_["drifted"] == drift["unwaived_drift"]
    waivers = op(kiln, {"op": "quality_waiver_report"})
    assert waivers["active"] == drift["unwaived_drift"]
    # Accept the drift: repin drifted metrics only, version 2.
    acc = op(kiln, {"op": "golden_accept_drift", "golden": "HeroV1"})
    assert acc["accepted_count"] == drift["unwaived_drift"]
    assert acc["version"] == 2
    cmp2 = op(kiln, {"op": "golden_compare_report", "golden": "HeroV1"})
    assert cmp2["drifted"] == 0
    trend = op(kiln, {"op": "quality_trend_report", "golden": "HeroV1"})
    assert trend["run_count"] == 2


def test_budgets_declared_baseline_and_refusals(kiln):
    _pinned(kiln)
    op(kiln, {"op": "quality_budget_set", "golden": "HeroV1",
              "metric": "faces", "limit": 6, "direction": "max"})
    budget = op(kiln, {"op": "quality_budget_report",
                       "golden": "HeroV1"})
    assert budget["within_budget"] is True
    kiln.op({"op": "create", "primitive": "cube", "name": "Extra"})
    budget2 = op(kiln, {"op": "quality_budget_report",
                        "golden": "HeroV1"})
    assert budget2["violations"] == ["faces"]
    assert budget2["within_budget"] is False
    # Declared baseline from another release.
    decl = op(kiln, {"op": "golden_declare_from_metrics",
                     "name": "Shipped", "metrics": {"faces": 12,
                                                    "mesh_nodes": 2}})
    assert decl["declared"] is True
    cmp_ = op(kiln, {"op": "golden_compare_report", "golden": "Shipped"})
    assert cmp_["metrics_compared"] == 2
    assert cmp_["within_tolerance"] is True
    with pytest.raises(OpFailed):
        op(kiln, {"op": "golden_declare_from_metrics", "name": "Bad",
                  "metrics": {"vibes": 3}})
    with pytest.raises(OpFailed):
        op(kiln, {"op": "quality_waiver_grant", "golden": "HeroV1",
                  "metric": "faces"})  # no reason
    with pytest.raises(OpFailed):
        op(kiln, {"op": "golden_compare_report", "golden": "Nope"})
    with pytest.raises(OpFailed):
        op(kiln, {"op": "quality_budget_set", "golden": "HeroV1",
                  "metric": "faces", "limit": 1, "direction": "sideways"})


def test_release_candidate_gate_and_repairs(kiln):
    _pinned(kiln)
    op(kiln, {"op": "quality_run_record", "golden": "HeroV1",
              "threshold": 0.5})
    gate = op(kiln, {"op": "capstone_gate", "golden": "HeroV1",
                     "threshold": 0.5})
    assert gate["pass"] is True
    rel = op(kiln, {"op": "release_candidate_declare",
                    "release": "RC1", "golden": "HeroV1",
                    "threshold": 0.5})
    assert rel["verdict"] == "ready"
    assert rel["blockers"] == []
    ev = op(kiln, {"op": "quality_evidence_report"})
    assert ev["completeness"] == 1.0
    # Hygiene repairs report before/after even when clean.
    repair = op(kiln, {"op": "capstone_repair_pass",
                       "golden": "HeroV1", "threshold": 0.5})
    assert repair["score_after"] >= repair["score_before"]
    assert repair["duplicate_names_after"] == 0
    assert repair["orphan_meshes_after"] == 0
    stale = op(kiln, {"op": "golden_staleness_report",
                      "golden": "HeroV1", "max_age_ticks": 0})
    assert stale["stale"] is True  # age exceeds a zero budget
    out = op(kiln, {"op": "quality_outlier_report"})
    assert out["median_faces"] == 6
    cons = op(kiln, {"op": "quality_consistency_report"})
    assert cons["duplicate_names"] == []
