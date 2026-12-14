#include "pathtrace.hpp"

#include "../core/math.hpp"
#include "../scene/p8.hpp"
#include "../scene/texture.hpp"
#include "../scene/unwrap.hpp"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <map>
#include <utility>

namespace kiln {
namespace {

// ---------------------------------------------------------------------------
// Deterministic RNG. Every pixel/sample draws from a stream seeded only
// by (seed, pixel index, sample index): splitmix64 to mix the seed,
// xorshift64* for the draws. Same inputs give the same stream on every
// run of the same binary, in any order.
// ---------------------------------------------------------------------------

inline uint64_t splitmix64(uint64_t x) {
    x += 0x9e3779b97f4a7c15ULL;
    x = (x ^ (x >> 30)) * 0xbf58476d1ce4e5b9ULL;
    x = (x ^ (x >> 27)) * 0x94d049bb133111ebULL;
    return x ^ (x >> 31);
}

struct Rng {
    uint64_t s = 0;
    explicit Rng(uint64_t seed) : s(seed == 0 ? 0x9e3779b97f4a7c15ULL : seed) {}
    uint64_t next_u64() {
        s ^= s >> 12;
        s ^= s << 25;
        s ^= s >> 27;
        return s * 0x2545F4914F6CDD1DULL;
    }
    float next_f() {
        // 53 random bits -> [0, 1)
        return float((next_u64() >> 11) * (1.0 / 9007199254740992.0));
    }
};

inline float luminance(Vec3 c) { return 0.2126f * c.x + 0.7152f * c.y + 0.0722f * c.z; }

inline Vec3 reflect(Vec3 v, Vec3 n) { return n * (2.0f * dot(v, n)) - v; }

// ---------------------------------------------------------------------------
// Scene flattening: the tracer sees the same geometry the preview shows
// (deformed positions, selected LOD, welded render mesh, world matrix),
// as triangles with world positions, shading normals, UVs and a material.
// ---------------------------------------------------------------------------

struct TriMat {
    Vec3 albedo{0.7f, 0.7f, 0.72f};
    float roughness = 0.45f;
    float metallic = 0.0f;
    float emission = 0.0f;
    float sss = 0.0f;
    float sss_scale = 0.2f;
    // Transmission (v5 slice 6): fraction of diffuse replaced by
    // refracted light, volume attenuation, IOR, dielectric specular
    // scale/tint. Defaults are the opaque material.
    float transmission = 0.0f;
    float thickness = 0.0f;
    Vec3 attenuation_color{1, 1, 1};
    float attenuation_distance = 0.0f;  // <= 0: infinite
    float ior = 1.5f;
    float specular_factor = 1.0f;
    Vec3 specular_color{1, 1, 1};
    int tex_base = -1;
    int tex_mr = -1;
    int tex_normal = -1;
    int tex_occlusion = -1;
    int tex_emissive = -1;
    float normal_scale = 1.0f;
    float occlusion_strength = 1.0f;
    /// Effective values at a hit, filled by FlatScene::at:
    /// `occlusion` is the indirect-light multiplier (1 = unoccluded)
    /// and `emissive_rgb` the emitted radiance before throughput.
    float occlusion = 1.0f;
    Vec3 emissive_rgb{0, 0, 0};
};

struct Tri {
    Vec3 a, b, c;
    Vec3 na, nb, nc;
    Vec2 uva, uvb, uvc;
    int mat = 0;
    Vec3 centroid() const { return (a + b + c) * (1.0f / 3.0f); }
};

struct DecodedTex {
    int w = 0;
    int h = 0;
    std::vector<uint8_t> rgba;
    bool ok = false;
};

Vec3 sample_tex(const DecodedTex& t, Vec2 uv, bool bilinear) {
    if (!t.ok || t.w <= 0 || t.h <= 0) return {1, 1, 1};
    auto wrap = [](float x) {
        float f = std::fmod(x, 1.0f);
        return f < 0.0f ? f + 1.0f : f;
    };
    auto texel = [&](int x, int y) {
        x = ((x % t.w) + t.w) % t.w;
        y = ((y % t.h) + t.h) % t.h;
        const size_t i = (static_cast<size_t>(y) * t.w + x) * 4;
        return Vec3{t.rgba[i] / 255.0f, t.rgba[i + 1] / 255.0f, t.rgba[i + 2] / 255.0f};
    };
    const float fx = wrap(uv.x) * t.w - 0.5f;
    const float fy = wrap(uv.y) * t.h - 0.5f;
    if (!bilinear) {
        return texel(int(std::floor(fx + 0.5f)), int(std::floor(fy + 0.5f)));
    }
    const int x0 = int(std::floor(fx));
    const int y0 = int(std::floor(fy));
    const float tx = fx - x0;
    const float ty = fy - y0;
    const Vec3 c00 = texel(x0, y0), c10 = texel(x0 + 1, y0);
    const Vec3 c01 = texel(x0, y0 + 1), c11 = texel(x0 + 1, y0 + 1);
    return lerp(lerp(c00, c10, tx), lerp(c01, c11, tx), ty);
}

struct FlatScene {
    std::vector<Tri> tris;
    std::vector<TriMat> mats;
    std::map<int, DecodedTex> tex_cache;

    bool build(const Scene& scene, std::string& err) {
        for (int ni = 0; ni < static_cast<int>(scene.nodes.size()); ++ni) {
            const Node& n = scene.nodes[ni];
            if (n.type != NodeType::Mesh || n.mesh < 0 ||
                n.mesh >= static_cast<int>(scene.meshes.size()))
                continue;
            const Mesh& mesh0 = scene.meshes[n.mesh];
            Mesh mesh = mesh0;
            std::vector<Vec3> def;
            deform_positions(scene, ni, def);
            if (def.size() == mesh.positions.size()) mesh.positions = def;
            if (mesh0.lod > 0 && mesh0.lod <= static_cast<int>(mesh0.lods.size())) {
                mesh.positions = def.size() == mesh0.lods[mesh0.lod - 1].positions.size()
                                     ? def
                                     : mesh0.lods[mesh0.lod - 1].positions;
                mesh.faces = mesh0.lods[mesh0.lod - 1].faces;
            }
            mesh_sync_render(mesh);
            if (mesh.indices.size() < 3) continue;
            Mat4 M = scene.world_matrix(ni);
            TriMat tm;
            if (n.material >= 0 && n.material < static_cast<int>(scene.materials.size())) {
                const Material& m = scene.materials[n.material];
                tm.albedo = m.albedo_space == ColorSpace::SRGB ? srgb_to_linear(m.albedo) : m.albedo;
                tm.roughness = std::clamp(m.roughness, 0.0f, 1.0f);
                tm.metallic = std::clamp(m.metallic, 0.0f, 1.0f);
                tm.emission = std::max(0.0f, m.emission);
                tm.sss = std::clamp(m.sss, 0.0f, 1.0f);
                tm.sss_scale = std::max(1e-4f, m.sss_scale);
                tm.transmission = std::clamp(m.transmission, 0.0f, 1.0f);
                tm.thickness = std::max(0.0f, m.thickness);
                tm.attenuation_color = m.attenuation_color;
                tm.attenuation_distance = m.attenuation_distance;
                tm.ior = std::clamp(m.ior, 1.0f, 3.0f);
                tm.specular_factor = std::clamp(m.specular_factor, 0.0f, 1.0f);
                tm.specular_color = m.specular_color;
                tm.tex_base = m.tex_base_color;
                tm.tex_mr = m.tex_metallic_roughness;
                tm.tex_normal = m.tex_normal;
                tm.tex_occlusion = m.tex_occlusion;
                tm.tex_emissive = m.tex_emissive;
                tm.normal_scale = m.normal_scale;
                tm.occlusion_strength = std::clamp(m.occlusion_strength, 0.0f, 1.0f);
            }
            const int mi = static_cast<int>(mats.size());
            mats.push_back(tm);
            for (size_t i = 0; i + 2 < mesh.indices.size(); i += 3) {
                const Vertex& va = mesh.vertices[mesh.indices[i]];
                const Vertex& vb = mesh.vertices[mesh.indices[i + 1]];
                const Vertex& vc = mesh.vertices[mesh.indices[i + 2]];
                Tri t;
                t.a = transform_point(M, va.p);
                t.b = transform_point(M, vb.p);
                t.c = transform_point(M, vc.p);
                t.na = normalize(transform_dir(M, va.n));
                t.nb = normalize(transform_dir(M, vb.n));
                t.nc = normalize(transform_dir(M, vc.n));
                t.uva = va.uv;
                t.uvb = vb.uv;
                t.uvc = vc.uv;
                t.mat = mi;
                // Degenerate triangles carry no area and can only produce
                // NaNs in the intersection test; drop them here.
                if (length(cross(t.b - t.a, t.c - t.a)) < 1e-12f) continue;
                tris.push_back(t);
            }
        }
        if (tris.empty()) {
            err = "nothing to render: the scene has no triangles";
            return false;
        }
        for (const TriMat& m : mats) {
            for (int ti : {m.tex_base, m.tex_mr, m.tex_normal, m.tex_occlusion,
                           m.tex_emissive}) {
                if (ti < 0 || ti >= static_cast<int>(scene.textures.size())) continue;
                if (tex_cache.count(ti)) continue;
                DecodedTex dt;
                std::string derr;
                const Texture& tex = scene.textures[ti];
                if (tex.mime_type == "image/png" &&
                    decode_png_rgba(tex.bytes, dt.w, dt.h, dt.rgba, derr)) {
                    dt.ok = true;
                }
                // Anything undecodable (a JPEG, a corrupt PNG) is ignored
                // and the material falls back to its flat values — the
                // tracer never refuses a scene over a texture it cannot
                // read, and it never pretends the texture applied.
                tex_cache[ti] = std::move(dt);
            }
        }
        return true;
    }

