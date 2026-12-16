"""v6 slice 1 — animation depth: motion quality measured.

34 new own-design ops: 920 -> 988, AI-only 650 -> 684 of 1,000.
Clips are sampled through the real evaluation path and composed to
world positions; spacing evenness (metronome timing), arcs,
anticipation/follow-through ratios, foot contact/slide intervals,
loop seams in position and velocity, timing charts, L/R phase lag
and retarget fidelity are measured with stated models, and repairs
report before/after numbers.

Acceptance: a planted foot slide + loop seam + robotic even
spacing are caught by name with numbers and repaired measurably;
retarget deviation is scored.
"""

from __future__ import annotations

import pytest

from mem20kilnz.errors import OpFailed

MOTION_OPS = (
    "motion_quality_report", "motion_arc_report", "motion_spacing_report",
    "motion_velocity_report", "motion_acceleration_report",
    "motion_anticipation_report", "motion_followthrough_report",
    "foot_slide_report", "foot_contact_report", "loop_quality_report",
    "loop_seam_report", "retarget_fidelity_report", "timing_chart_report",
    "motion_hold_report", "motion_symmetry_report", "motion_energy_report",
    "motion_compare", "motion_audit", "motion_gate",
    "motion_smooth_repair", "motion_arc_repair", "motion_spacing_repair",
    "motion_anticipation_add", "motion_followthrough_add",
    "foot_slide_repair", "loop_repair", "motion_retarget_apply",
    "timing_retime", "motion_hold_add", "motion_ease_apply",
    "motion_key_reduce", "motion_bake_sampled", "motion_mirror_clip",
    "motion_repair_pass",
)


def _node(kiln, name):
    kiln.op({"op": "create", "primitive": "cube", "name": name,
             "size": [0.2, 0.2, 0.2]})


def _keys(kiln, clip, target, keys):
    kiln.op({"op": "clip_create", "name": clip})
    for frame, loc in keys:
        kiln.op({"op": "key", "target": target, "frame": frame,
                 "translation": loc})


def test_op_surface_is_954(kiln):
    assert kiln.ping()["ops"] == 1574
    names = kiln.op_names()
    for name in MOTION_OPS:
        assert name in names


def test_acceptance_slide_loop_robotic_caught_and_repaired(kiln):
    kiln.reset()
    _node(kiln, "Foot")
    # Planted: foot slides 2 units along the ground at metronome
    # spacing, and the clip does not loop (ends 2 from start).
    _keys(kiln, "Slide", "Foot",
          [(1, [0, 0, 0]), (6, [0.5, 0, 0]), (11, [1.0, 0, 0]),
           (16, [1.5, 0, 0]), (21, [2.0, 0, 0])])

    slide = kiln.op({"op": "foot_slide_report", "clip": "Slide"})["data"]
    assert slide["slide_worst"] == pytest.approx(2.0, abs=1e-5)
    assert slide["nodes"][0]["sliding"] is True
    assert slide["nodes"][0]["intervals"][0]["frames"] == 21

    timing = kiln.op({"op": "timing_chart_report", "clip": "Slide"})["data"]
    assert timing["even_spacing_robotic"] is True

    loop = kiln.op({"op": "loop_quality_report", "clip": "Slide"})["data"]
    assert loop["seamless"] is False
    assert loop["loop_delta_worst"] == pytest.approx(2.0, abs=1e-5)

    quality = kiln.op({"op": "motion_quality_report",
                       "clip": "Slide"})["data"]
    kinds = {f["kind"] for f in quality["findings"]}
    assert "even_spacing_robotic" in kinds
    assert "loop_seam" in kinds
    gate = kiln.op({"op": "motion_gate", "clip": "Slide"})["data"]
    assert gate["pass"] is False

    repaired = kiln.op({"op": "motion_repair_pass",
                        "clip": "Slide"})["data"]
    assert "foot_slide_repair" in repaired["actions"]
    assert repaired["after"]["quality_score"] > \
        repaired["before"]["quality_score"]

    slide_after = kiln.op({"op": "foot_slide_report",
                           "clip": "Slide"})["data"]
    assert slide_after["slide_worst"] == pytest.approx(0.0, abs=1e-6)
    loop_after = kiln.op({"op": "loop_quality_report",
                          "clip": "Slide"})["data"]
    assert loop_after["seamless"] is True


