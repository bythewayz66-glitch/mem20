// Family G — Novel geometry intelligence (P13 slice 7, v3.0).
//
// See geo.hpp for the limits of what this is and is not. Every op
// measures the live scene; thresholds are named defaults the caller
// can override, never hidden constants.

#include "geo.hpp"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <fstream>
#include <map>
#include <set>
#include <tuple>

#include "../core/math.hpp"
#include "retopo.hpp"
#include "scene.hpp"
#include "texture.hpp"
#include "unwrap.hpp"

namespace kiln {
namespace {

// ---------------------------------------------------------------------------
// Small helpers
// ---------------------------------------------------------------------------

double clamp01(double v) { return v < 0.0 ? 0.0 : (v > 1.0 ? 1.0 : v); }

bool json_bool(const nlohmann::json& j, const char* key, bool def = false) {
    return j.contains(key) && j[key].is_boolean() ? j[key].get<bool>() : def;
}

std::string json_str(const nlohmann::json& j, const char* key, const std::string& def = "") {
    return j.contains(key) && j[key].is_string() ? j[key].get<std::string>() : def;
}

double json_num(const nlohmann::json& j, const char* key, double def) {
    return j.contains(key) && j[key].is_number() ? j[key].get<double>() : def;
}

long long json_int(const nlohmann::json& j, const char* key, long long def) {
    return j.contains(key) && j[key].is_number_integer() ? j[key].get<long long>() : def;
}

GeoResult ok_result(const std::string& message, nlohmann::json data) {
    GeoResult r;
    r.ok = true;
    r.message = message;
    r.data = std::move(data);
    return r;
}

GeoResult fail_result(const std::string& message) {
    GeoResult r;
    r.ok = false;
    r.message = message;
    return r;
}

/// Indices of mesh nodes, in scene order.
std::vector<int> mesh_nodes(const Scene& s) {
    std::vector<int> out;
    for (int i = 0; i < static_cast<int>(s.nodes.size()); ++i) {
        const Node& n = s.nodes[i];
        if (n.type == NodeType::Mesh && n.mesh >= 0 &&
            n.mesh < static_cast<int>(s.meshes.size()))
            out.push_back(i);
    }
    return out;
}

std::string mesh_label(const Scene& s, int ni) { return s.nodes[ni].name; }

/// Resolve an optional "mesh" filter: node name, mesh name, or node
/// index. Empty filter matches every mesh node. Returns false with a
/// message when the filter names nothing.
bool resolve_mesh_filter(const Scene& s, const nlohmann::json& op,
                         std::vector<int>& out, std::string& err) {
    std::vector<int> all = mesh_nodes(s);
    if (!op.contains("mesh") || op["mesh"].is_null()) {
        out = all;
        return true;
    }
    if (op["mesh"].is_number_integer()) {
        int idx = op["mesh"].get<int>();
        if (idx < 0 || idx >= static_cast<int>(s.nodes.size()) ||
            s.nodes[idx].type != NodeType::Mesh || s.nodes[idx].mesh < 0) {
            err = "no mesh node at index " + std::to_string(idx);
            return false;
        }
        out = {idx};
        return true;
    }
    if (op["mesh"].is_string()) {
        std::string name = op["mesh"].get<std::string>();
        for (int ni : all) {
            if (s.nodes[ni].name == name || s.meshes[s.nodes[ni].mesh].name == name) {
                out = {ni};
                return true;
            }
        }
        err = "no mesh named '" + name + "'";
        return false;
    }
    err = "mesh must be a node name, a mesh name, or a node index";
    return false;
}

/// Resolve one named mesh ("a" / "b" style parameter) to a node index.
bool resolve_one_mesh(const Scene& s, const nlohmann::json& op, const char* key,
                      int& out, std::string& err) {
    if (!op.contains(key)) {
        err = std::string("needs '") + key + "' (a node name, mesh name, or node index)";
        return false;
    }
    nlohmann::json sub = {{"mesh", op[key]}};
    std::vector<int> nodes;
    if (!resolve_mesh_filter(s, sub, nodes, err)) return false;
    if (nodes.size() != 1) {
        err = std::string("'") + key + "' must name exactly one mesh";
        return false;
    }
    out = nodes[0];
    return true;
}

/// World-space positions of one mesh node.
std::vector<Vec3> world_positions(const Scene& s, int node_index) {
    const Node& n = s.nodes[node_index];
    const Mesh& m = s.meshes[n.mesh];
    Mat4 w = s.world_matrix(node_index);
    std::vector<Vec3> out;
    out.reserve(m.positions.size());
    for (const Vec3& p : m.positions) out.push_back(transform_point(w, p));
    return out;
}

void bounds_of(const std::vector<Vec3>& pts, double lo[3], double hi[3]) {
    lo[0] = lo[1] = lo[2] = 1e30;
    hi[0] = hi[1] = hi[2] = -1e30;
    for (const Vec3& p : pts) {
        lo[0] = std::min(lo[0], static_cast<double>(p.x));
        lo[1] = std::min(lo[1], static_cast<double>(p.y));
        lo[2] = std::min(lo[2], static_cast<double>(p.z));
        hi[0] = std::max(hi[0], static_cast<double>(p.x));
        hi[1] = std::max(hi[1], static_cast<double>(p.y));
        hi[2] = std::max(hi[2], static_cast<double>(p.z));
    }
    if (pts.empty()) lo[0] = lo[1] = lo[2] = hi[0] = hi[1] = hi[2] = 0.0;
}

int mesh_triangle_count(const Mesh& m) {
    int tris = 0;
    for (const auto& f : m.faces) tris += static_cast<int>(f.v.size()) - 2;
    return tris;
}

double tri_area_d(Vec3 a, Vec3 b, Vec3 c) {
    Vec3 ab = b - a, ac = c - a;
    Vec3 cr{ab.y * ac.z - ab.z * ac.y, ab.z * ac.x - ab.x * ac.z,
            ab.x * ac.y - ab.y * ac.x};
    return 0.5 * std::sqrt(static_cast<double>(cr.x) * cr.x +
                           static_cast<double>(cr.y) * cr.y +
                           static_cast<double>(cr.z) * cr.z);
}

Vec3 tri_normal_d(Vec3 a, Vec3 b, Vec3 c) {
    Vec3 ab = b - a, ac = c - a;
    Vec3 cr{ab.y * ac.z - ab.z * ac.y, ab.z * ac.x - ab.x * ac.z,
            ab.x * ac.y - ab.y * ac.x};
    double l = std::sqrt(static_cast<double>(cr.x) * cr.x +
                         static_cast<double>(cr.y) * cr.y +
                         static_cast<double>(cr.z) * cr.z);
    if (l < 1e-30) return {0, 0, 0};
    return {static_cast<float>(cr.x / l), static_cast<float>(cr.y / l),
            static_cast<float>(cr.z / l)};
}

/// Signed volume of a closed mesh (divergence theorem, fan
/// triangulation). Meaningless on an open mesh; callers check
/// watertightness first and say so.
double mesh_signed_volume(const std::vector<Vec3>& pts, const Mesh& m) {
    double v = 0.0;
    for (const auto& f : m.faces) {
        if (f.v.size() < 3) continue;
        for (size_t i = 1; i + 1 < f.v.size(); ++i) {
            Vec3 a = pts[f.v[0]], b = pts[f.v[i]], c = pts[f.v[i + 1]];
            v += (static_cast<double>(a.x) * b.y * c.z +
                  static_cast<double>(a.y) * b.z * c.x +
                  static_cast<double>(a.z) * b.x * c.y -
                  static_cast<double>(a.z) * b.y * c.x -
                  static_cast<double>(a.y) * b.x * c.z -
                  static_cast<double>(a.x) * b.z * c.y) / 6.0;
        }
    }
    return v;
}

/// One triangulated face, fan order, with its source face index.
struct Tri {
    int face = -1;
    uint32_t v[3] = {0, 0, 0};
};

std::vector<Tri> triangulate(const Mesh& m) {
    std::vector<Tri> out;
    for (int fi = 0; fi < static_cast<int>(m.faces.size()); ++fi) {
        const Face& f = m.faces[fi];
        if (f.v.size() < 3) continue;
        bool idx_ok = true;
        for (uint32_t vi : f.v)
            if (vi >= m.positions.size()) idx_ok = false;
        if (!idx_ok) continue;
        for (size_t i = 1; i + 1 < f.v.size(); ++i) {
            Tri t;
            t.face = fi;
            t.v[0] = f.v[0];
            t.v[1] = f.v[i];
            t.v[2] = f.v[i + 1];
            out.push_back(t);
        }
    }
    return out;
}

/// Edge census: every undirected edge with its face count and the
/// faces using it. Boundary = 1 face, non-manifold = 3+.
struct EdgeInfo {
    std::vector<int> faces;
};

std::map<std::pair<uint32_t, uint32_t>, EdgeInfo> edge_census(const Mesh& m) {
    std::map<std::pair<uint32_t, uint32_t>, EdgeInfo> census;
    for (int fi = 0; fi < static_cast<int>(m.faces.size()); ++fi) {
        const Face& f = m.faces[fi];
        size_t nv = f.v.size();
        for (size_t i = 0; i < nv; ++i) {
            uint32_t u = f.v[i], w = f.v[(i + 1) % nv];
            if (u == w) continue;
            auto key = std::make_pair(std::min(u, w), std::max(u, w));
            census[key].faces.push_back(fi);
        }
    }
    return census;
}

void defect_counts(const Mesh& m, const std::vector<Vec3>& pts, int& boundary,
                   int& nonmanifold, int& degenerate, int& duplicate_verts,
                   int& nonfinite, int& flipped) {
    boundary = nonmanifold = degenerate = duplicate_verts = nonfinite = flipped = 0;
    auto census = edge_census(m);
    for (const auto& kv : census) {
        if (kv.second.faces.size() == 1) ++boundary;
        else if (kv.second.faces.size() > 2) ++nonmanifold;
    }
    for (const auto& f : m.faces) {
        if (f.v.size() < 3) {
            ++degenerate;
            continue;
        }
        double area = 0.0;
        for (size_t i = 1; i + 1 < f.v.size(); ++i)
            area += tri_area_d(pts[f.v[0]], pts[f.v[i]], pts[f.v[i + 1]]);
        if (area < 1e-12) ++degenerate;
    }
    std::set<std::tuple<long long, long long, long long>> seen;
    for (const Vec3& p : pts) {
        if (!std::isfinite(p.x) || !std::isfinite(p.y) || !std::isfinite(p.z)) {
            ++nonfinite;
            continue;
        }
        auto key = std::make_tuple(static_cast<long long>(std::llround(p.x * 1e6)),
                                   static_cast<long long>(std::llround(p.y * 1e6)),
                                   static_cast<long long>(std::llround(p.z * 1e6)));
        if (!seen.insert(key).second) ++duplicate_verts;
    }
    // Flipped: on a closed mesh a face normal should point away from
    // the centroid. On an open mesh the test has no meaning, so it
    // reports 0 and the caller says so.
    if (boundary == 0 && !pts.empty()) {
        Vec3 c{0, 0, 0};
        for (const Vec3& p : pts) c = c + p;
        c = c / static_cast<float>(pts.size());
        for (const auto& f : m.faces) {
            if (f.v.size() < 3) continue;
            Vec3 n = tri_normal_d(pts[f.v[0]], pts[f.v[1]], pts[f.v[2]]);
            if (length(n) < 0.5f) continue;
            Vec3 ctr = pts[f.v[0]];
            for (size_t i = 1; i < f.v.size(); ++i) ctr = ctr + pts[f.v[i]];
            ctr = ctr / static_cast<float>(f.v.size());
            if (dot(n, ctr - c) < 0.0f) ++flipped;
        }
    }
}

nlohmann::json vec3_json(const Vec3& v) {
    return {v.x, v.y, v.z};
}

// ---------------------------------------------------------------------------
// Dihedral curvature: per-vertex max dihedral angle over its edges.
// An edge's dihedral is the angle between its two face normals; a
// boundary edge (one face) contributes 0 — it is a hole, not a crease.
// ---------------------------------------------------------------------------

std::vector<double> vertex_curvature(const Mesh& m, const std::vector<Vec3>& pts) {
    std::vector<double> curv(pts.size(), 0.0);
    std::vector<Tri> tris = triangulate(m);
    std::vector<Vec3> tnorm(tris.size());
    for (size_t i = 0; i < tris.size(); ++i)
        tnorm[i] = tri_normal_d(pts[tris[i].v[0]], pts[tris[i].v[1]], pts[tris[i].v[2]]);
    std::map<std::pair<uint32_t, uint32_t>, std::vector<int>> edge_tris;
    for (int i = 0; i < static_cast<int>(tris.size()); ++i) {
        for (int e = 0; e < 3; ++e) {
            uint32_t u = tris[i].v[e], w = tris[i].v[(e + 1) % 3];
            if (u == w) continue;
            edge_tris[{std::min(u, w), std::max(u, w)}].push_back(i);
        }
    }
    for (const auto& kv : edge_tris) {
        if (kv.second.size() != 2) continue;
        double d = static_cast<double>(dot(tnorm[kv.second[0]], tnorm[kv.second[1]]));
        d = std::max(-1.0, std::min(1.0, d));
        double ang = std::acos(d);  // 0 = flat, pi = folded back
        uint32_t u = kv.first.first, w = kv.first.second;
        if (u < curv.size()) curv[u] = std::max(curv[u], ang);
        if (w < curv.size()) curv[w] = std::max(curv[w], ang);
    }
    return curv;
}

// ---------------------------------------------------------------------------
// Software rasterizer: orthographic, six axis views, z-buffered.
// A triangle is visible when it covers at least one pixel. The
// silhouette mask is the covered-pixel set per view. Resolution is
// a parameter so the numbers can be argued with; 64 is the default.
// ---------------------------------------------------------------------------

struct ViewResult {
    std::vector<char> mask;       // res*res covered pixels
    std::vector<char> tri_visible;  // per triangulated face
    int covered = 0;
};

struct RasterResult {
    std::vector<ViewResult> views;
    int covered_pixels = 0;
    int visible_tris = 0;
    int total_tris = 0;
    int resolution = 64;
};

// Project a world point onto the view plane: view axis `ax` is the
// depth axis, the other two are screen axes.
void project_point(const Vec3& p, int ax, double lo_u, double lo_v, double scale,
                   double& sx, double& sy, double& depth) {
    double c[3] = {p.x, p.y, p.z};
    int u = (ax + 1) % 3, v = (ax + 2) % 3;
    sx = (c[u] - lo_u) * scale;
    sy = (c[v] - lo_v) * scale;
    depth = c[ax];
}

RasterResult rasterize_views(const std::vector<Vec3>& pts, const Mesh& m,
                             int res, bool flip_depth) {
    RasterResult out;
    out.resolution = res;
    std::vector<Tri> tris = triangulate(m);
    out.total_tris = static_cast<int>(tris.size());
    double lo[3], hi[3];
    bounds_of(pts, lo, hi);
    // Six views: +x, -x, +y, -y, +z, -z as depth axes. For the
    // negative directions the depth sign flips so nearer is smaller.
    for (int ax = 0; ax < 3; ++ax) {
        for (int sign = 0; sign < 2; ++sign) {
            int u = (ax + 1) % 3, v = (ax + 2) % 3;
            double span_u = hi[u] - lo[u], span_v = hi[v] - lo[v];
            double span = std::max(span_u, span_v);
            if (span < 1e-12) span = 1.0;
            double pad = span * 0.02 + 1e-9;
            double lo_u = lo[u] - pad, lo_v = lo[v] - pad;
            double scale = (res - 1) / (span + 2 * pad);
            ViewResult vr;
            vr.mask.assign(static_cast<size_t>(res) * res, 0);
            vr.tri_visible.assign(tris.size(), 0);
            std::vector<double> zbuf(static_cast<size_t>(res) * res, 1e30);
            for (size_t ti = 0; ti < tris.size(); ++ti) {
                const Tri& t = tris[ti];
                double sx[3], sy[3], dep[3];
                for (int k = 0; k < 3; ++k) {
                    project_point(pts[t.v[k]], ax, lo_u, lo_v, scale, sx[k], sy[k],
                                  dep[k]);
                    if (sign == 1) dep[k] = -dep[k];
                    (void)flip_depth;
                }
                double denom = (sy[1] - sy[2]) * (sx[0] - sx[2]) +
                               (sx[2] - sx[1]) * (sy[0] - sy[2]);
                if (std::abs(denom) < 1e-12) continue;
                int minx = std::max(0, static_cast<int>(std::floor(std::min({sx[0], sx[1], sx[2]}))));
                int maxx = std::min(res - 1, static_cast<int>(std::ceil(std::max({sx[0], sx[1], sx[2]}))));
                int miny = std::max(0, static_cast<int>(std::floor(std::min({sy[0], sy[1], sy[2]}))));
                int maxy = std::min(res - 1, static_cast<int>(std::ceil(std::max({sy[0], sy[1], sy[2]}))));
                for (int y = miny; y <= maxy; ++y) {
                    for (int x = minx; x <= maxx; ++x) {
                        double px = x + 0.5, py = y + 0.5;
                        double w0 = ((sy[1] - sy[2]) * (px - sx[2]) +
                                     (sx[2] - sx[1]) * (py - sy[2])) / denom;
                        double w1 = ((sy[2] - sy[0]) * (px - sx[2]) +
                                     (sx[0] - sx[2]) * (py - sy[2])) / denom;
                        double w2 = 1.0 - w0 - w1;
                        if (w0 < -1e-9 || w1 < -1e-9 || w2 < -1e-9) continue;
                        double z = w0 * dep[0] + w1 * dep[1] + w2 * dep[2];
                        size_t idx = static_cast<size_t>(y) * res + x;
                        if (z < zbuf[idx]) {
                            zbuf[idx] = z;
                            vr.mask[idx] = 1;
                            vr.tri_visible[ti] = 1;
                        }
                    }
                }
            }
            for (char c : vr.mask)
                if (c) ++vr.covered;
            out.views.push_back(std::move(vr));
        }
    }
    std::vector<char> any_tri(tris.size(), 0);
    for (const auto& vr : out.views) {
        out.covered_pixels += vr.covered;
        for (size_t i = 0; i < tris.size(); ++i)
            if (vr.tri_visible[i]) any_tri[i] = 1;
    }
    for (char c : any_tri)
        if (c) ++out.visible_tris;
    return out;
}

double silhouette_iou(const RasterResult& a, const RasterResult& b) {
    if (a.views.size() != b.views.size() || a.views.empty()) return 0.0;
    long long inter = 0, uni = 0;
    for (size_t v = 0; v < a.views.size(); ++v) {
        const auto& ma = a.views[v].mask;
        const auto& mb = b.views[v].mask;
        for (size_t i = 0; i < ma.size(); ++i) {
            if (ma[i] && mb[i]) ++inter;
            if (ma[i] || mb[i]) ++uni;
        }
    }
    if (uni == 0) return 1.0;
    return static_cast<double>(inter) / static_cast<double>(uni);
}

}  // namespace

// ---------------------------------------------------------------------------
// G01 — explain
// ---------------------------------------------------------------------------

GeoResult geo_explain_op(Scene& scene, const nlohmann::json& op) {
    std::vector<int> nodes;
    std::string err;
    if (!resolve_mesh_filter(scene, op, nodes, err)) return fail_result(err);
    if (nodes.empty()) return fail_result("geo_explain: scene has no meshes");
    if (nodes.size() > 1)
        return fail_result("geo_explain: names one mesh; pass 'mesh' or run on a "
                           "scene with one mesh");
    int ni = nodes[0];
    const Mesh& m = scene.meshes[scene.nodes[ni].mesh];
    std::vector<Vec3> pts = world_positions(scene, ni);
    int tris = mesh_triangle_count(m);
    double lo[3], hi[3];
    bounds_of(pts, lo, hi);
    double dx = hi[0] - lo[0], dy = hi[1] - lo[1], dz = hi[2] - lo[2];
    double diag = std::sqrt(dx * dx + dy * dy + dz * dz);
    double vol = mesh_signed_volume(pts, m);
    double bbox_vol = dx * dy * dz;
    double fill = bbox_vol > 1e-12 ? std::abs(vol) / bbox_vol : 0.0;
    int boundary, nonmanifold, degenerate, dup, nonfinite, flipped;
    defect_counts(m, pts, boundary, nonmanifold, degenerate, dup, nonfinite, flipped);
    std::vector<double> curv = vertex_curvature(m, pts);
    double max_curv = 0.0, mean_curv = 0.0;
    for (double c : curv) {
        max_curv = std::max(max_curv, c);
        mean_curv += c;
    }
    if (!curv.empty()) mean_curv /= static_cast<double>(curv.size());
    // Shape class from measured proportions, not the primitive name:
    // a box fills its bbox, a sphere fills ~52% of it, a flat sheet
    // fills almost nothing and is thin in one axis.
    std::string shape;
    double thin = std::min({dx, dy, dz}) / std::max(1e-12, std::max({dx, dy, dz}));
    if (thin < 0.05) shape = "flat sheet";
    else if (fill > 0.85) shape = "box-like";
    else if (fill > 0.45 && fill < 0.60) shape = "sphere-like";
    else if (fill > 0.60) shape = "rounded solid";
    else shape = "irregular solid";
    std::vector<std::string> odd;
    if (boundary > 0) odd.push_back(std::to_string(boundary) + " boundary edge(s) (holes)");
    if (nonmanifold > 0) odd.push_back(std::to_string(nonmanifold) + " non-manifold edge(s)");
    if (degenerate > 0) odd.push_back(std::to_string(degenerate) + " degenerate face(s)");
    if (flipped > 0) odd.push_back(std::to_string(flipped) + " flipped face(s)");
    if (dup > 0) odd.push_back(std::to_string(dup) + " duplicate vertices");
    if (nonfinite > 0) odd.push_back(std::to_string(nonfinite) + " non-finite vertices");
    if (!m.has_uv) odd.push_back("no UVs");
    if (m.lods.empty()) odd.push_back("no LOD levels");
    std::string summary = mesh_label(scene, ni) + " is a " + shape + " of " +
                          std::to_string(tris) + " triangles (" +
                          std::to_string(m.positions.size()) + " vertices), " +
                          std::to_string(dx) + " x " + std::to_string(dy) + " x " +
                          std::to_string(dz) + " world units";
    if (odd.empty()) summary += "; nothing odd about it";
    else {
        summary += "; odd: ";
        for (size_t i = 0; i < odd.size(); ++i) {
            if (i) summary += ", ";
            summary += odd[i];
        }
    }
    nlohmann::json data = {
        {"mesh", mesh_label(scene, ni)},
        {"summary", summary},
        {"shape_class", shape},
        {"triangles", tris},
        {"vertices", static_cast<int>(m.positions.size())},
        {"faces", static_cast<int>(m.faces.size())},
        {"bounds_min", {lo[0], lo[1], lo[2]}},
        {"bounds_max", {hi[0], hi[1], hi[2]}},
        {"size", {dx, dy, dz}},
        {"diagonal", diag},
        {"volume", vol},
        {"bbox_fill", fill},
        {"has_uv", m.has_uv},
        {"smooth", m.smooth},
        {"lod_levels", static_cast<int>(m.lods.size())},
        {"max_dihedral_deg", max_curv * 180.0 / 3.141592653589793},
        {"mean_dihedral_deg", mean_curv * 180.0 / 3.141592653589793},
        {"oddities", odd},
    };
    return ok_result(summary, data);
}

// ---------------------------------------------------------------------------
// G02 — defect survey
// ---------------------------------------------------------------------------

GeoResult geo_defect_survey_op(Scene& scene, const nlohmann::json& op) {
    std::vector<int> nodes;
    std::string err;
    if (!resolve_mesh_filter(scene, op, nodes, err)) return fail_result(err);
    if (nodes.empty()) return fail_result("geo_defect_survey: scene has no meshes");
    nlohmann::json meshes = nlohmann::json::array();
    int total_boundary = 0, total_nonmanifold = 0, total_degenerate = 0;
    int total_dup = 0, total_nonfinite = 0, total_flipped = 0;
    for (int ni : nodes) {
        const Mesh& m = scene.meshes[scene.nodes[ni].mesh];
        std::vector<Vec3> pts = world_positions(scene, ni);
        int boundary, nonmanifold, degenerate, dup, nonfinite, flipped;
        defect_counts(m, pts, boundary, nonmanifold, degenerate, dup, nonfinite, flipped);
        total_boundary += boundary;
        total_nonmanifold += nonmanifold;
        total_degenerate += degenerate;
        total_dup += dup;
        total_nonfinite += nonfinite;
        total_flipped += flipped;
        // Locations: first 20 of each class, as node-name + positions.
        nlohmann::json loc = nlohmann::json::object();
        auto census = edge_census(m);
        nlohmann::json bnd = nlohmann::json::array();
        nlohmann::json nonm = nlohmann::json::array();
        for (const auto& kv : census) {
            if (kv.second.faces.size() == 1 && bnd.size() < 20) {
                bnd.push_back({{"a", vec3_json(pts[kv.first.first])},
                               {"b", vec3_json(pts[kv.first.second])}});
            } else if (kv.second.faces.size() > 2 && nonm.size() < 20) {
                nonm.push_back({{"a", vec3_json(pts[kv.first.first])},
                                {"b", vec3_json(pts[kv.first.second])},
                                {"faces", static_cast<int>(kv.second.faces.size())}});
            }
        }
        loc["boundary_edges"] = bnd;
        loc["nonmanifold_edges"] = nonm;
        nlohmann::json degen = nlohmann::json::array();
        for (int fi = 0; fi < static_cast<int>(m.faces.size()) && degen.size() < 20; ++fi) {
            const Face& f = m.faces[fi];
            if (f.v.size() < 3) {
                degen.push_back({{"face", fi}, {"reason", "too few vertices"}});
                continue;
            }
            double area = 0.0;
            for (size_t i = 1; i + 1 < f.v.size(); ++i)
                area += tri_area_d(pts[f.v[0]], pts[f.v[i]], pts[f.v[i + 1]]);
            if (area < 1e-12) degen.push_back({{"face", fi}, {"reason", "zero area"}});
        }
        loc["degenerate_faces"] = degen;
        nlohmann::json flip = nlohmann::json::array();
        if (boundary == 0 && !pts.empty()) {
            Vec3 c{0, 0, 0};
            for (const Vec3& p : pts) c = c + p;
            c = c / static_cast<float>(pts.size());
            for (int fi = 0; fi < static_cast<int>(m.faces.size()) && flip.size() < 20; ++fi) {
                const Face& f = m.faces[fi];
                if (f.v.size() < 3) continue;
                Vec3 n = tri_normal_d(pts[f.v[0]], pts[f.v[1]], pts[f.v[2]]);
                if (length(n) < 0.5f) continue;
                Vec3 ctr = pts[f.v[0]];
                for (size_t i = 1; i < f.v.size(); ++i) ctr = ctr + pts[f.v[i]];
                ctr = ctr / static_cast<float>(f.v.size());
                if (dot(n, ctr - c) < 0.0f) flip.push_back({{"face", fi}});
            }
        }
        loc["flipped_faces"] = flip;
        meshes.push_back({{"mesh", mesh_label(scene, ni)},
                          {"triangles", mesh_triangle_count(m)},
                          {"boundary_edges", boundary},
                          {"nonmanifold_edges", nonmanifold},
                          {"degenerate_faces", degenerate},
                          {"duplicate_vertices", dup},
                          {"nonfinite_vertices", nonfinite},
                          {"flipped_faces", flipped},
                          {"watertight", boundary == 0 && nonmanifold == 0},
                          {"locations", loc}});
    }
    nlohmann::json data = {
        {"meshes", meshes},
        {"mesh_count", static_cast<int>(nodes.size())},
        {"boundary_edges", total_boundary},
        {"nonmanifold_edges", total_nonmanifold},
        {"degenerate_faces", total_degenerate},
        {"duplicate_vertices", total_dup},
        {"nonfinite_vertices", total_nonfinite},
        {"flipped_faces", total_flipped},
        {"clean", total_boundary == 0 && total_nonmanifold == 0 && total_degenerate == 0 &&
                      total_dup == 0 && total_nonfinite == 0 && total_flipped == 0},
    };
    return ok_result("defect survey: " + std::to_string(nodes.size()) + " mesh(es), " +
                         std::to_string(total_boundary) + " boundary edges, " +
                         std::to_string(total_nonmanifold) + " non-manifold, " +
                         std::to_string(total_degenerate) + " degenerate, " +
                         std::to_string(total_flipped) + " flipped",
                     data);
}

// ---------------------------------------------------------------------------
// G03 — mesh diff
// ---------------------------------------------------------------------------

GeoResult geo_mesh_diff_op(Scene& scene, const nlohmann::json& op) {
    int na = -1, nb = -1;
    std::string err;
    if (!resolve_one_mesh(scene, op, "a", na, err)) return fail_result(err);
    if (!resolve_one_mesh(scene, op, "b", nb, err)) return fail_result(err);
    const Mesh& ma = scene.meshes[scene.nodes[na].mesh];
    const Mesh& mb = scene.meshes[scene.nodes[nb].mesh];
    std::vector<Vec3> pa = world_positions(scene, na);
    std::vector<Vec3> pb = world_positions(scene, nb);
    double la[3], ha[3], lb[3], hb[3];
    bounds_of(pa, la, ha);
    bounds_of(pb, lb, hb);
    double va = mesh_signed_volume(pa, ma);
    double vb = mesh_signed_volume(pb, mb);
    int ta = mesh_triangle_count(ma), tb = mesh_triangle_count(mb);
    // Nearest-vertex distances both ways. Brute force is exact for
    // the mesh sizes this op is built for; above a 200,000 vertex
    // product the sample is capped and the cap is reported.
    long long product = static_cast<long long>(pa.size()) * static_cast<long long>(pb.size());
    long long cap = 200000;
    bool capped = product > cap;
    int sample_a = static_cast<int>(pa.size());
    int sample_b = static_cast<int>(pb.size());
    if (capped) {
        // Stride-sample the larger side down so the product fits.
        double stride = std::sqrt(static_cast<double>(product) / static_cast<double>(cap));
        sample_a = std::max(1, static_cast<int>(pa.size() / stride));
        sample_b = std::max(1, static_cast<int>(pb.size() / stride));
    }
    auto nearest_stats = [&](const std::vector<Vec3>& from, const std::vector<Vec3>& to,
                             int n_from, double& mean, double& maxd, double& frac_far) {
        mean = 0.0;
        maxd = 0.0;
        int far = 0;
        double diag = 0.0;
        {
            double l[3], h[3];
            bounds_of(to, l, h);
            double dx = h[0] - l[0], dy = h[1] - l[1], dz = h[2] - l[2];
            diag = std::sqrt(dx * dx + dy * dy + dz * dz);
        }
        for (int i = 0; i < n_from; ++i) {
            int fi = static_cast<int>(static_cast<long long>(i) * from.size() / n_from);
            double best = 1e30;
            for (const Vec3& q : to) {
                double d = static_cast<double>(length(from[fi] - q));
                if (d < best) best = d;
            }
            mean += best;
            maxd = std::max(maxd, best);
            if (best > 0.05 * diag) ++far;
        }
        if (n_from > 0) mean /= n_from;
        frac_far = n_from > 0 ? static_cast<double>(far) / n_from : 0.0;
    };
    double mean_ab = 0, max_ab = 0, far_ab = 0;
    double mean_ba = 0, max_ba = 0, far_ba = 0;
    nearest_stats(pa, pb, sample_a, mean_ab, max_ab, far_ab);
    nearest_stats(pb, pa, sample_b, mean_ba, max_ba, far_ba);
    double hausdorff = std::max(max_ab, max_ba);
    std::string verdict;
    if (ta == tb && hausdorff < 1e-6) verdict = "identical";
    else if (far_ab < 0.05 && far_ba < 0.05) verdict = "same shape, small differences";
    else verdict = "different shapes";
    nlohmann::json data = {
        {"a", mesh_label(scene, na)},
        {"b", mesh_label(scene, nb)},
        {"verdict", verdict},
        {"triangles_a", ta},
        {"triangles_b", tb},
        {"triangle_delta", tb - ta},
        {"vertices_a", static_cast<int>(pa.size())},
        {"vertices_b", static_cast<int>(pb.size())},
        {"vertex_delta", static_cast<int>(pb.size()) - static_cast<int>(pa.size())},
        {"volume_a", va},
        {"volume_b", vb},
        {"volume_delta", vb - va},
        {"bounds_a_min", {la[0], la[1], la[2]}},
        {"bounds_a_max", {ha[0], ha[1], ha[2]}},
        {"bounds_b_min", {lb[0], lb[1], lb[2]}},
        {"bounds_b_max", {hb[0], hb[1], hb[2]}},
        {"mean_distance_a_to_b", mean_ab},
        {"mean_distance_b_to_a", mean_ba},
        {"max_distance_a_to_b", max_ab},
        {"max_distance_b_to_a", max_ba},
        {"hausdorff", hausdorff},
        {"fraction_far_a_to_b", far_ab},
        {"fraction_far_b_to_a", far_ba},
        {"distance_sample_capped", capped},
        {"distance_sample_a", sample_a},
        {"distance_sample_b", sample_b},
    };
    return ok_result("mesh diff " + mesh_label(scene, na) + " vs " + mesh_label(scene, nb) +
                         ": " + verdict + ", hausdorff " + std::to_string(hausdorff),
                     data);
}

// ---------------------------------------------------------------------------
// Jacobi eigendecomposition of a symmetric 3x3 matrix (for principal
// axes). Cyclic rotations; converges in a handful of sweeps for the
// covariance matrices this op sees. Eigenvectors come out as columns
// of V, eigenvalues on the diagonal of A.
// ---------------------------------------------------------------------------

void jacobi_eigen(double a[3][3], double v[3][3]) {
    for (int i = 0; i < 3; ++i)
        for (int j = 0; j < 3; ++j) v[i][j] = (i == j) ? 1.0 : 0.0;
    for (int sweep = 0; sweep < 50; ++sweep) {
        double off = std::abs(a[0][1]) + std::abs(a[0][2]) + std::abs(a[1][2]);
        if (off < 1e-12) break;
        for (int p = 0; p < 3; ++p) {
            for (int q = p + 1; q < 3; ++q) {
                if (std::abs(a[p][q]) < 1e-15) continue;
                double theta = 0.5 * std::atan2(2.0 * a[p][q], a[q][q] - a[p][p]);
                double c = std::cos(theta), s = std::sin(theta);
                for (int k = 0; k < 3; ++k) {
                    double akp = a[k][p], akq = a[k][q];
                    a[k][p] = c * akp - s * akq;
                    a[k][q] = s * akp + c * akq;
                }
                for (int k = 0; k < 3; ++k) {
                    double apk = a[p][k], aqk = a[q][k];
                    a[p][k] = c * apk - s * aqk;
                    a[q][k] = s * apk + c * aqk;
                }
                for (int k = 0; k < 3; ++k) {
                    double vkp = v[k][p], vkq = v[k][q];
                    v[k][p] = c * vkp - s * vkq;
                    v[k][q] = s * vkp + c * vkq;
                }
            }
        }
    }
}

/// Principal axes of a point set: eigenvectors of the covariance,
/// sorted by eigenvalue descending, sign-fixed so the largest
/// component of each axis is positive (deterministic across runs).
/// Returns false when the points are degenerate (all identical).
bool principal_axes(const std::vector<Vec3>& pts, double axes[3][3], double vals[3]) {
    if (pts.empty()) return false;
    Vec3 c{0, 0, 0};
    for (const Vec3& p : pts) c = c + p;
    c = c / static_cast<float>(pts.size());
    double cov[3][3] = {};
    for (const Vec3& p : pts) {
        double d[3] = {p.x - c.x, p.y - c.y, p.z - c.z};
        for (int i = 0; i < 3; ++i)
            for (int j = 0; j < 3; ++j) cov[i][j] += d[i] * d[j];
    }
    double n = static_cast<double>(pts.size());
    for (int i = 0; i < 3; ++i)
        for (int j = 0; j < 3; ++j) cov[i][j] /= n;
    double v[3][3];
    jacobi_eigen(cov, v);
    int order[3] = {0, 1, 2};
    std::sort(order, order + 3, [&](int a, int b) { return cov[a][a] > cov[b][b]; });
    if (cov[order[0]][order[0]] < 1e-12) return false;
    for (int k = 0; k < 3; ++k) {
        int src = order[k];
        vals[k] = cov[src][src];
        for (int i = 0; i < 3; ++i) axes[i][k] = v[i][src];
        // Sign-fix: largest component positive.
        int bi = 0;
        for (int i = 1; i < 3; ++i)
            if (std::abs(axes[i][k]) > std::abs(axes[bi][k])) bi = i;
        if (axes[bi][k] < 0)
            for (int i = 0; i < 3; ++i) axes[i][k] = -axes[i][k];
    }
    return true;
}

Vec3 apply_axes(const double axes[3][3], const Vec3& p) {
    // Rotate into the principal-axis frame: new coord k = axis_k . p.
    return {static_cast<float>(axes[0][0] * p.x + axes[1][0] * p.y + axes[2][0] * p.z),
            static_cast<float>(axes[0][1] * p.x + axes[1][1] * p.y + axes[2][1] * p.z),
            static_cast<float>(axes[0][2] * p.x + axes[1][2] * p.y + axes[2][2] * p.z)};
}

// ---------------------------------------------------------------------------
// G04 — canonicalize
// ---------------------------------------------------------------------------

GeoResult geo_canonicalize_op(Scene& scene, const nlohmann::json& op) {
    std::vector<int> nodes;
    std::string err;
    if (op.contains("a") || op.contains("b")) {
        int na = -1, nb = -1;
        if (!resolve_one_mesh(scene, op, "a", na, err)) return fail_result(err);
        if (!resolve_one_mesh(scene, op, "b", nb, err)) return fail_result(err);
        nodes = {na, nb};
    } else if (!resolve_mesh_filter(scene, op, nodes, err)) {
        return fail_result(err);
    }
    if (nodes.empty()) return fail_result("geo_canonicalize: scene has no meshes");
    bool align_axes = json_bool(op, "align_axes", true);
    nlohmann::json done = nlohmann::json::array();
    for (int ni : nodes) {
        Mesh& m = scene.meshes[scene.nodes[ni].mesh];
        if (m.positions.empty()) return fail_result("geo_canonicalize: mesh '" +
                                                     mesh_label(scene, ni) + "' is empty");
        Vec3 c = mesh_centroid(m);
        double lo[3], hi[3];
        bounds_of(m.positions, lo, hi);
        double dx = hi[0] - lo[0], dy = hi[1] - lo[1], dz = hi[2] - lo[2];
        double longest = std::max({dx, dy, dz});
        if (longest < 1e-12)
            return fail_result("geo_canonicalize: mesh '" + mesh_label(scene, ni) +
                               "' has zero size");
        double scale = 1.0 / longest;
        double axes[3][3] = {};
        double vals[3] = {};
        bool have_axes = false;
        if (align_axes) have_axes = principal_axes(m.positions, axes, vals);
        for (Vec3& p : m.positions) {
            Vec3 q = p - c;
            if (have_axes) q = apply_axes(axes, q);
            p = q * static_cast<float>(scale);
        }
        // LOD levels are snapshots of the same shape: transform them
        // the same way so the canonical mesh and its LODs still agree.
        for (LodLevel& lvl : m.lods) {
            Vec3 lc{0, 0, 0};
            for (const Vec3& p : lvl.positions) lc = lc + p;
            if (!lvl.positions.empty()) lc = lc / static_cast<float>(lvl.positions.size());
            for (Vec3& p : lvl.positions) {
                Vec3 q = p - lc;
                if (have_axes) q = apply_axes(axes, q);
                p = q * static_cast<float>(scale);
            }
        }
        mesh_sync_render(m);
        done.push_back({{"mesh", mesh_label(scene, ni)},
                        {"centroid_before", vec3_json(c)},
                        {"longest_edge_before", longest},
                        {"scale", scale},
                        {"axes_aligned", have_axes},
                        {"eigenvalues", have_axes ? nlohmann::json({vals[0], vals[1], vals[2]})
                                                  : nlohmann::json(nullptr)}});
    }
    nlohmann::json data = {{"meshes", done},
                           {"align_axes", align_axes},
                           {"note", "centred at origin, longest edge scaled to 1.0, "
                                    "principal axes mapped to world X/Y/Z (local space; "
                                    "node transforms untouched)"}};
    return ok_result("canonicalized " + std::to_string(nodes.size()) + " mesh(es) into "
                                     "shared shape space",
                     data);
}

// ---------------------------------------------------------------------------
// G05 — curvature budget
// ---------------------------------------------------------------------------

GeoResult geo_curvature_budget_op(Scene& scene, const nlohmann::json& op) {
    std::vector<int> nodes;
    std::string err;
    if (!resolve_mesh_filter(scene, op, nodes, err)) return fail_result(err);
    if (nodes.empty()) return fail_result("geo_curvature_budget: scene has no meshes");
    if (nodes.size() > 1)
        return fail_result("geo_curvature_budget: names one mesh; pass 'mesh'");
    int ni = nodes[0];
    const Mesh& m = scene.meshes[scene.nodes[ni].mesh];
    std::vector<Vec3> pts = world_positions(scene, ni);
    std::vector<double> curv = vertex_curvature(m, pts);
    const double deg = 180.0 / 3.141592653589793;
    int flat = 0, low = 0, medium = 0, sharp = 0;
    double total = 0.0;
    std::vector<int> order(curv.size());
    for (size_t i = 0; i < curv.size(); ++i) order[i] = static_cast<int>(i);
    std::sort(order.begin(), order.end(),
              [&](int a, int b) { return curv[a] > curv[b]; });
    for (double c : curv) {
        total += c;
        double d = c * deg;
        if (d < 5.0) ++flat;
        else if (d < 30.0) ++low;
        else if (d < 90.0) ++medium;
        else ++sharp;
    }
    // Concentration: share of total curvature carried by the top 10%
    // of vertices.
    size_t top_n = std::max<size_t>(1, curv.size() / 10);
    double top_sum = 0.0;
    for (size_t i = 0; i < top_n && i < order.size(); ++i) top_sum += curv[order[i]];
    double concentration = total > 1e-12 ? top_sum / total : 0.0;
    nlohmann::json top = nlohmann::json::array();
    double tlo[3] = {1e30, 1e30, 1e30}, thi[3] = {-1e30, -1e30, -1e30};
    for (size_t i = 0; i < std::min<size_t>(10, order.size()); ++i) {
        int vi = order[i];
        top.push_back({{"vertex", vi},
                       {"position", vec3_json(pts[vi])},
                       {"dihedral_deg", curv[vi] * deg}});
        for (int a = 0; a < 3; ++a) {
            double v = a == 0 ? pts[vi].x : (a == 1 ? pts[vi].y : pts[vi].z);
            tlo[a] = std::min(tlo[a], v);
            thi[a] = std::max(thi[a], v);
        }
    }
    nlohmann::json data = {
        {"mesh", mesh_label(scene, ni)},
        {"vertices", static_cast<int>(curv.size())},
        {"total_curvature_rad", total},
        {"buckets", {{"flat_lt_5deg", flat},
                     {"low_5_30deg", low},
                     {"medium_30_90deg", medium},
                     {"sharp_gt_90deg", sharp}}},
        {"top10_concentration", concentration},
        {"top_vertices", top},
        {"top_vertices_bounds_min", {tlo[0], tlo[1], tlo[2]}},
        {"top_vertices_bounds_max", {thi[0], thi[1], thi[2]}},
    };
    return ok_result("curvature budget for " + mesh_label(scene, ni) + ": " +
                         std::to_string(sharp) + " sharp, " + std::to_string(medium) +
                         " medium, " + std::to_string(low) + " low, " +
                         std::to_string(flat) + " flat vertices; top 10% carry " +
                         std::to_string(concentration * 100.0) + "% of curvature",
                     data);
}

// ---------------------------------------------------------------------------
// G06 — poly attribution
// ---------------------------------------------------------------------------

GeoResult geo_poly_attribution_op(Scene& scene, const nlohmann::json& op) {
    std::vector<int> nodes;
    std::string err;
    if (!resolve_mesh_filter(scene, op, nodes, err)) return fail_result(err);
    if (nodes.empty()) return fail_result("geo_poly_attribution: scene has no meshes");
    if (nodes.size() > 1)
        return fail_result("geo_poly_attribution: names one mesh; pass 'mesh'");
    int ni = nodes[0];
    const Mesh& m = scene.meshes[scene.nodes[ni].mesh];
    std::vector<Vec3> pts = world_positions(scene, ni);
    double threshold_deg = json_num(op, "crease_deg", 30.0);
    double threshold = threshold_deg * 3.141592653589793 / 180.0;
    std::vector<Tri> tris = triangulate(m);
    std::vector<Vec3> tnorm(tris.size());
    for (size_t i = 0; i < tris.size(); ++i)
        tnorm[i] = tri_normal_d(pts[tris[i].v[0]], pts[tris[i].v[1]], pts[tris[i].v[2]]);
    // Dual graph: triangles joined by an edge whose dihedral is under
    // the crease threshold are one region.
    std::map<std::pair<uint32_t, uint32_t>, std::vector<int>> edge_tris;
    for (int i = 0; i < static_cast<int>(tris.size()); ++i) {
        for (int e = 0; e < 3; ++e) {
            uint32_t u = tris[i].v[e], w = tris[i].v[(e + 1) % 3];
            if (u == w) continue;
            edge_tris[{std::min(u, w), std::max(u, w)}].push_back(i);
        }
    }
    std::vector<std::vector<int>> adj(tris.size());
    for (const auto& kv : edge_tris) {
        if (kv.second.size() != 2) continue;
        int a = kv.second[0], b = kv.second[1];
        double d = static_cast<double>(dot(tnorm[a], tnorm[b]));
        d = std::max(-1.0, std::min(1.0, d));
        if (std::acos(d) < threshold) {
            adj[a].push_back(b);
            adj[b].push_back(a);
        }
    }
    std::vector<int> region(tris.size(), -1);
    int nregions = 0;
    for (size_t i = 0; i < tris.size(); ++i) {
        if (region[i] >= 0) continue;
        std::vector<int> stack = {static_cast<int>(i)};
        region[i] = nregions;
        while (!stack.empty()) {
            int cur = stack.back();
            stack.pop_back();
            for (int nb : adj[cur]) {
                if (region[nb] < 0) {
                    region[nb] = nregions;
                    stack.push_back(nb);
                }
            }
        }
        ++nregions;
    }
    struct RegionInfo {
        int tris = 0;
        Vec3 normal_sum{0, 0, 0};
        Vec3 centroid{0, 0, 0};
        double area = 0.0;
    };
    std::vector<RegionInfo> infos(nregions);
    for (size_t i = 0; i < tris.size(); ++i) {
        RegionInfo& r = infos[region[i]];
        ++r.tris;
        r.normal_sum = r.normal_sum + tnorm[i];
        Vec3 c = (pts[tris[i].v[0]] + pts[tris[i].v[1]] + pts[tris[i].v[2]]) / 3.0f;
        r.centroid = r.centroid + c;
        r.area += tri_area_d(pts[tris[i].v[0]], pts[tris[i].v[1]], pts[tris[i].v[2]]);
    }
    std::vector<int> rorder(nregions);
    for (int i = 0; i < nregions; ++i) rorder[i] = i;
    std::sort(rorder.begin(), rorder.end(),
              [&](int a, int b) { return infos[a].tris > infos[b].tris; });
    nlohmann::json regions = nlohmann::json::array();
    int total_tris = static_cast<int>(tris.size());
    for (int ri : rorder) {
        RegionInfo& r = infos[ri];
        Vec3 mean_n = r.normal_sum;
        double nl = static_cast<double>(length(mean_n));
        std::string label;
        if (nl < 0.5 * r.tris) {
            label = "curved region";
        } else {
            mean_n = mean_n / static_cast<float>(nl);
            double ax = std::abs(mean_n.x), ay = std::abs(mean_n.y), az = std::abs(mean_n.z);
            if (ax >= ay && ax >= az) label = mean_n.x > 0 ? "+x face" : "-x face";
            else if (ay >= ax && ay >= az) label = mean_n.y > 0 ? "+y face" : "-y face";
            else label = mean_n.z > 0 ? "+z face" : "-z face";
        }
        Vec3 ctr = r.centroid / static_cast<float>(std::max(1, r.tris));
        regions.push_back({{"region", ri},
                           {"label", label},
                           {"triangles", r.tris},
                           {"share", total_tris > 0
                                        ? static_cast<double>(r.tris) / total_tris
                                        : 0.0},
                           {"area", r.area},
                           {"centroid", vec3_json(ctr)},
                           {"mean_normal", vec3_json(mean_n)}});
    }
    nlohmann::json data = {{"mesh", mesh_label(scene, ni)},
                           {"total_triangles", total_tris},
                           {"regions", regions},
                           {"region_count", nregions},
                           {"crease_deg", threshold_deg}};
    return ok_result("poly attribution for " + mesh_label(scene, ni) + ": " +
                         std::to_string(nregions) + " region(s), largest " +
                         std::to_string(infos[rorder[0]].tris) + " triangles",
                     data);
}

// ---------------------------------------------------------------------------
// G07 — cost per pixel
// ---------------------------------------------------------------------------

GeoResult geo_cost_per_pixel_op(Scene& scene, const nlohmann::json& op) {
    std::vector<int> nodes;
    std::string err;
    if (!resolve_mesh_filter(scene, op, nodes, err)) return fail_result(err);
    if (nodes.empty()) return fail_result("geo_cost_per_pixel: scene has no meshes");
    if (nodes.size() > 1)
        return fail_result("geo_cost_per_pixel: names one mesh; pass 'mesh'");
    int res = static_cast<int>(json_int(op, "resolution", 64));
    if (res < 8 || res > 512)
        return fail_result("geo_cost_per_pixel: resolution must be in [8, 512]");
    int ni = nodes[0];
    const Mesh& m = scene.meshes[scene.nodes[ni].mesh];
    std::vector<Vec3> pts = world_positions(scene, ni);
    RasterResult r = rasterize_views(pts, m, res, false);
    nlohmann::json views = nlohmann::json::array();
    const char* names[6] = {"+x", "-x", "+y", "-y", "+z", "-z"};
    for (size_t i = 0; i < r.views.size(); ++i) {
        int vis = 0;
        for (char c : r.views[i].tri_visible)
            if (c) ++vis;
        views.push_back({{"view", names[i]},
                         {"covered_pixels", r.views[i].covered},
                         {"visible_triangles", vis}});
    }
    double cpp = r.covered_pixels > 0
                     ? static_cast<double>(r.total_tris) / r.covered_pixels
                     : 0.0;
    double ppv = r.visible_tris > 0
                     ? static_cast<double>(r.covered_pixels) / r.visible_tris
                     : 0.0;
    nlohmann::json data = {
        {"mesh", mesh_label(scene, ni)},
        {"resolution", res},
        {"views", views},
        {"view_count", 6},
        {"total_triangles", r.total_tris},
        {"visible_triangles", r.visible_tris},
        {"invisible_triangles", r.total_tris - r.visible_tris},
        {"visible_fraction", r.total_tris > 0
                                 ? static_cast<double>(r.visible_tris) / r.total_tris
                                 : 0.0},
        {"covered_pixels", r.covered_pixels},
        {"triangles_per_visible_pixel", cpp},
        {"pixels_per_visible_triangle", ppv},
        {"method", "orthographic software rasterizer, 6 axis views, z-buffered"},
    };
    return ok_result("cost per pixel for " + mesh_label(scene, ni) + ": " +
                         std::to_string(r.total_tris) + " triangles over " +
                         std::to_string(r.covered_pixels) + " covered pixels = " +
                         std::to_string(cpp) + " triangles per visible pixel",
                     data);
}

// ---------------------------------------------------------------------------
// G08 — silhouette decimate
// ---------------------------------------------------------------------------

GeoResult geo_silhouette_decimate_op(Scene& scene, const nlohmann::json& op) {
    std::vector<int> nodes;
    std::string err;
    if (!resolve_mesh_filter(scene, op, nodes, err)) return fail_result(err);
    if (nodes.empty()) return fail_result("geo_silhouette_decimate: scene has no meshes");
    if (nodes.size() > 1)
        return fail_result("geo_silhouette_decimate: names one mesh; pass 'mesh'");
    double ratio = json_num(op, "ratio", 0.5);
    if (!(ratio > 0.0) || ratio >= 1.0)
        return fail_result("geo_silhouette_decimate: ratio must be in (0, 1)");
    double min_iou = json_num(op, "min_iou", 0.95);
    if (min_iou < 0.0 || min_iou > 1.0)
        return fail_result("geo_silhouette_decimate: min_iou must be in [0, 1]");
    double min_ratio = json_num(op, "min_ratio", 0.05);
    if (min_ratio <= 0.0 || min_ratio >= ratio)
        return fail_result("geo_silhouette_decimate: min_ratio must be in (0, ratio)");
    int res = static_cast<int>(json_int(op, "resolution", 64));
    if (res < 8 || res > 512)
        return fail_result("geo_silhouette_decimate: resolution must be in [8, 512]");
    int ni = nodes[0];
    Mesh& m = scene.meshes[scene.nodes[ni].mesh];
    int boundary, nonmanifold, degenerate, dup, nonfinite, flipped;
    {
        std::vector<Vec3> pts = world_positions(scene, ni);
        defect_counts(m, pts, boundary, nonmanifold, degenerate, dup, nonfinite, flipped);
    }
    if (boundary > 0 || nonmanifold > 0)
        return fail_result("geo_silhouette_decimate: mesh '" + mesh_label(scene, ni) +
                           "' is not a closed surface (" + std::to_string(boundary) +
                           " boundary, " + std::to_string(nonmanifold) +
                           " non-manifold edges); fix it first");
    int tris_before = mesh_triangle_count(m);
    RasterResult base = rasterize_views(m.positions, m, res, false);
    // Try the requested ratio, then gentler ones, until the
    // silhouette IoU meets the threshold. The best attempt is kept
    // even when nothing meets it — and reported as such.
    Mesh best = m;
    double best_iou = -1.0;
    double best_ratio = ratio;
    int best_tris = tris_before;
    bool met = false;
    double r = ratio;
    int attempts = 0;
    while (true) {
        ++attempts;
        Mesh trial = m;
        if (!decimate_qem(trial, static_cast<float>(r), 20000)) break;
        RasterResult rr = rasterize_views(trial.positions, trial, res, false);
        double iou = silhouette_iou(base, rr);
        int ttris = mesh_triangle_count(trial);
        if (iou > best_iou) {
            best_iou = iou;
            best = trial;
            best_ratio = r;
            best_tris = ttris;
        }
        if (iou >= min_iou) {
            met = true;
            break;
        }
        if (r <= min_ratio + 1e-9) break;
        r = std::max(min_ratio, r * 0.7);
    }
    if (best_iou < 0.0)
        return fail_result("geo_silhouette_decimate: no valid collapse found");
    m = best;
    mesh_sync_render(m);
    nlohmann::json data = {
        {"mesh", mesh_label(scene, ni)},
        {"triangles_before", tris_before},
        {"triangles_after", best_tris},
        {"ratio_requested", ratio},
        {"ratio_used", best_ratio},
        {"silhouette_iou", best_iou},
        {"min_iou", min_iou},
        {"threshold_met", met},
        {"attempts", attempts},
        {"resolution", res},
    };
    return ok_result("silhouette decimate " + mesh_label(scene, ni) + ": " +
                         std::to_string(tris_before) + " -> " +
                         std::to_string(best_tris) + " triangles at ratio " +
                         std::to_string(best_ratio) + ", silhouette IoU " +
                         std::to_string(best_iou) + (met ? " (threshold met)"
                                                         : " (threshold NOT met)"),
                     data);
}

// ---------------------------------------------------------------------------
// G09 — LOD autorepair
// ---------------------------------------------------------------------------

GeoResult geo_lod_autorepair_op(Scene& scene, const nlohmann::json& op) {
    std::vector<int> nodes;
    std::string err;
    if (!resolve_mesh_filter(scene, op, nodes, err)) return fail_result(err);
    if (nodes.empty()) return fail_result("geo_lod_autorepair: scene has no meshes");
    nlohmann::json levels_out = nlohmann::json::array();
    int meshes_repaired = 0;
    for (int ni : nodes) {
        Mesh& m = scene.meshes[scene.nodes[ni].mesh];
        if (m.lods.empty()) continue;
        // LOD0 reference triangles, for flip detection.
        std::vector<Tri> ref_tris = triangulate(m);
        std::vector<Vec3> ref_norm;
        std::vector<Vec3> ref_ctr;
        for (const Tri& t : ref_tris) {
            ref_norm.push_back(tri_normal_d(m.positions[t.v[0]], m.positions[t.v[1]],
                                            m.positions[t.v[2]]));
            Vec3 c = (m.positions[t.v[0]] + m.positions[t.v[1]] + m.positions[t.v[2]]) /
                     3.0f;
            ref_ctr.push_back(c);
        }
        for (size_t li = 0; li < m.lods.size(); ++li) {
            LodLevel& lvl = m.lods[li];
            Mesh tmp;
            tmp.name = m.name;
            tmp.positions = lvl.positions;
            tmp.faces = lvl.faces;
            int tris_before = mesh_triangle_count(tmp);
            int boundary, nonmanifold, degenerate, dup, nonfinite, flipped;
            defect_counts(tmp, tmp.positions, boundary, nonmanifold, degenerate, dup,
                          nonfinite, flipped);
            int holes_fixed = 0;
            if (boundary > 0) {
                std::vector<int> new_sel;
                int faces_before = static_cast<int>(tmp.faces.size());
                if (fill_loops(tmp, {}, new_sel))
                    holes_fixed = static_cast<int>(tmp.faces.size()) - faces_before;
            }
            // Flips: a level face whose normal opposes the nearest
            // LOD0 triangle's normal is wound backwards. The count
            // reported is this comparison's count, so found and fixed
            // agree; the centroid test above only feeds the survey.
            std::vector<int> flip_faces_idx;
            {
                std::vector<Tri> ltris = triangulate(tmp);
                for (const Tri& t : ltris) {
                    Vec3 n = tri_normal_d(tmp.positions[t.v[0]], tmp.positions[t.v[1]],
                                          tmp.positions[t.v[2]]);
                    if (length(n) < 0.5f) continue;
                    Vec3 c = (tmp.positions[t.v[0]] + tmp.positions[t.v[1]] +
                              tmp.positions[t.v[2]]) /
                             3.0f;
                    double best = 1e30;
                    int best_i = -1;
                    for (size_t i = 0; i < ref_ctr.size(); ++i) {
                        double d = static_cast<double>(length(c - ref_ctr[i]));
                        if (d < best) {
                            best = d;
                            best_i = static_cast<int>(i);
                        }
                    }
                    if (best_i >= 0 && dot(n, ref_norm[best_i]) < 0.0f)
                        flip_faces_idx.push_back(t.face);
                }
            }
            std::sort(flip_faces_idx.begin(), flip_faces_idx.end());
            flip_faces_idx.erase(
                std::unique(flip_faces_idx.begin(), flip_faces_idx.end()),
                flip_faces_idx.end());
            int flips_found = static_cast<int>(flip_faces_idx.size());
            int flips_fixed = 0;
            if (!flip_faces_idx.empty()) {
                if (flip_faces(tmp, flip_faces_idx))
                    flips_fixed = static_cast<int>(flip_faces_idx.size());
            }
            bool changed = holes_fixed > 0 || flips_fixed > 0;
            bool uvs_dropped = false;
            if (changed) {
                // A repaired level's corner attributes no longer match
                // its faces: a filled face has no authored UVs, so the
                // level drops its corner attributes rather than writing
                // placeholder UVs. A level that had no UVs loses nothing.
                if (!lvl.corner_attr.empty() || lvl.has_uv) {
                    lvl.corner_attr.clear();
                    lvl.has_uv = false;
                    uvs_dropped = true;
                }
                lvl.positions = tmp.positions;
                lvl.faces = tmp.faces;
                ++meshes_repaired;
            }
            levels_out.push_back({{"mesh", mesh_label(scene, ni)},
                                  {"level", static_cast<int>(li)},
                                  {"triangles_before", tris_before},
                                  {"triangles_after", mesh_triangle_count(tmp)},
                                  {"holes_found", boundary},
                                  {"holes_fixed", holes_fixed},
                                  {"flips_found", flips_found},
                                  {"flips_fixed", flips_fixed},
                                  {"uvs_dropped", uvs_dropped}});
        }
    }
    if (levels_out.empty())
        return fail_result("geo_lod_autorepair: no mesh in scope has LOD levels");
    nlohmann::json data = {{"levels", levels_out}, {"meshes_repaired", meshes_repaired}};
    return ok_result("LOD autorepair: " + std::to_string(levels_out.size()) +
                         " level(s) checked, " + std::to_string(meshes_repaired) +
                         " mesh(es) repaired",
                     data);
}

// ---------------------------------------------------------------------------
// G10 — symmetry detect
// ---------------------------------------------------------------------------

struct SymmetryCandidate {
    int axis = 0;       // 0=x, 1=y, 2=z plane normal
    double offset = 0.0;  // plane position along the axis
    std::string through;  // "centroid" or "bbox_center"
    double mean_error = 0.0;
    double score = 0.0;  // mean error / bbox diagonal
};

SymmetryCandidate symmetry_score(const std::vector<Vec3>& pts, int axis, double offset,
                                 int sample_cap) {
    SymmetryCandidate c;
    c.axis = axis;
    c.offset = offset;
    // Mirror each sampled vertex across the plane and measure the
    // distance to the nearest real vertex. Brute force over the
    // sample; the cap keeps a dense mesh from going quadratic.
    int n = static_cast<int>(pts.size());
    int step = 1;
    if (n > sample_cap) step = n / sample_cap;
    double total = 0.0;
    int count = 0;
    double lo[3], hi[3];
    bounds_of(pts, lo, hi);
    double diag = std::sqrt((hi[0] - lo[0]) * (hi[0] - lo[0]) +
                            (hi[1] - lo[1]) * (hi[1] - lo[1]) +
                            (hi[2] - lo[2]) * (hi[2] - lo[2]));
    for (int i = 0; i < n; i += step) {
        Vec3 p = pts[i];
        double coord = axis == 0 ? p.x : (axis == 1 ? p.y : p.z);
        Vec3 mirrored = p;
        double mc = 2.0 * offset - coord;
        if (axis == 0) mirrored.x = static_cast<float>(mc);
        else if (axis == 1) mirrored.y = static_cast<float>(mc);
        else mirrored.z = static_cast<float>(mc);
        double best = 1e30;
        for (const Vec3& q : pts) {
            double d = static_cast<double>(length(mirrored - q));
            if (d < best) best = d;
        }
        total += best;
        ++count;
    }
    c.mean_error = count > 0 ? total / count : 0.0;
    c.score = diag > 1e-12 ? c.mean_error / diag : 0.0;
    return c;
}

GeoResult geo_symmetry_detect_op(Scene& scene, const nlohmann::json& op) {
    std::vector<int> nodes;
    std::string err;
    if (!resolve_mesh_filter(scene, op, nodes, err)) return fail_result(err);
    if (nodes.empty()) return fail_result("geo_symmetry_detect: scene has no meshes");
    if (nodes.size() > 1)
        return fail_result("geo_symmetry_detect: names one mesh; pass 'mesh'");
    double tolerance = json_num(op, "tolerance", 0.02);
    int ni = nodes[0];
    const Mesh& m = scene.meshes[scene.nodes[ni].mesh];
    std::vector<Vec3> pts = world_positions(scene, ni);
    Vec3 c = mesh_centroid(m);
    double lo[3], hi[3];
    bounds_of(pts, lo, hi);
    std::vector<SymmetryCandidate> cands;
    for (int axis = 0; axis < 3; ++axis) {
        double centroid_off = axis == 0 ? c.x : (axis == 1 ? c.y : c.z);
        double bbox_off = 0.5 * (lo[axis] + hi[axis]);
        SymmetryCandidate a = symmetry_score(pts, axis, centroid_off, 2000);
        a.through = "centroid";
        cands.push_back(a);
        SymmetryCandidate b = symmetry_score(pts, axis, bbox_off, 2000);
        b.through = "bbox_center";
        cands.push_back(b);
    }
    std::sort(cands.begin(), cands.end(),
              [](const SymmetryCandidate& a, const SymmetryCandidate& b) {
                  return a.score < b.score;
              });
    const SymmetryCandidate& best = cands[0];
    const char* axis_names[3] = {"x", "y", "z"};
    nlohmann::json all = nlohmann::json::array();
    for (const auto& cd : cands) {
        all.push_back({{"plane", std::string(axis_names[cd.axis]) + " = " +
                                     std::to_string(cd.offset)},
                       {"axis", axis_names[cd.axis]},
                       {"offset", cd.offset},
                       {"through", cd.through},
                       {"mean_error", cd.mean_error},
                       {"score", cd.score}});
    }
    bool symmetric = best.score <= tolerance;
    nlohmann::json data = {
        {"mesh", mesh_label(scene, ni)},
        {"symmetric", symmetric},
        {"tolerance", tolerance},
        {"best_plane", std::string(axis_names[best.axis]) + " = " + std::to_string(best.offset)},
        {"best_axis", axis_names[best.axis]},
        {"best_offset", best.offset},
        {"best_through", best.through},
        {"best_score", best.score},
        {"best_mean_error", best.mean_error},
        {"candidates", all},
    };
    return ok_result(std::string("symmetry detect for ") + mesh_label(scene, ni) + ": " +
                         (symmetric ? "symmetric about " +
                                          std::string(axis_names[best.axis]) + " = " +
                                          std::to_string(best.offset) + " (score " +
                                          std::to_string(best.score) + ")"
                                    : "no symmetry plane within tolerance (best score " +
                                          std::to_string(best.score) + ")"),
                     data);
}

// ---------------------------------------------------------------------------
// G11 — symmetry repair
// ---------------------------------------------------------------------------

GeoResult geo_symmetry_repair_op(Scene& scene, const nlohmann::json& op) {
    std::vector<int> nodes;
    std::string err;
    if (!resolve_mesh_filter(scene, op, nodes, err)) return fail_result(err);
    if (nodes.empty()) return fail_result("geo_symmetry_repair: scene has no meshes");
    if (nodes.size() > 1)
        return fail_result("geo_symmetry_repair: names one mesh; pass 'mesh'");
    double tolerance_frac = json_num(op, "tolerance", 0.05);
    int ni = nodes[0];
    Mesh& m = scene.meshes[scene.nodes[ni].mesh];
    std::vector<Vec3> pts = world_positions(scene, ni);
    // Detect the plane first, in local space: world positions equal
    // local positions here only for identity transforms, so detect on
    // the local positions and repair the local positions.
    std::vector<Vec3>& local = m.positions;
    Vec3 c = mesh_centroid(m);
    double lo[3], hi[3];
    bounds_of(local, lo, hi);
    std::vector<SymmetryCandidate> cands;
    for (int axis = 0; axis < 3; ++axis) {
        double centroid_off = axis == 0 ? c.x : (axis == 1 ? c.y : c.z);
        double bbox_off = 0.5 * (lo[axis] + hi[axis]);
        SymmetryCandidate a = symmetry_score(local, axis, centroid_off, 2000);
        a.through = "centroid";
        cands.push_back(a);
        SymmetryCandidate b = symmetry_score(local, axis, bbox_off, 2000);
        b.through = "bbox_center";
        cands.push_back(b);
    }
    std::sort(cands.begin(), cands.end(),
              [](const SymmetryCandidate& a, const SymmetryCandidate& b) {
                  return a.score < b.score;
              });
    const SymmetryCandidate& best = cands[0];
    double diag = std::sqrt((hi[0] - lo[0]) * (hi[0] - lo[0]) +
                            (hi[1] - lo[1]) * (hi[1] - lo[1]) +
                            (hi[2] - lo[2]) * (hi[2] - lo[2]));
    double tol = tolerance_frac * diag;
    int axis = best.axis;
    double offset = best.offset;
    // Pair each vertex with its mirror counterpart: the nearest
    // vertex to its mirrored position, within tolerance. Paired
    // vertices are averaged (one mirrored onto the other); unpaired
    // vertices are left alone and counted.
    int paired = 0, unpaired = 0;
    double max_move = 0.0;
    std::vector<char> done(local.size(), 0);
    for (size_t i = 0; i < local.size(); ++i) {
        if (done[i]) continue;
        Vec3 p = local[i];
        double coord = axis == 0 ? p.x : (axis == 1 ? p.y : p.z);
        Vec3 mirrored = p;
        double mc = 2.0 * offset - coord;
        if (axis == 0) mirrored.x = static_cast<float>(mc);
        else if (axis == 1) mirrored.y = static_cast<float>(mc);
        else mirrored.z = static_cast<float>(mc);
        int best_j = -1;
        double best_d = 1e30;
        for (size_t j = 0; j < local.size(); ++j) {
            if (j == i || done[j]) continue;
            double d = static_cast<double>(length(mirrored - local[j]));
            if (d < best_d) {
                best_d = d;
                best_j = static_cast<int>(j);
            }
        }
        if (best_j < 0 || best_d > tol) {
            ++unpaired;
            done[i] = 1;
            continue;
        }
        // Average the pair in mirror space: the midpoint of p and
        // the mirror of its counterpart.
        Vec3 q = local[best_j];
        double qcoord = axis == 0 ? q.x : (axis == 1 ? q.y : q.z);
        Vec3 qmir = q;
        double qmc = 2.0 * offset - qcoord;
        if (axis == 0) qmir.x = static_cast<float>(qmc);
        else if (axis == 1) qmir.y = static_cast<float>(qmc);
        else qmir.z = static_cast<float>(qmc);
        Vec3 avg = (p + qmir) * 0.5f;
        Vec3 avg_mir = avg;
        double acoord = axis == 0 ? avg.x : (axis == 1 ? avg.y : avg.z);
        double amc = 2.0 * offset - acoord;
        if (axis == 0) avg_mir.x = static_cast<float>(amc);
        else if (axis == 1) avg_mir.y = static_cast<float>(amc);
        else avg_mir.z = static_cast<float>(amc);
        max_move = std::max(max_move, static_cast<double>(length(avg - p)));
        max_move = std::max(max_move, static_cast<double>(length(avg_mir - q)));
        local[i] = avg;
        local[best_j] = avg_mir;
        done[i] = 1;
        done[best_j] = 1;
        paired += 2;
    }
    mesh_sync_render(m);
    (void)pts;
    const char* axis_names[3] = {"x", "y", "z"};
    nlohmann::json data = {
        {"mesh", mesh_label(scene, ni)},
        {"plane", std::string(axis_names[axis]) + " = " + std::to_string(offset)},
        {"axis", axis_names[axis]},
        {"offset", offset},
        {"plane_score", best.score},
        {"tolerance", tolerance_frac},
        {"tolerance_world", tol},
        {"vertices_paired", paired},
        {"vertices_unpaired", unpaired},
        {"max_move", max_move},
    };
    return ok_result("symmetry repair for " + mesh_label(scene, ni) + ": " +
                         std::to_string(paired) + " vertices paired and averaged, " +
                         std::to_string(unpaired) + " unpaired (left alone), max move " +
                         std::to_string(max_move),
                     data);
}

// ---------------------------------------------------------------------------
// G12 — anomaly
// ---------------------------------------------------------------------------

GeoResult geo_anomaly_op(Scene& scene, const nlohmann::json& op) {
    std::vector<int> nodes;
    std::string err;
    if (!resolve_mesh_filter(scene, op, nodes, err)) return fail_result(err);
    if (nodes.empty()) return fail_result("geo_anomaly: scene has no meshes");
    if (nodes.size() > 1)
        return fail_result("geo_anomaly: names one mesh; pass 'mesh'");
    double spike_factor = json_num(op, "spike_factor", 3.0);
    int ni = nodes[0];
    const Mesh& m = scene.meshes[scene.nodes[ni].mesh];
    std::vector<Vec3> pts = world_positions(scene, ni);
    int boundary, nonmanifold, degenerate, dup, nonfinite, flipped;
    defect_counts(m, pts, boundary, nonmanifold, degenerate, dup, nonfinite, flipped);
    // Mean edge length, for the spike scale.
    double mean_edge = 0.0;
    int edge_n = 0;
    {
        auto census = edge_census(m);
        for (const auto& kv : census) {
            mean_edge += static_cast<double>(length(pts[kv.first.first] - pts[kv.first.second]));
            ++edge_n;
        }
    }
    if (edge_n > 0) mean_edge /= edge_n;
    // Spikes: a vertex far from the centroid of its 1-ring.
    std::vector<std::vector<int>> ring(pts.size());
    {
        auto census = edge_census(m);
        for (const auto& kv : census) {
            ring[kv.first.first].push_back(static_cast<int>(kv.first.second));
            ring[kv.first.second].push_back(static_cast<int>(kv.first.first));
        }
    }
    nlohmann::json spikes = nlohmann::json::array();
    for (size_t i = 0; i < pts.size(); ++i) {
        if (ring[i].empty()) continue;
        Vec3 c{0, 0, 0};
        for (int nb : ring[i]) c = c + pts[nb];
        c = c / static_cast<float>(ring[i].size());
        double d = static_cast<double>(length(pts[i] - c));
        if (mean_edge > 1e-12 && d > spike_factor * mean_edge) {
            spikes.push_back({{"vertex", static_cast<int>(i)},
                              {"position", vec3_json(pts[i])},
                              {"ring_distance", d},
                              {"ring_mean_edge", mean_edge}});
        }
    }
    // Pinches: a vertex where two triangles meet at only that vertex
    // with a sharp included angle — measured as a vertex whose
    // 1-ring has a gap: two neighbours at nearly the same position
    // but not connected by an edge. Counted honestly as candidate
    // pinches with the neighbour pair named.
    nlohmann::json pinches = nlohmann::json::array();
    {
        std::set<std::pair<uint32_t, uint32_t>> edges;
        auto census = edge_census(m);
        for (const auto& kv : census) edges.insert(kv.first);
        for (size_t i = 0; i < pts.size(); ++i) {
            if (ring[i].size() < 4) continue;
            for (size_t a = 0; a < ring[i].size(); ++a) {
                for (size_t b = a + 1; b < ring[i].size(); ++b) {
                    int va = ring[i][a], vb = ring[i][b];
                    if (va == vb) continue;
                    double d = static_cast<double>(length(pts[va] - pts[vb]));
                    auto key = std::make_pair(std::min<uint32_t>(va, vb),
                                              std::max<uint32_t>(va, vb));
                    if (d < 0.25 * mean_edge && edges.find(key) == edges.end()) {
                        pinches.push_back({{"vertex", static_cast<int>(i)},
                                           {"neighbours", {va, vb}},
                                           {"distance", d}});
                        break;
                    }
                }
                if (!pinches.empty() &&
                    pinches.back()["vertex"].get<int>() == static_cast<int>(i))
                    break;
            }
        }
    }
    // Self-intersection: triangle-triangle intersection with a
    // bounding-box prefilter. Pairs sharing a vertex or an edge are
    // skipped — adjacency is not intersection.
    nlohmann::json selfx = nlohmann::json::array();
    {
        std::vector<Tri> tris = triangulate(m);
        auto seg_tri = [](Vec3 p, Vec3 q, Vec3 a, Vec3 b, Vec3 c) {
            // Moller-Trumbore on segment pq against triangle abc.
            Vec3 e1 = b - a, e2 = c - a;
            Vec3 d = q - p;
            Vec3 pv = cross(d, e2);
            double det = static_cast<double>(dot(e1, pv));
            if (std::abs(det) < 1e-12) return false;
            double inv = 1.0 / det;
            Vec3 tv = p - a;
            double u = static_cast<double>(dot(tv, pv)) * inv;
            if (u < -1e-9 || u > 1.0 + 1e-9) return false;
            Vec3 qv = cross(tv, e1);
            double v = static_cast<double>(dot(d, qv)) * inv;
            if (v < -1e-9 || u + v > 1.0 + 1e-9) return false;
            double t = static_cast<double>(dot(e2, qv)) * inv;
            return t > 1e-9 && t < 1.0 - 1e-9;
        };
        long long checked = 0;
        const long long cap = 200000;
        for (size_t i = 0; i < tris.size() && checked < cap; ++i) {
            double alo[3], ahi[3];
            {
                std::vector<Vec3> tp = {pts[tris[i].v[0]], pts[tris[i].v[1]],
                                        pts[tris[i].v[2]]};
                bounds_of(tp, alo, ahi);
            }
            for (size_t j = i + 1; j < tris.size() && checked < cap; ++j) {
                // Shared vertex or edge: adjacent, not intersecting.
                bool shared = false;
                for (int a = 0; a < 3 && !shared; ++a)
                    for (int b = 0; b < 3 && !shared; ++b)
                        if (tris[i].v[a] == tris[j].v[b]) shared = true;
                if (shared) continue;
                double blo[3], bhi[3];
                {
                    std::vector<Vec3> tp = {pts[tris[j].v[0]], pts[tris[j].v[1]],
                                            pts[tris[j].v[2]]};
                    bounds_of(tp, blo, bhi);
                }
                bool overlap = true;
                for (int a = 0; a < 3; ++a)
                    if (ahi[a] < blo[a] || bhi[a] < alo[a]) overlap = false;
                if (!overlap) continue;
                ++checked;
                Vec3 a0 = pts[tris[j].v[0]], a1 = pts[tris[j].v[1]], a2 = pts[tris[j].v[2]];
                bool hit = false;
                for (int e = 0; e < 3 && !hit; ++e) {
                    Vec3 p0 = pts[tris[i].v[e]], p1 = pts[tris[i].v[(e + 1) % 3]];
                    if (seg_tri(p0, p1, a0, a1, a2)) hit = true;
                }
                if (hit && selfx.size() < 20)
                    selfx.push_back({{"tri_a", static_cast<int>(i)},
                                     {"tri_b", static_cast<int>(j)}});
            }
        }
    }
    nlohmann::json data = {
        {"mesh", mesh_label(scene, ni)},
        {"spike_factor", spike_factor},
        {"spikes", spikes},
        {"spike_count", static_cast<int>(spikes.size())},
        {"pinches", pinches},
        {"pinch_count", static_cast<int>(pinches.size())},
        {"self_intersections", selfx},
        {"self_intersection_count", static_cast<int>(selfx.size())},
        {"flipped_faces", flipped},
        {"nonmanifold_edges", nonmanifold},
        {"degenerate_faces", degenerate},
        {"boundary_edges", boundary},
    };
    return ok_result("anomaly scan for " + mesh_label(scene, ni) + ": " +
                         std::to_string(spikes.size()) + " spike(s), " +
                         std::to_string(pinches.size()) + " pinch(es), " +
                         std::to_string(selfx.size()) + " self-intersection(s), " +
                         std::to_string(flipped) + " flipped face(s)",
                     data);
}

// ---------------------------------------------------------------------------
// G13 — health score
// ---------------------------------------------------------------------------

GeoResult geo_health_score_op(Scene& scene, const nlohmann::json& op) {
    std::vector<int> nodes;
    std::string err;
    if (!resolve_mesh_filter(scene, op, nodes, err)) return fail_result(err);
    if (nodes.empty()) return fail_result("geo_health_score: scene has no meshes");
    if (nodes.size() > 1)
        return fail_result("geo_health_score: names one mesh; pass 'mesh'");
    int ni = nodes[0];
    const Mesh& m = scene.meshes[scene.nodes[ni].mesh];
    std::vector<Vec3> pts = world_positions(scene, ni);
    int boundary, nonmanifold, degenerate, dup, nonfinite, flipped;
    defect_counts(m, pts, boundary, nonmanifold, degenerate, dup, nonfinite, flipped);
    int tris = mesh_triangle_count(m);
    double score = 1.0;
    nlohmann::json reasons = nlohmann::json::array();
    auto deduct = [&](const char* code, double amount, const std::string& why) {
        if (amount <= 0.0) return;
        score -= amount;
        reasons.push_back({{"code", code}, {"deduction", amount}, {"reason", why}});
    };
    if (tris > 0) {
        deduct("holes", std::min(0.30, 0.05 * boundary),
               std::to_string(boundary) + " boundary edge(s)");
        deduct("nonmanifold", std::min(0.30, 0.05 * nonmanifold),
               std::to_string(nonmanifold) + " non-manifold edge(s)");
        deduct("degenerate", std::min(0.20, 0.02 * degenerate),
               std::to_string(degenerate) + " degenerate face(s)");
        deduct("flipped", std::min(0.20, 0.02 * flipped),
               std::to_string(flipped) + " flipped face(s)");
        deduct("duplicate_vertices", std::min(0.10, 0.01 * dup),
               std::to_string(dup) + " duplicate vertices");
        deduct("nonfinite", 0.50 * nonfinite,
               std::to_string(nonfinite) + " non-finite vertices");
    }
    if (!m.has_uv) deduct("no_uvs", 0.05, "mesh has no UVs");
    if (m.lods.empty()) deduct("no_lods", 0.05, "mesh has no LOD levels");
    // UV overlap, measured the same way the gate measures it.
    if (m.has_uv) {
        UvQuality q = uv_quality(m);
        if (q.ok && q.overlap_fraction > 0.1)
            deduct("uv_overlap", std::min(0.15, q.overlap_fraction * 0.15),
                   "UV overlap fraction " + std::to_string(q.overlap_fraction));
    }
    score = clamp01(score);
    std::string grade = score >= 0.95 ? "excellent" : score >= 0.8 ? "good"
                        : score >= 0.6 ? "fair" : score >= 0.4 ? "poor" : "critical";
    nlohmann::json data = {
        {"mesh", mesh_label(scene, ni)},
        {"health", score},
        {"grade", grade},
        {"triangles", tris},
        {"boundary_edges", boundary},
        {"nonmanifold_edges", nonmanifold},
        {"degenerate_faces", degenerate},
        {"duplicate_vertices", dup},
        {"nonfinite_vertices", nonfinite},
        {"flipped_faces", flipped},
        {"has_uv", m.has_uv},
        {"lod_levels", static_cast<int>(m.lods.size())},
        {"deductions", reasons},
        {"weights", {{"holes", "0.05 per boundary edge, max 0.30"},
                     {"nonmanifold", "0.05 per edge, max 0.30"},
                     {"degenerate", "0.02 per face, max 0.20"},
                     {"flipped", "0.02 per face, max 0.20"},
                     {"duplicate_vertices", "0.01 per vertex, max 0.10"},
                     {"nonfinite", "0.50 per vertex"},
                     {"no_uvs", "0.05"},
                     {"no_lods", "0.05"},
                     {"uv_overlap", "overlap fraction x 0.15, max 0.15"}}},
    };
    return ok_result("health score for " + mesh_label(scene, ni) + ": " +
                         std::to_string(score) + " (" + grade + ")",
                     data);
}

// ---------------------------------------------------------------------------
// G14 — budget allocate
// ---------------------------------------------------------------------------

GeoResult geo_budget_allocate_op(Scene& scene, const nlohmann::json& op) {
    if (!op.contains("total_tris") || !op["total_tris"].is_number_integer())
        return fail_result("geo_budget_allocate: needs 'total_tris' (integer)");
    long long total_budget = op["total_tris"].get<long long>();
    if (total_budget < 1)
        return fail_result("geo_budget_allocate: total_tris must be >= 1");
    bool apply = json_bool(op, "apply", false);
    long long floor_tris = json_int(op, "floor_tris", 12);
    int res = static_cast<int>(json_int(op, "resolution", 64));
    if (res < 8 || res > 512)
        return fail_result("geo_budget_allocate: resolution must be in [8, 512]");
    std::vector<int> nodes = mesh_nodes(scene);
    if (nodes.empty()) return fail_result("geo_budget_allocate: scene has no meshes");
    struct Plan {
        int ni;
        int current;
        int covered;
        double share;
        long long target;
        std::string action;
    };
    std::vector<Plan> plans;
    long long total_covered = 0;
    long long total_current = 0;
    for (int ni : nodes) {
        const Mesh& m = scene.meshes[scene.nodes[ni].mesh];
        std::vector<Vec3> pts = world_positions(scene, ni);
        RasterResult r = rasterize_views(pts, m, res, false);
        plans.push_back({ni, mesh_triangle_count(m), r.covered_pixels, 0.0, 0, ""});
        total_covered += r.covered_pixels;
        total_current += plans.back().current;
    }
    // Floor first, then the remainder by visibility share. A mesh
    // already under its allocation keeps its triangles and its unused
    // budget flows back to the meshes still over theirs (one pass).
    long long remaining = total_budget;
    for (auto& p : plans) {
        p.target = std::min<long long>(p.current, floor_tris);
        remaining -= p.target;
    }
    if (remaining < 0) remaining = 0;
    for (auto& p : plans) {
        p.share = total_covered > 0 ? static_cast<double>(p.covered) / total_covered
                                    : 1.0 / static_cast<double>(plans.size());
    }
    for (int pass = 0; pass < 2; ++pass) {
        long long pool = remaining;
        double share_sum = 0.0;
        for (const auto& p : plans)
            if (p.target < p.current) share_sum += p.share;
        if (share_sum <= 0.0 || pool <= 0) break;
        remaining = 0;
        for (auto& p : plans) {
            if (p.target >= p.current) continue;
            long long extra = static_cast<long long>(pool * (p.share / share_sum));
            long long want = p.target + extra;
            if (want >= p.current) {
                remaining += want - p.current;
                p.target = p.current;
            } else {
                p.target = want;
            }
        }
    }
    nlohmann::json plan_json = nlohmann::json::array();
    int applied = 0, skipped = 0;
    for (auto& p : plans) {
        Mesh& m = scene.meshes[scene.nodes[p.ni].mesh];
        if (p.target >= p.current) {
            p.action = "keep";
        } else if (!apply) {
            p.action = "decimate (plan only)";
        } else {
            int boundary, nonmanifold, degenerate, dup, nonfinite, flipped;
            std::vector<Vec3> pts = world_positions(scene, p.ni);
            defect_counts(m, pts, boundary, nonmanifold, degenerate, dup, nonfinite,
                          flipped);
            if (boundary > 0 || nonmanifold > 0) {
                p.action = "skip: not a closed surface";
                ++skipped;
            } else {
                double ratio = static_cast<double>(p.target) /
                               static_cast<double>(std::max(1, p.current));
                if (decimate_qem(m, static_cast<float>(ratio), 20000)) {
                    mesh_sync_render(m);
                    p.action = "decimated";
                    ++applied;
                } else {
                    p.action = "skip: decimate found no valid collapse";
                    ++skipped;
                }
            }
        }
        plan_json.push_back({{"mesh", mesh_label(scene, p.ni)},
                             {"current_tris", p.current},
                             {"visible_pixels", p.covered},
                             {"visibility_share", p.share},
                             {"target_tris", p.target},
                             {"action", p.action}});
    }
    nlohmann::json data = {{"total_tris", total_budget},
                           {"total_current_tris", total_current},
                           {"floor_tris", floor_tris},
                           {"applied", apply},
                           {"meshes_decimated", applied},
                           {"meshes_skipped", skipped},
                           {"plan", plan_json}};
    return ok_result("budget allocate: " + std::to_string(total_current) + " triangles over " +
                         std::to_string(plans.size()) + " mesh(es), budget " +
                         std::to_string(total_budget) +
                         (apply ? ", applied (" + std::to_string(applied) + " decimated, " +
                                     std::to_string(skipped) + " skipped)"
                               : ", plan only (pass \"apply\": true to decimate)"),
                     data);
}

// ---------------------------------------------------------------------------
// G15 — detail allocate
// ---------------------------------------------------------------------------

GeoResult geo_detail_allocate_op(Scene& scene, const nlohmann::json& op) {
    std::vector<int> nodes;
    std::string err;
    if (!resolve_mesh_filter(scene, op, nodes, err)) return fail_result(err);
    if (nodes.empty()) return fail_result("geo_detail_allocate: scene has no meshes");
    if (nodes.size() > 1)
        return fail_result("geo_detail_allocate: names one mesh; pass 'mesh'");
    long long texel_budget = json_int(op, "texels", 1048576);
    if (texel_budget < 1)
        return fail_result("geo_detail_allocate: texels must be >= 1");
    int res = static_cast<int>(json_int(op, "resolution", 64));
    if (res < 8 || res > 512)
        return fail_result("geo_detail_allocate: resolution must be in [8, 512]");
    int ni = nodes[0];
    const Mesh& m = scene.meshes[scene.nodes[ni].mesh];
    std::vector<Vec3> pts = world_positions(scene, ni);
    RasterResult r = rasterize_views(pts, m, res, false);
    std::vector<Tri> tris = triangulate(m);
    // Per-triangle visibility: fraction of the six views where it
    // covers at least one pixel.
    std::vector<double> vis(tris.size(), 0.0);
    for (const auto& vr : r.views)
        for (size_t i = 0; i < tris.size(); ++i)
            if (vr.tri_visible[i]) vis[i] += 1.0 / 6.0;
    std::vector<double> area(tris.size(), 0.0);
    double total_area = 0.0;
    for (size_t i = 0; i < tris.size(); ++i) {
        area[i] = tri_area_d(pts[tris[i].v[0]], pts[tris[i].v[1]], pts[tris[i].v[2]]);
        total_area += area[i];
    }
    // Weight: area times (0.25 + 0.75 * visibility), so an unseen
    // face still gets a quarter share — it may be seen from another
    // angle — while a face seen from every view gets full weight.
    std::vector<double> weight(tris.size(), 0.0);
    double total_weight = 0.0;
    for (size_t i = 0; i < tris.size(); ++i) {
        weight[i] = area[i] * (0.25 + 0.75 * vis[i]);
        total_weight += weight[i];
    }
    struct FaceAlloc {
        int tri;
        double texels;
        double visibility;
        double area;
    };
    std::vector<FaceAlloc> allocs;
    double mean_density = 0.0;
    int unseen = 0;
    for (size_t i = 0; i < tris.size(); ++i) {
        double tx = total_weight > 1e-12
                        ? static_cast<double>(texel_budget) * weight[i] / total_weight
                        : 0.0;
        allocs.push_back({static_cast<int>(i), tx, vis[i], area[i]});
        if (vis[i] <= 0.0) ++unseen;
    }
    if (total_area > 1e-12)
        mean_density = static_cast<double>(texel_budget) / total_area;
    std::sort(allocs.begin(), allocs.end(),
              [](const FaceAlloc& a, const FaceAlloc& b) { return a.texels > b.texels; });
    nlohmann::json top = nlohmann::json::array();
    for (size_t i = 0; i < std::min<size_t>(20, allocs.size()); ++i) {
        top.push_back({{"triangle", allocs[i].tri},
                       {"face", tris[allocs[i].tri].face},
                       {"recommended_texels", allocs[i].texels},
                       {"visibility", allocs[i].visibility},
                       {"area", allocs[i].area}});
    }
    nlohmann::json data = {
        {"mesh", mesh_label(scene, ni)},
        {"texel_budget", texel_budget},
        {"triangles", static_cast<int>(tris.size())},
        {"total_area", total_area},
        {"mean_texels_per_world_unit_sq", mean_density},
        {"unseen_triangles", unseen},
        {"top_allocations", top},
        {"weight_rule", "area * (0.25 + 0.75 * visibility over 6 axis views)"},
    };
    return ok_result("detail allocate for " + mesh_label(scene, ni) + ": " +
                         std::to_string(texel_budget) + " texels over " +
                         std::to_string(tris.size()) + " triangles, " +
                         std::to_string(unseen) + " unseen",
                     data);
}

// ---------------------------------------------------------------------------
// G16 — engine breakage (Unity rule table)
// ---------------------------------------------------------------------------

bool is_power_of_two(int n) { return n > 0 && (n & (n - 1)) == 0; }

GeoResult geo_engine_breakage_op(Scene& scene, const nlohmann::json& op) {
    std::string target = json_str(op, "target", "unity");
    if (target != "unity")
        return fail_result("geo_engine_breakage: only 'unity' is supported; '" + target +
                           "' has no rule table yet");
    std::vector<int> nodes = mesh_nodes(scene);
    if (nodes.empty()) return fail_result("geo_engine_breakage: scene has no meshes");
    nlohmann::json predictions = nlohmann::json::array();
    int fails = 0, warns = 0;
    auto predict = [&](const std::string& mesh, const std::string& severity,
                       const std::string& complaint, const std::string& measured,
                       const std::string& fix_op, const nlohmann::json& fix_params,
                       bool fixable) {
        if (severity == "fail") ++fails;
        else ++warns;
        predictions.push_back({{"engine", "unity"},
                               {"mesh", mesh},
                               {"severity", severity},
                               {"complaint", complaint},
                               {"measured", measured},
                               {"fix_op", fixable ? nlohmann::json(fix_op)
                                                  : nlohmann::json(nullptr)},
                               {"fix_params", fix_params},
                               {"fixable", fixable}});
    };
    for (int ni : nodes) {
        const Node& n = scene.nodes[ni];
        const Mesh& m = scene.meshes[n.mesh];
        std::string label = mesh_label(scene, ni);
        int verts = static_cast<int>(m.positions.size());
        if (verts > 65535) {
            predict(label, "fail",
                    "Mesh '" + label + "' has " + std::to_string(verts) +
                        " vertices, which exceeds the 16-bit index buffer limit of "
                        "65535. Unity will split the mesh on import, breaking "
                        "skinning and adding draw calls.",
                    std::to_string(verts) + " vertices", "decimate",
                    {{"ratio", 65535.0 / verts}}, true);
        }
        if (!m.has_uv) {
            predict(label, "fail",
                    "Mesh '" + label +
                        "' has no UVs. Unity's lightmapper requires a UV channel; "
                        "the mesh will be skipped by baked lighting.",
                    "no UVs", "uv_unwrap", {{"seams", "auto"}}, true);
        }
        int mats = 0;
        for (const Node& other : scene.nodes)
            if (other.type == NodeType::Mesh && other.mesh == n.mesh) ++mats;
        (void)mats;
        if (n.material >= 0 && static_cast<int>(scene.materials.size()) > 16) {
            predict(label, "warn",
                    "Scene uses " + std::to_string(scene.materials.size()) +
                        " materials; Unity batches per material, so draw calls grow "
                        "with the material count.",
                    std::to_string(scene.materials.size()) + " materials", "", {}, false);
        }
        bool nonuniform = std::abs(n.scale.x - n.scale.y) > 1e-6 ||
                          std::abs(n.scale.y - n.scale.z) > 1e-6 ||
                          std::abs(n.scale.x - n.scale.z) > 1e-6;
        if (nonuniform) {
            predict(label, "warn",
                    "Node '" + label + "' has non-uniform scale (" +
                        std::to_string(n.scale.x) + ", " + std::to_string(n.scale.y) +
                        ", " + std::to_string(n.scale.z) +
                        "). Unity normalises normals on import, so lighting will "
                        "differ from the authoring tool.",
                    "scale " + std::to_string(n.scale.x) + " x " +
                        std::to_string(n.scale.y) + " x " + std::to_string(n.scale.z),
                    "scale", {{"scale", {1.0, 1.0, 1.0}}}, true);
        }
        if (n.scale.x < 0 || n.scale.y < 0 || n.scale.z < 0) {
            predict(label, "fail",
                    "Node '" + label +
                        "' has a negative scale component. Unity flips winding on "
                        "import, so faces will render inside-out.",
                    "negative scale", "scale", {{"scale", {1.0, 1.0, 1.0}}}, true);
        }
    }
    for (const auto& tex : scene.textures) {
        if (tex.width > 8192 || tex.height > 8192) {
            predict("", "fail",
                    "Texture '" + tex.name + "' is " + std::to_string(tex.width) + "x" +
                        std::to_string(tex.height) +
                        ". Unity caps imported textures at 8192 and will downscale "
                        "it, losing detail silently.",
                    std::to_string(tex.width) + "x" + std::to_string(tex.height),
                    "texture_bake", {{"size", 8192}}, true);
        } else if (!is_power_of_two(tex.width) || !is_power_of_two(tex.height)) {
            predict("", "warn",
                    "Texture '" + tex.name + "' is " + std::to_string(tex.width) + "x" +
                        std::to_string(tex.height) +
                        ", not a power of two. Unity cannot generate mipmaps for "
                        "it without resampling, so it will be marked non-readable "
                        "and mip-mapped by padding.",
                    std::to_string(tex.width) + "x" + std::to_string(tex.height),
                    "texture_bake", {{"size", 1024}}, true);
        }
    }
    nlohmann::json data = {
        {"engine", "unity"},
        {"predictions", predictions},
        {"fails", fails},
        {"warnings", warns},
        {"rule_table", "Unity documented importer rules: 16-bit index limit 65535 "
                       "vertices per mesh, texture edge 8192, power-of-two textures "
                       "for mipmaps, a UV channel for baked lighting, non-uniform "
                       "and negative scale warnings. No Unity install on this host; "
                       "these are predictions from measured values, not a run of "
                       "the importer."},
    };
    return ok_result("engine breakage for unity: " + std::to_string(fails) + " fail(s), " +
                         std::to_string(warns) + " warning(s)",
                     data);
}

// ---------------------------------------------------------------------------
// G17 — pack feedback
// ---------------------------------------------------------------------------

// UV of one face corner: corner_attr is three entries per triangulated
// face in fan order. Returns false when the mesh carries no corner
// attributes for that face.
bool face_vertex_uv(const Mesh& m, int face_idx, uint32_t vert, Vec2& out) {
    int attr_base = 0;
    for (int fi = 0; fi < face_idx; ++fi) {
        int ntris = static_cast<int>(m.faces[fi].v.size()) - 2;
        if (ntris > 0) attr_base += 3 * ntris;
    }
    const Face& f = m.faces[face_idx];
    for (size_t i = 1; i + 1 < f.v.size(); ++i) {
        int base = attr_base + 3 * static_cast<int>(i - 1);
        if (base + 2 >= static_cast<int>(m.corner_attr.size())) return false;
        uint32_t vs[3] = {f.v[0], f.v[i], f.v[i + 1]};
        for (int k = 0; k < 3; ++k) {
            if (vs[k] == vert) {
                out = m.corner_attr[base + k].uv;
                return true;
            }
        }
    }
    return false;
}

GeoResult geo_pack_feedback_op(Scene& scene, const nlohmann::json& op) {
    std::vector<int> nodes;
    std::string err;
    if (!resolve_mesh_filter(scene, op, nodes, err)) return fail_result(err);
    if (nodes.empty()) return fail_result("geo_pack_feedback: scene has no meshes");
    if (nodes.size() > 1)
        return fail_result("geo_pack_feedback: names one mesh; pass 'mesh'");
    double max_overlap = json_num(op, "max_overlap", 0.05);
    int max_iterations = static_cast<int>(json_int(op, "max_iterations", 5));
    double padding = json_num(op, "padding", 0.01);
    if (max_iterations < 1 || max_iterations > 20)
        return fail_result("geo_pack_feedback: max_iterations must be in [1, 20]");
    int ni = nodes[0];
    Mesh& m = scene.meshes[scene.nodes[ni].mesh];
    if (!m.has_uv) return fail_result("geo_pack_feedback: mesh '" + mesh_label(scene, ni) +
                                      "' has no UVs to pack; run uv_unwrap first");
    UvQuality q0 = uv_quality(m);
    if (!q0.ok) return fail_result("geo_pack_feedback: " + q0.error);
    double overlap_before = q0.overlap_fraction;
    double overlap = overlap_before;
    int iterations = 0;
    int charts_packed = 0;
    for (int it = 0; it < max_iterations && overlap > max_overlap; ++it) {
        // Seams: the recorded unwrap seams plus every edge where the
        // two faces disagree on a shared vertex's UV. That is the
        // same chart rule uv_quality measures with, so the repack
        // argues with the same charts the measurement sees.
        std::vector<Edge> seams = m.uv_seams;
        {
            auto census = edge_census(m);
            for (const auto& kv : census) {
                if (kv.second.faces.size() != 2) continue;
                uint32_t u = kv.first.first, w = kv.first.second;
                Vec2 uv_u0, uv_u1, uv_w0, uv_w1;
                bool ok0 = face_vertex_uv(m, kv.second.faces[0], u, uv_u0) &&
                           face_vertex_uv(m, kv.second.faces[1], u, uv_u1);
                bool ok1 = face_vertex_uv(m, kv.second.faces[0], w, uv_w0) &&
                           face_vertex_uv(m, kv.second.faces[1], w, uv_w1);
                if (ok0 && ok1) {
                    double du = std::abs(uv_u0.x - uv_u1.x) + std::abs(uv_u0.y - uv_u1.y);
                    double dw = std::abs(uv_w0.x - uv_w1.x) + std::abs(uv_w0.y - uv_w1.y);
                    if (du > 1e-6 || dw > 1e-6)
                        seams.push_back(make_edge(u, w));
                }
            }
        }
        std::vector<std::vector<int>> charts = uv_charts(m, seams);
        // Units to pack: a chart whose own measured overlap is over
        // the threshold is split into single-face units. A per-chart
        // affine move cannot fix overlap inside a chart, only between
        // charts — the uv_box cube's faces all cover the same square
        // inside one chart, so packing charts whole left overlap at
        // 1.0 through all five iterations. A chart that already packs
        // cleanly stays whole, so a good unwrap is not shredded.
        // Per-chart overlap is measured on a temporary mesh holding
        // only that chart's faces, through the same uv_quality the
        // loop reports with.
        std::vector<int> attr_base(m.faces.size(), -1);
        {
            int base = 0;
            for (size_t fi = 0; fi < m.faces.size(); ++fi) {
                attr_base[fi] = base;
                int ntris = static_cast<int>(m.faces[fi].v.size()) - 2;
                if (ntris > 0) base += 3 * ntris;
            }
        }
        std::vector<std::vector<int>> units;
        for (const auto& chart : charts) {
            double chart_overlap = 0.0;
            {
                Mesh tmp;
                tmp.positions = m.positions;
                tmp.has_uv = true;
                for (int fi : chart) {
                    const Face& f = m.faces[fi];
                    tmp.faces.push_back(f);
                    int ntris = static_cast<int>(f.v.size()) - 2;
                    for (int t = 0; t < ntris; ++t)
                        for (int k = 0; k < 3; ++k) {
                            int idx = attr_base[fi] + 3 * t + k;
                            if (idx >= 0 && idx < static_cast<int>(m.corner_attr.size()))
                                tmp.corner_attr.push_back(m.corner_attr[idx]);
                        }
                }
                UvQuality tq = uv_quality(tmp);
                if (tq.ok) chart_overlap = tq.overlap_fraction;
            }
            if (chart_overlap > max_overlap) {
                for (int fi : chart) units.push_back({fi});
            } else {
                units.push_back(chart);
            }
        }
        int grid_n = static_cast<int>(std::ceil(std::sqrt(static_cast<double>(units.size()))));
        if (grid_n < 1) grid_n = 1;
        double cell = 1.0 / grid_n;
        double inner = cell - padding;
        if (inner <= 0.0) inner = cell * 0.5;
        for (size_t ui = 0; ui < units.size(); ++ui) {
            double mnx = 1e30, mny = 1e30, mxx = -1e30, mxy = -1e30;
            for (int fi : units[ui]) {
                const Face& f = m.faces[fi];
                int ntris = static_cast<int>(f.v.size()) - 2;
                for (int t = 0; t < ntris; ++t) {
                    for (int k = 0; k < 3; ++k) {
                        int idx = attr_base[fi] + 3 * t + k;
                        if (idx < 0 || idx >= static_cast<int>(m.corner_attr.size()))
                            continue;
                        Vec2 uv = m.corner_attr[idx].uv;
                        mnx = std::min(mnx, static_cast<double>(uv.x));
                        mny = std::min(mny, static_cast<double>(uv.y));
                        mxx = std::max(mxx, static_cast<double>(uv.x));
                        mxy = std::max(mxy, static_cast<double>(uv.y));
                    }
                }
            }
            if (mnx > mxx) continue;  // chart carries no UVs
            double bw = mxx - mnx, bh = mxy - mny;
            double s = 1.0;
            if (bw > 1e-9 && bh > 1e-9) s = std::min(inner / bw, inner / bh);
            else if (bw > 1e-9) s = inner / bw;
            else if (bh > 1e-9) s = inner / bh;
            double ox = (ui % grid_n) * cell + padding * 0.5;
            double oy = (ui / grid_n) * cell + padding * 0.5;
            for (int fi : units[ui]) {
                const Face& f = m.faces[fi];
                int ntris = static_cast<int>(f.v.size()) - 2;
                for (int t = 0; t < ntris; ++t) {
                    for (int k = 0; k < 3; ++k) {
                        int idx = attr_base[fi] + 3 * t + k;
                        if (idx < 0 || idx >= static_cast<int>(m.corner_attr.size()))
                            continue;
                        Vec2& uv = m.corner_attr[idx].uv;
                        uv.x = static_cast<float>((uv.x - mnx) * s + ox);
                        uv.y = static_cast<float>((uv.y - mny) * s + oy);
                    }
                }
            }
        }
        charts_packed = static_cast<int>(units.size());
        mesh_sync_render(m);
        UvQuality q = uv_quality(m);
        if (!q.ok) break;
        overlap = q.overlap_fraction;
        ++iterations;
    }
    nlohmann::json data = {
        {"mesh", mesh_label(scene, ni)},
        {"overlap_before", overlap_before},
        {"overlap_after", overlap},
        {"max_overlap", max_overlap},
        {"threshold_met", overlap <= max_overlap},
        {"iterations", iterations},
        {"charts_packed", charts_packed},
        {"padding", padding},
        {"method", "per-unit shelf pack into a grid (a chart whose own overlap is over "
                   "the threshold is split into single faces first), re-measured with "
                   "uv_quality each iteration"},
    };
    return ok_result("pack feedback for " + mesh_label(scene, ni) + ": overlap " +
                         std::to_string(overlap_before) + " -> " + std::to_string(overlap) +
                         " in " + std::to_string(iterations) + " iteration(s)" +
                         (overlap <= max_overlap ? " (threshold met)"
                                                 : " (threshold NOT met)"),
                     data);
}

// ---------------------------------------------------------------------------
// G18 — rig from image
// ---------------------------------------------------------------------------

GeoResult geo_rig_from_image_op(Scene& scene, const nlohmann::json& op) {
    (void)scene;
    std::string path = json_str(op, "path", "");
    if (path.empty()) return fail_result("geo_rig_from_image: needs 'path' to a PNG");
    std::ifstream f(path, std::ios::binary);
    if (!f) return fail_result("geo_rig_from_image: cannot read '" + path + "'");
    std::vector<uint8_t> bytes((std::istreambuf_iterator<char>(f)),
                               std::istreambuf_iterator<char>());
    if (bytes.size() > 64 * 1024 * 1024)
        return fail_result("geo_rig_from_image: file over the 64 MiB limit");
    std::string mime;
    int pw = 0, ph = 0;
    if (!parse_image_dimensions(bytes, mime, pw, ph))
        return fail_result("geo_rig_from_image: '" + path + "' is not a readable image");
    if (mime != "image/png")
        return fail_result("geo_rig_from_image: only PNG is supported (kiln has no "
                           "JPEG decoder); got " +
                           mime);
    int width = 0, height = 0;
    std::vector<uint8_t> rgba;
    std::string derr;
    if (!decode_png_rgba(bytes, width, height, rgba, derr))
        return fail_result("geo_rig_from_image: PNG decode failed: " + derr);
    auto px = [&](int x, int y) -> const uint8_t* {
        return &rgba[(static_cast<size_t>(y) * width + x) * 4];
    };
    // Segmentation: if the image carries real alpha, foreground is
    // alpha; otherwise foreground is colour distance from the corner
    // background colour. A silhouette that is nearly everything or
    // nearly nothing cannot be segmented and is refused.
    bool has_alpha = false;
    for (size_t i = 3; i < rgba.size(); i += 4)
        if (rgba[i] < 250) {
            has_alpha = true;
            break;
        }
    double bg[3] = {0, 0, 0};
    if (!has_alpha) {
        const uint8_t* c0 = px(0, 0);
        const uint8_t* c1 = px(width - 1, 0);
        const uint8_t* c2 = px(0, height - 1);
        const uint8_t* c3 = px(width - 1, height - 1);
        for (int k = 0; k < 3; ++k)
            bg[k] = (c0[k] + c1[k] + c2[k] + c3[k]) / 4.0;
    }
    double threshold = json_num(op, "threshold", 48.0);
    std::vector<char> fg(static_cast<size_t>(width) * height, 0);
    long long fg_count = 0;
    for (int y = 0; y < height; ++y) {
        for (int x = 0; x < width; ++x) {
            const uint8_t* p = px(x, y);
            bool is_fg = false;
            if (has_alpha) {
                is_fg = p[3] > 128;
            } else {
                double d = std::abs(p[0] - bg[0]) + std::abs(p[1] - bg[1]) +
                           std::abs(p[2] - bg[2]);
                is_fg = d > threshold;
            }
            fg[static_cast<size_t>(y) * width + x] = is_fg ? 1 : 0;
            if (is_fg) ++fg_count;
        }
    }
    double fg_frac = static_cast<double>(fg_count) /
                     static_cast<double>(static_cast<long long>(width) * height);
    if (fg_frac < 0.01 || fg_frac > 0.95)
        return fail_result("geo_rig_from_image: cannot segment a silhouette from '" +
                           path + "' (foreground fraction " + std::to_string(fg_frac) +
                           "); the image needs a solid background or an alpha channel");
    int minx = width, miny = height, maxx = -1, maxy = -1;
    long long sumx = 0, sumy = 0;
    for (int y = 0; y < height; ++y) {
        for (int x = 0; x < width; ++x) {
            if (!fg[static_cast<size_t>(y) * width + x]) continue;
            minx = std::min(minx, x);
            maxx = std::max(maxx, x);
            miny = std::min(miny, y);
            maxy = std::max(maxy, y);
            sumx += x;
            sumy += y;
        }
    }
    double sw = maxx - minx + 1, sh = maxy - miny + 1;
    double cx = static_cast<double>(sumx) / fg_count;
    // Row widths: how wide the silhouette is at each height, as a
    // fraction of the silhouette width. Limbs show up as narrow runs
    // separated by gaps in the lower rows.
    auto row_runs = [&](int y0, int y1) {
        // Count foreground runs in the band [y0, y1): returns the
        // run centres in normalised x.
        std::vector<double> centres;
        for (int y = y0; y < y1; ++y) {
            int x = minx;
            while (x <= maxx) {
                while (x <= maxx && !fg[static_cast<size_t>(y) * width + x]) ++x;
                if (x > maxx) break;
                int start = x;
                while (x <= maxx && fg[static_cast<size_t>(y) * width + x]) ++x;
                centres.push_back(((start + x - 1) / 2.0 - minx) / sw);
            }
        }
        return centres;
    };
    // Legs: runs in the bottom 15% of the silhouette.
    int leg_y0 = miny + static_cast<int>(sh * 0.85);
    std::vector<double> leg_runs = row_runs(leg_y0, maxy + 1);
    std::sort(leg_runs.begin(), leg_runs.end());
    leg_runs.erase(std::unique(leg_runs.begin(), leg_runs.end(),
                               [](double a, double b) { return std::abs(a - b) < 0.05; }),
                   leg_runs.end());
    // Arms: runs at shoulder height (top 25-35% of the silhouette).
    int arm_y0 = miny + static_cast<int>(sh * 0.25);
    int arm_y1 = miny + static_cast<int>(sh * 0.35);
    std::vector<double> arm_runs = row_runs(arm_y0, arm_y1);
    std::sort(arm_runs.begin(), arm_runs.end());
    arm_runs.erase(std::unique(arm_runs.begin(), arm_runs.end(),
                               [](double a, double b) { return std::abs(a - b) < 0.05; }),
                   arm_runs.end());
    std::string family;
    double aspect = sh / std::max(1.0, sw);
    if (aspect > 1.5) family = "biped";
    else if (aspect < 0.67) family = "quadruped";
    else family = "biped";
    bool aspect_ambiguous = aspect >= 0.67 && aspect <= 1.5;
    double nx = (cx - minx) / sw;  // centroid x, normalised
    auto joint = [&](const std::string& name, double ux, double uy) {
        return nlohmann::json({{"name", name},
                               {"x", ux},
                               {"y", uy},
                               {"image_x", minx + ux * sw},
                               {"image_y", miny + uy * sh}});
    };
    nlohmann::json joints = nlohmann::json::array();
    joints.push_back(joint("head", nx, 0.08));
    joints.push_back(joint("neck", nx, 0.18));
    joints.push_back(joint("chest", nx, 0.32));
    joints.push_back(joint("pelvis", nx, 0.55));
    if (leg_runs.size() >= 2) {
        joints.push_back(joint("hip_left", leg_runs[0], 0.55));
        joints.push_back(joint("hip_right", leg_runs.back(), 0.55));
        joints.push_back(joint("knee_left", leg_runs[0], 0.75));
        joints.push_back(joint("knee_right", leg_runs.back(), 0.75));
        joints.push_back(joint("ankle_left", leg_runs[0], 0.97));
        joints.push_back(joint("ankle_right", leg_runs.back(), 0.97));
    } else {
        joints.push_back(joint("hip_left", nx - 0.12, 0.55));
        joints.push_back(joint("hip_right", nx + 0.12, 0.55));
        joints.push_back(joint("knee_left", nx - 0.12, 0.75));
        joints.push_back(joint("knee_right", nx + 0.12, 0.75));
        joints.push_back(joint("ankle_left", nx - 0.12, 0.97));
        joints.push_back(joint("ankle_right", nx + 0.12, 0.97));
    }
    if (arm_runs.size() >= 2) {
        joints.push_back(joint("shoulder_left", arm_runs[0], 0.28));
        joints.push_back(joint("shoulder_right", arm_runs.back(), 0.28));
        joints.push_back(joint("elbow_left", arm_runs[0], 0.50));
        joints.push_back(joint("elbow_right", arm_runs.back(), 0.50));
        joints.push_back(joint("wrist_left", arm_runs[0], 0.70));
        joints.push_back(joint("wrist_right", arm_runs.back(), 0.70));
    } else {
        joints.push_back(joint("shoulder_left", nx - 0.30, 0.28));
        joints.push_back(joint("shoulder_right", nx + 0.30, 0.28));
        joints.push_back(joint("elbow_left", nx - 0.38, 0.50));
        joints.push_back(joint("elbow_right", nx + 0.38, 0.50));
        joints.push_back(joint("wrist_left", nx - 0.42, 0.70));
        joints.push_back(joint("wrist_right", nx + 0.42, 0.70));
    }
    nlohmann::json bones = nlohmann::json::array();
    auto bone = [&](const std::string& a, const std::string& b) {
        bones.push_back({{"from", a}, {"to", b}});
    };
    bone("pelvis", "chest");
    bone("chest", "neck");
    bone("neck", "head");
    bone("pelvis", "hip_left");
    bone("pelvis", "hip_right");
    bone("hip_left", "knee_left");
    bone("knee_left", "ankle_left");
    bone("hip_right", "knee_right");
    bone("knee_right", "ankle_right");
    bone("chest", "shoulder_left");
    bone("chest", "shoulder_right");
    bone("shoulder_left", "elbow_left");
    bone("elbow_left", "wrist_left");
    bone("shoulder_right", "elbow_right");
    bone("elbow_right", "wrist_right");
    nlohmann::json data = {
        {"path", path},
        {"image_width", width},
        {"image_height", height},
        {"foreground_fraction", fg_frac},
        {"segmented_by", has_alpha ? "alpha" : "background colour"},
        {"silhouette_bbox", {{"x", minx}, {"y", miny}, {"w", static_cast<int>(sw)},
                             {"h", static_cast<int>(sh)}}},
        {"aspect_ratio", aspect},
        {"rig_family", family},
        {"aspect_ambiguous", aspect_ambiguous},
        {"leg_runs", leg_runs},
        {"arm_runs", arm_runs},
        {"joints", joints},
        {"bones", bones},
        {"bone_count", static_cast<int>(bones.size())},
        {"method", "silhouette proportions only: limb positions are row-width "
                   "minima, not a pose estimate. Joint y positions are fixed "
                   "fractions of silhouette height (head 0.08, neck 0.18, chest "
                   "0.32, pelvis 0.55, knees 0.75, ankles 0.97)."},
    };
    return ok_result("rig proposal from '" + path + "': " + family + " rig, " +
                         std::to_string(bones.size()) + " bones, " +
                         std::to_string(joints.size()) + " joints" +
                         (aspect_ambiguous ? " (aspect ambiguous, defaulted to biped)"
                                           : ""),
                     data);
}

// ---------------------------------------------------------------------------
// G19 — retopo agent
// ---------------------------------------------------------------------------

GeoResult geo_retopo_agent_op(Scene& scene, const nlohmann::json& op) {
    std::vector<int> nodes;
    std::string err;
    if (!resolve_mesh_filter(scene, op, nodes, err)) return fail_result(err);
    if (nodes.empty()) return fail_result("geo_retopo_agent: scene has no meshes");
    if (nodes.size() > 1)
        return fail_result("geo_retopo_agent: names one mesh; pass 'mesh'");
    long long target = json_int(op, "count", 1000);
    if (op.contains("target") && op["target"].is_number_integer())
        target = op["target"].get<long long>();
    if (target < 8)
        return fail_result("geo_retopo_agent: count must be >= 8");
    double max_volume_error = json_num(op, "max_volume_error_pct", 5.0);
    double max_aspect = json_num(op, "max_aspect", 10.0);
    int max_attempts = static_cast<int>(json_int(op, "max_attempts", 3));
    if (max_attempts < 1 || max_attempts > 5)
        return fail_result("geo_retopo_agent: max_attempts must be in [1, 5]");
    int ni = nodes[0];
    Mesh& m = scene.meshes[scene.nodes[ni].mesh];
    nlohmann::json attempts = nlohmann::json::array();
    Mesh best;
    double best_score = 1e30;
    bool have_best = false;
    long long cur_target = target;
    double cur_planarity = 0.05;
    RetopoReport best_rep;
    for (int attempt = 0; attempt < max_attempts; ++attempt) {
        Mesh out;
        RetopoReport rep;
        if (!retopo_mesh(m, out, cur_target, cur_planarity, rep)) {
            attempts.push_back({{"attempt", attempt + 1},
                                {"target", cur_target},
                                {"ok", false},
                                {"error", rep.error}});
            break;
        }
        // Score prefers attempts inside both limits: volume error
        // over the limit is penalised tenfold and aspect excess
        // twofold, so an attempt that meets the volume limit beats
        // one that does not even when the latter has the better
        // aspect. Without the volume penalty the first attempt
        // (8.4% error, aspect 3) beat the second (4.5% error,
        // aspect 14) although only the second met the limit.
        double score = rep.volume_error_pct +
                       2.0 * std::max(0.0, rep.worst_aspect_after - max_aspect) +
                       10.0 * std::max(0.0, rep.volume_error_pct - max_volume_error);
        attempts.push_back({{"attempt", attempt + 1},
                            {"target", cur_target},
                            {"max_planarity", cur_planarity},
                            {"ok", true},
                            {"tris_after", rep.tris_after},
                            {"quads_after", rep.quads_after},
                            {"quad_ratio", rep.quad_ratio},
                            {"volume_error_pct", rep.volume_error_pct},
                            {"worst_aspect_after", rep.worst_aspect_after},
                            {"watertight", rep.watertight},
                            {"score", score}});
        if (score < best_score) {
            best_score = score;
            best = out;
            best_rep = rep;
            have_best = true;
        }
        if (rep.volume_error_pct <= max_volume_error &&
            rep.worst_aspect_after <= max_aspect)
            break;
        // Feedback: too much volume error means too few triangles;
        // too skinny means the quad pairing was too eager.
        if (rep.volume_error_pct > max_volume_error) cur_target = cur_target * 3 / 2;
        if (rep.worst_aspect_after > max_aspect) cur_planarity = cur_planarity / 2.0;
    }
    if (!have_best)
        return fail_result("geo_retopo_agent: retopo failed: " + best_rep.error);
    int tris_before = mesh_triangle_count(m);
    m = best;
    mesh_sync_render(m);
    nlohmann::json data = {
        {"mesh", mesh_label(scene, ni)},
        {"triangles_before", tris_before},
        {"triangles_after", best_rep.tris_after},
        {"quads_after", best_rep.quads_after},
        {"quad_ratio", best_rep.quad_ratio},
        {"volume_error_pct", best_rep.volume_error_pct},
        {"worst_aspect_after", best_rep.worst_aspect_after},
        {"watertight", best_rep.watertight},
        {"attempts", attempts},
        {"best_score", best_score},
        {"max_volume_error_pct", max_volume_error},
        {"max_aspect", max_aspect},
        {"uvs_preserved", false},
        {"skin_preserved", false},
    };
    return ok_result("retopo agent for " + mesh_label(scene, ni) + ": " +
                         std::to_string(tris_before) + " -> " +
                         std::to_string(best_rep.tris_after) +
                         " triangles, volume error " +
                         std::to_string(best_rep.volume_error_pct) + "%, " +
                         std::to_string(attempts.size()) + " attempt(s)",
                     data);
}

// ---------------------------------------------------------------------------
// G20 — complexity map
// ---------------------------------------------------------------------------

GeoResult geo_complexity_map_op(Scene& scene, const nlohmann::json& op) {
    std::vector<int> nodes;
    std::string err;
    if (!resolve_mesh_filter(scene, op, nodes, err)) return fail_result(err);
    if (nodes.empty()) return fail_result("geo_complexity_map: scene has no meshes");
    if (nodes.size() > 1)
        return fail_result("geo_complexity_map: names one mesh; pass 'mesh'");
    int grid = static_cast<int>(json_int(op, "grid", 8));
    if (grid < 2 || grid > 32)
        return fail_result("geo_complexity_map: grid must be in [2, 32]");
    int ni = nodes[0];
    const Mesh& m = scene.meshes[scene.nodes[ni].mesh];
    std::vector<Vec3> pts = world_positions(scene, ni);
    std::vector<Tri> tris = triangulate(m);
    std::vector<double> curv = vertex_curvature(m, pts);
    // Per-face complexity: half curvature (max dihedral over its
    // vertices, normalised by pi), half density (small faces are
    // denser detail than large ones).
    std::vector<double> face_complexity(tris.size(), 0.0);
    double max_area = 0.0;
    std::vector<double> face_area(tris.size(), 0.0);
    for (size_t i = 0; i < tris.size(); ++i) {
        face_area[i] = tri_area_d(pts[tris[i].v[0]], pts[tris[i].v[1]], pts[tris[i].v[2]]);
        max_area = std::max(max_area, face_area[i]);
    }
    double total = 0.0, max_c = 0.0;
    for (size_t i = 0; i < tris.size(); ++i) {
        double fc = 0.0;
        for (int k = 0; k < 3; ++k)
            fc = std::max(fc, curv[tris[i].v[k]]);
        double density = max_area > 1e-12 ? 1.0 - face_area[i] / max_area : 0.0;
        face_complexity[i] = 0.5 * (fc / 3.141592653589793) + 0.5 * density;
        total += face_complexity[i];
        max_c = std::max(max_c, face_complexity[i]);
    }
    double mean_c = tris.empty() ? 0.0 : total / tris.size();
    double lo[3], hi[3];
    bounds_of(pts, lo, hi);
    double cell[3];
    for (int a = 0; a < 3; ++a) {
        cell[a] = (hi[a] - lo[a]) / grid;
        if (cell[a] < 1e-12) cell[a] = 1.0;
    }
    struct Cell {
        int faces = 0;
        double sum = 0.0;
    };
    std::map<std::tuple<int, int, int>, Cell> cells;
    for (size_t i = 0; i < tris.size(); ++i) {
        Vec3 c = (pts[tris[i].v[0]] + pts[tris[i].v[1]] + pts[tris[i].v[2]]) / 3.0f;
        int ix = std::min(grid - 1, std::max(0, static_cast<int>((c.x - lo[0]) / cell[0])));
        int iy = std::min(grid - 1, std::max(0, static_cast<int>((c.y - lo[1]) / cell[1])));
        int iz = std::min(grid - 1, std::max(0, static_cast<int>((c.z - lo[2]) / cell[2])));
        Cell& cl = cells[{ix, iy, iz}];
        ++cl.faces;
        cl.sum += face_complexity[i];
    }
    nlohmann::json cells_json = nlohmann::json::array();
    for (const auto& kv : cells) {
        cells_json.push_back({{"x", std::get<0>(kv.first)},
                              {"y", std::get<1>(kv.first)},
                              {"z", std::get<2>(kv.first)},
                              {"faces", kv.second.faces},
                              {"mean_complexity", kv.second.sum / kv.second.faces}});
    }
    std::vector<int> order(tris.size());
    for (size_t i = 0; i < tris.size(); ++i) order[i] = static_cast<int>(i);
    std::sort(order.begin(), order.end(),
              [&](int a, int b) { return face_complexity[a] > face_complexity[b]; });
    nlohmann::json top = nlohmann::json::array();
    for (size_t i = 0; i < std::min<size_t>(10, order.size()); ++i) {
        int ti = order[i];
        Vec3 c = (pts[tris[ti].v[0]] + pts[tris[ti].v[1]] + pts[tris[ti].v[2]]) / 3.0f;
        top.push_back({{"triangle", ti},
                       {"face", tris[ti].face},
                       {"complexity", face_complexity[ti]},
                       {"centroid", vec3_json(c)}});
    }
    nlohmann::json data = {
        {"mesh", mesh_label(scene, ni)},
        {"grid", grid},
        {"cell_size", {cell[0], cell[1], cell[2]}},
        {"bounds_min", {lo[0], lo[1], lo[2]}},
        {"bounds_max", {hi[0], hi[1], hi[2]}},
        {"cells", cells_json},
        {"nonempty_cells", static_cast<int>(cells.size())},
        {"triangles", static_cast<int>(tris.size())},
        {"mean_complexity", mean_c},
        {"max_complexity", max_c},
        {"top_faces", top},
        {"complexity_rule", "0.5 * (max vertex dihedral / pi) + 0.5 * (1 - face "
                            "area / max face area), binned by face centroid into a "
                            "grid^3 voxel map over the mesh bounds"},
    };
    return ok_result("complexity map for " + mesh_label(scene, ni) + ": " +
                         std::to_string(cells.size()) + " non-empty cells in a " +
                         std::to_string(grid) + "^3 grid, mean complexity " +
                         std::to_string(mean_c),
                     data);
}

}  // namespace kiln
