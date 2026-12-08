#pragma once

/// Cleanroom B-Rep solid kernel (v2.0 P7 slice 1).
///
/// A Solid is a closed, watertight boundary representation: planar
/// polygonal faces with a consistent outward winding, an explicit
/// edge topology derived from shared vertices, and a volume. It is
/// deliberately NOT a mesh relabelled as a solid: a Mesh is a render
/// surface (corner attributes, UVs, skin, LODs), while a Solid is a
/// volume with a validity invariant — every edge shared by exactly
/// two faces, no degenerate faces, positive volume — checked by
/// solid_check() and enforced by every op that produces one.
///
/// Slice 1 scope (what is proven here, and what is not):
/// - Solids built from closed convex primitives (cube, sphere,
///   cylinder, cone). Plane (zero volume) and torus (not convex)
///   are refused, with the reason named.
/// - Exact booleans (union / intersection / difference) between two
///   CONVEX polyhedral solids. "Exact" means exact on the polyhedral
///   operands: triangles are split by the other solid's face planes
///   and classified, never resampled on a grid (the voxel boolean in
///   voxel.cpp is approximate and stays a mesh op). The deviation
///   from the analytic volume of the ideal curved primitive is pure
///   input tessellation error, measured separately in the tests.
/// - Tessellation bridge: solid -> mesh and mesh -> solid, with the
///   volume measured on both sides of the round trip.
/// - NOT in this slice: fillets, the sketch constraint solver. NURBS
///   surfaces, loft/sweep/revolve arrive in P7 slice 2
///   (nurbs.hpp). Booleans on a NURBS-derived solid are not claimed
///   in this slice: measured, a lofted cylinder unions with a box
///   at nv=2 but fails at the default nv=32 (the slice-1 boolean's
///   T-junction splitting does not converge on the stacked-row side
///   triangulation). A torus is refused outright by the convexity
///   check.

#include "../core/math.hpp"

#include <string>
#include <vector>

