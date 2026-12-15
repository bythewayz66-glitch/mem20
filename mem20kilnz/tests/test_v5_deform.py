"""v5 slice 10 — verification round 2 + deformation quality.

28 new own-design ops: 752 -> 780, AI-only 482 -> 510 of 1,000.
Deep verification (per-bone influence, curve continuity/overshoot,
material energy conservation, mesh mass/inertia), deformation
measurement (posed-vs-rest volume/area/edge stretch, candy-wrapper
twist collapse per cross-section, pose stress test), skin weight
instruments (audit/repair/smooth/prune/transfer/mirror), correctives
(weight-curve sharpening + radial/axial shape delta, gain searched
against measured volume).
Acceptance: elongated-sphere limb twisted 180 degrees about the bone
axis loses ~14% volume; deform_correct cuts the loss by more than
half. Cylinder limb shows candy-wrapper section collapse to ~0.
Planted bad weights (bad sums, orphan, negative, duplicate slot) are
caught by name in skin_weight_audit and fixed by skin_weight_repair.
"""

from __future__ import annotations

import json

import pytest

from mem20kilnz.errors import OpFailed

DEFORM_OPS = (
    "verify_rig_deep", "verify_anim_deep", "verify_material_deep",
    "verify_physics_deep", "skin_weight_audit", "weight_gradient_report",
    "deform_quality_report", "deform_volume_report", "deform_stretch_map",
    "deform_twist_report", "deform_joint_report", "pose_stress_test",
    "deform_compare", "corrective_list", "deform_gate", "deform_audit",
    "skin_weight_repair", "skin_weight_smooth", "skin_weight_prune",
    "skin_weight_transfer", "weight_mirror", "deform_correct",
    "deform_volume_restore", "deform_relax", "corrective_apply",
    "corrective_remove", "pose_stress_repair", "deform_repair_pass",
)


def _limb(kiln, primitive="sphere"):
    kiln.op({"op": "new"})
    kiln.op({"op": "create", "primitive": primitive, "name": "Limb",
             "size": [0.5, 2.0, 0.5], "segments": 24})
    kiln.op({"op": "subdivide", "levels": 2})
    kiln.op({"op": "create", "primitive": "bone", "name": "Lower",
             "translation": [0, -0.8, 0]})
    kiln.op({"op": "create", "primitive": "bone", "name": "Upper",
             "translation": [0, 0.8, 0]})
    kiln.op({"op": "select", "target": "Limb"})
    kiln.op({"op": "skin", "bones": ["Lower", "Upper"], "falloff": 1.0})


def test_op_surface_is_808(kiln):
    assert kiln.ping()["ops"] == 1192
    names = kiln.op_names()
    for name in DEFORM_OPS:
        assert name in names


def test_twist_volume_loss_and_corrective(kiln):
    _limb(kiln)
    twist = kiln.op({"op": "deform_twist_report", "target": "Limb",
                     "bone": "Upper", "axis": "y", "angle": 180})["data"]
    assert twist["volume_loss"] > 0.10
    assert twist["min_section_area_ratio"] < 0.6
    correct = kiln.op({"op": "deform_correct", "target": "Limb",
                       "bone": "Upper", "axis": "y", "angle": 180})["data"]
    assert correct["volume_loss_before"] == pytest.approx(
        twist["volume_loss"], abs=1e-6)
    # Correction cuts the loss by more than half.
    assert correct["volume_loss_after"] < correct["volume_loss_before"] / 2
    quality = kiln.op({"op": "deform_quality_report",
                       "target": "Limb"})["data"]
    assert quality["volume_loss"] == pytest.approx(
        correct["volume_loss_after"], abs=1e-6)
    listed = kiln.op({"op": "corrective_list", "target": "Limb"})["data"]
    assert any(s["corrective"] for s in listed["shape_keys"])


def test_cylinder_candy_wrapper_detected(kiln):
    _limb(kiln, primitive="cylinder")
    twist = kiln.op({"op": "deform_twist_report", "target": "Limb",
                     "bone": "Upper", "axis": "y", "angle": 180})["data"]
    assert twist["candy_wrapper"] is True
    assert twist["min_section_area_ratio"] < 0.01
    assert twist["volume_loss"] > 0.6
    correct = kiln.op({"op": "deform_correct", "target": "Limb",
                       "bone": "Upper", "axis": "y", "angle": 180})["data"]
    assert correct["volume_loss_after"] < correct["volume_loss_before"]


