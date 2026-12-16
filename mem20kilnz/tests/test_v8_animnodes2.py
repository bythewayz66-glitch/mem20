"""v8 slice 8 — animation + node graphs round 2.

Second pass over the re-audit remainder in these domains
(animation 6: graph.sound_to_samples, graph.fmodifier_copy,
nla.actionclip_add, anim.channels_bake, anim.channels_ungroup,
anim.replace_action; node graphs 6: add_simulation/repeat/
closure/zone, add_collection, read_viewlayers), inspected against
the v7 slice 10/11 surfaces. Struck (TODO.md): zone placement
verbs (no zone state to audit), add_collection/add_zone/
read_viewlayers as verbs, channels_ungroup (no channel-group
state), fmodifier_copy (no modifier state; drivers are the
expression layer), sound_to_samples (envelope/audio already),
actionclip_add (nla_add exists). The territories deepen as
measured instruments: bake deviation + adaptive bake to a declared
tolerance, clip reference audit/replace, track overshoot, NLA
blend sampling, driver sensitivity, clip time reversal; graph
output sensitivity, equivalence, determinism, scene-reference
audit, group instance census, shader equivalence/sensitivity.
15 new own-design ops: 1511 -> 1526, AI-only 1241 -> 1256.

Acceptance: planted cubic-ease curve has large endpoint-only bake
deviation and ~0 at step 1, adaptive bake lands inside its
tolerance with fewer keys than per-frame; back_out ease overshoot
is named with its segment; unreferenced/dangling clips named and
strip references swapped with counts; NLA fade influences and
blended values match hand-computed lerps; a scale-0 driver is dead
and a clamped driver saturates; reversed clip deviation ~0
including a step segment; graph param sensitivity moves volume by
the planted amount and an unused param is inert; equivalent graphs
measure 0 Hausdorff, a bigger cube does not; determinism hash is
stable; missing scene_mesh/texture/group targets named; instance
census counts users and depth; shader diffs name the planted field
and a dead literal is inert. Refusals by name throughout.
"""

from __future__ import annotations

import pytest

from mem20kilnz.errors import OpFailed

OPS = (
    "clip_bake_deviation_report", "clip_adaptive_bake_solve",
    "clip_reference_audit", "clip_reference_replace_solve",
    "track_overshoot_report", "nla_blend_sample_report",
    "driver_sensitivity_report", "clip_time_reverse_solve",
    "graph_output_sensitivity_report", "graph_equivalence_report",
    "graph_determinism_report", "graph_scene_reference_audit",
    "graph_instance_census_report", "shader_equivalence_report",
    "shader_sensitivity_report",
)


def op(kiln, payload):
    return kiln.op(payload)["data"]


def _node(kiln, name):
    kiln.op({"op": "create", "primitive": "cube", "name": name,
             "size": [0.2, 0.2, 0.2]})


def _clip(kiln, name, target, keys):
    """keys: list of (frame, y) or (frame, y, extra-dict)."""
    kiln.op({"op": "clip_create", "name": name, "fps": 24})
    for entry in keys:
        frame, y = entry[0], entry[1]
        extra = entry[2] if len(entry) > 2 else {}
        kiln.op({"op": "key", "target": target, "frame": frame,
                 "translation": [0, y, 0], **extra})


def test_op_surface(kiln):
    assert kiln.ping()["ops"] == 1526
    names = kiln.op_names()
    for name in OPS:
        assert name in names