namespace kiln {

struct Mesh;
struct Scene;

/// One planar polygonal face, wound counter-clockwise seen from
/// outside the solid. `normal` is the outward unit normal, computed
/// from the winding at build time and stored so a reader never has
/// to re-derive which side is out.
struct SolidFace {
    std::vector<uint32_t> v;
    Vec3 normal{0, 0, 1};
};

struct Solid {
    std::string name;
    std::vector<Vec3> verts;
    std::vector<SolidFace> faces;
};

/// Measured validity of a solid. `watertight` is the headline: every
/// edge shared by exactly two faces (boundary_edges == 0 and
/// nonmanifold_edges == 0). Volume is the divergence-theorem volume
/// over the faces, positive when the winding is outward.
struct SolidStats {
    int verts = 0;
    int faces = 0;
    int edges = 0;
    int boundary_edges = 0;
    int nonmanifold_edges = 0;
    int degenerate_faces = 0;
    double volume = 0.0;
    double surface_area = 0.0;
    bool watertight = false;
};

double solid_volume(const Solid& s);
SolidStats solid_stats(const Solid& s);
/// Full validity check: watertight, no degenerate faces, positive
/// volume, every face planar and wound outward. On failure `err`
/// names the first defect and the counts that prove it.
bool solid_check(const Solid& s, SolidStats& st, std::string& err);
/// True when every face plane has every vertex on its inside side
/// (within tolerance): the convexity this slice's booleans require.
bool solid_is_convex(const Solid& s, std::string& err);

/// Build a solid from a closed primitive. Cube, sphere, cylinder and
/// cone only; plane (zero volume) and torus (not convex) are refused
/// with the reason. `size` is the primitive size as in make_primitive;
/// `segments` is the tessellation of the curved primitives.
bool solid_from_primitive(int prim, Vec3 size, int segments, Solid& out,
                          std::string& err);
/// Build a solid from a mesh. The mesh must be closed and watertight
/// (boundary_edges == 0, nonmanifold_edges == 0) and convex; a mesh
/// that is not is refused with the reason, never silently repaired.
bool solid_from_mesh(const Mesh& m, Solid& out, std::string& err);
/// Build a solid from a closed mesh with NO convexity requirement:
/// the tessellated NURBS surfaces (loft, sweep, revolve) are closed
/// and manifold but generally not convex, so they cannot go through
/// solid_from_mesh's convex check. The closed/manifold/orientation
/// checks still apply; booleans on the result still require convex
/// operands, and are not claimed for NURBS-derived solids in this
/// slice (measured: a lofted cylinder unions at nv=2 but fails at
/// the default nv=32 — the slice-1 boolean's T-junction splitting
/// does not converge on the stacked-row side triangulation; a torus
/// is refused outright by the convexity check).
bool solid_from_closed_mesh(const Mesh& m, Solid& out, std::string& err);
/// Tessellate a solid to a render mesh (fan-triangulated faces, no
/// UVs, flat shading). The mesh carries the same triangles the solid
/// does, so its signed volume equals the solid's volume.
Mesh solid_to_mesh(const Solid& s);

enum class SolidBoolOp { Union, Intersect, Difference };

/// Exact boolean between two convex solids. The result is a valid
/// closed solid (checked by solid_check before it is returned) or
/// the call fails with the reason: non-convex operand, disjoint
/// operands for intersection/difference, an empty result, or a
/// result that fails validation. The `mode` string is "union",
/// "intersect" or "difference"; anything else is refused.
bool solid_boolean(const Solid& a, const Solid& b, SolidBoolOp mode,
                   Solid& out, std::string& err);
bool parse_solid_bool_op(const std::string& s, SolidBoolOp& out);

/// Fillet (v2.0 P7 slice 3). Rounds edges of a CONVEX solid at the
/// given radius, replacing each rounded edge by a tangent surface.
/// The result is a valid closed solid (checked by the hardened
/// solid_check before it is returned) or the call fails with the
/// reason: non-convex input, radius <= 0, or a radius too large for
/// the solid (the erosion empties it, or a tangent point would pass
/// a vertex). `segments` is the tessellation of the round surfaces
/// (cylinder strips and spherical corners); the round surfaces are
/// faceted like the kernel's tessellated primitives, so the measured
/// volume sits slightly below the analytic ideal and converges with
/// `segments`.
///
/// `solid_fillet_all` rounds EVERY edge. It is the Minkowski sum of
/// the solid eroded by `radius` with a ball of `radius`: flat faces
/// are the eroded faces offset back out, edges become cylindrical
/// strips tangent to both adjacent faces, vertices become spherical
/// patches over the incident-face normal cone. That construction is
/// exact in the limit and needs no corner treatment, which is why
/// it is the general path.
///
/// `solid_fillet_edge` rounds ONE straight edge (va, vb are vertex
/// indices of the input solid): the two adjacent faces are trimmed
/// back to their tangent lines, a cylindrical strip joins them, and
/// each end is closed by a cap face in the plane through the
/// endpoint perpendicular to the edge. It refuses when the edge's
/// endpoint geometry cannot close that way: the tangent points must
/// lie on the adjacent faces' boundary edges (straight side edges),
/// and the tangent distance must fit inside those edges. A curved
/// rim (e.g. a cylinder's top edge) is refused, with the reason —
/// its tangent points fall inside the cap face, not on its
/// boundary, and no cap face could close the strip there.
bool solid_fillet_all(const Solid& s, double radius, int segments,
                      Solid& out, std::string& err);
bool solid_fillet_edge(const Solid& s, uint32_t va, uint32_t vb,
                       double radius, int segments, Solid& out,
                       std::string& err);

/// Scene-level lookup helpers (defined in scene.cpp next to the
/// other Scene methods so the store stays in one place).
int find_solid(const Scene& s, const std::string& name);

}  // namespace kiln
