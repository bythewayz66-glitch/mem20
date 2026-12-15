"""v3.0 P13 slice 4 — Family D: agent protocol (D01-D30).

Family D is the contract agents talk to each other through — no
network, no server, no second process: "multi-agent" means named
actors (the ``actor`` field) or session ids sharing one engine.
Locks and leases are enforced in the dispatcher for actor-tagged
ops; ops with no actor are anonymous and are blocked while a write
lock is held. Time is a logical tick, +1 per successfully applied
mutating op (counted from ``Document::undo_seq`` growth, so failed
ops never advance it; a ``mutated: false`` data flag also suppresses
the tick). Lease TTL is in ticks (ops), not seconds. Receipts are
content-addressed FNV-1a hash chains over the journal and are
UNSIGNED in-engine; signing is the Python layer's job, the same
split as ``prov_braid_commit`` — the proposal says "signed receipts"
and the engine provides unsigned receipts with signing as the Python
layer's job, recorded here and in RPC.md as a deviation rather than
a missing feature. Counts are triangles, not stored faces — a unit
cube is 12 triangles, 6 stored faces — because that is the unit
budgets are written in and the unit Family C's semantic diff counts.

Ground truth recorded here so a regression has to argue with a number:

- Registry: Family D is 30/30 built; novel built is 255 (16 A + 20 B
  + 20 C + 30 D + 20 E + 20 F + 20 G + 18 H + 18 I + 20 J + 10 K + 43 L). Op surface is 1124 (466 + 13 P6 animation ops + 10 P8 curve/text/metaball/cloud ops + 5 P12 physics ops + 8 P14 sequencer/tracking ops + 12 P15 FreeCAD-tail ops + 7 beyond-v3.0 collab ops + 7 beyond-v3.0 marketplace ops + 1 beyond-v3.0 manufacture-kernel op + 3 v4.5 kernel ops + 2 v4.5 neural ops + 6 v4.5 beauty ops + 22 v5 lens ops + 11 v5 reflib ops + 8 v5 refinement ops + 31 v5 protocol/verification ops + 28 v5 UV-flow ops + 28 v5 transmission ops + 28 v5 detail-field ops + 28 v5 intent/planning ops + 28 v5 provenance/merge ops + 28 v5 manufacture/CAM ops + 28 v5 interop/scene/lighting ops + 28 v5 neural-depth ops + 28 v5 grooming ops + 28 v5 cloth/soft-body ops + 34 v6 animation-depth ops + 34 v6 world-building ops).
- A default unit sphere (segments 24) is 528 triangles, 288 stored
  faces, 266 vertices. A default unit cube is 12 triangles, 8
  vertices, volume 1.0.
- The opset version is ``1:1270:fnv1a:d07192b40ee90b80``.
- The error taxonomy has 10 classes: E_NOT_FOUND, E_VALIDATION,
  E_PRECONDITION, E_LOCK, E_LEASE, E_READONLY, E_BUDGET, E_IO,
  E_TIMEOUT, E_INTERNAL.
- The inner op of ``proto_idempotency``, ``proto_preconditions``,
  ``proto_postconditions`` and ``proto_cost_estimate`` is ``inner``,
  not ``op`` — a nested op under ``op`` is a duplicate JSON key and
  cannot be addressed (the pre-fix design crashed the engine on a
  non-string ``op`` kind; the dispatcher now fails that gracefully).
- Job, plan and checkpoint ids are the caller's when given
  (job<N> / plan<N> / cp<N> when omitted); a duplicate id is refused.
- Decimate is selection-based: budget and constraint plans are
  ``[select, decimate]``.
- The QEM decimator stops when no legal collapse remains rather than
  forcing a target, so the budget solver measures on a clone and
  reports the closest miss honestly instead of promising a ratio.
"""
from __future__ import annotations

import hashlib
import json
import struct
from pathlib import Path

import pytest

from mem20kilnz.errors import OpFailed

FAMILY_D_OPS = (
    "proto_schema", "proto_capabilities", "proto_gap",
    "proto_transaction", "proto_dry_run", "proto_idempotency",
    "proto_preconditions", "proto_postconditions", "proto_invariants",
    "proto_readonly", "proto_fork", "proto_lock", "proto_lease",
    "proto_cost_estimate", "proto_budget_plan", "proto_constraint_solve",
    "proto_parallel_partition", "proto_partial_failure",
    "proto_checkpoint", "proto_job", "proto_stream", "proto_dep_resolve",
    "proto_error_taxonomy", "proto_self_describing_error", "proto_status",
    "proto_namespace", "proto_receipt", "proto_plan_apply",
    "proto_cost_benefit", "proto_opset_version",
)


def _cube(kiln, name: str = "Cube"):
    kiln.op({"op": "new"})
    kiln.op({"op": "create", "primitive": "cube", "name": name})


def _sphere(kiln, name: str = "Ball"):
    kiln.op({"op": "new"})
    kiln.op({"op": "create", "primitive": "sphere", "name": name})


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


def _sha256(path: Path) -> str:
    return hashlib.sha256(path.read_bytes()).hexdigest()


def _status(kiln) -> dict:
    return kiln.op({"op": "proto_status"})["data"]


def _check(data: dict, name: str) -> dict:
    for c in data["checks"]:
        if c["name"] == name:
            return c
    raise AssertionError(f"no check named {name!r} in {data['checks']}")


# ---------------------------------------------------------------------------
# Registry and op surface.
# ---------------------------------------------------------------------------


