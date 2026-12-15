"""v5 slice 9 — provenance depth + collaboration merge.

28 new own-design ops: 724 -> 752, AI-only 454 -> 482 of 1,000.
Bounded journal queries (who/when/why), named snapshots/branches,
semantic scene/history diff with measured deltas, three-way merge
with named measured conflicts and per-conflict resolution, replay
proof, one-call audit.
Acceptance: two variants of one creature from a common base with
divergent edits (both recolour the body differently — conflict;
one moves the head, the other adds a tail and moves the neck —
auto-merge); merge preview names exactly the body-material
conflict; merge_scenes holds pending without touching the scene;
merge_resolve applies; replay of the whole journal verifies exact;
audit_model reports provenance/intent/quality/replay checks.
"""

from __future__ import annotations

import pytest

from mem20kilnz.errors import OpFailed

LINEAGE_OPS = (
    "provenance_query", "provenance_timeline", "part_history",
    "actor_report", "provenance_why", "provenance_chain",
    "history_diff", "scene_diff", "snapshot_list",
    "snapshot_inspect", "snapshot_compare", "branch_list",
    "merge_preview", "merge_history", "replay_verify", "audit_model",
    "snapshot_create", "snapshot_restore", "snapshot_remove",
    "snapshot_rename", "branch_scene", "branch_checkout",
    "branch_delete", "merge_scenes", "merge_resolve", "merge_abort",
    "provenance_annotate", "audit_record",
)


def _creature(kiln):
    kiln.op({"op": "new"})
    for name, prim, size, at in (
        ("Body", "sphere", [2.2, 1.6, 1.4], [0, 1.6, 0]),
        ("Neck", "cylinder", [0.45, 2.4, 0.45], [1.1, 3.0, 0]),
        ("Head", "sphere", [0.7, 0.55, 0.5], [1.7, 4.2, 0]),
    ):
        kiln.op({"op": "create", "primitive": prim, "name": name,
                 "size": size, "translation": at,
                 "albedo": [0.85, 0.65, 0.35], "roughness": 0.8,
                 "actor": "alice"})


def _divergent(kiln):
    """Base creature, then bob's left and carol's right variants."""
    _creature(kiln)
    kiln.op({"op": "branch_scene", "name": "base", "actor": "alice",
             "reason": "common ancestor for two-agent edit"})
    # Left (bob): recolour body red, raise head.
    kiln.op({"op": "set_material", "target": "Body",
             "albedo": [0.9, 0.1, 0.1], "actor": "bob"})
    kiln.op({"op": "translate", "target": "Head",
             "delta": [0, 0.5, 0], "actor": "bob"})
    kiln.op({"op": "snapshot_create", "name": "left", "actor": "bob"})
    # Right (carol): recolour body blue (conflict), move neck, add tail.
    kiln.op({"op": "snapshot_restore", "name": "base", "actor": "carol"})
    kiln.op({"op": "set_material", "target": "Body",
             "albedo": [0.1, 0.1, 0.9], "actor": "carol"})
    kiln.op({"op": "translate", "target": "Neck",
             "delta": [0.2, 0, 0], "actor": "carol"})
    kiln.op({"op": "create", "primitive": "cylinder", "name": "Tail",
             "size": [0.12, 1.0, 0.12], "translation": [-1.3, 1.8, 0],
             "actor": "carol"})
    kiln.op({"op": "snapshot_create", "name": "right", "actor": "carol"})


def test_op_surface_is_808(kiln):
    assert kiln.ping()["ops"] == 1274
    names = kiln.op_names()
    for name in LINEAGE_OPS:
        assert name in names


