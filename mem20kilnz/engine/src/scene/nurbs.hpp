#pragma once

/// Cleanroom NURBS kernel (v2.0 P7 slice 2).
///
/// A NURBS curve / surface is exact curved geometry: a rational
/// B-spline with control points, a clamped knot vector and weights.
/// It is deliberately NOT a mesh: a Mesh is a sampled render surface
/// and a Solid is a planar polyhedral volume, while a NURBS surface
/// is the curved shape both of them approximate. Evaluation is
/// de Boor in double precision (the kernel stores Vec3 as float, but
/// basis evaluation in float loses the exactness the circle test
/// claims: a rational circle must evaluate on the circle to 1e-6).
///
/// Slice 2 scope (what is proven here, and what is not):
/// - NURBS curves and surfaces as first-class scene data, evaluable
///   at a parameter (point, tangent, normal), with validation that
///   refuses a bad knot vector, a non-positive weight, or too few
///   control points, with the reason named.
/// - An exact rational circle (degree 2, 9 control points, weights
///   1 / sqrt(2)/2) as the canonical closed profile.
/// - Loft: a surface through two or more compatible profiles
///   (same degree, control-point count, knots and weights), built by
///   global interpolation so the surface passes through every
///   profile exactly; two profiles give the exact ruled loft.
/// - Sweep: a profile swept along a path curve with parallel-
///   transport frames, built by global interpolation through the
///   station rows; a straight path gives the exact swept solid.
/// - Revolve: an exact surface of revolution about the Z axis, built
///   from the profile control points with the rational-circle ring
///   construction (degree 2, 9 points per ring).
/// - Each shape tessellates to a mesh and, where the shape closes,
///   to a Solid through the tessellation bridge. A tessellated
///   solid is a polyhedral approximation: its volume converges to
///   the analytic volume with the sample count, and the tests measure
///   that convergence instead of claiming exactness.
/// - NOT in this slice: fillets, the sketch constraint solver.
///   Booleans on the new solids are not claimed: measured, a
///   lofted cylinder (convex, valid, watertight) unions with a box
///   at nv=2 (88 faces, volume 6.260219) but fails at the default
///   nv=32 — the slice-1 boolean's T-junction splitting does not
///   converge on the stacked-row side triangulation, and the cap
///   fans leave non-manifold edges (1 boundary, 59 non-manifold at
///   nu=64). A torus is refused outright by the convexity check.
///   The boolean's density limit is a later-slice item, not a
///   reason to thin the tessellation to fit it.

#include "../core/math.hpp"

#include <string>
#include <vector>

