#pragma once

// v6 slice 9 — quality capstone: golden-model regression and
// whole-model quality judgement across every family.
//
// What existed: per-family audits/gates (verify triads, scene,
// cloth, crew, water, ...) each judge their own declared state.
// Nothing pinned a whole model as a golden baseline, measured
// drift against it metric by metric, rolled quality up across
// families, tracked score trend over recorded runs, held
// budgets and waivers, or issued a release-readiness verdict
// with named blockers. Blender has no equivalent; this is the
// release discipline of an agent that must prove a model did
// not silently get worse between versions.
//
// Model honesty: metrics are MEASURED from live scene state
// (node/mesh/material/clip counts, vertex/face/triangle totals,
// degenerate faces, non-manifold and boundary edges counted
// from face topology, UV/smooth/material assignment fractions,
// duplicate names, orphan meshes, bounding box from mesh
// positions under node translation+scale — rotation is not
// applied, stated). The quality score is a stated weighted
// formula over topology/completeness/hygiene/presence, not a
// perceptual judgement. Golden baselines, tolerances, budgets,
// waivers, runs and release candidates are declared scene
// state judged by stated rules; a waiver suppresses a named
// metric's drift until its tick expiry and never deletes the
// evidence. Unknown goldens/metrics/directions refuse by name.
//
// Scene layout changed (capstone state), serialized in scene
// JSON; deploy needs a clean rebuild.
//
// Read-only: golden_list, golden_inspect,
//   golden_compare_report, golden_drift_report,
//   quality_score_report, quality_family_rollup_report,
//   quality_trend_report, quality_regression_report,
//   quality_budget_report, release_readiness_report,
//   quality_coverage_report, golden_staleness_report,
//   quality_waiver_report, quality_outlier_report,
//   quality_consistency_report, quality_evidence_report,
//   capstone_audit, capstone_gate.
// Mutating: golden_declare, golden_declare_from_metrics,
//   golden_remove, golden_copy, golden_repin,
//   golden_accept_drift, golden_tolerance_set,
//   quality_budget_set, quality_run_record,
//   quality_waiver_grant, quality_waiver_revoke,
//   release_candidate_declare, quality_name_repair,
//   quality_orphan_prune, quality_material_repair,
//   capstone_repair_pass.

#include <nlohmann/json.hpp>
#include <map>
#include <string>
#include <vector>

namespace kiln {

struct Scene;

/// One pinned golden baseline: measured metrics + tolerances.
struct GoldenModel {
    std::string name;
    std::string created_by;
    std::string note;
    std::map<std::string, double> metrics;
    std::map<std::string, double> tolerances;  // relative, per metric
    std::map<std::string, double> budgets;     // limit per metric
    std::map<std::string, std::string> budget_dir;  // max|min
    double score_at_pin = 0;
    int version = 1;
    long pinned_tick = 0;
};

struct QualityRun {
    std::string golden;
    long tick = 0;
    double score = 0;
    int drift_count = 0;    // unwaived drifted metrics
    std::string verdict;    // pass|fail
};

struct QualityWaiver {
    std::string golden;
    std::string metric;
    std::string reason;
    std::string granted_by;
    long granted_tick = 0;
    long expires_tick = 0;
};

struct ReleaseCandidate {
    std::string name;
    std::string golden;
    long tick = 0;
    double score = 0;
    std::string verdict;  // ready|blocked
    int blockers = 0;
};

struct CapstoneState {
    std::vector<GoldenModel> goldens;
    std::vector<QualityRun> runs;
    std::vector<QualityWaiver> waivers;
    std::vector<ReleaseCandidate> releases;
    long tick = 0;  // logical clock, advanced by mutating ops
};

nlohmann::json capstone_to_json(const CapstoneState& st);
void capstone_from_json(const nlohmann::json& j, CapstoneState& st);

struct CapstoneResult {
    bool ok = true;
    std::string message;
    nlohmann::json data = nlohmann::json::object();
};

CapstoneResult golden_list_op(Scene& s, const nlohmann::json& op);
CapstoneResult golden_inspect_op(Scene& s, const nlohmann::json& op);
CapstoneResult golden_compare_report_op(Scene& s, const nlohmann::json& op);
CapstoneResult golden_drift_report_op(Scene& s, const nlohmann::json& op);
CapstoneResult quality_score_report_op(Scene& s, const nlohmann::json& op);
CapstoneResult quality_family_rollup_report_op(Scene& s, const nlohmann::json& op);
CapstoneResult quality_trend_report_op(Scene& s, const nlohmann::json& op);
CapstoneResult quality_regression_report_op(Scene& s, const nlohmann::json& op);
CapstoneResult quality_budget_report_op(Scene& s, const nlohmann::json& op);
CapstoneResult release_readiness_report_op(Scene& s, const nlohmann::json& op);
CapstoneResult quality_coverage_report_op(Scene& s, const nlohmann::json& op);
CapstoneResult golden_staleness_report_op(Scene& s, const nlohmann::json& op);
CapstoneResult quality_waiver_report_op(Scene& s, const nlohmann::json& op);
CapstoneResult quality_outlier_report_op(Scene& s, const nlohmann::json& op);
CapstoneResult quality_consistency_report_op(Scene& s, const nlohmann::json& op);
CapstoneResult quality_evidence_report_op(Scene& s, const nlohmann::json& op);
CapstoneResult capstone_audit_op(Scene& s, const nlohmann::json& op);
CapstoneResult capstone_gate_op(Scene& s, const nlohmann::json& op);
CapstoneResult golden_declare_op(Scene& s, const nlohmann::json& op);
CapstoneResult golden_declare_from_metrics_op(Scene& s, const nlohmann::json& op);
CapstoneResult golden_remove_op(Scene& s, const nlohmann::json& op);
CapstoneResult golden_copy_op(Scene& s, const nlohmann::json& op);
CapstoneResult golden_repin_op(Scene& s, const nlohmann::json& op);
CapstoneResult golden_accept_drift_op(Scene& s, const nlohmann::json& op);
CapstoneResult golden_tolerance_set_op(Scene& s, const nlohmann::json& op);
CapstoneResult quality_budget_set_op(Scene& s, const nlohmann::json& op);
CapstoneResult quality_run_record_op(Scene& s, const nlohmann::json& op);
CapstoneResult quality_waiver_grant_op(Scene& s, const nlohmann::json& op);
CapstoneResult quality_waiver_revoke_op(Scene& s, const nlohmann::json& op);
CapstoneResult release_candidate_declare_op(Scene& s, const nlohmann::json& op);
CapstoneResult quality_name_repair_op(Scene& s, const nlohmann::json& op);
CapstoneResult quality_orphan_prune_op(Scene& s, const nlohmann::json& op);
CapstoneResult quality_material_repair_op(Scene& s, const nlohmann::json& op);
CapstoneResult capstone_repair_pass_op(Scene& s, const nlohmann::json& op);

}  // namespace kiln
