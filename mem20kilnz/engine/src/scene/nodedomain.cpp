#include "nodedomain.hpp"

#include "scene.hpp"

#include <algorithm>
#include <cmath>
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

}  // namespace kiln
