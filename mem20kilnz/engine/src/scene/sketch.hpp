#pragma once

/// 2D sketch constraint solver (v2.0 P7 slice 4 — the final P7 slice).
///
/// A Sketch is a set of 2D geometry (points, lines, circles, arcs)
/// plus constraints, and the solver moves the geometry until the
/// constraints are satisfied to a stated tolerance, or reports the
/// sketch honestly as under-constrained, fully constrained, or
/// conflicting. It is deliberately NOT a mesh relabelled as a
/// sketch: the geometry lives as a flat double-precision parameter
/// vector, each constraint is a residual function over that vector,
/// and the solver is Levenberg–Marquardt over the stacked residuals
/// with a numerical (central-difference) Jacobian. Nothing about
/// the result is asserted: the residual of every constraint is
/// measured after the solve and reported, the rank of the Jacobian
/// at the solution decides the constrained status, and the free
/// parameters of an under-constrained sketch are named.
///
/// Slice 4 scope (what is proven here, and what is not):
/// - Geometry: point, line, circle, arc (arcs run
///   counter-clockwise from a0 to a1; a1 <= a0 wraps through 360°).
/// - Constraints: coincident, horizontal, vertical, parallel,
///   perpendicular, equal length / equal radius, fixed distance
///   (between two points, or a line's length), fixed point. Length
///   constraints (coincident, equal, distance, fixed) are residuals
///   in world units; angle constraints are residuals in radians —
///   the acute angle to horizontal / vertical, the angle between
///   two directions (0 when parallel, either way round), and the
///   angle between two directions minus pi/2. Angles, not raw
///   cross / dot products, and deliberately NOT normalized by
///   length: a normalized sine lets the solver "solve" parallel by
///   stretching a line, and a raw cross / dot product lets it solve
///   by shrinking a shared line to a point (cross and dot of a zero
///   vector are both 0). The angle has no gradient in either of
///   those directions, so the solver must actually rotate. The
///   tolerance is 1e-9 on the largest absolute residual, in either
///   unit.
/// - Status: "fully_constrained" (solved, Jacobian full rank),
///   "under_constrained" (solved, rank < parameter count, with the
///   remaining degrees of freedom and the free parameters named),
///   "conflicting" (the solver could not drive every residual to
///   tolerance from the authored start, with the worst constraint
///   named and its residual measured). A conflicting pair is
///   detected, never silently satisfied: two distance constraints
///   of 2 and 3 on the same two points settle at 2.5 with residual
///   0.5 on each.
/// - A solved closed sketch extrudes to a valid closed solid
///   through the existing B-Rep path (`sketch_extrude`), with the
///   volume measured against the analytic case. The profile must
///   close within 1e-6, must not self-intersect, and must enclose
///   area; anything else is refused with the reason named. A single
///   circle is a closed profile on its own. Arcs are sampled to a
///   chord tolerance of 1e-3 by default, so a circular profile's
///   volume converges to the analytic value with the tolerance
///   instead of claiming exactness.
/// - NOT in this slice: P9 modifiers. A sketch needs nothing from
///   P9: it is 2D geometry plus a solver plus an extrusion into the
///   existing solid kernel. Non-convex booleans stay open from
///   slices 1–2, as does the sweep tangent kink at a closed-path
///   seam and the Blender 5.2 checks.

#include "../core/math.hpp"

#include <string>
#include <utility>
#include <vector>

