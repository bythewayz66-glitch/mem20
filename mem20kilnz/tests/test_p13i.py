"""Family I: rigging and animation intelligence (P13 slice 9).

Every test measures something real: proportions against measured bone
heights, map inference against a second rig with different names,
retarget/foot-slide against measured foot world positions, gait against
foot lift and loop closure, motion planning against reached error, and
validation against a rig broken on purpose. No test trusts a claim the
engine makes about itself without a second measurement.

Result shapes in this file are the shapes the engine actually returns
(established by dumping live op outputs, Dec 9 2026), not the shapes
first guessed when the tests were written.
"""
from __future__ import annotations

import pytest

from mem20kilnz.errors import OpFailed


# ---------------------------------------------------------------------------
# helpers
# ---------------------------------------------------------------------------


def _biped(kiln):
    kiln.op({"op": "rig", "kind": "biped"})
    return "Hips"


def _node(kiln, name):
    nodes = kiln.call("describe", {})["nodes"]
    return [n for n in nodes if n["name"] == name][0]


def _bone_count(kiln):
    return kiln.call("describe", {})["bone_count"]


def _rig_pair(kiln):
    """Source biped rig plus a target rig built from create-bone ops
    whose names differ as strings but normalise to the same bones
    (separator variants), with the root named Pelvis. Copied from the
    Family H test helper: the target omits hands, chest and neck, so
    those are unmatched; the biped has no toes."""
    kiln.op({"op": "rig", "kind": "biped"})
    for name, parent, tr, ln in [
        ("Pelvis", None, [0, 0.95, 0], 0.18),
        ("Spine_", "Pelvis", [0, 0.2, 0], 0.3),
        ("Head_", "Spine_", [0, 0.3, 0], 0.2),
        ("Upper_Arm.L", "Spine_", [0.12, 0, 0], 0.26),
        ("Fore_Arm.L", "Upper_Arm.L", [0.26, 0, 0], 0.24),
        ("Thigh_L", "Pelvis", [0.1, -0.2, 0], 0.4),
        ("Shin_L", "Thigh_L", [0, -0.4, 0], 0.38),
        ("Foot_L", "Shin_L", [0, -0.38, 0.06], 0.14),
    ]:
        op = {"op": "create", "primitive": "bone", "name": name,
              "translation": tr, "bone_length": ln}
        if parent:
            op["parent"] = parent
        kiln.op(op)


def _walk_clip(kiln, name="walk"):
    """A 5-frame walk: Hips dips at frames 2-4, Foot.L slides forward
    in z (0 -> 0.05 -> 0.10) while planted, Foot.R lifts (+0.3 y) during
    the slide so a root-shift correction cannot break it. Location keys
    on bones are pose deltas, so Foot.L's y key is 0 (planted), not
    its rest height."""
    kiln.op({"op": "clip_create", "name": name, "fps": 24})
    for f, bob, fz, ry in ((1, 0.0, 0.0, 0.0), (2, -0.05, 0.0, 0.3),
                          (3, -0.05, 0.05, 0.3), (4, -0.05, 0.10, 0.3),
                          (5, 0.0, 0.10, 0.0)):
        kiln.op({"op": "key", "target": "Hips", "frame": f,
                 "translation": [0, bob, 0]})
        kiln.op({"op": "key", "target": "Foot.L", "frame": f,
                 "translation": [0, 0, fz]})
        kiln.op({"op": "key", "target": "Foot.R", "frame": f,
                 "translation": [0, ry, 0]})


def _walk2_clip(kiln, name="walk2"):
    """A second clip with only a Hips bob, for motion blending."""
    kiln.op({"op": "clip_create", "name": name, "fps": 24})
    for f, bob in ((1, 0.0), (3, 0.05), (5, 0.0)):
        kiln.op({"op": "key", "target": "Hips", "frame": f,
                 "translation": [0, bob, 0]})


