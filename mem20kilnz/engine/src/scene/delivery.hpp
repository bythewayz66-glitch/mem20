#pragma once

// v6 slice 10 — last mile: asset delivery & accessibility.
//
// Gap audit (recorded in TODO.md): every prior family judges
// making the model; none judges SHIPPING it — whether the
// package fits a declared platform budget, whether its
// manifest/checksum still matches, whether license and
// attribution obligations are met, whether names survive
// filesystems and engines, whether scale matches the declared
// real-world reference, and whether a person who cannot see
// the render (or cannot distinguish its colours, or is
// photosensitive) can still use the asset: alt-text coverage,
// colour-vision confusability, material contrast, motion
// flash rate. Blender carries none of these instruments.
//
// Model honesty: sizes are a stated byte model over measured
// counts (vertices, triangles, actual texture bytes when
// present else width*height*4), not a written file. Colour
// vision uses a stated deuteranopia simulation matrix;
// contrast is the WCAG relative-luminance ratio of material
// albedo vs the declared background. Motion safety counts
// direction reversals per second in clip tracks as a flash
// proxy — it is not a photosensitivity certification.
// Licences are a stated SPDX subset with stated attribution
// rules. Alt text generated here is assembled from measured
// node facts (name, type, triangle count, material, size),
// never invented description. Unknown platforms, licences,
// budgets, nodes and materials refuse by name.
//
// Scene layout changed (delivery state), serialized in scene
// JSON; deploy needs a clean rebuild.
//
// Read-only: delivery_profile_list, delivery_profile_inspect,
//   delivery_size_report, delivery_budget_report,
//   delivery_platform_fit_report, delivery_manifest_report,
//   delivery_dependency_report, delivery_license_report,
//   delivery_attribution_report, delivery_checksum_report,
//   delivery_readiness_report, delivery_audit, delivery_gate,
//   accessibility_report, alt_text_coverage_report,
//   alt_text_inspect, color_vision_report,
//   material_contrast_report, motion_safety_report,
//   naming_convention_report, name_charset_report,
//   scale_plausibility_report, unit_consistency_report,
//   accessibility_gate.
// Mutating: delivery_profile_declare, delivery_profile_remove,
//   delivery_profile_copy, delivery_budget_set,
//   delivery_platform_set, license_declare, attribution_add,
//   attribution_remove, alt_text_set, alt_text_clear,
//   alt_text_generate, alt_text_generate_all, naming_repair,
//   scale_normalize, color_vision_repair,
//   material_contrast_repair, motion_safety_repair,
//   delivery_manifest_pin, accessibility_repair_pass,
//   delivery_repair_pass.

#include <nlohmann/json.hpp>
#include <map>
#include <string>
#include <vector>

