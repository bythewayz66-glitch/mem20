"""v8 slice 10 — tracking/masking + materials/rendering round 2.

Second pass over the re-audit's tracking/masking and
materials/textures/rendering remainders, deepening the v7 slice
12/13 surfaces. clip.bundles_to_mesh, mask.new,
mask.primitive_square_add, clip.stabilize_2d_add/remove,
mask.delete, clip.add_marker, material.copy/paste/new,
texture.new, image.project_apply/edit struck as create/CRUD/
toggle/gesture/clipboard/external-editor verbs (TODO.md); the
territory ships as measured instruments.
16 new own-design ops: 1558 -> 1558, AI-only 1272 -> 1288.

Acceptance: planted constant-velocity, gapped, drifting and
jumping tracks and overlapping masks are measured exactly;
stabilization removes common-mode shake to zero jitter, mask
simplification drops collinear points with zero area deviation;
planted duplicate colour and dangling slot are named; mip chain,
contrast, blur, levels and material blend measure before/after;
render cost drivers sum to the total; refusals by name.
"""

from __future__ import annotations

import json

import pytest

from mem20kilnz.errors import OpFailed

OPS = (
    "track_velocity_report", "track_gap_report", "track_drift_report",
    "track_pair_report", "mask_overlap_report", "mask_point_report",
    "stabilization_solve", "mask_simplify_solve",
    "material_palette_report", "material_slot_report",
    "texture_mipmap_report", "texture_contrast_report",
    "render_cost_report", "texture_blur_solve",
    "texture_levels_solve", "material_blend_synthesize",
)


def op(kiln, payload):
    return kiln.op(payload)["data"]


def _pts(fn, frames=range(1, 13), lost=()):
    pts = []
    for f in frames:
        x, y = fn(f)
        pts.append({"frame": f, "x": x, "y": y,
                    "score": 0.0 if f in lost else 0.95,
                    "lost": f in lost})
    return pts


def _record(tracks):
    return {"width": 320, "height": 180, "frames": 12,
            "frame_numbers": list(range(1, 13)),
            "tracks": [{"name": name, "points": pts,
                        "mean_score": 0.95, "lost_frames": 0}
                       for name, pts in tracks]}


def _seed_tracks(kiln, tmp_path):
    kiln.reset()
    path = tmp_path / "scene.json"
    kiln.save(str(path))
    doc = json.loads(path.read_text())

    def find_seq(node):
        if isinstance(node, dict):
            if "tracks" in node and "strips" in node:
                return node
            for v in node.values():
                r = find_seq(v)
                if r is not None:
                    return r
        return None

    seq = find_seq(doc)
    assert seq is not None, "seq state not in saved scene"
    shot = _record([
        ("const", _pts(lambda f: (100.0 + 2 * (f - 1), 80.0))),
        ("near", _pts(lambda f: (100.0 + 2 * (f - 1), 90.0))),
        ("gapper", _pts(lambda f: (50.0 + f, 40.0),
                        frames=[1, 2, 3, 4, 5, 6, 7, 8, 11, 12],
                        lost=(3, 4, 5))),
        ("drifter", _pts(lambda f: (10.0 + f + 0.3 * (f - 1) ** 2, 20.0))),
        ("jumper", _pts(lambda f: (50.0 + (f - 1) +
                                   (40.0 if f >= 10 else 0.0), 60.0))),
    ])
    shake = _record([
        ("s1", _pts(lambda f: (100.0 + 2 * (f - 1) +
                               (0.4 if f % 2 else -0.4), 80.0))),
        ("s2", _pts(lambda f: (200.0 + 2 * (f - 1) +
                               (0.4 if f % 2 else -0.4), 90.0))),
    ])
    seq["tracks"] = {"shot": shot, "shake": shake}
    path.write_text(json.dumps(doc))
    kiln.open(str(path))


def _seed_materials(kiln):
    kiln.op({"op": "new"})
    kiln.op({"op": "create", "primitive": "cube", "name": "Box"})
    kiln.op({"op": "set_material", "target": "Box",
             "albedo": [0.8, 0.2, 0.2], "roughness": 0.9})
    kiln.op({"op": "texture_create", "name": "T_Grad", "kind": "gradient",
             "size": 64, "colors": [[1, 1, 1], [0, 0, 0]]})
    kiln.op({"op": "set_texture", "target": "Box", "slot": "base_color",
             "texture": "T_Grad"})
    kiln.op({"op": "light_add", "type": "sun", "name": "Sun"})


def test_op_surface(kiln):
    assert kiln.ping()["ops"] == 1558
    names = kiln.op_names()
    for name in OPS:
        assert name in names


