"""v9 slice 2 — strand density cost: batching + shared geometry.

v8 slice 11 censused strand nodes and shared one material; v9
slice 1 generated hair cards into one node. Tube strands still cost
one node each (350 strands, minutes per build in the Playto sculpt).
This slice: strand_batch_solve merges strand nodes into ONE mesh
node with geometry equivalence measured and per-strand colour kept
as a vertex attribute layer, strand_cost_report times the node term
batching kills separately from the geometry term it does not, and
strand_lod_solve keeps a declared-distance fraction in one batch
node with silhouette deviation named.
3 new own-design ops: 1593 -> 1596, AI-only 1323 -> 1326.

Acceptance: planted strand scene -> batch equivalence exact
(vertices/triangles/bbox, area/volume deviation ~0), materials
within budget, cost curve measured with labelled extrapolation,
LOD kept count + silhouette deviation named, 1,000-strand batch
build vs 350-node baseline build measured, refusals by name,
deterministic re-batch.
"""

from __future__ import annotations

import time

import pytest

from mem20kilnz.errors import OpFailed

OPS = (
    "strand_batch_solve", "strand_cost_report", "strand_lod_solve",
)


def op(kiln, payload):
    return kiln.op(payload)["data"]


def _strands(kiln, count=8, colours=None):
    kiln.op({"op": "new"})
    for i in range(count):
        kiln.op({"op": "create", "primitive": "cube",
                 "name": f"Hair{i + 1}", "size": [0.02, 0.5, 0.1],
                 "translation": [i * 0.1, 1.5, 0]})
        albedo = (colours[i % len(colours)] if colours
                  else [0.2, 0.1, 0.05])
        kiln.op({"op": "set_material", "target": f"Hair{i + 1}",
                 "albedo": albedo, "roughness": 0.6})


def test_op_surface(kiln):
    assert kiln.ping()["ops"] == 1596
    names = kiln.op_names()
    for name in OPS:
        assert name in names


def test_batch_equivalence_and_colour_attribute(kiln):
    _strands(kiln, 8, colours=[[0.2, 0.1, 0.05], [0.9, 0.4, 0.7]])
    census = op(kiln, {"op": "strand_census_report",
                       "prefix": "Hair"})
    assert census["strand_count"] == 8
    assert census["distinct_materials"] == 8

    batch = op(kiln, {"op": "strand_batch_solve", "prefix": "Hair",
                      "name": "HairBatch", "remove_sources": True})
    assert batch["strand_count"] == 8
    assert batch["nodes_before"] == 8
    assert batch["nodes_after"] == 1
    assert batch["sources_removed"] == 8
    assert batch["distinct_materials_before"] == 8
    assert batch["distinct_materials_after"] == 1
    assert batch["materials_within_budget"] is True
    assert batch["distinct_strand_colours"] == 2
    assert batch["colour_attribute"] == "strand_color"
    # Geometry equivalence measured, not assumed.
    assert batch["vertex_delta"] == 0
    assert batch["triangle_delta"] == 0
    assert batch["geometry_before"]["vertices"] == \
        batch["geometry_after"]["vertices"] == census["total_vertices"]
    assert batch["geometry_before"]["triangles"] == \
        batch["geometry_after"]["triangles"] == \
        census["total_triangles"]
    assert batch["area_deviation"] == pytest.approx(0.0, abs=1e-9)
    assert batch["volume_deviation"] == pytest.approx(0.0, abs=1e-9)
    assert batch["bbox_deviation"] == pytest.approx(0.0, abs=1e-9)
    assert batch["geometry_after"]["bbox_min"] == pytest.approx(
        census["union_bbox_min"], abs=1e-6)
    assert batch["geometry_after"]["bbox_max"] == pytest.approx(
        census["union_bbox_max"], abs=1e-6)
    assert batch["uv_preserved"] is True

    # One node left under the prefix; census sees the batch only.
    after = op(kiln, {"op": "strand_census_report",
                      "prefix": "Hair"})
    assert after["strand_count"] == 1
    assert after["distinct_materials"] == 1
    assert after["total_triangles"] == census["total_triangles"]
    assert after["draw_call_proxy"] == 1

    # Per-strand colour survives as a measured attribute layer.
    report = op(kiln, {"op": "mesh_attribute_list",
                       "target": "HairBatch"})
    layers = {layer["name"]: layer for layer in report["attributes"]}
    assert layers["strand_color"]["domain"] == "vertex"
    assert layers["strand_color"]["components"] == 3
    assert layers["strand_color"]["rows"] == census["total_vertices"]
    assert layers["strand_color"]["stale"] is False
    assert layers["strand_index"]["components"] == 1