def test_pose_stress_and_repair(kiln):
    _limb(kiln)
    stress = kiln.op({"op": "pose_stress_test", "target": "Limb"})["data"]
    assert stress["worst_volume_loss"] > 0.10
    assert stress["worst_joint"] in ("Lower", "Upper")
    repair = kiln.op({"op": "pose_stress_repair", "target": "Limb"})["data"]
    assert repair["worst_volume_loss_after"] < \
        repair["worst_volume_loss_before"]


def test_planted_bad_weights_caught_and_repaired(kiln, tmp_path):
    _limb(kiln)
    path = tmp_path / "limb.json"
    kiln.save(str(path))
    doc = json.loads(path.read_text())
    skin = doc["meshes"][0]["skin"]
    skin[0]["w"] = [0.3, 0.3, 0.0, 0.0]        # bad sum
    skin[1]["w"] = [0.0, 0.0, 0.0, 0.0]        # orphan
    skin[2]["w"] = [1.2, -0.2, 0.0, 0.0]       # over-one + negative
    skin[3]["j"] = [0, 0, 0, 0]
    skin[3]["w"] = [0.5, 0.5, 0.0, 0.0]        # duplicate slot
    path.write_text(json.dumps(doc))
    kiln.open(str(path))
    audit = kiln.op({"op": "skin_weight_audit", "target": "Limb"})["data"]
    assert audit["bad_sum"] >= 1
    assert audit["orphan_verts"] >= 1
    assert audit["negative_weights"] >= 1
    assert audit["duplicate_slots"] >= 1
    repair = kiln.op({"op": "skin_weight_repair", "target": "Limb"})["data"]
    assert repair["after"]["bad_sum"] == 0
    assert repair["after"]["orphan_verts"] == 0
    assert repair["after"]["negative_weights"] == 0
    assert repair["after"]["duplicate_slots"] == 0
    assert repair["orphans_fixed"] >= 1


def test_verify_deep_family(kiln):
    _limb(kiln)
    rig = kiln.op({"op": "verify_rig_deep"})["data"]
    assert rig["bone_count"] == 2
    assert rig["orphan_bones"] == 0
    assert all(b["influenced_verts"] > 0 for b in rig["bones"])
    physics = kiln.op({"op": "verify_physics_deep", "target": "Limb",
                       "density": 1000, "mass": 1.0})["data"]
    assert physics["abs_volume"] > 0
    assert physics["mass"] == pytest.approx(
        physics["abs_volume"] * 1000, rel=1e-6)
    assert physics["inertia_diag"][1] < physics["inertia_diag"][0]
    assert physics["density_plausible"] is False  # 1 kg in that volume
    material = kiln.op({"op": "verify_material_deep"})["data"]
    assert material["materials"]
    assert all(m["energy_out_worst_channel"] <= 1.001
               for m in material["materials"])
    anim = kiln.op({"op": "verify_anim_deep"})["data"]
    assert anim["finding_count"] == 0


def test_weight_instruments_and_gate(kiln):
    _limb(kiln)
    smooth = kiln.op({"op": "skin_weight_smooth", "target": "Limb",
                      "iterations": 3, "strength": 0.5})["data"]
    assert smooth["gradient_mean_after"] <= smooth["gradient_mean_before"]
    prune = kiln.op({"op": "skin_weight_prune", "target": "Limb",
                     "threshold": 0.05})["data"]
    assert prune["after"]["bad_sum"] == 0
    gate = kiln.op({"op": "deform_gate", "target": "Limb"})
    assert gate["data"]["passed"] is True
    audit = kiln.op({"op": "deform_audit", "target": "Limb"})["data"]
    assert audit["score"] >= 0.8
    joint = kiln.op({"op": "deform_joint_report", "target": "Limb"})["data"]
    assert len(joint["joints"]) == 2
    volume = kiln.op({"op": "deform_volume_report"})["data"]
    assert volume["total_volume_ratio"] == pytest.approx(1.0, abs=0.01)


def test_named_refusals(kiln):
    kiln.op({"op": "new"})
    kiln.op({"op": "create", "primitive": "cube", "name": "Box"})
    with pytest.raises(OpFailed):
        kiln.op({"op": "skin_weight_audit", "target": "Box"})
    with pytest.raises(OpFailed):
        kiln.op({"op": "deform_twist_report", "target": "Box",
                 "bone": "Nope", "axis": "y", "angle": 180})
    with pytest.raises(OpFailed):
        kiln.op({"op": "corrective_remove", "target": "Box",
                 "name": "corrective_missing"})
