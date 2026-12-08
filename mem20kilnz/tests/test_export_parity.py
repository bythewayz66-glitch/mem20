"""v1.5 Pillar 2 — export parity (FBX / OBJ / GLB).

One scene, three formats, same asset. The tests check what each format
actually carries by re-importing it and by reading the file itself, not
by trusting the exporter's word for it.

Measured ground truth, assimp 5.3 (see TODO.md, "Pillar 2 — Export
parity"):
- FBX carries geometry, UVs, normals, skinning, diffuse colour, the
  embedded diffuse texture and animation curves. Metallic has no
  FBX/Phong slot and is dropped (named in the export report);
  roughness is mapped to Phong shininess; the emissive colour is in
  the file but assimp writes no EmissiveFactor, so an assimp re-import
  reads emissive 0; the exporter adds Ambient (0.2, 0.2, 0.2) and a
  CreationTimeStamp at second resolution, so FBX exports are compared
  by parsed content, never by byte hash.
- Per-material colour space: a glTF-imported factor (linear) re-exports
  unchanged. Before the tracking existed it darkened 0.477 -> 0.193.
"""

from __future__ import annotations

import hashlib
import json
import struct
import zlib
from pathlib import Path

import pytest

FBX_TIME = 46186158000  # FBX time units per second


def _build_parity_scene(kiln):
    """Textured, rigged, animated cube. The same builder feeds all three
    formats, so a difference between them is a format/exporter fact."""
    kiln.op({"op": "new"})
    kiln.op({"op": "create", "primitive": "cube", "name": "Box", "size": [1, 1, 1]})
    kiln.op({"op": "uv_box"})
    kiln.op({"op": "texture_create", "name": "T_Checker", "kind": "checker",
             "size": 64, "cells": 8})
    kiln.op({"op": "set_texture", "target": "Box", "slot": "base_color",
             "texture": "T_Checker"})
    kiln.op({"op": "color", "albedo": [0.8, 0.2, 0.1], "roughness": 0.35,
             "metallic": 0.7, "emission": 0.5})
    kiln.op({"op": "create", "primitive": "bone", "name": "B1",
             "translation": [-0.4, 0, 0]})
    kiln.op({"op": "create", "primitive": "bone", "name": "B2",
             "translation": [0.4, 0, 0]})
    kiln.op({"op": "select", "target": "Box"})
    kiln.op({"op": "skin", "bones": ["B1", "B2"], "falloff": 0.6})
    kiln.op({"op": "clip_create", "name": "bob", "fps": 30})
    kiln.op({"op": "key", "target": "Box", "frame": 1, "translation": [0, 0, 0]})
    kiln.op({"op": "key", "target": "Box", "frame": 31, "translation": [2, 0, 0]})


def _glb_json(path: Path) -> dict:
    raw = path.read_bytes()
    assert raw[:4] == b"glTF"
    off = 12
    while off < len(raw):
        length, ctype = struct.unpack_from("<II", raw, off)
        off += 8
        if ctype == 0x4E4F534A:  # JSON
            return json.loads(raw[off:off + length].decode("utf-8"))
        off += length
    raise AssertionError("no JSON chunk in GLB")


def _mesh_nodes(kiln):
    return [n for n in kiln.call("describe", {})["nodes"] if n["type"] == "mesh"]


# --- minimal FBX 7.5 binary reader (64-bit node headers) -----------------
# Only what the parity checks need: material Properties70, Skin deformers,
# animation curve keys, and whether a UV layer and an embedded PNG exist.
# It reads the file as written; it does not trust the exporter's report.

