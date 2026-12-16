"""v5 slice 8 — intent & planning (declare, plan, verify).

28 new own-design ops: 696 -> 724, AI-only 426 -> 454 of 1,000.
The agent declares what the model should be; Kilnz plans the build
with expected measurements and grades the result per constraint.
Acceptance: declare a creature intent, build a form with planted
violations (wrong proportion, wrong material, missing part),
intent_check catches each with numbers, intent_repair_pass fixes
them; style fingerprint distinguishes differently-styled models and
matches same-styled ones.
"""

from __future__ import annotations

import pytest

from mem20kilnz.errors import OpFailed

INTENT_OPS = (
    "intent_inspect", "intent_list", "intent_history",
    "intent_validate", "plan_inspect", "plan_next", "plan_coverage",
    "intent_check", "intent_diff", "intent_gate", "intent_score",
    "proportion_report", "style_fingerprint", "style_compare",
    "intent_material_report", "intent_part_report",
    "intent_quality_report", "intent_audit", "intent_declare",
    "intent_remove", "intent_amend", "plan_build",
    "proportion_target_set", "proportion_correct", "style_match",
    "style_capture", "intent_repair_pass", "intent_preset_apply",
)


def _declare(kiln):
    return kiln.op({
        "op": "intent_declare", "name": "Giraffe", "subject": "creature",
        "parts": [
            {"name": "Body", "shape": "sphere", "size": [2.2, 1.6, 1.4],
             "translation": [0, 1.6, 0]},
            {"name": "Neck", "shape": "cylinder", "size": [0.45, 2.4, 0.45],
             "translation": [1.1, 3.0, 0]},
            {"name": "Head", "shape": "sphere", "size": [0.7, 0.55, 0.5],
             "translation": [1.7, 4.2, 0]},
            {"name": "Tail", "shape": "cylinder", "size": [0.12, 1.0, 0.12],
             "translation": [-1.3, 1.8, 0]},
        ],
        "proportions": [
            {"name": "head_body", "part": "Head", "axis": "y",
             "reference": "Body", "reference_axis": "y",
             "ratio": 0.344, "tolerance": 0.08},
            {"name": "neck_body", "part": "Neck", "axis": "y",
             "reference": "Body", "reference_axis": "y",
             "ratio": 1.5, "tolerance": 0.08},
        ],
        "materials": [
            {"part": "Body", "albedo": [0.85, 0.65, 0.35],
             "roughness": 0.8},
            {"part": "Head", "albedo": [0.85, 0.65, 0.35],
             "roughness": 0.8},
        ],
        "style": {"palette": [[0.85, 0.65, 0.35]], "roughness": 0.8},
        "quality": {"min_parts": 4, "max_triangles": 200000},
    })["data"]


def _build_violating(kiln):
    # Body + oversized head (proportion violation), wrong material,
    # Neck and Tail missing entirely.
    kiln.op({"op": "create", "primitive": "sphere", "name": "Body",
             "size": [2.2, 1.6, 1.4], "translation": [0, 1.6, 0],
             "albedo": [0.1, 0.1, 0.9], "roughness": 0.2})
    kiln.op({"op": "create", "primitive": "sphere", "name": "Head",
             "size": [1.4, 1.1, 1.0], "translation": [1.7, 4.2, 0],
             "albedo": [0.1, 0.1, 0.9], "roughness": 0.2})


def test_op_surface_is_808(kiln):
    assert kiln.ping()["ops"] == 1460
    names = kiln.op_names()
    for name in INTENT_OPS:
        assert name in names


def test_acceptance_planted_violations_caught_and_repaired(kiln):
    kiln.reset()
    decl = _declare(kiln)
    assert decl["version"] == 1
    assert decl["parts"] == 4

    plan = kiln.op({"op": "plan_build", "intent": "Giraffe"})["data"]
    assert plan["step_count"] >= 8
    actions = [s["action"] for s in plan["steps"]]
    assert "create_part" in actions
    assert actions[-1] == "intent_gate"
    for step in plan["steps"]:
        assert "expect" in step and "op" in step
    cov = kiln.op({"op": "plan_coverage", "intent": "Giraffe"})["data"]
    assert cov["coverage"] == pytest.approx(1.0)

    _build_violating(kiln)
    check = kiln.op({"op": "intent_check", "intent": "Giraffe"})["data"]
    assert check["pass"] is False
    by = {(c["kind"], c["name"]): c for c in check["constraints"]}
    # Missing parts caught by name.
    assert by[("part", "Neck")]["pass"] is False
    assert by[("part", "Tail")]["pass"] is False
    # Wrong proportion caught with the measured number: head 1.1/1.6.
    prop = by[("proportion", "head_body")]
    assert prop["pass"] is False
    assert prop["measured"] == pytest.approx(1.1 / 1.6, rel=0.02)
    assert prop["target"] == pytest.approx(0.344)
    # Wrong material caught with colour distance.
    mat = by[("material_albedo", "Body")]
    assert mat["pass"] is False
    assert mat["deviation"] > 0.5

    diff = kiln.op({"op": "intent_diff", "intent": "Giraffe"})["data"]
    assert diff["failing"] >= 5
    gate = kiln.op({"op": "intent_gate", "intent": "Giraffe"})["data"]
    assert gate["pass"] is False

    rep = kiln.op({"op": "intent_repair_pass", "intent": "Giraffe"})["data"]
    assert rep["after"]["score"] > rep["before"]["score"]
    assert rep["after"]["score"] == pytest.approx(1.0)
    created = {a["name"] for a in rep["actions"]
               if a["action"] == "create_part"}
    assert created == {"Neck", "Tail"}

    gate = kiln.op({"op": "intent_gate", "intent": "Giraffe"})["data"]
    assert gate["pass"] is True
    props = kiln.op({"op": "proportion_report",
                     "intent": "Giraffe"})["data"]
    assert props["passed"] == props["total"] == 2


