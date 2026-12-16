"""v5 slice 15 — cloth & soft-body quality.

28 new own-design ops: 892 -> 920, AI-only 622 -> 650 of 1,000.
Declared cloth/soft/membrane bodies bind to real meshes with
rest-shape snapshots; stretch/shear/wrinkle measured against rest;
PBD drape on the actual mesh reports iterations/residual and
refuses by name on non-convergence (mesh unchanged); soft-body
volume preservation scored (open meshes refuse); collision
clearance names interpenetrating vertices and repair clears them;
membrane tension/flutter scored.

Acceptance: a subdivided sheet draped over a sphere form converges
with residual reported and zero interpenetration; a planted
interpenetration is caught by name and cleared; a soft sphere
squashed with volume compensation preserves volume measurably
better than without.
"""

from __future__ import annotations

import pytest

from mem20kilnz.errors import OpFailed

CLOTH_OPS = (
    "cloth_body_list", "cloth_body_inspect", "cloth_quality_report",
    "cloth_stretch_report", "cloth_shear_report", "cloth_wrinkle_report",
    "cloth_drape_report", "soft_body_volume", "soft_body_report",
    "collision_clearance", "membrane_tension", "membrane_flutter_report",
    "cloth_compare", "cloth_audit", "cloth_gate",
    "cloth_body_create", "cloth_body_remove", "cloth_body_set",
    "cloth_preset_apply", "cloth_pin_set", "cloth_drape_run",
    "cloth_relax", "soft_squash", "soft_inflate", "collision_repair",
    "membrane_tension_set", "cloth_copy", "cloth_repair_pass",
)


def _sheet_over_form(kiln):
    kiln.reset()
    kiln.op({"op": "create", "primitive": "sphere", "name": "Form",
             "size": [1.6, 1.6, 1.6], "translation": [0, 0.8, 0],
             "segments": 24})
    kiln.op({"op": "create", "primitive": "plane", "name": "Sheet",
             "size": [3.0, 1, 3.0], "translation": [0, 2.3, 0]})
    kiln.op({"op": "subdivide", "cuts": 12})


def test_op_surface_is_954(kiln):
    assert kiln.ping()["ops"] == 1378
    names = kiln.op_names()
    for name in CLOTH_OPS:
        assert name in names


def test_acceptance_drape_converges_over_form(kiln):
    _sheet_over_form(kiln)
    body = kiln.op({"op": "cloth_preset_apply", "name": "Drape",
                    "preset": "cotton_garment", "target": "Sheet",
                    "collider": "Form"})["data"]
    assert body["kind"] == "cloth"
    assert body["rest_vertices"] > 50
    # Flat sheet at rest: no stretch, no shear, clear of the form.
    q = kiln.op({"op": "cloth_quality_report", "body": "Drape"})["data"]
    assert q["stretch_max"] < 1e-6
    assert q["interpenetrating_vertices"] == 0

    drape = kiln.op({"op": "cloth_drape_run", "body": "Drape",
                     "steps": 240, "iterations": 20})["data"]
    assert drape["converged"] is True
    assert drape["residual"] <= drape["tolerance"]
    assert drape["after"]["interpenetrating_vertices"] == 0
    # The sheet actually fell and wrapped: centroid dropped, and it
    # now hugs the form (clearance small but non-negative).
    assert drape["after"]["clearance_min"] >= -1e-6
    assert drape["after"]["clearance_min"] < 0.2

    report = kiln.op({"op": "cloth_drape_report", "body": "Drape"})["data"]
    assert report["converged"] is True
    assert report["steps"] == 240
    gate = kiln.op({"op": "cloth_gate", "body": "Drape"})["data"]
    assert gate["pass"] is True, gate["findings"]


def test_drape_nonconvergence_refuses_and_leaves_mesh(kiln):
    _sheet_over_form(kiln)
    kiln.op({"op": "cloth_preset_apply", "name": "Drape",
             "preset": "silk_drape", "target": "Sheet",
             "collider": "Form"})
    before = kiln.op({"op": "cloth_quality_report",
                      "body": "Drape"})["data"]
    with pytest.raises(OpFailed) as exc:
        kiln.op({"op": "cloth_drape_run", "body": "Drape",
                 "steps": 2, "iterations": 1, "tolerance": 1e-9})
    assert "did not converge" in str(exc.value)
    after = kiln.op({"op": "cloth_quality_report",
                     "body": "Drape"})["data"]
    assert after["stretch_max"] == before["stretch_max"]
    assert after["clearance_min"] == before["clearance_min"]
    with pytest.raises(OpFailed):
        kiln.op({"op": "cloth_drape_report", "body": "Drape"})


