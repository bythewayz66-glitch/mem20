"""v8 slice 7 — curves/text/metaballs round 2.

Second pass over the re-audit's 14 remaining strong+possible
candidates in this domain, inspected against the v7 slice 8 surface
(16 ops) and v8 slice 4 loft/tube. Struck (TODO.md): particle
conversion (groom owns strands), add_bezier/pen (gestures),
spline_type_set (NURBS continuity measured), lattice make_regular
(no lattice; parameterization/resample own uniformity), delete
(selection CRUD), sculptmode_toggle (modal UI), radius_set (no
per-point radius storage; tube audit/sweep own radius safety).
make_segment/tilt_clear deepen as curve_close_solve (own measured
gap/seam) and curve_frame_report (holonomy, no stored tilt).
14 new own-design ops: 1497 -> 1511, AI-only 1227 -> 1241.

Acceptance: planted defects measured — a planar circle has zero
torsion and planarity 1 while a helix twists; parallel curves sit
exactly 3 apart (Hausdorff too); a lone over-wide word is named
overflow; a negative ball carves measured volume; a constant cloud
transmits exp(-1) on the centre ray; split lengths sum to the
source; simplify stays inside its tolerance; close refuses a wide
gap; depth solve hits the declared volume; centroid solve lands
the set on target; round-2 audit names a near-touching pair and an
unclosed gap, repair closes the gap.
"""

from __future__ import annotations

import math

import pytest

from mem20kilnz.errors import OpFailed

OPS = ("curve_torsion_report", "curve_proximity_report",
       "curve_frame_report", "text_wrap_report",
       "metaball_surface_report", "metaball_carve_report",
       "cloud_transmittance_report", "curve_round2_audit",
       "text_depth_solve", "curve_split_solve",
       "curve_simplify_solve", "curve_close_solve",
       "metaball_centroid_solve", "curve_round2_repair_pass")


def op(kiln, payload):
    return kiln.op(payload)["data"]


def test_op_surface(kiln):
    assert kiln.ping()["ops"] == 1596
    names = kiln.op_names()
    for n in OPS:
        assert n in names


def test_torsion_circle_planar_helix_twists(kiln):
    kiln.reset()
    kiln.op({"op": "nurbs_circle", "name": "Ring", "radius": 2.0,
             "center": [0, 0, 0], "axis": "z"})
    ring = op(kiln, {"op": "curve_torsion_report", "curve": "Ring"})
    assert abs(ring["mean_torsion"]) < 0.01
    assert ring["planarity"] > 0.99
    # Planted non-planar helix (degree-1 through helix points):
    # torsion c/(r^2+c^2) with r=1, c=0.3 is ~0.275, sign constant.
    pts = [[math.cos(t), math.sin(t), 0.3 * t]
           for t in [i * 0.2 for i in range(64)]]
    kiln.op({"op": "nurbs_curve", "name": "Helix", "degree": 1,
             "points": pts})
    helix = op(kiln, {"op": "curve_torsion_report", "curve": "Helix"})
    assert helix["mean_torsion"] == pytest.approx(0.275, rel=0.25)
    assert helix["torsion_sign_changes"] == 0
    assert helix["planarity"] < ring["planarity"]
    frame = op(kiln, {"op": "curve_frame_report", "curve": "Ring"})
    assert abs(frame["holonomy_deg"]) < 5.0
    assert frame["frenet_flips"] == 0


def test_proximity_parallel_and_crossing(kiln):
    kiln.reset()
    kiln.op({"op": "nurbs_curve", "name": "A", "degree": 1,
             "points": [[0, 0, 0], [4, 0, 0]]})
    kiln.op({"op": "nurbs_curve", "name": "B", "degree": 1,
             "points": [[0, 3, 0], [4, 3, 0]]})
    prox = op(kiln, {"op": "curve_proximity_report", "curve": "A",
                     "other": "B"})
    assert prox["min_distance"] == pytest.approx(3.0, abs=1e-6)
    assert prox["hausdorff_distance"] == pytest.approx(3.0, abs=1e-6)
    assert prox["touching"] is False
    kiln.op({"op": "nurbs_curve", "name": "C", "degree": 1,
             "points": [[2, -1, 0], [2, 1, 0]]})
    cross = op(kiln, {"op": "curve_proximity_report", "curve": "A",
                      "other": "C", "tolerance": 0.001})
    assert cross["min_distance"] == pytest.approx(0.0, abs=1e-6)
    assert cross["touching"] is True
    with pytest.raises(OpFailed, match="must differ"):
        kiln.op({"op": "curve_proximity_report", "curve": "A",
                 "other": "A"})