def test_plan_next_dependencies(kiln):
    kiln.reset()
    _declare(kiln)
    plan = kiln.op({"op": "plan_build", "intent": "Giraffe"})["data"]
    nxt = kiln.op({"op": "plan_next", "intent": "Giraffe",
                   "completed": []})["data"]
    ready_ids = {s["id"] for s in nxt["ready"]}
    assert ready_ids  # part creation has no dependencies
    assert nxt["done"] is False
    all_ids = [s["id"] for s in plan["steps"]]
    done = kiln.op({"op": "plan_next", "intent": "Giraffe",
                    "completed": all_ids})["data"]
    assert done["done"] is True
    assert done["ready"] == []


def test_validate_gaps_and_amend_versioning(kiln):
    kiln.reset()
    kiln.op({"op": "intent_declare", "name": "Sketch",
             "parts": [{"name": "Blob"}],
             "proportions": [{"name": "p", "part": "Blob", "axis": "y",
                              "reference": "Ghost", "ratio": 0.5}]})
    val = kiln.op({"op": "intent_validate", "intent": "Sketch"})["data"]
    assert val["buildable"] is False
    kinds = {g["kind"] for g in val["gaps"]}
    assert "part_no_shape" in kinds
    assert "proportion_undeclared_reference" in kinds
    assert "no_style" in kinds
    with pytest.raises(OpFailed):
        kiln.op({"op": "plan_inspect", "intent": "Sketch"})

    amended = kiln.op({
        "op": "intent_amend", "intent": "Sketch",
        "parts": [{"name": "Blob", "shape": "sphere",
                   "size": [1, 1, 1]}],
        "style": {"palette": [[0.5, 0.5, 0.5]]},
    })["data"]
    assert amended["version"] == 2
    hist = kiln.op({"op": "intent_history", "intent": "Sketch"})["data"]
    assert hist["version"] == 2
    assert len(hist["history"]) == 2

    # Unknown keys and bad ratios refuse by name, nothing stored.
    with pytest.raises(OpFailed):
        kiln.op({"op": "intent_declare", "name": "Bad",
                 "parts": [{"name": "X", "colour": "red"}]})
    with pytest.raises(OpFailed):
        kiln.op({"op": "proportion_target_set", "intent": "Sketch",
                 "name": "bad", "part": "Blob", "ratio": -1})
    lst = kiln.op({"op": "intent_list"})["data"]
    assert {i["name"] for i in lst["intents"]} == {"Sketch"}


def test_proportion_target_and_correct(kiln):
    kiln.reset()
    kiln.op({"op": "create", "primitive": "sphere", "name": "Body",
             "size": [2.0, 2.0, 2.0], "translation": [0, 1, 0]})
    kiln.op({"op": "create", "primitive": "sphere", "name": "Head",
             "size": [1.0, 1.0, 1.0], "translation": [0, 3, 0]})
    kiln.op({"op": "intent_declare", "name": "Critter",
             "parts": [{"name": "Body", "shape": "sphere"},
                       {"name": "Head", "shape": "sphere"}]})
    kiln.op({"op": "proportion_target_set", "intent": "Critter",
             "name": "head_body", "part": "Head", "axis": "y",
             "reference": "Body", "ratio": 0.25, "tolerance": 0.05})
    rep = kiln.op({"op": "proportion_report", "intent": "Critter"})["data"]
    assert rep["proportions"][0]["measured"] == pytest.approx(0.5, rel=0.02)
    assert rep["proportions"][0]["pass"] is False
    fixed = kiln.op({"op": "proportion_correct", "intent": "Critter",
                     "proportion": "head_body"})["data"]
    rec = fixed["corrected"][0]
    assert rec["before_ratio"] == pytest.approx(0.5, rel=0.02)
    assert rec["after_ratio"] == pytest.approx(0.25, rel=0.02)
    rep = kiln.op({"op": "proportion_report", "intent": "Critter"})["data"]
    assert rep["passed"] == 1


