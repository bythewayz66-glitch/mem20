#pragma once

// v7 slice 14 — video sequencer + grease pencil / 2D animation
// domains (tenth audit-domain slice).
//
// Jesse, Dec 15, 2026: slices 5-15 write native AI-only, real,
// meaningful tools in the domains found by the Blender gap audit
// (645 real gaps, 26 domains; video sequencer 32 gaps, 4 in the
// top-200: 3 strong, 1 possible; grease pencil / 2D animation 28
// gaps, 2 in the top-200: 1 strong, 1 possible, NEW domain). Not
// Blender's tools — the domains, filled with Kilnz instruments:
// declared intent, measured result, audit/repair.
//
// Kilnz already has a sequencer (seq_config/add/remove/report/
// render over scene/color/image/audio strips with channels,
// speed, fades, opacity; verify_seq_* triad; declared polygon
// masks from slice 12) — deepened here, not duplicated: piecewise
// retiming with a solved smooth speed transition (the renderer's
// scene-frame mapping honours the segments), transition audit/
// solve over the real alpha/gain ramps, declared masks attached
// to strips (compositing multiplies alpha by the polygon, binary
// inside/outside; feather stays declared, not rendered), a strip
// picture transform (scale/offset, compositing samples through
// it), a render plan (aspect fit, letterbox/crop arithmetic,
// audio sample-grid alignment, dangling references named before
// rendering), measured group shift (meta-strip territory without
// a toggle), and a composed domain audit/repair.
//
// Grease pencil is a NEW domain: declared stroke records stored
// on SeqState (frame, layer, closed, cap, width, colour, points
// [x, y, pressure, opacity] in declared units), measured and
// audited — geometry (length, spacing, curvature, self-
// intersection, cap area, fill area), census across layers and
// frames, breakdown synthesis by arc-length correspondence,
// Douglas-Peucker simplification with measured deviation, and a
// repair pass. Drawing gestures are not offered; strokes are
// declared records an agent can reason about.
//
// Candidates inspected and struck (recorded in TODO.md evidence):
// sequencer copy/paste/delete/mute/unmute/reload/swap/swap_data/
// swap_inputs/disconnect/meta_toggle/strip_jump/set_range_to_
// strips/retiming_show/enable_proxies/deinterlace (clipboard,
// selection, playhead, file and modal verbs; territory ships
// measured: group shift, retiming solve, domain audit),
// movie_strip_add/movieclip_strip_add (no movie codec in the
// engine — refused territory, not faked; scene/image/audio
// strips already ship), effect_strip_add as a generic effect
// stack (no effect state to audit; the real effects — fades,
// mask, transform — ship declared and rendered), sample as a
// mouse verb (alpha stack is reported by transition/audit ops),
// grease_pencil brush_stroke/pen/erase_lasso/paint/sculpt/vertex/
// weight mode toggles, set_selection_mode, copy/paste, delete,
// reorder, annotation_add (gestures, modes, clipboard, editor
// state), reproject (no stroke viewpoint state), outline as a
// conversion verb (fill/cap area ships measured in geometry),
// primitive_polyline (bare primitive; strokes are declared),
// reset_uvs/set_handle_type/set_corner_type (no stroke UV/handle
// state), bake_grease_pencil_animation as a transform bake
// (interpolate synthesis ships the breakdown territory measured).
// Survived as territory: retiming_transition_add +
// retiming_segment_speed_set -> seq_retiming_solve/report,
// mask_strip_add -> seq_mask_attach, rendersize ->
// seq_render_plan_report, crossfade_sounds + fades_add/clear ->
// seq_transition_report/solve, meta_make + slip/swap ->
// seq_group_shift_solve, strip_transform_clear ->
// seq_strip_transform_solve, caps_set + set_uniform_opacity +
// cyclical_set + set_stroke_type -> stroke_declare/geometry/
// repair (cap/closed/width/opacity measured, not toggled),
// interpolate + delete_breakdown -> stroke_interpolate_
// synthesize, stroke_simplify -> stroke_simplify_solve,
// stroke_trim -> stroke_repair_pass (duplicate/zero-length
// points removed measured, intersections named not silently cut).
//
// Model honesty: retiming segments are piecewise-constant speed
// per timeline frame; the solved transition is a linear speed
// ramp discretized per frame, max speed step reported. Mask
// compositing is binary point-in-polygon at pixel centres;
// feather is declared on the mask, not rendered. Transform
// sampling is nearest-neighbour through scale/offset, outside
// the source rectangle alpha is zero. Stroke geometry is
// polyline arithmetic in declared units (xy projection for
// area/intersections); cap area is the stated semicircle (round)
// vs zero extension (flat) at declared width. Interpolation
// correspondence is normalized arc length, stated. No movie
// decoding, no drawing surface, no pressure device.
//
// Read-only: seq_retiming_report, seq_transition_report,
//   seq_render_plan_report, seq_domain_audit,
//   stroke_census_report, stroke_geometry_report.
// Mutating: seq_retiming_solve, seq_transition_solve,
//   seq_mask_attach, seq_strip_transform_solve,
//   seq_group_shift_solve, seq_domain_repair_pass,
//   stroke_declare, stroke_interpolate_synthesize,
//   stroke_simplify_solve, stroke_repair_pass.

