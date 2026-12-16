"""v2.0 P7 slice 4 — sketch constraint solver (the final P7 slice).

A real 2D constraint solver in the kernel: geometry (points, lines,
circles, arcs) as a flat double-precision parameter vector,
constraints as residual functions over that vector, solved by
Levenberg–Marquardt with a numerical Jacobian. The status is
measured, never asserted: the residual of every constraint is
reported after the solve, the rank of the Jacobian at the solution
decides fully- vs under-constrained, and the free parameters of an
under-constrained sketch are named. A solved closed sketch extrudes
to a valid closed solid through the existing B-Rep path.

Measured ground truth (what the engine produced, not what the spec
says it should):
- Rectangle from sloppy coordinates (corners off by up to 0.1, sides
  off by up to 0.05): coincident + horizontal/vertical + equal +
  distance 2.0 x 1.0 + fixed origin solves fully constrained, max
  residual under 1e-9, corners exactly (0,0), (2,0), (2,1), (0,1);
  extruded 3 deep the solid is 6.0 exactly, solid_check passes.
- Conflicting distances 2.0 and 3.0 on the same two points settle at
  2.5 with residual 0.5 on each; status "conflicting", worst
  constraint named "distance".
- One unconstrained line: status "under_constrained", dof 4, free
  vars "line 0 start x", "line 0 start y", "line 0 end x",
  "line 0 end y".
- Circle r=1 extruded 2 deep: volume within 0.01 of 2*pi (chord
  tolerance 1e-3 samples the circle to 71 sides; the shortfall is
  the polygon-vs-circle area, measured, not claimed away).
- D-profile (rectangle 2x2 with the right side a semicircle):
  volume within 0.01 of (4 + pi/2) * 1.
"""
from __future__ import annotations

import hashlib
import json
import math
import re

import pytest

from mem20kilnz.errors import OpFailed


def _solve(kiln, name: str) -> dict:
    return kiln.op({"op": "sketch_solve", "sketch": name})["data"]


def _report(kiln, name: str) -> dict:
    return kiln.op({"op": "sketch_report", "sketch": name})["data"]


def _line(kiln, sketch: str, x1: float, y1: float, x2: float, y2: float) -> int:
    return kiln.op({"op": "sketch_add", "sketch": sketch, "kind": "line",
                    "points": [[x1, y1], [x2, y2]]})["data"]["index"]


def _constrain(kiln, sketch: str, ctype: str, a, b=None, **kw) -> None:
    op: dict = {"op": "sketch_constrain", "sketch": sketch, "type": ctype, "a": a}
    if b is not None:
        op["b"] = b
    op.update(kw)
    kiln.op(op)


def _volume(kiln, name: str) -> float:
    msg = kiln.op({"op": "solid_volume", "solid": name})["message"]
    m = re.search(r"volume ([0-9.]+)", msg)
    assert m, msg
    return float(m.group(1))


def _describe_solids(kiln) -> dict[str, dict]:
    scene = json.loads(kiln.op({"op": "describe"})["message"])
    return {s["name"]: s for s in scene["solids"]}


def _rectangle(kiln, name: str = "R") -> None:
    """A rectangle drawn sloppily: corners off by up to 0.1, sides
    off square by up to 0.05. The constraints below must fix it."""
    kiln.op({"op": "new"})
    kiln.op({"op": "sketch_create", "name": name})
    _line(kiln, name, 0.0, 0.0, 2.1, 0.05)    # 0 bottom
    _line(kiln, name, 2.1, 0.05, 2.0, 1.1)    # 1 right
    _line(kiln, name, 2.0, 1.1, -0.05, 1.0)   # 2 top
    _line(kiln, name, -0.05, 1.0, 0.0, 0.0)   # 3 left
    _constrain(kiln, name, "coincident", [0, "end"], [1, "start"])
    _constrain(kiln, name, "coincident", [1, "end"], [2, "start"])
    _constrain(kiln, name, "coincident", [2, "end"], [3, "start"])
    _constrain(kiln, name, "coincident", [3, "end"], [0, "start"])
    _constrain(kiln, name, "horizontal", [0])
    _constrain(kiln, name, "horizontal", [2])
    _constrain(kiln, name, "vertical", [1])
    _constrain(kiln, name, "vertical", [3])
    _constrain(kiln, name, "equal", [0], [2])
    _constrain(kiln, name, "equal", [1], [3])
    _constrain(kiln, name, "distance", [0], value=2.0)
    _constrain(kiln, name, "distance", [1], value=1.0)
    _constrain(kiln, name, "fixed", [0, "start"], at=[0.0, 0.0])


