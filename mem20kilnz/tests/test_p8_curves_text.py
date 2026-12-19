"""Tests for v4.0 P8 — Curves, text, metaballs, volumes, clouds.

What already existed (NURBS curves/surfaces + loft/sweep/revolve,
homogeneous fog, procedural noise textures, voxel surface nets) is
covered by test_nurbs.py / test_render2.py / test_texturing.py /
test_retopo_sculpt.py. This file covers the P8 gaps: text from a
real TrueType font, the metaball implicit field and its
polygonization, bounded heterogeneous cloud volumes in the path
tracer, and curve finishing (arc length, bevel tube).

Expected values are analytic, not recorded from a previous run:

- Metaball field: f(p) = sum of strength*(1-(d/r)^2)^2 inside each
  radius, exactly 0 outside. One ball s=1, r=1, threshold 0.5 has
  isosurface radius sqrt(1-sqrt(0.5)) = 0.5412 and volume
  4/3*pi*r_iso^3 = 0.664.
- Cloud: a constant-density box (noise 0, falloff 0) has optical
  depth density*path and transmittance exp(-tau) (Beer-Lambert).
- Curve: the rational circle of radius 2 has length 4*pi; a tube
  of radius r along it has volume A_polygon * L by Pappus, with
  A_polygon = (n/2) r^2 sin(2*pi/n) for n sides.
- Text: bounds height of "H" is the cap height the op reports;
  advance is additive over glyphs up to kerning (never larger).
"""

import hashlib
import json
import math
import struct
import zlib
from pathlib import Path

import pytest

from mem20kilnz.errors import OpFailed


def describe(kiln):
    return json.loads(kiln.op({"op": "describe"})["message"])


# -- op surface ---------------------------------------------------------

def test_p8_op_surface_is_502(kiln):
    assert kiln.ping()["ops"] == 1593
    names = kiln.op_names()
    for name in ("text_create", "metaball_create", "metaball_add",
                 "metaball_field", "metaball_polygonize", "cloud_create",
                 "cloud_density", "cloud_report", "curve_measure",
                 "curve_mesh"):
        assert name in names, name


# -- metaballs ----------------------------------------------------------

def test_metaball_field_is_analytic(kiln):
    kiln.op({"op": "new"})
    kiln.op({"op": "metaball_create", "name": "Blob", "threshold": 0.5,
             "balls": [{"center": [0, 0, 0], "radius": 2.0, "strength": 1.0}]})
    # Centre: full strength. d=1, r=2: (1-0.25)^2 = 0.5625.
    # On the radius and beyond: exactly 0 (compact support).
    for point, expected in (([0, 0, 0], 1.0), ([1, 0, 0], 0.5625),
                            ([0, 0, 1.5], (1 - 0.5625) ** 2),
                            ([2, 0, 0], 0.0), ([5, 5, 5], 0.0)):
        r = kiln.op({"op": "metaball_field", "set": "Blob",
                     "point": point})["data"]
        assert r["field"] == pytest.approx(expected, abs=1e-9), point
        assert r["inside"] is (expected >= 0.5)
    # Gradient at (1,0,0): -4*s*(1-q)/r^2 * (p-c), q=0.25 ->
    # -4*0.75/4 * (1,0,0) = (-0.75, 0, 0): pointing back to centre.
    r = kiln.op({"op": "metaball_field", "set": "Blob",
                 "point": [1, 0, 0]})["data"]
    assert r["gradient"] == pytest.approx([-0.75, 0.0, 0.0], abs=1e-6)


def test_metaball_fields_sum_and_subtract(kiln):
    kiln.op({"op": "new"})
    kiln.op({"op": "metaball_create", "name": "Pair", "threshold": 0.5,
             "balls": [{"center": [-0.5, 0, 0], "radius": 1.0},
                       {"center": [0.5, 0, 0], "radius": 1.0}]})
    # Midpoint is 0.5 from each centre: 2*(1-0.25)^2 = 1.125.
    r = kiln.op({"op": "metaball_field", "set": "Pair",
                 "point": [0, 0, 0]})["data"]
    assert r["field"] == pytest.approx(1.125, abs=1e-9)
    # A negative ball carves: strength -1 at the midpoint removes
    # its full contribution there.
    kiln.op({"op": "metaball_add", "set": "Pair", "center": [0, 0, 0],
             "radius": 0.5, "strength": -1.0})
    r = kiln.op({"op": "metaball_field", "set": "Pair",
                 "point": [0, 0, 0]})["data"]
    assert r["field"] == pytest.approx(0.125, abs=1e-9)
    assert r["inside"] is False


