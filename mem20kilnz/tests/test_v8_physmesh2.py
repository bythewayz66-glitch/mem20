"""v8 slice 9 — physics/caches + mesh round 2.

Second pass over the re-audit's physics & simulation caches and
mesh-editing remainders, deepening the v7 slice 6/7 surfaces rather
than duplicating them. Bake/free/add/remove/toggle and primitive/
triangulate/remove-doubles verbs stay struck (sim_cache_bake/prune,
create/triangulate/weld already own them; fluid guides/noise and
dynamic-paint output layers have no Kilnz state to toggle). The
territory ships as measured instruments: bake coverage, storage
estimate, determinism on scene copies, temporal behaviour, fluid
stage audit, dynamic-paint layer health, rigid-body cache ->
keyframes, corner-colour reversal, split-normal audit/repair,
knife-projection crossings, rip/seam state, duplicate vertices
judged before welding, circularize deviation, composed audits.
16 new own-design ops: 1526 -> 1542, AI-only 1256 -> 1272.

Acceptance: planted defects measured with before/after numbers —
incomplete bake coverage, duplicate cache, stale cache in the
round-2 plan, paint gradient/seam, corner-colour gamut/reversal,
split-normal add/clear, knife crossings, sharp-split duplicates,
non-circular deviation; refusals by name; DSL verbs reach ops.
"""

from __future__ import annotations

import pytest

from mem20kilnz.errors import OpFailed

NEW_OPS = (
    "sim_cache_coverage_report", "sim_cache_storage_estimate",
    "sim_cache_determinism_report", "sim_cache_temporal_report",
    "fluid_stage_audit", "dynamic_paint_audit",
    "physics_round2_audit", "rigidbody_keyframe_bake_solve",
    "mesh_corner_colour_audit", "mesh_split_normal_audit",
    "mesh_knife_projection_audit", "mesh_rip_seam_audit",
    "mesh_duplicate_vertex_audit",
    "mesh_circularize_deviation_report", "mesh_round2_audit",
    "mesh_split_normal_repair_solve",
)


def op(kiln, payload):
    return kiln.op(payload)["data"]


def _lake(kiln):
    kiln.reset()
    op(kiln, {"op": "water_body_declare", "name": "Lake1",
              "kind": "lake", "width": 20, "depth": 14, "seed": 7})
    op(kiln, {"op": "water_surface_generate", "water": "Lake1"})
    op(kiln, {"op": "splash_emit", "water": "Lake1",
              "speed": 4, "x": 0, "z": 0})


def _wall(kiln):
    kiln.reset()
    kiln.op({"op": "create", "primitive": "cube", "name": "Wall",
             "size": [4.0, 3.0, 0.4]})
    op(kiln, {"op": "destruction_body_declare", "name": "WallBody",
              "target": "Wall", "material": "stone", "seed": 7})
    op(kiln, {"op": "fracture_generate", "body": "WallBody"})
    op(kiln, {"op": "damage_apply", "body": "WallBody",
              "kind": "impact", "magnitude": 60})
    op(kiln, {"op": "debris_spawn", "body": "WallBody", "speed": 0.0})


def _cube(kiln, name="Cube", size=2.0):
    kiln.reset()
    kiln.op({"op": "create", "primitive": "cube", "name": name,
             "size": [size, size, size]})


def test_op_surface(kiln):
    assert kiln.ping()["ops"] == 1542
    names = kiln.op_names()
    for n in NEW_OPS:
        assert n in names