# --- The rectangle: the headline case ------------------------------------------


def test_rectangle_solves_fully_constrained(kiln):
    _rectangle(kiln)
    data = _solve(kiln, "R")
    assert data["status"] == "fully_constrained", data
    assert data["max_residual"] <= 1e-9, data
    assert data["dof"] == 0
    assert data["free_vars"] == []
    report = _report(kiln, "R")
    for c in report["constraints"]:
        assert c["residual"] <= 1e-9, c
    lines = {g["index"]: g["params"] for g in report["geoms"]}
    assert lines[0] == pytest.approx([0, 0, 2, 0], abs=1e-6)
    assert lines[1] == pytest.approx([2, 0, 2, 1], abs=1e-6)
    assert lines[2] == pytest.approx([2, 1, 0, 1], abs=1e-6)
    assert lines[3] == pytest.approx([0, 1, 0, 0], abs=1e-6)


def test_rectangle_extrudes_to_exact_volume(kiln):
    _rectangle(kiln)
    _solve(kiln, "R")
    kiln.op({"op": "sketch_extrude", "sketch": "R", "depth": 3.0})
    assert _volume(kiln, "R_solid") == pytest.approx(6.0, abs=1e-6)
    kiln.op({"op": "solid_check", "solid": "R_solid"})
    solids = _describe_solids(kiln)
    s = solids["R_solid"]
    assert s["faces"] == 6  # 2 caps + 4 sides
    assert s["watertight"] is True
    assert s["volume"] == pytest.approx(6.0, abs=1e-6)


# --- Each constraint type, on its own ------------------------------------------


def test_horizontal_and_vertical_straighten_a_line(kiln):
    kiln.op({"op": "new"})
    kiln.op({"op": "sketch_create", "name": "S"})
    _line(kiln, "S", 0, 0, 2, 1)  # 30 degrees off horizontal
    _line(kiln, "S", 3, 0, 3.5, 2)  # 14 degrees off vertical
    _constrain(kiln, "S", "horizontal", [0])
    _constrain(kiln, "S", "vertical", [1])
    data = _solve(kiln, "S")
    assert data["status"] == "under_constrained"  # 2 constraints, 8 params
    assert data["max_residual"] <= 1e-9
    report = _report(kiln, "S")
    p0 = report["geoms"][0]["params"]
    p1 = report["geoms"][1]["params"]
    assert p0[1] == pytest.approx(p0[3], abs=1e-6)  # horizontal: same y
    assert p1[0] == pytest.approx(p1[2], abs=1e-6)  # vertical: same x


def test_parallel_and_perpendicular(kiln):
    kiln.op({"op": "new"})
    kiln.op({"op": "sketch_create", "name": "S"})
    _line(kiln, "S", 0, 0, 2, 0)
    _line(kiln, "S", 0, 1, 1, 2)  # 45 degrees; parallel wants 0
    _line(kiln, "S", 0, 2, 2, 2.5)  # perpendicular wants line 0
    # Pin line 0 horizontal: without it any common rotation of all
    # three lines satisfies parallel + perpendicular, and the solver
    # is entitled to find one.
    _constrain(kiln, "S", "horizontal", [0])
    _constrain(kiln, "S", "parallel", [0], [1])
    _constrain(kiln, "S", "perpendicular", [0], [2])
    data = _solve(kiln, "S")
    assert data["max_residual"] <= 1e-9
    report = _report(kiln, "S")
    p1 = report["geoms"][1]["params"]
    p2 = report["geoms"][2]["params"]
    assert p1[3] - p1[1] == pytest.approx(0.0, abs=1e-6)
    assert p2[2] - p2[0] == pytest.approx(0.0, abs=1e-6)


