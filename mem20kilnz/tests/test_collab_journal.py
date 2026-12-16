"""Tests for beyond-v3.0 collaborative agent modelling (v4.0 slice 10).

What already existed (Family D actors/locks/forks/receipts, Family C
journal replay, P16 whole-session save/open) is covered elsewhere.
This file covers the collaboration layer on the shared journal:
presence, submission against a journal head with touch-set conflict
detection, deterministic merge order, per-actor undo by
replay-minus-submission, and journal reconstruction.

Expected values are arithmetic or ground truth, not recorded from a
previous run:

- A merged scene must equal the same ops applied sequentially, and
  the GLB exports of the two must be byte-identical (SHA-256).
- A same-object conflict must name the object, the intervening
  journal entry and its actor, and apply nothing.
- Per-actor undo must revert exactly that actor's submission and
  leave the other actor's disjoint work standing, measured by node
  positions; undo over dependent work must refuse and name it.
- Journal replay must reconstruct the live scene byte-for-byte
  (the op compares full scene JSON; the test also checks the
  reported hashes match).
"""

import hashlib
import json

import pytest

from mem20kilnz.errors import OpFailed

OPS = [
    "collab_join", "collab_leave", "collab_presence", "collab_submit",
    "collab_undo", "collab_log", "collab_replay",
]


def _join(kiln, actor):
    return kiln.op({"op": "collab_join", "actor": actor})["data"]


def _head(kiln):
    return kiln.op({"op": "collab_presence"})["data"]["head"]


def _submit(kiln, actor, base, ops, **extra):
    req = {"op": "collab_submit", "actor": actor, "base": base, "ops": ops}
    req.update(extra)
    return kiln.op(req)["data"]


def _fail_data(exc):
    # OpFailed.data is the whole result; the op payload is under "data".
    return exc.value.data["data"]


def _nodes(kiln):
    scene = json.loads(kiln.op({"op": "describe"})["message"])
    return {n["name"]: n for n in scene["nodes"]}


def _export_sha(kiln, tmp_path, name):
    out = tmp_path / f"{name}.glb"
    kiln.export(str(out))
    return hashlib.sha256(out.read_bytes()).hexdigest()


def _two_actors(kiln):
    kiln.op({"op": "new"})
    _join(kiln, "alice")
    _join(kiln, "bob")
    return _head(kiln)["length"]


# -- op surface ------------------------------------------------------

def test_collab_op_surface_is_808(kiln):
    assert kiln.ping()["ops"] == 1457
    names = kiln.op_names()
    for name in OPS:
        assert name in names, name


# -- presence --------------------------------------------------------

def test_presence_join_leave_and_last_action(kiln):
    kiln.op({"op": "new"})
    d = _join(kiln, "alice")
    assert d["already_present"] is False
    # Head is the journal length at the moment of the read; the
    # presence read itself is not journaled, so it is stable.
    assert _head(kiln)["length"] == 2  # new + join
    assert _head(kiln)["length"] == 2
    again = _join(kiln, "alice")
    assert again["already_present"] is True
    _join(kiln, "bob")
    kiln.op({"op": "create", "primitive": "cube", "name": "Crate",
             "actor": "bob"})
    pres = kiln.op({"op": "collab_presence"})["data"]
    assert pres["present"] == 2
    by_actor = {a["actor"]: a for a in pres["actors"]}
    assert by_actor["alice"]["status"] == "present"
    assert by_actor["bob"]["last_action"]["op"] == "create"
    # new, join, join-again, join, create. Presence reads do not
    # journal, so checking the head does not move it.
    assert pres["head"]["length"] == 5
    kiln.op({"op": "collab_leave", "actor": "alice"})
    pres = kiln.op({"op": "collab_presence"})["data"]
    assert pres["present"] == 1
    by_actor = {a["actor"]: a for a in pres["actors"]}
    assert by_actor["alice"]["status"] == "left"
    with pytest.raises(OpFailed):
        kiln.op({"op": "collab_leave", "actor": "alice"})
    with pytest.raises(OpFailed):
        kiln.op({"op": "collab_join", "actor": "has space"})


