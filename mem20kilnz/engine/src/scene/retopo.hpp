#pragma once

#include "scene.hpp"

#include <string>

namespace kiln {

// ---------------------------------------------------------------------------
// Retopology (v2.0 P10 slice 2).
//
// `remesh` already rebuilds a closed mesh by voxel extraction at a target
// face count, so a second op that only did that would be a rename, not a
// capability. `retopo` is the pipeline stage on top of the extraction:
//
//   1. Voxel surface-nets extraction to the target triangle count
//      (bisection over resolution, same bounds as `remesh`).
//   2. Triangle pairing: the extractor emits two triangles per
//      surface-nets quad, so the raw output is all triangles even where
//      the surface is flat. Adjacent triangles sharing an edge are paired
//      back into a quad when the quad is near-planar and convex, so the
//      mesh that ships is quad-dominant instead of just re-extracted.
//   3. Surface-projected relaxation: Laplacian smoothing of the positions,
//      each smoothed vertex projected back onto the source surface by
//      closest point, so triangle quality improves without the volume
//      drifting away from the source.
//
// Every step reports its measurements in RetopoReport instead of hiding
// them: triangle/quad counts, volume error against the input, watertight
// state, worst triangle aspect ratio before/after relaxation, and the worst
// quad planarity the cleanup accepted. UVs are not preserved: the voxel
// extraction builds a new surface with no correspondence to the input's
// UVs, and a retopo that claimed otherwise would be lying.
// ---------------------------------------------------------------------------

/// What one `retopo` run measured, so the caller can judge it without
/// exporting anything.
struct RetopoReport {
    bool ok = false;
    std::string error;
    long long faces_before = 0;   ///< triangulated faces of the input
    long long tris_after = 0;     ///< triangulated faces of the output
    long long quads_after = 0;    ///< faces with exactly 4 vertices
    double quad_ratio = 0.0;      ///< quads / (quads + triangles), by face
    long long faces_target = 0;
    double volume_before = 0.0;
    double volume_after = 0.0;
    /// |after - before| / |before|, in percent.
    double volume_error_pct = 0.0;
    int boundary_edges = 0;
    int nonmanifold_edges = 0;
    int degenerate_faces = 0;
    bool watertight = false;
    int resolution = 0;           ///< voxel resolution the bisection settled on
    int quads_paired = 0;         ///< triangle pairs merged back into quads
    /// Worst (largest) longest/shortest edge ratio over all triangles.
    /// 1 is equilateral; larger is skinnier.
    double worst_aspect_before = 0.0;
    double worst_aspect_after = 0.0;
    /// Worst planarity among the paired quads: distance of the 4th vertex
    /// from the plane of the first three, as a fraction of the quad's mean
    /// edge length. A pair is only formed at or below `max_planarity`, so
    /// this is at most that threshold.
    double max_planarity_after = 0.0;
};

/// Rebuild `in` at `target` triangles. False with `error` when the input
/// is not a closed surface, when `target` is below 8, or when no surface
/// can be extracted. `max_planarity` (default 0.05) is the quad-warp
/// fraction above which a quad is split; it must be in (0, 0.5].
bool retopo_mesh(const Mesh& in, Mesh& out, long long target, double max_planarity,
                 RetopoReport& rep);

/// Worst triangle aspect ratio (longest/shortest edge) over a mesh's
/// fan-triangulated faces. 0 when the mesh has no usable triangle.
double worst_triangle_aspect(const Mesh& m);

}  // namespace kiln