def test_d_registry_counts(kiln):
    status = kiln.op({"op": "p13_status"})["data"]
    assert status["novel"] == {"total": 255, "built": 255}
    assert status["parity"] == {"total": 62, "built": 0}
    assert status["tracked"] == 317
    assert status["built"] == 255
    assert status["families"]["D"] == {"total": 30, "built": 30, "novel": True}
    fam_d = kiln.op({"op": "p13_list", "family": "D"})["data"]
    assert fam_d["count"] == 30
    assert fam_d["built"] == 30
    assert [f["id"] for f in fam_d["features"]] == ["D%02d" % i for i in range(1, 31)]
    assert all(f["status"] == "built" for f in fam_d["features"])
    assert all(f["ops"] for f in fam_d["features"]), "a built feature names its op"
    built = kiln.op({"op": "p13_list", "status": "built"})["data"]
    assert built["count"] == 255
    assert {f["family"] for f in built["features"]} == {"A", "B", "C", "D", "E", "F", "G", "H", "I", "J", "K", "L"}


def test_d_op_surface_502(kiln):
    assert kiln.ping()["ops"] == 1270
    # v6.0.0 (Dec 14, 2026): product version rides ping/initialize as
    # engine_version; wire-protocol version stays 1.
    assert kiln.ping()["engine_version"] == "6.0.0"
    assert kiln.ping()["version"] == 1
    names = kiln.op_names()
    for name in FAMILY_D_OPS:
        assert name in names, name


# ---------------------------------------------------------------------------
# D01-D03: schema, capabilities, gap.
# ---------------------------------------------------------------------------


def test_d01_schema_for_create_is_full(kiln):
    data = kiln.op({"op": "proto_schema", "name": "create"})["data"]
    assert data["op"] == "create"
    assert data["schema"]["parameter_coverage"] == "full"
    assert data["schema"]["properties"]["primitive"]["type"] == "string"
    assert "name" in data["schema"]["properties"]
    cov = data["coverage"]
    assert cov == {"ops_generic": 1222, "ops_with_tables": 48, "total_ops": 1270}


def test_d01_schema_for_unknown_op_is_generic(kiln):
    data = kiln.op({"op": "proto_schema", "name": "boolean"})["data"]
    assert data["schema"]["parameter_coverage"] == "generic"
    assert data["coverage"]["total_ops"] == 1270


def test_d02_capabilities_split_supported_and_missing(kiln):
    data = kiln.op({"op": "proto_capabilities",
                    "requested": ["create", "fly", "decimat"]})["data"]
    assert "create" in data["supported"]
    assert data["missing"] == ["fly", "decimat"]
    assert data["opset_ops"] == 1270
    assert data["opset_hash"] == "fnv1a:d07192b40ee90b80"
    sug = {s["name"]: s["suggestion"] for s in data["suggestions"]}
    assert sug["decimat"] == "decimate"
    assert sug["fly"] == "fill"


def test_d03_gap_names_the_nearest_op(kiln):
    data = kiln.op({"op": "proto_gap", "ops": ["fly", "decimat"]})["data"]
    assert data["count"] == 2
    gaps = {g["name"]: g["suggestion"] for g in data["gaps"]}
    assert gaps == {"fly": "fill", "decimat": "decimate"}
    dists = {g["name"]: g["distance"] for g in data["gaps"]}
    assert dists == {"fly": 2, "decimat": 1}


def test_d03_gap_mines_a_quoted_name_from_a_message(kiln):
    data = kiln.op({"op": "proto_gap", "message": "use the 'fly' op"})["data"]
    assert data["count"] == 1
    assert data["gaps"][0]["name"] == "fly"
    assert data["gaps"][0]["suggestion"] == "fill"
    with pytest.raises(OpFailed) as exc:
        kiln.op({"op": "proto_gap", "message": "use the fly op"})
    assert "no unknown op name given" in str(exc.value)


# ---------------------------------------------------------------------------
# D04-D06: transaction, dry run, idempotency.
# ---------------------------------------------------------------------------


def test_d04_transaction_applies_a_sequence_atomically(kiln):
    kiln.op({"op": "new"})
    data = kiln.op({"op": "proto_transaction", "ops": [
        {"op": "create", "primitive": "cube", "name": "Cube"},
        {"op": "translate", "target": "Cube", "delta": [1, 0, 0]},
    ]})["data"]
    assert data["applied"] == 2
    st = _status(kiln)
    assert st["ok"] is True
    assert st["metrics"]["meshes"] == 1
    # The tick counts every successfully applied mutating op including
    # the wrapper: 2 inner ops + the transaction itself.
    assert st["tick"] == 3


def test_d04_transaction_rolls_back_on_failure(kiln):
    kiln.op({"op": "new"})
    with pytest.raises(OpFailed):
        kiln.op({"op": "proto_transaction", "ops": [
            {"op": "create", "primitive": "cube", "name": "Cube"},
            {"op": "fly"},
        ]})
    st = _status(kiln)
    assert st["metrics"]["meshes"] == 0
    assert st["tick"] == 0


def test_d04_empty_transaction_changes_nothing(kiln):
    _cube(kiln)
    data = kiln.op({"op": "proto_transaction", "ops": []})["data"]
    assert data["applied"] == 0
    assert data["mutated"] is False
    assert _status(kiln)["tick"] == 1


def test_d05_dry_run_leaves_the_live_scene_untouched(kiln):
    kiln.op({"op": "new"})
    data = kiln.op({"op": "proto_dry_run", "ops": [
        {"op": "create", "primitive": "cube", "name": "Cube"},
        {"op": "translate", "target": "Cube", "delta": [1, 0, 0]},
    ]})["data"]
    assert data["live_unchanged"] is True
    assert data["metrics_after"]["meshes"] == 1
    assert _status(kiln)["metrics"]["meshes"] == 0
    assert _status(kiln)["tick"] == 0


