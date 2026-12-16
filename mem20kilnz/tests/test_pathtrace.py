"""v2.0 P11 slice 1 — Path tracer core.

A path tracer is real light transport, not a brighter rasteriser, so
every test below reads the rendered PNG back and checks a number the
physics predicts, rather than trusting the op's message.

Measured ground truth, recorded here so a regression has to argue
with a number:
- Lambertian plane, white albedo, Sun straight down, intensity 1:
  direct radiance is albedo/pi = 0.3183, plus the GGX specular at
  roughness 1 (~0.004 at the 45-degree centre view the test uses),
  so the centre pixel is sRGB(0.322) = 154. The op's reported mean
  linear radiance is 0.3215 on that scene.
- Shadow: a sphere over a plane under an angled Sun (intensity 2)
  renders the lit plane at 187 and the umbra core at 0 (bounces 0,
  so a shadowed point gets no light at all).
- Colour bleeding: in a Cornell box with a red left wall and a
  white point light, the white floor's red-minus-green is 0.0 at
  bounces 0 (direct light is white), 8-13 at bounces 1 and 28-40
  at bounces 4 on the side patches — second-bounce light, measured,
  not asserted from the model.
- Specular: a smooth dielectric sphere (roughness 0.05) under a
  point light peaks at 192 where the same sphere at roughness 1.0
  peaks at 103, with the same hit count and means within 10% — the
  energy is the same, the smooth lobe concentrates it.
- Determinism: the same scene, settings and seed render
  byte-identically three times; a different seed renders different
  bytes.
"""
from __future__ import annotations

import hashlib
import math
import struct
import zlib
from pathlib import Path

import pytest

from mem20kilnz.errors import OpFailed


def _decode_png(path: Path) -> tuple[int, int, bytearray]:
    """Decode an 8-bit RGBA PNG (all five filters). The tracer writes
    PNGs with stb_image_write, which emits filter 0 rows, but the
    decoder does not assume that — a test that only reads its own
    encoder's favourite case is not a test."""
    raw = path.read_bytes()
    assert raw[:8] == b"\x89PNG\r\n\x1a\n", "not a PNG"
    pos = 8
    w = h = None
    bitdepth = ctype = None
    idat = b""
    while pos < len(raw):
        ln = struct.unpack(">I", raw[pos:pos + 4])[0]
        kind = raw[pos + 4:pos + 8]
        data = raw[pos + 8:pos + 8 + ln]
        if kind == b"IHDR":
            w, h, bitdepth, ctype = struct.unpack(">IIBB", data[:10])
        elif kind == b"IDAT":
            idat += data
        elif kind == b"IEND":
            break
        pos += 12 + ln
    assert ctype == 6 and bitdepth == 8, (ctype, bitdepth)
    rawdata = zlib.decompress(idat)
    stride = w * 4
    px = bytearray()
    prev = bytearray(stride)
    p = 0
    for _ in range(h):
        f = rawdata[p]
        p += 1
        line = bytearray(rawdata[p:p + stride])
        p += stride
        if f == 1:
            for i in range(4, stride):
                line[i] = (line[i] + line[i - 4]) & 255
        elif f == 2:
            for i in range(stride):
                line[i] = (line[i] + prev[i]) & 255
        elif f == 3:
            for i in range(stride):
                a = line[i - 4] if i >= 4 else 0
                line[i] = (line[i] + ((a + prev[i]) >> 1)) & 255
        elif f == 4:
            for i in range(stride):
                a = line[i - 4] if i >= 4 else 0
                b = prev[i]
                c = prev[i - 4] if i >= 4 else 0
                pa, pb, pc = abs(b - c), abs(a - c), abs(a + b - 2 * c)
                pr = a if (pa <= pb and pa <= pc) else (b if pb <= pc else c)
                line[i] = (line[i] + pr) & 255
        px += line
        prev = line
    return w, h, px