namespace kiln {

struct Mesh;
struct Scene;
struct Solid;

/// A rational B-spline curve. `knots` has length
/// points.size() + degree + 1 and is clamped: the first degree+1
/// knots are equal and the last degree+1 knots are equal, interior
/// knots non-decreasing. `weights` has one positive entry per
/// control point. `closed` is derived: the first and last control
/// points coincide (a clamped closed curve, as nurbs_circle builds).
struct NurbsCurve {
    std::string name;
    int degree = 1;
    std::vector<Vec3> points;
    std::vector<double> knots;
    std::vector<double> weights;
    bool closed = false;
};

/// A rational B-spline surface. `points[v][u]`: rows run in v,
/// columns in u. `weights` has the same shape. `knots_u` has length
/// (columns + degree_u + 1); `knots_v` has length
/// (rows + degree_v + 1). Both knot vectors are clamped.
struct NurbsSurface {
    std::string name;
    int degree_u = 1;
    int degree_v = 1;
    std::vector<std::vector<Vec3>> points;
    std::vector<std::vector<double>> weights;
    std::vector<double> knots_u;
    std::vector<double> knots_v;
};

/// Validation: degree, control-point count, knot-vector length and
/// monotonicity, clamped ends, positive finite weights, finite
/// control points. On failure `err` names the first defect.
bool nurbs_validate_curve(const NurbsCurve& c, std::string& err);
bool nurbs_validate_surface(const NurbsSurface& s, std::string& err);

/// Parameter range of a curve / surface: [first distinct knot,
/// last distinct knot].
double nurbs_curve_u_min(const NurbsCurve& c);
double nurbs_curve_u_max(const NurbsCurve& c);
double nurbs_surface_u_min(const NurbsSurface& s);
double nurbs_surface_u_max(const NurbsSurface& s);
double nurbs_surface_v_min(const NurbsSurface& s);
double nurbs_surface_v_max(const NurbsSurface& s);

/// Point on a curve at parameter u (clamped into range). Exact for
/// the rational circle: on the circle to float rounding.
Vec3 nurbs_curve_point(const NurbsCurve& c, double u);
/// Tangent (unit) at parameter u. Zero vector when the derivative
/// vanishes (a cusp or a repeated control point).
Vec3 nurbs_curve_tangent(const NurbsCurve& c, double u);
/// Point on a surface at (u, v).
Vec3 nurbs_surface_point(const NurbsSurface& s, double u, double v);
/// Unit normal at (u, v) from the analytic partial derivatives.
/// Zero vector at a pole or a degenerate parameter.
Vec3 nurbs_surface_normal(const NurbsSurface& s, double u, double v);

/// Uniform clamped knot vector for `count` control points of degree
/// p: the first and last p+1 knots are 0 / 1, interior knots evenly
/// spaced. The default knot vector when an op omits `knots`.
std::vector<double> nurbs_uniform_knots(size_t count, int degree);

/// Exact rational circle in the plane normal to `axis` ("x", "y" or
/// "z", default "z"), centred at `center` with the given radius.
/// Degree 2, 9 control points, 4 arcs of 90 degrees, weights
/// 1 / sqrt(2)/2 alternating. `name` is set by the caller.
NurbsCurve nurbs_circle_curve(Vec3 center, double radius, const std::string& axis);

/// Loft surface through two or more profiles. The profiles must be
/// compatible — same degree, same control-point count, same knot
/// vector and same weights (within 1e-9) — or the call fails naming
/// the mismatch. The surface is built by global interpolation, so it
/// passes through every profile exactly; two profiles give the exact
/// ruled loft. The surface name is set by the caller.
bool nurbs_loft_surface(const std::vector<const NurbsCurve*>& profiles,
                        NurbsSurface& out, std::string& err);

/// Sweep surface: `profile` swept along `path`. The profile must lie
/// in the XY plane (z ~ 0 for every control point); the path is any
/// NURBS curve. Frames are parallel-transported along the path, so
/// the profile does not twist. The surface is built by global
/// interpolation through `stations` station rows, so it passes
/// through the profile exactly at every station. The surface name is
/// set by the caller.
bool nurbs_sweep_surface(const NurbsCurve& profile, const NurbsCurve& path,
                         int stations, NurbsSurface& out, std::string& err);

/// Exact surface of revolution of `profile` about the Z axis. The
/// profile must lie in the XZ plane (y ~ 0) with x >= 0 (radius);
/// anything else is refused with the reason. The surface is built
/// from the profile control points with the rational-circle ring
/// construction, so a line segment revolves to an exact cylinder
/// and a semicircle to an exact sphere. The surface name is set by
/// the caller.
bool nurbs_revolve_surface(const NurbsCurve& profile, NurbsSurface& out,
                           std::string& err);

/// Tessellate a surface to a mesh: a (nu+1) x (nv+1) sample grid,
/// triangles wound consistently, coincident grid points welded
/// (periodic seams and poles collapse to one vertex, so a closed
/// surface has no seam crack). The mesh is open unless caps are
/// added by the solid builder below; its orientation follows the
/// surface parameterization.
void nurbs_surface_tessellate(const NurbsSurface& s, int nu, int nv, Mesh& out);

/// Build a closed Solid from a tessellated surface plus end caps.
/// `cap_v0` / `cap_v1` cap the v=0 / v=1 boundary loops (loft and
/// sweep ends) with a fan from `center`; `cap_u0` / `cap_u1` cap
/// the u=0 / u=1 loops (revolve ends). A cap is used only when its
/// `use` flag is set. The mesh is reoriented outward (signed volume
/// decides) before the solid is built, so the solid passes
/// solid_check or the call fails with the reason. The input mesh is
/// the tessellated surface WITHOUT caps; the capped mesh is returned
/// in `capped` for the mesh node.
bool nurbs_surface_to_solid(const NurbsSurface& s, int nu, int nv, bool cap_v0,
                            Vec3 cap_v0_center, bool cap_v1, Vec3 cap_v1_center,
                            bool cap_u0, Vec3 cap_u0_center, bool cap_u1,
                            Vec3 cap_u1_center, Solid& out, Mesh& capped,
                            std::string& err);

/// Is this closed curve planar (all control points within 1e-5 of
/// one plane) and convex (every turn the same sign)? The cap fan
/// needs both; a non-planar or non-convex profile still lofts to a
/// surface, it just cannot be capped into a solid. On failure `err`
/// names the reason.
bool nurbs_profile_cappable(const NurbsCurve& c, std::string& err);
/// Centroid of a curve's control points (the cap fan centre).
Vec3 nurbs_curve_centroid(const NurbsCurve& c);

/// Scene-level lookup helpers (defined in nurbs.cpp next to the
/// other Scene helpers so the store stays in one place).
int find_curve(const Scene& s, const std::string& name);
int find_surface(const Scene& s, const std::string& name);

}  // namespace kiln
