"""v5 slice 6 — material transmission.

28 new own-design ops: 640 -> 668. Jesse's order Dec 13, 2026:
"add material transmission to slice 6" — Playto's glasswing river
dragon rendered with opaque aqua wings because Kilnz materials
could not do true transmission. Acceptance: a glass wing membrane
over a striped background, background measurably visible through
the wing with tint/attenuation numbers before/after, and an opaque
control part measuring exactly zero transmission.
"""

from __future__ import annotations

import json
import struct
from pathlib import Path

import pytest

from mem20kilnz.errors import OpFailed


def _glb_json(path: Path) -> dict:
    raw = path.read_bytes()
    assert raw[:4] == b"glTF"
    off = 12
    while off < len(raw):
        length, ctype = struct.unpack_from("<II", raw, off)
        off += 8
        if ctype == 0x4E4F534A:  # JSON
            return json.loads(raw[off:off + length].decode("utf-8"))
        off += length
    raise AssertionError("no JSON chunk in GLB")


def _wing_scene(kiln):
    """Striped background wall + wing membrane plane + opaque control."""
    kiln.reset()
    # Five vertical stripes behind the wing (the background that
    # must become visible through it).
    for i in range(5):
        kiln.op({"op": "create", "primitive": "cube", "name": f"Stripe{i}",
                 "size": [0.5, 2.4, 0.1],
                 "translation": [-1.0 + 0.5 * i, 1.2, -1.2],
                 "albedo": [0.9, 0.15, 0.15] if i % 2 == 0 else [0.95, 0.95, 0.95]})
    # Wing: a thin plane facing the camera (+z), opaque aqua — the
    # exact Dec 13 failure state.
    kiln.op({"op": "create", "primitive": "plane", "name": "Wing",
             "size": [1.8, 1.0, 1.0], "rotation": [90, 0, 0],
             "translation": [0, 1.2, 0], "albedo": [0.3, 0.85, 0.85]})
    # Opaque control part beside it.
    kiln.op({"op": "create", "primitive": "cube", "name": "Control",
             "size": [0.5, 0.5, 0.5], "translation": [1.6, 1.2, 0],
             "albedo": [0.3, 0.85, 0.85]})


def test_op_surface_is_808(kiln):
    # 640 + 28 v5 slice 6 transmission ops + 28 v5 slice 7 detail ops.
    assert kiln.ping()["ops"] == 1393
    for name in ("membrane_make", "transmission_probe", "see_through_check"):
        assert name in kiln.op_names()


def test_acceptance_glass_wing_over_stripes(kiln):
    _wing_scene(kiln)
    # Before: opaque aqua wing, background not visible, score 0.
    before = kiln.op({"op": "see_through_check", "target": "Wing",
                      "direction": [0, 0, -1]})["data"]
    assert before["background_visibility"] == 0.0
    assert before["verdict"] == "background not visible"
    score0 = kiln.op({"op": "translucency_score", "target": "Wing"})["data"]
    assert score0["score"] == 0.0
    assert score0["verdict"] == "opaque"

    made = kiln.op({"op": "membrane_make", "target": "Wing"})["data"]
    assert made["score_before"] == 0.0
    assert made["score_after"] > 0.5
    assert made["after"]["double_sided"] is True
    assert made["after"]["transmission"] == pytest.approx(0.92)

    # After: stripes measurably visible through the wing.
    after = kiln.op({"op": "see_through_check", "target": "Wing",
                     "direction": [0, 0, -1]})["data"]
    assert after["background_visibility"] > 0.4
    assert after["rays_reaching_background"] > 0
    assert after["background_parts"]
    assert "visible" in after["verdict"]

    probe = kiln.op({"op": "transmission_probe", "target": "Wing",
                     "direction": [0, 0, -1]})["data"]
    assert probe["transmitted_fraction"] > 0.7
    assert probe["background"] is not None
    assert probe["background"].startswith("Stripe")
    # Aqua tint: green/blue transmit more than red.
    colour = probe["transmitted_colour"]
    assert colour[1] > colour[0]

    # Opaque control measures exactly zero.
    control = kiln.op({"op": "translucency_score", "target": "Control"})["data"]
    assert control["score"] == 0.0
    cprobe = kiln.op({"op": "transmission_probe", "target": "Control",
                      "direction": [0, 0, -1]})["data"]
    assert cprobe["transmitted_fraction"] == 0.0
    assert cprobe["geometric_thickness"] == pytest.approx(0.5, abs=0.05)


