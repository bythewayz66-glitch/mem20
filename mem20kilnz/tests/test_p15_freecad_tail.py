"""Tests for v4.0 P15 — FreeCAD tail: 2D drafting, CAM toolpaths,
robot kinematics, BIM elements, deviation inspection, measure queries.

Expected values are analytic, not recorded from a previous run:

- Draft lengths/areas are Euclidean geometry (3-4-5 line, rectangle
  perimeter, 2*pi*r, shoelace area of a 3-4-5 triangle).
- CAM: scene units are metres, G-code millimetres. A tool-centre
  path inside a profile is inset by the tool radius, so a pocket in
  a 0.2x0.1 m rectangle with a 0.01 m tool keeps every cutting point
  within |x| <= 0.095, |y| <= 0.045; a circular profile of radius
  0.05 puts every point at radius 0.045. Passes = ceil(depth/stepdown).
- Robot FK is rotate-then-translate per joint, so a 2-link planar
  arm (axis z, links 1 and 1) reaches (2,0,0) at [0,0], (0,2,0) at
  [90,0] and (1,1,0) at [90,-90]. IK must recover a reachable target
  to tolerance and report an unreachable one honestly (target at
  distance 3 from a reach-2 arm leaves error 1).
- BIM volumes are box arithmetic minus opening boxes; the generated
  mesh volume must match the analytic volume.
- Deviation: the primitive cube has 8 vertices and `size` is the
  full extent (size [2,2,2] is volume 8, test_solid.py). A size-2
  cube translated +0.01 in x against the same cube at the origin:
  the four x=+1.01 vertices are 0.01 from the reference face, the
  four x=-0.99 vertices lie on the reference's y/z faces (distance
  0). So max 0.01, mean 0.005, rms 0.01/sqrt(2), half the samples
  within 0.005. (Duplicated per-face vertices would keep the same
  proportions, so the statistics are robust to vertex sharing.)
"""

import math

import pytest

from mem20kilnz.errors import OpFailed

OPS = ("draft_create", "draft_add", "draft_report", "draft_export",
       "cam_toolpath", "robot_create", "robot_fk", "robot_ik",
       "bim_element", "bim_report", "inspect_deviation",
       "measure_query")


def _draft(kiln, name="D", **kw):
    kiln.op({"op": "new"})
    return kiln.op({"op": "draft_create", "name": name, **kw})["data"]


def _add(kiln, draft, kind, **kw):
    return kiln.op({"op": "draft_add", "draft": draft,
                    "kind": kind, **kw})["data"]


def _arm(kiln, name="Arm", joints=None, base=None):
    kiln.op({"op": "new"})
    if joints is None:
        joints = [{"axis": "z", "length": 1.0},
                  {"axis": "z", "length": 1.0}]
    req = {"op": "robot_create", "name": name, "joints": joints}
    if base is not None:
        req["base"] = base
    return kiln.op(req)["data"]


def _fk(kiln, angles, robot="Arm"):
    return kiln.op({"op": "robot_fk", "robot": robot,
                    "angles_deg": angles})["data"]


def _approx3(point, expected, abs=1e-9):
    assert list(point) == pytest.approx(list(expected), abs=abs)


# -- op surface ------------------------------------------------------

def test_p15_op_surface_is_808(kiln):
    assert kiln.ping()["ops"] == 1457
    names = kiln.op_names()
    for name in OPS:
        assert name in names, name


# -- drafting ---------------------------------------------------------

def test_draft_create_defaults_and_duplicate_refused(kiln):
    d = _draft(kiln, "Plan")
    assert d["name"] == "Plan"
    assert d["plane"] == "xy"
    assert d["entities"] == 0
    with pytest.raises(OpFailed):
        kiln.op({"op": "draft_create", "name": "Plan"})
    d2 = kiln.op({"op": "draft_create", "name": "Side",
                  "plane": "xz", "origin": [1, 2, 3]})["data"]
    assert d2["plane"] == "xz"
    with pytest.raises(OpFailed):
        kiln.op({"op": "draft_create", "name": "Bad", "plane": "ab"})


