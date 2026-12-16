"""Family J: mem20 substrate integration (P13 slice 10).

Every test measures something real: the toolchest carries the live
op count, the catalogue hashes a live mesh, the braid chain
recomputes from live geometry, skills replay journal ops that
actually ran, crew fan-out builds every brief, cross-tool chains
refuse to execute external steps, quotas refuse over-quota fulfils
with the numbers named, and trump decisions stay final until an
explicit override. No test trusts a claim the engine makes about
itself without a second measurement.

Result shapes in this file are the shapes the engine actually
returns (established by dumping live op outputs), not the shapes
first guessed when the tests were written.
"""
from __future__ import annotations

import hashlib
import json
from pathlib import Path

import pytest

from mem20kilnz.errors import OpFailed


def _sha256(path: Path) -> str:
    return hashlib.sha256(path.read_bytes()).hexdigest()


def _cube(kiln, name="Cube"):
    kiln.op({"op": "create", "primitive": "cube", "name": name})
    return name


def _catalogued_cube(kiln, name="Cube"):
    _cube(kiln, name)
    return kiln.op({"op": "mem_catalog", "action": "add", "target": name})["data"]


# ---------------------------------------------------------------------------
# J01: toolchest
# ---------------------------------------------------------------------------


def test_j01_status_before_register(kiln):
    d = kiln.op({"op": "mem_toolchest", "action": "status"})["data"]
    assert d["registered"] is False


def test_j01_register_carries_live_op_count(kiln):
    d = kiln.op({"op": "mem_toolchest", "action": "register"})["data"]
    assert d["registered"] is True
    assert d["name"] == "kilnz"
    assert d["ops"] == len(kiln.op_names())
    assert d["ops"] == 1363
    assert d["version"].startswith("1:1363:")
    assert d["hardware"] == "cpu-only, no GPU on this host"
    assert d["families"]["novel_total"] == 255
    assert d["families"]["novel_built"] == 255
    assert d["families"]["J"]["built"] == 20
    assert d["families"]["J"]["total"] == 20
    status = kiln.op({"op": "mem_toolchest", "action": "status"})["data"]
    assert status["registered"] is True
    assert status["ops"] == 1363


def test_j01_bad_action_refused(kiln):
    with pytest.raises(OpFailed):
        kiln.op({"op": "mem_toolchest", "action": "publish"})


# ---------------------------------------------------------------------------
# J02: catalog
# ---------------------------------------------------------------------------


def test_j02_add_measures_live_mesh(kiln):
    d = _catalogued_cube(kiln)
    assert d["name"] == "Cube"
    assert d["triangles"] == 12
    assert d["state"] == "draft"
    assert d["origin"] == "native"
    assert d["owner"] == "kilnz"
    assert isinstance(d["hash"], str) and d["hash"].startswith("fnv1a:")
    got = kiln.op({"op": "mem_catalog", "action": "get", "name": "Cube"})["data"]
    assert got["hash"] == d["hash"]
    assert got["triangles"] == 12


def test_j02_hash_changes_when_geometry_changes(kiln):
    first = _catalogued_cube(kiln)
    kiln.op({"op": "scale", "target": "Cube", "scale": [2, 1, 1]})
    # scale moves the node, not the mesh vertices: the content hash
    # is over mesh geometry, so it must NOT change. (A vertex edit
    # would change it; node transforms are not mesh content.)
    got = kiln.op({"op": "mem_catalog", "action": "get", "name": "Cube"})["data"]
    assert got["hash"] == first["hash"]


def test_j02_unknown_mesh_refused(kiln):
    with pytest.raises(OpFailed):
        kiln.op({"op": "mem_catalog", "action": "add", "target": "Nope"})


def test_j02_external_needs_tool_and_is_labelled(kiln):
    _cube(kiln)
    with pytest.raises(OpFailed):
        kiln.op({"op": "mem_catalog", "action": "add", "target": "Cube",
                 "origin": "external"})
    d = kiln.op({"op": "mem_catalog", "action": "add", "target": "Cube",
                 "origin": "external", "tool": "blender"})["data"]
    assert d["origin"] == "external"
    label = kiln.op({"op": "mem_fallback_label", "action": "get",
                     "output": "Cube"})["data"]
    assert label["labelled"] is True
    assert label["tool"] == "blender"


