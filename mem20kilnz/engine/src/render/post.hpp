#pragma once

#include "../render/software.hpp"

#include <string>
#include <vector>

namespace kiln {

/// Denoising + compositing (v2.0 P11 slice 2). Both work on PNG
/// bytes, so an agent can denoise or compose any render the tracer
/// wrote — or any PNG at all — without re-rendering anything.

struct DenoiseStats {
    double noise_before = 0.0;  ///< mean squared deviation from the 3x3 local mean, linear
    double noise_after = 0.0;
    double mean_abs_change = 0.0;  ///< mean |after - before| per channel, sRGB 0..255
};

/// Edge-aware bilateral denoise of an sRGB PNG: the filter runs in
/// linear space (the PNG is decoded to linear, filtered, and
/// re-encoded), with a spatial Gaussian (`sigma_space`, pixels) and
/// a range Gaussian (`sigma_color`, linear radiance). `radius` is
/// the window half-size in pixels. Deterministic: the same input and
/// settings give the same output bytes. False with `err` when the
/// input is not a decodable PNG or a parameter is out of range.
bool denoise_png(const std::vector<uint8_t>& png_bytes, int radius, float sigma_space,
                 float sigma_color, std::vector<uint8_t>& out_png, DenoiseStats& stats,
                 std::string& err);

/// Compose render passes: decode each pass PNG back to linear,
/// sum the radiance passes (diffuse, specular, emission), clamp,
/// and re-encode as sRGB. The passes must all be the same size; at
/// least one pass is required. Shadow and depth passes are
/// diagnostics, not light — passing one is refused with the reason
/// named, rather than silently adding grey to the image. The sum of
/// the three radiance passes reproduces the direct render up to
/// 8-bit quantisation, which is what `render_compose` is for.
bool compose_passes(const std::vector<std::pair<std::string, std::vector<uint8_t>>>& passes,
                    std::vector<uint8_t>& out_png, std::string& err);

}  // namespace kiln