def test_merge_conflict_preview_pending_resolve(kiln):
    _divergent(kiln)
    preview = kiln.op({"op": "merge_preview", "base": "base",
                       "left": "left", "right": "right"})["data"]
    assert preview["clean"] is False
    assert preview["conflict_count"] == 1
    conflict = preview["conflicts"][0]
    assert conflict["part"] == "Body"
    assert conflict["field"] == "material"
    assert conflict["kind"] == "both_modified"
    # Measured: both sides moved the albedo far from base tan.
    assert conflict["delta_left"]["albedo_distance"] > 0.5
    assert conflict["delta_right"]["albedo_distance"] > 0.5
    assert preview["auto_merged_fields"] >= 2  # head + neck transforms

    held = kiln.op({"op": "merge_scenes", "base": "base",
                    "left": "left", "right": "right",
                    "actor": "alice"})["data"]
    assert held["applied"] is False
    assert held["pending"] is True

    merged = kiln.op({"op": "merge_resolve",
                      "resolutions": {"Body.material": "left"},
                      "actor": "alice",
                      "reason": "bob's red matches the reference"})["data"]
    assert merged["applied"] is True
    assert merged["resolved_conflicts"] == 1
    assert merged["merged_parts"] == 4  # Body Neck Head Tail

    # Merged scene: tail present (right), head raised (left),
    # neck moved (right), body red (resolved left).
    diff = kiln.op({"op": "scene_diff", "from": "base",
                    "to": "live"})["data"]
    assert diff["parts_added"] == ["Tail"]
    changed = {c["part"]: [f["field"] for f in c["fields"]]
               for c in diff["parts_changed"]}
    assert "transform" in changed["Head"]
    assert "transform" in changed["Neck"]
    assert "material" in changed["Body"]

    history = kiln.op({"op": "merge_history"})["data"]
    assert history["total"] == 1
    assert history["pending"] is None


def test_provenance_queries_are_bounded_and_attributed(kiln):
    _divergent(kiln)
    bob = kiln.op({"op": "provenance_query", "actor": "bob"})["data"]
    assert bob["total"] >= 3
    assert all(e["actor"] == "bob" for e in bob["entries"])
    assert bob["returned"] <= bob["limit"] <= 100

    body = kiln.op({"op": "part_history", "part": "Body"})["data"]
    assert body["exists_in_scene"] is True
    assert {"alice", "bob", "carol"} <= set(body["actors"])
    assert body["first_mention"] >= 0
    assert body["last_mutating"] > body["first_mention"]

    actors = kiln.op({"op": "actor_report"})["data"]["actors"]
    by_name = {a["actor"]: a for a in actors}
    assert by_name["alice"]["mutating"] >= 3
    assert "Body" in by_name["bob"]["parts_touched"]

    timeline = kiln.op({"op": "provenance_timeline",
                        "bucket": 5})["data"]
    assert timeline["buckets"]
    assert sum(b["entries"] for b in timeline["buckets"]) == \
        timeline["journal_entries"]

    chain = kiln.op({"op": "provenance_chain"})["data"]
    verify = kiln.op({"op": "provenance_chain",
                      "expected": chain["chain_head"]})["data"]
    assert verify["matches"] is True

    kiln.op({"op": "provenance_annotate", "part": "Body",
             "actor": "alice",
             "reason": "body colour is the merge battleground"})
    why = kiln.op({"op": "provenance_why", "part": "Body"})["data"]
    assert why["annotated"] is True
    assert why["annotations"][0]["actor"] == "alice"
    assert why["created_by_entry"]["actor"] == "alice"


def test_replay_verify_and_audit(kiln):
    _divergent(kiln)
    kiln.op({"op": "merge_scenes", "base": "base", "left": "left",
             "right": "right",
             "resolutions": {"Body.material": "right"},
             "actor": "alice"})
    replay = kiln.op({"op": "replay_verify"})["data"]
    assert replay["exact"] is True
    assert replay["live_hash"] == replay["replay_hash"]
    assert replay["replayed"] >= 10

    audit = kiln.op({"op": "audit_model"})["data"]
    assert audit["parts"] == 4
    assert audit["faces"] > 0
    assert {"alice", "bob", "carol"} <= set(audit["actors"])
    checks = {c["check"]: c["pass"] for c in audit["checks"]}
    assert checks["provenance_present"] is True
    assert checks["replay_exact"] is True
    assert checks["no_pending_merge_conflicts"] is True
    assert 0.0 <= audit["score"] <= 1.0

    recorded = kiln.op({"op": "audit_record", "actor": "alice",
                        "reason": "post-merge audit"})["data"]
    assert recorded["audits_total"] == 1