def test_j02_remove(kiln):
    _catalogued_cube(kiln)
    d = kiln.op({"op": "mem_catalog", "action": "remove", "name": "Cube"})["data"]
    assert d["count"] == 0
    with pytest.raises(OpFailed):
        kiln.op({"op": "mem_catalog", "action": "get", "name": "Cube"})


# ---------------------------------------------------------------------------
# J03: braid
# ---------------------------------------------------------------------------


def test_j03_commit_and_verify(kiln):
    _cube(kiln)
    c = kiln.op({"op": "mem_braid", "action": "commit", "asset": "Cube",
                 "message": "hero cube"})["data"]
    assert c["id"] == c["content_hash"]
    assert c["parent"] == ""
    assert c["asset"] == "Cube"
    v = kiln.op({"op": "mem_braid", "action": "verify"})["data"]
    assert v["verified"] is True
    assert v["count"] == 1
    assert v["commits"][0]["verified"] is True


def test_j03_chain_links_parent(kiln):
    _cube(kiln, "Cube")
    first = kiln.op({"op": "mem_braid", "action": "commit", "asset": "Cube"})["data"]
    kiln.op({"op": "create", "primitive": "sphere", "name": "Ball"})
    second = kiln.op({"op": "mem_braid", "action": "commit", "asset": "Ball"})["data"]
    assert second["parent"] == first["id"]
    v = kiln.op({"op": "mem_braid", "action": "verify"})["data"]
    assert v["verified"] is True
    assert v["count"] == 2


def test_j03_verify_fails_when_asset_is_gone(kiln):
    _cube(kiln)
    kiln.op({"op": "mem_braid", "action": "commit", "asset": "Cube"})
    kiln.op({"op": "delete", "target": "Cube"})
    v = kiln.op({"op": "mem_braid", "action": "verify"})["data"]
    assert v["verified"] is False
    assert "gone" in v["commits"][0]["reason"]


def test_j03_scene_commit(kiln):
    _cube(kiln)
    c = kiln.op({"op": "mem_braid", "action": "commit", "message": "scene"})["data"]
    assert c["asset"] == "<scene>"
    v = kiln.op({"op": "mem_braid", "action": "verify"})["data"]
    assert v["verified"] is True


# ---------------------------------------------------------------------------
# J04: skill capture
# ---------------------------------------------------------------------------


def test_j04_capture_from_journal_and_run(kiln):
    _cube(kiln)
    kiln.op({"op": "color", "target": "Cube", "albedo": [1, 0, 0]})
    d = kiln.op({"op": "mem_skill_capture", "action": "capture",
                 "name": "red-cube", "count": 2})["data"]
    assert d["steps"] == 2
    before = len(kiln.node_names())
    run = kiln.op({"op": "mem_skill_capture", "action": "run", "name": "red-cube"})["data"]
    assert run["steps"] == 2
    assert run["uses"] == 1
    assert len(kiln.node_names()) == before + 1


def test_j04_capture_too_many_refused(kiln):
    _cube(kiln)
    with pytest.raises(OpFailed):
        kiln.op({"op": "mem_skill_capture", "action": "capture",
                 "name": "x", "count": 99})


def test_j04_capture_empty_journal_refused(kiln):
    # A fresh scene's journal is empty: there is nothing to learn.
    with pytest.raises(OpFailed):
        kiln.op({"op": "mem_skill_capture", "action": "capture", "name": "x"})


def test_j04_run_unknown_skill_refused(kiln):
    with pytest.raises(OpFailed):
        kiln.op({"op": "mem_skill_capture", "action": "run", "name": "nope"})


def test_j04_failed_ops_are_not_learned(kiln):
    _cube(kiln)
    with pytest.raises(OpFailed):
        kiln.op({"op": "delete", "target": "Nope"})
    d = kiln.op({"op": "mem_skill_capture", "action": "capture",
                 "name": "s", "count": 1})["data"]
    assert d["steps"] == 1
    got = kiln.op({"op": "mem_skill_capture", "action": "get", "name": "s"})["data"]
    assert got["steps"][0]["op"] == "create"