def test_draft_line_rectangle_circle_arc_lengths(kiln):
    _draft(kiln)
    line = _add(kiln, "D", "line", points=[[0, 0], [3, 4]])
    assert line["index"] == 0 and line["kind"] == "line"
    assert line["length"] == pytest.approx(5.0)  # 3-4-5
    rect = _add(kiln, "D", "rectangle", corner=[0, 0], size=[2, 3])
    assert rect["index"] == 1
    assert rect["length"] == pytest.approx(10.0)  # perimeter 2*(2+3)
    assert rect["area"] == pytest.approx(6.0)
    circ = _add(kiln, "D", "circle", center=[5, 5], radius=2)
    assert circ["length"] == pytest.approx(4 * math.pi)
    assert circ["area"] == pytest.approx(4 * math.pi)
    arc = _add(kiln, "D", "arc", center=[0, 0], radius=2, a0=0, a1=90)
    assert arc["length"] == pytest.approx(math.pi)  # r * pi/2
    # Sweep direction does not change arc length.
    arc2 = _add(kiln, "D", "arc", center=[0, 0], radius=2, a0=90, a1=0)
    assert arc2["length"] == pytest.approx(math.pi)


def test_draft_polyline_open_and_closed(kiln):
    _draft(kiln)
    pts = [[0, 0], [4, 0], [0, 3]]
    open_pl = _add(kiln, "D", "polyline", points=pts, closed=False)
    assert open_pl["length"] == pytest.approx(4 + 5)  # no closing edge
    closed = _add(kiln, "D", "polyline", points=pts, closed=True)
    assert closed["length"] == pytest.approx(12.0)  # 4 + 5 + 3
    assert closed["area"] == pytest.approx(6.0)  # shoelace: 4*3/2


def test_draft_dimension_and_annotation(kiln):
    _draft(kiln)
    dim = _add(kiln, "D", "dimension", **{"from": [1, 1], "to": [4, 5]})
    assert dim["value"] == pytest.approx(5.0)
    note = _add(kiln, "D", "annotation", at=[2, 2], text="hello")
    assert note["kind"] == "annotation"
    assert note["index"] == dim["index"] + 1


def test_draft_invalid_entities_refused(kiln):
    _draft(kiln)
    with pytest.raises(OpFailed):  # zero-length line
        _add(kiln, "D", "line", points=[[1, 1], [1, 1]])
    with pytest.raises(OpFailed):  # non-positive radius
        _add(kiln, "D", "circle", center=[0, 0], radius=0)
    with pytest.raises(OpFailed):
        _add(kiln, "D", "arc", center=[0, 0], radius=-1, a0=0, a1=90)
    with pytest.raises(OpFailed):  # unknown draft
        _add(kiln, "Nope", "line", points=[[0, 0], [1, 0]])
    with pytest.raises(OpFailed):  # unknown kind
        _add(kiln, "D", "spline", points=[[0, 0], [1, 0]])
    with pytest.raises(OpFailed):  # unknown draft in report
        kiln.op({"op": "draft_report", "draft": "Nope"})


def test_draft_report_totals_bounds_and_exclusions(kiln):
    _draft(kiln, "Plan")
    _add(kiln, "Plan", "line", points=[[0, 0], [3, 4]])          # 5
    _add(kiln, "Plan", "rectangle", corner=[0, 0], size=[2, 1])  # 6, area 2
    _add(kiln, "Plan", "circle", center=[5, 5], radius=1)        # 2pi, area pi
    _add(kiln, "Plan", "dimension", **{"from": [0, 0], "to": [0, 3]})
    _add(kiln, "Plan", "annotation", at=[1, 1], text="note")
    r = kiln.op({"op": "draft_report", "draft": "Plan"})["data"]
    assert r["name"] == "Plan" and r["plane"] == "xy"
    assert r["entity_count"] == 5
    assert len(r["entities"]) == 5
    # Dimension/annotation contribute no geometry length or area.
    assert r["total_length"] == pytest.approx(11 + 2 * math.pi)
    assert r["closed_area"] == pytest.approx(2 + math.pi)
    # Circle reaches (6,6); everything else is inside [0,0]..[3,4].
    assert r["bounds"]["min"] == pytest.approx([0, 0], abs=1e-9)
    assert r["bounds"]["max"] == pytest.approx([6, 6], abs=1e-9)