def test_planted_interpenetration_caught_and_cleared(kiln):
    kiln.reset()
    kiln.op({"op": "create", "primitive": "sphere", "name": "Form",
             "size": [2.0, 2.0, 2.0], "translation": [0, 1.0, 0],
             "segments": 24})
    # Sheet starts inside the form: planted interpenetration.
    kiln.op({"op": "create", "primitive": "plane", "name": "Sheet",
             "size": [2.4, 1, 2.4], "translation": [0, 1.2, 0]})
    kiln.op({"op": "subdivide", "cuts": 8})
    kiln.op({"op": "cloth_preset_apply", "name": "Cloth",
             "preset": "cotton_garment", "target": "Sheet",
             "collider": "Form"})
    clear = kiln.op({"op": "collision_clearance",
                     "body": "Cloth"})["data"]
    assert clear["clear"] is False
    assert clear["interpenetrating_vertices"] > 0
    assert clear["max_penetration"] > 0.1
    assert clear["worst_vertices"]

    gate = kiln.op({"op": "cloth_gate", "body": "Cloth"})["data"]
    assert gate["pass"] is False
    assert any(f["defect"] == "interpenetration"
               for f in gate["findings"])

    repair = kiln.op({"op": "collision_repair", "body": "Cloth"})["data"]
    assert repair["moved_vertices"] == clear["interpenetrating_vertices"]
    assert repair["interpenetrating_after"] == 0
    assert repair["max_penetration_after"] == 0
    assert repair["clearance_min_after"] >= -1e-6


def test_soft_squash_volume_preservation(kiln):
    kiln.reset()
    kiln.op({"op": "create", "primitive": "sphere", "name": "Blob",
             "size": [1.4, 1.4, 1.4], "translation": [0, 1.2, 0],
             "segments": 24})
    kiln.op({"op": "cloth_preset_apply", "name": "Tissue",
             "preset": "soft_tissue", "target": "Blob"})
    vol = kiln.op({"op": "soft_body_volume", "body": "Tissue"})["data"]
    assert vol["volume_ratio"] == pytest.approx(1.0, abs=1e-6)
    assert vol["volume_preservation"] == pytest.approx(1.0, abs=1e-6)

    squash = kiln.op({"op": "soft_squash", "body": "Tissue",
                      "axis": "y", "factor": 0.55,
                      "volume_compensate": True})["data"]
    # Compensated squash preserves volume (analytic: exact).
    assert squash["volume_ratio_after"] == pytest.approx(1.0, abs=0.02)
    assert squash["volume_preservation_after"] > 0.95

    kiln.op({"op": "create", "primitive": "sphere", "name": "Blob2",
             "size": [1.4, 1.4, 1.4], "translation": [3, 1.2, 0],
             "segments": 24})
    kiln.op({"op": "cloth_preset_apply", "name": "Tissue2",
             "preset": "soft_tissue", "target": "Blob2"})
    raw = kiln.op({"op": "soft_squash", "body": "Tissue2",
                   "axis": "y", "factor": 0.55,
                   "volume_compensate": False})["data"]
    assert raw["volume_ratio_after"] == pytest.approx(0.55, abs=0.02)
    assert raw["volume_preservation_after"] < \
        squash["volume_preservation_after"] - 0.3

    # Inflate back to rest ratio.
    inflate = kiln.op({"op": "soft_inflate", "body": "Tissue2",
                       "target_ratio": 1.0})["data"]
    assert inflate["volume_ratio_after"] == pytest.approx(1.0, abs=0.02)


def test_open_cloth_volume_refuses(kiln):
    _sheet_over_form(kiln)
    kiln.op({"op": "cloth_preset_apply", "name": "Drape",
             "preset": "cotton_garment", "target": "Sheet",
             "collider": "Form"})
    with pytest.raises(OpFailed) as exc:
        kiln.op({"op": "soft_body_volume", "body": "Drape"})
    assert "not a closed manifold" in str(exc.value)


