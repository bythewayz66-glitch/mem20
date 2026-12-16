"""v7 slice 4 — debris contact (real solvers).

Settling used to end at analytic ballistic motion to a flat plane:
pieces could land inside each other, closest-pair distance reported
not solved. Now settled debris resolves against the ground and
itself: PCA-OBB pieces (conservative for shards, exact for cubes),
position-based dynamics (gravity substeps, contact friction
damping) so piles topple, spread and stack, Gauss-Seidel SAT MTV
projection split by inverse mass, support drop for unsupported
pieces. Positional only — no rotation — a
stacking solver, not rigid-body dynamics, and reports say so.
Two new ops: debris_contact_report, debris_contact_resolve.
1276 -> 1278, AI-only 1006 -> 1008.

Acceptance: shards dropped at speed 0 into the same footprint stack
into a pile with measured penetration ~0; a planted interpenetration
is named by report and audit, then resolved; a second body's debris
stacks against the first body's settled pile as static obstacles;
the same sequence replays to identical numbers.
"""

from __future__ import annotations

import pytest

from mem20kilnz.errors import OpFailed


def op(kiln, payload):
    return kiln.op(payload)["data"]


def _wall(kiln, name="Wall", material="stone", seed=7):
    kiln.op({"op": "create", "primitive": "cube", "name": name,
             "size": [4.0, 3.0, 0.4]})
    op(kiln, {"op": "destruction_body_declare", "name": name + "Body",
              "target": name, "material": material, "seed": seed})
    op(kiln, {"op": "fracture_generate", "body": name + "Body"})
    hit = op(kiln, {"op": "damage_apply", "body": name + "Body",
                    "kind": "impact", "magnitude": 60})
    spawned = op(kiln, {"op": "debris_spawn", "body": name + "Body",
                        "speed": 0.0})
    assert spawned["spawned"] == hit["cells_detached"] > 0
    return hit


def test_op_surface(kiln):
    assert kiln.ping()["ops"] == 1393
    names = kiln.op_names()
    assert "debris_contact_report" in names
    assert "debris_contact_resolve" in names


def test_dropped_shards_stack_without_penetration(kiln):
    kiln.reset()
    _wall(kiln)
    settled = op(kiln, {"op": "debris_settle", "body": "WallBody"})
    assert settled["settled_frac"] == 1.0
    # Contact resolution rode along with settle.
    assert settled["max_penetration"] <= 1e-3
    assert settled["penetrating_pairs"] == 0
    assert settled["contact_count"] > 0
    assert settled["ground_contacts"] > 0
    # Speed 0: every shard landed in the wall footprint, so the
    # solver must have stacked them, not spread them on the plane.
    assert settled["pile_height"] > 1.0
    assert settled["supported_frac"] > 0.8

    report = op(kiln, {"op": "debris_contact_report", "body": "WallBody"})
    assert report["resolved"] is True
    assert report["max_penetration"] <= 1e-3
    assert abs(report["pile_height"] - settled["pile_height"]) < 1e-6

    stability = op(kiln, {"op": "dynamics_stability_report",
                          "body": "WallBody"})
    assert stability["stable"] is True
    assert stability["max_penetration"] <= 1e-3
    assert stability["pile_height"] > 1.0


def test_planted_penetration_named_and_resolved(kiln):
    kiln.reset()
    _wall(kiln)
    op(kiln, {"op": "debris_settle", "body": "WallBody"})
    report = op(kiln, {"op": "debris_contact_report", "body": "WallBody"})
    victim = report["worst_pair"][0]
    assert victim
    # Shove one settled shard down into the pile.
    kiln.op({"op": "translate", "target": victim, "delta": [0, -0.35, 0]})
    planted = op(kiln, {"op": "debris_contact_report", "body": "WallBody"})
    assert planted["resolved"] is False
    assert planted["max_penetration"] > 0.05
    assert planted["penetrating_pairs"] >= 1 or planted["ground_penetration"] > 0.05

    audit = op(kiln, {"op": "destruction_audit", "body": "WallBody"})
    issues = [i["issue"] for i in audit["bodies"][0]["issues"]]
    assert "debris_interpenetration" in issues

    fixed = op(kiln, {"op": "debris_contact_resolve", "body": "WallBody"})
    assert fixed["max_penetration_before"] > 0.05
    assert fixed["max_penetration"] <= 1e-3
    assert fixed["converged"] is True
    assert fixed["pieces_moved"] >= 1

    audit = op(kiln, {"op": "destruction_audit", "body": "WallBody"})
    issues = [i["issue"] for i in audit["bodies"][0]["issues"]]
    assert "debris_interpenetration" not in issues


def test_second_body_stacks_on_first_pile(kiln):
    kiln.reset()
    _wall(kiln, "Wall")
    first = op(kiln, {"op": "debris_settle", "body": "WallBody"})
    # Identical second wall in the same footprint: its debris lands
    # inside the first pile and must stack against it as static
    # obstacles, not interpenetrate it.
    _wall(kiln, "Wall2")
    second = op(kiln, {"op": "debris_settle", "body": "Wall2Body"})
    assert second["max_penetration"] <= 1e-3
    assert second["pile_height"] > first["pile_height"]

    both = op(kiln, {"op": "debris_contact_report"})
    assert both["resolved"] is True
    assert both["contact_pieces"] == (
        first["contact_pieces"] + second["contact_pieces"])


def test_contact_replay_is_deterministic(kiln):
    results = []
    for _ in range(2):
        kiln.reset()
        _wall(kiln)
        settled = op(kiln, {"op": "debris_settle", "body": "WallBody"})
        results.append((settled["pile_height"],
                        settled["max_penetration"],
                        settled["contact_count"],
                        settled["supported_frac"],
                        settled["contact_pieces_moved"]))
    assert results[0] == results[1]
    # Re-resolving a settled pile stays resolved and near-identical
    # (gravity re-settles wedged pieces slightly; penetration does
    # not come back).
    again = op(kiln, {"op": "debris_contact_resolve", "body": "WallBody"})
    assert again["max_penetration"] <= 1e-3
    assert abs(again["pile_height"] - results[0][0]) < 0.25


def test_contact_refuses_by_name(kiln):
    kiln.reset()
    with pytest.raises(OpFailed):
        op(kiln, {"op": "debris_contact_report", "body": "NopeBody"})
    with pytest.raises(OpFailed):
        op(kiln, {"op": "debris_contact_resolve", "body": "NopeBody"})
    _wall(kiln)
    with pytest.raises(OpFailed):
        op(kiln, {"op": "debris_contact_resolve", "body": "WallBody",
                  "iterations": 0})
    with pytest.raises(OpFailed):
        op(kiln, {"op": "debris_contact_resolve", "body": "WallBody",
                  "tolerance": 1.0})
