#include "groom.hpp"

#include "../render/software.hpp"
#include "scene.hpp"
#include "texture.hpp"

#include <algorithm>
#include <array>
#include <chrono>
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


// ------------------------------------------------------------------
// v8 slice 11 — hair/grooming round 2: strand-node instruments.
// v5 slice 14 groom fields measure declared fields; the Dec 16
// sculptor findings were about real strand NODES (350 tube strands,
// a material per strand failing the gate, no alpha hair-card
// material, per-op cost growing with node count). These ops stand
// on live scene state: mesh nodes whose name starts with a declared
// prefix (default "Hair"), their meshes and materials. Audit
// candidates particle.disconnect_hair survives as the batch
// strand_detach_solve (one op for N strands, world preserved,
// shear refused by residual — reparent_preserve_world is the
// single-node op); dupliob_copy/refresh/remove, edited_clear and
// particle_system_remove_all are struck (no particle-instance or
// edit-history state exists to audit; remove-all is a bare delete
// verb) — recorded in TODO.md.

namespace {

GroomResult okm(const std::string& m, json data) {
    return ok(std::move(data), m);
}

struct Strand {
    int node = -1;
    std::string name;
    int mesh = -1;
    int material = -1;
    int parent = -1;
    Vec3 translation{0, 0, 0};
    Vec3 bbox_min{0, 0, 0}, bbox_max{0, 0, 0};
    bool has_bbox = false;
    long triangles = 0;
    long vertices = 0;
    bool has_uv = false;
};

std::string strand_prefix(const json& op) {
    std::string p = str(op, "prefix", "Hair");
    return p;
}

std::vector<Strand> strands_of(Scene& s, const std::string& prefix) {
    std::vector<Strand> out;
    for (size_t i = 0; i < s.nodes.size(); ++i) {
        const Node& n = s.nodes[i];
        if (n.type != NodeType::Mesh) continue;
        if (n.name.rfind(prefix, 0) != 0) continue;
        Strand st;
        st.node = int(i);
        st.name = n.name;
        st.mesh = n.mesh;
        st.material = n.material;
        st.parent = n.parent;
        st.translation = n.translation;
        if (n.mesh >= 0 && n.mesh < int(s.meshes.size())) {
            const Mesh& m = s.meshes[size_t(n.mesh)];
            st.vertices = long(m.positions.size());
            st.has_uv = m.has_uv;
            if (!m.indices.empty())
                st.triangles = long(m.indices.size() / 3);
            else
                for (const Face& f : m.faces)
                    if (f.v.size() >= 3)
                        st.triangles += long(f.v.size() - 2);
            if (!m.positions.empty()) {
                const Mat4 world = s.world_matrix(int(i));
                bool first = true;
                for (const Vec3& q : m.positions) {
                    const Vec3 p = transform_point(world, q);
                    if (first) {
                        st.bbox_min = p;
                        st.bbox_max = p;
                        first = false;
                    }
                    st.bbox_min.x = std::min(st.bbox_min.x, p.x);
                    st.bbox_min.y = std::min(st.bbox_min.y, p.y);
                    st.bbox_min.z = std::min(st.bbox_min.z, p.z);
                    st.bbox_max.x = std::max(st.bbox_max.x, p.x);
                    st.bbox_max.y = std::max(st.bbox_max.y, p.y);
                    st.bbox_max.z = std::max(st.bbox_max.z, p.z);
                }
                st.has_bbox = true;
            }
        }
        out.push_back(st);
    }
    return out;
}

double strand_length(const Strand& st) {
    if (!st.has_bbox) return 0;
    const double dx = st.bbox_max.x - st.bbox_min.x;
    const double dy = st.bbox_max.y - st.bbox_min.y;
    const double dz = st.bbox_max.z - st.bbox_min.z;
    return std::max(dx, std::max(dy, dz));
}

bool material_same_params(const Material& a, const Material& b) {
    auto near = [](double x, double y) { return std::fabs(x - y) < 1e-6; };
    return near(a.albedo.x, b.albedo.x) && near(a.albedo.y, b.albedo.y) &&
           near(a.albedo.z, b.albedo.z) &&
           a.albedo_space == b.albedo_space &&
           near(a.roughness, b.roughness) &&
           near(a.metallic, b.metallic) && near(a.emission, b.emission) &&
           near(a.opacity, b.opacity) && a.alpha_mode == b.alpha_mode &&
           near(a.alpha_cutoff, b.alpha_cutoff) &&
           a.double_sided == b.double_sided &&
           a.tex_base_color == b.tex_base_color &&
           a.tex_metallic_roughness == b.tex_metallic_roughness &&
           a.tex_normal == b.tex_normal &&
           a.tex_occlusion == b.tex_occlusion &&
           a.tex_emissive == b.tex_emissive;
}

const char* alpha_mode_name(Material::AlphaMode m) {
    switch (m) {
        case Material::AlphaMode::Mask: return "mask";
        case Material::AlphaMode::Blend: return "blend";
        default: return "opaque";
    }
}

int most_used_material(const std::vector<Strand>& v) {
    std::map<int, int> counts;
    for (const Strand& st : v)
        if (st.material >= 0) counts[st.material]++;
    int best = -1, best_n = 0;
    for (const auto& kv : counts)
        if (kv.second > best_n) { best_n = kv.second; best = kv.first; }
    return best;
}

}  // namespace

GroomResult strand_census_report_op(Scene& s, const json& op) {
    const std::string prefix = strand_prefix(op);
    if (prefix.empty())
        return fail("strand_census_report: 'prefix' must not be empty");
    const auto v = strands_of(s, prefix);
    std::set<int> meshes, materials;
    long tris = 0, verts = 0;
    int no_material = 0, parented = 0;
    std::vector<double> lengths;
    bool first = true;
    Vec3 umin{0, 0, 0}, umax{0, 0, 0};
    for (const Strand& st : v) {
        if (st.mesh >= 0) meshes.insert(st.mesh);
        if (st.material >= 0) materials.insert(st.material);
        else ++no_material;
        if (st.parent >= 0) ++parented;
        tris += st.triangles;
        verts += st.vertices;
        lengths.push_back(strand_length(st));
        if (st.has_bbox) {
            if (first) { umin = st.bbox_min; umax = st.bbox_max; first = false; }
            umin.x = std::min(umin.x, st.bbox_min.x);
            umin.y = std::min(umin.y, st.bbox_min.y);
            umin.z = std::min(umin.z, st.bbox_min.z);
            umax.x = std::max(umax.x, st.bbox_max.x);
            umax.y = std::max(umax.y, st.bbox_max.y);
            umax.z = std::max(umax.z, st.bbox_max.z);
        }
    }
    double mean = 0, mn = 0, mx = 0, sd = 0;
    if (!lengths.empty()) {
        for (double L : lengths) mean += L;
        mean /= lengths.size();
        mn = *std::min_element(lengths.begin(), lengths.end());
        mx = *std::max_element(lengths.begin(), lengths.end());
        double var = 0;
        for (double L : lengths) var += (L - mean) * (L - mean);
        sd = std::sqrt(var / lengths.size());
    }
    return okm(std::to_string(v.size()) + " strand nodes with prefix '" +
                  prefix + "'",
              {{"prefix", prefix},
               {"strand_count", int(v.size())},
               {"distinct_meshes", int(meshes.size())},
               {"distinct_materials", int(materials.size())},
               {"strands_without_material", no_material},
               {"parented_strands", parented},
               {"total_triangles", tris},
               {"total_vertices", verts},
               {"length_mean", mean}, {"length_min", mn},
               {"length_max", mx},
               {"length_cv", mean > 0 ? sd / mean : 0.0},
               {"union_bbox_min", {umin.x, umin.y, umin.z}},
               {"union_bbox_max", {umax.x, umax.y, umax.z}},
               {"draw_call_proxy", int(v.size())},
               {"model",
                "strand = mesh node whose name starts with prefix; "
                "length is the longest world bbox dimension (stated "
                "proxy); draw_call_proxy = strand node count"}});
}

GroomResult strand_material_audit_op(Scene& s, const json& op) {
    const std::string prefix = strand_prefix(op);
    if (prefix.empty())
        return fail("strand_material_audit: 'prefix' must not be empty");
    const auto v = strands_of(s, prefix);
    if (v.empty())
        return fail("strand_material_audit: no strand nodes with "
                    "prefix '" + prefix + "'");
    std::map<int, int> use;
    int no_material = 0;
    for (const Strand& st : v) {
        if (st.material >= 0 &&
            st.material < int(s.materials.size()))
            use[st.material]++;
        else
            ++no_material;
    }
    // Identical-parameter duplicate groups among used materials.
    std::vector<std::vector<int>> groups;
    for (const auto& kv : use) {
        bool placed = false;
        for (auto& g : groups)
            if (material_same_params(s.materials[size_t(kv.first)],
                                     s.materials[size_t(g[0])])) {
                g.push_back(kv.first);
                placed = true;
                break;
            }
        if (!placed) groups.push_back({kv.first});
    }
    json dup_groups = json::array();
    int reclaimable = 0;
    for (const auto& g : groups)
        if (g.size() > 1) {
            reclaimable += int(g.size()) - 1;
            json names = json::array();
            for (int mi : g) names.push_back(s.materials[size_t(mi)].name);
            dup_groups.push_back(
                {{"materials", names}, {"count", int(g.size())}});
        }
    int alpha_ready = 0, opaque = 0, single_sided = 0, no_tex = 0;
    for (const auto& kv : use) {
        const Material& m = s.materials[size_t(kv.first)];
        const bool alpha = m.alpha_mode != Material::AlphaMode::Opaque;
        if (alpha && m.double_sided && m.tex_base_color >= 0)
            ++alpha_ready;
        if (!alpha) ++opaque;
        if (!m.double_sided) ++single_sided;
        if (m.tex_base_color < 0) ++no_tex;
    }
    json issues = json::array();
    if (reclaimable > 0) issues.push_back("duplicate_material_params");
    if (int(use.size()) > 1) issues.push_back("material_per_strand");
    if (no_material > 0) issues.push_back("strands_without_material");
    if (opaque > 0) issues.push_back("opaque_strand_materials");
    return okm(std::to_string(use.size()) + " materials over " +
                  std::to_string(v.size()) + " strands",
              {{"prefix", prefix},
               {"strand_count", int(v.size())},
               {"distinct_materials", int(use.size())},
               {"duplicate_groups", dup_groups},
               {"reclaimable_materials", reclaimable},
               {"strands_without_material", no_material},
               {"alpha_ready_materials", alpha_ready},
               {"opaque_materials", opaque},
               {"single_sided_materials", single_sided},
               {"materials_without_base_texture", no_tex},
               {"issues", issues},
               {"healthy", issues.empty()},
               {"model",
                "duplicate = identical stored parameters (albedo, "
                "roughness, metallic, emission, opacity, alpha "
                "mode/cutoff, double-sided, texture slots) within "
                "1e-6; alpha-ready = mask/blend + double-sided + "
                "base-colour texture"}});
}

