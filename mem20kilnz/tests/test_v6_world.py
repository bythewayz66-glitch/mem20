"""v6 slice 2 — environment & world building: a world judged by rules.

34 new own-design ops: 954 -> 988, AI-only 684 -> 718 of 1,000.
Terrain is a real heightfield mesh; scatter is real species instances
placed under declared slope/height/moisture/spacing rules and graded
against them on the live geometry; biomes declare species/palette/
density and violations are named; paths are A*-laid ribbons whose
grade is measured on the built geometry.

Acceptance: terrain + scatter + path scene — scatter conformance
measured, a planted cactus in an alpine biome caught by name and
repaired, path grade within limits or named and repaired.
"""

from __future__ import annotations

import pytest

from mem20kilnz.errors import OpFailed

WORLD_OPS = (
    "terrain_measure", "terrain_slope_report", "terrain_elevation_report",
    "terrain_erosion_report", "terrain_water_report",
    "scatter_conformance_report", "scatter_density_report",
    "scatter_spacing_report", "biome_consistency_report",
    "biome_palette_report", "path_grade_report",
    "path_connectivity_report", "world_composition_report",
    "world_sightline_report", "world_scale_report", "world_compare",
    "world_audit", "world_gate",
    "terrain_generate", "terrain_erode", "terrain_smooth",
    "terrain_flatten_area", "terrain_raise_area", "scatter_apply",
    "scatter_remove", "scatter_repair", "scatter_thin", "biome_repair",
    "path_lay", "path_grade_repair", "landmark_place", "landmark_remove",
    "world_preset_apply", "world_repair_pass",
)

RULES = {"max_slope_deg": 30, "min_spacing": 1.5}


def op(kiln, payload):
    return kiln.op(payload)["data"]


def _world(kiln):
    kiln.reset()
    op(kiln, {"op": "terrain_generate", "name": "Terrain", "seed": 5,
             "size": 60, "resolution": 64, "amplitude": 7,
             "feature": "hills", "roughness": 0.5})


def test_op_surface_is_1124(kiln):
    assert kiln.ping()["ops"] == 1345
    names = kiln.op_names()
    for name in WORLD_OPS:
        assert name in names


def test_acceptance_terrain_scatter_path_biome(kiln):
    _world(kiln)
    placed = op(kiln, {"op": "scatter_apply", "set": "World",
                      "species": "pine", "count": 80, "seed": 3,
                      "cluster": 0.5, **RULES})
    assert placed["placed"] == 80
    assert placed["conformance"] == 1.0
    op(kiln, {"op": "scatter_apply", "set": "World", "species": "rock",
             "count": 30, "seed": 4, **RULES})
    conf = op(kiln, {"op": "scatter_conformance_report", "set": "World",
                    **RULES})
    assert conf["total"] == 110
    assert conf["conformance"] == 1.0

    # Planted biome violation: cactus in an alpine biome.
    op(kiln, {"op": "scatter_apply", "set": "World", "species": "cactus",
             "count": 5, "seed": 9, **RULES})
    bio = op(kiln, {"op": "biome_consistency_report", "set": "World",
                   "biome": "alpine"})
    assert bio["species_violations"] == 5
    assert all(v["species"] == "cactus" for v in bio["violations"])
    assert bio["consistency_score"] < 1.0
    fixed = op(kiln, {"op": "biome_repair", "set": "World",
                     "biome": "alpine"})
    assert fixed["removed_species_violations"] == 5
    assert fixed["species_violations"] == 0
    assert fixed["consistency_score"] > bio["consistency_score"]

    # Path across the terrain under a grade limit.
    path = op(kiln, {"op": "path_lay", "name": "Path_Main",
                    "from": [-27, 0], "to": [27, 0],
                    "max_grade": 0.25, "width": 2})
    assert path["length"] >= path["straight_distance"]
    grade = op(kiln, {"op": "path_grade_report", "path": "Path_Main",
                     "max_grade": 0.25})
    if not grade["within_grade_limit"]:
        repaired = op(kiln, {"op": "path_grade_repair", "path": "Path_Main",
                            "max_grade": 0.25})
        assert repaired["within_grade_limit"]
        assert repaired["max_grade"] <= 0.25 + 1e-9
    audit = op(kiln, {"op": "world_audit", "set": "World",
                     "biome": "alpine", **RULES})
    assert audit["world_score"] > 0.8
    gate = op(kiln, {"op": "world_gate", "set": "World", "biome": "alpine",
                    "min_score": 0.5, **RULES})
    assert gate["pass"]


def test_terrain_reports_and_reshape(kiln):
    _world(kiln)
    m = op(kiln, {"op": "terrain_measure"})
    assert m["relief"] > 0 and m["surface_area"] > 3600
    slope = op(kiln, {"op": "terrain_slope_report"})
    assert 0 <= slope["walkable_fraction_under_20deg"] <= 1
    elev = op(kiln, {"op": "terrain_elevation_report"})
    assert elev["min_height"] < elev["p50_height"] < elev["max_height"]
    ero = op(kiln, {"op": "terrain_erosion_report", "talus_deg": 20})
    assert ero["edges"] > 0
    water = op(kiln, {"op": "terrain_water_report"})
    assert water["max_flow_accumulation_cells"] >= 1
    eroded = op(kiln, {"op": "terrain_erode", "iterations": 30,
                      "talus_deg": 20})
    assert eroded["material_moved"] >= 0
    assert eroded["after"]["max_slope_deg"] <= \
        eroded["before"]["max_slope_deg"] + 1e-6
    smooth = op(kiln, {"op": "terrain_smooth", "iterations": 3})
    assert smooth["after"]["roughness_mad"] <= \
        smooth["before"]["roughness_mad"] + 1e-6
    flat = op(kiln, {"op": "terrain_flatten_area", "center": [0, 0],
                    "radius": 8, "height": 1.0})
    assert flat["vertices_touched"] > 0
    raised = op(kiln, {"op": "terrain_raise_area", "center": [10, 10],
                      "radius": 6, "amount": 3})
    assert raised["after"]["max_height"] >= raised["before"]["max_height"]


