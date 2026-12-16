"""v2.0 P7 slice 2 — NURBS curves and surfaces, loft / sweep / revolve.

Real kernel data, not a mesh relabelled: a NURBS curve (degree,
control points, knots, weights) and a NURBS surface (u/v degrees,
control net, knots, weights) are evaluated in double precision by
de Boor, and loft / sweep / revolve build surfaces that tessellate
through the slice-1 bridge into closed solids with measured volumes.

Every analytic number below is computed in the test from first
principles (pi, frustum and torus formulas), and every measured
number was read off the engine. The gap between them is the
tessellation error of the (nu x nv) sample grid, and it shrinks
with resolution — that is the claim, and the tests measure it
rather than asserting it from the spec.

Measured ground truth (defaults nu=64, nv=32 unless noted):
- Rational circle r=1: evaluates on the circle to < 1e-6 at 17
  samples; tangent at u=0 is (0, 1, 0).
- Cubic Bezier (degree 3, 4 points): midpoint is the exact
  Bernstein value (P0 + 3P1 + 3P2 + P3) / 8.
- Bilinear patch: centre (1, 1, 0.25), normal (-1, -1, 4) normalised.
- Loft of two r=1 circles 2 apart: cylinder, volume 2*pi =
  6.283185; measured 6.273 (nu=64), -0.16% — the 64-gon area error.
- Loft r=1 -> r=0.5 over h=2: frustum pi*h/3*(R^2+Rr+r^2) =
  3.665191; measured 3.659, -0.16%.
- Sweep of r=0.5 circle along a straight 3-long path: cylinder
  volume 0.75*pi = 2.356194; measured 2.352, -0.16%.
- Sweep of r=0.25 circle along an r=1 circle path: torus
  2*pi^2*R*r^2 = 1.233701; measured 1.228 (nv=48), -0.45% — the
  station-to-station chord dip of the tube plus the polygon error.
- Revolve of the (1,0,0)->(1,0,2) line about Z: cylinder 2*pi =
  6.283185; measured 6.273 (nv=64), -0.16%.
- Revolve of the (0,0,0)->(1,0,2) line about Z: cone pi/3*r^2*h =
  2.094395; measured 2.091, -0.16% (pole end needs no cap).
- Revolve of an r=0.25 circle centred at (1,0,0) about Z: torus
  1.233701; measured 1.230 (nv=64), -0.32%.
- Round trip: loft cylinder solid -> mesh -> solid keeps the volume
  to 1e-6 relative. (This slice refused torus solids by convexity
  and failed loft booleans at default density; v4.0 slice 12
  closed both — the flipped tests below pin the new behaviour:
  torus round-trips and booleans, loft at nu=64/nv=32 unions with
  a box at volume 6.317225 with the volume identity exact.)
- Determinism: the same loft/sweep/revolve scene exported to GLB
  3x is byte-identical each time.
"""
from __future__ import annotations

import hashlib
import json
import math
import re
from pathlib import Path

import pytest

from mem20kilnz.errors import OpFailed

CYLINDER_R1_H2 = 2.0 * math.pi
FRUSTUM_R1_R05_H2 = math.pi * 2.0 / 3.0 * (1.0 + 0.5 + 0.25)
SWEEP_CYLINDER = 0.75 * math.pi
TORUS_R1_r025 = 2.0 * math.pi**2 * 1.0 * 0.25**2
CONE_R1_H2 = math.pi / 3.0 * 1.0 * 2.0


def _volume(kiln, name: str) -> float:
    msg = kiln.op({"op": "solid_volume", "solid": name})["message"]
    m = re.search(r"volume ([0-9.]+)", msg)
    assert m, msg
    return float(m.group(1))


def _describe(kiln) -> dict:
    return json.loads(kiln.op({"op": "describe"})["message"])


def _two_circles(kiln, r0: float = 1.0, r1: float = 1.0, h: float = 2.0) -> None:
    kiln.op({"op": "new"})
    kiln.op({"op": "nurbs_circle", "name": "C0", "radius": r0, "center": [0, 0, 0]})
    kiln.op({"op": "nurbs_circle", "name": "C1", "radius": r1, "center": [0, 0, h]})


