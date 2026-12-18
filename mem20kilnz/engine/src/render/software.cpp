#include "software.hpp"

#include "../core/ambient_occlusion.hpp"
#include "../core/contact_shadow.hpp"
#include "../core/samples.hpp"
#include "../scene/texture.hpp"

#define STB_IMAGE_WRITE_IMPLEMENTATION
#include <stb_image_write.h>

#include <algorithm>
#include <cmath>
#include <fstream>
#include <map>

namespace kiln {
namespace {

/// One scene light, evaluated for the shading pass (v1.5 Pillar 4).
///
/// `col` is the scene colour (sRGB) times the intensity, the same
/// convention the old single-sun code used, so a scene with one Sun
/// renders the way it did before the sign fix below — only brighter
/// where it was wrong. `to` is the direction FROM a surface TO the
/// light for a Sun; for a Spot it is the direction the cone travels.
/// `pos` is the world position (Point/Spot). `range` 0 = unlimited.
struct LightEval {
    LightType type = LightType::Sun;
    Vec3 pos{0, 0, 0};
    Vec3 to{0, 1, 0};
    Vec3 col{1, 0.96f, 0.90f};
    float range = 0.0f;
    float angle_deg = 60.0f;
};

struct Cam {
    Mat4 view;
    Mat4 proj;
    Vec3 eye;
    Vec3 sun_dir;
    std::vector<LightEval> lights;
    // Kept so the shading pass can rebuild a pixel's view ray: the projective
    // view-projection is never inverted wholesale, we go back through view
    // space instead, and that needs the same fov/aspect the projection used.
    float fov = 50.0f;
    float aspect = 1.0f;
};

Cam make_cam(const Scene& scene, int w, int h) {
    Cam c;
    int ci = scene.active_camera;
    Vec3 eye{4.2f, 2.8f, 5.4f};
    Vec3 center{0, 0.4f, 0};
    Vec3 euler{0, 0, 0};
    bool have_camera = false;
    float fov = 50;
    if (ci >= 0 && ci < static_cast<int>(scene.nodes.size()) && scene.nodes[ci].type == NodeType::Camera) {
        const Node& n = scene.nodes[ci];
        eye = n.translation;
        euler = n.rotation_deg;
        have_camera = true;
        center = eye + camera_forward(n.rotation_deg);
        fov = n.fov_deg;
    } else {
        Vec3 lo{1e9, 1e9, 1e9}, hi{-1e9, -1e9, -1e9};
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
    c.fov = fov;
    c.aspect = float(w) / float(h);
    // Camera nodes carry roll in rotation_deg.z (v4.5 slice 5);
    // camera_view with roll 0 is exactly the old look_at.
    c.view = have_camera ? camera_view(eye, euler)
                         : look_at(eye, center, {0, 1, 0});
    c.proj = perspective(fov, c.aspect, 0.05f, 200.0f);
    c.sun_dir = normalize(Vec3{0.45f, 0.82f, 0.35f});
    for (size_t li = 0; li < scene.nodes.size(); ++li) {
        const Node& n = scene.nodes[li];
        if (n.type != NodeType::Light) continue;
        LightEval ev;
        ev.type = n.light;
        ev.col = n.light_color * n.light_intensity;
        ev.range = n.light_range;
        ev.angle_deg = n.light_angle_deg;
        const Mat4 w = scene.world_matrix(static_cast<int>(li));
        ev.pos = transform_point(w, {0, 0, 0});
        // Direction, and the sign that was wrong before Pillar 4: the
        // old code used transform_dir(R, {0,0,-1}) as the direction TO
        // the light, but that is the direction the light TRAVELS (a
        // camera looks down -Z, and a Sun rotated -50 deg about X looks
        // down at the scene). With that sign an authored Sun lit the
        // scene less than no light at all — measured Dec 8, 2026: a
        // cube with a default Sun rendered darker (mean 10.89) than
        // the same cube with no lights (11.14). The direction to the
        // light is the negation: transform_dir(R, {0,0,1}). For the
        // default Sun rotation {-50, 30, 0} that gives (0.32, 0.77,
        // 0.56), matching the old no-light fallback (0.45, 0.82, 0.35)
        // — which is how the rotation was designed, and the proof the
        // sign is now right. A Spot travels along -Z, so its cone axis
        // is the un-negated vector.
        const Vec3 travel = normalize(transform_dir(w, {0, 0, -1}));
        ev.to = n.light == LightType::Spot ? travel : Vec3{-travel.x, -travel.y, -travel.z};
        c.lights.push_back(ev);
        if (n.light == LightType::Sun) c.sun_dir = ev.to;
    }
    return c;
}

void put(Preview& img, int x, int y, Vec3 col) {
    if (x < 0 || y < 0 || x >= img.w || y >= img.h) return;
    size_t i = (static_cast<size_t>(y) * img.w + x) * 4;
    auto srgb = [](float x) {
        x = clamp01(x);
        return static_cast<uint8_t>(std::pow(x, 1.0f / 2.2f) * 255.0f + 0.5f);
    };
    img.rgba[i] = srgb(col.x);
    img.rgba[i + 1] = srgb(col.y);
    img.rgba[i + 2] = srgb(col.z);
    img.rgba[i + 3] = 255;
}

/// Lambert + Blinn-style specular from every light in the scene
/// (v1.5 Pillar 4). Before this pillar the renderer took one Sun and
/// ignored Point lights entirely — a point light above a cube changed
/// nothing in the render. Now:
///
/// - Sun: parallel rays from `to`, no falloff.
/// - Point: direction from the surface to the light position; falloff
///   is linear to zero at `range` when a range is set, else
///   1 / (1 + 0.1 * d^2) — documented, not physical, and the same for
///   every render, so it is deterministic.
/// - Spot: a Point light times a cone factor — 1 inside the inner
///   cone (0.75x the outer angle), 0 outside the outer cone, smooth
///   between.
///
/// With no lights at all the old default Sun is used, so a lightless
/// scene renders exactly as it did before this pillar.
Vec3 shade(Vec3 n, Vec3 albedo, Vec3 p, const std::vector<LightEval>& lights,
           float metallic) {
    n = normalize(n);
    const Vec3 ambient = albedo * Vec3{0.12f, 0.13f, 0.16f};
    Vec3 diff{0, 0, 0};
    Vec3 spec{0, 0, 0};
    auto add_light = [&](Vec3 to, Vec3 col, float att) {
        const float ndl = std::max(0.0f, dot(n, to));
        if (ndl <= 0.0f || att <= 0.0f) return;
        diff = diff + albedo * (1.0f - metallic * 0.7f) * col * (ndl * att);
        const float s = std::pow(ndl, 32.0f) * (0.08f + metallic * 0.5f) * att;
        spec = spec + col * s;
    };
    if (lights.empty()) {
        add_light(normalize(Vec3{0.45f, 0.82f, 0.35f}), {1.0f, 0.96f, 0.90f}, 1.0f);
        return ambient + diff + spec;
    }
    for (const LightEval& l : lights) {
        if (l.type == LightType::Sun) {
            add_light(l.to, l.col, 1.0f);
            continue;
        }
        const Vec3 d = l.pos - p;
        const float dist = length(d);
        if (dist < 1e-6f) continue;
        const Vec3 to = d * (1.0f / dist);
        float att = 0.0f;
        if (l.range > 0.0f) {
            att = dist >= l.range ? 0.0f : 1.0f - dist / l.range;
        } else {
            att = 1.0f / (1.0f + 0.1f * dist * dist);
        }
        if (l.type == LightType::Spot) {
            // Cone factor: cos of the angle between the travel
            // direction and the direction from the light to the
            // surface. Inside the inner cone it is 1, outside the
            // outer cone 0, smooth between.
            const float cos_a = dot(to * -1.0f, l.to);
            const float outer = std::cos(deg2rad(l.angle_deg * 0.5f));
            const float inner = std::cos(deg2rad(l.angle_deg * 0.375f));
            float cone = 0.0f;
            if (cos_a >= inner) cone = 1.0f;
            else if (cos_a > outer) cone = (cos_a - outer) / (inner - outer);
            att *= cone;
        }
        add_light(to, l.col, att);
    }
    return ambient + diff + spec;
}

/// A decoded base-colour texture for the preview rasteriser
/// (v4.0 P14). Before this slice the preview flat-shaded material
/// albedo and never sampled textures, so a textured asset previewed
/// — and sequencer-rendered, and tracked — as flat colour. The
/// path tracer already sampled base colour; the preview now does
/// too, with the same bilinear repeat-wrap convention. Only PNG
/// decodes (the engine has no JPEG decoder) and only TEXCOORD_0 is
/// read (Vertex carries one UV set); anything else falls back to
/// the flat albedo, exactly as the tracer falls back.
struct DecodedTex {
    int w = 0;
    int h = 0;
    std::vector<uint8_t> rgba;
    bool ok = false;
};

// v9 slice 1: the sampler returns alpha with colour. Before this the
// preview read RGB only, so an alpha-mask hair card rendered as a
// solid strip and its transparent gaps did not exist in any render.
struct TexSample {
    Vec3 rgb;
    float alpha = 1.0f;
};

TexSample sample_base_tex(const DecodedTex& t, Vec2 uv) {
    auto wrap = [](float x) {
        float f = std::fmod(x, 1.0f);
        return f < 0.0f ? f + 1.0f : f;
    };
    auto texel = [&](int x, int y) {
        x = ((x % t.w) + t.w) % t.w;
        y = ((y % t.h) + t.h) % t.h;
        const size_t i = (static_cast<size_t>(y) * t.w + x) * 4;
        return TexSample{{t.rgba[i] / 255.0f, t.rgba[i + 1] / 255.0f,
                          t.rgba[i + 2] / 255.0f},
                         t.rgba[i + 3] / 255.0f};
    };
    const float fx = wrap(uv.x) * t.w - 0.5f;
    const float fy = wrap(uv.y) * t.h - 0.5f;
    const int x0 = int(std::floor(fx));
    const int y0 = int(std::floor(fy));
    const float tx = fx - x0;
    const float ty = fy - y0;
    const TexSample c00 = texel(x0, y0), c10 = texel(x0 + 1, y0);
    const TexSample c01 = texel(x0, y0 + 1), c11 = texel(x0 + 1, y0 + 1);
    TexSample out;
    out.rgb = lerp(lerp(c00.rgb, c10.rgb, tx),
                   lerp(c01.rgb, c11.rgb, tx), ty);
    auto lerpf = [](float a, float b, float f) { return a + (b - a) * f; };
    out.alpha = lerpf(lerpf(c00.alpha, c10.alpha, tx),
                      lerpf(c01.alpha, c11.alpha, tx), ty);
    return out;
}

// ---------------------------------------------------------------------------
// Screen-space shading pass.
//
// Contact shadows and ambient occlusion both answer one question per pixel: for
// the surface this pixel shows, how much of the world around it stands in the
// way? Both read the sampled depth buffer the colour pass has just written, so
// both are pure software -- no GPU, no second geometry pass, no change to how
// the scene is rasterised.
//
// The depth buffer holds NDC z, which is nonlinear, so both passes first turn it
// back into w, the linear camera distance. That is what lets one thickness
// threshold mean the same thing near the camera and far from it.
// ---------------------------------------------------------------------------

// What the colour pass leaves behind for the shading pass to read. A pixel with
// hit == 0 is backdrop, a ground grid line or a selection marker: the pass
// leaves it exactly as it was drawn.
struct GBuffer {
    std::vector<float> depth;   // NDC z of the nearest triangle; smaller = nearer
    std::vector<Vec3> nrm;      // world-space normal of that triangle
    std::vector<uint8_t> hit;   // 1 = a triangle wrote this pixel
    void reset(int w, int h) {
        const size_t n = static_cast<size_t>(w) * h;
        depth.assign(n, 1e9f);
        nrm.assign(n, Vec3{});
        hit.assign(n, 0);
    }
};

// NDC z -> linear camera distance w. The perspective matrix maps view-space z to
// clip.z = m22*z + m23 with clip.w = -z, so z = m23 / (-ndc_z - m22) and the
// distance along the view axis is w = -z.
inline float ndc_z_to_w(float ndc_z, const Mat4& proj) {
    const float m22 = proj.at(2, 2);
    const float m23 = proj.at(2, 3);
    const float denom = -ndc_z - m22;
    if (std::abs(denom) < 1e-9f) return 1e9f;
    return -m23 / denom;
}

// World position of a pixel, rebuilt from its linear depth by going back through
// view space. The view half of the transform is affine, which invert_affine
// already covers, so the projective matrix is never inverted directly.
inline Vec3 world_from_pixel(int x, int y, float w_lin, const Cam& cam, const Mat4& inv_view, int w,
                             int h) {
    const float nx = 2.0f * (float(x) + 0.5f) / float(w) - 1.0f;
    const float ny = 1.0f - 2.0f * (float(y) + 0.5f) / float(h);
    const float f = 1.0f / std::tan(deg2rad(cam.fov) * 0.5f);
    const Vec3 view_p{nx * w_lin * cam.aspect / f, ny * w_lin / f, -w_lin};
    return transform_point(inv_view, view_p);
}

// Screen position and linear depth of a world point, or false when it is behind
// the camera and cannot be compared against the depth buffer at all.
inline bool to_screen(Vec3 p, const Mat4& vp, int w, int h, float& sx, float& sy, float& w_lin) {
    Vec4 c = mul(vp, Vec4{p, 1});
    if (c.w <= 1e-5f) return false;
    sx = (c.x / c.w * 0.5f + 0.5f) * float(w);
    sy = (1.0f - (c.y / c.w * 0.5f + 0.5f)) * float(h);
    w_lin = c.w;
    return true;
}

// March one screen-space segment and report the first depth-buffer sample that
// swallows it. Returns 1 when the ray is blocked on its first step, falling to
// ~0 when it is blocked only far away or never blocked at all -- so a blocker
// touching the surface reads far stronger than one floating above it, which is
// exactly what distinguishes a contact shadow from a plain drop shadow.
inline float march_occlusion(const GBuffer& gb, const Mat4& vp, const Mat4& proj, Vec3 from, Vec3 to,
                             int w, int h, int steps, float thickness) {
    float ax, ay, aw, bx, by, bw;
    if (!to_screen(from, vp, w, h, ax, ay, aw)) return 0.0f;
    if (!to_screen(to, vp, w, h, bx, by, bw)) return 0.0f;
    const float iw0 = 1.0f / aw;
    const float iw1 = 1.0f / bw;
    for (int s = 1; s <= steps; ++s) {
        const float t = float(s) / float(steps);
        const int ix = int(ax + (bx - ax) * t);
        const int iy = int(ay + (by - ay) * t);
        if (ix < 0 || iy < 0 || ix >= w || iy >= h) continue;
        const size_t id = static_cast<size_t>(iy) * w + ix;
        if (!gb.hit[id]) continue;
        const float ray_w = 1.0f / (iw0 + (iw1 - iw0) * t);  // perspective-correct w along the ray
        const float scene_w = ndc_z_to_w(gb.depth[id], proj);
        if (scene_w < ray_w - thickness) return 1.0f - t;    // nearer along the ray = stronger
    }
    return 0.0f;
}

// Contact shadow for one pixel: how much of the sun does the nearby geometry
// take away? A surface already turned away from the sun is already dark, so it
// is skipped rather than shadowed twice.
inline float sun_occlusion(const GBuffer& gb, const Mat4& vp, const Mat4& proj, Vec3 p, Vec3 n, Vec3 sun,
                           int w, int h) {
    if (dot(n, sun) <= 0.02f) return 0.0f;
    const Vec3 from = p + n * kContactShadowBias;
    const Vec3 to = from + sun * kContactShadowReach;
    return march_occlusion(gb, vp, proj, from, to, w, h, kContactShadowSteps, kContactShadowBias * 8.0f);
}

// Ambient occlusion for one pixel: probe a short hemisphere around the surface
// and count how many probes are swallowed. A crease or a cavity blocks more of
// its own hemisphere than a flat expanse does, so it darkens and the form reads.
inline float ambient_occlusion(const GBuffer& gb, const Mat4& vp, const Mat4& proj, Vec3 p, Vec3 n,
                               int w, int h) {
    // A fixed probe set, each reflected into the surface's hemisphere so the
    // probe count stays constant and the result does not jump as a normal turns.
    static const Vec3 kProbe[kAoDirections] = {
        {1, 0, 0}, {-1, 0, 0}, {0, 1, 0}, {0, 0, 1}, {0, 0, -1}, {0.577f, 0.577f, 0.577f}};
    const Vec3 base = p + n * kAoBias;
    int blocked = 0;
    for (int i = 0; i < kAoDirections; ++i) {
        Vec3 d = kProbe[i];
        const float dn = dot(d, n);
        if (dn < 0.0f) d = d - n * (2.0f * dn);  // mirror into the hemisphere
        d = normalize(d + n * 0.4f);             // and lift off the surface plane
        const Vec3 to = base + d * kAoReach;
        if (march_occlusion(gb, vp, proj, base, to, w, h, kAoSteps, kAoBias * 6.0f) > 0.0f) ++blocked;
    }
    return float(blocked) / float(kAoDirections);
}

// One tightening pass over an occlusion buffer so the shadow edge reads as a
// soft penumbra instead of a hard screen-space cutout. Neighbours that are not
// geometry are skipped rather than blended in, which keeps edges clean.
inline void soften_occlusion(std::vector<float>& v, const std::vector<uint8_t>& hit, int w, int h) {
    std::vector<float> out(v.size(), 0.0f);
    for (int y = 0; y < h; ++y) {
        for (int x = 0; x < w; ++x) {
            const size_t id = static_cast<size_t>(y) * w + x;
            if (!hit[id]) continue;
            float acc = v[id] * 2.0f;
            float wsum = 2.0f;
            if (x - 1 >= 0 && hit[id - 1]) { acc += v[id - 1]; wsum += 1.0f; }
            if (x + 1 < w && hit[id + 1]) { acc += v[id + 1]; wsum += 1.0f; }
            if (y - 1 >= 0 && hit[id - w]) { acc += v[id - w]; wsum += 1.0f; }
            if (y + 1 < h && hit[id + w]) { acc += v[id + w]; wsum += 1.0f; }
            out[id] = acc / wsum;
        }
    }
    v.swap(out);
}

// Apply both passes to a finished preview. Returns immediately when neither dial
// is set, so a render with the defaults never enters this code at all and is
// byte-identical to one made before the passes existed.
void apply_shading(Preview& img, const GBuffer& gb, const Scene& scene, int w, int h,
                   const Shading& sh) {
    if (sh.contact_shadow <= 0 && sh.ao <= 0) return;
    const Cam cam = make_cam(scene, w, h);
    const Mat4 vp = mul(cam.proj, cam.view);
    const Mat4 inv_view = invert_affine(cam.view);
    const size_t n = static_cast<size_t>(w) * h;
    const bool want_shadow = sh.contact_shadow > 0;
    const bool want_ao = sh.ao > 0;

    std::vector<float> shadow(n, 0.0f);
    std::vector<float> ao(n, 0.0f);
    for (int y = 0; y < h; ++y) {
        for (int x = 0; x < w; ++x) {
            const size_t id = static_cast<size_t>(y) * w + x;
            if (!gb.hit[id]) continue;
            const float w_lin = ndc_z_to_w(gb.depth[id], cam.proj);
            if (w_lin >= 1e8f) continue;
            const Vec3 p = world_from_pixel(x, y, w_lin, cam, inv_view, w, h);
            const Vec3 nrm = gb.nrm[id];
            if (want_shadow) shadow[id] = sun_occlusion(gb, vp, cam.proj, p, nrm, cam.sun_dir, w, h);
            if (want_ao) ao[id] = ambient_occlusion(gb, vp, cam.proj, p, nrm, w, h);
        }
    }
    if (want_shadow && kContactShadowSoften > 0) soften_occlusion(shadow, gb.hit, w, h);

    // The dials scale the computed occlusion. The per-pixel cost is fixed, so 1
    // and 4 differ only in how much of the accumulated occlusion is applied --
    // the dial changes the look, not the render time.
    const float shadow_amt = 0.18f * float(sh.contact_shadow);
    const float ao_amt = 0.16f * float(sh.ao);
    for (int y = 0; y < h; ++y) {
        for (int x = 0; x < w; ++x) {
            const size_t id = static_cast<size_t>(y) * w + x;
            if (!gb.hit[id]) continue;
            float f = 1.0f;
            if (shadow_amt > 0.0f) f *= std::max(0.0f, 1.0f - shadow[id] * shadow_amt);
            if (ao_amt > 0.0f) f *= std::max(0.0f, 1.0f - ao[id] * ao_amt);
            if (f >= 1.0f) continue;
            const size_t i = id * 4;
            img.rgba[i] = static_cast<uint8_t>(img.rgba[i] * f + 0.5f);
            img.rgba[i + 1] = static_cast<uint8_t>(img.rgba[i + 1] * f + 0.5f);
            img.rgba[i + 2] = static_cast<uint8_t>(img.rgba[i + 2] * f + 0.5f);
        }
    }
}

}  // namespace

// `gb` is filled only when the caller is going to run the shading pass; passing
// nullptr skips every write to it, so a render with the passes off stays on
// exactly the work it did before they existed.
static Preview render_preview_raw(const Scene& scene, int w, int h, GBuffer* gb) {
    Preview img;
    img.w = w;
    img.h = h;
    img.rgba.assign(static_cast<size_t>(w) * h * 4, 0);
    if (gb) gb->reset(w, h);
    std::vector<float> zbuf(static_cast<size_t>(w) * h, 1e9f);
    Cam cam = make_cam(scene, w, h);
    Mat4 vp = mul(cam.proj, cam.view);

    // Base-colour textures decoded once per render call, keyed by
    // texture index. A texture that does not decode stays in the
    // cache with ok=false so it is not retried per node.
    std::map<int, DecodedTex> tex_cache;
    for (const Material& m : scene.materials) {
        const int ti = m.tex_base_color;
        if (ti < 0 || ti >= static_cast<int>(scene.textures.size()) ||
            m.texcoord != 0 || tex_cache.count(ti))
            continue;
        DecodedTex dt;
        std::string derr;
        const Texture& tex = scene.textures[ti];
        if (tex.mime_type == "image/png" &&
            decode_png_rgba(tex.bytes, dt.w, dt.h, dt.rgba, derr))
            dt.ok = true;
        tex_cache[ti] = std::move(dt);
    }

    auto project = [&](Vec3 p, Vec3& ndc, float& wz) -> bool {
        Vec4 c = mul(vp, Vec4{p, 1});
        if (c.w <= 1e-5f) return false;
        ndc = {c.x / c.w, c.y / c.w, c.z / c.w};
        wz = c.w;
        return ndc.z > -1.2f && ndc.z < 1.2f;
    };

    // backdrop
    for (int y = 0; y < h; ++y) {
        float t = float(y) / float(h);
        Vec3 top{0.10f, 0.11f, 0.13f};
        Vec3 bot{0.16f, 0.15f, 0.14f};
        Vec3 col = lerp(bot, top, t);
        for (int x = 0; x < w; ++x) put(img, x, y, col);
    }

    // ground grid
    {
        const int lines = 21;
        float ext = 8;
        for (int i = 0; i < lines; ++i) {
            float t = (float(i) / (lines - 1)) * 2 * ext - ext;
            Vec3 a1{t, 0, -ext}, b1{t, 0, ext};
            Vec3 a2{-ext, 0, t}, b2{ext, 0, t};
            auto draw_line = [&](Vec3 a, Vec3 b, Vec3 col) {
                Vec3 na, nb;
                float wa, wb;
                if (!project(a, na, wa) || !project(b, nb, wb)) return;
                int x0 = int((na.x * 0.5f + 0.5f) * w);
                int y0 = int((1.0f - (na.y * 0.5f + 0.5f)) * h);
                int x1 = int((nb.x * 0.5f + 0.5f) * w);
                int y1 = int((1.0f - (nb.y * 0.5f + 0.5f)) * h);
                int dx = std::abs(x1 - x0), sx = x0 < x1 ? 1 : -1;
                int dy = -std::abs(y1 - y0), sy = y0 < y1 ? 1 : -1;
                int err = dx + dy;
                for (;;) {
                    if (x0 >= 0 && y0 >= 0 && x0 < w && y0 < h) {
                        size_t id = size_t(y0) * w + x0;
                        if (0.99f < zbuf[id]) put(img, x0, y0, col);
                    }
                    if (x0 == x1 && y0 == y1) break;
                    int e2 = 2 * err;
                    if (e2 >= dy) {
                        err += dy;
                        x0 += sx;
                    }
                    if (e2 <= dx) {
                        err += dx;
                        y0 += sy;
                    }
                }
            };
            Vec3 gc = (i == lines / 2) ? Vec3{0.42f, 0.28f, 0.18f} : Vec3{0.22f, 0.22f, 0.24f};
            draw_line(a1, b1, gc);
            draw_line(a2, b2, gc);
        }
    }

    // Transmission pass (v5 slice 6): transmissive triangles are
    // deferred until the opaque scene is finished, then blended
    // back-to-front over a snapshot of it, sampling the background
    // with a refraction offset. Named limits: screen-space (the
    // background must already be on screen), single snapshot (two
    // glass parts do not refract each other), blend in gamma space.
    // The path tracer is the physical reference.
    struct TransTri {
        Vec3 p0, p1, p2, n0, n1, n2, albedo;
        float metallic = 0;
        Vec2 uv0, uv1, uv2;
        const DecodedTex* tex = nullptr;
        float transmission = 0, ior = 1.5f, thickness = 0;
        Vec3 attenuation_color{1, 1, 1};
        float attenuation_distance = 0;
        bool double_sided = false;
        float depth = 0;  // centroid NDC z, larger = farther
        Material::AlphaMode alpha_mode = Material::AlphaMode::Opaque;
        float alpha_cutoff = 0.5f;
        float opacity = 1.0f;
    };
    std::vector<TransTri> trans_tris;
    const std::vector<uint8_t>* trans_bg = nullptr;

    auto raster = [&](Vec3 p0, Vec3 p1, Vec3 p2, Vec3 n0, Vec3 n1, Vec3 n2,
                      Vec3 albedo, float metallic, Vec2 uv0, Vec2 uv1,
                      Vec2 uv2, const DecodedTex* tex,
                      const TransTri* trans = nullptr,
                      Material::AlphaMode alpha_mode =
                          Material::AlphaMode::Opaque,
                      float alpha_cutoff = 0.5f, float opacity = 1.0f) {
        Vec3 q0, q1, q2;
        float w0, w1, w2;
        if (!project(p0, q0, w0) || !project(p1, q1, w1) || !project(p2, q2, w2)) return;
        auto to_s = [&](Vec3 q) {
            return Vec3{(q.x * 0.5f + 0.5f) * w, (1.0f - (q.y * 0.5f + 0.5f)) * h, q.z};
        };
        Vec3 s0 = to_s(q0), s1 = to_s(q1), s2 = to_s(q2);
        float area = (s1.x - s0.x) * (s2.y - s0.y) - (s1.y - s0.y) * (s2.x - s0.x);
        if (area > 0) {
            std::swap(s1, s2);
            std::swap(n1, n2);
            std::swap(w1, w2);
            std::swap(uv1, uv2);
            area = -area;
        }
        if (area > -1e-4f) return;
        int minx = std::max(0, int(std::floor(std::min({s0.x, s1.x, s2.x}))));
        int maxx = std::min(w - 1, int(std::ceil(std::max({s0.x, s1.x, s2.x}))));
        int miny = std::max(0, int(std::floor(std::min({s0.y, s1.y, s2.y}))));
        int maxy = std::min(h - 1, int(std::ceil(std::max({s0.y, s1.y, s2.y}))));
        auto edge = [](Vec3 a, Vec3 b, float x, float y) {
            return (b.x - a.x) * (y - a.y) - (b.y - a.y) * (x - a.x);
        };
        for (int y = miny; y <= maxy; ++y) {
            for (int x = minx; x <= maxx; ++x) {
                float px = x + 0.5f, py = y + 0.5f;
                float e0 = edge(s1, s2, px, py);
                float e1 = edge(s2, s0, px, py);
                float e2 = edge(s0, s1, px, py);
                if (e0 > 0 || e1 > 0 || e2 > 0) continue;
                float a = e0 / area, b = e1 / area, c = e2 / area;
                float z = a * s0.z + b * s1.z + c * s2.z;
                size_t id = size_t(y) * w + x;
                if (z >= zbuf[id]) continue;
                const Vec3 wp = p0 * a + p1 * b + p2 * c;
                Vec3 alb = albedo;
                float frag_alpha = opacity;
                if (tex && tex->ok) {
                    // Perspective-correct UV: interpolate uv/w and
                    // 1/w in screen space, divide per pixel. Screen-
                    // linear UVs swim on a swinging camera, which
                    // is exactly what sequencer renders and motion
                    // tracking cannot tolerate.
                    const float iw = a / w0 + b / w1 + c / w2;
                    const Vec2 uv{(uv0.x * a / w0 + uv1.x * b / w1 +
                                   uv2.x * c / w2) /
                                      iw,
                                  (uv0.y * a / w0 + uv1.y * b / w1 +
                                   uv2.y * c / w2) /
                                      iw};
                    const TexSample ts = sample_base_tex(*tex, uv);
                    alb = albedo * ts.rgb;
                    frag_alpha = opacity * ts.alpha;
                }
                // Alpha mask (hair cards): below cutoff the fragment
                // does not exist — no colour, no depth, no gbuffer.
                // Sorting-free by construction.
                if (alpha_mode == Material::AlphaMode::Mask &&
                    frag_alpha < alpha_cutoff)
                    continue;
                const bool blending =
                    alpha_mode == Material::AlphaMode::Blend &&
                    frag_alpha < 0.999f;
                if (blending && frag_alpha <= 0.0f) continue;
                if (!trans && !blending) zbuf[id] = z;
                Vec3 n = normalize(n0 * a + n1 * b + n2 * c);
                if (gb && !blending) {
                    gb->depth[id] = z;
                    gb->nrm[id] = n;
                    gb->hit[id] = 1;
                }
                Vec3 surf = shade(n, alb, wp, cam.lights, metallic);
                if (trans && trans_bg) {
                    // Fresnel-weighted transmitted background,
                    // attenuated by volume, offset by refraction.
                    const Vec3 view = normalize(cam.eye - wp);
                    const float ndv = std::clamp(std::abs(dot(n, view)), 0.0f, 1.0f);
                    const float f0 = std::pow((trans->ior - 1.0f) /
                                              (trans->ior + 1.0f), 2.0f);
                    const float fres = f0 + (1.0f - f0) *
                                                std::pow(1.0f - ndv, 5.0f);
                    const float eff = trans->transmission *
                                      (1.0f - metallic) * (1.0f - fres);
                    const float off = std::clamp(
                        (trans->ior - 1.0f) *
                            std::max(trans->thickness, 0.02f) * float(w) * 0.5f,
                        0.0f, 32.0f);
                    const int bx = std::clamp(x + int(n.x * off), 0, w - 1);
                    const int by = std::clamp(y - int(n.y * off), 0, h - 1);
                    const size_t bi = (size_t(by) * w + bx) * 4;
                    auto dec = [](uint8_t c) {
                        return std::pow(c / 255.0f, 2.2f);
                    };
                    Vec3 bg{dec((*trans_bg)[bi]), dec((*trans_bg)[bi + 1]),
                            dec((*trans_bg)[bi + 2])};
                    if (trans->attenuation_distance > 0.0f &&
                        trans->thickness > 0.0f) {
                        const float e = trans->thickness /
                                        trans->attenuation_distance;
                        bg = bg * Vec3{std::pow(trans->attenuation_color.x, e),
                                       std::pow(trans->attenuation_color.y, e),
                                       std::pow(trans->attenuation_color.z, e)};
                    }
                    surf = surf * (1.0f - eff) + bg * eff;
                }
                if (blending) {
                    // Composite over what is already there. Blend
                    // sorting is scene order (stated limit); mask
                    // cards above need no sorting at all.
                    const size_t bi = id * 4;
                    auto dec = [](uint8_t c) {
                        return std::pow(c / 255.0f, 2.2f);
                    };
                    const Vec3 bg{dec(img.rgba[bi]),
                                  dec(img.rgba[bi + 1]),
                                  dec(img.rgba[bi + 2])};
                    surf = surf * frag_alpha + bg * (1.0f - frag_alpha);
                }
                put(img, x, y, surf);
            }
        }
    };

    for (int ni = 0; ni < static_cast<int>(scene.nodes.size()); ++ni) {
        const Node& n = scene.nodes[ni];
        if (n.type != NodeType::Mesh || n.mesh < 0 || n.mesh >= static_cast<int>(scene.meshes.size())) continue;
        const Mesh& mesh0 = scene.meshes[n.mesh];
        Mesh mesh = mesh0;
        std::vector<Vec3> def;
        deform_positions(scene, ni, def);
        if (def.size() == mesh.positions.size()) mesh.positions = def;
        if (mesh0.lod > 0 && mesh0.lod <= int(mesh0.lods.size())) {
            mesh.positions = def.size() == mesh0.lods[mesh0.lod - 1].positions.size() ? def : mesh0.lods[mesh0.lod - 1].positions;
            mesh.faces = mesh0.lods[mesh0.lod - 1].faces;
        }
        mesh_sync_render(mesh);
        Mat4 M = scene.world_matrix(ni);
        Vec3 albedo{0.7f, 0.7f, 0.72f};
        float metallic = 0;
        const DecodedTex* tex = nullptr;
        const Material* node_mat = nullptr;
        if (n.material >= 0 && n.material < static_cast<int>(scene.materials.size())) {
            node_mat = &scene.materials[n.material];
            albedo = node_mat->albedo;
            metallic = node_mat->metallic;
            auto it = tex_cache.find(node_mat->tex_base_color);
            if (it != tex_cache.end() && it->second.ok) tex = &it->second;
        }
        for (size_t i = 0; i + 2 < mesh.indices.size(); i += 3) {
            const Vertex& a = mesh.vertices[mesh.indices[i]];
            const Vertex& b = mesh.vertices[mesh.indices[i + 1]];
            const Vertex& c = mesh.vertices[mesh.indices[i + 2]];
            Vec3 p0 = transform_point(M, a.p);
            Vec3 p1 = transform_point(M, b.p);
            Vec3 p2 = transform_point(M, c.p);
            Vec3 n0 = normalize(transform_dir(M, a.n));
            Vec3 n1 = normalize(transform_dir(M, b.n));
            Vec3 n2 = normalize(transform_dir(M, c.n));
            Vec3 alb = albedo;
            size_t ti = i / 3;
            if (ni == scene.selection && scene.edit_mode == EditMode::Face && ti < mesh.tri_face.size()) {
                int fi = mesh.tri_face[ti];
                for (int sfi : scene.face_sel) {
                    if (sfi == fi) {
                        alb = lerp(alb, Vec3{0.95f, 0.48f, 0.18f}, 0.62f);
                        break;
                    }
                }
            }
            if (node_mat && node_mat->transmission > 0.0f) {
                // Front faces only unless double-sided: the back of
                // a glass solid blending too would double-count.
                const Vec3 fn = normalize(cross(p1 - p0, p2 - p0));
                const Vec3 centroid = (p0 + p1 + p2) * (1.0f / 3.0f);
                if (node_mat->double_sided ||
                    dot(fn, cam.eye - centroid) > 0.0f) {
                    TransTri tt;
                    tt.p0 = p0; tt.p1 = p1; tt.p2 = p2;
                    tt.n0 = n0; tt.n1 = n1; tt.n2 = n2;
                    tt.albedo = alb;
                    tt.metallic = metallic;
                    tt.uv0 = a.uv; tt.uv1 = b.uv; tt.uv2 = c.uv;
                    tt.tex = tex;
                    tt.transmission = node_mat->transmission;
                    tt.ior = node_mat->ior;
                    tt.thickness = node_mat->thickness;
                    tt.attenuation_color = node_mat->attenuation_color;
                    tt.attenuation_distance = node_mat->attenuation_distance;
                    tt.double_sided = node_mat->double_sided;
                    tt.alpha_mode = node_mat->alpha_mode;
                    tt.alpha_cutoff = node_mat->alpha_cutoff;
                    tt.opacity = node_mat->opacity;
                    Vec3 ndc;
                    float wz;
                    tt.depth = project(centroid, ndc, wz) ? ndc.z : 0.0f;
                    trans_tris.push_back(tt);
                }
                continue;
            }
            raster(p0, p1, p2, n0, n1, n2, alb, metallic, a.uv, b.uv, c.uv,
                   tex, nullptr,
                   node_mat ? node_mat->alpha_mode
                            : Material::AlphaMode::Opaque,
                   node_mat ? node_mat->alpha_cutoff : 0.5f,
                   node_mat ? node_mat->opacity : 1.0f);
        }
        if (ni == scene.selection && scene.edit_mode == EditMode::Vert) {
            Vec3 vcol{0.95f, 0.48f, 0.16f};
            for (uint32_t vi : scene.vert_sel) {
                if (vi >= mesh.positions.size()) continue;
                Vec3 p = transform_point(M, mesh.positions[vi]);
                Vec3 ndc;
                float wz;
                if (!project(p, ndc, wz)) continue;
                int x = int((ndc.x * 0.5f + 0.5f) * w);
                int y = int((1.0f - (ndc.y * 0.5f + 0.5f)) * h);
                for (int dy = -2; dy <= 2; ++dy)
                    for (int dx = -2; dx <= 2; ++dx)
                        if (std::abs(dx) + std::abs(dy) <= 2) put(img, x + dx, y + dy, vcol);
            }
        }
        if (ni == scene.selection && scene.edit_mode == EditMode::Edge) {
            Vec3 ecol{0.95f, 0.48f, 0.16f};
            for (const Edge& e : scene.edge_sel) {
                if (e.a >= mesh.positions.size() || e.b >= mesh.positions.size()) continue;
                Vec3 a = transform_point(M, mesh.positions[e.a]);
                Vec3 b = transform_point(M, mesh.positions[e.b]);
                Vec3 na, nb;
                float wa, wb;
                if (!project(a, na, wa) || !project(b, nb, wb)) continue;
                int x0 = int((na.x * 0.5f + 0.5f) * w);
                int y0 = int((1.0f - (na.y * 0.5f + 0.5f)) * h);
                int x1 = int((nb.x * 0.5f + 0.5f) * w);
                int y1 = int((1.0f - (nb.y * 0.5f + 0.5f)) * h);
                int dx = std::abs(x1 - x0), sx = x0 < x1 ? 1 : -1;
                int dy = -std::abs(y1 - y0), sy = y0 < y1 ? 1 : -1;
                int err = dx + dy;
                for (;;) {
                    if (x0 >= 0 && y0 >= 0 && x0 < w && y0 < h) put(img, x0, y0, ecol);
                    if (x0 == x1 && y0 == y1) break;
                    int e2 = 2 * err;
                    if (e2 >= dy) {
                        err += dy;
                        x0 += sx;
                    }
                    if (e2 <= dx) {
                        err += dx;
                        y0 += sy;
                    }
                }
            }
        }
    }
    if (!trans_tris.empty()) {
        const std::vector<uint8_t> bg_snapshot = img.rgba;
        trans_bg = &bg_snapshot;
        std::sort(trans_tris.begin(), trans_tris.end(),
                  [](const TransTri& a, const TransTri& b) {
                      return a.depth > b.depth;  // far to near
                  });
        for (const TransTri& tt : trans_tris)
            raster(tt.p0, tt.p1, tt.p2, tt.n0, tt.n1, tt.n2, tt.albedo,
                   tt.metallic, tt.uv0, tt.uv1, tt.uv2, tt.tex, &tt,
                   tt.alpha_mode, tt.alpha_cutoff, tt.opacity);
        trans_bg = nullptr;
    }
    auto draw_seg = [&](Vec3 a, Vec3 b, Vec3 col) {
        Vec3 na, nb;
        float wa, wb;
        if (!project(a, na, wa) || !project(b, nb, wb)) return;
        int x0 = int((na.x * 0.5f + 0.5f) * w);
        int y0 = int((1.0f - (na.y * 0.5f + 0.5f)) * h);
        int x1 = int((nb.x * 0.5f + 0.5f) * w);
        int y1 = int((1.0f - (nb.y * 0.5f + 0.5f)) * h);
        int dx = std::abs(x1 - x0), sx = x0 < x1 ? 1 : -1;
        int dy = -std::abs(y1 - y0), sy = y0 < y1 ? 1 : -1;
        int err = dx + dy;
        for (;;) {
            put(img, x0, y0, col);
            if (x0 == x1 && y0 == y1) break;
            int e2 = 2 * err;
            if (e2 >= dy) {
                err += dy;
                x0 += sx;
            }
            if (e2 <= dx) {
                err += dx;
                y0 += sy;
            }
        }
    };
    for (int ni = 0; ni < int(scene.nodes.size()); ++ni) {
        const Node& n = scene.nodes[ni];
        if (n.type != NodeType::Bone) continue;
        Mat4 W = scene.world_matrix(ni);
        Vec3 a = transform_point(W, {0, 0, 0});
        Vec3 b = transform_point(W, {0, n.bone_length, 0});
        if (n.parent >= 0 && n.parent < int(scene.nodes.size()) && scene.nodes[n.parent].type == NodeType::Bone) {
            Vec3 p = transform_point(scene.world_matrix(n.parent), {0, 0, 0});
            draw_seg(p, a, Vec3{0.95f, 0.72f, 0.22f});
        }
        draw_seg(a, b, ni == scene.selection ? Vec3{0.95f, 0.45f, 0.16f} : Vec3{0.85f, 0.78f, 0.35f});
    }
    return img;
}

// Supersample: render SSxSS and box-filter down. The scene is small enough that
// a 2x2 grid is cheap and it removes the jaggies on every edge and grid line.
// ss is clamped to [kSamplesMin, kSamplesMax]; the caller validates the user
// value first, so this is a backstop rather than the range check.
//
// The shading passes run on the finished, already-filtered image, so the
// antialiasing they sit on is bit-for-bit what it was. With both dials at their
// defaults the function reduces to the original path with no extra work.
std::vector<std::string> texture_sampling_warnings(const Scene& scene) {
    std::vector<std::string> out;
    for (const Node& n : scene.nodes) {
        if (n.type != NodeType::Mesh || n.mesh < 0 ||
            n.mesh >= static_cast<int>(scene.meshes.size()) || n.material < 0 ||
            n.material >= static_cast<int>(scene.materials.size()))
            continue;
        const Material& mat = scene.materials[static_cast<size_t>(n.material)];
        const int ti = mat.tex_base_color;
        if (ti < 0 || ti >= static_cast<int>(scene.textures.size())) continue;
        const Texture& tex = scene.textures[static_cast<size_t>(ti)];
        if (mat.texcoord != 0) {
            out.push_back("mesh '" + n.name + "': base_color texture '" +
                          tex.name + "' uses texcoord " +
                          std::to_string(mat.texcoord) +
                          " but vertices carry only TEXCOORD_0; texture not "
                          "sampled");
            continue;
        }
        if (tex.mime_type != "image/png") {
            out.push_back("mesh '" + n.name + "': base_color texture '" +
                          tex.name + "' is " + tex.mime_type +
                          "; the renderer decodes PNG only, so flat albedo "
                          "is shown");
            continue;
        }
        const Mesh& mesh = scene.meshes[static_cast<size_t>(n.mesh)];
        bool any_uv = mesh.has_uv;
        if (!any_uv)
            for (const CornerAttr& ca : mesh.corner_attr)
                if (ca.has_uv && (ca.uv.x != 0.0f || ca.uv.y != 0.0f)) {
                    any_uv = true;
                    break;
                }
        if (!any_uv)
            out.push_back("mesh '" + n.name + "': base_color texture '" +
                          tex.name +
                          "' assigned but the mesh has no UVs; one texel "
                          "samples everywhere — run uv_box/uv_unwrap");
    }
    return out;
}

Preview render_preview(const Scene& scene, int w, int h, int ss, const Shading& sh) {
    if (ss < kSamplesMin) ss = kSamplesMin;
    if (ss > kSamplesMax) ss = kSamplesMax;
    const bool shade = sh.contact_shadow > 0 || sh.ao > 0;

    if (ss == 1) {
        GBuffer gb;
        Preview img = render_preview_raw(scene, w, h, shade ? &gb : nullptr);
        if (shade) apply_shading(img, gb, scene, w, h, sh);
        return img;
    }

    GBuffer big_gb;
    Preview big = render_preview_raw(scene, w * ss, h * ss, shade ? &big_gb : nullptr);
    Preview out;
    out.w = w;
    out.h = h;
    out.rgba.assign(static_cast<size_t>(w) * h * 4, 0);
    GBuffer gb;
    if (shade) gb.reset(w, h);
    const float inv = 1.0f / float(ss * ss);
    for (int y = 0; y < h; ++y) {
        for (int x = 0; x < w; ++x) {
            int acc[3] = {0, 0, 0};
            // The nearest sample in the block also supplies the shading inputs:
            // averaging a normal or a depth across a silhouette would invent a
            // surface that is not there and leak shadow onto the backdrop.
            float best_z = 1e9f;
            size_t best_s = 0;
            bool have_best = false;
            for (int sy = 0; sy < ss; ++sy) {
                for (int sx = 0; sx < ss; ++sx) {
                    const size_t bi = static_cast<size_t>(y * ss + sy) * big.w + (x * ss + sx);
                    const size_t i = bi * 4;
                    acc[0] += big.rgba[i];
                    acc[1] += big.rgba[i + 1];
                    acc[2] += big.rgba[i + 2];
                    if (shade && big_gb.hit[bi] && big_gb.depth[bi] < best_z) {
                        best_z = big_gb.depth[bi];
                        best_s = bi;
                        have_best = true;
                    }
                }
            }
            const size_t o = static_cast<size_t>(y) * w + x;
            out.rgba[o * 4] = static_cast<uint8_t>(acc[0] * inv + 0.5f);
            out.rgba[o * 4 + 1] = static_cast<uint8_t>(acc[1] * inv + 0.5f);
            out.rgba[o * 4 + 2] = static_cast<uint8_t>(acc[2] * inv + 0.5f);
            out.rgba[o * 4 + 3] = 255;
            if (shade && have_best) {
                gb.depth[o] = big_gb.depth[best_s];
                gb.nrm[o] = big_gb.nrm[best_s];
                gb.hit[o] = 1;
            }
        }
    }
    if (shade) apply_shading(out, gb, scene, w, h, sh);
    return out;
}

bool write_png(const Preview& img, const std::string& path, std::string& err) {
    if (path.size() >= 4 && path.substr(path.size() - 4) == ".ppm") {
        std::ofstream f(path);
        if (!f) {
            err = "cannot write " + path;
            return false;
        }
        f << "P3\n" << img.w << " " << img.h << "\n255\n";
        for (int y = 0; y < img.h; ++y) {
            for (int x = 0; x < img.w; ++x) {
                size_t i = (size_t(y) * img.w + x) * 4;
                f << int(img.rgba[i]) << " " << int(img.rgba[i + 1]) << " " << int(img.rgba[i + 2]) << "\n";
            }
        }
        return true;
    }
    if (!stbi_write_png(path.c_str(), img.w, img.h, 4, img.rgba.data(), img.w * 4)) {
        err = "png write failed";
        return false;
    }
    return true;
}

bool encode_png(const Preview& img, std::vector<uint8_t>& out, std::string& err) {
    if (img.w <= 0 || img.h <= 0) {
        err = "cannot encode an empty preview";
        return false;
    }
    if (img.rgba.size() < static_cast<size_t>(img.w) * static_cast<size_t>(img.h) * 4u) {
        err = "preview pixel buffer is short";
        return false;
    }
    out.clear();
    // Same encoder, same 4-channel input and same stride as write_png, so the
    // baked preview is byte-for-byte the PNG the preview command writes.
    stbi_write_png_to_func(
        [](void* ctx, void* data, int size) {
            auto* sink = static_cast<std::vector<uint8_t>*>(ctx);
            const uint8_t* p = static_cast<const uint8_t*>(data);
            sink->insert(sink->end(), p, p + size);
        },
        &out, img.w, img.h, 4, img.rgba.data(), img.w * 4);
    if (out.empty()) {
        err = "png encode failed";
        return false;
    }
    return true;
}

}  // namespace kiln
