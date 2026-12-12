#pragma once

#include "../render/software.hpp"
#include "../scene/scene.hpp"

#include <cstdint>
#include <map>
#include <string>

namespace kiln {

/// Settings for the path tracer (v2.0 P11 slice 1, extended slice 2).
///
/// The tracer is physically based where the preview renderer is
/// stylised, and the two differ on purpose — the differences are
/// documented here, not hidden:
///
/// - Direct light is evaluated by next-event estimation over every
///   punctual light in the scene, every bounce. A Sun contributes
///   irradiance `colour * intensity`; a Point contributes
///   `colour * intensity / d^2` (physical falloff, not the preview's
///   `1 / (1 + 0.1 d^2)`), cut to zero past `range` when a range is
///   set; a Spot is a Point times the preview's smooth cone factor.
/// - Diffuse is Lambertian, `albedo / pi`; specular is GGX with
///   Schlick Fresnel and Schlick-GGX geometry, `F0` mixed from
///   0.04 and the albedo by `metallic`. Emissive surfaces are area
///   lights with radiance `emission * albedo` (linear).
/// - All five texture slots are sampled (v4.5 slice 5 completed
///   the set): base colour multiplies albedo, metallic-roughness
///   drives roughness/metallic (glTF green/blue), the normal map
///   perturbs the shading normal through the triangle's
///   UV-gradient tangent frame with tangent XY scaled by
///   `normal_scale`, the occlusion map's red channel attenuates
///   indirect light only (environment terms and bounce throughput,
///   glTF strength semantics), and the emissive map replaces
///   albedo in the emission term (`emission * emissive texel`,
///   sRGB-decoded). Undecodable textures fall back to flat values.
/// - Environment light (slice 2): when the scene has an environment
///   enabled, a ray that misses every triangle returns the
///   environment radiance in its direction, and every surface hit
///   takes diffuse irradiance from it (fixed 24-tap Fibonacci
///   quadrature over the cosine-weighted hemisphere, deterministic)
///   plus an 8-tap cone sample around the reflection direction for
///   specular, standing in for a prefiltered environment map — not
///   a GGX convolution, and named as such. The environment sphere
///   is treated as 100 world units away for fog.
/// - Volumes (slice 2): a homogeneous fog (`density` = sigma_t per
///   world unit, `albedo` = sigma_s / sigma_t, `g` = Henyey-Greenstein
///   asymmetry). Each ray segment samples a free-flight distance
///   from Exp(sigma_t): a scatter before the surface adds
///   next-event-estimated in-scattered light at the scatter point
///   and continues the path with throughput scaled by the scattering
///   albedo; a ray that reaches the surface is attenuated in
///   expectation by exp(-sigma_t * distance), because only the
///   fraction of paths that never scattered get there. Point/Spot
///   shadow rays are attenuated by exp(-sigma_t * distance); the Sun
///   is treated as outside the medium, so its shadow rays are not.
/// - SSS (slice 2): a material with `sss` > 0 transmits light as a
///   single pass through the slab — the tracer casts a ray along the
///   incoming direction to the first exit face, evaluates the direct
///   light arriving at the exit point, and attenuates it by
///   exp(-thickness / sss_scale) times `sss`. That is a slab
///   transmission model, not a dipole random walk, and it is named
///   where it is used.
/// - `bounces` is the number of BSDF bounces after the primary
///   hit: 0 is direct light only, the default 4 carries colour
///   bleeding and second-bounce light. Russian roulette starts
///   after the second bounce.
/// - The image is linear radiance times `exposure`, converted to
///   sRGB with the kernel's own `linear_to_srgb` (the proper sRGB
///   curve, not the preview's 1/2.2 gamma approximation).
/// - Determinism: every pixel/sample draws from a stream seeded
///   only by (`seed`, pixel index, sample index), so the same
///   scene, settings and seed render byte-identically, in any
///   order, on any run of the same binary. The environment
///   quadrature and the SSS transmission use no randomness at all.
struct PathTraceSettings {
    int width = 320;
    int height = 180;
    int samples = 16;
    int bounces = 4;
    uint64_t seed = 0;
    float exposure = 1.0f;
    /// Comma-separated render passes to write alongside the main
    /// image (slice 2): any of `diffuse`, `specular`, `emission`,
    /// `shadow`, `depth`. Empty means no passes. Each pass is the
    /// same sRGB encoding as the main image, so a pass decoded back
    /// to linear and summed reproduces the main image.
    std::string passes;
    /// Distance a depth-pass value of 1.0 stands for, in world units.
    float depth_far = 10.0f;
};

struct PathTraceStats {
    int width = 0;
    int height = 0;
    int samples = 0;
    int bounces = 0;
    int triangles = 0;
    uint64_t seed = 0;
    float exposure = 1.0f;
    double seconds = 0.0;
    float hit_fraction = 0.0f;
    Vec3 mean{0, 0, 0};
};

/// Render passes (slice 2): the per-lobe images `render_pathtrace`
/// writes when `passes` is set. `diffuse`, `specular` and `emission`
/// are linear radiance in the same sRGB encoding as the main image,
/// so decoding them back to linear and summing them reproduces the
/// main image up to 8-bit quantisation. `shadow` is the fraction of
/// direct light that survived occlusion at the primary hit (1 lit,
/// 0 umbra), `depth` is the primary-hit distance divided by
/// `depth_far`, clamped to 1.
struct PathTracePasses {
    std::map<std::string, Preview> images;
};

/// Trace the scene into `out` (an sRGB RGBA8 preview, the same shape
/// `render_preview` returns, so `encode_png` / `write_png` apply).
/// When `passes_out` is non-null and `st.passes` names passes, the
/// pass images are filled too. False with `err` when the scene has
/// nothing to trace.
bool render_pathtrace(const Scene& scene, const PathTraceSettings& st, Preview& out,
                      PathTraceStats& stats, std::string& err,
                      PathTracePasses* passes_out = nullptr);

/// Light baking (slice 2): bake direct diffuse radiance
/// (punctual lights with shadows and fog attenuation, plus
/// environment irradiance — no indirect bounces) at every covered
/// texel of `target`'s UV layout into a new texture. The baked
/// texture is returned as encoded PNG bytes (sRGB, like every
/// texture in the store); the caller stores it in the scene. `mat`
/// is the target node's material, `node_idx` the node carrying the
/// mesh, so the bake evaluates lights in world space.
struct LightBakeResult {
    bool ok = false;
    std::string error;
    std::vector<uint8_t> png;  ///< encoded PNG bytes of the baked texture
    int width = 0;
    int height = 0;
    double covered = 0.0;  ///< fraction of texels that hit a triangle
    int sampled_texels = 0;
    Vec3 mean{0, 0, 0};  ///< linear mean radiance over covered texels
};

bool bake_light_map(const Scene& scene, int node_idx, const Mesh& target, const Material& mat,
                    int size, LightBakeResult& out, std::string& err);

}  // namespace kiln