def test_text_wrap_and_depth_solve(kiln):
    kiln.reset()
    layout = op(kiln, {"op": "text_layout_report", "text": "Kilnz curves",
                       "size": 1.0, "depth": 0.2})
    wrap = op(kiln, {"op": "text_wrap_report", "text": "Kilnz curves",
                     "size": 1.0, "box_width": layout["width"] * 0.6})
    assert wrap["line_count"] == 2
    assert wrap["max_line_width"] <= layout["width"] * 0.6
    assert wrap["overflow_lines"] == 0
    assert wrap["total_height"] > 0
    # Planted defect: one word wider than the box is named, not split.
    narrow = op(kiln, {"op": "text_wrap_report", "text": "Kilnz",
                       "size": 1.0, "box_width": 0.1})
    assert narrow["line_count"] == 1
    assert narrow["overflow_lines"] == 1
    assert narrow["lines"][0]["overflow"] is True
    solved = op(kiln, {"op": "text_depth_solve", "text": "Kilnz",
                       "size": 1.0, "target_volume": 2.0})
    assert solved["volume_achieved"] == pytest.approx(2.0, rel=0.01)
    assert solved["depth_solved"] > 0
    with pytest.raises(OpFailed, match="box_width"):
        kiln.op({"op": "text_wrap_report", "text": "Hi"})
    with pytest.raises(OpFailed, match="target_volume"):
        kiln.op({"op": "text_depth_solve", "text": "Hi"})


def test_metaball_surface_carve_centroid(kiln):
    kiln.reset()
    kiln.op({"op": "metaball_create", "name": "Ball", "threshold": 0.5,
             "balls": [{"center": [1, 2, 3], "radius": 2.0}]})
    surf = op(kiln, {"op": "metaball_surface_report", "set": "Ball"})
    # Analytic iso-radius 2*sqrt(1-sqrt(0.5)) ~ 1.082; area 4*pi*r^2.
    r_iso = 2.0 * math.sqrt(1.0 - math.sqrt(0.5))
    assert surf["volume"] == pytest.approx(4 / 3 * math.pi * r_iso**3,
                                           rel=0.1)
    assert surf["surface_area"] == pytest.approx(4 * math.pi * r_iso**2,
                                                 rel=0.25)
    assert surf["surface_area_staircase"] > surf["surface_area"]
    assert 0.7 < surf["sphericity"] <= 1.05
    assert surf["components"] == 1
    # Planted carve: a negative ball bites measured volume out.
    kiln.op({"op": "metaball_create", "name": "Bitten", "threshold": 0.5,
             "balls": [{"center": [0, 0, 0], "radius": 2.0,
                        "strength": 1.0},
                       {"center": [0.8, 0, 0], "radius": 1.5,
                        "strength": -1.0}]})
    carve = op(kiln, {"op": "metaball_carve_report", "set": "Bitten"})
    assert carve["negative_balls"] == 1
    assert carve["carved_volume"] > 0
    assert 0 < carve["carve_fraction"] < 1
    clean = op(kiln, {"op": "metaball_carve_report", "set": "Ball"})
    assert clean["carved_volume"] == pytest.approx(0.0, abs=1e-9)
    moved = op(kiln, {"op": "metaball_centroid_solve", "set": "Ball",
                      "centroid": [0, 0, 0]})
    assert moved["centroid_error"] < 0.1
    assert moved["displacement_length"] == pytest.approx(
        math.sqrt(14.0), rel=0.05)
    assert moved["volume_after"] == pytest.approx(moved["volume_before"],
                                                  rel=0.1)


def test_cloud_transmittance_constant(kiln):
    kiln.reset()
    kiln.op({"op": "cloud_create", "name": "Box", "center": [0, 0, 0],
             "size": [2, 2, 2], "density": 0.5, "noise": 0,
             "falloff": 0})
    trans = op(kiln, {"op": "cloud_transmittance_report", "cloud": "Box"})
    # Constant extinction 0.5 over path 2: tau = 1, T = e^-1.
    assert trans["centre_optical_depth"] == pytest.approx(1.0, rel=0.02)
    assert trans["centre_transmittance"] == pytest.approx(math.exp(-1),
                                                          rel=0.02)
    assert trans["opaque_ray_fraction"] == 0.0
    with pytest.raises(OpFailed, match="axis"):
        kiln.op({"op": "cloud_transmittance_report", "cloud": "Box",
                 "axis": "w"})


