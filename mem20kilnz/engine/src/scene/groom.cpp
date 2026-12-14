#include "groom.hpp"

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

GroomResult fail(const std::string& m) {
    GroomResult r;
    r.ok = false;
    r.message = m;
    return r;
}
GroomResult ok(json data, const std::string& m = "") {
    GroomResult r;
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

bool valid_kind(const std::string& k) {
    return k == "short_coat" || k == "long_coat" || k == "mane" ||
           k == "crest" || k == "feather_fringe" || k == "undercoat";
}
bool valid_state(const std::string& k) {
    return k == "dry" || k == "matted" || k == "wet" || k == "wind";
}

// Deterministic value noise in [0,1) from a world position + seed.
double hash_noise(Vec3 p, int seed, double scale) {
    double x = std::floor(p.x / scale), y = std::floor(p.y / scale),
           z = std::floor(p.z / scale);
    double h = std::sin(x * 127.1 + y * 311.7 + z * 74.7 +
                        static_cast<double>(seed) * 17.31) *
               43758.5453;
    return h - std::floor(h);
}

// State multipliers, interpolated by state_amount. Stated model:
// matted clumps and shortens, wet darkens/clumps/lengthens slightly
// and thins apparent density, wind bends direction (handled in the
// alignment measure) with slight density loss.
struct StateFx {
    double density = 1, length = 1, clump_add = 0, darken = 0;
};
StateFx state_fx(const GroomField& f) {
    StateFx fx;
    double a = clampd(f.state_amount, 0, 1);
    if (f.state == "matted") {
        fx.density = 1 - 0.25 * a;
        fx.length = 1 - 0.20 * a;
        fx.clump_add = 0.55 * a;
    } else if (f.state == "wet") {
        fx.density = 1 - 0.30 * a;
        fx.length = 1 + 0.15 * a;
        fx.clump_add = 0.45 * a;
        fx.darken = 0.45 * a;
    } else if (f.state == "wind") {
        fx.density = 1 - 0.08 * a;
        fx.clump_add = 0.15 * a;
    }
    return fx;
}

struct Part {
    std::string name;
    int node = -1, mesh = -1, material = -1;
    double world_area = 0;
    Vec3 centroid{0, 0, 0}, bbox_min{0, 0, 0}, bbox_max{0, 0, 0};
    struct Tri {
        Vec3 p[3];
        Vec2 uv[3];
        bool has_uv = false;
        double area = 0;
    };
    std::vector<Tri> tris;
};

bool measure_part(Scene& s, const std::string& name, Part& out,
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
    Mat4 world = s.world_matrix(ni);
    std::vector<Vec3> wp;
    wp.reserve(m.positions.size());
    for (const Vec3& q : m.positions) wp.push_back(transform_point(world, q));
    out.name = name;
    out.node = ni;
    out.mesh = n.mesh;
    out.material = n.material;
    bool first = true;
    Vec3 csum{0, 0, 0};
    double wsum = 0;
    size_t corner = 0;
    for (const Face& face : m.faces) {
        if (face.v.size() < 3) {
            corner += (face.v.size() > 2 ? (face.v.size() - 2) * 3 : 0);
            continue;
        }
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
            out.tris.push_back(tri);
        }
    }
    if (out.world_area <= 0) {
        err = "'" + name + "' has zero surface area";
        return false;
    }
    out.centroid = csum * static_cast<float>(1.0 / std::max(wsum, 1e-12));
    return true;
}

GroomField* find_field(Scene& s, const std::string& name) {
    for (auto& f : s.groom_fields)
        if (f.name == name) return &f;
    return nullptr;
}
std::string field_name(const json& op) {
    std::string n = str(op, "field");
    if (n.empty()) n = str(op, "name");
    return n;
}
GroomField* resolve_field(Scene& s, const json& op, const char* opn,
                          std::string& err) {
    std::string n = field_name(op);
    if (!n.empty()) {
        GroomField* f = find_field(s, n);
        if (!f) err = std::string(opn) + ": no groom field named '" + n + "'";
        return f;
    }
    if (s.groom_fields.size() == 1) return &s.groom_fields[0];
    if (s.groom_fields.empty())
        err = std::string(opn) +
              ": no groom fields exist (fix: groom_field_create or "
              "groom_preset_apply)";
    else
        err = std::string(opn) + ": 'field' is required (" +
              std::to_string(s.groom_fields.size()) + " fields exist)";
    return nullptr;
}

struct TargetMeasure {
    std::string name;
    bool ok = false;
    std::string error;
    double world_area = 0, coverage = 0, alignment = 0;
    double eff_density = 0, eff_length = 0, bald_fraction = 0;
    double direction_break_deg = 0, silhouette_softness = 0;
    double density_factor = 1, length_factor = 1;
};

Vec3 contour_dir(const GroomField& f, Vec3 normal) {
    Vec3 a = normalize(f.axis);
    return normalize(a - normal * dot(a, normal));
}

TargetMeasure measure_target(Scene& s, const GroomField& f,
                             const GroomTarget& t) {
    TargetMeasure m;
    m.name = t.name;
    m.density_factor = t.density_factor;
    m.length_factor = t.length_factor;
    Part p;
    std::string err;
    if (!measure_part(s, t.name, p, err)) { m.error = err; return m; }
    m.ok = true;
    m.world_area = p.world_area;
    StateFx fx = state_fx(f);
    double clump = clampd(f.clump + fx.clump_add, 0, 1);
    m.eff_density = clampd(f.density * t.density_factor * fx.density, 0, 1.5);
    m.eff_length = f.length_world * t.length_factor * fx.length *
                   (1.0 - 0.35 * f.curl);
    double diag = length(p.bbox_max - p.bbox_min);
    double cov_sum = 0, ali_sum = 0, bald_area = 0, wsum = 0, ali_w = 0;
    double break_sum = 0;
    Vec3 bald_c = normalize(t.bald_center);
    double bald_cos = std::cos(clampd(t.bald_radius_deg, 0, 180) * kPi / 180.0);
    double noise_scale = std::max(0.02, f.length_world * 2.0);
    for (const auto& tri : p.tris) {
        Vec3 cen = (tri.p[0] + tri.p[1] + tri.p[2]) * (1.0f / 3.0f);
        Vec3 n = normalize(cross(tri.p[1] - tri.p[0], tri.p[2] - tri.p[0]));
        bool bald = false;
        if (t.bald_radius_deg > 0) {
            Vec3 d = normalize(cen - p.centroid);
            bald = length(d) > 1e-6 && dot(d, bald_c) >= bald_cos;
        }
        if (bald) bald_area += tri.area;
        double noise = hash_noise(cen, f.seed, noise_scale);
        // Clumping concentrates strands: presence varies more around
        // the mean as clump rises, mean preserved before clamping.
        double presence = m.eff_density *
                          (1.0 + clump * (noise - 0.5) * 1.6);
        presence = f.enabled && !bald ? clampd(presence, 0, 1) : 0;
        cov_sum += presence * tri.area;
        wsum += tri.area;
        Vec3 cd = contour_dir(f, n);
        if (length(cd) < 1e-6) continue;
        Vec3 dir = cd;
        if (f.direction == "axis") {
            dir = normalize(f.axis - n * dot(normalize(f.axis), n));
            if (length(dir) < 1e-6) dir = cd;
        } else if (f.direction == "uv_u" || f.direction == "uv_v") {
            if (!tri.has_uv) continue;
            Vec3 e1 = tri.p[1] - tri.p[0], e2 = tri.p[2] - tri.p[0];
            double du1 = tri.uv[1].x - tri.uv[0].x, dv1 = tri.uv[1].y - tri.uv[0].y;
            double du2 = tri.uv[2].x - tri.uv[0].x, dv2 = tri.uv[2].y - tri.uv[0].y;
            double det = du1 * dv2 - du2 * dv1;
            if (std::fabs(det) < 1e-12) continue;
            Vec3 grad_u = (e1 * static_cast<float>(dv2) -
                           e2 * static_cast<float>(dv1)) *
                          static_cast<float>(1.0 / det);
            Vec3 grad_v = (e2 * static_cast<float>(du1) -
                           e1 * static_cast<float>(du2)) *
                          static_cast<float>(1.0 / det);
            dir = normalize(f.direction == "uv_u" ? grad_u : grad_v);
            if (length(dir) < 1e-6) continue;
        }
        // Per-target offset + clump jitter rotate hair off contour.
        double jitter = (noise - 0.5) * clump * 50.0;
        double ang = (t.direction_offset_deg + jitter) * kPi / 180.0;
        Vec3 perp = normalize(cross(n, dir));
        if (length(perp) > 1e-6)
            dir = normalize(dir * static_cast<float>(std::cos(ang)) +
                            perp * static_cast<float>(std::sin(ang)));
        if (f.state == "wind" && f.state_amount > 0) {
            Vec3 w = normalize(f.wind_dir - n * dot(normalize(f.wind_dir), n));
            if (length(w) > 1e-6) {
                double k = 0.75 * clampd(f.state_amount, 0, 1);
                dir = normalize(dir * static_cast<float>(1 - k) +
                                w * static_cast<float>(k));
            }
        }
        double a = std::fabs(clampd(dot(dir, cd), -1, 1));
        ali_sum += a * tri.area;
        break_sum += std::acos(a) * 180.0 / kPi * tri.area;
        ali_w += tri.area;
    }
    m.coverage = wsum > 0 ? cov_sum / wsum : 0;
    m.alignment = ali_w > 0 ? ali_sum / ali_w : 0;
    m.direction_break_deg = ali_w > 0 ? break_sum / ali_w : 0;
    m.bald_fraction = wsum > 0 ? bald_area / wsum : 0;
    double rel = diag > 1e-9 ? m.eff_length / diag : 0;
    m.silhouette_softness = m.coverage * (1.0 - std::exp(-6.0 * rel));
    return m;
}