GroomResult strand_material_share_solve_op(Scene& s, const json& op) {
    const std::string prefix = strand_prefix(op);
    const std::string wanted = str(op, "material", "");
    if (prefix.empty())
        return fail("strand_material_share_solve: 'prefix' must not "
                    "be empty");
    const auto v = strands_of(s, prefix);
    if (v.empty())
        return fail("strand_material_share_solve: no strand nodes "
                    "with prefix '" + prefix + "'");
    int target = -1;
    if (!wanted.empty()) {
        for (size_t i = 0; i < s.materials.size(); ++i)
            if (s.materials[i].name == wanted) target = int(i);
        if (target < 0)
            return fail("strand_material_share_solve: no material "
                        "named '" + wanted + "'");
    } else {
        target = most_used_material(v);
        if (target < 0)
            return fail("strand_material_share_solve: no strand has a "
                        "material to share; name one with 'material'");
    }
    std::set<int> before_mats;
    int changed = 0;
    for (const Strand& st : v) {
        if (st.material >= 0) before_mats.insert(st.material);
        if (st.material != target) ++changed;
    }
    if (changed == 0)
        return fail("strand_material_share_solve: all " +
                    std::to_string(v.size()) +
                    " strands already share material '" +
                    s.materials[size_t(target)].name + "'");
    for (const Strand& st : v)
        s.nodes[size_t(st.node)].material = target;
    return okm(std::to_string(changed) + " strands reassigned to '" +
                  s.materials[size_t(target)].name + "'",
              {{"prefix", prefix},
               {"material", s.materials[size_t(target)].name},
               {"strand_count", int(v.size())},
               {"strands_changed", changed},
               {"distinct_materials_before", int(before_mats.size())},
               {"distinct_materials_after", 1},
               {"note",
                "orphaned materials are left in the scene (named "
                "by strand_material_audit), not deleted"}});
}

GroomResult hair_card_readiness_report_op(Scene& s, const json& op) {
    const std::string prefix = strand_prefix(op);
    if (prefix.empty())
        return fail("hair_card_readiness_report: 'prefix' must not "
                    "be empty");
    const auto v = strands_of(s, prefix);
    if (v.empty())
        return fail("hair_card_readiness_report: no strand nodes "
                    "with prefix '" + prefix + "'");
    int ready = 0;
    std::map<std::string, int> blockers;
    json cards = json::array();
    for (const Strand& st : v) {
        double dims[3] = {0, 0, 0};
        if (st.has_bbox) {
            dims[0] = st.bbox_max.x - st.bbox_min.x;
            dims[1] = st.bbox_max.y - st.bbox_min.y;
            dims[2] = st.bbox_max.z - st.bbox_min.z;
        }
        std::sort(dims, dims + 3);
        const double thinness = dims[2] > 0 ? dims[0] / dims[2] : 1.0;
        const double aspect = dims[1] > 0 ? dims[2] / dims[1] : 0.0;
        const Material* m =
            st.material >= 0 && st.material < int(s.materials.size())
                ? &s.materials[size_t(st.material)]
                : nullptr;
        json mine = json::array();
        if (!st.has_uv) mine.push_back("no_uv");
        if (!m) mine.push_back("no_material");
        else {
            if (m->alpha_mode == Material::AlphaMode::Opaque)
                mine.push_back("opaque_alpha_mode");
            if (!m->double_sided) mine.push_back("single_sided");
            if (m->tex_base_color < 0)
                mine.push_back("no_base_texture");
        }
        if (thinness >= 0.25) mine.push_back("not_card_thin");
        for (const auto& b : mine) blockers[b.get<std::string>()]++;
        const bool is_ready = mine.empty();
        if (is_ready) ++ready;
        if (cards.size() < 50)
            cards.push_back(
                {{"strand", st.name}, {"triangles", st.triangles},
                 {"has_uv", st.has_uv}, {"thinness", thinness},
                 {"aspect", aspect},
                 {"alpha_mode",
                  m ? alpha_mode_name(m->alpha_mode) : "none"},
                 {"double_sided", m ? m->double_sided : false},
                 {"ready", is_ready}, {"blockers", mine}});
    }
    json blocker_json = json::object();
    for (const auto& kv : blockers) blocker_json[kv.first] = kv.second;
    return okm(std::to_string(ready) + "/" + std::to_string(v.size()) +
                  " strands are alpha-card ready",
              {{"prefix", prefix},
               {"strand_count", int(v.size())},
               {"ready_count", ready},
               {"ready_fraction",
                v.empty() ? 0.0 : double(ready) / v.size()},
               {"blockers", blocker_json},
               {"cards_sample", cards},
               {"model",
                "ready = has UVs + alpha mask/blend + double-sided "
                "+ base-colour texture + world bbox thinness "
                "(smallest/largest dimension) < 0.25; criteria "
                "stated, blockers counted per strand"}});
}

GroomResult hair_card_material_solve_op(Scene& s, const json& op) {
    const std::string prefix = strand_prefix(op);
    const std::string name = str(op, "material", "HairCard");
    const double cutoff = num(op, "alpha_cutoff", 0.5);
    if (prefix.empty() || name.empty())
        return fail("hair_card_material_solve: 'prefix' and "
                    "'material' must not be empty");
    if (!(cutoff > 0) || cutoff >= 1)
        return fail("hair_card_material_solve: 'alpha_cutoff' must "
                    "be in (0, 1)");
    const auto v = strands_of(s, prefix);
    if (v.empty())
        return fail("hair_card_material_solve: no strand nodes with "
                    "prefix '" + prefix + "'");
    int target = -1;
    for (size_t i = 0; i < s.materials.size(); ++i)
        if (s.materials[i].name == name) target = int(i);
    const int source = most_used_material(v);
    bool created = false;
    if (target < 0) {
        Material m;
        if (source >= 0) m = s.materials[size_t(source)];
        m.name = name;
        s.materials.push_back(m);
        target = int(s.materials.size()) - 1;
        created = true;
    }
    Material& m = s.materials[size_t(target)];
    const std::string alpha_before = alpha_mode_name(m.alpha_mode);
    const bool ds_before = m.double_sided;
    m.alpha_mode = Material::AlphaMode::Mask;
    m.alpha_cutoff = float(cutoff);
    m.double_sided = true;
    int changed = 0;
    std::set<int> before_mats;
    for (const Strand& st : v) {
        if (st.material >= 0) before_mats.insert(st.material);
        if (st.material != target) ++changed;
        s.nodes[size_t(st.node)].material = target;
    }
    json remaining = json::array();
    if (m.tex_base_color < 0)
        remaining.push_back(
            "no_base_texture: alpha mask has no texture to cut "
            "against; assign one with set_texture");
    return okm("hair-card material '" + name + "' on " +
                  std::to_string(v.size()) + " strands",
              {{"prefix", prefix}, {"material", name},
               {"created", created},
               {"strand_count", int(v.size())},
               {"strands_changed", changed},
               {"distinct_materials_before", int(before_mats.size())},
               {"distinct_materials_after", 1},
               {"alpha_mode_before", alpha_before},
               {"alpha_mode_after", "mask"},
               {"alpha_cutoff", cutoff},
               {"double_sided_before", ds_before},
               {"double_sided_after", true},
               {"base_texture_slot", m.tex_base_color},
               {"remaining_blockers", remaining},
               {"model",
                "shared material copied from the most-used strand "
                "material when created (colour/roughness/texture "
                "slots preserved), then alpha mask + cutoff + "
                "double-sided set; no texture is invented"}});
}

