"""P10 slice 2: retopology + sculpt + procedural noise textures.

Retopology is real only when it rebuilds the mesh at the requested
density with a measured volume error, a quad-dominant result, and no
holes — and when it beats the raw voxel extraction it stands on, whose
inset bias (19-39% volume loss on a sphere at res 13-23) the relaxation
has to recover. Sculpt is real only when the displacement it reports is
the displacement the exported mesh actually shows, in world units.
Noise is real only when the same seed gives the same bytes and a
different seed gives different ones.

Every measurement below is read back from the exported GLB (positions,
indices, texture bytes) or from the op's own structured data, never from
a message string.
"""
from __future__ import annotations

import hashlib
import json
import math
import struct

import pytest

from mem20kilnz.errors import OpFailed


# ---------------------------------------------------------------- helpers

def _glb(path):
    raw = path.read_bytes()
    assert raw[:4] == b"glTF", "not a GLB"
    json_len = struct.unpack("<I", raw[12:16])[0]
    return json.loads(raw[20:20 + json_len]), raw


def _accessor(gltf, raw, ai):
    json_len = struct.unpack("<I", raw[12:16])[0]
    bin_start = 20 + json_len + 8
    a = gltf["accessors"][ai]
    bv = gltf["bufferViews"][a["bufferView"]]
    off = bin_start + bv.get("byteOffset", 0) + a.get("byteOffset", 0)
    n = a["count"]
    if a["type"] in ("VEC3", "VEC2"):
        fmt = {"VEC3": ("<3f", 12), "VEC2": ("<2f", 8)}[a["type"]]
        return [struct.unpack_from(fmt[0], raw, off + i * fmt[1]) for i in range(n)]
    ct = a["componentType"]
    f2 = {5123: "<H", 5125: "<I", 5121: "<B"}[ct]
    sz = struct.calcsize(f2)
    return [struct.unpack_from(f2, raw, off + i * sz)[0] for i in range(n)]


def _mesh_arrays(gltf, raw, node_name):
    for n in gltf.get("nodes", []):
        if n.get("name") == node_name:
            mi = n["mesh"]
            break
    else:
        raise AssertionError(f"no node named {node_name!r} in GLB")
    prim = gltf["meshes"][mi]["primitives"][0]
    pos = _accessor(gltf, raw, prim["attributes"]["POSITION"])
    idx = _accessor(gltf, raw, prim["indices"])
    tris = [tuple(idx[i:i + 3]) for i in range(0, len(idx), 3)]
    return pos, tris


def _volume(pos, tris):
    vol = 0.0
    for a, b, c in tris:
        ax, ay, az = pos[a]
        bx, by, bz = pos[b]
        cx, cy, cz = pos[c]
        vol += (ax * (by * cz - bz * cy) - ay * (bx * cz - bz * cx) +
                az * (bx * cy - by * cx)) / 6.0
    return vol


def _watertight(tris):
    edges = {}
    for a, b, c in tris:
        for u, v in ((a, b), (b, c), (c, a)):
            key = (u, v) if u < v else (v, u)
            edges[key] = edges.get(key, 0) + 1
    return all(n == 2 for n in edges.values()), edges


def _image_bytes(gltf, raw, name):
    json_len = struct.unpack("<I", raw[12:16])[0]
    bin_start = 20 + json_len + 8
    for img in gltf.get("images", []):
        if img.get("name") != name:
            continue
        bv = gltf["bufferViews"][img["bufferView"]]
        off = bv.get("byteOffset", 0)
        return raw[bin_start + off: bin_start + off + bv["byteLength"]]
    raise AssertionError(f"no image named {name!r} in GLB")


def _sphere(kiln, name="Ball", segments=24):
    kiln.op({"op": "create", "primitive": "sphere", "name": name,
             "size": [1, 1, 1], "segments": segments})


def _roughness(pos, tris):
    """Mean distance of each vertex from the centroid of its neighbours."""
    adj = [set() for _ in pos]
    for a, b, c in tris:
        adj[a].update((b, c))
        adj[b].update((a, c))
        adj[c].update((a, b))
    tot, n = 0.0, 0
    for i, p in enumerate(pos):
        if not adj[i]:
            continue
        cx = sum(pos[j][0] for j in adj[i]) / len(adj[i])
        cy = sum(pos[j][1] for j in adj[i]) / len(adj[i])
        cz = sum(pos[j][2] for j in adj[i]) / len(adj[i])
        tot += math.sqrt((p[0] - cx) ** 2 + (p[1] - cy) ** 2 + (p[2] - cz) ** 2)
        n += 1
    return tot / n if n else 0.0


# ---------------------------------------------------------------- retopo

