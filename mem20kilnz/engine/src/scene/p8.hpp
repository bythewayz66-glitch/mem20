#pragma once

/// Curves, text, metaballs, volumes, clouds (v4.0 P8).
///
/// What already existed before this slice, and is NOT rebuilt here:
/// NURBS curves/surfaces with loft/sweep/revolve (v2.0 P7), the
/// homogeneous fog volume in the path tracer (v2.0 P11), procedural
/// noise textures (v2.0 P10) and voxel surface nets for remesh
/// (v2.0 P10). This file builds the genuine gaps:
///
/// - Text: a string becomes an extruded, watertight mesh from a real
///   TrueType font file on the host (cleanroom glyf/cmap/hmtx/kern
///   reader; quadratic outlines flattened adaptively, triangulated
///   with holes, extruded with side walls). No font is vendored and
///   no glyph is invented: a missing font file is a named refusal.
/// - Metaballs: an implicit field with compact support, evaluable
///   analytically at a point (value and gradient), polygonized by
///   scalar-field surface nets with interpolated edge crossings.
/// - Clouds: a bounded heterogeneous volume — an axis-aligned box
///   whose extinction coefficient is an fBm value-noise field with
///   an edge falloff — that the path tracer renders by delta
///   tracking, with shadow-ray transmittance by deterministic
///   optical-depth quadrature. With the noise amount at 0 the
///   density is constant and the volume reproduces Beer-Lambert
///   exactly, which is how the tests measure it.
/// - Curve finishing: arc-length measurement of a NURBS curve and a
///   bevel tube along it (parallel-transport frames, capped ends),
///   the curve-to-mesh step the surface-based sweep does not give.
///
/// Metaball sets and cloud volumes are scene data, addressed by
/// name like solids and curves, serialized in scene JSON so
/// save/load, undo and the journal round-trip them. An entry that
/// fails validation on load is dropped, never silently repaired.

#include "../core/math.hpp"

#include <string>
#include <vector>