def _fbx_props(data: bytes, pos: int, plist_len: int):
    end = pos + plist_len
    props = []
    while pos < end:
        t = data[pos:pos + 1]
        pos += 1
        if t == b"Y":
            v = struct.unpack("<h", data[pos:pos + 2])[0]; pos += 2
        elif t == b"C":
            v = data[pos] != 0; pos += 1
        elif t == b"I":
            v = struct.unpack("<i", data[pos:pos + 4])[0]; pos += 4
        elif t == b"F":
            v = struct.unpack("<f", data[pos:pos + 4])[0]; pos += 4
        elif t == b"D":
            v = struct.unpack("<d", data[pos:pos + 8])[0]; pos += 8
        elif t == b"L":
            v = struct.unpack("<q", data[pos:pos + 8])[0]; pos += 8
        elif t in (b"S", b"R"):
            ln = struct.unpack("<I", data[pos:pos + 4])[0]; pos += 4
            v = data[pos:pos + ln]; pos += ln
        elif t in (b"f", b"d", b"l", b"i", b"b"):
            ln, enc, clen = struct.unpack("<III", data[pos:pos + 12]); pos += 12
            raw = data[pos:pos + clen]; pos += clen
            if enc == 1:
                raw = zlib.decompress(raw)
            fmt = {"f": "f", "d": "d", "l": "q", "i": "i", "b": "?"}[t.decode()]
            v = list(struct.unpack("<%d%s" % (ln, fmt), raw))
        else:
            raise ValueError("unknown FBX property type %r" % t)
        props.append(v)
    return props, pos


def _fbx_node(data: bytes, pos: int):
    end_off, _nprops, plist_len = struct.unpack("<QQQ", data[pos:pos + 24])
    pos += 24
    nlen = data[pos]; pos += 1
    name = data[pos:pos + nlen].decode("latin1"); pos += nlen
    props, pos = _fbx_props(data, pos, plist_len)
    children = []
    if end_off:
        while pos < end_off:
            if data[pos:pos + 25] == b"\x00" * 25:
                pos = end_off
                break
            child, pos = _fbx_node(data, pos)
            children.append(child)
        pos = end_off
    return (name, props, children), pos


def _fbx_tree(path: Path):
    data = path.read_bytes()
    # FBX binary magic: "Kaydara FBX Binary  " (20 bytes) then NUL.
    assert data[:20] == b"Kaydara FBX Binary  ", "not an FBX binary file"
    assert struct.unpack("<I", data[23:27])[0] == 7500, "expected FBX 7.5"
    pos = 27
    nodes = []
    while pos < len(data):
        if data[pos:pos + 25] == b"\x00" * 25:
            break
        node, pos = _fbx_node(data, pos)
        nodes.append(node)
    return nodes, data


def _walk(nodes, name):
    for node in nodes:
        if node[0] == name:
            yield node
        yield from _walk(node[2], name)


def _fbx_material_props(nodes):
    """name -> value of every Properties70 entry on the Material.

    A P entry is [name, type, label, flags, value...]; a vector property
    has several values after index 4, so those come back as a list.
    """
    out = {}
    for mat in _walk(nodes, "Material"):
        for child in mat[2]:
            if child[0] != "Properties70":
                continue
            for prop in child[2]:
                vals = prop[1]
                if len(vals) >= 5 and isinstance(vals[0], bytes):
                    out[vals[0].decode("latin1")] = (
                        vals[4] if len(vals) == 5 else list(vals[4:])
                    )
    return out


def _fbx_animation_curves(nodes):
    """id -> (key times in seconds, key values) for every AnimationCurve."""
    curves = {}
    for node in _walk(nodes, "AnimationCurve"):
        times, values = [], []
        for child in node[2]:
            if child[0] == "KeyTime":
                times = [t / FBX_TIME for t in child[1][0]]
            if child[0] == "KeyValueFloat":
                values = child[1][0]
        curves[node[1][0] if node[1] else "?"] = (times, values)
    return curves


def _fbx_has_skin(nodes):
    return any(
        node[1] and len(node[1]) >= 3 and node[1][2] == b"Skin"
        for node in _walk(nodes, "Deformer")
    )


def _fbx_has_uv_layer(nodes):
    return any(node[0] == "LayerElementUV" for node in _walk(nodes, "LayerElementUV"))


# --- tests ----------------------------------------------------------------


