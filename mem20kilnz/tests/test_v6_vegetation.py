"""v6 slice 5 — vegetation & organic growth.

34 new own-design ops: 1056 -> 1090, AI-only 786 -> 820 of 1,000.
Declared species plants grown by seeded branching rules into real
branch/root/leaf-cluster nodes; branch angles and phyllotaxis
divergence graded against the species model, canopy/root balance,
seasonal leaf state, wilt from moisture vs water need, and biome
fit measured per plant; pruning and repairs report before/after
numbers.

Acceptance: an oak grown natural (angle/phyllotaxis deviation
small, gate passes); a planted angle+phyllotaxis bias caught by
name and repaired to near-zero deviation; a cactus in a wetland
flagged biome_mismatch and transplanted to desert; winter strips
a deciduous canopy; a grove plants with spacing honoured and a
biome-impossible grove is refused with nothing planted.
"""

from __future__ import annotations

import pytest

from mem20kilnz.errors import OpFailed

VEGETATION_OPS = (
    "vegetation_list", "vegetation_inspect", "growth_model_report",
    "branch_structure_report", "branch_angle_report",
    "phyllotaxis_report", "canopy_report", "root_structure_report",
    "seasonal_state_report", "plant_health_report",
    "growth_rate_report", "biome_fit_report",
    "vegetation_spacing_report", "light_competition_report",
    "pruning_need_report", "branch_crossing_report",
    "vegetation_audit", "vegetation_gate",
    "vegetation_declare", "vegetation_remove", "vegetation_copy",
    "vegetation_grow", "vegetation_age_advance", "season_set",
    "moisture_set", "vegetation_prune", "branch_angle_repair",
    "phyllotaxis_repair", "canopy_thin", "root_extend",
    "vegetation_transplant", "vegetation_tend",
    "vegetation_grove_plant", "vegetation_repair_pass",
)


def op(kiln, payload):
    return kiln.op(payload)["data"]


def _oak(kiln, **extra):
    kiln.reset()
    payload = {"op": "vegetation_declare", "name": "Oak1",
               "species": "oak", "biome": "temperate",
               "season": "summer", "age_years": 20, "seed": 7}
    payload.update(extra)
    op(kiln, payload)
    return op(kiln, {"op": "vegetation_grow", "plant": "Oak1"})


def test_op_surface_is_1124(kiln):
    assert kiln.ping()["ops"] == 1423
    names = kiln.op_names()
    for name in VEGETATION_OPS:
        assert name in names


def test_oak_grows_natural_and_gates(kiln):
    grown = _oak(kiln)
    assert grown["branches"] == 40  # 1 + 3 + 9 + 27
    assert grown["roots"] == 16
    assert grown["height"] > 5
    assert grown["estimated_leaves"] > 0
    angle = op(kiln, {"op": "branch_angle_report", "plant": "Oak1"})
    assert angle["target_angle_deg"] == 45
    assert angle["mean_deviation_deg"] < 6
    assert angle["natural"] is True
    phyllo = op(kiln, {"op": "phyllotaxis_report", "plant": "Oak1"})
    assert phyllo["target_divergence_deg"] == 137.5
    assert phyllo["mean_deviation_deg"] < 1
    canopy = op(kiln, {"op": "canopy_report", "plant": "Oak1"})
    assert canopy["canopy_radius"] > 1
    assert canopy["leaf_cluster_nodes"] > 0
    roots = op(kiln, {"op": "root_structure_report", "plant": "Oak1"})
    assert roots["balanced"] is True
    gate = op(kiln, {"op": "vegetation_gate", "plant": "Oak1"})
    assert gate["pass"] is True, gate["issues"]


def test_planted_bias_caught_and_repaired(kiln):
    _oak(kiln, angle_bias_deg=25, phyllotaxis_bias_deg=40)
    angle = op(kiln, {"op": "branch_angle_report", "plant": "Oak1"})
    assert angle["mean_deviation_deg"] > 15
    assert angle["natural"] is False
    phyllo = op(kiln, {"op": "phyllotaxis_report", "plant": "Oak1"})
    assert phyllo["mean_deviation_deg"] > 20
    audit = op(kiln, {"op": "vegetation_audit", "plant": "Oak1"})
    kinds = [i["issue"] for i in audit["issues"]]
    assert "branch_angle_deviation" in kinds
    assert "phyllotaxis_deviation" in kinds
    fixed = op(kiln, {"op": "branch_angle_repair", "plant": "Oak1"})
    assert fixed["branches_corrected"] > 0
    assert fixed["mean_deviation_after_deg"] < \
        fixed["mean_deviation_before_deg"]
    assert fixed["mean_deviation_after_deg"] < 8
    fixed_p = op(kiln, {"op": "phyllotaxis_repair", "plant": "Oak1"})
    assert fixed_p["branches_rotated"] > 0
    assert fixed_p["mean_deviation_after_deg"] < 1