def test_d05_dry_run_never_writes_a_file(kiln, tmp_path):
    kiln.op({"op": "new"})
    target = tmp_path / "dry.obj"
    data = kiln.op({"op": "proto_dry_run", "ops": [
        {"op": "create", "primitive": "cube", "name": "Cube"},
        {"op": "export_obj", "path": str(target)},
    ]})["data"]
    assert data["live_unchanged"] is True
    assert not target.exists()


def test_d06_idempotency_keyed_retry_returns_the_receipt(kiln):
    kiln.op({"op": "new"})
    first = kiln.op({"op": "proto_idempotency", "key": "build-1",
                     "inner": {"op": "create", "primitive": "cube", "name": "Cube"}})["data"]
    assert first["duplicate"] is False
    assert first["applied"] is True
    second = kiln.op({"op": "proto_idempotency", "key": "build-1",
                      "inner": {"op": "create", "primitive": "cube", "name": "Cube"}})["data"]
    assert second["duplicate"] is True
    assert second["applied"] is False
    assert second["mutated"] is False
    assert second["receipt"] == first["receipt"]
    assert _status(kiln)["metrics"]["meshes"] == 1
    # The wrapper ticks as well as its inner op, and the duplicate
    # does not advance the tick further.
    assert _status(kiln)["tick"] == 2


def test_d06_idempotency_unkeyed_retry_is_a_duplicate(kiln):
    kiln.op({"op": "new"})
    inner = {"op": "create", "primitive": "cube", "name": "Cube"}
    kiln.op({"op": "proto_idempotency", "inner": inner})
    second = kiln.op({"op": "proto_idempotency", "inner": inner})["data"]
    assert second["duplicate"] is True
    assert _status(kiln)["metrics"]["meshes"] == 1


def test_d06_idempotency_same_op_from_two_actors_is_two_submissions(kiln):
    kiln.op({"op": "new"})
    kiln.op({"op": "proto_idempotency",
             "inner": {"op": "create", "primitive": "cube", "name": "Cube", "actor": "alice"}})
    second = kiln.op({"op": "proto_idempotency",
                      "inner": {"op": "create", "primitive": "cube", "name": "Cube", "actor": "bob"}})["data"]
    assert second["duplicate"] is False


# ---------------------------------------------------------------------------
# D07-D09: preconditions, postconditions, invariants.
# ---------------------------------------------------------------------------


def test_d07_preconditions_catch_a_missing_mesh(kiln):
    kiln.op({"op": "new"})
    data = kiln.op({"op": "proto_preconditions",
                    "inner": {"op": "decimate", "ratio": 0.5}})["data"]
    assert data["op"] == "decimate"
    assert data["checked"] is True
    assert data["ok"] is False
    assert _check(data, "mesh_exists")["satisfied"] is False
    assert _check(data, "mesh_exists")["fix_op"] == "create"
    assert _status(kiln)["tick"] == 0


def test_d07_preconditions_catch_a_taken_name(kiln):
    _cube(kiln)
    data = kiln.op({"op": "proto_preconditions",
                    "inner": {"op": "create", "primitive": "cube", "name": "Cube"}})["data"]
    assert data["ok"] is False
    assert _check(data, "name_free")["satisfied"] is False


def test_d07_preconditions_pass_when_everything_holds(kiln):
    _sphere(kiln)
    data = kiln.op({"op": "proto_preconditions",
                    "inner": {"op": "decimate", "ratio": 0.5}})["data"]
    assert data["ok"] is True
    assert all(c["satisfied"] for c in data["checks"])


def test_d08_postconditions_verify_a_create_on_a_clone(kiln):
    kiln.op({"op": "new"})
    data = kiln.op({"op": "proto_postconditions",
                    "inner": {"op": "create", "primitive": "cube", "name": "Cube"}})["data"]
    assert data["op"] == "create"
    assert data["checked"] is True
    assert data["ok"] is True
    assert all(c["satisfied"] for c in data["checks"])
    assert _status(kiln)["metrics"]["meshes"] == 0


def test_d09_invariants_list_and_check(kiln):
    listed = kiln.op({"op": "proto_invariants", "action": "list"})["data"]
    assert listed["invariants"] == ["watertight", "no_degenerate", "finite",
                                    "non_empty", "valid_materials"]
    _cube(kiln)
    data = kiln.op({"op": "proto_invariants", "action": "lint"})["data"]
    assert data["checked"] is True
    assert all(c["passed"] for c in data["checks"])
    assert {c["name"] for c in data["checks"]} == set(listed["invariants"])
    one = kiln.op({"op": "proto_invariants", "action": "check",
                   "invariant": "watertight"})["data"]
    assert one["checked"] is True
    assert len(one["checks"]) == 1
    assert one["checks"][0]["name"] == "watertight"
    assert one["checks"][0]["passed"] is True


# ---------------------------------------------------------------------------
# D10-D13: readonly sessions, forks, locks, leases.
# ---------------------------------------------------------------------------


def test_d10_readonly_session_blocks_writes_until_ended(kiln):
    kiln.op({"op": "new"})
    kiln.op({"op": "proto_readonly", "action": "start", "session": "review"})
    with pytest.raises(OpFailed) as exc:
        kiln.op({"op": "create", "primitive": "cube", "name": "Cube", "session": "review"})
    assert "read-only" in str(exc.value)
    assert _status(kiln)["metrics"]["meshes"] == 0
    # A read-only op is fine inside the session, and ending the session
    # from inside it is allowed (proto_readonly is exempt).
    assert kiln.op({"op": "proto_status", "session": "review"})["data"]["ok"] is True
    kiln.op({"op": "proto_readonly", "action": "end", "session": "review"})
    kiln.op({"op": "create", "primitive": "cube", "name": "Cube", "session": "review"})
    assert _status(kiln)["metrics"]["meshes"] == 1