def test_water_coverage_storage_temporal_determinism(kiln):
    _lake(kiln)
    # Fluid stages before any bake: cache stage missing, named.
    fluid0 = op(kiln, {"op": "fluid_stage_audit", "water": "Lake1"})
    body0 = fluid0["bodies"][0]
    assert body0["guides_stage"]["state"] == "absent"
    assert body0["cache_stage"]["caches"] == 0
    assert any(i["issue"] == "fluid_cache_missing"
               for i in fluid0["issues"])
    baked = op(kiln, {"op": "sim_cache_bake", "kind": "water",
                      "source": "Lake1", "name": "LakeCache",
                      "frames": 8, "dt": 0.033})
    assert baked["frames"] == 8
    cov = op(kiln, {"op": "sim_cache_coverage_report",
                    "cache": "LakeCache", "expected_frames": 16})
    assert cov["coverage_fraction"] == pytest.approx(0.5)
    assert cov["complete"] is False
    assert cov["gap_count"] == 0
    assert cov["span_seconds"] == pytest.approx(7 * 0.033)
    cov_full = op(kiln, {"op": "sim_cache_coverage_report",
                         "cache": "LakeCache", "expected_frames": 8})
    assert cov_full["complete"] is True
    store = op(kiln, {"op": "sim_cache_storage_estimate",
                      "cache": "LakeCache", "target_frames": 80})
    assert store["bytes_now"] > 0
    assert store["projected_bytes"] == pytest.approx(
        store["bytes_per_frame"] * 80)
    assert store["projected_bytes"] > store["bytes_now"] * 9
    assert 0.0 <= store["delta_zero_fraction"] <= 1.0
    assert store["unique_quantized_values"] > 1
    temporal = op(kiln, {"op": "sim_cache_temporal_report",
                         "cache": "LakeCache"})
    assert temporal["intervals"] == 7
    assert temporal["interval_rms_max"] >= temporal["interval_rms_mean"]
    assert temporal["momentum_drift"] is None
    det = op(kiln, {"op": "sim_cache_determinism_report",
                    "cache": "LakeCache", "frames": 4})
    assert det["deterministic"] is True
    assert det["hash_matches"] == 4
    assert det["max_value_diff"] == 0
    assert det["scene_untouched"] is True
    fluid = op(kiln, {"op": "fluid_stage_audit", "water": "Lake1"})
    body = fluid["bodies"][0]
    assert body["data_stage"]["sim_started"] is True
    assert body["data_stage"]["cells"] > 0
    assert body["mesh_stage"]["surface_nodes_present"] >= 1
    assert body["noise_stage"]["height_rms"] >= 0
    assert body["cache_stage"]["fresh"] == 1
    # Advance source: round-2 audit plans a rebake, measured.
    op(kiln, {"op": "water_sim_step", "water": "Lake1", "steps": 30})
    audit = op(kiln, {"op": "physics_round2_audit"})
    assert any(i["issue"] == "cache_stale" for i in audit["issues"])
    plan = {p["cache"]: p for p in audit["invalidation_plan"]}
    assert plan["LakeCache"]["action"] == "rebake"
    assert audit["healthy"] is False
    assert audit["score"] < 100


def test_debris_duplicate_cache_and_keyframe_bake(kiln):
    _wall(kiln)
    baked = op(kiln, {"op": "sim_cache_bake", "kind": "debris",
                      "source": "WallBody", "name": "WallCache",
                      "frames": 2, "dt": 0.5})
    pieces = baked["values_per_frame"] // 3
    assert pieces > 0
    # Identical second capture of the settled state is a duplicate
    # only if frames/hash match; bake a 1-frame pair to plant it.
    op(kiln, {"op": "sim_cache_bake", "kind": "debris",
              "source": "WallBody", "name": "DupA", "frames": 1})
    op(kiln, {"op": "sim_cache_bake", "kind": "debris",
              "source": "WallBody", "name": "DupB", "frames": 1})
    audit = op(kiln, {"op": "physics_round2_audit"})
    dup = [i for i in audit["issues"] if i["issue"] == "duplicate_cache"]
    assert len(dup) == 1
    assert dup[0]["bytes_reclaimable"] > 0
    assert audit["bytes_reclaimable"] == dup[0]["bytes_reclaimable"]
    plan = {p["cache"]: p for p in audit["invalidation_plan"]}
    assert plan[dup[0]["cache"]]["action"] == "remove_duplicate"
    # Rigid-body cache -> keyframes, measured.
    kf = op(kiln, {"op": "rigidbody_keyframe_bake_solve",
                   "cache": "WallCache", "clip": "WallFall", "fps": 24})
    assert kf["pieces"] == pieces
    assert kf["tracks"] == pieces
    assert kf["keys_total"] == pieces * 2
    assert kf["frame_first"] == 1
    assert kf["frame_last"] == 13  # 1 + round(0.5*24)
    assert kf["max_key_deviation"] < 1e-6
    assert kf["max_piece_step"] > 0
    assert kf["last_key_vs_live_rest_max"] == pytest.approx(0.0, abs=1e-9)
    with pytest.raises(OpFailed):
        kiln.op({"op": "rigidbody_keyframe_bake_solve",
                 "cache": "WallCache", "clip": "WallFall"})
    kf2 = op(kiln, {"op": "rigidbody_keyframe_bake_solve",
                    "cache": "WallCache", "clip": "WallFall",
                    "replace": True})
    assert kf2["replaced"] is True
    temporal = op(kiln, {"op": "sim_cache_temporal_report",
                         "cache": "WallCache"})
    assert temporal["momentum_drift"] is not None
    assert temporal["intervals"] == 1


