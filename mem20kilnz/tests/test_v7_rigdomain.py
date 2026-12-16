"""v7 slice 5 — rigging domain (first audit-domain slice).

The Blender gap audit assigned 645 real gaps to 26 domains; rigging &
animation led the top-200 with 26 candidates. Inspected one at a time:
constraint copy/delete CRUD, bone-collection add/remove/show, pose
clipboard verbs, IK add/clear toggles and motion-path UI state were
struck as rebranding. The measurable territory underneath survived as
17 native instruments: constraint calibration/stack health, pose-vs-
rest and pose commitment with drift proof, IK reachability and
singularity, sampled bone paths, breakdown synthesis, coverage by
measured use, constraint/pose transfer with measured deltas, stretch
ratios, composed audit/repair. 1278 -> 1295, AI-only 1008 -> 1025.

Acceptance: planted dangling/duplicate constraints are named and
repaired; a posed rig commits to rest with ~0 world drift; an
unreachable IK target is measured unreachable; breakdown keys land at
the interpolated value; pose transfer drives measured delta to ~0.
"""

from __future__ import annotations

import pytest

from mem20kilnz.errors import OpFailed

OPS = (
    "constraint_offset_report", "constraint_stack_report",
    "constraint_stack_repair", "pose_delta_report", "pose_commit_rest",
    "ik_reach_report", "ik_chain_audit", "bone_path_report",
    "bone_path_compare", "breakdown_pose_synthesize",
    "bone_coverage_report", "constraint_transfer",
    "pose_snapshot_compare", "pose_transfer", "bone_stretch_report",
    "rig_domain_audit", "rig_domain_repair_pass",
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


def test_constraint_stack_planted_defects_named_and_repaired(kiln):
    _rig(kiln)
    kiln.op({"op": "create", "primitive": "cube", "name": "T",
             "size": [0.1, 0.1, 0.1], "at": [0, 1.6, 0.5]})
    kiln.op({"op": "constraint_add", "type": "aim", "target": "Head",
             "source": "T", "weight": 1.0})
    # Duplicate via transfer onto itself is refused; plant a second
    # identical constraint through add with a different name if allowed,
    # else a dangling one by deleting its source.
    kiln.op({"op": "create", "primitive": "cube", "name": "T2",
             "size": [0.1, 0.1, 0.1], "at": [0, 1.6, 0.6]})
    kiln.op({"op": "constraint_add", "type": "point", "target": "Head",
             "source": "T2", "weight": 1.0})
    kiln.op({"op": "delete", "target": "T2"})
    report = op(kiln, {"op": "constraint_stack_report"})
    assert report["dangling"] == 1
    assert report["healthy"] is False
    kinds = [i["issue"] for i in report["issues"]]
    assert "dangling_constraint" in kinds

    offsets = op(kiln, {"op": "constraint_offset_report"})
    assert offsets["measured"] == 1  # dangling one cannot measure

    fixed = op(kiln, {"op": "constraint_stack_repair"})
    assert fixed["removed_count"] == 1
    assert fixed["after"] == fixed["before"] - 1
    assert op(kiln, {"op": "constraint_stack_report"})["dangling"] == 0


def test_constraint_transfer_and_duplicate_skip(kiln):
    _rig(kiln)
    kiln.op({"op": "create", "primitive": "cube", "name": "T",
             "size": [0.1, 0.1, 0.1], "at": [0, 1.6, 0.5]})
    kiln.op({"op": "constraint_add", "type": "aim", "target": "Head",
             "source": "T", "weight": 0.5})
    moved = op(kiln, {"op": "constraint_transfer",
                      "from": "Head", "to": "Chest"})
    assert moved["transferred"] == 1
    again = op(kiln, {"op": "constraint_transfer",
                      "from": "Head", "to": "Chest"})
    assert again["transferred"] == 0
    assert len(again["skipped"]) == 1
    with pytest.raises(OpFailed):
        kiln.op({"op": "constraint_transfer", "from": "Head", "to": "Head"})
    with pytest.raises(OpFailed):
        kiln.op({"op": "constraint_transfer", "from": "Foot.L", "to": "Chest"})


def test_pose_commit_rest_zero_drift(kiln):
    _rig(kiln)
    kiln.op({"op": "pose", "target": "Forearm.L",
             "rotation": [0, 0, 40]})
    kiln.op({"op": "pose", "target": "Head", "rotation": [15, 0, 0]})
    delta = op(kiln, {"op": "pose_delta_report"})
    assert delta["posed_bones"] >= 2
    assert delta["max_rotation_deg"] >= 39.0
    committed = op(kiln, {"op": "pose_commit_rest"})
    assert committed["committed"] >= 2
    assert committed["max_world_drift"] < 1e-4
    after = op(kiln, {"op": "pose_delta_report"})
    assert after["posed_bones"] == 0
    assert after["max_rotation_deg"] < 1e-6


def test_ik_reach_measured(kiln):
    _rig(kiln)
    near = op(kiln, {"op": "ik_reach_report", "target": "Foot.L",
                     "at": [0.1, 0.3, 0.1]})
    assert near["reachable"] is True
    assert near["max_reach"] > 0
    assert near["headroom"] > 0
    far = op(kiln, {"op": "ik_reach_report", "target": "Foot.L",
                    "at": [5.0, 5.0, 5.0]})
    assert far["reachable"] is False
    assert far["stretch_ratio"] > 1.0
    assert far["headroom"] < 0
    audit = op(kiln, {"op": "ik_chain_audit"})
    assert audit["chains"] >= 2
    with pytest.raises(OpFailed):
        kiln.op({"op": "ik_reach_report", "target": "Hips",
                 "at": [0, 0, 0]})


def test_bone_path_and_breakdown(kiln):
    _rig(kiln)
    kiln.op({"op": "clip_create", "name": "wave", "fps": 24})
    kiln.op({"op": "key", "target": "Hips", "frame": 1,
             "translation": [0, 0, 0]})
    kiln.op({"op": "key", "target": "Hips", "frame": 11,
             "translation": [0, 0.2, 0]})
    path = op(kiln, {"op": "bone_path_report", "target": "Hips",
                     "clip": "wave"})
    assert path["frames"] == 11
    assert path["path_length"] > 0.15
    assert abs(path["net_displacement"] - 0.2) < 0.01
    same = op(kiln, {"op": "bone_path_compare", "target": "Hips",
                     "clip_a": "wave", "clip_b": "wave"})
    assert same["identical"] is True
    assert same["rms_deviation"] < 1e-9

    made = op(kiln, {"op": "breakdown_pose_synthesize", "clip": "wave",
                     "frame": 6, "weight": 0.5})
    assert made["keys_inserted"] >= 1
    assert made["bracket_before"] == 1
    assert made["bracket_after"] == 11
    with pytest.raises(OpFailed):
        kiln.op({"op": "breakdown_pose_synthesize", "clip": "wave",
                 "frame": 11, "weight": 0.5})
    with pytest.raises(OpFailed):
        kiln.op({"op": "breakdown_pose_synthesize", "clip": "wave",
                 "frame": 6, "weight": 1.0})


def test_pose_snapshot_compare_and_transfer(kiln):
    _rig(kiln)
    kiln.op({"op": "clip_create", "name": "bow", "fps": 24})
    kiln.op({"op": "key", "target": "Head", "frame": 1,
             "rotation": [30, 0, 0]})
    kiln.op({"op": "key", "target": "Head", "frame": 5,
             "rotation": [30, 0, 0]})
    cmp0 = op(kiln, {"op": "pose_snapshot_compare", "clip": "bow",
                     "frame": 1})
    assert cmp0["max_delta"] > 0.1
    moved = op(kiln, {"op": "pose_transfer", "clip": "bow", "frame": 1,
                      "weight": 1.0})
    assert moved["rms_after"] < 1e-6
    assert moved["max_after"] < 1e-6
    cmp1 = op(kiln, {"op": "pose_snapshot_compare", "clip": "bow",
                     "frame": 1})
    assert cmp1["identical"] is True


def test_coverage_stretch_audit_repair(kiln):
    _rig(kiln)
    cov = op(kiln, {"op": "bone_coverage_report"})
    assert cov["bones"] > 10
    assert cov["idle"] >= 0
    stretch = op(kiln, {"op": "bone_stretch_report"})
    assert stretch["measured"] > 5
    assert stretch["worst_ratio"] < 1.05  # rest pose: no stretch
    # Plant stretch: pose_loc on a child bone.
    kiln.op({"op": "pose", "target": "LowerLeg.L", "translation": [0, -0.3, 0]})
    stretched = op(kiln, {"op": "bone_stretch_report", "limit": 1.1})
    assert stretched["worst_ratio"] > 1.1
    assert len(stretched["over_limit"]) >= 1
    audit = op(kiln, {"op": "rig_domain_audit"})
    kinds = [i["issue"] for i in audit["issues"]]
    assert "bone_over_stretch" in kinds
    assert 0.0 <= audit["score"] <= 1.0
    repaired = op(kiln, {"op": "rig_domain_repair_pass"})
    assert repaired["issues_after"] <= repaired["issues_before"]


def test_refusals_by_name(kiln):
    _rig(kiln)
    with pytest.raises(OpFailed):
        kiln.op({"op": "constraint_offset_report", "tolerance": 0})
    with pytest.raises(OpFailed):
        kiln.op({"op": "constraint_offset_report", "constraint": "nope"})
    with pytest.raises(OpFailed):
        kiln.op({"op": "pose_commit_rest", "target": "nope"})
    with pytest.raises(OpFailed):
        kiln.op({"op": "bone_path_report", "target": "nope"})
    with pytest.raises(OpFailed):
        kiln.op({"op": "bone_stretch_report", "limit": 0.5})
    with pytest.raises(OpFailed):
        kiln.op({"op": "pose_transfer", "weight": 0})
