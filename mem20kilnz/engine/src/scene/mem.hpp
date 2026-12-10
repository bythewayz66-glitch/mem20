#pragma once

// Family J — mem20 substrate integration (P13 slice 10, v3.0).
//
// Kilnz as a citizen of mem20, not a standalone binary that happens
// to live in the repo: toolchest registration any agent can discover,
// a memory-backed asset catalogue, content-addressed lineage in the
// braid, skills learned from op sequences that actually ran, crew
// fan-out and task splitting for subagents, chains with mem20yetiz
// and other organs, honest external-output labelling, roadmap
// reporting against the live registry, confidence handoffs, failure
// propagation, shared recipes, estate-wide dedup, a request queue
// with a schema and quotas, asset lifecycle, reproducible release
// bundles, and a recorded final say on native-vs-delegated.
//
// What this is NOT, stated the same way Families A–I state their
// limits:
//
// - There is no live mem20 server, no network, and no second
//   process in this engine. "The fleet", "the crew", "other agents"
//   and "the orchestrator" are named actors sharing this one engine,
//   the same discipline Family D uses for multi-agent protocol: a
//   crew member builds by applying real ops to the live scene (or a
//   fresh Document for measurement), a handoff is a stored record
//   another op can read back, a request is fulfilled by actually
//   building the brief. Nothing here pretends a remote call
//   happened; every record names the actor and the tick it was made
//   on, and a record that was never acted on says so.
// - The toolchest registration and the capability advertisement are
//   records in the scene, not a publish to a live registry: they
//   carry the live op count (rpc::op_names()), the live P13 built
//   counts from the registry, and the honest hardware line (no GPU
//   on this host). A consumer that needs the live mem20 toolchest
//   reads this record and publishes it; the engine does not claim
//   the publish happened.
// - Braid commits are kiln-local FNV-1a content hashes chained by
//   parent, exactly like Family C's C17 chain: they are NOT braid
//   BLAKE3 CIDs and they are NOT submitted anywhere. The Python
//   layer (mem20kilnz/braid.py) owns submission, and reports
//   honestly when the extension is not built. mem_braid verify
//   recomputes the chain from the stored records, so a tampered
//   record fails verification instead of being trusted.
// - A skill is the journal entries that actually ran, in order:
//   mem_skill_capture takes the last N successful journal entries
//   (or a named range) and stores them as steps; mem_skill_capture
//   run replays them through apply_op, atomically, and reports the
//   step that failed instead of half-running. A skill never
//   contains an op that was not in the journal, and a run that
//   fails restores the scene.
// - Crew fan-out builds every brief for real: each member's brief
//   compiles through the Family A intent plan and applies to the
//   live scene, with the member's name prefixed onto the built
//   meshes. A member whose brief does not compile is reported
//   failed with the reason, and its meshes are not invented.
//   Members run sequentially in this engine; the fan-out is a
//   partition of the work, not parallel execution, and the result
//   says so.
// - Cross-tool chains execute Kilnz steps live and record external
//   steps as external: a step naming another organ is never
//   executed by this engine and never reported as Kilnz output.
//   mem_fallback_label is the same honesty in the other direction:
//   anything an external tool produced is labelled external with
//   the tool named, and the catalogue records that origin.
// - Quotas are enforced at fulfil time, not at submit time: a
//   request over quota is refused with the quota and the usage
//   named, and usage is consumed only by a successful fulfil.
//   Fair scheduling is round-robin by submission order across
//   agents: mem_request_queue list reports the next request in
//   that order, and a single agent cannot starve the queue by
//   submitting first — its later requests wait behind other
//   agents' earlier ones.
// - The roadmap report reads the live P13 registry (built/total
//   per family, from p13_features()) and the live op count. It
//   does not read roadmaps/kilnz.json: the engine cannot assume
//   the caller's working directory, and the registry is the
//   in-engine source of truth for P13 progress. Phase status
//   beyond P13 is reported as "not in engine" rather than guessed.
// - A trump decision is final and recorded: a second decide on the
//   same task is refused unless "override" is given with a new
//   reason, and the override is appended to the decision's history
//   — the earlier decision is never rewritten.
//
// Read-only split: a mem op is read-only unless it stores state in
// Scene::mem or writes meshes to the live scene. Read-only:
// mem_toolchest (status), mem_catalog (get/list), mem_braid
// (list/verify), mem_skill_capture (list/get), mem_crew_fanout
// (list), mem_task_split (list), mem_fallback_label (get/list),
// mem_roadmap_report, mem_confidence_handoff (get/list),
// mem_failure_log (list), mem_recipe_share (fetch/list),
// mem_dedup (report), mem_request_queue (list/get),
// mem_request_protocol, mem_quota (get/check/list),
// mem_lifecycle (get/list), mem_release_bundle (list/verify),
// mem_trump (get/list). Everything else stores state or mutates
// and pushes undo like any other mutating op. A storing op that
// fails writes nothing, so its undo entry is popped by the
// dispatcher.