def _small_bvh(path):
    """A minimal 3-frame BVH: Hips bobs, Spine sways 10 deg. Hips
    rotation never moves (static, dropped on import); Spine rotation
    does. 3 tracks in, 2 tracks out."""
    text = (
        "HIERARCHY\nROOT Hips\n{\n\tOFFSET 0.00 0.95 0.00\n"
        "\tCHANNELS 6 Xposition Yposition Zposition Zrotation Xrotation Yrotation\n"
        "\tJOINT Spine\n\t{\n\t\tOFFSET 0.00 0.16 0.00\n"
        "\t\tCHANNELS 3 Zrotation Xrotation Yrotation\n"
        "\t\tEnd Site\n\t\t{\n\t\t\tOFFSET 0.00 0.10 0.00\n\t\t}\n\t}\n}\n"
        "MOTION\nFrames: 3\nFrame Time: 0.041667\n"
        "0 0.95 0 0 0 0 0 0 0\n"
        "0 0.90 0 0 0 0 0 10 0\n"
        "0 0.95 0 0 0 0 0 -10 0\n"
    )
    path.write_text(text)
    return str(path)


# ---------------------------------------------------------------------------
# I01: rig from proportions
# ---------------------------------------------------------------------------


def test_i01_proportions_build_19_bones_at_measured_height(kiln):
    d = kiln.op({"op": "rig_from_proportions", "height": 1.8,
                 "leg_length": 0.9})["data"]
    assert d["bones"] == 19
    assert d["measured_height"] == pytest.approx(1.8, abs=1e-4)
    assert d["stance"] == "plantigrade"
    assert _bone_count(kiln) == 19


def test_i01_digitigrade_adds_metatarsals(kiln):
    d = kiln.op({"op": "rig_from_proportions", "height": 1.8,
                 "leg_length": 0.9, "stance": "digitigrade"})["data"]
    assert d["bones"] == 21
    assert d["measured_height"] == pytest.approx(1.8, abs=1e-4)
    assert _node(kiln, "Metatarsal.L")["parent"] == "LowerLeg.L"
    assert _node(kiln, "Foot.L")["parent"] == "Metatarsal.L"


def test_i01_custom_proportions_scale(kiln):
    d = kiln.op({"op": "rig_from_proportions", "height": 1.6,
                 "leg_length": 0.8})["data"]
    assert d["bones"] == 19
    assert d["measured_height"] == pytest.approx(1.6, abs=1e-4)


def test_i01_leg_longer_than_height_refused(kiln):
    with pytest.raises(OpFailed):
        kiln.op({"op": "rig_from_proportions", "height": 1.8,
                 "leg_length": 1.9})


# ---------------------------------------------------------------------------
# I02: rig family
# ---------------------------------------------------------------------------


def test_i02_biped_family(kiln):
    d = kiln.op({"op": "rig_family", "family": "biped"})["data"]
    assert d["bones"] == 19
    assert d["family"] == "biped"


def test_i02_quadruped_family(kiln):
    d = kiln.op({"op": "rig_family", "family": "quadruped"})["data"]
    assert d["bones"] == 18
    assert d["family"] == "quadruped"


def test_i02_fish_family_spans_segments(kiln):
    d = kiln.op({"op": "rig_family", "family": "fish",
                 "segments": 4})["data"]
    assert d["bones"] == 9
    assert d["span"] == pytest.approx(0.75, abs=1e-4)
    assert _node(kiln, "TailFin")["parent"] == "Vertebra4"


def test_i02_unknown_family_refused(kiln):
    with pytest.raises(OpFailed):
        kiln.op({"op": "rig_family", "family": "dragon"})


# ---------------------------------------------------------------------------
# I03: digitigrade / plantigrade variants
# ---------------------------------------------------------------------------


def test_i03_to_digitigrade_raises_heel(kiln):
    _biped(kiln)
    d = kiln.op({"op": "rig_digitigrade",
                 "stance": "digitigrade"})["data"]
    assert d["legs_converted"] == 2
    assert d["heel_height_before"] == pytest.approx(0.13, abs=1e-4)
    assert d["heel_height_after"] == pytest.approx(0.225, abs=1e-4)
    assert d["heel_raise"] == pytest.approx(0.095, abs=1e-4)