def test_d11_fork_checkout_merge(kiln):
    _cube(kiln)
    kiln.op({"op": "proto_fork", "action": "fork", "branch": "alt"})
    kiln.op({"op": "proto_fork", "action": "checkout", "branch": "alt"})
    kiln.op({"op": "create", "primitive": "sphere", "name": "AltBall"})
    assert _status(kiln)["metrics"]["meshes"] == 2
    kiln.op({"op": "proto_fork", "action": "checkout", "branch": "main"})
    assert _status(kiln)["metrics"]["meshes"] == 1
    data = kiln.op({"op": "proto_fork", "action": "merge", "branch": "alt"})["data"]
    assert data["applied"] == 1
    assert _status(kiln)["metrics"]["meshes"] == 2


def test_d11_merge_conflict_names_the_conflicting_op(kiln):
    _cube(kiln)
    kiln.op({"op": "proto_fork", "action": "fork", "branch": "alt"})
    kiln.op({"op": "proto_fork", "action": "checkout", "branch": "alt"})
    kiln.op({"op": "create", "primitive": "cube", "name": "Shared"})
    kiln.op({"op": "proto_fork", "action": "checkout", "branch": "main"})
    kiln.op({"op": "create", "primitive": "cube", "name": "Shared"})
    with pytest.raises(OpFailed) as exc:
        kiln.op({"op": "proto_fork", "action": "merge", "branch": "alt"})
    assert "Shared" in str(exc.value)
    assert _status(kiln)["metrics"]["meshes"] == 2


def test_d12_scene_lock_blocks_other_actors(kiln):
    kiln.op({"op": "new"})
    kiln.op({"op": "proto_lock", "action": "acquire", "scope": "scene", "owner": "alice"})
    with pytest.raises(OpFailed) as exc:
        kiln.op({"op": "create", "primitive": "cube", "name": "Cube", "actor": "bob"})
    assert "write lock held by 'alice'" in str(exc.value)
    with pytest.raises(OpFailed):
        kiln.op({"op": "create", "primitive": "cube", "name": "Cube"})
    kiln.op({"op": "create", "primitive": "cube", "name": "Cube", "actor": "alice"})
    assert _status(kiln)["metrics"]["meshes"] == 1
    kiln.op({"op": "proto_lock", "action": "release", "scope": "scene", "owner": "alice"})
    kiln.op({"op": "create", "primitive": "sphere", "name": "Ball", "actor": "bob"})
    assert _status(kiln)["metrics"]["meshes"] == 2


def test_d12_mesh_scoped_lock_blocks_only_that_mesh(kiln):
    _cube(kiln)
    kiln.op({"op": "create", "primitive": "sphere", "name": "Ball"})
    kiln.op({"op": "proto_lock", "action": "acquire", "scope": "Cube", "owner": "alice"})
    with pytest.raises(OpFailed):
        kiln.op({"op": "translate", "target": "Cube", "delta": [1, 0, 0], "actor": "bob"})
    kiln.op({"op": "translate", "target": "Ball", "delta": [1, 0, 0], "actor": "bob"})
    kiln.op({"op": "translate", "target": "Cube", "delta": [1, 0, 0], "actor": "alice"})


def test_d13_lease_expires_by_tick(kiln):
    _cube(kiln)
    kiln.op({"op": "proto_lease", "action": "acquire", "scope": "Cube",
             "ttl": 2, "owner": "alice"})
    with pytest.raises(OpFailed):
        kiln.op({"op": "translate", "target": "Cube", "delta": [1, 0, 0], "actor": "bob"})
    # Two mutating ops as the owner advance the tick past the lease
    # (the lease acquire itself may or may not tick; what matters is
    # that the lease no longer blocks once its TTL has passed).
    kiln.op({"op": "translate", "target": "Cube", "delta": [1, 0, 0], "actor": "alice"})
    kiln.op({"op": "translate", "target": "Cube", "delta": [0, 1, 0], "actor": "alice"})
    assert _status(kiln)["tick"] >= 3
    kiln.op({"op": "translate", "target": "Cube", "delta": [0, 0, 1], "actor": "bob"})


def test_d13_lease_renew_extends_from_the_current_tick(kiln):
    _cube(kiln)
    kiln.op({"op": "proto_lease", "action": "acquire", "scope": "Cube",
             "ttl": 1, "owner": "alice"})
    kiln.op({"op": "proto_lease", "action": "renew", "scope": "Cube",
             "ttl": 10, "owner": "alice"})
    kiln.op({"op": "translate", "target": "Cube", "delta": [1, 0, 0], "actor": "alice"})
    kiln.op({"op": "translate", "target": "Cube", "delta": [0, 1, 0], "actor": "alice"})
    with pytest.raises(OpFailed):
        kiln.op({"op": "translate", "target": "Cube", "delta": [0, 0, 1], "actor": "bob"})
    listed = kiln.op({"op": "proto_lease", "action": "list"})["data"]
    assert listed["leases"][0]["owner"] == "alice"
    assert listed["leases"][0]["expires_tick"] > _status(kiln)["tick"]


# ---------------------------------------------------------------------------
# D14-D16: cost estimate, budget plan, constraint solve.
# ---------------------------------------------------------------------------


def test_d14_cost_estimate_create_is_exact(kiln):
    data = kiln.op({"op": "proto_cost_estimate",
                    "inner": {"op": "create", "primitive": "cube"}})["data"]
    assert data["known"] is True
    assert data["op"] == "create"
    assert data["triangles"] == 12
    assert data["vertices"] == 8
    assert data["est_ms"] == pytest.approx(0.12)


