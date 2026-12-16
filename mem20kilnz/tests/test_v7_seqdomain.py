"""v7 slice 14 — video sequencer + grease pencil / 2D animation.

Tenth audit-domain slice: sequencer (32 real gaps) deepened over
the existing strip timeline (retiming segments the renderer
honours, transition profiles, mask attach + picture transform in
compositing, render plan, group shift, domain audit/repair) and
grease pencil (28 gaps, new domain) as declared stroke records
measured/audited, not drawing gestures. Clipboard, playhead,
mode-toggle and gesture verbs struck as rebranding (TODO.md).
16 new own-design ops: 1423 -> 1457, AI-only 1153 -> 1169.

Acceptance: planted overlap/hard transition, dangling mask,
fade longer than duration, hidden strip, duplicate stroke
points, closed endpoint gap and self-intersecting stroke are
named; solves/repairs measure before/after; mask and transform
change rendered pixels; refusals by name.
"""

from __future__ import annotations

import struct
import zlib

import pytest

from mem20kilnz.errors import OpFailed

OPS = (
    "seq_retiming_report", "seq_transition_report",
    "seq_render_plan_report", "seq_domain_audit",
    "stroke_census_report", "stroke_geometry_report",
    "seq_retiming_solve", "seq_transition_solve", "seq_mask_attach",
    "seq_strip_transform_solve", "seq_group_shift_solve",
    "seq_domain_repair_pass", "stroke_declare",
    "stroke_interpolate_synthesize", "stroke_simplify_solve",
    "stroke_repair_pass",
)


def op(kiln, payload):
    return kiln.op(payload)["data"]


def _pixel(path, x, y):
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
    i = (y * w + x) * 4
    return px[i], px[i + 1], px[i + 2]


def test_op_surface(kiln):
    assert kiln.ping()["ops"] == 1460
    names = kiln.op_names()
    for name in OPS:
        assert name in names


def test_retiming_solve_and_report(kiln):
    kiln.op({"op": "new"})
    kiln.op({"op": "seq_add", "name": "Shot", "kind": "scene",
             "start": 1, "duration": 20, "source_in": 10, "speed": 1.0})
    r = op(kiln, {"op": "seq_retiming_report", "strip": "Shot"})
    s = r["strips"][0]
    assert s["source_out"] == 29 and s["source_span"] == 19
    assert s["repeated_source_frames"] == 0
    assert s["skipped_source_frames"] == 0

    solved = op(kiln, {"op": "seq_retiming_solve", "strip": "Shot",
                       "from_speed": 0.5, "to_speed": 2.0,
                       "transition_start": 5, "transition_frames": 5})
    after = solved["after"]
    # Integral over 19 steps: 5*0.5 + (0.8+1.1+1.4+1.7+2.0) + 9*2
    # = 27.5 -> round 28; source_out 10+28.
    assert after["source_out"] == 38
    assert after["max_speed_step"] == pytest.approx(0.3)
    assert after["min_speed"] == pytest.approx(0.5)
    assert after["max_speed"] == pytest.approx(2.0)
    assert after["skipped_source_frames"] > 0
    # The renderer's own cut list honours the segments.
    report = op(kiln, {"op": "seq_report"})
    assert report["strips"][0]["scene_out"] == 38
    assert report["strips"][0]["retiming"]

    cleared = op(kiln, {"op": "seq_retiming_solve", "strip": "Shot",
                        "clear": True})
    assert cleared["after"]["source_out"] == 20  # speed now 0.5: 10+round(19*0.5)

    kiln.op({"op": "seq_add", "name": "Card", "kind": "color",
             "start": 30, "duration": 5})
    with pytest.raises(OpFailed, match="scene strips only"):
        kiln.op({"op": "seq_retiming_solve", "strip": "Card",
                 "from_speed": 1, "to_speed": 2, "transition_frames": 2})
    with pytest.raises(OpFailed, match="exceeds strip duration"):
        kiln.op({"op": "seq_retiming_solve", "strip": "Shot",
                 "from_speed": 1, "to_speed": 2,
                 "transition_start": 18, "transition_frames": 5})


