"""v2.0 P9 slice 1 — modifier stack + mirror / array / bevel.

A modifier stack is a named, ordered, non-destructive list held on a
mesh: the base mesh is never touched by the stack, evaluation copies the
base and applies the enabled modifiers in order, and `modifier_apply`
bakes the evaluated result into the base. The evaluated result is
inspectable through `modifier_eval`, which reports the geometry after
the base and after each modifier (verts, triangles, volume, bounds,
watertight) — an agent can see what each step did without exporting.

Measured ground truth (2x2x2 cube unless noted; the cube is 8 verts,
12 triangles, volume 8.0, bounds [-1, 1]^3):

- Mirror is in mesh-local space: a centred cube mirrored across x is
  unchanged (8 verts, 12 tris, volume 8.0). Mirror proves itself on an
  open box: delete the +x face and the box is 8 verts, 10 tris, volume
  20/3 = 6.666667, open with 4 boundary edges; mirror x closes it to
  8 verts, 12 tris, volume exactly 8.0, watertight. Mirror y on the
  same open box does not close it (still 10 tris, still open).
- Array x3, offset [2, 0, 0]: 24 verts, 36 tris, volume 24.0, bounds
  x [-1, 5].
- Bevel, all edges, is a chamfer. On a 2x2x2 cube at width t the volume
  is 8 - 12 t^2 + (16/3) t^3: the twelve edge wedges remove (t^2/2)
  per unit edge length, and the eight corner tetrahedra are added
  back once. Measured: t=0.12 -> 24 verts, 44 tris, volume 7.836416,
  watertight; t=0.5 -> 24 verts, 44 tris, volume 17/3 = 5.666667,
  watertight.
- Bevel, one edge [0, 1], t=0.12: 12 verts, 14 tris, volume 7.9904,
  NOT watertight — 10 boundary edges. The kernel's bevel_edges only
  builds a corner fan when a corner has >= 3 offset verts, and a lone
  edge gives each end corner only 2, so the two end corners stay open.
  The eval step reports that honestly (watertight false, boundary 10)
  instead of the stack pretending the bevel closed. The proven
  watertight case is the all-edges bevel above.
- Order matters: array x2 offset [3, 0, 0] then mirror x gives 24
  verts, 36 tris, volume 24.0, bounds x [-4, 4]; mirror first then
  array gives 16 verts, 24 tris, volume 16.0, bounds x [-1, 4].
  Moving the mirror to index 0 changes the report, which is how the
  test proves the stack is really ordered and not just a set.
- Refusals, all named: unknown modifier type, duplicate name, array
  count 1 or 17, zero offset, bevel amount 0, bevel amount wider than
  0.45 * the shortest selected edge (1.0 on the cube: the kernel would
  silently clamp it, so the modifier refuses), a bevel edge that is a
  face diagonal ([0, 2]) or names a missing vertex ([0, 99]), an
  unknown modifier name on remove/set/move/apply, a move destination
  out of range, and a parameter from another modifier's type.
- Applying bakes: after `modifier_apply` the base mesh carries the
  evaluated geometry and the stack is empty; undo restores the stack.
  Applying one named modifier bakes the prefix through it and keeps
  the later modifiers.
- Exporters still export the base mesh, so a modified result is
  exported only after it is applied; the determinism test applies
  first, then exports 3x.
"""
from __future__ import annotations

import hashlib
from pathlib import Path

import pytest

from mem20kilnz.errors import OpFailed


def _cube(kiln, size: float = 2.0):
    kiln.op({"op": "create", "primitive": "cube", "name": "Box",
             "size": [size, size, size]})


def _eval(kiln) -> dict:
    return kiln.op({"op": "modifier_eval", "target": "Box"})["data"]


def _steps(kiln) -> list[dict]:
    return _eval(kiln)["steps"]


def _stack(kiln) -> list[dict]:
    desc = kiln.describe()
    node = [n for n in desc["nodes"] if n["name"] == "Box"][0]
    return node.get("modifiers", [])


def _open_box(kiln):
    """A 2x2x2 cube with the +x face deleted: 10 tris, volume 20/3, open."""
    _cube(kiln)
    kiln.op({"op": "select_faces", "region": "right"})
    kiln.op({"op": "delete_faces"})