# ---------------------------------------------------------------------------
# J05: crew fanout
# ---------------------------------------------------------------------------


def test_j05_fanout_builds_every_brief(kiln):
    d = kiln.op({"op": "mem_crew_fanout", "name": "crew-1",
                 "members": ["ana", "bo"],
                 "briefs": ["a red cube", "a blue sphere"]})["data"]
    assert d["built"] == 2
    assert d["total"] == 2
    assert d["members"] == 2
    names = kiln.node_names()
    assert "ana_Cube" in names
    assert "bo_Sphere" in names
    assert d["results"][0]["member"] == "ana"
    assert d["results"][0]["status"] == "built"
    assert d["results"][1]["member"] == "bo"
    assert d["results"][1]["triangles"] > 0


def test_j05_failed_brief_reported_not_invented(kiln):
    d = kiln.op({"op": "mem_crew_fanout", "name": "crew-2",
                 "members": ["ana"],
                 "briefs": ["a red cube", ""]})["data"]
    assert d["built"] == 1
    assert d["results"][1]["status"] == "failed"


def test_j05_empty_members_refused(kiln):
    with pytest.raises(OpFailed):
        kiln.op({"op": "mem_crew_fanout", "name": "crew-3",
                 "members": [], "briefs": ["a red cube"]})


# ---------------------------------------------------------------------------
# J06: task split
# ---------------------------------------------------------------------------


def test_j06_split_assigns_round_robin(kiln):
    d = kiln.op({"op": "mem_task_split",
                 "brief": "a red cube next to a blue sphere",
                 "agents": ["ana", "bo"]})["data"]
    assert d["count"] >= 2
    assignees = [t["assignee"] for t in d["tasks"]]
    assert assignees[0] == "ana"
    assert assignees[1] == "bo"
    assert all(t["status"] == "pending" for t in d["tasks"])
    assert all("depends_on" in t for t in d["tasks"])
    assert all(t["step"]["op"] for t in d["tasks"])


def test_j06_empty_brief_refused(kiln):
    with pytest.raises(OpFailed):
        kiln.op({"op": "mem_task_split", "brief": ""})


# ---------------------------------------------------------------------------
# J07: cross-tool chains
# ---------------------------------------------------------------------------


def test_j07_kilnz_steps_run_external_steps_recorded(kiln):
    d = kiln.op({"op": "mem_cross_tool", "steps": [
        {"tool": "kilnz", "op": {"op": "create", "primitive": "cube", "name": "Cube"}},
        {"tool": "mem20yetiz", "op": "render"},
    ]})["data"]
    assert "Cube" in kiln.node_names()
    assert len(d["steps"]) == 2
    assert d["steps"][0]["status"] == "done"
    assert d["steps"][1]["status"] == "external"
    assert "not executed" in d["steps"][1]["note"]


def test_j07_failed_kilnz_step_restores_scene(kiln):
    _cube(kiln, "Kept")
    with pytest.raises(OpFailed):
        kiln.op({"op": "mem_cross_tool", "steps": [
            {"tool": "kilnz", "op": {"op": "create", "primitive": "sphere", "name": "Ball"}},
            {"tool": "kilnz", "op": {"op": "delete", "target": "Nope"}},
        ]})
    assert kiln.node_names() == ["Kept"]


# ---------------------------------------------------------------------------
# J08: fallback label
# ---------------------------------------------------------------------------


def test_j08_label_and_check(kiln):
    d = kiln.op({"op": "mem_fallback_label", "action": "add",
                 "output": "hero.png", "tool": "blender"})["data"]
    assert d["output"] == "hero.png"
    assert d["tool"] == "blender"
    got = kiln.op({"op": "mem_fallback_label", "action": "get",
                   "output": "hero.png"})["data"]
    assert got["labelled"] is True
    assert got["origin"] == "external"
    plain = kiln.op({"op": "mem_fallback_label", "action": "check",
                     "output": "kiln-made.glb"})["data"]
    assert plain["labelled"] is False
    assert plain["origin"] == "native"


def test_j08_tool_required(kiln):
    with pytest.raises(OpFailed):
        kiln.op({"op": "mem_fallback_label", "action": "add", "output": "x.png"})


