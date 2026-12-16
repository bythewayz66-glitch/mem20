"""v8 slice 5 — rigging round 2 (audit domain, second pass).

The v7 re-audit left 23 strong+possible rigging candidates, the
largest remaining pool. Inspected in order against the v7 slice 5
surface (17 rig ops): inverse-correction verbs name constraint state
Kilnz does not carry, IK add/clear name a constraint object Kilnz
does not store, motion-path verbs name stored path state Kilnz
samples on demand, stretch/limit reset name constraint types Kilnz
does not have, and copy/paste/clear/collection CRUD stays struck as
rebranding. The measurable territory underneath survived as 16
native instruments: constraint residual/influence/dependency/bake,
rest-bind staleness audit/repair, IK solver verification, bone axis
and hierarchy measurement, pose symmetry report/repair, whole-rig
motion census, pose ranges over a clip, control-rig staleness, bone
stretch repair, composed round-2 audit. 1466 -> 1497, AI-only
1196 -> 1212.

Acceptance: planted feedback/mutual constraints named with their
cycle; a weight-0 constraint measured inert; bake removes the
constraint and keeps the pose with zero removal drift; a rest move
after bind makes inverse-bind matrices measurably stale and repair
drives deviation to ~0; IK verification measures tip error on a copy
and leaves the scene unposed; planted asymmetry and stretch repair
to measured zero/over-limit-free.
"""

from __future__ import annotations

import pytest

from mem20kilnz.errors import OpFailed

OPS = (
    "constraint_residual_report", "constraint_dependency_audit",
    "constraint_influence_report", "rest_bind_audit", "ik_solve_verify",
    "bone_axis_report", "pose_symmetry_report", "bone_hierarchy_report",
    "bone_motion_census", "pose_range_report", "control_rig_audit",
    "rig_round2_audit", "constraint_bake_pass", "rest_bind_repair",
    "pose_symmetry_repair", "bone_stretch_repair",
)


def op(kiln, payload):
    return kiln.op(payload)["data"]


def _rig(kiln):
    kiln.reset()
    kiln.op({"op": "rig", "kind": "biped"})


def test_op_surface(kiln):
    assert kiln.ping()["ops"] == 1511
    names = kiln.op_names()
    for name in OPS:
        assert name in names


def test_constraint_residual_influence_and_bake(kiln):
    _rig(kiln)
    kiln.op({"op": "create", "primitive": "cube", "name": "T",
             "size": [0.1, 0.1, 0.1], "translation": [0, 1.6, 0.5]})
    kiln.op({"op": "constraint_add", "type": "point", "target": "Head",
             "source": "T", "weight": 1.0})
    kiln.op({"op": "constraint_add", "type": "point", "target": "Chest",
             "source": "T", "weight": 0.0})

    residual = op(kiln, {"op": "constraint_residual_report"})
    assert residual["measured"] == 2
    assert residual["applied"] == 2
    head = [r for r in residual["constraints"]
            if r["target"] == "Head"][0]
    assert head["error_before"] > 0.1
    assert head["error_after"] < 1e-5
    # The weight-0 Chest constraint leaves its full residual.
    assert residual["over_tolerance"] == 1
    assert residual["converged"] is False
    # Read-only: the scene itself was not posed by the simulation.
    assert op(kiln, {"op": "pose_delta_report"})["posed_bones"] == 0

    influence = op(kiln, {"op": "constraint_influence_report"})
    assert influence["inert"] == 1
    chest = [r for r in influence["constraints"]
             if r["target"] == "Chest"][0]
    assert chest["inert"] is True
    assert chest["inert_reason"] == "zero_weight"
    assert influence["worst_influence"] > 0.1

    baked = op(kiln, {"op": "constraint_bake_pass",
                      "constraint": "C_Head_point"})
    assert baked["baked_count"] == 1
    assert baked["remaining_constraints"] == 1
    assert baked["removal_drift"] == 0.0
    assert baked["max_bake_move"] > 0.1
    # The pose stayed where the constraint put it.
    after = op(kiln, {"op": "constraint_residual_report"})
    assert after["measured"] == 1  # only the weight-0 Chest remains