namespace kiln {

struct Scene;
struct Solid;

/// Double-precision 2D vector. The kernel stores Vec3 as float,
/// but a solver that claims a 1e-9 residual cannot iterate in
/// float: the step and the residual would round at 1e-7.
struct DVec2 {
    double x = 0, y = 0;
    DVec2() = default;
    DVec2(double x, double y) : x(x), y(y) {}
    DVec2 operator+(DVec2 o) const { return {x + o.x, y + o.y}; }
    DVec2 operator-(DVec2 o) const { return {x - o.x, y - o.y}; }
    DVec2 operator*(double s) const { return {x * s, y * s}; }
};

inline double ddot(DVec2 a, DVec2 b) { return a.x * b.x + a.y * b.y; }
inline double dcross(DVec2 a, DVec2 b) { return a.x * b.y - a.y * b.x; }
inline double dlen(DVec2 a) { return std::sqrt(ddot(a, a)); }

enum class SketchGeomKind { Point, Line, Circle, Arc };

/// One sketch geometry. `p` holds the parameters, in order:
/// - Point: x, y
/// - Line: x1, y1, x2, y2
/// - Circle: cx, cy, r
/// - Arc: cx, cy, r, a0, a1 (angles in radians, counter-clockwise
///   from a0 to a1; a1 <= a0 wraps through 2*pi)
struct SketchGeom {
    SketchGeomKind kind = SketchGeomKind::Point;
    std::vector<double> p;
};

enum class SketchConstraintKind {
    Coincident,
    Horizontal,
    Vertical,
    Parallel,
    Perpendicular,
    Equal,
    Distance,
    Fixed
};

/// A reference to a point of a geometry: (geometry index, part).
/// part is "point" (a Point), "start" / "end" (line endpoints, arc
/// endpoints) or "center" (circle / arc centre). A reference with
/// geom < 0 means "no reference" and is only valid where the
/// constraint kind allows a single-reference form (a line's length
/// for Distance).
struct SketchRef {
    int geom = -1;
    std::string part;
};

struct SketchConstraint {
    SketchConstraintKind kind = SketchConstraintKind::Coincident;
    SketchRef a, b;
    double value = 0;  // Distance target length; unused otherwise
    DVec2 at{0, 0};    // Fixed target point; used only by Fixed
};

/// A sketch: geometry plus constraints plus the last solve's
/// report. `status` is "" until the first solve; the solver writes
/// "fully_constrained", "under_constrained" or "conflicting" (see
/// the header note) and never leaves a stale status after a solve.
struct Sketch {
    std::string name;
    std::vector<SketchGeom> geoms;
    std::vector<SketchConstraint> constraints;
    std::string status;
    double max_residual = 0;
    int dof = -1;  // remaining degrees of freedom, -1 = never solved
    std::vector<std::string> free_vars;
    std::string worst_constraint;  // kind + refs of the largest residual
    int solve_iterations = 0;
};

std::string sketch_geom_kind_name(SketchGeomKind k);
std::string sketch_constraint_kind_name(SketchConstraintKind k);
int sketch_geom_param_count(SketchGeomKind k);
/// Human name of parameter `index` in the flat parameter vector,
/// e.g. "line 0 end x" — used to name free variables.
std::string sketch_param_name(const Sketch& sk, int index);

/// Validate one geometry: finite parameters, a line with distinct
/// endpoints, a circle / arc with a positive radius and an arc
/// sweep in (0, 2*pi]. On failure `err` names the defect.
bool sketch_validate_geom(const SketchGeom& g, std::string& err);
/// Validate one constraint against the sketch's geometry: refs in
/// range, parts that exist for the referenced kind, kinds that fit
/// the referenced geometry (horizontal on a line, equal on two
/// lines or two circles, distance with a non-negative value).
bool sketch_validate_constraint(const Sketch& sk, const SketchConstraint& c,
                                std::string& err);

/// Flat parameter vector of the whole sketch, in geometry order.
std::vector<double> sketch_params(const Sketch& sk);
void sketch_set_params(Sketch& sk, const std::vector<double>& x);
/// Evaluate a point reference at parameter vector `x`. A collapsed
/// line (zero length) has no direction; its endpoints are still
/// well-defined points, so this never fails on a collapsed line —
/// only on a bad reference.
bool sketch_point_of(const Sketch& sk, const SketchRef& ref,
                     const std::vector<double>& x, DVec2& out,
                     std::string& err);
/// Residuals of every constraint at `x`, stacked in constraint
/// order. `spans[c]` is [first, one-past-last) into `r` for
/// constraint c, so a caller can name the worst constraint.
/// Returns false only on a bad reference (a validation failure,
/// not a solve failure).
bool sketch_residuals(const Sketch& sk, const std::vector<double>& x,
                      std::vector<double>& r,
                      std::vector<std::pair<int, int>>& spans,
                      std::string& err);

/// Run the solver on `sk` in place: moves the geometry, writes the
/// solved parameters back, and fills status / max_residual / dof /
/// free_vars / worst_constraint / solve_iterations. Returns false
/// only on a usage error (an empty sketch, or a constraint that
/// fails validation); a conflicting system is a successful solve
/// with status "conflicting", not an error — the op reports it.
/// Tolerance: the largest absolute residual must reach 1e-9.
bool sketch_solve(Sketch& sk, std::string& err);

/// Extrude a closed sketch profile by `depth` along +Z into a
/// solid. The profile is the geometry in order (lines and arcs
/// chained end to end, or a single circle); it must close within
/// 1e-6, must not self-intersect, and must enclose area. Arcs are
/// sampled to `chord_tol`. The result is checked by solid_check
/// before it is returned, so a bad profile fails here instead of
/// producing a broken solid.
bool sketch_extrude(const Sketch& sk, double depth, double chord_tol,
                    Solid& out, std::string& err);

/// Scene-level lookup helper (defined in scene.cpp next to the
/// other Scene methods so the store stays in one place).
int find_sketch(const Scene& s, const std::string& name);

}  // namespace kiln
