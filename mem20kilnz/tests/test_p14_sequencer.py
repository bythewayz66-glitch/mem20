"""Tests for v4.0 P14 — Sequencer + motion tracking.

What already existed (NLA strips/drivers/easing/anim_bake, Family L
keyframe sheets/GP buffers/MJPEG video/AV sync, factory_shot, the
software renderer) is covered elsewhere. This file covers the P14
gaps: a strip timeline with channels, in/out points, speed,
crossfades and an exact cut list rendered to MJPEG AVI / PNG
frames, and classical motion tracking (colour NCC template
matching + Lucas-Kanade refinement) with a Levenberg-Marquardt
PnP camera solve.

Expected values are arithmetic or ground truth, not recorded from
a previous run:

- Cut-list frames, gaps, overlaps and durations are integer
  arithmetic over the placed strips.
- A crossfade pixel is alpha-over by the documented ramp:
  fade_in N gives alpha (f-start+1)/N on the first N frames.
- Tracker drift and camera-solve error are measured by
  track_validate against a known camera path and the renderer's
  own projection. Bounds below are method bounds: colour KLT on
  clean textured synthetic footage must land well under a pixel
  on average, and the solver fed exact projections must recover
  the pose to numerical precision. The tracked points are
  interior surface points on textured faces, spread in depth and
  visible for the whole swing — the points a matchmove artist
  would pick. Geometric corners and occluded points are measured
  failure modes of template tracking (the patch content itself
  changes), documented in TODO.md, not hidden by this scene.
"""

import struct
import zlib
from pathlib import Path

import pytest