GroomResult strand_density_report_op(Scene& s, const json& op) {
    const std::string prefix = strand_prefix(op);
    if (prefix.empty())
        return fail("strand_density_report: 'prefix' must not be empty");
    const auto v = strands_of(s, prefix);
    if (v.size() < 2)
        return fail("strand_density_report: need at least 2 strand "
                    "nodes with prefix '" + prefix + "', found " +
                    std::to_string(v.size()));
    if (v.size() > 5000)
        return fail("strand_density_report: " +
                    std::to_string(v.size()) +
                    " strands exceeds the 5000 nearest-neighbour cap");
    // Roots: world bbox centre-xz at bbox top is a stated proxy;
    // node world translation is the anchor the author placed.
    std::vector<Vec3> roots;
    bool first = true;
    Vec3 umin{0, 0, 0}, umax{0, 0, 0};
    for (const Strand& st : v) {
        const Mat4 world = s.world_matrix(st.node);
        roots.push_back({world.at(0, 3), world.at(1, 3), world.at(2, 3)});
        if (st.has_bbox) {
            if (first) { umin = st.bbox_min; umax = st.bbox_max; first = false; }
            umin.x = std::min(umin.x, st.bbox_min.x);
            umin.z = std::min(umin.z, st.bbox_min.z);
            umax.x = std::max(umax.x, st.bbox_max.x);
            umax.z = std::max(umax.z, st.bbox_max.z);
        }
    }
    std::vector<double> nn;
    for (size_t i = 0; i < roots.size(); ++i) {
        double best = 1e30;
        for (size_t k = 0; k < roots.size(); ++k) {
            if (k == i) continue;
            const double d = length(roots[i] - roots[k]);
            best = std::min(best, d);
        }
        nn.push_back(best);
    }
    double mean = 0;
    for (double d : nn) mean += d;
    mean /= nn.size();
    double var = 0;
    for (double d : nn) var += (d - mean) * (d - mean);
    const double sd = std::sqrt(var / nn.size());
    json isolated = json::array();
    int coincident = 0;
    for (size_t i = 0; i < nn.size(); ++i) {
        if (nn[i] < 1e-9) ++coincident;
        if (mean > 0 && nn[i] > 2 * mean && isolated.size() < 20)
            isolated.push_back({{"strand", v[i].name},
                                {"nearest_neighbour", nn[i]}});
    }
    const double footprint =
        double(umax.x - umin.x) * double(umax.z - umin.z);
    return okm(std::to_string(v.size()) + " strands, mean root spacing " +
                  std::to_string(mean),
              {{"prefix", prefix},
               {"strand_count", int(v.size())},
               {"footprint_area_xz", footprint},
               {"strands_per_unit_area",
                footprint > 0 ? double(v.size()) / footprint : 0.0},
               {"nearest_neighbour_mean", mean},
               {"nearest_neighbour_min",
                *std::min_element(nn.begin(), nn.end())},
               {"nearest_neighbour_max",
                *std::max_element(nn.begin(), nn.end())},
               {"spacing_cv", mean > 0 ? sd / mean : 0.0},
               {"coincident_roots", coincident},
               {"isolated_strands", isolated},
               {"model",
                "root = node world translation (author anchor, "
                "stated proxy); density over the union bbox xz "
                "footprint; isolated = nearest neighbour > 2x "
                "mean spacing"}});
}

GroomResult strand_detach_solve_op(Scene& s, const json& op) {
    const std::string prefix = strand_prefix(op);
    const double tol = num(op, "tolerance", 1e-4);
    if (prefix.empty())
        return fail("strand_detach_solve: 'prefix' must not be empty");
    if (!(tol > 0))
        return fail("strand_detach_solve: 'tolerance' must be > 0");
    const auto v = strands_of(s, prefix);
    if (v.empty())
        return fail("strand_detach_solve: no strand nodes with "
                    "prefix '" + prefix + "'");
    struct Plan {
        int node;
        Vec3 t, rot, scale;
        double residual;
    };
    std::vector<Plan> plans;
    int already_free = 0;
    double max_residual = 0;
    for (const Strand& st : v) {
        if (st.parent < 0) { ++already_free; continue; }
        const Mat4 world = s.world_matrix(st.node);
        Vec3 t{world.at(0, 3), world.at(1, 3), world.at(2, 3)};
        Vec3 cols[3] = {mat_column(world, 0), mat_column(world, 1),
                        mat_column(world, 2)};
        Vec3 scale{length(cols[0]), length(cols[1]), length(cols[2])};
        if (scale.x < 1e-12f || scale.y < 1e-12f || scale.z < 1e-12f)
            return fail("strand_detach_solve: strand '" + st.name +
                        "' has a degenerate world scale; nothing "
                        "detached");
        Mat4 rot_m = Mat4::identity();
        const float sc[3] = {scale.x, scale.y, scale.z};
        for (int c = 0; c < 3; ++c)
            for (int r = 0; r < 3; ++r)
                rot_m.at(r, c) = world.at(r, c) / sc[c];
        // Negative determinant (mirror) folds into x scale.
        const double det =
            double(rot_m.at(0, 0)) *
                (double(rot_m.at(1, 1)) * rot_m.at(2, 2) -
                 double(rot_m.at(1, 2)) * rot_m.at(2, 1)) -
            double(rot_m.at(0, 1)) *
                (double(rot_m.at(1, 0)) * rot_m.at(2, 2) -
                 double(rot_m.at(1, 2)) * rot_m.at(2, 0)) +
            double(rot_m.at(0, 2)) *
                (double(rot_m.at(1, 0)) * rot_m.at(2, 1) -
                 double(rot_m.at(1, 1)) * rot_m.at(2, 0));
        if (det < 0) {
            scale.x = -scale.x;
            for (int r = 0; r < 3; ++r)
                rot_m.at(r, 0) = -rot_m.at(r, 0);
        }
        const Vec3 rot = mat_to_euler_xyz(rot_m);
        const Mat4 rebuilt = trs(t, rot, scale);
        double residual = 0;
        for (int c = 0; c < 4; ++c)
            for (int r = 0; r < 4; ++r)
                residual = std::max(
                    residual,
                    double(std::fabs(rebuilt.at(r, c) - world.at(r, c))));
        if (residual > tol)
            return fail("strand_detach_solve: strand '" + st.name +
                        "' world matrix has shear (residual " +
                        std::to_string(residual) + " > tolerance " +
                        std::to_string(tol) +
                        "); nothing detached");
        max_residual = std::max(max_residual, residual);
        plans.push_back({st.node, t, rot, scale, residual});
    }
    if (plans.empty())
        return fail("strand_detach_solve: all " +
                    std::to_string(v.size()) +
                    " strands are already unparented");
    for (const Plan& p : plans) {
        Node& n = s.nodes[size_t(p.node)];
        n.parent = -1;
        n.translation = p.t;
        n.rotation_deg = p.rot;
        n.scale = p.scale;
    }
    return okm(std::to_string(plans.size()) +
                  " strands detached, world preserved",
              {{"prefix", prefix},
               {"strand_count", int(v.size())},
               {"detached", int(plans.size())},
               {"already_unparented", already_free},
               {"max_residual", max_residual},
               {"tolerance", tol},
               {"model",
                "batch disconnect from emitter parents: world "
                "matrix decomposed to TRS per strand, all-or-"
                "nothing — any shear residual over tolerance "
                "refuses the whole batch before mutating"}});
}


// ------------------------------------------------------------------
// v9 slice 1 — hair cards: generation + alpha rendering.
//
// v8 slice 11 judged card readiness and solved the shared alpha-mask
// material, but nothing generated card geometry and the preview
// rasteriser never sampled texture alpha, so a card could not be
// made or proven. This slice closes that: declared guide strands
// become flat tapered strips in ONE mesh node (card count is a
// measured property of the mesh, not a node count — the 350-node
// cost from the Dec 16 sculptor findings is not recreated), UVs run
// u across the card and v root(0) -> tip(1) along the strand, and
// the software renderer now discards mask fragments below cutoff
// and composites blend fragments, so transparent gaps are real
// pixels the verify op can count.
//
// Stated limits: cards are flat strips facing a declared direction
// (no billboarding, no per-strand shadow); alpha sorting for blend
// materials is scene order, mask cards are sorting-free by discard;
// the path tracer still shades card colour without alpha discard,
// so render verification stands on the software preview renderer,
// named in every result.

namespace {

struct CardTri {
    Vec3 p[3];
    Vec2 uv[3];
    bool has_uv = false;
    int material = -1;
    double area = 0;
};

std::vector<CardTri> card_triangles(Scene& s,
                                    const std::vector<Strand>& v) {
    std::vector<CardTri> out;
    for (const Strand& st : v) {
        if (st.mesh < 0 || st.mesh >= int(s.meshes.size())) continue;
        Mesh mesh = s.meshes[size_t(st.mesh)];
        mesh_sync_render(mesh);
        const Mat4 world = s.world_matrix(st.node);
        for (size_t i = 0; i + 2 < mesh.indices.size(); i += 3) {
            CardTri t;
            t.material = st.material;
            for (int k = 0; k < 3; ++k) {
                const Vertex& vtx = mesh.vertices[mesh.indices[i + k]];
                t.p[k] = transform_point(world, vtx.p);
                t.uv[k] = vtx.uv;
            }
            t.has_uv = mesh.has_uv;
            t.area = 0.5 * length(cross(t.p[1] - t.p[0],
                                        t.p[2] - t.p[0]));
            out.push_back(t);
        }
    }
    return out;
}

bool parse_vec3(const json& j, Vec3& out) {
    if (!j.is_array() || j.size() != 3) return false;
    for (int k = 0; k < 3; ++k)
        if (!j[k].is_number()) return false;
    out = {j[0].get<float>(), j[1].get<float>(), j[2].get<float>()};
    return std::isfinite(out.x) && std::isfinite(out.y) &&
           std::isfinite(out.z);
}

}  // namespace

