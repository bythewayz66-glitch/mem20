"""v4.5 slice 5 — render/physics/sequencer/tracking gaps.

Four gaps from Jesse's v4.5 list, each measured against a control
the old code would fail:

- Path tracer samples normal, occlusion and emissive textures
  (was base colour + metallic-roughness only). Emissive map
  replaces albedo in the emission term; occlusion attenuates
  indirect light only (environment + bounces), never direct
  punctual light; the normal map perturbs the shading normal
  through the UV-gradient tangent frame, scaled by normal_scale.
- Box-box contacts build a manifold by incident-face clipping
  (was one support-midpoint point per pair): a 5-box stack and an
  offset stack rest stably instead of balancing on a point.
- Sequencer audio strips: WAV placed sample-accurately on the
  frame grid, mixed with gain/fades, muxed into the AVI as a PCM
  stream and/or written as a WAV sidecar. Was "audio: none".
- Camera roll is represented (rotation_deg.z, both renderers)
  and solved by track_camera/track_validate. Was named
  unobservable.
"""
from __future__ import annotations

import math
import struct
import zlib
from pathlib import Path

import pytest

from mem20kilnz.errors import OpFailed


# -- helpers ---------------------------------------------------------------

def _decode_png(path: Path) -> tuple[int, int, bytearray]:
    raw = path.read_bytes()
    assert raw[:8] == b"\x89PNG\r\n\x1a\n", "not a PNG"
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


def _region_std(px, w, x0, x1, y0, y1):
    vals = []
    for y in range(y0, y1):
        for x in range(x0, x1):
            i = (y * w + x) * 4
            vals.append((px[i] + px[i + 1] + px[i + 2]) / 3.0)
    mean = sum(vals) / len(vals)
    return math.sqrt(sum((v - mean) ** 2 for v in vals) / len(vals)), mean


def _render(kiln, path, **kw):
    params = {"op": "render_pathtrace", "path": str(path)}
    params.update(kw)
    return kiln.op(params)["data"]


def _panel_scene(kiln):
    kiln.op({"op": "new"})
    kiln.op({"op": "create", "primitive": "plane", "name": "Panel",
             "size": [4, 1, 4], "translation": [0, 1, -2],
             "rotation": [90, 0, 0], "albedo": [1, 1, 1],
             "roughness": 1, "metallic": 0})
    kiln.op({"op": "set_material", "target": "Panel", "emission": 1})
    kiln.op({"op": "lookat", "eye": [0, 1, 1], "center": [0, 1, -2]})


def _floor_scene(kiln):
    kiln.op({"op": "new"})
    kiln.op({"op": "create", "primitive": "plane", "name": "Floor",
             "size": [10, 1, 10], "albedo": [1, 1, 1],
             "roughness": 1, "metallic": 0})
    kiln.op({"op": "lookat", "eye": [0, 2.5, 2.5], "center": [0, 0, 0]})


# -- 1. path tracer texture slots -------------------------------------------

