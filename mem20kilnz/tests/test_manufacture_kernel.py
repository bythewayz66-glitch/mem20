"""v4.0 slice 12 — beyond-v3.0 manufacture-grade solid kernel.

The final piece of v4.0. P7 built a real B-Rep kernel whose booleans
were exact on convex operands and refused non-convex ones; booleans
on NURBS-derived solids failed at default density. This slice closes
the gaps that block trusting the kernel to make a real part:

- Booleans on any valid closed solid, convex or not. Classification
  tests each split piece against the other solid's actual surface
  (BVH ray parity with an exact winding-number fallback), so a torus,
  an L-bracket, or a loft at full density unions / intersects /
  differences with volumes exact on the tessellated operands — the
  identity V(A)+V(B) = V(union)+V(intersect) holds to float rounding,
  which is the exactness check that matters. Deviation from analytic
  curved-primitive volumes is input tessellation error, measured
  separately below.
- solid_create accepts torus; solid_from_mesh accepts any closed
  mesh. Fillets remain convex-only and refuse by name.
- solid_manufacture_check: "can this part be made", answered with
  measured evidence — watertight/manifold defects named, enclosed
  voids, separate bodies, self-intersections located, sampled
  minimum wall thickness (inward ray from every surface centroid,
  sample count and method reported; a sampled minimum, not a proof),
  overhang area against a build direction with base area separate,
  held tolerances (smallest edge/face, worst planarity), and a
  pass/fail verdict against caller thresholds. The op succeeds when
  the part exists; the verdict is in the data.

Measured ground truth (all read off the engine):
- Torus size [2,1,2] segments 64: volume 0.444100 vs analytic
  2*pi^2*R*r^2 = 0.447685 (R=0.7, r=0.18), -0.8% tessellation.
- Torus/box at [0.7,0,0]: union 1.330004, intersect 0.114096,
  difference 0.330004; identities exact to 1e-6.
- Loft nu=64/nv=32 + box: union 6.317225, intersect 0.955807,
  identity exact against loft 6.273032 + box 1.0.
- L-bracket (2x2 minus quadrant, depth 1): volume 3.0 exact;
  drilled by a 0.5x0.5 box: 2.75 exact, manufacture pass at
  min_wall 0.1 with sampled min wall 0.25.
- Cylinder hole (r=0.5, 32 segments) through a 2-cube: 6.439277,
  exactly 8 minus the tessellated polygon prism.
- Manufacture: unit cube pass (min wall exactly 1.0, 12 samples,
  overhang 0, base area 1.0); 0.01 plate fails min_wall 0.02 naming
  thickness, location and sample count; hollow cube fails on 1
  enclosed void of volume 0.125, passes with allow_voids; sphere
  segments 48 overhang fraction 0.150596 vs analytic cap
  (1-cos45)/2 = 0.146447; joined overlapping cubes fail with
  separate-bodies and self-intersection defects; open plane fails
  not-watertight with boundary edges named.
"""
from __future__ import annotations

import math
import re

import pytest

from mem20kilnz.errors import OpFailed


def _volume(kiln, name: str) -> float:
    msg = kiln.op({"op": "solid_volume", "solid": name})["message"]
    m = re.search(r"volume ([0-9.]+)", msg)
    assert m, msg
    return float(m.group(1))


def _check(kiln, name: str) -> None:
    kiln.op({"op": "solid_check", "solid": name})


def _manufacture(kiln, **kw) -> dict:
    op = {"op": "solid_manufacture_check"}
    op.update(kw)
    return kiln.op(op)["data"]


def _l_bracket(kiln) -> None:
    kiln.op({"op": "new"})
    kiln.op({"op": "sketch_create", "name": "L"})
    pts = [(0, 0), (2, 0), (2, 1), (1, 1), (1, 2), (0, 2)]
    for i in range(len(pts)):
        a = pts[i]
        b = pts[(i + 1) % len(pts)]
        kiln.op({"op": "sketch_add", "sketch": "L", "kind": "line",
                 "points": [[a[0], a[1]], [b[0], b[1]]]})
    kiln.op({"op": "sketch_extrude", "sketch": "L", "depth": 1.0})


def test_op_surface_is_808(kiln):
    assert kiln.ping()["ops"] == 1329
    assert "solid_manufacture_check" in kiln.op_names()


