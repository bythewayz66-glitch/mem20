"""Tests for v4.0 P6 Animation, all of it.

What already existed (clips, key, step/linear/bezier, retarget,
procedural gaits, goal motion plans, two-clip motion blend) is covered
by test_animation.py / test_p13i.py. This file covers the P6 gaps:
easing curves, f-curve editing, drivers, NLA layering, baking and
path motion planning. Expected values are analytic (the easing
definitions, the blend arithmetic, the driver expressions), not
recorded from a previous run.
"""

import math

import pytest

from mem20kilnz.errors import OpFailed


def box(kiln, name="Box"):
    kiln.op({"op": "create", "primitive": "cube", "name": name, "size": [1, 1, 1]})
    return name


def node(kiln, name):
    return [n for n in kiln.call("describe", {})["nodes"] if n["name"] == name][0]


def ty(kiln, name="Box"):
    return node(kiln, name)["t"][1]


def clip_with(kiln, name, keys, target="Box"):
    """keys: list of (frame, y) location keys."""
    kiln.op({"op": "clip_create", "name": name})
    for f, y in keys:
        kiln.op({"op": "key", "target": target, "frame": f,
                 "translation": [0, y, 0]})


# -- easing ------------------------------------------------------------


def test_ease_eval_lists_all_curves(kiln):
    r = kiln.op({"op": "ease_eval"})["data"]
    assert r["count"] == 28
    for name in ("none", "sine_in", "cubic_out", "bounce_inout",
                 "elastic_inout"):
        assert name in r["easings"]


@pytest.mark.parametrize(
    "ease,u,expected",
    [
        ("none", 0.3, 0.3),
        ("sine_in", 0.5, 1 - math.cos(math.pi / 4)),
        ("sine_out", 0.5, math.sin(math.pi / 4)),
        ("sine_inout", 0.5, 0.5),
        ("quad_in", 0.5, 0.25),
        ("quad_out", 0.5, 0.75),
        ("cubic_in", 0.5, 0.125),
        ("cubic_out", 0.5, 0.875),
        ("cubic_inout", 0.25, 4 * 0.25**3),
        ("quart_in", 0.5, 0.0625),
        ("expo_in", 0.5, 2**-5),
        ("expo_out", 0.5, 1 - 2**-5),
        ("circ_in", 0.5, 1 - math.sqrt(0.75)),
        ("circ_out", 0.5, math.sqrt(0.75)),
        ("back_out", 1.0, 1.0),
        ("bounce_out", 0.5, 7.5625 * (0.5 - 1.5 / 2.75) ** 2 + 0.75),
        ("bounce_in", 0.5, 1 - (7.5625 * (0.5 - 1.5 / 2.75) ** 2 + 0.75)),
        ("elastic_out", 0.5,
         2**-5 * math.sin((5 - 0.75) * 2 * math.pi / 3) + 1),
    ],
)
def test_ease_eval_matches_analytic_definitions(kiln, ease, u, expected):
    r = kiln.op({"op": "ease_eval", "ease": ease, "u": u})["data"]
    assert r["value"] == pytest.approx(expected, abs=1e-6)


def test_ease_endpoints_are_exact_for_every_curve(kiln):
    for name in kiln.op({"op": "ease_eval"})["data"]["easings"]:
        assert kiln.op({"op": "ease_eval", "ease": name, "u": 0})["data"]["value"] == 0
        assert kiln.op({"op": "ease_eval", "ease": name, "u": 1})["data"]["value"] == 1


def test_ease_eval_refuses_unknown_and_out_of_range(kiln):
    with pytest.raises(OpFailed, match="unknown easing"):
        kiln.op({"op": "ease_eval", "ease": "wobbly", "u": 0.5})
    with pytest.raises(OpFailed, match="between 0 and 1"):
        kiln.op({"op": "ease_eval", "ease": "quad_in", "u": 1.5})


