#include "meshdomain.hpp"

#include "scene.hpp"

#include <algorithm>
#include <array>
#include <functional>
#include <cmath>
#include <map>
#include <set>
#include <utility>

namespace kiln {
namespace {

using nlohmann::json;

MeshDomainResult fail(const std::string& m) {
    MeshDomainResult r;
    r.ok = false;
    r.message = m;
    return r;
}
MeshDomainResult ok(json data, const std::string& m = "") {
    MeshDomainResult r;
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

// Resolve the mesh an op addresses: `target` (or `name`) names a
// node; absent, the first mesh node. Returns node index or -1
// with `err` named.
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
// Fan triangles of a face: (v0, vi, vi+1).
std::vector<std::array<uint32_t, 3>> face_tris(const Face& f) {
    std::vector<std::array<uint32_t, 3>> out;
    for (size_t i = 1; i + 1 < f.v.size(); ++i)
        out.push_back({f.v[0], f.v[i], f.v[i + 1]});
    return out;
}
size_t corner_count(const Mesh& m) {
    size_t n = 0;
    for (const auto& f : m.faces)
        if (f.v.size() >= 3) n += (f.v.size() - 2) * 3;
    return n;
}
size_t domain_size(const Mesh& m, const std::string& domain) {
    if (domain == "vertex") return m.positions.size();
    if (domain == "face") return m.faces.size();
    if (domain == "corner") return corner_count(m);
    return 0;
}
D3 face_normal_raw(const Mesh& m, const Face& f) {
    // Newell normal (area-weighted, winding-signed).
    D3 n;
    for (size_t i = 0; i < f.v.size(); ++i) {
        D3 a(m.positions[f.v[i]]);
        D3 b(m.positions[f.v[(i + 1) % f.v.size()]]);
        n.x += (a.y - b.y) * (a.z + b.z);
        n.y += (a.z - b.z) * (a.x + b.x);
        n.z += (a.x - b.x) * (a.y + b.y);
    }
    return n * 0.5;
}
double face_area(const Mesh& m, const Face& f) {
    return len(face_normal_raw(m, f));
}
D3 face_centroid(const Mesh& m, const Face& f) {
    D3 c;
    for (uint32_t v : f.v) c = c + D3(m.positions[v]);
    return f.v.empty() ? c : c * (1.0 / static_cast<double>(f.v.size()));
}

struct EdgeInfo {
    std::vector<int> faces;      // incident face indices
    int directed = 0;            // +1/-1 sum of traversal direction
};
std::map<std::pair<uint32_t, uint32_t>, EdgeInfo> edge_map(const Mesh& m) {
    std::map<std::pair<uint32_t, uint32_t>, EdgeInfo> out;
    for (size_t fi = 0; fi < m.faces.size(); ++fi) {
        const Face& f = m.faces[fi];
        if (!valid_face(m, f)) continue;
        for (size_t i = 0; i < f.v.size(); ++i) {
            uint32_t a = f.v[i], b = f.v[(i + 1) % f.v.size()];
            if (a == b) continue;
            auto key = std::minmax(a, b);
            EdgeInfo& e = out[key];
            e.faces.push_back(static_cast<int>(fi));
            e.directed += (a == key.first) ? 1 : -1;
        }
    }
    return out;
}

struct Stats {
    size_t n = 0;
    double min = 0, max = 0, mean = 0, stddev = 0;
};
Stats stats_of(const std::vector<double>& v) {
    Stats s;
    s.n = v.size();
    if (v.empty()) return s;
    s.min = s.max = v[0];
    double sum = 0;
    for (double x : v) {
        s.min = std::min(s.min, x);
        s.max = std::max(s.max, x);
        sum += x;
    }
    s.mean = sum / static_cast<double>(v.size());
    double var = 0;
    for (double x : v) var += (x - s.mean) * (x - s.mean);
    s.stddev = std::sqrt(var / static_cast<double>(v.size()));
    return s;
}
json stats_json(const Stats& s) {
    return {{"count", s.n}, {"min", s.min}, {"max", s.max},
            {"mean", s.mean}, {"stddev", s.stddev}};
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
json attr_summary(const Mesh& m, const MeshAttribute& a) {
    size_t want = domain_size(m, a.domain) *
                  static_cast<size_t>(std::max(0, a.components));
    size_t nonfinite = 0;
    for (double v : a.values)
        if (!std::isfinite(v)) ++nonfinite;
    return {{"name", a.name},
            {"domain", a.domain},
            {"components", a.components},
            {"source", a.source},
            {"rows", a.components > 0
                         ? a.values.size() / static_cast<size_t>(a.components)
                         : 0},
            {"expected_rows", domain_size(m, a.domain)},
            {"stale", a.values.size() != want},
            {"nonfinite", nonfinite}};
}

// Connected components over faces sharing a vertex; isolated
// vertices are their own component. Returns per-vertex label.
std::vector<int> vertex_components(const Mesh& m, int& count) {
    std::vector<int> parent(m.positions.size());
    for (size_t i = 0; i < parent.size(); ++i) parent[i] = static_cast<int>(i);
    std::function<int(int)> find = [&](int x) {
        return parent[x] == x ? x : parent[x] = find(parent[x]);
    };
    for (const auto& f : m.faces) {
        if (!valid_face(m, f)) continue;
        for (size_t i = 1; i < f.v.size(); ++i) {
            int ra = find(static_cast<int>(f.v[0]));
            int rb = find(static_cast<int>(f.v[i]));
            if (ra != rb) parent[ra] = rb;
        }
    }
    std::map<int, int> remap;
    std::vector<int> label(m.positions.size());
    count = 0;
    for (size_t i = 0; i < parent.size(); ++i) {
        int r = find(static_cast<int>(i));
        auto it = remap.find(r);
        if (it == remap.end()) it = remap.emplace(r, count++).first;
        label[i] = it->second;
    }
    return label;
}

}  // namespace

// ---- read-only instruments -------------------------------------------

MeshDomainResult mesh_attribute_list_op(const Scene& s, const json& op) {
    std::string err;
    int node = resolve_mesh(s, op, err);
    if (node < 0) return fail(err);
    const Mesh& m = mesh_of(s, node);
    json layers = json::array();
    for (const auto& a : m.attributes) layers.push_back(attr_summary(m, a));
    json builtin = json::array();
    builtin.push_back({{"name", "corner_normal"}, {"domain", "corner"},
                       {"components", 3},
                       {"rows", m.corner_attr.size()},
                       {"expected_rows", corner_count(m)},
                       {"present", !m.corner_attr.empty()}});
    builtin.push_back({{"name", "corner_uv"}, {"domain", "corner"},
                       {"components", 2},
                       {"rows", m.corner_attr.size()},
                       {"expected_rows", corner_count(m)},
                       {"present", m.has_uv}});
    builtin.push_back({{"name", "skin_weight"}, {"domain", "vertex"},
                       {"components", 4},
                       {"rows", m.skin.size()},
                       {"expected_rows", m.positions.size()},
                       {"present", !m.skin.empty()}});
    json shapes = json::array();
    for (const auto& sh : m.shapes)
        shapes.push_back({{"name", sh.name}, {"rows", sh.delta.size()},
                          {"expected_rows", m.positions.size()},
                          {"stale", sh.delta.size() != m.positions.size()}});
    return ok({{"target", s.nodes[node].name},
               {"vertices", m.positions.size()},
               {"faces", m.faces.size()},
               {"corners", corner_count(m)},
               {"attributes", layers},
               {"builtin", builtin},
               {"shape_keys", shapes},
               {"model", "named measured layers plus built-in corner/skin/shape data; stale means row count no longer matches the domain size"}});
}

MeshDomainResult mesh_attribute_report_op(const Scene& s, const json& op) {
    std::string err;
    int node = resolve_mesh(s, op, err);
    if (node < 0) return fail(err);
    const Mesh& m = mesh_of(s, node);
    std::string name = str(op, "attribute");
    if (name.empty()) return fail("mesh_attribute_report needs 'attribute'");
    const MeshAttribute* a = find_attr(m, name);
    if (!a) return fail("mesh '" + s.nodes[node].name +
                        "' has no attribute '" + name + "'");
    json d = attr_summary(m, *a);
    d["target"] = s.nodes[node].name;
    std::vector<double> finite;
    for (double v : a->values)
        if (std::isfinite(v)) finite.push_back(v);
    d["values"] = stats_json(stats_of(finite));
    d["constant"] = !finite.empty() &&
                    stats_of(finite).max - stats_of(finite).min <= 1e-12;
    // Per-component stats so a vector layer is not judged as scalars.
    json comps = json::array();
    for (int c = 0; c < a->components; ++c) {
        std::vector<double> col;
        for (size_t i = static_cast<size_t>(c); i < a->values.size();
             i += static_cast<size_t>(a->components))
            if (std::isfinite(a->values[i])) col.push_back(a->values[i]);
        comps.push_back(stats_json(stats_of(col)));
    }
    d["per_component"] = comps;
    d["healthy"] = !d["stale"].get<bool>() &&
                   d["nonfinite"].get<size_t>() == 0;
    return ok(d);
}

MeshDomainResult mesh_topology_census_op(const Scene& s, const json& op) {
    std::string err;
    int node = resolve_mesh(s, op, err);
    if (node < 0) return fail(err);
    const Mesh& m = mesh_of(s, node);
    auto edges = edge_map(m);
    size_t boundary = 0, nonmanifold = 0, inconsistent = 0;
    for (const auto& [key, e] : edges) {
        (void)key;
        if (e.faces.size() == 1) ++boundary;
        if (e.faces.size() > 2) ++nonmanifold;
        if (e.faces.size() == 2 && e.directed != 0) ++inconsistent;
    }
    int comp_count = 0;
    std::vector<int> label = vertex_components(m, comp_count);
    std::vector<char> used(m.positions.size(), 0);
    size_t invalid_faces = 0, degenerate = 0;
    std::map<int, int> tri, quad, ngon;
    for (const auto& f : m.faces) {
        if (!valid_face(m, f)) { ++invalid_faces; continue; }
        for (uint32_t v : f.v) used[v] = 1;
        if (face_area(m, f) < 1e-12) ++degenerate;
        if (f.v.size() == 3) tri[1]++;
        else if (f.v.size() == 4) quad[1]++;
        else ngon[1]++;
    }
    size_t isolated = 0;
    for (char u : used) if (!u) ++isolated;
    long long V = static_cast<long long>(m.positions.size());
    long long E = static_cast<long long>(edges.size());
    long long F = static_cast<long long>(m.faces.size() - invalid_faces);
    long long chi = V - E + F;
    bool closed = boundary == 0 && nonmanifold == 0 && F > 0;
    bool orientable = inconsistent == 0;
    json d = {{"target", s.nodes[node].name},
              {"vertices", V}, {"edges", E}, {"faces", F},
              {"triangles", tri[1]}, {"quads", quad[1]}, {"ngons", ngon[1]},
              {"euler_characteristic", chi},
              {"components", comp_count},
              {"boundary_edges", boundary},
              {"nonmanifold_edges", nonmanifold},
              {"inconsistent_winding_edges", inconsistent},
              {"degenerate_faces", degenerate},
              {"invalid_faces", invalid_faces},
              {"isolated_vertices", isolated},
              {"closed", closed},
              {"orientable", orientable}};
    if (closed && orientable && comp_count == 1 && isolated == 0 &&
        (2 - chi) % 2 == 0 && chi <= 2) {
        d["genus"] = (2 - chi) / 2;
        d["genus_basis"] = "closed orientable manifold, (2-chi)/2";
    } else {
        d["genus"] = nullptr;
        d["genus_basis"] =
            "not computed: genus needs one closed orientable manifold "
            "component with no isolated vertices";
    }
    d["model"] = "measured from positions+faces; edges are undirected face-edge incidences";
    return ok(d);
}

MeshDomainResult mesh_valence_report_op(const Scene& s, const json& op) {
    std::string err;
    int node = resolve_mesh(s, op, err);
    if (node < 0) return fail(err);
    const Mesh& m = mesh_of(s, node);
    auto edges = edge_map(m);
    std::vector<int> valence(m.positions.size(), 0);
    for (const auto& [key, e] : edges) {
        (void)e;
        valence[key.first]++;
        valence[key.second]++;
    }
    std::map<int, int> hist;
    std::vector<double> vals;
    int extraordinary_quad = 0, extraordinary_tri = 0;
    json worst = json::array();
    for (size_t i = 0; i < valence.size(); ++i) {
        hist[valence[i]]++;
        vals.push_back(valence[i]);
        if (valence[i] != 4 && valence[i] > 0) ++extraordinary_quad;
        if (valence[i] != 6 && valence[i] > 0) ++extraordinary_tri;
    }
    std::vector<size_t> order(valence.size());
    for (size_t i = 0; i < order.size(); ++i) order[i] = i;
    std::sort(order.begin(), order.end(), [&](size_t a, size_t b) {
        return std::abs(valence[a] - 4) > std::abs(valence[b] - 4);
    });
    for (size_t i = 0; i < std::min<size_t>(order.size(), 10); ++i)
        worst.push_back({{"vertex", order[i]},
                         {"valence", valence[order[i]]},
                         {"position", j3(D3(m.positions[order[i]]))}});
    json hist_j = json::object();
    for (const auto& [k, v] : hist) hist_j[std::to_string(k)] = v;
    return ok({{"target", s.nodes[node].name},
               {"valence", stats_json(stats_of(vals))},
               {"histogram", hist_j},
               {"extraordinary_vs_quad_ideal", extraordinary_quad},
               {"extraordinary_vs_tri_ideal", extraordinary_tri},
               {"most_extraordinary", worst},
               {"model", "valence = incident undirected edges; quad ideal 4 and tri ideal 6 are stated reference ideals, not judgements"}});
}

MeshDomainResult mesh_face_quality_report_op(const Scene& s, const json& op) {
    std::string err;
    int node = resolve_mesh(s, op, err);
    if (node < 0) return fail(err);
    const Mesh& m = mesh_of(s, node);
    std::vector<double> areas, aspects, min_angles, planarity;
    size_t degenerate = 0;
    double worst_aspect = 0;
    int worst_face = -1;
    const double rad2deg = 180.0 / 3.141592653589793;
    for (size_t fi = 0; fi < m.faces.size(); ++fi) {
        const Face& f = m.faces[fi];
        if (!valid_face(m, f)) continue;
        double area = face_area(m, f);
        areas.push_back(area);
        if (area < 1e-12) ++degenerate;
        double longest = 0, shortest = 1e300;
        double min_angle = 180;
        for (size_t i = 0; i < f.v.size(); ++i) {
            D3 p(m.positions[f.v[i]]);
            D3 prev(m.positions[f.v[(i + f.v.size() - 1) % f.v.size()]]);
            D3 next(m.positions[f.v[(i + 1) % f.v.size()]]);
            double e = len(next - p);
            longest = std::max(longest, e);
            if (e > 0) shortest = std::min(shortest, e);
            D3 u = unit(prev - p), w = unit(next - p);
            if (len(u) > 0 && len(w) > 0) {
                double c = std::max(-1.0, std::min(1.0, dot(u, w)));
                min_angle = std::min(min_angle, std::acos(c) * rad2deg);
            }
        }
        double aspect = shortest < 1e299 && shortest > 0
                            ? longest / shortest : 0;
        aspects.push_back(aspect);
        if (aspect > worst_aspect) {
            worst_aspect = aspect;
            worst_face = static_cast<int>(fi);
        }
        min_angles.push_back(min_angle);
        if (f.v.size() > 3) {
            D3 n = unit(face_normal_raw(m, f));
            D3 c = face_centroid(m, f);
            double dev = 0;
            for (uint32_t v : f.v)
                dev = std::max(dev, std::abs(dot(D3(m.positions[v]) - c, n)));
            planarity.push_back(dev);
        }
    }
    return ok({{"target", s.nodes[node].name},
               {"faces", areas.size()},
               {"degenerate_faces", degenerate},
               {"area", stats_json(stats_of(areas))},
               {"edge_aspect_ratio", stats_json(stats_of(aspects))},
               {"min_corner_angle_deg", stats_json(stats_of(min_angles))},
               {"non_tri_planarity_deviation", stats_json(stats_of(planarity))},
               {"worst_aspect_face", worst_face},
               {"model", "aspect = longest/shortest edge of the face; planarity = max vertex distance from the Newell plane (quads/ngons only)"}});
}

MeshDomainResult mesh_edge_length_report_op(const Scene& s, const json& op) {
    std::string err;
    int node = resolve_mesh(s, op, err);
    if (node < 0) return fail(err);
    const Mesh& m = mesh_of(s, node);
    auto edges = edge_map(m);
    std::vector<double> lengths;
    double shortest = 1e300, longest = 0;
    json shortest_e, longest_e;
    size_t zero = 0;
    for (const auto& [key, e] : edges) {
        (void)e;
        double l = len(D3(m.positions[key.second]) -
                       D3(m.positions[key.first]));
        lengths.push_back(l);
        if (l < 1e-12) ++zero;
        if (l < shortest) {
            shortest = l;
            shortest_e = json::array({key.first, key.second});
        }
        if (l > longest) {
            longest = l;
            longest_e = json::array({key.first, key.second});
        }
    }
    Stats st = stats_of(lengths);
    return ok({{"target", s.nodes[node].name},
               {"edges", lengths.size()},
               {"length", stats_json(st)},
               {"zero_length_edges", zero},
               {"shortest_edge", shortest_e},
               {"longest_edge", longest_e},
               {"longest_over_shortest",
                shortest > 0 && shortest < 1e299 ? longest / shortest : 0},
               {"model", "undirected face edges, Euclidean length in mesh-local units"}});
}

MeshDomainResult mesh_island_report_op(const Scene& s, const json& op) {
    std::string err;
    int node = resolve_mesh(s, op, err);
    if (node < 0) return fail(err);
    const Mesh& m = mesh_of(s, node);
    int comp_count = 0;
    std::vector<int> label = vertex_components(m, comp_count);
    struct Island {
        int verts = 0, faces = 0;
        double area = 0, volume = 0;
        D3 lo{1e300, 1e300, 1e300}, hi{-1e300, -1e300, -1e300};
    };
    std::vector<Island> islands(static_cast<size_t>(std::max(0, comp_count)));
    for (size_t i = 0; i < m.positions.size(); ++i) {
        Island& is = islands[static_cast<size_t>(label[i])];
        is.verts++;
        D3 p(m.positions[i]);
        is.lo = {std::min(is.lo.x, p.x), std::min(is.lo.y, p.y),
                 std::min(is.lo.z, p.z)};
        is.hi = {std::max(is.hi.x, p.x), std::max(is.hi.y, p.y),
                 std::max(is.hi.z, p.z)};
    }
    for (const auto& f : m.faces) {
        if (!valid_face(m, f)) continue;
        Island& is = islands[static_cast<size_t>(label[f.v[0]])];
        is.faces++;
        is.area += face_area(m, f);
        for (auto t : face_tris(f)) {
            D3 a(m.positions[t[0]]), b(m.positions[t[1]]),
                c(m.positions[t[2]]);
            is.volume += dot(a, cross(b, c)) / 6.0;
        }
    }
    json list = json::array();
    int largest = -1;
    for (size_t i = 0; i < islands.size(); ++i) {
        const Island& is = islands[i];
        if (largest < 0 || is.faces > islands[static_cast<size_t>(largest)].faces)
            largest = static_cast<int>(i);
        list.push_back({{"island", i}, {"vertices", is.verts},
                        {"faces", is.faces}, {"surface_area", is.area},
                        {"signed_volume", is.volume},
                        {"bounds_min", j3(is.lo)}, {"bounds_max", j3(is.hi)}});
    }
    return ok({{"target", s.nodes[node].name},
               {"islands", comp_count},
               {"largest_island", largest},
               {"detail", list},
               {"model", "components share vertices (not just touching positions); signed volume is winding-signed and only a volume when the island is closed"}});
}

MeshDomainResult mesh_symmetry_report_op(const Scene& s, const json& op) {
    std::string err;
    int node = resolve_mesh(s, op, err);
    if (node < 0) return fail(err);
    const Mesh& m = mesh_of(s, node);
    std::string axis = str(op, "axis", "x");
    if (axis != "x" && axis != "y" && axis != "z")
        return fail("mesh_symmetry_report axis must be x, y or z");
    double tol = num(op, "tolerance", 1e-4);
    if (!(tol > 0) || tol > 1.0)
        return fail("mesh_symmetry_report tolerance must be in (0, 1]");
    // Mirror plane through the bounds centre on the declared axis,
    // unless the caller declares the plane offset.
    D3 lo{1e300, 1e300, 1e300}, hi{-1e300, -1e300, -1e300};
    for (Vec3 p : m.positions) {
        lo = {std::min(lo.x, double(p.x)), std::min(lo.y, double(p.y)),
              std::min(lo.z, double(p.z))};
        hi = {std::max(hi.x, double(p.x)), std::max(hi.y, double(p.y)),
              std::max(hi.z, double(p.z))};
    }
    double centre = axis == "x" ? (lo.x + hi.x) / 2
                    : axis == "y" ? (lo.y + hi.y) / 2 : (lo.z + hi.z) / 2;
    double plane = num(op, "plane", centre);
    auto mirror = [&](Vec3 p) {
        D3 q(p);
        if (axis == "x") q.x = 2 * plane - q.x;
        else if (axis == "y") q.y = 2 * plane - q.y;
        else q.z = 2 * plane - q.z;
        return q;
    };
    // Spatial hash at tolerance resolution; search 27 cells.
    double cell = tol;
    std::map<std::array<long long, 3>, std::vector<size_t>> grid;
    auto key_of = [&](D3 p) {
        return std::array<long long, 3>{
            static_cast<long long>(std::floor(p.x / cell)),
            static_cast<long long>(std::floor(p.y / cell)),
            static_cast<long long>(std::floor(p.z / cell))};
    };
    for (size_t i = 0; i < m.positions.size(); ++i)
        grid[key_of(D3(m.positions[i]))].push_back(i);
    size_t matched = 0;
    double max_dev = 0, sum_dev = 0;
    int worst = -1;
    for (size_t i = 0; i < m.positions.size(); ++i) {
        D3 q = mirror(m.positions[i]);
        auto k = key_of(q);
        double best = 1e300;
        for (long long dx = -1; dx <= 1; ++dx)
            for (long long dy = -1; dy <= 1; ++dy)
                for (long long dz = -1; dz <= 1; ++dz) {
                    auto it = grid.find({k[0] + dx, k[1] + dy, k[2] + dz});
                    if (it == grid.end()) continue;
                    for (size_t j : it->second)
                        best = std::min(best, len(D3(m.positions[j]) - q));
                }
        double dev = best < 1e299 ? best : tol * 10;
        if (best <= tol) ++matched;
        sum_dev += std::min(dev, tol * 10);
        if (dev > max_dev) {
            max_dev = dev;
            worst = static_cast<int>(i);
        }
    }
    size_t n = m.positions.size();
    return ok({{"target", s.nodes[node].name},
               {"axis", axis}, {"plane", plane}, {"tolerance", tol},
               {"vertices", n}, {"matched", matched},
               {"matched_fraction", n ? double(matched) / double(n) : 0},
               {"mean_deviation_capped", n ? sum_dev / double(n) : 0},
               {"max_deviation_capped", max_dev},
               {"worst_vertex", worst},
               {"model", "nearest mirror partner within tolerance (spatial hash); deviations capped at 10x tolerance for unmatched vertices; position symmetry only, not topology"}});
}

MeshDomainResult mesh_dihedral_report_op(const Scene& s, const json& op) {
    std::string err;
    int node = resolve_mesh(s, op, err);
    if (node < 0) return fail(err);
    const Mesh& m = mesh_of(s, node);
    auto edges = edge_map(m);
    const double rad2deg = 180.0 / 3.141592653589793;
    std::vector<double> angles;
    size_t convex = 0, concave = 0, flat = 0, boundary = 0, nonmanifold = 0;
    double sharpest = 0;
    json sharpest_e;
    for (const auto& [key, e] : edges) {
        if (e.faces.size() == 1) { ++boundary; continue; }
        if (e.faces.size() > 2) { ++nonmanifold; continue; }
        const Face& f1 = m.faces[static_cast<size_t>(e.faces[0])];
        const Face& f2 = m.faces[static_cast<size_t>(e.faces[1])];
        D3 n1 = unit(face_normal_raw(m, f1));
        D3 n2 = unit(face_normal_raw(m, f2));
        if (len(n1) == 0 || len(n2) == 0) continue;
        double c = std::max(-1.0, std::min(1.0, dot(n1, n2)));
        double angle = std::acos(c) * rad2deg;  // 0 flat, 90 cube edge
        angles.push_back(angle);
        // Sign: does f2's centroid sit outside f1's plane?
        double side = dot(face_centroid(m, f2) - face_centroid(m, f1), n1);
        if (angle < 1.0) ++flat;
        else if (side < 0) ++convex;
        else ++concave;
        if (angle > sharpest) {
            sharpest = angle;
            sharpest_e = json::array({key.first, key.second});
        }
    }
    return ok({{"target", s.nodes[node].name},
               {"manifold_edges_measured", angles.size()},
               {"boundary_edges", boundary},
               {"nonmanifold_edges", nonmanifold},
               {"angle_deg", stats_json(stats_of(angles))},
               {"convex_edges", convex}, {"concave_edges", concave},
               {"flat_edges_under_1deg", flat},
               {"sharpest_edge", sharpest_e},
               {"sharpest_angle_deg", sharpest},
               {"model", "angle between incident face normals (0 = coplanar, 90 = cube edge); convex/concave signed by the neighbour centroid against the face plane, assuming consistent winding"}});
}

MeshDomainResult mesh_normal_deviation_report_op(const Scene& s,
                                                 const json& op) {
    std::string err;
    int node = resolve_mesh(s, op, err);
    if (node < 0) return fail(err);
    const Mesh& m = mesh_of(s, node);
    const double rad2deg = 180.0 / 3.141592653589793;
    size_t want = corner_count(m);
    json d = {{"target", s.nodes[node].name},
              {"corner_rows", m.corner_attr.size()},
              {"expected_corner_rows", want},
              {"has_authored_normals", false}};
    if (m.corner_attr.empty()) {
        d["model"] = "no authored corner normals; normals are computed from shading mode";
        d["max_deviation_deg"] = nullptr;
        return ok(d);
    }
    if (m.corner_attr.size() != want) {
        d["stale"] = true;
        d["model"] = "corner layer size does not match fan-triangulated corner count; deviation not measured on a stale layer";
        d["max_deviation_deg"] = nullptr;
        return ok(d);
    }
    d["stale"] = false;
    // Vertex normals (area-weighted) as the smooth reference.
    std::vector<D3> vnorm(m.positions.size());
    for (const auto& f : m.faces) {
        if (!valid_face(m, f)) continue;
        D3 n = face_normal_raw(m, f);
        for (uint32_t v : f.v) vnorm[v] = vnorm[v] + n;
    }
    for (auto& n : vnorm) n = unit(n);
    std::vector<double> dev_face, dev_vertex;
    size_t split_corners = 0, authored = 0;
    size_t ci = 0;
    std::map<uint32_t, std::vector<D3>> by_vertex;
    for (const auto& f : m.faces) {
        if (!valid_face(m, f)) continue;
        D3 fn = unit(face_normal_raw(m, f));
        for (auto t : face_tris(f)) {
            for (uint32_t v : t) {
                const CornerAttr& ca = m.corner_attr[ci++];
                if (!ca.has_normal) continue;
                ++authored;
                D3 cn = unit(D3(ca.n));
                if (len(cn) == 0) continue;
                auto angle = [&](D3 ref) {
                    double c = std::max(-1.0, std::min(1.0, dot(cn, ref)));
                    return std::acos(c) * rad2deg;
                };
                if (len(fn) > 0) dev_face.push_back(angle(fn));
                if (len(vnorm[v]) > 0) dev_vertex.push_back(angle(vnorm[v]));
                by_vertex[v].push_back(cn);
            }
        }
    }
    for (const auto& [v, ns] : by_vertex) {
        (void)v;
        bool split = false;
        for (size_t i = 1; i < ns.size(); ++i) {
            double c = std::max(-1.0, std::min(1.0, dot(ns[0], ns[i])));
            if (std::acos(c) * rad2deg > 1.0) split = true;
        }
        if (split) ++split_corners;
    }
    d["has_authored_normals"] = authored > 0;
    d["authored_corners"] = authored;
    d["deviation_from_face_normal_deg"] = stats_json(stats_of(dev_face));
    d["deviation_from_vertex_normal_deg"] = stats_json(stats_of(dev_vertex));
    d["max_deviation_deg"] =
        dev_vertex.empty() ? 0 : stats_of(dev_vertex).max;
    d["vertices_with_split_normals"] = split_corners;
    d["model"] = "authored corner normals vs area-weighted vertex normals and face normals; split = one vertex carrying corner normals >1deg apart";
    return ok(d);
}

// Candidate quad pairings shared by report + reconstruct.
struct QuadPair {
    int f1, f2;
    uint32_t a, b;        // shared edge
    double quality;       // 0..1, stated formula in the report model
    double coplanar_deg;
    std::vector<uint32_t> quad;  // boundary loop order
};
std::vector<QuadPair> quad_pairs(const Mesh& m) {
    auto edges = edge_map(m);
    const double rad2deg = 180.0 / 3.141592653589793;
    std::vector<QuadPair> out;
    for (const auto& [key, e] : edges) {
        if (e.faces.size() != 2) continue;
        const Face& f1 = m.faces[static_cast<size_t>(e.faces[0])];
        const Face& f2 = m.faces[static_cast<size_t>(e.faces[1])];
        if (f1.v.size() != 3 || f2.v.size() != 3) continue;
        uint32_t apex1 = 0, apex2 = 0;
        for (uint32_t v : f1.v)
            if (v != key.first && v != key.second) apex1 = v;
        for (uint32_t v : f2.v)
            if (v != key.first && v != key.second) apex2 = v;
        if (apex1 == apex2) continue;
        // Boundary loop: shared edge endpoints are the diagonal,
        // apexes the other corners: key.first -> apex1 ->
        // key.second -> apex2. Winding is fixed by checking the
        // loop normal against f1's normal.
        std::vector<uint32_t> loop = {key.first, apex1, key.second, apex2};
        Face q;
        q.v = loop;
        D3 qn = face_normal_raw(m, q);
        D3 n1 = face_normal_raw(m, f1);
        if (dot(qn, n1) < 0) {
            std::reverse(loop.begin(), loop.end());
            q.v = loop;
            qn = face_normal_raw(m, q);
        }
        // Convexity: every loop corner turns the same way vs qn.
        bool convex = true;
        double min_angle = 180;
        for (size_t i = 0; i < 4; ++i) {
            D3 p(m.positions[loop[i]]);
            D3 prev(m.positions[loop[(i + 3) % 4]]);
            D3 next(m.positions[loop[(i + 1) % 4]]);
            D3 cr = cross(p - prev, next - p);
            if (dot(cr, unit(qn)) <= 0) convex = false;
            D3 u = unit(prev - p), w = unit(next - p);
            double c = std::max(-1.0, std::min(1.0, dot(u, w)));
            min_angle = std::min(min_angle, std::acos(c) * rad2deg);
        }
        if (!convex) continue;
        D3 fn1 = unit(n1), fn2 = unit(face_normal_raw(m, f2));
        if (len(fn1) == 0 || len(fn2) == 0) continue;
        double c = std::max(-1.0, std::min(1.0, dot(fn1, fn2)));
        double coplanar = std::acos(c) * rad2deg;
        // Stated quality: coplanarity and corner regularity.
        double quality = std::max(0.0, 1.0 - coplanar / 90.0) * 0.6 +
                         std::min(1.0, min_angle / 90.0) * 0.4;
        out.push_back({e.faces[0], e.faces[1], key.first, key.second,
                       quality, coplanar, loop});
    }
    std::sort(out.begin(), out.end(),
              [](const QuadPair& x, const QuadPair& y) {
                  return x.quality > y.quality;
              });
    return out;
}

MeshDomainResult mesh_quad_pairing_report_op(const Scene& s, const json& op) {
    std::string err;
    int node = resolve_mesh(s, op, err);
    if (node < 0) return fail(err);
    const Mesh& m = mesh_of(s, node);
    size_t tris = 0, quads = 0;
    for (const auto& f : m.faces) {
        if (f.v.size() == 3) ++tris;
        else if (f.v.size() == 4) ++quads;
    }
    auto pairs = quad_pairs(m);
    // Greedy disjoint count: how many pairs could actually merge.
    std::set<int> used;
    size_t disjoint = 0;
    double quality_sum = 0;
    for (const auto& p : pairs) {
        if (used.count(p.f1) || used.count(p.f2)) continue;
        used.insert(p.f1);
        used.insert(p.f2);
        ++disjoint;
        quality_sum += p.quality;
    }
    json best = json::array();
    for (size_t i = 0; i < std::min<size_t>(pairs.size(), 10); ++i)
        best.push_back({{"faces", json::array({pairs[i].f1, pairs[i].f2})},
                        {"quality", pairs[i].quality},
                        {"coplanar_deg", pairs[i].coplanar_deg}});
    return ok({{"target", s.nodes[node].name},
               {"triangles", tris}, {"quads", quads},
               {"candidate_pairs", pairs.size()},
               {"disjoint_pairs", disjoint},
               {"mean_disjoint_quality",
                disjoint ? quality_sum / double(disjoint) : 0},
               {"best", best},
               {"model", "candidate = two triangles sharing a manifold edge whose boundary loop is convex; quality = 0.6*(1-coplanar_deg/90) + 0.4*min(1, min_corner_deg/90), stated weights"}});
}

// ---- mutating instruments ---------------------------------------------

MeshDomainResult mesh_attribute_declare_op(Scene& s, const json& op) {
    std::string err;
    int node = resolve_mesh(s, op, err);
    if (node < 0) return fail(err);
    Mesh& m = mesh_of(s, node);
    std::string name = str(op, "attribute");
    if (name.empty()) name = str(op, "layer");
    if (name.empty())
        return fail("mesh_attribute_declare needs 'attribute' (layer name)");
    std::string source = str(op, "source", "height");
    bool replace = op.contains("replace") && op["replace"].is_boolean() &&
                   op["replace"].get<bool>();
    if (find_attr(m, name) && !replace)
        return fail("attribute '" + name +
                    "' already exists (pass replace:true to overwrite)");
    MeshAttribute a;
    a.name = name;
    a.source = source;
    a.components = 1;
    if (source == "height" || source == "radius" || source == "valence" ||
        source == "curvature" || source == "constant") {
        a.domain = "vertex";
        if (source == "constant") {
            double v = num(op, "value", 0);
            a.values.assign(m.positions.size(), v);
        } else if (source == "height") {
            for (Vec3 p : m.positions) a.values.push_back(p.y);
        } else if (source == "radius") {
            D3 c;
            for (Vec3 p : m.positions) c = c + D3(p);
            if (!m.positions.empty())
                c = c * (1.0 / double(m.positions.size()));
            for (Vec3 p : m.positions) a.values.push_back(len(D3(p) - c));
        } else if (source == "valence") {
            std::vector<int> valence(m.positions.size(), 0);
            for (const auto& [key, e] : edge_map(m)) {
                (void)e;
                valence[key.first]++;
                valence[key.second]++;
            }
            for (int v : valence) a.values.push_back(v);
        } else {  // curvature: angle defect 2pi - sum of corner angles
            const double pi = 3.141592653589793;
            std::vector<double> defect(m.positions.size(), 2 * pi);
            std::vector<char> boundary(m.positions.size(), 0);
            for (const auto& [key, e] : edge_map(m))
                if (e.faces.size() == 1) {
                    boundary[key.first] = 1;
                    boundary[key.second] = 1;
                }
            for (const auto& f : m.faces) {
                if (!valid_face(m, f)) continue;
                for (auto t : face_tris(f))
                    for (int i = 0; i < 3; ++i) {
                        D3 p(m.positions[t[i]]);
                        D3 u = unit(D3(m.positions[t[(i + 1) % 3]]) - p);
                        D3 w = unit(D3(m.positions[t[(i + 2) % 3]]) - p);
                        if (len(u) == 0 || len(w) == 0) continue;
                        double c = std::max(-1.0, std::min(1.0, dot(u, w)));
                        defect[t[i]] -= std::acos(c);
                    }
            }
            // Boundary vertices use pi (half-disc) as the flat
            // reference — stated, standard for open surfaces.
            for (size_t i = 0; i < defect.size(); ++i) {
                if (boundary[i]) defect[i] -= pi;
                a.values.push_back(defect[i]);
            }
        }
    } else if (source == "face_area" || source == "face_aspect") {
        a.domain = "face";
        for (const auto& f : m.faces) {
            if (!valid_face(m, f)) {
                a.values.push_back(0);
                continue;
            }
            if (source == "face_area") {
                a.values.push_back(face_area(m, f));
            } else {
                double longest = 0, shortest = 1e300;
                for (size_t i = 0; i < f.v.size(); ++i) {
                    double e = len(D3(m.positions[f.v[(i + 1) % f.v.size()]]) -
                                   D3(m.positions[f.v[i]]));
                    longest = std::max(longest, e);
                    if (e > 0) shortest = std::min(shortest, e);
                }
                a.values.push_back(shortest < 1e299 && shortest > 0
                                       ? longest / shortest : 0);
            }
        }
    } else if (source == "position") {
        a.domain = "vertex";
        a.components = 3;
        for (Vec3 p : m.positions) {
            a.values.push_back(p.x);
            a.values.push_back(p.y);
            a.values.push_back(p.z);
        }
    } else if (source == "values") {
        a.domain = str(op, "domain", "vertex");
        if (a.domain != "vertex" && a.domain != "face" &&
            a.domain != "corner")
            return fail("mesh_attribute_declare domain must be vertex, face or corner");
        a.components = static_cast<int>(num(op, "components", 1));
        if (a.components != 1 && a.components != 3)
            return fail("mesh_attribute_declare components must be 1 or 3");
        if (!op.contains("values") || !op["values"].is_array())
            return fail("mesh_attribute_declare source 'values' needs a values array");
        for (const auto& v : op["values"]) {
            if (!v.is_number())
                return fail("mesh_attribute_declare values must be numbers");
            a.values.push_back(v.get<double>());
        }
        size_t want = domain_size(m, a.domain) *
                      static_cast<size_t>(a.components);
        if (a.values.size() != want)
            return fail("mesh_attribute_declare values has " +
                        std::to_string(a.values.size()) + " entries, domain '" +
                        a.domain + "' needs " + std::to_string(want));
    } else {
        return fail("mesh_attribute_declare unknown source '" + source +
                    "' (height|radius|valence|curvature|constant|position|"
                    "face_area|face_aspect|values)");
    }
    std::vector<double> finite;
    for (double v : a.values)
        if (std::isfinite(v)) finite.push_back(v);
    json summary = attr_summary(m, a);
    summary["values"] = stats_json(stats_of(finite));
    if (MeshAttribute* have = find_attr(m, name)) *have = a;
    else m.attributes.push_back(a);
    summary["target"] = s.nodes[node].name;
    summary["model"] =
        "declared from a measured source; curvature = angle defect "
        "(2pi interior, pi boundary reference, stated)";
    return ok(summary, "attribute '" + name + "' declared on " +
                           s.nodes[node].name);
}

MeshDomainResult mesh_attribute_convert_domain_op(Scene& s, const json& op) {
    std::string err;
    int node = resolve_mesh(s, op, err);
    if (node < 0) return fail(err);
    Mesh& m = mesh_of(s, node);
    std::string name = str(op, "attribute");
    std::string to = str(op, "to");
    if (name.empty()) return fail("mesh_attribute_convert_domain needs 'attribute'");
    if (to != "vertex" && to != "face" && to != "corner")
        return fail("mesh_attribute_convert_domain 'to' must be vertex, face or corner");
    MeshAttribute* a = find_attr(m, name);
    if (!a) return fail("mesh '" + s.nodes[node].name +
                        "' has no attribute '" + name + "'");
    if (a->domain == to)
        return fail("attribute '" + name + "' is already on domain '" + to + "'");
    size_t want = domain_size(m, a->domain) *
                  static_cast<size_t>(a->components);
    if (a->values.size() != want)
        return fail("attribute '" + name +
                    "' is stale (row count mismatch); repair it before converting");
    const int comp = a->components;
    std::vector<double> src = a->values;
    std::string from = a->domain;
    // Expand everything to corner rows first, then reduce.
    // Corner order is fan order, matching corner_attr.
    std::vector<double> corner;
    std::vector<uint32_t> corner_vertex;
    std::vector<int> corner_face;
    for (size_t fi = 0; fi < m.faces.size(); ++fi) {
        const Face& f = m.faces[fi];
        if (!valid_face(m, f)) continue;
        for (auto t : face_tris(f))
            for (uint32_t v : t) {
                corner_vertex.push_back(v);
                corner_face.push_back(static_cast<int>(fi));
                for (int c = 0; c < comp; ++c) {
                    double val = 0;
                    if (from == "vertex")
                        val = src[v * static_cast<size_t>(comp) + c];
                    else if (from == "face")
                        val = src[fi * static_cast<size_t>(comp) + c];
                    else
                        val = src[(corner_vertex.size() - 1) *
                                      static_cast<size_t>(comp) + c];
                    corner.push_back(val);
                }
            }
    }
    std::vector<double> out;
    if (to == "corner") {
        out = corner;
    } else {
        size_t rows = domain_size(m, to);
        out.assign(rows * static_cast<size_t>(comp), 0);
        std::vector<int> hits(rows, 0);
        for (size_t i = 0; i < corner_vertex.size(); ++i) {
            size_t row = to == "vertex"
                             ? corner_vertex[i]
                             : static_cast<size_t>(corner_face[i]);
            hits[row]++;
            for (int c = 0; c < comp; ++c)
                out[row * static_cast<size_t>(comp) + c] +=
                    corner[i * static_cast<size_t>(comp) + c];
        }
        for (size_t r = 0; r < rows; ++r)
            if (hits[r] > 0)
                for (int c = 0; c < comp; ++c)
                    out[r * static_cast<size_t>(comp) + c] /= hits[r];
    }
    // Measured loss: values the converted layer implies back on
    // the source domain vs the originals (max abs deviation).
    double max_loss = 0;
    {
        std::vector<double> implied(want, 0);
        std::vector<int> hits(domain_size(m, from), 0);
        for (size_t i = 0; i < corner_vertex.size(); ++i) {
            size_t src_row = from == "vertex"
                                 ? corner_vertex[i]
                                 : from == "face"
                                       ? static_cast<size_t>(corner_face[i])
                                       : i;
            size_t dst_row = to == "vertex"
                                 ? corner_vertex[i]
                                 : to == "face"
                                       ? static_cast<size_t>(corner_face[i])
                                       : i;
            hits[src_row]++;
            for (int c = 0; c < comp; ++c)
                implied[src_row * static_cast<size_t>(comp) + c] +=
                    out[dst_row * static_cast<size_t>(comp) + c];
        }
        for (size_t r = 0; r < hits.size(); ++r)
            if (hits[r] > 0)
                for (int c = 0; c < comp; ++c) {
                    double v = implied[r * static_cast<size_t>(comp) + c] /
                               hits[r];
                    max_loss = std::max(
                        max_loss,
                        std::abs(v - src[r * static_cast<size_t>(comp) + c]));
                }
    }
    a->domain = to;
    a->values = out;
    a->source = "converted_from:" + from;
    json d = attr_summary(m, *a);
    d["target"] = s.nodes[node].name;
    d["from"] = from;
    d["max_roundtrip_loss"] = max_loss;
    d["model"] =
        "expansion to corners is exact; reduction averages incident "
        "corners; loss = max deviation the converted layer implies "
        "back on the source domain";
    return ok(d, "attribute '" + name + "' converted " + from + " -> " + to);
}

MeshDomainResult mesh_attribute_repair_op(Scene& s, const json& op) {
    std::string err;
    int node = resolve_mesh(s, op, err);
    if (node < 0) return fail(err);
    Mesh& m = mesh_of(s, node);
    std::string only = str(op, "attribute");
    bool normalize = op.contains("normalize") && op["normalize"].is_boolean() &&
                     op["normalize"].get<bool>();
    json repaired = json::array();
    size_t total_fixed = 0;
    for (auto& a : m.attributes) {
        if (!only.empty() && a.name != only) continue;
        json before = attr_summary(m, a);
        size_t want_rows = domain_size(m, a.domain);
        size_t want = want_rows * static_cast<size_t>(a.components);
        size_t nonfinite_fixed = 0;
        bool resized = false;
        if (a.values.size() != want) {
            // Resize with the finite mean of what exists (named,
            // measured) rather than zeros pretending to be data.
            std::vector<double> finite;
            for (double v : a.values)
                if (std::isfinite(v)) finite.push_back(v);
            double fill = finite.empty() ? 0 : stats_of(finite).mean;
            a.values.resize(want, fill);
            resized = true;
        }
        std::vector<double> finite;
        for (double v : a.values)
            if (std::isfinite(v)) finite.push_back(v);
        double mean = finite.empty() ? 0 : stats_of(finite).mean;
        for (double& v : a.values)
            if (!std::isfinite(v)) {
                v = mean;
                ++nonfinite_fixed;
            }
        bool normalized = false;
        if (normalize && a.components == 3) {
            for (size_t i = 0; i + 2 < a.values.size(); i += 3) {
                double l = std::sqrt(a.values[i] * a.values[i] +
                                     a.values[i + 1] * a.values[i + 1] +
                                     a.values[i + 2] * a.values[i + 2]);
                if (l > 0) {
                    a.values[i] /= l;
                    a.values[i + 1] /= l;
                    a.values[i + 2] /= l;
                    normalized = true;
                }
            }
        }
        if (resized || nonfinite_fixed > 0 || normalized) {
            total_fixed += nonfinite_fixed + (resized ? 1 : 0);
            repaired.push_back({{"attribute", a.name},
                                {"before", before},
                                {"after", attr_summary(m, a)},
                                {"resized", resized},
                                {"nonfinite_fixed", nonfinite_fixed},
                                {"normalized", normalized}});
        }
    }
    if (!only.empty() && !find_attr(m, only))
        return fail("mesh '" + s.nodes[node].name +
                    "' has no attribute '" + only + "'");
    return ok({{"target", s.nodes[node].name},
               {"repaired", repaired},
               {"layers_repaired", repaired.size()},
               {"model", "stale layers resize with their finite mean (named in before/after), non-finite values become the layer mean; nothing is invented silently"}},
              "attribute repair on " + s.nodes[node].name);
}

MeshDomainResult mesh_quad_reconstruct_op(Scene& s, const json& op) {
    std::string err;
    int node = resolve_mesh(s, op, err);
    if (node < 0) return fail(err);
    Mesh& m = mesh_of(s, node);
    double min_quality = num(op, "min_quality", 0.7);
    if (min_quality < 0 || min_quality > 1)
        return fail("mesh_quad_reconstruct min_quality must be in [0, 1]");
    auto pairs = quad_pairs(m);
    std::set<int> used;
    std::map<int, std::vector<uint32_t>> merged;  // f1 -> quad loop
    std::set<int> dropped;
    size_t accepted = 0;
    double quality_sum = 0;
    for (const auto& p : pairs) {
        if (p.quality < min_quality) continue;
        if (used.count(p.f1) || used.count(p.f2)) continue;
        used.insert(p.f1);
        used.insert(p.f2);
        merged[p.f1] = p.quad;
        dropped.insert(p.f2);
        ++accepted;
        quality_sum += p.quality;
    }
    size_t tris_before = 0, quads_before = 0;
    for (const auto& f : m.faces) {
        if (f.v.size() == 3) ++tris_before;
        else if (f.v.size() == 4) ++quads_before;
    }
    if (accepted == 0) {
        return ok({{"target", s.nodes[node].name},
                   {"merged_pairs", 0},
                   {"min_quality", min_quality},
                   {"triangles_before", tris_before},
                   {"quads_before", quads_before},
                   {"model", "no convex pair met the quality gate; mesh unchanged rather than forced"}},
                  "mesh_quad_reconstruct: nothing met the gate");
    }
    std::vector<Face> faces;
    for (size_t fi = 0; fi < m.faces.size(); ++fi) {
        if (dropped.count(static_cast<int>(fi))) continue;
        auto it = merged.find(static_cast<int>(fi));
        if (it != merged.end()) {
            Face q;
            q.v = it->second;
            faces.push_back(q);
        } else {
            faces.push_back(m.faces[fi]);
        }
    }
    size_t faces_before = m.faces.size();
    m.faces = faces;
    bool dropped_corner = !m.corner_attr.empty();
    m.corner_attr.clear();
    m.has_uv = false;
    mesh_sync_render(m);
    size_t tris_after = 0, quads_after = 0;
    for (const auto& f : m.faces) {
        if (f.v.size() == 3) ++tris_after;
        else if (f.v.size() == 4) ++quads_after;
    }
    return ok({{"target", s.nodes[node].name},
               {"merged_pairs", accepted},
               {"mean_quality", quality_sum / double(accepted)},
               {"min_quality", min_quality},
               {"faces_before", faces_before},
               {"faces_after", m.faces.size()},
               {"triangles_before", tris_before},
               {"triangles_after", tris_after},
               {"quads_before", quads_before},
               {"quads_after", quads_after},
               {"corner_attributes_dropped", dropped_corner},
               {"model", "greedy best-quality disjoint convex pairs above the gate; corner attributes dropped and named because fan order changes; face-domain attribute layers go stale and are measured by mesh_attribute_report"}},
              "mesh_quad_reconstruct merged " +
                  std::to_string(accepted) + " pairs");
}

MeshDomainResult mesh_sharp_edge_split_op(Scene& s, const json& op) {
    std::string err;
    int node = resolve_mesh(s, op, err);
    if (node < 0) return fail(err);
    Mesh& m = mesh_of(s, node);
    double angle_deg = num(op, "angle_deg", 30);
    if (!(angle_deg > 0) || angle_deg >= 180)
        return fail("mesh_sharp_edge_split angle_deg must be in (0, 180)");
    auto edges = edge_map(m);
    const double rad2deg = 180.0 / 3.141592653589793;
    // Union faces across non-sharp manifold edges; each resulting
    // face-group gets its own copy of shared vertices. Vertices
    // only duplicate where a sharp edge (or boundary/nonmanifold
    // edge) separates groups.
    std::vector<int> parent(m.faces.size());
    for (size_t i = 0; i < parent.size(); ++i) parent[i] = static_cast<int>(i);
    std::function<int(int)> find = [&](int x) {
        return parent[x] == x ? x : parent[x] = find(parent[x]);
    };
    size_t sharp = 0;
    for (const auto& [key, e] : edges) {
        (void)key;
        if (e.faces.size() != 2) continue;
        D3 n1 = unit(face_normal_raw(
            m, m.faces[static_cast<size_t>(e.faces[0])]));
        D3 n2 = unit(face_normal_raw(
            m, m.faces[static_cast<size_t>(e.faces[1])]));
        if (len(n1) == 0 || len(n2) == 0) continue;
        double c = std::max(-1.0, std::min(1.0, dot(n1, n2)));
        double angle = std::acos(c) * rad2deg;
        if (angle >= angle_deg) {
            ++sharp;
        } else {
            int ra = find(e.faces[0]), rb = find(e.faces[1]);
            if (ra != rb) parent[ra] = rb;
        }
    }
    size_t verts_before = m.positions.size();
    if (sharp == 0) {
        return ok({{"target", s.nodes[node].name},
                   {"sharp_edges", 0},
                   {"angle_deg", angle_deg},
                   {"vertices_before", verts_before},
                   {"vertices_after", verts_before},
                   {"model", "no manifold edge met the sharp angle; mesh unchanged"}},
                  "mesh_sharp_edge_split: no sharp edges");
    }
    std::map<std::pair<int, uint32_t>, uint32_t> remap;
    std::vector<Vec3> positions;
    std::vector<SkinVert> skin;
    std::vector<std::vector<Vec3>> shape_deltas(m.shapes.size());
    std::vector<std::vector<double>> attr_values(m.attributes.size());
    auto vertex_for = [&](int group, uint32_t v) -> uint32_t {
        auto key = std::make_pair(group, v);
        auto it = remap.find(key);
        if (it != remap.end()) return it->second;
        uint32_t idx = static_cast<uint32_t>(positions.size());
        remap[key] = idx;
        positions.push_back(m.positions[v]);
        if (!m.skin.empty() && v < m.skin.size()) skin.push_back(m.skin[v]);
        for (size_t si = 0; si < m.shapes.size(); ++si)
            if (v < m.shapes[si].delta.size())
                shape_deltas[si].push_back(m.shapes[si].delta[v]);
        for (size_t ai = 0; ai < m.attributes.size(); ++ai) {
            const MeshAttribute& a = m.attributes[ai];
            if (a.domain != "vertex") continue;
            size_t base = static_cast<size_t>(v) *
                          static_cast<size_t>(a.components);
            for (int c = 0; c < a.components; ++c)
                attr_values[ai].push_back(
                    base + c < a.values.size() ? a.values[base + c] : 0);
        }
        return idx;
    };
    std::vector<Face> faces;
    for (size_t fi = 0; fi < m.faces.size(); ++fi) {
        const Face& f = m.faces[fi];
        if (!valid_face(m, f)) {
            faces.push_back(f);
            continue;
        }
        Face nf;
        int group = find(static_cast<int>(fi));
        for (uint32_t v : f.v) nf.v.push_back(vertex_for(group, v));
        faces.push_back(nf);
    }
    // Isolated vertices keep one copy each.
    std::vector<char> used(m.positions.size(), 0);
    for (const auto& f : m.faces)
        if (valid_face(m, f))
            for (uint32_t v : f.v) used[v] = 1;
    for (size_t i = 0; i < used.size(); ++i)
        if (!used[i]) vertex_for(-1 - static_cast<int>(i),
                                  static_cast<uint32_t>(i));
    m.positions = positions;
    m.faces = faces;
    if (!m.skin.empty()) m.skin = skin;
    for (size_t si = 0; si < m.shapes.size(); ++si)
        if (!shape_deltas[si].empty()) m.shapes[si].delta = shape_deltas[si];
    for (size_t ai = 0; ai < m.attributes.size(); ++ai)
        if (m.attributes[ai].domain == "vertex" &&
            !attr_values[ai].empty())
            m.attributes[ai].values = attr_values[ai];
    bool dropped_corner = !m.corner_attr.empty();
    m.corner_attr.clear();
    m.has_uv = false;
    m.uv_seams.clear();
    mesh_sync_render(m);
    return ok({{"target", s.nodes[node].name},
               {"sharp_edges", sharp},
               {"angle_deg", angle_deg},
               {"vertices_before", verts_before},
               {"vertices_after", m.positions.size()},
               {"vertices_duplicated", m.positions.size() - verts_before},
               {"corner_attributes_dropped", dropped_corner},
               {"model", "faces union across edges under the sharp angle; vertices duplicate only across sharp/boundary separations; skin, shape deltas and vertex attribute rows copy with their vertex; corner attributes and UV seams dropped and named"}},
              "mesh_sharp_edge_split duplicated " +
                  std::to_string(m.positions.size() - verts_before) +
                  " vertices");
}

MeshDomainResult mesh_domain_audit_op(const Scene& s, const json& op) {
    std::string err;
    int node = resolve_mesh(s, op, err);
    if (node < 0) return fail(err);
    const Mesh& m = mesh_of(s, node);
    json census = mesh_topology_census_op(s, op).data;
    json faceq = mesh_face_quality_report_op(s, op).data;
    json dihedral = mesh_dihedral_report_op(s, op).data;
    json normal = mesh_normal_deviation_report_op(s, op).data;
    json quad = mesh_quad_pairing_report_op(s, op).data;
    json issues = json::array();
    auto issue = [&](const std::string& code, const std::string& detail) {
        issues.push_back({{"issue", code}, {"detail", detail}});
    };
    if (census["nonmanifold_edges"].get<size_t>() > 0)
        issue("nonmanifold_edges",
              std::to_string(census["nonmanifold_edges"].get<size_t>()) +
                  " edges shared by >2 faces");
    if (census["inconsistent_winding_edges"].get<size_t>() > 0)
        issue("inconsistent_winding",
              std::to_string(
                  census["inconsistent_winding_edges"].get<size_t>()) +
                  " edges traversed the same way by both faces");
    if (census["degenerate_faces"].get<size_t>() > 0)
        issue("degenerate_faces",
              std::to_string(census["degenerate_faces"].get<size_t>()) +
                  " zero-area faces");
    if (census["isolated_vertices"].get<size_t>() > 0)
        issue("isolated_vertices",
              std::to_string(census["isolated_vertices"].get<size_t>()) +
                  " vertices in no face");
    if (census["invalid_faces"].get<size_t>() > 0)
        issue("invalid_faces",
              std::to_string(census["invalid_faces"].get<size_t>()) +
                  " faces naming missing vertices");
    for (const auto& a : m.attributes) {
        json sum = attr_summary(m, a);
        if (sum["stale"].get<bool>())
            issue("attribute_stale",
                  "'" + a.name + "' rows " +
                      std::to_string(sum["rows"].get<size_t>()) +
                      " != domain size " +
                      std::to_string(sum["expected_rows"].get<size_t>()));
        if (sum["nonfinite"].get<size_t>() > 0)
            issue("attribute_nonfinite",
                  "'" + a.name + "' has " +
                      std::to_string(sum["nonfinite"].get<size_t>()) +
                      " non-finite values");
    }
    if (normal.contains("stale") && normal["stale"].is_boolean() &&
        normal["stale"].get<bool>())
        issue("corner_layer_stale",
              "corner_attr size does not match fan corner count");
    return ok({{"target", s.nodes[node].name},
               {"issues", issues},
               {"issue_count", issues.size()},
               {"healthy", issues.empty()},
               {"census", census},
               {"face_quality", faceq},
               {"dihedral", dihedral},
               {"normal_deviation", normal},
               {"quad_pairing", quad},
               {"model", "composed judgement over census, face quality, dihedral, normal deviation, quad pairing and attribute health; boundary edges are reported in the census, not judged (open surfaces are legitimate)"}});
}

MeshDomainResult mesh_domain_repair_pass_op(Scene& s, const json& op) {
    std::string err;
    int node = resolve_mesh(s, op, err);
    if (node < 0) return fail(err);
    json before = mesh_domain_audit_op(s, op).data;
    json actions = json::array();
    // 1. Attribute layers: resize stale, fix non-finite.
    json attr_fix = mesh_attribute_repair_op(s, op).data;
    if (attr_fix["layers_repaired"].get<size_t>() > 0)
        actions.push_back({{"action", "attribute_repair"},
                           {"detail", attr_fix}});
    Mesh& m = mesh_of(s, node);
    // 2. Isolated vertices: remove, remapping faces, skin, shapes,
    //    vertex attributes and UV seams.
    std::vector<char> used(m.positions.size(), 0);
    for (const auto& f : m.faces)
        if (valid_face(m, f))
            for (uint32_t v : f.v) used[v] = 1;
    size_t isolated = 0;
    for (char u : used) if (!u) ++isolated;
    if (isolated > 0) {
        std::vector<int> remap(m.positions.size(), -1);
        std::vector<Vec3> positions;
        std::vector<SkinVert> skin;
        std::vector<std::vector<Vec3>> shape_deltas(m.shapes.size());
        std::vector<std::vector<double>> attr_values(m.attributes.size());
        for (size_t i = 0; i < m.positions.size(); ++i) {
            if (!used[i]) continue;
            remap[i] = static_cast<int>(positions.size());
            positions.push_back(m.positions[i]);
            if (!m.skin.empty() && i < m.skin.size())
                skin.push_back(m.skin[i]);
            for (size_t si = 0; si < m.shapes.size(); ++si)
                if (i < m.shapes[si].delta.size())
                    shape_deltas[si].push_back(m.shapes[si].delta[i]);
            for (size_t ai = 0; ai < m.attributes.size(); ++ai) {
                const MeshAttribute& a = m.attributes[ai];
                if (a.domain != "vertex") continue;
                size_t base = i * static_cast<size_t>(a.components);
                for (int c = 0; c < a.components; ++c)
                    attr_values[ai].push_back(
                        base + c < a.values.size() ? a.values[base + c] : 0);
            }
        }
        for (auto& f : m.faces)
            for (uint32_t& v : f.v)
                if (v < remap.size() && remap[v] >= 0)
                    v = static_cast<uint32_t>(remap[v]);
        std::vector<Edge> seams;
        for (const Edge& e : m.uv_seams)
            if (e.a < remap.size() && e.b < remap.size() &&
                remap[e.a] >= 0 && remap[e.b] >= 0)
                seams.push_back(make_edge(
                    static_cast<uint32_t>(remap[e.a]),
                    static_cast<uint32_t>(remap[e.b])));
        m.positions = positions;
        if (!m.skin.empty()) m.skin = skin;
        for (size_t si = 0; si < m.shapes.size(); ++si)
            if (!shape_deltas[si].empty())
                m.shapes[si].delta = shape_deltas[si];
        for (size_t ai = 0; ai < m.attributes.size(); ++ai)
            if (m.attributes[ai].domain == "vertex" &&
                !attr_values[ai].empty())
                m.attributes[ai].values = attr_values[ai];
        m.uv_seams = seams;
        actions.push_back({{"action", "remove_isolated_vertices"},
                           {"removed", isolated}});
    }
    // 3. Degenerate faces: drop zero-area faces (named count).
    size_t degenerate = 0;
    {
        std::vector<Face> faces;
        for (const auto& f : m.faces) {
            if (valid_face(m, f) && face_area(m, f) < 1e-12) {
                ++degenerate;
                continue;
            }
            faces.push_back(f);
        }
        if (degenerate > 0) {
            m.faces = faces;
            m.corner_attr.clear();
            m.has_uv = false;
            actions.push_back({{"action", "drop_degenerate_faces"},
                               {"dropped", degenerate},
                               {"corner_attributes_dropped", true}});
        }
    }
    if (!actions.empty()) mesh_sync_render(m);
    json after = mesh_domain_audit_op(s, op).data;
    return ok({{"target", s.nodes[node].name},
               {"actions", actions},
               {"issues_before", before["issue_count"]},
               {"issues_after", after["issue_count"]},
               {"healthy_after", after["healthy"]},
               {"remaining_issues", after["issues"]},
               {"model", "repairs only what is safely mechanical (attribute staleness/non-finite, isolated vertices, degenerate faces); nonmanifold/winding issues are named, not guessed at"}},
              "mesh_domain_repair_pass on " + s.nodes[node].name);
}


// ---- v8 slice 9: mesh round 2 ----------------------------------------
// Deepens v7 slice 7. Primitives/triangulate/remove-doubles verbs
// stay struck (create/triangulate/weld exist); the territory
// measured here is corner-colour reversal, split-normal health and
// repair, knife-projection crossings, rip/seam state, duplicate
// vertices judged before welding, circularize deviation, and a
// composed round-2 audit.

namespace {

struct SplitNormalStats {
    size_t expected_rows = 0;
    size_t rows = 0;
    bool stale = false;
    size_t authored = 0, unauthored = 0;
    size_t zero = 0, nonfinite = 0, nonunit = 0;
    double max_unit_deviation = 0;
    size_t split_vertices = 0;
    std::array<size_t, 5> angle_buckets = {0, 0, 0, 0, 0};
};

SplitNormalStats split_normal_stats(const Mesh& m) {
    SplitNormalStats st;
    st.expected_rows = corner_count(m);
    st.rows = m.corner_attr.size();
    st.stale = st.rows != 0 && st.rows != st.expected_rows;
    if (st.rows == 0 || st.stale) return st;
    const double rad2deg = 180.0 / 3.141592653589793;
    std::map<uint32_t, D3> first_normal;
    std::set<uint32_t> split;
    size_t ci = 0;
    for (const auto& f : m.faces) {
        if (!valid_face(m, f)) continue;
        D3 fn = unit(face_normal_raw(m, f));
        for (const auto& tri : face_tris(f)) {
            for (int e = 0; e < 3; ++e, ++ci) {
                const CornerAttr& ca = m.corner_attr[ci];
                if (!ca.has_normal) { ++st.unauthored; continue; }
                ++st.authored;
                D3 n(ca.n);
                double l = len(n);
                if (!std::isfinite(n.x) || !std::isfinite(n.y) ||
                    !std::isfinite(n.z)) {
                    ++st.nonfinite;
                    continue;
                }
                if (l < 1e-12) { ++st.zero; continue; }
                double dev = std::fabs(l - 1.0);
                st.max_unit_deviation =
                    std::max(st.max_unit_deviation, dev);
                if (dev > 1e-3) ++st.nonunit;
                D3 u = n * (1.0 / l);
                if (len(fn) > 0) {
                    double c = std::max(-1.0, std::min(1.0, dot(u, fn)));
                    double ang = std::acos(c) * rad2deg;
                    size_t bucket = ang <= 1 ? 0 : ang <= 10 ? 1
                                    : ang <= 45 ? 2 : ang <= 90 ? 3 : 4;
                    st.angle_buckets[bucket]++;
                }
                uint32_t v = tri[static_cast<size_t>(e)];
                auto it = first_normal.find(v);
                if (it == first_normal.end())
                    first_normal[v] = u;
                else {
                    double c = std::max(
                        -1.0, std::min(1.0, dot(u, it->second)));
                    if (std::acos(c) * rad2deg > 1.0) split.insert(v);
                }
            }
        }
    }
    st.split_vertices = split.size();
    return st;
}

json split_normal_json(const SplitNormalStats& st) {
    return {{"corner_rows", static_cast<int64_t>(st.rows)},
            {"expected_corner_rows",
             static_cast<int64_t>(st.expected_rows)},
            {"stale", st.stale},
            {"authored_corners", static_cast<int64_t>(st.authored)},
            {"unauthored_corners", static_cast<int64_t>(st.unauthored)},
            {"zero_normals", static_cast<int64_t>(st.zero)},
            {"nonfinite_normals", static_cast<int64_t>(st.nonfinite)},
            {"nonunit_normals", static_cast<int64_t>(st.nonunit)},
            {"max_unit_deviation", st.max_unit_deviation},
            {"split_vertices", static_cast<int64_t>(st.split_vertices)},
            {"angle_to_face_buckets_deg",
             {{"0_1", static_cast<int64_t>(st.angle_buckets[0])},
              {"1_10", static_cast<int64_t>(st.angle_buckets[1])},
              {"10_45", static_cast<int64_t>(st.angle_buckets[2])},
              {"45_90", static_cast<int64_t>(st.angle_buckets[3])},
              {"over_90", static_cast<int64_t>(st.angle_buckets[4])}}},
            {"repair_candidates",
             static_cast<int64_t>(st.zero + st.nonfinite + st.nonunit)}};
}

struct DupStats {
    size_t clusters = 0;
    size_t duplicate_vertices = 0;
    size_t largest_cluster = 0;
    double max_spread = 0;
    size_t faces_degenerate_if_welded = 0;
    double attribute_max_disagreement = 0;
    std::vector<int> cluster_of;
};

DupStats duplicate_stats(const Mesh& m, double tol) {
    DupStats d;
    size_t n = m.positions.size();
    std::vector<int> parent(n);
    for (size_t i = 0; i < n; ++i) parent[i] = static_cast<int>(i);
    std::function<int(int)> find = [&](int x) {
        return parent[static_cast<size_t>(x)] == x
                   ? x
                   : parent[static_cast<size_t>(x)] =
                         find(parent[static_cast<size_t>(x)]);
    };
    auto unite = [&](size_t a, size_t b) {
        int ra = find(static_cast<int>(a));
        int rb = find(static_cast<int>(b));
        if (ra != rb) parent[static_cast<size_t>(ra)] = rb;
    };
    if (tol <= 0) {
        std::map<std::array<int64_t, 3>, size_t> first_at;
        for (size_t i = 0; i < n; ++i) {
            Vec3 p = m.positions[i];
            std::array<int64_t, 3> key = {
                static_cast<int64_t>(std::llround(p.x * 1e6)),
                static_cast<int64_t>(std::llround(p.y * 1e6)),
                static_cast<int64_t>(std::llround(p.z * 1e6))};
            auto it = first_at.find(key);
            if (it == first_at.end()) first_at[key] = i;
            else unite(it->second, i);
        }
    } else {
        // Spatial hash, cell = tolerance; 27 neighbour cells.
        std::map<std::array<int64_t, 3>, std::vector<size_t>> cells;
        auto cell_of = [&](Vec3 p) {
            return std::array<int64_t, 3>{
                static_cast<int64_t>(std::floor(p.x / tol)),
                static_cast<int64_t>(std::floor(p.y / tol)),
                static_cast<int64_t>(std::floor(p.z / tol))};
        };
        for (size_t i = 0; i < n; ++i) {
            auto c = cell_of(m.positions[i]);
            for (int dx = -1; dx <= 1; ++dx)
                for (int dy = -1; dy <= 1; ++dy)
                    for (int dz = -1; dz <= 1; ++dz) {
                        auto it = cells.find({c[0] + dx, c[1] + dy,
                                              c[2] + dz});
                        if (it == cells.end()) continue;
                        for (size_t j : it->second)
                            if (len(D3(m.positions[i]) -
                                    D3(m.positions[j])) <= tol)
                                unite(i, j);
                    }
            cells[c].push_back(i);
        }
    }
    std::map<int, std::vector<size_t>> groups;
    d.cluster_of.assign(n, -1);
    for (size_t i = 0; i < n; ++i)
        groups[find(static_cast<int>(i))].push_back(i);
    int cid = 0;
    for (const auto& kv : groups) {
        for (size_t i : kv.second) d.cluster_of[i] = cid;
        ++cid;
        if (kv.second.size() < 2) continue;
        ++d.clusters;
        d.duplicate_vertices += kv.second.size() - 1;
        d.largest_cluster =
            std::max(d.largest_cluster, kv.second.size());
        for (size_t a : kv.second)
            for (size_t b : kv.second)
                d.max_spread = std::max(
                    d.max_spread,
                    len(D3(m.positions[a]) - D3(m.positions[b])));
        for (const auto& at : m.attributes) {
            if (at.domain != "vertex" ||
                at.values.size() !=
                    n * static_cast<size_t>(std::max(0, at.components)))
                continue;
            for (int comp = 0; comp < at.components; ++comp) {
                double lo = 1e300, hi = -1e300;
                for (size_t i : kv.second) {
                    double v = at.values[i * static_cast<size_t>(at.components) +
                                         static_cast<size_t>(comp)];
                    lo = std::min(lo, v);
                    hi = std::max(hi, v);
                }
                d.attribute_max_disagreement =
                    std::max(d.attribute_max_disagreement, hi - lo);
            }
        }
    }
    for (const auto& f : m.faces) {
        if (!valid_face(m, f)) continue;
        std::set<int> seen;
        bool degenerate = false;
        for (uint32_t v : f.v)
            if (!seen.insert(d.cluster_of[v]).second)
                degenerate = true;
        if (degenerate) ++d.faces_degenerate_if_welded;
    }
    return d;
}

}  // namespace

MeshDomainResult mesh_corner_colour_audit_op(const Scene& s,
                                             const json& op) {
    std::string err;
    int node = resolve_mesh(s, op, err);
    if (node < 0) return fail(err);
    const Mesh& m = mesh_of(s, node);
    std::string name = str(op, "attribute");
    if (name.empty()) name = str(op, "layer");
    const MeshAttribute* a = nullptr;
    for (const auto& at : m.attributes) {
        if (at.domain != "corner" || at.components != 3) continue;
        if (!name.empty() && at.name != name) continue;
        a = &at;
        break;
    }
    if (!a) {
        if (!name.empty())
            return fail("mesh_corner_colour_audit: no corner "
                        "3-component layer '" + name + "' on '" +
                        s.nodes[node].name + "'");
        return ok({{"target", s.nodes[node].name},
                   {"present", false},
                   {"issues", json::array({{{"issue", "no_corner_colour_layer"}}})},
                   {"healthy", false},
                   {"model",
                    "no corner colour layer exists to audit; "
                    "absence is reported, not invented"}});
    }
    size_t expected = corner_count(m);
    size_t rows = a->values.size() / 3;
    bool stale = rows != expected;
    size_t out_of_gamut = 0, nonfinite = 0;
    double mean_rgb[3] = {0, 0, 0};
    size_t usable = std::min(rows, expected);
    for (size_t i = 0; i < usable; ++i)
        for (int k = 0; k < 3; ++k) {
            double v = a->values[i * 3 + static_cast<size_t>(k)];
            if (!std::isfinite(v)) ++nonfinite;
            else {
                if (v < 0 || v > 1) ++out_of_gamut;
                mean_rgb[k] += v;
            }
        }
    // Per-triangle variance + reversal deviation: reversing corner
    // order (c2,c1,c0) is what colors_reverse would do; measure how
    // much it would change, per triangle.
    double var_max = 0, var_sum = 0, rev_max = 0, rev_sum = 0;
    size_t tris = 0, constant_tris = 0;
    if (!stale) {
        for (size_t t = 0; t + 2 < rows; t += 3) {
            double tri_mean[3] = {0, 0, 0};
            for (int e = 0; e < 3; ++e)
                for (int k = 0; k < 3; ++k)
                    tri_mean[k] +=
                        a->values[(t + static_cast<size_t>(e)) * 3 +
                                  static_cast<size_t>(k)] / 3.0;
            double var = 0, rev = 0;
            for (int e = 0; e < 3; ++e) {
                double dv = 0, dr = 0;
                for (int k = 0; k < 3; ++k) {
                    double v = a->values[(t + static_cast<size_t>(e)) * 3 +
                                         static_cast<size_t>(k)];
                    double vr =
                        a->values[(t + static_cast<size_t>(2 - e)) * 3 +
                                  static_cast<size_t>(k)];
                    dv += (v - tri_mean[k]) * (v - tri_mean[k]);
                    dr += (v - vr) * (v - vr);
                }
                var = std::max(var, std::sqrt(dv));
                rev = std::max(rev, std::sqrt(dr));
            }
            var_max = std::max(var_max, var);
            var_sum += var;
            rev_max = std::max(rev_max, rev);
            rev_sum += rev;
            if (var <= 1e-12) ++constant_tris;
            ++tris;
        }
    }
    json issues = json::array();
    if (stale) issues.push_back({{"issue", "corner_colour_stale"}});
    if (out_of_gamut > 0)
        issues.push_back({{"issue", "corner_colour_out_of_gamut"},
                          {"count", static_cast<int64_t>(out_of_gamut)}});
    if (nonfinite > 0)
        issues.push_back({{"issue", "corner_colour_non_finite"},
                          {"count", static_cast<int64_t>(nonfinite)}});
    json mean = json::array();
    for (int k = 0; k < 3; ++k)
        mean.push_back(usable ? mean_rgb[k] / static_cast<double>(usable)
                              : 0.0);
    return ok({{"target", s.nodes[node].name},
               {"present", true},
               {"attribute", a->name},
               {"rows", static_cast<int64_t>(rows)},
               {"expected_rows", static_cast<int64_t>(expected)},
               {"stale", stale},
               {"out_of_gamut_values", static_cast<int64_t>(out_of_gamut)},
               {"nonfinite_values", static_cast<int64_t>(nonfinite)},
               {"mean_colour", mean},
               {"triangles", static_cast<int64_t>(tris)},
               {"constant_triangles", static_cast<int64_t>(constant_tris)},
               {"corner_variance_mean",
                tris ? var_sum / static_cast<double>(tris) : 0.0},
               {"corner_variance_max", var_max},
               {"reversal_deviation_mean",
                tris ? rev_sum / static_cast<double>(tris) : 0.0},
               {"reversal_deviation_max", rev_max},
               {"issues", issues},
               {"healthy", issues.empty()},
               {"model",
                "reversal deviation = max corner colour distance "
                "between stored order and reversed (c2,c1,c0) "
                "order; 0 means reversing would change nothing"}});
}

MeshDomainResult mesh_split_normal_audit_op(const Scene& s,
                                            const json& op) {
    std::string err;
    int node = resolve_mesh(s, op, err);
    if (node < 0) return fail(err);
    const Mesh& m = mesh_of(s, node);
    SplitNormalStats st = split_normal_stats(m);
    json d = split_normal_json(st);
    d["target"] = s.nodes[node].name;
    d["present"] = st.rows > 0;
    json issues = json::array();
    if (st.stale) issues.push_back({{"issue", "corner_layer_stale"}});
    if (st.zero > 0)
        issues.push_back({{"issue", "zero_corner_normals"},
                          {"count", static_cast<int64_t>(st.zero)}});
    if (st.nonfinite > 0)
        issues.push_back({{"issue", "nonfinite_corner_normals"},
                          {"count", static_cast<int64_t>(st.nonfinite)}});
    if (st.nonunit > 0)
        issues.push_back({{"issue", "nonunit_corner_normals"},
                          {"count", static_cast<int64_t>(st.nonunit)}});
    d["issues"] = issues;
    d["healthy"] = issues.empty();
    d["model"] =
        "authored corner normals judged on unit length, zero/"
        "non-finite, angle to face normal, split vertices (>1deg "
        "at one vertex); unauthored corners compute from shading";
    return ok(d);
}

MeshDomainResult mesh_split_normal_repair_solve_op(Scene& s,
                                                   const json& op) {
    std::string err;
    int node = resolve_mesh(s, op, err);
    if (node < 0) return fail(err);
    double threshold = num(op, "threshold_deg", 1.0);
    if (!(threshold >= 0) || threshold > 180)
        return fail("mesh_split_normal_repair_solve: threshold_deg "
                    "must be in [0, 180]");
    Mesh& m = mesh_of(s, node);
    SplitNormalStats before = split_normal_stats(m);
    if (before.stale)
        return fail("mesh_split_normal_repair_solve: corner layer "
                    "stale (" + std::to_string(before.rows) + " rows, " +
                    std::to_string(before.expected_rows) +
                    " expected); refusing to guess correspondence");
    // Area-weighted vertex (smooth) normals.
    std::vector<D3> vnormal(m.positions.size());
    for (const auto& f : m.faces) {
        if (!valid_face(m, f)) continue;
        D3 fn = face_normal_raw(m, f);
        for (uint32_t v : f.v) vnormal[v] = vnormal[v] + fn;
    }
    for (auto& n : vnormal) n = unit(n);
    if (m.corner_attr.empty())
        m.corner_attr.assign(before.expected_rows, CornerAttr{});
    size_t added = 0, renormalized = 0, replaced = 0, cleared = 0;
    const double rad2deg = 180.0 / 3.141592653589793;
    size_t ci = 0;
    for (const auto& f : m.faces) {
        if (!valid_face(m, f)) continue;
        D3 fn = unit(face_normal_raw(m, f));
        for (const auto& tri : face_tris(f)) {
            for (int e = 0; e < 3; ++e, ++ci) {
                CornerAttr& ca = m.corner_attr[ci];
                uint32_t v = tri[static_cast<size_t>(e)];
                if (!ca.has_normal) {
                    // Add territory: author the face normal.
                    ca.n = Vec3{static_cast<float>(fn.x),
                                static_cast<float>(fn.y),
                                static_cast<float>(fn.z)};
                    ca.has_normal = true;
                    ++added;
                    continue;
                }
                D3 n(ca.n);
                double l = len(n);
                if (!std::isfinite(n.x) || !std::isfinite(n.y) ||
                    !std::isfinite(n.z) || l < 1e-12) {
                    ca.n = Vec3{static_cast<float>(fn.x),
                                static_cast<float>(fn.y),
                                static_cast<float>(fn.z)};
                    ++replaced;
                    continue;
                }
                D3 u = n * (1.0 / l);
                // Clear territory: within threshold of the smooth
                // vertex normal, the split carries no information.
                if (len(vnormal[v]) > 0) {
                    double c = std::max(
                        -1.0, std::min(1.0, dot(u, vnormal[v])));
                    if (std::acos(c) * rad2deg <= threshold) {
                        ca.has_normal = false;
                        ++cleared;
                        continue;
                    }
                }
                if (std::fabs(l - 1.0) > 1e-12) {
                    ca.n = Vec3{static_cast<float>(u.x),
                                static_cast<float>(u.y),
                                static_cast<float>(u.z)};
                    ++renormalized;
                }
            }
        }
    }
    mesh_sync_render(m);
    SplitNormalStats after = split_normal_stats(m);
    return ok({{"target", s.nodes[node].name},
               {"threshold_deg", threshold},
               {"added", static_cast<int64_t>(added)},
               {"renormalized", static_cast<int64_t>(renormalized)},
               {"replaced_zero_or_nonfinite",
                static_cast<int64_t>(replaced)},
               {"cleared_to_smooth", static_cast<int64_t>(cleared)},
               {"before", split_normal_json(before)},
               {"after", split_normal_json(after)},
               {"model",
                "unauthored corners gain the face normal; zero/"
                "non-finite replaced by face normal; authored "
                "normals within threshold of the area-weighted "
                "vertex normal clear to computed smooth; the rest "
                "renormalize; stale layers refused"}},
              "mesh_split_normal_repair_solve repaired corner normals");
}

MeshDomainResult mesh_knife_projection_audit_op(const Scene& s,
                                                const json& op) {
    std::string err;
    int node = resolve_mesh(s, op, err);
    if (node < 0) return fail(err);
    std::string cutter_name = str(op, "cutter");
    if (cutter_name.empty())
        return fail("mesh_knife_projection_audit: cutter node required");
    int cnode = s.find_node(cutter_name);
    if (cnode < 0)
        return fail("mesh_knife_projection_audit: unknown cutter '" +
                    cutter_name + "'");
    if (s.nodes[cnode].mesh < 0 ||
        s.nodes[cnode].mesh >= static_cast<int>(s.meshes.size()))
        return fail("mesh_knife_projection_audit: cutter '" +
                    cutter_name + "' has no mesh");
    std::string axis = str(op, "axis", "z");
    int drop = axis == "x" ? 0 : axis == "y" ? 1 : axis == "z" ? 2 : -1;
    if (drop < 0)
        return fail("mesh_knife_projection_audit: axis must be x|y|z");
    const Mesh& m = mesh_of(s, node);
    const Mesh& cm = mesh_of(s, cnode);
    auto proj = [&](Vec3 p) {
        double c[3] = {p.x, p.y, p.z};
        int a = (drop + 1) % 3, b = (drop + 2) % 3;
        return std::array<double, 2>{c[a], c[b]};
    };
    // Cutter outline: boundary edges when they exist, else every
    // edge (closed cutter), named in the report.
    auto cedges = edge_map(cm);
    std::vector<std::pair<uint32_t, uint32_t>> outline;
    for (const auto& kv : cedges)
        if (kv.second.faces.size() == 1) outline.push_back(kv.first);
    std::string edge_source = "boundary";
    if (outline.empty()) {
        edge_source = "all_edges_closed_cutter";
        for (const auto& kv : cedges) outline.push_back(kv.first);
    }
    std::vector<std::array<std::array<double, 2>, 3>> tris;
    for (const auto& f : m.faces) {
        if (!valid_face(m, f)) continue;
        for (const auto& tri : face_tris(f))
            tris.push_back({proj(m.positions[tri[0]]),
                            proj(m.positions[tri[1]]),
                            proj(m.positions[tri[2]])});
    }
    if (outline.size() * tris.size() > 4000000)
        return fail("mesh_knife_projection_audit: outline x triangles "
                    "exceeds 4000000 pair cap");
    auto cross2 = [](std::array<double, 2> a, std::array<double, 2> b,
                     std::array<double, 2> c) {
        return (b[0] - a[0]) * (c[1] - a[1]) -
               (b[1] - a[1]) * (c[0] - a[0]);
    };
    auto seg_seg = [&](std::array<double, 2> p1, std::array<double, 2> p2,
                       std::array<double, 2> p3, std::array<double, 2> p4) {
        double d1 = cross2(p3, p4, p1), d2 = cross2(p3, p4, p2);
        double d3 = cross2(p1, p2, p3), d4 = cross2(p1, p2, p4);
        return ((d1 > 0) != (d2 > 0)) && ((d3 > 0) != (d4 > 0));
    };
    auto point_in_tri = [&](std::array<double, 2> p,
                            const std::array<std::array<double, 2>, 3>& t) {
        double d1 = cross2(t[0], t[1], p);
        double d2 = cross2(t[1], t[2], p);
        double d3 = cross2(t[2], t[0], p);
        bool neg = d1 < 0 || d2 < 0 || d3 < 0;
        bool pos = d1 > 0 || d2 > 0 || d3 > 0;
        return !(neg && pos);
    };
    size_t crossings = 0;
    std::set<size_t> faces_crossed;
    double cut_length = 0;
    for (const auto& e : outline) {
        auto p1 = proj(cm.positions[e.first]);
        auto p2 = proj(cm.positions[e.second]);
        cut_length += std::sqrt((p2[0] - p1[0]) * (p2[0] - p1[0]) +
                                (p2[1] - p1[1]) * (p2[1] - p1[1]));
        for (size_t ti = 0; ti < tris.size(); ++ti) {
            const auto& t = tris[ti];
            bool hit = point_in_tri(p1, t) || point_in_tri(p2, t) ||
                       seg_seg(p1, p2, t[0], t[1]) ||
                       seg_seg(p1, p2, t[1], t[2]) ||
                       seg_seg(p1, p2, t[2], t[0]);
            if (hit) {
                ++crossings;
                faces_crossed.insert(ti);
            }
        }
    }
    return ok({{"target", s.nodes[node].name},
               {"cutter", cutter_name},
               {"axis", axis},
               {"edge_source", edge_source},
               {"outline_edges", static_cast<int64_t>(outline.size())},
               {"projected_cut_length", cut_length},
               {"target_triangles", static_cast<int64_t>(tris.size())},
               {"segment_triangle_crossings",
                static_cast<int64_t>(crossings)},
               {"triangles_crossed",
                static_cast<int64_t>(faces_crossed.size())},
               {"crossed_fraction",
                tris.empty() ? 0.0
                             : static_cast<double>(faces_crossed.size()) /
                                   static_cast<double>(tris.size())},
               {"model",
                "cutter outline projected along the declared axis "
                "onto target fan triangles (mesh-local coords; "
                "node transforms not applied, stated); crossings "
                "count segment-triangle intersections, no cut is "
                "performed"}});
}

MeshDomainResult mesh_rip_seam_audit_op(const Scene& s,
                                        const json& op) {
    std::string err;
    int node = resolve_mesh(s, op, err);
    if (node < 0) return fail(err);
    const Mesh& m = mesh_of(s, node);
    auto edges = edge_map(m);
    size_t boundary = 0, nonmanifold = 0;
    double boundary_length = 0;
    for (const auto& kv : edges) {
        double l = len(D3(m.positions[kv.first.second]) -
                       D3(m.positions[kv.first.first]));
        if (kv.second.faces.size() == 1) {
            ++boundary;
            boundary_length += l;
        } else if (kv.second.faces.size() > 2) {
            ++nonmanifold;
        }
    }
    size_t seam_valid = 0, seam_invalid = 0;
    double seam_length = 0;
    std::set<uint32_t> seam_vertices;
    size_t seam_face_incidents = 0;
    for (const auto& e : m.uv_seams) {
        if (e.a >= m.positions.size() || e.b >= m.positions.size()) {
            ++seam_invalid;
            continue;
        }
        auto key = std::minmax(e.a, e.b);
        auto it = edges.find(key);
        if (it == edges.end()) {
            ++seam_invalid;
            continue;
        }
        ++seam_valid;
        seam_length += len(D3(m.positions[e.b]) - D3(m.positions[e.a]));
        seam_vertices.insert(e.a);
        seam_vertices.insert(e.b);
        seam_face_incidents += it->second.faces.size();
    }
    DupStats dup = duplicate_stats(m, 0);
    int components = 0;
    vertex_components(m, components);
    json issues = json::array();
    if (seam_invalid > 0)
        issues.push_back({{"issue", "invalid_uv_seam_edges"},
                          {"count", static_cast<int64_t>(seam_invalid)}});
    if (nonmanifold > 0)
        issues.push_back({{"issue", "nonmanifold_edges"},
                          {"count", static_cast<int64_t>(nonmanifold)}});
    return ok({{"target", s.nodes[node].name},
               {"uv_seam_edges", static_cast<int64_t>(m.uv_seams.size())},
               {"seam_edges_valid", static_cast<int64_t>(seam_valid)},
               {"seam_edges_invalid", static_cast<int64_t>(seam_invalid)},
               {"seam_length", seam_length},
               {"seam_vertices", static_cast<int64_t>(seam_vertices.size())},
               {"seam_face_incidents",
                static_cast<int64_t>(seam_face_incidents)},
               {"boundary_edges", static_cast<int64_t>(boundary)},
               {"boundary_length", boundary_length},
               {"nonmanifold_edges", static_cast<int64_t>(nonmanifold)},
               {"coincident_duplicate_vertices",
                static_cast<int64_t>(dup.duplicate_vertices)},
               {"components", components},
               {"rip_vertex_candidates",
                static_cast<int64_t>(seam_vertices.size())},
               {"issues", issues},
               {"healthy", issues.empty()},
               {"model",
                "stored UV seams judged against live edges; "
                "boundary/nonmanifold/coincident duplicates are "
                "the already-ripped state, measured; no rip is "
                "performed"}});
}

MeshDomainResult mesh_duplicate_vertex_audit_op(const Scene& s,
                                                const json& op) {
    std::string err;
    int node = resolve_mesh(s, op, err);
    if (node < 0) return fail(err);
    double tol = num(op, "tolerance", 0);
    if (!(tol >= 0) || tol > 10)
        return fail("mesh_duplicate_vertex_audit: tolerance must be "
                    "in [0, 10] (0 = coincident on 1e-6 grid)");
    const Mesh& m = mesh_of(s, node);
    DupStats d = duplicate_stats(m, tol);
    return ok({{"target", s.nodes[node].name},
               {"vertices", static_cast<int64_t>(m.positions.size())},
               {"tolerance", tol},
               {"clusters", static_cast<int64_t>(d.clusters)},
               {"duplicate_vertices",
                static_cast<int64_t>(d.duplicate_vertices)},
               {"largest_cluster", static_cast<int64_t>(d.largest_cluster)},
               {"max_cluster_spread", d.max_spread},
               {"faces_degenerate_if_welded",
                static_cast<int64_t>(d.faces_degenerate_if_welded)},
               {"attribute_max_disagreement",
                d.attribute_max_disagreement},
               {"weld_safe",
                d.faces_degenerate_if_welded == 0 &&
                    d.attribute_max_disagreement <= 1e-9},
               {"model",
                "clusters within declared tolerance (spatial hash) "
                "judged before weld/remove-doubles: degenerate "
                "faces and vertex-attribute disagreement a weld "
                "would create are measured, nothing is merged"}});
}

MeshDomainResult mesh_circularize_deviation_report_op(const Scene& s,
                                                      const json& op) {
    std::string err;
    int node = resolve_mesh(s, op, err);
    if (node < 0) return fail(err);
    std::string axis = str(op, "axis", "z");
    int drop = axis == "x" ? 0 : axis == "y" ? 1 : axis == "z" ? 2 : -1;
    if (drop < 0)
        return fail("mesh_circularize_deviation_report: axis must "
                    "be x|y|z");
    const Mesh& m = mesh_of(s, node);
    if (m.positions.empty())
        return fail("mesh_circularize_deviation_report: mesh has no "
                    "vertices");
    int a = (drop + 1) % 3, b = (drop + 2) % 3;
    auto coord = [](Vec3 p, int i) {
        return i == 0 ? static_cast<double>(p.x)
               : i == 1 ? static_cast<double>(p.y)
                        : static_cast<double>(p.z);
    };
    std::string center_mode = str(op, "center", "centroid");
    double ca = 0, cb = 0;
    if (center_mode == "bbox") {
        double loa = 1e300, hia = -1e300, lob = 1e300, hib = -1e300;
        for (Vec3 p : m.positions) {
            loa = std::min(loa, coord(p, a));
            hia = std::max(hia, coord(p, a));
            lob = std::min(lob, coord(p, b));
            hib = std::max(hib, coord(p, b));
        }
        ca = 0.5 * (loa + hia);
        cb = 0.5 * (lob + hib);
    } else if (center_mode == "centroid") {
        for (Vec3 p : m.positions) {
            ca += coord(p, a);
            cb += coord(p, b);
        }
        ca /= static_cast<double>(m.positions.size());
        cb /= static_cast<double>(m.positions.size());
    } else {
        return fail("mesh_circularize_deviation_report: center must "
                    "be centroid|bbox");
    }
    std::vector<double> radii, angles;
    double thick_lo = 1e300, thick_hi = -1e300;
    for (Vec3 p : m.positions) {
        double da = coord(p, a) - ca, db = coord(p, b) - cb;
        radii.push_back(std::sqrt(da * da + db * db));
        angles.push_back(std::atan2(db, da));
        thick_lo = std::min(thick_lo, coord(p, drop));
        thick_hi = std::max(thick_hi, coord(p, drop));
    }
    Stats rs = stats_of(radii);
    double target_radius = num(op, "target_radius", rs.mean);
    if (!(target_radius > 0))
        return fail("mesh_circularize_deviation_report: "
                    "target_radius must be positive");
    double dev_sum = 0, dev_sq = 0, dev_max = 0;
    for (double r : radii) {
        double d = std::fabs(r - target_radius);
        dev_sum += d;
        dev_sq += d * d;
        dev_max = std::max(dev_max, d);
    }
    std::array<bool, 36> bins = {};
    for (double ang : angles) {
        double u = (ang + 3.141592653589793) / (2 * 3.141592653589793);
        size_t bin = std::min<size_t>(
            35, static_cast<size_t>(u * 36));
        bins[bin] = true;
    }
    size_t occupied = 0;
    for (bool x : bins) if (x) ++occupied;
    std::sort(angles.begin(), angles.end());
    double largest_gap = 0;
    const double rad2deg = 180.0 / 3.141592653589793;
    for (size_t i = 0; i < angles.size(); ++i) {
        double next = i + 1 < angles.size()
                          ? angles[i + 1]
                          : angles[0] + 2 * 3.141592653589793;
        largest_gap = std::max(largest_gap, (next - angles[i]) * rad2deg);
    }
    double rms = std::sqrt(dev_sq / static_cast<double>(radii.size()));
    return ok({{"target", s.nodes[node].name},
               {"axis", axis},
               {"center_mode", center_mode},
               {"center", {ca, cb}},
               {"vertices", static_cast<int64_t>(radii.size())},
               {"radius", stats_json(rs)},
               {"target_radius", target_radius},
               {"radial_deviation_mean",
                dev_sum / static_cast<double>(radii.size())},
               {"radial_deviation_rms", rms},
               {"radial_deviation_max", dev_max},
               {"relative_rms", rms / target_radius},
               {"angular_coverage_fraction",
                static_cast<double>(occupied) / 36.0},
               {"largest_angular_gap_deg", largest_gap},
               {"out_of_plane_thickness", thick_hi - thick_lo},
               {"model",
                "vertices projected to the plane normal to axis; "
                "deviation from declared (or mean) radius, angular "
                "coverage in 36 bins; no circularize is performed"}});
}

MeshDomainResult mesh_round2_audit_op(const Scene& s, const json& op) {
    std::string err;
    int node = resolve_mesh(s, op, err);
    if (node < 0) return fail(err);
    const Mesh& m = mesh_of(s, node);
    json issues = json::array();
    DupStats dup = duplicate_stats(m, 0);
    if (dup.duplicate_vertices > 0)
        issues.push_back({{"issue", "coincident_duplicate_vertices"},
                          {"count",
                           static_cast<int64_t>(dup.duplicate_vertices)},
                          {"faces_degenerate_if_welded",
                           static_cast<int64_t>(
                               dup.faces_degenerate_if_welded)}});
    MeshDomainResult seam = mesh_rip_seam_audit_op(s, op);
    if (seam.ok)
        for (const auto& i : seam.data["issues"]) issues.push_back(i);
    SplitNormalStats sn = split_normal_stats(m);
    if (sn.stale)
        issues.push_back({{"issue", "corner_layer_stale"}});
    if (sn.zero + sn.nonfinite + sn.nonunit > 0)
        issues.push_back(
            {{"issue", "split_normal_defects"},
             {"count", static_cast<int64_t>(sn.zero + sn.nonfinite +
                                            sn.nonunit)}});
    MeshDomainResult colour = mesh_corner_colour_audit_op(s, op);
    if (colour.ok && colour.data.value("present", false))
        for (const auto& i : colour.data["issues"]) issues.push_back(i);
    double score =
        std::max(0.0, 100.0 - 10.0 * static_cast<double>(issues.size()));
    return ok({{"target", s.nodes[node].name},
               {"vertices", static_cast<int64_t>(m.positions.size())},
               {"faces", static_cast<int64_t>(m.faces.size())},
               {"duplicate_vertices",
                static_cast<int64_t>(dup.duplicate_vertices)},
               {"split_vertices", static_cast<int64_t>(sn.split_vertices)},
               {"corner_colour_present",
                colour.ok && colour.data.value("present", false)},
               {"issues", issues},
               {"issue_count", static_cast<int>(issues.size())},
               {"score", score},
               {"healthy", issues.empty()},
               {"model",
                "score = 100 - 10/issue (stated); composes "
                "duplicate/seam/split-normal/corner-colour "
                "instruments; circularity and boundary openness "
                "are measured elsewhere, not judged defects"}});
}

}  // namespace kiln
