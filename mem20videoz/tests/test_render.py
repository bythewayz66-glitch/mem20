"""Tests for the procedural renderer: real frames, real mp4, deterministic."""

import hashlib

import pytest

from mem20videoz.domain import PlanError, validate_plan
from mem20videoz.render import render_frames, render_plan, status
from mem20videoz.verify import probe_clip


def _tiny_plan():
    return validate_plan({
        "title": "tiny",
        "width": 160,
        "height": 90,
        "fps": 8,
        "scenes": [{
            "name": "s",
            "duration_s": 1,
            "background": "#0C0C0C",
            "elements": [
                {"type": "gradient", "top": "#0C0C0C", "bottom": "#2A1E12"},
                {"type": "ellipse", "x": 60, "y": 20, "w": 40, "h": 40,
                 "fill": "#DED6C4", "motion": {"x": [60, 80]}},
                {"type": "text", "text": "HI", "x": 80, "y": 70, "size": 20,
                 "fill": "#CCFF00", "fade": [0.0, 0.5]},
                {"type": "dots", "count": 10, "fill": "#CCFF00",
                 "area": [0, 0, 160, 90], "drift": [4, -6], "seed": 3},
            ],
        }],
    })


def _frame_digest(plan):
    h = hashlib.md5()
    for _, frame in render_frames(plan):
        h.update(frame.tobytes())
    return h.hexdigest()


def test_render_produces_real_clip(tmp_path):
    plan = _tiny_plan()
    out = str(tmp_path / "tiny.mp4")
    record = render_plan(plan, out)
    assert record["frames"] == 8
    assert record["duration_s"] == 1
    assert record["bytes"] > 1000
    assert record["render_seconds"] > 0
    probe = probe_clip(out)
    assert probe["width"] == 160 and probe["height"] == 90
    assert abs(probe["duration_s"] - 1.0) <= 0.15
    assert probe["codec"] == "h264"


def test_render_is_deterministic():
    plan = _tiny_plan()
    assert _frame_digest(plan) == _frame_digest(plan)


def test_render_rejects_bad_plan():
    with pytest.raises(PlanError):
        render_plan({"title": "x"}, "/tmp/never.mp4")


def test_status_reports_tools():
    st = status()
    assert st["ffmpeg"] and st["ffprobe"]
    assert st["pillow"] and st["numpy"]
    assert st["font"]
    assert st["ok"] is True