def test_presets_and_set_validation(kiln):
    kiln.reset()
    kiln.op({"op": "create", "primitive": "sphere", "name": "Ball",
             "size": [1, 1, 1], "translation": [0, 1, 0]})
    d = kiln.op({"op": "transmission_preset", "target": "Ball",
                 "kind": "diamond"})["data"]
    assert d["after"]["ior"] == pytest.approx(2.417)
    assert d["after"]["transmission"] == pytest.approx(1.0)
    with pytest.raises(OpFailed, match="unknown kind"):
        kiln.op({"op": "transmission_preset", "target": "Ball",
                 "kind": "unobtanium"})
    with pytest.raises(OpFailed, match="transmission must be 0..1"):
        kiln.op({"op": "transmission_set", "target": "Ball",
                 "transmission": 1.5})
    with pytest.raises(OpFailed, match="ior must be 1..3"):
        kiln.op({"op": "set_material", "target": "Ball", "ior": 0.5})
    # create carries the fields too.
    kiln.op({"op": "create", "primitive": "cube", "name": "Pane",
             "transmission": 0.9, "ior": 1.52, "thickness": 0.02})
    rep = kiln.op({"op": "transmission_report"})["data"]
    assert rep["transmissive_count"] == 2
    pane = [m for m in rep["materials"] if "Pane" in m["used_by"]][0]
    assert pane["transmission"] == pytest.approx(0.9)
    assert pane["normal_incidence_fraction"] > 0.7


def test_physics_reports(kiln):
    _wing_scene(kiln)
    kiln.op({"op": "transmission_preset", "target": "Wing", "kind": "glass"})
    fr = kiln.op({"op": "fresnel_report", "target": "Wing"})["data"]
    # Glass F0 = ((1.5-1)/(1.5+1))^2 = 0.04 exactly.
    assert fr["f0"] == pytest.approx(0.04, abs=1e-6)
    assert fr["critical_angle_deg"] == pytest.approx(41.81, abs=0.1)
    angles = fr["reflectance_by_angle"]
    assert angles[0]["reflectance"] < angles[-1]["reflectance"]
    rf = kiln.op({"op": "refraction_report", "target": "Wing",
                  "thickness": 0.1})["data"]
    row45 = [r for r in rf["by_angle"] if r["incidence_deg"] == 45.0][0]
    # Snell: asin(sin45/1.5) = 28.13 deg.
    assert row45["refracted_deg"] == pytest.approx(28.13, abs=0.1)
    assert row45["slab_lateral_shift"] > 0
    sweep = kiln.op({"op": "ior_sweep"})["data"]["sweep"]
    assert sweep[0]["f0"] == pytest.approx(0.0, abs=1e-9)
    assert sweep[-1]["f0"] > sweep[0]["f0"]
    assert sweep[-1]["critical_angle_deg"] < sweep[0]["critical_angle_deg"]