GroomResult hair_card_generate_solve_op(Scene& s, const json& op) {
    const std::string name = str(op, "name", "HairCards");
    const std::string mat_name = str(op, "material", "HairCard");
    const double width = num(op, "width", 0.05);
    const double taper = num(op, "taper", 0.35);
    const double cutoff = num(op, "alpha_cutoff", 0.5);
    Vec3 facing{0, 0, 1};
    if (op.contains("facing") && !parse_vec3(op["facing"], facing))
        return fail("hair_card_generate_solve: 'facing' must be "
                    "[x, y, z] of finite numbers");
    if (name.empty() || mat_name.empty())
        return fail("hair_card_generate_solve: 'name' and 'material' "
                    "must not be empty");
    if (!(width > 0) || !std::isfinite(width))
        return fail("hair_card_generate_solve: 'width' must be > 0");
    if (!(taper >= 0) || taper > 1)
        return fail("hair_card_generate_solve: 'taper' must be in "
                    "[0, 1] (tip width as a fraction of root width)");
    if (!(cutoff > 0) || cutoff >= 1)
        return fail("hair_card_generate_solve: 'alpha_cutoff' must "
                    "be in (0, 1)");
    if (length(facing) < 1e-9f)
        return fail("hair_card_generate_solve: 'facing' must not be "
                    "the zero vector");
    facing = normalize(facing);
    if (s.find_node(name) >= 0)
        return fail("hair_card_generate_solve: node '" + name +
                    "' already exists (remove it first; generation "
                    "never overwrites)");
    if (!op.contains("guides") || !op["guides"].is_array() ||
        op["guides"].empty())
        return fail("hair_card_generate_solve: 'guides' must be a "
                    "non-empty array of guide strands, each an array "
                    "of [x, y, z] points root to tip (declared "
                    "guides arrive via JSON; the DSL verb names the "
                    "card node)");
    // Parse + validate every guide before mutating anything.
    struct Guide {
        std::vector<Vec3> pts;
        double width = 0;
        double length = 0;
    };
    std::vector<Guide> guides;
    for (size_t gi = 0; gi < op["guides"].size(); ++gi) {
        const json& gj = op["guides"][gi];
        const json* pts = &gj;
        double gw = width;
        if (gj.is_object()) {
            if (!gj.contains("points"))
                return fail("hair_card_generate_solve: guide " +
                            std::to_string(gi) +
                            " object has no 'points' array");
            pts = &gj["points"];
            gw = num(gj, "width", width);
            if (!(gw > 0) || !std::isfinite(gw))
                return fail("hair_card_generate_solve: guide " +
                            std::to_string(gi) +
                            " 'width' must be > 0");
        }
        if (!pts->is_array() || pts->size() < 2)
            return fail("hair_card_generate_solve: guide " +
                        std::to_string(gi) +
                        " needs at least 2 points (root and tip)");
        Guide g;
        g.width = gw;
        for (size_t pi = 0; pi < pts->size(); ++pi) {
            Vec3 p;
            if (!parse_vec3((*pts)[pi], p))
                return fail("hair_card_generate_solve: guide " +
                            std::to_string(gi) + " point " +
                            std::to_string(pi) +
                            " must be [x, y, z] of finite numbers");
            if (!g.pts.empty() && length(p - g.pts.back()) < 1e-9f)
                return fail("hair_card_generate_solve: guide " +
                            std::to_string(gi) + " point " +
                            std::to_string(pi) +
                            " duplicates the previous point "
                            "(zero-length segment)");
            if (!g.pts.empty())
                g.length += length(p - g.pts.back());
            g.pts.push_back(p);
        }
        guides.push_back(std::move(g));
    }
    // Material: reuse/create the shared alpha-mask card material,
    // exactly the hair_card_material_solve contract. No texture is
    // invented; a missing base texture stays a named blocker.
    int target = -1;
    for (size_t i = 0; i < s.materials.size(); ++i)
        if (s.materials[i].name == mat_name) target = int(i);
    const bool created = target < 0;
    if (created) {
        Material m;
        m.name = mat_name;
        s.materials.push_back(m);
        target = int(s.materials.size()) - 1;
    }
    Material& mat = s.materials[size_t(target)];
    const std::string alpha_before = alpha_mode_name(mat.alpha_mode);
    mat.alpha_mode = Material::AlphaMode::Mask;
    mat.alpha_cutoff = float(cutoff);
    mat.double_sided = true;
    const int base_tex = mat.tex_base_color;

    Mesh mesh;
    mesh.name = name;
    double total_area = 0, total_length = 0;
    long segments = 0;
    int facing_fallbacks = 0;
    for (const Guide& g : guides) {
        total_length += g.length;
        const uint32_t base = uint32_t(mesh.positions.size());
        double arc = 0;
        for (size_t i = 0; i < g.pts.size(); ++i) {
            if (i > 0) arc += length(g.pts[i] - g.pts[i - 1]);
            const double t = g.length > 0 ? arc / g.length : 0;
            const double w_i = g.width * (1.0 - (1.0 - taper) * t);
            Vec3 tangent;
            if (i == 0)
                tangent = g.pts[1] - g.pts[0];
            else if (i + 1 == g.pts.size())
                tangent = g.pts[i] - g.pts[i - 1];
            else
                tangent = g.pts[i + 1] - g.pts[i - 1];
            tangent = normalize(tangent);
            Vec3 side = cross(tangent, facing);
            if (length(side) < 1e-6f) {
                // Guide runs parallel to facing: pick the world axis
                // least aligned with the tangent, counted, not hidden.
                ++facing_fallbacks;
                const Vec3 axes[3] = {{1, 0, 0}, {0, 1, 0}, {0, 0, 1}};
                int best = 0;
                for (int a = 1; a < 3; ++a)
                    if (std::fabs(dot(tangent, axes[a])) <
                        std::fabs(dot(tangent, axes[best])))
                        best = a;
                side = cross(tangent, axes[best]);
            }
            side = normalize(side) * float(w_i * 0.5);
            mesh.positions.push_back(g.pts[i] - side);
            mesh.positions.push_back(g.pts[i] + side);
        }
        for (size_t i = 0; i + 1 < g.pts.size(); ++i) {
            const uint32_t l0 = base + uint32_t(2 * i);
            const uint32_t r0 = l0 + 1, l1 = l0 + 2, r1 = l0 + 3;
            Face face;
            face.v = {l0, r0, r1, l1};
            mesh.faces.push_back(face);
            ++segments;
            const Vec3& a = mesh.positions[l0];
            const Vec3& b = mesh.positions[r0];
            const Vec3& c = mesh.positions[r1];
            const Vec3& d = mesh.positions[l1];
            total_area += 0.5 * length(cross(b - a, c - a)) +
                          0.5 * length(cross(c - a, d - a));
        }
        // Corner UVs in fan order per quad: (l0,r0,r1), (l0,r1,l1).
        // u across the card, v root(0) -> tip(1) by arc length.
        arc = 0;
        std::vector<double> vs;
        for (size_t i = 0; i < g.pts.size(); ++i) {
            if (i > 0) arc += length(g.pts[i] - g.pts[i - 1]);
            vs.push_back(g.length > 0 ? arc / g.length : 0);
        }
        for (size_t i = 0; i + 1 < g.pts.size(); ++i) {
            const float v0 = float(vs[i]), v1 = float(vs[i + 1]);
            const Vec2 corners[6] = {{0, v0}, {1, v0}, {1, v1},
                                     {0, v0}, {1, v1}, {0, v1}};
            for (const Vec2& uv : corners) {
                CornerAttr ca;
                ca.uv = uv;
                ca.has_uv = true;
                ca.has_normal = false;  // computed from the strip
                mesh.corner_attr.push_back(ca);
            }
        }
    }
    mesh.has_uv = true;
    mesh_sync_render(mesh);
    s.meshes.push_back(std::move(mesh));
    Node node;
    node.name = name;
    node.type = NodeType::Mesh;
    node.mesh = int(s.meshes.size()) - 1;
    node.material = target;
    s.add_node(node);
    json remaining = json::array();
    if (base_tex < 0)
        remaining.push_back(
            "no_base_texture: alpha mask has no texture to cut "
            "against; assign one with set_texture");
    const double mean_len =
        guides.empty() ? 0 : total_length / guides.size();
    return okm(std::to_string(guides.size()) + " hair cards generated "
                  "as '" + name + "'",
              {{"name", name},
               {"card_count", int(guides.size())},
               {"segment_count", segments},
               {"triangle_count", segments * 2},
               {"vertex_count", int(s.meshes.back().positions.size())},
               {"node_count", 1},
               {"total_area", total_area},
               {"mean_card_area",
                guides.empty() ? 0.0 : total_area / guides.size()},
               {"guide_length_total", total_length},
               {"guide_length_mean", mean_len},
               {"root_width", width},
               {"tip_width", width * taper},
               {"taper", taper},
               {"facing", {facing.x, facing.y, facing.z}},
               {"facing_fallback_stations", facing_fallbacks},
               {"material", mat_name},
               {"material_created", created},
               {"alpha_mode_before", alpha_before},
               {"alpha_mode_after", "mask"},
               {"alpha_cutoff", cutoff},
               {"double_sided_after", true},
               {"base_texture_slot", base_tex},
               {"remaining_blockers", remaining},
               {"model",
                "one flat tapered strip per declared guide in a "
                "single mesh node; width interpolates root->tip by "
                "arc length (tip = width*taper), side direction is "
                "tangent x facing (least-aligned axis fallback "
                "counted), UV u across / v root(0)->tip(1); area "
                "is the summed triangle area; cards are flat, no "
                "billboarding, no per-strand shadow"}});
}