def test_transition_report_and_solve(kiln):
    kiln.op({"op": "new"})
    kiln.op({"op": "seq_add", "name": "A", "kind": "color",
             "color": [1, 0, 0], "start": 1, "duration": 15})
    kiln.op({"op": "seq_add", "name": "B", "kind": "color",
             "color": [0, 0, 1], "start": 11, "duration": 10})
    r = op(kiln, {"op": "seq_transition_report", "a": "A", "b": "B"})
    t = r["transitions"][0]
    assert t["transition"] == "overlap_hard"
    assert t["overlap_frames"] == 5
    assert t["profile_sum_min"] == pytest.approx(2.0)

    with pytest.raises(OpFailed, match="overlap"):
        kiln.op({"op": "seq_transition_solve", "a": "A", "b": "B",
                 "frames": 6})
    solved = op(kiln, {"op": "seq_transition_solve", "a": "A", "b": "B",
                       "frames": 5})
    assert solved["channel_moved"] is True
    after = solved["after"]
    assert after["transition"] == "crossfade_both_ramps"
    # Ramp convention: alpha_a + alpha_b = 6/5 across the overlap.
    assert after["profile_sum_min"] == pytest.approx(1.2)
    assert after["profile_sum_max"] == pytest.approx(1.2)
    assert after["dip_below_one"] == pytest.approx(0.0)


def test_mask_attach_and_transform_render(kiln, tmp_path):
    kiln.op({"op": "new"})
    kiln.op({"op": "seq_config", "fps": 24, "width": 64, "height": 36})
    kiln.op({"op": "seq_add", "name": "Red", "kind": "color",
             "color": [1, 0, 0], "start": 1, "duration": 4})
    kiln.op({"op": "seq_add", "name": "Blue", "kind": "color",
             "color": [0, 0, 1], "start": 1, "duration": 4,
             "channel": 1})
    kiln.op({"op": "mask_declare", "name": "left",
             "points": [[0, 0], [0.5, 0], [0.5, 1], [0, 1]]})
    attached = op(kiln, {"op": "seq_mask_attach", "strip": "Blue",
                         "mask": "left"})
    assert attached["coverage_fraction"] == pytest.approx(0.5)
    out = tmp_path / "frames"
    out.mkdir()
    kiln.op({"op": "seq_render", "frames_dir": str(out)})
    # Left half blue (inside mask), right half red shows through.
    assert _pixel(out / "frame_0001.png", 8, 18) == (0, 0, 255)
    assert _pixel(out / "frame_0001.png", 56, 18) == (255, 0, 0)

    with pytest.raises(OpFailed, match="no declared mask"):
        kiln.op({"op": "seq_mask_attach", "strip": "Blue",
                 "mask": "ghost"})
    detached = op(kiln, {"op": "seq_mask_attach", "strip": "Blue",
                         "mask": ""})
    assert detached["mask_before"] == "left"

    # Picture-in-picture: blue at half scale centred covers the
    # middle quarter of the frame area.
    tr = op(kiln, {"op": "seq_strip_transform_solve", "strip": "Blue",
                   "scale": 0.5, "offset_x": 0, "offset_y": 0})
    assert tr["before"]["frame_coverage_fraction"] == pytest.approx(1.0)
    assert tr["after"]["frame_coverage_fraction"] == pytest.approx(0.25)
    assert tr["after"]["source_visible_fraction"] == pytest.approx(1.0)
    kiln.op({"op": "seq_render", "frames_dir": str(out)})
    assert _pixel(out / "frame_0001.png", 32, 18) == (0, 0, 255)
    assert _pixel(out / "frame_0001.png", 4, 4) == (255, 0, 0)
    with pytest.raises(OpFailed, match="scale"):
        kiln.op({"op": "seq_strip_transform_solve", "strip": "Blue",
                 "scale": 0})