def test_draft_export_svg_and_dxf(kiln, tmp_path):
    _draft(kiln, "Plan")
    _add(kiln, "Plan", "line", points=[[0, 0], [3, 4]])
    _add(kiln, "Plan", "circle", center=[5, 5], radius=1)
    _add(kiln, "Plan", "annotation", at=[1, 1], text="north wall")
    svg = tmp_path / "plan.svg"
    r = kiln.op({"op": "draft_export", "draft": "Plan",
                 "path": str(svg), "format": "svg"})["data"]
    assert r["format"] == "svg" and r["entities"] == 3
    text = svg.read_text()
    assert r["bytes"] == len(text.encode())
    assert "<svg" in text and "north wall" in text
    assert "<line" in text or "<path" in text
    assert "<circle" in text
    dxf = tmp_path / "plan.dxf"
    r = kiln.op({"op": "draft_export", "draft": "Plan",
                 "path": str(dxf), "format": "dxf"})["data"]
    assert r["format"] == "dxf" and r["entities"] == 3
    text = dxf.read_text()
    assert r["bytes"] == len(text.encode())
    assert "SECTION" in text and "ENTITIES" in text
    assert "LINE" in text and "CIRCLE" in text


# -- CAM ---------------------------------------------------------------

def _cam(kiln, **kw):
    req = {"op": "cam_toolpath", "tool_diameter": 0.01, "depth": 0.03,
           "stepdown": 0.01, "feed": 600, "plunge_feed": 200,
           "spindle": 12000, "safe_z": 0.01}
    req.update(kw)
    return kiln.op(req)["data"]


def test_cam_rectangle_pocket_inset_passes_and_gcode(kiln):
    kiln.op({"op": "new"})
    r = _cam(kiln, mode="pocket", shape="rectangle", center=[0, 0],
             size=[0.2, 0.1], stepover=0.5)
    assert r["mode"] == "pocket" and r["units"] == "mm"
    assert r["passes"] == 3  # ceil(0.03 / 0.01)
    assert r["feed"] == 600 and r["spindle"] == 12000
    assert r["tool_diameter"] == pytest.approx(0.01)
    assert r["depth"] == pytest.approx(0.03)
    pts = r["points"]
    assert pts
    # Tool centre inset by tool radius 0.005 from the 0.2x0.1 boundary.
    assert all(abs(p[0]) <= 0.1 - 0.005 + 1e-9 for p in pts)
    assert all(abs(p[1]) <= 0.05 - 0.005 + 1e-9 for p in pts)
    assert min(p[2] for p in pts) == pytest.approx(-0.03, abs=1e-9)
    assert r["cut_length"] > 0
    assert math.isfinite(r["estimated_minutes"])
    assert r["estimated_minutes"] > 0
    # Cutting at feed (mm/min) over cut_length (m) is a lower bound
    # up to plunge/retract accounting.
    assert r["estimated_minutes"] >= 0.9 * r["cut_length"] * 1000 / 600
    g = r["gcode"]
    for token in ("G21", "G90", "M3", "S12000", "G1", "F600", "M5", "M30"):
        assert token in g, token


def test_cam_passes_round_up(kiln):
    kiln.op({"op": "new"})
    r = _cam(kiln, mode="profile", shape="rectangle", center=[0, 0],
             size=[0.2, 0.1], depth=0.025, stepdown=0.01)
    assert r["passes"] == 3  # ceil(2.5)
    assert min(p[2] for p in r["points"]) == pytest.approx(-0.025, abs=1e-9)


def test_cam_circle_profile_inside_radius(kiln):
    kiln.op({"op": "new"})
    r = _cam(kiln, mode="profile", shape="circle", center=[0, 0],
             radius=0.05, inside=True)
    assert r["points"]
    for x, y, _z in r["points"]:
        # 0.05 profile radius minus 0.005 tool radius.
        assert math.hypot(x, y) == pytest.approx(0.045, abs=1e-6)


