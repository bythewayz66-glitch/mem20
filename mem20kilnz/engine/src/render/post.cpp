#include "post.hpp"

#include "../core/math.hpp"
#include "../scene/texture.hpp"

#include <algorithm>
#include <cmath>

namespace kiln {
namespace {

// A decoded image in linear float, the working form for both ops.
struct LinImage {
    int w = 0;
    int h = 0;
    std::vector<Vec3> px;  // linear radiance, row-major
};

bool decode_to_linear(const std::vector<uint8_t>& png_bytes, LinImage& out, std::string& err) {
    int w = 0, h = 0;
    std::vector<uint8_t> rgba;
    if (!decode_png_rgba(png_bytes, w, h, rgba, err)) return false;
    out.w = w;
    out.h = h;
    out.px.resize(static_cast<size_t>(w) * h);
    for (size_t i = 0; i < out.px.size(); ++i) {
        out.px[i] = srgb_to_linear(Vec3{rgba[i * 4] / 255.0f, rgba[i * 4 + 1] / 255.0f,
                                        rgba[i * 4 + 2] / 255.0f});
    }
    return true;
}

bool encode_from_linear(const LinImage& img, std::vector<uint8_t>& out_png, std::string& err) {
    Preview pv;
    pv.w = img.w;
    pv.h = img.h;
    pv.rgba.assign(img.px.size() * 4, 0);
    for (size_t i = 0; i < img.px.size(); ++i) {
        const Vec3 srgb = linear_to_srgb(
            Vec3{clamp01(img.px[i].x), clamp01(img.px[i].y), clamp01(img.px[i].z)});
        pv.rgba[i * 4] = static_cast<uint8_t>(clamp01(srgb.x) * 255.0f + 0.5f);
        pv.rgba[i * 4 + 1] = static_cast<uint8_t>(clamp01(srgb.y) * 255.0f + 0.5f);
        pv.rgba[i * 4 + 2] = static_cast<uint8_t>(clamp01(srgb.z) * 255.0f + 0.5f);
        pv.rgba[i * 4 + 3] = 255;
    }
    return encode_png(pv, out_png, err);
}

// Mean squared deviation of each pixel's luminance from its 3x3
// neighbourhood mean: a noise estimator that does not need a
// noiseless reference. A flat noisy patch scores high; a smooth
// gradient scores near zero; a hard edge scores on its own row,
// which is why the denoise test measures a flat patch, not the
// whole image.
double local_noise(const LinImage& img) {
    double sum = 0.0;
    long n = 0;
    for (int y = 0; y < img.h; ++y) {
        for (int x = 0; x < img.w; ++x) {
            double m = 0.0;
            int c = 0;
            for (int dy = -1; dy <= 1; ++dy) {
                for (int dx = -1; dx <= 1; ++dx) {
                    const int xx = std::clamp(x + dx, 0, img.w - 1);
                    const int yy = std::clamp(y + dy, 0, img.h - 1);
                    const Vec3 p = img.px[static_cast<size_t>(yy) * img.w + xx];
                    m += 0.2126 * p.x + 0.7152 * p.y + 0.0722 * p.z;
                    ++c;
                }
            }
            m /= c;
            const Vec3 p = img.px[static_cast<size_t>(y) * img.w + x];
            const double lum = 0.2126 * p.x + 0.7152 * p.y + 0.0722 * p.z;
            const double d = lum - m;
            sum += d * d;
            ++n;
        }
    }
    return n > 0 ? sum / n : 0.0;
}

}  // namespace

bool denoise_png(const std::vector<uint8_t>& png_bytes, int radius, float sigma_space,
                 float sigma_color, std::vector<uint8_t>& out_png, DenoiseStats& stats,
                 std::string& err) {
    if (radius < 0 || radius > 8) {
        err = "denoise radius must be 0..8, got " + std::to_string(radius);
        return false;
    }
    if (!(sigma_space > 0.0f) || sigma_space > 10.0f) {
        err = "denoise sigma_space must be > 0 and <= 10";
        return false;
    }
    if (!(sigma_color > 0.0f) || sigma_color > 2.0f) {
        err = "denoise sigma_color must be > 0 and <= 2";
        return false;
    }
    LinImage in;
    if (!decode_to_linear(png_bytes, in, err)) {
        err = "denoise: input did not decode as a PNG: " + err;
        return false;
    }
    stats.noise_before = local_noise(in);
    LinImage out;
    out.w = in.w;
    out.h = in.h;
    out.px.assign(in.px.size(), Vec3{0, 0, 0});
    const double ss2 = 2.0 * double(sigma_space) * double(sigma_space);
    const double sc2 = 2.0 * double(sigma_color) * double(sigma_color);
    for (int y = 0; y < in.h; ++y) {
        for (int x = 0; x < in.w; ++x) {
            const Vec3 centre = in.px[static_cast<size_t>(y) * in.w + x];
            Vec3 acc{0, 0, 0};
            double wsum = 0.0;
            for (int dy = -radius; dy <= radius; ++dy) {
                for (int dx = -radius; dx <= radius; ++dx) {
                    const int xx = std::clamp(x + dx, 0, in.w - 1);
                    const int yy = std::clamp(y + dy, 0, in.h - 1);
                    const Vec3 p = in.px[static_cast<size_t>(yy) * in.w + xx];
                    const double ds2 = double(dx * dx + dy * dy);
                    const Vec3 dc = p - centre;
                    const double dc2 = double(dc.x * dc.x + dc.y * dc.y + dc.z * dc.z);
                    const double w = std::exp(-ds2 / ss2) * std::exp(-dc2 / sc2);
                    acc = acc + p * float(w);
                    wsum += w;
                }
            }
            out.px[static_cast<size_t>(y) * in.w + x] = wsum > 0.0 ? acc * float(1.0 / wsum) : centre;
        }
    }
    stats.noise_after = local_noise(out);
    double change = 0.0;
    for (size_t i = 0; i < in.px.size(); ++i) {
        const Vec3 a = linear_to_srgb(Vec3{clamp01(in.px[i].x), clamp01(in.px[i].y),
                                           clamp01(in.px[i].z)}) *
                       255.0f;
        const Vec3 b = linear_to_srgb(Vec3{clamp01(out.px[i].x), clamp01(out.px[i].y),
                                           clamp01(out.px[i].z)}) *
                       255.0f;
        change += std::fabs(a.x - b.x) + std::fabs(a.y - b.y) + std::fabs(a.z - b.z);
    }
    stats.mean_abs_change = in.px.empty() ? 0.0 : change / (3.0 * double(in.px.size()));
    return encode_from_linear(out, out_png, err);
}

bool compose_passes(const std::vector<std::pair<std::string, std::vector<uint8_t>>>& passes,
                    std::vector<uint8_t>& out_png, std::string& err) {
    if (passes.empty()) {
        err = "compose needs at least one pass";
        return false;
    }
    LinImage sum;
    bool first = true;
    for (const auto& [name, bytes] : passes) {
        if (name != "diffuse" && name != "specular" && name != "emission") {
            err = "compose cannot add pass '" + name +
                  "': only diffuse, specular and emission are light; shadow and depth are "
                  "diagnostics";
            return false;
        }
        LinImage img;
        if (!decode_to_linear(bytes, img, err)) {
            err = "compose: pass '" + name + "' did not decode as a PNG: " + err;
            return false;
        }
        if (first) {
            sum = img;
            first = false;
        } else {
            if (img.w != sum.w || img.h != sum.h) {
                err = "compose: pass '" + name + "' is " + std::to_string(img.w) + "x" +
                      std::to_string(img.h) + ", expected " + std::to_string(sum.w) + "x" +
                      std::to_string(sum.h);
                return false;
            }
            for (size_t i = 0; i < sum.px.size(); ++i) sum.px[i] = sum.px[i] + img.px[i];
        }
    }
    return encode_from_linear(sum, out_png, err);
}

}  // namespace kiln