#include <nlohmann/json.hpp>
#include <string>
#include <vector>

namespace kiln {

struct Scene;
struct Document;

/// mem20 substrate state, stored on the Scene like IntentState,
/// ProvenanceState, ProtocolState and GenState: serialized in scene
/// JSON so save/load, undo and the journal round-trip it.
/// Everything is JSON, like ProtocolState and GenState, so there is
/// exactly one codec.
struct MemState {
    /// Toolchest registration: {"registered", "name", "version",
    /// "ops", "opset", "families", "hardware", "tick"}. Empty
    /// object until mem_toolchest register runs.
    nlohmann::json toolchest = nlohmann::json::object();
    /// Asset catalogue: name -> {"kind", "hash", "triangles",
    /// "state", "owner", "origin", "created_tick", "recipe"}.
    /// "origin" is "native" or "external"; "state" is the
    /// lifecycle state (draft/review/published/archived).
    nlohmann::json catalog = nlohmann::json::object();
    /// Braid commit chain: [{"id", "parent", "message", "asset",
    /// "content_hash", "tick"}]. Head is the last entry.
    nlohmann::json braid = nlohmann::json::array();
    /// Learned skills: name -> {"steps": [op, ...], "source",
    /// "uses", "created_tick", "last_run_tick"}.
    nlohmann::json skills = nlohmann::json::object();
    /// Crew fan-outs: name -> {"members": [...], "briefs": [...],
    /// "results": [...], "created_tick"}.
    nlohmann::json crews = nlohmann::json::object();
    /// Split tasks: id -> {"brief", "status", "assignee",
    /// "depends_on": [...], "result", "created_tick"}. Status is
    /// "pending", "done" or "failed".
    nlohmann::json tasks = nlohmann::json::object();
    /// Cross-tool chains: [{"id", "steps": [{"tool", "op",
    /// "status", "note"}], "created_tick"}]. An external step's
    /// status is "external", never "done".
    nlohmann::json chains = nlohmann::json::array();
    /// External-output labels: output id -> {"origin": "external",
    /// "tool", "note", "tick"}.
    nlohmann::json labels = nlohmann::json::object();
    /// Failure log: [{"tick", "agent", "op", "class", "message"}].
    nlohmann::json failures = nlohmann::json::array();
    /// Confidence handoffs: [{"id", "from", "to", "confidence",
    /// "uncertainty", "payload", "tick"}].
    nlohmann::json handoffs = nlohmann::json::array();
    /// Last capability advertisement: {"ops", "opset",
    /// "families", "version", "hardware", "tick"}. Empty until
    /// mem_capability_advertise runs.
    nlohmann::json advertisement = nlohmann::json::object();
    /// Shared recipes: id -> {"brief", "ops": [...], "owner",
    /// "shared", "uses", "created_tick"}.
    nlohmann::json recipes = nlohmann::json::object();
    /// Asset requests: id -> {"agent", "brief", "status",
    /// "asset", "reason", "priority", "created_tick",
    /// "fulfilled_tick"}. Status is "queued", "claimed",
    /// "fulfilled" or "refused".
    nlohmann::json requests = nlohmann::json::object();
    /// Per-agent quotas: agent -> {"max_assets",
    /// "max_triangles", "used_assets", "used_triangles"}.
    nlohmann::json quotas = nlohmann::json::object();
    /// Asset lifecycle: asset -> {"state", "history": [{"state",
    /// "tick", "by", "note"}]}.
    nlohmann::json lifecycle = nlohmann::json::object();
    /// Release bundles: id -> {"assets": [...], "manifest_hash",
    /// "provenance": {...}, "created_tick"}.
    nlohmann::json bundles = nlohmann::json::object();
    /// Trump decisions: task -> {"decision": "native" |
    /// "delegated", "reason", "tick", "agent", "history": [...]}.
    nlohmann::json trumps = nlohmann::json::object();
    /// Monotonic sequence for ids and logical ticks inside this
    /// state. Bumped by every storing op, never reset.
    int seq = 0;
};

nlohmann::json mem_state_to_json(const MemState& m);
void mem_state_from_json(const nlohmann::json& j, MemState& m);

/// Result of one mem op: ok/message plus structured data. ops.cpp
/// converts this into an OpResult; the mem module never touches the
/// dispatcher, so it cannot create an op-surface drift on its own.
struct MemResult {
    bool ok = true;
    std::string message;
    nlohmann::json data = nlohmann::json::object();
};

// J01 — register Kilnz in the toolchest (or report the
// registration). Mutating on register, read-only on status.
MemResult mem_toolchest_op(Scene& scene, const nlohmann::json& op);
// J02 — memory-backed asset catalogue: add a live mesh (measured),
// get, list, remove. Mutating on add/remove.
MemResult mem_catalog_op(Scene& scene, const nlohmann::json& op);
// J03 — content-addressed lineage in the braid: commit an asset
// (or the scene), list, verify the chain. Mutating on commit.
MemResult mem_braid_op(Scene& scene, const nlohmann::json& op);
// J04 — learn a successful op sequence as a reusable skill from
// the journal; run replays it atomically; list/get inspect.
// Mutating on capture/run.
MemResult mem_skill_capture_op(Document& doc, const nlohmann::json& op);
// J05 — fan out batch generation across a named crew: each brief
// is built for real, meshes prefixed with the member name.
// Mutating (run); list is read-only.
MemResult mem_crew_fanout_op(Document& doc, const nlohmann::json& op);
// J06 — decompose asset work for subagents: split an intent plan
// into tasks with dependencies, assigned round-robin. Mutating
// on split; list is read-only.
MemResult mem_task_split_op(Scene& scene, const nlohmann::json& op);
// J07 — chain Kilnz with mem20yetiz and other organs: Kilnz steps
// execute live, external steps are recorded as external, never
// executed. Mutating.
MemResult mem_cross_tool_op(Document& doc, const nlohmann::json& op);
// J08 — honestly label external-tool output as external. Mutating
// on add; get/list read-only.
MemResult mem_fallback_label_op(Scene& scene, const nlohmann::json& op);
// J09 — report progress against the mem20 roadmap from the live
// P13 registry and op count. Read-only.
MemResult mem_roadmap_report_op(const Scene& scene, const nlohmann::json& op);
// J10 — pass confidence and uncertainty between agents: send a
// handoff record, or list/get. Mutating on send.
MemResult mem_confidence_handoff_op(Scene& scene, const nlohmann::json& op);
// J11 — advertise capabilities to the orchestrator: live op
// count, families, version, hardware. Stores and returns the
// advertisement. Mutating.
MemResult mem_capability_advertise_op(Scene& scene, const nlohmann::json& op);
// J12 — propagate failures into the mem20 failures log: log,
// list, export to a file. Mutating on log; list/export do not
// change scene state.
MemResult mem_failure_log_op(Scene& scene, const nlohmann::json& op);
// J13 — share prompt-to-op recipes across the fleet: share (from
// explicit ops or the journal), fetch, list. Mutating on share.
MemResult mem_recipe_share_op(Document& doc, const nlohmann::json& op);
// J14 — estate-wide asset deduplication: report catalog entries
// sharing a content hash; mark keeps the first and marks the
// rest duplicates. Read-only on report; mutating on mark.
MemResult mem_dedup_op(Scene& scene, const nlohmann::json& op);
// J15 — other agents request assets; Kilnz fulfils them: submit,
// list, claim, fulfil (builds the brief for real, quota-checked),
// refuse. Mutating except list/get.
MemResult mem_request_queue_op(Document& doc, const nlohmann::json& op);
// J16 — validate an asset request against the structured schema
// and name every bad field. Read-only.
MemResult mem_request_protocol_op(const Scene& scene, const nlohmann::json& op);
// J17 — per-agent quotas and fair scheduling: set, get, check,
// consume, list. Mutating on set/consume.
MemResult mem_quota_op(Scene& scene, const nlohmann::json& op);
// J18 — draft, review, publish states for assets, with history.
// Invalid transitions are refused with the allowed list.
// Mutating on transition; get/list read-only.
MemResult mem_lifecycle_op(Scene& scene, const nlohmann::json& op);
// J19 — reproducible release bundles with provenance: create
// (manifest + hash, optional file export), list, verify.
// Mutating on create.
MemResult mem_release_bundle_op(Scene& scene, const nlohmann::json& op);
// J20 — Kilnz's decision is final on native-vs-delegated, and
// recorded: decide, get, list. A second decide needs "override"
// with a new reason; history is kept. Mutating on decide.
MemResult mem_trump_op(Scene& scene, const nlohmann::json& op);

}  // namespace kiln
