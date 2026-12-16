"""v5 slice 12 — interop verification + scene/lighting intelligence.

28 new own-design ops: 808 -> 836, AI-only 538 -> 566 of 1,000.
Measured round-trip loss per field (glb/fbx/obj; a field the format
cannot carry is a named loss, anything else changed beyond tolerance
is unnamed and the bar is zero), godot/blender/unreal engine
profiles graded before export, composition/focal/sight-line/scale
measurement, lighting coverage/contrast/shadow/score with the
sampling model stated, three-point rig generation and design pass,
camera framing and shot-list checks with violations named, scene
audit/gate/repair pass.

Acceptance: creature with transmission + detail fields round-trips
GLB with zero unnamed loss; lighting score improves measurably
after the design pass; shot-list framing violations caught by name
and repaired by camera_frame_subject.
"""

from __future__ import annotations

import pytest

from mem20kilnz.errors import OpFailed

STAGE_OPS = (
    "interop_roundtrip", "interop_loss_report", "engine_profile_list",
    "engine_profile_check", "scene_composition_report",
    "focal_hierarchy_report", "sight_line_report",
    "scale_consistency_report", "lighting_coverage_report",
    "lighting_contrast_report", "lighting_shadow_report",
    "lighting_score", "camera_framing_check", "shot_list_check",
    "framing_suggest", "scene_audit", "scene_gate",
    "lighting_three_point", "lighting_design_pass", "lighting_balance",
    "lighting_rig_remove", "camera_frame_subject", "shot_list_apply",
    "composition_arrange", "focal_emphasize", "interop_prepare",
    "interop_bake_detail", "scene_repair_pass",
)


def _creature(kiln):
    """Glasswing giraffe-ish creature: transmission wing + detail coat."""
    kiln.op({"op": "new"})
    kiln.op({"op": "create", "primitive": "sphere", "name": "Body",
             "size": [2.2, 1.6, 1.4], "translation": [0, 1.6, 0]})
    kiln.op({"op": "create", "primitive": "cylinder", "name": "Neck",
             "size": [0.45, 2.4, 0.45], "translation": [1.1, 3.0, 0],
             "rotation": [0, 0, -25]})
    kiln.op({"op": "create", "primitive": "sphere", "name": "Head",
             "size": [0.7, 0.55, 0.5], "translation": [1.7, 4.2, 0]})
    kiln.op({"op": "create", "primitive": "plane", "name": "Wing",
             "size": [1.8, 1.0, 1.0], "rotation": [90, 0, 0],
             "translation": [-1.2, 2.2, 0], "albedo": [0.3, 0.85, 0.85]})
    kiln.op({"op": "membrane_make", "target": "Wing"})
    kiln.op({"op": "detail_preset_apply", "name": "Coat",
             "preset": "giraffe_spots", "targets": ["Body", "Neck", "Head"]})
    kiln.op({"op": "create", "primitive": "camera", "name": "Cam",
             "translation": [0, 2.2, 9]})


def test_op_surface_is_836(kiln):
    assert kiln.ping()["ops"] == 1408
    names = kiln.op_names()
    for name in STAGE_OPS:
        assert name in names


def test_glb_roundtrip_zero_unnamed_loss(kiln):
    _creature(kiln)
    rt = kiln.op({"op": "interop_roundtrip", "format": "glb"})["data"]
    assert rt["unnamed_losses"] == 0
    assert rt["zero_unnamed_loss"] is True
    fields = {loss["field"] for loss in rt["losses"]}
    # Transmission survives GLB; detail fields and cameras are named.
    assert "transmission" not in fields
    assert "detail_fields" in fields
    assert all(loss["kind"] == "named_loss" for loss in rt["losses"])
    assert all(loss["reason"] for loss in rt["losses"])


def test_fbx_obj_losses_all_named(kiln):
    _creature(kiln)
    for fmt in ("fbx", "obj"):
        rt = kiln.op({"op": "interop_roundtrip", "format": fmt})["data"]
        assert rt["unnamed_losses"] == 0, (fmt, rt["losses"])
        assert rt["named_losses"] > 0
    fbx = kiln.op({"op": "interop_roundtrip", "format": "fbx"})["data"]
    assert any(loss["field"] == "transmission" for loss in fbx["losses"])
    report = kiln.op({"op": "interop_loss_report"})["data"]
    assert report["recommended_format"] == "glb"


def test_engine_profiles_grade_before_export(kiln):
    _creature(kiln)
    profiles = kiln.op({"op": "engine_profile_list"})["data"]["profiles"]
    assert {p["name"] for p in profiles} == {"godot", "blender", "unreal"}
    godot = kiln.op({"op": "engine_profile_check",
                     "profile": "godot"})["data"]
    assert godot["passed"] is True
    warn_fields = {w["field"] for w in godot["warnings"]}
    assert "detail_fields" in warn_fields
    assert any(f.startswith("transmission") for f in warn_fields)
    blender = kiln.op({"op": "engine_profile_check",
                       "profile": "blender"})["data"]
    assert not any(w["field"].startswith("transmission")
                   for w in blender["warnings"])
    with pytest.raises(OpFailed):
        kiln.op({"op": "engine_profile_check", "profile": "unity"})


