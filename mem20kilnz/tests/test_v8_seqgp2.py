"""v8 slice 11 — sequencer/grease-pencil round 2 + hair/grooming.

Deepens v7 slice 14 (seq/stroke) and v5 slice 14 (groom fields)
without resurrecting struck verbs: sequencer.rendersize shipped as
a measured report, here the mutating solve; caps_set shipped as
declared cap state, here a measured cap solve; bake_grease_pencil_
animation struck as a modal bake, here a declared transform baked
into a stroke record measured. Hair stands on real strand nodes
(Dec 16 sculptor findings: material per strand, no alpha card
material, node-count cost): census/material audit/share, alpha
card readiness/material, root density, batch detach.
particle.dupliob_copy/refresh/remove, particle.edited_clear and
particle.particle_system_remove_all struck — no particle-instance
or edit-history state exists to audit (TODO.md).
16 new own-design ops: 1558 -> 1574, AI-only 1288 -> 1304.

Acceptance: planted translucent stack, channel gaps, clipping-risk
audio mix, timeline gap, stretched image strip, held stroke
exposures, pressure ramp, round cap, material-per-strand duplicates
and parented strands are measured exactly; solves report
before/after; refusals by name.
"""

from __future__ import annotations

import math
import struct
import wave

import pytest

from mem20kilnz.errors import OpFailed

OPS = (
    "seq_frame_stack_report", "seq_channel_load_report",
    "seq_audio_mix_report", "stroke_layer_timing_report",
    "stroke_pressure_profile_report", "seq_gap_fill_solve",
    "seq_rendersize_solve", "stroke_cap_solve",
    "stroke_bake_transform_solve", "strand_census_report",
    "strand_material_audit", "hair_card_readiness_report",
    "strand_density_report", "strand_material_share_solve",
    "hair_card_material_solve", "strand_detach_solve",
)


def op(kiln, payload):
    return kiln.op(payload)["data"]


def _wav(path):
    with wave.open(str(path), "wb") as w:
        w.setnchannels(1)
        w.setsampwidth(2)
        w.setframerate(48000)
        w.writeframes(b"".join(struct.pack("<h", 0) for _ in range(4800)))


def test_op_surface(kiln):
    assert kiln.ping()["ops"] == 1574
    names = kiln.op_names()
    for name in OPS:
        assert name in names


def test_frame_stack_channel_load_audio_mix(kiln, tmp_path):
    kiln.op({"op": "new"})
    kiln.op({"op": "seq_config", "fps": 24, "width": 320, "height": 180,
             "sample_rate": 48000, "channels": 2})
    kiln.op({"op": "seq_add", "name": "A", "kind": "color",
             "color": [1, 0, 0], "start": 1, "duration": 10,
             "opacity": 0.5})
    kiln.op({"op": "seq_add", "name": "B", "kind": "color",
             "color": [0, 0, 1], "start": 5, "duration": 10,
             "channel": 1, "opacity": 0.5})
    stack = op(kiln, {"op": "seq_frame_stack_report", "frame": 7})
    assert stack["visual_count"] == 2
    assert stack["top_strip"] == "B"
    assert stack["composite_alpha"] == pytest.approx(0.75)
    assert stack["black_frame"] is False
    empty = op(kiln, {"op": "seq_frame_stack_report", "frame": 99})
    assert empty["black_frame"] is True
    assert empty["composite_alpha"] == pytest.approx(0.0)

    load = op(kiln, {"op": "seq_channel_load_report"})
    assert load["timeline_frames"] == 14
    by_ch = {c["channel"]: c for c in load["channels"]}
    assert by_ch[0]["occupied_frames"] == 10
    assert by_ch[0]["utilization"] == pytest.approx(10 / 14)
    assert by_ch[0]["longest_gap_frames"] == 4
    assert by_ch[0]["longest_gap_start"] == 11
    assert by_ch[1]["longest_gap_start"] == 1
    assert by_ch[0]["overlap_frames"] == 0

    tone = tmp_path / "tone.wav"
    _wav(tone)
    kiln.op({"op": "seq_add", "name": "Music", "kind": "audio",
             "path": str(tone), "start": 1, "duration": 10,
             "gain": 0.8, "channel": 2})
    kiln.op({"op": "seq_add", "name": "Voice", "kind": "audio",
             "path": str(tone), "start": 5, "duration": 10,
             "gain": 0.5, "channel": 3})
    mix = op(kiln, {"op": "seq_audio_mix_report"})
    assert mix["audio_strip_count"] == 2
    assert mix["peak_gain_sum"] == pytest.approx(1.3)
    assert mix["peak_frame"] == 5
    assert mix["clip_risk_frames"] == 6  # frames 5..10 overlap
    assert mix["silent_frames"] == 0
    assert mix["samples_per_frame"] == pytest.approx(2000.0)
    assert mix["healthy"] is False


