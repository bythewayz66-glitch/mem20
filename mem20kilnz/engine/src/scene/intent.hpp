#pragma once

// Family A — Intent compilation (P13 slice 1, v3.0).
//
// A deterministic, rule-based intent compiler over a documented grammar.
// It turns a written brief into a typed op plan, scores the built asset
// against the brief clause by clause, and records every assumption it
// makes where the brief was silent.
//
// What this is NOT: it does not understand free-form English the way a
// language model would. There is no neural model in this engine and no
// GPU on this host; the grammar below (shapes, sizes, colours, finishes,
// counts, placement, styles, negatives) is the whole language it speaks.
// A word outside that grammar is reported as unmapped and becomes a
// blocking question (intent_clarify) instead of being guessed at. The
// limits are part of the design and are stated in docs/RPC.md, not
// hidden — a compiler that silently invents geometry is exactly the
// failure mode Family A exists to prevent.
//
// The parsed spec, the plan, the conformance suite and the style lock
// live in Scene::intent and are serialized in scene JSON, so save/load,
// undo and the journal round-trip them like every other scene state.

#include <nlohmann/json.hpp>
#include <string>
#include <vector>

namespace kiln {

struct Scene;

/// Intent state carried by a scene: the current brief and everything
/// compiled from it. Stored as JSON so scene_to_json / scene_from_json
/// round-trip it without a parallel field-by-field codec.
struct IntentState {
    bool has_spec = false;
    bool has_plan = false;
    bool has_suite = false;
    bool has_style = false;
    std::string brief;
    /// Parsed spec: clauses, assumptions, questions, unmapped words,
    /// completeness, ground flag. See intent_parse_brief.
    nlohmann::json spec = nlohmann::json::object();
    /// Op plan: {"steps": [op dicts the engine can run], ...}.
    nlohmann::json plan = nlohmann::json::object();
    /// Conformance suite: {"checks": [...]}.
    nlohmann::json suite = nlohmann::json::object();
    /// Style lock signature: {"name", "palette", "roughness", "metallic",
    /// "banned"}.
    nlohmann::json style = nlohmann::json::object();
};

nlohmann::json intent_state_to_json(const IntentState& st);
void intent_state_from_json(const nlohmann::json& j, IntentState& st);
/// Compact summary for describe_scene: brief, clause count, plan steps,
/// suite checks, style lock name. Empty object when nothing is stored.
nlohmann::json intent_describe_state(const IntentState& st);

/// Result of one intent op: ok/message plus structured data. ops.cpp
/// converts this into an OpResult; the intent module never touches the
/// dispatcher, so it cannot create an op-surface drift on its own.
struct IntentResult {
    bool ok = true;
    std::string message;
    nlohmann::json data = nlohmann::json::object();
};

/// Parse a brief into a spec (clauses, assumptions, questions, unmapped
/// words, completeness). Never fails on content: an empty or unbuildable
/// brief parses to a spec with no object clauses and the reason recorded
/// in its questions. Callers that need a buildable spec check that.
nlohmann::json intent_parse_brief(const std::string& brief);
/// Build the executable op plan for a parsed spec. `scene` supplies
/// unique_name so planned names never collide with existing nodes.
nlohmann::json intent_plan_from_spec(const Scene& scene, const nlohmann::json& spec);
/// Conformance checks derived from a spec's clauses and its plan (the
/// plan carries the expected values: size, colour, placement). When a
/// style lock is active, one style check per mesh material is added.
nlohmann::json intent_checks_from_spec(const Scene& scene, const nlohmann::json& spec,
                                       const nlohmann::json& plan,
                                       const nlohmann::json& style);
/// Evaluate checks against the live scene. `journal` is the Document op
/// journal (each entry: {"op": {...}, "ok": bool, ...}) — the provenance
/// record of which planned ops actually ran.
nlohmann::json intent_evaluate_checks(const Scene& scene,
                                      const std::vector<nlohmann::json>& journal,
                                      const nlohmann::json& checks);

/// The P13 ops. `scene` is the live scene; ops that store state
/// (compile, multimodal, to_tests, style_lock) write Scene::intent and
/// are the only ones that mutate. All others are read-only.
IntentResult intent_compile_op(Scene& scene, const nlohmann::json& op);
IntentResult intent_clarify_op(Scene& scene, const nlohmann::json& op);
IntentResult intent_conformance_op(Scene& scene, const nlohmann::json& op,
                                   const std::vector<nlohmann::json>& journal);
IntentResult intent_deviate_op(Scene& scene, const nlohmann::json& op,
                               const std::vector<nlohmann::json>& journal);
IntentResult intent_infer_params_op(Scene& scene, const nlohmann::json& op);
IntentResult intent_negatives_op(Scene& scene, const nlohmann::json& op,
                                 const std::vector<nlohmann::json>& journal);
IntentResult intent_multimodal_op(Scene& scene, const nlohmann::json& op);
IntentResult intent_spec_diff_op(Scene& scene, const nlohmann::json& op);
IntentResult intent_to_tests_op(Scene& scene, const nlohmann::json& op);
IntentResult intent_from_doc_op(Scene& scene, const nlohmann::json& op);
IntentResult intent_completeness_op(Scene& scene, const nlohmann::json& op);
IntentResult intent_assumptions_op(Scene& scene, const nlohmann::json& op);
IntentResult intent_decompose_op(Scene& scene, const nlohmann::json& op);
IntentResult intent_expand_set_op(Scene& scene, const nlohmann::json& op);
IntentResult intent_ambiguity_op(Scene& scene, const nlohmann::json& op);
IntentResult intent_style_lock_op(Scene& scene, const nlohmann::json& op);

/// The P13 registry ops (read-only; they read the generated table).
IntentResult p13_list_op(const nlohmann::json& op);
IntentResult p13_status_op();

}  // namespace kiln