def test_bake_deviation_and_adaptive_solve(kiln):
    kiln.reset()
    _node(kiln, "Box")
    _clip(kiln, "Rise", "Box",
          [(1, 0.0, {"ease": "cubic_in"}), (21, 2.0)])
    coarse = op(kiln, {"op": "clip_bake_deviation_report",
                       "clip": "Rise", "step": 20})
    # Endpoint-only linear reconstruction of a cubic ease misses by
    # a wide, measured margin; per-frame bake is exact.
    assert coarse["max_deviation"] > 0.2
    assert coarse["tracks"][0]["bake_keys"] == 2
    fine = op(kiln, {"op": "clip_bake_deviation_report",
                     "clip": "Rise", "step": 1})
    assert fine["max_deviation"] == pytest.approx(0.0, abs=1e-9)

    baked = op(kiln, {"op": "clip_adaptive_bake_solve", "clip": "Rise",
                      "into": "RiseBaked", "tolerance": 0.01,
                      "uniform_step": 4})
    assert baked["within_tolerance"] is True
    assert baked["max_deviation"] <= 0.01
    assert 2 < baked["keys_after"] < 21  # adaptive, not per-frame
    assert baked["uniform_max_deviation"] > baked["max_deviation"]
    # The baked clip really exists and deviates as reported.
    check = op(kiln, {"op": "clip_bake_deviation_report",
                      "clip": "RiseBaked", "step": 1})
    assert check["max_deviation"] == pytest.approx(0.0, abs=1e-9)
    census = op(kiln, {"op": "clip_census_report", "clip": "RiseBaked"})
    assert census["keys"] == baked["keys_after"]

    with pytest.raises(OpFailed, match="tolerance must be positive"):
        kiln.op({"op": "clip_adaptive_bake_solve", "clip": "Rise",
                 "tolerance": 0})
    with pytest.raises(OpFailed, match="exists"):
        kiln.op({"op": "clip_adaptive_bake_solve", "clip": "Rise",
                 "into": "RiseBaked"})
    with pytest.raises(OpFailed, match="source clip"):
        kiln.op({"op": "clip_adaptive_bake_solve", "clip": "Rise",
                 "into": "Rise"})
    with pytest.raises(OpFailed, match="step must be"):
        kiln.op({"op": "clip_bake_deviation_report", "clip": "Rise",
                 "step": 0})


def test_reference_audit_and_replace(kiln):
    kiln.reset()
    _node(kiln, "Box")
    _clip(kiln, "Base", "Box", [(1, 0.0), (11, 0.0)])
    _clip(kiln, "Wave", "Box", [(1, 1.0), (11, 1.0)])
    _clip(kiln, "Orphan", "Box", [(1, 2.0), (11, 2.0)])
    _clip(kiln, "Fallback", "Box", [(1, 3.0), (11, 3.0)])
    kiln.op({"op": "clip_set", "name": "Base"})
    kiln.op({"op": "nla_add", "name": "w1", "clip": "Wave", "start": 1})
    kiln.op({"op": "nla_add", "name": "w2", "clip": "Wave", "start": 5})
    kiln.op({"op": "nla_add", "name": "ghost", "clip": "Fallback",
             "start": 1})
    kiln.op({"op": "clip_delete", "name": "Fallback"})
    # Re-create the replacement target after planting the dangling strip.
    _clip(kiln, "Fallback", "Box", [(1, 3.0), (11, 3.0)])
    kiln.op({"op": "clip_set", "name": "Base"})

    audit = op(kiln, {"op": "clip_reference_audit"})
    rows = {r["clip"]: r for r in audit["clips"]}
    assert rows["Wave"]["user_count"] == 2
    assert rows["Base"]["active"] is True
    assert "Orphan" in audit["unreferenced_clips"]
    assert audit["active_clip"] == "Base"

    swapped = op(kiln, {"op": "clip_reference_replace_solve",
                        "from": "Wave", "to": "Fallback"})
    assert swapped["strips_replaced"] == 2
    assert set(swapped["replaced_strips"]) == {"w1", "w2"}
    audit2 = op(kiln, {"op": "clip_reference_audit"})
    rows2 = {r["clip"]: r for r in audit2["clips"]}
    assert rows2["Fallback"]["user_count"] == 3
    assert "Wave" in audit2["unreferenced_clips"]

    with pytest.raises(OpFailed, match="no clip named 'Nope'"):
        kiln.op({"op": "clip_reference_replace_solve",
                 "from": "Wave", "to": "Nope"})
    with pytest.raises(OpFailed, match="same clip"):
        kiln.op({"op": "clip_reference_replace_solve",
                 "from": "Wave", "to": "Wave"})
    with pytest.raises(OpFailed, match="no NLA strip references"):
        kiln.op({"op": "clip_reference_replace_solve",
                 "from": "Orphan", "to": "Fallback"})