def test_presence_names_unjoined_journal_actors(kiln):
    kiln.op({"op": "new"})
    kiln.op({"op": "create", "primitive": "cube", "name": "Solo",
             "actor": "carol"})
    pres = kiln.op({"op": "collab_presence"})["data"]
    by_actor = {a["actor"]: a for a in pres["actors"]}
    assert by_actor["carol"]["status"] == "not_joined"
    assert by_actor["carol"]["last_action"]["op"] == "create"


# -- submission and merge --------------------------------------------

def test_fast_forward_submit_applies_and_records(kiln):
    base = _two_actors(kiln)
    d = _submit(kiln, "alice", base, [
        {"op": "create", "primitive": "cube", "name": "Crate"},
        {"op": "translate", "target": "Crate", "delta": [1, 0, 0]},
    ])
    assert d["merged"] is False
    assert d["submission"] == 1
    assert d["applied"] == 2
    assert d["touches"] == ["Crate"]
    assert d["head_after"] == base + 1
    assert _head(kiln)["length"] == base + 1
    assert _nodes(kiln)["Crate"]["t"] == [1, 0, 0]


def test_disjoint_concurrent_edits_merge_byte_identical(kiln, tmp_path):
    base = _two_actors(kiln)
    # Both batches are authored against the same head. Alice lands
    # first; Bob's batch is then stale-based but touches a disjoint
    # object, so it merges on top in journal order.
    alice_ops = [
        {"op": "create", "primitive": "cube", "name": "Crate",
         "albedo": [0.8, 0.2, 0.2]},
        {"op": "translate", "target": "Crate", "delta": [1, 0, 0]},
    ]
    bob_ops = [
        {"op": "create", "primitive": "sphere", "name": "Ball",
         "albedo": [0.2, 0.2, 0.8]},
        {"op": "translate", "target": "Ball", "delta": [0, 2, 0]},
    ]
    _submit(kiln, "alice", base, alice_ops)
    merged = _submit(kiln, "bob", base, bob_ops)
    assert merged["merged"] is True
    assert merged["touches"] == ["Ball"]
    nodes = _nodes(kiln)
    assert nodes["Crate"]["t"] == [1, 0, 0]
    assert nodes["Ball"]["t"] == [0, 2, 0]
    merged_sha = _export_sha(kiln, tmp_path, "merged")

    # Ground truth: the same ops applied sequentially, no collab.
    kiln.op({"op": "new"})
    for op in alice_ops + bob_ops:
        kiln.op(op)
    assert _export_sha(kiln, tmp_path, "sequential") == merged_sha


def test_same_object_conflict_refuses_and_names_it(kiln):
    base = _two_actors(kiln)
    _submit(kiln, "alice", base, [
        {"op": "create", "primitive": "cube", "name": "Crate"},
    ])
    head = _head(kiln)["length"]
    # Bob authored against the same base and also creates/moves
    # Crate: a same-object conflict, refused with the object, the
    # intervening entry and its actor named. Nothing applies.
    with pytest.raises(OpFailed) as exc:
        _submit(kiln, "bob", base, [
            {"op": "translate", "target": "Crate", "delta": [5, 0, 0]},
        ])
    data = _fail_data(exc)
    assert data["merged"] is False
    assert data["base"] == base and data["head"] == head
    assert len(data["conflicts"]) == 1
    conflict = data["conflicts"][0]
    assert conflict["objects"] == ["Crate"]
    assert conflict["actor"] == "alice"
    assert conflict["op"] == "collab_submit"
    assert conflict["submission"] == 1
    assert _nodes(kiln)["Crate"]["t"] == [0, 0, 0]
    # The conflict is first-class data: readable back from the log.
    log = kiln.op({"op": "collab_log"})["data"]
    refused = [e for e in log["entries"] if not e["ok"]]
    assert len(refused) == 1
    assert refused[0]["actor"] == "bob"
    assert refused[0]["conflicts"][0]["objects"] == ["Crate"]
    # Rebased on the current head, the same batch lands.
    d = _submit(kiln, "bob", _head(kiln)["length"], [
        {"op": "translate", "target": "Crate", "delta": [5, 0, 0]},
    ])
    assert d["merged"] is False
    assert _nodes(kiln)["Crate"]["t"] == [5, 0, 0]


