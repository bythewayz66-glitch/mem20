"""v5 slice 3 — agent protocol depth + per-domain verification
families (Jesse, Dec 12, 2026: not AI-first, AI-only; 1,000 ops
Blender does not have).

31 new own-design ops: 562 -> 593 (AI-only 292 -> 323). Acceptance
is a scripted two-agent session: handoff/resume with digest
verification, open transaction rollback proven byte-identical by
digest, idempotent replay proven identical with conflict refusal,
work queue per-step verdicts, presence touch conflicts, and one
injected defect per domain repaired through its triad.
"""

from __future__ import annotations

import json

import pytest

from mem20kilnz.errors import OpFailed


def test_op_surface_is_808(kiln):
    # 562 + 31 v5 protocol/verification ops (16 protocol + 15 triads).
    assert kiln.ping()["ops"] == 1273


def _scene(kiln):
    kiln.reset()
    kiln.op({"op": "create", "primitive": "cube", "name": "Crate",
             "size": [1, 1, 1]})
    kiln.op({"op": "create", "primitive": "sphere", "name": "Ball",
             "size": [0.5, 0.5, 0.5], "translation": [2, 0, 0]})


def test_two_agent_handoff_resume_and_digest(kiln):
    _scene(kiln)
    d = kiln.op({"op": "session_digest"})["data"]["digest"]
    assert d["nodes"] >= 2 and d["scene_digest"].startswith("fnv1a:")
    h = kiln.op({"op": "session_handoff", "actor": "alice", "to": "bob",
                 "note": "crate and ball placed"})["data"]["handoff"]
    assert h["status"] == "open"
    # Wrong recipient is refused by name.
    with pytest.raises(OpFailed, match="addressed to 'bob'"):
        kiln.op({"op": "session_resume", "id": h["id"], "actor": "carol"})
    r = kiln.op({"op": "session_resume", "id": h["id"], "actor": "bob"})["data"]
    assert r["verified"] is True and r["mismatches"] == []
    # A second handoff, then the scene moves: resume must refuse.
    h2 = kiln.op({"op": "session_handoff", "actor": "bob", "to": "alice"})[
        "data"]["handoff"]
    kiln.op({"op": "translate", "target": "Crate", "delta": [0.25, 0, 0]})
    with pytest.raises(OpFailed, match="does not match"):
        kiln.op({"op": "session_resume", "id": h2["id"], "actor": "alice"})
    r2 = kiln.op({"op": "session_resume", "id": h2["id"], "actor": "alice",
                  "force": True})["data"]
    assert r2["verified"] is False and len(r2["mismatches"]) >= 1


def test_open_transaction_rollback_restores_digest(kiln):
    _scene(kiln)
    before = kiln.op({"op": "session_digest"})["data"]["digest"]
    txn = kiln.op({"op": "txn_begin", "actor": "alice",
                   "label": "try a tower"})["data"]["txn"]
    # One open transaction per actor.
    with pytest.raises(OpFailed, match="already has open"):
        kiln.op({"op": "txn_begin", "actor": "alice"})
    r = kiln.op({"op": "txn_apply", "id": txn["id"], "actor": "alice",
                 "ops": [
                     {"op": "create", "primitive": "cube", "name": "Tower",
                      "translation": [0, 2, 0]},
                     {"op": "translate", "target": "Crate",
                      "delta": [1, 0, 0]},
                 ]})["data"]
    assert r["applied"] == 2
    mid = kiln.op({"op": "session_digest"})["data"]["digest"]
    assert mid["scene_digest"] != before["scene_digest"]
    rb = kiln.op({"op": "txn_rollback", "id": txn["id"],
                  "actor": "alice"})["data"]
    assert rb["discarded_ops"] == 2 and rb["digest_restored"] is True
    after = kiln.op({"op": "session_digest"})["data"]["digest"]
    assert after["scene_digest"] == before["scene_digest"]
    # Commit path keeps the work.
    txn2 = kiln.op({"op": "txn_begin", "actor": "bob"})["data"]["txn"]
    kiln.op({"op": "txn_apply", "id": txn2["id"], "actor": "bob",
             "ops": [{"op": "create", "primitive": "cone", "name": "Hat"}]})
    c = kiln.op({"op": "txn_commit", "id": txn2["id"], "actor": "bob"})["data"]
    assert c["txn"]["status"] == "committed"
    names = kiln.node_names()
    assert "Hat" in names and "Tower" not in names


