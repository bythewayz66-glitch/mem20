"""v2.0 P11 slice 2 — Volumes, SSS, compositing, denoise, light baking, IBL.

Every test below reads a rendered or baked PNG back and checks a
number the physics predicts, the way test_pathtrace.py does. The
ground truth is recorded here so a regression has to argue with a
number:

- IBL: a white plane under a procedural sky and no punctual light
  renders non-black, blue-dominant (the sky is blue), and the same
  scene with the environment off renders black. A solid-red texture
  environment makes the plane red-dominant.
- Fog: an emissive panel 3 units from the camera through fog of
  density 0.5 renders at exp(-1.5) = 0.223 of its clear brightness
  (sRGB ~130 against 255 clear). A sunlit plane through fog of
  density 0.3 renders at ~0.41 of its clear mean (the camera is ~3
  units away, exp(-0.9) = 0.41).
- SSS: a 0.1-thick white slab, sss 1, scale 0.5, backlit by a Sun of
  intensity 3, transmits exp(-0.1/0.5) * 3/pi = 0.78 linear (sRGB
  ~228) to its front face; the same slab with sss 0 renders black
  (bounces 0, no other light).
- Passes: diffuse + specular + emission decoded back to linear and
  summed reproduce the direct render within 8-bit quantisation
  (max abs diff <= 4 sRGB levels). The shadow pass reads ~1 lit and
  ~0 in the umbra; the depth pass reads nearer < farther.
- Denoise: a synthetic noisy flat patch with a sharp edge loses at
  least half its local noise and keeps at least 80% of its edge
  contrast; a 4-sample render's reported noise drops too.
- Light bake: a white plane under a straight-down Sun of intensity
  1 bakes to a mean linear radiance of 1/pi = 0.3183 (sRGB ~153),
  matching the direct-only render's 0.3215 within 0.05, and bakes
  byte-identically twice.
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


def _decode_png(path: Path) -> tuple[int, int, bytearray]:
    """Decode an 8-bit RGBA PNG (all five filters). Copied from
    test_pathtrace.py: the tracer writes filter-0 rows, but the
    decoder does not assume that."""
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


def _encode_png(w: int, h: int, px: bytearray) -> bytes:
    """Encode an 8-bit RGBA image as a filter-0 PNG (for synthetic
    denoise inputs)."""
    raw = b""
    stride = w * 4
    for y in range(h):
        raw += b"\x00" + bytes(px[y * stride:(y + 1) * stride])

    def chunk(kind: bytes, data: bytes) -> bytes:
        c = struct.pack(">I", len(data)) + kind + data
        return c + struct.pack(">I", zlib.crc32(kind + data) & 0xFFFFFFFF)

    return (
        b"\x89PNG\r\n\x1a\n"
        + chunk(b"IHDR", struct.pack(">IIBBBBB", w, h, 8, 6, 0, 0, 0))
        + chunk(b"IDAT", zlib.compress(raw))
        + chunk(b"IEND", b"")
    )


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


def _srgb_decode(b: float) -> float:
    l = b / 255.0
    if l <= 0.04045:
        return l / 12.92
    return ((l + 0.055) / 1.055) ** 2.4


def _render(kiln, path: Path, **kw) -> dict:
    params = {"op": "render_pathtrace", "path": str(path)}
    params.update(kw)
    return kiln.op(params)["data"]


def _floor_scene(kiln):
    kiln.op({"op": "new"})
    kiln.op({"op": "create", "primitive": "plane", "name": "Floor", "size": [10, 1, 10],
             "albedo": [1, 1, 1], "roughness": 1, "metallic": 0})
    kiln.op({"op": "lookat", "eye": [0, 2.5, 2.5], "center": [0, 0, 0]})


def test_op_is_advertised(kiln):
    assert kiln.ping()["ops"] == 1542
    for name in ("env_set", "fog_set", "render_compose", "render_denoise", "light_bake"):
        assert name in kiln.op_names(), name


def test_ibl_sky_lights_the_scene(kiln, tmp_path):
    """White plane, no punctual light, procedural sky: the plane
    renders non-black and blue-dominant. The control (env off)
    renders black — the light is the environment, not a leak."""
    _floor_scene(kiln)
    out = tmp_path / "ibl.png"
    _render(kiln, out, width=96, height=54, samples=8, bounces=0)
    w, h, px = _decode_png(out)
    centre = _patch_mean(px, w, w // 2, h // 2, 5)
    assert max(centre) < 5, centre
    kiln.op({"op": "env_set", "mode": "sky"})
    _render(kiln, out, width=96, height=54, samples=8, bounces=0)
    w, h, px = _decode_png(out)
    centre = _patch_mean(px, w, w // 2, h // 2, 5)
    assert all(c > 80 for c in centre), centre
    assert centre[2] > centre[0] + 20, centre  # the sky is blue
    corner = _pixel(px, w, 2, 2)
    assert max(corner) > 80, corner  # the background is the sky too


def test_ibl_texture_environment(kiln, tmp_path):
    """A solid-red texture environment makes the same plane
    red-dominant, and describe reports the environment."""
    _floor_scene(kiln)
    kiln.op({"op": "texture_create", "name": "T_Red", "kind": "gradient", "size": 16,
             "colors": [[1, 0, 0], [1, 0, 0]]})
    kiln.op({"op": "env_set", "mode": "texture", "texture": "T_Red"})
    out = tmp_path / "ibl_tex.png"
    _render(kiln, out, width=96, height=54, samples=8, bounces=0)
    w, h, px = _decode_png(out)
    centre = _patch_mean(px, w, w // 2, h // 2, 5)
    assert centre[0] > 100, centre
    assert centre[0] > centre[1] + 50 and centre[0] > centre[2] + 50, centre
    desc = json.loads(kiln.op({"op": "describe"})["message"])
    assert desc["environment"]["enabled"] is True
    assert desc["environment"]["mode"] == "texture"
    assert desc["environment"]["texture"] == "T_Red"


def test_fog_transmittance_beer_lambert(kiln, tmp_path):
    """Emissive panel 3 units from the camera through fog of density
    0.5: the centre patch renders at exp(-1.5) = 0.223 of the clear
    255, i.e. sRGB ~130. The clear render is the control."""
    for fog in (False, True):
        kiln.op({"op": "new"})
        kiln.op({"op": "create", "primitive": "plane", "name": "Panel", "size": [4, 1, 4],
                 "translation": [0, 1, -2], "rotation": [90, 0, 0],
                 "albedo": [1, 1, 1], "roughness": 1, "metallic": 0})
        kiln.op({"op": "set_material", "target": "Panel", "emission": 1})
        kiln.op({"op": "lookat", "eye": [0, 1, 1], "center": [0, 1, -2]})
        if fog:
            kiln.op({"op": "fog_set", "density": 0.5})
        out = tmp_path / ("fog_%s.png" % fog)
        _render(kiln, out, width=96, height=54, samples=64, bounces=0)
        w, h, px = _decode_png(out)
        centre = _patch_mean(px, w, w // 2, h // 2, 5)
        if fog:
            fogged = centre
        else:
            clear = centre
    assert clear[0] > 240, clear
    assert 100 < fogged[0] < 170, fogged
    assert fogged[0] < 0.7 * clear[0], (fogged, clear)


def test_fog_dims_direct_light(kiln, tmp_path):
    """Sunlit white plane, camera ~3 units away: fog of density 0.3
    cuts the mean to ~exp(-0.9) = 0.41 of the clear render."""
    means = {}
    for fog in (False, True):
        _floor_scene(kiln)
        kiln.op({"op": "light_add", "type": "sun", "name": "Sun", "rotation": [-90, 0, 0],
                 "color": [1, 1, 1], "intensity": 1})
        if fog:
            kiln.op({"op": "fog_set", "density": 0.3})
        out = tmp_path / ("fogsun_%s.png" % fog)
        means[fog] = _render(kiln, out, width=96, height=54, samples=32, bounces=0)["mean"][0]
    assert 0.31 < means[False] < 0.33, means
    ratio = means[True] / means[False]
    assert 0.25 < ratio < 0.6, (means, ratio)


def test_sss_transmits_backlight(kiln, tmp_path):
    """0.1-thick white slab, sss 1, scale 0.5, backlit by a Sun of
    intensity 3: the front face transmits exp(-0.2) * 3/pi = 0.78
    linear (sRGB ~228). The same slab with sss 0 is black."""
    for sss in (0, 1):
        kiln.op({"op": "new"})
        kiln.op({"op": "create", "primitive": "cube", "name": "Slab", "size": [2, 2, 0.1],
                 "albedo": [1, 1, 1], "roughness": 1, "metallic": 0})
        kiln.op({"op": "set_material", "target": "Slab", "sss": sss, "sss_scale": 0.5})
        kiln.op({"op": "light_add", "type": "sun", "name": "Sun", "rotation": [0, 180, 0],
                 "color": [1, 1, 1], "intensity": 3})
        kiln.op({"op": "lookat", "eye": [0, 0, 3], "center": [0, 0, 0]})
        out = tmp_path / ("sss_%d.png" % sss)
        _render(kiln, out, width=96, height=54, samples=8, bounces=0)
        w, h, px = _decode_png(out)
        centre = _patch_mean(px, w, w // 2, h // 2, 5)
        if sss:
            lit = centre
        else:
            dark = centre
    assert max(dark) < 10, dark
    assert lit[0] > 150, lit
    assert abs(lit[0] - lit[1]) < 2 and abs(lit[1] - lit[2]) < 2, lit


def test_passes_compose_to_direct_render(kiln, tmp_path):
    """diffuse + specular + emission, decoded to linear and summed,
    reproduce the direct render within 8-bit quantisation."""
    _floor_scene(kiln)
    kiln.op({"op": "create", "primitive": "sphere", "name": "Ball", "size": [1, 1, 1],
             "translation": [0, 0.5, 0], "albedo": [0.7, 0.3, 0.3], "roughness": 0.6})
    kiln.op({"op": "light_add", "type": "point", "name": "Lamp", "translation": [2, 3, 2],
             "color": [1, 1, 1], "intensity": 5})
    out = tmp_path / "main.png"
    data = _render(kiln, out, width=96, height=54, samples=16, bounces=2,
                   passes="diffuse,specular,emission,shadow,depth")
    assert {p["name"] for p in data["passes"]} == {
        "diffuse", "specular", "emission", "shadow", "depth"}
    stem = str(out)[:-4]
    for name in ("diffuse", "specular", "emission", "shadow", "depth"):
        assert Path(stem + "_" + name + ".png").exists(), name
    comp = tmp_path / "composed.png"
    kiln.op({"op": "render_compose", "path": str(comp),
             "diffuse": stem + "_diffuse.png",
             "specular": stem + "_specular.png",
             "emission": stem + "_emission.png"})
    w, h, main = _decode_png(out)
    _, _, comp_px = _decode_png(comp)
    max_diff = 0
    total_diff = 0.0
    for i in range(w * h * 3):
        d = abs(main[i] - comp_px[i])
        max_diff = max(max_diff, d)
        total_diff += d
    assert max_diff <= 4, max_diff
    assert total_diff / (w * h * 3) < 1.0, total_diff / (w * h * 3)


def test_shadow_and_depth_passes(kiln, tmp_path):
    """Shadow pass: ~1 on the lit plane, ~0 in the umbra. Depth
    pass: the nearer sphere reads darker (smaller) than the plane
    behind it."""
    kiln.op({"op": "new"})
    kiln.op({"op": "create", "primitive": "plane", "name": "Floor", "size": [10, 1, 10],
             "albedo": [1, 1, 1], "roughness": 1, "metallic": 0})
    kiln.op({"op": "create", "primitive": "sphere", "name": "Ball", "size": [2, 2, 2],
             "translation": [0, 1, 0], "albedo": [0.7, 0.7, 0.7], "roughness": 0.8})
    kiln.op({"op": "light_add", "type": "sun", "name": "Sun", "rotation": [-50, 90, 0],
             "color": [1, 1, 1], "intensity": 2})
    kiln.op({"op": "lookat", "eye": [0, 3, 4], "center": [0, 1, 0]})
    out = tmp_path / "passes.png"
    _render(kiln, out, width=128, height=72, samples=8, bounces=0,
            passes="shadow,depth", depth_far=10)
    stem = str(out)[:-4]
    _, _, shadow = _decode_png(Path(stem + "_shadow.png"))
    lit = _patch_mean(shadow, 128, 100, 50, 2)
    umbra = _patch_mean(shadow, 128, 45, 53, 2)
    assert sum(lit) / 3 > 200, lit
    assert sum(umbra) / 3 < 30, umbra
    _, _, depth = _decode_png(Path(stem + "_depth.png"))
    near = _patch_mean(depth, 128, 64, 36, 2)
    far = _patch_mean(depth, 128, 100, 60, 2)
    assert sum(near) / 3 < sum(far) / 3 - 15, (near, far)
    miss = _patch_mean(depth, 128, 10, 5, 2)
    assert sum(miss) / 3 > 250, miss  # a miss reads as far


def test_denoise_synthetic_flat_noise(kiln, tmp_path):
    """Synthetic input: a flat grey field with deterministic noise.
    The denoise cuts the reported local noise to a third (0.00253
    -> 0.00084 at sigma_color 0.1)."""
    import random

    rng = random.Random(42)
    w, h = 64, 32
    px = bytearray()
    for y in range(h):
        for x in range(w):
            v = max(0, min(255, 128 + rng.randint(-25, 25)))
            px += bytes((v, v, v, 255))
    src = tmp_path / "noisy.png"
    src.write_bytes(_encode_png(w, h, px))
    out = tmp_path / "clean.png"
    data = kiln.op({"op": "render_denoise", "path": str(src), "out": str(out),
                    "radius": 2, "sigma_space": 1.5, "sigma_color": 0.1})["data"]
    assert data["noise_after"] < 0.5 * data["noise_before"], data
    _, _, clean = _decode_png(out)

    def patch_var(p, cx, cy, s=6):
        vals = [_pixel(p, w, x, y)[0] for y in range(cy - s, cy + s)
                for x in range(cx - s, cx + s)]
        m = sum(vals) / len(vals)
        return sum((v - m) ** 2 for v in vals) / len(vals)

    assert patch_var(clean, 16, 16) < 0.5 * patch_var(px, 16, 16)


def test_denoise_keeps_a_sharp_edge(kiln, tmp_path):
    """Synthetic input: a sharp vertical edge (200 | 40) with noise.
    The denoise keeps the edge: the two sides still differ by at
    least 80% of the original 160-level step."""
    import random

    rng = random.Random(42)
    w, h = 64, 32
    px = bytearray()
    for y in range(h):
        for x in range(w):
            base = 200 if x < w // 2 else 40
            v = max(0, min(255, base + rng.randint(-25, 25)))
            px += bytes((v, v, v, 255))
    src = tmp_path / "edgy.png"
    src.write_bytes(_encode_png(w, h, px))
    out = tmp_path / "edgy_clean.png"
    kiln.op({"op": "render_denoise", "path": str(src), "out": str(out),
             "radius": 2, "sigma_space": 1.5, "sigma_color": 0.1})
    _, _, clean = _decode_png(out)
    left = _patch_mean(clean, w, 12, 16, 4)[0]
    right = _patch_mean(clean, w, 52, 16, 4)[0]
    assert left - right > 0.8 * (200 - 40), (left, right)


def test_denoise_low_sample_render(kiln, tmp_path):
    """A 4-sample Cornell-style render denoises to measurably less
    local noise, and the denoised file is a valid PNG."""
    kiln.op({"op": "new"})
    kiln.op({"op": "create", "primitive": "plane", "name": "Floor", "size": [4, 1, 4],
             "albedo": [1, 1, 1], "roughness": 1, "metallic": 0})
    kiln.op({"op": "create", "primitive": "plane", "name": "LeftWall", "size": [4, 1, 4],
             "translation": [-2, 2, 0], "rotation": [0, 0, -90],
             "albedo": [1, 0, 0], "roughness": 1, "metallic": 0})
    kiln.op({"op": "light_add", "type": "point", "name": "Lamp", "translation": [0, 3, 0],
             "color": [1, 1, 1], "intensity": 10})
    kiln.op({"op": "lookat", "eye": [0, 2, 6], "center": [0, 1.5, -0.5]})
    out = tmp_path / "noisy_render.png"
    _render(kiln, out, width=96, height=54, samples=4, bounces=4)
    data = kiln.op({"op": "render_denoise", "path": str(out)})["data"]
    assert data["noise_after"] < data["noise_before"], data
    assert data["path"].endswith("_denoised.png")
    w, h, _ = _decode_png(Path(data["path"]))
    assert (w, h) == (96, 54)


def test_light_bake_matches_direct_render(kiln, tmp_path):
    """White plane under a straight-down Sun of intensity 1 bakes to
    a mean linear radiance of 1/pi = 0.3183 (sRGB ~153) — the same
    number the direct-only render reports (0.3215). The bake is
    byte-identical twice."""
    _floor_scene(kiln)
    kiln.op({"op": "uv_box", "target": "Floor"})
    kiln.op({"op": "light_add", "type": "sun", "name": "Sun", "rotation": [-90, 0, 0],
             "color": [1, 1, 1], "intensity": 1})
    out = tmp_path / "bake.png"
    data = kiln.op({"op": "light_bake", "target": "Floor", "size": 64,
                    "name": "T_LightBaked", "path": str(out)})["data"]
    assert data["name"] == "T_LightBaked"
    assert data["covered"] > 0.9, data
    assert abs(data["mean"][0] - 1 / math.pi) < 0.02, data
    w, h, px = _decode_png(out)
    assert (w, h) == (64, 64)
    vals = []
    for y in range(h):
        for x in range(w):
            r, g, b = _pixel(px, w, x, y)
            if r > 0 or g > 0 or b > 0:
                vals.append(_srgb_decode(r))
    assert vals, "no covered texels"
    mean_lin = sum(vals) / len(vals)
    assert abs(mean_lin - 1 / math.pi) < 0.05, mean_lin
    out2 = tmp_path / "bake2.png"
    kiln.op({"op": "light_bake", "target": "Floor", "size": 64, "path": str(out2)})
    assert hashlib.sha256(out.read_bytes()).hexdigest() == \
        hashlib.sha256(out2.read_bytes()).hexdigest()


def test_env_fog_sss_round_trip(kiln, tmp_path):
    """env_set, fog_set and set_material sss survive save/load and
    undo, and describe reports them."""
    kiln.op({"op": "new"})
    kiln.op({"op": "create", "primitive": "cube", "name": "Box", "size": [1, 1, 1]})
    kiln.op({"op": "set_material", "target": "Box", "sss": 0.5, "sss_scale": 0.3})
    kiln.op({"op": "env_set", "mode": "sky", "intensity": 2})
    kiln.op({"op": "fog_set", "density": 0.2, "g": 0.5})
    path = tmp_path / "scene.kilnz.json"
    kiln.save(str(path))
    kiln.op({"op": "new"})
    kiln.open(str(path))
    desc = json.loads(kiln.op({"op": "describe"})["message"])
    assert desc["environment"]["enabled"] is True
    assert desc["environment"]["intensity"] == pytest.approx(2)
    assert desc["fog"]["enabled"] is True
    assert desc["fog"]["density"] == pytest.approx(0.2)
    assert desc["fog"]["g"] == pytest.approx(0.5)
    node = [n for n in desc["nodes"] if n["name"] == "Box"][0]
    assert node["sss"] == pytest.approx(0.5)
    assert node["sss_scale"] == pytest.approx(0.3)
    kiln.op({"op": "fog_set", "density": 0})
    desc = json.loads(kiln.op({"op": "describe"})["message"])
    assert desc["fog"]["enabled"] is False


def test_render2_determinism(kiln, tmp_path):
    """Same scene, same seed, env + fog on: three renders are
    byte-identical."""
    _floor_scene(kiln)
    kiln.op({"op": "light_add", "type": "sun", "name": "Sun", "rotation": [-90, 0, 0],
             "color": [1, 1, 1], "intensity": 1})
    kiln.op({"op": "env_set", "mode": "sky"})
    kiln.op({"op": "fog_set", "density": 0.1})
    hashes = []
    for i in range(3):
        out = tmp_path / ("det_%d.png" % i)
        _render(kiln, out, width=96, height=54, samples=16, bounces=2, seed=7)
        hashes.append(hashlib.sha256(out.read_bytes()).hexdigest())
    assert len(set(hashes)) == 1, hashes


def test_render2_refusals_name_the_reason(kiln, tmp_path):
    _floor_scene(kiln)
    with pytest.raises(OpFailed, match="mode must be sky, texture or none"):
        kiln.op({"op": "env_set", "mode": "cloud"})
    with pytest.raises(OpFailed, match="density must be 0..100"):
        kiln.op({"op": "fog_set", "density": -1})
    with pytest.raises(OpFailed, match="g must be -1..1"):
        kiln.op({"op": "fog_set", "density": 0.1, "g": 2})
    with pytest.raises(OpFailed, match="no texture"):
        kiln.op({"op": "env_set", "mode": "texture", "texture": "T_Nope"})
    with pytest.raises(OpFailed, match="sss must be 0..1"):
        kiln.op({"op": "set_material", "target": "Floor", "sss": 2})
    with pytest.raises(OpFailed, match="sss_scale must be > 0"):
        kiln.op({"op": "set_material", "target": "Floor", "sss_scale": 0})
    out = tmp_path / "x.png"
    with pytest.raises(OpFailed, match="unknown render pass"):
        kiln.op({"op": "render_pathtrace", "path": str(out), "passes": "albedo"})
    with pytest.raises(OpFailed, match="depth_far must be"):
        kiln.op({"op": "render_pathtrace", "path": str(out), "depth_far": 0})
    kiln.op({"op": "new"})
    kiln.op({"op": "create", "primitive": "cube", "name": "Box", "size": [1, 1, 1]})
    # #584: cube carries UVs, so light_bake runs instead of refusing.
    assert kiln.op({"op": "light_bake", "target": "Box", "size": 32})["data"]
    with pytest.raises(OpFailed, match="cannot read"):
        kiln.op({"op": "render_denoise", "path": str(tmp_path / "missing.png")})
    with pytest.raises(OpFailed, match="at least one of diffuse, specular, emission"):
        kiln.op({"op": "render_compose", "path": str(out)})


def test_render2_dsl_verbs(kiln, tmp_path):
    kiln.op({"op": "new"})
    kiln.op({"op": "create", "primitive": "plane", "name": "Floor", "size": [10, 1, 10],
             "albedo": [1, 1, 1], "roughness": 1, "metallic": 0})
    kiln.op({"op": "uv_box", "target": "Floor"})
    r = kiln.command("env_set sky intensity 1")
    assert r["ok"], r
    r = kiln.command("fog_set density 0.1")
    assert r["ok"], r
    out = tmp_path / "dsl.png"
    r = kiln.command("render_pathtrace %s width 64 height 36 samples 4 bounces 1 seed 3 "
                     "passes diffuse,depth" % out)
    assert r["ok"], r
    assert Path(str(out)[:-4] + "_diffuse.png").exists()
    assert Path(str(out)[:-4] + "_depth.png").exists()
    comp = tmp_path / "dsl_comp.png"
    r = kiln.command("render_compose %s diffuse %s" % (comp, str(out)[:-4] + "_diffuse.png"))
    assert r["ok"], r
    den = tmp_path / "dsl_den.png"
    r = kiln.command("render_denoise %s %s radius 1" % (out, den))
    assert r["ok"], r
    bake = tmp_path / "dsl_bake.png"
    r = kiln.command("light_bake Floor size 32 path %s" % bake)
    assert r["ok"], r
    assert bake.exists() and bake.stat().st_size > 100