GroomResult hair_card_uv_report_op(Scene& s, const json& op) {
    const std::string prefix = strand_prefix(op);
    if (prefix.empty())
        return fail("hair_card_uv_report: 'prefix' must not be empty");
    const auto v = strands_of(s, prefix);
    if (v.empty())
        return fail("hair_card_uv_report: no card nodes with prefix '" +
                    prefix + "'");
    const auto tris = card_triangles(s, v);
    if (tris.empty())
        return fail("hair_card_uv_report: card nodes with prefix '" +
                    prefix + "' have no triangles");
    long with_uv = 0, degenerate_uv = 0, flipped_uv = 0;
    double u_min = 1e30, u_max = -1e30, v_min = 1e30, v_max = -1e30;
    double uv_area = 0, flow_weight = 0, flow_sum = 0;
    double flow_min = 1.0;
    // Seam phase: corners sharing a world position but carrying
    // different UVs are a seam; the largest jump is the phase error
    // a repeating strand texture would show there.
    std::map<std::array<long long, 3>, std::vector<Vec2>> by_pos;
    for (const CardTri& t : tris) {
        if (!t.has_uv) continue;
        ++with_uv;
        for (int k = 0; k < 3; ++k) {
            u_min = std::min(u_min, double(t.uv[k].x));
            u_max = std::max(u_max, double(t.uv[k].x));
            v_min = std::min(v_min, double(t.uv[k].y));
            v_max = std::max(v_max, double(t.uv[k].y));
            const std::array<long long, 3> key = {
                llround(t.p[k].x * 1e6), llround(t.p[k].y * 1e6),
                llround(t.p[k].z * 1e6)};
            by_pos[key].push_back(t.uv[k]);
        }
        const double signed_uv =
            0.5 * ((t.uv[1].x - t.uv[0].x) * (t.uv[2].y - t.uv[0].y) -
                   (t.uv[2].x - t.uv[0].x) * (t.uv[1].y - t.uv[0].y));
        uv_area += std::fabs(signed_uv);
        if (std::fabs(signed_uv) < 1e-12) ++degenerate_uv;
        else if (signed_uv < 0) ++flipped_uv;
        // Strand-direction flow: gradient of v over the triangle
        // plane should run along the triangle's longest edge (the
        // strand direction on a card strip). |cos| near 1 = v flows
        // root->tip; near 0 = UVs rotated across the strand.
        if (t.area > 1e-12) {
            const Vec3 n = normalize(cross(t.p[1] - t.p[0],
                                           t.p[2] - t.p[0]));
            const double denom = 2.0 * t.area;
            const Vec3 grad_v =
                (cross(n, t.p[2] - t.p[1]) * t.uv[0].y +
                 cross(n, t.p[0] - t.p[2]) * t.uv[1].y +
                 cross(n, t.p[1] - t.p[0]) * t.uv[2].y) *
                float(1.0 / denom);
            if (length(grad_v) > 1e-9f) {
                Vec3 longest = t.p[1] - t.p[0];
                if (length(t.p[2] - t.p[1]) > length(longest))
                    longest = t.p[2] - t.p[1];
                if (length(t.p[0] - t.p[2]) > length(longest))
                    longest = t.p[0] - t.p[2];
                const double align = std::fabs(
                    dot(normalize(grad_v), normalize(longest)));
                flow_sum += align * t.area;
                flow_weight += t.area;
                flow_min = std::min(flow_min, align);
            }
        }
    }
    if (with_uv == 0)
        return fail("hair_card_uv_report: card nodes with prefix '" +
                    prefix + "' have no UVs (generate cards or run "
                    "uv_unwrap first)");
    long seam_positions = 0;
    double max_jump = 0;
    for (const auto& kv : by_pos) {
        bool seam = false;
        for (size_t i = 0; i < kv.second.size(); ++i)
            for (size_t k = i + 1; k < kv.second.size(); ++k) {
                const double jump = length(Vec3{
                    kv.second[i].x - kv.second[k].x,
                    kv.second[i].y - kv.second[k].y, 0});
                if (jump > 1e-6) seam = true;
                max_jump = std::max(max_jump, jump);
            }
        if (seam) ++seam_positions;
    }
    const double flow = flow_weight > 0 ? flow_sum / flow_weight : 0;
    json issues = json::array();
    if (with_uv < long(tris.size())) issues.push_back("triangles_without_uv");
    if (degenerate_uv > 0) issues.push_back("degenerate_uv_triangles");
    if (flipped_uv > 0) issues.push_back("flipped_uv_triangles");
    if (flow < 0.9) issues.push_back("v_not_along_strand");
    if (v_min > 0.01) issues.push_back("v_root_not_zero");
    if (v_max < 0.99) issues.push_back("v_tip_not_one");
    return okm("hair-card UVs on '" + prefix + "': v-flow alignment " +
                  std::to_string(flow),
              {{"prefix", prefix},
               {"card_nodes", int(v.size())},
               {"triangles", long(tris.size())},
               {"triangles_with_uv", with_uv},
               {"u_min", u_min}, {"u_max", u_max},
               {"v_min", v_min}, {"v_max", v_max},
               {"uv_area", uv_area},
               {"uv_area_fraction", uv_area},
               {"degenerate_uv_triangles", degenerate_uv},
               {"flipped_uv_triangles", flipped_uv},
               {"v_flow_alignment", flow},
               {"v_flow_alignment_min", flow_weight > 0 ? flow_min : 0.0},
               {"seam_positions", seam_positions},
               {"seam_max_uv_jump", max_jump},
               {"issues", issues},
               {"healthy", issues.empty()},
               {"model",
                "v-flow alignment is the area-weighted |cos| between "
                "the v gradient over each triangle and its longest "
                "edge (1 = v runs root->tip along the strand); "
                "seam = shared world position carrying differing "
                "UVs, jump is the largest UV distance there; "
                "uv_area_fraction is summed |UV triangle area| "
                "against the unit square"}});
}

GroomResult hair_card_render_verify_op(Scene& s, const json& op) {
    const std::string prefix = strand_prefix(op);
    const int w = int(num(op, "width", 256));
    const int h = int(num(op, "height", 256));
    const double tolerance = num(op, "tolerance", 0.05);
    if (prefix.empty())
        return fail("hair_card_render_verify: 'prefix' must not be "
                    "empty");
    if (w < 32 || w > 1024 || h < 32 || h > 1024)
        return fail("hair_card_render_verify: 'width'/'height' must "
                    "be in [32, 1024]");
    if (!(tolerance >= 0) || tolerance > 1)
        return fail("hair_card_render_verify: 'tolerance' must be "
                    "in [0, 1]");
    const auto v = strands_of(s, prefix);
    if (v.empty())
        return fail("hair_card_render_verify: no card nodes with "
                    "prefix '" + prefix + "'");
    // Every card material must be able to cut: alpha mask/blend with
    // a decodable base texture. Anything else is named, not assumed.
    std::set<int> mats;
    for (const Strand& st : v) {
        if (st.material < 0 ||
            st.material >= int(s.materials.size()))
            return fail("hair_card_render_verify: card '" + st.name +
                        "' has no material (run "
                        "hair_card_material_solve first)");
        mats.insert(st.material);
    }
    double declared_texel = 0;
    int declared_mats = 0;
    for (int mi : mats) {
        const Material& m = s.materials[size_t(mi)];
        if (m.alpha_mode == Material::AlphaMode::Opaque)
            return fail("hair_card_render_verify: material '" +
                        m.name + "' is opaque; alpha coverage cannot "
                        "be verified (run hair_card_material_solve)");
        if (m.tex_base_color < 0 ||
            m.tex_base_color >= int(s.textures.size()))
            return fail("hair_card_render_verify: material '" +
                        m.name + "' has no base-colour texture; the "
                        "alpha mask has nothing to cut against "
                        "(assign one with set_texture)");
        const Texture& tex = s.textures[size_t(m.tex_base_color)];
        int tw = 0, th = 0;
        std::vector<uint8_t> rgba;
        std::string err;
        if (tex.mime_type != "image/png" ||
            !decode_png_rgba(tex.bytes, tw, th, rgba, err))
            return fail("hair_card_render_verify: base texture '" +
                        tex.name + "' does not decode as PNG (" +
                        err + "); alpha cannot be sampled");
        long kept = 0;
        const long texels = long(tw) * th;
        for (long i = 0; i < texels; ++i) {
            const double a = rgba[size_t(i) * 4 + 3] / 255.0 *
                             m.opacity;
            if (m.alpha_mode == Material::AlphaMode::Mask
                    ? a >= m.alpha_cutoff
                    : a > 0)
                ++kept;
        }
        declared_texel += texels ? double(kept) / texels : 0;
        ++declared_mats;
    }
    if (declared_mats) declared_texel /= declared_mats;
    const double declared = num(op, "declared_coverage",
                                declared_texel);
    if (!(declared >= 0) || declared > 1)
        return fail("hair_card_render_verify: 'declared_coverage' "
                    "must be in [0, 1]");
    // Three isolated renders of the same scene: cards as authored,
    // cards forced opaque (the footprint alpha would fill), and
    // cards hidden (the backdrop). Kept/gap pixels are counted
    // against the backdrop, never assumed from the texture.
    auto isolated = [&](int mode) {
        Scene work = s;
        std::set<int> card_nodes;
        for (const Strand& st : v) card_nodes.insert(st.node);
        for (size_t i = 0; i < work.nodes.size(); ++i)
            if (work.nodes[i].type == NodeType::Mesh &&
                !card_nodes.count(int(i)))
                work.nodes[i].type = NodeType::Empty;
        if (mode == 1)
            for (int mi : mats)
                work.materials[size_t(mi)].alpha_mode =
                    Material::AlphaMode::Opaque;
        if (mode == 2)
            // Backdrop: cards stay in the scene (same bounds, same
            // auto-framed camera) but discard every fragment, so
            // the only pixel differences are the cards themselves.
            // Hiding the nodes instead would reframe the camera
            // and count grid/gradient shift as card coverage.
            for (int mi : mats) {
                work.materials[size_t(mi)].alpha_mode =
                    Material::AlphaMode::Mask;
                work.materials[size_t(mi)].opacity = 0.0f;
            }
        return render_preview(work, w, h, 1);
    };
    const Preview authored = isolated(0);
    const Preview opaque = isolated(1);
    const Preview backdrop = isolated(2);
    auto differs = [](const Preview& a, const Preview& b, size_t i) {
        for (int c = 0; c < 3; ++c)
            if (std::abs(int(a.rgba[i + c]) - int(b.rgba[i + c])) > 4)
                return true;
        return false;
    };
    long footprint = 0, kept_px = 0;
    const size_t pixels = size_t(w) * h;
    for (size_t px = 0; px < pixels; ++px) {
        const size_t i = px * 4;
        if (differs(opaque, backdrop, i)) ++footprint;
        if (differs(authored, backdrop, i)) ++kept_px;
    }
    if (footprint == 0)
        return fail("hair_card_render_verify: cards with prefix '" +
                    prefix + "' cover no pixels at " +
                    std::to_string(w) + "x" + std::to_string(h) +
                    " (check camera framing / card size)");
    const double coverage = double(kept_px) / footprint;
    const double deviation = std::fabs(coverage - declared);
    const bool within = deviation <= tolerance;
    return okm("hair-card alpha coverage " + std::to_string(coverage) +
                  " vs declared " + std::to_string(declared) +
                  (within ? " (within tolerance)"
                          : " (OUTSIDE tolerance)"),
              {{"prefix", prefix},
               {"card_nodes", int(v.size())},
               {"width", w}, {"height", h},
               {"footprint_pixels", footprint},
               {"kept_pixels", kept_px},
               {"transparent_gap_pixels", footprint - kept_px},
               {"alpha_coverage", coverage},
               {"transparent_gap_fraction", 1.0 - coverage},
               {"declared_coverage", declared},
               {"declared_texel_coverage", declared_texel},
               {"deviation", deviation},
               {"tolerance", tolerance},
               {"within_tolerance", within},
               {"renderer",
                "software preview rasteriser (alpha-mask discard, "
                "blend composite); path tracer does not discard "
                "on alpha yet, stated"},
               {"model",
                "isolated renders at the scene camera: authored vs "
                "forced-opaque footprint vs discard-all backdrop "
                "(same bounds/camera); "
                "coverage = kept/footprint pixels, gaps counted "
                "not assumed; declared defaults to the texture "
                "texel fraction passing the material cutoff"}});
}


