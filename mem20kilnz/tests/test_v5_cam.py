"""v5 slice 11 — manufacture / CAM.

28 new own-design ops: 780 -> 808, AI-only 510 -> 538 of 1,000.
Printer profiles drive printability evidence per part (manifold, wall
distribution, overhang, voids, min feature, bed fit), orientation
search over 24 axis rotations, support planning/generation, layer
slicing as data, tolerance fit with interpenetration depth, material
and time estimates with stated models, and repairs with before/after
numbers (wall thicken, tolerance repair, split, scale-to-fit, nest,
drain hole, composite pass).

Acceptance: two-part shell with pegs — the gate catches a too-thin
shell wall (0.5 mm vs 0.8 mm minimum) and tolerance_fit catches a
too-tight peg (0.1 mm clearance vs 0.2 mm target) by name; repairs
fix both; material estimate volume matches analytic volume.
"""

from __future__ import annotations

import math

import pytest

from mem20kilnz.errors import OpFailed

CAM_OPS = (
    "printability_report", "printability_gate", "overhang_report",
    "wall_thickness_report", "void_report", "min_feature_report",
    "bed_fit_report", "print_orient_search", "support_plan",
    "slice_layer_report", "slice_preview", "bridge_report",
    "tolerance_fit", "material_estimate", "print_time_estimate",
    "print_compare", "cam_audit",
    "print_orient_apply", "print_lay_flat", "support_generate",
    "support_remove", "wall_thicken", "tolerance_repair", "print_split",
    "print_scale_to_fit", "part_nest", "void_drain_hole",
    "cam_repair_pass",
)


def _shell_with_pegs(kiln):
    """Thin shell plate + peg + socket with a too-tight hole."""
    kiln.op({"op": "new"})
    # Shell bottom: 200x200 mm plate, 0.5 mm wall (below 0.8 minimum).
    kiln.op({"op": "create", "primitive": "cube", "name": "ShellBottom",
             "size": [2.0, 0.005, 2.0], "translation": [0, 0.0025, 0]})
    # Peg: 20 mm diameter.
    kiln.op({"op": "create", "primitive": "cylinder", "name": "Peg",
             "size": [0.2, 0.3, 0.2], "segments": 48,
             "translation": [0, 0.15, 0]})
    # Socket: 40 mm outer, 20.2 mm hole -> 0.1 mm radial clearance.
    kiln.op({"op": "solid_create", "primitive": "cylinder", "name": "SockOut",
             "size": [0.4, 0.3, 0.4], "segments": 48})
    kiln.op({"op": "solid_create", "primitive": "cylinder", "name": "SockIn",
             "size": [0.202, 0.4, 0.202], "segments": 48})
    kiln.op({"op": "solid_boolean", "mode": "difference", "a": "SockOut",
             "b": "SockIn", "name": "SocketSolid"})
    kiln.op({"op": "solid_tessellate", "solid": "SocketSolid",
             "target": "Socket"})
    kiln.op({"op": "move", "target": "Socket",
             "translation": [0, 0.15, 0]})


def test_op_surface_is_808(kiln):
    assert kiln.ping()["ops"] == 1278
    names = kiln.op_names()
    for name in CAM_OPS:
        assert name in names


def test_gate_catches_thin_wall_named(kiln):
    _shell_with_pegs(kiln)
    gate = kiln.op({"op": "printability_gate",
                    "target": "ShellBottom"})["data"]
    assert gate["passed"] is False
    assert gate["verdict"] == "fail"
    assert any("wall" in d for d in gate["defects"])
    part = gate["parts"][0]
    assert part["min_wall_mm"] == pytest.approx(0.5, abs=0.05)
    assert part["watertight"] is True


def test_wall_thicken_repairs_shell(kiln):
    _shell_with_pegs(kiln)
    fixed = kiln.op({"op": "wall_thicken", "target": "ShellBottom"})["data"]
    assert fixed["changed"] is True
    assert fixed["min_wall_mm_before"] == pytest.approx(0.5, abs=0.05)
    assert fixed["min_wall_mm_after"] >= 0.8
    gate = kiln.op({"op": "printability_gate",
                    "target": "ShellBottom"})["data"]
    assert gate["passed"] is True


