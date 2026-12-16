#include "objectdomain.hpp"

#include "scene.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <map>
#include <set>
#include <utility>
#include <vector>

namespace kiln {
namespace {

using nlohmann::json;

ObjectDomainResult fail(const std::string& m) {
    ObjectDomainResult r;
    r.ok = false;
    r.message = m;
    return r;
}
ObjectDomainResult ok(json data, const std::string& m = "") {
    ObjectDomainResult r;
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

struct D3 {
    double x = 0, y = 0, z = 0;
    D3() = default;
    D3(Vec3 v) : x(v.x), y(v.y), z(v.z) {}
    D3(double a, double b, double c) : x(a), y(b), z(c) {}
    D3 operator+(D3 o) const { return {x + o.x, y + o.y, z + o.z}; }
    D3 operator-(D3 o) const { return {x - o.x, y - o.y, z - o.z}; }
    D3 operator*(double s) const { return {x * s, y * s, z * s}; }
    double operator[](int i) const { return i == 0 ? x : i == 1 ? y : z; }
    double& operator[](int i) { return i == 0 ? x : i == 1 ? y : z; }
    Vec3 to_vec3() const {
        return {static_cast<float>(x), static_cast<float>(y),
                static_cast<float>(z)};
    }
};
double dot(D3 a, D3 b) { return a.x * b.x + a.y * b.y + a.z * b.z; }
double len(D3 a) { return std::sqrt(dot(a, a)); }
json j3(D3 v) { return json::array({v.x, v.y, v.z}); }
const double kPi = 3.14159265358979323846;
const char* kModel =
    "world matrices composed iteratively with cycle detection; bounds/"
    "overlap/gap are world AABBs of real mesh vertices (AABB, not "
    "mesh-mesh intersection)";

int node_index(const Scene& s, const std::string& name) {
    return name.empty() ? -1 : s.find_node(name);
}
std::string target_name(const json& op) {
    std::string n = str(op, "target");
    if (n.empty()) n = str(op, "node");
    if (n.empty()) n = str(op, "name");
    return n;
}

// Ancestor chain from node up to root, cycle-safe. Sets cycle=true and
// stops before repeating a node; dangling parent stops the chain.
std::vector<int> chain_up(const Scene& s, int idx, bool& cycle) {
    std::vector<int> chain;
    std::set<int> seen;
    cycle = false;
    int cur = idx;
    while (cur >= 0 && cur < static_cast<int>(s.nodes.size())) {
        if (seen.count(cur)) {
            cycle = true;
            break;
        }
        seen.insert(cur);
        chain.push_back(cur);
        cur = s.nodes[static_cast<size_t>(cur)].parent;
    }
    return chain;
}
bool in_cycle(const Scene& s, int idx) {
    bool c = false;
    chain_up(s, idx, c);
    return c;
}
// World matrix without the recursive Scene::world_matrix (which does
// not terminate on a parent cycle — and `parent` accepts cycles).
Mat4 world_mat(const Scene& s, int idx, bool& cycle) {
    std::vector<int> chain = chain_up(s, idx, cycle);
    Mat4 w = Mat4::identity();
    for (auto it = chain.rbegin(); it != chain.rend(); ++it) {
        const Node& n = s.nodes[static_cast<size_t>(*it)];
        Mat4 local = trs(n.translation, n.rotation_deg, n.scale);
        if (n.type == NodeType::Bone)
            local = mul(local, trs(n.pose_loc, n.pose_rot, {1, 1, 1}));
        w = mul(w, local);
    }
    return w;
}
D3 col(const Mat4& m, int c) {
    return {m.at(0, c), m.at(1, c), m.at(2, c)};
}
double det3(const Mat4& m) {
    return dot(col(m, 0),
               {col(m, 1).y * col(m, 2).z - col(m, 1).z * col(m, 2).y,
                col(m, 1).z * col(m, 2).x - col(m, 1).x * col(m, 2).z,
                col(m, 1).x * col(m, 2).y - col(m, 1).y * col(m, 2).x});
}
double shear_of(const Mat4& m) {
    double worst = 0;
    for (int a = 0; a < 3; ++a)
        for (int b = a + 1; b < 3; ++b) {
            double la = len(col(m, a)), lb = len(col(m, b));
            if (la > 1e-12 && lb > 1e-12)
                worst = std::max(worst, std::abs(dot(col(m, a), col(m, b))) / (la * lb));
        }
    return worst;
}
std::vector<int> subtree(const Scene& s, int root) {
    std::vector<int> out;
    std::set<int> seen;
    std::vector<int> stack{root};
    while (!stack.empty()) {
        int cur = stack.back();
        stack.pop_back();
        if (cur < 0 || cur >= static_cast<int>(s.nodes.size()) || seen.count(cur))
            continue;
        seen.insert(cur);
        out.push_back(cur);
        for (int i = 0; i < static_cast<int>(s.nodes.size()); ++i)
            if (s.nodes[static_cast<size_t>(i)].parent == cur) stack.push_back(i);
    }
    std::sort(out.begin(), out.end());
    return out;
}
bool is_ancestor(const Scene& s, int anc, int idx) {
    bool c = false;
    for (int i : chain_up(s, idx, c))
        if (i == anc) return true;
    return false;
}

struct Bounds {
    bool any = false;
    D3 lo, hi;
    int mesh_nodes = 0;
    long long verts = 0;
    void add(D3 p) {
        if (!any) {
            lo = hi = p;
            any = true;
            return;
        }
        for (int i = 0; i < 3; ++i) {
            lo[i] = std::min(lo[i], p[i]);
            hi[i] = std::max(hi[i], p[i]);
        }
    }
    D3 center() const { return (lo + hi) * 0.5; }
    D3 size() const { return hi - lo; }
};
// Geometry bounds of the given nodes; nodes without a mesh contribute
// nothing (their origin is not geometry).
Bounds geometry_bounds(const Scene& s, const std::vector<int>& idxs) {
    Bounds b;
    for (int i : idxs) {
        const Node& n = s.nodes[static_cast<size_t>(i)];
        if (n.mesh < 0 || n.mesh >= static_cast<int>(s.meshes.size())) continue;
        const Mesh& m = s.meshes[static_cast<size_t>(n.mesh)];
        if (m.positions.empty()) continue;
        bool cyc = false;
        Mat4 w = world_mat(s, i, cyc);
        ++b.mesh_nodes;
        b.verts += static_cast<long long>(m.positions.size());
        for (Vec3 p : m.positions) b.add(D3(transform_point(w, p)));
    }
    return b;
}
json bounds_json(const Bounds& b) {
    if (!b.any) return json{{"any_geometry", false}};
    return json{{"any_geometry", true},
                {"min", j3(b.lo)},
                {"max", j3(b.hi)},
                {"center", j3(b.center())},
                {"size", j3(b.size())},
                {"diagonal", len(b.size())},
                {"mesh_nodes", b.mesh_nodes},
                {"vertices", b.verts}};
}
std::vector<int> scope_nodes(const Scene& s, const json& op, int& root,
                             std::string& err) {
    root = -1;
    std::string t = target_name(op);
    std::string scope = str(op, "scope");
    if (t.empty() || scope == "scene") {
        std::vector<int> all;
        for (int i = 0; i < static_cast<int>(s.nodes.size()); ++i) all.push_back(i);
        return all;
    }
    root = node_index(s, t);
    if (root < 0) {
        err = "no node '" + t + "'";
        return {};
    }
    if (scope == "node") return {root};
    return subtree(s, root);  // default: subtree
}
int axis_index(const std::string& a) {
    if (a == "x") return 0;
    if (a == "y") return 1;
    if (a == "z") return 2;
    return -1;
}
// Move a node by a world-space delta by correcting its translation in
// parent space. Refuses (returns false) on cycle/singular parent.
bool move_world(Scene& s, int idx, D3 delta_world, std::string& err) {
    Node& n = s.nodes[static_cast<size_t>(idx)];
    if (n.parent < 0) {
        n.translation = (D3(n.translation) + delta_world).to_vec3();
        return true;
    }
    if (n.parent >= static_cast<int>(s.nodes.size())) {
        err = "dangling parent";
        return false;
    }
    bool cyc = false;
    Mat4 pw = world_mat(s, n.parent, cyc);
    if (cyc) {
        err = "parent cycle";
        return false;
    }
    if (std::abs(det3(pw)) < 1e-12) {
        err = "singular parent transform";
        return false;
    }
    Mat4 inv = invert_affine(pw);
    D3 local_delta = D3(transform_dir(inv, delta_world.to_vec3()));
    n.translation = (D3(n.translation) + local_delta).to_vec3();
    return true;
}

}  // namespace

ObjectDomainResult transform_health_report_op(const Scene& s, const json& op) {
    std::string t = target_name(op);
    std::vector<int> idxs;
    if (!t.empty()) {
        int i = node_index(s, t);
        if (i < 0) return fail("transform_health_report: no node '" + t + "'");
        idxs = {i};
    } else {
        for (int i = 0; i < static_cast<int>(s.nodes.size()); ++i) idxs.push_back(i);
    }
    json rows = json::array();
    int zero_scale = 0, negative = 0, nonuniform = 0, mirrored = 0, sheared = 0,
        cycles = 0, non_finite = 0;
    double worst_shear = 0;
    for (int i : idxs) {
        const Node& n = s.nodes[static_cast<size_t>(i)];
        bool cyc = false;
        Mat4 w = world_mat(s, i, cyc);
        D3 ws{len(col(w, 0)), len(col(w, 1)), len(col(w, 2))};
        double det = det3(w);
        double shear = shear_of(w);
        worst_shear = std::max(worst_shear, shear);
        json issues = json::array();
        auto finite3 = [](Vec3 v) {
            return std::isfinite(v.x) && std::isfinite(v.y) && std::isfinite(v.z);
        };
        if (!finite3(n.translation) || !finite3(n.rotation_deg) || !finite3(n.scale)) {
            issues.push_back("non_finite_local_transform");
            ++non_finite;
        }
        int neg_axes = 0;
        for (int a = 0; a < 3; ++a) {
            if (std::abs(a==0?n.scale.x:a==1?n.scale.y:n.scale.z) < 1e-9f) issues.push_back("zero_scale_axis");
            if ((a==0?n.scale.x:a==1?n.scale.y:n.scale.z) < 0) ++neg_axes;
        }
        if (issues.size() && issues.back() == "zero_scale_axis") ++zero_scale;
        if (neg_axes) {
            issues.push_back("negative_local_scale");
            ++negative;
        }
        double mn = std::min({ws.x, ws.y, ws.z}), mx = std::max({ws.x, ws.y, ws.z});
        double ratio = mn > 1e-12 ? mx / mn : 0;
        if (ratio > 1.0001) {
            issues.push_back("non_uniform_world_scale");
            ++nonuniform;
        }
        if (det < 0) {
            issues.push_back("mirrored_world");
            ++mirrored;
        }
        if (shear > 1e-4) {
            issues.push_back("world_shear");
            ++sheared;
        }
        if (cyc) {
            issues.push_back("parent_cycle");
            ++cycles;
        }
        rows.push_back({{"name", n.name},
                        {"type", node_type_name(n.type)},
                        {"local_scale", j3(D3(n.scale))},
                        {"world_scale", j3(ws)},
                        {"world_determinant", det},
                        {"scale_ratio", ratio},
                        {"shear", shear},
                        {"issues", issues}});
    }
    return ok({{"nodes", rows},
               {"node_count", static_cast<int>(idxs.size())},
               {"zero_scale_nodes", zero_scale},
               {"negative_scale_nodes", negative},
               {"non_uniform_nodes", nonuniform},
               {"mirrored_nodes", mirrored},
               {"sheared_nodes", sheared},
               {"cycle_nodes", cycles},
               {"non_finite_nodes", non_finite},
               {"worst_shear", worst_shear},
               {"model", kModel}},
              "transform_health_report: " + std::to_string(idxs.size()) + " nodes");
}

ObjectDomainResult hierarchy_report_op(const Scene& s, const json&) {
    int roots = 0, leaves = 0, max_depth = 0;
    json cycles = json::array(), dangling = json::array(),
         dup_names = json::array(), dup_ids = json::array(),
         bad_mesh = json::array(), bad_material = json::array();
    std::map<std::string, int> name_count;
    std::map<uint32_t, int> id_count;
    std::vector<int> child_count(s.nodes.size(), 0);
    for (const Node& n : s.nodes) {
        ++name_count[n.name];
        ++id_count[n.id];
        if (n.parent >= 0 && n.parent < static_cast<int>(s.nodes.size()))
            ++child_count[static_cast<size_t>(n.parent)];
    }
    json largest = json::array();
    std::vector<std::pair<int, std::string>> sub_sizes;
    for (int i = 0; i < static_cast<int>(s.nodes.size()); ++i) {
        const Node& n = s.nodes[static_cast<size_t>(i)];
        if (n.parent < 0) ++roots;
        if (n.parent >= static_cast<int>(s.nodes.size()))
            dangling.push_back({{"name", n.name}, {"parent_index", n.parent}});
        if (child_count[static_cast<size_t>(i)] == 0) ++leaves;
        if (in_cycle(s, i)) cycles.push_back(n.name);
        bool cyc = false;
        int depth = static_cast<int>(chain_up(s, i, cyc).size()) - 1;
        if (!cyc) max_depth = std::max(max_depth, depth);
        if (n.mesh >= static_cast<int>(s.meshes.size()))
            bad_mesh.push_back({{"name", n.name}, {"mesh_index", n.mesh}});
        if (n.material >= static_cast<int>(s.materials.size()))
            bad_material.push_back({{"name", n.name}, {"material_index", n.material}});
        sub_sizes.push_back({static_cast<int>(subtree(s, i).size()), n.name});
    }
    for (auto& kv : name_count)
        if (kv.second > 1)
            dup_names.push_back({{"name", kv.first}, {"count", kv.second}});
    for (auto& kv : id_count)
        if (kv.second > 1)
            dup_ids.push_back({{"id", kv.first}, {"count", kv.second}});
    std::sort(sub_sizes.rbegin(), sub_sizes.rend());
    for (size_t i = 0; i < sub_sizes.size() && i < 5; ++i)
        largest.push_back({{"name", sub_sizes[i].second},
                           {"subtree_nodes", sub_sizes[i].first}});
    return ok({{"node_count", static_cast<int>(s.nodes.size())},
               {"roots", roots},
               {"leaves", leaves},
               {"max_depth", max_depth},
               {"cycle_nodes", cycles},
               {"dangling_parents", dangling},
               {"duplicate_names", dup_names},
               {"duplicate_ids", dup_ids},
               {"invalid_mesh_refs", bad_mesh},
               {"invalid_material_refs", bad_material},
               {"largest_subtrees", largest},
               {"model", kModel}},
              "hierarchy_report: " + std::to_string(s.nodes.size()) + " nodes, " +
                  std::to_string(cycles.size()) + " in cycles");
}

ObjectDomainResult world_bounds_report_op(const Scene& s, const json& op) {
    int root = -1;
    std::string err;
    std::vector<int> idxs = scope_nodes(s, op, root, err);
    if (!err.empty()) return fail("world_bounds_report: " + err);
    Bounds b = geometry_bounds(s, idxs);
    json origins = json::array();
    for (int i : idxs) {
        bool cyc = false;
        Mat4 w = world_mat(s, i, cyc);
        origins.push_back({{"name", s.nodes[static_cast<size_t>(i)].name},
                           {"world_origin", j3(D3(transform_point(w, {0, 0, 0})))},
                           {"in_cycle", cyc}});
    }
    return ok({{"scope", root < 0 ? "scene" : str(op, "scope", "subtree")},
               {"target", root < 0 ? "" : s.nodes[static_cast<size_t>(root)].name},
               {"bounds", bounds_json(b)},
               {"origins", origins},
               {"model", kModel}},
              "world_bounds_report");
}

namespace {
struct PairMeasure {
    double overlap_volume = 0, iou = 0, gap = 0;
    bool intersecting = false, a_contains_b = false, b_contains_a = false;
};
PairMeasure measure_pair(const Bounds& a, const Bounds& b) {
    PairMeasure pm;
    D3 ov, sep;
    for (int i = 0; i < 3; ++i) {
        ov[i] = std::max(0.0, std::min(a.hi[i], b.hi[i]) - std::max(a.lo[i], b.lo[i]));
        sep[i] = std::max({a.lo[i] - b.hi[i], b.lo[i] - a.hi[i], 0.0});
    }
    pm.overlap_volume = ov.x * ov.y * ov.z;
    double va = a.size().x * a.size().y * a.size().z;
    double vb = b.size().x * b.size().y * b.size().z;
    double uni = va + vb - pm.overlap_volume;
    pm.iou = uni > 0 ? pm.overlap_volume / uni : 0;
    pm.gap = len(sep);
    pm.intersecting = pm.overlap_volume > 0;
    auto contains = [](const Bounds& o, const Bounds& in) {
        for (int i = 0; i < 3; ++i)
            if (in.lo[i] < o.lo[i] - 1e-9 || in.hi[i] > o.hi[i] + 1e-9) return false;
        return true;
    };
    pm.a_contains_b = contains(a, b);
    pm.b_contains_a = contains(b, a);
    return pm;
}
std::vector<int> mesh_node_idxs(const Scene& s) {
    std::vector<int> out;
    for (int i = 0; i < static_cast<int>(s.nodes.size()); ++i) {
        const Node& n = s.nodes[static_cast<size_t>(i)];
        if (n.mesh >= 0 && n.mesh < static_cast<int>(s.meshes.size()) &&
            !s.meshes[static_cast<size_t>(n.mesh)].positions.empty())
            out.push_back(i);
    }
    return out;
}
}  // namespace

ObjectDomainResult object_overlap_report_op(const Scene& s, const json& op) {
    std::string t = target_name(op);
    std::vector<int> all = mesh_node_idxs(s);
    std::vector<std::pair<int, int>> pairs;
    if (!t.empty()) {
        int ti = node_index(s, t);
        if (ti < 0) return fail("object_overlap_report: no node '" + t + "'");
        for (int i : all)
            if (i != ti) pairs.push_back({ti, i});
    } else {
        for (size_t a = 0; a < all.size(); ++a)
            for (size_t b = a + 1; b < all.size(); ++b)
                pairs.push_back({all[a], all[b]});
    }
    json rows = json::array();
    int intersecting = 0;
    double worst_iou = 0, min_gap = -1;
    for (auto& pr : pairs) {
        Bounds ba = geometry_bounds(s, {pr.first});
        Bounds bb = geometry_bounds(s, {pr.second});
        if (!ba.any || !bb.any) continue;
        PairMeasure pm = measure_pair(ba, bb);
        if (pm.intersecting) ++intersecting;
        worst_iou = std::max(worst_iou, pm.iou);
        if (!pm.intersecting && (min_gap < 0 || pm.gap < min_gap)) min_gap = pm.gap;
        rows.push_back(
            {{"a", s.nodes[static_cast<size_t>(pr.first)].name},
             {"b", s.nodes[static_cast<size_t>(pr.second)].name},
             {"intersecting", pm.intersecting},
             {"overlap_volume", pm.overlap_volume},
             {"iou", pm.iou},
             {"gap", pm.gap},
             {"a_contains_b", pm.a_contains_b},
             {"b_contains_a", pm.b_contains_a},
             {"ancestor_related",
              is_ancestor(s, pr.first, pr.second) || is_ancestor(s, pr.second, pr.first)}});
    }
    return ok({{"pairs", rows},
               {"pair_count", static_cast<int>(rows.size())},
               {"intersecting_pairs", intersecting},
               {"worst_iou", worst_iou},
               {"min_gap", min_gap},
               {"model", kModel}},
              "object_overlap_report: " + std::to_string(intersecting) +
                  " intersecting AABB pairs");
}

ObjectDomainResult origin_offset_report_op(const Scene& s, const json& op) {
    std::string t = target_name(op);
    int i = node_index(s, t);
    if (i < 0) return fail("origin_offset_report: no node '" + t + "'");
    const Node& n = s.nodes[static_cast<size_t>(i)];
    if (n.mesh < 0 || n.mesh >= static_cast<int>(s.meshes.size()) ||
        s.meshes[static_cast<size_t>(n.mesh)].positions.empty())
        return fail("origin_offset_report: '" + t + "' has no mesh geometry");
    const Mesh& m = s.meshes[static_cast<size_t>(n.mesh)];
    D3 centroid;
    Bounds local;
    for (Vec3 p : m.positions) {
        centroid = centroid + D3(p);
        local.add(D3(p));
    }
    centroid = centroid * (1.0 / static_cast<double>(m.positions.size()));
    // Signed-volume centroid from tetrahedra about the origin; only
    // meaningful when the signed volume is non-degenerate.
    double vol6 = 0;
    D3 vcent;
    for (const Face& f : m.faces) {
        if (f.v.size() < 3) continue;
        for (size_t k = 1; k + 1 < f.v.size(); ++k) {
            if (f.v[0] >= m.positions.size() || f.v[k] >= m.positions.size() ||
                f.v[k + 1] >= m.positions.size())
                continue;
            D3 a(m.positions[f.v[0]]), b(m.positions[f.v[k]]),
                c(m.positions[f.v[k + 1]]);
            double t6 = dot(a, {b.y * c.z - b.z * c.y, b.z * c.x - b.x * c.z,
                                b.x * c.y - b.y * c.x});
            vol6 += t6;
            vcent = vcent + (a + b + c) * t6;
        }
    }
    bool have_vcent = std::abs(vol6) > 1e-12;
    if (have_vcent) vcent = vcent * (1.0 / (4.0 * vol6));
    bool cyc = false;
    Mat4 w = world_mat(s, i, cyc);
    D3 world_origin = D3(transform_point(w, {0, 0, 0}));
    D3 world_centroid = D3(transform_point(w, centroid.to_vec3()));
    double diag = len(local.size());
    bool inside = true;
    for (int a = 0; a < 3; ++a)
        if (0 < local.lo[a] || 0 > local.hi[a]) inside = false;
    json data{{"target", n.name},
              {"vertex_centroid_local", j3(centroid)},
              {"bbox_center_local", j3(local.center())},
              {"bbox_local", bounds_json(local)},
              {"origin_inside_bbox", inside},
              {"centroid_offset", len(centroid)},
              {"bbox_center_offset", len(local.center())},
              {"centroid_offset_normalized", diag > 0 ? len(centroid) / diag : 0},
              {"world_origin", j3(world_origin)},
              {"world_centroid", j3(world_centroid)},
              {"world_offset", len(world_centroid - world_origin)},
              {"signed_volume", vol6 / 6.0},
              {"model", kModel}};
    if (have_vcent) data["volume_centroid_local"] = j3(vcent);
    else data["volume_centroid_local"] = nullptr;
    return ok(data, "origin_offset_report: " + n.name);
}

ObjectDomainResult instance_sharing_report_op(const Scene& s, const json&) {
    std::map<int, std::vector<std::string>> mesh_users, mat_users;
    for (const Node& n : s.nodes) {
        if (n.mesh >= 0) mesh_users[n.mesh].push_back(n.name);
        if (n.material >= 0) mat_users[n.material].push_back(n.name);
    }
    json shared_meshes = json::array(), shared_mats = json::array();
    int shared_mesh_nodes = 0;
    for (auto& kv : mesh_users) {
        if (kv.second.size() < 2) continue;
        shared_mesh_nodes += static_cast<int>(kv.second.size());
        json users = json::array();
        for (auto& u : kv.second) users.push_back(u);
        shared_meshes.push_back(
            {{"mesh_index", kv.first},
             {"mesh_name", kv.first < static_cast<int>(s.meshes.size())
                               ? s.meshes[static_cast<size_t>(kv.first)].name
                               : ""},
             {"users", users},
             {"hazard", "apply/origin mutate this mesh under every user"}});
    }
    for (auto& kv : mat_users) {
        if (kv.second.size() < 2) continue;
        json users = json::array();
        for (auto& u : kv.second) users.push_back(u);
        shared_mats.push_back({{"material_index", kv.first}, {"users", users}});
    }
    // Exact-duplicate geometry: FNV-1a over position bits + face indices.
    auto hash_mesh = [](const Mesh& m) {
        uint64_t h = 1469598103934665603ULL;
        auto mix = [&h](uint64_t v) {
            for (int i = 0; i < 8; ++i) {
                h ^= (v >> (i * 8)) & 0xff;
                h *= 1099511628211ULL;
            }
        };
        mix(m.positions.size());
        for (Vec3 p : m.positions)
            for (float f : {p.x, p.y, p.z}) {
                uint32_t bits = 0;
                std::memcpy(&bits, &f, 4);
                mix(bits);
            }
        mix(m.faces.size());
        for (const Face& f : m.faces) {
            mix(f.v.size());
            for (uint32_t v : f.v) mix(v);
        }
        return h;
    };
    std::map<uint64_t, std::vector<int>> by_hash;
    for (int i = 0; i < static_cast<int>(s.meshes.size()); ++i)
        if (!s.meshes[static_cast<size_t>(i)].positions.empty())
            by_hash[hash_mesh(s.meshes[static_cast<size_t>(i)])].push_back(i);
    json dup_geo = json::array();
    long long savings = 0;
    for (auto& kv : by_hash) {
        if (kv.second.size() < 2) continue;
        json idxs = json::array();
        for (int i : kv.second) idxs.push_back(i);
        long long verts =
            static_cast<long long>(s.meshes[static_cast<size_t>(kv.second[0])].positions.size());
        savings += verts * static_cast<long long>(kv.second.size() - 1);
        dup_geo.push_back({{"mesh_indices", idxs},
                           {"copies", static_cast<int>(kv.second.size())},
                           {"vertices_each", verts}});
    }
    json unref_meshes = json::array(), unref_mats = json::array();
    for (int i = 0; i < static_cast<int>(s.meshes.size()); ++i)
        if (!mesh_users.count(i)) unref_meshes.push_back(i);
    for (int i = 0; i < static_cast<int>(s.materials.size()); ++i)
        if (!mat_users.count(i)) unref_mats.push_back(i);
    return ok({{"mesh_count", static_cast<int>(s.meshes.size())},
               {"material_count", static_cast<int>(s.materials.size())},
               {"shared_meshes", shared_meshes},
               {"shared_mesh_nodes", shared_mesh_nodes},
               {"shared_materials", shared_mats},
               {"exact_duplicate_geometry", dup_geo},
               {"dedup_vertex_savings", savings},
               {"unreferenced_meshes", unref_meshes},
               {"unreferenced_materials", unref_mats},
               {"model", kModel}},
              "instance_sharing_report");
}

ObjectDomainResult transform_distance_report_op(const Scene& s, const json& op) {
    std::string t = target_name(op), o = str(op, "other");
    if (o.empty()) o = str(op, "reference");
    int a = node_index(s, t), b = node_index(s, o);
    if (a < 0) return fail("transform_distance_report: no node '" + t + "'");
    if (b < 0) return fail("transform_distance_report: no node '" + o + "'");
    bool ca = false, cb = false;
    Mat4 wa = world_mat(s, a, ca), wb = world_mat(s, b, cb);
    D3 pa = D3(transform_point(wa, {0, 0, 0}));
    D3 pb = D3(transform_point(wb, {0, 0, 0}));
    // Rotation angle between orthonormalized world bases.
    auto basis = [](const Mat4& m, int c) {
        D3 v = col(m, c);
        double l = len(v);
        return l > 1e-12 ? v * (1.0 / l) : D3{};
    };
    double trace = 0;
    for (int c = 0; c < 3; ++c) trace += dot(basis(wa, c), basis(wb, c));
    double cosang = std::max(-1.0, std::min(1.0, (trace - 1.0) / 2.0));
    D3 sa{len(col(wa, 0)), len(col(wa, 1)), len(col(wa, 2))};
    D3 sb{len(col(wb, 0)), len(col(wb, 1)), len(col(wb, 2))};
    Bounds ba = geometry_bounds(s, {a}), bb = geometry_bounds(s, {b});
    json data{{"target", s.nodes[static_cast<size_t>(a)].name},
              {"other", s.nodes[static_cast<size_t>(b)].name},
              {"world_origin_a", j3(pa)},
              {"world_origin_b", j3(pb)},
              {"origin_delta", j3(pb - pa)},
              {"origin_distance", len(pb - pa)},
              {"rotation_angle_deg", std::acos(cosang) * 180.0 / kPi},
              {"world_scale_a", j3(sa)},
              {"world_scale_b", j3(sb)},
              {"ancestor_related", is_ancestor(s, a, b) || is_ancestor(s, b, a)},
              {"model", kModel}};
    D3 ratio;
    for (int i = 0; i < 3; ++i) ratio[i] = sa[i] > 1e-12 ? sb[i] / sa[i] : 0;
    data["scale_ratio_b_over_a"] = j3(ratio);
    if (ba.any && bb.any) {
        PairMeasure pm = measure_pair(ba, bb);
        data["bounds_center_distance"] = len(bb.center() - ba.center());
        data["bounds_gap"] = pm.gap;
        data["bounds_overlap_volume"] = pm.overlap_volume;
    }
    return ok(data, "transform_distance_report");
}

ObjectDomainResult placement_audit_op(const Scene& s, const json& op) {
    double ground = num(op, "ground_y", 0.0);
    double tol = std::max(0.0, num(op, "tolerance", 1e-4));
    double min_gap = num(op, "min_gap", -1.0);
    bool have_bounds = op.contains("bounds_min") && op.contains("bounds_max") &&
                       op["bounds_min"].is_array() && op["bounds_max"].is_array() &&
                       op["bounds_min"].size() == 3 && op["bounds_max"].size() == 3;
    D3 bmin, bmax;
    if (have_bounds)
        for (int i = 0; i < 3; ++i) {
            bmin[i] = op["bounds_min"][static_cast<size_t>(i)].get<double>();
            bmax[i] = op["bounds_max"][static_cast<size_t>(i)].get<double>();
        }
    json issues = json::array();
    std::vector<int> meshes = mesh_node_idxs(s);
    std::map<int, Bounds> bounds;
    for (int i : meshes) {
        Bounds b = geometry_bounds(s, {i});
        bounds[i] = b;
        const std::string& name = s.nodes[static_cast<size_t>(i)].name;
        double gap = b.lo.y - ground;
        if (gap > tol)
            issues.push_back({{"node", name}, {"issue", "floating"}, {"gap", gap}});
        else if (gap < -tol)
            issues.push_back({{"node", name}, {"issue", "sunk_below_ground"}, {"gap", gap}});
        if (have_bounds)
            for (int a = 0; a < 3; ++a)
                if (b.lo[a] < bmin[a] - tol || b.hi[a] > bmax[a] + tol) {
                    issues.push_back({{"node", name},
                                      {"issue", "outside_declared_bounds"},
                                      {"axis", a}});
                    break;
                }
    }
    for (size_t x = 0; x < meshes.size(); ++x)
        for (size_t y = x + 1; y < meshes.size(); ++y) {
            int i = meshes[x], j = meshes[y];
            if (is_ancestor(s, i, j) || is_ancestor(s, j, i)) continue;
            PairMeasure pm = measure_pair(bounds[i], bounds[j]);
            if (pm.intersecting)
                issues.push_back(
                    {{"node", s.nodes[static_cast<size_t>(i)].name},
                     {"other", s.nodes[static_cast<size_t>(j)].name},
                     {"issue", "aabb_overlap"},
                     {"overlap_volume", pm.overlap_volume},
                     {"iou", pm.iou}});
            else if (min_gap >= 0 && pm.gap < min_gap)
                issues.push_back(
                    {{"node", s.nodes[static_cast<size_t>(i)].name},
                     {"other", s.nodes[static_cast<size_t>(j)].name},
                     {"issue", "below_min_gap"},
                     {"gap", pm.gap},
                     {"min_gap", min_gap}});
        }
    return ok({{"issues", issues},
               {"issue_count", static_cast<int>(issues.size())},
               {"mesh_nodes_checked", static_cast<int>(meshes.size())},
               {"ground_y", ground},
               {"tolerance", tol},
               {"clean", issues.empty()},
               {"model", kModel}},
              "placement_audit: " + std::to_string(issues.size()) + " issues");
}

ObjectDomainResult subtree_mass_report_op(const Scene& s, const json& op) {
    int root = -1;
    std::string err;
    std::vector<int> idxs = scope_nodes(s, op, root, err);
    if (!err.empty()) return fail("subtree_mass_report: " + err);
    double density = num(op, "density", 1.0);
    if (!(density > 0)) return fail("subtree_mass_report: density must be > 0");
    json rows = json::array();
    double total_mass = 0, total_area = 0, total_volume = 0;
    D3 weighted;
    int open_meshes = 0;
    for (int i : idxs) {
        const Node& n = s.nodes[static_cast<size_t>(i)];
        if (n.mesh < 0 || n.mesh >= static_cast<int>(s.meshes.size())) continue;
        const Mesh& m = s.meshes[static_cast<size_t>(n.mesh)];
        if (m.positions.empty()) continue;
        MeshStats st = mesh_stats(m);
        bool cyc = false;
        Mat4 w = world_mat(s, i, cyc);
        double det = det3(w);
        double world_volume = std::abs(st.signed_volume * det);
        double mass = world_volume * density;
        // World surface area from real triangles.
        double area = 0;
        std::vector<D3> wp;
        wp.reserve(m.positions.size());
        for (Vec3 p : m.positions) wp.emplace_back(transform_point(w, p));
        for (const Face& f : m.faces) {
            if (f.v.size() < 3) continue;
            for (size_t k = 1; k + 1 < f.v.size(); ++k) {
                if (f.v[0] >= wp.size() || f.v[k] >= wp.size() ||
                    f.v[k + 1] >= wp.size())
                    continue;
                D3 ab = wp[f.v[k]] - wp[f.v[0]];
                D3 ac = wp[f.v[k + 1]] - wp[f.v[0]];
                D3 cr{ab.y * ac.z - ab.z * ac.y, ab.z * ac.x - ab.x * ac.z,
                      ab.x * ac.y - ab.y * ac.x};
                area += 0.5 * len(cr);
            }
        }
        D3 centroid;
        for (D3 p : wp) centroid = centroid + p;
        centroid = centroid * (1.0 / static_cast<double>(wp.size()));
        bool watertight = st.watertight();
        if (!watertight) ++open_meshes;
        total_mass += mass;
        total_area += area;
        total_volume += world_volume;
        weighted = weighted + centroid * mass;
        rows.push_back({{"name", n.name},
                        {"world_volume", world_volume},
                        {"mass", mass},
                        {"world_surface_area", area},
                        {"vertex_centroid_world", j3(centroid)},
                        {"watertight", watertight},
                        {"volume_trusted", watertight}});
    }
    json data{{"scope", root < 0 ? "scene" : str(op, "scope", "subtree")},
              {"target", root < 0 ? "" : s.nodes[static_cast<size_t>(root)].name},
              {"density_declared", density},
              {"nodes", rows},
              {"total_volume", total_volume},
              {"total_mass", total_mass},
              {"total_surface_area", total_area},
              {"open_meshes", open_meshes},
              {"model", std::string(kModel) +
                            "; mass = |signed volume x world determinant| x "
                            "declared density; open-mesh volume flagged"}};
    data["mass_centroid_world"] =
        total_mass > 0 ? j3(weighted * (1.0 / total_mass)) : json(nullptr);
    return ok(data, "subtree_mass_report");
}

ObjectDomainResult naming_audit_op(const Scene& s, const json&) {
    std::map<std::string, int> exact, folded;
    for (const Node& n : s.nodes) {
        ++exact[n.name];
        std::string f = n.name;
        for (char& c : f) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
        ++folded[f];
    }
    json issues = json::array();
    int with_spaces = 0, non_ascii = 0, long_names = 0, suffixed = 0;
    for (const Node& n : s.nodes) {
        if (n.name.empty() ||
            n.name.find_first_not_of(" \t") == std::string::npos)
            issues.push_back({{"name", n.name}, {"issue", "empty_or_blank"}});
        if (exact[n.name] > 1)
            issues.push_back({{"name", n.name}, {"issue", "duplicate_name"}});
        std::string f = n.name;
        for (char& c : f) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
        if (folded[f] > exact[n.name])
            issues.push_back({{"name", n.name}, {"issue", "case_insensitive_duplicate"}});
        if (n.name.find(' ') != std::string::npos) ++with_spaces;
        for (unsigned char c : n.name)
            if (c > 127) {
                ++non_ascii;
                break;
            }
        if (n.name.size() > 64) ++long_names;
        size_t dot = n.name.rfind('.');
        if (dot != std::string::npos && dot + 1 < n.name.size() &&
            n.name.find_first_not_of("0123456789", dot + 1) == std::string::npos)
            ++suffixed;
    }
    return ok({{"node_count", static_cast<int>(s.nodes.size())},
               {"issues", issues},
               {"issue_count", static_cast<int>(issues.size())},
               {"names_with_spaces", with_spaces},
               {"names_non_ascii", non_ascii},
               {"names_over_64_chars", long_names},
               {"names_numeric_suffix", suffixed},
               {"clean", issues.empty()},
               {"model", kModel}},
              "naming_audit: " + std::to_string(issues.size()) + " issues");
}

namespace {
// Decompose an affine matrix into TRS (R = Rz*Ry*Rx convention of
// euler_xyz). Returns residual vs reconstruction; shear shows up there.
struct Decomposed {
    D3 translation, rotation_deg, scale;
    double residual = 0, shear = 0;
};
Decomposed decompose(const Mat4& m) {
    Decomposed d;
    d.translation = {m.at(0, 3), m.at(1, 3), m.at(2, 3)};
    d.shear = shear_of(m);
    D3 sc{len(col(m, 0)), len(col(m, 1)), len(col(m, 2))};
    if (det3(m) < 0) sc.x = -sc.x;
    d.scale = sc;
    double r[3][3];
    for (int c = 0; c < 3; ++c) {
        double s = sc[c];
        for (int row = 0; row < 3; ++row)
            r[row][c] = std::abs(s) > 1e-12 ? m.at(row, c) / s : (row == c ? 1 : 0);
    }
    double y = std::asin(std::max(-1.0, std::min(1.0, -r[2][0])));
    double x, z;
    if (std::abs(std::cos(y)) > 1e-6) {
        x = std::atan2(r[2][1], r[2][2]);
        z = std::atan2(r[1][0], r[0][0]);
    } else {
        x = std::atan2(-r[1][2], r[1][1]);
        z = 0;
    }
    d.rotation_deg = {x * 180.0 / kPi, y * 180.0 / kPi, z * 180.0 / kPi};
    Mat4 recon = trs(d.translation.to_vec3(), d.rotation_deg.to_vec3(),
                     d.scale.to_vec3());
    for (int row = 0; row < 4; ++row)
        for (int c = 0; c < 4; ++c)
            d.residual = std::max(
                d.residual, std::abs(static_cast<double>(recon.at(row, c)) - m.at(row, c)));
    return d;
}
double mat_deviation(const Mat4& a, const Mat4& b) {
    double worst = 0;
    for (int row = 0; row < 4; ++row)
        for (int c = 0; c < 4; ++c)
            worst = std::max(worst, std::abs(static_cast<double>(a.at(row, c)) -
                                             b.at(row, c)));
    return worst;
}
}  // namespace

ObjectDomainResult reparent_preserve_world_op(Scene& s, const json& op) {
    std::string t = target_name(op);
    int i = node_index(s, t);
    if (i < 0) return fail("reparent_preserve_world: no node '" + t + "'");
    if (s.nodes[static_cast<size_t>(i)].type == NodeType::Bone)
        return fail("reparent_preserve_world: '" + t +
                    "' is a bone; pose/rest split would be lost");
    std::string p = str(op, "parent");
    int pi = -1;
    if (!p.empty() && p != "none") {
        pi = node_index(s, p);
        if (pi < 0) return fail("reparent_preserve_world: no parent '" + p + "'");
        if (pi == i) return fail("reparent_preserve_world: cannot parent to self");
        if (is_ancestor(s, i, pi))
            return fail("reparent_preserve_world: '" + p + "' is inside '" + t +
                        "' subtree; would create a cycle");
    }
    if (in_cycle(s, i))
        return fail("reparent_preserve_world: '" + t + "' is already in a cycle");
    double tol = num(op, "tolerance", 1e-3);
    bool cyc = false;
    Mat4 world_before = world_mat(s, i, cyc);
    Mat4 parent_world = Mat4::identity();
    if (pi >= 0) {
        parent_world = world_mat(s, pi, cyc);
        if (cyc) return fail("reparent_preserve_world: parent is in a cycle");
        if (std::abs(det3(parent_world)) < 1e-12)
            return fail("reparent_preserve_world: parent transform is singular");
    }
    Mat4 new_local = mul(invert_affine(parent_world), world_before);
    Decomposed d = decompose(new_local);
    if (d.residual > tol)
        return fail("reparent_preserve_world: local transform has shear "
                    "(residual " +
                    std::to_string(d.residual) + " > tolerance " +
                    std::to_string(tol) + "); refusing to distort '" + t + "'");
    Node& n = s.nodes[static_cast<size_t>(i)];
    std::string old_parent =
        n.parent >= 0 && n.parent < static_cast<int>(s.nodes.size())
            ? s.nodes[static_cast<size_t>(n.parent)].name
            : "";
    n.parent = pi;
    n.translation = d.translation.to_vec3();
    n.rotation_deg = d.rotation_deg.to_vec3();
    n.scale = d.scale.to_vec3();
    bool cyc2 = false;
    Mat4 world_after = world_mat(s, i, cyc2);
    return ok({{"target", t},
               {"old_parent", old_parent},
               {"new_parent", pi >= 0 ? p : ""},
               {"local_translation", j3(d.translation)},
               {"local_rotation_deg", j3(d.rotation_deg)},
               {"local_scale", j3(d.scale)},
               {"decomposition_residual", d.residual},
               {"shear", d.shear},
               {"world_matrix_deviation", mat_deviation(world_before, world_after)},
               {"model", kModel}},
              "reparent_preserve_world: " + t);
}

ObjectDomainResult transform_mirror_normalize_op(Scene& s, const json& op) {
    std::string t = target_name(op);
    int i = node_index(s, t);
    if (i < 0) return fail("transform_mirror_normalize: no node '" + t + "'");
    Node& n = s.nodes[static_cast<size_t>(i)];
    std::array<bool, 3> flip{n.scale.x < 0, n.scale.y < 0, n.scale.z < 0};
    int flips = (flip[0] ? 1 : 0) + (flip[1] ? 1 : 0) + (flip[2] ? 1 : 0);
    if (flips == 0)
        return ok({{"target", t}, {"changed", false},
                   {"reason", "no negative local scale axis"}, {"model", kModel}},
                  "transform_mirror_normalize: nothing to do");
    if (n.mesh < 0 || n.mesh >= static_cast<int>(s.meshes.size()))
        return fail("transform_mirror_normalize: '" + t +
                    "' has negative scale but no mesh to bake the flip into");
    for (int j = 0; j < static_cast<int>(s.nodes.size()); ++j)
        if (j != i && s.nodes[static_cast<size_t>(j)].mesh == n.mesh)
            return fail("transform_mirror_normalize: mesh is shared with '" +
                        s.nodes[static_cast<size_t>(j)].name +
                        "'; mesh_unshare first");
    Mesh& m = s.meshes[static_cast<size_t>(n.mesh)];
    bool cyc = false;
    std::vector<D3> before;
    Mat4 w_before = world_mat(s, i, cyc);
    for (Vec3 p : m.positions) before.emplace_back(transform_point(w_before, p));
    auto flip3 = [&flip](Vec3 v) {
        return Vec3{flip[0] ? -v.x : v.x, flip[1] ? -v.y : v.y,
                    flip[2] ? -v.z : v.z};
    };
    for (Vec3& p : m.positions) p = flip3(p);
    for (ShapeKey& sk : m.shapes)
        for (Vec3& dlt : sk.delta) dlt = flip3(dlt);
    for (CornerAttr& ca : m.corner_attr) ca.n = flip3(ca.n);
    if (flips % 2 == 1)
        for (Face& f : m.faces) std::reverse(f.v.begin(), f.v.end());
    int lods_cleared = static_cast<int>(m.lods.size());
    m.lods.clear();
    m.lod = 0;
    mesh_sync_render(m);
    n.scale = {std::abs(n.scale.x), std::abs(n.scale.y), std::abs(n.scale.z)};
    Mat4 w_after = world_mat(s, i, cyc);
    double worst = 0;
    for (size_t k = 0; k < m.positions.size() && k < before.size(); ++k)
        worst = std::max(worst, len(D3(transform_point(w_after, m.positions[k])) -
                                    before[k]));
    return ok({{"target", t},
               {"changed", true},
               {"flipped_axes", json::array({flip[0], flip[1], flip[2]})},
               {"winding_reversed", flips % 2 == 1},
               {"lods_cleared", lods_cleared},
               {"new_local_scale", j3(D3(n.scale))},
               {"world_vertex_deviation", worst},
               {"model", kModel}},
              "transform_mirror_normalize: " + t);
}

ObjectDomainResult object_ground_snap_op(Scene& s, const json& op) {
    std::string t = target_name(op);
    int i = node_index(s, t);
    if (i < 0) return fail("object_ground_snap: no node '" + t + "'");
    double ground = num(op, "ground_y", 0.0);
    std::vector<int> idxs = boolean(op, "subtree", true) ? subtree(s, i)
                                                         : std::vector<int>{i};
    Bounds before = geometry_bounds(s, idxs);
    if (!before.any)
        return fail("object_ground_snap: '" + t + "' subtree has no geometry");
    double gap_before = before.lo.y - ground;
    std::string err;
    if (!move_world(s, i, {0, -gap_before, 0}, err))
        return fail("object_ground_snap: " + err);
    Bounds after = geometry_bounds(s, idxs);
    return ok({{"target", t},
               {"ground_y", ground},
               {"gap_before", gap_before},
               {"gap_after", after.lo.y - ground},
               {"moved_world_y", -gap_before},
               {"bounds_after", bounds_json(after)},
               {"model", kModel}},
              "object_ground_snap: " + t);
}

ObjectDomainResult object_align_bounds_op(Scene& s, const json& op) {
    std::string t = target_name(op), ref = str(op, "reference");
    if (ref.empty()) ref = str(op, "other");
    int i = node_index(s, t), r = node_index(s, ref);
    if (i < 0) return fail("object_align_bounds: no node '" + t + "'");
    if (r < 0) return fail("object_align_bounds: no reference '" + ref + "'");
    if (i == r) return fail("object_align_bounds: target is the reference");
    if (is_ancestor(s, i, r) || is_ancestor(s, r, i))
        return fail("object_align_bounds: target and reference are ancestor-related");
    int axis = axis_index(str(op, "axis", "x"));
    if (axis < 0) return fail("object_align_bounds: axis must be x, y or z");
    std::string mode = str(op, "mode", "center");
    if (mode != "min" && mode != "center" && mode != "max")
        return fail("object_align_bounds: mode must be min, center or max");
    std::vector<int> idxs = boolean(op, "subtree", true) ? subtree(s, i)
                                                         : std::vector<int>{i};
    Bounds bt = geometry_bounds(s, idxs);
    Bounds br = geometry_bounds(s, subtree(s, r));
    if (!bt.any) return fail("object_align_bounds: target has no geometry");
    if (!br.any) return fail("object_align_bounds: reference has no geometry");
    auto pick = [&mode](const Bounds& b, int a) {
        return mode == "min" ? b.lo[a] : mode == "max" ? b.hi[a] : b.center()[a];
    };
    double delta = pick(br, axis) - pick(bt, axis);
    D3 move;
    move[axis] = delta;
    std::string err;
    if (!move_world(s, i, move, err)) return fail("object_align_bounds: " + err);
    Bounds after = geometry_bounds(s, idxs);
    return ok({{"target", t},
               {"reference", ref},
               {"axis", str(op, "axis", "x")},
               {"mode", mode},
               {"moved", delta},
               {"residual", pick(br, axis) - pick(after, axis)},
               {"model", kModel}},
              "object_align_bounds: " + t);
}

ObjectDomainResult object_distribute_op(Scene& s, const json& op) {
    if (!op.contains("targets") || !op["targets"].is_array() ||
        op["targets"].size() < 3)
        return fail("object_distribute: targets must name at least 3 nodes");
    int axis = axis_index(str(op, "axis", "x"));
    if (axis < 0) return fail("object_distribute: axis must be x, y or z");
    struct Item {
        int idx;
        std::string name;
        double center;
    };
    std::vector<Item> items;
    for (auto& e : op["targets"]) {
        if (!e.is_string()) return fail("object_distribute: targets must be names");
        std::string name = e.get<std::string>();
        int i = node_index(s, name);
        if (i < 0) return fail("object_distribute: no node '" + name + "'");
        Bounds b = geometry_bounds(s, subtree(s, i));
        if (!b.any)
            return fail("object_distribute: '" + name + "' subtree has no geometry");
        items.push_back({i, name, b.center()[axis]});
    }
    for (size_t a = 0; a < items.size(); ++a)
        for (size_t b = a + 1; b < items.size(); ++b)
            if (items[a].idx == items[b].idx ||
                is_ancestor(s, items[a].idx, items[b].idx) ||
                is_ancestor(s, items[b].idx, items[a].idx))
                return fail("object_distribute: '" + items[a].name + "' and '" +
                            items[b].name + "' overlap in the hierarchy");
    std::sort(items.begin(), items.end(),
              [](const Item& a, const Item& b) { return a.center < b.center; });
    auto spacing_stats = [](const std::vector<double>& centers) {
        std::vector<double> gaps;
        for (size_t i = 1; i < centers.size(); ++i)
            gaps.push_back(centers[i] - centers[i - 1]);
        double mean = 0;
        for (double g : gaps) mean += g;
        mean /= static_cast<double>(gaps.size());
        double var = 0;
        for (double g : gaps) var += (g - mean) * (g - mean);
        return std::pair<double, double>{mean, std::sqrt(var / gaps.size())};
    };
    std::vector<double> before_centers;
    for (auto& it : items) before_centers.push_back(it.center);
    auto before_stats = spacing_stats(before_centers);
    double lo = items.front().center, hi = items.back().center;
    if (hi - lo < 1e-9)
        return fail("object_distribute: all centers coincide on the axis; "
                    "no span to distribute over");
    json rows = json::array();
    for (size_t k = 0; k < items.size(); ++k) {
        double want = lo + (hi - lo) * static_cast<double>(k) /
                               static_cast<double>(items.size() - 1);
        double delta = want - items[k].center;
        D3 move;
        move[axis] = delta;
        std::string err;
        if (!move_world(s, items[k].idx, move, err))
            return fail("object_distribute: " + items[k].name + ": " + err);
        rows.push_back({{"name", items[k].name},
                        {"center_before", items[k].center},
                        {"center_wanted", want},
                        {"moved", delta}});
    }
    std::vector<double> after_centers;
    for (auto& it : items) {
        Bounds b = geometry_bounds(s, subtree(s, it.idx));
        after_centers.push_back(b.center()[axis]);
    }
    auto after_stats = spacing_stats(after_centers);
    return ok({{"axis", str(op, "axis", "x")},
               {"nodes", rows},
               {"spacing_mean_before", before_stats.first},
               {"spacing_std_before", before_stats.second},
               {"spacing_mean_after", after_stats.first},
               {"spacing_std_after", after_stats.second},
               {"model", kModel}},
              "object_distribute: " + std::to_string(items.size()) + " nodes");
}

ObjectDomainResult mesh_unshare_op(Scene& s, const json& op) {
    std::string t = target_name(op);
    int i = node_index(s, t);
    if (i < 0) return fail("mesh_unshare: no node '" + t + "'");
    Node& n = s.nodes[static_cast<size_t>(i)];
    if (n.mesh < 0 || n.mesh >= static_cast<int>(s.meshes.size()))
        return fail("mesh_unshare: '" + t + "' has no mesh");
    int users = 0;
    for (const Node& o : s.nodes)
        if (o.mesh == n.mesh) ++users;
    if (users < 2)
        return ok({{"target", t}, {"changed", false}, {"users_before", users},
                   {"reason", "mesh already single-user"}, {"model", kModel}},
                  "mesh_unshare: already single-user");
    int old_mesh = n.mesh;
    Mesh copy = s.meshes[static_cast<size_t>(old_mesh)];
    copy.name = copy.name + " (" + t + ")";
    long long verts = static_cast<long long>(copy.positions.size());
    s.meshes.push_back(std::move(copy));
    n.mesh = static_cast<int>(s.meshes.size()) - 1;
    return ok({{"target", t},
               {"changed", true},
               {"users_before", users},
               {"users_after", 1},
               {"old_mesh_index", old_mesh},
               {"new_mesh_index", n.mesh},
               {"vertices_copied", verts},
               {"model", kModel}},
              "mesh_unshare: " + t);
}

ObjectDomainResult object_domain_audit_op(const Scene& s, const json& op) {
    json issues = json::array();
    auto health = transform_health_report_op(s, json::object());
    for (auto& row : health.data["nodes"])
        for (auto& issue : row["issues"])
            issues.push_back({{"node", row["name"]}, {"issue", issue}});
    auto hier = hierarchy_report_op(s, json::object());
    for (auto& d : hier.data["duplicate_names"])
        issues.push_back({{"node", d["name"]}, {"issue", "duplicate_name"}});
    for (auto& d : hier.data["dangling_parents"])
        issues.push_back({{"node", d["name"]}, {"issue", "dangling_parent"}});
    for (auto& d : hier.data["invalid_mesh_refs"])
        issues.push_back({{"node", d["name"]}, {"issue", "invalid_mesh_ref"}});
    for (auto& d : hier.data["invalid_material_refs"])
        issues.push_back({{"node", d["name"]}, {"issue", "invalid_material_ref"}});
    auto sharing = instance_sharing_report_op(s, json::object());
    auto placement = placement_audit_op(s, op);
    for (auto& p : placement.data["issues"]) issues.push_back(p);
    return ok({{"issues", issues},
               {"issue_count", static_cast<int>(issues.size())},
               {"node_count", static_cast<int>(s.nodes.size())},
               {"shared_meshes", sharing.data["shared_meshes"]},
               {"exact_duplicate_geometry", sharing.data["exact_duplicate_geometry"]},
               {"clean", issues.empty()},
               {"model", kModel}},
              "object_domain_audit: " + std::to_string(issues.size()) + " issues");
}

ObjectDomainResult object_domain_repair_pass_op(Scene& s, const json& op) {
    json actions = json::array(), unrepaired = json::array();
    // 1. Break parent cycles: detach the first node found in each cycle.
    for (int i = 0; i < static_cast<int>(s.nodes.size()); ++i) {
        if (!in_cycle(s, i)) continue;
        actions.push_back({{"node", s.nodes[static_cast<size_t>(i)].name},
                           {"action", "break_parent_cycle"},
                           {"detail", "detached to root"}});
        s.nodes[static_cast<size_t>(i)].parent = -1;
    }
    // 2. Dangling parents and invalid refs.
    for (Node& n : s.nodes) {
        if (n.parent >= static_cast<int>(s.nodes.size())) {
            actions.push_back({{"node", n.name}, {"action", "clear_dangling_parent"}});
            n.parent = -1;
        }
        if (n.mesh >= static_cast<int>(s.meshes.size())) {
            actions.push_back({{"node", n.name}, {"action", "clear_invalid_mesh_ref"}});
            n.mesh = -1;
            if (n.type == NodeType::Mesh) n.type = NodeType::Empty;
        }
        if (n.material >= static_cast<int>(s.materials.size())) {
            actions.push_back(
                {{"node", n.name}, {"action", "clear_invalid_material_ref"}});
            n.material = -1;
        }
    }
    // 3. Duplicate names: keep the first, rename the rest uniquely.
    std::set<std::string> seen;
    for (Node& n : s.nodes) {
        if (!seen.count(n.name)) {
            seen.insert(n.name);
            continue;
        }
        std::string old = n.name;
        n.name = "";  // so unique_name does not see itself as the collision
        n.name = s.unique_name(old);
        seen.insert(n.name);
        actions.push_back({{"node", old},
                           {"action", "rename_duplicate"},
                           {"detail", n.name}});
    }
    // 4. Negative scale where the mesh is single-user; shared meshes are
    //    named unrepaired rather than mutated under other instances.
    for (int i = 0; i < static_cast<int>(s.nodes.size()); ++i) {
        const Node& n = s.nodes[static_cast<size_t>(i)];
        if (n.scale.x >= 0 && n.scale.y >= 0 && n.scale.z >= 0) continue;
        auto r = transform_mirror_normalize_op(s, json{{"target", n.name}});
        if (r.ok && r.data.value("changed", false))
            actions.push_back({{"node", n.name},
                               {"action", "normalize_mirror_scale"},
                               {"world_vertex_deviation",
                                r.data.value("world_vertex_deviation", 0.0)}});
        else
            unrepaired.push_back({{"node", n.name},
                                  {"issue", "negative_scale"},
                                  {"reason", r.message}});
    }
    // 5. Zero scale cannot be invented back; name it.
    for (const Node& n : s.nodes)
        if (std::abs(n.scale.x) < 1e-9f || std::abs(n.scale.y) < 1e-9f ||
            std::abs(n.scale.z) < 1e-9f)
            unrepaired.push_back({{"node", n.name},
                                  {"issue", "zero_scale_axis"},
                                  {"reason", "collapsed axis has no recoverable extent"}});
    // 6. Optional ground snap for floating/sunk mesh roots.
    if (boolean(op, "ground_snap", false)) {
        double ground = num(op, "ground_y", 0.0);
        for (int i = 0; i < static_cast<int>(s.nodes.size()); ++i) {
            if (s.nodes[static_cast<size_t>(i)].parent >= 0) continue;
            Bounds b = geometry_bounds(s, subtree(s, i));
            if (!b.any) continue;
            if (std::abs(b.lo.y - ground) <= 1e-4) continue;
            auto r = object_ground_snap_op(
                s, json{{"target", s.nodes[static_cast<size_t>(i)].name},
                        {"ground_y", ground}});
            if (r.ok)
                actions.push_back(
                    {{"node", s.nodes[static_cast<size_t>(i)].name},
                     {"action", "ground_snap"},
                     {"gap_before", r.data.value("gap_before", 0.0)},
                     {"gap_after", r.data.value("gap_after", 0.0)}});
        }
    }
    auto audit_after = object_domain_audit_op(s, op);
    return ok({{"actions", actions},
               {"action_count", static_cast<int>(actions.size())},
               {"unrepaired", unrepaired},
               {"issues_after", audit_after.data["issue_count"]},
               {"model", kModel}},
              "object_domain_repair_pass: " + std::to_string(actions.size()) +
                  " actions");
}


// ---- v8 slice 6: objects & transforms round 2 ----
// Re-audit strong/possible candidates inspected: collection exporter/
// importer add/remove, ocean_bake, curves hair/random add, paths update,
// shaderfx add/copy/remove, subdivision_set, holdout clear, forcefield
// toggle, lightprobe add. Most are CRUD/toggles/gestures already struck
// in v7 slice 9; the measurable territory underneath ships here:
// export manifest (exporter), light-probe coverage (lightprobe),
// instance realization (duplicates), scale bake / transform reset /
// grid snap / copy-transform (transform territory), census, inheritance,
// dependency, pivot orientation, proximity and alignment audits.
namespace {
const char* kModel2 =
    "round-2 object instruments: world matrices composed iteratively "
    "with cycle detection; bounds are world AABBs of real vertices; "
    "light falloff is a stated inverse-square/cone model, not a render";
std::string type_name(NodeType t) {
    switch (t) {
        case NodeType::Mesh: return "mesh";
        case NodeType::Camera: return "camera";
        case NodeType::Light: return "light";
        case NodeType::Empty: return "empty";
        case NodeType::Bone: return "bone";
    }
    return "empty";
}
D3 world_origin(const Scene& s, int i) {
    bool c = false;
    Mat4 w = world_mat(s, i, c);
    return {w.at(0, 3), w.at(1, 3), w.at(2, 3)};
}
std::vector<int> mesh_nodes(const Scene& s) {
    std::vector<int> out;
    for (int i = 0; i < (int)s.nodes.size(); ++i) {
        const Node& n = s.nodes[(size_t)i];
        if (n.mesh >= 0 && n.mesh < (int)s.meshes.size() &&
            !s.meshes[(size_t)n.mesh].positions.empty())
            out.push_back(i);
    }
    return out;
}
double aabb_gap(const Bounds& a, const Bounds& b) {
    double d2 = 0;
    for (int i = 0; i < 3; ++i) {
        double g = std::max({a.lo[i] - b.hi[i], b.lo[i] - a.hi[i], 0.0});
        d2 += g * g;
    }
    return std::sqrt(d2);
}
}  // namespace

ObjectDomainResult object_type_census_report_op(const Scene& s, const json& op) {
    (void)op;
    std::map<std::string, int> by_type;
    json rows = json::array(), issues = json::array();
    long long verts = 0, faces = 0;
    for (const Node& n : s.nodes) {
        by_type[type_name(n.type)]++;
        bool has_mesh = n.mesh >= 0 && n.mesh < (int)s.meshes.size();
        long long v = 0, f = 0;
        if (has_mesh) {
            v = (long long)s.meshes[(size_t)n.mesh].positions.size();
            f = (long long)s.meshes[(size_t)n.mesh].faces.size();
            verts += v; faces += f;
        }
        if (n.type == NodeType::Mesh && !has_mesh)
            issues.push_back({{"node", n.name}, {"issue", "mesh_node_without_mesh"}});
        if (n.type == NodeType::Mesh && has_mesh && v == 0)
            issues.push_back({{"node", n.name}, {"issue", "empty_mesh"}});
        if (n.type != NodeType::Mesh && has_mesh)
            issues.push_back({{"node", n.name}, {"issue", "non_mesh_node_with_mesh"}});
        rows.push_back({{"name", n.name}, {"type", type_name(n.type)},
                        {"has_mesh", has_mesh}, {"vertices", v}, {"faces", f},
                        {"has_material", n.material >= 0 &&
                                             n.material < (int)s.materials.size()}});
    }
    json counts = json::object();
    for (auto& kv : by_type) counts[kv.first] = kv.second;
    return ok({{"node_count", (int)s.nodes.size()}, {"by_type", counts},
               {"mesh_count", (int)s.meshes.size()},
               {"material_count", (int)s.materials.size()},
               {"total_node_vertices", verts}, {"total_node_faces", faces},
               {"nodes", rows}, {"issues", issues},
               {"issue_count", (int)issues.size()}, {"model", kModel2}},
              "object_type_census_report");
}

ObjectDomainResult transform_inheritance_report_op(const Scene& s, const json& op) {
    std::string err; int root = -1;
    auto idxs = scope_nodes(s, op, root, err);
    if (!err.empty()) return fail("transform_inheritance_report: " + err);
    json rows = json::array();
    int inherited_mirror = 0, inherited_shear = 0;
    for (int i : idxs) {
        const Node& n = s.nodes[(size_t)i];
        bool cyc = false;
        Mat4 w = world_mat(s, i, cyc);
        double local_det = (double)n.scale.x * n.scale.y * n.scale.z;
        double world_det = det3(w);
        double shear = shear_of(w);
        bool mirror_inherited = (local_det > 0 && world_det < 0);
        // Shear source: first ancestor whose world shear exceeds tol.
        std::string shear_source;
        bool c2 = false;
        for (int a : chain_up(s, i, c2)) {
            bool cc = false;
            if (shear_of(world_mat(s, a, cc)) > 1e-4)
                shear_source = s.nodes[(size_t)a].name;
        }
        if (mirror_inherited) ++inherited_mirror;
        if (shear > 1e-4 && shear_source != n.name) ++inherited_shear;
        rows.push_back({{"name", n.name},
                        {"depth", (int)chain_up(s, i, c2).size() - 1},
                        {"local_scale", j3(D3(n.scale))},
                        {"world_axis_lengths",
                         j3({len(col(w, 0)), len(col(w, 1)), len(col(w, 2))})},
                        {"local_determinant", local_det},
                        {"world_determinant", world_det},
                        {"mirrored_world", world_det < 0},
                        {"mirror_inherited", mirror_inherited},
                        {"world_shear", shear},
                        {"shear_source", shear_source},
                        {"cycle", cyc}});
    }
    return ok({{"nodes", rows}, {"inherited_mirror_nodes", inherited_mirror},
               {"inherited_shear_nodes", inherited_shear}, {"model", kModel2}},
              "transform_inheritance_report");
}

ObjectDomainResult object_dependency_report_op(const Scene& s, const json& op) {
    std::string t = target_name(op);
    json rows = json::array(), dangling = json::array();
    for (int i = 0; i < (int)s.nodes.size(); ++i) {
        const Node& n = s.nodes[(size_t)i];
        if (!t.empty() && n.name != t) continue;
        json deps = json::array();
        if (n.parent >= 0) {
            bool valid = n.parent < (int)s.nodes.size();
            deps.push_back({{"kind", "parent"},
                            {"name", valid ? s.nodes[(size_t)n.parent].name : ""},
                            {"valid", valid}});
            if (!valid) dangling.push_back({{"node", n.name}, {"kind", "parent"}});
        }
        if (n.mesh >= 0) {
            bool valid = n.mesh < (int)s.meshes.size();
            deps.push_back({{"kind", "mesh"},
                            {"name", valid ? s.meshes[(size_t)n.mesh].name : ""},
                            {"valid", valid}});
            if (!valid) dangling.push_back({{"node", n.name}, {"kind", "mesh"}});
        }
        if (n.material >= 0) {
            bool valid = n.material < (int)s.materials.size();
            deps.push_back({{"kind", "material"},
                            {"name", valid ? s.materials[(size_t)n.material].name : ""},
                            {"valid", valid}});
            if (!valid) dangling.push_back({{"node", n.name}, {"kind", "material"}});
        }
        int clip_tracks = 0, drivers = 0, constraints = 0, children = 0;
        for (const Clip& c : s.clips)
            for (const Track& tr : c.tracks) if (tr.node == n.name) ++clip_tracks;
        for (const Driver& d : s.drivers)
            if (d.source_node == n.name || d.target_node == n.name) ++drivers;
        for (const Constraint& c : s.constraints)
            if (c.source == n.name || c.target == n.name) ++constraints;
        for (const Node& o : s.nodes) if (o.parent == i) ++children;
        rows.push_back({{"name", n.name}, {"dependencies", deps},
                        {"children", children}, {"clip_tracks", clip_tracks},
                        {"drivers", drivers}, {"constraints", constraints}});
    }
    if (!t.empty() && rows.empty())
        return fail("object_dependency_report: no node '" + t + "'");
    // References naming nodes that do not exist.
    json orphan_refs = json::array();
    auto known = [&](const std::string& nm) { return s.find_node(nm) >= 0; };
    for (const Clip& c : s.clips)
        for (const Track& tr : c.tracks)
            if (!known(tr.node))
                orphan_refs.push_back({{"kind", "clip_track"}, {"clip", c.name},
                                       {"node", tr.node}});
    for (const Driver& d : s.drivers) {
        if (!known(d.source_node))
            orphan_refs.push_back({{"kind", "driver_source"}, {"driver", d.name},
                                   {"node", d.source_node}});
        if (!known(d.target_node))
            orphan_refs.push_back({{"kind", "driver_target"}, {"driver", d.name},
                                   {"node", d.target_node}});
    }
    for (const Constraint& c : s.constraints) {
        if (!known(c.source))
            orphan_refs.push_back({{"kind", "constraint_source"},
                                   {"constraint", c.name}, {"node", c.source}});
        if (!known(c.target))
            orphan_refs.push_back({{"kind", "constraint_target"},
                                   {"constraint", c.name}, {"node", c.target}});
    }
    return ok({{"nodes", rows}, {"dangling", dangling},
               {"dangling_count", (int)dangling.size()},
               {"orphan_references", orphan_refs},
               {"orphan_count", (int)orphan_refs.size()}, {"model", kModel2}},
              "object_dependency_report");
}

ObjectDomainResult pivot_orientation_report_op(const Scene& s, const json& op) {
    std::string t = target_name(op);
    int i = node_index(s, t);
    if (i < 0) return fail("pivot_orientation_report: no node '" + t + "'");
    const Node& n = s.nodes[(size_t)i];
    if (n.mesh < 0 || n.mesh >= (int)s.meshes.size() ||
        s.meshes[(size_t)n.mesh].positions.size() < 4)
        return fail("pivot_orientation_report: '" + t + "' needs a mesh with >=4 vertices");
    bool cyc = false;
    Mat4 w = world_mat(s, i, cyc);
    std::vector<D3> pts;
    D3 mean;
    for (Vec3 p : s.meshes[(size_t)n.mesh].positions) {
        D3 q = D3(transform_point(w, p));
        pts.push_back(q); mean = mean + q;
    }
    mean = mean * (1.0 / (double)pts.size());
    double cov[3][3] = {};
    for (D3 q : pts) {
        D3 d = q - mean;
        for (int a = 0; a < 3; ++a)
            for (int b = 0; b < 3; ++b) cov[a][b] += d[a] * d[b];
    }
    // Power iteration for principal axis (deterministic seed).
    D3 v{1, 0.3, 0.1};
    for (int it = 0; it < 200; ++it) {
        D3 nv{cov[0][0] * v.x + cov[0][1] * v.y + cov[0][2] * v.z,
              cov[1][0] * v.x + cov[1][1] * v.y + cov[1][2] * v.z,
              cov[2][0] * v.x + cov[2][1] * v.y + cov[2][2] * v.z};
        double l = len(nv);
        if (l < 1e-18) break;
        v = nv * (1.0 / l);
    }
    double var_total = cov[0][0] + cov[1][1] + cov[2][2];
    double var_principal = dot(v, {cov[0][0] * v.x + cov[0][1] * v.y + cov[0][2] * v.z,
                                   cov[1][0] * v.x + cov[1][1] * v.y + cov[1][2] * v.z,
                                   cov[2][0] * v.x + cov[2][1] * v.y + cov[2][2] * v.z});
    json angles = json::array();
    double best = 180;
    std::string best_axis;
    const char* names[3] = {"x", "y", "z"};
    for (int a = 0; a < 3; ++a) {
        D3 axis = col(w, a);
        double la = len(axis);
        double ang = 90;
        if (la > 1e-12) {
            double cs = std::min(1.0, std::abs(dot(v, axis)) / la);
            ang = std::acos(cs) * 180.0 / kPi;
        }
        angles.push_back({{"axis", names[a]}, {"angle_deg", ang}});
        if (ang < best) { best = ang; best_axis = names[a]; }
    }
    D3 origin = world_origin(s, i);
    return ok({{"target", t}, {"centroid_world", j3(mean)},
               {"origin_world", j3(origin)},
               {"origin_offset", len(mean - origin)},
               {"principal_axis_world", j3(v)},
               {"principal_variance_fraction",
                var_total > 0 ? var_principal / var_total : 0.0},
               {"axis_angles", angles}, {"closest_axis", best_axis},
               {"closest_axis_angle_deg", best},
               {"aligned", best <= num(op, "tolerance_deg", 5.0)},
               {"model", kModel2}},
              "pivot_orientation_report: " + t);
}

ObjectDomainResult object_proximity_report_op(const Scene& s, const json& op) {
    double near_gap = num(op, "near_gap", 0.5);
    double isolated_gap = num(op, "isolated_gap", 10.0);
    if (near_gap < 0 || isolated_gap <= 0)
        return fail("object_proximity_report: gaps must be near>=0, isolated>0");
    auto idxs = mesh_nodes(s);
    std::vector<Bounds> bs;
    for (int i : idxs) bs.push_back(geometry_bounds(s, {i}));
    json rows = json::array(), near_pairs = json::array();
    int isolated = 0;
    for (size_t a = 0; a < idxs.size(); ++a) {
        double best = 1e300; std::string best_name;
        for (size_t b = 0; b < idxs.size(); ++b) {
            if (a == b) continue;
            double g = aabb_gap(bs[a], bs[b]);
            if (g < best) { best = g; best_name = s.nodes[(size_t)idxs[b]].name; }
            if (a < b && g <= near_gap)
                near_pairs.push_back({{"a", s.nodes[(size_t)idxs[a]].name},
                                      {"b", s.nodes[(size_t)idxs[b]].name},
                                      {"aabb_gap", g}});
        }
        bool iso = idxs.size() > 1 && best > isolated_gap;
        if (iso) ++isolated;
        rows.push_back({{"name", s.nodes[(size_t)idxs[a]].name},
                        {"nearest", best_name},
                        {"nearest_aabb_gap", idxs.size() > 1 ? best : 0.0},
                        {"isolated", iso}});
    }
    return ok({{"mesh_nodes", (int)idxs.size()}, {"nodes", rows},
               {"near_pairs", near_pairs},
               {"near_pair_count", (int)near_pairs.size()},
               {"isolated_count", isolated}, {"model", kModel2}},
              "object_proximity_report");
}

ObjectDomainResult object_alignment_audit_op(const Scene& s, const json& op) {
    std::string err; int root = -1;
    auto idxs = scope_nodes(s, op, root, err);
    if (!err.empty()) return fail("object_alignment_audit: " + err);
    std::vector<D3> pts;
    json names = json::array();
    for (int i : idxs) {
        pts.push_back(world_origin(s, i));
        names.push_back(s.nodes[(size_t)i].name);
    }
    if (pts.size() < 3)
        return fail("object_alignment_audit: needs >=3 nodes in scope");
    D3 mean;
    for (D3 p : pts) mean = mean + p;
    mean = mean * (1.0 / (double)pts.size());
    double cov[3][3] = {};
    for (D3 p : pts) {
        D3 d = p - mean;
        for (int a = 0; a < 3; ++a)
            for (int b = 0; b < 3; ++b) cov[a][b] += d[a] * d[b];
    }
    // Jacobi eigenvalue iteration for symmetric 3x3 (deterministic).
    double a[3][3]; double vec[3][3] = {{1,0,0},{0,1,0},{0,0,1}};
    for (int i = 0; i < 3; ++i) for (int j = 0; j < 3; ++j) a[i][j] = cov[i][j];
    for (int sweep = 0; sweep < 50; ++sweep) {
        int p = 0, q = 1;
        double mx = std::abs(a[0][1]);
        if (std::abs(a[0][2]) > mx) { mx = std::abs(a[0][2]); p = 0; q = 2; }
        if (std::abs(a[1][2]) > mx) { mx = std::abs(a[1][2]); p = 1; q = 2; }
        if (mx < 1e-18) break;
        double theta = 0.5 * std::atan2(2 * a[p][q], a[q][q] - a[p][p]);
        double c = std::cos(theta), sn = std::sin(theta);
        for (int k = 0; k < 3; ++k) {
            double akp = a[k][p], akq = a[k][q];
            a[k][p] = c * akp - sn * akq;
            a[k][q] = sn * akp + c * akq;
        }
        for (int k = 0; k < 3; ++k) {
            double apk = a[p][k], aqk = a[q][k];
            a[p][k] = c * apk - sn * aqk;
            a[q][k] = sn * apk + c * aqk;
            double vkp = vec[k][p], vkq = vec[k][q];
            vec[k][p] = c * vkp - sn * vkq;
            vec[k][q] = sn * vkp + c * vkq;
        }
    }
    std::array<double, 3> eval{a[0][0], a[1][1], a[2][2]};
    std::array<int, 3> order{0, 1, 2};
    std::sort(order.begin(), order.end(),
              [&](int x, int y) { return eval[(size_t)x] > eval[(size_t)y]; });
    double total = eval[0] + eval[1] + eval[2];
    D3 principal{vec[0][order[0]], vec[1][order[0]], vec[2][order[0]]};
    double pl = len(principal);
    if (pl > 0) principal = principal * (1.0 / pl);
    // Spacing along principal axis.
    std::vector<double> proj;
    for (D3 p : pts) proj.push_back(dot(p - mean, principal));
    std::sort(proj.begin(), proj.end());
    std::vector<double> gaps;
    for (size_t i = 1; i < proj.size(); ++i) gaps.push_back(proj[i] - proj[i - 1]);
    double gap_mean = 0, gap_std = 0;
    if (!gaps.empty()) {
        for (double g : gaps) gap_mean += g;
        gap_mean /= (double)gaps.size();
        for (double g : gaps) gap_std += (g - gap_mean) * (g - gap_mean);
        gap_std = std::sqrt(gap_std / (double)gaps.size());
    }
    double tol = num(op, "tolerance", 0.01);
    double frac1 = total > 0 ? eval[(size_t)order[0]] / total : 0;
    double frac2 = total > 0 ? eval[(size_t)order[1]] / total : 0;
    return ok({{"node_count", (int)pts.size()}, {"nodes", names},
               {"centroid_world", j3(mean)},
               {"principal_axis_world", j3(principal)},
               {"variance_fractions",
                json::array({frac1, frac2, total > 0 ? eval[(size_t)order[2]] / total : 0.0})},
               {"collinear", frac1 >= 1.0 - tol},
               {"coplanar", frac1 + frac2 >= 1.0 - tol},
               {"spacing_mean", gap_mean}, {"spacing_std", gap_std},
               {"spacing_cv", gap_mean > 0 ? gap_std / gap_mean : 0.0},
               {"evenly_spaced", gap_mean > 0 && gap_std / gap_mean <= tol},
               {"model", kModel2}},
              "object_alignment_audit");
}

ObjectDomainResult export_manifest_report_op(const Scene& s, const json& op) {
    std::string err; int root = -1;
    auto idxs = scope_nodes(s, op, root, err);
    if (!err.empty()) return fail("export_manifest_report: " + err);
    std::set<int> meshes, materials, textures;
    json issues = json::array();
    long long verts = 0, faces = 0;
    int mesh_node_count = 0, cameras = 0, lights = 0, bones = 0;
    for (int i : idxs) {
        const Node& n = s.nodes[(size_t)i];
        if (n.type == NodeType::Camera) ++cameras;
        if (n.type == NodeType::Light) ++lights;
        if (n.type == NodeType::Bone) ++bones;
        if (n.mesh >= 0) {
            if (n.mesh < (int)s.meshes.size()) {
                meshes.insert(n.mesh); ++mesh_node_count;
                verts += (long long)s.meshes[(size_t)n.mesh].positions.size();
                faces += (long long)s.meshes[(size_t)n.mesh].faces.size();
            } else
                issues.push_back({{"node", n.name}, {"issue", "invalid_mesh_ref"}});
        }
        if (n.material >= 0) {
            if (n.material < (int)s.materials.size()) {
                materials.insert(n.material);
                const Material& m = s.materials[(size_t)n.material];
                for (int t : {m.tex_base_color, m.tex_metallic_roughness,
                              m.tex_normal, m.tex_occlusion, m.tex_emissive})
                    if (t >= 0) {
                        if (t < (int)s.textures.size()) textures.insert(t);
                        else issues.push_back({{"node", n.name},
                                               {"issue", "invalid_texture_ref"}});
                    }
            } else
                issues.push_back({{"node", n.name}, {"issue", "invalid_material_ref"}});
        }
        if (n.type == NodeType::Mesh && n.material < 0)
            issues.push_back({{"node", n.name}, {"issue", "mesh_without_material"}});
    }
    long long tex_bytes = 0;
    for (int t : textures) tex_bytes += (long long)s.textures[(size_t)t].bytes.size();
    Bounds b = geometry_bounds(s, idxs);
    // Stated estimate: 32 B/vertex + 12 B/face + texture bytes.
    long long estimate = verts * 32 + faces * 12 + tex_bytes;
    return ok({{"scope_nodes", (int)idxs.size()}, {"mesh_nodes", mesh_node_count},
               {"unique_meshes", (int)meshes.size()},
               {"unique_materials", (int)materials.size()},
               {"unique_textures", (int)textures.size()},
               {"cameras", cameras}, {"lights", lights}, {"bones", bones},
               {"vertices", verts}, {"faces", faces},
               {"texture_bytes", tex_bytes},
               {"estimated_payload_bytes", estimate},
               {"bounds", bounds_json(b)}, {"issues", issues},
               {"ready", issues.empty()}, {"model", kModel2}},
              "export_manifest_report");
}

ObjectDomainResult light_probe_coverage_report_op(const Scene& s, const json& op) {
    // Declared probe points: op.points [[x,y,z],...] or grid over bounds.
    std::vector<D3> probes;
    if (op.contains("points") && op["points"].is_array()) {
        for (auto& p : op["points"])
            if (p.is_array() && p.size() == 3)
                probes.push_back({p[0].get<double>(), p[1].get<double>(),
                                  p[2].get<double>()});
    }
    if (probes.empty()) {
        Bounds b = geometry_bounds(s, mesh_nodes(s));
        if (!b.any) return fail("light_probe_coverage_report: no points and no geometry");
        int n = (int)num(op, "grid", 3);
        if (n < 2 || n > 16) return fail("light_probe_coverage_report: grid 2..16");
        for (int i = 0; i < n; ++i)
            for (int j = 0; j < n; ++j)
                for (int k = 0; k < n; ++k)
                    probes.push_back({b.lo.x + b.size().x * i / (n - 1),
                                      b.lo.y + b.size().y * j / (n - 1),
                                      b.lo.z + b.size().z * k / (n - 1)});
    }
    double threshold = num(op, "threshold", 0.01);
    json rows = json::array();
    int covered = 0, light_count = 0;
    double sum = 0, mn = 1e300, mx = 0;
    for (D3 p : probes) {
        double total = 0;
        std::string dominant; double dom = -1;
        for (int i = 0; i < (int)s.nodes.size(); ++i) {
            const Node& n = s.nodes[(size_t)i];
            if (n.type != NodeType::Light) continue;
            double contrib = 0;
            D3 lp = world_origin(s, i);
            if (n.light == LightType::Sun) {
                contrib = n.light_intensity;
            } else {
                double d = len(p - lp);
                if (n.light_range > 0 && d > n.light_range) continue;
                contrib = n.light_intensity / std::max(1e-6, d * d);
                if (n.light == LightType::Spot) {
                    bool cyc = false;
                    Mat4 w = world_mat(s, i, cyc);
                    D3 axis = col(w, 2) * -1.0;
                    double la = len(axis);
                    double cs = (la > 0 && d > 0)
                                    ? dot(axis, p - lp) / (la * d) : 1.0;
                    double half = n.light_angle_deg * 0.5 * kPi / 180.0;
                    if (cs < std::cos(half)) contrib = 0;
                }
            }
            total += contrib;
            if (contrib > dom) { dom = contrib; dominant = n.name; }
        }
        bool cov = total >= threshold;
        if (cov) ++covered;
        sum += total; mn = std::min(mn, total); mx = std::max(mx, total);
        rows.push_back({{"point", j3(p)}, {"irradiance_estimate", total},
                        {"dominant_light", dominant}, {"covered", cov}});
    }
    for (const Node& n : s.nodes) if (n.type == NodeType::Light) ++light_count;
    return ok({{"lights", light_count}, {"probes", rows},
               {"probe_count", (int)probes.size()},
               {"covered_count", covered},
               {"coverage_fraction",
                probes.empty() ? 0.0 : (double)covered / (double)probes.size()},
               {"mean_irradiance", probes.empty() ? 0.0 : sum / (double)probes.size()},
               {"min_irradiance", probes.empty() ? 0.0 : mn},
               {"max_irradiance", mx}, {"model", kModel2}},
              "light_probe_coverage_report");
}

ObjectDomainResult instance_realize_solve_op(Scene& s, const json& op) {
    (void)op;
    std::map<int, std::vector<int>> users;
    for (int i = 0; i < (int)s.nodes.size(); ++i) {
        int m = s.nodes[(size_t)i].mesh;
        if (m >= 0 && m < (int)s.meshes.size()) users[m].push_back(i);
    }
    Bounds before = geometry_bounds(s, mesh_nodes(s));
    json realized = json::array();
    long long copied = 0;
    for (auto& kv : users) {
        if (kv.second.size() < 2) continue;
        // First user keeps the original; the rest get copies.
        for (size_t k = 1; k < kv.second.size(); ++k) {
            int i = kv.second[k];
            Mesh copy = s.meshes[(size_t)kv.first];
            copy.name = copy.name + " (" + s.nodes[(size_t)i].name + ")";
            copied += (long long)copy.positions.size();
            s.meshes.push_back(std::move(copy));
            s.nodes[(size_t)i].mesh = (int)s.meshes.size() - 1;
            realized.push_back(s.nodes[(size_t)i].name);
        }
    }
    Bounds after = geometry_bounds(s, mesh_nodes(s));
    double deviation = 0;
    if (before.any && after.any)
        deviation = std::max(len(before.lo - after.lo), len(before.hi - after.hi));
    return ok({{"realized_nodes", realized},
               {"realized_count", (int)realized.size()},
               {"vertices_copied", copied},
               {"bounds_deviation", deviation}, {"model", kModel2}},
              "instance_realize_solve: " + std::to_string(realized.size()));
}

ObjectDomainResult object_scale_bake_solve_op(Scene& s, const json& op) {
    std::string t = target_name(op);
    int i = node_index(s, t);
    if (i < 0) return fail("object_scale_bake_solve: no node '" + t + "'");
    Node& n = s.nodes[(size_t)i];
    if (n.mesh < 0 || n.mesh >= (int)s.meshes.size())
        return fail("object_scale_bake_solve: '" + t + "' has no mesh");
    int users = 0;
    for (const Node& o : s.nodes) if (o.mesh == n.mesh) ++users;
    if (users > 1)
        return fail("object_scale_bake_solve: mesh shared by " +
                    std::to_string(users) + " nodes; realize/unshare first");
    if (std::abs(n.scale.x) < 1e-9f || std::abs(n.scale.y) < 1e-9f ||
        std::abs(n.scale.z) < 1e-9f)
        return fail("object_scale_bake_solve: zero scale cannot be baked");
    Bounds before = geometry_bounds(s, {i});
    D3 sc(n.scale);
    Mesh& m = s.meshes[(size_t)n.mesh];
    for (Vec3& p : m.positions)
        p = {(float)(p.x * sc.x), (float)(p.y * sc.y), (float)(p.z * sc.z)};
    for (ShapeKey& sk : m.shapes)
        for (Vec3& p : sk.delta)
            p = {(float)(p.x * sc.x), (float)(p.y * sc.y), (float)(p.z * sc.z)};
    bool winding = (sc.x * sc.y * sc.z) < 0;
    if (winding)
        for (Face& f : m.faces) std::reverse(f.v.begin(), f.v.end());
    for (CornerAttr& ca : m.corner_attr) {
        D3 nn{ca.n.x / sc.x, ca.n.y / sc.y, ca.n.z / sc.z};
        double l = len(nn);
        if (l > 1e-12) ca.n = (nn * (1.0 / l)).to_vec3();
    }
    m.lods.clear(); m.lod = 0;
    mesh_sync_render(m);
    n.scale = {1, 1, 1};
    Bounds after = geometry_bounds(s, {i});
    double deviation = 0;
    if (before.any && after.any)
        deviation = std::max(len(before.lo - after.lo), len(before.hi - after.hi));
    return ok({{"target", t}, {"baked_scale", j3(sc)},
               {"winding_reversed", winding},
               {"bounds_deviation", deviation}, {"model", kModel2}},
              "object_scale_bake_solve: " + t);
}

ObjectDomainResult transform_reset_solve_op(Scene& s, const json& op) {
    std::string t = target_name(op);
    int i = node_index(s, t);
    if (i < 0) return fail("transform_reset_solve: no node '" + t + "'");
    bool loc = boolean(op, "location", true);
    bool rot = boolean(op, "rotation", true);
    bool scl = boolean(op, "scale", true);
    bool dry = boolean(op, "dry_run", false);
    if (!loc && !rot && !scl)
        return fail("transform_reset_solve: nothing selected to reset");
    Node& n = s.nodes[(size_t)i];
    D3 before_origin = world_origin(s, i);
    Bounds before = geometry_bounds(s, subtree(s, i));
    Node saved = n;
    if (loc) n.translation = {0, 0, 0};
    if (rot) n.rotation_deg = {0, 0, 0};
    if (scl) n.scale = {1, 1, 1};
    D3 after_origin = world_origin(s, i);
    Bounds after = geometry_bounds(s, subtree(s, i));
    double bounds_shift = 0;
    if (before.any && after.any)
        bounds_shift = len(after.center() - before.center());
    json data = {{"target", t}, {"dry_run", dry},
                 {"reset", {{"location", loc}, {"rotation", rot}, {"scale", scl}}},
                 {"origin_before", j3(before_origin)},
                 {"origin_after", j3(after_origin)},
                 {"origin_displacement", len(after_origin - before_origin)},
                 {"bounds_center_shift", bounds_shift}, {"model", kModel2}};
    if (dry) n = saved;
    return ok(data, std::string("transform_reset_solve: ") + t +
                        (dry ? " (dry run)" : ""));
}

ObjectDomainResult object_grid_snap_solve_op(Scene& s, const json& op) {
    double grid = num(op, "grid", 1.0);
    if (grid <= 0) return fail("object_grid_snap_solve: grid must be > 0");
    std::string err; int root = -1;
    auto idxs = scope_nodes(s, op, root, err);
    if (!err.empty()) return fail("object_grid_snap_solve: " + err);
    if (root < 0 && !boolean(op, "all", false))
        return fail("object_grid_snap_solve: name a target or pass all=true");
    json rows = json::array();
    double max_move = 0;
    int moved = 0;
    for (int i : idxs) {
        if (root >= 0 && i != root && !boolean(op, "subtree", false)) continue;
        D3 origin = world_origin(s, i);
        D3 snapped{std::round(origin.x / grid) * grid,
                   std::round(origin.y / grid) * grid,
                   std::round(origin.z / grid) * grid};
        D3 delta = snapped - origin;
        double dist = len(delta);
        if (dist > 1e-9) {
            std::string merr;
            if (!move_world(s, i, delta, merr))
                return fail("object_grid_snap_solve: " +
                            s.nodes[(size_t)i].name + ": " + merr);
            ++moved;
            max_move = std::max(max_move, dist);
        }
        rows.push_back({{"name", s.nodes[(size_t)i].name},
                        {"origin_before", j3(origin)},
                        {"origin_after", j3(world_origin(s, i))},
                        {"moved", dist}});
    }
    return ok({{"grid", grid}, {"nodes", rows}, {"moved_count", moved},
               {"max_move", max_move}, {"model", kModel2}},
              "object_grid_snap_solve");
}

ObjectDomainResult object_copy_transform_solve_op(Scene& s, const json& op) {
    std::string src_name = str(op, "source");
    if (src_name.empty()) src_name = str(op, "other");
    std::string t = target_name(op);
    int src = node_index(s, src_name);
    int dst = node_index(s, t);
    if (src < 0) return fail("object_copy_transform_solve: no source '" + src_name + "'");
    if (dst < 0) return fail("object_copy_transform_solve: no target '" + t + "'");
    if (src == dst) return fail("object_copy_transform_solve: source == target");
    bool loc = boolean(op, "location", true);
    bool rot = boolean(op, "rotation", true);
    bool scl = boolean(op, "scale", true);
    const Node& sn = s.nodes[(size_t)src];
    Node& dn = s.nodes[(size_t)dst];
    json before = {{"translation", j3(D3(dn.translation))},
                   {"rotation_deg", j3(D3(dn.rotation_deg))},
                   {"scale", j3(D3(dn.scale))}};
    if (loc) dn.translation = sn.translation;
    if (rot) dn.rotation_deg = sn.rotation_deg;
    if (scl) dn.scale = sn.scale;
    return ok({{"target", t}, {"source", src_name},
               {"copied", {{"location", loc}, {"rotation", rot}, {"scale", scl}}},
               {"before", before},
               {"after", {{"translation", j3(D3(dn.translation))},
                          {"rotation_deg", j3(D3(dn.rotation_deg))},
                          {"scale", j3(D3(dn.scale))}}},
               {"world_origin_after", j3(world_origin(s, dst))},
               {"model", kModel2}},
              "object_copy_transform_solve: " + src_name + " -> " + t);
}

ObjectDomainResult object_round2_audit_op(const Scene& s, const json& op) {
    json issues = json::array();
    auto census = object_type_census_report_op(s, op);
    for (auto& x : census.data["issues"]) issues.push_back(x);
    auto dep = object_dependency_report_op(s, json::object());
    for (auto& x : dep.data["dangling"])
        issues.push_back({{"node", x["node"]}, {"issue", "dangling_" + x["kind"].get<std::string>()}});
    for (auto& x : dep.data["orphan_references"])
        issues.push_back({{"node", x["node"]}, {"issue", "orphan_" + x["kind"].get<std::string>()}});
    auto manifest = export_manifest_report_op(s, json::object());
    for (auto& x : manifest.data["issues"]) issues.push_back(x);
    auto prox = object_proximity_report_op(s, op);
    auto inherit = transform_inheritance_report_op(s, json::object());
    return ok({{"issues", issues}, {"issue_count", (int)issues.size()},
               {"clean", issues.empty()},
               {"inherited_mirror_nodes", inherit.data["inherited_mirror_nodes"]},
               {"inherited_shear_nodes", inherit.data["inherited_shear_nodes"]},
               {"near_pair_count", prox.data["near_pair_count"]},
               {"isolated_count", prox.data["isolated_count"]},
               {"export_ready", manifest.data["ready"]},
               {"model", kModel2}},
              "object_round2_audit: " + std::to_string(issues.size()) + " issues");
}

ObjectDomainResult object_round2_repair_pass_op(Scene& s, const json& op) {
    double grid = num(op, "grid", 1.0);
    double snap_tol = num(op, "snap_tolerance", 0.05);
    if (grid <= 0 || snap_tol < 0)
        return fail("object_round2_repair_pass: grid>0, snap_tolerance>=0");
    auto before = object_round2_audit_op(s, op);
    json actions = json::array(), unrepaired = json::array();
    // 1. Realize shared meshes so later per-object repairs are safe.
    if (boolean(op, "realize_instances", true)) {
        auto r = instance_realize_solve_op(s, json::object());
        if (r.data.value("realized_count", 0) > 0)
            actions.push_back({{"action", "realize_instances"},
                               {"count", r.data["realized_count"]},
                               {"bounds_deviation", r.data["bounds_deviation"]}});
    }
    // 2. Snap near-grid origins (only within declared tolerance).
    for (int i = 0; i < (int)s.nodes.size(); ++i) {
        if (s.nodes[(size_t)i].parent >= 0) continue;  // roots only, stated
        D3 origin = world_origin(s, i);
        D3 snapped{std::round(origin.x / grid) * grid,
                   std::round(origin.y / grid) * grid,
                   std::round(origin.z / grid) * grid};
        double dist = len(snapped - origin);
        if (dist > 1e-9 && dist <= snap_tol) {
            std::string merr;
            if (move_world(s, i, snapped - origin, merr))
                actions.push_back({{"node", s.nodes[(size_t)i].name},
                                   {"action", "grid_snap"}, {"moved", dist}});
            else
                unrepaired.push_back({{"node", s.nodes[(size_t)i].name},
                                      {"issue", "grid_snap"}, {"reason", merr}});
        }
    }
    // 3. Bake non-unit scale on single-user mesh roots when asked.
    if (boolean(op, "bake_scale", false)) {
        for (int i = 0; i < (int)s.nodes.size(); ++i) {
            const Node& n = s.nodes[(size_t)i];
            if (n.mesh < 0) continue;
            if (std::abs(n.scale.x - 1) < 1e-6f &&
                std::abs(n.scale.y - 1) < 1e-6f &&
                std::abs(n.scale.z - 1) < 1e-6f) continue;
            auto r = object_scale_bake_solve_op(s, json{{"target", n.name}});
            if (r.ok)
                actions.push_back({{"node", n.name}, {"action", "bake_scale"},
                                   {"bounds_deviation", r.data["bounds_deviation"]}});
            else
                unrepaired.push_back({{"node", n.name}, {"issue", "bake_scale"},
                                      {"reason", r.message}});
        }
    }
    auto after = object_round2_audit_op(s, op);
    return ok({{"actions", actions}, {"action_count", (int)actions.size()},
               {"unrepaired", unrepaired},
               {"issues_before", before.data["issue_count"]},
               {"issues_after", after.data["issue_count"]},
               {"model", kModel2}},
              "object_round2_repair_pass: " + std::to_string(actions.size()) +
                  " actions");
}


}  // namespace kiln