std::vector<TargetMeasure> measure_field(Scene& s, const GroomField& f) {
    std::vector<TargetMeasure> out;
    for (const auto& t : f.targets) out.push_back(measure_target(s, f, t));
    return out;
}

struct FieldStats {
    double coverage_mean = 0, alignment_mean = 0, density_cv = 0;
    double length_cv = 0, bald_max = 0, softness_mean = 0;
    double density_mean = 0, length_mean = 0;
    int measured = 0;
};
double cv_of(const std::vector<double>& v, double& mean_out) {
    mean_out = 0;
    if (v.empty()) return 0;
    for (double x : v) mean_out += x;
    mean_out /= static_cast<double>(v.size());
    if (mean_out <= 0) return 0;
    double var = 0;
    for (double x : v) var += (x - mean_out) * (x - mean_out);
    return std::sqrt(var / static_cast<double>(v.size())) / mean_out;
}
FieldStats stats_of(const std::vector<TargetMeasure>& ms) {
    FieldStats st;
    std::vector<double> dens, lens;
    double cw = 0, aw = 0, sw = 0, wsum = 0;
    for (const auto& m : ms) {
        if (!m.ok) continue;
        ++st.measured;
        dens.push_back(m.eff_density);
        lens.push_back(m.eff_length);
        cw += m.coverage * m.world_area;
        aw += m.alignment * m.world_area;
        sw += m.silhouette_softness * m.world_area;
        wsum += m.world_area;
        st.bald_max = std::max(st.bald_max, m.bald_fraction);
    }
    st.density_cv = cv_of(dens, st.density_mean);
    st.length_cv = cv_of(lens, st.length_mean);
    if (wsum > 0) {
        st.coverage_mean = cw / wsum;
        st.alignment_mean = aw / wsum;
        st.softness_mean = sw / wsum;
    }
    return st;
}

json vec_json(Vec3 v) { return {v.x, v.y, v.z}; }
json field_json(const GroomField& f) {
    json targets = json::array();
    for (const auto& t : f.targets)
        targets.push_back({{"name", t.name},
                           {"density_factor", t.density_factor},
                           {"length_factor", t.length_factor},
                           {"direction_offset_deg", t.direction_offset_deg},
                           {"bald_radius_deg", t.bald_radius_deg},
                           {"bald_center", vec_json(t.bald_center)}});
    return {{"name", f.name},
            {"kind", f.kind},
            {"direction", f.direction},
            {"length_world", f.length_world},
            {"density", f.density},
            {"coverage_target", f.coverage_target},
            {"clump", f.clump},
            {"curl", f.curl},
            {"taper", f.taper},
            {"root_color", vec_json(f.root_color)},
            {"tip_color", vec_json(f.tip_color)},
            {"state", f.state},
            {"state_amount", f.state_amount},
            {"wind_dir", vec_json(f.wind_dir)},
            {"axis", vec_json(f.axis)},
            {"seed", f.seed},
            {"shell_layers", f.shell_layers},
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
                       {"coverage", m.coverage},
                       {"alignment", m.alignment},
                       {"direction_break_deg", m.direction_break_deg},
                       {"effective_density", m.eff_density},
                       {"effective_length_world", m.eff_length},
                       {"bald_fraction", m.bald_fraction},
                       {"silhouette_softness", m.silhouette_softness},
                       {"density_factor", m.density_factor},
                       {"length_factor", m.length_factor}});
    }
    return arr;
}
json stats_json(const FieldStats& st) {
    return {{"targets_measured", st.measured},
            {"coverage_mean", st.coverage_mean},
            {"alignment_mean", st.alignment_mean},
            {"density_mean", st.density_mean},
            {"density_cv", st.density_cv},
            {"length_mean_world", st.length_mean},
            {"length_cv", st.length_cv},
            {"bald_max_fraction", st.bald_max},
            {"silhouette_softness_mean", st.softness_mean}};
}

bool parse_vec(const json& op, const char* k, Vec3& out, std::string& err,
               const char* opn) {
    if (!op.contains(k)) return true;
    if (op[k].is_array() && op[k].size() == 3) {
        out = {static_cast<float>(op[k][0].get<double>()),
               static_cast<float>(op[k][1].get<double>()),
               static_cast<float>(op[k][2].get<double>())};
        return true;
    }
    if (op[k].is_string()) {
        std::string a = op[k].get<std::string>();
        if (a == "x") { out = {1, 0, 0}; return true; }
        if (a == "-x") { out = {-1, 0, 0}; return true; }
        if (a == "y") { out = {0, 1, 0}; return true; }
        if (a == "-y") { out = {0, -1, 0}; return true; }
        if (a == "z") { out = {0, 0, 1}; return true; }
        if (a == "-z") { out = {0, 0, -1}; return true; }
    }
    err = std::string(opn) + ": '" + k + "' must be [x,y,z] or x|-x|y|-y|z|-z";
    return false;
}