def test_thickness_and_attenuation(kiln):
    kiln.reset()
    kiln.op({"op": "create", "primitive": "cube", "name": "Block",
             "size": [0.6, 0.6, 0.6], "translation": [0, 1, 0]})
    kiln.op({"op": "glass_make", "target": "Block",
             "tint": [0.5, 0.9, 0.9], "attenuation_distance": 0.6})
    tm = kiln.op({"op": "thickness_measure", "target": "Block"})["data"]
    assert tm["is_sheet"] is False
    assert tm["thickness_mean"] == pytest.approx(0.6, abs=0.15)
    baked = kiln.op({"op": "thickness_bake", "target": "Block"})["data"]
    assert baked["thickness_after"] == pytest.approx(tm["thickness_mean"])
    att = kiln.op({"op": "attenuation_report", "target": "Block"})["data"]
    # At path = attenuation_distance, transmittance = attenuation_color.
    assert att["transmittance"][0] == pytest.approx(0.5, abs=0.15)
    curve = kiln.op({"op": "attenuation_curve", "target": "Block",
                     "max_distance": 1.2, "steps": 5})["data"]["curve"]
    assert curve[0]["luminance"] == pytest.approx(1.0)
    assert curve[-1]["luminance"] < curve[0]["luminance"]
    fit = kiln.op({"op": "attenuation_fit", "target": "Block",
                   "desired_color": [0.8, 0.4, 0.2],
                   "at_depth": 0.3})["data"]
    assert fit["residual"] < 1e-5
    assert fit["achieved_color"][1] == pytest.approx(0.4, abs=1e-5)


def test_audit_repair_gate_tune_pass(kiln):
    _wing_scene(kiln)
    # Broken setup: metallic glass with alpha double-count.
    kiln.op({"op": "set_material", "target": "Wing", "metallic": 1.0,
             "opacity": 0.5, "alpha_mode": "blend", "transmission": 0.9})
    audit = kiln.op({"op": "transmission_audit"})["data"]
    assert audit["error_count"] >= 1
    assert any("metallic" in f["issue"] for f in audit["findings"])
    gate = kiln.op({"op": "transmission_gate", "target": "Wing",
                    "min_score": 0.3})["data"]
    assert gate["pass"] is False
    repair = kiln.op({"op": "transmission_repair"})["data"]
    assert repair["fix_count"] >= 2
    audit2 = kiln.op({"op": "transmission_audit"})["data"]
    assert audit2["error_count"] == 0
    # Tune to a measured goal.
    tune = kiln.op({"op": "transmission_tune", "target": "Wing",
                    "goal_score": 0.4})["data"]
    assert tune["reachable"] is True
    assert tune["score_after"] == pytest.approx(0.4, abs=0.02)
    gate2 = kiln.op({"op": "transmission_gate", "target": "Wing",
                     "min_score": 0.3})["data"]
    assert gate2["pass"] is True
    # Pass on the opaque control seeds glass by geometry (solid).
    pas = kiln.op({"op": "transmission_pass", "target": "Control",
                   "goal_score": 0.5})["data"]
    assert pas["score_before"] == 0.0
    assert pas["seeded_preset"] == "glass"
    assert pas["score_after"] == pytest.approx(0.5, abs=0.03)


def test_copy_blend_clear_compare_membrane_light(kiln):
    _wing_scene(kiln)
    kiln.op({"op": "membrane_make", "target": "Wing"})
    mem = kiln.op({"op": "membrane_report"})["data"]
    wing = [m for m in mem["membranes"] if m["part"] == "Wing"]
    assert wing and wing[0]["is_sheet"] is True
    assert wing[0]["translucency_score"] > 0.5
    light = kiln.op({"op": "light_through_report", "target": "Wing",
                     "sun_direction": [0.2, -1, 0.3]})["data"]
    assert light["mean_transmitted_fraction"] > 0.3
    # Copy wing setup onto control, compare, blend, clear. Parts
    # get unique named materials first (create() names them all
    # "Material", and name-addressing refuses ambiguity).
    kiln.op({"op": "transmission_set", "target": "Wing",
             "material": "WingMat", "transmission": 0.92, "ior": 1.38,
             "thickness": 0.002, "attenuation_color": [0.8, 0.97, 0.95],
             "attenuation_distance": 0.05})
    kiln.op({"op": "transmission_set", "target": "Control",
             "material": "ControlMat"})
    wing_name, ctrl_name = "WingMat", "ControlMat"
    kiln.op({"op": "transmission_copy", "from": wing_name, "target": "Control"})
    cmp_ = kiln.op({"op": "transmission_compare", "a": wing_name,
                    "b": ctrl_name})["data"]
    assert cmp_["delta"]["transmission"] == pytest.approx(0.0, abs=1e-6)
    blend = kiln.op({"op": "transmission_blend", "a": wing_name,
                     "b": ctrl_name, "t": 0.5, "target": "Control"})["data"]
    assert blend["after"]["transmission"] == pytest.approx(0.92)
    cleared = kiln.op({"op": "transmission_clear", "target": "Control"})["data"]
    assert cleared["before"]["transmission"] == pytest.approx(0.92)
    assert cleared["after"]["transmission"] == 0.0
    score = kiln.op({"op": "translucency_score", "target": "Control"})["data"]
    assert score["score"] == 0.0