def _eval_point(kiln, name: str, u: float, v: float | None = None) -> tuple[list, list]:
    op: dict = {"op": "nurbs_eval", "target": name, "u": u}
    if v is not None:
        op["v"] = v
    data = kiln.op(op)["data"]
    return data["point"], data.get("tangent") or data.get("normal")


# --- The circle: exactness of the rational construction ----------------------


def test_nurbs_circle_on_circle(kiln):
    kiln.op({"op": "new"})
    kiln.op({"op": "nurbs_circle", "name": "Ring", "radius": 1.0})
    for i in range(17):
        u = i / 16.0
        p, _ = _eval_point(kiln, "Ring", u)
        r = math.hypot(p[0], p[1])
        assert r == pytest.approx(1.0, abs=1e-6), (u, p)
        assert p[2] == pytest.approx(0.0, abs=1e-6)
    p0, t0 = _eval_point(kiln, "Ring", 0.0)
    assert p0 == pytest.approx([1.0, 0.0, 0.0], abs=1e-6)
    assert t0 == pytest.approx([0.0, 1.0, 0.0], abs=1e-6)
    p4, _ = _eval_point(kiln, "Ring", 0.25)
    assert p4 == pytest.approx([0.0, 1.0, 0.0], abs=1e-6)


def test_nurbs_circle_axis_planes(kiln):
    kiln.op({"op": "new"})
    kiln.op({"op": "nurbs_circle", "name": "RingX", "radius": 2.0, "axis": "x"})
    kiln.op({"op": "nurbs_circle", "name": "RingY", "radius": 2.0, "axis": "y"})
    for i in range(9):
        u = i / 8.0
        px, _ = _eval_point(kiln, "RingX", u)
        py, _ = _eval_point(kiln, "RingY", u)
        assert px[0] == pytest.approx(0.0, abs=1e-6)  # YZ plane
        assert py[1] == pytest.approx(0.0, abs=1e-6)  # XZ plane
        assert math.sqrt(sum(c * c for c in px)) == pytest.approx(2.0, abs=1e-6)
        assert math.sqrt(sum(c * c for c in py)) == pytest.approx(2.0, abs=1e-6)
    with pytest.raises(OpFailed, match="axis must be"):
        kiln.op({"op": "nurbs_circle", "name": "Bad", "radius": 1.0, "axis": "w"})
    with pytest.raises(OpFailed, match="radius must be positive"):
        kiln.op({"op": "nurbs_circle", "name": "Bad2", "radius": 0.0})


def test_nurbs_circle_via_dsl(kiln):
    kiln.op({"op": "new"})
    kiln.command("nurbs_circle Ring radius 1.5 center 0 0 0 axis z")
    p, _ = _eval_point(kiln, "Ring", 0.0)
    assert p == pytest.approx([1.5, 0.0, 0.0], abs=1e-6)


# --- Curves: evaluation, validation, refusal --------------------------------


def test_nurbs_curve_bezier_midpoint(kiln):
    kiln.op({"op": "new"})
    # Cubic Bezier: the midpoint is the Bernstein value, exactly.
    pts = [[0, 0, 0], [1, 0, 0], [1, 1, 0], [0, 1, 0]]
    kiln.op({"op": "nurbs_curve", "name": "B", "degree": 3, "points": pts})
    p, t = _eval_point(kiln, "B", 0.5)
    expect = [(pts[0][i] + 3 * pts[1][i] + 3 * pts[2][i] + pts[3][i]) / 8.0
              for i in range(3)]
    assert p == pytest.approx(expect, abs=1e-6)
    assert t is not None and abs(math.hypot(*t) - 1.0) < 1e-6
    p0, _ = _eval_point(kiln, "B", 0.0)
    assert p0 == pytest.approx([0, 0, 0], abs=1e-6)
    p1, _ = _eval_point(kiln, "B", 1.0)
    assert p1 == pytest.approx([0, 1, 0], abs=1e-6)


