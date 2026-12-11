// Material shader graph (v4.0 P5).
//
// A shader graph is one material expressed as nodes, evaluated to the same
// Material struct `set_material` writes — so a graph and the op sequence it
// stands for produce the same material, which is what makes the graph worth
// having rather than a second way to describe nothing. It is deliberately
// separate from the P9 op graph: op nodes wrap mesh operations and produce
// meshes, shader nodes produce values for the material model (a float, a
// colour, a texture reference, a normal-map binding).
//
// Evaluation is demand-driven from the single `output` node with explicit
// cycle detection. A failure names the node that failed and why, because
// the caller is usually an agent that has to correct itself from the
// message. Texture names must resolve to scene textures, and the factors
// a graph computes must be finite and in range — a graph that computes an
// impossible factor is refused, not clamped, because a material that
// silently means something else is a lying material.

#include "scene.hpp"

#include <cmath>
#include <set>

namespace kiln {
namespace {

// One value a shader node can produce. Texture and Normal carry a texture
// name; Normal also carries its scale. The material model has one UV set
// per material, so a texture value is a name until `shader_apply` resolves
// it to a scene texture index.
struct ShaderVal {
    enum class Kind { Float, Vec3, Texture, Normal };
    Kind kind = Kind::Float;
    float f = 0.0f;
    Vec3 v{0, 0, 0};
    std::string tex;
    float scale = 1.0f;

    static ShaderVal of_float(float x) {
        ShaderVal r;
        r.kind = Kind::Float;
        r.f = x;
        return r;
    }
    static ShaderVal of_vec3(Vec3 x) {
        ShaderVal r;
        r.kind = Kind::Vec3;
        r.v = x;
        return r;
    }
    static ShaderVal of_texture(std::string name) {
        ShaderVal r;
        r.kind = Kind::Texture;
        r.tex = std::move(name);
        return r;
    }
    static ShaderVal of_normal(std::string name, float scale) {
        ShaderVal r;
        r.kind = Kind::Normal;
        r.tex = std::move(name);
        r.scale = scale;
        return r;
    }
};

const char* kind_name(ShaderVal::Kind k) {
    switch (k) {
        case ShaderVal::Kind::Float: return "float";
        case ShaderVal::Kind::Vec3: return "vec3";
        case ShaderVal::Kind::Texture: return "texture";
        case ShaderVal::Kind::Normal: return "normal";
    }
    return "?";
}

struct ShaderDef {
    const char* type;
    const char* out_kind;  // "float", "vec3", "texture", "normal", "" (output)
    std::vector<std::pair<std::string, SockValue>> inputs;
};

const std::vector<ShaderDef>& registry() {
    static const std::vector<ShaderDef> defs = {
        {"value", "float", {{"value", SockValue::of_float(0.0f)}}},
        {"color", "vec3", {{"color", SockValue::of_vec3({1.0f, 1.0f, 1.0f})}}},
        {"texture", "texture", {{"texture", SockValue::of_string("")}}},
        {"mix",
         "vec3",
         {{"a", SockValue::of_vec3({0.0f, 0.0f, 0.0f})},
          {"b", SockValue::of_vec3({0.0f, 0.0f, 0.0f})},
          {"factor", SockValue::of_float(0.5f)}}},
        {"math",
         "float",
         {{"a", SockValue::of_float(0.0f)},
          {"b", SockValue::of_float(0.0f)},
          {"op", SockValue::of_string("add")}}},
        {"normal_map",
         "normal",
         {{"texture", SockValue::of_string("")},
          {"scale", SockValue::of_float(1.0f)}}},
        {"output",
         "",
         {{"base_color", SockValue::of_vec3({0.72f, 0.73f, 0.76f})},
          {"metallic", SockValue::of_float(0.0f)},
          {"roughness", SockValue::of_float(0.45f)},
          {"emissive", SockValue::of_float(0.0f)},
          {"opacity", SockValue::of_float(1.0f)},
          {"normal", SockValue::of_string("")},
          {"base_color_tex", SockValue::of_string("")},
          {"mr_tex", SockValue::of_string("")},
          {"occlusion_tex", SockValue::of_string("")},
          {"emissive_tex", SockValue::of_string("")}}},
    };
    return defs;
}

const ShaderDef* find_def(const std::string& type) {
    for (const ShaderDef& d : registry()) {
        if (d.type == type) return &d;
    }
    return nullptr;
}

bool finite3(Vec3 v) { return std::isfinite(v.x) && std::isfinite(v.y) && std::isfinite(v.z); }

std::string vec_str(Vec3 v) {
    return "(" + std::to_string(v.x) + ", " + std::to_string(v.y) + ", " +
           std::to_string(v.z) + ")";
}

// The evaluator: resolves one node at a time, demand-driven from the
// output node, with a visiting set for cycle detection.
struct Evaluator {
    const Scene& scene;
    const ShaderGraph& g;
    std::vector<int> state;  // 0 unvisited, 1 visiting, 2 done
    std::vector<int> stack;
    std::vector<ShaderVal> cache;
    std::vector<ShaderNodeOutcome> outcomes;
    std::string error;
    std::string failed;
    int count = 0;

