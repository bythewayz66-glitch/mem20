#include "cam.hpp"

#include "scene.hpp"
#include "solid.hpp"

#include <algorithm>
#include <cmath>
#include <functional>
#include <tuple>
#include <map>
#include <set>
#include <utility>

namespace kiln {
namespace {

using nlohmann::json;

constexpr double kPi = 3.14159265358979323846;

CamResult fail(const std::string& msg) {
    CamResult r;
    r.ok = false;
    r.message = msg;
    return r;
}
CamResult ok_result(const std::string& msg, json data) {
    CamResult r;
    r.message = msg;
    r.data = std::move(data);
    return r;
}

std::string str_of(const json& op, const char* key, const std::string& dflt = "") {
    if (op.contains(key) && op[key].is_string()) return op[key].get<std::string>();
    return dflt;
}
double num_of(const json& op, const char* key, double dflt) {
    if (op.contains(key) && op[key].is_number()) return op[key].get<double>();
    return dflt;
}
int int_of(const json& op, const char* key, int dflt) {
    if (op.contains(key) && op[key].is_number()) return op[key].get<int>();
    return dflt;
}
bool bool_of(const json& op, const char* key, bool dflt) {
    if (op.contains(key) && op[key].is_boolean()) return op[key].get<bool>();
    return dflt;
}

// Double-precision point for measurement; scene positions are float.
struct P {
    double x = 0, y = 0, z = 0;
    P() = default;
    P(double x_, double y_, double z_) : x(x_), y(y_), z(z_) {}
    explicit P(Vec3 v) : x(v.x), y(v.y), z(v.z) {}
    P operator+(const P& o) const { return {x + o.x, y + o.y, z + o.z}; }
    P operator-(const P& o) const { return {x - o.x, y - o.y, z - o.z}; }
    P operator*(double s) const { return {x * s, y * s, z * s}; }
    double operator[](int i) const { return i == 0 ? x : (i == 1 ? y : z); }
};
double dot(const P& a, const P& b) { return a.x * b.x + a.y * b.y + a.z * b.z; }
P cross(const P& a, const P& b) {
    return {a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x};
}
double length(const P& a) { return std::sqrt(dot(a, a)); }
P norm(const P& a) {
    const double l = length(a);
    return l > 1e-300 ? a * (1.0 / l) : P{};
}
json p_json(const P& p) { return json::array({p.x, p.y, p.z}); }

// ---------------------------------------------------------------- profile

struct Profile {
    std::string name = "fdm_0.4";
    bool resin = false;
    double unit_mm = 100.0;      // millimetres per scene unit
    double nozzle_mm = 0.4;
    double layer_mm = 0.2;
    double min_wall_mm = 0.8;
    double overhang_deg = 45.0;
    double bed_mm[3] = {220.0, 250.0, 220.0};  // x, y(height), z
    double density_g_cm3 = 1.24;               // PLA
    double cost_per_kg = 20.0;
    double infill = 0.2;
    double speed_mm_s = 50.0;
    double line_width_mm = 0.45;
    int perimeters = 3;
    double exposure_s = 2.0;  // resin per layer
    double lift_s = 6.0;      // resin per layer
    double min_wall_units() const { return min_wall_mm / unit_mm; }
    double layer_units() const { return layer_mm / unit_mm; }
};

bool parse_profile(const json& op, Profile& pr, std::string& err) {
    const std::string name = str_of(op, "profile", "fdm_0.4");
    pr.name = name;
    if (name == "fdm_0.4" || name == "fdm") {
        // defaults above
    } else if (name == "fdm_0.6") {
        pr.nozzle_mm = 0.6; pr.layer_mm = 0.3; pr.min_wall_mm = 1.2;
        pr.line_width_mm = 0.65;
    } else if (name == "fdm_0.25") {
        pr.nozzle_mm = 0.25; pr.layer_mm = 0.12; pr.min_wall_mm = 0.5;
        pr.line_width_mm = 0.28; pr.speed_mm_s = 40.0;
    } else if (name == "resin") {
        pr.resin = true; pr.nozzle_mm = 0.05; pr.layer_mm = 0.05;
        pr.min_wall_mm = 0.4; pr.line_width_mm = 0.05;
        pr.bed_mm[0] = 130.0; pr.bed_mm[1] = 160.0; pr.bed_mm[2] = 80.0;
        pr.density_g_cm3 = 1.1; pr.cost_per_kg = 40.0; pr.infill = 1.0;
    } else {
        err = "unknown printer profile '" + name +
              "' (known: fdm_0.4, fdm_0.6, fdm_0.25, resin)";
        return false;
    }
    pr.unit_mm = num_of(op, "unit_mm", pr.unit_mm);
    pr.nozzle_mm = num_of(op, "nozzle_mm", pr.nozzle_mm);
    pr.layer_mm = num_of(op, "layer_mm", num_of(op, "layer_height_mm", pr.layer_mm));
    pr.min_wall_mm = num_of(op, "min_wall_mm", pr.min_wall_mm);
    if (op.contains("min_wall") && op["min_wall"].is_number())
        pr.min_wall_mm = op["min_wall"].get<double>() * pr.unit_mm;
    pr.overhang_deg = num_of(op, "overhang_angle_deg", pr.overhang_deg);
    pr.density_g_cm3 = num_of(op, "density_g_cm3", pr.density_g_cm3);
    pr.cost_per_kg = num_of(op, "cost_per_kg", pr.cost_per_kg);
    pr.infill = num_of(op, "infill", pr.infill);
    pr.speed_mm_s = num_of(op, "print_speed_mm_s", pr.speed_mm_s);
    pr.line_width_mm = num_of(op, "line_width_mm", pr.line_width_mm);
    pr.perimeters = int_of(op, "perimeters", pr.perimeters);
    pr.exposure_s = num_of(op, "exposure_s", pr.exposure_s);
    pr.lift_s = num_of(op, "lift_s", pr.lift_s);
    if (op.contains("bed_mm") && op["bed_mm"].is_array() &&
        op["bed_mm"].size() == 3) {
        for (int i = 0; i < 3; ++i)
            if (op["bed_mm"][i].is_number())
                pr.bed_mm[i] = op["bed_mm"][i].get<double>();
    }
    auto bad = [&](const char* what, double v, double lo, double hi) {
        if (v < lo || v > hi) {
            err = std::string(what) + " out of range [" + std::to_string(lo) +
                  ", " + std::to_string(hi) + "]: " + std::to_string(v);
            return true;
        }
        return false;
    };
    if (bad("unit_mm", pr.unit_mm, 1e-6, 1e7) ||
        bad("nozzle_mm", pr.nozzle_mm, 0.01, 5.0) ||
        bad("layer_mm", pr.layer_mm, 0.01, 2.0) ||
        bad("min_wall_mm", pr.min_wall_mm, 0.0, 50.0) ||
        bad("overhang_angle_deg", pr.overhang_deg, 1.0, 89.0) ||
        bad("infill", pr.infill, 0.0, 1.0) ||
        bad("density_g_cm3", pr.density_g_cm3, 0.1, 20.0) ||
        bad("print_speed_mm_s", pr.speed_mm_s, 1.0, 1000.0))
        return false;
    for (int i = 0; i < 3; ++i)
        if (bad("bed_mm", pr.bed_mm[i], 1.0, 5000.0)) return false;
    if (pr.perimeters < 1 || pr.perimeters > 20) {
        err = "perimeters out of range [1, 20]";
        return false;
    }
    return true;
}

json profile_json(const Profile& pr) {
    return {{"profile", pr.name},
            {"resin", pr.resin},
            {"unit_mm", pr.unit_mm},
            {"nozzle_mm", pr.nozzle_mm},
            {"layer_mm", pr.layer_mm},
            {"min_wall_mm", pr.min_wall_mm},
            {"overhang_angle_deg", pr.overhang_deg},
            {"bed_mm", json::array({pr.bed_mm[0], pr.bed_mm[1], pr.bed_mm[2]})},
            {"density_g_cm3", pr.density_g_cm3},
            {"cost_per_kg", pr.cost_per_kg},
            {"infill", pr.infill}};
}

// ------------------------------------------------------------------- part

struct Tri {
    P a, b, c;
    P normal;     // unit, outward by winding
    double area = 0;
    P centroid;
};

struct Part {
    int node = -1;
    std::string name;
    Mesh world;               // positions in world space, faces copied
    std::vector<Tri> tris;
    P bmin, bmax;
    double volume = 0;        // signed, scene units^3
    double area = 0;
};

Part make_part(const Scene& s, int node_idx) {
    Part part;
    part.node = node_idx;
    const Node& n = s.nodes[static_cast<size_t>(node_idx)];
    part.name = n.name;
    const Mesh& m = s.meshes[static_cast<size_t>(n.mesh)];
    part.world = m;
    const Mat4 mw = s.world_matrix(node_idx);
    part.world.positions.clear();
    part.bmin = {1e300, 1e300, 1e300};
    part.bmax = {-1e300, -1e300, -1e300};
    for (const Vec3& v : m.positions) {
        const Vec3 w = transform_point(mw, v);
        part.world.positions.push_back(w);
        part.bmin.x = std::min(part.bmin.x, static_cast<double>(w.x));
        part.bmin.y = std::min(part.bmin.y, static_cast<double>(w.y));
        part.bmin.z = std::min(part.bmin.z, static_cast<double>(w.z));
        part.bmax.x = std::max(part.bmax.x, static_cast<double>(w.x));
        part.bmax.y = std::max(part.bmax.y, static_cast<double>(w.y));
        part.bmax.z = std::max(part.bmax.z, static_cast<double>(w.z));
    }
    if (part.world.positions.empty()) { part.bmin = {}; part.bmax = {}; }
    for (const Face& f : m.faces) {
        if (f.v.size() < 3) continue;
        const P a(part.world.positions[f.v[0]]);
        for (size_t k = 1; k + 1 < f.v.size(); ++k) {
            Tri t;
            t.a = a;
            t.b = P(part.world.positions[f.v[k]]);
            t.c = P(part.world.positions[f.v[k + 1]]);
            const P cr = cross(t.b - t.a, t.c - t.a);
            t.area = 0.5 * length(cr);
            t.normal = norm(cr);
            t.centroid = (t.a + t.b + t.c) * (1.0 / 3.0);
            part.area += t.area;
            part.volume += dot(t.a, cross(t.b, t.c)) / 6.0;
            part.tris.push_back(t);
        }
    }
    return part;
}

bool is_support_name(const std::string& name) {
    return name.rfind("Support_", 0) == 0;
}

// Resolve parts: explicit "target"/"targets", else every mesh node
// (generated supports excluded unless include_supports). Named refusal
// for unknown or mesh-less targets.
bool resolve_parts(const Scene& s, const json& op, std::vector<Part>& out,
                   std::string& err, bool single = false) {
    std::vector<std::string> names;
    if (op.contains("targets") && op["targets"].is_array()) {
        for (const auto& t : op["targets"])
            if (t.is_string()) names.push_back(t.get<std::string>());
    }
    const std::string target = str_of(op, "target");
    if (!target.empty()) names.push_back(target);
    if (!names.empty()) {
        for (const std::string& name : names) {
            const int idx = s.find_node(name);
            if (idx < 0) { err = "no node named '" + name + "'"; return false; }
            const Node& n = s.nodes[static_cast<size_t>(idx)];
            if (n.mesh < 0 || n.mesh >= static_cast<int>(s.meshes.size())) {
                err = "node '" + name + "' has no mesh";
                return false;
            }
            out.push_back(make_part(s, idx));
            if (single) break;
        }
        return true;
    }
    const bool include_supports = bool_of(op, "include_supports", false);
    for (size_t i = 0; i < s.nodes.size(); ++i) {
        const Node& n = s.nodes[i];
        if (n.mesh < 0 || n.mesh >= static_cast<int>(s.meshes.size())) continue;
        if (!include_supports && is_support_name(n.name)) continue;
        out.push_back(make_part(s, static_cast<int>(i)));
        if (single) break;
    }
    if (out.empty()) {
        err = "scene has no mesh part to manufacture";
        return false;
    }
    return true;
}

bool resolve_one(const Scene& s, const json& op, Part& out, std::string& err) {
    std::vector<Part> parts;
    if (!resolve_parts(s, op, parts, err, true)) return false;
    out = std::move(parts[0]);
    return true;
}

ManufactureReport check_part(const Part& part, const Profile& pr,
                             double max_overhang_fraction = -1.0,
                             bool allow_voids = false) {
    ManufactureThresholds th;
    th.min_wall = pr.min_wall_units();
    th.max_overhang_fraction = max_overhang_fraction;
    th.overhang_angle_deg = pr.overhang_deg;
    th.build_dir = Vec3{0, 1, 0};
    th.allow_voids = allow_voids;
    return mesh_manufacture_check(part.world, th);
}

// Ray vs triangle (Moeller-Trumbore). Returns t > eps or -1.
double ray_tri(const P& o, const P& d, const Tri& t) {
    const P e1 = t.b - t.a, e2 = t.c - t.a;
    const P pv = cross(d, e2);
    const double det = dot(e1, pv);
    if (std::abs(det) < 1e-14) return -1;
    const double inv = 1.0 / det;
    const P tv = o - t.a;
    const double u = dot(tv, pv) * inv;
    if (u < -1e-9 || u > 1.0 + 1e-9) return -1;
    const P qv = cross(tv, e1);
    const double v = dot(d, qv) * inv;
    if (v < -1e-9 || u + v > 1.0 + 1e-9) return -1;
    const double tt = dot(e2, qv) * inv;
    return tt > 1e-9 ? tt : -1;
}

double ray_first_hit(const Part& part, const P& o, const P& d) {
    double best = -1;
    for (const Tri& t : part.tris) {
        const double hit = ray_tri(o, d, t);
        if (hit > 0 && (best < 0 || hit < best)) best = hit;
    }
    return best;
}

// Point-in-part by ray parity along +X (odd crossings = inside).
bool point_inside(const Part& part, const P& p) {
    int crossings = 0;
    // Slightly jittered direction: an axis ray through exact vertices or
    // cap planes double-counts crossings and flips parity.
    const P d = norm(P{1, 0.0013, 0.0007});
    for (const Tri& t : part.tris)
        if (ray_tri(p, d, t) > 0) ++crossings;
    return crossings % 2 == 1;
}

// Distance from point to triangle (Ericson, Real-Time Collision Detection).
double point_tri_dist(const P& p, const Tri& t, P* closest = nullptr) {
    const P ab = t.b - t.a, ac = t.c - t.a, ap = p - t.a;
    const double d1 = dot(ab, ap), d2 = dot(ac, ap);
    P q;
    if (d1 <= 0 && d2 <= 0) {
        q = t.a;
    } else {
        const P bp = p - t.b;
        const double d3 = dot(ab, bp), d4 = dot(ac, bp);
        if (d3 >= 0 && d4 <= d3) {
            q = t.b;
        } else {
            const double vc = d1 * d4 - d3 * d2;
            if (vc <= 0 && d1 >= 0 && d3 <= 0) {
                q = t.a + ab * (d1 / (d1 - d3));
            } else {
                const P cp = p - t.c;
                const double d5 = dot(ab, cp), d6 = dot(ac, cp);
                if (d6 >= 0 && d5 <= d6) {
                    q = t.c;
                } else {
                    const double vb = d5 * d2 - d1 * d6;
                    if (vb <= 0 && d2 >= 0 && d6 <= 0) {
                        q = t.a + ac * (d2 / (d2 - d6));
                    } else {
                        const double va = d3 * d6 - d5 * d4;
                        if (va <= 0 && (d4 - d3) >= 0 && (d5 - d6) >= 0) {
                            const double w = (d4 - d3) / ((d4 - d3) + (d5 - d6));
                            q = t.b + (t.c - t.b) * w;
                        } else {
                            const double denom = 1.0 / (va + vb + vc);
                            q = t.a + ab * (vb * denom) + ac * (vc * denom);
                        }
                    }
                }
            }
        }
    }
    if (closest) *closest = q;
    return length(p - q);
}

double point_part_dist(const Part& part, const P& p) {
    double best = 1e300;
    for (const Tri& t : part.tris) best = std::min(best, point_tri_dist(p, t));
    return best;
}

// Wall-thickness samples: inward ray from sampled triangle centroids.
struct WallSamples {
    std::vector<double> thickness;  // scene units, sorted
    std::vector<std::pair<double, P>> thinnest;  // ascending, capped
    int missed = 0;
};
WallSamples wall_samples(const Part& part, int max_samples = 2000) {
    WallSamples ws;
    const size_t n = part.tris.size();
    const size_t stride = n > static_cast<size_t>(max_samples)
                              ? (n + max_samples - 1) / max_samples : 1;
    std::vector<std::pair<double, P>> all;
    for (size_t i = 0; i < n; i += stride) {
        const Tri& t = part.tris[i];
        if (t.area <= 0) continue;
        const P origin = t.centroid - t.normal * 1e-7;
        const double hit = ray_first_hit(part, origin, t.normal * -1.0);
        if (hit > 0) {
            all.push_back({hit + 1e-7, t.centroid});
            ws.thickness.push_back(hit + 1e-7);
        } else {
            ++ws.missed;
        }
    }
    std::sort(ws.thickness.begin(), ws.thickness.end());
    std::sort(all.begin(), all.end(),
              [](const auto& a, const auto& b) { return a.first < b.first; });
    for (size_t i = 0; i < all.size() && i < 5; ++i) ws.thinnest.push_back(all[i]);
    return ws;
}
double percentile(const std::vector<double>& sorted, double q) {
    if (sorted.empty()) return 0;
    const double idx = q * static_cast<double>(sorted.size() - 1);
    const size_t lo = static_cast<size_t>(std::floor(idx));
    const size_t hi = std::min(lo + 1, sorted.size() - 1);
    return sorted[lo] + (sorted[hi] - sorted[lo]) * (idx - lo);
}

// Overhang measurement against +Y build direction, same definition as
// the solid kernel: normal.y < -cos(overhang_angle), base faces (at the
// part's lowest level) reported separately.
struct Overhang {
    double area = 0, fraction = 0, base_area = 0;
    std::vector<const Tri*> faces;
};
Overhang measure_overhang(const Part& part, const Profile& pr) {
    Overhang oh;
    const double cos_limit = std::cos(pr.overhang_deg * kPi / 180.0);
    const double diag = length(part.bmax - part.bmin);
    for (const Tri& t : part.tris) {
        if (t.normal.y < -cos_limit) {
            if (t.centroid.y <= part.bmin.y + 1e-6 * std::max(diag, 1.0))
                oh.base_area += t.area;
            else {
                oh.area += t.area;
                oh.faces.push_back(&t);
            }
        }
    }
    oh.fraction = part.area > 0 ? oh.area / part.area : 0;
    return oh;
}

// Support columns: grid cells under overhang centroids. One column per
// cell, height to the highest overhang centroid in the cell.
struct SupportColumn {
    double x = 0, z = 0;      // scene units, cell centre
    double top_y = 0;         // contact height (scene units)
    double contact_area = 0;  // overhang area in the cell
};
struct SupportPlan {
    std::vector<SupportColumn> columns;
    double volume_mm3 = 0;
    double contact_mm2 = 0;
    double max_height_mm = 0;
    double risk = 0;  // 0..1 removal-damage risk heuristic, stated
};
SupportPlan plan_supports(const Part& part, const Profile& pr,
                          double spacing_mm, double bed_y) {
    SupportPlan plan;
    const Overhang oh = measure_overhang(part, pr);
    const double cell = spacing_mm / pr.unit_mm;
    std::map<std::pair<long long, long long>, SupportColumn> cells;
    for (const Tri* t : oh.faces) {
        const long long cx = static_cast<long long>(std::floor(t->centroid.x / cell));
        const long long cz = static_cast<long long>(std::floor(t->centroid.z / cell));
        auto& col = cells[{cx, cz}];
        col.x = (cx + 0.5) * cell;
        col.z = (cz + 0.5) * cell;
        col.top_y = std::max(col.top_y, t->centroid.y);
        col.contact_area += t->area;
    }
    const double col_side_mm = std::max(pr.line_width_mm * 2.0, 0.8);
    for (auto& kv : cells) {
        SupportColumn& col = kv.second;
        const double height_mm = std::max(0.0, (col.top_y - bed_y)) * pr.unit_mm;
        plan.volume_mm3 += col_side_mm * col_side_mm * height_mm;
        plan.contact_mm2 += col.contact_area * pr.unit_mm * pr.unit_mm;
        plan.max_height_mm = std::max(plan.max_height_mm, height_mm);
        plan.columns.push_back(col);
    }
    // Removal risk: tall thin columns and large contact patches scar the
    // part; stated heuristic, bounded 0..1.
    const double tall = std::min(1.0, plan.max_height_mm / 100.0);
    const double contact = oh.area > 0
        ? std::min(1.0, plan.contact_mm2 /
                            (oh.area * pr.unit_mm * pr.unit_mm + 1e-9))
        : 0.0;
    plan.risk = plan.columns.empty() ? 0.0 : 0.5 * tall + 0.5 * contact;
    return plan;
}

// Layer cross-sections: triangle/plane intersections at layer centres.
// Signed area from segment orientation (outward winding), perimeter from
// segment lengths, islands from endpoint-connected components.
struct LayerStat {
    double y = 0;         // scene units
    double area = 0;      // scene units^2, absolute
    double perimeter = 0; // scene units
    int islands = 0;
    int segments = 0;
};
std::vector<LayerStat> slice_layers(const Part& part, double layer_units,
                                    int max_layers = 20000) {
    std::vector<LayerStat> out;
    const double height = part.bmax.y - part.bmin.y;
    if (height <= 0 || layer_units <= 0) return out;
    int count = static_cast<int>(std::ceil(height / layer_units));
    count = std::max(1, std::min(count, max_layers));
    const double step = height / count;
    for (int i = 0; i < count; ++i) {
        const double y = part.bmin.y + (i + 0.5) * step;
        LayerStat ls;
        ls.y = y;
        double signed_area = 0;
        std::vector<std::pair<P, P>> segs;
        for (const Tri& t : part.tris) {
            const P v[3] = {t.a, t.b, t.c};
            P pts[2];
            int np = 0;
            for (int e = 0; e < 3; ++e) {
                const P& a = v[e];
                const P& b = v[(e + 1) % 3];
                const double da = a.y - y, db = b.y - y;
                if ((da < 0 && db > 0) || (da > 0 && db < 0)) {
                    const double f = da / (da - db);
                    if (np < 2) pts[np++] = a + (b - a) * f;
                }
            }
            if (np == 2) {
                segs.push_back({pts[0], pts[1]});
                // Orient segment so the outward normal is on its right
                // when viewed from above (+Y): segment dir = up x normal
                // gives a consistently wound loop for signed area.
                P dir = pts[1] - pts[0];
                const P want = cross(P{0, 1, 0}, t.normal);
                if (dot(dir, want) < 0) std::swap(segs.back().first, segs.back().second);
                const P& p0 = segs.back().first;
                const P& p1 = segs.back().second;
                signed_area += (p0.x * p1.z - p1.x * p0.z) * 0.5;
                ls.perimeter += length(p1 - p0);
            }
        }
        ls.area = std::abs(signed_area);
        ls.segments = static_cast<int>(segs.size());
        // Islands: union-find over segments sharing a quantized endpoint.
        const int ns = static_cast<int>(segs.size());
        std::vector<int> parent(ns);
        for (int k = 0; k < ns; ++k) parent[k] = k;
        std::function<int(int)> find = [&](int a) {
            return parent[a] == a ? a : (parent[a] = find(parent[a]));
        };
        std::map<std::pair<long long, long long>, int> seen;
        auto key = [](const P& p) {
            return std::make_pair(static_cast<long long>(std::llround(p.x * 1e6)),
                                  static_cast<long long>(std::llround(p.z * 1e6)));
        };
        for (int k = 0; k < ns; ++k) {
            for (const P& p : {segs[k].first, segs[k].second}) {
                auto it = seen.find(key(p));
                if (it == seen.end()) seen[key(p)] = k;
                else {
                    const int ra = find(k), rb = find(it->second);
                    if (ra != rb) parent[ra] = rb;
                }
            }
        }
        std::set<int> roots;
        for (int k = 0; k < ns; ++k) roots.insert(find(k));
        ls.islands = static_cast<int>(roots.size());
        out.push_back(ls);
    }
    return out;
}

// Material/time model, stated in every result that uses it.
struct Estimate {
    double volume_mm3 = 0, shell_mm3 = 0, infill_mm3 = 0;
    double support_mm3 = 0, material_mm3 = 0;
    double grams = 0, cost = 0, filament_m = 0;
    double path_mm = 0, time_s = 0;
    int layers = 0;
};
Estimate estimate_part(const Part& part, const Profile& pr,
                       bool include_supports, double spacing_mm) {
    Estimate est;
    const double u = pr.unit_mm;
    est.volume_mm3 = std::abs(part.volume) * u * u * u;
    const double area_mm2 = part.area * u * u;
    const double shell_t = pr.resin ? 0.0 : pr.perimeters * pr.line_width_mm;
    est.shell_mm3 = std::min(est.volume_mm3, area_mm2 * shell_t * 0.5);
    est.infill_mm3 = (est.volume_mm3 - est.shell_mm3) * pr.infill;
    if (include_supports) {
        const SupportPlan sp = plan_supports(part, pr, spacing_mm, part.bmin.y);
        est.support_mm3 = sp.volume_mm3;
    }
    est.material_mm3 = est.shell_mm3 + est.infill_mm3 + est.support_mm3;
    est.grams = est.material_mm3 / 1000.0 * pr.density_g_cm3;
    est.cost = est.grams / 1000.0 * pr.cost_per_kg;
    const double fil_area = kPi * 0.875 * 0.875;  // 1.75 mm filament
    est.filament_m = pr.resin ? 0.0 : est.material_mm3 / fil_area / 1000.0;
    const double height_mm = (part.bmax.y - part.bmin.y) * u;
    est.layers = std::max(1, static_cast<int>(std::ceil(height_mm / pr.layer_mm)));
    if (pr.resin) {
        est.time_s = est.layers * (pr.exposure_s + pr.lift_s);
    } else {
        const double bead = pr.line_width_mm * pr.layer_mm;
        est.path_mm = bead > 0 ? est.material_mm3 / bead : 0;
        est.time_s = est.path_mm / pr.speed_mm_s * 1.15 + 180.0;
    }
    return est;
}
json estimate_json(const Estimate& e, const Profile& pr) {
    return {{"volume_mm3", e.volume_mm3},
            {"shell_mm3", e.shell_mm3},
            {"infill_mm3", e.infill_mm3},
            {"support_mm3", e.support_mm3},
            {"material_mm3", e.material_mm3},
            {"grams", e.grams},
            {"cost", e.cost},
            {"filament_m", e.filament_m},
            {"path_mm", e.path_mm},
            {"time_s", e.time_s},
            {"time_h", e.time_s / 3600.0},
            {"layers", e.layers},
            {"model", pr.resin
                ? "resin: solid volume at declared infill, time = layers x "
                  "(exposure + lift)"
                : "shell = surface area x perimeters x line width / 2 "
                  "(capped at volume); infill fills the rest at declared "
                  "fraction; path = material / (line width x layer); "
                  "time = path / speed x 1.15 travel + 180 s heatup"}};
}

json part_report_json(const Part& part, const Profile& pr,
                      const ManufactureReport& rep) {
    const double u = pr.unit_mm;
    json defects = json::array();
    for (const std::string& d : rep.defects) defects.push_back(d);
    const double size_mm[3] = {(part.bmax.x - part.bmin.x) * u,
                               (part.bmax.y - part.bmin.y) * u,
                               (part.bmax.z - part.bmin.z) * u};
    const bool fits = size_mm[0] <= pr.bed_mm[0] && size_mm[1] <= pr.bed_mm[1] &&
                      size_mm[2] <= pr.bed_mm[2];
    if (!fits) defects.push_back("part exceeds bed volume");
    return {{"name", part.name},
            {"watertight", rep.watertight},
            {"boundary_edges", rep.boundary_edges},
            {"nonmanifold_edges", rep.nonmanifold_edges},
            {"degenerate_faces", rep.degenerate_faces},
            {"shells", rep.shells},
            {"void_shells", rep.void_shells},
            {"void_volume_mm3", rep.void_volume * u * u * u},
            {"self_intersections", rep.self_intersections},
            {"volume_mm3", std::abs(part.volume) * u * u * u},
            {"surface_area_mm2", part.area * u * u},
            {"triangles", rep.triangles},
            {"min_wall_mm", rep.min_wall_thickness * u},
            {"median_wall_mm", rep.median_wall_thickness * u},
            {"min_wall_at", p_json(P(rep.min_wall_at))},
            {"wall_samples", rep.wall_samples},
            {"overhang_fraction", rep.overhang_fraction},
            {"overhang_area_mm2", rep.overhang_area * u * u},
            {"base_area_mm2", rep.base_area * u * u},
            {"min_edge_mm", rep.min_edge_length * u},
            {"size_mm", json::array({size_mm[0], size_mm[1], size_mm[2]})},
            {"fits_bed", fits},
            {"defects", defects},
            {"passed", rep.passed && fits}};
}

bool load_parts_profile(const Scene& s, const json& op, Profile& pr,
                        std::vector<Part>& parts, std::string& err) {
    return parse_profile(op, pr, err) && resolve_parts(s, op, parts, err);
}

// ------------------------------------------------------------- read-only

CamResult printability_common(const Scene& s, const json& op, bool gate) {
    Profile pr;
    std::vector<Part> parts;
    std::string err;
    if (!load_parts_profile(s, op, pr, parts, err)) return fail(err);
    const double max_oh = num_of(op, "max_overhang_fraction", gate ? 0.3 : -1.0);
    const bool allow_voids = bool_of(op, "allow_voids", false);
    json arr = json::array();
    json defects = json::array();
    bool passed = true;
    double total_vol = 0;
    for (const Part& part : parts) {
        const ManufactureReport rep = check_part(part, pr, max_oh, allow_voids);
        json pj = part_report_json(part, pr, rep);
        if (!pj["passed"].get<bool>()) passed = false;
        for (const auto& d : pj["defects"])
            defects.push_back(part.name + ": " + d.get<std::string>());
        total_vol += pj["volume_mm3"].get<double>();
        arr.push_back(pj);
    }
    json data = {{"profile", profile_json(pr)},
                 {"parts", arr},
                 {"part_count", static_cast<int>(parts.size())},
                 {"total_volume_mm3", total_vol},
                 {"defects", defects},
                 {"passed", passed},
                 {"verdict", passed ? "pass" : "fail"}};
    return ok_result(std::string(gate ? "printability gate: " : "printability: ") +
                         (passed ? "pass" : "fail") + " (" +
                         std::to_string(parts.size()) + " part(s), " +
                         std::to_string(defects.size()) + " defect(s))",
                     data);
}
}  // namespace

CamResult printability_report_op(const Scene& s, const json& op) {
    return printability_common(s, op, false);
}
CamResult printability_gate_op(const Scene& s, const json& op) {
    return printability_common(s, op, true);
}

CamResult overhang_report_op(const Scene& s, const json& op) {
    Profile pr;
    std::vector<Part> parts;
    std::string err;
    if (!load_parts_profile(s, op, pr, parts, err)) return fail(err);
    json arr = json::array();
    for (const Part& part : parts) {
        const Overhang oh = measure_overhang(part, pr);
        std::vector<const Tri*> worst = oh.faces;
        std::sort(worst.begin(), worst.end(),
                  [](const Tri* a, const Tri* b) { return a->area > b->area; });
        json faces = json::array();
        for (size_t i = 0; i < worst.size() && i < 10; ++i) {
            const Tri* t = worst[i];
            faces.push_back(
                {{"centroid", p_json(t->centroid)},
                 {"area_mm2", t->area * pr.unit_mm * pr.unit_mm},
                 {"normal", p_json(t->normal)},
                 {"angle_from_vertical_deg",
                  std::acos(std::min(1.0, std::abs(t->normal.y))) * 180.0 / kPi},
                 {"height_mm", (t->centroid.y - part.bmin.y) * pr.unit_mm}});
        }
        arr.push_back({{"name", part.name},
                       {"overhang_area_mm2", oh.area * pr.unit_mm * pr.unit_mm},
                       {"overhang_fraction", oh.fraction},
                       {"base_area_mm2", oh.base_area * pr.unit_mm * pr.unit_mm},
                       {"overhang_faces", static_cast<int>(oh.faces.size())},
                       {"worst_faces", faces}});
    }
    return ok_result("overhang measured for " + std::to_string(parts.size()) +
                         " part(s) at " + std::to_string(pr.overhang_deg) + " deg",
                     {{"profile", profile_json(pr)}, {"parts", arr}});
}

CamResult wall_thickness_report_op(const Scene& s, const json& op) {
    Profile pr;
    std::vector<Part> parts;
    std::string err;
    if (!load_parts_profile(s, op, pr, parts, err)) return fail(err);
    json arr = json::array();
    for (const Part& part : parts) {
        const WallSamples ws = wall_samples(part);
        const double u = pr.unit_mm;
        int thin = 0;
        for (double t : ws.thickness)
            if (t < pr.min_wall_units()) ++thin;
        json thinnest = json::array();
        for (const auto& tw : ws.thinnest)
            thinnest.push_back({{"thickness_mm", tw.first * u},
                                {"at", p_json(tw.second)}});
        arr.push_back(
            {{"name", part.name},
             {"samples", static_cast<int>(ws.thickness.size())},
             {"missed_rays", ws.missed},
             {"min_mm", ws.thickness.empty() ? 0.0 : ws.thickness.front() * u},
             {"p5_mm", percentile(ws.thickness, 0.05) * u},
             {"p25_mm", percentile(ws.thickness, 0.25) * u},
             {"median_mm", percentile(ws.thickness, 0.5) * u},
             {"p95_mm", percentile(ws.thickness, 0.95) * u},
             {"thin_fraction",
              ws.thickness.empty()
                  ? 0.0
                  : static_cast<double>(thin) / ws.thickness.size()},
             {"min_wall_mm", pr.min_wall_mm},
             {"thinnest", thinnest},
             {"method", "inward ray from sampled triangle centroids to "
                        "first exit surface; sampled, a wall thinner than "
                        "centroid spacing can hide"}});
    }
    return ok_result("wall thickness distribution measured",
                     {{"profile", profile_json(pr)}, {"parts", arr}});
}

CamResult void_report_op(const Scene& s, const json& op) {
    Profile pr;
    std::vector<Part> parts;
    std::string err;
    if (!load_parts_profile(s, op, pr, parts, err)) return fail(err);
    json arr = json::array();
    for (const Part& part : parts) {
        const ManufactureReport rep = check_part(part, pr, -1.0, true);
        const double u = pr.unit_mm;
        arr.push_back(
            {{"name", part.name},
             {"shells", rep.shells},
             {"void_shells", rep.void_shells},
             {"void_volume_mm3", rep.void_volume * u * u * u},
             {"has_enclosed_void", rep.void_shells > 0},
             {"drain_hole_recommended", rep.void_shells > 0},
             {"note", rep.void_shells > 0
                          ? "enclosed void traps uncured resin / adds dead "
                            "weight; drill a drain hole (void_drain_hole) "
                            "or allow_voids"
                          : "no enclosed void"}});
    }
    return ok_result("void report measured",
                     {{"profile", profile_json(pr)}, {"parts", arr}});
}

CamResult min_feature_report_op(const Scene& s, const json& op) {
    Profile pr;
    std::vector<Part> parts;
    std::string err;
    if (!load_parts_profile(s, op, pr, parts, err)) return fail(err);
    json arr = json::array();
    for (const Part& part : parts) {
        const ManufactureReport rep = check_part(part, pr, -1.0, true);
        const double u = pr.unit_mm;
        const double nozzle_units = pr.nozzle_mm / u;
        int small_edges = 0, edges = 0;
        std::set<std::pair<uint32_t, uint32_t>> seen;
        for (const Face& f : part.world.faces) {
            for (size_t k = 0; k < f.v.size(); ++k) {
                const uint32_t a = f.v[k], b = f.v[(k + 1) % f.v.size()];
                if (!seen.insert({std::min(a, b), std::max(a, b)}).second)
                    continue;
                ++edges;
                const double len = length(P(part.world.positions[a]) -
                                          P(part.world.positions[b]));
                if (len < nozzle_units) ++small_edges;
            }
        }
        const double min_dim_mm =
            std::min({part.bmax.x - part.bmin.x, part.bmax.y - part.bmin.y,
                      part.bmax.z - part.bmin.z}) * u;
        json findings = json::array();
        if (rep.min_wall_thickness * u < pr.min_wall_mm)
            findings.push_back("wall thinner than minimum " +
                               std::to_string(pr.min_wall_mm) + " mm");
        if (small_edges > 0)
            findings.push_back(std::to_string(small_edges) +
                               " edges shorter than nozzle diameter");
        if (min_dim_mm < pr.min_wall_mm)
            findings.push_back("smallest part dimension below minimum wall");
        arr.push_back({{"name", part.name},
                       {"min_edge_mm", rep.min_edge_length * u},
                       {"min_face_area_mm2", rep.min_face_area * u * u},
                       {"min_wall_mm_measured", rep.min_wall_thickness * u},
                       {"min_dimension_mm", min_dim_mm},
                       {"nozzle_mm", pr.nozzle_mm},
                       {"edges_below_nozzle", small_edges},
                       {"edges", edges},
                       {"findings", findings}});
    }
    return ok_result("minimum feature report measured",
                     {{"profile", profile_json(pr)}, {"parts", arr}});
}

CamResult bed_fit_report_op(const Scene& s, const json& op) {
    Profile pr;
    std::vector<Part> parts;
    std::string err;
    if (!load_parts_profile(s, op, pr, parts, err)) return fail(err);
    json arr = json::array();
    bool all_fit = true;
    for (const Part& part : parts) {
        const double u = pr.unit_mm;
        const double size[3] = {(part.bmax.x - part.bmin.x) * u,
                                (part.bmax.y - part.bmin.y) * u,
                                (part.bmax.z - part.bmin.z) * u};
        double scale = 1e300;
        bool fits = true;
        json margin = json::array();
        for (int i = 0; i < 3; ++i) {
            margin.push_back(pr.bed_mm[i] - size[i]);
            if (size[i] > pr.bed_mm[i]) fits = false;
            if (size[i] > 0) scale = std::min(scale, pr.bed_mm[i] / size[i]);
        }
        if (!fits) all_fit = false;
        arr.push_back({{"name", part.name},
                       {"size_mm", json::array({size[0], size[1], size[2]})},
                       {"bed_mm", json::array({pr.bed_mm[0], pr.bed_mm[1],
                                               pr.bed_mm[2]})},
                       {"margin_mm", margin},
                       {"fits", fits},
                       {"scale_to_fit", scale > 1e299 ? 1.0 : scale},
                       {"footprint_mm2", size[0] * size[2]},
                       {"height_mm", size[1]}});
    }
    return ok_result(all_fit ? "all parts fit the bed" : "a part exceeds the bed",
                     {{"profile", profile_json(pr)},
                      {"parts", arr},
                      {"all_fit", all_fit}});
}

namespace {

// The 24 axis-aligned rotations (entries -1/0/1, determinant +1).
std::vector<Mat4> axis_rotations() {
    std::vector<Mat4> out;
    const int axes[3] = {0, 1, 2};
    for (int px : axes) for (int py : axes) for (int pz : axes) {
        if (px == py || py == pz || px == pz) continue;
        for (int sx = -1; sx <= 1; sx += 2)
        for (int sy = -1; sy <= 1; sy += 2)
        for (int sz = -1; sz <= 1; sz += 2) {
            // Columns are images of basis vectors.
            double m[3][3] = {};
            m[px][0] = sx; m[py][1] = sy; m[pz][2] = sz;
            const double det =
                m[0][0] * (m[1][1] * m[2][2] - m[1][2] * m[2][1]) -
                m[0][1] * (m[1][0] * m[2][2] - m[1][2] * m[2][0]) +
                m[0][2] * (m[1][0] * m[2][1] - m[1][1] * m[2][0]);
            if (det < 0.5) continue;
            Mat4 r = Mat4::identity();
            for (int row = 0; row < 3; ++row)
                for (int col = 0; col < 3; ++col)
                    r.at(row, col) = static_cast<float>(m[row][col]);
            out.push_back(r);
        }
    }
    return out;
}

struct OrientOption {
    Mat4 rot;
    double score = 0, overhang_fraction = 0, support_mm3 = 0;
    double height_mm = 0, base_fraction = 0, footprint_mm2 = 0;
    bool fits_bed = false;
};

std::vector<OrientOption> orient_options(const Part& part, const Profile& pr) {
    std::vector<OrientOption> opts;
    for (const Mat4& rot : axis_rotations()) {
        Part rp = part;
        rp.tris.clear();
        rp.bmin = {1e300, 1e300, 1e300};
        rp.bmax = {-1e300, -1e300, -1e300};
        for (Vec3& v : rp.world.positions) {
            v = transform_point(rot, v);
            rp.bmin.x = std::min(rp.bmin.x, static_cast<double>(v.x));
            rp.bmin.y = std::min(rp.bmin.y, static_cast<double>(v.y));
            rp.bmin.z = std::min(rp.bmin.z, static_cast<double>(v.z));
            rp.bmax.x = std::max(rp.bmax.x, static_cast<double>(v.x));
            rp.bmax.y = std::max(rp.bmax.y, static_cast<double>(v.y));
            rp.bmax.z = std::max(rp.bmax.z, static_cast<double>(v.z));
        }
        for (const Face& f : rp.world.faces) {
            if (f.v.size() < 3) continue;
            const P a(rp.world.positions[f.v[0]]);
            for (size_t k = 1; k + 1 < f.v.size(); ++k) {
                Tri t;
                t.a = a;
                t.b = P(rp.world.positions[f.v[k]]);
                t.c = P(rp.world.positions[f.v[k + 1]]);
                const P cr = cross(t.b - t.a, t.c - t.a);
                t.area = 0.5 * length(cr);
                t.normal = norm(cr);
                t.centroid = (t.a + t.b + t.c) * (1.0 / 3.0);
                rp.tris.push_back(t);
            }
        }
        const Overhang oh = measure_overhang(rp, pr);
        const SupportPlan sp = plan_supports(rp, pr, 5.0, rp.bmin.y);
        OrientOption o;
        o.rot = rot;
        o.overhang_fraction = oh.fraction;
        o.support_mm3 = sp.volume_mm3;
        o.height_mm = (rp.bmax.y - rp.bmin.y) * pr.unit_mm;
        o.base_fraction = rp.area > 0 ? oh.base_area / rp.area : 0;
        o.footprint_mm2 = (rp.bmax.x - rp.bmin.x) * (rp.bmax.z - rp.bmin.z) *
                          pr.unit_mm * pr.unit_mm;
        const double size_mm[3] = {(rp.bmax.x - rp.bmin.x) * pr.unit_mm,
                                   o.height_mm,
                                   (rp.bmax.z - rp.bmin.z) * pr.unit_mm};
        o.fits_bed = size_mm[0] <= pr.bed_mm[0] && size_mm[1] <= pr.bed_mm[1] &&
                      size_mm[2] <= pr.bed_mm[2];
        // Stated score, lower is better.
        o.score = o.support_mm3 / 1000.0 + o.overhang_fraction * 50.0 +
                  o.height_mm * 0.05 - o.base_fraction * 10.0 +
                  (o.fits_bed ? 0.0 : 1000.0);
        opts.push_back(o);
    }
    std::sort(opts.begin(), opts.end(),
              [](const OrientOption& a, const OrientOption& b) {
                  return a.score < b.score;
              });
    return opts;
}

json orient_option_json(const OrientOption& o, int rank) {
    const Vec3 e = mat_to_euler_xyz(o.rot);
    return {{"rank", rank},
            {"score", o.score},
            {"rotation_deg", json::array({e.x, e.y, e.z})},
            {"overhang_fraction", o.overhang_fraction},
            {"support_volume_mm3", o.support_mm3},
            {"height_mm", o.height_mm},
            {"base_fraction", o.base_fraction},
            {"footprint_mm2", o.footprint_mm2},
            {"fits_bed", o.fits_bed}};
}

// Sampled clearance between two parts: min surface distance, plus
// interpenetration depth from inside samples. Signed: negative when
// the parts overlap.
struct FitMeasure {
    double min_gap = 0;        // scene units, >= 0
    double penetration = 0;    // scene units, >= 0
    double clearance = 0;      // signed scene units
    int samples_a = 0, samples_b = 0, inside_a = 0, inside_b = 0;
};
std::vector<P> surface_samples(const Part& part, int max_samples = 600) {
    std::vector<P> out;
    for (const Vec3& v : part.world.positions) out.push_back(P(v));
    for (const Tri& t : part.tris) out.push_back(t.centroid);
    if (static_cast<int>(out.size()) > max_samples) {
        std::vector<P> sampled;
        const double step = static_cast<double>(out.size()) / max_samples;
        for (int i = 0; i < max_samples; ++i)
            sampled.push_back(out[static_cast<size_t>(i * step)]);
        return sampled;
    }
    return out;
}
FitMeasure measure_fit(const Part& a, const Part& b) {
    FitMeasure fm;
    const std::vector<P> sa = surface_samples(a);
    const std::vector<P> sb = surface_samples(b);
    fm.samples_a = static_cast<int>(sa.size());
    fm.samples_b = static_cast<int>(sb.size());
    fm.min_gap = 1e300;
    for (const P& p : sa) {
        const double dist = point_part_dist(b, p);
        fm.min_gap = std::min(fm.min_gap, dist);
        if (dist > 1e-6 && point_inside(b, p)) {
            ++fm.inside_a;
            fm.penetration = std::max(fm.penetration, dist);
        }
    }
    for (const P& p : sb) {
        const double dist = point_part_dist(a, p);
        fm.min_gap = std::min(fm.min_gap, dist);
        if (dist > 1e-6 && point_inside(a, p)) {
            ++fm.inside_b;
            fm.penetration = std::max(fm.penetration, dist);
        }
    }
    if (fm.min_gap > 1e299) fm.min_gap = 0;
    fm.clearance = fm.penetration > 0 ? -fm.penetration : fm.min_gap;
    return fm;
}
std::string fit_class(double clearance_mm, double target_mm) {
    if (clearance_mm < 0) return "interference";
    if (clearance_mm < target_mm) return "too_tight";
    if (clearance_mm > target_mm + 0.5) return "loose";
    return "good";
}

bool resolve_pair(const Scene& s, const json& op, Part& a, Part& b,
                  std::string& err) {
    std::string na = str_of(op, "a", str_of(op, "part_a", str_of(op, "target")));
    std::string nb = str_of(op, "b", str_of(op, "part_b", str_of(op, "other")));
    if (na.empty() || nb.empty()) {
        // Fall back to the first two mesh parts.
        std::vector<Part> parts;
        json bare = op;
        bare.erase("target");
        if (!resolve_parts(s, bare, parts, err)) return false;
        if (parts.size() < 2) {
            err = "tolerance fit needs two parts (a and b)";
            return false;
        }
        a = parts[0];
        b = parts[1];
        return true;
    }
    json oa = op, ob = op;
    oa["target"] = na;
    ob["target"] = nb;
    return resolve_one(s, oa, a, err) && resolve_one(s, ob, b, err);
}
}  // namespace

CamResult print_orient_search_op(const Scene& s, const json& op) {
    Profile pr;
    Part part;
    std::string err;
    if (!parse_profile(op, pr, err) || !resolve_one(s, op, part, err))
        return fail(err);
    const std::vector<OrientOption> opts = orient_options(part, pr);
    const int top = std::max(1, std::min(int_of(op, "top", 6),
                                         static_cast<int>(opts.size())));
    json arr = json::array();
    for (int i = 0; i < top; ++i) arr.push_back(orient_option_json(opts[i], i));
    const Overhang current = measure_overhang(part, pr);
    return ok_result("orientation search over 24 axis rotations for " + part.name,
                     {{"profile", profile_json(pr)},
                      {"part", part.name},
                      {"current_overhang_fraction", current.fraction},
                      {"options", arr},
                      {"score_formula", "support_mm3/1000 + overhang_fraction*50 "
                                        "+ height_mm*0.05 - base_fraction*10 "
                                        "+ 1000 if it does not fit the bed; "
                                        "lower is better"}});
}

CamResult support_plan_op(const Scene& s, const json& op) {
    Profile pr;
    Part part;
    std::string err;
    if (!parse_profile(op, pr, err) || !resolve_one(s, op, part, err))
        return fail(err);
    const double spacing = num_of(op, "spacing_mm", 5.0);
    if (spacing < 0.5 || spacing > 100.0)
        return fail("spacing_mm out of range [0.5, 100]");
    const double bed_y = num_of(op, "bed_y", part.bmin.y);
    const SupportPlan plan = plan_supports(part, pr, spacing, bed_y);
    const Overhang oh = measure_overhang(part, pr);
    json cols = json::array();
    for (size_t i = 0; i < plan.columns.size() && i < 50; ++i) {
        const SupportColumn& c = plan.columns[i];
        cols.push_back({{"x", c.x}, {"z", c.z},
                        {"height_mm", (c.top_y - bed_y) * pr.unit_mm},
                        {"contact_mm2", c.contact_area * pr.unit_mm * pr.unit_mm}});
    }
    return ok_result("support plan for " + part.name + ": " +
                         std::to_string(plan.columns.size()) + " columns",
                     {{"profile", profile_json(pr)},
                      {"part", part.name},
                      {"spacing_mm", spacing},
                      {"columns", static_cast<int>(plan.columns.size())},
                      {"support_volume_mm3", plan.volume_mm3},
                      {"support_grams",
                       plan.volume_mm3 / 1000.0 * pr.density_g_cm3},
                      {"contact_area_mm2", plan.contact_mm2},
                      {"overhang_area_mm2", oh.area * pr.unit_mm * pr.unit_mm},
                      {"max_height_mm", plan.max_height_mm},
                      {"removal_risk", plan.risk},
                      {"risk_model", "0.5 x min(1, max_height/100mm) + 0.5 x "
                                     "contact/overhang area"},
                      {"column_sample", cols}});
}

CamResult slice_layer_report_op(const Scene& s, const json& op) {
    Profile pr;
    Part part;
    std::string err;
    if (!parse_profile(op, pr, err) || !resolve_one(s, op, part, err))
        return fail(err);
    const std::vector<LayerStat> layers = slice_layers(part, pr.layer_units());
    const double u = pr.unit_mm;
    double max_area = 0, sum_area = 0, total_perim = 0;
    int max_islands = 0, empty = 0;
    for (const LayerStat& ls : layers) {
        max_area = std::max(max_area, ls.area);
        sum_area += ls.area;
        total_perim += ls.perimeter;
        max_islands = std::max(max_islands, ls.islands);
        if (ls.segments == 0) ++empty;
    }
    return ok_result("sliced " + part.name + " into " +
                         std::to_string(layers.size()) + " layers",
                     {{"profile", profile_json(pr)},
                      {"part", part.name},
                      {"layers", static_cast<int>(layers.size())},
                      {"layer_mm", pr.layer_mm},
                      {"height_mm", (part.bmax.y - part.bmin.y) * u},
                      {"first_layer_area_mm2",
                       layers.empty() ? 0.0 : layers.front().area * u * u},
                      {"max_layer_area_mm2", max_area * u * u},
                      {"mean_layer_area_mm2",
                       layers.empty() ? 0.0
                                      : sum_area / layers.size() * u * u},
                      {"total_perimeter_mm", total_perim * u},
                      {"max_islands", max_islands},
                      {"empty_layers", empty},
                      {"method", "triangle/plane intersection at layer "
                                 "centres; signed segment area, islands by "
                                 "shared endpoints"}});
}

CamResult slice_preview_op(const Scene& s, const json& op) {
    Profile pr;
    Part part;
    std::string err;
    if (!parse_profile(op, pr, err) || !resolve_one(s, op, part, err))
        return fail(err);
    const std::vector<LayerStat> layers = slice_layers(part, pr.layer_units());
    const int max_out = std::max(1, std::min(int_of(op, "max_layers", 50), 500));
    const size_t stride = layers.size() > static_cast<size_t>(max_out)
        ? (layers.size() + max_out - 1) / max_out : 1;
    json arr = json::array();
    for (size_t i = 0; i < layers.size(); i += stride) {
        const LayerStat& ls = layers[i];
        arr.push_back({{"layer", static_cast<int>(i)},
                       {"y_mm", (ls.y - part.bmin.y) * pr.unit_mm},
                       {"area_mm2", ls.area * pr.unit_mm * pr.unit_mm},
                       {"perimeter_mm", ls.perimeter * pr.unit_mm},
                       {"islands", ls.islands}});
    }
    return ok_result("slice preview for " + part.name,
                     {{"profile", profile_json(pr)},
                      {"part", part.name},
                      {"total_layers", static_cast<int>(layers.size())},
                      {"stride", static_cast<int>(stride)},
                      {"layers", arr}});
}

CamResult bridge_report_op(const Scene& s, const json& op) {
    Profile pr;
    Part part;
    std::string err;
    if (!parse_profile(op, pr, err) || !resolve_one(s, op, part, err))
        return fail(err);
    const double max_bridge_mm = num_of(op, "max_bridge_mm", 10.0);
    // Down-facing near-horizontal faces above the base, grouped by level.
    std::map<long long, std::vector<const Tri*>> levels;
    const double diag = length(part.bmax - part.bmin);
    for (const Tri& t : part.tris) {
        if (t.normal.y < -0.9 &&
            t.centroid.y > part.bmin.y + 1e-6 * std::max(diag, 1.0)) {
            const long long key =
                static_cast<long long>(std::llround(t.centroid.y * 1e6));
            levels[key].push_back(&t);
        }
    }
    json arr = json::array();
    double worst_span_mm = 0;
    for (const auto& kv : levels) {
        P lo{1e300, 1e300, 1e300}, hi{-1e300, -1e300, -1e300};
        double area = 0;
        for (const Tri* t : kv.second) {
            area += t->area;
            for (const P& v : {t->a, t->b, t->c}) {
                lo.x = std::min(lo.x, v.x); hi.x = std::max(hi.x, v.x);
                lo.z = std::min(lo.z, v.z); hi.z = std::max(hi.z, v.z);
            }
        }
        const double span_mm =
            std::max(hi.x - lo.x, hi.z - lo.z) * pr.unit_mm;
        worst_span_mm = std::max(worst_span_mm, span_mm);
        arr.push_back({{"y_mm", (kv.second[0]->centroid.y - part.bmin.y) *
                                    pr.unit_mm},
                       {"faces", static_cast<int>(kv.second.size())},
                       {"area_mm2", area * pr.unit_mm * pr.unit_mm},
                       {"span_mm", span_mm},
                       {"exceeds_max_bridge", span_mm > max_bridge_mm}});
    }
    return ok_result("bridge report for " + part.name,
                     {{"profile", profile_json(pr)},
                      {"part", part.name},
                      {"max_bridge_mm", max_bridge_mm},
                      {"worst_span_mm", worst_span_mm},
                      {"bridge_levels", arr},
                      {"method", "down-facing horizontal faces above base, "
                                 "grouped by height; span is the level's "
                                 "largest horizontal extent"}});
}

CamResult tolerance_fit_op(const Scene& s, const json& op) {
    Profile pr;
    Part a, b;
    std::string err;
    if (!parse_profile(op, pr, err) || !resolve_pair(s, op, a, b, err))
        return fail(err);
    const double target_mm = num_of(op, "target_clearance_mm", 0.2);
    if (target_mm < 0 || target_mm > 10)
        return fail("target_clearance_mm out of range [0, 10]");
    const FitMeasure fm = measure_fit(a, b);
    const double clearance_mm = fm.clearance * pr.unit_mm;
    const std::string cls = fit_class(clearance_mm, target_mm);
    return ok_result("tolerance fit " + a.name + " / " + b.name + ": " + cls,
                     {{"profile", profile_json(pr)},
                      {"a", a.name},
                      {"b", b.name},
                      {"clearance_mm", clearance_mm},
                      {"min_gap_mm", fm.min_gap * pr.unit_mm},
                      {"penetration_mm", fm.penetration * pr.unit_mm},
                      {"target_clearance_mm", target_mm},
                      {"class", cls},
                      {"passed", cls == "good"},
                      {"samples_a", fm.samples_a},
                      {"samples_b", fm.samples_b},
                      {"inside_samples", fm.inside_a + fm.inside_b},
                      {"method", "surface samples (vertices + centroids) "
                                 "to nearest triangle; interpenetration "
                                 "by ray parity with depth to surface"}});
}

CamResult material_estimate_op(const Scene& s, const json& op) {
    Profile pr;
    std::vector<Part> parts;
    std::string err;
    if (!load_parts_profile(s, op, pr, parts, err)) return fail(err);
    const bool supports = bool_of(op, "include_supports", true);
    const double spacing = num_of(op, "spacing_mm", 5.0);
    json arr = json::array();
    Estimate total;
    for (const Part& part : parts) {
        const Estimate e = estimate_part(part, pr, supports, spacing);
        json ej = estimate_json(e, pr);
        ej["name"] = part.name;
        arr.push_back(ej);
        total.volume_mm3 += e.volume_mm3;
        total.material_mm3 += e.material_mm3;
        total.support_mm3 += e.support_mm3;
        total.grams += e.grams;
        total.cost += e.cost;
        total.filament_m += e.filament_m;
        total.time_s += e.time_s;
    }
    return ok_result("material estimate for " + std::to_string(parts.size()) +
                         " part(s)",
                     {{"profile", profile_json(pr)},
                      {"parts", arr},
                      {"total_volume_mm3", total.volume_mm3},
                      {"total_material_mm3", total.material_mm3},
                      {"total_support_mm3", total.support_mm3},
                      {"total_grams", total.grams},
                      {"total_cost", total.cost},
                      {"total_filament_m", total.filament_m}});
}

CamResult print_time_estimate_op(const Scene& s, const json& op) {
    Profile pr;
    std::vector<Part> parts;
    std::string err;
    if (!load_parts_profile(s, op, pr, parts, err)) return fail(err);
    const bool supports = bool_of(op, "include_supports", true);
    json arr = json::array();
    double total_s = 0;
    for (const Part& part : parts) {
        const Estimate e = estimate_part(part, pr, supports, 5.0);
        json ej = estimate_json(e, pr);
        ej["name"] = part.name;
        arr.push_back(ej);
        total_s += e.time_s;
    }
    return ok_result("print time estimate",
                     {{"profile", profile_json(pr)},
                      {"parts", arr},
                      {"total_time_s", total_s},
                      {"total_time_h", total_s / 3600.0}});
}

CamResult print_compare_op(const Scene& s, const json& op) {
    std::vector<std::string> profiles;
    if (op.contains("profiles") && op["profiles"].is_array()) {
        for (const auto& p : op["profiles"])
            if (p.is_string()) profiles.push_back(p.get<std::string>());
    }
    if (profiles.size() < 2) profiles = {"fdm_0.4", "resin"};
    json arr = json::array();
    std::string best;
    double best_score = 1e300;
    for (const std::string& name : profiles) {
        json sub = op;
        sub["profile"] = name;
        Profile pr;
        std::vector<Part> parts;
        std::string err;
        if (!parse_profile(sub, pr, err)) return fail(err);
        if (!resolve_parts(s, sub, parts, err)) return fail(err);
        double grams = 0, time_s = 0, cost = 0;
        bool wall_ok = true, fits = true;
        for (const Part& part : parts) {
            const Estimate e = estimate_part(part, pr, true, 5.0);
            grams += e.grams;
            time_s += e.time_s;
            cost += e.cost;
            const ManufactureReport rep = check_part(part, pr, -1.0, true);
            if (rep.min_wall_thickness < pr.min_wall_units()) wall_ok = false;
            const double size[3] = {(part.bmax.x - part.bmin.x) * pr.unit_mm,
                                    (part.bmax.y - part.bmin.y) * pr.unit_mm,
                                    (part.bmax.z - part.bmin.z) * pr.unit_mm};
            for (int i = 0; i < 3; ++i)
                if (size[i] > pr.bed_mm[i]) fits = false;
        }
        // Stated score: hours + cost + penalties, lower is better.
        const double score = time_s / 3600.0 + cost +
                             (wall_ok ? 0.0 : 10.0) + (fits ? 0.0 : 100.0);
        if (score < best_score) { best_score = score; best = name; }
        arr.push_back({{"profile", name},
                       {"grams", grams},
                       {"cost", cost},
                       {"time_h", time_s / 3600.0},
                       {"min_wall_ok", wall_ok},
                       {"fits_bed", fits},
                       {"score", score}});
    }
    return ok_result("print profile comparison; recommended " + best,
                     {{"options", arr},
                      {"recommended", best},
                      {"score_formula", "time_h + cost + 10 if wall below "
                                        "profile minimum + 100 if over bed; "
                                        "lower is better"}});
}

CamResult cam_audit_op(const Scene& s, const json& op) {
    Profile pr;
    std::vector<Part> parts;
    std::string err;
    if (!load_parts_profile(s, op, pr, parts, err)) return fail(err);
    json checks = json::array();
    int passed = 0, total = 0;
    auto add = [&](const std::string& part, const std::string& check, bool ok,
                   const std::string& detail) {
        checks.push_back({{"part", part}, {"check", check},
                          {"passed", ok}, {"detail", detail}});
        ++total;
        if (ok) ++passed;
    };
    for (const Part& part : parts) {
        const ManufactureReport rep = check_part(part, pr, -1.0, true);
        add(part.name, "watertight", rep.watertight,
            std::to_string(rep.boundary_edges) + " boundary, " +
                std::to_string(rep.nonmanifold_edges) + " non-manifold edges");
        add(part.name, "min_wall",
            rep.min_wall_thickness >= pr.min_wall_units(),
            "min wall " + std::to_string(rep.min_wall_thickness * pr.unit_mm) +
                " mm vs " + std::to_string(pr.min_wall_mm) + " mm");
        add(part.name, "overhang", rep.overhang_fraction <= 0.3,
            "overhang fraction " + std::to_string(rep.overhang_fraction));
        add(part.name, "no_enclosed_void", rep.void_shells == 0,
            std::to_string(rep.void_shells) + " void shell(s)");
        add(part.name, "no_self_intersection", rep.self_intersections == 0,
            std::to_string(rep.self_intersections) + " crossings");
        const double size[3] = {(part.bmax.x - part.bmin.x) * pr.unit_mm,
                                (part.bmax.y - part.bmin.y) * pr.unit_mm,
                                (part.bmax.z - part.bmin.z) * pr.unit_mm};
        bool fits = true;
        for (int i = 0; i < 3; ++i)
            if (size[i] > pr.bed_mm[i]) fits = false;
        add(part.name, "fits_bed", fits, "size vs bed");
        add(part.name, "base_adhesion",
            part.area > 0 && rep.base_area / part.area > 0.01,
            "base fraction " +
                std::to_string(part.area > 0 ? rep.base_area / part.area : 0));
    }
    const double score = total ? static_cast<double>(passed) / total : 0;
    return ok_result("CAM audit score " + std::to_string(score),
                     {{"profile", profile_json(pr)},
                      {"checks", checks},
                      {"passed", passed},
                      {"total", total},
                      {"score", score}});
}

namespace {

// Mutating transform ops need an unparented node so world placement is
// exactly what we set; named refusal otherwise.
bool require_unparented(const Scene& s, int node_idx, std::string& err) {
    const Node& n = s.nodes[static_cast<size_t>(node_idx)];
    if (n.parent >= 0) {
        err = "node '" + n.name +
              "' has a parent; CAM placement ops need an unparented node";
        return false;
    }
    return true;
}
bool mesh_shared(const Scene& s, int mesh_idx) {
    int count = 0;
    for (const Node& n : s.nodes)
        if (n.mesh == mesh_idx) ++count;
    return count > 1;
}
// After a node transform change, sit the part on bed_y keeping XZ centre.
void sit_on_bed(Scene& s, int node_idx, double bed_y, bool keep_xz_centre,
                const P& old_centre) {
    Part part = make_part(s, node_idx);
    Node& n = s.nodes[static_cast<size_t>(node_idx)];
    n.translation.y += static_cast<float>(bed_y - part.bmin.y);
    if (keep_xz_centre) {
        const double cx = (part.bmin.x + part.bmax.x) / 2;
        const double cz = (part.bmin.z + part.bmax.z) / 2;
        n.translation.x += static_cast<float>(old_centre.x - cx);
        n.translation.z += static_cast<float>(old_centre.z - cz);
    }
}
P bbox_centre(const Part& p) { return (p.bmin + p.bmax) * 0.5; }

json before_after(const Part& before, const Scene& s, const Profile& pr) {
    const Part after = make_part(s, before.node);
    const Overhang ob = measure_overhang(before, pr);
    const Overhang oa = measure_overhang(after, pr);
    return {{"overhang_fraction_before", ob.fraction},
            {"overhang_fraction_after", oa.fraction},
            {"height_mm_before", (before.bmax.y - before.bmin.y) * pr.unit_mm},
            {"height_mm_after", (after.bmax.y - after.bmin.y) * pr.unit_mm},
            {"base_area_mm2_before", ob.base_area * pr.unit_mm * pr.unit_mm},
            {"base_area_mm2_after", oa.base_area * pr.unit_mm * pr.unit_mm},
            {"bbox_min_after", p_json(after.bmin)},
            {"bbox_max_after", p_json(after.bmax)}};
}
}  // namespace

CamResult print_orient_apply_op(Scene& s, const json& op) {
    Profile pr;
    Part part;
    std::string err;
    if (!parse_profile(op, pr, err) || !resolve_one(s, op, part, err))
        return fail(err);
    if (!require_unparented(s, part.node, err)) return fail(err);
    const std::vector<OrientOption> opts = orient_options(part, pr);
    const int rank = int_of(op, "rank", 0);
    if (rank < 0 || rank >= static_cast<int>(opts.size()))
        return fail("rank out of range [0, " +
                    std::to_string(opts.size() - 1) + "]");
    const P centre = bbox_centre(part);
    Node& n = s.nodes[static_cast<size_t>(part.node)];
    const Mat4 old_rot = euler_xyz(n.rotation_deg);
    const Mat4 new_rot = mul(opts[rank].rot, old_rot);
    n.rotation_deg = mat_to_euler_xyz(new_rot);
    sit_on_bed(s, part.node, num_of(op, "bed_y", 0.0), true, centre);
    json data = before_after(part, s, pr);
    data["part"] = part.name;
    data["applied"] = orient_option_json(opts[rank], rank);
    data["rotation_deg"] = json::array({n.rotation_deg.x, n.rotation_deg.y,
                                        n.rotation_deg.z});
    return ok_result("oriented " + part.name + " to rank " +
                         std::to_string(rank) + " and sat it on the bed",
                     data);
}

CamResult print_lay_flat_op(Scene& s, const json& op) {
    Profile pr;
    Part part;
    std::string err;
    if (!parse_profile(op, pr, err) || !resolve_one(s, op, part, err))
        return fail(err);
    if (!require_unparented(s, part.node, err)) return fail(err);
    // Largest planar face by summed area per quantized normal.
    std::map<std::tuple<long long, long long, long long>, double> by_normal;
    std::map<std::tuple<long long, long long, long long>, P> normals;
    for (const Tri& t : part.tris) {
        auto key = std::make_tuple(
            static_cast<long long>(std::llround(t.normal.x * 100)),
            static_cast<long long>(std::llround(t.normal.y * 100)),
            static_cast<long long>(std::llround(t.normal.z * 100)));
        by_normal[key] += t.area;
        normals[key] = t.normal;
    }
    if (by_normal.empty()) return fail("part " + part.name + " has no faces");
    auto best = std::max_element(
        by_normal.begin(), by_normal.end(),
        [](const auto& a, const auto& b) { return a.second < b.second; });
    const P face_normal = norm(normals[best->first]);
    // Rotate face_normal onto -Y (face down on the bed).
    const P target{0, -1, 0};
    const double cosang = std::max(-1.0, std::min(1.0, dot(face_normal, target)));
    Mat4 rot = Mat4::identity();
    if (cosang < 0.999999) {
        P axis = cross(face_normal, target);
        if (length(axis) < 1e-9) axis = {1, 0, 0};  // antiparallel
        axis = norm(axis);
        const double ang = std::acos(cosang);
        const double c = std::cos(ang), sn = std::sin(ang), ic = 1 - c;
        const double m[3][3] = {
            {c + axis.x * axis.x * ic, axis.x * axis.y * ic - axis.z * sn,
             axis.x * axis.z * ic + axis.y * sn},
            {axis.y * axis.x * ic + axis.z * sn, c + axis.y * axis.y * ic,
             axis.y * axis.z * ic - axis.x * sn},
            {axis.z * axis.x * ic - axis.y * sn,
             axis.z * axis.y * ic + axis.x * sn, c + axis.z * axis.z * ic}};
        for (int row = 0; row < 3; ++row)
            for (int col = 0; col < 3; ++col)
                rot.at(row, col) = static_cast<float>(m[row][col]);
    }
    const P centre = bbox_centre(part);
    Node& n = s.nodes[static_cast<size_t>(part.node)];
    n.rotation_deg = mat_to_euler_xyz(mul(rot, euler_xyz(n.rotation_deg)));
    sit_on_bed(s, part.node, num_of(op, "bed_y", 0.0), true, centre);
    json data = before_after(part, s, pr);
    data["part"] = part.name;
    data["flat_face_normal_before"] = p_json(face_normal);
    data["flat_face_area_mm2"] = best->second * pr.unit_mm * pr.unit_mm;
    return ok_result("laid " + part.name + " flat on its largest planar face",
                     data);
}

CamResult support_generate_op(Scene& s, const json& op) {
    Profile pr;
    Part part;
    std::string err;
    if (!parse_profile(op, pr, err) || !resolve_one(s, op, part, err))
        return fail(err);
    const double spacing = num_of(op, "spacing_mm", 5.0);
    if (spacing < 0.5 || spacing > 100.0)
        return fail("spacing_mm out of range [0.5, 100]");
    const double bed_y = num_of(op, "bed_y", part.bmin.y);
    const double gap_mm = num_of(op, "gap_mm", 0.2);
    const SupportPlan plan = plan_supports(part, pr, spacing, bed_y);
    if (plan.columns.empty())
        return ok_result("no supports needed for " + part.name,
                         {{"part", part.name}, {"columns", 0},
                          {"generated", false}});
    if (plan.columns.size() > 2000)
        return fail("support plan has " +
                    std::to_string(plan.columns.size()) +
                    " columns; increase spacing_mm (cap 2000)");
    const std::string name = str_of(op, "name", "Support_" + part.name);
    if (s.find_node(name) >= 0)
        return fail("node '" + name + "' already exists; support_remove first");
    Mesh mesh;
    mesh.name = name;
    const double half = std::max(pr.line_width_mm, 0.4) / pr.unit_mm;
    const double gap = gap_mm / pr.unit_mm;
    for (const SupportColumn& col : plan.columns) {
        const double top = col.top_y - gap;
        if (top <= bed_y) continue;
        const uint32_t base = static_cast<uint32_t>(mesh.positions.size());
        const double x0 = col.x - half, x1 = col.x + half;
        const double z0 = col.z - half, z1 = col.z + half;
        const Vec3 v[8] = {
            {static_cast<float>(x0), static_cast<float>(bed_y), static_cast<float>(z0)},
            {static_cast<float>(x1), static_cast<float>(bed_y), static_cast<float>(z0)},
            {static_cast<float>(x1), static_cast<float>(bed_y), static_cast<float>(z1)},
            {static_cast<float>(x0), static_cast<float>(bed_y), static_cast<float>(z1)},
            {static_cast<float>(x0), static_cast<float>(top), static_cast<float>(z0)},
            {static_cast<float>(x1), static_cast<float>(top), static_cast<float>(z0)},
            {static_cast<float>(x1), static_cast<float>(top), static_cast<float>(z1)},
            {static_cast<float>(x0), static_cast<float>(top), static_cast<float>(z1)}};
        for (const Vec3& p : v) mesh.positions.push_back(p);
        const uint32_t f[6][4] = {{0, 3, 2, 1}, {4, 5, 6, 7}, {0, 1, 5, 4},
                                  {1, 2, 6, 5}, {2, 3, 7, 6}, {3, 0, 4, 7}};
        for (const auto& quad : f) {
            Face face;
            for (uint32_t idx : quad) face.v.push_back(base + idx);
            mesh.faces.push_back(face);
        }
    }
    mesh_sync_render(mesh);
    s.meshes.push_back(std::move(mesh));
    Material mat;
    mat.name = name + "Mat";
    mat.albedo = Vec3{0.6f, 0.6f, 0.6f};
    s.materials.push_back(mat);
    Node n;
    n.type = NodeType::Mesh;
    n.name = name;
    n.mesh = static_cast<int>(s.meshes.size()) - 1;
    n.material = static_cast<int>(s.materials.size()) - 1;
    s.add_node(n);
    return ok_result("generated " + std::to_string(plan.columns.size()) +
                         " support columns for " + part.name,
                     {{"part", part.name},
                      {"support_node", name},
                      {"columns", static_cast<int>(plan.columns.size())},
                      {"support_volume_mm3", plan.volume_mm3},
                      {"contact_area_mm2", plan.contact_mm2},
                      {"removal_risk", plan.risk},
                      {"generated", true}});
}

CamResult support_remove_op(Scene& s, const json& op) {
    const std::string target = str_of(op, "target");
    std::vector<std::string> removed;
    for (int i = static_cast<int>(s.nodes.size()) - 1; i >= 0; --i) {
        const std::string name = s.nodes[static_cast<size_t>(i)].name;
        const bool match = is_support_name(name) &&
            (target.empty() || name == target ||
             name == "Support_" + target);
        if (match) {
            removed.push_back(name);
            s.remove_node_at(i);
        }
    }
    if (removed.empty())
        return fail(target.empty()
                        ? "no generated support nodes in scene"
                        : "no support node for '" + target + "'");
    json arr = json::array();
    for (const std::string& n : removed) arr.push_back(n);
    return ok_result("removed " + std::to_string(removed.size()) +
                         " support node(s)",
                     {{"removed", arr},
                      {"count", static_cast<int>(removed.size())}});
}

CamResult wall_thicken_op(Scene& s, const json& op) {
    Profile pr;
    Part part;
    std::string err;
    if (!parse_profile(op, pr, err) || !resolve_one(s, op, part, err))
        return fail(err);
    Node& node = s.nodes[static_cast<size_t>(part.node)];
    if (mesh_shared(s, node.mesh))
        return fail("mesh of '" + part.name + "' is shared by multiple nodes");
    Mesh& mesh = s.meshes[static_cast<size_t>(node.mesh)];
    if (!mesh.skin.empty())
        return fail("wall_thicken refuses skinned mesh '" + part.name + "'");
    const double target_mm = num_of(op, "to_mm", pr.min_wall_mm);
    if (target_mm <= 0 || target_mm > 50)
        return fail("to_mm out of range (0, 50]");
    const ManufactureReport before = check_part(part, pr, -1.0, true);
    const double before_mm = before.min_wall_thickness * pr.unit_mm;
    if (before_mm >= target_mm) {
        return ok_result("wall already at " + std::to_string(before_mm) +
                             " mm; no change",
                         {{"part", part.name}, {"changed", false},
                          {"min_wall_mm_before", before_mm},
                          {"min_wall_mm_after", before_mm},
                          {"target_mm", target_mm}});
    }
    // Offset along area-weighted vertex normals (local space; node scale
    // folded in approximately through world-measured thickness), iterate
    // against measured thickness because corner normals dilute the offset.
    double applied_mm = 0;
    double current_mm = before_mm;
    for (int iter = 0; iter < 6 && current_mm < target_mm; ++iter) {
        std::vector<P> normals(mesh.positions.size());
        for (const Face& f : mesh.faces) {
            if (f.v.size() < 3) continue;
            const P a(mesh.positions[f.v[0]]);
            for (size_t k = 1; k + 1 < f.v.size(); ++k) {
                const P cr = cross(P(mesh.positions[f.v[k]]) - a,
                                   P(mesh.positions[f.v[k + 1]]) - a);
                for (uint32_t idx : {f.v[0], f.v[k], f.v[k + 1]})
                    normals[idx] = normals[idx] + cr;
            }
        }
        const double delta_units =
            (target_mm - current_mm) / pr.unit_mm / 2.0;
        for (size_t i = 0; i < mesh.positions.size(); ++i) {
            const P nrm = norm(normals[i]);
            Vec3& v = mesh.positions[i];
            v.x += static_cast<float>(nrm.x * delta_units);
            v.y += static_cast<float>(nrm.y * delta_units);
            v.z += static_cast<float>(nrm.z * delta_units);
        }
        applied_mm += (target_mm - current_mm);
        mesh_sync_render(mesh);
        const Part now = make_part(s, part.node);
        current_mm = check_part(now, pr, -1.0, true).min_wall_thickness *
                     pr.unit_mm;
    }
    const Part after = make_part(s, part.node);
    const ManufactureReport after_rep = check_part(after, pr, -1.0, true);
    return ok_result("thickened " + part.name + " wall " +
                         std::to_string(before_mm) + " -> " +
                         std::to_string(current_mm) + " mm",
                     {{"part", part.name},
                      {"changed", true},
                      {"min_wall_mm_before", before_mm},
                      {"min_wall_mm_after", current_mm},
                      {"target_mm", target_mm},
                      {"offset_applied_mm", applied_mm},
                      {"self_intersections_after", after_rep.self_intersections},
                      {"volume_mm3_before",
                       std::abs(part.volume) * pr.unit_mm * pr.unit_mm *
                           pr.unit_mm},
                      {"volume_mm3_after",
                       std::abs(after.volume) * pr.unit_mm * pr.unit_mm *
                           pr.unit_mm}});
}

CamResult tolerance_repair_op(Scene& s, const json& op) {
    Profile pr;
    Part a, b;
    std::string err;
    if (!parse_profile(op, pr, err) || !resolve_pair(s, op, a, b, err))
        return fail(err);
    const double target_mm = num_of(op, "target_clearance_mm", 0.2);
    if (target_mm < 0 || target_mm > 10)
        return fail("target_clearance_mm out of range [0, 10]");
    // Adjustable part: "adjust" name, default a.
    const std::string adjust_name = str_of(op, "adjust", a.name);
    Part& adj = (adjust_name == b.name) ? b : a;
    const Part& other = (adjust_name == b.name) ? a : b;
    if (adjust_name != a.name && adjust_name != b.name)
        return fail("adjust '" + adjust_name + "' is neither part");
    if (!require_unparented(s, adj.node, err)) return fail(err);
    const FitMeasure fm0 = measure_fit(a, b);
    const double before_mm = fm0.clearance * pr.unit_mm;
    if (fit_class(before_mm, target_mm) == "good") {
        return ok_result("fit already good; no change",
                         {{"a", a.name}, {"b", b.name}, {"changed", false},
                          {"clearance_mm_before", before_mm},
                          {"clearance_mm_after", before_mm},
                          {"class_after", "good"}});
    }
    // Characteristic radius: mean horizontal distance of samples from the
    // part centre; scaling by 1 - delta/r moves the surface by ~delta.
    const P centre = bbox_centre(adj);
    double radius = 0;
    const std::vector<P> samples = surface_samples(adj);
    for (const P& p : samples)
        radius += std::sqrt((p.x - centre.x) * (p.x - centre.x) +
                            (p.z - centre.z) * (p.z - centre.z));
    radius = samples.empty() ? 0 : radius / samples.size();
    if (radius < 1e-9)
        return fail("adjustable part '" + adj.name + "' has no radial extent");
    double clearance_mm = before_mm;
    double total_factor = 1.0;
    for (int iter = 0; iter < 6; ++iter) {
        const double delta_mm = target_mm - clearance_mm;
        if (std::abs(delta_mm) < 0.0005) break;
        // Positive delta (too tight): shrink adjustable part. But if the
        // adjustable part is the socket (other inside it), shrinking
        // tightens further; detect by which part's samples are inside.
        const FitMeasure fm = measure_fit(a, b);
        const bool adj_is_socket =
            (adjust_name == a.name) ? (fm.inside_b > fm.inside_a)
                                    : (fm.inside_a > fm.inside_b);
        const double sign = adj_is_socket ? 1.0 : -1.0;
        const double factor =
            1.0 + sign * (delta_mm / pr.unit_mm) / radius;
        if (factor < 0.5 || factor > 2.0)
            return fail("required scale factor " + std::to_string(factor) +
                        " is unreasonable; remodel the part");
        Node& n = s.nodes[static_cast<size_t>(adj.node)];
        const P c_before = bbox_centre(make_part(s, adj.node));
        n.scale.x *= static_cast<float>(factor);
        n.scale.y *= static_cast<float>(factor);
        n.scale.z *= static_cast<float>(factor);
        const P c_after = bbox_centre(make_part(s, adj.node));
        n.translation.x += static_cast<float>(c_before.x - c_after.x);
        n.translation.y += static_cast<float>(c_before.y - c_after.y);
        n.translation.z += static_cast<float>(c_before.z - c_after.z);
        total_factor *= factor;
        const Part a2 = make_part(s, a.node);
        const Part b2 = make_part(s, b.node);
        clearance_mm = measure_fit(a2, b2).clearance * pr.unit_mm;
        (void)other;
    }
    return ok_result("tolerance repair on " + adj.name + ": clearance " +
                         std::to_string(before_mm) + " -> " +
                         std::to_string(clearance_mm) + " mm",
                     {{"a", a.name},
                      {"b", b.name},
                      {"adjusted", adj.name},
                      {"changed", true},
                      {"scale_factor", total_factor},
                      {"clearance_mm_before", before_mm},
                      {"clearance_mm_after", clearance_mm},
                      {"target_clearance_mm", target_mm},
                      {"class_before", fit_class(before_mm, target_mm)},
                      {"class_after", fit_class(clearance_mm, target_mm)}});
}

CamResult print_split_op(Scene& s, const json& op) {
    Profile pr;
    Part part;
    std::string err;
    if (!parse_profile(op, pr, err) || !resolve_one(s, op, part, err))
        return fail(err);
    Node& node = s.nodes[static_cast<size_t>(part.node)];
    if (mesh_shared(s, node.mesh))
        return fail("mesh of '" + part.name + "' is shared by multiple nodes");
    const Mesh& mesh = s.meshes[static_cast<size_t>(node.mesh)];
    if (!mesh.skin.empty())
        return fail("print_split refuses skinned mesh '" + part.name + "'");
    if (!require_unparented(s, part.node, err)) return fail(err);
    const std::string axis_name = str_of(op, "axis", "y");
    int axis = axis_name == "x" ? 0 : axis_name == "z" ? 2 : 1;
    if (axis_name != "x" && axis_name != "y" && axis_name != "z")
        return fail("axis must be x, y or z");
    // Plane in world space; geometry baked to world in both halves.
    double at;
    if (op.contains("at") && op["at"].is_number()) {
        at = op["at"].get<double>();
    } else {
        const double frac = num_of(op, "fraction", 0.5);
        if (frac <= 0.01 || frac >= 0.99)
            return fail("fraction out of range (0.01, 0.99)");
        at = part.bmin[axis] + frac * (part.bmax[axis] - part.bmin[axis]);
    }
    if (at <= part.bmin[axis] || at >= part.bmax[axis])
        return fail("split plane does not cut part '" + part.name + "'");
    // Sutherland-Hodgman clip of every face against both half-spaces,
    // collecting cap segments on the plane.
    struct Builder {
        Mesh mesh;
        std::map<std::tuple<long long, long long, long long>, uint32_t> index;
        uint32_t add(const P& p) {
            auto key = std::make_tuple(
                static_cast<long long>(std::llround(p.x * 1e7)),
                static_cast<long long>(std::llround(p.y * 1e7)),
                static_cast<long long>(std::llround(p.z * 1e7)));
            auto it = index.find(key);
            if (it != index.end()) return it->second;
            const uint32_t id =
                static_cast<uint32_t>(mesh.positions.size());
            mesh.positions.push_back(Vec3{static_cast<float>(p.x),
                                          static_cast<float>(p.y),
                                          static_cast<float>(p.z)});
            index[key] = id;
            return id;
        }
    };
    Builder low, high;
    std::vector<std::pair<P, P>> cap_segs;
    for (const Face& f : part.world.faces) {
        std::vector<P> poly;
        for (uint32_t idx : f.v) poly.push_back(P(part.world.positions[idx]));
        for (int side = 0; side < 2; ++side) {
            std::vector<P> clipped;
            const double sign = side == 0 ? -1.0 : 1.0;  // low: <= at
            for (size_t i = 0; i < poly.size(); ++i) {
                const P& cur = poly[i];
                const P& prev = poly[(i + poly.size() - 1) % poly.size()];
                const double dc = sign * (cur[axis] - at);
                const double dp = sign * (prev[axis] - at);
                const bool cur_in = dc <= 1e-12, prev_in = dp <= 1e-12;
                auto intersect = [&]() {
                    const double t = dp / (dp - dc);
                    return prev + (cur - prev) * t;
                };
                if (cur_in) {
                    if (!prev_in) clipped.push_back(intersect());
                    clipped.push_back(cur);
                } else if (prev_in) {
                    clipped.push_back(intersect());
                }
            }
            if (clipped.size() >= 3) {
                Builder& b = side == 0 ? low : high;
                Face face;
                for (const P& p : clipped) face.v.push_back(b.add(p));
                b.mesh.faces.push_back(face);
            }
        }
        // Cap segment: edge crossings of the original face.
        std::vector<P> crossings;
        for (size_t i = 0; i < poly.size(); ++i) {
            const P& cur = poly[i];
            const P& prev = poly[(i + poly.size() - 1) % poly.size()];
            const double dc = cur[axis] - at, dp = prev[axis] - at;
            if ((dc < 0 && dp > 0) || (dc > 0 && dp < 0)) {
                const double t = dp / (dp - dc);
                crossings.push_back(prev + (cur - prev) * t);
            }
        }
        if (crossings.size() == 2)
            cap_segs.push_back({crossings[0], crossings[1]});
    }
    if (low.mesh.faces.empty() || high.mesh.faces.empty())
        return fail("split produced an empty half for '" + part.name + "'");
    // Cap both halves with a fan around the segment centroid. Exact for
    // star-shaped sections; volume check below names any deviation.
    P centroid;
    for (const auto& seg : cap_segs) centroid = centroid + seg.first + seg.second;
    if (!cap_segs.empty())
        centroid = centroid * (1.0 / (2.0 * cap_segs.size()));
    for (int side = 0; side < 2; ++side) {
        Builder& b = side == 0 ? low : high;
        const uint32_t centre = b.add(centroid);
        for (const auto& seg : cap_segs) {
            Face face;
            const uint32_t p0 = b.add(seg.first);
            const uint32_t p1 = b.add(seg.second);
            // Winding: low half cap faces +axis, high half faces -axis.
            if (side == 0) face.v = {centre, p0, p1};
            else face.v = {centre, p1, p0};
            // Fix orientation by checking the face normal's axis sign.
            const P a(b.mesh.positions[face.v[0]]);
            const P bb(b.mesh.positions[face.v[1]]);
            const P c(b.mesh.positions[face.v[2]]);
            const P nrm = cross(bb - a, c - a);
            const double want = side == 0 ? 1.0 : -1.0;
            if (nrm[axis] * want < 0) std::swap(face.v[1], face.v[2]);
            if (length(nrm) > 1e-14) b.mesh.faces.push_back(face);
        }
        mesh_sync_render(b.mesh);
    }
    const std::string name_a = str_of(op, "name_a", part.name + "_A");
    const std::string name_b = str_of(op, "name_b", part.name + "_B");
    if (s.find_node(name_a) >= 0 || s.find_node(name_b) >= 0)
        return fail("split target name already exists");
    const int material = node.material;
    const double volume_before = std::abs(part.volume);
    s.remove_node_at(part.node);
    double volume_after = 0;
    json names = json::array();
    for (auto* b : {&low, &high}) {
        const std::string nm = (b == &low) ? name_a : name_b;
        b->mesh.name = nm;
        s.meshes.push_back(std::move(b->mesh));
        Node n;
        n.type = NodeType::Mesh;
        n.name = nm;
        n.mesh = static_cast<int>(s.meshes.size()) - 1;
        n.material = material;
        const int idx = s.add_node(n);
        volume_after += std::abs(make_part(s, idx).volume);
        names.push_back(nm);
    }
    return ok_result("split " + part.name + " into " + name_a + " + " + name_b,
                     {{"part", part.name},
                      {"halves", names},
                      {"axis", axis_name},
                      {"at", at},
                      {"cap_segments", static_cast<int>(cap_segs.size())},
                      {"volume_mm3_before",
                       volume_before * pr.unit_mm * pr.unit_mm * pr.unit_mm},
                      {"volume_mm3_after",
                       volume_after * pr.unit_mm * pr.unit_mm * pr.unit_mm},
                      {"volume_preserved_fraction",
                       volume_before > 0 ? volume_after / volume_before : 0}});
}

CamResult print_scale_to_fit_op(Scene& s, const json& op) {
    Profile pr;
    Part part;
    std::string err;
    if (!parse_profile(op, pr, err) || !resolve_one(s, op, part, err))
        return fail(err);
    if (!require_unparented(s, part.node, err)) return fail(err);
    const double margin_mm = num_of(op, "margin_mm", 2.0);
    double factor = 1e300;
    const double size[3] = {(part.bmax.x - part.bmin.x) * pr.unit_mm,
                            (part.bmax.y - part.bmin.y) * pr.unit_mm,
                            (part.bmax.z - part.bmin.z) * pr.unit_mm};
    for (int i = 0; i < 3; ++i)
        if (size[i] > 0)
            factor = std::min(factor, (pr.bed_mm[i] - 2 * margin_mm) / size[i]);
    if (factor > 1e299) return fail("part '" + part.name + "' has no extent");
    const bool force = bool_of(op, "force", false);
    if (factor >= 1.0 && !force) {
        return ok_result(part.name + " already fits the bed; no change",
                         {{"part", part.name}, {"changed", false},
                          {"scale_factor", 1.0},
                          {"size_mm", json::array({size[0], size[1], size[2]})}});
    }
    const P centre = bbox_centre(part);
    Node& n = s.nodes[static_cast<size_t>(part.node)];
    n.scale.x *= static_cast<float>(factor);
    n.scale.y *= static_cast<float>(factor);
    n.scale.z *= static_cast<float>(factor);
    sit_on_bed(s, part.node, num_of(op, "bed_y", 0.0), true, centre);
    const Part after = make_part(s, part.node);
    const double asize[3] = {(after.bmax.x - after.bmin.x) * pr.unit_mm,
                             (after.bmax.y - after.bmin.y) * pr.unit_mm,
                             (after.bmax.z - after.bmin.z) * pr.unit_mm};
    return ok_result("scaled " + part.name + " by " + std::to_string(factor) +
                         " to fit the bed",
                     {{"part", part.name},
                      {"changed", true},
                      {"scale_factor", factor},
                      {"size_mm_before", json::array({size[0], size[1], size[2]})},
                      {"size_mm_after",
                       json::array({asize[0], asize[1], asize[2]})}});
}

CamResult part_nest_op(Scene& s, const json& op) {
    Profile pr;
    std::vector<Part> parts;
    std::string err;
    if (!load_parts_profile(s, op, pr, parts, err)) return fail(err);
    for (const Part& part : parts)
        if (!require_unparented(s, part.node, err)) return fail(err);
    const double gap_mm = num_of(op, "gap_mm", 3.0);
    const double bed_y = num_of(op, "bed_y", 0.0);
    const double gap = gap_mm / pr.unit_mm;
    const double bed_x = pr.bed_mm[0] / pr.unit_mm;
    const double bed_z = pr.bed_mm[2] / pr.unit_mm;
    // Shelf packing, tallest footprint first. All-or-nothing: compute the
    // layout before moving anything.
    std::vector<size_t> order(parts.size());
    for (size_t i = 0; i < parts.size(); ++i) order[i] = i;
    std::sort(order.begin(), order.end(), [&](size_t a, size_t b) {
        return (parts[a].bmax.z - parts[a].bmin.z) >
               (parts[b].bmax.z - parts[b].bmin.z);
    });
    std::vector<P> placement(parts.size());
    double cursor_x = gap, cursor_z = gap, shelf_depth = 0;
    for (size_t idx : order) {
        const Part& part = parts[idx];
        const double w = part.bmax.x - part.bmin.x;
        const double d = part.bmax.z - part.bmin.z;
        if (w + 2 * gap > bed_x || d + 2 * gap > bed_z)
            return fail("part '" + part.name + "' footprint exceeds the bed");
        if (cursor_x + w + gap > bed_x) {
            cursor_x = gap;
            cursor_z += shelf_depth + gap;
            shelf_depth = 0;
        }
        if (cursor_z + d + gap > bed_z)
            return fail("parts do not nest on one bed (" + part.name +
                        " overflows); nothing moved");
        placement[idx] = {cursor_x, bed_y, cursor_z};
        cursor_x += w + gap;
        shelf_depth = std::max(shelf_depth, d);
    }
    json arr = json::array();
    double used_area = 0;
    for (size_t i = 0; i < parts.size(); ++i) {
        Node& n = s.nodes[static_cast<size_t>(parts[i].node)];
        n.translation.x += static_cast<float>(placement[i].x - parts[i].bmin.x);
        n.translation.y += static_cast<float>(placement[i].y - parts[i].bmin.y);
        n.translation.z += static_cast<float>(placement[i].z - parts[i].bmin.z);
        used_area += (parts[i].bmax.x - parts[i].bmin.x) *
                     (parts[i].bmax.z - parts[i].bmin.z);
        arr.push_back({{"name", parts[i].name},
                       {"placed_min", p_json(placement[i])}});
    }
    return ok_result("nested " + std::to_string(parts.size()) +
                         " part(s) on the bed",
                     {{"profile", profile_json(pr)},
                      {"parts", arr},
                      {"bed_utilization", used_area / (bed_x * bed_z)},
                      {"gap_mm", gap_mm}});
}

CamResult void_drain_hole_op(Scene& s, const json& op) {
    Profile pr;
    Part part;
    std::string err;
    if (!parse_profile(op, pr, err) || !resolve_one(s, op, part, err))
        return fail(err);
    Node& node = s.nodes[static_cast<size_t>(part.node)];
    if (mesh_shared(s, node.mesh))
        return fail("mesh of '" + part.name + "' is shared by multiple nodes");
    if (!require_unparented(s, part.node, err)) return fail(err);
    const double radius_mm = num_of(op, "radius_mm", 1.5);
    if (radius_mm < 0.1 || radius_mm > 50)
        return fail("radius_mm out of range [0.1, 50]");
    // Hole axis and entry point in world space; default: up through the
    // part centre (a resin drain at the top, flipped before printing).
    P axis{0, 1, 0};
    if (op.contains("axis") && op["axis"].is_array() && op["axis"].size() == 3)
        axis = norm(P(op["axis"][0].get<double>(), op["axis"][1].get<double>(),
                      op["axis"][2].get<double>()));
    if (length(axis) < 0.5) return fail("axis cannot be zero");
    P point = bbox_centre(part);
    if (op.contains("point") && op["point"].is_array() &&
        op["point"].size() == 3)
        point = P(op["point"][0].get<double>(), op["point"][1].get<double>(),
                  op["point"][2].get<double>());
    const ManufactureReport before = check_part(part, pr, -1.0, true);
    // Exact boolean in world space via the solid kernel.
    Solid solid;
    if (!solid_from_mesh(part.world, solid, err))
        return fail("void_drain_hole: '" + part.name + "' is not a closed "
                    "solid: " + err);
    const double diag = length(part.bmax - part.bmin);
    const double r = radius_mm / pr.unit_mm;
    Mesh cyl = make_primitive(PrimType::Cylinder,
                              Vec3{static_cast<float>(2 * r),
                                   static_cast<float>(2 * diag + 1),
                                   static_cast<float>(2 * r)},
                              32);
    // Orient cylinder Y axis onto `axis`, centre on `point`.
    P helper = std::abs(axis.y) < 0.9 ? P{0, 1, 0} : P{1, 0, 0};
    const P tx = norm(cross(helper, axis));
    const P tz = cross(tx, axis);
    for (Vec3& v : cyl.positions) {
        const P local(v);
        const P w = point + tx * local.x + axis * local.y + tz * local.z;
        v = Vec3{static_cast<float>(w.x), static_cast<float>(w.y),
                 static_cast<float>(w.z)};
    }
    Solid drill;
    if (!solid_from_mesh(cyl, drill, err))
        return fail("void_drain_hole: drill construction failed: " + err);
    Solid result;
    if (!solid_boolean(solid, drill, SolidBoolOp::Difference, result, err))
        return fail("void_drain_hole: boolean refused: " + err);
    Mesh drilled = solid_to_mesh(result);
    drilled.name = s.meshes[static_cast<size_t>(node.mesh)].name;
    mesh_sync_render(drilled);
    s.meshes[static_cast<size_t>(node.mesh)] = std::move(drilled);
    // Geometry is now world-baked; reset the node transform.
    node.translation = Vec3{0, 0, 0};
    node.rotation_deg = Vec3{0, 0, 0};
    node.scale = Vec3{1, 1, 1};
    const Part after = make_part(s, part.node);
    const ManufactureReport after_rep = check_part(after, pr, -1.0, true);
    return ok_result("drilled drain hole in " + part.name,
                     {{"part", part.name},
                      {"radius_mm", radius_mm},
                      {"axis", p_json(axis)},
                      {"point", p_json(point)},
                      {"void_shells_before", before.void_shells},
                      {"void_shells_after", after_rep.void_shells},
                      {"volume_mm3_before",
                       std::abs(part.volume) * pr.unit_mm * pr.unit_mm *
                           pr.unit_mm},
                      {"volume_mm3_after",
                       std::abs(after.volume) * pr.unit_mm * pr.unit_mm *
                           pr.unit_mm},
                      {"watertight_after", after_rep.watertight}});
}

CamResult cam_repair_pass_op(Scene& s, const json& op) {
    Profile pr;
    std::string err;
    if (!parse_profile(op, pr, err)) return fail(err);
    json gate_before = printability_gate_op(s, op).data;
    json actions = json::array();
    json refused = json::array();
    auto run = [&](const std::string& action, json sub,
                   CamResult (*fn)(Scene&, const json&)) {
        sub["profile"] = pr.name;
        sub["unit_mm"] = pr.unit_mm;
        CamResult r = fn(s, sub);
        if (r.ok) actions.push_back({{"action", action}, {"data", r.data}});
        else refused.push_back({{"action", action}, {"reason", r.message}});
        return r;
    };
    std::vector<Part> parts;
    if (!resolve_parts(s, op, parts, err)) return fail(err);
    for (const Part& part : parts) {
        json sub = op;
        sub["target"] = part.name;
        const ManufactureReport rep = check_part(part, pr, -1.0, true);
        const double size[3] = {(part.bmax.x - part.bmin.x) * pr.unit_mm,
                                (part.bmax.y - part.bmin.y) * pr.unit_mm,
                                (part.bmax.z - part.bmin.z) * pr.unit_mm};
        bool fits = true;
        for (int i = 0; i < 3; ++i)
            if (size[i] > pr.bed_mm[i]) fits = false;
        if (!fits) run("print_scale_to_fit", sub, print_scale_to_fit_op);
        if (rep.min_wall_thickness < pr.min_wall_units())
            run("wall_thicken", sub, wall_thicken_op);
        const Part now = make_part(s, part.node);
        if (measure_overhang(now, pr).fraction >
            num_of(op, "max_overhang_fraction", 0.3)) {
            run("print_orient_apply", sub, print_orient_apply_op);
            const Part oriented = make_part(s, part.node);
            if (measure_overhang(oriented, pr).fraction >
                num_of(op, "max_overhang_fraction", 0.3))
                run("support_generate", sub, support_generate_op);
        }
        if (rep.void_shells > 0 && bool_of(op, "drill_drains", false))
            run("void_drain_hole", sub, void_drain_hole_op);
    }
    if (op.contains("a") && op.contains("b"))
        run("tolerance_repair", op, tolerance_repair_op);
    json gate_after = printability_gate_op(s, op).data;
    return ok_result("CAM repair pass: " + std::to_string(actions.size()) +
                         " action(s), " + std::to_string(refused.size()) +
                         " refused",
                     {{"profile", profile_json(pr)},
                      {"actions", actions},
                      {"refused", refused},
                      {"defects_before",
                       static_cast<int>(gate_before["defects"].size())},
                      {"defects_after",
                       static_cast<int>(gate_after["defects"].size())},
                      {"passed_before", gate_before["passed"]},
                      {"passed_after", gate_after["passed"]}});
}

}  // namespace kiln
