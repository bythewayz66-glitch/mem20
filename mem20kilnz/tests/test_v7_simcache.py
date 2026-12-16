"""v7 slice 6 — physics & simulation caches domain.

Second audit-domain slice: the Blender gap audit's physics &
simulation caches domain (25 of the top-200) filled with native
instruments, not Blender's tools. Cache CRUD/toggles struck as
rebranding; what survived is trust measurement over Kilnz's real
solvers: hash-chained caches (debris/water/cloth), integrity scan,
source-fingerprint staleness, replay verification against live
state, frame diffing, memory budget/prune, truncate-or-rebake
repair, mass properties from the real mesh, momentum/energy,
solver-state and composed domain audit/repair.
16 new own-design ops: 1295 -> 1311, AI-only 1025 -> 1041.

Acceptance: a water bake steps the real sim and replays clean;
stepping the source afterwards makes staleness measured, repair
re-bakes it fresh; a debris cache captures pre/post settle;
two bakes across a source step diverge at frame 0 measured;
mass of a known cube matches density x
measured volume; prune evicts to budget; refusals by name.
"""

from __future__ import annotations

import pytest

from mem20kilnz.errors import OpFailed


def op(kiln, payload):
    return kiln.op(payload)["data"]


def _lake(kiln):
    kiln.reset()
    op(kiln, {"op": "water_body_declare", "name": "Lake1",
              "kind": "lake", "width": 20, "depth": 14, "seed": 7})
    op(kiln, {"op": "water_surface_generate", "water": "Lake1"})
    op(kiln, {"op": "splash_emit", "water": "Lake1",
              "speed": 4, "x": 0, "z": 0})


def _wall(kiln):
    kiln.reset()
    kiln.op({"op": "create", "primitive": "cube", "name": "Wall",
             "size": [4.0, 3.0, 0.4]})
    op(kiln, {"op": "destruction_body_declare", "name": "WallBody",
              "target": "Wall", "material": "stone", "seed": 7})
    op(kiln, {"op": "fracture_generate", "body": "WallBody"})
    op(kiln, {"op": "damage_apply", "body": "WallBody",
              "kind": "impact", "magnitude": 60})
    op(kiln, {"op": "debris_spawn", "body": "WallBody", "speed": 0.0})


def test_op_surface(kiln):
    assert kiln.ping()["ops"] == 1542
    names = kiln.op_names()
    for n in ("sim_cache_bake", "sim_cache_integrity_report",
              "sim_cache_staleness_report", "sim_cache_replay_verify",
              "mass_property_report", "physics_domain_audit",
              "physics_domain_repair_pass"):
        assert n in names


def test_water_bake_integrity_replay_and_staleness(kiln):
    _lake(kiln)
    baked = op(kiln, {"op": "sim_cache_bake", "kind": "water",
                      "source": "Lake1", "name": "LakeCache",
                      "frames": 8, "dt": 0.033})
    assert baked["frames"] == 8
    assert baked["values_per_frame"] > 0
    assert baked["bytes"] > 0
    integ = op(kiln, {"op": "sim_cache_integrity_report",
                      "cache": "LakeCache"})
    assert integ["integrity_ok"] is True
    assert integ["first_bad_frame"] == -1
    stale = op(kiln, {"op": "sim_cache_staleness_report",
                      "cache": "LakeCache"})
    assert stale["stale"] is False
    replay = op(kiln, {"op": "sim_cache_replay_verify",
                       "cache": "LakeCache"})
    assert replay["verified"] is True
    assert replay["live_drift_max"] <= 1e-6
    frame = op(kiln, {"op": "sim_cache_frame_report",
                      "cache": "LakeCache", "frame": 7})
    assert frame["delta_vs_prev"]["max_abs"] >= 0
    # Advance the source: staleness becomes measured, not guessed.
    op(kiln, {"op": "water_sim_step", "water": "Lake1", "steps": 30})
    stale2 = op(kiln, {"op": "sim_cache_staleness_report",
                       "cache": "LakeCache"})
    assert stale2["stale"] is True
    audit = op(kiln, {"op": "physics_domain_audit"})
    assert any(i["issue"] == "cache_stale" for i in audit["issues"])
    repaired = op(kiln, {"op": "sim_cache_repair",
                         "cache": "LakeCache", "mode": "auto"})
    assert repaired["action"] == "rebaked"
    assert repaired["before"]["stale"] is True
    assert repaired["after"]["stale"] is False
    assert repaired["after"]["integrity_ok"] is True


