#pragma once

// v5 slice 5 — UV flow + texture-space intelligence (model-quality
// round 2). Motivation is measured sculpt pain, not a feature list:
// the Dec 12, 2026 zebra rerun showed box-UV stripes breaking at
// part boundaries and leg stripes running vertical instead of
// wrapping, after #584 fixed texture sampling itself. UV layout
// quality is now the bottleneck for agent-made models looking
// right, and an agent cannot see a stripe break — it needs the
// break as a number, per seam, with a bounded repair that reports
// before/after.
//
// Own design, agent-native: Blender has UV editors for humans; it
// has no op that measures pattern phase continuity across the
// seams between separate parts, scores seam visibility under the
// actual texture, or solves per-part UV corrections so one pattern
// field flows unbroken over a multi-piece body. Every op here
// measures with a named formula, mutating ops move UVs by bounded
// deterministic steps, and unsupported inputs refuse by name.
//
// Read-only measurement:
//   uv_flow_report       cross-part seam census: UV offset and
//                        direction-angle breaks per part pair.
//   uv_flow_seams        worst seam pairs ranked, with positions.
//   uv_density_report    texel density (px per world unit) per
//                        part, spread and outliers named.
//   uv_direction_report  dominant texture-gradient direction per
//                        part vs world axes, coherence measured.
//   uv_seam_visibility   seam contrast under the real texture (or
//                        a named stripe pattern), worst-first.
//   pattern_flow_check   stripe phase continuity across seams:
//                        circular phase delta, breaks counted.
//   texture_probe        sample the texture at UVs or surface
//                        points; the colour the render will show,
//                        without rendering.
//   texture_surface_report per-part sampled colour statistics
//                        (area-weighted tri centroids).
//   uv_atlas_report      cross-part UV bounds, coverage, overlap.
//   uv_worst_triangles   worst UV-distortion triangles, named.
//   uv_mirror_check      UV-field symmetry across a plane.
//   uv_island_report     UV island census per part.
//   uv_texel_footprint   directional texel size in world units.
//   uv_seam_gate         pass/fail vs named thresholds, findings
//                        name the repair op.
//
// Mutating, bounded, before/after measured:
//   uv_unify_field       one world-space planar UV field over all
//                        parts: continuity by construction.
//   uv_stitch_field      per-part UV offsets solved (least
//                        squares over seam pairs) to close breaks.
//   uv_continuity_solve  per-part affine UV correction, regularised
//                        toward identity, iterated over seams.
//   uv_phase_align       per-part offsets that align stripe phase
//                        across seams, layout otherwise untouched.
//   uv_direction_align   rotate part UVs so the texture gradient
//                        aligns with a named world axis.
//   uv_wrap_axis         cylindrical wrap around a named axis
//                        (stripes wrap a leg, not run vertical).
//   uv_sphere_field      spherical UV field around a centre.
//   uv_density_equalize  scale part UVs to a common texel density.
//   uv_density_set       scale UVs to an absolute px/unit density.
//   uv_relax_field       Laplacian UV relaxation within parts and
//                        across seam pairs.
//   uv_seam_hide         search part UV offsets minimising seam
//                        contrast under the actual texture.
//   uv_atlas_pack        shelf-pack part UV islands into [0,1]^2.
//   pattern_texture_create stripes/dots/grid procedural texture
//                        (real PNG in the scene store).
//   uv_repair_pass       orchestrated pass: stitch, phase align,
//                        density equalize, relax; composite
//                        before/after, step refusals recorded.
//
// Honest limits, stated where they apply: seam pairing is
// nearest-vertex within a radius (buried vertices excluded, same
// convention as refine_seam_report), not surface projection; UVs
// are base-mesh corner attributes (modifier stack not evaluated,
// same as lenses/refine); texture sampling decodes PNG only (no
// JPEG decoder in kiln) and refuses JPEG by name; a shared mesh
// instanced by two nodes refuses mutation rather than writing one
// node's field over the other's.

#include <nlohmann/json.hpp>
#include <string>

namespace kiln {

struct Scene;

struct UvFlowResult {
    bool ok = true;
    std::string message;
    nlohmann::json data = nlohmann::json::object();
};

UvFlowResult uv_flow_report_op(Scene& scene, const nlohmann::json& op);
UvFlowResult uv_flow_seams_op(Scene& scene, const nlohmann::json& op);
UvFlowResult uv_density_report_op(Scene& scene, const nlohmann::json& op);
UvFlowResult uv_direction_report_op(Scene& scene, const nlohmann::json& op);
UvFlowResult uv_seam_visibility_op(Scene& scene, const nlohmann::json& op);
UvFlowResult pattern_flow_check_op(Scene& scene, const nlohmann::json& op);
UvFlowResult texture_probe_op(Scene& scene, const nlohmann::json& op);
UvFlowResult texture_surface_report_op(Scene& scene, const nlohmann::json& op);
UvFlowResult uv_atlas_report_op(Scene& scene, const nlohmann::json& op);
UvFlowResult uv_worst_triangles_op(Scene& scene, const nlohmann::json& op);
UvFlowResult uv_mirror_check_op(Scene& scene, const nlohmann::json& op);
UvFlowResult uv_island_report_op(Scene& scene, const nlohmann::json& op);
UvFlowResult uv_texel_footprint_op(Scene& scene, const nlohmann::json& op);
UvFlowResult uv_seam_gate_op(Scene& scene, const nlohmann::json& op);
UvFlowResult uv_unify_field_op(Scene& scene, const nlohmann::json& op);
UvFlowResult uv_stitch_field_op(Scene& scene, const nlohmann::json& op);
UvFlowResult uv_continuity_solve_op(Scene& scene, const nlohmann::json& op);
UvFlowResult uv_phase_align_op(Scene& scene, const nlohmann::json& op);
UvFlowResult uv_direction_align_op(Scene& scene, const nlohmann::json& op);
UvFlowResult uv_wrap_axis_op(Scene& scene, const nlohmann::json& op);
UvFlowResult uv_sphere_field_op(Scene& scene, const nlohmann::json& op);
UvFlowResult uv_density_equalize_op(Scene& scene, const nlohmann::json& op);
UvFlowResult uv_density_set_op(Scene& scene, const nlohmann::json& op);
UvFlowResult uv_relax_field_op(Scene& scene, const nlohmann::json& op);
UvFlowResult uv_seam_hide_op(Scene& scene, const nlohmann::json& op);
UvFlowResult uv_atlas_pack_op(Scene& scene, const nlohmann::json& op);
UvFlowResult pattern_texture_create_op(Scene& scene, const nlohmann::json& op);
UvFlowResult uv_repair_pass_op(Scene& scene, const nlohmann::json& op);

}  // namespace kiln
