#include "finaldomain.hpp"

#include "../core/rpc.hpp"
#include "scene.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <map>
#include <set>
#include <utility>

namespace kiln {
namespace {

using nlohmann::json;

FinalDomainResult fail(const std::string& m) {
    FinalDomainResult r;
    r.ok = false;
    r.message = m;
    return r;
}
FinalDomainResult ok(json data, const std::string& m = "") {
    FinalDomainResult r;
    r.ok = true;
    r.message = m;
    r.data = std::move(data);
    return r;
}
double num(const json& op, const char* k, double d) {
    return op.contains(k) && op[k].is_number() ? op[k].get<double>() : d;
}
std::string str(const json& op, const char* k, const std::string& d = "") {
    return op.contains(k) && op[k].is_string() ? op[k].get<std::string>() : d;
}

struct D3 {
    double x = 0, y = 0, z = 0;
    D3() = default;
    D3(Vec3 v) : x(v.x), y(v.y), z(v.z) {}
    D3(double a, double b, double c) : x(a), y(b), z(c) {}
    D3 operator+(D3 o) const { return {x + o.x, y + o.y, z + o.z}; }
    D3 operator-(D3 o) const { return {x - o.x, y - o.y, z - o.z}; }
    D3 operator*(double s) const { return {x * s, y * s, z * s}; }
};
double dot(D3 a, D3 b) { return a.x * b.x + a.y * b.y + a.z * b.z; }
D3 cross(D3 a, D3 b) {
    return {a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z,
            a.x * b.y - a.y * b.x};
}
double len(D3 a) { return std::sqrt(dot(a, a)); }
D3 unit(D3 a) {
    double l = len(a);
    return l > 0 ? a * (1.0 / l) : D3{};
}
json j3(D3 v) { return json::array({v.x, v.y, v.z}); }
bool vec3_param(const json& op, const char* k, D3& out) {
    if (!op.contains(k) || !op[k].is_array() || op[k].size() != 3)
        return false;
    for (int i = 0; i < 3; ++i)
        if (!op[k][i].is_number()) return false;
    out = {op[k][0].get<double>(), op[k][1].get<double>(),
           op[k][2].get<double>()};
    return std::isfinite(out.x) && std::isfinite(out.y) &&
           std::isfinite(out.z);
}

int resolve_mesh(const Scene& s, const json& op, std::string& err) {
    std::string target = str(op, "target");
    if (target.empty()) target = str(op, "name");
    if (!target.empty()) {
        int idx = s.find_node(target);
        if (idx < 0) {
            err = "unknown node '" + target + "'";
            return -1;
        }
        if (s.nodes[idx].mesh < 0 ||
            s.nodes[idx].mesh >= static_cast<int>(s.meshes.size())) {
            err = "node '" + target + "' has no mesh";
            return -1;
        }
        return idx;
    }
    for (size_t i = 0; i < s.nodes.size(); ++i)
        if (s.nodes[i].mesh >= 0 &&
            s.nodes[i].mesh < static_cast<int>(s.meshes.size()))
            return static_cast<int>(i);
    err = "scene has no mesh node";
    return -1;
}
const Mesh& mesh_of(const Scene& s, int node) {
    return s.meshes[static_cast<size_t>(s.nodes[node].mesh)];
}
Mesh& mesh_of(Scene& s, int node) {
    return s.meshes[static_cast<size_t>(s.nodes[node].mesh)];
}
bool valid_face(const Mesh& m, const Face& f) {
    if (f.v.size() < 3) return false;
    for (uint32_t v : f.v)
        if (v >= m.positions.size()) return false;
    return true;
}
std::vector<std::array<uint32_t, 3>> tris_of(const Mesh& m) {
    std::vector<std::array<uint32_t, 3>> out;
    for (const auto& f : m.faces) {
        if (!valid_face(m, f)) continue;
        for (size_t i = 1; i + 1 < f.v.size(); ++i)
            out.push_back({f.v[0], f.v[i], f.v[i + 1]});
    }
    return out;
}
double mesh_area(const Mesh& m) {
    double a = 0;
    for (auto t : tris_of(m)) {
        D3 u = D3(m.positions[t[1]]) - D3(m.positions[t[0]]);
        D3 v = D3(m.positions[t[2]]) - D3(m.positions[t[0]]);
        a += 0.5 * len(cross(u, v));
    }
    return a;
}
double mesh_signed_volume(const Mesh& m) {
    double vol = 0;
    for (auto t : tris_of(m)) {
        D3 a(m.positions[t[0]]), b(m.positions[t[1]]), c(m.positions[t[2]]);
        vol += dot(a, cross(b, c)) / 6.0;
    }
    return vol;
}
std::vector<std::set<uint32_t>> adjacency(const Mesh& m) {
    std::vector<std::set<uint32_t>> adj(m.positions.size());
    for (const auto& f : m.faces) {
        if (!valid_face(m, f)) continue;
        for (size_t i = 0; i < f.v.size(); ++i) {
            uint32_t a = f.v[i], b = f.v[(i + 1) % f.v.size()];
            if (a != b) {
                adj[a].insert(b);
                adj[b].insert(a);
            }
        }
    }
    return adj;
}
std::vector<D3> vertex_normals_d3(const Mesh& m) {
    std::vector<D3> n(m.positions.size());
    for (auto t : tris_of(m)) {
        D3 u = D3(m.positions[t[1]]) - D3(m.positions[t[0]]);
        D3 v = D3(m.positions[t[2]]) - D3(m.positions[t[0]]);
        D3 fn = cross(u, v);
        for (int i = 0; i < 3; ++i) n[t[i]] = n[t[i]] + fn;
    }
    for (auto& v : n) v = unit(v);
    return n;
}
// Signed mean curvature via cotan Laplacian: h = dot(L, n) / (2A),
// L = sum_j (cot a_ij + cot b_ij) (p_j - p_i) / 2, A = mixed area
// (one third of incident triangle area; stated approximation).
// Convex (sphere-like) gives h < 0 with outward normals; concave
// cavity gives h > 0.
std::vector<double> signed_mean_curvature(const Mesh& m, int& boundary) {
    size_t n = m.positions.size();
    std::vector<D3> lap(n);
    std::vector<double> area(n, 0);
    std::map<std::pair<uint32_t, uint32_t>, int> edge_faces;
    for (auto t : tris_of(m)) {
        for (int i = 0; i < 3; ++i) {
            uint32_t a = t[i], b = t[(i + 1) % 3];
            edge_faces[std::minmax(a, b)]++;
        }
        double ta = 0.5 * len(cross(D3(m.positions[t[1]]) - D3(m.positions[t[0]]),
                                    D3(m.positions[t[2]]) - D3(m.positions[t[0]])));
        for (int i = 0; i < 3; ++i) area[t[i]] += ta / 3.0;
        for (int i = 0; i < 3; ++i) {
            uint32_t a = t[i], b = t[(i + 1) % 3], c = t[(i + 2) % 3];
            D3 ca = D3(m.positions[a]) - D3(m.positions[c]);
            D3 cb = D3(m.positions[b]) - D3(m.positions[c]);
            double cr = len(cross(ca, cb));
            if (cr < 1e-14) continue;
            double cot = dot(ca, cb) / cr;
            lap[a] = lap[a] + (D3(m.positions[b]) - D3(m.positions[a])) * (cot * 0.5);
            lap[b] = lap[b] + (D3(m.positions[a]) - D3(m.positions[b])) * (cot * 0.5);
        }
    }
    boundary = 0;
    std::vector<char> is_boundary(n, 0);
    for (auto& kv : edge_faces)
        if (kv.second == 1) {
            is_boundary[kv.first.first] = 1;
            is_boundary[kv.first.second] = 1;
        }
    for (char b : is_boundary) boundary += b;
    auto normals = vertex_normals_d3(m);
    std::vector<double> h(n, 0);
    for (size_t i = 0; i < n; ++i)
        if (area[i] > 1e-14) h[i] = dot(lap[i], normals[i]) / (2.0 * area[i]);
    return h;
}

const MeshAttribute* find_attr(const Mesh& m, const std::string& name) {
    for (const auto& a : m.attributes)
        if (a.name == name) return &a;
    return nullptr;
}
MeshAttribute* find_attr(Mesh& m, const std::string& name) {
    for (auto& a : m.attributes)
        if (a.name == name) return &a;
    return nullptr;
}
// Fetch a fresh vertex-domain layer or name the defect.
const MeshAttribute* vertex_layer(const Mesh& m, const std::string& name,
                                  int components, std::string& err) {
    const MeshAttribute* a = find_attr(m, name);
    if (!a) {
        err = "no attribute layer '" + name + "'";
        return nullptr;
    }
    if (a->domain != "vertex" || a->components != components) {
        err = "layer '" + name + "' is " + a->domain + "/" +
              std::to_string(a->components) + ", need vertex/" +
              std::to_string(components);
        return nullptr;
    }
    if (a->values.size() != m.positions.size() * static_cast<size_t>(components)) {
        err = "layer '" + name + "' is stale (" +
              std::to_string(a->values.size()) + " values for " +
              std::to_string(m.positions.size()) + " vertices)";
        return nullptr;
    }
    return a;
}
void set_layer(Mesh& m, const std::string& name, int components,
               const std::string& source, std::vector<double> values) {
    if (MeshAttribute* a = find_attr(m, name)) {
        a->domain = "vertex";
        a->components = components;
        a->source = source;
        a->values = std::move(values);
        return;
    }
    MeshAttribute a;
    a.name = name;
    a.domain = "vertex";
    a.components = components;
    a.source = source;
    a.values = std::move(values);
    m.attributes.push_back(std::move(a));
}
struct Stats {
    double min = 0, max = 0, mean = 0;
};
Stats stats_of(const std::vector<double>& v) {
    Stats s;
    if (v.empty()) return s;
    s.min = s.max = v[0];
    double sum = 0;
    for (double x : v) {
        s.min = std::min(s.min, x);
        s.max = std::max(s.max, x);
        sum += x;
    }
    s.mean = sum / static_cast<double>(v.size());
    return s;
}
json stats_json(const Stats& s) {
    return {{"min", s.min}, {"max", s.max}, {"mean", s.mean}};
}
double clamp01(double v) { return std::max(0.0, std::min(1.0, v)); }

// ---- Sculpting -----------------------------------------------------

}  // namespace

FinalDomainResult sculpt_mask_cavity_declare_op(Scene& s, const json& op) {
    std::string err;
    int node = resolve_mesh(s, op, err);
    if (node < 0) return fail("sculpt_mask_cavity_declare: " + err);
    Mesh& m = mesh_of(s, node);
    if (m.positions.empty() || m.faces.empty())
        return fail("sculpt_mask_cavity_declare: mesh has no faces");
    std::string layer = str(op, "layer", "sculpt_mask");
    std::string mode = str(op, "mode", "cavity");
    if (mode != "cavity" && mode != "convex" && mode != "both")
        return fail("sculpt_mask_cavity_declare: mode must be cavity|convex|both");
    double scale = num(op, "scale", 0);
    if (scale < 0 || !std::isfinite(scale))
        return fail("sculpt_mask_cavity_declare: scale must be >= 0 (0 = measured max)");
    int boundary = 0;
    auto h = signed_mean_curvature(m, boundary);
    double measured_max = 0;
    for (double v : h) measured_max = std::max(measured_max, std::abs(v));
    double denom = scale > 0 ? scale : measured_max;
    if (denom <= 0)
        return fail("sculpt_mask_cavity_declare: measured curvature is zero everywhere; nothing to mask");
    std::vector<double> mask(h.size());
    size_t covered = 0;
    for (size_t i = 0; i < h.size(); ++i) {
        double v = mode == "cavity" ? h[i] / denom
                   : mode == "convex" ? -h[i] / denom
                                      : std::abs(h[i]) / denom;
        mask[i] = clamp01(v);
        if (mask[i] > 0.5) ++covered;
    }
    Stats st = stats_of(mask);
    set_layer(m, layer, 1, "sculpt_mask_cavity:" + mode, mask);
    return ok({{"layer", layer},
               {"mode", mode},
               {"vertices", m.positions.size()},
               {"boundary_vertices", boundary},
               {"curvature_max_abs", measured_max},
               {"scale_used", denom},
               {"mask", stats_json(st)},
               {"coverage_over_half", h.empty() ? 0.0
                    : static_cast<double>(covered) / h.size()},
               {"model", "cotan-Laplacian signed mean curvature; cavity = concave (h>0)"}},
              "cavity mask declared");
}

FinalDomainResult sculpt_mask_extract_op(Scene& s, const json& op) {
    std::string err;
    int node = resolve_mesh(s, op, err);
    if (node < 0) return fail("sculpt_mask_extract: " + err);
    const Mesh& m = mesh_of(s, node);
    std::string layer = str(op, "layer", "sculpt_mask");
    const MeshAttribute* a = vertex_layer(m, layer, 1, err);
    if (!a) return fail("sculpt_mask_extract: " + err);
    double threshold = num(op, "threshold", 0.5);
    if (threshold < 0 || threshold > 1)
        return fail("sculpt_mask_extract: threshold must be in [0, 1]");
    std::string mode = str(op, "mode", "all");
    if (mode != "all" && mode != "any")
        return fail("sculpt_mask_extract: mode must be all|any");
    std::string name = str(op, "new_name");
    if (name.empty()) name = s.nodes[node].name + "_mask_extract";
    if (s.find_node(name) >= 0)
        return fail("sculpt_mask_extract: node '" + name + "' already exists");
    Mesh out;
    out.name = name;
    out.smooth = m.smooth;
    std::map<uint32_t, uint32_t> remap;
    auto map_vert = [&](uint32_t v) {
        auto it = remap.find(v);
        if (it != remap.end()) return it->second;
        uint32_t idx = static_cast<uint32_t>(out.positions.size());
        remap[v] = idx;
        out.positions.push_back(m.positions[v]);
        return idx;
    };
    size_t kept = 0;
    for (const auto& f : m.faces) {
        if (!valid_face(m, f)) continue;
        bool take = mode == "all";
        for (uint32_t v : f.v) {
            bool in = a->values[v] >= threshold;
            if (mode == "all") take = take && in;
            else take = take || in;
        }
        if (!take) continue;
        Face nf;
        for (uint32_t v : f.v) nf.v.push_back(map_vert(v));
        out.faces.push_back(std::move(nf));
        ++kept;
    }
    if (kept == 0)
        return fail("sculpt_mask_extract: no face passes threshold " +
                    std::to_string(threshold) + " in mode " + mode);
    std::vector<double> sub_mask(out.positions.size());
    for (auto& kv : remap) sub_mask[kv.second] = a->values[kv.first];
    set_layer(out, layer, 1, "sculpt_mask_extract", sub_mask);
    double area = mesh_area(out);
    double vol = mesh_signed_volume(out);
    size_t verts = out.positions.size();
    s.meshes.push_back(std::move(out));
    Node n;
    n.name = name;
    n.type = NodeType::Mesh;
    n.mesh = static_cast<int>(s.meshes.size()) - 1;
    n.translation = s.nodes[node].translation;
    n.rotation_deg = s.nodes[node].rotation_deg;
    n.scale = s.nodes[node].scale;
    s.add_node(n);
    mesh_sync_render(s.meshes.back());
    return ok({{"new_node", name},
               {"faces_kept", kept},
               {"faces_total", m.faces.size()},
               {"vertices_kept", verts},
               {"area", area},
               {"signed_volume", vol},
               {"threshold", threshold},
               {"mode", mode}},
              "mask extracted to new mesh");
}

FinalDomainResult sculpt_mask_filter_solve_op(Scene& s, const json& op) {
    std::string err;
    int node = resolve_mesh(s, op, err);
    if (node < 0) return fail("sculpt_mask_filter_solve: " + err);
    Mesh& m = mesh_of(s, node);
    std::string layer = str(op, "layer", "sculpt_mask");
    const MeshAttribute* a = vertex_layer(m, layer, 1, err);
    if (!a) return fail("sculpt_mask_filter_solve: " + err);
    std::string mode = str(op, "mode", "smooth");
    if (mode != "smooth" && mode != "sharpen" && mode != "invert")
        return fail("sculpt_mask_filter_solve: mode must be smooth|sharpen|invert");
    int iterations = static_cast<int>(num(op, "iterations", 1));
    double strength = num(op, "strength", 0.5);
    if (iterations < 1 || iterations > 100)
        return fail("sculpt_mask_filter_solve: iterations must be 1..100");
    if (strength <= 0 || strength > 1)
        return fail("sculpt_mask_filter_solve: strength must be in (0, 1]");
    std::vector<double> before = a->values, cur = a->values;
    auto adj = adjacency(m);
    for (int it = 0; it < iterations; ++it) {
        std::vector<double> next = cur;
        for (size_t i = 0; i < cur.size(); ++i) {
            if (mode == "invert") {
                next[i] = 1.0 - cur[i];
                continue;
            }
            if (adj[i].empty()) continue;
            double sum = 0;
            for (uint32_t j : adj[i]) sum += cur[j];
            double avg = sum / static_cast<double>(adj[i].size());
            double delta = (avg - cur[i]) * strength;
            next[i] = clamp01(mode == "smooth" ? cur[i] + delta
                                               : cur[i] - delta);
        }
        cur = std::move(next);
        if (mode == "invert") break;
    }
    double max_change = 0;
    for (size_t i = 0; i < cur.size(); ++i)
        max_change = std::max(max_change, std::abs(cur[i] - before[i]));
    Stats sb = stats_of(before), sa = stats_of(cur);
    set_layer(m, layer, 1, "sculpt_mask_filter:" + mode, cur);
    return ok({{"layer", layer},
               {"mode", mode},
               {"iterations", mode == "invert" ? 1 : iterations},
               {"before", stats_json(sb)},
               {"after", stats_json(sa)},
               {"max_change", max_change}},
              "mask filtered");
}

FinalDomainResult sculpt_filter_solve_op(Scene& s, const json& op) {
    std::string err;
    int node = resolve_mesh(s, op, err);
    if (node < 0) return fail("sculpt_filter_solve: " + err);
    Mesh& m = mesh_of(s, node);
    if (m.positions.empty() || m.faces.empty())
        return fail("sculpt_filter_solve: mesh has no faces");
    std::string mode = str(op, "mode", "taubin");
    if (mode != "taubin" && mode != "laplacian")
        return fail("sculpt_filter_solve: mode must be taubin|laplacian");
    int iterations = static_cast<int>(num(op, "iterations", 1));
    double strength = num(op, "strength", 0.5);
    if (iterations < 1 || iterations > 100)
        return fail("sculpt_filter_solve: iterations must be 1..100");
    if (strength <= 0 || strength > 1)
        return fail("sculpt_filter_solve: strength must be in (0, 1]");
    std::string mask_layer = str(op, "mask_layer");
    std::vector<double> weights(m.positions.size(), 1.0);
    if (!mask_layer.empty()) {
        const MeshAttribute* a = vertex_layer(m, mask_layer, 1, err);
        if (!a) return fail("sculpt_filter_solve: " + err);
        for (size_t i = 0; i < weights.size(); ++i)
            weights[i] = clamp01(a->values[i]);
    }
    auto adj = adjacency(m);
    double vol_before = mesh_signed_volume(m);
    double area_before = mesh_area(m);
    std::vector<D3> pos(m.positions.size());
    for (size_t i = 0; i < pos.size(); ++i) pos[i] = D3(m.positions[i]);
    auto pass = [&](double lambda) {
        std::vector<D3> next = pos;
        for (size_t i = 0; i < pos.size(); ++i) {
            if (adj[i].empty() || weights[i] <= 0) continue;
            D3 avg;
            for (uint32_t j : adj[i]) avg = avg + pos[j];
            avg = avg * (1.0 / static_cast<double>(adj[i].size()));
            next[i] = pos[i] + (avg - pos[i]) * (lambda * weights[i]);
        }
        pos = std::move(next);
    };
    for (int it = 0; it < iterations; ++it) {
        pass(strength);
        if (mode == "taubin") pass(-strength * 1.02);
    }
    double max_disp = 0, sum_disp = 0;
    size_t moved = 0;
    for (size_t i = 0; i < pos.size(); ++i) {
        double d = len(pos[i] - D3(m.positions[i]));
        max_disp = std::max(max_disp, d);
        sum_disp += d;
        if (d > 1e-9) ++moved;
        if (!std::isfinite(pos[i].x) || !std::isfinite(pos[i].y) ||
            !std::isfinite(pos[i].z))
            return fail("sculpt_filter_solve: non-finite result refused");
    }
    for (size_t i = 0; i < pos.size(); ++i)
        m.positions[i] = Vec3{static_cast<float>(pos[i].x),
                              static_cast<float>(pos[i].y),
                              static_cast<float>(pos[i].z)};
    m.corner_attr.clear();
    mesh_sync_render(m);
    return ok({{"mode", mode},
               {"iterations", iterations},
               {"mask_layer", mask_layer.empty() ? json(nullptr) : json(mask_layer)},
               {"vertices_moved", moved},
               {"max_displacement", max_disp},
               {"mean_displacement", pos.empty() ? 0.0 : sum_disp / pos.size()},
               {"volume_before", vol_before},
               {"volume_after", mesh_signed_volume(m)},
               {"area_before", area_before},
               {"area_after", mesh_area(m)}},
              "mesh filtered");
}

FinalDomainResult sculpt_pivot_solve_op(Scene& s, const json& op) {
    std::string err;
    int node = resolve_mesh(s, op, err);
    if (node < 0) return fail("sculpt_pivot_solve: " + err);
    Mesh& m = mesh_of(s, node);
    if (m.positions.empty())
        return fail("sculpt_pivot_solve: mesh has no vertices");
    std::string mode = str(op, "pivot", "centroid");
    D3 pivot;
    if (mode == "centroid" || mode == "bounds" || mode == "mask") {
        if (mode == "bounds") {
            D3 lo(m.positions[0]), hi = lo;
            for (auto& p : m.positions) {
                lo.x = std::min(lo.x, (double)p.x);
                lo.y = std::min(lo.y, (double)p.y);
                lo.z = std::min(lo.z, (double)p.z);
                hi.x = std::max(hi.x, (double)p.x);
                hi.y = std::max(hi.y, (double)p.y);
                hi.z = std::max(hi.z, (double)p.z);
            }
            pivot = (lo + hi) * 0.5;
        } else if (mode == "mask") {
            std::string layer = str(op, "mask_layer", "sculpt_mask");
            const MeshAttribute* a = vertex_layer(m, layer, 1, err);
            if (!a) return fail("sculpt_pivot_solve: " + err);
            double wsum = 0;
            for (size_t i = 0; i < m.positions.size(); ++i) {
                double w = clamp01(a->values[i]);
                pivot = pivot + D3(m.positions[i]) * w;
                wsum += w;
            }
            if (wsum <= 0)
                return fail("sculpt_pivot_solve: mask weights sum to zero");
            pivot = pivot * (1.0 / wsum);
        } else {
            for (auto& p : m.positions) pivot = pivot + D3(p);
            pivot = pivot * (1.0 / static_cast<double>(m.positions.size()));
        }
    } else if (mode == "declared") {
        if (!vec3_param(op, "pivot_point", pivot))
            return fail("sculpt_pivot_solve: pivot=declared needs pivot_point [x,y,z]");
    } else {
        return fail("sculpt_pivot_solve: pivot must be centroid|bounds|mask|declared");
    }
    double angle = num(op, "angle_deg", 0);
    if (!std::isfinite(angle) || std::abs(angle) > 3600)
        return fail("sculpt_pivot_solve: angle_deg must be finite, |angle| <= 3600");
    D3 axis{0, 1, 0};
    if (op.contains("axis") && !vec3_param(op, "axis", axis))
        return fail("sculpt_pivot_solve: axis must be [x,y,z]");
    if (len(axis) < 1e-12)
        return fail("sculpt_pivot_solve: axis is zero");
    axis = unit(axis);
    D3 centroid_before;
    for (auto& p : m.positions) centroid_before = centroid_before + D3(p);
    centroid_before = centroid_before * (1.0 / m.positions.size());
    double max_disp = 0;
    if (angle != 0) {
        double rad = angle * std::acos(-1.0) / 180.0;
        double c = std::cos(rad), sn = std::sin(rad);
        for (auto& p : m.positions) {
            D3 v = D3(p) - pivot;
            D3 r = v * c + cross(axis, v) * sn + axis * (dot(axis, v) * (1 - c));
            D3 np = pivot + r;
            max_disp = std::max(max_disp, len(np - D3(p)));
            p = Vec3{static_cast<float>(np.x), static_cast<float>(np.y),
                     static_cast<float>(np.z)};
        }
        m.corner_attr.clear();
        mesh_sync_render(m);
    }
    D3 centroid_after;
    for (auto& p : m.positions) centroid_after = centroid_after + D3(p);
    centroid_after = centroid_after * (1.0 / m.positions.size());
    return ok({{"pivot_mode", mode},
               {"pivot", j3(pivot)},
               {"angle_deg", angle},
               {"axis", j3(axis)},
               {"max_displacement", max_disp},
               {"centroid_before", j3(centroid_before)},
               {"centroid_after", j3(centroid_after)}},
              angle == 0 ? "pivot measured (no rotation declared)"
                         : "rotated about solved pivot");
}

namespace {

// BVH over fan triangles, median split, leaf <= 8. Built fresh per
// audit (no cached state to go stale); verified against brute
// force on every declared/generated ray.
struct BvhNode {
    D3 lo, hi;
    int left = -1, right = -1;
    std::vector<int> tris;
};
struct Bvh {
    std::vector<BvhNode> nodes;
    int depth = 0;
};
int bvh_build(Bvh& b, const std::vector<std::array<uint32_t, 3>>& tris,
              const Mesh& m, std::vector<int> idx, int depth) {
    b.depth = std::max(b.depth, depth);
    BvhNode node;
    bool first = true;
    std::vector<D3> centroids;
    centroids.reserve(idx.size());
    for (int ti : idx) {
        D3 c;
        for (int i = 0; i < 3; ++i) {
            D3 p(m.positions[tris[ti][i]]);
            c = c + p;
            if (first) {
                node.lo = node.hi = p;
                first = false;
            } else {
                node.lo.x = std::min(node.lo.x, p.x);
                node.lo.y = std::min(node.lo.y, p.y);
                node.lo.z = std::min(node.lo.z, p.z);
                node.hi.x = std::max(node.hi.x, p.x);
                node.hi.y = std::max(node.hi.y, p.y);
                node.hi.z = std::max(node.hi.z, p.z);
            }
        }
        centroids.push_back(c * (1.0 / 3.0));
    }
    int self = static_cast<int>(b.nodes.size());
    b.nodes.push_back(std::move(node));
    if (idx.size() <= 8 || depth >= 32) {
        b.nodes[self].tris = std::move(idx);
        return self;
    }
    D3 ext = b.nodes[self].hi - b.nodes[self].lo;
    int axis = ext.x >= ext.y && ext.x >= ext.z ? 0 : (ext.y >= ext.z ? 1 : 2);
    std::vector<int> order(idx.size());
    for (size_t i = 0; i < order.size(); ++i) order[i] = static_cast<int>(i);
    std::sort(order.begin(), order.end(), [&](int a, int c) {
        double va = axis == 0 ? centroids[a].x : axis == 1 ? centroids[a].y : centroids[a].z;
        double vc = axis == 0 ? centroids[c].x : axis == 1 ? centroids[c].y : centroids[c].z;
        return va < vc;
    });
    size_t mid = order.size() / 2;
    std::vector<int> left_idx, right_idx;
    for (size_t i = 0; i < order.size(); ++i)
        (i < mid ? left_idx : right_idx).push_back(idx[order[i]]);
    int l = bvh_build(b, tris, m, std::move(left_idx), depth + 1);
    int r = bvh_build(b, tris, m, std::move(right_idx), depth + 1);
    b.nodes[self].left = l;
    b.nodes[self].right = r;
    return self;
}
bool ray_tri(D3 o, D3 d, D3 a, D3 b, D3 c, double& t) {
    D3 e1 = b - a, e2 = c - a;
    D3 p = cross(d, e2);
    double det = dot(e1, p);
    if (std::abs(det) < 1e-14) return false;
    double inv = 1.0 / det;
    D3 tv = o - a;
    double u = dot(tv, p) * inv;
    if (u < -1e-9 || u > 1 + 1e-9) return false;
    D3 q = cross(tv, e1);
    double v = dot(d, q) * inv;
    if (v < -1e-9 || u + v > 1 + 1e-9) return false;
    t = dot(e2, q) * inv;
    return t > 1e-9;
}
bool ray_box(D3 o, D3 d, D3 lo, D3 hi, double t_max) {
    double tmin = 0, tmax = t_max;
    const double ov[3] = {o.x, o.y, o.z};
    const double dv[3] = {d.x, d.y, d.z};
    const double lov[3] = {lo.x, lo.y, lo.z};
    const double hiv[3] = {hi.x, hi.y, hi.z};
    for (int i = 0; i < 3; ++i) {
        if (std::abs(dv[i]) < 1e-14) {
            if (ov[i] < lov[i] || ov[i] > hiv[i]) return false;
        } else {
            double t1 = (lov[i] - ov[i]) / dv[i];
            double t2 = (hiv[i] - ov[i]) / dv[i];
            if (t1 > t2) std::swap(t1, t2);
            tmin = std::max(tmin, t1);
            tmax = std::min(tmax, t2);
            if (tmin > tmax) return false;
        }
    }
    return true;
}

}  // namespace

FinalDomainResult sculpt_accel_audit_op(const Scene& s, const json& op) {
    std::string err;
    int node = resolve_mesh(s, op, err);
    if (node < 0) return fail("sculpt_accel_audit: " + err);
    const Mesh& m = mesh_of(s, node);
    auto tris = tris_of(m);
    if (tris.empty()) return fail("sculpt_accel_audit: mesh has no triangles");
    std::vector<std::pair<D3, D3>> rays;
    if (op.contains("rays")) {
        if (!op["rays"].is_array() || op["rays"].empty() || op["rays"].size() > 4096)
            return fail("sculpt_accel_audit: rays must be 1..4096 [[origin,dir],...]");
        for (auto& r : op["rays"]) {
            if (!r.is_array() || r.size() != 2)
                return fail("sculpt_accel_audit: each ray is [origin, direction]");
            json wrap_o = {{"v", r[0]}}, wrap_d = {{"v", r[1]}};
            D3 o, d;
            if (!vec3_param(wrap_o, "v", o) || !vec3_param(wrap_d, "v", d) ||
                len(d) < 1e-12)
                return fail("sculpt_accel_audit: ray origin/direction malformed or zero direction");
            rays.push_back({o, unit(d)});
        }
    } else {
        // Deterministic probe grid from -Z toward the bounds centre
        // plane; stated, reproducible, no randomness.
        int grid = static_cast<int>(num(op, "grid", 8));
        if (grid < 1 || grid > 64)
            return fail("sculpt_accel_audit: grid must be 1..64");
        D3 lo(m.positions[0]), hi = lo;
        for (auto& p : m.positions) {
            lo.x = std::min(lo.x, (double)p.x);
            lo.y = std::min(lo.y, (double)p.y);
            lo.z = std::min(lo.z, (double)p.z);
            hi.x = std::max(hi.x, (double)p.x);
            hi.y = std::max(hi.y, (double)p.y);
            hi.z = std::max(hi.z, (double)p.z);
        }
        double span = std::max({hi.x - lo.x, hi.y - lo.y, hi.z - lo.z, 1e-6});
        for (int i = 0; i < grid; ++i)
            for (int j = 0; j < grid; ++j) {
                double fx = grid == 1 ? 0.5 : (double)i / (grid - 1);
                double fy = grid == 1 ? 0.5 : (double)j / (grid - 1);
                rays.push_back({{lo.x + fx * (hi.x - lo.x),
                                 lo.y + fy * (hi.y - lo.y),
                                 lo.z - span},
                                {0, 0, 1}});
            }
    }
    Bvh bvh;
    std::vector<int> all(tris.size());
    for (size_t i = 0; i < all.size(); ++i) all[i] = static_cast<int>(i);
    int root = bvh_build(bvh, tris, m, all, 0);
    size_t hits = 0, mismatches = 0;
    long long bvh_tests = 0, brute_tests = 0;
    double max_dt = 0;
    for (auto& ray : rays) {
        double best_brute = 1e300;
        for (size_t ti = 0; ti < tris.size(); ++ti) {
            ++brute_tests;
            double t;
            if (ray_tri(ray.first, ray.second, D3(m.positions[tris[ti][0]]),
                        D3(m.positions[tris[ti][1]]), D3(m.positions[tris[ti][2]]), t))
                best_brute = std::min(best_brute, t);
        }
        double best_bvh = 1e300;
        std::vector<int> stack{root};
        while (!stack.empty()) {
            int ni = stack.back();
            stack.pop_back();
            const BvhNode& bn = bvh.nodes[ni];
            if (!ray_box(ray.first, ray.second, bn.lo, bn.hi, best_bvh)) continue;
            if (bn.left < 0) {
                for (int ti : bn.tris) {
                    ++bvh_tests;
                    double t;
                    if (ray_tri(ray.first, ray.second, D3(m.positions[tris[ti][0]]),
                                D3(m.positions[tris[ti][1]]),
                                D3(m.positions[tris[ti][2]]), t))
                        best_bvh = std::min(best_bvh, t);
                }
            } else {
                stack.push_back(bn.left);
                stack.push_back(bn.right);
            }
        }
        bool hb = best_brute < 1e299, hv = best_bvh < 1e299;
        if (hb) ++hits;
        if (hb != hv || (hb && std::abs(best_brute - best_bvh) > 1e-6)) ++mismatches;
        if (hb && hv) max_dt = std::max(max_dt, std::abs(best_brute - best_bvh));
    }
    return ok({{"triangles", tris.size()},
               {"bvh_nodes", bvh.nodes.size()},
               {"bvh_depth", bvh.depth},
               {"rays", rays.size()},
               {"hits", hits},
               {"mismatches", mismatches},
               {"max_hit_distance_delta", max_dt},
               {"bvh_triangle_tests", bvh_tests},
               {"brute_triangle_tests", brute_tests},
               {"test_reduction", brute_tests > 0
                    ? 1.0 - static_cast<double>(bvh_tests) / brute_tests : 0.0},
               {"verified", mismatches == 0}},
              mismatches == 0 ? "BVH verified against brute force"
                              : "BVH disagrees with brute force");
}

// ---- Painting --------------------------------------------------------

FinalDomainResult paint_layer_declare_op(Scene& s, const json& op) {
    std::string err;
    int node = resolve_mesh(s, op, err);
    if (node < 0) return fail("paint_layer_declare: " + err);
    Mesh& m = mesh_of(s, node);
    if (m.positions.empty()) return fail("paint_layer_declare: mesh has no vertices");
    std::string layer = str(op, "layer", "paint");
    std::string source = str(op, "source", "height");
    if (source != "height" && source != "curvature" && source != "constant")
        return fail("paint_layer_declare: source must be height|curvature|constant");
    D3 low{0, 0, 0}, high{1, 1, 1};
    if (op.contains("low") && !vec3_param(op, "low", low))
        return fail("paint_layer_declare: low must be [r,g,b]");
    if (op.contains("high") && !vec3_param(op, "high", high))
        return fail("paint_layer_declare: high must be [r,g,b]");
    std::vector<double> t(m.positions.size(), 0.5);
    if (source == "height") {
        double lo = m.positions[0].y, hi = lo;
        for (auto& p : m.positions) {
            lo = std::min(lo, (double)p.y);
            hi = std::max(hi, (double)p.y);
        }
        if (hi - lo < 1e-12)
            return fail("paint_layer_declare: height range is zero; use source=constant");
        for (size_t i = 0; i < t.size(); ++i)
            t[i] = (m.positions[i].y - lo) / (hi - lo);
    } else if (source == "curvature") {
        if (m.faces.empty())
            return fail("paint_layer_declare: curvature source needs faces");
        int boundary = 0;
        auto h = signed_mean_curvature(m, boundary);
        double mx = 0;
        for (double v : h) mx = std::max(mx, std::abs(v));
        if (mx <= 0)
            return fail("paint_layer_declare: measured curvature is zero everywhere");
        for (size_t i = 0; i < t.size(); ++i)
            t[i] = clamp01(0.5 + 0.5 * h[i] / mx);
    }
    std::vector<double> values;
    values.reserve(t.size() * 3);
    for (double v : t) {
        values.push_back(clamp01(low.x + (high.x - low.x) * v));
        values.push_back(clamp01(low.y + (high.y - low.y) * v));
        values.push_back(clamp01(low.z + (high.z - low.z) * v));
    }
    set_layer(m, layer, 3, "paint_layer:" + source, values);
    Stats st = stats_of(t);
    return ok({{"layer", layer},
               {"source", source},
               {"vertices", m.positions.size()},
               {"ramp_t", stats_json(st)},
               {"low", j3(low)},
               {"high", j3(high)},
               {"storage", "3-component vertex attribute layer (Kilnz has no vertex colors)"}},
              "paint layer declared");
}

FinalDomainResult paint_coverage_report_op(const Scene& s, const json& op) {
    std::string err;
    int node = resolve_mesh(s, op, err);
    if (node < 0) return fail("paint_coverage_report: " + err);
    const Mesh& m = mesh_of(s, node);
    std::string layer = str(op, "layer", "paint");
    const MeshAttribute* a = vertex_layer(m, layer, 3, err);
    if (!a) return fail("paint_coverage_report: " + err);
    D3 base{0, 0, 0};
    if (op.contains("base") && !vec3_param(op, "base", base))
        return fail("paint_coverage_report: base must be [r,g,b]");
    double tol = num(op, "tolerance", 0.01);
    if (tol < 0 || tol > 1)
        return fail("paint_coverage_report: tolerance must be in [0, 1]");
    size_t n = m.positions.size(), unpainted = 0, out_of_range = 0;
    std::set<std::array<int, 3>> distinct;
    std::array<std::vector<double>, 3> channels;
    for (size_t i = 0; i < n; ++i) {
        D3 c{a->values[i * 3], a->values[i * 3 + 1], a->values[i * 3 + 2]};
        if (len(c - base) <= tol) ++unpainted;
        for (int k = 0; k < 3; ++k) {
            double v = a->values[i * 3 + k];
            channels[k].push_back(v);
            if (v < 0 || v > 1 || !std::isfinite(v)) ++out_of_range;
        }
        distinct.insert({static_cast<int>(std::lround(clamp01(c.x) * 15)),
                         static_cast<int>(std::lround(clamp01(c.y) * 15)),
                         static_cast<int>(std::lround(clamp01(c.z) * 15))});
    }
    return ok({{"layer", layer},
               {"vertices", n},
               {"unpainted_fraction", n ? static_cast<double>(unpainted) / n : 0.0},
               {"painted_fraction", n ? 1.0 - static_cast<double>(unpainted) / n : 0.0},
               {"distinct_colors_4bit", distinct.size()},
               {"out_of_range_values", out_of_range},
               {"r", stats_json(stats_of(channels[0]))},
               {"g", stats_json(stats_of(channels[1]))},
               {"b", stats_json(stats_of(channels[2]))}},
              "paint coverage measured");
}

namespace {
// Blend `color` into a paint layer by per-vertex weight in [0,1],
// creating the layer from `base` when absent. Returns touched count.
size_t paint_blend(Mesh& m, const std::string& layer, D3 base, D3 color,
                   const std::vector<double>& weights, const std::string& source,
                   std::string& err) {
    std::vector<double> values;
    if (const MeshAttribute* a = find_attr(m, layer)) {
        const MeshAttribute* checked = vertex_layer(m, layer, 3, err);
        if (!checked) return 0;
        values = a->values;
    } else {
        values.assign(m.positions.size() * 3, 0);
        for (size_t i = 0; i < m.positions.size(); ++i) {
            values[i * 3] = clamp01(base.x);
            values[i * 3 + 1] = clamp01(base.y);
            values[i * 3 + 2] = clamp01(base.z);
        }
    }
    size_t touched = 0;
    for (size_t i = 0; i < m.positions.size(); ++i) {
        double w = clamp01(weights[i]);
        if (w <= 0) continue;
        ++touched;
        values[i * 3] = clamp01(values[i * 3] + (color.x - values[i * 3]) * w);
        values[i * 3 + 1] = clamp01(values[i * 3 + 1] + (color.y - values[i * 3 + 1]) * w);
        values[i * 3 + 2] = clamp01(values[i * 3 + 2] + (color.z - values[i * 3 + 2]) * w);
    }
    set_layer(m, layer, 3, source, std::move(values));
    return touched;
}
}  // namespace

FinalDomainResult paint_stencil_solve_op(Scene& s, const json& op) {
    std::string err;
    int node = resolve_mesh(s, op, err);
    if (node < 0) return fail("paint_stencil_solve: " + err);
    Mesh& m = mesh_of(s, node);
    if (m.positions.empty()) return fail("paint_stencil_solve: mesh has no vertices");
    D3 center, normal{0, 0, 1}, color{1, 0, 0}, base{0, 0, 0};
    if (!vec3_param(op, "center", center))
        return fail("paint_stencil_solve: needs center [x,y,z]");
    if (op.contains("normal") && !vec3_param(op, "normal", normal))
        return fail("paint_stencil_solve: normal must be [x,y,z]");
    if (len(normal) < 1e-12) return fail("paint_stencil_solve: normal is zero");
    normal = unit(normal);
    if (op.contains("color") && !vec3_param(op, "color", color))
        return fail("paint_stencil_solve: color must be [r,g,b]");
    if (op.contains("base") && !vec3_param(op, "base", base))
        return fail("paint_stencil_solve: base must be [r,g,b]");
    double radius = num(op, "radius", 0);
    double strength = num(op, "strength", 1);
    if (radius <= 0 || !std::isfinite(radius))
        return fail("paint_stencil_solve: radius must be > 0");
    if (strength <= 0 || strength > 1)
        return fail("paint_stencil_solve: strength must be in (0, 1]");
    std::vector<double> weights(m.positions.size(), 0);
    for (size_t i = 0; i < m.positions.size(); ++i) {
        D3 rel = D3(m.positions[i]) - center;
        D3 planar = rel - normal * dot(rel, normal);
        double d = len(planar);
        if (d < radius) {
            double q = 1.0 - (d / radius) * (d / radius);
            weights[i] = strength * q * q;
        }
    }
    std::string layer = str(op, "layer", "paint");
    size_t touched = paint_blend(m, layer, base, color, weights,
                                 "paint_stencil", err);
    if (!err.empty()) return fail("paint_stencil_solve: " + err);
    if (touched == 0)
        return fail("paint_stencil_solve: stencil touches no vertex at radius " +
                    std::to_string(radius));
    return ok({{"layer", layer},
               {"vertices_touched", touched},
               {"vertices_total", m.positions.size()},
               {"radius", radius},
               {"falloff", "(1-(d/r)^2)^2 in stencil plane"}},
              "stencil projected onto paint layer");
}

FinalDomainResult paint_stroke_solve_op(Scene& s, const json& op) {
    std::string err;
    int node = resolve_mesh(s, op, err);
    if (node < 0) return fail("paint_stroke_solve: " + err);
    Mesh& m = mesh_of(s, node);
    if (m.positions.empty()) return fail("paint_stroke_solve: mesh has no vertices");
    if (!op.contains("points") || !op["points"].is_array() ||
        op["points"].size() < 2 || op["points"].size() > 1024)
        return fail("paint_stroke_solve: points must be 2..1024 [x,y,z] points");
    std::vector<D3> pts;
    for (auto& p : op["points"]) {
        json wrap = {{"v", p}};
        D3 v;
        if (!vec3_param(wrap, "v", v))
            return fail("paint_stroke_solve: each point must be [x,y,z]");
        pts.push_back(v);
    }
    double radius = num(op, "radius", 0);
    double strength = num(op, "strength", 1);
    if (radius <= 0 || !std::isfinite(radius))
        return fail("paint_stroke_solve: radius must be > 0");
    if (strength <= 0 || strength > 1)
        return fail("paint_stroke_solve: strength must be in (0, 1]");
    D3 color{1, 0, 0}, base{0, 0, 0};
    if (op.contains("color") && !vec3_param(op, "color", color))
        return fail("paint_stroke_solve: color must be [r,g,b]");
    if (op.contains("base") && !vec3_param(op, "base", base))
        return fail("paint_stroke_solve: base must be [r,g,b]");
    double stroke_length = 0;
    for (size_t i = 1; i < pts.size(); ++i)
        stroke_length += len(pts[i] - pts[i - 1]);
    std::vector<double> weights(m.positions.size(), 0);
    for (size_t i = 0; i < m.positions.size(); ++i) {
        D3 p(m.positions[i]);
        double best = 1e300;
        for (size_t k = 1; k < pts.size(); ++k) {
            D3 ab = pts[k] - pts[k - 1];
            double denom = dot(ab, ab);
            double t = denom > 0 ? clamp01(dot(p - pts[k - 1], ab) / denom) : 0;
            best = std::min(best, len(p - (pts[k - 1] + ab * t)));
        }
        if (best < radius) {
            double q = 1.0 - (best / radius) * (best / radius);
            weights[i] = strength * q * q;
        }
    }
    std::string layer = str(op, "layer", "paint");
    size_t touched = paint_blend(m, layer, base, color, weights,
                                 "paint_stroke", err);
    if (!err.empty()) return fail("paint_stroke_solve: " + err);
    if (touched == 0)
        return fail("paint_stroke_solve: stroke touches no vertex at radius " +
                    std::to_string(radius));
    return ok({{"layer", layer},
               {"points", pts.size()},
               {"stroke_length", stroke_length},
               {"vertices_touched", touched},
               {"vertices_total", m.positions.size()},
               {"radius", radius}},
              "stroke solved onto paint layer");
}

// ---- Text & scripting ------------------------------------------------

namespace {
std::vector<std::string> split_lines(const std::string& text) {
    std::vector<std::string> lines;
    size_t start = 0;
    while (start <= text.size()) {
        size_t nl = text.find('\n', start);
        if (nl == std::string::npos) {
            lines.push_back(text.substr(start));
            break;
        }
        lines.push_back(text.substr(start, nl - start));
        start = nl + 1;
        if (start == text.size()) break;
    }
    return lines;
}
std::string trim(const std::string& s) {
    size_t a = s.find_first_not_of(" \t\r");
    if (a == std::string::npos) return "";
    size_t b = s.find_last_not_of(" \t\r");
    return s.substr(a, b - a + 1);
}
}  // namespace

FinalDomainResult script_audit_op(const Scene&, const json& op) {
    if (!op.contains("text") || !op["text"].is_string())
        return fail("script_audit: needs 'text' (DSL script source)");
    std::string text = op["text"].get<std::string>();
    if (text.size() > 1000000)
        return fail("script_audit: text over 1,000,000 bytes refused");
    std::set<std::string> known(rpc::op_names().begin(), rpc::op_names().end());
    auto lines = split_lines(text);
    json unknown = json::array();
    size_t commands = 0, comments = 0, blanks = 0, tab_lines = 0,
           trailing_ws = 0, mixed_indent = 0, longest = 0;
    std::set<std::string> verbs_used;
    for (size_t i = 0; i < lines.size(); ++i) {
        const std::string& line = lines[i];
        longest = std::max(longest, line.size());
        if (!line.empty() && (line.back() == ' ' || line.back() == '\t'))
            ++trailing_ws;
        size_t indent_end = line.find_first_not_of(" \t");
        std::string indent = indent_end == std::string::npos
                                 ? line : line.substr(0, indent_end);
        bool has_tab = indent.find('\t') != std::string::npos;
        bool has_space = indent.find(' ') != std::string::npos;
        if (has_tab) ++tab_lines;
        if (has_tab && has_space) ++mixed_indent;
        std::string body = trim(line);
        if (body.empty()) {
            ++blanks;
            continue;
        }
        if (body[0] == '#') {
            ++comments;
            continue;
        }
        ++commands;
        std::string verb = body.substr(0, body.find_first_of(" \t"));
        verbs_used.insert(verb);
        if (!known.count(verb) && unknown.size() < 50)
            unknown.push_back({{"line", i + 1}, {"verb", verb}});
    }
    size_t unknown_count = 0;
    for (auto& v : verbs_used)
        if (!known.count(v)) ++unknown_count;
    return ok({{"lines", lines.size()},
               {"commands", commands},
               {"comments", comments},
               {"blank_lines", blanks},
               {"distinct_verbs", verbs_used.size()},
               {"unknown_verbs", unknown},
               {"unknown_verb_count", unknown_count},
               {"tab_indented_lines", tab_lines},
               {"mixed_indent_lines", mixed_indent},
               {"trailing_whitespace_lines", trailing_ws},
               {"longest_line", longest},
               {"healthy", unknown_count == 0},
               {"model", "first token per line vs advertised op names; arguments not parsed"}},
              unknown_count == 0 ? "script verbs all known"
                                 : "script has unknown verbs");
}

namespace {
std::string normalize_script(const std::string& text, int spaces,
                             bool& changed_any) {
    auto lines = split_lines(text);
    std::string out;
    changed_any = false;
    for (size_t i = 0; i < lines.size(); ++i) {
        std::string line = lines[i];
        if (!line.empty() && line.back() == '\r') line.pop_back();
        size_t indent_end = line.find_first_not_of(" \t");
        std::string body = indent_end == std::string::npos
                               ? "" : line.substr(indent_end);
        std::string indent = indent_end == std::string::npos
                                 ? line : line.substr(0, indent_end);
        // Expand tabs to the declared stop, then re-indent: whole
        // stops become `spaces` spaces (or one tab when spaces==0).
        int col = 0;
        for (char ch : indent) col += ch == '\t' ? (4 - col % 4) : 1;
        std::string new_indent;
        if (!body.empty()) {
            if (spaces == 0) {
                new_indent = std::string(col / 4, '\t') +
                             std::string(col % 4, ' ');
            } else {
                int levels = (col + 2) / 4;
                new_indent = std::string(levels * spaces, ' ');
            }
        }
        std::string rebuilt = new_indent + body;
        while (!rebuilt.empty() &&
               (rebuilt.back() == ' ' || rebuilt.back() == '\t'))
            rebuilt.pop_back();
        if (rebuilt != lines[i]) changed_any = true;
        out += rebuilt;
        out += '\n';
    }
    return out;
}
}  // namespace

FinalDomainResult script_normalize_solve_op(const Scene&, const json& op) {
    if (!op.contains("text") || !op["text"].is_string())
        return fail("script_normalize_solve: needs 'text' (DSL script source)");
    std::string text = op["text"].get<std::string>();
    if (text.size() > 1000000)
        return fail("script_normalize_solve: text over 1,000,000 bytes refused");
    int spaces = static_cast<int>(num(op, "spaces", 4));
    if (spaces < 0 || spaces > 16)
        return fail("script_normalize_solve: spaces must be 0 (tabs) or 1..16");
    bool changed = false;
    std::string once = normalize_script(text, spaces, changed);
    bool changed_again = false;
    std::string twice = normalize_script(once, spaces, changed_again);
    auto before = split_lines(text);
    auto after = split_lines(once);
    size_t lines_changed = 0;
    for (size_t i = 0; i < std::min(before.size(), after.size()); ++i)
        if (before[i] != after[i]) ++lines_changed;
    return ok({{"normalized", once},
               {"spaces", spaces},
               {"lines", after.size()},
               {"lines_changed", lines_changed},
               {"idempotent", once == twice && !changed_again},
               {"model", "tabs expanded at 4-stop, indent re-levelled, trailing whitespace trimmed, final newline ensured"}},
              "script normalized");
}

// ---- Extensions: capability manifests --------------------------------

namespace {
bool ends_with(const std::string& s, const std::string& suf) {
    return s.size() >= suf.size() &&
           s.compare(s.size() - suf.size(), suf.size(), suf) == 0;
}
// Stated heuristic, not a permission proof.
bool op_looks_readonly(const std::string& name) {
    for (const char* suf : {"_report", "_audit", "_query", "_list",
                            "_inspect", "_census", "_compare", "_check"})
        if (ends_with(name, suf)) return true;
    return false;
}
bool parse_semver(const std::string& v, std::array<long, 3>& out) {
    std::string s = v;
    if (!s.empty() && (s[0] == 'v' || s[0] == 'V')) s = s.substr(1);
    size_t p1 = s.find('.'), p2 = s.find('.', p1 == std::string::npos ? 0 : p1 + 1);
    if (p1 == std::string::npos || p2 == std::string::npos) return false;
    std::string parts[3] = {s.substr(0, p1), s.substr(p1 + 1, p2 - p1 - 1),
                            s.substr(p2 + 1)};
    for (int i = 0; i < 3; ++i) {
        if (parts[i].empty() || parts[i].size() > 9) return false;
        for (char ch : parts[i])
            if (ch < '0' || ch > '9') return false;
        out[i] = std::stol(parts[i]);
    }
    return true;
}
struct ManifestAudit {
    json issues = json::array();
    std::vector<std::string> ops;
    std::vector<std::string> unknown_ops;
    std::vector<std::string> duplicate_ops;
    std::vector<std::string> permissions;
    std::vector<std::string> unknown_permissions;
    bool needs_write = false;
    bool has_write = false;
    bool version_ok = false;
    std::string name;
    std::string version;
};
ManifestAudit audit_manifest(const json& manifest) {
    ManifestAudit r;
    std::set<std::string> known(rpc::op_names().begin(), rpc::op_names().end());
    const std::set<std::string> perm_vocab = {"read", "write", "export", "network"};
    if (!manifest.is_object()) {
        r.issues.push_back("manifest_not_object");
        return r;
    }
    r.name = manifest.contains("name") && manifest["name"].is_string()
                 ? manifest["name"].get<std::string>() : "";
    if (r.name.empty()) r.issues.push_back("missing_name");
    r.version = manifest.contains("version") && manifest["version"].is_string()
                    ? manifest["version"].get<std::string>() : "";
    std::array<long, 3> semver{};
    r.version_ok = parse_semver(r.version, semver);
    if (!r.version_ok) r.issues.push_back("version_not_semver");
    else if (semver[0] == 0 && semver[1] == 0 && semver[2] == 0)
        r.issues.push_back("version_zero_obsolete");
    std::set<std::string> seen;
    if (manifest.contains("ops") && manifest["ops"].is_array()) {
        for (auto& o : manifest["ops"]) {
            if (!o.is_string()) {
                r.issues.push_back("op_not_string");
                continue;
            }
            std::string name = o.get<std::string>();
            r.ops.push_back(name);
            if (!seen.insert(name).second) r.duplicate_ops.push_back(name);
            if (!known.count(name)) r.unknown_ops.push_back(name);
            else if (!op_looks_readonly(name)) r.needs_write = true;
        }
    } else {
        r.issues.push_back("missing_ops_array");
    }
    if (manifest.contains("permissions") && manifest["permissions"].is_array()) {
        for (auto& p : manifest["permissions"]) {
            if (!p.is_string()) continue;
            std::string perm = p.get<std::string>();
            r.permissions.push_back(perm);
            if (!perm_vocab.count(perm)) r.unknown_permissions.push_back(perm);
            if (perm == "write") r.has_write = true;
        }
    }
    if (!r.unknown_ops.empty()) r.issues.push_back("unknown_ops");
    if (!r.duplicate_ops.empty()) r.issues.push_back("duplicate_ops");
    if (!r.unknown_permissions.empty()) r.issues.push_back("unknown_permissions");
    if (r.needs_write && !r.has_write)
        r.issues.push_back("write_ops_without_write_permission");
    return r;
}
}  // namespace

FinalDomainResult capability_manifest_audit_op(const Scene&, const json& op) {
    if (!op.contains("manifest"))
        return fail("capability_manifest_audit: needs 'manifest' object");
    ManifestAudit r = audit_manifest(op["manifest"]);
    return ok({{"name", r.name},
               {"version", r.version},
               {"version_semver", r.version_ok},
               {"declared_ops", r.ops.size()},
               {"unknown_ops", r.unknown_ops},
               {"duplicate_ops", r.duplicate_ops},
               {"permissions", r.permissions},
               {"unknown_permissions", r.unknown_permissions},
               {"needs_write_permission", r.needs_write},
               {"issues", r.issues},
               {"healthy", r.issues.empty()},
               {"surface_ops", rpc::op_names().size()},
               {"model", "declared ops checked against live op surface; read/write split is a stated suffix heuristic; no storefront, nothing installed"}},
              r.issues.empty() ? "manifest healthy" : "manifest has issues");
}

FinalDomainResult capability_manifest_repair_op(const Scene&, const json& op) {
    if (!op.contains("manifest") || !op["manifest"].is_object())
        return fail("capability_manifest_repair: needs 'manifest' object");
    ManifestAudit r = audit_manifest(op["manifest"]);
    json repaired = op["manifest"];
    std::set<std::string> unknown(r.unknown_ops.begin(), r.unknown_ops.end());
    std::set<std::string> kept;
    for (auto& name : r.ops)
        if (!unknown.count(name)) kept.insert(name);
    repaired["ops"] = std::vector<std::string>(kept.begin(), kept.end());
    std::set<std::string> perms;
    const std::set<std::string> perm_vocab = {"read", "write", "export", "network"};
    for (auto& p : r.permissions)
        if (perm_vocab.count(p)) perms.insert(p);
    bool added_write = false;
    if (r.needs_write && !perms.count("write")) {
        perms.insert("write");
        added_write = true;
    }
    if (!perms.count("read")) perms.insert("read");
    repaired["permissions"] = std::vector<std::string>(perms.begin(), perms.end());
    std::string version = r.version;
    bool version_fixed = false;
    if (!version.empty() && (version[0] == 'v' || version[0] == 'V')) {
        version = version.substr(1);
        version_fixed = true;
    }
    if (r.version_ok) repaired["version"] = version;
    ManifestAudit after = audit_manifest(repaired);
    return ok({{"repaired_manifest", repaired},
               {"dropped_unknown_ops", r.unknown_ops},
               {"duplicates_removed", r.ops.size() - kept.size() - r.unknown_ops.size()},
               {"dropped_unknown_permissions", r.unknown_permissions},
               {"added_write_permission", added_write},
               {"version_normalized", version_fixed},
               {"issues_before", r.issues},
               {"issues_after", after.issues},
               {"healthy_after", after.issues.empty()}},
              "manifest repaired");
}

// ---- Spreadsheet: attribute table query ------------------------------

FinalDomainResult attribute_table_query_op(const Scene& s, const json& op) {
    std::string err;
    int node = resolve_mesh(s, op, err);
    if (node < 0) return fail("attribute_table_query: " + err);
    const Mesh& m = mesh_of(s, node);
    if (!op.contains("columns") || !op["columns"].is_array() ||
        op["columns"].empty() || op["columns"].size() > 16)
        return fail("attribute_table_query: columns must be 1..16 names");
    std::vector<std::string> columns;
    std::vector<std::vector<double>> column_values;
    for (auto& c : op["columns"]) {
        if (!c.is_string())
            return fail("attribute_table_query: column names must be strings");
        std::string name = c.get<std::string>();
        columns.push_back(name);
        std::vector<double> vals(m.positions.size());
        if (name == "x" || name == "y" || name == "z") {
            for (size_t i = 0; i < vals.size(); ++i)
                vals[i] = name == "x" ? m.positions[i].x
                          : name == "y" ? m.positions[i].y
                                        : m.positions[i].z;
        } else {
            const MeshAttribute* a = vertex_layer(m, name, 1, err);
            if (!a) return fail("attribute_table_query: " + err);
            vals = a->values;
        }
        column_values.push_back(std::move(vals));
    }
    std::string filter_column, filter_op;
    double filter_value = 0;
    bool has_filter = op.contains("filter");
    if (has_filter) {
        const json& f = op["filter"];
        if (!f.is_object() || !f.contains("column") || !f.contains("op") ||
            !f.contains("value") || !f["value"].is_number())
            return fail("attribute_table_query: filter needs {column, op, value}");
        filter_column = f["column"].is_string() ? f["column"].get<std::string>() : "";
        filter_op = f["op"].is_string() ? f["op"].get<std::string>() : "";
        filter_value = f["value"].get<double>();
        if (std::find(columns.begin(), columns.end(), filter_column) == columns.end())
            return fail("attribute_table_query: filter column '" + filter_column +
                        "' is not in columns");
        if (filter_op != ">" && filter_op != ">=" && filter_op != "<" &&
            filter_op != "<=" && filter_op != "==" && filter_op != "!=")
            return fail("attribute_table_query: filter op must be >|>=|<|<=|==|!=");
    }
    std::string sort_column;
    bool sort_desc = false;
    if (op.contains("sort")) {
        const json& so = op["sort"];
        if (!so.is_object() || !so.contains("column"))
            return fail("attribute_table_query: sort needs {column, desc}");
        sort_column = so["column"].is_string() ? so["column"].get<std::string>() : "";
        sort_desc = so.contains("desc") && so["desc"].is_boolean() &&
                    so["desc"].get<bool>();
        if (std::find(columns.begin(), columns.end(), sort_column) == columns.end())
            return fail("attribute_table_query: sort column '" + sort_column +
                        "' is not in columns");
    }
    int limit = static_cast<int>(num(op, "limit", 20));
    if (limit < 1 || limit > 1000)
        return fail("attribute_table_query: limit must be 1..1000");
    auto col_index = [&](const std::string& name) {
        return static_cast<size_t>(std::find(columns.begin(), columns.end(), name) -
                                   columns.begin());
    };
    std::vector<size_t> rows;
    for (size_t i = 0; i < m.positions.size(); ++i) {
        if (has_filter) {
            double v = column_values[col_index(filter_column)][i];
            bool pass = filter_op == ">" ? v > filter_value
                        : filter_op == ">=" ? v >= filter_value
                        : filter_op == "<" ? v < filter_value
                        : filter_op == "<=" ? v <= filter_value
                        : filter_op == "==" ? v == filter_value
                                            : v != filter_value;
            if (!pass) continue;
        }
        rows.push_back(i);
    }
    size_t matched = rows.size();
    if (!sort_column.empty()) {
        size_t ci = col_index(sort_column);
        std::sort(rows.begin(), rows.end(), [&](size_t a, size_t b) {
            double va = column_values[ci][a], vb = column_values[ci][b];
            return sort_desc ? va > vb : va < vb;
        });
    }
    json out_rows = json::array();
    for (size_t r = 0; r < std::min(rows.size(), static_cast<size_t>(limit)); ++r) {
        json row = {{"vertex", rows[r]}};
        for (size_t c = 0; c < columns.size(); ++c)
            row[columns[c]] = column_values[c][rows[r]];
        out_rows.push_back(std::move(row));
    }
    return ok({{"columns", columns},
               {"rows_total", m.positions.size()},
               {"rows_matched", matched},
               {"rows_returned", out_rows.size()},
               {"rows", out_rows}},
              "attribute table queried");
}

// ---- Composed final audit --------------------------------------------

FinalDomainResult final_domain_audit_op(const Scene& s, const json&) {
    json meshes = json::array();
    json issues = json::array();
    size_t mask_layers = 0, paint_layers = 0, stale_layers = 0;
    for (size_t ni = 0; ni < s.nodes.size(); ++ni) {
        const Node& n = s.nodes[ni];
        if (n.mesh < 0 || n.mesh >= static_cast<int>(s.meshes.size())) continue;
        const Mesh& m = s.meshes[static_cast<size_t>(n.mesh)];
        json entry = {{"node", n.name},
                      {"vertices", m.positions.size()},
                      {"faces", m.faces.size()},
                      {"layers", json::array()}};
        for (const auto& a : m.attributes) {
            bool stale = a.domain == "vertex" &&
                         a.values.size() != m.positions.size() *
                                                static_cast<size_t>(std::max(0, a.components));
            if (a.components == 1) ++mask_layers;
            if (a.components == 3) ++paint_layers;
            if (stale) {
                ++stale_layers;
                issues.push_back(n.name + ": stale layer '" + a.name + "'");
            }
            entry["layers"].push_back({{"name", a.name},
                                       {"domain", a.domain},
                                       {"components", a.components},
                                       {"source", a.source},
                                       {"stale", stale}});
        }
        meshes.push_back(std::move(entry));
    }
    return ok({{"meshes", meshes},
               {"scalar_layers", mask_layers},
               {"paint_layers", paint_layers},
               {"stale_layers", stale_layers},
               {"issues", issues},
               {"healthy", issues.empty()},
               {"surface_ops", rpc::op_names().size()},
               {"model", "final-domain layers audited across mesh nodes; script/manifest audits are stateless declared-input ops"}},
              issues.empty() ? "final domains healthy"
                             : "final domains have stale layers");
}

}  // namespace kiln
