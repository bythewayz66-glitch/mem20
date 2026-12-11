#pragma once

/// Cleanroom B-Rep solid kernel (v2.0 P7 slice 1; manufacture
/// grade in v4.0 slice 12, the beyond-v3.0 solid kernel).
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
/// What is proven here, and what is not:
/// - Solids built from closed primitives (cube, sphere, cylinder,
///   cone, torus). A plane encloses no volume and is refused, with
///   the reason named.
/// - Exact booleans (union / intersection / difference) between any
///   two valid closed solids — convex or not, including
///   NURBS-derived solids (loft/sweep/revolve) at full tessellation
///   density. "Exact" means exact on the polyhedral operands:
///   triangles are split along the two surfaces' intersection
///   segments and classified by offset samples tested against the
///   other solid's actual surface (ray parity over a BVH, with an
///   exact winding-number fallback), never resampled on a grid (the
///   voxel boolean in voxel.cpp is approximate and stays a mesh
///   op). The deviation from the analytic volume of the ideal
///   curved primitive is pure input tessellation error, measured
///   separately in the tests. An operand that is not a valid closed
///   solid, and a result that fails solid_check, are refused with
///   the defect named — a named refusal, never a wrong solid.
/// - Tessellation bridge: solid -> mesh and mesh -> solid, with the
///   volume measured on both sides of the round trip. Non-convex
///   faces are ear-clipped, so a tessellated L-shaped cap covers
///   exactly its own area.
/// - Manufacture check (solid_manufacture_check): can this part be
///   made — watertight/manifold defects named, enclosed voids,
///   self-intersections, sampled minimum wall thickness, overhang
///   area against a build direction, and the geometric tolerances
///   the part actually holds (smallest edge, smallest face, worst
///   face planarity), with a pass/fail verdict against caller
///   thresholds.
/// - Fillets remain convex-only (P7 slice 3 constructions); a
///   non-convex fillet input is refused with the reason named.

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

/// Build a solid from a closed primitive. Cube, sphere, cylinder,
/// cone and torus; a plane encloses no volume and is refused with
/// the reason. `size` is the primitive size as in make_primitive;
/// `segments` is the tessellation of the curved primitives.
bool solid_from_primitive(int prim, Vec3 size, int segments, Solid& out,
                          std::string& err);
/// Build a solid from a mesh. The mesh must be closed and watertight
/// (boundary_edges == 0, nonmanifold_edges == 0); convexity is NOT
/// required (v4.0 slice 12 — the boolean no longer needs it). A mesh
/// that is not closed is refused with the reason, never silently
/// repaired.
bool solid_from_mesh(const Mesh& m, Solid& out, std::string& err);
/// Same construction as solid_from_mesh, kept as the named entry
/// point the NURBS loft/sweep/revolve path uses: tessellated NURBS
/// surfaces are closed and manifold but generally not convex. The
/// closed/manifold/orientation checks apply in full.
bool solid_from_closed_mesh(const Mesh& m, Solid& out, std::string& err);
/// Tessellate a solid to a render mesh (ear-clipped triangle faces,
/// no UVs, flat shading). Non-convex faces triangulate inside
/// themselves, so the mesh's signed volume equals the solid's
/// volume and its surface covers exactly the solid's surface.
Mesh solid_to_mesh(const Solid& s);

enum class SolidBoolOp { Union, Intersect, Difference };

/// Exact boolean between two valid closed solids, convex or not
/// (v4.0 slice 12). The result is a valid closed solid (checked by
/// solid_check before it is returned) or the call fails with the
/// reason: an operand that is not a valid closed solid, disjoint
/// operands for intersection/difference, an empty result, surfaces
/// meeting in a configuration the splitter does not handle (named),
/// or a result that fails validation. The `mode` string is "union",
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

/// Manufacture check (v4.0 slice 12): can this part be made, with
/// measured evidence. Every number is measured from the part's own
/// geometry; the verdict is against the caller's thresholds, and
/// every failure is a named defect, never a bare score.
///
/// - Topology: watertight/manifold counts, degenerate faces,
///   connected shells, and enclosed voids (inner shells wound
///   around a cavity — unmanufacturable for most processes).
/// - Self-intersections: triangle pairs that cross without sharing
///   a vertex, counted with the first crossing points located.
/// - Minimum wall thickness: sampled by casting a ray inward from
///   every surface triangle's centroid to the first surface it
///   exits through; the minimum, median and sample count are
///   reported with the location of the thinnest sample. It is a
///   sampled measurement and says so — a wall thinner than the
///   sampling between centroids can hide, which is why the sample
///   count is part of the report.
/// - Overhang: surface area whose outward normal points down
///   steeper than `overhang_angle_deg` from vertical against the
///   build direction (faces resting on the build plate are
///   reported separately as base area, not counted as overhang).
/// - Tolerances the part actually holds: smallest edge, smallest
///   face area, worst face planarity deviation, bounding box.
struct ManufactureThresholds {
    double min_wall = 0.0;               // 0 = report only
    double max_overhang_fraction = -1.0; // <0 = report only
    double overhang_angle_deg = 45.0;
    Vec3 build_dir{0, 0, 1};
    bool allow_voids = false;
};

struct ManufactureReport {
    bool watertight = false;
    int boundary_edges = 0;
    int nonmanifold_edges = 0;
    int degenerate_faces = 0;
    int shells = 0;
    int void_shells = 0;
    double void_volume = 0.0;
    int self_intersections = 0;
    std::vector<Vec3> self_intersection_points;  // first few, located
    double volume = 0.0;
    double surface_area = 0.0;
    int triangles = 0;
    double min_wall_thickness = 0.0;
    double median_wall_thickness = 0.0;
    Vec3 min_wall_at{0, 0, 0};
    int wall_samples = 0;
    double overhang_area = 0.0;
    double overhang_fraction = 0.0;
    double base_area = 0.0;
    double min_edge_length = 0.0;
    double min_face_area = 0.0;
    double max_planarity_deviation = 0.0;
    Vec3 bbox_min{0, 0, 0};
    Vec3 bbox_max{0, 0, 0};
    bool passed = false;
    std::vector<std::string> defects;  // named, one per failure
};

/// Run the manufacture check on a solid. Always fills the report;
/// `passed` is the verdict against `th`. A part that is not even a
/// valid closed solid still gets a full report with its defects
/// named — that is the point of the check.
ManufactureReport solid_manufacture_check(const Solid& s,
                                          const ManufactureThresholds& th);
/// Same check on a mesh (a part that arrives as a mesh node rather
/// than a solid): faces are triangulated the same way, topology is
/// measured on the mesh's own edge map.
ManufactureReport mesh_manufacture_check(const Mesh& m,
                                         const ManufactureThresholds& th);

/// Scene-level lookup helpers (defined in scene.cpp next to the
/// other Scene methods so the store stays in one place).
int find_solid(const Scene& s, const std::string& name);

}  // namespace kiln