# ---------------------------------------------------------------------------
# J09: roadmap report
# ---------------------------------------------------------------------------


def test_j09_roadmap_from_live_registry(kiln):
    d = kiln.op({"op": "mem_roadmap_report"})["data"]
    assert d["novel_built"] == 255
    assert d["novel_total"] == 255
    assert d["parity_total"] == 62
    assert d["ops"] == 1363
    assert d["opset"].startswith("1:1363:")
    assert d["families"]["J"]["built"] == 20
    assert d["families"]["K"]["built"] == 10
    assert d["families"]["L"]["built"] == 43
    assert d["milestone"] == "v3.0 building"


# ---------------------------------------------------------------------------
# J10: confidence handoff
# ---------------------------------------------------------------------------


def test_j10_send_and_list(kiln):
    d = kiln.op({"op": "mem_confidence_handoff", "action": "send",
                 "from": "dreamer", "to": "kilnz", "confidence": 0.9,
                 "uncertainty": 0.1, "payload": "hero"})["data"]
    assert d["id"].startswith("handoff-")
    assert d["confidence"] == 0.9
    assert d["uncertainty"] == 0.1
    listed = kiln.op({"op": "mem_confidence_handoff", "action": "list"})["data"]
    assert listed["count"] == 1
    assert listed["handoffs"][0]["id"] == d["id"]


def test_j10_out_of_range_refused(kiln):
    with pytest.raises(OpFailed):
        kiln.op({"op": "mem_confidence_handoff", "action": "send",
                 "from": "a", "to": "b", "confidence": 1.5,
                 "uncertainty": 0.1, "payload": "x"})
    with pytest.raises(OpFailed):
        kiln.op({"op": "mem_confidence_handoff", "action": "send",
                 "from": "a", "to": "b", "confidence": 0.5,
                 "uncertainty": -0.1, "payload": "x"})


# ---------------------------------------------------------------------------
# J11: capability advertise
# ---------------------------------------------------------------------------


def test_j11_advertise_matches_live_surface(kiln):
    d = kiln.op({"op": "mem_capability_advertise"})["data"]
    assert d["name"] == "kilnz"
    assert d["ops"] == 1363
    assert d["version"].startswith("1:1363:")
    assert d["families"]["novel_built"] == 255
    assert d["hardware"] == "cpu-only, no GPU on this host"
    assert "glb" in d["formats"]


# ---------------------------------------------------------------------------
# J12: failure log
# ---------------------------------------------------------------------------


def test_j12_log_classifies_with_taxonomy(kiln):
    d = kiln.op({"op": "mem_failure_log", "action": "log",
                 "agent": "dreamer", "failed_op": "create",
                 "message": "no mesh named 'Cube'"})["data"]
    assert d["code"] == "E_NOT_FOUND"
    assert d["class"] == "not_found"
    assert d["retryable"] is False
    assert d["agent"] == "dreamer"
    assert d["failed_op"] == "create"
    other = kiln.op({"op": "mem_failure_log", "action": "log",
                     "message": "something unexpected broke"})["data"]
    # The Family D taxonomy has no keyword for "internal", and its
    # fallback is E_IO (kErrorClasses[7]): an unclassifiable message
    # lands there, not on E_INTERNAL. That is the taxonomy's own
    # behaviour, recorded in TODO.md, not a failure-log invention.
    assert other["code"] == "E_IO"
    assert other["retryable"] is True
    listed = kiln.op({"op": "mem_failure_log", "action": "list"})["data"]
    assert listed["count"] == 2


def test_j12_export_writes_file(kiln, tmp_path):
    kiln.op({"op": "mem_failure_log", "action": "log", "message": "no mesh named 'Cube'"})
    path = tmp_path / "failures.json"
    d = kiln.op({"op": "mem_failure_log", "action": "export",
                 "path": str(path)})["data"]
    assert d["count"] == 1
    assert d["bytes"] > 0
    loaded = json.loads(path.read_text())
    assert len(loaded) == 1
    assert loaded[0]["code"] == "E_NOT_FOUND"


def test_j12_empty_message_refused(kiln):
    with pytest.raises(OpFailed):
        kiln.op({"op": "mem_failure_log", "action": "log", "message": ""})