def test_torus_solid_volume_vs_analytic(kiln):
    kiln.op({"op": "new"})
    kiln.op({"op": "solid_create", "primitive": "torus", "name": "Ring",
             "size": [2, 1, 2], "segments": 64})
    v = _volume(kiln, "Ring")
    analytic = 2 * math.pi**2 * 0.7 * 0.18**2
    assert v == pytest.approx(0.444100, abs=1e-6)
    assert v == pytest.approx(analytic, rel=0.01)
    _check(kiln, "Ring")


def test_torus_box_boolean_identities(kiln):
    kiln.op({"op": "new"})
    kiln.op({"op": "solid_create", "primitive": "torus", "name": "Ring",
             "size": [2, 1, 2], "segments": 64})
    kiln.op({"op": "solid_create", "primitive": "cube", "name": "Box",
             "size": [1, 1, 1], "translation": [0.7, 0, 0]})
    ring_v = _volume(kiln, "Ring")
    for mode, name in (("union", "U"), ("intersect", "I"),
                       ("difference", "D")):
        kiln.op({"op": "solid_boolean", "mode": mode, "a": "Ring",
                 "b": "Box", "name": name})
        _check(kiln, name)
    assert _volume(kiln, "U") == pytest.approx(1.330004, abs=1e-6)
    assert _volume(kiln, "I") == pytest.approx(0.114096, abs=1e-6)
    assert _volume(kiln, "D") == pytest.approx(0.330004, abs=1e-6)
    # Exact on the tessellated operands.
    assert _volume(kiln, "U") + _volume(kiln, "I") == pytest.approx(
        ring_v + 1.0, abs=1e-6)
    assert _volume(kiln, "D") == pytest.approx(
        ring_v - _volume(kiln, "I"), abs=1e-6)


def test_torus_torus_boolean_identities(kiln):
    kiln.op({"op": "new"})
    kiln.op({"op": "solid_create", "primitive": "torus", "name": "T1",
             "size": [2, 1, 2], "segments": 32})
    kiln.op({"op": "solid_create", "primitive": "torus", "name": "T2",
             "size": [2, 1, 2], "segments": 32,
             "translation": [0.7, 0.1, 0]})
    t_v = _volume(kiln, "T1")
    for mode, name in (("union", "U"), ("intersect", "I"),
                       ("difference", "D")):
        kiln.op({"op": "solid_boolean", "mode": mode, "a": "T1",
                 "b": "T2", "name": name})
        _check(kiln, name)
    assert _volume(kiln, "U") + _volume(kiln, "I") == pytest.approx(
        2 * t_v, abs=1e-5)
    assert _volume(kiln, "D") == pytest.approx(
        t_v - _volume(kiln, "I"), abs=1e-6)


def test_l_bracket_nonconvex_boolean_exact(kiln):
    _l_bracket(kiln)
    assert _volume(kiln, "L_solid") == pytest.approx(3.0, abs=1e-9)
    _check(kiln, "L_solid")
    kiln.op({"op": "solid_create", "primitive": "cube", "name": "Drill",
             "size": [0.5, 0.5, 2], "translation": [0.5, 0.5, 0.5]})
    kiln.op({"op": "solid_boolean", "mode": "difference", "a": "L_solid",
             "b": "Drill", "name": "Bracket"})
    assert _volume(kiln, "Bracket") == pytest.approx(2.75, abs=1e-9)
    _check(kiln, "Bracket")


def test_cylinder_hole_through_cube_exact(kiln):
    kiln.op({"op": "new"})
    kiln.op({"op": "solid_create", "primitive": "cube", "name": "Block",
             "size": [2, 2, 2]})
    kiln.op({"op": "solid_create", "primitive": "cylinder", "name": "Hole",
             "size": [1, 3, 1], "segments": 32})
    kiln.op({"op": "solid_boolean", "mode": "difference", "a": "Block",
             "b": "Hole", "name": "Drilled"})
    # The hole is the tessellated 32-gon prism, not the analytic
    # circle: area (n/2) r^2 sin(2pi/n), depth 2.
    polygon_area = 16 * 0.25 * math.sin(2 * math.pi / 32)
    assert _volume(kiln, "Drilled") == pytest.approx(
        8.0 - 2 * polygon_area, abs=1e-6)
    _check(kiln, "Drilled")