def test_snapshot_branch_lifecycle_and_refusals(kiln):
    _creature(kiln)
    kiln.op({"op": "snapshot_create", "name": "v1", "actor": "alice"})
    with pytest.raises(OpFailed):
        kiln.op({"op": "snapshot_create", "name": "v1"})
    with pytest.raises(OpFailed):
        kiln.op({"op": "snapshot_create", "name": "live"})
    with pytest.raises(OpFailed):
        kiln.op({"op": "snapshot_restore", "name": "nope"})
    with pytest.raises(OpFailed):
        kiln.op({"op": "branch_checkout", "name": "v1"})  # not a branch

    kiln.op({"op": "branch_scene", "name": "experiment",
             "actor": "alice"})
    kiln.op({"op": "translate", "target": "Head",
             "delta": [0, 1, 0], "actor": "alice"})
    diff = kiln.op({"op": "snapshot_compare", "a": "experiment",
                    "b": "live"})["data"]
    assert diff["identical"] is False
    assert diff["summary"]["parts_changed"] == 1

    kiln.op({"op": "branch_checkout", "name": "experiment"})
    branches = kiln.op({"op": "branch_list"})["data"]
    assert branches["current_branch"] == "experiment"
    with pytest.raises(OpFailed):
        kiln.op({"op": "branch_delete", "name": "experiment"})
    kiln.op({"op": "snapshot_rename", "name": "v1", "to": "v1-kept"})
    kiln.op({"op": "snapshot_remove", "name": "v1-kept"})
    listing = kiln.op({"op": "snapshot_list"})["data"]["snapshots"]
    assert [s["name"] for s in listing] == ["experiment"]
    inspect = kiln.op({"op": "snapshot_inspect",
                       "name": "experiment"})["data"]
    assert inspect["hash_verified"] is True
    assert inspect["parts"] == 3


def test_delete_vs_modify_and_blend(kiln):
    _creature(kiln)
    kiln.op({"op": "branch_scene", "name": "base", "actor": "alice"})
    # Left deletes Tail-less Neck? delete op name check via remove:
    # use translate both ways for blend, and delete via "delete".
    kiln.op({"op": "translate", "target": "Head",
             "delta": [1, 0, 0], "actor": "bob"})
    kiln.op({"op": "snapshot_create", "name": "left", "actor": "bob"})
    kiln.op({"op": "snapshot_restore", "name": "base"})
    kiln.op({"op": "translate", "target": "Head",
             "delta": [-1, 0, 0], "actor": "carol"})
    kiln.op({"op": "snapshot_create", "name": "right", "actor": "carol"})
    preview = kiln.op({"op": "merge_preview", "base": "base",
                       "left": "left", "right": "right"})["data"]
    assert preview["conflict_count"] == 1
    assert preview["conflicts"][0]["field"] == "transform"
    merged = kiln.op({"op": "merge_scenes", "base": "base",
                      "left": "left", "right": "right",
                      "resolutions": {"Head.transform": "blend"}})["data"]
    assert merged["applied"] is True
    # Blended head x is back at the base position: diff vs base clean
    # for Head transform.
    diff = kiln.op({"op": "scene_diff", "from": "base",
                    "to": "live"})["data"]
    head = [c for c in diff["parts_changed"] if c["part"] == "Head"]
    assert head == [] or "transform" not in [
        f["field"] for f in head[0]["fields"]]


def test_history_diff_and_merge_abort(kiln):
    _divergent(kiln)
    hist = kiln.op({"op": "history_diff", "from": "base",
                    "to": "live"})["data"]
    assert hist["entries_in_range"] > 0
    assert "bob" in hist["actors"] and "carol" in hist["actors"]
    assert "scene_diff" in hist

    kiln.op({"op": "merge_scenes", "base": "base", "left": "left",
             "right": "right"})
    aborted = kiln.op({"op": "merge_abort"})["data"]
    assert aborted["aborted"]["base"] == "base"
    with pytest.raises(OpFailed):
        kiln.op({"op": "merge_abort"})
    with pytest.raises(OpFailed):
        kiln.op({"op": "merge_resolve", "resolutions": {}})