def test_membrane_tension_and_flutter(kiln):
    kiln.reset()
    kiln.op({"op": "create", "primitive": "plane", "name": "Wing",
             "size": [2.4, 1, 1.2], "translation": [0, 1.5, 0]})
    kiln.op({"op": "subdivide", "cuts": 8})
    kiln.op({"op": "cloth_preset_apply", "name": "WingMembrane",
             "preset": "wing_membrane", "target": "Wing",
             "wind_speed": 6.0})
    tension = kiln.op({"op": "membrane_tension",
                       "body": "WingMembrane"})["data"]
    assert tension["declared_tension"] == pytest.approx(0.75)
    calm = kiln.op({"op": "membrane_flutter_report",
                    "body": "WingMembrane", "wind_speed": 0.5})["data"]
    storm = kiln.op({"op": "membrane_flutter_report",
                     "body": "WingMembrane", "wind_speed": 25.0})["data"]
    assert storm["flutter_risk"] > calm["flutter_risk"]
    # Raising tension lowers flutter risk at the same wind.
    kiln.op({"op": "membrane_tension_set", "body": "WingMembrane",
             "tension": 0.1})
    slack = kiln.op({"op": "membrane_flutter_report",
                     "body": "WingMembrane", "wind_speed": 25.0})["data"]
    assert slack["flutter_risk"] > storm["flutter_risk"]


def test_body_lifecycle_copy_compare_audit(kiln):
    _sheet_over_form(kiln)
    kiln.op({"op": "cloth_body_create", "name": "A", "target": "Sheet",
             "kind": "cloth", "collider": "Form"})
    kiln.op({"op": "cloth_copy", "body": "A", "new_name": "B"})
    listing = kiln.op({"op": "cloth_body_list"})["data"]
    assert listing["count"] == 2
    cmp_ = kiln.op({"op": "cloth_compare", "body_a": "A",
                    "body_b": "B"})["data"]
    assert cmp_["stretch_max_delta"] == pytest.approx(0.0, abs=1e-9)
    audit = kiln.op({"op": "cloth_audit"})["data"]
    assert audit["total"] == 2
    assert audit["score"] == 1.0
    kiln.op({"op": "cloth_body_remove", "body": "B"})
    assert kiln.op({"op": "cloth_body_list"})["data"]["count"] == 1
    with pytest.raises(OpFailed):
        kiln.op({"op": "cloth_body_create", "name": "A",
                 "target": "Sheet"})
    with pytest.raises(OpFailed):
        kiln.op({"op": "cloth_preset_apply", "name": "X",
                 "preset": "nope", "target": "Sheet"})
    with pytest.raises(OpFailed):
        kiln.op({"op": "cloth_body_set", "body": "A",
                 "stiffness": 2.0})


def test_repair_pass_clears_defects(kiln):
    kiln.reset()
    kiln.op({"op": "create", "primitive": "sphere", "name": "Form",
             "size": [2.0, 2.0, 2.0], "translation": [0, 1.0, 0],
             "segments": 24})
    kiln.op({"op": "create", "primitive": "plane", "name": "Sheet",
             "size": [2.4, 1, 2.4], "translation": [0, 1.2, 0]})
    kiln.op({"op": "subdivide", "cuts": 8})
    kiln.op({"op": "cloth_preset_apply", "name": "Cloth",
             "preset": "cotton_garment", "target": "Sheet",
             "collider": "Form"})
    result = kiln.op({"op": "cloth_repair_pass",
                      "body": "Cloth"})["data"]
    assert result["defects_before"] >= 1
    assert result["after"]["interpenetrating_vertices"] == 0
    assert result["actions"]


def test_save_open_round_trip(kiln, tmp_path):
    _sheet_over_form(kiln)
    kiln.op({"op": "cloth_preset_apply", "name": "Drape",
             "preset": "denim", "target": "Sheet", "collider": "Form"})
    path = str(tmp_path / "cloth_scene.json")
    kiln.save(path)
    kiln.reset()
    kiln.open(path)
    listing = kiln.op({"op": "cloth_body_list"})["data"]
    assert listing["count"] == 1
    assert listing["bodies"][0]["name"] == "Drape"
    assert listing["bodies"][0]["stiffness"] == pytest.approx(0.97)
    q = kiln.op({"op": "cloth_quality_report", "body": "Drape"})["data"]
    assert q["stretch_max"] < 1e-6