def test_constraint_dependency_feedback_and_cycle(kiln):
    _rig(kiln)
    # Feedback: Chest driven by its own descendant Hand.L.
    kiln.op({"op": "constraint_add", "type": "point", "target": "Chest",
             "source": "Hand.L", "weight": 1.0})
    # Mutual pair / cycle: Head <-> Neck.
    kiln.op({"op": "constraint_add", "type": "orient", "target": "Head",
             "source": "Neck", "weight": 1.0})
    kiln.op({"op": "constraint_add", "type": "orient", "target": "Neck",
             "source": "Head", "weight": 1.0})
    audit = op(kiln, {"op": "constraint_dependency_audit"})
    assert audit["feedback"] >= 1
    assert audit["mutual_pairs"] == 1
    assert audit["cycle_count"] >= 1
    assert audit["healthy"] is False
    kinds = [i["issue"] for i in audit["issues"]]
    assert "feedback_source_descendant" in kinds
    assert "dependency_cycle" in kinds


def test_rest_bind_staleness_planted_and_repaired(kiln):
    _rig(kiln)
    kiln.op({"op": "create", "primitive": "cube", "name": "M",
             "size": [0.1, 0.1, 0.1]})
    kiln.op({"op": "bind", "target": "M"})
    clean = op(kiln, {"op": "rest_bind_audit"})
    assert clean["joints"] == 19
    assert clean["stale_joints"] == 0
    assert clean["max_palette_deviation"] < 1e-5
    # bind_mesh leaves joint_positions empty (measured, not assumed):
    # the audit names the mismatch and repair fills the array.
    assert clean["joint_position_mismatch_meshes"] == 1
    assert clean["healthy"] is False
    filled = op(kiln, {"op": "rest_bind_repair"})
    assert filled["stale_after"] == 0
    assert op(kiln, {"op": "rest_bind_audit"})["healthy"] is True

    # Move the rest root after binding: every inverse-bind goes stale.
    kiln.op({"op": "move", "target": "Hips", "translation": [0, 1.05, 0]})
    stale = op(kiln, {"op": "rest_bind_audit"})
    assert stale["stale_joints"] == 19
    assert stale["max_inv_bind_deviation"] == pytest.approx(0.1, abs=0.01)
    assert stale["healthy"] is False

    fixed = op(kiln, {"op": "rest_bind_repair"})
    assert fixed["stale_before"] == 19
    assert fixed["stale_after"] == 0
    assert fixed["repaired_joints"] == 19
    assert fixed["max_palette_deviation_after"] < 1e-5
    assert op(kiln, {"op": "rest_bind_audit"})["healthy"] is True


def test_ik_solve_verify_measured_and_untouched(kiln):
    _rig(kiln)
    near = op(kiln, {"op": "ik_solve_verify", "target": "Foot.L",
                     "at": [0.1, 0.3, 0.1]})
    assert near["reachable"] is True
    assert near["solved"] is True
    assert near["tip_error"] < 0.01
    assert near["length_deviation"] < 0.01
    far = op(kiln, {"op": "ik_solve_verify", "target": "Foot.L",
                    "at": [5.0, 5.0, 5.0]})
    assert far["reachable"] is False
    assert far["tip_error"] > 1.0
    # Verification ran on a copy: nothing is posed.
    assert op(kiln, {"op": "pose_delta_report"})["posed_bones"] == 0
    with pytest.raises(OpFailed):
        kiln.op({"op": "ik_solve_verify", "target": "Foot.L"})
    with pytest.raises(OpFailed):
        kiln.op({"op": "ik_solve_verify", "target": "Hips",
                 "at": [0, 0, 0]})


def test_axis_hierarchy_and_symmetry(kiln):
    _rig(kiln)
    axis = op(kiln, {"op": "bone_axis_report"})
    assert axis["measured"] == 14  # 19 bones, 5 leaves
    assert axis["misaligned"] == 0
    assert axis["worst_alignment_deg"] < 15.0
    assert axis["non_unit_scale_bones"] == 0

    hier = op(kiln, {"op": "bone_hierarchy_report"})
    assert hier["bones"] == 19
    assert hier["roots"] == 1
    assert hier["root_names"] == ["Hips"]
    assert hier["max_depth"] == 6
    assert hier["leaves"] == 5
    assert hier["longest_chain"][0] == "Hips"
    assert hier["longest_chain"][-1] in ("Hand.L", "Hand.R")
    assert hier["healthy"] is True

    sym = op(kiln, {"op": "pose_symmetry_report"})
    assert sym["pairs"] == 7
    assert sym["symmetric"] is True
    kiln.op({"op": "pose", "target": "Forearm.L",
             "rotation": [0, 0, 40]})
    planted = op(kiln, {"op": "pose_symmetry_report"})
    assert planted["asymmetric"] == 1
    assert planted["worst_rotation_delta_deg"] == pytest.approx(40.0)
    assert planted["worst_pair"] == "Forearm"
    fixed = op(kiln, {"op": "pose_symmetry_repair", "source": "left"})
    assert fixed["asymmetric_before"] == 1
    assert fixed["asymmetric_after"] == 0
    assert fixed["worst_rotation_delta_after_deg"] < 1e-5
    with pytest.raises(OpFailed):
        kiln.op({"op": "pose_symmetry_repair", "source": "sideways"})