def test_render_check_and_pathtrace(kiln, tmp_path):
    _wing_scene(kiln)
    with pytest.raises(OpFailed, match="no material has transmission"):
        kiln.op({"op": "transmission_render_check"})
    kiln.op({"op": "membrane_make", "target": "Wing"})
    chk = kiln.op({"op": "transmission_render_check",
                   "width": 320, "height": 240})["data"]
    assert chk["changed_pixels"] > 100
    assert chk["verdict"] == "transmission visible in preview"
    # Path tracer: glass sphere over a bright floor must not render
    # as the opaque sphere — pixels differ measurably.
    kiln.reset()
    kiln.op({"op": "create", "primitive": "plane", "name": "Floor",
             "size": [10, 1, 10], "albedo": [1, 1, 1], "roughness": 1})
    kiln.op({"op": "create", "primitive": "sphere", "name": "Ball",
             "size": [1.2, 1.2, 1.2], "translation": [0, 0.9, 0],
             "segments": 32, "albedo": [0.9, 0.2, 0.2]})
    kiln.op({"op": "light_add", "type": "sun", "name": "Sun",
             "rotation": [-90, 0, 0], "color": [1, 1, 1], "intensity": 2})
    opaque_png = tmp_path / "opaque.png"
    kiln.op({"op": "render_pathtrace", "path": str(opaque_png),
             "width": 160, "height": 120, "samples": 16, "bounces": 6})
    kiln.op({"op": "glass_make", "target": "Ball"})
    glass_png = tmp_path / "glass.png"
    kiln.op({"op": "render_pathtrace", "path": str(glass_png),
             "width": 160, "height": 120, "samples": 16, "bounces": 6})
    assert opaque_png.read_bytes() != glass_png.read_bytes()


def test_gltf_round_trip(kiln, tmp_path):
    _wing_scene(kiln)
    kiln.op({"op": "membrane_make", "target": "Wing",
             "tint": [0.7, 0.95, 0.9]})
    path = tmp_path / "wing.glb"
    kiln.export(str(path))
    doc = _glb_json(path)
    assert "KHR_materials_transmission" in doc["extensionsUsed"]
    assert "KHR_materials_volume" in doc["extensionsUsed"]
    assert "KHR_materials_ior" in doc["extensionsUsed"]
    mats = [m for m in doc["materials"] if "extensions" in m]
    assert len(mats) == 1
    ext = mats[0]["extensions"]
    assert ext["KHR_materials_transmission"]["transmissionFactor"] == \
        pytest.approx(0.92)
    assert ext["KHR_materials_ior"]["ior"] == pytest.approx(1.38)
    assert ext["KHR_materials_volume"]["thicknessFactor"] == \
        pytest.approx(0.002)
    # Opaque materials export no extensions (byte-identical rule).
    opaque = [m for m in doc["materials"] if "extensions" not in m]
    assert opaque
    # Round-trip read-back numbers.
    kiln.op({"op": "new"})
    kiln.op({"op": "import", "path": str(path)})
    rep = kiln.op({"op": "transmission_report"})["data"]
    assert rep["transmissive_count"] == 1
    wing = [m for m in rep["materials"] if m["transmissive"]][0]
    assert wing["transmission"] == pytest.approx(0.92)
    assert wing["ior"] == pytest.approx(1.38)
    assert wing["thickness"] == pytest.approx(0.002)
    assert wing["attenuation_color"][1] == pytest.approx(0.95)
    assert wing["double_sided"] is True