def test_cam_rectangle_profile_outside(kiln):
    kiln.op({"op": "new"})
    r = _cam(kiln, mode="profile", shape="rectangle", center=[0, 0],
             size=[0.2, 0.1], inside=False)
    pts = r["points"]
    # Offset outward by the tool radius, never further.
    assert all(abs(p[0]) <= 0.105 + 1e-9 for p in pts)
    assert all(abs(p[1]) <= 0.055 + 1e-9 for p in pts)
    assert max(abs(p[0]) for p in pts) > 0.1


def test_cam_drill_points_and_depth(kiln):
    kiln.op({"op": "new"})
    holes = [[0.01, 0.02], [-0.03, 0.04], [0.05, -0.02]]
    r = _cam(kiln, mode="drill", shape="circle", points=holes,
             depth=0.02, stepdown=0.01)
    assert r["passes"] == 2
    xy = {(round(p[0], 9), round(p[1], 9)) for p in r["points"]}
    assert xy == {(x, y) for x, y in holes}
    assert min(p[2] for p in r["points"]) == pytest.approx(-0.02, abs=1e-9)


def test_cam_tool_larger_than_pocket_refused(kiln):
    kiln.op({"op": "new"})
    with pytest.raises(OpFailed):
        _cam(kiln, mode="pocket", shape="rectangle", center=[0, 0],
             size=[0.008, 0.1], stepover=0.5)


def test_cam_writes_nc_file(kiln, tmp_path):
    kiln.op({"op": "new"})
    out = tmp_path / "job.nc"
    r = _cam(kiln, mode="profile", shape="circle", center=[0, 0],
             radius=0.05, path=str(out))
    text = out.read_text()
    assert "G21" in text and "M30" in text
    assert text == r["gcode"] or "G21" in r["gcode"]


# -- robot -------------------------------------------------------------

def test_robot_create_reach_and_joint_count(kiln):
    r = _arm(kiln)
    assert r["name"] == "Arm"
    assert r["joints"] == 2
    assert r["reach"] == pytest.approx(2.0)


def test_robot_fk_planar_arm_analytic(kiln):
    _arm(kiln)
    _approx3(_fk(kiln, [0, 0])["end_effector"], [2, 0, 0])
    _approx3(_fk(kiln, [90, 0])["end_effector"], [0, 2, 0])
    r = _fk(kiln, [90, -90])
    _approx3(r["end_effector"], [1, 1, 0])
    assert r["angles_deg"] == pytest.approx([90, -90])
    pos = r["joint_positions"]
    assert len(pos) == 3  # base + one origin per link end
    _approx3(pos[0], [0, 0, 0])
    _approx3(pos[1], [0, 1, 0])
    _approx3(pos[2], [1, 1, 0])


def test_robot_fk_base_offset_and_vector_axis_link(kiln):
    _arm(kiln, base=[1, 2, 3],
         joints=[{"axis": [0, 0, 1], "link": [2, 0, 0]}])
    _approx3(_fk(kiln, [0])["end_effector"], [3, 2, 3])
    _approx3(_fk(kiln, [90])["end_effector"], [1, 4, 3])
    # Rotate about x by 90: link along +y ends up along +z.
    _arm(kiln, joints=[{"axis": "x", "link": [0, 1, 0]}])
    _approx3(_fk(kiln, [90])["end_effector"], [0, 0, 1])


def test_robot_ik_reachable_target(kiln):
    _arm(kiln)
    r = kiln.op({"op": "robot_ik", "robot": "Arm",
                 "target": [1, 1, 0]})["data"]
    assert r["converged"] is True
    assert r["error"] < 1e-5
    _approx3(r["end_effector"], [1, 1, 0], abs=1e-5)
    assert len(r["angles_deg"]) == 2
    # FK of the solved angles lands on the target (either elbow).
    _approx3(_fk(kiln, r["angles_deg"])["end_effector"], [1, 1, 0],
             abs=1e-5)


