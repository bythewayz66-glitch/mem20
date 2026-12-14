#pragma once

// v5 slice 8 — intent & planning (declare, plan, verify).
//
// Family A (intent_compile, v3.0) compiles a written brief into a
// plan. This slice is the structured counterpart an agent uses when
// it already knows what it wants: it DECLARES the model — parts,
// proportions, materials, style, quality targets — as versioned data
// stored with the scene; Kilnz turns the declaration into an ordered
// op plan with an expected measurement per step and named gaps where
// the declaration is underspecified; and it grades the built model
// against the declaration constraint by constraint, with numbers.
// The critique loop, but against the agent's own stated intent
// instead of a brief it has to re-read.
//
// Style fingerprinting is the cast-consistency instrument: a named
// vector (palette centroid/spread, finish means, aspect ratios, part
// and detail density) measured from the live scene, comparable
// between models and matchable onto a scene with before/after
// numbers, so a set of creatures can share one look measurably.
//
// Own design, agent-native: Blender has no declared-intent store, no
// plan derived from constraints with expected measurements, no
// per-constraint conformance grade against a declaration, and no
// style vector. Every op measures with a named formula, mutating ops
// report before/after, unsupported inputs refuse by name.
//
// Read-only: intent_inspect, intent_list, intent_history,
//   intent_validate, plan_inspect, plan_next, plan_coverage,
//   intent_check, intent_diff, intent_gate, intent_score,
//   proportion_report, style_fingerprint, style_compare,
//   intent_material_report, intent_part_report,
//   intent_quality_report, intent_audit.
// Mutating: intent_declare, intent_remove, intent_amend,
//   plan_build, proportion_target_set, proportion_correct,
//   style_match, style_capture, intent_repair_pass,
//   intent_preset_apply.

#include <nlohmann/json.hpp>
#include <string>
#include <vector>

namespace kiln {

struct Scene;

/// One declared intent: the agent's structured statement of what the
/// model should be. Sections are stored as validated JSON (parts,
/// proportions, materials, style, quality) so the schema can grow
/// without a parallel codec; every write path validates before
/// storing, and load drops an entry that fails validation, never
/// silently repairs it. `version` bumps on every amend/target-set/
/// capture; `history` records what changed per version. `plan` is
/// the last plan_build output (steps + gaps), empty until built.
struct DeclaredIntent {
    std::string name;
    std::string subject;
    int version = 1;
    nlohmann::json parts = nlohmann::json::array();
    nlohmann::json proportions = nlohmann::json::array();
    nlohmann::json materials = nlohmann::json::array();
    nlohmann::json style = nlohmann::json::object();
    nlohmann::json quality = nlohmann::json::object();
    nlohmann::json plan = nlohmann::json::object();
    nlohmann::json history = nlohmann::json::array();
};

struct DeclaredResult {
    bool ok = true;
    std::string message;
    nlohmann::json data;
};

nlohmann::json declared_intents_to_json(
    const std::vector<DeclaredIntent>& intents);
void declared_intents_from_json(const nlohmann::json& j,
                                std::vector<DeclaredIntent>& intents);

DeclaredResult intent_declare_op(Scene& s, const nlohmann::json& op);
DeclaredResult intent_inspect_op(Scene& s, const nlohmann::json& op);
DeclaredResult intent_list_op(Scene& s, const nlohmann::json& op);
DeclaredResult intent_remove_op(Scene& s, const nlohmann::json& op);
DeclaredResult intent_history_op(Scene& s, const nlohmann::json& op);
DeclaredResult intent_validate_op(Scene& s, const nlohmann::json& op);
DeclaredResult intent_amend_op(Scene& s, const nlohmann::json& op);
DeclaredResult plan_build_op(Scene& s, const nlohmann::json& op);
DeclaredResult plan_inspect_op(Scene& s, const nlohmann::json& op);
DeclaredResult plan_next_op(Scene& s, const nlohmann::json& op);
DeclaredResult plan_coverage_op(Scene& s, const nlohmann::json& op);
DeclaredResult intent_check_op(Scene& s, const nlohmann::json& op);
DeclaredResult intent_diff_op(Scene& s, const nlohmann::json& op);
DeclaredResult intent_gate_op(Scene& s, const nlohmann::json& op);
DeclaredResult intent_score_op(Scene& s, const nlohmann::json& op);
DeclaredResult proportion_target_set_op(Scene& s, const nlohmann::json& op);
DeclaredResult proportion_report_op(Scene& s, const nlohmann::json& op);
DeclaredResult proportion_correct_op(Scene& s, const nlohmann::json& op);
DeclaredResult style_fingerprint_op(Scene& s, const nlohmann::json& op);
DeclaredResult style_compare_op(Scene& s, const nlohmann::json& op);
DeclaredResult style_match_op(Scene& s, const nlohmann::json& op);
DeclaredResult style_capture_op(Scene& s, const nlohmann::json& op);
DeclaredResult intent_material_report_op(Scene& s, const nlohmann::json& op);
DeclaredResult intent_part_report_op(Scene& s, const nlohmann::json& op);
DeclaredResult intent_quality_report_op(Scene& s, const nlohmann::json& op);
DeclaredResult intent_repair_pass_op(Scene& s, const nlohmann::json& op);
DeclaredResult intent_preset_apply_op(Scene& s, const nlohmann::json& op);
DeclaredResult intent_audit_op(Scene& s, const nlohmann::json& op);

}  // namespace kiln
