#pragma once

// v5 slice 1 — live viewport camera + lens system + pixel-code
// measurement (Jesse, Dec 12, 2026: "not AI-first, AI-only"; "that
// viewport should give you lenses to expose different dynamics of
// the model"; "see the picture as code, without the code missing").
//
// The agent's viewport is instruments, not a window. Camera state
// (target/azimuth/elevation/distance/fov/active lens/saved views)
// lives in ProvenanceState::viewport, serialized with the scene, so
// it persists across sculpt ops and save/load; every lens render
// records its camera+lens parameters in lens_records, so any view
// is reproducible from the record.
//
// Each lens rasterises the scene once into measurement buffers
// (depth, normal, mesh/face/material id, uv, world position) and
// derives BOTH its image and its measurements from those buffers:
// picture as code, measured at the pixel level. Deterministic:
// same scene + same parameters = byte-identical image (hash in
// every result). Missing data (no UVs, no reference, no texture)
// is named in the result, never silently blank.

#include <nlohmann/json.hpp>
#include <string>

namespace kiln {

struct Scene;

struct LensResult {
    bool ok = true;
    std::string message;
    nlohmann::json data = nlohmann::json::object();
};

// Live camera ops. All mutate viewport state except view_state.
LensResult view_orbit_op(Scene& scene, const nlohmann::json& op);
LensResult view_pan_op(Scene& scene, const nlohmann::json& op);
LensResult view_zoom_op(Scene& scene, const nlohmann::json& op);
LensResult view_spin_op(Scene& scene, const nlohmann::json& op);
LensResult view_preset_op(Scene& scene, const nlohmann::json& op);
LensResult view_save_op(Scene& scene, const nlohmann::json& op);
LensResult view_recall_op(Scene& scene, const nlohmann::json& op);
LensResult view_focus_op(Scene& scene, const nlohmann::json& op);
LensResult view_turntable_op(Scene& scene, const nlohmann::json& op);
LensResult view_state_op(Scene& scene, const nlohmann::json& op);

// Ten lenses. Mutate only when storing their provenance record
// ("store": false makes them read-only measurement ops).
LensResult lens_contour_op(Scene& scene, const nlohmann::json& op);
LensResult lens_depth_op(Scene& scene, const nlohmann::json& op);
LensResult lens_linework_op(Scene& scene, const nlohmann::json& op);
LensResult lens_normal_op(Scene& scene, const nlohmann::json& op);
LensResult lens_uv_op(Scene& scene, const nlohmann::json& op);
LensResult lens_material_op(Scene& scene, const nlohmann::json& op);
LensResult lens_section_op(Scene& scene, const nlohmann::json& op);
LensResult lens_ghost_op(Scene& scene, const nlohmann::json& op);
LensResult lens_curvature_op(Scene& scene, const nlohmann::json& op);
LensResult lens_thickness_op(Scene& scene, const nlohmann::json& op);

// Pixel-code measurement. Read-only.
LensResult pixel_measure_op(Scene& scene, const nlohmann::json& op);
LensResult pixel_pick_op(Scene& scene, const nlohmann::json& op);

}  // namespace kiln