def test_motion_census_and_pose_range(kiln):
    _rig(kiln)
    kiln.op({"op": "clip_create", "name": "wave", "fps": 24})
    kiln.op({"op": "key", "target": "Hips", "frame": 1,
             "translation": [0, 0, 0]})
    kiln.op({"op": "key", "target": "Hips", "frame": 11,
             "translation": [0, 0.2, 0]})
    kiln.op({"op": "key", "target": "Head", "frame": 1,
             "rotation": [0, 0, 0]})
    kiln.op({"op": "key", "target": "Head", "frame": 11,
             "rotation": [60, 0, 0]})
    census = op(kiln, {"op": "bone_motion_census", "clip": "wave"})
    assert census["bones"] == 19
    assert census["frames"] == 11
    assert census["still_bones"] == 0  # Hips carries every bone
    assert census["total_path_length"] == pytest.approx(19 * 0.2, abs=0.05)
    assert census["motion_energy_proxy"] > 0
    assert census["fastest_bone"] != ""

    ranges = op(kiln, {"op": "pose_range_report", "clip": "wave",
                       "limit_deg": 45})
    assert ranges["bones_driven"] == 2
    assert ranges["over_limit"] == 1
    assert ranges["worst_bone"] == "Head"
    assert ranges["worst_rotation_magnitude_deg"] == pytest.approx(60.0)
    head = [r for r in ranges["rows"] if r["bone"] == "Head"][0]
    assert head["worst_frame"] == 11
    assert head["over_limit"] is True


def test_control_audit_stretch_repair_and_round2_audit(kiln):
    _rig(kiln)
    clean = op(kiln, {"op": "rig_round2_audit"})
    assert clean["healthy"] is True
    assert clean["score"] == 1.0

    kiln.op({"op": "control_rig", "mode": "ik"})
    ctrl = op(kiln, {"op": "control_rig_audit"})
    assert ctrl["controls"] >= 4
    assert ctrl["orphan_count"] == 0
    assert ctrl["healthy"] is True
    kiln.op({"op": "create", "primitive": "cube", "name": "CTRL_Ghost",
             "size": [0.05, 0.05, 0.05]})
    orphaned = op(kiln, {"op": "control_rig_audit"})
    assert orphaned["orphan_count"] == 1
    assert orphaned["healthy"] is False

    kiln.op({"op": "pose", "target": "LowerLeg.L",
             "translation": [0, -0.3, 0]})
    stretched = op(kiln, {"op": "bone_stretch_report", "limit": 1.1})
    assert stretched["worst_ratio"] > 1.1
    fixed = op(kiln, {"op": "bone_stretch_repair", "limit": 1.1})
    assert fixed["repaired_count"] >= 1
    assert fixed["over_limit_before"] >= 1
    assert fixed["over_limit_after"] == 0
    assert fixed["worst_ratio_after"] <= 1.1

    audit = op(kiln, {"op": "rig_round2_audit"})
    kinds = [i["issue"] for i in audit["issues"]]
    assert "orphan_controls" in kinds
    assert audit["healthy"] is False


def test_refusals_by_name(kiln):
    _rig(kiln)
    with pytest.raises(OpFailed):
        kiln.op({"op": "constraint_residual_report", "tolerance": 0})
    with pytest.raises(OpFailed):
        kiln.op({"op": "constraint_residual_report",
                 "constraint": "nope"})
    with pytest.raises(OpFailed):
        kiln.op({"op": "constraint_influence_report", "epsilon": -1})
    with pytest.raises(OpFailed):
        kiln.op({"op": "constraint_bake_pass", "constraint": "nope"})
    with pytest.raises(OpFailed):
        kiln.op({"op": "rest_bind_audit", "tolerance": 0})
    with pytest.raises(OpFailed):
        kiln.op({"op": "bone_axis_report", "threshold_deg": 91})
    with pytest.raises(OpFailed):
        kiln.op({"op": "pose_range_report", "limit_deg": 0})
    with pytest.raises(OpFailed):
        kiln.op({"op": "bone_motion_census", "clip": "nope"})
    with pytest.raises(OpFailed):
        kiln.op({"op": "control_rig_audit", "tolerance": 0})
    with pytest.raises(OpFailed):
        kiln.op({"op": "bone_stretch_repair", "limit": 0.5})
    with pytest.raises(OpFailed):
        kiln.op({"op": "bone_stretch_repair", "target": "nope"})