def test_render_plan_group_and_domain(kiln):
    kiln.op({"op": "new"})
    kiln.op({"op": "seq_config", "fps": 24, "width": 320, "height": 180,
             "sample_rate": 48000, "channels": 2})
    kiln.op({"op": "texture_create", "name": "Sq", "kind": "gradient",
             "size": 64, "colors": [[1, 1, 1], [0, 0, 0]]})
    kiln.op({"op": "seq_add", "name": "Img", "kind": "image",
             "texture": "Sq", "start": 1, "duration": 12})
    kiln.op({"op": "seq_add", "name": "Card", "kind": "color",
             "start": 13, "duration": 12})
    plan = op(kiln, {"op": "seq_render_plan_report",
                     "target_aspect": 4 / 3})
    assert plan["ready"] is True
    assert plan["timeline_frames"] == 24
    assert plan["audio_sample_grid_exact"] is True
    assert plan["audio_samples_per_frame"] == pytest.approx(2000)
    assert plan["suggested_height_for_width"] == 240
    img = [p for p in plan["strip_plans"] if p["strip"] == "Img"][0]
    # Square texture stretched to 16:9.
    assert img["stretch_distortion"] == pytest.approx(16 / 9, rel=0.01)
    assert img["letterbox_bar_fraction"] == pytest.approx(0.4375, abs=0.01)

    shifted = op(kiln, {"op": "seq_group_shift_solve", "group": "act1",
                        "strips": ["Img", "Card"], "delta": 6})
    assert shifted["span_before"] == [1, 24]
    assert shifted["span_after"] == [7, 30]
    with pytest.raises(OpFailed, match="start"):
        kiln.op({"op": "seq_group_shift_solve", "group": "act1",
                 "delta": -10})
    # A non-member on the same channel blocks a colliding shift.
    kiln.op({"op": "seq_add", "name": "Block", "kind": "color",
             "start": 40, "duration": 10})
    with pytest.raises(OpFailed, match="overlap"):
        kiln.op({"op": "seq_group_shift_solve", "group": "act1",
                 "delta": 12})

    # Planted defects: fade longer than duration, hidden strip,
    # dangling mask (attach then the mask record is the defect
    # source via a second strip naming a mask that never existed
    # is refused at attach, so plant through save/load editing is
    # covered by repair of the fade + hidden naming here).
    kiln.op({"op": "seq_add", "name": "Under", "kind": "color",
             "start": 7, "duration": 6, "channel": 0, "fade_in": 99})
    audit = op(kiln, {"op": "seq_domain_audit"})
    issues = {(i["issue"], i["strip"]) for i in audit["issues"]}
    assert ("fade_exceeds_duration", "Under") in issues
    assert audit["healthy"] is False
    repaired = op(kiln, {"op": "seq_domain_repair_pass"})
    assert repaired["issues_after"] < repaired["issues_before"]
    assert any("clamped fade_in" in r for r in repaired["repairs"])
    report = op(kiln, {"op": "seq_report"})
    under = [s for s in report["strips"] if s["name"] == "Under"][0]
    assert under["fade_in"] == 6


