#include "sketch.hpp"

#include "../scene/scene.hpp"
#include "solid.hpp"

#include <algorithm>
#include <cmath>
#include <numeric>

namespace kiln {
namespace {

constexpr double kTol = 1e-9;       // largest absolute residual for "solved"
constexpr double kCloseTol = 1e-6;  // profile closure tolerance, world units
constexpr double kTwoPi = 6.283185307179586476925286766559;

int geom_offset(const Sketch& sk, int gi) {
    int off = 0;
    for (int i = 0; i < gi; ++i) off += sketch_geom_param_count(sk.geoms[static_cast<size_t>(i)].kind);
    return off;
}

/// Arc sweep in (0, 2*pi]: a1 <= a0 wraps through a full turn. A
/// sweep of exactly 0 (or a multiple of 2*pi) is not an arc — it is
/// a point, or a full circle, and both have their own geometry.
double arc_sweep(const SketchGeom& g) {
    double s = g.p[4] - g.p[3];
    while (s <= 0) s += kTwoPi;
    while (s > kTwoPi) s -= kTwoPi;
    return s;
}

DVec2 geom_start(const SketchGeom& g) {
    switch (g.kind) {
        case SketchGeomKind::Point: return {g.p[0], g.p[1]};
        case SketchGeomKind::Line: return {g.p[0], g.p[1]};
        case SketchGeomKind::Circle: return {g.p[0], g.p[1]};
        case SketchGeomKind::Arc: {
            const double a = g.p[3];
            return {g.p[0] + g.p[2] * std::cos(a), g.p[1] + g.p[2] * std::sin(a)};
        }
    }
    return {0, 0};
}

DVec2 geom_end(const SketchGeom& g) {
    switch (g.kind) {
        case SketchGeomKind::Point: return {g.p[0], g.p[1]};
        case SketchGeomKind::Line: return {g.p[2], g.p[3]};
        case SketchGeomKind::Circle: return {g.p[0], g.p[1]};
        case SketchGeomKind::Arc: {
            const double a = g.p[4];
            return {g.p[0] + g.p[2] * std::cos(a), g.p[1] + g.p[2] * std::sin(a)};
        }
    }
    return {0, 0};
}

/// Gaussian elimination with partial pivoting. False only when a
/// pivot is exactly zero (or not a number): the caller is the LM
/// solver, which regularizes its matrix and validates every step
/// by cost, so this routine only needs to reject the truly
/// singular — a relative epsilon here would reject the legitimate
/// small pivots of a heavily damped step.
bool solve_linear(std::vector<std::vector<double>> a, std::vector<double> b,
                  std::vector<double>& x) {
    const int n = static_cast<int>(b.size());
    for (int c = 0; c < n; ++c) {
        int piv = c;
        for (int r = c + 1; r < n; ++r)
            if (std::fabs(a[static_cast<size_t>(r)][static_cast<size_t>(c)]) >
                std::fabs(a[static_cast<size_t>(piv)][static_cast<size_t>(c)]))
                piv = r;
        if (!(std::fabs(a[static_cast<size_t>(piv)][static_cast<size_t>(c)]) > 0.0)) {
            return false;
        }
        if (piv != c) {
            std::swap(a[static_cast<size_t>(piv)], a[static_cast<size_t>(c)]);
            std::swap(b[static_cast<size_t>(piv)], b[static_cast<size_t>(c)]);
        }
        for (int r = c + 1; r < n; ++r) {
            const double f = a[static_cast<size_t>(r)][static_cast<size_t>(c)] /
                             a[static_cast<size_t>(c)][static_cast<size_t>(c)];
            if (f == 0) continue;
            for (int k = c; k < n; ++k)
                a[static_cast<size_t>(r)][static_cast<size_t>(k)] -=
                    f * a[static_cast<size_t>(c)][static_cast<size_t>(k)];
            b[static_cast<size_t>(r)] -= f * b[static_cast<size_t>(c)];
        }
    }
    x.assign(static_cast<size_t>(n), 0);
    for (int r = n - 1; r >= 0; --r) {
        double s = b[static_cast<size_t>(r)];
        for (int k = r + 1; k < n; ++k)
            s -= a[static_cast<size_t>(r)][static_cast<size_t>(k)] *
                 x[static_cast<size_t>(k)];
        x[static_cast<size_t>(r)] = s / a[static_cast<size_t>(r)][static_cast<size_t>(r)];
    }
    return true;
}

/// Rank of J by Gauss–Jordan with complete pivoting. `pivots`
/// receives the original column indices that carry a pivot, so the
/// caller can name the free variables as the columns that are not
/// in it. `tol` is an absolute pivot floor.
int matrix_rank_pivots(const std::vector<std::vector<double>>& jin, double tol,
                       std::vector<int>& pivots) {
    const int m = static_cast<int>(jin.size());
    const int n = m > 0 ? static_cast<int>(jin[0].size()) : 0;
    std::vector<std::vector<double>> a = jin;
    std::vector<int> perm(static_cast<size_t>(n));
    std::iota(perm.begin(), perm.end(), 0);
    pivots.clear();
    int r = 0;
    for (int k = 0; k < n && r < m; ++k) {
        double best = 0;
        int bi = -1, bj = -1;
        for (int i = r; i < m; ++i)
            for (int j = k; j < n; ++j) {
                const double v = std::fabs(a[static_cast<size_t>(i)][static_cast<size_t>(j)]);
                if (v > best) {
                    best = v;
                    bi = i;
                    bj = j;
                }
            }
        if (best <= tol) break;
        if (bi != r) std::swap(a[static_cast<size_t>(bi)], a[static_cast<size_t>(r)]);
        if (bj != k) {
            for (int i = 0; i < m; ++i)
                std::swap(a[static_cast<size_t>(i)][static_cast<size_t>(k)],
                          a[static_cast<size_t>(i)][static_cast<size_t>(bj)]);
            std::swap(perm[static_cast<size_t>(k)], perm[static_cast<size_t>(bj)]);
        }
        const double piv = a[static_cast<size_t>(r)][static_cast<size_t>(k)];
        for (int j = k; j < n; ++j) a[static_cast<size_t>(r)][static_cast<size_t>(j)] /= piv;
        for (int i = 0; i < m; ++i) {
            if (i == r) continue;
            const double f = a[static_cast<size_t>(i)][static_cast<size_t>(k)];
            if (f == 0) continue;
            for (int j = k; j < n; ++j)
                a[static_cast<size_t>(i)][static_cast<size_t>(j)] -=
                    f * a[static_cast<size_t>(r)][static_cast<size_t>(j)];
        }
        pivots.push_back(perm[static_cast<size_t>(k)]);
        ++r;
    }
    return r;
}

double orient2(DVec2 a, DVec2 b, DVec2 c) { return dcross(b - a, c - a); }

bool on_segment(DVec2 p, DVec2 a, DVec2 b, double tol) {
    if (std::fabs(orient2(a, b, p)) > tol * std::max(1.0, dlen(b - a))) return false;
    return p.x >= std::min(a.x, b.x) - tol && p.x <= std::max(a.x, b.x) + tol &&
           p.y >= std::min(a.y, b.y) - tol && p.y <= std::max(a.y, b.y) + tol;
}

/// True when segments (a, b) and (c, d) touch or cross at all —
/// a profile that touches itself is defective even where it does
/// not cross, so collinear overlap counts.
bool segments_touch(DVec2 a, DVec2 b, DVec2 c, DVec2 d) {
    const double o1 = orient2(a, b, c), o2 = orient2(a, b, d);
    const double o3 = orient2(c, d, a), o4 = orient2(c, d, b);
    if (((o1 > 0) != (o2 > 0)) && ((o3 > 0) != (o4 > 0)) && o1 != 0 && o2 != 0 &&
        o3 != 0 && o4 != 0)
        return true;
    const double tol = 1e-9;
    return on_segment(c, a, b, tol) || on_segment(d, a, b, tol) ||
           on_segment(a, c, d, tol) || on_segment(b, c, d, tol);
}

Vec3 newell_normal(const Solid& s, const SolidFace& f) {
    Vec3 n{0, 0, 0};
    for (size_t i = 0; i < f.v.size(); ++i) {
        const Vec3 a = s.verts[f.v[i]];
        const Vec3 b = s.verts[f.v[(i + 1) % f.v.size()]];
        n = n + cross(a, b);
    }
    return normalize(n);
}

std::string fmt2(DVec2 p) {
    return "(" + std::to_string(p.x) + ", " + std::to_string(p.y) + ")";
}

}  // namespace

std::string sketch_geom_kind_name(SketchGeomKind k) {
    switch (k) {
        case SketchGeomKind::Point: return "point";
        case SketchGeomKind::Line: return "line";
        case SketchGeomKind::Circle: return "circle";
        case SketchGeomKind::Arc: return "arc";
    }
    return "unknown";
}

std::string sketch_constraint_kind_name(SketchConstraintKind k) {
    switch (k) {
        case SketchConstraintKind::Coincident: return "coincident";
        case SketchConstraintKind::Horizontal: return "horizontal";
        case SketchConstraintKind::Vertical: return "vertical";
        case SketchConstraintKind::Parallel: return "parallel";
        case SketchConstraintKind::Perpendicular: return "perpendicular";
        case SketchConstraintKind::Equal: return "equal";
        case SketchConstraintKind::Distance: return "distance";
        case SketchConstraintKind::Fixed: return "fixed";
    }
    return "unknown";
}

int sketch_geom_param_count(SketchGeomKind k) {
    switch (k) {
        case SketchGeomKind::Point: return 2;
        case SketchGeomKind::Line: return 4;
        case SketchGeomKind::Circle: return 3;
        case SketchGeomKind::Arc: return 5;
    }
    return 0;
}

std::string sketch_param_name(const Sketch& sk, int index) {
    int off = 0;
    for (size_t gi = 0; gi < sk.geoms.size(); ++gi) {
        const SketchGeom& g = sk.geoms[gi];
        const int n = sketch_geom_param_count(g.kind);
        if (index >= off && index < off + n) {
            const int local = index - off;
            const std::string base = sketch_geom_kind_name(g.kind) + " " + std::to_string(gi);
            switch (g.kind) {
                case SketchGeomKind::Point: return base + (local == 0 ? " x" : " y");
                case SketchGeomKind::Line:
                    return base + (local == 0 ? " start x"
                                  : local == 1 ? " start y"
                                  : local == 2 ? " end x"
                                               : " end y");
                case SketchGeomKind::Circle:
                    return base + (local == 0 ? " center x"
                                  : local == 1 ? " center y"
                                               : " radius");
                case SketchGeomKind::Arc:
                    return base + (local == 0 ? " center x"
                                  : local == 1 ? " center y"
                                  : local == 2 ? " radius"
                                  : local == 3 ? " start angle"
                                               : " end angle");
            }
        }
        off += n;
    }
    return "param " + std::to_string(index);
}

bool sketch_validate_geom(const SketchGeom& g, std::string& err) {
    if (static_cast<int>(g.p.size()) != sketch_geom_param_count(g.kind)) {
        err = "a " + sketch_geom_kind_name(g.kind) + " needs " +
              std::to_string(sketch_geom_param_count(g.kind)) + " parameters, got " +
              std::to_string(g.p.size());
        return false;
    }
    for (double v : g.p)
        if (!(v == v) || v < -1e12 || v > 1e12) {
            err = "a " + sketch_geom_kind_name(g.kind) + " parameter is not finite";
            return false;
        }
    switch (g.kind) {
        case SketchGeomKind::Point: return true;
        case SketchGeomKind::Line: {
            const DVec2 a{g.p[0], g.p[1]}, b{g.p[2], g.p[3]};
            if (dlen(b - a) <= 1e-12) {
                err = "a line's endpoints coincide, so it has no direction";
                return false;
            }
            return true;
        }
        case SketchGeomKind::Circle:
            if (g.p[2] <= 0) {
                err = "a circle's radius must be positive, got " + std::to_string(g.p[2]);
                return false;
            }
            return true;
        case SketchGeomKind::Arc: {
            if (g.p[2] <= 0) {
                err = "an arc's radius must be positive, got " + std::to_string(g.p[2]);
                return false;
            }
            const double raw = g.p[4] - g.p[3];
            const double sweep = std::fmod(raw, kTwoPi);
            if (std::fabs(sweep) <= 1e-12) {
                err = "an arc's sweep is 0 or a full turn; use a circle for a full turn";
                return false;
            }
            return true;
        }
    }
    return false;
}

namespace {

bool ref_is_point(const Sketch& sk, const SketchRef& ref, std::string& err) {
    if (ref.geom < 0 || ref.geom >= static_cast<int>(sk.geoms.size())) {
        err = "no geometry " + std::to_string(ref.geom);
        return false;
    }
    const SketchGeom& g = sk.geoms[static_cast<size_t>(ref.geom)];
    const std::string ok_part =
        g.kind == SketchGeomKind::Point    ? "point"
        : g.kind == SketchGeomKind::Line ? "start|end"
        : g.kind == SketchGeomKind::Circle ? "center"
                                           : "start|end|center";
    const bool ok = (g.kind == SketchGeomKind::Point && ref.part == "point") ||
                    (g.kind == SketchGeomKind::Line &&
                     (ref.part == "start" || ref.part == "end")) ||
                    (g.kind == SketchGeomKind::Circle && ref.part == "center") ||
                    (g.kind == SketchGeomKind::Arc &&
                     (ref.part == "start" || ref.part == "end" || ref.part == "center"));
    if (!ok) {
        err = "geometry " + std::to_string(ref.geom) + " is a " +
              sketch_geom_kind_name(g.kind) + ", which has no point '" + ref.part +
              "' (valid: " + ok_part + ")";
        return false;
    }
    return true;
}

bool ref_is_line(const Sketch& sk, const SketchRef& ref, std::string& err) {
    if (ref.geom < 0 || ref.geom >= static_cast<int>(sk.geoms.size())) {
        err = "no geometry " + std::to_string(ref.geom);
        return false;
    }
    if (sk.geoms[static_cast<size_t>(ref.geom)].kind != SketchGeomKind::Line) {
        err = "geometry " + std::to_string(ref.geom) + " is a " +
              sketch_geom_kind_name(sk.geoms[static_cast<size_t>(ref.geom)].kind) +
              ", not a line";
        return false;
    }
    return true;
}

}  // namespace

bool sketch_validate_constraint(const Sketch& sk, const SketchConstraint& c,
                                std::string& err) {
    const std::string kind = sketch_constraint_kind_name(c.kind);
    auto fail = [&](const std::string& why) {
        err = kind + ": " + why;
        return false;
    };
    switch (c.kind) {
        case SketchConstraintKind::Coincident:
            if (!ref_is_point(sk, c.a, err)) return fail(err);
            if (!ref_is_point(sk, c.b, err)) return fail(err);
            return true;
        case SketchConstraintKind::Horizontal:
        case SketchConstraintKind::Vertical:
            if (!ref_is_line(sk, c.a, err)) return fail(err);
            return true;
        case SketchConstraintKind::Parallel:
        case SketchConstraintKind::Perpendicular:
            if (!ref_is_line(sk, c.a, err)) return fail(err);
            if (!ref_is_line(sk, c.b, err)) return fail(err);
            return true;
        case SketchConstraintKind::Equal: {
            if (c.a.geom < 0 || c.a.geom >= static_cast<int>(sk.geoms.size()) ||
                c.b.geom < 0 || c.b.geom >= static_cast<int>(sk.geoms.size()))
                return fail("geometry index out of range");
            const auto ka = sk.geoms[static_cast<size_t>(c.a.geom)].kind;
            const auto kb = sk.geoms[static_cast<size_t>(c.b.geom)].kind;
            if (!((ka == SketchGeomKind::Line && kb == SketchGeomKind::Line) ||
                  (ka == SketchGeomKind::Circle && kb == SketchGeomKind::Circle)))
                return fail("equal needs two lines (equal length) or two circles "
                            "(equal radius), got " +
                            sketch_geom_kind_name(ka) + " and " +
                            sketch_geom_kind_name(kb));
            return true;
        }
        case SketchConstraintKind::Distance:
            if (c.value < 0)
                return fail("distance must be >= 0, got " + std::to_string(c.value));
            if (c.b.geom >= 0) {
                if (!ref_is_point(sk, c.a, err)) return fail(err);
                if (!ref_is_point(sk, c.b, err)) return fail(err);
                return true;
            }
            if (!ref_is_line(sk, c.a, err)) return fail(err);
            return true;
        case SketchConstraintKind::Fixed:
            if (!ref_is_point(sk, c.a, err)) return fail(err);
            return true;
    }
    return fail("unknown constraint kind");
}

std::vector<double> sketch_params(const Sketch& sk) {
    std::vector<double> x;
    for (const auto& g : sk.geoms) x.insert(x.end(), g.p.begin(), g.p.end());
    return x;
}

void sketch_set_params(Sketch& sk, const std::vector<double>& x) {
    int off = 0;
    for (auto& g : sk.geoms) {
        const int n = sketch_geom_param_count(g.kind);
        for (int i = 0; i < n && off + i < static_cast<int>(x.size()); ++i)
            g.p[static_cast<size_t>(i)] = x[static_cast<size_t>(off + i)];
        off += n;
    }
}

bool sketch_point_of(const Sketch& sk, const SketchRef& ref,
                     const std::vector<double>& x, DVec2& out, std::string& err) {
    if (ref.geom < 0 || ref.geom >= static_cast<int>(sk.geoms.size())) {
        err = "no geometry " + std::to_string(ref.geom);
        return false;
    }
    const SketchGeom& g = sk.geoms[static_cast<size_t>(ref.geom)];
    const int off = geom_offset(sk, ref.geom);
    auto at = [&](int i) { return x[static_cast<size_t>(off + i)]; };
    if (g.kind == SketchGeomKind::Point && ref.part == "point") {
        out = {at(0), at(1)};
        return true;
    }
    if (g.kind == SketchGeomKind::Line && ref.part == "start") {
        out = {at(0), at(1)};
        return true;
    }
    if (g.kind == SketchGeomKind::Line && ref.part == "end") {
        out = {at(2), at(3)};
        return true;
    }
    if ((g.kind == SketchGeomKind::Circle || g.kind == SketchGeomKind::Arc) &&
        ref.part == "center") {
        out = {at(0), at(1)};
        return true;
    }
    if (g.kind == SketchGeomKind::Arc && (ref.part == "start" || ref.part == "end")) {
        const double a = ref.part == "start" ? at(3) : at(4);
        out = {at(0) + at(2) * std::cos(a), at(1) + at(2) * std::sin(a)};
        return true;
    }
    err = "geometry " + std::to_string(ref.geom) + " has no point '" + ref.part + "'";
    return false;
}

namespace {

bool line_dir_at(const Sketch& sk, int gi, const std::vector<double>& x, DVec2& d) {
    const int off = geom_offset(sk, gi);
    d = {x[static_cast<size_t>(off + 2)] - x[static_cast<size_t>(off)],
         x[static_cast<size_t>(off + 3)] - x[static_cast<size_t>(off + 1)]};
    return true;
}

}  // namespace

bool sketch_residuals(const Sketch& sk, const std::vector<double>& x,
                      std::vector<double>& r,
                      std::vector<std::pair<int, int>>& spans, std::string& err) {
    r.clear();
    spans.clear();
    for (const auto& c : sk.constraints) {
        const int start = static_cast<int>(r.size());
        DVec2 pa{0, 0}, pb{0, 0};
        switch (c.kind) {
            case SketchConstraintKind::Coincident:
                if (!sketch_point_of(sk, c.a, x, pa, err)) return false;
                if (!sketch_point_of(sk, c.b, x, pb, err)) return false;
                r.push_back(pb.x - pa.x);
                r.push_back(pb.y - pa.y);
                break;
            case SketchConstraintKind::Horizontal: {
                DVec2 d;
                line_dir_at(sk, c.a.geom, x, d);
                // The acute angle to horizontal, in radians — not
                // dy / |d| (stretching a line would satisfy it) and
                // not raw dy (shrinking the line would). The angle
                // has no gradient in either of those directions, so
                // the solver must rotate the line.
                r.push_back(std::atan2(std::fabs(d.y), std::fabs(d.x)));
                break;
            }
            case SketchConstraintKind::Vertical: {
                DVec2 d;
                line_dir_at(sk, c.a.geom, x, d);
                r.push_back(std::atan2(std::fabs(d.x), std::fabs(d.y)));
                break;
            }
            case SketchConstraintKind::Parallel: {
                DVec2 d1, d2;
                line_dir_at(sk, c.a.geom, x, d1);
                line_dir_at(sk, c.b.geom, x, d2);
                // Angle between the directions, 0 when parallel
                // either way round (|dot| so anti-parallel is 0).
                r.push_back(std::atan2(std::fabs(dcross(d1, d2)),
                                       std::fabs(ddot(d1, d2))));
                break;
            }
            case SketchConstraintKind::Perpendicular: {
                DVec2 d1, d2;
                line_dir_at(sk, c.a.geom, x, d1);
                line_dir_at(sk, c.b.geom, x, d2);
                r.push_back(std::atan2(std::fabs(dcross(d1, d2)),
                                       std::fabs(ddot(d1, d2))) -
                            1.5707963267948966);
                break;
            }
            case SketchConstraintKind::Equal: {
                const auto& ga = sk.geoms[static_cast<size_t>(c.a.geom)];
                if (ga.kind == SketchGeomKind::Line) {
                    DVec2 d1, d2;
                    line_dir_at(sk, c.a.geom, x, d1);
                    line_dir_at(sk, c.b.geom, x, d2);
                    r.push_back(dlen(d1) - dlen(d2));
                } else {
                    const int oa = geom_offset(sk, c.a.geom);
                    const int ob = geom_offset(sk, c.b.geom);
                    r.push_back(x[static_cast<size_t>(oa + 2)] - x[static_cast<size_t>(ob + 2)]);
                }
                break;
            }
            case SketchConstraintKind::Distance:
                if (c.b.geom >= 0) {
                    if (!sketch_point_of(sk, c.a, x, pa, err)) return false;
                    if (!sketch_point_of(sk, c.b, x, pb, err)) return false;
                    r.push_back(dlen(pb - pa) - c.value);
                } else {
                    DVec2 d;
                    line_dir_at(sk, c.a.geom, x, d);
                    r.push_back(dlen(d) - c.value);
                }
                break;
            case SketchConstraintKind::Fixed:
                if (!sketch_point_of(sk, c.a, x, pa, err)) return false;
                r.push_back(pa.x - c.at.x);
                r.push_back(pa.y - c.at.y);
                break;
        }
        spans.push_back({start, static_cast<int>(r.size())});
    }
    return true;
}

bool sketch_solve(Sketch& sk, std::string& err) {
    if (sk.geoms.empty()) {
        err = "sketch '" + sk.name + "' has no geometry to solve";
        return false;
    }
    for (const auto& g : sk.geoms)
        if (!sketch_validate_geom(g, err)) return false;
    for (const auto& c : sk.constraints)
        if (!sketch_validate_constraint(sk, c, err)) return false;

    std::vector<double> x0 = sketch_params(sk);
    std::vector<double> x = x0;
    const int n = static_cast<int>(x.size());
    std::vector<double> r;
    std::vector<std::pair<int, int>> spans;
    if (!sketch_residuals(sk, x, r, spans, err)) return false;
    const int m = static_cast<int>(r.size());

    auto max_abs = [](const std::vector<double>& v) {
        double m = 0;
        for (double d : v) m = std::max(m, std::fabs(d));
        return m;
    };
    auto cost_of = [](const std::vector<double>& v) {
        double c = 0;
        for (double d : v) c += d * d;
        return 0.5 * c;
    };
    // Jacobian by finite differences. Central differences for the
    // LM iterations (accurate); forward differences for the final
    // rank analysis. The angle residuals use |.|, whose central
    // difference is exactly 0 at the solution (perturbing dy by
    // +h and -h gives the same |dy|), so a central-difference rank
    // Jacobian would call a fully constrained sketch
    // under-constrained. A forward difference sees the one-sided
    // slope there, which is what the rank decision needs.
    auto jacobian = [&](const std::vector<double>& at, bool central) {
        std::vector<std::vector<double>> j(static_cast<size_t>(m),
                                           std::vector<double>(static_cast<size_t>(n), 0.0));
        std::vector<double> r0;
        std::vector<std::pair<int, int>> sp0;
        std::string e0;
        if (!central && !sketch_residuals(sk, at, r0, sp0, e0)) return j;
        for (int col = 0; col < n; ++col) {
            const double h = 1e-6 * std::max(1.0, std::fabs(at[static_cast<size_t>(col)]));
            std::vector<double> rp, rm;
            std::vector<std::pair<int, int>> sp;
            std::string e;
            if (central) {
                std::vector<double> xp = at, xm = at;
                xp[static_cast<size_t>(col)] += h;
                xm[static_cast<size_t>(col)] -= h;
                if (!sketch_residuals(sk, xp, rp, sp, e) ||
                    !sketch_residuals(sk, xm, rm, sp, e))
                    return j;
                for (int row = 0; row < m; ++row)
                    j[static_cast<size_t>(row)][static_cast<size_t>(col)] =
                        (rp[static_cast<size_t>(row)] - rm[static_cast<size_t>(row)]) / (2 * h);
            } else {
                std::vector<double> xp = at;
                xp[static_cast<size_t>(col)] += h;
                if (!sketch_residuals(sk, xp, rp, sp, e)) return j;
                for (int row = 0; row < m; ++row)
                    j[static_cast<size_t>(row)][static_cast<size_t>(col)] =
                        (rp[static_cast<size_t>(row)] - r0[static_cast<size_t>(row)]) / h;
            }
        }
        return j;
    };

    sk.solve_iterations = 0;
    if (m == 0) {
        // No constraints at all: nothing moves, everything is free.
        sk.status = "under_constrained";
        sk.max_residual = 0;
        sk.dof = n;
        sk.free_vars.clear();
        for (int i = 0; i < n; ++i) sk.free_vars.push_back(sketch_param_name(sk, i));
        sk.worst_constraint.clear();
        return true;
    }

    double lambda = 1e-3;
    for (int it = 0; it < 100; ++it) {
        sk.solve_iterations = it + 1;
        if (!sketch_residuals(sk, x, r, spans, err)) return false;
        if (max_abs(r) <= kTol) break;
        const double cost = cost_of(r);
        const std::vector<std::vector<double>> j = jacobian(x, true);
        std::vector<std::vector<double>> a(static_cast<size_t>(n),
                                           std::vector<double>(static_cast<size_t>(n), 0.0));
        std::vector<double> g(static_cast<size_t>(n), 0.0);
        for (int i = 0; i < m; ++i)
            for (int p = 0; p < n; ++p) {
                g[static_cast<size_t>(p)] += j[static_cast<size_t>(i)][static_cast<size_t>(p)] *
                                             r[static_cast<size_t>(i)];
                for (int q = 0; q < n; ++q)
                    a[static_cast<size_t>(p)][static_cast<size_t>(q)] +=
                        j[static_cast<size_t>(i)][static_cast<size_t>(p)] *
                        j[static_cast<size_t>(i)][static_cast<size_t>(q)];
            }
        bool stepped = false;
        for (int attempt = 0; attempt < 30; ++attempt) {
            std::vector<std::vector<double>> mat = a;
            // Damping floors at lambda, never at lambda * a near-zero
            // diagonal: a parameter the residuals barely touch (a
            // zero Jacobian column, e.g. a line's x where only its y
            // matters) still gets full damping, or the step solver
            // sees a 1e-14 pivot and refuses a step that is fine.
            for (int p = 0; p < n; ++p)
                mat[static_cast<size_t>(p)][static_cast<size_t>(p)] +=
                    lambda * std::max(a[static_cast<size_t>(p)][static_cast<size_t>(p)],
                                      1.0) +
                    1e-12;
            std::vector<double> rhs(static_cast<size_t>(n));
            for (int p = 0; p < n; ++p) rhs[static_cast<size_t>(p)] = -g[static_cast<size_t>(p)];
            std::vector<double> delta;
            if (!solve_linear(mat, rhs, delta)) {
                lambda *= 10;
                continue;
            }
            std::vector<double> xn = x;
            for (int p = 0; p < n; ++p) xn[static_cast<size_t>(p)] += delta[static_cast<size_t>(p)];
            std::vector<double> rn;
            std::vector<std::pair<int, int>> sn;
            if (!sketch_residuals(sk, xn, rn, sn, err)) return false;
            if (cost_of(rn) < cost) {
                x = std::move(xn);
                lambda = std::max(lambda * 0.3, 1e-12);
                stepped = true;
                break;
            }
            lambda *= 10;
        }
        if (!stepped) break;  // cannot improve from here: conflicting, or stuck
    }

    sketch_set_params(sk, x);
    // The solver must not report success on geometry it broke: a
    // line collapsed to a point satisfies every angle residual
    // (cross and dot of a zero vector are 0), so validate the
    // result and, on failure, put the authored geometry back and
    // fail with the reason instead of storing the collapse.
    for (const auto& g : sk.geoms) {
        std::string verr;
        if (!sketch_validate_geom(g, verr)) {
            sketch_set_params(sk, x0);
            err = "the solver collapsed the geometry (" + verr +
                  "); the sketch is unchanged";
            return false;
        }
    }
    if (!sketch_residuals(sk, x, r, spans, err)) return false;
    const double maxres = max_abs(r);
    sk.max_residual = maxres;

    // Rank of the Jacobian at the solution decides the status, and
    // the non-pivot columns name the free parameters. Forward
    // differences here: see the jacobian note above.
    const std::vector<std::vector<double>> j = jacobian(x, false);
    double jmax = 0;
    for (const auto& row : j)
        for (double v : row) jmax = std::max(jmax, std::fabs(v));
    std::vector<int> pivots;
    const int rank = matrix_rank_pivots(j, 1e-10 * std::max(1.0, jmax), pivots);
    std::vector<bool> is_pivot(static_cast<size_t>(n), false);
    for (int p : pivots) is_pivot[static_cast<size_t>(p)] = true;
    sk.dof = n - rank;
    sk.free_vars.clear();
    for (int i = 0; i < n; ++i)
        if (!is_pivot[static_cast<size_t>(i)]) sk.free_vars.push_back(sketch_param_name(sk, i));

    // Worst constraint, by its largest residual — the one to blame
    // when the system is conflicting.
    double worst = -1;
    int worst_i = -1;
    for (size_t ci = 0; ci < spans.size(); ++ci) {
        double cmax = 0;
        for (int k = spans[ci].first; k < spans[ci].second; ++k)
            cmax = std::max(cmax, std::fabs(r[static_cast<size_t>(k)]));
        if (cmax > worst) {
            worst = cmax;
            worst_i = static_cast<int>(ci);
        }
    }
    if (worst_i >= 0) {
        const SketchConstraint& c = sk.constraints[static_cast<size_t>(worst_i)];
        sk.worst_constraint = sketch_constraint_kind_name(c.kind) + " " +
                              std::to_string(c.a.geom) + " " + std::to_string(c.b.geom);
    } else {
        sk.worst_constraint.clear();
    }

    if (maxres <= kTol)
        sk.status = (rank == n) ? "fully_constrained" : "under_constrained";
    else
        sk.status = "conflicting";
    return true;
}

bool sketch_extrude(const Sketch& sk, double depth, double chord_tol, Solid& out,
                    std::string& err) {
    if (!(depth > 0)) {
        err = "sketch_extrude: depth must be positive, got " + std::to_string(depth);
        return false;
    }
    if (!(chord_tol > 0) || chord_tol > 1) {
        err = "sketch_extrude: chord tolerance must be in (0, 1], got " +
              std::to_string(chord_tol);
        return false;
    }
    if (sk.geoms.empty()) {
        err = "sketch_extrude: sketch '" + sk.name + "' has no geometry";
        return false;
    }
    for (const auto& g : sk.geoms)
        if (!sketch_validate_geom(g, err)) return false;

    // Build the profile polyline, in order, without a duplicate
    // closing point. Each geometry's first point must meet the
    // previous one's last point within kCloseTol, or the profile
    // does not close and the gap is named.
    std::vector<DVec2> pts;
    // A single circle closes by construction (its samples form a
    // ring); every other profile closes by its last point meeting
    // its first, checked below.
    bool loop_closed = false;
    auto join = [&](DVec2 p, size_t gi) {
        if (pts.empty()) {
            pts.push_back(p);
            return true;
        }
        if (dlen(p - pts.back()) > kCloseTol) {
            err = "sketch_extrude: profile does not close at geometry " + std::to_string(gi) +
                  ": " + fmt2(p) + " is " + std::to_string(dlen(p - pts.back())) +
                  " from the previous point " + fmt2(pts.back());
            return false;
        }
        return true;
    };
    for (size_t gi = 0; gi < sk.geoms.size(); ++gi) {
        const SketchGeom& g = sk.geoms[gi];
        if (g.kind == SketchGeomKind::Point) {
            err = "sketch_extrude: geometry " + std::to_string(gi) +
                  " is a point, which cannot be part of an extruded profile";
            return false;
        }
        if (g.kind == SketchGeomKind::Circle) {
            if (sk.geoms.size() != 1) {
                err = "sketch_extrude: a circle can only be a profile on its own, "
                      "not geometry " +
                      std::to_string(gi) + " of " + std::to_string(sk.geoms.size());
                return false;
            }
            const double r = g.p[2];
            int k = static_cast<int>(std::ceil(kTwoPi * std::sqrt(r / (8 * chord_tol))));
            k = std::max(16, std::min(1024, k));
            for (int i = 0; i < k; ++i) {
                const double a = kTwoPi * static_cast<double>(i) / static_cast<double>(k);
                pts.push_back({g.p[0] + r * std::cos(a), g.p[1] + r * std::sin(a)});
            }
            loop_closed = true;
            break;
        }
        if (g.kind == SketchGeomKind::Line) {
            const DVec2 a = geom_start(g), b = geom_end(g);
            if (!join(a, gi)) return false;
            pts.push_back(b);
            continue;
        }
        // Arc: sample counter-clockwise from a0 through the sweep,
        // with enough segments that the chord error stays under
        // chord_tol.
        const double sweep = arc_sweep(g);
        const double r = g.p[2];
        int k = static_cast<int>(std::ceil(sweep * std::sqrt(r / (8 * chord_tol))));
        k = std::max(4, std::min(1024, k));
        for (int i = 0; i <= k; ++i) {
            const double a = g.p[3] + sweep * static_cast<double>(i) / static_cast<double>(k);
            const DVec2 p{g.p[0] + r * std::cos(a), g.p[1] + r * std::sin(a)};
            if (i == 0) {
                if (!join(p, gi)) return false;
            } else {
                pts.push_back(p);
            }
        }
    }
    if (pts.size() < 3) {
        err = "sketch_extrude: profile has " + std::to_string(pts.size()) +
              " points, need at least 3";
        return false;
    }
    if (!loop_closed) {
        // The last point must meet the first: the chain closes.
        if (dlen(pts.back() - pts.front()) > kCloseTol) {
            err = "sketch_extrude: profile does not close: last point " + fmt2(pts.back()) +
                  " is " + std::to_string(dlen(pts.back() - pts.front())) +
                  " from the first point " + fmt2(pts.front());
            return false;
        }
        pts.pop_back();  // drop the duplicate closing point
    }
    if (pts.size() < 3) {
        err = "sketch_extrude: profile has " + std::to_string(pts.size()) +
              " distinct points, need at least 3";
        return false;
    }
    // Self-intersection: non-adjacent edges must not touch at all.
    const int n = static_cast<int>(pts.size());
    for (int i = 0; i < n; ++i) {
        const DVec2 a = pts[static_cast<size_t>(i)];
        const DVec2 b = pts[static_cast<size_t>((i + 1) % n)];
        for (int j = i + 1; j < n; ++j) {
            if (j == (i + 1) % n || i == (j + 1) % n) continue;  // adjacent, share a vertex
            const DVec2 c = pts[static_cast<size_t>(j)];
            const DVec2 d = pts[static_cast<size_t>((j + 1) % n)];
            if (segments_touch(a, b, c, d)) {
                err = "sketch_extrude: profile self-intersects: edge " + std::to_string(i) +
                      " crosses edge " + std::to_string(j);
                return false;
            }
        }
    }
    double area = 0;
    for (int i = 0; i < n; ++i) {
        const DVec2 a = pts[static_cast<size_t>(i)];
        const DVec2 b = pts[static_cast<size_t>((i + 1) % n)];
        area += a.x * b.y - b.x * a.y;
    }
    area *= 0.5;
    if (std::fabs(area) <= 1e-12) {
        err = "sketch_extrude: profile encloses no area";
        return false;
    }
    if (area < 0) std::reverse(pts.begin(), pts.end());  // counter-clockwise seen from +Z

    Solid solid;
    for (const DVec2& p : pts)
        solid.verts.push_back(Vec3{static_cast<float>(p.x), static_cast<float>(p.y), 0.0f});
    for (const DVec2& p : pts)
        solid.verts.push_back(
            Vec3{static_cast<float>(p.x), static_cast<float>(p.y), static_cast<float>(depth)});
    // Bottom cap: reversed profile order, so its outward normal is
    // -Z. Top cap: profile order, outward +Z.
    SolidFace bottom, top;
    for (int i = n - 1; i >= 0; --i) bottom.v.push_back(static_cast<uint32_t>(i));
    for (int i = 0; i < n; ++i) top.v.push_back(static_cast<uint32_t>(n + i));
    solid.faces.push_back(bottom);
    solid.faces.push_back(top);
    for (int i = 0; i < n; ++i) {
        const int j = (i + 1) % n;
        SolidFace side;
        side.v = {static_cast<uint32_t>(i), static_cast<uint32_t>(j),
                  static_cast<uint32_t>(n + j), static_cast<uint32_t>(n + i)};
        solid.faces.push_back(side);
    }
    for (auto& f : solid.faces) f.normal = newell_normal(solid, f);
    SolidStats st;
    if (!solid_check(solid, st, err)) {
        err = "sketch_extrude: extruded solid failed validation: " + err;
        return false;
    }
    out = std::move(solid);
    return true;
}

int find_sketch(const Scene& s, const std::string& name) {
    for (size_t i = 0; i < s.sketches.size(); ++i)
        if (s.sketches[i].name == name) return static_cast<int>(i);
    return -1;
}

}  // namespace kiln
