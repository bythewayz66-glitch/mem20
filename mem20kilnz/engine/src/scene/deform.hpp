#pragma once

// v5 slice 10 — verification round 2 + deformation quality.
//
// Slice 3 built the verify_<domain>_check/gate/repair triads: structural
// sanity (dangling bones, bad fps, out-of-range material fields, spec
// plausibility). This slice goes one level deeper, to the numbers an
// agent needs before a human ever sees the model:
//
// - verify_rig_deep: per-bone influence census (verts, total/max weight,
//   dominant share, entropy), orphan bones, bone length vs child distance.
// - verify_anim_deep: curve continuity — velocity jumps at keys, tangent
//   mismatch, segment overshoot past key values, loop seam delta.
// - verify_material_deep: energy conservation — diffuse + specular +
//   transmission budget per material, named violations over 1.0.
// - verify_physics_deep: mass/inertia plausibility from the actual mesh
//   volume (tetrahedral integration: volume, centre of mass, inertia
//   tensor diagonal, radius of gyration), density check when mass given.
// - Deformation quality: posed-vs-rest volume/area/edge-stretch measured
//   from deform_positions, candy-wrapper twist collapse (cross-section
//   area along the bone axis, posed vs rest), per-joint influence-zone
//   deformation, pose stress test (every bone through extreme rotations,
//   worst volume loss per joint named).
// - Skin weight instruments: audit (bad sums, orphans, negatives,
//   duplicate slots, sharp gradient edges named worst-first), repair,
//   Laplacian smoothing with measured gradient, prune, nearest-vertex
//   transfer, L/R mirror by joint-name suffix.
// - Correctives: deform_correct builds a corrective shape key for a
//   named bone twist/bend — radial expansion in the blend zone, gain
//   searched against measured posed volume — and applies pose+shape
//   together, reporting volume loss before/after. The shape is ordinary
//   scene state (save/load/undo round-trip); corrective_apply re-applies
//   pose+value, corrective_remove deletes it.
//
// Own design, agent-native: Blender has weight paint for humans and no
// measured volume-loss, twist-collapse, stress-test, or corrective-gain
// instruments an agent can call and gate on. Every op measures with a
// named formula, mutating ops report before/after, unsupported inputs
// refuse by name. No scene layout change: correctives are shape keys.
//
// Read-only: verify_rig_deep, verify_anim_deep, verify_material_deep,
//   verify_physics_deep, skin_weight_audit, weight_gradient_report,
//   deform_quality_report, deform_volume_report, deform_stretch_map,
//   deform_twist_report, deform_joint_report, pose_stress_test,
//   deform_compare, corrective_list, deform_gate, deform_audit.
// Mutating: skin_weight_repair, skin_weight_smooth, skin_weight_prune,
//   skin_weight_transfer, weight_mirror, deform_correct,
//   deform_volume_restore, deform_relax, corrective_apply,
//   corrective_remove, pose_stress_repair, deform_repair_pass.

#include <nlohmann/json.hpp>
#include <string>

namespace kiln {

struct Scene;

struct DeformResult {
    bool ok = true;
    std::string message;
    nlohmann::json data = nlohmann::json::object();
};

DeformResult verify_rig_deep_op(const Scene& scene, const nlohmann::json& op);
DeformResult verify_anim_deep_op(const Scene& scene, const nlohmann::json& op);
DeformResult verify_material_deep_op(const Scene& scene, const nlohmann::json& op);
DeformResult verify_physics_deep_op(const Scene& scene, const nlohmann::json& op);
DeformResult skin_weight_audit_op(const Scene& scene, const nlohmann::json& op);
DeformResult weight_gradient_report_op(const Scene& scene, const nlohmann::json& op);
DeformResult deform_quality_report_op(const Scene& scene, const nlohmann::json& op);
DeformResult deform_volume_report_op(const Scene& scene, const nlohmann::json& op);
DeformResult deform_stretch_map_op(const Scene& scene, const nlohmann::json& op);
DeformResult deform_twist_report_op(const Scene& scene, const nlohmann::json& op);
DeformResult deform_joint_report_op(const Scene& scene, const nlohmann::json& op);
DeformResult pose_stress_test_op(const Scene& scene, const nlohmann::json& op);
DeformResult deform_compare_op(const Scene& scene, const nlohmann::json& op);
DeformResult corrective_list_op(const Scene& scene, const nlohmann::json& op);
DeformResult deform_gate_op(const Scene& scene, const nlohmann::json& op);
DeformResult deform_audit_op(const Scene& scene, const nlohmann::json& op);

DeformResult skin_weight_repair_op(Scene& scene, const nlohmann::json& op);
DeformResult skin_weight_smooth_op(Scene& scene, const nlohmann::json& op);
DeformResult skin_weight_prune_op(Scene& scene, const nlohmann::json& op);
DeformResult skin_weight_transfer_op(Scene& scene, const nlohmann::json& op);
DeformResult weight_mirror_op(Scene& scene, const nlohmann::json& op);
DeformResult deform_correct_op(Scene& scene, const nlohmann::json& op);
DeformResult deform_volume_restore_op(Scene& scene, const nlohmann::json& op);
DeformResult deform_relax_op(Scene& scene, const nlohmann::json& op);
DeformResult corrective_apply_op(Scene& scene, const nlohmann::json& op);
DeformResult corrective_remove_op(Scene& scene, const nlohmann::json& op);
DeformResult pose_stress_repair_op(Scene& scene, const nlohmann::json& op);
DeformResult deform_repair_pass_op(Scene& scene, const nlohmann::json& op);

}  // namespace kiln
