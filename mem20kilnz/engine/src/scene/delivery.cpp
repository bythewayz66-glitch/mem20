#include "delivery.hpp"

#include "scene.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <map>
#include <set>
#include <utility>

namespace kiln {
namespace {

using nlohmann::json;

DeliveryResult fail(const std::string& m) {
    DeliveryResult r; r.ok = false; r.message = m; return r;
}
DeliveryResult ok(json data, const std::string& m = "") {
    DeliveryResult r; r.ok = true; r.message = m;
    r.data = std::move(data); return r;
}
double num(const json& op, const char* k, double d) {
    return op.contains(k) && op[k].is_number() ? op[k].get<double>() : d;
}
std::string str(const json& op, const char* k, const std::string& d = "") {
    return op.contains(k) && op[k].is_string() ? op[k].get<std::string>() : d;
}
double clampd(double v, double lo, double hi) {
    return std::max(lo, std::min(hi, v));
}
json str_array(const std::vector<std::string>& v) {
    json a = json::array();
    for (const auto& s : v) a.push_back(s);
    return a;
}

// Stated platform presets: triangle / texture-byte / total-byte /
// material budgets. Declared models, adjustable per profile.
struct Preset { double tris, tex, total, mats; };
const std::map<std::string, Preset>& presets() {
    static const std::map<std::string, Preset> p = {
        {"mobile", {100000, 16.0 * 1048576, 32.0 * 1048576, 32}},
        {"web", {500000, 32.0 * 1048576, 64.0 * 1048576, 64}},
        {"desktop", {2000000, 256.0 * 1048576, 512.0 * 1048576, 256}},
        {"ar_vr", {200000, 32.0 * 1048576, 64.0 * 1048576, 64}},
        {"print", {5000000, 0, 1024.0 * 1048576, 1024}},
    };
    return p;
}
// Stated SPDX subset -> attribution required?
const std::map<std::string, bool>& licenses() {
    static const std::map<std::string, bool> l = {
        {"CC0-1.0", false}, {"MIT", true}, {"Apache-2.0", true},
        {"CC-BY-4.0", true}, {"CC-BY-SA-4.0", true},
        {"CC-BY-NC-4.0", true}, {"GPL-3.0-only", true},
        {"LicenseRef-Proprietary", false},
    };
    return l;
}
const std::map<std::string, double>& unit_metres() {
    static const std::map<std::string, double> u = {
        {"mm", 0.001}, {"cm", 0.01}, {"m", 1.0},
        {"in", 0.0254}, {"ft", 0.3048},
    };
    return u;
}

struct Measure {
    double nodes = 0, mesh_nodes = 0, meshes = 0, vertices = 0;
    double triangles = 0, materials = 0, textures = 0, clips = 0;
    double texture_bytes = 0, geometry_bytes = 0, total_bytes = 0;
    double orphan_meshes = 0, unmaterialed = 0, broken_tex_refs = 0;
    double height = 0, diag = 0;
    bool have_box = false;
    double lo[3] = {0, 0, 0}, hi[3] = {0, 0, 0};
};
// Stated byte model: 32 B/vertex (pos+normal+uv), 12 B/triangle
// (3 uint32 indices), 256 B/node, 512 B/material, texture bytes
// actual when present else width*height*4.
Measure measure(const Scene& s) {
    Measure m;
    m.nodes = static_cast<double>(s.nodes.size());
    m.meshes = static_cast<double>(s.meshes.size());
    m.materials = static_cast<double>(s.materials.size());
    m.textures = static_cast<double>(s.textures.size());
    m.clips = static_cast<double>(s.clips.size());
    std::set<int> referenced;
    for (const auto& n : s.nodes) {
        if (n.type != NodeType::Mesh) continue;
        m.mesh_nodes++;
        if (n.mesh >= 0) referenced.insert(n.mesh);
        if (n.material < 0 ||
            n.material >= static_cast<int>(s.materials.size()))
            m.unmaterialed++;
        if (n.mesh < 0 || n.mesh >= static_cast<int>(s.meshes.size()))
            continue;
        const Mesh& mesh = s.meshes[static_cast<size_t>(n.mesh)];
        for (const auto& p : mesh.positions) {
            double w[3] = {n.translation.x + p.x * n.scale.x,
                           n.translation.y + p.y * n.scale.y,
                           n.translation.z + p.z * n.scale.z};
            if (!m.have_box) {
                for (int i = 0; i < 3; ++i) m.lo[i] = m.hi[i] = w[i];
                m.have_box = true;
            } else {
                for (int i = 0; i < 3; ++i) {
                    m.lo[i] = std::min(m.lo[i], w[i]);
                    m.hi[i] = std::max(m.hi[i], w[i]);
                }
            }
        }
    }
    for (const auto& mesh : s.meshes) {
        m.vertices += static_cast<double>(mesh.positions.size());
        m.triangles += static_cast<double>(mesh.indices.size()) / 3.0;
    }
    for (size_t i = 0; i < s.meshes.size(); ++i)
        if (!referenced.count(static_cast<int>(i))) m.orphan_meshes++;
    for (const auto& t : s.textures)
        m.texture_bytes += t.bytes.empty()
            ? static_cast<double>(t.width) * t.height * 4.0
            : static_cast<double>(t.bytes.size());
    for (const auto& mat : s.materials) {
        const int slots[5] = {mat.tex_base_color,
            mat.tex_metallic_roughness, mat.tex_normal,
            mat.tex_occlusion, mat.tex_emissive};
        for (int v : slots)
            if (v >= static_cast<int>(s.textures.size()))
                m.broken_tex_refs++;
    }
    m.geometry_bytes = m.vertices * 32.0 + m.triangles * 12.0;
    m.total_bytes = m.geometry_bytes + m.texture_bytes +
                    m.nodes * 256.0 + m.materials * 512.0;
    if (m.have_box) {
        double d[3] = {m.hi[0] - m.lo[0], m.hi[1] - m.lo[1],
                       m.hi[2] - m.lo[2]};
        m.height = d[1];
        m.diag = std::sqrt(d[0] * d[0] + d[1] * d[1] + d[2] * d[2]);
    }
    return m;
}
json measure_json(const Measure& m) {
    return {{"nodes", m.nodes}, {"mesh_nodes", m.mesh_nodes},
            {"meshes", m.meshes}, {"vertices", m.vertices},
            {"triangles", m.triangles}, {"materials", m.materials},
            {"textures", m.textures}, {"clips", m.clips},
            {"texture_bytes", m.texture_bytes},
            {"geometry_bytes", m.geometry_bytes},
            {"total_bytes", m.total_bytes},
            {"byte_model", "32B/vertex+12B/triangle+256B/node+"
                           "512B/material+texture bytes"},
            {"orphan_meshes", m.orphan_meshes},
            {"unmaterialed_nodes", m.unmaterialed},
            {"broken_texture_refs", m.broken_tex_refs},
            {"height", m.height}, {"bbox_diag", m.diag}};
}
std::string checksum_of(const Scene& s, const Measure& m) {
    // FNV-1a over names, counts and material colours: any rename,
    // recount or recolour changes the manifest checksum.
    uint64_t h = 1469598103934665603ull;
    auto mix = [&h](const std::string& v) {
        for (unsigned char c : v) { h ^= c; h *= 1099511628211ull; }
    };
    for (const auto& n : s.nodes) mix(n.name + ";");
    for (const auto& mat : s.materials) {
        char buf[96];
        std::snprintf(buf, sizeof buf, "%s:%.4f,%.4f,%.4f;",
                      mat.name.c_str(), mat.albedo.x, mat.albedo.y,
                      mat.albedo.z);
        mix(buf);
    }
    char buf[128];
    std::snprintf(buf, sizeof buf, "%.0f/%.0f/%.0f/%.0f", m.vertices,
                  m.triangles, m.materials, m.textures);
    mix(buf);
    char out[32];
    std::snprintf(out, sizeof out, "fnv1a:%016llx",
                  static_cast<unsigned long long>(h));
    return out;
}
DeliveryProfile* find_profile(Scene& s, const std::string& name) {
    for (auto& p : s.delivery.profiles)
        if (p.name == name) return &p;
    return nullptr;
}
const DeliveryProfile* find_profile_c(const Scene& s,
                                      const std::string& name) {
    for (const auto& p : s.delivery.profiles)
        if (p.name == name) return &p;
    return nullptr;
}
// Resolve profile: named, else first declared, else a stated
// default web profile (named as such in output).
DeliveryProfile resolve_profile(const Scene& s, const json& op,
                                std::string& err) {
    std::string name = str(op, "profile", str(op, "name"));
    if (!name.empty()) {
        const DeliveryProfile* p = find_profile_c(s, name);
        if (!p) { err = "unknown delivery profile: " + name; return {}; }
        return *p;
    }
    if (!s.delivery.profiles.empty()) return s.delivery.profiles[0];
    DeliveryProfile d;
    d.name = "default-web";
    const Preset& pr = presets().at("web");
    d.max_triangles = pr.tris; d.max_texture_bytes = pr.tex;
    d.max_total_bytes = pr.total; d.max_materials = pr.mats;
    return d;
}
json profile_json(const DeliveryProfile& p) {
    return {{"name", p.name}, {"platform", p.platform},
            {"max_triangles", p.max_triangles},
            {"max_texture_bytes", p.max_texture_bytes},
            {"max_total_bytes", p.max_total_bytes},
            {"max_materials", p.max_materials},
            {"background", {p.background[0], p.background[1],
                            p.background[2]}},
            {"reference_height", p.reference_height},
            {"unit", p.unit}};
}
struct BudgetLine { std::string metric; double value, limit; bool over; };
std::vector<BudgetLine> budget_lines(const Measure& m,
                                     const DeliveryProfile& p) {
    std::vector<BudgetLine> v = {
        {"triangles", m.triangles, p.max_triangles, false},
        {"texture_bytes", m.texture_bytes, p.max_texture_bytes, false},
        {"total_bytes", m.total_bytes, p.max_total_bytes, false},
        {"materials", m.materials, p.max_materials, false}};
    for (auto& l : v) l.over = l.limit > 0 && l.value > l.limit;
    return v;
}
json budget_json(const std::vector<BudgetLine>& lines) {
    json a = json::array();
    for (const auto& l : lines)
        a.push_back({{"metric", l.metric}, {"value", l.value},
                     {"limit", l.limit}, {"over", l.over},
                     {"headroom_frac", l.limit > 0
                          ? 1.0 - l.value / l.limit : 0.0}});
    return a;
}
// Deuteranopia simulation (stated matrix, Machado-style).
void simulate_deuteranopia(const double in[3], double out[3]) {
    out[0] = 0.367 * in[0] + 0.861 * in[1] - 0.228 * in[2];
    out[1] = 0.280 * in[0] + 0.673 * in[1] + 0.047 * in[2];
    out[2] = -0.012 * in[0] + 0.043 * in[1] + 0.969 * in[2];
    for (int i = 0; i < 3; ++i) out[i] = clampd(out[i], 0, 1);
}
double colour_dist(const double a[3], const double b[3]) {
    double d0 = a[0] - b[0], d1 = a[1] - b[1], d2 = a[2] - b[2];
    return std::sqrt(d0 * d0 + d1 * d1 + d2 * d2);
}
double luminance(const double c[3]) {
    auto lin = [](double v) {
        return v <= 0.03928 ? v / 12.92
                            : std::pow((v + 0.055) / 1.055, 2.4);
    };
    return 0.2126 * lin(c[0]) + 0.7152 * lin(c[1]) +
           0.0722 * lin(c[2]);
}
double contrast_ratio(const double a[3], const double b[3]) {
    double la = luminance(a), lb = luminance(b);
    if (la < lb) std::swap(la, lb);
    return (la + 0.05) / (lb + 0.05);
}
struct Confusable { std::string a, b; size_t ai, bi; double dist, sim_dist; };
std::vector<Confusable> confusable_pairs(const Scene& s,
                                         double threshold) {
    std::vector<Confusable> out;
    for (size_t i = 0; i < s.materials.size(); ++i)
        for (size_t j = i + 1; j < s.materials.size(); ++j) {
            double a[3] = {s.materials[i].albedo.x,
                           s.materials[i].albedo.y,
                           s.materials[i].albedo.z};
            double b[3] = {s.materials[j].albedo.x,
                           s.materials[j].albedo.y,
                           s.materials[j].albedo.z};
            double sa[3], sb[3];
            simulate_deuteranopia(a, sa);
            simulate_deuteranopia(b, sb);
            double d = colour_dist(a, b), sd = colour_dist(sa, sb);
            // Confusable: distinguishable normally, not simulated.
            if (d >= threshold && sd < threshold)
                out.push_back({s.materials[i].name,
                               s.materials[j].name, i, j, d, sd});
        }
    return out;
}
bool name_char_ok(char c) {
    return (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') ||
           (c >= '0' && c <= '9') || c == '_' || c == '-' || c == '.';
}
std::vector<std::string> bad_names(const Scene& s) {
    std::vector<std::string> out;
    for (const auto& n : s.nodes) {
        bool bad = n.name.empty();
        for (char c : n.name) if (!name_char_ok(c)) bad = true;
        if (bad) out.push_back(n.name);
    }
    return out;
}
std::string sanitize_name(const std::string& n) {
    std::string out;
    for (char c : n) out += name_char_ok(c) ? c : '_';
    if (out.empty()) out = "node";
    return out;
}
// Motion flash proxy: direction reversals per second per track
// component. >3/s is the WCAG flash threshold this proxies.
struct MotionIssue { std::string clip, node; double reversals_per_sec; };
std::vector<MotionIssue> motion_issues(const Scene& s, double limit) {
    std::vector<MotionIssue> out;
    for (const auto& clip : s.clips) {
        double fps = clip.fps > 0 ? clip.fps : 24.0;
        for (const auto& tr : clip.tracks) {
            if (tr.keys.size() < 3) continue;
            double span = std::max(1.0, static_cast<double>(
                tr.keys.back().frame - tr.keys.front().frame)) / fps;
            for (int comp = 0; comp < 3; ++comp) {
                int reversals = 0, prev_sign = 0;
                for (size_t k = 1; k < tr.keys.size(); ++k) {
                    double a = comp == 0 ? tr.keys[k - 1].value.x
                             : comp == 1 ? tr.keys[k - 1].value.y
                                         : tr.keys[k - 1].value.z;
                    double b = comp == 0 ? tr.keys[k].value.x
                             : comp == 1 ? tr.keys[k].value.y
                                         : tr.keys[k].value.z;
                    int sign = (b > a) - (b < a);
                    if (sign != 0 && prev_sign != 0 &&
                        sign != prev_sign)
                        reversals++;
                    if (sign != 0) prev_sign = sign;
                }
                double rps = reversals / span;
                if (rps > limit)
                    out.push_back({clip.name, tr.node, rps});
            }
        }
    }
    return out;
}
std::vector<std::string> mesh_node_names(const Scene& s) {
    std::vector<std::string> out;
    for (const auto& n : s.nodes)
        if (n.type == NodeType::Mesh) out.push_back(n.name);
    return out;
}
std::vector<std::string> missing_alt(const Scene& s) {
    std::vector<std::string> out;
    for (const auto& name : mesh_node_names(s)) {
        auto it = s.delivery.alt_text.find(name);
        if (it == s.delivery.alt_text.end() || it->second.empty())
            out.push_back(name);
    }
    return out;
}
const Node* find_node(const Scene& s, const std::string& name) {
    for (const auto& n : s.nodes)
        if (n.name == name) return &n;
    return nullptr;
}
std::string generated_alt(const Scene& s, const Node& n) {
    // Assembled only from measured facts.
    char buf[512];
    std::string mat = "no material";
    if (n.material >= 0 &&
        n.material < static_cast<int>(s.materials.size()))
        mat = "material " + s.materials[static_cast<size_t>(n.material)].name;
    double tris = 0;
    double dims[3] = {0, 0, 0};
    if (n.mesh >= 0 && n.mesh < static_cast<int>(s.meshes.size())) {
        const Mesh& mesh = s.meshes[static_cast<size_t>(n.mesh)];
        tris = static_cast<double>(mesh.indices.size()) / 3.0;
        bool have = false;
        double lo[3] = {0, 0, 0}, hi[3] = {0, 0, 0};
        for (const auto& p : mesh.positions) {
            double w[3] = {p.x * n.scale.x, p.y * n.scale.y,
                           p.z * n.scale.z};
            if (!have) {
                for (int i = 0; i < 3; ++i) lo[i] = hi[i] = w[i];
                have = true;
            } else {
                for (int i = 0; i < 3; ++i) {
                    lo[i] = std::min(lo[i], w[i]);
                    hi[i] = std::max(hi[i], w[i]);
                }
            }
        }
        for (int i = 0; i < 3; ++i) dims[i] = hi[i] - lo[i];
    }
    std::snprintf(buf, sizeof buf,
                  "%s: mesh part, %.0f triangles, %s, "
                  "size %.2f x %.2f x %.2f units",
                  n.name.c_str(), tris, mat.c_str(), dims[0], dims[1],
                  dims[2]);
    return buf;
}
std::vector<std::string> audit_issues(const Scene& s,
                                      const DeliveryProfile& p) {
    std::vector<std::string> issues;
    Measure m = measure(s);
    for (const auto& l : budget_lines(m, p))
        if (l.over) issues.push_back("over_budget:" + l.metric);
    if (m.orphan_meshes > 0) issues.push_back("orphan_meshes");
    if (m.unmaterialed > 0) issues.push_back("unmaterialed_nodes");
    if (m.broken_tex_refs > 0) issues.push_back("broken_texture_refs");
    if (s.delivery.license.empty()) issues.push_back("license_undeclared");
    else if (licenses().at(s.delivery.license) &&
             s.delivery.attributions.empty() &&
             s.delivery.license_holder.empty())
        issues.push_back("attribution_missing");
    if (!missing_alt(s).empty()) issues.push_back("alt_text_missing");
    if (!confusable_pairs(s, 0.15).empty())
        issues.push_back("color_vision_confusable");
    if (!bad_names(s).empty()) issues.push_back("unsafe_names");
    if (!motion_issues(s, 3.0).empty())
        issues.push_back("motion_flash_risk");
    return issues;
}

}  // namespace

json delivery_to_json(const DeliveryState& st) {
    json j = json::object();
    json profs = json::array();
    for (const auto& p : st.profiles) profs.push_back(profile_json(p));
    j["profiles"] = profs;
    j["license"] = st.license;
    j["license_holder"] = st.license_holder;
    json attrs = json::array();
    for (const auto& a : st.attributions)
        attrs.push_back({{"holder", a.holder}, {"work", a.work},
                         {"license", a.license}});
    j["attributions"] = attrs;
    j["alt_text"] = st.alt_text;
    j["alt_source"] = st.alt_source;
    json pins = json::array();
    for (const auto& p : st.pins)
        pins.push_back({{"name", p.name}, {"checksum", p.checksum},
                        {"triangles", p.triangles},
                        {"total_bytes", p.total_bytes},
                        {"tick", p.tick}});
    j["pins"] = pins;
    j["tick"] = st.tick;
    return j;
}
void delivery_from_json(const json& j, DeliveryState& st) {
    st = DeliveryState{};
    if (!j.is_object()) return;
    if (j.contains("profiles") && j["profiles"].is_array())
        for (const auto& jp : j["profiles"]) {
            if (!jp.is_object()) continue;
            DeliveryProfile p;
            p.name = jp.value("name", "");
            p.platform = jp.value("platform", "web");
            p.max_triangles = jp.value("max_triangles", 0.0);
            p.max_texture_bytes = jp.value("max_texture_bytes", 0.0);
            p.max_total_bytes = jp.value("max_total_bytes", 0.0);
            p.max_materials = jp.value("max_materials", 0.0);
            if (jp.contains("background") &&
                jp["background"].is_array() &&
                jp["background"].size() == 3)
                for (int i = 0; i < 3; ++i)
                    p.background[i] =
                        jp["background"][static_cast<size_t>(i)]
                            .get<double>();
            p.reference_height = jp.value("reference_height", 0.0);
            p.unit = jp.value("unit", "m");
            if (!p.name.empty()) st.profiles.push_back(p);
        }
    st.license = j.value("license", "");
    st.license_holder = j.value("license_holder", "");
    if (j.contains("attributions") && j["attributions"].is_array())
        for (const auto& ja : j["attributions"])
            if (ja.is_object())
                st.attributions.push_back(
                    {ja.value("holder", ""), ja.value("work", ""),
                     ja.value("license", "")});
    if (j.contains("alt_text") && j["alt_text"].is_object())
        for (auto it = j["alt_text"].begin(); it != j["alt_text"].end();
             ++it)
            if (it.value().is_string())
                st.alt_text[it.key()] = it.value().get<std::string>();
    if (j.contains("alt_source") && j["alt_source"].is_object())
        for (auto it = j["alt_source"].begin();
             it != j["alt_source"].end(); ++it)
            if (it.value().is_string())
                st.alt_source[it.key()] = it.value().get<std::string>();
    if (j.contains("pins") && j["pins"].is_array())
        for (const auto& jp : j["pins"])
            if (jp.is_object())
                st.pins.push_back({jp.value("name", ""),
                                   jp.value("checksum", ""),
                                   jp.value("triangles", 0.0),
                                   jp.value("total_bytes", 0.0),
                                   jp.value("tick", 0L)});
    st.tick = j.value("tick", 0L);
}

// ---- read-only ops ----

DeliveryResult delivery_profile_list_op(Scene& s, const json&) {
    json a = json::array();
    for (const auto& p : s.delivery.profiles) a.push_back(profile_json(p));
    json plats = json::array();
    for (const auto& kv : presets()) plats.push_back(kv.first);
    return ok({{"profiles", a},
               {"count", static_cast<double>(s.delivery.profiles.size())},
               {"platforms", plats}});
}
DeliveryResult delivery_profile_inspect_op(Scene& s, const json& op) {
    std::string err;
    DeliveryProfile p = resolve_profile(s, op, err);
    if (!err.empty()) return fail(err);
    return ok({{"profile", profile_json(p)}});
}
DeliveryResult delivery_size_report_op(Scene& s, const json&) {
    return ok(measure_json(measure(s)));
}
DeliveryResult delivery_budget_report_op(Scene& s, const json& op) {
    std::string err;
    DeliveryProfile p = resolve_profile(s, op, err);
    if (!err.empty()) return fail(err);
    auto lines = budget_lines(measure(s), p);
    int over = 0;
    for (const auto& l : lines) if (l.over) over++;
    return ok({{"profile", p.name}, {"platform", p.platform},
               {"lines", budget_json(lines)},
               {"over_count", over}, {"within_budget", over == 0}});
}
DeliveryResult delivery_platform_fit_report_op(Scene& s, const json&) {
    Measure m = measure(s);
    json a = json::array();
    std::string tightest;
    double best_headroom = 1e30;
    for (const auto& kv : presets()) {
        DeliveryProfile p;
        p.platform = kv.first;
        p.max_triangles = kv.second.tris;
        p.max_texture_bytes = kv.second.tex;
        p.max_total_bytes = kv.second.total;
        p.max_materials = kv.second.mats;
        auto lines = budget_lines(m, p);
        int over = 0;
        double min_head = 1e30;
        for (const auto& l : lines) {
            if (l.over) over++;
            if (l.limit > 0)
                min_head = std::min(min_head, 1.0 - l.value / l.limit);
        }
        a.push_back({{"platform", kv.first}, {"fits", over == 0},
                     {"over_count", over},
                     {"min_headroom_frac", min_head}});
        if (over == 0 && min_head < best_headroom) {
            best_headroom = min_head;
            tightest = kv.first;
        }
    }
    return ok({{"platforms", a}, {"tightest_fitting", tightest},
               {"triangles", m.triangles},
               {"total_bytes", m.total_bytes}});
}
DeliveryResult delivery_manifest_report_op(Scene& s, const json& op) {
    Measure m = measure(s);
    std::string sum = checksum_of(s, m);
    json pins = json::array();
    bool any_match = false;
    for (const auto& p : s.delivery.pins) {
        bool match = p.checksum == sum;
        any_match = any_match || match;
        pins.push_back({{"name", p.name}, {"checksum", p.checksum},
                        {"matches_current", match},
                        {"triangles_at_pin", p.triangles},
                        {"total_bytes_at_pin", p.total_bytes}});
    }
    (void)op;
    return ok({{"checksum", sum}, {"pins", pins},
               {"pin_count", static_cast<double>(s.delivery.pins.size())},
               {"manifest_current", any_match},
               {"measure", measure_json(m)}});
}
DeliveryResult delivery_dependency_report_op(Scene& s, const json&) {
    Measure m = measure(s);
    std::vector<std::string> unmat;
    for (const auto& n : s.nodes)
        if (n.type == NodeType::Mesh &&
            (n.material < 0 ||
             n.material >= static_cast<int>(s.materials.size())))
            unmat.push_back(n.name);
    bool closed = m.orphan_meshes == 0 && m.unmaterialed == 0 &&
                  m.broken_tex_refs == 0;
    return ok({{"dependency_closed", closed},
               {"orphan_meshes", m.orphan_meshes},
               {"unmaterialed_nodes", str_array(unmat)},
               {"broken_texture_refs", m.broken_tex_refs},
               {"meshes", m.meshes}, {"materials", m.materials},
               {"textures", m.textures}});
}
DeliveryResult delivery_license_report_op(Scene& s, const json&) {
    json known = json::array();
    for (const auto& kv : licenses()) known.push_back(kv.first);
    bool declared = !s.delivery.license.empty();
    bool needs_attr = declared && licenses().count(s.delivery.license) &&
                      licenses().at(s.delivery.license);
    bool satisfied = declared &&
        (!needs_attr || !s.delivery.attributions.empty() ||
         !s.delivery.license_holder.empty());
    return ok({{"license", s.delivery.license},
               {"holder", s.delivery.license_holder},
               {"declared", declared},
               {"attribution_required", needs_attr},
               {"attribution_satisfied", satisfied},
               {"known_licenses", known}});
}
DeliveryResult delivery_attribution_report_op(Scene& s, const json&) {
    json a = json::array();
    for (const auto& at : s.delivery.attributions)
        a.push_back({{"holder", at.holder}, {"work", at.work},
                     {"license", at.license}});
    return ok({{"attributions", a},
               {"count", static_cast<double>(
                             s.delivery.attributions.size())},
               {"license", s.delivery.license}});
}
DeliveryResult delivery_checksum_report_op(Scene& s, const json&) {
    Measure m = measure(s);
    return ok({{"checksum", checksum_of(s, m)},
               {"algorithm", "fnv1a over node names, material "
                             "names+colours, measured counts"},
               {"triangles", m.triangles},
               {"total_bytes", m.total_bytes}});
}
DeliveryResult delivery_readiness_report_op(Scene& s, const json& op) {
    std::string err;
    DeliveryProfile p = resolve_profile(s, op, err);
    if (!err.empty()) return fail(err);
    auto issues = audit_issues(s, p);
    return ok({{"profile", p.name}, {"ready", issues.empty()},
               {"blockers", str_array(issues)},
               {"blocker_count", static_cast<double>(issues.size())}});
}
DeliveryResult delivery_audit_op(Scene& s, const json& op) {
    std::string err;
    DeliveryProfile p = resolve_profile(s, op, err);
    if (!err.empty()) return fail(err);
    auto issues = audit_issues(s, p);
    Measure m = measure(s);
    return ok({{"profile", p.name}, {"issues", str_array(issues)},
               {"issue_count", static_cast<double>(issues.size())},
               {"measure", measure_json(m)},
               {"checksum", checksum_of(s, m)}});
}
DeliveryResult delivery_gate_op(Scene& s, const json& op) {
    std::string err;
    DeliveryProfile p = resolve_profile(s, op, err);
    if (!err.empty()) return fail(err);
    auto issues = audit_issues(s, p);
    double score = issues.empty() ? 1.0 : 0.0;
    return ok({{"profile", p.name}, {"gate", score},
               {"pass", issues.empty()},
               {"issues", str_array(issues)}});
}
DeliveryResult accessibility_report_op(Scene& s, const json& op) {
    std::string err;
    DeliveryProfile p = resolve_profile(s, op, err);
    if (!err.empty()) return fail(err);
    auto miss = missing_alt(s);
    auto conf = confusable_pairs(s, 0.15);
    auto motion = motion_issues(s, 3.0);
    double total = static_cast<double>(mesh_node_names(s).size());
    double coverage = total > 0
        ? 1.0 - static_cast<double>(miss.size()) / total : 1.0;
    return ok({{"alt_coverage", coverage},
               {"missing_alt", str_array(miss)},
               {"confusable_pairs",
                static_cast<double>(conf.size())},
               {"motion_issues", static_cast<double>(motion.size())},
               {"background", {p.background[0], p.background[1],
                               p.background[2]}}});
}
DeliveryResult alt_text_coverage_report_op(Scene& s, const json&) {
    auto miss = missing_alt(s);
    double total = static_cast<double>(mesh_node_names(s).size());
    double covered = total - static_cast<double>(miss.size());
    return ok({{"mesh_nodes", total}, {"covered", covered},
               {"coverage", total > 0 ? covered / total : 1.0},
               {"missing", str_array(miss)}});
}
DeliveryResult alt_text_inspect_op(Scene& s, const json& op) {
    std::string node = str(op, "node", str(op, "target",
                                           str(op, "name")));
    if (!find_node(s, node)) return fail("unknown node: " + node);
    auto it = s.delivery.alt_text.find(node);
    auto src = s.delivery.alt_source.find(node);
    return ok({{"node", node},
               {"alt_text", it == s.delivery.alt_text.end()
                                ? "" : it->second},
               {"source", src == s.delivery.alt_source.end()
                              ? "" : src->second},
               {"present", it != s.delivery.alt_text.end() &&
                               !it->second.empty()}});
}
DeliveryResult color_vision_report_op(Scene& s, const json& op) {
    double threshold = num(op, "threshold", 0.15);
    auto conf = confusable_pairs(s, threshold);
    json a = json::array();
    for (const auto& c : conf)
        a.push_back({{"a", c.a}, {"b", c.b}, {"distance", c.dist},
                     {"simulated_distance", c.sim_dist}});
    return ok({{"simulation", "deuteranopia matrix (stated)"},
               {"threshold", threshold},
               {"confusable_pairs", a},
               {"confusable_count", static_cast<double>(conf.size())},
               {"materials", static_cast<double>(s.materials.size())}});
}
DeliveryResult material_contrast_report_op(Scene& s, const json& op) {
    std::string err;
    DeliveryProfile p = resolve_profile(s, op, err);
    if (!err.empty()) return fail(err);
    double min_ratio = num(op, "min_ratio", 3.0);
    json a = json::array();
    std::vector<std::string> low;
    double worst = 1e30;
    for (const auto& mat : s.materials) {
        double c[3] = {mat.albedo.x, mat.albedo.y, mat.albedo.z};
        double ratio = contrast_ratio(c, p.background);
        worst = std::min(worst, ratio);
        bool okc = ratio >= min_ratio;
        if (!okc) low.push_back(mat.name);
        a.push_back({{"material", mat.name}, {"ratio", ratio},
                     {"passes", okc}});
    }
    return ok({{"background", {p.background[0], p.background[1],
                               p.background[2]}},
               {"min_ratio", min_ratio}, {"materials", a},
               {"low_contrast", str_array(low)},
               {"worst_ratio", s.materials.empty() ? 0.0 : worst}});
}
DeliveryResult motion_safety_report_op(Scene& s, const json& op) {
    double limit = num(op, "max_reversals_per_sec", 3.0);
    auto issues = motion_issues(s, limit);
    json a = json::array();
    double worst = 0;
    for (const auto& i : issues) {
        worst = std::max(worst, i.reversals_per_sec);
        a.push_back({{"clip", i.clip}, {"node", i.node},
                     {"reversals_per_sec", i.reversals_per_sec}});
    }
    return ok({{"limit_reversals_per_sec", limit},
               {"issues", a},
               {"issue_count", static_cast<double>(issues.size())},
               {"worst_reversals_per_sec", worst},
               {"proxy", "direction reversals/sec in clip tracks; "
                         "not a photosensitivity certification"}});
}
DeliveryResult naming_convention_report_op(Scene& s, const json&) {
    std::map<std::string, int> counts;
    for (const auto& n : s.nodes) counts[n.name]++;
    std::vector<std::string> dups, spaces;
    for (const auto& kv : counts)
        if (kv.second > 1) dups.push_back(kv.first);
    for (const auto& n : s.nodes)
        if (n.name.find(' ') != std::string::npos)
            spaces.push_back(n.name);
    return ok({{"nodes", static_cast<double>(s.nodes.size())},
               {"duplicate_names", str_array(dups)},
               {"names_with_spaces", str_array(spaces)},
               {"unsafe_names", str_array(bad_names(s))}});
}
DeliveryResult name_charset_report_op(Scene& s, const json&) {
    auto bad = bad_names(s);
    return ok({{"charset", "A-Za-z0-9_.-"},
               {"unsafe_names", str_array(bad)},
               {"unsafe_count", static_cast<double>(bad.size())},
               {"nodes", static_cast<double>(s.nodes.size())}});
}
DeliveryResult scale_plausibility_report_op(Scene& s, const json& op) {
    std::string err;
    DeliveryProfile p = resolve_profile(s, op, err);
    if (!err.empty()) return fail(err);
    Measure m = measure(s);
    double ref = num(op, "reference_height", p.reference_height);
    if (ref <= 0)
        return fail("no reference_height declared on profile " +
                    p.name);
    double unit_m = unit_metres().count(p.unit)
                        ? unit_metres().at(p.unit) : 1.0;
    double height_m = m.height * unit_m;
    double ratio = ref > 0 ? height_m / ref : 0;
    double log_dev = ratio > 0 ? std::fabs(std::log10(ratio)) : 0;
    return ok({{"height_units", m.height}, {"unit", p.unit},
               {"height_metres", height_m},
               {"reference_height_metres", ref},
               {"ratio", ratio}, {"log10_deviation", log_dev},
               {"plausible", log_dev <= 0.5}});
}
DeliveryResult unit_consistency_report_op(Scene& s, const json&) {
    json a = json::array();
    std::set<std::string> units;
    for (const auto& p : s.delivery.profiles) {
        units.insert(p.unit);
        a.push_back({{"profile", p.name}, {"unit", p.unit},
                     {"known_unit", unit_metres().count(p.unit) > 0}});
    }
    return ok({{"profiles", a},
               {"distinct_units", static_cast<double>(units.size())},
               {"consistent", units.size() <= 1}});
}
DeliveryResult accessibility_gate_op(Scene& s, const json& op) {
    std::string err;
    DeliveryProfile p = resolve_profile(s, op, err);
    if (!err.empty()) return fail(err);
    std::vector<std::string> issues;
    if (!missing_alt(s).empty()) issues.push_back("alt_text_missing");
    if (!confusable_pairs(s, 0.15).empty())
        issues.push_back("color_vision_confusable");
    if (!motion_issues(s, 3.0).empty())
        issues.push_back("motion_flash_risk");
    double min_ratio = num(op, "min_ratio", 3.0);
    for (const auto& mat : s.materials) {
        double c[3] = {mat.albedo.x, mat.albedo.y, mat.albedo.z};
        if (contrast_ratio(c, p.background) < min_ratio) {
            issues.push_back("low_contrast:" + mat.name);
        }
    }
    return ok({{"gate", issues.empty() ? 1.0 : 0.0},
               {"pass", issues.empty()},
               {"issues", str_array(issues)}});
}

// ---- mutating ops ----

DeliveryResult delivery_profile_declare_op(Scene& s, const json& op) {
    std::string name = str(op, "name", str(op, "profile"));
    if (name.empty()) return fail("delivery profile needs a name");
    if (find_profile(s, name))
        return fail("delivery profile already exists: " + name);
    std::string platform = str(op, "platform", "web");
    if (!presets().count(platform))
        return fail("unknown platform: " + platform);
    std::string unit = str(op, "unit", "m");
    if (!unit_metres().count(unit)) return fail("unknown unit: " + unit);
    DeliveryProfile p;
    p.name = name;
    p.platform = platform;
    const Preset& pr = presets().at(platform);
    p.max_triangles = num(op, "max_triangles", pr.tris);
    p.max_texture_bytes = num(op, "max_texture_bytes", pr.tex);
    p.max_total_bytes = num(op, "max_total_bytes", pr.total);
    p.max_materials = num(op, "max_materials", pr.mats);
    p.reference_height = num(op, "reference_height", 0);
    p.unit = unit;
    if (op.contains("background") && op["background"].is_array() &&
        op["background"].size() == 3)
        for (int i = 0; i < 3; ++i)
            p.background[i] = clampd(
                op["background"][static_cast<size_t>(i)].get<double>(),
                0, 1);
    s.delivery.profiles.push_back(p);
    s.delivery.tick++;
    return ok({{"profile", profile_json(p)}});
}
DeliveryResult delivery_profile_remove_op(Scene& s, const json& op) {
    std::string name = str(op, "name", str(op, "profile"));
    auto& v = s.delivery.profiles;
    for (size_t i = 0; i < v.size(); ++i)
        if (v[i].name == name) {
            v.erase(v.begin() + static_cast<long>(i));
            s.delivery.tick++;
            return ok({{"removed", name}});
        }
    return fail("unknown delivery profile: " + name);
}
DeliveryResult delivery_profile_copy_op(Scene& s, const json& op) {
    std::string from = str(op, "profile", str(op, "name"));
    std::string to = str(op, "to");
    const DeliveryProfile* src = find_profile_c(s, from);
    if (!src) return fail("unknown delivery profile: " + from);
    if (to.empty()) return fail("copy needs a target name (to)");
    if (find_profile(s, to))
        return fail("delivery profile already exists: " + to);
    DeliveryProfile p = *src;
    p.name = to;
    s.delivery.profiles.push_back(p);
    s.delivery.tick++;
    return ok({{"profile", profile_json(p)}});
}
DeliveryResult delivery_budget_set_op(Scene& s, const json& op) {
    std::string name = str(op, "profile", str(op, "name"));
    DeliveryProfile* p = find_profile(s, name);
    if (!p) return fail("unknown delivery profile: " + name);
    std::string metric = str(op, "metric");
    double value = num(op, "value", -1);
    if (value < 0) return fail("budget value must be >= 0");
    if (metric == "triangles") p->max_triangles = value;
    else if (metric == "texture_bytes") p->max_texture_bytes = value;
    else if (metric == "total_bytes") p->max_total_bytes = value;
    else if (metric == "materials") p->max_materials = value;
    else return fail("unknown budget metric: " + metric);
    s.delivery.tick++;
    return ok({{"profile", profile_json(*p)}, {"metric", metric},
               {"value", value}});
}
DeliveryResult delivery_platform_set_op(Scene& s, const json& op) {
    std::string name = str(op, "profile", str(op, "name"));
    DeliveryProfile* p = find_profile(s, name);
    if (!p) return fail("unknown delivery profile: " + name);
    std::string platform = str(op, "platform", str(op, "to"));
    if (!presets().count(platform))
        return fail("unknown platform: " + platform);
    const Preset& pr = presets().at(platform);
    p->platform = platform;
    p->max_triangles = pr.tris;
    p->max_texture_bytes = pr.tex;
    p->max_total_bytes = pr.total;
    p->max_materials = pr.mats;
    s.delivery.tick++;
    return ok({{"profile", profile_json(*p)}});
}
DeliveryResult license_declare_op(Scene& s, const json& op) {
    std::string lic = str(op, "license", str(op, "name"));
    if (!licenses().count(lic)) return fail("unknown license: " + lic);
    s.delivery.license = lic;
    s.delivery.license_holder = str(op, "holder",
                                    s.delivery.license_holder);
    s.delivery.tick++;
    return ok({{"license", lic},
               {"holder", s.delivery.license_holder},
               {"attribution_required", licenses().at(lic)}});
}
DeliveryResult attribution_add_op(Scene& s, const json& op) {
    std::string holder = str(op, "holder", str(op, "name"));
    if (holder.empty()) return fail("attribution needs a holder");
    std::string lic = str(op, "license", s.delivery.license);
    if (!lic.empty() && !licenses().count(lic))
        return fail("unknown license: " + lic);
    s.delivery.attributions.push_back(
        {holder, str(op, "work"), lic});
    s.delivery.tick++;
    return ok({{"attributions", static_cast<double>(
                                    s.delivery.attributions.size())},
               {"holder", holder}});
}
DeliveryResult attribution_remove_op(Scene& s, const json& op) {
    std::string holder = str(op, "holder", str(op, "name"));
    auto& v = s.delivery.attributions;
    for (size_t i = 0; i < v.size(); ++i)
        if (v[i].holder == holder) {
            v.erase(v.begin() + static_cast<long>(i));
            s.delivery.tick++;
            return ok({{"removed", holder},
                       {"attributions",
                        static_cast<double>(v.size())}});
        }
    return fail("unknown attribution holder: " + holder);
}
DeliveryResult alt_text_set_op(Scene& s, const json& op) {
    std::string node = str(op, "node", str(op, "target",
                                           str(op, "name")));
    if (!find_node(s, node)) return fail("unknown node: " + node);
    std::string text = str(op, "text");
    if (text.empty()) return fail("alt text must not be empty");
    s.delivery.alt_text[node] = text;
    s.delivery.alt_source[node] = "declared";
    s.delivery.tick++;
    return ok({{"node", node}, {"alt_text", text},
               {"source", "declared"}});
}
DeliveryResult alt_text_clear_op(Scene& s, const json& op) {
    std::string node = str(op, "node", str(op, "target",
                                           str(op, "name")));
    if (!find_node(s, node)) return fail("unknown node: " + node);
    s.delivery.alt_text.erase(node);
    s.delivery.alt_source.erase(node);
    s.delivery.tick++;
    return ok({{"node", node}, {"cleared", true}});
}
DeliveryResult alt_text_generate_op(Scene& s, const json& op) {
    std::string node = str(op, "node", str(op, "target",
                                           str(op, "name")));
    const Node* n = find_node(s, node);
    if (!n) return fail("unknown node: " + node);
    std::string text = generated_alt(s, *n);
    s.delivery.alt_text[node] = text;
    s.delivery.alt_source[node] = "generated";
    s.delivery.tick++;
    return ok({{"node", node}, {"alt_text", text},
               {"source", "generated"}});
}
DeliveryResult alt_text_generate_all_op(Scene& s, const json& op) {
    bool overwrite = op.contains("overwrite") &&
                     op["overwrite"].is_boolean() &&
                     op["overwrite"].get<bool>();
    int generated = 0;
    for (const auto& n : s.nodes) {
        if (n.type != NodeType::Mesh) continue;
        auto it = s.delivery.alt_text.find(n.name);
        if (!overwrite && it != s.delivery.alt_text.end() &&
            !it->second.empty())
            continue;
        s.delivery.alt_text[n.name] = generated_alt(s, n);
        s.delivery.alt_source[n.name] = "generated";
        generated++;
    }
    s.delivery.tick++;
    auto miss = missing_alt(s);
    double total = static_cast<double>(mesh_node_names(s).size());
    return ok({{"generated", generated},
               {"coverage", total > 0
                    ? 1.0 - static_cast<double>(miss.size()) / total
                    : 1.0}});
}
DeliveryResult naming_repair_op(Scene& s, const json&) {
    auto before = bad_names(s);
    std::map<std::string, std::string> renamed;
    std::set<std::string> taken;
    for (const auto& n : s.nodes) taken.insert(n.name);
    for (auto& n : s.nodes) {
        std::string clean = sanitize_name(n.name);
        if (clean == n.name) continue;
        std::string base = clean;
        int suffix = 2;
        while (taken.count(clean))
            clean = base + "_" + std::to_string(suffix++);
        taken.erase(n.name);
        taken.insert(clean);
        // Keep alt text attached to the renamed node.
        auto it = s.delivery.alt_text.find(n.name);
        if (it != s.delivery.alt_text.end()) {
            s.delivery.alt_text[clean] = it->second;
            s.delivery.alt_text.erase(it);
        }
        auto src = s.delivery.alt_source.find(n.name);
        if (src != s.delivery.alt_source.end()) {
            s.delivery.alt_source[clean] = src->second;
            s.delivery.alt_source.erase(src);
        }
        renamed[n.name] = clean;
        n.name = clean;
    }
    s.delivery.tick++;
    json map = json::object();
    for (const auto& kv : renamed) map[kv.first] = kv.second;
    return ok({{"renamed", map},
               {"renamed_count", static_cast<double>(renamed.size())},
               {"unsafe_before", static_cast<double>(before.size())},
               {"unsafe_after",
                static_cast<double>(bad_names(s).size())}});
}
DeliveryResult scale_normalize_op(Scene& s, const json& op) {
    std::string err;
    DeliveryProfile p = resolve_profile(s, op, err);
    if (!err.empty()) return fail(err);
    double ref = num(op, "reference_height", p.reference_height);
    if (ref <= 0)
        return fail("no reference_height declared on profile " +
                    p.name);
    Measure m = measure(s);
    if (m.height <= 0) return fail("scene has no measurable height");
    double unit_m = unit_metres().count(p.unit)
                        ? unit_metres().at(p.unit) : 1.0;
    double factor = ref / (m.height * unit_m);
    for (auto& n : s.nodes) {
        if (n.parent >= 0) continue;
        n.translation.x = static_cast<float>(n.translation.x * factor);
        n.translation.y = static_cast<float>(n.translation.y * factor);
        n.translation.z = static_cast<float>(n.translation.z * factor);
        n.scale.x = static_cast<float>(n.scale.x * factor);
        n.scale.y = static_cast<float>(n.scale.y * factor);
        n.scale.z = static_cast<float>(n.scale.z * factor);
    }
    s.delivery.tick++;
    Measure after = measure(s);
    return ok({{"factor", factor},
               {"height_before_metres", m.height * unit_m},
               {"height_after_metres", after.height * unit_m},
               {"reference_height_metres", ref}});
}
DeliveryResult color_vision_repair_op(Scene& s, const json& op) {
    double threshold = num(op, "threshold", 0.15);
    auto before = confusable_pairs(s, threshold);
    int adjusted = 0;
    // Shift the second material's blue channel (the axis
    // deuteranopia preserves best) until the pair separates
    // under simulation or the channel saturates.
    for (int pass = 0; pass < 40; ++pass) {
        auto conf = confusable_pairs(s, threshold);
        if (conf.empty()) break;
        bool moved = false;
        for (const auto& c : conf) {
            {
                auto& mat = s.materials[c.bi];
                float nb = mat.albedo.z > 0.5f
                               ? mat.albedo.z - 0.05f
                               : mat.albedo.z + 0.05f;
                nb = static_cast<float>(clampd(nb, 0, 1));
                if (nb != mat.albedo.z) {
                    mat.albedo.z = nb;
                    adjusted++;
                    moved = true;
                }
            }
        }
        if (!moved) break;
    }
    s.delivery.tick++;
    auto after = confusable_pairs(s, threshold);
    return ok({{"confusable_before",
                static_cast<double>(before.size())},
               {"confusable_after",
                static_cast<double>(after.size())},
               {"adjustments", adjusted}});
}
DeliveryResult material_contrast_repair_op(Scene& s, const json& op) {
    std::string err;
    DeliveryProfile p = resolve_profile(s, op, err);
    if (!err.empty()) return fail(err);
    double min_ratio = num(op, "min_ratio", 3.0);
    double bg_lum = luminance(p.background);
    int adjusted = 0;
    std::vector<std::string> still_low;
    for (auto& mat : s.materials) {
        double c[3] = {mat.albedo.x, mat.albedo.y, mat.albedo.z};
        if (contrast_ratio(c, p.background) >= min_ratio) continue;
        // Move albedo away from the background luminance.
        double dir = bg_lum > 0.5 ? -0.05 : 0.05;
        for (int step = 0; step < 20; ++step) {
            mat.albedo.x = static_cast<float>(
                clampd(mat.albedo.x + dir, 0, 1));
            mat.albedo.y = static_cast<float>(
                clampd(mat.albedo.y + dir, 0, 1));
            mat.albedo.z = static_cast<float>(
                clampd(mat.albedo.z + dir, 0, 1));
            double nc[3] = {mat.albedo.x, mat.albedo.y, mat.albedo.z};
            if (contrast_ratio(nc, p.background) >= min_ratio) break;
        }
        adjusted++;
        double nc[3] = {mat.albedo.x, mat.albedo.y, mat.albedo.z};
        if (contrast_ratio(nc, p.background) < min_ratio)
            still_low.push_back(mat.name);
    }
    s.delivery.tick++;
    return ok({{"adjusted", adjusted},
               {"still_low_contrast", str_array(still_low)},
               {"min_ratio", min_ratio}});
}
DeliveryResult motion_safety_repair_op(Scene& s, const json& op) {
    double limit = num(op, "max_reversals_per_sec", 3.0);
    auto before = motion_issues(s, limit);
    int removed = 0;
    // Remove interior keys at direction reversals in offending
    // tracks until the reversal rate is within the limit.
    for (int pass = 0; pass < 200; ++pass) {
        if (motion_issues(s, limit).empty()) break;
        bool changed = false;
        for (auto& clip : s.clips) {
            double fps = clip.fps > 0 ? clip.fps : 24.0;
            for (auto& tr : clip.tracks) {
                if (tr.keys.size() < 3) continue;
                double span = std::max(1.0, static_cast<double>(
                    tr.keys.back().frame - tr.keys.front().frame)) /
                    fps;
                for (int comp = 0; comp < 3 && !changed; ++comp) {
                    int reversals = 0, prev_sign = 0;
                    size_t first_rev = 0;
                    for (size_t k = 1; k < tr.keys.size(); ++k) {
                        double a = comp == 0 ? tr.keys[k - 1].value.x
                                 : comp == 1 ? tr.keys[k - 1].value.y
                                             : tr.keys[k - 1].value.z;
                        double b = comp == 0 ? tr.keys[k].value.x
                                 : comp == 1 ? tr.keys[k].value.y
                                             : tr.keys[k].value.z;
                        int sign = (b > a) - (b < a);
                        if (sign != 0 && prev_sign != 0 &&
                            sign != prev_sign) {
                            reversals++;
                            if (first_rev == 0) first_rev = k - 1;
                        }
                        if (sign != 0) prev_sign = sign;
                    }
                    if (reversals / span > limit && first_rev > 0 &&
                        first_rev + 1 < tr.keys.size()) {
                        tr.keys.erase(tr.keys.begin() +
                                      static_cast<long>(first_rev));
                        removed++;
                        changed = true;
                    }
                }
                if (changed) break;
            }
            if (changed) break;
        }
        if (!changed) break;
    }
    s.delivery.tick++;
    auto after = motion_issues(s, limit);
    return ok({{"issues_before", static_cast<double>(before.size())},
               {"issues_after", static_cast<double>(after.size())},
               {"keys_removed", removed}});
}
DeliveryResult delivery_manifest_pin_op(Scene& s, const json& op) {
    std::string name = str(op, "name", "manifest");
    Measure m = measure(s);
    ManifestPin pin;
    pin.name = name;
    pin.checksum = checksum_of(s, m);
    pin.triangles = m.triangles;
    pin.total_bytes = m.total_bytes;
    pin.tick = ++s.delivery.tick;
    for (auto& p : s.delivery.pins)
        if (p.name == name) {
            p = pin;
            return ok({{"pin", name}, {"checksum", pin.checksum},
                       {"triangles", pin.triangles},
                       {"total_bytes", pin.total_bytes}});
        }
    s.delivery.pins.push_back(pin);
    return ok({{"pin", name}, {"checksum", pin.checksum},
               {"triangles", pin.triangles},
               {"total_bytes", pin.total_bytes}});
}
DeliveryResult accessibility_repair_pass_op(Scene& s, const json& op) {
    json gen = alt_text_generate_all_op(s, op).data;
    json cv = color_vision_repair_op(s, op).data;
    json mc = material_contrast_repair_op(s, op).data;
    json ms = motion_safety_repair_op(s, op).data;
    json gate = accessibility_gate_op(s, op).data;
    return ok({{"alt_text", gen}, {"color_vision", cv},
               {"contrast", mc}, {"motion", ms}, {"gate", gate}});
}
DeliveryResult delivery_repair_pass_op(Scene& s, const json& op) {
    std::string err;
    DeliveryProfile p = resolve_profile(s, op, err);
    if (!err.empty()) return fail(err);
    auto before = audit_issues(s, p);
    json naming = naming_repair_op(s, op).data;
    json access = accessibility_repair_pass_op(s, op).data;
    auto after = audit_issues(s, p);
    return ok({{"issues_before", str_array(before)},
               {"issues_after", str_array(after)},
               {"naming", naming}, {"accessibility", access},
               {"note", "budget, license and dependency issues are "
                        "reported, never silently repaired"}});
}

}  // namespace kiln
