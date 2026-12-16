#pragma once

// v7 slice 5 — rigging domain intelligence (first audit-domain slice).
//
// Jesse, Dec 15, 2026: slices 5-15 write native AI-only, real,
// meaningful tools in the domains found by the Blender gap audit
// (645 real gaps, 26 domains; rigging & animation led the top-200
// with 26 candidates). Not Blender's tools — the domain, filled with
// Kilnz instruments: declared intent, measured result, audit/repair.
//
// Candidates inspected and struck (recorded in TODO.md evidence):
// constraint copy/delete CRUD, bone-collection add/remove/show,
// pose copy/paste clipboard verbs, IK add/clear toggles, motion-path
// clear/update UI state — human-UI verbs whose conversion would be
// rebranding. What survived is the measurable territory underneath
// them: constraint calibration offsets and stack health, pose-vs-rest
// delta and pose commitment with drift proof, IK reachability and
// chain singularity, bone motion paths measured from sampled clips,
// breakdown-pose synthesis, bone coverage, constraint transfer,
// pose snapshot comparison/transfer, bone stretch ratios, and the
// composed domain audit/repair.
//
// Measurement model (stated, deterministic): world origins/rotations
// come from Scene::world_matrix (rest TRS * pose TRS up the parent
// chain — what plays, not what fields claim). Rotation delta between
// two world matrices is the angle of R_a^T R_b. Clip paths sample
// every integer frame through sample_clip_full and compose the
// hierarchy with sampled channels substituted, span capped and
// refused by name past the cap. Euler interpolation is linear in
// degrees and stated wherever used. No new scene state: ops read and
// edit existing pose/constraint/clip data, so save/load/undo/journal
// round-trip through existing serialization. No layout change.
//
// Read-only: constraint_offset_report, constraint_stack_report,
//   pose_delta_report, ik_reach_report, ik_chain_audit,
//   bone_path_report, bone_path_compare, bone_coverage_report,
//   pose_snapshot_compare, bone_stretch_report, rig_domain_audit.
// Mutating: constraint_stack_repair, pose_commit_rest,
//   breakdown_pose_synthesize, constraint_transfer, pose_transfer,
//   rig_domain_repair_pass.

#include <nlohmann/json.hpp>
#include <string>

namespace kiln {

struct Scene;

struct RigDomainResult {
    bool ok = true;
    std::string message;
    nlohmann::json data = nlohmann::json::object();
};

RigDomainResult constraint_offset_report_op(const Scene& s, const nlohmann::json& op);
RigDomainResult constraint_stack_report_op(const Scene& s, const nlohmann::json& op);
RigDomainResult constraint_stack_repair_op(Scene& s, const nlohmann::json& op);
RigDomainResult pose_delta_report_op(const Scene& s, const nlohmann::json& op);
RigDomainResult pose_commit_rest_op(Scene& s, const nlohmann::json& op);
RigDomainResult ik_reach_report_op(const Scene& s, const nlohmann::json& op);
RigDomainResult ik_chain_audit_op(const Scene& s, const nlohmann::json& op);
RigDomainResult bone_path_report_op(const Scene& s, const nlohmann::json& op);
RigDomainResult bone_path_compare_op(const Scene& s, const nlohmann::json& op);
RigDomainResult breakdown_pose_synthesize_op(Scene& s, const nlohmann::json& op);
RigDomainResult bone_coverage_report_op(const Scene& s, const nlohmann::json& op);
RigDomainResult constraint_transfer_op(Scene& s, const nlohmann::json& op);
RigDomainResult pose_snapshot_compare_op(const Scene& s, const nlohmann::json& op);
RigDomainResult pose_transfer_op(Scene& s, const nlohmann::json& op);
RigDomainResult bone_stretch_report_op(const Scene& s, const nlohmann::json& op);
RigDomainResult rig_domain_audit_op(const Scene& s, const nlohmann::json& op);
RigDomainResult rig_domain_repair_pass_op(Scene& s, const nlohmann::json& op);

// v8 slice 5 — rigging round 2 (see rigdomain.cpp for candidate
// inspection and struck list). Read-only first, then mutating.
RigDomainResult constraint_residual_report_op(const Scene& s, const nlohmann::json& op);
RigDomainResult constraint_dependency_audit_op(const Scene& s, const nlohmann::json& op);
RigDomainResult constraint_influence_report_op(const Scene& s, const nlohmann::json& op);
RigDomainResult rest_bind_audit_op(const Scene& s, const nlohmann::json& op);
RigDomainResult ik_solve_verify_op(const Scene& s, const nlohmann::json& op);
RigDomainResult bone_axis_report_op(const Scene& s, const nlohmann::json& op);
RigDomainResult pose_symmetry_report_op(const Scene& s, const nlohmann::json& op);
RigDomainResult bone_hierarchy_report_op(const Scene& s, const nlohmann::json& op);
RigDomainResult bone_motion_census_op(const Scene& s, const nlohmann::json& op);
RigDomainResult pose_range_report_op(const Scene& s, const nlohmann::json& op);
RigDomainResult control_rig_audit_op(const Scene& s, const nlohmann::json& op);
RigDomainResult rig_round2_audit_op(const Scene& s, const nlohmann::json& op);
RigDomainResult constraint_bake_pass_op(Scene& s, const nlohmann::json& op);
RigDomainResult rest_bind_repair_op(Scene& s, const nlohmann::json& op);
RigDomainResult pose_symmetry_repair_op(Scene& s, const nlohmann::json& op);
RigDomainResult bone_stretch_repair_op(Scene& s, const nlohmann::json& op);

}  // namespace kiln
