"""v5 slice 7 — surface detail fields.

28 new own-design ops: 668 -> 696, AI-only 398 -> 426 of 1,000.
Lessons: the elephant (wrinkle lives in texture but must follow
contour, not lie flat in UV space) and the giraffe (spot world-scale
must hold across a long neck). Acceptance: a giraffe-style
body/neck/head form whose spot world-scale variance is measurably
reduced by detail_scale_equalize, and a wrinkle field on a bent limb
whose contour alignment is measurably raised by detail_flow_align.
"""

from __future__ import annotations

import pytest

from mem20kilnz.errors import OpFailed

DETAIL_OPS = (
    "detail_field_list", "detail_field_inspect", "detail_density_report",
    "detail_flow_report", "pattern_scale_check", "detail_coverage_report",
    "detail_probe", "surface_relief_measure", "detail_wear_report",
    "detail_seam_report", "detail_kind_report", "detail_compare",
    "detail_audit", "detail_gate", "detail_field_create",
    "detail_field_remove", "detail_field_set", "detail_target_set",
    "detail_scale_set", "detail_scale_equalize", "detail_flow_align",
    "detail_wear_blend", "surface_relief_bake", "detail_texture_bake",
    "detail_preset_apply", "detail_copy", "detail_blend",
    "detail_repair_pass",
)


def _giraffe(kiln):
    kiln.reset()
    kiln.op({"op": "create", "primitive": "sphere", "name": "Body",
             "size": [2.2, 1.6, 1.4], "translation": [0, 1.6, 0]})
    kiln.op({"op": "create", "primitive": "cylinder", "name": "Neck",
             "size": [0.45, 2.4, 0.45], "translation": [1.1, 3.0, 0],
             "rotation": [0, 0, -25]})
    kiln.op({"op": "create", "primitive": "sphere", "name": "Head",
             "size": [0.7, 0.55, 0.5], "translation": [1.7, 4.2, 0]})


def test_op_surface_is_808(kiln):
    assert kiln.ping()["ops"] == 1497
    names = kiln.op_names()
    for name in DETAIL_OPS:
        assert name in names


def test_acceptance_giraffe_spot_scale_equalizes(kiln):
    _giraffe(kiln)
    kiln.op({"op": "detail_preset_apply", "name": "Coat",
             "preset": "giraffe_spots",
             "targets": ["Body", "Neck", "Head"]})
    before = kiln.op({"op": "pattern_scale_check", "field": "Coat"})["data"]
    # UV binding: spot world size varies per part (the giraffe failure).
    assert before["pass"] is False
    assert before["stats"]["scale_cv"] > 0.10
    scales = {t["name"]: t["effective_scale_world"]
              for t in before["targets"]}
    assert scales["Body"] != pytest.approx(scales["Head"], rel=0.05)

    eq = kiln.op({"op": "detail_scale_equalize", "field": "Coat"})["data"]
    assert eq["after"]["scale_cv"] < 0.01
    assert eq["after"]["scale_cv"] < eq["before"]["scale_cv"] / 10

    after = kiln.op({"op": "pattern_scale_check", "field": "Coat"})["data"]
    assert after["pass"] is True
    for t in after["targets"]:
        assert t["effective_scale_world"] == pytest.approx(0.35, rel=0.01)


def test_acceptance_wrinkle_follows_bent_limb(kiln):
    kiln.reset()
    # Bent limb: upper segment vertical, forearm angled 55 degrees.
    kiln.op({"op": "create", "primitive": "cylinder", "name": "Upper",
             "size": [0.5, 1.6, 0.5], "translation": [0, 2.2, 0]})
    kiln.op({"op": "create", "primitive": "cylinder", "name": "Fore",
             "size": [0.42, 1.5, 0.42], "translation": [0.55, 1.05, 0],
             "rotation": [0, 0, 55]})
    # Wrinkle field with fixed-axis direction: bend-blind.
    kiln.op({"op": "detail_field_create", "name": "Skin", "kind": "wrinkle",
             "binding": "uv", "direction": "axis", "axis": "y",
             "scale_world": 0.18, "targets": ["Upper", "Fore"]})
    before = kiln.op({"op": "detail_flow_report", "field": "Skin"})["data"]
    by_name = {t["name"]: t["alignment"] for t in before["targets"]}
    # The angled forearm misaligns against the fixed axis.
    assert by_name["Fore"] < by_name["Upper"]
    assert before["alignment_mean"] < 0.95

    aligned = kiln.op({"op": "detail_flow_align", "field": "Skin"})["data"]
    assert aligned["direction_after"] == "contour"
    assert aligned["binding_after"] == "contour"
    assert aligned["after"]["alignment_mean"] > 0.99
    assert (aligned["after"]["alignment_mean"]
            > aligned["before"]["alignment_mean"] + 0.05)