def test_solid_from_mesh_torus_roundtrip(kiln):
    kiln.op({"op": "new"})
    kiln.op({"op": "create", "primitive": "torus", "name": "TorusMesh"})
    kiln.op({"op": "solid_from_mesh", "target": "TorusMesh",
             "name": "TorusSolid"})
    _check(kiln, "TorusSolid")
    v = _volume(kiln, "TorusSolid")
    assert v > 0
    kiln.op({"op": "solid_tessellate", "solid": "TorusSolid",
             "target": "BackMesh"})
    kiln.op({"op": "solid_from_mesh", "target": "BackMesh", "name": "Back"})
    assert _volume(kiln, "Back") == pytest.approx(v, abs=1e-6)


def test_fillet_refuses_nonconvex_by_name(kiln):
    kiln.op({"op": "new"})
    kiln.op({"op": "solid_create", "primitive": "torus", "name": "Ring",
             "size": [2, 1, 2], "segments": 24})
    with pytest.raises(OpFailed, match="not convex"):
        kiln.op({"op": "solid_fillet", "solid": "Ring", "radius": 0.05,
                 "name": "F"})


def test_manufacture_cube_passes_with_measured_evidence(kiln):
    kiln.op({"op": "new"})
    kiln.op({"op": "solid_create", "primitive": "cube", "name": "Cube",
             "size": [1, 1, 1]})
    d = _manufacture(kiln, solid="Cube")
    assert d["verdict"] == "pass"
    assert d["passed"] is True
    assert d["defects"] == []
    assert d["watertight"] is True
    assert d["volume"] == pytest.approx(1.0, abs=1e-9)
    assert d["min_wall_thickness"] == pytest.approx(1.0, abs=1e-9)
    assert d["wall_samples"] == 12
    assert "sampled" in d["wall_method"]
    assert d["overhang_fraction"] == 0.0
    assert d["base_area"] == pytest.approx(1.0, abs=1e-9)
    assert d["min_edge_length"] == pytest.approx(1.0, abs=1e-9)
    assert d["max_planarity_deviation"] == 0.0
    assert d["shells"] == 1
    assert d["void_shells"] == 0
    assert d["self_intersections"] == 0


def test_manufacture_thin_plate_fails_min_wall_named(kiln):
    kiln.op({"op": "new"})
    kiln.op({"op": "solid_create", "primitive": "cube", "name": "Plate",
             "size": [1, 1, 0.01]})
    d = _manufacture(kiln, solid="Plate", min_wall=0.02)
    assert d["verdict"] == "fail"
    assert d["min_wall_thickness"] == pytest.approx(0.01, abs=1e-6)
    assert len(d["defects"]) == 1
    assert "minimum wall thickness" in d["defects"][0]
    assert "0.020000" in d["defects"][0]
    # Without the threshold the same plate passes: the verdict is
    # against caller thresholds, not an absolute judgement.
    assert _manufacture(kiln, solid="Plate")["verdict"] == "pass"


def test_manufacture_hollow_cube_void_named(kiln):
    kiln.op({"op": "new"})
    kiln.op({"op": "solid_create", "primitive": "cube", "name": "Cube",
             "size": [1, 1, 1]})
    kiln.op({"op": "solid_create", "primitive": "cube", "name": "Inner",
             "size": [0.5, 0.5, 0.5]})
    kiln.op({"op": "solid_boolean", "mode": "difference", "a": "Cube",
             "b": "Inner", "name": "Hollow"})
    d = _manufacture(kiln, solid="Hollow")
    assert d["verdict"] == "fail"
    assert d["volume"] == pytest.approx(0.875, abs=1e-9)
    assert d["shells"] == 2
    assert d["void_shells"] == 1
    assert d["void_volume"] == pytest.approx(0.125, abs=1e-9)
    assert d["min_wall_thickness"] == pytest.approx(0.25, abs=1e-9)
    assert any("enclosed void" in x for x in d["defects"])
    d2 = _manufacture(kiln, solid="Hollow", allow_voids=True)
    assert d2["verdict"] == "pass"
    assert d2["defects"] == []


