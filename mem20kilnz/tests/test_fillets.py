"""v2.0 P7 slice 3 — fillets + solid_check hardening.

A real fillet op: `solid_fillet` rounds a selected edge (or all edges
of a solid) at a given radius, replacing the edge with a tangent
cylindrical surface and producing a valid closed solid. Two
constructions:

- All edges: the solid is eroded by r (each face plane moved inward
  by r), then the boundary of the Minkowski sum of the eroded solid
  with a ball of radius r is built — flat faces, cylindrical strips
  along the eroded edges (slerp between the face normals), and
  spherical patches over the eroded vertices (gnomonic projection +
  slerp subdivision). Works for any convex solid.
- One edge: the two adjacent faces are trimmed back to their tangent
  lines, a cylindrical strip is inserted, and the end face at each
  end has its corner replaced by the arc chain. Works for an edge
  whose ends are simple extruded vertices (exactly three faces meet,
  the third perpendicular to the edge). Anything else is refused
  with the reason named, never built wrong.

Analytic volumes (r = 0.1, segments 16 unless noted). A filleted box
a x b x c is the eroded box (a-2r)(b-2r)(c-2r), plus the six face
slabs 2r[(a-2r)(b-2r) + (a-2r)(c-2r) + (b-2r)(c-2r)], plus the twelve
quarter-cylinder edges pi r^2 [(a-2r)+(b-2r)+(c-2r)], plus the eight
octant-sphere corners (4/3) pi r^3. A single-edge fillet on a box
removes L r^2 (1 - pi/4) for an edge of length L (a 90-degree
dihedral). The faceted round surfaces sit slightly below the analytic
ideal and converge with segment count; the measured values below are
what the engine produced, not what the spec says it should.

Measured ground truth (radius 0.1):
- Unit cube, all edges, segments 16: 0.975442 vs analytic 0.975587
  (-0.015%); segments 8: 0.975010 (-0.059%). The error shrinks with
  segments. 2246 faces, 1224 verts, 3468 edges, watertight.
- Box 2x1x1, all edges, segments 16: 1.966808 vs analytic 1.967003
  (-0.010%). Same face/vert counts as the cube (the construction is
  topological, not size-dependent).
- Unit cube, one edge (0-1), segments 16: 0.997841 vs analytic
  0.997854 (-0.0013%); segments 8: 0.997804. 22 faces, 60 edges.
- Refusals, all named: radius too large for all edges (the solid
  erodes to fewer than 4 faces); radius too large for one edge (the
  tangent point would pass the next vertex); vertices that share no
  edge; an unknown edges mode; a non-convex input (an L-shaped
  difference); a curved rim (a cone's base edge, whose tangent point
  does not lie on a straight side edge).
- solid_check hardening: a mixed-orientation mesh — one face wound
  inward, global volume still positive — now FAILS solid_check with
  "wound inward". This is the slice-2 cap-winding bug class: in
  slice 2 a cap fan wound inward made a revolve cylinder measure
  2.091 instead of 2*pi = 6.283, and solid_check did not catch it
  because it only checked global volume > 0. The regression test
  below is exactly that case, exercised at both boundaries where a
  mixed-winding solid can enter: scene load (the solid is dropped)
  and solid_from_mesh (refused with the winding reason).
"""
from __future__ import annotations

import hashlib
import json
import math
import re
from pathlib import Path

import pytest

from mem20kilnz.errors import OpFailed


def _volume(kiln, name: str) -> float:
    msg = kiln.op({"op": "solid_volume", "solid": name})["message"]
    m = re.search(r"volume ([0-9.]+)", msg)
    assert m, msg
    return float(m.group(1))


def _check(kiln, name: str) -> None:
    kiln.op({"op": "solid_check", "solid": name})


def _describe_solids(kiln) -> dict[str, dict]:
    msg = kiln.op({"op": "describe"})["message"]
    scene = json.loads(msg)
    return {s["name"]: s for s in scene["solids"]}


def _filleted_box_volume(a: float, b: float, c: float, r: float) -> float:
    """Analytic volume of a box a x b x c with all edges filleted at r."""
    core = (a - 2 * r) * (b - 2 * r) * (c - 2 * r)
    slabs = 2 * r * ((a - 2 * r) * (b - 2 * r) + (a - 2 * r) * (c - 2 * r) +
                     (b - 2 * r) * (c - 2 * r))
    edges = math.pi * r * r * ((a - 2 * r) + (b - 2 * r) + (c - 2 * r))
    corners = 4.0 / 3.0 * math.pi * r**3
    return core + slabs + edges + corners


def _unit_cube(kiln) -> None:
    kiln.op({"op": "new"})
    kiln.op({"op": "solid_create", "primitive": "cube", "name": "Box",
             "size": [1, 1, 1]})


# --- All-edges fillet ---------------------------------------------------------