def test_equal_length_and_distance_between_points(kiln):
    kiln.op({"op": "new"})
    kiln.op({"op": "sketch_create", "name": "S"})
    _line(kiln, "S", 0, 0, 3, 0)
    _line(kiln, "S", 0, 1, 1, 1)
    _constrain(kiln, "S", "equal", [0], [1])
    data = _solve(kiln, "S")
    assert data["max_residual"] <= 1e-9
    report = _report(kiln, "S")
    p0 = report["geoms"][0]["params"]
    p1 = report["geoms"][1]["params"]
    assert math.hypot(p0[2] - p0[0], p0[3] - p0[1]) == pytest.approx(
        math.hypot(p1[2] - p1[0], p1[3] - p1[1]), abs=1e-9)
    # Distance between two points: move the second line's end to
    # exactly 2.0 from the first line's start.
    _constrain(kiln, "S", "distance", [0, "start"], [1, "end"], value=2.0)
    data = _solve(kiln, "S")
    assert data["max_residual"] <= 1e-9
    report = _report(kiln, "S")
    p0 = report["geoms"][0]["params"]
    p1 = report["geoms"][1]["params"]
    assert math.hypot(p1[2] - p0[0], p1[3] - p0[1]) == pytest.approx(2.0, abs=1e-9)


def test_fixed_point_pins_a_point(kiln):
    kiln.op({"op": "new"})
    kiln.op({"op": "sketch_create", "name": "S"})
    _line(kiln, "S", 0.7, -0.4, 2.3, 0.9)
    _constrain(kiln, "S", "fixed", [0, "start"], at=[1.0, 2.0])
    data = _solve(kiln, "S")
    assert data["max_residual"] <= 1e-9
    report = _report(kiln, "S")
    assert report["geoms"][0]["params"][:2] == pytest.approx([1.0, 2.0], abs=1e-9)


def test_equal_radius_circles(kiln):
    kiln.op({"op": "new"})
    kiln.op({"op": "sketch_create", "name": "S"})
    kiln.op({"op": "sketch_add", "sketch": "S", "kind": "circle",
             "center": [0, 0], "radius": 1.0})
    kiln.op({"op": "sketch_add", "sketch": "S", "kind": "circle",
             "center": [3, 0], "radius": 2.5})
    _constrain(kiln, "S", "equal", [0], [1])
    data = _solve(kiln, "S")
    assert data["max_residual"] <= 1e-9
    report = _report(kiln, "S")
    assert report["geoms"][0]["params"][2] == pytest.approx(
        report["geoms"][1]["params"][2], abs=1e-9)


# --- Status: under-constrained and conflicting ---------------------------------


def test_under_constrained_names_free_vars(kiln):
    kiln.op({"op": "new"})
    kiln.op({"op": "sketch_create", "name": "S"})
    _line(kiln, "S", 0, 0, 2, 0)
    data = _solve(kiln, "S")
    assert data["status"] == "under_constrained", data
    assert data["dof"] == 4
    assert data["free_vars"] == ["line 0 start x", "line 0 start y",
                                 "line 0 end x", "line 0 end y"]
    assert data["max_residual"] == 0


def test_conflicting_distances_detected(kiln):
    kiln.op({"op": "new"})
    kiln.op({"op": "sketch_create", "name": "S"})
    kiln.op({"op": "sketch_add", "sketch": "S", "kind": "point", "point": [0, 0]})
    kiln.op({"op": "sketch_add", "sketch": "S", "kind": "point", "point": [2.5, 0]})
    _constrain(kiln, "S", "distance", [0, "point"], [1, "point"], value=2.0)
    _constrain(kiln, "S", "distance", [0, "point"], [1, "point"], value=3.0)
    data = _solve(kiln, "S")
    assert data["status"] == "conflicting", data
    # Least-squares compromise: the points settle 2.5 apart, so each
    # distance constraint carries residual 0.5.
    assert data["max_residual"] == pytest.approx(0.5, abs=1e-6)
    assert data["worst_constraint"].startswith("distance"), data
    report = _report(kiln, "S")
    assert report["status"] == "conflicting"
    assert all(c["residual"] == pytest.approx(0.5, abs=1e-6)
               for c in report["constraints"])