    Evaluator(const Scene& s, const ShaderGraph& graph) : scene(s), g(graph) {
        state.assign(g.nodes.size(), 0);
        cache.assign(g.nodes.size(), ShaderVal());
        outcomes.assign(g.nodes.size(), ShaderNodeOutcome());
        for (size_t i = 0; i < g.nodes.size(); ++i) {
            outcomes[i].name = g.nodes[i].name;
            outcomes[i].type = g.nodes[i].type;
        }
    }

    // Resolve one input socket of a node: a link wins over the literal.
    bool resolve_input(const ShaderNode& n, const std::string& socket, ShaderVal& out) {
        const SockIn* sock = nullptr;
        for (const SockIn& candidate : n.inputs) {
            if (candidate.name == socket) {
                sock = &candidate;
                break;
            }
        }
        if (sock && sock->linked()) {
            if (!eval(sock->link_node)) return false;
            out = cache[static_cast<size_t>(sock->link_node)];
            return true;
        }
        if (sock) {
            return literal_to_val(n, socket, sock->literal, out);
        }
        // No socket stored (an older graph): fall back to the registry default.
        const SockValue def = shader_socket_default(n.type, socket);
        return literal_to_val(n, socket, def, out);
    }

    bool literal_to_val(const ShaderNode&, const std::string&, const SockValue& lit,
                        ShaderVal& out) {
        // A texture or normal socket's literal is a texture name; "" is unset.
        if (lit.type == SockValue::Type::String) {
            out = ShaderVal::of_texture(lit.s);
            return true;
        }
        if (lit.type == SockValue::Type::Vec3) {
            out = ShaderVal::of_vec3(lit.v);
            return true;
        }
        if (lit.type == SockValue::Type::Int) {
            out = ShaderVal::of_float(static_cast<float>(lit.i));
            return true;
        }
        out = ShaderVal::of_float(lit.f);
        return true;
    }

    bool eval(int idx) {
        if (idx < 0 || idx >= static_cast<int>(g.nodes.size())) {
            error = "no node at index " + std::to_string(idx);
            return false;
        }
        if (state[static_cast<size_t>(idx)] == 2) return true;
        if (state[static_cast<size_t>(idx)] == 1) {
            error = "cycle: node '" + g.nodes[static_cast<size_t>(idx)].name +
                    "' is already being evaluated";
            for (int s : stack) {
                if (s == idx) {
                    error += " (via '";
                    for (int t : stack) error += g.nodes[static_cast<size_t>(t)].name + "' -> '";
                    error += g.nodes[static_cast<size_t>(idx)].name + "')";
                    break;
                }
            }
            failed = g.nodes[static_cast<size_t>(idx)].name;
            return false;
        }
        const ShaderNode& n = g.nodes[static_cast<size_t>(idx)];
        const ShaderDef* def = find_def(n.type);
        if (!def) {
            error = "unknown node type '" + n.type + "'";
            failed = n.name;
            return false;
        }
        state[static_cast<size_t>(idx)] = 1;
        stack.push_back(idx);
        ShaderVal out;
        if (!run_node(n, *def, out)) {
            stack.pop_back();
            return false;
        }
        cache[static_cast<size_t>(idx)] = out;
        state[static_cast<size_t>(idx)] = 2;
        stack.pop_back();
        ++count;
        ShaderNodeOutcome& oc = outcomes[static_cast<size_t>(idx)];
        oc.evaluated = true;
        // The output node has no value of its own — its sockets are the
        // material — so it reports no kind, rather than a bogus float 0.
        oc.value_kind = n.type == "output" ? "" : kind_name(out.kind);
        oc.f = out.f;
        oc.v = out.v;
        oc.tex = out.tex;
        oc.scale = out.scale;
        return true;
    }