def test_track_overshoot_named(kiln):
    kiln.reset()
    _node(kiln, "Box")
    # back_out ease overshoots past its end value by design.
    _clip(kiln, "Pop", "Box",
          [(1, 0.0, {"ease": "back_out"}), (21, 1.0)])
    rep = op(kiln, {"op": "track_overshoot_report", "clip": "Pop"})
    assert rep["max_overshoot"] > 0.05
    assert rep["overshoot_segment_count"] == 1
    seg = rep["overshoot_segments"][0]
    assert seg["ease"] == "back_out" and seg["axis"] == 1
    assert rep["tracks"][0]["sampled_max"][1] > 1.05
    assert rep["tracks"][0]["key_max"][1] == pytest.approx(1.0)
    # A plain linear track cannot overshoot.
    _clip(kiln, "Plain", "Box", [(1, 0.0), (21, 1.0)])
    plain = op(kiln, {"op": "track_overshoot_report", "clip": "Plain"})
    assert plain["max_overshoot"] == pytest.approx(0.0, abs=1e-9)
    assert plain["overshoot_segment_count"] == 0


def test_nla_blend_sample_measured(kiln):
    kiln.reset()
    _node(kiln, "Box")
    _clip(kiln, "Base", "Box", [(1, 0.0), (21, 0.0)])
    _clip(kiln, "Lift", "Box", [(1, 10.0), (21, 10.0)])
    kiln.op({"op": "clip_set", "name": "Base"})
    kiln.op({"op": "nla_add", "name": "s", "clip": "Lift", "start": 1,
             "weight": 1.0, "fade_in": 10, "fade_out": 10})
    rep = op(kiln, {"op": "nla_blend_sample_report",
                    "start": 1, "end": 21})
    by_frame = {r["frame"]: r for r in rep["frames"]}
    # Frame 6: fade_in offset 5/10 -> influence 0.5, blend y = 5.
    assert by_frame[6]["influences"]["s"] == pytest.approx(0.5)
    blended6 = by_frame[6]["blended"][0]["location"][1]
    assert blended6 == pytest.approx(5.0)
    assert by_frame[11]["influences"]["s"] == pytest.approx(1.0)
    assert by_frame[11]["blended"][0]["location"][1] == pytest.approx(10.0)
    strip = rep["strips"][0]
    assert strip["max_influence"] == pytest.approx(1.0)
    assert strip["active_frames"] >= 19
    with pytest.raises(OpFailed, match="511"):
        kiln.op({"op": "nla_blend_sample_report", "start": 1, "end": 900})


def test_driver_sensitivity_dead_and_saturated(kiln):
    kiln.reset()
    _node(kiln, "Wheel")
    _node(kiln, "Axle")
    _node(kiln, "Idle")
    _clip(kiln, "Spin", "Wheel", [(1, 0.0), (21, 20.0)])
    kiln.op({"op": "driver_add", "name": "gear", "source": "Wheel",
             "source_axis": "y", "target": "Axle", "target_axis": "y",
             "scale": 2.0, "min_value": -5, "max_value": 5})
    kiln.op({"op": "driver_add", "name": "dead", "source": "Wheel",
             "source_axis": "y", "target": "Idle", "target_axis": "y",
             "scale": 0.0})
    rep = op(kiln, {"op": "driver_sensitivity_report",
                    "delta": 0.1, "start": 1, "end": 21})
    rows = {r["name"]: r for r in rep["drivers"]}
    # gear: gain 2 until the clamp at 5 saturates (source y > 2.5).
    assert rows["gear"]["max_abs_gain"] == pytest.approx(2.0, abs=1e-9)
    assert rows["gear"]["clamp_saturated_frac"] > 0.5
    assert rows["gear"]["dead"] is False
    assert rows["dead"]["dead"] is True
    assert rep["dead_drivers"] == ["dead"]
    with pytest.raises(OpFailed, match="delta must be positive"):
        kiln.op({"op": "driver_sensitivity_report", "delta": 0})
    with pytest.raises(OpFailed, match="no driver named 'nope'"):
        kiln.op({"op": "driver_sensitivity_report", "driver": "nope"})