def test_nurbs_curve_via_dsl(kiln):
    kiln.op({"op": "new"})
    kiln.command("nurbs_curve B degree 1 points 0 0 0 3 0 0")
    p, _ = _eval_point(kiln, "B", 0.5)
    assert p == pytest.approx([1.5, 0.0, 0.0], abs=1e-6)


def test_nurbs_curve_rejects_bad_data(kiln):
    kiln.op({"op": "new"})
    with pytest.raises(OpFailed, match="knot vector"):
        kiln.op({"op": "nurbs_curve", "name": "Bad", "degree": 2,
                 "points": [[0, 0, 0], [1, 0, 0], [1, 1, 0]],
                 "knots": [0, 0, 1, 1]})
    with pytest.raises(OpFailed, match="weights must be positive"):
        kiln.op({"op": "nurbs_curve", "name": "Bad", "degree": 1,
                 "points": [[0, 0, 0], [1, 0, 0]], "weights": [1, 0]})
    with pytest.raises(OpFailed, match="degree must be"):
        kiln.op({"op": "nurbs_curve", "name": "Bad", "degree": 0,
                 "points": [[0, 0, 0], [1, 0, 0]]})
    with pytest.raises(OpFailed, match="outside the curve range"):
        kiln.op({"op": "nurbs_curve", "name": "Ok", "degree": 1,
                 "points": [[0, 0, 0], [1, 0, 0]]})
        kiln.op({"op": "nurbs_eval", "target": "Ok", "u": 2.0})
    with pytest.raises(OpFailed, match="no curve or surface"):
        kiln.op({"op": "nurbs_eval", "target": "Missing", "u": 0.5})


def test_nurbs_curve_duplicate_name_refused(kiln):
    kiln.op({"op": "new"})
    kiln.op({"op": "nurbs_circle", "name": "Ring", "radius": 1.0})
    with pytest.raises(OpFailed, match="already exists"):
        kiln.op({"op": "nurbs_circle", "name": "Ring", "radius": 2.0})


# --- Surfaces: evaluation and normal ----------------------------------------


def test_nurbs_surface_bilinear_patch(kiln):
    kiln.op({"op": "new"})
    kiln.op({"op": "nurbs_surface", "name": "Patch", "degree_u": 1, "degree_v": 1,
             "points": [[[0, 0, 0], [2, 0, 0]], [[0, 2, 0], [2, 2, 1]]]})
    p, n = _eval_point(kiln, "Patch", 0.5, 0.5)
    assert p == pytest.approx([1.0, 1.0, 0.25], abs=1e-6)
    inv = 1.0 / math.sqrt(18.0)
    assert n == pytest.approx([-inv, -inv, 4 * inv], abs=1e-6)
    p00, _ = _eval_point(kiln, "Patch", 0.0, 0.0)
    assert p00 == pytest.approx([0, 0, 0], abs=1e-6)
    p11, _ = _eval_point(kiln, "Patch", 1.0, 1.0)
    assert p11 == pytest.approx([2, 2, 1], abs=1e-6)


def test_nurbs_surface_via_dsl(kiln):
    kiln.op({"op": "new"})
    kiln.command("nurbs_surface Patch rows 2 cols 2 degree_u 1 degree_v 1 "
                 "points 0 0 0 2 0 0 0 2 0 2 2 1")
    p, _ = _eval_point(kiln, "Patch", 0.5, 0.5)
    assert p == pytest.approx([1.0, 1.0, 0.25], abs=1e-6)


def test_nurbs_surface_rejects_ragged_net(kiln):
    kiln.op({"op": "new"})
    with pytest.raises(OpFailed, match="ragged"):
        kiln.op({"op": "nurbs_surface", "name": "Bad", "degree_u": 1, "degree_v": 1,
                 "points": [[[0, 0, 0], [1, 0, 0]], [[0, 1, 0]]]})


# --- Loft --------------------------------------------------------------------


