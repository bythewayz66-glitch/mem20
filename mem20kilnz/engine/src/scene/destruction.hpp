#pragma once

// v6 slice 4 — destruction & dynamics quality: breakage judged
// with numbers, not eyeballed.
//
// What existed: rigid/cloth/soft physics bakes and their verify
// family. Nothing knew whether a fracture pattern suited the
// material, whether debris volume conserved the volume that
// detached, whether a collapse sequence respected its supports,
// or whether a damaged body could honestly be reset. An agent
// could shatter a wall and hope it read as stone, not glass.
//
// This slice is that layer, own-design and agent-native: Blender
// has cell fracture and rigid bodies for humans; it has no op
// that grades fracture-cell distribution against a declared
// material model, audits debris volume conservation, names the
// collapse-order violation, predicts collapse order from
// integrity and load, or gates destruction quality on numbers.
//
// v7 slice 2 — fracture shards: fracture_generate now cuts the
// target's real mesh. Seeds are placed deterministically inside
// the target bounds; each cell is the power-diagram (weighted
// Voronoi) region of its seed, computed by clipping the target
// mesh against every bisector half-space and capping the cut.
// Shards are real mesh nodes whose measured volumes sum to the
// target mesh volume by construction; debris from a detached
// cell is that cell's shard node, not a cube. Shards of a convex
// target are convex; a non-convex target yields shards that are
// the true intersection (possibly several cap loops), measured
// the same way. Seed weights come from the material spread
// model, so glass breaks unevenly and metal comparatively even.
//
// Model honesty: a destruction body is DECLARED state bound to a
// target node — material class, toughness, density, support
// links. Settling is analytic ballistic motion to the ground
// plane, then (v7 slice 4) contact resolution: PCA-OBB pieces,
// PBD gravity substeps + SAT MTV projection + support drop.
// Positional only — no rotation or restitution; a
// stacking solver, not full rigid-body dynamics.
// Material constants (toughness, density, expected cell-size
// spread) are a stated model, named as such in every report.
//
// Scene layout changed (destruction_bodies), serialized in scene
// JSON so save/load, undo and the journal round-trip it; deploy
// needs a clean rebuild.
//
// Read-only: destruction_body_list, destruction_body_inspect,
//   fracture_pattern_report, shard_report, damage_state_report,
//   debris_budget_report, debris_coverage_report,
//   structural_integrity_report, collapse_sequence_report,
//   collapse_prediction_report, impact_energy_report,
//   fracture_plausibility_report, debris_velocity_report,
//   damage_history_report, support_load_report,
//   destruction_audit, destruction_gate,
//   reset_readiness_report, dynamics_stability_report,
//   debris_contact_report.
// Mutating: destruction_body_declare, destruction_body_remove,
//   destruction_body_copy, fracture_generate, fracture_refine,
//   damage_apply, debris_spawn, debris_settle, debris_prune,
//   support_link_add, support_link_remove,
//   collapse_sequence_set, collapse_step, fracture_repair,
//   destruction_reset, destruction_repair_pass,
//   debris_contact_resolve.

#include "../core/math.hpp"

#include <nlohmann/json.hpp>
#include <string>
#include <vector>

