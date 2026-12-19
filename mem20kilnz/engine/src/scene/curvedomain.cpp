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

// ---------------------------------------------------------------------------
// v8 slice 7 — curves/text/metaballs round 2.
//
// Second pass over the re-audit's 14 remaining strong+possible
// candidates in this domain, inspected against the v7 slice 8
// surface (16 ops) and v8 slice 4 loft/tube. Most candidates were
// already struck in v7 and stay struck (recorded in TODO.md):
// convert_to/from_particle_system (groom family owns strands),
// add_bezier/pen/curve.pen (drawing gestures), spline_type_set
// (Kilnz curves are NURBS; continuity is measured), lattice
// make_regular (no lattice object; parameterization/resample own
// uniformity), curve.delete/curves.delete (selection CRUD),
// sculptmode_toggle (modal UI), radius_set (no per-point radius
// storage; tube audit/sweep measure radius safety). Two candidates
// deepen instead of duplicating: make_segment (endpoint_join joins
// two curves; curve_close_solve closes one curve against its own
// measured gap/seam) and tilt_clear (no stored tilt; frame_report
// measures parallel-transport holonomy and declared-twist closure
// mismatch). Around those, the measurable territory v7 did not
// cover: torsion/planarity, two-curve proximity/Hausdorff, text
// wrapping and depth-for-volume solving, metaball surface
// area/sphericity and negative-ball carving, cloud ray
// transmittance, declared-parameter split/simplify edits with
// measured deviation, metaball centroid placement, and composed
// round-2 audit/repair. No scene layout change.
// ---------------------------------------------------------------------------
namespace {

double point_seg_dist(D3 p, D3 a, D3 b) {
    const D3 ab = b - a;
    const double l2 = dot(ab, ab);
    double t = l2 > 0 ? dot(p - a, ab) / l2 : 0.0;
    t = std::max(0.0, std::min(1.0, t));
    return len(p - (a + ab * t));
}

// Closest points between two segments (standard parameter solve
// with clamping iterated once so endpoints are exact).
double seg_seg_closest(D3 a, D3 b, D3 c, D3 d, D3& pa, D3& pb) {
    const D3 u = b - a, v = d - c, w = a - c;
    const double A = dot(u, u), B = dot(u, v), C = dot(v, v);
    const double D = dot(u, w), E = dot(v, w);
    const double den = A * C - B * B;
    double sc = den > 1e-18 ? (B * E - C * D) / den : 0.0;
    double tc = den > 1e-18 ? (A * E - B * D) / den : 0.0;
    for (int it = 0; it < 2; ++it) {
        sc = std::max(0.0, std::min(1.0, sc));
        tc = C > 0 ? std::max(0.0, std::min(1.0, (E + B * sc) / C)) : 0.0;
        sc = A > 0 ? std::max(0.0, std::min(1.0, (B * tc - D) / A)) : 0.0;
    }
    pa = a + u * sc;
    pb = c + v * tc;
    return len(pa - pb);
}

// Eigenvalues of a symmetric 3x3 by cyclic Jacobi rotation.
std::array<double, 3> sym_eigenvalues(double m[3][3]) {
    double a[3][3];
    for (int i = 0; i < 3; ++i)
        for (int j = 0; j < 3; ++j) a[i][j] = m[i][j];
    for (int sweep = 0; sweep < 50; ++sweep) {
        const double off = std::sqrt(a[0][1] * a[0][1] + a[0][2] * a[0][2] +
                                     a[1][2] * a[1][2]);
        if (off < 1e-15) break;
        const int pairs[3][2] = {{0, 1}, {0, 2}, {1, 2}};
        for (auto& pr : pairs) {
            const int p = pr[0], q = pr[1];
            if (std::fabs(a[p][q]) < 1e-18) continue;
            const double theta = 0.5 * std::atan2(2.0 * a[p][q],
                                                  a[q][q] - a[p][p]);
            const double cs = std::cos(theta), sn = std::sin(theta);
            for (int k = 0; k < 3; ++k) {
                const double akp = a[k][p], akq = a[k][q];
                a[k][p] = cs * akp - sn * akq;
                a[k][q] = sn * akp + cs * akq;
            }
            for (int k = 0; k < 3; ++k) {
                const double apk = a[p][k], aqk = a[q][k];
                a[p][k] = cs * apk - sn * aqk;
                a[q][k] = sn * apk + cs * aqk;
            }
        }
    }
    std::array<double, 3> ev{a[0][0], a[1][1], a[2][2]};
    std::sort(ev.begin(), ev.end(), [](double x, double y) { return x > y; });
    return ev;
}

struct TorsionStats {
    double mean = 0, max_abs = 0, total_twist_deg = 0;
    int sign_changes = 0, measured = 0;
};
TorsionStats torsion_stats(const std::vector<D3>& pts, bool closed) {
    // tau = det(r1, r2, r3) / |r1 x r2|^2 (derivatives wrt arc
    // length) by central differences over a window of n/64 stations
    // (stated smoothing; a degree-1 helix then measures its
    // analytic torsion instead of vertex spikes).
    TorsionStats st;
    const int n = static_cast<int>(pts.size());
    if (n < 16) return st;
    double total = 0;
    const int segs = closed ? n : n - 1;
    for (int i = 0; i < segs; ++i)
        total += len(pts[static_cast<size_t>((i + 1) % n)] -
                     pts[static_cast<size_t>(i)]);
    if (total <= 0) return st;
    const double ds = total / segs;
    const int w = std::max(2, n / 64);
    const double h = w * ds;
    auto at = [&](int i) {
        if (closed) return pts[static_cast<size_t>(((i % n) + n) % n)];
        return pts[static_cast<size_t>(std::max(0, std::min(n - 1, i)))];
    };
    double sum = 0;
    int prev_sign = 0;
    const int begin = closed ? 0 : 2 * w;
    const int end = closed ? n : n - 2 * w;
    for (int i = begin; i < end; ++i) {
        const D3 r1 = (at(i + w) - at(i - w)) * (1.0 / (2.0 * h));
        const D3 r2 = (at(i + w) - at(i) * 2.0 + at(i - w)) * (1.0 / (h * h));
        const D3 r3 = (at(i + 2 * w) - at(i + w) * 2.0 + at(i - w) * 2.0 -
                       at(i - 2 * w)) *
                      (1.0 / (2.0 * h * h * h));
        const D3 cr = cross(r1, r2);
        const double den = dot(cr, cr);
        if (den < 1e-12) continue;  // locally straight: torsion undefined
        const double tau = dot(cr, r3) / den;
        sum += tau;
        st.measured++;
        st.max_abs = std::max(st.max_abs, std::fabs(tau));
        st.total_twist_deg += tau * ds * 180.0 / kPi;
        const int sign = tau > 1e-9 ? 1 : (tau < -1e-9 ? -1 : 0);
        if (sign != 0 && prev_sign != 0 && sign != prev_sign)
            st.sign_changes++;
        if (sign != 0) prev_sign = sign;
    }
    st.mean = st.measured ? sum / st.measured : 0.0;
    return st;
}

struct FrameStats {
    double holonomy_deg = 0, max_correction_deg = 0;
    int frenet_flips = 0, stations = 0;
};
FrameStats frame_stats(const NurbsCurve& c, int stations) {
    FrameStats st;
    auto pts = arc_length_points(c, stations);
    if (pts.size() < 3) return st;
    st.stations = static_cast<int>(pts.size());
    const int n = static_cast<int>(pts.size());
    const int segs = c.closed ? n : n - 1;
    std::vector<D3> tang;
    for (int i = 0; i < segs; ++i)
        tang.push_back(unit(pts[static_cast<size_t>((i + 1) % n)] -
                            pts[static_cast<size_t>(i)]));
    // Initial normal: axis least aligned with the first tangent.
    D3 seed{1, 0, 0};
    if (std::fabs(dot(seed, tang[0])) > 0.9) seed = {0, 1, 0};
    D3 normal = unit(seed - tang[0] * dot(seed, tang[0]));
    const D3 initial = normal;
    for (int i = 1; i < segs; ++i) {
        const D3 t = tang[static_cast<size_t>(i)];
        D3 moved = normal - t * dot(normal, t);
        if (len(moved) < 1e-12) continue;
        moved = unit(moved);
        const double corr = std::acos(std::max(
                                -1.0, std::min(1.0, dot(normal, moved)))) *
                            180.0 / kPi;
        st.max_correction_deg = std::max(st.max_correction_deg, corr);
        normal = moved;
    }
    if (c.closed) {
        const D3 t = tang[0];
        D3 moved = normal - t * dot(normal, t);
        if (len(moved) > 1e-12) {
            moved = unit(moved);
            st.holonomy_deg =
                std::atan2(dot(cross(initial, moved), t),
                           dot(initial, moved)) * 180.0 / kPi;
        }
    }
    // Frenet binormal flips: successive binormals turning > 90deg.
    D3 prev_binorm;
    bool have_prev = false;
    for (int i = 0; i < segs; ++i) {
        const D3 cr = cross(tang[static_cast<size_t>(i)],
                            tang[static_cast<size_t>((i + 1) % segs)]);
        if (len(cr) < 1e-9) continue;
        const D3 b = unit(cr);
        if (have_prev && dot(prev_binorm, b) < 0) st.frenet_flips++;
        prev_binorm = b;
        have_prev = true;
    }
    return st;
}

// Detailed field grid: volume, staircase + gradient-corrected
// surface area, centroid, components, inside bbox.
struct FieldDetail {
    bool ok = false;
    double volume = 0, area_staircase = 0, area_corrected = 0, cell = 0;
    int components = 0, inside_cells = 0;
    D3 centroid, lo, hi;
};
FieldDetail measure_field_detail(const MetaballSet& set, int res) {
    FieldDetail g;
    Vec3 blo, bhi;
    if (!metaball_bounds(set, blo, bhi)) return g;
    const D3 dlo(blo), dhi(bhi);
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
    auto center = [&](int x, int y, int z) {
        return D3{dlo.x + (x + 0.5) * g.cell, dlo.y + (y + 0.5) * g.cell,
                  dlo.z + (z + 0.5) * g.cell};
    };
    D3 sum;
    bool first = true;
    for (int z = 0; z < nz; ++z)
        for (int y = 0; y < ny; ++y)
            for (int x = 0; x < nx; ++x) {
                const D3 p = center(x, y, z);
                if (metaball_field(set, p.to_vec3()) >= set.threshold) {
                    inside[idx(x, y, z)] = 1;
                    g.inside_cells++;
                    sum = sum + p;
                    if (first) { g.lo = p; g.hi = p; first = false; }
                    g.lo.x = std::min(g.lo.x, p.x);
                    g.lo.y = std::min(g.lo.y, p.y);
                    g.lo.z = std::min(g.lo.z, p.z);
                    g.hi.x = std::max(g.hi.x, p.x);
                    g.hi.y = std::max(g.hi.y, p.y);
                    g.hi.z = std::max(g.hi.z, p.z);
                }
            }
    g.volume = g.inside_cells * g.cell * g.cell * g.cell;
    if (g.inside_cells) g.centroid = sum * (1.0 / g.inside_cells);
    const int dirs[6][3] = {{1,0,0},{-1,0,0},{0,1,0},{0,-1,0},{0,0,1},{0,0,-1}};
    for (int z = 0; z < nz; ++z)
        for (int y = 0; y < ny; ++y)
            for (int x = 0; x < nx; ++x) {
                if (!inside[idx(x, y, z)]) continue;
                int boundary_faces = 0;
                for (auto& d : dirs) {
                    const int ax = x + d[0], ay = y + d[1], az = z + d[2];
                    if (ax < 0 || ay < 0 || az < 0 || ax >= nx || ay >= ny ||
                        az >= nz || !inside[idx(ax, ay, az)])
                        boundary_faces++;
                }
                if (!boundary_faces) continue;
                g.area_staircase += boundary_faces * g.cell * g.cell;
                // Staircase overstates a tilted patch by the L1 norm
                // of its unit normal; the analytic gradient gives
                // that normal, so divide it back out (stated model).
                const D3 grad(metaball_gradient(set, center(x, y, z).to_vec3()));
                const double gl = len(grad);
                double l1 = 1.0;
                if (gl > 0) {
                    const D3 nn = grad * (1.0 / gl);
                    l1 = std::fabs(nn.x) + std::fabs(nn.y) + std::fabs(nn.z);
                }
                g.area_corrected +=
                    boundary_faces * g.cell * g.cell / std::max(1.0, l1);
            }
    std::vector<char> seen(inside.size(), 0);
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

double sphericity(double volume, double area) {
    if (volume <= 0 || area <= 0) return 0.0;
    return std::pow(kPi, 1.0 / 3.0) * std::pow(6.0 * volume, 2.0 / 3.0) /
           area;
}

// Resolve font + measure one text string with the real builder.
bool measure_text(const json& op, const std::string& text, double size,
                  double depth, TextStats& stats, std::string& err) {
    std::string font = str(op, "font");
    if (font.empty()) font = text_default_font();
    if (font.empty()) {
        err = "no TrueType font found on this host; pass 'font'";
        return false;
    }
    Mesh mesh;
    return text_build_mesh(text, font, size, depth, mesh, stats, err);
}

// Arc-length points between two arc positions on the curve.
std::vector<D3> arc_span_points(const NurbsCurve& c, double from, double to,
                                int count) {
    const std::vector<D3> dense = sample_curve(c, 4096);
    std::vector<double> cum(dense.size(), 0.0);
    for (size_t i = 1; i < dense.size(); ++i)
        cum[i] = cum[i - 1] + len(dense[i] - dense[i - 1]);
    std::vector<D3> out;
    if (count < 2 || to <= from) return out;
    size_t seg = 1;
    for (int i = 0; i < count; ++i) {
        const double target = from + (to - from) * double(i) / double(count - 1);
        while (seg + 1 < dense.size() && cum[seg] < target) seg++;
        const double span = cum[seg] - cum[seg - 1];
        const double t = span > 0 ? (target - cum[seg - 1]) / span : 0.0;
        out.push_back(dense[seg - 1] + (dense[seg] - dense[seg - 1]) * t);
    }
    return out;
}

json round2_issues(const Scene& s, const json& op) {
    json issues = json::array();
    const double near_tol = num(op, "near_tolerance", 0.01);
    const double close_tol = num(op, "close_tolerance", 0.5);
    const double holonomy_tol = num(op, "holonomy_tolerance_deg", 30.0);
    // Curve pairs closer than the declared near tolerance.
    for (size_t i = 0; i < s.curves.size(); ++i)
        for (size_t j = i + 1; j < s.curves.size(); ++j) {
            const auto pa = sample_curve(s.curves[i], 128);
            const auto pb = sample_curve(s.curves[j], 128);
            double best = 1e300;
            for (size_t a = 1; a < pa.size(); ++a)
                for (size_t b = 1; b < pb.size(); ++b) {
                    D3 x, y;
                    best = std::min(best, seg_seg_closest(pa[a - 1], pa[a],
                                                          pb[b - 1], pb[b],
                                                          x, y));
                }
            if (best <= near_tol)
                issues.push_back({{"kind", "curve_pair_near_touch"},
                                  {"curve", s.curves[i].name},
                                  {"other", s.curves[j].name},
                                  {"min_distance", best}});
        }
    for (const auto& c : s.curves) {
        if (!c.closed) {
            const D3 a(nurbs_curve_point(c, nurbs_curve_u_min(c)));
            const D3 b(nurbs_curve_point(c, nurbs_curve_u_max(c)));
            const double gap = len(b - a);
            if (gap > 1e-9 && gap <= close_tol)
                issues.push_back({{"kind", "unclosed_small_gap"},
                                  {"curve", c.name},
                                  {"gap", gap}});
        } else {
            const FrameStats fs = frame_stats(c, 256);
            if (std::fabs(fs.holonomy_deg) > holonomy_tol)
                issues.push_back({{"kind", "frame_holonomy_mismatch"},
                                  {"curve", c.name},
                                  {"holonomy_deg", fs.holonomy_deg}});
        }
    }
    for (const auto& m : s.metaballs) {
        const FieldDetail g = measure_field_detail(m, 32);
        if (!g.ok || g.volume <= 0) continue;
        const double sph = sphericity(g.volume, g.area_corrected);
        if (sph > 0 && sph < 0.5)
            issues.push_back({{"kind", "metaball_low_sphericity"},
                              {"set", m.name},
                              {"sphericity", sph}});
        bool has_negative = false;
        for (const auto& b : m.balls) has_negative = has_negative || b.strength < 0;
        if (has_negative) {
            MetaballSet positives = m;
            positives.balls.clear();
            for (const auto& b : m.balls)
                if (b.strength > 0) positives.balls.push_back(b);
            const FieldDetail pg = measure_field_detail(positives, 32);
            if (pg.volume > 0 && (pg.volume - g.volume) / pg.volume > 0.5)
                issues.push_back(
                    {{"kind", "metaball_heavy_carve"},
                     {"set", m.name},
                     {"carve_fraction", (pg.volume - g.volume) / pg.volume}});
        }
    }
    for (const auto& c : s.clouds) {
        const D3 center(c.center), size(c.size);
        const double diag = len(size);
        const D3 origin = center - D3{0, 0, 1} * (diag + 1.0);
        const double tau = cloud_optical_depth(
            c, origin.to_vec3(), Vec3{0, 0, 1},
            static_cast<float>(2.0 * (diag + 1.0)), 128);
        if (tau > 5.0)
            issues.push_back({{"kind", "cloud_opaque_centre_ray"},
                              {"cloud", c.name},
                              {"optical_depth", tau},
                              {"transmittance", std::exp(-tau)}});
    }
    return issues;
}

}  // namespace

CurveDomainResult curve_torsion_report_op(const Scene& s, const json& op) {
    const std::string name = curve_name(op);
    const NurbsCurve* c = curve_ptr(s, name);
    if (!c) return fail("curve_torsion_report: no curve '" + name + "'");
    const int n = samples_arg(op);
    auto pts = arc_length_points(*c, n);
    if (pts.size() < 4)
        return fail("curve_torsion_report: degenerate curve '" + name + "'");
    const TorsionStats ts = torsion_stats(pts, c->closed);
    // Planarity from the sample covariance spectrum.
    D3 centroid;
    for (const D3& p : pts) centroid = centroid + p;
    centroid = centroid * (1.0 / static_cast<double>(pts.size()));
    double cov[3][3] = {};
    for (const D3& p : pts) {
        const double d[3] = {p.x - centroid.x, p.y - centroid.y,
                             p.z - centroid.z};
        for (int i = 0; i < 3; ++i)
            for (int j = 0; j < 3; ++j) cov[i][j] += d[i] * d[j];
    }
    const auto ev = sym_eigenvalues(cov);
    const double planarity =
        ev[0] > 0 ? 1.0 - std::sqrt(std::max(0.0, ev[2]) / ev[0]) : 1.0;
    return ok({{"curve", name},
               {"samples", n},
               {"closed", c->closed},
               {"length", curve_arc_length(*c)},
               {"mean_torsion", ts.mean},
               {"max_abs_torsion", ts.max_abs},
               {"total_twist_deg", ts.total_twist_deg},
               {"torsion_sign_changes", ts.sign_changes},
               {"measured_steps", ts.measured},
               {"planarity", planarity},
               {"covariance_eigenvalues",
                json::array({ev[0], ev[1], ev[2]})},
               {"model", "torsion by central-difference derivatives "
                         "over an n/64-station window on arc-uniform samples; "
                         "planarity = 1 - sqrt(lambda_min/lambda_max) "
                         "of the sample covariance (1 = planar)"}},
              "curve_torsion_report: '" + name + "' mean torsion " +
                  std::to_string(ts.mean) + ", planarity " +
                  std::to_string(planarity));
}

CurveDomainResult curve_proximity_report_op(const Scene& s, const json& op) {
    const std::string a_name = curve_name(op);
    const std::string b_name = str(op, "other");
    const NurbsCurve* a = curve_ptr(s, a_name);
    const NurbsCurve* b = curve_ptr(s, b_name);
    if (!a) return fail("curve_proximity_report: no curve '" + a_name + "'");
    if (!b) return fail("curve_proximity_report: no curve '" + b_name + "'");
    if (a_name == b_name)
        return fail("curve_proximity_report: curve and other must differ "
                    "(self distance is curve_self_intersection_report)");
    const int n = samples_arg(op, 256);
    const auto pa = sample_curve(*a, n);
    const auto pb = sample_curve(*b, n);
    double best = 1e300;
    D3 best_a, best_b;
    for (size_t i = 1; i < pa.size(); ++i)
        for (size_t j = 1; j < pb.size(); ++j) {
            D3 x, y;
            const double d = seg_seg_closest(pa[i - 1], pa[i], pb[j - 1],
                                             pb[j], x, y);
            if (d < best) { best = d; best_a = x; best_b = y; }
        }
    auto hausdorff_one_way = [](const std::vector<D3>& from,
                                const std::vector<D3>& to) {
        double worst = 0;
        for (const D3& p : from) {
            double nearest = 1e300;
            for (size_t j = 1; j < to.size(); ++j)
                nearest = std::min(nearest, point_seg_dist(p, to[j - 1], to[j]));
            worst = std::max(worst, nearest);
        }
        return worst;
    };
    const double hab = hausdorff_one_way(pa, pb);
    const double hba = hausdorff_one_way(pb, pa);
    const double tol = num(op, "tolerance", 1e-6);
    if (!(tol > 0))
        return fail("curve_proximity_report: tolerance must be positive");
    return ok({{"curve", a_name},
               {"other", b_name},
               {"samples", n},
               {"min_distance", best},
               {"closest_on_curve", j3(best_a)},
               {"closest_on_other", j3(best_b)},
               {"hausdorff_distance", std::max(hab, hba)},
               {"hausdorff_curve_to_other", hab},
               {"hausdorff_other_to_curve", hba},
               {"tolerance", tol},
               {"touching", best <= tol},
               {"model", "segment-segment closest distance and sampled "
                         "Hausdorff distance on dense samples of both "
                         "exact evaluations"}},
              "curve_proximity_report: '" + a_name + "' to '" + b_name +
                  "' min distance " + std::to_string(best));
}

CurveDomainResult curve_frame_report_op(const Scene& s, const json& op) {
    const std::string name = curve_name(op);
    const NurbsCurve* c = curve_ptr(s, name);
    if (!c) return fail("curve_frame_report: no curve '" + name + "'");
    const int stations = std::max(8, std::min(4096,
                                  static_cast<int>(num(op, "stations", 256))));
    const FrameStats fs = frame_stats(*c, stations);
    if (fs.stations < 3)
        return fail("curve_frame_report: degenerate curve '" + name + "'");
    const double declared = num(op, "declared_twist_deg", 0.0);
    double mismatch = fs.holonomy_deg + declared;
    while (mismatch > 180.0) mismatch -= 360.0;
    while (mismatch <= -180.0) mismatch += 360.0;
    return ok({{"curve", name},
               {"closed", c->closed},
               {"stations", fs.stations},
               {"holonomy_deg", fs.holonomy_deg},
               {"declared_twist_deg", declared},
               {"closure_mismatch_deg", c->closed ? mismatch : 0.0},
               {"max_normal_correction_deg", fs.max_correction_deg},
               {"frenet_flips", fs.frenet_flips},
               {"model", "parallel-transport (rotation-minimizing) frame "
                         "on arc-length stations; holonomy is the signed "
                         "seam rotation a swept profile must absorb on a "
                         "closed curve; closure mismatch adds the declared "
                         "twist. No stored tilt exists to clear — this "
                         "measures the frame instead"}},
              "curve_frame_report: '" + name + "' holonomy " +
                  std::to_string(fs.holonomy_deg) + "deg, frenet flips " +
                  std::to_string(fs.frenet_flips));
}

CurveDomainResult text_wrap_report_op(const Scene&, const json& op) {
    const std::string text = str(op, "text");
    if (text.empty()) return fail("text_wrap_report needs 'text'");
    const double box_w = num(op, "box_width", 0);
    if (!(box_w > 0)) return fail("text_wrap_report needs positive box_width");
    const double size = num(op, "size", 1.0);
    const double depth = num(op, "depth", 0.2);
    const double spacing = num(op, "line_spacing", 1.2);
    if (!(spacing > 0))
        return fail("text_wrap_report: line_spacing must be positive");
    std::vector<std::string> words;
    std::string word;
    for (char ch : text) {
        if (ch == ' ' || ch == '\t' || ch == '\n') {
            if (!word.empty()) { words.push_back(word); word.clear(); }
        } else {
            word += ch;
        }
    }
    if (!word.empty()) words.push_back(word);
    if (words.empty()) return fail("text_wrap_report: text has no words");
    auto measure = [&](const std::string& line, TextStats& stats,
                       std::string& err) {
        return measure_text(op, line, size, depth, stats, err);
    };
    json lines = json::array();
    std::string current;
    double max_width = 0, glyph_height = 0;
    int missing = 0, overflow_lines = 0;
    auto flush = [&](const std::string& line) -> CurveDomainResult {
        TextStats stats;
        std::string err;
        if (!measure(line, stats, err))
            return fail("text_wrap_report: " + err);
        const double width = stats.hi.x - stats.lo.x;
        const bool overflow = width > box_w;
        if (overflow) overflow_lines++;
        max_width = std::max(max_width, width);
        glyph_height = std::max(glyph_height,
                                double(stats.hi.y - stats.lo.y));
        missing += stats.missing;
        lines.push_back({{"text", line},
                         {"width", width},
                         {"advance", stats.advance},
                         {"overflow", overflow}});
        return ok({});
    };
    for (const std::string& w : words) {
        const std::string candidate = current.empty() ? w : current + " " + w;
        TextStats stats;
        std::string err;
        if (!measure(candidate, stats, err))
            return fail("text_wrap_report: " + err);
        const double width = stats.hi.x - stats.lo.x;
        if (width <= box_w || current.empty()) {
            current = candidate;  // a lone over-wide word stays, named
        } else {
            CurveDomainResult r = flush(current);
            if (!r.ok) return r;
            current = w;
        }
    }
    if (!current.empty()) {
        CurveDomainResult r = flush(current);
        if (!r.ok) return r;
    }
    const int line_count = static_cast<int>(lines.size());
    const double total_height =
        line_count ? glyph_height + (line_count - 1) * size * spacing : 0.0;
    return ok({{"text", text},
               {"box_width", box_w},
               {"size", size},
               {"line_spacing", spacing},
               {"lines", lines},
               {"line_count", line_count},
               {"max_line_width", max_width},
               {"overflow_lines", overflow_lines},
               {"missing_glyphs", missing},
               {"total_height", total_height},
               {"model", "greedy word wrap; every candidate line measured "
                         "with the real font builder and discarded; a "
                         "single word wider than the box stays on its own "
                         "line and is named overflow, never split"}},
              "text_wrap_report: " + std::to_string(line_count) +
                  " lines, max width " + std::to_string(max_width));
}

CurveDomainResult metaball_surface_report_op(const Scene& s, const json& op) {
    const std::string name = str(op, "set", str(op, "target"));
    const MetaballSet* set = set_ptr(s, name);
    if (!set) return fail("metaball_surface_report: no set '" + name + "'");
    const int res = std::max(8, std::min(128,
                                 static_cast<int>(num(op, "resolution", 48))));
    const FieldDetail g = measure_field_detail(*set, res);
    if (!g.ok) return fail("metaball_surface_report: set '" + name +
                           "' has no positive ball");
    return ok({{"set", name},
               {"threshold", set->threshold},
               {"resolution", res},
               {"cell_size", g.cell},
               {"volume", g.volume},
               {"components", g.components},
               {"surface_area_staircase", g.area_staircase},
               {"surface_area", g.area_corrected},
               {"sphericity", sphericity(g.volume, g.area_corrected)},
               {"centroid", j3(g.centroid)},
               {"inside_min", j3(g.lo)},
               {"inside_max", j3(g.hi)},
               {"model", "grid measurement; staircase area overstates "
                         "tilted patches by the L1 norm of the unit "
                         "normal, divided back out with the analytic "
                         "field gradient (surface_area); sphericity 1 = "
                         "sphere of the same volume"}},
              "metaball_surface_report: '" + name + "' area " +
                  std::to_string(g.area_corrected) + ", sphericity " +
                  std::to_string(sphericity(g.volume, g.area_corrected)));
}

CurveDomainResult metaball_carve_report_op(const Scene& s, const json& op) {
    const std::string name = str(op, "set", str(op, "target"));
    const MetaballSet* set = set_ptr(s, name);
    if (!set) return fail("metaball_carve_report: no set '" + name + "'");
    const int res = std::max(8, std::min(128,
                                 static_cast<int>(num(op, "resolution", 48))));
    MetaballSet positives = *set;
    positives.balls.clear();
    int negative = 0;
    for (const auto& b : set->balls) {
        if (b.strength > 0) positives.balls.push_back(b);
        else negative++;
    }
    if (positives.balls.empty())
        return fail("metaball_carve_report: set '" + name +
                    "' has no positive ball");
    const FieldDetail all = measure_field_detail(*set, res);
    const FieldDetail pos = measure_field_detail(positives, res);
    const double carved = std::max(0.0, pos.volume - all.volume);
    json carvers = json::array();
    for (size_t i = 0; i < set->balls.size(); ++i) {
        const auto& b = set->balls[i];
        if (b.strength >= 0) continue;
        carvers.push_back(
            {{"index", static_cast<int>(i)},
             {"center", j3(D3(b.center))},
             {"radius", b.radius},
             {"strength", b.strength},
             {"field_at_center", metaball_field(*set, b.center)},
             {"positive_field_at_center",
              metaball_field(positives, b.center)}});
    }
    return ok({{"set", name},
               {"negative_balls", negative},
               {"carvers", carvers},
               {"resolution", res},
               {"volume_with_carve", all.volume},
               {"volume_without_carve", pos.volume},
               {"carved_volume", carved},
               {"carve_fraction", pos.volume > 0 ? carved / pos.volume : 0.0},
               {"components_with_carve", all.components},
               {"components_without_carve", pos.components},
               {"splits_surface", all.components > pos.components},
               {"model", "same grid measurement with and without the "
                         "negative balls; carved volume and component "
                         "change are the difference, measured not stated"}},
              "metaball_carve_report: '" + name + "' carved " +
                  std::to_string(carved) + " of " +
                  std::to_string(pos.volume));
}

CurveDomainResult cloud_transmittance_report_op(const Scene& s,
                                                const json& op) {
    const std::string name = str(op, "cloud", str(op, "target"));
    const CloudVolume* c = cloud_ptr(s, name);
    if (!c) return fail("cloud_transmittance_report: no cloud '" + name + "'");
    D3 dir{0, 0, 1};
    const std::string axis = str(op, "axis", "z");
    if (axis == "x") dir = {1, 0, 0};
    else if (axis == "y") dir = {0, 1, 0};
    else if (axis != "z")
        return fail("cloud_transmittance_report: axis must be x, y or z");
    if (op.contains("direction") && op["direction"].is_array() &&
        op["direction"].size() == 3) {
        dir = {op["direction"][0].get<double>(),
               op["direction"][1].get<double>(),
               op["direction"][2].get<double>()};
        if (len(dir) <= 0)
            return fail("cloud_transmittance_report: direction must be nonzero");
        dir = unit(dir);
    }
    const int grid = std::max(1, std::min(32,
                                  static_cast<int>(num(op, "grid", 8))));
    const int steps = std::max(8, std::min(1024,
                                   static_cast<int>(num(op, "steps", 128))));
    const D3 center(c->center), size(c->size);
    const double diag = len(size);
    // Perpendicular basis for the ray grid across the cloud face.
    D3 seed = std::fabs(dir.x) < 0.9 ? D3{1, 0, 0} : D3{0, 1, 0};
    const D3 u = unit(cross(dir, seed));
    const D3 v = cross(dir, u);
    const double extent = 0.5 * diag;
    double tau_center = 0, sum_t = 0, min_t = 1e300, max_t = 0, sum_tau = 0;
    int rays = 0, opaque = 0;
    for (int i = 0; i < grid; ++i)
        for (int j = 0; j < grid; ++j) {
            const double fu = grid == 1 ? 0.0
                : -extent + 2.0 * extent * double(i) / double(grid - 1);
            const double fv = grid == 1 ? 0.0
                : -extent + 2.0 * extent * double(j) / double(grid - 1);
            const D3 origin = center + u * fu + v * fv - dir * (diag + 1.0);
            const double tau = cloud_optical_depth(
                *c, origin.to_vec3(), dir.to_vec3(),
                static_cast<float>(2.0 * (diag + 1.0)), steps);
            const double trans = std::exp(-tau);
            sum_t += trans;
            sum_tau += tau;
            min_t = std::min(min_t, trans);
            max_t = std::max(max_t, trans);
            if (tau > 3.0) opaque++;
            rays++;
        }
    {
        const D3 origin = center - dir * (diag + 1.0);
        tau_center = cloud_optical_depth(
            *c, origin.to_vec3(), dir.to_vec3(),
            static_cast<float>(2.0 * (diag + 1.0)), steps);
    }
    return ok({{"cloud", name},
               {"axis", axis},
               {"direction", j3(dir)},
               {"grid", grid},
               {"steps", steps},
               {"rays", rays},
               {"centre_optical_depth", tau_center},
               {"centre_transmittance", std::exp(-tau_center)},
               {"mean_optical_depth", rays ? sum_tau / rays : 0.0},
               {"mean_transmittance", rays ? sum_t / rays : 0.0},
               {"min_transmittance", rays ? min_t : 0.0},
               {"max_transmittance", max_t},
               {"opaque_ray_fraction", rays ? double(opaque) / rays : 0.0},
               {"model", "optical depth integrated along parallel rays "
                         "through the analytic extinction field; "
                         "transmittance = exp(-tau); opaque = tau > 3"}},
              "cloud_transmittance_report: '" + name + "' centre tau " +
                  std::to_string(tau_center) + ", transmittance " +
                  std::to_string(std::exp(-tau_center)));
}

CurveDomainResult curve_split_solve_op(Scene& s, const json& op) {
    const std::string name = curve_name(op);
    const NurbsCurve* c = curve_ptr(s, name);
    if (!c) return fail("curve_split_solve: no curve '" + name + "'");
    if (c->closed)
        return fail("curve_split_solve: closed curve '" + name +
                    "' has no ends to split between; resample it first");
    const double fraction = num(op, "fraction", 0.5);
    if (!(fraction > 0.0 && fraction < 1.0))
        return fail("curve_split_solve: fraction must be in (0, 1)");
    const int points = static_cast<int>(num(op, "points", 64));
    if (points < 2 || points > 8192)
        return fail("curve_split_solve: points must be 2..8192");
    const std::string out_a = str(op, "name_out_a", name + "_a");
    const std::string out_b = str(op, "name_out_b", name + "_b");
    if (out_a == out_b || curve_ptr(s, out_a) || curve_ptr(s, out_b))
        return fail("curve_split_solve: output name '" +
                    (curve_ptr(s, out_a) ? out_a : out_b) + "' exists");
    const double length = curve_arc_length(*c);
    if (!(length > 0))
        return fail("curve_split_solve: degenerate curve '" + name + "'");
    const double at = length * fraction;
    const auto pa = arc_span_points(*c, 0.0, at, points);
    const auto pb = arc_span_points(*c, at, length, points);
    if (pa.size() < 2 || pb.size() < 2)
        return fail("curve_split_solve: degenerate split of '" + name + "'");
    const auto dense = sample_curve(*c, 2048);
    std::vector<D3> both = pa;
    both.insert(both.end(), pb.begin() + 1, pb.end());
    const double dev = deviation_to_polyline(dense, both, false);
    const D3 ta = unit(pa.back() - pa[pa.size() - 2]);
    const D3 tb = unit(pb[1] - pb.front());
    const double tangent_deg =
        std::acos(std::max(-1.0, std::min(1.0, dot(ta, tb)))) * 180.0 / kPi;
    const double len_a = polyline_length(pa, false);
    const double len_b = polyline_length(pb, false);
    const D3 split_point = pa.back();
    s.curves.push_back(polyline_curve(out_a, pa, false));
    s.curves.push_back(polyline_curve(out_b, pb, false));
    return ok({{"curve", name},
               {"name_out_a", out_a},
               {"name_out_b", out_b},
               {"fraction", fraction},
               {"split_point", j3(split_point)},
               {"source_length", length},
               {"length_a", len_a},
               {"length_b", len_b},
               {"length_sum_error", (len_a + len_b) - length},
               {"tangent_angle_deg", tangent_deg},
               {"max_deviation", dev},
               {"points_each", points},
               {"model", "degree-1 curves through arc-length points of "
                         "each side of the declared arc fraction; "
                         "deviation and length-sum error measured against "
                         "the dense source, never claimed zero"}},
              "curve_split_solve: '" + name + "' split at fraction " +
                  std::to_string(fraction) + " into '" + out_a + "'/'" +
                  out_b + "'");
}

CurveDomainResult curve_simplify_solve_op(Scene& s, const json& op) {
    const std::string name = curve_name(op);
    const NurbsCurve* c = curve_ptr(s, name);
    if (!c) return fail("curve_simplify_solve: no curve '" + name + "'");
    const double tol = num(op, "tolerance", 0);
    if (!(tol > 0))
        return fail("curve_simplify_solve needs positive tolerance");
    const int n = samples_arg(op, 1024);
    const auto pts = sample_curve(*c, n);
    if (pts.size() < 2)
        return fail("curve_simplify_solve: degenerate curve '" + name + "'");
    // Douglas-Peucker on the dense samples (iterative stack).
    std::vector<char> keep(pts.size(), 0);
    keep[0] = 1;
    keep[keep.size() - 1] = 1;
    std::vector<std::pair<size_t, size_t>> stack{{0, pts.size() - 1}};
    while (!stack.empty()) {
        const auto range = stack.back();
        stack.pop_back();
        double worst = 0;
        size_t worst_i = range.first;
        for (size_t i = range.first + 1; i < range.second; ++i) {
            const double d = point_seg_dist(pts[i], pts[range.first],
                                            pts[range.second]);
            if (d > worst) { worst = d; worst_i = i; }
        }
        if (worst > tol) {
            keep[worst_i] = 1;
            stack.push_back({range.first, worst_i});
            stack.push_back({worst_i, range.second});
        }
    }
    std::vector<D3> simplified;
    for (size_t i = 0; i < pts.size(); ++i)
        if (keep[i]) simplified.push_back(pts[i]);
    if (c->closed && simplified.size() > 2 &&
        len(simplified.front() - simplified.back()) < 1e-9)
        simplified.pop_back();
    if (simplified.size() < 2)
        return fail("curve_simplify_solve: degenerate curve '" + name + "'");
    const std::string out_name = str(op, "name_out", name + "_simplified");
    if (curve_ptr(s, out_name))
        return fail("curve_simplify_solve: a curve named '" + out_name +
                    "' exists");
    const double dev = deviation_to_polyline(pts, simplified, c->closed);
    const double src_len = curve_arc_length(*c);
    const double out_len = polyline_length(simplified, c->closed);
    const int kept = static_cast<int>(simplified.size());
    s.curves.push_back(polyline_curve(out_name, simplified, c->closed));
    return ok({{"curve", name},
               {"name_out", out_name},
               {"tolerance", tol},
               {"samples", n},
               {"points_kept", kept},
               {"closed", c->closed},
               {"source_length", src_len},
               {"simplified_length", out_len},
               {"max_deviation", dev},
               {"within_tolerance", dev <= tol * 1.000001},
               {"model", "Douglas-Peucker over dense samples of the exact "
                         "evaluation; deviation of every dense sample "
                         "from the simplified polyline measured, not "
                         "assumed from the algorithm"}},
              "curve_simplify_solve: '" + out_name + "' " +
                  std::to_string(kept) + " points, max deviation " +
                  std::to_string(dev));
}

CurveDomainResult curve_close_solve_op(Scene& s, const json& op) {
    const std::string name = curve_name(op);
    const NurbsCurve* c = curve_ptr(s, name);
    if (!c) return fail("curve_close_solve: no curve '" + name + "'");
    if (c->closed)
        return fail("curve_close_solve: curve '" + name + "' is already closed");
    const double tol = num(op, "tolerance", 0.5);
    if (!(tol > 0)) return fail("curve_close_solve: tolerance must be positive");
    const int points = static_cast<int>(num(op, "points", 128));
    if (points < 3 || points > 8192)
        return fail("curve_close_solve: points must be 3..8192");
    const D3 a(nurbs_curve_point(*c, nurbs_curve_u_min(*c)));
    const D3 b(nurbs_curve_point(*c, nurbs_curve_u_max(*c)));
    const double gap = len(b - a);
    if (gap > tol)
        return fail("curve_close_solve: endpoint gap " + std::to_string(gap) +
                    " exceeds tolerance " + std::to_string(tol) +
                    "; refusing to close across it");
    const std::string out_name = str(op, "name_out", name + "_closed");
    if (curve_ptr(s, out_name))
        return fail("curve_close_solve: a curve named '" + out_name + "' exists");
    const auto pts = arc_length_points(*c, points);
    if (pts.size() < 3)
        return fail("curve_close_solve: degenerate curve '" + name + "'");
    const D3 t_start = unit(pts[1] - pts[0]);
    const D3 t_close = unit(pts[0] - pts.back());
    const double seam_deg =
        std::acos(std::max(-1.0, std::min(1.0, dot(t_close, t_start)))) *
        180.0 / kPi;
    const auto dense = sample_curve(*c, 2048);
    const double dev = deviation_to_polyline(dense, pts, true);
    const double src_len = curve_arc_length(*c);
    const double out_len = polyline_length(pts, true);
    s.curves.push_back(polyline_curve(out_name, pts, true));
    return ok({{"curve", name},
               {"name_out", out_name},
               {"gap", gap},
               {"tolerance", tol},
               {"seam_tangent_jump_deg", seam_deg},
               {"source_length", src_len},
               {"closed_length", out_len},
               {"added_length", out_len - src_len},
               {"max_deviation", dev},
               {"points", points},
               {"model", "closed degree-1 curve through arc-length points "
                         "plus the measured closing segment; refused "
                         "beyond the declared gap tolerance — a measured "
                         "close, not a cyclic toggle"}},
              "curve_close_solve: '" + out_name + "' gap " +
                  std::to_string(gap) + ", seam jump " +
                  std::to_string(seam_deg) + "deg");
}

CurveDomainResult text_depth_solve_op(const Scene&, const json& op) {
    const std::string text = str(op, "text");
    if (text.empty()) return fail("text_depth_solve needs 'text'");
    const double target = num(op, "target_volume", 0);
    if (!(target > 0))
        return fail("text_depth_solve needs positive target_volume");
    const double size = num(op, "size", 1.0);
    TextStats probe;
    std::string err;
    if (!measure_text(op, text, size, 1.0, probe, err))
        return fail("text_depth_solve: " + err);
    if (!(probe.volume > 0))
        return fail("text_depth_solve: text \"" + text +
                    "\" extrudes to zero volume at unit depth");
    // Prism volume is linear in depth; solve, then verify by
    // rebuilding at the solved depth (measured, not assumed).
    const double depth = target / probe.volume;
    TextStats solved;
    if (!measure_text(op, text, size, depth, solved, err))
        return fail("text_depth_solve: " + err);
    return ok({{"text", text},
               {"size", size},
               {"target_volume", target},
               {"depth_solved", depth},
               {"volume_achieved", solved.volume},
               {"volume_error", solved.volume - target},
               {"face_area", probe.volume},
               {"glyphs", solved.glyphs},
               {"missing_glyphs", solved.missing},
               {"watertight", solved.watertight},
               {"model", "extrusion volume is linear in depth (face area "
                         "measured at unit depth); solved depth verified "
                         "by rebuilding the real mesh at that depth and "
                         "discarding it — nothing added to the scene"}},
              "text_depth_solve: \"" + text + "\" depth " +
                  std::to_string(depth) + " for volume " +
                  std::to_string(solved.volume));
}

CurveDomainResult metaball_centroid_solve_op(Scene& s, const json& op) {
    const std::string name = str(op, "set", str(op, "target"));
    MetaballSet* set = set_ptr(s, name);
    if (!set) return fail("metaball_centroid_solve: no set '" + name + "'");
    D3 target{0, 0, 0};
    if (op.contains("centroid") && op["centroid"].is_array() &&
        op["centroid"].size() == 3)
        target = {op["centroid"][0].get<double>(),
                  op["centroid"][1].get<double>(),
                  op["centroid"][2].get<double>()};
    const int res = std::max(8, std::min(128,
                                 static_cast<int>(num(op, "resolution", 48))));
    const FieldDetail before = measure_field_detail(*set, res);
    if (!before.ok || before.volume <= 0)
        return fail("metaball_centroid_solve: set '" + name +
                    "' has an empty surface to place");
    const D3 delta = target - before.centroid;
    const bool apply = boolean(op, "apply", true);
    FieldDetail after = before;
    if (apply) {
        for (auto& b : set->balls) {
            b.center.x += static_cast<float>(delta.x);
            b.center.y += static_cast<float>(delta.y);
            b.center.z += static_cast<float>(delta.z);
        }
        after = measure_field_detail(*set, res);
    }
    return ok({{"set", name},
               {"target_centroid", j3(target)},
               {"centroid_before", j3(before.centroid)},
               {"centroid_after", j3(apply ? after.centroid
                                            : before.centroid + delta)},
               {"displacement", j3(delta)},
               {"displacement_length", len(delta)},
               {"centroid_error", apply ? len(after.centroid - target) : 0.0},
               {"volume_before", before.volume},
               {"volume_after", after.volume},
               {"applied", apply},
               {"resolution", res},
               {"model", "grid-measured inside-cell centroid; every ball "
                         "translated by the same measured delta and the "
                         "centroid re-measured (grid bias named in the "
                         "error, volume invariance checked)"}},
              "metaball_centroid_solve: '" + name + "' moved " +
                  std::to_string(len(delta)) + ", centroid error " +
                  std::to_string(apply ? len(after.centroid - target) : 0.0));
}

CurveDomainResult curve_round2_audit_op(const Scene& s, const json& op) {
    json issues = round2_issues(s, op);
    return ok({{"curves", static_cast<int>(s.curves.size())},
               {"metaball_sets", static_cast<int>(s.metaballs.size())},
               {"clouds", static_cast<int>(s.clouds.size())},
               {"issues", issues},
               {"issue_count", static_cast<int>(issues.size())},
               {"healthy", issues.empty()},
               {"model", "composed round-2 judgement: curve pairs near "
                         "touching, unclosed small gaps, closed-curve "
                         "frame holonomy beyond tolerance, metaball low "
                         "sphericity/heavy carve, opaque cloud centre ray"}},
              "curve_round2_audit: " + std::to_string(issues.size()) +
                  " issues");
}

CurveDomainResult curve_round2_repair_pass_op(Scene& s, const json& op) {
    const json before = round2_issues(s, op);
    json actions = json::array();
    const double close_tol = num(op, "close_tolerance", 0.5);
    // Close unclosed small gaps in place (name preserved): the
    // curve becomes a closed degree-1 curve through its arc-length
    // points, deviation measured and recorded per action.
    for (auto& c : s.curves) {
        if (c.closed) continue;
        const D3 a(nurbs_curve_point(c, nurbs_curve_u_min(c)));
        const D3 b(nurbs_curve_point(c, nurbs_curve_u_max(c)));
        const double gap = len(b - a);
        if (gap <= 1e-9 || gap > close_tol) continue;
        const auto pts = arc_length_points(c, 128);
        if (pts.size() < 3) continue;
        const auto dense = sample_curve(c, 1024);
        const double dev = deviation_to_polyline(dense, pts, true);
        NurbsCurve closed = polyline_curve(c.name, pts, true);
        c = closed;
        actions.push_back({{"action", "curve_closed_in_place"},
                           {"curve", c.name},
                           {"gap", gap},
                           {"max_deviation", dev}});
    }
    // Optional: scale an opaque cloud's density to a declared
    // centre-ray optical depth (only when the caller declares it;
    // opacity alone is not a defect to silently repair).
    if (op.contains("cloud_target_tau") && op["cloud_target_tau"].is_number()) {
        const double target_tau = op["cloud_target_tau"].get<double>();
        if (target_tau > 0) {
            for (auto& c : s.clouds) {
                const D3 center(c.center), size(c.size);
                const double diag = len(size);
                const D3 origin = center - D3{0, 0, 1} * (diag + 1.0);
                const double tau = cloud_optical_depth(
                    c, origin.to_vec3(), Vec3{0, 0, 1},
                    static_cast<float>(2.0 * (diag + 1.0)), 128);
                if (tau > target_tau && c.density > 0) {
                    const double old = c.density;
                    c.density = static_cast<float>(old * target_tau / tau);
                    actions.push_back({{"action", "cloud_density_scaled"},
                                       {"cloud", c.name},
                                       {"density_before", old},
                                       {"density_after", c.density},
                                       {"tau_before", tau},
                                       {"tau_target", target_tau}});
                }
            }
        }
    }
    const json after = round2_issues(s, op);
    return ok({{"issues_before", static_cast<int>(before.size())},
               {"issues_after", static_cast<int>(after.size())},
               {"actions", actions},
               {"remaining_issues", after},
               {"model", "closes unclosed small gaps in place with "
                         "measured deviation; scales cloud density only "
                         "to a declared target tau; near-touching pairs, "
                         "holonomy, sphericity and carve defects are "
                         "named, not silently merged or reshaped"}},
              "curve_round2_repair_pass: issues " +
                  std::to_string(before.size()) + " -> " +
                  std::to_string(after.size()));
}

}  // namespace kiln
