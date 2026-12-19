#include "texture.hpp"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstring>

#include <stb_image_write.h>
#include <zlib.h>

namespace kiln {
namespace {

uint32_t be32(const uint8_t* p) {
    return (uint32_t(p[0]) << 24) | (uint32_t(p[1]) << 16) | (uint32_t(p[2]) << 8) |
           uint32_t(p[3]);
}

uint16_t be16(const uint8_t* p) {
    return static_cast<uint16_t>((uint16_t(p[0]) << 8) | uint16_t(p[1]));
}

std::string lower_ascii(std::string s) {
    for (char& c : s) {
        if (c >= 'A' && c <= 'Z') c = static_cast<char>(c - 'A' + 'a');
    }
    return s;
}

uint8_t to_byte(float v) {
    if (!(v > 0.0f)) return 0;
    if (v >= 1.0f) return 255;
    return static_cast<uint8_t>(std::lround(v * 255.0f));
}

}  // namespace

bool encode_png_rgba(int width, int height, const std::vector<uint8_t>& rgba,
                     std::vector<uint8_t>& out, std::string& err) {
    if (width < 1 || height < 1 ||
        rgba.size() != static_cast<size_t>(width) * height * 4) {
        err = "png encode: pixels are not " + std::to_string(width) + "x" +
              std::to_string(height) + " RGBA";
        return false;
    }
    out.clear();
    stbi_write_png_to_func(
        [](void* ctx, void* data, int n) {
            auto* sink = static_cast<std::vector<uint8_t>*>(ctx);
            const auto* p = static_cast<const uint8_t*>(data);
            sink->insert(sink->end(), p, p + n);
        },
        &out, width, height, 4, rgba.data(), width * 4);
    if (out.empty()) {
        err = "png encode failed";
        return false;
    }
    return true;
}

bool decode_png_rgba(const std::vector<uint8_t>& bytes, int& width, int& height,
                     std::vector<uint8_t>& rgba, std::string& err) {
    static const uint8_t kSig[8] = {0x89, 0x50, 0x4E, 0x47, 0x0D, 0x0A, 0x1A, 0x0A};
    if (bytes.size() < 8 || std::memcmp(bytes.data(), kSig, 8) != 0) {
        err = "not a PNG file";
        return false;
    }
    int w = 0, h = 0, depth = 0, color = -1, interlace = -1;
    bool have_ihdr = false;
    std::vector<uint8_t> plte, idat;
    size_t pos = 8;
    while (pos + 8 <= bytes.size()) {
        const uint32_t len = be32(&bytes[pos]);
        if (pos + 12 + len > bytes.size()) {
            err = "truncated PNG chunk";
            return false;
        }
        const uint8_t* data = &bytes[pos + 8];
        if (std::memcmp(&bytes[pos + 4], "IHDR", 4) == 0) {
            if (len != 13) {
                err = "bad PNG IHDR length";
                return false;
            }
            w = static_cast<int>(be32(data));
            h = static_cast<int>(be32(data + 4));
            depth = data[8];
            color = data[9];
            if (data[10] != 0 || data[11] != 0) {
                err = "unsupported PNG compression or filter method";
                return false;
            }
            interlace = data[12];
            have_ihdr = true;
        } else if (std::memcmp(&bytes[pos + 4], "PLTE", 4) == 0) {
            plte.assign(data, data + len);
        } else if (std::memcmp(&bytes[pos + 4], "IDAT", 4) == 0) {
            idat.insert(idat.end(), data, data + len);
        } else if (std::memcmp(&bytes[pos + 4], "IEND", 4) == 0) {
            break;
        }
        pos += 12 + len;
    }
    if (!have_ihdr) {
        err = "PNG has no IHDR";
        return false;
    }
    if (interlace != 0) {
        err = "interlaced PNG is not supported (Adam7)";
        return false;
    }
    if (w <= 0 || h <= 0 || w > 65535 || h > 65535) {
        err = "bad PNG dimensions";
        return false;
    }
    int channels = 0;
    if (color == 0) channels = 1;
    else if (color == 2) channels = 3;
    else if (color == 3) channels = 1;
    else if (color == 4) channels = 2;
    else if (color == 6) channels = 4;
    else {
        err = "unsupported PNG color type " + std::to_string(color);
        return false;
    }
    if (depth != 1 && depth != 2 && depth != 4 && depth != 8 && depth != 16) {
        err = "unsupported PNG bit depth " + std::to_string(depth);
        return false;
    }
    if ((color == 2 || color == 4 || color == 6) && depth != 8 && depth != 16) {
        err = "bit depth " + std::to_string(depth) + " is invalid for PNG color type " +
              std::to_string(color);
        return false;
    }
    if (color == 3 && (depth == 16 || plte.empty())) {
        err = "palette PNG has no usable PLTE chunk";
        return false;
    }
    const size_t row_bytes = (static_cast<size_t>(w) * channels * depth + 7) / 8;
    // PNG filters work on whole bytes-per-pixel: at least 1, and a full
    // sample for 8/16-bit images.
    const size_t bpp = std::max<size_t>(1, (channels * depth + 7) / 8);
    const size_t raw_size = static_cast<size_t>(h) * (1 + row_bytes);
    std::vector<uint8_t> raw(raw_size);
    uLongf dest_len = static_cast<uLongf>(raw_size);
    if (uncompress(raw.data(), &dest_len, idat.data(), static_cast<uLong>(idat.size())) !=
            Z_OK ||
        dest_len != raw_size) {
        err = "PNG pixel data did not inflate";
        return false;
    }
    std::vector<uint8_t> img(static_cast<size_t>(h) * row_bytes);
    for (int y = 0; y < h; ++y) {
        const uint8_t* src = &raw[static_cast<size_t>(y) * (1 + row_bytes) + 1];
        uint8_t* dst = &img[static_cast<size_t>(y) * row_bytes];
        const uint8_t* prev = y > 0 ? &img[static_cast<size_t>(y - 1) * row_bytes] : nullptr;
        const int f = raw[static_cast<size_t>(y) * (1 + row_bytes)];
        for (size_t i = 0; i < row_bytes; ++i) {
            const int a = i >= bpp ? dst[i - bpp] : 0;
            const int b = prev ? prev[i] : 0;
            const int c = (i >= bpp && prev) ? prev[i - bpp] : 0;
            int v = src[i];
            switch (f) {
                case 0: break;
                case 1: v += a; break;
                case 2: v += b; break;
                case 3: v += (a + b) / 2; break;
                case 4: {
                    const int p = a + b - c;
                    const int pa = std::abs(p - a), pb = std::abs(p - b), pc = std::abs(p - c);
                    v += (pa <= pb && pa <= pc) ? a : (pb <= pc ? b : c);
                    break;
                }
                default:
                    err = "unknown PNG filter type " + std::to_string(f);
                    return false;
            }
            dst[i] = static_cast<uint8_t>(v & 0xFF);
        }
    }
    // One sample, 0..255. Sub-byte depths are unpacked and scaled; 16-bit
    // samples keep their high byte, which is the precision the bake
    // sampler can use.
    auto sample = [&](int x, int y, int ch) -> int {
        const size_t bit = (static_cast<size_t>(x) * channels + ch) * depth;
        if (depth == 8) {
            return img[static_cast<size_t>(y) * row_bytes + bit / 8];
        }
        if (depth == 16) {
            return img[static_cast<size_t>(y) * row_bytes + bit / 8];
        }
        const int byte = img[static_cast<size_t>(y) * row_bytes + bit / 8];
        const int shift = 8 - depth - static_cast<int>(bit % 8);
        const int v = (byte >> shift) & ((1 << depth) - 1);
        if (color == 3) return v;  // palette index, not a colour
        return v * 255 / ((1 << depth) - 1);
    };
    rgba.assign(static_cast<size_t>(w) * h * 4, 0);
    for (int y = 0; y < h; ++y) {
        for (int x = 0; x < w; ++x) {
            const size_t o = (static_cast<size_t>(y) * w + x) * 4;
            if (color == 0) {
                const int g = sample(x, y, 0);
                rgba[o] = rgba[o + 1] = rgba[o + 2] = static_cast<uint8_t>(g);
                rgba[o + 3] = 255;
            } else if (color == 2) {
                rgba[o] = static_cast<uint8_t>(sample(x, y, 0));
                rgba[o + 1] = static_cast<uint8_t>(sample(x, y, 1));
                rgba[o + 2] = static_cast<uint8_t>(sample(x, y, 2));
                rgba[o + 3] = 255;
            } else if (color == 3) {
                const int idx = sample(x, y, 0);
                if (static_cast<size_t>(idx) * 3 + 2 >= plte.size()) {
                    err = "palette PNG index out of range";
                    return false;
                }
                rgba[o] = plte[static_cast<size_t>(idx) * 3];
                rgba[o + 1] = plte[static_cast<size_t>(idx) * 3 + 1];
                rgba[o + 2] = plte[static_cast<size_t>(idx) * 3 + 2];
                rgba[o + 3] = 255;
            } else if (color == 4) {
                const int g = sample(x, y, 0);
                rgba[o] = rgba[o + 1] = rgba[o + 2] = static_cast<uint8_t>(g);
                rgba[o + 3] = static_cast<uint8_t>(sample(x, y, 1));
            } else {
                rgba[o] = static_cast<uint8_t>(sample(x, y, 0));
                rgba[o + 1] = static_cast<uint8_t>(sample(x, y, 1));
                rgba[o + 2] = static_cast<uint8_t>(sample(x, y, 2));
                rgba[o + 3] = static_cast<uint8_t>(sample(x, y, 3));
            }
        }
    }
    width = w;
    height = h;
    return true;
}

bool parse_png_dimensions(const uint8_t* data, size_t len, int& width, int& height) {
    static const uint8_t kSig[8] = {0x89, 0x50, 0x4E, 0x47, 0x0D, 0x0A, 0x1A, 0x0A};
    if (len < 8 + 8 + 13 || std::memcmp(data, kSig, 8) != 0) return false;
    if (be32(data + 8) < 13 || std::memcmp(data + 12, "IHDR", 4) != 0) return false;
    const uint32_t w = be32(data + 16);
    const uint32_t h = be32(data + 20);
    if (w == 0 || h == 0 || w > 65535 || h > 65535) return false;
    width = static_cast<int>(w);
    height = static_cast<int>(h);
    return true;
}

bool parse_jpeg_dimensions(const uint8_t* data, size_t len, int& width, int& height) {
    if (len < 4 || data[0] != 0xFF || data[1] != 0xD8 || data[2] != 0xFF) return false;
    size_t i = 2;
    while (i + 4 <= len) {
        if (data[i] != 0xFF) return false;
        const uint8_t marker = data[i + 1];
        if (marker == 0xD9) return false;  // EOI before any frame header
        if (marker == 0x01 || (marker >= 0xD0 && marker <= 0xD8)) {
            i += 2;  // standalone markers carry no length
            continue;
        }
        const uint16_t seg_len = be16(data + i + 2);
        if (seg_len < 2 || i + 2 + seg_len > len) return false;
        // SOF0/SOF2 are the baseline/progressive frame headers; SOF4/SOF8/SOF12
        // are not frames and must not be read as one.
        if (marker == 0xC0 || marker == 0xC2) {
            if (seg_len < 7) return false;
            const uint32_t h = be16(data + i + 5);
            const uint32_t w = be16(data + i + 7);
            if (w == 0 || h == 0 || w > 65535 || h > 65535) return false;
            width = static_cast<int>(w);
            height = static_cast<int>(h);
            return true;
        }
        i += 2 + seg_len;
    }
    return false;
}

bool parse_image_dimensions(const std::vector<uint8_t>& bytes, std::string& mime_type,
                            int& width, int& height) {
    if (bytes.size() >= 8 && parse_png_dimensions(bytes.data(), bytes.size(), width, height)) {
        mime_type = "image/png";
        return true;
    }
    if (bytes.size() >= 4 && parse_jpeg_dimensions(bytes.data(), bytes.size(), width, height)) {
        mime_type = "image/jpeg";
        return true;
    }
    return false;
}

int texture_budget_cap(const std::string& role) {
    const std::string r = lower_ascii(role);
    if (r == "hero") return 2048;
    if (r == "normal" || r == "modular") return 1024;
    if (r == "small") return 512;
    return -1;
}

std::vector<uint8_t> make_checker_png(int size, Vec3 a, Vec3 b, int cells,
                                      std::string& err, float alpha_a,
                                      float alpha_b) {
    if (size < 1 || size > 4096) {
        err = "texture size must be 1..4096, got " + std::to_string(size);
        return {};
    }
    if (cells < 1 || cells > size) {
        err = "checker cells must be 1..size, got " + std::to_string(cells);
        return {};
    }
    std::vector<uint8_t> rgba(static_cast<size_t>(size) * size * 4);
    const int cell = std::max(1, size / cells);
    for (int y = 0; y < size; ++y) {
        for (int x = 0; x < size; ++x) {
            const bool even = ((x / cell) + (y / cell)) % 2 == 0;
            const Vec3 c = even ? a : b;
            const size_t o = (static_cast<size_t>(y) * size + x) * 4;
            rgba[o] = to_byte(c.x);
            rgba[o + 1] = to_byte(c.y);
            rgba[o + 2] = to_byte(c.z);
            rgba[o + 3] = to_byte(even ? alpha_a : alpha_b);
        }
    }
    std::vector<uint8_t> out;
    if (!encode_png_rgba(size, size, rgba, out, err)) return {};
    return out;
}

std::vector<uint8_t> make_gradient_png(int size, Vec3 a, Vec3 b,
                                       std::string& err, float alpha_a,
                                       float alpha_b) {
    if (size < 1 || size > 4096) {
        err = "texture size must be 1..4096, got " + std::to_string(size);
        return {};
    }
    std::vector<uint8_t> rgba(static_cast<size_t>(size) * size * 4);
    for (int y = 0; y < size; ++y) {
        for (int x = 0; x < size; ++x) {
            const float t = size > 1 ? float(x) / float(size - 1) : 0.0f;
            const size_t o = (static_cast<size_t>(y) * size + x) * 4;
            rgba[o] = to_byte(a.x + (b.x - a.x) * t);
            rgba[o + 1] = to_byte(a.y + (b.y - a.y) * t);
            rgba[o + 2] = to_byte(a.z + (b.z - a.z) * t);
            rgba[o + 3] = to_byte(alpha_a + (alpha_b - alpha_a) * t);
        }
    }
    std::vector<uint8_t> out;
    if (!encode_png_rgba(size, size, rgba, out, err)) return {};
    return out;
}

namespace {

/// 2D lattice hash in [-1, 1], no table: the same (x, y, seed) always gives
/// the same value, which is what makes a noise texture deterministic and
/// replayable. The constants are the usual 32-bit integer-hash mixers.
float hash2(int x, int y, int seed) {
    uint32_t h = static_cast<uint32_t>(x) * 374761393u;
    h ^= static_cast<uint32_t>(y) * 668265263u;
    h ^= static_cast<uint32_t>(seed) * 1274126177u;
    h = (h ^ (h >> 13)) * 1274126177u;
    h ^= h >> 16;
    return static_cast<float>(h & 0x00ffffffu) / static_cast<float>(0x00ffffffu) * 2.0f -
           1.0f;
}

float smoothstep01(float t) { return t * t * (3.0f - 2.0f * t); }

/// Value noise in [-1, 1] at one octave: smoothstep interpolation of the
/// four lattice corners, so the field is continuous across cell boundaries.
float value_noise_2d(float x, float y, int seed) {
    const int xi = static_cast<int>(std::floor(x));
    const int yi = static_cast<int>(std::floor(y));
    const float xf = x - static_cast<float>(xi);
    const float yf = y - static_cast<float>(yi);
    const float u = smoothstep01(xf), v = smoothstep01(yf);
    const float n00 = hash2(xi, yi, seed);
    const float n10 = hash2(xi + 1, yi, seed);
    const float n01 = hash2(xi, yi + 1, seed);
    const float n11 = hash2(xi + 1, yi + 1, seed);
    return (n00 * (1.0f - u) + n10 * u) * (1.0f - v) +
           (n01 * (1.0f - u) + n11 * u) * v;
}

}  // namespace

std::vector<uint8_t> make_noise_png(int size, Vec3 a, Vec3 b, int seed, int octaves,
                                    float frequency, const std::string& mode,
                                    std::string& err) {
    if (size < 1 || size > 4096) {
        err = "texture size must be 1..4096, got " + std::to_string(size);
        return {};
    }
    if (octaves < 1 || octaves > 8) {
        err = "noise octaves must be 1..8, got " + std::to_string(octaves);
        return {};
    }
    if (!(frequency > 0.0f)) {
        err = "noise frequency must be positive, got " + std::to_string(frequency);
        return {};
    }
    if (mode != "fbm" && mode != "billow" && mode != "ridged") {
        err = "unknown noise mode '" + mode + "'; known: fbm, billow, ridged";
        return {};
    }
    std::vector<uint8_t> rgba(static_cast<size_t>(size) * size * 4);
    for (int y = 0; y < size; ++y) {
        for (int x = 0; x < size; ++x) {
            // Sample at texel centres so the field tiles the [0, frequency]
            // square exactly once per `frequency` repeats.
            const float px = (static_cast<float>(x) + 0.5f) / static_cast<float>(size) *
                             frequency;
            const float py = (static_cast<float>(y) + 0.5f) / static_cast<float>(size) *
                             frequency;
            float acc = 0.0f, norm = 0.0f, amp = 1.0f, freq = 1.0f;
            for (int o = 0; o < octaves; ++o) {
                const float n = value_noise_2d(px * freq, py * freq, seed + o * 977);
                if (mode == "fbm") {
                    acc += amp * n;
                } else if (mode == "billow") {
                    acc += amp * (1.0f - std::abs(n));
                } else {  // ridged: sharp crests, flat valleys
                    const float r = 1.0f - std::abs(n);
                    acc += amp * r * r;
                }
                norm += amp;
                amp *= 0.5f;
                freq *= 2.0f;
            }
            float t = 0.0f;
            if (mode == "fbm") {
                // fbm sums signed noise: normalise to [0, 1].
                t = norm > 0.0f ? (acc / norm + 1.0f) * 0.5f : 0.5f;
            } else {
                // billow and ridged already sum non-negative terms.
                t = norm > 0.0f ? acc / norm : 0.0f;
            }
            t = std::max(0.0f, std::min(1.0f, t));
            const size_t o = (static_cast<size_t>(y) * size + x) * 4;
            rgba[o] = to_byte(a.x + (b.x - a.x) * t);
            rgba[o + 1] = to_byte(a.y + (b.y - a.y) * t);
            rgba[o + 2] = to_byte(a.z + (b.z - a.z) * t);
            rgba[o + 3] = 255;
        }
    }
    std::vector<uint8_t> out;
    if (!encode_png_rgba(size, size, rgba, out, err)) return {};
    return out;
}

std::string texture_slot_canonical(const std::string& slot) {
    std::string s = lower_ascii(slot);
    s.erase(std::remove(s.begin(), s.end(), '_'), s.end());
    s.erase(std::remove(s.begin(), s.end(), '-'), s.end());
    if (s == "basecolor" || s == "base" || s == "diffuse" || s == "albedo" ||
        s == "mapkd" || s == "color")
        return "base_color";
    if (s == "metallicroughness" || s == "metallic" || s == "roughness" || s == "mr" ||
        s == "orm")
        return "metallic_roughness";
    if (s == "normal" || s == "bump" || s == "mapbump") return "normal";
    if (s == "occlusion" || s == "ao" || s == "mapao") return "occlusion";
    if (s == "emissive" || s == "emission" || s == "mapke") return "emissive";
    return {};
}

bool set_material_texture_slot(Material& mat, const std::string& slot, int tex_index,
                               int texcoord) {
    if (tex_index < 0) return false;
    const std::string c = texture_slot_canonical(slot);
    if (c.empty()) return false;
    if (c == "base_color") mat.tex_base_color = tex_index;
    else if (c == "metallic_roughness") mat.tex_metallic_roughness = tex_index;
    else if (c == "normal") mat.tex_normal = tex_index;
    else if (c == "occlusion") mat.tex_occlusion = tex_index;
    else if (c == "emissive") mat.tex_emissive = tex_index;
    mat.texcoord = texcoord;
    return true;
}

int material_texture_slot(const Material& mat, const std::string& slot) {
    const std::string c = texture_slot_canonical(slot);
    if (c == "base_color") return mat.tex_base_color;
    if (c == "metallic_roughness") return mat.tex_metallic_roughness;
    if (c == "normal") return mat.tex_normal;
    if (c == "occlusion") return mat.tex_occlusion;
    if (c == "emissive") return mat.tex_emissive;
    return -1;
}

int clear_material_texture_slot(Material& mat, const std::string& slot) {
    const std::string c = texture_slot_canonical(slot);
    int* field = nullptr;
    if (c == "base_color") field = &mat.tex_base_color;
    else if (c == "metallic_roughness") field = &mat.tex_metallic_roughness;
    else if (c == "normal") field = &mat.tex_normal;
    else if (c == "occlusion") field = &mat.tex_occlusion;
    else if (c == "emissive") field = &mat.tex_emissive;
    if (field == nullptr) return -1;
    const int was = *field;
    *field = -1;
    return was;
}

bool measure_normal_strength(const std::vector<uint8_t>& png_bytes, double scale,
                             NormalStrength& out, std::string& err) {
    int w = 0, h = 0;
    std::vector<uint8_t> rgba;
    if (!decode_png_rgba(png_bytes, w, h, rgba, err)) return false;
    std::vector<double> degs;
    degs.reserve(rgba.size() / 4);
    double sum_deg = 0.0, max_deg = 0.0;
    const size_t count = rgba.size() / 4;
    for (size_t i = 0; i < count; ++i) {
        // glTF normalTexture.scale multiplies the tangent-space XY.
        const double nx = (2.0 * rgba[i * 4] / 255.0 - 1.0) * scale;
        const double ny = (2.0 * rgba[i * 4 + 1] / 255.0 - 1.0) * scale;
        const double nz = 2.0 * rgba[i * 4 + 2] / 255.0 - 1.0;
        const double len = std::sqrt(nx * nx + ny * ny + nz * nz);
        if (len < 1e-9) continue;
        double cosang = nz / len;
        cosang = cosang < 0.0 ? 0.0 : (cosang > 1.0 ? 1.0 : cosang);
        const double deg = std::acos(cosang) * 180.0 / 3.141592653589793;
        degs.push_back(deg);
        sum_deg += deg;
        max_deg = std::max(max_deg, deg);
    }
    if (degs.empty()) {
        err = "normal map has no readable texels";
        return false;
    }
    std::sort(degs.begin(), degs.end());
    out.mean_deg = sum_deg / static_cast<double>(degs.size());
    out.p95_deg = degs[static_cast<size_t>(0.95 * (degs.size() - 1))];
    out.max_deg = max_deg;
    out.texels = degs.size();
    return true;
}

namespace {

void mesh_bounds(const Mesh& m, Vec3& lo, Vec3& hi) {
    lo = {1e9f, 1e9f, 1e9f};
    hi = {-1e9f, -1e9f, -1e9f};
    for (const Vec3& p : m.positions) {
        lo.x = std::min(lo.x, p.x);
        lo.y = std::min(lo.y, p.y);
        lo.z = std::min(lo.z, p.z);
        hi.x = std::max(hi.x, p.x);
        hi.y = std::max(hi.y, p.y);
        hi.z = std::max(hi.z, p.z);
    }
}

float axis_val(Vec3 v, int axis) { return axis == 0 ? v.x : axis == 1 ? v.y : v.z; }

/// UVs for one corner, given the face normal and the position: box picks the
/// dominant normal axis and projects on the other two, normalised across the
/// mesh bounds on that plane so the texture repeats once per `scale`.
Vec2 box_uv(Vec3 p, Vec3 n, Vec3 lo, Vec3 hi, float scale) {
    const float ax = std::fabs(n.x), ay = std::fabs(n.y), az = std::fabs(n.z);
    float u = 0, v = 0;
    if (ax >= ay && ax >= az) {  // face points along x: project on z,y
        const float sz = std::max(hi.z - lo.z, 1e-6f), sy = std::max(hi.y - lo.y, 1e-6f);
        u = (p.z - lo.z) / sz;
        v = (p.y - lo.y) / sy;
    } else if (ay >= ax && ay >= az) {  // face points along y: project on x,z
        const float sx = std::max(hi.x - lo.x, 1e-6f), sz = std::max(hi.z - lo.z, 1e-6f);
        u = (p.x - lo.x) / sx;
        v = (p.z - lo.z) / sz;
    } else {  // face points along z: project on x,y
        const float sx = std::max(hi.x - lo.x, 1e-6f), sy = std::max(hi.y - lo.y, 1e-6f);
        u = (p.x - lo.x) / sx;
        v = (p.y - lo.y) / sy;
    }
    return {u * scale, v * scale};
}

}  // namespace

bool apply_uv_box(Mesh& m, float scale) {
    if (m.positions.empty() || m.faces.empty()) return false;
    if (!(scale > 0.0f) || !std::isfinite(scale)) return false;
    Vec3 lo, hi;
    mesh_bounds(m, lo, hi);
    const std::vector<Vec3> smooth_n = m.smooth ? vertex_normals(m) : std::vector<Vec3>{};
    m.corner_attr.clear();
    for (size_t fi = 0; fi < m.faces.size(); ++fi) {
        const Face& f = m.faces[fi];
        if (f.v.size() < 3) continue;
        const Vec3 fn = face_normal(m, static_cast<int>(fi));
        for (size_t k = 1; k + 1 < f.v.size(); ++k) {
            const uint32_t tri[3] = {f.v[0], f.v[k], f.v[k + 1]};
            for (uint32_t vi : tri) {
                if (vi >= m.positions.size()) return false;
                CornerAttr ca;
                ca.n = m.smooth && vi < smooth_n.size() ? smooth_n[vi] : fn;
                ca.uv = box_uv(m.positions[vi], fn, lo, hi, scale);
                ca.has_uv = true;
                m.corner_attr.push_back(ca);
            }
        }
    }
    if (m.corner_attr.empty()) return false;
    mesh_sync_render(m);
    return m.has_uv;
}

bool apply_uv_planar(Mesh& m, const std::string& axis, float scale) {
    if (m.positions.empty() || m.faces.empty()) return false;
    if (!(scale > 0.0f) || !std::isfinite(scale)) return false;
    const std::string a = lower_ascii(axis);
    int ax = -1;  // projection axis: the UVs are the other two coordinates
    int u_axis = 0, v_axis = 1;
    if (a == "x") {
        ax = 0;
        u_axis = 2;
        v_axis = 1;
    } else if (a == "y") {
        ax = 1;
        u_axis = 0;
        v_axis = 2;
    } else if (a == "z") {
        ax = 2;
        u_axis = 0;
        v_axis = 1;
    } else {
        return false;
    }
    Vec3 lo, hi;
    mesh_bounds(m, lo, hi);
    const float u_span = std::max(axis_val(hi, u_axis) - axis_val(lo, u_axis), 1e-6f);
    const float v_span = std::max(axis_val(hi, v_axis) - axis_val(lo, v_axis), 1e-6f);
    const std::vector<Vec3> smooth_n = m.smooth ? vertex_normals(m) : std::vector<Vec3>{};
    m.corner_attr.clear();
    for (size_t fi = 0; fi < m.faces.size(); ++fi) {
        const Face& f = m.faces[fi];
        if (f.v.size() < 3) continue;
        const Vec3 fn = face_normal(m, static_cast<int>(fi));
        (void)ax;
        for (size_t k = 1; k + 1 < f.v.size(); ++k) {
            const uint32_t tri[3] = {f.v[0], f.v[k], f.v[k + 1]};
            for (uint32_t vi : tri) {
                if (vi >= m.positions.size()) return false;
                CornerAttr ca;
                ca.n = m.smooth && vi < smooth_n.size() ? smooth_n[vi] : fn;
                const Vec3 p = m.positions[vi];
                ca.uv = {(axis_val(p, u_axis) - axis_val(lo, u_axis)) / u_span * scale,
                         (axis_val(p, v_axis) - axis_val(lo, v_axis)) / v_span * scale};
                ca.has_uv = true;
                m.corner_attr.push_back(ca);
            }
        }
    }
    if (m.corner_attr.empty()) return false;
    mesh_sync_render(m);
    return m.has_uv;
}

}  // namespace kiln