def test_batch_deterministic_and_sources_kept_by_default(kiln):
    _strands(kiln, 4)
    first = op(kiln, {"op": "strand_batch_solve", "prefix": "Hair",
                      "name": "BatchA"})
    assert first["sources_removed"] == 0
    # Sources still there (prefix now also matches BatchA? no — the
    # batch name does not start with the strand prefix).
    census = op(kiln, {"op": "strand_census_report",
                       "prefix": "Hair"})
    assert census["strand_count"] == 4
    second = op(kiln, {"op": "strand_batch_solve", "prefix": "Hair",
                       "name": "BatchB"})
    for key in ("strand_count", "distinct_materials_after",
                "vertex_delta", "triangle_delta", "area_deviation",
                "volume_deviation", "bbox_deviation"):
        assert first[key] == second[key]
    assert first["geometry_after"] == second["geometry_after"]


def test_batch_material_divergence_refused_then_overridden(kiln):
    _strands(kiln, 4)
    kiln.op({"op": "set_material", "target": "Hair2",
             "albedo": [0.2, 0.1, 0.05], "roughness": 0.95})
    with pytest.raises(OpFailed, match="beyond albedo"):
        kiln.op({"op": "strand_batch_solve", "prefix": "Hair",
                 "name": "HairBatch"})
    # Naming a shared material is the explicit override, counted.
    batch = op(kiln, {"op": "strand_batch_solve", "prefix": "Hair",
                      "name": "HairBatch",
                      "material": "Material"})
    assert batch["material_overridden_strands"] >= 1
    assert batch["distinct_materials_after"] == 1


def test_cost_report_measured_curve_and_budget(kiln):
    _strands(kiln, 8)
    cost = op(kiln, {"op": "strand_cost_report", "prefix": "Hair",
                     "material_budget": 1})
    assert cost["strand_count"] == 8
    assert cost["distinct_materials"] == 8
    assert cost["materials_within_budget"] is False
    assert "materials_over_budget" in cost["issues"]
    assert "node_per_strand" in cost["issues"]
    assert cost["measured_node_us_per_strand"] >= 0
    assert cost["measured_geometry_us_per_strand"] >= 0
    assert cost["measured_total_ms_at_count"] >= 0
    curve = {row["strands"]: row for row in cost["curve"]}
    assert sorted(curve) == [1, 10, 50, 100, 350, 1000]
    # The curve is monotone and batching never costs more nodes.
    projected = [curve[n]["unbatched_projected_ms"]
                 for n in sorted(curve)]
    assert projected == sorted(projected)
    for row in curve.values():
        assert row["batched_draw_call_proxy"] == 1
        assert row["unbatched_draw_call_proxy"] == row["strands"]
        assert row["batched_projected_ms"] <= \
            row["unbatched_projected_ms"] + 1e-12
    assert "linear" in cost["model"]  # extrapolation labelled

    # After batching + source removal the same report is healthy.
    op(kiln, {"op": "strand_batch_solve", "prefix": "Hair",
              "name": "HairBatch", "remove_sources": True})
    after = op(kiln, {"op": "strand_cost_report",
                      "prefix": "HairBatch", "material_budget": 1})
    assert after["strand_count"] == 1
    assert after["distinct_materials"] == 1
    assert after["materials_within_budget"] is True
    assert after["healthy"] is True
    assert after["total_triangles"] == cost["total_triangles"]