def test_emissive_texture_replaces_albedo(kiln, tmp_path):
    """Emission 1, white albedo: control panel is white. A solid-red
    emissive map makes it red (green/blue ~0); a black emissive map
    makes it black despite emission 1. The old tracer ignored the
    slot and rendered white in all three cases."""
    out = tmp_path / "em.png"
    _panel_scene(kiln)
    _render(kiln, out, width=96, height=54, samples=8, bounces=0)
    w, h, px = _decode_png(out)
    centre = _patch_mean(px, w, w // 2, h // 2, 5)
    assert all(c > 240 for c in centre), centre

    kiln.op({"op": "texture_create", "name": "T_Red", "kind": "gradient",
             "size": 16, "colors": [[1, 0, 0], [1, 0, 0]]})
    kiln.op({"op": "set_texture", "target": "Panel", "slot": "emissive",
             "texture": "T_Red"})
    _render(kiln, out, width=96, height=54, samples=8, bounces=0)
    w, h, px = _decode_png(out)
    centre = _patch_mean(px, w, w // 2, h // 2, 5)
    assert centre[0] > 240, centre
    assert centre[1] < 10 and centre[2] < 10, centre

    kiln.op({"op": "texture_create", "name": "T_Black", "kind": "gradient",
             "size": 16, "colors": [[0, 0, 0], [0, 0, 0]]})
    kiln.op({"op": "set_texture", "target": "Panel", "slot": "emissive",
             "texture": "T_Black"})
    data = _render(kiln, out, width=96, height=54, samples=8, bounces=0)
    w, h, px = _decode_png(out)
    centre = _patch_mean(px, w, w // 2, h // 2, 5)
    assert max(centre) < 10, centre
    assert data["mean"][0] < 0.02, data["mean"]


def test_occlusion_attenuates_indirect_not_direct(kiln, tmp_path):
    """Black occlusion map, strength 1: under environment light the
    floor goes dark (indirect attenuated); under a Sun alone the
    same floor renders as the control (direct light is not
    attenuated — glTF semantics). Strength 0.5 lands between."""
    out = tmp_path / "ao.png"

    def centre():
        _render(kiln, out, width=96, height=54, samples=8, bounces=0)
        w, h, px = _decode_png(out)
        return _patch_mean(px, w, w // 2, h // 2, 5)

    _floor_scene(kiln)
    kiln.op({"op": "env_set", "mode": "sky"})
    lit = centre()
    assert all(c > 80 for c in lit), lit
    kiln.op({"op": "texture_create", "name": "T_AO", "kind": "gradient",
             "size": 16, "colors": [[0, 0, 0], [0, 0, 0]]})
    kiln.op({"op": "set_texture", "target": "Floor", "slot": "occlusion",
             "texture": "T_AO"})
    dark = centre()
    assert max(dark) < 0.35 * max(lit), (dark, lit)
    kiln.op({"op": "set_material", "target": "Floor",
             "occlusion_strength": 0.5})
    half = centre()
    assert max(dark) < max(half) < max(lit), (dark, half, lit)

    # Direct light only: occlusion map must not dim the Sun term.
    _floor_scene(kiln)
    kiln.op({"op": "light_add", "type": "sun", "name": "Sun",
             "rotation": [-90, 0, 0], "color": [1, 1, 1],
             "intensity": 1})
    control = centre()
    kiln.op({"op": "texture_create", "name": "T_AO", "kind": "gradient",
             "size": 16, "colors": [[0, 0, 0], [0, 0, 0]]})
    kiln.op({"op": "set_texture", "target": "Floor", "slot": "occlusion",
             "texture": "T_AO"})
    occluded = centre()
    assert abs(occluded[0] - control[0]) < 3, (occluded, control)


def test_normal_texture_perturbs_shading(kiln, tmp_path):
    """Strong checker normal map on a sunlit floor: shading variance
    across the floor jumps versus the flat control, and
    normal_scale ~0 returns to flat. The old tracer ignored the
    slot, so variance never moved."""
    out = tmp_path / "nrm.png"

    def floor_std():
        _render(kiln, out, width=128, height=72, samples=8, bounces=0)
        w, h, px = _decode_png(out)
        return _region_std(px, w, 24, 104, 30, 66)

    _floor_scene(kiln)
    kiln.op({"op": "light_add", "type": "sun", "name": "Sun",
             "rotation": [-50, 30, 0], "color": [1, 1, 1],
             "intensity": 2})
    flat_std, flat_mean = floor_std()
    kiln.op({"op": "texture_create", "name": "T_N", "kind": "checker",
             "size": 64, "colors": [[1, 1, 0.6], [0, 0, 0.6]]})
    kiln.op({"op": "uv_box", "target": "Floor", "scale": 1})
    kiln.op({"op": "set_texture", "target": "Floor", "slot": "normal",
             "texture": "T_N"})
    bumped_std, _ = floor_std()
    assert bumped_std > flat_std + 8, (bumped_std, flat_std)
    kiln.op({"op": "set_material", "target": "Floor",
             "normal_scale": 0.001})
    scaled_std, _ = floor_std()
    assert scaled_std < flat_std + 3, (scaled_std, flat_std)
    assert flat_mean > 50, flat_mean


# -- 2. physics stacking -----------------------------------------------------

def _stack(kiln, count=5, offset=0.0, steps=1440):
    bodies = []
    for i in range(count):
        bodies.append({
            "name": "Box%d" % i, "shape": "box",
            "position": [offset * i, 0.26 + i * 0.51, 0],
            "half_extents": [0.25, 0.25, 0.25],
            "restitution": 0.05, "friction": 0.8})
    kiln.op({"op": "new"})
    return kiln.op({"op": "physics_rigid", "bodies": bodies,
                    "dt": 1.0 / 240.0, "steps": steps})["data"]


def test_rigid_stack_of_five_rests_stably(kiln):
    """5 boxes dropped 1cm apart settle into a stack: each centre
    at its stacked height, no drift, no jitter, energy dissipated.
    One contact point per pair cannot resist the torque; the
    manifold can."""
    r = _stack(kiln)
    for i, body in enumerate(r["bodies"]):
        assert body["position"][1] == pytest.approx(0.25 + i * 0.5,
                                                    abs=0.03), body
        assert abs(body["position"][0]) < 0.05, body
        assert abs(body["position"][2]) < 0.05, body
        assert body["speed"] < 0.05, body
        for angle in body["rotation"]:
            assert abs(angle) < 5.0, body
    assert r["max_penetration"] < 0.05, r["max_penetration"]
    assert r["energy_final"] < r["energy_initial"]


def test_rigid_offset_stack_holds(kiln):
    """Each box offset 5cm from the one below: the stack leans on
    partial face contact and still rests — the manifold's spread
    points carry the offset load."""
    r = _stack(kiln, offset=0.05)
    for i, body in enumerate(r["bodies"]):
        assert body["position"][1] == pytest.approx(0.25 + i * 0.5,
                                                    abs=0.04), body
        assert body["speed"] < 0.08, body
        for angle in body["rotation"]:
            assert abs(angle) < 8.0, body


# -- 3. sequencer audio ------------------------------------------------------

def _write_wav(path: Path, samples, sample_rate=8000, channels=1,
               fmt=1, bits=16):
    """samples: interleaved floats in [-1, 1]."""
    if bits == 16:
        data = b"".join(struct.pack("<h", int(max(-1, min(1, s)) * 32767))
                        for s in samples)
    else:
        data = bytes(int((max(-1, min(1, s)) + 1) * 127.5) for s in samples)
    block = channels * bits // 8
    riff = (b"RIFF" + struct.pack("<I", 36 + len(data)) + b"WAVEfmt " +
            struct.pack("<IHHIIHH", 16, fmt, channels, sample_rate,
                        sample_rate * block, block, bits) +
            b"data" + struct.pack("<I", len(data)) + data)
    path.write_bytes(riff)


def _read_wav(path: Path):
    raw = path.read_bytes()
    assert raw[:4] == b"RIFF" and raw[8:12] == b"WAVE"
    fmt, channels, rate = struct.unpack_from("<HHI", raw, 20)
    bits = struct.unpack_from("<H", raw, 34)[0]
    assert raw[36:40] == b"data"
    ln = struct.unpack_from("<I", raw, 40)[0]
    samples = list(struct.unpack_from("<%dh" % (ln // 2), raw, 44))
    return fmt, channels, rate, bits, samples


def _audio_scene(kiln, tmp_path):
    kiln.op({"op": "new"})
    kiln.op({"op": "seq_config", "fps": 10, "width": 64, "height": 36,
             "sample_rate": 8000, "channels": 1})
    kiln.op({"op": "seq_add", "name": "Pic", "kind": "color",
             "color": [0.2, 0.2, 0.8], "start": 1, "duration": 20})
    dc = tmp_path / "dc.wav"
    _write_wav(dc, [0.5] * 8000)  # 1s DC at 8kHz
    return dc


def test_audio_strip_lands_sample_accurate(kiln, tmp_path):
    """fps 10, 8kHz: frame 11 starts at sample 8000. A DC 0.5 strip
    at gain 0.5 placed there reads exactly 0 before sample 8000 and
    ~0.25 after, in the WAV sidecar and inside the AVI."""
    dc = _audio_scene(kiln, tmp_path)
    kiln.op({"op": "seq_add", "name": "Tone", "kind": "audio",
             "path": str(dc), "start": 11, "duration": 10, "gain": 0.5})
    report = kiln.op({"op": "seq_report"})["data"]
    assert report["audio"]["strips"] == ["Tone"]
    assert report["audio"]["sample_rate"] == 8000
    avi = tmp_path / "cut.avi"
    side = tmp_path / "cut.wav"
    r = kiln.op({"op": "seq_render", "path": str(avi),
                 "audio_path": str(side)})["data"]
    assert r["audio"]["sample_frames"] == 16000
    assert r["audio"]["peak"] == pytest.approx(0.25, abs=0.01)
    assert r["audio"]["clipped_samples"] == 0
    assert r["audio"]["muxed_in_avi"] is True
    fmt, channels, rate, bits, samples = _read_wav(side)
    assert (fmt, channels, rate, bits) == (1, 1, 8000, 16)
    assert len(samples) == 16000
    assert all(s == 0 for s in samples[:8000])
    assert all(abs(s - 8192) <= 2 for s in samples[8000:])
    # AVI carries an auds stream and 01wb chunks totalling the mix.
    raw = avi.read_bytes()
    assert b"auds" in raw and b"01wb" in raw
    total = 0
    pos = raw.find(b"movi") + 4
    while pos + 8 <= len(raw):
        tag = raw[pos:pos + 4]
        ln = struct.unpack_from("<I", raw, pos + 4)[0]
        if tag == b"idx1":
            break
        if tag == b"01wb":
            total += ln
        pos += 8 + ln + (ln % 2)
    assert total == 16000 * 2, total


def test_audio_mix_fades_and_clipping(kiln, tmp_path):
    """Two strips sum; a fade-in ramps per sample; over-unity mix
    clamps with the clip counted and peak reported pre-clamp."""
    _audio_scene(kiln, tmp_path)
    dc = tmp_path / "dc_long.wav"
    _write_wav(dc, [0.5] * 16000)  # covers the full 20 frames
    kiln.op({"op": "seq_add", "name": "A", "kind": "audio",
             "path": str(dc), "start": 1, "duration": 20, "gain": 1.0,
             "fade_in": 10})
    kiln.op({"op": "seq_add", "name": "B", "kind": "audio",
             "path": str(dc), "start": 1, "duration": 20, "gain": 3.0,
             "channel": 1})
    side = tmp_path / "mix.wav"
    r = kiln.op({"op": "seq_render", "audio_path": str(side)})["data"]
    # Steady state: 0.5*1 + 0.5*3 = 2.0 peak, clamped.
    assert r["audio"]["peak"] == pytest.approx(2.0, abs=0.02)
    assert r["audio"]["clipped_samples"] > 0
    _, _, _, _, samples = _read_wav(side)
    assert samples[-1] == 32767
    # First sample: fade factor 1/8000 on strip A, B at full 1.5 ->
    # still clamped; use a fade-only render to measure the ramp.
    kiln.op({"op": "seq_remove", "name": "B"})
    kiln.op({"op": "seq_render", "audio_path": str(side)})
    _, _, _, _, samples = _read_wav(side)
    assert samples[0] < 10, samples[0]
    mid = samples[4000]  # halfway through the 10-frame (8000-sample) fade
    assert mid == pytest.approx(0.5 * 0.5 * 32767, rel=0.05), mid
    assert samples[-1] == pytest.approx(0.5 * 32767, rel=0.01)


def test_audio_refusals_name_the_reason(kiln, tmp_path):
    dc = _audio_scene(kiln, tmp_path)
    with pytest.raises(OpFailed, match="cannot read"):
        kiln.op({"op": "seq_add", "name": "X", "kind": "audio",
                 "path": str(tmp_path / "nope.wav")})
    bad = tmp_path / "bad.wav"
    _write_wav(bad, [0.0] * 100, fmt=6)  # mu-law: compressed
    with pytest.raises(OpFailed, match="not PCM"):
        kiln.op({"op": "seq_add", "name": "Y", "kind": "audio",
                 "path": str(bad)})
    with pytest.raises(OpFailed, match="kind must be"):
        kiln.op({"op": "seq_add", "name": "Z", "kind": "subtitle"})
    # No audio strips: report and render say so, picture-only AVI.
    report = kiln.op({"op": "seq_report"})["data"]
    assert report["audio"].startswith("none")
    avi = tmp_path / "pic.avi"
    r = kiln.op({"op": "seq_render", "path": str(avi)})["data"]
    assert r["audio"].startswith("none")
    assert b"auds" not in avi.read_bytes()


# -- 4. camera roll ----------------------------------------------------------

def _tracking_scene(kiln):
    kiln.op({"op": "new"})
    kiln.op({"op": "create", "primitive": "plane", "name": "Ground",
             "size": [30, 30], "albedo": [0.4, 0.4, 0.42]})
    cubes = [("Red", [1.2, 1.2, 1.2], [-2.0, 0.6, -0.5],
              [0.95, 0.35, 0.3]),
             ("Blue", [1.2, 1.8, 1.2], [0.0, 0.9, -1.5],
              [0.35, 0.45, 0.95]),
             ("Green", [1.0, 1.0, 1.0], [2.0, 0.5, 0.5],
              [0.35, 0.95, 0.4])]
    for i, (name, size, tr, alb) in enumerate(cubes):
        kiln.op({"op": "texture_create", "name": "T%d" % i,
                 "kind": "noise", "size": 256, "seed": 7 + i * 13,
                 "frequency": 8, "octaves": 4,
                 "colors": [[0.05, 0.05, 0.05], [1, 1, 1]]})
        kiln.op({"op": "create", "primitive": "cube", "name": name,
                 "size": size, "translation": tr, "albedo": alb})
        kiln.op({"op": "uv_box", "target": name, "scale": 1})
        kiln.op({"op": "set_texture", "target": name,
                 "slot": "base_color", "texture": "T%d" % i})


POINTS3D = [
    {"name": "red_c", "point": [-2.0, 0.6, 0.1]},
    {"name": "red_u", "point": [-2.2, 0.85, 0.1]},
    {"name": "blue_c", "point": [0.0, 0.9, -0.9]},
    {"name": "blue_u", "point": [0.2, 1.25, -0.9]},
    {"name": "green_c", "point": [2.0, 0.5, 1.0]},
    {"name": "green_u", "point": [1.85, 0.7, 1.0]},
]


def test_track_validate_recovers_roll(kiln):
    """Synthetic footage shot at a constant 20-degree roll, solver
    seeded 3 degrees off: roll error is measured against ground
    truth, from exact projections and from tracked points, and
    drift does not regress versus the unrolled harness."""
    _tracking_scene(kiln)
    r = kiln.op({"op": "track_validate", "points3d": POINTS3D,
                 "eye_start": [4, 2, 6.5], "eye_end": [-4, 2, 6.5],
                 "target": [0, 0.5, 0], "frames": 24,
                 "width": 320, "height": 180,
                 "roll_start_deg": 20, "roll_end_deg": 20})["data"]
    assert r["lost_frames"] == 0
    assert r["mean_drift_px"] < 0.5
    truth = r["camera_from_truth"]
    assert truth["frames_solved"] == 24
    assert truth["mean_roll_error_deg"] < 0.5, truth
    assert truth["mean_eye_error"] < 0.01, truth
    tracked = r["camera_from_tracked"]
    assert tracked["frames_solved"] == 24
    assert tracked["mean_roll_error_deg"] < 2.0, tracked
    assert tracked["mean_eye_error"] < 0.15, tracked


def test_track_validate_roll_ramp_and_zero(kiln):
    """Roll ramping -15 to +15 degrees across the shot is recovered
    per frame; the zero-roll harness still solves roll to ~0
    (seeded -3), so existing numbers do not regress."""
    _tracking_scene(kiln)
    r = kiln.op({"op": "track_validate", "points3d": POINTS3D,
                 "eye_start": [4, 2, 6.5], "eye_end": [-4, 2, 6.5],
                 "target": [0, 0.5, 0], "frames": 24,
                 "width": 320, "height": 180,
                 "roll_start_deg": -15, "roll_end_deg": 15})["data"]
    assert r["camera_from_truth"]["mean_roll_error_deg"] < 0.5
    assert r["camera_from_tracked"]["mean_roll_error_deg"] < 2.0
    r0 = kiln.op({"op": "track_validate", "points3d": POINTS3D,
                  "eye_start": [4, 2, 6.5], "eye_end": [-4, 2, 6.5],
                  "target": [0, 0.5, 0], "frames": 24,
                  "width": 320, "height": 180})["data"]
    assert r0["mean_drift_px"] < 0.5
    assert r0["camera_from_truth"]["mean_roll_error_deg"] < 0.5
    assert r0["camera_from_truth"]["mean_eye_error"] < 0.01
