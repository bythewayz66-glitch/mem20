"""v6 slice 6 — architecture & hard-surface.

34 new own-design ops: 1090 -> 1124, AI-only 820 -> 854 of 1,000.
Declared buildings generated from intent into real slab/wall/
roof/room/opening/module box nodes; proportions, floor plan,
room program, circulation, egress, openings, daylight and
ventilation proxies, structural grid, facade rhythm,
interior/exterior consistency and modular-kit snap measured;
repairs report before/after numbers.

Acceptance: a cottage generated from intent gates clean; a
planted facade jitter is caught by rhythm CV and repaired to
even spacing; a proportion-off warehouse is named and repaired
to the style ratio; removing the only door breaks egress and
circulation repair restores it; an overlapping out-of-bounds
room is named by the plan audit; unknown style/purpose/wall
refuse by name.
"""

from __future__ import annotations

import pytest

from mem20kilnz.errors import OpFailed

ARCHITECTURE_OPS = (
    "building_list", "building_inspect", "building_intent_report",
    "building_proportion_report", "floor_plan_report",
    "room_program_report", "circulation_report", "egress_report",
    "opening_report", "daylight_proxy_report",
    "ventilation_proxy_report", "structural_grid_report",
    "facade_rhythm_report", "interior_exterior_report",
    "modular_kit_report", "clearance_report", "building_audit",
    "building_gate",
    "building_declare", "building_remove", "building_copy",
    "building_generate", "building_intent_set", "room_add",
    "room_remove", "opening_add", "opening_remove",
    "modular_kit_apply", "proportion_repair", "circulation_repair",
    "opening_repair", "facade_rhythm_repair", "building_rescale",
    "building_repair_pass",
)


def op(kiln, payload):
    return kiln.op(payload)["data"]


def _cottage(kiln, **extra):
    kiln.reset()
    payload = {"op": "building_declare", "name": "Cottage1",
               "style": "cottage", "width": 10, "floors": 2, "seed": 7}
    payload.update(extra)
    op(kiln, payload)
    return op(kiln, {"op": "building_generate", "building": "Cottage1"})


def test_op_surface_is_1124(kiln):
    assert kiln.ping()["ops"] == 1270
    names = kiln.op_names()
    for name in ARCHITECTURE_OPS:
        assert name in names


def test_cottage_generates_from_intent_and_gates(kiln):
    gen = _cottage(kiln)
    assert gen["rooms"] == 10  # hall + 4 program rooms, 2 floors
    assert gen["doors"] == 1
    assert gen["windows"] > 0
    assert gen["shell_nodes"] > 0
    prop = op(kiln, {"op": "building_proportion_report",
                     "building": "Cottage1"})
    assert prop["proportioned"] is True
    program = op(kiln, {"op": "room_program_report",
                        "building": "Cottage1"})
    assert program["program_complete"] is True, program["missing"]
    circ = op(kiln, {"op": "circulation_report", "building": "Cottage1"})
    assert circ["circulation_sound"] is True, circ["unreachable"]
    egress = op(kiln, {"op": "egress_report", "building": "Cottage1"})
    assert egress["exterior_doors"] == 1
    assert egress["egress_sound"] is True
    assert egress["worst_egress_distance"] > 0
    rhythm = op(kiln, {"op": "facade_rhythm_report",
                       "building": "Cottage1"})
    assert rhythm["rhythm_even"] is True
    assert rhythm["worst_spacing_cv"] < 0.01
    intent = op(kiln, {"op": "building_intent_set",
                       "building": "Cottage1",
                       "intent_area": gen["total_area"],
                       "intent_rooms": 10})
    assert intent["intent_met"] is True, intent["checks"]
    gate = op(kiln, {"op": "building_gate", "building": "Cottage1"})
    assert gate["pass"] is True, gate["issues"]


def test_facade_jitter_caught_and_repaired(kiln):
    _cottage(kiln, facade_jitter=1.2)
    rhythm = op(kiln, {"op": "facade_rhythm_report",
                       "building": "Cottage1"})
    assert rhythm["worst_spacing_cv"] > 0.25, rhythm
    assert rhythm["rhythm_even"] is False
    audit = op(kiln, {"op": "building_audit", "building": "Cottage1"})
    assert any(i["issue"] == "facade_rhythm_uneven"
               for i in audit["issues"])
    fixed = op(kiln, {"op": "facade_rhythm_repair",
                      "building": "Cottage1"})
    assert fixed["worst_spacing_cv_before"] > 0.25
    assert fixed["worst_spacing_cv_after"] < 0.01
    assert fixed["windows_respaced"] > 0


