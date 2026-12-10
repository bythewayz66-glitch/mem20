#pragma once

// Family E — Generation strategy (P13 slice 5, v3.0).
//
// Search and portfolio thinking that no node graph does: seed search
// with render critique as fitness, populations, novelty, quarantine,
// budget-first generation, design families, style transfer, set
// coherence, diversity, coverage, gap-driven generation, prompt
// clustering, retry strategy, prompt learning, category templates,
// negative prompting, weight schedules, curricula, reference locks
// and batch scoring.
//
// What this is NOT, stated the same way Families A–D state their
// limits:
//
// - There is no neural model in this engine and no GPU on this
//   host. A "generation" here is a deterministic, seeded variation
//   of the Family A intent plan: the brief compiles to a plan, and a
//   seed jitters that plan's parameters (size +/-5%, translation
//   +/-0.1, albedo +/-0.05, sphere/cylinder segments from
//   {12, 24, 32, 48}) through a splitmix64 stream, so the same seed
//   always builds the same candidate. Nothing is learned from data
//   and nothing is invented outside the brief's grammar.
// - Fitness is a named, weighted formula over measured components,
//   never a vibe: render critique is literally Family B's
//   verify_render_critique score (0.5 exposure + 0.5 silhouette,
//   measured on the candidate), conformance is Family A's
//   intent_evaluate_checks overall against the unjittered spec,
//   budget is 1 inside max_tris and falls linearly past it,
//   novelty is the minimum normalized feature distance to any other
//   candidate in the population, style is 1 minus the normalized
//   deviation from a locked reference. Every component is reported
//   separately, so a caller can see what a fitness is made of.
//   Default weights are critique 0.5, conformance 0.3, budget 0.2,
//   renormalized over the components that apply (budget applies
//   only when max_tris is given; novelty only inside a population;
//   style only when a reference lock is active and asked for).
// - Candidates are built on fresh Documents (empty scenes), never
//   on the live scene, so a search cannot disturb what the agent
//   already built. Only an explicit apply/materialize step writes
//   the winning plan to the live scene, atomically: the inner steps
//   run journal-silent and collapse into the wrapper's single undo
//   entry, the same pattern Family D's transaction uses. A failed
//   apply restores the scene snapshot and reports the failing step.
// - Quarantine is a record, not a trash can: a quarantined
//   candidate keeps its full plan, so gen_quarantine restore can
//   rebuild it. A failure that is quarantined is never silently
//   retried — the record names the cause, and gen_retry_strategy
//   picks a different strategy from the one that failed.
// - Style is material parameters only (palette, roughness,
//   metallic, emission): gen_style_transfer and gen_set_coherence
//   move numbers between materials, they do not reshape geometry
//   to look like the donor. That limit is in docs/RPC.md, not
//   hidden.
// - Prompt learning (E14) is a fixed rewrite table over recorded
//   failure causes, not a language model: a cause it does not
//   recognise is reported unhandled with no rewrite, never guessed.
//
// Read-only split: a gen op is read-only unless it stores state in
// Scene::gen or writes meshes/materials to the live scene.
// Read-only: gen_seed_search (without apply or quarantine_below),
// gen_budget_first (without apply or quarantine_below), gen_novelty,
// gen_diversity (report), gen_coverage (without a plan name),
// gen_cluster_prompts, gen_category_templates (list/get/
// instantiate), gen_weight_schedule (get/list/apply),
// gen_curriculum (next), gen_reference_lock (status/check),
// gen_batch_scoring, gen_quarantine (list). Everything else stores
// state or mutates and pushes undo like any other mutating op. A
// storing op that fails writes nothing, so its undo entry is popped
// by the dispatcher.

#include <nlohmann/json.hpp>
#include <string>
#include <vector>