def _pixel(px: bytearray, w: int, x: int, y: int) -> tuple[int, int, int]:
    i = (y * w + x) * 4
    return px[i], px[i + 1], px[i + 2]


def _patch_mean(px: bytearray, w: int, cx: int, cy: int, s: int = 4) -> list[float]:
    acc = [0.0, 0.0, 0.0]
    n = 0
    for y in range(cy - s, cy + s):
        for x in range(cx - s, cx + s):
            p = _pixel(px, w, x, y)
            for c in range(3):
                acc[c] += p[c]
            n += 1
    return [a / n for a in acc]


def _srgb_encode(l: float) -> float:
    if l <= 0.0031308:
        return l * 12.92
    return 1.055 * l ** (1 / 2.4) - 0.055


def _render(kiln, path: Path, **kw) -> dict:
    params = {"op": "render_pathtrace", "path": str(path)}
    params.update(kw)
    return kiln.op(params)["data"]


def test_op_is_advertised(kiln):
    assert kiln.ping()["ops"] == 1423
    assert "render_pathtrace" in kiln.op_names()


def test_lambertian_plane_matches_analytic(kiln, tmp_path):
    """White plane, Sun straight down, intensity 1: centre pixel is
    sRGB(albedo/pi + the small GGX specular at roughness 1) = 154."""
    kiln.op({"op": "new"})
    kiln.op({"op": "create", "primitive": "plane", "name": "Floor", "size": [10, 1, 10],
             "albedo": [1, 1, 1], "roughness": 1, "metallic": 0})
    kiln.op({"op": "light_add", "type": "sun", "name": "Sun", "rotation": [-90, 0, 0],
             "color": [1, 1, 1], "intensity": 1})
    kiln.op({"op": "lookat", "eye": [0, 2.5, 2.5], "center": [0, 0, 0]})
    out = tmp_path / "lambert.png"
    data = _render(kiln, out, width=96, height=54, samples=8, bounces=0)
    assert data["triangles"] == 2
    assert data["hit_fraction"] > 0.99
    # Diffuse 1/pi = 0.3183; the GGX specular at roughness 1 adds
    # ~0.004 at this view, so the op's mean linear radiance sits just
    # above 1/pi, not on it — the tolerance covers the specular, it
    # does not hide it.
    assert 0.31 < data["mean"][0] < 0.33
    assert abs(data["mean"][0] - data["mean"][1]) < 1e-6
    assert abs(data["mean"][1] - data["mean"][2]) < 1e-6
    w, h, px = _decode_png(out)
    centre = _patch_mean(px, w, w // 2, h // 2, 5)
    expected = _srgb_encode(1 / math.pi + 0.004) * 255
    assert abs(centre[0] - expected) < 4, (centre, expected)
    assert abs(centre[0] - centre[1]) < 1
    assert abs(centre[1] - centre[2]) < 1


def test_shadow_is_real(kiln, tmp_path):
    """Sphere over a plane under an angled Sun: the lit plane renders
    at 187, the darkest 5x5 patch in the shadow at 0. A renderer
    without shadow rays would show the same 187 under the sphere."""
    kiln.op({"op": "new"})
    kiln.op({"op": "create", "primitive": "plane", "name": "Floor", "size": [10, 1, 10],
             "albedo": [1, 1, 1], "roughness": 1, "metallic": 0})
    kiln.op({"op": "create", "primitive": "sphere", "name": "Ball", "size": [2, 2, 2],
             "translation": [0, 1, 0], "albedo": [0.7, 0.7, 0.7], "roughness": 0.8})
    kiln.op({"op": "light_add", "type": "sun", "name": "Sun", "rotation": [-50, 30, 0],
             "color": [1, 1, 1], "intensity": 2})
    kiln.op({"op": "lookat", "eye": [0, 3, 4], "center": [0, 1, 0]})
    out = tmp_path / "shadow.png"
    _render(kiln, out, width=128, height=72, samples=8, bounces=0)
    w, h, px = _decode_png(out)
    lit = _patch_mean(px, w, 100, 50, 2)
    shadow = _patch_mean(px, w, 47, 45, 2)
    assert sum(lit) / 3 > 150, lit
    assert sum(shadow) / 3 < 0.35 * sum(lit) / 3, (shadow, lit)


def _cornell(kiln):
    def plane(name, size, t, r, albedo, emission=None):
        kiln.op({"op": "create", "primitive": "plane", "name": name, "size": size,
                 "translation": t, "rotation": r, "albedo": albedo,
                 "roughness": 1, "metallic": 0})
        if emission is not None:
            kiln.op({"op": "set_material", "target": name, "emission": emission})

    kiln.op({"op": "new"})
    plane("Floor", [4, 1, 4], [0, 0, 0], [0, 0, 0], [1, 1, 1])
    plane("LeftWall", [4, 1, 4], [-2, 2, 0], [0, 0, -90], [1, 0, 0])
    plane("RightWall", [4, 1, 4], [2, 2, 0], [0, 0, 90], [1, 1, 1])
    plane("BackWall", [4, 1, 4], [0, 2, -2], [90, 0, 0], [1, 1, 1])
    plane("Ceil", [4, 1, 4], [0, 4, 0], [180, 0, 0], [1, 1, 1])
    plane("Panel", [1, 1, 1], [0, 3.9, 0], [180, 0, 0], [1, 1, 1], emission=3)
    kiln.op({"op": "light_add", "type": "point", "name": "Lamp", "translation": [0, 3, 0],
             "color": [1, 1, 1], "intensity": 10})
    kiln.op({"op": "lookat", "eye": [0, 2, 6], "center": [0, 1.5, -0.5]})


def test_colour_bleed_needs_bounces(kiln, tmp_path):
    """The white floor's red-minus-green is 0.0 at bounces 0 (direct
    light is white), 8-13 at bounces 1 and 28-40 at bounces 4 on the
    side patches. The red is second-bounce light from the red wall —
    it cannot appear without a bounce, so bounces 0 is the control."""
    _cornell(kiln)
    w = h = None
    results = {}
    for bounces in (0, 4):
        out = tmp_path / ("cornell_b%d.png" % bounces)
        _render(kiln, out, width=128, height=72, samples=64, bounces=bounces)
        w, h, px = _decode_png(out)
        results[bounces] = {
            cx: _patch_mean(px, w, cx, 52, 3) for cx in (48, 96)
        }
    for cx in (48, 96):
        direct = results[0][cx]
        bounced = results[4][cx]
        assert abs(direct[0] - direct[1]) < 1.5, (cx, direct)
        assert bounced[0] - bounced[1] > 15, (cx, bounced)
        assert sum(bounced) / 3 > sum(direct) / 3 + 30, (cx, bounced, direct)


def test_specular_highlight_sharpens_with_smoothness(kiln, tmp_path):
    """Same sphere, same light, same camera: roughness 0.05 peaks at
    192, roughness 1.0 at 103, with the same hit count and means
    within 10% — the smooth GGX lobe concentrates the same energy
    into a highlight instead of spreading it."""
    stats = {}
    for rough in (0.05, 1.0):
        kiln.op({"op": "new"})
        kiln.op({"op": "create", "primitive": "sphere", "name": "Ball", "size": [1, 1, 1],
                 "translation": [0, 0.5, 0], "albedo": [0.5, 0.5, 0.5],
                 "roughness": rough, "metallic": 0})
        kiln.op({"op": "light_add", "type": "point", "name": "Lamp", "translation": [2, 3, 2],
                 "color": [1, 1, 1], "intensity": 20})
        kiln.op({"op": "lookat", "eye": [0, 1, 2], "center": [0, 0.5, 0]})
        out = tmp_path / ("spec_%s.png" % rough)
        data = _render(kiln, out, width=128, height=72, samples=16, bounces=0)
        w, h, px = _decode_png(out)
        mx = 0.0
        hit = 0
        total = 0.0
        for y in range(h):
            for x in range(w):
                r, g, b = _pixel(px, w, x, y)
                lum = (r + g + b) / 3
                if lum > 0:
                    hit += 1
                    total += lum
                mx = max(mx, lum)
        stats[rough] = (mx, hit, total / max(hit, 1), data["hit_fraction"])
    smooth = stats[0.05]
    rough = stats[1.0]
    assert smooth[0] > 160, smooth
    assert rough[0] < 130, rough
    assert smooth[0] > 1.5 * rough[0], (smooth, rough)
    assert smooth[1] == rough[1], (smooth, rough)
    assert abs(smooth[2] - rough[2]) / rough[2] < 0.10, (smooth, rough)


def test_determinism_same_seed_byte_identical(kiln, tmp_path):
    kiln.op({"op": "new"})
    kiln.op({"op": "create", "primitive": "sphere", "name": "Ball", "size": [1, 1, 1],
             "translation": [0, 0.5, 0], "albedo": [0.7, 0.3, 0.3], "roughness": 0.6})
    kiln.op({"op": "light_add", "type": "point", "name": "Lamp", "translation": [2, 3, 2],
             "color": [1, 1, 1], "intensity": 5})
    kiln.op({"op": "lookat", "eye": [0, 1, 3], "center": [0, 0.5, 0]})
    hashes = []
    for i in range(3):
        out = tmp_path / ("det_%d.png" % i)
        _render(kiln, out, width=96, height=54, samples=32, bounces=4, seed=7)
        hashes.append(hashlib.sha256(out.read_bytes()).hexdigest())
    assert len(set(hashes)) == 1, hashes
    out = tmp_path / "det_other_seed.png"
    _render(kiln, out, width=96, height=54, samples=32, bounces=4, seed=8)
    assert hashlib.sha256(out.read_bytes()).hexdigest() != hashes[0]


def test_refusals_name_the_reason(kiln, tmp_path):
    kiln.op({"op": "new"})
    kiln.op({"op": "create", "primitive": "cube", "name": "Box", "size": [1, 1, 1]})
    out = tmp_path / "x.png"
    with pytest.raises(OpFailed, match="needs 'path'"):
        kiln.op({"op": "render_pathtrace"})
    with pytest.raises(OpFailed, match="must end in '.png'"):
        kiln.op({"op": "render_pathtrace", "path": str(tmp_path / "x.jpg")})
    with pytest.raises(OpFailed, match="samples must be 1..1024"):
        kiln.op({"op": "render_pathtrace", "path": str(out), "samples": 0})
    with pytest.raises(OpFailed, match="bounces must be 0..16"):
        kiln.op({"op": "render_pathtrace", "path": str(out), "bounces": 99})
    with pytest.raises(OpFailed, match="width must be 8..1024"):
        kiln.op({"op": "render_pathtrace", "path": str(out), "width": 4})
    with pytest.raises(OpFailed, match="exposure must be"):
        kiln.op({"op": "render_pathtrace", "path": str(out), "exposure": 0})
    kiln.op({"op": "new"})
    with pytest.raises(OpFailed, match="nothing to render"):
        kiln.op({"op": "render_pathtrace", "path": str(out)})


def test_dsl_verb_renders(kiln, tmp_path):
    kiln.op({"op": "new"})
    kiln.op({"op": "create", "primitive": "cube", "name": "Box", "size": [1, 1, 1]})
    out = tmp_path / "dsl.png"
    r = kiln.command("render_pathtrace %s width 64 height 36 samples 4 bounces 1 seed 3" % out)
    assert r["ok"], r
    assert out.exists() and out.stat().st_size > 100
    w, h, _ = _decode_png(out)
    assert (w, h) == (64, 36)