bool apply_params(GroomField& f, const json& op, const char* opn,
                  std::string& err) {
    if (op.contains("kind")) {
        std::string k = str(op, "kind");
        if (!valid_kind(k)) {
            err = std::string(opn) + ": unknown kind '" + k +
                  "' (short_coat|long_coat|mane|crest|feather_fringe|"
                  "undercoat)";
            return false;
        }
        f.kind = k;
    }
    if (op.contains("direction")) {
        std::string d = str(op, "direction");
        if (d != "contour" && d != "axis" && d != "uv_u" && d != "uv_v") {
            err = std::string(opn) +
                  ": direction must be contour|axis|uv_u|uv_v, got '" + d + "'";
            return false;
        }
        f.direction = d;
    }
    auto ranged = [&](const char* k, double lo, double hi, double& dst) {
        if (!op.contains(k)) return true;
        double v = num(op, k, lo - 1);
        if (v < lo || v > hi) {
            err = std::string(opn) + ": " + k + " must be in [" +
                  std::to_string(lo) + "," + std::to_string(hi) + "]";
            return false;
        }
        dst = v;
        return true;
    };
    if (!ranged("length_world", 0.0001, 10, f.length_world)) return false;
    if (!ranged("density", 0, 1, f.density)) return false;
    if (!ranged("coverage_target", 0, 1, f.coverage_target)) return false;
    if (!ranged("clump", 0, 1, f.clump)) return false;
    if (!ranged("curl", 0, 1, f.curl)) return false;
    if (!ranged("taper", 0, 1, f.taper)) return false;
    if (!ranged("state_amount", 0, 1, f.state_amount)) return false;
    if (op.contains("state")) {
        std::string st = str(op, "state");
        if (!valid_state(st)) {
            err = std::string(opn) + ": state must be dry|matted|wet|wind, "
                  "got '" + st + "'";
            return false;
        }
        f.state = st;
    }
    if (op.contains("seed")) f.seed = static_cast<int>(num(op, "seed", 7));
    if (op.contains("shell_layers")) {
        double v = num(op, "shell_layers", 0);
        if (v < 1 || v > 24) {
            err = std::string(opn) + ": shell_layers must be in [1,24]";
            return false;
        }
        f.shell_layers = static_cast<int>(v);
    }
    if (op.contains("enabled")) f.enabled = boolean(op, "enabled", true);
    if (!parse_vec(op, "axis", f.axis, err, opn)) return false;
    if (!parse_vec(op, "wind_dir", f.wind_dir, err, opn)) return false;
    if (!parse_vec(op, "root_color", f.root_color, err, opn)) return false;
    if (!parse_vec(op, "tip_color", f.tip_color, err, opn)) return false;
    if (length(f.axis) < 1e-6f) {
        err = std::string(opn) + ": axis must be non-zero";
        return false;
    }
    f.axis = normalize(f.axis);
    if (length(f.wind_dir) > 1e-6f) f.wind_dir = normalize(f.wind_dir);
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

bool add_targets(Scene& s, GroomField& f, const json& op, const char* opn,
                 std::string& err) {
    for (const auto& tn : target_names(op)) {
        Part p;
        std::string perr;
        if (!measure_part(s, tn, p, perr)) {
            err = std::string(opn) + ": target " + perr;
            return false;
        }
        bool exists = false;
        for (const auto& t : f.targets) exists |= t.name == tn;
        if (!exists) {
            GroomTarget t;
            t.name = tn;
            f.targets.push_back(t);
        }
    }
    return true;
}

json audit_findings(Scene& s, const GroomField& f, const json& op) {
    double min_cov = num(op, "min_coverage", 0.55);
    double max_bald = num(op, "max_bald_fraction", 0.05);
    double min_ali = num(op, "min_alignment", 0.75);
    double max_dcv = num(op, "max_density_cv", 0.25);
    double max_lcv = num(op, "max_length_cv", 0.35);
    auto ms = measure_field(s, f);
    FieldStats st = stats_of(ms);
    json findings = json::array();
    if (f.targets.empty())
        findings.push_back({{"defect", "no_targets"}, {"field", f.name}});
    if (!f.enabled)
        findings.push_back({{"defect", "field_disabled"}, {"field", f.name}});
    for (const auto& m : ms) {
        if (!m.ok) {
            findings.push_back({{"defect", "target_unmeasurable"},
                                {"target", m.name}, {"error", m.error}});
            continue;
        }
        if (m.coverage < min_cov)
            findings.push_back({{"defect", "low_coverage"},
                                {"target", m.name},
                                {"coverage", m.coverage},
                                {"min_coverage", min_cov}});
        if (m.bald_fraction > max_bald)
            findings.push_back({{"defect", "bald_spot"},
                                {"target", m.name},
                                {"bald_fraction", m.bald_fraction},
                                {"max_bald_fraction", max_bald}});
        if (m.alignment < min_ali)
            findings.push_back({{"defect", "direction_break"},
                                {"target", m.name},
                                {"alignment", m.alignment},
                                {"direction_break_deg", m.direction_break_deg},
                                {"min_alignment", min_ali}});
    }
    if (st.density_cv > max_dcv)
        findings.push_back({{"defect", "density_variance"},
                            {"density_cv", st.density_cv},
                            {"max_density_cv", max_dcv}});
    if (st.length_cv > max_lcv)
        findings.push_back({{"defect", "length_variance"},
                            {"length_cv", st.length_cv},
                            {"max_length_cv", max_lcv}});
    return findings;
}

}  // namespace

// ------------------------------------------------------------------
// Read-only measurement
// ------------------------------------------------------------------

GroomResult groom_field_list_op(Scene& s, const json&) {
    json arr = json::array();
    for (const auto& f : s.groom_fields) arr.push_back(field_json(f));
    return ok({{"fields", arr}, {"count", s.groom_fields.size()}});
}

GroomResult groom_field_inspect_op(Scene& s, const json& op) {
    std::string err;
    GroomField* f = resolve_field(s, op, "groom_field_inspect", err);
    if (!f) return fail(err);
    auto ms = measure_field(s, *f);
    return ok({{"field", field_json(*f)},
               {"targets", measures_json(ms)},
               {"stats", stats_json(stats_of(ms))}});
}

namespace {
GroomResult report_op(Scene& s, const json& op, const char* opn) {
    std::string err;
    GroomField* f = resolve_field(s, op, opn, err);
    if (!f) return fail(err);
    auto ms = measure_field(s, *f);
    return ok({{"field", f->name},
               {"kind", f->kind},
               {"state", f->state},
               {"state_amount", f->state_amount},
               {"targets", measures_json(ms)},
               {"stats", stats_json(stats_of(ms))}});
}
}  // namespace

GroomResult groom_coverage_report_op(Scene& s, const json& op) {
    return report_op(s, op, "groom_coverage_report");
}
GroomResult groom_flow_report_op(Scene& s, const json& op) {
    return report_op(s, op, "groom_flow_report");
}
GroomResult groom_density_report_op(Scene& s, const json& op) {
    return report_op(s, op, "groom_density_report");
}

GroomResult groom_bald_report_op(Scene& s, const json& op) {
    std::string err;
    GroomField* f = resolve_field(s, op, "groom_bald_report", err);
    if (!f) return fail(err);
    double max_bald = num(op, "max_bald_fraction", 0.05);
    auto ms = measure_field(s, *f);
    json spots = json::array();
    for (size_t i = 0; i < ms.size(); ++i) {
        if (!ms[i].ok) continue;
        if (ms[i].bald_fraction > 0)
            spots.push_back(
                {{"target", ms[i].name},
                 {"bald_fraction", ms[i].bald_fraction},
                 {"bald_area_world", ms[i].bald_fraction * ms[i].world_area},
                 {"bald_radius_deg", f->targets[i].bald_radius_deg},
                 {"bald_center", vec_json(f->targets[i].bald_center)},
                 {"over_threshold", ms[i].bald_fraction > max_bald}});
    }
    return ok({{"field", f->name},
               {"bald_spots", spots},
               {"bald_spot_count", spots.size()},
               {"max_bald_fraction", max_bald},
               {"stats", stats_json(stats_of(ms))}});
}

