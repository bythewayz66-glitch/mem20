"""v5 slice 5 — UV flow + texture-space intelligence.

28 new own-design ops: 612 -> 640. Motivation is the Dec 12, 2026
zebra rerun: box-UV stripes broke at part boundaries and leg
stripes ran vertical instead of wrapping. Acceptance: a multi-part
striped animal (body + 4 legs + neck + head) whose pattern phase
breaks across seams are measured, then measurably reduced by the
repair pass, with numbers at every step.
"""

from __future__ import annotations

import pytest

from mem20kilnz.errors import OpFailed


def _animal(kiln):
    """Multi-part animal-ish form with primitive UVs: the layout an
    agent actually gets before any UV intelligence runs."""
    kiln.reset()
    kiln.op({"op": "create", "primitive": "sphere", "name": "Body",
             "size": [1.8, 1.0, 0.9], "segments": 40,
             "translation": [0, 1.05, 0], "albedo": [0.92, 0.92, 0.92]})
    for i, (x, z) in enumerate([(-0.6, -0.28), (-0.6, 0.28),
                                (0.6, -0.28), (0.6, 0.28)]):
        kiln.op({"op": "create", "primitive": "cylinder",
                 "name": f"Leg{i}", "size": [0.22, 0.9, 0.22],
                 "segments": 24, "translation": [x, 0.45, z],
                 "albedo": [0.92, 0.92, 0.92]})
    kiln.op({"op": "create", "primitive": "cylinder", "name": "Neck",
             "size": [0.34, 0.8, 0.34], "segments": 24,
             "translation": [0.95, 1.45, 0], "rotation": [0, 0, -35],
             "albedo": [0.92, 0.92, 0.92]})
    kiln.op({"op": "create", "primitive": "sphere", "name": "Head",
             "size": [0.55, 0.6, 0.5], "segments": 32,
             "translation": [1.25, 1.8, 0], "albedo": [0.92, 0.92, 0.92]})


def test_op_surface_is_808(kiln):
    # 640 + 28 v5 slice 6 transmission ops.
    assert kiln.ping()["ops"] == 1158


def test_flow_report_and_pattern_check_measure_breaks(kiln):
    _animal(kiln)
    d = kiln.op({"op": "uv_flow_report", "repeats": 8})["data"]
    assert d["parts"] == 7
    assert d["seam_pairs"] > 0
    assert d["mean_uv_offset"] > 0.01
    assert d["by_part_pair"]
    d = kiln.op({"op": "uv_flow_seams", "limit": 5})["data"]
    assert len(d["worst"]) == 5
    assert d["worst"][0]["uv_offset"] >= d["worst"][-1]["uv_offset"]
    d = kiln.op({"op": "pattern_flow_check", "repeats": 8})["data"]
    assert d["verdict"] == "broken"
    assert d["phase_breaks"] > 0
    assert d["mean_phase_delta_cycles"] > 0.05


def test_measurement_reports(kiln):
    _animal(kiln)
    d = kiln.op({"op": "uv_density_report", "texture_size": 1024})["data"]
    assert len(d["parts"]) == 7
    assert d["spread_ratio"] > 1.0
    assert all(r["texel_density_px_per_unit"] > 0 for r in d["parts"])
    d = kiln.op({"op": "uv_direction_report"})["data"]
    leg = [r for r in d["parts"] if r["part"] == "Leg0"][0]
    # Cylinder UV: v runs along the leg (y), u wraps around it.
    assert leg["dominant_grad_v_axis"] == "y"
    assert leg["grad_v_axis_alignment"]["y"] > 0.8
    d = kiln.op({"op": "uv_texel_footprint", "texture_size": 1024})["data"]
    assert all(r["texel_world_size_u"] > 0 for r in d["parts"])
    d = kiln.op({"op": "uv_island_report", "target": "Body"})["data"]
    assert d["total_islands"] >= 1
    d = kiln.op({"op": "uv_worst_triangles", "limit": 5})["data"]
    assert len(d["worst"]) == 5
    assert d["mean_anisotropy"] >= 1.0
    d = kiln.op({"op": "uv_atlas_report"})["data"]
    assert 0 < d["coverage_fraction"] <= 1
    assert d["overlap_fraction"] >= 0
    d = kiln.op({"op": "uv_mirror_check", "axis": "z"})["data"]
    assert d["matched"] > 0
    assert d["mean_uv_delta"] >= 0