def test_mirror_closes_open_box(kiln):
    _open_box(kiln)
    base = _steps(kiln)[0]
    assert base["verts"] == 8 and base["triangles"] == 10
    assert base["watertight"] is False and base["boundary_edges"] == 4
    assert base["volume"] == pytest.approx(20 / 3, abs=1e-6)
    kiln.op({"op": "modifier_add", "target": "Box", "type": "mirror", "axis": "x"})
    step = _steps(kiln)[1]
    assert step["name"] == "Mirror" and step["type"] == "mirror"
    assert step["applied"] is True
    assert step["verts"] == 8 and step["triangles"] == 12
    assert step["volume"] == pytest.approx(8.0, abs=1e-6)
    assert step["watertight"] is True and step["boundary_edges"] == 0
    assert step["bounds_min"] == [-1.0, -1.0, -1.0]
    assert step["bounds_max"] == [1.0, 1.0, 1.0]


def test_mirror_wrong_plane_leaves_box_open(kiln):
    _open_box(kiln)
    kiln.op({"op": "modifier_add", "target": "Box", "type": "mirror", "axis": "y"})
    step = _steps(kiln)[1]
    assert step["triangles"] == 10 and step["watertight"] is False
    assert step["volume"] == pytest.approx(20 / 3, abs=1e-6)


def test_mirror_of_symmetric_cube_is_identity(kiln):
    _cube(kiln)
    kiln.op({"op": "modifier_add", "target": "Box", "type": "mirror", "axis": "x"})
    base, step = _steps(kiln)
    assert step["verts"] == base["verts"] == 8
    assert step["triangles"] == base["triangles"] == 12
    assert step["volume"] == base["volume"] == pytest.approx(8.0, abs=1e-6)


def test_array_counts_and_bounds(kiln):
    _cube(kiln)
    kiln.op({"op": "modifier_add", "target": "Box", "type": "array",
             "count": 3, "offset": [2, 0, 0]})
    step = _steps(kiln)[1]
    assert step["verts"] == 24 and step["triangles"] == 36
    assert step["volume"] == pytest.approx(24.0, abs=1e-6)
    assert step["watertight"] is True
    assert step["bounds_min"] == [-1.0, -1.0, -1.0]
    assert step["bounds_max"] == [5.0, 1.0, 1.0]


def test_bevel_all_edges_analytic_volume(kiln):
    for amount, volume in ((0.12, 8 - 12 * 0.12 ** 2 + (16 / 3) * 0.12 ** 3),
                           (0.5, 17 / 3)):
        kiln.op({"op": "new"})
        _cube(kiln)
        kiln.op({"op": "modifier_add", "target": "Box", "type": "bevel",
                 "amount": amount, "edges": "all"})
        step = _steps(kiln)[1]
        assert step["verts"] == 24 and step["triangles"] == 44
        assert step["volume"] == pytest.approx(volume, abs=1e-5)
        assert step["watertight"] is True and step["boundary_edges"] == 0


def test_bevel_single_edge_leaves_corners_open(kiln):
    _cube(kiln)
    kiln.op({"op": "modifier_add", "target": "Box", "type": "bevel",
             "amount": 0.12, "edges": [[0, 1]]})
    step = _steps(kiln)[1]
    assert step["verts"] == 12 and step["triangles"] == 14
    assert step["volume"] == pytest.approx(7.9904, abs=1e-4)
    assert step["watertight"] is False and step["boundary_edges"] == 10


def test_stack_order_changes_result(kiln):
    _cube(kiln)
    kiln.op({"op": "modifier_add", "target": "Box", "type": "array",
             "count": 2, "offset": [3, 0, 0]})
    kiln.op({"op": "modifier_add", "target": "Box", "type": "mirror", "axis": "x"})
    _, _, mirror_step = _steps(kiln)
    assert mirror_step["triangles"] == 36
    assert mirror_step["volume"] == pytest.approx(24.0, abs=1e-6)
    assert mirror_step["bounds_min"] == [-4.0, -1.0, -1.0]
    assert mirror_step["bounds_max"] == [4.0, 1.0, 1.0]
    kiln.op({"op": "modifier_move", "target": "Box", "name": "Mirror", "to": 0})
    _, mirror_first, array_step = _steps(kiln)
    assert mirror_first["triangles"] == 12  # mirror of a centred cube: identity
    assert array_step["triangles"] == 24
    assert array_step["volume"] == pytest.approx(16.0, abs=1e-6)
    assert array_step["bounds_min"] == [-1.0, -1.0, -1.0]
    assert array_step["bounds_max"] == [4.0, 1.0, 1.0]


def test_disable_modifier_skips_it(kiln):
    _cube(kiln)
    kiln.op({"op": "modifier_add", "target": "Box", "type": "array",
             "count": 3, "offset": [2, 0, 0]})
    kiln.op({"op": "modifier_set", "target": "Box", "name": "Array",
             "enabled": False})
    base, step = _steps(kiln)
    assert step["applied"] is False and step["enabled"] is False
    assert step["triangles"] == base["triangles"] == 12
    kiln.op({"op": "modifier_set", "target": "Box", "name": "Array",
             "enabled": True})
    assert _steps(kiln)[1]["triangles"] == 36