def test_dynamic_paint_and_corner_colour(kiln):
    _cube(kiln)
    # No paint layer: absence reported, not invented.
    audit0 = op(kiln, {"op": "dynamic_paint_audit", "target": "Cube"})
    assert audit0["layer_count"] == 0
    assert audit0["healthy"] is False
    op(kiln, {"op": "paint_layer_declare", "target": "Cube",
              "layer": "paint", "source": "height",
              "low": [0, 0, 0], "high": [1, 0, 0]})
    audit = op(kiln, {"op": "dynamic_paint_audit", "target": "Cube"})
    assert audit["layer_count"] == 1
    layer = audit["layers"][0]
    assert layer["rows"] == 8
    assert layer["stale"] is False
    assert layer["gradient_max"] == pytest.approx(1.0)
    assert layer["gradient_over_threshold"] > 0
    assert any(i["issue"] == "paint_gradient_over_threshold"
               for i in audit["issues"])
    # Corner colour with a planted out-of-gamut value.
    values = []
    for tri in range(12):
        values += [1.0, 0.0, 0.0, 0.0, 1.0, 0.0, 0.0, 0.0, 1.0]
    values[0] = 1.5
    op(kiln, {"op": "mesh_attribute_declare", "target": "Cube",
              "attribute": "corner_rgb", "source": "values",
              "domain": "corner", "components": 3, "values": values})
    cc = op(kiln, {"op": "mesh_corner_colour_audit", "target": "Cube"})
    assert cc["present"] is True
    assert cc["rows"] == 36
    assert cc["out_of_gamut_values"] == 1
    assert cc["reversal_deviation_max"] > 1.0
    assert cc["constant_triangles"] == 0
    assert cc["healthy"] is False
    paint2 = op(kiln, {"op": "dynamic_paint_audit", "target": "Cube"})
    assert paint2["layer_count"] == 2


def test_split_normal_add_clear_and_round2(kiln):
    _cube(kiln)
    before = op(kiln, {"op": "mesh_split_normal_audit",
                       "target": "Cube"})
    assert before["expected_corner_rows"] == 36
    repaired = op(kiln, {"op": "mesh_split_normal_repair_solve",
                         "target": "Cube", "threshold_deg": 1})
    # Cube face normals sit ~54.7deg from vertex normals: authored
    # (added or kept), none cleared at a 1deg threshold.
    assert repaired["cleared_to_smooth"] == 0
    after = op(kiln, {"op": "mesh_split_normal_audit",
                      "target": "Cube"})
    assert after["authored_corners"] == 36
    assert after["zero_normals"] == 0
    assert after["nonunit_normals"] == 0
    assert after["split_vertices"] == 8
    assert after["angle_to_face_buckets_deg"]["0_1"] == 36
    # Clear territory: 90deg threshold clears every split to smooth.
    cleared = op(kiln, {"op": "mesh_split_normal_repair_solve",
                        "target": "Cube", "threshold_deg": 90})
    assert cleared["cleared_to_smooth"] == 36
    after2 = op(kiln, {"op": "mesh_split_normal_audit",
                       "target": "Cube"})
    assert after2["authored_corners"] == 0
    assert after2["split_vertices"] == 0
    audit = op(kiln, {"op": "mesh_round2_audit", "target": "Cube"})
    assert audit["healthy"] is True
    assert audit["score"] == 100