GroomResult groom_direction_break_report_op(Scene& s, const json& op) {
    std::string err;
    GroomField* f = resolve_field(s, op, "groom_direction_break_report", err);
    if (!f) return fail(err);
    double min_ali = num(op, "min_alignment", 0.75);
    auto ms = measure_field(s, *f);
    json breaks = json::array();
    for (size_t i = 0; i < ms.size(); ++i) {
        if (!ms[i].ok) continue;
        breaks.push_back(
            {{"target", ms[i].name},
             {"alignment", ms[i].alignment},
             {"direction_break_deg", ms[i].direction_break_deg},
             {"direction_offset_deg", f->targets[i].direction_offset_deg},
             {"is_break", ms[i].alignment < min_ali}});
    }
    return ok({{"field", f->name},
               {"direction", f->direction},
               {"breaks", breaks},
               {"min_alignment", min_ali},
               {"stats", stats_json(stats_of(ms))}});
}

GroomResult groom_state_report_op(Scene& s, const json& op) {
    std::string err;
    GroomField* f = resolve_field(s, op, "groom_state_report", err);
    if (!f) return fail(err);
    StateFx fx = state_fx(*f);
    auto ms = measure_field(s, *f);
    Vec3 darkened = f->root_color *
                    static_cast<float>(1.0 - fx.darken);
    return ok({{"field", f->name},
               {"state", f->state},
               {"state_amount", f->state_amount},
               {"density_multiplier", fx.density},
               {"length_multiplier", fx.length},
               {"clump_effective", clampd(f->clump + fx.clump_add, 0, 1)},
               {"darken_fraction", fx.darken},
               {"root_color_effective", vec_json(darkened)},
               {"wind_dir", vec_json(f->wind_dir)},
               {"targets", measures_json(ms)},
               {"stats", stats_json(stats_of(ms))}});
}

namespace {
// Baked shell/fin nodes for a field: names field_target_shell_i /
// field_target_fins, created by fur_shell_bake / fur_fin_bake.
struct ShellInfo {
    json nodes = json::array();
    int shell_nodes = 0, fin_nodes = 0;
    long long faces = 0, verts = 0;
    double max_expansion = 0;
};
ShellInfo shell_info(Scene& s, const GroomField& f) {
    ShellInfo info;
    for (const auto& t : f.targets) {
        Part base;
        std::string err;
        bool have_base = measure_part(s, t.name, base, err);
        std::string shell_prefix = f.name + "_" + t.name + "_shell_";
        std::string fin_name = f.name + "_" + t.name + "_fins";
        for (const auto& n : s.nodes) {
            bool is_shell = n.name.rfind(shell_prefix, 0) == 0;
            bool is_fin = n.name == fin_name;
            if (!is_shell && !is_fin) continue;
            Part p;
            std::string perr;
            double expansion = 0;
            long long nf = 0, nv = 0;
            if (n.mesh >= 0 && n.mesh < static_cast<int>(s.meshes.size())) {
                nf = static_cast<long long>(
                    s.meshes[static_cast<size_t>(n.mesh)].faces.size());
                nv = static_cast<long long>(
                    s.meshes[static_cast<size_t>(n.mesh)].positions.size());
            }
            if (have_base && measure_part(s, n.name, p, perr)) {
                Vec3 base_ext = base.bbox_max - base.bbox_min;
                Vec3 ext = p.bbox_max - p.bbox_min;
                expansion = std::max({ext.x - base_ext.x, ext.y - base_ext.y,
                                      ext.z - base_ext.z}) /
                            2.0;
                info.max_expansion = std::max(info.max_expansion, expansion);
            }
            info.nodes.push_back({{"node", n.name},
                                  {"kind", is_shell ? "shell" : "fins"},
                                  {"target", t.name},
                                  {"faces", nf},
                                  {"verts", nv},
                                  {"bbox_expansion_world", expansion}});
            info.faces += nf;
            info.verts += nv;
            if (is_shell) ++info.shell_nodes; else ++info.fin_nodes;
        }
    }
    return info;
}
}  // namespace

GroomResult groom_silhouette_report_op(Scene& s, const json& op) {
    std::string err;
    GroomField* f = resolve_field(s, op, "groom_silhouette_report", err);
    if (!f) return fail(err);
    auto ms = measure_field(s, *f);
    ShellInfo shells = shell_info(s, *f);
    FieldStats st = stats_of(ms);
    return ok({{"field", f->name},
               {"silhouette_softness_predicted", st.softness_mean},
               {"smooth_control_softness", 0.0},
               {"softness_gain_vs_smooth", st.softness_mean},
               {"shell_measured_expansion_world", shells.max_expansion},
               {"shell_nodes", shells.shell_nodes},
               {"fin_nodes", shells.fin_nodes},
               {"model", "coverage*(1-exp(-6*length/diagonal)); expansion "
                         "measured from baked shell bbox when present"},
               {"targets", measures_json(ms)},
               {"stats", stats_json(st)}});
}

GroomResult groom_shell_report_op(Scene& s, const json& op) {
    std::string err;
    GroomField* f = resolve_field(s, op, "groom_shell_report", err);
    if (!f) return fail(err);
    ShellInfo shells = shell_info(s, *f);
    return ok({{"field", f->name},
               {"shell_nodes", shells.shell_nodes},
               {"fin_nodes", shells.fin_nodes},
               {"faces", shells.faces},
               {"verts", shells.verts},
               {"max_bbox_expansion_world", shells.max_expansion},
               {"nodes", shells.nodes}});
}

GroomResult groom_compare_op(Scene& s, const json& op) {
    std::string a = str(op, "a"), b = str(op, "b");
    GroomField* fa = find_field(s, a);
    GroomField* fb = find_field(s, b);
    if (!fa) return fail("groom_compare: no groom field named '" + a + "'");
    if (!fb) return fail("groom_compare: no groom field named '" + b + "'");
    FieldStats sa = stats_of(measure_field(s, *fa));
    FieldStats sb = stats_of(measure_field(s, *fb));
    return ok({{"a", a},
               {"b", b},
               {"a_stats", stats_json(sa)},
               {"b_stats", stats_json(sb)},
               {"delta", {{"coverage_mean", sb.coverage_mean - sa.coverage_mean},
                          {"alignment_mean", sb.alignment_mean - sa.alignment_mean},
                          {"density_cv", sb.density_cv - sa.density_cv},
                          {"length_mean_world", sb.length_mean - sa.length_mean},
                          {"softness_mean", sb.softness_mean - sa.softness_mean}}}});
}

GroomResult groom_audit_op(Scene& s, const json& op) {
    std::string err;
    GroomField* f = resolve_field(s, op, "groom_audit", err);
    if (!f) return fail(err);
    auto ms = measure_field(s, *f);
    FieldStats st = stats_of(ms);
    json findings = audit_findings(s, *f, op);
    double score = clampd(0.35 * st.coverage_mean + 0.30 * st.alignment_mean +
                              0.20 * (1.0 - clampd(st.density_cv, 0, 1)) +
                              0.15 * (1.0 - clampd(st.bald_max, 0, 1)),
                          0, 1);
    return ok({{"field", f->name},
               {"score", score},
               {"findings", findings},
               {"finding_count", findings.size()},
               {"targets", measures_json(ms)},
               {"stats", stats_json(st)}});
}

GroomResult groom_gate_op(Scene& s, const json& op) {
    std::string err;
    GroomField* f = resolve_field(s, op, "groom_gate", err);
    if (!f) return fail(err);
    json findings = audit_findings(s, *f, op);
    bool pass = findings.empty();
    return ok({{"field", f->name},
               {"pass", pass},
               {"findings", findings},
               {"finding_count", findings.size()},
               {"stats", stats_json(stats_of(measure_field(s, *f)))}},
              pass ? "groom gate passes for " + f->name
                   : "groom gate FAILS for " + f->name + ": " +
                         std::to_string(findings.size()) + " finding(s)");
}