from mem20kilnz.errors import OpFailed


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
                left = line[i - 4] if i >= 4 else 0
                line[i] = (line[i] + (left + prev[i]) // 2) & 255
        elif f == 4:
            for i in range(stride):
                a = line[i - 4] if i >= 4 else 0
                b = prev[i]
                c = prev[i - 4] if i >= 4 else 0
                pp = a + b - c
                pa, pb, pc = abs(pp - a), abs(pp - b), abs(pp - c)
                pred = a if (pa <= pb and pa <= pc) else (b if pb <= pc else c)
                line[i] = (line[i] + pred) & 255
        px += line
        prev = line
    return w, h, px


def _pixel(px, w, x, y):
    i = (y * w + x) * 4
    return px[i], px[i + 1], px[i + 2]


def _tracking_scene(kiln):
    """Three textured blocks spread in depth, no occlusion on the
    camera swing. Each block carries its own noise texture (the
    preview renderer samples base-colour textures since P14), so
    interior face points are real trackable features."""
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


# Interior points on the textured front faces, world space.
POINTS3D = [
    {"name": "red_c", "point": [-2.0, 0.6, 0.1]},
    {"name": "red_u", "point": [-2.2, 0.85, 0.1]},
    {"name": "blue_c", "point": [0.0, 0.9, -0.9]},
    {"name": "blue_u", "point": [0.2, 1.25, -0.9]},
    {"name": "green_c", "point": [2.0, 0.5, 1.0]},
    {"name": "green_u", "point": [1.85, 0.7, 1.0]},
]


def test_p14_op_surface_is_502(kiln):
    assert kiln.ping()["ops"] == 1558
    names = kiln.op_names()
    for name in ("seq_config", "seq_add", "seq_remove", "seq_report",
                 "seq_render", "track_points", "track_camera",
                 "track_validate"):
        assert name in names, name


# -- sequencer: cut list arithmetic ------------------------------------


def test_cut_list_is_exact_arithmetic(kiln):
    kiln.op({"op": "new"})
    kiln.op({"op": "seq_config", "fps": 24, "width": 160, "height": 90})
    kiln.op({"op": "seq_add", "name": "A", "kind": "color",
             "color": [1, 0, 0], "start": 1, "duration": 10})
    kiln.op({"op": "seq_add", "name": "B", "kind": "color",
             "color": [0, 0, 1], "start": 16, "duration": 10})
    r = kiln.op({"op": "seq_report"})["data"]
    assert r["timeline_frames"] == 25
    assert r["duration_s"] == pytest.approx(25 / 24)
    assert r["gap_frames"] == 5  # frames 11..15
    runs = [(x["strip"], x["start"], x["end"]) for x in r["cut_list"]]
    assert runs == [("A", 1, 10), (None, 11, 15), ("B", 16, 25)]
    assert r["same_channel_overlaps"] == []


def test_same_channel_overlap_is_named(kiln):
    kiln.op({"op": "new"})
    kiln.op({"op": "seq_add", "name": "A", "kind": "color",
             "start": 1, "duration": 10})
    kiln.op({"op": "seq_add", "name": "B", "kind": "color",
             "start": 8, "duration": 10})
    r = kiln.op({"op": "seq_report"})["data"]
    assert r["same_channel_overlaps"] == [
        {"a": "A", "b": "B", "channel": 0, "start": 8, "end": 10}]
    # Later strip on the channel is the top strip in the overlap.
    runs = [(x["strip"], x["start"], x["end"]) for x in r["cut_list"]]
    assert runs == [("A", 1, 7), ("B", 8, 17)]


def test_scene_strip_speed_maps_source_frames(kiln):
    kiln.op({"op": "new"})
    kiln.op({"op": "seq_add", "name": "Fast", "kind": "scene",
             "start": 5, "duration": 10, "source_in": 20, "speed": 2.0})
    kiln.op({"op": "seq_add", "name": "Slow", "kind": "scene",
             "start": 20, "duration": 10, "source_in": 1, "speed": 0.5})
    r = kiln.op({"op": "seq_report"})["data"]
    strips = {s["name"]: s for s in r["strips"]}
    # 20 + 9*2 = 38; 1 + round(9*0.5) = 1 + 5 (llround halves away
    # from zero: round(4.5) = 5).
    assert strips["Fast"]["scene_in"] == 20
    assert strips["Fast"]["scene_out"] == 38
    assert strips["Slow"]["scene_out"] == 6


def test_crossfade_pixel_math(kiln, tmp_path):
    kiln.op({"op": "new"})
    kiln.op({"op": "seq_config", "fps": 24, "width": 64, "height": 36})
    kiln.op({"op": "seq_add", "name": "Red", "kind": "color",
             "color": [1, 0, 0], "start": 1, "duration": 15})
    kiln.op({"op": "seq_add", "name": "Blue", "kind": "color",
             "color": [0, 0, 1], "start": 6, "duration": 10,
             "channel": 1, "fade_in": 5})
    out = tmp_path / "frames"
    out.mkdir()
    r = kiln.op({"op": "seq_render", "frames_dir": str(out)})["data"]
    assert r["frames"] == 15
    assert r["top_strip_frames"] == {"Red": 5, "Blue": 10}
    # Frame 5: pure red. Frame 6: alpha (6-6+1)/5 = 0.2 blue over
    # red -> (round(255*0.8), 0, round(255*0.2)) = (204, 0, 51).
    # Frame 10: alpha 1, pure blue.
    for frame, expected in ((5, (255, 0, 0)), (6, (204, 0, 51)),
                            (8, (102, 0, 153)), (10, (0, 0, 255))):
        w, h, px = _decode_png(out / ("frame_%04d.png" % frame))
        assert (w, h) == (64, 36)
        assert _pixel(px, w, 32, 18) == expected, frame


def test_seq_render_avi_exact_and_deterministic(kiln, tmp_path):
    _tracking_scene(kiln)
    kiln.op({"op": "create", "primitive": "camera", "name": "CamA",
             "translation": [4, 2, 6], "rotation": [-8, -32, 0]})
    kiln.op({"op": "seq_config", "fps": 12, "width": 160, "height": 90})
    kiln.op({"op": "seq_add", "name": "Shot", "kind": "scene",
             "start": 1, "duration": 12, "camera": "CamA"})
    kiln.op({"op": "seq_add", "name": "Card", "kind": "color",
             "color": [0.1, 0.1, 0.1], "start": 13, "duration": 6})
    avi = tmp_path / "cut.avi"
    r1 = kiln.op({"op": "seq_render", "path": str(avi)})["data"]
    assert r1["frames"] == 18
    assert r1["duration_s"] == pytest.approx(18 / 12)
    assert avi.read_bytes()[:4] == b"RIFF"
    assert r1["bytes"] == avi.stat().st_size
    avi2 = tmp_path / "cut2.avi"
    r2 = kiln.op({"op": "seq_render", "path": str(avi2)})["data"]
    assert r2["fnv1a"] == r1["fnv1a"]
    # A sub-range renders exactly the requested frames.
    r3 = kiln.op({"op": "seq_render", "path": str(tmp_path / "sub.avi"),
                  "start_frame": 10, "end_frame": 14})["data"]
    assert r3["frames"] == 5
    assert r3["top_strip_frames"] == {"Shot": 3, "Card": 2}


def test_seq_state_round_trips_and_undoes(kiln, tmp_path):
    kiln.op({"op": "new"})
    kiln.op({"op": "seq_add", "name": "A", "kind": "color",
             "start": 3, "duration": 7})
    path = str(tmp_path / "scene.json")
    kiln.save(path)
    kiln.op({"op": "new"})
    assert kiln.op({"op": "seq_report"})["data"]["timeline_frames"] == 0
    kiln.open(path)
    r = kiln.op({"op": "seq_report"})["data"]
    assert r["timeline_frames"] == 9
    assert [s["name"] for s in r["strips"]] == ["A"]
    kiln.op({"op": "seq_remove", "name": "A"})
    assert kiln.op({"op": "seq_report"})["data"]["timeline_frames"] == 0
    kiln.op({"op": "undo"})
    assert kiln.op({"op": "seq_report"})["data"]["timeline_frames"] == 9


def test_seq_refusals_name_the_reason(kiln, tmp_path):
    kiln.op({"op": "new"})
    with pytest.raises(OpFailed, match="timeline is empty"):
        kiln.op({"op": "seq_render", "path": str(tmp_path / "x.avi")})
    kiln.op({"op": "seq_add", "name": "A", "kind": "color", "duration": 4})
    with pytest.raises(OpFailed, match="already exists"):
        kiln.op({"op": "seq_add", "name": "A", "kind": "color"})
    with pytest.raises(OpFailed, match="no camera node named"):
        kiln.op({"op": "seq_add", "name": "B", "kind": "scene",
                 "camera": "Nope"})
    with pytest.raises(OpFailed, match="no strip named"):
        kiln.op({"op": "seq_remove", "name": "Nope"})
    # v4.5 slice 5: kind "audio" is a real strip now (WAV path
    # required, covered in test_v45_render_physics_seq_track.py);
    # the refusal pin uses a kind that is still invalid.
    with pytest.raises(OpFailed, match="kind must be"):
        kiln.op({"op": "seq_add", "name": "C", "kind": "subtitle"})
    with pytest.raises(OpFailed, match="frame range"):
        kiln.op({"op": "seq_render", "path": str(tmp_path / "x.avi"),
                 "start_frame": 3, "end_frame": 99})


# -- motion tracking ----------------------------------------------------


def test_track_validate_measures_drift_and_solve(kiln):
    _tracking_scene(kiln)
    r = kiln.op({"op": "track_validate", "points3d": POINTS3D,
                 "eye_start": [4, 2, 6.5], "eye_end": [-4, 2, 6.5],
                 "target": [0, 0.5, 0], "frames": 24,
                 "width": 320, "height": 180})["data"]
    assert r["lost_frames"] == 0
    # Colour KLT on clean textured synthetic footage: well under
    # a pixel on average (measured 0.27 mean / 0.97 max).
    assert r["mean_drift_px"] < 0.5
    assert r["max_drift_px"] < 1.5
    # Solver fed exact projections recovers the pose to numerical
    # precision (init perturbed by 0.3m and 3 degrees).
    truth = r["camera_from_truth"]
    assert truth["frames_solved"] == 24
    assert truth["mean_eye_error"] < 0.01
    assert truth["mean_forward_error_deg"] < 0.1
    assert truth["mean_rms_px"] < 0.01
    # Solver fed tracked points: error is tracker noise projected
    # into pose space, still small at this range.
    tracked = r["camera_from_tracked"]
    assert tracked["frames_solved"] == 24
    assert tracked["mean_eye_error"] < 0.15
    assert tracked["mean_forward_error_deg"] < 1.0
    assert tracked["mean_rms_px"] < 0.5


def test_track_points_then_camera_bake(kiln):
    _tracking_scene(kiln)
    # Animated camera: clip drives CamA across the shot; the tracker
    # renders scene frames through it, then the solver recovers the
    # path from tracked surface points alone. Rotation is the
    # look-at-target pitch/yaw for the eye positions.
    kiln.op({"op": "create", "primitive": "camera", "name": "CamA",
             "translation": [4, 2, 6.5], "rotation": [-11.1, -31.6, 0]})
    kiln.op({"op": "clip_create", "name": "move"})
    kiln.op({"op": "key", "target": "CamA", "frame": 1,
             "translation": [4, 2, 6.5], "rotation": [-11.1, -31.6, 0]})
    kiln.op({"op": "key", "target": "CamA", "frame": 24,
             "translation": [-4, 2, 6.5], "rotation": [-11.1, 31.6, 0]})
    # Seeds from the validate harness's own projection would need a
    # second engine call; instead seed from a 1-frame validate run
    # is overkill — track_validate already proved drift. Here the
    # workflow under test is store -> solve -> bake, seeded by
    # projecting in Python with the documented renderer math.
    import math

    def project(eye, pitch, yaw, p, w=320, h=180, fov=50.0):
        pr, yr = math.radians(pitch), math.radians(yaw)
        fwd = (math.sin(yr) * math.cos(pr), math.sin(pr),
               -math.cos(yr) * math.cos(pr))
        # look_at basis
        def norm(v):
            ln = math.sqrt(sum(c * c for c in v))
            return tuple(c / ln for c in v)

        def cross(a, b):
            return (a[1] * b[2] - a[2] * b[1], a[2] * b[0] - a[0] * b[2],
                    a[0] * b[1] - a[1] * b[0])

        def dot(a, b):
            return sum(x * y for x, y in zip(a, b))

        r = norm(cross(fwd, (0, 1, 0)))
        u = cross(r, fwd)
        d = tuple(p[i] - eye[i] for i in range(3))
        vx, vy, vz = dot(r, d), dot(u, d), -dot(fwd, d)
        f = 1.0 / math.tan(math.radians(fov) / 2)
        ndc_x = (f / (w / h)) * vx / -vz
        ndc_y = f * vy / -vz
        return (ndc_x * 0.5 + 0.5) * w, (1 - (ndc_y * 0.5 + 0.5)) * h

    seeds = []
    for pt in POINTS3D:
        x, y = project((4, 2, 6.5), -11.1, -31.6, pt["point"])
        seeds.append({"name": pt["name"], "x": x, "y": y})
    r = kiln.op({"op": "track_points", "seeds": seeds, "camera": "CamA",
                 "frame_start": 1, "frame_end": 24, "width": 320,
                 "height": 180, "store": "shot1"})["data"]
    assert r["stored"] == "shot1"
    assert all(t["lost_frames"] == 0 for t in r["tracks"])
    assert all(t["mean_score"] > 0.85 for t in r["tracks"])

    solved = kiln.op({
        "op": "track_camera", "track": "shot1",
        "points3d": {pt["name"]: pt["point"] for pt in POINTS3D},
        "init_eye": [4.3, 1.8, 6.75], "init_target": [0, 0.5, 0],
        "width": 320, "height": 180,
        "bake_clip": "solved", "bake_camera": "TrackedCam"})["data"]
    assert solved["frames_solved"] == 24
    assert solved["mean_rms_px"] < 0.5
    assert solved["baked_clip"] == "solved"
    nodes = {n["name"]: n for n in kiln.call("describe", {})["nodes"]}
    assert "TrackedCam" in nodes
    # First solved eye is near the true start of the path.
    first = solved["poses"][0]["eye"]
    assert first == pytest.approx([4, 2, 6.5], abs=0.15)
    last = solved["poses"][-1]["eye"]
    assert last == pytest.approx([-4, 2, 6.5], abs=0.15)


def test_track_points_from_png_files(kiln, tmp_path):
    _tracking_scene(kiln)
    kiln.op({"op": "create", "primitive": "camera", "name": "CamA",
             "translation": [4, 2, 6.5], "rotation": [-11.1, -31.6, 0]})
    kiln.op({"op": "clip_create", "name": "move"})
    kiln.op({"op": "key", "target": "CamA", "frame": 1,
             "translation": [4, 2, 6.5], "rotation": [-11.1, -31.6, 0]})
    kiln.op({"op": "key", "target": "CamA", "frame": 12,
             "translation": [0, 2, 7], "rotation": [-11.1, 0, 0]})
    kiln.op({"op": "seq_config", "fps": 24, "width": 320, "height": 180})
    kiln.op({"op": "seq_add", "name": "Shot", "kind": "scene",
             "start": 1, "duration": 12, "camera": "CamA"})
    frames = tmp_path / "frames"
    frames.mkdir()
    kiln.op({"op": "seq_render", "frames_dir": str(frames)})
    files = [str(frames / ("frame_%04d.png" % i)) for i in range(1, 13)]
    # Seed on the red block's front-face centre via validate-grade
    # projection done by the engine itself: a 2-frame validate run
    # reports drift, not positions, so project in Python (same
    # helper shape as the bake test, inlined short).
    import math
    eye, pitch, yaw = (4, 2, 6.5), -11.1, -31.6
    pr, yr = math.radians(pitch), math.radians(yaw)
    fwd = (math.sin(yr) * math.cos(pr), math.sin(pr),
           -math.cos(yr) * math.cos(pr))

    def norm(v):
        ln = math.sqrt(sum(c * c for c in v))
        return tuple(c / ln for c in v)

    def cross(a, b):
        return (a[1] * b[2] - a[2] * b[1], a[2] * b[0] - a[0] * b[2],
                a[0] * b[1] - a[1] * b[0])

    r = norm(cross(fwd, (0, 1, 0)))
    u = cross(r, fwd)
    p = (-2.0, 0.6, 0.1)
    d = tuple(p[i] - eye[i] for i in range(3))
    vx = sum(a * b for a, b in zip(r, d))
    vy = sum(a * b for a, b in zip(u, d))
    vz = -sum(a * b for a, b in zip(fwd, d))
    f = 1.0 / math.tan(math.radians(50) / 2)
    sx = ((f / (320 / 180)) * vx / -vz * 0.5 + 0.5) * 320
    sy = (1 - (f * vy / -vz * 0.5 + 0.5)) * 180
    out = kiln.op({"op": "track_points", "source": "files", "files": files,
                   "seeds": [{"name": "red_c", "x": sx, "y": sy}]})["data"]
    track = out["tracks"][0]
    assert track["lost_frames"] == 0
    assert track["mean_score"] > 0.85
    # The point moves across the frame as the camera swings.
    dx = track["points"][-1]["x"] - track["points"][0]["x"]
    dy = track["points"][-1]["y"] - track["points"][0]["y"]
    assert (dx * dx + dy * dy) ** 0.5 > 5


def test_track_refusals_name_the_reason(kiln):
    # Seed at the centre of a large untextured cube face: the
    # template patch is one flat colour, refused by name. (The
    # sky is a gradient and the ground has grid lines, so neither
    # is featureless; this patch is verified flat by construction.)
    kiln.op({"op": "new"})
    kiln.op({"op": "create", "primitive": "cube", "name": "Block",
             "size": [2, 2, 2], "translation": [0, 1, 0],
             "albedo": [0.8, 0.2, 0.2]})
    kiln.op({"op": "create", "primitive": "camera", "name": "CamA",
             "translation": [0, 1, 6], "rotation": [0, 0, 0]})
    with pytest.raises(OpFailed, match="featureless"):
        kiln.op({"op": "track_points", "camera": "CamA",
                 "seeds": [{"name": "face", "x": 160, "y": 90}],
                 "frame_start": 1, "frame_end": 4,
                 "width": 320, "height": 180, "template_radius": 4})
    _tracking_scene(kiln)
    with pytest.raises(OpFailed, match="init_eye"):
        kiln.op({"op": "track_camera", "track": "nope",
                 "points3d": {"a": [0, 0, 0]}})
    with pytest.raises(OpFailed, match="no stored track"):
        kiln.op({"op": "track_camera", "track": "nope",
                 "points3d": {"a": [0, 0, 0]}, "init_eye": [0, 0, 5]})
    with pytest.raises(OpFailed, match="does not project inside"):
        kiln.op({"op": "track_validate",
                 "points3d": [{"name": "behind", "point": [0, 0, 50]}],
                 "frames": 4})


def test_p14_dsl_verbs(kiln, tmp_path):
    kiln.op({"op": "new"})
    for line in ("seq_config 24 160 90",
                 "seq_add Card color 1 12 0",
                 "seq_report",
                 "seq_render %s" % (tmp_path / "dsl.avi"),
                 "seq_remove Card"):
        result = kiln.command(line)
        assert result, line
    _tracking_scene(kiln)
    kiln.op({"op": "create", "primitive": "camera", "name": "CamA",
             "translation": [4, 2, 6], "rotation": [-8, -32, 0]})
    # track verb with a seed on the red cube (centre-ish pixel is
    # found from the validate projection in the bake test; here any
    # textured seed proves the verb dispatches).
    result = kiln.command("track_points red_c 114 96 6 shot1")
    assert result