def test_knife_rip_duplicate_circularize(kiln):
    _cube(kiln)
    kiln.op({"op": "create", "primitive": "plane", "name": "Cutter",
             "size": [4.0, 4.0, 4.0]})
    knife = op(kiln, {"op": "mesh_knife_projection_audit",
                      "target": "Cube", "cutter": "Cutter",
                      "axis": "z"})
    assert knife["outline_edges"] == 4
    assert knife["projected_cut_length"] > 0
    assert knife["triangles_crossed"] > 0
    assert knife["segment_triangle_crossings"] >= knife["triangles_crossed"]
    seam = op(kiln, {"op": "mesh_rip_seam_audit", "target": "Cube"})
    assert seam["boundary_edges"] == 0
    assert seam["nonmanifold_edges"] == 0
    assert seam["coincident_duplicate_vertices"] == 0
    assert seam["healthy"] is True
    dup0 = op(kiln, {"op": "mesh_duplicate_vertex_audit",
                     "target": "Cube"})
    assert dup0["duplicate_vertices"] == 0
    assert dup0["weld_safe"] is True
    circ = op(kiln, {"op": "mesh_circularize_deviation_report",
                     "target": "Cube", "axis": "z"})
    # Cube corners in plan: radius sqrt(2) each, exactly circular.
    assert circ["radius"]["mean"] == pytest.approx(2 ** 0.5)
    assert circ["radial_deviation_max"] == pytest.approx(0.0, abs=1e-6)
    assert circ["angular_coverage_fraction"] == pytest.approx(4 / 36)  # 4 plan corners, paired in z
    assert circ["largest_angular_gap_deg"] == pytest.approx(90.0)
    # Plant duplicates: sharp split 8 -> 24 verts.
    op(kiln, {"op": "mesh_sharp_edge_split", "target": "Cube",
              "angle_deg": 30})
    dup = op(kiln, {"op": "mesh_duplicate_vertex_audit",
                    "target": "Cube"})
    assert dup["vertices"] == 24
    assert dup["clusters"] == 8
    assert dup["duplicate_vertices"] == 16
    assert dup["largest_cluster"] == 3
    audit = op(kiln, {"op": "mesh_round2_audit", "target": "Cube"})
    assert any(i["issue"] == "coincident_duplicate_vertices"
               for i in audit["issues"])
    assert audit["healthy"] is False


def test_refusals_by_name(kiln):
    _cube(kiln)
    with pytest.raises(OpFailed):
        kiln.op({"op": "sim_cache_coverage_report", "cache": "Nope"})
    with pytest.raises(OpFailed):
        kiln.op({"op": "fluid_stage_audit", "water": "Nope"})
    with pytest.raises(OpFailed):
        kiln.op({"op": "mesh_knife_projection_audit",
                 "target": "Cube"})
    with pytest.raises(OpFailed):
        kiln.op({"op": "mesh_knife_projection_audit",
                 "target": "Cube", "cutter": "Nope"})
    with pytest.raises(OpFailed):
        kiln.op({"op": "mesh_circularize_deviation_report",
                 "target": "Cube", "axis": "w"})
    with pytest.raises(OpFailed):
        kiln.op({"op": "mesh_duplicate_vertex_audit",
                 "target": "Cube", "tolerance": -1})
    with pytest.raises(OpFailed):
        kiln.op({"op": "mesh_split_normal_repair_solve",
                 "target": "Cube", "threshold_deg": 200})
    with pytest.raises(OpFailed):
        kiln.op({"op": "dynamic_paint_audit", "target": "Cube",
                 "layer": "missing"})
    _lake(kiln)
    op(kiln, {"op": "sim_cache_bake", "kind": "water",
              "source": "Lake1", "name": "LakeCache", "frames": 2})
    with pytest.raises(OpFailed):
        kiln.op({"op": "rigidbody_keyframe_bake_solve",
                 "cache": "LakeCache"})
    with pytest.raises(OpFailed):
        kiln.op({"op": "sim_cache_storage_estimate",
                 "cache": "LakeCache", "target_frames": 0})


def test_dsl_verbs_reach_ops(kiln):
    _cube(kiln)
    for verb in ("mesh_split_normal_audit Cube",
                 "mesh_duplicate_vertex_audit Cube",
                 "mesh_rip_seam_audit Cube",
                 "mesh_round2_audit Cube",
                 "dynamic_paint_audit Cube",
                 "fluid_stage_audit",
                 "physics_round2_audit"):
        kiln.command(verb)
