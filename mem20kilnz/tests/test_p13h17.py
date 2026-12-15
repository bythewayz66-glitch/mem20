"""Family H17: Alembic geometry-cache read/write (P13 H17 slice).

Every test measures something real: the .abc file the op writes is read
back by the same SDK path, the round-trip gate compares measured
volume/bounds/triangles, a translated cube pins the OXform convention
(the matrix is the transpose of kiln's column-vector form — a wrong
convention would still round-trip self-consistently, so the Blender
import check in TODO.md is the external pin for it), and determinism
is three exports with one SHA-256. No test trusts a claim the engine
makes about itself without a second measurement.
"""
from __future__ import annotations

import hashlib

import pytest

from mem20kilnz.errors import OpFailed
from mem20kilnz.rpc import Kiln


# ---------------------------------------------------------------------------
# helpers
# ---------------------------------------------------------------------------


def _cube(kiln, name="Cube", **kw):
    op = {"op": "create", "primitive": "cube", "name": name}
    op.update(kw)
    kiln.op(op)
    return name


def _sphere(kiln, name="Ball", segments=32):
    kiln.op({"op": "create", "primitive": "sphere", "name": name,
             "segments": segments})
    return name


def _meshes(kiln):
    return [n for n in kiln.call("describe", {})["nodes"]
            if n["type"] == "mesh"]


def _textured_cube(kiln):
    _cube(kiln)
    kiln.op({"op": "uv_box", "target": "Cube"})
    kiln.op({"op": "texture_create", "name": "T_Checker", "kind": "checker",
             "size": 16})
    kiln.op({"op": "set_texture", "target": "Cube", "slot": "base_color",
             "texture": "T_Checker"})


def _write(kiln, path, **kw):
    op = {"op": "interop_alembic", "path": str(path), "action": "write"}
    op.update(kw)
    return kiln.op(op)["data"]


def _read(kiln, path, **kw):
    op = {"op": "interop_alembic", "path": str(path), "action": "read"}
    op.update(kw)
    return kiln.op(op)["data"]


# ---------------------------------------------------------------------------
# H17: op surface and registry
# ---------------------------------------------------------------------------


def test_h17_op_surface_502(kiln):
    assert kiln.ping()["ops"] == 1273


def test_h17_registry_built(kiln):
    fam_h = kiln.op({"op": "p13_list", "family": "H"})["data"]["features"]
    h17 = [f for f in fam_h if f["id"] == "H17"]
    assert len(h17) == 1
    assert h17[0]["status"] == "built"
    assert h17[0]["ops"] == "interop_alembic"
    status = kiln.op({"op": "p13_status"})["data"]
    assert status["built"] == 255
    assert status["tracked"] == 317


def test_h17_dsl_verb(kiln, tmp_path):
    # The DSL reaches the op by its own name (vision gate V1 keeps the
    # no-verb list at the pinned 42): `interop_alembic <path>` writes
    # with the default action.
    _cube(kiln)
    path = tmp_path / "dsl.abc"
    assert kiln.command("interop_alembic %s" % path)["ok"] is True
    assert path.exists() and path.stat().st_size > 0


# ---------------------------------------------------------------------------
# H17: write / read round trip
# ---------------------------------------------------------------------------


def test_h17_write_read_roundtrip(kiln, tmp_path):
    _textured_cube(kiln)
    path = tmp_path / "cube.abc"
    w = _write(kiln, path)
    assert w["format"] == "abc"
    assert w["triangles"] == 12
    assert w["meshes"] == 1
    assert path.exists() and path.stat().st_size > 0
    # Ogawa .abc: the mesh name is stored in the clear in the object
    # header, so the file carries the scene's names, not just bytes.
    assert b"Cube" in path.read_bytes()
    r = _read(kiln, path)
    assert r["meshes"] == 1
    assert len(_meshes(kiln)) == 2


def test_h17_roundtrip_gate_abc(kiln, tmp_path):
    _cube(kiln)
    _sphere(kiln)
    data = kiln.op({"op": "interop_roundtrip_gate", "formats": ["abc"],
                    "dir": str(tmp_path / "rt")})["data"]
    assert data["pass"] is True, data
    assert len(data["formats"]) == 1
    f = data["formats"][0]
    assert f["format"] == "abc"
    assert f["pass"] is True, f
    assert f["triangles_before"] == f["triangles_after"]
    assert f["volume_error"] < 1e-6
    assert f["bounds_error"] < 1e-6
    assert f["meshes_after"] == 2


def test_h17_transform_carried(kiln, tmp_path, binary):
    # The OXform must carry the node's world transform: a cube at
    # (2, 0.5, -1) re-imported into a fresh scene keeps exactly those
    # bounds (unit cube: lo = t - 0.5, hi = t + 0.5).
    _cube(kiln, translation=[2, 0.5, -1])
    path = tmp_path / "moved.abc"
    _write(kiln, path)
    k2 = Kiln(binary)
    try:
        r = k2.op({"op": "interop_alembic", "path": str(path),
                   "action": "read"})["data"]
        assert r["meshes"] == 1
        data = k2.op({"op": "geo_explain", "mesh": "Cube"})["data"]
        assert data["triangles"] == 12
        assert data["volume"] == pytest.approx(1.0)
        assert data["bounds_min"] == pytest.approx([1.5, 0.0, -1.5])
        assert data["bounds_max"] == pytest.approx([2.5, 1.0, -0.5])
    finally:
        k2.close()


def test_h17_uvs_roundtrip(kiln, tmp_path, binary):
    # Per-vertex UVs survive: the re-imported mesh in a fresh scene
    # still reports UVs instead of the "no UVs" oddity.
    _textured_cube(kiln)
    path = tmp_path / "uv.abc"
    _write(kiln, path)
    k2 = Kiln(binary)
    try:
        k2.op({"op": "interop_alembic", "path": str(path), "action": "read"})
        data = k2.op({"op": "geo_explain", "mesh": "Cube"})["data"]
        assert "no UVs" not in data["oddities"]
        assert data["triangles"] == 12
    finally:
        k2.close()


def test_h17_determinism(kiln, tmp_path):
    _cube(kiln)
    _sphere(kiln)
    hashes = set()
    for i in range(3):
        path = tmp_path / ("det%d.abc" % i)
        _write(kiln, path)
        hashes.add(hashlib.sha256(path.read_bytes()).hexdigest())
    assert len(hashes) == 1


# ---------------------------------------------------------------------------
# H17: refusals
# ---------------------------------------------------------------------------


def test_h17_refusals(kiln, tmp_path):
    with pytest.raises(OpFailed):
        kiln.op({"op": "interop_alembic", "action": "write"})
    with pytest.raises(OpFailed):
        kiln.op({"op": "interop_alembic", "path": str(tmp_path / "x.abc"),
                 "action": "explode"})
    with pytest.raises(OpFailed):
        kiln.op({"op": "interop_alembic",
                 "path": str(tmp_path / "missing.abc"), "action": "read"})
    with pytest.raises(OpFailed):
        kiln.op({"op": "interop_alembic",
                 "path": str(tmp_path / "empty.abc"), "action": "write"})
    (tmp_path / "notabc.abc").write_bytes(b"this is not an alembic file")
    with pytest.raises(OpFailed):
        kiln.op({"op": "interop_alembic",
                 "path": str(tmp_path / "notabc.abc"), "action": "read"})
