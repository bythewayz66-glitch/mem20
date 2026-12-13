// v4.5 slice 8 — beauty. See beauty.hpp for the design and the
// stated limits (no vision model; every metric is a named formula
// over measured numbers).

#include "beauty.hpp"

#include "../core/math.hpp"
#include "../render/software.hpp"
#include "neural.hpp"
#include "prov.hpp"
#include "scene.hpp"
#include "texture.hpp"
#include "unwrap.hpp"

#include <algorithm>
#include <array>
#include <cctype>
#include <cmath>
#include <cstdint>
#include <fstream>
#include <map>
#include <queue>
#include <set>
#include <string>
#include <utility>
#include <vector>

namespace kiln {
namespace {

using nlohmann::json;

BeautyResult fail_result(const std::string& msg) {
    BeautyResult r;
    r.ok = false;
    r.message = msg;
    return r;
}
BeautyResult ok_result(const std::string& msg, json data) {
    BeautyResult r;
    r.ok = true;
    r.message = msg;
    r.data = std::move(data);
    return r;
}

double clampd(double v, double lo, double hi) { return v < lo ? lo : (v > hi ? hi : v); }
double clamp01d(double v) { return clampd(v, 0.0, 1.0); }

bool is_number(const json& j) {
    return j.is_number_integer() || j.is_number_unsigned() || j.is_number_float();
}
double num_key(const json& o, const char* k, double dflt) {
    return (o.is_object() && o.contains(k) && is_number(o[k])) ? o[k].get<double>() : dflt;
}
std::string str_key(const json& o, const char* k, const std::string& dflt) {
    return (o.is_object() && o.contains(k) && o[k].is_string()) ? o[k].get<std::string>()
                                                                : dflt;
}
bool bool_key(const json& o, const char* k, bool dflt) {
    return (o.is_object() && o.contains(k) && o[k].is_boolean()) ? o[k].get<bool>() : dflt;
}
std::string lower_copy(std::string s) {
    for (char& c : s) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return s;
}
bool ends_with(const std::string& s, const std::string& suf) {
    return s.size() >= suf.size() && s.compare(s.size() - suf.size(), suf.size(), suf) == 0;
}

// --- deterministic noise ---------------------------------------------------
// Splitmix64 hash of integer lattice points; value noise with smoothstep
// interpolation, fBm over octaves. Same seed -> same field, byte for byte.

uint64_t hash2(int64_t x, int64_t y, uint64_t seed) {
    uint64_t h = seed + 0x9e3779b97f4a7c15ULL;
    h ^= static_cast<uint64_t>(x + 0x9e3779b97f4a7c15LL) * 0xbf58476d1ce4e5b9ULL;
    h = (h ^ (h >> 30)) * 0x94d049bb133111ebULL;
    h ^= static_cast<uint64_t>(y + 0x9e3779b97f4a7c15LL) * 0xbf58476d1ce4e5b9ULL;
    h = (h ^ (h >> 27)) * 0x94d049bb133111ebULL;
    return h ^ (h >> 31);
}
double lattice(int64_t x, int64_t y, uint64_t seed) {
    return static_cast<double>(hash2(x, y, seed) >> 11) / 9007199254740992.0;
}
double value_noise(double x, double y, uint64_t seed) {
    const int64_t xi = static_cast<int64_t>(std::floor(x));
    const int64_t yi = static_cast<int64_t>(std::floor(y));
    const double xf = x - static_cast<double>(xi);
    const double yf = y - static_cast<double>(yi);
    const double u = xf * xf * (3.0 - 2.0 * xf);
    const double v = yf * yf * (3.0 - 2.0 * yf);
    const double a = lattice(xi, yi, seed), b = lattice(xi + 1, yi, seed);
    const double c = lattice(xi, yi + 1, seed), d = lattice(xi + 1, yi + 1, seed);
    return a + (b - a) * u + (c - a) * v + (a - b - c + d) * u * v;
}
double fbm(double x, double y, uint64_t seed, int octaves) {
    double sum = 0.0, amp = 0.5, norm = 0.0;
    for (int i = 0; i < octaves; ++i) {
        sum += amp * value_noise(x, y, seed + static_cast<uint64_t>(i) * 1013904223ULL);
        norm += amp;
        x *= 2.03;
        y *= 2.03;
        amp *= 0.5;
    }
    return norm > 0 ? sum / norm : 0.0;
}

// --- scene helpers ---------------------------------------------------------

std::vector<int> mesh_nodes(const Scene& s) {
    std::vector<int> out;
    for (int i = 0; i < static_cast<int>(s.nodes.size()); ++i)
        if (s.nodes[i].type == NodeType::Mesh && s.nodes[i].mesh >= 0 &&
            s.nodes[i].mesh < static_cast<int>(s.meshes.size()))
            out.push_back(i);
    return out;
}

bool scene_bounds(const Scene& s, double lo[3], double hi[3]) {
    bool any = false;
    for (int ni : mesh_nodes(s)) {
        const Mesh& m = s.meshes[static_cast<size_t>(s.nodes[ni].mesh)];
        Mat4 w = s.world_matrix(ni);
        for (const Vec3& p : m.positions) {
            Vec3 wp = transform_point(w, p);
            const double c[3] = {wp.x, wp.y, wp.z};
            if (!any) {
                for (int a = 0; a < 3; ++a) lo[a] = hi[a] = c[a];
                any = true;
            } else {
                for (int a = 0; a < 3; ++a) {
                    lo[a] = std::min(lo[a], c[a]);
                    hi[a] = std::max(hi[a], c[a]);
                }
            }
        }
    }
    return any;
}

/// Resolve the target mesh node: "target"/"name" node, else selection
/// when it carries a mesh, else the first mesh node. -1 when none.
int resolve_target_node(const Scene& s, const json& op) {
    const std::string want = str_key(op, "target", str_key(op, "name", ""));
    if (!want.empty()) {
        const int i = s.find_node(want);
        if (i >= 0 && s.nodes[static_cast<size_t>(i)].mesh >= 0) return i;
        return -1;
    }
    if (s.selection >= 0 && s.selection < static_cast<int>(s.nodes.size()) &&
        s.nodes[static_cast<size_t>(s.selection)].mesh >= 0)
        return s.selection;
    const std::vector<int> mn = mesh_nodes(s);
    return mn.empty() ? -1 : mn[0];
}

std::string unique_texture_name(const Scene& s, const std::string& base) {
    std::set<std::string> used;
    for (const Texture& t : s.textures) used.insert(t.name);
    if (!used.count(base)) return base;
    for (int i = 2;; ++i) {
        std::string cand = base + "_" + std::to_string(i);
        if (!used.count(cand)) return cand;
    }
}

int find_texture(const Scene& s, const std::string& name) {
    for (int i = 0; i < static_cast<int>(s.textures.size()); ++i)
        if (s.textures[static_cast<size_t>(i)].name == name) return i;
    return -1;
}

bool read_file_bytes(const std::string& path, std::vector<uint8_t>& out) {
    std::ifstream f(path, std::ios::binary);
    if (!f) return false;
    out.assign(std::istreambuf_iterator<char>(f), std::istreambuf_iterator<char>());
    return true;
}
bool write_file_bytes(const std::string& path, const std::vector<uint8_t>& bytes,
                      std::string& err) {
    std::ofstream f(path, std::ios::binary);
    if (!f) {
        err = "cannot write " + path;
        return false;
    }
    f.write(reinterpret_cast<const char*>(bytes.data()),
            static_cast<std::streamsize>(bytes.size()));
    if (!f) {
        err = "write failed for " + path;
        return false;
    }
    return true;
}

/// Append a structured beauty record to provenance and return its index.
int store_record(Scene& s, json record) {
    json& arr = s.provenance.beauty_records;
    if (!arr.is_array()) arr = json::array();
    record["index"] = static_cast<int>(arr.size());
    arr.push_back(record);
    return static_cast<int>(arr.size()) - 1;
}

// --- image helpers ---------------------------------------------------------

struct Image {
    int w = 0, h = 0;
    std::vector<uint8_t> rgba;  // w*h*4
};

bool load_png_file(const std::string& path, Image& img, std::string& err) {
    std::vector<uint8_t> bytes;
    if (!read_file_bytes(path, bytes)) {
        err = "cannot read " + path;
        return false;
    }
    if (!decode_png_rgba(bytes, img.w, img.h, img.rgba, err)) {
        err = path + ": " + err + " (PNG only; kiln has no JPEG decoder)";
        return false;
    }
    return true;
}

bool save_png_file(const Image& img, const std::string& path, std::string& err) {
    std::vector<uint8_t> png;
    if (!encode_png_rgba(img.w, img.h, img.rgba, png, err)) return false;
    return write_file_bytes(path, png, err);
}

/// Segment a reference image into a silhouette mask. Alpha wins when the
/// image actually uses it (any alpha < 250); otherwise the background is
/// the median corner colour and a pixel is foreground when its RGB
/// distance from that colour exceeds `threshold` (0..1, euclidean/√3).
/// The method used is reported, never assumed.
std::vector<uint8_t> segment_mask(const Image& img, double threshold, std::string& method) {
    const int n = img.w * img.h;
    std::vector<uint8_t> mask(static_cast<size_t>(n), 0);
    bool uses_alpha = false;
    for (int i = 0; i < n; ++i)
        if (img.rgba[static_cast<size_t>(i) * 4 + 3] < 250) uses_alpha = true;
    if (uses_alpha) {
        method = "alpha>=128";
        for (int i = 0; i < n; ++i)
            mask[static_cast<size_t>(i)] =
                img.rgba[static_cast<size_t>(i) * 4 + 3] >= 128 ? 1 : 0;
        return mask;
    }
    method = "corner-background distance>" + std::to_string(threshold);
    const int corners[4] = {0, img.w - 1, (img.h - 1) * img.w, img.h * img.w - 1};
    double bg[3];
    for (int c = 0; c < 3; ++c) {
        double vals[4];
        for (int k = 0; k < 4; ++k)
            vals[k] = img.rgba[static_cast<size_t>(corners[k]) * 4 + c] / 255.0;
        std::sort(vals, vals + 4);
        bg[c] = (vals[1] + vals[2]) * 0.5;
    }
    for (int i = 0; i < n; ++i) {
        double d2 = 0;
        for (int c = 0; c < 3; ++c) {
            const double d = img.rgba[static_cast<size_t>(i) * 4 + c] / 255.0 - bg[c];
            d2 += d * d;
        }
        mask[static_cast<size_t>(i)] = std::sqrt(d2 / 3.0) > threshold ? 1 : 0;
    }
    return mask;
}

/// Nearest-neighbour resample of a mask to w×h (IoU is computed at a
/// common grid; the grid size is reported with the metric).
std::vector<uint8_t> resample_mask(const std::vector<uint8_t>& m, int mw, int mh, int w,
                                   int h) {
    std::vector<uint8_t> out(static_cast<size_t>(w) * h, 0);
    for (int y = 0; y < h; ++y) {
        const int sy = std::min(mh - 1, static_cast<int>((y + 0.5) * mh / h));
        for (int x = 0; x < w; ++x) {
            const int sx = std::min(mw - 1, static_cast<int>((x + 0.5) * mw / w));
            out[static_cast<size_t>(y) * w + x] = m[static_cast<size_t>(sy) * mw + sx];
        }
    }
    return out;
}

double mask_iou(const std::vector<uint8_t>& a, const std::vector<uint8_t>& b) {
    long inter = 0, uni = 0;
    for (size_t i = 0; i < std::min(a.size(), b.size()); ++i) {
        if (a[i] && b[i]) ++inter;
        if (a[i] || b[i]) ++uni;
    }
    return uni > 0 ? static_cast<double>(inter) / static_cast<double>(uni) : 0.0;
}

/// 4×4×4 RGB histogram over masked pixels, normalised to sum 1.
std::vector<double> colour_histogram(const Image& img, const std::vector<uint8_t>& mask) {
    std::vector<double> hist(64, 0.0);
    long count = 0;
    for (int i = 0; i < img.w * img.h; ++i) {
        if (i < static_cast<int>(mask.size()) && !mask[static_cast<size_t>(i)]) continue;
        const int r = img.rgba[static_cast<size_t>(i) * 4] >> 6;
        const int g = img.rgba[static_cast<size_t>(i) * 4 + 1] >> 6;
        const int b = img.rgba[static_cast<size_t>(i) * 4 + 2] >> 6;
        hist[static_cast<size_t>((r * 4 + g) * 4 + b)] += 1.0;
        ++count;
    }
    if (count > 0)
        for (double& v : hist) v /= static_cast<double>(count);
    return hist;
}

/// Histogram-intersection distance: 0.5 * L1 distance, in [0,1].
double histogram_distance(const std::vector<double>& a, const std::vector<double>& b) {
    double l1 = 0;
    for (size_t i = 0; i < std::min(a.size(), b.size()); ++i) l1 += std::abs(a[i] - b[i]);
    return 0.5 * l1;
}

// --- silhouette raster -----------------------------------------------------
// Orthographic coverage masks for the six axis views, framed on the
// scene bounds with a fixed 4% margin, plus a perspective
// three-quarter view framed the same way. Deterministic: same scene,
// same mask, byte for byte.

struct ViewDef {
    const char* name;
    int u_axis;   // world axis mapped to image x
    int v_axis;   // world axis mapped to image y (up)
    float u_sign;
    float v_sign;
};
const ViewDef kAxisViews[] = {
    {"front", 0, 1, 1.0f, 1.0f},  {"back", 0, 1, -1.0f, 1.0f},
    {"side", 2, 1, -1.0f, 1.0f},  {"left", 2, 1, 1.0f, 1.0f},
    {"top", 0, 2, 1.0f, -1.0f},   {"bottom", 0, 2, 1.0f, 1.0f},
};

void raster_tri(std::vector<uint8_t>& mask, int w, int h, const double sx[3],
                const double sy[3]) {
    const double area2 = (sx[1] - sx[0]) * (sy[2] - sy[0]) - (sx[2] - sx[0]) * (sy[1] - sy[0]);
    if (std::abs(area2) < 1e-12) return;
    const int x0 = std::max(0, static_cast<int>(std::floor(std::min({sx[0], sx[1], sx[2]}))));
    const int x1 =
        std::min(w - 1, static_cast<int>(std::ceil(std::max({sx[0], sx[1], sx[2]}))));
    const int y0 = std::max(0, static_cast<int>(std::floor(std::min({sy[0], sy[1], sy[2]}))));
    const int y1 =
        std::min(h - 1, static_cast<int>(std::ceil(std::max({sy[0], sy[1], sy[2]}))));
    for (int y = y0; y <= y1; ++y)
        for (int x = x0; x <= x1; ++x) {
            const double px = x + 0.5, py = y + 0.5;
            const double e0 = (sx[1] - sx[0]) * (py - sy[0]) - (sy[1] - sy[0]) * (px - sx[0]);
            const double e1 = (sx[2] - sx[1]) * (py - sy[1]) - (sy[2] - sy[1]) * (px - sx[1]);
            const double e2 = (sx[0] - sx[2]) * (py - sy[2]) - (sy[0] - sy[2]) * (px - sx[2]);
            const bool inside = area2 > 0 ? (e0 >= 0 && e1 >= 0 && e2 >= 0)
                                          : (e0 <= 0 && e1 <= 0 && e2 <= 0);
            if (inside) mask[static_cast<size_t>(y) * w + x] = 1;
        }
}

/// World-space triangles of every mesh node.
std::vector<std::array<Vec3, 3>> world_triangles(const Scene& s) {
    std::vector<std::array<Vec3, 3>> tris;
    for (int ni : mesh_nodes(s)) {
        const Mesh& m = s.meshes[static_cast<size_t>(s.nodes[ni].mesh)];
        Mat4 wm = s.world_matrix(ni);
        std::vector<Vec3> wp(m.positions.size());
        for (size_t i = 0; i < m.positions.size(); ++i)
            wp[i] = transform_point(wm, m.positions[i]);
        for (const Face& f : m.faces) {
            if (f.v.size() < 3) continue;
            for (size_t t = 1; t + 1 < f.v.size(); ++t) {
                const uint32_t idx[3] = {f.v[0], f.v[t], f.v[t + 1]};
                if (idx[0] >= wp.size() || idx[1] >= wp.size() || idx[2] >= wp.size())
                    continue;
                tris.push_back({wp[idx[0]], wp[idx[1]], wp[idx[2]]});
            }
        }
    }
    return tris;
}

std::vector<uint8_t> silhouette_mask_view(const Scene& s, const std::string& view, int w,
                                          int h, bool& known) {
    known = true;
    std::vector<uint8_t> mask(static_cast<size_t>(w) * h, 0);
    double lo[3], hi[3];
    if (!scene_bounds(s, lo, hi)) return mask;
    const std::vector<std::array<Vec3, 3>> tris = world_triangles(s);
    if (view == "three_quarter") {
        Vec3 center{static_cast<float>((lo[0] + hi[0]) * 0.5),
                    static_cast<float>((lo[1] + hi[1]) * 0.5),
                    static_cast<float>((lo[2] + hi[2]) * 0.5)};
        const double extent = std::max({hi[0] - lo[0], hi[1] - lo[1], hi[2] - lo[2], 1e-6});
        const double d = extent * 2.4;
        Vec3 eye = center + Vec3{static_cast<float>(0.62 * d), static_cast<float>(0.42 * d),
                                 static_cast<float>(0.62 * d)};
        Mat4 vp = mul(perspective(40.0f, static_cast<float>(w) / static_cast<float>(h),
                                  0.01f, static_cast<float>(d * 10.0)),
                      look_at(eye, center, {0, 1, 0}));
        for (const auto& tri : tris) {
            double sx[3], sy[3];
            bool ok = true;
            for (int k = 0; k < 3; ++k) {
                Vec4 c = mul(vp, Vec4{tri[k], 1});
                if (c.w <= 1e-6f) {
                    ok = false;
                    break;
                }
                sx[k] = (c.x / c.w * 0.5 + 0.5) * w;
                sy[k] = (1.0 - (c.y / c.w * 0.5 + 0.5)) * h;
            }
            if (ok) raster_tri(mask, w, h, sx, sy);
        }
        return mask;
    }
    const ViewDef* def = nullptr;
    for (const ViewDef& v : kAxisViews)
        if (view == v.name) def = &v;
    if (!def) {
        known = false;
        return mask;
    }
    const double uc = (lo[def->u_axis] + hi[def->u_axis]) * 0.5;
    const double vc = (lo[def->v_axis] + hi[def->v_axis]) * 0.5;
    const double ue = std::max(hi[def->u_axis] - lo[def->u_axis], 1e-9);
    const double ve = std::max(hi[def->v_axis] - lo[def->v_axis], 1e-9);
    // Uniform scale, 4% margin, aspect preserved.
    const double scale = std::min(w / (ue * 1.08), h / (ve * 1.08));
    auto coord = [](const Vec3& p, int axis) {
        return axis == 0 ? p.x : (axis == 1 ? p.y : p.z);
    };
    for (const auto& tri : tris) {
        double sx[3], sy[3];
        for (int k = 0; k < 3; ++k) {
            sx[k] = w * 0.5 + def->u_sign * (coord(tri[k], def->u_axis) - uc) * scale;
            sy[k] = h * 0.5 - def->v_sign * (coord(tri[k], def->v_axis) - vc) * scale;
        }
        raster_tri(mask, w, h, sx, sy);
    }
    return mask;
}

// --- surface colour / richness --------------------------------------------

struct SurfaceStats {
    bool has_base_texture = false;
    bool has_roughness_map = false;
    bool has_normal_map = false;
    double base_std = 0;       // luminance stddev of base-colour texels
    double rough_std = 0;      // stddev of roughness texels
    double normal_mean_deg = 0;
    double richness = 0;       // named formula, see surface_stats()
    Vec3 mean_colour{0, 0, 0}; // area-weighted mean surface colour (sRGB)
    std::vector<double> histogram;  // 4x4x4 over surface texels/albedo
};

/// Decode a scene texture to pixels; false when absent/undecodable.
bool texture_pixels(const Scene& s, int idx, Image& img) {
    if (idx < 0 || idx >= static_cast<int>(s.textures.size())) return false;
    const Texture& t = s.textures[static_cast<size_t>(idx)];
    std::string err;
    return decode_png_rgba(t.bytes, img.w, img.h, img.rgba, err);
}

SurfaceStats surface_stats(const Scene& s) {
    SurfaceStats st;
    st.histogram.assign(64, 0.0);
    double hist_weight = 0;
    double colour_weight = 0;
    Vec3 colour_sum{0, 0, 0};
    std::set<int> seen_materials;
    for (int ni : mesh_nodes(s)) {
        const int mi = s.nodes[static_cast<size_t>(ni)].material;
        if (mi < 0 || mi >= static_cast<int>(s.materials.size())) continue;
        if (!seen_materials.insert(mi).second) continue;
        const Material& mat = s.materials[static_cast<size_t>(mi)];
        Image base;
        if (texture_pixels(s, mat.tex_base_color, base)) {
            st.has_base_texture = true;
            double sum = 0, sum2 = 0;
            const int n = base.w * base.h;
            Vec3 csum{0, 0, 0};
            for (int i = 0; i < n; ++i) {
                const double r = base.rgba[static_cast<size_t>(i) * 4] / 255.0;
                const double g = base.rgba[static_cast<size_t>(i) * 4 + 1] / 255.0;
                const double b = base.rgba[static_cast<size_t>(i) * 4 + 2] / 255.0;
                const double lum = 0.2126 * r + 0.7152 * g + 0.0722 * b;
                sum += lum;
                sum2 += lum * lum;
                csum += Vec3{static_cast<float>(r), static_cast<float>(g),
                             static_cast<float>(b)};
                const int bin = ((base.rgba[static_cast<size_t>(i) * 4] >> 6) * 4 +
                                 (base.rgba[static_cast<size_t>(i) * 4 + 1] >> 6)) *
                                    4 +
                                (base.rgba[static_cast<size_t>(i) * 4 + 2] >> 6);
                st.histogram[static_cast<size_t>(bin)] += 1.0 / std::max(1, n);
            }
            hist_weight += 1.0;
            const double mean = sum / std::max(1, n);
            st.base_std = std::max(
                st.base_std, std::sqrt(std::max(0.0, sum2 / std::max(1, n) - mean * mean)));
            colour_sum += csum / static_cast<float>(std::max(1, n));
            colour_weight += 1.0;
        } else {
            // Flat albedo: one histogram bin, zero texture variance.
            const int r = static_cast<int>(clamp01d(mat.albedo.x) * 3.999);
            const int g = static_cast<int>(clamp01d(mat.albedo.y) * 3.999);
            const int b = static_cast<int>(clamp01d(mat.albedo.z) * 3.999);
            st.histogram[static_cast<size_t>((r * 4 + g) * 4 + b)] += 1.0;
            hist_weight += 1.0;
            colour_sum += mat.albedo;
            colour_weight += 1.0;
        }
        Image mr;
        if (texture_pixels(s, mat.tex_metallic_roughness, mr)) {
            st.has_roughness_map = true;
            double sum = 0, sum2 = 0;
            const int n = mr.w * mr.h;
            for (int i = 0; i < n; ++i) {
                const double v = mr.rgba[static_cast<size_t>(i) * 4 + 1] / 255.0;  // G
                sum += v;
                sum2 += v * v;
            }
            const double mean = sum / std::max(1, n);
            st.rough_std = std::max(
                st.rough_std, std::sqrt(std::max(0.0, sum2 / std::max(1, n) - mean * mean)));
        }
        if (mat.tex_normal >= 0 && mat.tex_normal < static_cast<int>(s.textures.size())) {
            NormalStrength ns;
            std::string err;
            if (measure_normal_strength(
                    s.textures[static_cast<size_t>(mat.tex_normal)].bytes, mat.normal_scale,
                    ns, err)) {
                st.has_normal_map = true;
                st.normal_mean_deg = std::max(st.normal_mean_deg, ns.mean_deg);
            }
        }
    }
    if (hist_weight > 0)
        for (double& v : st.histogram) v /= hist_weight;
    if (colour_weight > 0) st.mean_colour = colour_sum / static_cast<float>(colour_weight);
    // Richness formula (documented, saturating): base-colour variance
    // is worth 0.5 (full at stddev 0.18), roughness variance 0.3
    // (full at 0.15), normal detail 0.2 (full at 25 degrees mean).
    st.richness = clamp01d(0.5 * std::min(1.0, st.base_std / 0.18) +
                           0.3 * std::min(1.0, st.rough_std / 0.15) +
                           0.2 * std::min(1.0, st.normal_mean_deg / 25.0));
    return st;
}

// --- form measurements -----------------------------------------------------

struct FormStats {
    double extent[3] = {0, 0, 0};
    double diag = 0;
    long triangles = 0;
    double area = 0;
    double mean_edge = 0;
    long sharp_edges = 0;
    long interior_edges = 0;
    double sharp_fraction = 0;  // dihedral > 60 degrees, by edge count
    double mirror_iou_x = 0;
    double mirror_iou_z = 0;
};

FormStats form_stats(const Scene& s) {
    FormStats fs;
    double lo[3], hi[3];
    if (!scene_bounds(s, lo, hi)) return fs;
    for (int a = 0; a < 3; ++a) fs.extent[a] = hi[a] - lo[a];
    fs.diag = std::sqrt(fs.extent[0] * fs.extent[0] + fs.extent[1] * fs.extent[1] +
                        fs.extent[2] * fs.extent[2]);
    // Edge census per mesh (local topology; dihedral is scale-free).
    double edge_len_sum = 0;
    long edge_count = 0;
    for (int ni : mesh_nodes(s)) {
        const Mesh& m = s.meshes[static_cast<size_t>(s.nodes[ni].mesh)];
        struct EdgeInfo {
            std::vector<Vec3> normals;
        };
        std::map<std::pair<uint32_t, uint32_t>, EdgeInfo> edges;
        for (const Face& f : m.faces) {
            if (f.v.size() < 3) continue;
            for (size_t t = 1; t + 1 < f.v.size(); ++t) {
                const uint32_t idx[3] = {f.v[0], f.v[t], f.v[t + 1]};
                if (idx[0] >= m.positions.size() || idx[1] >= m.positions.size() ||
                    idx[2] >= m.positions.size())
                    continue;
                ++fs.triangles;
                const Vec3 a = m.positions[idx[0]], b = m.positions[idx[1]],
                           c = m.positions[idx[2]];
                const Vec3 n = cross(b - a, c - a);
                fs.area += 0.5 * length(n);
                const Vec3 fn = normalize(n);
                for (int k = 0; k < 3; ++k) {
                    const uint32_t u = idx[k], v = idx[(k + 1) % 3];
                    edge_len_sum += length(m.positions[v] - m.positions[u]);
                    ++edge_count;
                    edges[{std::min(u, v), std::max(u, v)}].normals.push_back(fn);
                }
            }
        }
        for (const auto& kv : edges) {
            if (kv.second.normals.size() != 2) continue;
            ++fs.interior_edges;
            const double d = clampd(dot(kv.second.normals[0], kv.second.normals[1]), -1, 1);
            if (std::acos(d) > 60.0 * 3.14159265358979 / 180.0) ++fs.sharp_edges;
        }
    }
    fs.mean_edge = edge_count > 0 ? edge_len_sum / edge_count : 0;
    fs.sharp_fraction =
        fs.interior_edges > 0
            ? static_cast<double>(fs.sharp_edges) / static_cast<double>(fs.interior_edges)
            : 0;
    // Mirror symmetry: front mask vs its horizontal flip (x mirror),
    // side mask vs its flip (z mirror), 128x128 grid.
    const int g = 128;
    bool known = false;
    std::vector<uint8_t> front = silhouette_mask_view(s, "front", g, g, known);
    std::vector<uint8_t> front_flip(static_cast<size_t>(g) * g, 0);
    std::vector<uint8_t> side = silhouette_mask_view(s, "side", g, g, known);
    std::vector<uint8_t> side_flip(static_cast<size_t>(g) * g, 0);
    for (int y = 0; y < g; ++y)
        for (int x = 0; x < g; ++x) {
            front_flip[static_cast<size_t>(y) * g + x] =
                front[static_cast<size_t>(y) * g + (g - 1 - x)];
            side_flip[static_cast<size_t>(y) * g + x] =
                side[static_cast<size_t>(y) * g + (g - 1 - x)];
        }
    fs.mirror_iou_x = mask_iou(front, front_flip);
    fs.mirror_iou_z = mask_iou(side, side_flip);
    return fs;
}

/// Measured axis ratios vs the brief's observations. Keys are "y/x"
/// style (extent ratios); aliases: height=y, width=x, depth=z,
/// length=max(x,z). Returns report rows + mean relative error.
json ratio_report(const FormStats& fs, const json& observations, double tolerance,
                  double& mean_rel_err, int& checked) {
    json rows = json::array();
    mean_rel_err = 0;
    checked = 0;
    if (!observations.is_object()) return rows;
    auto axis_extent = [&](const std::string& name, bool& ok) -> double {
        ok = true;
        if (name == "x" || name == "width") return fs.extent[0];
        if (name == "y" || name == "height") return fs.extent[1];
        if (name == "z" || name == "depth") return fs.extent[2];
        if (name == "length") return std::max(fs.extent[0], fs.extent[2]);
        ok = false;
        return 0;
    };
    for (auto it = observations.begin(); it != observations.end(); ++it) {
        if (!is_number(it.value())) continue;
        const std::string key = it.key();
        const size_t slash = key.find('/');
        if (slash == std::string::npos) continue;
        bool ok_a = false, ok_b = false;
        const double a = axis_extent(lower_copy(key.substr(0, slash)), ok_a);
        const double b = axis_extent(lower_copy(key.substr(slash + 1)), ok_b);
        if (!ok_a || !ok_b || b <= 1e-12) continue;
        const double target = it.value().get<double>();
        const double measured = a / b;
        const double rel = target != 0 ? std::abs(measured - target) / std::abs(target)
                                       : std::abs(measured);
        rows.push_back({{"ratio", key},
                        {"target", target},
                        {"measured", measured},
                        {"relative_error", rel},
                        {"within_tolerance", rel <= tolerance}});
        mean_rel_err += rel;
        ++checked;
    }
    if (checked > 0) mean_rel_err /= checked;
    return rows;
}

json defect(const std::string& name, const std::string& severity, double measured,
            const std::string& detail, const std::string& suggested_op) {
    // v5 slice 1 critique integration: every defect names the lens
    // that shows it, so critique -> lens -> fix -> re-lens is one
    // loop with no guessing which view exposes the problem.
    std::string lens = "lens_contour";
    if (name.rfind("silhouette_iou_low", 0) == 0 || name.rfind("asymmetry", 0) == 0)
        lens = "lens_ghost";
    else if (name.rfind("colour_histogram", 0) == 0 ||
             name.rfind("palette_distance", 0) == 0 ||
             name.rfind("flat_surface", 0) == 0 ||
             name.rfind("surface_richness", 0) == 0)
        lens = "lens_material";
    else if (name.rfind("proportion_ratio_off", 0) == 0)
        lens = "lens_section";
    else if (name.rfind("sharp_edge", 0) == 0)
        lens = "lens_linework";
    else if (name.rfind("detail_density", 0) == 0)
        lens = "lens_curvature";
    return {{"name", name},
            {"severity", severity},
            {"measured", measured},
            {"detail", detail},
            {"suggested_op", suggested_op},
            {"lens", lens}};
}

}  // namespace

// --- beauty_critique -------------------------------------------------------
// The axolotl loop, encoded: reference views + measured observations
// (the brief) -> measure -> named defects -> iterate -> verdict
// (beauty_compare). Every number below is computed from the live
// scene or the reference pixels; the score is a documented weighted
// mean of the components that were actually measured, renormalised
// over those components only.

BeautyResult beauty_critique_op(Scene& scene, const json& op) {
    if (mesh_nodes(scene).empty())
        return fail_result("beauty_critique: no mesh geometry in the scene");
    const json brief = op.contains("brief") && op["brief"].is_object() ? op["brief"] : op;
    const std::string iteration = str_key(op, "iteration", str_key(brief, "iteration", ""));
    const int grid = static_cast<int>(clampd(num_key(op, "grid", 192), 32, 512));
    const double tolerance = clampd(num_key(brief, "tolerance", 0.15), 0.01, 1.0);
    const double seg_threshold = clampd(num_key(op, "segment_threshold", 0.08), 0.01, 0.9);

    json defects = json::array();
    json components = json::object();
    json weights = json::object();

    // 1. Silhouette IoU per reference view + colour histogram distance.
    json view_rows = json::array();
    double iou_sum = 0;
    int iou_count = 0;
    double colour_dist_sum = 0;
    int colour_count = 0;
    const SurfaceStats surf = surface_stats(scene);
    json reference = brief.contains("reference") && brief["reference"].is_object()
                         ? brief["reference"]
                         : json::object();
    for (auto it = reference.begin(); it != reference.end(); ++it) {
        if (!it.value().is_string()) continue;
        const std::string view = lower_copy(it.key());
        const std::string path = it.value().get<std::string>();
        Image ref;
        std::string err;
        if (!load_png_file(path, ref, err))
            return fail_result("beauty_critique: reference '" + view + "': " + err);
        bool known = false;
        std::vector<uint8_t> mine = silhouette_mask_view(scene, view, grid, grid, known);
        if (!known)
            return fail_result("beauty_critique: unknown reference view '" + view +
                               "' (known: front, back, side, left, top, bottom, "
                               "three_quarter)");
        std::string method;
        std::vector<uint8_t> ref_mask = segment_mask(ref, seg_threshold, method);
        std::vector<uint8_t> ref_small =
            resample_mask(ref_mask, ref.w, ref.h, grid, grid);
        const double iou = mask_iou(mine, ref_small);
        const std::vector<double> ref_hist = colour_histogram(ref, ref_mask);
        const double cdist = histogram_distance(surf.histogram, ref_hist);
        view_rows.push_back({{"view", view},
                             {"reference", path},
                             {"silhouette_iou", iou},
                             {"colour_histogram_distance", cdist},
                             {"segment_method", method},
                             {"grid", grid}});
        iou_sum += iou;
        ++iou_count;
        colour_dist_sum += cdist;
        ++colour_count;
        if (iou < 0.75)
            defects.push_back(defect(
                "silhouette_iou_low:" + view, iou < 0.5 ? "error" : "warn", iou,
                "silhouette IoU vs reference '" + view + "' is below 0.75; the outline "
                "does not match the reference turnaround",
                "reshape toward the measured observations, then re-critique"));
        if (cdist > 0.35)
            defects.push_back(defect(
                "colour_histogram_distance_high:" + view, "warn", cdist,
                "surface colour histogram vs reference '" + view +
                    "' distance above 0.35 (0.5*L1 over 4x4x4 bins; surface colours "
                    "are unshaded, reference pixels are shaded, so some distance is "
                    "lighting, not albedo)",
                "beauty_finish_texture with the brief palette"));
    }
    if (iou_count > 0) {
        components["silhouette"] = iou_sum / iou_count;
        weights["silhouette"] = 0.35;
    }
    if (colour_count > 0) {
        components["colour"] = 1.0 - colour_dist_sum / colour_count;
        weights["colour"] = 0.20;
    }

    // 2. Proportion ratios vs measured observations.
    const FormStats form = form_stats(scene);
    double mean_rel = 0;
    int ratio_checked = 0;
    json ratios = json::array();
    if (brief.contains("observations") && brief["observations"].is_object()) {
        ratios = ratio_report(form, brief["observations"], tolerance, mean_rel,
                              ratio_checked);
        for (const json& row : ratios)
            if (!row.value("within_tolerance", true))
                defects.push_back(defect(
                    "proportion_ratio_off:" + row.value("ratio", std::string("?")), "warn",
                    row.value("relative_error", 0.0),
                    "measured " + std::to_string(row.value("measured", 0.0)) +
                        " vs observed target " + std::to_string(row.value("target", 0.0)) +
                        " (relative error above tolerance " + std::to_string(tolerance) +
                        ")",
                    "scale/reshape the named axis toward the observation"));
    }
    if (ratio_checked > 0) {
        components["proportion"] = clamp01d(1.0 - mean_rel);
        weights["proportion"] = 0.20;
    }

    // 3. Palette distance (brief palette vs mean surface colour).
    double palette_dist = -1;
    if (brief.contains("palette") && brief["palette"].is_array() &&
        !brief["palette"].empty()) {
        double best = 1e30;
        for (const json& c : brief["palette"]) {
            if (!c.is_array() || c.size() < 3) continue;
            const double dr = surf.mean_colour.x - c[0].get<double>();
            const double dg = surf.mean_colour.y - c[1].get<double>();
            const double db = surf.mean_colour.z - c[2].get<double>();
            best = std::min(best, std::sqrt((dr * dr + dg * dg + db * db) / 3.0));
        }
        if (best < 1e29) {
            palette_dist = best;
            if (colour_count == 0) {
                components["colour"] = clamp01d(1.0 - palette_dist);
                weights["colour"] = 0.20;
            }
            if (palette_dist > 0.25)
                defects.push_back(defect(
                    "palette_distance_high", "warn", palette_dist,
                    "mean surface colour is far from every brief palette colour",
                    "beauty_finish_texture with the brief palette"));
        }
    }

    // 4. Surface richness + form components (always measured).
    components["surface"] = surf.richness;
    weights["surface"] = 0.15;
    if (!surf.has_base_texture)
        defects.push_back(defect("flat_surface_no_base_texture", "warn", surf.richness,
                                 "no base-colour texture on any mesh material; the "
                                 "surface reads flat at any distance",
                                 "beauty_wear or beauty_finish_texture"));
    else if (surf.richness < 0.25)
        defects.push_back(defect("surface_richness_low", "warn", surf.richness,
                                 "surface richness below 0.25 (base/roughness/normal "
                                 "variance formula in data)",
                                 "beauty_wear"));
    components["form"] = clamp01d(1.0 - form.sharp_fraction);
    weights["form"] = 0.10;
    if (form.sharp_fraction > 0.25)
        defects.push_back(defect(
            "sharp_edge_fraction_high", "warn", form.sharp_fraction,
            std::to_string(form.sharp_edges) + " of " +
                std::to_string(form.interior_edges) +
                " interior edges bend more than 60 degrees; unbevelled hard edges "
                "catch no highlight and read as CG",
            "bevel (region=all, small amount)"));
    const double detail_ratio = form.diag > 0 ? form.mean_edge / form.diag : 0;
    if (detail_ratio > 0.25)
        defects.push_back(defect(
            "detail_density_low", "warn", detail_ratio,
            "mean edge length is above 0.25 of the bounding diagonal; the form is "
            "blockout-coarse",
            "refine (bevel/array detail) or add modelled detail"));
    const std::string symmetry = lower_copy(str_key(brief, "symmetry", ""));
    if (symmetry == "x" && form.mirror_iou_x < 0.8)
        defects.push_back(defect("asymmetry_unintended:x", "warn", form.mirror_iou_x,
                                 "brief expects x symmetry; front mirror IoU below 0.8",
                                 "symmetrize or fix the asymmetric part"));
    if (symmetry == "z" && form.mirror_iou_z < 0.8)
        defects.push_back(defect("asymmetry_unintended:z", "warn", form.mirror_iou_z,
                                 "brief expects z symmetry; side mirror IoU below 0.8",
                                 "symmetrize or fix the asymmetric part"));

    // Score: weighted mean over measured components only.
    double score_num = 0, score_den = 0;
    for (auto it = components.begin(); it != components.end(); ++it) {
        const double w = weights.value(it.key(), 0.0);
        score_num += w * it.value().get<double>();
        score_den += w;
    }
    const double score = score_den > 0 ? score_num / score_den : 0;

    json data = {
        {"iteration", iteration},
        {"beauty_score", score},
        {"score_formula",
         "weighted mean of measured components (silhouette 0.35, colour 0.20, "
         "proportion 0.20, surface 0.15, form 0.10), renormalised over the "
         "components actually measured"},
        {"components", components},
        {"weights", weights},
        {"views", view_rows},
        {"ratios", ratios},
        {"palette_distance", palette_dist >= 0 ? json(palette_dist) : json(nullptr)},
        {"surface",
         {{"has_base_texture", surf.has_base_texture},
          {"has_roughness_map", surf.has_roughness_map},
          {"has_normal_map", surf.has_normal_map},
          {"base_stddev", surf.base_std},
          {"roughness_stddev", surf.rough_std},
          {"normal_mean_deg", surf.normal_mean_deg},
          {"richness", surf.richness},
          {"richness_formula",
           "0.5*min(1,base_std/0.18)+0.3*min(1,rough_std/0.15)+"
           "0.2*min(1,normal_mean_deg/25)"},
          {"mean_colour",
           {surf.mean_colour.x, surf.mean_colour.y, surf.mean_colour.z}}}},
        {"form",
         {{"extent", {form.extent[0], form.extent[1], form.extent[2]}},
          {"triangles", form.triangles},
          {"sharp_fraction", form.sharp_fraction},
          {"mirror_iou_x", form.mirror_iou_x},
          {"mirror_iou_z", form.mirror_iou_z},
          {"mean_edge_over_diag", detail_ratio}}},
        {"defects", defects},
        {"method",
         "silhouette = orthographic coverage mask framed on scene bounds (4% "
         "margin) vs segmented reference PNG; colour = 4x4x4 histogram distance "
         "of unshaded surface colours vs reference pixels; proportions = extent "
         "ratios vs brief observations; no vision model is involved"},
    };

    // Optional side-by-side sheet: reference | silhouette mask per view.
    const std::string sheet_path = str_key(op, "sheet", "");
    if (!sheet_path.empty() && iou_count > 0) {
        const int cell = 192;
        Image sheet;
        sheet.w = cell * 2;
        sheet.h = cell * iou_count;
        sheet.rgba.assign(static_cast<size_t>(sheet.w) * sheet.h * 4, 255);
        int row = 0;
        for (auto it = reference.begin(); it != reference.end(); ++it) {
            if (!it.value().is_string()) continue;
            Image ref;
            std::string err;
            if (!load_png_file(it.value().get<std::string>(), ref, err)) continue;
            bool known = false;
            std::vector<uint8_t> mine =
                silhouette_mask_view(scene, lower_copy(it.key()), cell, cell, known);
            for (int y = 0; y < cell; ++y)
                for (int x = 0; x < cell; ++x) {
                    const int rx = std::min(ref.w - 1, x * ref.w / cell);
                    const int ry = std::min(ref.h - 1, y * ref.h / cell);
                    uint8_t* dst = &sheet.rgba[(static_cast<size_t>(row * cell + y) *
                                                    sheet.w +
                                                x) *
                                               4];
                    const uint8_t* src =
                        &ref.rgba[(static_cast<size_t>(ry) * ref.w + rx) * 4];
                    dst[0] = src[0];
                    dst[1] = src[1];
                    dst[2] = src[2];
                    dst[3] = 255;
                    uint8_t* mdst = &sheet.rgba[(static_cast<size_t>(row * cell + y) *
                                                     sheet.w +
                                                 cell + x) *
                                                4];
                    const uint8_t v = mine[static_cast<size_t>(y) * cell + x] ? 40 : 235;
                    mdst[0] = mdst[1] = mdst[2] = v;
                    mdst[3] = 255;
                }
            ++row;
        }
        std::string err;
        if (!save_png_file(sheet, sheet_path, err))
            return fail_result("beauty_critique: sheet: " + err);
        data["sheet"] = sheet_path;
    }

    if (bool_key(op, "store", true)) {
        json record = {{"kind", "critique"},
                       {"iteration", iteration},
                       {"beauty_score", score},
                       {"components", components},
                       {"defects", defects},
                       {"views", view_rows},
                       {"ratios", ratios}};
        const int idx = store_record(scene, record);
        data["record_index"] = idx;
        // Delta vs the previous critique record, when one exists.
        const json& arr = scene.provenance.beauty_records;
        for (int i = idx - 1; i >= 0; --i) {
            if (arr[static_cast<size_t>(i)].value("kind", "") == "critique") {
                data["previous_score"] =
                    arr[static_cast<size_t>(i)].value("beauty_score", 0.0);
                data["score_delta"] =
                    score - arr[static_cast<size_t>(i)].value("beauty_score", 0.0);
                break;
            }
        }
    }
    return ok_result("beauty critique: score " + std::to_string(score) + ", " +
                         std::to_string(defects.size()) + " named defect(s)",
                     data);
}

// --- beauty_form -----------------------------------------------------------
// Proportion/silhouette analysis: cross-section profile along an axis,
// silhouette width profiles, ratio report vs observations, asymmetry,
// detail density, sharp-edge census. Read-only; an agent acts on the
// numbers (scale an axis, bevel, add detail) and re-measures.

BeautyResult beauty_form_op(const Scene& scene, const json& op) {
    if (mesh_nodes(scene).empty())
        return fail_result("beauty_form: no mesh geometry in the scene");
    const FormStats form = form_stats(scene);
    double lo[3], hi[3];
    scene_bounds(scene, lo, hi);

    // Cross-sections: plane perpendicular to `axis` at `stations`
    // positions; extents from triangle/plane intersection segments.
    std::string axis_name = lower_copy(str_key(op, "axis", ""));
    int axis = 0;
    if (axis_name == "x") axis = 0;
    else if (axis_name == "y") axis = 1;
    else if (axis_name == "z") axis = 2;
    else {  // longest horizontal axis by default (the body axis)
        axis = form.extent[2] > form.extent[0] ? 2 : 0;
        axis_name = axis == 2 ? "z" : "x";
    }
    const int stations = static_cast<int>(clampd(num_key(op, "stations", 9), 3, 33));
    const int other[2] = {axis == 0 ? 1 : 0, axis == 2 ? 1 : 2};
    const std::vector<std::array<Vec3, 3>> tris = world_triangles(scene);
    auto coord = [](const Vec3& p, int a) { return a == 0 ? p.x : (a == 1 ? p.y : p.z); };
    json section_rows = json::array();
    const double axis_len = std::max(form.extent[axis], 1e-12);
    for (int i = 0; i < stations; ++i) {
        const double t = stations == 1 ? 0.5 : static_cast<double>(i) / (stations - 1);
        const double plane = lo[axis] + t * form.extent[axis];
        double slo[2] = {1e30, 1e30}, shi[2] = {-1e30, -1e30};
        int crossings = 0;
        for (const auto& tri : tris) {
            // Segment where the triangle crosses the plane.
            std::vector<std::array<double, 2>> pts;
            for (int k = 0; k < 3; ++k) {
                const Vec3 a = tri[k], b = tri[(k + 1) % 3];
                const double da = coord(a, axis) - plane;
                const double db = coord(b, axis) - plane;
                if ((da < 0 && db < 0) || (da > 0 && db > 0)) continue;
                if (std::abs(db - da) < 1e-12) continue;
                const double f = da / (da - db);
                pts.push_back({coord(a, other[0]) + f * (coord(b, other[0]) - coord(a, other[0])),
                               coord(a, other[1]) + f * (coord(b, other[1]) - coord(a, other[1]))});
            }
            for (const auto& p : pts) {
                ++crossings;
                for (int a = 0; a < 2; ++a) {
                    slo[a] = std::min(slo[a], p[static_cast<size_t>(a)]);
                    shi[a] = std::max(shi[a], p[static_cast<size_t>(a)]);
                }
            }
        }
        const double w0 = crossings > 0 ? shi[0] - slo[0] : 0;
        const double w1 = crossings > 0 ? shi[1] - slo[1] : 0;
        section_rows.push_back(
            {{"t", t},
             {"position", plane},
             {"crossings", crossings},
             {"extent_" + std::string(other[0] == 0 ? "x" : other[0] == 1 ? "y" : "z"), w0},
             {"extent_" + std::string(other[1] == 0 ? "x" : other[1] == 1 ? "y" : "z"), w1},
             {"width_over_axis_length", w0 / axis_len},
             {"depth_over_axis_length", w1 / axis_len},
             {"section_aspect", w1 > 1e-12 ? w0 / w1 : 0.0}});
    }

    // Silhouette width profiles (front/side/top): row-width summary.
    json profiles = json::object();
    const int g = 128;
    for (const char* view : {"front", "side", "top"}) {
        bool known = false;
        std::vector<uint8_t> mask = silhouette_mask_view(scene, view, g, g, known);
        std::vector<double> row_width;
        long covered = 0;
        for (int y = 0; y < g; ++y) {
            int first = g, last = -1;
            for (int x = 0; x < g; ++x)
                if (mask[static_cast<size_t>(y) * g + x]) {
                    first = std::min(first, x);
                    last = std::max(last, x);
                    ++covered;
                }
            row_width.push_back(last >= first ? (last - first + 1) / static_cast<double>(g)
                                              : 0.0);
        }
        double wsum = 0, wmax = 0;
        for (double v : row_width) {
            wsum += v;
            wmax = std::max(wmax, v);
        }
        auto third_mean = [&](int start) {
            double s = 0;
            const int n = g / 3;
            for (int i = start; i < start + n; ++i) s += row_width[static_cast<size_t>(i)];
            return s / n;
        };
        profiles[view] = {{"coverage", static_cast<double>(covered) / (g * g)},
                          {"mean_row_width", wsum / g},
                          {"max_row_width", wmax},
                          {"top_third_width", third_mean(0)},
                          {"bottom_third_width", third_mean(g - g / 3)},
                          {"taper_bottom_over_top",
                           third_mean(0) > 1e-9 ? third_mean(g - g / 3) / third_mean(0)
                                                : 0.0}};
    }

    double mean_rel = 0;
    int ratio_checked = 0;
    json ratios = json::array();
    const json brief = op.contains("brief") && op["brief"].is_object() ? op["brief"] : op;
    if (brief.contains("observations") && brief["observations"].is_object())
        ratios = ratio_report(form, brief["observations"],
                              clampd(num_key(brief, "tolerance", 0.15), 0.01, 1.0),
                              mean_rel, ratio_checked);

    json defects = json::array();
    if (form.sharp_fraction > 0.25)
        defects.push_back(defect("sharp_edge_fraction_high", "warn", form.sharp_fraction,
                                 "unbevelled hard edges dominate the silhouette",
                                 "bevel (region=all, small amount)"));
    const double detail_ratio = form.diag > 0 ? form.mean_edge / form.diag : 0;
    if (detail_ratio > 0.25)
        defects.push_back(defect("detail_density_low", "warn", detail_ratio,
                                 "mean edge above 0.25 of bounding diagonal",
                                 "refine or add modelled detail"));

    json data = {
        {"extent", {form.extent[0], form.extent[1], form.extent[2]}},
        {"axis_ratios",
         {{"y/x", form.extent[0] > 0 ? form.extent[1] / form.extent[0] : 0},
          {"z/x", form.extent[0] > 0 ? form.extent[2] / form.extent[0] : 0},
          {"x/y", form.extent[1] > 0 ? form.extent[0] / form.extent[1] : 0},
          {"z/y", form.extent[1] > 0 ? form.extent[2] / form.extent[1] : 0},
          {"x/z", form.extent[2] > 0 ? form.extent[0] / form.extent[2] : 0},
          {"y/z", form.extent[2] > 0 ? form.extent[1] / form.extent[2] : 0}}},
        {"sections_axis", axis_name},
        {"sections", section_rows},
        {"silhouette_profiles", profiles},
        {"mirror_iou_x", form.mirror_iou_x},
        {"mirror_iou_z", form.mirror_iou_z},
        {"triangles", form.triangles},
        {"surface_area", form.area},
        {"triangles_per_unit_area", form.area > 0 ? form.triangles / form.area : 0},
        {"mean_edge_length", form.mean_edge},
        {"mean_edge_over_diag", detail_ratio},
        {"sharp_edges", form.sharp_edges},
        {"interior_edges", form.interior_edges},
        {"sharp_fraction", form.sharp_fraction},
        {"ratios_vs_observations", ratios},
        {"ratio_mean_relative_error", ratio_checked > 0 ? json(mean_rel) : json(nullptr)},
        {"defects", defects},
        {"method",
         "sections from triangle/plane crossings; profiles from orthographic "
         "coverage masks (128 grid); sharp = dihedral > 60 degrees"},
    };
    return ok_result("beauty form analysis", data);
}

// --- beauty_wear -----------------------------------------------------------
// Procedural wear driven by geometry, baked into UV space:
//   edge wear   convex sharp edges (dihedral-weighted vertex
//               curvature) lighten toward the wear colour and polish
//               (roughness down) — paint rubs off edges first.
//   grime       concave vertices (Laplacian against the normal) and
//               low areas darken toward the grime colour, roughen,
//               and occlude — dirt settles in cavities.
//   scratches   seeded anisotropic ridged noise streaks lighten and
//               groove the normal map.
// Seeded and deterministic. Requires real UVs; without them the op
// refuses by name instead of inventing a layout.

BeautyResult beauty_wear_op(Scene& scene, const json& op) {
    const int node_idx = resolve_target_node(scene, op);
    if (node_idx < 0)
        return fail_result("beauty_wear: no target mesh node (name one with 'target')");
    Node& node = scene.nodes[static_cast<size_t>(node_idx)];
    Mesh& mesh = scene.meshes[static_cast<size_t>(node.mesh)];
    if (node.material < 0 || node.material >= static_cast<int>(scene.materials.size()))
        return fail_result("beauty_wear: node '" + node.name + "' has no material");
    Material& mat = scene.materials[static_cast<size_t>(node.material)];
    const std::vector<UvTri> uv_tris = mesh_uv_triangles(mesh);
    if (uv_tris.empty() || !mesh.has_uv)
        return fail_result("beauty_wear: mesh '" + mesh.name +
                           "' has no UVs to bake wear into (fix: uv_box or uv_unwrap "
                           "first)");
    const int size = static_cast<int>(clampd(num_key(op, "size", 256), 32, 1024));
    const uint64_t seed = static_cast<uint64_t>(std::max(0.0, num_key(op, "seed", 1)));
    const double edge_amt = clamp01d(num_key(op, "edge_wear", 0.6));
    const double grime_amt = clamp01d(num_key(op, "grime", 0.5));
    const double scratch_amt = clamp01d(num_key(op, "scratches", 0.4));
    const double normal_strength = clampd(num_key(op, "normal_strength", 1.0), 0.0, 4.0);
    auto colour_param = [&](const char* k, Vec3 dflt) {
        if (op.contains(k) && op[k].is_array() && op[k].size() >= 3)
            return Vec3{static_cast<float>(clamp01d(op[k][0].get<double>())),
                        static_cast<float>(clamp01d(op[k][1].get<double>())),
                        static_cast<float>(clamp01d(op[k][2].get<double>()))};
        return dflt;
    };
    const Vec3 wear_colour = colour_param("wear_colour", {0.85f, 0.82f, 0.78f});
    const Vec3 grime_colour = colour_param("grime_colour", {0.16f, 0.13f, 0.10f});
    const bool assign = bool_key(op, "assign", true);

    // Per-vertex geometry factors (mesh-local; dihedral is scale-free).
    const size_t nv = mesh.positions.size();
    std::vector<Vec3> vnormal(nv, {0, 0, 0});
    std::vector<std::set<uint32_t>> neighbours(nv);
    struct EdgeFaces {
        std::vector<Vec3> normals;
        uint32_t a = 0, b = 0;
    };
    std::map<std::pair<uint32_t, uint32_t>, EdgeFaces> edges;
    for (const Face& f : mesh.faces) {
        if (f.v.size() < 3) continue;
        for (size_t t = 1; t + 1 < f.v.size(); ++t) {
            const uint32_t idx[3] = {f.v[0], f.v[t], f.v[t + 1]};
            if (idx[0] >= nv || idx[1] >= nv || idx[2] >= nv) continue;
            const Vec3 a = mesh.positions[idx[0]], b = mesh.positions[idx[1]],
                       c = mesh.positions[idx[2]];
            const Vec3 fn = cross(b - a, c - a);
            for (int k = 0; k < 3; ++k) {
                vnormal[idx[k]] += fn;
                neighbours[idx[k]].insert(idx[(k + 1) % 3]);
                neighbours[idx[k]].insert(idx[(k + 2) % 3]);
                const uint32_t u = idx[k], v = idx[(k + 1) % 3];
                EdgeFaces& e = edges[{std::min(u, v), std::max(u, v)}];
                e.a = std::min(u, v);
                e.b = std::max(u, v);
                e.normals.push_back(normalize(fn));
            }
        }
    }
    for (Vec3& n : vnormal) n = normalize(n);
    std::vector<double> convex(nv, 0.0), concave(nv, 0.0);
    std::vector<std::pair<Vec3, Vec3>> sharp_segments;
    for (const auto& kv : edges) {
        const EdgeFaces& e = kv.second;
        if (e.normals.size() != 2) continue;
        const double bend = 1.0 - clampd(dot(e.normals[0], e.normals[1]), -1, 1);
        // Convex vs concave: sign of (face normal sum) against the
        // direction from edge midpoint to the opposite vertices is
        // overkill; the vertex Laplacian sign below splits them.
        // Here both endpoints accumulate bend; the split happens per
        // vertex via the Laplacian.
        convex[e.a] += bend;
        convex[e.b] += bend;
        if (bend > 0.25)  // dihedral above ~41 degrees
            sharp_segments.push_back({mesh.positions[e.a], mesh.positions[e.b]});
    }
    double max_bend = 0;
    for (double v : convex) max_bend = std::max(max_bend, v);
    std::vector<double> edge_factor(nv, 0.0), cavity_factor(nv, 0.0);
    double lo_y = 1e30, hi_y = -1e30;
    for (const Vec3& p : mesh.positions) {
        lo_y = std::min(lo_y, static_cast<double>(p.y));
        hi_y = std::max(hi_y, static_cast<double>(p.y));
    }
    for (size_t i = 0; i < nv; ++i) {
        const double bend_n = max_bend > 0 ? convex[i] / max_bend : 0;
        // Laplacian: mean neighbour minus position. On a convex bump
        // it points inward (against the normal); in a cavity it
        // points outward (with the normal).
        Vec3 lap{0, 0, 0};
        double mean_edge = 0;
        if (!neighbours[i].empty()) {
            for (uint32_t nb : neighbours[i]) {
                lap += mesh.positions[nb];
                mean_edge += length(mesh.positions[nb] - mesh.positions[i]);
            }
            lap = lap / static_cast<float>(neighbours[i].size()) - mesh.positions[i];
            mean_edge /= static_cast<double>(neighbours[i].size());
        }
        const double lap_along = mean_edge > 1e-12
                                     ? dot(lap, vnormal[i]) / mean_edge
                                     : 0.0;
        const double convexness = clamp01d(-lap_along * 2.0);
        const double concaveness = clamp01d(lap_along * 2.0);
        edge_factor[i] = clamp01d(bend_n * (0.35 + 0.65 * convexness) +
                                  0.5 * convexness * bend_n);
        const double low = hi_y > lo_y
                               ? 1.0 - (mesh.positions[i].y - lo_y) / (hi_y - lo_y)
                               : 0.0;
        cavity_factor[i] = clamp01d(concaveness * (0.4 + 0.6 * bend_n) + 0.25 * low * low);
        concave[i] = concaveness;
    }

    // Base colour source: existing texture sampled in UV, else albedo.
    Image base_img;
    const bool have_base = texture_pixels(scene, mat.tex_base_color, base_img);
    auto sample_base = [&](double u, double v) -> Vec3 {
        if (!have_base) return mat.albedo;
        const double uu = u - std::floor(u), vv = v - std::floor(v);
        const int x = std::min(base_img.w - 1, static_cast<int>(uu * base_img.w));
        const int y = std::min(base_img.h - 1, static_cast<int>((1.0 - vv) * base_img.h));
        const uint8_t* p = &base_img.rgba[(static_cast<size_t>(y) * base_img.w + x) * 4];
        return {p[0] / 255.0f, p[1] / 255.0f, p[2] / 255.0f};
    };

    // Rasterise UV triangles into factor fields.
    const int n = size * size;
    std::vector<double> f_edge(static_cast<size_t>(n), -1), f_cavity(static_cast<size_t>(n), 0),
        f_u(static_cast<size_t>(n), 0), f_v(static_cast<size_t>(n), 0);
    std::vector<Vec3> f_pos(static_cast<size_t>(n), {0, 0, 0});
    std::vector<char> f_covered(static_cast<size_t>(n), 0);
    for (const UvTri& tri : uv_tris) {
        double sx[3], sy[3];
        for (int k = 0; k < 3; ++k) {
            sx[k] = tri.uv[k].x * size;
            sy[k] = (1.0 - tri.uv[k].y) * size;
        }
        const double area2 =
            (sx[1] - sx[0]) * (sy[2] - sy[0]) - (sx[2] - sx[0]) * (sy[1] - sy[0]);
        if (std::abs(area2) < 1e-12) continue;
        const int x0 = std::max(0, static_cast<int>(std::floor(std::min({sx[0], sx[1], sx[2]}))));
        const int x1 =
            std::min(size - 1, static_cast<int>(std::ceil(std::max({sx[0], sx[1], sx[2]}))));
        const int y0 = std::max(0, static_cast<int>(std::floor(std::min({sy[0], sy[1], sy[2]}))));
        const int y1 =
            std::min(size - 1, static_cast<int>(std::ceil(std::max({sy[0], sy[1], sy[2]}))));
        for (int y = y0; y <= y1; ++y)
            for (int x = x0; x <= x1; ++x) {
                const double px = x + 0.5, py = y + 0.5;
                const double w0 =
                    ((sx[1] - px) * (sy[2] - py) - (sx[2] - px) * (sy[1] - py)) / area2;
                const double w1 =
                    ((sx[2] - px) * (sy[0] - py) - (sx[0] - px) * (sy[2] - py)) / area2;
                const double w2 = 1.0 - w0 - w1;
                if (w0 < -1e-9 || w1 < -1e-9 || w2 < -1e-9) continue;
                const size_t i = static_cast<size_t>(y) * size + x;
                const double w[3] = {w0, w1, w2};
                double ef = 0, cf = 0;
                for (int k = 0; k < 3; ++k) {
                    if (tri.v[k] < nv) {
                        ef += w[k] * edge_factor[tri.v[k]];
                        cf += w[k] * cavity_factor[tri.v[k]];
                    }
                }
                f_edge[i] = ef;
                f_cavity[i] = cf;
                f_covered[i] = 1;
                f_pos[i] = tri.p[0] * static_cast<float>(w0) +
                           tri.p[1] * static_cast<float>(w1) +
                           tri.p[2] * static_cast<float>(w2);
                f_u[i] = (x + 0.5) / size;
                f_v[i] = 1.0 - (y + 0.5) / size;
            }
    }
    long covered = 0;
    for (double v : f_edge)
        if (v >= 0) ++covered;
    if (covered == 0)
        return fail_result("beauty_wear: UV layout covers no texels at size " +
                           std::to_string(size) + " (UVs outside [0,1]?)");
    // Dilate uncovered texels from neighbours so seams do not show
    // raw background (4 passes of neighbour averaging, wrap-aware).
    for (int pass = 0; pass < 8; ++pass) {
        std::vector<double> ne = f_edge, nc = f_cavity;
        bool filled_any = false;
        for (int y = 0; y < size; ++y)
            for (int x = 0; x < size; ++x) {
                const size_t i = static_cast<size_t>(y) * size + x;
                if (f_edge[i] >= 0) continue;
                double se = 0, sc = 0;
                int cnt = 0;
                const int dx[4] = {1, -1, 0, 0}, dy[4] = {0, 0, 1, -1};
                for (int d = 0; d < 4; ++d) {
                    const int nx = (x + dx[d] + size) % size;
                    const int ny = (y + dy[d] + size) % size;
                    const size_t j = static_cast<size_t>(ny) * size + nx;
                    if (f_edge[j] >= 0) {
                        se += f_edge[j];
                        sc += f_cavity[j];
                        ++cnt;
                    }
                }
                if (cnt > 0) {
                    ne[i] = se / cnt;
                    nc[i] = sc / cnt;
                    filled_any = true;
                }
            }
        f_edge = ne;
        f_cavity = nc;
        if (!filled_any) break;
    }
    for (int y = 0; y < size; ++y)
        for (int x = 0; x < size; ++x) {
            const size_t i = static_cast<size_t>(y) * size + x;
            if (f_edge[i] < 0) f_edge[i] = 0;
            f_u[i] = (x + 0.5) / size;
            f_v[i] = 1.0 - (y + 0.5) / size;
        }

    // Edge-wear distance falloff: vertex curvature alone paints whole
    // faces on coarse meshes (a cube's corners are all "edge"), so the
    // factor decays with the texel's 3D distance to the nearest sharp
    // edge segment. Radius is 10% of the mesh diagonal. Segments are
    // bucketed in a uniform grid so the lookup stays local.
    if (!sharp_segments.empty()) {
        double dlo[3] = {1e30, 1e30, 1e30}, dhi[3] = {-1e30, -1e30, -1e30};
        for (const Vec3& p : mesh.positions) {
            const double c[3] = {p.x, p.y, p.z};
            for (int a = 0; a < 3; ++a) {
                dlo[a] = std::min(dlo[a], c[a]);
                dhi[a] = std::max(dhi[a], c[a]);
            }
        }
        const double diag = std::sqrt((dhi[0] - dlo[0]) * (dhi[0] - dlo[0]) +
                                      (dhi[1] - dlo[1]) * (dhi[1] - dlo[1]) +
                                      (dhi[2] - dlo[2]) * (dhi[2] - dlo[2]));
        const double radius = std::max(diag * 0.10, 1e-9);
        auto seg_dist = [](const Vec3& p, const Vec3& a, const Vec3& b) {
            const Vec3 ab = b - a;
            const double len2 = dot(ab, ab);
            const double tt = len2 > 1e-18
                                  ? clampd(dot(p - a, ab) / len2, 0.0, 1.0)
                                  : 0.0;
            return static_cast<double>(
                length(p - (a + ab * static_cast<float>(tt))));
        };
        for (int i = 0; i < n; ++i) {
            if (!f_covered[static_cast<size_t>(i)]) continue;
            double best = 1e30;
            for (const auto& seg : sharp_segments) {
                // Cheap reject: midpoint farther than radius + half length.
                const Vec3 mid = (seg.first + seg.second) * 0.5f;
                const double reach = radius + 0.5 * length(seg.second - seg.first);
                if (length(f_pos[static_cast<size_t>(i)] - mid) > reach) continue;
                best = std::min(best, seg_dist(f_pos[static_cast<size_t>(i)],
                                               seg.first, seg.second));
                if (best <= 0) break;
            }
            const double fall = best >= 1e29 ? 0.0 : clamp01d(1.0 - best / radius);
            f_edge[static_cast<size_t>(i)] *=
                fall * fall * (3.0 - 2.0 * fall) * 0.92 + 0.08 * fall;
        }
    }

    // Compose maps.
    Image out_base{size, size, std::vector<uint8_t>(static_cast<size_t>(n) * 4, 255)};
    Image out_mr{size, size, std::vector<uint8_t>(static_cast<size_t>(n) * 4, 255)};
    Image out_occ{size, size, std::vector<uint8_t>(static_cast<size_t>(n) * 4, 255)};
    std::vector<double> height(static_cast<size_t>(n), 0.0);
    const double scratch_angle = lattice(7, 13, seed) * 3.14159265358979;
    const double ca = std::cos(scratch_angle), sa = std::sin(scratch_angle);
    double base_lum_before = 0, base_lum_after = 0, base_var_after = 0;
    double rough_before = mat.roughness, rough_after_sum = 0, rough_var_after = 0;
    double edge_lum = 0, face_lum = 0, edge_rough = 0, face_rough = 0;
    long edge_texels = 0, face_texels = 0;
    std::vector<double> rough_map(static_cast<size_t>(n), 0.0);
    std::vector<double> lum_map(static_cast<size_t>(n), 0.0);
    for (int i = 0; i < n; ++i) {
        const double u = f_u[static_cast<size_t>(i)], v = f_v[static_cast<size_t>(i)];
        const double ef = clamp01d(f_edge[static_cast<size_t>(i)]);
        const double cf = clamp01d(f_cavity[static_cast<size_t>(i)]);
        const double grain = fbm(u * 24.0, v * 24.0, seed, 4);
        const double blotch = fbm(u * 5.0 + 40.0, v * 5.0, seed + 77, 3);
        // Scratches: ridged anisotropic noise, thin bright streaks.
        const double ru = u * ca - v * sa, rv = u * sa + v * ca;
        const double streak = value_noise(ru * 6.0, rv * 160.0, seed + 1234);
        const double scratch = scratch_amt * clamp01d((streak - 0.82) / 0.18) *
                               clamp01d(blotch * 1.6);
        const double wear = clamp01d(edge_amt * ef * (0.55 + 0.45 * grain));
        const double grime = clamp01d(grime_amt * cf * (0.45 + 0.55 * blotch));
        Vec3 col = sample_base(u, v);
        const double lum0 = 0.2126 * col.x + 0.7152 * col.y + 0.0722 * col.z;
        // Grain mottling so even flat albedo gains surface variation.
        const double mottle = 1.0 + (grain - 0.5) * 0.22 + (blotch - 0.5) * 0.18;
        col = col * static_cast<float>(mottle);
        col = lerp(col, grime_colour, static_cast<float>(grime * 0.85));
        col = lerp(col, wear_colour, static_cast<float>(wear * 0.9));
        col = lerp(col, wear_colour, static_cast<float>(scratch * 0.7));
        col = {clamp01(col.x), clamp01(col.y), clamp01(col.z)};
        uint8_t* bp = &out_base.rgba[static_cast<size_t>(i) * 4];
        bp[0] = static_cast<uint8_t>(std::round(col.x * 255));
        bp[1] = static_cast<uint8_t>(std::round(col.y * 255));
        bp[2] = static_cast<uint8_t>(std::round(col.z * 255));
        bp[3] = 255;
        const double lum = 0.2126 * col.x + 0.7152 * col.y + 0.0722 * col.z;
        lum_map[static_cast<size_t>(i)] = lum;
        base_lum_before += lum0;
        base_lum_after += lum;
        // Roughness: polished edges, rough grime, smooth scratches.
        double rough = mat.roughness;
        rough += (grain - 0.5) * 0.45 + (blotch - 0.5) * 0.25;
        rough = rough * (1.0 - wear * 0.55) + 0.95 * grime * 0.8;
        rough -= scratch * 0.3;
        rough = clamp01d(rough);
        rough_map[static_cast<size_t>(i)] = rough;
        rough_after_sum += rough;
        const double metallic =
            clamp01d(mat.metallic + wear * clamp01d(num_key(op, "wear_metallic", 0.0)));
        uint8_t* mp = &out_mr.rgba[static_cast<size_t>(i) * 4];
        mp[0] = 0;
        mp[1] = static_cast<uint8_t>(std::round(rough * 255));      // G = roughness
        mp[2] = static_cast<uint8_t>(std::round(metallic * 255));   // B = metallic
        mp[3] = 255;
        const double occ = clamp01d(1.0 - grime * 0.75);
        uint8_t* opx = &out_occ.rgba[static_cast<size_t>(i) * 4];
        opx[0] = opx[1] = opx[2] = static_cast<uint8_t>(std::round(occ * 255));
        opx[3] = 255;
        height[static_cast<size_t>(i)] =
            (grain - 0.5) * 0.35 - grime * 0.5 - scratch * 0.6 + wear * 0.15;
        if (ef > 0.5) {
            edge_lum += lum;
            edge_rough += rough;
            ++edge_texels;
        } else if (ef < 0.1) {
            face_lum += lum;
            face_rough += rough;
            ++face_texels;
        }
    }
    const double mean_lum_after = base_lum_after / n;
    const double mean_rough_after = rough_after_sum / n;
    for (int i = 0; i < n; ++i) {
        base_var_after += (lum_map[static_cast<size_t>(i)] - mean_lum_after) *
                          (lum_map[static_cast<size_t>(i)] - mean_lum_after);
        rough_var_after += (rough_map[static_cast<size_t>(i)] - mean_rough_after) *
                           (rough_map[static_cast<size_t>(i)] - mean_rough_after);
    }
    // Normal map from the height field (wrap-aware derivatives).
    Image out_normal{size, size, std::vector<uint8_t>(static_cast<size_t>(n) * 4, 255)};
    for (int y = 0; y < size; ++y)
        for (int x = 0; x < size; ++x) {
            const double hx = height[static_cast<size_t>(y) * size + (x + 1) % size] -
                              height[static_cast<size_t>(y) * size + (x + size - 1) % size];
            const double hy = height[static_cast<size_t>((y + 1) % size) * size + x] -
                              height[static_cast<size_t>((y + size - 1) % size) * size + x];
            Vec3 nn = normalize(Vec3{static_cast<float>(-hx * normal_strength * 2.0),
                                     static_cast<float>(hy * normal_strength * 2.0), 1.0f});
            uint8_t* p = &out_normal.rgba[(static_cast<size_t>(y) * size + x) * 4];
            p[0] = static_cast<uint8_t>(std::round((nn.x * 0.5f + 0.5f) * 255));
            p[1] = static_cast<uint8_t>(std::round((nn.y * 0.5f + 0.5f) * 255));
            p[2] = static_cast<uint8_t>(std::round((nn.z * 0.5f + 0.5f) * 255));
            p[3] = 255;
        }

    // Store + assign.
    auto store_texture = [&](const Image& img, const std::string& base_name) -> int {
        std::vector<uint8_t> png;
        std::string err;
        if (!encode_png_rgba(img.w, img.h, img.rgba, png, err)) return -1;
        Texture t;
        t.name = unique_texture_name(scene, base_name);
        t.mime_type = "image/png";
        t.bytes = std::move(png);
        t.width = img.w;
        t.height = img.h;
        scene.textures.push_back(std::move(t));
        return static_cast<int>(scene.textures.size()) - 1;
    };
    const std::string stem = str_key(op, "name", "T_Wear_" + mesh.name);
    const int ti_base = store_texture(out_base, stem + "_Base");
    const int ti_mr = store_texture(out_mr, stem + "_MR");
    const int ti_normal = store_texture(out_normal, stem + "_Normal");
    const int ti_occ = store_texture(out_occ, stem + "_Occ");
    if (ti_base < 0 || ti_mr < 0 || ti_normal < 0 || ti_occ < 0)
        return fail_result("beauty_wear: PNG encode failed");
    if (assign) {
        mat.tex_base_color = ti_base;
        mat.tex_metallic_roughness = ti_mr;
        mat.tex_normal = ti_normal;
        mat.tex_occlusion = ti_occ;
    }
    json data = {
        {"target", node.name},
        {"size", size},
        {"seed", seed},
        {"covered_fraction", static_cast<double>(covered) / n},
        {"textures",
         {{"base_color", scene.textures[static_cast<size_t>(ti_base)].name},
          {"metallic_roughness", scene.textures[static_cast<size_t>(ti_mr)].name},
          {"normal", scene.textures[static_cast<size_t>(ti_normal)].name},
          {"occlusion", scene.textures[static_cast<size_t>(ti_occ)].name}}},
        {"assigned", assign},
        {"params",
         {{"edge_wear", edge_amt},
          {"grime", grime_amt},
          {"scratches", scratch_amt},
          {"normal_strength", normal_strength}}},
        {"before",
         {{"base_mean_luminance", base_lum_before / n},
          {"roughness", rough_before},
          {"had_base_texture", have_base}}},
        {"after",
         {{"base_mean_luminance", mean_lum_after},
          {"base_stddev", std::sqrt(base_var_after / n)},
          {"roughness_mean", mean_rough_after},
          {"roughness_stddev", std::sqrt(rough_var_after / n)}}},
        {"edge_vs_face",
         {{"edge_texels", edge_texels},
          {"face_texels", face_texels},
          {"edge_mean_luminance", edge_texels ? edge_lum / edge_texels : 0},
          {"face_mean_luminance", face_texels ? face_lum / face_texels : 0},
          {"luminance_contrast",
           (edge_texels && face_texels) ? edge_lum / edge_texels - face_lum / face_texels
                                        : 0},
          {"edge_mean_roughness", edge_texels ? edge_rough / edge_texels : 0},
          {"face_mean_roughness", face_texels ? face_rough / face_texels : 0}}},
        {"method",
         "edge factor = dihedral bend x convex Laplacian x distance falloff to "
         "nearest sharp edge (radius 10% of diagonal); cavity factor = concave "
         "Laplacian + low height; scratches = seeded anisotropic ridged noise; "
         "all baked through the mesh UVs"},
    };
    const int idx = store_record(scene, {{"kind", "wear"},
                                         {"target", node.name},
                                         {"seed", seed},
                                         {"size", size},
                                         {"after", data["after"]},
                                         {"edge_vs_face", data["edge_vs_face"]}});
    data["record_index"] = idx;
    return ok_result("beauty wear baked onto " + node.name + " (" + std::to_string(size) +
                         "px, seed " + std::to_string(seed) + ")",
                     data);
}

// --- beauty_finish_texture -------------------------------------------------
// Neural-as-clay finishing: a generated texture (slice 6 backend) or
// any input texture gets the finishing pass a shippable asset needs —
// seamless tiling enforcement, palette harmonisation to the brief,
// denoise, resolution — with before/after measurements and
// provenance. With "neural_prompt" the input is generated first by
// gen_neural_generate and its named refusal (backend/weights absent)
// propagates unchanged; there is no procedural fallback dressed as
// neural. Without it, finishing works on any texture, so the pass is
// testable without weights.

namespace {

double seam_error(const Image& img) {
    // Mean absolute difference across the wrap boundary (left vs right
    // column, top vs bottom row), normalised to [0,1]. A perfectly
    // tileable texture still has a gradient across the seam, so this
    // measures discontinuity, not zero-ness; the before/after delta is
    // the honest signal.
    double sum = 0;
    long count = 0;
    for (int y = 0; y < img.h; ++y)
        for (int c = 0; c < 3; ++c) {
            const double a = img.rgba[(static_cast<size_t>(y) * img.w) * 4 + c] / 255.0;
            const double b =
                img.rgba[(static_cast<size_t>(y) * img.w + img.w - 1) * 4 + c] / 255.0;
            sum += std::abs(a - b);
            ++count;
        }
    for (int x = 0; x < img.w; ++x)
        for (int c = 0; c < 3; ++c) {
            const double a = img.rgba[static_cast<size_t>(x) * 4 + c] / 255.0;
            const double b =
                img.rgba[(static_cast<size_t>(img.h - 1) * img.w + x) * 4 + c] / 255.0;
            sum += std::abs(a - b);
            ++count;
        }
    return count > 0 ? sum / count : 0;
}

double noise_level(const Image& img) {
    // Mean absolute Laplacian of luminance, wrap-aware.
    double sum = 0;
    long count = 0;
    auto lum = [&](int x, int y) {
        const uint8_t* p = &img.rgba[(static_cast<size_t>((y + img.h) % img.h) * img.w +
                                      (x + img.w) % img.w) *
                                     4];
        return (0.2126 * p[0] + 0.7152 * p[1] + 0.0722 * p[2]) / 255.0;
    };
    for (int y = 0; y < img.h; ++y)
        for (int x = 0; x < img.w; ++x) {
            sum += std::abs(4.0 * lum(x, y) - lum(x - 1, y) - lum(x + 1, y) - lum(x, y - 1) -
                            lum(x, y + 1));
            ++count;
        }
    return count > 0 ? sum / count : 0;
}

Image resize_bilinear(const Image& src, int w, int h) {
    Image out{w, h, std::vector<uint8_t>(static_cast<size_t>(w) * h * 4, 255)};
    for (int y = 0; y < h; ++y)
        for (int x = 0; x < w; ++x) {
            const double fx = (x + 0.5) * src.w / w - 0.5;
            const double fy = (y + 0.5) * src.h / h - 0.5;
            const int x0 = static_cast<int>(std::floor(fx));
            const int y0 = static_cast<int>(std::floor(fy));
            const double tx = fx - x0, ty = fy - y0;
            auto px = [&](int xx, int yy, int c) {
                xx = std::max(0, std::min(src.w - 1, xx));
                yy = std::max(0, std::min(src.h - 1, yy));
                return src.rgba[(static_cast<size_t>(yy) * src.w + xx) * 4 + c] / 255.0;
            };
            for (int c = 0; c < 4; ++c) {
                const double v = px(x0, y0, c) * (1 - tx) * (1 - ty) +
                                 px(x0 + 1, y0, c) * tx * (1 - ty) +
                                 px(x0, y0 + 1, c) * (1 - tx) * ty +
                                 px(x0 + 1, y0 + 1, c) * tx * ty;
                out.rgba[(static_cast<size_t>(y) * w + x) * 4 + c] =
                    static_cast<uint8_t>(std::round(clamp01d(v) * 255));
            }
        }
    return out;
}

}  // namespace

BeautyResult beauty_finish_texture_op(Scene& scene, const json& op) {
    Image img;
    std::string source_desc;
    json neural_data = nullptr;
    const std::string neural_prompt = str_key(op, "neural_prompt", "");
    if (!neural_prompt.empty()) {
        const std::string neural_out = str_key(op, "neural_out", "");
        if (neural_out.empty())
            return fail_result(
                "beauty_finish_texture: 'neural_prompt' needs 'neural_out' (the raw "
                "generated PNG path, kept for provenance)");
        json gen_op = {{"op", "gen_neural_generate"},
                       {"prompt", neural_prompt},
                       {"out", neural_out},
                       {"seed", num_key(op, "seed", 42)},
                       {"width", static_cast<int>(clampd(num_key(op, "neural_size", 256), 64, 512))},
                       {"height", static_cast<int>(clampd(num_key(op, "neural_size", 256), 64, 512))}};
        if (op.contains("negative_prompt")) gen_op["negative_prompt"] = op["negative_prompt"];
        if (op.contains("steps")) gen_op["steps"] = op["steps"];
        if (op.contains("guidance")) gen_op["guidance"] = op["guidance"];
        GenPipeResult gen = gen_neural_generate_op(scene, gen_op);
        if (!gen.ok)
            return fail_result("beauty_finish_texture: neural generation refused: " +
                               gen.message);
        neural_data = gen.data;
        std::string err;
        if (!load_png_file(neural_out, img, err))
            return fail_result("beauty_finish_texture: " + err);
        source_desc = "neural:" + neural_out;
    } else if (op.contains("texture") && op["texture"].is_string()) {
        const int ti = find_texture(scene, op["texture"].get<std::string>());
        if (ti < 0)
            return fail_result("beauty_finish_texture: no texture named '" +
                               op["texture"].get<std::string>() + "'");
        if (!texture_pixels(scene, ti, img))
            return fail_result("beauty_finish_texture: texture '" +
                               op["texture"].get<std::string>() +
                               "' does not decode as PNG (JPEG has no decoder)");
        source_desc = "texture:" + op["texture"].get<std::string>();
    } else if (op.contains("path") && op["path"].is_string()) {
        std::string err;
        if (!load_png_file(op["path"].get<std::string>(), img, err))
            return fail_result("beauty_finish_texture: " + err);
        source_desc = "path:" + op["path"].get<std::string>();
    } else {
        return fail_result(
            "beauty_finish_texture: give 'texture' (scene texture name), 'path' "
            "(PNG file), or 'neural_prompt' + 'neural_out'");
    }

    const double seam_before = seam_error(img);
    const double noise_before = noise_level(img);
    const int in_w = img.w, in_h = img.h;

    // Palette: parse + validate before touching pixels.
    std::vector<Vec3> palette;
    if (op.contains("palette") && op["palette"].is_array())
        for (const json& c : op["palette"])
            if (c.is_array() && c.size() >= 3)
                palette.push_back({static_cast<float>(clamp01d(c[0].get<double>())),
                                   static_cast<float>(clamp01d(c[1].get<double>())),
                                   static_cast<float>(clamp01d(c[2].get<double>()))});
    const double palette_strength = clamp01d(num_key(op, "palette_strength", 0.5));
    if (palette_strength > 0 && op.contains("palette") && palette.empty())
        return fail_result(
            "beauty_finish_texture: 'palette' holds no [r,g,b] colours to harmonise to");
    auto palette_distance = [&](const Image& im) {
        if (palette.empty()) return -1.0;
        double sum = 0;
        const int n = im.w * im.h;
        for (int i = 0; i < n; ++i) {
            const double r = im.rgba[static_cast<size_t>(i) * 4] / 255.0;
            const double g = im.rgba[static_cast<size_t>(i) * 4 + 1] / 255.0;
            const double b = im.rgba[static_cast<size_t>(i) * 4 + 2] / 255.0;
            double best = 1e30;
            for (const Vec3& c : palette) {
                const double dr = r - c.x, dg = g - c.y, db = b - c.z;
                best = std::min(best, std::sqrt((dr * dr + dg * dg + db * db) / 3.0));
            }
            sum += best;
        }
        return sum / std::max(1, n);
    };
    const double palette_before = palette_distance(img);

    // 1. Resolution.
    int target = static_cast<int>(num_key(op, "size", 0));
    if (target > 0) {
        target = static_cast<int>(clampd(target, 16, 2048));
        if (target != img.w || target != img.h) img = resize_bilinear(img, target, target);
    } else if (bool_key(op, "snap_pow2", false)) {
        int p = 16;
        while (p < std::max(img.w, img.h) && p < 2048) p *= 2;
        if (p != img.w || p != img.h) img = resize_bilinear(img, p, p);
    }

    // 2. Denoise: edge-aware 3x3 (bilateral-lite), wrap-aware so it
    // cannot break tiling. Strength scales the blend.
    const double denoise = clamp01d(num_key(op, "denoise", 0.0));
    if (denoise > 0) {
        Image src = img;
        const double sigma = 0.12;
        for (int y = 0; y < img.h; ++y)
            for (int x = 0; x < img.w; ++x) {
                const uint8_t* center = &src.rgba[(static_cast<size_t>(y) * img.w + x) * 4];
                double acc[3] = {0, 0, 0}, wsum = 0;
                for (int dy = -1; dy <= 1; ++dy)
                    for (int dx = -1; dx <= 1; ++dx) {
                        const int nx = (x + dx + img.w) % img.w;
                        const int ny = (y + dy + img.h) % img.h;
                        const uint8_t* p =
                            &src.rgba[(static_cast<size_t>(ny) * img.w + nx) * 4];
                        double d2 = 0;
                        for (int c = 0; c < 3; ++c) {
                            const double d = (p[c] - center[c]) / 255.0;
                            d2 += d * d;
                        }
                        const double w = std::exp(-d2 / (2 * sigma * sigma));
                        for (int c = 0; c < 3; ++c) acc[c] += w * p[c];
                        wsum += w;
                    }
                uint8_t* dst = &img.rgba[(static_cast<size_t>(y) * img.w + x) * 4];
                for (int c = 0; c < 3; ++c)
                    dst[c] = static_cast<uint8_t>(std::round(
                        center[c] * (1.0 - denoise) + (acc[c] / wsum) * denoise));
            }
    }

    // 3. Seamless tiling: wrap cross-fade. Pixels within a band of
    // each edge blend toward their mirror partner on the opposite
    // edge, reaching 50/50 exactly at the boundary, so the leftmost
    // and rightmost columns are identical and the tile is continuous
    // by construction. (The half-offset cross-blend only moves the
    // discontinuity to wherever the image centre was discontinuous;
    // measured on a centre-step texture it barely moved seam_error.
    // The cross-fade ghosts inside the band instead — the honest
    // trade, named here.)
    const bool seamless = bool_key(op, "seamless", true);
    if (seamless && img.w >= 4 && img.h >= 4) {
        auto cross_fade = [](Image& im, bool horizontal) {
            Image src = im;
            const int len = horizontal ? im.w : im.h;
            const int band = std::max(2, len / 8);
            for (int y = 0; y < im.h; ++y)
                for (int x = 0; x < im.w; ++x) {
                    const int pos = horizontal ? x : y;
                    const int dist_edge = std::min(pos, len - 1 - pos);
                    if (dist_edge >= band) continue;
                    const double a =
                        0.5 * (1.0 - static_cast<double>(dist_edge) / band);
                    const int px = horizontal ? (len - 1 - x) : x;
                    const int py = horizontal ? y : (len - 1 - y);
                    const uint8_t* self =
                        &src.rgba[(static_cast<size_t>(y) * im.w + x) * 4];
                    const uint8_t* partner =
                        &src.rgba[(static_cast<size_t>(py) * im.w + px) * 4];
                    uint8_t* dst = &im.rgba[(static_cast<size_t>(y) * im.w + x) * 4];
                    for (int c = 0; c < 3; ++c)
                        dst[c] = static_cast<uint8_t>(
                            std::round(self[c] * (1.0 - a) + partner[c] * a));
                }
        };
        cross_fade(img, true);
        cross_fade(img, false);
    }

    // 4. Palette harmonisation: move each pixel toward its nearest
    // palette colour by palette_strength. Per-pixel, so tiling-safe; runs after seamless so blended seam pixels are pulled back to the palette too.
    if (!palette.empty() && palette_strength > 0) {
        const int n = img.w * img.h;
        for (int i = 0; i < n; ++i) {
            uint8_t* p = &img.rgba[static_cast<size_t>(i) * 4];
            const double r = p[0] / 255.0, g = p[1] / 255.0, b = p[2] / 255.0;
            const Vec3* best = &palette[0];
            double best_d = 1e30;
            for (const Vec3& c : palette) {
                const double dr = r - c.x, dg = g - c.y, db = b - c.z;
                const double d = dr * dr + dg * dg + db * db;
                if (d < best_d) {
                    best_d = d;
                    best = &c;
                }
            }
            p[0] = static_cast<uint8_t>(
                std::round((r + (best->x - r) * palette_strength) * 255));
            p[1] = static_cast<uint8_t>(
                std::round((g + (best->y - g) * palette_strength) * 255));
            p[2] = static_cast<uint8_t>(
                std::round((b + (best->z - b) * palette_strength) * 255));
        }
    }

    const double seam_after = seam_error(img);
    const double noise_after = noise_level(img);
    const double palette_after = palette_distance(img);

    std::vector<uint8_t> png;
    std::string err;
    if (!encode_png_rgba(img.w, img.h, img.rgba, png, err))
        return fail_result("beauty_finish_texture: " + err);
    Texture t;
    t.name = unique_texture_name(scene, str_key(op, "name", "T_Finished"));
    t.mime_type = "image/png";
    t.bytes = png;
    t.width = img.w;
    t.height = img.h;
    scene.textures.push_back(std::move(t));
    const int ti = static_cast<int>(scene.textures.size()) - 1;

    const std::string out_path = str_key(op, "out", "");
    if (!out_path.empty() && !write_file_bytes(out_path, png, err))
        return fail_result("beauty_finish_texture: " + err);

    // Optional assignment to a target node's material slot.
    std::string assigned;
    if (op.contains("target") && op["target"].is_string()) {
        const int ni = scene.find_node(op["target"].get<std::string>());
        if (ni < 0)
            return fail_result("beauty_finish_texture: no node '" +
                               op["target"].get<std::string>() + "'");
        Node& node = scene.nodes[static_cast<size_t>(ni)];
        if (node.material < 0 || node.material >= static_cast<int>(scene.materials.size()))
            return fail_result("beauty_finish_texture: node '" + node.name +
                               "' has no material");
        const std::string slot =
            texture_slot_canonical(str_key(op, "slot", "base_color"));
        if (slot.empty() ||
            !set_material_texture_slot(
                scene.materials[static_cast<size_t>(node.material)], slot, ti, 0))
            return fail_result("beauty_finish_texture: unknown slot '" +
                               str_key(op, "slot", "base_color") + "'");
        assigned = node.name + ":" + slot;
    }

    json data = {
        {"source", source_desc},
        {"texture", scene.textures[static_cast<size_t>(ti)].name},
        {"texture_index", ti},
        {"input_size", {in_w, in_h}},
        {"output_size", {img.w, img.h}},
        {"out", out_path},
        {"assigned", assigned},
        {"neural", neural_data},
        {"before",
         {{"seam_error", seam_before},
          {"noise", noise_before},
          {"palette_distance", palette_before >= 0 ? json(palette_before) : json(nullptr)}}},
        {"after",
         {{"seam_error", seam_after},
          {"noise", noise_after},
          {"palette_distance", palette_after >= 0 ? json(palette_after) : json(nullptr)}}},
        {"params",
         {{"seamless", seamless},
          {"denoise", denoise},
          {"palette_strength", palette_strength},
          {"palette_colours", static_cast<int>(palette.size())}}},
        {"method",
         "resize (bilinear) -> wrap-aware edge-aware denoise -> half-offset "
         "wrap cross-fade seamless -> per-pixel palette lerp; seam_error = mean abs wrap "
         "discontinuity, noise = mean abs luminance Laplacian"},
    };
    const int idx = store_record(scene, {{"kind", "finish_texture"},
                                         {"source", source_desc},
                                         {"texture", data["texture"]},
                                         {"before", data["before"]},
                                         {"after", data["after"]},
                                         {"neural", neural_data}});
    data["record_index"] = idx;
    return ok_result("beauty finish: " + source_desc + " -> '" +
                         scene.textures[static_cast<size_t>(ti)].name + "'",
                     data);
}

// --- beauty_present --------------------------------------------------------
// Presentation: turntable / contact sheet under a fixed lighting rig
// so assets are judged and listed in good, consistent light. The rig
// and camera are temporary scene state, restored exactly afterwards;
// the render is the deterministic preview renderer, so the same
// scene + rig + size reproduces the same PNG byte for byte.

namespace {

struct PresentGuard {
    Scene& s;
    std::vector<Node> nodes;
    Environment env;
    int active_camera;
    int selection;
    explicit PresentGuard(Scene& sc)
        : s(sc), nodes(sc.nodes), env(sc.env), active_camera(sc.active_camera),
          selection(sc.selection) {}
    ~PresentGuard() {
        s.nodes = nodes;
        s.env = env;
        s.active_camera = active_camera;
        s.selection = selection;
    }
    PresentGuard(const PresentGuard&) = delete;
    PresentGuard& operator=(const PresentGuard&) = delete;
};

void aim_camera(Scene& s, const Vec3& eye, const Vec3& center, float fov) {
    int ci = -1;
    for (int i = 0; i < static_cast<int>(s.nodes.size()); ++i)
        if (s.nodes[static_cast<size_t>(i)].type == NodeType::Camera) {
            ci = i;
            break;
        }
    if (ci < 0) {
        Node cam;
        cam.type = NodeType::Camera;
        cam.name = "BeautyCamera";
        ci = s.add_node(cam);
    }
    s.nodes[static_cast<size_t>(ci)].translation = eye;
    s.nodes[static_cast<size_t>(ci)].rotation_deg = camera_euler_from_forward(center - eye);
    s.nodes[static_cast<size_t>(ci)].fov_deg = fov;
    s.active_camera = ci;
}

void install_rig(Scene& s, const std::string& rig, const Vec3& center, double extent) {
    // Remove scene lights (guard restores them); the rig is the light.
    s.nodes.erase(std::remove_if(s.nodes.begin(), s.nodes.end(),
                                 [](const Node& n) { return n.type == NodeType::Light; }),
                  s.nodes.end());
    auto add_sun = [&](const char* name, Vec3 rotation, Vec3 colour, float intensity) {
        Node n;
        n.type = NodeType::Light;
        n.name = name;
        n.light = LightType::Sun;
        n.translation = center + Vec3{0, static_cast<float>(extent), 0};
        n.rotation_deg = rotation;
        n.light_color = colour;
        n.light_intensity = intensity;
        s.add_node(n);
    };
    if (rig == "flat") {
        add_sun("BeautyKey", {-35, 25, 0}, {1, 1, 1}, 0.9f);
        s.env.enabled = false;
    } else if (rig == "three_point") {
        add_sun("BeautyKey", {-50, 35, 0}, {1, 0.97f, 0.92f}, 1.15f);
        add_sun("BeautyFill", {-20, -55, 0}, {0.85f, 0.9f, 1.0f}, 0.45f);
        add_sun("BeautyRim", {-35, 160, 0}, {1, 1, 1}, 0.8f);
        s.env.enabled = false;
    } else {  // studio: three-point + procedural sky environment
        add_sun("BeautyKey", {-50, 35, 0}, {1, 0.97f, 0.92f}, 1.15f);
        add_sun("BeautyFill", {-20, -55, 0}, {0.85f, 0.9f, 1.0f}, 0.45f);
        add_sun("BeautyRim", {-35, 160, 0}, {1, 1, 1}, 0.8f);
        s.env.enabled = true;
        s.env.mode = "sky";
        s.env.zenith = {0.55f, 0.65f, 0.85f};
        s.env.horizon = {0.92f, 0.94f, 0.97f};
        s.env.ground = {0.35f, 0.33f, 0.30f};
        s.env.intensity = 0.7f;
        s.env.tex = -1;
    }
}

}  // namespace

BeautyResult beauty_present_op(Scene& scene, const json& op) {
    const std::string path = str_key(op, "path", "");
    if (path.empty()) return fail_result("beauty_present needs 'path'");
    if (!ends_with(lower_copy(path), ".png"))
        return fail_result("beauty_present: path must end in '.png', got '" + path + "'");
    if (mesh_nodes(scene).empty())
        return fail_result("beauty_present: no mesh geometry in the scene");
    const std::string mode = lower_copy(str_key(op, "mode", "contact_sheet"));
    if (mode != "contact_sheet" && mode != "turntable")
        return fail_result("beauty_present: unknown mode '" + mode +
                           "' (known: contact_sheet, turntable)");
    const std::string rig = lower_copy(str_key(op, "rig", "studio"));
    if (rig != "studio" && rig != "three_point" && rig != "flat")
        return fail_result("beauty_present: unknown rig '" + rig +
                           "' (known: studio, three_point, flat)");
    const int cell = static_cast<int>(clampd(num_key(op, "cell", 256), 64, 512));
    const int samples = static_cast<int>(clampd(num_key(op, "samples", 2), 1, 4));

    double lo[3], hi[3];
    scene_bounds(scene, lo, hi);
    Vec3 center{static_cast<float>((lo[0] + hi[0]) * 0.5),
                static_cast<float>((lo[1] + hi[1]) * 0.5),
                static_cast<float>((lo[2] + hi[2]) * 0.5)};
    const double extent = std::max({hi[0] - lo[0], hi[1] - lo[1], hi[2] - lo[2], 1e-6});
    const double d = extent * 2.3;

    struct Shot {
        std::string name;
        Vec3 eye;
    };
    std::vector<Shot> shots;
    if (mode == "turntable") {
        const int frames = static_cast<int>(clampd(num_key(op, "frames", 8), 2, 16));
        const double elevation = clampd(num_key(op, "elevation_deg", 18), -60, 80);
        for (int i = 0; i < frames; ++i) {
            const double ang = 2.0 * 3.14159265358979 * i / frames;
            const double el = elevation * 3.14159265358979 / 180.0;
            shots.push_back({"frame_" + std::to_string(i),
                             center + Vec3{static_cast<float>(std::sin(ang) * std::cos(el) * d),
                                           static_cast<float>(std::sin(el) * d),
                                           static_cast<float>(std::cos(ang) * std::cos(el) * d)}});
        }
    } else {
        shots = {{"front", center + Vec3{0, static_cast<float>(0.12 * d),
                                         static_cast<float>(d)}},
                 {"side", center + Vec3{static_cast<float>(d),
                                        static_cast<float>(0.12 * d), 0}},
                 {"three_quarter",
                  center + Vec3{static_cast<float>(0.68 * d), static_cast<float>(0.42 * d),
                                static_cast<float>(0.68 * d)}},
                 {"top", center + Vec3{0, static_cast<float>(d), static_cast<float>(0.01 * d)}}};
    }
    const int cols = mode == "turntable"
                         ? static_cast<int>(std::ceil(std::sqrt(shots.size())))
                         : 2;
    const int rows = static_cast<int>((shots.size() + cols - 1) / cols);
    Image sheet{cell * cols, cell * rows,
                std::vector<uint8_t>(static_cast<size_t>(cell * cols) * cell * rows * 4,
                                     255)};
    json shot_names = json::array();
    {
        PresentGuard guard(scene);
        install_rig(scene, rig, center, extent);
        for (size_t i = 0; i < shots.size(); ++i) {
            aim_camera(scene, shots[i].eye, center, 40.0f);
            Preview img = render_preview(scene, cell, cell, samples);
            const int ox = static_cast<int>(i % static_cast<size_t>(cols)) * cell;
            const int oy = static_cast<int>(i / static_cast<size_t>(cols)) * cell;
            for (int y = 0; y < cell; ++y)
                for (int x = 0; x < cell; ++x) {
                    const size_t src = (static_cast<size_t>(y) * cell + x) * 4;
                    const size_t dst =
                        (static_cast<size_t>(oy + y) * sheet.w + ox + x) * 4;
                    for (int c = 0; c < 4; ++c) sheet.rgba[dst + c] = img.rgba[src + c];
                }
            shot_names.push_back(shots[i].name);
        }
    }
    std::string err;
    if (!save_png_file(sheet, path, err))
        return fail_result("beauty_present: " + err);
    json data = {{"path", path},
                 {"mode", mode},
                 {"rig", rig},
                 {"width", sheet.w},
                 {"height", sheet.h},
                 {"cell", cell},
                 {"samples", samples},
                 {"shots", shot_names},
                 {"deterministic",
                  "preview renderer, fixed rig/camera framing on scene bounds; same "
                  "scene reproduces the same PNG"}};
    if (bool_key(op, "store", true)) {
        const int idx = store_record(scene, {{"kind", "present"},
                                             {"path", path},
                                             {"mode", mode},
                                             {"rig", rig}});
        data["record_index"] = idx;
    }
    return ok_result("beauty presentation written to " + path, data);
}

// --- beauty_compare --------------------------------------------------------
// The side-by-side verdict. Two images measured against each other
// (silhouette IoU, colour histogram distance) and, when a reference
// is given, each against the reference — the winner is the one with
// the higher reference IoU, tie-broken by lower colour distance.
// Without a reference there is no honest winner and the op says so.
// Two critique records can be compared the same way by index.

BeautyResult beauty_compare_op(Scene& scene, const json& op) {
    json data = json::object();
    bool have_verdict = false;
    std::string verdict = "no winner without a reference or brief";

    if (op.contains("a_record") && op.contains("b_record")) {
        const json& arr = scene.provenance.beauty_records;
        const int ai = static_cast<int>(num_key(op, "a_record", -1));
        const int bi = static_cast<int>(num_key(op, "b_record", -1));
        if (!arr.is_array() || ai < 0 || bi < 0 || ai >= static_cast<int>(arr.size()) ||
            bi >= static_cast<int>(arr.size()))
            return fail_result("beauty_compare: record index out of range (" +
                               std::to_string(arr.is_array() ? arr.size() : 0) +
                               " beauty records stored)");
        const json& a = arr[static_cast<size_t>(ai)];
        const json& b = arr[static_cast<size_t>(bi)];
        if (a.value("kind", "") != "critique" || b.value("kind", "") != "critique")
            return fail_result(
                "beauty_compare: both records must be critiques to compare scores");
        const double sa = a.value("beauty_score", 0.0);
        const double sb = b.value("beauty_score", 0.0);
        data["a_record"] = ai;
        data["b_record"] = bi;
        data["a_score"] = sa;
        data["b_score"] = sb;
        data["score_delta_b_minus_a"] = sb - sa;
        data["a_defects"] = a.contains("defects") ? a["defects"].size() : 0;
        data["b_defects"] = b.contains("defects") ? b["defects"].size() : 0;
        verdict = sb > sa ? "b" : (sa > sb ? "a" : "tie");
        have_verdict = true;
    }

    const std::string a_path = str_key(op, "a_path", "");
    const std::string b_path = str_key(op, "b_path", "");
    if (!a_path.empty() || !b_path.empty()) {
        if (a_path.empty() || b_path.empty())
            return fail_result("beauty_compare: give both 'a_path' and 'b_path'");
        Image a, b;
        std::string err;
        if (!load_png_file(a_path, a, err)) return fail_result("beauty_compare: " + err);
        if (!load_png_file(b_path, b, err)) return fail_result("beauty_compare: " + err);
        const double threshold = clampd(num_key(op, "segment_threshold", 0.08), 0.01, 0.9);
        std::string method_a, method_b;
        std::vector<uint8_t> mask_a = segment_mask(a, threshold, method_a);
        std::vector<uint8_t> mask_b = segment_mask(b, threshold, method_b);
        const int g = 256;
        std::vector<uint8_t> ma = resample_mask(mask_a, a.w, a.h, g, g);
        std::vector<uint8_t> mb = resample_mask(mask_b, b.w, b.h, g, g);
        data["a_path"] = a_path;
        data["b_path"] = b_path;
        data["silhouette_iou_a_b"] = mask_iou(ma, mb);
        data["colour_histogram_distance_a_b"] =
            histogram_distance(colour_histogram(a, mask_a), colour_histogram(b, mask_b));
        data["segment_methods"] = {method_a, method_b};

        const std::string ref_path = str_key(op, "reference", "");
        if (!ref_path.empty()) {
            Image ref;
            if (!load_png_file(ref_path, ref, err))
                return fail_result("beauty_compare: " + err);
            std::string method_r;
            std::vector<uint8_t> mask_r = segment_mask(ref, threshold, method_r);
            std::vector<uint8_t> mr = resample_mask(mask_r, ref.w, ref.h, g, g);
            const double iou_a = mask_iou(ma, mr), iou_b = mask_iou(mb, mr);
            const double cd_a =
                histogram_distance(colour_histogram(a, mask_a),
                                   colour_histogram(ref, mask_r));
            const double cd_b =
                histogram_distance(colour_histogram(b, mask_b),
                                   colour_histogram(ref, mask_r));
            data["reference"] = ref_path;
            data["a_vs_reference"] = {{"silhouette_iou", iou_a},
                                      {"colour_histogram_distance", cd_a}};
            data["b_vs_reference"] = {{"silhouette_iou", iou_b},
                                      {"colour_histogram_distance", cd_b}};
            if (std::abs(iou_a - iou_b) > 1e-9)
                verdict = iou_b > iou_a ? "b" : "a";
            else
                verdict = cd_b < cd_a ? "b" : (cd_a < cd_b ? "a" : "tie");
            have_verdict = true;
        }

        const std::string sheet_path = str_key(op, "sheet", "");
        if (!sheet_path.empty()) {
            const int cell = 256;
            Image sheet{cell * 2, cell,
                        std::vector<uint8_t>(static_cast<size_t>(cell * 2) * cell * 4, 255)};
            const Image* imgs[2] = {&a, &b};
            for (int side = 0; side < 2; ++side) {
                const Image& im = *imgs[side];
                for (int y = 0; y < cell; ++y)
                    for (int x = 0; x < cell; ++x) {
                        const int sx = std::min(im.w - 1, x * im.w / cell);
                        const int sy = std::min(im.h - 1, y * im.h / cell);
                        const uint8_t* src =
                            &im.rgba[(static_cast<size_t>(sy) * im.w + sx) * 4];
                        uint8_t* dst = &sheet.rgba[(static_cast<size_t>(y) * sheet.w +
                                                    side * cell + x) *
                                                   4];
                        dst[0] = src[0];
                        dst[1] = src[1];
                        dst[2] = src[2];
                        dst[3] = 255;
                    }
            }
            if (!save_png_file(sheet, sheet_path, err))
                return fail_result("beauty_compare: sheet: " + err);
            data["sheet"] = sheet_path;
        }
    }

    if (data.empty())
        return fail_result(
            "beauty_compare: give 'a_path'+'b_path' (PNGs) and/or "
            "'a_record'+'b_record' (critique record indices)");
    data["verdict"] = verdict;
    data["verdict_basis"] =
        have_verdict ? "higher reference silhouette IoU, tie-break lower colour "
                       "histogram distance; records by beauty_score"
                     : "difference measured; no reference/brief, so no winner is "
                       "claimed";
    if (bool_key(op, "store", true)) {
        json record = {{"kind", "compare"}, {"verdict", verdict}};
        if (data.contains("score_delta_b_minus_a"))
            record["score_delta_b_minus_a"] = data["score_delta_b_minus_a"];
        if (data.contains("silhouette_iou_a_b"))
            record["silhouette_iou_a_b"] = data["silhouette_iou_a_b"];
        data["record_index"] = store_record(scene, record);
    }
    return ok_result("beauty compare verdict: " + verdict, data);
}

}  // namespace kiln
