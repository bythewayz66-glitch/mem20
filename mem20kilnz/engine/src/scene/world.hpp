#pragma once

// v6 slice 2 — environment & world building: a world judged by rules.
//
// What existed: scene composition/lighting measurement (v5 slice 12),
// detail/groom fields, manufacture checks. Nothing built or judged a
// WORLD: no terrain, no scatter with declared rules, no biome
// consistency, no path that respects a grade limit. An agent could
// place trees by hand and hope.
//
// This slice is that layer, own-design and agent-native: Blender has
// geometry-node scatter and ANT landscape for humans; it has no op
// that scores scatter conformance to declared slope/height/moisture/
// spacing rules, names the cactus planted in an alpine biome, lays a
// path under a grade limit and proves the grade, or gates a world on
// those numbers. Terrain is a real heightfield mesh; scatter is real
// instanced nodes (Scatter_<set>_<species>_<n>, shared species mesh);
// paths are real ribbons whose centreline grade is measured from the
// geometry. No new scene state: everything round-trips through mesh/
// node/material serialization, and rules are op parameters measured
// against the live geometry, so a hand-moved tree is caught too.
//
// Measurement model (stated, deterministic): height is sampled by
// barycentric interpolation over the terrain triangles' XZ projection;
// slope is the containing triangle's normal angle. Moisture is a
// stated proxy: deterministic value noise blended with low-elevation
// preference, in [0,1] — a placement field, not hydrology. Erosion
// report is a thermal-erosion susceptibility measure (fraction of
// edges past talus angle, mean excess); terrain_erode runs actual
// thermal erosion iterations and reports material moved. Water report
// is D8 flow accumulation on a sampled grid (sinks named, drainage
// fraction). Path laying is A* over a sampled grid with slope-cost,
// then centreline smoothing; grade is |dy|/horizontal run per segment
// measured on the built ribbon. Biome presets declare allowed species,
// a palette, and density bounds; consistency grades species, material
// albedo distance to palette, and density. Composition measures
// landmark hierarchy, scatter centroid balance, and scale variance;
// sight lines sample terrain occlusion along the view ray.
//
// Read-only: terrain_measure, terrain_slope_report,
//   terrain_elevation_report, terrain_erosion_report,
//   terrain_water_report, scatter_conformance_report,
//   scatter_density_report, scatter_spacing_report,
//   biome_consistency_report, biome_palette_report,
//   path_grade_report, path_connectivity_report,
//   world_composition_report, world_sightline_report,
//   world_scale_report, world_compare, world_audit, world_gate.
// Mutating: terrain_generate, terrain_erode, terrain_smooth,
//   terrain_flatten_area, terrain_raise_area, scatter_apply,
//   scatter_remove, scatter_repair, scatter_thin, biome_repair,
//   path_lay, path_grade_repair, landmark_place, landmark_remove,
//   world_preset_apply, world_repair_pass.

#include "../core/math.hpp"

#include <nlohmann/json.hpp>
#include <string>

namespace kiln {

struct Scene;

struct WorldResult {
    bool ok = true;
    std::string message;
    nlohmann::json data = nlohmann::json::object();
};

WorldResult terrain_measure_op(Scene& s, const nlohmann::json& op);
WorldResult terrain_slope_report_op(Scene& s, const nlohmann::json& op);
WorldResult terrain_elevation_report_op(Scene& s, const nlohmann::json& op);
WorldResult terrain_erosion_report_op(Scene& s, const nlohmann::json& op);
WorldResult terrain_water_report_op(Scene& s, const nlohmann::json& op);
WorldResult scatter_conformance_report_op(Scene& s, const nlohmann::json& op);
WorldResult scatter_density_report_op(Scene& s, const nlohmann::json& op);
WorldResult scatter_spacing_report_op(Scene& s, const nlohmann::json& op);
WorldResult biome_consistency_report_op(Scene& s, const nlohmann::json& op);
WorldResult biome_palette_report_op(Scene& s, const nlohmann::json& op);
WorldResult path_grade_report_op(Scene& s, const nlohmann::json& op);
WorldResult path_connectivity_report_op(Scene& s, const nlohmann::json& op);
WorldResult world_composition_report_op(Scene& s, const nlohmann::json& op);
WorldResult world_sightline_report_op(Scene& s, const nlohmann::json& op);
WorldResult world_scale_report_op(Scene& s, const nlohmann::json& op);
WorldResult world_compare_op(Scene& s, const nlohmann::json& op);
WorldResult world_audit_op(Scene& s, const nlohmann::json& op);
WorldResult world_gate_op(Scene& s, const nlohmann::json& op);
WorldResult terrain_generate_op(Scene& s, const nlohmann::json& op);
WorldResult terrain_erode_op(Scene& s, const nlohmann::json& op);
WorldResult terrain_smooth_op(Scene& s, const nlohmann::json& op);
WorldResult terrain_flatten_area_op(Scene& s, const nlohmann::json& op);
WorldResult terrain_raise_area_op(Scene& s, const nlohmann::json& op);
WorldResult scatter_apply_op(Scene& s, const nlohmann::json& op);
WorldResult scatter_remove_op(Scene& s, const nlohmann::json& op);
WorldResult scatter_repair_op(Scene& s, const nlohmann::json& op);
WorldResult scatter_thin_op(Scene& s, const nlohmann::json& op);
WorldResult biome_repair_op(Scene& s, const nlohmann::json& op);
WorldResult path_lay_op(Scene& s, const nlohmann::json& op);
WorldResult path_grade_repair_op(Scene& s, const nlohmann::json& op);
WorldResult landmark_place_op(Scene& s, const nlohmann::json& op);
WorldResult landmark_remove_op(Scene& s, const nlohmann::json& op);
WorldResult world_preset_apply_op(Scene& s, const nlohmann::json& op);
WorldResult world_repair_pass_op(Scene& s, const nlohmann::json& op);

}  // namespace kiln