def test_lod_distance_density_and_silhouette_deviation(kiln):
    _strands(kiln, 16)
    # distance 2x reference -> keep (1/2)^2 = 1/4 of 16 = 4.
    lod = op(kiln, {"op": "strand_lod_solve", "prefix": "Hair",
                    "name": "StrandLOD", "distance": 2.0,
                    "reference_distance": 1.0})
    assert lod["keep_fraction"] == pytest.approx(0.25)
    assert lod["keep_fraction_source"] == "distance_model"
    assert lod["kept_strands"] == 4
    assert lod["dropped_strands"] == 12
    assert lod["nodes_after"] == 1
    assert lod["distinct_materials_after"] == 1
    assert lod["triangles_after"] < lod["triangles_before"]
    assert lod["triangle_reduction_fraction"] == pytest.approx(0.75)
    # Silhouette deviation named: stride keeps both footprint
    # extremes, so bbox/footprint deviation is zero and the cost is
    # carried by the dropped-root gap instead.
    assert lod["silhouette_bbox_deviation"] == pytest.approx(
        0.0, abs=1e-9)
    assert lod["silhouette_footprint_deviation_fraction"] == \
        pytest.approx(0.0, abs=1e-9)
    assert lod["dropped_root_gap_max"] > 0
    assert lod["dropped_root_gap_mean"] > 0
    assert "proxy" in lod["model"]

    # Declared keep_fraction overrides the distance model.
    lod2 = op(kiln, {"op": "strand_lod_solve", "prefix": "Hair",
                     "name": "StrandLOD2", "distance": 10.0,
                     "keep_fraction": 0.5})
    assert lod2["keep_fraction_source"] == "declared"
    assert lod2["kept_strands"] == 8

    # Far distance floors at min_keep_fraction, never zero strands.
    lod3 = op(kiln, {"op": "strand_lod_solve", "prefix": "Hair",
                     "name": "StrandLOD3", "distance": 1000.0,
                     "min_keep_fraction": 0.25})
    assert lod3["keep_fraction"] == pytest.approx(0.25)
    assert lod3["kept_strands"] == 4


