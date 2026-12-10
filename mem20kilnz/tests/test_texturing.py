"""Texture ops: the v1.5 texturing slice, asserted end to end.

A texture is real only when it survives the whole path: a DSL-built model
gets UVs, a generated or imported image lands in a material slot, the GLB
carries the image bytes and the link, the OBJ carries `vt` lines plus a real
`.mtl`, and a re-import brings the same bytes back. Every test below reads
the bytes on disk rather than trusting the op's message.
"""
from __future__ import annotations

import hashlib
import json
import struct
import zlib
from pathlib import Path

import pytest

from mem20kilnz import validate as V
from mem20kilnz.errors import OpFailed


def _glb(path: Path) -> tuple[dict, bytes]:
    raw = path.read_bytes()
    assert raw[:4] == b"glTF", "not a GLB"
    json_len = struct.unpack("<I", raw[12:16])[0]
    return json.loads(raw[20:20 + json_len]), raw


def _image_bytes(gltf: dict, raw: bytes, name: str) -> bytes:
    json_len = struct.unpack("<I", raw[12:16])[0]
    bin_start = 20 + json_len + 8
    for img in gltf.get("images", []):
        if img.get("name") != name:
            continue
        bv = gltf["bufferViews"][img["bufferView"]]
        off = bv.get("byteOffset", 0)
        return raw[bin_start + off: bin_start + off + bv["byteLength"]]
    raise AssertionError(f"no image named {name!r} in {gltf.get('images')}")


def _png_chunk(kind: bytes, payload: bytes) -> bytes:
    return (struct.pack(">I", len(payload)) + kind + payload +
            struct.pack(">I", zlib.crc32(kind + payload) & 0xFFFFFFFF))


def _make_png(path: Path, width: int, height: int, rgb: tuple[int, int, int]) -> Path:
    """A minimal true-colour PNG, encoded here so the test needs no PIL."""
    ihdr = struct.pack(">IIBBBBB", width, height, 8, 2, 0, 0, 0)
    row = b"\x00" + bytes(rgb) * width
    idat = zlib.compress(row * height)
    path.write_bytes(b"\x89PNG\r\n\x1a\n" + _png_chunk(b"IHDR", ihdr) +
                     _png_chunk(b"IDAT", idat) + _png_chunk(b"IEND", b""))
    return path


def _build_textured_cube(kiln, tmp_path: Path) -> Path:
    kiln.reset()
    kiln.op({"op": "create", "primitive": "cube", "name": "Box", "size": [1, 1, 1]})
    kiln.op({"op": "uv_box", "target": "Box"})
    kiln.op({"op": "texture_create", "name": "T_Checker", "kind": "checker",
             "size": 64, "cells": 8})
    kiln.op({"op": "set_texture", "target": "Box", "slot": "base_color",
             "texture": "T_Checker"})
    out = tmp_path / "box.glb"
    kiln.export(str(out))
    return out


def test_checker_texture_glb_export_has_texture_and_uvs(kiln, tmp_path):
    out = _build_textured_cube(kiln, tmp_path)
    gltf, raw = _glb(out)
    mat = gltf["materials"][0]["pbrMetallicRoughness"]
    assert "baseColorTexture" in mat, "material carries no baseColorTexture"
    tex = gltf["textures"][mat["baseColorTexture"]["index"]]
    img = gltf["images"][tex["source"]]
    assert img["mimeType"] == "image/png"
    assert img["name"] == "T_Checker"
    assert len(_image_bytes(gltf, raw, "T_Checker")) > 0
    prim = gltf["meshes"][0]["primitives"][0]
    assert "TEXCOORD_0" in prim["attributes"], "no UV attribute in the export"
    assert V.validate(out).meshes[0].has_uvs is True


def test_texture_survives_glb_round_trip_byte_identical(kiln, tmp_path):
    first = _build_textured_cube(kiln, tmp_path)
    gltf1, raw1 = _glb(first)
    first_bytes = _image_bytes(gltf1, raw1, "T_Checker")
    kiln.reset()
    res = kiln.op({"op": "import", "path": str(first)})
    assert res["data"]["textures"] == 1, res
    second = tmp_path / "box2.glb"
    kiln.export(str(second))
    gltf2, raw2 = _glb(second)
    mat = gltf2["materials"][0]["pbrMetallicRoughness"]
    assert "baseColorTexture" in mat, "texture link lost across the round trip"
    assert _image_bytes(gltf2, raw2, "T_Checker") == first_bytes, (
        "imported texture bytes differ from the exported ones")