def test_loop_repair_blends_delta_to_zero(kiln):
    kiln.reset()
    _node(kiln, "Box")
    _keys(kiln, "Hop", "Box",
          [(1, [0, 0, 0]), (11, [0, 1, 0]), (21, [0.5, 0, 0])])
    before = kiln.op({"op": "loop_seam_report", "clip": "Hop"})["data"]
    assert before["value_delta_worst"] == pytest.approx(0.5, abs=1e-5)
    out = kiln.op({"op": "loop_repair", "clip": "Hop",
                   "blend_frames": 6})["data"]
    assert out["tracks_repaired"] == 1
    after = kiln.op({"op": "loop_quality_report", "clip": "Hop"})["data"]
    assert after["loop_delta_worst"] < 1e-6
    assert after["seamless"] is True
    # Repairing an already-looping clip refuses by name.
    with pytest.raises(OpFailed, match="already loops"):
        kiln.op({"op": "loop_repair", "clip": "Hop"})


def test_spacing_repair_breaks_metronome(kiln):
    kiln.reset()
    _node(kiln, "Box")
    _keys(kiln, "Glide", "Box", [(1, [0, 0, 0]), (21, [2, 0, 0])])
    before = kiln.op({"op": "motion_spacing_report",
                      "clip": "Glide"})["data"]["nodes"][0]
    assert before["even_spacing"] is True
    assert before["spacing_cv"] < 0.05
    out = kiln.op({"op": "motion_spacing_repair", "clip": "Glide"})["data"]
    after_node = out["after"]["nodes"][0]
    assert after_node["even_spacing"] is False
    assert after_node["spacing_cv"] > 0.3


def test_anticipation_and_followthrough_authored_and_measured(kiln):
    kiln.reset()
    _node(kiln, "Box")
    _keys(kiln, "Jump", "Box", [(1, [0, 0, 0]), (21, [2, 0, 0])])
    anti = kiln.op({"op": "motion_anticipation_report",
                    "clip": "Jump"})["data"]["nodes"][0]
    assert anti["has_anticipation"] is False
    kiln.op({"op": "motion_anticipation_add", "clip": "Jump",
             "amount": 0.1, "frames": 4})
    anti = kiln.op({"op": "motion_anticipation_report",
                   "clip": "Jump"})["data"]["nodes"][0]
    assert anti["has_anticipation"] is True
    assert anti["anticipation_ratio"] == pytest.approx(0.1, abs=0.01)

    follow = kiln.op({"op": "motion_followthrough_report",
                      "clip": "Jump"})["data"]["nodes"][0]
    assert follow["has_followthrough"] is False
    kiln.op({"op": "motion_followthrough_add", "clip": "Jump",
             "amount": 0.08, "frames": 4})
    follow = kiln.op({"op": "motion_followthrough_report",
                      "clip": "Jump"})["data"]["nodes"][0]
    assert follow["has_followthrough"] is True
    assert follow["followthrough_ratio"] > 0.02


def test_arc_repair_lifts_straight_path(kiln):
    kiln.reset()
    _node(kiln, "Box")
    _keys(kiln, "Glide", "Box", [(1, [0, 0, 0]), (21, [2, 0, 0])])
    before = kiln.op({"op": "motion_arc_report",
                      "clip": "Glide"})["data"]["nodes"][0]
    assert before["arc_deviation_max"] < 1e-6
    assert before["has_arc"] is False
    kiln.op({"op": "motion_arc_repair", "clip": "Glide", "amount": 0.15})
    after = kiln.op({"op": "motion_arc_report",
                     "clip": "Glide"})["data"]["nodes"][0]
    assert after["has_arc"] is True
    assert after["arc_deviation_max"] == pytest.approx(0.3, abs=0.02)


def test_retarget_fidelity_scored_and_apply_measured(kiln):
    kiln.reset()
    _node(kiln, "Arm.L")
    _node(kiln, "Arm.R")
    _keys(kiln, "Src", "Arm.L", [(1, [0, 0, 0]), (21, [1, 0, 0])])
    out = kiln.op({"op": "motion_retarget_apply", "clip": "Src",
                   "new_name": "Dst", "map": {"Arm.L": "Arm.R"},
                   "scale": 0.5})["data"]
    assert out["tracks"] == 1
    assert out["dropped_nodes"] == []
    # Half-scale retarget deviates measurably but tracks the source.
    assert 0.0 < out["fidelity_score"] < 1.0
    # Unmapped tracks drop by name; empty survival refuses.
    with pytest.raises(OpFailed, match="no track survived"):
        kiln.op({"op": "motion_retarget_apply", "clip": "Src",
                 "new_name": "Nope", "map": {"Leg.L": "Leg.R"}})
    # Fidelity report between same-node clips: identical = 1.
    kiln.op({"op": "motion_bake_sampled", "clip": "Src",
             "new_name": "SrcBaked", "step": 2})
    fid = kiln.op({"op": "retarget_fidelity_report", "clip": "Src",
                   "target_clip": "SrcBaked"})["data"]
    assert fid["fidelity_score"] == pytest.approx(1.0, abs=1e-5)
    cmp_ = kiln.op({"op": "motion_compare", "clip": "Src",
                    "other": "SrcBaked"})["data"]
    assert cmp_["similarity_score"] == pytest.approx(1.0, abs=1e-5)