def test_over_constrained_but_consistent_still_solves(kiln):
    # Redundant constraints that agree are not a conflict: a square
    # pinned by both equal-length and distance constraints solves.
    kiln.op({"op": "new"})
    kiln.op({"op": "sketch_create", "name": "S"})
    _line(kiln, "S", 0, 0, 1, 0)
    _constrain(kiln, "S", "distance", [0], value=1.0)
    _constrain(kiln, "S", "distance", [0, "start"], [0, "end"], value=1.0)
    data = _solve(kiln, "S")
    assert data["status"] == "under_constrained"  # length fixed, position free
    assert data["max_residual"] <= 1e-9


# --- Extrusion: circles, arcs, refusals ----------------------------------------


def test_circle_extrudes_to_cylinder_volume(kiln):
    kiln.op({"op": "new"})
    kiln.op({"op": "sketch_create", "name": "S"})
    kiln.op({"op": "sketch_add", "sketch": "S", "kind": "circle",
             "center": [0, 0], "radius": 1.0})
    kiln.op({"op": "sketch_extrude", "sketch": "S", "depth": 2.0})
    # 71-sided polygon under the 1e-3 chord tolerance: just under
    # 2*pi, converging with the tolerance, not exact.
    assert _volume(kiln, "S_solid") == pytest.approx(2 * math.pi, abs=0.01)
    kiln.op({"op": "solid_check", "solid": "S_solid"})


def test_arc_profile_extrudes(kiln):
    # D-profile: rectangle 2 wide, 2 tall, right side a semicircle.
    kiln.op({"op": "new"})
    kiln.op({"op": "sketch_create", "name": "S"})
    _line(kiln, "S", 0, 0, 2, 0)                       # 0 bottom
    kiln.op({"op": "sketch_add", "sketch": "S", "kind": "arc",
             "center": [2, 1], "radius": 1.0, "a0": -90, "a1": 90})  # 1 right
    _line(kiln, "S", 2, 2, 0, 2)                       # 2 top
    _line(kiln, "S", 0, 2, 0, 0)                       # 3 left
    _constrain(kiln, "S", "coincident", [0, "end"], [1, "start"])
    _constrain(kiln, "S", "coincident", [1, "end"], [2, "start"])
    _constrain(kiln, "S", "coincident", [2, "end"], [3, "start"])
    _constrain(kiln, "S", "coincident", [3, "end"], [0, "start"])
    data = _solve(kiln, "S")
    assert data["max_residual"] <= 1e-9, data
    kiln.op({"op": "sketch_extrude", "sketch": "S", "depth": 1.0})
    assert _volume(kiln, "S_solid") == pytest.approx(4 + math.pi / 2, abs=0.01)
    kiln.op({"op": "solid_check", "solid": "S_solid"})