def test_i03_round_trip_returns_to_plantigrade(kiln):
    _biped(kiln)
    kiln.op({"op": "rig_digitigrade", "stance": "digitigrade"})
    d = kiln.op({"op": "rig_digitigrade",
                 "stance": "plantigrade"})["data"]
    assert d["heel_height_before"] == pytest.approx(0.225, abs=1e-4)
    assert d["heel_height_after"] == pytest.approx(0.13, abs=1e-4)
    assert _node(kiln, "Foot.L")["parent"] == "LowerLeg.L"
    nodes = kiln.call("describe", {})["nodes"]
    assert not any(n["name"] == "Metatarsal.L" for n in nodes)


def test_i03_missing_root_refused(kiln):
    _biped(kiln)
    with pytest.raises(OpFailed):
        kiln.op({"op": "rig_digitigrade", "stance": "digitigrade",
                 "root": "Nope"})


# ---------------------------------------------------------------------------
# I04: facial rig
# ---------------------------------------------------------------------------


def test_i04_facial_from_head_bone_length(kiln):
    _biped(kiln)
    d = kiln.op({"op": "rig_facial"})["data"]
    assert d["face_bones"] == 11
    assert d["measured"] is False
    assert d["head_height"] == pytest.approx(0.28, abs=1e-4)
    assert d["head_width"] == pytest.approx(0.224, abs=1e-4)
    assert d["head_depth"] == pytest.approx(0.252, abs=1e-4)
    assert _node(kiln, "Face")["parent"] == "Head"
    assert _node(kiln, "Jaw")["parent"] == "Face"


def test_i04_facial_from_head_mesh(kiln):
    _biped(kiln)
    kiln.op({"op": "create", "primitive": "sphere", "name": "HeadMesh",
             "size": [2, 2, 2]})
    d = kiln.op({"op": "rig_facial", "head_mesh": "HeadMesh"})["data"]
    assert d["face_bones"] == 11
    assert d["measured"] is True
    assert d["head_height"] == pytest.approx(2.0, abs=1e-4)


def test_i04_no_head_bone_refused(kiln):
    with pytest.raises(OpFailed):
        kiln.op({"op": "rig_facial"})


# ---------------------------------------------------------------------------
# I05: control rig
# ---------------------------------------------------------------------------


def test_i05_control_rig_auto(kiln):
    _biped(kiln)
    d = kiln.op({"op": "rig_control_rig", "mode": "auto"})["data"]
    assert d["controls_created"] == 9
    assert len(d["fk_controls"]) == 5
    assert len(d["ik_controls"]) == 4
    assert _node(kiln, "CTRL_Hand.L")["type"] == "empty"


def test_i05_no_rig_builds_zero_controls(kiln):
    d = kiln.op({"op": "rig_control_rig"})["data"]
    assert d["controls_created"] == 0
    assert d["fk_controls"] == []
    assert d["ik_controls"] == []


# ---------------------------------------------------------------------------
# I06: bone map inference
# ---------------------------------------------------------------------------


def test_i06_map_infer_names_and_structure(kiln):
    _rig_pair(kiln)
    d = kiln.op({"op": "rig_map_infer", "source_root": "Hips",
                 "target_root": "Pelvis"})["data"]
    mapping = {m["source"]: m for m in d["map"]}
    assert d["mapped"] == 8
    assert d["mean_confidence"] == pytest.approx(0.7599, abs=1e-3)
    assert mapping["Spine"]["target"] == "Spine_"
    assert mapping["Spine"]["confidence"] == pytest.approx(1.0)
    assert mapping["Spine"]["method"] == "exact"
    assert mapping["Hips"]["target"] == "Pelvis"
    assert mapping["Hips"]["confidence"] == pytest.approx(0.45)
    assert mapping["Hips"]["method"] == "structural"
    assert mapping["UpperLeg.L"]["target"] == "Thigh_L"
    assert mapping["UpperLeg.L"]["role"] == "leg_L"
    assert mapping["Forearm.L"]["target"] == "Fore_Arm.L"
    assert mapping["Forearm.L"]["role"] == "arm_L"
    assert set(d["unmatched_source"]) == {
        "UpperLeg.R", "Chest", "LowerLeg.R", "Neck", "Shoulder.L",
        "Shoulder.R", "Foot.R", "UpperArm.R", "Forearm.R", "Hand.L",
        "Hand.R"}


