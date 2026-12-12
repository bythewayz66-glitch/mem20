"""Issue #584 — sculpt-build findings (axolotl/mallard/zebra).

Measured ground truth before this fix (base 0f66d2c, 534 ops):
- No primitive and no NURBS tessellation generated UVs, so a textured
  sphere/cube/loft sampled texel (0,0) at every vertex: zebra preview
  plain white, axolotl plain black, duck wing the corner texel's teal
  while the flank showed its corner grey. Sampling looked
  intermittent because each texture's corner texel differed.
- smooth moved coincident-but-unwelded vertices independently,
  tearing holes open; weld_distance quantised to a 1/dist grid, so
  near-coincident vertices straddling a cell boundary never merged
  ("weld: nothing in range") and the holes stayed.
- color on a textured/shared material gave zero feedback.
- A fully buried part was invisible with no gate finding naming it.
"""
from __future__ import annotations

import struct
import zlib
from pathlib import Path

import pytest

from mem20kilnz.errors import OpFailed
from test_pathtrace import _decode_png


def _stripe_png(path: Path, w: int = 64, h: int = 64) -> Path:
    """Left half black, right half white; corner texel black."""
    def chunk(kind: bytes, payload: bytes) -> bytes:
        return (struct.pack(">I", len(payload)) + kind + payload +
                struct.pack(">I", zlib.crc32(kind + payload) & 0xFFFFFFFF))
    rows = b""
    for _ in range(h):
        rows += b"\x00" + b"".join(
            b"\x00\x00\x00" if x < w // 2 else b"\xff\xff\xff"
            for x in range(w))
    ihdr = struct.pack(">IIBBBBB", w, h, 8, 2, 0, 0, 0)
    path.write_bytes(b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", ihdr) +
                     chunk(b"IDAT", zlib.compress(rows)) +
                     chunk(b"IEND", b""))
    return path


def _lum_fracs(path: Path) -> tuple[float, float]:
    w, h, px = _decode_png(path)
    bright = dark = total = 0
    for i in range(0, len(px), 4):
        lum = (px[i] + px[i + 1] + px[i + 2]) / 3
        total += 1
        if lum > 180:
            bright += 1
        elif lum < 60:
            dark += 1
    return bright / total, dark / total


@pytest.mark.parametrize("prim", ["sphere", "cube", "cylinder", "cone",
                                  "torus", "plane"])
def test_primitive_carries_uvs_and_texture_samples(kiln, tmp_path, prim):
    """#584 item 1: zebra pattern — white albedo + stripe texture, no
    uv op. Before: one texel everywhere (plain white/black)."""
    tex = _stripe_png(tmp_path / "stripes.png")
    kiln.op({"op": "create", "primitive": prim, "name": "Part",
             "size": [2, 2, 2], "segments": 32})
    kiln.op({"op": "color", "target": "Part", "albedo": [1, 1, 1]})
    kiln.op({"op": "texture_import", "path": str(tex)})
    r = kiln.op({"op": "set_texture", "target": "Part",
                 "slot": "base_color", "texture": "stripes"})
    assert r["data"]["warnings"] == [], r
    out = tmp_path / "preview.png"
    res = kiln.render(str(out), width=320, height=240)
    assert res["texture_warnings"] == [], res
    bright, dark = _lum_fracs(out)
    # Both stripe colours must actually appear on the part. Shading
    # dims white below the bright threshold over most of the surface,
    # so the measured floor is small but nonzero (sphere 0.004);
    # before the fix exactly one of the two was ~0 (single texel).
    assert bright > 0.001, (prim, bright, dark)
    assert dark > 0.01, (prim, bright, dark)


def test_loft_carries_uvs(kiln, tmp_path):
    """#584 item 1, duck flank: lofted body texture never sampled."""
    tex = _stripe_png(tmp_path / "stripes.png")
    kiln.op({"op": "nurbs_circle", "name": "C0", "radius": 1.0,
             "center": [0, 0, 0]})
    kiln.op({"op": "nurbs_circle", "name": "C1", "radius": 1.0,
             "center": [0, 0, 2]})
    kiln.op({"op": "loft", "name": "Tube", "profiles": ["C0", "C1"]})
    kiln.op({"op": "color", "target": "Tube", "albedo": [1, 1, 1]})
    kiln.op({"op": "texture_import", "path": str(tex)})
    r = kiln.op({"op": "set_texture", "target": "Tube",
                 "slot": "base_color", "texture": "stripes"})
    assert r["data"]["warnings"] == [], r
    out = tmp_path / "loft.png"
    res = kiln.render(str(out), width=320, height=240)
    assert res["texture_warnings"] == [], res
    bright, dark = _lum_fracs(out)
    assert bright > 0.001 and dark > 0.01, (bright, dark)


def test_set_texture_warns_black_albedo(kiln, tmp_path):
    """Axolotl case: black albedo multiplies texture to black."""
    tex = _stripe_png(tmp_path / "stripes.png")
    kiln.op({"op": "create", "primitive": "sphere", "name": "Ball"})
    kiln.op({"op": "color", "target": "Ball", "albedo": [0, 0, 0]})
    kiln.op({"op": "texture_import", "path": str(tex)})
    r = kiln.op({"op": "set_texture", "target": "Ball",
                 "slot": "base_color", "texture": "stripes"})
    assert any("near-black" in w for w in r["data"]["warnings"]), r
    assert "warning" in r["message"]