def test_loft_two_circles_cylinder_volume(kiln):
    _two_circles(kiln)
    r = kiln.op({"op": "loft", "name": "Pipe", "profiles": ["C0", "C1"]})
    assert r["data"]["solid"] == "Pipe"
    v = _volume(kiln, "Pipe")
    assert v == pytest.approx(CYLINDER_R1_H2, rel=0.01)
    kiln.op({"op": "solid_check", "solid": "Pipe"})
    solids = {s["name"]: s for s in _describe(kiln)["solids"]}
    assert solids["Pipe"]["watertight"] is True
    assert solids["Pipe"]["volume"] == pytest.approx(CYLINDER_R1_H2, rel=0.01)
    surf = {s["name"]: s for s in _describe(kiln)["surfaces"]}["Pipe"]
    assert surf["degree_u"] == 2 and surf["degree_v"] == 1


def test_loft_frustum_volume(kiln):
    _two_circles(kiln, r0=1.0, r1=0.5)
    kiln.op({"op": "loft", "name": "Frustum", "profiles": ["C0", "C1"]})
    assert _volume(kiln, "Frustum") == pytest.approx(FRUSTUM_R1_R05_H2, rel=0.01)
    kiln.op({"op": "solid_check", "solid": "Frustum"})


def test_loft_three_profiles_vase_volume(kiln):
    kiln.op({"op": "new"})
    kiln.op({"op": "nurbs_circle", "name": "C0", "radius": 1.0, "center": [0, 0, 0]})
    kiln.op({"op": "nurbs_circle", "name": "C1", "radius": 0.5, "center": [0, 0, 1]})
    kiln.op({"op": "nurbs_circle", "name": "C2", "radius": 1.0, "center": [0, 0, 2]})
    kiln.op({"op": "loft", "name": "Vase", "profiles": ["C0", "C1", "C2"]})
    # Three profiles give a degree-2 loft in v, so the radius is the
    # quadratic through (0,1), (0.5,0.5), (1,1): r(v) = 2v^2-2v+1,
    # NOT two linear frustums. Volume = 2*pi*int_0^1 r(v)^2 dv =
    # 2*pi*7/15. A frustum value here would be the wrong analytic
    # case for a quadratic loft.
    expect = 2.0 * math.pi * 7.0 / 15.0
    assert _volume(kiln, "Vase") == pytest.approx(expect, rel=0.02)
    kiln.op({"op": "solid_check", "solid": "Vase"})


def test_loft_volume_converges_with_resolution(kiln):
    _two_circles(kiln)
    kiln.op({"op": "loft", "name": "Coarse", "profiles": ["C0", "C1"], "nu": 16})
    kiln.op({"op": "loft", "name": "Fine", "profiles": ["C0", "C1"], "nu": 128})
    vc = _volume(kiln, "Coarse")
    vf = _volume(kiln, "Fine")
    assert abs(vf - CYLINDER_R1_H2) < abs(vc - CYLINDER_R1_H2)
    assert vf == pytest.approx(CYLINDER_R1_H2, rel=0.002)


def test_loft_refuses_incompatible_profiles(kiln):
    kiln.op({"op": "new"})
    kiln.op({"op": "nurbs_circle", "name": "C0", "radius": 1.0})
    kiln.op({"op": "nurbs_curve", "name": "B", "degree": 3,
             "points": [[0, 0, 0], [1, 0, 0], [1, 1, 0], [0, 1, 0]]})
    with pytest.raises(OpFailed, match="not compatible"):
        kiln.op({"op": "loft", "name": "Bad", "profiles": ["C0", "B"]})
    with pytest.raises(OpFailed, match="no curve"):
        kiln.op({"op": "loft", "name": "Bad", "profiles": ["C0", "Missing"]})


def test_loft_open_profiles_surface_only(kiln):
    kiln.op({"op": "new"})
    kiln.op({"op": "nurbs_curve", "name": "P0", "degree": 1,
             "points": [[0, 0, 0], [1, 0, 0], [2, 0, 0]]})
    kiln.op({"op": "nurbs_curve", "name": "P1", "degree": 1,
             "points": [[0, 0, 1], [1, 0, 1], [2, 0, 1]]})
    r = kiln.op({"op": "loft", "name": "Sheet", "profiles": ["P0", "P1"]})
    assert r["data"]["solid"] is None
    assert "not closed" in r["data"]["no_solid_reason"]
    assert "Sheet" in {s["name"] for s in _describe(kiln)["surfaces"]}
    assert "Sheet" not in {s["name"] for s in _describe(kiln)["solids"]}