def test_split_simplify_close(kiln):
    kiln.reset()
    kiln.op({"op": "nurbs_circle", "name": "Ring", "radius": 1.0,
             "center": [0, 0, 0], "axis": "z"})
    simp = op(kiln, {"op": "curve_simplify_solve", "curve": "Ring",
                     "tolerance": 0.01, "name_out": "RingSimple"})
    assert simp["within_tolerance"] is True
    assert simp["max_deviation"] <= 0.01
    assert 8 < simp["points_kept"] < 200
    kiln.op({"op": "nurbs_curve", "name": "Line", "degree": 1,
             "points": [[0, 0, 0], [1, 0, 0], [2, 0, 0], [4, 0, 0]]})
    split = op(kiln, {"op": "curve_split_solve", "curve": "Line",
                      "fraction": 0.25})
    assert split["length_a"] == pytest.approx(1.0, rel=0.01)
    assert split["length_b"] == pytest.approx(3.0, rel=0.01)
    assert abs(split["length_sum_error"]) < 0.01
    assert split["split_point"][0] == pytest.approx(1.0, abs=0.01)
    # Planted defect: closing across a wide gap is refused by name.
    with pytest.raises(OpFailed, match="refusing to close"):
        kiln.op({"op": "curve_close_solve", "curve": "Line",
                 "tolerance": 0.5})
    # Almost-closed arc: gap 0.1 closes, seam measured.
    pts = [[math.cos(t), math.sin(t), 0]
           for t in [i * (2 * math.pi - 0.1) / 40 for i in range(41)]]
    kiln.op({"op": "nurbs_curve", "name": "Arc", "degree": 1,
             "points": pts})
    closed = op(kiln, {"op": "curve_close_solve", "curve": "Arc",
                       "tolerance": 0.5, "name_out": "ArcClosed"})
    assert closed["gap"] == pytest.approx(0.1, rel=0.1)
    assert closed["closed_length"] > closed["source_length"]
    cont = op(kiln, {"op": "curve_continuity_report",
                     "curve": "ArcClosed"})
    assert cont["closed"] is True
    with pytest.raises(OpFailed, match="already closed"):
        kiln.op({"op": "curve_close_solve", "curve": "ArcClosed"})
    with pytest.raises(OpFailed, match="fraction"):
        kiln.op({"op": "curve_split_solve", "curve": "Line",
                 "fraction": 1.5})


def test_round2_audit_repair_and_refusals(kiln):
    kiln.reset()
    # Planted defects: two curves touching, one unclosed small gap.
    kiln.op({"op": "nurbs_curve", "name": "A", "degree": 1,
             "points": [[0, 0, 0], [4, 0, 0]]})
    kiln.op({"op": "nurbs_curve", "name": "B", "degree": 1,
             "points": [[2, -1, 0], [2, 1, 0]]})
    pts = [[10 + math.cos(t), math.sin(t), 0]
           for t in [i * (2 * math.pi - 0.1) / 40 for i in range(41)]]
    kiln.op({"op": "nurbs_curve", "name": "Arc", "degree": 1,
             "points": pts})
    audit = op(kiln, {"op": "curve_round2_audit"})
    kinds = {i["kind"] for i in audit["issues"]}
    assert "curve_pair_near_touch" in kinds
    assert "unclosed_small_gap" in kinds
    assert audit["healthy"] is False
    repair = op(kiln, {"op": "curve_round2_repair_pass"})
    assert any(a["action"] == "curve_closed_in_place"
               for a in repair["actions"])
    assert repair["issues_after"] < repair["issues_before"]
    # The touching pair is named, not merged: it remains.
    assert any(i["kind"] == "curve_pair_near_touch"
               for i in repair["remaining_issues"])
    with pytest.raises(OpFailed, match="no curve"):
        kiln.op({"op": "curve_torsion_report", "curve": "Nope"})
    with pytest.raises(OpFailed, match="no set"):
        kiln.op({"op": "metaball_surface_report", "set": "Nope"})
    with pytest.raises(OpFailed, match="no cloud"):
        kiln.op({"op": "cloud_transmittance_report", "cloud": "Nope"})
    with pytest.raises(OpFailed, match="tolerance"):
        kiln.op({"op": "curve_simplify_solve", "curve": "A"})
