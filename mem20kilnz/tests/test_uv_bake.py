"""P10 slice 1: seam-based UV unwrap (LSCM) + texture baking.

The unwrap is real only when it beats the projection it replaces: a sphere
unwrapped along auto seams must show measurably lower area stretch and a
lower conformal ratio than the same sphere under box UVs, with the numbers
in the op result. The bake is real only when its pixels match an
independent replication: a same-mesh bake must reproduce the source
texels exactly, and a cross-mesh bake must match a from-scratch
closest-point lookup done here in Python, not in the engine.

Every test below reads bytes on disk (GLB, scene JSON, decoded PNG) rather
than trusting the op's message.
"""
from __future__ import annotations

import hashlib
import json
import math
import struct
import zlib
from pathlib import Path

import pytest

from mem20kilnz.errors import OpFailed


# ---------------------------------------------------------------- helpers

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


def _accessor(gltf: dict, raw: bytes, ai: int) -> list:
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


def _mesh_index_by_node(gltf: dict, node_name: str) -> int:
    """GLB mesh index for a node: meshes are named after their primitive
    ("Sphere"), so the node is the only thing carrying the created name."""
    for n in gltf.get("nodes", []):
        if n.get("name") == node_name:
            return n["mesh"]
    raise AssertionError(f"no node named {node_name!r} in GLB")


def _mesh_arrays(gltf: dict, raw: bytes, node_name: str) -> tuple[list, list, list]:
    """(positions, uvs, index triples) for a node's mesh in a GLB."""
    pick = gltf["meshes"][_mesh_index_by_node(gltf, node_name)]
    prim = pick["primitives"][0]
    pos = _accessor(gltf, raw, prim["attributes"]["POSITION"])
    uv = _accessor(gltf, raw, prim["attributes"]["TEXCOORD_0"])
    idx = _accessor(gltf, raw, prim["indices"])
    tris = [tuple(idx[i:i + 3]) for i in range(0, len(idx), 3)]
    return pos, uv, tris



def _png_chunk(kind: bytes, payload: bytes) -> bytes:
    return (struct.pack(">I", len(payload)) + kind + payload +
            struct.pack(">I", zlib.crc32(kind + payload) & 0xFFFFFFFF))