def test_symmetry_phase_lag_and_refusal(kiln):
    kiln.reset()
    _node(kiln, "Foot.L")
    _node(kiln, "Foot.R")
    kiln.op({"op": "clip_create", "name": "Walk"})
    for frame, y in [(1, 0), (6, 0.3), (11, 0), (16, 0.3), (21, 0)]:
        kiln.op({"op": "key", "target": "Foot.L", "frame": frame,
                 "translation": [0, y, 0]})
    for frame, y in [(1, 0.3), (6, 0), (11, 0.3), (16, 0), (21, 0.3)]:
        kiln.op({"op": "key", "target": "Foot.R", "frame": frame,
                 "translation": [0, y, 0]})
    sym = kiln.op({"op": "motion_symmetry_report", "clip": "Walk"})["data"]
    pair = sym["pairs"][0]
    assert abs(pair["phase_lag_frames"]) >= 3
    assert pair["amplitude_ratio"] == pytest.approx(1.0, abs=0.05)

    kiln.reset()
    _node(kiln, "Box")
    _keys(kiln, "Solo", "Box", [(1, [0, 0, 0]), (11, [1, 0, 0])])
    with pytest.raises(OpFailed, match="no L/R node pair"):
        kiln.op({"op": "motion_symmetry_report", "clip": "Solo"})


def test_timing_hold_reduce_mirror_smooth(kiln):
    kiln.reset()
    _node(kiln, "Box")
    _keys(kiln, "Move", "Box",
          [(1, [0, 0, 0]), (6, [0.5, 0, 0]), (11, [1.0, 0, 0]),
           (16, [1.5, 0, 0]), (21, [2.0, 0, 0])])
    reduced = kiln.op({"op": "motion_key_reduce", "clip": "Move",
                       "tolerance": 0.001})["data"]
    assert reduced["keys_removed"] >= 2

    kiln.op({"op": "motion_hold_add", "clip": "Move", "frame": 11,
             "hold_frames": 6})
    holds = kiln.op({"op": "motion_hold_report", "clip": "Move"})["data"]
    assert holds["nodes"][0]["hold_count"] >= 1

    retimed = kiln.op({"op": "timing_retime", "clip": "Move",
                       "factor": 2.0})["data"]
    assert retimed["frames"] > 21
    with pytest.raises(OpFailed, match="collapses keys"):
        kiln.op({"op": "timing_retime", "clip": "Move", "factor": 0.01})

    mirror = kiln.op({"op": "motion_mirror_clip", "clip": "Move",
                      "new_name": "MoveM"})["data"]
    assert mirror["tracks"] == 1

    smooth = kiln.op({"op": "motion_smooth_repair", "clip": "Move",
                      "window": 5})["data"]
    assert smooth["tracks_baked"] == 1
    with pytest.raises(OpFailed, match="window must be odd"):
        kiln.op({"op": "motion_smooth_repair", "clip": "Move", "window": 4})


def test_velocity_energy_audit_and_refusals(kiln):
    kiln.reset()
    _node(kiln, "Box")
    _keys(kiln, "Move", "Box", [(1, [0, 0, 0]), (11, [1, 0, 0])])
    vel = kiln.op({"op": "motion_velocity_report",
                   "clip": "Move"})["data"]["nodes"][0]
    # 1 unit over 10 frames at 24fps = 2.4 units/second.
    assert vel["speed_max"] == pytest.approx(2.4, abs=0.01)
    energy = kiln.op({"op": "motion_energy_report", "clip": "Move"})["data"]
    assert energy["energy_total_mean"] == pytest.approx(0.5 * 2.4**2,
                                                       abs=0.05)
    accel = kiln.op({"op": "motion_acceleration_report",
                     "clip": "Move"})["data"]["nodes"][0]
    assert accel["acceleration_max"] < 1e-4
    audit = kiln.op({"op": "motion_audit", "clip": "Move"})["data"]
    assert audit["tracks"] == 1
    assert audit["keys"] == 2
    with pytest.raises(OpFailed, match="no clip named"):
        kiln.op({"op": "motion_quality_report", "clip": "Ghost"})
    with pytest.raises(OpFailed, match="unknown easing"):
        kiln.op({"op": "motion_ease_apply", "clip": "Move",
                 "ease": "wobbly"})
    eased = kiln.op({"op": "motion_ease_apply", "clip": "Move",
                     "ease": "cubic_inout"})["data"]
    assert eased["segments_eased"] == 1