def test_gap_fill_and_rendersize_solve(kiln):
    kiln.op({"op": "new"})
    kiln.op({"op": "seq_config", "fps": 24, "width": 320, "height": 180})
    kiln.op({"op": "seq_add", "name": "A", "kind": "color",
             "start": 1, "duration": 5})
    kiln.op({"op": "seq_add", "name": "B", "kind": "color",
             "start": 9, "duration": 4})
    with pytest.raises(OpFailed, match="no gap to fill"):
        kiln.op({"op": "seq_gap_fill_solve", "channel": 0, "frame": 3})
    filled = op(kiln, {"op": "seq_gap_fill_solve", "channel": 0,
                       "frame": 7, "mode": "extend_previous"})
    assert filled["gap_frames_before"] == 3
    assert filled["gap_frames_after"] == 0
    assert filled["before"]["end"] == 5
    assert filled["after"]["end"] == 8
    assert filled["after"]["duration"] == 8

    kiln.op({"op": "seq_add", "name": "C", "kind": "color",
             "start": 16, "duration": 4})
    pulled = op(kiln, {"op": "seq_gap_fill_solve", "channel": 0,
                       "frame": 14, "mode": "pull_next"})
    assert pulled["gap_frames_before"] == 3  # 13..15
    assert pulled["after"]["start"] == 13
    assert pulled["after"]["end"] == 19

    kiln.op({"op": "texture_create", "name": "Sq", "kind": "gradient",
             "size": 64, "colors": [[1, 1, 1], [0, 0, 0]]})
    kiln.op({"op": "seq_add", "name": "Img", "kind": "image",
             "texture": "Sq", "start": 20, "duration": 4,
             "channel": 1})
    with pytest.raises(OpFailed, match="image strip"):
        kiln.op({"op": "seq_rendersize_solve", "strip": "A"})
    solved = op(kiln, {"op": "seq_rendersize_solve", "strip": "Img"})
    assert solved["before"]["width"] == 320
    assert solved["before"]["stretch_distortion"] == \
        pytest.approx(16 / 9)
    assert solved["after"] == {"width": 64, "height": 64,
                               "aspect": 1.0,
                               "stretch_distortion": 1.0}
    with pytest.raises(OpFailed, match="already"):
        kiln.op({"op": "seq_rendersize_solve", "strip": "Img"})


