#pragma once

// v6 slice 5 — vegetation & organic growth: plants grown by
// declared rules and judged by measured naturalism.
//
// What existed: biome/scatter consistency at world scale (v6
// slice 2) and hair/fur grooming fields (v5 slice 14). Nothing
// knew whether a tree's branch angles suited its species,
// whether its leaf arrangement followed phyllotaxis, whether a
// cactus had been planted in a wetland, whether winter had
// stripped a deciduous canopy, or whether two canopies were
// competing for the same light. An agent could scatter cones
// and hope they read as a forest.
//
// This slice is that layer, own-design and agent-native: Blender
// has sapling generators and geometry-node scatter for humans;
// it has no op that grades branch-angle deviation against a
// declared species model, measures phyllotaxis divergence,
// audits wilt from moisture against species water need, names
// crossing branches, scores biome fit per plant, or gates
// vegetation quality on numbers with repairs that report
// before/after.
//
// Model honesty: a plant is DECLARED state — species, age,
// biome, season, moisture, health — with a stated species
// model (branch angle, phyllotaxis divergence, taper, water
// need, height curve, allowed biomes). Growth is a seeded
// recursive branching rule producing real cylinder branch
// nodes, root segments and leaf-cluster spheres so the scene
// shows what the numbers say; it is not a botanical simulation
// and never claims to be. Leaf counts and leaf area are
// analytic estimates from terminal branch length and species
// leaf density, named as estimates in every report. Seasonal
// leaf fraction is a declared table per leaf type, not
// phenology observation.
//
// Scene layout changed (vegetation_plants), serialized in scene
// JSON so save/load, undo and the journal round-trip it; deploy
// needs a clean rebuild.
//
// v8 slice 2 — vegetation feedback: growth responds to
// MEASURED light and space. vegetation_light_report raycasts a
// cosine-weighted golden-spiral hemisphere (own ray-triangle
// code, same method as the v7 daylight slice) from every alive
// terminal branch end against real scene triangles — the
// plant's own nodes excluded, other plants and all other
// geometry included — and measures crowding as the distance to
// the nearest other-plant branch segment.
// vegetation_growth_step / vegetation_grove_growth_step then
// elongate terminals by base (species height-curve derivative,
// declared terminal share) * light_factor (measured sky vs the
// species' declared shade_tolerance) * space_factor (measured
// crowding distance over a declared crowding radius), bend
// growth toward the mean unblocked-ray direction
// (phototropism, declared strength), suppress terminals below
// the declared shade/crowding thresholds with leaf loss, and
// recompute leaf counts from new length * measured sky. Grove
// steps measure every plant before moving any (fair
// competition). Measured occlusion/crowding + declared species
// response — not a botanical simulation. No layout change:
// SpeciesDef is a stated-constant table, not scene state.
//
// Read-only: vegetation_list, vegetation_inspect,
//   growth_model_report, branch_structure_report,
//   branch_angle_report, phyllotaxis_report, canopy_report,
//   root_structure_report, seasonal_state_report,
//   plant_health_report, growth_rate_report, biome_fit_report,
//   vegetation_spacing_report, light_competition_report,
//   pruning_need_report, branch_crossing_report,
//   vegetation_audit, vegetation_gate,
//   vegetation_light_report (v8 slice 2).
// Mutating: vegetation_declare, vegetation_remove,
//   vegetation_copy, vegetation_grow, vegetation_age_advance,
//   season_set, moisture_set, vegetation_prune,
//   branch_angle_repair, phyllotaxis_repair, canopy_thin,
//   root_extend, vegetation_transplant, vegetation_tend,
//   vegetation_grove_plant, vegetation_repair_pass,
//   vegetation_growth_step, vegetation_grove_growth_step
//   (v8 slice 2).

#include "../core/math.hpp"

#include <nlohmann/json.hpp>
#include <string>
#include <vector>

