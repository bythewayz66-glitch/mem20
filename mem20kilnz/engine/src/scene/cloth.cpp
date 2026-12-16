#include "cloth.hpp"

#include "scene.hpp"

#include <algorithm>
#include <cmath>
#include <map>
#include <set>
#include <utility>

namespace kiln {
namespace {

using nlohmann::json;
constexpr double kPi = 3.14159265358979323846;

ClothResult fail(const std::string& m) {
    ClothResult r;
    r.ok = false;
    r.message = m;
    return r;
}
ClothResult ok(json data, const std::string& m = "") {
    ClothResult r;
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
bool boolean(const json& op, const char* k, bool d) {
    return op.contains(k) && op[k].is_boolean() ? op[k].get<bool>() : d;
}
double clampd(double v, double lo, double hi) {
    return std::max(lo, std::min(hi, v));
}
bool ranged(const char* k, double lo, double hi, double v, std::string& err) {
    if (!(v >= lo && v <= hi)) {
        err = std::string(k) + " must be in [" + std::to_string(lo) + "," +
              std::to_string(hi) + "]";
        return false;
    }
    return true;
}
bool valid_kind(const std::string& k) {
    return k == "cloth" || k == "soft" || k == "membrane";
}
bool valid_pin(const std::string& k) {
    return k == "none" || k == "top" || k == "bottom" || k == "corners";
}

struct PartRef {
    int node = -1, mesh = -1;
};
bool resolve_part(Scene& s, const std::string& name, PartRef& out,
                  std::string& err) {
    int ni = s.find_node(name);
    if (ni < 0) { err = "no node named '" + name + "'"; return false; }
    const Node& n = s.nodes[static_cast<size_t>(ni)];
    if (n.type != NodeType::Mesh || n.mesh < 0 ||
        n.mesh >= static_cast<int>(s.meshes.size())) {
        err = "'" + name + "' is not a mesh node";
        return false;
    }
    const Mesh& m = s.meshes[static_cast<size_t>(n.mesh)];
    if (m.positions.empty() || m.faces.empty()) {
        err = "'" + name + "' has no geometry";
        return false;
    }
    out.node = ni;
    out.mesh = n.mesh;
    return true;
}

ClothBody* find_body(Scene& s, const std::string& name) {
    for (auto& b : s.cloth_bodies)
        if (b.name == name) return &b;
    return nullptr;
}
std::string body_name(const json& op) {
    std::string n = str(op, "body");
    if (n.empty()) n = str(op, "field");
    if (n.empty()) n = str(op, "name");
    return n;
}
ClothBody* resolve_body(Scene& s, const json& op, const char* opn,
                        std::string& err) {
    std::string n = body_name(op);
    if (!n.empty()) {
        ClothBody* b = find_body(s, n);
        if (!b) err = std::string(opn) + ": no cloth body named '" + n + "'";
        return b;
    }
    if (s.cloth_bodies.size() == 1) return &s.cloth_bodies[0];
    if (s.cloth_bodies.empty())
        err = std::string(opn) +
              ": no cloth bodies exist (fix: cloth_body_create or "
              "cloth_preset_apply)";
    else
        err = std::string(opn) + ": 'body' is required (" +
              std::to_string(s.cloth_bodies.size()) + " bodies exist)";
    return nullptr;
}

// Unique undirected edges from faces.
std::vector<std::pair<uint32_t, uint32_t>> mesh_edges(const Mesh& m) {
    std::set<std::pair<uint32_t, uint32_t>> seen;
    for (const Face& f : m.faces) {
        size_t n = f.v.size();
        for (size_t i = 0; i < n; ++i) {
            uint32_t a = f.v[i], b = f.v[(i + 1) % n];
            if (a == b) continue;
            if (a > b) std::swap(a, b);
            seen.insert({a, b});
        }
    }
    return {seen.begin(), seen.end()};
}

// Signed volume; valid only when every edge is shared by exactly
// two faces (closed manifold). Open cloth reports invalid.
double signed_volume(const Mesh& m, const std::vector<Vec3>& pos,
                     bool& valid) {
    std::map<std::pair<uint32_t, uint32_t>, int> edge_count;
    double vol = 0;
    for (const Face& f : m.faces) {
        size_t n = f.v.size();
        for (size_t i = 0; i < n; ++i) {
            uint32_t a = f.v[i], b = f.v[(i + 1) % n];
            if (a > b) std::swap(a, b);
            edge_count[{a, b}]++;
        }
        for (size_t t = 1; t + 1 < n; ++t) {
            Vec3 a = pos[f.v[0]], b = pos[f.v[t]], c = pos[f.v[t + 1]];
            vol += dot(a, cross(b, c)) / 6.0;
        }
    }
    valid = !edge_count.empty();
    for (auto& kv : edge_count)
        if (kv.second != 2) valid = false;
    return vol;
}


// ---- v8 slice 1: cloth self-collision ---------------------------
// Stated model: each cloth layer carries the body's declared
// thickness, so two nonadjacent layers must stay at least
// separation = 2*thickness apart (overridable per op). Pairs are
// vertex-vertex and vertex-triangle between regions whose graph
// distance is > 2 (adjacent and one-ring pairs are the fold crease
// itself, excluded by construction). Penetration of a pair is
// separation - distance when positive. Broad phase is a uniform
// hash grid with cell = separation; candidate order is sorted, so
// scans and resolution are deterministic. This is a proximity
// (thickness) model, not continuous collision detection: a layer
// that has already tunneled fully through another in one step is
// measured by its current proximity, not its path.

struct SelfTri {
    uint32_t v[3];
    uint32_t face;
};

struct SelfContact {
    bool vertex_triangle = false;
    uint32_t a = 0;       // vertex (vv: lower index)
    uint32_t b = 0;       // vv: other vertex; vt: triangle index
    double dist = 0;
    double penetration = 0;
};

struct SelfScan {
    int pairs_checked = 0;
    int vv_violating = 0;
    int vt_violating = 0;
    double max_penetration = 0;
    double min_distance = 0;  // smallest violating distance, else separation
    bool has_worst = false;
    SelfContact worst;
    std::vector<SelfContact> contacts;  // violating, sorted
};

std::vector<SelfTri> mesh_triangles(const Mesh& m) {
    std::vector<SelfTri> tris;
    for (size_t fi = 0; fi < m.faces.size(); ++fi) {
        const Face& f = m.faces[fi];
        for (size_t t = 1; t + 1 < f.v.size(); ++t)
            tris.push_back({{f.v[0], f.v[t], f.v[t + 1]},
                            static_cast<uint32_t>(fi)});
    }
    return tris;
}

std::vector<std::vector<uint32_t>> adjacency(
    size_t n, const std::vector<std::pair<uint32_t, uint32_t>>& edges) {
    std::vector<std::vector<uint32_t>> nbr(n);
    for (auto& e : edges) {
        nbr[e.first].push_back(e.second);
        nbr[e.second].push_back(e.first);
    }
    for (auto& v : nbr) std::sort(v.begin(), v.end());
    return nbr;
}

bool graph_near(const std::vector<std::vector<uint32_t>>& nbr,
                uint32_t a, uint32_t b) {
    // True when graph distance(a,b) <= 2.
    if (a == b) return true;
    const auto& na = nbr[a];
    const auto& nb = nbr[b];
    if (std::binary_search(na.begin(), na.end(), b)) return true;
    size_t i = 0, j = 0;
    while (i < na.size() && j < nb.size()) {
        if (na[i] == nb[j]) return true;
        if (na[i] < nb[j]) ++i; else ++j;
    }
    return false;
}

// Closest point on triangle abc to p, with barycentric weights.
// Standard region tests (Ericson, Real-Time Collision Detection).
Vec3 closest_point_triangle(Vec3 p, Vec3 a, Vec3 b, Vec3 c,
                            double bary[3]) {
    Vec3 ab = b - a, ac = c - a, ap = p - a;
    double d1 = dot(ab, ap), d2 = dot(ac, ap);
    if (d1 <= 0 && d2 <= 0) { bary[0] = 1; bary[1] = bary[2] = 0; return a; }
    Vec3 bp = p - b;
    double d3 = dot(ab, bp), d4 = dot(ac, bp);
    if (d3 >= 0 && d4 <= d3) { bary[1] = 1; bary[0] = bary[2] = 0; return b; }
    double vc = d1 * d4 - d3 * d2;
    if (vc <= 0 && d1 >= 0 && d3 <= 0) {
        double v = d1 / (d1 - d3);
        bary[0] = 1 - v; bary[1] = v; bary[2] = 0;
        return a + ab * static_cast<float>(v);
    }
    Vec3 cp = p - c;
    double d5 = dot(ab, cp), d6 = dot(ac, cp);
    if (d6 >= 0 && d5 <= d6) { bary[2] = 1; bary[0] = bary[1] = 0; return c; }
    double vb = d5 * d2 - d1 * d6;
    if (vb <= 0 && d2 >= 0 && d6 <= 0) {
        double w = d2 / (d2 - d6);
        bary[0] = 1 - w; bary[2] = w; bary[1] = 0;
        return a + ac * static_cast<float>(w);
    }
    double va = d3 * d6 - d5 * d4;
    if (va <= 0 && (d4 - d3) >= 0 && (d5 - d6) >= 0) {
        double w = (d4 - d3) / ((d4 - d3) + (d5 - d6));
        bary[1] = 1 - w; bary[2] = w; bary[0] = 0;
        return b + (c - b) * static_cast<float>(w);
    }
    double denom = 1.0 / (va + vb + vc);
    double v = vb * denom, w = vc * denom;
    bary[0] = 1 - v - w; bary[1] = v; bary[2] = w;
    return a + ab * static_cast<float>(v) + ac * static_cast<float>(w);
}

struct CellKey {
    long long x, y, z;
    bool operator<(const CellKey& o) const {
        if (x != o.x) return x < o.x;
        if (y != o.y) return y < o.y;
        return z < o.z;
    }
    bool operator==(const CellKey& o) const {
        return x == o.x && y == o.y && z == o.z;
    }
};

CellKey cell_of(Vec3 p, double cell) {
    return {static_cast<long long>(std::floor(p.x / cell)),
            static_cast<long long>(std::floor(p.y / cell)),
            static_cast<long long>(std::floor(p.z / cell))};
}

SelfScan self_scan(const std::vector<Vec3>& pos,
                   const std::vector<SelfTri>& tris,
                   const std::vector<std::vector<uint32_t>>& nbr,
                   double separation) {
    SelfScan out;
    out.min_distance = separation;
    if (separation <= 0 || pos.empty()) return out;
    std::map<CellKey, std::vector<uint32_t>> grid;
    for (size_t i = 0; i < pos.size(); ++i)
        grid[cell_of(pos[i], separation)].push_back(
            static_cast<uint32_t>(i));
    // Vertex-vertex candidates from the 27 neighbouring cells.
    for (size_t i = 0; i < pos.size(); ++i) {
        CellKey c = cell_of(pos[i], separation);
        for (long long dx = -1; dx <= 1; ++dx)
            for (long long dy = -1; dy <= 1; ++dy)
                for (long long dz = -1; dz <= 1; ++dz) {
                    auto it = grid.find({c.x + dx, c.y + dy, c.z + dz});
                    if (it == grid.end()) continue;
                    for (uint32_t j : it->second) {
                        if (j <= i) continue;
                        if (graph_near(nbr, static_cast<uint32_t>(i), j))
                            continue;
                        ++out.pairs_checked;
                        double d = length(pos[i] - pos[j]);
                        if (d < separation)
                            out.contacts.push_back(
                                {false, static_cast<uint32_t>(i), j, d,
                                 separation - d});
                    }
                }
    }
    // Vertex-triangle: triangles hashed into every cell their
    // separation-expanded bbox touches; oversized triangles go to
    // a brute-force list so no candidate is ever dropped.
    std::map<CellKey, std::vector<uint32_t>> tri_grid;
    std::vector<uint32_t> big_tris;
    for (size_t ti = 0; ti < tris.size(); ++ti) {
        Vec3 mn = pos[tris[ti].v[0]], mx = mn;
        for (int k = 1; k < 3; ++k) {
            Vec3 q = pos[tris[ti].v[k]];
            mn.x = std::min(mn.x, q.x); mn.y = std::min(mn.y, q.y);
            mn.z = std::min(mn.z, q.z);
            mx.x = std::max(mx.x, q.x); mx.y = std::max(mx.y, q.y);
            mx.z = std::max(mx.z, q.z);
        }
        float s = static_cast<float>(separation);
        CellKey lo = cell_of(mn - Vec3{s, s, s}, separation);
        CellKey hi = cell_of(mx + Vec3{s, s, s}, separation);
        long long cells = (hi.x - lo.x + 1) * (hi.y - lo.y + 1) *
                          (hi.z - lo.z + 1);
        if (cells > 512) {
            big_tris.push_back(static_cast<uint32_t>(ti));
            continue;
        }
        for (long long x = lo.x; x <= hi.x; ++x)
            for (long long y = lo.y; y <= hi.y; ++y)
                for (long long z = lo.z; z <= hi.z; ++z)
                    tri_grid[{x, y, z}].push_back(
                        static_cast<uint32_t>(ti));
    }
    std::vector<uint32_t> cand;
    for (size_t i = 0; i < pos.size(); ++i) {
        cand.clear();
        auto it = tri_grid.find(cell_of(pos[i], separation));
        if (it != tri_grid.end())
            cand.insert(cand.end(), it->second.begin(), it->second.end());
        cand.insert(cand.end(), big_tris.begin(), big_tris.end());
        std::sort(cand.begin(), cand.end());
        cand.erase(std::unique(cand.begin(), cand.end()), cand.end());
        for (uint32_t ti : cand) {
            const SelfTri& t = tris[ti];
            bool near = false;
            for (int k = 0; k < 3 && !near; ++k)
                near = graph_near(nbr, static_cast<uint32_t>(i), t.v[k]);
            if (near) continue;
            ++out.pairs_checked;
            double bary[3];
            Vec3 cp = closest_point_triangle(
                pos[i], pos[t.v[0]], pos[t.v[1]], pos[t.v[2]], bary);
            double d = length(pos[i] - cp);
            if (d < separation)
                out.contacts.push_back({true, static_cast<uint32_t>(i), ti,
                                        d, separation - d});
        }
    }
    std::sort(out.contacts.begin(), out.contacts.end(),
              [](const SelfContact& a, const SelfContact& b) {
                  if (a.vertex_triangle != b.vertex_triangle)
                      return a.vertex_triangle < b.vertex_triangle;
                  if (a.a != b.a) return a.a < b.a;
                  return a.b < b.b;
              });
    for (const SelfContact& c : out.contacts) {
        if (c.vertex_triangle) ++out.vt_violating; else ++out.vv_violating;
        out.min_distance = std::min(out.min_distance, c.dist);
        if (!out.has_worst || c.penetration > out.max_penetration) {
            out.has_worst = true;
            out.worst = c;
            out.max_penetration = c.penetration;
        }
    }
    return out;
}

json self_contact_json(const SelfContact& c,
                       const std::vector<SelfTri>& tris) {
    if (!c.vertex_triangle)
        return {{"kind", "vertex_vertex"},
                {"vertex_a", static_cast<int>(c.a)},
                {"vertex_b", static_cast<int>(c.b)},
                {"distance", c.dist},
                {"penetration", c.penetration}};
    const SelfTri& t = tris[c.b];
    return {{"kind", "vertex_triangle"},
            {"vertex", static_cast<int>(c.a)},
            {"face", static_cast<int>(t.face)},
            {"triangle_vertices",
             {static_cast<int>(t.v[0]), static_cast<int>(t.v[1]),
              static_cast<int>(t.v[2])}},
            {"distance", c.dist},
            {"penetration", c.penetration}};
}

json self_scan_json(const SelfScan& sc,
                    const std::vector<SelfTri>& tris, double separation,
                    double tolerance) {
    json worst = sc.has_worst ? self_contact_json(sc.worst, tris)
                              : json(nullptr);
    return {{"separation", separation},
            {"pairs_checked", sc.pairs_checked},
            {"violating_pairs",
             static_cast<int>(sc.contacts.size())},
            {"vertex_vertex_violations", sc.vv_violating},
            {"vertex_triangle_violations", sc.vt_violating},
            {"max_penetration", sc.max_penetration},
            {"min_distance", sc.min_distance},
            {"resolved", sc.max_penetration <= tolerance},
            {"worst_pair", worst},
            {"model",
             "proximity thickness model: nonadjacent (graph distance "
             "> 2) vertex-vertex and vertex-triangle pairs must stay "
             ">= separation = 2*thickness apart; penetration = "
             "separation - distance; hash-grid broad phase, sorted "
             "deterministic order; not continuous collision "
             "detection"}};
}

// One Gauss-Seidel projection pass over violating contacts.
// Inverse mass is 0 for pinned vertices, 1 otherwise. Returns the
// number of contacts projected.
int self_project(std::vector<Vec3>& pos,
                 const std::vector<SelfTri>& tris,
                 const std::vector<std::vector<uint32_t>>& nbr,
                 const std::vector<char>& pins, double separation,
                 const std::vector<Vec3>& rest) {
    SelfScan sc = self_scan(pos, tris, nbr, separation);
    int projected = 0;
    auto inv_mass = [&](uint32_t i) { return pins[i] ? 0.0 : 1.0; };
    for (const SelfContact& c : sc.contacts) {
        if (!c.vertex_triangle) {
            double wa = inv_mass(c.a), wb = inv_mass(c.b);
            if (wa + wb <= 0) continue;
            Vec3 delta = pos[c.b] - pos[c.a];
            double dist = length(delta);
            if (dist >= separation) continue;
            Vec3 dir;
            if (dist > 1e-12) {
                dir = delta * static_cast<float>(1.0 / dist);
            } else {
                // Coincident layers: separate along the rest-shape
                // offset, else a deterministic axis by index parity.
                Vec3 rd = rest[c.b] - rest[c.a];
                double rl = length(rd);
                dir = rl > 1e-12
                          ? rd * static_cast<float>(1.0 / rl)
                          : Vec3{(c.a % 2) ? 1.0f : -1.0f, 0, 0};
            }
            double push = separation - dist;
            pos[c.a] += dir * static_cast<float>(-push * wa / (wa + wb));
            pos[c.b] += dir * static_cast<float>(push * wb / (wa + wb));
            ++projected;
        } else {
            const SelfTri& t = tris[c.b];
            double bary[3];
            Vec3 cp = closest_point_triangle(pos[c.a], pos[t.v[0]],
                                             pos[t.v[1]], pos[t.v[2]],
                                             bary);
            Vec3 delta = pos[c.a] - cp;
            double dist = length(delta);
            if (dist >= separation) continue;
            Vec3 dir;
            if (dist > 1e-12) {
                dir = delta * static_cast<float>(1.0 / dist);
            } else {
                Vec3 n = cross(pos[t.v[1]] - pos[t.v[0]],
                               pos[t.v[2]] - pos[t.v[0]]);
                double nl = length(n);
                dir = nl > 1e-12 ? n * static_cast<float>(1.0 / nl)
                                  : Vec3{0, 1, 0};
            }
            double wv = inv_mass(c.a);
            double denom = wv;
            for (int k = 0; k < 3; ++k)
                denom += inv_mass(t.v[k]) * bary[k] * bary[k];
            if (denom <= 0) continue;
            double lambda = (separation - dist) / denom;
            pos[c.a] += dir * static_cast<float>(lambda * wv);
            for (int k = 0; k < 3; ++k)
                pos[t.v[k]] +=
                    dir * static_cast<float>(-lambda * inv_mass(t.v[k]) *
                                             bary[k]);
            ++projected;
        }
    }
    return projected;
}

bool self_separation(const ClothBody& b, const json& op, const char* opn,
                     double& separation, std::string& err) {
    separation = num(op, "separation", 2.0 * b.thickness);
    if (!(separation > 0 && separation <= 2)) {
        err = std::string(opn) +
              ": separation must be in (0,2] (default 2*thickness=" +
              std::to_string(2.0 * b.thickness) +
              "; fix: set body thickness > 0 or pass separation)";
        return false;
    }
    return true;
}

struct Measure {
    bool ok = false;
    std::string error;
    int vertices = 0, edges = 0, faces = 0;
    double stretch_mean = 0, stretch_max = 0, stretch_p95 = 0;
    double shear_mean_deg = 0, shear_max_deg = 0;
    double wrinkle_wavelength = 0, wrinkle_amplitude = 0;
    int wrinkle_sign_changes = 0;
    double area = 0, rest_area = 0;
    double volume = 0;
    bool volume_valid = false;
    double volume_ratio = 0;        // |vol| / |rest_vol| when valid
    double volume_preservation = 0; // 1 - min(1, |ratio-1|)
    double mean_edge = 0;
    Vec3 centroid{0, 0, 0}, bbox_min{0, 0, 0}, bbox_max{0, 0, 0};
    // Clearance vs collider sphere / ground (world space).
    bool has_collider = false;
    Vec3 collider_center{0, 0, 0};
    double collider_radius = 0;
    double clearance_min = 0, clearance_mean = 0;
    int interpenetrating = 0;
    double max_penetration = 0;
    // Self-collision (v8 slice 1): nonadjacent layer proximity.
    int self_violating_pairs = 0;
    double self_max_penetration = 0;
    double self_min_distance = 0;
    double self_separation = 0;
    std::vector<int> worst_vertices;  // up to 8 deepest
};

bool collider_sphere(Scene& s, const ClothBody& b, Vec3& center,
                     double& radius, std::string& err) {
    if (b.collider.empty()) return false;
    PartRef pr;
    if (!resolve_part(s, b.collider, pr, err)) return false;
    const Mesh& m = s.meshes[static_cast<size_t>(pr.mesh)];
    Mat4 world = s.world_matrix(pr.node);
    Vec3 mn{1e30f, 1e30f, 1e30f}, mx{-1e30f, -1e30f, -1e30f};
    for (const Vec3& q : m.positions) {
        Vec3 p = transform_point(world, q);
        mn.x = std::min(mn.x, p.x); mn.y = std::min(mn.y, p.y);
        mn.z = std::min(mn.z, p.z);
        mx.x = std::max(mx.x, p.x); mx.y = std::max(mx.y, p.y);
        mx.z = std::max(mx.z, p.z);
    }
    center = (mn + mx) * 0.5f;
    Vec3 half = (mx - mn) * 0.5f;
    radius = (half.x + half.y + half.z) / 3.0;
    return true;
}

Measure measure(Scene& s, const ClothBody& b) {
    Measure out;
    PartRef pr;
    std::string err;
    if (!resolve_part(s, b.target, pr, err)) { out.error = err; return out; }
    const Mesh& m = s.meshes[static_cast<size_t>(pr.mesh)];
    if (b.rest_positions.size() != m.positions.size()) {
        out.error = "rest shape mismatch: body '" + b.name + "' snapshot has " +
                    std::to_string(b.rest_positions.size()) +
                    " vertices, mesh '" + b.target + "' now has " +
                    std::to_string(m.positions.size()) +
                    " (fix: cloth_body_remove + cloth_body_create to re-snapshot)";
        return out;
    }
    const std::vector<Vec3>& pos = m.positions;
    const std::vector<Vec3>& rest = b.rest_positions;
    out.vertices = static_cast<int>(pos.size());
    out.faces = static_cast<int>(m.faces.size());
    auto edges = mesh_edges(m);
    out.edges = static_cast<int>(edges.size());

    std::vector<double> strains;
    double edge_len_sum = 0;
    for (auto& e : edges) {
        double rl = length(rest[e.first] - rest[e.second]);
        double cl = length(pos[e.first] - pos[e.second]);
        edge_len_sum += cl;
        if (rl > 1e-12) strains.push_back(std::abs(cl - rl) / rl);
    }
    if (!strains.empty()) {
        std::vector<double> sorted = strains;
        std::sort(sorted.begin(), sorted.end());
        double sum = 0;
        for (double v : strains) sum += v;
        out.stretch_mean = sum / strains.size();
        out.stretch_max = sorted.back();
        out.stretch_p95 =
            sorted[std::min(sorted.size() - 1,
                            static_cast<size_t>(sorted.size() * 0.95))];
        out.mean_edge = edge_len_sum / edges.size();
    }

    // Shear: corner angle change per triangle corner vs rest.
    double shear_sum = 0;
    long shear_n = 0;
    auto tri_area = [](Vec3 a, Vec3 c, Vec3 d) {
        return 0.5 * length(cross(c - a, d - a));
    };
    for (const Face& f : m.faces) {
        for (size_t t = 1; t + 1 < f.v.size(); ++t) {
            uint32_t idx[3] = {f.v[0], f.v[t], f.v[t + 1]};
            out.area += tri_area(pos[idx[0]], pos[idx[1]], pos[idx[2]]);
            out.rest_area += tri_area(rest[idx[0]], rest[idx[1]], rest[idx[2]]);
            for (int c = 0; c < 3; ++c) {
                Vec3 p = pos[idx[c]], p1 = pos[idx[(c + 1) % 3]],
                     p2 = pos[idx[(c + 2) % 3]];
                Vec3 r = rest[idx[c]], r1 = rest[idx[(c + 1) % 3]],
                     r2 = rest[idx[(c + 2) % 3]];
                Vec3 u = normalize(p1 - p), v = normalize(p2 - p);
                Vec3 ru = normalize(r1 - r), rv = normalize(r2 - r);
                if (length(u) == 0 || length(v) == 0 || length(ru) == 0 ||
                    length(rv) == 0)
                    continue;
                double ang = std::acos(clampd(dot(u, v), -1, 1));
                double rang = std::acos(clampd(dot(ru, rv), -1, 1));
                double d = std::abs(ang - rang) * 180.0 / kPi;
                shear_sum += d;
                ++shear_n;
                out.shear_max_deg = std::max(out.shear_max_deg, d);
            }
        }
    }
    if (shear_n) out.shear_mean_deg = shear_sum / shear_n;

    // Wrinkle: discrete mean curvature sign per vertex (umbrella
    // operator vs rest-normal direction approximated by displacement
    // from neighbour centroid along current vertex normal estimate).
    std::vector<std::vector<uint32_t>> nbr(pos.size());
    for (auto& e : edges) {
        nbr[e.first].push_back(e.second);
        nbr[e.second].push_back(e.first);
    }
    std::vector<double> curv(pos.size(), 0.0);
    double curv_sum = 0;
    for (size_t i = 0; i < pos.size(); ++i) {
        if (nbr[i].empty()) continue;
        Vec3 c{0, 0, 0};
        for (uint32_t j : nbr[i]) c += pos[j];
        c = c * (1.0f / static_cast<float>(nbr[i].size()));
        Vec3 d = pos[i] - c;
        // Sign from displacement vs rest displacement direction.
        Vec3 rc{0, 0, 0};
        for (uint32_t j : nbr[i]) rc += rest[j];
        rc = rc * (1.0f / static_cast<float>(nbr[i].size()));
        Vec3 rd = rest[i] - rc;
        double sgn = dot(d, rd) >= 0 ? 1.0 : -1.0;
        curv[i] = sgn * length(d);
        curv_sum += std::abs(curv[i]);
    }
    out.wrinkle_amplitude =
        pos.empty() ? 0 : curv_sum / static_cast<double>(pos.size());
    int changes = 0;
    double change_edge_len = 0;
    for (auto& e : edges) {
        if ((curv[e.first] > 1e-9 && curv[e.second] < -1e-9) ||
            (curv[e.first] < -1e-9 && curv[e.second] > 1e-9)) {
            ++changes;
            change_edge_len += length(pos[e.first] - pos[e.second]);
        }
    }
    out.wrinkle_sign_changes = changes;
    // Wavelength: twice mean spacing between sign-change edges
    // (half-period), stated model; 0 when no sign changes (smooth).
    out.wrinkle_wavelength =
        changes ? 2.0 * change_edge_len / changes : 0.0;

    bool vvalid = false;
    out.volume = signed_volume(m, pos, vvalid);
    out.volume_valid = vvalid && b.rest_volume_valid;
    if (out.volume_valid && std::abs(b.rest_volume) > 1e-12) {
        out.volume_ratio = std::abs(out.volume) / std::abs(b.rest_volume);
        out.volume_preservation =
            1.0 - std::min(1.0, std::abs(out.volume_ratio - 1.0));
    }

    Mat4 world = s.world_matrix(pr.node);
    bool first = true;
    Vec3 csum{0, 0, 0};
    std::vector<Vec3> wp;
    wp.reserve(pos.size());
    for (const Vec3& q : pos) {
        Vec3 p = transform_point(world, q);
        wp.push_back(p);
        csum += p;
        if (first) { out.bbox_min = p; out.bbox_max = p; first = false; }
        out.bbox_min.x = std::min(out.bbox_min.x, p.x);
        out.bbox_min.y = std::min(out.bbox_min.y, p.y);
        out.bbox_min.z = std::min(out.bbox_min.z, p.z);
        out.bbox_max.x = std::max(out.bbox_max.x, p.x);
        out.bbox_max.y = std::max(out.bbox_max.y, p.y);
        out.bbox_max.z = std::max(out.bbox_max.z, p.z);
    }
    if (!pos.empty())
        out.centroid = csum * (1.0f / static_cast<float>(pos.size()));

    // Self-collision scan in world space (separation = 2*thickness).
    out.self_separation = 2.0 * b.thickness;
    out.self_min_distance = out.self_separation;
    if (out.self_separation > 0) {
        auto tris = mesh_triangles(m);
        auto nbr = adjacency(pos.size(), edges);
        SelfScan sc = self_scan(wp, tris, nbr, out.self_separation);
        out.self_violating_pairs = static_cast<int>(sc.contacts.size());
        out.self_max_penetration = sc.max_penetration;
        out.self_min_distance = sc.min_distance;
    }

    // Clearance: collider sphere if declared, else ground plane.
    Vec3 center;
    double radius = 0;
    std::string cerr;
    out.has_collider = collider_sphere(s, b, center, radius, cerr);
    out.collider_center = center;
    out.collider_radius = radius;
    std::vector<std::pair<double, int>> pens;
    double cmin = 1e30, csum_d = 0;
    for (size_t i = 0; i < wp.size(); ++i) {
        double d;
        if (out.has_collider)
            d = length(wp[i] - center) - radius - b.thickness;
        else
            d = wp[i].y - b.ground_y - b.thickness;
        cmin = std::min(cmin, d);
        csum_d += d;
        if (d < 0) {
            ++out.interpenetrating;
            out.max_penetration = std::max(out.max_penetration, -d);
            pens.push_back({d, static_cast<int>(i)});
        }
    }
    out.clearance_min = wp.empty() ? 0 : cmin;
    out.clearance_mean =
        wp.empty() ? 0 : csum_d / static_cast<double>(wp.size());
    std::sort(pens.begin(), pens.end());
    for (size_t i = 0; i < pens.size() && i < 8; ++i)
        out.worst_vertices.push_back(pens[i].second);

    out.ok = true;
    return out;
}

json measure_json(const ClothBody& b, const Measure& m) {
    json worst = json::array();
    for (int v : m.worst_vertices) worst.push_back(v);
    return {
        {"body", b.name}, {"kind", b.kind}, {"target", b.target},
        {"collider", b.collider},
        {"vertices", m.vertices}, {"edges", m.edges}, {"faces", m.faces},
        {"stretch_mean", m.stretch_mean}, {"stretch_max", m.stretch_max},
        {"stretch_p95", m.stretch_p95},
        {"shear_mean_deg", m.shear_mean_deg},
        {"shear_max_deg", m.shear_max_deg},
        {"wrinkle_wavelength", m.wrinkle_wavelength},
        {"wrinkle_amplitude", m.wrinkle_amplitude},
        {"wrinkle_sign_changes", m.wrinkle_sign_changes},
        {"area", m.area}, {"rest_area", m.rest_area},
        {"area_ratio", m.rest_area > 0 ? m.area / m.rest_area : 0.0},
        {"volume", m.volume}, {"volume_valid", m.volume_valid},
        {"rest_volume", b.rest_volume},
        {"volume_ratio", m.volume_ratio},
        {"volume_preservation", m.volume_preservation},
        {"mean_edge_length", m.mean_edge},
        {"clearance_min", m.clearance_min},
        {"clearance_mean", m.clearance_mean},
        {"interpenetrating_vertices", m.interpenetrating},
        {"max_penetration", m.max_penetration},
        {"worst_vertices", worst},
        {"self_violating_pairs", m.self_violating_pairs},
        {"self_max_penetration", m.self_max_penetration},
        {"self_min_distance", m.self_min_distance},
        {"self_separation", m.self_separation},
        {"self_resolved", m.self_violating_pairs == 0},
        {"has_collider", m.has_collider},
        {"collider_radius", m.collider_radius},
    };
}

json body_json(const ClothBody& b) {
    return {
        {"name", b.name}, {"kind", b.kind}, {"target", b.target},
        {"collider", b.collider}, {"stiffness", b.stiffness},
        {"shear_stiffness", b.shear_stiffness},
        {"bend_stiffness", b.bend_stiffness}, {"damping", b.damping},
        {"thickness", b.thickness}, {"pressure", b.pressure},
        {"gravity", b.gravity}, {"pin_mode", b.pin_mode},
        {"tension", b.tension}, {"wind_speed", b.wind_speed},
        {"ground_y", b.ground_y}, {"enabled", b.enabled},
        {"rest_vertices", static_cast<int>(b.rest_positions.size())},
        {"rest_volume", b.rest_volume},
        {"rest_volume_valid", b.rest_volume_valid},
        {"has_drape", b.has_drape},
        {"drape_converged", b.drape_converged},
        {"drape_residual", b.drape_residual},
    };
}

bool apply_params(ClothBody& b, const json& op, const char* opn,
                  std::string& err) {
    auto set_num = [&](const char* k, double lo, double hi, double& dst) {
        if (!op.contains(k)) return true;
        if (!op[k].is_number()) {
            err = std::string(opn) + ": " + k + " must be a number";
            return false;
        }
        double v = op[k].get<double>();
        if (!ranged(k, lo, hi, v, err)) {
            err = std::string(opn) + ": " + err;
            return false;
        }
        dst = v;
        return true;
    };
    if (!set_num("stiffness", 0, 1, b.stiffness)) return false;
    if (!set_num("shear_stiffness", 0, 1, b.shear_stiffness)) return false;
    if (!set_num("bend_stiffness", 0, 1, b.bend_stiffness)) return false;
    if (!set_num("damping", 0, 0.9, b.damping)) return false;
    if (!set_num("thickness", 0, 1, b.thickness)) return false;
    if (!set_num("pressure", -0.9, 2, b.pressure)) return false;
    if (!set_num("gravity", -50, 50, b.gravity)) return false;
    if (!set_num("tension", 0, 1, b.tension)) return false;
    if (!set_num("wind_speed", 0, 100, b.wind_speed)) return false;
    if (!set_num("ground_y", -1e6, 1e6, b.ground_y)) return false;
    if (op.contains("pin_mode")) {
        std::string p = str(op, "pin_mode");
        if (!valid_pin(p)) {
            err = std::string(opn) +
                  ": pin_mode must be none, top, bottom or corners";
            return false;
        }
        b.pin_mode = p;
    }
    if (op.contains("collider")) b.collider = str(op, "collider");
    if (op.contains("enabled")) b.enabled = boolean(op, "enabled", b.enabled);
    return true;
}

bool make_body(Scene& s, const json& op, const char* opn, ClothBody& out,
               std::string& err) {
    std::string name = body_name(op);
    std::string target = str(op, "target");
    if (target.empty()) target = str(op, "mesh");
    if (name.empty()) {
        err = std::string(opn) + ": 'name' is required";
        return false;
    }
    if (target.empty()) {
        err = std::string(opn) + ": 'target' (mesh node) is required";
        return false;
    }
    if (find_body(s, name)) {
        err = std::string(opn) + ": cloth body '" + name + "' already exists";
        return false;
    }
    PartRef pr;
    if (!resolve_part(s, target, pr, err)) {
        err = std::string(opn) + ": " + err;
        return false;
    }
    out.name = name;
    out.target = target;
    out.kind = str(op, "kind", "cloth");
    if (!valid_kind(out.kind)) {
        err = std::string(opn) + ": kind must be cloth, soft or membrane";
        return false;
    }
    if (!apply_params(out, op, opn, err)) return false;
    if (!out.collider.empty()) {
        PartRef cr;
        std::string cerr;
        if (!resolve_part(s, out.collider, cr, cerr)) {
            err = std::string(opn) + ": collider " + cerr;
            return false;
        }
        if (out.collider == target) {
            err = std::string(opn) + ": collider must not be the target itself";
            return false;
        }
    }
    const Mesh& m = s.meshes[static_cast<size_t>(pr.mesh)];
    out.rest_positions = m.positions;
    bool vv = false;
    out.rest_volume = signed_volume(m, m.positions, vv);
    out.rest_volume_valid = vv;
    return true;
}

}  // namespace

nlohmann::json cloth_bodies_to_json(const std::vector<ClothBody>& bodies) {
    json arr = json::array();
    for (const ClothBody& b : bodies) {
        json j = body_json(b);
        json rest = json::array();
        for (const Vec3& p : b.rest_positions)
            rest.push_back({p.x, p.y, p.z});
        j["rest_positions"] = rest;
        j["drape_steps"] = b.drape_steps;
        j["drape_iterations"] = b.drape_iterations;
        j["drape_max_stretch"] = b.drape_max_stretch;
        arr.push_back(j);
    }
    return arr;
}

void cloth_bodies_from_json(const nlohmann::json& j,
                            std::vector<ClothBody>& bodies) {
    bodies.clear();
    if (!j.is_array()) return;
    for (const auto& e : j) {
        if (!e.is_object()) continue;
        ClothBody b;
        b.name = str(e, "name");
        b.kind = str(e, "kind", "cloth");
        b.target = str(e, "target");
        b.collider = str(e, "collider");
        if (b.name.empty() || b.target.empty() || !valid_kind(b.kind))
            continue;
        std::string err;
        json params = e;
        if (!apply_params(b, params, "cloth_bodies_from_json", err)) continue;
        if (!e.contains("rest_positions") ||
            !e["rest_positions"].is_array() ||
            e["rest_positions"].empty())
            continue;
        bool bad = false;
        for (const auto& p : e["rest_positions"]) {
            if (!p.is_array() || p.size() != 3 || !p[0].is_number() ||
                !p[1].is_number() || !p[2].is_number()) {
                bad = true;
                break;
            }
            b.rest_positions.push_back({static_cast<float>(p[0].get<double>()),
                                        static_cast<float>(p[1].get<double>()),
                                        static_cast<float>(p[2].get<double>())});
        }
        if (bad) continue;
        b.rest_volume = num(e, "rest_volume", 0);
        b.rest_volume_valid = boolean(e, "rest_volume_valid", false);
        b.has_drape = boolean(e, "has_drape", false);
        b.drape_converged = boolean(e, "drape_converged", false);
        b.drape_steps = static_cast<int>(num(e, "drape_steps", 0));
        b.drape_iterations = static_cast<int>(num(e, "drape_iterations", 0));
        b.drape_residual = num(e, "drape_residual", 0);
        b.drape_max_stretch = num(e, "drape_max_stretch", 0);
        bodies.push_back(b);
    }
}

namespace {

ClothResult measured(Scene& s, const json& op, const char* opn,
                     Measure& m, ClothBody*& b) {
    std::string err;
    b = resolve_body(s, op, opn, err);
    if (!b) return fail(err);
    m = measure(s, *b);
    if (!m.ok) return fail(std::string(opn) + ": " + m.error);
    return ok(json::object());
}

struct GateFinding {
    std::string defect;
    double value = 0, threshold = 0;
};

std::vector<GateFinding> gate_findings(const ClothBody& b, const Measure& m,
                                       const json& op) {
    std::vector<GateFinding> out;
    double max_stretch = num(op, "max_stretch", 0.25);
    double max_shear = num(op, "max_shear_deg", 25.0);
    double min_pres = num(op, "min_volume_preservation", 0.8);
    if (m.stretch_max > max_stretch)
        out.push_back({"stretch", m.stretch_max, max_stretch});
    if (m.shear_max_deg > max_shear)
        out.push_back({"shear", m.shear_max_deg, max_shear});
    if (m.interpenetrating > 0)
        out.push_back({"interpenetration",
                       static_cast<double>(m.interpenetrating), 0});
    if (m.self_violating_pairs > 0)
        out.push_back({"self_interpenetration", m.self_max_penetration, 0});
    if (b.kind == "soft" && m.volume_valid &&
        m.volume_preservation < min_pres)
        out.push_back({"volume_preservation", m.volume_preservation, min_pres});
    if (b.has_drape && !b.drape_converged)
        out.push_back({"drape_not_converged", b.drape_residual, 0});
    return out;
}

double flutter_risk(const ClothBody& b, const Measure& m) {
    // Stated model: risk rises with wind and span, falls with
    // tension and stiffness. Area-normalised span = sqrt(area).
    double span = std::sqrt(std::max(m.area, 0.0));
    double drive = b.wind_speed * span;
    double resist = 0.05 + b.tension * 2.0 + b.stiffness;
    return clampd(drive / (drive + resist * 4.0), 0, 1);
}

}  // namespace

ClothResult cloth_body_list_op(Scene& s, const nlohmann::json& op) {
    (void)op;
    json arr = json::array();
    for (const ClothBody& b : s.cloth_bodies) arr.push_back(body_json(b));
    return ok({{"bodies", arr},
               {"count", static_cast<int>(s.cloth_bodies.size())}});
}

ClothResult cloth_body_inspect_op(Scene& s, const nlohmann::json& op) {
    Measure m;
    ClothBody* b = nullptr;
    ClothResult r = measured(s, op, "cloth_body_inspect", m, b);
    if (!r.ok) return r;
    json data = body_json(*b);
    data["measure"] = measure_json(*b, m);
    return ok(data);
}

ClothResult cloth_quality_report_op(Scene& s, const nlohmann::json& op) {
    Measure m;
    ClothBody* b = nullptr;
    ClothResult r = measured(s, op, "cloth_quality_report", m, b);
    if (!r.ok) return r;
    json data = measure_json(*b, m);
    double score = 1.0 - clampd(m.stretch_mean * 2.0, 0, 0.4) -
                   clampd(m.shear_mean_deg / 90.0, 0, 0.3) -
                   (m.interpenetrating ? 0.3 : 0.0) -
                   (m.self_violating_pairs ? 0.3 : 0.0);
    data["quality_score"] = clampd(score, 0, 1);
    data["model"] =
        "stretch=per-edge |len-rest|/rest; shear=corner angle change "
        "deg; wrinkle=curvature sign-change spacing";
    return ok(data);
}

ClothResult cloth_stretch_report_op(Scene& s, const nlohmann::json& op) {
    Measure m;
    ClothBody* b = nullptr;
    ClothResult r = measured(s, op, "cloth_stretch_report", m, b);
    if (!r.ok) return r;
    double limit = num(op, "max_stretch", 0.25);
    return ok({{"body", b->name}, {"stretch_mean", m.stretch_mean},
               {"stretch_max", m.stretch_max}, {"stretch_p95", m.stretch_p95},
               {"edges", m.edges}, {"max_stretch_limit", limit},
               {"over_limit", m.stretch_max > limit}});
}

ClothResult cloth_shear_report_op(Scene& s, const nlohmann::json& op) {
    Measure m;
    ClothBody* b = nullptr;
    ClothResult r = measured(s, op, "cloth_shear_report", m, b);
    if (!r.ok) return r;
    double limit = num(op, "max_shear_deg", 25.0);
    return ok({{"body", b->name}, {"shear_mean_deg", m.shear_mean_deg},
               {"shear_max_deg", m.shear_max_deg},
               {"max_shear_deg_limit", limit},
               {"over_limit", m.shear_max_deg > limit}});
}

ClothResult cloth_wrinkle_report_op(Scene& s, const nlohmann::json& op) {
    Measure m;
    ClothBody* b = nullptr;
    ClothResult r = measured(s, op, "cloth_wrinkle_report", m, b);
    if (!r.ok) return r;
    return ok({{"body", b->name},
               {"wrinkle_wavelength", m.wrinkle_wavelength},
               {"wrinkle_amplitude", m.wrinkle_amplitude},
               {"wrinkle_sign_changes", m.wrinkle_sign_changes},
               {"mean_edge_length", m.mean_edge},
               {"smooth", m.wrinkle_sign_changes == 0}});
}

ClothResult cloth_drape_report_op(Scene& s, const nlohmann::json& op) {
    std::string err;
    ClothBody* b = resolve_body(s, op, "cloth_drape_report", err);
    if (!b) return fail(err);
    if (!b->has_drape)
        return fail("cloth_drape_report: body '" + b->name +
                    "' has no drape run recorded (fix: cloth_drape_run)");
    return ok({{"body", b->name}, {"converged", b->drape_converged},
               {"steps", b->drape_steps},
               {"iterations", b->drape_iterations},
               {"residual", b->drape_residual},
               {"max_stretch", b->drape_max_stretch}});
}

ClothResult soft_body_volume_op(Scene& s, const nlohmann::json& op) {
    Measure m;
    ClothBody* b = nullptr;
    ClothResult r = measured(s, op, "soft_body_volume", m, b);
    if (!r.ok) return r;
    if (!m.volume_valid)
        return fail("soft_body_volume: target '" + b->target +
                    "' is not a closed manifold mesh; volume is undefined "
                    "for open cloth (no fake number)");
    return ok({{"body", b->name}, {"volume", m.volume},
               {"rest_volume", b->rest_volume},
               {"volume_ratio", m.volume_ratio},
               {"volume_preservation", m.volume_preservation},
               {"target_ratio", 1.0 + b->pressure}});
}

ClothResult soft_body_report_op(Scene& s, const nlohmann::json& op) {
    Measure m;
    ClothBody* b = nullptr;
    ClothResult r = measured(s, op, "soft_body_report", m, b);
    if (!r.ok) return r;
    json data = measure_json(*b, m);
    data["pressure"] = b->pressure;
    data["target_ratio"] = 1.0 + b->pressure;
    data["ratio_error"] =
        m.volume_valid ? std::abs(m.volume_ratio - (1.0 + b->pressure)) : 0.0;
    return ok(data);
}

ClothResult collision_clearance_op(Scene& s, const nlohmann::json& op) {
    Measure m;
    ClothBody* b = nullptr;
    ClothResult r = measured(s, op, "collision_clearance", m, b);
    if (!r.ok) return r;
    json worst = json::array();
    for (int v : m.worst_vertices) worst.push_back(v);
    return ok({{"body", b->name}, {"collider", b->collider},
               {"has_collider", m.has_collider},
               {"collider_radius", m.collider_radius},
               {"thickness", b->thickness},
               {"clearance_min", m.clearance_min},
               {"clearance_mean", m.clearance_mean},
               {"interpenetrating_vertices", m.interpenetrating},
               {"max_penetration", m.max_penetration},
               {"worst_vertices", worst},
               {"clear", m.interpenetrating == 0}});
}

ClothResult membrane_tension_op(Scene& s, const nlohmann::json& op) {
    Measure m;
    ClothBody* b = nullptr;
    ClothResult r = measured(s, op, "membrane_tension", m, b);
    if (!r.ok) return r;
    double eff = b->tension * (1.0 + m.stretch_mean);
    return ok({{"body", b->name}, {"declared_tension", b->tension},
               {"mean_strain", m.stretch_mean},
               {"effective_tension", eff},
               {"area", m.area}, {"rest_area", m.rest_area},
               {"area_ratio", m.rest_area > 0 ? m.area / m.rest_area : 0.0},
               {"slack", eff < 0.15}, {"over_taut", eff > 1.2}});
}

ClothResult membrane_flutter_report_op(Scene& s, const nlohmann::json& op) {
    Measure m;
    ClothBody* b = nullptr;
    ClothResult r = measured(s, op, "membrane_flutter_report", m, b);
    if (!r.ok) return r;
    double wind = num(op, "wind_speed", b->wind_speed);
    ClothBody probe = *b;
    probe.wind_speed = wind;
    double risk = flutter_risk(probe, m);
    return ok({{"body", b->name}, {"wind_speed", wind},
               {"tension", b->tension}, {"span", std::sqrt(std::max(m.area, 0.0))},
               {"flutter_risk", risk},
               {"verdict", risk < 0.33 ? "stable"
                           : risk < 0.66 ? "marginal" : "flutter_prone"}});
}

ClothResult cloth_compare_op(Scene& s, const nlohmann::json& op) {
    std::string an = str(op, "body_a"), bn = str(op, "body_b");
    if (an.empty()) an = str(op, "a");
    if (bn.empty()) bn = str(op, "b");
    if (an.empty() || bn.empty())
        return fail("cloth_compare: 'body_a' and 'body_b' are required");
    ClothBody* a = find_body(s, an);
    ClothBody* bb = find_body(s, bn);
    if (!a) return fail("cloth_compare: no cloth body named '" + an + "'");
    if (!bb) return fail("cloth_compare: no cloth body named '" + bn + "'");
    Measure ma = measure(s, *a), mb = measure(s, *bb);
    if (!ma.ok) return fail("cloth_compare: " + ma.error);
    if (!mb.ok) return fail("cloth_compare: " + mb.error);
    return ok({{"body_a", an}, {"body_b", bn},
               {"stretch_max_delta", mb.stretch_max - ma.stretch_max},
               {"shear_max_deg_delta", mb.shear_max_deg - ma.shear_max_deg},
               {"clearance_min_delta", mb.clearance_min - ma.clearance_min},
               {"volume_preservation_delta",
                mb.volume_preservation - ma.volume_preservation},
               {"a", measure_json(*a, ma)}, {"b", measure_json(*bb, mb)}});
}

ClothResult cloth_audit_op(Scene& s, const nlohmann::json& op) {
    json arr = json::array();
    int passed = 0, total = 0;
    for (const ClothBody& b : s.cloth_bodies) {
        Measure m = measure(s, b);
        json entry = {{"body", b.name}, {"kind", b.kind}};
        if (!m.ok) {
            entry["error"] = m.error;
            entry["pass"] = false;
        } else {
            auto findings = gate_findings(b, m, op);
            entry["pass"] = findings.empty();
            entry["defect_count"] = static_cast<int>(findings.size());
            entry["measure"] = measure_json(b, m);
            if (findings.empty()) ++passed;
        }
        ++total;
        arr.push_back(entry);
    }
    return ok({{"bodies", arr}, {"passed", passed}, {"total", total},
               {"score", total ? static_cast<double>(passed) / total : 1.0}});
}

ClothResult cloth_gate_op(Scene& s, const nlohmann::json& op) {
    Measure m;
    ClothBody* b = nullptr;
    ClothResult r = measured(s, op, "cloth_gate", m, b);
    if (!r.ok) return r;
    auto findings = gate_findings(*b, m, op);
    json arr = json::array();
    for (auto& f : findings)
        arr.push_back({{"defect", f.defect}, {"value", f.value},
                       {"threshold", f.threshold}, {"body", b->name}});
    return ok({{"body", b->name}, {"pass", findings.empty()},
               {"findings", arr}, {"measure", measure_json(*b, m)}});
}

namespace {

bool translation_only(Scene& s, const ClothBody& b, Vec3& translation,
                      std::string& err) {
    PartRef pr;
    if (!resolve_part(s, b.target, pr, err)) return false;
    const Node& n = s.nodes[static_cast<size_t>(pr.node)];
    // World offset of the node origin (parents included).
    Mat4 world = s.world_matrix(pr.node);
    translation = transform_point(world, Vec3{0, 0, 0});
    Vec3 ex = transform_point(world, Vec3{1, 0, 0}) - translation;
    Vec3 ey = transform_point(world, Vec3{0, 1, 0}) - translation;
    Vec3 ez = transform_point(world, Vec3{0, 0, 1}) - translation;
    auto near = [](Vec3 a, Vec3 c) { return length(a - c) < 1e-4f; };
    if (!near(ex, {1, 0, 0}) || !near(ey, {0, 1, 0}) || !near(ez, {0, 0, 1})) {
        err = "target '" + b.target +
              "' has rotated/scaled world transform; cloth write-back "
              "supports translation only (fix: bake the transform first)";
        return false;
    }
    (void)n;
    return true;
}

std::vector<char> pin_mask(const ClothBody& b,
                           const std::vector<Vec3>& world_pos) {
    std::vector<char> pins(world_pos.size(), 0);
    if (b.pin_mode == "none" || world_pos.empty()) return pins;
    float ymin = 1e30f, ymax = -1e30f, xmin = 1e30f, xmax = -1e30f,
          zmin = 1e30f, zmax = -1e30f;
    for (Vec3 p : world_pos) {
        ymin = std::min(ymin, p.y); ymax = std::max(ymax, p.y);
        xmin = std::min(xmin, p.x); xmax = std::max(xmax, p.x);
        zmin = std::min(zmin, p.z); zmax = std::max(zmax, p.z);
    }
    float tol_y = std::max(1e-6f, (ymax - ymin) * 0.02f);
    float tol_x = std::max(1e-6f, (xmax - xmin) * 0.02f);
    float tol_z = std::max(1e-6f, (zmax - zmin) * 0.02f);
    for (size_t i = 0; i < world_pos.size(); ++i) {
        Vec3 p = world_pos[i];
        if (b.pin_mode == "top" && p.y >= ymax - tol_y) pins[i] = 1;
        if (b.pin_mode == "bottom" && p.y <= ymin + tol_y) pins[i] = 1;
        if (b.pin_mode == "corners" &&
            (std::abs(p.x - xmin) <= tol_x || std::abs(p.x - xmax) <= tol_x) &&
            (std::abs(p.z - zmin) <= tol_z || std::abs(p.z - zmax) <= tol_z) &&
            p.y >= ymax - std::max(tol_y, (ymax - ymin) * 0.5f))
            pins[i] = 1;
    }
    return pins;
}

}  // namespace

ClothResult cloth_body_create_op(Scene& s, const nlohmann::json& op) {
    ClothBody b;
    std::string err;
    if (!make_body(s, op, "cloth_body_create", b, err)) return fail(err);
    s.cloth_bodies.push_back(b);
    Measure m = measure(s, s.cloth_bodies.back());
    json data = body_json(s.cloth_bodies.back());
    if (m.ok) data["measure"] = measure_json(s.cloth_bodies.back(), m);
    return ok(data, "cloth body created with rest shape snapshotted");
}

ClothResult cloth_body_remove_op(Scene& s, const nlohmann::json& op) {
    std::string err;
    ClothBody* b = resolve_body(s, op, "cloth_body_remove", err);
    if (!b) return fail(err);
    std::string name = b->name;
    s.cloth_bodies.erase(
        std::remove_if(s.cloth_bodies.begin(), s.cloth_bodies.end(),
                       [&](const ClothBody& x) { return x.name == name; }),
        s.cloth_bodies.end());
    return ok({{"removed", name},
               {"count", static_cast<int>(s.cloth_bodies.size())}});
}

ClothResult cloth_body_set_op(Scene& s, const nlohmann::json& op) {
    std::string err;
    ClothBody* b = resolve_body(s, op, "cloth_body_set", err);
    if (!b) return fail(err);
    ClothBody next = *b;
    if (op.contains("kind")) {
        std::string k = str(op, "kind");
        if (!valid_kind(k))
            return fail("cloth_body_set: kind must be cloth, soft or membrane");
        next.kind = k;
    }
    if (!apply_params(next, op, "cloth_body_set", err)) return fail(err);
    if (!next.collider.empty()) {
        PartRef cr;
        std::string cerr;
        if (!resolve_part(s, next.collider, cr, cerr))
            return fail("cloth_body_set: collider " + cerr);
        if (next.collider == next.target)
            return fail("cloth_body_set: collider must not be the target itself");
    }
    *b = next;
    return ok(body_json(*b));
}

ClothResult cloth_preset_apply_op(Scene& s, const nlohmann::json& op) {
    std::string preset = str(op, "preset");
    struct Preset { const char* kind; double stiff, shear, bend, damp, thick, tension; };
    std::map<std::string, Preset> presets = {
        {"cotton_garment", {"cloth", 0.85, 0.45, 0.15, 0.12, 0.01, 0.4}},
        {"silk_drape", {"cloth", 0.6, 0.25, 0.05, 0.06, 0.005, 0.25}},
        {"denim", {"cloth", 0.97, 0.8, 0.5, 0.15, 0.02, 0.7}},
        {"soft_tissue", {"soft", 0.7, 0.6, 0.3, 0.08, 0.01, 0.5}},
        {"inflated_balloon", {"soft", 0.9, 0.7, 0.2, 0.02, 0.01, 0.8}},
        {"wing_membrane", {"membrane", 0.95, 0.85, 0.1, 0.02, 0.004, 0.75}},
        {"ear_membrane", {"membrane", 0.9, 0.8, 0.15, 0.02, 0.004, 0.6}},
    };
    auto it = presets.find(preset);
    if (it == presets.end())
        return fail("cloth_preset_apply: unknown preset '" + preset +
                    "' (cotton_garment, silk_drape, denim, soft_tissue, "
                    "inflated_balloon, wing_membrane, ear_membrane)");
    json create = op;
    create["kind"] = it->second.kind;
    ClothBody b;
    std::string err;
    if (!make_body(s, create, "cloth_preset_apply", b, err)) return fail(err);
    // Preset values apply unless the caller overrode them.
    if (!op.contains("stiffness")) b.stiffness = it->second.stiff;
    if (!op.contains("shear_stiffness")) b.shear_stiffness = it->second.shear;
    if (!op.contains("bend_stiffness")) b.bend_stiffness = it->second.bend;
    if (!op.contains("damping")) b.damping = it->second.damp;
    if (!op.contains("thickness")) b.thickness = it->second.thick;
    if (!op.contains("tension")) b.tension = it->second.tension;
    if (preset == "inflated_balloon" && !op.contains("pressure"))
        b.pressure = 0.15;
    s.cloth_bodies.push_back(b);
    Measure m = measure(s, s.cloth_bodies.back());
    json data = body_json(s.cloth_bodies.back());
    data["preset"] = preset;
    if (m.ok) data["measure"] = measure_json(s.cloth_bodies.back(), m);
    return ok(data, "preset applied, rest shape snapshotted");
}

ClothResult cloth_pin_set_op(Scene& s, const nlohmann::json& op) {
    std::string err;
    ClothBody* b = resolve_body(s, op, "cloth_pin_set", err);
    if (!b) return fail(err);
    std::string mode = str(op, "pin_mode", str(op, "mode"));
    if (!valid_pin(mode))
        return fail("cloth_pin_set: pin_mode must be none, top, bottom or corners");
    b->pin_mode = mode;
    PartRef pr;
    if (!resolve_part(s, b->target, pr, err)) return fail("cloth_pin_set: " + err);
    const Mesh& m = s.meshes[static_cast<size_t>(pr.mesh)];
    Mat4 world = s.world_matrix(pr.node);
    std::vector<Vec3> wp;
    for (Vec3 q : m.positions) wp.push_back(transform_point(world, q));
    auto pins = pin_mask(*b, wp);
    int count = 0;
    for (char p : pins) count += p ? 1 : 0;
    return ok({{"body", b->name}, {"pin_mode", mode}, {"pinned_vertices", count}});
}

ClothResult cloth_drape_run_op(Scene& s, const nlohmann::json& op) {
    std::string err;
    ClothBody* b = resolve_body(s, op, "cloth_drape_run", err);
    if (!b) return fail(err);
    Vec3 translation;
    if (!translation_only(s, *b, translation, err))
        return fail("cloth_drape_run: " + err);
    PartRef pr;
    if (!resolve_part(s, b->target, pr, err))
        return fail("cloth_drape_run: " + err);
    Mesh& mesh = s.meshes[static_cast<size_t>(pr.mesh)];
    if (b->rest_positions.size() != mesh.positions.size())
        return fail("cloth_drape_run: rest shape mismatch (fix: re-create body)");
    int steps = static_cast<int>(num(op, "steps", 180));
    int iterations = static_cast<int>(num(op, "iterations", 20));
    double dt = num(op, "dt", 1.0 / 60.0);
    double tol = num(op, "tolerance", 0.05);
    if (steps < 1 || steps > 5000)
        return fail("cloth_drape_run: steps must be in [1,5000]");
    if (iterations < 1 || iterations > 200)
        return fail("cloth_drape_run: iterations must be in [1,200]");
    if (!(dt > 0 && dt <= 0.1))
        return fail("cloth_drape_run: dt must be in (0,0.1]");
    if (!(tol > 0))
        return fail("cloth_drape_run: tolerance must be positive");
    bool self_collision = boolean(op, "self_collision", true);
    double self_sep = num(op, "separation", 2.0 * b->thickness);
    if (self_collision && !(self_sep > 0 && self_sep <= 2))
        return fail("cloth_drape_run: separation must be in (0,2] "
                    "(default 2*thickness; fix: set thickness > 0, "
                    "pass separation, or self_collision=false)");

    Measure before = measure(s, *b);
    size_t n = mesh.positions.size();
    std::vector<Vec3> pos(n), prev(n), vel(n, Vec3{0, 0, 0});
    for (size_t i = 0; i < n; ++i) pos[i] = mesh.positions[i] + translation;
    auto pins = pin_mask(*b, pos);
    auto edges = mesh_edges(mesh);
    std::vector<double> rest_len;
    for (auto& e : edges)
        rest_len.push_back(length(b->rest_positions[e.first] -
                                  b->rest_positions[e.second]));
    // Shear constraints: quad diagonals, projected at
    // shear_stiffness. Without these a draped sheet shears freely
    // and triangle area collapses (measured in acceptance).
    std::vector<std::pair<uint32_t, uint32_t>> diagonals;
    std::vector<double> diag_rest;
    {
        std::set<std::pair<uint32_t, uint32_t>> seen;
        for (const Face& f : mesh.faces) {
            if (f.v.size() != 4) continue;
            std::pair<uint32_t, uint32_t> d1 = {f.v[0], f.v[2]};
            std::pair<uint32_t, uint32_t> d2 = {f.v[1], f.v[3]};
            for (auto d : {d1, d2}) {
                if (d.first > d.second) std::swap(d.first, d.second);
                if (!seen.insert(d).second) continue;
                diagonals.push_back(d);
                diag_rest.push_back(length(b->rest_positions[d.first] -
                                           b->rest_positions[d.second]));
            }
        }
    }
    Vec3 center;
    double radius = 0;
    std::string cerr;
    bool has_collider = collider_sphere(s, *b, center, radius, cerr);
    auto self_tris = mesh_triangles(mesh);
    auto self_nbr = adjacency(n, edges);
    std::vector<Vec3> rest_world(n);
    for (size_t i = 0; i < n; ++i)
        rest_world[i] = b->rest_positions[i] + translation;
    SelfScan self_before =
        self_collision ? self_scan(pos, self_tris, self_nbr, self_sep)
                       : SelfScan{};
    double target_volume =
        b->rest_volume_valid ? b->rest_volume * (1.0 + b->pressure) : 0.0;

    double mean_speed = 1e30;
    for (int step = 0; step < steps; ++step) {
        prev = pos;
        for (size_t i = 0; i < n; ++i) {
            if (pins[i]) { vel[i] = {0, 0, 0}; continue; }
            vel[i].y += static_cast<float>(b->gravity * dt);
            vel[i] = vel[i] * static_cast<float>(1.0 - b->damping);
            pos[i] += vel[i] * static_cast<float>(dt);
        }
        for (int it = 0; it < iterations; ++it) {
            for (size_t ei = 0; ei < edges.size(); ++ei) {
                uint32_t a = edges[ei].first, c = edges[ei].second;
                Vec3 d = pos[c] - pos[a];
                double len = length(d);
                if (len < 1e-12 || rest_len[ei] < 1e-12) continue;
                double diff = (len - rest_len[ei]) / len * b->stiffness;
                Vec3 corr = d * static_cast<float>(0.5 * diff);
                if (!pins[a] && !pins[c]) {
                    pos[a] += corr;
                    pos[c] += corr * -1.0f;
                } else if (pins[a] && !pins[c]) {
                    pos[c] += corr * -2.0f;
                } else if (!pins[a] && pins[c]) {
                    pos[a] += corr * 2.0f;
                }
            }
            for (size_t di = 0; di < diagonals.size(); ++di) {
                uint32_t a = diagonals[di].first, c = diagonals[di].second;
                Vec3 d = pos[c] - pos[a];
                double len = length(d);
                if (len < 1e-12 || diag_rest[di] < 1e-12) continue;
                double diff = (len - diag_rest[di]) / len *
                              b->shear_stiffness;
                Vec3 corr = d * static_cast<float>(0.5 * diff);
                if (!pins[a] && !pins[c]) {
                    pos[a] += corr;
                    pos[c] += corr * -1.0f;
                } else if (pins[a] && !pins[c]) {
                    pos[c] += corr * -2.0f;
                } else if (!pins[a] && pins[c]) {
                    pos[a] += corr * 2.0f;
                }
            }
            if (b->kind == "soft" && b->rest_volume_valid &&
                std::abs(target_volume) > 1e-12) {
                // Volume projection: uniform scale about centroid.
                std::vector<Vec3> local(n);
                Vec3 cen{0, 0, 0};
                for (size_t i = 0; i < n; ++i) { local[i] = pos[i]; cen += pos[i]; }
                cen = cen * (1.0f / static_cast<float>(n));
                bool vv = false;
                double vol = signed_volume(mesh, local, vv);
                if (vv && std::abs(vol) > 1e-12) {
                    double ratio = std::abs(target_volume) / std::abs(vol);
                    double scale = std::cbrt(ratio);
                    double f = 1.0 + (scale - 1.0) * 0.5;
                    for (size_t i = 0; i < n; ++i)
                        if (!pins[i]) pos[i] = cen + (pos[i] - cen) * static_cast<float>(f);
                }
            }
            for (size_t i = 0; i < n; ++i) {
                if (pins[i]) continue;
                if (has_collider) {
                    Vec3 d = pos[i] - center;
                    double dist = length(d);
                    double min_dist = radius + b->thickness + 1e-4;
                    if (dist < min_dist) {
                        Vec3 dir = dist > 1e-9 ? d * static_cast<float>(1.0 / dist)
                                               : Vec3{0, 1, 0};
                        pos[i] = center + dir * static_cast<float>(min_dist);
                    }
                }
                double floor_y = b->ground_y + b->thickness + 1e-4;
                if (pos[i].y < floor_y) pos[i].y = static_cast<float>(floor_y);
            }
            if (self_collision)
                self_project(pos, self_tris, self_nbr, pins, self_sep,
                             rest_world);
        }
        double speed_sum = 0;
        for (size_t i = 0; i < n; ++i) {
            vel[i] = (pos[i] - prev[i]) * static_cast<float>(1.0 / dt);
            speed_sum += length(vel[i]);
        }
        mean_speed = n ? speed_sum / static_cast<double>(n) : 0;
    }

    double max_stretch = 0;
    for (size_t ei = 0; ei < edges.size(); ++ei) {
        if (rest_len[ei] < 1e-12) continue;
        double len = length(pos[edges[ei].first] - pos[edges[ei].second]);
        max_stretch = std::max(max_stretch,
                               std::abs(len - rest_len[ei]) / rest_len[ei]);
    }
    double residual = mean_speed;
    bool converged = residual <= tol;
    if (!converged) {
        // Named refusal, scene untouched: no fake settle.
        return fail("cloth_drape_run: did not converge: residual mean_speed=" +
                    std::to_string(residual) + " > tolerance=" +
                    std::to_string(tol) + " after " + std::to_string(steps) +
                    " steps x " + std::to_string(iterations) +
                    " iterations (fix: more steps, higher damping, or "
                    "looser tolerance); mesh left unchanged");
    }
    for (size_t i = 0; i < n; ++i) mesh.positions[i] = pos[i] - translation;
    mesh_sync_render(mesh);
    b->has_drape = true;
    b->drape_converged = true;
    b->drape_steps = steps;
    b->drape_iterations = iterations;
    b->drape_residual = residual;
    b->drape_max_stretch = max_stretch;
    Measure after = measure(s, *b);
    SelfScan self_after =
        self_collision ? self_scan(pos, self_tris, self_nbr, self_sep)
                       : SelfScan{};
    int pinned = 0;
    for (char p : pins) pinned += p ? 1 : 0;
    return ok({{"body", b->name}, {"converged", true},
               {"steps", steps}, {"iterations", iterations},
               {"residual", residual}, {"tolerance", tol},
               {"max_stretch", max_stretch}, {"pinned_vertices", pinned},
               {"self_collision", self_collision},
               {"self_separation", self_collision ? self_sep : 0.0},
               {"self_max_penetration_before",
                self_before.max_penetration},
               {"self_max_penetration_after", self_after.max_penetration},
               {"self_violating_pairs_after",
                static_cast<int>(self_after.contacts.size())},
               {"before", measure_json(*b, before)},
               {"after", measure_json(*b, after)}},
              "drape converged and applied");
}

ClothResult cloth_relax_op(Scene& s, const nlohmann::json& op) {
    std::string err;
    ClothBody* b = resolve_body(s, op, "cloth_relax", err);
    if (!b) return fail(err);
    double factor = num(op, "factor", 0.3);
    int passes = static_cast<int>(num(op, "passes", 5));
    if (!(factor > 0 && factor <= 1))
        return fail("cloth_relax: factor must be in (0,1]");
    if (passes < 1 || passes > 100)
        return fail("cloth_relax: passes must be in [1,100]");
    PartRef pr;
    if (!resolve_part(s, b->target, pr, err)) return fail("cloth_relax: " + err);
    Mesh& mesh = s.meshes[static_cast<size_t>(pr.mesh)];
    Measure before = measure(s, *b);
    if (!before.ok) return fail("cloth_relax: " + before.error);
    auto edges = mesh_edges(mesh);
    std::vector<std::vector<uint32_t>> nbr(mesh.positions.size());
    for (auto& e : edges) {
        nbr[e.first].push_back(e.second);
        nbr[e.second].push_back(e.first);
    }
    Mat4 world = s.world_matrix(pr.node);
    std::vector<Vec3> wp;
    for (Vec3 q : mesh.positions) wp.push_back(transform_point(world, q));
    auto pins = pin_mask(*b, wp);
    for (int pass = 0; pass < passes; ++pass) {
        std::vector<Vec3> next = mesh.positions;
        for (size_t i = 0; i < mesh.positions.size(); ++i) {
            if (pins[i] || nbr[i].empty()) continue;
            Vec3 c{0, 0, 0};
            for (uint32_t j : nbr[i]) c += mesh.positions[j];
            c = c * (1.0f / static_cast<float>(nbr[i].size()));
            next[i] = lerp(mesh.positions[i], c, static_cast<float>(factor));
        }
        mesh.positions = next;
    }
    mesh_sync_render(mesh);
    Measure after = measure(s, *b);
    return ok({{"body", b->name}, {"factor", factor}, {"passes", passes},
               {"stretch_max_before", before.stretch_max},
               {"stretch_max_after", after.stretch_max},
               {"shear_max_deg_before", before.shear_max_deg},
               {"shear_max_deg_after", after.shear_max_deg},
               {"after", measure_json(*b, after)}});
}

ClothResult soft_squash_op(Scene& s, const nlohmann::json& op) {
    std::string err;
    ClothBody* b = resolve_body(s, op, "soft_squash", err);
    if (!b) return fail(err);
    double factor = num(op, "factor", 0.7);
    std::string axis = str(op, "axis", "y");
    bool compensate = boolean(op, "volume_compensate", true);
    if (!(factor > 0.05 && factor <= 3))
        return fail("soft_squash: factor must be in (0.05,3]");
    if (axis != "x" && axis != "y" && axis != "z")
        return fail("soft_squash: axis must be x, y or z");
    PartRef pr;
    if (!resolve_part(s, b->target, pr, err)) return fail("soft_squash: " + err);
    Mesh& mesh = s.meshes[static_cast<size_t>(pr.mesh)];
    Measure before = measure(s, *b);
    if (!before.ok) return fail("soft_squash: " + before.error);
    Vec3 cen{0, 0, 0};
    for (Vec3 q : mesh.positions) cen += q;
    cen = cen * (1.0f / static_cast<float>(mesh.positions.size()));
    double side = compensate ? 1.0 / std::sqrt(factor) : 1.0;
    for (Vec3& q : mesh.positions) {
        Vec3 d = q - cen;
        if (axis == "x") { d.x *= static_cast<float>(factor); d.y *= static_cast<float>(side); d.z *= static_cast<float>(side); }
        if (axis == "y") { d.y *= static_cast<float>(factor); d.x *= static_cast<float>(side); d.z *= static_cast<float>(side); }
        if (axis == "z") { d.z *= static_cast<float>(factor); d.x *= static_cast<float>(side); d.y *= static_cast<float>(side); }
        q = cen + d;
    }
    mesh_sync_render(mesh);
    Measure after = measure(s, *b);
    return ok({{"body", b->name}, {"axis", axis}, {"factor", factor},
               {"volume_compensate", compensate},
               {"volume_ratio_before", before.volume_ratio},
               {"volume_ratio_after", after.volume_ratio},
               {"volume_preservation_before", before.volume_preservation},
               {"volume_preservation_after", after.volume_preservation},
               {"after", measure_json(*b, after)}});
}

ClothResult soft_inflate_op(Scene& s, const nlohmann::json& op) {
    std::string err;
    ClothBody* b = resolve_body(s, op, "soft_inflate", err);
    if (!b) return fail(err);
    Measure before = measure(s, *b);
    if (!before.ok) return fail("soft_inflate: " + before.error);
    if (!before.volume_valid)
        return fail("soft_inflate: target '" + b->target +
                    "' is not a closed manifold mesh; volume undefined");
    double target_ratio = num(op, "target_ratio", 1.0 + b->pressure);
    if (!(target_ratio > 0.05 && target_ratio <= 4))
        return fail("soft_inflate: target_ratio must be in (0.05,4]");
    PartRef pr;
    if (!resolve_part(s, b->target, pr, err)) return fail("soft_inflate: " + err);
    Mesh& mesh = s.meshes[static_cast<size_t>(pr.mesh)];
    Vec3 cen{0, 0, 0};
    for (Vec3 q : mesh.positions) cen += q;
    cen = cen * (1.0f / static_cast<float>(mesh.positions.size()));
    double scale = std::cbrt(target_ratio / std::max(before.volume_ratio, 1e-12));
    for (Vec3& q : mesh.positions)
        q = cen + (q - cen) * static_cast<float>(scale);
    mesh_sync_render(mesh);
    Measure after = measure(s, *b);
    return ok({{"body", b->name}, {"target_ratio", target_ratio},
               {"scale_applied", scale},
               {"volume_ratio_before", before.volume_ratio},
               {"volume_ratio_after", after.volume_ratio},
               {"volume_preservation_after", after.volume_preservation},
               {"after", measure_json(*b, after)}});
}

ClothResult collision_repair_op(Scene& s, const nlohmann::json& op) {
    std::string err;
    ClothBody* b = resolve_body(s, op, "collision_repair", err);
    if (!b) return fail(err);
    Vec3 translation;
    if (!translation_only(s, *b, translation, err))
        return fail("collision_repair: " + err);
    double margin = num(op, "margin", 0.0);
    if (!(margin >= 0 && margin <= 1))
        return fail("collision_repair: margin must be in [0,1]");
    PartRef pr;
    if (!resolve_part(s, b->target, pr, err))
        return fail("collision_repair: " + err);
    Mesh& mesh = s.meshes[static_cast<size_t>(pr.mesh)];
    Measure before = measure(s, *b);
    if (!before.ok) return fail("collision_repair: " + before.error);
    Vec3 center;
    double radius = 0;
    std::string cerr;
    bool has_collider = collider_sphere(s, *b, center, radius, cerr);
    int moved = 0;
    for (Vec3& q : mesh.positions) {
        Vec3 wp = q + translation;
        bool changed = false;
        if (has_collider) {
            Vec3 d = wp - center;
            double dist = length(d);
            double min_dist = radius + b->thickness + margin + 1e-4;
            if (dist < min_dist) {
                Vec3 dir = dist > 1e-9 ? d * static_cast<float>(1.0 / dist)
                                       : Vec3{0, 1, 0};
                wp = center + dir * static_cast<float>(min_dist);
                changed = true;
            }
        }
        double floor_y = b->ground_y + b->thickness + margin + 1e-4;
        if (wp.y < floor_y) { wp.y = static_cast<float>(floor_y); changed = true; }
        if (changed) { q = wp - translation; ++moved; }
    }
    if (moved) mesh_sync_render(mesh);
    Measure after = measure(s, *b);
    return ok({{"body", b->name}, {"moved_vertices", moved},
               {"interpenetrating_before", before.interpenetrating},
               {"interpenetrating_after", after.interpenetrating},
               {"max_penetration_before", before.max_penetration},
               {"max_penetration_after", after.max_penetration},
               {"clearance_min_after", after.clearance_min},
               {"after", measure_json(*b, after)}});
}

ClothResult membrane_tension_set_op(Scene& s, const nlohmann::json& op) {
    std::string err;
    ClothBody* b = resolve_body(s, op, "membrane_tension_set", err);
    if (!b) return fail(err);
    double tension = num(op, "tension", -1);
    if (!(tension >= 0 && tension <= 1))
        return fail("membrane_tension_set: tension must be in [0,1]");
    double before_t = b->tension;
    b->tension = tension;
    if (op.contains("wind_speed")) {
        double w = num(op, "wind_speed", b->wind_speed);
        if (!(w >= 0 && w <= 100)) {
            b->tension = before_t;
            return fail("membrane_tension_set: wind_speed must be in [0,100]");
        }
        b->wind_speed = w;
    }
    Measure m = measure(s, *b);
    if (!m.ok) return fail("membrane_tension_set: " + m.error);
    return ok({{"body", b->name}, {"tension_before", before_t},
               {"tension_after", b->tension},
               {"effective_tension", b->tension * (1.0 + m.stretch_mean)},
               {"flutter_risk", flutter_risk(*b, m)}});
}

ClothResult cloth_copy_op(Scene& s, const nlohmann::json& op) {
    std::string err;
    ClothBody* b = resolve_body(s, op, "cloth_copy", err);
    if (!b) return fail(err);
    std::string name = str(op, "new_name", str(op, "to"));
    if (name.empty())
        return fail("cloth_copy: 'new_name' is required");
    if (find_body(s, name))
        return fail("cloth_copy: cloth body '" + name + "' already exists");
    ClothBody copy = *b;
    copy.name = name;
    std::string target = str(op, "target");
    if (!target.empty() && target != copy.target) {
        PartRef pr;
        if (!resolve_part(s, target, pr, err))
            return fail("cloth_copy: " + err);
        const Mesh& m = s.meshes[static_cast<size_t>(pr.mesh)];
        copy.target = target;
        copy.rest_positions = m.positions;
        bool vv = false;
        copy.rest_volume = signed_volume(m, m.positions, vv);
        copy.rest_volume_valid = vv;
        copy.has_drape = false;
    }
    s.cloth_bodies.push_back(copy);
    return ok(body_json(s.cloth_bodies.back()));
}

ClothResult cloth_repair_pass_op(Scene& s, const nlohmann::json& op) {
    std::string err;
    ClothBody* b = resolve_body(s, op, "cloth_repair_pass", err);
    if (!b) return fail(err);
    Measure before = measure(s, *b);
    if (!before.ok) return fail("cloth_repair_pass: " + before.error);
    auto findings_before = gate_findings(*b, before, op);
    json actions = json::array();
    std::string name = b->name;
    if (before.interpenetrating > 0) {
        ClothResult r = collision_repair_op(s, {{"op", "collision_repair"},
                                                {"body", name}});
        if (!r.ok) return r;
        actions.push_back("collision_repair moved " +
                          std::to_string(r.data.value("moved_vertices", 0)) +
                          " vertices");
        b = find_body(s, name);
    }
    Measure mid0 = measure(s, *b);
    if (mid0.self_violating_pairs > 0) {
        ClothResult r = cloth_self_collision_resolve_op(
            s, {{"op", "cloth_self_collision_resolve"}, {"body", name}});
        if (!r.ok) return r;
        actions.push_back(
            "cloth_self_collision_resolve converged=" +
            std::string(r.data.value("converged", false) ? "true"
                                                          : "false"));
        b = find_body(s, name);
    }
    Measure mid = measure(s, *b);
    if (mid.stretch_max > num(op, "max_stretch", 0.25) ||
        mid.shear_max_deg > num(op, "max_shear_deg", 25.0)) {
        ClothResult r = cloth_relax_op(s, {{"op", "cloth_relax"},
                                           {"body", name},
                                           {"factor", num(op, "factor", 0.3)},
                                           {"passes", num(op, "passes", 8)}});
        if (!r.ok) return r;
        actions.push_back("cloth_relax");
        b = find_body(s, name);
        // Relax can push vertices back into the collider; re-clear.
        Measure m2 = measure(s, *b);
        if (m2.interpenetrating > 0) {
            ClothResult r2 = collision_repair_op(
                s, {{"op", "collision_repair"}, {"body", name}});
            if (!r2.ok) return r2;
            actions.push_back("collision_repair (post-relax)");
            b = find_body(s, name);
        }
        Measure m3 = measure(s, *b);
        if (m3.self_violating_pairs > 0) {
            ClothResult r3 = cloth_self_collision_resolve_op(
                s, {{"op", "cloth_self_collision_resolve"},
                    {"body", name}});
            if (!r3.ok) return r3;
            actions.push_back("cloth_self_collision_resolve (post-relax)");
            b = find_body(s, name);
        }
    }
    Measure after = measure(s, *b);
    if (b->kind == "soft" && after.volume_valid &&
        after.volume_preservation <
            num(op, "min_volume_preservation", 0.8)) {
        ClothResult r = soft_inflate_op(s, {{"op", "soft_inflate"},
                                            {"body", name}});
        if (!r.ok) return r;
        actions.push_back("soft_inflate to target ratio");
        b = find_body(s, name);
        after = measure(s, *b);
    }
    auto findings_after = gate_findings(*b, after, op);
    return ok({{"body", name}, {"actions", actions},
               {"defects_before", static_cast<int>(findings_before.size())},
               {"defects_after", static_cast<int>(findings_after.size())},
               {"pass_after", findings_after.empty()},
               {"before", measure_json(*b, before)},
               {"after", measure_json(*b, after)}});
}


ClothResult cloth_self_collision_report_op(Scene& s,
                                           const nlohmann::json& op) {
    std::string err;
    ClothBody* b = resolve_body(s, op, "cloth_self_collision_report", err);
    if (!b) return fail(err);
    double separation = 0;
    if (!self_separation(*b, op, "cloth_self_collision_report",
                         separation, err))
        return fail(err);
    double tolerance = num(op, "tolerance", 1e-4);
    if (!(tolerance >= 0 && tolerance <= 0.1))
        return fail("cloth_self_collision_report: tolerance must be in "
                    "[0,0.1]");
    PartRef pr;
    if (!resolve_part(s, b->target, pr, err))
        return fail("cloth_self_collision_report: " + err);
    const Mesh& mesh = s.meshes[static_cast<size_t>(pr.mesh)];
    if (b->rest_positions.size() != mesh.positions.size())
        return fail("cloth_self_collision_report: rest shape mismatch "
                    "(fix: re-create body)");
    Mat4 world = s.world_matrix(pr.node);
    std::vector<Vec3> wp;
    wp.reserve(mesh.positions.size());
    for (Vec3 q : mesh.positions) wp.push_back(transform_point(world, q));
    auto tris = mesh_triangles(mesh);
    auto nbr = adjacency(mesh.positions.size(), mesh_edges(mesh));
    SelfScan sc = self_scan(wp, tris, nbr, separation);
    json data = self_scan_json(sc, tris, separation, tolerance);
    data["body"] = b->name;
    data["thickness"] = b->thickness;
    data["vertices"] = static_cast<int>(mesh.positions.size());
    data["triangles"] = static_cast<int>(tris.size());
    return ok(data);
}

ClothResult cloth_self_collision_resolve_op(Scene& s,
                                            const nlohmann::json& op) {
    std::string err;
    ClothBody* b = resolve_body(s, op, "cloth_self_collision_resolve", err);
    if (!b) return fail(err);
    double separation = 0;
    if (!self_separation(*b, op, "cloth_self_collision_resolve",
                         separation, err))
        return fail(err);
    int iterations = static_cast<int>(num(op, "iterations", 200));
    double tolerance = num(op, "tolerance", 1e-4);
    if (iterations < 1 || iterations > 1000)
        return fail("cloth_self_collision_resolve: iterations must be "
                    "in [1,1000]");
    if (!(tolerance > 0 && tolerance <= 0.01))
        return fail("cloth_self_collision_resolve: tolerance must be "
                    "in (0,0.01]");
    Vec3 translation;
    if (!translation_only(s, *b, translation, err))
        return fail("cloth_self_collision_resolve: " + err);
    PartRef pr;
    if (!resolve_part(s, b->target, pr, err))
        return fail("cloth_self_collision_resolve: " + err);
    Mesh& mesh = s.meshes[static_cast<size_t>(pr.mesh)];
    if (b->rest_positions.size() != mesh.positions.size())
        return fail("cloth_self_collision_resolve: rest shape mismatch "
                    "(fix: re-create body)");
    size_t n = mesh.positions.size();
    std::vector<Vec3> pos(n), start(n), rest(n);
    for (size_t i = 0; i < n; ++i) {
        pos[i] = mesh.positions[i] + translation;
        start[i] = pos[i];
        rest[i] = b->rest_positions[i] + translation;
    }
    auto pins = pin_mask(*b, pos);
    auto edges = mesh_edges(mesh);
    auto tris = mesh_triangles(mesh);
    auto nbr = adjacency(n, edges);
    std::vector<double> rest_len;
    for (auto& e : edges)
        rest_len.push_back(length(b->rest_positions[e.first] -
                                  b->rest_positions[e.second]));
    Vec3 center;
    double radius = 0;
    std::string cerr;
    bool has_collider = collider_sphere(s, *b, center, radius, cerr);

    SelfScan before = self_scan(pos, tris, nbr, separation);
    int rounds = 0;
    int projected_total = 0;
    SelfScan current = before;
    for (int round = 0; round < iterations; ++round) {
        if (current.max_penetration <= tolerance) break;
        ++rounds;
        projected_total +=
            self_project(pos, tris, nbr, pins, separation, rest);
        // Edge-length projection at body stiffness so separation
        // does not stretch the sheet apart.
        for (size_t ei = 0; ei < edges.size(); ++ei) {
            uint32_t a = edges[ei].first, c = edges[ei].second;
            Vec3 d = pos[c] - pos[a];
            double len = length(d);
            if (len < 1e-12 || rest_len[ei] < 1e-12) continue;
            double diff = (len - rest_len[ei]) / len * b->stiffness;
            Vec3 corr = d * static_cast<float>(0.5 * diff);
            if (!pins[a] && !pins[c]) {
                pos[a] += corr;
                pos[c] += corr * -1.0f;
            } else if (pins[a] && !pins[c]) {
                pos[c] += corr * -2.0f;
            } else if (!pins[a] && pins[c]) {
                pos[a] += corr * 2.0f;
            }
        }
        // Ground / collider clearance, same model as drape.
        for (size_t i = 0; i < n; ++i) {
            if (pins[i]) continue;
            if (has_collider) {
                Vec3 d = pos[i] - center;
                double dist = length(d);
                double min_dist = radius + b->thickness + 1e-4;
                if (dist < min_dist) {
                    Vec3 dir = dist > 1e-9
                                   ? d * static_cast<float>(1.0 / dist)
                                   : Vec3{0, 1, 0};
                    pos[i] = center + dir * static_cast<float>(min_dist);
                }
            }
            double floor_y = b->ground_y + b->thickness + 1e-4;
            if (pos[i].y < floor_y)
                pos[i].y = static_cast<float>(floor_y);
        }
        current = self_scan(pos, tris, nbr, separation);
    }
    int moved = 0;
    double max_disp = 0;
    for (size_t i = 0; i < n; ++i) {
        double d = length(pos[i] - start[i]);
        if (d > 1e-9) ++moved;
        max_disp = std::max(max_disp, d);
        mesh.positions[i] = pos[i] - translation;
    }
    if (moved) mesh_sync_render(mesh);
    bool converged = current.max_penetration <= tolerance;
    json data = {{"body", b->name},
                 {"thickness", b->thickness},
                 {"separation", separation},
                 {"tolerance", tolerance},
                 {"iterations", rounds},
                 {"contacts_projected", projected_total},
                 {"moved_vertices", moved},
                 {"max_displacement", max_disp},
                 {"converged", converged},
                 {"before", self_scan_json(before, tris, separation,
                                           tolerance)},
                 {"after", self_scan_json(current, tris, separation,
                                          tolerance)}};
    return ok(data, converged ? "self-collision resolved"
                              : "self-collision reduced but not "
                                "converged within iterations; "
                                "remaining penetration reported");
}

}  // namespace kiln