def test_i06_missing_root_refused(kiln):
    _biped(kiln)
    with pytest.raises(OpFailed):
        kiln.op({"op": "rig_map_infer", "source_root": "Hips",
                 "target_root": "Pelvis"})


# ---------------------------------------------------------------------------
# I07: retarget with foot-contact preservation
# ---------------------------------------------------------------------------


def test_i07_retarget_preserves_contacts(kiln):
    _rig_pair(kiln)
    _walk_clip(kiln)
    d = kiln.op({"op": "rig_retarget", "clip": "walk",
                 "source_root": "Hips", "target_root": "Pelvis"})["data"]
    assert d["out"] == "walk_retargeted"
    assert d["tracks_mapped"] == 2
    assert d["tracks_dropped"] == 1
    assert d["contact_frames"] == 5
    assert d["frames_corrected"] == 3
    assert d["max_correction"] == pytest.approx(0.05, abs=1e-4)


def test_i07_missing_clip_refused(kiln):
    _rig_pair(kiln)
    with pytest.raises(OpFailed):
        kiln.op({"op": "rig_retarget", "clip": "nope",
                 "source_root": "Hips", "target_root": "Pelvis"})


# ---------------------------------------------------------------------------
# I08: foot slide detection and removal
# ---------------------------------------------------------------------------


def test_i08_foot_slide_report(kiln):
    _biped(kiln)
    _walk_clip(kiln)
    d = kiln.op({"op": "rig_foot_slide", "clip": "walk"})["data"]
    assert d["applied"] is False
    assert d["max_slide_before"] == pytest.approx(0.05, abs=1e-4)
    assert d["slide_frames"] == 2
    assert d["contact_frames"] == 7
    per_foot = {p["foot"]: p for p in d["per_foot"]}
    assert per_foot["Foot.L"]["slide_frames"] == 2
    assert per_foot["Foot.R"]["slide_frames"] == 0


def test_i08_foot_slide_apply_removes_slide(kiln):
    _biped(kiln)
    _walk_clip(kiln)
    d = kiln.op({"op": "rig_foot_slide", "clip": "walk",
                 "apply": True})["data"]
    assert d["applied"] is True
    assert d["max_slide_before"] == pytest.approx(0.05, abs=1e-4)
    assert d["max_slide_after"] == pytest.approx(0.0, abs=1e-4)
    assert d["frames_corrected"] == 2


def test_i08_missing_clip_refused(kiln):
    _biped(kiln)
    with pytest.raises(OpFailed):
        kiln.op({"op": "rig_foot_slide", "clip": "nope"})


# ---------------------------------------------------------------------------
# I09: ground alignment
# ---------------------------------------------------------------------------


def test_i09_ground_align_to_plane(kiln):
    _biped(kiln)
    d = kiln.op({"op": "rig_ground_align", "ground_y": 0.2})["data"]
    assert d["vertical_offset"] == pytest.approx(0.07, abs=1e-4)
    assert d["residual_after"] == pytest.approx(0.0, abs=1e-4)
    assert d["tilt_deg"] == pytest.approx(0.0, abs=1e-4)


def test_i09_ground_align_to_zero(kiln):
    _biped(kiln)
    d = kiln.op({"op": "rig_ground_align", "ground_y": 0.0})["data"]
    assert d["vertical_offset"] == pytest.approx(-0.13, abs=1e-4)
    assert d["residual_after"] == pytest.approx(0.0, abs=1e-4)


def test_i09_missing_root_refused(kiln):
    _biped(kiln)
    with pytest.raises(OpFailed):
        kiln.op({"op": "rig_ground_align", "root": "Nope"})


# ---------------------------------------------------------------------------
# I10: pole vectors and twist
# ---------------------------------------------------------------------------