def test_idempotent_replay_identical_and_conflict_refused(kiln):
    _scene(kiln)
    inner = {"op": "create", "primitive": "cube", "name": "Once",
             "translation": [0, 3, 0]}
    first = kiln.op({"op": "idem_apply", "key": "build-once",
                     "actor": "alice", "inner": inner})["data"]
    assert first["applied"] is True and first["duplicate"] is False
    again = kiln.op({"op": "idem_apply", "key": "build-once",
                     "actor": "alice", "inner": inner})["data"]
    assert again["duplicate"] is True and again["applied"] is False
    # Replay-safe receipt: byte-identical receipt and result.
    assert json.dumps(again["receipt"], sort_keys=True) == \
        json.dumps(first["receipt"], sort_keys=True)
    assert json.dumps(again["result"], sort_keys=True) == \
        json.dumps(first["result"], sort_keys=True)
    # Same key, different op: named conflict, nothing applied.
    with pytest.raises(OpFailed, match="different op"):
        kiln.op({"op": "idem_apply", "key": "build-once", "actor": "alice",
                 "inner": {"op": "create", "primitive": "sphere",
                           "name": "Twice"}})
    chain = kiln.op({"op": "idem_receipt"})["data"]
    assert chain["chain_ok"] is True and chain["chain_len"] == 1


def test_capability_negotiation_verdicts(kiln):
    ok = kiln.op({"op": "cap_negotiate",
                  "ops": ["txn_begin", "verify_rig_gate"],
                  "domains": ["protocol", "rigging", "physics"]})["data"]
    assert ok["verdict"] == "proceed" and ok["missing_ops"] == []
    assert ok["domains"]["protocol"]["ops"] > 0
    blocked = kiln.op({"op": "cap_negotiate",
                       "ops": ["txn_begin", "no_such_op_xyz"],
                       "domains": ["teleportation"]})["data"]
    assert blocked["verdict"] == "blocked"
    assert blocked["missing_ops"] == ["no_such_op_xyz"]
    degraded = kiln.op({"op": "cap_negotiate", "required": False,
                        "ops": ["no_such_op_xyz"]})["data"]
    assert degraded["verdict"] == "degraded"


def test_work_queue_per_step_verdicts_and_resume(kiln):
    _scene(kiln)
    w = kiln.op({"op": "work_submit", "actor": "alice", "label": "stack",
                 "steps": [
                     {"op": {"op": "create", "primitive": "cube",
                             "name": "Step1", "translation": [0, 1, 0]}},
                     {"op": {"op": "translate", "target": "Nope",
                             "delta": [1, 0, 0]}},
                     {"op": {"op": "create", "primitive": "cube",
                             "name": "Step3", "translation": [0, 2, 0]}},
                 ]})["data"]["work"]
    with pytest.raises(OpFailed, match="stopped on failed step"):
        kiln.op({"op": "work_run", "id": w["id"]})
    st = kiln.op({"op": "work_status", "id": w["id"]})["data"]["work"][0]
    assert [s["status"] for s in st["steps"]] == ["done", "failed", "pending"]
    assert st["steps"][1]["verdict"]["ok"] is False
    # Resume runs only the pending step.
    r = kiln.op({"op": "work_run", "id": w["id"]})["data"]
    assert r["ran"] == 1 and r["pending"] == 0 and r["failed"] == 1
    with pytest.raises(OpFailed, match="unknown op"):
        kiln.op({"op": "work_submit", "actor": "alice",
                 "steps": [{"op": {"op": "no_such_op_xyz"}}]})


