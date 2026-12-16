"""v7 slice 8 — curves/text/metaballs domain.

Fourth audit-domain slice: the Blender gap audit's curves/text/
metaballs/volumes/clouds domain (18 of the top-200) filled with
native instruments, not Blender's tools. Drawing gestures,
selection/modal verbs and CRUD struck as rebranding or already
covered; what survived is curvature/cusp, knot continuity,
self-intersection and parameterization measurement, tube-radius
safety against measured curvature, arc-length resampling and
fairing with measured deviation, gap-measured endpoint joins that
refuse bad joins, text layout/fit probes, metaball topology/blend/
threshold-solving, cloud integrated mass, and composed audit/repair.
16 new own-design ops: 1329 -> 1345, AI-only 1059 -> 1075.

Acceptance: a rational circle measures curvature 1/r; a planted
kink curve reports cusps and fairs down; a figure-eight crosses
itself; tube audit flags radius beyond curvature radius; join
refuses a wide gap and accepts a narrow one; metaball pair bridges
or separates by saddle field; threshold solve hits a declared
volume; constant cloud integrates to density*volume; refusals by
name.
"""

from __future__ import annotations

import math

import pytest

from mem20kilnz.errors import OpFailed


def op(kiln, payload):
    return kiln.op(payload)["data"]


def _circle(kiln, name="Ring", radius=2.0):
    kiln.op({"op": "nurbs_circle", "name": name, "radius": radius,
             "center": [0, 0, 0], "axis": "z"})


def test_op_surface(kiln):
    assert kiln.ping()["ops"] == 1408
    names = kiln.op_names()
    for n in ("curve_curvature_report", "curve_continuity_report",
              "curve_self_intersection_report",
              "curve_parameterization_report", "curve_tube_audit",
              "curve_resample", "curve_fair", "curve_endpoint_join",
              "text_layout_report", "text_fit_report",
              "metaball_topology_report", "metaball_blend_report",
              "metaball_threshold_solve", "cloud_mass_report",
              "curve_domain_audit", "curve_domain_repair_pass"):
        assert n in names


def test_circle_curvature_continuity_parameterization(kiln):
    kiln.reset()
    _circle(kiln)
    curv = op(kiln, {"op": "curve_curvature_report", "curve": "Ring"})
    assert curv["max_curvature"] == pytest.approx(0.5, rel=0.02)
    assert curv["min_radius_of_curvature"] == pytest.approx(2.0, rel=0.02)
    assert curv["cusps"] == 0
    assert curv["length"] == pytest.approx(4 * math.pi, rel=1e-4)
    cont = op(kiln, {"op": "curve_continuity_report", "curve": "Ring"})
    assert cont["closed"] is True
    assert cont["max_tangent_jump_deg"] < 1.0
    assert cont["seam_tangent_jump_deg"] < 1.0
    param = op(kiln, {"op": "curve_parameterization_report", "curve": "Ring"})
    assert 1.0 < param["step_uniformity_ratio"] < 1.25  # rational weights
    assert param["polygon_overstatement"] > 1.0


def test_kink_cusp_fair_and_tube_audit(kiln):
    kiln.reset()
    # Planted defect: a sharp V in a degree-1 curve.
    kiln.op({"op": "nurbs_curve", "name": "Kink", "degree": 1,
             "points": [[-2, 0, 0], [-1, 0, 0], [0, 0.05, 0],
                        [0.05, 1, 0], [0.1, 2, 0]]})
    curv = op(kiln, {"op": "curve_curvature_report", "curve": "Kink"})
    assert curv["max_turn_deg"] > 30
    tube = op(kiln, {"op": "curve_tube_audit", "curve": "Kink",
                     "radius": 0.5})
    assert tube["self_intersection_risk"] is True
    assert tube["min_radius_of_curvature"] < 0.5
    fair = op(kiln, {"op": "curve_fair", "curve": "Kink",
                     "iterations": 30, "strength": 0.5})
    assert fair["max_curvature_after"] < fair["max_curvature_before"]
    assert fair["max_deviation"] > 0


def test_self_intersection_and_resample(kiln):
    kiln.reset()
    # Figure-eight-ish degree-1 loop crossing at the origin.
    kiln.op({"op": "nurbs_curve", "name": "Eight", "degree": 1,
             "points": [[-1, -1, 0], [1, 1, 0], [1, -1, 0],
                        [-1, 1, 0], [-1, -1, 0]]})
    hit = op(kiln, {"op": "curve_self_intersection_report",
                    "curve": "Eight", "tolerance": 0.01})
    assert hit["self_intersecting"] is True
    assert hit["crossings"] >= 1
    _circle(kiln, "Ring", 1.0)
    clean = op(kiln, {"op": "curve_self_intersection_report",
                      "curve": "Ring", "tolerance": 0.001})
    assert clean["crossings"] == 0
    assert clean["min_nonadjacent_distance"] > 0.01
    res = op(kiln, {"op": "curve_resample", "curve": "Ring",
                    "points": 128, "name_out": "RingFlat"})
    assert res["source_length"] == pytest.approx(2 * math.pi, rel=1e-4)
    assert res["resampled_length"] == pytest.approx(2 * math.pi, rel=0.01)
    assert 0 < res["max_deviation"] < 0.01


