#pragma once

// v7 slice 7 — mesh editing domain (third audit-domain slice).
//
// Jesse, Dec 15, 2026: slices 5-15 write native AI-only, real,
// meaningful tools in the domains found by the Blender gap audit
// (645 real gaps, 26 domains; mesh editing held 20 of the
// top-200). Not Blender's tools — the domain, filled with Kilnz
// instruments: declared intent, measured result, audit/repair.
//
// Candidates inspected and struck (recorded in TODO.md evidence):
// primitive_plane/cube/cone/cylinder/torus/monkey_add (Kilnz
// `create` already makes plane/cube/sphere/cylinder/cone/torus;
// a monkey head is a mascot, not an instrument),
// quads_convert_to_tris (`triangulate` exists),
// remove_doubles (`weld`/`weld_distance` exist),
// customdata_mask_clear / colors_reverse / uvs_reverse (no such
// layer exists to clear or flip; inventing one to flip it would
// be padding), knife_project and rip (human-modal cut/tear
// gestures), circularize (`to_sphere`/`sphere` territory),
// delete/delete_edgeloop/loopcut/mark_sharp (selection-modal
// verbs; `delete_faces`/`loop_cut` exist), screw (viewport
// gesture; `spin` exists), unsubdivide (no inverse record is
// kept, so a real one cannot be honest), convex_hull as a verb
// (the measurable territory survives as dihedral/convexity
// measurement, not a hull generator).
//
// What survived is the measurable territory underneath the
// strong candidates: attribute_convert/add/remove/set become a
// real named-attribute layer an agent can declare from measured
// sources (curvature, valence, height, face area...), convert
// between vertex/face/corner domains with measured loss, audit
// for staleness/non-finite values and repair; splitnormals
// add/clear become normal-deviation measurement plus a
// sharp-edge split that duplicates vertices only where the
// measured dihedral demands it; tris_convert_to_quads becomes
// quad-pairing measurement and a quality-gated reconstruction
// that refuses bad quads instead of forcing them. Around those:
// topology census (Euler characteristic, components, boundary
// loops, genus where honestly computable), valence, face
// quality, edge lengths, islands, symmetry deviation, dihedral
// distribution, and the composed domain audit/repair.
//
// Model honesty: genus is reported only for a closed,
// orientable, manifold component ((2-chi)/2); otherwise null
// with the reason named. Symmetry matching is nearest-mirror
// within a declared tolerance over a spatial hash — measured
// deviation, not a symmetry proof. Attribute conversion loss
// is the measured max deviation between source values and the
// values the converted layer implies back on the source domain.
// Sharp-edge split duplicates positions (skin/shape/attribute
// rows copy with them); corner attributes are dropped and
// named, because fan order changes.
//
// Mesh layout changed (Mesh::attributes), serialized in scene
// JSON so save/load, undo and the journal round-trip it; deploy
// needs a clean rebuild.
//
// Read-only: mesh_attribute_list, mesh_attribute_report,
//   mesh_topology_census, mesh_valence_report,
//   mesh_face_quality_report, mesh_edge_length_report,
//   mesh_island_report, mesh_symmetry_report,
//   mesh_dihedral_report, mesh_normal_deviation_report,
//   mesh_quad_pairing_report, mesh_domain_audit.
// Mutating: mesh_attribute_declare,
//   mesh_attribute_convert_domain, mesh_attribute_repair,
//   mesh_quad_reconstruct, mesh_sharp_edge_split,
//   mesh_domain_repair_pass.

#include <nlohmann/json.hpp>
#include <string>

namespace kiln {

struct Scene;

struct MeshDomainResult {
    bool ok = true;
    std::string message;
    nlohmann::json data = nlohmann::json::object();
};

MeshDomainResult mesh_attribute_list_op(const Scene& s, const nlohmann::json& op);
MeshDomainResult mesh_attribute_report_op(const Scene& s, const nlohmann::json& op);
MeshDomainResult mesh_topology_census_op(const Scene& s, const nlohmann::json& op);
MeshDomainResult mesh_valence_report_op(const Scene& s, const nlohmann::json& op);
MeshDomainResult mesh_face_quality_report_op(const Scene& s, const nlohmann::json& op);
MeshDomainResult mesh_edge_length_report_op(const Scene& s, const nlohmann::json& op);
MeshDomainResult mesh_island_report_op(const Scene& s, const nlohmann::json& op);
MeshDomainResult mesh_symmetry_report_op(const Scene& s, const nlohmann::json& op);
MeshDomainResult mesh_dihedral_report_op(const Scene& s, const nlohmann::json& op);
MeshDomainResult mesh_normal_deviation_report_op(const Scene& s, const nlohmann::json& op);
MeshDomainResult mesh_quad_pairing_report_op(const Scene& s, const nlohmann::json& op);
MeshDomainResult mesh_domain_audit_op(const Scene& s, const nlohmann::json& op);
MeshDomainResult mesh_attribute_declare_op(Scene& s, const nlohmann::json& op);
MeshDomainResult mesh_attribute_convert_domain_op(Scene& s, const nlohmann::json& op);
MeshDomainResult mesh_attribute_repair_op(Scene& s, const nlohmann::json& op);
MeshDomainResult mesh_quad_reconstruct_op(Scene& s, const nlohmann::json& op);
MeshDomainResult mesh_sharp_edge_split_op(Scene& s, const nlohmann::json& op);
MeshDomainResult mesh_domain_repair_pass_op(Scene& s, const nlohmann::json& op);
// v8 slice 9 — mesh round 2 (extends v7 slice 7).
MeshDomainResult mesh_corner_colour_audit_op(const Scene& s, const nlohmann::json& op);
MeshDomainResult mesh_split_normal_audit_op(const Scene& s, const nlohmann::json& op);
MeshDomainResult mesh_knife_projection_audit_op(const Scene& s, const nlohmann::json& op);
MeshDomainResult mesh_rip_seam_audit_op(const Scene& s, const nlohmann::json& op);
MeshDomainResult mesh_duplicate_vertex_audit_op(const Scene& s, const nlohmann::json& op);
MeshDomainResult mesh_circularize_deviation_report_op(const Scene& s, const nlohmann::json& op);
MeshDomainResult mesh_round2_audit_op(const Scene& s, const nlohmann::json& op);
MeshDomainResult mesh_split_normal_repair_solve_op(Scene& s, const nlohmann::json& op);

}  // namespace kiln