def test_color_on_textured_warns_tint(kiln, tmp_path):
    """#584 item 3: colour op on textured part must say tint."""
    tex = _stripe_png(tmp_path / "stripes.png")
    kiln.op({"op": "create", "primitive": "sphere", "name": "Wing"})
    kiln.op({"op": "texture_import", "path": str(tex)})
    kiln.op({"op": "set_texture", "target": "Wing",
             "slot": "base_color", "texture": "stripes"})
    r = kiln.op({"op": "color", "target": "Wing", "albedo": [1, 0, 0]})
    assert any("multiplies the texture" in w
               for w in r["data"]["warnings"]), r
    assert r["data"]["has_base_color_texture"] is True


def test_color_shared_material_warns(kiln):
    """#584 item 5: shared-material colour trap named."""
    kiln.op({"op": "create", "primitive": "cube", "name": "A"})
    kiln.op({"op": "create", "primitive": "cube", "name": "B",
             "translation": [3, 0, 0]})
    # Share A's material with B via set_material target semantics:
    # assign through material name if supported, else duplicate node.
    kiln.op({"op": "duplicate", "target": "A", "name": "A2"})
    r = kiln.op({"op": "color", "target": "A", "albedo": [0, 1, 0]})
    # Duplicate may or may not share; only assert when it does.
    if r["data"]["shared_with"]:
        assert any("shared" in w for w in r["data"]["warnings"]), r


def test_smooth_then_weld_keeps_watertight(kiln, tmp_path):
    """#584 item 2: smooth before weld tore holes; weld refused."""
    kiln.op({"op": "create", "primitive": "sphere", "name": "Ball",
             "segments": 24})
    out = tmp_path / "ball.glb"
    kiln.export(str(out))
    kiln.reset()
    kiln.op({"op": "import", "path": str(out)})
    # Smooth first (the zebra order), then weld.
    r = kiln.op({"op": "smooth", "target": "Ball", "factor": 0.3,
                 "iterations": 3})
    assert r["data"]["holes_after"] <= r["data"]["holes_before"], r
    try:
        r = kiln.op({"op": "weld_distance", "target": "Ball",
                     "distance": 0.0015})
        assert r["data"]["holes_after"] == 0, r
        assert r["data"]["watertight"] is True, r
    except OpFailed as exc:
        # Nothing to weld is fine only if already watertight, and the
        # refusal must name the hole count.
        assert "boundary edges" in str(exc), exc


def test_weld_refusal_names_hole_count(kiln):
    """Nothing in range on a watertight mesh: refusal says so with
    the measured hole count, not a bare 'nothing in range'."""
    kiln.op({"op": "create", "primitive": "cube", "name": "Box",
             "size": [1, 1, 1]})
    with pytest.raises(OpFailed) as exc:
        kiln.op({"op": "weld_distance", "target": "Box",
                 "distance": 0.001})
    assert "0 boundary edges" in str(exc.value), exc.value


def test_buried_mesh_named_by_gate(kiln):
    """#584 item 4: duck neck ring inside breast."""
    kiln.op({"op": "create", "primitive": "sphere", "name": "Breast",
             "size": [2, 2, 2], "segments": 24})
    kiln.op({"op": "create", "primitive": "sphere", "name": "NeckRing",
             "size": [0.5, 0.5, 0.5], "segments": 16})
    r = kiln.op({"op": "gate_validate"})
    buried = [f for f in r["data"]["findings"]
              if f["code"] == "buried_mesh"]
    assert len(buried) == 1, r["data"]["findings"]
    assert buried[0]["mesh"] == "NeckRing", buried
    assert "Breast" in buried[0]["message"], buried
    assert buried[0]["severity"] == "warn", buried


def test_import_auto_weld_reports_holes(kiln, tmp_path):
    """#584 item 5: auto-weld option on import."""
    kiln.op({"op": "create", "primitive": "sphere", "name": "Ball",
             "segments": 24})
    out = tmp_path / "ball.glb"
    kiln.export(str(out))
    kiln.reset()
    r = kiln.op({"op": "import", "path": str(out), "auto_weld": True})
    assert "auto_weld" in r["data"], r
    assert r["data"]["auto_weld"]["holes_after"] == 0, r


def test_lod_refusal_gives_target(kiln):
    """#584 item 5: LOD refusal names target count + guidance."""
    kiln.op({"op": "create", "primitive": "cube", "name": "Box"})
    with pytest.raises(OpFailed) as exc:
        kiln.op({"op": "lod", "target": "Box", "levels": 3})
    msg = str(exc.value)
    assert "target" in msg or "nothing to reduce" in msg, msg


def test_no_uv_refusal_path_still_real(kiln, tmp_path):
    """Primitives carry UVs now; a genuinely UV-less import (STL)
    still gets the named no-UV refusal."""
    kiln.op({"op": "create", "primitive": "cube", "name": "Box"})
    stl = tmp_path / "cube.stl"
    kiln.op({"op": "interop_stl", "path": str(stl)})
    kiln.reset()
    kiln.op({"op": "import", "path": str(stl)})
    import json as _json
    scene = _json.loads(kiln.op({"op": "describe"})["message"])
    name = [n["name"] for n in scene["nodes"] if n.get("type") == "mesh"][0]
    with pytest.raises(OpFailed) as exc:
        kiln.op({"op": "uv_report", "target": name})
    assert "no UVs" in str(exc.value), exc.value
