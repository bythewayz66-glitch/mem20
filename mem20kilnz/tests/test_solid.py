"""v2.0 P7 slice 1 — solid kernel foundation.

A real B-Rep solid: faces/edges/vertices with closed, watertight
topology, exact booleans on the polyhedral operands, and a
tessellation bridge to meshes. Every number below was measured
against the engine; none is asserted from the spec.

What "exact" means here, and what it does not: the booleans are
exact on the polyhedral operands — the result's volume is the exact
volume of the boolean of the tessellated inputs, so the volume
identity S1+S2-S1nS2 holds to float rounding. The deviation from
the analytic ideal-curved-primitive volume is pure input
tessellation error, measured separately and shrinking with segment
count. The two must never be confused.

Measured ground truth (segments 32 unless noted):
- Box 2x2x2: volume 8.0 exactly, 6 faces, 8 verts, 12 edges.
- Sphere r=0.5 (size [1,1,1]): volume 0.515243; analytic ideal
  sphere 0.523599, so tessellation error -1.6% at segments 32,
  -0.4% at segments 64 (0.521499).
- Sphere r=1 (size [2,2,2]) segments 32: 4.121944 vs analytic
  4.188790 (-1.6%); segments 64: 4.171992 vs analytic (-0.4%).
- Box-box (unit cubes, B at +0.5 x): union 1.5, intersection 0.5,
  difference 0.5 — exact to 1e-6, all watertight. The union has 12
  faces, not 6: the diagonal T-junction vertices keep each
  rectangular face as 2 triangles, because merging across a
  T-junction-split edge is not implemented. Valid, not minimal.
- Sphere-sphere lens (r=0.5, centres 0.5 apart): 0.159173 at
  segments 32 vs analytic ideal-lens 0.163625 (-2.7%); 0.162497 at
  segments 64 (-0.69%). Converging, not yet at the analytic value.
- Sphere-sphere union: 0.871312, and S1+S2-lens = 0.871313 — the
  identity holds to 1e-6, which is the exactness check that matters
  for the polyhedral operands.
- Cylinder r=0.5 h=2 (size [1,2,1]) segments 32: 1.560723 vs
  analytic 1.570796 (-0.6%). Cylinder minus the unit cube is
  0.780361, exactly half the tessellated cylinder, because the cube
  clips it to |y| <= 0.5 while the disc cross-section fits inside.
- Sphere inside the cylinder: union is the cylinder, 1.560723.
- Tessellation bridge: solid -> mesh -> solid round-trips with
  identical volume — including the lens. (This slice refused
  non-convex meshes by convexity; v4.0 slice 12 removed that
  limit — a torus mesh now round-trips, tested in
  test_manufacture_kernel.py.)
- Determinism: the same boolean scene exported to GLB 3x is
  byte-identical each time.
"""
from __future__ import annotations

import hashlib
import json
import math
import re
from pathlib import Path

import pytest

from mem20kilnz.errors import OpFailed

ANALYTIC_SPHERE_R1 = 4.0 / 3.0 * math.pi
ANALYTIC_LENS = 2 * math.pi * 0.25**2 * (0.5 - 0.25 / 3.0)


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


def _two_unit_cubes(kiln) -> None:
    kiln.op({"op": "new"})
    kiln.op({"op": "solid_create", "primitive": "cube", "name": "A", "size": [1, 1, 1]})
    kiln.op({"op": "solid_create", "primitive": "cube", "name": "B",
             "size": [1, 1, 1], "translation": [0.5, 0, 0]})


def _two_spheres(kiln, segments: int = 32) -> None:
    kiln.op({"op": "new"})
    kiln.op({"op": "solid_create", "primitive": "sphere", "name": "S1",
             "size": [1, 1, 1], "segments": segments})
    kiln.op({"op": "solid_create", "primitive": "sphere", "name": "S2",
             "size": [1, 1, 1], "segments": segments, "translation": [0.5, 0, 0]})


def test_solid_create_box_volume_faces_edges(kiln):
    kiln.op({"op": "new"})
    kiln.op({"op": "solid_create", "primitive": "cube", "name": "Box",
             "size": [2, 2, 2]})
    assert _volume(kiln, "Box") == pytest.approx(8.0, abs=1e-6)
    solids = _describe_solids(kiln)
    box = solids["Box"]
    assert box["faces"] == 6
    assert box["verts"] == 8
    assert box["edges"] == 12
    assert box["watertight"] is True
    assert box["volume"] == pytest.approx(8.0, abs=1e-6)
    _check(kiln, "Box")