def test_loft_via_dsl(kiln):
    _two_circles(kiln)
    kiln.command("loft Pipe C0 C1")
    assert _volume(kiln, "Pipe") == pytest.approx(CYLINDER_R1_H2, rel=0.01)


# --- Sweep -------------------------------------------------------------------


def test_sweep_straight_cylinder_volume(kiln):
    kiln.op({"op": "new"})
    kiln.op({"op": "nurbs_circle", "name": "Prof", "radius": 0.5})
    kiln.op({"op": "nurbs_curve", "name": "Path", "degree": 1,
             "points": [[0, 0, 0], [0, 0, 3]]})
    r = kiln.op({"op": "sweep", "name": "Tube", "profile": "Prof", "path_curve": "Path",
                 "stations": 4})
    assert r["data"]["solid"] == "Tube"
    assert _volume(kiln, "Tube") == pytest.approx(SWEEP_CYLINDER, rel=0.01)
    kiln.op({"op": "solid_check", "solid": "Tube"})


def test_sweep_torus_volume(kiln):
    kiln.op({"op": "new"})
    kiln.op({"op": "nurbs_circle", "name": "Prof", "radius": 0.25})
    # The torus centreline is a circle in the XY plane (the default
    # axis): the profile frames stay perpendicular to it, so the
    # swept tube is a torus about Z.
    kiln.op({"op": "nurbs_circle", "name": "Path", "radius": 1.0})
    r = kiln.op({"op": "sweep", "name": "Torus", "profile": "Prof", "path_curve": "Path",
                 "stations": 32, "nv": 48})
    assert r["data"]["solid"] == "Torus"
    assert _volume(kiln, "Torus") == pytest.approx(TORUS_R1_r025, rel=0.02)
    kiln.op({"op": "solid_check", "solid": "Torus"})


def test_sweep_via_dsl(kiln):
    kiln.op({"op": "new"})
    kiln.command("nurbs_circle Prof radius 0.5")
    kiln.command("nurbs_curve Path degree 1 points 0 0 0 0 0 3")
    kiln.command("sweep Tube Prof Path stations 4")
    assert _volume(kiln, "Tube") == pytest.approx(SWEEP_CYLINDER, rel=0.01)


def test_sweep_refuses_non_planar_profile(kiln):
    kiln.op({"op": "new"})
    kiln.op({"op": "nurbs_curve", "name": "Prof", "degree": 1,
             "points": [[0, 0, 0], [1, 0, 0.5], [1, 1, 0]]})
    kiln.op({"op": "nurbs_curve", "name": "Path", "degree": 1,
             "points": [[0, 0, 0], [0, 0, 3]]})
    with pytest.raises(OpFailed, match="does not lie in the XY plane"):
        kiln.op({"op": "sweep", "name": "Bad", "profile": "Prof", "path_curve": "Path",
                 "stations": 4})


# --- Revolve -----------------------------------------------------------------


def test_revolve_cylinder_volume(kiln):
    kiln.op({"op": "new"})
    kiln.op({"op": "nurbs_curve", "name": "Prof", "degree": 1,
             "points": [[1, 0, 0], [1, 0, 2]]})
    r = kiln.op({"op": "revolve", "name": "Cyl", "profile": "Prof"})
    assert r["data"]["solid"] == "Cyl"
    assert _volume(kiln, "Cyl") == pytest.approx(CYLINDER_R1_H2, rel=0.01)
    kiln.op({"op": "solid_check", "solid": "Cyl"})


def test_revolve_cone_volume_pole_end(kiln):
    kiln.op({"op": "new"})
    kiln.op({"op": "nurbs_curve", "name": "Prof", "degree": 1,
             "points": [[0, 0, 0], [1, 0, 2]]})
    kiln.op({"op": "revolve", "name": "Cone", "profile": "Prof"})
    assert _volume(kiln, "Cone") == pytest.approx(CONE_R1_H2, rel=0.01)
    kiln.op({"op": "solid_check", "solid": "Cone"})


