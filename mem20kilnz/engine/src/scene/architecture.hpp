#pragma once

// v6 slice 6 — architecture & hard-surface: buildings generated
// from declared intent and judged by measured proportion,
// interior/exterior consistency and modular-kit fit.
//
// What existed: world/biome scatter (v6 slice 2), manufacture/CAM
// printability (v5 slice 11), destruction bodies (v6 slice 4).
// Nothing knew whether a generated building matched the intent
// it was declared from, whether its rooms were reachable, whether
// anyone could get out, whether the facade rhythm was even,
// whether windows backed onto rooms, or whether modular kit
// pieces snapped to their grid. An agent could stack boxes and
// call it a house.
//
// This slice is that layer, own-design and agent-native: Blender
// has archimesh/building generators for humans; it has no op
// that grades a building against declared intent, measures
// circulation reachability and egress distance over a room graph,
// scores facade rhythm variance, audits interior/exterior
// consistency, verifies modular-kit snap error, or gates
// architecture quality on numbers with repairs that report
// before/after.
//
// Model honesty: a building is DECLARED state — style, use,
// footprint, floors, roof, intent targets — with a stated style
// model (proportion targets, window ratio, floor height, room
// program). Generation builds real box nodes for slabs, walls,
// roof, rooms, openings and kit modules so the scene shows what
// the numbers say; walls are solid boxes, openings are inset
// frame boxes, not boolean-cut holes. Daylight is measured
// (v7 slice 1 raycast sky-visibility + direct-sun occlusion;
// sun position is a stated astronomical model). Ventilation
// remains a stated area-ratio proxy, not simulation. Egress distance
// is room-centre to door Manhattan distance, not a code review.
//
// Scene layout changed (architecture_buildings), serialized in
// scene JSON; deploy needs a clean rebuild.
//
// Read-only: building_list, building_inspect,
//   building_intent_report, building_proportion_report, floor_plan_report,
//   room_program_report, circulation_report, egress_report,
//   opening_report, daylight_report (raycast, v7 slice 1),
//   sky_visibility_report, sun_path_report, direct_sun_report,
//   ventilation_proxy_report, structural_grid_report,
//   facade_rhythm_report, interior_exterior_report,
//   modular_kit_report, clearance_report, building_audit,
//   building_gate.
// Mutating: building_declare, building_remove, building_copy,
//   building_generate, building_intent_set, room_add,
//   room_remove, opening_add, opening_remove,
//   modular_kit_apply, proportion_repair, circulation_repair,
//   opening_repair, facade_rhythm_repair, building_rescale,
//   building_repair_pass.

#include "../core/math.hpp"

#include <nlohmann/json.hpp>
#include <string>
#include <vector>