def test_scatter_rules_refuse_to_force_violations(kiln):
    _world(kiln)
    # Impossible spacing: shortfall named, conformance still perfect.
    placed = op(kiln, {"op": "scatter_apply", "set": "Sparse",
                      "species": "pine", "count": 200, "seed": 1,
                      "max_slope_deg": 90, "min_spacing": 25})
    assert placed["placed"] < 200
    assert "shortfall_reason" in placed
    assert placed["conformance"] == 1.0
    spacing = op(kiln, {"op": "scatter_spacing_report", "set": "Sparse"})
    assert spacing["closest_distance"] >= 25 - 1e-6
    density = op(kiln, {"op": "scatter_density_report", "set": "Sparse"})
    assert density["total"] == placed["placed"]
    thinned = op(kiln, {"op": "scatter_thin", "set": "Sparse",
                       "fraction": 0.5})
    assert thinned["after"] < thinned["before"]
    removed = op(kiln, {"op": "scatter_remove", "set": "Sparse"})
    assert removed["removed"] == thinned["after"]


def test_scatter_repair_moves_violators(kiln):
    _world(kiln)
    op(kiln, {"op": "scatter_apply", "set": "World", "species": "pine",
             "count": 40, "seed": 2, "max_slope_deg": 90})
    # Tighten the rule after placement: steep-slope pines now violate.
    conf = op(kiln, {"op": "scatter_conformance_report", "set": "World",
                    "max_slope_deg": 5})
    repaired = op(kiln, {"op": "scatter_repair", "set": "World",
                        "max_slope_deg": 5, "seed": 7})
    assert repaired["conformance"] == 1.0
    assert repaired["moved"] + repaired["removed_unplaceable"] >= \
        conf["violating"]


def test_landmark_composition_sightline_scale(kiln):
    _world(kiln)
    op(kiln, {"op": "scatter_apply", "set": "World", "species": "pine",
             "count": 50, "seed": 6, **RULES})
    lm = op(kiln, {"op": "landmark_place", "name": "Watch", "kind": "tower",
                  "at": [8, -6], "height": 10})
    assert lm["landmark"] == "Landmark_Watch"
    comp = op(kiln, {"op": "world_composition_report", "set": "World"})
    assert comp["landmarks"] == 1
    assert comp["focal_hierarchy"][0]["landmark"] == "Landmark_Watch"
    sight = op(kiln, {"op": "world_sightline_report", "from": [-25, 0]})
    assert sight["total_landmarks"] == 1
    assert "visible" in sight["sightlines"][0]
    scale = op(kiln, {"op": "world_scale_report", "set": "World"})
    assert scale["by_species"]["pine"]["count"] == 50
    conn = op(kiln, {"op": "path_connectivity_report", "tolerance": 100})
    assert conn["fully_connected"]
    op(kiln, {"op": "landmark_remove", "name": "Watch"})
    comp2 = op(kiln, {"op": "world_composition_report", "set": "World"})
    assert "no_landmark_focal_point" in comp2["findings"]


def test_world_preset_and_repair_pass(kiln):
    kiln.reset()
    preset = op(kiln, {"op": "world_preset_apply", "preset": "desert",
                      "seed": 11, "per_species": 25})
    assert preset["audit"]["world_score"] > 0.7
    bio = op(kiln, {"op": "biome_consistency_report", "set": "World",
                   "biome": "desert"})
    assert bio["species_violations"] == 0
    palette = op(kiln, {"op": "biome_palette_report", "biome": "desert"})
    assert "cactus" in palette["allowed_species"]
    repaired = op(kiln, {"op": "world_repair_pass", "set": "World",
                        "biome": "desert", "max_slope_deg": 30,
                        "min_spacing": 1.2})
    assert repaired["after"]["world_score"] >= \
        repaired["before"]["world_score"] - 1e-9


def test_world_compare_and_named_refusals(kiln):
    _world(kiln)
    op(kiln, {"op": "terrain_generate", "name": "TerrainB", "seed": 9,
             "size": 60, "resolution": 32, "amplitude": 12,
             "feature": "ridge"})
    cmp_ = op(kiln, {"op": "world_compare", "terrain": "Terrain",
                    "other": "TerrainB"})
    assert "relief_delta" in cmp_
    with pytest.raises(OpFailed):
        op(kiln, {"op": "terrain_generate", "name": "Terrain"})
    with pytest.raises(OpFailed):
        op(kiln, {"op": "terrain_generate", "name": "T2",
                 "feature": "volcano"})
    with pytest.raises(OpFailed):
        op(kiln, {"op": "scatter_apply", "species": "dragon"})
    with pytest.raises(OpFailed):
        op(kiln, {"op": "biome_consistency_report", "biome": "moon"})
    with pytest.raises(OpFailed):
        op(kiln, {"op": "path_lay", "from": [500, 500], "to": [0, 0]})
    with pytest.raises(OpFailed):
        op(kiln, {"op": "landmark_place", "kind": "castle", "at": [0, 0]})
