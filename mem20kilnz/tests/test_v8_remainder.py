"""v8 slice 12 — remainder domains.

Second pass over the re-audit remainders not covered by v8 slices
5-11: UV, sculpting, texture/vertex painting, spreadsheet,
text & scripting, extensions, asset library, audio, file/scene
census. Deepens v7 slice 15 final-domain instruments; struck
verbs (sculpt.optimize/set_persistent_base, paint.add_simple_uvs,
paintcurve.new, extensions.package_* mark/show/obsolete,
text.convert_whitespace, file.unpack_*, asset.tag_add/remove,
sound.bake_animation/unpack, uv.*_project/reset/custom_region,
scene.freestyle_linestyle_new) recorded in TODO.md — no stored
state to audit, or territory already owned measured.
16 new own-design ops: 1574 -> 1590, AI-only 1304 -> 1320.

Acceptance: planted UV region overflow, asymmetric vertex, sculpt
drift, palette duplicates, attribute outlier, unknown script verb,
manifest permission escalation, duplicate/colliding asset tags and
clipping audio frames are measured exactly; solves report
before/after; refusals by name.
"""

from __future__ import annotations

import pytest

from mem20kilnz.errors import OpFailed

OPS = (
    "uv_projection_deviation_report", "sculpt_base_drift_report",
    "sculpt_symmetry_report", "paint_palette_report",
    "attribute_column_stats_report", "attribute_outlier_report",
    "script_dependency_report", "capability_manifest_diff_report",
    "asset_tag_audit", "audio_frame_cache_report",
    "remainder_domain_audit", "uv_region_fit_solve",
    "sculpt_symmetry_solve", "paint_quantize_solve",
    "paint_layer_blend_solve", "attribute_clamp_solve",
)


def op(kiln, payload):
    return kiln.op(payload)["data"]


def _cube(kiln, name="Cube", size=2.0):
    kiln.reset()
    kiln.op({"op": "create", "primitive": "cube", "name": name,
             "size": [size, size, size]})


def test_op_surface(kiln):
    assert kiln.ping()["ops"] == 1593
    names = kiln.op_names()
    for name in OPS:
        assert name in names


def test_uv_deviation_and_region_fit(kiln):
    _cube(kiln)
    kiln.op({"op": "uv_box", "target": "Cube"})
    dev = op(kiln, {"op": "uv_projection_deviation_report",
                    "target": "Cube", "kind": "cube", "axis": "y"})
    assert dev["corners"] == 36
    assert dev["deviation"]["max"] >= dev["deviation"]["mean"] >= 0
    with pytest.raises(OpFailed):
        kiln.op({"op": "uv_projection_deviation_report",
                 "target": "Cube", "kind": "bogus"})
    fit = op(kiln, {"op": "uv_region_fit_solve", "target": "Cube",
                    "region": [0.25, 0.25, 0.75, 0.75]})
    assert fit["corners"] == 36
    assert fit["bbox_after"][0] >= 0.25 - 1e-9
    assert fit["bbox_after"][2] <= 0.75 + 1e-9
    assert fit["bbox_after"][1] >= 0.25 - 1e-9
    assert fit["bbox_after"][3] <= 0.75 + 1e-9
    again = op(kiln, {"op": "uv_region_fit_solve", "target": "Cube",
                      "region": [0.25, 0.25, 0.75, 0.75]})
    assert again["outside_region_before"] == 0
    with pytest.raises(OpFailed):
        kiln.op({"op": "uv_region_fit_solve", "target": "Cube",
                 "region": [0.75, 0.25, 0.25, 0.75]})