def test_revolve_torus_volume(kiln):
    kiln.op({"op": "new"})
    kiln.op({"op": "nurbs_circle", "name": "Prof", "radius": 0.25,
             "center": [1, 0, 0], "axis": "y"})
    r = kiln.op({"op": "revolve", "name": "Torus", "profile": "Prof"})
    assert r["data"]["solid"] == "Torus"
    assert _volume(kiln, "Torus") == pytest.approx(TORUS_R1_r025, rel=0.01)
    kiln.op({"op": "solid_check", "solid": "Torus"})


def test_revolve_via_dsl(kiln):
    kiln.op({"op": "new"})
    kiln.command("nurbs_curve Prof degree 1 points 1 0 0 1 0 2")
    kiln.command("revolve Cyl Prof")
    assert _volume(kiln, "Cyl") == pytest.approx(CYLINDER_R1_H2, rel=0.01)


def test_revolve_refuses_profile_crossing_axis(kiln):
    kiln.op({"op": "new"})
    kiln.op({"op": "nurbs_curve", "name": "Prof", "degree": 1,
             "points": [[-0.5, 0, 0], [1, 0, 2]]})
    with pytest.raises(OpFailed, match="crosses the axis"):
        kiln.op({"op": "revolve", "name": "Bad", "profile": "Prof"})


def test_revolve_refuses_profile_out_of_plane(kiln):
    kiln.op({"op": "new"})
    kiln.op({"op": "nurbs_curve", "name": "Prof", "degree": 1,
             "points": [[1, 0.5, 0], [1, 0.5, 2]]})
    with pytest.raises(OpFailed, match="does not lie in the XZ plane"):
        kiln.op({"op": "revolve", "name": "Bad", "profile": "Prof"})


# --- Round trips, refusals, determinism --------------------------------------


def test_nurbs_solid_mesh_solid_roundtrip(kiln):
    _two_circles(kiln)
    kiln.op({"op": "loft", "name": "Pipe", "profiles": ["C0", "C1"]})
    v0 = _volume(kiln, "Pipe")
    kiln.op({"op": "solid_tessellate", "solid": "Pipe", "target": "PipeMesh"})
    kiln.op({"op": "solid_from_mesh", "target": "PipeMesh", "name": "Pipe2"})
    v1 = _volume(kiln, "Pipe2")
    assert v1 == pytest.approx(v0, rel=1e-6)
    kiln.op({"op": "solid_check", "solid": "Pipe2"})


def test_nurbs_torus_solid_mesh_roundtrip_and_boolean(kiln):
    # v4.0 slice 12 flipped this test: it pinned the convexity
    # refusal of torus round-trip and boolean. Both now work.
    kiln.op({"op": "new"})
    kiln.op({"op": "nurbs_circle", "name": "Prof", "radius": 0.25,
             "center": [1, 0, 0], "axis": "y"})
    kiln.op({"op": "revolve", "name": "Torus", "profile": "Prof"})
    v0 = _volume(kiln, "Torus")
    kiln.op({"op": "solid_tessellate", "solid": "Torus", "target": "TorusMesh"})
    kiln.op({"op": "solid_from_mesh", "target": "TorusMesh", "name": "Torus2"})
    assert _volume(kiln, "Torus2") == pytest.approx(v0, rel=1e-6)
    kiln.op({"op": "solid_check", "solid": "Torus2"})
    kiln.op({"op": "solid_create", "primitive": "cube", "name": "Box",
             "size": [1, 1, 1]})
    # The unit box sits in the torus hole (tube centreline r=1,
    # tube r=0.25): disjoint, so the union volume is the sum and
    # the intersection is honestly empty.
    kiln.op({"op": "solid_boolean", "mode": "union", "a": "Torus", "b": "Box",
             "name": "U"})
    assert _volume(kiln, "U") == pytest.approx(v0 + 1.0, abs=1e-6)
    kiln.op({"op": "solid_check", "solid": "U"})
    with pytest.raises(OpFailed, match="empty result"):
        kiln.op({"op": "solid_boolean", "mode": "intersect", "a": "Torus",
                 "b": "Box", "name": "Bad"})


