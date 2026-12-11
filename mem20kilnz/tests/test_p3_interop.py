"""P3 Interop, finished (v4.0 slice 2): STL and PLY read/write.

USD/USDZ and Alembic were already built (Family H cleanroom USD, H17
Ogawa .abc via the real SDK); this file covers what P3 actually had
left to build — cleanroom STL (binary + ASCII) and PLY (ASCII write,
ASCII + binary little-endian read) — plus the round-trip gate now
covering every supported format by default and loss prediction for
the two new formats.

The engine is required, not optional: the `kiln` fixture fails loudly
when the binary is missing.
"""

from __future__ import annotations

import hashlib
import json
import os
import struct
import subprocess
from pathlib import Path

import pytest

from mem20kilnz.errors import OpFailed


def _cube(kiln, name="Cube", **kw):
    op = {"op": "create", "primitive": "cube", "name": name}
    op.update(kw)
    kiln.op(op)


def _sphere(kiln, name="Ball", segments=32):
    kiln.op({"op": "create", "primitive": "sphere", "name": name,
             "segments": segments})


def _textured_cube(kiln):
    _cube(kiln)
    kiln.op({"op": "uv_box", "target": "Cube"})
    kiln.op({"op": "texture_create", "name": "T_Checker", "kind": "checker",
             "size": 64})
    kiln.op({"op": "set_texture", "target": "Cube", "slot": "base_color",
             "texture": "T_Checker"})


def _mesh_nodes(kiln):
    return [n for n in kiln.call("describe", {})["nodes"]
            if n.get("type") == "mesh"]


def _total_tris(kiln):
    total = 0
    for node in kiln.call("describe", {})["nodes"]:
        if node.get("type") != "mesh":
            continue
        for level in node.get("lod_levels", []):
            if level.get("level") == 0:
                total += level["triangles"]
    return total


def _sha256(path: Path) -> str:
    return hashlib.sha256(path.read_bytes()).hexdigest()


def _ply_faces(path: Path):
    """Parse an ASCII PLY file: (n_verts, n_faces, faces, vertex_rows).

    faces is [(count, [indices...]), ...]; vertex_rows is the raw
    per-vertex token list, so callers can check positions/colours.
    """
    lines = path.read_text().splitlines()
    assert lines[0] == "ply"
    assert "format ascii 1.0" in lines[1]
    end = lines.index("end_header")
    header = lines[1:end]
    n_verts = n_faces = 0
    for line in header:
        parts = line.split()
        if len(parts) == 3 and parts[0] == "element":
            if parts[1] == "vertex":
                n_verts = int(parts[2])
            elif parts[1] == "face":
                n_faces = int(parts[2])
    body = lines[end + 1:]
    assert len(body) == n_verts + n_faces, (len(body), n_verts, n_faces)
    verts = [line.split() for line in body[:n_verts]]
    faces = []
    for line in body[n_verts:]:
        parts = [int(x) for x in line.split()]
        faces.append((parts[0], parts[1:]))
    return n_verts, n_faces, faces, verts


# ---------------------------------------------------------------------------
# STL: binary write/read
# ---------------------------------------------------------------------------


def test_p3_stl_binary_roundtrip(kiln, tmp_path):
    _cube(kiln)
    path = tmp_path / "cube.stl"
    data = kiln.op({"op": "interop_stl", "path": str(path)})["data"]
    assert data["format"] == "stl"
    assert data["triangles"] == 12
    assert data["meshes"] == 1
    assert "world transforms are baked" in data["note"]
    raw = path.read_bytes()
    assert len(raw) == 84 + 12 * 50
    assert struct.unpack_from("<I", raw, 80)[0] == 12
    kiln.op({"op": "new"})
    read = kiln.op({"op": "interop_stl", "path": str(path),
                    "action": "read"})["data"]
    assert read["meshes"] == 1
    assert read["triangles"] == 12
    assert _total_tris(kiln) == 12
    # The imported mesh takes its name from the file stem.
    nodes = _mesh_nodes(kiln)
    assert len(nodes) == 1
    assert nodes[0]["name"] == "cube"