def test_set_changes_parameters(kiln):
    _cube(kiln)
    kiln.op({"op": "modifier_add", "target": "Box", "type": "array",
             "count": 2, "offset": [3, 0, 0]})
    assert _steps(kiln)[1]["triangles"] == 24
    kiln.op({"op": "modifier_set", "target": "Box", "name": "Array", "count": 3})
    assert _steps(kiln)[1]["triangles"] == 36
    kiln.op({"op": "modifier_set", "target": "Box", "name": "Array",
             "offset": [2, 0, 0]})
    assert _steps(kiln)[1]["bounds_max"] == [5.0, 1.0, 1.0]
    kiln.op({"op": "modifier_add", "target": "Box", "type": "mirror", "axis": "x"})
    kiln.op({"op": "modifier_set", "target": "Box", "name": "Mirror", "axis": "z"})
    stack = _stack(kiln)
    assert stack[1]["axis"] == 2


def test_remove_modifier(kiln):
    _cube(kiln)
    kiln.op({"op": "modifier_add", "target": "Box", "type": "array",
             "count": 3, "offset": [2, 0, 0]})
    kiln.op({"op": "modifier_add", "target": "Box", "type": "mirror", "axis": "x"})
    assert len(_stack(kiln)) == 2
    kiln.op({"op": "modifier_remove", "target": "Box", "name": "Mirror"})
    assert [m["name"] for m in _stack(kiln)] == ["Array"]
    assert _steps(kiln)[1]["triangles"] == 36


def test_eval_empty_stack_reports_base(kiln):
    _cube(kiln)
    data = _eval(kiln)
    assert len(data["steps"]) == 1
    assert data["steps"][0]["stage"] == "base"
    assert data["steps"][0]["triangles"] == 12
    assert data["steps"][0]["volume"] == pytest.approx(8.0, abs=1e-6)


def test_apply_bakes_whole_stack_and_undo_restores_it(kiln):
    _cube(kiln)
    kiln.op({"op": "modifier_add", "target": "Box", "type": "array",
             "count": 3, "offset": [2, 0, 0]})
    kiln.op({"op": "modifier_apply", "target": "Box"})
    assert _stack(kiln) == []
    desc = kiln.describe()
    node = [n for n in desc["nodes"] if n["name"] == "Box"][0]
    # describe counts quad faces (6 per cube x 3) and render verts.
    assert node["verts"] == 24 and node["faces"] == 18
    assert node["lod_levels"][0]["triangles"] == 36
    kiln.op({"op": "undo"})
    assert [m["name"] for m in _stack(kiln)] == ["Array"]
    assert _steps(kiln)[1]["triangles"] == 36


def test_apply_single_modifier_keeps_later_ones(kiln):
    _cube(kiln)
    kiln.op({"op": "modifier_add", "target": "Box", "type": "array",
             "count": 2, "offset": [3, 0, 0]})
    kiln.op({"op": "modifier_add", "target": "Box", "type": "mirror", "axis": "x"})
    kiln.op({"op": "modifier_apply", "target": "Box", "name": "Array"})
    assert [m["name"] for m in _stack(kiln)] == ["Mirror"]
    base, mirror_step = _steps(kiln)
    assert base["verts"] == 16 and base["triangles"] == 24
    assert base["volume"] == pytest.approx(16.0, abs=1e-6)
    assert mirror_step["triangles"] == 36
    assert mirror_step["volume"] == pytest.approx(24.0, abs=1e-6)


def test_describe_lists_stack(kiln):
    _cube(kiln)
    kiln.op({"op": "modifier_add", "target": "Box", "type": "mirror", "axis": "z"})
    kiln.op({"op": "modifier_add", "target": "Box", "type": "array",
             "count": 2, "offset": [3, 0, 0]})
    stack = _stack(kiln)
    assert stack == [{"name": "Mirror", "type": "mirror", "enabled": True, "axis": 2},
                     {"name": "Array", "type": "array", "enabled": True, "count": 2,
                      "offset": [3.0, 0.0, 0.0]}]


def test_save_and_open_preserve_stack(kiln, tmp_path):
    _cube(kiln)
    kiln.op({"op": "modifier_add", "target": "Box", "type": "array",
             "count": 3, "offset": [2, 0, 0]})
    scene = tmp_path / "stack.kiln.json"
    kiln.save(str(scene))
    kiln.op({"op": "new"})
    kiln.open(str(scene))
    assert [m["name"] for m in _stack(kiln)] == ["Array"]
    assert _steps(kiln)[1]["triangles"] == 36


