#pragma once

// v6 slice 1 — animation depth: motion quality measured, not vibes.
//
// What existed: clips/tracks/keys with step/linear/bezier + 28
// easings, f-curve edit, drivers, NLA, anim_bake, motion_path,
// retarget (name-mapped), rig_foot_slide (rig root-shift repair),
// verify_anim_deep (key velocity jumps, Hermite overshoot, loop
// delta per track). None of it judged the MOTION: whether spacing
// reads robotic, whether an arc exists, whether anticipation or
// follow-through is present, whether a planted foot slides in world
// space, whether a loop seam pops in velocity, or how faithfully a
// retarget preserved the source performance.
//
// This slice is that judgement layer, own-design and agent-native:
// Blender has graph-editor tools for humans; it has no op that
// scores spacing evenness, names a foot-slide interval in world
// units, measures anticipation counter-movement as a ratio, or
// gates a clip on loop-seam velocity. Every op samples the real
// clip through sample_clip_full (the same evaluation apply_frame
// uses) and composes world positions through the node hierarchy,
// so numbers describe what plays, not what keys claim. Mutating
// ops report before/after measurements; unsupported inputs refuse
// by name. No new scene state: ops read and edit clips directly,
// so save/load/undo/journal round-trip through existing clip
// serialization.
//
// Measurement model (stated, deterministic): frames are sampled at
// every integer frame in the clip range (span capped, refused by
// name past the cap). Velocity is per-frame world displacement x
// fps; acceleration/jerk are successive differences. Arc deviation
// is distance from the start-end chord. Spacing is per-frame step
// length; evenness is its coefficient of variation. Anticipation
// is max counter-displacement opposite the net move direction in
// the first quarter of the clip, as a ratio of net displacement.
// Follow-through is overshoot past the final value along the net
// direction, as a ratio. Foot contact is world y within
// contact_threshold of ground_y; slide is horizontal path length
// accumulated while in contact (generic node tracks — rig_foot_
// slide remains the rig root-shift repair). Loop seam is end-start
// position delta plus last-step vs first-step velocity delta.
// Retarget fidelity is sampled deviation between two clips over
// common node/channel tracks, normalized by source range. Energy
// is a unit-mass kinetic proxy 0.5|v|^2, stated as a proxy.
//
// Read-only: motion_quality_report, motion_arc_report,
//   motion_spacing_report, motion_velocity_report,
//   motion_acceleration_report, motion_anticipation_report,
//   motion_followthrough_report, foot_slide_report,
//   foot_contact_report, loop_quality_report, loop_seam_report,
//   retarget_fidelity_report, timing_chart_report,
//   motion_hold_report, motion_symmetry_report,
//   motion_energy_report, motion_compare, motion_audit,
//   motion_gate.
// Mutating: motion_smooth_repair, motion_arc_repair,
//   motion_spacing_repair, motion_anticipation_add,
//   motion_followthrough_add, foot_slide_repair, loop_repair,
//   motion_retarget_apply, timing_retime, motion_hold_add,
//   motion_ease_apply, motion_key_reduce, motion_bake_sampled,
//   motion_mirror_clip, motion_repair_pass.

#include "../core/math.hpp"

#include <nlohmann/json.hpp>
#include <string>

namespace kiln {

struct Scene;

struct MotionResult {
    bool ok = true;
    std::string message;
    nlohmann::json data = nlohmann::json::object();
};

MotionResult motion_quality_report_op(Scene& s, const nlohmann::json& op);
MotionResult motion_arc_report_op(Scene& s, const nlohmann::json& op);
MotionResult motion_spacing_report_op(Scene& s, const nlohmann::json& op);
MotionResult motion_velocity_report_op(Scene& s, const nlohmann::json& op);
MotionResult motion_acceleration_report_op(Scene& s, const nlohmann::json& op);
MotionResult motion_anticipation_report_op(Scene& s, const nlohmann::json& op);
MotionResult motion_followthrough_report_op(Scene& s, const nlohmann::json& op);
MotionResult foot_slide_report_op(Scene& s, const nlohmann::json& op);
MotionResult foot_contact_report_op(Scene& s, const nlohmann::json& op);
MotionResult loop_quality_report_op(Scene& s, const nlohmann::json& op);
MotionResult loop_seam_report_op(Scene& s, const nlohmann::json& op);
MotionResult retarget_fidelity_report_op(Scene& s, const nlohmann::json& op);
MotionResult timing_chart_report_op(Scene& s, const nlohmann::json& op);
MotionResult motion_hold_report_op(Scene& s, const nlohmann::json& op);
MotionResult motion_symmetry_report_op(Scene& s, const nlohmann::json& op);
MotionResult motion_energy_report_op(Scene& s, const nlohmann::json& op);
MotionResult motion_compare_op(Scene& s, const nlohmann::json& op);
MotionResult motion_audit_op(Scene& s, const nlohmann::json& op);
MotionResult motion_gate_op(Scene& s, const nlohmann::json& op);
MotionResult motion_smooth_repair_op(Scene& s, const nlohmann::json& op);
MotionResult motion_arc_repair_op(Scene& s, const nlohmann::json& op);
MotionResult motion_spacing_repair_op(Scene& s, const nlohmann::json& op);
MotionResult motion_anticipation_add_op(Scene& s, const nlohmann::json& op);
MotionResult motion_followthrough_add_op(Scene& s, const nlohmann::json& op);
MotionResult foot_slide_repair_op(Scene& s, const nlohmann::json& op);
MotionResult loop_repair_op(Scene& s, const nlohmann::json& op);
MotionResult motion_retarget_apply_op(Scene& s, const nlohmann::json& op);
MotionResult timing_retime_op(Scene& s, const nlohmann::json& op);
MotionResult motion_hold_add_op(Scene& s, const nlohmann::json& op);
MotionResult motion_ease_apply_op(Scene& s, const nlohmann::json& op);
MotionResult motion_key_reduce_op(Scene& s, const nlohmann::json& op);
MotionResult motion_bake_sampled_op(Scene& s, const nlohmann::json& op);
MotionResult motion_mirror_clip_op(Scene& s, const nlohmann::json& op);
MotionResult motion_repair_pass_op(Scene& s, const nlohmann::json& op);

}  // namespace kiln