namespace kiln {

struct Scene;

/// One declared room: an axis-aligned rectangle on one floor,
/// coordinates relative to the building footprint corner.
struct ArchRoom {
    std::string name;
    std::string purpose = "living";
    int floor = 0;
    double x = 0, z = 0, w = 3, d = 3;
    std::string node;
};

/// One declared opening on a wall. `offset` is the centre
/// position along the wall from the footprint corner.
struct ArchOpening {
    std::string name;
    std::string kind = "window";  // door | window
    std::string wall = "south";   // north|south|east|west|interior
    std::string room;
    int floor = 0;
    double offset = 0;
    double width = 1.2, height = 1.4, sill = 0.9;
    std::string node;
};

/// One modular-kit piece placed on the kit grid.
struct ArchModule {
    std::string kind = "wall_panel";
    int floor = 0;
    double x = 0, z = 0, w = 1, d = 0.2, h = 3;
    std::string node;
};

/// A declared building (v6 slice 6).
struct ArchBuilding {
    std::string name;
    std::string style = "cottage";
    std::string use = "residential";
    std::string roof = "gable";
    Vec3 position{0, 0, 0};
    double width = 10, depth = 8, floor_height = 3;
    int floors = 2;
    int seed = 1;
    double module_size = 1.0;
    double facade_jitter = 0;
    bool generated = false;
    // Declared intent targets (0 = derive from style model).
    double intent_area = 0;
    int intent_rooms = 0;
    double intent_window_ratio = 0;
    double intent_max_height = 0;
    std::vector<ArchRoom> rooms;
    std::vector<ArchOpening> openings;
    std::vector<ArchModule> modules;
    std::vector<std::string> shell_nodes;
};

nlohmann::json architecture_buildings_to_json(
    const std::vector<ArchBuilding>& buildings);
void architecture_buildings_from_json(
    const nlohmann::json& j, std::vector<ArchBuilding>& buildings);

struct ArchitectureResult {
    bool ok = true;
    std::string message;
    nlohmann::json data = nlohmann::json::object();
};

ArchitectureResult building_list_op(Scene& s, const nlohmann::json& op);
ArchitectureResult building_inspect_op(Scene& s, const nlohmann::json& op);
ArchitectureResult building_intent_report_op(Scene& s, const nlohmann::json& op);
ArchitectureResult building_proportion_report_op(Scene& s, const nlohmann::json& op);
ArchitectureResult floor_plan_report_op(Scene& s, const nlohmann::json& op);
ArchitectureResult room_program_report_op(Scene& s, const nlohmann::json& op);
ArchitectureResult circulation_report_op(Scene& s, const nlohmann::json& op);
ArchitectureResult egress_report_op(Scene& s, const nlohmann::json& op);
ArchitectureResult opening_report_op(Scene& s, const nlohmann::json& op);
ArchitectureResult daylight_report_op(Scene& s, const nlohmann::json& op);
ArchitectureResult sky_visibility_report_op(Scene& s, const nlohmann::json& op);
ArchitectureResult sun_path_report_op(Scene& s, const nlohmann::json& op);
ArchitectureResult direct_sun_report_op(Scene& s, const nlohmann::json& op);
ArchitectureResult ventilation_proxy_report_op(Scene& s, const nlohmann::json& op);
ArchitectureResult structural_grid_report_op(Scene& s, const nlohmann::json& op);
ArchitectureResult facade_rhythm_report_op(Scene& s, const nlohmann::json& op);
ArchitectureResult interior_exterior_report_op(Scene& s, const nlohmann::json& op);
ArchitectureResult modular_kit_report_op(Scene& s, const nlohmann::json& op);
ArchitectureResult clearance_report_op(Scene& s, const nlohmann::json& op);
ArchitectureResult building_audit_op(Scene& s, const nlohmann::json& op);
ArchitectureResult building_gate_op(Scene& s, const nlohmann::json& op);
ArchitectureResult building_declare_op(Scene& s, const nlohmann::json& op);
ArchitectureResult building_remove_op(Scene& s, const nlohmann::json& op);
ArchitectureResult building_copy_op(Scene& s, const nlohmann::json& op);
ArchitectureResult building_generate_op(Scene& s, const nlohmann::json& op);
ArchitectureResult building_intent_set_op(Scene& s, const nlohmann::json& op);
ArchitectureResult room_add_op(Scene& s, const nlohmann::json& op);
ArchitectureResult room_remove_op(Scene& s, const nlohmann::json& op);
ArchitectureResult opening_add_op(Scene& s, const nlohmann::json& op);
ArchitectureResult opening_remove_op(Scene& s, const nlohmann::json& op);
ArchitectureResult modular_kit_apply_op(Scene& s, const nlohmann::json& op);
ArchitectureResult proportion_repair_op(Scene& s, const nlohmann::json& op);
ArchitectureResult circulation_repair_op(Scene& s, const nlohmann::json& op);
ArchitectureResult opening_repair_op(Scene& s, const nlohmann::json& op);
ArchitectureResult facade_rhythm_repair_op(Scene& s, const nlohmann::json& op);
ArchitectureResult building_rescale_op(Scene& s, const nlohmann::json& op);
ArchitectureResult building_repair_pass_op(Scene& s, const nlohmann::json& op);

}  // namespace kiln
