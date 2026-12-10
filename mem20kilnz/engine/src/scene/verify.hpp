#pragma once

// Family B — Self-verification (P13 slice 2, v3.0).
//
// The capability Blender structurally cannot have: seeing its own output.
// Every op here measures something about the live scene — a render, a
// silhouette, a topology census, a material table — and reports the
// measurement with its verdict, instead of asking the agent to believe
// a claim. A score is always a named formula over measured numbers,
// never a vibe.
//
// What this is NOT, stated the same way Family A states its limits:
//
// - There is no vision model in this engine. `verify_render_critique`
//   scores a render with measured pixel statistics (exposure, framing,
//   silhouette) and applies corrections from a fixed, named list — it
//   does not "see" the render the way a vision-language model would.
//   The critique is rule-based over rendered pixels; the limit is in
//   docs/RPC.md, not hidden.
// - There is no learned proportion model. `verify_proportion` scores
//   against a documented reference-ratio table (humanoid rig ratios,
//   brief-stated proportions, degenerate-aspect checks), not against
//   anything learned from data.
// - Confidence (`verify_confidence`, `verify_uncertainty`) is a
//   weighted aggregate of the measured checks with documented weights,
//   not a calibrated machine-learning confidence. It says how much the
//   measurements agree, and names the weakest check.
// - The silhouette is the projected coverage mask of the meshes
//   (rasterised from the same camera math as the preview renderer),
//   because the preview bakes a gradient backdrop and a ground grid
//   and carries no alpha channel to read a silhouette from. The mask
//   is the asset's alpha channel, computed rather than read.
//
// All verify ops are read-only except `verify_render_critique`, which
// applies its corrections to the live scene (it is the only mutating
// verify op, and it pushes undo like any other mutating op), and
// `verify_evidence` / `verify_contact_sheet`, which write files but
// change nothing in the scene.

#include <nlohmann/json.hpp>
#include <string>
#include <vector>

namespace kiln {

struct Scene;
struct Document;

/// Result of one verify op: ok/message plus structured data. ops.cpp
/// converts this into an OpResult; the verify module never touches the
/// dispatcher, so it cannot create an op-surface drift on its own.
struct VerifyResult {
    bool ok = true;
    std::string message;
    nlohmann::json data = nlohmann::json::object();
};

// B01 — render, score, correct, repeat to convergence (mutating).
VerifyResult verify_render_critique_op(Scene& scene, const nlohmann::json& op);
// B02 — silhouette readability from the projected coverage mask.
VerifyResult verify_silhouette_op(const Scene& scene, const nlohmann::json& op);
// B03 — proportion plausibility against the reference-ratio table.
VerifyResult verify_proportion_op(const Scene& scene, const nlohmann::json& op);
// B04 — does the render match the words (render + intent conformance).
// The colour half compares channel dominance, not absolute sRGB:
// a render shades its pixels and the preview adds a grey ambient
// wash, so a red cube is far from its flat albedo in absolute
// terms but stays red-dominant on every face.
VerifyResult verify_conform_op(Scene& scene, const nlohmann::json& op,
                               const std::vector<nlohmann::json>& journal);
// B05 — critique across front / side / three-quarter / top.
VerifyResult verify_multi_view_op(Scene& scene, const nlohmann::json& op);
// B06 — topology defect census.
VerifyResult verify_topology_health_op(const Scene& scene, const nlohmann::json& op);
// B07 — ordered fix-op list for the detected defects.
VerifyResult verify_repair_plan_op(const Scene& scene, const nlohmann::json& op);
// B08 — stress the asset and report what broke.
VerifyResult verify_adversarial_op(const Scene& scene, const nlohmann::json& op);
// B09 — calibrated per-asset confidence with reasons.
VerifyResult verify_confidence_op(Scene& scene, const nlohmann::json& op);
// B10 — surface the uncertainty honestly.
VerifyResult verify_uncertainty_op(Scene& scene, const nlohmann::json& op);
// B11 — detect ops the agent claimed but did not apply.
VerifyResult verify_hallucination_guard_op(const Scene& scene, const nlohmann::json& op,
                                           const std::vector<nlohmann::json>& journal);
// B12 — stop iterating on measured improvement, not a guess.
VerifyResult verify_convergence_op(const nlohmann::json& op);
// B13 — multi-angle sheet for one-shot review (writes a PNG).
VerifyResult verify_contact_sheet_op(Scene& scene, const nlohmann::json& op);
// B14 — judge PBR plausibility from parameters and renders.
VerifyResult verify_material_critique_op(Scene& scene, const nlohmann::json& op);
// B15 — classify render failures by class, not by vibe.
VerifyResult verify_render_classify_op(Scene& scene, const nlohmann::json& op);
// B16 — author the pass/fail oracle for a new asset type.
VerifyResult verify_oracle_synth_op(const nlohmann::json& op);
// B17 — bundle renders, metrics, spec and op journal per asset (writes files).
VerifyResult verify_evidence_op(Scene& scene, const nlohmann::json& op,
                                const std::vector<nlohmann::json>& journal);
// B18 — detect unintended geometry change between builds.
VerifyResult verify_self_diff_op(const Scene& scene, const nlohmann::json& op);
// B19 — block a change that degrades a known-good asset.
VerifyResult verify_regression_gate_op(const Scene& scene, const nlohmann::json& op);
// B20 — execute a compiled conformance suite and report.
VerifyResult verify_spec_oracle_run_op(Scene& scene, const nlohmann::json& op,
                                      const std::vector<nlohmann::json>& journal);

}  // namespace kiln