def test_biome_mismatch_and_transplant(kiln):
    kiln.reset()
    declared = op(kiln, {"op": "vegetation_declare", "name": "Cactus1",
                         "species": "cactus", "biome": "wetland",
                         "moisture": 0.9, "age_years": 15, "seed": 2})
    assert declared["biome_allowed"] is False
    assert "warning" in declared
    op(kiln, {"op": "vegetation_grow", "plant": "Cactus1"})
    fit = op(kiln, {"op": "biome_fit_report", "plant": "Cactus1"})
    assert fit["plausible"] is False
    health = op(kiln, {"op": "plant_health_report", "plant": "Cactus1"})
    assert health["wilt_index"] > 0.5
    audit = op(kiln, {"op": "vegetation_audit", "plant": "Cactus1"})
    kinds = [i["issue"] for i in audit["issues"]]
    assert "biome_mismatch" in kinds
    assert "wilt_risk" in kinds
    moved = op(kiln, {"op": "vegetation_transplant", "plant": "Cactus1",
                      "biome": "desert", "position": [30, 0, 0]})
    assert moved["biome_fit_before"] is False
    assert moved["biome_fit_after"] is True
    tended = op(kiln, {"op": "vegetation_tend", "plant": "Cactus1"})
    assert tended["wilt_after"] == 0
    gate = op(kiln, {"op": "vegetation_gate", "plant": "Cactus1"})
    assert gate["pass"] is True, gate["issues"]


def test_season_strips_deciduous_canopy(kiln):
    _oak(kiln)
    summer = op(kiln, {"op": "seasonal_state_report", "plant": "Oak1"})
    assert summer["leaf_fraction"] == 1.0
    assert summer["leaf_cluster_nodes"] > 0
    winter = op(kiln, {"op": "season_set", "plant": "Oak1",
                       "season": "winter"})
    assert winter["leaf_fraction_after"] == 0.0
    assert winter["leaf_cluster_nodes"] == 0
    assert winter["estimated_leaves"] == 0
    assert winter["season_colour"] == "bare"
    spring = op(kiln, {"op": "season_set", "plant": "Oak1",
                       "season": "spring"})
    assert spring["leaf_fraction_after"] == 0.6
    assert spring["leaf_cluster_nodes"] > 0


def test_grove_spacing_and_refusal(kiln):
    kiln.reset()
    grove = op(kiln, {"op": "vegetation_grove_plant", "prefix": "Pine",
                      "species": "pine", "biome": "boreal",
                      "count": 6, "radius": 25, "min_spacing": 8,
                      "seed": 11})
    assert grove["count"] == 6
    assert grove["min_spacing_actual"] >= 8
    listing = op(kiln, {"op": "vegetation_list"})
    assert listing["count"] == 6
    with pytest.raises(OpFailed):
        kiln.op({"op": "vegetation_grove_plant", "prefix": "Bad",
                 "species": "cactus", "biome": "wetland", "count": 3})
    listing = op(kiln, {"op": "vegetation_list"})
    assert listing["count"] == 6  # refused grove planted nothing


def test_prune_thin_age_and_repair_pass(kiln):
    _oak(kiln, health=0.35, moisture=0.05)
    health = op(kiln, {"op": "plant_health_report", "plant": "Oak1"})
    assert health["dead_terminal_fraction"] > 0
    pruned = op(kiln, {"op": "vegetation_prune", "plant": "Oak1",
                       "mode": "dead"})
    assert pruned["removed_branches"] > 0
    assert pruned["dead_branches_after"] == 0
    thinned = op(kiln, {"op": "canopy_thin", "plant": "Oak1",
                        "factor": 0.5})
    assert thinned["estimated_leaves_after"] < \
        thinned["estimated_leaves_before"]
    aged = op(kiln, {"op": "vegetation_age_advance", "plant": "Oak1",
                     "years": 5})
    assert aged["age_after"] == aged["age_before"] + 5
    assert aged["height_after"] >= aged["height_before"]
    repaired = op(kiln, {"op": "vegetation_repair_pass", "plant": "Oak1"})
    assert repaired["score_after"] >= repaired["score_before"]


def test_unknown_species_and_season_refused(kiln):
    kiln.reset()
    with pytest.raises(OpFailed):
        kiln.op({"op": "vegetation_declare", "name": "X",
                 "species": "sequoia-giant"})
    with pytest.raises(OpFailed):
        kiln.op({"op": "vegetation_declare", "name": "X",
                 "species": "oak", "season": "monsoon"})
    with pytest.raises(OpFailed):
        kiln.op({"op": "vegetation_declare", "name": "X",
                 "species": "oak", "biome": "moon"})
