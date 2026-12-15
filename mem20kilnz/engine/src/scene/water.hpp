#pragma once

// v6 slice 7 — water & fluids surface: declared water bodies
// judged by waterline, wave steepness, foam coverage, flow-field
// divergence, splash ballistics, buoyancy and tide-vs-bank
// numbers, with repairs that report before/after.
//
// What existed: world/biome moisture proxy + D8 terrain flow
// (v6 slice 2), cloth/soft-body (v5 slice 15), physics bodies.
// Nothing knew whether a lake's surface sat at its declared
// waterline, whether its waves were steep enough to break
// without foam to show for it, whether its flow field created
// water from nothing (divergence), whether a splash's droplets
// flew a physically plausible arc, whether a floater's draft
// matched its density, or whether high tide overtopped the
// bank. An agent could drop a blue plane and call it a lake.
//
// This slice is that layer, own-design and agent-native: Blender
// has fluid simulation for humans; it has no op that grades a
// water body against declared intent, measures foam coverage
// against wave steepness, audits flow divergence, scores splash
// plausibility, or gates water quality on numbers.
//
// Model honesty: a water body is DECLARED state — kind, extent,
// level, wave/flow/tide parameters — with a stated kind model
// (typical amplitude, wavelength, flow, foam base, clarity,
// tide range). Generation builds a real surface grid node and
// foam patch nodes so the scene shows what the numbers say.
//
// v7 slice 3 — heightfield water: the surface is now a
// shallow-water heightfield simulation (linearised wave
// equation on a grid: height + vertical velocity, celerity
// sqrt(g*depth), CFL-clamped dt, reflecting Neumann banks,
// stated damping). Splash/ripple emit inject zero-net-volume
// disturbances that propagate, reflect and decay measurably;
// foam placement follows measured gradient/curvature; the
// surface mesh is displaced from simulated heights. This is
// a HEIGHTFIELD, not a 3D solver: no overturning waves, no
// spray, no nonlinear advection. Flow current, buoyancy,
// clarity and tide remain stated models, labelled as such.
// Unknown kinds/presets refuse by name.
//
// Scene layout changed (water_bodies, sim grid state),
// serialized in scene JSON; deploy needs a clean rebuild.
//
// Read-only: water_body_list, water_body_inspect,
//   waterline_report, water_surface_report, wave_spectrum_report,
//   foam_coverage_report, flow_field_report, current_report,
//   splash_report, buoyancy_report, waterline_contact_report,
//   shoreline_report, water_clarity_report, tide_report,
//   water_volume_report, ripple_report, water_sim_report,
//   water_audit, water_gate.
// Mutating: water_body_declare, water_body_remove,
//   water_body_copy, water_surface_generate, water_level_set,
//   wave_preset_apply, flow_field_set, foam_apply, splash_emit,
//   ripple_emit, tide_set, waterline_repair, foam_repair,
//   flow_repair, water_calm, water_sim_step, water_repair_pass.

#include "../core/math.hpp"

#include <nlohmann/json.hpp>
#include <string>
#include <vector>