// ------------------------------------------------------------------
// v9 slice 2 — strand density cost: batching + shared geometry.
//
// v8 slice 11 censused strand nodes and shared one material across
// them; v9 slice 1 generated cards into one node. Tube strands still
// cost one node (and one undo-snapshot entry, one draw-call proxy)
// each — the Dec 16 sculptor finding (350 strands, minutes per
// build). This slice merges strand nodes into ONE mesh node with
// geometry equivalence measured (vertices/triangles/area/signed
// volume/world bbox before vs after), per-strand colour kept as a
// named 3-component vertex attribute layer (Kilnz has no vertex
// colours: the layer is stored/serialized data, the shared material
// is what shades — stated, not hidden), a measured cost curve that
// separates the node-count term batching kills from the geometry
// term it does not, and an LOD solve that keeps a declared-distance
// fraction of strands in one batch node with the silhouette-proxy
// deviation named (union bbox, xz footprint, dropped-root gap).
//
// Stated limits: batch strands share the chosen material's non-
// albedo parameters (divergence refuses by name unless a shared
// material is named as an explicit override); per-strand edit after
// batching is a re-batch (strand_index attribute names the source
// ordinal, geometry is not split back out); skinned/shape-key/
// modifier/LOD strand meshes refuse (merging would silently drop
// that state); cost projections beyond the measured count are a
// stated linear extrapolation, labelled as such in every result.

namespace {

struct BatchGeom {
    long vertices = 0, faces = 0, triangles = 0;
    double area = 0, volume = 0;
    bool has_bbox = false;
    Vec3 bbox_min{0, 0, 0}, bbox_max{0, 0, 0};
};

void batch_geom_add_tri(BatchGeom& g, const Vec3& a, const Vec3& b,
                        const Vec3& c) {
    ++g.triangles;
    g.area += 0.5 * length(cross(b - a, c - a));
    g.volume += dot(a, cross(b, c)) / 6.0;
    for (const Vec3& p : {a, b, c}) {
        if (!g.has_bbox) {
            g.bbox_min = p;
            g.bbox_max = p;
            g.has_bbox = true;
        }
        g.bbox_min.x = std::min(g.bbox_min.x, p.x);
        g.bbox_min.y = std::min(g.bbox_min.y, p.y);
        g.bbox_min.z = std::min(g.bbox_min.z, p.z);
        g.bbox_max.x = std::max(g.bbox_max.x, p.x);
        g.bbox_max.y = std::max(g.bbox_max.y, p.y);
        g.bbox_max.z = std::max(g.bbox_max.z, p.z);
    }
}

BatchGeom batch_geom_of_strands(Scene& s,
                                const std::vector<Strand>& v) {
    BatchGeom g;
    for (const Strand& st : v) {
        const Mesh& m = s.meshes[size_t(st.mesh)];
        const Mat4 world = s.world_matrix(st.node);
        g.vertices += long(m.positions.size());
        g.faces += long(m.faces.size());
        for (const Face& f : m.faces) {
            if (f.v.size() < 3) continue;
            for (size_t k = 1; k + 1 < f.v.size(); ++k)
                batch_geom_add_tri(
                    g, transform_point(world, m.positions[f.v[0]]),
                    transform_point(world, m.positions[f.v[k]]),
                    transform_point(world, m.positions[f.v[k + 1]]));
        }
    }
    return g;
}

BatchGeom batch_geom_of_mesh(const Mesh& m) {
    BatchGeom g;
    g.vertices = long(m.positions.size());
    g.faces = long(m.faces.size());
    for (const Face& f : m.faces) {
        if (f.v.size() < 3) continue;
        for (size_t k = 1; k + 1 < f.v.size(); ++k)
            batch_geom_add_tri(g, m.positions[f.v[0]],
                               m.positions[f.v[k]],
                               m.positions[f.v[k + 1]]);
    }
    return g;
}

json batch_geom_json(const BatchGeom& g) {
    return {{"vertices", g.vertices},
            {"faces", g.faces},
            {"triangles", g.triangles},
            {"surface_area", g.area},
            {"signed_volume", g.volume},
            {"bbox_min", {g.bbox_min.x, g.bbox_min.y, g.bbox_min.z}},
            {"bbox_max", {g.bbox_max.x, g.bbox_max.y, g.bbox_max.z}}};
}

// Same stored parameters except albedo: colour divergence is what
// the per-strand colour attribute carries, everything else must
// agree (or be explicitly overridden by naming a shared material).
bool material_same_but_albedo(const Material& a, const Material& b) {
    Material a2 = a, b2 = b;
    a2.albedo = b2.albedo = Vec3{0, 0, 0};
    return material_same_params(a2, b2);
}

struct BatchPlan {
    Mesh mesh;
    int material = -1;
    int distinct_materials_before = 0;
    int distinct_colours = 0;
    int overridden = 0;
    int strands_without_material = 0;
    bool uv_preserved = false;
    BatchGeom before, after;
};

// Validate + build the merged mesh for `v` (a subset of strands is
// the LOD case). Nothing in the scene is mutated here; on failure
// `err` names the strand and the reason.
bool build_batch(Scene& s, const std::vector<Strand>& v,
                 const std::string& op_name, const std::string& name,
                 const std::string& wanted_material, BatchPlan& plan,
                 std::string& err) {
    for (const Strand& st : v) {
        if (st.mesh < 0 || st.mesh >= int(s.meshes.size())) {
            err = op_name + ": strand '" + st.name +
                  "' has no mesh to batch";
            return false;
        }
        const Mesh& m = s.meshes[size_t(st.mesh)];
        if (m.positions.empty() || m.faces.empty()) {
            err = op_name + ": strand '" + st.name +
                  "' has no geometry to batch";
            return false;
        }
        if (!m.skin.empty() || !m.joints.empty() ||
            !m.shapes.empty() || !m.modifiers.empty() ||
            !m.lods.empty()) {
            err = op_name + ": strand '" + st.name +
                  "' carries skin/shape-key/modifier/LOD state a "
                  "merge would silently drop; nothing batched";
            return false;
        }
        for (const Face& f : m.faces)
            for (uint32_t idx : f.v)
                if (idx >= m.positions.size()) {
                    err = op_name + ": strand '" + st.name +
                          "' has a face index out of range; "
                          "nothing batched";
                    return false;
                }
    }
    int target = -1;
    const bool explicit_material = !wanted_material.empty();
    if (explicit_material) {
        for (size_t i = 0; i < s.materials.size(); ++i)
            if (s.materials[i].name == wanted_material)
                target = int(i);
        if (target < 0) {
            err = op_name + ": no material named '" +
                  wanted_material + "'";
            return false;
        }
    } else {
        target = most_used_material(v);
    }
    std::set<int> before_mats;
    std::set<std::array<long long, 3>> colours;
    for (const Strand& st : v) {
        if (st.material >= 0 &&
            st.material < int(s.materials.size())) {
            before_mats.insert(st.material);
            const Vec3 c = s.materials[size_t(st.material)].albedo;
            colours.insert({llround(c.x * 1e6), llround(c.y * 1e6),
                            llround(c.z * 1e6)});
            if (target >= 0 && st.material != target &&
                !material_same_but_albedo(
                    s.materials[size_t(st.material)],
                    s.materials[size_t(target)])) {
                if (!explicit_material) {
                    err = op_name + ": strand '" + st.name +
                          "' material '" +
                          s.materials[size_t(st.material)].name +
                          "' differs from the shared material '" +
                          s.materials[size_t(target)].name +
                          "' beyond albedo (roughness/metallic/"
                          "alpha/texture slots); batch strands share "
                          "topology/material parameters — share one "
                          "material first or name a shared 'material' "
                          "to override explicitly; nothing batched";
                    return false;
                }
                ++plan.overridden;
            }
        } else {
            ++plan.strands_without_material;
        }
    }
    plan.material = target;
    plan.distinct_materials_before = int(before_mats.size());
    plan.distinct_colours = int(colours.size());
    plan.before = batch_geom_of_strands(s, v);

    Mesh mesh;
    mesh.name = name;
    MeshAttribute colour;
    colour.name = "strand_color";
    colour.domain = "vertex";
    colour.components = 3;
    colour.source = op_name + ":per-strand material albedo";
    MeshAttribute index_attr;
    index_attr.name = "strand_index";
    index_attr.domain = "vertex";
    index_attr.components = 1;
    index_attr.source = op_name + ":source strand ordinal";
    bool any_uv = false;
    for (size_t si = 0; si < v.size(); ++si) {
        const Strand& st = v[si];
        const Mesh& m = s.meshes[size_t(st.mesh)];
        const Mat4 world = s.world_matrix(st.node);
        const uint32_t base = uint32_t(mesh.positions.size());
        Vec3 c{0.72f, 0.73f, 0.76f};
        if (st.material >= 0 &&
            st.material < int(s.materials.size()))
            c = s.materials[size_t(st.material)].albedo;
        for (const Vec3& p : m.positions) {
            mesh.positions.push_back(transform_point(world, p));
            colour.values.push_back(c.x);
            colour.values.push_back(c.y);
            colour.values.push_back(c.z);
            index_attr.values.push_back(double(si));
        }
        for (const Face& f : m.faces) {
            Face nf;
            for (uint32_t idx : f.v) nf.v.push_back(base + idx);
            mesh.faces.push_back(std::move(nf));
        }
        // Corner attributes: copy when they line up with this
        // strand's triangulated faces, else fill has_uv=false
        // corners so other strands keep their UVs.
        long tris = 0;
        for (const Face& f : m.faces)
            if (f.v.size() >= 3) tris += long(f.v.size() - 2);
        const bool corners_ok =
            long(m.corner_attr.size()) == tris * 3;
        if (corners_ok) {
            for (const CornerAttr& ca : m.corner_attr) {
                CornerAttr out = ca;
                if (ca.has_normal) {
                    Vec3 n{
                        world.at(0, 0) * ca.n.x +
                            world.at(0, 1) * ca.n.y +
                            world.at(0, 2) * ca.n.z,
                        world.at(1, 0) * ca.n.x +
                            world.at(1, 1) * ca.n.y +
                            world.at(1, 2) * ca.n.z,
                        world.at(2, 0) * ca.n.x +
                            world.at(2, 1) * ca.n.y +
                            world.at(2, 2) * ca.n.z};
                    if (length(n) > 1e-12f) out.n = normalize(n);
                }
                if (out.has_uv) any_uv = true;
                mesh.corner_attr.push_back(out);
            }
        } else {
            for (long i = 0; i < tris * 3; ++i) {
                CornerAttr out;
                out.has_uv = false;
                out.has_normal = false;
                mesh.corner_attr.push_back(out);
            }
        }
        if (m.smooth) mesh.smooth = true;
    }
    mesh.has_uv = any_uv;
    plan.uv_preserved = any_uv;
    mesh.attributes.push_back(std::move(colour));
    mesh.attributes.push_back(std::move(index_attr));
    mesh_sync_render(mesh);
    plan.after = batch_geom_of_mesh(mesh);
    plan.mesh = std::move(mesh);
    return true;
}

double bbox_deviation(const BatchGeom& a, const BatchGeom& b) {
    double d = 0;
    const float av[6] = {a.bbox_min.x, a.bbox_min.y, a.bbox_min.z,
                         a.bbox_max.x, a.bbox_max.y, a.bbox_max.z};
    const float bv[6] = {b.bbox_min.x, b.bbox_min.y, b.bbox_min.z,
                         b.bbox_max.x, b.bbox_max.y, b.bbox_max.z};
    for (int i = 0; i < 6; ++i)
        d = std::max(d, double(std::fabs(av[i] - bv[i])));
    return d;
}

}  // namespace