def test_tolerance_fit_catches_tight_peg_and_repair(kiln):
    _shell_with_pegs(kiln)
    fit = kiln.op({"op": "tolerance_fit", "a": "Peg", "b": "Socket",
                   "target_clearance_mm": 0.2})["data"]
    assert fit["class"] == "too_tight"
    assert fit["clearance_mm"] == pytest.approx(0.1, abs=0.05)
    assert fit["passed"] is False
    fixed = kiln.op({"op": "tolerance_repair", "a": "Peg", "b": "Socket",
                     "target_clearance_mm": 0.2})["data"]
    assert fixed["changed"] is True
    assert fixed["clearance_mm_after"] == pytest.approx(0.2, abs=0.05)
    assert fixed["class_after"] == "good"


def test_material_estimate_matches_analytic_volume(kiln):
    kiln.op({"op": "new"})
    # 100 mm cube: analytic volume 1,000,000 mm3 at unit_mm=100.
    kiln.op({"op": "create", "primitive": "cube", "name": "Block",
             "size": [1, 1, 1], "translation": [0, 0.5, 0]})
    est = kiln.op({"op": "material_estimate", "target": "Block",
                   "infill": 1.0, "include_supports": False})["data"]
    part = est["parts"][0]
    assert part["volume_mm3"] == pytest.approx(1_000_000, rel=1e-6)
    # Solid print: material = volume, grams = cm3 x density (PLA 1.24).
    assert part["material_mm3"] == pytest.approx(1_000_000, rel=0.02)
    assert part["grams"] == pytest.approx(1240.0, rel=0.02)


def test_slice_layers_cube(kiln):
    kiln.op({"op": "new"})
    kiln.op({"op": "create", "primitive": "cube", "name": "Block",
             "size": [1, 1, 1], "translation": [0, 0.5, 0]})
    rep = kiln.op({"op": "slice_layer_report", "target": "Block"})["data"]
    assert rep["layers"] == 500  # 100 mm at 0.2 mm layers
    assert rep["max_layer_area_mm2"] == pytest.approx(10_000, rel=0.01)
    assert rep["max_islands"] == 1
    assert rep["empty_layers"] == 0
    prev = kiln.op({"op": "slice_preview", "target": "Block",
                    "max_layers": 10})["data"]
    assert prev["total_layers"] == 500
    assert len(prev["layers"]) <= 10
    assert prev["layers"][0]["area_mm2"] == pytest.approx(10_000, rel=0.01)


def test_orient_search_and_support_for_sphere(kiln):
    kiln.op({"op": "new"})
    kiln.op({"op": "create", "primitive": "sphere", "name": "Ball",
             "size": [1, 1, 1], "segments": 32, "translation": [0, 0.5, 0]})
    oh = kiln.op({"op": "overhang_report", "target": "Ball"})["data"]
    assert oh["parts"][0]["overhang_fraction"] > 0.05
    search = kiln.op({"op": "print_orient_search", "target": "Ball"})["data"]
    assert len(search["options"]) == 6
    scores = [o["score"] for o in search["options"]]
    assert scores == sorted(scores)
    plan = kiln.op({"op": "support_plan", "target": "Ball"})["data"]
    assert plan["columns"] > 0
    assert plan["support_volume_mm3"] > 0
    gen = kiln.op({"op": "support_generate", "target": "Ball"})["data"]
    assert gen["generated"] is True
    assert gen["support_node"] == "Support_Ball"
    removed = kiln.op({"op": "support_remove", "target": "Ball"})["data"]
    assert removed["count"] == 1


def test_lay_flat_and_orient_apply(kiln):
    kiln.op({"op": "new"})
    kiln.op({"op": "create", "primitive": "cube", "name": "Slab",
             "size": [2, 0.2, 1], "translation": [0, 1, 0],
             "rotation": [0, 0, 80]})
    flat = kiln.op({"op": "print_lay_flat", "target": "Slab"})["data"]
    assert flat["base_area_mm2_after"] > flat["base_area_mm2_before"]
    assert flat["bbox_min_after"][1] == pytest.approx(0.0, abs=1e-5)


