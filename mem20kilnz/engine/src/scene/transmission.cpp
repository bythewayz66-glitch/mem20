#include "transmission.hpp"

#include "../render/software.hpp"
#include "scene.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <map>
#include <set>
#include <utility>

namespace kiln {
namespace {

using nlohmann::json;
constexpr double kPi = 3.14159265358979323846;

TransmissionResult fail(const std::string& m) {
    TransmissionResult r;
    r.ok = false;
    r.message = m;
    return r;
}
TransmissionResult ok(json data, const std::string& m = "") {
    TransmissionResult r;
    r.data = std::move(data);
    r.message = m;
    return r;
}
double num(const json& op, const char* k, double d) {
    return op.contains(k) && op[k].is_number() ? op[k].get<double>() : d;
}
std::string str(const json& op, const char* k, const std::string& d = "") {
    return op.contains(k) && op[k].is_string() ? op[k].get<std::string>() : d;
}
bool vec3_param(const json& op, const char* k, Vec3& out) {
    if (!op.contains(k) || !op[k].is_array() || op[k].size() < 3) return false;
    for (int i = 0; i < 3; ++i)
        if (!op[k][static_cast<size_t>(i)].is_number()) return false;
    out = {op[k][0].get<float>(), op[k][1].get<float>(), op[k][2].get<float>()};
    return true;
}
json vec_json(Vec3 v) { return {v.x, v.y, v.z}; }
double clampd(double v, double lo, double hi) {
    return v < lo ? lo : (v > hi ? hi : v);
}
double luminance(Vec3 v) { return 0.2126 * v.x + 0.7152 * v.y + 0.0722 * v.z; }

// ---- physics: exact Fresnel, Snell, Beer-Lambert ------------------

// Unpolarized Fresnel reflectance at an interface n1 -> n2 with
// incidence cosine cos_i (against the normal facing the incoming
// ray). Returns 1 on total internal reflection.
double fresnel_exact(double n1, double n2, double cos_i) {
    cos_i = clampd(cos_i, 0.0, 1.0);
    const double sin2_t = (n1 / n2) * (n1 / n2) * (1.0 - cos_i * cos_i);
    if (sin2_t >= 1.0) return 1.0;  // TIR
    const double cos_t = std::sqrt(1.0 - sin2_t);
    const double rs = (n1 * cos_i - n2 * cos_t) / (n1 * cos_i + n2 * cos_t);
    const double rp = (n1 * cos_t - n2 * cos_i) / (n1 * cos_t + n2 * cos_i);
    return 0.5 * (rs * rs + rp * rp);
}

// Refract unit direction d through a surface with unit normal n
// facing the incoming ray, eta = n1/n2. False on TIR.
bool refract_dir(Vec3 d, Vec3 n, double eta, Vec3& out) {
    const double cos_i = -dot(d, n);
    const double k = 1.0 - eta * eta * (1.0 - cos_i * cos_i);
    if (k < 0.0) return false;
    out = normalize(d * static_cast<float>(eta) +
                    n * static_cast<float>(eta * cos_i - std::sqrt(k)));
    return true;
}

// Beer-Lambert volume transmittance: attenuation_color is the colour
// after attenuation_distance world units (glTF KHR_materials_volume);
// distance <= 0 is infinite (no attenuation). Per channel:
// T = color^(path / distance).
Vec3 volume_transmittance(const Material& m, double path) {
    if (path <= 0.0 || m.attenuation_distance <= 0.0f) return {1, 1, 1};
    const double e = path / m.attenuation_distance;
    auto ch = [&](float c) {
        return static_cast<float>(std::pow(clampd(c, 0.0, 1.0), e));
    };
    return {ch(m.attenuation_color.x), ch(m.attenuation_color.y),
            ch(m.attenuation_color.z)};
}

// Fraction of incident light a material transmits through a slab of
// the given path length at incidence cosine cos_i, and its colour.
// Model (named, same as the path tracer's lobe): transmission
// replaces the diffuse fraction (1-metallic); entry and exit each
// lose the exact Fresnel reflectance; the volume attenuates by
// Beer-Lambert. Roughness scatter is not in this analytic probe —
// it spreads the transmitted light, it does not remove it.
struct SlabResult {
    double fraction = 0.0;
    Vec3 colour{1, 1, 1};
    double fresnel_entry = 0.0;
    double fresnel_exit = 0.0;
    bool tir = false;
};
SlabResult slab_transmission(const Material& m, double path, double cos_i) {
    SlabResult r;
    const double t = clampd(m.transmission, 0.0, 1.0) *
                     (1.0 - clampd(m.metallic, 0.0, 1.0));
    if (t <= 0.0) return r;
    const double ior = std::max(1.0, static_cast<double>(m.ior));
    r.fresnel_entry = fresnel_exact(1.0, ior, cos_i);
    // Inside angle from Snell; exit Fresnel at that angle.
    const double sin2_in =
        (1.0 - clampd(cos_i, 0.0, 1.0) * clampd(cos_i, 0.0, 1.0)) / (ior * ior);
    const double cos_in = std::sqrt(std::max(0.0, 1.0 - sin2_in));
    r.fresnel_exit = fresnel_exact(ior, 1.0, cos_in);
    r.tir = r.fresnel_exit >= 1.0;
    r.colour = volume_transmittance(m, path);
    r.fraction = t * (1.0 - r.fresnel_entry) * (1.0 - r.fresnel_exit) *
                 luminance(r.colour);
    return r;
}

json material_fields_json(const Material& m) {
    return {{"transmission", m.transmission},
            {"thickness", m.thickness},
            {"attenuation_color", vec_json(m.attenuation_color)},
            {"attenuation_distance", m.attenuation_distance},
            {"ior", m.ior},
            {"specular_factor", m.specular_factor},
            {"specular_color", vec_json(m.specular_color)},
            {"metallic", m.metallic},
            {"roughness", m.roughness},
            {"opacity", m.opacity},
            {"double_sided", m.double_sided}};
}

// ---- scene access --------------------------------------------------

// The material an op addresses: "material" names one (never created
// here — inventing the material an agent asked to measure would hide
// its mistake), otherwise the target node's material. When
// `create_on_node` and the node has none, one is created (the
// set_material behaviour for authoring ops).
int resolve_material(Scene& s, const json& op, std::string& err,
                     bool create_on_node, int* node_out = nullptr) {
    if (node_out) *node_out = -1;
    if (op.contains("material") && op["material"].is_string()) {
        const std::string want = op["material"].get<std::string>();
        int found = -1, matches = 0;
        for (size_t i = 0; i < s.materials.size(); ++i)
            if (s.materials[i].name == want) {
                found = static_cast<int>(i);
                ++matches;
            }
        if (matches > 1) {
            // create() names every material "Material", so a bare
            // name can be ambiguous; guessing would edit the wrong
            // part's material. Refuse and name the way out.
            err = "material name '" + want + "' matches " +
                  std::to_string(matches) +
                  " materials; address by target, or give the part a "
                  "unique material (transmission_set with target + "
                  "material creates and assigns one)";
            return -1;
        }
        if (found < 0) {
            if (!create_on_node) {
                err = "no material named '" + want + "'";
                return -1;
            }
            // Clone the target node's current material when there
            // is one, so naming a part's material does not blank
            // its albedo/setup; otherwise a fresh default.
            Material m;
            if (op.contains("target") && op["target"].is_string()) {
                const int ni = s.find_node(op["target"].get<std::string>());
                if (ni >= 0 && ni < static_cast<int>(s.nodes.size())) {
                    const int cur = s.nodes[static_cast<size_t>(ni)].material;
                    if (cur >= 0 &&
                        cur < static_cast<int>(s.materials.size()))
                        m = s.materials[static_cast<size_t>(cur)];
                }
            }
            m.name = want;
            s.materials.push_back(m);
            found = static_cast<int>(s.materials.size()) - 1;
        }
        // target + material: assign the named material to the node,
        // so authoring ops can give a part a unique named material.
        if (create_on_node && op.contains("target") &&
            op["target"].is_string()) {
            const int ni = s.find_node(op["target"].get<std::string>());
            if (ni >= 0 && ni < static_cast<int>(s.nodes.size())) {
                if (node_out) *node_out = ni;
                s.nodes[static_cast<size_t>(ni)].material = found;
            }
        }
        return found;
    }
    int ni = -1;
    if (op.contains("target") && op["target"].is_string())
        ni = s.find_node(op["target"].get<std::string>());
    else
        ni = s.selection;
    if (ni < 0 || ni >= static_cast<int>(s.nodes.size())) {
        err = "no target node or material (pass target or material)";
        return -1;
    }
    if (node_out) *node_out = ni;
    Node& n = s.nodes[static_cast<size_t>(ni)];
    if (n.material < 0 || n.material >= static_cast<int>(s.materials.size())) {
        if (!create_on_node) {
            err = "node '" + n.name + "' has no material";
            return -1;
        }
        Material m;
        m.name = "Material";
        s.materials.push_back(m);
        n.material = static_cast<int>(s.materials.size()) - 1;
    }
    return n.material;
}

int resolve_target_node(Scene& s, const json& op, std::string& err,
                        const char* op_name) {
    int ni = -1;
    if (op.contains("target") && op["target"].is_string())
        ni = s.find_node(op["target"].get<std::string>());
    else
        ni = s.selection;
    if (ni < 0 || ni >= static_cast<int>(s.nodes.size())) {
        err = std::string(op_name) + ": no target node (pass target)";
        return -1;
    }
    const Node& n = s.nodes[static_cast<size_t>(ni)];
    if (n.type != NodeType::Mesh || n.mesh < 0 ||
        n.mesh >= static_cast<int>(s.meshes.size())) {
        err = std::string(op_name) + ": node '" + n.name + "' is not a mesh";
        return -1;
    }
    return ni;
}

// World-space triangles for every mesh node (fan triangulation, the
// same order corner_attr uses). Brute-force raycast: probe ops cast
// bounded ray counts and name that limit.
struct WTri {
    Vec3 a, b, c;
    int node = -1;
};
std::vector<WTri> world_tris(Scene& s, int only_node = -1) {
    std::vector<WTri> out;
    for (int i = 0; i < static_cast<int>(s.nodes.size()); ++i) {
        if (only_node >= 0 && i != only_node) continue;
        const Node& n = s.nodes[static_cast<size_t>(i)];
        if (n.type != NodeType::Mesh || n.mesh < 0 ||
            n.mesh >= static_cast<int>(s.meshes.size()))
            continue;
        const Mesh& m = s.meshes[static_cast<size_t>(n.mesh)];
        const Mat4 w = s.world_matrix(i);
        std::vector<Vec3> wp;
        wp.reserve(m.positions.size());
        for (const Vec3& p : m.positions) wp.push_back(transform_point(w, p));
        for (const Face& f : m.faces) {
            for (size_t k = 1; k + 1 < f.v.size(); ++k) {
                const uint32_t a = f.v[0], b = f.v[k], c = f.v[k + 1];
                if (a >= wp.size() || b >= wp.size() || c >= wp.size()) continue;
                out.push_back({wp[a], wp[b], wp[c], i});
            }
        }
    }
    return out;
}

struct RayHit {
    bool hit = false;
    double t = 0.0;
    int node = -1;
    Vec3 point{0, 0, 0};
    Vec3 normal{0, 1, 0};  // geometric, facing the incoming ray
};
// Nearest hit with t > t_min; `skip_node` ignores one node entirely.
RayHit raycast(const std::vector<WTri>& tris, Vec3 o, Vec3 d, double t_min,
               int skip_node = -1) {
    RayHit best;
    double best_t = 1e30;
    for (const WTri& tr : tris) {
        if (tr.node == skip_node) continue;
        const Vec3 e1 = tr.b - tr.a, e2 = tr.c - tr.a;
        const Vec3 pv = cross(d, e2);
        const float det = dot(e1, pv);
        if (std::abs(det) < 1e-12f) continue;
        const float inv = 1.0f / det;
        const Vec3 tv = o - tr.a;
        const float u = dot(tv, pv) * inv;
        if (u < -1e-6f || u > 1.0f + 1e-6f) continue;
        const Vec3 qv = cross(tv, e1);
        const float v = dot(d, qv) * inv;
        if (v < -1e-6f || u + v > 1.0f + 1e-6f) continue;
        const double t = dot(e2, qv) * inv;
        if (t <= t_min || t >= best_t) continue;
        best_t = t;
        best.hit = true;
        best.t = t;
        best.node = tr.node;
        best.point = o + d * static_cast<float>(t);
        Vec3 n = normalize(cross(e1, e2));
        if (dot(n, d) > 0.0f) n = n * -1.0f;
        best.normal = n;
    }
    return best;
}

void node_bounds(Scene& s, int ni, Vec3& mn, Vec3& mx, Vec3& centre) {
    const std::vector<WTri> tris = world_tris(s, ni);
    mn = {1e30f, 1e30f, 1e30f};
    mx = {-1e30f, -1e30f, -1e30f};
    for (const WTri& t : tris)
        for (Vec3 p : {t.a, t.b, t.c}) {
            mn = {std::min(mn.x, p.x), std::min(mn.y, p.y), std::min(mn.z, p.z)};
            mx = {std::max(mx.x, p.x), std::max(mx.y, p.y), std::max(mx.z, p.z)};
        }
    if (tris.empty()) mn = mx = {0, 0, 0};
    centre = (mn + mx) * 0.5f;
}

// Thickness samples: area-strided triangle centroids, cast inward
// along -face_normal, exit = next hit on the same node. A sheet
// (wing membrane plane) has no exit: thickness 0, counted as
// `open_samples` so a membrane is never reported as a solid.
struct ThicknessStats {
    int samples = 0;
    int closed = 0;   // samples with a measured exit
    double mean = 0, mn = 0, mx = 0, p95 = 0;
    std::vector<double> values;
};
ThicknessStats measure_thickness(Scene& s, int ni, int max_samples) {
    ThicknessStats st;
    const std::vector<WTri> tris = world_tris(s, ni);
    if (tris.empty()) return st;
    const int stride =
        std::max(1, static_cast<int>(tris.size()) / std::max(1, max_samples));
    for (size_t i = 0; i < tris.size(); i += static_cast<size_t>(stride)) {
        const WTri& t = tris[i];
        const Vec3 n = normalize(cross(t.b - t.a, t.c - t.a));
        if (length(n) < 0.5f) continue;
        const Vec3 c = (t.a + t.b + t.c) * (1.0f / 3.0f);
        ++st.samples;
        const RayHit exit = raycast(tris, c - n * 1e-4f, n * -1.0f, 1e-4);
        if (exit.hit) {
            ++st.closed;
            st.values.push_back(exit.t);
        }
    }
    if (!st.values.empty()) {
        std::vector<double> v = st.values;
        std::sort(v.begin(), v.end());
        double sum = 0;
        for (double x : v) sum += x;
        st.mean = sum / static_cast<double>(v.size());
        st.mn = v.front();
        st.mx = v.back();
        st.p95 = v[std::min(v.size() - 1,
                             static_cast<size_t>(0.95 * static_cast<double>(v.size())))];
    }
    return st;
}

// One probe ray through a target part: entry hit on the target,
// refracted path to the exit hit on the same part (or straight
// through a sheet), refracted out, then whatever background part
// the exiting ray reaches. Fraction/colour from the slab model at
// the measured path length.
struct ProbeOut {
    bool entered = false;
    bool exited = false;   // false: sheet, or TIR trapped
    bool tir = false;
    double path = 0.0;     // geometric thickness along the ray
    double cos_i = 1.0;
    SlabResult slab;
    Vec3 entry{0, 0, 0};
    Vec3 exit_point{0, 0, 0};
    Vec3 exit_dir{0, 0, -1};
    int background_node = -1;
    double background_t = 0.0;
};
ProbeOut probe_ray(Scene&, const std::vector<WTri>& all, int target,
                   const Material& mat, Vec3 origin, Vec3 dir) {
    ProbeOut p;
    dir = normalize(dir);
    p.exit_dir = dir;
    const RayHit entry = raycast(all, origin, dir, 1e-5);
    if (!entry.hit || entry.node != target) return p;
    p.entered = true;
    p.entry = entry.point;
    p.cos_i = clampd(-dot(dir, entry.normal), 0.0, 1.0);
    const double ior = std::max(1.0, static_cast<double>(mat.ior));
    Vec3 inside;
    if (!refract_dir(dir, entry.normal, 1.0 / ior, inside)) inside = dir;
    const RayHit exit = raycast(all, entry.point + inside * 1e-4f, inside, 1e-4);
    if (exit.hit && exit.node == target) {
        p.path = exit.t + 1e-4;
        p.exit_point = exit.point;
        // Exit normal faces the inside ray; refract out with eta=ior.
        Vec3 out_dir;
        if (refract_dir(inside, exit.normal, ior, out_dir)) {
            p.exited = true;
            p.exit_dir = out_dir;
        } else {
            p.tir = true;
            p.exit_dir = inside;
        }
    } else {
        // Sheet: no exit face on the target. Path is the material's
        // declared thickness (a membrane's real depth), direction
        // bends once at entry and the slab model carries the rest.
        p.path = std::max(0.0f, mat.thickness);
        p.exit_point = entry.point;
        p.exited = true;
        p.exit_dir = inside;
    }
    p.slab = slab_transmission(mat, p.path, p.cos_i);
    if (p.tir) p.slab.fraction = 0.0;
    const RayHit bg = raycast(all, p.exit_point + p.exit_dir * 1e-4f,
                              p.exit_dir, 1e-4, target);
    if (bg.hit) {
        p.background_node = bg.node;
        p.background_t = bg.t;
    }
    return p;
}

// Mean transmitted fraction over sampled directions through the
// part: origins on a Fibonacci sphere around the part, aimed at its
// centre, weighted by entry cosine. Deterministic; opaque = 0.
struct ScoreOut {
    double score = 0.0;
    double mean_path = 0.0;
    int rays = 0;
    int entered = 0;
    int tir = 0;
    Vec3 mean_colour{1, 1, 1};
};
ScoreOut translucency(Scene& s, int ni, const Material& mat, int samples) {
    ScoreOut out;
    Vec3 mn, mx, centre;
    node_bounds(s, ni, mn, mx, centre);
    const double radius = std::max(0.1, 0.5 * length(mx - mn)) * 2.0 + 0.5;
    const std::vector<WTri> all = world_tris(s);
    double wsum = 0, fsum = 0, psum = 0;
    Vec3 csum{0, 0, 0};
    const int n = std::max(8, std::min(samples, 512));
    for (int i = 0; i < n; ++i) {
        // Fibonacci sphere directions (deterministic, even cover).
        const double y = 1.0 - 2.0 * (i + 0.5) / n;
        const double r = std::sqrt(std::max(0.0, 1.0 - y * y));
        const double th = i * 2.39996322972865332;  // golden angle
        const Vec3 dir_out{static_cast<float>(r * std::cos(th)),
                           static_cast<float>(y),
                           static_cast<float>(r * std::sin(th))};
        const Vec3 origin = centre + dir_out * static_cast<float>(radius);
        const ProbeOut p = probe_ray(s, all, ni, mat, origin, dir_out * -1.0f);
        ++out.rays;
        if (!p.entered) continue;
        ++out.entered;
        if (p.tir) ++out.tir;
        const double w = std::max(0.05, p.cos_i);
        wsum += w;
        fsum += w * p.slab.fraction;
        psum += w * p.path;
        csum = csum + p.slab.colour * static_cast<float>(w);
    }
    if (wsum > 0) {
        out.score = fsum / wsum;
        out.mean_path = psum / wsum;
        out.mean_colour = csum * static_cast<float>(1.0 / wsum);
    }
    return out;
}


// ---- v8 slice 3: multi-interface geometric optics ------------------
//
// Real solver over the v5 transmission surface: one declared ray is
// traced through every transmissive interface in the scene, not just
// one part's entry/exit. A medium stack tracks nested/overlapping
// bodies (enter pushes, exit removes wherever it sits in the stack,
// so a glass box inside a water box refracts air->water->glass->
// water->air with the right IOR at every face). Snell refraction at
// real triangle interfaces, exact unpolarized Fresnel loss per
// interface, Beer-Lambert absorption over the measured segment path
// in each medium, total internal reflection reflects and continues
// (bounded), an opaque/non-transmissive hit terminates named, and a
// ray that leaves every body escapes to background named.
//
// Measured: interface points/normals/incidence, segment path lengths,
// deviation and lateral shift of the traced ray. Stated: material
// IOR/transmission/attenuation fields, background medium air IOR 1,
// ray origin starts in background. Limits, named in every result:
// geometric optics only (no dispersion, no polarization beyond the
// unpolarized Fresnel average, no roughness scatter in the trace),
// faceted triangles (a sphere's deviation carries facet error),
// medium stack assumes closed meshes — an open sheet is a single
// thin interface (direction unchanged, declared thickness absorbed),
// interfaces closer than 1e-4 world units are not resolved.
const char* kOpticsModel =
    "geometric optics multi-interface trace (measured: triangle "
    "interfaces, segment paths, deviation, lateral shift; stated: "
    "material ior/transmission/attenuation, background air ior 1, "
    "origin in background; Snell + exact unpolarized Fresnel + "
    "Beer-Lambert, TIR reflects and continues; no dispersion, no "
    "polarization beyond unpolarized Fresnel, no roughness scatter; "
    "faceted triangles; closed meshes for the medium stack, open "
    "sheet = single thin interface)";

const Material* node_material(Scene& s, int ni) {
    if (ni < 0 || ni >= static_cast<int>(s.nodes.size())) return nullptr;
    const int mi = s.nodes[static_cast<size_t>(ni)].material;
    if (mi < 0 || mi >= static_cast<int>(s.materials.size())) return nullptr;
    return &s.materials[static_cast<size_t>(mi)];
}

double transmission_factor(const Material& m) {
    return clampd(m.transmission, 0.0, 1.0) *
           (1.0 - clampd(m.metallic, 0.0, 1.0));
}

struct OpticsWorld {
    Scene& s;
    std::vector<WTri> tris;
    std::map<int, bool> closed_cache;
    explicit OpticsWorld(Scene& scene) : s(scene), tris(world_tris(scene)) {}
};

// Closed = every undirected mesh edge shared by exactly two faces.
// Only closed bodies join the medium stack; an open sheet (wing
// membrane plane) is one thin interface instead of a volume.
bool node_closed(OpticsWorld& w, int ni) {
    const auto it = w.closed_cache.find(ni);
    if (it != w.closed_cache.end()) return it->second;
    bool closed = false;
    const Node& n = w.s.nodes[static_cast<size_t>(ni)];
    if (n.mesh >= 0 && n.mesh < static_cast<int>(w.s.meshes.size())) {
        const Mesh& m = w.s.meshes[static_cast<size_t>(n.mesh)];
        std::map<std::pair<uint32_t, uint32_t>, int> edges;
        for (const Face& f : m.faces)
            for (size_t k = 0; k < f.v.size(); ++k) {
                const uint32_t a = f.v[k];
                const uint32_t b = f.v[(k + 1) % f.v.size()];
                if (a != b)
                    ++edges[{std::min(a, b), std::max(a, b)}];
            }
        closed = !edges.empty();
        for (const auto& e : edges)
            if (e.second != 2) closed = false;
    }
    w.closed_cache[ni] = closed;
    return closed;
}

struct OpticsHit {
    bool hit = false;
    double t = 0.0;
    int node = -1;
    Vec3 point{0, 0, 0};
    Vec3 outward{0, 1, 0};  // winding normal, NOT flipped to the ray
};

// Like raycast, but keeps the outward (winding) normal: enter vs
// exit is decided by which side of the surface the ray crosses.
OpticsHit optics_raycast(const std::vector<WTri>& tris, Vec3 o, Vec3 d,
                         double t_min) {
    OpticsHit best;
    double best_t = 1e30;
    for (const WTri& tr : tris) {
        const Vec3 e1 = tr.b - tr.a, e2 = tr.c - tr.a;
        const Vec3 pv = cross(d, e2);
        const float det = dot(e1, pv);
        if (std::abs(det) < 1e-12f) continue;
        const float inv = 1.0f / det;
        const Vec3 tv = o - tr.a;
        const float u = dot(tv, pv) * inv;
        if (u < -1e-6f || u > 1.0f + 1e-6f) continue;
        const Vec3 qv = cross(tv, e1);
        const float v = dot(d, qv) * inv;
        if (v < -1e-6f || u + v > 1.0f + 1e-6f) continue;
        const double t = dot(e2, qv) * inv;
        if (t <= t_min || t >= best_t) continue;
        best_t = t;
        best.hit = true;
        best.t = t;
        best.node = tr.node;
        best.point = o + d * static_cast<float>(t);
        best.outward = normalize(cross(e1, e2));
    }
    return best;
}

struct OpticsInterface {
    std::string node;
    std::string event;  // refract | tir_reflect | opaque_stop
    Vec3 point{0, 0, 0};
    Vec3 outward{0, 1, 0};
    double incidence_deg = 0.0;
    double ior_from = 1.0;
    double ior_to = -1.0;    // -1: none (opaque stop)
    double fresnel = -1.0;   // -1: not modelled (opaque stop)
    bool sheet = false;
};

struct OpticsSegment {
    std::string medium;    // node name, or "air"
    std::string material;  // empty for air
    double ior = 1.0;
    double path = -1.0;    // -1: open (escaped, unbounded)
    Vec3 transmittance{1, 1, 1};
    Vec3 from{0, 0, 0};
    Vec3 to{0, 0, 0};
    bool has_to = false;
    bool sheet = false;
};

struct OpticsTrace {
    std::vector<OpticsSegment> segments;
    std::vector<OpticsInterface> interfaces;
    std::string terminated;  // escaped_to_background | opaque_stop |
                             // max_bounces
    std::string stopped_by;  // node name on opaque_stop
    Vec3 exit_dir{0, 0, -1};
    Vec3 exit_point{0, 0, 0};
    Vec3 throughput_colour{1, 1, 1};
    int tir_events = 0;
    double deviation_deg = 0.0;
    double lateral_shift = 0.0;
};

OpticsTrace trace_optics(OpticsWorld& w, Vec3 origin, Vec3 dir,
                         int max_bounces) {
    OpticsTrace tr;
    dir = normalize(dir);
    const Vec3 incident = dir;
    Vec3 pos = origin;
    Vec3 d = dir;
    Vec3 throughput{1, 1, 1};
    std::vector<int> stack;  // medium stack of node indices
    auto stack_ior = [&]() {
        if (stack.empty()) return 1.0;
        const Material* m = node_material(w.s, stack.back());
        return m ? std::max(1.0, static_cast<double>(m->ior)) : 1.0;
    };
    auto push_segment = [&](Vec3 to, bool has_to) {
        OpticsSegment seg;
        seg.from = pos;
        seg.to = to;
        seg.has_to = has_to;
        if (stack.empty()) {
            seg.medium = "air";
            seg.ior = 1.0;
        } else {
            const int ni = stack.back();
            seg.medium = w.s.nodes[static_cast<size_t>(ni)].name;
            const Material* m = node_material(w.s, ni);
            seg.material = m ? m->name : "";
            seg.ior = stack_ior();
            if (has_to && m) {
                seg.path = length(to - pos);
                seg.transmittance = volume_transmittance(*m, seg.path);
                throughput = throughput * seg.transmittance;
            }
        }
        if (has_to && seg.path < 0.0) seg.path = length(to - pos);
        tr.segments.push_back(seg);
    };

    for (int iter = 0; iter <= max_bounces; ++iter) {
        const OpticsHit hit =
            optics_raycast(w.tris, pos, d, iter == 0 ? 1e-5 : 1e-4);
        if (!hit.hit) {
            push_segment(pos, false);
            tr.terminated = "escaped_to_background";
            tr.exit_point = tr.interfaces.empty()
                                ? origin
                                : tr.interfaces.back().point;
            break;
        }
        push_segment(hit.point, true);
        if (static_cast<int>(tr.interfaces.size()) >= max_bounces) {
            tr.terminated = "max_bounces";
            tr.exit_point = hit.point;
            break;
        }
        const Node& node = w.s.nodes[static_cast<size_t>(hit.node)];
        const Material* mat = node_material(w.s, hit.node);
        const bool entering = dot(d, hit.outward) < 0.0f;
        const Vec3 n_face = entering ? hit.outward : hit.outward * -1.0f;
        const double cos_i = clampd(-dot(d, n_face), 0.0, 1.0);
        OpticsInterface iface;
        iface.node = node.name;
        iface.point = hit.point;
        iface.outward = hit.outward;
        iface.incidence_deg = std::acos(cos_i) * 180.0 / kPi;

        if (!mat || transmission_factor(*mat) <= 0.0) {
            iface.event = "opaque_stop";
            iface.ior_from = stack_ior();
            tr.interfaces.push_back(iface);
            tr.terminated = "opaque_stop";
            tr.stopped_by = node.name;
            tr.exit_point = hit.point;
            pos = hit.point;
            break;
        }

        const double ior_x = std::max(1.0, static_cast<double>(mat->ior));
        if (!node_closed(w, hit.node)) {
            // Open sheet: one thin interface. Direction unchanged
            // (parallel faces, negligible depth), entry+exit Fresnel
            // and Beer-Lambert over the declared thickness.
            const double cur = stack_ior();
            const SlabResult slab = slab_transmission(
                *mat, std::max(0.0f, mat->thickness), cos_i);
            iface.event = "refract";
            iface.sheet = true;
            iface.ior_from = cur;
            iface.ior_to = cur;
            iface.fresnel = slab.fresnel_entry;
            tr.interfaces.push_back(iface);
            OpticsSegment seg;
            seg.medium = node.name;
            seg.material = mat->name;
            seg.ior = ior_x;
            seg.path = std::max(0.0f, mat->thickness);
            seg.sheet = true;
            seg.from = hit.point;
            seg.to = hit.point;
            seg.has_to = true;
            seg.transmittance = volume_transmittance(*mat, seg.path);
            tr.segments.push_back(seg);
            throughput = throughput * seg.transmittance *
                         static_cast<float>(transmission_factor(*mat) *
                                            (1.0 - slab.fresnel_entry) *
                                            (1.0 - slab.fresnel_exit));
            pos = hit.point;
            continue;
        }

        const bool in_stack =
            std::find(stack.begin(), stack.end(), hit.node) != stack.end();
        double ior_from, ior_to;
        if (entering) {
            ior_from = stack_ior();
            ior_to = ior_x;
        } else if (in_stack) {
            ior_from = stack_ior();
            // IOR beyond this body: the next medium down the stack.
            ior_to = 1.0;
            for (size_t k = stack.size(); k-- > 0;)
                if (stack[k] != hit.node) {
                    const Material* below = node_material(w.s, stack[k]);
                    ior_to = below ? std::max(1.0, static_cast<double>(
                                                       below->ior))
                                   : 1.0;
                    break;
                }
        } else {
            // Exit face of a body the ray started inside (origin in
            // the medium): refract out of it into the current stack.
            ior_from = ior_x;
            ior_to = stack_ior();
        }
        iface.ior_from = ior_from;
        iface.ior_to = ior_to;
        Vec3 refracted;
        if (!refract_dir(d, n_face, ior_from / ior_to, refracted)) {
            iface.event = "tir_reflect";
            iface.fresnel = 1.0;
            tr.interfaces.push_back(iface);
            ++tr.tir_events;
            d = normalize(d - hit.outward *
                                  (2.0f * dot(d, hit.outward)));
            pos = hit.point;
            continue;
        }
        iface.event = "refract";
        iface.fresnel = fresnel_exact(ior_from, ior_to, cos_i);
        tr.interfaces.push_back(iface);
        throughput = throughput *
                     static_cast<float>(1.0 - iface.fresnel);
        if (entering) {
            throughput = throughput *
                         static_cast<float>(transmission_factor(*mat));
            if (!in_stack) stack.push_back(hit.node);
        } else if (in_stack) {
            stack.erase(std::remove(stack.begin(), stack.end(), hit.node),
                        stack.end());
        }
        d = refracted;
        pos = hit.point;
    }
    if (tr.terminated.empty()) {  // loop bound; max_bounces names it
        tr.terminated = "max_bounces";
        tr.exit_point = pos;
    }
    tr.exit_dir = d;
    tr.throughput_colour = throughput;
    tr.deviation_deg =
        std::acos(clampd(dot(incident, d), -1.0, 1.0)) * 180.0 / kPi;
    const Vec3 rel = tr.exit_point - origin;
    tr.lateral_shift = length(rel - incident * dot(rel, incident));
    return tr;
}

json optics_trace_json(const OpticsTrace& tr) {
    json segs = json::array();
    for (const OpticsSegment& seg : tr.segments)
        segs.push_back(
            {{"medium", seg.medium},
             {"material", seg.material.empty() ? json(nullptr)
                                               : json(seg.material)},
             {"ior", seg.ior},
             {"path_length", seg.path < 0.0 ? json(nullptr)
                                            : json(seg.path)},
             {"open", !seg.has_to},
             {"sheet", seg.sheet},
             {"transmittance_colour", vec_json(seg.transmittance)},
             {"from", vec_json(seg.from)},
             {"to", seg.has_to ? json(vec_json(seg.to)) : json(nullptr)}});
    json ifaces = json::array();
    for (const OpticsInterface& f : tr.interfaces)
        ifaces.push_back(
            {{"node", f.node},
             {"event", f.event},
             {"point", vec_json(f.point)},
             {"outward_normal", vec_json(f.outward)},
             {"incidence_deg", f.incidence_deg},
             {"ior_from", f.ior_from},
             {"ior_to", f.ior_to < 0.0 ? json(nullptr) : json(f.ior_to)},
             {"fresnel_reflectance",
              f.fresnel < 0.0 ? json(nullptr) : json(f.fresnel)},
             {"sheet", f.sheet}});
    const double throughput = luminance(tr.throughput_colour);
    return {{"segments", segs},
            {"interfaces", ifaces},
            {"interface_count", static_cast<int>(tr.interfaces.size())},
            {"tir_events", tr.tir_events},
            {"terminated", tr.terminated},
            {"stopped_by", tr.stopped_by.empty() ? json(nullptr)
                                                 : json(tr.stopped_by)},
            {"exit_point", vec_json(tr.exit_point)},
            {"exit_direction", vec_json(tr.exit_dir)},
            {"deviation_deg", tr.deviation_deg},
            {"lateral_shift", tr.lateral_shift},
            {"transmitted_fraction",
             tr.terminated == "escaped_to_background" ? throughput : 0.0},
            {"throughput_fraction", throughput},
            {"transmitted_colour", vec_json(tr.throughput_colour)},
            {"model", kOpticsModel}};
}

// Declared-ray parameter validation shared by the optics ops: a
// present-but-malformed origin/direction refuses by name instead of
// silently falling back to a default.
bool optics_vec_param(const json& op, const char* key,
                      const std::string& op_name, Vec3& out,
                      std::string& err) {
    err.clear();
    if (!op.contains(key)) return false;
    if (!vec3_param(op, key, out)) {
        err = op_name + ": " + key + " must be [x, y, z] numbers";
        return false;
    }
    return true;
}

bool optics_max_bounces(const json& op, const std::string& op_name,
                        int& out, std::string& err) {
    out = 16;
    if (!op.contains("max_bounces")) return true;
    if (!op["max_bounces"].is_number()) {
        err = op_name + ": max_bounces must be an integer 1..64";
        return false;
    }
    const double v = op["max_bounces"].get<double>();
    if (v != std::floor(v) || v < 1 || v > 64) {
        err = op_name + ": max_bounces must be an integer 1..64";
        return false;
    }
    out = static_cast<int>(v);
    return true;
}

// Orthonormal basis (u, v) perpendicular to unit axis a.
void optics_basis(Vec3 a, Vec3& u, Vec3& v) {
    const Vec3 seed = std::abs(a.y) < 0.9f ? Vec3{0, 1, 0} : Vec3{1, 0, 0};
    u = normalize(cross(seed, a));
    v = cross(a, u);
}

}  // namespace

bool apply_transmission_fields(Material& m, const json& op, std::string& err,
                               const std::string& prefix) {
    // Validate everything first; a refused op writes nothing.
    struct Pending {
        bool has = false;
        double v = 0;
    };
    Pending transmission, thickness, atten_dist, ior, spec_factor;
    bool has_atten_colour = false, has_spec_colour = false;
    Vec3 atten_colour{1, 1, 1}, spec_colour{1, 1, 1};
    auto take = [&](const char* k, Pending& p, double lo, double hi,
                    const char* range) -> bool {
        if (!op.contains(k)) return true;
        if (!op[k].is_number()) {
            err = prefix + ": " + k + " must be a number";
            return false;
        }
        p.v = op[k].get<double>();
        if (!(p.v >= lo && p.v <= hi)) {
            err = prefix + ": " + k + " must be " + range + ", got " +
                  std::to_string(p.v);
            return false;
        }
        p.has = true;
        return true;
    };
    if (!take("transmission", transmission, 0.0, 1.0, "0..1")) return false;
    if (!take("thickness", thickness, 0.0, 1e6, ">= 0")) return false;
    if (!take("attenuation_distance", atten_dist, 0.0, 1e6,
              ">= 0 (0 = infinite)"))
        return false;
    if (!take("ior", ior, 1.0, 3.0, "1..3")) return false;
    if (!take("specular_factor", spec_factor, 0.0, 1.0, "0..1")) return false;
    auto take_colour = [&](const char* k, Vec3& out, bool& has) -> bool {
        if (!op.contains(k)) return true;
        if (!vec3_param(op, k, out)) {
            err = prefix + ": " + k + " must be [r,g,b]";
            return false;
        }
        for (float c : {out.x, out.y, out.z})
            if (!(c >= 0.0f && c <= 1.0f)) {
                err = prefix + ": " + k + " channels must be 0..1";
                return false;
            }
        has = true;
        return true;
    };
    if (!take_colour("attenuation_color", atten_colour, has_atten_colour))
        return false;
    if (!take_colour("specular_color", spec_colour, has_spec_colour))
        return false;
    if (transmission.has) m.transmission = static_cast<float>(transmission.v);
    if (thickness.has) m.thickness = static_cast<float>(thickness.v);
    if (atten_dist.has) m.attenuation_distance = static_cast<float>(atten_dist.v);
    if (ior.has) m.ior = static_cast<float>(ior.v);
    if (spec_factor.has) m.specular_factor = static_cast<float>(spec_factor.v);
    if (has_atten_colour) m.attenuation_color = atten_colour;
    if (has_spec_colour) m.specular_color = spec_colour;
    return true;
}

// ---- read-only measurement ops ------------------------------------

TransmissionResult transmission_report_op(Scene& s, const json& op) {
    (void)op;
    json mats = json::array();
    int transmissive = 0;
    for (size_t i = 0; i < s.materials.size(); ++i) {
        const Material& m = s.materials[i];
        json users = json::array();
        for (const Node& n : s.nodes)
            if (n.material == static_cast<int>(i)) users.push_back(n.name);
        if (m.transmission > 0.0f) ++transmissive;
        json row = material_fields_json(m);
        row["material"] = m.name;
        row["used_by"] = users;
        row["transmissive"] = m.transmission > 0.0f;
        // Normal-incidence slab fraction at declared thickness: the
        // one number that says whether this material reads as glass.
        row["normal_incidence_fraction"] =
            slab_transmission(m, std::max(0.0f, m.thickness), 1.0).fraction;
        mats.push_back(row);
    }
    return ok({{"materials", mats},
               {"material_count", static_cast<int>(s.materials.size())},
               {"transmissive_count", transmissive}},
              std::to_string(transmissive) + " transmissive material(s)");
}

TransmissionResult transmission_probe_op(Scene& s, const json& op) {
    std::string err;
    const int ni = resolve_target_node(s, op, err, "transmission_probe");
    if (ni < 0) return fail(err);
    int node_out = -1;
    const int mi = resolve_material(s, op, err, false, &node_out);
    if (mi < 0) return fail("transmission_probe: " + err);
    const Material& mat = s.materials[static_cast<size_t>(mi)];
    Vec3 dir{0, 0, -1};
    vec3_param(op, "direction", dir);
    if (length(dir) < 1e-6f)
        return fail("transmission_probe: direction must be non-zero");
    dir = normalize(dir);
    Vec3 origin;
    if (!vec3_param(op, "origin", origin)) {
        Vec3 mn, mx, centre;
        node_bounds(s, ni, mn, mx, centre);
        const double back = std::max(0.5, static_cast<double>(length(mx - mn))) + 1.0;
        origin = centre - dir * static_cast<float>(back);
    }
    const std::vector<WTri> all = world_tris(s);
    const ProbeOut p = probe_ray(s, all, ni, mat, origin, dir);
    if (!p.entered)
        return fail("transmission_probe: ray from origin along direction "
                    "does not enter '" +
                    s.nodes[static_cast<size_t>(ni)].name + "'");
    json data = {{"target", s.nodes[static_cast<size_t>(ni)].name},
                 {"material", mat.name},
                 {"entry_point", vec_json(p.entry)},
                 {"exit_point", vec_json(p.exit_point)},
                 {"exit_direction", vec_json(p.exit_dir)},
                 {"geometric_thickness", p.path},
                 {"incidence_cosine", p.cos_i},
                 {"fresnel_entry", p.slab.fresnel_entry},
                 {"fresnel_exit", p.slab.fresnel_exit},
                 {"tir", p.tir},
                 {"transmitted_fraction", p.slab.fraction},
                 {"transmitted_colour", vec_json(p.slab.colour)},
                 {"background",
                  p.background_node >= 0
                      ? json(s.nodes[static_cast<size_t>(p.background_node)].name)
                      : json(nullptr)},
                 {"background_distance", p.background_t}};
    return ok(data, "transmitted fraction " +
                        std::to_string(p.slab.fraction) + " through " +
                        s.nodes[static_cast<size_t>(ni)].name);
}

TransmissionResult translucency_score_op(Scene& s, const json& op) {
    std::string err;
    const int ni = resolve_target_node(s, op, err, "translucency_score");
    if (ni < 0) return fail(err);
    const int mi = resolve_material(s, op, err, false);
    if (mi < 0) return fail("translucency_score: " + err);
    const Material& mat = s.materials[static_cast<size_t>(mi)];
    const int samples = static_cast<int>(num(op, "samples", 128));
    const ScoreOut sc = translucency(s, ni, mat, samples);
    if (sc.entered == 0)
        return fail("translucency_score: no sampled ray entered '" +
                    s.nodes[static_cast<size_t>(ni)].name + "'");
    return ok({{"target", s.nodes[static_cast<size_t>(ni)].name},
               {"material", mat.name},
               {"score", sc.score},
               {"mean_path_length", sc.mean_path},
               {"mean_transmitted_colour", vec_json(sc.mean_colour)},
               {"rays", sc.rays},
               {"entered", sc.entered},
               {"tir_rays", sc.tir},
               {"verdict", sc.score <= 0.001   ? "opaque"
                           : sc.score < 0.25   ? "faintly translucent"
                           : sc.score < 0.6    ? "translucent"
                                               : "clearly transmissive"}},
              "translucency score " + std::to_string(sc.score));
}

TransmissionResult see_through_check_op(Scene& s, const json& op) {
    std::string err;
    const int ni = resolve_target_node(s, op, err, "see_through_check");
    if (ni < 0) return fail(err);
    const int mi = resolve_material(s, op, err, false);
    if (mi < 0) return fail("see_through_check: " + err);
    const Material& mat = s.materials[static_cast<size_t>(mi)];
    Vec3 dir{0, 0, -1};
    vec3_param(op, "direction", dir);
    if (length(dir) < 1e-6f)
        return fail("see_through_check: direction must be non-zero");
    dir = normalize(dir);
    const int grid = std::max(2, std::min(64, static_cast<int>(num(op, "grid", 16))));
    Vec3 mn, mx, centre;
    node_bounds(s, ni, mn, mx, centre);
    // Orthonormal frame across the view direction, sized to bounds.
    Vec3 u = std::abs(dir.y) < 0.9f ? normalize(cross(dir, Vec3{0, 1, 0}))
                                     : normalize(cross(dir, Vec3{1, 0, 0}));
    Vec3 v = cross(u, dir);
    const double ext = std::max(0.05, 0.5 * length(mx - mn));
    const double back = ext * 2.0 + 1.0;
    const std::vector<WTri> all = world_tris(s);
    int through = 0, with_background = 0;
    double frac_sum = 0;
    std::map<std::string, int> bg_counts;
    for (int gy = 0; gy < grid; ++gy)
        for (int gx = 0; gx < grid; ++gx) {
            const double fu = (gx + 0.5) / grid * 2.0 - 1.0;
            const double fv = (gy + 0.5) / grid * 2.0 - 1.0;
            const Vec3 origin = centre + u * static_cast<float>(fu * ext) +
                                v * static_cast<float>(fv * ext) -
                                dir * static_cast<float>(back);
            const ProbeOut p = probe_ray(s, all, ni, mat, origin, dir);
            if (!p.entered) continue;
            ++through;
            frac_sum += p.slab.fraction;
            if (p.background_node >= 0) {
                ++with_background;
                bg_counts[s.nodes[static_cast<size_t>(p.background_node)].name]++;
            }
        }
    if (through == 0)
        return fail("see_through_check: no grid ray entered '" +
                    s.nodes[static_cast<size_t>(ni)].name +
                    "' along direction");
    const double mean_frac = frac_sum / through;
    json bg = json::array();
    for (const auto& kv : bg_counts)
        bg.push_back({{"part", kv.first}, {"rays", kv.second}});
    // Background visibility: how much of what is behind actually
    // reaches the eye through the part — rays that found background
    // times the light fraction they carried.
    const double visibility =
        static_cast<double>(with_background) / through * mean_frac;
    return ok({{"target", s.nodes[static_cast<size_t>(ni)].name},
               {"material", mat.name},
               {"grid", grid},
               {"rays_through_part", through},
               {"rays_reaching_background", with_background},
               {"mean_transmitted_fraction", mean_frac},
               {"background_visibility", visibility},
               {"background_parts", bg},
               {"verdict", visibility <= 0.001  ? "background not visible"
                           : visibility < 0.2   ? "background faintly visible"
                           : visibility < 0.5   ? "background visible"
                                                : "background clearly visible"}},
              "background visibility " + std::to_string(visibility));
}

TransmissionResult attenuation_report_op(Scene& s, const json& op) {
    std::string err;
    int ni = -1;
    const int mi = resolve_material(s, op, err, false, &ni);
    if (mi < 0) return fail("attenuation_report: " + err);
    const Material& mat = s.materials[static_cast<size_t>(mi)];
    double path = num(op, "path", -1.0);
    std::string path_source = "parameter";
    if (path < 0 && ni >= 0) {
        const ThicknessStats ts = measure_thickness(s, ni, 128);
        if (ts.closed > 0) {
            path = ts.mean;
            path_source = "measured mean thickness";
        }
    }
    if (path < 0) {
        path = std::max(0.0f, mat.thickness);
        path_source = "material thickness";
    }
    const Vec3 t = volume_transmittance(mat, path);
    // Half-distance per channel: path where transmittance = 0.5.
    auto half = [&](float c) -> json {
        if (mat.attenuation_distance <= 0.0f || c >= 1.0f) return nullptr;
        if (c <= 0.0f) return 0.0;
        return mat.attenuation_distance * std::log(0.5) / std::log(c);
    };
    return ok({{"material", mat.name},
               {"attenuation_color", vec_json(mat.attenuation_color)},
               {"attenuation_distance", mat.attenuation_distance},
               {"path_length", path},
               {"path_source", path_source},
               {"transmittance", vec_json(t)},
               {"transmittance_luminance", luminance(t)},
               {"half_distance", {half(mat.attenuation_color.x),
                                   half(mat.attenuation_color.y),
                                   half(mat.attenuation_color.z)}}});
}

TransmissionResult attenuation_curve_op(Scene& s, const json& op) {
    std::string err;
    const int mi = resolve_material(s, op, err, false);
    if (mi < 0) return fail("attenuation_curve: " + err);
    const Material& mat = s.materials[static_cast<size_t>(mi)];
    const double max_d = num(op, "max_distance", 2.0);
    const int steps = std::max(2, std::min(64, static_cast<int>(num(op, "steps", 9))));
    if (!(max_d > 0.0))
        return fail("attenuation_curve: max_distance must be > 0");
    json rows = json::array();
    for (int i = 0; i < steps; ++i) {
        const double d = max_d * i / (steps - 1);
        const Vec3 t = volume_transmittance(mat, d);
        rows.push_back({{"distance", d},
                        {"transmittance", vec_json(t)},
                        {"luminance", luminance(t)}});
    }
    return ok({{"material", mat.name}, {"curve", rows}});
}

TransmissionResult thickness_measure_op(Scene& s, const json& op) {
    std::string err;
    const int ni = resolve_target_node(s, op, err, "thickness_measure");
    if (ni < 0) return fail(err);
    const int samples = static_cast<int>(num(op, "samples", 256));
    const ThicknessStats ts = measure_thickness(s, ni, samples);
    if (ts.samples == 0)
        return fail("thickness_measure: '" +
                    s.nodes[static_cast<size_t>(ni)].name +
                    "' has no measurable triangles");
    const bool sheet = ts.closed == 0;
    return ok({{"target", s.nodes[static_cast<size_t>(ni)].name},
               {"samples", ts.samples},
               {"closed_samples", ts.closed},
               {"open_samples", ts.samples - ts.closed},
               {"is_sheet", sheet},
               {"thickness_mean", ts.mean},
               {"thickness_min", ts.mn},
               {"thickness_max", ts.mx},
               {"thickness_p95", ts.p95}},
              sheet ? "sheet (no exit face): geometric thickness 0"
                    : "mean thickness " + std::to_string(ts.mean));
}

TransmissionResult fresnel_report_op(Scene& s, const json& op) {
    std::string err;
    const int mi = resolve_material(s, op, err, false);
    if (mi < 0) return fail("fresnel_report: " + err);
    const Material& mat = s.materials[static_cast<size_t>(mi)];
    const double ior = std::max(1.0, static_cast<double>(mat.ior));
    json rows = json::array();
    for (double deg : {0.0, 15.0, 30.0, 45.0, 60.0, 75.0, 85.0}) {
        const double cos_i = std::cos(deg * kPi / 180.0);
        rows.push_back({{"angle_deg", deg},
                        {"reflectance", fresnel_exact(1.0, ior, cos_i)}});
    }
    const double f0 = fresnel_exact(1.0, ior, 1.0);
    return ok({{"material", mat.name},
               {"ior", ior},
               {"f0", f0},
               {"f0_with_specular_factor", f0 * mat.specular_factor},
               {"critical_angle_deg",
                ior > 1.0 ? std::asin(1.0 / ior) * 180.0 / kPi : 90.0},
               {"reflectance_by_angle", rows}});
}

TransmissionResult refraction_report_op(Scene& s, const json& op) {
    std::string err;
    const int mi = resolve_material(s, op, err, false);
    if (mi < 0) return fail("refraction_report: " + err);
    const Material& mat = s.materials[static_cast<size_t>(mi)];
    const double ior = std::max(1.0, static_cast<double>(mat.ior));
    const double slab = num(op, "thickness", std::max(0.0f, mat.thickness));
    json rows = json::array();
    for (double deg : {0.0, 15.0, 30.0, 45.0, 60.0, 75.0}) {
        const double th_i = deg * kPi / 180.0;
        const double sin_t = std::sin(th_i) / ior;
        const double th_t = std::asin(clampd(sin_t, -1.0, 1.0));
        // Lateral shift through a parallel slab of thickness `slab`.
        const double shift =
            slab * std::sin(th_i - th_t) / std::max(1e-9, std::cos(th_t));
        rows.push_back({{"incidence_deg", deg},
                        {"refracted_deg", th_t * 180.0 / kPi},
                        {"bend_deg", deg - th_t * 180.0 / kPi},
                        {"slab_lateral_shift", shift}});
    }
    return ok({{"material", mat.name},
               {"ior", ior},
               {"slab_thickness", slab},
               {"critical_angle_deg",
                ior > 1.0 ? std::asin(1.0 / ior) * 180.0 / kPi : 90.0},
               {"by_angle", rows}});
}

TransmissionResult ior_sweep_op(Scene& s, const json& op) {
    (void)s;
    const double lo = num(op, "ior_min", 1.0);
    const double hi = num(op, "ior_max", 2.5);
    const int steps = std::max(2, std::min(64, static_cast<int>(num(op, "steps", 16))));
    if (!(lo >= 1.0 && hi > lo && hi <= 3.0))
        return fail("ior_sweep: need 1 <= ior_min < ior_max <= 3");
    json rows = json::array();
    for (int i = 0; i < steps; ++i) {
        const double ior = lo + (hi - lo) * i / (steps - 1);
        const double th_t = std::asin(std::sin(45.0 * kPi / 180.0) / ior);
        rows.push_back({{"ior", ior},
                        {"f0", fresnel_exact(1.0, ior, 1.0)},
                        {"critical_angle_deg", std::asin(1.0 / ior) * 180.0 / kPi},
                        {"bend_at_45_deg", 45.0 - th_t * 180.0 / kPi}});
    }
    return ok({{"sweep", rows}});
}

TransmissionResult membrane_report_op(Scene& s, const json& op) {
    const double thin = num(op, "thin_threshold", 0.05);
    json rows = json::array();
    for (int i = 0; i < static_cast<int>(s.nodes.size()); ++i) {
        const Node& n = s.nodes[static_cast<size_t>(i)];
        if (n.type != NodeType::Mesh || n.mesh < 0 ||
            n.mesh >= static_cast<int>(s.meshes.size()))
            continue;
        if (op.contains("target") && op["target"].is_string() &&
            n.name != op["target"].get<std::string>())
            continue;
        const ThicknessStats ts = measure_thickness(s, i, 128);
        const bool is_membrane = ts.samples > 0 && (ts.closed == 0 || ts.mean < thin);
        if (!is_membrane && !op.contains("target")) continue;
        json row = {{"part", n.name},
                    {"is_membrane", is_membrane},
                    {"is_sheet", ts.closed == 0 && ts.samples > 0},
                    {"thickness_mean", ts.mean},
                    {"thickness_max", ts.mx}};
        if (n.material >= 0 &&
            n.material < static_cast<int>(s.materials.size())) {
            const Material& m = s.materials[static_cast<size_t>(n.material)];
            row["material"] = m.name;
            row["transmission"] = m.transmission;
            row["double_sided"] = m.double_sided;
            const ScoreOut sc = translucency(s, i, m, 64);
            row["translucency_score"] = sc.score;
            row["issues"] = json::array();
            if (is_membrane && m.transmission <= 0.0f)
                row["issues"].push_back(
                    "membrane is opaque (transmission 0) — membrane_make");
            if (is_membrane && !m.double_sided)
                row["issues"].push_back(
                    "membrane not double_sided: back face invisible — "
                    "transmission_repair");
        } else {
            row["material"] = nullptr;
            row["issues"] = json::array({"membrane has no material"});
        }
        rows.push_back(row);
    }
    return ok({{"membranes", rows},
               {"membrane_count", static_cast<int>(rows.size())},
               {"thin_threshold", thin}});
}

TransmissionResult light_through_report_op(Scene& s, const json& op) {
    std::string err;
    const int ni = resolve_target_node(s, op, err, "light_through_report");
    if (ni < 0) return fail(err);
    const int mi = resolve_material(s, op, err, false);
    if (mi < 0) return fail("light_through_report: " + err);
    const Material& mat = s.materials[static_cast<size_t>(mi)];
    Vec3 sun{0.4f, -1.0f, 0.2f};
    vec3_param(op, "sun_direction", sun);
    if (length(sun) < 1e-6f || sun.y >= -0.01f)
        return fail("light_through_report: sun_direction must point "
                    "downward (y < 0)");
    sun = normalize(sun);
    const double ground_y = num(op, "ground_y", 0.0);
    Vec3 mn, mx, centre;
    node_bounds(s, ni, mn, mx, centre);
    const double ext = std::max(0.05, 0.5 * length(mx - mn));
    const int grid = 16;
    Vec3 u = normalize(cross(sun, Vec3{0, 0, 1}));
    if (length(u) < 0.5f) u = {1, 0, 0};
    Vec3 v = cross(u, sun);
    const std::vector<WTri> all = world_tris(s);
    int through = 0, landed = 0;
    double frac_sum = 0;
    std::vector<Vec3> spots;
    for (int gy = 0; gy < grid; ++gy)
        for (int gx = 0; gx < grid; ++gx) {
            const double fu = (gx + 0.5) / grid * 2.0 - 1.0;
            const double fv = (gy + 0.5) / grid * 2.0 - 1.0;
            const Vec3 origin = centre + u * static_cast<float>(fu * ext) +
                                v * static_cast<float>(fv * ext) -
                                sun * static_cast<float>(ext * 2.0 + 1.0);
            const ProbeOut p = probe_ray(s, all, ni, mat, origin, sun);
            if (!p.entered) continue;
            ++through;
            frac_sum += p.slab.fraction;
            if (p.exit_dir.y < -0.01f) {
                const double t =
                    (ground_y - p.exit_point.y) / p.exit_dir.y;
                if (t > 0) {
                    ++landed;
                    spots.push_back(p.exit_point +
                                    p.exit_dir * static_cast<float>(t));
                }
            }
        }
    if (through == 0)
        return fail("light_through_report: sun rays miss '" +
                    s.nodes[static_cast<size_t>(ni)].name + "'");
    // Focus ratio: spread of ground spots vs spread of entry grid —
    // > 1 means the part concentrates light (lens-like), < 1 spreads.
    double spread = 0;
    if (spots.size() > 1) {
        Vec3 c{0, 0, 0};
        for (Vec3 p : spots) c = c + p;
        c = c * (1.0f / static_cast<float>(spots.size()));
        double acc = 0;
        for (Vec3 p : spots) acc += length(p - c);
        spread = acc / static_cast<double>(spots.size());
    }
    const double entry_spread = ext * 0.7;
    return ok({{"target", s.nodes[static_cast<size_t>(ni)].name},
               {"material", mat.name},
               {"rays_through_part", through},
               {"rays_reaching_ground", landed},
               {"mean_transmitted_fraction", frac_sum / through},
               {"ground_spot_spread", spread},
               {"focus_ratio", spread > 1e-9 ? entry_spread / spread : 0.0},
               {"ground_y", ground_y}});
}

TransmissionResult transmission_render_check_op(Scene& s, const json& op) {
    const int w = std::max(32, std::min(640, static_cast<int>(num(op, "width", 320))));
    const int h = std::max(32, std::min(640, static_cast<int>(num(op, "height", 240))));
    bool any = false;
    for (const Material& m : s.materials)
        if (m.transmission > 0.0f) any = true;
    if (!any)
        return fail("transmission_render_check: no material has "
                    "transmission > 0 — nothing to check");
    const Preview with_t = render_preview(s, w, h, 1);
    Scene opaque = s;
    for (Material& m : opaque.materials) m.transmission = 0.0f;
    const Preview without = render_preview(opaque, w, h, 1);
    const size_t n = std::min(with_t.rgba.size(), without.rgba.size());
    size_t changed = 0;
    double delta_sum = 0;
    int delta_max = 0;
    for (size_t i = 0; i + 3 < n; i += 4) {
        int d = 0;
        for (int c = 0; c < 3; ++c)
            d = std::max(d, std::abs(static_cast<int>(with_t.rgba[i + c]) -
                                     static_cast<int>(without.rgba[i + c])));
        if (d > 4) ++changed;
        delta_sum += d;
        delta_max = std::max(delta_max, d);
    }
    const size_t pixels = n / 4;
    return ok({{"width", w},
               {"height", h},
               {"changed_pixels", static_cast<int>(changed)},
               {"changed_fraction",
                pixels ? static_cast<double>(changed) / pixels : 0.0},
               {"mean_channel_delta", pixels ? delta_sum / pixels : 0.0},
               {"max_channel_delta", delta_max},
               {"renderer", "software preview transmission pass "
                            "(screen-space, single layer)"},
               {"verdict", changed > 0 ? "transmission visible in preview"
                                       : "transmission NOT visible in preview"}});
}

TransmissionResult transmission_compare_op(Scene& s, const json& op) {
    const std::string a_name = str(op, "a", str(op, "material_a"));
    const std::string b_name = str(op, "b", str(op, "material_b"));
    if (a_name.empty() || b_name.empty())
        return fail("transmission_compare: pass a and b material names");
    const Material *a = nullptr, *b = nullptr;
    int na = 0, nb = 0;
    for (const Material& m : s.materials) {
        if (m.name == a_name) { a = &m; ++na; }
        if (m.name == b_name) { b = &m; ++nb; }
    }
    if (!a) return fail("transmission_compare: no material named '" + a_name + "'");
    if (!b) return fail("transmission_compare: no material named '" + b_name + "'");
    if (na > 1 || nb > 1)
        return fail("transmission_compare: ambiguous material name (" +
                    std::to_string(na) + "/" + std::to_string(nb) +
                    " matches); give parts unique materials first");
    auto frac = [](const Material& m) {
        return slab_transmission(m, std::max(0.0f, m.thickness), 1.0).fraction;
    };
    return ok({{"a", a_name},
               {"b", b_name},
               {"a_fields", material_fields_json(*a)},
               {"b_fields", material_fields_json(*b)},
               {"delta", {{"transmission", b->transmission - a->transmission},
                          {"ior", b->ior - a->ior},
                          {"thickness", b->thickness - a->thickness},
                          {"normal_incidence_fraction", frac(*b) - frac(*a)}}}});
}

// Audit findings shared by transmission_audit / _gate / _repair /
// _pass so all four name the same mistakes the same way.
struct TransmissionFinding {
    std::string material;
    std::string issue;
    std::string severity;  // error | warning
    std::string repair_op;
};
std::vector<TransmissionFinding> transmission_audit_scene(Scene& s) {
    std::vector<TransmissionFinding> out;
    for (size_t i = 0; i < s.materials.size(); ++i) {
        const Material& m = s.materials[i];
        if (m.transmission <= 0.0f) continue;
        auto add = [&](const std::string& issue, const std::string& sev,
                       const std::string& repair) {
            out.push_back({m.name, issue, sev, repair});
        };
        if (m.metallic > 0.5f)
            add("metallic " + std::to_string(m.metallic) +
                    " with transmission: metals do not transmit, the "
                    "diffuse fraction transmission replaces is gone",
                "error", "transmission_repair");
        if (m.ior < 1.0f || m.ior > 3.0f)
            add("ior " + std::to_string(m.ior) + " outside 1..3", "error",
                "transmission_repair");
        if (m.opacity < 0.999f && m.alpha_mode == Material::AlphaMode::Blend)
            add("opacity blend AND transmission: light is double-counted "
                "(alpha fades it, transmission refracts it)",
                "warning", "transmission_repair");
        const bool atten_set = m.attenuation_distance > 0.0f &&
                               luminance(m.attenuation_color) < 0.999;
        if (atten_set && m.thickness <= 0.0f)
            add("attenuation set but thickness 0: volume colour never "
                "applies in thin-walled mode",
                "warning", "thickness_bake");
        // Thin parts using it should be double-sided.
        for (int ni = 0; ni < static_cast<int>(s.nodes.size()); ++ni) {
            const Node& n = s.nodes[static_cast<size_t>(ni)];
            if (n.material != static_cast<int>(i) ||
                n.type != NodeType::Mesh)
                continue;
            const ThicknessStats ts = measure_thickness(s, ni, 64);
            if (ts.samples > 0 && ts.closed == 0 && !m.double_sided)
                add("sheet part '" + n.name +
                        "' uses this material but it is not double_sided: "
                        "the back face is invisible",
                    "warning", "transmission_repair");
        }
    }
    return out;
}
json findings_json(const std::vector<TransmissionFinding>& fs) {
    json arr = json::array();
    for (const TransmissionFinding& f : fs)
        arr.push_back({{"material", f.material},
                       {"issue", f.issue},
                       {"severity", f.severity},
                       {"repair_op", f.repair_op}});
    return arr;
}

TransmissionResult transmission_audit_op(Scene& s, const json& op) {
    (void)op;
    const std::vector<TransmissionFinding> fs = transmission_audit_scene(s);
    int errors = 0;
    for (const TransmissionFinding& f : fs)
        if (f.severity == "error") ++errors;
    return ok({{"findings", findings_json(fs)},
               {"finding_count", static_cast<int>(fs.size())},
               {"error_count", errors},
               {"verdict", fs.empty() ? "clean" : errors ? "errors" : "warnings"}},
              fs.empty() ? "transmission audit clean"
                         : std::to_string(fs.size()) + " finding(s)");
}

TransmissionResult transmission_gate_op(Scene& s, const json& op) {
    const double min_score = num(op, "min_score", -1.0);
    const bool require_clean = op.value("require_clean_audit", true);
    json checks = json::array();
    bool pass = true;
    if (require_clean) {
        const std::vector<TransmissionFinding> fs = transmission_audit_scene(s);
        int errors = 0;
        for (const TransmissionFinding& f : fs)
            if (f.severity == "error") ++errors;
        checks.push_back({{"check", "audit_errors"},
                          {"value", errors},
                          {"threshold", 0},
                          {"pass", errors == 0}});
        if (errors > 0) pass = false;
    }
    if (min_score >= 0.0) {
        std::string err;
        const int ni = resolve_target_node(s, op, err, "transmission_gate");
        if (ni < 0) return fail(err + " (min_score needs a target)");
        const int mi = resolve_material(s, op, err, false);
        if (mi < 0) return fail("transmission_gate: " + err);
        const ScoreOut sc =
            translucency(s, ni, s.materials[static_cast<size_t>(mi)], 128);
        checks.push_back({{"check", "translucency_score"},
                          {"target", s.nodes[static_cast<size_t>(ni)].name},
                          {"value", sc.score},
                          {"threshold", min_score},
                          {"pass", sc.score >= min_score}});
        if (sc.score < min_score) pass = false;
    }
    if (checks.empty())
        return fail("transmission_gate: nothing to check — pass "
                    "min_score with a target and/or require_clean_audit");
    return ok({{"pass", pass}, {"checks", checks}},
              pass ? "transmission gate PASS" : "transmission gate FAIL");
}

// ---- mutating ops --------------------------------------------------

TransmissionResult transmission_set_op(Scene& s, const json& op) {
    std::string err;
    const int mi = resolve_material(s, op, err, true);
    if (mi < 0) return fail("transmission_set: " + err);
    Material& m = s.materials[static_cast<size_t>(mi)];
    const json before = material_fields_json(m);
    if (!apply_transmission_fields(m, op, err, "transmission_set"))
        return fail(err);
    return ok({{"material", m.name},
               {"before", before},
               {"after", material_fields_json(m)}},
              "transmission set on " + m.name);
}

struct TransmissionPreset {
    const char* name;
    float transmission, ior, thickness, atten_dist, roughness;
    Vec3 atten_colour;
    bool double_sided;
};
// Real-world values: IORs are the textbook figures; attenuation is
// the colour white light takes over attenuation_distance units.
const TransmissionPreset kTransmissionPresets[] = {
    {"glass", 1.0f, 1.5f, 0.0f, 0.0f, 0.05f, {1, 1, 1}, false},
    {"water", 1.0f, 1.333f, 0.0f, 2.0f, 0.02f, {0.75f, 0.92f, 0.98f}, false},
    {"ice", 0.9f, 1.31f, 0.0f, 0.5f, 0.35f, {0.85f, 0.94f, 1.0f}, false},
    {"diamond", 1.0f, 2.417f, 0.0f, 0.0f, 0.0f, {1, 1, 1}, false},
    {"resin", 0.85f, 1.55f, 0.0f, 0.4f, 0.25f, {0.98f, 0.85f, 0.6f}, false},
    {"amber", 0.7f, 1.54f, 0.0f, 0.3f, 0.3f, {0.95f, 0.55f, 0.15f}, false},
    {"wing_membrane", 0.92f, 1.38f, 0.002f, 0.05f, 0.15f,
     {0.8f, 0.97f, 0.95f}, true},
    {"frosted_glass", 1.0f, 1.5f, 0.0f, 0.0f, 0.6f, {1, 1, 1}, false},
};
void apply_transmission_preset(Material& m, const TransmissionPreset& p) {
    m.transmission = p.transmission;
    m.ior = p.ior;
    m.thickness = p.thickness;
    m.attenuation_distance = p.atten_dist;
    m.attenuation_color = p.atten_colour;
    m.roughness = p.roughness;
    if (p.double_sided) m.double_sided = true;
    m.metallic = 0.0f;  // metals do not transmit
}

TransmissionResult transmission_preset_op(Scene& s, const json& op) {
    const std::string kind = str(op, "kind", str(op, "preset"));
    const TransmissionPreset* found = nullptr;
    std::string names;
    for (const TransmissionPreset& p : kTransmissionPresets) {
        if (kind == p.name) found = &p;
        if (!names.empty()) names += "/";
        names += p.name;
    }
    if (!found)
        return fail("transmission_preset: unknown kind '" + kind +
                    "' (one of " + names + ")");
    std::string err;
    const int mi = resolve_material(s, op, err, true);
    if (mi < 0) return fail("transmission_preset: " + err);
    Material& m = s.materials[static_cast<size_t>(mi)];
    const json before = material_fields_json(m);
    apply_transmission_preset(m, *found);
    // Optional tint overrides the preset attenuation colour.
    Vec3 tint;
    if (vec3_param(op, "tint", tint)) {
        m.attenuation_color = tint;
        if (m.attenuation_distance <= 0.0f) m.attenuation_distance = 0.5f;
    }
    return ok({{"material", m.name},
               {"preset", found->name},
               {"before", before},
               {"after", material_fields_json(m)}},
              std::string(found->name) + " preset on " + m.name);
}

TransmissionResult transmission_clear_op(Scene& s, const json& op) {
    std::string err;
    const int mi = resolve_material(s, op, err, false);
    if (mi < 0) return fail("transmission_clear: " + err);
    Material& m = s.materials[static_cast<size_t>(mi)];
    const json before = material_fields_json(m);
    m.transmission = 0.0f;
    m.thickness = 0.0f;
    m.attenuation_color = {1, 1, 1};
    m.attenuation_distance = 0.0f;
    m.ior = 1.5f;
    m.specular_factor = 1.0f;
    m.specular_color = {1, 1, 1};
    return ok({{"material", m.name},
               {"before", before},
               {"after", material_fields_json(m)}},
              "transmission cleared on " + m.name);
}

TransmissionResult transmission_copy_op(Scene& s, const json& op) {
    const std::string from = str(op, "from");
    if (from.empty())
        return fail("transmission_copy: pass from (source material name)");
    const Material* src = nullptr;
    int matches = 0;
    for (const Material& m : s.materials)
        if (m.name == from) {
            src = &m;
            ++matches;
        }
    if (!src)
        return fail("transmission_copy: no material named '" + from + "'");
    if (matches > 1)
        return fail("transmission_copy: material name '" + from +
                    "' is ambiguous (" + std::to_string(matches) +
                    " matches); give the source part a unique material "
                    "first");
    const Material copy = *src;  // resolve may grow the vector
    std::string err;
    const int mi = resolve_material(s, op, err, true);
    if (mi < 0) return fail("transmission_copy: " + err);
    Material& m = s.materials[static_cast<size_t>(mi)];
    const json before = material_fields_json(m);
    m.transmission = copy.transmission;
    m.thickness = copy.thickness;
    m.attenuation_color = copy.attenuation_color;
    m.attenuation_distance = copy.attenuation_distance;
    m.ior = copy.ior;
    m.specular_factor = copy.specular_factor;
    m.specular_color = copy.specular_color;
    return ok({{"material", m.name},
               {"from", from},
               {"before", before},
               {"after", material_fields_json(m)}});
}

TransmissionResult transmission_blend_op(Scene& s, const json& op) {
    const std::string a_name = str(op, "a");
    const std::string b_name = str(op, "b");
    const double t = num(op, "t", 0.5);
    if (a_name.empty() || b_name.empty())
        return fail("transmission_blend: pass a and b material names");
    if (!(t >= 0.0 && t <= 1.0))
        return fail("transmission_blend: t must be 0..1");
    const Material *a = nullptr, *b = nullptr;
    int na = 0, nb = 0;
    for (const Material& m : s.materials) {
        if (m.name == a_name) { a = &m; ++na; }
        if (m.name == b_name) { b = &m; ++nb; }
    }
    if (!a) return fail("transmission_blend: no material named '" + a_name + "'");
    if (!b) return fail("transmission_blend: no material named '" + b_name + "'");
    if (na > 1 || nb > 1)
        return fail("transmission_blend: ambiguous material name (" +
                    std::to_string(na) + "/" + std::to_string(nb) +
                    " matches); give parts unique materials first");
    const Material ca = *a, cb = *b;
    std::string err;
    const int mi = resolve_material(s, op, err, true);
    if (mi < 0) return fail("transmission_blend: " + err);
    Material& m = s.materials[static_cast<size_t>(mi)];
    const json before = material_fields_json(m);
    auto mix = [&](float x, float y) {
        return static_cast<float>(x + (y - x) * t);
    };
    m.transmission = mix(ca.transmission, cb.transmission);
    m.thickness = mix(ca.thickness, cb.thickness);
    m.ior = mix(ca.ior, cb.ior);
    m.specular_factor = mix(ca.specular_factor, cb.specular_factor);
    // Attenuation distance 0 means infinite; blending through it is
    // meaningless, so a blend touching infinity keeps the finite
    // side's distance (named in the result).
    std::string note;
    if (ca.attenuation_distance > 0 && cb.attenuation_distance > 0)
        m.attenuation_distance =
            mix(ca.attenuation_distance, cb.attenuation_distance);
    else if (ca.attenuation_distance > 0 || cb.attenuation_distance > 0) {
        m.attenuation_distance =
            std::max(ca.attenuation_distance, cb.attenuation_distance);
        note = "one side had infinite attenuation distance; kept the "
               "finite distance";
    }
    m.attenuation_color = lerp(ca.attenuation_color, cb.attenuation_color,
                               static_cast<float>(t));
    m.specular_color =
        lerp(ca.specular_color, cb.specular_color, static_cast<float>(t));
    return ok({{"material", m.name},
               {"a", a_name},
               {"b", b_name},
               {"t", t},
               {"note", note},
               {"before", before},
               {"after", material_fields_json(m)}});
}

TransmissionResult transmission_tune_op(Scene& s, const json& op) {
    std::string err;
    const int ni = resolve_target_node(s, op, err, "transmission_tune");
    if (ni < 0) return fail(err);
    const int mi = resolve_material(s, op, err, false);
    if (mi < 0) return fail("transmission_tune: " + err);
    const double goal = num(op, "goal_score", num(op, "goal", -1.0));
    if (!(goal > 0.0 && goal < 1.0))
        return fail("transmission_tune: goal_score must be in (0, 1)");
    Material& m = s.materials[static_cast<size_t>(mi)];
    if (m.metallic > 0.5f)
        return fail("transmission_tune: material '" + m.name +
                    "' is metallic; metals do not transmit — "
                    "transmission_repair first");
    const ScoreOut before = translucency(s, ni, m, 128);
    // Score is linear in the transmission factor (every other term
    // is factor-independent), so one measured probe solves it:
    // score_at_1 = before.score / current factor (or measure at 1).
    double score_at_1;
    if (m.transmission > 1e-6f) {
        score_at_1 = before.score / m.transmission;
    } else {
        Material probe = m;
        probe.transmission = 1.0f;
        score_at_1 = translucency(s, ni, probe, 128).score;
    }
    if (score_at_1 <= 1e-9)
        return fail("transmission_tune: even transmission 1 scores 0 on '" +
                    s.nodes[static_cast<size_t>(ni)].name +
                    "' (attenuation too strong or geometry traps light)");
    const double needed = goal / score_at_1;
    const bool reachable = needed <= 1.0;
    m.transmission = static_cast<float>(clampd(needed, 0.0, 1.0));
    const ScoreOut after = translucency(s, ni, m, 128);
    return ok({{"target", s.nodes[static_cast<size_t>(ni)].name},
               {"material", m.name},
               {"goal_score", goal},
               {"score_before", before.score},
               {"score_after", after.score},
               {"transmission_after", m.transmission},
               {"reachable", reachable},
               {"max_score", score_at_1}},
              reachable ? "tuned to goal score"
                        : "goal unreachable; transmission set to 1 (max "
                          "score " +
                              std::to_string(score_at_1) + ")");
}

TransmissionResult thickness_bake_op(Scene& s, const json& op) {
    std::string err;
    const int ni = resolve_target_node(s, op, err, "thickness_bake");
    if (ni < 0) return fail(err);
    const int mi = resolve_material(s, op, err, true);
    if (mi < 0) return fail("thickness_bake: " + err);
    const ThicknessStats ts =
        measure_thickness(s, ni, static_cast<int>(num(op, "samples", 256)));
    if (ts.samples == 0)
        return fail("thickness_bake: no measurable triangles on '" +
                    s.nodes[static_cast<size_t>(ni)].name + "'");
    Material& m = s.materials[static_cast<size_t>(mi)];
    const double before = m.thickness;
    const bool sheet = ts.closed == 0;
    // A sheet's declared thickness is the membrane depth the agent
    // authored; baking 0 would erase it. Keep it and say so.
    if (!sheet) m.thickness = static_cast<float>(ts.mean);
    return ok({{"target", s.nodes[static_cast<size_t>(ni)].name},
               {"material", m.name},
               {"thickness_before", before},
               {"thickness_after", m.thickness},
               {"measured_mean", ts.mean},
               {"measured_p95", ts.p95},
               {"is_sheet", sheet},
               {"note", sheet ? "sheet: kept declared thickness (membrane "
                                "depth), geometric thickness is 0"
                              : "thickness := measured mean"}});
}

TransmissionResult attenuation_fit_op(Scene& s, const json& op) {
    std::string err;
    const int mi = resolve_material(s, op, err, true);
    if (mi < 0) return fail("attenuation_fit: " + err);
    Vec3 desired;
    if (!vec3_param(op, "desired_color", desired))
        return fail("attenuation_fit: pass desired_color [r,g,b]");
    for (float c : {desired.x, desired.y, desired.z})
        if (!(c > 0.0f && c <= 1.0f))
            return fail("attenuation_fit: desired_color channels must "
                        "be in (0, 1]");
    const double depth = num(op, "at_depth", num(op, "depth", -1.0));
    if (!(depth > 0.0))
        return fail("attenuation_fit: at_depth must be > 0");
    Material& m = s.materials[static_cast<size_t>(mi)];
    const json before = material_fields_json(m);
    // Solve color^(depth/distance) = desired with distance := depth,
    // so attenuation_color := desired exactly. Residual is then the
    // float round-trip, measured and reported.
    m.attenuation_distance = static_cast<float>(depth);
    m.attenuation_color = desired;
    if (m.thickness <= 0.0f) m.thickness = static_cast<float>(depth);
    const Vec3 achieved = volume_transmittance(m, depth);
    const double residual =
        std::max({std::abs(achieved.x - desired.x),
                  std::abs(achieved.y - desired.y),
                  std::abs(achieved.z - desired.z)});
    return ok({{"material", m.name},
               {"desired_color", vec_json(desired)},
               {"at_depth", depth},
               {"achieved_color", vec_json(achieved)},
               {"residual", residual},
               {"before", before},
               {"after", material_fields_json(m)}});
}

TransmissionResult transmission_repair_op(Scene& s, const json& op) {
    (void)op;
    json fixes = json::array();
    for (size_t i = 0; i < s.materials.size(); ++i) {
        Material& m = s.materials[i];
        if (m.transmission <= 0.0f) continue;
        if (m.metallic > 0.5f) {
            fixes.push_back({{"material", m.name},
                             {"fix", "metallic " + std::to_string(m.metallic) +
                                         " -> 0 (metals do not transmit)"}});
            m.metallic = 0.0f;
        }
        if (m.ior < 1.0f || m.ior > 3.0f) {
            const float fixed = static_cast<float>(clampd(m.ior, 1.0, 3.0));
            fixes.push_back({{"material", m.name},
                             {"fix", "ior " + std::to_string(m.ior) + " -> " +
                                         std::to_string(fixed)}});
            m.ior = fixed;
        }
        if (m.opacity < 0.999f &&
            m.alpha_mode == Material::AlphaMode::Blend) {
            fixes.push_back({{"material", m.name},
                             {"fix", "opacity -> 1, alpha_mode -> opaque "
                                     "(transmission replaces alpha fade)"}});
            m.opacity = 1.0f;
            m.alpha_mode = Material::AlphaMode::Opaque;
        }
        const bool atten_set = m.attenuation_distance > 0.0f &&
                               luminance(m.attenuation_color) < 0.999;
        if (atten_set && m.thickness <= 0.0f) {
            // Bake from the first solid part using the material.
            for (int ni = 0; ni < static_cast<int>(s.nodes.size()); ++ni) {
                const Node& n = s.nodes[static_cast<size_t>(ni)];
                if (n.material != static_cast<int>(i) ||
                    n.type != NodeType::Mesh)
                    continue;
                const ThicknessStats ts = measure_thickness(s, ni, 128);
                if (ts.closed > 0) {
                    m.thickness = static_cast<float>(ts.mean);
                    fixes.push_back(
                        {{"material", m.name},
                         {"fix", "thickness 0 -> " +
                                     std::to_string(ts.mean) +
                                     " (measured on '" + n.name + "')"}});
                    break;
                }
            }
        }
        if (!m.double_sided) {
            for (int ni = 0; ni < static_cast<int>(s.nodes.size()); ++ni) {
                const Node& n = s.nodes[static_cast<size_t>(ni)];
                if (n.material != static_cast<int>(i) ||
                    n.type != NodeType::Mesh)
                    continue;
                const ThicknessStats ts = measure_thickness(s, ni, 64);
                if (ts.samples > 0 && ts.closed == 0) {
                    m.double_sided = true;
                    fixes.push_back(
                        {{"material", m.name},
                         {"fix", "double_sided -> true (sheet part '" +
                                     n.name + "')"}});
                    break;
                }
            }
        }
    }
    const std::vector<TransmissionFinding> remaining = transmission_audit_scene(s);
    return ok({{"fixes", fixes},
               {"fix_count", static_cast<int>(fixes.size())},
               {"remaining_findings", findings_json(remaining)}},
              std::to_string(fixes.size()) + " fix(es) applied");
}

TransmissionResult membrane_make_op(Scene& s, const json& op) {
    std::string err;
    const int ni = resolve_target_node(s, op, err, "membrane_make");
    if (ni < 0) return fail(err);
    const int mi = resolve_material(s, op, err, true);
    if (mi < 0) return fail("membrane_make: " + err);
    Material& m = s.materials[static_cast<size_t>(mi)];
    const ScoreOut before = translucency(s, ni, m, 128);
    const json fields_before = material_fields_json(m);
    for (const TransmissionPreset& p : kTransmissionPresets)
        if (std::string(p.name) == "wing_membrane") apply_transmission_preset(m, p);
    Vec3 tint;
    if (vec3_param(op, "tint", tint)) m.attenuation_color = tint;
    const ThicknessStats ts = measure_thickness(s, ni, 256);
    if (ts.closed > 0) m.thickness = static_cast<float>(ts.mean);
    const ScoreOut after = translucency(s, ni, m, 128);
    return ok({{"target", s.nodes[static_cast<size_t>(ni)].name},
               {"material", m.name},
               {"score_before", before.score},
               {"score_after", after.score},
               {"is_sheet", ts.closed == 0},
               {"before", fields_before},
               {"after", material_fields_json(m)}},
              "wing membrane on " + s.nodes[static_cast<size_t>(ni)].name +
                  ": score " + std::to_string(before.score) + " -> " +
                  std::to_string(after.score));
}

TransmissionResult glass_make_op(Scene& s, const json& op) {
    std::string err;
    const int ni = resolve_target_node(s, op, err, "glass_make");
    if (ni < 0) return fail(err);
    const int mi = resolve_material(s, op, err, true);
    if (mi < 0) return fail("glass_make: " + err);
    Material& m = s.materials[static_cast<size_t>(mi)];
    const ScoreOut before = translucency(s, ni, m, 128);
    const json fields_before = material_fields_json(m);
    for (const TransmissionPreset& p : kTransmissionPresets)
        if (std::string(p.name) == "glass") apply_transmission_preset(m, p);
    Vec3 tint;
    if (vec3_param(op, "tint", tint)) {
        m.attenuation_color = tint;
        m.attenuation_distance =
            static_cast<float>(num(op, "attenuation_distance", 0.5));
    }
    const ThicknessStats ts = measure_thickness(s, ni, 256);
    if (ts.closed > 0) m.thickness = static_cast<float>(ts.mean);
    const ScoreOut after = translucency(s, ni, m, 128);
    return ok({{"target", s.nodes[static_cast<size_t>(ni)].name},
               {"material", m.name},
               {"score_before", before.score},
               {"score_after", after.score},
               {"measured_thickness_mean", ts.mean},
               {"before", fields_before},
               {"after", material_fields_json(m)}},
              "glass on " + s.nodes[static_cast<size_t>(ni)].name +
                  ": score " + std::to_string(before.score) + " -> " +
                  std::to_string(after.score));
}

TransmissionResult transmission_pass_op(Scene& s, const json& op) {
    std::string err;
    const int ni = resolve_target_node(s, op, err, "transmission_pass");
    if (ni < 0) return fail(err);
    const int mi = resolve_material(s, op, err, true);
    if (mi < 0) return fail("transmission_pass: " + err);
    const double goal = num(op, "goal_score", 0.5);
    if (!(goal > 0.0 && goal < 1.0))
        return fail("transmission_pass: goal_score must be in (0, 1)");
    Material& m = s.materials[static_cast<size_t>(mi)];
    const ScoreOut before = translucency(s, ni, m, 128);
    const std::vector<TransmissionFinding> findings_before = transmission_audit_scene(s);
    // Repair (same code path as transmission_repair).
    TransmissionResult repair = transmission_repair_op(s, op);
    // A part with no transmission at all gets the membrane/glass
    // decision by measured geometry: sheet -> wing membrane,
    // solid -> glass. Named in the result, never silent.
    std::string seeded;
    if (m.transmission <= 0.0f) {
        const ThicknessStats ts = measure_thickness(s, ni, 128);
        const char* preset = ts.closed == 0 ? "wing_membrane" : "glass";
        for (const TransmissionPreset& p : kTransmissionPresets)
            if (std::string(p.name) == preset) apply_transmission_preset(m, p);
        if (ts.closed > 0) m.thickness = static_cast<float>(ts.mean);
        seeded = preset;
    }
    json tune_op = op;
    tune_op["goal_score"] = goal;
    TransmissionResult tune = transmission_tune_op(s, tune_op);
    const ScoreOut after = translucency(s, ni, m, 128);
    const std::vector<TransmissionFinding> findings_after = transmission_audit_scene(s);
    return ok({{"target", s.nodes[static_cast<size_t>(ni)].name},
               {"material", m.name},
               {"goal_score", goal},
               {"score_before", before.score},
               {"score_after", after.score},
               {"seeded_preset", seeded},
               {"findings_before", findings_json(findings_before)},
               {"repair", repair.data},
               {"tune", tune.ok ? tune.data : json(nullptr)},
               {"tune_error", tune.ok ? json(nullptr) : json(tune.message)},
               {"findings_after", findings_json(findings_after)},
               {"after", material_fields_json(m)}},
              "transmission pass: score " + std::to_string(before.score) +
                  " -> " + std::to_string(after.score));
}

TransmissionResult optics_trace_report_op(Scene& s, const json& op) {
    const std::string name = "optics_trace_report";
    int max_bounces = 16;
    std::string err;
    if (!optics_max_bounces(op, name, max_bounces, err)) return fail(err);
    int target = -1;
    if (op.contains("target")) {
        target = resolve_target_node(s, op, err, "optics_trace_report");
        if (target < 0) return fail(err);
    }
    Vec3 dir{0, 0, -1};
    if (optics_vec_param(op, "direction", name, dir, err)) {
        if (length(dir) < 1e-6f)
            return fail(name + ": direction must be non-zero");
    } else if (!err.empty()) {
        return fail(err);
    }
    dir = normalize(dir);
    Vec3 origin{0, 0, 0};
    if (optics_vec_param(op, "origin", name, origin, err)) {
        // declared origin used as-is
    } else if (!err.empty()) {
        return fail(err);
    } else if (target >= 0) {
        Vec3 mn, mx, centre;
        node_bounds(s, target, mn, mx, centre);
        const double back =
            std::max(0.5, static_cast<double>(length(mx - mn))) + 1.0;
        origin = centre - dir * static_cast<float>(back);
    } else {
        return fail(name + ": pass origin (declared ray) or target");
    }
    OpticsWorld world(s);
    const OpticsTrace tr = trace_optics(world, origin, dir, max_bounces);
    json data = optics_trace_json(tr);
    data["target"] = target >= 0
                         ? json(s.nodes[static_cast<size_t>(target)].name)
                         : json(nullptr);
    data["origin"] = vec_json(origin);
    data["direction"] = vec_json(dir);
    data["max_bounces"] = max_bounces;
    return ok(data, "optics trace: " +
                        std::to_string(tr.interfaces.size()) +
                        " interface(s), terminated " + tr.terminated +
                        ", deviation " + std::to_string(tr.deviation_deg) +
                        " deg");
}

TransmissionResult optics_deviation_report_op(Scene& s, const json& op) {
    const std::string name = "optics_deviation_report";
    std::string err;
    const int target = resolve_target_node(s, op, err,
                                           "optics_deviation_report");
    if (target < 0) return fail(err);
    int max_bounces = 16;
    if (!optics_max_bounces(op, name, max_bounces, err)) return fail(err);
    std::vector<double> angles = {0, 15, 30, 45, 60};
    if (op.contains("angles")) {
        if (!op["angles"].is_array() || op["angles"].empty() ||
            op["angles"].size() > 32)
            return fail(name + ": angles must be a list of 1..32 numbers");
        angles.clear();
        for (const json& a : op["angles"]) {
            if (!a.is_number() || a.get<double>() < 0.0 ||
                a.get<double>() >= 90.0)
                return fail(name +
                            ": angles must be incidence degrees in [0, 90)");
            angles.push_back(a.get<double>());
        }
    }
    Vec3 axis{0, 0, 1};
    if (optics_vec_param(op, "axis", name, axis, err)) {
        if (length(axis) < 1e-6f)
            return fail(name + ": axis must be non-zero");
    } else if (!err.empty()) {
        return fail(err);
    }
    axis = normalize(axis);
    Vec3 mn, mx, centre;
    node_bounds(s, target, mn, mx, centre);
    double distance = std::max(1.0, static_cast<double>(length(mx - mn))) + 2.0;
    if (op.contains("distance")) {
        if (!op["distance"].is_number() ||
            !(op["distance"].get<double>() > 0.0))
            return fail(name + ": distance must be > 0");
        distance = op["distance"].get<double>();
    }
    Vec3 u, v;
    optics_basis(axis, u, v);  // sweep plane is (axis, u); v unused
    (void)v;
    OpticsWorld world(s);
    const std::string target_name = s.nodes[static_cast<size_t>(target)].name;
    json rows = json::array();
    double max_dev_err = -1.0, max_shift_err = -1.0;
    for (double deg : angles) {
        const double rad = deg * kPi / 180.0;
        const Vec3 dir = normalize(u * static_cast<float>(std::sin(rad)) -
                                   axis * static_cast<float>(std::cos(rad)));
        const Vec3 origin = centre - dir * static_cast<float>(distance);
        const OpticsTrace tr = trace_optics(world, origin, dir, max_bounces);
        json row = {{"incidence_deg", deg},
                    {"measured_incidence_deg",
                     tr.interfaces.empty()
                         ? json(nullptr)
                         : json(tr.interfaces.front().incidence_deg)},
                    {"deviation_deg", tr.deviation_deg},
                    {"lateral_shift", tr.lateral_shift},
                    {"transmitted_fraction",
                     tr.terminated == "escaped_to_background"
                         ? luminance(tr.throughput_colour)
                         : 0.0},
                    {"tir", tr.tir_events > 0},
                    {"interface_count",
                     static_cast<int>(tr.interfaces.size())},
                    {"terminated", tr.terminated}};
        // Analytic parallel-slab comparison, only where it applies:
        // exactly two refract interfaces on the target with
        // antiparallel outward normals and an escaped ray. Analytic
        // deviation is 0; shift = measured_path * sin(i - r) with r
        // from Snell at the measured entry incidence.
        bool slab = tr.terminated == "escaped_to_background" &&
                    tr.interfaces.size() == 2 &&
                    tr.interfaces[0].event == "refract" &&
                    tr.interfaces[1].event == "refract" &&
                    tr.interfaces[0].node == target_name &&
                    tr.interfaces[1].node == target_name &&
                    dot(tr.interfaces[0].outward,
                        tr.interfaces[1].outward) < -0.999f;
        if (slab) {
            double path = -1.0;
            for (const OpticsSegment& seg : tr.segments)
                if (seg.medium == target_name && seg.path >= 0.0) {
                    path = seg.path;
                    break;
                }
            const double i_rad =
                tr.interfaces[0].incidence_deg * kPi / 180.0;
            const double sin_r = std::sin(i_rad) *
                                 tr.interfaces[0].ior_from /
                                 tr.interfaces[0].ior_to;
            if (path >= 0.0 && sin_r < 1.0) {
                const double r_rad = std::asin(sin_r);
                const double analytic_shift =
                    path * std::sin(i_rad - r_rad);
                row["analytic_model"] = "parallel_face_slab";
                row["analytic_deviation_deg"] = 0.0;
                row["analytic_lateral_shift"] = analytic_shift;
                row["deviation_error_deg"] = std::abs(tr.deviation_deg);
                row["lateral_shift_error"] =
                    std::abs(tr.lateral_shift - analytic_shift);
                max_dev_err = std::max(max_dev_err, std::abs(tr.deviation_deg));
                max_shift_err = std::max(
                    max_shift_err, std::abs(tr.lateral_shift - analytic_shift));
            } else {
                slab = false;
            }
        }
        if (!slab) {
            row["analytic_model"] = nullptr;
            row["analytic_deviation_deg"] = nullptr;
            row["analytic_lateral_shift"] = nullptr;
            row["deviation_error_deg"] = nullptr;
            row["lateral_shift_error"] = nullptr;
        }
        rows.push_back(row);
    }
    return ok({{"target", target_name},
               {"axis", vec_json(axis)},
               {"distance", distance},
               {"centre", vec_json(centre)},
               {"by_angle", rows},
               {"max_abs_deviation_error_deg",
                max_dev_err < 0.0 ? json(nullptr) : json(max_dev_err)},
               {"max_abs_lateral_shift_error",
                max_shift_err < 0.0 ? json(nullptr) : json(max_shift_err)},
               {"model", std::string(kOpticsModel) +
                             "; incidence is declared from axis, rays "
                             "aimed at target centre; analytic slab "
                             "comparison only for two antiparallel "
                             "refract interfaces on the target"}},
              "optics deviation sweep over " +
                  std::to_string(angles.size()) + " angle(s) on " +
                  target_name);
}

TransmissionResult optics_focus_report_op(Scene& s, const json& op) {
    const std::string name = "optics_focus_report";
    std::string err;
    const int target = resolve_target_node(s, op, err, "optics_focus_report");
    if (target < 0) return fail(err);
    int max_bounces = 16;
    if (!optics_max_bounces(op, name, max_bounces, err)) return fail(err);
    int count = 9;
    if (op.contains("count")) {
        if (!op["count"].is_number() ||
            op["count"].get<double>() !=
                std::floor(op["count"].get<double>()) ||
            op["count"].get<double>() < 2 || op["count"].get<double>() > 33)
            return fail(name + ": count must be an integer 2..33 (grid "
                               "rays per side)");
        count = static_cast<int>(op["count"].get<double>());
    }
    double aperture = 0.8;
    if (op.contains("aperture_fraction")) {
        if (!op["aperture_fraction"].is_number() ||
            !(op["aperture_fraction"].get<double>() > 0.0) ||
            op["aperture_fraction"].get<double>() > 1.0)
            return fail(name + ": aperture_fraction must be in (0, 1]");
        aperture = op["aperture_fraction"].get<double>();
    }
    Vec3 dir{0, 0, -1};
    if (optics_vec_param(op, "direction", name, dir, err)) {
        if (length(dir) < 1e-6f)
            return fail(name + ": direction must be non-zero");
    } else if (!err.empty()) {
        return fail(err);
    }
    dir = normalize(dir);
    Vec3 mn, mx, centre;
    node_bounds(s, target, mn, mx, centre);
    Vec3 u, v;
    optics_basis(dir, u, v);
    // Bundle extents: target bounds projected on the bundle basis.
    double hu = 0.0, hv = 0.0;
    for (int i = 0; i < 8; ++i) {
        const Vec3 corner{(i & 1) ? mx.x : mn.x, (i & 2) ? mx.y : mn.y,
                          (i & 4) ? mx.z : mn.z};
        const Vec3 rel = corner - centre;
        hu = std::max(hu, static_cast<double>(std::abs(dot(rel, u))));
        hv = std::max(hv, static_cast<double>(std::abs(dot(rel, v))));
    }
    const double back =
        std::max(0.5, static_cast<double>(length(mx - mn))) + 1.0;
    const std::string target_name = s.nodes[static_cast<size_t>(target)].name;
    OpticsWorld world(s);
    struct ExitRay {
        Vec3 point;
        Vec3 dir;
        double entry_radius;
    };
    std::vector<ExitRay> exits;
    int entered = 0, missed = 0, tir_rays = 0, opaque_stopped = 0,
        trapped = 0;
    for (int iy = 0; iy < count; ++iy)
        for (int ix = 0; ix < count; ++ix) {
            const double fx = count == 1 ? 0.0
                                         : 2.0 * ix / (count - 1) - 1.0;
            const double fy = count == 1 ? 0.0
                                         : 2.0 * iy / (count - 1) - 1.0;
            const Vec3 offset = u * static_cast<float>(fx * hu * aperture) +
                                v * static_cast<float>(fy * hv * aperture);
            const Vec3 origin = centre + offset -
                                dir * static_cast<float>(back);
            const OpticsTrace tr =
                trace_optics(world, origin, dir, max_bounces);
            bool hit_target = false;
            for (const OpticsInterface& f : tr.interfaces)
                if (f.node == target_name) hit_target = true;
            if (!hit_target) {
                ++missed;
                continue;
            }
            ++entered;
            if (tr.tir_events > 0) ++tir_rays;
            if (tr.terminated == "opaque_stop") ++opaque_stopped;
            else if (tr.terminated == "max_bounces") ++trapped;
            else
                exits.push_back(
                    {tr.exit_point, tr.exit_dir, length(offset)});
        }
    if (entered == 0)
        return fail(name + ": no bundle ray entered '" + target_name + "'");
    // Least-squares focal point: minimize sum |(I - d d^T)(x - p)|^2
    // over exit rays. Parallel exit rays make the system singular —
    // named, not faked with a far-away point.
    json focal_point = nullptr;
    std::string focal_status = "insufficient_exit_rays";
    double focal_rms = -1.0, entry_rms = -1.0, concentration = -1.0;
    double focal_distance = 0.0;
    bool have_focal = false;
    Vec3 focal{0, 0, 0};
    if (exits.size() >= 3) {
        double a[3][3] = {};
        double b[3] = {};
        for (const ExitRay& r : exits) {
            const double d[3] = {r.dir.x, r.dir.y, r.dir.z};
            const double p[3] = {r.point.x, r.point.y, r.point.z};
            for (int i = 0; i < 3; ++i)
                for (int j = 0; j < 3; ++j) {
                    const double m = (i == j ? 1.0 : 0.0) - d[i] * d[j];
                    a[i][j] += m;
                    b[i] += m * p[j];
                }
        }
        // Gaussian elimination with partial pivoting.
        double aug[3][4];
        for (int i = 0; i < 3; ++i) {
            for (int j = 0; j < 3; ++j) aug[i][j] = a[i][j];
            aug[i][3] = b[i];
        }
        const double scale =
            std::max({std::abs(a[0][0]), std::abs(a[1][1]),
                      std::abs(a[2][2]), 1e-12});
        bool singular = false;
        for (int col = 0; col < 3 && !singular; ++col) {
            int piv = col;
            for (int r = col + 1; r < 3; ++r)
                if (std::abs(aug[r][col]) > std::abs(aug[piv][col]))
                    piv = r;
            if (std::abs(aug[piv][col]) < 1e-9 * scale) {
                singular = true;
                break;
            }
            if (piv != col)
                for (int j = 0; j < 4; ++j)
                    std::swap(aug[piv][j], aug[col][j]);
            for (int r = col + 1; r < 3; ++r) {
                const double f = aug[r][col] / aug[col][col];
                for (int j = col; j < 4; ++j) aug[r][j] -= f * aug[col][j];
            }
        }
        if (singular) {
            focal_status = "parallel_exit_rays";
        } else {
            double x[3] = {};
            for (int i = 2; i >= 0; --i) {
                double sum = aug[i][3];
                for (int j = i + 1; j < 3; ++j) sum -= aug[i][j] * x[j];
                x[i] = sum / aug[i][i];
            }
            focal = {static_cast<float>(x[0]), static_cast<float>(x[1]),
                     static_cast<float>(x[2])};
            have_focal = true;
            focal_status = "least_squares";
            focal_point = vec_json(focal);
            focal_distance = dot(focal - centre, dir);
        }
    }
    if (have_focal) {
        // Spread on the focal plane (through the focal point,
        // perpendicular to the mean exit direction) vs the entry
        // bundle spread of the same rays.
        Vec3 mean_dir{0, 0, 0};
        for (const ExitRay& r : exits) mean_dir += r.dir;
        mean_dir = normalize(mean_dir);
        std::vector<Vec3> plane_pts;
        double entry_sq = 0.0;
        for (const ExitRay& r : exits) {
            const double denom = dot(r.dir, mean_dir);
            if (std::abs(denom) < 1e-6) continue;
            const double t = dot(focal - r.point, mean_dir) / denom;
            plane_pts.push_back(r.point + r.dir * static_cast<float>(t));
            entry_sq += r.entry_radius * r.entry_radius;
        }
        if (!plane_pts.empty()) {
            Vec3 centroid{0, 0, 0};
            for (const Vec3& p : plane_pts) centroid += p;
            centroid = centroid * (1.0f / plane_pts.size());
            double sq = 0.0;
            for (const Vec3& p : plane_pts) sq += length(p - centroid) *
                                                  length(p - centroid);
            focal_rms = std::sqrt(sq / plane_pts.size());
            entry_rms = std::sqrt(entry_sq / plane_pts.size());
            const double ratio = entry_rms / std::max(focal_rms, 1e-6);
            concentration = ratio * ratio;
        }
    }
    return ok({{"target", target_name},
               {"direction", vec_json(dir)},
               {"count_per_side", count},
               {"rays_total", count * count},
               {"aperture_fraction", aperture},
               {"entered", entered},
               {"missed", missed},
               {"escaped", static_cast<int>(exits.size())},
               {"tir_rays", tir_rays},
               {"opaque_stopped", opaque_stopped},
               {"trapped_max_bounces", trapped},
               {"focal_status", focal_status},
               {"focal_point", focal_point},
               {"focal_distance_from_centre",
                have_focal ? json(focal_distance) : json(nullptr)},
               {"entry_spread_rms",
                entry_rms < 0.0 ? json(nullptr) : json(entry_rms)},
               {"focal_spread_rms",
                focal_rms < 0.0 ? json(nullptr) : json(focal_rms)},
               {"concentration_ratio",
                concentration < 0.0 ? json(nullptr) : json(concentration)},
               {"model", std::string(kOpticsModel) +
                             "; deterministic parallel grid bundle "
                             "across target bounds, least-squares "
                             "focal point of escaped exit rays, "
                             "concentration = (entry RMS / focal-plane "
                             "RMS)^2 for the same rays"}},
              "optics focus on " + target_name + ": " +
                  std::to_string(exits.size()) + "/" +
                  std::to_string(count * count) + " rays escaped, focal " +
                  focal_status);
}

}  // namespace kiln
