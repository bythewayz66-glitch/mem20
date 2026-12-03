"""Tests for the mem20-video CLI end to end."""

import json

from mem20videoz.__main__ import main
from mem20videoz.tests.test_render import _tiny_plan


def test_cli_status(capsys):
    assert main(["status"]) == 0
    out = json.loads(capsys.readouterr().out)
    assert out["ok"] is True


def test_cli_plan_and_render_and_verify(tmp_path, capsys):
    plan = _tiny_plan()
    plan_path = tmp_path / "plan.json"
    plan_path.write_text(json.dumps(plan))
    out = tmp_path / "clip.mp4"
    assert main(["plan", str(plan_path)]) == 0
    assert main(["render", "--plan", str(plan_path), "--out", str(out)]) == 0
    assert main(["verify", "--plan", str(plan_path), "--clip", str(out)]) == 0


def test_cli_bad_plan_exits_one(capsys):
    import os
    import tempfile

    with tempfile.NamedTemporaryFile("w", suffix=".json", delete=False) as fh:
        fh.write(json.dumps({"title": "x"}))
        path = fh.name
    try:
        assert main(["plan", path]) == 1
    finally:
        os.unlink(path)