def test_export_fbx_writes_a_real_fbx(kiln, tmp_path):
    _build_parity_scene(kiln)
    out = tmp_path / "parity.fbx"
    result = kiln.op({"op": "export_fbx", "path": str(out)})
    assert result["ok"] is True
    data = result["data"]
    assert data["meshes"] == 1
    assert data["materials"] == 1
    assert data["textures"] == 1
    assert data["bones"] == 2
    assert data["clips"] == 1
    assert any("metallic" in d for d in data["dropped"]), data["dropped"]

    nodes, raw = _fbx_tree(out)
    assert b"\x89PNG" in raw, "embedded texture bytes are not in the FBX"
    props = _fbx_material_props(nodes)
    # Diffuse is written linear: sRGB 0.8 -> linear 0.6038, 0.2 -> 0.0331,
    # 0.1 -> 0.0100.
    diffuse = props["DiffuseColor"]
    assert diffuse == pytest.approx([0.6038, 0.0331, 0.0100], abs=1e-3), props
    assert "Metallic" not in props, "metallic must not be faked into the FBX"
    assert "Roughness" not in props, "roughness must not be faked into the FBX"
    assert _fbx_has_skin(nodes), "no Skin deformer in the FBX"
    assert _fbx_has_uv_layer(nodes), "no UV layer in the FBX"
    curves = _fbx_animation_curves(nodes)
    # The clip keys frame 1 -> [0,0,0] and frame 31 -> [2,0,0] at fps 30,
    # so the curve runs 1/30s -> 0 to 31/30s -> 2.
    moved = [c for c in curves.values()
             if c[0] == pytest.approx([1 / 30, 31 / 30], abs=1e-9)
             and c[1] == [0.0, 2.0]]
    assert moved, "animation curve 1/30s->0, 31/30s->2 is not in the FBX: %s" % curves


def test_fbx_round_trip_through_kiln_import(kiln, tmp_path):
    _build_parity_scene(kiln)
    out = tmp_path / "parity.fbx"
    kiln.op({"op": "export_fbx", "path": str(out)})
    kiln.op({"op": "new"})
    result = kiln.op({"op": "import", "path": str(out)})
    assert result["ok"] is True
    assert result["data"]["reader"] == "assimp"
    meshes = _mesh_nodes(kiln)
    assert len(meshes) == 1
    assert meshes[0]["faces"] == 12, "a cube is 12 triangles"
    assert meshes[0]["skinned"] is True
    assert kiln.call("describe", {})["bone_count"] == 2
    # Diffuse comes back as the linear value the FBX stored, and the
    # material records that it is linear — so a further export does not
    # convert it again.
    assert meshes[0]["albedo"] == pytest.approx([0.6038, 0.0331, 0.0100], abs=1e-3)
    assert meshes[0]["albedo_space"] == "linear"


def test_colour_space_glb_round_trip_keeps_factor(kiln, tmp_path):
    """The recorded bug: an imported factor 0.477 re-exported as 0.193."""
    kiln.op({"op": "new"})
    kiln.op({"op": "create", "primitive": "cube", "name": "Box"})
    kiln.op({"op": "color", "albedo": [0.5, 0.5, 0.5]})
    first = tmp_path / "first.glb"
    kiln.export(str(first))
    factor = _glb_json(first)["materials"][0]["pbrMetallicRoughness"]["baseColorFactor"]
    assert factor[:3] == pytest.approx([0.2140, 0.2140, 0.2140], abs=1e-3), factor
    kiln.op({"op": "new"})
    kiln.op({"op": "import", "path": str(first)})
    mesh = _mesh_nodes(kiln)[0]
    assert mesh["albedo"] == pytest.approx([0.2140, 0.2140, 0.2140], abs=1e-3)
    assert mesh["albedo_space"] == "linear"
    second = tmp_path / "second.glb"
    kiln.export(str(second))
    again = _glb_json(second)["materials"][0]["pbrMetallicRoughness"]["baseColorFactor"]
    assert again[:3] == pytest.approx(factor[:3], abs=1e-3), (factor, again)


def test_colour_space_survives_scene_save_and_reload(kiln, tmp_path):
    kiln.op({"op": "new"})
    kiln.op({"op": "create", "primitive": "cube", "name": "Box"})
    kiln.op({"op": "color", "albedo": [0.5, 0.5, 0.5]})
    scene = tmp_path / "scene.json"
    kiln.save(str(scene))
    saved = json.loads(scene.read_text())
    assert saved["materials"][0]["albedo_space"] == "srgb"
    kiln.op({"op": "new"})
    kiln.open(str(scene))
    assert _mesh_nodes(kiln)[0]["albedo_space"] == "srgb"


