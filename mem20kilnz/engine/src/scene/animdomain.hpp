#pragma once

// v7 slice 11 — animation depth domain (seventh audit-domain slice).
//
// Jesse, Dec 15, 2026: slices 5-15 write native AI-only, real,
// meaningful tools in the domains found by the Blender gap audit
// (645 real gaps, 26 domains; animation depth 73 gaps, 12 in the
// top-200: 4 strong, 4 possible, the rest weak/reject). Not
// Blender's tools — the domain, filled with Kilnz instruments:
// declared intent, measured result, audit/repair.
//
// Kilnz already has clips/tracks/keys with step/linear/bezier+ease,
// drivers, NLA strips, anim_bake, and the v6 motion-quality family
// (spacing/arcs/velocity/loop seam/retarget fidelity, timing_retime,
// motion_key_reduce, motion_bake_sampled, loop_repair). What it
// lacked is integrity judgement over the stored animation data
// itself: clip census (duplicate tracks shadowing each other,
// duplicate/unsorted keys, empty tracks, tracks naming missing
// nodes, non-finite values), per-track key audit, timing census
// (density, gaps, holds, duration at declared fps), extrapolation
// behaviour measured outside the key range (evaluation clamps —
// stated and proven), driver-graph audit (cycles, missing nodes,
// clamp saturation over the timeline), NLA stack audit (overlaps,
// fades longer than the strip, out-of-range weight/repeat, missing
// clips), channel coverage against the scene, and the repairs:
// structural key clean (sort/dedupe/empty/duplicate-track merge —
// NOT deviation key reduction, which motion_key_reduce owns), track
// transfer and clip merge with conflicts named, declared-envelope
// keying (the sound-to-samples territory: a declared amplitude
// envelope becomes measured keys; no audio file is claimed), NLA
// strip repair, driver repair, and a composed domain audit/repair.
//
// Candidates inspected and struck (recorded in TODO.md evidence):
// action/graph/nla copy/paste/delete/new/stash and channel
// click/select/toggle/delete family (selection/clipboard/panel
// CRUD; clip_create/delete/key already author by declared name),
// handle_type (handle-gesture state; bezier tangents are stored
// slopes, audited as data), euler_filter (a fix-up for Euler
// representation Kilnz stores directly in degrees — inventing the
// defect to fix it is padding), keying-set add/remove/button
// (panel membership CRUD), action_pushdown/tweakmode enter/exit/
// meta_add/transition_add/mute_toggle/swap (NLA editor gestures;
// strip placement already exists via nla_add — what was missing is
// auditing and repairing the stack, which ships), channels_bake/
// bake_keys/keys_to_samples/samples_to_keys (anim_bake and
// motion_bake_sampled already bake sampled keys), breakdown
// (breakdown_pose_synthesize shipped slice 5), easing_type/
// interpolation_type/extrapolation_type as type setters (interp and
// ease are declared per key at authoring; extrapolation behaviour
// ships as measured clip_extrapolation_report instead),
// update_animated_transform_constraints (a legacy-file migration
// for a format Kilnz never had), fmodifier add/copy/paste/delete
// (modifier-stack CRUD; Kilnz has no f-curve modifier state —
// drivers are the measured expression layer and ship audited),
// clear_useless_actions (deleting by a usefulness judgement the
// agent did not declare; census names empty/unreferenced clips and
// the agent decides).
//
// Model honesty: audits are static analysis over stored clips/
// drivers/strips plus real sampling through sample_clip_full /
// nla_strip_influence where behaviour is claimed (extrapolation,
// clamp saturation, influence). Evaluation clamps outside the key
// range; that is measured, not assumed. Envelope keying takes a
// declared numeric envelope — it does not decode audio. No scene
// layout change.
//
// Read-only: clip_census_report, track_key_audit,
//   clip_timing_report, clip_extrapolation_report,
//   driver_graph_audit, nla_stack_audit, clip_coverage_report,
//   anim_domain_audit.
// Mutating: clip_key_clean, clip_track_transfer, clip_merge,
//   clip_envelope_key, nla_strip_repair, driver_repair,
//   anim_domain_repair_pass.
//
// v8 slice 8 — animation round 2 (re-audit remainder: graph.
// sound_to_samples, graph.fmodifier_copy, nla.actionclip_add,
// anim.channels_bake, anim.channels_ungroup, anim.replace_action,
// against the v7 slice 11 surface; struck list in TODO.md). The
// territories deepen as measured instruments, not editor verbs:
// clip_bake_deviation_report / clip_adaptive_bake_solve judge and
// solve bake fidelity (channels_bake), clip_reference_audit /
// clip_reference_replace_solve judge and swap clip users
// (replace_action), track_overshoot_report names bezier/ease
// overshoot segments, nla_blend_sample_report samples strip
// influences and blended values per frame (actionclip_add
// territory: nla_add already places strips), driver_sensitivity_
// report measures expression gain/clamp saturation/dead drivers
// (fmodifier_copy territory: no modifier state exists; drivers are
// the expression layer), clip_time_reverse_solve mirrors a clip
// with tangents/eases handled and deviation measured. Struck:
// sound_to_samples (clip_envelope_key + audio family own it),
// channels_ungroup (no channel-group state), fmodifier_copy and
// actionclip_add as verbs. Sampling is integer-frame through the
// real evaluators; weights tracks are named, not value-sampled.