def test_proportion_off_style_repaired(kiln):
    kiln.reset()
    op(kiln, {"op": "building_declare", "name": "Shed1",
              "style": "warehouse", "width": 6, "depth": 14,
              "floors": 1})
    op(kiln, {"op": "building_generate", "building": "Shed1"})
    prop = op(kiln, {"op": "building_proportion_report",
                     "building": "Shed1"})
    assert prop["proportioned"] is False
    audit = op(kiln, {"op": "building_audit", "building": "Shed1"})
    assert any(i["issue"] == "proportion_off_style"
               for i in audit["issues"])
    fixed = op(kiln, {"op": "proportion_repair", "building": "Shed1"})
    assert fixed["width_depth_before"] < 0.5
    assert abs(fixed["width_depth_after"] - 1.8) < 0.01
    gate = op(kiln, {"op": "building_gate", "building": "Shed1"})
    assert gate["pass"] is True, gate["issues"]


def test_door_removal_breaks_egress_and_repairs(kiln):
    _cottage(kiln)
    op(kiln, {"op": "opening_remove", "building": "Cottage1",
              "opening": "main_door"})
    egress = op(kiln, {"op": "egress_report", "building": "Cottage1"})
    assert egress["exterior_doors"] == 0
    assert egress["egress_sound"] is False
    audit = op(kiln, {"op": "building_audit", "building": "Cottage1"})
    assert any(i["issue"] == "no_exterior_door" for i in audit["issues"])
    fixed = op(kiln, {"op": "circulation_repair",
                      "building": "Cottage1"})
    assert fixed["exterior_doors_before"] == 0
    assert fixed["unreachable_after"] == []
    egress = op(kiln, {"op": "egress_report", "building": "Cottage1"})
    assert egress["exterior_doors"] == 1
    assert egress["egress_sound"] is True


def test_plan_defects_named(kiln):
    _cottage(kiln)
    op(kiln, {"op": "room_add", "building": "Cottage1",
              "room": "rogue", "purpose": "studio", "floor": 0,
              "x": 8, "z": 6, "w": 6, "d": 6})
    plan = op(kiln, {"op": "floor_plan_report", "building": "Cottage1"})
    assert plan["plan_sound"] is False
    assert "rogue" in plan["out_of_bounds"]
    assert plan["overlaps"]
    audit = op(kiln, {"op": "building_audit", "building": "Cottage1"})
    kinds = {i["issue"] for i in audit["issues"]}
    assert "room_out_of_bounds" in kinds
    assert "rooms_overlap" in kinds
    op(kiln, {"op": "room_remove", "building": "Cottage1",
              "room": "rogue"})
    plan = op(kiln, {"op": "floor_plan_report", "building": "Cottage1"})
    assert plan["plan_sound"] is True


def test_modular_kit_snaps_and_proxies_report(kiln):
    _cottage(kiln)
    kit = op(kiln, {"op": "modular_kit_apply", "building": "Cottage1"})
    assert kit["modules"] > 0
    assert kit["kit_sound"] is True, kit["off_grid"]
    assert kit["worst_snap_error"] <= 0.05
    assert kit["kinds"]["wall_panel"] > 0
    assert kit["kinds"]["column"] > 0
    daylight = op(kiln, {"op": "daylight_proxy_report",
                         "building": "Cottage1"})
    assert daylight["worst_daylight_ratio"] > 0
    vent = op(kiln, {"op": "ventilation_proxy_report",
                     "building": "Cottage1"})
    assert vent["cross_ventilation"] is True
    grid = op(kiln, {"op": "structural_grid_report",
                     "building": "Cottage1"})
    assert grid["span_sound"] is True
    inside = op(kiln, {"op": "interior_exterior_report",
                       "building": "Cottage1"})
    assert inside["consistent"] is True, inside["orphan_openings"]


def test_unknown_names_refuse(kiln):
    kiln.reset()
    with pytest.raises(OpFailed):
        op(kiln, {"op": "building_declare", "name": "X",
                  "style": "castle"})
    _cottage(kiln)
    with pytest.raises(OpFailed):
        op(kiln, {"op": "room_add", "building": "Cottage1",
                  "room": "r2", "purpose": "dungeon"})
    with pytest.raises(OpFailed):
        op(kiln, {"op": "opening_add", "building": "Cottage1",
                  "opening": "o2", "wall": "ceiling"})
    with pytest.raises(OpFailed):
        op(kiln, {"op": "building_gate", "building": "Nope"})


def test_copy_rescale_and_repair_pass(kiln):
    _cottage(kiln, facade_jitter=1.2)
    copy = op(kiln, {"op": "building_copy", "building": "Cottage1",
                     "new_name": "Cottage2"})
    assert copy["rooms"] == 10
    scaled = op(kiln, {"op": "building_rescale",
                       "building": "Cottage2", "factor": 1.5})
    assert scaled["area_after"] > scaled["area_before"] * 2
    fixed = op(kiln, {"op": "building_repair_pass",
                      "building": "Cottage1"})
    assert fixed["score_after"] >= fixed["score_before"]
    assert fixed["issues_after"] == []
    listing = op(kiln, {"op": "building_list"})
    assert listing["count"] == 2
