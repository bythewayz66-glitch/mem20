"""v6 slice 8 — agent collaboration round 2.

34 new own-design ops: 1158 -> 1192, AI-only 888 -> 922 of 1,000.
Task decomposition with dependencies, work claiming under
expiring leases (logical tick), scope-conflict refusal, review
verdicts between agents (self-review refused), handoff
packages, weighted consensus, ownership/coverage/stale/quality
reports, audit/gate/repair with before/after numbers. Declared
state judged by stated rules; no process scheduling claimed.

Acceptance: a decomposed build schedules topologically with a
measured critical path; claims refuse scope conflicts and unmet
dependencies by name; completion without evidence refuses;
self-review refuses; an expired lease is named by audit and
released by repair; a planted dependency cycle is named;
consensus reaches two-thirds only with the votes to prove it.
"""

from __future__ import annotations

import pytest

from mem20kilnz.errors import OpFailed

CREW_OPS = (
    "crew_task_list", "crew_task_inspect", "crew_plan_report",
    "crew_dependency_report", "crew_claim_conflict_report",
    "crew_lease_report", "crew_workload_report",
    "crew_review_report", "crew_consensus_report",
    "crew_handoff_report", "crew_ownership_report",
    "crew_blocked_report", "crew_schedule_report",
    "crew_coverage_report", "crew_stale_report",
    "crew_quality_report", "crew_audit", "crew_gate",
    "crew_task_declare", "crew_task_remove", "crew_task_copy",
    "crew_task_decompose", "crew_task_claim", "crew_task_release",
    "crew_task_progress", "crew_task_complete", "crew_task_block",
    "crew_review_submit", "crew_handoff_offer",
    "crew_handoff_accept", "crew_consensus_vote",
    "crew_lease_extend", "crew_reassign", "crew_repair_pass",
)


def op(kiln, payload):
    return kiln.op(payload)["data"]


def _plan(kiln):
    kiln.reset()
    op(kiln, {"op": "crew_task_declare", "task": "Hull",
              "created_by": "lead", "scope": ["HullMesh"],
              "effort": 4, "priority": 5})
    return op(kiln, {"op": "crew_task_decompose", "task": "Hull",
                     "parts": ["HullFrame", "HullSkin"]})


def test_op_surface_is_1192(kiln):
    assert kiln.ping()["ops"] == 1278
    names = kiln.op_names()
    for name in CREW_OPS:
        assert name in names


def test_decompose_schedule_critical_path(kiln):
    dec = _plan(kiln)
    assert dec["created"] == ["HullFrame", "HullSkin"]
    assert dec["effort_each"] == 2
    assert dec["parent_status"] == "blocked"
    dep = op(kiln, {"op": "crew_dependency_report"})
    assert dep["acyclic"] is True
    assert dep["edges"] == 2
    # Hull (4) after a part (2): critical path 6.
    assert dep["critical_path_effort"] == 6
    assert dep["critical_path"][-1] == "Hull"
    sched = op(kiln, {"op": "crew_schedule_report"})
    assert sched["schedulable"] is True
    assert sched["order"][-1] == "Hull"
    assert set(sched["ready"]) == {"HullFrame", "HullSkin"}
    plan = op(kiln, {"op": "crew_plan_report"})
    assert plan["tasks"] == 3
    assert plan["completion"] == 0


def test_claim_conflicts_and_dependencies_refuse(kiln):
    _plan(kiln)
    # Parent depends on unfinished parts: claim refuses by name.
    with pytest.raises(OpFailed, match="dependencies not done"):
        op(kiln, {"op": "crew_task_claim", "task": "Hull",
                  "agent": "builder_a"})
    op(kiln, {"op": "crew_task_claim", "task": "HullFrame",
              "agent": "builder_a"})
    # HullSkin shares HullMesh scope under another owner: refuse.
    with pytest.raises(OpFailed, match="scope conflict"):
        op(kiln, {"op": "crew_task_claim", "task": "HullSkin",
                  "agent": "builder_b"})
    # Same owner may hold both.
    got = op(kiln, {"op": "crew_task_claim", "task": "HullSkin",
                    "agent": "builder_a"})
    assert got["owner"] == "builder_a"
    # Live lease blocks takeover.
    with pytest.raises(OpFailed, match="live lease"):
        op(kiln, {"op": "crew_task_claim", "task": "HullFrame",
                  "agent": "builder_b"})
    conf = op(kiln, {"op": "crew_claim_conflict_report"})
    assert conf["clean"] is True


