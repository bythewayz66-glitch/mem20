#include "materialdomain.hpp"

#include "scene.hpp"
#include "texture.hpp"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <map>
#include <set>
#include <utility>
#include <vector>

namespace kiln {
namespace {

using nlohmann::json;

MaterialDomainResult fail(const std::string& msg) {
    MaterialDomainResult r;
    r.ok = false;
    r.message = msg;
    return r;
}

std::string str_param(const json& op, const char* key, const std::string& dflt = "") {
    auto it = op.find(key);
    if (it != op.end() && it->is_string()) return it->get<std::string>();
    return dflt;
}

double num_param(const json& op, const char* key, double dflt) {
    auto it = op.find(key);
    if (it != op.end() && it->is_number()) return it->get<double>();
    return dflt;
}

bool bool_param(const json& op, const char* key, bool dflt) {
    auto it = op.find(key);
    if (it != op.end() && it->is_boolean()) return it->get<bool>();
    return dflt;
}

int find_material(const Scene& s, const std::string& name) {
    for (size_t i = 0; i < s.materials.size(); ++i)
        if (s.materials[i].name == name) return int(i);
    return -1;
}

int find_texture(const Scene& s, const std::string& name) {
    for (size_t i = 0; i < s.textures.size(); ++i)
        if (s.textures[i].name == name) return int(i);
    return -1;
}

const char* kSlots[5] = {"base_color", "metallic_roughness", "normal", "occlusion", "emissive"};

int slot_index(const Material& m, int slot) {
    switch (slot) {
        case 0: return m.tex_base_color;
        case 1: return m.tex_metallic_roughness;
        case 2: return m.tex_normal;
        case 3: return m.tex_occlusion;
        default: return m.tex_emissive;
    }
}

void set_slot_index(Material& m, int slot, int v) {
    switch (slot) {
        case 0: m.tex_base_color = v; break;
        case 1: m.tex_metallic_roughness = v; break;
        case 2: m.tex_normal = v; break;
        case 3: m.tex_occlusion = v; break;
        default: m.tex_emissive = v; break;
    }
}

uint64_t fnv_bytes(const uint8_t* data, size_t len) {
    uint64_t h = 1469598103934665603ull;
    for (size_t i = 0; i < len; ++i) {
        h ^= data[i];
        h *= 1099511628211ull;
    }
    return h;
}

std::string hex64(uint64_t v) {
    const char* digits = "0123456789abcdef";
    std::string out;
    for (int i = 15; i >= 0; --i) out += digits[(v >> (i * 4)) & 0xf];
    return out;
}

// Parameter fingerprint: every scalar/colour/slot that defines how the
// material renders, quantized to 1e-6 so float noise does not split
// true duplicates. Name excluded on purpose.
std::string material_fingerprint(const Material& m) {
    std::string key;
    auto add = [&](double v) {
        key += std::to_string(std::llround(v * 1e6));
        key += ';';
    };
    add(m.albedo.x); add(m.albedo.y); add(m.albedo.z);
    add(m.albedo_space == ColorSpace::SRGB ? 0 : 1);
    add(m.roughness); add(m.metallic); add(m.emission);
    add(m.sss); add(m.sss_scale);
    add(m.opacity); add(int(m.alpha_mode)); add(m.alpha_cutoff);
    add(m.double_sided ? 1 : 0); add(m.normal_scale); add(m.occlusion_strength);
    add(m.transmission); add(m.thickness);
    add(m.attenuation_color.x); add(m.attenuation_color.y); add(m.attenuation_color.z);
    add(m.attenuation_distance); add(m.ior); add(m.specular_factor);
    add(m.specular_color.x); add(m.specular_color.y); add(m.specular_color.z);
    for (int slot = 0; slot < 5; ++slot) add(slot_index(m, slot));
    add(m.texcoord);
    return hex64(fnv_bytes(reinterpret_cast<const uint8_t*>(key.data()), key.size()));
}

std::vector<std::string> material_issues(const Scene& s, const Material& m) {
    std::vector<std::string> issues;
    auto range = [&](const char* field, double v, double lo, double hi) {
        if (!std::isfinite(v) || v < lo || v > hi)
            issues.push_back(std::string(field) + "_out_of_range");
    };
    range("albedo_r", m.albedo.x, 0, 1);
    range("albedo_g", m.albedo.y, 0, 1);
    range("albedo_b", m.albedo.z, 0, 1);
    range("roughness", m.roughness, 0, 1);
    range("metallic", m.metallic, 0, 1);
    range("opacity", m.opacity, 0, 1);
    range("transmission", m.transmission, 0, 1);
    range("sss", m.sss, 0, 1);
    if (m.emission < 0 || !std::isfinite(m.emission)) issues.push_back("emission_negative");
    if (m.ior < 1.0f || !std::isfinite(m.ior)) issues.push_back("ior_below_one");
    if (m.alpha_mode == Material::AlphaMode::Mask &&
        (m.alpha_cutoff <= 0 || m.alpha_cutoff >= 1))
        issues.push_back("alpha_cutoff_outside_open_unit");
    if (m.metallic > 0.5f && m.transmission > 0.5f)
        issues.push_back("metallic_transmission_conflict");
    for (int slot = 0; slot < 5; ++slot) {
        int idx = slot_index(m, slot);
        if (idx >= int(s.textures.size()))
            issues.push_back(std::string("dangling_texture_slot:") + kSlots[slot]);
    }
    return issues;
}

int material_users(const Scene& s, int mat) {
    int users = 0;
    for (const Node& n : s.nodes)
        if (n.material == mat) ++users;
    return users;
}

std::vector<std::string> texture_users(const Scene& s, int tex) {
    std::vector<std::string> users;
    for (const Material& m : s.materials)
        for (int slot = 0; slot < 5; ++slot)
            if (slot_index(m, slot) == tex)
                users.push_back(m.name + ":" + kSlots[slot]);
    if (s.env.tex == tex) users.push_back("environment");
    return users;
}

bool decode_texture(const Texture& t, int& w, int& h, std::vector<uint8_t>& rgba,
                    std::string& err) {
    if (t.mime_type != "image/png") {
        err = "mime " + t.mime_type + " has no decoder in kiln (PNG only)";
        return false;
    }
    return decode_png_rgba(t.bytes, w, h, rgba, err);
}

double srgb_to_linear(double c) {
    c = std::clamp(c, 0.0, 1.0);
    return c <= 0.04045 ? c / 12.92 : std::pow((c + 0.055) / 1.055, 2.4);
}

json vec3_json(Vec3 v) { return json::array({v.x, v.y, v.z}); }

json material_summary(const Scene& s, int i) {
    const Material& m = s.materials[size_t(i)];
    json slots = json::object();
    for (int slot = 0; slot < 5; ++slot) {
        int idx = slot_index(m, slot);
        slots[kSlots[slot]] =
            (idx >= 0 && idx < int(s.textures.size()))
                ? json(s.textures[size_t(idx)].name)
                : (idx < 0 ? json(nullptr) : json("dangling:" + std::to_string(idx)));
    }
    json issues = json::array();
    for (const std::string& x : material_issues(s, m)) issues.push_back(x);
    return {{"name", m.name},
            {"index", i},
            {"users", material_users(s, i)},
            {"albedo", vec3_json(m.albedo)},
            {"albedo_space", m.albedo_space == ColorSpace::SRGB ? "srgb" : "linear"},
            {"roughness", m.roughness},
            {"metallic", m.metallic},
            {"emission", m.emission},
            {"opacity", m.opacity},
            {"transmission", m.transmission},
            {"slots", slots},
            {"fingerprint", material_fingerprint(m)},
            {"issues", issues}};
}

}  // namespace

MaterialDomainResult material_census_report_op(const Scene& s, const json& op) {
    (void)op;
    MaterialDomainResult r;
    json mats = json::array();
    std::map<std::string, std::vector<std::string>> by_fp;
    std::map<std::string, int> name_count;
    json unreferenced = json::array();
    int with_issues = 0;
    for (size_t i = 0; i < s.materials.size(); ++i) {
        mats.push_back(material_summary(s, int(i)));
        by_fp[material_fingerprint(s.materials[i])].push_back(s.materials[i].name);
        name_count[s.materials[i].name]++;
        if (material_users(s, int(i)) == 0) unreferenced.push_back(s.materials[i].name);
        if (!material_issues(s, s.materials[i]).empty()) ++with_issues;
    }
    json dup_params = json::array();
    for (const auto& [fp, names] : by_fp)
        if (names.size() > 1) dup_params.push_back({{"fingerprint", fp}, {"materials", names}});
    json dup_names = json::array();
    for (const auto& [name, count] : name_count)
        if (count > 1) dup_names.push_back(name);
    r.data = {{"materials", mats},
              {"material_count", int(s.materials.size())},
              {"unreferenced", unreferenced},
              {"duplicate_parameters", dup_params},
              {"duplicate_names", dup_names},
              {"materials_with_issues", with_issues},
              {"model", "users counted over node material indices; duplicate = "
                        "identical parameter fingerprint (name excluded)"}};
    r.message = "material census: " + std::to_string(s.materials.size()) + " materials, " +
                std::to_string(with_issues) + " with issues";
    return r;
}

MaterialDomainResult material_compare_report_op(const Scene& s, const json& op) {
    std::string a_name = str_param(op, "a", str_param(op, "material"));
    std::string b_name = str_param(op, "b", str_param(op, "other"));
    int ai = find_material(s, a_name);
    int bi = find_material(s, b_name);
    if (ai < 0) return fail("material_compare_report: no material named '" + a_name + "'");
    if (bi < 0) return fail("material_compare_report: no material named '" + b_name + "'");
    const Material& a = s.materials[size_t(ai)];
    const Material& b = s.materials[size_t(bi)];
    json diffs = json::array();
    double dist2 = 0;
    auto field = [&](const char* name, double va, double vb) {
        if (std::abs(va - vb) > 1e-9) {
            diffs.push_back({{"field", name}, {"a", va}, {"b", vb}, {"delta", vb - va}});
            dist2 += (vb - va) * (vb - va);
        }
    };
    field("albedo_r", a.albedo.x, b.albedo.x);
    field("albedo_g", a.albedo.y, b.albedo.y);
    field("albedo_b", a.albedo.z, b.albedo.z);
    field("roughness", a.roughness, b.roughness);
    field("metallic", a.metallic, b.metallic);
    field("emission", a.emission, b.emission);
    field("opacity", a.opacity, b.opacity);
    field("transmission", a.transmission, b.transmission);
    field("sss", a.sss, b.sss);
    field("ior", a.ior, b.ior);
    field("normal_scale", a.normal_scale, b.normal_scale);
    field("occlusion_strength", a.occlusion_strength, b.occlusion_strength);
    field("specular_factor", a.specular_factor, b.specular_factor);
    json slot_diffs = json::array();
    for (int slot = 0; slot < 5; ++slot)
        if (slot_index(a, slot) != slot_index(b, slot))
            slot_diffs.push_back(kSlots[slot]);
    MaterialDomainResult r;
    r.data = {{"a", a.name},
              {"b", b.name},
              {"identical_parameters", material_fingerprint(a) == material_fingerprint(b)},
              {"field_differences", diffs},
              {"slot_differences", slot_diffs},
              {"parameter_distance", std::sqrt(dist2)},
              {"model", "euclidean distance over the compared scalar fields, "
                        "unweighted, stated"}};
    r.message = "material compare " + a.name + " vs " + b.name + ": " +
                std::to_string(diffs.size()) + " field differences";
    return r;
}

MaterialDomainResult texture_census_report_op(const Scene& s, const json& op) {
    (void)op;
    MaterialDomainResult r;
    json texs = json::array();
    std::map<std::string, std::vector<std::string>> by_hash;
    json unreferenced = json::array();
    long long total_bytes = 0;
    int undecodable = 0;
    for (size_t i = 0; i < s.textures.size(); ++i) {
        const Texture& t = s.textures[i];
        total_bytes += (long long)t.bytes.size();
        std::string hash = hex64(fnv_bytes(t.bytes.data(), t.bytes.size()));
        by_hash[hash].push_back(t.name);
        std::vector<std::string> users = texture_users(s, int(i));
        if (users.empty()) unreferenced.push_back(t.name);
        int w = t.width, h = t.height;
        std::string mime = t.mime_type;
        bool dims_ok = parse_image_dimensions(t.bytes, mime, w, h);
        int dw = 0, dh = 0;
        std::vector<uint8_t> rgba;
        std::string err;
        bool decodable = decode_texture(t, dw, dh, rgba, err);
        if (!decodable) ++undecodable;
        auto is_pot = [](int v) { return v > 0 && (v & (v - 1)) == 0; };
        texs.push_back({{"name", t.name},
                        {"index", int(i)},
                        {"mime_type", t.mime_type},
                        {"bytes", int(t.bytes.size())},
                        {"width", dims_ok ? w : t.width},
                        {"height", dims_ok ? h : t.height},
                        {"dimensions_from_header", dims_ok},
                        {"power_of_two", is_pot(w) && is_pot(h)},
                        {"decodable_png", decodable},
                        {"decode_note", decodable ? "" : err},
                        {"hash", hash},
                        {"users", users},
                        {"source", t.source}});
    }
    json dup = json::array();
    for (const auto& [hash, names] : by_hash)
        if (names.size() > 1) dup.push_back({{"hash", hash}, {"textures", names}});
    r.data = {{"textures", texs},
              {"texture_count", int(s.textures.size())},
              {"total_bytes", total_bytes},
              {"unreferenced", unreferenced},
              {"duplicate_bytes", dup},
              {"undecodable", undecodable},
              {"model", "duplicate = identical encoded bytes (FNV-1a hash); "
                        "decodable means the real PNG decoder reads it"}};
    r.message = "texture census: " + std::to_string(s.textures.size()) + " textures, " +
                std::to_string(total_bytes) + " bytes";
    return r;
}

namespace {

bool load_named_texture(const Scene& s, const json& op, const char* op_name,
                        const Texture*& tex, int& w, int& h,
                        std::vector<uint8_t>& rgba, MaterialDomainResult& err_out) {
    std::string name = str_param(op, "texture");
    int idx = find_texture(s, name);
    if (idx < 0) {
        err_out = fail(std::string(op_name) + ": no texture named '" + name + "'");
        return false;
    }
    tex = &s.textures[size_t(idx)];
    std::string err;
    if (!decode_texture(*tex, w, h, rgba, err)) {
        err_out = fail(std::string(op_name) + ": texture '" + name +
                       "' cannot be measured: " + err);
        return false;
    }
    return true;
}

}  // namespace

MaterialDomainResult texture_sample_report_op(const Scene& s, const json& op) {
    const Texture* tex = nullptr;
    int w = 0, h = 0;
    std::vector<uint8_t> rgba;
    MaterialDomainResult err;
    if (!load_named_texture(s, op, "texture_sample_report", tex, w, h, rgba, err))
        return err;
    std::string mode = str_param(op, "mode", "wrap");
    if (mode != "wrap" && mode != "clamp")
        return fail("texture_sample_report: mode must be wrap or clamp, got '" + mode + "'");
    json points = op.value("points", json::array());
    if (!points.is_array() || points.empty())
        points = json::array({json::array({0.5, 0.5})});
    if (points.size() > 256)
        return fail("texture_sample_report: at most 256 points per call");
    auto wrap_coord = [&](double u, int size) {
        double x = u * size - 0.5;
        if (mode == "wrap") {
            x = std::fmod(x, double(size));
            if (x < 0) x += size;
        } else {
            x = std::clamp(x, 0.0, double(size - 1));
        }
        return x;
    };
    json samples = json::array();
    for (const json& p : points) {
        if (!p.is_array() || p.size() < 2 || !p[0].is_number() || !p[1].is_number())
            return fail("texture_sample_report: each point must be [u, v] numbers");
        double u = p[0].get<double>(), v = p[1].get<double>();
        double x = wrap_coord(u, w), y = wrap_coord(v, h);
        int x0 = int(std::floor(x)), y0 = int(std::floor(y));
        double fx = x - x0, fy = y - y0;
        auto texel = [&](int xx, int yy, int c) {
            if (mode == "wrap") {
                xx = ((xx % w) + w) % w;
                yy = ((yy % h) + h) % h;
            } else {
                xx = std::clamp(xx, 0, w - 1);
                yy = std::clamp(yy, 0, h - 1);
            }
            return rgba[(size_t(yy) * w + xx) * 4 + c] / 255.0;
        };
        json nearest = json::array(), bilinear = json::array();
        int nx = int(std::lround(x)), ny = int(std::lround(y));
        for (int c = 0; c < 4; ++c) {
            nearest.push_back(texel(nx, ny, c));
            double val = texel(x0, y0, c) * (1 - fx) * (1 - fy) +
                         texel(x0 + 1, y0, c) * fx * (1 - fy) +
                         texel(x0, y0 + 1, c) * (1 - fx) * fy +
                         texel(x0 + 1, y0 + 1, c) * fx * fy;
            bilinear.push_back(val);
        }
        samples.push_back({{"uv", json::array({u, v})},
                           {"nearest_rgba", nearest},
                           {"bilinear_rgba", bilinear}});
    }
    MaterialDomainResult r;
    r.data = {{"texture", tex->name},
              {"width", w},
              {"height", h},
              {"mode", mode},
              {"samples", samples},
              {"model", "decoded RGBA8; v=0 is the top row of the stored image; "
                        "bilinear on texel centres"}};
    r.message = "texture sample " + tex->name + ": " +
                std::to_string(samples.size()) + " points";
    return r;
}

MaterialDomainResult texture_histogram_report_op(const Scene& s, const json& op) {
    const Texture* tex = nullptr;
    int w = 0, h = 0;
    std::vector<uint8_t> rgba;
    MaterialDomainResult err;
    if (!load_named_texture(s, op, "texture_histogram_report", tex, w, h, rgba, err))
        return err;
    size_t n = size_t(w) * h;
    std::vector<double> lum;
    lum.reserve(n);
    double sum[4] = {0, 0, 0, 0};
    int mn[4] = {255, 255, 255, 255}, mx[4] = {0, 0, 0, 0};
    long long clipped_black = 0, clipped_white = 0, transparent = 0, opaque = 0;
    std::set<uint32_t> colors;
    for (size_t i = 0; i < n; ++i) {
        uint32_t packed = 0;
        for (int c = 0; c < 4; ++c) {
            int v = rgba[i * 4 + c];
            sum[c] += v;
            mn[c] = std::min(mn[c], v);
            mx[c] = std::max(mx[c], v);
            packed = (packed << 8) | uint32_t(v);
        }
        colors.insert(packed);
        double l = 0.2126 * rgba[i * 4] + 0.7152 * rgba[i * 4 + 1] +
                   0.0722 * rgba[i * 4 + 2];
        lum.push_back(l / 255.0);
        if (l <= 0.5) ++clipped_black;
        if (l >= 254.5) ++clipped_white;
        if (rgba[i * 4 + 3] == 0) ++transparent;
        if (rgba[i * 4 + 3] == 255) ++opaque;
    }
    std::sort(lum.begin(), lum.end());
    auto pct = [&](double q) {
        size_t idx = std::min(n - 1, size_t(q * double(n)));
        return lum[idx];
    };
    json channels = json::object();
    const char* names[4] = {"r", "g", "b", "a"};
    for (int c = 0; c < 4; ++c)
        channels[names[c]] = {{"mean", sum[c] / double(n) / 255.0},
                              {"min", mn[c] / 255.0},
                              {"max", mx[c] / 255.0}};
    MaterialDomainResult r;
    r.data = {{"texture", tex->name},
              {"width", w},
              {"height", h},
              {"texels", int(n)},
              {"channels", channels},
              {"luminance_p05", pct(0.05)},
              {"luminance_median", pct(0.5)},
              {"luminance_p95", pct(0.95)},
              {"clipped_black_fraction", double(clipped_black) / double(n)},
              {"clipped_white_fraction", double(clipped_white) / double(n)},
              {"transparent_fraction", double(transparent) / double(n)},
              {"opaque_fraction", double(opaque) / double(n)},
              {"unique_colors", int(colors.size())},
              {"model", "Rec.709 luma on stored sRGB bytes, stated"}};
    r.message = "texture histogram " + tex->name + ": median luminance " +
                std::to_string(pct(0.5));
    return r;
}

namespace {

struct SeamMeasure {
    double mean_abs = 0;   // 0..1 across RGBA
    double max_abs = 0;
};

SeamMeasure seam_measure(int w, int h, const std::vector<uint8_t>& rgba) {
    SeamMeasure out;
    double total = 0;
    long long count = 0;
    auto diff = [&](size_t a, size_t b) {
        for (int c = 0; c < 4; ++c) {
            double d = std::abs(int(rgba[a * 4 + c]) - int(rgba[b * 4 + c])) / 255.0;
            total += d;
            ++count;
            out.max_abs = std::max(out.max_abs, d);
        }
    };
    for (int y = 0; y < h; ++y) diff(size_t(y) * w, size_t(y) * w + (w - 1));
    for (int x = 0; x < w; ++x) diff(size_t(x), size_t(h - 1) * w + x);
    out.mean_abs = count ? total / double(count) : 0;
    return out;
}

}  // namespace

MaterialDomainResult texture_tileability_report_op(const Scene& s, const json& op) {
    const Texture* tex = nullptr;
    int w = 0, h = 0;
    std::vector<uint8_t> rgba;
    MaterialDomainResult err;
    if (!load_named_texture(s, op, "texture_tileability_report", tex, w, h, rgba, err))
        return err;
    double threshold = num_param(op, "threshold", 0.02);
    if (threshold < 0 || threshold > 1)
        return fail("texture_tileability_report: threshold must be in [0, 1]");
    SeamMeasure seam = seam_measure(w, h, rgba);
    MaterialDomainResult r;
    r.data = {{"texture", tex->name},
              {"width", w},
              {"height", h},
              {"seam_mean_abs_diff", seam.mean_abs},
              {"seam_max_abs_diff", seam.max_abs},
              {"threshold", threshold},
              {"tileable", seam.mean_abs <= threshold},
              {"model", "opposite edge texels compared directly (left vs right "
                        "column, top vs bottom row), RGBA mean absolute diff"}};
    r.message = "texture tileability " + tex->name + ": seam mean " +
                std::to_string(seam.mean_abs);
    return r;
}

MaterialDomainResult material_energy_report_op(const Scene& s, const json& op) {
    std::string name = str_param(op, "material");
    std::vector<int> targets;
    if (name.empty()) {
        for (size_t i = 0; i < s.materials.size(); ++i) targets.push_back(int(i));
    } else {
        int idx = find_material(s, name);
        if (idx < 0)
            return fail("material_energy_report: no material named '" + name + "'");
        targets.push_back(idx);
    }
    json rows = json::array();
    int implausible = 0;
    for (int i : targets) {
        const Material& m = s.materials[size_t(i)];
        double lin[3];
        for (int c = 0; c < 3; ++c) {
            double v = c == 0 ? m.albedo.x : c == 1 ? m.albedo.y : m.albedo.z;
            lin[c] = m.albedo_space == ColorSpace::SRGB ? srgb_to_linear(v)
                                                         : std::clamp(v, 0.0, 1.0);
        }
        double lum = 0.2126 * lin[0] + 0.7152 * lin[1] + 0.0722 * lin[2];
        double diffuse = lum * (1.0 - m.metallic) * (1.0 - m.transmission);
        double f0 = m.metallic > 0.5f
                        ? lum
                        : 0.04 * m.specular_factor *
                              (0.2126 * m.specular_color.x + 0.7152 * m.specular_color.y +
                               0.0722 * m.specular_color.z);
        double approx_total = diffuse + f0;
        json flags = json::array();
        if (approx_total > 1.0) flags.push_back("reflectance_above_one");
        if (lum > 0.95 && m.metallic < 0.5f) flags.push_back("near_white_dielectric");
        if (m.emission > 0 && lum < 0.01) flags.push_back("emission_from_black_albedo");
        if (!flags.empty()) ++implausible;
        rows.push_back({{"name", m.name},
                        {"linear_albedo_luminance", lum},
                        {"diffuse_reflectance", diffuse},
                        {"f0_luminance", f0},
                        {"approx_total_reflectance", approx_total},
                        {"emission", m.emission},
                        {"flags", flags}});
    }
    MaterialDomainResult r;
    r.data = {{"materials", rows},
              {"implausible", implausible},
              {"model", "stated approximation: linearized albedo luminance, "
                        "diffuse scaled by (1-metallic)(1-transmission), F0 = "
                        "albedo for metals else 0.04*specular_factor; not a "
                        "BRDF integral"}};
    r.message = "material energy: " + std::to_string(rows.size()) + " materials, " +
                std::to_string(implausible) + " flagged";
    return r;
}

MaterialDomainResult render_readiness_report_op(const Scene& s, const json& op) {
    (void)op;
    json issues = json::array();
    int mesh_nodes = 0, lights = 0, cameras = 0;
    for (const Node& n : s.nodes) {
        if (n.type == NodeType::Mesh) {
            ++mesh_nodes;
            if (n.mesh < 0 || n.mesh >= int(s.meshes.size()))
                issues.push_back("mesh_node_without_mesh:" + n.name);
            if (n.material < 0)
                issues.push_back("mesh_node_without_material:" + n.name);
            else if (n.material >= int(s.materials.size()))
                issues.push_back("mesh_node_dangling_material:" + n.name);
        } else if (n.type == NodeType::Light) {
            ++lights;
            if (n.light_intensity <= 0)
                issues.push_back("light_with_no_intensity:" + n.name);
        } else if (n.type == NodeType::Camera) {
            ++cameras;
        }
    }
    if (mesh_nodes > 0 && lights == 0 && !s.env.enabled)
        issues.push_back("no_lights_and_no_environment");
    if (cameras == 0) issues.push_back("no_camera");
    for (size_t i = 0; i < s.materials.size(); ++i)
        for (const std::string& x : material_issues(s, s.materials[i]))
            issues.push_back(s.materials[i].name + ":" + x);
    int undecodable = 0;
    for (size_t i = 0; i < s.textures.size(); ++i) {
        if (texture_users(s, int(i)).empty()) continue;
        int w = 0, h = 0;
        std::vector<uint8_t> rgba;
        std::string err;
        if (!decode_texture(s.textures[i], w, h, rgba, err)) {
            ++undecodable;
            issues.push_back("referenced_texture_undecodable:" + s.textures[i].name);
        }
    }
    if (s.env.enabled && s.env.mode == "texture" &&
        (s.env.tex < 0 || s.env.tex >= int(s.textures.size())))
        issues.push_back("environment_texture_dangling");
    MaterialDomainResult r;
    r.data = {{"ready", issues.empty()},
              {"issues", issues},
              {"mesh_nodes", mesh_nodes},
              {"lights", lights},
              {"cameras", cameras},
              {"materials", int(s.materials.size())},
              {"textures", int(s.textures.size())},
              {"referenced_undecodable_textures", undecodable},
              {"environment_enabled", s.env.enabled},
              {"model", "structural readiness only; does not render"}};
    r.message = issues.empty() ? "render readiness: ready"
                               : "render readiness: " + std::to_string(issues.size()) +
                                     " issues";
    return r;
}

namespace {

json domain_issues(const Scene& s) {
    json issues = json::array();
    std::map<std::string, std::vector<std::string>> by_fp;
    std::map<std::string, std::vector<std::string>> by_hash;
    for (size_t i = 0; i < s.materials.size(); ++i) {
        for (const std::string& x : material_issues(s, s.materials[i]))
            issues.push_back({{"kind", x}, {"material", s.materials[i].name}});
        by_fp[material_fingerprint(s.materials[i])].push_back(s.materials[i].name);
        if (material_users(s, int(i)) == 0)
            issues.push_back({{"kind", "unreferenced_material"},
                              {"material", s.materials[i].name}});
    }
    for (const auto& [fp, names] : by_fp)
        if (names.size() > 1)
            issues.push_back({{"kind", "duplicate_material_parameters"},
                              {"materials", names},
                              {"fingerprint", fp}});
    for (size_t i = 0; i < s.textures.size(); ++i) {
        by_hash[hex64(fnv_bytes(s.textures[i].bytes.data(), s.textures[i].bytes.size()))]
            .push_back(s.textures[i].name);
        if (texture_users(s, int(i)).empty())
            issues.push_back({{"kind", "unreferenced_texture"},
                              {"texture", s.textures[i].name}});
    }
    for (const auto& [hash, names] : by_hash)
        if (names.size() > 1)
            issues.push_back({{"kind", "duplicate_texture_bytes"},
                              {"textures", names},
                              {"hash", hash}});
    return issues;
}

}  // namespace

MaterialDomainResult material_domain_audit_op(const Scene& s, const json& op) {
    (void)op;
    json issues = domain_issues(s);
    MaterialDomainResult r;
    r.data = {{"healthy", issues.empty()},
              {"issue_count", int(issues.size())},
              {"issues", issues},
              {"materials", int(s.materials.size())},
              {"textures", int(s.textures.size())}};
    r.message = "material domain audit: " + std::to_string(issues.size()) + " issues";
    return r;
}

MaterialDomainResult material_transfer_op(Scene& s, const json& op) {
    std::string from = str_param(op, "from", str_param(op, "material"));
    std::string to = str_param(op, "to", str_param(op, "target"));
    int fi = find_material(s, from);
    if (fi < 0) return fail("material_transfer: no material named '" + from + "'");
    // Target is a material name, or a node whose material is replaced
    // in place (the node's material keeps its name and users).
    int ti = find_material(s, to);
    std::string target_kind = "material";
    if (ti < 0) {
        for (const Node& n : s.nodes) {
            if (n.name == to && n.material >= 0 &&
                n.material < int(s.materials.size())) {
                ti = n.material;
                target_kind = "node";
                break;
            }
        }
    }
    if (ti < 0)
        return fail("material_transfer: no material or material-bearing node named '" +
                    to + "'");
    if (ti == fi)
        return fail("material_transfer: source and target are the same material '" +
                    from + "'");
    Material before = s.materials[size_t(ti)];
    std::string keep_name = before.name;
    s.materials[size_t(ti)] = s.materials[size_t(fi)];
    s.materials[size_t(ti)].name = keep_name;
    MaterialDomainResult r;
    r.data = {{"from", from},
              {"to", to},
              {"target_kind", target_kind},
              {"target_material", keep_name},
              {"fingerprint_before", material_fingerprint(before)},
              {"fingerprint_after", material_fingerprint(s.materials[size_t(ti)])},
              {"users", material_users(s, ti)},
              {"model", "parameters and texture slots copied; target name and "
                        "users kept; no clipboard state"}};
    r.message = "material transfer " + from + " -> " + to;
    return r;
}

MaterialDomainResult material_variant_synthesize_op(Scene& s, const json& op) {
    std::string base = str_param(op, "material", str_param(op, "from"));
    std::string name = str_param(op, "name", str_param(op, "into"));
    int bi = find_material(s, base);
    if (bi < 0)
        return fail("material_variant_synthesize: no material named '" + base + "'");
    if (name.empty())
        return fail("material_variant_synthesize: name is required for the variant");
    if (find_material(s, name) >= 0 && !bool_param(op, "replace", false))
        return fail("material_variant_synthesize: material '" + name +
                    "' already exists (pass replace to overwrite)");
    Material v = s.materials[size_t(bi)];
    json applied = json::object();
    auto scale_field = [&](const char* key, float& field, double lo, double hi) {
        auto it = op.find(key);
        if (it == op.end() || !it->is_number()) return;
        double before = field;
        field = float(std::clamp(it->get<double>(), lo, hi));
        applied[key] = {{"before", before}, {"after", field}};
    };
    scale_field("roughness", v.roughness, 0, 1);
    scale_field("metallic", v.metallic, 0, 1);
    scale_field("emission", v.emission, 0, 1e6);
    scale_field("opacity", v.opacity, 0, 1);
    scale_field("transmission", v.transmission, 0, 1);
    scale_field("sss", v.sss, 0, 1);
    auto alb = op.find("albedo");
    if (alb != op.end() && alb->is_array() && alb->size() >= 3) {
        applied["albedo"] = {{"before", vec3_json(v.albedo)}};
        v.albedo = {float(std::clamp((*alb)[0].get<double>(), 0.0, 1.0)),
                    float(std::clamp((*alb)[1].get<double>(), 0.0, 1.0)),
                    float(std::clamp((*alb)[2].get<double>(), 0.0, 1.0))};
        applied["albedo"]["after"] = vec3_json(v.albedo);
    }
    auto tint = op.find("tint");
    if (tint != op.end() && tint->is_array() && tint->size() >= 3) {
        applied["tint"] = {{"before", vec3_json(v.albedo)}};
        v.albedo = {float(std::clamp(v.albedo.x * (*tint)[0].get<double>(), 0.0, 1.0)),
                    float(std::clamp(v.albedo.y * (*tint)[1].get<double>(), 0.0, 1.0)),
                    float(std::clamp(v.albedo.z * (*tint)[2].get<double>(), 0.0, 1.0))};
        applied["tint"]["after"] = vec3_json(v.albedo);
    }
    if (applied.empty())
        return fail("material_variant_synthesize: declare at least one of roughness, "
                    "metallic, emission, opacity, transmission, sss, albedo, tint");
    v.name = name;
    int existing = find_material(s, name);
    if (existing >= 0)
        s.materials[size_t(existing)] = v;
    else
        s.materials.push_back(v);
    MaterialDomainResult r;
    r.data = {{"base", base},
              {"variant", name},
              {"applied", applied},
              {"fingerprint_base", material_fingerprint(s.materials[size_t(bi)])},
              {"fingerprint_variant", material_fingerprint(v)},
              {"model", "declared fields set/clamped, everything else inherited "
                        "including texture slots"}};
    r.message = "material variant " + name + " synthesized from " + base;
    return r;
}

MaterialDomainResult texture_resize_solve_op(Scene& s, const json& op) {
    std::string name = str_param(op, "texture");
    int idx = find_texture(s, name);
    if (idx < 0) return fail("texture_resize_solve: no texture named '" + name + "'");
    int max_edge = int(num_param(op, "max_edge", 0));
    std::string role = str_param(op, "role");
    if (max_edge <= 0 && !role.empty()) {
        max_edge = texture_budget_cap(role);
        if (max_edge <= 0)
            return fail("texture_resize_solve: unknown budget role '" + role + "'");
    }
    if (max_edge <= 0)
        return fail("texture_resize_solve: declare max_edge or a budget role");
    Texture& t = s.textures[size_t(idx)];
    int w = 0, h = 0;
    std::vector<uint8_t> rgba;
    std::string err;
    if (!decode_texture(t, w, h, rgba, err))
        return fail("texture_resize_solve: texture '" + name +
                    "' cannot be resized: " + err);
    int longest = std::max(w, h);
    MaterialDomainResult r;
    if (longest <= max_edge) {
        r.data = {{"texture", name},
                  {"changed", false},
                  {"width", w},
                  {"height", h},
                  {"max_edge", max_edge},
                  {"model", "already within budget; bytes untouched"}};
        r.message = "texture resize " + name + ": already within " +
                    std::to_string(max_edge) + "px";
        return r;
    }
    double scale = double(max_edge) / double(longest);
    int nw = std::max(1, int(std::lround(w * scale)));
    int nh = std::max(1, int(std::lround(h * scale)));
    // Area-average resample: each output texel averages the source
    // rectangle it covers, weighted by overlap.
    std::vector<uint8_t> out(size_t(nw) * nh * 4);
    for (int oy = 0; oy < nh; ++oy) {
        double sy0 = double(oy) * h / nh, sy1 = double(oy + 1) * h / nh;
        for (int ox = 0; ox < nw; ++ox) {
            double sx0 = double(ox) * w / nw, sx1 = double(ox + 1) * w / nw;
            double acc[4] = {0, 0, 0, 0};
            double area = 0;
            for (int sy = int(std::floor(sy0)); sy < int(std::ceil(sy1)); ++sy) {
                double wy = std::min(sy1, sy + 1.0) - std::max(sy0, double(sy));
                if (wy <= 0) continue;
                for (int sx = int(std::floor(sx0)); sx < int(std::ceil(sx1)); ++sx) {
                    double wx = std::min(sx1, sx + 1.0) - std::max(sx0, double(sx));
                    if (wx <= 0) continue;
                    double weight = wx * wy;
                    area += weight;
                    for (int c = 0; c < 4; ++c)
                        acc[c] += weight * rgba[(size_t(sy) * w + sx) * 4 + c];
                }
            }
            for (int c = 0; c < 4; ++c)
                out[(size_t(oy) * nw + ox) * 4 + c] =
                    uint8_t(std::lround(acc[c] / area));
        }
    }
    std::vector<uint8_t> png;
    if (!encode_png_rgba(nw, nh, out, png, err))
        return fail("texture_resize_solve: re-encode failed: " + err);
    size_t bytes_before = t.bytes.size();
    t.bytes = png;
    t.mime_type = "image/png";
    t.width = nw;
    t.height = nh;
    r.data = {{"texture", name},
              {"changed", true},
              {"width_before", w},
              {"height_before", h},
              {"width", nw},
              {"height", nh},
              {"max_edge", max_edge},
              {"bytes_before", int(bytes_before)},
              {"bytes_after", int(png.size())},
              {"users", texture_users(s, idx)},
              {"model", "area-average downscale only; references keep pointing "
                        "at the same texture"}};
    r.message = "texture resize " + name + ": " + std::to_string(w) + "x" +
                std::to_string(h) + " -> " + std::to_string(nw) + "x" +
                std::to_string(nh);
    return r;
}

MaterialDomainResult texture_tile_repair_op(Scene& s, const json& op) {
    std::string name = str_param(op, "texture");
    int idx = find_texture(s, name);
    if (idx < 0) return fail("texture_tile_repair: no texture named '" + name + "'");
    double band_frac = num_param(op, "band", 0.25);
    if (band_frac <= 0 || band_frac > 0.5)
        return fail("texture_tile_repair: band must be in (0, 0.5] of the edge");
    Texture& t = s.textures[size_t(idx)];
    int w = 0, h = 0;
    std::vector<uint8_t> rgba;
    std::string err;
    if (!decode_texture(t, w, h, rgba, err))
        return fail("texture_tile_repair: texture '" + name +
                    "' cannot be repaired: " + err);
    SeamMeasure before = seam_measure(w, h, rgba);
    std::vector<uint8_t> work = rgba;
    int band_x = std::max(1, int(std::lround(w * band_frac)));
    int band_y = std::max(1, int(std::lround(h * band_frac)));
    // Crossfade opposite edges symmetrically: at the edge both sides
    // become their average (seam diff zero), fading to untouched at
    // the band boundary.
    for (int y = 0; y < h; ++y) {
        for (int i = 0; i < band_x; ++i) {
            double k = 0.5 * (1.0 - double(i) / band_x);
            size_t left = (size_t(y) * w + i) * 4;
            size_t right = (size_t(y) * w + (w - 1 - i)) * 4;
            for (int c = 0; c < 4; ++c) {
                double l = rgba[left + c], rr = rgba[right + c];
                work[left + c] = uint8_t(std::lround(l * (1 - k) + rr * k));
                work[right + c] = uint8_t(std::lround(rr * (1 - k) + l * k));
            }
        }
    }
    std::vector<uint8_t> stage = work;
    for (int x = 0; x < w; ++x) {
        for (int i = 0; i < band_y; ++i) {
            double k = 0.5 * (1.0 - double(i) / band_y);
            size_t top = (size_t(i) * w + x) * 4;
            size_t bottom = (size_t(h - 1 - i) * w + x) * 4;
            for (int c = 0; c < 4; ++c) {
                double tp = stage[top + c], bt = stage[bottom + c];
                work[top + c] = uint8_t(std::lround(tp * (1 - k) + bt * k));
                work[bottom + c] = uint8_t(std::lround(bt * (1 - k) + tp * k));
            }
        }
    }
    SeamMeasure after = seam_measure(w, h, work);
    std::vector<uint8_t> png;
    if (!encode_png_rgba(w, h, work, png, err))
        return fail("texture_tile_repair: re-encode failed: " + err);
    t.bytes = png;
    t.mime_type = "image/png";
    t.width = w;
    t.height = h;
    MaterialDomainResult r;
    r.data = {{"texture", name},
              {"band", band_frac},
              {"seam_mean_before", before.mean_abs},
              {"seam_mean_after", after.mean_abs},
              {"seam_max_before", before.max_abs},
              {"seam_max_after", after.max_abs},
              {"model", "symmetric edge crossfade over the declared band; "
                        "interior untouched"}};
    r.message = "texture tile repair " + name + ": seam " +
                std::to_string(before.mean_abs) + " -> " +
                std::to_string(after.mean_abs);
    return r;
}

MaterialDomainResult reference_plane_declare_op(Scene& s, const json& op) {
    std::string tex_name = str_param(op, "texture");
    int ti = find_texture(s, tex_name);
    if (ti < 0)
        return fail("reference_plane_declare: no texture named '" + tex_name + "'");
    std::string name = str_param(op, "name", tex_name + "_plane");
    double width = num_param(op, "width", 1.0);
    if (width <= 0)
        return fail("reference_plane_declare: width must be positive");
    for (const Node& n : s.nodes)
        if (n.name == name && !bool_param(op, "replace", false))
            return fail("reference_plane_declare: node '" + name +
                        "' already exists (pass replace to overwrite)");
    const Texture& t = s.textures[size_t(ti)];
    int w = t.width, h = t.height;
    std::string mime = t.mime_type;
    if (!parse_image_dimensions(t.bytes, mime, w, h) || w <= 0 || h <= 0)
        return fail("reference_plane_declare: texture '" + tex_name +
                    "' has no readable dimensions");
    double aspect = double(w) / double(h);
    double depth = width / aspect;
    Mesh mesh = make_primitive(PrimType::Plane, {float(width), 0, float(depth)});
    mesh.name = name;
    Material mat;
    mat.name = name + "_material";
    mat.tex_base_color = ti;
    int mat_idx = find_material(s, mat.name);
    if (mat_idx >= 0)
        s.materials[size_t(mat_idx)] = mat;
    else {
        mat_idx = int(s.materials.size());
        s.materials.push_back(mat);
    }
    int mesh_idx = -1;
    for (size_t i = 0; i < s.meshes.size(); ++i)
        if (s.meshes[i].name == name) mesh_idx = int(i);
    if (mesh_idx >= 0)
        s.meshes[size_t(mesh_idx)] = mesh;
    else {
        mesh_idx = int(s.meshes.size());
        s.meshes.push_back(mesh);
    }
    int node_idx = -1;
    for (size_t i = 0; i < s.nodes.size(); ++i)
        if (s.nodes[i].name == name) node_idx = int(i);
    if (node_idx < 0) {
        Node node;
        node.id = s.next_id++;
        node.name = name;
        node.type = NodeType::Mesh;
        s.nodes.push_back(node);
        node_idx = int(s.nodes.size()) - 1;
    }
    s.nodes[size_t(node_idx)].type = NodeType::Mesh;
    s.nodes[size_t(node_idx)].mesh = mesh_idx;
    s.nodes[size_t(node_idx)].material = mat_idx;
    MaterialDomainResult r;
    r.data = {{"node", name},
              {"texture", tex_name},
              {"texture_width", w},
              {"texture_height", h},
              {"aspect", aspect},
              {"plane_width", width},
              {"plane_depth", depth},
              {"material", mat.name},
              {"model", "ground (XZ) plane with authored UVs, sized from the "
                        "texture's real aspect; base_color slot bound"}};
    r.message = "reference plane " + name + " declared from " + tex_name;
    return r;
}

MaterialDomainResult material_domain_repair_pass_op(Scene& s, const json& op) {
    (void)op;
    json issues_before = domain_issues(s);
    json actions = json::array();
    // Clamp ranges and clear dangling slots.
    for (Material& m : s.materials) {
        auto clampf = [&](float& v, float lo, float hi, const char* field) {
            float nv = std::isfinite(v) ? std::clamp(v, lo, hi) : lo;
            if (nv != v) {
                actions.push_back({{"action", "clamp"},
                                   {"material", m.name},
                                   {"field", field},
                                   {"before", v},
                                   {"after", nv}});
                v = nv;
            }
        };
        clampf(m.albedo.x, 0, 1, "albedo_r");
        clampf(m.albedo.y, 0, 1, "albedo_g");
        clampf(m.albedo.z, 0, 1, "albedo_b");
        clampf(m.roughness, 0, 1, "roughness");
        clampf(m.metallic, 0, 1, "metallic");
        clampf(m.opacity, 0, 1, "opacity");
        clampf(m.transmission, 0, 1, "transmission");
        clampf(m.sss, 0, 1, "sss");
        if (m.emission < 0 || !std::isfinite(m.emission)) {
            actions.push_back({{"action", "clamp"},
                               {"material", m.name},
                               {"field", "emission"},
                               {"before", m.emission},
                               {"after", 0.0}});
            m.emission = 0;
        }
        if (m.ior < 1.0f || !std::isfinite(m.ior)) {
            actions.push_back({{"action", "clamp"},
                               {"material", m.name},
                               {"field", "ior"},
                               {"before", m.ior},
                               {"after", 1.0}});
            m.ior = 1.0f;
        }
        for (int slot = 0; slot < 5; ++slot) {
            int idx = slot_index(m, slot);
            if (idx >= int(s.textures.size())) {
                actions.push_back({{"action", "clear_dangling_slot"},
                                   {"material", m.name},
                                   {"slot", kSlots[slot]},
                                   {"was", idx}});
                set_slot_index(m, slot, -1);
            }
        }
    }
    // Dedupe identical textures: remap slots + environment to the
    // first copy, drop the rest, fix indices.
    {
        std::map<std::string, int> first_by_hash;
        std::vector<int> remap(s.textures.size(), -1);
        std::vector<Texture> kept;
        for (size_t i = 0; i < s.textures.size(); ++i) {
            std::string hash =
                hex64(fnv_bytes(s.textures[i].bytes.data(), s.textures[i].bytes.size()));
            auto it = first_by_hash.find(hash);
            if (it == first_by_hash.end()) {
                first_by_hash[hash] = int(kept.size());
                remap[i] = int(kept.size());
                kept.push_back(s.textures[i]);
            } else {
                remap[i] = it->second;
                actions.push_back({{"action", "drop_duplicate_texture"},
                                   {"texture", s.textures[i].name},
                                   {"kept", kept[size_t(it->second)].name}});
            }
        }
        if (kept.size() != s.textures.size()) {
            for (Material& m : s.materials)
                for (int slot = 0; slot < 5; ++slot) {
                    int idx = slot_index(m, slot);
                    if (idx >= 0 && idx < int(remap.size()))
                        set_slot_index(m, slot, remap[size_t(idx)]);
                }
            if (s.env.tex >= 0 &&
                s.env.tex < int(remap.size()))
                s.env.tex = remap[size_t(s.env.tex)];
            s.textures = kept;
        }
    }
    // Dedupe identical materials: remap node users to the first
    // copy, drop the rest. Unreferenced materials/textures are
    // named in the audit but kept — deleting unreferenced data is
    // a declared decision, not a repair.
    {
        std::map<std::string, int> first_by_fp;
        std::vector<int> remap(s.materials.size(), -1);
        std::vector<Material> kept;
        for (size_t i = 0; i < s.materials.size(); ++i) {
            std::string fp = material_fingerprint(s.materials[i]);
            auto it = first_by_fp.find(fp);
            if (it == first_by_fp.end()) {
                first_by_fp[fp] = int(kept.size());
                remap[i] = int(kept.size());
                kept.push_back(s.materials[i]);
            } else {
                remap[i] = it->second;
                actions.push_back({{"action", "drop_duplicate_material"},
                                   {"material", s.materials[i].name},
                                   {"kept", kept[size_t(it->second)].name}});
            }
        }
        if (kept.size() != s.materials.size()) {
            for (Node& n : s.nodes)
                if (n.material >= 0 && n.material < int(remap.size()))
                    n.material = remap[size_t(n.material)];
            s.materials = kept;
        }
    }
    json issues_after = domain_issues(s);
    MaterialDomainResult r;
    r.data = {{"issues_before", int(issues_before.size())},
              {"issues_after", int(issues_after.size())},
              {"actions", actions},
              {"remaining_issues", issues_after},
              {"model", "clamps, dangling-slot clears and exact-duplicate "
                        "dedupe with users remapped; unreferenced data named, "
                        "not deleted"}};
    r.message = "material domain repair: " + std::to_string(issues_before.size()) +
                " -> " + std::to_string(issues_after.size()) + " issues";
    return r;
}


// ---- v8 slice 10: materials/rendering round 2 ----

namespace {

struct LumStats {
    double mean = 0, stddev = 0, p01 = 0, p05 = 0, p25 = 0, median = 0;
    double p75 = 0, p95 = 0, p99 = 0;
    double clipped_black = 0, clipped_white = 0, entropy_bits = 0;
};

LumStats lum_stats(int w, int h, const std::vector<uint8_t>& rgba) {
    size_t n = size_t(w) * h;
    std::vector<double> lum;
    lum.reserve(n);
    long long black = 0, white = 0;
    long long bins[256] = {0};
    double sum = 0;
    for (size_t i = 0; i < n; ++i) {
        double l = (0.2126 * rgba[i * 4] + 0.7152 * rgba[i * 4 + 1] +
                    0.0722 * rgba[i * 4 + 2]) / 255.0;
        lum.push_back(l);
        sum += l;
        if (l <= 0.5 / 255.0) ++black;
        if (l >= 254.5 / 255.0) ++white;
        bins[std::min(255, int(l * 256))]++;
    }
    LumStats st;
    st.mean = n ? sum / double(n) : 0;
    double acc = 0;
    for (double l : lum) acc += (l - st.mean) * (l - st.mean);
    st.stddev = n ? std::sqrt(acc / double(n)) : 0;
    std::sort(lum.begin(), lum.end());
    auto pct = [&](double q) {
        if (lum.empty()) return 0.0;
        return lum[std::min(lum.size() - 1, size_t(q * double(lum.size())))];
    };
    st.p01 = pct(0.01); st.p05 = pct(0.05); st.p25 = pct(0.25);
    st.median = pct(0.5); st.p75 = pct(0.75); st.p95 = pct(0.95);
    st.p99 = pct(0.99);
    st.clipped_black = n ? double(black) / double(n) : 0;
    st.clipped_white = n ? double(white) / double(n) : 0;
    for (int i = 0; i < 256; ++i) {
        if (!bins[i]) continue;
        double p = double(bins[i]) / double(n);
        st.entropy_bits -= p * std::log2(p);
    }
    return st;
}

json lum_json(const LumStats& st) {
    return {{"mean_luminance", st.mean},
            {"rms_contrast", st.stddev},
            {"luminance_p01", st.p01},
            {"luminance_p05", st.p05},
            {"luminance_p25", st.p25},
            {"luminance_median", st.median},
            {"luminance_p75", st.p75},
            {"luminance_p95", st.p95},
            {"luminance_p99", st.p99},
            {"clipped_black_fraction", st.clipped_black},
            {"clipped_white_fraction", st.clipped_white},
            {"entropy_bits", st.entropy_bits}};
}

bool store_new_texture(Scene& s, const std::string& name, int w, int h,
                       const std::vector<uint8_t>& rgba, bool replace,
                       const char* op_name, MaterialDomainResult& err_out) {
    int existing = find_texture(s, name);
    if (existing >= 0 && !replace) {
        err_out = fail(std::string(op_name) + ": texture '" + name +
                       "' already exists (pass replace to overwrite)");
        return false;
    }
    std::vector<uint8_t> png;
    std::string err;
    if (!encode_png_rgba(w, h, rgba, png, err)) {
        err_out = fail(std::string(op_name) + ": re-encode failed: " + err);
        return false;
    }
    Texture t;
    t.name = name;
    t.mime_type = "image/png";
    t.bytes = png;
    t.width = w;
    t.height = h;
    if (existing >= 0)
        s.textures[size_t(existing)] = t;
    else
        s.textures.push_back(t);
    return true;
}

}  // namespace

MaterialDomainResult material_palette_report_op(const Scene& s, const json& op) {
    double threshold = num_param(op, "threshold", 0.01);
    int limit = int(num_param(op, "limit", 5));
    if (threshold < 0)
        return fail("material_palette_report: threshold must be >= 0");
    if (limit < 1 || limit > 100)
        return fail("material_palette_report: limit must be in [1, 100]");
    if (s.materials.empty())
        return fail("material_palette_report: no materials in scene");
    json palette = json::array();
    std::map<std::string, std::vector<std::string>> by_colour;
    double mean[3] = {0, 0, 0};
    double lum_min = 1e30, lum_max = -1e30;
    for (const Material& m : s.materials) {
        double c[3] = {m.albedo.x, m.albedo.y, m.albedo.z};
        for (int i = 0; i < 3; ++i) mean[i] += c[i];
        double lum = 0.2126 * c[0] + 0.7152 * c[1] + 0.0722 * c[2];
        lum_min = std::min(lum_min, lum);
        lum_max = std::max(lum_max, lum);
        std::string key = std::to_string(std::llround(c[0] * 1e6)) + ";" +
                          std::to_string(std::llround(c[1] * 1e6)) + ";" +
                          std::to_string(std::llround(c[2] * 1e6)) + ";" +
                          (m.albedo_space == ColorSpace::SRGB ? "srgb" : "linear");
        by_colour[key].push_back(m.name);
        palette.push_back({{"material", m.name},
                           {"albedo", vec3_json(m.albedo)},
                           {"albedo_space",
                            m.albedo_space == ColorSpace::SRGB ? "srgb" : "linear"},
                           {"luminance", lum},
                           {"users", material_users(s, find_material(s, m.name))}});
    }
    for (int i = 0; i < 3; ++i) mean[i] /= double(s.materials.size());
    double spread_acc = 0;
    for (const Material& m : s.materials) {
        double d2 = (m.albedo.x - mean[0]) * (m.albedo.x - mean[0]) +
                    (m.albedo.y - mean[1]) * (m.albedo.y - mean[1]) +
                    (m.albedo.z - mean[2]) * (m.albedo.z - mean[2]);
        spread_acc += d2;
    }
    struct Pair { double dist; std::string a, b; bool spaces_differ; };
    std::vector<Pair> pairs;
    json near_dupes = json::array();
    for (size_t i = 0; i < s.materials.size(); ++i)
        for (size_t j = i + 1; j < s.materials.size(); ++j) {
            const Material& a = s.materials[i];
            const Material& b = s.materials[j];
            double dist = std::sqrt(
                (a.albedo.x - b.albedo.x) * (a.albedo.x - b.albedo.x) +
                (a.albedo.y - b.albedo.y) * (a.albedo.y - b.albedo.y) +
                (a.albedo.z - b.albedo.z) * (a.albedo.z - b.albedo.z));
            pairs.push_back({dist, a.name, b.name,
                             a.albedo_space != b.albedo_space});
            if (dist <= threshold)
                near_dupes.push_back({{"a", a.name},
                                      {"b", b.name},
                                      {"distance", dist}});
        }
    std::sort(pairs.begin(), pairs.end(),
              [](const Pair& x, const Pair& y) { return x.dist < y.dist; });
    json nearest = json::array();
    for (size_t i = 0; i < pairs.size() && int(i) < limit; ++i)
        nearest.push_back({{"a", pairs[i].a},
                           {"b", pairs[i].b},
                           {"distance", pairs[i].dist},
                           {"albedo_spaces_differ", pairs[i].spaces_differ}});
    json dupes = json::array();
    for (const auto& [key, names] : by_colour)
        if (names.size() > 1) dupes.push_back({{"materials", names}});
    MaterialDomainResult r;
    r.data = {{"palette", palette},
              {"material_count", int(s.materials.size())},
              {"mean_albedo", {mean[0], mean[1], mean[2]}},
              {"palette_spread_rms",
               std::sqrt(spread_acc / double(s.materials.size()))},
              {"luminance_min", lum_min},
              {"luminance_max", lum_max},
              {"nearest_pairs", nearest},
              {"duplicates_by_colour", dupes},
              {"near_duplicates", near_dupes},
              {"threshold", threshold},
              {"model", "Euclidean distance over stored albedo numbers; "
                        "pairs whose albedo spaces differ are flagged, "
                        "not converted; duplicate = albedo equal to 1e-6 "
                        "in the same space, stated"}};
    r.message = "material palette: " + std::to_string(s.materials.size()) +
                " materials, " + std::to_string(dupes.size()) +
                " duplicate colours";
    return r;
}

MaterialDomainResult material_slot_report_op(const Scene& s, const json& op) {
    (void)op;
    json materials = json::array();
    json dangling = json::array();
    json no_slots = json::array();
    std::map<std::string, std::vector<std::string>> slot_textures;
    std::map<int, std::vector<std::string>> texture_uses;
    int filled_total = 0;
    for (size_t i = 0; i < s.materials.size(); ++i) {
        const Material& m = s.materials[i];
        json slots = json::object();
        int filled = 0;
        for (int slot = 0; slot < 5; ++slot) {
            int idx = slot_index(m, slot);
            if (idx < 0) {
                slots[kSlots[slot]] = nullptr;
            } else if (idx < int(s.textures.size())) {
                slots[kSlots[slot]] = s.textures[size_t(idx)].name;
                ++filled;
                slot_textures[kSlots[slot]].push_back(
                    s.textures[size_t(idx)].name);
                texture_uses[idx].push_back(m.name + ":" + kSlots[slot]);
            } else {
                slots[kSlots[slot]] = "dangling:" + std::to_string(idx);
                dangling.push_back({{"material", m.name},
                                    {"slot", kSlots[slot]},
                                    {"index", idx}});
            }
        }
        filled_total += filled;
        if (filled == 0) no_slots.push_back(m.name);
        materials.push_back({{"material", m.name},
                             {"users", material_users(s, int(i))},
                             {"slots", slots},
                             {"filled_slots", filled}});
    }
    json by_slot = json::object();
    for (int slot = 0; slot < 5; ++slot) {
        auto& names = slot_textures[kSlots[slot]];
        std::sort(names.begin(), names.end());
        names.erase(std::unique(names.begin(), names.end()), names.end());
        int uses = 0;
        for (const Material& m : s.materials) {
            int idx = slot_index(m, slot);
            if (idx >= 0 && idx < int(s.textures.size())) ++uses;
        }
        by_slot[kSlots[slot]] = {{"materials_using", uses},
                                 {"textures", names}};
    }
    json shared = json::array();
    for (const auto& [idx, uses] : texture_uses)
        if (uses.size() > 1)
            shared.push_back({{"texture", s.textures[size_t(idx)].name},
                              {"uses", uses}});
    MaterialDomainResult r;
    r.data = {{"materials", materials},
              {"material_count", int(s.materials.size())},
              {"by_slot", by_slot},
              {"filled_slots_total", filled_total},
              {"dangling_slots", dangling},
              {"materials_without_slots", no_slots},
              {"shared_textures", shared},
              {"environment_texture",
               (s.env.tex >= 0 && s.env.tex < int(s.textures.size()))
                   ? json(s.textures[size_t(s.env.tex)].name)
                   : json(nullptr)},
              {"healthy", dangling.empty()},
              {"model", "five glTF slots per material judged against the "
                        "texture store; shared = one texture bound in "
                        "more than one slot, stated"}};
    r.message = "material slots: " + std::to_string(filled_total) +
                " filled, " + std::to_string(dangling.size()) + " dangling";
    return r;
}

MaterialDomainResult texture_mipmap_report_op(const Scene& s, const json& op) {
    const Texture* tex = nullptr;
    int w = 0, h = 0;
    std::vector<uint8_t> rgba;
    MaterialDomainResult err;
    if (!load_named_texture(s, op, "texture_mipmap_report", tex, w, h, rgba,
                            err))
        return err;
    json levels = json::array();
    std::vector<uint8_t> cur = rgba;
    int cw = w, ch = h;
    double base_mean[4] = {0, 0, 0, 0};
    double base_energy = 0;
    long long total_texels = 0;
    for (int level = 0;; ++level) {
        double mean[4] = {0, 0, 0, 0};
        double energy = 0;
        size_t n = size_t(cw) * ch;
        for (size_t i = 0; i < n; ++i) {
            for (int c = 0; c < 4; ++c) mean[c] += cur[i * 4 + c] / 255.0;
            double lum = (0.2126 * cur[i * 4] + 0.7152 * cur[i * 4 + 1] +
                          0.0722 * cur[i * 4 + 2]) / 255.0;
            energy += lum * lum;
        }
        for (int c = 0; c < 4; ++c) mean[c] /= double(n);
        energy /= double(n);
        if (level == 0) {
            for (int c = 0; c < 4; ++c) base_mean[c] = mean[c];
            base_energy = energy;
        }
        double drift = std::sqrt(
            (mean[0] - base_mean[0]) * (mean[0] - base_mean[0]) +
            (mean[1] - base_mean[1]) * (mean[1] - base_mean[1]) +
            (mean[2] - base_mean[2]) * (mean[2] - base_mean[2]));
        total_texels += (long long)n;
        levels.push_back({{"level", level},
                          {"width", cw},
                          {"height", ch},
                          {"texels", int(n)},
                          {"bytes_rgba", int(n * 4)},
                          {"mean_rgba", {mean[0], mean[1], mean[2], mean[3]}},
                          {"mean_luminance",
                           0.2126 * mean[0] + 0.7152 * mean[1] +
                               0.0722 * mean[2]},
                          {"energy", energy},
                          {"mean_colour_drift", drift},
                          {"energy_drift", energy - base_energy}});
        if (cw == 1 && ch == 1) break;
        int nw = std::max(1, cw / 2), nh = std::max(1, ch / 2);
        std::vector<uint8_t> next(size_t(nw) * nh * 4);
        for (int y = 0; y < nh; ++y)
            for (int x = 0; x < nw; ++x)
                for (int c = 0; c < 4; ++c) {
                    double acc = 0;
                    int count = 0;
                    for (int dy = 0; dy < 2; ++dy)
                        for (int dx = 0; dx < 2; ++dx) {
                            int sx = std::min(cw - 1, x * 2 + dx);
                            int sy = std::min(ch - 1, y * 2 + dy);
                            acc += cur[(size_t(sy) * cw + sx) * 4 + c];
                            ++count;
                        }
                    next[(size_t(y) * nw + x) * 4 + c] =
                        uint8_t(std::lround(acc / count));
                }
        cur = next;
        cw = nw;
        ch = nh;
    }
    long long base_texels = (long long)w * h;
    MaterialDomainResult r;
    r.data = {{"texture", tex->name},
              {"width", w},
              {"height", h},
              {"levels", levels},
              {"level_count", int(levels.size())},
              {"total_texels", total_texels},
              {"total_bytes_rgba", total_texels * 4},
              {"overhead_ratio",
               base_texels ? double(total_texels) / double(base_texels) : 0},
              {"power_of_two", (w & (w - 1)) == 0 && (h & (h - 1)) == 0},
              {"model", "box-filter 2x2 halving on stored bytes (edge "
                        "texels replicated on odd sizes, stated); energy "
                        "is mean squared Rec.709 luminance; drift is "
                        "against level 0"}};
    r.message = "texture mipmaps " + tex->name + ": " +
                std::to_string(levels.size()) + " levels";
    return r;
}

MaterialDomainResult texture_contrast_report_op(const Scene& s,
                                                const json& op) {
    const Texture* tex = nullptr;
    int w = 0, h = 0;
    std::vector<uint8_t> rgba;
    MaterialDomainResult err;
    if (!load_named_texture(s, op, "texture_contrast_report", tex, w, h,
                            rgba, err))
        return err;
    LumStats st = lum_stats(w, h, rgba);
    double michelson = (st.p99 + st.p01) > 0
                           ? (st.p99 - st.p01) / (st.p99 + st.p01)
                           : 0.0;
    double floor_lum = 1.0 / 255.0;
    double stops = std::log2(std::max(st.p99, floor_lum) /
                             std::max(st.p01, floor_lum));
    MaterialDomainResult r;
    r.data = lum_json(st);
    r.data["texture"] = tex->name;
    r.data["width"] = w;
    r.data["height"] = h;
    r.data["texels"] = int(size_t(w) * h);
    r.data["interquartile_range"] = st.p75 - st.p25;
    r.data["michelson_contrast"] = michelson;
    r.data["dynamic_range_stops"] = stops;
    r.data["model"] = "Rec.709 luminance on stored bytes; RMS contrast is "
                      "the luminance standard deviation; dynamic range is "
                      "log2(p99/p01) with a 1/255 floor, stated; entropy "
                      "is the 256-bin luminance histogram";
    r.message = "texture contrast " + tex->name + ": RMS " +
                std::to_string(st.stddev) + ", " + std::to_string(stops) +
                " stops";
    return r;
}

MaterialDomainResult render_cost_report_op(const Scene& s, const json& op) {
    int samples = int(num_param(op, "samples", 1));
    if (samples < 1 || samples > 100000)
        return fail("render_cost_report: samples must be in [1, 100000]");
    long long triangles = 0;
    int mesh_nodes = 0, lights = 0, cameras = 0;
    std::set<int> used_materials;
    for (const Node& n : s.nodes) {
        if (n.type == NodeType::Mesh) {
            ++mesh_nodes;
            if (n.mesh >= 0 && n.mesh < int(s.meshes.size())) {
                const Mesh& mesh = s.meshes[size_t(n.mesh)];
                triangles += mesh.indices.empty()
                                 ? (long long)mesh.faces.size()
                                 : (long long)(mesh.indices.size() / 3);
            }
            if (n.material >= 0 && n.material < int(s.materials.size()))
                used_materials.insert(n.material);
        } else if (n.type == NodeType::Light) {
            ++lights;
        } else if (n.type == NodeType::Camera) {
            ++cameras;
        }
    }
    long long texture_texels = 0;
    int referenced_textures = 0, undecodable = 0;
    for (size_t i = 0; i < s.textures.size(); ++i) {
        if (texture_users(s, int(i)).empty()) continue;
        ++referenced_textures;
        int tw = s.textures[i].width, th = s.textures[i].height;
        std::string mime = s.textures[i].mime_type;
        if (parse_image_dimensions(s.textures[i].bytes, mime, tw, th) &&
            tw > 0 && th > 0)
            texture_texels += (long long)tw * th;
        else
            ++undecodable;
    }
    int textured_slots = 0, transmission_mats = 0, sss_mats = 0;
    int blend_mats = 0, emissive_mats = 0, double_sided = 0;
    for (int i : used_materials) {
        const Material& m = s.materials[size_t(i)];
        for (int slot = 0; slot < 5; ++slot) {
            int idx = slot_index(m, slot);
            if (idx >= 0 && idx < int(s.textures.size())) ++textured_slots;
        }
        if (m.transmission > 0) ++transmission_mats;
        if (m.sss > 0) ++sss_mats;
        if (m.alpha_mode == Material::AlphaMode::Blend) ++blend_mats;
        if (m.emission > 0) ++emissive_mats;
        if (m.double_sided) ++double_sided;
    }
    // Stated cost model, arbitrary units per sample.
    double geometry = double(triangles) / 1000.0;
    double shading = double(used_materials.size()) +
                     0.5 * textured_slots + 2.0 * transmission_mats +
                     1.0 * sss_mats + 0.5 * blend_mats +
                     0.25 * emissive_mats + 0.25 * double_sided;
    double texture_cost = double(texture_texels) / 1e6 * 2.0;
    double lighting = 3.0 * lights + (s.env.enabled ? 2.0 : 0.0);
    double total = geometry + shading + texture_cost + lighting;
    std::vector<std::pair<std::string, double>> drivers = {
        {"geometry", geometry},
        {"shading", shading},
        {"textures", texture_cost},
        {"lighting", lighting}};
    std::sort(drivers.begin(), drivers.end(),
              [](const auto& x, const auto& y) { return x.second > y.second; });
    json driver_json = json::array();
    for (const auto& d : drivers)
        driver_json.push_back(
            {{"driver", d.first},
             {"cost_units", d.second},
             {"fraction", total > 0 ? d.second / total : 0.0}});
    MaterialDomainResult r;
    r.data = {{"mesh_nodes", mesh_nodes},
              {"triangles", triangles},
              {"lights", lights},
              {"cameras", cameras},
              {"materials_used", int(used_materials.size())},
              {"materials_total", int(s.materials.size())},
              {"textured_slots", textured_slots},
              {"transmission_materials", transmission_mats},
              {"sss_materials", sss_mats},
              {"blend_materials", blend_mats},
              {"emissive_materials", emissive_mats},
              {"double_sided_materials", double_sided},
              {"referenced_textures", referenced_textures},
              {"texture_texels", texture_texels},
              {"textures_without_dimensions", undecodable},
              {"environment_enabled", s.env.enabled},
              {"samples", samples},
              {"cost_units_per_sample", total},
              {"cost_units_total", total * samples},
              {"drivers", driver_json},
              {"top_driver", drivers.empty() ? "" : drivers[0].first},
              {"model", "stated estimate, not a render: geometry = "
                        "triangles/1000; shading = used materials + "
                        "0.5/textured slot + 2/transmission + 1/sss + "
                        "0.5/blend + 0.25/emissive + 0.25/double-sided; "
                        "textures = 2 per megapixel of referenced "
                        "texels; lighting = 3/light + 2 environment; "
                        "arbitrary units, coefficients stated"}};
    r.message = "render cost estimate: " + std::to_string(total) +
                " units/sample, top driver " +
                (drivers.empty() ? std::string("none") : drivers[0].first);
    return r;
}

MaterialDomainResult texture_blur_solve_op(Scene& s, const json& op) {
    const Texture* tex = nullptr;
    int w = 0, h = 0;
    std::vector<uint8_t> rgba;
    MaterialDomainResult err;
    if (!load_named_texture(s, op, "texture_blur_solve", tex, w, h, rgba,
                            err))
        return err;
    int radius = int(num_param(op, "radius", 1));
    std::string mode = str_param(op, "mode", "wrap");
    std::string into = str_param(op, "into", str_param(op, "name"));
    if (radius < 1 || radius > 16)
        return fail("texture_blur_solve: radius must be in [1, 16]");
    if (mode != "wrap" && mode != "clamp")
        return fail("texture_blur_solve: mode must be wrap or clamp, got '" +
                    mode + "'");
    std::string dest = into.empty()
                           ? tex->name + "_blur" + std::to_string(radius)
                           : into;
    if (dest == tex->name && !bool_param(op, "replace", false))
        return fail("texture_blur_solve: destination equals source '" +
                    dest + "'; declare 'into' or pass replace");
    LumStats before = lum_stats(w, h, rgba);
    SeamMeasure seam_before = seam_measure(w, h, rgba);
    std::vector<uint8_t> out(rgba.size());
    auto coord = [&](int v, int size) {
        if (mode == "wrap") return ((v % size) + size) % size;
        return std::clamp(v, 0, size - 1);
    };
    int window = 2 * radius + 1;
    for (int y = 0; y < h; ++y)
        for (int x = 0; x < w; ++x)
            for (int c = 0; c < 4; ++c) {
                double acc = 0;
                for (int dy = -radius; dy <= radius; ++dy)
                    for (int dx = -radius; dx <= radius; ++dx)
                        acc += rgba[(size_t(coord(y + dy, h)) * w +
                                     coord(x + dx, w)) * 4 + c];
                out[(size_t(y) * w + x) * 4 + c] =
                    uint8_t(std::lround(acc / (window * window)));
            }
    LumStats after = lum_stats(w, h, out);
    SeamMeasure seam_after = seam_measure(w, h, out);
    std::string tex_name = tex->name;
    MaterialDomainResult serr;
    if (!store_new_texture(s, dest, w, h, out,
                           bool_param(op, "replace", false),
                           "texture_blur_solve", serr))
        return serr;
    MaterialDomainResult r;
    r.data = {{"texture", tex_name},
              {"into", dest},
              {"radius", radius},
              {"mode", mode},
              {"width", w},
              {"height", h},
              {"rms_contrast_before", before.stddev},
              {"rms_contrast_after", after.stddev},
              {"mean_luminance_before", before.mean},
              {"mean_luminance_after", after.mean},
              {"seam_mean_before", seam_before.mean_abs},
              {"seam_mean_after", seam_after.mean_abs},
              {"model", "box blur over stored bytes including alpha, "
                        "declared radius and edge mode; source texture "
                        "untouched unless replace overwrites it, stated"}};
    r.message = "texture blur " + tex_name + " -> " + dest + ": RMS " +
                std::to_string(before.stddev) + " -> " +
                std::to_string(after.stddev);
    return r;
}

MaterialDomainResult texture_levels_solve_op(Scene& s, const json& op) {
    const Texture* tex = nullptr;
    int w = 0, h = 0;
    std::vector<uint8_t> rgba;
    MaterialDomainResult err;
    if (!load_named_texture(s, op, "texture_levels_solve", tex, w, h, rgba,
                            err))
        return err;
    double gamma = num_param(op, "gamma", 1.0);
    double black = num_param(op, "black", 0.0);
    double white = num_param(op, "white", 1.0);
    std::string into = str_param(op, "into", str_param(op, "name"));
    if (gamma <= 0 || gamma > 10)
        return fail("texture_levels_solve: gamma must be in (0, 10]");
    if (black < 0 || black >= 1)
        return fail("texture_levels_solve: black must be in [0, 1)");
    if (white <= black || white > 1)
        return fail("texture_levels_solve: white must be in (black, 1]");
    if (gamma == 1.0 && black == 0.0 && white == 1.0)
        return fail("texture_levels_solve: declare at least one of gamma, "
                    "black, white different from identity");
    std::string dest = into.empty() ? tex->name + "_levels" : into;
    if (dest == tex->name && !bool_param(op, "replace", false))
        return fail("texture_levels_solve: destination equals source '" +
                    dest + "'; declare 'into' or pass replace");
    LumStats before = lum_stats(w, h, rgba);
    std::vector<uint8_t> out = rgba;
    for (size_t i = 0; i < size_t(w) * h; ++i)
        for (int c = 0; c < 3; ++c) {
            double v = rgba[i * 4 + c] / 255.0;
            v = std::clamp((v - black) / (white - black), 0.0, 1.0);
            v = std::pow(v, 1.0 / gamma);
            out[i * 4 + c] = uint8_t(std::lround(v * 255.0));
        }
    LumStats after = lum_stats(w, h, out);
    std::string tex_name = tex->name;
    MaterialDomainResult serr;
    if (!store_new_texture(s, dest, w, h, out,
                           bool_param(op, "replace", false),
                           "texture_levels_solve", serr))
        return serr;
    MaterialDomainResult r;
    r.data = {{"texture", tex_name},
              {"into", dest},
              {"gamma", gamma},
              {"black", black},
              {"white", white},
              {"width", w},
              {"height", h},
              {"before", lum_json(before)},
              {"after", lum_json(after)},
              {"model", "per-channel RGB: clamp((v-black)/(white-black)) "
                        "then pow(v, 1/gamma) on stored bytes; alpha "
                        "unchanged; source untouched unless replace, "
                        "stated"}};
    r.message = "texture levels " + tex_name + " -> " + dest +
                ": mean luminance " + std::to_string(before.mean) + " -> " +
                std::to_string(after.mean);
    return r;
}

MaterialDomainResult material_blend_synthesize_op(Scene& s, const json& op) {
    std::string a_name = str_param(op, "a", str_param(op, "material"));
    std::string b_name = str_param(op, "b", str_param(op, "other"));
    double t = num_param(op, "t", 0.5);
    std::string name = str_param(op, "name", str_param(op, "into"));
    int ai = find_material(s, a_name);
    int bi = find_material(s, b_name);
    if (ai < 0)
        return fail("material_blend_synthesize: no material named '" +
                    a_name + "'");
    if (bi < 0)
        return fail("material_blend_synthesize: no material named '" +
                    b_name + "'");
    if (ai == bi)
        return fail("material_blend_synthesize: 'a' and 'b' are the same "
                    "material '" + a_name + "'");
    if (t < 0 || t > 1)
        return fail("material_blend_synthesize: t must be in [0, 1]");
    std::string dest = name.empty() ? a_name + "_blend_" + b_name : name;
    if (find_material(s, dest) >= 0 && !bool_param(op, "replace", false))
        return fail("material_blend_synthesize: material '" + dest +
                    "' already exists (pass replace to overwrite)");
    const Material& a = s.materials[size_t(ai)];
    const Material& b = s.materials[size_t(bi)];
    Material m = t < 0.5 ? a : b;  // discrete fields from nearer endpoint
    auto lerp = [&](double x, double y) { return x + (y - x) * t; };
    json params = json::object();
    auto field = [&](const char* key, double x, double y, float& out) {
        out = float(lerp(x, y));
        params[key] = {{"a", x}, {"b", y}, {"blended", out}};
    };
    field("albedo_r", a.albedo.x, b.albedo.x, m.albedo.x);
    field("albedo_g", a.albedo.y, b.albedo.y, m.albedo.y);
    field("albedo_b", a.albedo.z, b.albedo.z, m.albedo.z);
    field("roughness", a.roughness, b.roughness, m.roughness);
    field("metallic", a.metallic, b.metallic, m.metallic);
    field("emission", a.emission, b.emission, m.emission);
    field("sss", a.sss, b.sss, m.sss);
    field("sss_scale", a.sss_scale, b.sss_scale, m.sss_scale);
    field("opacity", a.opacity, b.opacity, m.opacity);
    field("alpha_cutoff", a.alpha_cutoff, b.alpha_cutoff, m.alpha_cutoff);
    field("normal_scale", a.normal_scale, b.normal_scale, m.normal_scale);
    field("occlusion_strength", a.occlusion_strength,
          b.occlusion_strength, m.occlusion_strength);
    field("transmission", a.transmission, b.transmission, m.transmission);
    field("thickness", a.thickness, b.thickness, m.thickness);
    field("attenuation_r", a.attenuation_color.x, b.attenuation_color.x,
          m.attenuation_color.x);
    field("attenuation_g", a.attenuation_color.y, b.attenuation_color.y,
          m.attenuation_color.y);
    field("attenuation_b", a.attenuation_color.z, b.attenuation_color.z,
          m.attenuation_color.z);
    field("attenuation_distance", a.attenuation_distance,
          b.attenuation_distance, m.attenuation_distance);
    field("ior", a.ior, b.ior, m.ior);
    field("specular_factor", a.specular_factor, b.specular_factor,
          m.specular_factor);
    field("specular_r", a.specular_color.x, b.specular_color.x,
          m.specular_color.x);
    field("specular_g", a.specular_color.y, b.specular_color.y,
          m.specular_color.y);
    field("specular_b", a.specular_color.z, b.specular_color.z,
          m.specular_color.z);
    m.name = dest;
    bool spaces_differ = a.albedo_space != b.albedo_space;
    int existing = find_material(s, dest);
    if (existing >= 0)
        s.materials[size_t(existing)] = m;
    else
        s.materials.push_back(m);
    MaterialDomainResult r;
    r.data = {{"a", a_name},
              {"b", b_name},
              {"blend", dest},
              {"t", t},
              {"parameters", params},
              {"albedo", vec3_json(m.albedo)},
              {"roughness", m.roughness},
              {"metallic", m.metallic},
              {"transmission", m.transmission},
              {"discrete_fields_from", t < 0.5 ? a_name : b_name},
              {"albedo_spaces_differ", spaces_differ},
              {"fingerprint", material_fingerprint(m)},
              {"model", "linear interpolation of every scalar/colour "
                        "parameter at declared t in stored numbers; "
                        "discrete fields (alpha mode, double-sided, "
                        "albedo space, texcoord, texture slots) come "
                        "from the nearer endpoint, stated; differing "
                        "albedo spaces flagged, not converted"}};
    r.message = "material blend " + a_name + " + " + b_name + " at t=" +
                std::to_string(t) + " -> " + dest;
    return r;
}

}  // namespace kiln