def test_eased_key_warps_the_segment(kiln):
    box(kiln)
    kiln.op({"op": "clip_create", "name": "rise"})
    kiln.op({"op": "key", "target": "Box", "frame": 1,
             "translation": [0, 0, 0], "ease": "cubic_in"})
    kiln.op({"op": "key", "target": "Box", "frame": 11,
             "translation": [0, 10, 0]})
    # Frame 6 is u=0.5; cubic_in(0.5)=0.125, so y=1.25 not 5.
    kiln.op({"op": "set_frame", "frame": 6})
    assert ty(kiln) == pytest.approx(1.25, abs=1e-6)
    kiln.op({"op": "set_frame", "frame": 11})
    assert ty(kiln) == pytest.approx(10.0)


def test_key_refuses_unknown_easing(kiln):
    box(kiln)
    kiln.op({"op": "clip_create", "name": "rise"})
    with pytest.raises(OpFailed, match="unknown easing"):
        kiln.op({"op": "key", "target": "Box", "frame": 1,
                 "translation": [0, 0, 0], "ease": "wobbly"})


# -- f-curve editing -----------------------------------------------------


def test_curve_report_lists_keys_and_samples(kiln):
    box(kiln)
    clip_with(kiln, "bob", [(1, 0.0), (11, 10.0)])
    kiln.op({"op": "curve_edit", "action": "set_ease", "target": "Box",
             "channel": "location", "frame": 1, "ease": "quad_out"})
    r = kiln.op({"op": "curve_report", "clip": "bob", "frame": 6})["data"]
    assert r["start"] == 1 and r["end"] == 11
    track = r["tracks"][0]
    assert track["node"] == "Box" and track["channel"] == "location"
    assert [k["frame"] for k in track["keys"]] == [1, 11]
    assert track["keys"][0]["ease"] == "quad_out"
    # u=0.5, quad_out=0.75 -> y=7.5.
    assert track["sample"][1] == pytest.approx(7.5, abs=1e-6)


def test_curve_edit_delete_move_and_set_value(kiln):
    box(kiln)
    clip_with(kiln, "bob", [(1, 0.0), (6, 5.0), (11, 10.0)])
    kiln.op({"op": "curve_edit", "action": "set_value", "target": "Box",
             "channel": "location", "frame": 6, "value": [0, 8, 0]})
    kiln.op({"op": "set_frame", "frame": 6})
    assert ty(kiln) == pytest.approx(8.0)
    kiln.op({"op": "curve_edit", "action": "move", "target": "Box",
             "channel": "location", "frame": 11, "to_frame": 21})
    r = kiln.op({"op": "curve_report", "clip": "bob"})["data"]
    assert r["end"] == 21
    kiln.op({"op": "curve_edit", "action": "delete", "target": "Box",
             "channel": "location", "frame": 6})
    r = kiln.op({"op": "curve_report", "clip": "bob"})["data"]
    assert [k["frame"] for k in r["tracks"][0]["keys"]] == [1, 21]
    with pytest.raises(OpFailed, match="no key at frame"):
        kiln.op({"op": "curve_edit", "action": "delete", "target": "Box",
                 "channel": "location", "frame": 6})
    with pytest.raises(OpFailed, match="already exists"):
        kiln.op({"op": "curve_edit", "action": "move", "target": "Box",
                 "channel": "location", "frame": 1, "to_frame": 21})


def test_curve_edit_scale_and_offset_time(kiln):
    box(kiln)
    clip_with(kiln, "bob", [(1, 0.0), (6, 5.0), (11, 10.0)])
    # Double the timing about frame 1: 1, 11, 21.
    kiln.op({"op": "curve_edit", "action": "scale_time", "target": "Box",
             "channel": "location", "frame": 1, "factor": 2.0, "anchor": 1})
    r = kiln.op({"op": "curve_report", "clip": "bob"})["data"]
    assert [k["frame"] for k in r["tracks"][0]["keys"]] == [1, 11, 21]
    kiln.op({"op": "curve_edit", "action": "offset_time", "target": "Box",
             "channel": "location", "frame": 1, "offset": 4})
    r = kiln.op({"op": "curve_report", "clip": "bob"})["data"]
    assert [k["frame"] for k in r["tracks"][0]["keys"]] == [5, 15, 25]