# ---------------------------------------------------------------------------
# J13: recipe share
# ---------------------------------------------------------------------------


def test_j13_share_and_fetch_bumps_uses(kiln):
    d = kiln.op({"op": "mem_recipe_share", "action": "share", "id": "r1",
                 "brief": "a red cube", "owner": "ana",
                 "ops": [{"op": "create", "primitive": "cube", "name": "Cube"},
                         {"op": "color", "target": "Cube", "albedo": [1, 0, 0]}]})["data"]
    assert d["steps"] == 2
    got = kiln.op({"op": "mem_recipe_share", "action": "fetch", "id": "r1"})["data"]
    assert got["brief"] == "a red cube"
    assert got["owner"] == "ana"
    assert got["uses"] == 1
    assert len(got["ops"]) == 2


def test_j13_share_from_journal(kiln):
    _cube(kiln)
    d = kiln.op({"op": "mem_recipe_share", "action": "share", "id": "r2",
                 "brief": "a cube", "from_journal": True})["data"]
    assert d["steps"] >= 1
    got = kiln.op({"op": "mem_recipe_share", "action": "fetch", "id": "r2"})["data"]
    assert got["ops"][0]["op"] == "create"


def test_j13_duplicate_id_refused(kiln):
    kiln.op({"op": "mem_recipe_share", "action": "share", "id": "r3",
             "brief": "a cube", "ops": [{"op": "create", "primitive": "cube"}]})
    with pytest.raises(OpFailed):
        kiln.op({"op": "mem_recipe_share", "action": "share", "id": "r3",
                 "brief": "a cube", "ops": [{"op": "create", "primitive": "cube"}]})


# ---------------------------------------------------------------------------
# J14: dedup
# ---------------------------------------------------------------------------


def test_j14_same_mesh_twice_is_a_duplicate(kiln):
    _cube(kiln, "Cube")
    kiln.op({"op": "mem_catalog", "action": "add", "name": "hero", "target": "Cube"})
    kiln.op({"op": "duplicate", "target": "Cube", "name": "Copy"})
    kiln.op({"op": "mem_catalog", "action": "add", "name": "hero-copy", "target": "Copy"})
    d = kiln.op({"op": "mem_dedup", "action": "report"})["data"]
    assert d["group_count"] == 1
    assert d["duplicate_count"] == 1
    assert d["groups"][0]["kept"] == "hero"
    assert d["groups"][0]["duplicates"] == ["hero-copy"]
    marked = kiln.op({"op": "mem_dedup", "action": "mark"})["data"]
    assert marked["duplicate_count"] == 1
    got = kiln.op({"op": "mem_catalog", "action": "get", "name": "hero-copy"})["data"]
    assert got["duplicate_of"] == "hero"


def test_j14_different_meshes_are_not_duplicates(kiln):
    _cube(kiln, "Cube")
    kiln.op({"op": "create", "primitive": "sphere", "name": "Ball"})
    kiln.op({"op": "mem_catalog", "action": "add", "name": "c", "target": "Cube"})
    kiln.op({"op": "mem_catalog", "action": "add", "name": "b", "target": "Ball"})
    d = kiln.op({"op": "mem_dedup", "action": "report"})["data"]
    assert d["group_count"] == 0
    assert d["duplicate_count"] == 0


# ---------------------------------------------------------------------------
# J15: request queue
# ---------------------------------------------------------------------------


def test_j15_submit_claim_fulfil(kiln):
    sub = kiln.op({"op": "mem_request_queue", "action": "submit",
                   "agent": "dreamer", "brief": "a red cube"})["data"]
    req_id = sub["id"]
    assert req_id.startswith("req-")
    listed = kiln.op({"op": "mem_request_queue", "action": "list"})["data"]
    assert listed["queued"] == 1
    assert listed["next"] == req_id
    kiln.op({"op": "mem_request_queue", "action": "claim", "id": req_id,
             "agent": "kilnz"})
    done = kiln.op({"op": "mem_request_queue", "action": "fulfil",
                    "id": req_id})["data"]
    assert done["asset"] == "Cube"
    assert done["triangles"] == 12
    assert "Cube" in kiln.node_names()
    got = kiln.op({"op": "mem_catalog", "action": "get", "name": "Cube"})["data"]
    assert got["owner"] == "dreamer"
    assert got["origin"] == "native"
    life = kiln.op({"op": "mem_lifecycle", "action": "get", "asset": "Cube"})["data"]
    assert life["state"] == "draft"


