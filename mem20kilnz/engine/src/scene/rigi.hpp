#pragma once

// Family I — Rigging and animation intelligence (P13 slice 9, v3.0).
//
// The animation domain, taken seriously: rigs built from measured
// proportions, motion analysed and repaired from what the clip actually
// does, gaits and plans synthesised as real keyframes. Every op measures
// the live scene or clip and reports the measurement; the repairing and
// generating ops change the scene and push undo like any other mutating
// op. The read-only ops (map_infer, validate, solve_report, plus
// foot_slide and pole_vector without "apply") change nothing.
//
// What this is NOT, stated the same way Families A–H state their limits:
//
// - There is no learned motion model, no pose estimator, and no GPU in
//   the engine. `rig_procedural_gait` synthesises walk/run/idle cycles
//   from named sine/cosine phase curves over the biped's real bone
//   names; `rig_motion_plan` plans by solving the live two-bone IK
//   toward a stated goal and keying the result. Neither claims a
//   motion-capture database or a neural prior.
// - `rig_map_infer` matches bones by normalised name tokens, hierarchy
//   depth, and bone-length ratio, greedily, with a confidence per pair.
//   A pair it cannot score above the threshold is left unmatched and
//   named, never forced onto a similar-looking bone. The role labels
//   (spine, head, arm_L, leg_R, tail, ...) come from the same name
//   tokens, not from a semantic model.
// - `rig_retarget` and `rig_motion_blend` preserve foot contacts by
//   vertical root correction at frames where the source clip has a foot
//   planted (foot height within the contact threshold of its rest
//   height). That is a measured correction, not a full IK retargeter:
//   joint angles are remapped 1:1 by name, and only the Hips location
//   track is corrected. The result reports how many frames were
//   corrected and the largest correction, so the approximation is
//   visible.
// - `rig_foot_slide` detects sliding from measured foot world
//   positions between consecutive frames while a foot is in contact.
//   With "apply" it shifts the Hips location keys to cancel the slide;
//   without it, it only reports. A foot that never contacts the ground
//   in the clip cannot slide and is reported as such, not corrected.
// - `rig_ground_align` plants vertically onto a ground mesh (closest
//   point on its triangles) or a plane, then tilts the Hips by the
//   measured slope between the two feet and re-measures. The residual
//   after the tilt is reported; a single foot, or feet on disconnected
//   ground heights, cannot define a tilt and are reported, not guessed.
// - `rig_pole_vector` computes the pole vector from the live chain
//   geometry (mid joint minus its projection on the start-to-tip line).
//   With "apply" it twists the mid joint about the start-to-tip axis by
//   the signed angle to the requested pole direction, then re-measures:
//   the reported residual angle is the real one, and a chain that is
//   straight (no bend plane) is refused, because its pole vector is
//   undefined.
// - `rig_fk_ik_blend` interpolates the two chain bones' pose rotations
//   linearly in Euler degrees between the FK pose and the IK solve.
//   Euler interpolation is documented, not hidden: for large blends
//   across a flip it can take the long way round, and the reported tip
//   positions at blend 0 / 1 / actual are the measurement to check it
//   against.
// - `rig_mocap_import` wraps the assimp BVH/FBX importer and then
//   cleans: it drops rotation tracks whose total angular range is under
//   the static threshold and removes foot sliding the same way
//   `rig_foot_slide` does. It cannot clean what the importer never
//   delivered: channels naming nodes that do not exist in the scene
//   are reported unmatched, never attached to a similar bone.
// - `rig_validate` checks structure (orphans, cycles, duplicate names,
//   zero-length bones, asymmetric limb pairs, missing expected bones
//   for the detected family, unbound bones, bad skin weights,
//   controls whose bone is gone). A rig it calls clean passed every
//   check it runs; the list of checks is in the result, so "clean"
//   never means "unchecked".
// - `rig_solve_report` re-runs the live solve pipeline
//   (apply_constraints, then two-bone IK toward each control's
//   position) on a pose snapshot and reports per-step outcomes, then
//   restores the pose. It explains the pose the scene actually has,
//   including which constraints were skipped and why; it does not
//   invent a solver history for a pose that was hand-authored.
// - `rig_from_proportions` and `rig_family` build bones from the
//   numbers given. A fish rig swims along -Z with its tail behind it;
//   a digitigrade leg has a metatarsal segment the plantigrade leg
//   does not. Measurements outside their documented ranges are
//   refused with the reason, never clamped silently.

