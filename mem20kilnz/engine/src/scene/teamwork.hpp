#pragma once

// v6 slice 8 — agent collaboration round 2: task decomposition,
// work claiming with leases, review verdicts between agents,
// handoff packages, consensus measurement, ownership and
// scope-conflict reports, and a repair pass — the fleet layer
// above round 1's shared journal.
//
// What existed: collab_join/leave/presence/submit/undo/log/
// replay (shared journal, name-based touch sets, conflict
// refusal), Family D protocol (actors, sessions, locks, leases,
// receipts, forks), provenance/merge (v5 slice 9). Nothing let
// a crew decompose a build into tasks with dependencies, claim
// work with an expiring lease, review each other's finished
// tasks with a verdict that cannot be self-issued, hand work
// over as a package, or measure whether the crew actually
// agrees. Blender has no equivalent for any of this; it is
// built for agents working together, not a human at a desk.
//
// Model honesty: tasks, reviews, handoffs and votes are
// DECLARED scene state judged by stated rules — dependency
// graph analysis (cycles, ready set, critical path by effort),
// scope overlap on declared object names (the same name-based
// conservatism round 1 states), lease expiry on a logical
// tick counter advanced by mutating crew ops (not wall time),
// weighted vote shares. The engine does not schedule real
// processes, message other agents, or verify that claimed
// work was actually done — completion requires declared
// evidence text and quality is judged by review verdicts,
// both named as such. Unknown tasks/verdicts/statuses refuse
// by name; self-review refuses by name.
//
// Scene layout changed (teamwork state), serialized in scene
// JSON; deploy needs a clean rebuild.
//
// Read-only: crew_task_list, crew_task_inspect,
//   crew_plan_report, crew_dependency_report,
//   crew_claim_conflict_report, crew_lease_report,
//   crew_workload_report, crew_review_report,
//   crew_consensus_report, crew_handoff_report,
//   crew_ownership_report, crew_blocked_report,
//   crew_schedule_report, crew_coverage_report,
//   crew_stale_report, crew_quality_report, crew_audit,
//   crew_gate.
// Mutating: crew_task_declare, crew_task_remove,
//   crew_task_copy, crew_task_decompose, crew_task_claim,
//   crew_task_release, crew_task_progress, crew_task_complete,
//   crew_task_block, crew_review_submit, crew_handoff_offer,
//   crew_handoff_accept, crew_consensus_vote,
//   crew_lease_extend, crew_reassign, crew_repair_pass.

#include <nlohmann/json.hpp>
#include <string>
#include <vector>

namespace kiln {

struct Scene;

/// One declared crew task.
struct CrewTask {
    std::string name;
    std::string title;
    std::string created_by;
    std::string owner;      // claiming agent, "" = unclaimed
    std::string reviewer;   // declared reviewer, may be ""
    std::string status = "open";  // open|claimed|in_progress|blocked|done|cancelled
    std::vector<std::string> scope;       // object names touched
    std::vector<std::string> depends_on;  // task names
    int priority = 3;       // 1 low .. 5 critical
    double effort = 1;      // declared effort units
    double progress = 0;    // 0..1
    std::string evidence;   // completion evidence text
    std::string block_reason;
    long claimed_tick = -1;
    long lease_ticks = 50;
    long updated_tick = 0;
};

struct CrewReview {
    std::string task;
    std::string reviewer;
    std::string verdict;  // approve|request_changes|reject
    double score = 0;     // 0..1
    std::string notes;
    long tick = 0;
};

struct CrewHandoff {
    std::string name;
    std::string from_agent;
    std::string to_agent;
    std::string task;
    std::string summary;
    std::vector<std::string> artifacts;
    std::string status = "offered";  // offered|accepted|declined
    long tick = 0;
};

struct CrewVote {
    std::string topic;
    std::string voter;
    std::string choice;
    double weight = 1;
    long tick = 0;
};

struct TeamworkState {
    std::vector<CrewTask> tasks;
    std::vector<CrewReview> reviews;
    std::vector<CrewHandoff> handoffs;
    std::vector<CrewVote> votes;
    long tick = 0;  // logical clock, advanced by mutating ops
};

nlohmann::json teamwork_to_json(const TeamworkState& st);
void teamwork_from_json(const nlohmann::json& j, TeamworkState& st);

struct TeamworkResult {
    bool ok = true;
    std::string message;
    nlohmann::json data = nlohmann::json::object();
};

TeamworkResult crew_task_list_op(Scene& s, const nlohmann::json& op);
TeamworkResult crew_task_inspect_op(Scene& s, const nlohmann::json& op);
TeamworkResult crew_plan_report_op(Scene& s, const nlohmann::json& op);
TeamworkResult crew_dependency_report_op(Scene& s, const nlohmann::json& op);
TeamworkResult crew_claim_conflict_report_op(Scene& s, const nlohmann::json& op);
TeamworkResult crew_lease_report_op(Scene& s, const nlohmann::json& op);
TeamworkResult crew_workload_report_op(Scene& s, const nlohmann::json& op);
TeamworkResult crew_review_report_op(Scene& s, const nlohmann::json& op);
TeamworkResult crew_consensus_report_op(Scene& s, const nlohmann::json& op);
TeamworkResult crew_handoff_report_op(Scene& s, const nlohmann::json& op);
TeamworkResult crew_ownership_report_op(Scene& s, const nlohmann::json& op);
TeamworkResult crew_blocked_report_op(Scene& s, const nlohmann::json& op);
TeamworkResult crew_schedule_report_op(Scene& s, const nlohmann::json& op);
TeamworkResult crew_coverage_report_op(Scene& s, const nlohmann::json& op);
TeamworkResult crew_stale_report_op(Scene& s, const nlohmann::json& op);
TeamworkResult crew_quality_report_op(Scene& s, const nlohmann::json& op);
TeamworkResult crew_audit_op(Scene& s, const nlohmann::json& op);
TeamworkResult crew_gate_op(Scene& s, const nlohmann::json& op);
TeamworkResult crew_task_declare_op(Scene& s, const nlohmann::json& op);
TeamworkResult crew_task_remove_op(Scene& s, const nlohmann::json& op);
TeamworkResult crew_task_copy_op(Scene& s, const nlohmann::json& op);
TeamworkResult crew_task_decompose_op(Scene& s, const nlohmann::json& op);
TeamworkResult crew_task_claim_op(Scene& s, const nlohmann::json& op);
TeamworkResult crew_task_release_op(Scene& s, const nlohmann::json& op);
TeamworkResult crew_task_progress_op(Scene& s, const nlohmann::json& op);
TeamworkResult crew_task_complete_op(Scene& s, const nlohmann::json& op);
TeamworkResult crew_task_block_op(Scene& s, const nlohmann::json& op);
TeamworkResult crew_review_submit_op(Scene& s, const nlohmann::json& op);
TeamworkResult crew_handoff_offer_op(Scene& s, const nlohmann::json& op);
TeamworkResult crew_handoff_accept_op(Scene& s, const nlohmann::json& op);
TeamworkResult crew_consensus_vote_op(Scene& s, const nlohmann::json& op);
TeamworkResult crew_lease_extend_op(Scene& s, const nlohmann::json& op);
TeamworkResult crew_reassign_op(Scene& s, const nlohmann::json& op);
TeamworkResult crew_repair_pass_op(Scene& s, const nlohmann::json& op);

}  // namespace kiln