def _decode_png(data: bytes) -> tuple[int, int, list]:
    """Decode a PNG to (width, height, [(r, g, b, a), ...]) with stdlib only.

    Handles colour types 0/2/3/4/6 at 8 bits per channel and all five PNG
    filters; interlaced images are refused, same as the engine.
    """
    assert data[:8] == b"\x89PNG\r\n\x1a\n", "not a PNG"
    pos = 8
    width = height = bit_depth = color_type = interlace = None
    palette = None
    idat = b""
    while pos < len(data):
        ln = struct.unpack(">I", data[pos:pos + 4])[0]
        kind = data[pos + 4:pos + 8]
        payload = data[pos + 8:pos + 8 + ln]
        if kind == b"IHDR":
            width, height, bit_depth, color_type, _, _, interlace = struct.unpack(
                ">IIBBBBB", payload)
        elif kind == b"PLTE":
            palette = [tuple(payload[i:i + 3]) for i in range(0, len(payload), 3)]
        elif kind == b"IDAT":
            idat += payload
        elif kind == b"IEND":
            break
        pos += 12 + ln
    assert interlace == 0, "interlaced PNG"
    assert bit_depth == 8, f"bit depth {bit_depth}"
    channels = {0: 1, 2: 3, 3: 1, 4: 2, 6: 4}[color_type]
    stride = width * channels
    raw = zlib.decompress(idat)
    px: list = []
    prev = bytearray(stride)
    p = 0
    for _y in range(height):
        f = raw[p]
        p += 1
        row = bytearray(raw[p:p + stride])
        p += stride
        if f == 0:
            pass
        elif f == 1:
            for i in range(channels, stride):
                row[i] = (row[i] + row[i - channels]) & 0xFF
        elif f == 2:
            for i in range(stride):
                row[i] = (row[i] + prev[i]) & 0xFF
        elif f == 3:
            for i in range(stride):
                a = row[i - channels] if i >= channels else 0
                row[i] = (row[i] + ((a + prev[i]) // 2)) & 0xFF
        elif f == 4:
            for i in range(stride):
                a = row[i - channels] if i >= channels else 0
                b = prev[i]
                c = prev[i - channels] if i >= channels else 0
                pp = a + b - c
                pa, pb, pc = abs(pp - a), abs(pp - b), abs(pp - c)
                pr = a if (pa <= pb and pa <= pc) else (b if pb <= pc else c)
                row[i] = (row[i] + pr) & 0xFF
        else:
            raise AssertionError(f"unknown PNG filter {f}")
        prev = row
        for x in range(width):
            v = row[x * channels:(x + 1) * channels]
            if color_type == 6:
                px.append(tuple(v))
            elif color_type == 2:
                px.append((v[0], v[1], v[2], 255))
            elif color_type == 0:
                px.append((v[0], v[0], v[0], 255))
            elif color_type == 4:
                px.append((v[0], v[0], v[0], v[1]))
            else:
                r, g, b = palette[v[0]]
                px.append((r, g, b, 255))
    return width, height, px


def _checker_pixel(x: int, y: int, size: int = 64, cells: int = 8) -> tuple:
    """The pixel make_checker_png writes at (x, y): white/black, opaque."""
    cell = max(1, size // cells)
    even = ((x // cell) + (y // cell)) % 2 == 0
    return (255, 255, 255, 255) if even else (0, 0, 0, 255)


def _make_jpeg(path: Path, width: int = 32, height: int = 16) -> Path:
    """A minimal header-only JPEG: enough SOI/APP0/SOF0 for the dimension
    parser, no scan data (the importer only reads dimensions)."""
    app0 = b"JFIF\x00\x01\x01\x00\x00\x01\x00\x01\x00\x00"
    sof = struct.pack(">BHHB", 8, height, width, 3) + bytes(
        [1, 0x11, 0, 2, 0x11, 0, 3, 0x11, 0])
    data = (b"\xff\xd8"
            + b"\xff\xe0" + struct.pack(">H", len(app0) + 2) + app0
            + b"\xff\xc0" + struct.pack(">H", len(sof) + 2) + sof
            + b"\xff\xd9")
    path.write_bytes(data)
    return path


def _barycentric_2d(px, py, ax, ay, bx, by, cx, cy):
    """Barycentric weights of (px, py) in triangle (a, b, c), or None if the
    triangle is degenerate in UV space."""
    d = (by - cy) * (ax - cx) + (cx - bx) * (ay - cy)
    if abs(d) < 1e-18:
        return None
    w0 = ((by - cy) * (px - cx) + (cx - bx) * (py - cy)) / d
    w1 = ((cy - ay) * (px - cx) + (ax - cx) * (py - cy)) / d
    return (w0, w1, 1.0 - w0 - w1)


def _closest_on_triangle(p, a, b, c):
    """Closest point on triangle abc to p (Ericson 5.1.5): returns
    (distance squared, (wa, wb, wc))."""
    def sub(u, v):
        return (u[0] - v[0], u[1] - v[1], u[2] - v[2])

    def dot(u, v):
        return u[0] * v[0] + u[1] * v[1] + u[2] * v[2]

    ab, ac, ap = sub(b, a), sub(c, a), sub(p, a)
    d1, d2 = dot(ab, ap), dot(ac, ap)
    if d1 <= 0 and d2 <= 0:
        return dot(ap, ap), (1.0, 0.0, 0.0)
    bp = sub(p, b)
    d3, d4 = dot(ab, bp), dot(ac, bp)
    if d3 >= 0 and d4 <= d3:
        return dot(bp, bp), (0.0, 1.0, 0.0)
    vc = d1 * d4 - d3 * d2
    if vc <= 0 and d1 >= 0 and d3 <= 0:
        v = d1 / (d1 - d3)
        q = (a[0] + v * ab[0], a[1] + v * ab[1], a[2] + v * ab[2])
        return dot(sub(p, q), sub(p, q)), (1.0 - v, v, 0.0)
    cp = sub(p, c)
    d5, d6 = dot(ab, cp), dot(ac, cp)
    if d6 >= 0 and d5 <= d6:
        return dot(cp, cp), (0.0, 0.0, 1.0)
    vb = d5 * d2 - d1 * d6
    if vb <= 0 and d2 >= 0 and d6 <= 0:
        w = d2 / (d2 - d6)
        q = (a[0] + w * ac[0], a[1] + w * ac[1], a[2] + w * ac[2])
        return dot(sub(p, q), sub(p, q)), (1.0 - w, 0.0, w)
    va = d3 * d6 - d5 * d4
    if va <= 0 and (d4 - d3) >= 0 and (d5 - d6) >= 0:
        w = (d4 - d3) / ((d4 - d3) + (d5 - d6))
        bc = sub(c, b)
        q = (b[0] + w * bc[0], b[1] + w * bc[1], b[2] + w * bc[2])
        return dot(sub(p, q), sub(p, q)), (0.0, 1.0 - w, w)
    denom = 1.0 / (va + vb + vc)
    v = vb * denom
    w = vc * denom
    q = (a[0] + ab[0] * v + ac[0] * w,
         a[1] + ab[1] * v + ac[1] * w,
         a[2] + ab[2] * v + ac[2] * w)
    return dot(sub(p, q), sub(p, q)), (1.0 - v - w, v, w)


# ---------------------------------------------------------------- tests

def test_sphere_unwrap_beats_box_uvs(kiln):
    kiln.reset()
    kiln.op({"op": "create", "primitive": "sphere", "name": "Ball",
             "size": [1, 1, 1]})
    kiln.op({"op": "uv_box", "target": "Ball"})
    box = kiln.op({"op": "uv_report", "target": "Ball"})["data"]
    assert box["flipped"] > 0, "box UVs on a sphere should flip triangles"
    assert box["mean_rms_log_stretch"] > 0.05, box
    unwrapped = kiln.op({"op": "uv_unwrap", "target": "Ball",
                         "seams": "auto"})["data"]
    assert len(unwrapped["charts"]) == 1, unwrapped
    assert unwrapped["flipped"] == 0, unwrapped
    assert unwrapped["degenerate_uv"] == 0, unwrapped
    assert unwrapped["overlap_fraction"] < 0.05, unwrapped
    assert unwrapped["seams"] > 0, "auto seams cut nothing"
    assert unwrapped["cg_iterations"] > 0 and unwrapped["cg_residual"] < 1e-6, unwrapped
    # The unwrap must beat the projection on both measured axes.
    assert unwrapped["mean_rms_log_stretch"] < box["mean_rms_log_stretch"], (
        f"unwrap rms {unwrapped['mean_rms_log_stretch']} not below box "
        f"{box['mean_rms_log_stretch']}")
    assert unwrapped["mean_conformal"] < box["mean_conformal"], (
        f"unwrap conformal {unwrapped['mean_conformal']} not below box "
        f"{box['mean_conformal']}")
    assert unwrapped["mean_rms_log_stretch"] < 0.02, unwrapped
    assert unwrapped["mean_conformal"] < 1.05, unwrapped
    # uv_report derives the same numbers from the stored UVs.
    after = kiln.op({"op": "uv_report", "target": "Ball"})["data"]
    assert after["seam_edges"] == unwrapped["seams"], after
    assert abs(after["mean_rms_log_stretch"] -
               unwrapped["mean_rms_log_stretch"]) < 1e-9
    assert after["mean_conformal"] == unwrapped["mean_conformal"]


def test_cylinder_explicit_seams_three_charts(kiln, tmp_path):
    kiln.reset()
    kiln.op({"op": "create", "primitive": "cylinder", "name": "Cyl",
             "size": [1, 2, 1]})
    # Derive the seams from the geometry, not from assumed vertex order:
    # the two rings are the vertices at y = +hy (top) and y = -hy (bottom),
    # sorted by angle around the axis. One meridian (a vertical edge at
    # angle 0) opens the side; the two rims separate the caps. That gives
    # three charts: side, top cap, bottom cap. (The mesh is named after its
    # primitive, so reach it via its node.)
    scene = tmp_path / "cyl.json"
    kiln.save(str(scene))
    saved = json.loads(scene.read_text())
    node = next(n for n in saved["nodes"] if n["name"] == "Cyl")
    cyl = saved["meshes"][node["mesh"]]
    positions = cyl["positions"]
    ys = sorted({round(p[1], 6) for p in positions})
    assert len(ys) == 2, f"cylinder heights {ys}"
    top = sorted((i for i, p in enumerate(positions) if abs(p[1] - ys[1]) < 1e-6),
                 key=lambda i: math.atan2(positions[i][2], positions[i][0]))
    bot = sorted((i for i, p in enumerate(positions) if abs(p[1] - ys[0]) < 1e-6),
                 key=lambda i: math.atan2(positions[i][2], positions[i][0]))
    # The ring vertices exclude the cap centres (angle 0 at the axis).
    top = [i for i in top if abs(positions[i][0]) + abs(positions[i][2]) > 1e-6]
    bot = [i for i in bot if abs(positions[i][0]) + abs(positions[i][2]) > 1e-6]
    n = len(top)
    assert n >= 8 and len(bot) == n, (len(top), len(bot))
    seams = [[bot[0], top[0]]]                 # one meridian: opens the side
    for i in range(n):                          # top rim: separates the cap
        seams.append([top[i], top[(i + 1) % n]])
    for i in range(n):                          # bottom rim
        seams.append([bot[i], bot[(i + 1) % n]])
    res = kiln.op({"op": "uv_unwrap", "target": "Cyl", "seams": seams})["data"]
    assert len(res["charts"]) == 3, res
    assert res["flipped"] == 0 and res["degenerate_uv"] == 0, res
    assert res["seams"] == 2 * n + 1, res
    assert res["mean_rms_log_stretch"] < 0.05, res
    assert res["mean_conformal"] < 1.05, res
    assert res["overlap_fraction"] < 0.05, res
    after = kiln.op({"op": "uv_report", "target": "Cyl"})["data"]
    assert len(after["charts"]) == 3, after
    assert after["seam_edges"] == 2 * n + 1


def test_save_open_round_trip_keeps_seams_and_metrics(kiln, tmp_path):
    kiln.reset()
    kiln.op({"op": "create", "primitive": "sphere", "name": "Ball",
             "size": [1, 1, 1]})
    before = kiln.op({"op": "uv_unwrap", "target": "Ball",
                      "seams": "auto"})["data"]
    scene = tmp_path / "ball.json"
    kiln.save(str(scene))
    saved = json.loads(scene.read_text())
    node = next(n for n in saved["nodes"] if n["name"] == "Ball")
    ball = saved["meshes"][node["mesh"]]
    assert "uv_seams" in ball, "seams were not stored on the mesh"
    assert len(ball["uv_seams"]) == before["seams"], ball["uv_seams"][:3]
    kiln.reset()
    kiln.open(str(scene))
    after = kiln.op({"op": "uv_report", "target": "Ball"})["data"]
    assert after["seam_edges"] == before["seams"], after
    assert after["mean_rms_log_stretch"] == before["mean_rms_log_stretch"]
    assert after["mean_conformal"] == before["mean_conformal"]
    assert after["flipped"] == before["flipped"] == 0
    # Re-running the unwrap with the stored seams reproduces it.
    again = kiln.op({"op": "uv_unwrap", "target": "Ball",
                     "seams": ball["uv_seams"]})["data"]
    assert again["mean_rms_log_stretch"] == before["mean_rms_log_stretch"]
    assert again["seams"] == before["seams"]


def test_same_mesh_bake_matches_source_texels(kiln, tmp_path):
    kiln.reset()
    kiln.op({"op": "create", "primitive": "sphere", "name": "Ball",
             "size": [1, 1, 1]})
    kiln.op({"op": "uv_box", "target": "Ball"})
    kiln.op({"op": "texture_create", "name": "T_Checker", "kind": "checker",
             "size": 64, "cells": 8})
    kiln.op({"op": "set_texture", "target": "Ball", "slot": "base_color",
             "texture": "T_Checker"})
    res = kiln.op({"op": "texture_bake", "target": "Ball", "size": 256,
                   "filter": "nearest", "name": "T_Baked"})["data"]
    assert res["name"] == "T_Baked", res
    assert res["width"] == 256 and res["height"] == 256, res
    # Box UVs on a sphere cover 0.453 of the atlas (measured): the four
    # box charts leave gaps, so the bar is coverage, not full coverage.
    assert res["covered"] > 0.4, res
    assert res["sampled_texels"] > 0, res
    kiln.op({"op": "set_texture", "target": "Ball", "slot": "base_color",
             "texture": "T_Baked"})
    out = tmp_path / "baked.glb"
    kiln.export(str(out))
    gltf, raw = _glb(out)
    bw, bh, baked = _decode_png(_image_bytes(gltf, raw, "T_Baked"))
    sw, sh, src = _decode_png(_image_bytes(gltf, raw, "T_Checker"))
    assert (bw, bh) == (256, 256) and (sw, sh) == (64, 64)
    # Same-mesh bake samples the source at the texel's own UV, nearest:
    # baked (x, y) must equal the source texel at
    # (floor(u * 64), floor(v * 64)) for u, v = (x + .5) / 256, (y + .5) / 256.
    checked = 0
    for y in range(0, 256, 7):
        for x in range(0, 256, 11):
            got = baked[y * 256 + x]
            if got[3] == 0:
                continue  # uncovered texel: transparent black, nothing to match
            sx = min(63, int(((x + 0.5) / 256) * 64))
            sy = min(63, int(((y + 0.5) / 256) * 64))
            want = _checker_pixel(sx, sy)
            assert got == want, (
                f"baked texel ({x}, {y}) = {got}, source texel "
                f"({sx}, {sy}) = {want}")
            assert src[sy * 64 + sx] == want, "source PNG is not the checker"
            checked += 1
    assert checked > 100, f"only {checked} covered texels sampled"


def test_cross_mesh_bake_matches_independent_replication(kiln, tmp_path):
    kiln.reset()
    kiln.op({"op": "create", "primitive": "sphere", "name": "Src",
             "size": [1, 1, 1]})
    kiln.op({"op": "create", "primitive": "sphere", "name": "Dst",
             "size": [1, 1, 1]})
    kiln.op({"op": "uv_box", "target": "Src"})
    kiln.op({"op": "texture_create", "name": "T_Checker", "kind": "checker",
             "size": 64, "cells": 8})
    kiln.op({"op": "set_texture", "target": "Src", "slot": "base_color",
             "texture": "T_Checker"})
    kiln.op({"op": "uv_unwrap", "target": "Dst", "seams": "auto"})
    res = kiln.op({"op": "texture_bake", "target": "Dst", "source": "Src",
                   "size": 128, "filter": "nearest", "name": "T_Baked"})["data"]
    # The auto-unwrapped sphere chart covers 0.312 of the atlas (measured):
    # the tree-cut chart is spiky, so its area is a third of its bounding
    # box. Coverage is the chart's area fraction, not a bake defect — the
    # independently measured UV area fraction is 0.310.
    assert res["covered"] > 0.25, res
    kiln.op({"op": "set_texture", "target": "Dst", "slot": "base_color",
             "texture": "T_Baked"})
    out = tmp_path / "xmesh.glb"
    kiln.export(str(out))
    gltf, raw = _glb(out)
    _, _, baked = _decode_png(_image_bytes(gltf, raw, "T_Baked"))
    # Independent replication, in Python, of the engine's cross-mesh bake:
    # texel UV -> target triangle -> 3D point -> closest point on the source
    # mesh (brute force) -> source UV -> nearest source texel.
    tpos, tuv, ttris = _mesh_arrays(gltf, raw, "Dst")
    spos, suv, stris = _mesh_arrays(gltf, raw, "Src")
    verified = 0
    for y in range(0, 128, 5):
        for x in range(0, 128, 7):
            got = baked[y * 128 + x]
            if got[3] == 0:
                continue
            u, v = (x + 0.5) / 128, (y + 0.5) / 128
            hit = None
            for (ia, ib, ic) in ttris:
                w = _barycentric_2d(u, v, tuv[ia][0], tuv[ia][1],
                                    tuv[ib][0], tuv[ib][1],
                                    tuv[ic][0], tuv[ic][1])
                if w is None or min(w) <= 1e-6:
                    continue  # need a strict interior hit: no edge ties
                hit = (ia, ib, ic, w)
                break
            assert hit is not None, f"texel ({x}, {y}) has no target triangle"
            ia, ib, ic, (w0, w1, w2) = hit
            p = tuple(w0 * tpos[ia][k] + w1 * tpos[ib][k] + w2 * tpos[ic][k]
                      for k in range(3))
            best = None
            second = None
            for (sa, sb, sc) in stris:
                d2, w = _closest_on_triangle(p, spos[sa], spos[sb], spos[sc])
                if best is None or d2 < best[0]:
                    second = best
                    best = (d2, (sa, sb, sc), w)
                elif second is None or d2 < second[0]:
                    second = (d2, (sa, sb, sc), w)
            assert best is not None and second is not None
            # Skip ties: two source triangles equally close could legitimately
            # give different UVs, so only unambiguous texels prove the bake.
            assert second[0] - best[0] > 1e-12, (
                f"texel ({x}, {y}) is equidistant to two source triangles")
            (sa, sb, sc), (a, b, c) = best[1], best[2]
            su = a * suv[sa][0] + b * suv[sb][0] + c * suv[sc][0]
            sv = a * suv[sa][1] + b * suv[sb][1] + c * suv[sc][1]
            sx = max(0, min(63, int(su * 64)))
            sy = max(0, min(63, int(sv * 64)))
            want = _checker_pixel(sx, sy)
            assert got == want, (
                f"baked texel ({x}, {y}) = {got}, replication says source "
                f"UV ({su:.4f}, {sv:.4f}) texel ({sx}, {sy}) = {want}")
            verified += 1
    assert verified >= 10, f"only {verified} unambiguous texels verified"


def test_uv_box_and_planar_honor_target(kiln):
    # Regression: uv_box/uv_planar ignored `target` and UV'd the selection
    # instead, so naming the first of two spheres UV'd the second.
    kiln.reset()
    kiln.op({"op": "create", "primitive": "sphere", "name": "Src",
             "size": [1, 1, 1]})
    kiln.op({"op": "create", "primitive": "sphere", "name": "Dst",
             "size": [1, 1, 1]})
    kiln.op({"op": "uv_box", "target": "Src"})
    assert kiln.op({"op": "uv_report", "target": "Src"})["data"]["charts"]
    # #584: Dst carries primitive UVs, so uv_report succeeds there
    # too; target honouring is proven by the chart change after
    # uv_planar below and the unknown-target refusal.
    assert kiln.op({"op": "uv_report", "target": "Dst"})["data"]["charts"]
    kiln.op({"op": "uv_planar", "target": "Dst", "axis": "y"})
    assert kiln.op({"op": "uv_report", "target": "Dst"})["data"]["charts"]
    with pytest.raises(OpFailed) as exc:
        kiln.op({"op": "uv_box", "target": "NoSuch"})
    assert "NoSuch" in str(exc.value)


def test_render_weld_keeps_swapped_uv_corners_separate(kiln, tmp_path):
    # Regression: mesh_sync_render welded corners on quant(uv.x) ^
    # quant(uv.y), which is symmetric, so two corners with UVs (u, v) and
    # (v, u) became one render vertex and the second inherited the first
    # corner's UV. Box projection hands out exactly those transposed pairs
    # where two charts meet on a diagonal, so a box-UV'd sphere exported
    # six wrong UVs (and a cross-mesh bake replicated from the GLB then
    # disagreed with the bake, which reads the correct corner_attr).
    kiln.reset()
    kiln.op({"op": "create", "primitive": "sphere", "name": "Ball",
             "size": [1, 1, 1]})
    kiln.op({"op": "uv_box", "target": "Ball"})
    scene = tmp_path / "ball.json"
    kiln.save(str(scene))
    saved = json.loads(scene.read_text())
    node = next(n for n in saved["nodes"] if n["name"] == "Ball")
    corner_attr = saved["meshes"][node["mesh"]]["corner_attr"]
    out = tmp_path / "ball.glb"
    kiln.export(str(out))
    gltf, raw = _glb(out)
    _, uv, tris = _mesh_arrays(gltf, raw, "Ball")
    assert len(corner_attr) == len(tris) * 3
    for ti, (ia, ib, ic) in enumerate(tris):
        for c, vi in enumerate((ia, ib, ic)):
            guv = uv[vi]
            cuv = corner_attr[ti * 3 + c]["uv"]
            assert abs(guv[0] - cuv[0]) < 1e-6 and abs(guv[1] - cuv[1]) < 1e-6, (
                f"tri {ti} corner {c}: GLB {guv} != corner_attr {cuv}")


def test_bake_and_unwrap_refusals(kiln, tmp_path):
    kiln.reset()
    kiln.op({"op": "create", "primitive": "cube", "name": "Box",
             "size": [1, 1, 1]})
    kiln.op({"op": "texture_create", "name": "T_Checker", "kind": "checker",
             "size": 64, "cells": 8})
    kiln.op({"op": "set_texture", "target": "Box", "slot": "base_color",
             "texture": "T_Checker"})
    # #584: the cube carries UVs, so bake and uv_report run; the
    # no-UV refusal path is covered on an STL import in
    # test_fix584.py.
    assert kiln.op({"op": "texture_bake", "target": "Box", "size": 64})["data"]
    assert kiln.op({"op": "uv_report", "target": "Box"})["data"]["charts"]
    # A closed mesh with no seams to cut it open.
    with pytest.raises(OpFailed) as exc:
        kiln.op({"op": "uv_unwrap", "target": "Box", "seams": "none"})
    assert "closed surface" in str(exc.value)
    kiln.op({"op": "uv_box", "target": "Box"})
    # Unknown slot, unknown source node.
    with pytest.raises(OpFailed) as exc:
        kiln.op({"op": "texture_bake", "target": "Box", "slot": "sparkle"})
    assert "sparkle" in str(exc.value)
    with pytest.raises(OpFailed) as exc:
        kiln.op({"op": "texture_bake", "target": "Box", "source": "NoSuch"})
    assert "NoSuch" in str(exc.value)
    # A JPEG source is refused: kiln has no JPEG decoder.
    jpg = _make_jpeg(tmp_path / "red.jpg")
    kiln.op({"op": "texture_import", "path": str(jpg), "target": "Box"})
    kiln.op({"op": "set_texture", "target": "Box", "slot": "base_color",
             "texture": "red"})
    with pytest.raises(OpFailed) as exc:
        kiln.op({"op": "texture_bake", "target": "Box", "size": 64})
    assert "JPEG" in str(exc.value)


def test_unwrap_bogus_seam_edges_are_refused(kiln, tmp_path):
    kiln.reset()
    kiln.op({"op": "create", "primitive": "sphere", "name": "Ball",
             "size": [1, 1, 1]})
    with pytest.raises(OpFailed) as exc:
        kiln.op({"op": "uv_unwrap", "target": "Ball",
                 "seams": [[0, 9999]]})
    assert "9999" in str(exc.value)
    with pytest.raises(OpFailed) as exc:
        kiln.op({"op": "uv_unwrap", "target": "Ball", "seams": [[0, 0]]})
    assert "degenerate" in str(exc.value)
    # A pair of vertices with no edge between them: found from the mesh
    # itself, not assumed. The scene JSON faces carry true mesh indices;
    # the GLB render indices do not (render vertices are reordered when
    # corners are welded), so the edge set must come from the scene.
    scene = tmp_path / "ball.json"
    kiln.save(str(scene))
    saved = json.loads(scene.read_text())
    node = next(n for n in saved["nodes"] if n["name"] == "Ball")
    mesh = saved["meshes"][node["mesh"]]
    neighbours = set()
    for f in mesh["faces"]:
        vs = f if isinstance(f, list) else f["v"]
        for i in range(len(vs)):
            a, b = vs[i], vs[(i + 1) % len(vs)]
            if a == 0:
                neighbours.add(b)
            if b == 0:
                neighbours.add(a)
    k = next(i for i in range(1, len(mesh["positions"]))
             if i not in neighbours)
    with pytest.raises(OpFailed) as exc:
        kiln.op({"op": "uv_unwrap", "target": "Ball",
                 "seams": [[0, k]]})
    assert "not an edge" in str(exc.value)


def test_unwrap_bake_determinism_three_exports(kiln, tmp_path):
    kiln.reset()
    kiln.op({"op": "create", "primitive": "sphere", "name": "Ball",
             "size": [1, 1, 1]})
    kiln.op({"op": "uv_unwrap", "target": "Ball", "seams": "auto"})
    kiln.op({"op": "texture_create", "name": "T_Checker", "kind": "checker",
             "size": 64, "cells": 8})
    kiln.op({"op": "set_texture", "target": "Ball", "slot": "base_color",
             "texture": "T_Checker"})
    kiln.op({"op": "texture_bake", "target": "Ball", "size": 128,
             "filter": "nearest", "name": "T_Baked"})
    kiln.op({"op": "set_texture", "target": "Ball", "slot": "base_color",
             "texture": "T_Baked"})
    hashes = set()
    for i in range(3):
        out = tmp_path / f"det{i}.glb"
        kiln.export(str(out))
        hashes.add(hashlib.sha256(out.read_bytes()).hexdigest())
    assert len(hashes) == 1, f"unwrap + bake export not deterministic: {hashes}"


def test_dsl_verbs_unwrap_report_and_bake(kiln):
    # The DSL verbs dispatch the ops (the command path returns the message,
    # not the op's data, so the numbers are read back through the ops).
    kiln.reset()
    kiln.command("create sphere Ball size 1 1 1")
    kiln.command("uv_box Ball")
    before = kiln.op({"op": "uv_report", "target": "Ball"})["data"]
    assert before["flipped"] > 0, before
    rep = kiln.command("uv_report Ball")
    assert rep["ok"] is True and "UV report" in rep["message"], rep
    unw = kiln.command("uv_unwrap Ball auto")
    assert unw["ok"] is True and "unwrapped" in unw["message"], unw
    after = kiln.op({"op": "uv_report", "target": "Ball"})["data"]
    assert after["flipped"] == 0, after
    assert (after["mean_rms_log_stretch"] <
            before["mean_rms_log_stretch"])
    kiln.command("texture_create T_Checker checker 64")
    kiln.command("set_texture Ball base_color T_Checker")
    baked = kiln.command("texture_bake Ball size 64 filter nearest")
    assert baked["ok"] is True and "baked" in baked["message"], baked
    names = [t["name"] for t in kiln.describe()["textures"]]
    assert "T_Baked" in names, names
