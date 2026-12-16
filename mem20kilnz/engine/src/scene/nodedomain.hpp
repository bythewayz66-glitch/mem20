#pragma once

// v7 slice 10 — node graphs domain (sixth audit-domain slice).
//
// Jesse, Dec 15, 2026: slices 5-15 write native AI-only, real,
// meaningful tools in the domains found by the Blender gap audit
// (645 real gaps, 26 domains; node graphs is a NEW proposed domain,
// 57 gaps, 15 in the top-200). Not Blender's tools — the domain,
// filled with Kilnz instruments: declared intent, measured result,
// audit/repair.
//
// Kilnz already has two real graph systems: the procedural op graph
// (graph_create/node/set/link/evaluate/info, group instantiation with
// exposed parameters) and the material shader graph (shader_create/
// node/set/link/eval/apply/report). What it lacked is everything an
// agent needs to trust a graph it did not just build: topology census
// (reachability from the output, dead nodes, depth, fan-out, cycles
// named as paths), socket audit (dangling links, type mismatches
// predicted before evaluation, unset mesh inputs, unknown types),
// parameter-binding audit, group-dependency tree with recursion
// detection, measured evaluation cost, a declared parameter sweep
// (the repeat-zone territory: evaluate the same graph across declared
// values and measure how the output moves), shader value-range
// judgement, and the repairs: dead-node prune, bad-link repair, and a
// composed domain audit/repair pass over every graph in the scene.
//
// Candidates inspected and struck (recorded in TODO.md evidence):
// node.add_simulation_zone/add_repeat_zone/add_closure_zone/add_zone
// as editor verbs (zone input/output node placement is human-modal;
// the measurable territory underneath — repeated/parameterised
// evaluation with measured output movement — ships as
// graph_param_sweep; Kilnz has no simulation-zone state to audit and
// inventing one to host the verb would be padding),
// node.add_mask (mask node placement; the territory — which values
// fall outside their declared range — ships as
// shader_value_range_report), node.backimage_sample (mouse sampling
// of a backdrop image Kilnz does not have), node.add_collection/
// add_object (collection/object info node placement; scene_mesh
// already reads scene geometry into a graph by declared name),
// node.add_empty_group/add_group/group_edit/group_enter_exit/
// group_make/group_ungroup/swap_empty_group (group editing gestures;
// group instantiation already exists — what was missing is auditing
// the dependency tree, parameter bindings and recursion, which ship),
// node.default_group_width_set/resize/attach/detach/options_toggle
// (editor layout state), node.read_viewlayers (no view layers in
// this scene model), node.sample_attribute_items_item_add/remove and
// the simulation/repeat/closure/interface item add/remove family
// (list-editing CRUD on editor panels), node.add_reroute/
// delete/delete_reconnect/delete_copy_reconnect/links_mute/
// links_detach/mute_toggle/clipboard_copy/clipboard_paste/
// group_insert/viewer_shortcut_set/get/deactivate_viewer/
// viewer_border/clear_viewer_border (selection/clipboard/viewer
// editor state; graph_delete_node/shader_delete_node already remove
// by declared name).
//
// Model honesty: topology/socket/parameter audits are static analysis
// over the stored graph — they predict evaluation failures, they do
// not evaluate. graph_cost_report and graph_param_sweep really
// evaluate (on copies; the scene is untouched) and report measured
// per-node geometry; the cost figure is a stated heuristic (sum of
// evaluated face counts), not a timing. Shader value ranges are the
// material model's own declared ranges; evaluation already refuses
// out-of-range factors, this domain names them before apply. No
// scene layout change.
//
// Read-only: graph_topology_report, graph_socket_audit,
//   graph_parameter_audit, graph_group_dependency_report,
//   graph_cost_report, graph_param_sweep, shader_topology_report,
//   shader_socket_audit, shader_value_range_report,
//   graph_domain_audit.
// Mutating: graph_dead_node_prune, graph_link_repair,
//   shader_dead_node_prune, shader_link_repair,
//   graph_domain_repair_pass.
//
// v8 slice 8 — node graphs round 2 (re-audit remainder:
// node.add_simulation_zone, node.add_repeat_zone,
// node.add_collection, node.add_closure_zone, node.add_zone,
// node.read_viewlayers, against the v7 slice 10 surface; struck
// list in TODO.md). Zone placement stays struck — no simulation/
// repeat/closure zone state exists to audit, and inventing it to
// host the verb would be padding; the measurable territory
// (repeated/parameterised evaluation, output movement, whether
// two graphs agree, whether evaluation is deterministic) ships as
// graph_output_sensitivity_report, graph_equivalence_report and
// graph_determinism_report. add_collection/read_viewlayers deepen
// as graph_scene_reference_audit (scene_mesh/group/shader-texture
// references naming missing targets, reachability labelled) and
// graph_instance_census_report (group usage across every graph).
// shader_equivalence_report / shader_sensitivity_report judge the
// material graph the same way. All read-only; evaluation happens
// on copies, the scene is untouched.

#include <nlohmann/json.hpp>
#include <string>

namespace kiln {

struct Scene;

struct NodeDomainResult {
    bool ok = true;
    std::string message;
    nlohmann::json data = nlohmann::json::object();
};

NodeDomainResult graph_topology_report_op(const Scene& s, const nlohmann::json& op);
NodeDomainResult graph_socket_audit_op(const Scene& s, const nlohmann::json& op);
NodeDomainResult graph_parameter_audit_op(const Scene& s, const nlohmann::json& op);
NodeDomainResult graph_group_dependency_report_op(const Scene& s, const nlohmann::json& op);
NodeDomainResult graph_cost_report_op(const Scene& s, const nlohmann::json& op);
NodeDomainResult graph_param_sweep_op(const Scene& s, const nlohmann::json& op);
NodeDomainResult shader_topology_report_op(const Scene& s, const nlohmann::json& op);
NodeDomainResult shader_socket_audit_op(const Scene& s, const nlohmann::json& op);
NodeDomainResult shader_value_range_report_op(const Scene& s, const nlohmann::json& op);
NodeDomainResult graph_domain_audit_op(const Scene& s, const nlohmann::json& op);
NodeDomainResult graph_dead_node_prune_op(Scene& s, const nlohmann::json& op);
NodeDomainResult graph_link_repair_op(Scene& s, const nlohmann::json& op);
NodeDomainResult shader_dead_node_prune_op(Scene& s, const nlohmann::json& op);
NodeDomainResult shader_link_repair_op(Scene& s, const nlohmann::json& op);
NodeDomainResult graph_domain_repair_pass_op(Scene& s, const nlohmann::json& op);

NodeDomainResult graph_output_sensitivity_report_op(const Scene& s, const nlohmann::json& op);
NodeDomainResult graph_equivalence_report_op(const Scene& s, const nlohmann::json& op);
NodeDomainResult graph_determinism_report_op(const Scene& s, const nlohmann::json& op);
NodeDomainResult graph_scene_reference_audit_op(const Scene& s, const nlohmann::json& op);
NodeDomainResult graph_instance_census_report_op(const Scene& s, const nlohmann::json& op);
NodeDomainResult shader_equivalence_report_op(const Scene& s, const nlohmann::json& op);
NodeDomainResult shader_sensitivity_report_op(const Scene& s, const nlohmann::json& op);

}  // namespace kiln
