#pragma once

// v5 slice 7 — surface detail fields. Lessons: the elephant (wrinkle
// lives in texture but must follow contour, not lie flat in UV space)
// and the giraffe (spot world-scale must hold across a long neck — a
// pattern authored per-part in UV space shrinks on small parts and
// balloons on large ones because UV density differs per part).
//
// A DetailField is a procedural pattern (wrinkle network, scale rows,
// feather barbs, spot pattern, fur direction, stripes) bound to named
// parts, with a declared feature size in world units. The binding
// decides how the pattern maps to the surface:
//   "uv"      pattern frequency is per UV unit, so the effective
//             world feature size is scale_world / uv_density and
//             VARIES per part until equalized — this is the giraffe
//             failure, made measurable.
//   "contour" pattern coordinates are world-space projections along
//             the field axis frame, so feature size is uniform in
//             world units and direction follows the surface contour.
// Direction mode ("axis" fixed world axis, "contour" axis projected
// onto each face, "uv_u"/"uv_v" UV gradient) is measured as an
// area-weighted alignment score against the contour direction — the
// elephant failure (wrinkle ignoring the bend) as a number.
//
// Own design, agent-native: Blender has noise/voronoi texture nodes
// for humans; it has no op that reports a pattern's world-scale
// variance across parts, scores detail direction against contour,
// equalizes spot size across a neck, or gates a creature on those
// numbers. Every op measures with a named formula, mutating ops
// report before/after, unsupported inputs refuse by name.
//
// Read-only: detail_field_list, detail_field_inspect,
//   detail_density_report, detail_flow_report, pattern_scale_check,
//   detail_coverage_report, detail_probe, surface_relief_measure,
//   detail_wear_report, detail_seam_report, detail_kind_report,
//   detail_compare, detail_audit, detail_gate.
// Mutating: detail_field_create, detail_field_remove,
//   detail_field_set, detail_target_set, detail_scale_set,
//   detail_scale_equalize, detail_flow_align, detail_wear_blend,
//   surface_relief_bake, detail_texture_bake, detail_preset_apply,
//   detail_copy, detail_blend, detail_repair_pass.

#include "../core/math.hpp"

#include <nlohmann/json.hpp>
#include <string>
#include <vector>

namespace kiln {

struct Scene;

/// One part a field is bound to, with its per-part corrections.
/// `scale_factor` multiplies the field's feature size on this part
/// (detail_scale_equalize solves it per part); `wear` is 0..1 detail
/// fade at worn areas (detail_wear_blend measures it from edge
/// sharpness, the beauty_wear tie-in).
struct DetailTarget {
    std::string name;
    double scale_factor = 1.0;
    double wear = 0.0;
};

struct DetailField {
    std::string name;
    /// wrinkle | scales | feather | spots | fur | stripes
    std::string kind = "spots";
    /// uv | contour
    std::string binding = "uv";
    /// axis | contour | uv_u | uv_v
    std::string direction = "axis";
    /// Declared feature size in world units at uv_density 1 (uv
    /// binding) or outright (contour binding).
    double scale_world = 0.25;
    double amplitude = 1.0;      // pattern strength 0..1
    double contrast = 0.8;       // pattern contrast 0..1
    double relief_depth = 0.02;  // world units, for relief bake
    double wear_blend = 0.0;     // 0..1 how much wear fades detail
    double phase = 0.0;          // pattern phase offset, cycles
    int seed = 7;
    Vec3 axis{0, 1, 0};          // contour/body axis
    bool enabled = true;
    std::vector<DetailTarget> targets;
};

struct DetailResult {
    bool ok = true;
    std::string message;
    nlohmann::json data;
};

/// Scene-JSON round-trip (save/load, undo, journal). An entry that
/// fails validation is dropped, never silently repaired.
nlohmann::json detail_fields_to_json(const std::vector<DetailField>& fields);
void detail_fields_from_json(const nlohmann::json& j,
                             std::vector<DetailField>& fields);

DetailResult detail_field_list_op(Scene& s, const nlohmann::json& op);
DetailResult detail_field_inspect_op(Scene& s, const nlohmann::json& op);
DetailResult detail_density_report_op(Scene& s, const nlohmann::json& op);
DetailResult detail_flow_report_op(Scene& s, const nlohmann::json& op);
DetailResult pattern_scale_check_op(Scene& s, const nlohmann::json& op);
DetailResult detail_coverage_report_op(Scene& s, const nlohmann::json& op);
DetailResult detail_probe_op(Scene& s, const nlohmann::json& op);
DetailResult surface_relief_measure_op(Scene& s, const nlohmann::json& op);
DetailResult detail_wear_report_op(Scene& s, const nlohmann::json& op);
DetailResult detail_seam_report_op(Scene& s, const nlohmann::json& op);
DetailResult detail_kind_report_op(Scene& s, const nlohmann::json& op);
DetailResult detail_compare_op(Scene& s, const nlohmann::json& op);
DetailResult detail_audit_op(Scene& s, const nlohmann::json& op);
DetailResult detail_gate_op(Scene& s, const nlohmann::json& op);
DetailResult detail_field_create_op(Scene& s, const nlohmann::json& op);
DetailResult detail_field_remove_op(Scene& s, const nlohmann::json& op);
DetailResult detail_field_set_op(Scene& s, const nlohmann::json& op);
DetailResult detail_target_set_op(Scene& s, const nlohmann::json& op);
DetailResult detail_scale_set_op(Scene& s, const nlohmann::json& op);
DetailResult detail_scale_equalize_op(Scene& s, const nlohmann::json& op);
DetailResult detail_flow_align_op(Scene& s, const nlohmann::json& op);
DetailResult detail_wear_blend_op(Scene& s, const nlohmann::json& op);
DetailResult surface_relief_bake_op(Scene& s, const nlohmann::json& op);
DetailResult detail_texture_bake_op(Scene& s, const nlohmann::json& op);
DetailResult detail_preset_apply_op(Scene& s, const nlohmann::json& op);
DetailResult detail_copy_op(Scene& s, const nlohmann::json& op);
DetailResult detail_blend_op(Scene& s, const nlohmann::json& op);
DetailResult detail_repair_pass_op(Scene& s, const nlohmann::json& op);

}  // namespace kiln