def test_metaball_polygonize_matches_analytic_sphere(kiln):
    kiln.op({"op": "new"})
    kiln.op({"op": "metaball_create", "name": "One", "threshold": 0.5,
             "balls": [{"center": [0, 0, 0], "radius": 1.0, "strength": 1.0}]})
    r_iso = math.sqrt(1 - math.sqrt(0.5))
    v_exact = 4.0 / 3.0 * math.pi * r_iso ** 3
    errors = {}
    for res in (32, 96):
        r = kiln.op({"op": "metaball_polygonize", "set": "One",
                     "name": "Iso%d" % res, "resolution": res})["data"]
        assert r["watertight"] is True
        assert r["boundary_edges"] == 0
        assert r["clipped_by_bounds"] is False
        errors[res] = abs(r["volume"] - v_exact) / v_exact
    # Surface nets converge: fine grid within 3% of analytic, and
    # closer than the coarse grid.
    assert errors[96] < 0.03, errors
    assert errors[96] < errors[32], errors


def test_metaball_two_balls_merge_and_negative_carves(kiln):
    kiln.op({"op": "new"})
    kiln.op({"op": "metaball_create", "name": "Merge", "threshold": 0.5,
             "balls": [{"center": [-0.4, 0, 0], "radius": 1.0},
                       {"center": [0.4, 0, 0], "radius": 1.0}]})
    merged = kiln.op({"op": "metaball_polygonize", "set": "Merge",
                      "name": "Merged", "resolution": 64})["data"]
    assert merged["watertight"] is True
    r_iso = math.sqrt(1 - math.sqrt(0.5))
    single = 4.0 / 3.0 * math.pi * r_iso ** 3
    # Merged volume exceeds one sphere. It also exceeds two
    # disjoint iso-spheres: the fields sum, so the waist bulges
    # (at the midpoint plane the surface sits at y=0.583, past the
    # single-ball iso radius 0.541) — that bulge is the metaball
    # merge, measured here at 1.47 against 2*single = 1.33.
    assert single < merged["volume"] < 2.6 * single
    kiln.op({"op": "metaball_add", "set": "Merge", "center": [0, 0, 0],
             "radius": 0.7, "strength": -1.2})
    carved = kiln.op({"op": "metaball_polygonize", "set": "Merge",
                      "name": "Carved", "resolution": 64})["data"]
    assert carved["watertight"] is True
    assert carved["volume"] < merged["volume"]


def test_metaball_refusals_name_the_reason(kiln):
    kiln.op({"op": "new"})
    with pytest.raises(OpFailed, match="no metaball set"):
        kiln.op({"op": "metaball_field", "set": "Nope", "point": [0, 0, 0]})
    with pytest.raises(OpFailed, match="has no balls"):
        kiln.op({"op": "metaball_create", "name": "Empty"})
    kiln.op({"op": "metaball_create", "name": "Weak", "threshold": 2.0,
             "balls": [{"center": [0, 0, 0], "radius": 1.0, "strength": 1.0}]})
    with pytest.raises(OpFailed, match="below the threshold"):
        kiln.op({"op": "metaball_polygonize", "set": "Weak"})
    with pytest.raises(OpFailed, match="already|exists"):
        kiln.op({"op": "metaball_create", "name": "Weak",
                 "balls": [{"center": [0, 0, 0], "radius": 1.0}]})


# -- clouds -------------------------------------------------------------

def test_cloud_constant_density_is_beer_lambert(kiln):
    kiln.op({"op": "new"})
    kiln.op({"op": "cloud_create", "name": "Box", "center": [0, 0, 0],
             "size": [2, 4, 6], "density": 0.5, "noise": 0, "falloff": 0})
    r = kiln.op({"op": "cloud_density", "cloud": "Box",
                 "point": [0.5, 0, 0]})["data"]
    assert r["density"] == pytest.approx(0.5, abs=1e-9)
    r = kiln.op({"op": "cloud_density", "cloud": "Box",
                 "point": [5, 0, 0]})["data"]
    assert r["density"] == 0.0
    rep = kiln.op({"op": "cloud_report", "cloud": "Box"})["data"]
    assert rep["mean_density"] == pytest.approx(0.5, abs=1e-6)
    # tau along each axis = density * size on that axis, exactly.
    for axis, size in (("x", 2), ("y", 4), ("z", 6)):
        tau = rep["axes"][axis]["optical_depth"]
        assert tau == pytest.approx(0.5 * size, abs=1e-5), axis
        assert rep["axes"][axis]["transmittance"] == pytest.approx(
            math.exp(-0.5 * size), abs=1e-5), axis