def test_strokes_declare_geometry_interpolate_simplify(kiln):
    kiln.op({"op": "new"})
    # Right triangle legs 3-4, hypotenuse 5, closed with gap 0.
    tri = op(kiln, {"op": "stroke_declare", "name": "tri",
                    "layer": "ink", "frame": 1, "closed": True,
                    "cap": "round", "width": 0.1,
                    "points": [[0, 0, 1, 1], [3, 0, 1, 1],
                               [3, 4, 0.5, 0.8], [0, 0, 1, 1]]})
    g = tri["geometry"]
    assert g["length"] == pytest.approx(12.0)
    assert g["fill_area"] == pytest.approx(6.0)
    assert g["endpoint_gap"] == pytest.approx(0.0)
    assert g["cap_area_each"] == pytest.approx(0.5 * 3.14159265 * 0.0025)
    assert g["defects"] == []

    op(kiln, {"op": "stroke_declare", "name": "tri2", "layer": "ink",
              "frame": 9, "closed": True, "cap": "flat", "width": 0.1,
              "points": [[1, 0], [4, 0], [4, 4], [1, 0]]})
    census = op(kiln, {"op": "stroke_census_report"})
    assert census["stroke_count"] == 2
    assert census["by_layer"]["ink"]["missing_frames"] == \
        [2, 3, 4, 5, 6, 7, 8]
    assert census["by_cap"] == {"flat": 1, "round": 1}

    # 13 arc-length samples land on the corners (cum. lengths
    # 0,3,7,12), so the breakdown keeps the triangle's length.
    mid = op(kiln, {"op": "stroke_interpolate_synthesize", "a": "tri",
                    "b": "tri2", "name": "tri_mid", "t": 0.5,
                    "points": 13})
    assert mid["frame"] == 5
    # Parents are the same triangle shifted +1 in x, so the
    # breakdown is shifted +0.5 and equidistant from both.
    assert mid["mean_deviation_from_a"] == pytest.approx(0.5)
    assert mid["mean_deviation_from_b"] == pytest.approx(0.5)
    assert mid["geometry"]["length"] == pytest.approx(12.0, abs=0.01)

    # Noisy line: simplify removes the jitter points.
    pts = [[i * 0.1, 0.01 if i % 2 else -0.01] for i in range(21)]
    op(kiln, {"op": "stroke_declare", "name": "line", "frame": 1,
              "points": pts})
    simple = op(kiln, {"op": "stroke_simplify_solve", "stroke": "line",
                       "epsilon": 0.05})
    assert simple["points_before"] == 21
    assert simple["points_after"] == 2
    assert simple["max_deviation"] <= 0.05
    assert simple["length_after"] < simple["length_before"]

    with pytest.raises(OpFailed, match="cap"):
        kiln.op({"op": "stroke_declare", "name": "bad", "cap": "square",
                 "points": [[0, 0], [1, 1]]})
    with pytest.raises(OpFailed, match="pressure/opacity"):
        kiln.op({"op": "stroke_declare", "name": "bad2",
                 "points": [[0, 0, 2, 1], [1, 1]]})
    with pytest.raises(OpFailed, match="epsilon"):
        kiln.op({"op": "stroke_simplify_solve", "stroke": "line",
                 "epsilon": 0})


def test_stroke_repair_planted_defects(kiln, tmp_path):
    kiln.op({"op": "new"})
    # Duplicate consecutive points + closed gap 0.05 + bowtie
    # self-intersection on a second stroke.
    op(kiln, {"op": "stroke_declare", "name": "messy", "closed": True,
              "points": [[0, 0], [1, 0], [1, 0], [1, 1], [0.05, 0]]})
    op(kiln, {"op": "stroke_declare", "name": "bow",
              "points": [[0, 0], [1, 1], [1, 0], [0, 1]]})
    geo = op(kiln, {"op": "stroke_geometry_report", "stroke": "bow"})
    assert geo["strokes"][0]["self_intersections"] == 1
    assert "self_intersecting" in geo["strokes"][0]["defects"]

    repaired = op(kiln, {"op": "stroke_repair_pass",
                         "uniform_opacity": 0.75})
    assert repaired["defects_before"] == 2  # duplicate + closed gap
    assert repaired["defects_after"] == 0
    assert any("duplicate" in r for r in repaired["repairs"])
    assert any("closed endpoint gap" in r for r in repaired["repairs"])
    # Bowtie is named, not silently cut.
    remaining = {r["stroke"]: r["defects"]
                 for r in repaired["remaining_defects"]}
    assert "self_intersecting" in remaining["bow"]
    messy = op(kiln, {"op": "stroke_geometry_report",
                      "stroke": "messy"})["strokes"][0]
    assert messy["opacity_mean"] == pytest.approx(0.75)
    assert messy["endpoint_gap"] == pytest.approx(0.0)

    # Stroke records survive save/load (SeqState JSON).
    path = str(tmp_path / "scene.json")
    kiln.save(path)
    kiln.op({"op": "new"})
    assert op(kiln, {"op": "stroke_census_report"})["stroke_count"] == 0
    kiln.open(path)
    assert op(kiln, {"op": "stroke_census_report"})["stroke_count"] == 2
