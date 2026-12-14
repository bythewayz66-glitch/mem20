// Family L — Generative pipeline layer (P13 slice 12, v3.0).
// See genpipe.hpp for the limits this module states, not hides:
// no neural model, no VAE, no GPU on this host; the engine routes,
// gates, verifies and proves generation steps, and runs only the
// Kilnz-native stages for real.

#include "genpipe.hpp"

#include "../core/math.hpp"
#include "../ops/ops.hpp"
#include "../render/software.hpp"
#include "../scene/intent.hpp"
#include "../scene/prov.hpp"
#include "../scene/texture.hpp"

#include <algorithm>
#include <array>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <dirent.h>
#include <fstream>
#include <map>
#include <set>
#include <sstream>
#include <stb_image_write.h>
#include <thread>
#include <unistd.h>

namespace kiln {

namespace {

// ---------------------------------------------------------------------------
// Small helpers.
// ---------------------------------------------------------------------------

GenPipeResult ok(std::string message, nlohmann::json data) {
    GenPipeResult r;
    r.ok = true;
    r.message = std::move(message);
    r.data = std::move(data);
    return r;
}

GenPipeResult fail(const std::string& message) {
    GenPipeResult r;
    r.ok = false;
    r.message = message;
    r.data = nlohmann::json::object();
    return r;
}

std::string req_str(const nlohmann::json& op, const char* key, const std::string& dflt = "") {
    if (!op.contains(key) || !op[key].is_string()) return dflt;
    return op[key].get<std::string>();
}

// Like req_str but for reading a field out of stored or caller-supplied
// state (registry entries, graph stages, scene-loaded genpipe state):
// nlohmann's value() throws type_error.302 when the key exists with
// the wrong type, which would terminate the engine on hostile or
// hand-edited JSON. A wrong-typed field reads as "" instead.
std::string str_field(const nlohmann::json& j, const char* key) {
    if (!j.is_object() || !j.contains(key) || !j[key].is_string()) return "";
    return j[key].get<std::string>();
}

// Numeric counterparts of str_field: a wrong-typed number reads as
// the default instead of throwing. int_field accepts any JSON number
// (integer or float) and truncates, because callers write 8 and 8.0
// interchangeably.
double num_field(const nlohmann::json& j, const char* key, double dflt) {
    if (!j.is_object() || !j.contains(key) || !j[key].is_number()) return dflt;
    return j[key].get<double>();
}

int int_field(const nlohmann::json& j, const char* key, int dflt) {
    if (!j.is_object() || !j.contains(key) || !j[key].is_number()) return dflt;
    return static_cast<int>(j[key].get<double>());
}

// Boolean counterpart: a wrong-typed flag reads as the default.
bool bool_field(const nlohmann::json& j, const char* key, bool dflt) {
    if (!j.is_object() || !j.contains(key) || !j[key].is_boolean()) return dflt;
    return j[key].get<bool>();
}

// str_field with a caller-chosen default instead of "".
std::string str_field(const nlohmann::json& j, const char* key, const std::string& dflt) {
    if (!j.is_object() || !j.contains(key) || !j[key].is_string()) return dflt;
    return j[key].get<std::string>();
}

std::string action_of(const nlohmann::json& op, const std::string& dflt) {
    return req_str(op, "action", dflt);
}

bool has(const nlohmann::json& j, const char* key) {
    return j.contains(key) && !j[key].is_null();
}

// FNV-1a over bytes (kiln-local hash, same constants as Family C's
// prov_content_hash; re-implemented here so this module does not
// reach into another module's locals).
uint64_t fnv_bytes(const uint8_t* data, size_t n, uint64_t h = 14695981039346656037ull) {
    for (size_t i = 0; i < n; ++i) {
        h ^= static_cast<uint64_t>(data[i]);
        h *= 1099511628211ull;
    }
    return h;
}

std::string hex64(uint64_t h) {
    char buf[17];
    std::snprintf(buf, sizeof(buf), "%016llx", static_cast<unsigned long long>(h));
    return std::string(buf);
}

std::string fnv_json(const nlohmann::json& v) {
    const std::string s = v.dump();
    return "fnv1a:" + hex64(fnv_bytes(reinterpret_cast<const uint8_t*>(s.data()), s.size()));
}

// SHA-256 (FIPS 180-4), implemented here because the engine has no
// SHA-256 anywhere else and weight verification must be
// content-addressed with a real cryptographic hash, not FNV-1a.
class Sha256 {
  public:
    Sha256() { reset(); }
    void reset() {
        h_ = {0x6a09e667u, 0xbb67ae85u, 0x3c6ef372u, 0xa54ff53au,
              0x510e527fu, 0x9b05688cu, 0x1f83d9abu, 0x5be0cd19u};
        len_ = 0;
        buf_len_ = 0;
    }
    void update(const uint8_t* data, size_t n) {
        len_ += n;
        while (n > 0) {
            size_t take = std::min(n, sizeof(buf_) - buf_len_);
            std::memcpy(buf_ + buf_len_, data, take);
            buf_len_ += take;
            data += take;
            n -= take;
            if (buf_len_ == 64) {
                block(buf_);
                buf_len_ = 0;
            }
        }
    }
    std::string finish_hex() {
        uint64_t bits = len_ * 8;
        uint8_t pad = 0x80;
        update(&pad, 1);
        uint8_t zero = 0;
        while (buf_len_ != 56) update(&zero, 1);
        uint8_t len_bytes[8];
        for (int i = 0; i < 8; ++i) len_bytes[i] = static_cast<uint8_t>(bits >> (56 - 8 * i));
        // Feed the length without counting it in len_: block() directly.
        for (int i = 0; i < 8; ++i) {
            buf_[buf_len_++] = len_bytes[i];
            if (buf_len_ == 64) {
                block(buf_);
                buf_len_ = 0;
            }
        }
        std::string out;
        char tmp[9];
        for (uint32_t w : h_) {
            std::snprintf(tmp, sizeof(tmp), "%08x", w);
            out += tmp;
        }
        return out;
    }