def test_repair_pass_before_after_and_gate(kiln):
    _giraffe(kiln)
    kiln.op({"op": "detail_preset_apply", "name": "Coat",
             "preset": "giraffe_spots",
             "targets": ["Body", "Neck", "Head"]})
    rep = kiln.op({"op": "detail_repair_pass", "field": "Coat"})["data"]
    assert rep["before"]["scale_cv"] > 0.10
    assert rep["after"]["scale_cv"] < 0.01
    assert rep["after"]["alignment_mean"] > 0.99
    assert rep["actions"]
    gate = kiln.op({"op": "detail_gate", "field": "Coat",
                    "max_cv": 0.1, "min_alignment": 0.9})["data"]
    assert gate["pass"] is True


def test_measurement_family(kiln):
    _giraffe(kiln)
    kiln.op({"op": "detail_preset_apply", "name": "Coat",
             "preset": "giraffe_spots",
             "targets": ["Body", "Neck", "Head"]})
    lst = kiln.op({"op": "detail_field_list"})["data"]
    assert lst["count"] == 1
    insp = kiln.op({"op": "detail_field_inspect", "field": "Coat"})["data"]
    assert insp["field"]["kind"] == "spots"
    assert insp["stats"]["targets_measured"] == 3
    dens = kiln.op({"op": "detail_density_report", "field": "Coat"})["data"]
    assert dens["total_estimated_features"] > 0
    for t in dens["targets"]:
        assert t["uv_density"] > 0
        assert t["features_per_world_unit"] > 0
    cov = kiln.op({"op": "detail_coverage_report", "field": "Coat"})["data"]
    assert 0 < cov["coverage_analytic"] < 1
    assert 0 <= cov["coverage_mean"] <= 1
    probe = kiln.op({"op": "detail_probe", "field": "Coat",
                     "target": "Neck", "u": 0.3, "v": 0.7})["data"]
    assert 0 <= probe["value"] <= 1
    assert probe["effective_scale_world"] > 0
    relief = kiln.op({"op": "surface_relief_measure",
                      "field": "Coat"})["data"]
    assert relief["height_max"] >= relief["height_min"]
    assert relief["relief_range_world"] >= 0
    wear = kiln.op({"op": "detail_wear_report", "field": "Coat"})["data"]
    assert len(wear["targets"]) == 3
    seam = kiln.op({"op": "detail_seam_report", "field": "Coat"})["data"]
    assert len(seam["pairs"]) == 3
    assert 0 <= seam["worst_jump"] <= 1
    kinds = kiln.op({"op": "detail_kind_report"})["data"]
    assert len(kinds["kinds"]) == 6
    for k in kinds["kinds"]:
        assert abs(k["coverage_measured"] - k["coverage_analytic"]) < 0.35
    audit = kiln.op({"op": "detail_audit", "field": "Coat"})["data"]
    # Scale variance + axis misalignment are findings before repair.
    assert audit["finding_count"] >= 1
    assert all("fix_op" in f for f in audit["fields"][0]["findings"])