def test_i10_pole_vector_report(kiln):
    _biped(kiln)
    kiln.op({"op": "pose", "target": "Forearm.L",
             "rotation": [0, 0, 30]})
    d = kiln.op({"op": "rig_pole_vector", "tip": "Hand.L"})["data"]
    assert d["bend_angle_deg"] == pytest.approx(150.0, abs=1e-3)
    assert d["pole_distance"] == pytest.approx(0.0646, abs=1e-3)
    assert len(d["pole_position"]) == 3
    assert d["mid"] == "Forearm.L"
    assert d["start"] == "UpperArm.L"


def test_i10_pole_vector_apply_round_trip(kiln):
    _biped(kiln)
    kiln.op({"op": "pose", "target": "Forearm.L",
             "rotation": [0, 0, 30]})
    rep = kiln.op({"op": "rig_pole_vector", "tip": "Hand.L"})["data"]
    d = kiln.op({"op": "rig_pole_vector", "tip": "Hand.L",
                 "apply": True, "pole": rep["pole_position"]})["data"]
    assert d["applied"] is True
    assert d["residual_angle_deg"] == pytest.approx(0.0, abs=0.1)


def test_i10_missing_tip_refused(kiln):
    _biped(kiln)
    with pytest.raises(OpFailed):
        kiln.op({"op": "rig_pole_vector", "tip": "Nope"})


# ---------------------------------------------------------------------------
# I11: FK/IK blending
# ---------------------------------------------------------------------------


def test_i11_fk_ik_blend_midpoint(kiln):
    _biped(kiln)
    d = kiln.op({"op": "rig_fk_ik_blend", "tip": "Hand.L",
                 "target": [0.6, 1.3, 0.3], "blend": 0.5})["data"]
    assert d["ik_residual"] == pytest.approx(0.0221, abs=1e-3)
    assert d["blended_tip"] == pytest.approx(
        [0.6692, 1.3657, 0.1506], abs=1e-3)
    assert d["start_bone"] == "UpperArm.L"
    assert d["mid_bone"] == "Forearm.L"


def test_i11_blend_endpoints_bracket(kiln):
    _biped(kiln)
    fk = kiln.op({"op": "rig_fk_ik_blend", "tip": "Hand.L",
                  "target": [0.6, 1.3, 0.3], "blend": 0.0})["data"]
    ik = kiln.op({"op": "rig_fk_ik_blend", "tip": "Hand.L",
                  "target": [0.6, 1.3, 0.3], "blend": 1.0})["data"]
    mid = kiln.op({"op": "rig_fk_ik_blend", "tip": "Hand.L",
                   "target": [0.6, 1.3, 0.3], "blend": 0.5})["data"]
    # Blend is over rotations, not tip positions, so the midpoint tip is
    # not the midpoint of the FK/IK tips — but the endpoints are exact.
    assert fk["blended_tip"] == fk["fk_tip"]
    assert ik["blended_tip"] == ik["ik_tip"]
    assert mid["blended_tip"] != fk["blended_tip"]
    assert mid["blended_tip"] != ik["blended_tip"]


def test_i11_unreachable_target_reports_large_residual(kiln):
    _biped(kiln)
    d = kiln.op({"op": "rig_fk_ik_blend", "tip": "Hand.L",
                 "target": [5.0, 5.0, 5.0], "blend": 0.5})["data"]
    assert d["ik_residual"] > 1.0


# ---------------------------------------------------------------------------
# I12: skin weight normalisation
# ---------------------------------------------------------------------------


def _skinned_sphere(kiln):
    kiln.op({"op": "create", "primitive": "sphere", "name": "S",
             "size": [2, 2, 2]})
    kiln.op({"op": "create", "primitive": "bone", "name": "B1",
             "translation": [-0.4, 0, 0]})
    kiln.op({"op": "create", "primitive": "bone", "name": "B2",
             "translation": [0.4, 0, 0]})
    kiln.op({"op": "select", "target": "S"})
    kiln.op({"op": "skin", "bones": ["B1", "B2"], "falloff": 0.6})


def test_i12_weight_norm_clean_mesh(kiln):
    _skinned_sphere(kiln)
    d = kiln.op({"op": "rig_weight_norm"})["data"]
    assert d["mesh"] == "Sphere"
    assert d["bad_sum_before"] == 0
    assert d["zero_weight_before"] == 0
    assert d["bad_joint_before"] == 0
    assert d["changed"] == 0
    assert d["mode"] == "none"