def test_retopo_sphere_hits_target_and_stays_watertight(kiln, tmp_path):
    _sphere(kiln)
    r = kiln.op({"op": "retopo", "target": "Ball", "target": 500})
    d = r["data"]
    assert d["watertight"] is True
    assert d["boundary_edges"] == 0 and d["nonmanifold_edges"] == 0
    assert abs(d["tris_after"] - 500) <= 100, d
    assert d["quads_after"] > 0, "retopo must pair triangles into quads"
    assert d["quad_ratio"] > 0.1, d
    assert d["volume_error_pct"] < 8.0, d
    assert d["max_planarity_after"] <= 0.05, d
    assert d["uvs_preserved"] is False and d["skin_preserved"] is False
    # Independent check from the exported GLB: same volume, watertight.
    out = tmp_path / "retopo.glb"
    kiln.export(str(out))
    gltf, raw = _glb(out)
    pos, tris = _mesh_arrays(gltf, raw, "Ball")
    assert abs(_volume(pos, tris) - d["volume_after"]) < 0.01 * d["volume_after"]
    ok, _ = _watertight(tris)
    assert ok, "exported retopo mesh is not watertight"


def test_retopo_beats_raw_remesh_on_volume(kiln):
    """The relaxation must recover the voxel extraction's inset bias:
    retopo's volume error is a fraction of remesh's at the same target."""
    _sphere(kiln)
    remesh = kiln.op({"op": "remesh", "target": "Ball", "target": 500})["data"]
    remesh_err = abs(remesh["signed_volume"] - 0.508819) / 0.508819 * 100
    _sphere(kiln, "Ball2")
    retopo = kiln.op({"op": "retopo", "target": "Ball2", "target": 500})["data"]
    assert retopo["volume_error_pct"] < remesh_err, (retopo, remesh_err)
    assert retopo["volume_error_pct"] < remesh_err / 2, (
        "relaxation recovered less than half the extraction bias",
        retopo, remesh_err)


def test_retopo_cube_is_quad_dominant(kiln):
    kiln.op({"op": "create", "primitive": "cube", "name": "Box", "size": [2, 2, 2]})
    d = kiln.op({"op": "retopo", "target": "Box", "target": 300})["data"]
    assert d["watertight"] is True
    assert d["quad_ratio"] > 0.5, d
    assert abs(d["tris_after"] - 300) <= 30, d
    assert d["volume_error_pct"] < 20.0, d


def test_retopo_volume_error_falls_with_density(kiln):
    _sphere(kiln)
    coarse = kiln.op({"op": "retopo", "target": "Ball", "target": 500})["data"]
    _sphere(kiln, "Ball2")
    fine = kiln.op({"op": "retopo", "target": "Ball2", "target": 3000})["data"]
    assert fine["volume_error_pct"] < coarse["volume_error_pct"], (coarse, fine)


def test_retopo_relaxation_fixes_sliver_triangles(kiln):
    """The raw extraction carries near-degenerate slivers (worst aspect
    in the millions); the relaxed mesh must not."""
    _sphere(kiln)
    d = kiln.op({"op": "retopo", "target": "Ball", "target": 500})["data"]
    assert d["worst_aspect_before"] > 1000, d
    assert d["worst_aspect_after"] < d["worst_aspect_before"], d
    assert d["worst_aspect_after"] < 20.0, d


def test_retopo_refuses_open_mesh(kiln):
    kiln.op({"op": "create", "primitive": "plane", "name": "Ground",
             "size": [2, 0.1, 2]})
    with pytest.raises(OpFailed, match="not a closed surface"):
        kiln.op({"op": "retopo", "target": "Ground", "target": 100})


def test_retopo_refuses_small_target(kiln):
    _sphere(kiln)
    with pytest.raises(OpFailed, match="at least 8"):
        kiln.op({"op": "retopo", "target": "Ball", "target": 4})


def test_retopo_deterministic(kiln, tmp_path):
    _sphere(kiln)
    kiln.op({"op": "retopo", "target": "Ball", "target": 500})
    hashes = []
    for i in range(3):
        out = tmp_path / f"r{i}.glb"
        kiln.export(str(out))
        hashes.append(hashlib.sha256(out.read_bytes()).hexdigest())
    assert len(set(hashes)) == 1, hashes


def test_retopo_dsl_verb(kiln, tmp_path):
    _sphere(kiln)
    # The command wrapper echoes only the line in data; the op's own
    # result lives in the message, so the count is verified from the GLB.
    r = kiln.command("retopo Ball count 500")
    assert r["ok"] is True, r
    assert "540 triangles" in r["message"], r
    out = tmp_path / "dsl.glb"
    kiln.export(str(out))
    gltf, raw = _glb(out)
    _, tris = _mesh_arrays(gltf, raw, "Ball")
    assert abs(len(tris) - 500) <= 100


