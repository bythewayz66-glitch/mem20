"""v6 slice 4 — destruction & dynamics quality.

34 new own-design ops: 1022 -> 1056, AI-only 752 -> 786 of 1,000.
Declared material bodies bound to target nodes; seeded fracture
partitions whose volume fractions sum to 1; damage events drop
integrity by declared energy over material capacity; debris is
real cube nodes whose volume must conserve the detached volume;
support load paths and collapse sequence validity are measured,
violations named, repairs report before/after numbers.

Acceptance: a stone wall fractured, damaged past critical, debris
spawned and settled with volume conserved; a planted collapse
sequence violation (upper body ordered before its support) caught
by name and repaired by re-sequencing; reset restores integrity.
"""

from __future__ import annotations

import pytest

from mem20kilnz.errors import OpFailed

DESTRUCTION_OPS = (
    "destruction_body_list", "destruction_body_inspect",
    "fracture_pattern_report", "damage_state_report",
    "debris_budget_report", "debris_coverage_report",
    "structural_integrity_report", "collapse_sequence_report",
    "collapse_prediction_report", "impact_energy_report",
    "fracture_plausibility_report", "debris_velocity_report",
    "damage_history_report", "support_load_report",
    "destruction_audit", "destruction_gate",
    "reset_readiness_report", "dynamics_stability_report",
    "destruction_body_declare", "destruction_body_remove",
    "destruction_body_copy", "fracture_generate", "fracture_refine",
    "damage_apply", "debris_spawn", "debris_settle", "debris_prune",
    "support_link_add", "support_link_remove",
    "collapse_sequence_set", "collapse_step", "fracture_repair",
    "destruction_reset", "destruction_repair_pass",
)


def op(kiln, payload):
    return kiln.op(payload)["data"]


def _wall(kiln):
    kiln.reset()
    kiln.op({"op": "create", "primitive": "cube", "name": "Wall",
             "size": [4.0, 3.0, 0.4]})
    op(kiln, {"op": "destruction_body_declare", "name": "WallBody",
              "target": "Wall", "material": "stone", "seed": 7})


def test_op_surface_is_1056(kiln):
    assert kiln.ping()["ops"] == 1056
    names = kiln.op_names()
    for name in DESTRUCTION_OPS:
        assert name in names


def test_acceptance_fracture_damage_debris_conserved(kiln):
    _wall(kiln)
    gen = op(kiln, {"op": "fracture_generate", "body": "WallBody"})
    assert gen["cells"] == 32  # stone default at unit energy
    assert abs(gen["volume_frac_sum"] - 1.0) < 1e-9
    plaus = op(kiln, {"op": "fracture_plausibility_report",
                      "body": "WallBody"})
    assert plaus["plausible"] is True

    # Stone capacity = 0.8 * 100 = 80; 60 energy -> integrity 0.25,
    # critical, so cracked cells detach.
    hit = op(kiln, {"op": "damage_apply", "body": "WallBody",
                    "kind": "impact", "magnitude": 60})
    assert hit["integrity_before"] == 1.0
    assert abs(hit["integrity_after"] - 0.25) < 1e-9
    assert hit["cells_detached"] > 0
    assert hit["detached_frac"] > 0

    # Audit names the unconserved debris before spawning.
    audit = op(kiln, {"op": "destruction_audit", "body": "WallBody"})
    issues = [i["issue"] for i in audit["bodies"][0]["issues"]]
    assert "debris_volume_not_conserved" in issues

    spawned = op(kiln, {"op": "debris_spawn", "body": "WallBody",
                        "speed": 2.0})
    assert spawned["spawned"] == hit["cells_detached"]
    assert spawned["conserved"] is True
    assert spawned["conservation_error_frac"] < 1e-9

    settled = op(kiln, {"op": "debris_settle", "body": "WallBody"})
    assert settled["settled_frac"] == 1.0
    stability = op(kiln, {"op": "dynamics_stability_report",
                          "body": "WallBody"})
    assert stability["stable"] is True
    assert stability["airborne"] == 0

    state = op(kiln, {"op": "damage_state_report", "body": "WallBody"})
    assert state["state"] == "critical"
    history = op(kiln, {"op": "damage_history_report", "body": "WallBody"})
    assert history["dominant_kind"] == "impact"

    repaired = op(kiln, {"op": "fracture_repair", "body": "WallBody",
                         "fraction": 1.0})
    assert repaired["integrity_after"] > repaired["integrity_before"]
    assert repaired["detached_frac_after"] == 0.0

    reset = op(kiln, {"op": "destruction_reset", "body": "WallBody"})
    assert reset["integrity_after"] == 1.0
    assert reset["debris_removed"] == 0  # repair already removed them
    gate = op(kiln, {"op": "destruction_gate", "min_integrity": 0.9})
    assert gate["pass"] is True