def _styled(kiln, albedo, roughness):
    kiln.reset()
    kiln.op({"op": "create", "primitive": "sphere", "name": "Body",
             "size": [2.2, 1.6, 1.4], "translation": [0, 1.6, 0],
             "albedo": albedo, "roughness": roughness})
    kiln.op({"op": "create", "primitive": "sphere", "name": "Head",
             "size": [0.7, 0.55, 0.5], "translation": [1.7, 2.3, 0],
             "albedo": albedo, "roughness": roughness})
    return kiln.op({"op": "style_fingerprint"})["data"]


def test_style_fingerprint_distinguishes_and_matches(kiln):
    warm_a = _styled(kiln, [0.85, 0.65, 0.35], 0.8)
    warm_b = _styled(kiln, [0.83, 0.64, 0.36], 0.78)
    cold = _styled(kiln, [0.10, 0.15, 0.85], 0.15)

    same = kiln.op({"op": "style_compare", "a": warm_a, "b": warm_b})["data"]
    diff = kiln.op({"op": "style_compare", "a": warm_a, "b": cold})["data"]
    assert same["distance"] < 0.05
    assert same["match"] is True
    assert diff["distance"] > 0.5
    assert diff["match"] is False
    assert same["similarity"] > diff["similarity"]


def test_style_capture_and_match(kiln):
    warm = _styled(kiln, [0.85, 0.65, 0.35], 0.8)
    kiln.op({"op": "intent_declare", "name": "Cast",
             "parts": [{"name": "Body", "shape": "sphere"},
                       {"name": "Head", "shape": "sphere"}]})
    cap = kiln.op({"op": "style_capture", "intent": "Cast"})["data"]
    assert cap["fingerprint"]["components"]["roughness"] == \
        pytest.approx(0.8, abs=0.01)
    # Restyle the scene cold, then match it back.
    _styled(kiln, [0.10, 0.15, 0.85], 0.15)
    # Intent survived? No — reset clears scene state; redeclare+capture
    # from the saved fingerprint instead.
    kiln.op({"op": "intent_declare", "name": "Cast",
             "parts": [{"name": "Body", "shape": "sphere"},
                       {"name": "Head", "shape": "sphere"}],
             "style": {"palette": [[0.85, 0.65, 0.35]],
                       "roughness": 0.8,
                       "fingerprint": warm}})
    before = kiln.op({"op": "style_compare", "intent": "Cast"})["data"]
    assert before["match"] is False
    matched = kiln.op({"op": "style_match", "intent": "Cast"})["data"]
    assert matched["distance_after"] < matched["distance_before"] / 3
    after = kiln.op({"op": "style_compare", "intent": "Cast"})["data"]
    assert after["distance"] < before["distance"] / 3


def test_preset_reports_score_audit_remove(kiln):
    kiln.reset()
    preset = kiln.op({"op": "intent_preset_apply", "preset": "creature",
                      "name": "Beast"})["data"]
    assert preset["parts"] == 6
    assert preset["preset"] == "creature"
    with pytest.raises(OpFailed):
        kiln.op({"op": "intent_preset_apply", "preset": "spaceship"})

    rep = kiln.op({"op": "intent_repair_pass", "intent": "Beast"})["data"]
    assert rep["after"]["score"] == pytest.approx(1.0)

    parts = kiln.op({"op": "intent_part_report", "intent": "Beast"})["data"]
    assert all(p["present"] for p in parts["parts"])
    assert parts["undeclared_parts"] == []
    mats = kiln.op({"op": "intent_material_report",
                    "intent": "Beast"})["data"]
    assert mats["materials"][0]["albedo_distance"] == pytest.approx(0.0,
                                                                    abs=1e-6)
    qual = kiln.op({"op": "intent_quality_report",
                    "intent": "Beast"})["data"]
    assert qual["measured"]["parts"] == 6
    assert qual["measured"]["triangles"] > 0
    score = kiln.op({"op": "intent_score", "intent": "Beast"})["data"]
    assert score["score"] == pytest.approx(1.0)
    assert "part" in score["by_kind"]
    audit = kiln.op({"op": "intent_audit", "intent": "Beast"})["data"]
    assert audit["check"]["pass"] is True
    assert audit["validation"]["buildable"] is True

    removed = kiln.op({"op": "intent_remove", "intent": "Beast"})["data"]
    assert removed["removed"] == "Beast"
    with pytest.raises(OpFailed):
        kiln.op({"op": "intent_inspect", "intent": "Beast"})


def test_intent_round_trips_save_load(kiln, tmp_path):
    kiln.reset()
    _declare(kiln)
    kiln.op({"op": "plan_build", "intent": "Giraffe"})
    path = str(tmp_path / "scene.json")
    kiln.save(path)
    kiln.reset()
    assert kiln.op({"op": "intent_list"})["data"]["count"] == 0
    kiln.open(path)
    lst = kiln.op({"op": "intent_list"})["data"]
    assert lst["count"] == 1
    assert lst["intents"][0]["has_plan"] is True
    insp = kiln.op({"op": "intent_inspect", "intent": "Giraffe"})["data"]
    assert insp["parts"] == 4
    assert insp["proportions"] == 2