namespace kiln {

struct Scene;

struct DeliveryProfile {
    std::string name;
    std::string platform = "web";
    double max_triangles = 0;
    double max_texture_bytes = 0;
    double max_total_bytes = 0;
    double max_materials = 0;
    double background[3] = {1, 1, 1};
    double reference_height = 0;  // declared real-world metres, 0=unset
    std::string unit = "m";
};

struct Attribution {
    std::string holder;
    std::string work;
    std::string license;
};

struct ManifestPin {
    std::string name;
    std::string checksum;
    double triangles = 0;
    double total_bytes = 0;
    long tick = 0;
};

struct DeliveryState {
    std::vector<DeliveryProfile> profiles;
    std::string license;        // SPDX id from the stated subset
    std::string license_holder;
    std::vector<Attribution> attributions;
    std::map<std::string, std::string> alt_text;        // node -> text
    std::map<std::string, std::string> alt_source;      // declared|generated
    std::vector<ManifestPin> pins;
    long tick = 0;
};

nlohmann::json delivery_to_json(const DeliveryState& st);
void delivery_from_json(const nlohmann::json& j, DeliveryState& st);

struct DeliveryResult {
    bool ok = true;
    std::string message;
    nlohmann::json data = nlohmann::json::object();
};

DeliveryResult delivery_profile_list_op(Scene& s, const nlohmann::json& op);
DeliveryResult delivery_profile_inspect_op(Scene& s, const nlohmann::json& op);
DeliveryResult delivery_size_report_op(Scene& s, const nlohmann::json& op);
DeliveryResult delivery_budget_report_op(Scene& s, const nlohmann::json& op);
DeliveryResult delivery_platform_fit_report_op(Scene& s, const nlohmann::json& op);
DeliveryResult delivery_manifest_report_op(Scene& s, const nlohmann::json& op);
DeliveryResult delivery_dependency_report_op(Scene& s, const nlohmann::json& op);
DeliveryResult delivery_license_report_op(Scene& s, const nlohmann::json& op);
DeliveryResult delivery_attribution_report_op(Scene& s, const nlohmann::json& op);
DeliveryResult delivery_checksum_report_op(Scene& s, const nlohmann::json& op);
DeliveryResult delivery_readiness_report_op(Scene& s, const nlohmann::json& op);
DeliveryResult delivery_audit_op(Scene& s, const nlohmann::json& op);
DeliveryResult delivery_gate_op(Scene& s, const nlohmann::json& op);
DeliveryResult accessibility_report_op(Scene& s, const nlohmann::json& op);
DeliveryResult alt_text_coverage_report_op(Scene& s, const nlohmann::json& op);
DeliveryResult alt_text_inspect_op(Scene& s, const nlohmann::json& op);
DeliveryResult color_vision_report_op(Scene& s, const nlohmann::json& op);
DeliveryResult material_contrast_report_op(Scene& s, const nlohmann::json& op);
DeliveryResult motion_safety_report_op(Scene& s, const nlohmann::json& op);
DeliveryResult naming_convention_report_op(Scene& s, const nlohmann::json& op);
DeliveryResult name_charset_report_op(Scene& s, const nlohmann::json& op);
DeliveryResult scale_plausibility_report_op(Scene& s, const nlohmann::json& op);
DeliveryResult unit_consistency_report_op(Scene& s, const nlohmann::json& op);
DeliveryResult accessibility_gate_op(Scene& s, const nlohmann::json& op);
DeliveryResult delivery_profile_declare_op(Scene& s, const nlohmann::json& op);
DeliveryResult delivery_profile_remove_op(Scene& s, const nlohmann::json& op);
DeliveryResult delivery_profile_copy_op(Scene& s, const nlohmann::json& op);
DeliveryResult delivery_budget_set_op(Scene& s, const nlohmann::json& op);
DeliveryResult delivery_platform_set_op(Scene& s, const nlohmann::json& op);
DeliveryResult license_declare_op(Scene& s, const nlohmann::json& op);
DeliveryResult attribution_add_op(Scene& s, const nlohmann::json& op);
DeliveryResult attribution_remove_op(Scene& s, const nlohmann::json& op);
DeliveryResult alt_text_set_op(Scene& s, const nlohmann::json& op);
DeliveryResult alt_text_clear_op(Scene& s, const nlohmann::json& op);
DeliveryResult alt_text_generate_op(Scene& s, const nlohmann::json& op);
DeliveryResult alt_text_generate_all_op(Scene& s, const nlohmann::json& op);
DeliveryResult naming_repair_op(Scene& s, const nlohmann::json& op);
DeliveryResult scale_normalize_op(Scene& s, const nlohmann::json& op);
DeliveryResult color_vision_repair_op(Scene& s, const nlohmann::json& op);
DeliveryResult material_contrast_repair_op(Scene& s, const nlohmann::json& op);
DeliveryResult motion_safety_repair_op(Scene& s, const nlohmann::json& op);
DeliveryResult delivery_manifest_pin_op(Scene& s, const nlohmann::json& op);
DeliveryResult accessibility_repair_pass_op(Scene& s, const nlohmann::json& op);
DeliveryResult delivery_repair_pass_op(Scene& s, const nlohmann::json& op);

}  // namespace kiln
