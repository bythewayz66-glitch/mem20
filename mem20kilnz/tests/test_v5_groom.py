"""v5 slice 14 — hair, fur & grooming intelligence.

28 new own-design ops: 864 -> 892, AI-only 594 -> 622 of 1,000.
Groom fields bind hair direction/length/density to parts (presets
short/long coat, mane, crest, feather fringe, undercoat); coverage,
contour flow alignment, density variance, bald spots and direction
breaks are measured and named; matted/wet/wind states are measured
parameters; shell/fin fur geometry is baked with alpha falloff and
silhouette softness measured against the smooth control (0).

Acceptance: a creature coat + mane where a planted bald spot,
density variance and direction offset are caught by name by
groom_gate, groom_repair_pass restores coverage/alignment and
zeroes the variance, and fur_shell_bake expands the silhouette by
a measured amount.
"""

from __future__ import annotations

import pytest

from mem20kilnz.errors import OpFailed

GROOM_OPS = (
    "groom_field_list", "groom_field_inspect", "groom_coverage_report",
    "groom_flow_report", "groom_density_report", "groom_bald_report",
    "groom_direction_break_report", "groom_state_report",
    "groom_silhouette_report", "groom_shell_report", "groom_compare",
    "groom_audit", "groom_gate",
    "groom_field_create", "groom_field_remove", "groom_field_set",
    "groom_target_set", "groom_preset_apply", "groom_state_apply",
    "groom_flow_align", "groom_density_equalize", "groom_bald_repair",
    "groom_length_set", "groom_blend", "groom_copy", "fur_shell_bake",
    "fur_fin_bake", "groom_repair_pass",
)


def _creature(kiln):
    kiln.reset()
    kiln.op({"op": "create", "primitive": "sphere", "name": "Body",
             "size": [2.2, 1.6, 1.4], "translation": [0, 1.6, 0]})
    kiln.op({"op": "create", "primitive": "cylinder", "name": "Neck",
             "size": [0.45, 2.4, 0.45], "translation": [1.1, 3.0, 0],
             "rotation": [0, 0, -25]})
    kiln.op({"op": "create", "primitive": "sphere", "name": "Head",
             "size": [0.7, 0.55, 0.5], "translation": [1.7, 4.2, 0]})


def test_op_surface_is_954(kiln):
    assert kiln.ping()["ops"] == 1596
    names = kiln.op_names()
    for name in GROOM_OPS:
        assert name in names


def test_acceptance_coat_mane_bald_repair_and_shell(kiln):
    _creature(kiln)
    coat = kiln.op({"op": "groom_preset_apply", "name": "Coat",
                    "preset": "short_coat",
                    "targets": ["Body", "Neck", "Head"]})["data"]
    assert coat["stats"]["coverage_mean"] > 0.7
    assert coat["stats"]["alignment_mean"] > 0.85
    mane = kiln.op({"op": "groom_preset_apply", "name": "Mane",
                    "preset": "mane",
                    "targets": ["Neck", "Head"]})["data"]
    # Mane strands are much longer than the short coat.
    assert mane["stats"]["length_mean_world"] > \
        coat["stats"]["length_mean_world"] * 3

    # Plant defects: bald spot on Body, thin Head, twisted Neck flow.
    kiln.op({"op": "groom_target_set", "field": "Coat", "target": "Body",
             "bald_radius_deg": 50, "bald_center": [0, 1, 0]})
    kiln.op({"op": "groom_target_set", "field": "Coat", "target": "Head",
             "density_factor": 0.35})
    kiln.op({"op": "groom_target_set", "field": "Coat", "target": "Neck",
             "direction_offset_deg": 65})

    bald = kiln.op({"op": "groom_bald_report", "field": "Coat"})["data"]
    assert bald["bald_spot_count"] == 1
    spot = bald["bald_spots"][0]
    assert spot["target"] == "Body"
    assert spot["bald_fraction"] > 0.05
    assert spot["over_threshold"] is True

    gate = kiln.op({"op": "groom_gate", "field": "Coat"})["data"]
    assert gate["pass"] is False
    defects = {(f["defect"], f.get("target")) for f in gate["findings"]}
    assert ("bald_spot", "Body") in defects
    assert ("density_variance", None) in defects
    assert ("direction_break", "Neck") in defects

    before_cov = gate["stats"]["coverage_mean"]
    before_ali = gate["stats"]["alignment_mean"]
    repair = kiln.op({"op": "groom_repair_pass", "field": "Coat"})["data"]
    assert repair["after"]["coverage_mean"] > before_cov
    assert repair["after"]["alignment_mean"] > before_ali
    assert repair["after"]["density_cv"] < 0.01
    assert repair["after"]["bald_max_fraction"] == 0
    assert repair["findings_after"] == []

    gate2 = kiln.op({"op": "groom_gate", "field": "Coat"})["data"]
    assert gate2["pass"] is True

    # Shell bake: real geometry, measured silhouette expansion.
    shell = kiln.op({"op": "fur_shell_bake", "field": "Mane",
                     "layers": 4})["data"]
    assert shell["shell_nodes"] == 8  # 2 targets x 4 layers
    assert shell["faces"] > 0
    assert shell["max_bbox_expansion_world"] > 0.05
    sil = kiln.op({"op": "groom_silhouette_report",
                   "field": "Mane"})["data"]
    assert sil["smooth_control_softness"] == 0
    assert sil["silhouette_softness_predicted"] > 0.05
    assert sil["softness_gain_vs_smooth"] == \
        sil["silhouette_softness_predicted"]
    assert sil["shell_measured_expansion_world"] > 0.05

    fins = kiln.op({"op": "fur_fin_bake", "field": "Coat",
                    "max_fins": 500})["data"]
    assert fins["fins"] > 0
    assert fins["fin_nodes"] == 3