def test_solid_create_sphere_volume_converges(kiln):
    kiln.op({"op": "new"})
    kiln.op({"op": "solid_create", "primitive": "sphere", "name": "Ball",
             "size": [2, 2, 2], "segments": 32})
    v32 = _volume(kiln, "Ball")
    assert v32 == pytest.approx(ANALYTIC_SPHERE_R1, rel=0.02)
    kiln.op({"op": "solid_create", "primitive": "sphere", "name": "Ball64",
             "size": [2, 2, 2], "segments": 64})
    v64 = _volume(kiln, "Ball64")
    assert v64 == pytest.approx(ANALYTIC_SPHERE_R1, rel=0.01)
    # Finer tessellation is closer to the analytic ideal.
    assert abs(v64 - ANALYTIC_SPHERE_R1) < abs(v32 - ANALYTIC_SPHERE_R1)
    _check(kiln, "Ball")
    _check(kiln, "Ball64")


def test_box_boolean_volumes_exact(kiln):
    _two_unit_cubes(kiln)
    kiln.op({"op": "solid_boolean", "mode": "union", "a": "A", "b": "B", "name": "U"})
    kiln.op({"op": "solid_boolean", "mode": "intersect", "a": "A", "b": "B", "name": "I"})
    kiln.op({"op": "solid_boolean", "mode": "difference", "a": "A", "b": "B", "name": "D"})
    assert _volume(kiln, "U") == pytest.approx(1.5, abs=1e-6)
    assert _volume(kiln, "I") == pytest.approx(0.5, abs=1e-6)
    assert _volume(kiln, "D") == pytest.approx(0.5, abs=1e-6)
    for name in ("U", "I", "D"):
        _check(kiln, name)
    solids = _describe_solids(kiln)
    assert solids["U"]["faces"] == 12
    assert solids["I"]["faces"] == 6
    assert solids["D"]["faces"] == 6
    assert all(solids[n]["watertight"] for n in ("U", "I", "D"))


def test_sphere_inside_box_intersection_is_sphere(kiln):
    kiln.op({"op": "new"})
    kiln.op({"op": "solid_create", "primitive": "cube", "name": "Box",
             "size": [1, 1, 1]})
    kiln.op({"op": "solid_create", "primitive": "sphere", "name": "Ball",
             "size": [1, 1, 1], "segments": 32})
    sphere_v = _volume(kiln, "Ball")
    kiln.op({"op": "solid_boolean", "mode": "intersect", "a": "Box", "b": "Ball",
             "name": "In"})
    assert _volume(kiln, "In") == pytest.approx(sphere_v, abs=1e-6)
    _check(kiln, "In")


def test_sphere_sphere_lens_converges_to_analytic(kiln):
    _two_spheres(kiln, segments=32)
    kiln.op({"op": "solid_boolean", "mode": "intersect", "a": "S1", "b": "S2",
             "name": "Lens"})
    v32 = _volume(kiln, "Lens")
    assert v32 == pytest.approx(ANALYTIC_LENS, rel=0.03)
    _check(kiln, "Lens")
    _two_spheres(kiln, segments=64)
    kiln.op({"op": "solid_boolean", "mode": "intersect", "a": "S1", "b": "S2",
             "name": "Lens64"})
    v64 = _volume(kiln, "Lens64")
    assert v64 == pytest.approx(ANALYTIC_LENS, rel=0.01)
    assert abs(v64 - ANALYTIC_LENS) < abs(v32 - ANALYTIC_LENS)
    _check(kiln, "Lens64")


def test_sphere_sphere_union_volume_identity(kiln):
    _two_spheres(kiln, segments=32)
    s1 = _volume(kiln, "S1")
    s2 = _volume(kiln, "S2")
    kiln.op({"op": "solid_boolean", "mode": "intersect", "a": "S1", "b": "S2",
             "name": "Lens"})
    lens = _volume(kiln, "Lens")
    kiln.op({"op": "solid_boolean", "mode": "union", "a": "S1", "b": "S2",
             "name": "Union"})
    union = _volume(kiln, "Union")
    # Exactness on the polyhedral operands: the identity holds to
    # float rounding, independent of the analytic ideal.
    assert union == pytest.approx(s1 + s2 - lens, abs=1e-4)
    _check(kiln, "Union")


def test_cylinder_difference_and_sphere_in_cylinder(kiln):
    kiln.op({"op": "new"})
    kiln.op({"op": "solid_create", "primitive": "cylinder", "name": "Cyl",
             "size": [1, 2, 1], "segments": 32})
    cyl_v = _volume(kiln, "Cyl")
    assert cyl_v == pytest.approx(math.pi * 0.25 * 2, rel=0.01)
    kiln.op({"op": "solid_create", "primitive": "cube", "name": "Box",
             "size": [1, 1, 1]})
    kiln.op({"op": "solid_boolean", "mode": "difference", "a": "Cyl", "b": "Box",
             "name": "Half"})
    # The cube clips the cylinder to |y| <= 0.5; the disc fits inside,
    # so the difference is exactly half the tessellated cylinder.
    assert _volume(kiln, "Half") == pytest.approx(cyl_v / 2, abs=1e-6)
    _check(kiln, "Half")
    kiln.op({"op": "solid_create", "primitive": "sphere", "name": "Ball",
             "size": [1, 1, 1], "segments": 32})
    kiln.op({"op": "solid_boolean", "mode": "union", "a": "Ball", "b": "Cyl",
             "name": "SC"})
    assert _volume(kiln, "SC") == pytest.approx(cyl_v, abs=1e-6)
    _check(kiln, "SC")