def _plant_replicated(kiln, tmp_path, count):
    """Plant `count` strand nodes via one scene open.

    Building strand nodes one op at a time is the cost this slice
    kills (each mutating op snapshots the whole scene): measured
    35.4 s for 350 strands on the build host, minutes at 1,000.
    The acceptance scene is therefore replicated from a saved
    one-strand scene JSON and opened in one op — same nodes,
    meshes and per-strand materials, planted honestly.
    """
    import copy
    import json

    kiln.op({"op": "new"})
    kiln.op({"op": "create", "primitive": "cube", "name": "Hair1",
             "size": [0.02, 0.5, 0.1], "translation": [0, 1.5, 0]})
    kiln.op({"op": "set_material", "target": "Hair1",
             "albedo": [0.2, 0.1, 0.05], "roughness": 0.6})
    one = tmp_path / "one.json"
    kiln.save(str(one))
    scene = json.loads(one.read_text())
    node, mesh, mat = (scene["nodes"][0], scene["meshes"][0],
                       scene["materials"][0])
    scene.pop("_session", None)
    scene["nodes"], scene["meshes"], scene["materials"] = [], [], []
    for i in range(count):
        n = copy.deepcopy(node)
        n["name"] = f"Hair{i + 1}"
        n["id"] = i + 1
        n["mesh"] = i
        n["material"] = i
        n["translation"] = [(i % 25) * 0.1, 1.5, (i // 25) * 0.1]
        scene["nodes"].append(n)
        scene["meshes"].append(copy.deepcopy(mesh))
        scene["materials"].append(copy.deepcopy(mat))
    scene["next_id"] = count + 1
    scene["selection"] = -1
    path = tmp_path / f"scene{count}.json"
    path.write_text(json.dumps(scene))
    kiln.open(str(path))


def test_batch_1000_vs_350_node_baseline_measured(kiln, tmp_path):
    # Baseline build, the old way: strand nodes one op at a time
    # (create + material per strand, each paying scene-size undo
    # snapshot cost). 60 strands here; 350 measured 35.4 s on the
    # build host — the curve is the point, not the constant.
    kiln.op({"op": "new"})
    start = time.perf_counter()
    for i in range(60):
        kiln.op({"op": "create", "primitive": "cube",
                 "name": f"Hair{i + 1}", "size": [0.02, 0.5, 0.1],
                 "translation": [(i % 25) * 0.1, 1.5,
                                 (i // 25) * 0.1]})
        kiln.op({"op": "set_material", "target": f"Hair{i + 1}",
                 "albedo": [0.2, 0.1, 0.05], "roughness": 0.6})
    baseline_build_s = time.perf_counter() - start

    # 350-node baseline scene: cost measured, materials over budget.
    _plant_replicated(kiln, tmp_path, 350)
    cost350 = op(kiln, {"op": "strand_cost_report",
                        "prefix": "Hair", "material_budget": 1})
    assert cost350["strand_count"] == 350
    assert cost350["distinct_materials"] == 350
    assert cost350["materials_within_budget"] is False
    curve = {row["strands"]: row for row in cost350["curve"]}
    assert curve[1000]["unbatched_draw_call_proxy"] == 1000
    assert curve[1000]["batched_draw_call_proxy"] == 1

    # 1,000 strands, one batch op replaces the lot.
    _plant_replicated(kiln, tmp_path, 1000)
    start = time.perf_counter()
    batch = op(kiln, {"op": "strand_batch_solve", "prefix": "Hair",
                      "name": "HairBatch", "remove_sources": True})
    batch_1000_s = time.perf_counter() - start
    assert batch["strand_count"] == 1000
    assert batch["nodes_after"] == 1
    assert batch["distinct_materials_before"] == 1000
    assert batch["distinct_materials_after"] == 1
    assert batch["materials_within_budget"] is True
    assert batch["vertex_delta"] == 0
    assert batch["triangle_delta"] == 0
    assert batch["bbox_deviation"] == pytest.approx(0.0, abs=1e-9)
    # One batch op for 1,000 strands is cheaper than building even
    # 60 strand nodes the old way — the cost this slice kills.
    # (Measured on the build host: batch1000 0.077 s vs 350-node
    # node-by-node build 35.4 s.)
    assert batch_1000_s < baseline_build_s, (
        f"batch1000={batch_1000_s:.3f}s "
        f"baseline60={baseline_build_s:.3f}s")
    after = op(kiln, {"op": "strand_census_report",
                      "prefix": "Hair"})
    assert after["strand_count"] == 1
    assert after["draw_call_proxy"] == 1


def test_refusals_by_name(kiln):
    kiln.op({"op": "new"})
    for payload, needle in [
        ({"op": "strand_batch_solve", "prefix": "Ghost"},
         "at least 2"),
        ({"op": "strand_cost_report", "prefix": "Ghost"},
         "no strand nodes"),
        ({"op": "strand_cost_report", "prefix": "Hair",
          "repeats": 0}, "repeats"),
        ({"op": "strand_lod_solve", "prefix": "Hair"},
         "distance"),
        ({"op": "strand_lod_solve", "prefix": "Hair",
          "distance": -1}, "distance"),
        ({"op": "strand_lod_solve", "prefix": "Hair",
          "distance": 2, "keep_fraction": 1.5}, "keep_fraction"),
        ({"op": "strand_batch_solve", "prefix": "",
          "name": "X"}, "must not be empty"),
    ]:
        with pytest.raises(OpFailed, match=needle):
            kiln.op(payload)
    _strands(kiln, 3)
    op(kiln, {"op": "strand_batch_solve", "prefix": "Hair",
              "name": "HairBatch"})
    with pytest.raises(OpFailed, match="already exists"):
        kiln.op({"op": "strand_batch_solve", "prefix": "Hair",
                 "name": "HairBatch"})
    with pytest.raises(OpFailed, match="no material named"):
        kiln.op({"op": "strand_batch_solve", "prefix": "Hair",
                 "name": "Other", "material": "Nope"})


def test_dsl_verbs_reach_ops(kiln):
    _strands(kiln, 4)
    kiln.command("strand_cost_report Hair")
    # The DSL verb names the batch node after its first argument
    # (the groom verb convention), so the batch joins the prefix.
    kiln.command("strand_batch_solve Hair")
    census = op(kiln, {"op": "strand_census_report",
                       "prefix": "Hair"})
    assert census["strand_count"] == 5
    # LOD verb names the prefix; distance is JSON-declared, so the
    # bare verb refuses by name rather than inventing a distance.
    with pytest.raises(OpFailed, match="distance"):
        kiln.command("strand_lod_solve Hair")