def test_complete_evidence_and_review_rules(kiln):
    _plan(kiln)
    op(kiln, {"op": "crew_task_claim", "task": "HullFrame",
              "agent": "builder_a"})
    with pytest.raises(OpFailed, match="evidence"):
        op(kiln, {"op": "crew_task_complete", "task": "HullFrame"})
    op(kiln, {"op": "crew_task_progress", "task": "HullFrame",
              "progress": 0.5})
    done = op(kiln, {"op": "crew_task_complete", "task": "HullFrame",
                     "evidence": "frame built, numbers attached"})
    assert done["status"] == "done"
    with pytest.raises(OpFailed, match="self-review"):
        op(kiln, {"op": "crew_review_submit", "task": "HullFrame",
                  "reviewer": "builder_a", "verdict": "approve"})
    with pytest.raises(OpFailed, match="unknown verdict"):
        op(kiln, {"op": "crew_review_submit", "task": "HullFrame",
                  "reviewer": "builder_b", "verdict": "shrug"})
    rev = op(kiln, {"op": "crew_review_submit", "task": "HullFrame",
                    "reviewer": "builder_b", "verdict": "approve",
                    "score": 0.9})
    assert rev["task_status"] == "done"
    q = op(kiln, {"op": "crew_quality_report"})
    assert q["done"] == 1 and q["approved"] == 1
    assert q["approval_rate"] == 1.0 and q["evidence_rate"] == 1.0
    # request_changes reopens.
    rev2 = op(kiln, {"op": "crew_review_submit", "task": "HullFrame",
                     "reviewer": "lead", "verdict": "request_changes"})
    assert rev2["task_status"] == "in_progress"


def test_handoff_and_consensus(kiln):
    _plan(kiln)
    op(kiln, {"op": "crew_task_claim", "task": "HullFrame",
              "agent": "builder_a"})
    offer = op(kiln, {"op": "crew_handoff_offer", "task": "HullFrame",
                      "to": "builder_b", "summary": "half done",
                      "artifacts": ["HullMesh"]})
    with pytest.raises(OpFailed, match="addressed to"):
        op(kiln, {"op": "crew_handoff_accept",
                  "handoff": offer["handoff"], "agent": "lead"})
    acc = op(kiln, {"op": "crew_handoff_accept",
                    "handoff": offer["handoff"], "agent": "builder_b"})
    assert acc["owner"] == "builder_b"
    for voter, choice in [("builder_a", "matte"), ("builder_b", "matte"),
                          ("lead", "gloss")]:
        op(kiln, {"op": "crew_consensus_vote", "topic": "finish",
                  "voter": voter, "choice": choice})
    cons = op(kiln, {"op": "crew_consensus_report", "topic": "finish"})
    topic = cons["topics"][0]
    assert topic["winner"] == "matte"
    assert abs(topic["winner_share"] - 2 / 3) < 1e-9
    assert topic["consensus"] is True
    # Changing a vote replaces it (latest per voter counts).
    op(kiln, {"op": "crew_consensus_vote", "topic": "finish",
              "voter": "lead", "choice": "matte"})
    cons2 = op(kiln, {"op": "crew_consensus_report", "topic": "finish"})
    assert cons2["topics"][0]["winner_share"] == 1.0


def test_cycle_named_and_lease_expiry_repaired(kiln):
    kiln.reset()
    op(kiln, {"op": "crew_task_declare", "task": "A",
              "depends_on": ["B"], "effort": 1})
    op(kiln, {"op": "crew_task_declare", "task": "B",
              "depends_on": ["A"], "effort": 1})
    dep = op(kiln, {"op": "crew_dependency_report"})
    assert dep["acyclic"] is False
    assert set(dep["cycle_members"]) == {"A", "B"}
    sched = op(kiln, {"op": "crew_schedule_report"})
    assert sched["schedulable"] is False

    kiln.reset()
    op(kiln, {"op": "crew_task_declare", "task": "Solo",
              "scope": ["SoloMesh"], "lease_ticks": 2})
    op(kiln, {"op": "crew_task_claim", "task": "Solo",
              "agent": "builder_a"})
    # Advance the logical tick past the lease.
    for i in range(4):
        op(kiln, {"op": "crew_consensus_vote", "topic": "t",
                  "voter": f"v{i}", "choice": "x"})
    lease = op(kiln, {"op": "crew_lease_report"})
    assert lease["expired_count"] == 1
    audit = op(kiln, {"op": "crew_audit"})
    kinds = [i["kind"] for i in audit["issues"]]
    assert "lease_expired" in kinds
    gate = op(kiln, {"op": "crew_gate"})
    assert gate["score"] < 1.0
    repair = op(kiln, {"op": "crew_repair_pass"})
    assert repair["issues_after"] < repair["issues_before"]
    assert repair["score_after"] > repair["score_before"]
    task = op(kiln, {"op": "crew_task_inspect", "task": "Solo"})
    assert task["owner"] == "" and task["status"] == "open"
    # After expiry another agent may claim.
    got = op(kiln, {"op": "crew_task_claim", "task": "Solo",
                    "agent": "builder_b"})
    assert got["owner"] == "builder_b"


def test_unknowns_refuse_by_name(kiln):
    kiln.reset()
    with pytest.raises(OpFailed, match="unknown crew task"):
        op(kiln, {"op": "crew_task_inspect", "task": "Nope"})
    op(kiln, {"op": "crew_task_declare", "task": "One"})
    with pytest.raises(OpFailed, match="already exists"):
        op(kiln, {"op": "crew_task_declare", "task": "One"})
    with pytest.raises(OpFailed, match="unknown handoff"):
        op(kiln, {"op": "crew_handoff_accept", "handoff": "nope"})