def test_p3_stl_ascii_roundtrip(kiln, tmp_path):
    _cube(kiln)
    path = tmp_path / "cube.stl"
    data = kiln.op({"op": "interop_stl", "path": str(path),
                    "format": "stl_ascii"})["data"]
    assert data["format"] == "stl_ascii"
    assert data["triangles"] == 12
    text = path.read_text()
    assert text.startswith("solid kilnz")
    assert text.count("facet normal") == 12
    assert text.rstrip().endswith("endsolid kilnz")
    kiln.op({"op": "new"})
    read = kiln.op({"op": "interop_stl", "path": str(path),
                    "action": "read"})["data"]
    assert read["triangles"] == 12
    assert _total_tris(kiln) == 12


def test_p3_stl_deterministic(kiln, tmp_path):
    _cube(kiln)
    a = tmp_path / "a.stl"
    b = tmp_path / "b.stl"
    kiln.op({"op": "interop_stl", "path": str(a)})
    kiln.op({"op": "interop_stl", "path": str(b)})
    assert _sha256(a) == _sha256(b)
    c = tmp_path / "c.stl"
    d = tmp_path / "d.stl"
    kiln.op({"op": "interop_stl", "path": str(c), "format": "stl_ascii"})
    kiln.op({"op": "interop_stl", "path": str(d), "format": "stl_ascii"})
    assert _sha256(c) == _sha256(d)


def test_p3_stl_binary_header_starting_with_solid(kiln, tmp_path):
    # A binary STL whose 80-byte header happens to start with "solid"
    # must still read as binary: the sniff checks the size, not just
    # the first five bytes.
    _cube(kiln)
    path = tmp_path / "cube.stl"
    kiln.op({"op": "interop_stl", "path": str(path)})
    raw = bytearray(path.read_bytes())
    raw[0:5] = b"solid"
    path.write_bytes(bytes(raw))
    kiln.op({"op": "new"})
    read = kiln.op({"op": "interop_stl", "path": str(path),
                    "action": "read"})["data"]
    assert read["triangles"] == 12
    assert _total_tris(kiln) == 12


def test_p3_stl_rejects_garbage_and_truncation(kiln, tmp_path):
    bad = tmp_path / "bad.stl"
    bad.write_bytes(b"this is not an stl file at all, just text")
    with pytest.raises(OpFailed):
        kiln.op({"op": "interop_stl", "path": str(bad), "action": "read"})
    _cube(kiln)
    good = tmp_path / "good.stl"
    kiln.op({"op": "interop_stl", "path": str(good)})
    raw = good.read_bytes()
    trunc = tmp_path / "trunc.stl"
    trunc.write_bytes(raw[:100])  # header + part of the first triangle
    with pytest.raises(OpFailed):
        kiln.op({"op": "interop_stl", "path": str(trunc), "action": "read"})
    empty = tmp_path / "empty.stl"
    empty.write_bytes(b"")
    with pytest.raises(OpFailed):
        kiln.op({"op": "interop_stl", "path": str(empty), "action": "read"})


def test_p3_stl_merges_multi_mesh_scene(kiln, tmp_path):
    _cube(kiln)
    _sphere(kiln)
    tris_before = _total_tris(kiln)
    assert tris_before > 12
    path = tmp_path / "merged.stl"
    data = kiln.op({"op": "interop_stl", "path": str(path)})["data"]
    assert data["meshes"] == 2
    assert data["triangles"] == tris_before
    assert "one solid" in data["note"]
    kiln.op({"op": "new"})
    read = kiln.op({"op": "interop_stl", "path": str(path),
                    "action": "read"})["data"]
    assert read["meshes"] == 1
    assert read["triangles"] == tris_before
    assert _total_tris(kiln) == tris_before


def test_p3_stl_write_refuses_empty_scene(kiln, tmp_path):
    with pytest.raises(OpFailed):
        kiln.op({"op": "interop_stl",
                 "path": str(tmp_path / "nothing.stl")})


def test_p3_stl_op_errors(kiln, tmp_path):
    _cube(kiln)
    with pytest.raises(OpFailed):
        kiln.op({"op": "interop_stl"})
    with pytest.raises(OpFailed):
        kiln.op({"op": "interop_stl", "path": str(tmp_path / "x.stl"),
                 "action": "explode"})
    with pytest.raises(OpFailed):
        kiln.op({"op": "interop_stl", "path": str(tmp_path / "x.stl"),
                 "format": "stl_binary"})
    with pytest.raises(OpFailed):
        kiln.op({"op": "interop_stl",
                 "path": str(tmp_path / "missing.stl"), "action": "read"})


