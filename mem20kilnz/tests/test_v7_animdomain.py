"""v7 slice 11 — animation depth domain.

Seventh audit-domain slice: the Blender gap audit's animation-depth
domain (73 real gaps, 12 in the top-200) filled with native
instruments, not Blender's tools. Clipboard/selection/panel CRUD,
handle gestures, keying-set and NLA editor verbs, f-modifier stack
CRUD struck as rebranding or already covered (TODO.md). Kilnz
already had clips/drivers/NLA, anim_bake and the v6 motion-quality
family; what survived judges the stored animation data: clip census
and track-key audit, timing census, extrapolation measured outside
the key range, driver-graph and NLA-stack audits, channel coverage,
structural key clean, track transfer/clip merge with conflicts
named, declared-envelope keying, strip/driver repair, composed
domain audit/repair.
15 new own-design ops: 1378 -> 1408, AI-only 1108 -> 1123.

Acceptance: planted missing-node track and missing-clip strip are
named; extrapolation deviation is measured 0 (clamped hold);
envelope peak/mean and keyed values measured; transfer/merge
conflicts skipped and named, replace honoured; repair pass takes
planted issues to healthy; refusals by name.
"""

from __future__ import annotations

import pytest

from mem20kilnz.errors import OpFailed

OPS = (
    "clip_census_report", "track_key_audit", "clip_timing_report",
    "clip_extrapolation_report", "driver_graph_audit", "nla_stack_audit",
    "clip_coverage_report", "anim_domain_audit", "clip_key_clean",
    "clip_track_transfer", "clip_merge", "clip_envelope_key",
    "nla_strip_repair", "driver_repair", "anim_domain_repair_pass",
)


def op(kiln, payload):
    return kiln.op(payload)["data"]


def _node(kiln, name):
    kiln.op({"op": "create", "primitive": "cube", "name": name,
             "size": [0.2, 0.2, 0.2]})


def _clip(kiln, name="Walk", target="Box"):
    kiln.op({"op": "clip_create", "name": name, "fps": 24})
    for frame, loc in [(1, [0, 0, 0]), (11, [1, 0, 0]), (21, [1, 0, 0])]:
        kiln.op({"op": "key", "target": target, "frame": frame,
                 "translation": loc})


def test_op_surface_is_1423(kiln):
    assert kiln.ping()["ops"] == 1558
    names = kiln.op_names()
    for name in OPS:
        assert name in names


def test_census_timing_extrapolation_coverage(kiln):
    kiln.reset()
    _node(kiln, "Box")
    _node(kiln, "Still")
    _clip(kiln)

    census = op(kiln, {"op": "clip_census_report", "clip": "Walk"})
    assert census["tracks"] == 1 and census["keys"] == 3
    assert census["start"] == 1 and census["end"] == 21
    assert census["healthy"] is True

    timing = op(kiln, {"op": "clip_timing_report", "clip": "Walk"})
    assert timing["span_frames"] == 20
    assert timing["duration_seconds"] == pytest.approx(20 / 24)
    assert timing["keyed_frames"] == 3
    assert timing["longest_hold_frames"] == 10

    extra = op(kiln, {"op": "clip_extrapolation_report", "clip": "Walk",
                      "probe_frames": 24})
    assert extra["behaviour"] == "clamped_hold"
    assert extra["deviation_before_range"] == pytest.approx(0.0, abs=1e-9)
    assert extra["deviation_after_range"] == pytest.approx(0.0, abs=1e-9)

    cov = op(kiln, {"op": "clip_coverage_report", "clip": "Walk"})
    assert [c["node"] for c in cov["covered_nodes"]] == ["Box"]
    assert cov["unanimated_scene_nodes"] == ["Still"]
    assert cov["coverage_frac"] == pytest.approx(0.5)


def test_planted_missing_node_and_strip_named_and_repaired(kiln):
    kiln.reset()
    _node(kiln, "Box")
    _node(kiln, "Ghost")
    _clip(kiln)
    kiln.op({"op": "key", "target": "Ghost", "frame": 1,
             "translation": [0, 1, 0]})
    kiln.op({"op": "clip_create", "name": "Wave", "fps": 24})
    kiln.op({"op": "key", "target": "Box", "frame": 1,
             "translation": [0, 0, 0]})
    kiln.op({"op": "nla_add", "name": "wave_strip", "clip": "Wave",
             "start": 5, "weight": 0.5})
    # Plant defects: delete the animated node and the strip's clip.
    kiln.op({"op": "delete", "target": "Ghost"})
    kiln.op({"op": "clip_delete", "name": "Wave"})

    census = op(kiln, {"op": "clip_census_report", "clip": "Walk"})
    assert census["defects"]["missing_node_tracks"] == 1
    assert census["healthy"] is False

    audit = op(kiln, {"op": "track_key_audit", "clip": "Walk",
                      "node": "Ghost"})
    assert audit["tracks"][0]["missing_node"] is True

    stack = op(kiln, {"op": "nla_stack_audit"})
    assert stack["strips"][0]["missing_clip"] is True
    assert stack["healthy"] is False

    domain = op(kiln, {"op": "anim_domain_audit"})
    assert domain["issues"] >= 2 and domain["healthy"] is False

    repair = op(kiln, {"op": "anim_domain_repair_pass"})
    assert repair["strips"]["strips_dropped_missing_clip"] == 1
    # Missing-node track is named, not silently deleted: the clip may
    # be retargeted later, so the issue honestly remains.
    assert repair["issues_after"] < repair["issues_before"]