GroomResult strand_batch_solve_op(Scene& s, const json& op) {
    const std::string prefix = strand_prefix(op);
    const std::string name = str(op, "name", "HairBatch");
    const std::string wanted = str(op, "material", "");
    const bool remove_sources = boolean(op, "remove_sources", false);
    const double budget = num(op, "material_budget", 1);
    if (prefix.empty() || name.empty())
        return fail("strand_batch_solve: 'prefix' and 'name' must "
                    "not be empty");
    if (!(budget >= 0) || budget != std::floor(budget))
        return fail("strand_batch_solve: 'material_budget' must be "
                    "a non-negative integer");
    if (s.find_node(name) >= 0)
        return fail("strand_batch_solve: node '" + name +
                    "' already exists (remove it first; batching "
                    "never overwrites)");
    const auto v = strands_of(s, prefix);
    if (v.size() < 2)
        return fail("strand_batch_solve: need at least 2 strand "
                    "nodes with prefix '" + prefix + "', found " +
                    std::to_string(v.size()));
    if (remove_sources) {
        std::set<int> strand_nodes;
        for (const Strand& st : v) strand_nodes.insert(st.node);
        for (size_t i = 0; i < s.nodes.size(); ++i)
            if (s.nodes[i].parent >= 0 &&
                strand_nodes.count(s.nodes[i].parent) &&
                !strand_nodes.count(int(i)))
                return fail("strand_batch_solve: node '" +
                            s.nodes[i].name +
                            "' is parented to a strand; removing "
                            "sources would orphan it — reparent it "
                            "first; nothing batched");
    }
    BatchPlan plan;
    std::string err;
    if (!build_batch(s, v, "strand_batch_solve", name, wanted, plan,
                     err))
        return fail(err);
    const int materials_after = plan.material >= 0 ? 1 : 0;
    s.meshes.push_back(std::move(plan.mesh));
    Node node;
    node.name = name;
    node.type = NodeType::Mesh;
    node.mesh = int(s.meshes.size()) - 1;
    node.material = plan.material;
    s.add_node(node);
    int removed = 0;
    if (remove_sources) {
        std::vector<int> idx;
        for (const Strand& st : v) idx.push_back(st.node);
        std::sort(idx.begin(), idx.end(), std::greater<int>());
        for (int i : idx)
            if (s.remove_node_at(i)) ++removed;
    }
    return okm(std::to_string(v.size()) + " strands batched as '" +
                  name + "' (1 node, " +
                  std::to_string(materials_after) + " material)",
              {{"prefix", prefix},
               {"name", name},
               {"strand_count", int(v.size())},
               {"nodes_before", int(v.size())},
               {"nodes_after", 1},
               {"draw_call_proxy_before", int(v.size())},
               {"draw_call_proxy_after", 1},
               {"sources_removed", removed},
               {"distinct_materials_before",
                plan.distinct_materials_before},
               {"distinct_materials_after", materials_after},
               {"material_budget", int(budget)},
               {"materials_within_budget",
                materials_after <= int(budget)},
               {"material",
                plan.material >= 0
                    ? s.materials[size_t(plan.material)].name
                    : ""},
               {"distinct_strand_colours", plan.distinct_colours},
               {"colour_attribute", "strand_color"},
               {"index_attribute", "strand_index"},
               {"strands_without_material",
                plan.strands_without_material},
               {"material_overridden_strands", plan.overridden},
               {"uv_preserved", plan.uv_preserved},
               {"geometry_before", batch_geom_json(plan.before)},
               {"geometry_after", batch_geom_json(plan.after)},
               {"vertex_delta",
                plan.after.vertices - plan.before.vertices},
               {"triangle_delta",
                plan.after.triangles - plan.before.triangles},
               {"area_deviation",
                std::fabs(plan.after.area - plan.before.area)},
               {"volume_deviation",
                std::fabs(plan.after.volume - plan.before.volume)},
               {"bbox_deviation",
                bbox_deviation(plan.before, plan.after)},
               {"model",
                "world-space merge of every strand mesh into one "
                "node/mesh (parent transforms baked); equivalence "
                "is measured before vs after (vertices, triangles, "
                "area, signed volume, world bbox); per-strand "
                "colour is the strand_color vertex attribute layer "
                "(stored data — Kilnz has no vertex colours, the "
                "shared material shades) and strand_index names "
                "the source ordinal; batch strands share the "
                "shared material's non-albedo parameters, "
                "per-strand edit after batching is a re-batch; "
                "orphaned source meshes/materials are left in the "
                "scene when sources are removed, not deleted"}});
}