def test_states_are_measured_parameters(kiln):
    _creature(kiln)
    kiln.op({"op": "groom_preset_apply", "name": "Coat",
             "preset": "long_coat", "targets": ["Body", "Head"]})
    dry = kiln.op({"op": "groom_coverage_report", "field": "Coat"})["data"]
    wet = kiln.op({"op": "groom_state_apply", "field": "Coat",
                   "state": "wet", "amount": 1.0})["data"]
    assert wet["density_multiplier"] == pytest.approx(0.70)
    assert wet["length_multiplier"] == pytest.approx(1.15)
    assert wet["darken_fraction"] == pytest.approx(0.45)
    assert wet["after"]["coverage_mean"] < dry["stats"]["coverage_mean"]
    assert wet["after"]["length_mean_world"] > \
        dry["stats"]["length_mean_world"]

    wind = kiln.op({"op": "groom_state_apply", "field": "Coat",
                    "state": "wind", "amount": 1.0,
                    "wind_dir": [1, 0, 0]})["data"]
    # Wind bends hair off contour: alignment drops measurably.
    assert wind["after"]["alignment_mean"] < \
        dry["stats"]["alignment_mean"]
    report = kiln.op({"op": "groom_state_report", "field": "Coat"})["data"]
    assert report["state"] == "wind"
    assert report["wind_dir"] == [1, 0, 0]


def test_blend_copy_compare_and_refusals(kiln):
    _creature(kiln)
    kiln.op({"op": "groom_preset_apply", "name": "Short",
             "preset": "short_coat", "targets": ["Body"]})
    kiln.op({"op": "groom_preset_apply", "name": "Mane",
             "preset": "mane", "targets": ["Body"]})
    blend = kiln.op({"op": "groom_blend", "a": "Short", "b": "Mane",
                     "t": 0.5, "to": "Mid"})["data"]
    mid_len = blend["field"]["length_world"]
    assert 0.04 < mid_len < 0.28
    kiln.op({"op": "groom_copy", "from": "Mid", "to": "MidCopy"})
    cmp_ = kiln.op({"op": "groom_compare", "a": "Short",
                    "b": "Mane"})["data"]
    assert cmp_["delta"]["length_mean_world"] > 0
    listed = kiln.op({"op": "groom_field_list"})["data"]
    assert listed["count"] == 4

    with pytest.raises(OpFailed, match="unknown preset"):
        kiln.op({"op": "groom_preset_apply", "name": "X",
                 "preset": "mohawk", "targets": ["Body"]})
    with pytest.raises(OpFailed, match="no node named"):
        kiln.op({"op": "groom_preset_apply", "name": "Y",
                 "preset": "mane", "targets": ["Tail"]})
    with pytest.raises(OpFailed, match="density must be"):
        kiln.op({"op": "groom_field_create", "name": "Z",
                 "density": 2.0, "targets": ["Body"]})
    with pytest.raises(OpFailed, match="already exists"):
        kiln.op({"op": "groom_copy", "from": "Mid", "to": "MidCopy"})
    with pytest.raises(OpFailed, match="no groom field"):
        kiln.op({"op": "groom_gate", "field": "Nope"})

    kiln.op({"op": "fur_shell_bake", "field": "Short", "layers": 2})
    with pytest.raises(OpFailed, match="already exists"):
        kiln.op({"op": "fur_shell_bake", "field": "Short", "layers": 2})


def test_save_open_round_trip(kiln, tmp_path):
    _creature(kiln)
    kiln.op({"op": "groom_preset_apply", "name": "Coat",
             "preset": "crest", "targets": ["Body", "Neck"]})
    kiln.op({"op": "groom_target_set", "field": "Coat", "target": "Body",
             "bald_radius_deg": 30, "density_factor": 0.8})
    kiln.op({"op": "groom_state_apply", "field": "Coat",
             "state": "matted", "amount": 0.6})
    before = kiln.op({"op": "groom_field_inspect",
                      "field": "Coat"})["data"]
    path = str(tmp_path / "groom.json")
    kiln.save(path)
    kiln.reset()
    kiln.open(path)
    after = kiln.op({"op": "groom_field_inspect",
                     "field": "Coat"})["data"]
    assert after["field"] == before["field"]
    assert after["stats"]["coverage_mean"] == pytest.approx(
        before["stats"]["coverage_mean"])
