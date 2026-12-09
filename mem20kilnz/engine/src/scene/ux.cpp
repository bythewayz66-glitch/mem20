// Family K — the MSPaint floor (P13 slice 11, v3.0).
//
// See ux.hpp for the stated limits. The module works on the live
// Scene/Document through the same public kernel functions the older
// families use (intent_parse_brief, intent_plan_from_spec,
// intent_compile_op, intent_assumptions_op, verify_confidence_op,
// gate_validate_op, apply_op, scene_to_json / scene_from_json,
// rpc::op_names, rpc::nearest_op); it adds plain-language records
// on top, never a second scene model or a pretend human UI.

#include "ux.hpp"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <map>
#include <set>
#include <sstream>

#include "../core/rpc.hpp"
#include "../ops/ops.hpp"
#include "gate.hpp"
#include "intent.hpp"
#include "scene.hpp"
#include "verify.hpp"

namespace kiln {
namespace {

// ---------------------------------------------------------------------------
// Small helpers
// ---------------------------------------------------------------------------

std::string jstr(const nlohmann::json& j, const char* key, const std::string& def = "") {
    return j.contains(key) && j[key].is_string() ? j[key].get<std::string>() : def;
}

UxResult fail_result(const std::string& message) {
    UxResult r;
    r.ok = false;
    r.message = message;
    return r;
}

UxResult ok_result(const std::string& message, nlohmann::json data) {
    UxResult r;
    r.ok = true;
    r.message = message;
    r.data = std::move(data);
    return r;
}

std::string lower_copy(std::string s) {
    for (char& c : s)
        if (c >= 'A' && c <= 'Z') c = static_cast<char>(c - 'A' + 'a');
    return s;
}

std::string trim(const std::string& s) {
    size_t a = 0;
    while (a < s.size() && std::isspace(static_cast<unsigned char>(s[a]))) ++a;
    size_t b = s.size();
    while (b > a && std::isspace(static_cast<unsigned char>(s[b - 1]))) --b;
    return s.substr(a, b - a);
}

/// Two decimals, trailing zeros trimmed ("1.50" -> "1.5", "2.00" -> "2").
std::string fmt2(double v) {
    std::ostringstream ss;
    ss.setf(std::ios::fixed);
    ss.precision(2);
    ss << v;
    std::string s = ss.str();
    while (!s.empty() && s.back() == '0') s.pop_back();
    if (!s.empty() && s.back() == '.') s.pop_back();
    if (s.empty() || s == "-0") s = "0";
    return s;
}

int mesh_triangle_count(const Mesh& m) {
    int tris = 0;
    for (const auto& f : m.faces) tris += static_cast<int>(f.v.size()) - 2;
    return tris;
}

int scene_triangle_count(const Scene& s) {
    int total = 0;
    for (const auto& m : s.meshes) total += mesh_triangle_count(m);
    return total;
}

int find_node(const Scene& s, const std::string& name) {
    for (int i = 0; i < static_cast<int>(s.nodes.size()); ++i)
        if (s.nodes[i].name == name) return i;
    return -1;
}

const Mesh* mesh_of_node(const Scene& s, const Node& n) {
    if (n.type != NodeType::Mesh || n.mesh < 0 ||
        n.mesh >= static_cast<int>(s.meshes.size()))
        return nullptr;
    return &s.meshes[static_cast<size_t>(n.mesh)];
}

/// Axis-aligned bounds of a mesh in local space, plus its centroid.
void mesh_bounds(const Mesh& m, Vec3& lo, Vec3& hi, Vec3& centroid) {
    lo = {1e30f, 1e30f, 1e30f};
    hi = {-1e30f, -1e30f, -1e30f};
    centroid = {0, 0, 0};
    if (m.positions.empty()) {
        lo = hi = centroid = {0, 0, 0};
        return;
    }
    for (const auto& p : m.positions) {
        lo.x = std::min(lo.x, p.x);
        lo.y = std::min(lo.y, p.y);
        lo.z = std::min(lo.z, p.z);
        hi.x = std::max(hi.x, p.x);
        hi.y = std::max(hi.y, p.y);
        hi.z = std::max(hi.z, p.z);
        centroid.x += p.x;
        centroid.y += p.y;
        centroid.z += p.z;
    }
    const float n = static_cast<float>(m.positions.size());
    centroid.x /= n;
    centroid.y /= n;
    centroid.z /= n;
}

// ---------------------------------------------------------------------------
// Colour words — the same eighteen words the DSL intent parser uses
// (agent.cpp), so "pick the red thing" and "a red cube" mean the
// same red. Dominance, not exact sRGB: a rendered red stays
// red-dominant even when its absolute values move.
// ---------------------------------------------------------------------------

struct ColorWord {
    const char* name;
    Vec3 rgb;
};

const ColorWord kColors[] = {
    {"red", {0.82f, 0.18f, 0.14f}},     {"orange", {0.90f, 0.45f, 0.16f}},
    {"yellow", {0.93f, 0.80f, 0.22f}},  {"green", {0.28f, 0.62f, 0.32f}},
    {"blue", {0.22f, 0.42f, 0.82f}},    {"cyan", {0.22f, 0.72f, 0.78f}},
    {"purple", {0.52f, 0.28f, 0.72f}},  {"magenta", {0.78f, 0.22f, 0.58f}},
    {"pink", {0.90f, 0.48f, 0.62f}},    {"white", {0.92f, 0.92f, 0.94f}},
    {"black", {0.08f, 0.08f, 0.09f}},   {"gray", {0.55f, 0.56f, 0.58f}},
    {"grey", {0.55f, 0.56f, 0.58f}},    {"gold", {0.83f, 0.65f, 0.22f}},
    {"silver", {0.75f, 0.76f, 0.80f}},  {"brown", {0.45f, 0.28f, 0.16f}},
    {"kiln", {0.88f, 0.42f, 0.18f}},    {"ember", {0.85f, 0.28f, 0.12f}},
};

std::string nearest_color_word(const Vec3& c) {
    double best = 1e30;
    std::string word = "gray";
    for (const auto& cw : kColors) {
        double d = (c.x - cw.rgb.x) * (c.x - cw.rgb.x) +
                   (c.y - cw.rgb.y) * (c.y - cw.rgb.y) +
                   (c.z - cw.rgb.z) * (c.z - cw.rgb.z);
        if (d < best) {
            best = d;
            word = cw.name;
        }
    }
    return word;
}

bool is_color_word(const std::string& w, Vec3& rgb) {
    for (const auto& cw : kColors) {
        if (w == cw.name) {
            rgb = cw.rgb;
            return true;
        }
    }
    return false;
}

/// Colour word of a node's material, or "" when it has none.
std::string node_color_word(const Scene& s, const Node& n) {
    const Mesh* m = mesh_of_node(s, n);
    (void)m;
    int mi = n.material;
    if (mi < 0 || mi >= static_cast<int>(s.materials.size())) {
        // Meshes created by `create` carry their material on the mesh
        // node through the mesh's own material slot; fall back to the
        // first material only when the node names none and the scene
        // has exactly one — otherwise the colour is unknown, not
        // guessed.
        if (s.materials.size() == 1) mi = 0;
        else return "";
    }
    return nearest_color_word(s.materials[static_cast<size_t>(mi)].albedo);
}

// ---------------------------------------------------------------------------
// Scene differ — the same differ ux_plain_diff and ux_explain_undo
// use, so the narration and the diff can never disagree. Compares
// two scene JSON snapshots (scene_to_json shape) and reports what
// changed in plain sentences plus a structured change list.
// ---------------------------------------------------------------------------

struct SceneDiff {
    std::vector<std::string> sentences;
    nlohmann::json changes = nlohmann::json::array();
};

Vec3 json_vec3(const nlohmann::json& j, const Vec3& def = {0, 0, 0}) {
    if (!j.is_array() || j.size() < 3) return def;
    return {static_cast<float>(j[0].get<double>()), static_cast<float>(j[1].get<double>()),
            static_cast<float>(j[2].get<double>())};
}

int json_mesh_triangles(const nlohmann::json& mesh) {
    int tris = 0;
    for (const auto& f : mesh.value("faces", nlohmann::json::array())) {
        if (f.is_array()) tris += static_cast<int>(f.size()) - 2;
    }
    return tris;
}

void diff_add_sentence(SceneDiff& d, const std::string& sentence, nlohmann::json change) {
    d.sentences.push_back(sentence);
    d.changes.push_back(std::move(change));
}

SceneDiff diff_scene_json(const nlohmann::json& before, const nlohmann::json& after) {
    SceneDiff d;
    // Nodes, keyed by name (names are what ops address).
    std::map<std::string, nlohmann::json> bn, an;
    for (const auto& n : before.value("nodes", nlohmann::json::array()))
        if (n.is_object() && n.contains("name")) bn[n["name"].get<std::string>()] = n;
    for (const auto& n : after.value("nodes", nlohmann::json::array()))
        if (n.is_object() && n.contains("name")) an[n["name"].get<std::string>()] = n;
    // Meshes, keyed by name, for triangle counts.
    std::map<std::string, nlohmann::json> bm, am;
    for (const auto& m : before.value("meshes", nlohmann::json::array()))
        if (m.is_object() && m.contains("name")) bm[m["name"].get<std::string>()] = m;
    for (const auto& m : after.value("meshes", nlohmann::json::array()))
        if (m.is_object() && m.contains("name")) am[m["name"].get<std::string>()] = m;

    for (const auto& kv : an) {
        const std::string& name = kv.first;
        const nlohmann::json& n = kv.second;
        auto it = bn.find(name);
        if (it == bn.end()) {
            std::string type = n.value("type", std::string("object"));
            std::string sentence = "Added " + name + " (" + type + ").";
            if (type == "mesh" && n.contains("mesh") && n["mesh"].is_number_integer()) {
                int mi = n["mesh"].get<int>();
                const auto& meshes = after.value("meshes", nlohmann::json::array());
                if (mi >= 0 && mi < static_cast<int>(meshes.size())) {
                    sentence = "Added " + name + " (" +
                               std::to_string(json_mesh_triangles(meshes[static_cast<size_t>(mi)])) +
                               " triangles).";
                }
            }
            diff_add_sentence(d, sentence,
                              {{"kind", "node_added"}, {"target", name}, {"type", type}});
            continue;
        }
        const nlohmann::json& o = it->second;
        Vec3 ot = json_vec3(o.value("translation", nlohmann::json::array()));
        Vec3 nt = json_vec3(n.value("translation", nlohmann::json::array()));
        double dx = nt.x - ot.x, dy = nt.y - ot.y, dz = nt.z - ot.z;
        double dist = std::sqrt(dx * dx + dy * dy + dz * dz);
        if (dist > 1e-4) {
            std::vector<std::string> dirs;
            if (dx > 1e-4) dirs.push_back("to the right");
            if (dx < -1e-4) dirs.push_back("to the left");
            if (dy > 1e-4) dirs.push_back("up");
            if (dy < -1e-4) dirs.push_back("down");
            if (dz > 1e-4) dirs.push_back("toward you");
            if (dz < -1e-4) dirs.push_back("away from you");
            std::string dir;
            for (size_t i = 0; i < dirs.size(); ++i) {
                if (i > 0) dir += " and ";
                dir += dirs[i];
            }
            diff_add_sentence(d,
                              "Moved " + name + " " + fmt2(dist) + " m " + dir + ".",
                              {{"kind", "node_moved"},
                               {"target", name},
                               {"distance_m", dist},
                               {"direction", dir}});
        }
        Vec3 os = json_vec3(o.value("scale", nlohmann::json::array()), {1, 1, 1});
        Vec3 ns = json_vec3(n.value("scale", nlohmann::json::array()), {1, 1, 1});
        double ov = static_cast<double>(os.x) * os.y * os.z;
        double nv = static_cast<double>(ns.x) * ns.y * ns.z;
        if (std::fabs(nv - ov) > 1e-6 && ov > 0) {
            diff_add_sentence(d,
                              nv > ov ? "Made " + name + " bigger." : "Made " + name + " smaller.",
                              {{"kind", "node_resized"},
                               {"target", name},
                               {"scale_before", ov},
                               {"scale_after", nv}});
        }
        Vec3 orot = json_vec3(o.value("rotation_deg", nlohmann::json::array()));
        Vec3 nrot = json_vec3(n.value("rotation_deg", nlohmann::json::array()));
        if (std::fabs(nrot.x - orot.x) > 1e-4 || std::fabs(nrot.y - orot.y) > 1e-4 ||
            std::fabs(nrot.z - orot.z) > 1e-4) {
            diff_add_sentence(d, "Turned " + name + ".",
                              {{"kind", "node_rotated"}, {"target", name}});
        }
        if (o.value("material", -1) != n.value("material", -1)) {
            diff_add_sentence(d, "Changed " + name + "'s material.",
                              {{"kind", "node_material_changed"}, {"target", name}});
        }
        if (o.value("type", std::string("")) != n.value("type", std::string(""))) {
            diff_add_sentence(d,
                              name + " is now a " + n.value("type", std::string("object")) + ".",
                              {{"kind", "node_type_changed"}, {"target", name}});
        }
    }
    for (const auto& kv : bn) {
        if (!an.count(kv.first)) {
            diff_add_sentence(d, "Removed " + kv.first + ".",
                              {{"kind", "node_removed"}, {"target", kv.first}});
        }
    }
    for (const auto& kv : am) {
        const std::string& name = kv.first;
        auto it = bm.find(name);
        if (it == bm.end()) continue;  // covered by the node_added sentence
        int bt = json_mesh_triangles(it->second);
        int at = json_mesh_triangles(kv.second);
        if (bt != at) {
            diff_add_sentence(d,
                              name + " went from " + std::to_string(bt) + " to " +
                                  std::to_string(at) + " triangles.",
                              {{"kind", "mesh_triangles_changed"},
                               {"target", name},
                               {"triangles_before", bt},
                               {"triangles_after", at}});
        }
        size_t bp = it->second.value("positions", nlohmann::json::array()).size();
        size_t ap = kv.second.value("positions", nlohmann::json::array()).size();
        if (bp != ap && bt == at) {
            diff_add_sentence(d,
                              name + " went from " + std::to_string(bp) + " to " +
                                  std::to_string(ap) + " vertices.",
                              {{"kind", "mesh_vertices_changed"},
                               {"target", name},
                               {"vertices_before", static_cast<int>(bp)},
                               {"vertices_after", static_cast<int>(ap)}});
        }
    }
    // Materials, keyed by name.
    std::map<std::string, nlohmann::json> bmat, amat;
    for (const auto& m : before.value("materials", nlohmann::json::array()))
        if (m.is_object() && m.contains("name")) bmat[m["name"].get<std::string>()] = m;
    for (const auto& m : after.value("materials", nlohmann::json::array()))
        if (m.is_object() && m.contains("name")) amat[m["name"].get<std::string>()] = m;
    for (const auto& kv : amat) {
        auto it = bmat.find(kv.first);
        if (it == bmat.end()) {
            diff_add_sentence(d, "Added material " + kv.first + ".",
                              {{"kind", "material_added"}, {"target", kv.first}});
            continue;
        }
        Vec3 oc = json_vec3(it->second.value("albedo", nlohmann::json::array()));
        Vec3 nc = json_vec3(kv.second.value("albedo", nlohmann::json::array()));
        if (std::fabs(nc.x - oc.x) > 1e-4 || std::fabs(nc.y - oc.y) > 1e-4 ||
            std::fabs(nc.z - oc.z) > 1e-4) {
            diff_add_sentence(d,
                              kv.first + " changed colour from " + nearest_color_word(oc) +
                                  " to " + nearest_color_word(nc) + ".",
                              {{"kind", "material_color_changed"},
                               {"target", kv.first},
                               {"color_before", nearest_color_word(oc)},
                               {"color_after", nearest_color_word(nc)}});
        }
        double orough = it->second.value("roughness", 0.0);
        double nrough = kv.second.value("roughness", 0.0);
        if (std::fabs(nrough - orough) > 1e-6) {
            diff_add_sentence(d,
                              kv.first + "'s roughness changed from " + fmt2(orough) + " to " +
                                  fmt2(nrough) + ".",
                              {{"kind", "material_roughness_changed"},
                               {"target", kv.first},
                               {"roughness_before", orough},
                               {"roughness_after", nrough}});
        }
    }
    for (const auto& kv : bmat) {
        if (!amat.count(kv.first)) {
            diff_add_sentence(d, "Removed material " + kv.first + ".",
                              {{"kind", "material_removed"}, {"target", kv.first}});
        }
    }
    // Textures, keyed by name.
    std::set<std::string> bt, at;
    for (const auto& t : before.value("textures", nlohmann::json::array()))
        if (t.is_object() && t.contains("name")) bt.insert(t["name"].get<std::string>());
    for (const auto& t : after.value("textures", nlohmann::json::array()))
        if (t.is_object() && t.contains("name")) at.insert(t["name"].get<std::string>());
    for (const auto& name : at) {
        if (!bt.count(name)) {
            diff_add_sentence(d, "Added texture " + name + ".",
                              {{"kind", "texture_added"}, {"target", name}});
        }
    }
    for (const auto& name : bt) {
        if (!at.count(name)) {
            diff_add_sentence(d, "Removed texture " + name + ".",
                              {{"kind", "texture_removed"}, {"target", name}});
        }
    }
    return d;
}

// ---------------------------------------------------------------------------
// State codec
// ---------------------------------------------------------------------------

}  // namespace

nlohmann::json ux_state_to_json(const UxState& u) {
    nlohmann::json j = nlohmann::json::object();
    j["markers"] = u.markers;
    j["seq"] = u.seq;
    return j;
}

void ux_state_from_json(const nlohmann::json& j, UxState& u) {
    u = UxState{};
    if (!j.is_object()) return;
    if (j.contains("markers") && j["markers"].is_array()) u.markers = j["markers"];
    if (j.contains("seq") && j["seq"].is_number_integer()) u.seq = j["seq"].get<int>();
}

// ---------------------------------------------------------------------------
// K01 — ux_single_canvas
// ---------------------------------------------------------------------------

UxResult ux_single_canvas_op(const Scene& scene, const nlohmann::json& op) {
    (void)op;
    // Measured, not asserted: edit_mode is read in exactly three
    // places in ops.cpp, all in sub-selection resolution
    // (vert/face/edge picking); every other mention only writes it
    // when entering a selection mode. No build op reads it.
    nlohmann::json entry_points = nlohmann::json::array();
    entry_points.push_back("literal JSON op");
    entry_points.push_back("kiln DSL verb");
    entry_points.push_back("English intent brief");
    entry_points.push_back("LLM tool call");
    nlohmann::json mode_sensitive = nlohmann::json::array();
    mode_sensitive.push_back("select_faces");
    mode_sensitive.push_back("select_edges");
    mode_sensitive.push_back("select_verts");
    mode_sensitive.push_back("select_edge_loop");
    mode_sensitive.push_back("select_edge_ring");
    mode_sensitive.push_back("grow");
    mode_sensitive.push_back("invert");
    mode_sensitive.push_back("linked");
    mode_sensitive.push_back("select_more");
    return ok_result(
        "Everything goes through one surface, with no build modes.",
        {{"surface", "apply_op"},
         {"transport", "JSON-RPC 2.0 over stdio"},
         {"entry_points", std::move(entry_points)},
         {"entry_point_count", 4},
         {"ops", static_cast<int>(rpc::op_names().size())},
         {"edit_mode", edit_mode_name(scene.edit_mode)},
         {"mode_affects", "sub-selection granularity only (face / edge / vert picking)"},
         {"mode_sensitive_ops", std::move(mode_sensitive)},
         {"build_ops_reading_mode", 0},
         {"modes", 0}});
}

// ---------------------------------------------------------------------------
// K02 — ux_plain_errors
// ---------------------------------------------------------------------------

/// One entry of the plain-error table: a substring of a real
/// dispatcher error, the plain sentence, and the one fix. The
/// substrings are the error strings the engine actually produces
/// (verified against ops.cpp / the family modules); a pattern that
/// stops matching is caught by the catalog test, which re-checks
/// each pattern against a live failing op.
struct PlainErrorPattern {
    const char* match;
    const char* plain;
    const char* fix;
};

const PlainErrorPattern kPlainErrors[] = {
    {"unknown op",
     "I don't know that command.",
     "Check the spelling against the op list, or ask me for the closest match."},
    {"not found",
     "I couldn't find what you named.",
     "List the scene first and use one of the names it shows."},
    {"nothing to undo",
     "There is nothing to undo yet.",
     "Make a change first, then undo it."},
    {"nothing to redo",
     "There is nothing to redo yet.",
     "Undo something first, then redo it."},
    {"out of range",
     "That number is outside what exists.",
     "Use a number inside the range the last list showed."},
    {"requires 'op'",
     "The command arrived without a name on it.",
     "Send it again with an 'op' field naming the command."},
    {"no buildable object",
     "That brief doesn't describe anything to build.",
     "Name a shape, like 'a red cube'."},
    {"no mesh geometry",
     "The scene is empty — there is nothing to measure yet.",
     "Build something first, then measure it."},
    {"already exists",
     "That name is already taken.",
     "Pick a different name, or remove the old one first."},
    {"must be",
     "One of the values isn't the kind I need.",
     "Read the error again — it names the value — and send the right kind."},
};

/// Rewrite a raw engine error into one plain sentence plus one fix.
/// Never invents a cause: an unmatched error is reported verbatim
/// with the one fix that always applies. A mistyped op name gets the
/// nearest known op as its fix — checked before the table, because
/// the table's "unknown op" entry would otherwise swallow it.
nlohmann::json plain_error_json(const std::string& raw) {
    std::string low = lower_copy(raw);
    if (low.find("unknown op") != std::string::npos) {
        size_t q1 = raw.find('\'');
        if (q1 != std::string::npos) {
            size_t q2 = raw.find('\'', q1 + 1);
            if (q2 != std::string::npos) {
                std::string name = raw.substr(q1 + 1, q2 - q1 - 1);
                std::string near = rpc::nearest_op(name);
                if (!near.empty()) {
                    return {{"raw", raw},
                            {"plain", "I don't know the command '" + name + "'."},
                            {"fix", "Did you mean '" + near + "'?"},
                            {"pattern", "unknown op (nearest)"}};
                }
            }
        }
    }
    for (const auto& p : kPlainErrors) {
        if (low.find(p.match) != std::string::npos) {
            return {{"raw", raw}, {"plain", p.plain}, {"fix", p.fix}, {"pattern", p.match}};
        }
    }
    return {{"raw", raw},
            {"plain", "Something went wrong: " + raw},
            {"fix", "Tell me the op you ran and what you were trying to do, and I'll walk through it."},
            {"pattern", "unmatched"}};
}


/// Ops that write files: `try` runs the op on a scratch copy of the
/// scene, but a file write would still land on disk, so these are
/// refused up front instead of half-tried.
bool ux_try_refuses_files(const std::string& kind) {
    if (kind.rfind("export", 0) == 0) return true;
    return kind == "verify_evidence" || kind == "verify_contact_sheet" ||
           kind == "interop_fbx_write" || kind == "interop_step" || kind == "interop_usd" ||
           kind == "mem_failure_log" || kind == "mem_release_bundle";
}

UxResult ux_plain_errors_op(Document& doc, const nlohmann::json& op) {
    const std::string action = jstr(op, "action", "explain");
    if (action == "catalog") {
        nlohmann::json patterns = nlohmann::json::array();
        for (const auto& p : kPlainErrors) {
            patterns.push_back(
                {{"match", p.match}, {"plain", p.plain}, {"fix", p.fix}});
        }
        return ok_result("The plain-error table has " +
                             std::to_string(sizeof(kPlainErrors) / sizeof(kPlainErrors[0])) +
                             " patterns.",
                         {{"action", "catalog"},
                          {"patterns", std::move(patterns)},
                          {"count", static_cast<int>(sizeof(kPlainErrors) /
                                                    sizeof(kPlainErrors[0]))}});
    }
    if (action == "try") {
        // The op to try travels under "try_op", not "op": "op" is the
        // dispatch key, so a nested op under "op" would collide with
        // this op's own name (a Python dict cannot even hold both).
        if (!op.contains("try_op") || !op["try_op"].is_object())
            return fail_result("ux_plain_errors: 'try' needs a 'try_op' object to try.");
        const nlohmann::json inner = op["try_op"];
        if (!inner.contains("op") || !inner["op"].is_string())
            return fail_result("ux_plain_errors: the op to try needs an 'op' name.");
        const std::string kind = inner["op"].get<std::string>();
        if (ux_try_refuses_files(kind))
            return fail_result("ux_plain_errors: I won't try '" + kind +
                               "' on a copy, because it writes a file and the copy would write it too.");
        Document scratch;
        if (!scene_from_json(scene_to_json(doc.scene), scratch.scene))
            return fail_result("ux_plain_errors: could not copy the scene to try the op on.");
        OpResult r = apply_op(scratch, inner);
        if (r.ok) {
            nlohmann::json out = {{"tried", kind},
                                  {"ok", true},
                                  {"plain", "That worked: " + r.message},
                                  {"fix", "Nothing to fix — run it on the live scene."},
                                  {"pattern", "success"}};
            return ok_result("That worked: " + r.message,
                             {{"action", "try"}, {"result", std::move(out)}});
        }
        nlohmann::json out = plain_error_json(r.message);
        out["tried"] = kind;
        out["ok"] = false;
        // Build the message before moving `out` into the data: argument
        // evaluation order is unspecified, and moving `out` first would
        // leave the reads below looking at a moved-from (null) object.
        const std::string msg =
            out["plain"].get<std::string>() + " Fix: " + out["fix"].get<std::string>();
        return ok_result(msg, {{"action", "try"}, {"result", std::move(out)}});
    }
    if (action != "explain")
        return fail_result("ux_plain_errors: unknown action '" + action +
                           "' (fix: use 'explain', 'try' or 'catalog').");
    if (!op.contains("error") || !op["error"].is_string())
        return fail_result("ux_plain_errors: 'explain' needs an 'error' string to explain.");
    nlohmann::json out = plain_error_json(op["error"].get<std::string>());
    // Build the message before moving `out` into the data: argument
    // evaluation order is unspecified, and moving `out` first would
    // leave the reads below looking at a moved-from (null) object.
    const std::string msg =
        out["plain"].get<std::string>() + " Fix: " + out["fix"].get<std::string>();
    return ok_result(msg, {{"action", "explain"}, {"result", std::move(out)}});
}

// Mesh node indices in the live scene.
std::vector<int> ux_mesh_nodes(const Scene& s) {
    std::vector<int> out;
    for (int i = 0; i < static_cast<int>(s.nodes.size()); ++i)
        if (s.nodes[i].type == NodeType::Mesh) out.push_back(i);
    return out;
}

/// One-sentence shape word for a mesh: the primitive name when it
/// names one, else the measured shape (round = many triangles with
/// near-equal bounds, boxy = few triangles with near-equal bounds).
std::string mesh_shape_word(const Scene& s, const Node& n) {
    const Mesh* m = mesh_of_node(s, n);
    std::string name = lower_copy(m ? m->name : n.name);
    if (name.find("sphere") != std::string::npos || name.find("ball") != std::string::npos)
        return "sphere";
    if (name.find("cube") != std::string::npos || name.find("box") != std::string::npos)
        return "cube";
    if (name.find("cylinder") != std::string::npos) return "cylinder";
    if (name.find("cone") != std::string::npos) return "cone";
    if (name.find("torus") != std::string::npos) return "torus";
    if (name.find("plane") != std::string::npos) return "plane";
    if (!m || m->positions.empty()) return "mesh";
    Vec3 lo, hi, cen;
    mesh_bounds(*m, lo, hi, cen);
    double ex = hi.x - lo.x, ey = hi.y - lo.y, ez = hi.z - lo.z;
    double mx = std::max({ex, ey, ez}), mn = std::min({ex, ey, ez});
    double ratio = mn > 1e-9 ? mx / mn : 99.0;
    int tris = mesh_triangle_count(*m);
    if (tris >= 100 && ratio < 1.4) return "sphere";
    if (tris <= 48 && ratio < 1.4) return "cube";
    return "mesh";
}

/// One plain sentence describing one node.
std::string node_sentence(const Scene& s, const Node& n) {
    if (n.type == NodeType::Mesh) {
        const Mesh* m = mesh_of_node(s, n);
        int tris = m ? mesh_triangle_count(*m) : 0;
        std::string color = node_color_word(s, n);
        std::string shape = mesh_shape_word(s, n);
        return n.name + ": a " + (color.empty() ? "" : color + " ") + shape + ", " +
               std::to_string(tris) + " triangles.";
    }
    if (n.type == NodeType::Light) {
        std::string kind = n.light == LightType::Point   ? "point"
                           : n.light == LightType::Spot ? "spot"
                                                        : "sun";
        return n.name + ": a " + kind + " light.";
    }
    if (n.type == NodeType::Camera) return n.name + ": a camera.";
    if (n.type == NodeType::Bone) return n.name + ": a bone.";
    return n.name + ": an empty marker.";
}

// ---------------------------------------------------------------------------
// K03 — ux_prompt_to_asset
// ---------------------------------------------------------------------------

UxResult ux_prompt_to_asset_op(Document& doc, const nlohmann::json& op) {
    if (!op.contains("brief") || !op["brief"].is_string() ||
        trim(op["brief"].get<std::string>()).empty())
        return fail_result("ux_prompt_to_asset: say what to build, in one sentence — "
                           "like 'a red cube'.");
    const std::string brief = op["brief"].get<std::string>();
    // Compile first: no buildable object is refused here with the
    // compiler's own plain question, never guessed.
    IntentResult compiled = intent_compile_op(doc.scene, op);
    if (!compiled.ok)
        return fail_result("ux_prompt_to_asset: " + compiled.message);
    const nlohmann::json steps = compiled.data.value("plan", nlohmann::json::object())
                                     .value("steps", nlohmann::json::array());
    if (!steps.is_array() || steps.empty())
        return fail_result("ux_prompt_to_asset: the brief compiled to no steps, "
                           "so there is nothing to build.");
    // Snapshot after compiling, so a failed build restores the scene
    // but keeps the compiled plan.
    const nlohmann::json snapshot = scene_to_json(doc.scene);
    std::set<std::string> before_nodes;
    for (const auto& n : snapshot.value("nodes", nlohmann::json::array()))
        if (n.is_object() && n.contains("name")) before_nodes.insert(n["name"].get<std::string>());
    const size_t undo_saved = doc.undo.size();
    // Phase 1: validate the whole plan on a scratch copy.
    {
        Document scratch;
        if (!scene_from_json(snapshot, scratch.scene))
            return fail_result("ux_prompt_to_asset: could not copy the scene to check the plan on.");
        for (size_t i = 0; i < steps.size(); ++i) {
            OpResult r = apply_op(scratch, steps[i]);
            if (!r.ok) {
                return fail_result("ux_prompt_to_asset: I checked the plan before building and step " +
                                   std::to_string(i + 1) + " fails: " + r.message);
            }
        }
    }
    // Phase 2: apply live, restoring the snapshot on any failure.
    for (size_t i = 0; i < steps.size(); ++i) {
        OpResult r = apply_op(doc, steps[i]);
        if (!r.ok) {
            scene_from_json(snapshot, doc.scene);
            doc.undo.resize(undo_saved);
            doc.redo.clear();
            return fail_result("ux_prompt_to_asset: step " + std::to_string(i + 1) + " of " +
                               std::to_string(steps.size()) + " failed (" + r.message +
                               ") — nothing was built, the scene is as it was.");
        }
    }
    // The one visible result: the first mesh node the plan added,
    // measured live.
    std::string primary;
    for (const auto& n : doc.scene.nodes) {
        if (n.type == NodeType::Mesh && !before_nodes.count(n.name)) {
            primary = n.name;
            break;
        }
    }
    nlohmann::json added = nlohmann::json::array();
    for (const auto& n : doc.scene.nodes)
        if (!before_nodes.count(n.name)) added.push_back(n.name);
    if (primary.empty())
        return fail_result("ux_prompt_to_asset: the plan ran but added no mesh node, "
                           "so there is no visible result to show.");
    const Node& node = doc.scene.nodes[static_cast<size_t>(find_node(doc.scene, primary))];
    const Mesh* m = mesh_of_node(doc.scene, node);
    int tris = m ? mesh_triangle_count(*m) : 0;
    std::string color = node_color_word(doc.scene, node);
    std::string shape = mesh_shape_word(doc.scene, node);
    std::string sentence = "Built " + primary + ": a " + (color.empty() ? "" : color + " ") +
                           shape + ", " + std::to_string(tris) + " triangles.";
    return ok_result(sentence,
                     {{"brief", brief},
                      {"result", {{"name", primary},
                                 {"triangles", tris},
                                 {"color", color},
                                 {"shape", shape},
                                 {"summary", sentence}}},
                      {"steps_applied", static_cast<int>(steps.size())},
                      {"nodes_added", std::move(added)}});
}

// ---------------------------------------------------------------------------
// K04 — ux_nl_select
// ---------------------------------------------------------------------------

std::vector<std::string> ux_split_words(const std::string& s) {
    std::vector<std::string> out;
    std::string cur;
    for (char c : s) {
        if ((c >= 'a' && c <= 'z') || (c >= '0' && c <= '9')) {
            cur += c;
        } else if (!cur.empty()) {
            out.push_back(cur);
            cur.clear();
        }
    }
    if (!cur.empty()) out.push_back(cur);
    return out;
}

bool is_stopword(const std::string& w) {
    static const std::set<std::string> kStop = {
        "pick", "select", "the", "a", "an", "thing", "one", "that", "this",
        "please", "me", "my", "it", "is", "to", "of", "and", "or"};
    return kStop.count(w) > 0;
}

UxResult ux_nl_select_op(Scene& scene, const nlohmann::json& op) {
    if (!op.contains("say") || !op["say"].is_string() ||
        trim(op["say"].get<std::string>()).empty())
        return fail_result("ux_nl_select: say what to pick, in words — like 'pick the round thing'.");
    const std::string say = op["say"].get<std::string>();
    std::vector<std::string> words = ux_split_words(lower_copy(say));
    if (scene.nodes.empty())
        return fail_result("ux_nl_select: the scene is empty, so there is nothing to pick.");
    // Shape words in the phrase.
    std::string want_shape;
    for (const auto& w : words) {
        if (w == "round" || w == "sphere" || w == "ball") want_shape = "sphere";
        if (w == "cube" || w == "box" || w == "square" || w == "boxy") want_shape = "cube";
        if (w == "cylinder" || w == "tube") want_shape = "cylinder";
        if (w == "cone") want_shape = "cone";
        if (w == "torus" || w == "donut" || w == "ring") want_shape = "torus";
        if (w == "plane" || w == "flat") want_shape = "plane";
    }
    std::string want_color;
    for (const auto& w : words) {
        Vec3 rgb;
        if (is_color_word(w, rgb)) want_color = w;
    }
    // Measured extremes for size and position words.
    std::vector<int> meshes = ux_mesh_nodes(scene);
    double biggest_vol = -1, smallest_vol = 1e30;
    int biggest = -1, smallest = -1;
    double min_x = 1e30, max_x = -1e30, min_y = 1e30, max_y = -1e30, min_z = 1e30, max_z = -1e30;
    int leftmost = -1, rightmost = -1, highest = -1, lowest = -1, frontmost = -1, backmost = -1;
    for (int ni : meshes) {
        const Node& n = scene.nodes[static_cast<size_t>(ni)];
        const Mesh* m = mesh_of_node(scene, n);
        if (!m) continue;
        Vec3 lo, hi, cen;
        mesh_bounds(*m, lo, hi, cen);
        double vol = static_cast<double>(hi.x - lo.x) * (hi.y - lo.y) * (hi.z - lo.z);
        if (vol > biggest_vol) {
            biggest_vol = vol;
            biggest = ni;
        }
        if (vol < smallest_vol) {
            smallest_vol = vol;
            smallest = ni;
        }
        if (n.translation.x < min_x) {
            min_x = n.translation.x;
            leftmost = ni;
        }
        if (n.translation.x > max_x) {
            max_x = n.translation.x;
            rightmost = ni;
        }
        if (n.translation.y < min_y) {
            min_y = n.translation.y;
            lowest = ni;
        }
        if (n.translation.y > max_y) {
            max_y = n.translation.y;
            highest = ni;
        }
        if (n.translation.z < min_z) {
            min_z = n.translation.z;
            backmost = ni;
        }
        if (n.translation.z > max_z) {
            max_z = n.translation.z;
            frontmost = ni;
        }
    }
    bool want_big = false, want_small = false;
    bool want_left = false, want_right = false, want_high = false, want_low = false;
    bool want_front = false, want_back = false, want_center = false, want_light = false;
    for (const auto& w : words) {
        if (w == "big" || w == "biggest" || w == "large" || w == "largest" || w == "huge")
            want_big = true;
        if (w == "small" || w == "smallest" || w == "tiny" || w == "little") want_small = true;
        if (w == "left" || w == "leftmost") want_left = true;
        if (w == "right" || w == "rightmost") want_right = true;
        if (w == "high" || w == "highest" || w == "top" || w == "topmost" || w == "tall") want_high = true;
        if (w == "low" || w == "lowest" || w == "bottom" || w == "bottommost") want_low = true;
        if (w == "front" || w == "frontmost") want_front = true;
        if (w == "back" || w == "backmost" || w == "behind") want_back = true;
        if (w == "center" || w == "centre" || w == "middle") want_center = true;
        if (w == "light" || w == "lamp" || w == "sun") want_light = true;
    }
    // Score every node on live measurements.
    int best = -1, best_score = 0;
    std::vector<int> tied;
    std::map<int, std::vector<std::string>> reasons;
    for (int i = 0; i < static_cast<int>(scene.nodes.size()); ++i) {
        const Node& n = scene.nodes[static_cast<size_t>(i)];
        int score = 0;
        std::vector<std::string> why;
        if (n.type == NodeType::Mesh) {
            if (!want_shape.empty() && mesh_shape_word(scene, n) == want_shape) {
                score += 3;
                why.push_back("it is " + want_shape + "-shaped");
            }
            if (!want_color.empty() && node_color_word(scene, n) == want_color) {
                score += 3;
                why.push_back("it is " + want_color);
            }
            if (want_big && i == biggest) {
                score += 2;
                why.push_back("it is the biggest");
            }
            if (want_small && i == smallest) {
                score += 2;
                why.push_back("it is the smallest");
            }
            if (want_left && i == leftmost) {
                score += 2;
                why.push_back("it is the leftmost");
            }
            if (want_right && i == rightmost) {
                score += 2;
                why.push_back("it is the rightmost");
            }
            if (want_high && i == highest) {
                score += 2;
                why.push_back("it is the highest");
            }
            if (want_low && i == lowest) {
                score += 2;
                why.push_back("it is the lowest");
            }
            if (want_front && i == frontmost) {
                score += 2;
                why.push_back("it is the frontmost");
            }
            if (want_back && i == backmost) {
                score += 2;
                why.push_back("it is the backmost");
            }
            if (want_center) {
                double d = std::sqrt(static_cast<double>(n.translation.x) * n.translation.x +
                                     static_cast<double>(n.translation.z) * n.translation.z);
                bool closest = true;
                for (int oj : meshes) {
                    if (oj == i) continue;
                    const Node& on = scene.nodes[static_cast<size_t>(oj)];
                    double od =
                        std::sqrt(static_cast<double>(on.translation.x) * on.translation.x +
                                  static_cast<double>(on.translation.z) * on.translation.z);
                    if (od < d - 1e-9) {
                        closest = false;
                        break;
                    }
                }
                if (closest) {
                    score += 2;
                    why.push_back("it is the closest to the middle");
                }
            }
        }
        if (want_light && n.type == NodeType::Light) {
            score += 3;
            why.push_back("it is a light");
        }
        for (const auto& w : words) {
            if (is_stopword(w) || w == want_shape || w == want_color) continue;
            if (lower_copy(n.name).find(w) != std::string::npos) {
                score += 2;
                why.push_back("its name mentions '" + w + "'");
            }
        }
        reasons[i] = why;
        if (score > best_score) {
            best_score = score;
            best = i;
            tied = {i};
        } else if (score == best_score && score > 0) {
            tied.push_back(i);
        }
    }
    if (best < 0) {
        std::string names;
        for (const auto& n : scene.nodes) {
            if (!names.empty()) names += ", ";
            names += n.name;
        }
        return fail_result("ux_nl_select: nothing here looks like '" + say +
                           "'. The scene holds: " + names + ".");
    }
    if (tied.size() > 1) {
        std::string names;
        for (int t : tied) {
            if (!names.empty()) names += " and ";
            names += scene.nodes[static_cast<size_t>(t)].name;
        }
        return fail_result("ux_nl_select: '" + say + "' could be " + names +
                           " — they match equally. Say which one, by name or by "
                           "something that sets it apart.");
    }
    scene.selection = best;
    scene.edit_mode = EditMode::Object;
    const Node& picked = scene.nodes[static_cast<size_t>(best)];
    std::string why;
    for (size_t i = 0; i < reasons[best].size(); ++i) {
        if (i > 0) why += i + 1 == reasons[best].size() ? " and " : ", ";
        why += reasons[best][i];
    }
    std::string sentence = "Picked " + picked.name + (why.empty() ? "." : " because " + why + ".");
    return ok_result(sentence,
                     {{"say", say},
                      {"selected", picked.name},
                      {"score", best_score},
                      {"why", reasons[best]},
                      {"sentence", sentence}});
}

// ---------------------------------------------------------------------------
// K05 — ux_progressive
// ---------------------------------------------------------------------------

UxResult ux_progressive_op(const Scene& scene, const nlohmann::json& op) {
    const std::string action = jstr(op, "action", "summary");
    if (action == "summary") {
        nlohmann::json lines = nlohmann::json::array();
        for (const auto& n : scene.nodes) lines.push_back(node_sentence(scene, n));
        std::string totals = std::to_string(scene.nodes.size()) + " object" +
                             (scene.nodes.size() == 1 ? "" : "s") + ", " +
                             std::to_string(scene_triangle_count(scene)) + " triangles in total.";
        lines.push_back(totals);
        return ok_result(totals,
                         {{"action", "summary"},
                          {"lines", std::move(lines)},
                          {"objects", static_cast<int>(scene.nodes.size())},
                          {"triangles", scene_triangle_count(scene)},
                          {"detail", "ask for 'detail' with a target to go one step deeper"}});
    }
    if (action != "detail")
        return fail_result("ux_progressive: unknown action '" + action +
                           "' (fix: use 'summary' or 'detail').");
    const std::string target = jstr(op, "target", "");
    if (target.empty())
        return fail_result("ux_progressive: 'detail' needs a 'target' naming the object.");
    int ni = find_node(scene, target);
    if (ni < 0)
        return fail_result("ux_progressive: no object named '" + target + "' in the scene.");
    const Node& n = scene.nodes[static_cast<size_t>(ni)];
    nlohmann::json detail = nlohmann::json::object();
    detail["name"] = n.name;
    detail["type"] = node_type_name(n.type);
    detail["translation"] = {n.translation.x, n.translation.y, n.translation.z};
    detail["scale"] = {n.scale.x, n.scale.y, n.scale.z};
    const Mesh* m = mesh_of_node(scene, n);
    if (m) {
        Vec3 lo, hi, cen;
        mesh_bounds(*m, lo, hi, cen);
        detail["triangles"] = mesh_triangle_count(*m);
        detail["vertices"] = static_cast<int>(m->positions.size());
        detail["bounds_min"] = {lo.x, lo.y, lo.z};
        detail["bounds_max"] = {hi.x, hi.y, hi.z};
        detail["size"] = {hi.x - lo.x, hi.y - lo.y, hi.z - lo.z};
        detail["smooth"] = m->smooth;
        detail["modifiers"] = static_cast<int>(m->modifiers.size());
        detail["lod_levels"] = static_cast<int>(m->lods.size());
        detail["skin_joints"] = static_cast<int>(m->joints.size());
        detail["has_uvs"] = !m->corner_attr.empty();
        int mi = n.material;
        if (mi >= 0 && mi < static_cast<int>(scene.materials.size())) {
            const Material& mat = scene.materials[static_cast<size_t>(mi)];
            detail["material"] = {{"name", mat.name},
                                  {"color", nearest_color_word(mat.albedo)},
                                  {"roughness", mat.roughness},
                                  {"metallic", mat.metallic}};
        }
    }
    if (n.type == NodeType::Light) {
        detail["light"] = n.light == LightType::Point   ? "point"
                          : n.light == LightType::Spot ? "spot"
                                                       : "sun";
        detail["light_intensity"] = n.light_intensity;
        detail["light_color"] = nearest_color_word(n.light_color);
    }
    std::string sentence = node_sentence(scene, n);
    return ok_result(sentence + " Ask for the numbers and they are all here.",
                     {{"action", "detail"}, {"detail", std::move(detail)}});
}

// ---------------------------------------------------------------------------
// K06 — ux_assumption_prompt
// ---------------------------------------------------------------------------

UxResult ux_assumption_prompt_op(Scene& scene, const nlohmann::json& op) {
    IntentResult assumptions = intent_assumptions_op(scene, op);
    if (!assumptions.ok)
        return fail_result("ux_assumption_prompt: " + assumptions.message);
    nlohmann::json prompts = nlohmann::json::array();
    for (const auto& a : assumptions.data.value("assumptions", nlohmann::json::array())) {
        if (!a.is_string()) continue;
        std::string text = trim(a.get<std::string>());
        while (!text.empty() && (text.back() == '.' || text.back() == ' ')) text.pop_back();
        std::string question;
        if (!text.empty() && text[0] >= 'a' && text[0] <= 'z')
            question = "I'll assume " + text + " — is that right?";
        else
            question = "Assume: " + text + " — is that right?";
        prompts.push_back({{"assumption", text}, {"question", question}});
    }
    if (prompts.empty()) {
        return ok_result("No assumptions — the brief said everything.",
                         {{"brief", assumptions.data.value("brief", std::string(""))},
                          {"prompts", std::move(prompts)},
                          {"count", 0}});
    }
    // Capture the count before moving `prompts` into the data: the
    // message and the count both read it, and argument evaluation
    // order is unspecified, so reading it after the move would see
    // a moved-from (empty) array.
    const int n = static_cast<int>(prompts.size());
    return ok_result("Before I build, " + std::to_string(n) + " thing" + (n == 1 ? "" : "s") +
                         " need a yes or a correction.",
                     {{"brief", assumptions.data.value("brief", std::string(""))},
                      {"prompts", std::move(prompts)},
                      {"count", n}});
}

// ---------------------------------------------------------------------------
// K07 — ux_explain_undo
// ---------------------------------------------------------------------------

UxResult ux_explain_undo_op(Document& doc, const nlohmann::json& op) {
    (void)op;
    if (doc.undo.empty())
        return fail_result("ux_explain_undo: there is nothing to undo yet — "
                           "make a change first, then undo it.");
    SceneDiff d = diff_scene_json(doc.undo.back(), scene_to_json(doc.scene));
    if (!doc.undo_once())
        return fail_result("ux_explain_undo: the undo failed even though there was one to do.");
    std::string sentence;
    if (d.sentences.empty()) {
        sentence = "Undid the last change, but nothing visible changed.";
    } else {
        sentence = "Undid: ";
        for (size_t i = 0; i < d.sentences.size(); ++i) {
            if (i > 0) sentence += " ";
            sentence += d.sentences[i];
        }
    }
    return ok_result(sentence,
                     {{"undid", d.sentences},
                      {"changes", std::move(d.changes)},
                      {"remaining_undo", static_cast<int>(doc.undo.size())},
                      {"redo_available", !doc.redo.empty()}});
}

// ---------------------------------------------------------------------------
// K08 — ux_canvas_markers
// ---------------------------------------------------------------------------

int next_marker_seq(UxState& u) { return ++u.seq; }

Vec3 marker_anchor(const Scene& s, const Node& n) {
    const Mesh* m = mesh_of_node(s, n);
    if (!m || m->positions.empty()) return n.translation;
    Vec3 lo, hi, cen;
    mesh_bounds(*m, lo, hi, cen);
    // Anchor at the mesh centroid in world space (node translation
    // plus the local centroid, unrotated — the marker names the
    // object, it does not pretend to track a vertex).
    return {n.translation.x + cen.x, n.translation.y + cen.y, n.translation.z + cen.z};
}

UxResult ux_canvas_markers_op(Scene& scene, const nlohmann::json& op) {
    const std::string action = jstr(op, "action", "list");
    UxState& u = scene.ux;
    if (action == "list") {
        return ok_result(std::to_string(u.markers.size()) + " marker" +
                             (u.markers.size() == 1 ? "" : "s") + " on the canvas.",
                         {{"action", "list"},
                          {"markers", u.markers},
                          {"count", static_cast<int>(u.markers.size())}});
    }
    if (action == "clear") {
        std::string id = jstr(op, "id", "");
        if (!id.empty()) {
            size_t before = u.markers.size();
            u.markers.erase(std::remove_if(u.markers.begin(), u.markers.end(),
                                           [&](const nlohmann::json& mk) {
                                               return mk.is_object() &&
                                                      mk.value("id", std::string("")) == id;
                                           }),
                            u.markers.end());
            if (u.markers.size() == before)
                return fail_result("ux_canvas_markers: no marker with id '" + id + "'.");
            return ok_result("Removed marker " + id + ".",
                             {{"action", "clear"}, {"id", id},
                              {"count", static_cast<int>(u.markers.size())}});
        }
        int removed = static_cast<int>(u.markers.size());
        u.markers = nlohmann::json::array();
        return ok_result("Cleared " + std::to_string(removed) + " marker" +
                             (removed == 1 ? "" : "s") + ".",
                         {{"action", "clear"}, {"removed", removed}, {"count", 0}});
    }
    if (action == "add") {
        const std::string target = jstr(op, "target", "");
        const std::string message = jstr(op, "message", "");
        if (target.empty() || message.empty())
            return fail_result("ux_canvas_markers: 'add' needs a 'target' (a node name) and a "
                               "'message' saying what is wrong there.");
        int ni = find_node(scene, target);
        if (ni < 0)
            return fail_result("ux_canvas_markers: no node named '" + target +
                               "' to put a marker on.");
        std::string severity = jstr(op, "severity", "warning");
        if (severity != "info" && severity != "warning" && severity != "error")
            return fail_result("ux_canvas_markers: severity must be 'info', 'warning' or "
                               "'error', not '" + severity + "'.");
        const Node& n = scene.nodes[static_cast<size_t>(ni)];
        Vec3 anchor = marker_anchor(scene, n);
        std::string id = "m" + std::to_string(next_marker_seq(u));
        u.markers.push_back({{"id", id},
                             {"target", target},
                             {"anchor", {anchor.x, anchor.y, anchor.z}},
                             {"severity", severity},
                             {"message", message},
                             {"code", jstr(op, "code", "")},
                             {"tick", scene.protocol.tick}});
        return ok_result("Put a " + severity + " marker on " + target + ": " + message,
                         {{"action", "add"},
                          {"id", id},
                          {"target", target},
                          {"anchor", {anchor.x, anchor.y, anchor.z}},
                          {"severity", severity},
                          {"message", message},
                          {"count", static_cast<int>(u.markers.size())}});
    }
    if (action == "from_gate") {
        GateResult gate = gate_validate_op(scene, op);
        if (!gate.ok)
            return fail_result("ux_canvas_markers: the gate could not run, so there is "
                               "nothing to mark: " + gate.message);
        int added = 0;
        for (const auto& f : gate.data.value("findings", nlohmann::json::array())) {
            if (!f.is_object()) continue;
            std::string target = f.value("mesh", std::string(""));
            std::string message = f.value("message", std::string(""));
            std::string code = f.value("code", std::string(""));
            if (target.empty() || message.empty()) continue;
            bool exists = false;
            for (const auto& mk : u.markers) {
                if (mk.is_object() && mk.value("target", std::string("")) == target &&
                    mk.value("code", std::string("")) == code) {
                    exists = true;
                    break;
                }
            }
            if (exists) continue;
            int ni = find_node(scene, target);
            if (ni < 0) continue;
            std::string severity = f.value("severity", std::string("warn"));
            if (severity == "fail") severity = "error";
            if (severity != "error" && severity != "warning" && severity != "info")
                severity = "warning";
            const Node& n = scene.nodes[static_cast<size_t>(ni)];
            Vec3 anchor = marker_anchor(scene, n);
            std::string id = "m" + std::to_string(next_marker_seq(u));
            u.markers.push_back({{"id", id},
                                 {"target", target},
                                 {"anchor", {anchor.x, anchor.y, anchor.z}},
                                 {"severity", severity},
                                 {"message", message},
                                 {"code", code},
                                 {"tick", scene.protocol.tick}});
            ++added;
        }
        return ok_result("Marked " + std::to_string(added) + " gate finding" +
                             (added == 1 ? "" : "s") + " on the canvas.",
                         {{"action", "from_gate"},
                          {"added", added},
                          {"gate_verdict", gate.data.value("verdict", std::string(""))},
                          {"count", static_cast<int>(u.markers.size())}});
    }
    return fail_result("ux_canvas_markers: unknown action '" + action +
                       "' (fix: use 'add', 'list', 'clear' or 'from_gate').");
}

// ---------------------------------------------------------------------------
// K09 — ux_plain_diff
// ---------------------------------------------------------------------------

UxResult ux_plain_diff_op(Document& doc, const nlohmann::json& op) {
    nlohmann::json before, after;
    if (op.contains("before") && op["before"].is_object()) {
        before = op["before"];
    } else if (!doc.undo.empty()) {
        before = doc.undo.back();
    } else {
        return fail_result("ux_plain_diff: nothing has changed yet — make a change first, "
                           "or pass a 'before' scene to compare against.");
    }
    if (op.contains("after") && op["after"].is_object()) {
        after = op["after"];
    } else {
        after = scene_to_json(doc.scene);
    }
    SceneDiff d = diff_scene_json(before, after);
    std::string message;
    if (d.sentences.empty()) {
        message = "Nothing changed.";
    } else {
        for (size_t i = 0; i < d.sentences.size(); ++i) {
            if (i > 0) message += " ";
            message += d.sentences[i];
        }
    }
    return ok_result(message,
                     {{"changed", !d.sentences.empty()},
                      {"sentences", d.sentences},
                      {"changes", std::move(d.changes)},
                      {"change_count", static_cast<int>(d.sentences.size())}});
}

// ---------------------------------------------------------------------------
// K10 — ux_plain_confidence
// ---------------------------------------------------------------------------

std::string confidence_word(double c) {
    if (c >= 0.9) return "certain";
    if (c >= 0.75) return "confident";
    if (c >= 0.6) return "fairly sure";
    if (c >= 0.4) return "unsure";
    if (c >= 0.2) return "doubtful";
    return "guessing";
}

UxResult ux_plain_confidence_op(Scene& scene, const nlohmann::json& op) {
    (void)op;
    VerifyResult v = verify_confidence_op(scene, nlohmann::json::object());
    if (!v.ok)
        return fail_result("ux_plain_confidence: " + v.message);
    double confidence = v.data.value("confidence", 0.0);
    std::string word = confidence_word(confidence);
    std::string weakest;
    double weakest_conf = 2.0;
    nlohmann::json checks = nlohmann::json::array();
    for (const auto& c : v.data.value("checks", nlohmann::json::array())) {
        if (!c.is_object()) continue;
        double cc = c.value("confidence", 0.0);
        checks.push_back({{"name", c.value("name", std::string(""))},
                          {"word", confidence_word(cc)},
                          {"confidence", cc},
                          {"score", c.value("score", 0.0)}});
        if (cc < weakest_conf) {
            weakest_conf = cc;
            weakest = c.value("name", std::string(""));
        }
    }
    std::string message = "I'm " + word + " this matches the brief.";
    if (!weakest.empty()) {
        message += " The weakest part is the " + weakest + " check, where I'm " +
                   confidence_word(weakest_conf) + ".";
    }
    return ok_result(message,
                     {{"word", word},
                      {"confidence", confidence},
                      {"weakest", weakest},
                      {"weakest_word", weakest.empty() ? std::string("") : confidence_word(weakest_conf)},
                      {"checks", std::move(checks)}});
}

}  // namespace kiln