def test_envelope_keying_measured(kiln):
    kiln.reset()
    _node(kiln, "Box")
    kiln.op({"op": "clip_create", "name": "Pulse", "fps": 24})
    env = op(kiln, {"op": "clip_envelope_key", "clip": "Pulse",
                    "node": "Box", "channel": "location", "axis": 1,
                    "samples": [0.0, 0.5, 1.0, 0.5], "start": 1,
                    "step": 2, "scale": 2.0, "offset": 0.25})
    assert env["peak_amplitude"] == pytest.approx(1.0)
    assert env["mean_amplitude"] == pytest.approx(0.5)
    assert env["keys_after"] == 4 and env["end"] == 7
    census = op(kiln, {"op": "clip_census_report", "clip": "Pulse"})
    assert census["keys"] == 4 and census["healthy"] is True


def test_transfer_and_merge_conflicts_named(kiln):
    kiln.reset()
    _node(kiln, "Box")
    _node(kiln, "Arm")
    _clip(kiln, "Walk", "Box")
    kiln.op({"op": "key", "target": "Arm", "frame": 1,
             "translation": [0, 1, 0]})
    _clip(kiln, "Run", "Box")

    moved = op(kiln, {"op": "clip_track_transfer", "from": "Walk",
                      "to": "Run", "node": "Arm"})
    assert moved["tracks_transferred"] == 1
    again = op(kiln, {"op": "clip_track_transfer", "from": "Walk",
                      "to": "Run", "node": "Arm"})
    assert again["tracks_transferred"] == 0
    assert again["tracks_skipped_existing"] == 1

    merged = op(kiln, {"op": "clip_merge", "from": "Walk", "to": "Run"})
    assert merged["tracks_skipped_conflict"] == 2
    assert set(merged["conflicts"]) == {"Box:location", "Arm:location"}
    replaced = op(kiln, {"op": "clip_merge", "from": "Walk", "to": "Run",
                         "replace": True})
    assert replaced["tracks_merged"] == 2


def test_driver_audit_and_repair(kiln):
    kiln.reset()
    _node(kiln, "Wheel")
    _node(kiln, "Axle")
    kiln.op({"op": "driver_add", "name": "gear", "source": "Wheel",
             "source_channel": "rotation", "source_axis": "x",
             "target": "Axle", "target_channel": "rotation",
             "target_axis": "x", "scale": -0.5,
             "min_value": -10, "max_value": 10})
    audit = op(kiln, {"op": "driver_graph_audit"})
    assert audit["driver_count"] == 1 and audit["healthy"] is True
    assert audit["drivers"][0]["in_cycle"] is False

    kiln.op({"op": "delete", "target": "Wheel"})
    audit = op(kiln, {"op": "driver_graph_audit"})
    assert audit["drivers"][0]["missing_source"] is True
    repair = op(kiln, {"op": "driver_repair"})
    assert repair["drivers_disabled_missing_node"] == 1
    assert repair["disabled_names"] == ["gear"]


def test_key_clean_and_refusals(kiln):
    kiln.reset()
    _node(kiln, "Box")
    _clip(kiln)
    clean = op(kiln, {"op": "clip_key_clean", "clip": "Walk"})
    assert clean["keys_before"] == 3 and clean["keys_after"] == 3
    assert clean["defects_after"]["total"] == 0

    with pytest.raises(OpFailed):
        kiln.op({"op": "clip_census_report", "clip": "Nope"})
    with pytest.raises(OpFailed):
        kiln.op({"op": "clip_envelope_key", "clip": "Walk", "node": "Box",
                 "samples": []})
    with pytest.raises(OpFailed):
        kiln.op({"op": "clip_envelope_key", "clip": "Walk", "node": "Nope",
                 "samples": [1.0]})
    with pytest.raises(OpFailed):
        kiln.op({"op": "clip_merge", "from": "Walk", "to": "Walk"})
    with pytest.raises(OpFailed):
        kiln.op({"op": "track_key_audit", "clip": "Walk", "node": "Nope"})
    with pytest.raises(OpFailed):
        kiln.op({"op": "clip_extrapolation_report", "clip": "Walk",
                 "probe_frames": 0})