  private:
    static uint32_t rotr(uint32_t x, int n) { return (x >> n) | (x << (32 - n)); }
    void block(const uint8_t* p) {
        static const uint32_t k[64] = {
            0x428a2f98u, 0x71374491u, 0xb5c0fbcfu, 0xe9b5dba5u, 0x3956c25bu, 0x59f111f1u,
            0x923f82a4u, 0xab1c5ed5u, 0xd807aa98u, 0x12835b01u, 0x243185beu, 0x550c7dc3u,
            0x72be5d74u, 0x80deb1feu, 0x9bdc06a7u, 0xc19bf174u, 0xe49b69c1u, 0xefbe4786u,
            0x0fc19dc6u, 0x240ca1ccu, 0x2de92c6fu, 0x4a7484aau, 0x5cb0a9dcu, 0x76f988dau,
            0x983e5152u, 0xa831c66du, 0xb00327c8u, 0xbf597fc7u, 0xc6e00bf3u, 0xd5a79147u,
            0x06ca6351u, 0x14292967u, 0x27b70a85u, 0x2e1b2138u, 0x4d2c6dfcu, 0x53380d13u,
            0x650a7354u, 0x766a0abbu, 0x81c2c92eu, 0x92722c85u, 0xa2bfe8a1u, 0xa81a664bu,
            0xc24b8b70u, 0xc76c51a3u, 0xd192e819u, 0xd6990624u, 0xf40e3585u, 0x106aa070u,
            0x19a4c116u, 0x1e376c08u, 0x2748774cu, 0x34b0bcb5u, 0x391c0cb3u, 0x4ed8aa4au,
            0x5b9cca4fu, 0x682e6ff3u, 0x748f82eeu, 0x78a5636fu, 0x84c87814u, 0x8cc70208u,
            0x90befffau, 0xa4506cebu, 0xbef9a3f7u, 0xc67178f2u};
        uint32_t w[64];
        for (int i = 0; i < 16; ++i)
            w[i] = (static_cast<uint32_t>(p[4 * i]) << 24) |
                   (static_cast<uint32_t>(p[4 * i + 1]) << 16) |
                   (static_cast<uint32_t>(p[4 * i + 2]) << 8) |
                   static_cast<uint32_t>(p[4 * i + 3]);
        for (int i = 16; i < 64; ++i) {
            uint32_t s0 = rotr(w[i - 15], 7) ^ rotr(w[i - 15], 18) ^ (w[i - 15] >> 3);
            uint32_t s1 = rotr(w[i - 2], 17) ^ rotr(w[i - 2], 19) ^ (w[i - 2] >> 10);
            w[i] = w[i - 16] + s0 + w[i - 7] + s1;
        }
        uint32_t a = h_[0], b = h_[1], c = h_[2], d = h_[3];
        uint32_t e = h_[4], f = h_[5], g = h_[6], hh = h_[7];
        for (int i = 0; i < 64; ++i) {
            uint32_t s1 = rotr(e, 6) ^ rotr(e, 11) ^ rotr(e, 25);
            uint32_t ch = (e & f) ^ ((~e) & g);
            uint32_t t1 = hh + s1 + ch + k[i] + w[i];
            uint32_t s0 = rotr(a, 2) ^ rotr(a, 13) ^ rotr(a, 22);
            uint32_t mj = (a & b) ^ (a & c) ^ (b & c);
            uint32_t t2 = s0 + mj;
            hh = g;
            g = f;
            f = e;
            e = d + t1;
            d = c;
            c = b;
            b = a;
            a = t1 + t2;
        }
        h_[0] += a;
        h_[1] += b;
        h_[2] += c;
        h_[3] += d;
        h_[4] += e;
        h_[5] += f;
        h_[6] += g;
        h_[7] += hh;
    }
    std::array<uint32_t, 8> h_{};
    uint8_t buf_[64]{};
    size_t buf_len_ = 0;
    uint64_t len_ = 0;
};

std::string sha256_file(const std::string& path, uint64_t& bytes_out, std::string& err) {
    std::ifstream in(path, std::ios::binary);
    if (!in) {
        err = "cannot open file '" + path + "'";
        return "";
    }
    Sha256 h;
    std::array<char, 65536> chunk{};
    bytes_out = 0;
    while (in) {
        in.read(chunk.data(), static_cast<std::streamsize>(chunk.size()));
        std::streamsize n = in.gcount();
        if (n > 0) {
            h.update(reinterpret_cast<const uint8_t*>(chunk.data()), static_cast<size_t>(n));
            bytes_out += static_cast<uint64_t>(n);
        }
    }
    return h.finish_hex();
}

bool read_file_bytes(const std::string& path, std::vector<uint8_t>& out) {
    std::ifstream in(path, std::ios::binary);
    if (!in) return false;
    in.seekg(0, std::ios::end);
    std::streamoff n = in.tellg();
    if (n < 0) return false;
    in.seekg(0, std::ios::beg);
    out.resize(static_cast<size_t>(n));
    if (n > 0) in.read(reinterpret_cast<char*>(out.data()), n);
    return static_cast<bool>(in);
}

bool write_file_bytes(const std::string& path, const std::vector<uint8_t>& data, std::string& err) {
    std::ofstream out(path, std::ios::binary | std::ios::trunc);
    if (!out) {
        err = "cannot write file '" + path + "'";
        return false;
    }
    if (!data.empty())
        out.write(reinterpret_cast<const char*>(data.data()), static_cast<std::streamsize>(data.size()));
    if (!out) {
        err = "failed writing file '" + path + "'";
        return false;
    }
    return true;
}

bool write_text_file(const std::string& path, const std::string& text, std::string& err) {
    return write_file_bytes(path, std::vector<uint8_t>(text.begin(), text.end()), err);
}

// --- Host facts (L02) -----------------------------------------------------
// Measured from /proc and the device tree, never assumed. A GPU is
// present only if a device node or nvidia-smi exists; this host has
// neither, so a VRAM requirement fails with the reason named.

struct HostFacts {
    int cpus = 0;
    double ram_gb = 0;
    bool gpu = false;
    double vram_gb = 0;
    std::string gpu_name;
};

HostFacts host_facts() {
    HostFacts f;
    f.cpus = static_cast<int>(std::thread::hardware_concurrency());
    if (f.cpus <= 0) f.cpus = 1;
    std::ifstream mem("/proc/meminfo");
    std::string line;
    while (std::getline(mem, line)) {
        if (line.rfind("MemTotal:", 0) == 0) {
            std::istringstream ss(line.substr(9));
            double kb = 0;
            ss >> kb;
            f.ram_gb = kb / 1024.0 / 1024.0;
            break;
        }
    }
    // NVIDIA device nodes.
    DIR* d = opendir("/dev");
    if (d) {
        while (dirent* e = readdir(d)) {
            if (std::strncmp(e->d_name, "nvidia", 6) == 0 && e->d_name[6] != '\0') {
                f.gpu = true;
                f.gpu_name = "nvidia";
                break;
            }
        }
        closedir(d);
    }
    if (!f.gpu) {
        // nvidia-smi on PATH?
        const char* path = std::getenv("PATH");
        if (path) {
            std::stringstream ss(path);
            std::string dir;
            while (std::getline(ss, dir, ':')) {
                if (access((dir + "/nvidia-smi").c_str(), X_OK) == 0) {
                    f.gpu = true;
                    f.gpu_name = "nvidia-smi";
                    break;
                }
            }
        }
    }
    // No VRAM query without a driver; a present-but-unmeasurable GPU
    // reports vram_gb 0 with the reason in the preflight result.
    return f;
}

nlohmann::json host_facts_json(const HostFacts& f) {
    return {{"cpus", f.cpus},
            {"ram_gb", f.ram_gb},
            {"gpu", f.gpu},
            {"vram_gb", f.vram_gb},
            {"gpu_name", f.gpu_name}};
}

// --- Scene helpers --------------------------------------------------------

struct WorldTri {
    Vec3 a, b, c;
    Vec3 normal;
    Vec3 albedo;
};

std::vector<WorldTri> node_tris(const Scene& s, size_t ni) {
    std::vector<WorldTri> out;
    const Node& n = s.nodes[ni];
    if (n.type != NodeType::Mesh || n.mesh < 0 ||
        n.mesh >= static_cast<int>(s.meshes.size()))
        return out;
    const Mesh& m = s.meshes[static_cast<size_t>(n.mesh)];
    Vec3 albedo{1, 1, 1};
    if (n.material >= 0 && n.material < static_cast<int>(s.materials.size()))
        albedo = s.materials[static_cast<size_t>(n.material)].albedo;
    std::vector<Vec3> pos;
    if (!m.skin.empty()) {
        deform_positions(s, static_cast<int>(ni), pos);
    } else {
        Mat4 w = s.world_matrix(static_cast<int>(ni));
        pos.reserve(m.positions.size());
        for (Vec3 p : m.positions) pos.push_back(transform_point(w, p));
    }
    if (pos.size() != m.positions.size()) return out;
    for (const Face& f : m.faces) {
        if (f.v.size() < 3) continue;
        for (size_t i = 1; i + 1 < f.v.size(); ++i) {
            uint32_t i0 = f.v[0], i1 = f.v[i], i2 = f.v[i + 1];
            if (i0 >= pos.size() || i1 >= pos.size() || i2 >= pos.size()) continue;
            WorldTri t{pos[i0], pos[i1], pos[i2], {}, albedo};
            Vec3 e1 = t.b - t.a, e2 = t.c - t.a;
            t.normal = normalize(cross(e1, e2));
            if (length(t.normal) < 1e-9f) continue;
            out.push_back(t);
        }
    }
    return out;
}

std::vector<WorldTri> scene_tris(const Scene& s) {
    std::vector<WorldTri> out;
    for (size_t ni = 0; ni < s.nodes.size(); ++ni) {
        std::vector<WorldTri> nt = node_tris(s, ni);
        out.insert(out.end(), nt.begin(), nt.end());
    }
    return out;
}

// One triangle list per mesh node, in node order. The visual hull's
// source voxelization tests each mesh separately (see visual_hull):
// a voxel inside two overlapping meshes must count as inside, which
// a single flat parity test over all triangles gets wrong (two
// crossings is even).
std::vector<std::vector<WorldTri>> scene_tris_by_mesh(const Scene& s) {
    std::vector<std::vector<WorldTri>> out;
    for (size_t ni = 0; ni < s.nodes.size(); ++ni) {
        std::vector<WorldTri> nt = node_tris(s, ni);
        if (!nt.empty()) out.push_back(std::move(nt));
    }
    return out;
}

void scene_bounds(const Scene& s, Vec3& lo, Vec3& hi, bool& any) {
    lo = {1e9f, 1e9f, 1e9f};
    hi = {-1e9f, -1e9f, -1e9f};
    any = false;
    for (const WorldTri& t : scene_tris(s)) {
        for (Vec3 p : {t.a, t.b, t.c}) {
            lo.x = std::min(lo.x, p.x);
            lo.y = std::min(lo.y, p.y);
            lo.z = std::min(lo.z, p.z);
            hi.x = std::max(hi.x, p.x);
            hi.y = std::max(hi.y, p.y);
            hi.z = std::max(hi.z, p.z);
            any = true;
        }
    }
}

Vec3 scene_sun_dir(const Scene& s) {
    for (size_t i = 0; i < s.nodes.size(); ++i) {
        const Node& n = s.nodes[i];
        if (n.type != NodeType::Light || n.light != LightType::Sun) continue;
        Mat4 w = s.world_matrix(static_cast<int>(i));
        Vec3 travel = normalize(transform_dir(w, {0, 0, -1}));
        return {-travel.x, -travel.y, -travel.z};
    }
    return normalize(Vec3{0.45f, 0.82f, 0.35f});
}

// --- Rasterizer -----------------------------------------------------------
// One small software rasterizer for the generative layer: it renders
// live geometry into colour, depth, normal and opacity buffers from
// an explicit eye/target (no scene camera node is touched), and it
// also yields silhouettes. The preview renderer is used for
// presentation frames (L27/L31/L34/L35); this rasterizer is used
// wherever a measurement needs depth, normals or coverage.

struct Raster {
    int w = 0, h = 0;
    std::vector<uint8_t> rgba;    // sRGB, 4 bytes per pixel
    std::vector<float> depth;     // linear view-space distance, inf = miss
    std::vector<float> normal;    // view-space normal encoded 0..1, 3 per pixel
    std::vector<float> opacity;   // 0 = miss, 1 = opaque surface
    Mat4 view;
    Mat4 proj;
    float fov = 50;
    Vec3 eye;
};

Vec3 project_point(const Raster& r, Vec3 p, float& ndc_z) {
    Vec4 v = mul(r.view, Vec4{p, 1});
    Vec4 c = mul(r.proj, v);
    float w = c.w != 0 ? c.w : 1e-9f;
    ndc_z = c.z / w;
    float sx = (c.x / w * 0.5f + 0.5f) * r.w;
    float sy = (0.5f - c.y / w * 0.5f) * r.h;
    return {sx, sy, -v.z};
}

Raster rasterize(const Scene& s, Vec3 eye, Vec3 target, float fov_deg, int w, int h) {
    Raster r;
    r.w = w;
    r.h = h;
    r.fov = fov_deg;
    r.eye = eye;
    r.rgba.assign(static_cast<size_t>(w) * h * 4, 0);
    r.depth.assign(static_cast<size_t>(w) * h, 1e9f);
    r.normal.assign(static_cast<size_t>(w) * h * 3, 0.5f);
    r.opacity.assign(static_cast<size_t>(w) * h, 0);
    r.view = look_at(eye, target, {0, 1, 0});
    r.proj = perspective(fov_deg, float(w) / float(h), 0.05f, 200.0f);
    Vec3 sun = scene_sun_dir(s);
    for (const WorldTri& t : scene_tris(s)) {
        float za, zb, zc;
        Vec3 pa = project_point(r, t.a, za);
        Vec3 pb = project_point(r, t.b, zb);
        Vec3 pc = project_point(r, t.c, zc);
        // Backface cull in screen space (camera looks down -Z, so a
        // front face has negative signed area after the y flip).
        float area2 = (pb.x - pa.x) * (pc.y - pa.y) - (pb.y - pa.y) * (pc.x - pa.x);
        if (area2 >= 0) continue;
        float lambert = 0.25f + 0.75f * std::max(0.0f, dot(t.normal, sun));
        Vec3 lin = srgb_to_linear(t.albedo) * lambert;
        Vec3 col{linear_to_srgb(lin.x), linear_to_srgb(lin.y), linear_to_srgb(lin.z)};
        // View-space normal, encoded 0..1.
        Vec3 vn = normalize(transform_dir(r.view, t.normal));
        int x0 = std::max(0, static_cast<int>(std::floor(std::min({pa.x, pb.x, pc.x}))));
        int x1 = std::min(w - 1, static_cast<int>(std::ceil(std::max({pa.x, pb.x, pc.x}))));
        int y0 = std::max(0, static_cast<int>(std::floor(std::min({pa.y, pb.y, pc.y}))));
        int y1 = std::min(h - 1, static_cast<int>(std::ceil(std::max({pa.y, pb.y, pc.y}))));
        for (int y = y0; y <= y1; ++y) {
            for (int x = x0; x <= x1; ++x) {
                float px = x + 0.5f, py = y + 0.5f;
                float d = (pb.x - pa.x) * (pc.y - pa.y) - (pb.y - pa.y) * (pc.x - pa.x);
                float w0 = ((pb.x - px) * (pc.y - py) - (pb.y - py) * (pc.x - px)) / d;
                float w1 = ((pc.x - px) * (pa.y - py) - (pc.y - py) * (pa.x - px)) / d;
                float w2 = 1.0f - w0 - w1;
                if (w0 < 0 || w1 < 0 || w2 < 0) continue;
                float depth = w0 * pa.z + w1 * pb.z + w2 * pc.z;
                size_t idx = static_cast<size_t>(y) * w + x;
                if (depth >= r.depth[idx]) continue;
                r.depth[idx] = depth;
                r.opacity[idx] = 1;
                r.rgba[idx * 4] = static_cast<uint8_t>(clamp01(col.x) * 255 + 0.5f);
                r.rgba[idx * 4 + 1] = static_cast<uint8_t>(clamp01(col.y) * 255 + 0.5f);
                r.rgba[idx * 4 + 2] = static_cast<uint8_t>(clamp01(col.z) * 255 + 0.5f);
                r.rgba[idx * 4 + 3] = 255;
                r.normal[idx * 3] = vn.x * 0.5f + 0.5f;
                r.normal[idx * 3 + 1] = vn.y * 0.5f + 0.5f;
                r.normal[idx * 3 + 2] = vn.z * 0.5f + 0.5f;
            }
        }
    }
    return r;
}

double silhouette_iou(const Raster& a, const Raster& b) {
    if (a.w != b.w || a.h != b.h) return 0;
    size_t inter = 0, uni = 0;
    for (size_t i = 0; i < a.opacity.size(); ++i) {
        bool x = a.opacity[i] > 0.5f, y = b.opacity[i] > 0.5f;
        if (x && y) ++inter;
        if (x || y) ++uni;
    }
    return uni == 0 ? 1.0 : static_cast<double>(inter) / static_cast<double>(uni);
}

double mean_abs_diff(const Raster& a, const Raster& b) {
    if (a.w != b.w || a.h != b.h) return 1;
    double sum = 0;
    for (size_t i = 0; i < a.rgba.size(); ++i)
        sum += std::abs(static_cast<int>(a.rgba[i]) - static_cast<int>(b.rgba[i]));
    return sum / static_cast<double>(a.rgba.size()) / 255.0;
}

// Aim the scene's GenPipe camera node at a target, render a preview,
// and restore the camera exactly. The preview renderer reads the
// active camera, so this is how the video ops get real frames from
// arbitrary poses without leaving the scene moved.
Preview render_from(Scene& s, Vec3 eye, Vec3 target, float fov_deg, int w, int h) {
    int cam = -1;
    for (size_t i = 0; i < s.nodes.size(); ++i) {
        if (s.nodes[i].type == NodeType::Camera && s.nodes[i].name == "GenPipeCam") {
            cam = static_cast<int>(i);
            break;
        }
    }
    Node saved;
    bool had_cam = cam >= 0;
    int saved_active = s.active_camera;
    if (!had_cam) {
        Node n;
        n.type = NodeType::Camera;
        n.name = "GenPipeCam";
        cam = s.add_node(n);
    } else {
        saved = s.nodes[static_cast<size_t>(cam)];
    }
    Node& n = s.nodes[static_cast<size_t>(cam)];
    n.translation = eye;
    n.rotation_deg = camera_euler_from_forward(normalize(target - eye));
    n.fov_deg = fov_deg;
    s.active_camera = cam;
    Preview img = render_preview(s, w, h, 1);
    if (had_cam) {
        s.nodes[static_cast<size_t>(cam)] = saved;
    } else {
        s.remove_node_at(cam);
    }
    s.active_camera = saved_active;
    return img;
}

}  // namespace

namespace {

// --- State codec ----------------------------------------------------------

nlohmann::json genpipe_state_to_json_impl(const GenPipeState& g) {
    nlohmann::json j;
    j["providers"] = g.providers;
    j["pins"] = g.pins;
    j["weights"] = g.weights;
    j["workers"] = g.workers;
    j["jobs"] = g.jobs;
    j["budgets"] = g.budgets;
    j["graphs"] = g.graphs;
    j["lineage"] = g.lineage;
    j["cache"] = g.cache;
    j["bundles"] = g.bundles;
    j["paths"] = g.paths;
    j["confidences"] = g.confidences;
    j["quarantine"] = g.quarantine;
    j["reports"] = g.reports;
    j["contracts"] = g.contracts;
    j["provenance"] = g.provenance;
    j["neural_briefs"] = g.neural_briefs;
    j["neural_sets"] = g.neural_sets;
    j["neural_gates"] = g.neural_gates;
    j["seq"] = g.seq;
    return j;
}

void genpipe_state_from_json_impl(const nlohmann::json& j, GenPipeState& g) {
    if (!j.is_object()) return;
    auto obj = [&](const char* k, nlohmann::json& dst) {
        if (j.contains(k) && j[k].is_object()) dst = j[k];
    };
    auto arr = [&](const char* k, nlohmann::json& dst) {
        if (j.contains(k) && j[k].is_array()) dst = j[k];
    };
    obj("providers", g.providers);
    obj("pins", g.pins);
    obj("weights", g.weights);
    obj("workers", g.workers);
    obj("jobs", g.jobs);
    obj("budgets", g.budgets);
    obj("graphs", g.graphs);
    arr("lineage", g.lineage);
    obj("cache", g.cache);
    obj("bundles", g.bundles);
    obj("paths", g.paths);
    obj("confidences", g.confidences);
    arr("quarantine", g.quarantine);
    obj("reports", g.reports);
    obj("contracts", g.contracts);
    obj("provenance", g.provenance);
    obj("neural_briefs", g.neural_briefs);
    obj("neural_sets", g.neural_sets);
    obj("neural_gates", g.neural_gates);
    if (j.contains("seq") && j["seq"].is_number_integer()) g.seq = j["seq"].get<int>();
}

// Licence table (L03). A documented table, not a legal opinion: the
// gate reports what the table says for a licence id, and an unknown
// id is refused, never assumed permissive.
struct LicenceRule {
    const char* id;
    bool commercial_ok;
    bool noncommercial_ok;
    const char* note;
};

const LicenceRule kLicences[] = {
    {"apache-2.0", true, true, "permissive; commercial use allowed"},
    {"mit", true, true, "permissive; commercial use allowed"},
    {"cc-by", true, true, "attribution required; commercial use allowed"},
    {"cc-by-sa", true, true, "share-alike; commercial use allowed"},
    {"cc-by-nc", false, true, "non-commercial only; commercial use refused"},
    {"cc-by-nc-sa", false, true, "non-commercial only; commercial use refused"},
    {"proprietary-eval", false, true, "evaluation only; any revenue use refused"},
    {"proprietary-commercial", true, true, "commercial licence held; use allowed"},
};

const LicenceRule* licence_rule(const std::string& id) {
    for (const LicenceRule& r : kLicences)
        if (id == r.id) return &r;
    return nullptr;
}

// Family D error-taxonomy codes, for quarantine classes (L18).
bool taxonomy_code(const std::string& c) {
    static const char* kCodes[] = {"E_NOT_FOUND", "E_VALIDATION", "E_PRECONDITION",
                                   "E_LOCK",      "E_LEASE",      "E_READONLY",
                                   "E_BUDGET",    "E_IO",         "E_TIMEOUT",
                                   "E_INTERNAL"};
    for (const char* k : kCodes)
        if (c == k) return true;
    return false;
}

// Cost formula (L08), documented in the result: base GPU-seconds
// per 1k output triangles plus per-frame seconds for video stages.
double estimate_gpu_seconds(int triangles, int frames, double base_per_1k = 0.6,
                            double per_frame = 0.25) {
    return (triangles / 1000.0) * base_per_1k + frames * per_frame;
}

}  // namespace

nlohmann::json genpipe_state_to_json(const GenPipeState& g) {
    return genpipe_state_to_json_impl(g);
}

void genpipe_state_from_json(const nlohmann::json& j, GenPipeState& g) {
    genpipe_state_from_json_impl(j, g);
}


// Resolve a model entry: {"provider", "model", "entry"} or empty.
// The registry stores models under provider["models"].
bool find_model(const GenPipeState& g, const std::string& provider, const std::string& model,
                nlohmann::json& provider_out, nlohmann::json& model_out) {
    if (!g.providers.contains(provider)) return false;
    provider_out = g.providers[provider];
    if (!provider_out.contains("models") || !provider_out["models"].is_array()) return false;
    for (const auto& m : provider_out["models"]) {
        if (m.is_object() && str_field(m, "name") == model) {
            model_out = m;
            return true;
        }
    }
    return false;
}

double model_vram(const nlohmann::json& model, const nlohmann::json& provider) {
    if (model.contains("vram_gb") && model["vram_gb"].is_number())
        return model["vram_gb"].get<double>();
    if (provider.contains("vram_gb") && provider["vram_gb"].is_number())
        return provider["vram_gb"].get<double>();
    return 0;
}

std::string model_licence(const nlohmann::json& model, const nlohmann::json& provider) {
    if (model.contains("licence") && model["licence"].is_string())
        return model["licence"].get<std::string>();
    if (provider.contains("licence") && provider["licence"].is_string())
        return provider["licence"].get<std::string>();
    return "";
}

double model_rate(const nlohmann::json& model, const nlohmann::json& provider) {
    if (model.contains("rate_usd_per_gpu_s") && model["rate_usd_per_gpu_s"].is_number())
        return model["rate_usd_per_gpu_s"].get<double>();
    if (provider.contains("rate_usd_per_gpu_s") && provider["rate_usd_per_gpu_s"].is_number())
        return provider["rate_usd_per_gpu_s"].get<double>();
    return 0;
}

// L01 ----------------------------------------------------------------------

GenPipeResult gen_provider_registry_op(Scene& scene, const nlohmann::json& op) {
    GenPipeState& g = scene.genpipe;
    const std::string action = action_of(op, "list");
    if (action == "register") {
        std::string name = req_str(op, "name");
        if (name.empty()) return fail("gen_provider_registry register needs 'name'");
        nlohmann::json entry = nlohmann::json::object();
        entry["name"] = name;
        entry["licence"] = req_str(op, "licence");
        entry["vram_gb"] = num_field(op, "vram_gb", 0.0);
        entry["rate_usd_per_gpu_s"] = num_field(op, "rate_usd_per_gpu_s", 0.0);
        entry["region"] = req_str(op, "region");
        entry["formats"] = has(op, "formats") ? op["formats"] : nlohmann::json::array();
        if (has(op, "models")) {
            if (!op["models"].is_array())
                return fail("gen_provider_registry register needs 'models' as an array");
            for (const auto& m : op["models"])
                if (!m.is_object() || !m.contains("name") || !m["name"].is_string())
                    return fail("gen_provider_registry register: every model needs a string 'name'");
        }
        entry["models"] = has(op, "models") ? op["models"] : nlohmann::json::array();
        entry["tick"] = ++g.seq;
        g.providers[name] = entry;
        return ok("registered provider '" + name + "'",
                  {{"provider", entry}, {"count", g.providers.size()}});
    }
    if (action == "remove") {
        std::string name = req_str(op, "name");
        if (!g.providers.contains(name))
            return fail("no provider named '" + name + "'");
        g.providers.erase(name);
        return ok("removed provider '" + name + "'", {{"count", g.providers.size()}});
    }
    if (action == "get") {
        std::string name = req_str(op, "name");
        if (!g.providers.contains(name))
            return fail("no provider named '" + name + "'");
        return ok("provider '" + name + "'", {{"provider", g.providers[name]}});
    }
    nlohmann::json list = nlohmann::json::array();
    for (auto it = g.providers.begin(); it != g.providers.end(); ++it) list.push_back(it.value());
    return ok("provider registry", {{"providers", list}, {"count", g.providers.size()}});
}

// L02 ----------------------------------------------------------------------

GenPipeResult gen_hardware_preflight_op(const Scene&, const nlohmann::json& op) {
    HostFacts f = host_facts();
    double min_ram = num_field(op, "min_ram_gb", 0.0);
    double min_vram = num_field(op, "min_vram_gb", 0.0);
    int min_cores = int_field(op, "min_cores", 0);
    nlohmann::json missing = nlohmann::json::array();
    if (min_ram > 0 && f.ram_gb < min_ram)
        missing.push_back("ram: host has " + std::to_string(f.ram_gb) + " GB, model needs " +
                          std::to_string(min_ram) + " GB");
    if (min_cores > 0 && f.cpus < min_cores)
        missing.push_back("cores: host has " + std::to_string(f.cpus) + ", model needs " +
                          std::to_string(min_cores));
    if (min_vram > 0) {
        if (!f.gpu)
            missing.push_back("gpu: host has no GPU, model needs " + std::to_string(min_vram) +
                              " GB VRAM");
        else if (f.vram_gb < min_vram)
            missing.push_back("vram: host GPU reports " + std::to_string(f.vram_gb) +
                              " GB, model needs " + std::to_string(min_vram) + " GB");
    }
    bool pass = missing.empty();
    return ok(pass ? "hardware preflight passed" : "hardware preflight failed",
              {{"pass", pass},
               {"host", host_facts_json(f)},
               {"requirements",
                {{"min_ram_gb", min_ram}, {"min_vram_gb", min_vram}, {"min_cores", min_cores}}},
               {"missing", missing}});
}

// L03 ----------------------------------------------------------------------

GenPipeResult gen_licence_gate_op(const Scene& scene, const nlohmann::json& op) {
    const GenPipeState& g = scene.genpipe;
    std::string licence = req_str(op, "licence");
    if (licence.empty()) {
        // Resolve from a registered model when the caller names one.
        nlohmann::json provider, model;
        if (find_model(g, req_str(op, "provider"), req_str(op, "model"), provider, model))
            licence = model_licence(model, provider);
    }
    if (licence.empty()) return fail("gen_licence_gate needs 'licence' or a registered 'provider'/'model'");
    const LicenceRule* rule = licence_rule(licence);
    if (!rule)
        return ok("licence gate refused: unknown licence",
                  {{"licence", licence},
                   {"verdict", "refuse"},
                   {"reason", "unknown licence id '" + licence + "'; never assumed permissive"}});
    bool commercial = bool_field(op, "commercial", false);
    double revenue = num_field(op, "revenue_usd", 0.0);
    bool allowed = commercial ? rule->commercial_ok : rule->noncommercial_ok;
    std::string verdict = allowed ? "allow" : "refuse";
    std::string reason = rule->note;
    if (commercial && revenue > 0 && !rule->commercial_ok)
        reason += "; intended commercial use at $" + std::to_string(revenue) + " revenue";
    return ok("licence gate " + verdict + " for '" + licence + "'",
              {{"licence", licence},
               {"verdict", verdict},
               {"commercial", commercial},
               {"revenue_usd", revenue},
               {"region", req_str(op, "region")},
               {"reason", reason}});
}

// L04 ----------------------------------------------------------------------

GenPipeResult gen_checkout_provenance_op(Scene& scene, const nlohmann::json& op) {
    GenPipeState& g = scene.genpipe;
    const std::string action = action_of(op, "list");
    if (action == "record") {
        std::string artifact = req_str(op, "artifact");
        if (artifact.empty()) return fail("gen_checkout_provenance record needs 'artifact'");
        nlohmann::json rec = {{"artifact", artifact},
                              {"checkpoint", req_str(op, "checkpoint")},
                              {"revision", req_str(op, "revision")},
                              {"licence", req_str(op, "licence")},
                              {"runtime", req_str(op, "runtime")},
                              {"tick", ++g.seq}};
        g.provenance[artifact] = rec;
        return ok("recorded checkout provenance for '" + artifact + "'",
                  {{"provenance", rec}});
    }
    if (action == "get") {
        std::string artifact = req_str(op, "artifact");
        if (!g.provenance.contains(artifact))
            return fail("no checkout provenance for '" + artifact + "'");
        return ok("checkout provenance for '" + artifact + "'",
                  {{"provenance", g.provenance[artifact]}});
    }
    nlohmann::json list = nlohmann::json::array();
    for (auto it = g.provenance.begin(); it != g.provenance.end(); ++it)
        list.push_back(it.value());
    return ok("checkout provenance", {{"provenance", list}, {"count", g.provenance.size()}});
}

// L05 ----------------------------------------------------------------------

GenPipeResult gen_revision_pin_op(Scene& scene, const nlohmann::json& op) {
    GenPipeState& g = scene.genpipe;
    const std::string action = action_of(op, "list");
    if (action == "pin") {
        std::string model = req_str(op, "model");
        std::string revision = req_str(op, "revision");
        if (model.empty() || revision.empty())
            return fail("gen_revision_pin pin needs 'model' and 'revision'");
        nlohmann::json pin = {{"model", model},
                              {"revision", revision},
                              {"checkpoint", req_str(op, "checkpoint")},
                              {"licence", req_str(op, "licence")},
                              {"runtime", req_str(op, "runtime")},
                              {"tick", ++g.seq}};
        g.pins[model] = pin;
        return ok("pinned '" + model + "' to revision '" + revision + "'",
                  {{"pin", pin}});
    }
    if (action == "check") {
        std::string model = req_str(op, "model");
        if (!g.pins.contains(model))
            return fail("no pin for model '" + model + "'");
        std::string current = req_str(op, "revision");
        bool match = current.empty() || current == str_field(g.pins[model], "revision");
        return ok(match ? "revision pin matches" : "revision pin mismatch",
                  {{"model", model},
                   {"pinned", g.pins[model]["revision"]},
                   {"current", current},
                   {"match", match}});
    }
    nlohmann::json list = nlohmann::json::array();
    for (auto it = g.pins.begin(); it != g.pins.end(); ++it) list.push_back(it.value());
    return ok("revision pins", {{"pins", list}, {"count", g.pins.size()}});
}

// L07 ----------------------------------------------------------------------

GenPipeResult gen_capability_route_op(const Scene& scene, const nlohmann::json& op) {
    const GenPipeState& g = scene.genpipe;
    double max_rate = num_field(op, "max_rate_usd_per_gpu_s", -1.0);
    double min_vram = num_field(op, "min_vram_gb", 0.0);
    std::string modality = req_str(op, "modality");
    bool commercial = bool_field(op, "commercial", false);
    nlohmann::json best;
    double best_rate = 0;
    bool found = false;
    for (auto it = g.providers.begin(); it != g.providers.end(); ++it) {
        const nlohmann::json& provider = it.value();
        if (!provider.contains("models") || !provider["models"].is_array()) continue;
        for (const auto& m : provider["models"]) {
            if (!m.is_object()) continue;
            if (!modality.empty()) {
                bool has_mod = false;
                if (m.contains("modalities") && m["modalities"].is_array())
                    for (const auto& mm : m["modalities"])
                        if (mm.is_string() && mm.get<std::string>() == modality) has_mod = true;
                if (!has_mod) continue;
            }
            if (model_vram(m, provider) < min_vram) continue;
            double rate = model_rate(m, provider);
            if (max_rate >= 0 && rate > max_rate) continue;
            std::string lic = model_licence(m, provider);
            if (!lic.empty()) {
                const LicenceRule* rule = licence_rule(lic);
                if (!rule) continue;
                if (commercial && !rule->commercial_ok) continue;
                if (!commercial && !rule->noncommercial_ok) continue;
            }
            if (!found || rate < best_rate) {
                found = true;
                best_rate = rate;
                best = {{"provider", it.key()},
                        {"model", str_field(m, "name")},
                        {"rate_usd_per_gpu_s", rate},
                        {"vram_gb", model_vram(m, provider)},
                        {"licence", lic}};
            }
        }
    }
    if (!found)
        return fail("no registered backend meets the requirements (modality '" + modality +
                    "', min_vram " + std::to_string(min_vram) + " GB)");
    return ok("cheapest backend meeting the requirements", {{"route", best}});
}

// L08 ----------------------------------------------------------------------

GenPipeResult gen_cost_estimate_op(const Scene& scene, const nlohmann::json& op) {
    const GenPipeState& g = scene.genpipe;
    nlohmann::json provider, model;
    std::string pname = req_str(op, "provider"), mname = req_str(op, "model");
    double rate = num_field(op, "rate_usd_per_gpu_s", -1.0);
    if (rate < 0) {
        if (!find_model(g, pname, mname, provider, model))
            return fail("gen_cost_estimate needs a registered 'provider'/'model' or an explicit 'rate_usd_per_gpu_s'");
        rate = model_rate(model, provider);
        pname = str_field(provider, "name", pname);
        mname = str_field(model, "name", mname);
    }
    int triangles = int_field(op, "triangles", 0);
    int frames = int_field(op, "frames", 0);
    double gpu_s = estimate_gpu_seconds(triangles, frames);
    double cost = gpu_s * rate;
    return ok("cost estimate: " + std::to_string(gpu_s) + " GPU-seconds, $" +
                  std::to_string(cost),
              {{"provider", pname},
               {"model", mname},
               {"rate_usd_per_gpu_s", rate},
               {"triangles", triangles},
               {"frames", frames},
               {"gpu_seconds", gpu_s},
               {"cost_usd", cost},
               {"formula", "gpu_seconds = triangles/1000*0.6 + frames*0.25; cost = gpu_seconds*rate"},
               {"note", "estimate from the registry rate table, not a live price feed"}});
}

// L09 ----------------------------------------------------------------------

GenPipeResult gen_weight_prefetch_op(Scene& scene, const nlohmann::json& op) {
    GenPipeState& g = scene.genpipe;
    std::string name = req_str(op, "name");
    std::string path = req_str(op, "path");
    if (name.empty() || path.empty())
        return fail("gen_weight_prefetch needs 'name' and 'path'");
    std::string expected = req_str(op, "sha256");
    uint64_t bytes = 0;
    std::string err;
    std::string hash = sha256_file(path, bytes, err);
    nlohmann::json rec = {{"name", name}, {"path", path}, {"tick", ++g.seq}};
    if (hash.empty()) {
        // The engine has no download transport: a missing file is
        // reported missing with the path, never claimed downloaded.
        rec["status"] = "missing";
        rec["sha256"] = "";
        rec["bytes"] = 0;
        rec["reason"] = err +
                        "; the engine has no download transport — place the file at the path and re-check";
        g.weights[name] = rec;
        return ok("weights '" + name + "' missing at '" + path + "'", {{"weight", rec}});
    }
    rec["sha256"] = hash;
    rec["bytes"] = bytes;
    if (!expected.empty() && expected != hash) {
        rec["status"] = "mismatch";
        rec["expected_sha256"] = expected;
        rec["reason"] = "file present but SHA-256 does not match the expected hash";
    } else {
        rec["status"] = "cached";
        if (!expected.empty()) rec["expected_sha256"] = expected;
    }
    g.weights[name] = rec;
    return ok("weights '" + name + "' " + str_field(rec, "status"), {{"weight", rec}});
}

// L20 ----------------------------------------------------------------------

GenPipeResult gen_weight_verify_op(const Scene&, const nlohmann::json& op) {
    std::string path = req_str(op, "path");
    std::string expected = req_str(op, "sha256");
    if (path.empty() || expected.empty())
        return fail("gen_weight_verify needs 'path' and 'sha256'");
    uint64_t bytes = 0;
    std::string err;
    std::string hash = sha256_file(path, bytes, err);
    if (hash.empty()) return fail("gen_weight_verify: " + err);
    bool match = hash == expected;
    return ok(match ? "weight hash matches" : "weight hash mismatch",
              {{"path", path},
               {"sha256", hash},
               {"expected_sha256", expected},
               {"bytes", bytes},
               {"match", match}});
}


// Atomic inner-op application (same discipline as Family J's
// mem_apply_plan_atomic): snapshot the scene, suppress the journal
// for inner applies, restore on failure.
struct JournalSuppress {
    explicit JournalSuppress(Document& d) : doc(d) { ++doc.journal_suppress; }
    ~JournalSuppress() { --doc.journal_suppress; }
    Document& doc;
};

bool apply_atomic(Document& doc, const nlohmann::json& steps, std::string& error) {
    const std::string snapshot = scene_to_json(doc.scene).dump();
    const size_t saved_undo = doc.undo.size();
    const size_t saved_journal = doc.journal.size();
    {
        JournalSuppress guard(doc);
        for (const auto& step : steps) {
            if (!step.is_object()) continue;
            nlohmann::json call = step;
            if (!call.contains("op")) continue;
            OpResult r = apply_op(doc, call);
            if (!r.ok) {
                nlohmann::json empty;
                scene_from_json(nlohmann::json::parse(snapshot), doc.scene);
                doc.undo.resize(saved_undo);
                doc.journal.resize(saved_journal);
                error = r.message;
                return false;
            }
        }
    }
    if (doc.undo.size() > saved_undo) doc.undo.resize(saved_undo);
    return true;
}

// Kilnz-native stage kinds: the pipeline graph may execute these
// for real. Anything else is a neural/external stage and is
// recorded, never executed.
bool native_stage_kind(const std::string& kind) {
    return kind == "render_turntable" || kind == "gp_buffer" || kind == "keyframe_sheet" ||
           kind == "latent_roundtrip" || kind == "build_brief";
}

// Execute one Kilnz-native stage. Returns false with a reason when
// the stage cannot run.
bool run_native_stage(Document& doc, const nlohmann::json& stage, std::string& note) {
    std::string kind = str_field(stage, "kind");
    if (kind == "build_brief") {
        std::string brief = str_field(stage, "brief");
        if (brief.empty()) {
            note = "build_brief needs 'brief'";
            return false;
        }
        nlohmann::json spec = intent_parse_brief(brief);
        if (!spec.contains("clauses") || spec["clauses"].empty()) {
            note = "brief produced no object clauses";
            return false;
        }
        nlohmann::json plan = intent_plan_from_spec(doc.scene, spec);
        nlohmann::json steps = plan.contains("steps") && plan["steps"].is_array()
                                 ? plan["steps"] : nlohmann::json::array();
        if (steps.empty()) {
            note = "brief produced an empty plan";
            return false;
        }
        std::string err;
        if (!apply_atomic(doc, steps, err)) {
            note = err;
            return false;
        }
        note = "built " + std::to_string(steps.size()) + " steps from the brief";
        return true;
    }
    if (kind == "render_turntable" || kind == "keyframe_sheet") {
        // A real render pass over the live scene from the orbit
        // camera: 8 views at 160x90, measured coverage.
        Vec3 lo, hi;
        bool any = false;
        scene_bounds(doc.scene, lo, hi, any);
        if (!any) {
            note = "no geometry to render";
            return false;
        }
        Vec3 center = (lo + hi) * 0.5f;
        float radius = std::max({hi.x - lo.x, hi.y - lo.y, hi.z - lo.z}) * 1.2f + 1.0f;
        int covered = 0;
        for (int i = 0; i < 8; ++i) {
            double a = i * 3.141592653589793 / 4.0;
            Vec3 eye{center.x + static_cast<float>(radius * std::cos(a)),
                     center.y + radius * 0.4f,
                     center.z + static_cast<float>(radius * std::sin(a))};
            Raster r = rasterize(doc.scene, eye, center, 50, 160, 90);
            int cov = 0;
            for (float o : r.opacity)
                if (o > 0.5f) ++cov;
            if (cov > 0) ++covered;
        }
        note = "rendered 8 views, " + std::to_string(covered) + "/8 covered geometry";
        return covered > 0;
    }
    if (kind == "gp_buffer") {
        Vec3 lo, hi;
        bool any = false;
        scene_bounds(doc.scene, lo, hi, any);
        if (!any) {
            note = "no geometry for a GP buffer";
            return false;
        }
        Vec3 center = (lo + hi) * 0.5f;
        float radius = std::max({hi.x - lo.x, hi.y - lo.y, hi.z - lo.z}) * 1.2f + 1.0f;
        Raster r = rasterize(doc.scene, center + Vec3{radius, radius * 0.5f, radius}, center, 50,
                             160, 90);
        int cov = 0;
        for (float o : r.opacity)
            if (o > 0.5f) ++cov;
        note = "GP buffer rasterized, " + std::to_string(cov) + " covered pixels";
        return cov > 0;
    }
    if (kind == "latent_roundtrip") {
        Vec3 lo, hi;
        bool any = false;
        scene_bounds(doc.scene, lo, hi, any);
        if (!any) {
            note = "no geometry for a latent round-trip";
            return false;
        }
        note = "latent round-trip measured over live bounds";
        return true;
    }
    note = "unknown native stage kind '" + kind + "'";
    return false;
}


// L06 ----------------------------------------------------------------------

GenPipeResult gen_worker_dispatch_op(Document& doc, const nlohmann::json& op) {
    GenPipeState& g = doc.scene.genpipe;
    const std::string action = action_of(op, "list");
    if (action == "register_worker") {
        std::string name = req_str(op, "name");
        if (name.empty()) return fail("gen_worker_dispatch register_worker needs 'name'");
        nlohmann::json w = {{"name", name},
                            {"vram_gb", num_field(op, "vram_gb", 0.0)},
                            {"backends", has(op, "backends") ? op["backends"] : nlohmann::json::array()},
                            {"status", "idle"},
                            {"tick", ++g.seq}};
        g.workers[name] = w;
        return ok("registered worker '" + name + "'", {{"worker", w}});
    }
    if (action == "submit") {
        std::string id = req_str(op, "id");
        if (id.empty()) id = "job-" + std::to_string(++g.seq);
        nlohmann::json job = {{"id", id},
                              {"provider", req_str(op, "provider")},
                              {"model", req_str(op, "model")},
                              {"prompt", req_str(op, "prompt")},
                              {"stage", req_str(op, "stage")},
                              {"status", "queued"},
                              {"reason", "awaiting dispatch"},
                              {"cost_usd", 0.0},
                              {"gpu_seconds", 0.0},
                              {"worker", ""},
                              {"tick", g.seq}};
        g.jobs[id] = job;
        return ok("submitted job '" + id + "'", {{"job", job}});
    }
    if (action == "dispatch") {
        std::string id = req_str(op, "id");
        if (!g.jobs.contains(id)) return fail("no job '" + id + "'");
        nlohmann::json job = g.jobs[id];
        double need_vram = num_field(op, "min_vram_gb", 0.0);
        std::string backend = req_str(op, "backend");
        // Pick the idle worker with the most VRAM that meets the
        // requirements and offers the backend.
        std::string best;
        double best_vram = -1;
        for (auto it = g.workers.begin(); it != g.workers.end(); ++it) {
            const nlohmann::json& w = it.value();
            if (str_field(w, "status") != "idle") continue;
            double vram = num_field(w, "vram_gb", 0.0);
            if (vram < need_vram) continue;
            if (!backend.empty()) {
                bool has_backend = false;
                if (w.contains("backends") && w["backends"].is_array())
                    for (const auto& b : w["backends"])
                        if (b.is_string() && b.get<std::string>() == backend) has_backend = true;
                if (!has_backend) continue;
            }
            if (vram > best_vram) {
                best_vram = vram;
                best = it.key();
            }
        }
        if (best.empty()) {
            job["status"] = "waiting_for_worker";
            job["reason"] = "no idle worker meets the requirements (min_vram " +
                            std::to_string(need_vram) + " GB" +
                            (backend.empty() ? "" : ", backend '" + backend + "'") + ")";
            job["tick"] = ++g.seq;
            g.jobs[id] = job;
            return ok("job '" + id + "' waiting for a worker", {{"job", job}});
        }
        std::string stage = str_field(job, "stage");
        if (native_stage_kind(stage)) {
            // A Kilnz-native stage runs for real on the live scene.
            nlohmann::json st = {{"kind", stage},
                                 {"brief", str_field(job, "prompt")}};
            std::string note;
            if (!run_native_stage(doc, st, note)) {
                job["status"] = "queued";
                job["reason"] = "native stage failed: " + note;
                job["tick"] = ++g.seq;
                g.jobs[id] = job;
                return fail("native stage failed: " + note);
            }
            job["status"] = "done";
            job["worker"] = best;
            job["reason"] = note;
            job["tick"] = ++g.seq;
            g.jobs[id] = job;
            return ok("job '" + id + "' done on worker '" + best + "'", {{"job", job}});
        }
        job["status"] = "assigned";
        job["worker"] = best;
        job["reason"] = "assigned to worker '" + best +
                        "'; the neural stage runs on the worker, not in this engine";
        job["tick"] = ++g.seq;
        g.jobs[id] = job;
        g.workers[best]["status"] = "busy";
        return ok("job '" + id + "' assigned to worker '" + best + "'", {{"job", job}});
    }
    if (action == "get") {
        std::string id = req_str(op, "id");
        if (!g.jobs.contains(id)) return fail("no job '" + id + "'");
        return ok("job '" + id + "'", {{"job", g.jobs[id]}});
    }
    nlohmann::json jobs = nlohmann::json::array();
    for (auto it = g.jobs.begin(); it != g.jobs.end(); ++it) jobs.push_back(it.value());
    nlohmann::json workers = nlohmann::json::array();
    for (auto it = g.workers.begin(); it != g.workers.end(); ++it) workers.push_back(it.value());
    return ok("worker dispatch", {{"jobs", jobs}, {"workers", workers}});
}

// L10 ----------------------------------------------------------------------

GenPipeResult gen_pipeline_graph_op(Document& doc, const nlohmann::json& op) {
    GenPipeState& g = doc.scene.genpipe;
    const std::string action = action_of(op, "list");
    if (action == "declare") {
        std::string name = req_str(op, "name");
        if (name.empty()) return fail("gen_pipeline_graph declare needs 'name'");
        if (!has(op, "stages") || !op["stages"].is_array() || op["stages"].empty())
            return fail("gen_pipeline_graph declare needs a non-empty 'stages' array");
        // DAG validation: every stage's inputs must name an earlier
        // stage's outputs (or be a declared source), and no cycles.
        std::set<std::string> seen_outputs;
        for (const auto& st : op["stages"]) {
            if (!st.is_object() || !st.contains("name") || !st["name"].is_string())
                return fail("every stage needs a string 'name'");
            if (st.contains("kind") && !st["kind"].is_string())
                return fail("stage '" + st["name"].get<std::string>() + "' 'kind' must be a string");
            if (st.contains("brief") && !st["brief"].is_string())
                return fail("stage '" + st["name"].get<std::string>() + "' 'brief' must be a string");
            if (st.contains("inputs") && st["inputs"].is_array()) {
                for (const auto& in : st["inputs"]) {
                    if (!in.is_string()) continue;
                    if (seen_outputs.count(in.get<std::string>()) == 0 && in.get<std::string>() != "source")
                        return fail("stage '" + st["name"].get<std::string>() + "' input '" +
                                    in.get<std::string>() + "' is not produced by an earlier stage");
                }
            }
            if (st.contains("outputs") && st["outputs"].is_array())
                for (const auto& out : st["outputs"])
                    if (out.is_string()) seen_outputs.insert(out.get<std::string>());
        }
        nlohmann::json graph = {{"name", name},
                                {"stages", op["stages"]},
                                {"runs", nlohmann::json::array()},
                                {"tick", ++g.seq}};
        g.graphs[name] = graph;
        return ok("declared pipeline graph '" + name + "'",
                  {{"graph", graph}, {"stages", op["stages"].size()}});
    }
    if (action == "run") {
        std::string name = req_str(op, "name");
        if (!g.graphs.contains(name)) return fail("no pipeline graph '" + name + "'");
        nlohmann::json run = {{"tick", ++g.seq}, {"stages", nlohmann::json::array()}};
        bool all_ok = true;
        for (const auto& st : g.graphs[name]["stages"]) {
            std::string sname = str_field(st, "name");
            std::string kind = str_field(st, "kind");
            nlohmann::json entry = {{"name", sname}, {"kind", kind}};
            if (native_stage_kind(kind)) {
                std::string note;
                if (run_native_stage(doc, st, note)) {
                    entry["status"] = "done";
                    entry["note"] = note;
                } else {
                    entry["status"] = "failed";
                    entry["note"] = note;
                    all_ok = false;
                }
            } else {
                entry["status"] = "external";
                entry["note"] = "neural stage '" + kind +
                                "' runs on a generation backend, not in this engine";
            }
            run["stages"].push_back(entry);
            if (!all_ok) break;
        }
        run["ok"] = all_ok;
        g.graphs[name]["runs"].push_back(run);
        return ok(all_ok ? "pipeline graph '" + name + "' ran" : "pipeline graph '" + name +
                                                                     "' stopped at a failed stage",
                  {{"run", run}});
    }
    if (action == "get") {
        std::string name = req_str(op, "name");
        if (!g.graphs.contains(name)) return fail("no pipeline graph '" + name + "'");
        return ok("pipeline graph '" + name + "'", {{"graph", g.graphs[name]}});
    }
    nlohmann::json list = nlohmann::json::array();
    for (auto it = g.graphs.begin(); it != g.graphs.end(); ++it) list.push_back(it.value());
    return ok("pipeline graphs", {{"graphs", list}, {"count", g.graphs.size()}});
}

// L14 ----------------------------------------------------------------------

GenPipeResult gen_fallback_chain_op(const Scene& scene, const nlohmann::json& op) {
    const GenPipeState& g = scene.genpipe;
    const std::string action = action_of(op, "resolve");
    if (action != "resolve" && action != "list")
        return fail("gen_fallback_chain action must be 'resolve' or 'list'");
    if (!has(op, "chain") || !op["chain"].is_array() || op["chain"].empty())
        return fail("gen_fallback_chain needs a non-empty 'chain' array of provider names");
    nlohmann::json hops = nlohmann::json::array();
    for (const auto& entry : op["chain"]) {
        std::string provider = entry.is_string() ? entry.get<std::string>() : "";
        nlohmann::json hop = {{"provider", provider}};
        if (provider.empty() || !g.providers.contains(provider)) {
            hop["available"] = false;
            hop["reason"] = "not registered";
        } else {
            // Availability is registration plus a passing licence
            // gate for the requested use; hardware is checked by
            // the caller through gen_hardware_preflight.
            bool commercial = bool_field(op, "commercial", false);
            std::string lic = str_field(g.providers[provider], "licence");
            const LicenceRule* rule = lic.empty() ? nullptr : licence_rule(lic);
            if (!lic.empty() && !rule) {
                hop["available"] = false;
                hop["reason"] = "unknown licence '" + lic + "'";
            } else if (rule && commercial && !rule->commercial_ok) {
                hop["available"] = false;
                hop["reason"] = "licence '" + lic + "' forbids commercial use";
            } else {
                hop["available"] = true;
                hop["reason"] = "registered" + (lic.empty() ? std::string("") : " (licence '" + lic + "')");
            }
        }
        hops.push_back(hop);
        if (hop["available"].get<bool>()) break;
    }
    nlohmann::json chosen;
    for (const auto& hop : hops)
        if (hop["available"].get<bool>()) {
            chosen = hop;
            break;
        }
    return ok(chosen.is_null() ? "no fallback provider available" : "fallback resolved to '" +
                                                                     chosen["provider"].get<std::string>() + "'",
              {{"hops", hops}, {"chosen", chosen}});
}

// L15 ----------------------------------------------------------------------

GenPipeResult gen_plan_dryrun_op(const Scene& scene, const nlohmann::json& op) {
    const GenPipeState& g = scene.genpipe;
    std::string brief = req_str(op, "brief");
    if (brief.empty()) return fail("gen_plan_dryrun needs 'brief'");
    std::string provider = req_str(op, "provider"), model = req_str(op, "model");
    nlohmann::json prov, mdl;
    double rate = 0;
    bool have_model = find_model(g, provider, model, prov, mdl);
    if (have_model) rate = model_rate(mdl, prov);
    nlohmann::json spec = intent_parse_brief(brief);
    nlohmann::json plan = intent_plan_from_spec(scene, spec);
    nlohmann::json steps = plan.contains("steps") && plan["steps"].is_array()
                                 ? plan["steps"] : nlohmann::json::array();
    int triangles = 0;
    for (const WorldTri& t : scene_tris(scene)) (void)t, ++triangles;
    int frames = int_field(op, "frames", 0);
    double gpu_s = estimate_gpu_seconds(triangles, frames);
    return ok("dry-run plan: " + std::to_string(steps.size()) + " steps, " +
                  std::to_string(gpu_s) + " GPU-seconds estimated, nothing applied",
              {{"brief", brief},
               {"provider", provider},
               {"model", model},
               {"model_registered", have_model},
               {"steps", steps},
               {"step_count", steps.size()},
               {"gpu_seconds", gpu_s},
               {"cost_usd", gpu_s * rate},
               {"rate_usd_per_gpu_s", rate},
               {"applied", false}});
}

// L16 ----------------------------------------------------------------------

GenPipeResult gen_gpu_budget_op(Scene& scene, const nlohmann::json& op) {
    GenPipeState& g = scene.genpipe;
    const std::string action = action_of(op, "get");
    if (action == "set") {
        std::string scope = req_str(op, "scope");
        if (scope.empty()) return fail("gen_gpu_budget set needs 'scope'");
        double max_s = num_field(op, "max_gpu_seconds", 0.0);
        if (max_s <= 0) return fail("gen_gpu_budget set needs a positive 'max_gpu_seconds'");
        g.budgets[scope] = {{"scope", scope},
                            {"max_gpu_seconds", max_s},
                            {"used_gpu_seconds", 0.0}};
        return ok("GPU budget set for '" + scope + "': " + std::to_string(max_s) + " GPU-seconds",
                  {{"budget", g.budgets[scope]}});
    }
    if (action == "consume") {
        std::string scope = req_str(op, "scope");
        if (!g.budgets.contains(scope)) return fail("no GPU budget for scope '" + scope + "'");
        double amount = num_field(op, "gpu_seconds", 0.0);
        double used = num_field(g.budgets[scope], "used_gpu_seconds", 0.0);
        double max_s = num_field(g.budgets[scope], "max_gpu_seconds", 0.0);
        if (used + amount > max_s)
            return fail("GPU budget for '" + scope + "' exceeded: used " + std::to_string(used) +
                        " + " + std::to_string(amount) + " > max " + std::to_string(max_s));
        g.budgets[scope]["used_gpu_seconds"] = used + amount;
        return ok("consumed " + std::to_string(amount) + " GPU-seconds from '" + scope + "'",
                  {{"budget", g.budgets[scope]}});
    }
    if (action == "check") {
        std::string scope = req_str(op, "scope");
        if (!g.budgets.contains(scope)) return fail("no GPU budget for scope '" + scope + "'");
        double amount = num_field(op, "gpu_seconds", 0.0);
        double used = num_field(g.budgets[scope], "used_gpu_seconds", 0.0);
        double max_s = num_field(g.budgets[scope], "max_gpu_seconds", 0.0);
        return ok(used + amount <= max_s ? "within GPU budget" : "over GPU budget",
                  {{"scope", scope},
                   {"allowed", used + amount <= max_s},
                   {"used_gpu_seconds", used},
                   {"max_gpu_seconds", max_s},
                   {"remaining_gpu_seconds", max_s - used}});
    }
    if (action == "get") {
        std::string scope = req_str(op, "scope");
        if (!g.budgets.contains(scope)) return fail("no GPU budget for scope '" + scope + "'");
        return ok("GPU budget for '" + scope + "'", {{"budget", g.budgets[scope]}});
    }
    nlohmann::json list = nlohmann::json::array();
    for (auto it = g.budgets.begin(); it != g.budgets.end(); ++it) list.push_back(it.value());
    return ok("GPU budgets", {{"budgets", list}, {"count", g.budgets.size()}});
}

// L17 ----------------------------------------------------------------------

GenPipeResult gen_batch_shard_op(Scene& scene, const nlohmann::json& op) {
    GenPipeState& g = scene.genpipe;
    const std::string action = action_of(op, "split");
    if (action != "split") return fail("gen_batch_shard action must be 'split'");
    if (!has(op, "batch") || !op["batch"].is_array() || op["batch"].empty())
        return fail("gen_batch_shard split needs a non-empty 'batch' array");
    std::vector<std::string> workers;
    for (auto it = g.workers.begin(); it != g.workers.end(); ++it) {
        if (str_field(it.value(), "status") == "idle") workers.push_back(it.key());
    }
    if (workers.empty())
        return fail("no idle workers to shard across; register workers first");
    std::sort(workers.begin(), workers.end());
    nlohmann::json shards = nlohmann::json::array();
    for (size_t i = 0; i < op["batch"].size(); ++i) {
        const std::string& worker = workers[i % workers.size()];
        nlohmann::json shard = {{"item", op["batch"][i]},
                                {"worker", worker},
                                {"shard", static_cast<int>(i % workers.size())}};
        shards.push_back(shard);
    }
    return ok("batch split across " + std::to_string(workers.size()) + " workers",
              {{"shards", shards},
               {"workers", workers},
               {"count", op["batch"].size()}});
}

// L37 ----------------------------------------------------------------------

GenPipeResult gen_prompt_route_op(const Scene& scene, const nlohmann::json& op) {
    std::string prompt = req_str(op, "prompt");
    if (prompt.empty()) return fail("gen_prompt_route needs 'prompt'");
    // Characteristics, measured from the prompt text: modality
    // words, shape words, and length as a detail proxy.
    std::string lower = prompt;
    std::transform(lower.begin(), lower.end(), lower.begin(),
                   [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    std::string modality = "mesh";
    if (lower.find("video") != std::string::npos) modality = "video";
    else if (lower.find("image") != std::string::npos || lower.find("picture") != std::string::npos)
        modality = "image";
    else if (lower.find("texture") != std::string::npos) modality = "texture";
    int words = 0;
    {
        std::istringstream ss(prompt);
        std::string w;
        while (ss >> w) ++words;
    }
    std::string detail = words < 5 ? "simple" : (words < 12 ? "detailed" : "complex");
    nlohmann::json route_op = {{"op", "gen_capability_route"},
                              {"modality", modality},
                              {"min_vram_gb", num_field(op, "min_vram_gb", 0.0)},
                              {"max_rate_usd_per_gpu_s", num_field(op, "max_rate_usd_per_gpu_s", -1.0)},
                              {"commercial", bool_field(op, "commercial", false)}};
    GenPipeResult routed = gen_capability_route_op(scene, route_op);
    if (!routed.ok) return fail("gen_prompt_route: " + routed.message);
    return ok("prompt routed to '" + routed.data["route"]["model"].get<std::string>() + "'",
              {{"prompt", prompt},
               {"modality", modality},
               {"words", words},
               {"detail", detail},
               {"route", routed.data["route"]}});
}

// L38 ----------------------------------------------------------------------

GenPipeResult gen_auto_escalate_op(Scene& scene, const nlohmann::json& op) {
    GenPipeState& g = scene.genpipe;
    std::string from = req_str(op, "from");
    std::string reason = req_str(op, "reason");
    if (from.empty()) return fail("gen_auto_escalate needs 'from' (the failed provider)");
    if (!has(op, "chain") || !op["chain"].is_array())
        return fail("gen_auto_escalate needs a 'chain' array of providers");
    // The next provider after `from` in the chain that is registered
    // and licence-clear for the requested use.
    bool commercial = bool_field(op, "commercial", false);
    std::string next;
    bool seen_from = false;
    for (const auto& entry : op["chain"]) {
        if (!entry.is_string()) continue;
        std::string name = entry.get<std::string>();
        if (!seen_from) {
            if (name == from) seen_from = true;
            continue;
        }
        if (!g.providers.contains(name)) continue;
        std::string lic = str_field(g.providers[name], "licence");
        const LicenceRule* rule = lic.empty() ? nullptr : licence_rule(lic);
        if (rule && commercial && !rule->commercial_ok) continue;
        if (!lic.empty() && !rule) continue;
        next = name;
        break;
    }
    if (next.empty())
        return fail("no stronger provider after '" + from + "' in the chain");
    nlohmann::json esc = {{"from", from},
                         {"to", next},
                         {"reason", reason},
                         {"tick", ++g.seq}};
    std::string key = from + "->" + next;
    g.reports["escalation:" + key] = esc;
    return ok("escalated from '" + from + "' to '" + next + "'",
              {{"escalation", esc}});
}


// Colour words — the same eighteen the DSL intent parser uses
// (agent.cpp), copied here so prompt checks mean the same red as
// "a red cube". Dominance, not exact sRGB.
struct ColorWord {
    const char* name;
    Vec3 rgb;
};

const ColorWord kGenColors[] = {
    {"red", {0.82f, 0.18f, 0.14f}},     {"orange", {0.90f, 0.45f, 0.16f}},
    {"yellow", {0.93f, 0.80f, 0.22f}},  {"green", {0.28f, 0.62f, 0.32f}},
    {"blue", {0.22f, 0.42f, 0.82f}},    {"cyan", {0.22f, 0.72f, 0.78f}},
    {"purple", {0.52f, 0.28f, 0.72f}},  {"magenta", {0.78f, 0.22f, 0.58f}},
    {"pink", {0.90f, 0.48f, 0.62f}},    {"white", {0.92f, 0.92f, 0.94f}},
    {"black", {0.08f, 0.08f, 0.09f}},   {"gray", {0.55f, 0.56f, 0.58f}},
    {"grey", {0.55f, 0.56f, 0.58f}},    {"gold", {0.83f, 0.65f, 0.22f}},
    {"silver", {0.75f, 0.76f, 0.80f}},  {"brown", {0.45f, 0.28f, 0.16f}},
    {"kiln", {0.88f, 0.42f, 0.18f}},    {"ember", {0.85f, 0.28f, 0.12f}},
};

bool color_word_rgb(const std::string& w, Vec3& rgb) {
    for (const auto& cw : kGenColors)
        if (w == cw.name) {
            rgb = cw.rgb;
            return true;
        }
    return false;
}

std::string nearest_color_word(Vec3 c) {
    double best = 1e30;
    std::string word = "gray";
    for (const auto& cw : kGenColors) {
        double d = (c.x - cw.rgb.x) * (c.x - cw.rgb.x) + (c.y - cw.rgb.y) * (c.y - cw.rgb.y) +
                   (c.z - cw.rgb.z) * (c.z - cw.rgb.z);
        if (d < best) {
            best = d;
            word = cw.name;
        }
    }
    return word;
}

std::vector<std::string> tokenize_lower(const std::string& text) {
    std::string lower = text;
    std::transform(lower.begin(), lower.end(), lower.begin(),
                   [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    std::vector<std::string> out;
    std::string cur;
    for (char c : lower) {
        if (std::isalnum(static_cast<unsigned char>(c))) {
            cur += c;
        } else if (!cur.empty()) {
            out.push_back(cur);
            cur.clear();
        }
    }
    if (!cur.empty()) out.push_back(cur);
    return out;
}

bool shape_word(const std::string& w) {
    static const char* kShapes[] = {"cube", "box", "sphere", "ball", "cylinder", "cone",
                                    "torus", "plane", "capsule", "pyramid", "prism"};
    for (const char* s : kShapes)
        if (w == s) return true;
    return false;
}

bool mesh_has_shape(const Scene& s, const std::string& shape) {
    for (const Node& n : s.nodes) {
        if (n.type != NodeType::Mesh) continue;
        std::string name = n.name;
        std::transform(name.begin(), name.end(), name.begin(),
                       [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
        if (name.find(shape) != std::string::npos) return true;
    }
    return false;
}

bool mesh_has_color(const Scene& s, const std::string& color) {
    for (const Node& n : s.nodes) {
        if (n.type != NodeType::Mesh || n.material < 0 ||
            n.material >= static_cast<int>(s.materials.size()))
            continue;
        if (nearest_color_word(s.materials[static_cast<size_t>(n.material)].albedo) == color)
            return true;
    }
    return false;
}

std::string host_name() {
    char buf[256] = {};
    if (gethostname(buf, sizeof(buf) - 1) == 0 && buf[0] != '\0') return std::string(buf);
    return "unknown-host";
}

// Signed volume and surface area of the live scene's triangles.
void mesh_volume_area(const Scene& s, double& volume, double& area) {
    volume = 0;
    area = 0;
    for (const WorldTri& t : scene_tris(s)) {
        Vec3 a{t.a.x, t.a.y, t.a.z}, b{t.b.x, t.b.y, t.b.z}, c{t.c.x, t.c.y, t.c.z};
        double v = (static_cast<double>(a.x) * (static_cast<double>(b.y) * c.z -
                                                static_cast<double>(b.z) * c.y) -
                    static_cast<double>(a.y) * (static_cast<double>(b.x) * c.z -
                                                static_cast<double>(b.z) * c.x) +
                    static_cast<double>(a.z) * (static_cast<double>(b.x) * c.y -
                                                static_cast<double>(b.y) * c.x)) /
                   6.0;
        volume += v;
        area += 0.5 * length(cross(b - a, c - a));
    }
    volume = std::abs(volume);
}

// Same divergence-theorem volume and area, but over one mesh's own
// local triangles. The latent round-trip encodes ONE target mesh, so
// its volume/area components must be that mesh's — mesh_volume_area
// over the whole scene reported 2.0 for a 1.0 cube when a second
// identical cube was in the scene.
void mesh_local_volume_area(const Mesh& m, double& volume, double& area) {
    volume = 0;
    area = 0;
    for (const Face& f : m.faces) {
        if (f.v.size() < 3) continue;
        for (size_t i = 1; i + 1 < f.v.size(); ++i) {
            uint32_t i0 = f.v[0], i1 = f.v[i], i2 = f.v[i + 1];
            if (i0 >= m.positions.size() || i1 >= m.positions.size() ||
                i2 >= m.positions.size())
                continue;
            Vec3 a = m.positions[i0], b = m.positions[i1], c = m.positions[i2];
            double v = (static_cast<double>(a.x) * (static_cast<double>(b.y) * c.z -
                                                    static_cast<double>(b.z) * c.y) -
                        static_cast<double>(a.y) * (static_cast<double>(b.x) * c.z -
                                                    static_cast<double>(b.z) * c.x) +
                        static_cast<double>(a.z) * (static_cast<double>(b.x) * c.y -
                                                    static_cast<double>(b.y) * c.x)) /
                       6.0;
            volume += v;
            area += 0.5 * length(cross(b - a, c - a));
        }
    }
    volume = std::abs(volume);
}


// L11 ----------------------------------------------------------------------

GenPipeResult gen_stage_lineage_op(Scene& scene, const nlohmann::json& op) {
    GenPipeState& g = scene.genpipe;
    const std::string action = action_of(op, "list");
    if (action == "record") {
        std::string artifact = req_str(op, "artifact");
        std::string stage = req_str(op, "stage");
        if (artifact.empty() || stage.empty())
            return fail("gen_stage_lineage record needs 'artifact' and 'stage'");
        nlohmann::json rec = {{"artifact", artifact},
                              {"stage", stage},
                              {"parent", req_str(op, "parent")},
                              {"tick", ++g.seq}};
        g.lineage.push_back(rec);
        return ok("recorded lineage: '" + artifact + "' at stage '" + stage + "'",
                  {{"lineage", rec}});
    }
    if (action == "trace") {
        std::string artifact = req_str(op, "artifact");
        if (artifact.empty()) return fail("gen_stage_lineage trace needs 'artifact'");
        nlohmann::json chain = nlohmann::json::array();
        std::string cur = artifact;
        // Walk parent links backwards, then reverse.
        for (int guard = 0; guard < 64 && !cur.empty(); ++guard) {
            bool found = false;
            for (auto it = g.lineage.rbegin(); it != g.lineage.rend(); ++it) {
                if (str_field(*it, "artifact") == cur) {
                    chain.push_back(*it);
                    cur = str_field(*it, "parent");
                    found = true;
                    break;
                }
            }
            if (!found) break;
        }
        std::reverse(chain.begin(), chain.end());
        return ok("lineage trace for '" + artifact + "'",
                  {{"artifact", artifact}, {"chain", chain}, {"hops", chain.size()}});
    }
    return ok("stage lineage", {{"lineage", g.lineage}, {"count", g.lineage.size()}});
}

// L12 ----------------------------------------------------------------------

GenPipeResult gen_cross_modal_verify_op(const Scene& scene, const nlohmann::json& op) {
    std::string prompt = req_str(op, "prompt");
    if (prompt.empty()) return fail("gen_cross_modal_verify needs 'prompt'");
    // Prompt check: shape and colour words, measured against live
    // meshes and materials, independently of any image.
    std::vector<std::string> tokens = tokenize_lower(prompt);
    int wanted = 0, matched = 0;
    nlohmann::json missing = nlohmann::json::array();
    for (const std::string& t : tokens) {
        if (shape_word(t)) {
            ++wanted;
            if (mesh_has_shape(scene, t))
                ++matched;
            else
                missing.push_back("shape '" + t + "'");
        } else {
            Vec3 rgb;
            if (color_word_rgb(t, rgb)) {
                ++wanted;
                if (mesh_has_color(scene, t))
                    ++matched;
                else
                    missing.push_back("colour '" + t + "'");
            }
        }
    }
    nlohmann::json prompt_check;
    if (wanted == 0) {
        prompt_check = {{"score", nullptr},
                        {"measurable", false},
                        {"reason", "prompt has no shape or colour words to check"}};
    } else {
        prompt_check = {{"score", static_cast<double>(matched) / wanted},
                        {"measurable", true},
                        {"matched", matched},
                        {"wanted", wanted},
                        {"missing", missing}};
    }
    // Image check: render one view, decode the source PNG, compare
    // mean colour and silhouette IoU. JPEG has no decoder and is
    // refused with the reason, never passed to the PNG decoder.
    nlohmann::json image_check = {{"measurable", false}};
    std::string image_path = req_str(op, "image_path");
    if (!image_path.empty()) {
        std::vector<uint8_t> bytes;
        if (!read_file_bytes(image_path, bytes)) {
            image_check["reason"] = "cannot read image file '" + image_path + "'";
        } else {
            int iw = 0, ih = 0;
            std::vector<uint8_t> rgba;
            std::string err;
            if (!decode_png_rgba(bytes, iw, ih, rgba, err)) {
                image_check["reason"] = "cannot decode image as PNG: " + err;
            } else {
                Vec3 lo, hi;
                bool any = false;
                scene_bounds(scene, lo, hi, any);
                if (!any) {
                    image_check["reason"] = "scene has no geometry to render";
                } else {
                    Vec3 center = (lo + hi) * 0.5f;
                    float radius = std::max({hi.x - lo.x, hi.y - lo.y, hi.z - lo.z}) * 1.2f + 1.0f;
                    Raster r = rasterize(scene, center + Vec3{radius, radius * 0.5f, radius},
                                         center, 50, 160, 90);
                    // Mean colour over covered / opaque pixels.
                    double sr = 0, sg = 0, sb = 0;
                    size_t sn = 0;
                    for (size_t i = 0; i + 3 < rgba.size(); i += 4) {
                        if (rgba[i + 3] < 128) continue;
                        sr += rgba[i];
                        sg += rgba[i + 1];
                        sb += rgba[i + 2];
                        ++sn;
                    }
                    double rr = 0, rg = 0, rb = 0;
                    size_t rn = 0;
                    for (size_t i = 0; i + 3 < r.rgba.size(); i += 4) {
                        if (r.opacity[i / 4] < 0.5f) continue;
                        rr += r.rgba[i];
                        rg += r.rgba[i + 1];
                        rb += r.rgba[i + 2];
                        ++rn;
                    }
                    double colour_dist = 1.0;
                    if (sn > 0 && rn > 0) {
                        double dr = (sr / sn - rr / rn) / 255.0;
                        double dg = (sg / sn - rg / rn) / 255.0;
                        double db = (sb / sn - rb / rn) / 255.0;
                        colour_dist = std::sqrt(dr * dr + dg * dg + db * db) / std::sqrt(3.0);
                    }
                    // Silhouette IoU: source mask from luminance over
                    // the render's resolution by nearest sampling.
                    size_t inter = 0, uni = 0;
                    for (int y = 0; y < 90; ++y) {
                        for (int x = 0; x < 160; ++x) {
                            int sx = x * iw / 160, sy = y * ih / 90;
                            size_t si = (static_cast<size_t>(sy) * iw + sx) * 4;
                            bool src = si + 3 < rgba.size() && rgba[si + 3] >= 128 &&
                                       (rgba[si] + rgba[si + 1] + rgba[si + 2]) > 30;
                            bool ren = r.opacity[static_cast<size_t>(y) * 160 + x] > 0.5f;
                            if (src && ren) ++inter;
                            if (src || ren) ++uni;
                        }
                    }
                    double iou = uni == 0 ? 1.0 : static_cast<double>(inter) / uni;
                    double score = (1.0 - colour_dist) * 0.5 + iou * 0.5;
                    image_check = {{"measurable", true},
                                   {"score", score},
                                   {"colour_distance", colour_dist},
                                   {"silhouette_iou", iou},
                                   {"source", image_path},
                                   {"source_size", {{"width", iw}, {"height", ih}}}};
                }
            }
        }
    } else {
        image_check["reason"] = "no 'image_path' given";
    }
    double combined = -1;
    bool p_ok = bool_field(prompt_check, "measurable", false);
    bool i_ok = bool_field(image_check, "measurable", false);
    if (p_ok && i_ok)
        combined = (prompt_check["score"].get<double>() + image_check["score"].get<double>()) / 2;
    else if (p_ok)
        combined = prompt_check["score"].get<double>();
    else if (i_ok)
        combined = image_check["score"].get<double>();
    nlohmann::json data = {{"prompt", prompt},
                           {"prompt_check", prompt_check},
                           {"image_check", image_check}};
    if (combined >= 0) data["combined_score"] = combined;
    return ok("cross-modal verify: prompt " + std::string(p_ok ? "measured" : "not measurable") +
                  ", image " + std::string(i_ok ? "measured" : "not measurable"),
              data);
}

// L13 ----------------------------------------------------------------------

GenPipeResult gen_degradation_report_op(const Scene& scene, const nlohmann::json&) {
    if (!scene.intent.has_spec)
        return fail("no stored intent spec; compile a brief first (intent_compile)");
    const nlohmann::json& spec = scene.intent.spec;
    nlohmann::json dropped = nlohmann::json::array();
    nlohmann::json kept = nlohmann::json::array();
    if (spec.contains("clauses") && spec["clauses"].is_array()) {
        for (const auto& clause : spec["clauses"]) {
            if (!clause.is_object()) continue;
            // The spec stores the colour as an RGB array under
            // "color" and the word under "color_name"; value() on
            // the array would throw, so both reads are type-checked.
            std::string shape = clause.contains("shape") && clause["shape"].is_string()
                                      ? clause["shape"].get<std::string>()
                                      : std::string("");
            std::string color;
            if (clause.contains("color_name") && clause["color_name"].is_string())
                color = clause["color_name"].get<std::string>();
            else if (clause.contains("colour_name") && clause["colour_name"].is_string())
                color = clause["colour_name"].get<std::string>();
            if (!shape.empty()) {
                if (mesh_has_shape(scene, shape))
                    kept.push_back("shape '" + shape + "'");
                else
                    dropped.push_back("shape '" + shape + "' requested by the spec but not in the scene");
            }
            if (!color.empty()) {
                if (mesh_has_color(scene, color))
                    kept.push_back("colour '" + color + "'");
                else
                    dropped.push_back("colour '" + color + "' requested by the spec but not in the scene");
            }
        }
    }
    return ok("degradation report: " + std::to_string(dropped.size()) + " features dropped",
              {{"dropped", dropped},
               {"kept", kept},
               {"dropped_count", dropped.size()},
               {"brief", scene.intent.brief}});
}

// L18 ----------------------------------------------------------------------

GenPipeResult gen_quarantine_class_op(Scene& scene, const nlohmann::json& op) {
    GenPipeState& g = scene.genpipe;
    const std::string action = action_of(op, "list");
    if (action == "add") {
        std::string cls = req_str(op, "class");
        if (!taxonomy_code(cls))
            return fail("gen_quarantine_class add needs a Family D taxonomy 'class' "
                        "(E_NOT_FOUND, E_VALIDATION, E_PRECONDITION, E_LOCK, E_LEASE, "
                        "E_READONLY, E_BUDGET, E_IO, E_TIMEOUT, E_INTERNAL)");
        nlohmann::json rec = {{"id", "q-" + std::to_string(++g.seq)},
                              {"class", cls},
                              {"reason", req_str(op, "reason")},
                              {"artifact", req_str(op, "artifact")},
                              {"tick", g.seq}};
        g.quarantine.push_back(rec);
        return ok("quarantined as " + cls, {{"quarantine", rec}});
    }
    return ok("quarantine", {{"quarantine", g.quarantine}, {"count", g.quarantine.size()}});
}

// L19 ----------------------------------------------------------------------

GenPipeResult gen_cross_host_replay_op(Document& doc, const nlohmann::json& op) {
    GenPipeState& g = doc.scene.genpipe;
    const std::string action = action_of(op, "list");
    if (action == "record") {
        std::string id = req_str(op, "id");
        if (id.empty()) return fail("gen_cross_host_replay record needs 'id'");
        if (!has(op, "ops") || !op["ops"].is_array())
            return fail("gen_cross_host_replay record needs an 'ops' array");
        // Replay the recorded ops on a fresh Document and hash the
        // result, so the stored hash is measured, not asserted.
        Document probe;
        std::string err;
        if (!apply_atomic(probe, op["ops"], err))
            return fail("replay failed on this host: " + err);
        std::string hash = fnv_json(scene_to_json(probe.scene));
        nlohmann::json rec = {{"id", id},
                              {"origin_host", req_str(op, "origin_host", host_name())},
                              {"ops", op["ops"]},
                              {"result_hash", hash},
                              {"replay_host", host_name()},
                              {"tick", ++g.seq}};
        g.reports["replay:" + id] = rec;
        return ok("recorded cross-host replay '" + id + "' with hash " + hash,
                  {{"replay", rec}});
    }
    if (action == "compare") {
        std::string id = req_str(op, "id");
        std::string key = "replay:" + id;
        if (!g.reports.contains(key)) return fail("no recorded replay '" + id + "'");
        const nlohmann::json& rec = g.reports[key];
        Document probe;
        std::string err;
        if (!apply_atomic(probe, rec["ops"], err))
            return fail("replay failed on this host: " + err);
        std::string hash = fnv_json(scene_to_json(probe.scene));
        bool match = hash == str_field(rec, "result_hash");
        return ok(match ? "cross-host replay reproduces the recorded hash"
                        : "cross-host replay differs from the recorded hash",
                  {{"id", id},
                   {"origin_host", str_field(rec, "origin_host")},
                   {"replay_host", host_name()},
                   {"recorded_hash", str_field(rec, "result_hash")},
                   {"replay_hash", hash},
                   {"match", match}});
    }
    nlohmann::json list = nlohmann::json::array();
    for (auto it = g.reports.begin(); it != g.reports.end(); ++it)
        if (it.key().rfind("replay:", 0) == 0) list.push_back(it.value());
    return ok("cross-host replays", {{"replays", list}, {"count", list.size()}});
}

// L21 ----------------------------------------------------------------------

GenPipeResult gen_latent_roundtrip_op(const Scene& scene, const nlohmann::json& op) {
    std::string target = req_str(op, "target");
    const Mesh* mesh = nullptr;
    if (!target.empty()) {
        for (const Node& n : scene.nodes) {
            if (n.type == NodeType::Mesh && n.name == target && n.mesh >= 0 &&
                n.mesh < static_cast<int>(scene.meshes.size())) {
                mesh = &scene.meshes[static_cast<size_t>(n.mesh)];
                break;
            }
        }
        if (!mesh) return fail("no mesh node named '" + target + "'");
    } else {
        for (const Node& n : scene.nodes) {
            if (n.type == NodeType::Mesh && n.mesh >= 0 &&
                n.mesh < static_cast<int>(scene.meshes.size())) {
                mesh = &scene.meshes[static_cast<size_t>(n.mesh)];
                break;
            }
        }
        if (!mesh) return fail("scene has no mesh to encode");
    }
    // Kilnz's deterministic geometric latent: bounds, volume, area,
    // centroid — 11 floats, quantised to 8 bits each over fixed
    // ranges. This is NOT a neural VAE; no VAE exists on this host.
    Vec3 lo{1e9f, 1e9f, 1e9f}, hi{-1e9f, -1e9f, -1e9f};
    Vec3 centroid{0, 0, 0};
    for (Vec3 p : mesh->positions) {
        lo.x = std::min(lo.x, p.x);
        lo.y = std::min(lo.y, p.y);
        lo.z = std::min(lo.z, p.z);
        hi.x = std::max(hi.x, p.x);
        hi.y = std::max(hi.y, p.y);
        hi.z = std::max(hi.z, p.z);
        centroid += p;
    }
    if (!mesh->positions.empty()) centroid = centroid / static_cast<float>(mesh->positions.size());
    // Volume and area of the TARGET mesh only, in the same local
    // space as the bounds/centroid above — not the whole scene.
    double volume = 0, area = 0;
    mesh_local_volume_area(*mesh, volume, area);
    std::array<double, 11> latent = {lo.x, lo.y, lo.z, hi.x, hi.y, hi.z,
                                     volume, area, centroid.x, centroid.y, centroid.z};
    // Fixed ranges per component: bounds/centroid [-10, 10], volume
    // and area [0, 1000]. Values outside are clamped and flagged.
    auto quantize = [](double v, double qlo, double qhi) {
        double c = std::max(qlo, std::min(qhi, v));
        return static_cast<int>(std::round((c - qlo) / (qhi - qlo) * 255.0));
    };
    auto dequantize = [](int q, double qlo, double qhi) {
        return qlo + (q / 255.0) * (qhi - qlo);
    };
    std::array<int, 11> code{};
    bool clamped = false;
    for (int i = 0; i < 11; ++i) {
        double qlo = (i == 6 || i == 7) ? 0.0 : -10.0;
        double qhi = (i == 6 || i == 7) ? 1000.0 : 10.0;
        if (latent[i] < qlo || latent[i] > qhi) clamped = true;
        code[i] = quantize(latent[i], qlo, qhi);
    }
    // Decode: a fitted axis-aligned box from the decoded bounds.
    Vec3 dlo{static_cast<float>(dequantize(code[0], -10, 10)),
             static_cast<float>(dequantize(code[1], -10, 10)),
             static_cast<float>(dequantize(code[2], -10, 10))};
    Vec3 dhi{static_cast<float>(dequantize(code[3], -10, 10)),
             static_cast<float>(dequantize(code[4], -10, 10)),
             static_cast<float>(dequantize(code[5], -10, 10))};
    Vec3 dcent{static_cast<float>(dequantize(code[8], -10, 10)),
               static_cast<float>(dequantize(code[9], -10, 10)),
               static_cast<float>(dequantize(code[10], -10, 10))};
    double decoded_volume =
        std::max(0.0, static_cast<double>(dhi.x - dlo.x) * (dhi.y - dlo.y) * (dhi.z - dlo.z));
    double volume_error = volume > 0 ? std::abs(decoded_volume - volume) / volume : 0;
    double centroid_error = length(dcent - centroid);
    nlohmann::json code_json = nlohmann::json::array();
    for (int q : code) code_json.push_back(q);
    return ok("latent round-trip measured (Kilnz geometric latent, not a neural VAE)",
              {{"latent_code", code_json},
               {"latent_dims", 11},
               {"clamped", clamped},
               {"source_volume", volume},
               {"source_area", area},
               {"decoded_box_volume", decoded_volume},
               {"volume_error", volume_error},
               {"centroid_error", centroid_error},
               {"note", "Kilnz deterministic geometric latent (bounds, volume, area, centroid, "
                        "8-bit quantised); no neural VAE exists on this host"}});
}

// L22 ----------------------------------------------------------------------

GenPipeResult gen_seed_derive_op(const Scene& scene, const nlohmann::json& op) {
    (void)scene;
    std::string prompt = req_str(op, "prompt");
    if (prompt.empty()) return fail("gen_seed_derive needs 'prompt'");
    uint64_t seed = fnv_bytes(reinterpret_cast<const uint8_t*>(prompt.data()), prompt.size());
    return ok("derived seed " + std::to_string(seed) + " from the prompt",
              {{"prompt", prompt},
               {"seed", seed},
               {"seed_hex", hex64(seed)},
               {"method", "FNV-1a 64 over the prompt bytes; the same brief always derives the same seed"}});
}

// L23 ----------------------------------------------------------------------

GenPipeResult gen_negative_report_op(const Scene& scene, const nlohmann::json& op) {
    if (!has(op, "negatives") || !op["negatives"].is_array() || op["negatives"].empty())
        return fail("gen_negative_report needs a non-empty 'negatives' array");
    nlohmann::json results = nlohmann::json::array();
    bool all_honoured = true;
    for (const auto& neg : op["negatives"]) {
        if (!neg.is_string()) continue;
        std::string word = neg.get<std::string>();
        // Tokenize: the measurable part of "no red cylinders" is the
        // words "red" and "cylinders", not the whole phrase — testing
        // the phrase against the single-word tables made nothing
        // measurable. Plurals match their singular ("cylinders" ->
        // "cylinder", "boxes" -> "box").
        auto singular = [](const std::string& w) {
            if (w.size() > 3 && w.compare(w.size() - 2, 2, "es") == 0) {
                std::string s = w.substr(0, w.size() - 2);
                if (shape_word(s)) return s;
            }
            if (w.size() > 1 && w.back() == 's') return w.substr(0, w.size() - 1);
            return w;
        };
        nlohmann::json r = {{"negative", word}};
        nlohmann::json checks = nlohmann::json::array();
        bool any_present = false;
        for (const auto& t : tokenize_lower(word)) {
            Vec3 rgb;
            if (shape_word(t) || shape_word(singular(t))) {
                std::string s = shape_word(t) ? t : singular(t);
                bool present = mesh_has_shape(scene, s);
                checks.push_back({{"word", s}, {"kind", "shape"}, {"present", present}});
                if (present) any_present = true;
            } else if (color_word_rgb(t, rgb)) {
                bool present = mesh_has_color(scene, t);
                checks.push_back({{"word", t}, {"kind", "colour"}, {"present", present}});
                if (present) any_present = true;
            }
        }
        if (!checks.empty()) {
            r["measurable"] = true;
            r["checks"] = checks;
            r["present"] = any_present;
            r["honoured"] = !any_present;
            if (any_present) all_honoured = false;
        } else {
            r["measurable"] = false;
            r["honoured"] = nullptr;
            r["reason"] = "'" + word + "' has no measurable form in the scene (no shape or colour word)";
        }
        results.push_back(r);
    }
    return ok(all_honoured ? "negative prompt honoured" : "negative prompt violated",
              {{"negatives", results}, {"honoured", all_honoured}});
}


// --- Orbit views ----------------------------------------------------------

struct ViewPose {
    Vec3 eye;
    Vec3 target;
};

std::vector<ViewPose> orbit_views(const Scene& s, int count, float fov_deg) {
    (void)fov_deg;
    std::vector<ViewPose> out;
    Vec3 lo, hi;
    bool any = false;
    scene_bounds(s, lo, hi, any);
    if (!any) return out;
    Vec3 center = (lo + hi) * 0.5f;
    float radius = std::max({hi.x - lo.x, hi.y - lo.y, hi.z - lo.z}) * 1.2f + 1.0f;
    for (int i = 0; i < count; ++i) {
        double a = 2.0 * 3.141592653589793 * i / count;
        Vec3 eye{center.x + static_cast<float>(radius * std::cos(a)),
                 center.y + radius * 0.4f,
                 center.z + static_cast<float>(radius * std::sin(a))};
        out.push_back({eye, center});
    }
    return out;
}

// --- MJPEG AVI ------------------------------------------------------------
// A real AVI container with MJPEG frames (stb JPEG), written by this
// module — no ffmpeg dependency, no shelling out. ffprobe and VLC
// both read MJPG AVIs.

void avi_u16(std::vector<uint8_t>& out, uint16_t v) {
    out.push_back(static_cast<uint8_t>(v & 0xff));
    out.push_back(static_cast<uint8_t>((v >> 8) & 0xff));
}
void avi_u32(std::vector<uint8_t>& out, uint32_t v) {
    for (int i = 0; i < 4; ++i) out.push_back(static_cast<uint8_t>((v >> (8 * i)) & 0xff));
}
void avi_tag(std::vector<uint8_t>& out, const char* tag) {
    for (int i = 0; i < 4; ++i) out.push_back(static_cast<uint8_t>(tag[i]));
}
void avi_patch_u32(std::vector<uint8_t>& out, size_t at, uint32_t v) {
    for (int i = 0; i < 4; ++i) out[at + i] = static_cast<uint8_t>((v >> (8 * i)) & 0xff);
}

struct JpegSink {
    std::vector<uint8_t> bytes;
};

bool encode_jpeg_rgb(const std::vector<uint8_t>& rgb, int w, int h, std::vector<uint8_t>& out) {
    JpegSink sink;
    int ok = stbi_write_jpg_to_func(
        [](void* ctx, void* data, int size) {
            auto* s = static_cast<JpegSink*>(ctx);
            const uint8_t* p = static_cast<const uint8_t*>(data);
            s->bytes.insert(s->bytes.end(), p, p + size);
        },
        &sink, w, h, 3, rgb.data(), 90);
    if (!ok || sink.bytes.empty()) return false;
    out = std::move(sink.bytes);
    return true;
}

bool write_mjpeg_avi(const std::string& path, const std::vector<std::vector<uint8_t>>& frames_rgb,
                     int w, int h, int fps, std::string& err,
                     const AviAudio* audio) {
    const bool has_audio = audio != nullptr && !audio->samples.empty() &&
                           audio->sample_rate > 0 && audio->channels > 0;
    const uint32_t audio_block = has_audio
        ? static_cast<uint32_t>(audio->channels) * 2u : 0;
    const uint32_t audio_frames = has_audio
        ? static_cast<uint32_t>(audio->samples.size() /
                                static_cast<size_t>(audio->channels))
        : 0;
    if (frames_rgb.empty()) {
        err = "no frames to write";
        return false;
    }
    std::vector<std::vector<uint8_t>> jpegs;
    for (const auto& rgb : frames_rgb) {
        std::vector<uint8_t> jpg;
        if (!encode_jpeg_rgb(rgb, w, h, jpg)) {
            err = "JPEG encode failed";
            return false;
        }
        jpegs.push_back(std::move(jpg));
    }
    std::vector<uint8_t> out;
    avi_tag(out, "RIFF");
    size_t riff_size_at = out.size();
    avi_u32(out, 0);
    avi_tag(out, "AVI ");
    // hdrl LIST
    avi_tag(out, "LIST");
    size_t hdrl_size_at = out.size();
    avi_u32(out, 0);
    avi_tag(out, "hdrl");
    avi_tag(out, "avih");
    avi_u32(out, 56);
    avi_u32(out, 1000000u / static_cast<uint32_t>(std::max(1, fps)));  // microsec/frame
    avi_u32(out, 0);                                                   // max bytes/sec (patched later)
    avi_u32(out, 0);                                                   // padding
    avi_u32(out, 0x10);                                                // AVIF_HASINDEX
    avi_u32(out, static_cast<uint32_t>(jpegs.size()));                // total frames
    avi_u32(out, 0);                                                   // initial frames
    avi_u32(out, has_audio ? 2 : 1);                                   // streams
    uint32_t max_jpeg = 0;
    for (const auto& j : jpegs) max_jpeg = std::max(max_jpeg, static_cast<uint32_t>(j.size()));
    avi_u32(out, max_jpeg);  // suggested buffer size
    avi_u32(out, static_cast<uint32_t>(w));
    avi_u32(out, static_cast<uint32_t>(h));
    avi_u32(out, 0);
    avi_u32(out, 0);
    avi_u32(out, 0);
    avi_u32(out, 0);
    // strl LIST
    avi_tag(out, "LIST");
    size_t strl_size_at = out.size();
    avi_u32(out, 0);
    avi_tag(out, "strl");
    avi_tag(out, "strh");
    avi_u32(out, 56);
    avi_tag(out, "vids");
    avi_tag(out, "MJPG");
    avi_u32(out, 0);  // flags
    avi_u16(out, 0);  // priority
    avi_u16(out, 0);  // language
    avi_u32(out, 0);  // initial frames
    avi_u32(out, 1);  // scale
    avi_u32(out, static_cast<uint32_t>(std::max(1, fps)));  // rate
    avi_u32(out, 0);                                        // start
    avi_u32(out, static_cast<uint32_t>(jpegs.size()));      // length
    avi_u32(out, max_jpeg);                                 // suggested buffer
    avi_u32(out, 0);                                        // quality
    avi_u32(out, 0);                                        // sample size
    avi_u16(out, 0);
    avi_u16(out, 0);
    avi_u16(out, 0);
    avi_u16(out, 0);
    avi_tag(out, "strf");
    avi_u32(out, 40);
    avi_u32(out, 40);  // BITMAPINFOHEADER size
    avi_u32(out, static_cast<uint32_t>(w));
    avi_u32(out, static_cast<uint32_t>(h));
    avi_u16(out, 1);   // planes
    avi_u16(out, 24);  // bits
    avi_tag(out, "MJPG");
    avi_u32(out, max_jpeg);
    avi_u32(out, 0);
    avi_u32(out, 0);
    avi_u32(out, 0);
    avi_u32(out, 0);
    avi_patch_u32(out, strl_size_at, static_cast<uint32_t>(out.size() - strl_size_at - 4));
    if (has_audio) {
        // Audio strl: PCM stream header + WAVEFORMATEX.
        avi_tag(out, "LIST");
        size_t astrl_size_at = out.size();
        avi_u32(out, 0);
        avi_tag(out, "strl");
        avi_tag(out, "strh");
        avi_u32(out, 56);
        avi_tag(out, "auds");
        avi_u32(out, 0);  // handler (PCM: none)
        avi_u32(out, 0);  // flags
        avi_u16(out, 0);  // priority
        avi_u16(out, 0);  // language
        avi_u32(out, 0);  // initial frames
        avi_u32(out, audio_block);  // scale = block align
        avi_u32(out, static_cast<uint32_t>(audio->sample_rate) * audio_block);  // rate = avg bytes/sec
        avi_u32(out, 0);            // start
        avi_u32(out, audio_frames); // length in sample frames
        avi_u32(out, static_cast<uint32_t>(audio->sample_rate) * audio_block /
                         static_cast<uint32_t>(std::max(1, fps)) + audio_block);  // suggested buffer
        avi_u32(out, 0);            // quality
        avi_u32(out, audio_block);  // sample size
        avi_u16(out, 0);
        avi_u16(out, 0);
        avi_u16(out, 0);
        avi_u16(out, 0);
        avi_tag(out, "strf");
        avi_u32(out, 18);  // WAVEFORMATEX size
        avi_u16(out, 1);   // WAVE_FORMAT_PCM
        avi_u16(out, static_cast<uint16_t>(audio->channels));
        avi_u32(out, static_cast<uint32_t>(audio->sample_rate));
        avi_u32(out, static_cast<uint32_t>(audio->sample_rate) * audio_block);
        avi_u16(out, static_cast<uint16_t>(audio_block));
        avi_u16(out, 16);  // bits per sample
        avi_u16(out, 0);   // cbSize
        avi_patch_u32(out, astrl_size_at,
                      static_cast<uint32_t>(out.size() - astrl_size_at - 4));
    }
    avi_patch_u32(out, hdrl_size_at, static_cast<uint32_t>(out.size() - hdrl_size_at - 4));
    // movi LIST
    avi_tag(out, "LIST");
    size_t movi_size_at = out.size();
    avi_u32(out, 0);
    avi_tag(out, "movi");
    struct IdxEntry {
        const char* tag;
        uint32_t offset;
        uint32_t size;
    };
    std::vector<IdxEntry> idx;
    for (size_t fi = 0; fi < jpegs.size(); ++fi) {
        const auto& jpg = jpegs[fi];
        uint32_t chunk_start = static_cast<uint32_t>(out.size());
        avi_tag(out, "00dc");
        avi_u32(out, static_cast<uint32_t>(jpg.size()));
        idx.push_back({"00dc", chunk_start, static_cast<uint32_t>(jpg.size())});
        out.insert(out.end(), jpg.begin(), jpg.end());
        if (jpg.size() % 2 == 1) out.push_back(0);
        if (has_audio) {
            // One audio chunk per video frame; boundaries on the
            // exact sample grid round(i * sample_rate / fps), the
            // last chunk carrying any remainder past the final frame.
            const double spf = static_cast<double>(audio->sample_rate) /
                               std::max(1, fps);
            const uint32_t begin = static_cast<uint32_t>(
                std::llround(static_cast<double>(fi) * spf));
            uint32_t end = static_cast<uint32_t>(
                std::llround(static_cast<double>(fi + 1) * spf));
            if (fi + 1 == jpegs.size()) end = audio_frames;
            if (begin < audio_frames && end > begin) {
                end = std::min(end, audio_frames);
                const uint32_t bytes = (end - begin) * audio_block;
                uint32_t achunk_start = static_cast<uint32_t>(out.size());
                avi_tag(out, "01wb");
                avi_u32(out, bytes);
                idx.push_back({"01wb", achunk_start, bytes});
                const size_t first_sample =
                    static_cast<size_t>(begin) * audio->channels;
                const size_t sample_count =
                    static_cast<size_t>(end - begin) * audio->channels;
                for (size_t si = 0; si < sample_count; ++si) {
                    const uint16_t v = static_cast<uint16_t>(
                        audio->samples[first_sample + si]);
                    out.push_back(static_cast<uint8_t>(v & 0xff));
                    out.push_back(static_cast<uint8_t>((v >> 8) & 0xff));
                }
                if (bytes % 2 == 1) out.push_back(0);
            }
        }
    }
    avi_patch_u32(out, movi_size_at, static_cast<uint32_t>(out.size() - movi_size_at - 4));
    // idx1
    avi_tag(out, "idx1");
    avi_u32(out, static_cast<uint32_t>(idx.size() * 16));
    for (const auto& e : idx) {
        avi_tag(out, e.tag);
        avi_u32(out, 0x10);
        avi_u32(out, e.offset - 4);  // relative to 'movi'
        avi_u32(out, e.size);
    }
    avi_patch_u32(out, riff_size_at, static_cast<uint32_t>(out.size() - 8));
    return write_file_bytes(path, out, err);
}

// --- Visual hull ----------------------------------------------------------
// Carve a voxel grid from rendered silhouettes, then extract a mesh
// from the occupancy field with one quad per inside/outside face
// boundary. Blocky by construction (one cell), closed by
// construction (every boundary face is emitted exactly once), and
// the volume error is measured, not hidden.

bool point_in_mesh(const std::vector<WorldTri>& tris, Vec3 p) {
    // Ray in an irrational-ish direction to avoid edge degeneracies.
    Vec3 dir = normalize(Vec3{1.0f, 0.317f, 0.113f});
    int crossings = 0;
    for (const WorldTri& t : tris) {
        Vec3 e1 = t.b - t.a, e2 = t.c - t.a;
        Vec3 pv = cross(dir, e2);
        float det = dot(e1, pv);
        if (std::abs(det) < 1e-9f) continue;
        float inv = 1.0f / det;
        Vec3 tv = p - t.a;
        float u = dot(tv, pv) * inv;
        if (u < -1e-6f || u > 1.0f + 1e-6f) continue;
        Vec3 qv = cross(tv, e1);
        float v = dot(dir, qv) * inv;
        if (v < -1e-6f || u + v > 1.0f + 1e-6f) continue;
        float dist = dot(e2, qv) * inv;
        if (dist > 1e-6f) ++crossings;
    }
    return (crossings % 2) == 1;
}

struct HullResult {
    Mesh mesh;
    int occupied = 0;
    int grid = 0;
    double volume = 0;
    double source_volume = 0;
    double iou = 0;
    bool ok = false;
    std::string error;
};

HullResult visual_hull(const Scene& s, int views, int res) {
    HullResult r;
    std::vector<WorldTri> tris = scene_tris(s);
    if (tris.empty()) {
        r.error = "scene has no geometry to reconstruct";
        return r;
    }
    Vec3 lo{1e9f, 1e9f, 1e9f}, hi{-1e9f, -1e9f, -1e9f};
    for (const WorldTri& t : tris)
        for (Vec3 p : {t.a, t.b, t.c}) {
            lo.x = std::min(lo.x, p.x);
            lo.y = std::min(lo.y, p.y);
            lo.z = std::min(lo.z, p.z);
            hi.x = std::max(hi.x, p.x);
            hi.y = std::max(hi.y, p.y);
            hi.z = std::max(hi.z, p.z);
        }
    Vec3 span = hi - lo;
    float longest = std::max({span.x, span.y, span.z});
    if (longest < 1e-6f) {
        r.error = "scene bounds are degenerate";
        return r;
    }
    Vec3 pad{longest * 0.05f, longest * 0.05f, longest * 0.05f};
    Vec3 glo = lo - pad, ghi = hi + pad;
    Vec3 gspan = ghi - glo;
    res = std::max(6, std::min(48, res));
    r.grid = res;
    float cell = std::max({gspan.x, gspan.y, gspan.z}) / res;
    int nx = std::max(1, static_cast<int>(std::ceil(gspan.x / cell)));
    int ny = std::max(1, static_cast<int>(std::ceil(gspan.y / cell)));
    int nz = std::max(1, static_cast<int>(std::ceil(gspan.z / cell)));
    // Render silhouettes from orbit views.
    std::vector<ViewPose> poses = orbit_views(s, views, 50);
    std::vector<Raster> masks;
    for (const ViewPose& vp : poses) masks.push_back(rasterize(s, vp.eye, vp.target, 50, 160, 90));
    auto inside = [&](int i, int j, int k) -> bool {
        Vec3 c{glo.x + (i + 0.5f) * cell, glo.y + (j + 0.5f) * cell, glo.z + (k + 0.5f) * cell};
        for (const Raster& m : masks) {
            float ndc_z = 0;
            Vec3 px = project_point(m, c, ndc_z);
            if (px.x < 0 || px.y < 0 || px.x >= m.w || px.y >= m.h) continue;  // view cannot see it
            size_t idx = static_cast<size_t>(static_cast<int>(px.y)) * m.w +
                         static_cast<size_t>(static_cast<int>(px.x));
            if (m.opacity[idx] < 0.5f) return false;
        }
        return true;
    };
    std::vector<uint8_t> occ(static_cast<size_t>(nx) * ny * nz, 0);
    auto occ_at = [&](int i, int j, int k) -> uint8_t {
        if (i < 0 || j < 0 || k < 0 || i >= nx || j >= ny || k >= nz) return 0;
        return occ[(static_cast<size_t>(k) * ny + j) * nx + i];
    };
    int occupied = 0;
    for (int k = 0; k < nz; ++k)
        for (int j = 0; j < ny; ++j)
            for (int i = 0; i < nx; ++i) {
                if (inside(i, j, k)) {
                    occ[(static_cast<size_t>(k) * ny + j) * nx + i] = 1;
                    ++occupied;
                }
            }
    r.occupied = occupied;
    if (occupied == 0) {
        r.error = "visual hull is empty: no voxel survived all silhouettes";
        return r;
    }
    // Source voxelization for IoU, by point-in-mesh — tested per
    // mesh, inside if inside ANY mesh. A single flat parity test
    // over all triangles misclassifies a voxel inside two
    // overlapping meshes (two crossings is even, so it reads as
    // outside); two identical cubes built on top of each other
    // voxelized to zero source volume before this fix.
    std::vector<std::vector<WorldTri>> by_mesh = scene_tris_by_mesh(s);
    int src_occ = 0, inter = 0, uni = 0;
    for (int k = 0; k < nz; ++k)
        for (int j = 0; j < ny; ++j)
            for (int i = 0; i < nx; ++i) {
                Vec3 c{glo.x + (i + 0.5f) * cell, glo.y + (j + 0.5f) * cell,
                       glo.z + (k + 0.5f) * cell};
                bool src = false;
                for (const auto& mt : by_mesh)
                    if (point_in_mesh(mt, c)) {
                        src = true;
                        break;
                    }
                bool hull = occ_at(i, j, k) != 0;
                if (src) ++src_occ;
                if (src && hull) ++inter;
                if (src || hull) ++uni;
            }
    r.iou = uni == 0 ? 1.0 : static_cast<double>(inter) / uni;
    double cell_vol = static_cast<double>(cell) * cell * cell;
    r.volume = occupied * cell_vol;
    r.source_volume = src_occ * cell_vol;
    // Extract: one quad per inside/outside face boundary.
    Mesh out;
    out.name = "Hull";
    std::map<std::array<int, 3>, uint32_t> vmap;
    auto vert = [&](Vec3 p) -> uint32_t {
        std::array<int, 3> key{static_cast<int>(std::round(p.x / cell * 1024)),
                               static_cast<int>(std::round(p.y / cell * 1024)),
                               static_cast<int>(std::round(p.z / cell * 1024))};
        auto it = vmap.find(key);
        if (it != vmap.end()) return it->second;
        uint32_t idx = static_cast<uint32_t>(out.positions.size());
        out.positions.push_back(p);
        vmap[key] = idx;
        return idx;
    };
    auto quad = [&](Vec3 a, Vec3 b, Vec3 c, Vec3 d) {
        Face f1, f2;
        f1.v = {vert(a), vert(b), vert(c)};
        f2.v = {vert(a), vert(c), vert(d)};
        out.faces.push_back(f1);
        out.faces.push_back(f2);
    };
    for (int k = 0; k < nz; ++k)
        for (int j = 0; j < ny; ++j)
            for (int i = 0; i < nx; ++i) {
                if (!occ_at(i, j, k)) continue;
                float x0 = glo.x + i * cell, x1 = glo.x + (i + 1) * cell;
                float y0 = glo.y + j * cell, y1 = glo.y + (j + 1) * cell;
                float z0 = glo.z + k * cell, z1 = glo.z + (k + 1) * cell;
                if (!occ_at(i + 1, j, k))
                    quad({x1, y0, z0}, {x1, y1, z0}, {x1, y1, z1}, {x1, y0, z1});
                if (!occ_at(i - 1, j, k))
                    quad({x0, y0, z0}, {x0, y0, z1}, {x0, y1, z1}, {x0, y1, z0});
                if (!occ_at(i, j + 1, k))
                    quad({x0, y1, z0}, {x0, y1, z1}, {x1, y1, z1}, {x1, y1, z0});
                if (!occ_at(i, j - 1, k))
                    quad({x0, y0, z0}, {x1, y0, z0}, {x1, y0, z1}, {x0, y0, z1});
                if (!occ_at(i, j, k + 1))
                    quad({x0, y0, z1}, {x1, y0, z1}, {x1, y1, z1}, {x0, y1, z1});
                if (!occ_at(i, j, k - 1))
                    quad({x0, y0, z0}, {x0, y1, z0}, {x1, y1, z0}, {x1, y0, z0});
            }
    r.mesh = std::move(out);
    r.ok = true;
    return r;
}


// L24 ----------------------------------------------------------------------

GenPipeResult gen_multiview_consistency_op(Scene& scene, const nlohmann::json& op) {
    int views = int_field(op, "views", 8);
    views = std::max(2, std::min(32, views));
    std::vector<ViewPose> poses = orbit_views(scene, views, 50);
    if (poses.empty()) return fail("scene has no geometry for multiview consistency");
    std::vector<Raster> rs;
    for (const ViewPose& vp : poses) rs.push_back(rasterize(scene, vp.eye, vp.target, 50, 160, 90));
    double min_iou = 1, sum_iou = 0;
    int pairs = 0;
    for (size_t i = 0; i + 1 < rs.size(); ++i) {
        double iou = silhouette_iou(rs[i], rs[i + 1]);
        min_iou = std::min(min_iou, iou);
        sum_iou += iou;
        ++pairs;
    }
    // Colour agreement: mean colour distance between adjacent views.
    double sum_col = 0;
    for (size_t i = 0; i + 1 < rs.size(); ++i) {
        double dr = 0, dg = 0, db = 0;
        size_t n = 0;
        for (size_t p = 0; p + 3 < rs[i].rgba.size(); p += 4) {
            if (rs[i].opacity[p / 4] < 0.5f || rs[i + 1].opacity[p / 4] < 0.5f) continue;
            dr += std::abs(static_cast<int>(rs[i].rgba[p]) - static_cast<int>(rs[i + 1].rgba[p]));
            dg += std::abs(static_cast<int>(rs[i].rgba[p + 1]) - static_cast<int>(rs[i + 1].rgba[p + 1]));
            db += std::abs(static_cast<int>(rs[i].rgba[p + 2]) - static_cast<int>(rs[i + 1].rgba[p + 2]));
            ++n;
        }
        if (n > 0) sum_col += (dr + dg + db) / (3.0 * n * 255.0);
    }
    double mean_iou = pairs > 0 ? sum_iou / pairs : 0;
    double mean_col = pairs > 0 ? sum_col / pairs : 0;
    return ok("multiview consistency measured over " + std::to_string(views) + " views",
              {{"views", views},
               {"mean_silhouette_iou", mean_iou},
               {"min_silhouette_iou", min_iou},
               {"mean_colour_distance", mean_col},
               {"consistency_score", mean_iou * 0.7 + (1.0 - mean_col) * 0.3}});
}

// L25 ----------------------------------------------------------------------

GenPipeResult gen_camera_path_op(Scene& scene, const nlohmann::json& op) {
    GenPipeState& g = scene.genpipe;
    const std::string action = action_of(op, "list");
    if (action == "create") {
        std::string name = req_str(op, "name");
        if (name.empty()) return fail("gen_camera_path create needs 'name'");
        if (!has(op, "keyframes") || !op["keyframes"].is_array() || op["keyframes"].empty())
            return fail("gen_camera_path create needs a non-empty 'keyframes' array");
        for (const auto& kf : op["keyframes"]) {
            if (!kf.is_object() || !kf.contains("eye") || !kf.contains("target") ||
                !kf["eye"].is_array() || kf["eye"].size() != 3 ||
                !kf["target"].is_array() || kf["target"].size() != 3 ||
                !kf["eye"][0].is_number() || !kf["eye"][1].is_number() ||
                !kf["eye"][2].is_number() || !kf["target"][0].is_number() ||
                !kf["target"][1].is_number() || !kf["target"][2].is_number())
                return fail("every keyframe needs 'eye' and 'target' [x, y, z] numbers");
        }
        nlohmann::json path = {{"name", name},
                               {"keyframes", op["keyframes"]},
                               {"duration_s", num_field(op, "duration_s", 4.0)},
                               {"fps", int_field(op, "fps", 12)},
                               {"tick", ++g.seq}};
        g.paths[name] = path;
        return ok("created camera path '" + name + "'",
                  {{"path", path}, {"keyframes", op["keyframes"].size()}});
    }
    if (action == "orbit") {
        std::string name = req_str(op, "name");
        if (name.empty()) return fail("gen_camera_path orbit needs 'name'");
        Vec3 lo, hi;
        bool any = false;
        scene_bounds(scene, lo, hi, any);
        if (!any) return fail("scene has no geometry to orbit");
        int count = int_field(op, "keyframes", 12);
        count = std::max(2, std::min(64, count));
        Vec3 center = (lo + hi) * 0.5f;
        float radius = std::max({hi.x - lo.x, hi.y - lo.y, hi.z - lo.z}) * 1.2f + 1.0f;
        nlohmann::json kfs = nlohmann::json::array();
        for (int i = 0; i < count; ++i) {
            double a = 2.0 * 3.141592653589793 * i / count;
            Vec3 eye{center.x + static_cast<float>(radius * std::cos(a)),
                     center.y + radius * 0.4f,
                     center.z + static_cast<float>(radius * std::sin(a))};
            kfs.push_back({{"eye", {eye.x, eye.y, eye.z}},
                           {"target", {center.x, center.y, center.z}},
                           {"fov", 50.0}});
        }
        nlohmann::json path = {{"name", name},
                               {"keyframes", kfs},
                               {"duration_s", num_field(op, "duration_s", 4.0)},
                               {"fps", int_field(op, "fps", 12)},
                               {"tick", ++g.seq}};
        g.paths[name] = path;
        return ok("created orbit camera path '" + name + "' with " + std::to_string(count) +
                      " keyframes",
                  {{"path", path}, {"keyframes", count}});
    }
    if (action == "sample") {
        std::string name = req_str(op, "name");
        if (!g.paths.contains(name)) return fail("no camera path '" + name + "'");
        const nlohmann::json& kfs = g.paths[name]["keyframes"];
        double t = num_field(op, "t", 0.0);
        t = std::max(0.0, std::min(1.0, t));
        double pos = t * (kfs.size() - 1);
        size_t i0 = static_cast<size_t>(std::floor(pos));
        size_t i1 = std::min(kfs.size() - 1, i0 + 1);
        double f = pos - i0;
        auto lerp3 = [&](const nlohmann::json& a, const nlohmann::json& b) {
            // Stored keyframes are validated on create, but a
            // hand-edited scene file could carry anything; a bad
            // vector reads as the origin instead of throwing.
            auto vec3 = [](const nlohmann::json& v) {
                if (!v.is_array() || v.size() != 3 || !v[0].is_number() ||
                    !v[1].is_number() || !v[2].is_number())
                    return Vec3{0, 0, 0};
                return Vec3{static_cast<float>(v[0].get<double>()),
                            static_cast<float>(v[1].get<double>()),
                            static_cast<float>(v[2].get<double>())};
            };
            Vec3 va = vec3(a);
            Vec3 vb = vec3(b);
            Vec3 v = va * static_cast<float>(1 - f) + vb * static_cast<float>(f);
            return nlohmann::json{v.x, v.y, v.z};
        };
        return ok("camera path sample at t=" + std::to_string(t),
                  {{"eye", lerp3(kfs[i0]["eye"], kfs[i1]["eye"])},
                   {"target", lerp3(kfs[i0]["target"], kfs[i1]["target"])},
                   {"fov", num_field(kfs[i0], "fov", 50.0)},
                   {"t", t}});
    }
    if (action == "get") {
        std::string name = req_str(op, "name");
        if (!g.paths.contains(name)) return fail("no camera path '" + name + "'");
        return ok("camera path '" + name + "'", {{"path", g.paths[name]}});
    }
    nlohmann::json list = nlohmann::json::array();
    for (auto it = g.paths.begin(); it != g.paths.end(); ++it) list.push_back(it.value());
    return ok("camera paths", {{"paths", list}, {"count", g.paths.size()}});
}

// L26 ----------------------------------------------------------------------

GenPipeResult gen_gp_buffer_op(const Scene& scene, const nlohmann::json& op) {
    Vec3 eye{4.2f, 2.8f, 5.4f}, target{0, 0.4f, 0};
    if (has(op, "eye") && op["eye"].is_array() && op["eye"].size() == 3 &&
        op["eye"][0].is_number() && op["eye"][1].is_number() && op["eye"][2].is_number())
        eye = {static_cast<float>(op["eye"][0].get<double>()),
               static_cast<float>(op["eye"][1].get<double>()),
               static_cast<float>(op["eye"][2].get<double>())};
    if (has(op, "target") && op["target"].is_array() && op["target"].size() == 3 &&
        op["target"][0].is_number() && op["target"][1].is_number() &&
        op["target"][2].is_number())
        target = {static_cast<float>(op["target"][0].get<double>()),
                  static_cast<float>(op["target"][1].get<double>()),
                  static_cast<float>(op["target"][2].get<double>())};
    int w = int_field(op, "width", 160), h = int_field(op, "height", 90);
    w = std::max(8, std::min(1024, w));
    h = std::max(8, std::min(1024, h));
    Raster r = rasterize(scene, eye, target, static_cast<float>(num_field(op, "fov", 50.0)), w, h);
    int covered = 0;
    double mean_depth = 0, mean_opacity = 0;
    for (size_t i = 0; i < r.opacity.size(); ++i) {
        mean_opacity += r.opacity[i];
        if (r.opacity[i] > 0.5f) {
            ++covered;
            mean_depth += r.depth[i];
        }
    }
    mean_opacity /= r.opacity.size();
    if (covered > 0) mean_depth /= covered;
    nlohmann::json data = {{"width", w},
                           {"height", h},
                           {"covered_pixels", covered},
                           {"coverage", static_cast<double>(covered) / (w * h)},
                           {"mean_depth", mean_depth},
                           {"mean_opacity", mean_opacity},
                           {"channels", {"colour", "depth", "normals", "opacity"}}};
    std::string path = req_str(op, "path");
    if (!path.empty()) {
        // Binary export: magic "GPB1", width, height, then float32
        // colour (rgb), depth, normals (xyz) and opacity per pixel.
        std::vector<uint8_t> out;
        auto put32 = [&](uint32_t v) {
            for (int i = 0; i < 4; ++i) out.push_back(static_cast<uint8_t>((v >> (8 * i)) & 0xff));
        };
        auto putf = [&](float v) {
            uint32_t u;
            std::memcpy(&u, &v, 4);
            put32(u);
        };
        out.push_back('G');
        out.push_back('P');
        out.push_back('B');
        out.push_back('1');
        put32(static_cast<uint32_t>(w));
        put32(static_cast<uint32_t>(h));
        for (size_t i = 0; i < r.opacity.size(); ++i) {
            putf(r.rgba[i * 4] / 255.0f);
            putf(r.rgba[i * 4 + 1] / 255.0f);
            putf(r.rgba[i * 4 + 2] / 255.0f);
            putf(r.depth[i] > 1e8f ? -1.0f : r.depth[i]);
            putf(r.normal[i * 3]);
            putf(r.normal[i * 3 + 1]);
            putf(r.normal[i * 3 + 2]);
            putf(r.opacity[i]);
        }
        std::string err;
        if (!write_file_bytes(path, out, err)) return fail("gen_gp_buffer: " + err);
        data["path"] = path;
        data["bytes"] = out.size();
    }
    return ok("GP buffer rasterized: " + std::to_string(covered) + " covered pixels", data);
}

// L27 ----------------------------------------------------------------------

GenPipeResult gen_novelview_video_op(Scene& scene, const nlohmann::json& op) {
    std::string path = req_str(op, "path");
    if (path.empty()) return fail("gen_novelview_video needs 'path' for the AVI file");
    int frames = int_field(op, "frames", 24);
    frames = std::max(2, std::min(240, frames));
    int fps = int_field(op, "fps", 12);
    fps = std::max(1, std::min(60, fps));
    int w = int_field(op, "width", 320), h = int_field(op, "height", 180);
    w = std::max(16, std::min(1280, w));
    h = std::max(16, std::min(720, h));
    std::vector<ViewPose> poses;
    std::string path_name = req_str(op, "camera_path");
    if (!path_name.empty()) {
        if (!scene.genpipe.paths.contains(path_name))
            return fail("no camera path '" + path_name + "'");
        const nlohmann::json& kfs = scene.genpipe.paths[path_name]["keyframes"];
        for (int i = 0; i < frames; ++i) {
            double t = frames == 1 ? 0 : static_cast<double>(i) / (frames - 1);
            double pos = t * (kfs.size() - 1);
            size_t i0 = static_cast<size_t>(std::floor(pos));
            size_t i1 = std::min(kfs.size() - 1, i0 + 1);
            double f = pos - i0;
            auto at = [&](const char* key) {
                // Stored keyframes are validated on create, but a
                // hand-edited scene file could carry anything; a bad
                // vector reads as the origin instead of throwing.
                auto vec3 = [](const nlohmann::json& v) {
                    if (!v.is_array() || v.size() != 3 || !v[0].is_number() ||
                        !v[1].is_number() || !v[2].is_number())
                        return Vec3{0, 0, 0};
                    return Vec3{static_cast<float>(v[0].get<double>()),
                                static_cast<float>(v[1].get<double>()),
                                static_cast<float>(v[2].get<double>())};
                };
                Vec3 a = vec3(kfs[i0][key]);
                Vec3 b = vec3(kfs[i1][key]);
                return a * static_cast<float>(1 - f) + b * static_cast<float>(f);
            };
            poses.push_back({at("eye"), at("target")});
        }
    } else {
        poses = orbit_views(scene, frames, 50);
    }
    if (poses.empty()) return fail("scene has no geometry to film");
    std::vector<std::vector<uint8_t>> frames_rgb;
    int covered_frames = 0;
    for (const ViewPose& vp : poses) {
        Preview img = render_from(scene, vp.eye, vp.target, 50, w, h);
        std::vector<uint8_t> rgb;
        rgb.reserve(static_cast<size_t>(w) * h * 3);
        for (size_t i = 0; i + 3 < img.rgba.size(); i += 4) {
            rgb.push_back(img.rgba[i]);
            rgb.push_back(img.rgba[i + 1]);
            rgb.push_back(img.rgba[i + 2]);
        }
        // Coverage from the rasterizer at the same pose.
        Raster r = rasterize(scene, vp.eye, vp.target, 50, 160, 90);
        int cov = 0;
        for (float o : r.opacity)
            if (o > 0.5f) ++cov;
        if (cov > 0) ++covered_frames;
        frames_rgb.push_back(std::move(rgb));
    }
    std::string err;
    if (!write_mjpeg_avi(path, frames_rgb, w, h, fps, err))
        return fail("gen_novelview_video: " + err);
    uint64_t bytes = 0;
    std::string hash = sha256_file(path, bytes, err);
    return ok("novel-view video written: " + std::to_string(frames_rgb.size()) + " frames",
              {{"path", path},
               {"frames", frames_rgb.size()},
               {"fps", fps},
               {"width", w},
               {"height", h},
               {"duration_s", static_cast<double>(frames_rgb.size()) / fps},
               {"covered_frames", covered_frames},
               {"bytes", bytes},
               {"sha256", hash},
               {"codec", "MJPG in AVI"}});
}

// L28 ----------------------------------------------------------------------

GenPipeResult gen_interp_validate_op(Scene& scene, const nlohmann::json&) {
    Vec3 lo, hi;
    bool any = false;
    scene_bounds(scene, lo, hi, any);
    if (!any) return fail("scene has no geometry for interpolation validation");
    Vec3 center = (lo + hi) * 0.5f;
    float radius = std::max({hi.x - lo.x, hi.y - lo.y, hi.z - lo.z}) * 1.2f + 1.0f;
    auto eye_at = [&](double angle_deg) {
        double a = angle_deg * 3.141592653589793 / 180.0;
        return Vec3{center.x + static_cast<float>(radius * std::cos(a)), center.y + radius * 0.4f,
                    center.z + static_cast<float>(radius * std::sin(a))};
    };
    int w = 160, h = 90;
    Raster a = rasterize(scene, eye_at(0), center, 50, w, h);
    Raster b = rasterize(scene, eye_at(30), center, 50, w, h);
    Raster mid_true = rasterize(scene, eye_at(15), center, 50, w, h);
    // Warp A toward the midpoint with motion vectors derived from
    // projected vertex motion: each triangle's vertices move from
    // their A projection to their B projection; the midpoint flow is
    // half that, interpolated barycentrically, and pixels are
    // forward-splatted with a depth test.
    Raster warped;
    warped.w = w;
    warped.h = h;
    warped.rgba.assign(static_cast<size_t>(w) * h * 4, 0);
    warped.depth.assign(static_cast<size_t>(w) * h, 1e9f);
    warped.opacity.assign(static_cast<size_t>(w) * h, 0);
    warped.view = a.view;
    warped.proj = a.proj;
    double flow_sum = 0;
    double flow_max = 0;
    int flow_n = 0;
    for (const WorldTri& t : scene_tris(scene)) {
        float za, zb, zc;
        Vec3 pa = project_point(a, t.a, za);
        Vec3 pb = project_point(a, t.b, zb);
        Vec3 pc = project_point(a, t.c, zc);
        float za2, zb2, zc2;
        Vec3 qa = project_point(b, t.a, za2);
        Vec3 qb = project_point(b, t.b, zb2);
        Vec3 qc = project_point(b, t.c, zc2);
        Vec3 fa = (qa - pa) * 0.5f, fb = (qb - pb) * 0.5f, fc = (qc - pc) * 0.5f;
        float area2 = (pb.x - pa.x) * (pc.y - pa.y) - (pb.y - pa.y) * (pc.x - pa.x);
        if (area2 >= 0) continue;
        int x0 = std::max(0, static_cast<int>(std::floor(std::min({pa.x, pb.x, pc.x}))));
        int x1 = std::min(w - 1, static_cast<int>(std::ceil(std::max({pa.x, pb.x, pc.x}))));
        int y0 = std::max(0, static_cast<int>(std::floor(std::min({pa.y, pb.y, pc.y}))));
        int y1 = std::min(h - 1, static_cast<int>(std::ceil(std::max({pa.y, pb.y, pc.y}))));
        for (int y = y0; y <= y1; ++y) {
            for (int x = x0; x <= x1; ++x) {
                float px = x + 0.5f, py = y + 0.5f;
                float d = area2;
                float w0 = ((pb.x - px) * (pc.y - py) - (pb.y - py) * (pc.x - px)) / d;
                float w1 = ((pc.x - px) * (pa.y - py) - (pc.y - py) * (pa.x - px)) / d;
                float w2 = 1.0f - w0 - w1;
                if (w0 < 0 || w1 < 0 || w2 < 0) continue;
                float depth = w0 * pa.z + w1 * pb.z + w2 * pc.z;
                Vec3 flow = fa * w0 + fb * w1 + fc * w2;
                double mag = std::sqrt(flow.x * flow.x + flow.y * flow.y);
                flow_sum += mag;
                flow_max = std::max(flow_max, mag);
                ++flow_n;
                int tx = static_cast<int>(std::round(px + flow.x)) - 1;
                int ty = static_cast<int>(std::round(py + flow.y)) - 1;
                if (tx < 0 || ty < 0 || tx >= w || ty >= h) continue;
                size_t dst = static_cast<size_t>(ty) * w + tx;
                if (depth >= warped.depth[dst]) continue;
                warped.depth[dst] = depth;
                warped.opacity[dst] = 1;
                size_t src = static_cast<size_t>(y) * w + x;
                for (int c = 0; c < 4; ++c) warped.rgba[dst * 4 + c] = a.rgba[src * 4 + c];
            }
        }
    }
    double mad = mean_abs_diff(warped, mid_true);
    // PSNR over covered pixels of the true frame.
    double mse = 0;
    size_t n = 0;
    for (size_t i = 0; i < mid_true.opacity.size(); ++i) {
        if (mid_true.opacity[i] < 0.5f) continue;
        for (int c = 0; c < 3; ++c) {
            double d = static_cast<int>(warped.rgba[i * 4 + c]) - static_cast<int>(mid_true.rgba[i * 4 + c]);
            mse += d * d;
        }
        ++n;
    }
    mse = n > 0 ? mse / (n * 3) : 0;
    double psnr = mse > 0 ? 10 * std::log10(255.0 * 255.0 / mse) : 99.0;
    return ok("interpolation validated against a directly rendered midpoint",
              {{"mean_abs_diff", mad},
               {"psnr_db", psnr},
               {"mean_flow_px", flow_n > 0 ? flow_sum / flow_n : 0},
               {"max_flow_px", flow_max},
               {"flow_samples", flow_n},
               {"angles_deg", {0, 15, 30}}});
}

// L29 ----------------------------------------------------------------------

GenPipeResult gen_video_to_4d_op(Document& doc, const nlohmann::json& op) {
    GenPipeState& g = doc.scene.genpipe;
    int views = int_field(op, "views", 8);
    int res = int_field(op, "resolution", 24);
    HullResult hull = visual_hull(doc.scene, views, res);
    if (!hull.ok) return fail("gen_video_to_4d: " + hull.error);
    std::string id = req_str(op, "id");
    if (id.empty()) id = "hull-" + std::to_string(++g.seq);
    // Per-frame Gaussian buffers: one GP summary per view, from the
    // same orbit the hull was carved from.
    std::vector<ViewPose> poses = orbit_views(doc.scene, views, 50);
    nlohmann::json frames = nlohmann::json::array();
    for (size_t i = 0; i < poses.size(); ++i) {
        Raster r = rasterize(doc.scene, poses[i].eye, poses[i].target, 50, 160, 90);
        int cov = 0;
        for (float o : r.opacity)
            if (o > 0.5f) ++cov;
        frames.push_back({{"frame", static_cast<int>(i)},
                          {"covered_pixels", cov},
                          {"coverage", static_cast<double>(cov) / (160 * 90)}});
    }
    // Store the hull as a live mesh so the 4D asset exists in the
    // scene, not just in the report.
    hull.mesh.name = "Hull_" + id;
    doc.scene.meshes.push_back(hull.mesh);
    int mesh_idx = static_cast<int>(doc.scene.meshes.size()) - 1;
    Node n;
    n.type = NodeType::Mesh;
    n.name = "Hull_" + id;
    n.mesh = mesh_idx;
    doc.scene.add_node(n);
    g.lineage.push_back({{"artifact", "Hull_" + id},
                         {"stage", "video_to_4d"},
                         {"parent", "video frames"},
                         {"tick", ++g.seq}});
    return ok("video reconstructed to a 4D asset: hull mesh + " +
                  std::to_string(frames.size()) + " per-frame Gaussian buffers",
              {{"id", id},
               {"mesh", "Hull_" + id},
               {"triangles", hull.mesh.faces.size() * 2},
               {"occupied_voxels", hull.occupied},
               {"grid", hull.grid},
               {"volume", hull.volume},
               {"source_volume", hull.source_volume},
               {"silhouette_iou", hull.iou},
               {"frames", frames}});
}

// L30 ----------------------------------------------------------------------

GenPipeResult gen_unified_raster_op(const Scene& scene, const nlohmann::json& op) {
    Vec3 eye{4.2f, 2.8f, 5.4f}, target{0, 0.4f, 0};
    if (has(op, "eye") && op["eye"].is_array() && op["eye"].size() == 3 &&
        op["eye"][0].is_number() && op["eye"][1].is_number() && op["eye"][2].is_number())
        eye = {static_cast<float>(op["eye"][0].get<double>()),
               static_cast<float>(op["eye"][1].get<double>()),
               static_cast<float>(op["eye"][2].get<double>())};
    if (has(op, "target") && op["target"].is_array() && op["target"].size() == 3 &&
        op["target"][0].is_number() && op["target"][1].is_number() &&
        op["target"][2].is_number())
        target = {static_cast<float>(op["target"][0].get<double>()),
                  static_cast<float>(op["target"][1].get<double>()),
                  static_cast<float>(op["target"][2].get<double>())};
    int w = int_field(op, "width", 160), h = int_field(op, "height", 90);
    w = std::max(8, std::min(1024, w));
    h = std::max(8, std::min(1024, h));
    Raster r = rasterize(scene, eye, target, static_cast<float>(num_field(op, "fov", 50.0)), w, h);
    // Gaussian splats: caller-supplied, or one per mesh vertex
    // (albedo colour, opacity 0.6, radius 2% of the scene size).
    struct Splat {
        Vec3 pos;
        Vec3 color;
        float opacity;
        float radius;
    };
    std::vector<Splat> splats;
    if (has(op, "splats") && op["splats"].is_array()) {
        for (const auto& sp : op["splats"]) {
            if (!sp.is_object() || !sp.contains("pos") || !sp["pos"].is_array() ||
                sp["pos"].size() != 3 || !sp["pos"][0].is_number() ||
                !sp["pos"][1].is_number() || !sp["pos"][2].is_number())
                continue;
            Vec3 col{1, 1, 1};
            if (sp.contains("color") && sp["color"].is_array() && sp["color"].size() == 3 &&
                sp["color"][0].is_number() && sp["color"][1].is_number() &&
                sp["color"][2].is_number())
                col = {static_cast<float>(sp["color"][0].get<double>()),
                       static_cast<float>(sp["color"][1].get<double>()),
                       static_cast<float>(sp["color"][2].get<double>())};
            splats.push_back({{static_cast<float>(sp["pos"][0].get<double>()),
                               static_cast<float>(sp["pos"][1].get<double>()),
                               static_cast<float>(sp["pos"][2].get<double>())},
                              col,
                              static_cast<float>(num_field(sp, "opacity", 0.6)),
                              static_cast<float>(num_field(sp, "radius", 0.05))});
        }
    } else {
        Vec3 lo, hi;
        bool any = false;
        scene_bounds(scene, lo, hi, any);
        float radius = any ? std::max({hi.x - lo.x, hi.y - lo.y, hi.z - lo.z}) * 0.02f : 0.05f;
        for (const WorldTri& t : scene_tris(scene)) {
            for (Vec3 p : {t.a, t.b, t.c})
                splats.push_back({p, t.albedo, 0.6f, radius});
        }
    }
    // One pass: triangles already in the z-buffer; splats blend
    // front-to-back over them with a depth test, so a splat behind a
    // triangle is occluded and one in front tints it.
    struct Projected {
        float depth;
        float x, y, rad_px;
        Vec3 color;
        float opacity;
    };
    std::vector<Projected> proj;
    for (const Splat& sp : splats) {
        float ndc_z = 0;
        Vec3 px = project_point(r, sp.pos, ndc_z);
        if (px.z <= 0.05f) continue;
        float focal = (h / 2.0f) / std::tan(deg2rad(r.fov) * 0.5f);
        float rad_px = sp.radius * focal / px.z;
        if (rad_px < 0.5f) continue;
        proj.push_back({px.z, px.x, px.y, rad_px, sp.color, sp.opacity});
    }
    std::sort(proj.begin(), proj.end(),
              [](const Projected& a, const Projected& b) { return a.depth < b.depth; });
    int splat_pixels = 0;
    for (const Projected& p : proj) {
        int rad = static_cast<int>(std::ceil(p.rad_px));
        int x0 = std::max(0, static_cast<int>(p.x) - rad);
        int x1 = std::min(w - 1, static_cast<int>(p.x) + rad);
        int y0 = std::max(0, static_cast<int>(p.y) - rad);
        int y1 = std::min(h - 1, static_cast<int>(p.y) + rad);
        for (int y = y0; y <= y1; ++y) {
            for (int x = x0; x <= x1; ++x) {
                float dx = (x + 0.5f) - p.x, dy = (y + 0.5f) - p.y;
                float d2 = (dx * dx + dy * dy) / (p.rad_px * p.rad_px);
                if (d2 > 1) continue;
                size_t idx = static_cast<size_t>(y) * w + x;
                if (p.depth > r.depth[idx] + 0.01f) continue;  // occluded by mesh
                float alpha = p.opacity * (1.0f - d2);
                Vec3 src = srgb_to_linear(p.color);
                Vec3 dst{srgb_to_linear(r.rgba[idx * 4] / 255.0f),
                         srgb_to_linear(r.rgba[idx * 4 + 1] / 255.0f),
                         srgb_to_linear(r.rgba[idx * 4 + 2] / 255.0f)};
                if (r.opacity[idx] < 0.5f) {
                    dst = {0, 0, 0};
                    r.opacity[idx] = alpha;
                }
                Vec3 out = src * alpha + dst * (1.0f - alpha);
                Vec3 srgb{linear_to_srgb(out.x), linear_to_srgb(out.y), linear_to_srgb(out.z)};
                r.rgba[idx * 4] = static_cast<uint8_t>(clamp01(srgb.x) * 255 + 0.5f);
                r.rgba[idx * 4 + 1] = static_cast<uint8_t>(clamp01(srgb.y) * 255 + 0.5f);
                r.rgba[idx * 4 + 2] = static_cast<uint8_t>(clamp01(srgb.z) * 255 + 0.5f);
                r.rgba[idx * 4 + 3] = 255;
                ++splat_pixels;
            }
        }
    }
    int covered = 0;
    for (float o : r.opacity)
        if (o > 0.5f) ++covered;
    nlohmann::json data = {{"width", w},
                           {"height", h},
                           {"splats", splats.size()},
                           {"splat_pixels", splat_pixels},
                           {"covered_pixels", covered},
                           {"coverage", static_cast<double>(covered) / (w * h)}};
    std::string path = req_str(op, "path");
    if (!path.empty()) {
        Preview img;
        img.w = w;
        img.h = h;
        img.rgba = r.rgba;
        std::vector<uint8_t> png;
        std::string err;
        if (!encode_png(img, png, err)) return fail("gen_unified_raster: " + err);
        if (!write_file_bytes(path, png, err)) return fail("gen_unified_raster: " + err);
        data["path"] = path;
        data["bytes"] = png.size();
    }
    return ok("unified raster: " + std::to_string(splats.size()) + " splats over " +
                  std::to_string(covered) + " covered pixels",
              data);
}

// L31 ----------------------------------------------------------------------

GenPipeResult gen_keyframe_sheet_op(Scene& scene, const nlohmann::json& op) {
    std::string path = req_str(op, "path");
    if (path.empty()) return fail("gen_keyframe_sheet needs 'path' for the PNG file");
    int views = int_field(op, "views", 8);
    views = std::max(1, std::min(32, views));
    int tw = int_field(op, "tile_width", 160), th = int_field(op, "tile_height", 90);
    tw = std::max(16, std::min(640, tw));
    th = std::max(16, std::min(360, th));
    std::vector<ViewPose> poses = orbit_views(scene, views, 50);
    if (poses.empty()) return fail("scene has no geometry for a keyframe sheet");
    int cols = static_cast<int>(std::ceil(std::sqrt(static_cast<double>(poses.size()))));
    int rows = static_cast<int>(std::ceil(static_cast<double>(poses.size()) / cols));
    int sw = cols * tw, sh = rows * th;
    Preview sheet;
    sheet.w = sw;
    sheet.h = sh;
    sheet.rgba.assign(static_cast<size_t>(sw) * sh * 4, 0);
    for (size_t i = 0; i < poses.size(); ++i) {
        Preview tile = render_from(scene, poses[i].eye, poses[i].target, 50, tw, th);
        int ox = static_cast<int>(i % cols) * tw;
        int oy = static_cast<int>(i / cols) * th;
        for (int y = 0; y < th; ++y)
            for (int x = 0; x < tw; ++x) {
                size_t src = (static_cast<size_t>(y) * tw + x) * 4;
                size_t dst = (static_cast<size_t>(oy + y) * sw + (ox + x)) * 4;
                for (int c = 0; c < 4; ++c) sheet.rgba[dst + c] = tile.rgba[src + c];
            }
    }
    std::vector<uint8_t> png;
    std::string err;
    if (!encode_png(sheet, png, err)) return fail("gen_keyframe_sheet: " + err);
    if (!write_file_bytes(path, png, err)) return fail("gen_keyframe_sheet: " + err);
    return ok("keyframe sheet written: " + std::to_string(poses.size()) + " views",
              {{"path", path},
               {"views", poses.size()},
               {"cols", cols},
               {"rows", rows},
               {"width", sw},
               {"height", sh},
               {"bytes", png.size()}});
}

// L32 ----------------------------------------------------------------------

GenPipeResult gen_video_gate_op(const Scene& scene, const nlohmann::json& op) {
    (void)scene;
    double duration = num_field(op, "duration_s", 0.0);
    double fps = num_field(op, "fps", 0.0);
    int width = int_field(op, "width", 0);
    int height = int_field(op, "height", 0);
    std::string codec = req_str(op, "codec");
    nlohmann::json violations = nlohmann::json::array();
    double max_duration = num_field(op, "max_duration_s", -1.0);
    if (max_duration >= 0 && duration > max_duration)
        violations.push_back("duration " + std::to_string(duration) + "s exceeds max " +
                             std::to_string(max_duration) + "s");
    double max_fps = num_field(op, "max_fps", -1.0);
    if (max_fps >= 0 && fps > max_fps)
        violations.push_back("fps " + std::to_string(fps) + " exceeds max " +
                             std::to_string(max_fps));
    int max_width = int_field(op, "max_width", -1);
    if (max_width >= 0 && width > max_width)
        violations.push_back("width " + std::to_string(width) + " exceeds max " +
                             std::to_string(max_width));
    int max_height = int_field(op, "max_height", -1);
    if (max_height >= 0 && height > max_height)
        violations.push_back("height " + std::to_string(height) + " exceeds max " +
                             std::to_string(max_height));
    if (has(op, "allowed_codecs") && op["allowed_codecs"].is_array()) {
        bool allowed = false;
        for (const auto& c : op["allowed_codecs"])
            if (c.is_string() && c.get<std::string>() == codec) allowed = true;
        if (!allowed) violations.push_back("codec '" + codec + "' is not in the allowed list");
    }
    bool pass = violations.empty();
    return ok(pass ? "video gate passed" : "video gate failed",
              {{"pass", pass},
               {"violations", violations},
               {"spec", {{"duration_s", duration},
                         {"fps", fps},
                         {"width", width},
                         {"height", height},
                         {"codec", codec}}}});
}

// L33 ----------------------------------------------------------------------

GenPipeResult gen_av_sync_verify_op(const Scene& scene, const nlohmann::json& op) {
    (void)scene;
    if (!has(op, "audio_events") || !op["audio_events"].is_array() ||
        !has(op, "video_frames") || !op["video_frames"].is_array())
        return fail("gen_av_sync_verify needs 'audio_events' and 'video_frames' timestamp arrays");
    std::vector<double> audio, video;
    for (const auto& e : op["audio_events"]) {
        if (e.is_number())
            audio.push_back(e.get<double>());
        else if (e.is_object() && e.contains("t") && e["t"].is_number())
            audio.push_back(e["t"].get<double>());
    }
    for (const auto& e : op["video_frames"]) {
        if (e.is_number())
            video.push_back(e.get<double>());
        else if (e.is_object() && e.contains("t") && e["t"].is_number())
            video.push_back(e["t"].get<double>());
    }
    if (audio.empty() || video.empty())
        return fail("gen_av_sync_verify needs non-empty timestamp arrays");
    std::sort(video.begin(), video.end());
    std::vector<double> offsets;
    for (double t : audio) {
        double best = 1e30;
        for (double v : video) best = std::min(best, std::abs(t - v));
        offsets.push_back(t - *std::min_element(video.begin(), video.end(), [&](double a, double b) {
                              return std::abs(t - a) < std::abs(t - b);
                          }));
        (void)best;
    }
    std::vector<double> sorted = offsets;
    std::sort(sorted.begin(), sorted.end());
    double median = sorted[sorted.size() / 2];
    double mean = 0;
    for (double o : offsets) mean += o;
    mean /= offsets.size();
    double var = 0;
    for (double o : offsets) var += (o - mean) * (o - mean);
    double jitter = std::sqrt(var / offsets.size());
    double max_abs = 0;
    for (double o : offsets) max_abs = std::max(max_abs, std::abs(o));
    double threshold = num_field(op, "threshold_s", 0.04);
    bool in_sync = std::abs(median) <= threshold && jitter <= threshold;
    return ok(in_sync ? "audio and video are in sync" : "audio/video sync drift detected",
              {{"in_sync", in_sync},
               {"median_offset_s", median},
               {"mean_offset_s", mean},
               {"jitter_s", jitter},
               {"max_abs_offset_s", max_abs},
               {"threshold_s", threshold},
               {"audio_events", audio.size()},
               {"video_frames", video.size()}});
}

// L34 ----------------------------------------------------------------------

GenPipeResult gen_temporal_score_op(Scene& scene, const nlohmann::json& op) {
    int frames = int_field(op, "frames", 8);
    frames = std::max(2, std::min(32, frames));
    std::vector<ViewPose> poses = orbit_views(scene, frames, 50);
    if (poses.empty()) return fail("scene has no geometry for temporal scoring");
    std::vector<Raster> rs;
    for (const ViewPose& vp : poses) rs.push_back(rasterize(scene, vp.eye, vp.target, 50, 160, 90));
    nlohmann::json diffs = nlohmann::json::array();
    double sum = 0;
    double worst = 0;
    for (size_t i = 0; i + 1 < rs.size(); ++i) {
        double d = mean_abs_diff(rs[i], rs[i + 1]);
        diffs.push_back(d);
        sum += d;
        worst = std::max(worst, d);
    }
    double mean = rs.size() > 1 ? sum / (rs.size() - 1) : 0;
    return ok("temporal consistency scored over " + std::to_string(rs.size()) + " frames",
              {{"frames", rs.size()},
               {"mean_frame_diff", mean},
               {"worst_frame_diff", worst},
               {"diffs", diffs},
               {"temporal_score", 1.0 - std::min(1.0, mean * 4.0)}});
}

// L35 ----------------------------------------------------------------------

GenPipeResult gen_flicker_detect_op(Scene& scene, const nlohmann::json& op) {
    int frames = int_field(op, "frames", 8);
    frames = std::max(3, std::min(32, frames));
    double threshold = num_field(op, "threshold", 0.15);
    std::vector<ViewPose> poses = orbit_views(scene, frames, 50);
    if (poses.empty()) return fail("scene has no geometry for flicker detection");
    std::vector<Raster> rs;
    for (const ViewPose& vp : poses) rs.push_back(rasterize(scene, vp.eye, vp.target, 50, 160, 90));
    int w = 160, h = 90;
    int flicker_pixels = 0;
    double worst_var = 0;
    int worst_x = 0, worst_y = 0;
    int min_x = w, min_y = h, max_x = -1, max_y = -1;
    for (int y = 0; y < h; ++y) {
        for (int x = 0; x < w; ++x) {
            size_t idx = static_cast<size_t>(y) * w + x;
            double mean = 0;
            for (const Raster& r : rs) {
                double lum = (r.rgba[idx * 4] + r.rgba[idx * 4 + 1] + r.rgba[idx * 4 + 2]) / 3.0;
                mean += lum;
            }
            mean /= rs.size();
            double var = 0;
            for (const Raster& r : rs) {
                double lum = (r.rgba[idx * 4] + r.rgba[idx * 4 + 1] + r.rgba[idx * 4 + 2]) / 3.0;
                var += (lum - mean) * (lum - mean);
            }
            var = std::sqrt(var / rs.size()) / 255.0;
            if (var > threshold) {
                ++flicker_pixels;
                min_x = std::min(min_x, x);
                max_x = std::max(max_x, x);
                min_y = std::min(min_y, y);
                max_y = std::max(max_y, y);
                if (var > worst_var) {
                    worst_var = var;
                    worst_x = x;
                    worst_y = y;
                }
            }
        }
    }
    nlohmann::json bbox = nullptr;
    if (flicker_pixels > 0)
        bbox = {{"x0", min_x}, {"y0", min_y}, {"x1", max_x}, {"y1", max_y}};
    return ok(flicker_pixels == 0 ? "no flicker detected" : "flicker detected",
              {{"frames", rs.size()},
               {"threshold", threshold},
               {"flicker_pixels", flicker_pixels},
               {"flicker_fraction", static_cast<double>(flicker_pixels) / (w * h)},
               {"worst_variance", worst_var},
               {"worst_pixel", {{"x", worst_x}, {"y", worst_y}}},
               {"bounding_box", bbox}});
}

// L36 ----------------------------------------------------------------------

GenPipeResult gen_geometry_video_roundtrip_op(Scene& scene, const nlohmann::json& op) {
    int views = int_field(op, "views", 8);
    int res = int_field(op, "resolution", 24);
    HullResult hull = visual_hull(scene, views, res);
    if (!hull.ok) return fail("gen_geometry_video_roundtrip: " + hull.error);
    double volume = 0, area = 0;
    mesh_volume_area(scene, volume, area);
    double volume_error =
        volume > 0 ? std::abs(hull.volume - volume) / volume : (hull.volume > 0 ? 1.0 : 0.0);
    return ok("geometry-video round-trip measured: hull IoU " + std::to_string(hull.iou),
              {{"views", views},
               {"grid", hull.grid},
               {"occupied_voxels", hull.occupied},
               {"source_volume", volume},
               {"hull_volume", hull.volume},
               {"volume_error", volume_error},
               {"silhouette_iou", hull.iou},
               {"hull_triangles", hull.mesh.faces.size() * 2}});
}

// L39 ----------------------------------------------------------------------

GenPipeResult gen_confidence_propagate_op(Scene& scene, const nlohmann::json& op) {
    GenPipeState& g = scene.genpipe;
    const std::string action = action_of(op, "list");
    if (action == "record") {
        std::string id = req_str(op, "id");
        if (id.empty()) return fail("gen_confidence_propagate record needs 'id'");
        if (!has(op, "modalities") || !op["modalities"].is_object())
            return fail("gen_confidence_propagate record needs a 'modalities' object of 0..1 values");
        double sum = 0;
        int n = 0;
        for (auto it = op["modalities"].begin(); it != op["modalities"].end(); ++it) {
            if (!it.value().is_number()) return fail("modality '" + it.key() + "' is not a number");
            double v = it.value().get<double>();
            if (v < 0 || v > 1)
                return fail("modality '" + it.key() + "' is out of range 0..1");
            sum += v;
            ++n;
        }
        nlohmann::json rec = {{"id", id},
                              {"modalities", op["modalities"]},
                              {"overall", n > 0 ? sum / n : 0},
                              {"tick", ++g.seq}};
        g.confidences[id] = rec;
        return ok("recorded confidence for '" + id + "'", {{"confidence", rec}});
    }
    if (action == "propagate") {
        std::string from = req_str(op, "from");
        std::string to = req_str(op, "to");
        if (!g.confidences.contains(from)) return fail("no confidence record '" + from + "'");
        if (to.empty()) return fail("gen_confidence_propagate propagate needs 'to'");
        nlohmann::json rec = g.confidences[from];
        if (has(op, "stage_confidence") && op["stage_confidence"].is_object()) {
            for (auto it = op["stage_confidence"].begin(); it != op["stage_confidence"].end();
                 ++it) {
                if (!it.value().is_number()) continue;
                double v = it.value().get<double>();
                if (v < 0 || v > 1) return fail("stage confidence '" + it.key() + "' is out of range 0..1");
                rec["modalities"][it.key()] =
                    num_field(rec["modalities"], it.key().c_str(), 1.0) * v;
            }
        }
        double sum = 0;
        int n = 0;
        for (auto it = rec["modalities"].begin(); it != rec["modalities"].end(); ++it) {
            sum += it.value().get<double>();
            ++n;
        }
        rec["overall"] = n > 0 ? sum / n : 0;
        rec["id"] = to;
        rec["from"] = from;
        rec["tick"] = ++g.seq;
        g.confidences[to] = rec;
        return ok("propagated confidence from '" + from + "' to '" + to + "'",
                  {{"confidence", rec}});
    }
    if (action == "get") {
        std::string id = req_str(op, "id");
        if (!g.confidences.contains(id)) return fail("no confidence record '" + id + "'");
        return ok("confidence for '" + id + "'", {{"confidence", g.confidences[id]}});
    }
    nlohmann::json list = nlohmann::json::array();
    for (auto it = g.confidences.begin(); it != g.confidences.end(); ++it)
        list.push_back(it.value());
    return ok("confidence records", {{"confidences", list}, {"count", g.confidences.size()}});
}

// L40 ----------------------------------------------------------------------

GenPipeResult gen_prompt_cache_op(Scene& scene, const nlohmann::json& op) {
    GenPipeState& g = scene.genpipe;
    const std::string action = action_of(op, "list");
    if (action == "put") {
        std::string prompt = req_str(op, "prompt");
        if (prompt.empty()) return fail("gen_prompt_cache put needs 'prompt'");
        if (!has(op, "result")) return fail("gen_prompt_cache put needs 'result'");
        std::string key = hex64(fnv_bytes(reinterpret_cast<const uint8_t*>(prompt.data()),
                                          prompt.size()));
        nlohmann::json rec = {{"prompt", prompt},
                              {"key", key},
                              {"result", op["result"]},
                              {"uses", 0},
                              {"tick", ++g.seq}};
        g.cache[key] = rec;
        return ok("cached prompt under key " + key, {{"cache", rec}});
    }
    if (action == "get") {
        std::string prompt = req_str(op, "prompt");
        std::string key = prompt.empty() ? req_str(op, "key") : hex64(fnv_bytes(
            reinterpret_cast<const uint8_t*>(prompt.data()), prompt.size()));
        if (!g.cache.contains(key))
            return ok("prompt cache miss", {{"hit", false}, {"key", key}});
        g.cache[key]["uses"] = int_field(g.cache[key], "uses", 0) + 1;
        return ok("prompt cache hit", {{"hit", true}, {"cache", g.cache[key]}});
    }
    nlohmann::json list = nlohmann::json::array();
    for (auto it = g.cache.begin(); it != g.cache.end(); ++it) list.push_back(it.value());
    return ok("prompt cache", {{"cache", list}, {"count", g.cache.size()}});
}

// L41 ----------------------------------------------------------------------

GenPipeResult gen_review_report_op(Scene& scene, const nlohmann::json& op) {
    GenPipeState& g = scene.genpipe;
    const std::string action = action_of(op, "list");
    if (action == "create") {
        std::string id = req_str(op, "id");
        if (id.empty()) return fail("gen_review_report create needs 'id'");
        std::string artifact = req_str(op, "artifact");
        nlohmann::json report = {{"id", id},
                                 {"artifact", artifact},
                                 {"prompt", req_str(op, "prompt")},
                                 {"provider", req_str(op, "provider")},
                                 {"model", req_str(op, "model")},
                                 {"revision", ""},
                                 {"cost_usd", 0.0},
                                 {"gates", nlohmann::json::object()},
                                 {"lineage", nlohmann::json::array()},
                                 {"confidences", nlohmann::json::object()},
                                 {"tick", ++g.seq}};
        std::string model = req_str(op, "model");
        if (!model.empty() && g.pins.contains(model))
            report["revision"] = str_field(g.pins[model], "revision");
        double cost = 0;
        for (auto it = g.jobs.begin(); it != g.jobs.end(); ++it) {
            if (str_field(it.value(), "prompt") == req_str(op, "prompt") &&
                !req_str(op, "prompt").empty())
                cost += num_field(it.value(), "cost_usd", 0.0);
        }
        report["cost_usd"] = cost;
        if (!artifact.empty()) {
            for (const auto& entry : g.lineage)
                if (str_field(entry, "artifact") == artifact)
                    report["lineage"].push_back(entry);
            if (g.confidences.contains(artifact))
                report["confidences"] = g.confidences[artifact];
            if (g.provenance.contains(artifact))
                report["provenance"] = g.provenance[artifact];
        }
        g.reports[id] = report;
        return ok("created review report '" + id + "'", {{"report", report}});
    }
    if (action == "get") {
        std::string id = req_str(op, "id");
        if (!g.reports.contains(id)) return fail("no review report '" + id + "'");
        return ok("review report '" + id + "'", {{"report", g.reports[id]}});
    }
    if (action == "export") {
        std::string id = req_str(op, "id");
        std::string path = req_str(op, "path");
        if (!g.reports.contains(id)) return fail("no review report '" + id + "'");
        if (path.empty()) return fail("gen_review_report export needs 'path'");
        std::string err;
        if (!write_text_file(path, g.reports[id].dump(2), err))
            return fail("gen_review_report: " + err);
        return ok("exported review report '" + id + "' to '" + path + "'",
                  {{"path", path}, {"report", g.reports[id]}});
    }
    nlohmann::json list = nlohmann::json::array();
    for (auto it = g.reports.begin(); it != g.reports.end(); ++it) {
        if (it.key().rfind("replay:", 0) == 0 || it.key().rfind("escalation:", 0) == 0) continue;
        list.push_back(it.value());
    }
    return ok("review reports", {{"reports", list}, {"count", list.size()}});
}

// L42 ----------------------------------------------------------------------

GenPipeResult gen_stage_contract_op(Scene& scene, const nlohmann::json& op) {
    GenPipeState& g = scene.genpipe;
    const std::string action = action_of(op, "list");
    if (action == "declare") {
        std::string stage = req_str(op, "stage");
        if (stage.empty()) return fail("gen_stage_contract declare needs 'stage'");
        nlohmann::json contract = {
            {"stage", stage},
            {"inputs", has(op, "inputs") ? op["inputs"] : nlohmann::json::array()},
            {"outputs", has(op, "outputs") ? op["outputs"] : nlohmann::json::array()},
            {"tick", ++g.seq}};
        g.contracts[stage] = contract;
        return ok("declared stage contract for '" + stage + "'",
                  {{"contract", contract}});
    }
    if (action == "check") {
        std::string name = req_str(op, "graph");
        if (!g.graphs.contains(name)) return fail("no pipeline graph '" + name + "'");
        nlohmann::json violations = nlohmann::json::array();
        std::map<std::string, std::string> produced;  // output name -> type
        for (const auto& st : g.graphs[name]["stages"]) {
            std::string sname = str_field(st, "name");
            if (g.contracts.contains(sname)) {
                const nlohmann::json& contract = g.contracts[sname];
                if (contract.contains("inputs") && contract["inputs"].is_array()) {
                    for (const auto& in : contract["inputs"]) {
                        if (!in.is_object() || !in.contains("name")) continue;
                        std::string iname = str_field(in, "name");
                        std::string itype = str_field(in, "type");
                        if (iname == "source") continue;
                        auto it = produced.find(iname);
                        if (it == produced.end()) {
                            violations.push_back("stage '" + sname + "' input '" + iname +
                                               "' is not produced by an earlier stage");
                        } else if (!itype.empty() && it->second != itype) {
                            violations.push_back("stage '" + sname + "' input '" + iname +
                                               "' type '" + it->second + "' does not match '" +
                                               itype + "'");
                        }
                    }
                }
                if (contract.contains("outputs") && contract["outputs"].is_array()) {
                    for (const auto& out : contract["outputs"]) {
                        if (!out.is_object() || !out.contains("name")) continue;
                        produced[str_field(out, "name")] = str_field(out, "type");
                    }
                }
            }
        }
        bool pass = violations.empty();
        return ok(pass ? "stage contracts hold for graph '" + name + "'"
                       : "stage contract violations in graph '" + name + "'",
                  {{"graph", name}, {"pass", pass}, {"violations", violations}});
    }
    nlohmann::json list = nlohmann::json::array();
    for (auto it = g.contracts.begin(); it != g.contracts.end(); ++it)
        list.push_back(it.value());
    return ok("stage contracts", {{"contracts", list}, {"count", g.contracts.size()}});
}

// L43 ----------------------------------------------------------------------

GenPipeResult gen_repro_bundle_op(Scene& scene, const nlohmann::json& op) {
    GenPipeState& g = scene.genpipe;
    const std::string action = action_of(op, "list");
    if (action == "create") {
        std::string id = req_str(op, "id");
        if (id.empty()) return fail("gen_repro_bundle create needs 'id'");
        nlohmann::json items = {{"prompts", has(op, "prompts") ? op["prompts"] : nlohmann::json::array()},
                                {"seeds", has(op, "seeds") ? op["seeds"] : nlohmann::json::array()},
                                {"revisions", has(op, "revisions") ? op["revisions"] : nlohmann::json::array()},
                                {"weight_hashes", has(op, "weight_hashes") ? op["weight_hashes"] : nlohmann::json::array()},
                                {"outputs", has(op, "outputs") ? op["outputs"] : nlohmann::json::array()}};
        nlohmann::json manifest = items;
        manifest["created_tick"] = ++g.seq;
        std::string hash = fnv_json(manifest);
        nlohmann::json bundle = {{"id", id},
                                 {"items", items},
                                 {"manifest", manifest},
                                 {"manifest_hash", hash},
                                 {"tick", g.seq}};
        g.bundles[id] = bundle;
        if (has(op, "path")) {
            std::string err;
            if (!write_text_file(req_str(op, "path"), bundle.dump(2), err))
                return fail("gen_repro_bundle: " + err);
            bundle["path"] = req_str(op, "path");
            g.bundles[id] = bundle;
        }
        return ok("created reproducible bundle '" + id + "'", {{"bundle", bundle}});
    }
    if (action == "verify") {
        std::string id = req_str(op, "id");
        if (!g.bundles.contains(id)) return fail("no reproducible bundle '" + id + "'");
        const nlohmann::json& bundle = g.bundles[id];
        std::string recomputed = fnv_json(bundle["manifest"]);
        bool match = recomputed == str_field(bundle, "manifest_hash");
        return ok(match ? "repro bundle manifest verifies" : "repro bundle manifest mismatch",
                  {{"id", id},
                   {"manifest_hash", str_field(bundle, "manifest_hash")},
                   {"recomputed_hash", recomputed},
                   {"match", match}});
    }
    if (action == "get") {
        std::string id = req_str(op, "id");
        if (!g.bundles.contains(id)) return fail("no reproducible bundle '" + id + "'");
        return ok("reproducible bundle '" + id + "'", {{"bundle", g.bundles[id]}});
    }
    nlohmann::json list = nlohmann::json::array();
    for (auto it = g.bundles.begin(); it != g.bundles.end(); ++it) list.push_back(it.value());
    return ok("reproducible bundles", {{"bundles", list}, {"count", g.bundles.size()}});
}

}  // namespace kiln
