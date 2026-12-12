#pragma once

// v4.5 slice 8 — beauty (Jesse swapped it ahead of Stripe Dec 11
// 2026: "no marketplace for models that aren't beautiful yet").
//
// The principle (kilnz-beauty-v5-planning.md): the product is
// repeatable, verifiable, shippable assets; beauty work is encoding
// design taste into Kilnz so the fleet produces it without a human
// or LLM hand-crafting in the loop. The method is the axolotl loop
// in miniature: reference turnaround set -> texture reference ->
// measured observations document -> sculpt -> small named
// iterations -> side-by-side verdict. These six ops encode that
// method as measurements an agent can act on:
//
//   beauty_critique       render/measure vs reference + brief ->
//                         named defect list with suggested ops,
//                         structured record in provenance
//   beauty_form           proportion/silhouette analysis: cross-
//                         section profiles, ratio report vs target
//                         observations, asymmetry, detail density,
//                         sharp-edge (bevel-readiness) census
//   beauty_wear           procedural wear driven by geometry
//                         (convex-edge curvature, cavity/AO proxy,
//                         scratches) into base-colour, metallic-
//                         roughness, normal and occlusion maps
//   beauty_finish_texture neural-as-clay finishing: any input
//                         texture (or a gen_neural_generate output)
//                         -> seamless tiling, palette harmonisation,
//                         denoise, resize, with before/after metrics
//   beauty_present        turntable / contact sheet under a fixed
//                         lighting rig, deterministic
//   beauty_compare        side-by-side verdict: two images (or two
//                         critique records) measured against each
//                         other and, when given, a reference
//
// No fake scores: every metric is a named formula over measured
// numbers, stated in the result data. There is no vision model in
// this engine; silhouette IoU is a rasterised coverage mask against
// a segmented reference PNG, colour distance is a histogram over
// surface colours vs reference pixels, proportions are ratios of
// measured extents vs the brief's stated observations. The limits
// are in docs/RPC.md, not hidden.
//
// Records: critique/wear/finish/present/compare append a structured
// record to ProvenanceState::beauty_records (serialized in scene
// JSON, embedded on GLB export), so an iteration history survives
// save/load and ships with the asset. beauty_form is read-only;
// beauty_present/beauty_compare write files and a record (mutating
// only when "store" is not false); beauty_critique mutates only
// when it stores its record ("store": false makes it read-only).

#include <nlohmann/json.hpp>
#include <string>

namespace kiln {

struct Scene;

/// Result of one beauty op: ok/message plus structured data.
/// ops.cpp converts this into an OpResult; the beauty module never
/// touches the dispatcher, so it cannot create op-surface drift.
struct BeautyResult {
    bool ok = true;
    std::string message;
    nlohmann::json data = nlohmann::json::object();
};

// Measure the scene against a brief/reference; named defects out.
BeautyResult beauty_critique_op(Scene& scene, const nlohmann::json& op);
// Proportion/silhouette analysis an agent can act on. Read-only.
BeautyResult beauty_form_op(const Scene& scene, const nlohmann::json& op);
// Geometry-driven procedural wear into PBR maps. Mutating.
BeautyResult beauty_wear_op(Scene& scene, const nlohmann::json& op);
// Finishing pass for any texture, incl. neural output. Mutating.
BeautyResult beauty_finish_texture_op(Scene& scene, const nlohmann::json& op);
// Turntable/contact sheet under a fixed rig. Writes a PNG.
BeautyResult beauty_present_op(Scene& scene, const nlohmann::json& op);
// Side-by-side verdict over images and/or critique records.
BeautyResult beauty_compare_op(Scene& scene, const nlohmann::json& op);

}  // namespace kiln