// ------------------------------------------------------------------
// Authoring / repair
// ------------------------------------------------------------------

GroomResult groom_field_create_op(Scene& s, const json& op) {
    std::string name = field_name(op);
    if (name.empty()) return fail("groom_field_create: 'name' required");
    if (find_field(s, name))
        return fail("groom_field_create: field '" + name + "' already exists");
    GroomField f;
    f.name = name;
    std::string err;
    if (!apply_params(f, op, "groom_field_create", err)) return fail(err);
    if (!add_targets(s, f, op, "groom_field_create", err)) return fail(err);
    s.groom_fields.push_back(f);
    auto ms = measure_field(s, s.groom_fields.back());
    return ok({{"field", field_json(s.groom_fields.back())},
               {"targets", measures_json(ms)},
               {"stats", stats_json(stats_of(ms))}},
              "created groom field " + name);
}

GroomResult groom_field_remove_op(Scene& s, const json& op) {
    std::string err;
    GroomField* f = resolve_field(s, op, "groom_field_remove", err);
    if (!f) return fail(err);
    std::string name = f->name;
    s.groom_fields.erase(
        std::remove_if(s.groom_fields.begin(), s.groom_fields.end(),
                       [&](const GroomField& x) { return x.name == name; }),
        s.groom_fields.end());
    return ok({{"removed", name}}, "removed groom field " + name);
}

GroomResult groom_field_set_op(Scene& s, const json& op) {
    std::string err;
    GroomField* f = resolve_field(s, op, "groom_field_set", err);
    if (!f) return fail(err);
    FieldStats before = stats_of(measure_field(s, *f));
    if (!apply_params(*f, op, "groom_field_set", err)) return fail(err);
    if (!add_targets(s, *f, op, "groom_field_set", err)) return fail(err);
    auto ms = measure_field(s, *f);
    return ok({{"field", field_json(*f)},
               {"targets", measures_json(ms)},
               {"before", stats_json(before)},
               {"after", stats_json(stats_of(ms))}});
}

GroomResult groom_target_set_op(Scene& s, const json& op) {
    std::string err;
    GroomField* f = resolve_field(s, op, "groom_target_set", err);
    if (!f) return fail(err);
    std::string tn = str(op, "target");
    if (tn.empty()) return fail("groom_target_set: 'target' required");
    if (!add_targets(s, *f, op, "groom_target_set", err)) return fail(err);
    GroomTarget* t = nullptr;
    for (auto& x : f->targets)
        if (x.name == tn) t = &x;
    if (!t) return fail("groom_target_set: target '" + tn + "' not bound");
    auto ranged = [&](const char* k, double lo, double hi, double& dst) {
        if (!op.contains(k)) return true;
        double v = num(op, k, lo - 1);
        if (v < lo || v > hi) {
            err = std::string("groom_target_set: ") + k + " must be in [" +
                  std::to_string(lo) + "," + std::to_string(hi) + "]";
            return false;
        }
        dst = v;
        return true;
    };
    if (!ranged("density_factor", 0, 4, t->density_factor)) return fail(err);
    if (!ranged("length_factor", 0.01, 8, t->length_factor)) return fail(err);
    if (!ranged("direction_offset_deg", -180, 180, t->direction_offset_deg))
        return fail(err);
    if (!ranged("bald_radius_deg", 0, 180, t->bald_radius_deg))
        return fail(err);
    if (!parse_vec(op, "bald_center", t->bald_center, err, "groom_target_set"))
        return fail(err);
    if (length(t->bald_center) < 1e-6f)
        return fail("groom_target_set: bald_center must be non-zero");
    t->bald_center = normalize(t->bald_center);
    auto ms = measure_field(s, *f);
    return ok({{"field", f->name},
               {"target", tn},
               {"targets", measures_json(ms)},
               {"stats", stats_json(stats_of(ms))}});
}

GroomResult groom_preset_apply_op(Scene& s, const json& op) {
    std::string preset = str(op, "preset");
    if (preset.empty()) preset = str(op, "kind");
    struct Preset {
        double length, density, coverage, clump, curl, taper;
        int layers;
    };
    static const std::map<std::string, Preset> presets = {
        {"short_coat", {0.04, 0.92, 0.88, 0.15, 0.05, 0.7, 5}},
        {"long_coat", {0.14, 0.80, 0.85, 0.30, 0.15, 0.8, 8}},
        {"mane", {0.28, 0.88, 0.90, 0.35, 0.10, 0.85, 10}},
        {"crest", {0.20, 0.75, 0.80, 0.25, 0.05, 0.8, 8}},
        {"feather_fringe", {0.16, 0.68, 0.75, 0.10, 0.20, 0.9, 7}},
        {"undercoat", {0.05, 0.98, 0.95, 0.20, 0.30, 0.6, 4}},
    };
    auto it = presets.find(preset);
    if (it == presets.end())
        return fail("groom_preset_apply: unknown preset '" + preset +
                    "' (short_coat|long_coat|mane|crest|feather_fringe|"
                    "undercoat)");
    std::string name = field_name(op);
    if (name.empty()) name = preset;
    GroomField* f = find_field(s, name);
    bool created = false;
    if (!f) {
        GroomField nf;
        nf.name = name;
        s.groom_fields.push_back(nf);
        f = &s.groom_fields.back();
        created = true;
    }
    f->kind = preset;
    f->direction = "contour";
    f->length_world = it->second.length;
    f->density = it->second.density;
    f->coverage_target = it->second.coverage;
    f->clump = it->second.clump;
    f->curl = it->second.curl;
    f->taper = it->second.taper;
    f->shell_layers = it->second.layers;
    std::string err;
    json params = op;
    params.erase("kind");
    if (!apply_params(*f, params, "groom_preset_apply", err)) return fail(err);
    f->kind = preset;
    if (!add_targets(s, *f, op, "groom_preset_apply", err)) return fail(err);
    auto ms = measure_field(s, *f);
    return ok({{"preset", preset},
               {"created", created},
               {"field", field_json(*f)},
               {"targets", measures_json(ms)},
               {"stats", stats_json(stats_of(ms))}});
}

GroomResult groom_state_apply_op(Scene& s, const json& op) {
    std::string err;
    GroomField* f = resolve_field(s, op, "groom_state_apply", err);
    if (!f) return fail(err);
    std::string state = str(op, "state");
    if (!valid_state(state))
        return fail("groom_state_apply: state must be dry|matted|wet|wind, "
                    "got '" + state + "'");
    double amount = num(op, "amount", num(op, "state_amount", 1.0));
    if (amount < 0 || amount > 1)
        return fail("groom_state_apply: amount must be in [0,1]");
    FieldStats before = stats_of(measure_field(s, *f));
    std::string old = f->state;
    f->state = state;
    f->state_amount = state == "dry" ? 0 : amount;
    if (!parse_vec(op, "wind_dir", f->wind_dir, err, "groom_state_apply"))
        return fail(err);
    if (length(f->wind_dir) > 1e-6f) f->wind_dir = normalize(f->wind_dir);
    auto ms = measure_field(s, *f);
    StateFx fx = state_fx(*f);
    return ok({{"field", f->name},
               {"state_before", old},
               {"state", f->state},
               {"state_amount", f->state_amount},
               {"density_multiplier", fx.density},
               {"length_multiplier", fx.length},
               {"clump_effective", clampd(f->clump + fx.clump_add, 0, 1)},
               {"darken_fraction", fx.darken},
               {"targets", measures_json(ms)},
               {"before", stats_json(before)},
               {"after", stats_json(stats_of(ms))}});
}