def test_velocity_gap_drift_pair(kiln, tmp_path):
    _seed_tracks(kiln, tmp_path)
    vel = op(kiln, {"op": "track_velocity_report", "track": "shot"})
    by_name = {t["name"]: t for t in vel["tracks"]}
    assert by_name["const"]["mean_speed_px_per_frame"] == pytest.approx(2.0)
    assert by_name["const"]["max_accel_px_per_frame2"] == pytest.approx(0.0)
    assert by_name["jumper"]["max_speed_px_per_frame"] == pytest.approx(41.0)
    assert by_name["jumper"]["peak_speed_frame"] == 10
    assert vel["fastest_track"] == "jumper"

    gaps = op(kiln, {"op": "track_gap_report", "track": "shot",
                     "max_gap": 2})
    gapper = [t for t in gaps["tracks"] if t["name"] == "gapper"][0]
    assert [(g["start_frame"], g["length"]) for g in gapper["gaps"]] == \
        [(3, 3), (9, 2)]
    assert gaps["longest_gap"] == {"track": "gapper", "start_frame": 3,
                                   "length": 3}
    assert gaps["healthy"] is False

    drift = op(kiln, {"op": "track_drift_report", "track": "shot",
                       "tol": 1.0})
    rows = {t["name"]: t for t in drift["tracks"]}
    assert rows["const"]["rms_residual_px"] == pytest.approx(0.0, abs=1e-9)
    assert rows["const"]["speed_px_per_frame"] == pytest.approx(2.0)
    assert rows["drifter"]["rms_residual_px"] > 1.0
    assert drift["drifting"] == ["drifter", "jumper"]
    assert drift["healthy"] is False

    pair = op(kiln, {"op": "track_pair_report", "track": "shot",
                     "a": "const", "b": "near"})
    assert pair["common_frames"] == 12
    assert pair["mean_distance_px"] == pytest.approx(10.0)
    assert pair["min_distance_px"] == pytest.approx(10.0)
    assert pair["approach_rate_px_per_frame"] == pytest.approx(0.0, abs=1e-9)


def test_mask_overlap_point_simplify(kiln, tmp_path):
    _seed_tracks(kiln, tmp_path)
    op(kiln, {"op": "mask_declare", "name": "hero", "shape": "square",
              "cx": 0.5, "cy": 0.5, "width": 0.4, "height": 0.4})
    op(kiln, {"op": "mask_declare", "name": "other", "shape": "square",
              "cx": 0.6, "cy": 0.5, "width": 0.4, "height": 0.4})
    over = op(kiln, {"op": "mask_overlap_report", "grid": 100})
    assert over["pair_count"] == 1
    pair = over["pairs"][0]
    assert pair["iou"] == pytest.approx(0.6, abs=0.01)
    assert pair["intersection_sampled"] == pytest.approx(0.12, abs=0.005)
    assert pair["area_a_exact"] == pytest.approx(0.16)

    inside = op(kiln, {"op": "mask_point_report", "point": [0.5, 0.5]})
    assert sorted(inside["containing"]) == ["hero", "other"]
    hero = [m for m in inside["masks"] if m["mask"] == "hero"][0]
    assert hero["signed_distance"] == pytest.approx(0.2)
    outside = op(kiln, {"op": "mask_point_report", "mask": "hero",
                        "point": [0.05, 0.5]})
    assert outside["masks"][0]["inside"] is False
    assert outside["masks"][0]["signed_distance"] == pytest.approx(-0.25)

    # Square with collinear edge midpoints: 8 -> 4 points, no area loss.
    op(kiln, {"op": "mask_declare", "name": "wiggly",
              "points": [[0.2, 0.2], [0.5, 0.2], [0.8, 0.2], [0.8, 0.5],
                         [0.8, 0.8], [0.5, 0.8], [0.2, 0.8], [0.2, 0.5]]})
    simp = op(kiln, {"op": "mask_simplify_solve", "mask": "wiggly",
                     "epsilon": 0.001})
    assert simp["points_before"] == 8
    assert simp["points_after"] == 4
    assert simp["area_deviation"] == pytest.approx(0.0, abs=1e-9)
    assert simp["max_vertex_deviation"] == pytest.approx(0.0, abs=1e-9)


def test_stabilization_solve(kiln, tmp_path):
    _seed_tracks(kiln, tmp_path)
    solved = op(kiln, {"op": "stabilization_solve", "track": "shake"})
    assert solved["into"] == "shake_stabilized"
    assert solved["jitter_before_px"] == pytest.approx(1.6, abs=0.01)
    assert solved["jitter_after_px"] == pytest.approx(0.0, abs=1e-9)
    assert solved["max_correction_px"] > 20.0
    lst = op(kiln, {"op": "track_record_list"})
    assert lst["record_count"] == 3
    # Corrected tracks are stationary: velocity zero.
    vel = op(kiln, {"op": "track_velocity_report",
                    "track": "shake_stabilized"})
    for t in vel["tracks"]:
        assert t["max_speed_px_per_frame"] == pytest.approx(0.0, abs=1e-9)
    with pytest.raises(OpFailed, match="already exists"):
        kiln.op({"op": "stabilization_solve", "track": "shake"})