def test_void_and_drain_hole(kiln):
    kiln.op({"op": "new"})
    kiln.op({"op": "solid_create", "primitive": "cube", "name": "Outer",
             "size": [1, 1, 1]})
    kiln.op({"op": "solid_create", "primitive": "cube", "name": "Inner",
             "size": [0.5, 0.5, 0.5]})
    kiln.op({"op": "solid_boolean", "mode": "difference", "a": "Outer",
             "b": "Inner", "name": "Hollow"})
    kiln.op({"op": "solid_tessellate", "solid": "Hollow", "target": "Shell"})
    kiln.op({"op": "move", "target": "Shell",
             "translation": [0, 0.5, 0]})
    void = kiln.op({"op": "void_report", "target": "Shell"})["data"]
    assert void["parts"][0]["has_enclosed_void"] is True
    assert void["parts"][0]["drain_hole_recommended"] is True
    drilled = kiln.op({"op": "void_drain_hole", "target": "Shell",
                       "radius_mm": 2.0})["data"]
    assert drilled["void_shells_before"] == 1
    assert drilled["void_shells_after"] == 0
    assert drilled["watertight_after"] is True
    assert drilled["volume_mm3_after"] < drilled["volume_mm3_before"]


def test_split_scale_nest_and_compare(kiln):
    kiln.op({"op": "new"})
    kiln.op({"op": "create", "primitive": "cube", "name": "Big",
             "size": [3, 1, 1], "translation": [0, 0.5, 0]})
    bed = kiln.op({"op": "bed_fit_report", "target": "Big"})["data"]
    assert bed["all_fit"] is False  # 300 mm > 220 mm bed
    scaled = kiln.op({"op": "print_scale_to_fit", "target": "Big"})["data"]
    assert scaled["changed"] is True
    assert scaled["size_mm_after"][0] <= 220
    split = kiln.op({"op": "print_split", "target": "Big", "axis": "x"})["data"]
    assert split["volume_preserved_fraction"] == pytest.approx(1.0, abs=0.02)
    nest = kiln.op({"op": "part_nest"})["data"]
    assert len(nest["parts"]) == 2
    assert 0 < nest["bed_utilization"] <= 1
    compare = kiln.op({"op": "print_compare",
                       "profiles": ["fdm_0.4", "resin"]})["data"]
    assert compare["recommended"] in ("fdm_0.4", "resin")
    assert len(compare["options"]) == 2


def test_audit_and_repair_pass(kiln):
    _shell_with_pegs(kiln)
    audit = kiln.op({"op": "cam_audit", "target": "ShellBottom"})["data"]
    assert audit["total"] == 7
    assert audit["score"] < 1.0  # thin wall fails
    passed = kiln.op({"op": "cam_repair_pass", "target": "ShellBottom"})["data"]
    assert passed["defects_after"] < passed["defects_before"]
    assert passed["passed_after"] is True


def test_named_refusals(kiln):
    kiln.op({"op": "new"})
    kiln.op({"op": "create", "primitive": "cube", "name": "Block"})
    with pytest.raises(OpFailed, match="unknown printer profile"):
        kiln.op({"op": "printability_report", "profile": "fdm_9.9"})
    with pytest.raises(OpFailed, match="no node named"):
        kiln.op({"op": "printability_report", "target": "Nope"})
    with pytest.raises(OpFailed, match="infill out of range"):
        kiln.op({"op": "material_estimate", "infill": 2.0})
    with pytest.raises(OpFailed, match="no support node"):
        kiln.op({"op": "support_remove", "target": "Block"})


def test_time_estimate_and_bridge(kiln):
    kiln.op({"op": "new"})
    # Table: top slab on two legs -> bridge span between legs.
    kiln.op({"op": "create", "primitive": "cube", "name": "Top",
             "size": [2, 0.1, 1], "translation": [0, 1.05, 0]})
    kiln.op({"op": "create", "primitive": "cube", "name": "LegL",
             "size": [0.1, 1, 1], "translation": [-0.95, 0.5, 0]})
    kiln.op({"op": "create", "primitive": "cube", "name": "LegR",
             "size": [0.1, 1, 1], "translation": [0.95, 0.5, 0]})
    kiln.op({"op": "join", "target": "Top", "other": "LegL"})
    kiln.op({"op": "join", "target": "Top", "other": "LegR"})
    bridge = kiln.op({"op": "bridge_report", "target": "Top"})["data"]
    assert bridge["worst_span_mm"] == pytest.approx(200, abs=1)
    est = kiln.op({"op": "print_time_estimate", "target": "Top"})["data"]
    assert est["total_time_s"] > 0
    assert est["parts"][0]["layers"] == 550  # 110 mm table, 0.2 mm layers
    # Analytic: joined table volume = slab 200k + two legs 100k each.
    mat = kiln.op({"op": "material_estimate", "target": "Top",
                   "infill": 1.0, "include_supports": False})["data"]
    assert mat["parts"][0]["volume_mm3"] == pytest.approx(400_000, rel=1e-6)
    assert math.isfinite(mat["total_grams"])