def test_fillet_all_unit_cube_volume(kiln):
    _unit_cube(kiln)
    kiln.op({"op": "solid_fillet", "solid": "Box", "radius": 0.1,
             "segments": 16})
    assert _volume(kiln, "Box_fillet") == pytest.approx(
        _filleted_box_volume(1, 1, 1, 0.1), abs=1e-3)
    _check(kiln, "Box_fillet")
    solids = _describe_solids(kiln)
    f = solids["Box_fillet"]
    assert f["faces"] == 2246
    assert f["verts"] == 1224
    assert f["edges"] == 3468
    assert f["watertight"] is True
    # Between the unfilleted box and the analytic filleted volume.
    assert 0.975 < f["volume"] < 1.0


def test_fillet_all_2x1x1_volume(kiln):
    kiln.op({"op": "new"})
    kiln.op({"op": "solid_create", "primitive": "cube", "name": "Box",
             "size": [2, 1, 1]})
    kiln.op({"op": "solid_fillet", "solid": "Box", "radius": 0.1,
             "segments": 16})
    assert _volume(kiln, "Box_fillet") == pytest.approx(
        _filleted_box_volume(2, 1, 1, 0.1), abs=1e-3)
    _check(kiln, "Box_fillet")


def test_fillet_all_converges_with_segments(kiln):
    _unit_cube(kiln)
    analytic = _filleted_box_volume(1, 1, 1, 0.1)
    kiln.op({"op": "solid_fillet", "solid": "Box", "radius": 0.1,
             "segments": 8, "result": "F8"})
    v8 = _volume(kiln, "F8")
    kiln.op({"op": "solid_fillet", "solid": "Box", "radius": 0.1,
             "segments": 16, "result": "F16"})
    v16 = _volume(kiln, "F16")
    # Facets sit below the analytic ideal and converge upward.
    assert v8 < v16 < analytic
    assert abs(v16 - analytic) < abs(v8 - analytic)
    _check(kiln, "F8")
    _check(kiln, "F16")


# --- Single-edge fillet -------------------------------------------------------


def test_fillet_edge_unit_cube_volume(kiln):
    # Cube verts: 0 (-.5,-.5,-.5), 1 (.5,-.5,-.5); edge 0-1 is the
    # bottom front edge, length 1, shared by the -z and -y faces.
    _unit_cube(kiln)
    kiln.op({"op": "solid_fillet", "solid": "Box", "radius": 0.1,
             "edges": "edge", "edge": [0, 1], "segments": 16})
    analytic = 1.0 - 1.0 * 0.1**2 * (1 - math.pi / 4)
    assert _volume(kiln, "Box_fillet") == pytest.approx(analytic, abs=1e-3)
    _check(kiln, "Box_fillet")
    solids = _describe_solids(kiln)
    f = solids["Box_fillet"]
    assert f["faces"] == 22
    assert f["edges"] == 60
    assert f["watertight"] is True


def test_fillet_edge_converges_with_segments(kiln):
    _unit_cube(kiln)
    analytic = 1.0 - 1.0 * 0.1**2 * (1 - math.pi / 4)
    kiln.op({"op": "solid_fillet", "solid": "Box", "radius": 0.1,
             "edges": "edge", "edge": [0, 1], "segments": 8, "result": "E8"})
    v8 = _volume(kiln, "E8")
    kiln.op({"op": "solid_fillet", "solid": "Box", "radius": 0.1,
             "edges": "edge", "edge": [0, 1], "segments": 16, "result": "E16"})
    v16 = _volume(kiln, "E16")
    assert v8 < v16 < analytic
    assert abs(v16 - analytic) < abs(v8 - analytic)


def test_fillet_edge_via_dsl(kiln):
    _unit_cube(kiln)
    kiln.command("solid_fillet Box 0.1 all segments 16")
    assert _volume(kiln, "Box_fillet") == pytest.approx(
        _filleted_box_volume(1, 1, 1, 0.1), abs=1e-3)
    kiln.command("solid_fillet Box 0.1 edge 0 1 result EdgeFillet")
    assert _volume(kiln, "EdgeFillet") == pytest.approx(
        1.0 - 0.1**2 * (1 - math.pi / 4), abs=1e-3)


# --- Refusals -----------------------------------------------------------------


