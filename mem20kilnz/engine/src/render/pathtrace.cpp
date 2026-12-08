#include "pathtrace.hpp"

#include "../core/math.hpp"
#include "../scene/texture.hpp"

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
    int tex_base = -1;
    int tex_mr = -1;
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
                tm.tex_base = m.tex_base_color;
                tm.tex_mr = m.tex_metallic_roughness;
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
            for (int ti : {m.tex_base, m.tex_mr}) {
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

    // Effective material at a hit: albedo times the base-colour texture
    // (bilinear, repeat wrap), roughness/metallic from the
    // metallic-roughness texture when one decoded (glTF: green =
    // roughness, blue = metallic). Normal, occlusion and emissive
    // textures are not sampled by this slice — named here so the gap
    // is visible, not discovered later.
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
        return m;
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
// punctual light, each with its own shadow ray. Deterministic: no
// random choice is made here, so the direct component of a render is
// exact up to float rounding, and a direct-only render (bounces 0)
// is noise-free.
Vec3 direct_light(Vec3 p, Vec3 n, Vec3 v, const TriMat& m, const std::vector<PTLight>& lights,
                  const Bvh& bvh, const std::vector<Tri>& tris) {
    const Vec3 f0 = lerp(Vec3{0.04f, 0.04f, 0.04f}, m.albedo, m.metallic);
    const Vec3 diff = m.albedo * (1.0f - m.metallic);
    const float alpha = std::max(0.02f, m.roughness) * std::max(0.02f, m.roughness);
    const float ndv = std::max(dot(n, v), 1e-4f);
    Vec3 out{0, 0, 0};
    const Vec3 origin = p + n * 1e-4f;
    for (const PTLight& l : lights) {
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
        if (occluded(bvh, tris, origin, dir, tmax)) continue;
        out = out + diff * (1.0f / 3.14159265f) * e * ndl;
        const Vec3 h = normalize(dir + v);
        const float ndh = std::max(dot(n, h), 0.0f);
        const float vdh = std::max(dot(v, h), 0.0f);
        const float d = ggx_d(ndh, alpha);
        const float g = ggx_g1(ndl, alpha) * ggx_g1(ndv, alpha);
        const Vec3 f = fresnel_schlick(vdh, f0);
        out = out + f * (d * g / (4.0f * ndl * ndv)) * e * ndl;
    }
    return out;
}

// One camera ray's worth of path tracing. `bounces` is the number of
// BSDF bounces after the primary hit; 0 is direct light only.
Vec3 trace_path(const Bvh& bvh, const std::vector<Tri>& tris, const FlatScene& flat,
                const std::vector<PTLight>& lights, Ray ray, int bounces, Rng& rng) {
    Vec3 radiance{0, 0, 0};
    Vec3 throughput{1, 1, 1};
    for (int b = 0; b <= bounces; ++b) {
        Hit hit;
        if (!intersect(bvh, tris, ray, 1e30f, hit)) break;
        const Tri& t = tris[hit.tri];
        const float w = 1.0f - hit.u - hit.v;
        Vec3 p = ray.o + ray.d * hit.t;
        Vec3 n = normalize(t.na * w + t.nb * hit.u + t.nc * hit.v);
        if (dot(n, ray.d) > 0.0f) n = n * -1.0f;  // triangles are double-sided
        const Vec3 v = ray.d * -1.0f;
        const TriMat m = flat.at(t, w, hit.u, hit.v);
        if (m.emission > 0.0f) radiance = radiance + throughput * (m.albedo * m.emission);
        radiance = radiance + throughput * direct_light(p, n, v, m, lights, bvh, tris);
        if (b == bounces) break;
        const Vec3 f0 = lerp(Vec3{0.04f, 0.04f, 0.04f}, m.albedo, m.metallic);
        const Vec3 diff = m.albedo * (1.0f - m.metallic);
        const float wd = luminance(diff);
        const float ws = luminance(f0);
        if (wd + ws < 1e-6f) break;
        const Vec3 origin = p + n * 1e-4f;
        if (rng.next_f() < wd / (wd + ws)) {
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
        // Russian roulette after the second bounce: keep the path with
        // probability q and scale the throughput by 1/q, so the
        // estimator stays unbiased while long paths die cheaply.
        if (b >= 2) {
            const float q = std::clamp(std::max({throughput.x, throughput.y, throughput.z}), 0.05f, 0.95f);
            if (rng.next_f() > q) break;
            throughput = throughput * (1.0f / q);
        }
    }
    return radiance;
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
    const int ci = scene.active_camera;
    if (ci >= 0 && ci < static_cast<int>(scene.nodes.size()) && scene.nodes[ci].type == NodeType::Camera) {
        const Node& n = scene.nodes[ci];
        eye = n.translation;
        center = eye + camera_forward(n.rotation_deg);
        fov = n.fov_deg;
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
    c.tan_half = std::tan(deg2rad(fov) * 0.5f);
    return c;
}

}  // namespace

bool render_pathtrace(const Scene& scene, const PathTraceSettings& st, Preview& out,
                      PathTraceStats& stats, std::string& err) {
    const auto t0 = std::chrono::steady_clock::now();
    FlatScene flat;
    if (!flat.build(scene, err)) return false;
    Bvh bvh;
    bvh.build(flat.tris);
    const std::vector<PTLight> lights = collect_lights(scene);
    const PTCam cam = make_pt_cam(scene, st.width, st.height);

    out.w = st.width;
    out.h = st.height;
    out.rgba.assign(static_cast<size_t>(st.width) * st.height * 4, 0);
    Vec3 mean{0, 0, 0};
    int hits = 0;
    const int w = st.width;
    const int h = st.height;
    for (int y = 0; y < h; ++y) {
        for (int x = 0; x < w; ++x) {
            const size_t px = static_cast<size_t>(y) * w + x;
            Vec3 acc{0, 0, 0};
            for (int s = 0; s < st.samples; ++s) {
                Rng rng(splitmix64(st.seed ^ (px * 0x9E3779B97F4A7C15ULL) ^
                                   (static_cast<uint64_t>(s) * 0xBF58476D1CE4E5B9ULL)));
                const float jx = rng.next_f();
                const float jy = rng.next_f();
                const float nx = 2.0f * (float(x) + jx) / float(w) - 1.0f;
                const float ny = 1.0f - 2.0f * (float(y) + jy) / float(h);
                const Vec3 dir = normalize(cam.fwd + cam.right * (nx * cam.tan_half * cam.aspect) +
                                           cam.up * (ny * cam.tan_half));
                acc = acc + trace_path(bvh, flat.tris, flat, lights, Ray{cam.eye, dir}, st.bounces, rng);
            }
            acc = acc * (1.0f / float(st.samples));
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
            const Vec3 lin = acc * st.exposure;
            mean = mean + lin;
            const Vec3 srgb = linear_to_srgb(Vec3{clamp01(lin.x), clamp01(lin.y), clamp01(lin.z)});
            const size_t i = px * 4;
            out.rgba[i] = static_cast<uint8_t>(clamp01(srgb.x) * 255.0f + 0.5f);
            out.rgba[i + 1] = static_cast<uint8_t>(clamp01(srgb.y) * 255.0f + 0.5f);
            out.rgba[i + 2] = static_cast<uint8_t>(clamp01(srgb.z) * 255.0f + 0.5f);
            out.rgba[i + 3] = 255;
        }
    }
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

}  // namespace kiln