def test_d14_cost_estimate_unknown_op_is_honest(kiln):
    data = kiln.op({"op": "proto_cost_estimate", "inner": {"op": "fly"}})["data"]
    assert data["known"] is False
    assert "no cost model for op 'fly'" in data["detail"]


def test_d15_budget_plan_solves_a_sphere_to_300_tris(kiln):
    _sphere(kiln)
    data = kiln.op({"op": "proto_budget_plan", "mesh": "Ball", "max_tris": 300})["data"]
    assert data["current_tris"] == 528
    assert data["fits"] is True
    assert data["predicted_tris"] == 300
    assert data["plan"][0] == {"op": "select", "target": "Ball"}
    assert data["plan"][1]["op"] == "decimate"
    assert 0.0 < data["plan"][1]["ratio"] < 1.0
    # Applying the plan really lands on the budget.
    kiln.ops(data["plan"])
    assert _status(kiln)["metrics"]["faces"] == 300


def test_d15_budget_plan_empty_when_already_fitting(kiln):
    _sphere(kiln)
    data = kiln.op({"op": "proto_budget_plan", "mesh": "Ball", "max_tris": 10000})["data"]
    assert data["fits"] is True
    assert data["plan"] == []
    assert data["predicted_tris"] == 528


def test_d15_budget_plan_below_the_decimate_floor_is_unachievable(kiln):
    _sphere(kiln)
    data = kiln.op({"op": "proto_budget_plan", "mesh": "Ball", "max_tris": 3})["data"]
    assert data["fits"] is False
    assert data["plan"] == []
    assert "floor" in data["reason"]


def test_d16_constraint_solve_splits_a_budget_across_meshes(kiln):
    kiln.op({"op": "new"})
    kiln.op({"op": "create", "primitive": "sphere", "name": "S1"})
    kiln.op({"op": "create", "primitive": "sphere", "name": "S2"})
    data = kiln.op({"op": "proto_constraint_solve",
                    "meshes": [{"name": "S1"}, {"name": "S2"}],
                    "total_tris": 600})["data"]
    assert data["solved"] is True
    assert data["achieved_tris"] <= 600
    targets = {m["mesh"]: m for m in data["per_mesh"]}
    assert targets["S1"]["target"] == targets["S2"]["target"] == 300
    assert all(m["achievable"] for m in data["per_mesh"])
    kiln.ops(data["plan"])
    assert _status(kiln)["metrics"]["faces"] <= 600


def test_d16_constraint_solve_honours_a_per_mesh_cap(kiln):
    kiln.op({"op": "new"})
    kiln.op({"op": "create", "primitive": "sphere", "name": "S1"})
    kiln.op({"op": "create", "primitive": "sphere", "name": "S2"})
    data = kiln.op({"op": "proto_constraint_solve",
                    "meshes": [{"name": "S1", "max_tris": 100}, {"name": "S2"}],
                    "total_tris": 1000})["data"]
    assert data["solved"] is True
    targets = {m["mesh"]: m for m in data["per_mesh"]}
    assert targets["S1"]["target"] == 100
    assert targets["S2"]["target"] == 900
    assert data["achieved_tris"] <= 1000


# ---------------------------------------------------------------------------
# D17-D22: partition, partial failure, checkpoint, job, stream, deps.
# ---------------------------------------------------------------------------


def test_d17_parallel_partition_colours_conflicts(kiln):
    data = kiln.op({"op": "proto_parallel_partition", "ops": [
        {"op": "create", "primitive": "cube", "name": "A"},
        {"op": "create", "primitive": "cube", "name": "B"},
        {"op": "translate", "target": "A", "delta": [1, 0, 0]},
    ]})["data"]
    assert data["parallelizable"] is True
    assert data["partitions"] == [[0, 1], [2]]
    per = data["per_op"]
    assert per[0]["writes"] == ["A"]
    assert per[2]["reads"] == ["A"]
    assert per[2]["partition"] == 1


def test_d18_partial_failure_applies_what_it_can(kiln):
    kiln.op({"op": "new"})
    data = kiln.op({"op": "proto_partial_failure", "ops": [
        {"op": "create", "primitive": "cube", "name": "Cube"},
        {"op": "fly"},
        {"op": "translate", "target": "Cube", "delta": [1, 0, 0]},
    ]})["data"]
    assert data["applied"] == [0, 2]
    assert len(data["failed"]) == 1
    assert data["failed"][0]["index"] == 1
    assert data["failed"][0]["classification"]["fix_op"] == "proto_preconditions"
    assert data["mutated"] is True
    assert _status(kiln)["metrics"]["meshes"] == 1


def test_d18_partial_failure_all_failing_changes_nothing(kiln):
    kiln.op({"op": "new"})
    data = kiln.op({"op": "proto_partial_failure", "ops": [{"op": "fly"}]})["data"]
    assert data["applied"] == []
    assert data["mutated"] is False
    assert _status(kiln)["tick"] == 0


def test_d19_checkpoint_applies_in_steps_and_resumes(kiln):
    kiln.op({"op": "new"})
    kiln.op({"op": "proto_checkpoint", "action": "create", "id": "cp1", "ops": [
        {"op": "create", "primitive": "cube", "name": "Cube"},
        {"op": "translate", "target": "Cube", "delta": [1, 0, 0]},
    ]})
    step = kiln.op({"op": "proto_checkpoint", "action": "apply", "id": "cp1",
                    "count": 1})["data"]
    assert step["applied"] == 1
    assert step["status"] == "paused"
    assert step["total"] == 2
    status = kiln.op({"op": "proto_checkpoint", "action": "status", "id": "cp1"})["data"]
    assert status["status"] == "paused"
    assert status["applied"] == 1
    with pytest.raises(OpFailed) as exc:
        kiln.op({"op": "proto_checkpoint", "action": "apply", "id": "cp1"})
    assert "use resume" in str(exc.value)
    done = kiln.op({"op": "proto_checkpoint", "action": "resume", "id": "cp1"})["data"]
    assert done["applied"] == 2
    assert done["status"] == "done"
    assert _status(kiln)["metrics"]["meshes"] == 1