#include <nlohmann/json.hpp>
#include <string>

namespace kiln {

struct Scene;

struct SeqDomainResult {
    bool ok = true;
    std::string message;
    nlohmann::json data = nlohmann::json::object();
};

SeqDomainResult seq_retiming_report_op(const Scene& s, const nlohmann::json& op);
SeqDomainResult seq_transition_report_op(const Scene& s, const nlohmann::json& op);
SeqDomainResult seq_render_plan_report_op(const Scene& s, const nlohmann::json& op);
SeqDomainResult seq_domain_audit_op(const Scene& s, const nlohmann::json& op);
SeqDomainResult stroke_census_report_op(const Scene& s, const nlohmann::json& op);
SeqDomainResult stroke_geometry_report_op(const Scene& s, const nlohmann::json& op);
SeqDomainResult seq_retiming_solve_op(Scene& s, const nlohmann::json& op);
SeqDomainResult seq_transition_solve_op(Scene& s, const nlohmann::json& op);
SeqDomainResult seq_mask_attach_op(Scene& s, const nlohmann::json& op);
SeqDomainResult seq_strip_transform_solve_op(Scene& s, const nlohmann::json& op);
SeqDomainResult seq_group_shift_solve_op(Scene& s, const nlohmann::json& op);
SeqDomainResult seq_domain_repair_pass_op(Scene& s, const nlohmann::json& op);
SeqDomainResult stroke_declare_op(Scene& s, const nlohmann::json& op);
SeqDomainResult stroke_interpolate_synthesize_op(Scene& s, const nlohmann::json& op);
SeqDomainResult stroke_simplify_solve_op(Scene& s, const nlohmann::json& op);
SeqDomainResult stroke_repair_pass_op(Scene& s, const nlohmann::json& op);
// v8 slice 11 — sequencer / grease-pencil round 2.
SeqDomainResult seq_frame_stack_report_op(const Scene& s, const nlohmann::json& op);
SeqDomainResult seq_channel_load_report_op(const Scene& s, const nlohmann::json& op);
SeqDomainResult seq_audio_mix_report_op(const Scene& s, const nlohmann::json& op);
SeqDomainResult stroke_layer_timing_report_op(const Scene& s, const nlohmann::json& op);
SeqDomainResult stroke_pressure_profile_report_op(const Scene& s, const nlohmann::json& op);
SeqDomainResult seq_gap_fill_solve_op(Scene& s, const nlohmann::json& op);
SeqDomainResult seq_rendersize_solve_op(Scene& s, const nlohmann::json& op);
SeqDomainResult stroke_cap_solve_op(Scene& s, const nlohmann::json& op);
SeqDomainResult stroke_bake_transform_solve_op(Scene& s, const nlohmann::json& op);

}  // namespace kiln