# ---------------------------------------------------------------------------
# PLY: ASCII write, ASCII + binary read
# ---------------------------------------------------------------------------


def test_p3_ply_roundtrip_cube_keeps_quads(kiln, tmp_path):
    _cube(kiln)
    path = tmp_path / "cube.ply"
    data = kiln.op({"op": "interop_ply", "path": str(path)})["data"]
    assert data["format"] == "ply"
    assert data["triangles"] == 12
    assert data["meshes"] == 1
    n_verts, n_faces, faces, verts = _ply_faces(path)
    # A flat-shaded cube has 24 render vertices (8 positions x 3 face
    # normals): PLY is per-vertex, so the split is real, not a bug.
    assert n_verts == 24
    assert len({(v[0], v[1], v[2]) for v in verts}) == 8
    assert n_faces == 6
    assert all(count == 4 for count, _ in faces), faces
    assert "quads are preserved" in data["note"]
    kiln.op({"op": "new"})
    read = kiln.op({"op": "interop_ply", "path": str(path),
                    "action": "read"})["data"]
    assert read["meshes"] == 1
    assert read["triangles"] == 12
    assert _total_tris(kiln) == 12


def test_p3_ply_carries_normals_uvs_and_colors(kiln, tmp_path):
    _textured_cube(kiln)
    kiln.op({"op": "set_material", "target": "Cube",
             "albedo": [1.0, 0.0, 0.0]})
    path = tmp_path / "cube.ply"
    kiln.op({"op": "interop_ply", "path": str(path)})
    header = path.read_text().split("end_header")[0]
    assert "property float nx" in header
    assert "property float ny" in header
    assert "property float nz" in header
    assert "property float u" in header
    assert "property float v" in header
    assert "property uchar red" in header
    assert "property uchar green" in header
    assert "property uchar blue" in header
    body = path.read_text().split("end_header\n", 1)[1].splitlines()
    # vertex line: x y z nx ny nz u v red green blue
    first = body[0].split()
    assert first[8:11] == ["255", "0", "0"], first
    # UVs and the mean colour survive the read back.
    kiln.op({"op": "new"})
    read = kiln.op({"op": "interop_ply", "path": str(path),
                    "action": "read"})["data"]
    assert read["triangles"] == 12
    assert "mean vertex colour" in read["note"]
    lost = kiln.op({"op": "interop_lossy_predict",
                    "format": "glb"})["data"]["lost"]
    assert not any(item["item"] == "UVs" for item in lost)


def test_p3_ply_deterministic(kiln, tmp_path):
    _textured_cube(kiln)
    a = tmp_path / "a.ply"
    b = tmp_path / "b.ply"
    kiln.op({"op": "interop_ply", "path": str(a)})
    kiln.op({"op": "interop_ply", "path": str(b)})
    assert _sha256(a) == _sha256(b)


def test_p3_ply_binary_read(kiln, tmp_path):
    # Hand-built binary little-endian PLY 1.0: a tetrahedron, no
    # normals, no UVs, no colours. The reader must handle the binary
    # form, not just the ASCII form the writer emits.
    verts = [(0.0, 0.0, 0.0), (1.0, 0.0, 0.0),
             (0.0, 1.0, 0.0), (0.0, 0.0, 1.0)]
    faces = [(0, 1, 2), (0, 1, 3), (0, 2, 3), (1, 2, 3)]
    header = (
        b"ply\nformat binary_little_endian 1.0\n"
        b"comment hand-built tetrahedron\n"
        b"element vertex 4\n"
        b"property float x\nproperty float y\nproperty float z\n"
        b"element face 4\n"
        b"property list uchar int vertex_indices\n"
        b"end_header\n"
    )
    body = b"".join(struct.pack("<fff", *v) for v in verts)
    body += b"".join(struct.pack("<Biii", 3, *f) for f in faces)
    path = tmp_path / "tet.ply"
    path.write_bytes(header + body)
    read = kiln.op({"op": "interop_ply", "path": str(path),
                    "action": "read"})["data"]
    assert read["meshes"] == 1
    assert read["triangles"] == 4
    assert _total_tris(kiln) == 4