    // Effective material at a hit (v4.5 slice 5 completes the slot
    // set): albedo times the base-colour texture (bilinear, repeat
    // wrap), roughness/metallic from the metallic-roughness texture
    // (glTF: green = roughness, blue = metallic), occlusion from the
    // occlusion texture's red channel with glTF strength semantics
    // (ao = 1 + strength * (r - 1)), and emissive radiance =
    // emission * emissive texture (sRGB-decoded) when one decoded,
    // else emission * albedo — the pre-slice behaviour, so scenes
    // without an emissive map render unchanged. The normal texture
    // is sampled by perturb_normal below, which needs the triangle.
    TriMat at(const Tri& t, float u, float v, float w) const {
        TriMat m = mats[t.mat];
        const Vec2 uv{t.uva.x * u + t.uvb.x * v + t.uvc.x * w,
                      t.uva.y * u + t.uvb.y * v + t.uvc.y * w};
        if (m.tex_base >= 0) {
            auto it = tex_cache.find(m.tex_base);
            if (it != tex_cache.end() && it->second.ok)
                m.albedo = m.albedo * srgb_to_linear(sample_tex(it->second, uv, true));
        }
        if (m.tex_mr >= 0) {
            auto it = tex_cache.find(m.tex_mr);
            if (it != tex_cache.end() && it->second.ok) {
                const Vec3 s = sample_tex(it->second, uv, true);
                m.roughness = std::clamp(s.y, 0.0f, 1.0f);
                m.metallic = std::clamp(s.z, 0.0f, 1.0f);
            }
        }
        m.occlusion = 1.0f;
        if (m.tex_occlusion >= 0) {
            auto it = tex_cache.find(m.tex_occlusion);
            if (it != tex_cache.end() && it->second.ok) {
                const float r = std::clamp(sample_tex(it->second, uv, true).x,
                                           0.0f, 1.0f);
                m.occlusion = std::clamp(
                    1.0f + m.occlusion_strength * (r - 1.0f), 0.0f, 1.0f);
            }
        }
        m.emissive_rgb = m.albedo * m.emission;
        if (m.tex_emissive >= 0 && m.emission > 0.0f) {
            auto it = tex_cache.find(m.tex_emissive);
            if (it != tex_cache.end() && it->second.ok)
                m.emissive_rgb =
                    srgb_to_linear(sample_tex(it->second, uv, true)) * m.emission;
        }
        return m;
    }

    /// Tangent-space normal mapping (v4.5 slice 5): sample the normal
    /// texture at the hit UV, scale tangent XY by the material's
    /// normal_scale (glTF normalTexture.scale semantics, the same
    /// quantity the v4.5 slice 2 gate measures), and rotate into
    /// world space with the triangle's UV-gradient tangent frame,
    /// orthogonalised against the shading normal `n`. The frame's
    /// handedness follows the UV determinant, so mirrored UVs flip
    /// the bitangent instead of inverting the relief. Returns `n`
    /// unchanged when there is no decoded normal map, the UVs are
    /// degenerate, or the perturbed normal would face away from the
    /// viewer (a shading normal behind the surface only makes black
    /// pixels and NaNs downstream). Normal texels are linear data:
    /// no sRGB decode.
    Vec3 perturb_normal(const Tri& t, float u, float v, float w, Vec3 n,
                        Vec3 view) const {
        const TriMat& m = mats[t.mat];
        if (m.tex_normal < 0) return n;
        auto it = tex_cache.find(m.tex_normal);
        if (it == tex_cache.end() || !it->second.ok) return n;
        const Vec2 uv{t.uva.x * u + t.uvb.x * v + t.uvc.x * w,
                      t.uva.y * u + t.uvb.y * v + t.uvc.y * w};
        const Vec3 s = sample_tex(it->second, uv, true);
        Vec3 tn{s.x * 2.0f - 1.0f, s.y * 2.0f - 1.0f, s.z * 2.0f - 1.0f};
        tn.x *= m.normal_scale;
        tn.y *= m.normal_scale;
        if (length(tn) < 1e-9f) return n;
        tn = normalize(tn);
        const Vec3 e1 = t.b - t.a;
        const Vec3 e2 = t.c - t.a;
        const float du1 = t.uvb.x - t.uva.x, dv1 = t.uvb.y - t.uva.y;
        const float du2 = t.uvc.x - t.uva.x, dv2 = t.uvc.y - t.uva.y;
        const float det = du1 * dv2 - du2 * dv1;
        if (std::fabs(det) < 1e-12f) return n;
        const float inv = 1.0f / det;
        Vec3 tangent = (e1 * dv2 - e2 * dv1) * inv;
        Vec3 bitangent = (e2 * du1 - e1 * du2) * inv;
        tangent = tangent - n * dot(n, tangent);
        if (length(tangent) < 1e-12f) return n;
        tangent = normalize(tangent);
        bitangent = bitangent - n * dot(n, bitangent) -
                    tangent * dot(tangent, bitangent);
        if (length(bitangent) < 1e-12f) return n;
        bitangent = normalize(bitangent);
        const Vec3 pn = normalize(tangent * tn.x + bitangent * tn.y + n * tn.z);
        if (dot(pn, view) <= 0.0f) return n;
        return pn;
    }
};

// ---------------------------------------------------------------------------
// BVH: median split on the longest centroid axis, leaf size 4. The build
// sorts with an index tie-break, so the same scene builds the same tree
// on every run.
// ---------------------------------------------------------------------------

struct Bvh {
    struct Node {
        Vec3 lo{1e9f, 1e9f, 1e9f};
        Vec3 hi{-1e9f, -1e9f, -1e9f};
        int left = -1;
        int right = -1;
        int start = 0;
        int count = 0;
    };
    std::vector<Node> nodes;
    std::vector<int> order;
    const std::vector<Tri>* tris = nullptr;

    void build(const std::vector<Tri>& ts) {
        tris = &ts;
        order.resize(ts.size());
        for (size_t i = 0; i < ts.size(); ++i) order[i] = static_cast<int>(i);
        nodes.clear();
        if (!ts.empty()) build_range(0, static_cast<int>(ts.size()));
    }

