#pragma once

#include "scene.hpp"

#include <string>
#include <vector>

namespace kiln {

// ---------------------------------------------------------------------------
// UV triangles, charts and measured quality.
//
// A mesh's UVs live per corner (corner_attr, three entries per triangulated
// face in fan order), which is the only representation in which a UV seam
// can exist at all: two corners of the same position carry different UVs.
// Everything here reads that representation, never a welded render vertex,
// so a seam is never averaged away by the measurement.
// ---------------------------------------------------------------------------

/// One triangulated face with its 3D positions and per-corner UVs. Empty
/// when the mesh has no usable corner attributes, so a caller never reads
/// stale UVs off a reshaped mesh.
struct UvTri {
    Vec3 p[3];
    Vec2 uv[3];
    uint32_t v[3] = {0, 0, 0};
    int face = -1;
    int tri = -1;
};

std::vector<UvTri> mesh_uv_triangles(const Mesh& m);

/// Measured quality of one UV chart. The numbers are the ones an agent
/// needs to judge an unwrap without rendering anything: area stretch is
/// the log of (UV area / 3D area) normalised by the chart mean, so 0 is
/// undistorted and the sign says shrink vs stretch; conformal ratio is
/// sigma_max / sigma_min of the Jacobian, so 1 is angle-preserving.
struct UvChartMetrics {
    int chart = 0;
    int triangles = 0;
    int verts = 0;
    double rms_log_stretch = 0.0;
    double max_log_stretch = 0.0;
    double mean_conformal = 0.0;
    double max_conformal = 0.0;
    int flipped = 0;        ///< triangles whose UV winding is negative
    int degenerate_uv = 0;  ///< triangles with (near-)zero UV area
    double overlap_fraction = 0.0;  ///< grid cells claimed by 2+ triangles
    double uv_area = 0.0;
};

struct UvQuality {
    bool ok = false;
    std::string error;
    std::vector<UvChartMetrics> charts;
    int triangles = 0;
    int flipped = 0;
    int degenerate_uv = 0;
    double mean_rms_log_stretch = 0.0;
    double mean_conformal = 0.0;
    double overlap_fraction = 0.0;
};

/// Measure the UVs a mesh already carries. Charts are the connected
/// components of faces joined by non-seam edges, where an edge is a seam
/// when the two faces sharing it assign different UVs to a shared vertex.
/// False with `error` when the mesh has no UVs at all.
UvQuality uv_quality(const Mesh& m);

/// Split faces into charts: two faces are in the same chart when they share
/// a non-seam edge. Boundary edges are always chart boundaries.
std::vector<std::vector<int>> uv_charts(const Mesh& m,
                                        const std::vector<Edge>& seams);

// ---------------------------------------------------------------------------
// Seam-based unwrap (LSCM).
//
// Least-squares conformal maps, one chart at a time: each chart is solved
// in double precision by preconditioned conjugate gradients on the normal
// equations (matrix-free, so no sparse matrix is ever assembled), with two
// vertices pinned to kill the similarity null space. Charts are normalised
// to [0,1]^2 preserving aspect and shelf-packed into the atlas with
// `padding` between them. The seams that produced the unwrap are stored on
// the mesh (Mesh::uv_seams) and serialised in scene JSON, so a save/load
// round trip keeps the unwrap reproducible: re-running uv_unwrap with the
// stored seams gives the same UVs.
// ---------------------------------------------------------------------------

struct UnwrapResult {
    bool ok = false;
    std::string error;
    UvQuality quality;
    int seam_edges = 0;
    int cg_iterations = 0;
    double cg_residual = 0.0;
    double atlas_scale = 1.0;
};

/// Unwrap `m`. `seams` are the explicit cut edges (validated: every edge
/// must exist in the mesh); with `auto_seams` the seams come from
/// auto_uv_seams instead and `seams` is ignored. The mesh is only written
/// once every chart has solved, so a failure leaves the old UVs untouched.
UnwrapResult apply_uv_unwrap(Mesh& m, const std::vector<Edge>& seams, bool auto_seams,
                             double padding);

/// Auto seams: the complement of a dual spanning tree. For a genus-0 closed
/// mesh the cut edges form a spanning tree of the vertices, so the mesh opens
/// into a single disk; for genus g the extra 2g cuts open the handles too.
/// An open mesh keeps its boundary edges as chart boundaries already, so
/// only interior edges are cut.
std::vector<Edge> auto_uv_seams(const Mesh& m);

// ---------------------------------------------------------------------------
// Texture baking.
//
// A bake resamples a source texture through UV space: every texel of the
// output looks up the triangle its UV falls in, and samples the source
// texture at the surface point's source UV. When source and target are the
// same mesh the source UV is the texel's own UV (a resize/repack bake);
// when they differ, the surface point is matched to the closest point on
// the source mesh and the source UV is interpolated there. Only PNG
// sources bake: kiln has no JPEG decoder, and a JPEG source is refused
// with the reason named rather than guessed at.
// ---------------------------------------------------------------------------

struct BakeResult {
    bool ok = false;
    std::string error;
    std::vector<uint8_t> png;  ///< encoded PNG bytes of the baked texture
    int width = 0;
    int height = 0;
    double covered = 0.0;  ///< fraction of texels that hit a triangle
    int sampled_texels = 0;
    std::string source_texture;
};

/// Bake `tex` (already resolved from the source mesh's material slot) onto
/// `target`'s UV layout, sampling through `source`'s UVs. `bilinear`
/// selects bilinear filtering, otherwise nearest. The baked texture is
/// returned as encoded PNG bytes; the caller stores it in the scene.
BakeResult bake_texture(const Mesh& target, const Mesh& source, const Texture& tex,
                        int size, bool bilinear);

}  // namespace kiln