def test_cloud_noise_is_deterministic_and_shaped(kiln):
    kiln.op({"op": "new"})
    kiln.op({"op": "cloud_create", "name": "Puff", "center": [0, 0, 0],
             "size": [4, 2, 4], "density": 2.0, "noise": 1.0,
             "coverage": 0.3, "frequency": 1.5, "seed": 7,
             "falloff": 0.4})
    a = kiln.op({"op": "cloud_density", "cloud": "Puff",
                 "point": [0.3, 0.1, -0.2]})["data"]["density"]
    b = kiln.op({"op": "cloud_density", "cloud": "Puff",
                 "point": [0.3, 0.1, -0.2]})["data"]["density"]
    assert a == b  # same point, same density, every time
    assert 0.0 <= a <= 2.0
    # Falloff: density is 0 at the box face.
    face = kiln.op({"op": "cloud_density", "cloud": "Puff",
                    "point": [2.0, 0, 0]})["data"]["density"]
    assert face == pytest.approx(0.0, abs=1e-9)
    rep = kiln.op({"op": "cloud_report", "cloud": "Puff"})["data"]
    # Shaped cloud: mean density well below the peak density.
    assert 0.0 < rep["mean_density"] < 1.0
    # Higher coverage keeps less of the noise field.
    kiln.op({"op": "cloud_create", "name": "Sparse", "center": [0, 0, 0],
             "size": [4, 2, 4], "density": 2.0, "noise": 1.0,
             "coverage": 0.7, "frequency": 1.5, "seed": 7,
             "falloff": 0.4})
    sparse = kiln.op({"op": "cloud_report", "cloud": "Sparse"})["data"]
    assert sparse["mean_density"] < rep["mean_density"]


def test_cloud_refusals_name_the_reason(kiln):
    kiln.op({"op": "new"})
    with pytest.raises(OpFailed, match="no cloud"):
        kiln.op({"op": "cloud_report", "cloud": "Nope"})
    with pytest.raises(OpFailed, match="coverage"):
        kiln.op({"op": "cloud_create", "name": "Bad", "coverage": 1.5})
    with pytest.raises(OpFailed, match="size must be positive"):
        kiln.op({"op": "cloud_create", "name": "Bad", "size": [1, 0, 1]})


# -- cloud rendering ------------------------------------------------------

def _decode_png(path: Path):
    raw = path.read_bytes()
    assert raw[:8] == b"\x89PNG\r\n\x1a\n"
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
        elif kind == b"IEND":
            break
        pos += 12 + ln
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


def _patch_mean(px, w, cx, cy, s=4):
    acc = [0.0, 0.0, 0.0]
    n = 0
    for y in range(cy - s, cy + s):
        for x in range(cx - s, cx + s):
            i = (y * w + x) * 4
            for c in range(3):
                acc[c] += px[i + c]
            n += 1
    return [a / n for a in acc]


def _srgb_decode(b):
    l = b / 255.0
    return l / 12.92 if l <= 0.04045 else ((l + 0.055) / 1.055) ** 2.4