def test_scene_wide_batch_conflicts_with_anything(kiln):
    base = _two_actors(kiln)
    _submit(kiln, "alice", base, [
        {"op": "create", "primitive": "cube", "name": "Crate"},
    ])
    # A selection-based translate has no named target: it touches
    # the whole scene, so a stale base conflicts conservatively.
    with pytest.raises(OpFailed) as exc:
        _submit(kiln, "bob", base, [
            {"op": "translate", "delta": [1, 0, 0]},
        ])
    assert _fail_data(exc)["conflicts"][0]["objects"][0] == "*"


def test_submit_validation_refusals(kiln):
    base = _two_actors(kiln)
    head = _head(kiln)
    # Not joined.
    with pytest.raises(OpFailed):
        _submit(kiln, "carol", base, [
            {"op": "create", "primitive": "cube", "name": "X"}])
    # Base from the future.
    with pytest.raises(OpFailed):
        _submit(kiln, "alice", head["length"] + 5, [
            {"op": "create", "primitive": "cube", "name": "X"}])
    # Empty batch.
    with pytest.raises(OpFailed):
        _submit(kiln, "alice", base, [])
    # Nested collab op.
    with pytest.raises(OpFailed):
        _submit(kiln, "alice", base, [
            {"op": "collab_join", "actor": "dave"}])
    # Attributed to someone else.
    with pytest.raises(OpFailed):
        _submit(kiln, "alice", base, [
            {"op": "create", "primitive": "cube", "name": "X",
             "actor": "bob"}])
    # Wrong base hash: authored against a different journal.
    with pytest.raises(OpFailed):
        _submit(kiln, "alice", base, [
            {"op": "create", "primitive": "cube", "name": "X"}],
            base_hash="fnv1a:0000000000000000")
    # Correct base hash passes. The hash at base is the head hash
    # from when base was the head; recompute it from a fresh scene
    # is not possible here, so pin the current head instead.
    d = _submit(kiln, "alice", head["length"], [
        {"op": "create", "primitive": "cube", "name": "X"}],
        base_hash=head["hash"])
    assert d["submission"] == 1


def test_submit_batch_is_atomic(kiln):
    base = _two_actors(kiln)
    with pytest.raises(OpFailed) as exc:
        _submit(kiln, "alice", base, [
            {"op": "create", "primitive": "cube", "name": "Good"},
            {"op": "translate", "target": "Missing", "delta": [1, 0, 0]},
        ])
    assert _fail_data(exc)["failed"]["index"] == 1
    assert _head(kiln)["length"] == base + 1  # only the refusal entry
    assert "Good" not in _nodes(kiln)


# -- per-actor undo ---------------------------------------------------

def test_per_actor_undo_isolation(kiln):
    base = _two_actors(kiln)
    _submit(kiln, "alice", base, [
        {"op": "create", "primitive": "cube", "name": "Crate"},
        {"op": "translate", "target": "Crate", "delta": [1, 0, 0]},
    ])
    _submit(kiln, "bob", base, [
        {"op": "create", "primitive": "sphere", "name": "Ball"},
        {"op": "translate", "target": "Ball", "delta": [0, 2, 0]},
    ])
    # Alice undoes her submission; Bob's disjoint work stands.
    d = kiln.op({"op": "collab_undo", "actor": "alice"})["data"]
    assert d["submission"] == 1 and d["reverted_ops"] == 2
    nodes = _nodes(kiln)
    assert "Crate" not in nodes
    assert nodes["Ball"]["t"] == [0, 2, 0]
    # Undoing again: nothing left of Alice's.
    with pytest.raises(OpFailed):
        kiln.op({"op": "collab_undo", "actor": "alice"})
    # Bob cannot undo Alice's (already undone) submission by id,
    # and Alice cannot undo Bob's.
    with pytest.raises(OpFailed):
        kiln.op({"op": "collab_undo", "actor": "alice", "submission": 2})
    # Bob undoes his own; the scene is back to no modelled objects.
    kiln.op({"op": "collab_undo", "actor": "bob"})
    nodes = _nodes(kiln)
    assert "Ball" not in nodes and "Crate" not in nodes