def test_clip_time_reverse_measured(kiln):
    kiln.reset()
    _node(kiln, "Box")
    _clip(kiln, "Move", "Box",
          [(1, 0.0, {"ease": "cubic_in"}),
           (11, 2.0, {"interp": "step"}),
           (21, 5.0)])
    rev = op(kiln, {"op": "clip_time_reverse_solve", "clip": "Move",
                    "into": "MoveRev"})
    assert rev["max_deviation"] < 1e-5
    assert rev["step_keys_inserted"] == 1
    assert rev["keys_after"] == rev["keys_before"] + 1
    # Reversing the reversal returns to the original motion.
    back = op(kiln, {"op": "clip_time_reverse_solve", "clip": "MoveRev",
                     "into": "MoveBack"})
    assert back["max_deviation"] < 1e-5
    dev = op(kiln, {"op": "clip_bake_deviation_report",
                    "clip": "MoveBack", "step": 1})
    assert dev["max_deviation"] == pytest.approx(0.0, abs=1e-9)
    with pytest.raises(OpFailed, match="exists"):
        kiln.op({"op": "clip_time_reverse_solve", "clip": "Move",
                 "into": "MoveRev"})


# -- node graphs ------------------------------------------------------


def _graph(kiln, name):
    kiln.op({"op": "graph_create", "name": name})


def _gnode(kiln, g, ntype, name, **kw):
    kiln.op({"op": "graph_node", "graph": g, "type": ntype,
             "name": name, **kw})


def _gset(kiln, g, node, socket, value):
    kiln.op({"op": "graph_set", "graph": g, "node": node,
             "socket": socket, "value": value})


def _glink(kiln, g, to, socket, frm):
    kiln.op({"op": "graph_link", "graph": g, "node": to,
             "socket": socket, "from": frm})


def _cube_graph(kiln, g, size=2.0):
    _graph(kiln, g)
    _gnode(kiln, g, "primitive", "A")
    _gset(kiln, g, "A", "size", [size, size, size])
    _gnode(kiln, g, "output", "o")
    _glink(kiln, g, "o", "mesh", "A")


def _parts(kiln):
    """Array of cubes; exposed count (live) + unused param (inert)."""
    _graph(kiln, "parts")
    _gnode(kiln, "parts", "primitive", "A")
    _gset(kiln, "parts", "A", "size", [2, 2, 2])
    _gnode(kiln, "parts", "op", "arr")
    _gset(kiln, "parts", "arr", "op", "array")
    _gset(kiln, "parts", "arr", "offset", [3, 0, 0])
    _glink(kiln, "parts", "arr", "mesh", "A")
    _gnode(kiln, "parts", "primitive", "Dead")
    _gnode(kiln, "parts", "output", "o")
    _glink(kiln, "parts", "o", "mesh", "arr")
    kiln.op({"op": "graph_param", "graph": "parts", "name": "count",
             "node": "arr", "socket": "count", "value": 3})
    kiln.op({"op": "graph_param", "graph": "parts", "name": "dead_size",
             "node": "Dead", "socket": "size", "value": [1, 1, 1]})