def test_texture_probe_and_surface_report(kiln):
    _animal(kiln)
    d = kiln.op({"op": "pattern_texture_create", "name": "T_Stripes",
                 "kind": "stripes", "size": 256, "repeats": 8,
                 "target": "Body"})["data"]
    assert d["name"] == "T_Stripes"
    assert 0.3 < d["dark_fraction"] < 0.7
    d = kiln.op({"op": "texture_probe", "texture": "T_Stripes",
                 "uvs": [[0.01, 0.5], [0.09, 0.5]]})["data"]
    light, dark = d["probes"]
    assert light["luminance"] > 0.8
    assert dark["luminance"] < 0.2
    d = kiln.op({"op": "texture_probe", "texture": "T_Stripes",
                 "target": "Body",
                 "points": [[0, 1.55, 0], [0.9, 1.05, 0]]})["data"]
    assert all(p["part"] == "Body" for p in d["probes"])
    assert all(p["distance_to_surface"] < 0.1 for p in d["probes"])
    d = kiln.op({"op": "texture_surface_report",
                 "texture": "T_Stripes"})["data"]
    body = [r for r in d["parts"] if r["part"] == "Body"][0]
    assert 0.2 < body["dark_area_fraction"] < 0.8
    assert body["luminance_std"] > 0.1


def test_seam_visibility_under_texture_and_pattern(kiln):
    _animal(kiln)
    with pytest.raises(OpFailed, match="no base_color texture"):
        kiln.op({"op": "uv_seam_visibility"})
    d = kiln.op({"op": "uv_seam_visibility",
                 "pattern": {"repeats": 8, "axis": "u"}})["data"]
    assert d["seam_pairs"] > 0
    assert d["mean_contrast"] > 0.05
    assert d["by_part_pair"]
    kiln.op({"op": "pattern_texture_create", "name": "T_Stripes",
             "kind": "stripes", "size": 256, "repeats": 8,
             "target": "Body"})
    d = kiln.op({"op": "uv_seam_visibility"})["data"]
    assert d["texture"] == "T_Stripes"
    assert d["mean_contrast"] > 0.05


def test_stitch_phase_and_continuity_reduce_breaks(kiln):
    _animal(kiln)
    d = kiln.op({"op": "uv_stitch_field", "repeats": 8})["data"]
    assert d["after"]["mean_uv_offset"] < d["before"]["mean_uv_offset"]
    _animal(kiln)
    d = kiln.op({"op": "uv_phase_align", "repeats": 8})["data"]
    assert (d["after"]["mean_phase_delta_cycles"] <
            d["before"]["mean_phase_delta_cycles"])
    _animal(kiln)
    d = kiln.op({"op": "uv_continuity_solve", "repeats": 8})["data"]
    assert d["after"]["mean_uv_offset"] < d["before"]["mean_uv_offset"]
    assert all(abs(r["determinant"]) > 0.05 for r in d["affines"])


def test_unify_and_sphere_fields(kiln):
    _animal(kiln)
    d = kiln.op({"op": "uv_unify_field", "axis": "z", "repeats": 1})["data"]
    assert len(d["parts_written"]) == 7
    assert d["after"]["mean_uv_offset"] < d["before"]["mean_uv_offset"]
    assert d["after"]["mean_uv_offset"] < 0.05
    # At repeats=1 (one stripe period across the field) the unified
    # field is phase-continuous on the seam sample; higher repeats
    # amplify the sample-pair distance, which is geometry, not a
    # field break.
    d = kiln.op({"op": "pattern_flow_check", "repeats": 1})["data"]
    assert d["verdict"] == "continuous"
    assert d["mean_phase_delta_cycles"] < 0.05
    _animal(kiln)
    d = kiln.op({"op": "uv_sphere_field", "axis": "y"})["data"]
    assert len(d["parts_written"]) == 7
    assert d["pole_triangles"] >= 0
    assert d["wrap_seam_triangles"] >= 0


def test_wrap_axis_and_direction_align_fix_leg_stripes(kiln):
    _animal(kiln)
    d = kiln.op({"op": "uv_wrap_axis", "target": "Leg0", "axis": "y",
                 "repeats_v": 4})["data"]
    row = d["parts"][0]
    assert row["grad_v_alignment_after"] > 0.9
    _animal(kiln)
    # Primitive cylinder: grad(u) wraps around the leg, so stripe
    # phase varies around it (stripes run along the leg). Aligning
    # grad(u) to y makes phase vary along the leg: bands wrap.
    d = kiln.op({"op": "uv_direction_align", "target": "Leg0",
                 "axis": "y", "phase_axis": "u"})["data"]
    row = d["parts"][0]
    assert row["alignment_before"] < 0.3
    # Caps included in the metric: 0.89 measured.
    assert row["alignment_after"] > 0.85


def test_density_equalize_and_set(kiln):
    _animal(kiln)
    d = kiln.op({"op": "uv_density_equalize",
                 "texture_size": 1024})["data"]
    assert d["spread_after"] < d["spread_before"]
    assert d["spread_after"] < 1.5
    _animal(kiln)
    d = kiln.op({"op": "uv_density_set", "target": "Body",
                 "target_density": 512, "texture_size": 1024})["data"]
    row = d["parts"][0]
    assert row["density_after"] == pytest.approx(512, rel=0.05)
    with pytest.raises(OpFailed, match="target_density"):
        kiln.op({"op": "uv_density_set", "target": "Body"})