def test_p3_ply_binary_read_with_normals_and_colors(kiln, tmp_path):
    # Binary PLY with per-vertex normals and uchar colours, plus an
    # unknown property the reader must skip by type size.
    verts = [(0.0, 0.0, 0.0), (1.0, 0.0, 0.0), (0.0, 1.0, 0.0)]
    normals = [(0.0, 0.0, 1.0)] * 3
    colors = [(255, 0, 0)] * 3
    header = (
        b"ply\nformat binary_little_endian 1.0\n"
        b"element vertex 3\n"
        b"property float x\nproperty float y\nproperty float z\n"
        b"property float nx\nproperty float ny\nproperty float nz\n"
        b"property uchar red\nproperty uchar green\nproperty uchar blue\n"
        b"property float confidence\n"
        b"element face 1\n"
        b"property list uchar int vertex_indices\n"
        b"end_header\n"
    )
    body = b""
    for v, n, c in zip(verts, normals, colors):
        body += struct.pack("<ffffff", *v, *n)
        body += struct.pack("<BBB", *c)
        body += struct.pack("<f", 0.5)
    body += struct.pack("<Biii", 3, 0, 1, 2)
    path = tmp_path / "tri.ply"
    path.write_bytes(header + body)
    read = kiln.op({"op": "interop_ply", "path": str(path),
                    "action": "read"})["data"]
    assert read["triangles"] == 1
    assert _total_tris(kiln) == 1