    bool run_node(const ShaderNode& n, const ShaderDef&, ShaderVal& out) {
        if (n.type == "output") {
            // The output node has no value of its own; it is resolved by
            // shader_evaluate, which reads its sockets directly.
            out = ShaderVal::of_float(0.0f);
            return true;
        }
        if (n.type == "value") {
            ShaderVal v;
            if (!resolve_input(n, "value", v)) return false;
            if (v.kind != ShaderVal::Kind::Float) {
                return fail_typed(n, "value", "float", v);
            }
            if (!std::isfinite(v.f)) return fail_nonfinite(n, "value");
            out = v;
            return true;
        }
        if (n.type == "color") {
            ShaderVal v;
            if (!resolve_input(n, "color", v)) return false;
            if (v.kind != ShaderVal::Kind::Vec3) {
                return fail_typed(n, "color", "vec3", v);
            }
            if (!finite3(v.v)) return fail_nonfinite(n, "color");
            out = v;
            return true;
        }
        if (n.type == "texture") {
            ShaderVal v;
            if (!resolve_input(n, "texture", v)) return false;
            if (v.kind != ShaderVal::Kind::Texture) {
                return fail_typed(n, "texture", "texture", v);
            }
            out = v;
            return true;
        }
        if (n.type == "mix") {
            ShaderVal a, b, f;
            if (!resolve_input(n, "a", a)) return false;
            if (!resolve_input(n, "b", b)) return false;
            if (!resolve_input(n, "factor", f)) return false;
            if (f.kind != ShaderVal::Kind::Float) {
                return fail_typed(n, "factor", "float", f);
            }
            if (!std::isfinite(f.f)) return fail_nonfinite(n, "factor");
            if (a.kind == ShaderVal::Kind::Float && b.kind == ShaderVal::Kind::Float) {
                if (!std::isfinite(a.f) || !std::isfinite(b.f)) return fail_nonfinite(n, "a/b");
                out = ShaderVal::of_float(a.f + (b.f - a.f) * f.f);
                return true;
            }
            if (a.kind == ShaderVal::Kind::Vec3 && b.kind == ShaderVal::Kind::Vec3) {
                if (!finite3(a.v) || !finite3(b.v)) return fail_nonfinite(n, "a/b");
                out = ShaderVal::of_vec3({a.v.x + (b.v.x - a.v.x) * f.f,
                                          a.v.y + (b.v.y - a.v.y) * f.f,
                                          a.v.z + (b.v.z - a.v.z) * f.f});
                return true;
            }
            error = "node '" + n.name + "' (mix): 'a' and 'b' must agree — got " +
                    std::string(kind_name(a.kind)) + " and " + kind_name(b.kind);
            failed = n.name;
            return false;
        }
        if (n.type == "math") {
            ShaderVal a, b, o;
            if (!resolve_input(n, "a", a)) return false;
            if (!resolve_input(n, "b", b)) return false;
            if (!resolve_input(n, "op", o)) return false;
            if (a.kind != ShaderVal::Kind::Float) return fail_typed(n, "a", "float", a);
            if (b.kind != ShaderVal::Kind::Float) return fail_typed(n, "b", "float", b);
            if (o.kind != ShaderVal::Kind::Texture) return fail_typed(n, "op", "string", o);
            const std::string& op = o.tex;
            float r = 0.0f;
            if (op == "add") {
                r = a.f + b.f;
            } else if (op == "sub") {
                r = a.f - b.f;
            } else if (op == "mul") {
                r = a.f * b.f;
            } else if (op == "div") {
                if (b.f == 0.0f) {
                    error = "node '" + n.name + "' (math): division by zero";
                    failed = n.name;
                    return false;
                }
                r = a.f / b.f;
            } else if (op == "min") {
                r = std::min(a.f, b.f);
            } else if (op == "max") {
                r = std::max(a.f, b.f);
            } else if (op == "pow") {
                r = std::pow(a.f, b.f);
            } else if (op == "invert") {
                r = 1.0f - a.f;
            } else {
                error = "node '" + n.name + "' (math): unknown op '" + op +
                        "' (add, sub, mul, div, min, max, pow, invert)";
                failed = n.name;
                return false;
            }
            if (!std::isfinite(r)) {
                error = "node '" + n.name + "' (math): '" + op + "' produced a non-finite value";
                failed = n.name;
                return false;
            }
            out = ShaderVal::of_float(r);
            return true;
        }
        if (n.type == "normal_map") {
            ShaderVal t, s;
            if (!resolve_input(n, "texture", t)) return false;
            if (!resolve_input(n, "scale", s)) return false;
            if (t.kind != ShaderVal::Kind::Texture) {
                return fail_typed(n, "texture", "texture", t);
            }
            if (s.kind != ShaderVal::Kind::Float) {
                return fail_typed(n, "scale", "float", s);
            }
            if (!std::isfinite(s.f)) return fail_nonfinite(n, "scale");
            out = ShaderVal::of_normal(t.tex, s.f);
            return true;
        }
        error = "unknown node type '" + n.type + "'";
        failed = n.name;
        return false;
    }