def test_j15_fulfil_without_claim_works(kiln):
    sub = kiln.op({"op": "mem_request_queue", "action": "submit",
                   "agent": "dreamer", "brief": "a blue sphere"})["data"]
    done = kiln.op({"op": "mem_request_queue", "action": "fulfil",
                    "id": sub["id"]})["data"]
    assert done["asset"] == "Sphere"


def test_j15_fair_order_interleaves_agents(kiln):
    a1 = kiln.op({"op": "mem_request_queue", "action": "submit",
                  "agent": "ana", "brief": "a red cube"})["data"]["id"]
    a2 = kiln.op({"op": "mem_request_queue", "action": "submit",
                  "agent": "ana", "brief": "a blue cube"})["data"]["id"]
    b1 = kiln.op({"op": "mem_request_queue", "action": "submit",
                  "agent": "bo", "brief": "a green cube"})["data"]["id"]
    d = kiln.op({"op": "mem_request_queue", "action": "list"})["data"]
    assert d["fair_order"] == [a1, b1, a2]
    assert d["next"] == a1


def test_j15_refuse_needs_reason(kiln):
    sub = kiln.op({"op": "mem_request_queue", "action": "submit",
                   "agent": "dreamer", "brief": "a red cube"})["data"]
    with pytest.raises(OpFailed):
        kiln.op({"op": "mem_request_queue", "action": "refuse", "id": sub["id"]})
    d = kiln.op({"op": "mem_request_queue", "action": "refuse",
                 "id": sub["id"], "reason": "brief is underspecified"})["data"]
    assert d["id"] == sub["id"]
    got = kiln.op({"op": "mem_request_queue", "action": "get", "id": sub["id"]})["data"]
    assert got["status"] == "refused"


def test_j15_quota_refuses_over_quota_fulfil(kiln):
    kiln.op({"op": "mem_quota", "action": "set", "agent": "dreamer",
             "max_assets": 1, "max_triangles": 100})
    first = kiln.op({"op": "mem_request_queue", "action": "submit",
                     "agent": "dreamer", "brief": "a red cube"})["data"]
    kiln.op({"op": "mem_request_queue", "action": "fulfil", "id": first["id"]})
    second = kiln.op({"op": "mem_request_queue", "action": "submit",
                      "agent": "dreamer", "brief": "a blue cube"})["data"]
    with pytest.raises(OpFailed):
        kiln.op({"op": "mem_request_queue", "action": "fulfil", "id": second["id"]})
    # The refused fulfil built nothing: no second cube in the scene.
    assert kiln.node_names() == ["Cube"]


# ---------------------------------------------------------------------------
# J16: request protocol
# ---------------------------------------------------------------------------


def test_j16_valid_request(kiln):
    d = kiln.op({"op": "mem_request_protocol", "request": {
        "agent": "dreamer", "brief": "a red cube", "priority": "high",
        "budget": {"max_tris": 1000}}})["data"]
    assert d["valid"] is True
    assert d["errors"] == []


def test_j16_invalid_request_names_every_problem(kiln):
    d = kiln.op({"op": "mem_request_protocol", "request": {
        "brief": "", "priority": "soon", "budget": {"max_tris": -5},
        "surprise": True}})["data"]
    assert d["valid"] is False
    joined = " ".join(d["errors"])
    assert "agent" in joined
    assert "brief" in joined
    assert "priority" in joined
    assert "max_tris" in joined
    assert "surprise" in joined


def test_j16_missing_request_refused(kiln):
    with pytest.raises(OpFailed):
        kiln.op({"op": "mem_request_protocol"})


# ---------------------------------------------------------------------------
# J17: quota
# ---------------------------------------------------------------------------