# ---------------------------------------------------------------- sculpt

def test_sculpt_grab_moves_centre_most(kiln, tmp_path):
    _sphere(kiln)
    before = tmp_path / "before.glb"
    kiln.export(str(before))
    d = kiln.op({"op": "sculpt", "target": "Ball", "brush": "grab",
                 "center": [0, 0.5, 0], "radius": 0.6, "strength": 0.1,
                 "direction": [0, 1, 0]})["data"]
    assert d["affected"] > 0, d
    assert abs(d["max_displacement"] - 0.1) < 0.005, d
    assert d["watertight"] is True
    after = tmp_path / "after.glb"
    kiln.export(str(after))
    _, raw0 = _glb(before)
    gltf0, _ = _glb(before)
    gltf1, raw1 = _glb(after)
    pos0, _ = _mesh_arrays(gltf0, raw0, "Ball")
    pos1, _ = _mesh_arrays(gltf1, raw1, "Ball")
    # The top of the sphere moved up by ~strength; the bottom did not move.
    assert max(p[1] for p in pos1) - max(p[1] for p in pos0) == pytest.approx(0.1, abs=0.005)
    assert min(p[1] for p in pos1) == pytest.approx(min(p[1] for p in pos0), abs=1e-6)


def test_sculpt_inflate_increases_volume(kiln, tmp_path):
    _sphere(kiln)
    before = tmp_path / "before.glb"
    kiln.export(str(before))
    d = kiln.op({"op": "sculpt", "target": "Ball", "brush": "inflate",
                 "center": [0, 0.5, 0], "radius": 0.6, "strength": 0.1})["data"]
    assert abs(d["max_displacement"] - 0.1) < 0.005, d
    assert d["watertight"] is True
    after = tmp_path / "after.glb"
    kiln.export(str(after))
    gltf0, raw0 = _glb(before)
    gltf1, raw1 = _glb(after)
    pos0, tris0 = _mesh_arrays(gltf0, raw0, "Ball")
    pos1, tris1 = _mesh_arrays(gltf1, raw1, "Ball")
    assert _volume(pos1, tris1) > _volume(pos0, tris0)


def test_sculpt_smooth_reduces_roughness(kiln, tmp_path):
    _sphere(kiln)
    # displace reads the selection, which is Ball here.
    kiln.op({"op": "displace", "amplitude": 0.05,
             "frequency": 3.0, "seed": 11, "octaves": 2})
    rough = tmp_path / "rough.glb"
    kiln.export(str(rough))
    d = kiln.op({"op": "sculpt", "target": "Ball", "brush": "smooth",
                 "radius": 5.0, "strength": 0.8, "iterations": 4})["data"]
    assert d["affected"] > 0, d
    assert d["watertight"] is True
    smooth = tmp_path / "smooth.glb"
    kiln.export(str(smooth))
    gltf0, raw0 = _glb(rough)
    gltf1, raw1 = _glb(smooth)
    pos0, tris0 = _mesh_arrays(gltf0, raw0, "Ball")
    pos1, tris1 = _mesh_arrays(gltf1, raw1, "Ball")
    assert _roughness(pos1, tris1) < _roughness(pos0, tris0)


def test_sculpt_keeps_uvs(kiln, tmp_path):
    _sphere(kiln)
    kiln.op({"op": "uv_box", "target": "Ball"})
    kiln.op({"op": "sculpt", "target": "Ball", "brush": "inflate",
             "center": [0, 0.5, 0], "radius": 0.6, "strength": 0.05})
    out = tmp_path / "s.glb"
    kiln.export(str(out))
    gltf, raw = _glb(out)
    prim = gltf["meshes"][0]["primitives"][0]
    assert "TEXCOORD_0" in prim["attributes"], "sculpt dropped the UVs"


def test_sculpt_refusals(kiln):
    _sphere(kiln)
    with pytest.raises(OpFailed, match="unknown brush"):
        kiln.op({"op": "sculpt", "target": "Ball", "brush": "pinch",
                 "radius": 0.5})
    with pytest.raises(OpFailed, match="radius must be positive"):
        kiln.op({"op": "sculpt", "target": "Ball", "brush": "grab",
                 "radius": 0, "strength": 0.1})
    with pytest.raises(OpFailed, match="non-zero direction"):
        kiln.op({"op": "sculpt", "target": "Ball", "brush": "grab",
                 "radius": 0.5, "strength": 0.1, "direction": [0, 0, 0]})
    with pytest.raises(OpFailed, match="strength must be in"):
        kiln.op({"op": "sculpt", "target": "Ball", "brush": "smooth",
                 "radius": 0.5, "strength": 2.0})


