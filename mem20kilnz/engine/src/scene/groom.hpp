#pragma once

// v5 slice 14 — hair, fur & grooming intelligence.
//
// Slice 7 detail fields made pattern a field bound to contour. This
// slice grows that machinery into a groom: hair direction, length and
// density as declared, measurable fields bound to named parts, with
// presets (short coat, mane, crest, feather fringe), physical states
// (matted / wet / wind-blown as measured parameters, not adjectives),
// and shell/fin geometry baked from the field.
//
// Own design, agent-native: Blender has particle hair and geometry
// nodes for humans; it has no op that reports coat coverage per part,
// names a bald spot with its measured area fraction, scores hair flow
// against body contour, equalizes density variance across parts, or
// gates a creature on those numbers before export. Every op measures
// with a stated model, mutating ops report before/after, unsupported
// inputs refuse by name.
//
// Measurement model (stated, deterministic): coverage is the
// area-weighted expected strand presence sampled at face centroids —
// declared density x per-target factor x state multiplier, modulated
// by deterministic value noise (clumping) and zeroed inside a bald
// mask (angular region around a declared direction from the part
// centroid). Flow alignment is area-weighted |dot(hair_dir,
// contour_dir)| with per-target direction offset, clump jitter and
// wind bend applied to the hair direction before scoring. Silhouette
// softness is coverage x (1-exp(-6*length/part_diagonal)) predicted,
// and measured from baked shell bbox expansion when shells exist.
//
// Read-only: groom_field_list, groom_field_inspect,
//   groom_coverage_report, groom_flow_report, groom_density_report,
//   groom_bald_report, groom_direction_break_report,
//   groom_state_report, groom_silhouette_report, groom_shell_report,
//   groom_compare, groom_audit, groom_gate.
// Mutating: groom_field_create, groom_field_remove, groom_field_set,
//   groom_target_set, groom_preset_apply, groom_state_apply,
//   groom_flow_align, groom_density_equalize, groom_bald_repair,
//   groom_length_set, groom_blend, groom_copy, fur_shell_bake,
//   fur_fin_bake, groom_repair_pass.

#include "../core/math.hpp"

#include <nlohmann/json.hpp>
#include <string>
#include <vector>