GroomResult groom_flow_align_op(Scene& s, const json& op) {
    std::string err;
    GroomField* f = resolve_field(s, op, "groom_flow_align", err);
    if (!f) return fail(err);
    FieldStats before = stats_of(measure_field(s, *f));
    json actions = json::array();
    if (f->direction != "contour") {
        actions.push_back("direction " + f->direction + " -> contour");
        f->direction = "contour";
    }
    for (auto& t : f->targets) {
        if (std::fabs(t.direction_offset_deg) > 1e-9) {
            actions.push_back("offset " + t.name + " " +
                              std::to_string(t.direction_offset_deg) + " -> 0");
            t.direction_offset_deg = 0;
        }
    }
    auto ms = measure_field(s, *f);
    return ok({{"field", f->name},
               {"actions", actions},
               {"targets", measures_json(ms)},
               {"before", stats_json(before)},
               {"after", stats_json(stats_of(ms))}});
}

namespace {
double geomean_factor(const std::vector<GroomTarget>& ts, bool density) {
    double sum = 0;
    int n = 0;
    for (const auto& t : ts) {
        double v = density ? t.density_factor : t.length_factor;
        if (v > 0) { sum += std::log(v); ++n; }
    }
    return n ? std::exp(sum / n) : 1.0;
}
}  // namespace

GroomResult groom_density_equalize_op(Scene& s, const json& op) {
    std::string err;
    GroomField* f = resolve_field(s, op, "groom_density_equalize", err);
    if (!f) return fail(err);
    if (f->targets.empty())
        return fail("groom_density_equalize: field '" + f->name +
                    "' has no targets");
    FieldStats before = stats_of(measure_field(s, *f));
    double g = 0;
    for (const auto& t : f->targets) g = std::max(g, t.density_factor);
    json actions = json::array();
    for (auto& t : f->targets) {
        if (std::fabs(t.density_factor - g) > 1e-9)
            actions.push_back("density_factor " + t.name + " " +
                              std::to_string(t.density_factor) + " -> " +
                              std::to_string(g));
        t.density_factor = g;
    }
    auto ms = measure_field(s, *f);
    return ok({{"field", f->name},
               {"actions", actions},
               {"targets", measures_json(ms)},
               {"before", stats_json(before)},
               {"after", stats_json(stats_of(ms))}});
}

GroomResult groom_bald_repair_op(Scene& s, const json& op) {
    std::string err;
    GroomField* f = resolve_field(s, op, "groom_bald_repair", err);
    if (!f) return fail(err);
    FieldStats before = stats_of(measure_field(s, *f));
    json actions = json::array();
    std::string only = str(op, "target");
    for (auto& t : f->targets) {
        if (!only.empty() && t.name != only) continue;
        if (t.bald_radius_deg > 0) {
            actions.push_back("bald spot " + t.name + " radius " +
                              std::to_string(t.bald_radius_deg) + " -> 0");
            t.bald_radius_deg = 0;
        }
    }
    if (!only.empty() && actions.empty())
        return fail("groom_bald_repair: target '" + only +
                    "' has no bald spot to repair");
    auto ms = measure_field(s, *f);
    return ok({{"field", f->name},
               {"actions", actions},
               {"targets", measures_json(ms)},
               {"before", stats_json(before)},
               {"after", stats_json(stats_of(ms))}});
}

GroomResult groom_length_set_op(Scene& s, const json& op) {
    std::string err;
    GroomField* f = resolve_field(s, op, "groom_length_set", err);
    if (!f) return fail(err);
    double len = num(op, "length_world", num(op, "length", -1));
    if (len <= 0 || len > 10)
        return fail("groom_length_set: length_world must be in (0,10]");
    FieldStats before = stats_of(measure_field(s, *f));
    f->length_world = len;
    json actions = json::array({"length_world -> " + std::to_string(len)});
    if (boolean(op, "normalize_factors", false)) {
        double g = geomean_factor(f->targets, false);
        for (auto& t : f->targets) t.length_factor = g;
        actions.push_back("length factors normalized to " + std::to_string(g));
    }
    auto ms = measure_field(s, *f);
    return ok({{"field", f->name},
               {"actions", actions},
               {"targets", measures_json(ms)},
               {"before", stats_json(before)},
               {"after", stats_json(stats_of(ms))}});
}

GroomResult groom_copy_op(Scene& s, const json& op) {
    std::string from = str(op, "from"), to = str(op, "to");
    if (to.empty()) to = str(op, "name");
    GroomField* src = find_field(s, from);
    if (!src) return fail("groom_copy: no groom field named '" + from + "'");
    if (to.empty()) return fail("groom_copy: 'to' name required");
    if (find_field(s, to))
        return fail("groom_copy: field '" + to + "' already exists");
    GroomField copy = *src;
    copy.name = to;
    s.groom_fields.push_back(copy);
    return ok({{"field", field_json(s.groom_fields.back())}},
              "copied groom field " + from + " -> " + to);
}

GroomResult groom_blend_op(Scene& s, const json& op) {
    std::string a = str(op, "a"), b = str(op, "b");
    GroomField* fa = find_field(s, a);
    GroomField* fb = find_field(s, b);
    if (!fa) return fail("groom_blend: no groom field named '" + a + "'");
    if (!fb) return fail("groom_blend: no groom field named '" + b + "'");
    double t = num(op, "t", 0.5);
    if (t < 0 || t > 1) return fail("groom_blend: t must be in [0,1]");
    std::string to = str(op, "to");
    if (to.empty()) to = str(op, "name");
    if (to.empty()) to = a + "_blend";
    if (find_field(s, to))
        return fail("groom_blend: field '" + to + "' already exists");
    GroomField out = *fa;
    out.name = to;
    out.kind = t < 0.5 ? fa->kind : fb->kind;
    auto lerp_d = [&](double x, double y) { return x + (y - x) * t; };
    out.length_world = lerp_d(fa->length_world, fb->length_world);
    out.density = lerp_d(fa->density, fb->density);
    out.coverage_target = lerp_d(fa->coverage_target, fb->coverage_target);
    out.clump = lerp_d(fa->clump, fb->clump);
    out.curl = lerp_d(fa->curl, fb->curl);
    out.taper = lerp_d(fa->taper, fb->taper);
    out.root_color = lerp(fa->root_color, fb->root_color,
                          static_cast<float>(t));
    out.tip_color = lerp(fa->tip_color, fb->tip_color, static_cast<float>(t));
    out.shell_layers = static_cast<int>(
        std::lround(lerp_d(fa->shell_layers, fb->shell_layers)));
    for (auto& ot : out.targets)
        for (const auto& bt : fb->targets)
            if (bt.name == ot.name) {
                ot.density_factor = lerp_d(ot.density_factor, bt.density_factor);
                ot.length_factor = lerp_d(ot.length_factor, bt.length_factor);
            }
    s.groom_fields.push_back(out);
    auto ms = measure_field(s, s.groom_fields.back());
    return ok({{"field", field_json(s.groom_fields.back())},
               {"t", t},
               {"targets", measures_json(ms)},
               {"stats", stats_json(stats_of(ms))}});
}