def test_d19_checkpoint_restart_restores_the_snapshot(kiln):
    kiln.op({"op": "new"})
    kiln.op({"op": "proto_checkpoint", "action": "create", "id": "cp1", "ops": [
        {"op": "create", "primitive": "cube", "name": "Cube"},
    ]})
    kiln.op({"op": "proto_checkpoint", "action": "apply", "id": "cp1"})
    assert _status(kiln)["metrics"]["meshes"] == 1
    restarted = kiln.op({"op": "proto_checkpoint", "action": "restart", "id": "cp1"})["data"]
    assert restarted["applied"] == 0
    assert _status(kiln)["metrics"]["meshes"] == 0


def test_d20_job_steps_one_op_at_a_time(kiln):
    kiln.op({"op": "new"})
    kiln.op({"op": "proto_job", "action": "create", "id": "j1", "ops": [
        {"op": "create", "primitive": "cube", "name": "J"},
        {"op": "translate", "target": "J", "delta": [2, 0, 0]},
    ]})
    step = kiln.op({"op": "proto_job", "action": "step", "id": "j1"})["data"]
    assert step["applied"] == 1
    assert step["status"] == "running"
    step = kiln.op({"op": "proto_job", "action": "step", "id": "j1"})["data"]
    assert step["applied"] == 2
    assert step["status"] == "done"
    assert _status(kiln)["metrics"]["meshes"] == 1


def test_d20_job_cancel_stops_a_non_done_job(kiln):
    kiln.op({"op": "new"})
    kiln.op({"op": "proto_job", "action": "create", "id": "j1", "ops": [
        {"op": "create", "primitive": "cube", "name": "J"},
    ]})
    cancelled = kiln.op({"op": "proto_job", "action": "cancel", "id": "j1"})["data"]
    assert cancelled["message"] == "job 'j1' cancelled"
    with pytest.raises(OpFailed):
        kiln.op({"op": "proto_job", "action": "step", "id": "j1"})


def test_d21_stream_pages_the_journal(kiln):
    _cube(kiln)
    kiln.op({"op": "translate", "target": "Cube", "delta": [1, 0, 0]})
    first = kiln.op({"op": "proto_stream", "what": "journal", "since": 0,
                     "count": 2})["data"]
    assert first["done"] is False
    assert first["next_since"] == 2
    assert len(first["entries"]) == 2
    assert first["entries"][0]["op"]["op"] == "new"
    rest = kiln.op({"op": "proto_stream", "what": "journal", "since": 2,
                    "count": 10})["data"]
    assert rest["done"] is True
    assert rest["next_since"] == -1
    # Two entries: the translate, then the first stream call itself —
    # read-only ops are journaled too, so a stream sees its own
    # predecessors.
    assert len(rest["entries"]) == 2
    assert rest["entries"][0]["op"]["op"] == "translate"
    assert rest["entries"][1]["op"]["op"] == "proto_stream"


def test_d21_stream_lists_meshes(kiln):
    _sphere(kiln)
    data = kiln.op({"op": "proto_stream", "what": "meshes", "since": 0})["data"]
    assert data["done"] is True
    assert len(data["entries"]) == 1
    assert data["entries"][0]["faces"] == 528
    assert data["entries"][0]["vertices"] == 266


def test_d22_dep_resolve_orders_and_runs_atomically(kiln):
    kiln.op({"op": "new"})
    data = kiln.op({"op": "proto_dep_resolve", "ops": [
        {"op": "translate", "target": "Cube", "delta": [1, 0, 0], "depends_on": [1]},
        {"op": "create", "primitive": "cube", "name": "Cube"},
    ]})["data"]
    assert data["order"] == [1, 0]
    assert _status(kiln)["metrics"]["meshes"] == 1
    # 2 inner ops + the dep_resolve wrapper itself.
    assert _status(kiln)["tick"] == 3


def test_d22_dep_resolve_refuses_a_cycle_before_running(kiln):
    kiln.op({"op": "new"})
    with pytest.raises(OpFailed) as exc:
        kiln.op({"op": "proto_dep_resolve", "ops": [
            {"op": "create", "primitive": "cube", "name": "A", "depends_on": [1]},
            {"op": "create", "primitive": "cube", "name": "B", "depends_on": [0]},
        ]})
    assert "cycle" in str(exc.value).lower()
    assert _status(kiln)["metrics"]["meshes"] == 0


# ---------------------------------------------------------------------------
# D23-D30: taxonomy, self-describing errors, status, namespace, receipt,
# plan apply, cost benefit, opset version.
# ---------------------------------------------------------------------------


def test_d23_error_taxonomy_lists_ten_classes(kiln):
    data = kiln.op({"op": "proto_error_taxonomy"})["data"]
    codes = [c["code"] for c in data["classes"]]
    assert codes == ["E_NOT_FOUND", "E_VALIDATION", "E_PRECONDITION",
                     "E_LOCK", "E_LEASE", "E_READONLY", "E_BUDGET",
                     "E_IO", "E_TIMEOUT", "E_INTERNAL"]
    assert all(c["fix_op"] for c in data["classes"])


