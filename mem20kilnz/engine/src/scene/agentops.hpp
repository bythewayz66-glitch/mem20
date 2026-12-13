#pragma once

// v5 slice 3 — agent protocol depth + per-domain verification
// families (Jesse, Dec 12, 2026: not AI-first, AI-only; north star
// 1,000 ops Blender does not have).
//
// What already existed and is NOT rebuilt here, named honestly:
// Family D protocol (proto_*): atomic one-shot transactions,
// idempotency keys, capability list, reviewable plans, jobs,
// checkpoints, locks/leases, receipts. Collab (collab_*): presence
// join/leave, submit-against-head with touch-set conflicts,
// per-actor undo. Family F gate (gate_*): geometry/material
// budgets and conformance. rig_validate / pbr_check / curve_report
// / seq_report: single-domain reports.
//
// The gaps this slice fills:
// - Sessions: no handoff package with a state digest another agent
//   can verify before resuming (session_handoff/resume/digest).
// - Transactions were one-shot batches; there was no open
//   transaction group an agent builds up across calls and then
//   commits or rolls back (txn_begin/apply/commit/rollback/status).
// - Idempotency had no conflict detection (same key, different op
//   silently returned the old receipt) and no receipt chain
//   (idem_apply/idem_receipt).
// - Capability handshake listed ops; it did not negotiate declared
//   needs (ops + domains) into a proceed/degraded/blocked verdict
//   (cap_negotiate).
// - Plans/jobs existed; a work queue with per-step verdicts and
//   stop-on-failure resume did not (work_submit/run/status).
// - Presence had join/leave; heartbeat with declared touch intent
//   and pre-flight conflict warnings did not
//   (presence_heartbeat/touch_conflicts).
// - Verification had geometry gates and scattered domain reports;
//   rigging/animation/material/physics/sequencer had no measured
//   check -> gate verdict -> bounded repair triad
//   (verify_<domain>_check/gate/repair). Findings name their lens
//   (slice 1) where one applies.
//
// State lives in ProtocolState::v5 (JSON), serialized with the
// scene, so save/load, undo and journal replay round-trip it.
// Everything is deterministic: logical tick, no wall clock, ids
// from counters in state. Inner ops of txn_apply / work_run /
// idem_apply run journal-silent; the wrapper entry is the record,
// so replay reproduces the batch exactly once.
//
// Physics verification is spec-based, stated plainly: the scene
// stores no physics bodies (physics_rigid takes a spec per call),
// so verify_physics_* measure a supplied spec (or the last stored
// repaired spec) — mass/dt/restitution sanity, initial
// interpenetration, duplicate names — and repair returns and
// stores a corrected spec. No simulation result is claimed.

#include <nlohmann/json.hpp>
#include <string>

namespace kiln {

struct Scene;
struct Document;

struct AgentResult {
    bool ok = true;
    std::string message;
    nlohmann::json data = nlohmann::json::object();
};

// Sessions. handoff/resume mutate (store/claim); digest reads.
AgentResult session_handoff_op(Document& doc, const nlohmann::json& op);
AgentResult session_resume_op(Document& doc, const nlohmann::json& op);
AgentResult session_digest_op(const Document& doc, const nlohmann::json& op);

// Open transaction groups. status reads; the rest mutate.
AgentResult txn_begin_op(Document& doc, const nlohmann::json& op);
AgentResult txn_apply_op(Document& doc, const nlohmann::json& op);
AgentResult txn_commit_op(Document& doc, const nlohmann::json& op);
AgentResult txn_rollback_op(Document& doc, const nlohmann::json& op);
AgentResult txn_status_op(const Document& doc, const nlohmann::json& op);

// Idempotency with conflict detection + receipt chain.
AgentResult idem_apply_op(Document& doc, const nlohmann::json& op);
AgentResult idem_receipt_op(const Document& doc, const nlohmann::json& op);

// Capability negotiation. Read-only.
AgentResult cap_negotiate_op(const Document& doc, const nlohmann::json& op);

// Work queue with per-step verdicts. status reads.
AgentResult work_submit_op(Document& doc, const nlohmann::json& op);
AgentResult work_run_op(Document& doc, const nlohmann::json& op);
AgentResult work_status_op(const Document& doc, const nlohmann::json& op);

// Presence heartbeat + touch-intent conflicts. conflicts reads.
AgentResult presence_heartbeat_op(Document& doc, const nlohmann::json& op);
AgentResult touch_conflicts_op(const Document& doc, const nlohmann::json& op);

// Per-domain verification triads. check/gate read; repair mutates.
AgentResult verify_rig_check_op(const Document& doc, const nlohmann::json& op);
AgentResult verify_rig_gate_op(const Document& doc, const nlohmann::json& op);
AgentResult verify_rig_repair_op(Document& doc, const nlohmann::json& op);
AgentResult verify_anim_check_op(const Document& doc, const nlohmann::json& op);
AgentResult verify_anim_gate_op(const Document& doc, const nlohmann::json& op);
AgentResult verify_anim_repair_op(Document& doc, const nlohmann::json& op);
AgentResult verify_material_check_op(const Document& doc, const nlohmann::json& op);
AgentResult verify_material_gate_op(const Document& doc, const nlohmann::json& op);
AgentResult verify_material_repair_op(Document& doc, const nlohmann::json& op);
AgentResult verify_physics_check_op(const Document& doc, const nlohmann::json& op);
AgentResult verify_physics_gate_op(const Document& doc, const nlohmann::json& op);
AgentResult verify_physics_repair_op(Document& doc, const nlohmann::json& op);
AgentResult verify_seq_check_op(const Document& doc, const nlohmann::json& op);
AgentResult verify_seq_gate_op(const Document& doc, const nlohmann::json& op);
AgentResult verify_seq_repair_op(Document& doc, const nlohmann::json& op);

}  // namespace kiln
