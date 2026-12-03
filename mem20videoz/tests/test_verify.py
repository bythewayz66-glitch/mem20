"""Tests for the Timeline Render Verifier and contact sheet."""

import pytest

from mem20videoz.render import render_plan
from mem20videoz.verify import VerifyError, contact_sheet, probe_clip, verify_plan
from mem20videoz.tests.test_render import _tiny_plan


def _rendered(tmp_path):
    plan = _tiny_plan()
    out = str(tmp_path / "tiny.mp4")
    render_plan(plan, out)
    return plan, out


def test_verify_matching_clip(tmp_path):
    plan, out = _rendered(tmp_path)
    report = verify_plan(plan, out)
    assert report["ok"] is True
    assert report["errors"] == []
    assert report["checks"]["duration"]["ok"] is True


def test_verify_wrong_duration_fails(tmp_path):
    plan, out = _rendered(tmp_path)
    wrong = dict(plan)
    wrong["scenes"] = [dict(plan["scenes"][0], duration_s=2)]
    report = verify_plan(wrong, out)
    assert report["ok"] is False
    assert any("duration" in e for e in report["errors"])


def test_probe_missing_clip_raises():
    with pytest.raises(VerifyError, match="no such clip"):
        probe_clip("/tmp/does-not-exist-videoz.mp4")


def test_contact_sheet(tmp_path):
    _, out = _rendered(tmp_path)
    sheet = str(tmp_path / "sheet.png")
    info = contact_sheet(out, sheet, count=5)
    assert info["frames"] == 5
    assert info["bytes"] > 1000
    from PIL import Image

    img = Image.open(sheet)
    assert img.size == (960, 404)
