#pragma once

// Family D — Agent protocol (P13 slice 4, v3.0).
//
// Everything needed for many agents to share one scene safely. Every
// op here is a protocol capability, not a geometry op: a schema for
// the op surface, a capability handshake, atomic batches, dry runs,
// idempotency keys, pre/postconditions, invariants, read-only
// sessions, forks, locks, leases, cost estimates, budgets, job
// handles, streamed results, dependency resolution, an error
// taxonomy, receipts, reviewable plans and an op-set version.
//
// What this is NOT, stated the same way Families A–C state their
// limits:
//
// - There is no network, no server and no second process in this
//   module. "Multi-agent" means several actors (named by the
//   "actor" field on an op, or by a session id) sharing one engine
//   through the same RPC channel. Locks and leases are enforced in
//   the dispatcher for actor-tagged ops; an op with no actor is
//   treated as anonymous and is blocked while a write lock is held.
//   That rule is stated in `proto_lock`'s RPC row, not hidden.
// - Time is a logical tick, not a wall clock: the tick advances by
//   one per successfully applied mutating op (counted in the
//   apply_op wrapper from the undo stack, so a failed op never
//   advances it). A lease TTL is therefore a number of ops, not a
//   number of seconds, and the op result says so.
// - Receipts (D27) are content-addressed (FNV-1a hash chain over
//   the journal, the same scheme as Family C) and UNSIGNED in the
//   engine: there is no Ed25519 here, so no signature is claimed.
//   The receipt carries everything a signer needs (journal index,
//   op, content hash, previous hash, scene hash); signing is the
//   Python layer's job, the same split as `prov_braid_commit`.
// - The cost model (D14/D29) is a static estimator with documented
//   constants, not a measurement: create/decimate costs are exact
//   (the primitive is built in memory to count it; decimate
//   predicts current faces x ratio), render cost is pixels x
//   samples x a documented per-sample constant. Every estimate is
//   labelled as one and carries its inputs, so a caller can see
//   what it is made of. Unknown ops report "known": false rather
//   than an invented number.
// - Preconditions (D07) are declared in the protocol table and
//   enforced by every protocol batch executor (transaction,
//   plan_apply, job step, checkpoint apply, dep_resolve), which
//   refuses a batch before applying anything when a precondition
//   fails. A single op called directly keeps its own validation —
//   the table mirrors it, it does not replace it — because changing
//   the base ops' failure messages would break their tests.
// - Schemas (D01) are generated from the live advertised op list
//   at call time, so a new op cannot be missing from them. The
//   parameter tables are hand-written for the protocol ops and
//   the core ops the module could verify from the dispatcher;
//   every other op gets a generic schema that says so
//   ("parameter_coverage": "generic"). The schema op reports the
//   full/generic counts, so the coverage is a measurement, not a
//   claim.
// - Forks (D11) are snapshots plus the ops applied while the
//   branch was checked out, recorded by the apply_op wrapper.
//   Merge replays those ops by NAME onto the target branch, so
//   two branches that both created a mesh called "Cube" can
//   mis-resolve on merge; the merge report names every op it
//   applied, and a merge that fails names the conflicting op.
// - `proto_status` (D25) never reports ok without a verified
//   surface: its default checks replay the journal into a fresh
//   Document and compare scene signatures, and run the invariant
//   linter. A claim passed in is verified against the live scene
//   and reported with its evidence, never asserted.
//
// Read-only split: every proto op is read-only except the ones that
// store state — `proto_transaction` (applies its batch),
// `proto_idempotency` (when the key is new), `proto_readonly`
// (start/end), `proto_fork` (fork/checkout/merge),
// `proto_lock` (acquire/release), `proto_lease`
// (acquire/release/renew), `proto_checkpoint` (create/apply/resume),
// `proto_job` (create/step/cancel), `proto_namespace`
// (create/assign/delete), `proto_plan_apply` (plan/apply) and
// `proto_partial_failure` and `proto_dep_resolve` (they apply ops).
// The dispatcher lists the read-only ones; the rest push undo like
// any other mutating op. A storing op that fails writes nothing,
// so its undo entry is popped by the dispatcher.

#include <nlohmann/json.hpp>
#include <string>
#include <vector>