def test_d23_error_taxonomy_classifies_a_lock_message(kiln):
    data = kiln.op({"op": "proto_error_taxonomy",
                    "message": "scene is locked by alice"})["data"]
    assert len(data["classes"]) == 10
    cls = data["classification"]
    assert cls["code"] == "E_LOCK"
    assert cls["class"] == "lock"
    assert cls["fix_op"] == "proto_lock"
    assert cls["retryable"] is True


def test_d24_self_describing_error_names_a_fix(kiln):
    data = kiln.op({"op": "proto_self_describing_error",
                    "message": "decimate: no mesh"})["data"]
    assert data["error"] == "decimate: no mesh"
    assert data["code"] == "E_NOT_FOUND"
    assert data["class"] == "not_found"
    assert data["fix_op"] == "create"
    assert data["fix"] == {"op": "create", "params": {}}
    assert data["retryable"] is False
    assert data["suggestion"].startswith("Create the missing mesh")


def test_d25_status_verifies_replay_and_invariants(kiln):
    _cube(kiln)
    data = _status(kiln)
    assert data["ok"] is True
    assert data["tick"] == 1
    assert data["journal_entries"] == 2
    checks = {c["name"]: c for c in data["checks"]}
    assert checks["replay"]["passed"] is True
    assert checks["invariants"]["passed"] is True
    assert data["metrics"]["faces"] == 12
    assert data["metrics"]["vertices"] == 8
    assert data["metrics"]["volume"] == pytest.approx(1.0)


def test_d25_status_checks_a_true_claim_and_rejects_a_false_one(kiln):
    _cube(kiln)
    good = kiln.op({"op": "proto_status",
                    "claim": {"meshes": 1, "faces": 12, "tick": 1,
                              "mesh_names": ["Cube"]}})["data"]
    assert good["ok"] is True
    bad = kiln.op({"op": "proto_status", "claim": {"meshes": 2}})["data"]
    assert bad["ok"] is False
    failed = [c for c in bad["checks"] if not c["passed"]]
    assert any(c["name"] == "claim.meshes" for c in failed)


def test_d25_status_subset_checks(kiln):
    _cube(kiln)
    data = kiln.op({"op": "proto_status", "checks": ["invariants"]})["data"]
    assert [c["name"] for c in data["checks"]] == ["invariants"]
    with pytest.raises(OpFailed):
        kiln.op({"op": "proto_status", "checks": ["nope"]})


def test_d26_namespace_assign_renames_mesh_and_nodes(kiln):
    _cube(kiln)
    kiln.op({"op": "proto_namespace", "action": "create", "namespace": "alice"})
    data = kiln.op({"op": "proto_namespace", "action": "assign",
                    "namespace": "alice", "mesh": "Cube"})["data"]
    assert data["namespace"] == "alice"
    streamed = kiln.op({"op": "proto_stream", "what": "meshes", "since": 0})["data"]
    assert streamed["entries"][0]["name"] == "alice/Cube"


def test_d26_namespace_delete_fails_while_members_remain(kiln):
    _cube(kiln)
    kiln.op({"op": "proto_namespace", "action": "create", "namespace": "alice"})
    kiln.op({"op": "proto_namespace", "action": "assign",
             "namespace": "alice", "mesh": "Cube"})
    with pytest.raises(OpFailed) as exc:
        kiln.op({"op": "proto_namespace", "action": "delete", "namespace": "alice"})
    assert "member" in str(exc.value).lower()
    listed = kiln.op({"op": "proto_namespace", "action": "list"})["data"]
    assert listed["namespaces"][0]["name"] == "alice"
    assert listed["namespaces"][0]["members"] == ["alice/Cube"]


def test_d26_namespace_create_prefixes_new_nodes(kiln):
    kiln.op({"op": "new"})
    kiln.op({"op": "proto_namespace", "action": "create", "namespace": "alice"})
    kiln.op({"op": "create", "primitive": "cube", "name": "Box",
             "namespace": "alice"})
    streamed = kiln.op({"op": "proto_stream", "what": "meshes", "since": 0})["data"]
    assert streamed["entries"][0]["name"] == "alice/Box"


def test_d27_receipt_chain_links_entries(kiln):
    _cube(kiln)
    kiln.op({"op": "translate", "target": "Cube", "delta": [1, 0, 0]})
    r0 = kiln.op({"op": "proto_receipt", "journal_index": 0})["data"]
    r1 = kiln.op({"op": "proto_receipt", "journal_index": 1})["data"]
    r2 = kiln.op({"op": "proto_receipt", "journal_index": 2})["data"]
    assert r1["prev_hash"] == r0["hash"]
    assert r2["prev_hash"] == r1["hash"]
    assert r0["prev_hash"] == r0["genesis"]
    assert r0["genesis"].startswith("fnv1a:")
    assert r0["hash"].startswith("fnv1a:")
    assert r1["op"]["op"] == "create"
    assert r2["op"]["op"] == "translate"
    # The receipt calls journal themselves: the latest entry is the
    # third receipt call, not the translate.
    latest = kiln.op({"op": "proto_receipt"})["data"]
    assert latest["journal_index"] == 5
    assert latest["op"]["op"] == "proto_receipt"


def test_d28_plan_apply_requires_review_before_apply(kiln):
    kiln.op({"op": "new"})
    planned = kiln.op({"op": "proto_plan_apply", "action": "plan", "id": "p1",
                       "ops": [{"op": "create", "primitive": "cube", "name": "Cube"}]})["data"]
    assert planned["status"] == "proposed"
    assert planned["cost"]["totals"]["triangles"] == 12
    with pytest.raises(OpFailed):
        kiln.op({"op": "proto_plan_apply", "action": "apply", "id": "p1"})
    reviewed = kiln.op({"op": "proto_plan_apply", "action": "review", "id": "p1",
                        "approved": True, "note": "ok"})["data"]
    assert reviewed["status"] == "approved"
    applied = kiln.op({"op": "proto_plan_apply", "action": "apply", "id": "p1"})["data"]
    assert applied["status"] == "applied"
    assert applied["applied"] == 1
    assert _status(kiln)["metrics"]["meshes"] == 1


