#include "texture.hpp"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstring>

#include <stb_image_write.h>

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

bool encode_rgba_png(int size, const std::vector<uint8_t>& rgba, std::vector<uint8_t>& out,
                     std::string& err) {
    out.clear();
    stbi_write_png_to_func(
        [](void* ctx, void* data, int n) {
            auto* sink = static_cast<std::vector<uint8_t>*>(ctx);
            const auto* p = static_cast<const uint8_t*>(data);
            sink->insert(sink->end(), p, p + n);
        },
        &out, size, size, 4, rgba.data(), size * 4);
    if (out.empty()) {
        err = "png encode failed";
        return false;
    }
    return true;
}

}  // namespace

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
                                      std::string& err) {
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
            rgba[o + 3] = 255;
        }
    }
    std::vector<uint8_t> out;
    if (!encode_rgba_png(size, rgba, out, err)) return {};
    return out;
}

std::vector<uint8_t> make_gradient_png(int size, Vec3 a, Vec3 b, std::string& err) {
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
            rgba[o + 3] = 255;
        }
    }
    std::vector<uint8_t> out;
    if (!encode_rgba_png(size, rgba, out, err)) return {};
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