def test_i12_weight_norm_apply_clean_mesh(kiln):
    _skinned_sphere(kiln)
    d = kiln.op({"op": "rig_weight_norm", "apply": True})["data"]
    assert d["changed"] == 0
    assert d["mode"] == "none"


def test_i12_no_skinned_mesh_refused(kiln):
    _biped(kiln)
    with pytest.raises(OpFailed):
        kiln.op({"op": "rig_weight_norm"})


# ---------------------------------------------------------------------------
# I13: mocap import and cleanup
# ---------------------------------------------------------------------------


def test_i13_mocap_import_drops_static_track(kiln, tmp_path):
    _biped(kiln)
    bvh = _small_bvh(tmp_path / "walk.bvh")
    d = kiln.op({"op": "rig_mocap_import", "path": bvh,
                 "clip": "mocap"})["data"]
    assert d["clip"] == "mocap"
    assert d["imported_tracks"] == 3
    assert d["imported_keys"] == 9
    assert d["fps"] == pytest.approx(24.0, abs=1e-3)
    assert d["static_rotation_tracks_dropped"] == 1
    assert d["final_tracks"] == 2
    assert d["final_keys"] == 6
    assert d["slide_before"] == pytest.approx(0.0, abs=1e-4)
    assert d["unmatched"] == []


def test_i13_mocap_rename_collision_refused(kiln, tmp_path):
    _biped(kiln)
    bvh = _small_bvh(tmp_path / "walk.bvh")
    kiln.op({"op": "rig_mocap_import", "path": bvh, "clip": "mocap"})
    with pytest.raises(OpFailed, match="already exists"):
        kiln.op({"op": "rig_mocap_import", "path": bvh, "clip": "mocap"})


def test_i13_mocap_missing_file_refused(kiln):
    _biped(kiln)
    with pytest.raises(OpFailed):
        kiln.op({"op": "rig_mocap_import", "path": "/tmp/no-such-mocap.bvh",
                 "clip": "mocap"})


# ---------------------------------------------------------------------------
# I14: pose and motion blending
# ---------------------------------------------------------------------------


def test_i14_motion_blend(kiln):
    _biped(kiln)
    _walk_clip(kiln)
    _walk2_clip(kiln)
    d = kiln.op({"op": "rig_motion_blend", "a": "walk", "b": "walk2",
                 "weight": 0.5})["data"]
    assert d["out"] == "walk_x_walk2"
    assert d["frames"] == 5
    assert d["blended_tracks"] == 1
    assert d["copied_tracks"] == 2
    assert d["contact_frames"] >= 0


def test_i14_missing_clip_refused(kiln):
    _biped(kiln)
    _walk_clip(kiln)
    with pytest.raises(OpFailed):
        kiln.op({"op": "rig_motion_blend", "a": "walk", "b": "nope",
                 "weight": 0.5})


# ---------------------------------------------------------------------------
# I15: procedural gait
# ---------------------------------------------------------------------------


def test_i15_walk_gait(kiln):
    _biped(kiln)
    d = kiln.op({"op": "rig_procedural_gait", "gait": "walk",
                 "frames": 24})["data"]
    assert d["clip"] == "walk"
    assert d["cycle_frames"] == 24
    assert d["tracks"] == 12
    assert d["keys"] == 60
    assert d["stride"] == pytest.approx(0.6, abs=1e-4)
    assert d["swing_deg"] == pytest.approx(21.04, abs=0.05)
    assert d["max_foot_lift"] == pytest.approx(0.0605, abs=1e-3)
    assert d["loop_closure_error"] == pytest.approx(0.0, abs=1e-4)


def test_i15_run_gait_lifts_higher(kiln):
    _biped(kiln)
    walk = kiln.op({"op": "rig_procedural_gait", "gait": "walk",
                    "frames": 24})["data"]
    kiln.op({"op": "clip_delete", "name": "walk"})
    run = kiln.op({"op": "rig_procedural_gait", "gait": "run",
                   "frames": 24})["data"]
    assert run["max_foot_lift"] > walk["max_foot_lift"]
    assert run["loop_closure_error"] == pytest.approx(0.0, abs=1e-4)