def test_palette_slots_and_dangling(kiln, tmp_path):
    _seed_materials(kiln)
    op(kiln, {"op": "material_variant_synthesize", "material": "Material",
              "name": "Rough", "roughness": 0.1})
    op(kiln, {"op": "material_variant_synthesize", "material": "Material",
              "name": "Blue", "albedo": [0.0, 0.0, 1.0], "roughness": 0.1})
    palette = op(kiln, {"op": "material_palette_report"})
    assert palette["material_count"] == 3
    assert palette["nearest_pairs"][0]["distance"] == pytest.approx(0.0)
    dupes = [sorted(d["materials"])
             for d in palette["duplicates_by_colour"]]
    assert ["Material", "Rough"] in dupes
    assert palette["palette_spread_rms"] > 0

    slots = op(kiln, {"op": "material_slot_report"})
    assert slots["healthy"] is True
    # Variants inherit slots: all three materials bind T_Grad.
    assert slots["by_slot"]["base_color"]["materials_using"] == 3
    assert slots["by_slot"]["base_color"]["textures"] == ["T_Grad"]
    assert slots["materials_without_slots"] == []
    shared = {s["texture"]: s["uses"] for s in slots["shared_textures"]}
    assert len(shared["T_Grad"]) == 3

    # Plant a dangling slot through the saved scene.
    path = tmp_path / "scene.json"
    kiln.save(str(path))
    doc = json.loads(path.read_text())

    def find_materials(node):
        if isinstance(node, dict):
            if isinstance(node.get("materials"), list) and \
                    node["materials"] and \
                    "tex_base_color" in node["materials"][0]:
                return node["materials"]
            for v in node.values():
                r = find_materials(v)
                if r is not None:
                    return r
        return None

    materials = find_materials(doc)
    assert materials is not None
    materials[0]["tex_normal"] = 99
    path.write_text(json.dumps(doc))
    kiln.open(str(path))
    slots = op(kiln, {"op": "material_slot_report"})
    assert slots["healthy"] is False
    assert slots["dangling_slots"] == [
        {"material": "Material", "slot": "normal", "index": 99}]


def test_mipmap_contrast_cost(kiln):
    _seed_materials(kiln)
    mip = op(kiln, {"op": "texture_mipmap_report", "texture": "T_Grad"})
    assert mip["level_count"] == 7
    assert mip["levels"][0]["width"] == 64
    assert mip["levels"][-1]["width"] == 1
    assert mip["overhead_ratio"] == pytest.approx(5461 / 4096, abs=0.001)
    assert mip["levels"][-1]["mean_luminance"] == pytest.approx(0.5,
                                                                abs=0.02)
    assert mip["power_of_two"] is True

    contrast = op(kiln, {"op": "texture_contrast_report",
                         "texture": "T_Grad"})
    assert contrast["luminance_median"] == pytest.approx(0.5, abs=0.05)
    assert contrast["rms_contrast"] == pytest.approx(0.289, abs=0.02)
    assert contrast["dynamic_range_stops"] > 5.0
    assert contrast["michelson_contrast"] > 0.9
    assert contrast["entropy_bits"] == pytest.approx(6.0, abs=0.2)

    cost = op(kiln, {"op": "render_cost_report", "samples": 16})
    assert cost["triangles"] == 12
    assert cost["lights"] == 1
    assert cost["materials_used"] == 1
    assert cost["textured_slots"] == 1
    driver_sum = sum(d["cost_units"] for d in cost["drivers"])
    assert driver_sum == pytest.approx(cost["cost_units_per_sample"])
    assert cost["cost_units_total"] == pytest.approx(
        cost["cost_units_per_sample"] * 16)
    assert cost["top_driver"] == "lighting"