def test_acceptance_collapse_sequence_violation_caught_and_repaired(kiln):
    kiln.reset()
    for name, y in (("Base", 0.5), ("Top", 2.5)):
        kiln.op({"op": "create", "primitive": "cube", "name": name,
                 "size": [2.0, 1.0, 2.0]})
        op(kiln, {"op": "destruction_body_declare", "name": name + "Body",
                  "target": name, "material": "concrete",
                  "grounded": name == "Base"})
    op(kiln, {"op": "support_link_add", "body": "TopBody",
              "support": "BaseBody"})
    structural = op(kiln, {"op": "structural_integrity_report"})
    assert structural["unsupported"] == 0
    load = op(kiln, {"op": "support_load_report", "body": "BaseBody"})
    assert load["load_carried"] > 0

    # Planted violation: top ordered to collapse before its support.
    bad = op(kiln, {"op": "collapse_sequence_set",
                    "order": ["TopBody", "BaseBody"]})
    assert bad["valid"] is False
    assert bad["violations"][0]["body"] == "TopBody"
    assert bad["violations"][0]["support"] == "BaseBody"

    fixed = op(kiln, {"op": "collapse_sequence_set"})
    assert fixed["valid"] is True
    assert fixed["sequence"][0]["body"] == "BaseBody"

    for body in ("BaseBody", "TopBody"):
        op(kiln, {"op": "fracture_generate", "body": body})
    step = op(kiln, {"op": "collapse_step"})
    assert step["body"] == "BaseBody"
    assert step["integrity_after"] == 0.0
    assert abs(step["detached_frac"] - 1.0) < 1e-9
    assert step["debris_spawned"] > 0
    step2 = op(kiln, {"op": "collapse_step"})
    assert step2["body"] == "TopBody"
    with pytest.raises(OpFailed):
        op(kiln, {"op": "collapse_step"})


def test_material_and_kind_refusals_by_name(kiln):
    _wall(kiln)
    with pytest.raises(OpFailed):
        op(kiln, {"op": "destruction_body_declare", "name": "X",
                  "target": "Wall", "material": "unobtanium"})
    with pytest.raises(OpFailed):
        op(kiln, {"op": "damage_apply", "body": "WallBody",
                  "kind": "magic", "magnitude": 5})
    with pytest.raises(OpFailed):
        op(kiln, {"op": "destruction_body_declare", "name": "Y",
                  "target": "NoSuchNode", "material": "stone"})


def test_glass_shatters_finer_than_metal(kiln):
    kiln.reset()
    for name, material in (("Pane", "glass"), ("Beam", "metal")):
        kiln.op({"op": "create", "primitive": "cube", "name": name,
                 "size": [1.0, 1.0, 0.1]})
        op(kiln, {"op": "destruction_body_declare", "name": name + "Body",
                  "target": name, "material": material})
        gen = op(kiln, {"op": "fracture_generate", "body": name + "Body"})
        if material == "glass":
            assert gen["cells"] == 64
        else:
            assert gen["cells"] == 12
    prediction = op(kiln, {"op": "collapse_prediction_report"})
    assert len(prediction["predicted_sequence"]) == 2
