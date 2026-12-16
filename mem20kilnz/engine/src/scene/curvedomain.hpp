#pragma once

// v7 slice 8 — curves/text/metaballs domain (fourth audit-domain slice).
//
// Jesse, Dec 15, 2026: slices 5-15 write native AI-only, real,
// meaningful tools in the domains found by the Blender gap audit
// (645 real gaps, 26 domains; curves/text/metaballs/volumes/clouds
// held 18 of the top-200). Not Blender's tools — the domain, filled
// with Kilnz instruments: declared intent, measured result,
// audit/repair.
//
// Candidates inspected and struck (recorded in TODO.md evidence):
// curves.convert_to/from_particle_system (hair territory, slice 14
// groom family already owns strands; a conversion verb would be
// rebranding), curves.set_selection_domain / sculptmode_toggle /
// de_select_last (selection/modal UI state, no geometry),
// curves.add_bezier / pen / curve.pen / curve.draw (human drawing
// gestures; `nurbs_curve`/`nurbs_circle` already declare curves),
// curve.delete / curves.delete / mball.delete_metaelems /
// font.delete / textbox_add/remove / case_set/toggle / font.open
// (CRUD on a selection or cursor Kilnz does not have),
// curve.cyclic_toggle (a toggle verb; closedness is measured and
// reported instead), handle_type_set (Bézier handle UI; Kilnz
// curves are NURBS, continuity is measured at knots instead),
// attribute_set (mesh attribute layer, slice 7, owns that idea).
//
// What survived is the measurable territory underneath: radius_set
// becomes tube-radius safety against measured curvature;
// make_segment becomes a gap/tangent-measured endpoint join that
// refuses a bad join; tilt_clear/spline_type_set become continuity
// measurement at knots; lattice.make_regular becomes
// parameterization uniformity measurement + arc-length resampling.
// Around those: curvature/cusp, self-intersection, fairing with
// measured deviation, text layout/fit probes that build nothing,
// metaball topology/blend/threshold-solving against a declared
// volume, cloud integrated mass, and composed domain audit/repair.
//
// Model honesty: curve quantities are measured on dense samples of
// the exact NURBS evaluation (sample count reported); curvature is
// the circumcircle curvature of consecutive sample triples.
// Resample/join produce degree-1 curves through measured points —
// deviation from the source is measured, never claimed zero.
// Metaball volume/components are grid measurements (resolution
// reported); threshold solving bisects that measured volume.
// Text probes build the real extruded mesh in memory and discard
// it; nothing is added to the scene. No scene layout change.
//
// Read-only: curve_curvature_report, curve_continuity_report,
//   curve_self_intersection_report, curve_parameterization_report,
//   curve_tube_audit, text_layout_report, text_fit_report,
//   metaball_topology_report, metaball_blend_report,
//   cloud_mass_report, curve_domain_audit.
// Mutating: curve_resample, curve_fair, curve_endpoint_join,
//   metaball_threshold_solve, curve_domain_repair_pass.

#include <nlohmann/json.hpp>
#include <string>

namespace kiln {

struct Scene;

struct CurveDomainResult {
    bool ok = true;
    std::string message;
    nlohmann::json data = nlohmann::json::object();
};

CurveDomainResult curve_curvature_report_op(const Scene& s, const nlohmann::json& op);
CurveDomainResult curve_continuity_report_op(const Scene& s, const nlohmann::json& op);
CurveDomainResult curve_self_intersection_report_op(const Scene& s, const nlohmann::json& op);
CurveDomainResult curve_parameterization_report_op(const Scene& s, const nlohmann::json& op);
CurveDomainResult curve_tube_audit_op(const Scene& s, const nlohmann::json& op);
CurveDomainResult text_layout_report_op(const Scene& s, const nlohmann::json& op);
CurveDomainResult text_fit_report_op(const Scene& s, const nlohmann::json& op);
CurveDomainResult metaball_topology_report_op(const Scene& s, const nlohmann::json& op);
CurveDomainResult metaball_blend_report_op(const Scene& s, const nlohmann::json& op);
CurveDomainResult cloud_mass_report_op(const Scene& s, const nlohmann::json& op);
CurveDomainResult curve_domain_audit_op(const Scene& s, const nlohmann::json& op);
CurveDomainResult curve_resample_op(Scene& s, const nlohmann::json& op);
CurveDomainResult curve_fair_op(Scene& s, const nlohmann::json& op);
CurveDomainResult curve_endpoint_join_op(Scene& s, const nlohmann::json& op);
CurveDomainResult metaball_threshold_solve_op(Scene& s, const nlohmann::json& op);
CurveDomainResult curve_domain_repair_pass_op(Scene& s, const nlohmann::json& op);

// v8 slice 7 round 2 (see curvedomain.cpp banner for struck list).
CurveDomainResult curve_torsion_report_op(const Scene& s, const nlohmann::json& op);
CurveDomainResult curve_proximity_report_op(const Scene& s, const nlohmann::json& op);
CurveDomainResult curve_frame_report_op(const Scene& s, const nlohmann::json& op);
CurveDomainResult text_wrap_report_op(const Scene& s, const nlohmann::json& op);
CurveDomainResult metaball_surface_report_op(const Scene& s, const nlohmann::json& op);
CurveDomainResult metaball_carve_report_op(const Scene& s, const nlohmann::json& op);
CurveDomainResult cloud_transmittance_report_op(const Scene& s, const nlohmann::json& op);
CurveDomainResult curve_round2_audit_op(const Scene& s, const nlohmann::json& op);
CurveDomainResult text_depth_solve_op(const Scene& s, const nlohmann::json& op);
CurveDomainResult curve_split_solve_op(Scene& s, const nlohmann::json& op);
CurveDomainResult curve_simplify_solve_op(Scene& s, const nlohmann::json& op);
CurveDomainResult curve_close_solve_op(Scene& s, const nlohmann::json& op);
CurveDomainResult metaball_centroid_solve_op(Scene& s, const nlohmann::json& op);
CurveDomainResult curve_round2_repair_pass_op(Scene& s, const nlohmann::json& op);

}  // namespace kiln
