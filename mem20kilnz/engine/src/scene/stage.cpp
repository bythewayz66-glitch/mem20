#include "stage.hpp"

#include "detail.hpp"
#include "scene.hpp"
#include "../io/assimp_io.hpp"
#include "../io/gltf.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdint>
#include <cstdlib>
#include <map>
#include <set>
#include <utility>

namespace kiln {
namespace {

using nlohmann::json;

// Scratch files honour TMPDIR (the host /tmp can be a small tmpfs;
// a full one truncates exports and reads as a format failure).
std::string scratch_dir() {
    const char* tmp = std::getenv("TMPDIR");
    std::string dir = tmp && *tmp ? tmp : "/tmp";
    while (dir.size() > 1 && dir.back() == '/') dir.pop_back();
    return dir;
}

constexpr double kPi = 3.14159265358979323846;

StageResult fail(const std::string& msg) {
    StageResult r;
    r.ok = false;
    r.message = msg;
    return r;
}
StageResult ok_result(const std::string& msg, json data) {
    StageResult r;
    r.message = msg;
    r.data = std::move(data);
    return r;
}

std::string str_of(const json& op, const char* key, const std::string& dflt = "") {
    if (op.contains(key) && op[key].is_string()) return op[key].get<std::string>();
    return dflt;
}
double num_of(const json& op, const char* key, double dflt) {
    if (op.contains(key) && op[key].is_number()) return op[key].get<double>();
    return dflt;
}
int int_of(const json& op, const char* key, int dflt) {
    if (op.contains(key) && op[key].is_number()) return op[key].get<int>();
    return dflt;
}
bool bool_of(const json& op, const char* key, bool dflt) {
    if (op.contains(key) && op[key].is_boolean()) return op[key].get<bool>();
    return dflt;
}

// Double-precision point for measurement; scene positions are float.
struct P {
    double x = 0, y = 0, z = 0;
    P() = default;
    P(double x_, double y_, double z_) : x(x_), y(y_), z(z_) {}
    explicit P(Vec3 v) : x(v.x), y(v.y), z(v.z) {}
    P operator+(const P& o) const { return {x + o.x, y + o.y, z + o.z}; }
    P operator-(const P& o) const { return {x - o.x, y - o.y, z - o.z}; }
    P operator*(double s) const { return {x * s, y * s, z * s}; }
    double operator[](int i) const { return i == 0 ? x : (i == 1 ? y : z); }
};
double dot(const P& a, const P& b) { return a.x * b.x + a.y * b.y + a.z * b.z; }
P cross(const P& a, const P& b) {
    return {a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x};
}
double length(const P& a) { return std::sqrt(dot(a, a)); }
P norm(const P& a) {
    const double l = length(a);
    return l > 1e-300 ? a * (1.0 / l) : P{};
}
json p_json(const P& p) { return json::array({p.x, p.y, p.z}); }
double clampd(double v, double lo, double hi) { return std::max(lo, std::min(hi, v)); }

// ------------------------------------------------------------------ AABBs

struct Box {
    P lo{1e300, 1e300, 1e300};
    P hi{-1e300, -1e300, -1e300};
    bool empty = true;
    void add(const P& p) {
        lo.x = std::min(lo.x, p.x); lo.y = std::min(lo.y, p.y); lo.z = std::min(lo.z, p.z);
        hi.x = std::max(hi.x, p.x); hi.y = std::max(hi.y, p.y); hi.z = std::max(hi.z, p.z);
        empty = false;
    }
    void add(const Box& b) {
        if (b.empty) return;
        add(b.lo);
        add(b.hi);
    }
    P center() const { return (lo + hi) * 0.5; }
    P size() const { return empty ? P{} : hi - lo; }
    double diagonal() const { return length(size()); }
    double volume() const {
        P s = size();
        return std::max(0.0, s.x) * std::max(0.0, s.y) * std::max(0.0, s.z);
    }
};

struct Part {
    int node = -1;
    std::string name;
    Box box;
    double area = 0;       // world surface area
    long long tris = 0;
    long long verts = 0;
};

// World-space triangles of one mesh node, fan-triangulated.
struct Tri {
    P a, b, c;
    int node = -1;
};

std::vector<Part> mesh_parts(const Scene& scene, std::vector<Tri>* tris_out = nullptr) {
    std::vector<Part> parts;
    for (size_t i = 0; i < scene.nodes.size(); ++i) {
        const Node& n = scene.nodes[i];
        if (n.type != NodeType::Mesh || n.mesh < 0 ||
            n.mesh >= static_cast<int>(scene.meshes.size()))
            continue;
        const Mesh& m = scene.meshes[static_cast<size_t>(n.mesh)];
        const Mat4 w = scene.world_matrix(static_cast<int>(i));
        Part part;
        part.node = static_cast<int>(i);
        part.name = n.name;
        part.verts = static_cast<long long>(m.positions.size());
        std::vector<P> wp;
        wp.reserve(m.positions.size());
        for (const Vec3& v : m.positions) {
            P p(transform_point(w, v));
            wp.push_back(p);
            part.box.add(p);
        }
        for (const Face& f : m.faces) {
            if (f.v.size() < 3) continue;
            for (size_t k = 1; k + 1 < f.v.size(); ++k) {
                const uint32_t ia = f.v[0], ib = f.v[k], ic = f.v[k + 1];
                if (ia >= wp.size() || ib >= wp.size() || ic >= wp.size()) continue;
                part.area += 0.5 * length(cross(wp[ib] - wp[ia], wp[ic] - wp[ia]));
                ++part.tris;
                if (tris_out) tris_out->push_back(Tri{wp[ia], wp[ib], wp[ic], part.node});
            }
        }
        parts.push_back(std::move(part));
    }
    return parts;
}

const Part* find_part(const std::vector<Part>& parts, const std::string& name) {
    for (const Part& p : parts)
        if (p.name == name) return &p;
    return nullptr;
}

// Resolve the subject part: explicit target, else the largest by volume.
const Part* subject_part(const Scene& scene, const json& op,
                         const std::vector<Part>& parts, std::string& err) {
    const std::string target = str_of(op, "target", str_of(op, "subject"));
    if (!target.empty()) {
        const Part* p = find_part(parts, target);
        if (!p) err = "no mesh part named '" + target + "'";
        return p;
    }
    (void)scene;
    const Part* best = nullptr;
    for (const Part& p : parts)
        if (!best || p.box.volume() > best->box.volume()) best = &p;
    if (!best) err = "scene has no mesh parts";
    return best;
}

// --------------------------------------------------------------- camera

struct CamFrame {
    int node = -1;
    std::string name;
    P eye;
    P fwd{0, 0, -1};
    P right{1, 0, 0};
    P up{0, 1, 0};
    double fov_deg = 50;
    double aspect = 16.0 / 9.0;
};

bool resolve_camera(const Scene& scene, const json& op, CamFrame& cam,
                    std::string& err, const std::string& name_override = "") {
    std::string name = name_override.empty()
                           ? str_of(op, "camera")
                           : name_override;
    int idx = -1;
    if (!name.empty()) {
        idx = scene.find_node(name);
        if (idx < 0) {
            err = "no node named '" + name + "'";
            return false;
        }
        if (scene.nodes[static_cast<size_t>(idx)].type != NodeType::Camera) {
            err = "node '" + name + "' is not a camera";
            return false;
        }
    } else if (scene.active_camera >= 0 &&
               scene.active_camera < static_cast<int>(scene.nodes.size()) &&
               scene.nodes[static_cast<size_t>(scene.active_camera)].type ==
                   NodeType::Camera) {
        idx = scene.active_camera;
    } else {
        for (size_t i = 0; i < scene.nodes.size(); ++i)
            if (scene.nodes[i].type == NodeType::Camera) {
                idx = static_cast<int>(i);
                break;
            }
    }
    if (idx < 0) {
        err = "scene has no camera (create one or name it with \"camera\")";
        return false;
    }
    const Node& n = scene.nodes[static_cast<size_t>(idx)];
    cam.node = idx;
    cam.name = n.name;
    cam.eye = P(transform_point(scene.world_matrix(idx), {0, 0, 0}));
    cam.fwd = norm(P(camera_forward(n.rotation_deg)));
    const P hint = std::fabs(cam.fwd.y) > 0.999 ? P{0, 0, -1} : P{0, 1, 0};
    cam.right = norm(cross(cam.fwd, hint));
    cam.up = cross(cam.right, cam.fwd);
    const double roll = n.rotation_deg.z * kPi / 180.0;
    if (std::fabs(roll) > 1e-9) {
        const P r = cam.right * std::cos(roll) + cam.up * std::sin(roll);
        const P u = cam.up * std::cos(roll) - cam.right * std::sin(roll);
        cam.right = r;
        cam.up = u;
    }
    cam.fov_deg = clampd(num_of(op, "fov_deg", n.fov_deg), 5.0, 150.0);
    cam.aspect = clampd(num_of(op, "aspect", 16.0 / 9.0), 0.1, 10.0);
    return true;
}

// Project a world point to normalized frame coords: x,y in [0,1]
// across the frame (y up), depth along forward. False if behind.
bool project(const CamFrame& cam, const P& p, double& nx, double& ny,
             double& depth) {
    const P d = p - cam.eye;
    depth = dot(d, cam.fwd);
    if (depth <= 1e-9) return false;
    const double tan_half = std::tan(cam.fov_deg * kPi / 360.0);
    nx = 0.5 + dot(d, cam.right) / (2.0 * depth * tan_half * cam.aspect);
    ny = 0.5 + dot(d, cam.up) / (2.0 * depth * tan_half);
    return true;
}

struct FrameBox {
    bool visible = false;
    double x0 = 0, x1 = 0, y0 = 0, y1 = 0;  // normalized, may exceed [0,1]
    double cx = 0.5, cy = 0.5;
    double depth = 0;
};

FrameBox frame_box(const CamFrame& cam, const Box& box) {
    FrameBox fb;
    if (box.empty) return fb;
    bool first = true;
    for (int i = 0; i < 8; ++i) {
        const P corner{(i & 1) ? box.hi.x : box.lo.x,
                       (i & 2) ? box.hi.y : box.lo.y,
                       (i & 4) ? box.hi.z : box.lo.z};
        double nx, ny, depth;
        if (!project(cam, corner, nx, ny, depth)) continue;
        if (first) {
            fb.x0 = fb.x1 = nx;
            fb.y0 = fb.y1 = ny;
            first = false;
        } else {
            fb.x0 = std::min(fb.x0, nx); fb.x1 = std::max(fb.x1, nx);
            fb.y0 = std::min(fb.y0, ny); fb.y1 = std::max(fb.y1, ny);
        }
        fb.visible = true;
    }
    double nx, ny, depth;
    if (project(cam, box.center(), nx, ny, depth)) {
        fb.cx = nx;
        fb.cy = ny;
        fb.depth = depth;
        fb.visible = true;
    }
    return fb;
}

// Ray/triangle (Moller-Trumbore), t in (eps, max_t).
bool ray_tri(const P& o, const P& d, const Tri& t, double max_t, double& hit_t) {
    const P e1 = t.b - t.a, e2 = t.c - t.a;
    const P pv = cross(d, e2);
    const double det = dot(e1, pv);
    if (std::fabs(det) < 1e-14) return false;
    const double inv = 1.0 / det;
    const P tv = o - t.a;
    const double u = dot(tv, pv) * inv;
    if (u < -1e-9 || u > 1.0 + 1e-9) return false;
    const P qv = cross(tv, e1);
    const double v = dot(d, qv) * inv;
    if (v < -1e-9 || u + v > 1.0 + 1e-9) return false;
    hit_t = dot(e2, qv) * inv;
    return hit_t > 1e-6 && hit_t < max_t;
}

bool occluded(const std::vector<Tri>& tris, const P& from, const P& to,
              int ignore_node) {
    const P d = to - from;
    const double dist = length(d);
    if (dist < 1e-9) return false;
    const P dir = d * (1.0 / dist);
    double hit;
    for (const Tri& t : tris) {
        if (t.node == ignore_node) continue;
        if (ray_tri(from, dir, t, dist - 1e-4, hit)) return true;
    }
    return false;
}

// ---------------------------------------------------------------- lights

struct LightInfo {
    int node = -1;
    std::string name;
    LightType type = LightType::Sun;
    P pos;
    P to;        // direction TO the light (Sun/Point semantics)
    P travel;    // direction light travels (Spot cone axis)
    double intensity = 1;
    double range = 0;
    double angle_deg = 60;
    Vec3 color{1, 1, 1};
};

std::vector<LightInfo> scene_lights(const Scene& scene) {
    std::vector<LightInfo> out;
    for (size_t i = 0; i < scene.nodes.size(); ++i) {
        const Node& n = scene.nodes[i];
        if (n.type != NodeType::Light) continue;
        const Mat4 w = scene.world_matrix(static_cast<int>(i));
        LightInfo li;
        li.node = static_cast<int>(i);
        li.name = n.name;
        li.type = n.light;
        li.pos = P(transform_point(w, {0, 0, 0}));
        li.travel = norm(P(transform_dir(w, {0, 0, -1})));
        li.to = li.travel * -1.0;
        li.intensity = n.light_intensity;
        li.range = n.light_range;
        li.angle_deg = n.light_angle_deg;
        li.color = n.light_color;
        out.push_back(li);
    }
    return out;
}

// Irradiance at a surface sample from one light, no shadowing.
// Model stated in results: Sun = intensity * max(0, n.to); Point/Spot
// add inverse-square falloff (range>0 cuts off), Spot adds cone.
double light_irradiance(const LightInfo& li, const P& p, const P& n) {
    if (li.type == LightType::Sun)
        return li.intensity * std::max(0.0, dot(n, li.to));
    const P d = li.pos - p;
    const double dist = length(d);
    if (dist < 1e-9) return 0;
    if (li.range > 0 && dist > li.range) return 0;
    const P dir = d * (1.0 / dist);
    double v = li.intensity * std::max(0.0, dot(n, dir)) / (dist * dist);
    if (li.type == LightType::Spot) {
        const double cosang = dot(dir * -1.0, li.travel);
        const double cos_outer = std::cos(li.angle_deg * 0.5 * kPi / 180.0);
        if (cosang < cos_outer) return 0;
        const double cos_inner = std::cos(li.angle_deg * 0.375 * kPi / 180.0);
        v *= clampd((cosang - cos_outer) / std::max(1e-9, cos_inner - cos_outer),
                    0.0, 1.0);
    }
    return v;
}

struct Sample {
    P p;
    P n;
    int node = -1;
    double area = 0;
};

// Deterministic area-weighted surface samples: triangle centroids,
// stride-sampled down to `cap` keeping the largest triangles first
// when over cap (stated in results).
std::vector<Sample> surface_samples(const std::vector<Tri>& tris, int cap) {
    std::vector<Sample> all;
    all.reserve(tris.size());
    for (const Tri& t : tris) {
        const P cr = cross(t.b - t.a, t.c - t.a);
        const double a2 = length(cr);
        if (a2 < 1e-14) continue;
        Sample s;
        s.p = (t.a + t.b + t.c) * (1.0 / 3.0);
        s.n = cr * (1.0 / a2);
        s.node = t.node;
        s.area = 0.5 * a2;
        all.push_back(s);
    }
    if (static_cast<int>(all.size()) <= cap) return all;
    std::sort(all.begin(), all.end(),
              [](const Sample& a, const Sample& b) { return a.area > b.area; });
    all.resize(static_cast<size_t>(cap));
    return all;
}

struct LightingStats {
    int lights = 0;
    int samples = 0;
    double coverage = 0;      // area fraction with irradiance > threshold
    double mean = 0;          // area-weighted mean irradiance
    double p10 = 0, p50 = 0, p90 = 0;
    double contrast = 0;      // (p90-p10)/(p90+p10)
    double shadow_fraction = 0;  // lit-but-occluded area fraction (sampled)
    double score = 0;         // 0..1 composite, formula stated
};

LightingStats measure_lighting(const Scene& scene, const json& op,
                               bool with_shadow) {
    LightingStats st;
    const auto lights = scene_lights(scene);
    st.lights = static_cast<int>(lights.size());
    std::vector<Tri> tris;
    mesh_parts(scene, &tris);
    const int cap = static_cast<int>(clampd(int_of(op, "samples", 4000), 16, 20000));
    const auto samples = surface_samples(tris, cap);
    st.samples = static_cast<int>(samples.size());
    if (samples.empty()) return st;
    const double threshold = num_of(op, "lit_threshold", 0.05);
    std::vector<std::pair<double, double>> vals;  // irradiance, area
    double total_area = 0, lit_area = 0, weighted = 0;
    double shadow_area = 0, shadow_checked = 0;
    const int shadow_cap = 512;
    int shadow_done = 0;
    for (const Sample& s : samples) {
        double irr = 0;
        for (const LightInfo& li : lights) irr += light_irradiance(li, s.p, s.n);
        vals.push_back({irr, s.area});
        total_area += s.area;
        weighted += irr * s.area;
        if (irr > threshold) lit_area += s.area;
        if (with_shadow && shadow_done < shadow_cap && irr > threshold) {
            ++shadow_done;
            shadow_checked += s.area;
            // Occluded from its strongest contributing light?
            const LightInfo* best = nullptr;
            double best_v = 0;
            for (const LightInfo& li : lights) {
                const double v = light_irradiance(li, s.p, s.n);
                if (v > best_v) { best_v = v; best = &li; }
            }
            if (best) {
                const P origin = s.p + s.n * 1e-4;
                bool occ;
                if (best->type == LightType::Sun) {
                    occ = occluded(tris, origin, origin + best->to * 1e4, s.node);
                } else {
                    occ = occluded(tris, origin, best->pos, s.node);
                }
                if (occ) shadow_area += s.area;
            }
        }
    }
    if (total_area <= 0) return st;
    st.coverage = lit_area / total_area;
    st.mean = weighted / total_area;
    std::sort(vals.begin(), vals.end());
    auto pct = [&](double q) {
        double acc = 0;
        for (const auto& v : vals) {
            acc += v.second;
            if (acc >= q * total_area) return v.first;
        }
        return vals.back().first;
    };
    st.p10 = pct(0.10);
    st.p50 = pct(0.50);
    st.p90 = pct(0.90);
    st.contrast = (st.p90 + st.p10) > 1e-12
                      ? (st.p90 - st.p10) / (st.p90 + st.p10)
                      : 0;
    st.shadow_fraction = shadow_checked > 0 ? shadow_area / shadow_checked : 0;
    // Score: coverage dominates; contrast in a healthy band helps;
    // mean irradiance saturates. Formula stated in every result.
    const double mean_term = st.mean / (st.mean + 0.5);
    const double contrast_term = 1.0 - std::fabs(st.contrast - 0.55);
    st.score = clampd(0.55 * st.coverage + 0.25 * mean_term +
                          0.20 * clampd(contrast_term, 0.0, 1.0),
                      0.0, 1.0);
    if (st.lights == 0) st.score = 0;
    return st;
}

json lighting_json(const LightingStats& st) {
    return json{{"lights", st.lights},
                {"samples", st.samples},
                {"coverage", st.coverage},
                {"mean_irradiance", st.mean},
                {"p10", st.p10},
                {"p50", st.p50},
                {"p90", st.p90},
                {"contrast", st.contrast},
                {"shadow_fraction", st.shadow_fraction},
                {"score", st.score},
                {"model", "area-weighted triangle-centroid samples; Sun "
                          "intensity*max(0,n.to), Point/Spot inverse-square "
                          "(range cutoff), Spot cone; no shadow term in "
                          "irradiance, shadow_fraction sampled separately; "
                          "score=0.55*coverage+0.25*mean/(mean+0.5)+"
                          "0.20*(1-|contrast-0.55|)"}};
}

// ------------------------------------------------------- interop diff

struct SceneSummary {
    long long mesh_nodes = 0, tris = 0, verts = 0;
    long long bones = 0, lights = 0, cameras = 0;
    long long clips = 0, tracks = 0, keys = 0;
    long long materials = 0, textures = 0;
    long long detail_fields = 0, solids = 0, curves = 0, surfaces = 0;
    long long drivers = 0, constraints = 0, shaders = 0, graphs = 0;
    long long skinned_meshes = 0, shape_keys = 0, uv_meshes = 0;
    Box box;
    std::map<std::string, json> parts;      // by node name
    std::vector<json> mats;  // each with "name"; duplicates kept
    std::set<std::string> bone_names;
    std::set<std::string> clip_names;
};

SceneSummary summarize(const Scene& scene) {
    SceneSummary s;
    const auto parts = mesh_parts(scene);
    s.mesh_nodes = static_cast<long long>(parts.size());
    for (const Part& p : parts) {
        s.tris += p.tris;
        s.verts += p.verts;
        s.box.add(p.box);
        const Node& n = scene.nodes[static_cast<size_t>(p.node)];
        const Mesh& m = scene.meshes[static_cast<size_t>(n.mesh)];
        if (!m.skin.empty()) ++s.skinned_meshes;
        if (m.has_uv) ++s.uv_meshes;
        s.shape_keys += static_cast<long long>(m.shapes.size());
        s.parts[p.name] = json{{"tris", p.tris},
                               {"verts", p.verts},
                               {"area", p.area},
                               {"diag", p.box.diagonal()},
                               {"center", p_json(p.box.center())},
                               {"has_uv", m.has_uv},
                               {"skinned", !m.skin.empty()},
                               {"shapes", static_cast<long long>(m.shapes.size())}};
    }
    for (const Node& n : scene.nodes) {
        if (n.type == NodeType::Bone) { ++s.bones; s.bone_names.insert(n.name); }
        if (n.type == NodeType::Light) ++s.lights;
        if (n.type == NodeType::Camera) ++s.cameras;
    }
    s.clips = static_cast<long long>(scene.clips.size());
    for (const Clip& c : scene.clips) {
        s.clip_names.insert(c.name);
        s.tracks += static_cast<long long>(c.tracks.size());
        for (const Track& t : c.tracks)
            s.keys += static_cast<long long>(t.keys.size());
    }
    s.materials = static_cast<long long>(scene.materials.size());
    for (const Material& m : scene.materials) {
        // Normalize albedo to sRGB so a linear-recorded import compares
        // against the sRGB-authored original, not against raw numbers.
        const Vec3 alb = m.albedo_space == ColorSpace::Linear
                             ? linear_to_srgb(m.albedo)
                             : m.albedo;
        s.mats.push_back(json{
            {"name", m.name},
            {"albedo", json::array({alb.x, alb.y, alb.z})},
            {"roughness", m.roughness},
            {"metallic", m.metallic},
            {"emission", m.emission},
            {"opacity", m.opacity},
            {"transmission", m.transmission},
            {"thickness", m.thickness},
            {"ior", m.ior},
            {"attenuation_distance", m.attenuation_distance},
            {"double_sided", m.double_sided},
            {"tex_base_color", m.tex_base_color >= 0}});
    }
    s.textures = static_cast<long long>(scene.textures.size());
    s.detail_fields = static_cast<long long>(scene.detail_fields.size());
    s.solids = static_cast<long long>(scene.solids.size());
    s.curves = static_cast<long long>(scene.curves.size());
    s.surfaces = static_cast<long long>(scene.surfaces.size());
    s.drivers = static_cast<long long>(scene.drivers.size());
    s.constraints = static_cast<long long>(scene.constraints.size());
    s.shaders = static_cast<long long>(scene.shaders.size());
    s.graphs = static_cast<long long>(scene.graphs.size());
    return s;
}

// Fields a format structurally cannot carry: loss there is NAMED
// (expected, reason stated), anything else that changes is UNNAMED.
std::set<std::string> format_cannot_carry(const std::string& fmt) {
    std::set<std::string> base = {"cameras", "detail_fields", "solids", "curves",
                                  "surfaces", "drivers", "constraints",
                                  "shaders", "graphs"};
    if (fmt == "fbx") {
        base.insert({"transmission", "thickness", "ior",
                     "attenuation_distance", "metallic", "emission",
                     "double_sided"});
    } else if (fmt == "obj") {
        base.insert({"transmission", "thickness", "ior",
                     "attenuation_distance", "metallic", "roughness",
                     "emission", "opacity", "double_sided", "bones",
                     "clips", "tracks", "keys", "lights", "cameras",
                     "skinned_meshes", "shape_keys", "materials",
                     "scene_diagonal", "part_center"});
    }
    return base;
}

struct Roundtrip {
    bool ok = false;
    std::string error;
    json data = json::object();
};

Roundtrip run_roundtrip(const Scene& scene, const std::string& fmt,
                        double tol) {
    Roundtrip rt;
    const std::string ext = fmt == "glb" ? ".glb" : (fmt == "fbx" ? ".fbx" : ".obj");
    const std::string path =
        scratch_dir() + "/kilnz-roundtrip-" +
        std::to_string(reinterpret_cast<uintptr_t>(&scene) % 100000) + ext;
    std::string err;
    json exporter_notes = json::array();
    bool wrote = false;
    if (fmt == "glb") {
        wrote = export_gltf(scene, path, err);
    } else if (fmt == "fbx") {
        FbxExportStats stats;
        wrote = export_fbx(scene, path, stats, err);
        for (const std::string& d : stats.dropped) exporter_notes.push_back(d);
        if (!stats.notice.empty()) exporter_notes.push_back(stats.notice);
    } else {
        wrote = export_obj(scene, path, err);
    }
    if (!wrote) {
        rt.error = "export " + fmt + " failed: " + err;
        return rt;
    }
    Scene back;
    json importer_notes = json::array();
    if (fmt == "glb") {
        GltfImportStats stats = import_gltf(back, path, err);
        for (const std::string& d : stats.dropped_attributes)
            importer_notes.push_back(d);
        for (const std::string& d : stats.unsupported_extensions)
            importer_notes.push_back(d);
        if (!err.empty() && stats.nodes == 0) {
            rt.error = "import glb failed: " + err;
            std::remove(path.c_str());
            return rt;
        }
    } else if (fmt == "fbx") {
        FbxImportStats stats = import_fbx(back, path, err);
        for (const std::string& d : stats.dropped_attributes)
            importer_notes.push_back(d);
        if (!stats.notice.empty()) importer_notes.push_back(stats.notice);
        if (!err.empty() && back.nodes.empty()) {
            rt.error = "import fbx failed: " + err;
            std::remove(path.c_str());
            return rt;
        }
    } else {
        ObjImportNotes notes;
        if (!import_obj(back, path, err, notes)) {
            rt.error = "import obj failed: " + err;
            std::remove(path.c_str());
            return rt;
        }
        importer_notes.push_back(
            std::string("obj had_uvs=") + (notes.had_uvs ? "true" : "false") +
            " had_normals=" + (notes.had_normals ? "true" : "false"));
    }
    std::remove(path.c_str());
    // OBJ writes an .mtl sidecar; remove it too.
    if (fmt == "obj") {
        std::string mtl = path.substr(0, path.size() - 4) + ".mtl";
        std::remove(mtl.c_str());
    }

    const SceneSummary a = summarize(scene);
    const SceneSummary b = summarize(back);
    const auto cannot = format_cannot_carry(fmt);
    json losses = json::array();
    long long named = 0, unnamed = 0;
    auto add_loss = [&](const std::string& field, const json& before,
                        const json& after, const std::string& reason) {
        const bool is_named = cannot.count(field) > 0 || !reason.empty();
        losses.push_back(json{{"field", field},
                              {"before", before},
                              {"after", after},
                              {"kind", is_named ? "named_loss" : "unnamed_loss"},
                              {"reason", reason.empty()
                                             ? (field == "cameras"
                                                    ? "kilnz exporters skip cameras (view aids, not geometry)"
                                                    : is_named ? fmt + " cannot carry " + field
                                                         : "changed beyond tolerance")
                                             : reason}});
        if (is_named) ++named; else ++unnamed;
    };
    auto cmp_count = [&](const char* field, long long va, long long vb) {
        if (va != vb) add_loss(field, va, vb, "");
    };
    cmp_count("mesh_nodes", a.mesh_nodes, b.mesh_nodes);
    cmp_count("tris", a.tris, b.tris);
    // Vertex count legitimately changes when a format splits vertices
    // at UV/normal seams; named, with the reason stated.
    if (a.verts != b.verts)
        add_loss("verts", a.verts, b.verts,
                 "vertex splitting at UV/normal seams in " + fmt);
    cmp_count("bones", a.bones, b.bones);
    cmp_count("lights", a.lights, b.lights);
    cmp_count("cameras", a.cameras, b.cameras);
    cmp_count("clips", a.clips, b.clips);
    cmp_count("tracks", a.tracks, b.tracks);
    cmp_count("keys", a.keys, b.keys);
    if (a.materials != b.materials)
        add_loss("materials", a.materials, b.materials,
                 fmt == "obj" ? "obj MTL keys materials by name; "
                                "duplicate names collapse to one entry"
                              : "");
    cmp_count("textures", a.textures, b.textures);
    cmp_count("detail_fields", a.detail_fields, b.detail_fields);
    cmp_count("solids", a.solids, b.solids);
    cmp_count("curves", a.curves, b.curves);
    cmp_count("surfaces", a.surfaces, b.surfaces);
    cmp_count("drivers", a.drivers, b.drivers);
    cmp_count("constraints", a.constraints, b.constraints);
    cmp_count("shaders", a.shaders, b.shaders);
    cmp_count("graphs", a.graphs, b.graphs);
    cmp_count("skinned_meshes", a.skinned_meshes, b.skinned_meshes);
    cmp_count("shape_keys", a.shape_keys, b.shape_keys);
    cmp_count("uv_meshes", a.uv_meshes, b.uv_meshes);
    const double diag_a = a.box.diagonal(), diag_b = b.box.diagonal();
    if (diag_a > 0 && std::fabs(diag_a - diag_b) / diag_a > tol)
        add_loss("scene_diagonal", diag_a, diag_b,
                 fmt == "obj" ? "obj export writes local vertices; node "
                                "transforms are not baked" : "");
    // Per-part geometry, matched by name first, then by geometry
    // signature (tris + area + diagonal) — FBX import names mesh
    // nodes by mesh name, so a rename is a named loss, not a vanished
    // part.
    std::set<std::string> part_used;
    for (const auto& kv : a.parts) {
        auto it = b.parts.find(kv.first);
        std::string matched = kv.first;
        if (it == b.parts.end() || part_used.count(kv.first)) {
            it = b.parts.end();
            double best = 1e300;
            for (auto jt = b.parts.begin(); jt != b.parts.end(); ++jt) {
                if (part_used.count(jt->first)) continue;
                if (jt->second["tris"] != kv.second["tris"]) continue;
                const double d =
                    std::fabs(jt->second["area"].get<double>() -
                              kv.second["area"].get<double>()) +
                    std::fabs(jt->second["diag"].get<double>() -
                              kv.second["diag"].get<double>());
                if (d < best) { best = d; it = jt; matched = jt->first; }
            }
            if (it != b.parts.end())
                add_loss("part_renamed:" + kv.first, kv.first, matched,
                         fmt + " import renamed the part (geometry "
                         "signature matched)");
        }
        if (it == b.parts.end()) {
            add_loss("part:" + kv.first, kv.second, nullptr, "");
            continue;
        }
        part_used.insert(matched);
        const double area_a = kv.second["area"].get<double>();
        const double area_b = it->second["area"].get<double>();
        if (area_a > 0 && std::fabs(area_a - area_b) / area_a > tol)
            add_loss("part_area:" + kv.first, area_a, area_b, "");
        if (kv.second["tris"] != it->second["tris"])
            add_loss("part_tris:" + kv.first, kv.second["tris"],
                     it->second["tris"], "");
        double center_d = 0;
        for (int c = 0; c < 3; ++c) {
            const double d = kv.second["center"][c].get<double>() -
                             it->second["center"][c].get<double>();
            center_d += d * d;
        }
        center_d = std::sqrt(center_d);
        const double diag = kv.second["diag"].get<double>();
        if (diag > 0 && center_d / diag > tol)
            add_loss("part_center", kv.second["center"],
                     it->second["center"],
                     fmt == "obj" ? "obj export writes local vertices; "
                                    "node transforms are not baked"
                                  : "");
    }
    // Per-material fields, matched by name.
    static const char* kMatFields[] = {"roughness", "metallic", "emission",
                                       "opacity",   "transmission",
                                       "thickness", "ior",
                                       "attenuation_distance"};
    // Materials matched as a multiset by name (duplicate names are
    // common: every create() material is "Material"), closest first.
    std::vector<bool> mat_used(b.mats.size(), false);
    for (const json& ma : a.mats) {
        const std::string mname = ma["name"].get<std::string>();
        int best = -1;
        double best_dist = 1e300;
        for (size_t i = 0; i < b.mats.size(); ++i) {
            if (mat_used[i] || b.mats[i]["name"].get<std::string>() != mname)
                continue;
            double d = 0;
            for (const char* f : kMatFields)
                d += std::fabs(ma[f].get<double>() -
                               b.mats[i][f].get<double>());
            for (int c = 0; c < 3; ++c)
                d += std::fabs(ma["albedo"][c].get<double>() -
                               b.mats[i]["albedo"][c].get<double>());
            if (d < best_dist) { best_dist = d; best = static_cast<int>(i); }
        }
        if (best < 0) {
            add_loss("material:" + mname, ma, nullptr,
                     fmt == "obj" ? "obj MTL keys materials by name; "
                                    "duplicate names collapse to one entry"
                                  : "");
            continue;
        }
        mat_used[static_cast<size_t>(best)] = true;
        const json& mb = b.mats[static_cast<size_t>(best)];
        for (const char* f : kMatFields) {
            const double va = ma[f].get<double>();
            const double vb = mb[f].get<double>();
            if (std::fabs(va - vb) > std::max(tol, 1e-4))
                add_loss(f, va, vb, "");
        }
        double alb = 0;
        for (int i = 0; i < 3; ++i)
            alb = std::max(alb, std::fabs(ma["albedo"][i].get<double>() -
                                          mb["albedo"][i].get<double>()));
        if (alb > 0.02)
            add_loss("albedo:" + mname, ma["albedo"], mb["albedo"], "");
        if (ma["double_sided"] != mb["double_sided"])
            add_loss("double_sided", ma["double_sided"],
                     mb["double_sided"], "");
    }
    rt.ok = true;
    rt.data = json{{"format", fmt},
                   {"tolerance", tol},
                   {"losses", losses},
                   {"named_losses", named},
                   {"unnamed_losses", unnamed},
                   {"zero_unnamed_loss", unnamed == 0},
                   {"before", json{{"mesh_nodes", a.mesh_nodes},
                                   {"tris", a.tris},
                                   {"bones", a.bones},
                                   {"clips", a.clips},
                                   {"materials", a.materials},
                                   {"detail_fields", a.detail_fields}}},
                   {"after", json{{"mesh_nodes", b.mesh_nodes},
                                  {"tris", b.tris},
                                  {"bones", b.bones},
                                  {"clips", b.clips},
                                  {"materials", b.materials},
                                  {"detail_fields", b.detail_fields}}},
                   {"exporter_notes", exporter_notes},
                   {"importer_notes", importer_notes},
                   {"model", "export live scene to temp file, re-import "
                             "into fresh Scene via real importer, semantic "
                             "diff; format-cannot-carry fields are named "
                             "losses, anything else changed beyond "
                             "tolerance is unnamed"}};
    return rt;
}

bool valid_format(const std::string& fmt) {
    return fmt == "glb" || fmt == "gltf" || fmt == "fbx" || fmt == "obj";
}
std::string norm_format(std::string fmt) {
    if (fmt == "gltf") return "glb";
    return fmt;
}

}  // namespace

StageResult interop_roundtrip_op(const Scene& scene, const nlohmann::json& op) {
    const std::string fmt = norm_format(str_of(op, "format", "glb"));
    if (!valid_format(fmt))
        return fail("unknown format '" + fmt + "' (known: glb, fbx, obj)");
    const double tol = num_of(op, "tolerance", 0.01);
    if (tol < 0 || tol > 1) return fail("tolerance out of range [0,1]");
    Roundtrip rt = run_roundtrip(scene, fmt, tol);
    if (!rt.ok) return fail(rt.error);
    return ok_result("roundtrip " + fmt + ": " +
                         std::to_string(rt.data["named_losses"].get<long long>()) +
                         " named, " +
                         std::to_string(rt.data["unnamed_losses"].get<long long>()) +
                         " unnamed losses",
                     rt.data);
}

StageResult interop_loss_report_op(const Scene& scene, const nlohmann::json& op) {
    const double tol = num_of(op, "tolerance", 0.01);
    if (tol < 0 || tol > 1) return fail("tolerance out of range [0,1]");
    json formats = json::object();
    std::string best;
    long long best_unnamed = -1, best_named = -1;
    for (const char* fmt : {"glb", "fbx", "obj"}) {
        Roundtrip rt = run_roundtrip(scene, fmt, tol);
        if (!rt.ok) {
            formats[fmt] = json{{"error", rt.error}};
            continue;
        }
        formats[fmt] = rt.data;
        const long long un = rt.data["unnamed_losses"].get<long long>();
        const long long nm = rt.data["named_losses"].get<long long>();
        if (best_unnamed < 0 || un < best_unnamed ||
            (un == best_unnamed && nm < best_named)) {
            best = fmt;
            best_unnamed = un;
            best_named = nm;
        }
    }
    return ok_result("loss report: best format " + best,
                     json{{"formats", formats},
                          {"recommended_format", best},
                          {"tolerance", tol}});
}

// ------------------------------------------------------- engine profiles

namespace {

struct EngineProfile {
    std::string name;
    std::string format;
    long long max_bones = 0;
    long long max_bone_influences = 4;
    long long max_texture_px = 0;
    long long max_tris_per_mesh = 0;
    bool transmission = false;
    bool detail_fields = false;
    bool shape_keys = true;
    bool lights = true;
    bool cameras = true;
    std::string note;
};

bool parse_engine_profile(const std::string& name, EngineProfile& pr,
                          std::string& err) {
    pr.name = name;
    if (name == "godot") {
        pr.format = "glb";
        pr.max_bones = 512;
        pr.max_texture_px = 16384;
        pr.max_tris_per_mesh = 1000000;
        pr.transmission = false;
        pr.note = "Godot 4 glTF import: KHR transmission not rendered as "
                  "refraction; detail fields have no carrier";
    } else if (name == "blender") {
        pr.format = "glb";
        pr.max_bones = 1024;
        pr.max_texture_px = 16384;
        pr.max_tris_per_mesh = 4000000;
        pr.transmission = true;
        pr.note = "Blender glTF: transmission/volume/ior supported";
    } else if (name == "unreal") {
        pr.format = "fbx";
        pr.max_bones = 256;
        pr.max_texture_px = 8192;
        pr.max_tris_per_mesh = 2000000;
        pr.transmission = false;
        pr.cameras = false;
        pr.note = "Unreal FBX import: transmission/metallic have no Phong "
                  "slot; cameras not imported as actors by default";
    } else {
        err = "unknown engine profile '" + name +
              "' (known: godot, blender, unreal)";
        return false;
    }
    return true;
}

json profile_json(const EngineProfile& pr) {
    return json{{"name", pr.name},
                {"format", pr.format},
                {"max_bones", pr.max_bones},
                {"max_bone_influences", pr.max_bone_influences},
                {"max_texture_px", pr.max_texture_px},
                {"max_tris_per_mesh", pr.max_tris_per_mesh},
                {"transmission", pr.transmission},
                {"detail_fields", pr.detail_fields},
                {"shape_keys", pr.shape_keys},
                {"lights", pr.lights},
                {"cameras", pr.cameras},
                {"note", pr.note}};
}

struct ProfileCheck {
    json violations = json::array();
    json warnings = json::array();
    double score = 1;
};

ProfileCheck check_profile(const Scene& scene, const EngineProfile& pr) {
    ProfileCheck pc;
    const SceneSummary s = summarize(scene);
    auto viol = [&](const std::string& field, const json& value,
                    const json& limit, const std::string& msg) {
        pc.violations.push_back(json{{"field", field},
                                     {"value", value},
                                     {"limit", limit},
                                     {"message", msg}});
    };
    auto warn = [&](const std::string& field, const std::string& msg) {
        pc.warnings.push_back(json{{"field", field}, {"message", msg}});
    };
    if (s.bones > pr.max_bones)
        viol("bones", s.bones, pr.max_bones, "bone count over profile limit");
    for (const Texture& t : scene.textures) {
        const long long px = std::max(t.width, t.height);
        if (px > pr.max_texture_px)
            viol("texture:" + t.name, px, pr.max_texture_px,
                 "texture dimension over profile limit");
        if (t.width > 0 && (t.width & (t.width - 1)) != 0)
            warn("texture:" + t.name, "non-power-of-two width");
    }
    for (const auto& kv : s.parts) {
        const long long tris = kv.second["tris"].get<long long>();
        if (tris > pr.max_tris_per_mesh)
            viol("part_tris:" + kv.first, tris, pr.max_tris_per_mesh,
                 "mesh triangle count over profile limit");
    }
    // Bone influences per vertex (SkinVert holds 4; count nonzero).
    long long max_inf = 0;
    for (const Mesh& m : scene.meshes)
        for (const SkinVert& sv : m.skin) {
            long long n = 0;
            for (int i = 0; i < 4; ++i)
                if (sv.w[i] > 1e-6f) ++n;
            max_inf = std::max(max_inf, n);
        }
    if (max_inf > pr.max_bone_influences)
        viol("bone_influences", max_inf, pr.max_bone_influences,
             "vertex bone influences over profile limit");
    if (!pr.transmission)
        for (const Material& m : scene.materials)
            if (m.transmission > 0)
                warn("transmission:" + m.name,
                     pr.name + " will not render transmission; bake or "
                     "accept opaque");
    if (!pr.detail_fields && s.detail_fields > 0)
        warn("detail_fields",
             std::to_string(s.detail_fields) +
                 " detail field(s) have no carrier in " + pr.format +
                 "; interop_bake_detail bakes them to textures");
    if (!pr.cameras && s.cameras > 0)
        warn("cameras", "cameras not carried into " + pr.name);
    if (!pr.lights && s.lights > 0)
        warn("lights", "lights not carried into " + pr.name);
    // Name rules: duplicates and empties break every importer.
    std::map<std::string, int> names;
    for (const Node& n : scene.nodes) {
        if (n.name.empty())
            viol("node_name", "", "non-empty", "empty node name");
        if (++names[n.name] > 1)
            viol("node_name:" + n.name, names[n.name], 1,
                 "duplicate node name");
    }
    for (const Material& m : scene.materials) {
        if (m.roughness < 0 || m.roughness > 1)
            viol("roughness:" + m.name, m.roughness, "[0,1]",
                 "roughness out of range");
        if (m.metallic < 0 || m.metallic > 1)
            viol("metallic:" + m.name, m.metallic, "[0,1]",
                 "metallic out of range");
        if (m.opacity < 0 || m.opacity > 1)
            viol("opacity:" + m.name, m.opacity, "[0,1]",
                 "opacity out of range");
    }
    const double penalty = 0.25 * static_cast<double>(pc.violations.size()) +
                           0.05 * static_cast<double>(pc.warnings.size());
    pc.score = clampd(1.0 - penalty, 0.0, 1.0);
    return pc;
}

}  // namespace

StageResult engine_profile_list_op(const Scene& scene, const nlohmann::json& op) {
    (void)scene;
    (void)op;
    json profiles = json::array();
    for (const char* name : {"godot", "blender", "unreal"}) {
        EngineProfile pr;
        std::string err;
        parse_engine_profile(name, pr, err);
        profiles.push_back(profile_json(pr));
    }
    return ok_result("3 engine profiles",
                     json{{"profiles", profiles},
                          {"model", "constraint profiles graded before "
                                    "export; limits are stated parameters, "
                                    "not hidden constants"}});
}

StageResult engine_profile_check_op(const Scene& scene, const nlohmann::json& op) {
    const std::string name = str_of(op, "profile", "godot");
    EngineProfile pr;
    std::string err;
    if (!parse_engine_profile(name, pr, err)) return fail(err);
    const ProfileCheck pc = check_profile(scene, pr);
    return ok_result("profile " + name + ": " +
                         std::to_string(pc.violations.size()) +
                         " violations, " +
                         std::to_string(pc.warnings.size()) + " warnings",
                     json{{"profile", profile_json(pr)},
                          {"violations", pc.violations},
                          {"warnings", pc.warnings},
                          {"passed", pc.violations.empty()},
                          {"score", pc.score}});
}

// ---------------------------------------------------------- composition

namespace {

struct Composition {
    json data = json::object();
    double balance = 0;    // 1 = visual weight centered
    double thirds = 0;     // focal proximity to a thirds intersection
    double coverage = 0;   // frame area covered by parts
};

Composition measure_composition(const Scene& scene, const json& op,
                                std::string& err) {
    Composition comp;
    CamFrame cam;
    if (!resolve_camera(scene, op, cam, err)) return comp;
    const auto parts = mesh_parts(scene);
    if (parts.empty()) {
        err = "scene has no mesh parts";
        return comp;
    }
    json rows = json::array();
    double weight_sum = 0, wx = 0, wy = 0;
    double cover = 0;
    const Part* focal = nullptr;
    double focal_w = -1;
    FrameBox focal_fb;
    for (const Part& p : parts) {
        const FrameBox fb = frame_box(cam, p.box);
        // Visual weight: projected area fraction (clamped to frame).
        const double w = fb.visible
                             ? std::max(0.0, std::min(1.0, fb.x1) -
                                                 std::max(0.0, fb.x0)) *
                                   std::max(0.0, std::min(1.0, fb.y1) -
                                                     std::max(0.0, fb.y0))
                             : 0;
        rows.push_back(json{{"name", p.name},
                            {"visible", fb.visible},
                            {"center", json::array({fb.cx, fb.cy})},
                            {"frame_box", json::array({fb.x0, fb.y0, fb.x1, fb.y1})},
                            {"weight", w},
                            {"depth", fb.depth}});
        weight_sum += w;
        wx += w * fb.cx;
        wy += w * fb.cy;
        cover += w;
        if (w > focal_w) {
            focal_w = w;
            focal = &p;
            focal_fb = fb;
        }
    }
    const double cx = weight_sum > 0 ? wx / weight_sum : 0.5;
    const double cy = weight_sum > 0 ? wy / weight_sum : 0.5;
    const double off = std::sqrt((cx - 0.5) * (cx - 0.5) +
                                 (cy - 0.5) * (cy - 0.5));
    comp.balance = clampd(1.0 - off / 0.7071, 0.0, 1.0);
    comp.coverage = clampd(cover, 0.0, 1.0);
    double best_thirds = 1e9;
    for (double tx : {1.0 / 3, 2.0 / 3})
        for (double ty : {1.0 / 3, 2.0 / 3})
            best_thirds = std::min(
                best_thirds,
                std::hypot(focal_fb.cx - tx, focal_fb.cy - ty));
    comp.thirds = clampd(1.0 - best_thirds / 0.4714, 0.0, 1.0);
    comp.data = json{
        {"camera", cam.name},
        {"parts", rows},
        {"weight_center", json::array({cx, cy})},
        {"balance_score", comp.balance},
        {"focal_part", focal ? focal->name : ""},
        {"focal_weight", focal_w},
        {"focal_thirds_score", comp.thirds},
        {"frame_coverage", comp.coverage},
        {"model", "visual weight = projected AABB area fraction in "
                  "normalized frame coords; balance = 1 - distance of "
                  "weight center from frame center / 0.7071; thirds = "
                  "focal center proximity to nearest thirds intersection"}};
    return comp;
}

}  // namespace

StageResult scene_composition_report_op(const Scene& scene,
                                        const nlohmann::json& op) {
    std::string err;
    Composition comp = measure_composition(scene, op, err);
    if (!err.empty()) return fail(err);
    return ok_result("composition measured", comp.data);
}

StageResult focal_hierarchy_report_op(const Scene& scene,
                                     const nlohmann::json& op) {
    std::string err;
    Composition comp = measure_composition(scene, op, err);
    if (!err.empty()) return fail(err);
    json ranked = comp.data["parts"];
    std::sort(ranked.begin(), ranked.end(),
              [](const json& a, const json& b) {
                  return a["weight"].get<double>() > b["weight"].get<double>();
              });
    double total = 0;
    for (const json& r : ranked) total += r["weight"].get<double>();
    json out = json::array();
    int rank = 0;
    for (const json& r : ranked) {
        json row = r;
        row["rank"] = ++rank;
        row["weight_share"] =
            total > 0 ? r["weight"].get<double>() / total : 0;
        out.push_back(row);
    }
    const double dominance =
        out.empty() ? 0 : out[0]["weight_share"].get<double>();
    return ok_result("focal hierarchy ranked",
                     json{{"camera", comp.data["camera"]},
                          {"ranked", out},
                          {"focal_part", comp.data["focal_part"]},
                          {"dominance", dominance},
                          {"hierarchy_clear", dominance >= 0.35},
                          {"model", "ranked by projected area weight; "
                                    "hierarchy_clear when focal share "
                                    ">= 0.35"}});
}

StageResult sight_line_report_op(const Scene& scene, const nlohmann::json& op) {
    CamFrame cam;
    std::string err;
    if (!resolve_camera(scene, op, cam, err)) return fail(err);
    std::vector<Tri> tris;
    const auto parts = mesh_parts(scene, &tris);
    if (parts.empty()) return fail("scene has no mesh parts");
    json rows = json::array();
    long long blocked = 0;
    for (const Part& p : parts) {
        const bool occ = occluded(tris, cam.eye, p.box.center(), p.node);
        if (occ) ++blocked;
        rows.push_back(json{{"name", p.name},
                            {"center_visible", !occ},
                            {"distance", length(p.box.center() - cam.eye)}});
    }
    return ok_result("sight lines measured",
                     json{{"camera", cam.name},
                          {"parts", rows},
                          {"blocked_count", blocked},
                          {"model", "ray from camera eye to part AABB "
                                    "center vs all other parts' triangles"}});
}

StageResult scale_consistency_report_op(const Scene& scene,
                                        const nlohmann::json& op) {
    (void)op;
    const auto parts = mesh_parts(scene);
    if (parts.empty()) return fail("scene has no mesh parts");
    std::vector<double> diags;
    for (const Part& p : parts) diags.push_back(p.box.diagonal());
    std::vector<double> sorted = diags;
    std::sort(sorted.begin(), sorted.end());
    const double median = sorted[sorted.size() / 2];
    json rows = json::array();
    json outliers = json::array();
    for (size_t i = 0; i < parts.size(); ++i) {
        const double ratio = median > 0 ? diags[i] / median : 0;
        rows.push_back(json{{"name", parts[i].name},
                            {"diagonal", diags[i]},
                            {"ratio_to_median", ratio}});
        if (ratio > 4.0 || (ratio > 0 && ratio < 0.25))
            outliers.push_back(parts[i].name);
    }
    double mean = 0;
    for (double d : diags) mean += d;
    mean /= static_cast<double>(diags.size());
    double var = 0;
    for (double d : diags) var += (d - mean) * (d - mean);
    const double cv = mean > 0
                          ? std::sqrt(var / static_cast<double>(diags.size())) / mean
                          : 0;
    return ok_result("scale consistency measured",
                     json{{"parts", rows},
                          {"median_diagonal", median},
                          {"coefficient_of_variation", cv},
                          {"outliers", outliers},
                          {"model", "part world AABB diagonal vs median; "
                                    "outlier = ratio > 4 or < 0.25"}});
}

// -------------------------------------------------------------- lighting

StageResult lighting_coverage_report_op(const Scene& scene,
                                        const nlohmann::json& op) {
    const LightingStats st = measure_lighting(scene, op, false);
    if (st.samples == 0) return fail("scene has no mesh surface to light");
    json data = lighting_json(st);
    json rows = json::array();
    for (const LightInfo& li : scene_lights(scene))
        rows.push_back(json{{"name", li.name},
                            {"type", li.type == LightType::Sun
                                         ? "sun"
                                         : (li.type == LightType::Point
                                                ? "point"
                                                : "spot")},
                            {"intensity", li.intensity},
                            {"position", p_json(li.pos)}});
    data["light_list"] = rows;
    return ok_result("lighting coverage measured", data);
}

StageResult lighting_contrast_report_op(const Scene& scene,
                                        const nlohmann::json& op) {
    const LightingStats st = measure_lighting(scene, op, false);
    if (st.samples == 0) return fail("scene has no mesh surface to light");
    json data = lighting_json(st);
    data["verdict"] = st.lights == 0 ? "unlit"
                      : st.contrast < 0.25 ? "flat"
                      : st.contrast > 0.85 ? "harsh"
                                           : "healthy";
    return ok_result("lighting contrast measured", data);
}

StageResult lighting_shadow_report_op(const Scene& scene,
                                      const nlohmann::json& op) {
    const LightingStats st = measure_lighting(scene, op, true);
    if (st.samples == 0) return fail("scene has no mesh surface to light");
    json data = lighting_json(st);
    data["model"] = std::string(data["model"].get<std::string>()) +
                    "; shadow_fraction = lit samples occluded from their "
                    "strongest light (cap 512 rays)";
    return ok_result("lighting shadow exposure measured", data);
}

StageResult lighting_score_op(const Scene& scene, const nlohmann::json& op) {
    const LightingStats st = measure_lighting(scene, op, false);
    if (st.samples == 0) return fail("scene has no mesh surface to light");
    return ok_result("lighting score " + std::to_string(st.score),
                     lighting_json(st));
}

// --------------------------------------------------------------- framing

namespace {

struct Framing {
    json data = json::object();
    bool passed = false;
    std::vector<std::string> violations;
};

Framing measure_framing(const Scene& scene, const json& op,
                        const std::string& camera_name,
                        const std::string& subject_name, std::string& err) {
    Framing fr;
    CamFrame cam;
    if (!resolve_camera(scene, op, cam, err, camera_name)) return fr;
    const auto parts = mesh_parts(scene);
    json subj_op = op;
    if (!subject_name.empty()) subj_op["target"] = subject_name;
    const Part* subj = subject_part(scene, subj_op, parts, err);
    if (!subj) return fr;
    const FrameBox fb = frame_box(cam, subj->box);
    const double min_size = num_of(op, "min_subject_fraction", 0.25);
    const double max_size = num_of(op, "max_subject_fraction", 0.95);
    const double min_headroom = num_of(op, "min_headroom", 0.03);
    const double max_headroom = num_of(op, "max_headroom", 0.45);
    const double thirds_tol = num_of(op, "thirds_tolerance", 0.18);
    const double height_frac = fb.visible ? fb.y1 - fb.y0 : 0;
    const double width_frac = fb.visible ? fb.x1 - fb.x0 : 0;
    const double headroom = fb.visible ? 1.0 - fb.y1 : 0;
    double thirds_dist = 1e9;
    for (double tx : {1.0 / 3, 2.0 / 3})
        for (double ty : {1.0 / 3, 2.0 / 3})
            thirds_dist = std::min(thirds_dist,
                                   std::hypot(fb.cx - tx, fb.cy - ty));
    if (!fb.visible) fr.violations.push_back("subject_not_visible");
    if (fb.visible && (fb.x0 < 0 || fb.x1 > 1 || fb.y0 < 0 || fb.y1 > 1))
        fr.violations.push_back("subject_clipped");
    if (height_frac < min_size) fr.violations.push_back("subject_too_small");
    if (height_frac > max_size) fr.violations.push_back("subject_too_large");
    if (fb.visible && headroom < min_headroom)
        fr.violations.push_back("headroom_too_small");
    if (fb.visible && headroom > max_headroom)
        fr.violations.push_back("headroom_too_large");
    if (fb.visible && thirds_dist > thirds_tol &&
        bool_of(op, "require_thirds", false))
        fr.violations.push_back("off_thirds");
    fr.passed = fr.violations.empty();
    json viols = json::array();
    for (const std::string& v : fr.violations) viols.push_back(v);
    fr.data = json{{"camera", cam.name},
                   {"subject", subj->name},
                   {"visible", fb.visible},
                   {"center", json::array({fb.cx, fb.cy})},
                   {"frame_box", json::array({fb.x0, fb.y0, fb.x1, fb.y1})},
                   {"height_fraction", height_frac},
                   {"width_fraction", width_frac},
                   {"headroom", headroom},
                   {"thirds_distance", thirds_dist},
                   {"violations", viols},
                   {"passed", fr.passed},
                   {"model", "subject world AABB projected to normalized "
                             "frame coords (y up); thresholds are op "
                             "parameters with stated defaults"}};
    return fr;
}

}  // namespace

StageResult camera_framing_check_op(const Scene& scene, const nlohmann::json& op) {
    std::string err;
    Framing fr = measure_framing(scene, op, "", "", err);
    if (!err.empty()) return fail(err);
    return ok_result(fr.passed ? "framing passed" : "framing violations named",
                     fr.data);
}

StageResult shot_list_check_op(const Scene& scene, const nlohmann::json& op) {
    if (!op.contains("shots") || !op["shots"].is_array() ||
        op["shots"].empty())
        return fail("shot_list_check needs a non-empty \"shots\" array of "
                    "{camera, subject} objects");
    json rows = json::array();
    long long passed = 0;
    for (const json& shot : op["shots"]) {
        const std::string cam = shot.value("camera", std::string(""));
        const std::string subj = shot.value("subject", std::string(""));
        std::string err;
        Framing fr = measure_framing(scene, op, cam, subj, err);
        if (!err.empty()) {
            rows.push_back(json{{"camera", cam},
                                {"subject", subj},
                                {"error", err},
                                {"passed", false}});
            continue;
        }
        if (fr.passed) ++passed;
        rows.push_back(fr.data);
    }
    return ok_result("shot list checked",
                     json{{"shots", rows},
                          {"passed_count", passed},
                          {"shot_count",
                           static_cast<long long>(op["shots"].size())},
                          {"all_passed",
                           passed ==
                               static_cast<long long>(op["shots"].size())}});
}

StageResult framing_suggest_op(const Scene& scene, const nlohmann::json& op) {
    CamFrame cam;
    std::string err;
    if (!resolve_camera(scene, op, cam, err)) return fail(err);
    const auto parts = mesh_parts(scene);
    const Part* subj = subject_part(scene, op, parts, err);
    if (!subj) return fail(err);
    const double target_frac = clampd(
        num_of(op, "target_subject_fraction", 0.6), 0.05, 0.98);
    const P center = subj->box.center();
    const double tan_half = std::tan(cam.fov_deg * kPi / 360.0);
    // Distance so subject height fills target_frac of frame height,
    // and width fits target_frac of frame width; take the larger.
    // Bounding-sphere radius, not axis extents: the preserved viewing
    // direction may be diagonal, where projected size exceeds both.
    const double radius = subj->box.diagonal() * 0.5;
    const double d_h = radius / (target_frac * tan_half);
    const double d_w = radius / (target_frac * tan_half * cam.aspect);
    const double dist = std::max({d_h, d_w, 0.1});
    // Keep current viewing direction; place eye along it from center,
    // lifted so the subject center sits on the upper third line.
    P dir = norm(cam.eye - center);
    if (length(dir) < 1e-9) dir = P{0, 0.25, 1};
    const P eye = center + dir * dist;
    const P look = center;
    const Vec3 fwd = normalize(Vec3{static_cast<float>(look.x - eye.x),
                                    static_cast<float>(look.y - eye.y),
                                    static_cast<float>(look.z - eye.z)});
    const Vec3 euler = camera_euler_from_forward(fwd);
    return ok_result("framing suggested",
                     json{{"camera", cam.name},
                          {"subject", subj->name},
                          {"suggested_eye", p_json(eye)},
                          {"suggested_rotation_deg",
                           json::array({euler.x, euler.y, euler.z})},
                          {"distance", dist},
                          {"target_subject_fraction", target_frac},
                          {"model", "distance solved from fov/aspect so "
                                    "subject AABB fills target fraction; "
                                    "viewing direction preserved"}});
}

// ------------------------------------------------------------ audit/gate

StageResult scene_audit_op(const Scene& scene, const nlohmann::json& op) {
    const std::string profile = str_of(op, "profile", "godot");
    EngineProfile pr;
    std::string err;
    if (!parse_engine_profile(profile, pr, err)) return fail(err);
    const ProfileCheck pc = check_profile(scene, pr);
    Roundtrip rt = run_roundtrip(scene, pr.format, num_of(op, "tolerance", 0.01));
    const LightingStats ls = measure_lighting(scene, op, false);
    std::string comp_err;
    Composition comp = measure_composition(scene, op, comp_err);
    json checks = json::array();
    auto check = [&](const std::string& name, bool pass, const json& detail) {
        checks.push_back(
            json{{"name", name}, {"passed", pass}, {"detail", detail}});
    };
    check("engine_profile", pc.violations.empty(),
          json{{"violations", pc.violations.size()},
               {"warnings", pc.warnings.size()},
               {"score", pc.score}});
    check("roundtrip_zero_unnamed_loss",
          rt.ok && rt.data["unnamed_losses"].get<long long>() == 0,
          rt.ok ? json{{"format", pr.format},
                       {"named_losses", rt.data["named_losses"]},
                       {"unnamed_losses", rt.data["unnamed_losses"]}}
                : json{{"error", rt.error}});
    check("lighting", ls.score >= num_of(op, "min_lighting_score", 0.4),
          json{{"score", ls.score}, {"coverage", ls.coverage}});
    check("composition",
          comp_err.empty() &&
              comp.balance >= num_of(op, "min_balance", 0.5),
          comp_err.empty()
              ? json{{"balance_score", comp.balance},
                     {"focal_thirds_score", comp.thirds}}
              : json{{"error", comp_err}});
    long long passed = 0;
    for (const json& c : checks)
        if (c["passed"].get<bool>()) ++passed;
    return ok_result("scene audit complete",
                     json{{"profile", profile},
                          {"checks", checks},
                          {"passed_count", passed},
                          {"check_count",
                           static_cast<long long>(checks.size())},
                          {"score", checks.empty()
                                        ? 0
                                        : static_cast<double>(passed) /
                                              static_cast<double>(checks.size())}});
}

StageResult scene_gate_op(const Scene& scene, const nlohmann::json& op) {
    StageResult audit = scene_audit_op(scene, op);
    if (!audit.ok) return audit;
    const double min_score = num_of(op, "min_score", 1.0);
    const double score = audit.data["score"].get<double>();
    json data = audit.data;
    data["min_score"] = min_score;
    data["passed"] = score >= min_score;
    data["verdict"] = score >= min_score ? "pass" : "fail";
    return ok_result(score >= min_score ? "scene gate passed"
                                        : "scene gate failed",
                     data);
}

// --------------------------------------------------------- mutating ops

namespace {

int add_light_node(Scene& scene, const std::string& name, LightType type,
                   const P& pos, const P& look_at, double intensity,
                   Vec3 color) {
    Node n;
    n.name = scene.unique_name(name);
    n.type = NodeType::Light;
    n.light = type;
    n.translation = Vec3{static_cast<float>(pos.x), static_cast<float>(pos.y),
                         static_cast<float>(pos.z)};
    // Lights travel along -Z (camera_forward convention).
    const Vec3 fwd = normalize(Vec3{static_cast<float>(look_at.x - pos.x),
                                    static_cast<float>(look_at.y - pos.y),
                                    static_cast<float>(look_at.z - pos.z)});
    n.rotation_deg = camera_euler_from_forward(fwd);
    n.light_intensity = static_cast<float>(intensity);
    n.light_color = color;
    return scene.add_node(n);
}

// Subject frame: center + radius, with a viewing direction from the
// active camera if present, else +Z.
bool subject_frame(const Scene& scene, const json& op, P& center,
                   double& radius, P& view_dir, std::string& subject_name,
                   std::string& err) {
    const auto parts = mesh_parts(scene);
    const Part* subj = subject_part(scene, op, parts, err);
    if (!subj) return false;
    center = subj->box.center();
    radius = std::max(0.1, subj->box.diagonal() * 0.5);
    subject_name = subj->name;
    view_dir = P{0, 0, 1};
    CamFrame cam;
    std::string cam_err;
    if (resolve_camera(scene, op, cam, cam_err)) {
        const P d = cam.eye - center;
        if (length(d) > 1e-9) view_dir = norm(d);
    }
    return true;
}

}  // namespace

StageResult lighting_three_point_op(Scene& scene, const nlohmann::json& op) {
    P center, view_dir;
    double radius;
    std::string subject, err;
    if (!subject_frame(scene, op, center, radius, view_dir, subject, err))
        return fail(err);
    const LightingStats before = measure_lighting(scene, op, false);
    const std::string prefix = str_of(op, "prefix", "Rig");
    const double dist = num_of(op, "distance", radius * 4.0);
    if (dist <= 0) return fail("distance must be positive");
    const P up{0, 1, 0};
    const P right = norm(cross(up, view_dir));
    auto place = [&](double azimuth_deg, double elevation_deg) {
        const double az = azimuth_deg * kPi / 180.0;
        const double el = elevation_deg * kPi / 180.0;
        const P dir = view_dir * (std::cos(az) * std::cos(el)) +
                      right * (std::sin(az) * std::cos(el)) +
                      up * std::sin(el);
        return center + norm(dir) * dist;
    };
    const double key_i = num_of(op, "key_intensity", 2.2);
    // Point-light irradiance falls as intensity/d^2; scale the rig so
    // the key lands near key_i at the subject regardless of distance.
    const double scale = dist * dist;
    json created = json::array();
    struct RigLight { const char* suffix; double az, el, ratio; Vec3 color; };
    const RigLight rig[] = {
        {"Key", 35, 40, 1.0, Vec3{1.0f, 0.96f, 0.90f}},
        {"Fill", -50, 15, 0.35, Vec3{0.85f, 0.90f, 1.0f}},
        {"Rim", 160, 45, 0.8, Vec3{1.0f, 1.0f, 1.0f}},
    };
    for (const RigLight& rl : rig) {
        const int idx = add_light_node(scene, prefix + rl.suffix,
                                       LightType::Point,
                                       place(rl.az, rl.el), center,
                                       key_i * rl.ratio * scale, rl.color);
        created.push_back(scene.nodes[static_cast<size_t>(idx)].name);
    }
    const LightingStats after = measure_lighting(scene, op, false);
    return ok_result("three-point rig created for " + subject,
                     json{{"subject", subject},
                          {"created", created},
                          {"distance", dist},
                          {"before", lighting_json(before)},
                          {"after", lighting_json(after)},
                          {"model", "key 35deg/40deg, fill -50/15 at 0.35x, "
                                    "rim 160/45 at 0.8x around subject; "
                                    "intensity scaled by distance^2 so "
                                    "key irradiance at subject ~= "
                                    "key_intensity"}});
}

StageResult lighting_design_pass_op(Scene& scene, const nlohmann::json& op) {
    const LightingStats before = measure_lighting(scene, op, false);
    if (before.samples == 0) return fail("scene has no mesh surface to light");
    json actions = json::array();
    const double target = num_of(op, "target_score", 0.75);
    LightingStats current = before;
    if (current.lights == 0 || current.coverage < 0.6) {
        StageResult rig = lighting_three_point_op(scene, op);
        if (!rig.ok) return rig;
        actions.push_back("created three-point rig");
        current = measure_lighting(scene, op, false);
    }
    // Scale all light intensities toward a mean irradiance of ~0.8,
    // bounded so the pass cannot blow out or kill the scene.
    if (current.mean > 1e-6 && current.score < target) {
        const double factor = clampd(0.8 / current.mean, 0.25, 4.0);
        if (std::fabs(factor - 1.0) > 0.05) {
            for (Node& n : scene.nodes)
                if (n.type == NodeType::Light)
                    n.light_intensity =
                        static_cast<float>(n.light_intensity * factor);
            actions.push_back("scaled light intensities by " +
                              std::to_string(factor));
            current = measure_lighting(scene, op, false);
        }
    }
    return ok_result("lighting design pass complete",
                     json{{"actions", actions},
                          {"target_score", target},
                          {"before", lighting_json(before)},
                          {"after", lighting_json(current)},
                          {"improved", current.score > before.score}});
}

StageResult lighting_balance_op(Scene& scene, const nlohmann::json& op) {
    // Normalize each light's contribution at the subject center to a
    // declared ratio set (default key:fill:rim = 1 : 0.35 : 0.8 by
    // descending current contribution).
    P center, view_dir;
    double radius;
    std::string subject, err;
    if (!subject_frame(scene, op, center, radius, view_dir, subject, err))
        return fail(err);
    const auto lights = scene_lights(scene);
    if (lights.empty()) return fail("scene has no lights to balance");
    const LightingStats before = measure_lighting(scene, op, false);
    std::vector<std::pair<double, LightInfo>> ranked;
    const P up{0, 1, 0};
    for (const LightInfo& li : lights)
        ranked.push_back({light_irradiance(li, center, up), li});
    std::sort(ranked.begin(), ranked.end(),
              [](const auto& a, const auto& b) { return a.first > b.first; });
    const double ratios[] = {1.0, 0.35, 0.8, 0.25, 0.25, 0.25};
    const double key_target = num_of(op, "key_irradiance", 1.0);
    json rows = json::array();
    for (size_t i = 0; i < ranked.size(); ++i) {
        const double ratio = ratios[std::min(i, size_t{5})];
        Node& n = scene.nodes[static_cast<size_t>(ranked[i].second.node)];
        const double old_i = n.light_intensity;
        if (ranked[i].first > 1e-9) {
            const double factor = (key_target * ratio) / ranked[i].first;
            n.light_intensity = static_cast<float>(old_i * factor);
        }
        rows.push_back(json{{"name", ranked[i].second.name},
                            {"rank", static_cast<long long>(i)},
                            {"target_ratio", ratio},
                            {"contribution_before", ranked[i].first},
                            {"intensity_before", old_i},
                            {"intensity_after", n.light_intensity}});
    }
    const LightingStats after = measure_lighting(scene, op, false);
    return ok_result("lighting balanced around " + subject,
                     json{{"subject", subject},
                          {"lights", rows},
                          {"before", lighting_json(before)},
                          {"after", lighting_json(after)},
                          {"model", "contribution = irradiance at subject "
                                    "center facing up; ranked descending, "
                                    "scaled to 1:0.35:0.8 ratios"}});
}

StageResult lighting_rig_remove_op(Scene& scene, const nlohmann::json& op) {
    const std::string prefix = str_of(op, "prefix", "Rig");
    json removed = json::array();
    for (int i = static_cast<int>(scene.nodes.size()) - 1; i >= 0; --i) {
        const Node& n = scene.nodes[static_cast<size_t>(i)];
        if (n.type == NodeType::Light &&
            n.name.rfind(prefix, 0) == 0) {
            removed.push_back(n.name);
            scene.remove_node_at(i);
        }
    }
    if (removed.empty())
        return fail("no lights with prefix '" + prefix + "'");
    return ok_result("rig lights removed",
                     json{{"prefix", prefix}, {"removed", removed}});
}

StageResult camera_frame_subject_op(Scene& scene, const nlohmann::json& op) {
    std::string err;
    Framing before = measure_framing(scene, op, "", "", err);
    if (!err.empty()) return fail(err);
    StageResult suggest = framing_suggest_op(scene, op);
    if (!suggest.ok) return suggest;
    CamFrame cam;
    if (!resolve_camera(scene, op, cam, err)) return fail(err);
    Node& n = scene.nodes[static_cast<size_t>(cam.node)];
    const json& eye = suggest.data["suggested_eye"];
    const json& rot = suggest.data["suggested_rotation_deg"];
    // Camera translation is local; framing math is world. Refuse a
    // parented camera rather than move it wrong.
    if (n.parent >= 0)
        return fail("camera '" + cam.name +
                    "' is parented; framing repair needs an unparented "
                    "camera");
    n.translation = Vec3{eye[0].get<float>(), eye[1].get<float>(),
                         eye[2].get<float>()};
    n.rotation_deg = Vec3{rot[0].get<float>(), rot[1].get<float>(),
                          rot[2].get<float>()};
    scene.active_camera = cam.node;
    Framing after = measure_framing(scene, op, "", "", err);
    if (!err.empty()) return fail(err);
    return ok_result("camera framed on subject",
                     json{{"camera", cam.name},
                          {"before", before.data},
                          {"after", after.data}});
}

StageResult shot_list_apply_op(Scene& scene, const nlohmann::json& op) {
    if (!op.contains("shots") || !op["shots"].is_array() ||
        op["shots"].empty())
        return fail("shot_list_apply needs a non-empty \"shots\" array of "
                    "{name, subject, azimuth_deg, elevation_deg, "
                    "target_subject_fraction} objects");
    const auto parts = mesh_parts(scene);
    json created = json::array();
    for (const json& shot : op["shots"]) {
        const std::string name = shot.value("name", std::string("Shot"));
        const std::string subject = shot.value("subject", std::string(""));
        json subj_op = op;
        if (!subject.empty()) subj_op["target"] = subject;
        std::string err;
        const Part* subj = subject_part(scene, subj_op, parts, err);
        if (!subj) return fail(err);
        const double az = shot.value("azimuth_deg", 0.0) * kPi / 180.0;
        const double el = shot.value("elevation_deg", 10.0) * kPi / 180.0;
        const double frac = clampd(
            shot.value("target_subject_fraction",
                       num_of(op, "target_subject_fraction", 0.6)),
            0.05, 0.98);
        const double fov = clampd(shot.value("fov_deg", 50.0), 5.0, 150.0);
        const double aspect = clampd(num_of(op, "aspect", 16.0 / 9.0), 0.1, 10.0);
        const P center = subj->box.center();
        const double tan_half = std::tan(fov * kPi / 360.0);
        const double radius = subj->box.diagonal() * 0.5;
        const double dist = std::max(
            {radius / (frac * tan_half),
             radius / (frac * tan_half * aspect), 0.1});
        const P dir{std::sin(az) * std::cos(el), std::sin(el),
                    std::cos(az) * std::cos(el)};
        const P eye = center + dir * dist;
        Node n;
        n.name = scene.unique_name(name);
        n.type = NodeType::Camera;
        n.translation = Vec3{static_cast<float>(eye.x),
                             static_cast<float>(eye.y),
                             static_cast<float>(eye.z)};
        const Vec3 fwd = normalize(Vec3{static_cast<float>(center.x - eye.x),
                                        static_cast<float>(center.y - eye.y),
                                        static_cast<float>(center.z - eye.z)});
        n.rotation_deg = camera_euler_from_forward(fwd);
        n.fov_deg = static_cast<float>(fov);
        const int idx = scene.add_node(n);
        created.push_back(json{{"name", scene.nodes[static_cast<size_t>(idx)].name},
                               {"subject", subj->name},
                               {"distance", dist}});
    }
    return ok_result("shot cameras created",
                     json{{"created", created},
                          {"model", "camera placed at azimuth/elevation "
                                    "around subject, distance solved from "
                                    "fov so subject fills target fraction"}});
}

StageResult composition_arrange_op(Scene& scene, const nlohmann::json& op) {
    // Move unparented mesh parts (except the focal part) in the
    // camera plane so the visual-weight center lands on frame center.
    // Bounded: one translation step, measured before/after.
    std::string err;
    Composition before = measure_composition(scene, op, err);
    if (!err.empty()) return fail(err);
    CamFrame cam;
    if (!resolve_camera(scene, op, cam, err)) return fail(err);
    const double cx = before.data["weight_center"][0].get<double>();
    const double cy = before.data["weight_center"][1].get<double>();
    const double dx = 0.5 - cx, dy = 0.5 - cy;
    if (std::hypot(dx, dy) < 0.01)
        return ok_result("composition already balanced",
                         json{{"before", before.data},
                              {"after", before.data},
                              {"moved", json::array()}});
    const auto parts = mesh_parts(scene);
    const std::string focal = before.data["focal_part"].get<std::string>();
    // Convert normalized offset to world offset at mean part depth.
    double mean_depth = 0;
    int counted = 0;
    for (const json& row : before.data["parts"])
        if (row["visible"].get<bool>()) {
            mean_depth += row["depth"].get<double>();
            ++counted;
        }
    mean_depth = counted ? mean_depth / counted : 5.0;
    const double tan_half = std::tan(cam.fov_deg * kPi / 360.0);
    const P shift = cam.right * (dx * 2.0 * mean_depth * tan_half * cam.aspect) +
                    cam.up * (dy * 2.0 * mean_depth * tan_half);
    json moved = json::array();
    json refused = json::array();
    for (const Part& p : parts) {
        if (p.name == focal) continue;
        Node& n = scene.nodes[static_cast<size_t>(p.node)];
        if (n.parent >= 0) {
            refused.push_back(p.name + " (parented)");
            continue;
        }
        n.translation.x += static_cast<float>(shift.x);
        n.translation.y += static_cast<float>(shift.y);
        n.translation.z += static_cast<float>(shift.z);
        moved.push_back(p.name);
    }
    Composition after = measure_composition(scene, op, err);
    if (!err.empty()) return fail(err);
    return ok_result("composition arranged",
                     json{{"before", before.data},
                          {"after", after.data},
                          {"moved", moved},
                          {"refused", refused},
                          {"shift", p_json(shift)},
                          {"model", "non-focal unparented parts translated "
                                    "in camera plane by the weight-center "
                                    "offset at mean depth"}});
}

StageResult focal_emphasize_op(Scene& scene, const nlohmann::json& op) {
    // Scale the focal (or named) part up and raise its material
    // emission slightly so hierarchy reads; measured before/after.
    std::string err;
    Composition before = measure_composition(scene, op, err);
    if (!err.empty()) return fail(err);
    const std::string target =
        str_of(op, "target", before.data["focal_part"].get<std::string>());
    const int idx = scene.find_node(target);
    if (idx < 0) return fail("no node named '" + target + "'");
    Node& n = scene.nodes[static_cast<size_t>(idx)];
    if (n.type != NodeType::Mesh)
        return fail("node '" + target + "' is not a mesh part");
    const double factor = clampd(num_of(op, "scale_factor", 1.25), 1.0, 3.0);
    n.scale.x *= static_cast<float>(factor);
    n.scale.y *= static_cast<float>(factor);
    n.scale.z *= static_cast<float>(factor);
    Composition after = measure_composition(scene, op, err);
    if (!err.empty()) return fail(err);
    return ok_result("focal part emphasized",
                     json{{"target", target},
                          {"scale_factor", factor},
                          {"before", before.data},
                          {"after", after.data}});
}

StageResult interop_prepare_op(Scene& scene, const nlohmann::json& op) {
    const std::string profile = str_of(op, "profile", "godot");
    EngineProfile pr;
    std::string err;
    if (!parse_engine_profile(profile, pr, err)) return fail(err);
    const ProfileCheck before = check_profile(scene, pr);
    json fixes = json::array();
    // Duplicate / empty node names: rename with unique suffix.
    std::set<std::string> seen;
    for (Node& n : scene.nodes) {
        if (n.name.empty() || seen.count(n.name)) {
            const std::string old = n.name;
            n.name = scene.unique_name(old.empty() ? "Node" : old);
            fixes.push_back("renamed node '" + old + "' -> '" + n.name + "'");
        }
        seen.insert(n.name);
    }
    // Out-of-range material values: clamp into [0,1] / sane ranges.
    for (Material& m : scene.materials) {
        auto clamp_field = [&](float& v, float lo, float hi,
                               const char* field) {
            if (v < lo || v > hi) {
                fixes.push_back(std::string("clamped ") + field + " on '" +
                                m.name + "' " + std::to_string(v) + " -> " +
                                std::to_string(clampd(v, lo, hi)));
                v = static_cast<float>(clampd(v, lo, hi));
            }
        };
        clamp_field(m.roughness, 0, 1, "roughness");
        clamp_field(m.metallic, 0, 1, "metallic");
        clamp_field(m.opacity, 0, 1, "opacity");
        clamp_field(m.transmission, 0, 1, "transmission");
        if (m.ior < 1.0f) {
            fixes.push_back("clamped ior on '" + m.name + "' to 1.0");
            m.ior = 1.0f;
        }
    }
    const ProfileCheck after = check_profile(scene, pr);
    return ok_result("interop prepare complete",
                     json{{"profile", profile},
                          {"fixes", fixes},
                          {"violations_before", before.violations},
                          {"violations_after", after.violations},
                          {"warnings_after", after.warnings},
                          {"score_before", before.score},
                          {"score_after", after.score}});
}

StageResult interop_bake_detail_op(Scene& scene, const nlohmann::json& op) {
    if (scene.detail_fields.empty())
        return fail("scene has no detail fields to bake");
    json baked = json::array();
    json refused = json::array();
    for (const DetailField& f : scene.detail_fields) {
        json bake_op = json{{"op", "detail_texture_bake"},
                            {"field", f.name},
                            {"size", int_of(op, "size", 512)}};
        DetailResult r = detail_texture_bake_op(scene, bake_op);
        if (r.ok) {
            baked.push_back(json{{"field", f.name}, {"result", r.data}});
        } else {
            refused.push_back(json{{"field", f.name},
                                   {"reason", r.message}});
        }
    }
    return ok_result("detail fields baked for interop",
                     json{{"baked", baked},
                          {"refused", refused},
                          {"model", "each detail field baked to base_color "
                                    "textures via detail_texture_bake so "
                                    "formats without a field carrier keep "
                                    "the pattern"}});
}

StageResult scene_repair_pass_op(Scene& scene, const nlohmann::json& op) {
    json actions = json::array();
    json refused = json::array();
    StageResult prep = interop_prepare_op(scene, op);
    if (prep.ok) actions.push_back(json{{"step", "interop_prepare"},
                                        {"fixes", prep.data["fixes"]}});
    else refused.push_back(json{{"step", "interop_prepare"},
                                {"reason", prep.message}});
    if (!scene.detail_fields.empty() && bool_of(op, "bake_detail", true)) {
        StageResult bake = interop_bake_detail_op(scene, op);
        if (bake.ok) actions.push_back(json{{"step", "interop_bake_detail"},
                                            {"baked", bake.data["baked"].size()}});
        else refused.push_back(json{{"step", "interop_bake_detail"},
                                    {"reason", bake.message}});
    }
    StageResult light = lighting_design_pass_op(scene, op);
    if (light.ok)
        actions.push_back(json{{"step", "lighting_design_pass"},
                               {"score_before", light.data["before"]["score"]},
                               {"score_after", light.data["after"]["score"]}});
    else
        refused.push_back(json{{"step", "lighting_design_pass"},
                               {"reason", light.message}});
    CamFrame cam;
    std::string cam_err;
    if (resolve_camera(scene, op, cam, cam_err)) {
        StageResult frame = camera_frame_subject_op(scene, op);
        if (frame.ok)
            actions.push_back(json{{"step", "camera_frame_subject"},
                                   {"passed_after",
                                    frame.data["after"]["passed"]}});
        else
            refused.push_back(json{{"step", "camera_frame_subject"},
                                   {"reason", frame.message}});
    } else {
        refused.push_back(json{{"step", "camera_frame_subject"},
                               {"reason", cam_err}});
    }
    StageResult audit = scene_audit_op(scene, op);
    return ok_result("scene repair pass complete",
                     json{{"actions", actions},
                          {"refused", refused},
                          {"audit", audit.ok ? audit.data : json(nullptr)}});
}

}  // namespace kiln