def test_blur_levels_blend(kiln):
    _seed_materials(kiln)
    op(kiln, {"op": "texture_create", "name": "T_Check", "kind": "checker",
              "size": 64, "cells": 8, "colors": [[1, 1, 1], [0, 0, 0]]})
    blurred = op(kiln, {"op": "texture_blur_solve", "texture": "T_Check",
                        "radius": 2})
    assert blurred["into"] == "T_Check_blur2"
    assert blurred["rms_contrast_after"] < blurred["rms_contrast_before"]
    assert blurred["seam_mean_after"] < blurred["seam_mean_before"]
    census = op(kiln, {"op": "texture_census_report"})
    assert "T_Check_blur2" in {t["name"] for t in census["textures"]}

    levels = op(kiln, {"op": "texture_levels_solve", "texture": "T_Grad",
                       "gamma": 2.0})
    assert levels["into"] == "T_Grad_levels"
    assert levels["after"]["mean_luminance"] > \
        levels["before"]["mean_luminance"]
    stretched = op(kiln, {"op": "texture_levels_solve", "texture": "T_Grad",
                          "black": 0.25, "white": 0.75,
                          "into": "T_Grad_stretched"})
    assert stretched["after"]["clipped_black_fraction"] > \
        stretched["before"]["clipped_black_fraction"]
    assert stretched["after"]["clipped_white_fraction"] > \
        stretched["before"]["clipped_white_fraction"]

    op(kiln, {"op": "material_variant_synthesize", "material": "Material",
              "name": "Blue", "albedo": [0.0, 0.0, 1.0], "roughness": 0.1})
    blend = op(kiln, {"op": "material_blend_synthesize", "a": "Material",
                      "b": "Blue", "t": 0.25})
    assert blend["blend"] == "Material_blend_Blue"
    assert blend["albedo"] == pytest.approx([0.6, 0.15, 0.4], abs=1e-6)
    assert blend["roughness"] == pytest.approx(0.7, abs=1e-6)
    assert blend["discrete_fields_from"] == "Material"
    assert blend["parameters"]["roughness"]["blended"] == \
        pytest.approx(0.7, abs=1e-6)


def test_refusals_by_name(kiln, tmp_path):
    _seed_tracks(kiln, tmp_path)
    op(kiln, {"op": "mask_declare", "name": "hero", "shape": "square"})
    for payload, needle in [
        ({"op": "track_velocity_report", "track": "nope"},
         "no stored track record"),
        ({"op": "track_gap_report", "track": "shot", "max_gap": -1},
         "max_gap"),
        ({"op": "track_drift_report", "track": "shot", "tol": 0},
         "tol"),
        ({"op": "track_pair_report", "track": "shot",
          "a": "const", "b": "const"}, "same track"),
        ({"op": "track_pair_report", "track": "shot",
          "a": "const", "b": "ghost"}, "no track named 'ghost'"),
        ({"op": "mask_overlap_report", "grid": 4}, "grid"),
        ({"op": "mask_overlap_report"}, "at least 2"),
        ({"op": "mask_point_report", "point": [2, 0.5]}, "[0, 1]"),
        ({"op": "mask_point_report", "mask": "ghost"}, "no mask named"),
        ({"op": "mask_simplify_solve", "mask": "hero", "epsilon": 10},
         "collapses"),
        ({"op": "mask_simplify_solve", "mask": "ghost"}, "no mask named"),
        ({"op": "stabilization_solve", "track": "shot", "into": "shot"},
         "destination equals source"),
    ]:
        with pytest.raises(OpFailed, match=needle.replace("[", "\\[")):
            kiln.op(payload)

    _seed_materials(kiln)
    for payload, needle in [
        ({"op": "texture_mipmap_report", "texture": "Nope"},
         "no texture named"),
        ({"op": "texture_contrast_report", "texture": "Nope"},
         "no texture named"),
        ({"op": "render_cost_report", "samples": 0}, "samples"),
        ({"op": "texture_blur_solve", "texture": "T_Grad", "radius": 0},
         "radius"),
        ({"op": "texture_blur_solve", "texture": "T_Grad",
          "into": "T_Grad"}, "destination equals source"),
        ({"op": "texture_levels_solve", "texture": "T_Grad"},
         "declare at least one"),
        ({"op": "texture_levels_solve", "texture": "T_Grad",
          "black": 0.8, "white": 0.2}, "white"),
        ({"op": "material_blend_synthesize", "a": "Material",
          "b": "Material"}, "same material"),
        ({"op": "material_blend_synthesize", "a": "Material",
          "b": "Ghost"}, "no material named 'Ghost'"),
        ({"op": "material_palette_report", "threshold": -1}, "threshold"),
    ]:
        with pytest.raises(OpFailed, match=needle):
            kiln.op(payload)


def test_dsl_verbs_reach_ops(kiln, tmp_path):
    _seed_tracks(kiln, tmp_path)
    for verb in ("track_velocity_report shot",
                 "track_gap_report shot",
                 "track_drift_report shot",
                 "track_pair_report shot const near",
                 "stabilization_solve shake"):
        kiln.command(verb)
    op(kiln, {"op": "mask_declare", "name": "hero", "shape": "square"})
    op(kiln, {"op": "mask_declare", "name": "other", "shape": "square",
              "cx": 0.6})
    kiln.command("mask_point_report hero")
    kiln.command("mask_overlap_report hero other")
    kiln.command("mask_simplify_solve hero")
    _seed_materials(kiln)
    for verb in ("material_palette_report",
                 "material_slot_report",
                 "texture_mipmap_report T_Grad",
                 "texture_contrast_report T_Grad",
                 "render_cost_report",
                 "texture_blur_solve T_Grad"):
        kiln.command(verb)
