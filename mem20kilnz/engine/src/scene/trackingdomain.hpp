#pragma once

// v7 slice 12 — motion tracking & masking domain (eighth
// audit-domain slice).
//
// Jesse, Dec 15, 2026: slices 5-15 write native AI-only, real,
// meaningful tools in the domains found by the Blender gap audit
// (645 real gaps, 26 domains; motion tracking & masking 26 gaps,
// 11 in the top-200: 3 strong, 7 possible, 1 weak). Not Blender's
// tools — the domain, filled with Kilnz instruments: declared
// intent, measured result, audit/repair.
//
// Kilnz already tracks (track_points: NCC template matching with
// subpixel peak and lost flags), solves cameras (track_camera:
// LM PnP over the renderer's exact projection, bake to clip) and
// measures itself (track_validate: drift + pose error on synthetic
// footage). What it lacked is judgement over the stored track
// records those ops produce, and any mask state at all: record
// census, per-track quality (lost fraction, score, jitter as
// second-difference), per-frame coverage against a declared
// minimum usable-point count for a solve, outlier frames named by
// velocity deviation from the track median, 2D stabilization
// measured as common-mode translation with residual jitter,
// bundle-cloud statistics over declared reconstructed points,
// declared polygon masks with measured area/self-intersection,
// and the repairs: clean (drop low-score points and short/weak
// tracks), gap fill (linear interpolation, filled points marked),
// smoothing with jitter before/after, track averaging into a new
// stored track with deviation measured, mask declare/transform,
// composed domain audit/repair.
//
// Candidates inspected and struck (recorded in TODO.md evidence):
// tracking_object_new/remove (object CRUD on a selection; Kilnz
// track records are named data, censused instead), stabilize_2d
// add/remove (selection membership toggles; stabilization ships
// measured), mask.delete / delete_marker (selection delete;
// clean removes by declared quality thresholds instead),
// add_marker / add_marker_at_click (human placement gestures;
// seeds are declared in track_points), dopesheet_select_channel,
// mode_set, handle_type_set, cyclic_toggle, set_viewport_
// background (editor state), copy/paste tracks/splines
// (clipboard), clear_solution (deleting a solve by verb; records
// are named and audited), set_plane (viewport camera gesture;
// bundle cloud ships measured), open/reload (file dialog).
// Survived as territory: bundles_to_mesh -> bundle_cloud_report,
// mask.new + primitive_square_add -> mask_declare (declared
// polygon or square, area measured, self-intersection refused),
// clean_tracks -> track_clean, average_tracks ->
// track_average_synthesize.
//
// Model honesty: everything measures stored track-record JSON
// (the exact record track_points stores) and declared mask
// polygons in normalized frame coordinates. Jitter is the RMS
// second difference of usable points; stabilization common-mode
// is the per-frame median delta across tracks — a translation
// model, stated, not rotation/scale. Gap fill and smoothing are
// linear/moving-average with deviation measured, filled points
// marked "filled": true and score 0. Masks are polygons, not
// feathered rasters; feather is a declared number carried and
// reported, not rendered. SeqState gains a masks JSON member
// (serialized; malformed masks dropped on load) — layout change,
// clean rebuild on deploy.
//
// Read-only: track_record_list, track_quality_report,
//   track_coverage_report, track_outlier_report,
//   stabilization_report, bundle_cloud_report,
//   mask_coverage_report, tracking_domain_audit.
// Mutating: track_clean, track_gap_fill, track_smooth,
//   track_average_synthesize, mask_declare, mask_transform,
//   tracking_domain_repair_pass.

#include <nlohmann/json.hpp>
#include <string>

namespace kiln {

struct Scene;

struct TrackingDomainResult {
    bool ok = true;
    std::string message;
    nlohmann::json data = nlohmann::json::object();
};

TrackingDomainResult track_record_list_op(const Scene& s, const nlohmann::json& op);
TrackingDomainResult track_quality_report_op(const Scene& s, const nlohmann::json& op);
TrackingDomainResult track_coverage_report_op(const Scene& s, const nlohmann::json& op);
TrackingDomainResult track_outlier_report_op(const Scene& s, const nlohmann::json& op);
TrackingDomainResult stabilization_report_op(const Scene& s, const nlohmann::json& op);
TrackingDomainResult bundle_cloud_report_op(const Scene& s, const nlohmann::json& op);
TrackingDomainResult mask_coverage_report_op(const Scene& s, const nlohmann::json& op);
TrackingDomainResult tracking_domain_audit_op(const Scene& s, const nlohmann::json& op);
TrackingDomainResult track_clean_op(Scene& s, const nlohmann::json& op);
TrackingDomainResult track_gap_fill_op(Scene& s, const nlohmann::json& op);
TrackingDomainResult track_smooth_op(Scene& s, const nlohmann::json& op);
TrackingDomainResult track_average_synthesize_op(Scene& s, const nlohmann::json& op);
TrackingDomainResult mask_declare_op(Scene& s, const nlohmann::json& op);
TrackingDomainResult mask_transform_op(Scene& s, const nlohmann::json& op);
TrackingDomainResult tracking_domain_repair_pass_op(Scene& s, const nlohmann::json& op);
// v8 slice 10 — tracking/masking round 2 (extends v7 slice 12).
// Velocity/gap/drift/pair judgement over stored records, mask
// overlap (declared grid sampling) and point membership with
// signed edge distance; stabilization_solve applies the measured
// common-mode correction into a new stored record, and
// mask_simplify_solve Douglas-Peucker simplifies a declared mask
// with area deviation measured. Candidates struck again in
// TODO.md: bundles_to_mesh (bundle_cloud_report owns the cloud;
// a vertex-cloud mesh is a create verb), mask.new /
// primitive_square_add (mask_declare owns declared masks),
// stabilize_2d_add/remove (membership toggles; the solve applies
// to the whole record, stated), mask.delete (selection delete),
// add_marker (placement gesture; seeds are declared).
TrackingDomainResult track_velocity_report_op(const Scene& s, const nlohmann::json& op);
TrackingDomainResult track_gap_report_op(const Scene& s, const nlohmann::json& op);
TrackingDomainResult track_drift_report_op(const Scene& s, const nlohmann::json& op);
TrackingDomainResult track_pair_report_op(const Scene& s, const nlohmann::json& op);
TrackingDomainResult mask_overlap_report_op(const Scene& s, const nlohmann::json& op);
TrackingDomainResult mask_point_report_op(const Scene& s, const nlohmann::json& op);
TrackingDomainResult stabilization_solve_op(Scene& s, const nlohmann::json& op);
TrackingDomainResult mask_simplify_solve_op(Scene& s, const nlohmann::json& op);

}  // namespace kiln
