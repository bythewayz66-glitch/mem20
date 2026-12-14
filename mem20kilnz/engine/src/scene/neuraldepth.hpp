#pragma once

// v5 slice 13 — neural depth: generation under agent control.
//
// v4.5 gave Kilnz a real CPU diffusion backend (gen_neural_generate,
// LCM_Dreamshaper_v7, hash-verified weights, named refusals). This
// slice is everything around it that an agent needs to DIRECT and
// JUDGE generation instead of prompting and hoping:
//
// - Structured briefs (palette, pattern kind, detail scale, contrast,
//   saturation, tileability, subject, style) stored in scene state,
//   compiled deterministically to a prompt, and measured against the
//   produced image: palette distance/coverage, pattern periodicity by
//   autocorrelation, detail scale by gradient-octave energy, seam
//   tileability, contrast/saturation deviation. Conformance is a
//   number with named component failures, not a vibe.
// - Variation sets: N seeds generated through the real backend,
//   scored against the brief, ranked with numbers; the ranking logic
//   itself runs on any candidate images, so it is testable without
//   weights. Selection is recorded in provenance.
// - Style transfer measured: statistical colour transfer (Reinhard
//   mean/std + palette blend) labelled as exactly that, or neural
//   regeneration through the backend; either way content preservation
//   is scored by luminance-edge correlation before/after. The backend
//   is text-to-image only — there is no img2img or inpainting model,
//   and ops that would need one refuse by name in neural mode rather
//   than dressing classical image processing as inference.
// - Inpaint repair is classical harmonic diffusion fill, labelled
//   classical, with defect metrics before/after. Seam repair and
//   brief grading are measured image repairs with the same honesty.
// - Provenance: every output record carries model, revision, seed,
//   prompt, brief, conformance and the output SHA-256; lookup,
//   reproducibility check (record completeness + live file hash) and
//   audit read it back. neural_gate refuses an asset that fails
//   conformance/defect/provenance thresholds, by name — a generated
//   asset is never silently shipped.
//
// No fake generation: neural_texture_direct and neural_variation_set
// call gen_neural_generate_op and propagate its named refusals
// (backend not built, weights missing/mismatched, memory floor)
// unchanged. Measurement/scoring/gate ops work on any PNG, synthetic
// or generated, so the judgement layer is fully testable offline.
//
// State: briefs, variation sets and gate verdicts live in
// GenPipeState JSON (neural_briefs / neural_sets / neural_gates),
// serialized with the scene like the rest of Family L. Adding those
// fields changed GenPipeState layout: clean rebuild on deploy.
//
// Read-only: neural_brief_inspect, neural_brief_list,
//   neural_prompt_compile, neural_seed_plan,
//   neural_conformance_report, neural_palette_report,
//   neural_pattern_report, neural_detail_scale_report,
//   neural_defect_report, neural_style_score, neural_variation_rank,
//   neural_variation_compare, generation_provenance,
//   neural_repro_check, neural_gate, neural_audit.
// Mutating: neural_brief_create, neural_brief_remove,
//   neural_texture_direct, neural_style_transfer_measured,
//   neural_variation_set, neural_variation_select,
//   neural_inpaint_repair, neural_texture_grade, neural_seam_repair,
//   neural_provenance_record, neural_gate_record, neural_repair_pass.

#include <nlohmann/json.hpp>
#include <string>

namespace kiln {

struct Scene;

struct NeuralDepthResult {
    bool ok = true;
    std::string message;
    nlohmann::json data = nlohmann::json::object();
};

NeuralDepthResult neural_brief_inspect_op(const Scene& scene, const nlohmann::json& op);
NeuralDepthResult neural_brief_list_op(const Scene& scene, const nlohmann::json& op);
NeuralDepthResult neural_prompt_compile_op(const Scene& scene, const nlohmann::json& op);
NeuralDepthResult neural_seed_plan_op(const Scene& scene, const nlohmann::json& op);
NeuralDepthResult neural_conformance_report_op(const Scene& scene, const nlohmann::json& op);
NeuralDepthResult neural_palette_report_op(const Scene& scene, const nlohmann::json& op);
NeuralDepthResult neural_pattern_report_op(const Scene& scene, const nlohmann::json& op);
NeuralDepthResult neural_detail_scale_report_op(const Scene& scene, const nlohmann::json& op);
NeuralDepthResult neural_defect_report_op(const Scene& scene, const nlohmann::json& op);
NeuralDepthResult neural_style_score_op(const Scene& scene, const nlohmann::json& op);
NeuralDepthResult neural_variation_rank_op(const Scene& scene, const nlohmann::json& op);
NeuralDepthResult neural_variation_compare_op(const Scene& scene, const nlohmann::json& op);
NeuralDepthResult generation_provenance_op(const Scene& scene, const nlohmann::json& op);
NeuralDepthResult neural_repro_check_op(const Scene& scene, const nlohmann::json& op);
NeuralDepthResult neural_gate_op(const Scene& scene, const nlohmann::json& op);
NeuralDepthResult neural_audit_op(const Scene& scene, const nlohmann::json& op);

NeuralDepthResult neural_brief_create_op(Scene& scene, const nlohmann::json& op);
NeuralDepthResult neural_brief_remove_op(Scene& scene, const nlohmann::json& op);
NeuralDepthResult neural_texture_direct_op(Scene& scene, const nlohmann::json& op);
NeuralDepthResult neural_style_transfer_measured_op(Scene& scene, const nlohmann::json& op);
NeuralDepthResult neural_variation_set_op(Scene& scene, const nlohmann::json& op);
NeuralDepthResult neural_variation_select_op(Scene& scene, const nlohmann::json& op);
NeuralDepthResult neural_inpaint_repair_op(Scene& scene, const nlohmann::json& op);
NeuralDepthResult neural_texture_grade_op(Scene& scene, const nlohmann::json& op);
NeuralDepthResult neural_seam_repair_op(Scene& scene, const nlohmann::json& op);
NeuralDepthResult neural_provenance_record_op(Scene& scene, const nlohmann::json& op);
NeuralDepthResult neural_gate_record_op(Scene& scene, const nlohmann::json& op);
NeuralDepthResult neural_repair_pass_op(Scene& scene, const nlohmann::json& op);

}  // namespace kiln
