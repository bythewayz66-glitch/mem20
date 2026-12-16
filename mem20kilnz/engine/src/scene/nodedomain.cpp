#include "nodedomain.hpp"

#include "scene.hpp"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <functional>
#include <map>
#include <set>
#include <utility>
#include <vector>

namespace kiln {
namespace {

using nlohmann::json;

NodeDomainResult fail(const std::string& m) {
    NodeDomainResult r;
    r.ok = false;
    r.message = m;
    return r;
}
NodeDomainResult ok(json data, const std::string& m = "") {
    NodeDomainResult r;
    r.ok = true;
    r.message = m;
    r.data = std::move(data);
    return r;
}
std::string str(const json& op, const char* k, const std::string& d = "") {
    return op.contains(k) && op[k].is_string() ? op[k].get<std::string>() : d;
}
const char* kModel =
    "static analysis over the stored graph predicts evaluation failures "
    "without evaluating; cost/sweep really evaluate copies and report "
    "measured geometry, cost is a stated heuristic (summed evaluated "
    "face counts), not a timing";

std::string graph_name(const json& op) {
    std::string n = str(op, "graph");
    if (n.empty()) n = str(op, "name");
    if (n.empty()) n = str(op, "target");
    return n;
}
const NodeGraph* need_graph(const Scene& s, const json& op, std::string& err) {
    const std::string n = graph_name(op);
    if (n.empty()) { err = "graph: name the graph to inspect"; return nullptr; }
    const NodeGraph* g = s.graph_named(n);
    if (!g) err = "graph: no graph named '" + n + "'";
    return g;
}
const ShaderGraph* need_shader(const Scene& s, const json& op, std::string& err) {
    const std::string n = graph_name(op);
    if (n.empty()) { err = "shader: name the shader graph to inspect"; return nullptr; }
    const ShaderGraph* g = s.shader_named(n);
    if (!g) err = "shader: no shader graph named '" + n + "'";
    return g;
}

const char* type_name(SockValue::Type t) {
    switch (t) {
        case SockValue::Type::Float: return "float";
        case SockValue::Type::Int: return "int";
        case SockValue::Type::Vec3: return "vec3";
        case SockValue::Type::String: return "string";
        case SockValue::Type::Mesh: return "mesh";
    }
    return "value";
}
bool numeric(SockValue::Type t) {
    return t == SockValue::Type::Float || t == SockValue::Type::Int;
}
bool type_compatible(SockValue::Type have, SockValue::Type want) {
    return have == want || (numeric(have) && numeric(want));
}

// Output type of a procedural graph node type; "" for output/unknown.
std::string graph_output_type(const std::string& type) {
    const std::string t = graph_canonical_node_type(type);
    if (t == "math") return "float";
    if (t == "bbox_size") return "vec3";
    if (t == "output") return "";
    for (const std::string& known : graph_node_types())
        if (known == t) return "mesh";
    if (t == "group") return "mesh";
    return "";
}
bool graph_type_known(const std::string& type) {
    const std::string t = graph_canonical_node_type(type);
    if (t == "group") return true;
    for (const std::string& known : graph_node_types())
        if (known == t) return true;
    return false;
}

// Expected input sockets (name, type) for one graph node, resolving the
// op-algebra and group cases the static registry cannot express.
std::vector<std::pair<std::string, SockValue::Type>> expected_inputs(
    const Scene& s, const GraphNode& n) {
    if (n.type == "group") return graph_group_inputs(s.graphs, n.target_graph);
    auto spec = graph_node_inputs(n.type);
    if (graph_canonical_node_type(n.type) == "op") {
        std::string wrapped;
        for (const SockIn& in : n.inputs)
            if (in.name == "op") wrapped = in.literal.s;
        for (auto& p : graph_op_inputs(wrapped)) spec.push_back(p);
    }
    return spec;
}

struct Issue {
    std::string code, node, socket, message;
};
json issues_json(const std::vector<Issue>& issues) {
    json arr = json::array();
    for (const Issue& i : issues)
        arr.push_back({{"code", i.code}, {"node", i.node},
                       {"socket", i.socket}, {"message", i.message}});
    return arr;
}

// Reachable set from the output node following links backwards.
// Returns empty when there is no usable output node.
std::set<int> reachable_from_output(const NodeGraph& g) {
    std::set<int> seen;
    if (g.output_node < 0 || g.output_node >= static_cast<int>(g.nodes.size()))
        return seen;
    std::vector<int> stack{g.output_node};
    while (!stack.empty()) {
        const int idx = stack.back();
        stack.pop_back();
        if (!seen.insert(idx).second) continue;
        for (const SockIn& in : g.nodes[static_cast<size_t>(idx)].inputs)
            if (in.linked() && in.link_node >= 0 &&
                in.link_node < static_cast<int>(g.nodes.size()))
                stack.push_back(in.link_node);
    }
    return seen;
}
std::set<int> shader_reachable(const ShaderGraph& g) {
    std::set<int> seen;
    int out = -1;
    for (size_t i = 0; i < g.nodes.size(); ++i)
        if (g.nodes[i].type == "output") out = static_cast<int>(i);
    if (out < 0) return seen;
    std::vector<int> stack{out};
    while (!stack.empty()) {
        const int idx = stack.back();
        stack.pop_back();
        if (!seen.insert(idx).second) continue;
        for (const SockIn& in : g.nodes[static_cast<size_t>(idx)].inputs)
            if (in.linked() && in.link_node >= 0 &&
                in.link_node < static_cast<int>(g.nodes.size()))
                stack.push_back(in.link_node);
    }
    return seen;
}

// First cycle as a named path, or empty. Generic over node accessors.
template <typename Nodes>
std::vector<std::string> find_cycle(const Nodes& nodes) {
    const int n = static_cast<int>(nodes.size());
    std::vector<int> state(static_cast<size_t>(n), 0);
    std::vector<int> stack;
    std::vector<std::string> found;
    std::function<bool(int)> dfs = [&](int idx) -> bool {
        state[static_cast<size_t>(idx)] = 1;
        stack.push_back(idx);
        for (const SockIn& in : nodes[static_cast<size_t>(idx)].inputs) {
            if (!in.linked() || in.link_node < 0 || in.link_node >= n) continue;
            const int src = in.link_node;
            if (state[static_cast<size_t>(src)] == 1) {
                auto it = std::find(stack.begin(), stack.end(), src);
                for (auto k = it; k != stack.end(); ++k)
                    found.push_back(nodes[static_cast<size_t>(*k)].name);
                found.push_back(nodes[static_cast<size_t>(src)].name);
                return true;
            }
            if (state[static_cast<size_t>(src)] == 0 && dfs(src)) return true;
        }
        stack.pop_back();
        state[static_cast<size_t>(idx)] = 2;
        return false;
    };
    for (int i = 0; i < n; ++i)
        if (state[static_cast<size_t>(i)] == 0 && dfs(i)) break;
    return found;
}

// Longest link-chain depth ending at idx (cycle-safe: a revisited node
// contributes 0, the cycle itself is reported separately).
template <typename Nodes>
int depth_of(const Nodes& nodes, int idx, std::set<int>& visiting) {
    if (!visiting.insert(idx).second) return 0;
    int best = 0;
    for (const SockIn& in : nodes[static_cast<size_t>(idx)].inputs) {
        if (!in.linked() || in.link_node < 0 ||
            in.link_node >= static_cast<int>(nodes.size()))
            continue;
        best = std::max(best, 1 + depth_of(nodes, in.link_node, visiting));
    }
    visiting.erase(idx);
    return best;
}

std::vector<Issue> graph_socket_issues(const Scene& s, const NodeGraph& g) {
    std::vector<Issue> issues;
    std::map<std::string, int> names;
    int outputs = 0;
    for (const GraphNode& n : g.nodes) {
        if (++names[n.name] > 1)
            issues.push_back({"duplicate_node_name", n.name, "",
                              "node name '" + n.name + "' is used more than once"});
        if (n.type == "output") ++outputs;
        if (!graph_type_known(n.type)) {
            issues.push_back({"unknown_node_type", n.name, "",
                              "node '" + n.name + "' has unknown type '" + n.type + "'"});
            continue;
        }
        if (n.type == "group" && !s.graph_named(n.target_graph))
            issues.push_back({"missing_group_target", n.name, "",
                              "group '" + n.name + "' instantiates missing graph '" +
                                  n.target_graph + "'"});
        const auto spec = expected_inputs(s, n);
        std::set<std::string> spec_names;
        for (const auto& p : spec) spec_names.insert(p.first);
        for (const auto& p : spec) {
            const SockIn* sock = nullptr;
            for (const SockIn& in : n.inputs)
                if (in.name == p.first) sock = &in;
            if (!sock) {
                issues.push_back({"missing_socket", n.name, p.first,
                                  "node '" + n.name + "' is missing socket '" + p.first + "'"});
                continue;
            }
            if (sock->linked()) {
                if (sock->link_node < 0 ||
                    sock->link_node >= static_cast<int>(g.nodes.size())) {
                    issues.push_back({"dangling_link", n.name, p.first,
                                      "socket '" + p.first + "' of '" + n.name +
                                          "' links to a node index that does not exist"});
                } else {
                    const GraphNode& src = g.nodes[static_cast<size_t>(sock->link_node)];
                    const std::string have = graph_output_type(src.type);
                    if (!have.empty() &&
                        !type_compatible(
                            have == "float" ? SockValue::Type::Float
                            : have == "vec3" ? SockValue::Type::Vec3
                                             : SockValue::Type::Mesh,
                            p.second))
                        issues.push_back({"link_type_mismatch", n.name, p.first,
                                          "'" + src.name + "' produces " + have +
                                              " but socket '" + p.first + "' of '" +
                                              n.name + "' wants " + type_name(p.second)});
                }
            } else if (p.second == SockValue::Type::Mesh) {
                issues.push_back({"unset_mesh_input", n.name, p.first,
                                  "mesh socket '" + p.first + "' of '" + n.name +
                                      "' is not linked; evaluation will refuse"});
            } else if (sock->literal_set &&
                       !type_compatible(sock->literal.type, p.second)) {
                issues.push_back({"literal_type_mismatch", n.name, p.first,
                                  "socket '" + p.first + "' of '" + n.name + "' holds a " +
                                      type_name(sock->literal.type) + " literal, wants " +
                                      type_name(p.second)});
            }
        }
        for (const SockIn& in : n.inputs)
            if (!spec_names.count(in.name))
                issues.push_back({"extra_socket", n.name, in.name,
                                  "node '" + n.name + "' carries socket '" + in.name +
                                      "' its type does not declare"});
    }
    if (outputs == 0)
        issues.push_back({"no_output_node", "", "",
                          "graph '" + g.name + "' has no output node"});
    if (outputs > 1)
        issues.push_back({"multiple_output_nodes", "", "",
                          "graph '" + g.name + "' has " + std::to_string(outputs) +
                              " output nodes"});
    if (g.output_node >= 0 && g.output_node < static_cast<int>(g.nodes.size()) &&
        g.nodes[static_cast<size_t>(g.output_node)].type != "output")
        issues.push_back({"output_index_not_output", g.nodes[static_cast<size_t>(g.output_node)].name,
                          "", "the recorded output index names a non-output node"});
    const auto cycle = find_cycle(g.nodes);
    if (!cycle.empty()) {
        std::string path;
        for (size_t i = 0; i < cycle.size(); ++i)
            path += (i ? " -> " : "") + cycle[i];
        issues.push_back({"link_cycle", cycle.front(), "", "link cycle: " + path});
    }
    return issues;
}

// Expected value kind of a shader socket.
std::string shader_socket_kind(const std::string& node_type, const std::string& socket,
                               const SockValue& def) {
    if (node_type == "output") {
        if (socket == "normal") return "normal";
        if (socket.size() > 4 && socket.substr(socket.size() - 4) == "_tex")
            return "texture";
    }
    if (node_type == "normal_map" && socket == "texture") return "texture";
    if (node_type == "texture" && socket == "texture") return "string";
    switch (def.type) {
        case SockValue::Type::Float:
        case SockValue::Type::Int: return "float";
        case SockValue::Type::Vec3: return "vec3";
        case SockValue::Type::String: return "string";
        case SockValue::Type::Mesh: return "mesh";
    }
    return "";
}

std::vector<Issue> shader_socket_issues(const ShaderGraph& g) {
    std::vector<Issue> issues;
    std::map<std::string, int> names;
    int outputs = 0;
    for (const ShaderNode& n : g.nodes) {
        if (++names[n.name] > 1)
            issues.push_back({"duplicate_node_name", n.name, "",
                              "node name '" + n.name + "' is used more than once"});
        if (n.type == "output") ++outputs;
        const auto spec = shader_node_inputs(n.type);
        if (spec.empty() && n.type != "output") {
            issues.push_back({"unknown_node_type", n.name, "",
                              "node '" + n.name + "' has unknown type '" + n.type + "'"});
            continue;
        }
        std::set<std::string> spec_names;
        for (const auto& p : spec) {
            spec_names.insert(p.first);
            const SockIn* sock = nullptr;
            for (const SockIn& in : n.inputs)
                if (in.name == p.first) sock = &in;
            if (!sock) {
                issues.push_back({"missing_socket", n.name, p.first,
                                  "node '" + n.name + "' is missing socket '" + p.first + "'"});
                continue;
            }
            if (!sock->linked()) continue;
            if (sock->link_node < 0 ||
                sock->link_node >= static_cast<int>(g.nodes.size())) {
                issues.push_back({"dangling_link", n.name, p.first,
                                  "socket '" + p.first + "' of '" + n.name +
                                      "' links to a node index that does not exist"});
                continue;
            }
            const ShaderNode& src = g.nodes[static_cast<size_t>(sock->link_node)];
            const std::string have = shader_node_output_kind(src.type);
            const std::string want = shader_socket_kind(n.type, p.first, p.second);
            // mix accepts float or vec3 on a/b; its own output kind is
            // declared vec3 but evaluates float when both inputs are.
            const bool mix_flex = n.type == "mix" && (p.first == "a" || p.first == "b") &&
                                  (have == "float" || have == "vec3");
            if (!have.empty() && !mix_flex && have != want)
                issues.push_back({"link_type_mismatch", n.name, p.first,
                                  "'" + src.name + "' produces " + have +
                                      " but socket '" + p.first + "' of '" + n.name +
                                      "' wants " + want});
        }
        for (const SockIn& in : n.inputs)
            if (!spec_names.count(in.name))
                issues.push_back({"extra_socket", n.name, in.name,
                                  "node '" + n.name + "' carries socket '" + in.name +
                                      "' its type does not declare"});
    }
    if (outputs == 0)
        issues.push_back({"no_output_node", "", "",
                          "shader graph '" + g.name + "' has no output node"});
    if (outputs > 1)
        issues.push_back({"multiple_output_nodes", "", "",
                          "shader graph '" + g.name + "' has " +
                              std::to_string(outputs) + " output nodes"});
    const auto cycle = find_cycle(g.nodes);
    if (!cycle.empty()) {
        std::string path;
        for (size_t i = 0; i < cycle.size(); ++i)
            path += (i ? " -> " : "") + cycle[i];
        issues.push_back({"link_cycle", cycle.front(), "", "link cycle: " + path});
    }
    return issues;
}

json topology_json(const std::string& name, const std::string& kind, int node_count,
                   int link_count, const std::set<int>& reachable,
                   const std::vector<std::string>& all_names,
                   const std::vector<std::string>& cycle, int depth,
                   const std::map<std::string, int>& fanout,
                   const std::vector<std::string>& sources) {
    json dead = json::array();
    for (int i = 0; i < node_count; ++i)
        if (!reachable.count(i)) dead.push_back(all_names[static_cast<size_t>(i)]);
    json fan = json::object();
    std::string widest;
    int widest_n = 0;
    for (const auto& kv : fanout) {
        fan[kv.first] = kv.second;
        if (kv.second > widest_n) { widest_n = kv.second; widest = kv.first; }
    }
    json cyc = json::array();
    for (const std::string& c : cycle) cyc.push_back(c);
    return {{"graph", name}, {"kind", kind}, {"model", kModel},
            {"nodes", node_count}, {"links", link_count},
            {"reachable_from_output", static_cast<int>(reachable.size())},
            {"dead_nodes", dead}, {"dead_count", static_cast<int>(dead.size())},
            {"max_depth", depth}, {"cycle", cyc}, {"has_cycle", !cycle.empty()},
            {"fanout", fan}, {"widest_fanout_node", widest},
            {"widest_fanout", widest_n}, {"source_nodes", sources}};
}

template <typename Nodes>
void census_links(const Nodes& nodes, int& links,
                  std::map<std::string, int>& fanout,
                  std::vector<std::string>& sources) {
    links = 0;
    for (const auto& n : nodes) {
        bool any_linked = false;
        for (const SockIn& in : n.inputs) {
            if (!in.linked()) continue;
            any_linked = true;
            ++links;
            if (in.link_node >= 0 && in.link_node < static_cast<int>(nodes.size()))
                fanout[nodes[static_cast<size_t>(in.link_node)].name]++;
        }
        if (!any_linked && n.type != "output") sources.push_back(n.name);
    }
}

}  // namespace

NodeDomainResult graph_topology_report_op(const Scene& s, const json& op) {
    std::string err;
    const NodeGraph* g = need_graph(s, op, err);
    if (!g) return fail("graph_topology_report: " + err);
    int links;
    std::map<std::string, int> fanout;
    std::vector<std::string> sources, names;
    census_links(g->nodes, links, fanout, sources);
    for (const GraphNode& n : g->nodes) names.push_back(n.name);
    const auto reach = reachable_from_output(*g);
    int depth = 0;
    if (g->output_node >= 0 && g->output_node < static_cast<int>(g->nodes.size())) {
        std::set<int> visiting;
        depth = depth_of(g->nodes, g->output_node, visiting);
    }
    json d = topology_json(g->name, "procedural", static_cast<int>(g->nodes.size()),
                           links, reach, names, find_cycle(g->nodes), depth, fanout,
                           sources);
    d["output_node"] = (g->output_node >= 0 &&
                        g->output_node < static_cast<int>(g->nodes.size()))
                           ? g->nodes[static_cast<size_t>(g->output_node)].name
                           : "";
    d["params"] = static_cast<int>(g->params.size());
    return ok(d, "graph topology measured");
}

NodeDomainResult graph_socket_audit_op(const Scene& s, const json& op) {
    std::string err;
    const NodeGraph* g = need_graph(s, op, err);
    if (!g) return fail("graph_socket_audit: " + err);
    const auto issues = graph_socket_issues(s, *g);
    return ok({{"graph", g->name}, {"model", kModel},
               {"issue_count", static_cast<int>(issues.size())},
               {"issues", issues_json(issues)}, {"healthy", issues.empty()}},
              issues.empty() ? "graph sockets healthy" : "graph socket issues named");
}

NodeDomainResult graph_parameter_audit_op(const Scene& s, const json& op) {
    std::string err;
    const NodeGraph* g = need_graph(s, op, err);
    if (!g) return fail("graph_parameter_audit: " + err);
    std::vector<Issue> issues;
    std::map<std::string, int> seen;
    json rows = json::array();
    for (const GraphParam& p : g->params) {
        if (++seen[p.name] > 1)
            issues.push_back({"duplicate_param", p.node, p.socket,
                              "parameter '" + p.name + "' is exposed more than once"});
        const int ti = g->find_node(p.node);
        const GraphNode* tn = g->node_at(ti);
        bool bound = false, drives_linked = false;
        if (!tn) {
            issues.push_back({"param_node_missing", p.node, p.socket,
                              "parameter '" + p.name + "' binds missing node '" + p.node + "'"});
        } else {
            for (const SockIn& in : tn->inputs) {
                if (in.name != p.socket) continue;
                bound = true;
                drives_linked = in.linked();
                if (!type_compatible(p.type, in.literal.type) &&
                    !numeric(p.type))
                    issues.push_back({"param_type_mismatch", p.node, p.socket,
                                      "parameter '" + p.name + "' is " + type_name(p.type) +
                                          " but socket '" + p.socket + "' holds " +
                                          type_name(in.literal.type)});
            }
            if (!bound)
                issues.push_back({"param_socket_missing", p.node, p.socket,
                                  "parameter '" + p.name + "' binds socket '" + p.socket +
                                      "' node '" + p.node + "' does not have"});
            if (drives_linked)
                issues.push_back({"param_drives_linked_socket", p.node, p.socket,
                                  "parameter '" + p.name + "' drives a linked socket; "
                                  "the link wins and instance overrides are ignored"});
        }
        if (!type_compatible(p.def.type, p.type))
            issues.push_back({"param_default_type_mismatch", p.node, p.socket,
                              "parameter '" + p.name + "' default is " +
                                  type_name(p.def.type) + ", declared " + type_name(p.type)});
        int instances = 0;
        for (const NodeGraph& other : s.graphs)
            for (const GraphNode& n : other.nodes)
                if (n.type == "group" && n.target_graph == g->name) ++instances;
        rows.push_back({{"name", p.name}, {"type", type_name(p.type)},
                        {"node", p.node}, {"socket", p.socket}, {"bound", bound},
                        {"drives_linked_socket", drives_linked},
                        {"instances", instances}});
    }
    return ok({{"graph", g->name}, {"model", kModel}, {"params", rows},
               {"param_count", static_cast<int>(g->params.size())},
               {"issue_count", static_cast<int>(issues.size())},
               {"issues", issues_json(issues)}, {"healthy", issues.empty()}},
              "graph parameters audited");
}

NodeDomainResult graph_group_dependency_report_op(const Scene& s, const json& op) {
    std::string err;
    const NodeGraph* g = need_graph(s, op, err);
    if (!g) return fail("graph_group_dependency_report: " + err);
    json edges = json::array();
    std::vector<Issue> issues;
    std::set<std::string> visited;
    std::vector<std::string> cycle;
    int max_depth = 0;
    std::function<void(const std::string&, std::vector<std::string>&)> walk =
        [&](const std::string& name, std::vector<std::string>& chain) {
            max_depth = std::max(max_depth, static_cast<int>(chain.size()) - 1);
            const NodeGraph* cur = s.graph_named(name);
            if (!cur) return;
            for (const GraphNode& n : cur->nodes) {
                if (n.type != "group") continue;
                const bool exists = s.graph_named(n.target_graph) != nullptr;
                edges.push_back({{"from_graph", name}, {"node", n.name},
                                 {"to_graph", n.target_graph}, {"exists", exists},
                                 {"depth", static_cast<int>(chain.size())}});
                if (!exists) {
                    issues.push_back({"missing_group_target", n.name, "",
                                      "group '" + n.name + "' in '" + name +
                                          "' instantiates missing graph '" +
                                          n.target_graph + "'"});
                    continue;
                }
                if (std::find(chain.begin(), chain.end(), n.target_graph) != chain.end()) {
                    if (cycle.empty()) {
                        cycle = chain;
                        cycle.push_back(n.target_graph);
                    }
                    continue;
                }
                if (visited.insert(n.target_graph).second) {
                    chain.push_back(n.target_graph);
                    walk(n.target_graph, chain);
                    chain.pop_back();
                }
            }
        };
    std::vector<std::string> chain{g->name};
    visited.insert(g->name);
    walk(g->name, chain);
    if (!cycle.empty()) {
        std::string path;
        for (size_t i = 0; i < cycle.size(); ++i) path += (i ? " -> " : "") + cycle[i];
        issues.push_back({"group_recursion", "", "", "group recursion: " + path});
    }
    json cyc = json::array();
    for (const std::string& c : cycle) cyc.push_back(c);
    return ok({{"graph", g->name}, {"model", kModel}, {"edges", edges},
               {"edge_count", static_cast<int>(edges.size())},
               {"max_depth", max_depth}, {"cycle", cyc},
               {"issue_count", static_cast<int>(issues.size())},
               {"issues", issues_json(issues)}, {"healthy", issues.empty()}},
              "group dependencies measured");
}

NodeDomainResult graph_cost_report_op(const Scene& s, const json& op) {
    std::string err;
    const NodeGraph* g = need_graph(s, op, err);
    if (!g) return fail("graph_cost_report: " + err);
    const GraphResult r = evaluate_graph_in(s.graphs, *g, -1, &s);
    json rows = json::array();
    long long face_work = 0, vert_work = 0;
    std::string heaviest;
    long long heaviest_faces = -1;
    for (const GraphNodeOutcome& oc : r.node_outcomes) {
        json row = {{"node", oc.name}, {"type", oc.type},
                    {"evaluated", oc.evaluated}, {"value_type", oc.value_type}};
        if (oc.evaluated && oc.value_type == "mesh") {
            row["verts"] = oc.stats.verts;
            row["faces"] = oc.stats.faces;
            row["volume"] = oc.volume;
            face_work += oc.stats.faces;
            vert_work += oc.stats.verts;
            if (oc.stats.faces > heaviest_faces) {
                heaviest_faces = oc.stats.faces;
                heaviest = oc.name;
            }
        }
        rows.push_back(row);
    }
    json d = {{"graph", g->name}, {"model", kModel}, {"evaluated", r.ok},
              {"error", r.error}, {"failed_node", r.failed_node},
              {"nodes_evaluated", r.nodes_evaluated},
              {"nodes_total", static_cast<int>(g->nodes.size())},
              {"face_work", face_work}, {"vert_work", vert_work},
              {"heaviest_node", heaviest}, {"nodes", rows}};
    if (r.ok) {
        d["output_faces"] = r.stats.faces;
        d["output_verts"] = r.stats.verts;
        d["output_volume"] = std::fabs(r.stats.signed_volume);
        d["work_amplification"] =
            r.stats.faces > 0 ? static_cast<double>(face_work) / r.stats.faces : 0.0;
    }
    return ok(d, r.ok ? "graph evaluation cost measured"
                      : "graph does not evaluate; failure named");
}

NodeDomainResult graph_param_sweep_op(const Scene& s, const json& op) {
    std::string err;
    const NodeGraph* g = need_graph(s, op, err);
    if (!g) return fail("graph_param_sweep: " + err);
    const std::string pname = str(op, "param");
    if (pname.empty()) return fail("graph_param_sweep: name the exposed param to sweep");
    const GraphParam* param = nullptr;
    for (const GraphParam& p : g->params)
        if (p.name == pname) param = &p;
    if (!param)
        return fail("graph_param_sweep: graph '" + g->name +
                    "' exposes no parameter named '" + pname + "'");
    if (!op.contains("values") || !op["values"].is_array() || op["values"].empty())
        return fail("graph_param_sweep: values must be a non-empty array");
    if (op["values"].size() > 32)
        return fail("graph_param_sweep: at most 32 values per sweep");
    json rows = json::array();
    int ok_count = 0;
    double vol_min = 0, vol_max = 0;
    for (const json& v : op["values"]) {
        SockValue val;
        bool typed = true;
        switch (param->type) {
            case SockValue::Type::Int:
                if (!v.is_number()) typed = false;
                else val = SockValue::of_int(static_cast<int>(std::lround(v.get<double>())));
                break;
            case SockValue::Type::Float:
                if (!v.is_number()) typed = false;
                else val = SockValue::of_float(static_cast<float>(v.get<double>()));
                break;
            case SockValue::Type::Vec3:
                if (!v.is_array() || v.size() != 3) typed = false;
                else val = SockValue::of_vec3({v[0].get<float>(), v[1].get<float>(),
                                               v[2].get<float>()});
                break;
            case SockValue::Type::String:
                if (!v.is_string()) typed = false;
                else val = SockValue::of_string(v.get<std::string>());
                break;
            case SockValue::Type::Mesh:
                typed = false;
                break;
        }
        if (!typed)
            return fail("graph_param_sweep: value " + v.dump() +
                        " does not match parameter type " + type_name(param->type));
        NodeGraph copy = *g;
        GraphNode* tn = copy.node_at(copy.find_node(param->node));
        bool applied = false;
        if (tn)
            for (SockIn& in : tn->inputs)
                if (in.name == param->socket) {
                    in.literal = val;
                    in.literal_set = true;
                    applied = true;
                }
        if (!applied)
            return fail("graph_param_sweep: parameter '" + pname +
                        "' binds a socket that does not exist; run graph_parameter_audit");
        std::vector<NodeGraph> all = s.graphs;
        for (NodeGraph& a : all)
            if (a.name == copy.name) a = copy;
        const GraphResult r = evaluate_graph_in(all, copy, -1, &s);
        json row = {{"value", v}, {"evaluated", r.ok}, {"error", r.error}};
        if (r.ok) {
            const double vol = std::fabs(r.stats.signed_volume);
            row["faces"] = r.stats.faces;
            row["verts"] = r.stats.verts;
            row["volume"] = vol;
            row["watertight"] = r.stats.watertight();
            if (ok_count == 0) vol_min = vol_max = vol;
            vol_min = std::min(vol_min, vol);
            vol_max = std::max(vol_max, vol);
            ++ok_count;
        }
        rows.push_back(row);
    }
    return ok({{"graph", g->name}, {"param", pname},
               {"param_type", type_name(param->type)}, {"model", kModel},
               {"rows", rows}, {"evaluated_count", ok_count},
               {"volume_min", vol_min}, {"volume_max", vol_max},
               {"volume_range", vol_max - vol_min}},
              "parameter sweep measured; scene untouched");
}

NodeDomainResult shader_topology_report_op(const Scene& s, const json& op) {
    std::string err;
    const ShaderGraph* g = need_shader(s, op, err);
    if (!g) return fail("shader_topology_report: " + err);
    int links;
    std::map<std::string, int> fanout;
    std::vector<std::string> sources, names;
    census_links(g->nodes, links, fanout, sources);
    for (const ShaderNode& n : g->nodes) names.push_back(n.name);
    const auto reach = shader_reachable(*g);
    int depth = 0;
    for (size_t i = 0; i < g->nodes.size(); ++i)
        if (g->nodes[i].type == "output") {
            std::set<int> visiting;
            depth = depth_of(g->nodes, static_cast<int>(i), visiting);
        }
    return ok(topology_json(g->name, "shader", static_cast<int>(g->nodes.size()),
                            links, reach, names, find_cycle(g->nodes), depth, fanout,
                            sources),
              "shader topology measured");
}

NodeDomainResult shader_socket_audit_op(const Scene& s, const json& op) {
    std::string err;
    const ShaderGraph* g = need_shader(s, op, err);
    if (!g) return fail("shader_socket_audit: " + err);
    const auto issues = shader_socket_issues(*g);
    return ok({{"graph", g->name}, {"model", kModel},
               {"issue_count", static_cast<int>(issues.size())},
               {"issues", issues_json(issues)}, {"healthy", issues.empty()}},
              issues.empty() ? "shader sockets healthy" : "shader socket issues named");
}

NodeDomainResult shader_value_range_report_op(const Scene& s, const json& op) {
    std::string err;
    const ShaderGraph* g = need_shader(s, op, err);
    if (!g) return fail("shader_value_range_report: " + err);
    std::vector<Issue> issues;
    // Literal scan: values an agent set directly, named before evaluation.
    for (const ShaderNode& n : g->nodes) {
        for (const SockIn& in : n.inputs) {
            if (in.linked() || !in.literal_set) continue;
            auto range_check = [&](double v, double lo, double hi, const char* what) {
                if (!std::isfinite(v) || v < lo || v > hi)
                    issues.push_back({"value_out_of_range", n.name, in.name,
                                      std::string(what) + " literal " +
                                          std::to_string(v) + " on '" + n.name + "." +
                                          in.name + "' is outside [" +
                                          std::to_string(lo) + ", " +
                                          std::to_string(hi) + "]"});
            };
            if (n.type == "output" &&
                (in.name == "metallic" || in.name == "roughness" || in.name == "opacity"))
                range_check(in.literal.f, 0.0, 1.0, "factor");
            if (n.type == "output" && in.name == "emissive" &&
                (!std::isfinite(in.literal.f) || in.literal.f < 0))
                issues.push_back({"value_out_of_range", n.name, in.name,
                                  "emissive literal is negative or non-finite"});
            if ((n.type == "color" && in.name == "color") ||
                (n.type == "output" && in.name == "base_color")) {
                range_check(in.literal.v.x, 0.0, 1.0, "colour channel");
                range_check(in.literal.v.y, 0.0, 1.0, "colour channel");
                range_check(in.literal.v.z, 0.0, 1.0, "colour channel");
            }
            if (n.type == "mix" && in.name == "factor")
                range_check(in.literal.f, 0.0, 1.0, "mix factor");
            if (n.type == "normal_map" && in.name == "scale" &&
                (!std::isfinite(in.literal.f) || in.literal.f < 0))
                issues.push_back({"value_out_of_range", n.name, in.name,
                                  "normal scale literal is negative or non-finite"});
        }
    }
    // Measured evaluation against a default base material.
    const ShaderEvalResult r = shader_evaluate(s, *g, Material{});
    json d = {{"graph", g->name}, {"model", kModel}, {"evaluated", r.ok},
              {"error", r.error}, {"failed_node", r.failed_node},
              {"literal_issue_count", static_cast<int>(issues.size())},
              {"issues", issues_json(issues)}};
    if (r.ok) {
        d["material"] = {{"base_color", json::array({r.material.albedo.x,
                                                     r.material.albedo.y,
                                                     r.material.albedo.z})},
                         {"metallic", r.material.metallic},
                         {"roughness", r.material.roughness},
                         {"emissive", r.material.emission},
                         {"opacity", r.material.opacity}};
        d["nodes_evaluated"] = r.nodes_evaluated;
    }
    d["healthy"] = issues.empty() && r.ok;
    return ok(d, "shader value ranges judged");
}

namespace {

json domain_summary(const Scene& s) {
    json graphs = json::array(), shaders = json::array();
    int total_issues = 0, total_dead = 0;
    for (const NodeGraph& g : s.graphs) {
        const auto issues = graph_socket_issues(s, g);
        const auto reach = reachable_from_output(g);
        const int dead = static_cast<int>(g.nodes.size()) -
                         static_cast<int>(reach.size());
        total_issues += static_cast<int>(issues.size());
        total_dead += std::max(0, dead);
        graphs.push_back({{"graph", g.name},
                          {"nodes", static_cast<int>(g.nodes.size())},
                          {"issue_count", static_cast<int>(issues.size())},
                          {"dead_count", std::max(0, dead)},
                          {"healthy", issues.empty() && dead <= 0}});
    }
    for (const ShaderGraph& g : s.shaders) {
        const auto issues = shader_socket_issues(g);
        const auto reach = shader_reachable(g);
        const int dead = static_cast<int>(g.nodes.size()) -
                         static_cast<int>(reach.size());
        total_issues += static_cast<int>(issues.size());
        total_dead += std::max(0, dead);
        shaders.push_back({{"graph", g.name},
                           {"nodes", static_cast<int>(g.nodes.size())},
                           {"issue_count", static_cast<int>(issues.size())},
                           {"dead_count", std::max(0, dead)},
                           {"healthy", issues.empty() && dead <= 0}});
    }
    return {{"model", kModel}, {"graphs", graphs}, {"shaders", shaders},
            {"graph_count", static_cast<int>(s.graphs.size())},
            {"shader_count", static_cast<int>(s.shaders.size())},
            {"total_issues", total_issues}, {"total_dead_nodes", total_dead},
            {"healthy", total_issues == 0 && total_dead == 0}};
}

}  // namespace

NodeDomainResult graph_domain_audit_op(const Scene& s, const json& op) {
    (void)op;
    return ok(domain_summary(s), "node-graph domain audited");
}

NodeDomainResult graph_dead_node_prune_op(Scene& s, const json& op) {
    std::string err;
    const NodeGraph* cg = need_graph(s, op, err);
    if (!cg) return fail("graph_dead_node_prune: " + err);
    NodeGraph* g = s.graph_named(cg->name);
    const auto reach = reachable_from_output(*g);
    if (reach.empty())
        return fail("graph_dead_node_prune: graph '" + g->name +
                    "' has no usable output node; nothing is provably dead");
    json removed_names = json::array();
    for (size_t i = 0; i < g->nodes.size(); ++i)
        if (!reach.count(static_cast<int>(i))) removed_names.push_back(g->nodes[i].name);
    const int before = static_cast<int>(g->nodes.size());
    int out = g->output_node;
    // NodeGraph has no NodeT alias; do the prune inline via a lambda-free path.
    std::map<int, int> remap;
    std::vector<GraphNode> kept;
    for (size_t i = 0; i < g->nodes.size(); ++i) {
        if (!reach.count(static_cast<int>(i))) continue;
        remap[static_cast<int>(i)] = static_cast<int>(kept.size());
        kept.push_back(g->nodes[i]);
    }
    for (GraphNode& n : kept)
        for (SockIn& in : n.inputs)
            if (in.linked()) {
                auto it = remap.find(in.link_node);
                in.link_node = it == remap.end() ? -1 : it->second;
            }
    auto oit = remap.find(out);
    g->output_node = oit == remap.end() ? -1 : oit->second;
    g->nodes = std::move(kept);
    return ok({{"graph", g->name}, {"model", kModel}, {"nodes_before", before},
               {"nodes_after", static_cast<int>(g->nodes.size())},
               {"removed", removed_names},
               {"removed_count", static_cast<int>(removed_names.size())}},
              "dead graph nodes pruned");
}

NodeDomainResult shader_dead_node_prune_op(Scene& s, const json& op) {
    std::string err;
    const ShaderGraph* cg = need_shader(s, op, err);
    if (!cg) return fail("shader_dead_node_prune: " + err);
    ShaderGraph* g = s.shader_named(cg->name);
    const auto reach = shader_reachable(*g);
    if (reach.empty())
        return fail("shader_dead_node_prune: shader graph '" + g->name +
                    "' has no output node; nothing is provably dead");
    json removed_names = json::array();
    for (size_t i = 0; i < g->nodes.size(); ++i)
        if (!reach.count(static_cast<int>(i))) removed_names.push_back(g->nodes[i].name);
    const int before = static_cast<int>(g->nodes.size());
    std::map<int, int> remap;
    std::vector<ShaderNode> kept;
    for (size_t i = 0; i < g->nodes.size(); ++i) {
        if (!reach.count(static_cast<int>(i))) continue;
        remap[static_cast<int>(i)] = static_cast<int>(kept.size());
        kept.push_back(g->nodes[i]);
    }
    for (ShaderNode& n : kept)
        for (SockIn& in : n.inputs)
            if (in.linked()) {
                auto it = remap.find(in.link_node);
                in.link_node = it == remap.end() ? -1 : it->second;
            }
    g->nodes = std::move(kept);
    return ok({{"graph", g->name}, {"model", kModel}, {"nodes_before", before},
               {"nodes_after", static_cast<int>(g->nodes.size())},
               {"removed", removed_names},
               {"removed_count", static_cast<int>(removed_names.size())}},
              "dead shader nodes pruned");
}

NodeDomainResult graph_link_repair_op(Scene& s, const json& op) {
    std::string err;
    const NodeGraph* cg = need_graph(s, op, err);
    if (!cg) return fail("graph_link_repair: " + err);
    NodeGraph* g = s.graph_named(cg->name);
    const int issues_before = static_cast<int>(graph_socket_issues(s, *g).size());
    json repaired = json::array();
    for (GraphNode& n : g->nodes) {
        const auto spec = expected_inputs(s, n);
        std::map<std::string, SockValue::Type> want;
        for (const auto& p : spec) want[p.first] = p.second;
        for (SockIn& in : n.inputs) {
            if (!in.linked()) continue;
            std::string why;
            if (in.link_node < 0 ||
                in.link_node >= static_cast<int>(g->nodes.size())) {
                why = "dangling_link";
            } else if (want.count(in.name)) {
                const std::string have =
                    graph_output_type(g->nodes[static_cast<size_t>(in.link_node)].type);
                if (!have.empty() &&
                    !type_compatible(have == "float" ? SockValue::Type::Float
                                     : have == "vec3" ? SockValue::Type::Vec3
                                                      : SockValue::Type::Mesh,
                                     want[in.name]))
                    why = "link_type_mismatch";
            }
            if (!why.empty()) {
                repaired.push_back({{"node", n.name}, {"socket", in.name},
                                    {"reason", why}});
                in.link_node = -1;  // literal underneath is restored
            }
        }
    }
    const int issues_after = static_cast<int>(graph_socket_issues(s, *g).size());
    return ok({{"graph", g->name}, {"model", kModel}, {"repaired", repaired},
               {"repaired_count", static_cast<int>(repaired.size())},
               {"issues_before", issues_before}, {"issues_after", issues_after}},
              "bad graph links repaired; literals restored");
}

NodeDomainResult shader_link_repair_op(Scene& s, const json& op) {
    std::string err;
    const ShaderGraph* cg = need_shader(s, op, err);
    if (!cg) return fail("shader_link_repair: " + err);
    ShaderGraph* g = s.shader_named(cg->name);
    const int issues_before = static_cast<int>(shader_socket_issues(*g).size());
    json repaired = json::array();
    for (ShaderNode& n : g->nodes) {
        const auto spec = shader_node_inputs(n.type);
        std::map<std::string, SockValue> defs;
        for (const auto& p : spec) defs[p.first] = p.second;
        for (SockIn& in : n.inputs) {
            if (!in.linked()) continue;
            std::string why;
            if (in.link_node < 0 ||
                in.link_node >= static_cast<int>(g->nodes.size())) {
                why = "dangling_link";
            } else if (defs.count(in.name)) {
                const std::string have = shader_node_output_kind(
                    g->nodes[static_cast<size_t>(in.link_node)].type);
                const std::string want_kind =
                    shader_socket_kind(n.type, in.name, defs[in.name]);
                const bool mix_flex = n.type == "mix" &&
                                      (in.name == "a" || in.name == "b") &&
                                      (have == "float" || have == "vec3");
                if (!have.empty() && !mix_flex && have != want_kind)
                    why = "link_type_mismatch";
            }
            if (!why.empty()) {
                repaired.push_back({{"node", n.name}, {"socket", in.name},
                                    {"reason", why}});
                in.link_node = -1;
            }
        }
    }
    const int issues_after = static_cast<int>(shader_socket_issues(*g).size());
    return ok({{"graph", g->name}, {"model", kModel}, {"repaired", repaired},
               {"repaired_count", static_cast<int>(repaired.size())},
               {"issues_before", issues_before}, {"issues_after", issues_after}},
              "bad shader links repaired; literals restored");
}

NodeDomainResult graph_domain_repair_pass_op(Scene& s, const json& op) {
    (void)op;
    const json before = domain_summary(s);
    int links_repaired = 0, nodes_pruned = 0;
    std::vector<std::string> graph_names, shader_names;
    for (const NodeGraph& g : s.graphs) graph_names.push_back(g.name);
    for (const ShaderGraph& g : s.shaders) shader_names.push_back(g.name);
    for (const std::string& n : graph_names) {
        NodeDomainResult r = graph_link_repair_op(s, {{"graph", n}});
        if (r.ok) links_repaired += r.data.value("repaired_count", 0);
        r = graph_dead_node_prune_op(s, {{"graph", n}});
        if (r.ok) nodes_pruned += r.data.value("removed_count", 0);
    }
    for (const std::string& n : shader_names) {
        NodeDomainResult r = shader_link_repair_op(s, {{"graph", n}});
        if (r.ok) links_repaired += r.data.value("repaired_count", 0);
        r = shader_dead_node_prune_op(s, {{"graph", n}});
        if (r.ok) nodes_pruned += r.data.value("removed_count", 0);
    }
    const json after = domain_summary(s);
    return ok({{"model", kModel}, {"before", before}, {"after", after},
               {"links_repaired", links_repaired}, {"nodes_pruned", nodes_pruned},
               {"healthy", after.value("healthy", false)}},
              "node-graph domain repair pass complete");
}


// ---- v8 slice 8: node graphs round 2 --------------------------------
// Output sensitivity, equivalence and determinism judged by really
// evaluating copies; scene-reference audit (add_collection /
// read_viewlayers territory: scene_mesh, group and shader-texture
// references naming missing targets); group instance census;
// shader equivalence/sensitivity. Zone placement verbs stay struck
// (v7 header): repeat/closure territory is measured as parameter
// sensitivity and equivalence of evaluated output, not editor state.
namespace {

const char* kModel2 =
    "measured by really evaluating graph/shader copies through "
    "evaluate_graph_in / shader_evaluate (scene untouched); vertex "
    "distance is a capped sampled measure, stated per report; "
    "reference audit is static over stored names";

double num2(const json& op, const char* k, double d) {
    return op.contains(k) && op[k].is_number() ? op[k].get<double>() : d;
}

struct MeshMeasure {
    bool ok = false;
    std::string error, failed_node;
    int faces = 0, verts = 0, nodes_evaluated = 0;
    double volume = 0.0, area = 0.0, diag = 0.0;
    Vec3 bmin{0, 0, 0}, bmax{0, 0, 0}, centroid{0, 0, 0};
    std::string hash;
};

std::string mesh_hash(const Mesh& m) {
    uint64_t h = 1469598103934665603ull;
    auto mix = [&](uint64_t v) {
        for (int i = 0; i < 8; ++i) {
            h ^= (v >> (i * 8)) & 0xffu;
            h *= 1099511628211ull;
        }
    };
    for (Vec3 p : m.positions) {
        uint32_t bx, by, bz;
        std::memcpy(&bx, &p.x, 4);
        std::memcpy(&by, &p.y, 4);
        std::memcpy(&bz, &p.z, 4);
        mix(bx); mix(by); mix(bz);
    }
    for (const Face& f : m.faces) {
        mix(f.v.size());
        for (uint32_t v : f.v) mix(v);
    }
    char buf[17];
    std::snprintf(buf, sizeof(buf), "%016llx",
                  static_cast<unsigned long long>(h));
    return buf;
}

MeshMeasure measure_result(const GraphResult& r) {
    MeshMeasure m;
    m.ok = r.ok;
    m.error = r.error;
    m.failed_node = r.failed_node;
    m.nodes_evaluated = r.nodes_evaluated;
    if (!r.ok) return m;
    m.faces = r.stats.faces;
    m.verts = r.stats.verts;
    m.volume = std::fabs(r.stats.signed_volume);
    m.area = r.stats.surface_area;
    m.hash = mesh_hash(r.mesh);
    if (!r.mesh.positions.empty()) {
        m.bmin = m.bmax = r.mesh.positions[0];
        double sx = 0, sy = 0, sz = 0;
        for (Vec3 p : r.mesh.positions) {
            m.bmin.x = std::min(m.bmin.x, p.x);
            m.bmin.y = std::min(m.bmin.y, p.y);
            m.bmin.z = std::min(m.bmin.z, p.z);
            m.bmax.x = std::max(m.bmax.x, p.x);
            m.bmax.y = std::max(m.bmax.y, p.y);
            m.bmax.z = std::max(m.bmax.z, p.z);
            sx += p.x; sy += p.y; sz += p.z;
        }
        const double n = static_cast<double>(r.mesh.positions.size());
        m.centroid = {static_cast<float>(sx / n), static_cast<float>(sy / n),
                      static_cast<float>(sz / n)};
        const Vec3 d = m.bmax - m.bmin;
        m.diag = std::sqrt(double(d.x) * d.x + double(d.y) * d.y +
                           double(d.z) * d.z);
    }
    return m;
}

json measure_json(const MeshMeasure& m) {
    json d = {{"evaluated", m.ok},
              {"error", m.error},
              {"failed_node", m.failed_node},
              {"nodes_evaluated", m.nodes_evaluated}};
    if (m.ok) {
        d["faces"] = m.faces;
        d["verts"] = m.verts;
        d["volume"] = m.volume;
        d["surface_area"] = m.area;
        d["bounds_min"] = json::array({m.bmin.x, m.bmin.y, m.bmin.z});
        d["bounds_max"] = json::array({m.bmax.x, m.bmax.y, m.bmax.z});
        d["bounds_diag"] = m.diag;
        d["centroid"] = json::array({m.centroid.x, m.centroid.y, m.centroid.z});
        d["geometry_hash"] = m.hash;
    }
    return d;
}

GraphResult eval_copy(const Scene& s, const NodeGraph& copy) {
    std::vector<NodeGraph> all = s.graphs;
    for (NodeGraph& a : all)
        if (a.name == copy.name) a = copy;
    return evaluate_graph_in(all, copy, -1, &s);
}

bool apply_param(NodeGraph& copy, const GraphParam& p, const SockValue& v) {
    GraphNode* tn = copy.node_at(copy.find_node(p.node));
    if (!tn) return false;
    for (SockIn& in : tn->inputs)
        if (in.name == p.socket) {
            in.literal = v;
            in.literal_set = true;
            return true;
        }
    return false;
}

double vec_dist(Vec3 a, Vec3 b) {
    const Vec3 d = a - b;
    return std::sqrt(double(d.x) * d.x + double(d.y) * d.y + double(d.z) * d.z);
}

json material_json2(const Scene& s, const Material& m) {
    auto tex_name = [&](int idx) {
        return idx >= 0 && idx < static_cast<int>(s.textures.size())
                   ? json(s.textures[static_cast<size_t>(idx)].name)
                   : json(nullptr);
    };
    return {{"base_color", json::array({m.albedo.x, m.albedo.y, m.albedo.z})},
            {"metallic", m.metallic},
            {"roughness", m.roughness},
            {"emissive", m.emission},
            {"opacity", m.opacity},
            {"sss", m.sss},
            {"transmission", m.transmission},
            {"ior", m.ior},
            {"normal_scale", m.normal_scale},
            {"occlusion_strength", m.occlusion_strength},
            {"tex_base_color", tex_name(m.tex_base_color)},
            {"tex_metallic_roughness", tex_name(m.tex_metallic_roughness)},
            {"tex_normal", tex_name(m.tex_normal)},
            {"tex_occlusion", tex_name(m.tex_occlusion)},
            {"tex_emissive", tex_name(m.tex_emissive)}};
}

// Max scalar-field movement between two materials (albedo as a
// vector distance); texture-slot changes are reported separately.
double material_movement(const Material& a, const Material& b) {
    double m = vec_dist(a.albedo, b.albedo);
    m = std::max(m, double(std::fabs(a.metallic - b.metallic)));
    m = std::max(m, double(std::fabs(a.roughness - b.roughness)));
    m = std::max(m, double(std::fabs(a.emission - b.emission)));
    m = std::max(m, double(std::fabs(a.opacity - b.opacity)));
    m = std::max(m, double(std::fabs(a.sss - b.sss)));
    m = std::max(m, double(std::fabs(a.transmission - b.transmission)));
    m = std::max(m, double(std::fabs(a.ior - b.ior)));
    m = std::max(m, double(std::fabs(a.normal_scale - b.normal_scale)));
    m = std::max(m, double(std::fabs(a.occlusion_strength -
                                     b.occlusion_strength)));
    return m;
}

}  // namespace

NodeDomainResult graph_output_sensitivity_report_op(const Scene& s,
                                                    const json& op) {
    std::string err;
    const NodeGraph* g = need_graph(s, op, err);
    if (!g) return fail("graph_output_sensitivity_report: " + err);
    const double delta = num2(op, "delta", 0.1);
    if (!std::isfinite(delta) || delta <= 0.0)
        return fail("graph_output_sensitivity_report: delta must be positive");
    struct Probe { const GraphParam* p; int axis; };
    std::vector<Probe> probes;
    json skipped = json::array();
    for (const GraphParam& p : g->params) {
        if (p.type == SockValue::Type::Float || p.type == SockValue::Type::Int)
            probes.push_back({&p, -1});
        else if (p.type == SockValue::Type::Vec3)
            for (int a = 0; a < 3; ++a) probes.push_back({&p, a});
        else
            skipped.push_back({{"param", p.name}, {"type", type_name(p.type)}});
    }
    if (probes.empty())
        return fail("graph_output_sensitivity_report: graph '" + g->name +
                    "' exposes no numeric parameters to perturb; expose "
                    "one with graph_param");
    if (probes.size() > 64)
        return fail("graph_output_sensitivity_report: at most 64 numeric "
                    "parameter probes per report");
    const MeshMeasure base = measure_result(eval_copy(s, *g));
    json rows = json::array(), inert = json::array();
    for (const Probe& probe : probes) {
        const GraphParam& p = *probe.p;
        const double step =
            p.type == SockValue::Type::Int
                ? std::max(1.0, std::round(delta))
                : delta;
        auto perturbed = [&](double sign) {
            NodeGraph copy = *g;
            SockValue v = p.def;
            if (p.type == SockValue::Type::Int)
                v = SockValue::of_int(p.def.i +
                                      static_cast<int>(sign * step));
            else if (p.type == SockValue::Type::Float)
                v = SockValue::of_float(
                    static_cast<float>(p.def.f + sign * step));
            else {
                Vec3 vec = p.def.v;
                if (probe.axis == 0) vec.x += static_cast<float>(sign * step);
                else if (probe.axis == 1) vec.y += static_cast<float>(sign * step);
                else vec.z += static_cast<float>(sign * step);
                v = SockValue::of_vec3(vec);
            }
            if (!apply_param(copy, p, v)) {
                GraphResult r;
                r.ok = false;
                r.error = "parameter binds a socket that does not exist";
                return measure_result(r);
            }
            return measure_result(eval_copy(s, copy));
        };
        const MeshMeasure plus = perturbed(1.0);
        const MeshMeasure minus = perturbed(-1.0);
        json row = {{"param", p.name},
                    {"type", type_name(p.type)},
                    {"axis", probe.axis},
                    {"delta", step},
                    {"plus", measure_json(plus)},
                    {"minus", measure_json(minus)}};
        bool is_inert = false;
        if (plus.ok && minus.ok) {
            const double vol_gain = (plus.volume - minus.volume) / (2.0 * step);
            const double centroid_move = vec_dist(plus.centroid, minus.centroid);
            const double diag_move = std::fabs(plus.diag - minus.diag);
            row["volume_gain_per_unit"] = vol_gain;
            row["volume_range"] = std::fabs(plus.volume - minus.volume);
            row["centroid_movement"] = centroid_move;
            row["bounds_diag_movement"] = diag_move;
            row["faces_plus"] = plus.faces;
            row["faces_minus"] = minus.faces;
            is_inert = std::fabs(plus.volume - minus.volume) <= 1e-12 &&
                       centroid_move <= 1e-12 && diag_move <= 1e-12 &&
                       plus.faces == minus.faces && plus.verts == minus.verts;
        }
        row["inert"] = is_inert;
        if (is_inert)
            inert.push_back(probe.axis >= 0
                                ? p.name + "[" + std::to_string(probe.axis) + "]"
                                : p.name);
        rows.push_back(row);
    }
    return ok({{"graph", g->name},
               {"delta", delta},
               {"baseline", measure_json(base)},
               {"probes", rows},
               {"inert_params", inert},
               {"skipped_non_numeric_params", skipped},
               {"model", kModel2}},
              "exposed-parameter sensitivity measured; inert named; "
              "scene untouched");
}

NodeDomainResult graph_equivalence_report_op(const Scene& s, const json& op) {
    std::string err;
    const NodeGraph* a = need_graph(s, op, err);
    if (!a) return fail("graph_equivalence_report: " + err);
    const std::string other =
        str(op, "other", str(op, "b", str(op, "param")));
    if (other.empty())
        return fail("graph_equivalence_report: name the other graph");
    const NodeGraph* b = s.graph_named(other);
    if (!b)
        return fail("graph_equivalence_report: no graph named '" + other + "'");
    const double tol = num2(op, "tolerance", 1e-6);
    if (!std::isfinite(tol) || tol < 0.0)
        return fail("graph_equivalence_report: tolerance must be >= 0");
    const GraphResult ra = eval_copy(s, *a);
    const GraphResult rb = eval_copy(s, *b);
    const MeshMeasure ma = measure_result(ra);
    const MeshMeasure mb = measure_result(rb);
    json d = {{"graph", a->name},
              {"other", b->name},
              {"same_graph", a->name == b->name},
              {"tolerance", tol},
              {"a", measure_json(ma)},
              {"b", measure_json(mb)},
              {"model", kModel2}};
    if (!ma.ok || !mb.ok) {
        d["equivalent"] = false;
        d["identical_topology"] = false;
        return ok(d, "a graph does not evaluate; failure named, "
                     "equivalence not claimed");
    }
    // Sampled symmetric vertex distance (capped strides, stated).
    auto sampled_distance = [](const std::vector<Vec3>& from,
                               const std::vector<Vec3>& to,
                               double& mean_out, int& sampled_out) {
        mean_out = 0.0;
        sampled_out = 0;
        if (from.empty() || to.empty()) return 0.0;
        const size_t stride_from =
            std::max<size_t>(1, from.size() / 512);
        const size_t stride_to = std::max<size_t>(1, to.size() / 2048);
        double worst = 0.0, sum = 0.0;
        for (size_t i = 0; i < from.size(); i += stride_from) {
            double best = 1e300;
            for (size_t j = 0; j < to.size(); j += stride_to)
                best = std::min(best, vec_dist(from[i], to[j]));
            worst = std::max(worst, best);
            sum += best;
            ++sampled_out;
        }
        mean_out = sampled_out ? sum / sampled_out : 0.0;
        return worst;
    };
    double mean_ab = 0, mean_ba = 0;
    int sampled_ab = 0, sampled_ba = 0;
    const double haus_ab = sampled_distance(ra.mesh.positions, rb.mesh.positions,
                                            mean_ab, sampled_ab);
    const double haus_ba = sampled_distance(rb.mesh.positions, ra.mesh.positions,
                                            mean_ba, sampled_ba);
    const double hausdorff = std::max(haus_ab, haus_ba);
    const double vol_diff = std::fabs(ma.volume - mb.volume);
    const double area_diff = std::fabs(ma.area - mb.area);
    const double centroid_dist = vec_dist(ma.centroid, mb.centroid);
    d["faces_diff"] = std::abs(ma.faces - mb.faces);
    d["verts_diff"] = std::abs(ma.verts - mb.verts);
    d["volume_diff"] = vol_diff;
    d["surface_area_diff"] = area_diff;
    d["bounds_diag_diff"] = std::fabs(ma.diag - mb.diag);
    d["centroid_distance"] = centroid_dist;
    d["sampled_hausdorff"] = hausdorff;
    d["sampled_mean_distance"] = std::max(mean_ab, mean_ba);
    d["sampled_vertices"] = sampled_ab + sampled_ba;
    d["identical_geometry_hash"] = ma.hash == mb.hash;
    d["identical_topology"] = ma.faces == mb.faces && ma.verts == mb.verts;
    d["equivalent"] = hausdorff <= tol && vol_diff <= tol &&
                      centroid_dist <= tol;
    return ok(d, "graph equivalence measured on evaluated copies");
}

NodeDomainResult graph_determinism_report_op(const Scene& s, const json& op) {
    std::string err;
    const NodeGraph* g = need_graph(s, op, err);
    if (!g) return fail("graph_determinism_report: " + err);
    const int runs = static_cast<int>(num2(op, "runs", 2));
    if (runs < 2 || runs > 8)
        return fail("graph_determinism_report: runs must be in [2,8]");
    json rows = json::array();
    std::string first_hash;
    bool identical = true, all_ok = true;
    int divergence = -1;
    for (int i = 0; i < runs; ++i) {
        const MeshMeasure m = measure_result(eval_copy(s, *g));
        json row = measure_json(m);
        row["run"] = i;
        rows.push_back(row);
        if (!m.ok) { all_ok = false; identical = false; continue; }
        if (i == 0) first_hash = m.hash;
        else if (m.hash != first_hash) {
            identical = false;
            if (divergence < 0) divergence = i;
        }
    }
    return ok({{"graph", g->name},
               {"runs", rows},
               {"run_count", runs},
               {"all_evaluated", all_ok},
               {"identical", identical && all_ok},
               {"geometry_hash", first_hash},
               {"first_divergence_run",
                divergence >= 0 ? json(divergence) : json(nullptr)},
               {"model", kModel2}},
              identical && all_ok
                  ? "graph evaluation is deterministic across runs"
                  : "graph evaluation diverged or failed; run named");
}

NodeDomainResult graph_scene_reference_audit_op(const Scene& s,
                                                const json& op) {
    const std::string only = graph_name(op);
    if (!only.empty() && !s.graph_named(only) && !s.shader_named(only))
        return fail("graph_scene_reference_audit: no graph or shader "
                    "graph named '" + only + "'");
    json refs = json::array(), missing = json::array();
    auto add_ref = [&](const std::string& kind, const std::string& graph,
                       const std::string& node, const std::string& socket,
                       const std::string& target, bool exists,
                       bool reachable) {
        json row = {{"kind", kind},
                    {"graph", graph},
                    {"node", node},
                    {"socket", socket},
                    {"target", target},
                    {"exists", exists},
                    {"reachable_from_output", reachable}};
        refs.push_back(row);
        if (!exists) missing.push_back(row);
    };
    for (const NodeGraph& g : s.graphs) {
        if (!only.empty() && g.name != only) continue;
        const auto reach = reachable_from_output(g);
        for (size_t i = 0; i < g.nodes.size(); ++i) {
            const GraphNode& n = g.nodes[i];
            const bool reachable = reach.count(static_cast<int>(i)) > 0;
            if (n.type == "group") {
                add_ref("group_target", g.name, n.name, "", n.target_graph,
                        s.graph_named(n.target_graph) != nullptr, reachable);
            } else if (graph_canonical_node_type(n.type) == "scene_mesh") {
                std::string target;
                bool linked = false;
                for (const SockIn& in : n.inputs)
                    if (in.name == "name") {
                        target = in.literal.s;
                        linked = in.linked();
                    }
                bool exists = false;
                for (const Mesh& m : s.meshes) exists = exists || m.name == target;
                for (const Node& nd : s.nodes)
                    exists = exists || (nd.name == target &&
                                        nd.type == NodeType::Mesh &&
                                        nd.mesh >= 0 &&
                                        nd.mesh < static_cast<int>(s.meshes.size()));
                add_ref(linked ? "scene_mesh_linked_name" : "scene_mesh",
                        g.name, n.name, "name", target, exists && !linked,
                        reachable);
            }
        }
    }
    for (const ShaderGraph& g : s.shaders) {
        if (!only.empty() && g.name != only) continue;
        const auto reach = shader_reachable(g);
        for (size_t i = 0; i < g.nodes.size(); ++i) {
            const ShaderNode& n = g.nodes[i];
            const bool reachable = reach.count(static_cast<int>(i)) > 0;
            for (const SockIn& in : n.inputs) {
                const bool texture_socket =
                    (n.type == "texture" && in.name == "texture") ||
                    (n.type == "normal_map" && in.name == "texture") ||
                    (n.type == "output" &&
                     (in.name == "normal" ||
                      (in.name.size() > 4 &&
                       in.name.substr(in.name.size() - 4) == "_tex")));
                if (!texture_socket || in.linked() || in.literal.s.empty())
                    continue;
                bool exists = false;
                for (const Texture& t : s.textures)
                    exists = exists || t.name == in.literal.s;
                add_ref("shader_texture", g.name, n.name, in.name,
                        in.literal.s, exists, reachable);
            }
        }
    }
    return ok({{"references", refs},
               {"reference_count", static_cast<int>(refs.size())},
               {"missing", missing},
               {"missing_count", static_cast<int>(missing.size())},
               {"healthy", missing.empty()},
               {"model", kModel2}},
              missing.empty()
                  ? "every scene reference resolves"
                  : "scene references naming missing targets are named");
}

NodeDomainResult graph_instance_census_report_op(const Scene& s,
                                                 const json& op) {
    (void)op;
    // Longest group-instantiation chain starting at a graph,
    // cycle-safe; recursion is named, never looped on.
    std::function<std::pair<int, bool>(const std::string&, std::set<std::string>&)>
        depth = [&](const std::string& name,
                    std::set<std::string>& visiting) -> std::pair<int, bool> {
        const NodeGraph* g = s.graph_named(name);
        if (!g) return {0, false};
        if (!visiting.insert(name).second) return {0, true};
        int best = 0;
        bool recursive = false;
        for (const GraphNode& n : g->nodes) {
            if (n.type != "group") continue;
            if (!s.graph_named(n.target_graph)) continue;
            const auto sub = depth(n.target_graph, visiting);
            best = std::max(best, 1 + sub.first);
            recursive = recursive || sub.second;
        }
        visiting.erase(name);
        return {best, recursive};
    };
    json rows = json::array(), unused = json::array(),
         recursive_graphs = json::array(), missing = json::array();
    int total_group_nodes = 0, max_depth = 0;
    for (const NodeGraph& g : s.graphs) {
        json users = json::array();
        int out_count = 0;
        for (const NodeGraph& other : s.graphs)
            for (const GraphNode& n : other.nodes) {
                if (n.type != "group") continue;
                if (other.name == g.name) {
                    ++out_count;
                    if (!s.graph_named(n.target_graph))
                        missing.push_back({{"from_graph", g.name},
                                           {"node", n.name},
                                           {"target", n.target_graph}});
                }
                if (n.target_graph == g.name)
                    users.push_back({{"from_graph", other.name},
                                     {"node", n.name}});
            }
        total_group_nodes += out_count;
        std::set<std::string> visiting;
        const auto [d, recursive] = depth(g.name, visiting);
        max_depth = std::max(max_depth, d);
        if (recursive) recursive_graphs.push_back(g.name);
        const bool unused_as_group = users.empty();
        if (unused_as_group) unused.push_back(g.name);
        rows.push_back({{"graph", g.name},
                        {"nodes", static_cast<int>(g.nodes.size())},
                        {"params", static_cast<int>(g.params.size())},
                        {"instances_in", static_cast<int>(users.size())},
                        {"users", users},
                        {"instances_out", out_count},
                        {"group_depth", d},
                        {"recursive", recursive},
                        {"unused_as_group", unused_as_group}});
    }
    return ok({{"graphs", rows},
               {"graph_count", static_cast<int>(s.graphs.size())},
               {"total_group_nodes", total_group_nodes},
               {"max_group_depth", max_depth},
               {"unused_as_group", unused},
               {"recursive_graphs", recursive_graphs},
               {"missing_targets", missing},
               {"healthy", missing.empty() && recursive_graphs.empty()},
               {"model", kModel2}},
              "group instances censused across every graph; unused "
              "means unused as a group, not dead");
}

NodeDomainResult shader_equivalence_report_op(const Scene& s, const json& op) {
    std::string err;
    const ShaderGraph* a = need_shader(s, op, err);
    if (!a) return fail("shader_equivalence_report: " + err);
    const std::string other =
        str(op, "other", str(op, "b", str(op, "param")));
    if (other.empty())
        return fail("shader_equivalence_report: name the other shader graph");
    const ShaderGraph* b = s.shader_named(other);
    if (!b)
        return fail("shader_equivalence_report: no shader graph named '" +
                    other + "'");
    const double tol = num2(op, "tolerance", 1e-6);
    if (!std::isfinite(tol) || tol < 0.0)
        return fail("shader_equivalence_report: tolerance must be >= 0");
    const ShaderEvalResult ra = shader_evaluate(s, *a, Material{});
    const ShaderEvalResult rb = shader_evaluate(s, *b, Material{});
    json d = {{"graph", a->name},
              {"other", b->name},
              {"same_graph", a->name == b->name},
              {"tolerance", tol},
              {"a_evaluated", ra.ok},
              {"a_error", ra.error},
              {"b_evaluated", rb.ok},
              {"b_error", rb.error},
              {"model", kModel2}};
    if (!ra.ok || !rb.ok) {
        d["equivalent"] = false;
        return ok(d, "a shader graph does not evaluate; failure named, "
                     "equivalence not claimed");
    }
    d["a_material"] = material_json2(s, ra.material);
    d["b_material"] = material_json2(s, rb.material);
    json diffs = json::object(), differing = json::array();
    auto field = [&](const char* name, double diff) {
        diffs[name] = diff;
        if (diff > tol) differing.push_back(name);
    };
    field("base_color", vec_dist(ra.material.albedo, rb.material.albedo));
    field("metallic", std::fabs(ra.material.metallic - rb.material.metallic));
    field("roughness", std::fabs(ra.material.roughness - rb.material.roughness));
    field("emissive", std::fabs(ra.material.emission - rb.material.emission));
    field("opacity", std::fabs(ra.material.opacity - rb.material.opacity));
    field("sss", std::fabs(ra.material.sss - rb.material.sss));
    field("transmission",
          std::fabs(ra.material.transmission - rb.material.transmission));
    field("ior", std::fabs(ra.material.ior - rb.material.ior));
    field("normal_scale",
          std::fabs(ra.material.normal_scale - rb.material.normal_scale));
    field("occlusion_strength",
          std::fabs(ra.material.occlusion_strength -
                    rb.material.occlusion_strength));
    auto tex_field = [&](const char* name, int x, int y) {
        diffs[name] = x == y ? 0 : 1;
        if (x != y) differing.push_back(name);
    };
    tex_field("tex_base_color", ra.material.tex_base_color,
              rb.material.tex_base_color);
    tex_field("tex_metallic_roughness", ra.material.tex_metallic_roughness,
              rb.material.tex_metallic_roughness);
    tex_field("tex_normal", ra.material.tex_normal, rb.material.tex_normal);
    tex_field("tex_occlusion", ra.material.tex_occlusion,
              rb.material.tex_occlusion);
    tex_field("tex_emissive", ra.material.tex_emissive,
              rb.material.tex_emissive);
    d["field_diffs"] = diffs;
    d["differing_fields"] = differing;
    d["max_movement"] = material_movement(ra.material, rb.material);
    d["equivalent"] = differing.empty();
    return ok(d, "shader equivalence measured on evaluated materials");
}

NodeDomainResult shader_sensitivity_report_op(const Scene& s, const json& op) {
    std::string err;
    const ShaderGraph* g = need_shader(s, op, err);
    if (!g) return fail("shader_sensitivity_report: " + err);
    const double delta = num2(op, "delta", 0.05);
    if (!std::isfinite(delta) || delta <= 0.0)
        return fail("shader_sensitivity_report: delta must be positive");
    struct Probe { int node; std::string socket; int axis; };
    std::vector<Probe> probes;
    for (size_t i = 0; i < g->nodes.size(); ++i)
        for (const SockIn& in : g->nodes[i].inputs) {
            if (in.linked() || !in.literal_set) continue;
            if (in.literal.type == SockValue::Type::Float ||
                in.literal.type == SockValue::Type::Int)
                probes.push_back({static_cast<int>(i), in.name, -1});
            else if (in.literal.type == SockValue::Type::Vec3)
                for (int a = 0; a < 3; ++a)
                    probes.push_back({static_cast<int>(i), in.name, a});
        }
    if (probes.empty())
        return fail("shader_sensitivity_report: shader graph '" + g->name +
                    "' has no declared numeric literal inputs to perturb");
    if (probes.size() > 128)
        return fail("shader_sensitivity_report: at most 128 literal "
                    "probes per report");
    const auto reach = shader_reachable(*g);
    const ShaderEvalResult base = shader_evaluate(s, *g, Material{});
    json rows = json::array(), inert = json::array();
    for (const Probe& probe : probes) {
        const ShaderNode& node = g->nodes[static_cast<size_t>(probe.node)];
        auto perturbed = [&](double sign) {
            ShaderGraph copy = *g;
            for (SockIn& in : copy.nodes[static_cast<size_t>(probe.node)].inputs) {
                if (in.name != probe.socket) continue;
                if (in.literal.type == SockValue::Type::Vec3) {
                    Vec3 v = in.literal.v;
                    if (probe.axis == 0) v.x += static_cast<float>(sign * delta);
                    else if (probe.axis == 1) v.y += static_cast<float>(sign * delta);
                    else v.z += static_cast<float>(sign * delta);
                    in.literal = SockValue::of_vec3(v);
                } else if (in.literal.type == SockValue::Type::Int) {
                    in.literal = SockValue::of_int(
                        in.literal.i + static_cast<int>(sign *
                            std::max(1.0, std::round(delta))));
                } else {
                    in.literal = SockValue::of_float(
                        static_cast<float>(in.literal.f + sign * delta));
                }
            }
            return shader_evaluate(s, copy, Material{});
        };
        const ShaderEvalResult plus = perturbed(1.0);
        const ShaderEvalResult minus = perturbed(-1.0);
        json row = {{"node", node.name},
                    {"socket", probe.socket},
                    {"axis", probe.axis},
                    {"reachable_from_output", reach.count(probe.node) > 0},
                    {"plus_evaluated", plus.ok},
                    {"plus_error", plus.error},
                    {"minus_evaluated", minus.ok},
                    {"minus_error", minus.error}};
        bool is_inert = false;
        if (base.ok && plus.ok && minus.ok) {
            const double move_plus =
                material_movement(base.material, plus.material);
            const double move_minus =
                material_movement(base.material, minus.material);
            row["movement_plus"] = move_plus;
            row["movement_minus"] = move_minus;
            row["gain_per_unit"] =
                material_movement(plus.material, minus.material) /
                (2.0 * delta);
            is_inert = move_plus <= 1e-12 && move_minus <= 1e-12;
        }
        row["inert"] = is_inert;
        if (is_inert)
            inert.push_back(node.name + "." + probe.socket +
                            (probe.axis >= 0
                                 ? "[" + std::to_string(probe.axis) + "]"
                                 : ""));
        rows.push_back(row);
    }
    json d = {{"graph", g->name},
              {"delta", delta},
              {"baseline_evaluated", base.ok},
              {"baseline_error", base.error},
              {"probes", rows},
              {"inert_literals", inert},
              {"model", kModel2}};
    if (base.ok) d["baseline_material"] = material_json2(s, base.material);
    return ok(d, "declared shader literal sensitivity measured; inert "
                 "named; scene untouched");
}

}  // namespace kiln