namespace kiln {

struct Scene;

/// One part a groom field is bound to, with per-part corrections and
/// planted/measured defects. `bald_radius_deg` > 0 declares a bald
/// region: faces whose centroid direction from the part centroid lies
/// within that angle of `bald_center` carry no strands.
struct GroomTarget {
    std::string name;
    double density_factor = 1.0;
    double length_factor = 1.0;
    double direction_offset_deg = 0.0;
    double bald_radius_deg = 0.0;
    Vec3 bald_center{0, 1, 0};
};

struct GroomField {
    std::string name;
    /// short_coat | long_coat | mane | crest | feather_fringe | undercoat
    std::string kind = "short_coat";
    /// contour | axis | uv_u | uv_v
    std::string direction = "contour";
    double length_world = 0.04;   // strand length, world units
    double density = 0.9;         // declared strand density 0..1
    double coverage_target = 0.85;
    double clump = 0.2;           // 0..1 strand grouping
    double curl = 0.0;            // 0..1, shortens effective length
    double taper = 0.7;           // 0..1 tip taper (shell alpha falloff)
    Vec3 root_color{0.35f, 0.22f, 0.12f};
    Vec3 tip_color{0.55f, 0.38f, 0.20f};
    /// dry | matted | wet | wind
    std::string state = "dry";
    double state_amount = 0.0;    // 0..1
    Vec3 wind_dir{1, 0, 0};
    Vec3 axis{0, 0, -1};         // body axis hair flows along (head->tail)
    int seed = 7;
    int shell_layers = 6;
    bool enabled = true;
    std::vector<GroomTarget> targets;
};

struct GroomResult {
    bool ok = true;
    std::string message;
    nlohmann::json data = nlohmann::json::object();
};

/// Scene-JSON round-trip (save/load, undo, journal). An entry that
/// fails validation is dropped, never silently repaired.
nlohmann::json groom_fields_to_json(const std::vector<GroomField>& fields);
void groom_fields_from_json(const nlohmann::json& j,
                            std::vector<GroomField>& fields);

GroomResult groom_field_list_op(Scene& s, const nlohmann::json& op);
GroomResult groom_field_inspect_op(Scene& s, const nlohmann::json& op);
GroomResult groom_coverage_report_op(Scene& s, const nlohmann::json& op);
GroomResult groom_flow_report_op(Scene& s, const nlohmann::json& op);
GroomResult groom_density_report_op(Scene& s, const nlohmann::json& op);
GroomResult groom_bald_report_op(Scene& s, const nlohmann::json& op);
GroomResult groom_direction_break_report_op(Scene& s, const nlohmann::json& op);
GroomResult groom_state_report_op(Scene& s, const nlohmann::json& op);
GroomResult groom_silhouette_report_op(Scene& s, const nlohmann::json& op);
GroomResult groom_shell_report_op(Scene& s, const nlohmann::json& op);
GroomResult groom_compare_op(Scene& s, const nlohmann::json& op);
GroomResult groom_audit_op(Scene& s, const nlohmann::json& op);
GroomResult groom_gate_op(Scene& s, const nlohmann::json& op);
GroomResult groom_field_create_op(Scene& s, const nlohmann::json& op);
GroomResult groom_field_remove_op(Scene& s, const nlohmann::json& op);
GroomResult groom_field_set_op(Scene& s, const nlohmann::json& op);
GroomResult groom_target_set_op(Scene& s, const nlohmann::json& op);
GroomResult groom_preset_apply_op(Scene& s, const nlohmann::json& op);
GroomResult groom_state_apply_op(Scene& s, const nlohmann::json& op);
GroomResult groom_flow_align_op(Scene& s, const nlohmann::json& op);
GroomResult groom_density_equalize_op(Scene& s, const nlohmann::json& op);
GroomResult groom_bald_repair_op(Scene& s, const nlohmann::json& op);
GroomResult groom_length_set_op(Scene& s, const nlohmann::json& op);
GroomResult groom_blend_op(Scene& s, const nlohmann::json& op);
GroomResult groom_copy_op(Scene& s, const nlohmann::json& op);
GroomResult fur_shell_bake_op(Scene& s, const nlohmann::json& op);
GroomResult fur_fin_bake_op(Scene& s, const nlohmann::json& op);
GroomResult groom_repair_pass_op(Scene& s, const nlohmann::json& op);
// v8 slice 11 — hair/grooming round 2: strand-node instruments over
// live mesh nodes named by prefix (census, material audit/share,
// alpha hair-card readiness/material, root density, batch detach).
GroomResult strand_census_report_op(Scene& s, const nlohmann::json& op);
GroomResult strand_material_audit_op(Scene& s, const nlohmann::json& op);
GroomResult strand_material_share_solve_op(Scene& s, const nlohmann::json& op);
GroomResult hair_card_readiness_report_op(Scene& s, const nlohmann::json& op);
GroomResult hair_card_material_solve_op(Scene& s, const nlohmann::json& op);
GroomResult strand_density_report_op(Scene& s, const nlohmann::json& op);
GroomResult strand_detach_solve_op(Scene& s, const nlohmann::json& op);
// v9 slice 1 — hair cards: generation from declared guide strands,
// strand-direction UV audit, alpha coverage verified in the software
// render (mask discard / blend composite in the preview rasteriser).
GroomResult hair_card_generate_solve_op(Scene& s, const nlohmann::json& op);
GroomResult hair_card_uv_report_op(Scene& s, const nlohmann::json& op);
GroomResult hair_card_render_verify_op(Scene& s, const nlohmann::json& op);
// v9 slice 2 — strand density cost: batch merge into one node with
// per-strand colour attribute, measured node/geometry cost curve,
// declared-distance LOD batch with silhouette deviation named.
GroomResult strand_batch_solve_op(Scene& s, const nlohmann::json& op);
GroomResult strand_cost_report_op(Scene& s, const nlohmann::json& op);
GroomResult strand_lod_solve_op(Scene& s, const nlohmann::json& op);

}  // namespace kiln