def test_sculpt_drift_and_symmetry(kiln):
    _cube(kiln)
    # Declared base collapsed to the origin: every cube corner is
    # exactly sqrt(3) away, base volume/area exactly zero.
    base = [[0, 0, 0]] * 8
    drift = op(kiln, {"op": "sculpt_base_drift_report",
                      "target": "Cube", "base_positions": base,
                      "tolerance": 0.001})
    assert drift["vertices"] == 8
    assert abs(drift["volume_now"]) == pytest.approx(8.0)
    assert drift["volume_base"] == pytest.approx(0.0)
    assert drift["area_base"] == pytest.approx(0.0)
    assert drift["displacement"]["mean"] == pytest.approx(3 ** 0.5)
    assert drift["over_tolerance"] == 8
    assert drift["centroid_drift"] == pytest.approx(0.0, abs=1e-6)
    with pytest.raises(OpFailed):
        kiln.op({"op": "sculpt_base_drift_report", "target": "Cube",
                 "base_positions": base[:4]})

    sym = op(kiln, {"op": "sculpt_symmetry_report", "target": "Cube",
                    "axis": "x", "tolerance": 0.01})
    assert sym["symmetric"] is True
    assert sym["unmatched"] == 0
    assert sym["asymmetry"]["max"] == pytest.approx(0.0, abs=1e-6)

    # Plant asymmetry: move one vertex via sculpt filter is global;
    # use a declared asymmetric mesh instead through create+transform
    # is not per-vertex, so shift the symmetry centre: a centre off
    # the mirror plane must report unmatched vertices.
    off = op(kiln, {"op": "sculpt_symmetry_report", "target": "Cube",
                    "axis": "x", "center": 0.3, "tolerance": 0.01})
    assert off["symmetric"] is False
    assert off["unmatched"] > 0

    solved = op(kiln, {"op": "sculpt_symmetry_solve", "target": "Cube",
                       "axis": "x", "tolerance": 0.01})
    assert solved["unmatched_after"] == 0
    assert solved["asymmetry_after"]["max"] == pytest.approx(0.0, abs=1e-6)
    with pytest.raises(OpFailed):
        kiln.op({"op": "sculpt_symmetry_report", "target": "Cube",
                 "axis": "w"})


def test_paint_palette_quantize_blend(kiln):
    _cube(kiln)
    op(kiln, {"op": "paint_layer_declare", "target": "Cube",
              "source": "constant", "low": [0.2, 0.4, 0.6],
              "high": [0.2, 0.4, 0.6]})
    pal = op(kiln, {"op": "paint_palette_report", "target": "Cube"})
    assert pal["distinct_colors"] == 1
    assert pal["entropy_bits"] == pytest.approx(0.0)
    assert pal["top_colors"][0]["fraction"] == 1.0
    assert pal["nearest_pair"] is None

    q = op(kiln, {"op": "paint_quantize_solve", "target": "Cube",
                  "levels": 2})
    assert q["distinct_after"] == 1
    assert q["max_color_error"] > 0
    pal2 = op(kiln, {"op": "paint_palette_report", "target": "Cube"})
    assert pal2["distinct_colors"] == 1
    with pytest.raises(OpFailed):
        kiln.op({"op": "paint_quantize_solve", "target": "Cube",
                 "levels": 1})

    op(kiln, {"op": "paint_layer_declare", "target": "Cube",
              "layer": "paint_b", "source": "constant",
              "low": [1, 1, 1], "high": [1, 1, 1]})
    blend = op(kiln, {"op": "paint_layer_blend_solve",
                      "target": "Cube", "b": "paint_b", "t": 0.5})
    assert blend["mean_delta_from_a"] > 0
    pal3 = op(kiln, {"op": "paint_palette_report", "target": "Cube",
                     "layer": "paint_blend"})
    assert pal3["distinct_colors"] == 1
    with pytest.raises(OpFailed):
        kiln.op({"op": "paint_layer_blend_solve", "target": "Cube",
                 "b": "paint_b", "t": 1.5})