def test_obj_export_writes_vt_and_mtl_with_map_kd(kiln, tmp_path):
    _build_textured_cube(kiln, tmp_path)
    obj = tmp_path / "box.obj"
    kiln.op({"op": "export_obj", "path": str(obj)})
    text = obj.read_text()
    assert "mtllib box.mtl" in text
    vt_lines = [ln for ln in text.splitlines() if ln.startswith("vt ")]
    assert len(vt_lines) == 4, f"expected 4 vt lines, got {len(vt_lines)}"
    face_lines = [ln for ln in text.splitlines() if ln.startswith("f ")]
    assert face_lines and all("/" in ln for ln in face_lines), "faces lack v/vt/vn"
    assert all(len(ln.split()) == 4 for ln in face_lines), "faces are not triangles"
    mtl = (tmp_path / "box.mtl").read_text()
    assert "map_Kd T_Checker.png" in mtl
    assert (tmp_path / "T_Checker.png").exists()
    gltf, raw = _glb(tmp_path / "box.glb")
    assert (tmp_path / "T_Checker.png").read_bytes() == _image_bytes(
        gltf, raw, "T_Checker")


def test_obj_round_trip_keeps_uvs(kiln, tmp_path):
    _build_textured_cube(kiln, tmp_path)
    obj = tmp_path / "box.obj"
    kiln.op({"op": "export_obj", "path": str(obj)})
    kiln.reset()
    res = kiln.op({"op": "import_obj", "path": str(obj)})
    assert res["data"]["had_uvs"] is True, res
    out = tmp_path / "box_rt.glb"
    kiln.export(str(out))
    assert V.validate(out).meshes[0].has_uvs is True


def test_texture_import_png_and_budget_cap(kiln, tmp_path):
    src = _make_png(tmp_path / "red.png", 32, 16, (200, 30, 30))
    kiln.reset()
    kiln.op({"op": "create", "primitive": "cube", "name": "Box", "size": [1, 1, 1]})
    res = kiln.op({"op": "texture_import", "path": str(src), "target": "Box"})
    assert res["data"]["width"] == 32 and res["data"]["height"] == 16, res
    assert res["data"]["mime"] == "image/png"
    # A 2049-wide header exceeds the normal role cap of 1024.
    wide = _make_png(tmp_path / "wide.png", 2049, 1, (0, 0, 0))
    with pytest.raises(OpFailed) as exc:
        kiln.op({"op": "texture_import", "path": str(wide), "target": "Box"})
    assert "1024" in str(exc.value)
    # A text file is not an image at all.
    bad = tmp_path / "not.png"
    bad.write_text("this is not a png")
    with pytest.raises(OpFailed) as exc:
        kiln.op({"op": "texture_import", "path": str(bad), "target": "Box"})
    assert "PNG or JPEG" in str(exc.value)


def test_uv_planar_and_gradient_via_dsl(kiln, tmp_path):
    kiln.reset()
    kiln.command("create plane Ground size 2 1 2")
    kiln.command("uv_planar Ground y")
    kiln.command("texture_create T_Grad gradient 32")
    kiln.command("set_texture Ground base_color T_Grad")
    out = tmp_path / "ground.glb"
    kiln.export(str(out))
    gltf, _ = _glb(out)
    mat = gltf["materials"][0]["pbrMetallicRoughness"]
    assert "baseColorTexture" in mat
    assert V.validate(out).meshes[0].has_uvs is True


def test_bad_texture_calls_are_refused(kiln):
    kiln.reset()
    kiln.op({"op": "create", "primitive": "cube", "name": "Box", "size": [1, 1, 1]})
    with pytest.raises(OpFailed) as exc:
        kiln.op({"op": "set_texture", "target": "Box", "slot": "base_color",
                 "texture": "NoSuchTexture"})
    assert "NoSuchTexture" in str(exc.value)
    kiln.op({"op": "texture_create", "name": "T_OK", "kind": "checker", "size": 16})
    with pytest.raises(OpFailed) as exc:
        kiln.op({"op": "set_texture", "target": "Box", "slot": "sparkle",
                 "texture": "T_OK"})
    assert "sparkle" in str(exc.value)
    with pytest.raises(OpFailed) as exc:
        kiln.op({"op": "texture_create", "name": "T_Big", "kind": "checker",
                 "size": 2048, "role": "small"})
    assert "512" in str(exc.value)


def test_save_and_open_preserve_the_texture(kiln, tmp_path):
    _build_textured_cube(kiln, tmp_path)
    scene = tmp_path / "scene.json"
    kiln.save(str(scene))
    kiln.reset()
    kiln.open(str(scene))
    out = tmp_path / "reopened.glb"
    kiln.export(str(out))
    gltf, raw = _glb(out)
    assert "baseColorTexture" in gltf["materials"][0]["pbrMetallicRoughness"]
    assert len(_image_bytes(gltf, raw, "T_Checker")) > 0
    assert V.validate(out).meshes[0].has_uvs is True


def test_same_build_exports_byte_identical_three_times(kiln, tmp_path):
    _build_textured_cube(kiln, tmp_path)
    hashes = set()
    for i in range(3):
        out = tmp_path / f"det{i}.glb"
        kiln.export(str(out))
        hashes.add(hashlib.sha256(out.read_bytes()).hexdigest())
    assert len(hashes) == 1, f"determinism broken: {hashes}"