    bool fail_typed(const ShaderNode& n, const std::string& socket, const char* want,
                    const ShaderVal& got) {
        error = "node '" + n.name + "': socket '" + socket + "' needs a " + want + ", got " +
                kind_name(got.kind);
        failed = n.name;
        return false;
    }

    bool fail_nonfinite(const ShaderNode& n, const std::string& socket) {
        error = "node '" + n.name + "': socket '" + socket + "' is not finite";
        failed = n.name;
        return false;
    }
};

int find_texture(const Scene& scene, const std::string& name) {
    for (size_t i = 0; i < scene.textures.size(); ++i) {
        if (scene.textures[i].name == name) return static_cast<int>(i);
    }
    return -1;
}

}  // namespace

int ShaderGraph::find_node(const std::string& n) const {
    for (size_t i = 0; i < nodes.size(); ++i) {
        if (nodes[i].name == n) return static_cast<int>(i);
    }
    return -1;
}

ShaderNode* ShaderGraph::node_at(int i) {
    if (i < 0 || i >= static_cast<int>(nodes.size())) return nullptr;
    return &nodes[static_cast<size_t>(i)];
}

const ShaderNode* ShaderGraph::node_at(int i) const {
    if (i < 0 || i >= static_cast<int>(nodes.size())) return nullptr;
    return &nodes[static_cast<size_t>(i)];
}

ShaderGraph* Scene::shader_named(const std::string& n) {
    for (ShaderGraph& g : shaders) {
        if (g.name == n) return &g;
    }
    return nullptr;
}

const ShaderGraph* Scene::shader_named(const std::string& n) const {
    for (const ShaderGraph& g : shaders) {
        if (g.name == n) return &g;
    }
    return nullptr;
}

int Scene::find_shader(const std::string& n) const {
    for (size_t i = 0; i < shaders.size(); ++i) {
        if (shaders[i].name == n) return static_cast<int>(i);
    }
    return -1;
}

std::vector<std::string> shader_node_types() {
    std::vector<std::string> out;
    for (const ShaderDef& d : registry()) out.push_back(d.type);
    return out;
}

std::vector<std::pair<std::string, SockValue>> shader_node_inputs(const std::string& type) {
    const ShaderDef* d = find_def(type);
    if (!d) return {};
    return d->inputs;
}

SockValue shader_socket_default(const std::string& type, const std::string& socket) {
    for (const auto& sp : shader_node_inputs(type)) {
        if (sp.first == socket) return sp.second;
    }
    return SockValue::of_float(0.0f);
}

std::string shader_node_output_kind(const std::string& type) {
    const ShaderDef* d = find_def(type);
    if (!d) return "";
    return d->out_kind;
}

ShaderEvalResult shader_evaluate(const Scene& scene, const ShaderGraph& g,
                                 const Material& base) {
    ShaderEvalResult result;
    result.material = base;
    // Exactly one output node: zero is a graph with nothing to say, two is
    // ambiguous about which material the graph means.
    int output_idx = -1;
    int outputs = 0;
    for (size_t i = 0; i < g.nodes.size(); ++i) {
        if (g.nodes[i].type == "output") {
            ++outputs;
            output_idx = static_cast<int>(i);
        }
    }
    if (outputs == 0) {
        result.error = "graph '" + g.name + "' has no output node";
        return result;
    }
    if (outputs > 1) {
        result.error = "graph '" + g.name + "' has " + std::to_string(outputs) +
                       " output nodes; a shader graph needs exactly one";
        return result;
    }
    Evaluator ev(scene, g);
    if (!ev.eval(output_idx)) {
        result.error = ev.error;
        result.failed_node = ev.failed;
        result.node_outcomes = ev.outcomes;
        return result;
    }
    const ShaderNode& out_node = g.nodes[static_cast<size_t>(output_idx)];
    Material& m = result.material;
    auto fail = [&](const std::string& msg) {
        result.error = msg;
        result.failed_node = ev.failed.empty() ? out_node.name : ev.failed;
        result.node_outcomes = ev.outcomes;
        return result;
    };
    // Resolve each output socket. A socket the graph never touched — not
    // linked and no literal set — keeps the base value; a linked socket
    // takes the linked node's value; a texture socket with an empty name
    // is unset and keeps the base slot. The registry defaults seeded at
    // node creation are only defaults for nodes that compute a value, not
    // for the output node's sockets.
    auto untouched = [&](const std::string& socket) {
        for (const SockIn& sk : out_node.inputs) {
            if (sk.name == socket) return !sk.linked() && !sk.literal_set;
        }
        return true;
    };
    auto get = [&](const std::string& socket, ShaderVal& v) {
        return ev.resolve_input(out_node, socket, v);
    };
    ShaderVal v;
    if (!untouched("base_color")) {
        if (!get("base_color", v)) return fail(ev.error);
        if (v.kind != ShaderVal::Kind::Vec3) {
            return fail("output socket 'base_color' needs a vec3, got " +
                        std::string(kind_name(v.kind)));
        }
        if (!finite3(v.v) || v.v.x < 0.0f || v.v.x > 1.0f || v.v.y < 0.0f || v.v.y > 1.0f ||
            v.v.z < 0.0f || v.v.z > 1.0f) {
            return fail("output socket 'base_color' is " + vec_str(v.v) +
                        "; albedo components must be finite and in 0..1");
        }
        m.albedo = v.v;
        m.albedo_space = ColorSpace::SRGB;
    }
    auto get_factor = [&](const std::string& socket, float& dst) -> bool {
        if (untouched(socket)) return true;  // keep the base value
        if (!get(socket, v)) {
            result.error = ev.error;
            result.failed_node = ev.failed;
            result.node_outcomes = ev.outcomes;
            return false;
        }
        if (v.kind != ShaderVal::Kind::Float) {
            result.error = "output socket '" + socket + "' needs a float, got " +
                           std::string(kind_name(v.kind));
            result.failed_node = out_node.name;
            result.node_outcomes = ev.outcomes;
            return false;
        }
        if (!std::isfinite(v.f) || v.f < 0.0f || v.f > 1.0f) {
            result.error = "output socket '" + socket + "' is " + std::to_string(v.f) +
                           "; it must be finite and in 0..1";
            result.failed_node = out_node.name;
            result.node_outcomes = ev.outcomes;
            return false;
        }
        dst = v.f;
        return true;
    };
    if (!get_factor("metallic", m.metallic)) return result;
    if (!get_factor("roughness", m.roughness)) return result;
    if (!get_factor("emissive", m.emission)) return result;
    if (!get_factor("opacity", m.opacity)) return result;
    if (!get("normal", v)) return fail(ev.error);
    if (v.kind == ShaderVal::Kind::Normal) {
        if (v.tex.empty()) {
            m.tex_normal = -1;
        } else {
            const int ti = find_texture(scene, v.tex);
            if (ti < 0) {
                return fail("output socket 'normal' names texture '" + v.tex +
                            "', which is not in the scene");
            }
            m.tex_normal = ti;
            m.normal_scale = v.scale;
        }
    } else if (v.kind == ShaderVal::Kind::Texture && !v.tex.empty()) {
        // A bare texture linked into the normal socket binds it at scale 1.
        const int ti = find_texture(scene, v.tex);
        if (ti < 0) {
            return fail("output socket 'normal' names texture '" + v.tex +
                        "', which is not in the scene");
        }
        m.tex_normal = ti;
        m.normal_scale = 1.0f;
    }
    auto get_tex = [&](const std::string& socket, int& dst) -> bool {
        if (!get(socket, v)) {
            result.error = ev.error;
            result.failed_node = ev.failed;
            result.node_outcomes = ev.outcomes;
            return false;
        }
        if (v.kind != ShaderVal::Kind::Texture) {
            result.error = "output socket '" + socket + "' needs a texture, got " +
                           std::string(kind_name(v.kind));
            result.failed_node = out_node.name;
            result.node_outcomes = ev.outcomes;
            return false;
        }
        if (v.tex.empty()) return true;  // unset: keep the base slot
        const int ti = find_texture(scene, v.tex);
        if (ti < 0) {
            result.error = "output socket '" + socket + "' names texture '" + v.tex +
                           "', which is not in the scene";
            result.failed_node = out_node.name;
            result.node_outcomes = ev.outcomes;
            return false;
        }
        dst = ti;
        return true;
    };
    if (!get_tex("base_color_tex", m.tex_base_color)) return result;
    if (!get_tex("mr_tex", m.tex_metallic_roughness)) return result;
    if (!get_tex("occlusion_tex", m.tex_occlusion)) return result;
    if (!get_tex("emissive_tex", m.tex_emissive)) return result;
    result.ok = true;
    result.nodes_evaluated = ev.count;
    result.node_outcomes = ev.outcomes;
    return result;
}

/// Serialize shader graphs by node and socket name rather than by index,
/// the same format as the op graphs: a graph survives a rebuild that
/// renumbers nodes; indices would silently rewire on the next edit.
nlohmann::json shader_to_json(const ShaderGraph& g) {
    nlohmann::json jg = nlohmann::json::object();
    jg["name"] = g.name;
    jg["nodes"] = nlohmann::json::array();
    for (const ShaderNode& n : g.nodes) {
        nlohmann::json jn = nlohmann::json::object();
        jn["name"] = n.name;
        jn["type"] = n.type;
        jn["x"] = n.x;
        jn["y"] = n.y;
        jn["sockets"] = nlohmann::json::array();
        for (const SockIn& sk : n.inputs) {
            nlohmann::json js = nlohmann::json::object();
            js["name"] = sk.name;
            if (sk.linked() && sk.link_node >= 0 &&
                sk.link_node < static_cast<int>(g.nodes.size())) {
                js["from"] = g.nodes[static_cast<size_t>(sk.link_node)].name;
                js["from_socket"] = sk.link_sock;
            } else {
                js["set"] = sk.literal_set;
                if (sk.literal.type == SockValue::Type::Vec3) {
                    js["value"] = nlohmann::json::array(
                        {sk.literal.v.x, sk.literal.v.y, sk.literal.v.z});
                } else if (sk.literal.type == SockValue::Type::String) {
                    js["value"] = sk.literal.s;
                } else if (sk.literal.type == SockValue::Type::Int) {
                    js["value"] = sk.literal.i;
                } else {
                    js["value"] = sk.literal.f;
                }
            }
            jn["sockets"].push_back(std::move(js));
        }
        jg["nodes"].push_back(std::move(jn));
    }
    return jg;
}

nlohmann::json shaders_to_json(const std::vector<ShaderGraph>& shaders) {
    nlohmann::json arr = nlohmann::json::array();
    for (const ShaderGraph& g : shaders) arr.push_back(shader_to_json(g));
    return arr;
}

void shaders_from_json(const nlohmann::json& arr, std::vector<ShaderGraph>& out) {
    out.clear();
    if (!arr.is_array()) return;
    for (const auto& jg : arr) {
        ShaderGraph g;
        g.name = jg.value("name", "Shader");
        if (jg.contains("nodes") && jg["nodes"].is_array()) {
            for (const auto& jn : jg["nodes"]) {
                ShaderNode n;
                n.name = jn.value("name", "node");
                n.type = jn.value("type", "");
                n.x = jn.value("x", 0);
                n.y = jn.value("y", 0);
                // Sockets are seeded from the registry so a socket added by a
                // later version still exists, then the stored values are applied.
                for (const auto& sp : shader_node_inputs(n.type)) {
                    SockIn sk;
                    sk.name = sp.first;
                    sk.literal = sp.second;
                    n.inputs.push_back(sk);
                }
                if (jn.contains("sockets") && jn["sockets"].is_array()) {
                    for (const auto& js : jn["sockets"]) {
                        const std::string sn = js.value("name", "");
                        for (SockIn& sk : n.inputs) {
                            if (sk.name != sn) continue;
                            if (js.contains("from")) {
                                // Link target resolved by name in the second pass.
                            } else {
                                sk.literal_set = js.value("set", false);
                                if (js.contains("value")) {
                                    const auto& jv = js["value"];
                                    if (jv.is_array() && jv.size() >= 3) {
                                        sk.literal = SockValue::of_vec3(
                                            {jv[0].get<float>(), jv[1].get<float>(),
                                             jv[2].get<float>()});
                                    } else if (jv.is_string()) {
                                        sk.literal = SockValue::of_string(jv.get<std::string>());
                                    } else if (jv.is_number_integer()) {
                                        sk.literal = SockValue::of_int(jv.get<int>());
                                    } else {
                                        sk.literal = SockValue::of_float(jv.get<float>());
                                    }
                                }
                            }
                            break;
                        }
                    }
                }
                g.nodes.push_back(std::move(n));
            }
        }
        out.push_back(std::move(g));
    }
    // Second pass for links, now that every node name is known.
    size_t gi = 0;
    for (const auto& jg : arr) {
        if (gi >= out.size()) break;
        ShaderGraph& g = out[gi++];
        if (!(jg.contains("nodes") && jg["nodes"].is_array())) continue;
        for (const auto& jn : jg["nodes"]) {
            const int to_i = g.find_node(jn.value("name", ""));
            if (to_i < 0) continue;
            ShaderNode* to = g.node_at(to_i);
            if (!(jn.contains("sockets") && jn["sockets"].is_array())) continue;
            for (const auto& js : jn["sockets"]) {
                if (!js.contains("from")) continue;
                const int from_i = g.find_node(js.value("from", ""));
                const std::string sn = js.value("name", "");
                if (from_i < 0) continue;
                for (SockIn& sk : to->inputs) {
                    if (sk.name == sn) {
                        sk.link_node = from_i;
                        sk.link_sock = js.value("from_socket", 0);
                        break;
                    }
                }
            }
        }
    }
}

}  // namespace kiln