def test_applied_stack_exports_byte_identical_three_times(kiln, tmp_path):
    _cube(kiln)
    kiln.op({"op": "modifier_add", "target": "Box", "type": "array",
             "count": 2, "offset": [3, 0, 0]})
    kiln.op({"op": "modifier_add", "target": "Box", "type": "bevel",
             "amount": 0.12, "edges": "all"})
    kiln.op({"op": "modifier_apply", "target": "Box"})
    hashes = []
    for i in range(3):
        path = tmp_path / f"stack_{i}.glb"
        kiln.export(str(path))
        hashes.append(hashlib.sha256(path.read_bytes()).hexdigest())
    assert hashes[0] == hashes[1] == hashes[2]


def test_dsl_verbs_drive_the_stack(kiln):
    _cube(kiln)
    kiln.command("modifier_add Box array count 2 offset 3 0 0")
    kiln.command("modifier_add Box mirror axis x")
    _, _, mirror_step = _steps(kiln)
    assert mirror_step["triangles"] == 36
    kiln.command("modifier_set Box Array count 3")
    assert _steps(kiln)[1]["triangles"] == 36
    kiln.command("modifier_move Box Mirror 0")
    assert _steps(kiln)[2]["triangles"] == 36
    kiln.command("modifier_eval Box")
    kiln.command("modifier_remove Box Mirror")
    assert [m["name"] for m in _stack(kiln)] == ["Array"]
    kiln.command("modifier_apply Box")
    assert _stack(kiln) == []


def test_refusals(kiln):
    _cube(kiln)
    with pytest.raises(OpFailed, match="unknown modifier type"):
        kiln.op({"op": "modifier_add", "target": "Box", "type": "twist"})
    kiln.op({"op": "modifier_add", "target": "Box", "type": "mirror", "axis": "x"})
    with pytest.raises(OpFailed, match="already has a modifier named"):
        kiln.op({"op": "modifier_add", "target": "Box", "type": "mirror",
                 "axis": "y", "name": "Mirror"})
    with pytest.raises(OpFailed, match="count must be 2..16"):
        kiln.op({"op": "modifier_add", "target": "Box", "type": "array", "count": 1})
    with pytest.raises(OpFailed, match="count must be 2..16"):
        kiln.op({"op": "modifier_add", "target": "Box", "type": "array", "count": 17})
    with pytest.raises(OpFailed, match="offset must be non-zero"):
        kiln.op({"op": "modifier_add", "target": "Box", "type": "array",
                 "count": 2, "offset": [0, 0, 0]})
    with pytest.raises(OpFailed, match="amount must be > 0"):
        kiln.op({"op": "modifier_add", "target": "Box", "type": "bevel",
                 "amount": 0, "edges": "all"})
    with pytest.raises(OpFailed, match="no modifier 'Nope'"):
        kiln.op({"op": "modifier_remove", "target": "Box", "name": "Nope"})
    with pytest.raises(OpFailed, match="no modifier 'Nope'"):
        kiln.op({"op": "modifier_set", "target": "Box", "name": "Nope", "axis": "y"})
    with pytest.raises(OpFailed, match="out of range"):
        kiln.op({"op": "modifier_move", "target": "Box", "name": "Mirror", "to": 5})
    with pytest.raises(OpFailed, match="only 'axis' and 'enabled'"):
        kiln.op({"op": "modifier_set", "target": "Box", "name": "Mirror", "count": 3})
    # A bevel amount the kernel would silently clamp is refused at eval.
    kiln.op({"op": "modifier_add", "target": "Box", "type": "bevel",
             "amount": 1.0, "edges": "all"})
    with pytest.raises(OpFailed, match="exceeds 0.45"):
        kiln.op({"op": "modifier_eval", "target": "Box"})
    # A bevel edge that is a face diagonal, or names a missing vertex.
    kiln.op({"op": "new"})
    _cube(kiln)
    kiln.op({"op": "modifier_add", "target": "Box", "type": "bevel",
             "amount": 0.12, "edges": [[0, 2]]})
    with pytest.raises(OpFailed, match="is not an edge of the mesh"):
        kiln.op({"op": "modifier_eval", "target": "Box"})
    kiln.op({"op": "new"})
    _cube(kiln)
    kiln.op({"op": "modifier_add", "target": "Box", "type": "bevel",
             "amount": 0.12, "edges": [[0, 99]]})
    with pytest.raises(OpFailed, match="does not have"):
        kiln.op({"op": "modifier_eval", "target": "Box"})