def test_graph_sensitivity_equivalence_determinism(kiln):
    kiln.reset()
    _parts(kiln)
    sens = op(kiln, {"op": "graph_output_sensitivity_report",
                     "graph": "parts", "delta": 1})
    rows = {r["param"]: r for r in sens["probes"] if r["axis"] < 0}
    # count 3 -> 4/2 cubes of volume 8: gain exactly 8 per unit.
    assert rows["count"]["volume_gain_per_unit"] == pytest.approx(8.0)
    assert rows["count"]["inert"] is False
    assert "dead_size[0]" in sens["inert_params"]
    assert sens["baseline"]["volume"] == pytest.approx(24.0)
    # Sensitivity is read-only.
    cost = op(kiln, {"op": "graph_cost_report", "graph": "parts"})
    assert cost["output_volume"] == pytest.approx(24.0)

    _cube_graph(kiln, "cube_a", 2.0)
    _cube_graph(kiln, "cube_b", 2.0)
    _cube_graph(kiln, "cube_big", 3.0)
    eq = op(kiln, {"op": "graph_equivalence_report",
                   "graph": "cube_a", "other": "cube_b"})
    assert eq["equivalent"] is True
    assert eq["sampled_hausdorff"] == pytest.approx(0.0, abs=1e-9)
    assert eq["identical_geometry_hash"] is True
    ne = op(kiln, {"op": "graph_equivalence_report",
                   "graph": "cube_a", "other": "cube_big"})
    assert ne["equivalent"] is False
    assert ne["volume_diff"] == pytest.approx(19.0)  # 27 - 8
    assert ne["sampled_hausdorff"] > 0.4

    det = op(kiln, {"op": "graph_determinism_report",
                    "graph": "parts", "runs": 3})
    assert det["identical"] is True and det["all_evaluated"] is True
    assert len({r["geometry_hash"] for r in det["runs"]}) == 1

    with pytest.raises(OpFailed, match="no numeric parameters"):
        kiln.op({"op": "graph_output_sensitivity_report",
                 "graph": "cube_a"})
    with pytest.raises(OpFailed, match="no graph named 'ghost'"):
        kiln.op({"op": "graph_equivalence_report",
                 "graph": "cube_a", "other": "ghost"})
    with pytest.raises(OpFailed, match="runs must be"):
        kiln.op({"op": "graph_determinism_report", "graph": "parts",
                 "runs": 1})


def test_scene_reference_audit_and_instance_census(kiln):
    kiln.reset()
    _node(kiln, "Box")
    _parts(kiln)
    # main instantiates parts twice; ghost_graph instantiates a
    # missing group and reads a missing scene mesh.
    _graph(kiln, "main")
    _gnode(kiln, "main", "group", "inst1", target="parts")
    _gnode(kiln, "main", "group", "inst2", target="parts")
    _gnode(kiln, "main", "join", "J")
    _glink(kiln, "main", "J", "a", "inst1")
    _glink(kiln, "main", "J", "b", "inst2")
    _gnode(kiln, "main", "output", "o")
    _glink(kiln, "main", "o", "mesh", "J")
    _graph(kiln, "ghost_graph")
    _gnode(kiln, "ghost_graph", "scene_mesh", "in")
    _gset(kiln, "ghost_graph", "in", "name", "NoSuchMesh")
    _gnode(kiln, "ghost_graph", "output", "o")
    _glink(kiln, "ghost_graph", "o", "mesh", "in")
    # Shader naming a missing texture.
    kiln.op({"op": "shader_create", "name": "Mat"})
    kiln.op({"op": "shader_node", "graph": "Mat", "type": "texture",
             "name": "Tex"})
    kiln.op({"op": "shader_set", "graph": "Mat", "node": "Tex",
             "socket": "texture", "value": "MissingTex"})
    kiln.op({"op": "shader_node", "graph": "Mat", "type": "output",
             "name": "Out"})
    kiln.op({"op": "shader_link", "graph": "Mat", "node": "Out",
             "socket": "base_color_tex", "from": "Tex"})

    audit = op(kiln, {"op": "graph_scene_reference_audit"})
    missing = {(m["kind"], m["target"]) for m in audit["missing"]}
    assert ("scene_mesh", "NoSuchMesh") in missing
    # The texture reference is on the texture node itself.
    assert any(m["target"] == "MissingTex" for m in audit["missing"])
    assert audit["healthy"] is False
    # Group references to parts resolve.
    group_refs = [r for r in audit["references"]
                  if r["kind"] == "group_target"]
    assert group_refs and all(r["exists"] for r in group_refs)

    census = op(kiln, {"op": "graph_instance_census_report"})
    rows = {r["graph"]: r for r in census["graphs"]}
    assert rows["parts"]["instances_in"] == 2
    assert rows["main"]["instances_out"] == 2
    assert rows["main"]["group_depth"] == 1
    assert "main" in census["unused_as_group"]
    assert "parts" not in census["unused_as_group"]
    assert census["max_group_depth"] == 1