def test_robot_ik_unreachable_target_reports_error(kiln):
    _arm(kiln)
    r = kiln.op({"op": "robot_ik", "robot": "Arm",
                 "target": [3, 0, 0]})["data"]
    assert r["converged"] is False
    # Reach is 2, target distance 3: best possible error is 1.
    assert r["error"] == pytest.approx(1.0, abs=0.01)


def test_robot_ik_respects_joint_limits(kiln):
    _arm(kiln, joints=[
        {"axis": "z", "length": 1.0, "min_deg": -10, "max_deg": 10},
        {"axis": "z", "length": 1.0, "min_deg": -10, "max_deg": 10}])
    r = kiln.op({"op": "robot_ik", "robot": "Arm",
                 "target": [1, 1, 0]})["data"]
    assert all(-10 - 1e-9 <= a <= 10 + 1e-9 for a in r["angles_deg"])
    # End effector stays within 20 degrees of +x, far from (1,1,0).
    assert r["error"] > 0.3


# -- BIM ---------------------------------------------------------------

def _bim(kiln, name, kind, **kw):
    return kiln.op({"op": "bim_element", "name": name,
                    "kind": kind, **kw})["data"]


def test_bim_wall_with_openings(kiln):
    kiln.op({"op": "new"})
    r = _bim(kiln, "WallA", "wall", length=4, height=3, thickness=0.2,
             openings=[{"x": 0.5, "width": 1, "height": 2, "sill": 0},
                       {"x": 2.5, "width": 1, "height": 1, "sill": 1}])
    assert r["name"] == "WallA" and r["kind"] == "wall"
    assert r["face_area"] == pytest.approx(12.0)
    assert r["opening_area"] == pytest.approx(3.0)  # 1*2 + 1*1
    assert r["net_face_area"] == pytest.approx(9.0)
    # 4*3*0.2 - 3*0.2 = 1.8
    assert r["volume"] == pytest.approx(1.8)
    assert r["mesh_volume"] == pytest.approx(1.8, rel=1e-5)
    assert r["triangles"] > 0


def test_bim_wall_no_openings_and_rotation(kiln):
    kiln.op({"op": "new"})
    r = _bim(kiln, "WallB", "wall", length=5, height=2.5, thickness=0.3,
             at=[1, 1.25, 0], rotation_deg=90)
    assert r["volume"] == pytest.approx(5 * 2.5 * 0.3)
    assert r["mesh_volume"] == pytest.approx(r["volume"], rel=1e-5)
    assert r["opening_area"] == pytest.approx(0.0)
    assert r["net_face_area"] == pytest.approx(r["face_area"])


def test_bim_slab_column_beam_volumes(kiln):
    kiln.op({"op": "new"})
    slab = _bim(kiln, "Slab", "slab", length=2, width=3, thickness=0.15,
                height=0.15)
    assert slab["volume"] == pytest.approx(0.9)
    assert slab["face_area"] == pytest.approx(6.0)
    assert slab["mesh_volume"] == pytest.approx(0.9, rel=1e-5)
    col = _bim(kiln, "Col", "column", length=0.4, width=0.4, height=3,
               thickness=0.4)
    assert col["volume"] == pytest.approx(0.48)
    assert col["mesh_volume"] == pytest.approx(0.48, rel=1e-5)
    beam = _bim(kiln, "Beam", "beam", length=5, width=0.3, height=0.5,
                thickness=0.3)
    assert beam["volume"] == pytest.approx(0.75)
    assert beam["mesh_volume"] == pytest.approx(0.75, rel=1e-5)


def test_bim_bad_openings_refused(kiln):
    kiln.op({"op": "new"})
    with pytest.raises(OpFailed):  # overlapping openings
        _bim(kiln, "W1", "wall", length=4, height=3, thickness=0.2,
             openings=[{"x": 0.5, "width": 1.5, "height": 2, "sill": 0},
                       {"x": 1.5, "width": 1, "height": 1, "sill": 1}])
    with pytest.raises(OpFailed):  # opening runs past the wall end
        _bim(kiln, "W2", "wall", length=4, height=3, thickness=0.2,
             openings=[{"x": 3.5, "width": 1, "height": 2, "sill": 0}])
    with pytest.raises(OpFailed):  # sill + height above the wall top
        _bim(kiln, "W3", "wall", length=4, height=3, thickness=0.2,
             openings=[{"x": 1, "width": 1, "height": 2, "sill": 1.5}])