namespace kiln {

struct Scene;
struct Document;

/// Generation state, stored on the Scene like IntentState,
/// ProvenanceState and ProtocolState: serialized in scene JSON so
/// save/load, undo and the journal round-trip it. Everything is
/// JSON, like ProtocolState, so there is exactly one codec.
struct GenState {
    /// Populations: name -> {"brief", "seeds", "candidates": [...],
    /// "best_seed", "kept": [...], "quarantined": [...]}. A
    /// candidate record carries its seed, fitness components,
    /// triangles, volume, mesh names, feature vector, full jittered
    /// plan and status ("kept" / "rejected" / "quarantined") with
    /// the reason.
    nlohmann::json populations = nlohmann::json::object();
    /// Quarantined entries: [{"id", "kind", "brief", "seed",
    /// "reason", "fitness", "plan", "meshes", "stats"}]. "kind" is
    /// "build_failure", "below_threshold" or "duplicate".
    nlohmann::json quarantine = nlohmann::json::array();
    /// Category templates: category -> {"brief", "params"}. The
    /// built-ins are compiled in (see gen_builtin_templates);
    /// user templates added by gen_category_templates live here.
    nlohmann::json templates = nlohmann::json::object();
    /// Reference lock: {"mesh", "style": {palette, roughness,
    /// metallic, proportions, triangles, volume}, "active"}.
    /// Empty object when no lock was ever set.
    nlohmann::json reference = nlohmann::json::object();
    /// Weight schedules: name -> {"steps": [{"generation",
    /// "weights": {component: weight}}]}.
    nlohmann::json schedules = nlohmann::json::object();
    /// Retry records: [{"brief", "failure", "strategy", "params",
    /// "reason"}].
    nlohmann::json retry_log = nlohmann::json::array();
    /// Learned prompt adjustments: brief -> {"adjusted", "rules",
    /// "unhandled", "failures"}.
    nlohmann::json learned = nlohmann::json::object();
    /// Coverage plans: name -> {"types", "present", "missing",
    /// "coverage"}.
    nlohmann::json coverage = nlohmann::json::object();
    /// Curricula: name -> {"briefs": [{"brief", "complexity"}],
    /// "order": [indices]}.
    nlohmann::json curricula = nlohmann::json::object();
    /// Stored negatives: brief -> [negative words].
    nlohmann::json negatives = nlohmann::json::object();
    int next_quarantine = 1;
};

nlohmann::json gen_state_to_json(const GenState& st);
void gen_state_from_json(const nlohmann::json& j, GenState& st);
/// Compact summary for describe_scene: populations, quarantine
/// size, reference lock, schedules, templates. Empty object when
/// nothing is stored.
nlohmann::json gen_describe_state(const GenState& st);

/// Result of one gen op: ok/message plus structured data. ops.cpp
/// converts this into an OpResult; the gen module never touches the
/// dispatcher, so it cannot create an op-surface drift on its own.
/// A mutating op that changed nothing reports
/// data["mutated"] = false, so the dispatcher pops its undo entry
/// instead of advancing the tick.
struct GenResult {
    bool ok = true;
    std::string message;
    nlohmann::json data = nlohmann::json::object();
};

// E01 — search seed space using render critique as fitness.
GenResult gen_seed_search_op(Document& doc, const nlohmann::json& op);
// E02 — generate a population, score, keep the best.
GenResult gen_population_op(Document& doc, const nlohmann::json& op);
// E03 — novelty search for genuine design diversity.
GenResult gen_novelty_op(const Scene& scene, const nlohmann::json& op);
// E04 — auto-quarantine failures instead of silently retrying.
GenResult gen_quarantine_op(Document& doc, const nlohmann::json& op);
// E05 — generate inside a hard budget from the start.
GenResult gen_budget_first_op(Document& doc, const nlohmann::json& op);
// E06 — variants of one approved design.
GenResult gen_family_op(Document& doc, const nlohmann::json& op);
// E07 — learn style from one asset, apply to another.
GenResult gen_style_transfer_op(Scene& scene, const nlohmann::json& op);
// E08 — enforce scale, palette and style across a set.
GenResult gen_set_coherence_op(Scene& scene, const nlohmann::json& op);
// E09 — prevent near-identical assets in one batch.
GenResult gen_diversity_op(Document& doc, const nlohmann::json& op);
// E10 — plan which asset types a set is missing.
GenResult gen_coverage_op(Scene& scene, const nlohmann::json& op);
// E11 — generate from catalogue gaps rather than from a list.
GenResult gen_gap_drive_op(Document& doc, const nlohmann::json& op);
// E12 — detect and merge redundant prompts.
GenResult gen_cluster_prompts_op(const nlohmann::json& op);
// E13 — on failure change strategy, do not just repeat.
GenResult gen_retry_strategy_op(Scene& scene, const nlohmann::json& op);
// E14 — adjust prompts from recorded failure causes.
GenResult gen_learn_prompt_op(Scene& scene, const nlohmann::json& op);
// E15 — per-category generation templates.
GenResult gen_category_templates_op(Scene& scene, const nlohmann::json& op);
// E16 — first-class negative prompting.
GenResult gen_negative_prompt_op(Scene& scene, const nlohmann::json& op);
// E17 — scheduled weighting across a generation run.
GenResult gen_weight_schedule_op(Scene& scene, const nlohmann::json& op);
// E18 — simple-to-complex generation order.
GenResult gen_curriculum_op(Scene& scene, const nlohmann::json& op);
// E19 — pin a reference asset as a style anchor.
GenResult gen_reference_lock_op(Scene& scene, const nlohmann::json& op);
// E20 — score a whole batch aesthetically, not per item.
GenResult gen_batch_scoring_op(const Scene& scene, const nlohmann::json& op);

}  // namespace kiln