namespace {
bool vertex_bald(const GroomTarget& t, Vec3 local_pos, Vec3 local_centroid) {
    if (t.bald_radius_deg <= 0) return false;
    Vec3 d = normalize(local_pos - local_centroid);
    if (length(d) < 1e-6f) return false;
    double cosr = std::cos(clampd(t.bald_radius_deg, 0, 180) * kPi / 180.0);
    return dot(d, normalize(t.bald_center)) >= cosr;
}

int groom_material(Scene& s, const GroomField& f, const std::string& name,
                   double frac, double opacity) {
    Material mat;
    mat.name = name;
    StateFx fx = state_fx(f);
    Vec3 col = lerp(f.root_color, f.tip_color, static_cast<float>(frac));
    mat.albedo = col * static_cast<float>(1.0 - fx.darken);
    mat.roughness = 0.92f;
    mat.opacity = static_cast<float>(clampd(opacity, 0.02, 1));
    mat.alpha_mode = Material::AlphaMode::Blend;
    mat.double_sided = true;
    s.materials.push_back(mat);
    return static_cast<int>(s.materials.size()) - 1;
}
}  // namespace

GroomResult fur_shell_bake_op(Scene& s, const json& op) {
    std::string err;
    GroomField* f = resolve_field(s, op, "fur_shell_bake", err);
    if (!f) return fail(err);
    if (f->targets.empty())
        return fail("fur_shell_bake: field '" + f->name + "' has no targets");
    int layers = static_cast<int>(num(op, "layers", f->shell_layers));
    if (layers < 1 || layers > 24)
        return fail("fur_shell_bake: layers must be in [1,24]");
    // Validate everything before creating anything.
    struct Job { GroomTarget t; Part part; };
    std::vector<Job> jobs;
    long long total_verts = 0;
    for (const auto& t : f->targets) {
        Part p;
        std::string perr;
        if (!measure_part(s, t.name, p, perr))
            return fail("fur_shell_bake: target " + perr);
        for (int i = 1; i <= layers; ++i) {
            std::string name = f->name + "_" + t.name + "_shell_" +
                               std::to_string(i);
            if (s.find_node(name) >= 0)
                return fail("fur_shell_bake: node '" + name +
                            "' already exists (remove baked shells first)");
        }
        total_verts += static_cast<long long>(
            s.meshes[static_cast<size_t>(p.mesh)].positions.size()) * layers;
        jobs.push_back({t, p});
    }
    if (total_verts > 2000000)
        return fail("fur_shell_bake: " + std::to_string(total_verts) +
                    " shell verts exceeds cap 2000000 (reduce layers)");
    StateFx fx = state_fx(*f);
    json baked = json::array();
    long long total_faces = 0;
    for (const auto& job : jobs) {
        const Node src_node = s.nodes[static_cast<size_t>(job.part.node)];
        const Mesh src_mesh = s.meshes[static_cast<size_t>(job.part.mesh)];
        std::vector<Vec3> normals = vertex_normals(src_mesh);
        Vec3 local_centroid{0, 0, 0};
        for (const Vec3& p : src_mesh.positions) local_centroid += p;
        if (!src_mesh.positions.empty())
            local_centroid = local_centroid *
                             (1.0f / static_cast<float>(src_mesh.positions.size()));
        double len = f->length_world * job.t.length_factor * fx.length *
                     (1.0 - 0.35 * f->curl);
        for (int layer = 1; layer <= layers; ++layer) {
            double frac = static_cast<double>(layer) / layers;
            Mesh mesh;
            std::string name = f->name + "_" + job.t.name + "_shell_" +
                               std::to_string(layer);
            mesh.name = name;
            mesh.smooth = true;
            mesh.positions.reserve(src_mesh.positions.size());
            for (size_t i = 0; i < src_mesh.positions.size(); ++i) {
                Vec3 n = normals[i];
                if (length(n) < 1e-6f) n = {0, 1, 0};
                Vec3 tangent = normalize(
                    f->axis - n * dot(normalize(f->axis), n));
                Vec3 offset = n * static_cast<float>(len * frac) +
                              tangent * static_cast<float>(len * 0.35 * frac);
                mesh.positions.push_back(src_mesh.positions[i] + offset);
            }
            for (const Face& face : src_mesh.faces) {
                if (face.v.size() < 3) continue;
                bool all_bald = true;
                for (uint32_t idx : face.v)
                    if (idx < src_mesh.positions.size() &&
                        !vertex_bald(job.t, src_mesh.positions[idx],
                                     local_centroid))
                        all_bald = false;
                if (!all_bald) mesh.faces.push_back(face);
            }
            mesh.has_uv = src_mesh.has_uv;
            mesh.corner_attr = src_mesh.corner_attr;
            if (mesh.corner_attr.size() !=
                [&] {
                    size_t tris = 0;
                    for (const Face& face : mesh.faces)
                        if (face.v.size() >= 3) tris += face.v.size() - 2;
                    return tris * 3;
                }())
                mesh.corner_attr.clear();
            mesh_sync_render(mesh);
            total_faces += static_cast<long long>(mesh.faces.size());
            s.meshes.push_back(std::move(mesh));
            double opacity = std::pow(1.0 - frac, 0.5 + f->taper) * 0.9 + 0.05;
            int mat = groom_material(s, *f, name + "Mat", frac, opacity);
            Node n = src_node;
            n.id = 0;
            n.name = name;
            n.mesh = static_cast<int>(s.meshes.size()) - 1;
            n.material = mat;
            s.add_node(n);
            baked.push_back(name);
        }
    }
    ShellInfo shells = shell_info(s, *f);
    auto ms = measure_field(s, *f);
    return ok({{"field", f->name},
               {"layers", layers},
               {"baked_nodes", baked},
               {"shell_nodes", shells.shell_nodes},
               {"faces", total_faces},
               {"verts", total_verts},
               {"max_bbox_expansion_world", shells.max_expansion},
               {"silhouette_softness_mean",
                stats_of(ms).softness_mean},
               {"smooth_control_softness", 0.0}},
              "baked " + std::to_string(baked.size()) + " fur shells for " +
                  f->name);
}