def test_stroke_timing_pressure_cap_bake(kiln):
    kiln.op({"op": "new"})
    for name, frame in (("s1", 1), ("s3", 3), ("s9", 9), ("s9b", 9)):
        op(kiln, {"op": "stroke_declare", "name": name, "layer": "ink",
                  "frame": frame, "points": [[0, 0], [1, 0]]})
    timing = op(kiln, {"op": "stroke_layer_timing_report",
                       "layer": "ink"})
    layer = timing["layers"][0]
    assert layer["exposure_count"] == 3
    assert layer["missing_frames"] == 6
    assert layer["mean_hold_frames"] == pytest.approx(4.0)
    assert layer["longest_hold_frames"] == 6
    assert layer["longest_hold_at_frame"] == 3
    assert layer["frames_with_multiple_strokes"] == 1
    with pytest.raises(OpFailed, match="no strokes on layer"):
        kiln.op({"op": "stroke_layer_timing_report", "layer": "ghost"})

    op(kiln, {"op": "stroke_declare", "name": "ramp", "layer": "fx",
              "frame": 1, "cap": "round", "width": 0.2,
              "points": [[0, 0, 0, 1], [1, 0, 0.5, 1], [3, 0, 1, 1]]})
    prof = op(kiln, {"op": "stroke_pressure_profile_report",
                     "stroke": "ramp"})
    assert prof["length"] == pytest.approx(3.0)
    assert prof["pressure_arc_weighted_mean"] == pytest.approx(2.75 / 4.5)
    assert prof["pressure_peak"] == pytest.approx(1.0)
    assert prof["pressure_peak_at_fraction"] == pytest.approx(1.0)
    assert prof["pressure_first_third_mean"] == pytest.approx(0.0)
    assert prof["pressure_last_third_mean"] == pytest.approx(1.0)
    assert prof["taper_delta"] == pytest.approx(1.0)

    cap = op(kiln, {"op": "stroke_cap_solve", "stroke": "ramp",
                    "cap": "flat"})
    assert cap["cap_area_each_before"] == pytest.approx(
        0.5 * math.pi * 0.01)
    assert cap["cap_area_each_after"] == pytest.approx(0.0)
    with pytest.raises(OpFailed, match="already has cap"):
        kiln.op({"op": "stroke_cap_solve", "stroke": "ramp",
                 "cap": "flat"})

    op(kiln, {"op": "stroke_declare", "name": "line", "frame": 1,
              "width": 0.1, "points": [[0, 0], [2, 0]]})
    baked = op(kiln, {"op": "stroke_bake_transform_solve",
                      "stroke": "line", "into": "line2", "frame": 5,
                      "scale": 2, "dx": 1})
    assert baked["length_before"] == pytest.approx(2.0)
    assert baked["length_after"] == pytest.approx(4.0)
    assert baked["centroid_before"] == [1.0, 0.0]
    assert baked["centroid_after"] == [2.0, 0.0]
    assert baked["width_after"] == pytest.approx(0.2)
    assert baked["frame"] == 5
    with pytest.raises(OpFailed, match="already exists"):
        kiln.op({"op": "stroke_bake_transform_solve", "stroke": "line",
                 "into": "line2", "scale": 2})
    with pytest.raises(OpFailed, match="identity"):
        kiln.op({"op": "stroke_bake_transform_solve", "stroke": "line"})


def _strands(kiln):
    kiln.op({"op": "new"})
    kiln.op({"op": "create", "primitive": "cube", "name": "Scalp",
             "size": [1, 0.2, 1], "translation": [0, 2, 0],
             "rotation": [0, 30, 0]})
    for i in range(4):
        kiln.op({"op": "create", "primitive": "cube",
                 "name": f"Hair{i + 1}", "size": [0.02, 0.5, 0.1],
                 "translation": [i * 0.1, 1.5, 0]})
        kiln.op({"op": "set_material", "target": f"Hair{i + 1}",
                 "albedo": [0.2, 0.1, 0.05], "roughness": 0.6})


def test_strand_census_material_share_and_card(kiln):
    _strands(kiln)
    census = op(kiln, {"op": "strand_census_report", "prefix": "Hair"})
    assert census["strand_count"] == 4
    assert census["distinct_materials"] == 4
    assert census["length_mean"] == pytest.approx(0.5)
    assert census["draw_call_proxy"] == 4

    audit = op(kiln, {"op": "strand_material_audit", "prefix": "Hair"})
    assert audit["distinct_materials"] == 4
    assert audit["reclaimable_materials"] == 3
    assert audit["duplicate_groups"][0]["count"] == 4
    assert "material_per_strand" in audit["issues"]
    assert "opaque_strand_materials" in audit["issues"]
    assert audit["healthy"] is False

    ready = op(kiln, {"op": "hair_card_readiness_report",
                      "prefix": "Hair"})
    assert ready["ready_count"] == 0
    assert ready["blockers"]["opaque_alpha_mode"] == 4
    assert ready["blockers"]["no_base_texture"] == 4

    shared = op(kiln, {"op": "strand_material_share_solve",
                       "prefix": "Hair"})
    assert shared["distinct_materials_before"] == 4
    assert shared["distinct_materials_after"] == 1
    assert shared["strands_changed"] == 3
    with pytest.raises(OpFailed, match="already share"):
        kiln.op({"op": "strand_material_share_solve", "prefix": "Hair"})

    card = op(kiln, {"op": "hair_card_material_solve",
                     "prefix": "Hair", "alpha_cutoff": 0.4})
    assert card["created"] is True
    assert card["alpha_mode_before"] == "opaque"
    assert card["alpha_mode_after"] == "mask"
    assert card["remaining_blockers"]  # no texture invented
    ready2 = op(kiln, {"op": "hair_card_readiness_report",
                       "prefix": "Hair"})
    assert "opaque_alpha_mode" not in ready2["blockers"]
    assert ready2["blockers"]["no_base_texture"] == 4

    kiln.op({"op": "texture_create", "name": "HairAlpha",
             "kind": "gradient", "size": 64,
             "colors": [[1, 1, 1], [0, 0, 0]]})
    kiln.op({"op": "set_texture", "target": "Hair1",
             "slot": "base_color", "texture": "HairAlpha"})
    ready3 = op(kiln, {"op": "hair_card_readiness_report",
                       "prefix": "Hair"})
    assert ready3["ready_count"] == 4
    assert ready3["ready_fraction"] == pytest.approx(1.0)