def test_curve_edit_scale_time_collision_is_refused_unchanged(kiln):
    box(kiln)
    clip_with(kiln, "bob", [(1, 0.0), (2, 1.0), (3, 2.0)])
    # Factor 0.4 about frame 1 rounds keys onto 1, 1, 2: collision.
    with pytest.raises(OpFailed, match="refused"):
        kiln.op({"op": "curve_edit", "action": "scale_time", "target": "Box",
                 "channel": "location", "frame": 1, "factor": 0.4,
                 "anchor": 1})
    r = kiln.op({"op": "curve_report", "clip": "bob"})["data"]
    assert [k["frame"] for k in r["tracks"][0]["keys"]] == [1, 2, 3]


def test_curve_edit_tangents_make_a_bezier_key(kiln):
    box(kiln)
    clip_with(kiln, "bob", [(1, 0.0), (11, 10.0)])
    r = kiln.op({"op": "curve_edit", "action": "set_tangents",
                 "target": "Box", "channel": "location", "frame": 1,
                 "out_tan": [0, 3, 0]})["data"]
    assert r["interp"] == "bezier"
    assert r["out_tan"] == [0, 3, 0]


# -- drivers -------------------------------------------------------------


def two_boxes(kiln):
    box(kiln, "Driver")
    box(kiln, "Driven")


def test_driver_linear_expression(kiln):
    two_boxes(kiln)
    kiln.op({"op": "translate", "target": "Driver", "delta": [2, 0, 0]})
    kiln.op({"op": "driver_add", "name": "gear", "source": "Driver",
             "source_channel": "location", "source_axis": "x",
             "target": "Driven", "target_channel": "location",
             "target_axis": "y", "mode": "linear", "scale": -0.5,
             "offset": 1.0})
    r = kiln.op({"op": "driver_eval"})["data"]
    assert r["applied"] == 1 and r["skipped"] == 0
    # 1.0 + (-0.5)*2 = 0.
    assert ty(kiln, "Driven") == pytest.approx(0.0)
    kiln.op({"op": "translate", "target": "Driver", "delta": [4, 0, 0]})  # now at x=6
    kiln.op({"op": "driver_eval"})
    assert ty(kiln, "Driven") == pytest.approx(-2.0)


@pytest.mark.parametrize(
    "mode,x,scale,offset,expected",
    [
        ("square", -3.0, 1.0, 0.0, -9.0),
        ("sqrt", -9.0, 2.0, 1.0, -5.0),
        ("abs", -4.0, 0.5, 0.0, 2.0),
        ("sine", 90.0, 3.0, 0.0, 3.0),
        ("linear", 2.0, 3.0, 1.0, 7.0),
    ],
)
def test_driver_modes(kiln, mode, x, scale, offset, expected):
    two_boxes(kiln)
    kiln.op({"op": "translate", "target": "Driver", "delta": [x, 0, 0]})
    kiln.op({"op": "driver_add", "name": "d", "source": "Driver",
             "target": "Driven", "target_axis": "y", "mode": mode,
             "scale": scale, "offset": offset})
    kiln.op({"op": "driver_eval"})
    assert ty(kiln, "Driven") == pytest.approx(expected, abs=1e-6)


def test_driver_clamp(kiln):
    two_boxes(kiln)
    kiln.op({"op": "translate", "target": "Driver", "delta": [100, 0, 0]})
    kiln.op({"op": "driver_add", "name": "d", "source": "Driver",
             "target": "Driven", "target_axis": "y",
             "min_value": -1.0, "max_value": 2.5})
    kiln.op({"op": "driver_eval"})
    assert ty(kiln, "Driven") == pytest.approx(2.5)