def test_bim_report_totals_by_kind(kiln):
    kiln.op({"op": "new"})
    _bim(kiln, "WallA", "wall", length=4, height=3, thickness=0.2)
    _bim(kiln, "WallB", "wall", length=2, height=3, thickness=0.2)
    _bim(kiln, "Slab", "slab", length=2, width=3, thickness=0.15,
         height=0.15)
    r = kiln.op({"op": "bim_report"})["data"]
    assert r["count"] == 3
    assert len(r["elements"]) == 3
    # Walls 2.4 + 1.2, slab 0.9.
    assert r["total_volume"] == pytest.approx(4.5)
    assert r["by_kind"]["wall"]["count"] == 2
    assert r["by_kind"]["wall"]["volume"] == pytest.approx(3.6)
    assert r["by_kind"]["slab"]["count"] == 1
    assert r["by_kind"]["slab"]["volume"] == pytest.approx(0.9)


# -- deviation inspection ----------------------------------------------

def _cube(kiln, name, size, translation=None):
    req = {"op": "create", "primitive": "cube", "name": name,
           "size": size}
    if translation is not None:
        req["translation"] = translation
    kiln.op(req)


def test_inspect_deviation_identical_mesh_is_zero(kiln):
    kiln.op({"op": "new"})
    _cube(kiln, "Ref", [2, 2, 2])
    r = kiln.op({"op": "inspect_deviation", "mesh": "Ref",
                 "reference": "Ref", "tolerance": 0.001})["data"]
    assert r["samples"] >= 8
    assert r["max_deviation"] == pytest.approx(0.0, abs=1e-9)
    assert r["rms_deviation"] == pytest.approx(0.0, abs=1e-9)
    assert r["within_tolerance_pct"] == pytest.approx(100.0)


def test_inspect_deviation_translated_cube_analytic(kiln):
    kiln.op({"op": "new"})
    _cube(kiln, "Ref", [2, 2, 2])
    _cube(kiln, "Part", [2, 2, 2], translation=[0.01, 0, 0])
    r = kiln.op({"op": "inspect_deviation", "mesh": "Part",
                 "reference": "Ref", "tolerance": 0.005})["data"]
    # Half the vertices sit 0.01 proud of the +x face, half lie on
    # the reference's side faces (see module docstring).
    assert r["max_deviation"] == pytest.approx(0.01, abs=1e-6)
    assert r["mean_deviation"] == pytest.approx(0.005, abs=1e-6)
    assert r["rms_deviation"] == pytest.approx(0.01 / math.sqrt(2),
                                               abs=1e-6)
    assert r["mean_signed_deviation"] == pytest.approx(0.005, abs=1e-6)
    assert r["within_tolerance_pct"] == pytest.approx(50.0)
    assert r["tolerance"] == pytest.approx(0.005)
    assert r["worst_point"][0] == pytest.approx(1.01, abs=1e-6)


def test_inspect_deviation_scaled_cube_positive_signed(kiln):
    kiln.op({"op": "new"})
    _cube(kiln, "Ref", [2, 2, 2])
    _cube(kiln, "Part", [2.02, 2.02, 2.02])
    r = kiln.op({"op": "inspect_deviation", "mesh": "Part",
                 "reference": "Ref", "tolerance": 0.001})["data"]
    # Every vertex is a corner (1.01,1.01,1.01)-style; its closest
    # reference point is the corner (1,1,1): distance sqrt(3)*0.01.
    assert r["max_deviation"] == pytest.approx(math.sqrt(3) * 0.01,
                                               abs=1e-6)
    assert r["mean_deviation"] == pytest.approx(math.sqrt(3) * 0.01,
                                                abs=1e-6)
    assert r["mean_signed_deviation"] > 0
    assert r["within_tolerance_pct"] == pytest.approx(0.0)