def test_strand_density_and_detach(kiln):
    _strands(kiln)
    density = op(kiln, {"op": "strand_density_report",
                        "prefix": "Hair"})
    assert density["nearest_neighbour_mean"] == pytest.approx(0.1)
    assert density["spacing_cv"] == pytest.approx(0.0, abs=1e-6)
    assert density["footprint_area_xz"] == pytest.approx(0.32 * 0.1)
    assert density["strands_per_unit_area"] == pytest.approx(125.0)
    assert density["coincident_roots"] == 0

    for i in range(4):
        kiln.op({"op": "parent", "target": f"Hair{i + 1}",
                 "parent": "Scalp"})
    census = op(kiln, {"op": "strand_census_report", "prefix": "Hair"})
    assert census["parented_strands"] == 4
    detached = op(kiln, {"op": "strand_detach_solve", "prefix": "Hair"})
    assert detached["detached"] == 4
    assert detached["max_residual"] < 1e-4
    after = op(kiln, {"op": "strand_census_report", "prefix": "Hair"})
    assert after["parented_strands"] == 0
    assert after["length_mean"] == pytest.approx(
        census["length_mean"], abs=1e-5)
    with pytest.raises(OpFailed, match="already unparented"):
        kiln.op({"op": "strand_detach_solve", "prefix": "Hair"})


def test_refusals_by_name(kiln):
    kiln.op({"op": "new"})
    for payload, needle in [
        ({"op": "seq_frame_stack_report", "frame": 0}, "frame"),
        ({"op": "seq_gap_fill_solve", "channel": 0, "frame": 1,
          "mode": "stretch"}, "extend_previous"),
        ({"op": "seq_rendersize_solve", "strip": "Ghost"},
         "no strip named 'Ghost'"),
        ({"op": "stroke_pressure_profile_report", "stroke": "Ghost"},
         "no stroke named 'Ghost'"),
        ({"op": "stroke_cap_solve", "stroke": "Ghost", "cap": "square"},
         "not round or flat"),
        ({"op": "strand_material_audit", "prefix": "Hair"},
         "no strand nodes"),
        ({"op": "strand_density_report", "prefix": "Hair"},
         "at least 2"),
        ({"op": "hair_card_material_solve", "prefix": "Hair",
          "alpha_cutoff": 1.5}, "alpha_cutoff"),
        ({"op": "strand_material_share_solve", "prefix": "Hair",
          "material": "Ghost"}, "no strand nodes"),
    ]:
        with pytest.raises(OpFailed, match=needle):
            kiln.op(payload)


def test_dsl_verbs_reach_ops(kiln):
    _strands(kiln)
    kiln.op({"op": "seq_add", "name": "A", "kind": "color",
             "start": 1, "duration": 5})
    kiln.op({"op": "parent", "target": "Hair1", "parent": "Scalp"})
    op(kiln, {"op": "stroke_declare", "name": "line", "layer": "ink",
              "frame": 1, "points": [[0, 0, 0, 1], [2, 0, 1, 1]]})
    for verb in ("seq_frame_stack_report",
                 "seq_channel_load_report",
                 "seq_audio_mix_report",
                 "stroke_layer_timing_report ink",
                 "stroke_pressure_profile_report line",
                 "stroke_cap_solve line flat",
                 "stroke_bake_transform_solve line line2",
                 "strand_census_report Hair",
                 "strand_material_audit Hair",
                 "hair_card_readiness_report Hair",
                 "strand_density_report Hair",
                 "strand_material_share_solve Hair",
                 "hair_card_material_solve Hair",
                 "strand_detach_solve Hair"):
        kiln.command(verb)