def test_authoring_family_and_bakes(kiln):
    _giraffe(kiln)
    for part in ("Body", "Neck", "Head"):
        kiln.op({"op": "set_material", "target": part,
                 "albedo": [0.85, 0.7, 0.45]})
    kiln.op({"op": "detail_field_create", "name": "Coat", "kind": "spots",
             "binding": "uv", "scale_world": 0.3, "targets": ["Body"]})
    kiln.op({"op": "detail_target_set", "field": "Coat",
             "targets": ["Neck", "Head"]})
    s = kiln.op({"op": "detail_scale_set", "field": "Coat",
                 "target_scale_world": 0.4})["data"]
    assert s["after"]["scale_mean_world"] == pytest.approx(0.4, rel=0.02)
    kiln.op({"op": "detail_field_set", "field": "Coat",
             "amplitude": 0.9, "contrast": 0.8})
    wb = kiln.op({"op": "detail_wear_blend", "field": "Coat",
                  "wear_blend": 0.7})["data"]
    assert len(wb["targets"]) == 3
    bake = kiln.op({"op": "detail_texture_bake", "field": "Coat",
                    "size": 128})["data"]
    assert len(bake["baked"]) == 3
    assert all(b["slot"] == "base_color" for b in bake["baked"])
    rel = kiln.op({"op": "surface_relief_bake", "field": "Coat",
                   "size": 128, "relief_depth": 0.02})["data"]
    assert all(b["slot"] == "normal" for b in rel["baked"])
    kiln.op({"op": "detail_copy", "from": "Coat", "to": "Coat2"})
    kiln.op({"op": "detail_field_set", "field": "Coat2",
             "scale_world": 0.5})
    blend = kiln.op({"op": "detail_blend", "a": "Coat", "b": "Coat2",
                     "t": 0.5, "to": "CoatBlend"})["data"]
    assert blend["field"]["scale_world"] == pytest.approx(
        (s["scale_world"] + 0.5) / 2, rel=0.01)
    cmp_ = kiln.op({"op": "detail_compare", "a": "Coat",
                    "b": "Coat2"})["data"]
    assert cmp_["scale_world_delta"] != 0
    kiln.op({"op": "detail_field_remove", "field": "CoatBlend"})
    lst = kiln.op({"op": "detail_field_list"})["data"]
    assert lst["count"] == 2


def test_presets_all_apply(kiln):
    _giraffe(kiln)
    for preset in ("elephant_wrinkle", "giraffe_spots", "fish_scales",
                   "feather_coat", "fur_coat", "zebra_stripes"):
        out = kiln.op({"op": "detail_preset_apply", "name": preset,
                       "preset": preset, "targets": ["Body"]})["data"]
        assert out["field"]["targets"]
    lst = kiln.op({"op": "detail_field_list"})["data"]
    assert lst["count"] == 6


def test_named_refusals(kiln):
    _giraffe(kiln)
    with pytest.raises(OpFailed, match="unknown kind"):
        kiln.op({"op": "detail_field_create", "name": "X",
                 "kind": "polka", "targets": ["Body"]})
    with pytest.raises(OpFailed, match="no node named"):
        kiln.op({"op": "detail_field_create", "name": "X",
                 "kind": "spots", "targets": ["Nope"]})
    with pytest.raises(OpFailed, match="unknown preset"):
        kiln.op({"op": "detail_preset_apply", "name": "X",
                 "preset": "dragon", "targets": ["Body"]})
    with pytest.raises(OpFailed, match="no detail fields"):
        kiln.op({"op": "pattern_scale_check"})
    kiln.op({"op": "detail_field_create", "name": "Coat", "kind": "spots",
             "targets": ["Body"]})
    with pytest.raises(OpFailed, match="already exists"):
        kiln.op({"op": "detail_field_create", "name": "Coat",
                 "kind": "spots", "targets": ["Body"]})
    with pytest.raises(OpFailed, match="scale_world"):
        kiln.op({"op": "detail_field_set", "field": "Coat",
                 "scale_world": -1})
    with pytest.raises(OpFailed, match="kinds differ"):
        kiln.op({"op": "detail_field_create", "name": "Skin",
                 "kind": "wrinkle", "targets": ["Body"]})
        kiln.op({"op": "detail_blend", "a": "Coat", "b": "Skin"})


def test_save_open_round_trip(kiln, tmp_path):
    _giraffe(kiln)
    kiln.op({"op": "detail_preset_apply", "name": "Coat",
             "preset": "giraffe_spots",
             "targets": ["Body", "Neck", "Head"]})
    kiln.op({"op": "detail_scale_equalize", "field": "Coat"})
    before = kiln.op({"op": "detail_field_inspect",
                      "field": "Coat"})["data"]
    path = str(tmp_path / "giraffe.json")
    kiln.save(path)
    kiln.reset()
    kiln.open(path)
    after = kiln.op({"op": "detail_field_inspect",
                     "field": "Coat"})["data"]
    assert after["field"] == before["field"]
    assert after["stats"]["scale_cv"] == pytest.approx(
        before["stats"]["scale_cv"], rel=1e-6)


def test_undo_restores_field(kiln):
    _giraffe(kiln)
    kiln.op({"op": "detail_preset_apply", "name": "Coat",
             "preset": "giraffe_spots", "targets": ["Body", "Neck"]})
    kiln.op({"op": "undo"})
    lst = kiln.op({"op": "detail_field_list"})["data"]
    assert lst["count"] == 0