    int build_range(int begin, int end) {
        const int id = static_cast<int>(nodes.size());
        nodes.push_back(Node());
        Vec3 lo{1e9f, 1e9f, 1e9f}, hi{-1e9f, -1e9f, -1e9f};
        Vec3 clo{1e9f, 1e9f, 1e9f}, chi{-1e9f, -1e9f, -1e9f};
        for (int i = begin; i < end; ++i) {
            const Tri& t = (*tris)[order[i]];
            for (const Vec3* p : {&t.a, &t.b, &t.c}) {
                lo.x = std::min(lo.x, p->x);
                lo.y = std::min(lo.y, p->y);
                lo.z = std::min(lo.z, p->z);
                hi.x = std::max(hi.x, p->x);
                hi.y = std::max(hi.y, p->y);
                hi.z = std::max(hi.z, p->z);
            }
            const Vec3 c = t.centroid();
            clo.x = std::min(clo.x, c.x);
            clo.y = std::min(clo.y, c.y);
            clo.z = std::min(clo.z, c.z);
            chi.x = std::max(chi.x, c.x);
            chi.y = std::max(chi.y, c.y);
            chi.z = std::max(chi.z, c.z);
        }
        nodes[id].lo = lo;
        nodes[id].hi = hi;
        const int count = end - begin;
        if (count <= 4) {
            nodes[id].start = begin;
            nodes[id].count = count;
            return id;
        }
        const Vec3 extent = chi - clo;
        int axis = 0;
        if (extent.y > extent.x && extent.y > extent.z) axis = 1;
        if (extent.z > extent.x && extent.z > extent.y) axis = 2;
        const auto coord = [&](int ti) {
            const Vec3 c = (*tris)[ti].centroid();
            return axis == 0 ? c.x : (axis == 1 ? c.y : c.z);
        };
        const int mid = begin + count / 2;
        std::nth_element(order.begin() + begin, order.begin() + mid, order.begin() + end,
                         [&](int a, int b) {
                             const float ca = coord(a), cb = coord(b);
                             return ca != cb ? ca < cb : a < b;
                         });
        if (mid == begin || mid == end) {
            nodes[id].start = begin;
            nodes[id].count = count;
            return id;
        }
        nodes[id].left = build_range(begin, mid);
        nodes[id].right = build_range(mid, end);
        return id;
    }
};

struct Ray {
    Vec3 o;
    Vec3 d;
};

struct Hit {
    float t = 1e30f;
    float u = 0.0f;
    float v = 0.0f;
    int tri = -1;
};

inline bool ray_aabb(Vec3 o, Vec3 inv_d, Vec3 lo, Vec3 hi, float tmax) {
    float t0 = 0.0f;
    float t1 = tmax;
    for (int a = 0; a < 3; ++a) {
        const float oo = a == 0 ? o.x : (a == 1 ? o.y : o.z);
        const float id = a == 0 ? inv_d.x : (a == 1 ? inv_d.y : inv_d.z);
        const float l = a == 0 ? lo.x : (a == 1 ? lo.y : lo.z);
        const float h = a == 0 ? hi.x : (a == 1 ? hi.y : hi.z);
        float ta = (l - oo) * id;
        float tb = (h - oo) * id;
        if (ta > tb) std::swap(ta, tb);
        t0 = std::max(t0, ta);
        t1 = std::min(t1, tb);
        if (t0 > t1) return false;
    }
    return true;
}

inline bool ray_tri(const Ray& r, const Tri& t, float tmax, Hit& hit) {
    const Vec3 e1 = t.b - t.a;
    const Vec3 e2 = t.c - t.a;
    const Vec3 p = cross(r.d, e2);
    const float det = dot(e1, p);
    if (std::fabs(det) < 1e-9f) return false;
    const float inv = 1.0f / det;
    const Vec3 s = r.o - t.a;
    const float u = dot(s, p) * inv;
    if (u < -1e-6f || u > 1.0f + 1e-6f) return false;
    const Vec3 q = cross(s, e1);
    const float v = dot(r.d, q) * inv;
    if (v < -1e-6f || u + v > 1.0f + 1e-6f) return false;
    const float tt = dot(e2, q) * inv;
    if (tt < 1e-4f || tt >= tmax || tt >= hit.t) return false;
    hit.t = tt;
    hit.u = u;
    hit.v = v;
    return true;
}

bool intersect(const Bvh& bvh, const std::vector<Tri>& tris, const Ray& r, float tmax, Hit& hit) {
    if (bvh.nodes.empty()) return false;
    const Vec3 inv_d{1.0f / r.d.x, 1.0f / r.d.y, 1.0f / r.d.z};
    int stack[64];
    int sp = 0;
    stack[sp++] = 0;
    bool found = false;
    while (sp > 0) {
        const Bvh::Node& n = bvh.nodes[stack[--sp]];
        if (!ray_aabb(r.o, inv_d, n.lo, n.hi, std::min(tmax, hit.t))) continue;
        if (n.left < 0) {
            for (int i = 0; i < n.count; ++i) {
                const int ti = bvh.order[n.start + i];
                if (ray_tri(r, tris[ti], tmax, hit)) {
                    hit.tri = ti;
                    found = true;
                }
            }
        } else {
            if (sp + 2 > 64) continue;
            stack[sp++] = n.left;
            stack[sp++] = n.right;
        }
    }
    return found;
}

inline bool occluded(const Bvh& bvh, const std::vector<Tri>& tris, Vec3 p, Vec3 d, float tmax) {
    Hit h;
    return intersect(bvh, tris, Ray{p, d}, tmax, h);
}

// ---------------------------------------------------------------------------
// Lights: the same conventions as the preview renderer (software.cpp) —
// Sun direction is the negation of the travel direction, a Spot travels
// along -Z — but physical falloff: a Point is colour*intensity/d^2,
// cut to zero past `range`, where the preview used 1/(1+0.1d^2).
// ---------------------------------------------------------------------------

struct PTLight {
    LightType type = LightType::Sun;
    Vec3 pos{0, 0, 0};
    Vec3 to{0, 1, 0};
    Vec3 col{1, 1, 1};
    float range = 0.0f;
    float angle_deg = 60.0f;
};

std::vector<PTLight> collect_lights(const Scene& scene) {
    std::vector<PTLight> out;
    for (size_t li = 0; li < scene.nodes.size(); ++li) {
        const Node& n = scene.nodes[li];
        if (n.type != NodeType::Light) continue;
        PTLight l;
        l.type = n.light;
        l.col = srgb_to_linear(n.light_color) * n.light_intensity;
        l.range = n.light_range;
        l.angle_deg = n.light_angle_deg;
        const Mat4 w = scene.world_matrix(static_cast<int>(li));
        l.pos = transform_point(w, {0, 0, 0});
        const Vec3 travel = normalize(transform_dir(w, {0, 0, -1}));
        l.to = n.light == LightType::Spot ? travel : Vec3{-travel.x, -travel.y, -travel.z};
        out.push_back(l);
    }
    return out;
}

// ---------------------------------------------------------------------------
// Environment (v2.0 P11 slice 2): the scene's IBL source, built once per
// render from Scene::env. Colours are stored sRGB in the scene (like
// light colours) and converted here, so the tracer always works in
// linear. A texture env is a lat-long map sampled like a texture;
// the procedural sky is a gradient from zenith to horizon above the
// horizon and a flat ground colour below it.
// ---------------------------------------------------------------------------

// Forward declarations: defined with the GGX model below, used by
// the environment code first.
inline void tangent_frame(Vec3 n, Vec3& t, Vec3& b);
inline Vec3 fresnel_schlick(float cos_theta, Vec3 f0);

struct EnvMap {
    bool enabled = false;
    float intensity = 1.0f;
    Vec3 zenith{0, 0, 0};
    Vec3 horizon{0, 0, 0};
    Vec3 ground{0, 0, 0};
    DecodedTex tex;
    bool has_tex = false;
};

EnvMap build_env(const Scene& scene) {
    EnvMap e;
    if (!scene.env.enabled) return e;
    e.enabled = true;
    e.intensity = std::max(0.0f, scene.env.intensity);
    e.zenith = srgb_to_linear(scene.env.zenith);
    e.horizon = srgb_to_linear(scene.env.horizon);
    e.ground = srgb_to_linear(scene.env.ground);
    if (scene.env.mode == "texture" && scene.env.tex >= 0 &&
        scene.env.tex < static_cast<int>(scene.textures.size())) {
        const Texture& t = scene.textures[static_cast<size_t>(scene.env.tex)];
        std::string derr;
        if (t.mime_type == "image/png" && decode_png_rgba(t.bytes, e.tex.w, e.tex.h, e.tex.rgba, derr)) {
            e.tex.ok = true;
            e.has_tex = true;
        }
        // An undecodable texture env falls back to the procedural sky:
        // the render never refuses a scene over an env texture, and
        // the fallback is visible in the pixels, not hidden.
    }
    return e;
}

// Radiance arriving from `dir` (a unit direction pointing away from
// the shading point, toward the environment).
Vec3 env_radiance(const EnvMap& e, Vec3 dir) {
    if (!e.enabled) return {0, 0, 0};
    if (e.has_tex) {
        const float u = std::atan2(dir.z, dir.x) / 6.2831853f + 0.5f;
        const float v = std::acos(std::clamp(dir.y, -1.0f, 1.0f)) / 3.14159265f;
        const Vec3 s = sample_tex(e.tex, Vec2{u, v}, true);
        return srgb_to_linear(s) * e.intensity;
    }
    if (dir.y >= 0.0f) {
        const float t = std::pow(dir.y, 0.7f);
        return lerp(e.horizon, e.zenith, t) * e.intensity;
    }
    return e.ground * e.intensity;
}

// Diffuse irradiance from the environment: E = pi * mean radiance
// over the cosine-weighted hemisphere. The 24 directions are a
// fixed Fibonacci lattice (cos theta uniform in [0,1], phi on the
// golden angle), so the result is deterministic — no RNG, no noise
// in the env term at any sample count.
Vec3 env_irradiance(const EnvMap& e, Vec3 n) {
    if (!e.enabled) return {0, 0, 0};
    Vec3 t, b;
    tangent_frame(n, t, b);
    Vec3 sum{0, 0, 0};
    const int N = 24;
    for (int i = 0; i < N; ++i) {
        const float cos_t = (float(i) + 0.5f) / float(N);
        const float sin_t = std::sqrt(std::max(0.0f, 1.0f - cos_t * cos_t));
        const float phi = float(i) * 2.399963f;
        const Vec3 d = t * (std::cos(phi) * sin_t) + b * (std::sin(phi) * sin_t) + n * cos_t;
        sum = sum + env_radiance(e, normalize(d));
    }
    return sum * (3.14159265f / float(N));
}

// Specular environment reflection: an 8-tap cone sample around the
// reflection direction, the cone widening with roughness, times the
// Schlick Fresnel. This stands in for a prefiltered environment
// map — it is not a GGX convolution, and the tests do not claim it
// is. For a mirror (roughness ~ 0) the cone collapses and the result
// is the plain mirror reflection.
Vec3 env_specular(const EnvMap& e, Vec3 r, Vec3 v, Vec3 n, const TriMat& m) {
    if (!e.enabled) return {0, 0, 0};
    const float f0_diel =
        std::pow((m.ior - 1.0f) / (m.ior + 1.0f), 2.0f) * m.specular_factor;
    const Vec3 f0 = lerp(m.specular_color * f0_diel, m.albedo, m.metallic);
    const float ndv = std::max(dot(n, v), 0.0f);
    const Vec3 f = fresnel_schlick(ndv, f0);
    Vec3 t, b;
    tangent_frame(r, t, b);
    const float spread = std::max(0.02f, m.roughness) * 0.7f;
    static const float offs[8][2] = {{-1, -1}, {-1, 1}, {1, -1}, {1, 1},
                                     {-1, 0}, {1, 0}, {0, -1}, {0, 1}};
    Vec3 sum{0, 0, 0};
    for (const auto& o : offs) {
        const Vec3 d = normalize(r + t * (o[0] * spread * 0.5f) + b * (o[1] * spread * 0.5f));
        sum = sum + env_radiance(e, d);
    }
    return f * (sum * (1.0f / 8.0f));
}

// ---------------------------------------------------------------------------
// Tracer context: everything a path needs, built once per render.
// ---------------------------------------------------------------------------

struct PTContext {
    const FlatScene* flat = nullptr;
    const Bvh* bvh = nullptr;
    const std::vector<Tri>* tris = nullptr;
    std::vector<PTLight> lights;
    EnvMap env;
    float fog_density = 0.0f;
    Vec3 fog_albedo{1, 1, 1};
    float fog_g = 0.0f;
    bool fog_on() const { return fog_density > 0.0f; }
    float fog_transmittance(float dist) const {
        return fog_on() ? std::exp(-fog_density * dist) : 1.0f;
    }
    /// Bounded heterogeneous volumes (v4.0 P8). Unlike the fog,
    /// whose Sun is treated as outside the medium, a cloud sits
    /// inside the scene: it attenuates every light's shadow ray,
    /// the Sun included, by exp(-tau) with tau the optical depth
    /// along the segment (deterministic quadrature, so a
    /// direct-only render stays noise-free).
    const std::vector<CloudVolume>* clouds = nullptr;
    bool clouds_on() const { return clouds && !clouds->empty(); }
    float cloud_transmittance(Vec3 o, Vec3 d, float tmax) const {
        if (!clouds_on()) return 1.0f;
        float tau = 0.0f;
        for (const CloudVolume& c : *clouds)
            tau += cloud_optical_depth(c, o, d, tmax, 64);
        return std::exp(-tau);
    }
};

// ---------------------------------------------------------------------------
// GGX microfacet model (Walter et al.): D, Schlick-GGX G1, Schlick F.
// ---------------------------------------------------------------------------

inline float ggx_d(float ndh, float alpha) {
    const float a2 = alpha * alpha;
    const float denom = ndh * ndh * (a2 - 1.0f) + 1.0f;
    return a2 / (3.14159265f * denom * denom);
}

inline float ggx_g1(float ndv, float alpha) {
    const float k = alpha * 0.5f;
    return ndv / (ndv * (1.0f - k) + k);
}

inline Vec3 fresnel_schlick(float cos_theta, Vec3 f0) {
    const float m = std::pow(std::max(0.0f, 1.0f - cos_theta), 5.0f);
    return f0 + (Vec3{1, 1, 1} - f0) * m;
}

inline void tangent_frame(Vec3 n, Vec3& t, Vec3& b) {
    t = std::fabs(n.y) > 0.9f ? normalize(cross(Vec3{1, 0, 0}, n))
                              : normalize(cross(Vec3{0, 1, 0}, n));
    b = cross(n, t);
}

inline Vec3 cosine_sample(Vec3 n, Rng& rng) {
    const float u1 = rng.next_f();
    const float u2 = rng.next_f();
    const float r = std::sqrt(u1);
    const float phi = 6.2831853f * u2;
    Vec3 t, b;
    tangent_frame(n, t, b);
    return t * (std::cos(phi) * r) + b * (std::sin(phi) * r) + n * std::sqrt(std::max(0.0f, 1.0f - u1));
}

inline Vec3 ggx_sample(Vec3 n, float alpha, Rng& rng) {
    const float u1 = rng.next_f();
    const float u2 = rng.next_f();
    const float phi = 6.2831853f * u1;
    const float cos_theta = std::sqrt((1.0f - u2) / (1.0f + (alpha * alpha - 1.0f) * u2));
    const float sin_theta = std::sqrt(std::max(0.0f, 1.0f - cos_theta * cos_theta));
    Vec3 t, b;
    tangent_frame(n, t, b);
    return t * (std::cos(phi) * sin_theta) + b * (std::sin(phi) * sin_theta) + n * cos_theta;
}

// Direct light at a hit point, by next-event estimation over every
// punctual light, each with its own shadow ray, plus diffuse
// irradiance from the environment. Deterministic: no random choice
// is made here, so the direct component of a render is exact up to
// float rounding, and a direct-only render (bounces 0) is
// noise-free. Diffuse and specular are returned separately so the
// render passes can attribute them. With `skip_shadow` the
// occlusion test is skipped: the shadow pass compares the two, so
// it measures occlusion and nothing else. Fog attenuates a
// Point/Spot shadow ray by exp(-density * distance); the Sun is
// treated as outside the medium and is not attenuated.
struct DirectOut {
    Vec3 diffuse{0, 0, 0};
    Vec3 specular{0, 0, 0};
};

DirectOut direct_light(Vec3 p, Vec3 n, Vec3 v, const TriMat& m, const PTContext& ctx,
                       bool skip_shadow) {
    // Dielectric F0 from IOR (KHR_materials_ior/specular): at the
    // default ior 1.5, specular_factor 1, white specular colour this
    // is exactly the old 0.04, so opaque materials render unchanged.
    const float f0_diel =
        std::pow((m.ior - 1.0f) / (m.ior + 1.0f), 2.0f) * m.specular_factor;
    const Vec3 f0 = lerp(m.specular_color * f0_diel, m.albedo, m.metallic);
    // Transmission replaces the diffuse fraction it carries
    // (KHR_materials_transmission semantics).
    const Vec3 diff = m.albedo * (1.0f - m.metallic) *
                      (1.0f - m.transmission * (1.0f - m.metallic));
    const float alpha = std::max(0.02f, m.roughness) * std::max(0.02f, m.roughness);
    const float ndv_raw = dot(n, v);
    const float ndv = std::max(ndv_raw, 1e-4f);
    DirectOut out;
    const Vec3 origin = p + n * 1e-4f;
    for (const PTLight& l : ctx.lights) {
        Vec3 dir;
        Vec3 e{0, 0, 0};
        float tmax = 1e30f;
        if (l.type == LightType::Sun) {
            dir = l.to;
            e = l.col;
        } else {
            const Vec3 d = l.pos - p;
            const float dist = length(d);
            if (dist < 1e-6f) continue;
            if (l.range > 0.0f && dist > l.range) continue;
            dir = d * (1.0f / dist);
            e = l.col / (dist * dist);
            e = e * ctx.fog_transmittance(dist);
            tmax = dist;
            if (l.type == LightType::Spot) {
                const float cos_a = dot(dir * -1.0f, l.to);
                const float outer = std::cos(deg2rad(l.angle_deg * 0.5f));
                const float inner = std::cos(deg2rad(l.angle_deg * 0.375f));
                float cone = 0.0f;
                if (cos_a >= inner) cone = 1.0f;
                else if (cos_a > outer) cone = (cos_a - outer) / (inner - outer);
                e = e * cone;
                if (cone <= 0.0f) continue;
            }
        }
        const float ndl = dot(n, dir);
        if (ndl <= 0.0f) continue;
        e = e * ctx.cloud_transmittance(origin, dir, tmax);
        if (!skip_shadow && occluded(*ctx.bvh, *ctx.tris, origin, dir, tmax)) continue;
        out.diffuse = out.diffuse + diff * (1.0f / 3.14159265f) * e * ndl;
        // Specular only when the viewer is on the lit side of the
        // surface: with dot(n, v) <= 0 the half-vector is degenerate
        // (dir + v can be the zero vector) and the GGX denominator
        // 4*ndl*ndv blows up on the clamped 1e-4. The normal path
        // always faces n at the ray, so this only fires for a caller
        // that evaluates light on the far side of a surface — the
        // SSS exit point, which uses the diffuse lobe only.
        if (ndv_raw > 0.0f) {
            const Vec3 h = normalize(dir + v);
            const float ndh = std::max(dot(n, h), 0.0f);
            const float vdh = std::max(dot(v, h), 0.0f);
            const float d = ggx_d(ndh, alpha);
            const float g = ggx_g1(ndl, alpha) * ggx_g1(ndv, alpha);
            const Vec3 f = fresnel_schlick(vdh, f0);
            out.specular = out.specular + f * (d * g / (4.0f * ndl * ndv)) * e * ndl;
        }
    }
    // Environment diffuse irradiance, added to the diffuse lobe. The
    // specular env term lives in env_specular and is added by the
    // caller, because it needs the view direction. The occlusion
    // map scales this indirect term (glTF semantics: occlusion
    // attenuates indirect light, never direct punctual light).
    if (ctx.env.enabled)
        out.diffuse = out.diffuse + diff * (1.0f / 3.14159265f) *
                                        env_irradiance(ctx.env, n) * m.occlusion;
    return out;
}

// Diffuse irradiance at a point (punctual lights with shadows and
// fog attenuation, plus the environment), without the albedo/pi
// factor. The light bake evaluates the same quantity the tracer
// does, so a baked texel and a direct-only render of the same point
// agree by construction instead of by coincidence.
Vec3 diffuse_irradiance(Vec3 p, Vec3 n, const PTContext& ctx) {
    Vec3 e{0, 0, 0};
    const Vec3 origin = p + n * 1e-4f;
    for (const PTLight& l : ctx.lights) {
        Vec3 dir;
        Vec3 le{0, 0, 0};
        float tmax = 1e30f;
        if (l.type == LightType::Sun) {
            dir = l.to;
            le = l.col;
        } else {
            const Vec3 d = l.pos - p;
            const float dist = length(d);
            if (dist < 1e-6f) continue;
            if (l.range > 0.0f && dist > l.range) continue;
            dir = d * (1.0f / dist);
            le = l.col / (dist * dist);
            le = le * ctx.fog_transmittance(dist);
            tmax = dist;
            if (l.type == LightType::Spot) {
                const float cos_a = dot(dir * -1.0f, l.to);
                const float outer = std::cos(deg2rad(l.angle_deg * 0.5f));
                const float inner = std::cos(deg2rad(l.angle_deg * 0.375f));
                float cone = 0.0f;
                if (cos_a >= inner) cone = 1.0f;
                else if (cos_a > outer) cone = (cos_a - outer) / (inner - outer);
                le = le * cone;
                if (cone <= 0.0f) continue;
            }
        }
        const float ndl = dot(n, dir);
        if (ndl <= 0.0f) continue;
        le = le * ctx.cloud_transmittance(origin, dir, tmax);
        if (occluded(*ctx.bvh, *ctx.tris, origin, dir, tmax)) continue;
        e = e + le * ndl;
    }
    if (ctx.env.enabled) e = e + env_irradiance(ctx.env, n);
    return e;
}

// ---------------------------------------------------------------------------
// Volumes (v2.0 P11 slice 2): homogeneous fog, Henyey-Greenstein phase.
// ---------------------------------------------------------------------------

inline float hg_phase(float cos_theta, float g) {
    if (std::fabs(g) < 1e-4f) return 1.0f / (4.0f * 3.14159265f);
    const float g2 = g * g;
    const float denom = 1.0f + g2 - 2.0f * g * cos_theta;
    return (1.0f - g2) / (4.0f * 3.14159265f * denom * std::sqrt(std::max(denom, 1e-9f)));
}

// Sample a new travel direction around the incoming travel direction
// `d` from the Henyey-Greenstein phase function (isotropic when g=0).
Vec3 hg_sample(Vec3 d, float g, Rng& rng) {
    const float u = rng.next_f();
    float cos_theta;
    if (std::fabs(g) < 1e-4f) {
        cos_theta = 2.0f * u - 1.0f;
    } else {
        const float g2 = g * g;
        const float t = (1.0f - g2) / (1.0f + g * (2.0f * u - 1.0f));
        cos_theta = (1.0f + g2 - t * t) / (2.0f * g);
        cos_theta = std::clamp(cos_theta, -1.0f, 1.0f);
    }
    const float sin_theta = std::sqrt(std::max(0.0f, 1.0f - cos_theta * cos_theta));
    const float phi = 6.2831853f * rng.next_f();
    Vec3 t, b;
    tangent_frame(d, t, b);
    return t * (std::cos(phi) * sin_theta) + b * (std::sin(phi) * sin_theta) + d * cos_theta;
}

// In-scattered radiance at a scatter point `p`, toward the camera:
// next-event estimation over the punctual lights (shadow ray
// attenuated by the fog between the point and the light) plus the
// environment integrated over the full sphere with the phase
// function. `travel` is the direction the ray was travelling when
// it scattered. The scattering albedo is NOT in here: the caller
// multiplies by it once, for the scatter event.
Vec3 volume_direct(Vec3 p, Vec3 travel, const PTContext& ctx,
                   float phase_g) {
    Vec3 out{0, 0, 0};
    const Vec3 origin = p;
    for (const PTLight& l : ctx.lights) {
        Vec3 dir;
        Vec3 e{0, 0, 0};
        float tmax = 1e30f;
        if (l.type == LightType::Sun) {
            dir = l.to;
            e = l.col;
        } else {
            const Vec3 d = l.pos - p;
            const float dist = length(d);
            if (dist < 1e-6f) continue;
            if (l.range > 0.0f && dist > l.range) continue;
            dir = d * (1.0f / dist);
            e = l.col / (dist * dist);
            e = e * ctx.fog_transmittance(dist);
            tmax = dist;
            if (l.type == LightType::Spot) {
                const float cos_a = dot(dir * -1.0f, l.to);
                const float outer = std::cos(deg2rad(l.angle_deg * 0.5f));
                const float inner = std::cos(deg2rad(l.angle_deg * 0.375f));
                float cone = 0.0f;
                if (cos_a >= inner) cone = 1.0f;
                else if (cos_a > outer) cone = (cos_a - outer) / (inner - outer);
                e = e * cone;
                if (cone <= 0.0f) continue;
            }
        }
        e = e * ctx.cloud_transmittance(origin, dir, tmax);
        if (occluded(*ctx.bvh, *ctx.tris, origin, dir, tmax)) continue;
        const float cos_theta = dot(dir, travel);
        out = out + e * hg_phase(cos_theta, phase_g);
    }
    if (ctx.env.enabled) {
        // Full-sphere quadrature with the same fixed Fibonacci
        // lattice the env irradiance uses (32 taps here): in-scatter
        // is phase * L integrated over directions, so the quadrature
        // carries the 4*pi solid-angle factor.
        Vec3 t, b;
        tangent_frame(travel, t, b);
        Vec3 sum{0, 0, 0};
        const int N = 32;
        for (int i = 0; i < N; ++i) {
            const float z = 1.0f - 2.0f * (float(i) + 0.5f) / float(N);
            const float r = std::sqrt(std::max(0.0f, 1.0f - z * z));
            const float phi = float(i) * 2.399963f;
            const Vec3 d = t * (std::cos(phi) * r) + b * (std::sin(phi) * r) + travel * z;
            sum = sum + env_radiance(ctx.env, normalize(d)) * hg_phase(z, phase_g);
        }
        out = out + sum * (4.0f * 3.14159265f / float(N));
    }
    return out;
}

// One camera ray's worth of path tracing, split into render
// passes. `bounces` is the number of BSDF bounces after the primary
// hit; 0 is direct light only. The diffuse, specular and emission
// lobes are accumulated separately (each hit's direct light is
// attributed to the lobe that produced it, under the single
// throughput the tracer carries), so diffuse + specular + emission
// is exactly the total radiance the old tracer returned. `shadow`
// and `depth` are primary-hit only: shadow is the fraction of direct
// light that survived occlusion, depth is the primary-hit distance
// divided by `depth_far`, clamped to 1 (a miss reads as far).
struct PathResult {
    Vec3 diffuse{0, 0, 0};
    Vec3 specular{0, 0, 0};
    Vec3 emission{0, 0, 0};
    float shadow = 1.0f;
    float depth = 1.0f;
};

PathResult trace_path(const PTContext& ctx, Ray ray, int bounces, Rng& rng, float depth_far) {
    const FlatScene& flat = *ctx.flat;
    const std::vector<Tri>& tris = *ctx.tris;
    const Bvh& bvh = *ctx.bvh;
    PathResult res;
    Vec3 throughput{1, 1, 1};
    // Transmission medium state (v5 slice 6): the volume the path is
    // currently inside, if any. Single-medium model (named limit):
    // nested transmissive volumes share the innermost state, and a
    // transmissive occluder still casts a full shadow (no caustics).
    float medium_ior = 1.0f;
    Vec3 medium_atten{1, 1, 1};
    float medium_atten_dist = 0.0f;
    float medium_thickness = 0.0f;
    // Russian roulette after the second bounce: keep the path with
    // probability q and scale the throughput by 1/q, so the
    // estimator stays unbiased while long paths die cheaply.
    auto roulette = [&]() -> bool {
        const float q =
            std::clamp(std::max({throughput.x, throughput.y, throughput.z}), 0.05f, 0.95f);
        if (rng.next_f() > q) return false;
        throughput = throughput * (1.0f / q);
        return true;
    };
    for (int b = 0; b <= bounces; ++b) {
        Hit hit;
        const bool has_hit = intersect(bvh, tris, ray, 1e30f, hit);
        // The environment sphere sits 100 units away for fog: a ray
        // through fog scatters before it gets there, so the env is
        // fogged like anything else at that distance.
        const float seg = has_hit ? hit.t : 100.0f;
        // Volume free-flight: the homogeneous fog samples its
        // collision distance directly; each cloud (v4.0 P8) is
        // delta-tracked against its density majorant. The nearest
        // real collision among all media wins, with that medium's
        // albedo and phase. With no clouds the RNG stream is
        // exactly the fog-only one, so existing renders replay
        // unchanged.
        float vol_s = 1e30f;
        Vec3 vol_albedo{1, 1, 1};
        float vol_g = 0.0f;
        if (ctx.fog_on()) {
            const float u = std::max(1e-7f, 1.0f - rng.next_f());
            const float s = -std::log(u) / ctx.fog_density;
            if (s < seg) {
                vol_s = s;
                vol_albedo = ctx.fog_albedo;
                vol_g = ctx.fog_g;
            }
        }
        if (ctx.clouds_on()) {
            for (const CloudVolume& cloud : *ctx.clouds) {
                if (cloud.density <= 0.0f) continue;
                float t0, t1;
                if (!cloud_ray_interval(cloud, ray.o, ray.d, seg, t0, t1))
                    continue;
                // Delta tracking: candidate collisions from the
                // majorant (density, since the shape field is in
                // [0, 1]), accepted with probability sigma/majorant.
                float t = t0;
                while (true) {
                    const float u = std::max(1e-7f, 1.0f - rng.next_f());
                    t += -std::log(u) / cloud.density;
                    if (t >= t1 || t >= vol_s) break;
                    const float sigma =
                        cloud_density(cloud, ray.o + ray.d * t);
                    if (rng.next_f() * cloud.density < sigma) {
                        vol_s = t;
                        vol_albedo = cloud.albedo;
                        vol_g = cloud.g;
                        break;
                    }
                }
            }
        }
        if (vol_s < seg) {
            const Vec3 q = ray.o + ray.d * vol_s;
            res.diffuse = res.diffuse + throughput * vol_albedo *
                                            volume_direct(q, ray.d, ctx, vol_g);
            throughput = throughput * vol_albedo;
            if (b == bounces) break;
            const Vec3 nd = hg_sample(ray.d, vol_g, rng);
            ray = Ray{q + nd * 1e-4f, nd};
            if (b >= 2 && !roulette()) break;
            continue;
        }
        if (medium_ior > 1.0f && medium_atten_dist > 0.0f) {
            // Beer-Lambert over the path inside the volume. A miss
            // means the ray left through open geometry (a sheet):
            // the declared thickness is the honest path estimate.
            const float path = has_hit ? hit.t : medium_thickness;
            const float e = path / medium_atten_dist;
            throughput = throughput * Vec3{std::pow(medium_atten.x, e),
                                           std::pow(medium_atten.y, e),
                                           std::pow(medium_atten.z, e)};
        }
        if (!has_hit) {
            // A miss returns the environment radiance in the ray's
            // direction (black when no environment is enabled).
            res.diffuse = res.diffuse + throughput * env_radiance(ctx.env, ray.d);
            break;
        }
        const Tri& t = tris[hit.tri];
        const float w = 1.0f - hit.u - hit.v;
        Vec3 p = ray.o + ray.d * hit.t;
        Vec3 n = normalize(t.na * w + t.nb * hit.u + t.nc * hit.v);
        if (dot(n, ray.d) > 0.0f) n = n * -1.0f;  // triangles are double-sided
        const Vec3 v = ray.d * -1.0f;
        const TriMat m = flat.at(t, w, hit.u, hit.v);
        // Normal map perturbs the shading normal for everything
        // below: direct light, environment, SSS entry and the
        // bounce direction all see the same surface.
        n = flat.perturb_normal(t, w, hit.u, hit.v, n, v);
        if (b == 0) res.depth = std::clamp(hit.t / depth_far, 0.0f, 1.0f);
        if (m.emission > 0.0f) res.emission = res.emission + throughput * m.emissive_rgb;
        const DirectOut dl = direct_light(p, n, v, m, ctx, false);
        res.diffuse = res.diffuse + throughput * dl.diffuse;
        res.specular = res.specular + throughput * dl.specular;
        if (ctx.env.enabled) {
            const Vec3 r = reflect(v, n);
            res.specular = res.specular + throughput * m.occlusion *
                                              env_specular(ctx.env, r, v, n, m);
        }
        if (b == 0) {
            const DirectOut no_shadow = direct_light(p, n, v, m, ctx, true);
            const float with_lum = luminance(dl.diffuse + dl.specular);
            const float without_lum = luminance(no_shadow.diffuse + no_shadow.specular);
            res.shadow = without_lum > 1e-6f ? std::clamp(with_lum / without_lum, 0.0f, 1.0f) : 1.0f;
        }
        // SSS (slice 2): single-pass slab transmission. Cast along
        // the incoming direction to the first exit face, evaluate the
        // direct light arriving at the exit point (facing back into
        // the slab), and attenuate by exp(-thickness / sss_scale).
        if (m.sss > 0.0f) {
            Hit th;
            if (intersect(bvh, tris, Ray{p + ray.d * 1e-3f, ray.d}, 1e30f, th)) {
                const Tri& et = tris[th.tri];
                Vec3 en = normalize(cross(et.b - et.a, et.c - et.a));
                if (dot(en, ray.d) < 0.0f) en = en * -1.0f;
                const Vec3 ep = p + ray.d * (1e-3f + th.t);
                const float ew = 1.0f - th.u - th.v;
                const TriMat em = flat.at(et, ew, th.u, th.v);
                // Only the diffuse lobe transmits: the back face's
                // specular reflection leaves the slab on the far side
                // and never reaches the front face, and its
                // half-vector is degenerate here (the view direction
                // into the slab is exactly opposite the light).
                const DirectOut transmitted = direct_light(ep, en, ray.d * -1.0f, em, ctx, false);
                const float atten = std::exp(-th.t / m.sss_scale);
                res.diffuse = res.diffuse + throughput * m.sss * atten * transmitted.diffuse;
            }
        }
        if (b == bounces) break;
        // Occlusion attenuates indirect light: everything this path
        // gathers from further bounces is indirect at this surface,
        // so the throughput carries the factor from here on. Direct
        // light and emission at this hit were already added unscaled.
        throughput = throughput * m.occlusion;
        const float f0_diel =
            std::pow((m.ior - 1.0f) / (m.ior + 1.0f), 2.0f) * m.specular_factor;
        const Vec3 f0 = lerp(m.specular_color * f0_diel, m.albedo, m.metallic);
        const float trans_frac = m.transmission * (1.0f - m.metallic);
        const Vec3 diff = m.albedo * (1.0f - m.metallic) * (1.0f - trans_frac);
        const float wd = luminance(diff);
        const float ws = luminance(f0);
        const float wt = trans_frac;
        if (wd + ws + wt < 1e-6f) break;
        const Vec3 origin = p + n * 1e-4f;
        const float pick = rng.next_f() * (wd + ws + wt);
        if (wt > 0.0f && pick >= wd + ws) {
            // Transmission lobe: refract by Snell through a GGX
            // microfacet normal (roughness frosts the glass), exact
            // Fresnel decides the carried fraction, TIR reflects and
            // stays in the medium. Entering sets the medium state;
            // hitting a transmissive surface from inside exits to air.
            const bool entering = medium_ior <= 1.0f;
            const float eta = entering ? 1.0f / m.ior : medium_ior;
            const float alpha = std::max(0.02f, m.roughness);
            Vec3 h = ggx_sample(n, alpha * alpha, rng);
            if (dot(h, v) < 0.0f) h = h * -1.0f;
            const float cos_i = std::clamp(dot(v, h), 0.0f, 1.0f);
            const float sin2_t = eta * eta * (1.0f - cos_i * cos_i);
            if (sin2_t >= 1.0f) {
                // Total internal reflection.
                const Vec3 l = reflect(v, h);
                ray = Ray{p + l * 1e-4f, l};
            } else {
                const float cos_t = std::sqrt(1.0f - sin2_t);
                const float n1 = entering ? 1.0f : medium_ior;
                const float n2 = entering ? m.ior : 1.0f;
                const float rs = (n1 * cos_i - n2 * cos_t) / (n1 * cos_i + n2 * cos_t);
                const float rp = (n1 * cos_t - n2 * cos_i) / (n1 * cos_t + n2 * cos_i);
                const float fres = 0.5f * (rs * rs + rp * rp);
                throughput = throughput * (1.0f - fres);
                const Vec3 l = normalize(ray.d * eta + h * (eta * cos_i - cos_t));
                ray = Ray{p + l * 1e-4f, l};
                if (entering) {
                    medium_ior = m.ior;
                    medium_atten = m.attenuation_color;
                    medium_atten_dist = m.attenuation_distance;
                    medium_thickness = m.thickness;
                } else {
                    medium_ior = 1.0f;
                    medium_atten_dist = 0.0f;
                }
            }
        } else if (pick < wd) {
            throughput = throughput * diff;
            ray = Ray{origin, cosine_sample(n, rng)};
        } else {
            const float alpha = std::max(0.02f, m.roughness);
            const float a2 = alpha * alpha;
            const Vec3 h = ggx_sample(n, a2, rng);
            const Vec3 l = reflect(v, h);
            const float ndl = dot(n, l);
            if (ndl <= 0.0f) break;
            const float ndv = std::max(dot(n, v), 1e-4f);
            const float ndh = std::max(dot(n, h), 1e-4f);
            const float vdh = std::max(dot(v, h), 0.0f);
            const Vec3 f = fresnel_schlick(vdh, f0);
            const float g = ggx_g1(ndl, a2) * ggx_g1(ndv, a2);
            throughput = throughput * (f * (g * vdh / (ndh * ndv)));
            ray = Ray{origin, l};
        }
        if (b >= 2 && !roulette()) break;
    }
    return res;
}

struct PTCam {
    Vec3 eye{4.2f, 2.8f, 5.4f};
    Vec3 fwd{0, 0, -1};
    Vec3 right{1, 0, 0};
    Vec3 up{0, 1, 0};
    float tan_half = 0.4663f;
    float aspect = 1.0f;
};

// Same camera choice as the preview renderer: the active camera node
// when there is one, otherwise an auto-fit over the mesh nodes.
PTCam make_pt_cam(const Scene& scene, int w, int h) {
    PTCam c;
    c.aspect = float(w) / float(h);
    Vec3 eye{4.2f, 2.8f, 5.4f};
    Vec3 center{0, 0.4f, 0};
    float fov = 50.0f;
    float roll_deg = 0.0f;
    const int ci = scene.active_camera;
    if (ci >= 0 && ci < static_cast<int>(scene.nodes.size()) && scene.nodes[ci].type == NodeType::Camera) {
        const Node& n = scene.nodes[ci];
        eye = n.translation;
        center = eye + camera_forward(n.rotation_deg);
        fov = n.fov_deg;
        roll_deg = n.rotation_deg.z;
    } else {
        Vec3 lo{1e9f, 1e9f, 1e9f}, hi{-1e9f, -1e9f, -1e9f};
        bool any = false;
        for (const auto& n : scene.nodes) {
            if (n.type != NodeType::Mesh) continue;
            lo.x = std::min(lo.x, n.translation.x);
            lo.y = std::min(lo.y, n.translation.y);
            lo.z = std::min(lo.z, n.translation.z);
            hi.x = std::max(hi.x, n.translation.x);
            hi.y = std::max(hi.y, n.translation.y);
            hi.z = std::max(hi.z, n.translation.z);
            any = true;
        }
        if (any) center = (lo + hi) * 0.5f;
        eye = center + Vec3{4.2f, 2.6f, 5.2f};
    }
    c.eye = eye;
    c.fwd = normalize(center - eye);
    const Vec3 up_hint = std::fabs(c.fwd.y) > 0.999f ? Vec3{0, 0, -1} : Vec3{0, 1, 0};
    c.right = normalize(cross(c.fwd, up_hint));
    c.up = cross(c.right, c.fwd);
    if (roll_deg != 0.0f) {
        // Same convention as camera_up: positive roll tips the top
        // of the camera toward screen-right.
        const float roll = deg2rad(roll_deg);
        const Vec3 r0 = c.right, u0 = c.up;
        c.right = r0 * std::cos(roll) - u0 * std::sin(roll);
        c.up = u0 * std::cos(roll) + r0 * std::sin(roll);
    }
    c.tan_half = std::tan(deg2rad(fov) * 0.5f);
    return c;
}

}  // namespace

bool render_pathtrace(const Scene& scene, const PathTraceSettings& st, Preview& out,
                      PathTraceStats& stats, std::string& err, PathTracePasses* passes_out) {
    const auto t0 = std::chrono::steady_clock::now();
    FlatScene flat;
    if (!flat.build(scene, err)) return false;
    Bvh bvh;
    bvh.build(flat.tris);
    PTContext ctx;
    ctx.flat = &flat;
    ctx.bvh = &bvh;
    ctx.tris = &flat.tris;
    ctx.lights = collect_lights(scene);
    ctx.env = build_env(scene);
    ctx.fog_density = scene.fog.enabled ? std::max(0.0f, scene.fog.density) : 0.0f;
    ctx.fog_albedo = scene.fog.albedo;
    ctx.fog_g = std::clamp(scene.fog.g, -1.0f, 1.0f);
    ctx.clouds = &scene.clouds;
    const PTCam cam = make_pt_cam(scene, st.width, st.height);

    // Requested passes, validated up front so a bad name fails before
    // any pixels are traced.
    std::vector<std::string> pass_names;
    if (!st.passes.empty()) {
        size_t at = 0;
        while (at <= st.passes.size()) {
            const size_t comma = st.passes.find(',', at);
            std::string name = st.passes.substr(at, comma == std::string::npos
                                                      ? std::string::npos
                                                      : comma - at);
            name.erase(0, name.find_first_not_of(" \t"));
            name.erase(name.find_last_not_of(" \t") + 1);
            if (name != "diffuse" && name != "specular" && name != "emission" &&
                name != "shadow" && name != "depth") {
                err = "unknown render pass '" + name +
                      "'; known: diffuse, specular, emission, shadow, depth";
                return false;
            }
            if (std::find(pass_names.begin(), pass_names.end(), name) == pass_names.end())
                pass_names.push_back(name);
            if (comma == std::string::npos) break;
            at = comma + 1;
        }
    }

    out.w = st.width;
    out.h = st.height;
    out.rgba.assign(static_cast<size_t>(st.width) * st.height * 4, 0);
    std::map<std::string, Preview> pass_imgs;
    for (const std::string& name : pass_names) {
        Preview p;
        p.w = st.width;
        p.h = st.height;
        p.rgba.assign(static_cast<size_t>(st.width) * st.height * 4, 0);
        pass_imgs[name] = std::move(p);
    }
    Vec3 mean{0, 0, 0};
    int hits = 0;
    const int w = st.width;
    const int h = st.height;
    auto to_bytes = [](Vec3 lin) {
        const Vec3 srgb = linear_to_srgb(Vec3{clamp01(lin.x), clamp01(lin.y), clamp01(lin.z)});
        return std::array<uint8_t, 3>{static_cast<uint8_t>(clamp01(srgb.x) * 255.0f + 0.5f),
                                      static_cast<uint8_t>(clamp01(srgb.y) * 255.0f + 0.5f),
                                      static_cast<uint8_t>(clamp01(srgb.z) * 255.0f + 0.5f)};
    };
    for (int y = 0; y < h; ++y) {
        for (int x = 0; x < w; ++x) {
            const size_t px = static_cast<size_t>(y) * w + x;
            PathResult acc;
            // The per-path defaults (shadow 1, depth 1: a miss reads
            // as far and fully lit) are for a single path, not for
            // the sum — the accumulator starts at zero or every pass
            // counts one phantom fully-lit far sample (1/8 = 0.125
            // reads as sRGB 99 in the umbra).
            acc.shadow = 0.0f;
            acc.depth = 0.0f;
            for (int s = 0; s < st.samples; ++s) {
                Rng rng(splitmix64(st.seed ^ (px * 0x9E3779B97F4A7C15ULL) ^
                                   (static_cast<uint64_t>(s) * 0xBF58476D1CE4E5B9ULL)));
                const float jx = rng.next_f();
                const float jy = rng.next_f();
                const float nx = 2.0f * (float(x) + jx) / float(w) - 1.0f;
                const float ny = 1.0f - 2.0f * (float(y) + jy) / float(h);
                const Vec3 dir = normalize(cam.fwd + cam.right * (nx * cam.tan_half * cam.aspect) +
                                           cam.up * (ny * cam.tan_half));
                const PathResult r = trace_path(ctx, Ray{cam.eye, dir}, st.bounces, rng, st.depth_far);
                acc.diffuse = acc.diffuse + r.diffuse;
                acc.specular = acc.specular + r.specular;
                acc.emission = acc.emission + r.emission;
                acc.shadow += r.shadow;
                acc.depth += r.depth;
            }
            const float inv = 1.0f / float(st.samples);
            acc.diffuse = acc.diffuse * inv;
            acc.specular = acc.specular * inv;
            acc.emission = acc.emission * inv;
            acc.shadow *= inv;
            acc.depth *= inv;
            {
                // Hit fraction is measured on the unjittered primary ray
                // through the pixel centre, not on the sampled paths, so
                // it is the same number at any sample count.
                const float nx = 2.0f * (float(x) + 0.5f) / float(w) - 1.0f;
                const float ny = 1.0f - 2.0f * (float(y) + 0.5f) / float(h);
                const Vec3 dir = normalize(cam.fwd + cam.right * (nx * cam.tan_half * cam.aspect) +
                                           cam.up * (ny * cam.tan_half));
                Hit ph;
                if (intersect(bvh, flat.tris, Ray{cam.eye, dir}, 1e30f, ph)) ++hits;
            }
            const Vec3 lin = (acc.diffuse + acc.specular + acc.emission) * st.exposure;
            mean = mean + lin;
            const std::array<uint8_t, 3> b = to_bytes(lin);
            const size_t i = px * 4;
            out.rgba[i] = b[0];
            out.rgba[i + 1] = b[1];
            out.rgba[i + 2] = b[2];
            out.rgba[i + 3] = 255;
            // Passes carry the same exposure and sRGB encoding as the
            // main image, so decoding them back to linear and summing
            // diffuse + specular + emission reproduces the main image
            // up to 8-bit quantisation. Shadow and depth are scalar
            // passes, stored as grey.
            for (const std::string& name : pass_names) {
                Preview& pp = pass_imgs[name];
                std::array<uint8_t, 3> pb{0, 0, 0};
                if (name == "diffuse") pb = to_bytes(acc.diffuse * st.exposure);
                else if (name == "specular") pb = to_bytes(acc.specular * st.exposure);
                else if (name == "emission") pb = to_bytes(acc.emission * st.exposure);
                else if (name == "shadow") {
                    const float g = linear_to_srgb(clamp01(acc.shadow)) * 255.0f + 0.5f;
                    pb = {uint8_t(g), uint8_t(g), uint8_t(g)};
                } else if (name == "depth") {
                    const float g = linear_to_srgb(clamp01(acc.depth)) * 255.0f + 0.5f;
                    pb = {uint8_t(g), uint8_t(g), uint8_t(g)};
                }
                pp.rgba[i] = pb[0];
                pp.rgba[i + 1] = pb[1];
                pp.rgba[i + 2] = pb[2];
                pp.rgba[i + 3] = 255;
            }
        }
    }
    if (passes_out) passes_out->images = std::move(pass_imgs);
    const float n = float(w) * float(h);
    stats.width = w;
    stats.height = h;
    stats.samples = st.samples;
    stats.bounces = st.bounces;
    stats.triangles = static_cast<int>(flat.tris.size());
    stats.seed = st.seed;
    stats.exposure = st.exposure;
    stats.seconds = std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count();
    stats.hit_fraction = n > 0.0f ? float(hits) / n : 0.0f;
    stats.mean = mean * (1.0f / n);
    return true;
}

// ---------------------------------------------------------------------------
// Light baking (v2.0 P11 slice 2).
//
// The bake walks the target mesh's UV layout texel by texel (the same
// UV-triangle lookup `texture_bake` uses, rebuilt here on a small
// uniform grid because the grid in unwrap.cpp is file-local), finds
// the surface point and interpolated corner normal, and evaluates
// the direct diffuse radiance there with the tracer's own
// `diffuse_irradiance` — punctual lights with shadows and fog
// attenuation, plus environment irradiance. No indirect bounces:
// a bake is direct light, and the op says so. The result is stored
// sRGB-encoded like every texture in the store, so a baked texel
// decoded back to linear matches a direct-only render of the same
// point up to 8-bit quantisation.
// ---------------------------------------------------------------------------

namespace {

struct BakeUvGrid {
    int res = 32;
    std::vector<std::vector<int>> cells;
};

BakeUvGrid build_bake_grid(const std::vector<UvTri>& tris) {
    BakeUvGrid g;
    g.cells.assign(static_cast<size_t>(g.res) * g.res, {});
    auto cell_of = [&](float v) {
        return std::max(0, std::min(g.res - 1, static_cast<int>(v * g.res)));
    };
    for (int ti = 0; ti < static_cast<int>(tris.size()); ++ti) {
        const UvTri& t = tris[static_cast<size_t>(ti)];
        float ulo = 1e9f, uhi = -1e9f, vlo = 1e9f, vhi = -1e9f;
        for (int c = 0; c < 3; ++c) {
            ulo = std::min(ulo, t.uv[c].x);
            uhi = std::max(uhi, t.uv[c].x);
            vlo = std::min(vlo, t.uv[c].y);
            vhi = std::max(vhi, t.uv[c].y);
        }
        for (int y = cell_of(vlo); y <= cell_of(vhi); ++y)
            for (int x = cell_of(ulo); x <= cell_of(uhi); ++x)
                g.cells[(static_cast<size_t>(y) * g.res + x)].push_back(ti);
    }
    return g;
}

bool lookup_bake_uv(const BakeUvGrid& g, const std::vector<UvTri>& tris, Vec2 uv, int& tri_out,
                    double& w0, double& w1, double& w2) {
    const int cx = std::max(0, std::min(g.res - 1, static_cast<int>(uv.x * g.res)));
    const int cy = std::max(0, std::min(g.res - 1, static_cast<int>(uv.y * g.res)));
    for (int ti : g.cells[(static_cast<size_t>(cy) * g.res + cx)]) {
        const UvTri& t = tris[static_cast<size_t>(ti)];
        const double d = (t.uv[1].y - t.uv[2].y) * (t.uv[0].x - t.uv[2].x) +
                         (t.uv[2].x - t.uv[1].x) * (t.uv[0].y - t.uv[2].y);
        if (std::fabs(d) < 1e-12) continue;
        const double a = ((t.uv[1].y - t.uv[2].y) * (uv.x - t.uv[2].x) +
                          (t.uv[2].x - t.uv[1].x) * (uv.y - t.uv[2].y)) / d;
        const double b = ((t.uv[2].y - t.uv[0].y) * (uv.x - t.uv[2].x) +
                          (t.uv[0].x - t.uv[2].x) * (uv.y - t.uv[2].y)) / d;
        const double c = 1.0 - a - b;
        if (a < -1e-9 || b < -1e-9 || c < -1e-9) continue;
        tri_out = ti;
        w0 = a;
        w1 = b;
        w2 = c;
        return true;
    }
    return false;
}

}  // namespace

bool bake_light_map(const Scene& scene, int node_idx, const Mesh& target, const Material& mat,
                    int size, LightBakeResult& out, std::string& err) {
    if (size < 1 || size > 2048) {
        err = "bake size must be 1..2048, got " + std::to_string(size);
        return false;
    }
    if (!target.has_uv) {
        err = "light_bake: mesh '" + target.name + "' has no UVs";
        return false;
    }
    const std::vector<UvTri> tris = mesh_uv_triangles(target);
    if (tris.empty()) {
        err = "light_bake: mesh '" + target.name + "' has no usable UV triangles";
        return false;
    }
    FlatScene flat;
    if (!flat.build(scene, err)) return false;
    Bvh bvh;
    bvh.build(flat.tris);
    PTContext ctx;
    ctx.flat = &flat;
    ctx.bvh = &bvh;
    ctx.tris = &flat.tris;
    ctx.lights = collect_lights(scene);
    ctx.env = build_env(scene);
    ctx.fog_density = scene.fog.enabled ? std::max(0.0f, scene.fog.density) : 0.0f;
    ctx.fog_albedo = scene.fog.albedo;
    ctx.fog_g = std::clamp(scene.fog.g, -1.0f, 1.0f);
    ctx.clouds = &scene.clouds;
    const Mat4 wmat =
        node_idx >= 0 && node_idx < static_cast<int>(scene.nodes.size())
            ? scene.world_matrix(node_idx)
            : Mat4{};
    const Vec3 albedo =
        mat.albedo_space == ColorSpace::SRGB ? srgb_to_linear(mat.albedo) : mat.albedo;
    const Vec3 diff = albedo * (1.0f - std::clamp(mat.metallic, 0.0f, 1.0f));
    const BakeUvGrid grid = build_bake_grid(tris);
    Preview img;
    img.w = size;
    img.h = size;
    img.rgba.assign(static_cast<size_t>(size) * size * 4, 0);
    int covered = 0;
    Vec3 mean{0, 0, 0};
    for (int y = 0; y < size; ++y) {
        for (int x = 0; x < size; ++x) {
            const Vec2 uv{float(x + 0.5) / float(size), float(y + 0.5) / float(size)};
            int ti = -1;
            double w0 = 0, w1 = 0, w2 = 0;
            if (!lookup_bake_uv(grid, tris, uv, ti, w0, w1, w2)) continue;
            const UvTri& t = tris[static_cast<size_t>(ti)];
            Vec3 p = t.p[0] * float(w0) + t.p[1] * float(w1) + t.p[2] * float(w2);
            // Interpolated corner normals, in the same triangulated fan
            // order the UV triangles use. mesh_uv_triangles only returns
            // triangles when corner_attr holds three entries per
            // triangulated face, so these indices always exist here.
            Vec3 n = target.corner_attr[static_cast<size_t>(ti) * 3 + 0].n * float(w0) +
                     target.corner_attr[static_cast<size_t>(ti) * 3 + 1].n * float(w1) +
                     target.corner_attr[static_cast<size_t>(ti) * 3 + 2].n * float(w2);
            if (length(n) < 1e-6f) {
                n = normalize(cross(t.p[1] - t.p[0], t.p[2] - t.p[0]));
            } else {
                n = normalize(n);
            }
            p = transform_point(wmat, p);
            n = normalize(transform_dir(wmat, n));
            const Vec3 radiance = diff * (1.0f / 3.14159265f) * diffuse_irradiance(p, n, ctx);
            mean = mean + radiance;
            ++covered;
            const Vec3 srgb = linear_to_srgb(Vec3{clamp01(radiance.x), clamp01(radiance.y),
                                                   clamp01(radiance.z)});
            const size_t o = (static_cast<size_t>(y) * size + x) * 4;
            img.rgba[o] = static_cast<uint8_t>(clamp01(srgb.x) * 255.0f + 0.5f);
            img.rgba[o + 1] = static_cast<uint8_t>(clamp01(srgb.y) * 255.0f + 0.5f);
            img.rgba[o + 2] = static_cast<uint8_t>(clamp01(srgb.z) * 255.0f + 0.5f);
            img.rgba[o + 3] = 255;
        }
    }
    if (covered == 0) {
        err = "light_bake: no texel of '" + target.name + "' hit a UV triangle";
        return false;
    }
    if (!encode_png(img, out.png, err)) return false;
    out.ok = true;
    out.width = size;
    out.height = size;
    out.covered = double(covered) / double(size * size);
    out.sampled_texels = covered;
    out.mean = mean * (1.0f / float(covered));
    return true;
}

}  // namespace kiln