def test_loft_cylinder_boolean_at_default_density(kiln):
    # v4.0 slice 12 flipped this test: it pinned the density limit
    # (loft boolean failing at default nu=64/nv=32). The boolean now
    # works at full density, and the volume identity is exact on
    # the tessellated operands: union 6.317225 + intersect 0.955807
    # = loft 6.273032 + box 1.0.
    _two_circles(kiln)
    kiln.op({"op": "loft", "name": "Fine", "profiles": ["C0", "C1"]})
    fine_v = _volume(kiln, "Fine")
    kiln.op({"op": "solid_create", "primitive": "cube", "name": "Box",
             "size": [1, 1, 1], "translation": [0.5, 0, 1.0]})
    kiln.op({"op": "solid_boolean", "mode": "union", "a": "Fine", "b": "Box",
             "name": "U"})
    kiln.op({"op": "solid_boolean", "mode": "intersect", "a": "Fine", "b": "Box",
             "name": "I"})
    assert _volume(kiln, "U") == pytest.approx(6.317225, abs=1e-6)
    assert _volume(kiln, "I") == pytest.approx(0.955807, abs=1e-6)
    assert _volume(kiln, "U") + _volume(kiln, "I") == pytest.approx(
        fine_v + 1.0, abs=1e-6)
    kiln.op({"op": "solid_check", "solid": "U"})
    kiln.op({"op": "solid_check", "solid": "I"})
    kiln.op({"op": "loft", "name": "Coarse", "profiles": ["C0", "C1"],
             "nu": 24, "nv": 2})
    r = kiln.op({"op": "solid_boolean", "mode": "union", "a": "Coarse",
                 "b": "Box", "name": "UC"})
    assert "volume 6.260219" in r["message"]


def test_nurbs_scene_save_load_roundtrip(kiln, tmp_path):
    _two_circles(kiln)
    kiln.op({"op": "loft", "name": "Pipe", "profiles": ["C0", "C1"]})
    v0 = _volume(kiln, "Pipe")
    path = tmp_path / "nurbs.kiln"
    kiln.save(str(path))
    kiln.op({"op": "new"})
    assert _describe(kiln)["solids"] == []
    kiln.open(str(path))
    assert _volume(kiln, "Pipe") == pytest.approx(v0, rel=1e-9)
    curves = {c["name"]: c for c in _describe(kiln)["curves"]}
    assert curves["C0"]["closed"] is True
    assert curves["C0"]["points"] == 9
    surfaces = {s["name"]: s for s in _describe(kiln)["surfaces"]}
    assert surfaces["Pipe"]["degree_u"] == 2


def test_nurbs_determinism_glb(kiln, tmp_path):
    _two_circles(kiln)
    kiln.op({"op": "loft", "name": "Pipe", "profiles": ["C0", "C1"]})
    kiln.op({"op": "nurbs_circle", "name": "Prof", "radius": 0.25})
    kiln.op({"op": "nurbs_curve", "name": "Path", "degree": 1,
             "points": [[0, 0, 0], [0, 0, 3]]})
    kiln.op({"op": "sweep", "name": "Tube", "profile": "Prof", "path_curve": "Path",
             "stations": 4})
    kiln.op({"op": "nurbs_curve", "name": "RProf", "degree": 1,
             "points": [[1, 0, 0], [1, 0, 2]]})
    kiln.op({"op": "revolve", "name": "Cyl", "profile": "RProf"})
    hashes = []
    for i in range(3):
        path = tmp_path / f"nurbs_{i}.glb"
        kiln.export(str(path))
        hashes.append(hashlib.sha256(path.read_bytes()).hexdigest())
    assert hashes[0] == hashes[1] == hashes[2]


def test_nurbs_op_surface_is_502(kiln):
    assert kiln.ping()["ops"] == 1460
    names = kiln.op_names()
    for op in ("nurbs_curve", "nurbs_circle", "nurbs_surface", "nurbs_eval",
               "loft", "sweep", "revolve",
               "sketch_create", "sketch_add", "sketch_constrain",
               "sketch_solve", "sketch_report", "sketch_extrude"):
        assert op in names