def test_fillet_refusals(kiln):
    _unit_cube(kiln)
    with pytest.raises(OpFailed, match="too large"):
        kiln.op({"op": "solid_fillet", "solid": "Box", "radius": 0.6})
    with pytest.raises(OpFailed, match="radius must be a positive"):
        kiln.op({"op": "solid_fillet", "solid": "Box", "radius": 0})
    with pytest.raises(OpFailed, match="do not share exactly one edge"):
        kiln.op({"op": "solid_fillet", "solid": "Box", "radius": 0.1,
                 "edges": "edge", "edge": [0, 6]})
    with pytest.raises(OpFailed, match="do not share exactly one edge"):
        kiln.op({"op": "solid_fillet", "solid": "Box", "radius": 0.1,
                 "edges": "edge", "edge": [0, 2]})
    with pytest.raises(OpFailed, match="unknown edges mode"):
        kiln.op({"op": "solid_fillet", "solid": "Box", "radius": 0.1,
                 "edges": "round"})
    with pytest.raises(OpFailed, match="tangent point would pass"):
        kiln.op({"op": "solid_fillet", "solid": "Box", "radius": 1.5,
                 "edges": "edge", "edge": [0, 1]})
    with pytest.raises(OpFailed, match="no solid"):
        kiln.op({"op": "solid_fillet", "solid": "Nope", "radius": 0.1})


def test_fillet_refuses_nonconvex_input(kiln):
    kiln.op({"op": "new"})
    kiln.op({"op": "solid_create", "primitive": "cube", "name": "A",
             "size": [2, 2, 2]})
    kiln.op({"op": "solid_create", "primitive": "cube", "name": "B",
             "size": [2, 2, 2], "translation": [1, 1, 0]})
    kiln.op({"op": "solid_boolean", "mode": "difference", "a": "A", "b": "B",
             "name": "L"})
    assert _volume(kiln, "L") == pytest.approx(6.0, abs=1e-6)
    with pytest.raises(OpFailed, match="not convex"):
        kiln.op({"op": "solid_fillet", "solid": "L", "radius": 0.1})


def test_fillet_refuses_curved_rim(kiln):
    kiln.op({"op": "new"})
    kiln.op({"op": "solid_create", "primitive": "cone", "name": "Cone",
             "size": [1, 2, 1], "segments": 24})
    # Base rim edge (verts 2, 3 in the saved order): the tangent
    # point does not lie on a straight side edge of the side face,
    # so the fillet cannot be closed at the ends.
    with pytest.raises(OpFailed, match="straight side edge"):
        kiln.op({"op": "solid_fillet", "solid": "Cone", "radius": 0.05,
                 "edges": "edge", "edge": [2, 3]})


# --- solid_check hardening: mixed winding --------------------------------------
#
# A cube with one face wound inward still has positive global volume
# (its neighbours dominate the sum) and a watertight edge map, so the
# old solid_check passed it. The hardened check fails it with
# "wound inward", via the edge-direction consistency test. Exercised
# at both boundaries where such a solid can enter: scene load and
# solid_from_mesh.


def test_solid_check_rejects_mixed_winding_on_load(kiln, tmp_path):
    _unit_cube(kiln)
    clean = tmp_path / "clean.json"
    kiln.save(str(clean))
    flipped = tmp_path / "flipped.json"
    data = json.loads(clean.read_text())
    assert data["solids"][0]["faces"][0] == [3, 2, 6, 7]
    data["solids"][0]["faces"][0] = list(reversed(data["solids"][0]["faces"][0]))
    flipped.write_text(json.dumps(data))
    kiln.op({"op": "new"})
    kiln.open(str(flipped))
    assert _describe_solids(kiln) == {}
    # Positive control: the unflipped file loads fine.
    kiln.op({"op": "new"})
    kiln.open(str(clean))
    assert list(_describe_solids(kiln)) == ["Box"]
    _check(kiln, "Box")


def test_solid_check_rejects_mixed_winding_mesh(kiln, tmp_path):
    kiln.op({"op": "new"})
    kiln.op({"op": "create", "primitive": "cube", "name": "MeshBox",
             "size": [1, 1, 1]})
    clean = tmp_path / "clean.json"
    kiln.save(str(clean))
    flipped = tmp_path / "flipped.json"
    data = json.loads(clean.read_text())
    assert data["meshes"][0]["faces"][0] == [3, 2, 6, 7]
    data["meshes"][0]["faces"][0] = list(reversed(data["meshes"][0]["faces"][0]))
    flipped.write_text(json.dumps(data))
    kiln.op({"op": "new"})
    kiln.open(str(flipped))
    with pytest.raises(OpFailed, match="wound inward"):
        kiln.op({"op": "solid_from_mesh", "target": "MeshBox",
                 "name": "Flipped"})


# --- Determinism ----------------------------------------------------------------


def test_fillet_determinism_glb(kiln, tmp_path):
    _unit_cube(kiln)
    kiln.op({"op": "solid_fillet", "solid": "Box", "radius": 0.1,
             "segments": 16})
    kiln.op({"op": "solid_tessellate", "solid": "Box_fillet",
             "target": "FilletMesh"})
    hashes = []
    for i in range(3):
        path = tmp_path / f"fillet_{i}.glb"
        kiln.export(str(path))
        hashes.append(hashlib.sha256(path.read_bytes()).hexdigest())
    assert hashes[0] == hashes[1] == hashes[2]
