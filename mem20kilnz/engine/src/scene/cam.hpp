#pragma once

// v5 slice 11 — manufacture / CAM: the model leaves the screen.
//
// The v4.0 solid kernel already answers "can this solid be made"
// (solid_manufacture_check: watertight, voids, self-intersections,
// sampled wall thickness, overhang). This slice is the printer-facing
// layer an agent needs to actually produce a part on Jesse's printers
// (Playto's robot body parts must fit together):
//
// - Printer profiles (fdm_0.4 / fdm_0.6 / fdm_0.25 / resin) resolved
//   from named parameters: nozzle, layer height, minimum wall, bed
//   size, density, cost. Scene units convert through `unit_mm`
//   (millimetres per scene unit, default 100). Every threshold is a
//   parameter; unknown profiles and out-of-range values refuse by name.
// - Printability as measured evidence per part: manifold defects,
//   wall-thickness distribution (percentiles, thin fraction, thinnest
//   locations), overhang area and worst faces, enclosed voids,
//   minimum feature size vs nozzle, bed fit with margins.
// - Orientation search over the 24 axis-aligned rotations, scored by
//   a stated formula (support volume estimate, overhang fraction,
//   height, base contact), plus lay-flat on the largest planar face.
// - Support planning and generation: grid columns under overhang
//   cells with volume/contact/removal-risk numbers; generated
//   supports are real box-column geometry in a named node, removable.
// - Slicing as data: layer-by-layer cross-section area, perimeter and
//   island count measured from triangle/plane intersections —
//   picture as code for print layers, no slicer GUI.
// - Tolerance fit between mating parts: sampled surface clearance
//   with interpenetration depth, classified interference/tight/good/
//   loose against a declared target, and a repair that scales the
//   adjustable part and re-measures until the clearance lands.
// - Material and time estimates with the model stated in the result
//   (shell + infill volumes, extrusion path length, resin exposure),
//   profile comparison, and a scored audit.
// - Repairs with before/after numbers: wall thickening by normal
//   offset iterated against measured thickness, drain holes drilled
//   through the exact solid boolean, part splitting with capped
//   halves, scale-to-fit, bed nesting (shelf packing, all-or-nothing),
//   and a composite repair pass that names every action and refusal.
//
// Own design, agent-native: Blender has no printer profiles, no
// printability gate, no orientation search, no tolerance-fit
// instrument an agent can call and gate on. No scene layout change:
// supports are ordinary mesh nodes, settings are op parameters.
//
// Read-only: printability_report, printability_gate, overhang_report,
//   wall_thickness_report, void_report, min_feature_report,
//   bed_fit_report, print_orient_search, support_plan,
//   slice_layer_report, slice_preview, bridge_report, tolerance_fit,
//   material_estimate, print_time_estimate, print_compare, cam_audit.
// Mutating: print_orient_apply, print_lay_flat, support_generate,
//   support_remove, wall_thicken, tolerance_repair, print_split,
//   print_scale_to_fit, part_nest, void_drain_hole, cam_repair_pass.

#include <nlohmann/json.hpp>
#include <string>

namespace kiln {

struct Scene;

struct CamResult {
    bool ok = true;
    std::string message;
    nlohmann::json data = nlohmann::json::object();
};

CamResult printability_report_op(const Scene& scene, const nlohmann::json& op);
CamResult printability_gate_op(const Scene& scene, const nlohmann::json& op);
CamResult overhang_report_op(const Scene& scene, const nlohmann::json& op);
CamResult wall_thickness_report_op(const Scene& scene, const nlohmann::json& op);
CamResult void_report_op(const Scene& scene, const nlohmann::json& op);
CamResult min_feature_report_op(const Scene& scene, const nlohmann::json& op);
CamResult bed_fit_report_op(const Scene& scene, const nlohmann::json& op);
CamResult print_orient_search_op(const Scene& scene, const nlohmann::json& op);
CamResult support_plan_op(const Scene& scene, const nlohmann::json& op);
CamResult slice_layer_report_op(const Scene& scene, const nlohmann::json& op);
CamResult slice_preview_op(const Scene& scene, const nlohmann::json& op);
CamResult bridge_report_op(const Scene& scene, const nlohmann::json& op);
CamResult tolerance_fit_op(const Scene& scene, const nlohmann::json& op);
CamResult material_estimate_op(const Scene& scene, const nlohmann::json& op);
CamResult print_time_estimate_op(const Scene& scene, const nlohmann::json& op);
CamResult print_compare_op(const Scene& scene, const nlohmann::json& op);
CamResult cam_audit_op(const Scene& scene, const nlohmann::json& op);

CamResult print_orient_apply_op(Scene& scene, const nlohmann::json& op);
CamResult print_lay_flat_op(Scene& scene, const nlohmann::json& op);
CamResult support_generate_op(Scene& scene, const nlohmann::json& op);
CamResult support_remove_op(Scene& scene, const nlohmann::json& op);
CamResult wall_thicken_op(Scene& scene, const nlohmann::json& op);
CamResult tolerance_repair_op(Scene& scene, const nlohmann::json& op);
CamResult print_split_op(Scene& scene, const nlohmann::json& op);
CamResult print_scale_to_fit_op(Scene& scene, const nlohmann::json& op);
CamResult part_nest_op(Scene& scene, const nlohmann::json& op);
CamResult void_drain_hole_op(Scene& scene, const nlohmann::json& op);
CamResult cam_repair_pass_op(Scene& scene, const nlohmann::json& op);

}  // namespace kiln