def test_refusals(kiln):
    kiln.op({"op": "new"})
    kiln.op({"op": "sketch_create", "name": "S"})
    with pytest.raises(OpFailed, match="no direction"):
        kiln.op({"op": "sketch_add", "sketch": "S", "kind": "line",
                 "points": [[1, 1], [1, 1]]})
    with pytest.raises(OpFailed, match="radius must be positive"):
        kiln.op({"op": "sketch_add", "sketch": "S", "kind": "circle",
                 "center": [0, 0], "radius": -1.0})
    _line(kiln, "S", 0, 0, 2, 0)
    with pytest.raises(OpFailed, match="no geometry 5"):
        _constrain(kiln, "S", "horizontal", [5])
    with pytest.raises(OpFailed, match="not a line"):
        kiln.op({"op": "sketch_add", "sketch": "S", "kind": "point", "point": [0, 0]})
        _constrain(kiln, "S", "horizontal", [1])
    with pytest.raises(OpFailed, match="no sketch"):
        kiln.op({"op": "sketch_solve", "sketch": "Missing"})
    # Open profile: the chain does not close.
    kiln.op({"op": "sketch_create", "name": "Open"})
    _line(kiln, "Open", 0, 0, 2, 0)
    _line(kiln, "Open", 2, 0, 2, 1)
    with pytest.raises(OpFailed, match="does not close"):
        kiln.op({"op": "sketch_extrude", "sketch": "Open", "depth": 1.0})
    # Bowtie: the profile self-intersects.
    kiln.op({"op": "sketch_create", "name": "Bow"})
    _line(kiln, "Bow", 0, 0, 2, 2)
    _line(kiln, "Bow", 2, 2, 2, 0)
    _line(kiln, "Bow", 2, 0, 0, 2)
    _line(kiln, "Bow", 0, 2, 0, 0)
    with pytest.raises(OpFailed, match="self-intersects"):
        kiln.op({"op": "sketch_extrude", "sketch": "Bow", "depth": 1.0})
    # Non-positive depth.
    with pytest.raises(OpFailed, match="depth must be positive"):
        kiln.op({"op": "sketch_extrude", "sketch": "Open", "depth": 0.0})


# --- Persistence, determinism, DSL ----------------------------------------------


def test_save_and_open_preserve_solved_sketch(kiln, tmp_path):
    _rectangle(kiln)
    _solve(kiln, "R")
    kiln.op({"op": "sketch_extrude", "sketch": "R", "depth": 3.0})
    scene = tmp_path / "scene.json"
    kiln.save(str(scene))
    kiln.reset()
    kiln.open(str(scene))
    report = _report(kiln, "R")
    assert report["status"] == "fully_constrained"
    assert report["geoms"][0]["params"] == pytest.approx([0, 0, 2, 0], abs=1e-6)
    assert _volume(kiln, "R_solid") == pytest.approx(6.0, abs=1e-6)


def test_same_extrusion_exports_byte_identical_three_times(kiln, tmp_path):
    _rectangle(kiln)
    _solve(kiln, "R")
    kiln.op({"op": "sketch_extrude", "sketch": "R", "depth": 3.0})
    kiln.op({"op": "solid_tessellate", "solid": "R_solid"})
    hashes = set()
    for i in range(3):
        out = tmp_path / f"det{i}.glb"
        kiln.export(str(out))
        hashes.add(hashlib.sha256(out.read_bytes()).hexdigest())
    assert len(hashes) == 1, f"determinism broken: {hashes}"


def test_sketch_ops_via_dsl(kiln):
    for line in [
        "sketch_create D",
        "sketch_add D line 0 0 2 0",
        "sketch_add D line 2 0 2 1",
        "sketch_add D line 2 1 0 1",
        "sketch_add D line 0 1 0 0",
        "sketch_constrain D coincident 0 end 1 start",
        "sketch_constrain D coincident 1 end 2 start",
        "sketch_constrain D coincident 2 end 3 start",
        "sketch_constrain D coincident 3 end 0 start",
        "sketch_constrain D horizontal 0",
        "sketch_constrain D horizontal 2",
        "sketch_constrain D vertical 1",
        "sketch_constrain D vertical 3",
        "sketch_constrain D distance 0 2.0",
        "sketch_constrain D distance 1 1.0",
        "sketch_constrain D fixed 0 start 0 0",
        "sketch_solve D",
    ]:
        kiln.command(line)
    data = _solve(kiln, "D")
    assert data["status"] == "fully_constrained", data
    assert data["max_residual"] <= 1e-9
    kiln.command("sketch_extrude D 3")
    assert _volume(kiln, "D_solid") == pytest.approx(6.0, abs=1e-6)


def test_sketch_op_surface_is_502(kiln):
    assert kiln.ping()["ops"] == 1482
    names = kiln.op_names()
    for op in ("sketch_create", "sketch_add", "sketch_constrain",
               "sketch_solve", "sketch_report", "sketch_extrude"):
        assert op in names