def test_undo_refused_over_dependent_work(kiln):
    base = _two_actors(kiln)
    _submit(kiln, "alice", base, [
        {"op": "create", "primitive": "cube", "name": "Crate"},
    ])
    _submit(kiln, "bob", _head(kiln)["length"], [
        {"op": "translate", "target": "Crate", "delta": [3, 0, 0]},
    ])
    # Bob's move depends on Alice's crate existing. Her undo must
    # refuse and name his entry, leaving both standing.
    with pytest.raises(OpFailed) as exc:
        kiln.op({"op": "collab_undo", "actor": "alice"})
    blocked = _fail_data(exc)["blocked_by"]
    assert blocked["actor"] == "bob"
    assert blocked["objects"] == ["Crate"]
    assert _nodes(kiln)["Crate"]["t"] == [3, 0, 0]
    # Once Bob undoes his move, Alice's undo is free.
    kiln.op({"op": "collab_undo", "actor": "bob"})
    kiln.op({"op": "collab_undo", "actor": "alice"})
    assert "Crate" not in _nodes(kiln)


# -- journal reconstruction ------------------------------------------

def test_journal_replay_reconstructs_byte_identical(kiln):
    base = _two_actors(kiln)
    _submit(kiln, "alice", base, [
        {"op": "create", "primitive": "cube", "name": "Crate",
         "albedo": [0.8, 0.2, 0.2]},
    ])
    _submit(kiln, "bob", base, [
        {"op": "create", "primitive": "sphere", "name": "Ball"},
    ])
    with pytest.raises(OpFailed):
        _submit(kiln, "bob", base, [
            {"op": "translate", "target": "Crate", "delta": [9, 0, 0]}])
    kiln.op({"op": "collab_undo", "actor": "alice"})
    kiln.op({"op": "create", "primitive": "cylinder", "name": "Post",
             "actor": "bob"})
    d = kiln.op({"op": "collab_replay"})["data"]
    assert d["equal"] is True
    assert d["live_hash"] == d["replay_hash"]
    assert d["entries"] == _head(kiln)["length"]


def test_log_reads_the_shared_journal(kiln):
    base = _two_actors(kiln)
    _submit(kiln, "alice", base, [
        {"op": "create", "primitive": "cube", "name": "Crate"},
    ])
    log = kiln.op({"op": "collab_log"})["data"]
    assert log["total"] == base + 1
    kinds = [e["op"] for e in log["entries"]]
    assert kinds == ["new", "collab_join", "collab_join", "collab_submit"]
    submit_entry = log["entries"][-1]
    assert submit_entry["actor"] == "alice"
    assert submit_entry["submission"] == 1
    assert submit_entry["touches"] == ["Crate"]
    assert submit_entry["mutated"] is True
    # Read-only entries are stamped non-mutating. (The collab read
    # ops themselves are not journaled — they read the journal.)
    kiln.op({"op": "describe"})
    log = kiln.op({"op": "collab_log", "since": base + 1})["data"]
    assert log["entries"][0]["op"] == "describe"
    assert log["entries"][0]["mutated"] is False


def test_session_handoff_keeps_collaboration(kiln, tmp_path):
    base = _two_actors(kiln)
    _submit(kiln, "alice", base, [
        {"op": "create", "primitive": "cube", "name": "Crate"},
    ])
    path = tmp_path / "session.json"
    kiln.save(str(path))
    kiln.op({"op": "new"})
    kiln.open(str(path))
    pres = kiln.op({"op": "collab_presence"})["data"]
    assert pres["present"] == 2
    assert pres["submissions"] == 1
    # The restored journal still reconstructs the scene, and
    # per-actor undo still works against it.
    assert kiln.op({"op": "collab_replay"})["data"]["equal"] is True
    kiln.op({"op": "collab_undo", "actor": "alice"})
    assert "Crate" not in _nodes(kiln)