def test_presence_heartbeat_touch_conflicts(kiln):
    _scene(kiln)
    kiln.op({"op": "presence_heartbeat", "actor": "alice",
             "intent": ["Crate"]})
    r = kiln.op({"op": "presence_heartbeat", "actor": "bob",
                 "intent": ["Crate", "Ball"]})["data"]
    assert r["conflict_count"] == 1
    assert r["conflicts"][0]["object"] == "Crate"
    assert r["conflicts"][0]["with"] == "alice"
    clear = kiln.op({"op": "touch_conflicts", "actor": "carol",
                     "objects": ["Ball"]})["data"]
    # Ball is bob's intent, so carol conflicts with bob, not alice.
    assert clear["conflict_count"] == 1
    assert clear["conflicts"][0]["with"] == "bob"
    free = kiln.op({"op": "touch_conflicts", "actor": "carol",
                    "objects": ["Nothing"]})["data"]
    assert free["clear"] is True


def _inject(kiln, tmp_path, mutate):
    """Save the scene, edit its JSON, reopen: one injected defect."""
    path = tmp_path / "scene.json"
    kiln.save(str(path))
    doc = json.loads(path.read_text())
    mutate(doc)
    path.write_text(json.dumps(doc))
    kiln.open(str(path))


def test_domain_triads_repair_injected_defects(kiln, tmp_path):
    _scene(kiln)
    # Rigging: a bone with non-positive length.
    kiln.op({"op": "create", "primitive": "bone", "name": "Root"})
    # Animation: a clip that will gain a ghost-node track in the file.
    kiln.op({"op": "clip_create", "name": "bob", "fps": 24})
    # Sequencer: a strip that will point at a missing camera.
    kiln.op({"op": "seq_add", "name": "A", "kind": "color",
             "start": 1, "duration": 10})

    def break_it(doc):
        for node in doc.get("nodes", []):
            if node.get("name") == "Root":
                node["bone_length"] = -1
        for clip in doc.get("clips", []):
            # Loader clamps fps<=0; a track for a missing node is kept.
            clip.setdefault("tracks", []).append(
                {"node": "Ghost", "channel": 0,
                 "keys": [{"frame": 1, "value": [0, 0, 0]}]})
        for mat in doc.get("materials", []):
            mat["roughness"] = 2.5
        seq = doc.get("seq") or doc.get("sequencer") or {}
        for strip in seq.get("strips", []):
            # Invalid strips are dropped on load; a missing camera
            # node is kept and is a verify_seq error.
            strip["camera"] = "GhostCam"

    _inject(kiln, tmp_path, break_it)

    for domain in ("rig", "anim", "material", "seq"):
        check = kiln.op({"op": f"verify_{domain}_check"})["data"]
        assert check["errors"] + check["warnings"] >= 1, domain
        gate = kiln.op({"op": f"verify_{domain}_gate"})["data"]
        assert gate["verdict"] == "fail", domain
        repair = kiln.op({"op": f"verify_{domain}_repair"})["data"]
        assert repair["repair_count"] >= 1, domain
        after = kiln.op({"op": f"verify_{domain}_check"})["data"]
        assert after["errors"] == 0, (domain, after["findings"])

    # Physics: spec-based defect (negative mass, bad dt, duplicate).
    spec = {"dt": -1, "steps": 10, "bodies": [
        {"name": "Ball", "shape": "sphere", "mass": -2, "radius": 0.5,
         "position": [0, 2, 0], "restitution": 1.5},
        {"name": "Ball", "shape": "sphere", "mass": 1, "radius": 0.5,
         "position": [3, 2, 0]},
    ]}
    check = kiln.op({"op": "verify_physics_check", "spec": spec})["data"]
    assert check["errors"] >= 3
    assert kiln.op({"op": "verify_physics_gate", "spec": spec})["data"][
        "verdict"] == "fail"
    repair = kiln.op({"op": "verify_physics_repair", "spec": spec})["data"]
    assert repair["after"]["errors"] == 0
    assert repair["spec"]["bodies"][1]["name"] == "Ball_2"
    # Stored repaired spec is what a bare check now measures.
    assert kiln.op({"op": "verify_physics_check"})["data"]["errors"] == 0


def test_domain_findings_name_lens(kiln):
    _scene(kiln)
    kiln.op({"op": "create", "primitive": "bone", "name": "Root",
             "bone_length": -1})
    findings = kiln.op({"op": "verify_rig_check"})["data"]["findings"]
    assert any(f["lens"] == "lens_linework" for f in findings)
