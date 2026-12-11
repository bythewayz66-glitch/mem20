#pragma once

// Family F — Verification as a service (P13 slice 6, v3.0).
//
// The gate other tools call. Every op here measures the live scene
// against a named, documented rule and reports the measurement with
// its verdict, instead of asking the caller to believe a claim.
// A finding is always {code, severity, mesh, message, location,
// fix_op, fix_params} so a caller can act on it without prose.
// `mesh` is the NODE name, not the mesh name: node names are unique
// in the scene and are what ops address via `target`, while mesh
// names come from the primitive ("Cube") and repeat across nodes.
//
// What this is NOT, stated the same way Families A–E state their
// limits:
//
// - There is no target-engine SDK in the engine and no Unity, Godot
//   or Unreal install on this host. `gate_preflight` and
//   `gate_import_sim` are fixed, documented rule tables over
//   measured scene values (vertex counts, texture dimensions,
//   UV presence, collision-proxy names, scene scale) — they predict
//   what the target engine's documented importer does, they do not
//   run that importer. The tables are in gate.cpp and in docs/RPC.md;
//   nothing about them is learned or probed live.
// - A "generation" is not involved here at all: the gate measures
//   what is in the scene. Where a check needs a threshold (texel
//   density variance, normal-map strength, shader-variant count,
//   scale outlier factor) the threshold is a named default in the
//   op's parameters, reported in the result, and overridable by the
//   caller — never a hidden constant.
// - `gate_interpenetration` tests triangle pairs in world space
//   with a bounding-box prefilter. Coplanar overlapping triangles
//   are NOT counted as interpenetration (the segment-triangle test
//   has no answer for them), and a mesh pair whose triangle-product
//   exceeds 200,000 is skipped and reported as not_checked rather
//   than silently passed.
// - Collision proxies are a naming convention, not a scene type:
//   a mesh whose name starts with `COL_` or `UCX_` is a proxy.
//   `gate_collision_proxy` checks that each visual mesh has a proxy
//   whose world-space bounds contain it. A scene with no proxies
//   reports one `collision_missing` warning per visual mesh, not a
//   failure, unless `require_collision` is set.
// - `gate_fixable` follows the `verify_repair_plan` precedent: a
//   finding whose code has a real fixing op in the kernel carries
//   that op and its params; a finding with no fixing op is listed
//   under `unfixable` with the reason, never given a made-up op.
//   Since v4.5 the kernel has `normal_strength`, `material_merge`
//   and `slot_clear`, so `normal_strength`, `over_budget_materials`,
//   `over_budget_textures`, `shader_variant_explosion` and
//   `material_slots_over` carry real repairs (a flat normal map, a
//   sub-one material budget, or textures no single slot_clear can
//   drop stay unfixable, with the measured reason). `non_finite`
//   and the informational codes remain unfixable.
// - All gate ops are read-only: they push no undo entry, advance
//   no tick, and write no files. The gate never fixes anything
//   itself; it names the fix.

#include <nlohmann/json.hpp>
#include <string>
#include <vector>

namespace kiln {

struct Scene;
struct Document;

/// Result of one gate op: ok/message plus structured data. ops.cpp
/// converts this into an OpResult; the gate module never touches the
/// dispatcher, so it cannot create an op-surface drift on its own.
struct GateResult {
    bool ok = true;
    std::string message;
    nlohmann::json data = nlohmann::json::object();
};

// F01 — validate any mesh in the scene through the full gate suite.
// An imported mesh is validated the same way as an authored one:
// the gate measures what is in the scene, not how it got there.
GateResult gate_validate_op(const Scene& scene, const nlohmann::json& op);
// F02 — enforce poly, texture and material budgets.
GateResult gate_budget_op(const Scene& scene, const nlohmann::json& op);
// F03 — machine-readable conformance report, not prose.
GateResult gate_report_op(const Scene& scene, const nlohmann::json& op);
// F04 — pre-flight an asset for Unity, Godot or Unreal.
GateResult gate_preflight_op(const Scene& scene, const nlohmann::json& op);
// F05 — predict what the target engine will do to this asset.
GateResult gate_import_sim_op(const Scene& scene, const nlohmann::json& op);
// F06 — predict draw calls, triangles, texture memory.
GateResult gate_perf_predict_op(const Scene& scene, const nlohmann::json& op);
// F07 — texture memory and dimension budget checks.
GateResult gate_texture_budget_op(const Scene& scene, const nlohmann::json& op);
// F08 — estimate shader variant explosion.
GateResult gate_shader_variants_op(const Scene& scene, const nlohmann::json& op);
// F09 — verify each LOD actually reduces and stays valid.
GateResult gate_lod_chain_op(const Scene& scene, const nlohmann::json& op);
// F10 — verify collision proxies enclose the visual mesh.
GateResult gate_collision_proxy_op(const Scene& scene, const nlohmann::json& op);
// F11 — material and slot budget checks.
GateResult gate_material_count_op(const Scene& scene, const nlohmann::json& op);
// F12 — UV overlap detection with a spatial heatmap.
GateResult gate_uv_overlap_op(const Scene& scene, const nlohmann::json& op);
// F13 — texel-density variance report.
GateResult gate_texel_density_op(const Scene& scene, const nlohmann::json& op);
// F14 — normal-map strength validation.
GateResult gate_normal_strength_op(const Scene& scene, const nlohmann::json& op);
// F15 — non-manifold report with locations.
GateResult gate_nonmanifold_op(const Scene& scene, const nlohmann::json& op);
// F16 — degenerate geometry report.
GateResult gate_degenerate_op(const Scene& scene, const nlohmann::json& op);
// F17 — scale coherence across an asset set.
GateResult gate_scale_consistency_op(const Scene& scene, const nlohmann::json& op);
// F18 — naming-convention conformance.
GateResult gate_naming_op(const Scene& scene, const nlohmann::json& op);
// F19 — detect mesh interpenetration in a scene.
GateResult gate_interpenetration_op(const Scene& scene, const nlohmann::json& op);
// F20 — every finding carries the op that fixes it (or is listed
// under `unfixable` with the reason when no such op exists).
GateResult gate_fixable_op(const Scene& scene, const nlohmann::json& op);

}  // namespace kiln