GroomResult strand_cost_report_op(Scene& s, const json& op) {
    const std::string prefix = strand_prefix(op);
    const double budget = num(op, "material_budget", 1);
    const int repeats = int(num(op, "repeats", 20));
    if (prefix.empty())
        return fail("strand_cost_report: 'prefix' must not be empty");
    if (!(budget >= 0) || budget != std::floor(budget))
        return fail("strand_cost_report: 'material_budget' must be "
                    "a non-negative integer");
    if (repeats < 1 || repeats > 1000)
        return fail("strand_cost_report: 'repeats' must be in "
                    "[1, 1000]");
    const auto v = strands_of(s, prefix);
    if (v.empty())
        return fail("strand_cost_report: no strand nodes with "
                    "prefix '" + prefix + "'");
    long verts = 0, tris = 0;
    std::set<int> mats, meshes;
    for (const Strand& st : v) {
        verts += st.vertices;
        tris += st.triangles;
        if (st.material >= 0) mats.insert(st.material);
        if (st.mesh >= 0) meshes.insert(st.mesh);
    }
    // Measured terms, timed separately so the curve can name what
    // batching kills: (a) node traversal — matching strand nodes by
    // prefix over the whole scene, the per-op cost that grows with
    // node count; (b) geometry traversal — world bbox over every
    // strand vertex, which a batch keeps (same vertices, one node).
    volatile long sink = 0;
    const auto t0 = std::chrono::steady_clock::now();
    for (int r = 0; r < repeats; ++r) {
        long matched = 0;
        for (size_t i = 0; i < s.nodes.size(); ++i)
            if (s.nodes[i].type == NodeType::Mesh &&
                s.nodes[i].name.rfind(prefix, 0) == 0)
                ++matched;
        sink += matched;
    }
    const auto t1 = std::chrono::steady_clock::now();
    for (int r = 0; r < repeats; ++r) {
        double acc = 0;
        for (const Strand& st : v) {
            if (st.mesh < 0 || st.mesh >= int(s.meshes.size()))
                continue;
            const Mesh& m = s.meshes[size_t(st.mesh)];
            const Mat4 world = s.world_matrix(st.node);
            for (const Vec3& p : m.positions) {
                const Vec3 w = transform_point(world, p);
                acc += w.x + w.y + w.z;
            }
        }
        sink += long(acc);
    }
    const auto t2 = std::chrono::steady_clock::now();
    (void)sink;
    const double node_ms =
        std::chrono::duration<double, std::milli>(t1 - t0).count() /
        repeats;
    const double geom_ms =
        std::chrono::duration<double, std::milli>(t2 - t1).count() /
        repeats;
    const double n = double(v.size());
    const double node_us_per_strand = node_ms * 1000.0 / n;
    const double geom_us_per_strand = geom_ms * 1000.0 / n;
    json curve = json::array();
    for (int count : {1, 10, 50, 100, 350, 1000}) {
        const double unbatched_ms =
            (node_us_per_strand + geom_us_per_strand) * count /
            1000.0;
        // Batched: one node term, geometry term unchanged.
        const double batched_ms =
            (node_us_per_strand + geom_us_per_strand * count) /
            1000.0;
        curve.push_back(
            {{"strands", count},
             {"unbatched_projected_ms", unbatched_ms},
             {"batched_projected_ms", batched_ms},
             {"unbatched_draw_call_proxy", count},
             {"batched_draw_call_proxy", 1}});
    }
    json issues = json::array();
    if (int(mats.size()) > int(budget))
        issues.push_back("materials_over_budget");
    if (v.size() > 1) issues.push_back("node_per_strand");
    return okm(std::to_string(v.size()) + " strands: node term " +
                  std::to_string(node_us_per_strand) +
                  " us/strand, geometry term " +
                  std::to_string(geom_us_per_strand) + " us/strand",
              {{"prefix", prefix},
               {"strand_count", int(v.size())},
               {"scene_node_count", int(s.nodes.size())},
               {"distinct_meshes", int(meshes.size())},
               {"distinct_materials", int(mats.size())},
               {"material_budget", int(budget)},
               {"materials_within_budget",
                int(mats.size()) <= int(budget)},
               {"total_vertices", verts},
               {"total_triangles", tris},
               {"draw_call_proxy", int(v.size())},
               {"repeats", repeats},
               {"measured_node_traversal_ms", node_ms},
               {"measured_geometry_traversal_ms", geom_ms},
               {"measured_node_us_per_strand",
                node_us_per_strand},
               {"measured_geometry_us_per_strand",
                geom_us_per_strand},
               {"measured_total_ms_at_count", node_ms + geom_ms},
               {"curve", curve},
               {"issues", issues},
               {"healthy", issues.empty()},
               {"model",
                "measured: node traversal (prefix match over all "
                "scene nodes) and geometry traversal (world "
                "transform of every strand vertex), each timed "
                "over 'repeats' runs on this machine — timings "
                "vary, counts do not; curve counts other than the "
                "measured strand_count are a stated linear "
                "extrapolation of the measured per-strand terms; "
                "batching kills the node term and the draw-call "
                "proxy (N -> 1), the geometry term stays; render "
                "cost is the draw-call/triangle proxy, not a "
                "timed render"}});
}

GroomResult strand_lod_solve_op(Scene& s, const json& op) {
    const std::string prefix = strand_prefix(op);
    const std::string name = str(op, "name", "HairLOD");
    const std::string wanted = str(op, "material", "");
    const double distance = num(op, "distance", 0);
    const double reference = num(op, "reference_distance", 1.0);
    const double min_keep = num(op, "min_keep_fraction", 0.05);
    const bool has_keep = op.contains("keep_fraction") &&
                          op["keep_fraction"].is_number();
    const double declared_keep = num(op, "keep_fraction", 0);
    if (prefix.empty() || name.empty())
        return fail("strand_lod_solve: 'prefix' and 'name' must "
                    "not be empty");
    if (!(distance > 0) || !std::isfinite(distance))
        return fail("strand_lod_solve: 'distance' must be > 0 "
                    "(declared viewing distance)");
    if (!(reference > 0) || !std::isfinite(reference))
        return fail("strand_lod_solve: 'reference_distance' must "
                    "be > 0");
    if (!(min_keep > 0) || min_keep > 1)
        return fail("strand_lod_solve: 'min_keep_fraction' must "
                    "be in (0, 1]");
    if (has_keep && (!(declared_keep > 0) || declared_keep > 1))
        return fail("strand_lod_solve: 'keep_fraction' must be "
                    "in (0, 1]");
    if (s.find_node(name) >= 0)
        return fail("strand_lod_solve: node '" + name +
                    "' already exists (remove it first; LOD "
                    "generation never overwrites)");
    const auto v = strands_of(s, prefix);
    if (v.size() < 2)
        return fail("strand_lod_solve: need at least 2 strand "
                    "nodes with prefix '" + prefix + "', found " +
                    std::to_string(v.size()));
    // Declared-intent density model: screen area falls with the
    // square of distance, so kept density does too, floored at
    // min_keep_fraction; an explicit keep_fraction overrides.
    double keep_fraction = has_keep
        ? declared_keep
        : clampd((reference / distance) * (reference / distance),
                 min_keep, 1.0);
    long keep_n = long(std::ceil(keep_fraction * double(v.size())));
    keep_n = std::max(1L, std::min(long(v.size()), keep_n));
    // Deterministic spatial stride: sort by root (world translation)
    // x, then z, then name, and pick evenly spaced entries so kept
    // strands cover the footprint instead of clustering.
    std::vector<size_t> order(v.size());
    for (size_t i = 0; i < v.size(); ++i) order[i] = i;
    std::vector<Vec3> roots(v.size());
    for (size_t i = 0; i < v.size(); ++i) {
        const Mat4 world = s.world_matrix(v[i].node);
        roots[i] = {world.at(0, 3), world.at(1, 3), world.at(2, 3)};
    }
    std::sort(order.begin(), order.end(), [&](size_t a, size_t b) {
        if (roots[a].x != roots[b].x) return roots[a].x < roots[b].x;
        if (roots[a].z != roots[b].z) return roots[a].z < roots[b].z;
        return v[a].name < v[b].name;
    });
    std::vector<Strand> kept;
    std::vector<char> is_kept(v.size(), 0);
    for (long k = 0; k < keep_n; ++k) {
        const size_t pos = keep_n == 1
            ? 0
            : size_t(std::llround(double(k) *
                                  double(v.size() - 1) /
                                  double(keep_n - 1)));
        const size_t idx = order[pos];
        if (!is_kept[idx]) {
            is_kept[idx] = 1;
            kept.push_back(v[idx]);
        }
    }
    // Silhouette proxy, measured: union bbox + xz footprint of all
    // strands vs kept, and the worst dropped-root gap to a kept
    // root (the hole a viewer at the declared distance could see).
    BatchGeom all_geom = batch_geom_of_strands(s, v);
    BatchGeom kept_geom = batch_geom_of_strands(s, kept);
    const double footprint_before =
        double(all_geom.bbox_max.x - all_geom.bbox_min.x) *
        double(all_geom.bbox_max.z - all_geom.bbox_min.z);
    const double footprint_after =
        double(kept_geom.bbox_max.x - kept_geom.bbox_min.x) *
        double(kept_geom.bbox_max.z - kept_geom.bbox_min.z);
    double max_gap = 0, gap_sum = 0;
    long dropped = 0;
    for (size_t i = 0; i < v.size(); ++i) {
        if (is_kept[i]) continue;
        ++dropped;
        double best = 1e30;
        for (size_t k = 0; k < v.size(); ++k)
            if (is_kept[k])
                best = std::min(best, double(length(roots[i] -
                                                    roots[k])));
        max_gap = std::max(max_gap, best);
        gap_sum += best;
    }
    BatchPlan plan;
    std::string err;
    if (!build_batch(s, kept, "strand_lod_solve", name, wanted,
                     plan, err))
        return fail(err);
    s.meshes.push_back(std::move(plan.mesh));
    Node node;
    node.name = name;
    node.type = NodeType::Mesh;
    node.mesh = int(s.meshes.size()) - 1;
    node.material = plan.material;
    s.add_node(node);
    return okm(std::to_string(kept.size()) + "/" +
                  std::to_string(v.size()) + " strands kept at "
                  "distance " + std::to_string(distance) + " as '" +
                  name + "'",
              {{"prefix", prefix},
               {"name", name},
               {"distance", distance},
               {"reference_distance", reference},
               {"keep_fraction", keep_fraction},
               {"keep_fraction_source",
                has_keep ? "declared" : "distance_model"},
               {"strand_count", int(v.size())},
               {"kept_strands", int(kept.size())},
               {"dropped_strands", dropped},
               {"nodes_after", 1},
               {"distinct_materials_after",
                plan.material >= 0 ? 1 : 0},
               {"triangles_before", all_geom.triangles},
               {"triangles_after", kept_geom.triangles},
               {"triangle_reduction_fraction",
                all_geom.triangles > 0
                    ? 1.0 - double(kept_geom.triangles) /
                                double(all_geom.triangles)
                    : 0.0},
               {"silhouette_bbox_deviation",
                bbox_deviation(all_geom, kept_geom)},
               {"silhouette_footprint_before", footprint_before},
               {"silhouette_footprint_after", footprint_after},
               {"silhouette_footprint_deviation_fraction",
                footprint_before > 0
                    ? std::fabs(footprint_before - footprint_after) /
                          footprint_before
                    : 0.0},
               {"dropped_root_gap_max", max_gap},
               {"dropped_root_gap_mean",
                dropped ? gap_sum / dropped : 0.0},
               {"colour_attribute", "strand_color"},
               {"uv_preserved", plan.uv_preserved},
               {"model",
                "declared-intent density: keep_fraction = "
                "clamp((reference_distance/distance)^2, "
                "min_keep_fraction, 1) unless keep_fraction is "
                "declared (screen-area falloff, stated model); "
                "kept strands are an evenly spaced stride over "
                "roots sorted by x/z/name, merged into one batch "
                "node (strand_batch_solve geometry); silhouette "
                "deviation is the measured union-bbox/footprint "
                "change plus dropped-root gap — a geometric "
                "proxy, not a rendered silhouette; source strands "
                "are left in place"}});
}

}  // namespace kiln
