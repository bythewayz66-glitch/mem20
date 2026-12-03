"""Tests for the shot-plan domain: validation is strict, math is exact."""

import pytest

from mem20videoz.domain import (
    PlanError,
    lerp,
    ramp,
    resolve_element,
    total_duration,
    validate_plan,
)


def _plan(**over):
    base = {
        "title": "t",
        "width": 320,
        "height": 180,
        "fps": 24,
        "scenes": [
            {"name": "s1", "duration_s": 2, "background": "#0C0C0C", "elements": []},
            {"name": "s2", "duration_s": 3, "background": "#0C0C0C", "elements": []},
        ],
    }
    base.update(over)
    return base


def test_valid_plan_and_total_duration():
    plan = validate_plan(_plan())
    assert total_duration(plan) == 5
    assert plan["scenes"][0]["camera"] == {"zoom": [1.0, 1.0], "pan": [0, 0, 0, 0]}


def test_lerp_and_ramp():
    assert lerp(0, 10, 0.0) == 0
    assert lerp(0, 10, 0.5) == 5
    assert lerp(0, 10, 1.0) == 10
    assert lerp(0, 10, 2.0) == 10
    assert lerp(0, 10, -1.0) == 0
    assert ramp(0.5, 1.0, 2.0) == 0.0
    assert ramp(1.5, 1.0, 2.0) == 0.5
    assert ramp(2.0, 1.0, 2.0) == 1.0


def test_resolve_element_motion_and_fades():
    el = {"type": "rect", "x": 0, "y": 0, "w": 10, "h": 10, "fill": "#FFFFFF",
          "motion": {"x": [0, 100], "alpha": [0.0, 1.0]},
          "fade": [1.0, 3.0], "fade_out": [8.0, 10.0]}
    at0 = resolve_element(el, 0.0, 10.0)
    assert at0["x"] == 0 and at0["alpha"] == 0.0
    at5 = resolve_element(el, 5.0, 10.0)
    assert at5["x"] == 50 and at5["alpha"] == 0.5
    at9 = resolve_element(el, 9.0, 10.0)
    assert at9["alpha"] == pytest.approx(0.9 * 0.5)


def test_bad_color_rejected():
    plan = _plan()
    plan["scenes"][0]["background"] = "red"
    with pytest.raises(PlanError, match="background"):
        validate_plan(plan)


def test_bad_fps_rejected():
    with pytest.raises(PlanError, match="fps"):
        validate_plan(_plan(fps=0))
    with pytest.raises(PlanError, match="fps"):
        validate_plan(_plan(fps=61))


def test_empty_scenes_rejected():
    with pytest.raises(PlanError, match="scenes"):
        validate_plan(_plan(scenes=[]))


def test_unknown_element_type_rejected():
    plan = _plan()
    plan["scenes"][0]["elements"] = [{"type": "explosion"}]
    with pytest.raises(PlanError, match="unknown element type"):
        validate_plan(plan)


def test_zoom_below_one_rejected():
    plan = _plan()
    plan["scenes"][0]["camera"] = {"zoom": [0.5, 1.0]}
    with pytest.raises(PlanError, match="zoom"):
        validate_plan(plan)


def test_bad_dots_count_rejected():
    plan = _plan()
    plan["scenes"][0]["elements"] = [
        {"type": "dots", "count": 0, "fill": "#FFFFFF",
         "area": [0, 0, 10, 10]}]
    with pytest.raises(PlanError, match="count"):
        validate_plan(plan)


def test_negative_duration_rejected():
    plan = _plan()
    plan["scenes"][0]["duration_s"] = -1
    with pytest.raises(PlanError, match="duration_s"):
        validate_plan(plan)


def test_gradient_with_motion_rejected():
    plan = _plan()
    plan["scenes"][0]["elements"] = [
        {"type": "gradient", "top": "#000000", "bottom": "#FFFFFF",
         "motion": {"x": [0, 1]}}]
    with pytest.raises(PlanError, match="gradient"):
        validate_plan(plan)


def test_bad_fade_window_rejected():
    plan = _plan()
    plan["scenes"][0]["elements"] = [
        {"type": "text", "text": "hi", "x": 0, "y": 0, "size": 20,
         "fill": "#FFFFFF", "fade": [2.0, 1.0]}]
    with pytest.raises(PlanError, match="fade"):
        validate_plan(plan)


def test_polygon_needs_three_points():
    plan = _plan()
    plan["scenes"][0]["elements"] = [
        {"type": "polygon", "points": [[0, 0], [1, 1]], "fill": "#FFFFFF"}]
    with pytest.raises(PlanError, match="points"):
        validate_plan(plan)


def test_empty_text_rejected():
    plan = _plan()
    plan["scenes"][0]["elements"] = [
        {"type": "text", "text": "", "x": 0, "y": 0, "size": 20, "fill": "#FFFFFF"}]
    with pytest.raises(PlanError, match="text"):
        validate_plan(plan)