def test_tessellation_bridge_round_trip(kiln):
    kiln.op({"op": "new"})
    kiln.op({"op": "solid_create", "primitive": "sphere", "name": "Ball",
             "size": [1, 1, 1], "segments": 32})
    solid_v = _volume(kiln, "Ball")
    msg = kiln.op({"op": "solid_tessellate", "solid": "Ball",
                   "target": "BallMesh"})["message"]
    m = re.search(r"([0-9]+) triangles, volume ([0-9.]+)", msg)
    assert m, msg
    mesh_v = float(m.group(2))
    assert mesh_v == pytest.approx(solid_v, abs=1e-6)
    kiln.op({"op": "solid_from_mesh", "target": "BallMesh", "name": "BallSolid"})
    assert _volume(kiln, "BallSolid") == pytest.approx(solid_v, abs=1e-6)
    _check(kiln, "BallSolid")


def test_lens_mesh_to_solid_round_trips(kiln):
    # The lens round-trips mesh->solid with identical volume.
    # (Non-convex meshes round-trip too since v4.0 slice 12; the
    # torus case is in test_manufacture_kernel.py.)
    _two_spheres(kiln, segments=32)
    kiln.op({"op": "solid_boolean", "mode": "intersect", "a": "S1", "b": "S2",
             "name": "Lens"})
    lens_v = _volume(kiln, "Lens")
    kiln.op({"op": "solid_tessellate", "solid": "Lens", "target": "LensMesh"})
    kiln.op({"op": "solid_from_mesh", "target": "LensMesh", "name": "LensSolid"})
    assert _volume(kiln, "LensSolid") == pytest.approx(lens_v, abs=1e-6)
    _check(kiln, "LensSolid")


def test_solid_refusals(kiln):
    kiln.op({"op": "new"})
    # Torus solids are accepted since v4.0 slice 12 (manufacture-
    # grade kernel); a plane still encloses no volume.
    kiln.op({"op": "solid_create", "primitive": "torus", "name": "T"})
    _check(kiln, "T")
    with pytest.raises(OpFailed, match="encloses no volume"):
        kiln.op({"op": "solid_create", "primitive": "plane", "name": "P"})
    kiln.op({"op": "solid_create", "primitive": "cube", "name": "A", "size": [1, 1, 1]})
    with pytest.raises(OpFailed, match="already exists"):
        kiln.op({"op": "solid_create", "primitive": "cube", "name": "A",
                 "size": [1, 1, 1]})
    kiln.op({"op": "solid_create", "primitive": "cube", "name": "F",
             "size": [1, 1, 1], "translation": [5, 0, 0]})
    with pytest.raises(OpFailed, match="empty result"):
        kiln.op({"op": "solid_boolean", "mode": "intersect", "a": "A", "b": "F",
                 "name": "X"})
    with pytest.raises(OpFailed, match="same solid"):
        kiln.op({"op": "solid_boolean", "mode": "union", "a": "A", "b": "A",
                 "name": "Y"})
    with pytest.raises(OpFailed, match="unknown mode"):
        kiln.op({"op": "solid_boolean", "mode": "xor", "a": "A", "b": "F",
                 "name": "Z"})
    with pytest.raises(OpFailed, match="no solid"):
        kiln.op({"op": "solid_volume", "solid": "Nope"})


def test_solid_from_mesh_accepts_torus(kiln):
    # v4.0 slice 12: solid_from_mesh accepts any closed mesh, convex
    # or not. (This test pinned the convexity refusal in P7 slice 1.)
    kiln.op({"op": "new"})
    kiln.op({"op": "create", "primitive": "torus", "name": "Torus"})
    kiln.op({"op": "solid_from_mesh", "target": "Torus", "name": "TorusSolid"})
    _check(kiln, "TorusSolid")
    assert _volume(kiln, "TorusSolid") > 0


def test_solid_boolean_determinism_glb(kiln, tmp_path):
    _two_spheres(kiln, segments=32)
    kiln.op({"op": "solid_boolean", "mode": "intersect", "a": "S1", "b": "S2",
             "name": "Lens"})
    kiln.op({"op": "solid_tessellate", "solid": "Lens", "target": "LensMesh"})
    hashes = []
    for i in range(3):
        path = tmp_path / f"lens_{i}.glb"
        kiln.export(str(path))
        hashes.append(hashlib.sha256(path.read_bytes()).hexdigest())
    assert hashes[0] == hashes[1] == hashes[2]
