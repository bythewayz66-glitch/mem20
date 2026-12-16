"""v6 slice 7 — water & fluids surface.

34 new own-design ops: 1124 -> 1158, AI-only 854 -> 888 of 1,000.
Declared water bodies generated into real surface plane + foam
patch nodes; waterline, wave steepness, foam coverage, flow
divergence, current, splash ballistics, buoyancy, shoreline,
clarity, tide, volume and ripples measured; repairs report
before/after numbers. Analytic models only, no fluid simulation.

Acceptance: a lake generated from its kind model gates clean; a
planted waterline offset is named and repaired to target; storm
waves break steep and unfoamed until calmed/foamed; a planted
flow divergence is measured numerically and repaired to ~0; a
river with no current is named and restored; tide overtopping
the bank is named; splash apex matches ballistics; unknown
kind/preset refuse by name.
"""

from __future__ import annotations

import pytest

from mem20kilnz.errors import OpFailed

WATER_OPS = (
    "water_body_list", "water_body_inspect", "waterline_report",
    "water_surface_report", "wave_spectrum_report",
    "foam_coverage_report", "flow_field_report", "current_report",
    "splash_report", "buoyancy_report", "waterline_contact_report",
    "shoreline_report", "water_clarity_report", "tide_report",
    "water_volume_report", "ripple_report", "water_audit",
    "water_gate",
    "water_body_declare", "water_body_remove", "water_body_copy",
    "water_surface_generate", "water_level_set", "wave_preset_apply",
    "flow_field_set", "foam_apply", "splash_emit", "ripple_emit",
    "tide_set", "waterline_repair", "foam_repair", "flow_repair",
    "water_calm", "water_repair_pass",
)


def op(kiln, payload):
    return kiln.op(payload)["data"]


def _lake(kiln, **extra):
    kiln.reset()
    payload = {"op": "water_body_declare", "name": "Lake1",
               "kind": "lake", "width": 20, "depth": 14, "seed": 7}
    payload.update(extra)
    op(kiln, payload)
    return op(kiln, {"op": "water_surface_generate", "water": "Lake1"})


def test_op_surface_is_1192(kiln):
    assert kiln.ping()["ops"] == 1590
    names = kiln.op_names()
    for name in WATER_OPS:
        assert name in names


def test_lake_generates_and_gates(kiln):
    gen = _lake(kiln)
    assert gen["generated"] is True
    assert gen["surface_nodes"] == 1
    assert gen["foam_nodes"] > 0
    assert gen["area"] == 280
    line = op(kiln, {"op": "waterline_report", "water": "Lake1"})
    assert line["on_target"] is True
    assert line["offset"] == 0
    wave = op(kiln, {"op": "wave_spectrum_report", "water": "Lake1"})
    assert wave["breaking"] is False
    assert abs(wave["steepness"] - 0.08 / 6) < 1e-9
    foam = op(kiln, {"op": "foam_coverage_report", "water": "Lake1"})
    assert foam["foam_sound"] is True
    assert abs(foam["coverage_error"]) < 0.01
    flow = op(kiln, {"op": "flow_field_report", "water": "Lake1"})
    assert flow["divergence_free"] is True
    assert abs(flow["measured_divergence"]) < 0.01
    gate = op(kiln, {"op": "water_gate", "water": "Lake1"})
    assert gate["pass"] is True, gate["issues"]
    assert gate["score"] == 1.0


def test_waterline_offset_named_and_repaired(kiln):
    _lake(kiln)
    op(kiln, {"op": "water_level_set", "water": "Lake1", "level": 0.6})
    audit = op(kiln, {"op": "water_audit", "water": "Lake1"})
    assert "waterline_off_target" in audit["issues"]
    fix = op(kiln, {"op": "waterline_repair", "water": "Lake1"})
    assert abs(fix["offset_before"] - 0.6) < 1e-9
    assert fix["offset_after"] == 0
    gate = op(kiln, {"op": "water_gate", "water": "Lake1"})
    assert gate["pass"] is True, gate["issues"]