GroomResult fur_fin_bake_op(Scene& s, const json& op) {
    std::string err;
    GroomField* f = resolve_field(s, op, "fur_fin_bake", err);
    if (!f) return fail(err);
    if (f->targets.empty())
        return fail("fur_fin_bake: field '" + f->name + "' has no targets");
    int max_fins = static_cast<int>(num(op, "max_fins", 4000));
    if (max_fins < 1 || max_fins > 50000)
        return fail("fur_fin_bake: max_fins must be in [1,50000]");
    struct Job { GroomTarget t; Part part; };
    std::vector<Job> jobs;
    for (const auto& t : f->targets) {
        Part p;
        std::string perr;
        if (!measure_part(s, t.name, p, perr))
            return fail("fur_fin_bake: target " + perr);
        std::string name = f->name + "_" + t.name + "_fins";
        if (s.find_node(name) >= 0)
            return fail("fur_fin_bake: node '" + name +
                        "' already exists (remove baked fins first)");
        jobs.push_back({t, p});
    }
    StateFx fx = state_fx(*f);
    json baked = json::array();
    long long total_fins = 0;
    for (const auto& job : jobs) {
        const Node src_node = s.nodes[static_cast<size_t>(job.part.node)];
        const Mesh src_mesh = s.meshes[static_cast<size_t>(job.part.mesh)];
        std::vector<Vec3> normals = vertex_normals(src_mesh);
        Vec3 local_centroid{0, 0, 0};
        for (const Vec3& p : src_mesh.positions) local_centroid += p;
        if (!src_mesh.positions.empty())
            local_centroid = local_centroid *
                             (1.0f / static_cast<float>(src_mesh.positions.size()));
        std::set<std::pair<uint32_t, uint32_t>> edges;
        for (const Face& face : src_mesh.faces)
            for (size_t i = 0; i < face.v.size(); ++i) {
                uint32_t a = face.v[i], b = face.v[(i + 1) % face.v.size()];
                if (a != b) edges.insert(a < b ? std::make_pair(a, b)
                                               : std::make_pair(b, a));
            }
        std::vector<std::pair<uint32_t, uint32_t>> edge_list(edges.begin(),
                                                             edges.end());
        size_t stride = edge_list.size() > static_cast<size_t>(max_fins)
                            ? (edge_list.size() + max_fins - 1) / max_fins
                            : 1;
        double len = f->length_world * job.t.length_factor * fx.length *
                     (1.0 - 0.35 * f->curl);
        Mesh mesh;
        std::string name = f->name + "_" + job.t.name + "_fins";
        mesh.name = name;
        long long fins = 0;
        for (size_t ei = 0; ei < edge_list.size(); ei += stride) {
            uint32_t a = edge_list[ei].first, b = edge_list[ei].second;
            if (a >= src_mesh.positions.size() ||
                b >= src_mesh.positions.size())
                continue;
            if (vertex_bald(job.t, src_mesh.positions[a], local_centroid) &&
                vertex_bald(job.t, src_mesh.positions[b], local_centroid))
                continue;
            uint32_t base = static_cast<uint32_t>(mesh.positions.size());
            for (uint32_t idx : {a, b}) {
                Vec3 n = normals[idx];
                if (length(n) < 1e-6f) n = {0, 1, 0};
                Vec3 tangent = normalize(
                    f->axis - n * dot(normalize(f->axis), n));
                mesh.positions.push_back(src_mesh.positions[idx]);
                mesh.positions.push_back(
                    src_mesh.positions[idx] +
                    n * static_cast<float>(len) +
                    tangent * static_cast<float>(len * 0.35));
            }
            Face face;
            face.v = {base, base + 2, base + 3, base + 1};
            mesh.faces.push_back(face);
            ++fins;
        }
        if (fins == 0)
            return fail("fur_fin_bake: no fins generated for '" + job.t.name +
                        "' (fully bald or degenerate)");
        mesh_sync_render(mesh);
        s.meshes.push_back(std::move(mesh));
        int mat = groom_material(s, *f, name + "Mat", 0.6, 0.55);
        Node n = src_node;
        n.id = 0;
        n.name = name;
        n.mesh = static_cast<int>(s.meshes.size()) - 1;
        n.material = mat;
        s.add_node(n);
        baked.push_back(name);
        total_fins += fins;
    }
    ShellInfo shells = shell_info(s, *f);
    return ok({{"field", f->name},
               {"baked_nodes", baked},
               {"fins", total_fins},
               {"fin_nodes", shells.fin_nodes},
               {"max_bbox_expansion_world", shells.max_expansion}},
              "baked " + std::to_string(total_fins) + " fur fins for " +
                  f->name);
}

GroomResult groom_repair_pass_op(Scene& s, const json& op) {
    std::string err;
    GroomField* f = resolve_field(s, op, "groom_repair_pass", err);
    if (!f) return fail(err);
    if (f->targets.empty())
        return fail("groom_repair_pass: field '" + f->name + "' has no targets");
    FieldStats before = stats_of(measure_field(s, *f));
    json findings_before = audit_findings(s, *f, op);
    json actions = json::array();
    if (f->direction != "contour") {
        actions.push_back("direction " + f->direction + " -> contour");
        f->direction = "contour";
    }
    for (auto& t : f->targets) {
        if (std::fabs(t.direction_offset_deg) > 1e-9) {
            actions.push_back("offset " + t.name + " -> 0");
            t.direction_offset_deg = 0;
        }
        if (t.bald_radius_deg > 0) {
            actions.push_back("bald spot " + t.name + " repaired");
            t.bald_radius_deg = 0;
        }
    }
    double gd = 0;
    for (const auto& t : f->targets) gd = std::max(gd, t.density_factor);
    double gl = geomean_factor(f->targets, false);
    for (auto& t : f->targets) {
        if (std::fabs(t.density_factor - gd) > 1e-9)
            actions.push_back("density_factor " + t.name + " -> " +
                              std::to_string(gd));
        if (std::fabs(t.length_factor - gl) > 1e-9)
            actions.push_back("length_factor " + t.name + " -> " +
                              std::to_string(gl));
        t.density_factor = gd;
        t.length_factor = gl;
    }
    if (!f->enabled) {
        f->enabled = true;
        actions.push_back("enabled false -> true");
    }
    if (boolean(op, "dry", false) && f->state != "dry") {
        actions.push_back("state " + f->state + " -> dry");
        f->state = "dry";
        f->state_amount = 0;
    }
    auto ms = measure_field(s, *f);
    return ok({{"field", f->name},
               {"actions", actions},
               {"findings_before", findings_before},
               {"findings_after", audit_findings(s, *f, op)},
               {"targets", measures_json(ms)},
               {"before", stats_json(before)},
               {"after", stats_json(stats_of(ms))}});
}

nlohmann::json groom_fields_to_json(const std::vector<GroomField>& fields) {
    json arr = json::array();
    for (const auto& f : fields) arr.push_back(field_json(f));
    return arr;
}

void groom_fields_from_json(const nlohmann::json& j,
                            std::vector<GroomField>& fields) {
    fields.clear();
    if (!j.is_array()) return;
    auto vec_of = [](const json& jf, const char* k, Vec3 dflt) {
        if (jf.contains(k) && jf[k].is_array() && jf[k].size() == 3)
            return Vec3{static_cast<float>(jf[k][0].get<double>()),
                        static_cast<float>(jf[k][1].get<double>()),
                        static_cast<float>(jf[k][2].get<double>())};
        return dflt;
    };
    for (const auto& jf : j) {
        if (!jf.is_object()) continue;
        GroomField f;
        f.name = jf.value("name", "");
        f.kind = jf.value("kind", "short_coat");
        f.direction = jf.value("direction", "contour");
        f.length_world = jf.value("length_world", 0.04);
        f.density = jf.value("density", 0.9);
        f.coverage_target = jf.value("coverage_target", 0.85);
        f.clump = jf.value("clump", 0.2);
        f.curl = jf.value("curl", 0.0);
        f.taper = jf.value("taper", 0.7);
        f.root_color = vec_of(jf, "root_color", f.root_color);
        f.tip_color = vec_of(jf, "tip_color", f.tip_color);
        f.state = jf.value("state", "dry");
        f.state_amount = jf.value("state_amount", 0.0);
        f.wind_dir = vec_of(jf, "wind_dir", f.wind_dir);
        f.axis = vec_of(jf, "axis", f.axis);
        f.seed = jf.value("seed", 7);
        f.shell_layers = jf.value("shell_layers", 6);
        f.enabled = jf.value("enabled", true);
        if (f.name.empty() || !valid_kind(f.kind) || !valid_state(f.state) ||
            f.length_world <= 0 || f.density < 0 || f.density > 1 ||
            length(f.axis) < 1e-6f)
            continue;  // invalid entry dropped, never repaired
        f.axis = normalize(f.axis);
        if (jf.contains("targets") && jf["targets"].is_array())
            for (const auto& jt : jf["targets"]) {
                if (!jt.is_object()) continue;
                GroomTarget t;
                t.name = jt.value("name", "");
                t.density_factor = jt.value("density_factor", 1.0);
                t.length_factor = jt.value("length_factor", 1.0);
                t.direction_offset_deg =
                    jt.value("direction_offset_deg", 0.0);
                t.bald_radius_deg = jt.value("bald_radius_deg", 0.0);
                t.bald_center = vec_of(jt, "bald_center", t.bald_center);
                if (!t.name.empty() && t.density_factor >= 0 &&
                    t.length_factor > 0)
                    f.targets.push_back(t);
            }
        fields.push_back(f);
    }
}

}  // namespace kiln