namespace kiln {

struct Scene;

/// One branch segment. `parent` indexes the plant's branch
/// vector (-1 for the trunk). `azimuth_deg` is the declared
/// divergence step position among siblings, measured in the
/// parent's local frame at growth time. `node` names the real
/// cylinder node in the scene (empty if removed externally —
/// reports name that, never hide it). State is alive | dead.
struct Branch {
    int parent = -1;
    int depth = 0;
    Vec3 start{0, 0, 0};
    Vec3 end{0, 0, 0};
    double radius = 0.05;
    double azimuth_deg = 0;
    int leaf_count = 0;
    std::string state = "alive";
    std::string node;
    std::string leaf_node;
};

/// One root segment, same node discipline as Branch.
struct RootSeg {
    int parent = -1;
    int depth = 0;
    Vec3 start{0, 0, 0};
    Vec3 end{0, 0, 0};
    double radius = 0.04;
    std::string node;
};

/// A declared plant (v6 slice 5).
struct VegetationPlant {
    std::string name;
    std::string species = "oak";
    std::string biome = "temperate";
    std::string season = "summer";
    Vec3 position{0, 0, 0};
    double age_years = 10;
    double health = 0.9;
    double moisture = 0.55;
    int seed = 1;
    int grow_depth = 3;
    int branching = 3;
    double angle_bias_deg = 0;
    double phyllotaxis_bias_deg = 0;
    double leaf_thin_factor = 1.0;
    bool grown = false;
    std::vector<Branch> branches;
    std::vector<RootSeg> roots;
};

nlohmann::json vegetation_plants_to_json(
    const std::vector<VegetationPlant>& plants);
void vegetation_plants_from_json(const nlohmann::json& j,
                                 std::vector<VegetationPlant>& plants);

struct VegetationResult {
    bool ok = true;
    std::string message;
    nlohmann::json data = nlohmann::json::object();
};

VegetationResult vegetation_list_op(Scene& s, const nlohmann::json& op);
VegetationResult vegetation_inspect_op(Scene& s, const nlohmann::json& op);
VegetationResult growth_model_report_op(Scene& s, const nlohmann::json& op);
VegetationResult branch_structure_report_op(Scene& s, const nlohmann::json& op);
VegetationResult branch_angle_report_op(Scene& s, const nlohmann::json& op);
VegetationResult phyllotaxis_report_op(Scene& s, const nlohmann::json& op);
VegetationResult canopy_report_op(Scene& s, const nlohmann::json& op);
VegetationResult root_structure_report_op(Scene& s, const nlohmann::json& op);
VegetationResult seasonal_state_report_op(Scene& s, const nlohmann::json& op);
VegetationResult plant_health_report_op(Scene& s, const nlohmann::json& op);
VegetationResult growth_rate_report_op(Scene& s, const nlohmann::json& op);
VegetationResult biome_fit_report_op(Scene& s, const nlohmann::json& op);
VegetationResult vegetation_spacing_report_op(Scene& s, const nlohmann::json& op);
VegetationResult light_competition_report_op(Scene& s, const nlohmann::json& op);
VegetationResult pruning_need_report_op(Scene& s, const nlohmann::json& op);
VegetationResult branch_crossing_report_op(Scene& s, const nlohmann::json& op);
VegetationResult vegetation_audit_op(Scene& s, const nlohmann::json& op);
VegetationResult vegetation_gate_op(Scene& s, const nlohmann::json& op);
VegetationResult vegetation_declare_op(Scene& s, const nlohmann::json& op);
VegetationResult vegetation_remove_op(Scene& s, const nlohmann::json& op);
VegetationResult vegetation_copy_op(Scene& s, const nlohmann::json& op);
VegetationResult vegetation_grow_op(Scene& s, const nlohmann::json& op);
VegetationResult vegetation_age_advance_op(Scene& s, const nlohmann::json& op);
VegetationResult season_set_op(Scene& s, const nlohmann::json& op);
VegetationResult moisture_set_op(Scene& s, const nlohmann::json& op);
VegetationResult vegetation_prune_op(Scene& s, const nlohmann::json& op);
VegetationResult branch_angle_repair_op(Scene& s, const nlohmann::json& op);
VegetationResult phyllotaxis_repair_op(Scene& s, const nlohmann::json& op);
VegetationResult canopy_thin_op(Scene& s, const nlohmann::json& op);
VegetationResult root_extend_op(Scene& s, const nlohmann::json& op);
VegetationResult vegetation_transplant_op(Scene& s, const nlohmann::json& op);
VegetationResult vegetation_tend_op(Scene& s, const nlohmann::json& op);
VegetationResult vegetation_grove_plant_op(Scene& s, const nlohmann::json& op);
VegetationResult vegetation_repair_pass_op(Scene& s, const nlohmann::json& op);
VegetationResult vegetation_light_report_op(Scene& s, const nlohmann::json& op);
VegetationResult vegetation_growth_step_op(Scene& s, const nlohmann::json& op);
VegetationResult vegetation_grove_growth_step_op(Scene& s,
                                                 const nlohmann::json& op);

}  // namespace kiln