def test_debris_bake_pre_post_settle_and_momentum(kiln):
    _wall(kiln)
    before = op(kiln, {"op": "momentum_energy_report", "body": "WallBody"})
    assert before["pieces"] > 0
    assert before["total_mass"] > 0
    baked = op(kiln, {"op": "sim_cache_bake", "kind": "debris",
                      "source": "WallBody", "name": "WallCache",
                      "frames": 2})
    assert baked["frames"] == 2
    assert baked["values_per_frame"] == before["pieces"] * 3
    after = op(kiln, {"op": "momentum_energy_report", "body": "WallBody"})
    assert after["settled_pieces"] == after["pieces"]
    assert after["kinetic_energy"] == 0
    assert after["momentum"] == [0, 0, 0]
    # Wall is origin-centred (spawn centres span negative y);
    # settled pile rests on the ground plane: PE is positive
    # and changed measurably.
    assert after["potential_energy"] > 0
    assert after["potential_energy"] != before["potential_energy"]
    replay = op(kiln, {"op": "sim_cache_replay_verify",
                       "cache": "WallCache"})
    assert replay["verified"] is True
    cmp_same = op(kiln, {"op": "sim_cache_compare",
                         "cache": "WallCache", "other": "WallCache"})
    assert cmp_same["identical"] is True
    assert cmp_same["first_divergent_frame"] == -1


def test_mass_property_known_cube(kiln):
    kiln.reset()
    kiln.op({"op": "create", "primitive": "cube", "name": "Block",
             "size": [2.0, 1.0, 1.0]})
    m = op(kiln, {"op": "mass_property_report", "target": "Block",
                  "density": 2600})
    assert m["watertight"] is True
    assert m["volume"] == pytest.approx(2.0, rel=1e-4)
    assert m["mass"] == pytest.approx(5200.0, rel=1e-4)
    assert m["centroid"] is not None
    assert all(v > 0 for v in m["inertia_box"])


def test_budget_and_prune(kiln):
    _lake(kiln)
    op(kiln, {"op": "sim_cache_bake", "kind": "water", "source": "Lake1",
              "name": "A", "frames": 4, "dt": 0.033})
    op(kiln, {"op": "sim_cache_bake", "kind": "water", "source": "Lake1",
              "name": "B", "frames": 4, "dt": 0.033})
    budget = op(kiln, {"op": "sim_budget_report"})
    assert budget["caches"] == 2
    assert budget["total_bytes"] > 0
    assert budget["over_budget"] is False
    one = budget["total_bytes"] // 2 + 1
    pruned = op(kiln, {"op": "sim_cache_prune", "budget_bytes": one})
    assert pruned["evicted"] == ["A"]
    assert pruned["remaining"] == 1
    assert pruned["bytes_after"] <= one


def test_solver_and_domain_audit_clean(kiln):
    _wall(kiln)
    op(kiln, {"op": "debris_settle", "body": "WallBody"})
    audit = op(kiln, {"op": "solver_state_audit"})
    assert audit["healthy"] is True
    domain = op(kiln, {"op": "physics_domain_audit"})
    assert domain["healthy"] is True
    repair = op(kiln, {"op": "physics_domain_repair_pass"})
    assert repair["issues_before"] == 0
    assert repair["healthy"] is True


def test_refusals_by_name(kiln):
    _lake(kiln)
    with pytest.raises(OpFailed):
        kiln.op({"op": "sim_cache_bake", "kind": "water",
                 "source": "Nope", "frames": 2})
    with pytest.raises(OpFailed):
        kiln.op({"op": "sim_cache_bake", "kind": "lava",
                 "source": "Lake1", "frames": 2})
    with pytest.raises(OpFailed):
        kiln.op({"op": "sim_cache_bake", "kind": "water",
                 "source": "Lake1", "frames": 9999})
    with pytest.raises(OpFailed):
        kiln.op({"op": "sim_cache_integrity_report", "cache": "Ghost"})
    with pytest.raises(OpFailed):
        kiln.op({"op": "mass_property_report", "target": "Ghost"})
    with pytest.raises(OpFailed):
        kiln.op({"op": "sim_cache_prune", "budget_bytes": -5})
    op(kiln, {"op": "sim_cache_bake", "kind": "water", "source": "Lake1",
              "name": "C", "frames": 2, "dt": 0.033})
    with pytest.raises(OpFailed):
        kiln.op({"op": "sim_cache_frame_report", "cache": "C",
                 "frame": 99})


def test_compare_divergent_bakes(kiln):
    _lake(kiln)
    op(kiln, {"op": "sim_cache_bake", "kind": "water", "source": "Lake1",
              "name": "Early", "frames": 4, "dt": 0.033})
    op(kiln, {"op": "water_sim_step", "water": "Lake1", "steps": 60})
    op(kiln, {"op": "sim_cache_bake", "kind": "water", "source": "Lake1",
              "name": "Late", "frames": 4, "dt": 0.033})
    cmp_ = op(kiln, {"op": "sim_cache_compare", "cache": "Early",
                     "other": "Late"})
    assert cmp_["identical"] is False
    assert cmp_["first_divergent_frame"] == 0
    assert cmp_["worst_rms"] > 0