def test_storm_breaks_unfoamed_then_calms(kiln):
    _lake(kiln)
    storm = op(kiln, {"op": "wave_preset_apply", "water": "Lake1",
                      "preset": "storm"})
    assert storm["breaking"] is True
    assert storm["steepness"] > 0.07
    audit = op(kiln, {"op": "water_audit", "water": "Lake1"})
    assert "breaking_waves_unfoamed" in audit["issues"]
    calm = op(kiln, {"op": "water_calm", "water": "Lake1"})
    assert calm["breaking"] is False
    assert calm["steepness"] < calm["steepness_before"]
    gate = op(kiln, {"op": "water_gate", "water": "Lake1"})
    assert gate["pass"] is True, gate["issues"]


def test_flow_divergence_measured_and_repaired(kiln):
    _lake(kiln)
    op(kiln, {"op": "flow_field_set", "water": "Lake1",
              "flow_divergence": 2.0})
    flow = op(kiln, {"op": "flow_field_report", "water": "Lake1"})
    assert flow["divergence_free"] is False
    assert flow["measured_divergence"] > 0.05
    audit = op(kiln, {"op": "water_audit", "water": "Lake1"})
    assert "flow_divergent" in audit["issues"]
    fix = op(kiln, {"op": "flow_repair", "water": "Lake1"})
    assert fix["divergence_before"] > 0.05
    assert abs(fix["measured_divergence"]) < 0.01
    assert fix["divergence_free"] is True


def test_river_without_current_named_and_restored(kiln):
    kiln.reset()
    op(kiln, {"op": "water_body_declare", "name": "River1",
              "kind": "river", "flow_speed": 0})
    op(kiln, {"op": "water_surface_generate", "water": "River1"})
    cur = op(kiln, {"op": "current_report", "water": "River1"})
    assert cur["current_present"] is False
    audit = op(kiln, {"op": "water_audit", "water": "River1"})
    assert "current_missing_for_kind" in audit["issues"]
    fix = op(kiln, {"op": "flow_repair", "water": "River1"})
    assert fix["flow_speed"] == 0.8
    cur = op(kiln, {"op": "current_report", "water": "River1"})
    assert cur["current_present"] is True
    assert cur["transit_time_s"] > 0


def test_tide_overtop_and_splash_ballistics(kiln):
    _lake(kiln)
    op(kiln, {"op": "tide_set", "water": "Lake1", "tide_amp": 2.0,
              "tide_phase": 1.5707963})
    tide = op(kiln, {"op": "tide_report", "water": "Lake1"})
    assert tide["overtops_bank"] is True
    assert tide["margin_at_high_tide"] < 0
    audit = op(kiln, {"op": "water_audit", "water": "Lake1"})
    assert "tide_overtops_bank" in audit["issues"]
    splash = op(kiln, {"op": "splash_emit", "water": "Lake1",
                       "speed": 4, "angle_deg": 90})
    # vertical launch: apex = v^2 / 2g
    assert abs(splash["max_height"] - 16 / 19.62) < 1e-6
    assert splash["plausible"] is True
    report = op(kiln, {"op": "splash_report", "water": "Lake1"})
    assert report["count"] == 1
    assert report["all_plausible"] is True
    fix = op(kiln, {"op": "water_repair_pass", "water": "Lake1"})
    assert "tide_overtops_bank" in fix["issues_before"]
    assert fix["pass"] is True, fix["issues_after"]


def test_buoyancy_clarity_and_refusals(kiln):
    _lake(kiln)
    buoy = op(kiln, {"op": "buoyancy_report", "water": "Lake1",
                     "density": 600, "height": 2})
    assert buoy["floats"] is True
    assert abs(buoy["submerged_fraction"] - 0.6) < 1e-9
    assert abs(buoy["draft"] - 1.2) < 1e-9
    assert abs(buoy["freeboard"] - 0.8) < 1e-9
    sink = op(kiln, {"op": "buoyancy_report", "water": "Lake1",
                     "density": 1200, "height": 1})
    assert sink["floats"] is False
    clarity = op(kiln, {"op": "water_clarity_report", "water": "Lake1"})
    assert clarity["visibility_depth"] > 0
    assert 0 < clarity["transmittance_at_depth"] < 1
    with pytest.raises(OpFailed):
        op(kiln, {"op": "water_body_declare", "name": "X",
                  "kind": "lava"})
    with pytest.raises(OpFailed):
        op(kiln, {"op": "wave_preset_apply", "water": "Lake1",
                  "preset": "tsunami"})
    with pytest.raises(OpFailed):
        op(kiln, {"op": "water_gate", "water": "Nope"})
