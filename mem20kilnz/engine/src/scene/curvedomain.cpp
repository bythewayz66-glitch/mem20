#include "curvedomain.hpp"

#include "nurbs.hpp"
#include "p8.hpp"
#include "scene.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <queue>
#include <utility>
#include <vector>

namespace kiln {
namespace {

using nlohmann::json;

CurveDomainResult fail(const std::string& m) {
    CurveDomainResult r;
    r.ok = false;
    r.message = m;
    return r;
}
CurveDomainResult ok(json data, const std::string& m = "") {
    CurveDomainResult r;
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
    Vec3 to_vec3() const {
        return {static_cast<float>(x), static_cast<float>(y),
                static_cast<float>(z)};
    }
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
const double kPi = 3.14159265358979323846;

const NurbsCurve* curve_ptr(const Scene& s, const std::string& name) {
    for (const auto& c : s.curves)
        if (c.name == name) return &c;
    return nullptr;
}
NurbsCurve* curve_ptr(Scene& s, const std::string& name) {
    for (auto& c : s.curves)
        if (c.name == name) return &c;
    return nullptr;
}
const MetaballSet* set_ptr(const Scene& s, const std::string& name) {
    for (const auto& m : s.metaballs)
        if (m.name == name) return &m;
    return nullptr;
}
MetaballSet* set_ptr(Scene& s, const std::string& name) {
    for (auto& m : s.metaballs)
        if (m.name == name) return &m;
    return nullptr;
}
const CloudVolume* cloud_ptr(const Scene& s, const std::string& name) {
    for (const auto& c : s.clouds)
        if (c.name == name) return &c;
    return nullptr;
}
std::string curve_name(const json& op) {
    std::string n = str(op, "curve");
    if (n.empty()) n = str(op, "target");
    if (n.empty()) n = str(op, "name");
    return n;
}
int samples_arg(const json& op, int dflt = 512) {
    int n = static_cast<int>(num(op, "samples", dflt));
    return std::max(16, std::min(8192, n));
}

// Dense samples of the exact evaluation, endpoints included.
std::vector<D3> sample_curve(const NurbsCurve& c, int n) {
    std::vector<D3> pts;
    pts.reserve(static_cast<size_t>(n));
    const double u0 = nurbs_curve_u_min(c), u1 = nurbs_curve_u_max(c);
    for (int i = 0; i < n; ++i) {
        const double u = u0 + (u1 - u0) * double(i) / double(n - 1);
        pts.emplace_back(nurbs_curve_point(c, u));
    }
    return pts;
}

// Circumcircle curvature of consecutive triples; also turning angle.
struct CurvatureStats {
    double max_k = 0, mean_k = 0, min_radius = 0;
    int cusps = 0;
    double max_turn_deg = 0;
    int worst_index = -1;
};
CurvatureStats curvature_stats(const std::vector<D3>& pin, bool closed) {
    CurvatureStats st;
    std::vector<D3> p = pin;
    if (closed && p.size() > 2 && len(p.front() - p.back()) < 1e-9)
        p.pop_back();  // seam duplicate is not a cusp
    const int n = static_cast<int>(p.size());
    double sum = 0;
    int count = 0;
    const int begin = closed ? 0 : 1;
    const int end = closed ? n : n - 1;
    for (int i = begin; i < end; ++i) {
        const D3 a = p[static_cast<size_t>((i - 1 + n) % n)];
        const D3 b = p[static_cast<size_t>(i)];
        const D3 c = p[static_cast<size_t>((i + 1) % n)];
        const D3 ab = b - a, bc = c - b, ac = c - a;
        const double lab = len(ab), lbc = len(bc), lac = len(ac);
        if (lab < 1e-12 || lbc < 1e-12) {
            st.cusps++;
            continue;
        }
        const double cosang =
            std::max(-1.0, std::min(1.0, dot(unit(ab), unit(bc))));
        const double turn = std::acos(cosang) * 180.0 / kPi;
        st.max_turn_deg = std::max(st.max_turn_deg, turn);
        if (turn > 150.0) st.cusps++;
        if (lac < 1e-12) continue;
        const double k = 2.0 * len(cross(ab, bc)) / (lab * lbc * lac);
        sum += k;
        count++;
        if (k > st.max_k) {
            st.max_k = k;
            st.worst_index = i;
        }
    }
    st.mean_k = count ? sum / count : 0.0;
    st.min_radius = st.max_k > 0 ? 1.0 / st.max_k : 0.0;
    return st;
}

double polyline_length(const std::vector<D3>& p, bool closed) {
    double total = 0;
    for (size_t i = 1; i < p.size(); ++i) total += len(p[i] - p[i - 1]);
    if (closed && p.size() > 2) total += len(p.front() - p.back());
    return total;
}

// Arc-length-uniform points on the curve (endpoints included; a
// closed curve wraps without duplicating the seam point).
std::vector<D3> arc_length_points(const NurbsCurve& c, int count) {
    const std::vector<D3> dense = sample_curve(c, 4096);
    std::vector<double> cum(dense.size(), 0.0);
    for (size_t i = 1; i < dense.size(); ++i)
        cum[i] = cum[i - 1] + len(dense[i] - dense[i - 1]);
    const double total = cum.back();
    std::vector<D3> out;
    if (total <= 0 || count < 2) return out;
    const int steps = c.closed ? count : count - 1;
    size_t seg = 1;
    for (int i = 0; i < count; ++i) {
        const double target = total * double(i) / double(steps);
        while (seg + 1 < dense.size() && cum[seg] < target) seg++;
        const double span = cum[seg] - cum[seg - 1];
        const double t = span > 0 ? (target - cum[seg - 1]) / span : 0.0;
        out.push_back(dense[seg - 1] + (dense[seg] - dense[seg - 1]) * t);
    }
    return out;
}

// Max distance from dense source samples to a polyline (deviation
// the degree-1 replacement introduces, measured not claimed).
double deviation_to_polyline(const std::vector<D3>& src,
                             const std::vector<D3>& line, bool closed) {
    double worst = 0;
    const size_t segs = closed ? line.size() : line.size() - 1;
    for (const D3& p : src) {
        double best = 1e300;
        for (size_t i = 0; i < segs; ++i) {
            const D3 a = line[i], b = line[(i + 1) % line.size()];
            const D3 ab = b - a;
            const double l2 = dot(ab, ab);
            double t = l2 > 0 ? dot(p - a, ab) / l2 : 0.0;
            t = std::max(0.0, std::min(1.0, t));
            best = std::min(best, len(p - (a + ab * t)));
        }
        worst = std::max(worst, best);
    }
    return worst;
}

NurbsCurve polyline_curve(const std::string& name,
                          const std::vector<D3>& pts, bool closed) {
    NurbsCurve c;
    c.name = name;
    c.degree = 1;
    std::vector<D3> p = pts;
    if (closed && p.size() > 2) p.push_back(p.front());
    for (const D3& v : p) c.points.push_back(v.to_vec3());
    c.knots = nurbs_uniform_knots(c.points.size(), 1);
    c.weights.assign(c.points.size(), 1.0);
    c.closed = closed;
    return c;
}

// Grid measurement of a metaball set at a threshold: inside-cell
// volume, 6-connected components, centroid. Resolution reported.
struct FieldGrid {
    bool ok = false;
    double volume = 0;
    int components = 0;
    int inside_cells = 0;
    D3 centroid;
    double cell = 0;
};
FieldGrid measure_field(const MetaballSet& set, double threshold, int res) {
    FieldGrid g;
    Vec3 lo, hi;
    if (!metaball_bounds(set, lo, hi)) return g;
    const D3 dlo(lo), dhi(hi);
    const double span = std::max({dhi.x - dlo.x, dhi.y - dlo.y, dhi.z - dlo.z});
    if (span <= 0) return g;
    g.cell = span / res;
    auto dim = [&](double a, double b) {
        return std::max(1, static_cast<int>(std::ceil((b - a) / g.cell)));
    };
    const int nx = dim(dlo.x, dhi.x), ny = dim(dlo.y, dhi.y),
              nz = dim(dlo.z, dhi.z);
    std::vector<char> inside(static_cast<size_t>(nx) * ny * nz, 0);
    auto idx = [&](int x, int y, int z) {
        return (static_cast<size_t>(z) * ny + y) * nx + x;
    };
    D3 sum;
    for (int z = 0; z < nz; ++z)
        for (int y = 0; y < ny; ++y)
            for (int x = 0; x < nx; ++x) {
                const D3 p{dlo.x + (x + 0.5) * g.cell,
                           dlo.y + (y + 0.5) * g.cell,
                           dlo.z + (z + 0.5) * g.cell};
                if (metaball_field(set, p.to_vec3()) >= threshold) {
                    inside[idx(x, y, z)] = 1;
                    g.inside_cells++;
                    sum = sum + p;
                }
            }
    g.volume = g.inside_cells * g.cell * g.cell * g.cell;
    if (g.inside_cells)
        g.centroid = sum * (1.0 / g.inside_cells);
    std::vector<char> seen(inside.size(), 0);
    const int dirs[6][3] = {{1,0,0},{-1,0,0},{0,1,0},{0,-1,0},{0,0,1},{0,0,-1}};
    for (int z = 0; z < nz; ++z)
        for (int y = 0; y < ny; ++y)
            for (int x = 0; x < nx; ++x) {
                if (!inside[idx(x, y, z)] || seen[idx(x, y, z)]) continue;
                g.components++;
                std::queue<std::array<int, 3>> q;
                q.push({x, y, z});
                seen[idx(x, y, z)] = 1;
                while (!q.empty()) {
                    auto cur = q.front();
                    q.pop();
                    for (auto& d : dirs) {
                        const int ax = cur[0] + d[0], ay = cur[1] + d[1],
                                  az = cur[2] + d[2];
                        if (ax < 0 || ay < 0 || az < 0 || ax >= nx ||
                            ay >= ny || az >= nz)
                            continue;
                        if (!inside[idx(ax, ay, az)] || seen[idx(ax, ay, az)])
                            continue;
                        seen[idx(ax, ay, az)] = 1;
                        q.push({ax, ay, az});
                    }
                }
            }
    g.ok = true;
    return g;
}

}  // namespace

CurveDomainResult curve_curvature_report_op(const Scene& s, const json& op) {
    const std::string name = curve_name(op);
    const NurbsCurve* c = curve_ptr(s, name);
    if (!c) return fail("curve_curvature_report: no curve '" + name + "'");
    const int n = samples_arg(op);
    const auto pts = sample_curve(*c, n);
    const CurvatureStats st = curvature_stats(pts, c->closed);
    return ok({{"curve", name},
               {"samples", n},
               {"closed", c->closed},
               {"length", curve_arc_length(*c)},
               {"max_curvature", st.max_k},
               {"mean_curvature", st.mean_k},
               {"min_radius_of_curvature", st.min_radius},
               {"max_turn_deg", st.max_turn_deg},
               {"cusps", st.cusps},
               {"worst_sample", st.worst_index},
               {"model", "circumcircle curvature of consecutive dense "
                         "samples of the exact NURBS evaluation; cusp = "
                         "turn > 150deg or vanishing step"}},
              "curve_curvature_report: '" + name + "' max curvature " +
                  std::to_string(st.max_k) + ", cusps " +
                  std::to_string(st.cusps));
}

CurveDomainResult curve_continuity_report_op(const Scene& s, const json& op) {
    const std::string name = curve_name(op);
    const NurbsCurve* c = curve_ptr(s, name);
    if (!c) return fail("curve_continuity_report: no curve '" + name + "'");
    // Interior distinct knots: multiplicity bounds continuity
    // (C^(degree-mult)); tangent jump measured across each.
    json knots = json::array();
    int breaks = 0;
    double max_jump = 0;
    const double u0 = nurbs_curve_u_min(*c), u1 = nurbs_curve_u_max(*c);
    const double eps = (u1 - u0) * 1e-6;
    for (size_t i = 0; i < c->knots.size();) {
        size_t j = i;
        while (j < c->knots.size() && c->knots[j] == c->knots[i]) j++;
        const double u = c->knots[i];
        const int mult = static_cast<int>(j - i);
        if (u > u0 && u < u1) {
            const D3 tl(nurbs_curve_tangent(*c, u - eps));
            const D3 tr(nurbs_curve_tangent(*c, u + eps));
            double jump = 0;
            if (len(tl) > 0 && len(tr) > 0)
                jump = std::acos(std::max(
                           -1.0, std::min(1.0, dot(unit(tl), unit(tr))))) *
                       180.0 / kPi;
            if (jump > 1.0) breaks++;
            max_jump = std::max(max_jump, jump);
            knots.push_back({{"u", u},
                             {"multiplicity", mult},
                             {"continuity_at_most", c->degree - mult},
                             {"tangent_jump_deg", jump}});
        }
        i = j;
    }
    double seam_jump = 0;
    if (c->closed) {
        const D3 tl(nurbs_curve_tangent(*c, u1 - eps));
        const D3 tr(nurbs_curve_tangent(*c, u0 + eps));
        if (len(tl) > 0 && len(tr) > 0)
            seam_jump = std::acos(std::max(
                            -1.0, std::min(1.0, dot(unit(tl), unit(tr))))) *
                        180.0 / kPi;
    }
    return ok({{"curve", name},
               {"degree", c->degree},
               {"closed", c->closed},
               {"interior_knots", knots},
               {"tangent_breaks", breaks},
               {"max_tangent_jump_deg", max_jump},
               {"seam_tangent_jump_deg", seam_jump},
               {"model", "multiplicity bounds continuity C^(degree-mult); "
                         "tangent jump measured across each interior knot"}},
              "curve_continuity_report: '" + name + "' " +
                  std::to_string(breaks) + " tangent breaks, max jump " +
                  std::to_string(max_jump) + "deg");
}

CurveDomainResult curve_self_intersection_report_op(const Scene& s,
                                                    const json& op) {
    const std::string name = curve_name(op);
    const NurbsCurve* c = curve_ptr(s, name);
    if (!c) return fail("curve_self_intersection_report: no curve '" + name + "'");
    int n = samples_arg(op, 256);
    auto p = sample_curve(*c, n);
    if (c->closed && p.size() > 2 && len(p.front() - p.back()) < 1e-9) {
        p.pop_back();
        n = static_cast<int>(p.size());
    }
    const double tol = num(op, "tolerance", 1e-6);
    if (!(tol > 0)) return fail("curve_self_intersection_report: tolerance must be positive");
    const int segs = c->closed ? n : n - 1;
    double min_dist = 1e300;
    int crossings = 0, worst_i = -1, worst_j = -1;
    auto seg_dist = [](D3 a, D3 b, D3 c2, D3 d) {
        // Sampled segment-segment distance (endpoints + closest
        // parameter solve); exact for crossing detection at tol.
        D3 u = b - a, v = d - c2, w = a - c2;
        const double A = dot(u, u), B = dot(u, v), C = dot(v, v),
                     D = dot(u, w), E = dot(v, w);
        const double den = A * C - B * B;
        double sc = den > 0 ? (B * E - C * D) / den : 0.0;
        double tc = den > 0 ? (A * E - B * D) / den : 0.0;
        sc = std::max(0.0, std::min(1.0, sc));
        tc = std::max(0.0, std::min(1.0, tc));
        return len((a + u * sc) - (c2 + v * tc));
    };
    for (int i = 0; i < segs; ++i)
        for (int j = i + 2; j < segs; ++j) {
            if (c->closed && i == 0 && j == segs - 1) continue;
            const double d = seg_dist(p[static_cast<size_t>(i)],
                                      p[static_cast<size_t>((i + 1) % n)],
                                      p[static_cast<size_t>(j)],
                                      p[static_cast<size_t>((j + 1) % n)]);
            if (d < min_dist) {
                min_dist = d;
                worst_i = i;
                worst_j = j;
            }
            if (d <= tol) crossings++;
        }
    return ok({{"curve", name},
               {"samples", n},
               {"tolerance", tol},
               {"crossings", crossings},
               {"min_nonadjacent_distance", min_dist == 1e300 ? 0.0 : min_dist},
               {"closest_segments", json::array({worst_i, worst_j})},
               {"self_intersecting", crossings > 0},
               {"model", "nonadjacent dense-sample segment distance; "
                         "crossing = distance <= declared tolerance"}},
              "curve_self_intersection_report: '" + name + "' " +
                  std::to_string(crossings) + " crossings, min distance " +
                  std::to_string(min_dist == 1e300 ? 0.0 : min_dist));
}

CurveDomainResult curve_parameterization_report_op(const Scene& s,
                                                   const json& op) {
    const std::string name = curve_name(op);
    const NurbsCurve* c = curve_ptr(s, name);
    if (!c) return fail("curve_parameterization_report: no curve '" + name + "'");
    const int n = samples_arg(op);
    const auto p = sample_curve(*c, n);
    double mn = 1e300, mx = 0, sum = 0;
    int cnt = 0;
    for (size_t i = 1; i < p.size(); ++i) {
        const double step = len(p[i] - p[i - 1]);
        mn = std::min(mn, step);
        mx = std::max(mx, step);
        sum += step;
        cnt++;
    }
    const double mean = cnt ? sum / cnt : 0;
    // Control polygon vs curve length: how much the polygon overstates.
    double poly = 0;
    for (size_t i = 1; i < c->points.size(); ++i)
        poly += len(D3(c->points[i]) - D3(c->points[i - 1]));
    const double length = curve_arc_length(*c);
    return ok({{"curve", name},
               {"samples", n},
               {"length", length},
               {"control_polygon_length", poly},
               {"polygon_overstatement", length > 0 ? poly / length : 0.0},
               {"min_step", mn == 1e300 ? 0.0 : mn},
               {"max_step", mx},
               {"mean_step", mean},
               {"step_uniformity_ratio", mn > 0 && mn < 1e299 ? mx / mn : 0.0},
               {"model", "equal-parameter sample steps; ratio 1 = arc-length "
                         "uniform parameterization"}},
              "curve_parameterization_report: '" + name + "' step ratio " +
                  std::to_string(mn > 0 && mn < 1e299 ? mx / mn : 0.0));
}

CurveDomainResult curve_tube_audit_op(const Scene& s, const json& op) {
    const std::string name = curve_name(op);
    const NurbsCurve* c = curve_ptr(s, name);
    if (!c) return fail("curve_tube_audit: no curve '" + name + "'");
    const double radius = num(op, "radius", 0.1);
    if (!(radius > 0)) return fail("curve_tube_audit: radius must be positive");
    const int n = samples_arg(op);
    const auto pts = sample_curve(*c, n);
    const CurvatureStats st = curvature_stats(pts, c->closed);
    const double length = curve_arc_length(*c);
    const bool safe = st.min_radius == 0 || radius < st.min_radius;
    return ok({{"curve", name},
               {"radius", radius},
               {"length", length},
               {"min_radius_of_curvature", st.min_radius},
               {"radius_headroom", st.min_radius - radius},
               {"self_intersection_risk", !safe},
               {"predicted_tube_volume", kPi * radius * radius * length},
               {"predicted_tube_area", 2 * kPi * radius * length},
               {"model", "tube self-intersects where radius >= local radius "
                         "of curvature; volume/area are the straight-tube "
                         "formulas at measured length (stated)"}},
              "curve_tube_audit: '" + name + "' radius " +
                  std::to_string(radius) + (safe ? " safe" : " RISKS self-intersection"));
}

CurveDomainResult curve_resample_op(Scene& s, const json& op) {
    const std::string name = curve_name(op);
    const NurbsCurve* c = curve_ptr(s, name);
    if (!c) return fail("curve_resample: no curve '" + name + "'");
    const int count = static_cast<int>(num(op, "points", 64));
    if (count < 2 || count > 8192)
        return fail("curve_resample: points must be 2..8192");
    const std::string out_name = str(op, "name_out", name + "_resampled");
    if (curve_ptr(s, out_name))
        return fail("curve_resample: a curve named '" + out_name + "' exists");
    const auto pts = arc_length_points(*c, count);
    if (pts.size() < 2) return fail("curve_resample: degenerate curve '" + name + "'");
    const auto dense = sample_curve(*c, 2048);
    const double dev = deviation_to_polyline(dense, pts, c->closed);
    const double src_len = curve_arc_length(*c);
    NurbsCurve out = polyline_curve(out_name, pts, c->closed);
    const double out_len = polyline_length(pts, c->closed);
    s.curves.push_back(std::move(out));
    return ok({{"curve", name},
               {"name_out", out_name},
               {"points", count},
               {"closed", c->closed},
               {"source_length", src_len},
               {"resampled_length", out_len},
               {"max_deviation", dev},
               {"model", "degree-1 curve through arc-length-uniform measured "
                         "points; deviation measured against dense source"}},
              "curve_resample: '" + out_name + "' " + std::to_string(count) +
                  " points, max deviation " + std::to_string(dev));
}

CurveDomainResult curve_fair_op(Scene& s, const json& op) {
    const std::string name = curve_name(op);
    NurbsCurve* c = curve_ptr(s, name);
    if (!c) return fail("curve_fair: no curve '" + name + "'");
    const int iterations = static_cast<int>(num(op, "iterations", 10));
    const double strength = num(op, "strength", 0.5);
    if (iterations < 1 || iterations > 1000)
        return fail("curve_fair: iterations must be 1..1000");
    if (!(strength > 0 && strength <= 1))
        return fail("curve_fair: strength must be in (0, 1]");
    const auto before_pts = sample_curve(*c, 512);
    const CurvatureStats before = curvature_stats(before_pts, c->closed);
    const double before_len = curve_arc_length(*c);
    std::vector<D3> ctrl;
    for (const Vec3& v : c->points) ctrl.emplace_back(v);
    double max_move = 0;
    const int m = static_cast<int>(ctrl.size());
    for (int it = 0; it < iterations; ++it) {
        std::vector<D3> next = ctrl;
        const int begin = c->closed ? 0 : 1;
        const int end = c->closed ? m : m - 1;
        for (int i = begin; i < end; ++i) {
            const D3 a = ctrl[static_cast<size_t>((i - 1 + m) % m)];
            const D3 b = ctrl[static_cast<size_t>((i + 1) % m)];
            const D3 target = (a + b) * 0.5;
            next[static_cast<size_t>(i)] =
                ctrl[static_cast<size_t>(i)] +
                (target - ctrl[static_cast<size_t>(i)]) * strength;
        }
        for (int i = 0; i < m; ++i)
            max_move = std::max(max_move, len(next[static_cast<size_t>(i)] -
                                              ctrl[static_cast<size_t>(i)]));
        ctrl = std::move(next);
    }
    for (int i = 0; i < m; ++i)
        c->points[static_cast<size_t>(i)] = ctrl[static_cast<size_t>(i)].to_vec3();
    const auto after_pts = sample_curve(*c, 512);
    const CurvatureStats after = curvature_stats(after_pts, c->closed);
    double dev = 0;
    for (size_t i = 0; i < before_pts.size(); ++i)
        dev = std::max(dev, len(after_pts[i] - before_pts[i]));
    return ok({{"curve", name},
               {"iterations", iterations},
               {"strength", strength},
               {"max_curvature_before", before.max_k},
               {"max_curvature_after", after.max_k},
               {"mean_curvature_before", before.mean_k},
               {"mean_curvature_after", after.mean_k},
               {"length_before", before_len},
               {"length_after", curve_arc_length(*c)},
               {"max_deviation", dev},
               {"model", "Laplacian fairing of control points, endpoints "
                         "pinned on open curves; deviation measured"}},
              "curve_fair: '" + name + "' max curvature " +
                  std::to_string(before.max_k) + " -> " +
                  std::to_string(after.max_k));
}

CurveDomainResult curve_endpoint_join_op(Scene& s, const json& op) {
    const std::string a_name = str(op, "curve", str(op, "target"));
    const std::string b_name = str(op, "other");
    const NurbsCurve* a = curve_ptr(s, a_name);
    const NurbsCurve* b = curve_ptr(s, b_name);
    if (!a) return fail("curve_endpoint_join: no curve '" + a_name + "'");
    if (!b) return fail("curve_endpoint_join: no curve '" + b_name + "'");
    if (a->closed || b->closed)
        return fail("curve_endpoint_join: closed curves have no free endpoint");
    const double tol = num(op, "tolerance", 0.1);
    if (!(tol > 0)) return fail("curve_endpoint_join: tolerance must be positive");
    const int count = static_cast<int>(num(op, "points", 64));
    if (count < 4 || count > 8192)
        return fail("curve_endpoint_join: points must be 4..8192");
    const std::string out_name = str(op, "name_out", a_name + "_joined");
    if (curve_ptr(s, out_name))
        return fail("curve_endpoint_join: a curve named '" + out_name + "' exists");
    // Four endpoint pairings; pick the smallest gap, orient b to match.
    const D3 a0(nurbs_curve_point(*a, nurbs_curve_u_min(*a)));
    const D3 a1(nurbs_curve_point(*a, nurbs_curve_u_max(*a)));
    const D3 b0(nurbs_curve_point(*b, nurbs_curve_u_min(*b)));
    const D3 b1(nurbs_curve_point(*b, nurbs_curve_u_max(*b)));
    struct Pairing { double gap; bool rev_a, rev_b; };
    const Pairing options[4] = {{len(a1 - b0), false, false},
                                {len(a1 - b1), false, true},
                                {len(a0 - b0), true, false},
                                {len(a0 - b1), true, true}};
    const Pairing* best = &options[0];
    for (const auto& o : options)
        if (o.gap < best->gap) best = &o;
    if (best->gap > tol)
        return fail("curve_endpoint_join: smallest endpoint gap " +
                    std::to_string(best->gap) + " exceeds tolerance " +
                    std::to_string(tol) + "; refusing a bad join");
    auto oriented = [&](const NurbsCurve& c, bool rev, int n) {
        auto pts = arc_length_points(c, n);
        if (rev) std::reverse(pts.begin(), pts.end());
        return pts;
    };
    auto pa = oriented(*a, best->rev_a, count / 2);
    auto pb = oriented(*b, best->rev_b, count - count / 2);
    const D3 ta = unit(pa.back() - pa[pa.size() - 2]);
    const D3 tb = unit(pb[1] - pb.front());
    const double tangent_deg =
        std::acos(std::max(-1.0, std::min(1.0, dot(ta, tb)))) * 180.0 / kPi;
    std::vector<D3> joined = pa;
    joined.insert(joined.end(), pb.begin(), pb.end());
    NurbsCurve out = polyline_curve(out_name, joined, false);
    s.curves.push_back(std::move(out));
    return ok({{"curve", a_name},
               {"other", b_name},
               {"name_out", out_name},
               {"gap", best->gap},
               {"tolerance", tol},
               {"tangent_angle_deg", tangent_deg},
               {"reversed_first", best->rev_a},
               {"reversed_second", best->rev_b},
               {"points", static_cast<int>(joined.size())},
               {"length", polyline_length(joined, false)},
               {"model", "degree-1 curve through arc-length points of both "
                         "sources; gap and tangent angle measured, join "
                         "refused beyond declared tolerance"}},
              "curve_endpoint_join: '" + out_name + "' gap " +
                  std::to_string(best->gap) + ", tangent " +
                  std::to_string(tangent_deg) + "deg");
}

namespace {
CurveDomainResult text_probe(const json& op, bool fit) {
    const std::string text = str(op, "text");
    if (text.empty())
        return fail(std::string(fit ? "text_fit_report" : "text_layout_report") +
                    " needs 'text'");
    std::string font = str(op, "font");
    if (font.empty()) font = text_default_font();
    if (font.empty())
        return fail("text probe: no TrueType font found on this host; pass 'font'");
    const double size = num(op, "size", 1.0);
    const double depth = num(op, "depth", 0.2);
    Mesh mesh;
    TextStats stats;
    std::string err;
    if (!text_build_mesh(text, font, size, depth, mesh, stats, err))
        return fail(std::string(fit ? "text_fit_report: " : "text_layout_report: ") + err);
    const double width = stats.hi.x - stats.lo.x;
    const double height = stats.hi.y - stats.lo.y;
    json data = {{"text", text},
                 {"font", stats.font_path},
                 {"glyphs", stats.glyphs},
                 {"missing_glyphs", stats.missing},
                 {"advance", stats.advance},
                 {"cap_height", stats.cap_height},
                 {"width", width},
                 {"height", height},
                 {"triangles", stats.triangles},
                 {"volume", stats.volume},
                 {"watertight", stats.watertight},
                 {"local_min", j3(D3(stats.lo))},
                 {"local_max", j3(D3(stats.hi))},
                 {"model", "real extruded mesh built in memory and discarded; "
                           "nothing added to the scene"}};
    if (fit) {
        const double box_w = num(op, "box_width", 0);
        const double box_h = num(op, "box_height", 0);
        if (!(box_w > 0) && !(box_h > 0))
            return fail("text_fit_report needs box_width and/or box_height");
        double scale = 1e300;
        if (box_w > 0 && width > 0) scale = std::min(scale, box_w / width);
        if (box_h > 0 && height > 0) scale = std::min(scale, box_h / height);
        data["box_width"] = box_w;
        data["box_height"] = box_h;
        data["fits_at_declared_size"] =
            (box_w <= 0 || width <= box_w) && (box_h <= 0 || height <= box_h);
        data["fit_scale"] = scale;
        data["fit_size"] = size * scale;
        data["overflow_width"] = box_w > 0 ? std::max(0.0, width - box_w) : 0.0;
        data["overflow_height"] = box_h > 0 ? std::max(0.0, height - box_h) : 0.0;
    }
    return ok(data, std::string(fit ? "text_fit_report" : "text_layout_report") +
                        ": \"" + text + "\" advance " +
                        std::to_string(stats.advance) + ", missing " +
                        std::to_string(stats.missing));
}
}  // namespace

CurveDomainResult text_layout_report_op(const Scene&, const json& op) {
    return text_probe(op, false);
}
CurveDomainResult text_fit_report_op(const Scene&, const json& op) {
    return text_probe(op, true);
}

CurveDomainResult metaball_topology_report_op(const Scene& s, const json& op) {
    const std::string name = str(op, "set", str(op, "target"));
    const MetaballSet* set = set_ptr(s, name);
    if (!set) return fail("metaball_topology_report: no set '" + name + "'");
    const int res = std::max(8, std::min(128, static_cast<int>(num(op, "resolution", 48))));
    const FieldGrid g = measure_field(*set, set->threshold, res);
    if (!g.ok) return fail("metaball_topology_report: set '" + name + "' has no positive ball");
    int positive = 0, negative = 0;
    for (const auto& b : set->balls) (b.strength > 0 ? positive : negative)++;
    return ok({{"set", name},
               {"balls", static_cast<int>(set->balls.size())},
               {"positive_balls", positive},
               {"negative_balls", negative},
               {"threshold", set->threshold},
               {"resolution", res},
               {"cell_size", g.cell},
               {"volume", g.volume},
               {"components", g.components},
               {"centroid", j3(g.centroid)},
               {"model", "grid measurement of the analytic field at "
                         "threshold; components are 6-connected inside cells"}},
              "metaball_topology_report: '" + name + "' volume " +
                  std::to_string(g.volume) + ", " +
                  std::to_string(g.components) + " components");
}

CurveDomainResult metaball_blend_report_op(const Scene& s, const json& op) {
    const std::string name = str(op, "set", str(op, "target"));
    const MetaballSet* set = set_ptr(s, name);
    if (!set) return fail("metaball_blend_report: no set '" + name + "'");
    json pairs = json::array();
    int merged = 0, separate = 0;
    for (size_t i = 0; i < set->balls.size(); ++i)
        for (size_t j = i + 1; j < set->balls.size(); ++j) {
            const auto& A = set->balls[i];
            const auto& B = set->balls[j];
            if (A.strength <= 0 || B.strength <= 0) continue;
            const D3 ca(A.center), cb(B.center);
            const double dist = len(cb - ca);
            // Minimum field along the centre segment: the saddle that
            // decides whether the isosurface bridges the pair.
            double saddle = 1e300;
            for (int t = 0; t <= 64; ++t) {
                const D3 p = ca + (cb - ca) * (double(t) / 64.0);
                saddle = std::min(saddle, metaball_field(*set, p.to_vec3()));
            }
            const bool bridges = saddle >= set->threshold;
            bridges ? merged++ : separate++;
            pairs.push_back({{"a", static_cast<int>(i)},
                             {"b", static_cast<int>(j)},
                             {"distance", dist},
                             {"saddle_field", saddle},
                             {"threshold", set->threshold},
                             {"bridges", bridges}});
        }
    return ok({{"set", name},
               {"pairs", pairs},
               {"bridging_pairs", merged},
               {"separate_pairs", separate},
               {"model", "saddle = minimum analytic field along the centre "
                         "segment; bridges when saddle >= threshold"}},
              "metaball_blend_report: '" + name + "' " +
                  std::to_string(merged) + " bridging, " +
                  std::to_string(separate) + " separate");
}

CurveDomainResult metaball_threshold_solve_op(Scene& s, const json& op) {
    const std::string name = str(op, "set", str(op, "target"));
    MetaballSet* set = set_ptr(s, name);
    if (!set) return fail("metaball_threshold_solve: no set '" + name + "'");
    const double target = num(op, "target_volume", 0);
    if (!(target > 0))
        return fail("metaball_threshold_solve needs positive target_volume");
    const int res = std::max(8, std::min(96, static_cast<int>(num(op, "resolution", 40))));
    double max_strength = 0;
    for (const auto& b : set->balls) max_strength += std::max(0.0, double(b.strength));
    if (max_strength <= 0)
        return fail("metaball_threshold_solve: no positive ball in '" + name + "'");
    const double before_t = set->threshold;
    const FieldGrid before = measure_field(*set, before_t, res);
    double lo = 1e-6, hi = max_strength;
    if (measure_field(*set, lo, res).volume < target)
        return fail("metaball_threshold_solve: target volume " +
                    std::to_string(target) + " exceeds the field's reach");
    for (int it = 0; it < 40; ++it) {
        const double mid = 0.5 * (lo + hi);
        if (measure_field(*set, mid, res).volume > target)
            lo = mid;
        else
            hi = mid;
    }
    const double solved = 0.5 * (lo + hi);
    const FieldGrid after = measure_field(*set, solved, res);
    if (boolean(op, "apply", true)) set->threshold = static_cast<float>(solved);
    return ok({{"set", name},
               {"target_volume", target},
               {"threshold_before", before_t},
               {"threshold_solved", solved},
               {"volume_before", before.volume},
               {"volume_achieved", after.volume},
               {"volume_error", after.volume - target},
               {"components", after.components},
               {"resolution", res},
               {"applied", boolean(op, "apply", true)},
               {"model", "bisection on grid-measured volume vs threshold; "
                         "achieved volume is the grid measurement"}},
              "metaball_threshold_solve: '" + name + "' threshold " +
                  std::to_string(before_t) + " -> " + std::to_string(solved) +
                  ", volume " + std::to_string(after.volume));
}

CurveDomainResult cloud_mass_report_op(const Scene& s, const json& op) {
    const std::string name = str(op, "cloud", str(op, "target"));
    const CloudVolume* c = cloud_ptr(s, name);
    if (!c) return fail("cloud_mass_report: no cloud '" + name + "'");
    const int grid = std::max(4, std::min(64, static_cast<int>(num(op, "grid", 24))));
    const D3 center(c->center), size(c->size);
    const double cell_vol = (size.x * size.y * size.z) / (grid * grid * grid);
    double mass = 0, peak = 0;
    D3 moment;
    int above_half = 0, cells = 0;
    for (int z = 0; z < grid; ++z)
        for (int y = 0; y < grid; ++y)
            for (int x = 0; x < grid; ++x) {
                const D3 p{center.x - size.x / 2 + size.x * (x + 0.5) / grid,
                           center.y - size.y / 2 + size.y * (y + 0.5) / grid,
                           center.z - size.z / 2 + size.z * (z + 0.5) / grid};
                const double sigma = cloud_density(*c, p.to_vec3());
                mass += sigma * cell_vol;
                moment = moment + p * (sigma * cell_vol);
                peak = std::max(peak, sigma);
                if (sigma >= 0.5 * c->density) above_half++;
                cells++;
            }
    const D3 centroid = mass > 0 ? moment * (1.0 / mass) : center;
    return ok({{"cloud", name},
               {"grid", grid},
               {"integrated_extinction", mass},
               {"mean_density", cloud_mean_density(*c)},
               {"peak_density", peak},
               {"centroid", j3(centroid)},
               {"centroid_offset", len(centroid - center)},
               {"coverage_above_half_density",
                cells ? double(above_half) / cells : 0.0},
               {"model", "grid integral of the analytic extinction field; "
                         "centroid is extinction-weighted"}},
              "cloud_mass_report: '" + name + "' integrated extinction " +
                  std::to_string(mass));
}

namespace {
json domain_issues(const Scene& s) {
    json issues = json::array();
    for (const auto& c : s.curves) {
        const auto pts = sample_curve(c, 256);
        const CurvatureStats st = curvature_stats(pts, c.closed);
        if (st.cusps > 0)
            issues.push_back({{"kind", "curve_cusps"}, {"curve", c.name},
                              {"cusps", st.cusps}});
        if (curve_arc_length(c) <= 0)
            issues.push_back({{"kind", "degenerate_curve"}, {"curve", c.name}});
        std::string err;
        if (!nurbs_validate_curve(c, err))
            issues.push_back({{"kind", "invalid_curve"}, {"curve", c.name},
                              {"reason", err}});
    }
    for (const auto& m : s.metaballs) {
        const FieldGrid g = measure_field(m, m.threshold, 32);
        if (!g.ok || g.volume <= 0)
            issues.push_back({{"kind", "empty_metaball_surface"}, {"set", m.name}});
        else if (g.components > 1)
            issues.push_back({{"kind", "disconnected_metaball_surface"},
                              {"set", m.name}, {"components", g.components}});
    }
    for (const auto& c : s.clouds)
        if (cloud_mean_density(c) <= 0)
            issues.push_back({{"kind", "empty_cloud"}, {"cloud", c.name}});
    return issues;
}
}  // namespace

CurveDomainResult curve_domain_audit_op(const Scene& s, const json&) {
    json issues = domain_issues(s);
    return ok({{"curves", static_cast<int>(s.curves.size())},
               {"metaball_sets", static_cast<int>(s.metaballs.size())},
               {"clouds", static_cast<int>(s.clouds.size())},
               {"issues", issues},
               {"issue_count", static_cast<int>(issues.size())},
               {"healthy", issues.empty()},
               {"model", "composed judgement over curve cusps/validity, "
                         "metaball surface components, cloud density"}},
              "curve_domain_audit: " + std::to_string(issues.size()) + " issues");
}

CurveDomainResult curve_domain_repair_pass_op(Scene& s, const json& op) {
    const json before = domain_issues(s);
    json actions = json::array();
    // Fair cusped curves gently; empty metaball surfaces get their
    // threshold lowered to half the peak centre field (measured).
    for (auto& c : s.curves) {
        const auto pts = sample_curve(c, 256);
        if (curvature_stats(pts, c.closed).cusps > 0) {
            json fair = {{"curve", c.name}, {"iterations", 20}, {"strength", 0.5}};
            CurveDomainResult r = curve_fair_op(s, fair);
            actions.push_back({{"action", "curve_fair"}, {"curve", c.name},
                               {"ok", r.ok}});
        }
    }
    for (auto& m : s.metaballs) {
        const FieldGrid g = measure_field(m, m.threshold, 32);
        if (!g.ok || g.volume <= 0) {
            double peak = 0;
            for (const auto& b : m.balls)
                peak = std::max(peak, metaball_field(m, b.center));
            if (peak > 0) {
                const double old = m.threshold;
                m.threshold = static_cast<float>(peak * 0.5);
                actions.push_back({{"action", "threshold_lowered"},
                                   {"set", m.name},
                                   {"threshold_before", old},
                                   {"threshold_after", m.threshold}});
            }
        }
    }
    (void)op;
    const json after = domain_issues(s);
    return ok({{"issues_before", static_cast<int>(before.size())},
               {"issues_after", static_cast<int>(after.size())},
               {"actions", actions},
               {"remaining_issues", after},
               {"model", "fairs cusped curves, lowers empty-surface "
                         "thresholds to half measured peak field; "
                         "disconnected surfaces are named, not merged"}},
              "curve_domain_repair_pass: issues " +
                  std::to_string(before.size()) + " -> " +
                  std::to_string(after.size()));
}

}  // namespace kiln
