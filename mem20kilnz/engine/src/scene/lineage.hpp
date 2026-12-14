#pragma once

// v5 slice 9 — provenance depth + collaboration merge.
//
// Family C (prov_*) records where an asset came from: seed, recipe,
// stamp, lineage chains. This slice is the query and collaboration
// layer on top of that record, built for agents handing work to each
// other:
//
// - Bounded provenance queries over the journal (who/when/why per
//   part and per op), sized for agent context: every answer is
//   capped, counted, and paged, never the whole journal dumped.
// - Named snapshots and branches: a snapshot is the scene JSON with
//   provenance/protocol state stripped (snapshots must not nest
//   inside themselves), stored in provenance state with actor,
//   reason, journal length and content hash.
// - Semantic scene/history diff: parts added/removed, per-field
//   changes (geometry/uv/transform/material) with measured deltas —
//   bbox movement, vertex/face deltas, albedo distance — not a text
//   diff of two JSON dumps.
// - Three-way merge: two agents edit copies from a common base;
//   merge is per part, per field. A field changed on one side
//   takes that side; changed identically takes it; changed
//   differently on both sides is a named conflict with measured
//   deltas, resolvable per conflict (left/right/blend where blend
//   is defined: numeric transform/material fields, vertex positions
//   at equal count). Unresolved conflicts never apply silently:
//   the merge is stored pending and merge_resolve finishes it.
//   proto_fork (Family D) merges by replaying ops by name; this
//   merge compares resulting state semantically, so it can say
//   exactly which fields conflict and by how much.
// - replay_verify: re-run the journal into a fresh Document and
//   prove the resulting scene hash equals the live scene hash
//   (provenance/protocol state excluded, named in the result), or
//   name the drift part by part.
// - audit_model: one call, the full report an agent hands a human —
//   provenance, intent conformance, quality counts, branch/merge
//   state, replay verdict, scored checks.
//
// Own design, agent-native: Blender has no journal to query, no
// semantic three-way merge of scenes with measured conflicts, no
// replay proof, and no one-call audit. Every op measures with a
// named formula, mutating ops report before/after, unsupported
// inputs refuse by name.
//
// Read-only: provenance_query, provenance_timeline, part_history,
//   actor_report, provenance_why, provenance_chain, history_diff,
//   scene_diff, snapshot_list, snapshot_inspect, snapshot_compare,
//   branch_list, merge_preview, merge_history, replay_verify,
//   audit_model.
// Mutating: snapshot_create, snapshot_restore, snapshot_remove,
//   snapshot_rename, branch_scene, branch_checkout, branch_delete,
//   merge_scenes, merge_resolve, merge_abort,
//   provenance_annotate, audit_record.

#include <nlohmann/json.hpp>
#include <string>
#include <vector>

namespace kiln {

struct Scene;
struct Document;

struct LineageResult {
    bool ok = true;
    std::string message;
    nlohmann::json data = nlohmann::json::object();
};

LineageResult provenance_query_op(Document& doc, const nlohmann::json& op);
LineageResult provenance_timeline_op(Document& doc, const nlohmann::json& op);
LineageResult part_history_op(Document& doc, const nlohmann::json& op);
LineageResult actor_report_op(Document& doc, const nlohmann::json& op);
LineageResult provenance_why_op(Document& doc, const nlohmann::json& op);
LineageResult provenance_chain_op(Document& doc, const nlohmann::json& op);
LineageResult provenance_annotate_op(Document& doc, const nlohmann::json& op);
LineageResult history_diff_op(Document& doc, const nlohmann::json& op);
LineageResult scene_diff_op(Document& doc, const nlohmann::json& op);
LineageResult snapshot_create_op(Document& doc, const nlohmann::json& op);
LineageResult snapshot_list_op(Document& doc, const nlohmann::json& op);
LineageResult snapshot_inspect_op(Document& doc, const nlohmann::json& op);
LineageResult snapshot_restore_op(Document& doc, const nlohmann::json& op);
LineageResult snapshot_remove_op(Document& doc, const nlohmann::json& op);
LineageResult snapshot_rename_op(Document& doc, const nlohmann::json& op);
LineageResult snapshot_compare_op(Document& doc, const nlohmann::json& op);
LineageResult branch_scene_op(Document& doc, const nlohmann::json& op);
LineageResult branch_list_op(Document& doc, const nlohmann::json& op);
LineageResult branch_checkout_op(Document& doc, const nlohmann::json& op);
LineageResult branch_delete_op(Document& doc, const nlohmann::json& op);
LineageResult merge_preview_op(Document& doc, const nlohmann::json& op);
LineageResult merge_scenes_op(Document& doc, const nlohmann::json& op);
LineageResult merge_resolve_op(Document& doc, const nlohmann::json& op);
LineageResult merge_abort_op(Document& doc, const nlohmann::json& op);
LineageResult merge_history_op(Document& doc, const nlohmann::json& op);
LineageResult replay_verify_op(Document& doc, const nlohmann::json& op);
LineageResult audit_model_op(Document& doc, const nlohmann::json& op);
LineageResult audit_record_op(Document& doc, const nlohmann::json& op);

}  // namespace kiln