# -- measure queries ----------------------------------------------------

def test_measure_distance_angle_length(kiln):
    kiln.op({"op": "new"})
    d = kiln.op({"op": "measure_query", "kind": "distance",
                 "points": [[0, 0, 0], [3, 4, 0]]})["data"]
    assert d["kind"] == "distance"
    assert d["value"] == pytest.approx(5.0)
    a = kiln.op({"op": "measure_query", "kind": "angle",
                 "points": [[1, 0, 0], [0, 0, 0], [0, 1, 0]]})["data"]
    assert a["value"] == pytest.approx(90.0)  # degrees
    ln = kiln.op({"op": "measure_query", "kind": "length",
                  "points": [[0, 0, 0], [3, 0, 0], [3, 4, 0]]})["data"]
    assert ln["value"] == pytest.approx(7.0)


def test_measure_cube_area_and_volume(kiln):
    kiln.op({"op": "new"})
    _cube(kiln, "Box", [2, 2, 2])  # size is the full extent
    area = kiln.op({"op": "measure_query", "kind": "area",
                    "mesh": "Box"})["data"]
    assert area["value"] == pytest.approx(24.0)  # 6 faces of 2x2
    vol = kiln.op({"op": "measure_query", "kind": "volume",
                   "mesh": "Box"})["data"]
    assert vol["value"] == pytest.approx(8.0)


# -- persistence ---------------------------------------------------------

def test_p15_state_survives_scene_save_and_reload(kiln, tmp_path):
    kiln.op({"op": "new"})
    kiln.op({"op": "draft_create", "name": "Plan"})
    _add(kiln, "Plan", "line", points=[[0, 0], [3, 4]])
    _add(kiln, "Plan", "circle", center=[5, 5], radius=1)
    kiln.op({"op": "robot_create", "name": "Arm", "joints": [
        {"axis": "z", "length": 1.0}, {"axis": "z", "length": 1.0}]})
    _bim(kiln, "WallA", "wall", length=4, height=3, thickness=0.2)
    scene = tmp_path / "scene.json"
    kiln.save(str(scene))
    kiln.op({"op": "new"})
    kiln.open(str(scene))
    rep = kiln.op({"op": "draft_report", "draft": "Plan"})["data"]
    assert rep["entity_count"] == 2
    assert rep["total_length"] == pytest.approx(5 + 2 * math.pi)
    _approx3(_fk(kiln, [90, -90])["end_effector"], [1, 1, 0])
    bim = kiln.op({"op": "bim_report"})["data"]
    assert bim["count"] == 1
    assert bim["total_volume"] == pytest.approx(2.4)


# -- DSL verbs -----------------------------------------------------------

def test_p15_dsl_verbs(kiln, tmp_path):
    kiln.op({"op": "new"})
    _cube(kiln, "Ref", [2, 2, 2])
    _cube(kiln, "Part", [2, 2, 2], translation=[0.01, 0, 0])
    lines = [
        "draft_create Plan",
        "draft_add Plan line 0 0 3 4",
        "draft_report Plan",
        "draft_export Plan %s" % (tmp_path / "plan.svg"),
        "cam_toolpath profile rectangle",
        "robot_create Bot 1 1",
        "robot_fk Bot 90 -90",
        "robot_ik Bot 1 1 0",
        "bim_element WallA wall 4 3 0.2",
        "bim_report",
        "inspect_deviation Part Ref 0.005",
        "measure_query distance 0 0 0 3 4 0",
    ]
    for line in lines:
        assert kiln.command(line)["ok"] is True, line
    # Read the DSL-created state back through the op surface.
    rep = kiln.op({"op": "draft_report", "draft": "Plan"})["data"]
    assert rep["entity_count"] == 1
    assert rep["total_length"] == pytest.approx(5.0)
    assert (tmp_path / "plan.svg").exists()
    _approx3(_fk(kiln, [90, -90], robot="Bot")["end_effector"], [1, 1, 0])
    assert kiln.op({"op": "bim_report"})["data"]["count"] == 1