namespace kiln {

struct Mesh;
struct NurbsCurve;

// ---------------------------------------------------------------------------
// Metaballs
// ---------------------------------------------------------------------------

/// One implicit ball. The field contribution is the Wyvill
/// polynomial `strength * (1 - (d/radius)^2)^2` inside the radius
/// and exactly 0 outside it, so the field has compact support and
/// a point far from every ball measures exactly 0. A negative
/// strength subtracts: it carves the isosurface instead of growing
/// it, the classic negative-metaball behaviour.
struct Metaball {
    Vec3 center{0, 0, 0};
    float radius = 1.0f;
    float strength = 1.0f;
};

/// A named implicit surface: the set of points where the summed
/// field equals `threshold`. For one ball of strength s and radius
/// r the isosurface is a sphere of radius r*sqrt(1 - sqrt(t/s)),
/// which is the analytic volume the polygonizer is measured
/// against.
struct MetaballSet {
    std::string name;
    float threshold = 0.5f;
    std::vector<Metaball> balls;
};

/// Validation: a name, a positive finite threshold, at least one
/// ball, every radius positive and finite, every strength finite
/// and non-zero, every centre finite. On failure `err` names the
/// first defect.
bool metaball_validate(const MetaballSet& set, std::string& err);

/// The field value at `p`, summed over every ball. Exact (double
/// precision internally); a point outside every radius returns
/// exactly 0.
double metaball_field(const MetaballSet& set, Vec3 p);

/// The analytic field gradient at `p`. Zero outside every radius.
Vec3 metaball_gradient(const MetaballSet& set, Vec3 p);

/// Axis-aligned bounds of the region where the field can reach the
/// threshold: the union of the positive balls' spheres, padded by
/// one polygonization cell. False when no positive ball exists
/// (a set of only negative balls has no surface to extract).
bool metaball_bounds(const MetaballSet& set, Vec3& lo, Vec3& hi);

/// Polygonize the threshold isosurface by scalar-field surface
/// nets: one vertex per sign-changing cell at the mean of the
/// interpolated edge crossings, quads between the four cells
/// around each sign-changing edge, winding decided from the field
/// gradient direction. `resolution` is the cell count along the
/// longest bounds axis (clamped 8..192). The result is closed by
/// construction when the surface does not touch the bounds; a
/// surface clipped by the bounds is reported through `clipped`
/// rather than silently left open. False with the reason when
/// there is no surface at all.
bool metaball_polygonize(const MetaballSet& set, int resolution, Mesh& out,
                         bool& clipped, std::string& err);

// ---------------------------------------------------------------------------
// Clouds (bounded heterogeneous volumes)
// ---------------------------------------------------------------------------

/// A bounded participating medium: an axis-aligned box whose
/// extinction coefficient sigma_t(p) is
/// `density * shape(p)`, where shape is in [0, 1]:
///
///   shape = remap(fbm(p * frequency + seed_offset)) * falloff(p)
///
/// `noise` in [0, 1] blends the fBm field with a constant 1, so
/// noise 0 is a homogeneous box (the Beer-Lambert test case) and
/// noise 1 is fully shaped by the noise. `coverage` in [0, 1)
/// raises the remap floor: coverage 0 keeps the whole field,
/// coverage 0.5 keeps only the upper half of the noise range,
/// renormalized. `falloff` is the fraction of each half-extent
/// over which the density fades to 0 at the box faces (0 = hard
/// box edge, the analytic case). `albedo` is sigma_s / sigma_t
/// and `g` the Henyey-Greenstein asymmetry, the same conventions
/// as the scene fog.
struct CloudVolume {
    std::string name;
    Vec3 center{0, 0, 0};
    Vec3 size{2, 2, 2};
    float density = 1.0f;
    Vec3 albedo{1, 1, 1};
    float g = 0.0f;
    float noise = 1.0f;
    float coverage = 0.0f;
    float frequency = 1.0f;
    int octaves = 4;
    int seed = 1;
    float falloff = 0.25f;
};

/// Validation: a name, positive finite size on every axis,
/// non-negative finite density, albedo components in [0, 1], g in
/// (-1, 1), noise/coverage/falloff in range, positive frequency,
/// octaves 1..8. On failure `err` names the first defect.
bool cloud_validate(const CloudVolume& c, std::string& err);

/// The extinction coefficient sigma_t at `p`. Exactly 0 outside
/// the box. Deterministic: the same cloud and point always give
/// the same value, on any host.
float cloud_density(const CloudVolume& c, Vec3 p);

/// Optical depth tau = integral of sigma_t along the segment
/// [o, o + d*tmax] through this one cloud, by fixed-step
/// quadrature over the box intersection. Exact for a constant
/// density (noise 0, falloff 0): tau = density * path length.
/// `steps` is the quadrature resolution over the intersection.
float cloud_optical_depth(const CloudVolume& c, Vec3 o, Vec3 d, float tmax,
                          int steps = 64);

/// Ray/box intersection: the [t0, t1] interval of the ray inside
/// the cloud box, clipped to [0, tmax]. False when the ray misses
/// or the whole box is behind the origin / past tmax.
bool cloud_ray_interval(const CloudVolume& c, Vec3 o, Vec3 d, float tmax,
                        float& t0, float& t1);

/// Mean density over the box volume, measured on a regular grid
/// (deterministic). For a constant cloud this is the density
/// itself.
double cloud_mean_density(const CloudVolume& c, int grid = 24);

// ---------------------------------------------------------------------------
// Text
// ---------------------------------------------------------------------------

/// Measured outcome of a text build: what the font actually
/// produced, so a caller never has to guess the layout.
struct TextStats {
    std::string font_path;
    int glyphs = 0;          ///< codepoints laid out (spaces included)
    int missing = 0;         ///< codepoints the font has no glyph for (.notdef used)
    double advance = 0.0;    ///< total advance width, world units
    double cap_height = 0.0; ///< 'H' height when present, else em size
    int triangles = 0;
    double volume = 0.0;     ///< signed-volume magnitude of the extrusion
    bool watertight = false;
    Vec3 lo{0, 0, 0};
    Vec3 hi{0, 0, 0};
};

/// Build an extruded mesh from `text` in the TrueType font at
/// `font_path`. `size` is the em height in world units (the font's
/// unitsPerEm scaled to `size`); the baseline sits at y=0 and the
/// first glyph's origin at x=0. `depth` is the extrusion along +Z
/// from z=0. Kerning pairs from the font's kern table are applied
/// when the table exists. UTF-8 input; a codepoint the font lacks
/// uses .notdef and is counted in `missing`, never dropped.
/// False with the reason when the font cannot be read or parsed,
/// the text is empty, or size/depth are not positive.
bool text_build_mesh(const std::string& text, const std::string& font_path,
                     double size, double depth, Mesh& out, TextStats& stats,
                     std::string& err);

/// The default font search: the first readable file among the
/// usual DejaVu/Liberation locations. Empty when none exists —
/// the caller then refuses by name instead of inventing glyphs.
std::string text_default_font();

// ---------------------------------------------------------------------------
// Curve finishing
// ---------------------------------------------------------------------------

/// Arc length of a NURBS curve by adaptive Simpson quadrature of
/// |dP/du| over the parameter range. Exact for a straight line;
/// for the rational circle it converges to 2*pi*r.
double curve_arc_length(const NurbsCurve& c);

/// Bounds of the curve itself (sampled densely, then padded by the
/// largest sample step so the true curve is inside).
void curve_bounds(const NurbsCurve& c, Vec3& lo, Vec3& hi);

/// A bevel tube along a NURBS curve: `stations` rings of
/// `sides` vertices at `radius`, parallel-transport frames so the
/// tube does not twist, fan caps on both ends of an open curve
/// (a closed curve wraps with no caps and no seam duplicate).
/// Stations are placed by arc length, so equal station steps move
/// equal distances along the curve. Reports the measured length
/// and volume through the out parameters. False with the reason
/// for a degenerate curve or out-of-range parameters.
bool curve_tube_mesh(const NurbsCurve& c, double radius, int sides,
                     int stations, Mesh& out, double& length_out,
                     std::string& err);

}  // namespace kiln