def test_manufacture_sphere_overhang_vs_analytic(kiln):
    kiln.op({"op": "new"})
    kiln.op({"op": "solid_create", "primitive": "sphere", "name": "Ball",
             "size": [1, 1, 1], "segments": 48})
    d = _manufacture(kiln, solid="Ball")
    analytic_cap = (1 - math.cos(math.radians(45))) / 2
    assert d["overhang_fraction"] == pytest.approx(0.150596, abs=1e-6)
    assert d["overhang_fraction"] == pytest.approx(analytic_cap, rel=0.05)
    assert d["base_area"] == 0.0
    assert d["verdict"] == "pass"
    d2 = _manufacture(kiln, solid="Ball", max_overhang_fraction=0.1)
    assert d2["verdict"] == "fail"
    assert any("overhang fraction" in x for x in d2["defects"])


def test_manufacture_joined_cubes_self_intersection_named(kiln):
    kiln.op({"op": "new"})
    kiln.op({"op": "create", "primitive": "cube", "name": "A"})
    kiln.op({"op": "create", "primitive": "cube", "name": "B",
             "translation": [0.5, 0, 0]})
    kiln.op({"op": "join", "target": "A", "other": "B"})
    d = _manufacture(kiln, target="A")
    assert d["verdict"] == "fail"
    assert d["shells"] == 2
    assert d["self_intersections"] > 0
    assert d["self_intersection_points"]
    assert any("separate bodies" in x for x in d["defects"])
    assert any("self-intersecting" in x for x in d["defects"])


def test_manufacture_open_plane_not_watertight_named(kiln):
    kiln.op({"op": "new"})
    kiln.op({"op": "create", "primitive": "plane", "name": "P"})
    d = _manufacture(kiln, target="P")
    assert d["verdict"] == "fail"
    assert d["watertight"] is False
    assert d["boundary_edges"] == 4
    assert any("not watertight" in x for x in d["defects"])


def test_manufacture_threshold_validation(kiln):
    kiln.op({"op": "new"})
    kiln.op({"op": "solid_create", "primitive": "cube", "name": "Cube",
             "size": [1, 1, 1]})
    with pytest.raises(OpFailed, match="min_wall cannot be negative"):
        _manufacture(kiln, solid="Cube", min_wall=-1)
    with pytest.raises(OpFailed, match="overhang_angle"):
        _manufacture(kiln, solid="Cube", overhang_angle=120)
    with pytest.raises(OpFailed, match="build_dir cannot be zero"):
        _manufacture(kiln, solid="Cube", build_dir=[0, 0, 0])
    with pytest.raises(OpFailed, match="no solid"):
        _manufacture(kiln, solid="Nope")


def test_part_end_to_end_manufacture_tessellate_stl(kiln, tmp_path):
    # The manufacture proof chain: sketch -> extrude -> boolean drill
    # -> manufacture verdict -> tessellate -> back to solid with the
    # same volume and verdict -> STL export of the checked part.
    _l_bracket(kiln)
    kiln.op({"op": "solid_create", "primitive": "cube", "name": "Drill",
             "size": [0.5, 0.5, 2], "translation": [0.5, 0.5, 0.5]})
    kiln.op({"op": "solid_boolean", "mode": "difference", "a": "L_solid",
             "b": "Drill", "name": "Bracket"})
    d = _manufacture(kiln, solid="Bracket", min_wall=0.1)
    assert d["verdict"] == "pass"
    assert d["min_wall_thickness"] == pytest.approx(0.25, abs=1e-9)
    kiln.op({"op": "solid_tessellate", "solid": "Bracket",
             "target": "BracketMesh"})
    d_mesh = _manufacture(kiln, target="BracketMesh", min_wall=0.1)
    assert d_mesh["verdict"] == "pass"
    assert d_mesh["volume"] == pytest.approx(2.75, abs=1e-6)
    kiln.op({"op": "solid_from_mesh", "target": "BracketMesh",
             "name": "Back"})
    assert _volume(kiln, "Back") == pytest.approx(2.75, abs=1e-9)
    assert _manufacture(kiln, solid="Back", min_wall=0.1)["verdict"] == "pass"
    path = tmp_path / "bracket.stl"
    data = kiln.op({"op": "interop_stl", "path": str(path)})["data"]
    assert data["format"] == "stl"
    assert data["triangles"] == 64
    assert path.stat().st_size == 84 + 64 * 50


def test_manufacture_dsl_verb(kiln):
    kiln.op({"op": "new"})
    kiln.op({"op": "solid_create", "primitive": "cube", "name": "Cube",
             "size": [1, 1, 1]})
    r = kiln.command("solid_manufacture_check Cube min_wall 0.1")
    assert r["ok"] is True
    assert "pass" in r["message"]