def test_d28_plan_apply_rejected_plan_cannot_apply(kiln):
    kiln.op({"op": "new"})
    kiln.op({"op": "proto_plan_apply", "action": "plan", "id": "p1",
             "ops": [{"op": "create", "primitive": "cube", "name": "Cube"}]})
    kiln.op({"op": "proto_plan_apply", "action": "review", "id": "p1",
             "approved": False, "note": "too big"})
    with pytest.raises(OpFailed):
        kiln.op({"op": "proto_plan_apply", "action": "apply", "id": "p1"})
    assert _status(kiln)["metrics"]["meshes"] == 0


def test_d29_cost_benefit_picks_the_cheaper_route(kiln):
    data = kiln.op({"op": "proto_cost_benefit", "routes": [
        {"name": "cube", "ops": [{"op": "create", "primitive": "cube", "name": "A"}]},
        {"name": "sphere", "ops": [{"op": "create", "primitive": "sphere", "name": "B"}]},
    ]})["data"]
    assert data["best"] == "cube"
    assert data["best_ms"] == pytest.approx(0.12)
    routes = {r["name"]: r for r in data["routes"]}
    assert routes["sphere"]["est_ms"] == pytest.approx(5.28)
    assert routes["cube"]["lower_bound"] is False


def test_d29_cost_benefit_unknown_route_is_a_lower_bound(kiln):
    data = kiln.op({"op": "proto_cost_benefit", "routes": [
        {"name": "known", "ops": [{"op": "create", "primitive": "cube", "name": "A"}]},
        {"name": "mystery", "ops": [{"op": "fly"}]},
    ]})["data"]
    routes = {r["name"]: r for r in data["routes"]}
    assert routes["mystery"]["unknown"] == 1
    assert routes["mystery"]["lower_bound"] is True
    assert data["best"] == "known"


def test_d30_opset_version_reports_the_live_set(kiln):
    data = kiln.op({"op": "proto_opset_version"})["data"]
    assert data["version"] == "1:1270:fnv1a:d07192b40ee90b80"
    assert data["ops"] == 1270
    assert data["hash"] == "fnv1a:d07192b40ee90b80"


def test_d30_opset_version_seen_comparison(kiln):
    same = kiln.op({"op": "proto_opset_version",
                    "seen": "1:1270:fnv1a:d07192b40ee90b80"})["data"]
    assert same["changed"] is False
    old = kiln.op({"op": "proto_opset_version",
                   "seen": "1:240:fnv1a:0000000000000000"})["data"]
    assert old["changed"] is True
    assert "cannot name what changed" in old["note"]


# ---------------------------------------------------------------------------
# Cross-cutting: the tick, DSL verbs, determinism.
# ---------------------------------------------------------------------------


def test_d_tick_counts_only_successful_mutating_ops(kiln):
    kiln.op({"op": "new"})
    assert _status(kiln)["tick"] == 0
    kiln.op({"op": "create", "primitive": "cube", "name": "Cube"})
    assert _status(kiln)["tick"] == 1
    kiln.op({"op": "proto_status"})
    assert _status(kiln)["tick"] == 1
    with pytest.raises(OpFailed):
        kiln.op({"op": "fly"})
    assert _status(kiln)["tick"] == 1
    kiln.op({"op": "translate", "target": "Cube", "delta": [1, 0, 0]})
    assert _status(kiln)["tick"] == 2
    # Undo restores the scene including its tick: the undone op no
    # longer counts.
    kiln.op({"op": "undo"})
    assert _status(kiln)["tick"] == 1


def test_d_dsl_verbs_answer(kiln):
    # The DSL is a command line, not a query interface: it surfaces
    # ok/message, not the op's data. So the verbs are proven by their
    # side effects, not by reading data back through the DSL.
    kiln.op({"op": "new"})
    assert kiln.command("proto_opset_version")["ok"] is True
    assert kiln.command("proto_status")["ok"] is True
    assert kiln.command("proto_schema create")["ok"] is True
    assert kiln.command("proto_lock acquire alice")["ok"] is True
    with pytest.raises(OpFailed):
        kiln.op({"op": "create", "primitive": "cube", "name": "Cube", "actor": "bob"})
    assert kiln.command("proto_lock release alice")["ok"] is True
    kiln.op({"op": "create", "primitive": "cube", "name": "Cube", "actor": "bob"})
    assert _status(kiln)["metrics"]["meshes"] == 1


def test_d_determinism_transaction_exported_three_times_is_byte_identical(kiln, tmp_path):
    hashes = []
    for i in range(3):
        kiln.op({"op": "new"})
        kiln.op({"op": "proto_transaction", "ops": [
            {"op": "create", "primitive": "cube", "name": "Cube"},
            {"op": "translate", "target": "Cube", "delta": [1, 0, 0]},
            {"op": "color", "target": "Cube", "albedo": [0.8, 0.2, 0.1]},
        ]})
        p = tmp_path / f"det{i}.glb"
        kiln.export(str(p))
        hashes.append(_sha256(p))
    assert hashes[0] == hashes[1] == hashes[2]
    parsed = _glb_json(tmp_path / "det0.glb")
    assert parsed["meshes"][0]["name"] == "Cube"