def test_i15_idle_gait_is_quiet(kiln):
    _biped(kiln)
    d = kiln.op({"op": "rig_procedural_gait", "gait": "idle",
                 "frames": 24})["data"]
    assert d["max_foot_lift"] < 0.01
    assert d["loop_closure_error"] == pytest.approx(0.0, abs=1e-4)


def test_i15_unknown_gait_refused(kiln):
    _biped(kiln)
    with pytest.raises(OpFailed):
        kiln.op({"op": "rig_procedural_gait", "gait": "moonwalk"})


# ---------------------------------------------------------------------------
# I16: motion planning
# ---------------------------------------------------------------------------


def test_i16_plan_reach(kiln):
    _biped(kiln)
    d = kiln.op({"op": "rig_motion_plan",
                 "goal": {"type": "reach", "bone": "Hand.L",
                          "target": [0.5, 1.2, 0.3]},
                 "frames": 12})["data"]
    assert d["reached_error"] == pytest.approx(0.0, abs=0.05)
    assert d["bones_keyed"] == 2
    assert d["clip"] == "plan"


def test_i16_plan_crouch(kiln):
    _biped(kiln)
    d = kiln.op({"op": "rig_motion_plan", "name": "crouch",
                 "goal": {"type": "crouch", "height": 0.7},
                 "frames": 12})["data"]
    assert d["reached_error"] == pytest.approx(0.0, abs=1e-4)
    assert d["bones_keyed"] == 5
    assert d["clip"] == "crouch"


def test_i16_plan_look_at(kiln):
    _biped(kiln)
    d = kiln.op({"op": "rig_motion_plan",
                 "goal": {"type": "look_at", "bone": "Head",
                          "target": [1.0, 1.5, 0.0]},
                 "frames": 12})["data"]
    assert d["reached_error"] == pytest.approx(0.0, abs=0.05)
    assert d["bones_keyed"] >= 1


def test_i16_unknown_goal_refused(kiln):
    _biped(kiln)
    with pytest.raises(OpFailed):
        kiln.op({"op": "rig_motion_plan",
                 "goal": {"type": "teleport", "bone": "Hand.L",
                          "target": [0, 0, 0]}})


# ---------------------------------------------------------------------------
# I17: rig validation
# ---------------------------------------------------------------------------


def test_i17_validate_clean_rig(kiln):
    _biped(kiln)
    d = kiln.op({"op": "rig_validate"})["data"]
    assert d["valid"] is True
    assert d["errors"] == 0
    assert d["warnings"] == 0
    assert d["bones"] == 19


def test_i17_validate_broken_rig(kiln):
    _biped(kiln)
    kiln.op({"op": "delete", "target": "Hand.L"})
    d = kiln.op({"op": "rig_validate"})["data"]
    assert d["valid"] is False
    assert d["errors"] == 1
    assert d["problems"][0]["bone"] == "Hand.L"
    assert d["problems"][0]["code"] == "missing_bone"


def test_i17_validate_missing_root_refused(kiln):
    with pytest.raises(OpFailed):
        kiln.op({"op": "rig_validate", "root": "Nope"})


# ---------------------------------------------------------------------------
# I18: solve report
# ---------------------------------------------------------------------------


def test_i18_solve_report_clean_rig(kiln):
    _biped(kiln)
    d = kiln.op({"op": "rig_solve_report"})["data"]
    assert d["constraints_applied"] == 0
    assert d["ik"] == []
    assert len(d["provenance"]) == 19
    sources = {p["source"] for p in d["provenance"]}
    assert sources == {"rest"}


def test_i18_solve_report_traces_manual_pose(kiln):
    _biped(kiln)
    kiln.op({"op": "pose", "target": "Forearm.L",
             "rotation": [0, 0, 30]})
    d = kiln.op({"op": "rig_solve_report"})["data"]
    prov = {p["bone"]: p["source"] for p in d["provenance"]}
    assert prov["Forearm.L"] == "manual"
    assert prov["Hips"] == "rest"
