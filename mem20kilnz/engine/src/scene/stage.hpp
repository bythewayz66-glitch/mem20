#pragma once

// v5 slice 12 — interop verification + scene/lighting intelligence.
//
// Two halves, one idea: prove it before it leaves, measure it before
// you call it composed.
//
// Interop verification: Family H (interop_*) predicts loss and writes
// formats; this slice MEASURES the round trip. interop_roundtrip
// exports the live scene (GLB/FBX/OBJ) to a temp file, re-imports it
// into a fresh Scene through the real importer, and diffs the two
// semantically — geometry, materials (transmission included), rig,
// animation, lights, cameras, detail fields — with every loss named
// per field, never silent. A field the format cannot carry is a named
// loss with a reason; a field that should have survived but changed
// beyond tolerance is an unnamed loss, and the acceptance bar is zero
// of those. engine_profile_check grades the scene against Godot /
// Blender / Unreal constraint profiles (bone limits, texture sizes,
// material features, name rules) BEFORE export, so the failure is
// found here, not in the other engine. interop_prepare fixes the
// fixable violations (duplicate/empty names, out-of-range material
// values); interop_bake_detail bakes detail fields to textures so
// they survive formats that have no field concept.
//
// Scene/lighting intelligence: composition, focal hierarchy, sight
// lines and scale consistency measured from world AABBs and camera
// projection; lighting scored by sampled surface coverage, contrast
// and shadow exposure with the sampling model stated in the result;
// three-point rigs generated from a subject with before/after score;
// camera framing graded against rule-of-thirds / headroom / subject
// size across a shot list, violations named per shot, and a repair
// that moves the camera and re-measures.
//
// Own design, agent-native: Blender exports and hopes; it has no
// round-trip loss instrument, no engine-profile gate, no composition
// or lighting score an agent can gate on. No scene layout change:
// rigs and cameras are ordinary nodes, settings are op parameters.
//
// Read-only: interop_roundtrip, interop_loss_report,
//   engine_profile_list, engine_profile_check,
//   scene_composition_report, focal_hierarchy_report,
//   sight_line_report, scale_consistency_report,
//   lighting_coverage_report, lighting_contrast_report,
//   lighting_shadow_report, lighting_score, camera_framing_check,
//   shot_list_check, framing_suggest, scene_audit, scene_gate.
// Mutating: lighting_three_point, lighting_design_pass,
//   lighting_balance, lighting_rig_remove, camera_frame_subject,
//   shot_list_apply, composition_arrange, focal_emphasize,
//   interop_prepare, interop_bake_detail, scene_repair_pass.

#include <nlohmann/json.hpp>
#include <string>

namespace kiln {

struct Scene;

struct StageResult {
    bool ok = true;
    std::string message;
    nlohmann::json data = nlohmann::json::object();
};

StageResult interop_roundtrip_op(const Scene& scene, const nlohmann::json& op);
StageResult interop_loss_report_op(const Scene& scene, const nlohmann::json& op);
StageResult engine_profile_list_op(const Scene& scene, const nlohmann::json& op);
StageResult engine_profile_check_op(const Scene& scene, const nlohmann::json& op);
StageResult scene_composition_report_op(const Scene& scene, const nlohmann::json& op);
StageResult focal_hierarchy_report_op(const Scene& scene, const nlohmann::json& op);
StageResult sight_line_report_op(const Scene& scene, const nlohmann::json& op);
StageResult scale_consistency_report_op(const Scene& scene, const nlohmann::json& op);
StageResult lighting_coverage_report_op(const Scene& scene, const nlohmann::json& op);
StageResult lighting_contrast_report_op(const Scene& scene, const nlohmann::json& op);
StageResult lighting_shadow_report_op(const Scene& scene, const nlohmann::json& op);
StageResult lighting_score_op(const Scene& scene, const nlohmann::json& op);
StageResult camera_framing_check_op(const Scene& scene, const nlohmann::json& op);
StageResult shot_list_check_op(const Scene& scene, const nlohmann::json& op);
StageResult framing_suggest_op(const Scene& scene, const nlohmann::json& op);
StageResult scene_audit_op(const Scene& scene, const nlohmann::json& op);
StageResult scene_gate_op(const Scene& scene, const nlohmann::json& op);

StageResult lighting_three_point_op(Scene& scene, const nlohmann::json& op);
StageResult lighting_design_pass_op(Scene& scene, const nlohmann::json& op);
StageResult lighting_balance_op(Scene& scene, const nlohmann::json& op);
StageResult lighting_rig_remove_op(Scene& scene, const nlohmann::json& op);
StageResult camera_frame_subject_op(Scene& scene, const nlohmann::json& op);
StageResult shot_list_apply_op(Scene& scene, const nlohmann::json& op);
StageResult composition_arrange_op(Scene& scene, const nlohmann::json& op);
StageResult focal_emphasize_op(Scene& scene, const nlohmann::json& op);
StageResult interop_prepare_op(Scene& scene, const nlohmann::json& op);
StageResult interop_bake_detail_op(Scene& scene, const nlohmann::json& op);
StageResult scene_repair_pass_op(Scene& scene, const nlohmann::json& op);

}  // namespace kiln