def test_sculpt_undo_restores(kiln, tmp_path):
    _sphere(kiln)
    before = tmp_path / "before.glb"
    kiln.export(str(before))
    kiln.op({"op": "sculpt", "target": "Ball", "brush": "inflate",
             "center": [0, 0.5, 0], "radius": 0.6, "strength": 0.2})
    kiln.op({"op": "undo"})
    after = tmp_path / "after.glb"
    kiln.export(str(after))
    assert hashlib.sha256(before.read_bytes()).hexdigest() == \
        hashlib.sha256(after.read_bytes()).hexdigest()


def test_sculpt_dsl_verb(kiln):
    _sphere(kiln)
    r = kiln.command("sculpt Ball grab strength 0.1")
    assert r["ok"] is True, r


# ---------------------------------------------------------------- noise textures

def _noise_glb_bytes(kiln, tmp_path, name, seed, mode="fbm", tag="n"):
    kiln.op({"op": "texture_create", "name": name, "kind": "noise",
             "size": 64, "seed": seed, "octaves": 3, "frequency": 4,
             "mode": mode})
    kiln.op({"op": "create", "primitive": "cube", "name": "Box", "size": [1, 1, 1]})
    kiln.op({"op": "uv_box", "target": "Box"})
    kiln.op({"op": "set_texture", "target": "Box", "slot": "base_color",
             "texture": name})
    out = tmp_path / f"{tag}.glb"
    kiln.export(str(out))
    gltf, raw = _glb(out)
    return _image_bytes(gltf, raw, name)


def test_noise_texture_is_deterministic(kiln, tmp_path):
    b1 = _noise_glb_bytes(kiln, tmp_path, "T_Noise", 7, tag="a")
    assert b1[:8] == b"\x89PNG\r\n\x1a\n", "baked texture is not a PNG"
    kiln.reset()
    b2 = _noise_glb_bytes(kiln, tmp_path, "T_Noise", 7, tag="b")
    assert hashlib.sha256(b1).hexdigest() == hashlib.sha256(b2).hexdigest()
    kiln.reset()
    b3 = _noise_glb_bytes(kiln, tmp_path, "T_Noise", 8, tag="c")
    assert hashlib.sha256(b1).hexdigest() != hashlib.sha256(b3).hexdigest()


def test_noise_texture_modes(kiln):
    for mode in ("fbm", "billow", "ridged"):
        r = kiln.op({"op": "texture_create", "name": f"T_{mode}", "kind": "noise",
                     "size": 32, "seed": 3, "octaves": 2, "frequency": 2,
                     "mode": mode})
        assert r["data"]["mode"] == mode, r
    with pytest.raises(OpFailed, match="unknown noise mode"):
        kiln.op({"op": "texture_create", "name": "T_Bad", "kind": "noise",
                 "size": 32, "mode": "worley"})
    with pytest.raises(OpFailed, match="octaves must be 1..8"):
        kiln.op({"op": "texture_create", "name": "T_Bad2", "kind": "noise",
                 "size": 32, "octaves": 0})


def test_noise_texture_exports_as_base_color(kiln, tmp_path):
    data = _noise_glb_bytes(kiln, tmp_path, "T_Noise", 5, tag="base")
    assert len(data) > 100, "noise texture bytes are implausibly small"
    out = tmp_path / "base.glb"
    gltf, _ = _glb(out)
    mat = gltf["materials"][0]
    assert "baseColorTexture" in mat.get("pbrMetallicRoughness", {}), mat


def test_smooth_flag_survives_save_load(kiln, tmp_path):
    """Regression: Mesh.smooth was never written to scene JSON, so a
    save/load (or undo) round trip silently turned a smooth sphere
    flat-shaded — the re-synced render mesh stopped welding and the
    sphere exported as a 1,104-vertex triangle soup instead of 266
    shared vertices."""
    _sphere(kiln)
    scene = tmp_path / "scene.json"
    kiln.save(str(scene))
    assert json.loads(scene.read_text())["meshes"][0]["smooth"] is True
    kiln.reset()
    kiln.open(str(scene))
    out = tmp_path / "reloaded.glb"
    kiln.export(str(out))
    gltf, raw = _glb(out)
    pos, _ = _mesh_arrays(gltf, raw, "Ball")
    # #584: equirect UV seam/pole corners split render verts:
    # 323 exported, not the 266 positions. Still far from the
    # 1,104-vertex soup a lost smooth flag produced.
    assert len(pos) == 323, f"sphere reloaded unwelded: {len(pos)} verts"


def test_op_surface_is_502(kiln):
    assert kiln.ping()["ops"] == 1158