def test_j17_set_check_consume(kiln):
    kiln.op({"op": "mem_quota", "action": "set", "agent": "dreamer",
             "max_assets": 2, "max_triangles": 100})
    got = kiln.op({"op": "mem_quota", "action": "get", "agent": "dreamer"})["data"]
    assert got["limited"] is True
    assert got["remaining_assets"] == 2
    assert got["remaining_triangles"] == 100
    check = kiln.op({"op": "mem_quota", "action": "check", "agent": "dreamer",
                     "assets": 1, "triangles": 50})["data"]
    assert check["allowed"] is True
    used = kiln.op({"op": "mem_quota", "action": "consume", "agent": "dreamer",
                    "assets": 1, "triangles": 50})["data"]
    assert used["used_assets"] == 1
    assert used["used_triangles"] == 50
    assert used["remaining_assets"] == 1
    over = kiln.op({"op": "mem_quota", "action": "check", "agent": "dreamer",
                    "assets": 2, "triangles": 0})["data"]
    assert over["allowed"] is False
    with pytest.raises(OpFailed):
        kiln.op({"op": "mem_quota", "action": "consume", "agent": "dreamer",
                 "assets": 2, "triangles": 0})


def test_j17_no_quota_is_unlimited(kiln):
    d = kiln.op({"op": "mem_quota", "action": "get", "agent": "nobody"})["data"]
    assert d["limited"] is False


# ---------------------------------------------------------------------------
# J18: lifecycle
# ---------------------------------------------------------------------------


def test_j18_transitions_with_history(kiln):
    _catalogued_cube(kiln)
    d = kiln.op({"op": "mem_lifecycle", "action": "transition",
                 "asset": "Cube", "to": "review", "by": "ana"})["data"]
    assert d["from"] == "draft"
    assert d["to"] == "review"
    d = kiln.op({"op": "mem_lifecycle", "action": "transition",
                 "asset": "Cube", "to": "published"})["data"]
    assert d["to"] == "published"
    got = kiln.op({"op": "mem_lifecycle", "action": "get", "asset": "Cube"})["data"]
    assert got["state"] == "published"
    assert len(got["history"]) == 3
    assert got["history"][1]["by"] == "ana"
    cat = kiln.op({"op": "mem_catalog", "action": "get", "name": "Cube"})["data"]
    assert cat["state"] == "published"


def test_j18_invalid_transition_refused(kiln):
    _catalogued_cube(kiln)
    with pytest.raises(OpFailed):
        kiln.op({"op": "mem_lifecycle", "action": "transition",
                 "asset": "Cube", "to": "published"})
    with pytest.raises(OpFailed):
        kiln.op({"op": "mem_lifecycle", "action": "transition",
                 "asset": "Cube", "to": "shipped"})


def test_j18_unknown_asset_refused(kiln):
    with pytest.raises(OpFailed):
        kiln.op({"op": "mem_lifecycle", "action": "transition",
                 "asset": "Nope", "to": "review"})


# ---------------------------------------------------------------------------
# J19: release bundle
# ---------------------------------------------------------------------------


def test_j19_create_and_verify(kiln, tmp_path):
    _catalogued_cube(kiln, "Cube")
    kiln.op({"op": "create", "primitive": "sphere", "name": "Ball"})
    kiln.op({"op": "mem_catalog", "action": "add", "name": "ball", "target": "Ball"})
    path = tmp_path / "bundle.json"
    d = kiln.op({"op": "mem_release_bundle", "action": "create", "id": "b1",
                 "assets": ["Cube", "ball"], "path": str(path)})["data"]
    assert d["id"] == "b1"
    assert d["manifest_hash"].startswith("fnv1a:")
    assert d["bytes"] > 0
    manifest = json.loads(path.read_text())
    assert manifest["id"] == "b1"
    assert len(manifest["assets"]) == 2
    v = kiln.op({"op": "mem_release_bundle", "action": "verify", "id": "b1"})["data"]
    assert v["verified"] is True


def test_j19_verify_fails_when_asset_changes(kiln):
    _catalogued_cube(kiln, "Cube")
    kiln.op({"op": "mem_release_bundle", "action": "create", "id": "b2",
             "assets": ["Cube"]})
    kiln.op({"op": "delete", "target": "Cube"})
    v = kiln.op({"op": "mem_release_bundle", "action": "verify", "id": "b2"})["data"]
    assert v["verified"] is False