def test_driver_chain_evaluates_in_dependency_order(kiln):
    box(kiln, "A")
    box(kiln, "B")
    box(kiln, "C")
    kiln.op({"op": "translate", "target": "A", "delta": [3, 0, 0]})
    # Added back-to-front on purpose: C reads B before B is driven.
    kiln.op({"op": "driver_add", "name": "bc", "source": "B",
             "source_axis": "y", "target": "C", "target_axis": "y",
             "scale": 10.0})
    kiln.op({"op": "driver_add", "name": "ab", "source": "A",
             "source_axis": "x", "target": "B", "target_axis": "y",
             "scale": 2.0})
    kiln.op({"op": "driver_eval"})
    assert ty(kiln, "B") == pytest.approx(6.0)
    assert ty(kiln, "C") == pytest.approx(60.0)


def test_driver_cycle_is_refused(kiln):
    two_boxes(kiln)
    kiln.op({"op": "driver_add", "name": "one", "source": "Driver",
             "target": "Driven", "target_axis": "y"})
    with pytest.raises(OpFailed, match="cycle"):
        kiln.op({"op": "driver_add", "name": "two", "source": "Driven",
                 "source_axis": "y", "target": "Driver",
                 "target_axis": "x"})
    with pytest.raises(OpFailed, match="cycle"):
        kiln.op({"op": "driver_add", "name": "self", "source": "Driver",
                 "target": "Driver"})
    assert kiln.op({"op": "driver_report"})["data"]["count"] == 1


def test_driver_composes_with_clip_on_set_frame(kiln):
    two_boxes(kiln)
    clip_with(kiln, "slide", [(1, 0.0), (11, 10.0)], target="Driver")
    # The clip keys Driver location y; the driver reads it.
    kiln.op({"op": "driver_add", "name": "follow", "source": "Driver",
             "source_axis": "y", "target": "Driven", "target_axis": "y",
             "scale": 0.5})
    kiln.op({"op": "set_frame", "frame": 11})
    assert ty(kiln, "Driver") == pytest.approx(10.0)
    assert ty(kiln, "Driven") == pytest.approx(5.0)


def test_driver_remove_and_report(kiln):
    two_boxes(kiln)
    kiln.op({"op": "driver_add", "name": "d", "source": "Driver",
             "target": "Driven", "target_axis": "y"})
    r = kiln.op({"op": "driver_report"})["data"]
    assert r["count"] == 1
    assert r["drivers"][0]["name"] == "d"
    kiln.op({"op": "driver_remove", "name": "d"})
    assert kiln.op({"op": "driver_report"})["data"]["count"] == 0
    with pytest.raises(OpFailed, match="no driver"):
        kiln.op({"op": "driver_remove", "name": "d"})


# -- NLA -----------------------------------------------------------------


def test_nla_replace_blend_weights(kiln):
    box(kiln)
    clip_with(kiln, "base", [(1, 0.0), (11, 0.0)])
    clip_with(kiln, "lift", [(1, 10.0), (11, 10.0)])
    kiln.op({"op": "clip_set", "name": "base"})
    kiln.op({"op": "nla_add", "name": "half", "clip": "lift", "start": 1,
             "weight": 0.5})
    kiln.op({"op": "set_frame", "frame": 6})
    # lerp(0, 10, 0.5) = 5.
    assert ty(kiln) == pytest.approx(5.0)


def test_nla_two_strips_compose_in_order(kiln):
    box(kiln)
    clip_with(kiln, "base", [(1, 0.0), (11, 0.0)])
    clip_with(kiln, "a", [(1, 10.0), (11, 10.0)])
    clip_with(kiln, "b", [(1, 20.0), (11, 20.0)])
    kiln.op({"op": "clip_set", "name": "base"})
    kiln.op({"op": "nla_add", "name": "sa", "clip": "a", "start": 1,
             "weight": 0.5})
    kiln.op({"op": "nla_add", "name": "sb", "clip": "b", "start": 1,
             "weight": 0.5})
    kiln.op({"op": "set_frame", "frame": 6})
    # lerp(lerp(0,10,.5),20,.5) = 12.5.
    assert ty(kiln) == pytest.approx(12.5)