def _shader(kiln, name, roughness):
    kiln.op({"op": "shader_create", "name": name})
    kiln.op({"op": "shader_node", "graph": name, "type": "color",
             "name": "Gold"})
    kiln.op({"op": "shader_set", "graph": name, "node": "Gold",
             "socket": "color", "value": [0.8, 0.6, 0.2]})
    kiln.op({"op": "shader_node", "graph": name, "type": "value",
             "name": "Dead"})
    kiln.op({"op": "shader_set", "graph": name, "node": "Dead",
             "socket": "value", "value": 0.5})
    kiln.op({"op": "shader_node", "graph": name, "type": "output",
             "name": "Out"})
    kiln.op({"op": "shader_link", "graph": name, "node": "Out",
             "socket": "base_color", "from": "Gold"})
    kiln.op({"op": "shader_set", "graph": name, "node": "Out",
             "socket": "roughness", "value": roughness})


def test_shader_equivalence_and_sensitivity(kiln):
    kiln.reset()
    _shader(kiln, "Brass", 0.25)
    _shader(kiln, "BrassCopy", 0.25)
    _shader(kiln, "Rough", 0.75)
    eq = op(kiln, {"op": "shader_equivalence_report",
                   "graph": "Brass", "other": "BrassCopy"})
    assert eq["equivalent"] is True
    assert eq["differing_fields"] == []
    ne = op(kiln, {"op": "shader_equivalence_report",
                   "graph": "Brass", "other": "Rough"})
    assert ne["equivalent"] is False
    assert ne["differing_fields"] == ["roughness"]
    assert ne["field_diffs"]["roughness"] == pytest.approx(0.5)

    sens = op(kiln, {"op": "shader_sensitivity_report",
                     "graph": "Brass", "delta": 0.05})
    rows = {(r["node"], r["socket"]): r for r in sens["probes"]}
    assert rows[("Out", "roughness")]["gain_per_unit"] == \
        pytest.approx(1.0, abs=1e-6)
    assert rows[("Out", "roughness")]["inert"] is False
    # The dead value node's literal moves nothing and is named inert.
    assert "Dead.value" in sens["inert_literals"]
    assert rows[("Dead", "value")]["reachable_from_output"] is False
    with pytest.raises(OpFailed, match="delta must be positive"):
        kiln.op({"op": "shader_sensitivity_report", "graph": "Brass",
                 "delta": -1})
    with pytest.raises(OpFailed, match="no shader graph named 'ghost'"):
        kiln.op({"op": "shader_equivalence_report", "graph": "Brass",
                 "other": "ghost"})


def test_dsl_verbs_reach_round2_ops(kiln):
    kiln.reset()
    _node(kiln, "Box")
    _clip(kiln, "Rise", "Box", [(1, 0.0), (11, 1.0)])
    kiln.command("clip_bake_deviation_report Rise")
    kiln.command("clip_reference_audit")
    kiln.command("track_overshoot_report Rise")
    _cube_graph(kiln, "g")
    kiln.command("graph_determinism_report g")
    kiln.command("graph_instance_census_report")
    kiln.command("graph_scene_reference_audit")
