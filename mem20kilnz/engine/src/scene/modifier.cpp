// Modifier stack evaluation (v2.0 P9 slice 1).
//
// The stack is non-destructive: evaluation always works on a copy of the
// base mesh. The kernels are the existing destructive mesh ops
// (mirror_mesh, array_mesh, bevel_edges in edit.cpp); the stack adds the
// ordering, the enable flag, the per-step inspection, and the refusals
// the kernels do not make (a bevel amount the kernel would silently
// clamp, an edge that is no longer in the mesh).
//
// Skin weights, shape keys and corner attributes do not survive
// evaluation: the kernels move, duplicate and rebuild vertices
// without remapping per-position skin/shape deltas or per-corner
// UVs, so a copy that kept them would carry stale arrays indexed
// by the wrong vertices. The evaluated mesh is stripped of them
// before the first modifier runs, and `modifier_apply` bakes that
// same stripped geometry — a baked mesh has no skin, no shape keys
// and no corner attributes, and its LOD levels (built from the old base) are
// dropped too. That is stated in the op docs, not hidden.

#include "scene.hpp"

#include <algorithm>
#include <cmath>
#include <set>

namespace kiln {

const char* modifier_type_name(ModifierType t) {
    switch (t) {
        case ModifierType::Mirror: return "mirror";
        case ModifierType::Array: return "array";
        case ModifierType::Bevel: return "bevel";
    }
    return "mirror";
}

bool parse_modifier_type(const std::string& s, ModifierType& out) {
    if (s == "mirror") { out = ModifierType::Mirror; return true; }
    if (s == "array") { out = ModifierType::Array; return true; }
    if (s == "bevel") { out = ModifierType::Bevel; return true; }
    return false;
}

namespace {

uint64_t edge_key(uint32_t a, uint32_t b) {
    if (a > b) std::swap(a, b);
    return (uint64_t(a) << 32) | b;
}

/// Every edge of the mesh, as (a, b) pairs with a < b.
std::set<uint64_t> mesh_edge_set(const Mesh& m) {
    std::set<uint64_t> s;
    for (const auto& f : m.faces) {
        int nv = int(f.v.size());
        for (int i = 0; i < nv; ++i) s.insert(edge_key(f.v[i], f.v[(i + 1) % nv]));
    }
    return s;
}

std::vector<Edge> all_edges_of(const Mesh& m) {
    std::vector<Edge> out;
    for (uint64_t k : mesh_edge_set(m))
        out.push_back(Edge{uint32_t(k >> 32), uint32_t(k)});
    return out;
}

bool mesh_bounds(const Mesh& m, float lo[3], float hi[3]) {
    bool have = false;
    for (const Vec3& p : m.positions) {
        const float c[3] = {p.x, p.y, p.z};
        if (!have) {
            for (int k = 0; k < 3; ++k) lo[k] = hi[k] = c[k];
            have = true;
        } else {
            for (int k = 0; k < 3; ++k) {
                if (c[k] < lo[k]) lo[k] = c[k];
                if (c[k] > hi[k]) hi[k] = c[k];
            }
        }
    }
    return have;
}

void fill_step(ModifierStep& st, const Mesh& m) {
    st.stats = mesh_stats(m);
    st.volume = std::abs(st.stats.signed_volume);
    st.have_bounds = mesh_bounds(m, st.bmin, st.bmax);
}

}  // namespace

/// Validate a fully built modifier. Every failure names the parameter and
/// the bound it broke, so a caller can fix the call instead of guessing.
bool modifier_validate(const Modifier& m, std::string& err) {
    if (m.name.empty()) { err = "modifier name is empty"; return false; }
    switch (m.type) {
        case ModifierType::Mirror:
            if (m.axis < 0 || m.axis > 2) {
                err = "mirror axis must be 0 (x), 1 (y) or 2 (z), got " +
                      std::to_string(m.axis);
                return false;
            }
            return true;
        case ModifierType::Array:
            if (m.count < 2 || m.count > 16) {
                err = "array count must be 2..16, got " + std::to_string(m.count);
                return false;
            }
            if (length(m.offset) < 1e-6f) {
                err = "array offset must be non-zero (copies stacked on top of "
                      "each other are not an array)";
                return false;
            }
            return true;
        case ModifierType::Bevel:
            if (!(m.amount > 0.0f) || !std::isfinite(m.amount)) {
                err = "bevel amount must be > 0, got " + std::to_string(m.amount);
                return false;
            }
            if (!m.all_edges) {
                if (m.edges.empty()) {
                    err = "bevel edges list is empty (use \"all\" or name edges)";
                    return false;
                }
                for (const auto& e : m.edges) {
                    if (e.first == e.second) {
                        err = "bevel edge [" + std::to_string(e.first) + ", " +
                              std::to_string(e.second) + "] is degenerate";
                        return false;
                    }
                }
            }
            return true;
    }
    err = "unknown modifier type";
    return false;
}

nlohmann::json modifier_to_json(const Modifier& m) {
    nlohmann::json j = nlohmann::json::object();
    j["name"] = m.name;
    j["type"] = modifier_type_name(m.type);
    j["enabled"] = m.enabled;
    switch (m.type) {
        case ModifierType::Mirror:
            j["axis"] = m.axis;
            break;
        case ModifierType::Array:
            j["count"] = m.count;
            j["offset"] = nlohmann::json::array({m.offset.x, m.offset.y, m.offset.z});
            break;
        case ModifierType::Bevel:
            j["amount"] = m.amount;
            if (m.all_edges) {
                j["edges"] = "all";
            } else {
                nlohmann::json arr = nlohmann::json::array();
                for (const auto& e : m.edges)
                    arr.push_back(nlohmann::json::array({e.first, e.second}));
                j["edges"] = std::move(arr);
            }
            break;
    }
    return j;
}

/// Parse a modifier from JSON. Accepts the stored form (what
/// modifier_to_json writes) and the op form (which also carries `axis` as
/// "x"/"y"/"z" and `offset` as `axis` + `spacing`, the same conveniences
/// the `array` op takes). A missing `name` is filled from the type; the
/// caller owns uniqueness within the stack.
bool modifier_from_json(const nlohmann::json& j, Modifier& out, std::string& err) {
    if (!j.is_object()) { err = "modifier must be an object"; return false; }
    std::string type = j.value("type", "");
    if (!parse_modifier_type(type, out.type)) {
        err = "unknown modifier type '" + type + "' (mirror, array or bevel)";
        return false;
    }
    out.name = j.value("name", "");
    if (out.name.empty()) out.name = modifier_type_name(out.type);
    out.enabled = j.value("enabled", true);
    out.axis = 0;
    out.count = 3;
    out.offset = {1.2f, 0, 0};
    out.amount = 0.12f;
    out.all_edges = true;
    out.edges.clear();
    switch (out.type) {
        case ModifierType::Mirror: {
            if (j.contains("axis")) {
                if (j["axis"].is_string()) {
                    std::string a = j["axis"].get<std::string>();
                    if (a == "x" || a == "+x") out.axis = 0;
                    else if (a == "y" || a == "+y") out.axis = 1;
                    else if (a == "z" || a == "+z") out.axis = 2;
                    else { err = "mirror axis must be x, y or z, got '" + a + "'"; return false; }
                } else if (j["axis"].is_number()) {
                    out.axis = int(j["axis"].get<float>());
                } else {
                    err = "mirror axis must be x, y or z";
                    return false;
                }
            }
            break;
        }
        case ModifierType::Array: {
            if (j.contains("count")) {
                if (!j["count"].is_number()) { err = "array count must be a number"; return false; }
                out.count = int(j["count"].get<float>());
            }
            if (j.contains("offset")) {
                if (!j["offset"].is_array() || j["offset"].size() < 3 ||
                    !j["offset"][0].is_number()) {
                    err = "array offset must be [x, y, z]";
                    return false;
                }
                out.offset = {j["offset"][0].get<float>(), j["offset"][1].get<float>(),
                              j["offset"][2].get<float>()};
            } else if (j.contains("axis") || j.contains("spacing")) {
                Vec3 ax{1, 0, 0};
                if (j.contains("axis") && j["axis"].is_string()) {
                    std::string a = j["axis"].get<std::string>();
                    if (a == "x" || a == "+x") ax = {1, 0, 0};
                    else if (a == "y" || a == "+y") ax = {0, 1, 0};
                    else if (a == "z" || a == "+z") ax = {0, 0, 1};
                    else { err = "array axis must be x, y or z, got '" + a + "'"; return false; }
                }
                float sp = 1.2f;
                if (j.contains("spacing")) {
                    if (!j["spacing"].is_number()) { err = "array spacing must be a number"; return false; }
                    sp = j["spacing"].get<float>();
                }
                out.offset = ax * sp;
            }
            break;
        }
        case ModifierType::Bevel: {
            if (j.contains("amount")) {
                if (!j["amount"].is_number()) { err = "bevel amount must be a number"; return false; }
                out.amount = j["amount"].get<float>();
            }
            if (j.contains("edges")) {
                if (j["edges"].is_string() && j["edges"].get<std::string>() == "all") {
                    out.all_edges = true;
                } else if (j["edges"].is_array()) {
                    out.all_edges = false;
                    for (const auto& e : j["edges"]) {
                        if (!e.is_array() || e.size() != 2 || !e[0].is_number() ||
                            !e[1].is_number()) {
                            err = "bevel edges must be \"all\" or a list of [a, b] pairs";
                            return false;
                        }
                        int a = int(e[0].get<float>()), b = int(e[1].get<float>());
                        if (a < 0 || b < 0) {
                            err = "bevel edge indices must be >= 0";
                            return false;
                        }
                        out.edges.push_back({uint32_t(a), uint32_t(b)});
                    }
                } else {
                    err = "bevel edges must be \"all\" or a list of [a, b] pairs";
                    return false;
                }
            }
            break;
        }
    }
    return modifier_validate(out, err);
}

/// Apply the parameters present in `j` to an existing modifier, validating
/// each one. Only the parameters of the modifier's own type are accepted;
/// a parameter from another type is refused by name rather than ignored,
/// because silently dropping a caller's intent is how a stack ends up
/// meaning something its author did not write.
bool modifier_apply_params(Modifier& m, const nlohmann::json& j, std::string& err) {
    if (j.contains("enabled")) {
        if (!j["enabled"].is_boolean()) { err = "enabled must be true or false"; return false; }
        m.enabled = j["enabled"].get<bool>();
    }
    switch (m.type) {
        case ModifierType::Mirror:
            if (j.contains("axis")) {
                Modifier probe = m;
                if (j["axis"].is_string()) {
                    std::string a = j["axis"].get<std::string>();
                    if (a == "x" || a == "+x") probe.axis = 0;
                    else if (a == "y" || a == "+y") probe.axis = 1;
                    else if (a == "z" || a == "+z") probe.axis = 2;
                    else { err = "mirror axis must be x, y or z, got '" + a + "'"; return false; }
                } else if (j["axis"].is_number()) {
                    probe.axis = int(j["axis"].get<float>());
                } else {
                    err = "mirror axis must be x, y or z";
                    return false;
                }
                m.axis = probe.axis;
            }
            if (j.contains("count") || j.contains("offset") || j.contains("spacing") ||
                j.contains("amount") || j.contains("edges")) {
                err = "a mirror modifier takes only 'axis' and 'enabled'";
                return false;
            }
            break;
        case ModifierType::Array:
            if (j.contains("count")) {
                if (!j["count"].is_number()) { err = "array count must be a number"; return false; }
                m.count = int(j["count"].get<float>());
            }
            if (j.contains("offset")) {
                if (!j["offset"].is_array() || j["offset"].size() < 3 ||
                    !j["offset"][0].is_number()) {
                    err = "array offset must be [x, y, z]";
                    return false;
                }
                m.offset = {j["offset"][0].get<float>(), j["offset"][1].get<float>(),
                            j["offset"][2].get<float>()};
            }
            if (j.contains("axis") || j.contains("spacing")) {
                err = "an array modifier's offset is set with 'offset' [x, y, z]; "
                      "'axis'/'spacing' are only accepted when the modifier is added";
                return false;
            }
            if (j.contains("amount") || j.contains("edges")) {
                err = "an array modifier takes only 'count', 'offset' and 'enabled'";
                return false;
            }
            break;
        case ModifierType::Bevel:
            if (j.contains("amount")) {
                if (!j["amount"].is_number()) { err = "bevel amount must be a number"; return false; }
                m.amount = j["amount"].get<float>();
            }
            if (j.contains("edges")) {
                if (j["edges"].is_string() && j["edges"].get<std::string>() == "all") {
                    m.all_edges = true;
                    m.edges.clear();
                } else if (j["edges"].is_array()) {
                    m.all_edges = false;
                    m.edges.clear();
                    for (const auto& e : j["edges"]) {
                        if (!e.is_array() || e.size() != 2 || !e[0].is_number() ||
                            !e[1].is_number()) {
                            err = "bevel edges must be \"all\" or a list of [a, b] pairs";
                            return false;
                        }
                        int a = int(e[0].get<float>()), b = int(e[1].get<float>());
                        if (a < 0 || b < 0) {
                            err = "bevel edge indices must be >= 0";
                            return false;
                        }
                        m.edges.push_back({uint32_t(a), uint32_t(b)});
                    }
                } else {
                    err = "bevel edges must be \"all\" or a list of [a, b] pairs";
                    return false;
                }
            }
            if (j.contains("count") || j.contains("offset") || j.contains("axis") ||
                j.contains("spacing")) {
                err = "a bevel modifier takes only 'amount', 'edges' and 'enabled'";
                return false;
            }
            break;
    }
    return modifier_validate(m, err);
}

/// Apply one modifier to `m` in place, on the caller's copy. False with
/// the reason when the geometry does not fit the modifier: an empty mesh,
/// a bevel edge that is not in the mesh, or a bevel amount wider than the
/// shortest selected edge. The last one matters because bevel_edges would
/// silently clamp the amount to 0.45 * the shortest edge — a modifier
/// that reports success while building a narrower bevel than asked for
/// is lying about its own parameters.
bool apply_modifier(Mesh& m, const Modifier& mod, std::string& err) {
    mesh_ensure_faces(m);
    if (m.positions.empty() || m.faces.empty()) {
        err = "modifier '" + mod.name + "' (" + modifier_type_name(mod.type) +
              "): mesh has no geometry";
        return false;
    }
    switch (mod.type) {
        case ModifierType::Mirror:
            if (!mirror_mesh(m, mod.axis)) {
                err = "modifier '" + mod.name + "' (mirror): mirror failed";
                return false;
            }
            return true;
        case ModifierType::Array:
            if (!array_mesh(m, mod.count, mod.offset)) {
                err = "modifier '" + mod.name + "' (array): array failed";
                return false;
            }
            return true;
        case ModifierType::Bevel: {
            std::vector<Edge> edges;
            if (mod.all_edges) {
                edges = all_edges_of(m);
            } else {
                std::set<uint64_t> have = mesh_edge_set(m);
                for (const auto& e : mod.edges) {
                    if (e.first >= m.positions.size() || e.second >= m.positions.size()) {
                        err = "modifier '" + mod.name + "' (bevel): edge [" +
                              std::to_string(e.first) + ", " + std::to_string(e.second) +
                              "] names a vertex the mesh does not have";
                        return false;
                    }
                    if (!have.count(edge_key(e.first, e.second))) {
                        err = "modifier '" + mod.name + "' (bevel): edge [" +
                              std::to_string(e.first) + ", " + std::to_string(e.second) +
                              "] is not an edge of the mesh (a previous modifier "
                              "may have rebuilt the topology)";
                        return false;
                    }
                    edges.push_back(Edge{e.first, e.second});
                }
            }
            if (edges.empty()) {
                err = "modifier '" + mod.name + "' (bevel): no edges to bevel";
                return false;
            }
            float minl = 1e9f;
            for (const Edge& e : edges) {
                float l = length(m.positions[e.b] - m.positions[e.a]);
                if (l > 1e-8f) minl = std::min(minl, l);
            }
            if (minl > 1e8f) {
                err = "modifier '" + mod.name + "' (bevel): selected edges are degenerate";
                return false;
            }
            if (mod.amount > minl * 0.45f) {
                err = "modifier '" + mod.name + "' (bevel): amount " +
                      std::to_string(mod.amount) + " exceeds 0.45 * the shortest "
                      "selected edge (" + std::to_string(minl * 0.45f) + "); the "
                      "kernel would silently clamp it, so the modifier refuses instead";
                return false;
            }
            std::vector<Edge> neu;
            if (!bevel_edges(m, edges, mod.amount, neu)) {
                err = "modifier '" + mod.name + "' (bevel): bevel failed";
                return false;
            }
            return true;
        }
    }
    err = "unknown modifier type";
    return false;
}

/// Evaluate the whole stack on a copy of `base`. Disabled modifiers are
/// skipped. Skin, corner attributes and LOD levels are stripped before
/// the first modifier runs (see the file header): the kernels do not
/// remap them, so keeping them would index the wrong vertices.
bool evaluate_modifiers(const Mesh& base, Mesh& out, std::string& err) {
    out = base;
    out.skin.clear();
    out.shapes.clear();
    out.corner_attr.clear();
    out.has_uv = false;
    out.lods.clear();
    out.lod = 0;
    for (const auto& mod : base.modifiers) {
        if (!mod.enabled) continue;
        if (!apply_modifier(out, mod, err)) return false;
    }
    mesh_sync_render(out);
    return true;
}

/// Evaluate the stack step by step, recording the geometry after the base
/// and after each modifier. A disabled modifier gets a step too, with
/// applied=false and the geometry unchanged, so the report shows exactly
/// what the stack did and what it skipped.
bool evaluate_modifier_steps(const Mesh& base, std::vector<ModifierStep>& steps,
                             std::string& err) {
    steps.clear();
    Mesh work = base;
    work.skin.clear();
    work.shapes.clear();
    work.corner_attr.clear();
    work.has_uv = false;
    work.lods.clear();
    work.lod = 0;
    {
        ModifierStep st;
        st.index = -1;
        st.stage = "base";
        st.enabled = true;
        st.applied = true;
        fill_step(st, work);
        steps.push_back(std::move(st));
    }
    for (size_t i = 0; i < base.modifiers.size(); ++i) {
        const Modifier& mod = base.modifiers[i];
        ModifierStep st;
        st.index = int(i);
        st.stage = "modifier";
        st.name = mod.name;
        st.type = modifier_type_name(mod.type);
        st.enabled = mod.enabled;
        if (!mod.enabled) {
            st.applied = false;
            fill_step(st, work);
            steps.push_back(std::move(st));
            continue;
        }
        if (!apply_modifier(work, mod, err)) return false;
        st.applied = true;
        fill_step(st, work);
        steps.push_back(std::move(st));
    }
    return true;
}

ExportModifierReport export_modifier_report(const Scene& scene) {
    ExportModifierReport report;
    for (const Mesh& m : scene.meshes) {
        bool any_enabled = false;
        for (const Modifier& mod : m.modifiers) {
            if (!mod.enabled) continue;
            any_enabled = true;
            report.applied.push_back(m.name + ":" + mod.name + " (" +
                                     modifier_type_name(mod.type) + ")");
        }
        if (!any_enabled) continue;
        if (!m.skin.empty())
            report.dropped.push_back(
                "skin weights on '" + m.name +
                "': modifier evaluation does not remap them, so the "
                "exported evaluated mesh is unskinned");
        if (!m.shapes.empty())
            report.dropped.push_back(
                "shape keys on '" + m.name +
                "': modifier evaluation does not remap morph deltas, "
                "so the exported evaluated mesh has no morph targets");
        if (m.has_uv)
            report.dropped.push_back(
                "corner UVs/normals on '" + m.name +
                "': modifier evaluation does not remap corner "
                "attributes, so the exported evaluated mesh has no UVs");
    }
    return report;
}

bool scene_evaluated_for_export(const Scene& in, Scene& out,
                                ExportModifierReport& report,
                                std::string& err) {
    report = export_modifier_report(in);
    out = in;
    if (report.applied.empty()) return true;
    for (Mesh& m : out.meshes) {
        bool any_enabled = false;
        for (const Modifier& mod : m.modifiers)
            if (mod.enabled) any_enabled = true;
        if (!any_enabled) continue;
        Mesh eval;
        if (!evaluate_modifiers(m, eval, err)) {
            err = "export: modifier evaluation failed on mesh '" + m.name +
                  "': " + err;
            return false;
        }
        // The evaluated mesh is the export geometry; its stack is
        // spent. Clearing it keeps a second export of the copy (or
        // an LOD swap inside it) from evaluating twice.
        eval.modifiers.clear();
        eval.name = m.name;
        m = std::move(eval);
    }
    return true;
}

nlohmann::json modifier_step_json(const ModifierStep& st) {
    nlohmann::json j = nlohmann::json::object();
    j["index"] = st.index;
    j["stage"] = st.stage;
    if (!st.name.empty()) j["name"] = st.name;
    if (!st.type.empty()) j["type"] = st.type;
    j["enabled"] = st.enabled;
    j["applied"] = st.applied;
    j["verts"] = st.stats.verts;
    // MeshStats counts fan-triangulated faces, so this is the triangle
    // count the exporter writes — named as such, because a cube has 6
    // faces and 12 triangles and the two numbers must not be confused.
    j["triangles"] = st.stats.faces;
    j["volume"] = st.volume;
    j["watertight"] = st.stats.watertight();
    j["boundary_edges"] = st.stats.boundary_edges;
    j["nonmanifold_edges"] = st.stats.nonmanifold_edges;
    j["degenerate_faces"] = st.stats.degenerate_faces;
    if (st.have_bounds) {
        j["bounds_min"] = nlohmann::json::array({st.bmin[0], st.bmin[1], st.bmin[2]});
        j["bounds_max"] = nlohmann::json::array({st.bmax[0], st.bmax[1], st.bmax[2]});
    }
    return j;
}

nlohmann::json modifiers_to_json(const std::vector<Modifier>& mods) {
    nlohmann::json arr = nlohmann::json::array();
    for (const auto& m : mods) arr.push_back(modifier_to_json(m));
    return arr;
}

}  // namespace kiln
