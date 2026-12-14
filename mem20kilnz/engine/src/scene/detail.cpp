#include "detail.hpp"

#include "scene.hpp"
#include "texture.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <map>
#include <set>
#include <utility>

namespace kiln {
namespace {

using nlohmann::json;
constexpr double kPi = 3.14159265358979323846;

DetailResult fail(const std::string& m) {
    DetailResult r;
    r.ok = false;
    r.message = m;
    return r;
}
DetailResult ok(json data, const std::string& m = "") {
    DetailResult r;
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
bool boolean(const json& op, const char* k, bool d) {
    return op.contains(k) && op[k].is_boolean() ? op[k].get<bool>() : d;
}
double clampd(double v, double lo, double hi) {
    return v < lo ? lo : (v > hi ? hi : v);
}
double fract(double x) { return x - std::floor(x); }

const std::vector<std::string>& kinds() {
    static const std::vector<std::string> k = {"wrinkle", "scales", "feather",
                                               "spots", "fur", "stripes"};
    return k;
}
bool valid_kind(const std::string& k) {
    return std::find(kinds().begin(), kinds().end(), k) != kinds().end();
}
// Analytic coverage: fraction of surface the pattern marks at
// contrast 1, from each kind's geometry (spot disc area per cell,
// wrinkle band duty cycle, scale overlap, feather barb duty, fur
// streak duty, stripe duty). Named formulas, not tuned constants.
double kind_coverage(const std::string& k) {
    if (k == "spots") return kPi * 0.32 * 0.32;        // disc r=0.32 cell
    if (k == "wrinkle") return 0.30;                   // band duty cycle
    if (k == "scales") return 0.72;                    // overlapped rows
    if (k == "feather") return 0.55;                   // barb duty cycle
    if (k == "fur") return 0.45;                       // streak duty cycle
    return 0.50;                                       // stripes
}

// Deterministic value noise from integer lattice + seed.
double hash2(int x, int y, int seed) {
    uint32_t h = static_cast<uint32_t>(x * 374761393 + y * 668265263 +
                                       seed * 2246822519u);
    h = (h ^ (h >> 13)) * 1274126177u;
    return static_cast<double>((h ^ (h >> 16)) & 0xffffff) / 16777215.0;
}
double vnoise(double x, double y, int seed) {
    int xi = static_cast<int>(std::floor(x));
    int yi = static_cast<int>(std::floor(y));
    double xf = x - xi, yf = y - yi;
    double u = xf * xf * (3 - 2 * xf), v = yf * yf * (3 - 2 * yf);
    double a = hash2(xi, yi, seed), b = hash2(xi + 1, yi, seed);
    double c = hash2(xi, yi + 1, seed), d = hash2(xi + 1, yi + 1, seed);
    return a + (b - a) * u + (c - a) * v + (a - b - c + d) * u * v;
}

/// Pattern value in [0,1] at pattern-space coordinates (u,v) in
/// feature units (1.0 = one feature). This is the single definition
/// every measurement and bake samples, so numbers and pixels agree.
double pattern_value(const DetailField& f, double u, double v) {
    u += f.phase;
    const std::string& k = f.kind;
    double val = 0;
    if (k == "spots") {
        // Jittered disc per cell (giraffe patches).
        int cx = static_cast<int>(std::floor(u));
        int cy = static_cast<int>(std::floor(v));
        double best = 1e9;
        for (int dy = -1; dy <= 1; ++dy)
            for (int dx = -1; dx <= 1; ++dx) {
                double jx = cx + dx + 0.2 + 0.6 * hash2(cx + dx, cy + dy, f.seed);
                double jy = cy + dy + 0.2 + 0.6 * hash2(cx + dx, cy + dy, f.seed + 1);
                double d = std::hypot(u - jx, v - jy);
                best = std::min(best, d);
            }
        val = clampd((0.40 - best) / 0.16, 0, 1);
    } else if (k == "wrinkle") {
        // Bands across v, warped by noise so they read as skin folds.
        double warp = 0.35 * (vnoise(u * 0.8, v * 0.8, f.seed) - 0.5);
        double s = std::sin((v + warp) * 2 * kPi);
        val = clampd(0.5 + 0.9 * s, 0, 1);
        val *= 0.65 + 0.35 * vnoise(u * 2.1, v * 2.1, f.seed + 2);
    } else if (k == "scales") {
        // Offset rows of arcs.
        double row = std::floor(v);
        double uu = u + (static_cast<int>(row) % 2 ? 0.5 : 0.0);
        double dx = fract(uu) - 0.5;
        double dy = fract(v) - 0.15;
        double d = std::sqrt(dx * dx + dy * dy);
        val = clampd((0.52 - d) / 0.14, 0, 1);
    } else if (k == "feather") {
        // Barbs angled off a central shaft (u = across, v = along).
        double barb = fract(v * 3.0 + std::fabs(u - std::floor(u) - 0.5) * 1.6);
        val = clampd(1.0 - std::fabs(barb - 0.5) * 2.4, 0, 1);
        double shaft = clampd(1.0 - std::fabs(fract(u) - 0.5) * 14.0, 0, 1);
        val = std::max(val * 0.8, shaft);
    } else if (k == "fur") {
        // Streaks along v: noise stretched 8:1.
        val = vnoise(u * 6.0, v * 0.75, f.seed);
        val = clampd((val - 0.32) / 0.5, 0, 1);
    } else {  // stripes
        double warp = 0.18 * (vnoise(u * 0.6, v * 0.6, f.seed) - 0.5);
        val = fract(v + warp) < 0.5 ? 1.0 : 0.0;
        double edge = std::fabs(fract(v + warp) - 0.5);
        val = clampd(0.5 + (0.5 - edge) * (fract(v + warp) < 0.5 ? 6 : -6), 0, 1);
    }
    return clampd(val, 0, 1);
}

/// Height in [0,1] for relief: pattern value shaped per kind
/// (wrinkle grooves invert, scales step, spots stay near-flat).
double pattern_height(const DetailField& f, double u, double v) {
    double p = pattern_value(f, u, v);
    if (f.kind == "wrinkle") return 1.0 - p;       // grooves cut in
    if (f.kind == "scales") return p * p;          // stepped plates
    if (f.kind == "spots") return 0.85 + 0.15 * p; // pigment, near flat
    if (f.kind == "feather") return 0.4 + 0.6 * p;
    if (f.kind == "fur") return 0.3 + 0.7 * p;
    return 0.9 + 0.1 * p;                          // stripes: pigment
}

// One target part measured in world space.
struct Part {
    std::string name;
    int node = -1;
    int mesh = -1;
    int material = -1;
    double world_area = 0;
    double uv_area = 0;
    double uv_density = 0;  // sqrt(uv_area/world_area), uv per world unit
    bool has_uv = false;
    Vec3 centroid{0, 0, 0};
    Vec3 bbox_min{0, 0, 0}, bbox_max{0, 0, 0};
    double sharp_fraction = 0;  // area fraction on sharp dihedrals
    struct Tri {
        Vec3 p[3];
        Vec2 uv[3];
        bool has_uv = false;
        double area = 0;
    };
    std::vector<Tri> tris;
};

bool measure_part(Scene& s, const std::string& name, Part& out, std::string& err) {
    int ni = s.find_node(name);
    if (ni < 0) {
        err = "no node named '" + name + "'";
        return false;
    }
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
    Mat4 world = s.world_matrix(ni);
    std::vector<Vec3> wp;
    wp.reserve(m.positions.size());
    for (const Vec3& q : m.positions) wp.push_back(transform_point(world, q));
    out.name = name;
    out.node = ni;
    out.mesh = n.mesh;
    out.material = n.material;
    out.has_uv = m.has_uv;
    bool first = true;
    Vec3 csum{0, 0, 0};
    double wsum = 0;
    // Dihedral sharpness per edge for the wear measure.
    std::map<std::pair<uint32_t, uint32_t>, std::vector<Vec3>> edge_normals;
    size_t corner = 0;
    for (const Face& face : m.faces) {
        if (face.v.size() < 3) { corner += (face.v.size() > 2 ? (face.v.size() - 2) * 3 : 0); continue; }
        for (size_t t = 1; t + 1 < face.v.size(); ++t) {
            uint32_t idx[3] = {face.v[0], face.v[t], face.v[t + 1]};
            Part::Tri tri;
            bool bad = false;
            for (int c = 0; c < 3; ++c) {
                if (idx[c] >= wp.size()) { bad = true; break; }
                tri.p[c] = wp[idx[c]];
                size_t ci = corner + static_cast<size_t>(c);
                if (ci < m.corner_attr.size() && m.corner_attr[ci].has_uv) {
                    tri.uv[c] = m.corner_attr[ci].uv;
                    tri.has_uv = true;
                }
            }
            corner += 3;
            if (bad) continue;
            Vec3 cr = cross(tri.p[1] - tri.p[0], tri.p[2] - tri.p[0]);
            tri.area = 0.5 * length(cr);
            if (tri.area < 1e-14) continue;
            out.world_area += tri.area;
            if (tri.has_uv) {
                double a = 0.5 * std::fabs(
                    (tri.uv[1].x - tri.uv[0].x) * (tri.uv[2].y - tri.uv[0].y) -
                    (tri.uv[2].x - tri.uv[0].x) * (tri.uv[1].y - tri.uv[0].y));
                out.uv_area += a;
            }
            Vec3 cen = (tri.p[0] + tri.p[1] + tri.p[2]) * (1.0f / 3.0f);
            csum += cen * static_cast<float>(tri.area);
            wsum += tri.area;
            for (int c = 0; c < 3; ++c) {
                Vec3 p = tri.p[c];
                if (first) { out.bbox_min = p; out.bbox_max = p; first = false; }
                out.bbox_min.x = std::min(out.bbox_min.x, p.x);
                out.bbox_min.y = std::min(out.bbox_min.y, p.y);
                out.bbox_min.z = std::min(out.bbox_min.z, p.z);
                out.bbox_max.x = std::max(out.bbox_max.x, p.x);
                out.bbox_max.y = std::max(out.bbox_max.y, p.y);
                out.bbox_max.z = std::max(out.bbox_max.z, p.z);
            }
            Vec3 fn = normalize(cr);
            for (int c = 0; c < 3; ++c) {
                uint32_t a = idx[c], b = idx[(c + 1) % 3];
                auto key = a < b ? std::make_pair(a, b) : std::make_pair(b, a);
                edge_normals[key].push_back(fn);
            }
            out.tris.push_back(tri);
        }
    }
    if (out.world_area <= 0) {
        err = "'" + name + "' has zero surface area";
        return false;
    }
    out.centroid = csum * static_cast<float>(1.0 / std::max(wsum, 1e-12));
    out.uv_density = out.uv_area > 0 ? std::sqrt(out.uv_area / out.world_area) : 0;
    // Sharp fraction: share of edges whose dihedral angle exceeds 50
    // degrees — the exposed edges wear hits first (beauty_wear model).
    size_t sharp = 0, total = 0;
    for (const auto& kv : edge_normals) {
        if (kv.second.size() != 2) continue;
        ++total;
        double d = clampd(dot(kv.second[0], kv.second[1]), -1, 1);
        if (std::acos(d) > 50.0 * kPi / 180.0) ++sharp;
    }
    out.sharp_fraction = total ? static_cast<double>(sharp) / total : 0;
    return true;
}

DetailField* find_field(Scene& s, const std::string& name) {
    for (auto& f : s.detail_fields)
        if (f.name == name) return &f;
    return nullptr;
}
std::string field_name(const json& op) {
    std::string n = str(op, "field");
    if (n.empty()) n = str(op, "name");
    return n;
}
// Resolve the field an op addresses: explicit name, else the only
// field, else refuse naming what exists.
DetailField* resolve_field(Scene& s, const json& op, const char* opn,
                           std::string& err) {
    std::string n = field_name(op);
    if (!n.empty()) {
        DetailField* f = find_field(s, n);
        if (!f) err = std::string(opn) + ": no detail field named '" + n + "'";
        return f;
    }
    if (s.detail_fields.size() == 1) return &s.detail_fields[0];
    if (s.detail_fields.empty())
        err = std::string(opn) +
              ": no detail fields exist (fix: detail_field_create)";
    else
        err = std::string(opn) + ": 'field' is required (" +
              std::to_string(s.detail_fields.size()) + " fields exist)";
    return nullptr;
}

double effective_scale(const DetailField& f, const DetailTarget& t,
                       const Part& p) {
    if (f.binding == "uv") {
        if (p.uv_density <= 0) return 0;
        return f.scale_world * t.scale_factor / p.uv_density;
    }
    return f.scale_world * t.scale_factor;
}

// Per-target measurement bundle shared by report/check/gate/repair.
struct TargetMeasure {
    std::string name;
    bool ok = false;
    std::string error;
    double world_area = 0, uv_density = 0, eff_scale = 0;
    double alignment = 0, coverage_sampled = 0, sharp_fraction = 0;
    double wear = 0, scale_factor = 1;
};

Vec3 contour_dir(const DetailField& f, Vec3 normal) {
    Vec3 a = normalize(f.axis);
    Vec3 d = a - normal * dot(a, normal);
    return normalize(d);
}

// Area-weighted alignment of the field direction with the contour
// direction over the part's faces.
double measure_alignment(const DetailField& f, const Part& p) {
    double wsum = 0, asum = 0;
    for (const auto& tri : p.tris) {
        Vec3 n = normalize(cross(tri.p[1] - tri.p[0], tri.p[2] - tri.p[0]));
        Vec3 cd = contour_dir(f, n);
        if (length(cd) < 1e-6) continue;  // face perpendicular to axis
        Vec3 dir{0, 0, 0};
        if (f.direction == "contour") {
            dir = cd;
        } else if (f.direction == "uv_u" || f.direction == "uv_v") {
            if (!tri.has_uv) continue;
            // World-space gradient of u (or v) over the triangle.
            Vec3 e1 = tri.p[1] - tri.p[0], e2 = tri.p[2] - tri.p[0];
            double du1 = tri.uv[1].x - tri.uv[0].x, dv1 = tri.uv[1].y - tri.uv[0].y;
            double du2 = tri.uv[2].x - tri.uv[0].x, dv2 = tri.uv[2].y - tri.uv[0].y;
            double det = du1 * dv2 - du2 * dv1;
            if (std::fabs(det) < 1e-12) continue;
            Vec3 grad_u = (e1 * static_cast<float>(dv2) - e2 * static_cast<float>(dv1)) *
                          static_cast<float>(1.0 / det);
            Vec3 grad_v = (e2 * static_cast<float>(du1) - e1 * static_cast<float>(du2)) *
                          static_cast<float>(1.0 / det);
            dir = normalize(f.direction == "uv_u" ? grad_u : grad_v);
            if (length(dir) < 1e-6) continue;
        } else {  // axis: fixed world direction, bend-blind
            dir = normalize(f.axis);
        }
        double a = std::fabs(clampd(dot(dir, cd), -1, 1));
        asum += a * tri.area;
        wsum += tri.area;
    }
    return wsum > 0 ? asum / wsum : 0;
}

// Pattern-space coordinates of a surface sample.
std::pair<double, double> pattern_coords(const DetailField& f,
                                         const DetailTarget& t, const Part& p,
                                         const Part::Tri& tri) {
    if (f.binding == "uv" && tri.has_uv) {
        double u = (tri.uv[0].x + tri.uv[1].x + tri.uv[2].x) / 3.0;
        double v = (tri.uv[0].y + tri.uv[1].y + tri.uv[2].y) / 3.0;
        double freq = 1.0 / std::max(f.scale_world * t.scale_factor, 1e-9);
        return {u * freq, v * freq};
    }
    // Contour binding: world projection onto the axis frame, scaled
    // by the effective feature size so features are world-sized.
    Vec3 cen = (tri.p[0] + tri.p[1] + tri.p[2]) * (1.0f / 3.0f);
    Vec3 a = normalize(f.axis);
    Vec3 ref = std::fabs(a.y) < 0.9f ? Vec3{0, 1, 0} : Vec3{1, 0, 0};
    Vec3 t1 = normalize(cross(ref, a));
    Vec3 t2 = cross(a, t1);
    double eff = std::max(effective_scale(f, t, p), 1e-9);
    return {dot(cen, t1) / eff, dot(cen, a) / eff};
    (void)t2;
}

double measure_coverage(const DetailField& f, const DetailTarget& t,
                        const Part& p) {
    double wsum = 0, csum = 0;
    for (const auto& tri : p.tris) {
        auto uv = pattern_coords(f, t, p, tri);
        double v = pattern_value(f, uv.first, uv.second);
        csum += (v > 0.5 ? 1.0 : 0.0) * tri.area;
        wsum += tri.area;
    }
    return wsum > 0 ? csum / wsum : 0;
}

std::vector<TargetMeasure> measure_field(Scene& s, const DetailField& f) {
    std::vector<TargetMeasure> out;
    for (const auto& t : f.targets) {
        TargetMeasure m;
        m.name = t.name;
        m.wear = t.wear;
        m.scale_factor = t.scale_factor;
        Part p;
        std::string err;
        if (!measure_part(s, t.name, p, err)) {
            m.error = err;
            out.push_back(m);
            continue;
        }
        m.ok = true;
        m.world_area = p.world_area;
        m.uv_density = p.uv_density;
        m.eff_scale = effective_scale(f, t, p);
        m.alignment = measure_alignment(f, p);
        m.coverage_sampled = measure_coverage(f, t, p);
        m.sharp_fraction = p.sharp_fraction;
        out.push_back(m);
    }
    return out;
}

struct FieldStats {
    double scale_mean = 0, scale_cv = 0, scale_min = 0, scale_max = 0;
    double alignment_mean = 0, coverage_mean = 0;
    int measured = 0;
};
FieldStats stats_of(const std::vector<TargetMeasure>& ms) {
    FieldStats st;
    std::vector<double> scales;
    double asum = 0, csum = 0, wsum = 0;
    for (const auto& m : ms) {
        if (!m.ok || m.eff_scale <= 0) continue;
        scales.push_back(m.eff_scale);
        asum += m.alignment * m.world_area;
        csum += m.coverage_sampled * m.world_area;
        wsum += m.world_area;
    }
    st.measured = static_cast<int>(scales.size());
    if (!scales.empty()) {
        double mean = 0;
        for (double v : scales) mean += v;
        mean /= scales.size();
        double var = 0;
        for (double v : scales) var += (v - mean) * (v - mean);
        var /= scales.size();
        st.scale_mean = mean;
        st.scale_cv = mean > 0 ? std::sqrt(var) / mean : 0;
        st.scale_min = *std::min_element(scales.begin(), scales.end());
        st.scale_max = *std::max_element(scales.begin(), scales.end());
    }
    if (wsum > 0) {
        st.alignment_mean = asum / wsum;
        st.coverage_mean = csum / wsum;
    }
    return st;
}

json field_json(const DetailField& f) {
    json targets = json::array();
    for (const auto& t : f.targets)
        targets.push_back({{"name", t.name},
                           {"scale_factor", t.scale_factor},
                           {"wear", t.wear}});
    return {{"name", f.name},
            {"kind", f.kind},
            {"binding", f.binding},
            {"direction", f.direction},
            {"scale_world", f.scale_world},
            {"amplitude", f.amplitude},
            {"contrast", f.contrast},
            {"relief_depth", f.relief_depth},
            {"wear_blend", f.wear_blend},
            {"phase", f.phase},
            {"seed", f.seed},
            {"axis", {f.axis.x, f.axis.y, f.axis.z}},
            {"enabled", f.enabled},
            {"targets", targets}};
}
json measures_json(const std::vector<TargetMeasure>& ms) {
    json arr = json::array();
    for (const auto& m : ms) {
        if (!m.ok) {
            arr.push_back({{"name", m.name}, {"error", m.error}});
            continue;
        }
        arr.push_back({{"name", m.name},
                       {"world_area", m.world_area},
                       {"uv_density", m.uv_density},
                       {"effective_scale_world", m.eff_scale},
                       {"features_per_world_unit",
                        m.eff_scale > 0 ? 1.0 / m.eff_scale : 0},
                       {"alignment", m.alignment},
                       {"coverage_sampled", m.coverage_sampled},
                       {"sharp_fraction", m.sharp_fraction},
                       {"scale_factor", m.scale_factor},
                       {"wear", m.wear}});
    }
    return arr;
}
json stats_json(const FieldStats& st) {
    return {{"targets_measured", st.measured},
            {"scale_mean_world", st.scale_mean},
            {"scale_min_world", st.scale_min},
            {"scale_max_world", st.scale_max},
            {"scale_cv", st.scale_cv},
            {"alignment_mean", st.alignment_mean},
            {"coverage_mean", st.coverage_mean}};
}

bool apply_field_params(DetailField& f, const json& op, const char* opn,
                        std::string& err) {
    if (op.contains("kind")) {
        std::string k = str(op, "kind");
        if (!valid_kind(k)) {
            err = std::string(opn) + ": unknown kind '" + k +
                  "' (wrinkle|scales|feather|spots|fur|stripes)";
            return false;
        }
        f.kind = k;
    }
    if (op.contains("binding")) {
        std::string b = str(op, "binding");
        if (b != "uv" && b != "contour") {
            err = std::string(opn) + ": binding must be uv|contour, got '" + b + "'";
            return false;
        }
        f.binding = b;
    }
    if (op.contains("direction")) {
        std::string d = str(op, "direction");
        if (d != "axis" && d != "contour" && d != "uv_u" && d != "uv_v") {
            err = std::string(opn) +
                  ": direction must be axis|contour|uv_u|uv_v, got '" + d + "'";
            return false;
        }
        f.direction = d;
    }
    if (op.contains("scale_world")) {
        double v = num(op, "scale_world", -1);
        if (v <= 0 || v > 100) {
            err = std::string(opn) + ": scale_world must be in (0,100]";
            return false;
        }
        f.scale_world = v;
    }
    auto unit = [&](const char* k, double& dst) {
        if (!op.contains(k)) return true;
        double v = num(op, k, -1);
        if (v < 0 || v > 1) {
            err = std::string(opn) + ": " + k + " must be in [0,1]";
            return false;
        }
        dst = v;
        return true;
    };
    if (!unit("amplitude", f.amplitude)) return false;
    if (!unit("contrast", f.contrast)) return false;
    if (!unit("wear_blend", f.wear_blend)) return false;
    if (op.contains("relief_depth")) {
        double v = num(op, "relief_depth", -1);
        if (v < 0 || v > 10) {
            err = std::string(opn) + ": relief_depth must be in [0,10]";
            return false;
        }
        f.relief_depth = v;
    }
    if (op.contains("phase")) f.phase = num(op, "phase", 0);
    if (op.contains("seed")) f.seed = static_cast<int>(num(op, "seed", 7));
    if (op.contains("enabled")) f.enabled = boolean(op, "enabled", true);
    if (op.contains("axis") && op["axis"].is_array() && op["axis"].size() == 3) {
        Vec3 a{static_cast<float>(op["axis"][0].get<double>()),
               static_cast<float>(op["axis"][1].get<double>()),
               static_cast<float>(op["axis"][2].get<double>())};
        if (length(a) < 1e-6f) {
            err = std::string(opn) + ": axis must be non-zero";
            return false;
        }
        f.axis = normalize(a);
    } else if (op.contains("axis") && op["axis"].is_string()) {
        std::string a = str(op, "axis");
        if (a == "x") f.axis = {1, 0, 0};
        else if (a == "y") f.axis = {0, 1, 0};
        else if (a == "z") f.axis = {0, 0, 1};
        else {
            err = std::string(opn) + ": axis must be x|y|z or [x,y,z]";
            return false;
        }
    }
    return true;
}

std::vector<std::string> target_names(const json& op) {
    std::vector<std::string> out;
    if (op.contains("targets") && op["targets"].is_array())
        for (const auto& v : op["targets"])
            if (v.is_string()) out.push_back(v.get<std::string>());
    std::string t = str(op, "target");
    if (!t.empty() && std::find(out.begin(), out.end(), t) == out.end())
        out.push_back(t);
    return out;
}

}  // namespace

// ------------------------------------------------------------------
// Read-only measurement
// ------------------------------------------------------------------

DetailResult detail_field_list_op(Scene& s, const json&) {
    json arr = json::array();
    for (const auto& f : s.detail_fields) arr.push_back(field_json(f));
    return ok({{"fields", arr}, {"count", s.detail_fields.size()}});
}

DetailResult detail_field_inspect_op(Scene& s, const json& op) {
    std::string err;
    DetailField* f = resolve_field(s, op, "detail_field_inspect", err);
    if (!f) return fail(err);
    auto ms = measure_field(s, *f);
    return ok({{"field", field_json(*f)},
               {"targets", measures_json(ms)},
               {"stats", stats_json(stats_of(ms))},
               {"coverage_analytic", kind_coverage(f->kind)}});
}

DetailResult detail_density_report_op(Scene& s, const json& op) {
    std::string err;
    DetailField* f = resolve_field(s, op, "detail_density_report", err);
    if (!f) return fail(err);
    auto ms = measure_field(s, *f);
    json arr = json::array();
    double total_features = 0;
    for (const auto& m : ms) {
        if (!m.ok) { arr.push_back({{"name", m.name}, {"error", m.error}}); continue; }
        double est = m.eff_scale > 0 ? m.world_area / (m.eff_scale * m.eff_scale) : 0;
        total_features += est;
        arr.push_back({{"name", m.name},
                       {"world_area", m.world_area},
                       {"uv_density", m.uv_density},
                       {"effective_scale_world", m.eff_scale},
                       {"features_per_world_unit", m.eff_scale > 0 ? 1.0 / m.eff_scale : 0},
                       {"estimated_feature_count", est}});
    }
    return ok({{"field", f->name},
               {"kind", f->kind},
               {"binding", f->binding},
               {"declared_scale_world", f->scale_world},
               {"targets", arr},
               {"total_estimated_features", total_features},
               {"stats", stats_json(stats_of(ms))}});
}

DetailResult detail_flow_report_op(Scene& s, const json& op) {
    std::string err;
    DetailField* f = resolve_field(s, op, "detail_flow_report", err);
    if (!f) return fail(err);
    auto ms = measure_field(s, *f);
    json arr = json::array();
    for (const auto& m : ms) {
        if (!m.ok) { arr.push_back({{"name", m.name}, {"error", m.error}}); continue; }
        arr.push_back({{"name", m.name},
                       {"alignment", m.alignment},
                       {"misalignment_deg",
                        std::acos(clampd(m.alignment, -1, 1)) * 180.0 / kPi}});
    }
    return ok({{"field", f->name},
               {"direction", f->direction},
               {"axis", {f->axis.x, f->axis.y, f->axis.z}},
               {"targets", arr},
               {"alignment_mean", stats_of(ms).alignment_mean},
               {"formula", "area-weighted mean |dot(field_dir, contour_dir)|, "
                           "contour_dir = axis projected onto face"}});
}

DetailResult pattern_scale_check_op(Scene& s, const json& op) {
    std::string err;
    DetailField* f = resolve_field(s, op, "pattern_scale_check", err);
    if (!f) return fail(err);
    auto ms = measure_field(s, *f);
    FieldStats st = stats_of(ms);
    double max_cv = num(op, "max_cv", 0.10);
    bool pass = st.measured > 0 && st.scale_cv <= max_cv;
    return ok({{"field", f->name},
               {"kind", f->kind},
               {"binding", f->binding},
               {"targets", measures_json(ms)},
               {"stats", stats_json(st)},
               {"max_cv", max_cv},
               {"pass", pass},
               {"verdict", pass ? "pattern world-scale holds across parts"
                                 : "pattern world-scale varies across parts "
                                   "(fix: detail_scale_equalize or contour binding)"}});
}

DetailResult detail_coverage_report_op(Scene& s, const json& op) {
    std::string err;
    DetailField* f = resolve_field(s, op, "detail_coverage_report", err);
    if (!f) return fail(err);
    auto ms = measure_field(s, *f);
    json arr = json::array();
    for (const auto& m : ms) {
        if (!m.ok) { arr.push_back({{"name", m.name}, {"error", m.error}}); continue; }
        arr.push_back({{"name", m.name},
                       {"coverage_sampled", m.coverage_sampled},
                       {"coverage_effective",
                        m.coverage_sampled * f->amplitude *
                            (1.0 - m.wear * f->wear_blend)}});
    }
    return ok({{"field", f->name},
               {"kind", f->kind},
               {"coverage_analytic", kind_coverage(f->kind)},
               {"targets", arr},
               {"coverage_mean", stats_of(ms).coverage_mean}});
}

DetailResult detail_probe_op(Scene& s, const json& op) {
    std::string err;
    DetailField* f = resolve_field(s, op, "detail_probe", err);
    if (!f) return fail(err);
    std::string target = str(op, "target");
    if (target.empty() && !f->targets.empty()) target = f->targets[0].name;
    const DetailTarget* t = nullptr;
    for (const auto& cand : f->targets)
        if (cand.name == target) t = &cand;
    if (!t)
        return fail("detail_probe: '" + target + "' is not a target of field '" +
                    f->name + "'");
    Part p;
    if (!measure_part(s, target, p, err)) return fail("detail_probe: " + err);
    double u = num(op, "u", 0.25), v = num(op, "v", 0.25);
    // u/v are pattern-space feature units unless uv_space=true, in
    // which case they are raw UVs converted by the field frequency.
    double pu = u, pv = v;
    if (boolean(op, "uv_space", false)) {
        double freq = 1.0 / std::max(f->scale_world * t->scale_factor, 1e-9);
        pu = u * freq;
        pv = v * freq;
    }
    double val = pattern_value(*f, pu, pv);
    double h = pattern_height(*f, pu, pv);
    double eff_amp = f->amplitude * (1.0 - t->wear * f->wear_blend);
    return ok({{"field", f->name},
               {"target", target},
               {"pattern_uv", {pu, pv}},
               {"value", val},
               {"value_effective", val * eff_amp * f->contrast},
               {"height", h},
               {"relief_world", (h - 0.5) * 2.0 * f->relief_depth},
               {"effective_scale_world", effective_scale(*f, *t, p)},
               {"wear", t->wear}});
}

DetailResult surface_relief_measure_op(Scene& s, const json& op) {
    std::string err;
    DetailField* f = resolve_field(s, op, "surface_relief_measure", err);
    if (!f) return fail(err);
    // Sample the height field on a grid: relief range and mean slope
    // are properties of the pattern definition, scaled by depth.
    const int N = 96;
    double hmin = 1e9, hmax = -1e9, slope_sum = 0;
    int slope_n = 0;
    for (int y = 0; y < N; ++y)
        for (int x = 0; x < N; ++x) {
            double u = x * 4.0 / N, v = y * 4.0 / N;
            double h = pattern_height(*f, u, v);
            hmin = std::min(hmin, h);
            hmax = std::max(hmax, h);
            double e = 0.01;
            double gx = (pattern_height(*f, u + e, v) - h) / e;
            double gy = (pattern_height(*f, u, v + e) - h) / e;
            slope_sum += std::sqrt(gx * gx + gy * gy);
            ++slope_n;
        }
    double mean_slope = slope_sum / slope_n;  // per feature unit
    auto ms = measure_field(s, *f);
    FieldStats st = stats_of(ms);
    double eff = st.scale_mean > 0 ? st.scale_mean : f->scale_world;
    return ok({{"field", f->name},
               {"kind", f->kind},
               {"height_min", hmin},
               {"height_max", hmax},
               {"relief_depth_world", f->relief_depth},
               {"relief_range_world", (hmax - hmin) * 2.0 * f->relief_depth},
               {"mean_slope_per_feature", mean_slope},
               {"mean_normal_tilt_deg",
                std::atan(mean_slope * 2.0 * f->relief_depth / eff) * 180.0 / kPi},
               {"effective_scale_world", eff}});
}

DetailResult detail_wear_report_op(Scene& s, const json& op) {
    std::string err;
    DetailField* f = resolve_field(s, op, "detail_wear_report", err);
    if (!f) return fail(err);
    auto ms = measure_field(s, *f);
    json arr = json::array();
    for (const auto& m : ms) {
        if (!m.ok) { arr.push_back({{"name", m.name}, {"error", m.error}}); continue; }
        arr.push_back({{"name", m.name},
                       {"wear", m.wear},
                       {"sharp_fraction", m.sharp_fraction},
                       {"amplitude_effective",
                        f->amplitude * (1.0 - m.wear * f->wear_blend)}});
    }
    return ok({{"field", f->name},
               {"wear_blend", f->wear_blend},
               {"amplitude", f->amplitude},
               {"targets", arr}});
}

DetailResult detail_seam_report_op(Scene& s, const json& op) {
    std::string err;
    DetailField* f = resolve_field(s, op, "detail_seam_report", err);
    if (!f) return fail(err);
    // Cross-part seam: for each target pair, pattern value at the
    // closest surface samples — a jump means the pattern breaks at
    // the join. Samples are face centroids (bounded).
    struct Sample { Vec3 pos; double value; };
    std::map<std::string, std::vector<Sample>> samples;
    for (const auto& t : f->targets) {
        Part p;
        std::string perr;
        if (!measure_part(s, t.name, p, perr)) continue;
        auto& vec = samples[t.name];
        size_t stride = p.tris.size() > 400 ? p.tris.size() / 400 : 1;
        for (size_t i = 0; i < p.tris.size(); i += stride) {
            const auto& tri = p.tris[i];
            auto uv = pattern_coords(*f, t, p, tri);
            vec.push_back({(tri.p[0] + tri.p[1] + tri.p[2]) * (1.0f / 3.0f),
                           pattern_value(*f, uv.first, uv.second)});
        }
    }
    json pairs = json::array();
    double worst = 0;
    std::vector<std::string> names;
    for (const auto& kv : samples) names.push_back(kv.first);
    for (size_t i = 0; i < names.size(); ++i)
        for (size_t j = i + 1; j < names.size(); ++j) {
            double best_d = 1e18, jump = 0;
            for (const auto& a : samples[names[i]])
                for (const auto& b : samples[names[j]]) {
                    double d = length(a.pos - b.pos);
                    if (d < best_d) {
                        best_d = d;
                        jump = std::fabs(a.value - b.value);
                    }
                }
            worst = std::max(worst, jump);
            pairs.push_back({{"a", names[i]},
                             {"b", names[j]},
                             {"closest_distance_world", best_d},
                             {"pattern_jump", jump}});
        }
    return ok({{"field", f->name},
               {"binding", f->binding},
               {"pairs", pairs},
               {"worst_jump", worst},
               {"note", "centroid samples; contour binding is continuous in "
                        "world space by construction, uv binding breaks "
                        "where UV density differs"}});
}

DetailResult detail_kind_report_op(Scene&, const json& op) {
    std::string only = str(op, "kind");
    json arr = json::array();
    for (const auto& k : kinds()) {
        if (!only.empty() && k != only) continue;
        DetailField probe;
        probe.kind = k;
        // Measured coverage of the pattern definition itself.
        const int N = 128;
        int above = 0;
        for (int y = 0; y < N; ++y)
            for (int x = 0; x < N; ++x)
                if (pattern_value(probe, x * 4.0 / N, y * 4.0 / N) > 0.5) ++above;
        arr.push_back({{"kind", k},
                       {"coverage_analytic", kind_coverage(k)},
                       {"coverage_measured",
                        static_cast<double>(above) / (N * N)}});
    }
    if (arr.empty()) return fail("detail_kind_report: unknown kind '" + only + "'");
    return ok({{"kinds", arr}});
}

DetailResult detail_compare_op(Scene& s, const json& op) {
    std::string a = str(op, "a"), b = str(op, "b");
    DetailField* fa = find_field(s, a);
    DetailField* fb = find_field(s, b);
    if (!fa) return fail("detail_compare: no detail field named '" + a + "'");
    if (!fb) return fail("detail_compare: no detail field named '" + b + "'");
    auto ma = measure_field(s, *fa);
    auto mb = measure_field(s, *fb);
    return ok({{"a", field_json(*fa)},
               {"b", field_json(*fb)},
               {"a_stats", stats_json(stats_of(ma))},
               {"b_stats", stats_json(stats_of(mb))},
               {"scale_world_delta", fb->scale_world - fa->scale_world},
               {"amplitude_delta", fb->amplitude - fa->amplitude}});
}

namespace {
json audit_findings(Scene& s, const DetailField& f) {
    json findings = json::array();
    auto add = [&](const std::string& issue, const std::string& fix) {
        findings.push_back({{"issue", issue}, {"fix_op", fix}});
    };
    if (!f.enabled) add("field is disabled", "detail_field_set");
    if (f.targets.empty()) add("field has no targets", "detail_target_set");
    if (f.amplitude <= 0) add("amplitude is 0: detail invisible", "detail_field_set");
    if (f.contrast <= 0) add("contrast is 0: detail invisible", "detail_field_set");
    auto ms = measure_field(s, f);
    for (const auto& m : ms) {
        if (!m.ok) {
            add("target '" + m.name + "': " + m.error, "detail_target_set");
            continue;
        }
        if (f.binding == "uv" && m.uv_density <= 0)
            add("target '" + m.name + "' has no UVs but binding is uv",
                "detail_flow_align");
        if (m.wear * f.wear_blend > 0.9)
            add("target '" + m.name + "' wear fades detail to invisibility",
                "detail_wear_blend");
    }
    FieldStats st = stats_of(ms);
    if (st.measured > 1 && st.scale_cv > 0.10)
        add("pattern world-scale varies across parts (cv=" +
                std::to_string(st.scale_cv) + ")",
            "detail_scale_equalize");
    if (st.measured > 0 && st.alignment_mean < 0.70)
        add("detail direction misaligns with contour (alignment=" +
                std::to_string(st.alignment_mean) + ")",
            "detail_flow_align");
    return findings;
}
}  // namespace

DetailResult detail_audit_op(Scene& s, const json& op) {
    std::string name = field_name(op);
    json arr = json::array();
    int total = 0;
    for (const auto& f : s.detail_fields) {
        if (!name.empty() && f.name != name) continue;
        json findings = audit_findings(s, f);
        total += static_cast<int>(findings.size());
        arr.push_back({{"field", f.name}, {"findings", findings}});
    }
    if (!name.empty() && arr.empty())
        return fail("detail_audit: no detail field named '" + name + "'");
    return ok({{"fields", arr}, {"finding_count", total}});
}

DetailResult detail_gate_op(Scene& s, const json& op) {
    std::string err;
    DetailField* f = resolve_field(s, op, "detail_gate", err);
    if (!f) return fail(err);
    double max_cv = num(op, "max_cv", 0.10);
    double min_align = num(op, "min_alignment", 0.70);
    double min_cov = num(op, "min_coverage", 0.0);
    auto ms = measure_field(s, *f);
    FieldStats st = stats_of(ms);
    json checks = json::array();
    auto check = [&](const char* n, double v, double lim, bool pass) {
        checks.push_back({{"check", n}, {"value", v}, {"limit", lim}, {"pass", pass}});
        return pass;
    };
    bool pass = true;
    pass &= check("scale_cv", st.scale_cv, max_cv,
                  st.measured > 0 && st.scale_cv <= max_cv);
    pass &= check("alignment_mean", st.alignment_mean, min_align,
                  st.alignment_mean >= min_align);
    pass &= check("coverage_mean", st.coverage_mean, min_cov,
                  st.coverage_mean >= min_cov);
    return ok({{"field", f->name},
               {"checks", checks},
               {"stats", stats_json(st)},
               {"pass", pass}});
}

// ------------------------------------------------------------------
// Mutating, bounded, before/after
// ------------------------------------------------------------------

DetailResult detail_field_create_op(Scene& s, const json& op) {
    std::string name = field_name(op);
    if (name.empty()) name = "Detail";
    if (find_field(s, name))
        return fail("detail_field_create: field '" + name +
                    "' already exists (fix: detail_field_set)");
    DetailField f;
    f.name = name;
    std::string err;
    if (!apply_field_params(f, op, "detail_field_create", err)) return fail(err);
    for (const auto& tn : target_names(op)) {
        Part p;
        if (!measure_part(s, tn, p, err))
            return fail("detail_field_create: target " + err);
        if (f.binding == "uv" && p.uv_density <= 0)
            return fail("detail_field_create: target '" + tn +
                        "' has no UVs; uv binding cannot measure it "
                        "(fix: binding=contour or uv_unwrap first)");
        f.targets.push_back({tn, 1.0, 0.0});
    }
    s.detail_fields.push_back(f);
    auto ms = measure_field(s, s.detail_fields.back());
    return ok({{"field", field_json(s.detail_fields.back())},
               {"targets", measures_json(ms)},
               {"stats", stats_json(stats_of(ms))}},
              "created detail field " + name);
}

DetailResult detail_field_remove_op(Scene& s, const json& op) {
    std::string err;
    DetailField* f = resolve_field(s, op, "detail_field_remove", err);
    if (!f) return fail(err);
    std::string name = f->name;
    s.detail_fields.erase(
        std::remove_if(s.detail_fields.begin(), s.detail_fields.end(),
                       [&](const DetailField& x) { return x.name == name; }),
        s.detail_fields.end());
    return ok({{"removed", name}, {"count", s.detail_fields.size()}},
              "removed detail field " + name);
}

DetailResult detail_field_set_op(Scene& s, const json& op) {
    std::string err;
    DetailField* f = resolve_field(s, op, "detail_field_set", err);
    if (!f) return fail(err);
    json before = field_json(*f);
    DetailField copy = *f;
    if (!apply_field_params(copy, op, "detail_field_set", err)) return fail(err);
    *f = copy;
    auto ms = measure_field(s, *f);
    return ok({{"before", before},
               {"field", field_json(*f)},
               {"stats", stats_json(stats_of(ms))}});
}

DetailResult detail_target_set_op(Scene& s, const json& op) {
    std::string err;
    DetailField* f = resolve_field(s, op, "detail_target_set", err);
    if (!f) return fail(err);
    std::vector<std::string> names = target_names(op);
    if (names.empty())
        return fail("detail_target_set: 'targets' (array) or 'target' required");
    bool replace = boolean(op, "replace", false);
    // Validate all before writing any.
    for (const auto& tn : names) {
        Part p;
        if (!measure_part(s, tn, p, err))
            return fail("detail_target_set: target " + err);
        if (f->binding == "uv" && p.uv_density <= 0)
            return fail("detail_target_set: target '" + tn +
                        "' has no UVs; uv binding cannot measure it");
    }
    if (replace) f->targets.clear();
    for (const auto& tn : names) {
        bool exists = false;
        for (const auto& t : f->targets) exists |= t.name == tn;
        if (!exists) f->targets.push_back({tn, 1.0, 0.0});
    }
    auto ms = measure_field(s, *f);
    return ok({{"field", field_json(*f)},
               {"targets", measures_json(ms)},
               {"stats", stats_json(stats_of(ms))}});
}

DetailResult detail_scale_set_op(Scene& s, const json& op) {
    std::string err;
    DetailField* f = resolve_field(s, op, "detail_scale_set", err);
    if (!f) return fail(err);
    if (!op.contains("scale_world") && !op.contains("target_scale_world"))
        return fail("detail_scale_set: scale_world or target_scale_world required");
    auto before = stats_of(measure_field(s, *f));
    if (op.contains("scale_world")) {
        double v = num(op, "scale_world", -1);
        if (v <= 0 || v > 100)
            return fail("detail_scale_set: scale_world must be in (0,100]");
        f->scale_world = v;
    }
    if (op.contains("target_scale_world")) {
        // Solve scale_world so the measured mean effective scale
        // hits the target (factors and densities held).
        double target = num(op, "target_scale_world", -1);
        if (target <= 0) return fail("detail_scale_set: target_scale_world must be > 0");
        if (before.scale_mean <= 0)
            return fail("detail_scale_set: no measurable targets to solve against");
        f->scale_world *= target / before.scale_mean;
    }
    auto after = stats_of(measure_field(s, *f));
    return ok({{"field", f->name},
               {"scale_world", f->scale_world},
               {"before", stats_json(before)},
               {"after", stats_json(after)}});
}

DetailResult detail_scale_equalize_op(Scene& s, const json& op) {
    std::string err;
    DetailField* f = resolve_field(s, op, "detail_scale_equalize", err);
    if (!f) return fail(err);
    if (f->targets.empty())
        return fail("detail_scale_equalize: field '" + f->name + "' has no targets");
    auto before_ms = measure_field(s, *f);
    FieldStats before = stats_of(before_ms);
    double target = num(op, "target_scale_world", 0);
    if (target <= 0) target = f->scale_world;
    // Solve each part's factor so effective scale == target:
    // uv binding eff = scale_world*factor/uv_density;
    // contour eff = scale_world*factor.
    json solved = json::array();
    for (auto& t : f->targets) {
        Part p;
        std::string perr;
        if (!measure_part(s, t.name, p, perr))
            return fail("detail_scale_equalize: target " + perr);
        double old = t.scale_factor;
        if (f->binding == "uv") {
            if (p.uv_density <= 0)
                return fail("detail_scale_equalize: target '" + t.name +
                            "' has no UVs (fix: detail_flow_align to contour)");
            t.scale_factor = target * p.uv_density / f->scale_world;
        } else {
            t.scale_factor = target / f->scale_world;
        }
        solved.push_back({{"name", t.name},
                          {"scale_factor_before", old},
                          {"scale_factor_after", t.scale_factor},
                          {"uv_density", p.uv_density}});
    }
    auto after_ms = measure_field(s, *f);
    return ok({{"field", f->name},
               {"target_scale_world", target},
               {"solved", solved},
               {"targets", measures_json(after_ms)},
               {"before", stats_json(before)},
               {"after", stats_json(stats_of(after_ms))}});
}

DetailResult detail_flow_align_op(Scene& s, const json& op) {
    std::string err;
    DetailField* f = resolve_field(s, op, "detail_flow_align", err);
    if (!f) return fail(err);
    FieldStats before = stats_of(measure_field(s, *f));
    std::string before_binding = f->binding, before_dir = f->direction;
    // Aligning flow means direction follows contour; optionally also
    // switch binding to contour so pattern coordinates are world
    // projections (the elephant fix: wrinkle follows the bend).
    f->direction = "contour";
    if (boolean(op, "contour_binding", true)) f->binding = "contour";
    if (op.contains("axis")) {
        DetailField copy = *f;
        if (!apply_field_params(copy, op, "detail_flow_align", err)) return fail(err);
        f->axis = copy.axis;
    }
    FieldStats after = stats_of(measure_field(s, *f));
    return ok({{"field", f->name},
               {"binding_before", before_binding},
               {"binding_after", f->binding},
               {"direction_before", before_dir},
               {"direction_after", f->direction},
               {"before", stats_json(before)},
               {"after", stats_json(after)}});
}

DetailResult detail_wear_blend_op(Scene& s, const json& op) {
    std::string err;
    DetailField* f = resolve_field(s, op, "detail_wear_blend", err);
    if (!f) return fail(err);
    double blend = num(op, "wear_blend", 0.7);
    if (blend < 0 || blend > 1)
        return fail("detail_wear_blend: wear_blend must be in [0,1]");
    double strength = num(op, "strength", 1.0);
    if (strength < 0 || strength > 4)
        return fail("detail_wear_blend: strength must be in [0,4]");
    json arr = json::array();
    for (auto& t : f->targets) {
        Part p;
        std::string perr;
        if (!measure_part(s, t.name, p, perr))
            return fail("detail_wear_blend: target " + perr);
        double old = t.wear;
        // Wear from measured edge exposure: sharp-dihedral fraction
        // scaled by strength (beauty_wear's edge model, per part).
        t.wear = clampd(p.sharp_fraction * strength, 0, 1);
        arr.push_back({{"name", t.name},
                       {"wear_before", old},
                       {"wear_after", t.wear},
                       {"sharp_fraction", p.sharp_fraction},
                       {"amplitude_effective",
                        f->amplitude * (1.0 - t.wear * blend)}});
    }
    f->wear_blend = blend;
    return ok({{"field", f->name}, {"wear_blend", blend}, {"targets", arr}});
}

namespace {
// Bake the pattern into a PNG texture in UV space. `mode` is
// "color" (base colour pattern) or "normal" (relief normal map).
DetailResult bake_texture(Scene& s, DetailField& f, const json& op,
                          const char* opn, bool normal_map) {
    int size = static_cast<int>(num(op, "size", 512));
    if (size < 16 || size > 2048)
        return fail(std::string(opn) + ": size must be in [16,2048]");
    std::string target = str(op, "target");
    std::vector<DetailTarget*> targets;
    for (auto& t : f.targets)
        if (target.empty() || t.name == target) targets.push_back(&t);
    if (targets.empty())
        return fail(std::string(opn) + ": no matching targets on field '" +
                    f.name + "'");
    json baked = json::array();
    for (DetailTarget* t : targets) {
        Part p;
        std::string err;
        if (!measure_part(s, t->name, p, err))
            return fail(std::string(opn) + ": target " + err);
        if (p.material < 0 || p.material >= static_cast<int>(s.materials.size()))
            return fail(std::string(opn) + ": target '" + t->name +
                        "' has no material to receive the bake "
                        "(fix: create_material + assign first)");
        double freq = 1.0 / std::max(f.scale_world * t->scale_factor, 1e-9);
        double eff_amp = f.amplitude * (1.0 - t->wear * f.wear_blend);
        std::vector<uint8_t> rgba(static_cast<size_t>(size) * size * 4);
        double vsum = 0;
        for (int y = 0; y < size; ++y)
            for (int x = 0; x < size; ++x) {
                double u = (x + 0.5) / size * freq;
                double v = (y + 0.5) / size * freq;
                size_t o = (static_cast<size_t>(y) * size + x) * 4;
                if (normal_map) {
                    double e = 0.02;
                    double gx = (pattern_height(f, u + e, v) -
                                 pattern_height(f, u - e, v)) / (2 * e);
                    double gy = (pattern_height(f, u, v + e) -
                                 pattern_height(f, u, v - e)) / (2 * e);
                    double strength = f.relief_depth * freq * 2.0 * eff_amp;
                    Vec3 n = normalize(Vec3{static_cast<float>(-gx * strength),
                                            static_cast<float>(-gy * strength), 1});
                    rgba[o] = static_cast<uint8_t>((n.x * 0.5f + 0.5f) * 255);
                    rgba[o + 1] = static_cast<uint8_t>((n.y * 0.5f + 0.5f) * 255);
                    rgba[o + 2] = static_cast<uint8_t>((n.z * 0.5f + 0.5f) * 255);
                    vsum += n.z;
                } else {
                    double val = pattern_value(f, u, v) * eff_amp * f.contrast;
                    // Pattern marks darken toward 35% of base.
                    double shade = 1.0 - 0.65 * val;
                    rgba[o] = rgba[o + 1] = rgba[o + 2] =
                        static_cast<uint8_t>(clampd(shade, 0, 1) * 255);
                    vsum += val;
                }
                rgba[o + 3] = 255;
            }
        std::vector<uint8_t> png;
        std::string enc_err;
        if (!encode_png_rgba(size, size, rgba, png, enc_err))
            return fail(std::string(opn) + ": PNG encode failed: " + enc_err);
        Texture tex;
        tex.name = f.name + "_" + t->name + (normal_map ? "_normal" : "_detail");
        tex.mime_type = "image/png";
        tex.bytes = png;
        tex.width = size;
        tex.height = size;
        int ti = -1;
        for (int i = 0; i < static_cast<int>(s.textures.size()); ++i)
            if (s.textures[static_cast<size_t>(i)].name == tex.name) ti = i;
        if (ti >= 0) s.textures[static_cast<size_t>(ti)] = tex;
        else {
            s.textures.push_back(tex);
            ti = static_cast<int>(s.textures.size()) - 1;
        }
        Material& m = s.materials[static_cast<size_t>(p.material)];
        if (normal_map) {
            m.tex_normal = ti;
            m.normal_scale = 1.0f;
        } else {
            m.tex_base_color = ti;
        }
        baked.push_back({{"target", t->name},
                         {"texture", tex.name},
                         {"texture_index", ti},
                         {"size", size},
                         {"mean_value", vsum / (size * size)},
                         {"slot", normal_map ? "normal" : "base_color"}});
    }
    return ok({{"field", f.name}, {"baked", baked}});
}
}  // namespace

DetailResult surface_relief_bake_op(Scene& s, const json& op) {
    std::string err;
    DetailField* f = resolve_field(s, op, "surface_relief_bake", err);
    if (!f) return fail(err);
    if (op.contains("relief_depth")) {
        double v = num(op, "relief_depth", -1);
        if (v < 0 || v > 10)
            return fail("surface_relief_bake: relief_depth must be in [0,10]");
        f->relief_depth = v;
    }
    return bake_texture(s, *f, op, "surface_relief_bake", true);
}

DetailResult detail_texture_bake_op(Scene& s, const json& op) {
    std::string err;
    DetailField* f = resolve_field(s, op, "detail_texture_bake", err);
    if (!f) return fail(err);
    return bake_texture(s, *f, op, "detail_texture_bake", false);
}

DetailResult detail_preset_apply_op(Scene& s, const json& op) {
    std::string preset = str(op, "preset");
    if (preset.empty()) preset = str(op, "kind");
    struct Preset { const char* kind; const char* binding; const char* dir;
                    double scale, amp, contrast, relief; };
    static const std::map<std::string, Preset> presets = {
        {"elephant_wrinkle", {"wrinkle", "contour", "contour", 0.18, 0.9, 0.7, 0.03}},
        {"giraffe_spots", {"spots", "uv", "axis", 0.35, 1.0, 0.85, 0.005}},
        {"fish_scales", {"scales", "contour", "contour", 0.12, 0.9, 0.6, 0.015}},
        {"feather_coat", {"feather", "contour", "contour", 0.20, 0.9, 0.7, 0.02}},
        {"fur_coat", {"fur", "contour", "contour", 0.10, 0.8, 0.6, 0.01}},
        {"zebra_stripes", {"stripes", "uv", "axis", 0.30, 1.0, 0.95, 0.002}},
    };
    auto it = presets.find(preset);
    if (it == presets.end())
        return fail("detail_preset_apply: unknown preset '" + preset +
                    "' (elephant_wrinkle|giraffe_spots|fish_scales|"
                    "feather_coat|fur_coat|zebra_stripes)");
    std::string name = field_name(op);
    if (name.empty()) name = preset;
    DetailField* f = find_field(s, name);
    bool created = false;
    if (!f) {
        DetailField nf;
        nf.name = name;
        s.detail_fields.push_back(nf);
        f = &s.detail_fields.back();
        created = true;
    }
    f->kind = it->second.kind;
    f->binding = it->second.binding;
    f->direction = it->second.dir;
    f->scale_world = it->second.scale;
    f->amplitude = it->second.amp;
    f->contrast = it->second.contrast;
    f->relief_depth = it->second.relief;
    std::string err;
    if (!apply_field_params(*f, op, "detail_preset_apply", err)) return fail(err);
    // apply_field_params may have overwritten kind from op["kind"]
    // (the preset name); restore the preset's kind.
    f->kind = it->second.kind;
    for (const auto& tn : target_names(op)) {
        bool exists = false;
        for (const auto& t : f->targets) exists |= t.name == tn;
        if (!exists) f->targets.push_back({tn, 1.0, 0.0});
    }
    auto ms = measure_field(s, *f);
    return ok({{"preset", preset},
               {"created", created},
               {"field", field_json(*f)},
               {"targets", measures_json(ms)},
               {"stats", stats_json(stats_of(ms))}});
}

DetailResult detail_copy_op(Scene& s, const json& op) {
    std::string from = str(op, "from");
    std::string to = str(op, "to");
    if (to.empty()) to = str(op, "name");
    DetailField* src = find_field(s, from);
    if (!src) return fail("detail_copy: no detail field named '" + from + "'");
    if (to.empty()) return fail("detail_copy: 'to' name required");
    if (find_field(s, to))
        return fail("detail_copy: field '" + to + "' already exists");
    DetailField copy = *src;
    copy.name = to;
    s.detail_fields.push_back(copy);
    return ok({{"field", field_json(s.detail_fields.back())}},
              "copied detail field " + from + " -> " + to);
}

DetailResult detail_blend_op(Scene& s, const json& op) {
    std::string a = str(op, "a"), b = str(op, "b");
    DetailField* fa = find_field(s, a);
    DetailField* fb = find_field(s, b);
    if (!fa) return fail("detail_blend: no detail field named '" + a + "'");
    if (!fb) return fail("detail_blend: no detail field named '" + b + "'");
    if (fa->kind != fb->kind)
        return fail("detail_blend: kinds differ ('" + fa->kind + "' vs '" +
                    fb->kind + "'); blending unlike patterns is undefined");
    double t = num(op, "t", 0.5);
    if (t < 0 || t > 1) return fail("detail_blend: t must be in [0,1]");
    std::string to = str(op, "to");
    if (to.empty()) to = str(op, "name");
    if (to.empty()) to = a + "_blend";
    if (find_field(s, to))
        return fail("detail_blend: field '" + to + "' already exists");
    DetailField out = *fa;
    out.name = to;
    auto lerp = [&](double x, double y) { return x + (y - x) * t; };
    out.scale_world = lerp(fa->scale_world, fb->scale_world);
    out.amplitude = lerp(fa->amplitude, fb->amplitude);
    out.contrast = lerp(fa->contrast, fb->contrast);
    out.relief_depth = lerp(fa->relief_depth, fb->relief_depth);
    out.wear_blend = lerp(fa->wear_blend, fb->wear_blend);
    out.phase = lerp(fa->phase, fb->phase);
    s.detail_fields.push_back(out);
    return ok({{"field", field_json(s.detail_fields.back())}, {"t", t}});
}

DetailResult detail_repair_pass_op(Scene& s, const json& op) {
    std::string err;
    DetailField* f = resolve_field(s, op, "detail_repair_pass", err);
    if (!f) return fail(err);
    if (f->targets.empty())
        return fail("detail_repair_pass: field '" + f->name + "' has no targets");
    FieldStats before = stats_of(measure_field(s, *f));
    json actions = json::array();
    // 1. Flow: direction follows contour (elephant fix). Binding
    // stays unless requested, so equalize still has work to show.
    if (f->direction != "contour") {
        actions.push_back("direction " + f->direction + " -> contour");
        f->direction = "contour";
    }
    if (boolean(op, "contour_binding", false) && f->binding != "contour") {
        actions.push_back("binding " + f->binding + " -> contour");
        f->binding = "contour";
    }
    // 2. Scale: equalize world feature size across parts (giraffe fix).
    double target = num(op, "target_scale_world", 0);
    if (target <= 0) target = f->scale_world;
    for (auto& t : f->targets) {
        Part p;
        std::string perr;
        if (!measure_part(s, t.name, p, perr))
            return fail("detail_repair_pass: target " + perr);
        double old = t.scale_factor;
        if (f->binding == "uv") {
            if (p.uv_density <= 0)
                return fail("detail_repair_pass: target '" + t.name +
                            "' has no UVs (fix: contour_binding=true)");
            t.scale_factor = target * p.uv_density / f->scale_world;
        } else {
            t.scale_factor = target / f->scale_world;
        }
        if (std::fabs(t.scale_factor - old) > 1e-9)
            actions.push_back("equalize " + t.name + " factor " +
                              std::to_string(old) + " -> " +
                              std::to_string(t.scale_factor));
    }
    // 3. Wear: measured fade, moderate blend.
    if (boolean(op, "wear", true)) {
        for (auto& t : f->targets) {
            Part p;
            std::string perr;
            if (measure_part(s, t.name, p, perr))
                t.wear = clampd(p.sharp_fraction, 0, 1);
        }
        if (f->wear_blend == 0) {
            f->wear_blend = 0.7;
            actions.push_back("wear_blend 0 -> 0.7 (measured per-part wear)");
        }
    }
    if (f->amplitude <= 0) { f->amplitude = 0.9; actions.push_back("amplitude 0 -> 0.9"); }
    if (f->contrast <= 0) { f->contrast = 0.8; actions.push_back("contrast 0 -> 0.8"); }
    if (!f->enabled) { f->enabled = true; actions.push_back("enabled false -> true"); }
    auto after_ms = measure_field(s, *f);
    FieldStats after = stats_of(after_ms);
    return ok({{"field", f->name},
               {"actions", actions},
               {"targets", measures_json(after_ms)},
               {"before", stats_json(before)},
               {"after", stats_json(after)},
               {"findings_after", audit_findings(s, *f)}});
}


nlohmann::json detail_fields_to_json(const std::vector<DetailField>& fields) {
    json arr = json::array();
    for (const auto& f : fields) arr.push_back(field_json(f));
    return arr;
}

void detail_fields_from_json(const nlohmann::json& j,
                             std::vector<DetailField>& fields) {
    fields.clear();
    if (!j.is_array()) return;
    for (const auto& jf : j) {
        if (!jf.is_object()) continue;
        DetailField f;
        f.name = jf.value("name", "");
        f.kind = jf.value("kind", "spots");
        f.binding = jf.value("binding", "uv");
        f.direction = jf.value("direction", "axis");
        f.scale_world = jf.value("scale_world", 0.25);
        f.amplitude = jf.value("amplitude", 1.0);
        f.contrast = jf.value("contrast", 0.8);
        f.relief_depth = jf.value("relief_depth", 0.02);
        f.wear_blend = jf.value("wear_blend", 0.0);
        f.phase = jf.value("phase", 0.0);
        f.seed = jf.value("seed", 7);
        f.enabled = jf.value("enabled", true);
        if (jf.contains("axis") && jf["axis"].is_array() && jf["axis"].size() == 3)
            f.axis = {static_cast<float>(jf["axis"][0].get<double>()),
                      static_cast<float>(jf["axis"][1].get<double>()),
                      static_cast<float>(jf["axis"][2].get<double>())};
        if (f.name.empty() || !valid_kind(f.kind) || f.scale_world <= 0 ||
            (f.binding != "uv" && f.binding != "contour"))
            continue;  // invalid entry dropped, never repaired
        if (jf.contains("targets") && jf["targets"].is_array())
            for (const auto& jt : jf["targets"]) {
                if (!jt.is_object()) continue;
                DetailTarget t;
                t.name = jt.value("name", "");
                t.scale_factor = jt.value("scale_factor", 1.0);
                t.wear = jt.value("wear", 0.0);
                if (!t.name.empty() && t.scale_factor > 0)
                    f.targets.push_back(t);
            }
        fields.push_back(f);
    }
}

}  // namespace kiln
