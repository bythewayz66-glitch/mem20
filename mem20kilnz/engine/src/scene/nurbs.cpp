#include "nurbs.hpp"

#include "scene.hpp"
#include "solid.hpp"

#include <algorithm>
#include <cmath>
#include <unordered_map>

// ---------------------------------------------------------------------------
// Double-precision helpers. The kernel stores Vec3 as float, but NURBS
// evaluation is decided by basis functions and knot arithmetic: doing
// that in float loses the exactness the circle test claims (a rational
// circle must evaluate on the circle to 1e-6). All NURBS math here
// runs in double and is cast back to float only when stored.
// ---------------------------------------------------------------------------
namespace kiln {
namespace {

struct D3 {
    double x = 0, y = 0, z = 0;
};

D3 d3(Vec3 v) { return {v.x, v.y, v.z}; }
Vec3 f3(D3 v) { return {static_cast<float>(v.x), static_cast<float>(v.y), static_cast<float>(v.z)}; }
D3 operator+(D3 a, D3 b) { return {a.x + b.x, a.y + b.y, a.z + b.z}; }
D3 operator-(D3 a, D3 b) { return {a.x - b.x, a.y - b.y, a.z - b.z}; }
D3 operator*(D3 a, double s) { return {a.x * s, a.y * s, a.z * s}; }
double dot(D3 a, D3 b) { return a.x * b.x + a.y * b.y + a.z * b.z; }
D3 cross(D3 a, D3 b) {
    return {a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x};
}
double len(D3 a) { return std::sqrt(dot(a, a)); }
D3 norm(D3 a) {
    double l = len(a);
    return l > 0 ? a * (1.0 / l) : D3{0, 0, 0};
}
bool finite_d(double v) { return v == v && v > -1e308 && v < 1e308; }

/// A homogeneous point: (w*P, w). Rational evaluation and
/// interpolation both run in homogeneous space, so weights are
/// interpolated exactly like positions and never handled as a
/// special case.
struct H4 {
    double x = 0, y = 0, z = 0, w = 0;
};

H4 operator+(H4 a, H4 b) { return {a.x + b.x, a.y + b.y, a.z + b.z, a.w + b.w}; }
H4 operator-(H4 a, H4 b) { return {a.x - b.x, a.y - b.y, a.z - b.z, a.w - b.w}; }
H4 operator*(H4 a, double s) { return {a.x * s, a.y * s, a.z * s, a.w * s}; }
H4 homog(Vec3 p, double w) { return {p.x * w, p.y * w, p.z * w, w}; }

constexpr double kTol = 1e-9;   // knot / weight comparison tolerance
constexpr double kPlanar = 1e-5; // profile planarity tolerance (world units)

/// Knot-span search (Piegl & Tiller A2.1). n is the last control
/// point index; U has length n+p+2. A parameter at or past the last
/// knot belongs to the last span.
int find_span(int n, int p, double u, const std::vector<double>& U) {
    if (u >= U[static_cast<size_t>(n) + 1]) return n;
    int low = p, high = n + 1, mid = (low + high) / 2;
    while (u < U[static_cast<size_t>(mid)] || u >= U[static_cast<size_t>(mid) + 1]) {
        if (u < U[static_cast<size_t>(mid)]) high = mid;
        else low = mid;
        mid = (low + high) / 2;
    }
    return mid;
}

/// Basis functions (Piegl & Tiller A2.2). N has length p+1 and holds
/// N_{span-p..span}(u).
void basis_funs(int span, double u, int p, const std::vector<double>& U,
                std::vector<double>& N) {
    N.assign(static_cast<size_t>(p) + 1, 0.0);
    std::vector<double> left(static_cast<size_t>(p) + 1, 0.0);
    std::vector<double> right(static_cast<size_t>(p) + 1, 0.0);
    N[0] = 1.0;
    for (int j = 1; j <= p; ++j) {
        left[static_cast<size_t>(j)] = u - U[static_cast<size_t>(span) + 1 - static_cast<size_t>(j)];
        right[static_cast<size_t>(j)] = U[static_cast<size_t>(span) + static_cast<size_t>(j)] - u;
        double saved = 0.0;
        for (int r = 0; r < j; ++r) {
            const double temp =
                N[static_cast<size_t>(r)] /
                (right[static_cast<size_t>(r) + 1] + left[static_cast<size_t>(j) - static_cast<size_t>(r)]);
            N[static_cast<size_t>(r)] = saved + right[static_cast<size_t>(r) + 1] * temp;
            saved = left[static_cast<size_t>(j) - static_cast<size_t>(r)] * temp;
        }
        N[static_cast<size_t>(j)] = saved;
    }
}

/// Evaluate a homogeneous B-spline curve (control points H, degree p,
/// knots U) at u. Returns (A, w): the point is A/w.
H4 eval_homog_curve(const std::vector<H4>& H, int p, const std::vector<double>& U,
                    double u) {
    const int n = static_cast<int>(H.size()) - 1;
    const int span = find_span(n, p, u, U);
    std::vector<double> N;
    basis_funs(span, u, p, U, N);
    H4 acc{0, 0, 0, 0};
    for (int j = 0; j <= p; ++j) {
        const int idx = span - p + j;
        acc = acc + H[static_cast<size_t>(idx)] * N[static_cast<size_t>(j)];
    }
    return acc;
}

/// Derivative control points of a homogeneous B-spline curve, in
/// homogeneous space (Piegl & Tiller A4.2): D_i = p (H_{i+1} - H_i) /
/// (U_{i+p+1} - U_{i+1}); a zero denominator (repeated knots) gives a
/// zero vector, not a division by zero. The derivative knots are U
/// without its first and last entries.
std::vector<H4> deriv_control_points(const std::vector<H4>& H, int p,
                                     const std::vector<double>& U) {
    std::vector<H4> D;
    for (size_t i = 0; i + 1 < H.size(); ++i) {
        const double den = U[i + static_cast<size_t>(p) + 1] - U[i + 1];
        if (std::fabs(den) < 1e-14) D.push_back(H4{0, 0, 0, 0});
        else D.push_back((H[i + 1] - H[i]) * (static_cast<double>(p) / den));
    }
    return D;
}

std::vector<double> deriv_knots(const std::vector<double>& U) {
    if (U.size() <= 2) return U;
    return std::vector<double>(U.begin() + 1, U.end() - 1);
}

/// Evaluate a homogeneous tensor-product surface (control net H,
/// degrees pu/pv, knots U/V) at (u, v). Returns (A, w).
H4 eval_homog_surface(const std::vector<std::vector<H4>>& H, int pu, int pv,
                      const std::vector<double>& U, const std::vector<double>& V,
                      double u, double v) {
    const int nu = static_cast<int>(H[0].size()) - 1;
    const int nv = static_cast<int>(H.size()) - 1;
    const int span_u = find_span(nu, pu, u, U);
    const int span_v = find_span(nv, pv, v, V);
    std::vector<double> Nu, Nv;
    basis_funs(span_u, u, pu, U, Nu);
    basis_funs(span_v, v, pv, V, Nv);
    H4 acc{0, 0, 0, 0};
    for (int j = 0; j <= pv; ++j) {
        const int vj = span_v - pv + j;
        H4 row{0, 0, 0, 0};
        for (int i = 0; i <= pu; ++i) {
            const int ui = span_u - pu + i;
            row = row + H[static_cast<size_t>(vj)][static_cast<size_t>(ui)] *
                            Nu[static_cast<size_t>(i)];
        }
        acc = acc + row * Nv[static_cast<size_t>(j)];
    }
    return acc;
}

/// Solve A * X = B for several right-hand sides at once, by Gaussian
/// elimination with partial pivoting. A is m x m, B is m x k. False
/// when the matrix is singular (a pivot below 1e-12).
bool solve_linear(std::vector<std::vector<double>> A, std::vector<std::vector<double>> B,
                  std::vector<std::vector<double>>& X) {
    const size_t m = A.size();
    if (m == 0 || B.size() != m) return false;
    const size_t k = B[0].size();
    for (size_t col = 0; col < m; ++col) {
        size_t piv = col;
        double best = std::fabs(A[col][col]);
        for (size_t r = col + 1; r < m; ++r) {
            if (std::fabs(A[r][col]) > best) {
                best = std::fabs(A[r][col]);
                piv = r;
            }
        }
        if (best < 1e-12) return false;
        if (piv != col) {
            std::swap(A[piv], A[col]);
            std::swap(B[piv], B[col]);
        }
        const double diag = A[col][col];
        for (size_t r = col + 1; r < m; ++r) {
            const double f = A[r][col] / diag;
            if (f == 0.0) continue;
            for (size_t c = col; c < m; ++c) A[r][c] -= f * A[col][c];
            for (size_t c = 0; c < k; ++c) B[r][c] -= f * B[col][c];
        }
    }
    X.assign(m, std::vector<double>(k, 0.0));
    for (size_t ii = m; ii-- > 0;) {
        for (size_t c = 0; c < k; ++c) {
            double s = B[ii][c];
            for (size_t j = ii + 1; j < m; ++j) s -= A[ii][j] * X[j][c];
            X[ii][c] = s / A[ii][ii];
        }
    }
    return true;
}

/// Global interpolation (Piegl & Tiller A9.1): given m rows of
/// homogeneous points and a degree, find the control rows whose
/// surface passes through every data row exactly. Parameters are
/// uniform; the knot vector is the averaging formula. The basis
/// matrix is factored once and applied to every component of every
/// row, so a 64-station sweep costs one small solve, not 64.
bool interpolate_rows(const std::vector<std::vector<H4>>& rows, int degree,
                      std::vector<std::vector<H4>>& ctrl, std::vector<double>& knots) {
    const size_t m = rows.size();
    if (m < 2) return false;
    const int p = std::min(degree, static_cast<int>(m) - 1);
    std::vector<double> t(m);
    for (size_t j = 0; j < m; ++j) t[j] = static_cast<double>(j) / static_cast<double>(m - 1);
    knots.assign(m + static_cast<size_t>(p) + 1, 0.0);
    for (int j = 0; j <= p; ++j) knots[static_cast<size_t>(j)] = 0.0;
    for (size_t j = 1; j + static_cast<size_t>(p) < m; ++j) {
        double s = 0.0;
        for (int i = 0; i < p; ++i) s += t[j + static_cast<size_t>(i)];
        knots[j + static_cast<size_t>(p)] = s / p;
    }
    for (size_t j = m; j < knots.size(); ++j) knots[j] = 1.0;
    // Basis matrix N[j][i] = basis function i at parameter t_j.
    const int n = static_cast<int>(m) - 1;
    std::vector<std::vector<double>> N(m, std::vector<double>(m, 0.0));
    for (size_t j = 0; j < m; ++j) {
        const int span = find_span(n, p, t[j], knots);
        std::vector<double> b;
        basis_funs(span, t[j], p, knots, b);
        for (int i = 0; i <= p; ++i) N[j][static_cast<size_t>(span - p + i)] = b[static_cast<size_t>(i)];
    }
    const size_t cols = rows[0].size();
    std::vector<std::vector<double>> rhs(m, std::vector<double>(cols * 4, 0.0));
    for (size_t j = 0; j < m; ++j)
        for (size_t c = 0; c < cols; ++c) {
            rhs[j][c * 4 + 0] = rows[j][c].x;
            rhs[j][c * 4 + 1] = rows[j][c].y;
            rhs[j][c * 4 + 2] = rows[j][c].z;
            rhs[j][c * 4 + 3] = rows[j][c].w;
        }
    std::vector<std::vector<double>> sol;
    if (!solve_linear(N, rhs, sol)) return false;
    ctrl.assign(m, std::vector<H4>(cols));
    for (size_t j = 0; j < m; ++j)
        for (size_t c = 0; c < cols; ++c)
            ctrl[j][c] = {sol[j][c * 4 + 0], sol[j][c * 4 + 1], sol[j][c * 4 + 2],
                          sol[j][c * 4 + 3]};
    return true;
}

}  // namespace

std::vector<double> nurbs_uniform_knots(size_t count, int p) {
    const size_t n = count - 1;
    std::vector<double> U(n + static_cast<size_t>(p) + 2, 0.0);
    for (size_t i = 0; i < U.size(); ++i) {
        if (i <= static_cast<size_t>(p)) U[i] = 0.0;
        else if (i >= n + 1) U[i] = 1.0;
        else U[i] = static_cast<double>(i - static_cast<size_t>(p)) /
                    static_cast<double>(n - static_cast<size_t>(p) + 1);
    }
    return U;
}

bool valid_knots(const std::vector<double>& U, int p, size_t count, std::string& err) {
    const size_t n = count - 1;
    if (U.size() != n + static_cast<size_t>(p) + 2) {
        err = "knot vector has length " + std::to_string(U.size()) + ", expected " +
              std::to_string(n + static_cast<size_t>(p) + 2) + " for " +
              std::to_string(count) + " control points of degree " + std::to_string(p);
        return false;
    }
    for (double v : U)
        if (!finite_d(v)) {
            err = "knot vector contains a non-finite value";
            return false;
        }
    for (size_t i = 1; i < U.size(); ++i)
        if (U[i] < U[i - 1] - kTol) {
            err = "knot vector is not non-decreasing";
            return false;
        }
    for (int i = 0; i <= p; ++i)
        if (std::fabs(U[static_cast<size_t>(i)] - U[0]) > kTol) {
            err = "knot vector is not clamped at the start (first " + std::to_string(p + 1) +
                  " knots must be equal)";
            return false;
        }
    for (size_t i = U.size() - static_cast<size_t>(p) - 1; i < U.size(); ++i)
        if (std::fabs(U[i] - U.back()) > kTol) {
            err = "knot vector is not clamped at the end (last " + std::to_string(p + 1) +
                  " knots must be equal)";
            return false;
        }
    if (!(U[static_cast<size_t>(p)] < U[n + 1])) {
        err = "knot vector has no parameter range (first and last distinct knots coincide)";
        return false;
    }
    return true;
}

bool points_coincide(Vec3 a, Vec3 b) { return len(d3(a) - d3(b)) <= 1e-9; }

std::string fmt(double v) {
    char buf[64];
    std::snprintf(buf, sizeof(buf), "%.6f", v);
    return buf;
}

bool nurbs_validate_curve(const NurbsCurve& c, std::string& err) {
    if (c.degree < 1 || c.degree > 10) {
        err = "curve degree must be 1..10, got " + std::to_string(c.degree);
        return false;
    }
    if (c.points.size() < static_cast<size_t>(c.degree) + 1) {
        err = "curve has " + std::to_string(c.points.size()) +
              " control points, need at least " + std::to_string(c.degree + 1) +
              " for degree " + std::to_string(c.degree);
        return false;
    }
    for (const Vec3& p : c.points)
        if (!finite_d(p.x) || !finite_d(p.y) || !finite_d(p.z)) {
            err = "curve has a non-finite control point";
            return false;
        }
    if (c.weights.size() != c.points.size()) {
        err = "curve has " + std::to_string(c.weights.size()) + " weights for " +
              std::to_string(c.points.size()) + " control points";
        return false;
    }
    for (double w : c.weights)
        if (!(w > 0.0) || !finite_d(w)) {
            err = "curve weights must be positive and finite";
            return false;
        }
    return valid_knots(c.knots, c.degree, c.points.size(), err);
}

bool nurbs_validate_surface(const NurbsSurface& s, std::string& err) {
    if (s.degree_u < 1 || s.degree_u > 10 || s.degree_v < 1 || s.degree_v > 10) {
        err = "surface degrees must be 1..10, got " + std::to_string(s.degree_u) + " x " +
              std::to_string(s.degree_v);
        return false;
    }
    if (s.points.empty() || s.points[0].empty()) {
        err = "surface has no control points";
        return false;
    }
    const size_t rows = s.points.size(), cols = s.points[0].size();
    for (const auto& row : s.points)
        if (row.size() != cols) {
            err = "surface control net is ragged (rows have different lengths)";
            return false;
        }
    if (s.weights.size() != rows) {
        err = "surface has " + std::to_string(s.weights.size()) + " weight rows for " +
              std::to_string(rows) + " point rows";
        return false;
    }
    for (size_t r = 0; r < rows; ++r) {
        if (s.weights[r].size() != cols) {
            err = "surface weight row " + std::to_string(r) + " has the wrong length";
            return false;
        }
        for (size_t c = 0; c < cols; ++c) {
            const Vec3& p = s.points[r][c];
            if (!finite_d(p.x) || !finite_d(p.y) || !finite_d(p.z)) {
                err = "surface has a non-finite control point";
                return false;
            }
            if (!(s.weights[r][c] > 0.0) || !finite_d(s.weights[r][c])) {
                err = "surface weights must be positive and finite";
                return false;
            }
        }
    }
    if (cols < static_cast<size_t>(s.degree_u) + 1 || rows < static_cast<size_t>(s.degree_v) + 1) {
        err = "surface needs at least " + std::to_string(s.degree_u + 1) + " x " +
              std::to_string(s.degree_v + 1) + " control points, got " + std::to_string(cols) +
              " x " + std::to_string(rows);
        return false;
    }
    if (!valid_knots(s.knots_u, s.degree_u, cols, err)) return false;
    if (!valid_knots(s.knots_v, s.degree_v, rows, err)) return false;
    return true;
}

double nurbs_curve_u_min(const NurbsCurve& c) { return c.knots[static_cast<size_t>(c.degree)]; }
double nurbs_curve_u_max(const NurbsCurve& c) {
    return c.knots[c.knots.size() - static_cast<size_t>(c.degree) - 1];
}
double nurbs_surface_u_min(const NurbsSurface& s) {
    return s.knots_u[static_cast<size_t>(s.degree_u)];
}
double nurbs_surface_u_max(const NurbsSurface& s) {
    return s.knots_u[s.knots_u.size() - static_cast<size_t>(s.degree_u) - 1];
}
double nurbs_surface_v_min(const NurbsSurface& s) {
    return s.knots_v[static_cast<size_t>(s.degree_v)];
}
double nurbs_surface_v_max(const NurbsSurface& s) {
    return s.knots_v[s.knots_v.size() - static_cast<size_t>(s.degree_v) - 1];
}

Vec3 nurbs_curve_point(const NurbsCurve& c, double u) {
    std::vector<H4> H;
    H.reserve(c.points.size());
    for (size_t i = 0; i < c.points.size(); ++i) H.push_back(homog(c.points[i], c.weights[i]));
    const H4 h = eval_homog_curve(H, c.degree, c.knots, u);
    if (std::fabs(h.w) < 1e-14) return f3({h.x, h.y, h.z});
    return f3({h.x / h.w, h.y / h.w, h.z / h.w});
}

Vec3 nurbs_curve_tangent(const NurbsCurve& c, double u) {
    std::vector<H4> H;
    H.reserve(c.points.size());
    for (size_t i = 0; i < c.points.size(); ++i) H.push_back(homog(c.points[i], c.weights[i]));
    const H4 h = eval_homog_curve(H, c.degree, c.knots, u);
    if (std::fabs(h.w) < 1e-14) return Vec3{0, 0, 0};
    const D3 p{h.x / h.w, h.y / h.w, h.z / h.w};
    const std::vector<H4> D = deriv_control_points(H, c.degree, c.knots);
    const std::vector<double> Uk = deriv_knots(c.knots);
    const H4 dh = eval_homog_curve(D, c.degree - 1, Uk, u);
    // C' = (A' - C * w') / w, where (A', w') is the homogeneous derivative.
    const D3 ap{dh.x, dh.y, dh.z};
    const D3 deriv = (ap - p * dh.w) * (1.0 / h.w);
    return f3(norm(deriv));
}

Vec3 nurbs_surface_point(const NurbsSurface& s, double u, double v) {
    std::vector<std::vector<H4>> H(s.points.size(),
                                    std::vector<H4>(s.points[0].size()));
    for (size_t r = 0; r < s.points.size(); ++r)
        for (size_t c = 0; c < s.points[r].size(); ++c)
            H[r][c] = homog(s.points[r][c], s.weights[r][c]);
    const H4 h = eval_homog_surface(H, s.degree_u, s.degree_v, s.knots_u, s.knots_v, u, v);
    if (std::fabs(h.w) < 1e-14) return f3({h.x, h.y, h.z});
    return f3({h.x / h.w, h.y / h.w, h.z / h.w});
}

Vec3 nurbs_surface_normal(const NurbsSurface& s, double u, double v) {
    const size_t rows = s.points.size(), cols = s.points[0].size();
    std::vector<std::vector<H4>> H(rows, std::vector<H4>(cols));
    for (size_t r = 0; r < rows; ++r)
        for (size_t c = 0; c < cols; ++c) H[r][c] = homog(s.points[r][c], s.weights[r][c]);
    const H4 h = eval_homog_surface(H, s.degree_u, s.degree_v, s.knots_u, s.knots_v, u, v);
    if (std::fabs(h.w) < 1e-14) return Vec3{0, 0, 0};
    const D3 p{h.x / h.w, h.y / h.w, h.z / h.w};
    // u-partial: derivative control net in u.
    std::vector<std::vector<H4>> du(rows, std::vector<H4>(cols - 1));
    for (size_t r = 0; r < rows; ++r) {
        std::vector<H4> row;
        for (size_t c = 0; c < cols; ++c) row.push_back(H[r][c]);
        const std::vector<H4> d = deriv_control_points(row, s.degree_u, s.knots_u);
        for (size_t c = 0; c < d.size(); ++c) du[r][c] = d[c];
    }
    const std::vector<double> uk = deriv_knots(s.knots_u);
    const H4 hu = eval_homog_surface(du, s.degree_u - 1, s.degree_v, uk, s.knots_v, u, v);
    const D3 su = (D3{hu.x, hu.y, hu.z} - p * hu.w) * (1.0 / h.w);
    // v-partial: derivative control net in v.
    std::vector<std::vector<H4>> dv(rows - 1, std::vector<H4>(cols));
    for (size_t c = 0; c < cols; ++c) {
        std::vector<H4> col;
        for (size_t r = 0; r < rows; ++r) col.push_back(H[r][c]);
        const std::vector<H4> d = deriv_control_points(col, s.degree_v, s.knots_v);
        for (size_t r = 0; r < d.size(); ++r) dv[r][c] = d[r];
    }
    const std::vector<double> vk = deriv_knots(s.knots_v);
    const H4 hv = eval_homog_surface(dv, s.degree_u, s.degree_v - 1, s.knots_u, vk, u, v);
    const D3 sv = (D3{hv.x, hv.y, hv.z} - p * hv.w) * (1.0 / h.w);
    return f3(norm(cross(su, sv)));
}

NurbsCurve nurbs_circle_curve(Vec3 center, double radius, const std::string& axis) {
    // Exact rational circle: degree 2, 4 arcs of 90 degrees. Control
    // points alternate between points on the circle (even) and the
    // intersection of the neighbouring tangents (odd). Weights
    // alternate 1 and cos(45deg) = sqrt(2)/2. The curve is closed:
    // first and last control points coincide.
    NurbsCurve c;
    c.degree = 2;
    const double w = std::sqrt(2.0) / 2.0;
    // Odd control points sit at the intersection of the neighbouring
    // tangents: (±radius, ±radius). Their distance from the centre
    // is radius / cos(45deg) = radius * sqrt(2); the coordinates
    // themselves are radius, not radius / cos(45deg) — putting the
    // larger value in the coordinates makes a puffy, non-convex
    // control polygon instead of a circle.
    const double s = radius;
    const double pts[9][2] = {{radius, 0}, {s, s}, {0, radius}, {-s, s}, {-radius, 0},
                              {-s, -s}, {0, -radius}, {s, -s}, {radius, 0}};
    const double ws[9] = {1, w, 1, w, 1, w, 1, w, 1};
    for (int i = 0; i < 9; ++i) {
        // Rotate the OFFSET into the axis plane, then add the centre
        // (#579: rotating centre+offset rotated the centre too, so a
        // profile declared at x=pos landed at z=-pos and x/y lofts
        // collapsed coplanar; only z, the identity, worked).
        Vec3 off{static_cast<float>(pts[i][0]), static_cast<float>(pts[i][1]), 0.0f};
        if (axis == "x") off = {off.z, off.y, -off.x};  // rotate about Y +90deg: Z -> X
        else if (axis == "y") off = {off.x, off.z, -off.y};  // rotate about X -90deg: Z -> Y
        c.points.push_back({center.x + off.x, center.y + off.y, center.z + off.z});
        c.weights.push_back(ws[i]);
    }
    c.knots = {0, 0, 0, 0.25, 0.25, 0.5, 0.5, 0.75, 0.75, 1, 1, 1};
    c.closed = true;
    return c;
}

bool nurbs_loft_surface(const std::vector<const NurbsCurve*>& profiles, NurbsSurface& out,
                        std::string& err) {
    if (profiles.size() < 2) {
        err = "loft needs at least two profiles, got " + std::to_string(profiles.size());
        return false;
    }
    const NurbsCurve& first = *profiles[0];
    for (size_t i = 1; i < profiles.size(); ++i) {
        const NurbsCurve& p = *profiles[i];
        if (p.degree != first.degree || p.points.size() != first.points.size()) {
            err = "loft: profile '" + p.name + "' is not compatible with '" + first.name +
                  "' (degree " + std::to_string(p.degree) + " / " +
                  std::to_string(p.points.size()) + " control points vs degree " +
                  std::to_string(first.degree) + " / " + std::to_string(first.points.size()) +
                  "); loft needs the same degree and control-point count on every profile";
            return false;
        }
        for (size_t k = 0; k < first.knots.size(); ++k)
            if (std::fabs(p.knots[k] - first.knots[k]) > kTol) {
                err = "loft: profile '" + p.name + "' has a different knot vector from '" +
                      first.name + "'; loft needs identical knots on every profile";
                return false;
            }
        for (size_t k = 0; k < first.weights.size(); ++k)
            if (std::fabs(p.weights[k] - first.weights[k]) > kTol) {
                err = "loft: profile '" + p.name + "' has different weights from '" +
                      first.name + "'; loft needs identical weights on every profile";
                return false;
            }
    }
    // Rows are the profiles' control points in homogeneous space;
    // global interpolation makes the surface pass through every
    // profile exactly. Two profiles give degree 1: the exact ruled
    // loft. More profiles give degree min(3, m-1).
    std::vector<std::vector<H4>> rows;
    for (const NurbsCurve* p : profiles) {
        std::vector<H4> row;
        for (size_t i = 0; i < p->points.size(); ++i) row.push_back(homog(p->points[i], p->weights[i]));
        rows.push_back(std::move(row));
    }
    const int degree_v = std::min(3, static_cast<int>(profiles.size()) - 1);
    std::vector<std::vector<H4>> ctrl;
    std::vector<double> knots_v;
    if (!interpolate_rows(rows, degree_v, ctrl, knots_v)) {
        err = "loft: interpolation through the profiles failed (singular basis matrix)";
        return false;
    }
    out.degree_u = first.degree;
    out.degree_v = degree_v;
    out.knots_u = first.knots;
    out.knots_v = knots_v;
    out.points.assign(ctrl.size(), std::vector<Vec3>(ctrl[0].size()));
    out.weights.assign(ctrl.size(), std::vector<double>(ctrl[0].size()));
    for (size_t r = 0; r < ctrl.size(); ++r)
        for (size_t c = 0; c < ctrl[r].size(); ++c) {
            const H4& h = ctrl[r][c];
            if (std::fabs(h.w) < 1e-14 || h.w <= 0) {
                err = "loft: interpolation produced a non-positive weight";
                return false;
            }
            out.points[r][c] = f3({h.x / h.w, h.y / h.w, h.z / h.w});
            out.weights[r][c] = h.w;
        }
    return true;
}

bool nurbs_sweep_surface(const NurbsCurve& profile, const NurbsCurve& path, int stations,
                         NurbsSurface& out, std::string& err) {
    if (stations < 2) {
        err = "sweep needs at least 2 stations, got " + std::to_string(stations);
        return false;
    }
    // The profile is defined in the XY plane: its control points are
    // 2D offsets (x, y) in the frame plane at each station.
    for (const Vec3& p : profile.points)
        if (std::fabs(p.z) > 1e-6) {
            err = "sweep: profile '" + profile.name +
                  "' does not lie in the XY plane (a control point has z = " + fmt(p.z) +
                  "); the sweep profile must be a planar curve in XY, placed by the "
                  "path frames";
            return false;
        }
    const double u0 = nurbs_curve_u_min(path), u1 = nurbs_curve_u_max(path);
    std::vector<std::vector<H4>> rows;
    D3 normal{0, 0, 0};
    bool have_normal = false;
    for (int j = 0; j < stations; ++j) {
        const double t = u0 + (u1 - u0) * static_cast<double>(j) / static_cast<double>(stations - 1);
        const D3 origin = d3(nurbs_curve_point(path, t));
        const Vec3 tan = nurbs_curve_tangent(path, t);
        const D3 tangent = d3(tan);
        if (len(tangent) < 1e-9) {
            err = "sweep: path '" + path.name + "' has a zero tangent at parameter " + fmt(t) +
                  " (a cusp or a repeated control point); the sweep frame is undefined there";
            return false;
        }
        if (!have_normal) {
            // Initial frame: the coordinate axis least aligned with
            // the tangent, so the frame is never degenerate.
            const D3 axes[3] = {{1, 0, 0}, {0, 1, 0}, {0, 0, 1}};
            double best = 2.0;
            D3 axis{0, 0, 1};
            for (const D3& a : axes) {
                const double d = std::fabs(dot(a, tangent));
                if (d < best) {
                    best = d;
                    axis = a;
                }
            }
            normal = norm(axis - tangent * dot(axis, tangent));
            have_normal = true;
        } else {
            // Parallel transport: carry the previous normal forward,
            // removing only the part along the new tangent. The frame
            // never twists around the path.
            normal = norm(normal - tangent * dot(normal, tangent));
            if (len(normal) < 1e-9) {
                err = "sweep: parallel transport failed at station " + std::to_string(j) +
                      " (the path turns back on itself); the frame is undefined there";
                return false;
            }
        }
        const D3 binormal = norm(cross(tangent, normal));
        std::vector<H4> row;
        for (size_t i = 0; i < profile.points.size(); ++i) {
            const D3 p = d3(profile.points[i]);
            const D3 q = origin + normal * p.x + binormal * p.y;
            row.push_back(homog(f3(q), profile.weights[i]));
        }
        rows.push_back(std::move(row));
    }
    const int degree_v = std::min(3, stations - 1);
    std::vector<std::vector<H4>> ctrl;
    std::vector<double> knots_v;
    if (!interpolate_rows(rows, degree_v, ctrl, knots_v)) {
        err = "sweep: interpolation through the station rows failed (singular basis matrix)";
        return false;
    }
    out.degree_u = profile.degree;
    out.degree_v = degree_v;
    out.knots_u = profile.knots;
    out.knots_v = knots_v;
    out.points.assign(ctrl.size(), std::vector<Vec3>(ctrl[0].size()));
    out.weights.assign(ctrl.size(), std::vector<double>(ctrl[0].size()));
    for (size_t r = 0; r < ctrl.size(); ++r)
        for (size_t c = 0; c < ctrl[r].size(); ++c) {
            const H4& h = ctrl[r][c];
            if (std::fabs(h.w) < 1e-14 || h.w <= 0) {
                err = "sweep: interpolation produced a non-positive weight";
                return false;
            }
            out.points[r][c] = f3({h.x / h.w, h.y / h.w, h.z / h.w});
            out.weights[r][c] = h.w;
        }
    return true;
}

bool nurbs_revolve_surface(const NurbsCurve& profile, NurbsSurface& out, std::string& err) {
    // The profile lives in the XZ plane (y ~ 0) with x >= 0: x is the
    // radius from the Z axis, z is the height. Anything else makes a
    // self-intersecting surface of revolution, not a solid.
    for (const Vec3& p : profile.points) {
        if (std::fabs(p.y) > 1e-6) {
            err = "revolve: profile '" + profile.name +
                  "' does not lie in the XZ plane (a control point has y = " + fmt(p.y) +
                  "); the revolve profile must be a planar curve in XZ, revolved about Z";
            return false;
        }
        if (p.x < -1e-9) {
            err = "revolve: profile '" + profile.name + "' crosses the axis (a control point "
                  "has x = " +
                  fmt(p.x) + "); the profile must stay at radius >= 0";
            return false;
        }
    }
    // Exact ring construction: the same rational-circle arcs as
    // nurbs_circle_curve, one ring per profile control point.
    const double w = std::sqrt(2.0) / 2.0;
    const double ring_w[9] = {1, w, 1, w, 1, w, 1, w, 1};
    const double ang[9] = {0, 45, 90, 135, 180, 225, 270, 315, 360};
    out.degree_u = profile.degree;
    out.degree_v = 2;
    out.knots_u = profile.knots;
    out.knots_v = {0, 0, 0, 0.25, 0.25, 0.5, 0.5, 0.75, 0.75, 1, 1, 1};
    out.points.assign(9, std::vector<Vec3>(profile.points.size()));
    out.weights.assign(9, std::vector<double>(profile.points.size()));
    for (int v = 0; v < 9; ++v) {
        const double a = ang[v] * 3.14159265358979323846 / 180.0;
        const double ca = std::cos(a), sa = std::sin(a);
        for (size_t u = 0; u < profile.points.size(); ++u) {
            const Vec3& p = profile.points[u];
            // Radius x at angle a; the odd ring points sit at
            // radius / cos(45deg), the tangent intersection, exactly
            // as in the circle construction.
            const double r = (v % 2 == 0) ? p.x : p.x / w;
            out.points[static_cast<size_t>(v)][u] = {
                static_cast<float>(r * ca), static_cast<float>(r * sa), p.z};
            out.weights[static_cast<size_t>(v)][u] = profile.weights[u] * ring_w[v];
        }
    }
    return true;
}

namespace {

// --- Tessellation ----------------------------------------------------------
// A grid point, welded by position: periodic seams (a closed profile,
// a full revolution) and poles (a ring of radius 0) collapse to one
// vertex, so the tessellated surface has no seam crack and no hole
// at a pole. Quantised hashing with neighbour search, the same
// pattern as the boolean welder in solid.cpp.

struct WeldKey {
    long long x, y, z;
    bool operator==(const WeldKey& o) const { return x == o.x && y == o.y && z == o.z; }
};
struct WeldHash {
    size_t operator()(const WeldKey& k) const {
        return std::hash<long long>{}(k.x * 73856093LL ^ k.y * 19349663LL ^ k.z * 83492791LL);
    }
};

constexpr double kWeld = 1e-9;

/// Add a grid point, returning its welded index.
uint32_t weld_add(std::vector<Vec3>& verts,
                  std::unordered_map<WeldKey, std::vector<uint32_t>, WeldHash>& grid, Vec3 p) {
    const long long cx = static_cast<long long>(std::floor(p.x / kWeld));
    const long long cy = static_cast<long long>(std::floor(p.y / kWeld));
    const long long cz = static_cast<long long>(std::floor(p.z / kWeld));
    for (long long dx = -1; dx <= 1; ++dx)
        for (long long dy = -1; dy <= 1; ++dy)
            for (long long dz = -1; dz <= 1; ++dz) {
                auto it = grid.find(WeldKey{cx + dx, cy + dy, cz + dz});
                if (it == grid.end()) continue;
                for (uint32_t cand : it->second) {
                    const Vec3& q = verts[cand];
                    if (std::fabs(q.x - p.x) <= kWeld && std::fabs(q.y - p.y) <= kWeld &&
                        std::fabs(q.z - p.z) <= kWeld)
                        return cand;
                }
            }
    const uint32_t idx = static_cast<uint32_t>(verts.size());
    verts.push_back(p);
    grid[WeldKey{cx, cy, cz}].push_back(idx);
    return idx;
}

double tri_area_d(D3 a, D3 b, D3 c) { return 0.5 * len(cross(b - a, c - a)); }

/// Signed volume of a triangle mesh (divergence theorem). Negative
/// means the winding is inward.
double mesh_signed_volume(const Mesh& m) {
    double v = 0.0;
    for (const Face& f : m.faces) {
        if (f.v.size() < 3) continue;
        const D3 a = d3(m.positions[f.v[0]]);
        for (size_t i = 1; i + 1 < f.v.size(); ++i)
            v += dot(a, cross(d3(m.positions[f.v[i]]), d3(m.positions[f.v[i + 1]]))) / 6.0;
    }
    return v;
}

/// Tessellate a surface to a mesh and return the four boundary
/// loops (vertex indices, in order): v=0 row, v=1 row, u=0 column,
/// u=1 column. A loop that collapses to one vertex (a pole) comes
/// back with a single entry.
void tessellate_grid(const NurbsSurface& s, int nu, int nv, Mesh& out,
                     std::vector<uint32_t>& loop_v0, std::vector<uint32_t>& loop_v1,
                     std::vector<uint32_t>& loop_u0, std::vector<uint32_t>& loop_u1) {
    const double umin = nurbs_surface_u_min(s), umax = nurbs_surface_u_max(s);
    const double vmin = nurbs_surface_v_min(s), vmax = nurbs_surface_v_max(s);
    std::vector<Vec3> verts;
    std::unordered_map<WeldKey, std::vector<uint32_t>, WeldHash> grid;
    // index[i][j]: i = u sample, j = v sample.
    std::vector<std::vector<uint32_t>> idx(static_cast<size_t>(nu) + 1,
                                           std::vector<uint32_t>(static_cast<size_t>(nv) + 1, 0));
    for (int i = 0; i <= nu; ++i) {
        const double u = umin + (umax - umin) * static_cast<double>(i) / nu;
        for (int j = 0; j <= nv; ++j) {
            const double v = vmin + (vmax - vmin) * static_cast<double>(j) / nv;
            idx[static_cast<size_t>(i)][static_cast<size_t>(j)] =
                weld_add(verts, grid, nurbs_surface_point(s, u, v));
        }
    }
    out.positions = verts;
    out.faces.clear();
    out.corner_attr.clear();
    // Grid UVs (#584): loft/sweep/revolve meshes carried no UVs, so a
    // base-colour texture sampled texel (0,0) everywhere. The surface
    // parameters are the natural chart: u across, v along, seam
    // corners at u=1 where the wrap closes.
    auto add_tri = [&](uint32_t a, uint32_t b, uint32_t c, Vec2 ua, Vec2 ub,
                       Vec2 uc) {
        if (a == b || b == c || a == c) return;
        if (tri_area_d(d3(verts[a]), d3(verts[b]), d3(verts[c])) <= 1e-12) return;
        Face f;
        f.v = {a, b, c};
        out.faces.push_back(f);
        for (Vec2 uv : {ua, ub, uc}) {
            CornerAttr ca;
            ca.uv = uv;
            ca.has_uv = true;
            ca.has_normal = false;
            out.corner_attr.push_back(ca);
        }
    };
    for (int i = 0; i < nu; ++i)
        for (int j = 0; j < nv; ++j) {
            const uint32_t a = idx[static_cast<size_t>(i)][static_cast<size_t>(j)];
            const uint32_t b = idx[static_cast<size_t>(i) + 1][static_cast<size_t>(j)];
            const uint32_t c = idx[static_cast<size_t>(i) + 1][static_cast<size_t>(j) + 1];
            const uint32_t d = idx[static_cast<size_t>(i)][static_cast<size_t>(j) + 1];
            const float u0 = float(i) / float(nu), u1 = float(i + 1) / float(nu);
            const float v0 = float(j) / float(nv), v1 = float(j + 1) / float(nv);
            add_tri(a, b, c, {u0, v0}, {u1, v0}, {u1, v1});
            add_tri(a, c, d, {u0, v0}, {u1, v1}, {u0, v1});
        }
    out.smooth = false;
    // Boundary loops, deduplicated in order (a pole collapses to one entry).
    auto dedupe = [](const std::vector<uint32_t>& in) {
        std::vector<uint32_t> out;
        for (uint32_t v : in)
            if (out.empty() || out.back() != v) out.push_back(v);
        if (out.size() > 1 && out.front() == out.back()) out.pop_back();
        return out;
    };
    for (int i = 0; i <= nu; ++i) loop_v0.push_back(idx[static_cast<size_t>(i)][0]);
    for (int i = 0; i <= nu; ++i) loop_v1.push_back(idx[static_cast<size_t>(i)][static_cast<size_t>(nv)]);
    for (int j = 0; j <= nv; ++j) loop_u0.push_back(idx[0][static_cast<size_t>(j)]);
    for (int j = 0; j <= nv; ++j) loop_u1.push_back(idx[static_cast<size_t>(nu)][static_cast<size_t>(j)]);
    loop_v0 = dedupe(loop_v0);
    loop_v1 = dedupe(loop_v1);
    loop_u0 = dedupe(loop_u0);
    loop_u1 = dedupe(loop_u1);
}

/// Fan a cap over a boundary loop from a centre vertex. The winding
/// is not a guess: it must traverse each shared edge in the opposite
/// direction to the side triangles, or the closed mesh is mixed
/// (one cap facing in while the side faces out) and no global flip
/// can repair it — the volume comes out wrong instead. The side
/// tessellation winds quads (i,j),(i+1,j),(i+1,j+1) and
/// (i,j),(i+1,j+1),(i,j+1), so along the u0 edge the side traverses
/// the boundary in -v (the cap must go +v: as written), along u1 in
/// +v (the cap must go -v: reversed), along v0 in +u (reversed),
/// and along v1 in -u (as written).
void add_cap(Mesh& m, const std::vector<uint32_t>& loop, Vec3 center, bool reverse) {
    if (loop.size() < 3) return;
    const uint32_t ci = static_cast<uint32_t>(m.positions.size());
    m.positions.push_back(center);
    // Planar cap UVs (#584): project loop+centre on the cap plane's
    // dominant axes, normalised to 0..1, so caps sample the texture
    // instead of one texel. Only written when the side tessellation
    // already carries corner UVs — corner_attr must stay aligned at
    // three entries per triangle or mesh_sync_render drops it all.
    const bool uv_aligned =
        m.corner_attr.size() == m.faces.size() * 3 && !m.faces.empty();
    Vec3 lo = center, hi = center;
    for (uint32_t v : loop) {
        const Vec3& p = m.positions[v];
        lo = {std::min(lo.x, p.x), std::min(lo.y, p.y), std::min(lo.z, p.z)};
        hi = {std::max(hi.x, p.x), std::max(hi.y, p.y), std::max(hi.z, p.z)};
    }
    const Vec3 span{hi.x - lo.x, hi.y - lo.y, hi.z - lo.z};
    // Drop the thinnest axis (the cap normal's dominant component).
    int drop = 0;
    if (span.y < span.x && span.y <= span.z) drop = 1;
    else if (span.z < span.x && span.z < span.y) drop = 2;
    auto cap_uv = [&](Vec3 p) {
        float c[3] = {p.x, p.y, p.z};
        float l[3] = {lo.x, lo.y, lo.z};
        float sp[3] = {span.x, span.y, span.z};
        int a = (drop + 1) % 3, b = (drop + 2) % 3;
        return Vec2{sp[a] > 1e-9f ? (c[a] - l[a]) / sp[a] : 0.5f,
                    sp[b] > 1e-9f ? (c[b] - l[b]) / sp[b] : 0.5f};
    };
    for (size_t k = 0; k < loop.size(); ++k) {
        Face f;
        if (reverse) f.v = {ci, loop[(k + 1) % loop.size()], loop[k]};
        else f.v = {ci, loop[k], loop[(k + 1) % loop.size()]};
        m.faces.push_back(f);
        if (uv_aligned) {
            for (uint32_t v : f.v) {
                CornerAttr ca;
                ca.uv = cap_uv(m.positions[v]);
                ca.has_uv = true;
                ca.has_normal = false;
                m.corner_attr.push_back(ca);
            }
        }
    }
}

}  // namespace

void nurbs_surface_tessellate(const NurbsSurface& s, int nu, int nv, Mesh& out) {
    std::vector<uint32_t> lv0, lv1, lu0, lu1;
    tessellate_grid(s, nu, nv, out, lv0, lv1, lu0, lu1);
    out.name = s.name;
    mesh_sync_render(out);
}

bool nurbs_surface_to_solid(const NurbsSurface& s, int nu, int nv, bool cap_v0,
                            Vec3 cap_v0_center, bool cap_v1, Vec3 cap_v1_center,
                            bool cap_u0, Vec3 cap_u0_center, bool cap_u1,
                            Vec3 cap_u1_center, Solid& out, Mesh& capped,
                            std::string& err) {
    std::vector<uint32_t> lv0, lv1, lu0, lu1;
    Mesh m;
    tessellate_grid(s, nu, nv, m, lv0, lv1, lu0, lu1);
    if (cap_v0) add_cap(m, lv0, cap_v0_center, true);
    if (cap_v1) add_cap(m, lv1, cap_v1_center, false);
    if (cap_u0) add_cap(m, lu0, cap_u0_center, false);
    if (cap_u1) add_cap(m, lu1, cap_u1_center, true);
    // Outward orientation is decided by the signed volume, the same
    // rule mesh_to_solid uses: a negative volume means the winding
    // is inward, so every face is reversed. Caps included.
    if (mesh_signed_volume(m) < 0) {
        for (Face& f : m.faces) std::reverse(f.v.begin(), f.v.end());
        // Corner UVs travel with their corners (#584): reversing a
        // triangle (a,b,c)->(c,b,a) swaps corner entries 0 and 2.
        if (m.corner_attr.size() == m.faces.size() * 3)
            for (size_t t = 0; t + 2 < m.corner_attr.size(); t += 3)
                std::swap(m.corner_attr[t], m.corner_attr[t + 2]);
    }
    m.name = s.name;
    mesh_sync_render(m);
    capped = m;
    if (!solid_from_closed_mesh(m, out, err)) return false;
    out.name = s.name;
    return true;
}

bool nurbs_profile_cappable(const NurbsCurve& c, std::string& err) {
    if (c.points.size() < 2 || !points_coincide(c.points.front(), c.points.back())) {
        err = "profile '" + c.name + "' is not closed (first and last control points differ); "
              "only a closed profile can be capped into a solid";
        return false;
    }
    // Planarity: plane from the first three non-collinear points.
    D3 origin{0, 0, 0}, normal{0, 0, 0};
    bool have_plane = false;
    for (size_t i = 0; i < c.points.size() && !have_plane; ++i)
        for (size_t j = i + 1; j < c.points.size() && !have_plane; ++j)
            for (size_t k = j + 1; k < c.points.size() && !have_plane; ++k) {
                const D3 a = d3(c.points[i]), b = d3(c.points[j]), cc = d3(c.points[k]);
                const D3 n = cross(b - a, cc - a);
                if (len(n) > 1e-12) {
                    origin = a;
                    normal = norm(n);
                    have_plane = true;
                }
            }
    if (!have_plane) {
        err = "profile '" + c.name + "' is degenerate (all control points collinear); "
              "it cannot be capped";
        return false;
    }
    for (const Vec3& p : c.points)
        if (std::fabs(dot(normal, d3(p) - origin)) > kPlanar) {
            err = "profile '" + c.name + "' is not planar (a control point deviates " +
                  fmt(std::fabs(dot(normal, d3(p) - origin))) +
                  " from its plane); the cap fan would not be flat";
            return false;
        }
    // Convexity: project to 2D in the plane; every turn must have the
    // same sign (collinear turns allowed). A non-convex profile still
    // lofts to a surface — it just cannot be capped with a centroid fan.
    D3 u_axis = norm(d3(c.points[1]) - d3(c.points[0]));
    if (len(u_axis) < 1e-12) u_axis = {1, 0, 0};
    const D3 v_axis = norm(cross(normal, u_axis));
    const size_t n = c.points.size() - 1;  // last point duplicates the first
    double sign = 0;
    for (size_t i = 0; i < n; ++i) {
        const D3 p0 = d3(c.points[i]), p1 = d3(c.points[(i + 1) % n]),
               p2 = d3(c.points[(i + 2) % n]);
        const double x0 = dot(p0 - origin, u_axis), y0 = dot(p0 - origin, v_axis);
        const double x1 = dot(p1 - origin, u_axis), y1 = dot(p1 - origin, v_axis);
        const double x2 = dot(p2 - origin, u_axis), y2 = dot(p2 - origin, v_axis);
        const double cr = (x1 - x0) * (y2 - y1) - (y1 - y0) * (x2 - x1);
        if (std::fabs(cr) < 1e-12) continue;
        if (sign == 0) sign = cr;
        else if ((sign > 0) != (cr > 0)) {
            err = "profile '" + c.name +
                  "' is not convex; a centroid cap fan would cover area outside the profile";
            return false;
        }
    }
    return true;
}

Vec3 nurbs_curve_centroid(const NurbsCurve& c) {
    if (c.points.empty()) return Vec3{0, 0, 0};
    const bool closed = points_coincide(c.points.front(), c.points.back());
    const size_t n = closed ? c.points.size() - 1 : c.points.size();
    D3 sum{0, 0, 0};
    for (size_t i = 0; i < n; ++i) sum = sum + d3(c.points[i]);
    return f3(sum * (1.0 / static_cast<double>(n)));
}

int find_curve(const Scene& s, const std::string& name) {
    for (size_t i = 0; i < s.curves.size(); ++i)
        if (s.curves[i].name == name) return static_cast<int>(i);
    return -1;
}

int find_surface(const Scene& s, const std::string& name) {
    for (size_t i = 0; i < s.surfaces.size(); ++i)
        if (s.surfaces[i].name == name) return static_cast<int>(i);
    return -1;
}

}  // namespace kiln