def test_lighting_design_pass_improves_score(kiln):
    _creature(kiln)
    before = kiln.op({"op": "lighting_score"})["data"]
    assert before["lights"] == 0
    assert before["score"] == 0.0
    design = kiln.op({"op": "lighting_design_pass",
                      "target": "Body"})["data"]
    assert design["improved"] is True
    assert design["after"]["score"] > design["before"]["score"] + 0.4
    assert design["after"]["coverage"] > 0.6
    cov = kiln.op({"op": "lighting_coverage_report"})["data"]
    assert cov["lights"] == 3
    contrast = kiln.op({"op": "lighting_contrast_report"})["data"]
    assert contrast["verdict"] in ("flat", "healthy", "harsh")
    shadow = kiln.op({"op": "lighting_shadow_report"})["data"]
    assert 0.0 <= shadow["shadow_fraction"] <= 1.0
    removed = kiln.op({"op": "lighting_rig_remove"})["data"]
    assert len(removed["removed"]) == 3


def test_three_point_and_balance(kiln):
    _creature(kiln)
    rig = kiln.op({"op": "lighting_three_point", "target": "Body"})["data"]
    assert len(rig["created"]) == 3
    assert rig["after"]["score"] > rig["before"]["score"]
    bal = kiln.op({"op": "lighting_balance", "target": "Body"})["data"]
    assert len(bal["lights"]) == 3
    assert bal["lights"][0]["target_ratio"] == 1.0


def test_shot_list_violations_named_and_repaired(kiln):
    _creature(kiln)
    kiln.op({"op": "create", "primitive": "camera", "name": "BadCam",
             "translation": [8, 8, 20]})
    check = kiln.op({"op": "shot_list_check", "shots": [
        {"camera": "BadCam", "subject": "Body"},
        {"camera": "Cam", "subject": "Head"},
    ]})["data"]
    assert check["shot_count"] == 2
    bad = check["shots"][0]
    assert bad["passed"] is False
    assert "subject_too_small" in bad["violations"]
    suggest = kiln.op({"op": "framing_suggest", "camera": "BadCam",
                       "target": "Body"})["data"]
    assert suggest["distance"] > 0
    fixed = kiln.op({"op": "camera_frame_subject", "camera": "BadCam",
                     "target": "Body"})["data"]
    assert fixed["before"]["passed"] is False
    assert fixed["after"]["violations"] == []
    assert fixed["after"]["passed"] is True


def test_shot_list_apply_creates_framed_cameras(kiln):
    _creature(kiln)
    applied = kiln.op({"op": "shot_list_apply", "shots": [
        {"name": "Wide", "subject": "Body", "azimuth_deg": 0,
         "elevation_deg": 10, "target_subject_fraction": 0.5},
        {"name": "Profile", "subject": "Head", "azimuth_deg": 80,
         "elevation_deg": 5, "target_subject_fraction": 0.6},
    ]})["data"]
    assert len(applied["created"]) == 2
    check = kiln.op({"op": "shot_list_check", "shots": [
        {"camera": "Wide", "subject": "Body"},
        {"camera": "Profile", "subject": "Head"},
    ]})["data"]
    assert check["all_passed"] is True


def test_composition_measurement_and_arrange(kiln):
    _creature(kiln)
    comp = kiln.op({"op": "scene_composition_report"})["data"]
    assert comp["focal_part"] in ("Body", "Neck", "Head", "Wing")
    assert 0.0 <= comp["balance_score"] <= 1.0
    hier = kiln.op({"op": "focal_hierarchy_report"})["data"]
    assert hier["ranked"][0]["rank"] == 1
    assert hier["dominance"] > 0
    sight = kiln.op({"op": "sight_line_report"})["data"]
    assert len(sight["parts"]) == 4
    scale = kiln.op({"op": "scale_consistency_report"})["data"]
    assert scale["median_diagonal"] > 0
    arranged = kiln.op({"op": "composition_arrange"})["data"]
    assert arranged["after"]["balance_score"] >= \
        arranged["before"]["balance_score"] - 0.05
    emph = kiln.op({"op": "focal_emphasize", "target": "Head"})["data"]
    assert emph["scale_factor"] > 1.0


def test_interop_prepare_and_bake_detail(kiln):
    _creature(kiln)
    baked = kiln.op({"op": "interop_bake_detail", "size": 128})["data"]
    assert len(baked["baked"]) == 1
    assert baked["refused"] == []
    prep = kiln.op({"op": "interop_prepare", "profile": "godot"})["data"]
    assert prep["score_after"] >= prep["score_before"]


def test_scene_audit_gate_and_repair_pass(kiln):
    _creature(kiln)
    audit = kiln.op({"op": "scene_audit", "profile": "blender"})["data"]
    assert audit["check_count"] == 4
    names = {c["name"] for c in audit["checks"]}
    assert names == {"engine_profile", "roundtrip_zero_unnamed_loss",
                     "lighting", "composition"}
    rt_check = [c for c in audit["checks"]
                if c["name"] == "roundtrip_zero_unnamed_loss"][0]
    assert rt_check["passed"] is True
    repair = kiln.op({"op": "scene_repair_pass",
                      "profile": "blender"})["data"]
    assert repair["actions"]
    assert repair["audit"]["score"] >= audit["score"]
    gate = kiln.op({"op": "scene_gate", "profile": "blender",
                    "min_score": 0.5})["data"]
    assert gate["verdict"] in ("pass", "fail")
    assert gate["passed"] is (gate["score"] >= 0.5)


def test_named_refusals(kiln):
    kiln.op({"op": "new"})
    with pytest.raises(OpFailed):
        kiln.op({"op": "interop_roundtrip", "format": "usd"})
    with pytest.raises(OpFailed):
        kiln.op({"op": "shot_list_check", "shots": []})
    with pytest.raises(OpFailed):
        kiln.op({"op": "lighting_rig_remove", "prefix": "Nope"})
    with pytest.raises(OpFailed):
        kiln.op({"op": "interop_bake_detail"})
    with pytest.raises(OpFailed):
        kiln.op({"op": "camera_framing_check", "camera": "Ghost"})