namespace kiln {

struct Scene;

/// One declared splash event: ballistic droplets from a point.
struct WaterSplash {
    std::string name;
    double x = 0, z = 0;
    double speed = 3;       // launch speed, scene units/s
    double angle_deg = 60;  // launch angle above horizontal
    int droplets = 24;
    std::string node;
};

/// One declared ripple ring expanding from a point.
struct WaterRipple {
    std::string name;
    double x = 0, z = 0;
    double amplitude = 0.05;
    double radius = 1;
    std::string node;
};

/// A declared water body (v6 slice 7).
struct WaterBody {
    std::string name;
    std::string kind = "lake";  // pond|lake|river|ocean|pool|waterfall|marsh
    Vec3 position{0, 0, 0};     // centre of the extent (x,z); y unused
    double width = 20, depth = 14;   // plan extent
    double level = 0;                // mean waterline height
    double target_level = 0;         // declared intent waterline
    double bank_height = 1.2;        // absolute height water must stay under
    double water_depth = 2;          // mean depth below level
    double wave_amp = 0.08, wave_length = 6, wave_dir_deg = 0;
    double flow_speed = 0.05, flow_dir_deg = 0;
    double flow_divergence = 0;  // planted source/sink strength
    double foam_target = -1;     // -1 = derive from kind+steepness
    double clarity = 0.7;        // 0 murky .. 1 clear
    double tide_amp = 0.05, tide_phase = 0;  // phase radians
    int seed = 1;
    bool generated = false;
    std::vector<std::string> surface_nodes;
    std::vector<std::string> foam_nodes;
    std::vector<WaterSplash> splashes;
    std::vector<WaterRipple> ripples;
    // v7 slice 3 heightfield sim state. sim_h/sim_v are
    // row-major (nz rows x nx cols) height displacement from
    // level and vertical velocity. Empty = sim not started.
    int sim_nx = 0, sim_nz = 0;
    std::vector<double> sim_h, sim_v;
    double sim_time = 0;        // simulated seconds elapsed
    double sim_damping = 0.15;  // 1/s velocity damping (stated)
    double sim_ref_sum = 0;     // sum(sim_h) reference for drift
    long sim_steps = 0;
};

nlohmann::json water_bodies_to_json(const std::vector<WaterBody>& bodies);
void water_bodies_from_json(const nlohmann::json& j,
                            std::vector<WaterBody>& bodies);

struct WaterResult {
    bool ok = true;
    std::string message;
    nlohmann::json data = nlohmann::json::object();
};

WaterResult water_body_list_op(Scene& s, const nlohmann::json& op);
WaterResult water_body_inspect_op(Scene& s, const nlohmann::json& op);
WaterResult waterline_report_op(Scene& s, const nlohmann::json& op);
WaterResult water_surface_report_op(Scene& s, const nlohmann::json& op);
WaterResult wave_spectrum_report_op(Scene& s, const nlohmann::json& op);
WaterResult foam_coverage_report_op(Scene& s, const nlohmann::json& op);
WaterResult flow_field_report_op(Scene& s, const nlohmann::json& op);
WaterResult current_report_op(Scene& s, const nlohmann::json& op);
WaterResult splash_report_op(Scene& s, const nlohmann::json& op);
WaterResult buoyancy_report_op(Scene& s, const nlohmann::json& op);
WaterResult waterline_contact_report_op(Scene& s, const nlohmann::json& op);
WaterResult shoreline_report_op(Scene& s, const nlohmann::json& op);
WaterResult water_clarity_report_op(Scene& s, const nlohmann::json& op);
WaterResult tide_report_op(Scene& s, const nlohmann::json& op);
WaterResult water_volume_report_op(Scene& s, const nlohmann::json& op);
WaterResult ripple_report_op(Scene& s, const nlohmann::json& op);
WaterResult water_sim_report_op(Scene& s, const nlohmann::json& op);
WaterResult water_audit_op(Scene& s, const nlohmann::json& op);
WaterResult water_gate_op(Scene& s, const nlohmann::json& op);
WaterResult water_body_declare_op(Scene& s, const nlohmann::json& op);
WaterResult water_body_remove_op(Scene& s, const nlohmann::json& op);
WaterResult water_body_copy_op(Scene& s, const nlohmann::json& op);
WaterResult water_surface_generate_op(Scene& s, const nlohmann::json& op);
WaterResult water_level_set_op(Scene& s, const nlohmann::json& op);
WaterResult wave_preset_apply_op(Scene& s, const nlohmann::json& op);
WaterResult flow_field_set_op(Scene& s, const nlohmann::json& op);
WaterResult foam_apply_op(Scene& s, const nlohmann::json& op);
WaterResult splash_emit_op(Scene& s, const nlohmann::json& op);
WaterResult ripple_emit_op(Scene& s, const nlohmann::json& op);
WaterResult tide_set_op(Scene& s, const nlohmann::json& op);
WaterResult waterline_repair_op(Scene& s, const nlohmann::json& op);
WaterResult foam_repair_op(Scene& s, const nlohmann::json& op);
WaterResult flow_repair_op(Scene& s, const nlohmann::json& op);
WaterResult water_calm_op(Scene& s, const nlohmann::json& op);
WaterResult water_sim_step_op(Scene& s, const nlohmann::json& op);
WaterResult water_repair_pass_op(Scene& s, const nlohmann::json& op);

}  // namespace kiln