def test_nla_additive_layers_delta_over_base(kiln):
    box(kiln)
    clip_with(kiln, "base", [(1, 5.0), (11, 5.0)])
    # Additive clip authored around y=1 rising to y=3: delta +2.
    clip_with(kiln, "bob", [(1, 1.0), (11, 3.0)])
    kiln.op({"op": "clip_set", "name": "base"})
    kiln.op({"op": "nla_add", "name": "s", "clip": "bob", "start": 1,
             "weight": 1.0, "blend": "additive"})
    kiln.op({"op": "set_frame", "frame": 1})
    assert ty(kiln) == pytest.approx(5.0)  # no jump at strip start
    kiln.op({"op": "set_frame", "frame": 11})
    assert ty(kiln) == pytest.approx(7.0)


def test_nla_fades_ramp_influence(kiln):
    box(kiln)
    clip_with(kiln, "base", [(1, 0.0), (21, 0.0)])
    clip_with(kiln, "lift", [(1, 10.0), (21, 10.0)])
    kiln.op({"op": "clip_set", "name": "base"})
    kiln.op({"op": "nla_add", "name": "s", "clip": "lift", "start": 1,
             "weight": 1.0, "fade_in": 10, "fade_out": 10})
    r = kiln.op({"op": "nla_report", "frame": 6})["data"]["strips"][0]
    # offset 5 of fade_in 10 -> influence 0.5.
    assert r["influence_at_frame"] == pytest.approx(0.5)
    kiln.op({"op": "set_frame", "frame": 6})
    assert ty(kiln) == pytest.approx(5.0)
    kiln.op({"op": "set_frame", "frame": 11})
    assert ty(kiln) == pytest.approx(10.0)
    kiln.op({"op": "set_frame", "frame": 21})
    assert ty(kiln) == pytest.approx(0.0)


def test_nla_repeat_loops_the_clip(kiln):
    box(kiln)
    clip_with(kiln, "rise", [(1, 0.0), (11, 10.0)])
    kiln.op({"op": "clip_create", "name": "empty"})
    kiln.op({"op": "nla_add", "name": "s", "clip": "rise", "start": 1,
             "repeat": 2})
    r = kiln.op({"op": "nla_report", "frame": 16})["data"]["strips"][0]
    assert r["end"] == 21
    # Frame 16 is offset 15; 15 % 10 = 5 -> local frame 6.
    assert r["local_frame"] == 6
    kiln.op({"op": "set_frame", "frame": 16})
    assert ty(kiln) == pytest.approx(5.0)
    # Exact final frame of an integer repeat is the clip end.
    kiln.op({"op": "set_frame", "frame": 21})
    assert ty(kiln) == pytest.approx(10.0)
    # Outside the strip nothing drives the node: set_frame refuses
    # (as it always has for an empty clip) and the node is unchanged.
    with pytest.raises(OpFailed, match="nothing drives"):
        kiln.op({"op": "set_frame", "frame": 30})
    assert ty(kiln) == pytest.approx(10.0)


def test_nla_set_weight_and_remove(kiln):
    box(kiln)
    clip_with(kiln, "base", [(1, 0.0), (11, 0.0)])
    clip_with(kiln, "lift", [(1, 10.0), (11, 10.0)])
    kiln.op({"op": "clip_set", "name": "base"})
    kiln.op({"op": "nla_add", "name": "s", "clip": "lift", "start": 1})
    kiln.op({"op": "nla_set", "name": "s", "weight": 0.25})
    kiln.op({"op": "set_frame", "frame": 6})
    assert ty(kiln) == pytest.approx(2.5)
    kiln.op({"op": "nla_remove", "name": "s"})
    kiln.op({"op": "set_frame", "frame": 6})
    assert ty(kiln) == pytest.approx(0.0)
    with pytest.raises(OpFailed, match="weight"):
        kiln.op({"op": "nla_add", "name": "bad", "clip": "lift",
                 "weight": 1.5})


# -- baking --------------------------------------------------------------


