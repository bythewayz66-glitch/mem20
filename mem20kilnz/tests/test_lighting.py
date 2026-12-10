"""v1.5 Pillar 4 — Lighting.

A light is real scene data, not a name list: type, sRGB colour,
intensity, range and (for Spot) the cone angle travel with the node
through scene JSON, GLB (KHR_lights_punctual), FBX and the software
renderer. Every test below reads the file or the render back rather
than trusting the op's message.

Measured ground truth, recorded here so a regression has to argue
with a number:
- Before this pillar the GLB and FBX exporters skipped Light nodes
  entirely, so lighting never exported at all.
- Before this pillar the renderer's Sun direction had the wrong sign:
  a cube with a default Sun rendered DARKER (whole-image mean 10.89)
  than the same cube with no lights (11.14). The direction to the
  light is the negation of the travel direction; for the default Sun
  rotation {-50, 30, 0} that gives (0.32, 0.77, 0.56), matching the
  old no-light fallback (0.45, 0.82, 0.35).
- FBX carries lights as effective colour (linear colour x intensity)
  as one value — colour/intensity separation is not recoverable
  through assimp — and carries no range at all (assimp 5.3's aiLight
  has no range/distance field). Both are named in the export report.
- Baking / IBL is deferred, not faked: every light is live, and
  light_report says so.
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


def _glb(path: Path) -> dict:
    raw = path.read_bytes()
    assert raw[:4] == b"glTF", "not a GLB"
    json_len = struct.unpack("<I", raw[12:16])[0]
    return json.loads(raw[20:20 + json_len])


def _srgb_to_linear(c: float) -> float:
    if c <= 0.04045:
        return c / 12.92
    return ((c + 0.055) / 1.055) ** 2.4


def _build_lit_scene(kiln) -> None:
    """Cube (size 2) lit by one Sun, one Point, one Spot."""
    kiln.op({"op": "new"})
    kiln.op({"op": "create", "primitive": "cube", "name": "Box", "size": [2, 2, 2]})
    kiln.op({"op": "light_add", "type": "sun", "name": "Sun",
             "color": [1, 0.96, 0.9], "intensity": 2})
    kiln.op({"op": "light_add", "type": "point", "name": "Pt",
             "translation": [0, 4, 0], "color": [1, 0, 0],
             "intensity": 3, "range": 10})
    kiln.op({"op": "light_add", "type": "spot", "name": "Sp",
             "translation": [0, 4, 0], "rotation": [-90, 0, 0],
             "color": [0.2, 0.6, 1], "intensity": 2,
             "angle": 45, "range": 12})


def _lights(kiln) -> list[dict]:
    return kiln.op({"op": "light_report"})["data"]["lights"]


def _light_by_name(kiln, name: str) -> dict:
    for light in _lights(kiln):
        if light["name"] == name:
            return light
    raise AssertionError(f"no light named {name!r} in {_lights(kiln)}")


def _png_center_mean(path: Path) -> tuple[float, float, float]:
    """Mean RGB of the centre region of a render PNG, with real PNG
    unfiltering (filters 0-4). The cube sits centre-frame; a whole-image
    mean is dominated by the backdrop and hides the light entirely."""
    raw = path.read_bytes()
    pos = 8
    w = h = None
    idat = b""
    while pos < len(raw):
        ln = struct.unpack(">I", raw[pos:pos + 4])[0]
        kind = raw[pos + 4:pos + 8]
        data = raw[pos + 8:pos + 8 + ln]
        if kind == b"IHDR":
            w, h = struct.unpack(">II", data[:8])
        elif kind == b"IDAT":
            idat += data
        pos += 12 + ln
    px = zlib.decompress(idat)
    stride = w * 4
    out = bytearray(w * h * 4)
    prev = bytearray(stride)
    p = 0
    for y in range(h):
        f = px[p]
        p += 1
        row = bytearray(px[p:p + stride])
        p += stride
        if f == 1:
            for i in range(4, stride):
                row[i] = (row[i] + row[i - 4]) & 0xFF
        elif f == 2:
            for i in range(stride):
                row[i] = (row[i] + prev[i]) & 0xFF
        elif f == 3:
            for i in range(stride):
                a = row[i - 4] if i >= 4 else 0
                row[i] = (row[i] + ((a + prev[i]) >> 1)) & 0xFF
        elif f == 4:
            for i in range(stride):
                a = row[i - 4] if i >= 4 else 0
                b = prev[i]
                c = prev[i - 4] if i >= 4 else 0
                pa, pb, pc = abs(b - c), abs(a - c), abs(a + b - 2 * c)
                pr = a if (pa <= pb and pa <= pc) else (b if pb <= pc else c)
                row[i] = (row[i] + pr) & 0xFF
        out[y * stride:(y + 1) * stride] = row
        prev = row
    tot = [0, 0, 0]
    n = 0
    for y in range(30, 90):
        for x in range(40, 120):
            i = (y * w + x) * 4
            tot[0] += out[i]
            tot[1] += out[i + 1]
            tot[2] += out[i + 2]
            n += 1
    return tuple(round(t / n, 2) for t in tot)


def test_light_add_creates_sun_point_spot(kiln):
    _build_lit_scene(kiln)
    report = kiln.op({"op": "light_report"})["data"]
    assert report["count"] == 3
    assert (report["sun"], report["point"], report["spot"]) == (1, 1, 1)
    sun = _light_by_name(kiln, "Sun")
    assert sun["type"] == "sun"
    assert sun["color"] == pytest.approx([1, 0.96, 0.9], abs=1e-3)
    assert sun["intensity"] == pytest.approx(2.0)
    assert sun["baked"] is False
    pt = _light_by_name(kiln, "Pt")
    assert pt["type"] == "point"
    assert pt["range"] == pytest.approx(10.0)
    sp = _light_by_name(kiln, "Sp")
    assert sp["type"] == "spot"
    assert sp["angle_deg"] == pytest.approx(45.0)
    assert sp["range"] == pytest.approx(12.0)


def test_light_add_via_dsl(kiln):
    kiln.op({"op": "new"})
    kiln.command("light_add spot Key")
    assert _light_by_name(kiln, "Key")["type"] == "spot"
    kiln.command("light_set Key intensity 2")
    assert _light_by_name(kiln, "Key")["intensity"] == pytest.approx(2.0)
    assert kiln.op({"op": "light_report"})["data"]["count"] == 1


def test_light_create_spot_via_create_op(kiln):
    kiln.op({"op": "new"})
    kiln.op({"op": "create", "primitive": "spot", "name": "S",
             "translation": [0, 3, 0], "angle": 30})
    assert _light_by_name(kiln, "S")["angle_deg"] == pytest.approx(30.0)


def test_light_set_updates_and_refuses_bad_values(kiln):
    _build_lit_scene(kiln)
    kiln.op({"op": "light_set", "target": "Sun", "intensity": 5, "range": 7})
    sun = _light_by_name(kiln, "Sun")
    assert sun["intensity"] == pytest.approx(5.0)
    assert sun["range"] == pytest.approx(7.0)
    kiln.op({"op": "light_set", "target": "Sp", "type": "point"})
    assert _light_by_name(kiln, "Sp")["type"] == "point"
    for bad in ({"intensity": -1}, {"range": -2}, {"angle": 0}, {"angle": 200},
                {"type": "area"}):
        with pytest.raises(OpFailed):
            kiln.op({"op": "light_set", "target": "Sun", **bad})
    with pytest.raises(OpFailed):
        kiln.op({"op": "light_add", "type": "sun", "intensity": -1})
    with pytest.raises(OpFailed):
        kiln.op({"op": "light_set", "target": "Box", "intensity": 2})


def test_glb_exports_khr_lights_punctual(kiln, tmp_path):
    _build_lit_scene(kiln)
    out = tmp_path / "lit.glb"
    kiln.export(str(out))
    gltf = _glb(out)
    assert "KHR_lights_punctual" in gltf["extensionsUsed"]
    lights = gltf["extensions"]["KHR_lights_punctual"]["lights"]
    assert [light["type"] for light in lights] == ["directional", "point", "spot"]
    sun = lights[0]
    assert sun["color"] == pytest.approx(
        [1.0, _srgb_to_linear(0.96), _srgb_to_linear(0.9)], abs=0.01)
    assert sun["intensity"] == pytest.approx(2.0)
    assert "range" not in sun, "a Sun has no range in KHR_lights_punctual"
    pt = lights[1]
    assert pt["range"] == pytest.approx(10.0)
    sp = lights[2]
    assert sp["spot"]["outerConeAngle"] == pytest.approx(math.radians(22.5), abs=1e-4)
    assert sp["spot"]["innerConeAngle"] == pytest.approx(
        math.radians(22.5) * 0.75, abs=1e-4)
    # Every light node points at its entry; no camera leaks in.
    linked = [n["extensions"]["KHR_lights_punctual"]["light"]
              for n in gltf["nodes"]
              if "extensions" in n and "KHR_lights_punctual" in n["extensions"]]
    assert sorted(linked) == [0, 1, 2]
    assert "cameras" not in gltf
    assert not any(n.get("name") in ("Camera", "Sun") and "mesh" not in n
                   for n in gltf["nodes"] if n.get("name") == "Camera")


def test_glb_without_lights_exports_no_lights(kiln, tmp_path):
    kiln.op({"op": "new"})
    kiln.op({"op": "create", "primitive": "cube", "name": "Box", "size": [1, 1, 1]})
    out = tmp_path / "dark.glb"
    kiln.export(str(out))
    gltf = _glb(out)
    assert "KHR_lights_punctual" not in gltf.get("extensionsUsed", [])
    assert "extensions" not in gltf or "KHR_lights_punctual" not in gltf["extensions"]


def test_glb_light_round_trip(kiln, tmp_path):
    _build_lit_scene(kiln)
    out = tmp_path / "lit.glb"
    kiln.export(str(out))
    kiln.op({"op": "new"})
    result = kiln.op({"op": "import", "path": str(out)})
    assert result["ok"] is True
    assert result["data"]["lights"] == 3
    sun = _light_by_name(kiln, "Sun")
    assert sun["type"] == "sun"
    assert sun["color"] == pytest.approx([1, 0.96, 0.9], abs=0.02)
    assert sun["intensity"] == pytest.approx(2.0, abs=0.02)
    pt = _light_by_name(kiln, "Pt")
    assert pt["type"] == "point"
    assert pt["color"] == pytest.approx([1, 0, 0], abs=0.02)
    assert pt["intensity"] == pytest.approx(3.0, abs=0.02)
    assert pt["range"] == pytest.approx(10.0, abs=0.02)
    sp = _light_by_name(kiln, "Sp")
    assert sp["type"] == "spot"
    assert sp["angle_deg"] == pytest.approx(45.0, abs=0.5)
    assert sp["range"] == pytest.approx(12.0, abs=0.02)


def test_fbx_light_round_trip(kiln, tmp_path):
    _build_lit_scene(kiln)
    out = tmp_path / "lit.fbx"
    result = kiln.op({"op": "export_fbx", "path": str(out)})
    assert result["ok"] is True
    assert result["data"]["lights"] == 3
    assert any("range is not carried" in d for d in result["data"]["dropped"])
    kiln.op({"op": "new"})
    result = kiln.op({"op": "import", "path": str(out)})
    assert result["ok"] is True
    assert result["data"]["lights"] == 3
    sun = _light_by_name(kiln, "Sun")
    assert sun["type"] == "sun"
    assert sun["color"] == pytest.approx([1, 0.96, 0.9], abs=0.02)
    assert sun["intensity"] == pytest.approx(2.0, abs=0.05)
    pt = _light_by_name(kiln, "Pt")
    assert pt["type"] == "point"
    assert pt["color"] == pytest.approx([1, 0, 0], abs=0.02)
    assert pt["intensity"] == pytest.approx(3.0, abs=0.05)
    # FBX cannot carry range: the named loss, not a silent change.
    assert pt["range"] == pytest.approx(0.0)
    sp = _light_by_name(kiln, "Sp")
    assert sp["type"] == "spot"
    assert sp["angle_deg"] == pytest.approx(45.0, abs=2.0)


def test_obj_export_names_the_light_gap(kiln, tmp_path):
    _build_lit_scene(kiln)
    out = tmp_path / "lit.obj"
    result = kiln.op({"op": "export_obj", "path": str(out)})
    assert result["ok"] is True
    assert "cannot carry lights" in result["message"]
    assert "3 light(s)" in result["message"]
    kiln.op({"op": "new"})
    kiln.op({"op": "create", "primitive": "cube", "name": "Box", "size": [1, 1, 1]})
    result = kiln.op({"op": "export_obj", "path": str(tmp_path / "dark.obj")})
    assert "cannot carry lights" not in result["message"]


def test_light_report_names_baking_deferred(kiln):
    _build_lit_scene(kiln)
    report = kiln.op({"op": "light_report"})["data"]
    assert "deferred" in report["baking"]
    assert set(report["coverage"]) == {"glb", "fbx", "obj"}
    assert "cannot carry lights" in report["coverage"]["obj"]
    assert all(not light["baked"] for light in report["lights"])


def test_render_reflects_lights(kiln, tmp_path):
    def render_with(setup) -> tuple[float, float, float]:
        kiln.op({"op": "new"})
        kiln.op({"op": "create", "primitive": "cube", "name": "Box", "size": [2, 2, 2]})
        for op in setup:
            kiln.op(op)
        png = tmp_path / f"r_{len(setup)}_{hash(str(setup)) % 99999}.png"
        kiln.render(str(png), width=160, height=120, samples=1)
        return _png_center_mean(png)

    dark = render_with([])
    sun = render_with([{"op": "light_add", "type": "sun", "name": "Sun", "intensity": 3}])
    # The sign fix: a Sun brightens the scene instead of darkening it.
    assert sun[0] - dark[0] > 10, f"sun {sun} vs dark {dark}"
    white = render_with([{"op": "light_add", "type": "point", "name": "Pt",
                          "translation": [0, 4, 0], "intensity": 3}])
    red = render_with([{"op": "light_add", "type": "point", "name": "Pt",
                        "translation": [0, 4, 0], "color": [1, 0, 0], "intensity": 3}])
    # A red point light tints the render red; a white one does not.
    assert (red[0] - red[1]) - (white[0] - white[1]) > 5, f"red {red} vs white {white}"
    down = render_with([{"op": "light_add", "type": "spot", "name": "Sp",
                         "translation": [0, 4, 0], "rotation": [-90, 0, 0],
                         "intensity": 3, "angle": 60}])
    away = render_with([{"op": "light_add", "type": "spot", "name": "Sp",
                         "translation": [0, 4, 0], "rotation": [90, 0, 0],
                         "intensity": 3, "angle": 60}])
    # A spot aimed at the cube lights it; the same spot aimed away does not.
    assert down[0] - away[0] > 3, f"spot down {down} vs away {away}"


def test_lit_scene_determinism_and_save_reload(kiln, tmp_path):
    _build_lit_scene(kiln)
    hashes = set()
    for i in range(3):
        out = tmp_path / f"lit_{i}.glb"
        kiln.export(str(out))
        hashes.add(hashlib.sha256(out.read_bytes()).hexdigest())
    assert len(hashes) == 1, "same lit scene exported 3x must be byte-identical"
    scene = tmp_path / "lit.json"
    kiln.save(str(scene))
    saved = json.loads(scene.read_text())
    saved_lights = [n for n in saved["nodes"] if n["type"] == "light"]
    assert sorted(n["light"] for n in saved_lights) == ["point", "spot", "sun"]
    assert sorted(n["light_angle_deg"] for n in saved_lights if n["light"] == "spot") == [45.0]
    kiln.op({"op": "new"})
    kiln.open(str(scene))
    assert kiln.op({"op": "light_report"})["data"]["count"] == 3
