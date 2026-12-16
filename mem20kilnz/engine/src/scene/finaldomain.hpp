#pragma once

// v7 slice 15 — FINAL audit-domain slice: the audit's remaining
// NEW domains (text & scripting 26 gaps, extensions & add-ons 25,
// sculpting 12, texture & vertex painting 8, spreadsheet 4).
//
// Jesse, Dec 15, 2026: slices 5-15 write native AI-only, real,
// meaningful tools in the domains found by the Blender gap audit
// (645 real gaps, 26 domains; 83 strong + 105 possible = 188
// genuine candidates; 200 was a ceiling, not a quota). Not
// Blender's tools — the domains, filled with Kilnz instruments:
// declared intent, measured result, audit/repair. Slices 5-14
// landed +161; this slice closes the run and the honest total
// stands in TODO.md.
//
// Candidates inspected and struck (recorded in TODO.md evidence):
// sculpt.brush_stroke / trim_*_gesture / sculptmode_toggle
// (human-modal gestures; the `sculpt` brush op already exists),
// sculpt.set_persistent_base as a verb (no persistent-base state
// is kept; the measurable territory is masked filtering and
// pivot solving), paint.add_simple_uvs (`uv_box` exists),
// paintcurve.new/draw and palette.new (editor data-block CRUD;
// the territory ships as a declared stroke solved onto a paint
// layer), brush.stencil_reset_transform (no stencil state;
// declared stencil projection ships instead), paint.grab_clone /
// mask_*_gesture (cursor gestures), text.new/open/save/delete/
// insert/copy/paste/indent/autocomplete and script reload/run
// (text-editor CRUD and arbitrary code execution — Kilnz scripts
// are DSL, audited and normalized, never executed from a text
// block), extensions package install/uninstall/upgrade/mark/show/
// theme/repo verbs (storefront and preference-panel CRUD; the
// territory is a declared capability manifest audited against
// the real op surface — no storefront, no downloads),
// spreadsheet reorder/resize/filter-rule CRUD (panel state; the
// territory is a measured attribute-table query).
//
// What survived: sculpting — cavity mask declared from measured
// signed mean curvature, mask extraction to a real new mesh,
// mask filtering, masked global mesh filtering with volume
// change measured, pivot solving with displacement measured, and
// a BVH acceleration audit verified ray-by-ray against brute
// force. Painting — a declared vertex paint layer (3-component
// attribute; Kilnz has no vertex colors, so the layer is the
// honest storage), coverage audit, declared stencil projection
// and declared stroke solving onto the layer. Text & scripting —
// DSL script audit (unknown verbs named by line, whitespace
// census) and normalization with idempotence proved, not
// claimed. Extensions — capability manifest audit/repair against
// the live op surface. Spreadsheet — attribute-table query with
// declared filter/sort/limit. Plus the composed final audit.
//
// Model honesty: mask/paint layers ride MeshAttribute (slice 7)
// and go stale under topology edits like every layer; audits
// measure that. Signed mean curvature is the cotan-Laplacian
// estimate; boundary vertices use the same formula and are
// counted. The manifest read/write classification is a stated
// suffix heuristic, not a permission proof. Script audit checks
// the first token of each line against the advertised op names;
// it does not parse arguments. No Scene/Mesh layout change —
// deploy is incremental.
//
// Read-only: sculpt_accel_audit, paint_coverage_report,
//   script_audit, script_normalize_solve,
//   capability_manifest_audit, capability_manifest_repair,
//   attribute_table_query, final_domain_audit.
// Mutating: sculpt_mask_cavity_declare, sculpt_mask_extract,
//   sculpt_mask_filter_solve, sculpt_filter_solve,
//   sculpt_pivot_solve, paint_layer_declare,
//   paint_stencil_solve, paint_stroke_solve.

#include <nlohmann/json.hpp>
#include <string>

namespace kiln {

struct Scene;

struct FinalDomainResult {
    bool ok = true;
    std::string message;
    nlohmann::json data = nlohmann::json::object();
};

FinalDomainResult sculpt_accel_audit_op(const Scene& s, const nlohmann::json& op);
FinalDomainResult paint_coverage_report_op(const Scene& s, const nlohmann::json& op);
FinalDomainResult script_audit_op(const Scene& s, const nlohmann::json& op);
FinalDomainResult script_normalize_solve_op(const Scene& s, const nlohmann::json& op);
FinalDomainResult capability_manifest_audit_op(const Scene& s, const nlohmann::json& op);
FinalDomainResult capability_manifest_repair_op(const Scene& s, const nlohmann::json& op);
FinalDomainResult attribute_table_query_op(const Scene& s, const nlohmann::json& op);
FinalDomainResult final_domain_audit_op(const Scene& s, const nlohmann::json& op);
FinalDomainResult sculpt_mask_cavity_declare_op(Scene& s, const nlohmann::json& op);
FinalDomainResult sculpt_mask_extract_op(Scene& s, const nlohmann::json& op);
FinalDomainResult sculpt_mask_filter_solve_op(Scene& s, const nlohmann::json& op);
FinalDomainResult sculpt_filter_solve_op(Scene& s, const nlohmann::json& op);
FinalDomainResult sculpt_pivot_solve_op(Scene& s, const nlohmann::json& op);
FinalDomainResult paint_layer_declare_op(Scene& s, const nlohmann::json& op);
FinalDomainResult paint_stencil_solve_op(Scene& s, const nlohmann::json& op);
FinalDomainResult paint_stroke_solve_op(Scene& s, const nlohmann::json& op);

// v8 slice 12 — remainder domains (UV/sculpt/paint/spreadsheet/
// script/extensions/asset/audio/scene census), declared-input
// audits + measured solves; no new scene state.
FinalDomainResult uv_projection_deviation_report_op(const Scene& s, const nlohmann::json& op);
FinalDomainResult sculpt_base_drift_report_op(const Scene& s, const nlohmann::json& op);
FinalDomainResult sculpt_symmetry_report_op(const Scene& s, const nlohmann::json& op);
FinalDomainResult paint_palette_report_op(const Scene& s, const nlohmann::json& op);
FinalDomainResult attribute_column_stats_report_op(const Scene& s, const nlohmann::json& op);
FinalDomainResult attribute_outlier_report_op(const Scene& s, const nlohmann::json& op);
FinalDomainResult script_dependency_report_op(const Scene& s, const nlohmann::json& op);
FinalDomainResult capability_manifest_diff_report_op(const Scene& s, const nlohmann::json& op);
FinalDomainResult asset_tag_audit_op(const Scene& s, const nlohmann::json& op);
FinalDomainResult audio_frame_cache_report_op(const Scene& s, const nlohmann::json& op);
FinalDomainResult remainder_domain_audit_op(const Scene& s, const nlohmann::json& op);
FinalDomainResult uv_region_fit_solve_op(Scene& s, const nlohmann::json& op);
FinalDomainResult sculpt_symmetry_solve_op(Scene& s, const nlohmann::json& op);
FinalDomainResult paint_quantize_solve_op(Scene& s, const nlohmann::json& op);
FinalDomainResult paint_layer_blend_solve_op(Scene& s, const nlohmann::json& op);
FinalDomainResult attribute_clamp_solve_op(Scene& s, const nlohmann::json& op);

}  // namespace kiln
