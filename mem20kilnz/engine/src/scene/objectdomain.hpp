#pragma once

// v7 slice 9 — objects & transforms domain (fifth audit-domain slice).
//
// Jesse, Dec 15, 2026: slices 5-15 write native AI-only, real,
// meaningful tools in the domains found by the Blender gap audit
// (645 real gaps, 26 domains; objects & transforms is the largest
// gap domain at 105, 18 in the top-200). Not Blender's tools — the
// domain, filled with Kilnz instruments: declared intent, measured
// result, audit/repair.
//
// Candidates inspected and struck (recorded in TODO.md evidence):
// collection.exporter/importer_add/remove, outliner holdout/
// indirect/exclude/show/isolate (Kilnz has no collections or view
// layers; inventing a collection CRUD surface to host toggles would
// be padding), object.shaderfx_* (Grease Pencil effect stack, not
// this scene model), object.curves_empty_hair_add/curves_random_add/
// pointcloud_random_add/lightprobe_add/speaker_add/empty_add/
// armature_add/effector_add (add-a-thing verbs; `create` and the
// domain creators already declare objects), object.forcefield_toggle
// (a toggle; physics bodies are declared in slice 6),
// object.subdivision_set (modifier stack owns levels),
// object.ocean_bake (water domain owns ocean state),
// object.assign_property_defaults (NLA rest-state bookkeeping, rig
// domain territory), object.paths_* (motion paths are animation
// depth), object.collection_instance_add/data_instance_add as verbs
// (duplicate already shares the mesh — instancing exists; what was
// missing is measuring the sharing and unsharing safely),
// transform.trackball/bend/tosphere/from_gizmo/transform (human
// modal gestures), object.mode_set/editmode_toggle/posemode_toggle
// (interaction state), object.delete/constraints_clear/modifiers_clear
// (selection CRUD).
//
// What survived is the measurable territory underneath, including
// real defects found in the existing surface while inspecting:
// `parent` accepts cycles (world_matrix then recurses forever),
// `apply`/`origin` mutate a shared mesh under every instance, and
// reparenting jumps the object because local TRS is kept. So:
// transform health (zero/negative/non-uniform scale, world shear,
// mirroring), hierarchy census with cycle/dangling/duplicate
// detection, world bounds from real vertices, AABB overlap/gap,
// origin offset, instance-sharing census with exact-duplicate
// geometry hashing, transform distance, placement audit against
// declared ground/bounds/gap, subtree mass/centroid/area,
// naming audit; and the repairs: reparent preserving world matrix
// (shear refused by measured residual), mirror-scale normalization
// baked into geometry with world invariance proof, ground snap,
// bounds alignment, even distribution, mesh unsharing, and a
// composed domain audit/repair pass.
//
// Model honesty: bounds/overlap/gap are world AABBs of real mesh
// vertices, labelled AABB — not mesh-mesh intersection. World
// matrices are composed iteratively with cycle detection, never via
// the recursive Scene::world_matrix. Mass uses signed volume times
// declared density; open meshes are flagged, their volume is not
// trusted silently. No scene layout change.
//
// Read-only: transform_health_report, hierarchy_report,
//   world_bounds_report, object_overlap_report,
//   origin_offset_report, instance_sharing_report,
//   transform_distance_report, placement_audit,
//   subtree_mass_report, naming_audit, object_domain_audit.
// Mutating: reparent_preserve_world, transform_mirror_normalize,
//   object_ground_snap, object_align_bounds, object_distribute,
//   mesh_unshare, object_domain_repair_pass.

#include <nlohmann/json.hpp>
#include <string>

namespace kiln {

struct Scene;

struct ObjectDomainResult {
    bool ok = true;
    std::string message;
    nlohmann::json data = nlohmann::json::object();
};

ObjectDomainResult transform_health_report_op(const Scene& s, const nlohmann::json& op);
ObjectDomainResult hierarchy_report_op(const Scene& s, const nlohmann::json& op);
ObjectDomainResult world_bounds_report_op(const Scene& s, const nlohmann::json& op);
ObjectDomainResult object_overlap_report_op(const Scene& s, const nlohmann::json& op);
ObjectDomainResult origin_offset_report_op(const Scene& s, const nlohmann::json& op);
ObjectDomainResult instance_sharing_report_op(const Scene& s, const nlohmann::json& op);
ObjectDomainResult transform_distance_report_op(const Scene& s, const nlohmann::json& op);
ObjectDomainResult placement_audit_op(const Scene& s, const nlohmann::json& op);
ObjectDomainResult subtree_mass_report_op(const Scene& s, const nlohmann::json& op);
ObjectDomainResult naming_audit_op(const Scene& s, const nlohmann::json& op);
ObjectDomainResult object_domain_audit_op(const Scene& s, const nlohmann::json& op);
ObjectDomainResult reparent_preserve_world_op(Scene& s, const nlohmann::json& op);
ObjectDomainResult transform_mirror_normalize_op(Scene& s, const nlohmann::json& op);
ObjectDomainResult object_ground_snap_op(Scene& s, const nlohmann::json& op);
ObjectDomainResult object_align_bounds_op(Scene& s, const nlohmann::json& op);
ObjectDomainResult object_distribute_op(Scene& s, const nlohmann::json& op);
ObjectDomainResult mesh_unshare_op(Scene& s, const nlohmann::json& op);
ObjectDomainResult object_domain_repair_pass_op(Scene& s, const nlohmann::json& op);

// v8 slice 6 round 2
ObjectDomainResult object_type_census_report_op(const Scene& s, const nlohmann::json& op);
ObjectDomainResult transform_inheritance_report_op(const Scene& s, const nlohmann::json& op);
ObjectDomainResult object_dependency_report_op(const Scene& s, const nlohmann::json& op);
ObjectDomainResult pivot_orientation_report_op(const Scene& s, const nlohmann::json& op);
ObjectDomainResult object_proximity_report_op(const Scene& s, const nlohmann::json& op);
ObjectDomainResult object_alignment_audit_op(const Scene& s, const nlohmann::json& op);
ObjectDomainResult export_manifest_report_op(const Scene& s, const nlohmann::json& op);
ObjectDomainResult light_probe_coverage_report_op(const Scene& s, const nlohmann::json& op);
ObjectDomainResult object_round2_audit_op(const Scene& s, const nlohmann::json& op);
ObjectDomainResult instance_realize_solve_op(Scene& s, const nlohmann::json& op);
ObjectDomainResult object_scale_bake_solve_op(Scene& s, const nlohmann::json& op);
ObjectDomainResult transform_reset_solve_op(Scene& s, const nlohmann::json& op);
ObjectDomainResult object_grid_snap_solve_op(Scene& s, const nlohmann::json& op);
ObjectDomainResult object_copy_transform_solve_op(Scene& s, const nlohmann::json& op);
ObjectDomainResult object_round2_repair_pass_op(Scene& s, const nlohmann::json& op);

}  // namespace kiln