namespace kiln {

struct Scene;

/// One fracture cell: a seeded shard of the target mesh.
/// `volume_frac` is the shard's measured volume over the summed
/// shard volume and sums to 1 across a body's cells. `seed` and
/// `weight` define its power-diagram region; `shard_node` names
/// the real shard mesh node (empty for copied/refined-away
/// cells with no geometry of their own). State is
/// intact | cracked | detached.
struct FractureCell {
    Vec3 center{0, 0, 0};
    Vec3 seed{0, 0, 0};
    double weight = 0;
    double volume_frac = 0;
    double shard_volume = 0;
    int shard_faces = 0;
    std::string shard_node;
    std::string state = "intact";
};

/// One debris piece spawned from a detached cell. `node` names
/// the real node in the scene — the cell's shard mesh when the
/// cell has one (`geometry` = "shard"), otherwise a cube sized
/// by volume (`geometry` = "cube", copied bodies only).
struct DebrisPiece {
    std::string node;
    std::string geometry = "cube";
    double volume = 0;
    Vec3 velocity{0, 0, 0};
    Vec3 rest{0, 0, 0};
    bool settled = false;
    int cell = -1;
};

/// One recorded damage event. kind is impact | blast | heat |
/// fatigue | crush; magnitude is declared energy in the model's
/// abstract units (see impact_energy_report).
struct DamageEvent {
    std::string kind;
    double magnitude = 0;
    Vec3 at{0, 0, 0};
    double integrity_before = 1;
    double integrity_after = 1;
};

/// A declared destruction body (v6 slice 4) bound to a target node.
struct DestructionBody {
    std::string name;
    std::string target;
    std::string material = "stone";
    double toughness = 0.8;
    double density = 2600;
    double volume = 1.0;
    double integrity = 1.0;
    bool grounded = true;
    bool collapsed = false;
    int collapse_order = -1;
    int seed = 1;
    std::vector<FractureCell> cells;
    std::vector<DebrisPiece> debris;
    std::vector<std::string> supports;
    std::vector<DamageEvent> events;
};

nlohmann::json destruction_bodies_to_json(
    const std::vector<DestructionBody>& bodies);
void destruction_bodies_from_json(const nlohmann::json& j,
                                  std::vector<DestructionBody>& bodies);

struct DestructionResult {
    bool ok = true;
    std::string message;
    nlohmann::json data = nlohmann::json::object();
};

DestructionResult destruction_body_list_op(Scene& s, const nlohmann::json& op);
DestructionResult destruction_body_inspect_op(Scene& s, const nlohmann::json& op);
DestructionResult fracture_pattern_report_op(Scene& s, const nlohmann::json& op);
DestructionResult shard_report_op(Scene& s, const nlohmann::json& op);
DestructionResult damage_state_report_op(Scene& s, const nlohmann::json& op);
DestructionResult debris_budget_report_op(Scene& s, const nlohmann::json& op);
DestructionResult debris_coverage_report_op(Scene& s, const nlohmann::json& op);
DestructionResult structural_integrity_report_op(Scene& s, const nlohmann::json& op);
DestructionResult collapse_sequence_report_op(Scene& s, const nlohmann::json& op);
DestructionResult collapse_prediction_report_op(Scene& s, const nlohmann::json& op);
DestructionResult impact_energy_report_op(Scene& s, const nlohmann::json& op);
DestructionResult fracture_plausibility_report_op(Scene& s, const nlohmann::json& op);
DestructionResult debris_velocity_report_op(Scene& s, const nlohmann::json& op);
DestructionResult damage_history_report_op(Scene& s, const nlohmann::json& op);
DestructionResult support_load_report_op(Scene& s, const nlohmann::json& op);
DestructionResult destruction_audit_op(Scene& s, const nlohmann::json& op);
DestructionResult destruction_gate_op(Scene& s, const nlohmann::json& op);
DestructionResult reset_readiness_report_op(Scene& s, const nlohmann::json& op);
DestructionResult dynamics_stability_report_op(Scene& s, const nlohmann::json& op);
DestructionResult debris_contact_report_op(Scene& s, const nlohmann::json& op);
DestructionResult destruction_body_declare_op(Scene& s, const nlohmann::json& op);
DestructionResult destruction_body_remove_op(Scene& s, const nlohmann::json& op);
DestructionResult destruction_body_copy_op(Scene& s, const nlohmann::json& op);
DestructionResult fracture_generate_op(Scene& s, const nlohmann::json& op);
DestructionResult fracture_refine_op(Scene& s, const nlohmann::json& op);
DestructionResult damage_apply_op(Scene& s, const nlohmann::json& op);
DestructionResult debris_spawn_op(Scene& s, const nlohmann::json& op);
DestructionResult debris_settle_op(Scene& s, const nlohmann::json& op);
DestructionResult debris_prune_op(Scene& s, const nlohmann::json& op);
DestructionResult support_link_add_op(Scene& s, const nlohmann::json& op);
DestructionResult support_link_remove_op(Scene& s, const nlohmann::json& op);
DestructionResult collapse_sequence_set_op(Scene& s, const nlohmann::json& op);
DestructionResult collapse_step_op(Scene& s, const nlohmann::json& op);
DestructionResult fracture_repair_op(Scene& s, const nlohmann::json& op);
DestructionResult destruction_reset_op(Scene& s, const nlohmann::json& op);
DestructionResult destruction_repair_pass_op(Scene& s, const nlohmann::json& op);
DestructionResult debris_contact_resolve_op(Scene& s, const nlohmann::json& op);

}  // namespace kiln