def test_anim_bake_eased_clip_matches_stack(kiln):
    box(kiln)
    kiln.op({"op": "clip_create", "name": "rise"})
    kiln.op({"op": "key", "target": "Box", "frame": 1,
             "translation": [0, 0, 0], "ease": "cubic_in"})
    kiln.op({"op": "key", "target": "Box", "frame": 11,
             "translation": [0, 10, 0]})
    r = kiln.op({"op": "anim_bake", "name": "baked", "source": "clip",
                 "clip": "rise"})["data"]
    assert r["frames_baked"] == 11
    assert r["tracks"] == 1 and r["keys"] == 11
    kiln.op({"op": "clip_set", "name": "baked"})
    kiln.op({"op": "set_frame", "frame": 6})
    assert ty(kiln) == pytest.approx(1.25, abs=1e-6)


def test_anim_bake_stack_with_drivers(kiln):
    two_boxes(kiln)
    clip_with(kiln, "base", [(1, 0.0), (11, 0.0)], target="Driven")
    clip_with(kiln, "lift", [(1, 10.0), (11, 10.0)], target="Driven")
    kiln.op({"op": "clip_set", "name": "base"})
    kiln.op({"op": "nla_add", "name": "s", "clip": "lift", "start": 1,
             "weight": 0.5})
    kiln.op({"op": "driver_add", "name": "d", "source": "Driven",
             "source_axis": "y", "target": "Driver", "target_axis": "y",
             "scale": 2.0})
    r = kiln.op({"op": "anim_bake", "name": "baked", "source": "stack",
                 "drivers": True, "start": 1, "end": 11})["data"]
    assert r["tracks"] == 2
    # Remove the live evaluation layers; the baked clip alone must
    # reproduce stack+driver values.
    kiln.op({"op": "nla_remove", "name": "s"})
    kiln.op({"op": "driver_remove", "name": "d"})
    kiln.op({"op": "clip_set", "name": "baked"})
    kiln.op({"op": "set_frame", "frame": 6})
    assert ty(kiln, "Driven") == pytest.approx(5.0)
    assert ty(kiln, "Driver") == pytest.approx(10.0)


# -- motion planning -----------------------------------------------------


def test_motion_path_straight_line_constant_speed(kiln):
    box(kiln)
    r = kiln.op({"op": "motion_path", "target": "Box", "name": "slide",
                 "frames": 11,
                 "waypoints": [[0, 0, 0], [10, 0, 0]]})["data"]
    assert r["path_length"] == pytest.approx(10.0, abs=1e-4)
    assert r["first_position"] == pytest.approx([0, 0, 0], abs=1e-5)
    assert r["last_position"] == pytest.approx([10, 0, 0], abs=1e-4)
    # Arc-length parameterisation: every step is 1 m.
    assert r["min_step"] == pytest.approx(1.0, abs=1e-3)
    assert r["max_step"] == pytest.approx(1.0, abs=1e-3)
    kiln.op({"op": "set_frame", "frame": 6})
    assert node(kiln, "Box")["t"][0] == pytest.approx(5.0, abs=1e-4)


def test_motion_path_closed_loop_returns_and_faces_travel(kiln):
    box(kiln)
    r = kiln.op({"op": "motion_path", "target": "Box", "name": "patrol",
                 "frames": 49, "closed": True,
                 "waypoints": [[0, 0, 0], [2, 0, 0], [2, 0, 2],
                               [0, 0, 2]]})["data"]
    assert r["last_position"] == pytest.approx([0, 0, 0], abs=1e-3)
    assert r["path_length"] > 8.0  # spline rounds the corners outward
    # Facing: yaw keys exist and turn through the loop.
    rep = kiln.op({"op": "curve_report", "clip": "patrol"})["data"]
    channels = {(t["node"], t["channel"]) for t in rep["tracks"]}
    assert ("Box", "rotation") in channels
    yaws = [k["value"][1] for t in rep["tracks"]
            if t["channel"] == "rotation" for k in t["keys"]]
    assert max(yaws) - min(yaws) > 180.0


def test_motion_path_ease_slows_the_start(kiln):
    box(kiln)
    kiln.op({"op": "motion_path", "target": "Box", "name": "slide",
             "frames": 11, "ease": "quad_in",
             "waypoints": [[0, 0, 0], [10, 0, 0]]})
    kiln.op({"op": "set_frame", "frame": 6})
    # u=0.5 eased to 0.25 -> x=2.5.
    assert node(kiln, "Box")["t"][0] == pytest.approx(2.5, abs=1e-3)