def test_cloud_extinguishes_emissive_panel(kiln, tmp_path):
    """Emissive panel behind a constant-density cloud box: the
    centre renders at exp(-tau) of clear, tau = density * box
    depth = 0.5 * 2 = 1, so 0.368 of clear in linear light.
    Albedo 0 makes the cloud purely absorbing, so no in-scatter
    adds back — the measurement is pure Beer-Lambert."""
    centres = {}
    for cloud in (False, True):
        kiln.op({"op": "new"})
        kiln.op({"op": "create", "primitive": "plane", "name": "Panel",
                 "size": [4, 1, 4], "translation": [0, 1, -2],
                 "rotation": [90, 0, 0], "albedo": [1, 1, 1],
                 "roughness": 1, "metallic": 0})
        kiln.op({"op": "set_material", "target": "Panel", "emission": 1})
        kiln.op({"op": "lookat", "eye": [0, 1, 1], "center": [0, 1, -2]})
        if cloud:
            kiln.op({"op": "cloud_create", "name": "Veil",
                     "center": [0, 1, -0.5], "size": [4, 4, 2],
                     "density": 0.5, "noise": 0, "falloff": 0,
                     "albedo": [0, 0, 0]})
        out = tmp_path / ("cloud_%s.png" % cloud)
        kiln.op({"op": "render_pathtrace", "path": str(out), "width": 96,
                 "height": 54, "samples": 64, "bounces": 0})
        w, h, px = _decode_png(out)
        centres[cloud] = _patch_mean(px, w, w // 2, h // 2, 5)
    clear = _srgb_decode(centres[False][0])
    veiled = _srgb_decode(centres[True][0])
    assert clear > 0.9, centres
    ratio = veiled / clear
    assert ratio == pytest.approx(math.exp(-1.0), rel=0.15), centres


def test_cloud_shadows_sunlit_plane(kiln, tmp_path):
    """A constant cloud between a straight-down Sun and a white
    plane cuts the direct light by exp(-tau), tau = 0.5*2 = 1.
    Shadow transmittance is deterministic quadrature, so the
    ratio is tight. The cloud is above the camera's view of the
    centre patch edge-on... camera looks down at an angle; the
    centre ray also crosses the cloud, so the total ratio is
    exp(-tau_shadow) * exp(-tau_view) with tau_view < tau_shadow.
    The assertion is therefore a band, and the control is clear."""
    means = {}
    for cloud in (False, True):
        kiln.op({"op": "new"})
        kiln.op({"op": "create", "primitive": "plane", "name": "Floor",
                 "size": [10, 1, 10], "albedo": [1, 1, 1],
                 "roughness": 1, "metallic": 0})
        kiln.op({"op": "light_add", "type": "sun", "name": "Sun",
                 "rotation": [-90, 0, 0], "color": [1, 1, 1],
                 "intensity": 1})
        kiln.op({"op": "lookat", "eye": [0, 2.5, 2.5], "center": [0, 0, 0]})
        if cloud:
            kiln.op({"op": "cloud_create", "name": "Shade",
                     "center": [0, 3, 0], "size": [8, 2, 8],
                     "density": 0.5, "noise": 0, "falloff": 0,
                     "albedo": [0, 0, 0]})
        out = tmp_path / ("shade_%s.png" % cloud)
        data = kiln.op({"op": "render_pathtrace", "path": str(out),
                        "width": 96, "height": 54, "samples": 32,
                        "bounces": 0})["data"]
        means[cloud] = data["mean"][0]
    assert 0.31 < means[False] < 0.33, means
    ratio = means[True] / means[False]
    # Shadow tau = 1 alone gives 0.368; view-ray extinction only
    # lowers it further. In-scatter is zero (albedo 0).
    assert 0.05 < ratio < 0.42, (means, ratio)


def test_cloud_render_determinism(kiln, tmp_path):
    kiln.op({"op": "new"})
    kiln.op({"op": "create", "primitive": "plane", "name": "Floor",
             "size": [10, 1, 10], "albedo": [1, 1, 1],
             "roughness": 1, "metallic": 0})
    kiln.op({"op": "light_add", "type": "sun", "name": "Sun",
             "rotation": [-60, 30, 0], "color": [1, 1, 1], "intensity": 2})
    kiln.op({"op": "cloud_create", "name": "Puff", "center": [0, 2, 0],
             "size": [5, 2, 5], "density": 1.2, "noise": 1.0,
             "coverage": 0.3, "seed": 3})
    kiln.op({"op": "lookat", "eye": [0, 2.5, 5], "center": [0, 1, 0]})
    hashes = []
    for i in range(3):
        out = tmp_path / ("cdet_%d.png" % i)
        kiln.op({"op": "render_pathtrace", "path": str(out), "width": 96,
                 "height": 54, "samples": 16, "bounces": 2, "seed": 7})
        hashes.append(hashlib.sha256(out.read_bytes()).hexdigest())
    assert len(set(hashes)) == 1, hashes


# -- text ---------------------------------------------------------------

def test_text_h_is_watertight_with_cap_height(kiln):
    kiln.op({"op": "new"})
    r = kiln.op({"op": "text_create", "text": "H", "name": "Sign",
                 "size": 2.0, "depth": 0.5})["data"]
    assert r["watertight"] is True
    assert r["glyphs"] == 1
    assert r["missing_glyphs"] == 0
    assert r["volume"] > 0
    # Bounds height of H is the cap height; depth is exact.
    height = r["local_max"][1] - r["local_min"][1]
    assert height == pytest.approx(r["cap_height"], rel=0.02)
    assert 0.55 * 2.0 < r["cap_height"] < 0.85 * 2.0
    assert r["local_max"][2] - r["local_min"][2] == pytest.approx(0.5)
    assert r["local_min"][1] == pytest.approx(0.0, abs=0.02)


def test_text_word_advance_and_holes(kiln):
    kiln.op({"op": "new"})
    word = kiln.op({"op": "text_create", "text": "Kilnz", "name": "Word",
                    "size": 1.0, "depth": 0.2})["data"]
    assert word["watertight"] is True
    assert word["glyphs"] == 5
    # Advance is additive up to kerning: the word is no wider than
    # the sum of its letters, and wider than any single letter.
    total = 0.0
    for i, ch in enumerate("Kilnz"):
        one = kiln.op({"op": "text_create", "text": ch,
                       "name": "L%d" % i, "size": 1.0,
                       "depth": 0.2})["data"]
        total += one["advance"]
        assert word["advance"] > one["advance"]
    assert word["advance"] <= total + 1e-9
    # 'O' has a counter (hole): still watertight, and its volume is
    # less than its bounding box.
    o = kiln.op({"op": "text_create", "text": "O", "name": "Oh",
                 "size": 1.0, "depth": 0.2})["data"]
    assert o["watertight"] is True
    bbox = ((o["local_max"][0] - o["local_min"][0]) *
            (o["local_max"][1] - o["local_min"][1]) * 0.2)
    assert o["volume"] < bbox
    # Composite glyph (e + acute in the font) builds watertight.
    e = kiln.op({"op": "text_create", "text": "é", "name": "Eacute",
                 "size": 1.0, "depth": 0.2})["data"]
    assert e["watertight"] is True
    assert e["missing_glyphs"] == 0


def test_text_missing_glyph_and_multiline(kiln):
    kiln.op({"op": "new"})
    r = kiln.op({"op": "text_create", "text": "A\U0010FFFFB",
                 "name": "Miss", "size": 1.0, "depth": 0.2})["data"]
    assert r["missing_glyphs"] == 1
    assert r["glyphs"] == 3
    assert r["watertight"] is True
    one = kiln.op({"op": "text_create", "text": "A", "name": "One",
                   "size": 1.0, "depth": 0.2})["data"]
    two = kiln.op({"op": "text_create", "text": "A\nA", "name": "Two",
                   "size": 1.0, "depth": 0.2})["data"]
    assert two["advance"] == pytest.approx(one["advance"], abs=1e-6)
    h_one = one["local_max"][1] - one["local_min"][1]
    h_two = two["local_max"][1] - two["local_min"][1]
    assert h_two > h_one + 0.8  # a full line height taller


def test_text_determinism_and_export(kiln, tmp_path):
    hashes = []
    for i in range(2):
        kiln.op({"op": "new"})
        kiln.op({"op": "text_create", "text": "Kilnz 4.0", "name": "Sign",
                 "size": 1.0, "depth": 0.25})
        out = tmp_path / ("sign_%d.glb" % i)
        kiln.export(str(out))
        hashes.append(hashlib.sha256(out.read_bytes()).hexdigest())
    assert hashes[0] == hashes[1]


def test_text_refusals_name_the_reason(kiln):
    kiln.op({"op": "new"})
    with pytest.raises(OpFailed, match="text"):
        kiln.op({"op": "text_create", "text": ""})
    with pytest.raises(OpFailed, match="font"):
        kiln.op({"op": "text_create", "text": "Hi",
                 "font": "/nonexistent/font.ttf"})
    with pytest.raises(OpFailed, match="size"):
        kiln.op({"op": "text_create", "text": "Hi", "size": 0})
    with pytest.raises(OpFailed, match="control"):
        kiln.op({"op": "text_create", "text": "a\tb"})


# -- curve finishing ------------------------------------------------------

def test_curve_measure_circle_and_line(kiln):
    kiln.op({"op": "new"})
    kiln.op({"op": "nurbs_circle", "name": "Ring", "radius": 2.0,
             "center": [0, 0, 0], "axis": "z"})
    r = kiln.op({"op": "curve_measure", "curve": "Ring"})["data"]
    assert r["closed"] is True
    assert r["length"] == pytest.approx(4 * math.pi, rel=1e-4)
    assert r["bounds_min"][0] == pytest.approx(-2.0, abs=0.01)
    assert r["bounds_max"][0] == pytest.approx(2.0, abs=0.01)
    kiln.op({"op": "nurbs_curve", "name": "Rail", "degree": 1,
             "points": [[0, 0, 0], [3, 0, 0], [3, 4, 0]]})
    r = kiln.op({"op": "curve_measure", "curve": "Rail"})["data"]
    assert r["closed"] is False
    assert r["length"] == pytest.approx(7.0, abs=1e-6)


def test_curve_mesh_torus_volume(kiln):
    kiln.op({"op": "new"})
    kiln.op({"op": "nurbs_circle", "name": "Ring", "radius": 2.0,
             "center": [0, 0, 0], "axis": "z"})
    sides, radius = 32, 0.1
    r = kiln.op({"op": "curve_mesh", "curve": "Ring", "name": "Torus",
                 "radius": radius, "sides": sides,
                 "stations": 128})["data"]
    assert r["watertight"] is True
    assert r["closed"] is True
    assert r["length"] == pytest.approx(4 * math.pi, rel=1e-3)
    # Pappus: V = A_polygon * L, A = (n/2) r^2 sin(2*pi/n).
    area = 0.5 * sides * radius ** 2 * math.sin(2 * math.pi / sides)
    assert r["volume"] == pytest.approx(area * 4 * math.pi, rel=0.02)


def test_curve_mesh_open_tube_is_capped(kiln):
    kiln.op({"op": "new"})
    kiln.op({"op": "nurbs_curve", "name": "Rail", "degree": 3,
             "points": [[0, 0, 0], [1, 1, 0], [2, 1, 0], [3, 0, 0]]})
    sides, radius = 16, 0.05
    r = kiln.op({"op": "curve_mesh", "curve": "Rail", "name": "Tube",
                 "radius": radius, "sides": sides,
                 "stations": 64})["data"]
    assert r["watertight"] is True
    assert r["closed"] is False
    area = 0.5 * sides * radius ** 2 * math.sin(2 * math.pi / sides)
    assert r["volume"] == pytest.approx(area * r["length"], rel=0.05)


def test_curve_refusals_name_the_reason(kiln):
    kiln.op({"op": "new"})
    with pytest.raises(OpFailed, match="no curve"):
        kiln.op({"op": "curve_measure", "curve": "Nope"})
    kiln.op({"op": "nurbs_circle", "name": "Ring", "radius": 1.0})
    with pytest.raises(OpFailed, match="radius"):
        kiln.op({"op": "curve_mesh", "curve": "Ring", "radius": 0})
    with pytest.raises(OpFailed, match="sides"):
        kiln.op({"op": "curve_mesh", "curve": "Ring", "sides": 2})


# -- persistence ----------------------------------------------------------

def test_p8_state_round_trips(kiln, tmp_path):
    kiln.op({"op": "new"})
    kiln.op({"op": "metaball_create", "name": "Blob", "threshold": 0.4,
             "balls": [{"center": [0, 0.5, 0], "radius": 1.0},
                       {"center": [0.8, 0.5, 0], "radius": 0.7,
                        "strength": -0.5}]})
    kiln.op({"op": "cloud_create", "name": "Puff", "center": [0, 3, 0],
             "size": [5, 2, 5], "density": 1.2, "coverage": 0.3,
             "seed": 9})
    before = kiln.op({"op": "metaball_field", "set": "Blob",
                      "point": [0.2, 0.5, 0]})["data"]["field"]
    path = tmp_path / "scene.kilnz.json"
    kiln.save(str(path))
    kiln.op({"op": "new"})
    desc = describe(kiln)
    assert desc["metaballs"] == []
    assert desc["clouds"] == []
    kiln.open(str(path))
    desc = describe(kiln)
    assert [m["name"] for m in desc["metaballs"]] == ["Blob"]
    assert desc["metaballs"][0]["balls"] == 2
    assert desc["metaballs"][0]["threshold"] == pytest.approx(0.4)
    assert [c["name"] for c in desc["clouds"]] == ["Puff"]
    after = kiln.op({"op": "metaball_field", "set": "Blob",
                     "point": [0.2, 0.5, 0]})["data"]["field"]
    assert after == pytest.approx(before, abs=1e-12)
    # Undo removes the cloud creation (mutating op pushes undo).
    kiln.op({"op": "cloud_create", "name": "Second"})
    kiln.op({"op": "undo"})
    desc = describe(kiln)
    assert [c["name"] for c in desc["clouds"]] == ["Puff"]