def test_p3_ply_rejects_garbage_and_truncation(kiln, tmp_path):
    bad = tmp_path / "bad.ply"
    bad.write_text("not a ply file\n")
    with pytest.raises(OpFailed):
        kiln.op({"op": "interop_ply", "path": str(bad), "action": "read"})
    _cube(kiln)
    good = tmp_path / "good.ply"
    kiln.op({"op": "interop_ply", "path": str(good)})
    trunc = tmp_path / "trunc.ply"
    trunc.write_bytes(good.read_bytes()[: len(good.read_bytes()) // 2])
    with pytest.raises(OpFailed):
        kiln.op({"op": "interop_ply", "path": str(trunc), "action": "read"})
    wrong_version = tmp_path / "v2.ply"
    wrong_version.write_text(
        "ply\nformat ascii 2.0\nelement vertex 0\nend_header\n")
    with pytest.raises(OpFailed):
        kiln.op({"op": "interop_ply", "path": str(wrong_version),
                 "action": "read"})


def test_p3_ply_op_errors(kiln, tmp_path):
    _cube(kiln)
    with pytest.raises(OpFailed):
        kiln.op({"op": "interop_ply"})
    with pytest.raises(OpFailed):
        kiln.op({"op": "interop_ply", "path": str(tmp_path / "x.ply"),
                 "action": "explode"})
    with pytest.raises(OpFailed):
        kiln.op({"op": "interop_ply",
                 "path": str(tmp_path / "missing.ply"), "action": "read"})


def test_p3_ply_write_refuses_empty_scene(kiln, tmp_path):
    with pytest.raises(OpFailed):
        kiln.op({"op": "interop_ply",
                 "path": str(tmp_path / "nothing.ply")})


# ---------------------------------------------------------------------------
# Loss prediction for the new formats
# ---------------------------------------------------------------------------


def test_p3_loss_predict_stl_names_what_is_lost(kiln):
    _textured_cube(kiln)
    data = kiln.op({"op": "interop_lossy_predict", "format": "stl"})["data"]
    assert data["format"] == "stl"
    assert data["lossy"] is True
    lost = {item["item"]: item for item in data["lost"]}
    assert "UVs" in lost
    assert "per-vertex normals" in lost
    assert "embedded textures" in lost
    assert "quads/ngons" in lost
    assert "face normals are recomputed" in lost["per-vertex normals"]["approximation"]


def test_p3_loss_predict_ply_keeps_uvs_normals_quads(kiln):
    _textured_cube(kiln)
    data = kiln.op({"op": "interop_lossy_predict", "format": "ply"})["data"]
    assert data["format"] == "ply"
    lost = {item["item"]: item for item in data["lost"]}
    assert "UVs" not in lost
    assert "per-vertex normals" not in lost
    assert "quads/ngons" not in lost
    assert "embedded textures" in lost


def test_p3_loss_predict_skinned_scene_stl_ply(kiln):
    # Neither format carries skinning: the prediction must name it,
    # and the approximation must point at the route that does carry it.
    kiln.op({"op": "rig", "kind": "biped"})
    kiln.op({"op": "create", "primitive": "cube", "name": "M",
             "size": [0.1, 0.1, 0.1]})
    kiln.op({"op": "bind", "target": "M"})
    for fmt in ("stl", "ply"):
        data = kiln.op({"op": "interop_lossy_predict",
                        "format": fmt})["data"]
        lost = {item["item"]: item for item in data["lost"]}
        assert "skinning (joints + weights)" in lost, (fmt, data)
        assert "export_fbx" in lost["skinning (joints + weights)"]["approximation"]


def test_p3_intent_preserving_stl_ply(kiln, tmp_path):
    _cube(kiln)
    stl = kiln.op({"op": "interop_intent_preserving", "format": "stl",
                   "path": str(tmp_path / "cube.stl")})["data"]
    assert stl["written"] is True
    assert "geometry" in stl["preserved"]
    assert "UVs" not in stl["preserved"]
    ply = kiln.op({"op": "interop_intent_preserving", "format": "ply",
                   "path": str(tmp_path / "cube.ply")})["data"]
    assert ply["written"] is True
    assert "UVs" not in ply["preserved"]  # the cube has no UVs to preserve
    assert "normals" in ply["preserved"]


# ---------------------------------------------------------------------------
# Round-trip gate: every supported format, by default
# ---------------------------------------------------------------------------


def test_p3_roundtrip_gate_defaults_cover_all_formats(kiln, tmp_path):
    _cube(kiln)
    _sphere(kiln)
    data = kiln.op({"op": "interop_roundtrip_gate",
                    "dir": str(tmp_path / "rt")})["data"]
    names = [f["format"] for f in data["formats"]]
    assert names == ["glb", "fbx", "obj", "step", "iges",
                     "usd", "usdz", "abc", "stl", "ply"]
    assert data["pass"] is True
    by_format = {f["format"]: f for f in data["formats"]}
    for name in ("glb", "fbx", "obj", "step", "iges", "usd", "usdz",
                 "abc", "stl", "ply"):
        assert by_format[name]["pass"] is True, by_format[name]
        assert by_format[name]["triangles_before"] == \
            by_format[name]["triangles_after"]
        assert by_format[name]["volume_error"] < 1e-6
        assert by_format[name]["bounds_error"] < 1e-6
    # The merge formats report one mesh back; the gate compares
    # triangles/volume/bounds for them, not the mesh count.
    for name in ("iges", "stl", "ply"):
        assert by_format[name]["meshes_after"] == 1
    for name in ("glb", "fbx", "obj", "step", "usd", "usdz", "abc"):
        assert by_format[name]["meshes_after"] == 2


def _saved_scene(kiln, tmp_path):
    kiln.save(str(tmp_path / "scene.json"))
    return json.loads((tmp_path / "scene.json").read_text())


def _node_by_name(scene, name):
    return next(n for n in scene["nodes"] if n["name"] == name)


def test_p3_assimp_fbx_import_translations_correct(kiln, tmp_path):
    """Regression test for the FBX import translation bug (fixed
    Dec 11, 2026 at Jesse's order; this test previously pinned the
    bug as `test_p3_known_bug_assimp_fbx_import_reads_unit_translations`).

    Root cause: assimp's `aiMatrix4x4::Decompose` takes
    (scaling, rotation, position), and `split_matrix` passed
    (position, rotation, scaling) — so every imported node read its
    scale as its translation ([1, 1, 1] for an unscaled kiln cube,
    [100, 100, 100] for a Blender cube) and its translation as its
    scale ([0, 0, 0] here). Positions were always correct (±0.5);
    the cleanroom FBX reader never had the bug.
    """
    _cube(kiln)
    path = tmp_path / "cube.fbx"
    kiln.op({"op": "export_fbx", "path": str(path)})
    kiln.op({"op": "new"})
    kiln.op({"op": "import_fbx", "path": str(path)})
    scene = _saved_scene(kiln, tmp_path)
    mesh = scene["meshes"][0]
    xs = [p[0] for p in mesh["positions"]]
    assert min(xs) == pytest.approx(-0.5)
    assert max(xs) == pytest.approx(0.5)
    assert not any(n["translation"] == [1.0, 1.0, 1.0]
                   for n in scene["nodes"]), scene["nodes"]
    group = _node_by_name(scene, "Cube")
    assert group["translation"] == [0.0, 0.0, 0.0]
    assert group["scale"] == [1.0, 1.0, 1.0]
    # The mesh node under the group is identity: the transform is
    # applied exactly once, not once per node.
    mesh_node = next(n for n in scene["nodes"] if n["type"] == "mesh")
    assert mesh_node["translation"] == [0.0, 0.0, 0.0]
    assert mesh_node["scale"] == [1.0, 1.0, 1.0]

    # A translated cube keeps its translation, once.
    kiln.op({"op": "new"})
    kiln.op({"op": "create", "primitive": "cube", "name": "Solo",
             "translation": [3.0, 1.0, -2.0]})
    kiln.op({"op": "export_fbx", "path": str(path)})
    kiln.op({"op": "new"})
    kiln.op({"op": "import_fbx", "path": str(path)})
    scene = _saved_scene(kiln, tmp_path)
    solo = _node_by_name(scene, "Solo")
    assert solo["translation"] == [3.0, 1.0, -2.0]
    assert solo["scale"] == [1.0, 1.0, 1.0]


def test_p3_assimp_fbx_import_nested_hierarchy(kiln, tmp_path):
    """Distinct translations per level survive import, parented as a
    chain. Before the fix the swap exchanged every translation with
    its scale, nested mesh nodes were reparented to the top group,
    and plain hierarchy empties were dropped with their transforms.
    """
    kiln.op({"op": "create", "primitive": "empty", "name": "Root",
             "translation": [1.0, 2.0, 3.0]})
    kiln.op({"op": "create", "primitive": "cube", "name": "Child",
             "translation": [0.25, -0.5, 0.75], "scale": [2.0, 1.0, 0.5]})
    kiln.op({"op": "parent", "target": "Child", "parent": "Root"})
    path = tmp_path / "nested.fbx"
    kiln.op({"op": "export_fbx", "path": str(path)})
    kiln.op({"op": "new"})
    kiln.op({"op": "import_fbx", "path": str(path)})
    scene = _saved_scene(kiln, tmp_path)
    root = _node_by_name(scene, "Root")
    child = _node_by_name(scene, "Child")
    assert root["translation"] == [1.0, 2.0, 3.0]
    assert child["translation"] == [0.25, -0.5, 0.75]
    assert child["scale"] == [2.0, 1.0, 0.5]
    assert scene["nodes"][child["parent"]]["name"] == "Root"

    # Three-deep mesh hierarchy: each level keeps its own transform
    # and its place in the chain.
    kiln.op({"op": "new"})
    kiln.op({"op": "create", "primitive": "cube", "name": "ParentCube",
             "translation": [1.0, 0.0, 0.0]})
    kiln.op({"op": "create", "primitive": "cube", "name": "ChildCube",
             "translation": [0.0, 2.0, 0.0], "scale": [0.5, 0.5, 0.5]})
    kiln.op({"op": "create", "primitive": "cube", "name": "GrandCube",
             "translation": [0.0, 0.0, 4.0]})
    kiln.op({"op": "parent", "target": "ChildCube", "parent": "ParentCube"})
    kiln.op({"op": "parent", "target": "GrandCube", "parent": "ChildCube"})
    kiln.op({"op": "export_fbx", "path": str(path)})
    kiln.op({"op": "new"})
    kiln.op({"op": "import_fbx", "path": str(path)})
    scene = _saved_scene(kiln, tmp_path)
    parent = _node_by_name(scene, "ParentCube")
    child = _node_by_name(scene, "ChildCube")
    grand = _node_by_name(scene, "GrandCube")
    assert parent["translation"] == [1.0, 0.0, 0.0]
    assert child["translation"] == [0.0, 2.0, 0.0]
    assert child["scale"] == [0.5, 0.5, 0.5]
    assert grand["translation"] == [0.0, 0.0, 4.0]
    assert scene["nodes"][child["parent"]]["name"] == "ParentCube"
    assert scene["nodes"][grand["parent"]]["name"] == "ChildCube"
    # World origin of GrandCube: [1,0,0] + [0,2,0] + 0.5*[0,0,4].
    world = [parent["translation"][i] + child["translation"][i]
             + child["scale"][i] * grand["translation"][i]
             for i in range(3)]
    assert world == pytest.approx([1.0, 2.0, 2.0])


BLENDER = os.path.expanduser(
    "~/workspace/.tmp-blender-test/blender-5.2.0-linux-x64/blender")


@pytest.mark.skipif(not os.path.exists(BLENDER),
                    reason="Blender binary not on this host")
def test_p3_assimp_fbx_import_blender_written(kiln, tmp_path):
    """A Blender-written FBX imports at real size, in metres.

    History: before the P3 fix this read translation [100, 100, 100]
    — the centimetre scale — and scale [100, 300, -200], the
    position. After P3 it read translation [100, 300, -200] (x, z,
    -y in centimetres) with scale [100, 100, 100] and positions ±1:
    correct numbers in the file's centimetre units, but the scene
    is metres, so the cube landed 100x too far out. v4.5 converts
    by the declared UnitScaleFactor (1.0 = centimetres): the cube
    now arrives at [1, 3, -2] m, positions ±0.01, node scale
    [100, 100, 100] unchanged (scale is unitless and carries the
    centimetre geometry to metre world size).
    """
    script = tmp_path / "make_fbx.py"
    script.write_text(
        "import bpy\n"
        "bpy.ops.wm.read_factory_settings(use_empty=True)\n"
        "bpy.ops.mesh.primitive_cube_add(size=2.0, location=(1.0, 2.0, 3.0))\n"
        "bpy.context.active_object.name = 'BlenderCube'\n"
        "bpy.ops.export_scene.fbx(filepath=%r)\n"
        % str(tmp_path / "blender_cube.fbx"))
    subprocess.run([BLENDER, "-b", "--python", str(script)],
                   check=True, capture_output=True, timeout=300)
    data = kiln.op({"op": "import_fbx",
                    "path": str(tmp_path / "blender_cube.fbx")})["data"]
    assert data["unit_scale_factor"] == pytest.approx(1.0)
    assert data["metres_per_unit"] == pytest.approx(0.01)
    scene = _saved_scene(kiln, tmp_path)
    cube = _node_by_name(scene, "BlenderCube")
    assert cube["translation"] == pytest.approx([1.0, 3.0, -2.0])
    assert cube["scale"] == pytest.approx([100.0, 100.0, 100.0])
    xs = [p[0] for p in scene["meshes"][0]["positions"]]
    assert min(xs) == pytest.approx(-0.01)
    assert max(xs) == pytest.approx(0.01)


def test_p3_roundtrip_gate_stl_ply_explicit(kiln, tmp_path):
    _cube(kiln)
    data = kiln.op({"op": "interop_roundtrip_gate",
                    "formats": ["stl", "ply"],
                    "dir": str(tmp_path / "rt")})["data"]
    assert data["pass"] is True
    assert len(data["formats"]) == 2
    for f in data["formats"]:
        assert f["pass"] is True, f
        assert f["triangles_before"] == 12
        assert f["triangles_after"] == 12
        assert f["meshes_after"] == 1


def test_p3_roundtrip_gate_unknown_format_reported(kiln, tmp_path):
    _cube(kiln)
    data = kiln.op({"op": "interop_roundtrip_gate",
                    "formats": ["stl", "nope"],
                    "dir": str(tmp_path / "rt")})["data"]
    assert data["pass"] is False
    assert data["formats"][0]["pass"] is True
    assert data["formats"][1]["pass"] is False
    assert data["formats"][1]["error"] == "unknown format"


# ---------------------------------------------------------------------------
# DSL verbs
# ---------------------------------------------------------------------------


def test_p3_dsl_verbs(kiln, tmp_path):
    _cube(kiln)
    stl = tmp_path / "cube.stl"
    reply = kiln.command(f"interop_stl {stl}")
    assert reply["ok"] is True, reply
    assert stl.exists()
    kiln.op({"op": "new"})
    reply = kiln.command(f"interop_stl {stl} read")
    assert reply["ok"] is True, reply
    assert _total_tris(kiln) == 12
    ply = tmp_path / "cube.ply"
    reply = kiln.command(f"interop_ply {ply}")
    assert reply["ok"] is True, reply
    assert ply.exists()
    kiln.op({"op": "new"})
    reply = kiln.command(f"interop_ply {ply} read")
    assert reply["ok"] is True, reply
    assert _total_tris(kiln) == 12
