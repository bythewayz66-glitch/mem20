#pragma once

// v8 slice 4 — loft repair + tube-sweep (issues #579/#580).
//
// #579: lofting nurbs_circle profiles along X or Y failed (only Z
// worked). Root cause was in nurbs_circle_curve: the axis rotation
// was applied to centre+offset, so the centre itself was rotated
// (a profile declared at x=pos landed at z=-pos, coplanar with its
// neighbours). Fixed there: rotate the offset, then add the centre.
// #580: an off-axis middle profile centre looked ignored because
// the loft volume is unchanged by a lateral shift (Cavalieri) —
// the bbox does move, but nothing reported it. The loft op now
// reports profile centres, off-axis offset, twist and measured
// profile deviation, and loft_audit_report proves the surface
// passes through the declared (offset) profiles.
//
// New own-design ops (the domain, not Blender's tools):
//   loft_audit_report (read-only): builds the loft in memory and
//     measures per-profile deviation (surface vs declared profile),
//     profile centres and off-axis offsets from the first->last
//     centre line, correspondence twist between consecutive
//     profiles (start-point phase + index-aligned vs best cyclic
//     shift RMS), orientation (profile normal vs loft axis),
//     tessellation self-intersections, bbox/volume where cappable.
//     Defects are named; verdict pass/fail against declared
//     twist tolerance.
//   loft_repair_pass (mutating): repairs correspondence and
//     orientation — for each profile after the first it searches
//     cyclic start-point shifts (closed profiles) and reversal,
//     keeping only candidates that preserve the profile geometry
//     (sampled set deviation measured) and loft compatibility
//     (weights/knots), picks the one minimising normalised
//     control-vector RMS against the previous repaired profile,
//     then builds surface + solid + mesh node with before/after
//     twist, deviation, volume and bbox. Scene untouched on
//     refusal.
//   tube_sweep_solve (mutating): capped tube of declared radius
//     (optional taper radius_end) swept along a curve at
//     arc-length stations with parallel-transport frames; measured
//     ring radius vs declared, residual frame twist (and closure
//     holonomy on closed paths), mesh volume/area vs analytic
//     (pi r^2 L family) and polygon-exact expectations, curvature
//     headroom. Refuses a radius that self-intersects
//     (radius >= min radius of curvature) unless explicitly
//     allowed, in which case the defect is named in the result.
//
// Model honesty: deviation/twist/radius are measured on samples of
// the exact NURBS evaluation (sample counts reported);
// self-intersection is counted on the tessellation (nu/nv
// reported, coplanar overlaps not counted); analytic tube
// volume/area are exact for constant radius (Weyl/Pappus) and a
// stated approximation for tapered curved paths. No Scene layout
// change.

#include <nlohmann/json.hpp>
#include <string>
#include <vector>

namespace kiln {

struct NurbsCurve;
struct Scene;

struct LoftResult {
    bool ok = true;
    std::string message;
    nlohmann::json data = nlohmann::json::object();
};

LoftResult loft_audit_report_op(const Scene& s, const nlohmann::json& op);
LoftResult loft_repair_pass_op(Scene& s, const nlohmann::json& op);
LoftResult tube_sweep_solve_op(Scene& s, const nlohmann::json& op);

/// Measured profile facts shared by the loft op result (#580: the
/// declared centres must be visible in the result, not silent):
/// profile_centers, max_off_axis_offset, max_twist_deg,
/// max_profile_deviation (surface vs declared profiles).
nlohmann::json loft_profile_measurements(
    const std::vector<NurbsCurve>& profiles);

}  // namespace kiln