def test_endpoint_join_refuses_and_accepts(kiln):
    kiln.reset()
    kiln.op({"op": "nurbs_curve", "name": "A", "degree": 1,
             "points": [[0, 0, 0], [1, 0, 0]]})
    kiln.op({"op": "nurbs_curve", "name": "Far", "degree": 1,
             "points": [[3, 0, 0], [4, 0, 0]]})
    with pytest.raises(OpFailed, match="refusing a bad join"):
        kiln.op({"op": "curve_endpoint_join", "curve": "A",
                 "other": "Far", "tolerance": 0.1})
    kiln.op({"op": "nurbs_curve", "name": "Near", "degree": 1,
             "points": [[1.05, 0.02, 0], [2, 0, 0]]})
    joined = op(kiln, {"op": "curve_endpoint_join", "curve": "A",
                       "other": "Near", "tolerance": 0.1,
                       "name_out": "Joined"})
    assert joined["gap"] == pytest.approx(math.hypot(0.05, 0.02), rel=0.05)
    assert joined["tangent_angle_deg"] < 30
    assert joined["length"] > 1.9


def test_text_layout_and_fit(kiln):
    kiln.reset()
    layout = op(kiln, {"op": "text_layout_report", "text": "Kilnz",
                       "size": 1.0, "depth": 0.2})
    assert layout["glyphs"] == 5
    assert layout["missing_glyphs"] == 0
    assert layout["advance"] > 0
    assert layout["watertight"] is True
    fit = op(kiln, {"op": "text_fit_report", "text": "Kilnz",
                    "size": 1.0, "box_width": layout["width"] / 2})
    assert fit["fits_at_declared_size"] is False
    assert fit["fit_scale"] == pytest.approx(0.5, rel=0.01)
    assert fit["overflow_width"] == pytest.approx(layout["width"] / 2,
                                                  rel=0.01)


def test_metaball_topology_blend_threshold(kiln):
    kiln.reset()
    kiln.op({"op": "metaball_create", "name": "Pair", "threshold": 0.5,
             "balls": [{"center": [-0.4, 0, 0], "radius": 1.0},
                       {"center": [0.4, 0, 0], "radius": 1.0}]})
    topo = op(kiln, {"op": "metaball_topology_report", "set": "Pair"})
    assert topo["components"] == 1
    assert topo["volume"] > 0
    blend = op(kiln, {"op": "metaball_blend_report", "set": "Pair"})
    assert blend["bridging_pairs"] == 1
    kiln.op({"op": "metaball_create", "name": "Apart", "threshold": 0.5,
             "balls": [{"center": [-2, 0, 0], "radius": 1.0},
                       {"center": [2, 0, 0], "radius": 1.0}]})
    topo2 = op(kiln, {"op": "metaball_topology_report", "set": "Apart"})
    assert topo2["components"] == 2
    blend2 = op(kiln, {"op": "metaball_blend_report", "set": "Apart"})
    assert blend2["separate_pairs"] == 1
    solved = op(kiln, {"op": "metaball_threshold_solve", "set": "Pair",
                       "target_volume": topo["volume"] / 2})
    assert solved["volume_achieved"] == pytest.approx(
        topo["volume"] / 2, rel=0.15)
    assert solved["threshold_solved"] > solved["threshold_before"]


def test_cloud_mass_constant(kiln):
    kiln.reset()
    kiln.op({"op": "cloud_create", "name": "Box", "center": [0, 0, 0],
             "size": [2, 2, 2], "density": 0.5, "noise": 0,
             "falloff": 0})
    mass = op(kiln, {"op": "cloud_mass_report", "cloud": "Box"})
    # Constant extinction 0.5 over volume 8 integrates to 4.
    assert mass["integrated_extinction"] == pytest.approx(4.0, rel=0.02)
    assert mass["centroid_offset"] < 0.05
    assert mass["coverage_above_half_density"] == pytest.approx(1.0)


def test_domain_audit_repair_and_refusals(kiln):
    kiln.reset()
    kiln.op({"op": "metaball_create", "name": "Weak", "threshold": 2.0,
             "balls": [{"center": [0, 0, 0], "radius": 1.0}]})
    audit = op(kiln, {"op": "curve_domain_audit"})
    assert audit["healthy"] is False
    assert any(i["kind"] == "empty_metaball_surface"
               for i in audit["issues"])
    repair = op(kiln, {"op": "curve_domain_repair_pass"})
    assert repair["issues_after"] < repair["issues_before"]
    with pytest.raises(OpFailed, match="no curve"):
        kiln.op({"op": "curve_curvature_report", "curve": "Nope"})
    with pytest.raises(OpFailed, match="no set"):
        kiln.op({"op": "metaball_topology_report", "set": "Nope"})
    with pytest.raises(OpFailed, match="target_volume"):
        kiln.op({"op": "metaball_threshold_solve", "set": "Weak"})
    with pytest.raises(OpFailed, match="box_width"):
        kiln.op({"op": "text_fit_report", "text": "Hi"})
