#pragma once

#include "scene.hpp"

#include <string>

namespace kiln {

// ---------------------------------------------------------------------------
// Sculpt brushes (v2.0 P10 slice 2).
//
// Three brushes, all real vertex operations on the mesh, all reporting what
// they moved in world units:
//
//   grab    — pulls the vertices inside `radius` of `center` along
//             `direction` (normalised), by `strength` world units at the
//             centre, falling off to zero at the radius.
//   smooth  — Laplacian smoothing of the vertices inside the radius:
//             each vertex moves toward the average of its face neighbours,
//             by `strength` (0..1] times the falloff, for `iterations`
//             Jacobi passes.
//   inflate — pushes the vertices inside the radius along their own
//             vertex normals, by `strength` world units at the centre.
//
// The falloff is (1 - (d/r)^2)^2, so it is 1 at the centre, 0 at the
// radius, and C1-smooth at the boundary: a vertex just inside the radius
// barely moves, so no crease appears at the brush edge. Only positions
// move; the face list never changes, so a sculpt cannot break
// watertightness by topology — only by moving a vertex to a non-finite
// position, which the report refuses to do (a non-finite result fails).
// Corner normals are recomputed after the move (UVs untouched), because
// the stored normals belong to the old positions.
// ---------------------------------------------------------------------------

/// What one `sculpt` stroke measured.
struct SculptReport {
    bool ok = false;
    std::string error;
    int affected = 0;               ///< vertices inside the radius
    double max_displacement = 0.0;  ///< largest vertex move, world units
    double mean_displacement = 0.0; ///< mean move over affected vertices
    bool watertight = false;
    int boundary_edges = 0;
    int nonmanifold_edges = 0;
};

/// Apply one brush stroke to `m` in place. `brush` is "grab", "smooth" or
/// "inflate". `strength` is world units for grab/inflate and a 0..1 factor
/// for smooth. `iterations` (smooth only) is 1..8. False with `error` for
/// an unknown brush, a non-positive radius, a zero grab direction, or a
/// strength outside the brush's range.
bool sculpt_mesh(Mesh& m, const std::string& brush, Vec3 center, float radius,
                 float strength, Vec3 direction, int iterations, SculptReport& rep);

}  // namespace kiln
