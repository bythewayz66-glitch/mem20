"""v8 slice 1 — cloth self-collision (real solver).

Nonadjacent (graph distance > 2) vertex-vertex and vertex-triangle
proximity measured against separation = 2*thickness (declared
thickness model), penetration named per worst pair, position-based
Gauss-Seidel resolution to ~0 with pins/edge/ground/collider
constraints, self-collision projection inside cloth_drape_run
(default on), and gate/audit/repair deepened with the same measure.
Proximity model, not continuous collision detection — stated.

Acceptance: two joined sheets planted 0.005 apart with thickness
0.01 (separation 0.02, penetration 0.015) are named by the report,
fail the gate, and resolve to penetration <= tolerance
deterministically (identical replay); a draped sheet converges with
self-collision on and reports resolved; refusals by name.
"""

from __future__ import annotations

import pytest

from mem20kilnz.errors import OpFailed

SELF_OPS = ("cloth_self_collision_report", "cloth_self_collision_resolve")


def _planted_layers(kiln):
    """Two parallel sheets 0.005 apart joined into one mesh: planted
    self-interpenetration at separation 2*0.01 = 0.02."""
    kiln.reset()
    kiln.op({"op": "create", "primitive": "plane", "name": "Lower",
             "size": [2.0, 1, 2.0], "translation": [0, 1.0, 0]})
    kiln.op({"op": "subdivide", "cuts": 6})
    kiln.op({"op": "create", "primitive": "plane", "name": "Upper",
             "size": [2.0, 1, 2.0], "translation": [0, 1.005, 0]})
    kiln.op({"op": "subdivide", "cuts": 6})
    kiln.op({"op": "join", "target": "Lower", "other": "Upper"})
    kiln.op({"op": "cloth_body_create", "name": "Layers",
             "target": "Lower", "thickness": 0.01})


def test_op_surface(kiln):
    assert kiln.ping()["ops"] == 1526
    names = kiln.op_names()
    for name in SELF_OPS:
        assert name in names


def test_planted_layers_named_and_resolved(kiln):
    _planted_layers(kiln)
    report = kiln.op({"op": "cloth_self_collision_report",
                      "body": "Layers"})["data"]
    assert report["separation"] == pytest.approx(0.02)
    assert report["resolved"] is False
    assert report["violating_pairs"] > 0
    assert report["vertex_vertex_violations"] > 0
    assert report["vertex_triangle_violations"] > 0
    assert report["max_penetration"] == pytest.approx(0.015, abs=1e-6)
    assert report["min_distance"] == pytest.approx(0.005, abs=1e-6)
    assert report["worst_pair"] is not None
    assert report["worst_pair"]["penetration"] == pytest.approx(
        report["max_penetration"])

    gate = kiln.op({"op": "cloth_gate", "body": "Layers"})["data"]
    assert gate["pass"] is False
    assert any(f["defect"] == "self_interpenetration"
               for f in gate["findings"])
    quality = kiln.op({"op": "cloth_quality_report",
                       "body": "Layers"})["data"]
    assert quality["self_violating_pairs"] > 0
    assert quality["self_resolved"] is False

    resolved = kiln.op({"op": "cloth_self_collision_resolve",
                        "body": "Layers"})["data"]
    assert resolved["converged"] is True
    assert resolved["before"]["max_penetration"] == pytest.approx(
        0.015, abs=1e-6)
    assert resolved["after"]["max_penetration"] <= resolved["tolerance"]
    assert resolved["after"]["resolved"] is True
    assert resolved["moved_vertices"] > 0
    assert resolved["iterations"] >= 1

    after = kiln.op({"op": "cloth_self_collision_report",
                     "body": "Layers"})["data"]
    assert after["resolved"] is True
    assert after["max_penetration"] <= 1e-4


def test_resolve_deterministic_replay(kiln):
    _planted_layers(kiln)
    first = kiln.op({"op": "cloth_self_collision_resolve",
                     "body": "Layers"})["data"]
    _planted_layers(kiln)
    second = kiln.op({"op": "cloth_self_collision_resolve",
                      "body": "Layers"})["data"]
    assert first == second


def test_repair_pass_resolves_self_collision(kiln):
    _planted_layers(kiln)
    repair = kiln.op({"op": "cloth_repair_pass",
                      "body": "Layers"})["data"]
    assert any("cloth_self_collision_resolve" in a
               for a in repair["actions"])
    assert repair["after"]["self_violating_pairs"] == 0
    assert repair["pass_after"] is True


def test_drape_with_self_collision_converges_resolved(kiln):
    kiln.reset()
    kiln.op({"op": "create", "primitive": "sphere", "name": "Form",
             "size": [1.6, 1.6, 1.6], "translation": [0, 0.8, 0],
             "segments": 24})
    kiln.op({"op": "create", "primitive": "plane", "name": "Sheet",
             "size": [3.0, 1, 3.0], "translation": [0, 2.3, 0]})
    kiln.op({"op": "subdivide", "cuts": 12})
    kiln.op({"op": "cloth_preset_apply", "name": "Drape",
             "preset": "cotton_garment", "target": "Sheet",
             "collider": "Form"})
    drape = kiln.op({"op": "cloth_drape_run", "body": "Drape",
                     "steps": 240, "iterations": 20})["data"]
    assert drape["converged"] is True
    assert drape["self_collision"] is True
    assert drape["self_separation"] == pytest.approx(0.02)
    assert drape["self_violating_pairs_after"] == 0
    assert drape["self_max_penetration_after"] == 0
    assert drape["after"]["interpenetrating_vertices"] == 0
    report = kiln.op({"op": "cloth_self_collision_report",
                      "body": "Drape"})["data"]
    assert report["resolved"] is True


def test_refusals_by_name(kiln):
    _planted_layers(kiln)
    with pytest.raises(OpFailed) as exc:
        kiln.op({"op": "cloth_self_collision_report", "body": "Nope"})
    assert "no cloth body named" in str(exc.value)
    with pytest.raises(OpFailed) as exc:
        kiln.op({"op": "cloth_self_collision_report",
                 "body": "Layers", "separation": 0})
    assert "separation must be in" in str(exc.value)
    with pytest.raises(OpFailed) as exc:
        kiln.op({"op": "cloth_self_collision_resolve",
                 "body": "Layers", "iterations": 0})
    assert "iterations must be in" in str(exc.value)
    with pytest.raises(OpFailed) as exc:
        kiln.op({"op": "cloth_self_collision_resolve",
                 "body": "Layers", "tolerance": 0})
    assert "tolerance must be in" in str(exc.value)
    # Zero-thickness body: separation undefined, refused by name
    # unless the caller declares a separation.
    kiln.op({"op": "cloth_body_set", "body": "Layers",
             "thickness": 0})
    with pytest.raises(OpFailed) as exc:
        kiln.op({"op": "cloth_self_collision_report",
                 "body": "Layers"})
    assert "separation must be in" in str(exc.value)
    ok = kiln.op({"op": "cloth_self_collision_report",
                  "body": "Layers", "separation": 0.02})["data"]
    assert ok["separation"] == pytest.approx(0.02)
