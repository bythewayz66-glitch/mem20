#include "refine.hpp"

#include "scene.hpp"
#include "texture.hpp"

#include <algorithm>
#include <cmath>
#include <fstream>
#include <map>
#include <set>
#include <unordered_map>
#include <utility>

namespace kiln {
namespace {

using nlohmann::json;
constexpr double kPi = 3.14159265358979323846;

RefineResult fail(const std::string& m) {
    RefineResult r;
    r.ok = false;
    r.message = m;
    return r;
}
RefineResult ok(json data, const std::string& m = "") {
    RefineResult r;
    r.data = std::move(data);
    r.message = m;
    return r;
}
double num(const json& op, const char* k, double d) {
    return op.contains(k) && op[k].is_number() ? op[k].get<double>() : d;
}
std::string str(const json& op, const char* k, const std::string& d = "") {
    return op.contains(k) && op[k].is_string() ? op[k].get<std::string>() : d;
}
std::set<std::string> name_set(const json& op, const char* k) {
    std::set<std::string> out;
    if (op.contains(k) && op[k].is_array())
        for (const auto& v : op[k])
            if (v.is_string()) out.insert(v.get<std::string>());
    return out;
}
double clampd(double v, double lo, double hi) {
    return v < lo ? lo : (v > hi ? hi : v);
}
float comp(Vec3 v, int a) { return a == 0 ? v.x : (a == 1 ? v.y : v.z); }
void set_comp(Vec3& v, int a, float x) {
    if (a == 0) v.x = x;
    else if (a == 1) v.y = x;
    else v.z = x;
}
int axis_of(const std::string& s) {
    if (s == "x") return 0;
    if (s == "y") return 1;
    if (s == "z") return 2;
    return -1;
}

// One mesh node lifted into world space for measurement/editing.
struct Part {
    int node = -1;
    int mesh = -1;
    std::string name;
    Mat4 world;
    Mat4 inv;
    std::vector<Vec3> wp;                        // world positions
    std::vector<std::vector<uint32_t>> adj;      // edge adjacency
    std::vector<std::array<uint32_t, 3>> tris;   // fan triangles
    bool dirty = false;
};

bool load_parts(Scene& s, const json& op, std::vector<Part>& parts,
                std::string& err, bool honour_target = true) {
    std::string target = honour_target ? str(op, "target") : "";
    std::set<std::string> protect = name_set(op, "protect");
    bool target_found = target.empty();
    for (int i = 0; i < static_cast<int>(s.nodes.size()); ++i) {
        const Node& n = s.nodes[static_cast<size_t>(i)];
        if (n.type != NodeType::Mesh || n.mesh < 0 ||
            n.mesh >= static_cast<int>(s.meshes.size()))
            continue;
        if (!target.empty() && n.name == target) target_found = true;
        if (!target.empty() && n.name != target) continue;
        if (protect.count(n.name)) continue;
        const Mesh& m = s.meshes[static_cast<size_t>(n.mesh)];
        if (m.positions.empty() || m.faces.empty()) continue;
        Part p;
        p.node = i;
        p.mesh = n.mesh;
        p.name = n.name;
        p.world = s.world_matrix(i);
        p.inv = invert_affine(p.world);
        p.wp.reserve(m.positions.size());
        for (const Vec3& q : m.positions) p.wp.push_back(transform_point(p.world, q));
        p.adj.assign(m.positions.size(), {});
        std::set<std::pair<uint32_t, uint32_t>> edges;
        for (const Face& f : m.faces) {
            if (f.v.size() < 3) continue;
            for (size_t k = 1; k + 1 < f.v.size(); ++k) {
                uint32_t a = f.v[0], b = f.v[k], c = f.v[k + 1];
                if (a >= m.positions.size() || b >= m.positions.size() ||
                    c >= m.positions.size())
                    continue;
                p.tris.push_back({a, b, c});
            }
            for (size_t k = 0; k < f.v.size(); ++k) {
                uint32_t a = f.v[k], b = f.v[(k + 1) % f.v.size()];
                if (a >= m.positions.size() || b >= m.positions.size() || a == b)
                    continue;
                if (edges.insert({std::min(a, b), std::max(a, b)}).second) {
                    p.adj[a].push_back(b);
                    p.adj[b].push_back(a);
                }
            }
        }
        parts.push_back(std::move(p));
    }
    if (!target_found) {
        err = "target '" + target + "' is not a mesh node in the scene";
        return false;
    }
    if (parts.empty()) {
        err = target.empty() ? "no mesh parts to refine"
                             : "target '" + target + "' has no geometry";
        return false;
    }
    return true;
}

void write_back(Scene& s, Part& p) {
    if (!p.dirty) return;
    Mesh& m = s.meshes[static_cast<size_t>(p.mesh)];
    for (size_t i = 0; i < p.wp.size() && i < m.positions.size(); ++i)
        m.positions[i] = transform_point(p.inv, p.wp[i]);
    mesh_sync_render(m);
    p.dirty = false;
}
void write_all(Scene& s, std::vector<Part>& parts) {
    for (Part& p : parts) write_back(s, p);
}

std::vector<Vec3> vertex_normals(const Part& p) {
    std::vector<Vec3> n(p.wp.size(), Vec3{0, 0, 0});
    for (const auto& t : p.tris) {
        Vec3 cr = cross(p.wp[t[1]] - p.wp[t[0]], p.wp[t[2]] - p.wp[t[0]]);
        for (int k = 0; k < 3; ++k) n[t[k]] += cr;
    }
    for (Vec3& v : n) v = normalize(v);
    return n;
}

void bounds_of(const std::vector<Part>& parts, double lo[3], double hi[3]) {
    bool any = false;
    for (const Part& p : parts)
        for (const Vec3& q : p.wp) {
            const double c[3] = {q.x, q.y, q.z};
            if (!any) {
                for (int a = 0; a < 3; ++a) lo[a] = hi[a] = c[a];
                any = true;
            } else
                for (int a = 0; a < 3; ++a) {
                    lo[a] = std::min(lo[a], c[a]);
                    hi[a] = std::max(hi[a], c[a]);
                }
        }
}
double diagonal(const std::vector<Part>& parts) {
    double lo[3], hi[3];
    bounds_of(parts, lo, hi);
    double d = 0;
    for (int a = 0; a < 3; ++a) d += (hi[a] - lo[a]) * (hi[a] - lo[a]);
    return std::sqrt(d);
}

// Edges whose endpoint normals disagree by more than deg: the
// internal contour flow-break metric (lens_contour measures the
// same break in screen space; this is its geometry-space twin).
int flow_break_edges(const std::vector<Part>& parts, double deg) {
    double cos_t = std::cos(deg * kPi / 180.0);
    int breaks = 0;
    for (const Part& p : parts) {
        std::vector<Vec3> n = vertex_normals(p);
        for (size_t i = 0; i < p.adj.size(); ++i)
            for (uint32_t j : p.adj[i])
                if (j > i && dot(n[i], n[j]) < cos_t) ++breaks;
    }
    return breaks;
}

double signed_volume(const std::vector<Part>& parts) {
    double v = 0;
    for (const Part& p : parts)
        for (const auto& t : p.tris)
            v += dot(p.wp[t[0]], cross(p.wp[t[1]], p.wp[t[2]])) / 6.0;
    return v;
}

// Mean |laplacian| and its variance: lumpy surfaces have high
// variance; fairing reduces it.
void curvature_stats(const std::vector<Part>& parts, double& mean,
                     double& variance) {
    std::vector<double> vals;
    for (const Part& p : parts)
        for (size_t i = 0; i < p.wp.size(); ++i) {
            if (p.adj[i].empty()) continue;
            Vec3 avg{0, 0, 0};
            for (uint32_t j : p.adj[i]) avg += p.wp[j];
            avg = avg / static_cast<float>(p.adj[i].size());
            vals.push_back(length(avg - p.wp[i]));
        }
    mean = 0;
    variance = 0;
    if (vals.empty()) return;
    for (double v : vals) mean += v;
    mean /= static_cast<double>(vals.size());
    for (double v : vals) variance += (v - mean) * (v - mean);
    variance /= static_cast<double>(vals.size());
}

// Spatial hash over all part vertices for nearest queries.
struct Hash {
    double cell = 0.1;
    std::unordered_map<long long, std::vector<std::pair<int, uint32_t>>> map;
    static long long key(int x, int y, int z) {
        return (static_cast<long long>(x + 4096) << 42) |
               (static_cast<long long>(y + 4096) << 21) |
               static_cast<long long>(z + 4096);
    }
    void build(const std::vector<Part>& parts, double c) {
        cell = c > 1e-9 ? c : 0.1;
        for (int pi = 0; pi < static_cast<int>(parts.size()); ++pi)
            for (uint32_t i = 0; i < parts[pi].wp.size(); ++i) {
                Vec3 q = parts[pi].wp[i];
                map[key(static_cast<int>(std::floor(q.x / cell)),
                        static_cast<int>(std::floor(q.y / cell)),
                        static_cast<int>(std::floor(q.z / cell)))]
                    .push_back({pi, i});
            }
    }
    // Nearest vertex to q within radius; skip_part excludes one part.
    bool nearest(const std::vector<Part>& parts, Vec3 q, double radius,
                 int skip_part, int& out_part, uint32_t& out_idx,
                 double& out_dist) const {
        int cx = static_cast<int>(std::floor(q.x / cell));
        int cy = static_cast<int>(std::floor(q.y / cell));
        int cz = static_cast<int>(std::floor(q.z / cell));
        int span = static_cast<int>(std::ceil(radius / cell));
        bool found = false;
        out_dist = radius;
        for (int x = cx - span; x <= cx + span; ++x)
            for (int y = cy - span; y <= cy + span; ++y)
                for (int z = cz - span; z <= cz + span; ++z) {
                    auto it = map.find(key(x, y, z));
                    if (it == map.end()) continue;
                    for (const auto& cand : it->second) {
                        if (cand.first == skip_part) continue;
                        double d = length(parts[cand.first].wp[cand.second] - q);
                        if (d <= out_dist) {
                            out_dist = d;
                            out_part = cand.first;
                            out_idx = cand.second;
                            found = true;
                        }
                    }
                }
        return found;
    }
};


// Point-in-mesh parity test (ray +X). Seam pairs only count
// vertices outside the other part: buried interior vertices have
// opposing normals by construction and are not a visible seam.
bool point_inside(const Part& p, Vec3 q) {
    int crossings = 0;
    for (const auto& t : p.tris) {
        Vec3 a = p.wp[t[0]], b = p.wp[t[1]], c = p.wp[t[2]];
        // Moller-Trumbore, ray direction (1,0,0).
        Vec3 e1 = b - a, e2 = c - a;
        Vec3 pv{0, -e2.z, e2.y};
        double det = dot(e1, pv);
        if (std::abs(det) < 1e-14) continue;
        double inv = 1.0 / det;
        Vec3 tv = q - a;
        double u = dot(tv, pv) * inv;
        if (u < 0 || u > 1) continue;
        Vec3 qv = cross(tv, e1);
        double v = qv.x * inv;
        if (v < 0 || u + v > 1) continue;
        double dist = dot(e2, qv) * inv;
        if (dist > 1e-9) ++crossings;
    }
    return crossings % 2 == 1;
}

struct SeamStats {
    int pairs = 0;
    double mean_angle_deg = 0;
    std::map<std::pair<std::string, std::string>, int> by_pair;
};

SeamStats seam_stats(const std::vector<Part>& parts, double radius) {
    SeamStats st;
    if (parts.size() < 2) return st;
    Hash h;
    h.build(parts, radius);
    std::vector<std::vector<Vec3>> normals;
    for (const Part& p : parts) normals.push_back(vertex_normals(p));
    double angle_sum = 0;
    for (int pi = 0; pi < static_cast<int>(parts.size()); ++pi)
        for (uint32_t i = 0; i < parts[pi].wp.size(); ++i) {
            int op = -1;
            uint32_t oi = 0;
            double d = 0;
            if (!h.nearest(parts, parts[pi].wp[i], radius, pi, op, oi, d))
                continue;
            if (point_inside(parts[static_cast<size_t>(op)], parts[pi].wp[i]))
                continue;  // buried, not a visible seam
            double c = clampd(dot(normals[pi][i], normals[op][oi]), -1, 1);
            angle_sum += std::acos(c) * 180.0 / kPi;
            ++st.pairs;
            auto key = std::minmax(parts[pi].name, parts[op].name);
            ++st.by_pair[{key.first, key.second}];
        }
    if (st.pairs) st.mean_angle_deg = angle_sum / st.pairs;
    return st;
}

bool check_iters_strength(const json& op, const char* name, int& iters,
                          double& strength, std::string& err) {
    iters = static_cast<int>(num(op, "iterations", 10));
    strength = num(op, "strength", 0.5);
    if (iters < 1 || iters > 200) {
        err = std::string(name) + ": iterations must be 1..200";
        return false;
    }
    if (strength <= 0 || strength > 1) {
        err = std::string(name) + ": strength must be in (0,1]";
        return false;
    }
    return true;
}

json seam_json(const SeamStats& st) {
    json pairs = json::array();
    for (const auto& kv : st.by_pair)
        pairs.push_back({{"parts", {kv.first.first, kv.first.second}},
                         {"seam_vertices", kv.second}});
    return {{"seam_pairs", st.pairs},
            {"seam_visibility_deg", st.mean_angle_deg},
            {"by_part_pair", pairs},
            {"formula",
             "mean angle between vertex normals of nearest cross-part "
             "vertex pairs within radius; 0 = invisible seam"}};
}

}  // namespace

RefineResult refine_seam_report_op(Scene& s, const json& op) {
    std::vector<Part> parts;
    std::string err;
    if (!load_parts(s, op, parts, err, false))
        return fail("refine_seam_report: " + err);
    if (parts.size() < 2)
        return fail("refine_seam_report: only one mesh part — no "
                    "part-boundary seam exists to measure");
    double radius = num(op, "radius", diagonal(parts) * 0.05);
    if (radius <= 0) return fail("refine_seam_report: radius must be > 0");
    SeamStats st = seam_stats(parts, radius);
    json d = seam_json(st);
    d["radius"] = radius;
    d["parts"] = static_cast<int>(parts.size());
    d["flow_break_edges"] = flow_break_edges(parts, num(op, "flow_break_deg", 35));
    return ok(d, "seam census measured");
}

RefineResult refine_seam_blend_op(Scene& s, const json& op) {
    std::vector<Part> parts;
    std::string err;
    if (!load_parts(s, op, parts, err, false))
        return fail("refine_seam_blend: " + err);
    if (parts.size() < 2)
        return fail("refine_seam_blend: only one mesh part — nothing "
                    "to blend across");
    int iters;
    double strength;
    if (!check_iters_strength(op, "refine_seam_blend", iters, strength, err))
        return fail(err);
    double radius = num(op, "radius", diagonal(parts) * 0.05);
    if (radius <= 0) return fail("refine_seam_blend: radius must be > 0");
    SeamStats before = seam_stats(parts, radius);
    if (before.pairs == 0)
        return fail("refine_seam_blend: no cross-part vertex pairs "
                    "within radius — parts do not touch; increase "
                    "radius or move parts together first");
    int moved = 0;
    for (int it = 0; it < iters; ++it) {
        Hash h;
        h.build(parts, radius);
        std::vector<std::vector<Vec3>> next(parts.size());
        for (size_t pi = 0; pi < parts.size(); ++pi) next[pi] = parts[pi].wp;
        for (int pi = 0; pi < static_cast<int>(parts.size()); ++pi) {
            Part& p = parts[static_cast<size_t>(pi)];
            for (uint32_t i = 0; i < p.wp.size(); ++i) {
                int opi = -1;
                uint32_t oi = 0;
                double d = 0;
                if (!h.nearest(parts, p.wp[i], radius, pi, opi, oi, d))
                    continue;
                if (point_inside(parts[static_cast<size_t>(opi)], p.wp[i]))
                    continue;
                // Fair toward the average of same-part neighbours and
                // the nearest cross-part vertex: the boundary stops
                // being a cliff in position and normal.
                Vec3 avg = parts[static_cast<size_t>(opi)].wp[oi];
                double w = 1.0;
                for (uint32_t j : p.adj[i]) {
                    avg += p.wp[j];
                    w += 1.0;
                }
                avg = avg / static_cast<float>(w);
                double falloff = 1.0 - d / radius;
                Vec3 delta = (avg - p.wp[i]) *
                             static_cast<float>(strength * (0.35 + 0.65 * falloff));
                next[static_cast<size_t>(pi)][i] = p.wp[i] + delta;
                if (it == 0 && length(delta) > 1e-9) ++moved;
            }
        }
        for (size_t pi = 0; pi < parts.size(); ++pi) {
            parts[pi].wp = next[pi];
            parts[pi].dirty = true;
        }
    }
    SeamStats after = seam_stats(parts, radius);
    write_all(s, parts);
    json d = {{"before", seam_json(before)},
              {"after", seam_json(after)},
              {"radius", radius},
              {"iterations", iters},
              {"strength", strength},
              {"seam_vertices_moved", moved}};
    return ok(d, "seam blended across part boundaries");
}

RefineResult refine_contour_smooth_op(Scene& s, const json& op) {
    std::vector<Part> parts;
    std::string err;
    if (!load_parts(s, op, parts, err))
        return fail("refine_contour_smooth: " + err);
    int iters;
    double strength;
    if (!check_iters_strength(op, "refine_contour_smooth", iters, strength, err))
        return fail(err);
    double deg = num(op, "flow_break_deg", 35);
    int breaks_before = flow_break_edges(parts, deg);
    double vol_before = signed_volume(parts);
    double lo0[3], hi0[3];
    bounds_of(parts, lo0, hi0);
    for (int it = 0; it < iters; ++it)
        for (Part& p : parts) {
            std::vector<Vec3> n = vertex_normals(p);
            std::vector<Vec3> next = p.wp;
            for (size_t i = 0; i < p.wp.size(); ++i) {
                if (p.adj[i].empty()) continue;
                Vec3 avg{0, 0, 0};
                for (uint32_t j : p.adj[i]) avg += p.wp[j];
                avg = avg / static_cast<float>(p.adj[i].size());
                Vec3 lap = avg - p.wp[i];
                // Tangent-plane component only: contour flow evens
                // out without pulling the silhouette inward.
                Vec3 tangent = lap - n[i] * dot(lap, n[i]);
                next[i] = p.wp[i] + tangent * static_cast<float>(strength);
            }
            p.wp = next;
            p.dirty = true;
        }
    int breaks_after = flow_break_edges(parts, deg);
    double vol_after = signed_volume(parts);
    double lo1[3], hi1[3];
    bounds_of(parts, lo1, hi1);
    double extent_delta = 0;
    for (int a = 0; a < 3; ++a)
        extent_delta = std::max(extent_delta,
                                std::abs((hi1[a] - lo1[a]) - (hi0[a] - lo0[a])));
    write_all(s, parts);
    return ok({{"flow_break_edges_before", breaks_before},
               {"flow_break_edges_after", breaks_after},
               {"flow_break_deg", deg},
               {"volume_before", vol_before},
               {"volume_after", vol_after},
               {"max_extent_delta", extent_delta},
               {"iterations", iters},
               {"strength", strength},
               {"formula",
                "tangent-plane Laplacian smoothing; flow-break edges = "
                "edges whose endpoint normals differ by > flow_break_deg "
                "(geometry-space twin of lens_contour)"}},
              "contour flow smoothed, silhouette preserved");
}

RefineResult refine_proportions_op(Scene& s, const json& op) {
    std::string target = str(op, "target");
    if (target.empty())
        return fail("refine_proportions: 'target' part name is required");
    json obs = op.contains("observations") && op["observations"].is_object()
                   ? op["observations"]
                   : (op.contains("ratios") && op["ratios"].is_object()
                          ? op["ratios"]
                          : json::object());
    if (obs.empty())
        return fail("refine_proportions: 'observations' ratios required, "
                    "e.g. {\"y/x\": 0.8} (ref_brief / beauty observations shape)");
    double step = num(op, "step", 0.5);
    if (step <= 0 || step > 1)
        return fail("refine_proportions: step must be in (0,1] — bounded "
                    "correction, never a jump");
    int ni = s.find_node(target);
    if (ni < 0 || s.nodes[static_cast<size_t>(ni)].type != NodeType::Mesh)
        return fail("refine_proportions: target '" + target +
                    "' is not a mesh node");
    auto extents = [&]() {
        std::vector<Part> parts;
        std::string e;
        json q = {{"target", target}};
        if (!load_parts(s, q, parts, e)) return std::array<double, 3>{0, 0, 0};
        double lo[3], hi[3];
        bounds_of(parts, lo, hi);
        return std::array<double, 3>{hi[0] - lo[0], hi[1] - lo[1], hi[2] - lo[2]};
    };
    std::array<double, 3> before = extents();
    json report = json::array();
    double err_before = 0, err_after = 0;
    int applied = 0;
    for (auto it = obs.begin(); it != obs.end(); ++it) {
        std::string key = it.key();
        if (!it.value().is_number() || key.size() != 3 || key[1] != '/') {
            report.push_back({{"ratio", key}, {"skipped", "not an axis ratio"}});
            continue;
        }
        int a = axis_of(key.substr(0, 1));
        int b = axis_of(key.substr(2, 1));
        double want = it.value().get<double>();
        if (a < 0 || b < 0 || a == b || want <= 0 || before[b] <= 1e-12) {
            report.push_back({{"ratio", key}, {"skipped", "invalid ratio"}});
            continue;
        }
        double have = before[a] / before[b];
        double factor = std::pow(want / have, step);
        factor = clampd(factor, 0.5, 2.0);
        Node& node = s.nodes[static_cast<size_t>(ni)];
        set_comp(node.scale, a,
                 static_cast<float>(comp(node.scale, a) * factor));
        ++applied;
        err_before += std::abs(have - want) / want;
        report.push_back({{"ratio", key},
                          {"wanted", want},
                          {"before", have},
                          {"scale_factor_applied", factor}});
    }
    if (applied == 0)
        return fail("refine_proportions: no valid axis ratios in observations");
    std::array<double, 3> after = extents();
    for (auto& row : report) {
        if (!row.contains("wanted")) continue;
        std::string key = row["ratio"].get<std::string>();
        int a = axis_of(key.substr(0, 1));
        int b = axis_of(key.substr(2, 1));
        double have = after[b] > 1e-12 ? after[a] / after[b] : 0;
        row["after"] = have;
        err_after += std::abs(have - row["wanted"].get<double>()) /
                     row["wanted"].get<double>();
    }
    return ok({{"target", target},
               {"ratios", report},
               {"mean_ratio_error_before", err_before / applied},
               {"mean_ratio_error_after", err_after / applied},
               {"extents_before", {before[0], before[1], before[2]}},
               {"extents_after", {after[0], after[1], after[2]}},
               {"step", step}},
              "proportions nudged toward observations");
}

RefineResult refine_symmetry_op(Scene& s, const json& op) {
    std::vector<Part> parts;
    std::string err;
    if (!load_parts(s, op, parts, err, false))
        return fail("refine_symmetry: " + err);
    int axis = axis_of(str(op, "axis", "x"));
    if (axis < 0) return fail("refine_symmetry: axis must be x, y or z");
    std::string mode = str(op, "mode", "correct");
    if (mode != "measure" && mode != "correct")
        return fail("refine_symmetry: mode must be measure or correct");
    double strength = num(op, "strength", 0.5);
    if (strength <= 0 || strength > 1)
        return fail("refine_symmetry: strength must be in (0,1]");
    double lo[3], hi[3];
    bounds_of(parts, lo, hi);
    double plane = num(op, "plane", (lo[axis] + hi[axis]) / 2);
    double tol = num(op, "tolerance", diagonal(parts) * 0.25);
    if (tol <= 0) return fail("refine_symmetry: tolerance must be > 0");

    auto measure = [&](double& mean_dev, double& max_dev, int& matched,
                       int& unmatched) {
        Hash h;
        h.build(parts, tol);
        double sum = 0;
        max_dev = 0;
        matched = 0;
        unmatched = 0;
        for (int pi = 0; pi < static_cast<int>(parts.size()); ++pi)
            for (uint32_t i = 0; i < parts[pi].wp.size(); ++i) {
                Vec3 q = parts[pi].wp[i];
                Vec3 mirror = q;
                set_comp(mirror, axis,
                         static_cast<float>(2 * plane - comp(q, axis)));
                int opi = -1;
                uint32_t oi = 0;
                double d = 0;
                if (!h.nearest(parts, mirror, tol, -1, opi, oi, d)) {
                    ++unmatched;
                    continue;
                }
                sum += d;
                max_dev = std::max(max_dev, d);
                ++matched;
            }
        mean_dev = matched ? sum / matched : 0;
    };
    double mean0, max0, mean1, max1;
    int matched0, unmatched0, matched1, unmatched1;
    measure(mean0, max0, matched0, unmatched0);
    int moved = 0;
    if (mode == "correct") {
        Hash h;
        h.build(parts, tol);
        std::vector<std::vector<Vec3>> next(parts.size());
        for (size_t pi = 0; pi < parts.size(); ++pi) next[pi] = parts[pi].wp;
        for (int pi = 0; pi < static_cast<int>(parts.size()); ++pi)
            for (uint32_t i = 0; i < parts[pi].wp.size(); ++i) {
                Vec3 q = parts[pi].wp[i];
                Vec3 mirror = q;
                set_comp(mirror, axis,
                         static_cast<float>(2 * plane - comp(q, axis)));
                int opi = -1;
                uint32_t oi = 0;
                double d = 0;
                if (!h.nearest(parts, mirror, tol, -1, opi, oi, d)) continue;
                if (opi == pi && oi == i) continue;  // on the plane
                Vec3 counterpart = parts[static_cast<size_t>(opi)].wp[oi];
                Vec3 ideal = counterpart;
                set_comp(ideal, axis,
                         static_cast<float>(2 * plane - comp(counterpart, axis)));
                Vec3 delta = (ideal - q) * static_cast<float>(strength * 0.5);
                next[static_cast<size_t>(pi)][i] = q + delta;
                if (length(delta) > 1e-9) ++moved;
            }
        for (size_t pi = 0; pi < parts.size(); ++pi) {
            parts[pi].wp = next[pi];
            parts[pi].dirty = true;
        }
        write_all(s, parts);
    }
    measure(mean1, max1, matched1, unmatched1);
    return ok({{"axis", str(op, "axis", "x")},
               {"plane", plane},
               {"mode", mode},
               {"mean_mirror_deviation_before", mean0},
               {"max_mirror_deviation_before", max0},
               {"mean_mirror_deviation_after", mean1},
               {"max_mirror_deviation_after", max1},
               {"matched_vertices", matched1},
               {"unmatched_vertices", unmatched1},
               {"vertices_moved", moved},
               {"protected", name_set(op, "protect").size()},
               {"formula",
                "distance from each vertex's mirror position to the "
                "nearest actual vertex; correction moves halfway "
                "(x strength) toward the counterpart's mirror"}},
              mode == "correct" ? "symmetry corrected toward mirror"
                                : "symmetry measured");
}

RefineResult refine_fair_op(Scene& s, const json& op) {
    std::vector<Part> parts;
    std::string err;
    if (!load_parts(s, op, parts, err))
        return fail("refine_fair: " + err);
    int iters = static_cast<int>(num(op, "iterations", 10));
    if (iters < 1 || iters > 200)
        return fail("refine_fair: iterations must be 1..200");
    double lambda = num(op, "lambda", 0.5);
    double mu = num(op, "mu", -0.53);
    if (lambda <= 0 || lambda > 1 || mu >= 0 || mu < -1)
        return fail("refine_fair: Taubin lambda in (0,1], mu in [-1,0)");
    bool preserve = !(op.contains("preserve_volume") &&
                      op["preserve_volume"].is_boolean() &&
                      !op["preserve_volume"].get<bool>());
    double mean0, var0, mean1, var1;
    curvature_stats(parts, mean0, var0);
    double vol0 = signed_volume(parts);
    for (int it = 0; it < iters; ++it)
        for (double step : {lambda, mu})
            for (Part& p : parts) {
                std::vector<Vec3> next = p.wp;
                for (size_t i = 0; i < p.wp.size(); ++i) {
                    if (p.adj[i].empty()) continue;
                    Vec3 avg{0, 0, 0};
                    for (uint32_t j : p.adj[i]) avg += p.wp[j];
                    avg = avg / static_cast<float>(p.adj[i].size());
                    next[i] = p.wp[i] + (avg - p.wp[i]) *
                                             static_cast<float>(step);
                }
                p.wp = next;
                p.dirty = true;
            }
    double vol1 = signed_volume(parts);
    double rescale = 1.0;
    if (preserve && std::abs(vol0) > 1e-12 && std::abs(vol1) > 1e-12 &&
        (vol0 > 0) == (vol1 > 0)) {
        rescale = std::cbrt(std::abs(vol0 / vol1));
        // Rescale about the shared centroid so fairing does not
        // shrink the sculpt.
        Vec3 cen{0, 0, 0};
        size_t count = 0;
        for (const Part& p : parts)
            for (const Vec3& q : p.wp) {
                cen += q;
                ++count;
            }
        if (count) cen = cen / static_cast<float>(count);
        for (Part& p : parts)
            for (Vec3& q : p.wp)
                q = cen + (q - cen) * static_cast<float>(rescale);
        vol1 = signed_volume(parts);
    }
    curvature_stats(parts, mean1, var1);
    write_all(s, parts);
    return ok({{"curvature_mean_before", mean0},
               {"curvature_mean_after", mean1},
               {"curvature_variance_before", var0},
               {"curvature_variance_after", var1},
               {"volume_before", vol0},
               {"volume_after", vol1},
               {"volume_rescale", rescale},
               {"iterations", iters},
               {"lambda", lambda},
               {"mu", mu},
               {"formula",
                "Taubin lambda/mu fairing; curvature = |laplacian| per "
                "vertex; volume by divergence theorem"}},
              "surface faired");
}

RefineResult refine_silhouette_op(Scene& s, const json& op) {
    std::string ref_path = str(op, "reference");
    if (ref_path.empty())
        return fail("refine_silhouette: 'reference' PNG path is required "
                    "(no reference, no push/pull — named refusal)");
    std::ifstream f(ref_path, std::ios::binary);
    if (!f) return fail("refine_silhouette: cannot open reference '" + ref_path + "'");
    std::vector<uint8_t> bytes((std::istreambuf_iterator<char>(f)),
                               std::istreambuf_iterator<char>());
    int rw = 0, rh = 0;
    std::vector<uint8_t> rgba;
    std::string derr;
    if (!decode_png_rgba(bytes, rw, rh, rgba, derr))
        return fail("refine_silhouette: reference decode failed: " + derr);
    std::vector<Part> parts;
    std::string err;
    if (!load_parts(s, op, parts, err, false))
        return fail("refine_silhouette: " + err);
    int view = axis_of(str(op, "view_axis", "z"));
    if (view < 0) return fail("refine_silhouette: view_axis must be x, y or z");
    int ua = view == 2 ? 0 : (view == 0 ? 2 : 0);
    int va = view == 1 ? 2 : 1;
    int res = static_cast<int>(num(op, "resolution", 128));
    if (res < 16 || res > 512)
        return fail("refine_silhouette: resolution must be 16..512");
    double step = num(op, "step", 0.25);
    if (step <= 0 || step > 1)
        return fail("refine_silhouette: step must be in (0,1]");
    double thresh = num(op, "segment_threshold", 0.08);

    double lo[3], hi[3];
    bounds_of(parts, lo, hi);
    double pad_u = (hi[ua] - lo[ua]) * 0.05 + 1e-9;
    double pad_v = (hi[va] - lo[va]) * 0.05 + 1e-9;
    double ulo = lo[ua] - pad_u, uhi = hi[ua] + pad_u;
    double vlo = lo[va] - pad_v, vhi = hi[va] + pad_v;

    auto model_mask = [&]() {
        std::vector<uint8_t> mask(static_cast<size_t>(res) * res, 0);
        auto px = [&](double u) {
            return static_cast<int>((u - ulo) / (uhi - ulo) * res);
        };
        auto py = [&](double v) {
            return static_cast<int>((vhi - v) / (vhi - vlo) * res);
        };
        for (const Part& p : parts)
            for (const auto& t : p.tris) {
                double us[3], vs[3];
                for (int k = 0; k < 3; ++k) {
                    us[k] = comp(p.wp[t[k]], ua);
                    vs[k] = comp(p.wp[t[k]], va);
                }
                int x0 = std::max(0, px(*std::min_element(us, us + 3)));
                int x1 = std::min(res - 1, px(*std::max_element(us, us + 3)));
                int y0 = std::max(0, py(*std::max_element(vs, vs + 3)));
                int y1 = std::min(res - 1, py(*std::min_element(vs, vs + 3)));
                double den = (vs[1] - vs[2]) * (us[0] - us[2]) +
                             (us[2] - us[1]) * (vs[0] - vs[2]);
                if (std::abs(den) < 1e-18) continue;
                for (int y = y0; y <= y1; ++y)
                    for (int x = x0; x <= x1; ++x) {
                        double u = ulo + (x + 0.5) / res * (uhi - ulo);
                        double v = vhi - (y + 0.5) / res * (vhi - vlo);
                        double a = ((vs[1] - vs[2]) * (u - us[2]) +
                                    (us[2] - us[1]) * (v - vs[2])) / den;
                        double b = ((vs[2] - vs[0]) * (u - us[2]) +
                                    (us[0] - us[2]) * (v - vs[2])) / den;
                        double c = 1 - a - b;
                        if (a >= -1e-9 && b >= -1e-9 && c >= -1e-9)
                            mask[static_cast<size_t>(y) * res + x] = 1;
                    }
            }
        return mask;
    };
    std::vector<uint8_t> ref_mask(static_cast<size_t>(res) * res, 0);
    for (int y = 0; y < res; ++y)
        for (int x = 0; x < res; ++x) {
            int rx = x * rw / res, ry = y * rh / res;
            size_t ri = (static_cast<size_t>(ry) * rw + rx) * 4;
            double dr = std::abs(rgba[ri] - rgba[0]) / 255.0;
            double dg = std::abs(rgba[ri + 1] - rgba[1]) / 255.0;
            double db = std::abs(rgba[ri + 2] - rgba[2]) / 255.0;
            ref_mask[static_cast<size_t>(y) * res + x] =
                (dr + dg + db) / 3 > thresh ? 1 : 0;
        }
    auto iou = [&](const std::vector<uint8_t>& m) {
        long inter = 0, uni = 0;
        for (size_t i = 0; i < m.size(); ++i) {
            if (m[i] && ref_mask[i]) ++inter;
            if (m[i] || ref_mask[i]) ++uni;
        }
        return uni ? static_cast<double>(inter) / uni : 0.0;
    };
    std::vector<uint8_t> mask0 = model_mask();
    double iou0 = iou(mask0);
    // Silhouette centroid in plane coordinates (model mask).
    double cu = 0, cv = 0;
    long cnt = 0;
    for (int y = 0; y < res; ++y)
        for (int x = 0; x < res; ++x)
            if (mask0[static_cast<size_t>(y) * res + x]) {
                cu += ulo + (x + 0.5) / res * (uhi - ulo);
                cv += vhi - (y + 0.5) / res * (vhi - vlo);
                ++cnt;
            }
    if (cnt == 0)
        return fail("refine_silhouette: model silhouette is empty in this view");
    cu /= cnt;
    cv /= cnt;
    double cell_u = (uhi - ulo) / res;
    double cell_v = (vhi - vlo) / res;
    int moved = 0;
    for (Part& p : parts) {
        std::vector<Vec3> next = p.wp;
        for (size_t i = 0; i < p.wp.size(); ++i) {
            double u = comp(p.wp[i], ua), v = comp(p.wp[i], va);
            int x = static_cast<int>((u - ulo) / (uhi - ulo) * res);
            int y = static_cast<int>((vhi - v) / (vhi - vlo) * res);
            if (x < 0 || x >= res || y < 0 || y >= res) continue;
            size_t idx = static_cast<size_t>(y) * res + x;
            bool only_model = mask0[idx] && !ref_mask[idx];
            bool near_only_ref = false;
            for (int dy = -2; dy <= 2 && !near_only_ref; ++dy)
                for (int dx = -2; dx <= 2; ++dx) {
                    int nx = x + dx, ny = y + dy;
                    if (nx < 0 || nx >= res || ny < 0 || ny >= res) continue;
                    size_t ni = static_cast<size_t>(ny) * res + nx;
                    if (ref_mask[ni] && !mask0[ni]) near_only_ref = true;
                }
            if (!only_model && !near_only_ref) continue;
            double du = u - cu, dv = v - cv;
            double len = std::sqrt(du * du + dv * dv);
            if (len < 1e-12) continue;
            double dir = only_model ? -1.0 : 1.0;
            double mag = step * std::min(cell_u, cell_v) * 2;
            set_comp(next[i], ua,
                     static_cast<float>(u + dir * mag * du / len));
            set_comp(next[i], va,
                     static_cast<float>(v + dir * mag * dv / len));
            ++moved;
        }
        p.wp = next;
        p.dirty = true;
    }
    double iou1 = iou(model_mask());
    write_all(s, parts);
    return ok({{"reference", ref_path},
               {"view_axis", str(op, "view_axis", "z")},
               {"resolution", res},
               {"silhouette_iou_before", iou0},
               {"silhouette_iou_after", iou1},
               {"vertices_moved", moved},
               {"step", step},
               {"formula",
                "orthographic model mask (fixed mapping from before-"
                "bounds) vs reference segmented against corner colour; "
                "only-model vertices pull toward centroid, vertices "
                "near only-reference push outward, bounded by step"}},
              "silhouette pushed/pulled toward reference");
}

RefineResult refine_pass_op(Scene& s, const json& op) {
    int rounds = static_cast<int>(num(op, "rounds", 1));
    if (rounds < 1 || rounds > 20)
        return fail("refine_pass: rounds must be 1..20");
    json steps = json::array();
    auto run = [&](const char* name, RefineResult (*fn)(Scene&, const json&),
                   json sub) -> bool {
        sub["op"] = name;
        RefineResult r = fn(s, sub);
        json row = {{"op", name}, {"ok", r.ok}};
        if (r.ok) row["data"] = r.data;
        else row["refusal"] = r.message;
        steps.push_back(row);
        return r.ok;
    };
    // Composite before-metrics.
    std::vector<Part> parts;
    std::string err;
    if (!load_parts(s, op, parts, err, false))
        return fail("refine_pass: " + err);
    double radius = num(op, "radius", diagonal(parts) * 0.05);
    json before = {{"seam_visibility_deg", seam_stats(parts, radius).mean_angle_deg},
                   {"flow_break_edges", flow_break_edges(parts, 35)},
                   {"volume", signed_volume(parts)}};
    double mean0, var0;
    curvature_stats(parts, mean0, var0);
    before["curvature_variance"] = var0;

    for (int round = 0; round < rounds; ++round) {
        json seam = {{"iterations", static_cast<int>(num(op, "seam_iterations", 8))},
                     {"strength", num(op, "strength", 0.5)},
                     {"radius", radius}};
        if (op.contains("protect")) seam["protect"] = op["protect"];
        run("refine_seam_blend", refine_seam_blend_op, seam);
        if (op.contains("symmetry_axis")) {
            json sym = {{"axis", op["symmetry_axis"]},
                        {"mode", "correct"},
                        {"strength", num(op, "strength", 0.5)}};
            if (op.contains("protect")) sym["protect"] = op["protect"];
            run("refine_symmetry", refine_symmetry_op, sym);
        }
        // Contour + fair run last among geometry steps: they heal
        // the lumps seam/symmetry work leaves behind.
        json contour = {{"iterations", static_cast<int>(num(op, "contour_iterations", 10))},
                        {"strength", num(op, "strength", 0.5)}};
        run("refine_contour_smooth", refine_contour_smooth_op, contour);
        json fair = {{"iterations", static_cast<int>(num(op, "fair_iterations", 12))}};
        run("refine_fair", refine_fair_op, fair);
        if (op.contains("observations") && op.contains("target")) {
            json prop = {{"target", op["target"]},
                         {"observations", op["observations"]},
                         {"step", num(op, "proportion_step", 0.5)}};
            run("refine_proportions", refine_proportions_op, prop);
        }
        if (op.contains("reference")) {
            json sil = {{"reference", op["reference"]},
                        {"step", num(op, "silhouette_step", 0.25)}};
            if (op.contains("view_axis")) sil["view_axis"] = op["view_axis"];
            run("refine_silhouette", refine_silhouette_op, sil);
        }
    }
    std::vector<Part> after_parts;
    if (!load_parts(s, op, after_parts, err, false))
        return fail("refine_pass: " + err);
    double mean1, var1;
    curvature_stats(after_parts, mean1, var1);
    json after = {{"seam_visibility_deg",
                   seam_stats(after_parts, radius).mean_angle_deg},
                  {"flow_break_edges", flow_break_edges(after_parts, 35)},
                  {"volume", signed_volume(after_parts)},
                  {"curvature_variance", var1}};
    return ok({{"rounds", rounds},
               {"before", before},
               {"after", after},
               {"steps", steps},
               {"formula",
                "seam blend -> symmetry -> contour smooth -> fair -> "
                "proportions -> silhouette per round; each step "
                "bounded and measured; refusals recorded, not hidden"}},
              "refinement pass complete");
}

}  // namespace kiln