def test_parity_one_scene_three_formats(kiln, tmp_path):
    _build_parity_scene(kiln)
    glb = tmp_path / "parity.glb"
    obj = tmp_path / "parity.obj"
    fbx = tmp_path / "parity.fbx"
    kiln.export(str(glb))
    kiln.op({"op": "export_obj", "path": str(obj)})
    kiln.op({"op": "export_fbx", "path": str(fbx)})

    # GLB re-import: geometry, UVs, texture bytes, skin, joints.
    kiln.op({"op": "new"})
    kiln.op({"op": "import", "path": str(glb)})
    meshes = _mesh_nodes(kiln)
    assert len(meshes) == 1 and meshes[0]["faces"] == 12
    assert meshes[0]["skinned"] is True
    assert meshes[0]["textures"].get("base_color") == "T_Checker"
    glb_doc = _glb_json(glb)
    assert "TEXCOORD_0" in glb_doc["meshes"][0]["primitives"][0]["attributes"]
    assert glb_doc["materials"][0]["pbrMetallicRoughness"]["baseColorTexture"]
    assert glb_doc["skins"][0]["joints"]

    # OBJ re-import: geometry and UVs. OBJ cannot carry skinning or
    # animation — that is the format's limit, named here, not hidden.
    kiln.op({"op": "new"})
    kiln.op({"op": "import", "path": str(obj)})
    meshes = _mesh_nodes(kiln)
    assert len(meshes) == 1 and meshes[0]["faces"] == 12
    assert meshes[0]["skinned"] is False
    obj_text = obj.read_text()
    assert "\nvt " in obj_text
    mtl = (tmp_path / "parity.mtl").read_text()
    assert "map_Kd" in mtl

    # FBX re-import: geometry, skinning, joints, linear diffuse.
    kiln.op({"op": "new"})
    kiln.op({"op": "import", "path": str(fbx)})
    meshes = _mesh_nodes(kiln)
    assert len(meshes) == 1 and meshes[0]["faces"] == 12
    assert meshes[0]["skinned"] is True
    assert kiln.call("describe", {})["bone_count"] == 2
    assert meshes[0]["albedo_space"] == "linear"


def test_determinism_glb_and_obj_byte_identical_fbx_parsed_equal(kiln, tmp_path):
    _build_parity_scene(kiln)
    # One path per format, exported three times: the OBJ file embeds its
    # own .mtl filename, so three different paths would differ by name
    # alone and prove nothing about the exporter.
    g, o, f = tmp_path / "d.glb", tmp_path / "d.obj", tmp_path / "d.fbx"
    glbs, objs, fbxs = [], [], []
    for _ in range(3):
        kiln.export(str(g))
        kiln.op({"op": "export_obj", "path": str(o)})
        kiln.op({"op": "export_fbx", "path": str(f)})
        glbs.append(g.read_bytes())
        objs.append(o.read_bytes() + (tmp_path / "d.mtl").read_bytes())
        fbxs.append(f)
    assert len({hashlib.sha256(b).hexdigest() for b in glbs}) == 1
    assert len({hashlib.sha256(b).hexdigest() for b in objs}) == 1
    # FBX carries a CreationTimeStamp at second resolution, so the bytes
    # differ across seconds by design; the parsed content must not.
    parsed = []
    for f in fbxs:
        nodes, _raw = _fbx_tree(f)
        props = _fbx_material_props(nodes)
        curves = _fbx_animation_curves(nodes)
        parsed.append((props["DiffuseColor"], _fbx_has_skin(nodes),
                       sorted(curves.values())))
    assert parsed[0] == parsed[1] == parsed[2], parsed


def test_export_fbx_reports_dropped_pbr_honestly(kiln, tmp_path):
    _build_parity_scene(kiln)
    out = tmp_path / "honest.fbx"
    result = kiln.op({"op": "export_fbx", "path": str(out)})
    dropped = result["data"]["dropped"]
    assert any("metallic" in d for d in dropped), dropped
    assert any("roughness" in d for d in dropped), dropped
    assert any("EmissiveFactor" in d for d in dropped), dropped
    assert result["data"]["textures"] == 1
    assert "CreationTimeStamp" in result["data"]["notice"]