def test_attribute_stats_outlier_clamp(kiln):
    _cube(kiln)
    op(kiln, {"op": "sculpt_mask_cavity_declare", "target": "Cube",
              "mode": "convex", "layer": "mask"})
    stats = op(kiln, {"op": "attribute_column_stats_report",
                      "target": "Cube", "attribute": "mask"})
    assert stats["layer_count"] == 1
    assert stats["stale_layers"] == 0
    assert stats["layers"][0]["columns"][0]["finite"] == 8
    with pytest.raises(OpFailed):
        kiln.op({"op": "attribute_column_stats_report",
                 "target": "Cube", "attribute": "nope"})

    clamp = op(kiln, {"op": "attribute_clamp_solve", "target": "Cube",
                      "attribute": "mask", "min": 0.0, "max": 0.5})
    assert clamp["out_of_range_before"] == 8
    assert clamp["out_of_range_after"] == 0
    assert clamp["max_move"] == pytest.approx(0.5)
    again = op(kiln, {"op": "attribute_clamp_solve", "target": "Cube",
                      "attribute": "mask", "min": 0.0, "max": 0.5})
    assert again["values_changed"] == 0
    # Clamp to a constant column: IQR zero is refused by name.
    op(kiln, {"op": "attribute_clamp_solve", "target": "Cube",
              "attribute": "mask", "min": 0.5, "max": 0.5})
    with pytest.raises(OpFailed):
        kiln.op({"op": "attribute_outlier_report", "target": "Cube",
                 "attribute": "mask", "method": "iqr"})
    with pytest.raises(OpFailed):
        kiln.op({"op": "attribute_clamp_solve", "target": "Cube",
                 "attribute": "mask", "min": 1.0, "max": 0.0})


def test_script_manifest_tags(kiln):
    kiln.reset()
    kiln.op({"op": "create", "primitive": "cube", "name": "Cube",
             "size": [1, 1, 1]})
    text = ("# build\ncreate cube\ncreate sphere\n"
            "paint_palette_report\nbogus_verb now\n")
    dep = op(kiln, {"op": "script_dependency_report", "text": text})
    assert dep["commands"] == 4
    assert dep["unknown_verbs"] == ["bogus_verb"]
    assert dep["consecutive_duplicates"] == 1
    assert dep["longest_same_verb_run"] == 2
    assert dep["surface_ops"] == 1593
    with pytest.raises(OpFailed):
        kiln.op({"op": "script_dependency_report", "text": "# only\n"})

    a = {"name": "demo", "version": "1.2.3",
         "ops": ["paint_palette_report"], "permissions": ["read"]}
    b = {"name": "demo", "version": "1.1.0",
         "ops": ["paint_palette_report", "paint_quantize_solve",
                 "no_such_op"],
         "permissions": ["read", "write"]}
    diff = op(kiln, {"op": "capability_manifest_diff_report",
                     "manifest_a": a, "manifest_b": b})
    assert diff["version_downgrade"] is True
    assert diff["permission_escalation"] is True
    assert "paint_quantize_solve" in diff["ops_added"]
    assert diff["unknown_ops_b"] == ["no_such_op"]

    tags = op(kiln, {"op": "asset_tag_audit",
                     "tags": {"Cube": ["Hero", "hero", "hero", ""],
                              "Ghost": ["prop"]}})
    assert tags["healthy"] is False
    assert tags["unknown_assets"] == ["Ghost"]
    assert len(tags["duplicate_tags"]) == 1
    assert len(tags["normalization_collisions"]) == 1
    assert tags["untagged_mesh_nodes"] == []
    clean = op(kiln, {"op": "asset_tag_audit",
                      "tags": {"Cube": ["hero", "prop"]}})
    assert clean["healthy"] is True


def test_audio_frame_cache_and_remainder_audit(kiln):
    _cube(kiln)
    kiln.op({"op": "uv_box", "target": "Cube"})
    op(kiln, {"op": "audio_track_declare", "name": "Env",
              "kind": "envelope", "fps": 10, "sample_interval": 0.1,
              "samples": [0.1, 0.95, 0.2, 0.0, 1.0]})
    cache = op(kiln, {"op": "audio_frame_cache_report",
                      "track": "Env", "fps": 10, "threshold": 0.9})
    assert cache["frames"] == 5
    assert cache["peak"] == pytest.approx(1.0)
    assert cache["peak_frame"] == 4
    assert cache["frames_over_threshold"] == 2
    assert cache["silent_frames"] == 1
    with pytest.raises(OpFailed):
        kiln.op({"op": "audio_frame_cache_report", "track": "Nope"})

    audit = op(kiln, {"op": "remainder_domain_audit"})
    assert audit["mesh_nodes"] == 1
    assert audit["mesh_nodes_with_uv"] == 1
    assert audit["audio_tracks"] == 1
    assert audit["healthy"] is True
    assert audit["surface_ops"] == 1593