#include <nlohmann/json.hpp>
#include <string>

namespace kiln {

struct Scene;

struct AnimDomainResult {
    bool ok = true;
    std::string message;
    nlohmann::json data = nlohmann::json::object();
};

AnimDomainResult clip_census_report_op(const Scene& s, const nlohmann::json& op);
AnimDomainResult track_key_audit_op(const Scene& s, const nlohmann::json& op);
AnimDomainResult clip_timing_report_op(const Scene& s, const nlohmann::json& op);
AnimDomainResult clip_extrapolation_report_op(const Scene& s, const nlohmann::json& op);
AnimDomainResult driver_graph_audit_op(const Scene& s, const nlohmann::json& op);
AnimDomainResult nla_stack_audit_op(const Scene& s, const nlohmann::json& op);
AnimDomainResult clip_coverage_report_op(const Scene& s, const nlohmann::json& op);
AnimDomainResult anim_domain_audit_op(const Scene& s, const nlohmann::json& op);
AnimDomainResult clip_key_clean_op(Scene& s, const nlohmann::json& op);
AnimDomainResult clip_track_transfer_op(Scene& s, const nlohmann::json& op);
AnimDomainResult clip_merge_op(Scene& s, const nlohmann::json& op);
AnimDomainResult clip_envelope_key_op(Scene& s, const nlohmann::json& op);
AnimDomainResult nla_strip_repair_op(Scene& s, const nlohmann::json& op);
AnimDomainResult driver_repair_op(Scene& s, const nlohmann::json& op);
AnimDomainResult anim_domain_repair_pass_op(Scene& s, const nlohmann::json& op);

AnimDomainResult clip_bake_deviation_report_op(const Scene& s, const nlohmann::json& op);
AnimDomainResult clip_adaptive_bake_solve_op(Scene& s, const nlohmann::json& op);
AnimDomainResult clip_reference_audit_op(const Scene& s, const nlohmann::json& op);
AnimDomainResult clip_reference_replace_solve_op(Scene& s, const nlohmann::json& op);
AnimDomainResult track_overshoot_report_op(const Scene& s, const nlohmann::json& op);
AnimDomainResult nla_blend_sample_report_op(const Scene& s, const nlohmann::json& op);
AnimDomainResult driver_sensitivity_report_op(const Scene& s, const nlohmann::json& op);
AnimDomainResult clip_time_reverse_solve_op(Scene& s, const nlohmann::json& op);

}  // namespace kiln
