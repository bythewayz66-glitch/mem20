"""v7 slice 1 — daylight raycast.

Daylight stops being a stated proxy: sky-visibility and
direct-sun occlusion are raycast from openings against real
scene triangles. Sun position remains a stated astronomical
model, labelled. Ops 1270 -> 1273 (daylight_proxy_report
renamed daylight_report; +sky_visibility_report,
+sun_path_report, +direct_sun_report), AI-only 1000 -> 1003.

Acceptance: an unblocked cottage window sees most of the sky;
planting a neighbouring block in front of the south facade
measurably darkens south windows and cuts direct-sun hours;
sun path refuses out-of-range latitude/day by name.
"""

from __future__ import annotations

import pytest

from mem20kilnz.errors import OpFailed


def op(kiln, payload):
    return kiln.op(payload)["data"]


def _cottage(kiln):
    kiln.reset()
    op(kiln, {"op": "building_declare", "name": "Cottage1",
              "style": "cottage", "width": 10, "floors": 2, "seed": 7})
    op(kiln, {"op": "building_generate", "building": "Cottage1"})


def _south_sky(kiln):
    rep = op(kiln, {"op": "sky_visibility_report",
                    "building": "Cottage1", "samples": 256})
    south = [p for p in rep["per_opening"] if p["wall"] == "south"]
    assert south
    return rep, sum(p["visible_sky_fraction"] for p in south) / len(south)


def test_op_surface_is_1273(kiln):
    assert kiln.ping()["ops"] == 1311
    names = kiln.op_names()
    for name in ("daylight_report", "sky_visibility_report",
                 "sun_path_report", "direct_sun_report"):
        assert name in names
    assert "daylight_proxy_report" not in names


def test_unblocked_window_sees_sky(kiln):
    _cottage(kiln)
    rep, south = _south_sky(kiln)
    assert south > 0.7
    assert rep["worst_visible_sky_fraction"] > 0.5
    daylight = op(kiln, {"op": "daylight_report", "building": "Cottage1"})
    assert daylight["worst_daylight_ratio"] > 0
    assert daylight["worst_visible_sky_fraction"] > 0.5
    assert "raycast" in daylight["model"]


def test_neighbour_block_darkens_south(kiln):
    _cottage(kiln)
    _, before = _south_sky(kiln)
    sun_before = op(kiln, {"op": "direct_sun_report",
                           "building": "Cottage1", "day_of_year": 355})
    south_before = [p["direct_sun_hours"] for p in sun_before["per_opening"]
                    if p["wall"] == "south"]
    # Neighbouring block 3 m in front of the south facade
    # (south wall at z=0, outward is -z), tall and wide.
    kiln.op({"op": "create", "primitive": "cube", "name": "Neighbour",
             "size": [16, 14, 2], "translation": [5, 7, -4]})
    rep, after = _south_sky(kiln)
    assert after < before - 0.25
    blockers = {p["main_blocker"] for p in rep["per_opening"]
                if p["wall"] == "south"}
    assert "Neighbour" in blockers
    sun_after = op(kiln, {"op": "direct_sun_report",
                          "building": "Cottage1", "day_of_year": 355})
    south_after = [p["direct_sun_hours"] for p in sun_after["per_opening"]
                   if p["wall"] == "south"]
    assert max(south_after) < max(south_before)


def test_sun_path_model_and_refusals(kiln):
    kiln.reset()
    summer = op(kiln, {"op": "sun_path_report", "latitude_deg": 37.27,
                       "day_of_year": 172})
    winter = op(kiln, {"op": "sun_path_report", "latitude_deg": 37.27,
                       "day_of_year": 355})
    assert summer["day_length_hours"] > winter["day_length_hours"] + 3
    assert summer["max_altitude_deg"] > 70
    assert "stated astronomical model" in summer["model"]
    with pytest.raises(OpFailed):
        kiln.op({"op": "sun_path_report", "latitude_deg": 200})
    with pytest.raises(OpFailed):
        kiln.op({"op": "direct_sun_report", "building": "Nope",
                 "day_of_year": 400})