namespace kiln {

struct Scene;
struct Document;

/// Protocol state, stored on the Scene like IntentState and
/// ProvenanceState: serialized in scene JSON so save/load, undo and
/// the journal round-trip it. A branch/checkpoint snapshot is a
/// scene JSON with the "protocol" key stripped — snapshots must not
/// nest protocol state inside protocol state — and a restore saves
/// the live protocol state across the scene_from_json reset, which
/// starts from Scene{}.
struct ProtocolState {
    /// Logical clock: +1 per successfully applied mutating op.
    uint64_t tick = 0;
    /// Branch the live scene is checked out on ("main" by default).
    std::string current_branch = "main";
    /// Branches: name -> {"snapshot": <scene JSON without protocol>,
    /// "ops": [<op JSON> applied while checked out], "forked_at": n}.
    nlohmann::json branches = nlohmann::json::object();
    /// Write locks: [{"scope": "scene"|mesh name, "owner": s, "tick": n}].
    nlohmann::json locks = nlohmann::json::array();
    /// Leases: [{"scope": ..., "owner": s, "expires_tick": n}].
    nlohmann::json leases = nlohmann::json::array();
    /// Read-only session ids.
    nlohmann::json readonly_sessions = nlohmann::json::array();
    /// Registered namespace names.
    nlohmann::json namespaces = nlohmann::json::array();
    /// Idempotency keys: key -> {"receipt": {...}, "op": {...}}.
    nlohmann::json idempotency = nlohmann::json::object();
    /// Reviewable plans: [{"id", "ops", "status", "cost", "review"}].
    nlohmann::json plans = nlohmann::json::array();
    /// Jobs: [{"id", "ops", "applied", "status"}].
    nlohmann::json jobs = nlohmann::json::array();
    /// Checkpoints: [{"id", "ops", "applied", "snapshot", "status"}].
    nlohmann::json checkpoints = nlohmann::json::array();
    int next_plan = 1;
    int next_job = 1;
    int next_cp = 1;
    /// v5 slice 3 agent-protocol depth (agentops.cpp): handoffs,
    /// open transaction groups, idempotency receipt chain, work
    /// queue, presence heartbeats/intents, stored physics spec.
    /// One JSON object, same codec as the rest of this state.
    nlohmann::json v5 = nlohmann::json::object();
};

nlohmann::json protocol_to_json(const ProtocolState& st);
void protocol_from_json(const nlohmann::json& j, ProtocolState& st);

/// Result of one proto op: ok/message plus structured data. ops.cpp
/// converts this into an OpResult; the proto module never touches the
/// dispatcher, so it cannot create an op-surface drift on its own.
/// A mutating op that changed nothing (a duplicate idempotency key,
/// a partial-failure batch with zero successes) reports
/// data["mutated"] = false, so the dispatcher pops its undo entry
/// instead of advancing the tick.
struct ProtoResult {
    bool ok = true;
    std::string message;
    nlohmann::json data = nlohmann::json::object();
};

/// Dispatcher enforcement (called from apply_op_impl before the op
/// runs, only when the op mutates): a held write lock or lease, or a
/// read-only session, blocks the write. Returns true and fills
/// `reason` (which names the holder/session and the fix op) when the
/// op must not run. Lock management ops are subject to the same
/// check with the op's "actor" (or "owner") field: the owner passes,
/// anyone else is blocked, which is the correct outcome for both
/// acquire-while-held and release-by-non-owner.
bool protocol_blocks_write(const Scene& scene, const nlohmann::json& op,
                           std::string& reason);

/// Branch bookkeeping (called from the apply_op wrapper after a
/// successful mutating op): when the live scene is checked out on a
/// non-main branch, record the op on that branch so a later merge
/// can replay it. Proto ops, "new", "undo" and "redo" are never
/// recorded: replaying a fork or an undo onto a merge target is
/// not a branch change.
void protocol_note_applied(Document& doc, const nlohmann::json& op, bool mutated);

/// FNV-1a hash of the advertised op list, as "fnv1a:<16 hex>".
/// The op-set version (D30) is "1:<op count>:<hash>".
std::string protocol_opset_hash();

/// Error taxonomy (D23/D24), shared by the taxonomy op, the
/// self-describing-error op, and the failure data of the batch
/// executors: classify a message into {class, code, retryable,
/// fix_op, fix_params}. The fix op is the op that repairs the
/// situation, with the parameters it needs filled in from the
/// message where they can be recovered.
nlohmann::json protocol_classify_error(const std::string& message);

// D01 — JSON Schema for every op, generated from the live list.
ProtoResult proto_schema_op(const nlohmann::json& op);
// D02 — capability handshake; "wants" lists op names to check.
ProtoResult proto_capabilities_op(const nlohmann::json& op);
// D03 — for a wanted op name: does it exist, and what is nearest.
ProtoResult proto_gap_op(const nlohmann::json& op);
// D04 — atomic batch: all ops, or none (rollback on failure).
ProtoResult proto_transaction_op(Document& doc, const nlohmann::json& op);
// D05 — predict the effect of ops on a clone; live scene untouched.
ProtoResult proto_dry_run_op(Document& doc, const nlohmann::json& op);
// D06 — idempotency key: a retried op cannot double-apply.
ProtoResult proto_idempotency_op(Document& doc, const nlohmann::json& op);
// D07 — declare and check op preconditions (enforced by the batch
// executors; single ops keep their own validation).
ProtoResult proto_preconditions_op(const Scene& scene, const nlohmann::json& op);
// D08 — verify op postconditions by running the op on a clone.
ProtoResult proto_postconditions_op(Document& doc, const nlohmann::json& op);
// D09 — scene-level invariants plus linter.
ProtoResult proto_invariants_op(const Scene& scene, const nlohmann::json& op);
// D10 — read-only sessions: start/end/list.
ProtoResult proto_readonly_op(Scene& scene, const nlohmann::json& op);
// D11 — fork a session; branch and merge divergent work.
ProtoResult proto_fork_op(Document& doc, const nlohmann::json& op);
// D12 — multi-agent scene write locks.
ProtoResult proto_lock_op(Scene& scene, const nlohmann::json& op);
// D13 — leased claims with expiry (logical ticks), no deadlock.
ProtoResult proto_lease_op(Scene& scene, const nlohmann::json& op);
// D14 — estimate cost before spending it.
ProtoResult proto_cost_estimate_op(const Scene& scene, const nlohmann::json& op);
// D15 — plan an op sequence to fit a poly/texture budget.
ProtoResult proto_budget_plan_op(Document& doc, const nlohmann::json& op);
// D16 — solve for parameters that satisfy all budgets.
ProtoResult proto_constraint_solve_op(Document& doc, const nlohmann::json& op);
// D17 — split ops into provably independent sets.
ProtoResult proto_parallel_partition_op(const nlohmann::json& op);
// D18 — apply a batch non-atomically; report what applied first.
ProtoResult proto_partial_failure_op(Document& doc, const nlohmann::json& op);
// D19 — resumable batches: create/apply/resume/status.
ProtoResult proto_checkpoint_op(Document& doc, const nlohmann::json& op);
// D20 — long-running jobs with progress and cancellation.
ProtoResult proto_job_op(Document& doc, const nlohmann::json& op);
// D21 — incremental streamed results, not one big blob.
ProtoResult proto_stream_op(const Scene& scene,
                            const std::vector<nlohmann::json>& journal,
                            const nlohmann::json& op);
// D22 — resolve op dependencies and execute in order.
ProtoResult proto_dep_resolve_op(Document& doc, const nlohmann::json& op);
// D23 — structured, classifiable errors.
ProtoResult proto_error_taxonomy_op(const nlohmann::json& op);
// D24 — every error carries its own fix op.
ProtoResult proto_self_describing_error_op(const nlohmann::json& op);
// D25 — never report ok without a verified surface.
ProtoResult proto_status_op(Document& doc, const nlohmann::json& op);
// D26 — agent-scoped subtrees within one scene.
ProtoResult proto_namespace_op(Scene& scene, const nlohmann::json& op);
// D27 — content-addressed receipts for every mutation.
ProtoResult proto_receipt_op(const Scene& scene,
                             const std::vector<nlohmann::json>& journal,
                             const nlohmann::json& op);
// D28 — reviewable plan, then apply, as two distinct steps.
ProtoResult proto_plan_apply_op(Document& doc, const nlohmann::json& op);
// D29 — score op sequences and pick the cheaper route.
ProtoResult proto_cost_benefit_op(const Scene& scene, const nlohmann::json& op);
// D30 — detect when the op set changed under a client.
ProtoResult proto_opset_version_op(const nlohmann::json& op);

}  // namespace kiln