def test_motion_path_refuses_bad_input(kiln):
    box(kiln)
    with pytest.raises(OpFailed, match="at least two"):
        kiln.op({"op": "motion_path", "target": "Box", "name": "p",
                 "waypoints": [[0, 0, 0]]})
    with pytest.raises(OpFailed, match="duplicates"):
        kiln.op({"op": "motion_path", "target": "Box", "name": "p",
                 "waypoints": [[0, 0, 0], [0, 0, 0]]})
    with pytest.raises(OpFailed, match="no node"):
        kiln.op({"op": "motion_path", "target": "Ghost", "name": "p",
                 "waypoints": [[0, 0, 0], [1, 0, 0]]})


def test_motion_path_on_rig_root_bone(kiln):
    kiln.op({"op": "rig_family", "family": "biped"})
    r = kiln.op({"op": "motion_path", "target": "Hips", "name": "walk_to",
                 "frames": 25,
                 "waypoints": [[0, 0.95, 0], [0, 0.95, 3]]})["data"]
    assert r["path_length"] == pytest.approx(3.0, abs=1e-3)
    kiln.op({"op": "set_frame", "frame": 25})
    hips = node(kiln, "Hips")
    # pose_loc is the offset from rest: rest z=0, so pose z = 3.
    assert hips["pose_loc"][2] == pytest.approx(3.0, abs=1e-3)


# -- persistence + loss honesty ------------------------------------------


def test_p6_state_survives_scene_save_and_reload(kiln, tmp_path):
    two_boxes(kiln)
    kiln.op({"op": "clip_create", "name": "rise"})
    kiln.op({"op": "key", "target": "Driver", "frame": 1,
             "translation": [0, 0, 0], "ease": "sine_inout"})
    kiln.op({"op": "key", "target": "Driver", "frame": 11,
             "translation": [0, 10, 0]})
    kiln.op({"op": "driver_add", "name": "follow", "source": "Driver",
             "source_axis": "y", "target": "Driven", "target_axis": "y",
             "scale": 0.5})
    kiln.op({"op": "nla_add", "name": "s", "clip": "rise", "start": 1,
             "weight": 0.5})
    scene = tmp_path / "scene.json"
    kiln.save(str(scene))
    kiln.op({"op": "new"})
    kiln.open(str(scene))
    assert kiln.op({"op": "driver_report"})["data"]["count"] == 1
    assert kiln.op({"op": "nla_report"})["data"]["count"] == 1
    rep = kiln.op({"op": "curve_report", "clip": "rise"})["data"]
    assert rep["tracks"][0]["keys"][0]["ease"] == "sine_inout"
    kiln.op({"op": "set_frame", "frame": 11})
    # NLA half-weight over the active clip: lerp(10, 10, 0.5) = 10;
    # driver halves it onto Driven.
    assert ty(kiln, "Driver") == pytest.approx(10.0)
    assert ty(kiln, "Driven") == pytest.approx(5.0)


def test_loss_prediction_names_easing_drivers_nla(kiln):
    two_boxes(kiln)
    kiln.op({"op": "clip_create", "name": "rise"})
    kiln.op({"op": "key", "target": "Driver", "frame": 1,
             "translation": [0, 0, 0], "ease": "cubic_out"})
    kiln.op({"op": "key", "target": "Driver", "frame": 11,
             "translation": [0, 10, 0]})
    kiln.op({"op": "driver_add", "name": "d", "source": "Driver",
             "target": "Driven", "target_axis": "y"})
    kiln.op({"op": "nla_add", "name": "s", "clip": "rise", "start": 1})
    r = kiln.op({"op": "interop_lossy_predict", "format": "glb"})["data"]
    items = {row["item"] for row in r["lost"]}
    assert "keyframe easing" in items
    assert "drivers" in items
    assert "NLA strips" in items