#include <nlohmann/json.hpp>
#include <string>
#include <vector>

namespace kiln {

struct Scene;
struct Clip;

/// Result of one rigi op: ok/message plus structured data. ops.cpp
/// converts this into an OpResult; the rigi module never touches the
/// dispatcher, so it cannot create an op-surface drift on its own.
struct RigiResult {
    bool ok = true;
    std::string message;
    nlohmann::json data = nlohmann::json::object();
};

// I01 — generate a biped rig from measured proportions. Mutating.
RigiResult rig_from_proportions_op(Scene& scene, const nlohmann::json& op);
// I02 — build a rig family (biped, quadruped, avian, insect, serpent,
// fish) with measured reporting. Mutating.
RigiResult rig_family_op(Scene& scene, const nlohmann::json& op);
// I03 — convert leg chains between digitigrade and plantigrade stance.
// Mutating.
RigiResult rig_digitigrade_op(Scene& scene, const nlohmann::json& op);
// I04 — face and ear rig, placed from measured head-mesh bounds when a
// head mesh is given. Mutating.
RigiResult rig_facial_op(Scene& scene, const nlohmann::json& op);
// I05 — generate a control rig over a deform rig; "auto" picks IK for
// limbs and FK for spine/head/hips. Mutating.
RigiResult rig_control_rig_op(Scene& scene, const nlohmann::json& op);
// I06 — infer a bone map between two unrelated rigs, with roles and
// per-pair confidence. Read-only.
RigiResult rig_map_infer_op(const Scene& scene, const nlohmann::json& op);
// I07 — retarget a clip onto another rig, preserving foot contacts by
// vertical root correction at planted frames. Mutating.
RigiResult rig_retarget_op(Scene& scene, const nlohmann::json& op);
// I08 — detect foot sliding in a clip; with "apply" remove it by
// shifting the Hips location keys. Read-only unless "apply" is true.
RigiResult rig_foot_slide_op(Scene& scene, const nlohmann::json& op);
// I09 — plant and align a character onto ground geometry (mesh or
// plane). Mutating.
RigiResult rig_ground_align_op(Scene& scene, const nlohmann::json& op);
// I10 — solve pole vectors and twist for a two-bone chain; with
// "apply" twist the mid joint toward the requested pole direction.
// Read-only unless "apply" is true.
RigiResult rig_pole_vector_op(Scene& scene, const nlohmann::json& op);
// I11 — principled FK/IK blending for a two-bone chain. Mutating.
RigiResult rig_fk_ik_blend_op(Scene& scene, const nlohmann::json& op);
// I12 — diagnose skin-weight defects per class and apply the minimal
// cleanup. Mutating.
RigiResult rig_weight_norm_op(Scene& scene, const nlohmann::json& op);
// I13 — motion-capture import (BVH/FBX via assimp) plus cleanup:
// drop static rotation tracks, remove foot sliding. Mutating.
RigiResult rig_mocap_import_op(Scene& scene, const nlohmann::json& op);
// I14 — blend two clips into a new clip, with contact awareness.
// Mutating.
RigiResult rig_motion_blend_op(Scene& scene, const nlohmann::json& op);
// I15 — generate a walk, run or idle cycle as real keyframes. Mutating.
RigiResult rig_procedural_gait_op(Scene& scene, const nlohmann::json& op);
// I16 — plan a motion that satisfies a stated goal (reach, move_to,
// crouch, look_at) as a keyframed clip. Mutating.
RigiResult rig_motion_plan_op(Scene& scene, const nlohmann::json& op);
// I17 — validate a rig and report every problem found. Read-only.
RigiResult rig_validate_op(const Scene& scene, const nlohmann::json& op);
// I18 — explain which solver produced a pose and why, by re-running
// the solve pipeline on a snapshot. Read-only.
RigiResult rig_solve_report_op(Scene& scene, const nlohmann::json& op);

}  // namespace kiln
