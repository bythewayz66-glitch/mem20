#pragma once

#include "../render/software.hpp"
#include "../scene/scene.hpp"

#include <cstdint>
#include <string>

namespace kiln {

/// Settings for the path tracer (v2.0 P11 slice 1).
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
/// - There is no environment light yet: a ray that misses every
///   triangle returns black. IBL is P11 slice 2 work.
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
///   order, on any run of the same binary.
struct PathTraceSettings {
    int width = 320;
    int height = 180;
    int samples = 16;
    int bounces = 4;
    uint64_t seed = 0;
    float exposure = 1.0f;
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

/// Trace the scene into `out` (an sRGB RGBA8 preview, the same shape
/// `render_preview` returns, so `encode_png` / `write_png` apply).
/// False with `err` when the scene has nothing to trace.
bool render_pathtrace(const Scene& scene, const PathTraceSettings& st, Preview& out,
                      PathTraceStats& stats, std::string& err);

}  // namespace kiln