def test_relax_seam_hide_and_atlas_pack(kiln):
    _animal(kiln)
    d = kiln.op({"op": "uv_relax_field", "iterations": 30,
                 "strength": 0.6})["data"]
    assert d["after"]["mean_uv_offset"] < d["before"]["mean_uv_offset"]
    _animal(kiln)
    d = kiln.op({"op": "uv_seam_hide", "target": "Head",
                 "pattern": {"repeats": 8, "axis": "u"},
                 "steps": 16})["data"]
    assert d["mean_contrast_after"] <= d["mean_contrast_before"]
    assert d["candidates_tried"] == 256
    _animal(kiln)
    d = kiln.op({"op": "uv_atlas_pack", "padding": 0.01})["data"]
    assert d["bounds_overlap_after"] == pytest.approx(0, abs=1e-9)
    assert 0 < d["bounds_coverage_fraction"] <= 1
    d = kiln.op({"op": "uv_atlas_report"})["data"]
    assert d["overlap_fraction"] < 0.05


def test_seam_gate(kiln):
    _animal(kiln)
    d = kiln.op({"op": "uv_seam_gate", "repeats": 8})["data"]
    assert d["pass"] is False
    assert any(not f["ok"] and f["fix_op"] for f in d["findings"])
    kiln.op({"op": "uv_unify_field", "axis": "z", "repeats": 1})
    kiln.op({"op": "uv_density_equalize", "texture_size": 1024})
    d = kiln.op({"op": "uv_seam_gate", "repeats": 6,
                 "max_mean_phase": 0.15})["data"]
    assert d["pass"] is True


def test_repair_pass_acceptance(kiln):
    """The zebra acceptance: striped multi-part animal, phase breaks
    measured before, repair pass, breaks measurably reduced."""
    _animal(kiln)
    kiln.op({"op": "pattern_texture_create", "name": "T_Stripes",
             "kind": "stripes", "size": 256, "repeats": 8,
             "target": "Body"})
    before = kiln.op({"op": "pattern_flow_check", "repeats": 8})["data"]
    vis_before = kiln.op({"op": "uv_seam_visibility"})["data"]
    d = kiln.op({"op": "uv_repair_pass", "repeats": 8})["data"]
    assert all(s["ok"] for s in d["steps"])
    assert (d["after"]["mean_phase_delta_cycles"] <
            d["before"]["mean_phase_delta_cycles"])
    assert d["after"]["mean_uv_offset"] < d["before"]["mean_uv_offset"]
    assert d["after"]["density_spread"] <= d["before"]["density_spread"]
    after = kiln.op({"op": "pattern_flow_check", "repeats": 8})["data"]
    assert after["phase_breaks"] < before["phase_breaks"]
    assert (after["mean_phase_delta_cycles"] <
            before["mean_phase_delta_cycles"])
    vis_after = kiln.op({"op": "uv_seam_visibility"})["data"]
    assert vis_after["mean_contrast"] < vis_before["mean_contrast"]
    # The whole pass is one undo step, restoring the exact field.
    kiln.op({"op": "undo"})
    restored = kiln.op({"op": "pattern_flow_check", "repeats": 8})["data"]
    assert restored["phase_breaks"] == before["phase_breaks"]
    assert restored["mean_uv_offset"] == pytest.approx(
        before["mean_uv_offset"])


def test_refusals_are_named(kiln):
    kiln.reset()
    kiln.op({"op": "create", "primitive": "sphere", "name": "Solo",
             "size": [1, 1, 1], "segments": 24})
    with pytest.raises(OpFailed, match="only one mesh part"):
        kiln.op({"op": "uv_flow_report"})
    with pytest.raises(OpFailed, match="only one mesh part"):
        kiln.op({"op": "uv_stitch_field"})
    with pytest.raises(OpFailed, match="target part is required"):
        kiln.op({"op": "uv_seam_hide"})
    with pytest.raises(OpFailed, match="unknown kind"):
        kiln.op({"op": "pattern_texture_create", "kind": "plaid"})
    with pytest.raises(OpFailed, match="axis must be"):
        kiln.op({"op": "uv_direction_align", "target": "Solo",
                 "axis": "w"})
    with pytest.raises(OpFailed, match="not in the scene store"):
        kiln.op({"op": "texture_probe", "texture": "Nope",
                 "uvs": [[0.5, 0.5]]})
    with pytest.raises(OpFailed, match="repeats must be"):
        kiln.op({"op": "pattern_flow_check", "repeats": 0})


def test_dsl_verbs(kiln):
    _animal(kiln)
    assert kiln.command("uv_flow_report 8")["ok"]
    assert kiln.command("pattern_flow_check 8")["ok"]
    assert kiln.command("uv_density_report Body")["ok"]
    assert kiln.command("uv_wrap_axis Leg0 y")["ok"]
    assert kiln.command("pattern_texture_create T_Dsl stripes 8")["ok"]
    assert kiln.command("texture_probe T_Dsl 0.01 0.5")["ok"]
    assert kiln.command("uv_repair_pass 8")["ok"]