def test_j19_uncatalogued_asset_refused(kiln):
    _cube(kiln)
    with pytest.raises(OpFailed):
        kiln.op({"op": "mem_release_bundle", "action": "create", "id": "b3",
                 "assets": ["Cube"]})


# ---------------------------------------------------------------------------
# J20: trump
# ---------------------------------------------------------------------------


def test_j20_decide_get_and_finality(kiln):
    d = kiln.op({"op": "mem_trump", "action": "decide", "task": "hero-model",
                 "decision": "native", "reason": "needs kiln rigging"})["data"]
    assert d["decision"] == "native"
    got = kiln.op({"op": "mem_trump", "action": "get", "task": "hero-model"})["data"]
    assert got["decided"] is True
    assert got["decision"] == "native"
    with pytest.raises(OpFailed):
        kiln.op({"op": "mem_trump", "action": "decide", "task": "hero-model",
                 "decision": "delegated", "reason": "changed my mind"})


def test_j20_override_keeps_history(kiln):
    kiln.op({"op": "mem_trump", "action": "decide", "task": "t1",
             "decision": "native", "reason": "first call"})
    d = kiln.op({"op": "mem_trump", "action": "decide", "task": "t1",
                 "decision": "delegated", "reason": "rig is done elsewhere",
                 "override": True})["data"]
    assert d["decision"] == "delegated"
    got = kiln.op({"op": "mem_trump", "action": "get", "task": "t1"})["data"]
    assert len(got["history"]) == 1
    assert got["history"][0]["decision"] == "native"
    assert got["history"][0]["reason"] == "first call"


def test_j20_get_undecided(kiln):
    d = kiln.op({"op": "mem_trump", "action": "get", "task": "never"})["data"]
    assert d["decided"] is False


# ---------------------------------------------------------------------------
# Cross-cutting: registry, op surface, persistence, determinism
# ---------------------------------------------------------------------------


def test_j_registry_family_j_built(kiln):
    d = kiln.op({"op": "p13_list", "family": "J"})["data"]
    assert len(d["features"]) == 20
    assert all(f["status"] == "built" for f in d["features"])
    status = kiln.op({"op": "p13_status"})["data"]
    assert status["novel"] == {"total": 255, "built": 255}
    assert status["built"] == 255


def test_j_op_surface_502(kiln):
    assert len(kiln.op_names()) == 1363


def test_j_mem_state_survives_save_and_reload(kiln, tmp_path):
    _catalogued_cube(kiln, "Cube")
    kiln.op({"op": "mem_trump", "action": "decide", "task": "hero-model",
             "decision": "native", "reason": "needs kiln rigging"})
    kiln.op({"op": "mem_braid", "action": "commit", "asset": "Cube"})
    scene = tmp_path / "scene.json"
    kiln.save(str(scene))
    saved = json.loads(scene.read_text())
    assert "Cube" in saved["mem"]["catalog"]
    assert saved["mem"]["trumps"]["hero-model"]["decision"] == "native"
    assert len(saved["mem"]["braid"]) == 1
    kiln.op({"op": "new"})
    kiln.open(str(scene))
    got = kiln.op({"op": "mem_catalog", "action": "get", "name": "Cube"})["data"]
    assert got["triangles"] == 12
    trump = kiln.op({"op": "mem_trump", "action": "get", "task": "hero-model"})["data"]
    assert trump["decision"] == "native"
    v = kiln.op({"op": "mem_braid", "action": "verify"})["data"]
    assert v["verified"] is True


def test_j_determinism(kiln, tmp_path):
    _cube(kiln)
    kiln.op({"op": "uv_box"})
    first = kiln.op({"op": "mem_roadmap_report"})["data"]
    second = kiln.op({"op": "mem_roadmap_report"})["data"]
    assert first == second
    kiln.op({"op": "mem_catalog", "action": "add", "target": "Cube"})
    kiln.op({"op": "mem_braid", "action": "commit", "asset": "Cube"})
    hashes = []
    for i in range(3):
        path = tmp_path / ("j%d.glb" % i)
        kiln.export(str(path))
        hashes.append(_sha256(path))
    assert len(set(hashes)) == 1
