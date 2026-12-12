#include "lens.hpp"

#include "../render/software.hpp"
#include "scene.hpp"
#include "texture.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <fstream>
#include <map>
#include <set>

namespace kiln {
namespace {

using nlohmann::json;
constexpr double kPi = 3.14159265358979323846;

LensResult fail(const std::string& m) {
    LensResult r;
    r.ok = false;
    r.message = m;
    return r;
}
double num(const json& op, const char* k, double d) {
    return op.contains(k) && op[k].is_number() ? op[k].get<double>() : d;
}
std::string str(const json& op, const char* k, const std::string& d = "") {
    return op.contains(k) && op[k].is_string() ? op[k].get<std::string>() : d;
}
bool store_wanted(const json& op) {
    return !(op.contains("store") && op["store"].is_boolean() && !op["store"].get<bool>());
}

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
            } else
                for (int a = 0; a < 3; ++a) {
                    lo[a] = std::min(lo[a], c[a]);
                    hi[a] = std::max(hi[a], c[a]);
                }
        }
    }
    return any;
}

// --- viewport state ---------------------------------------------------------
// Stored as JSON in provenance so it serializes with the scene and
// survives save/load, undo and journal replay like beauty records.
json default_viewport(const Scene& s) {
    double lo[3], hi[3];
    json target = {0.0, 0.0, 0.0};
    double dist = 6.0;
    if (scene_bounds(s, lo, hi)) {
        target = {(lo[0] + hi[0]) / 2, (lo[1] + hi[1]) / 2, (lo[2] + hi[2]) / 2};
        double diag = std::sqrt(std::pow(hi[0] - lo[0], 2) + std::pow(hi[1] - lo[1], 2) +
                                std::pow(hi[2] - lo[2], 2));
        dist = std::max(1.0, diag * 1.6);
    }
    return {{"target", target},
            {"azimuth_deg", 35.0},
            {"elevation_deg", 20.0},
            {"distance", dist},
            {"fov_deg", 45.0},
            {"lens", "contour"},
            {"saved_views", json::object()}};
}
json& viewport(Scene& s) {
    json& v = s.provenance.viewport;
    if (!v.is_object() || !v.contains("target")) v = default_viewport(s);
    return v;
}
json viewport_ro(const Scene& s) {
    if (s.provenance.viewport.is_object() && s.provenance.viewport.contains("target"))
        return s.provenance.viewport;
    return default_viewport(s);
}
void clamp_view(json& v) {
    v["elevation_deg"] = std::max(-89.0, std::min(89.0, v.value("elevation_deg", 20.0)));
    v["distance"] = std::max(0.01, std::min(1e6, v.value("distance", 6.0)));
    v["fov_deg"] = std::max(5.0, std::min(150.0, v.value("fov_deg", 45.0)));
    double az = std::fmod(v.value("azimuth_deg", 0.0), 360.0);
    if (az < 0) az += 360.0;
    v["azimuth_deg"] = az;
}
LensResult view_result(const std::string& op_name, const json& v, json extra = json::object()) {
    LensResult r;
    r.message = op_name + ": azimuth " + std::to_string(v.value("azimuth_deg", 0.0)) +
                " elevation " + std::to_string(v.value("elevation_deg", 0.0)) +
                " distance " + std::to_string(v.value("distance", 0.0)) + " lens " +
                v.value("lens", std::string("contour"));
    r.data = {{"viewport", v}};
    for (auto it = extra.begin(); it != extra.end(); ++it) r.data[it.key()] = it.value();
    return r;
}

// --- measurement buffers ----------------------------------------------------
struct Buffers {
    int w = 0, h = 0;
    std::vector<double> depth;      // distance along view forward; -1 = empty
    std::vector<double> back_depth; // farthest surface (thickness lens)
    std::vector<Vec3> normal;
    std::vector<Vec3> world;
    std::vector<Vec2> uv;
    std::vector<int> node;     // node index or -1
    std::vector<int> face;     // triangulated face index in mesh
    std::vector<int> material; // material index or -1
    std::vector<char> has_uv;
    json camera;
};

struct CamBasis {
    Vec3 pos, fwd, right, up;
    double tan_half = 0.4;
};
CamBasis cam_basis(const json& v) {
    double az = v.value("azimuth_deg", 35.0) * kPi / 180.0;
    double el = v.value("elevation_deg", 20.0) * kPi / 180.0;
    double dist = v.value("distance", 6.0);
    Vec3 target{0, 0, 0};
    if (v.contains("target") && v["target"].is_array() && v["target"].size() >= 3)
        target = {static_cast<float>(v["target"][0].get<double>()),
                  static_cast<float>(v["target"][1].get<double>()),
                  static_cast<float>(v["target"][2].get<double>())};
    Vec3 dir{static_cast<float>(std::cos(el) * std::sin(az)),
             static_cast<float>(std::sin(el)),
             static_cast<float>(std::cos(el) * std::cos(az))};
    CamBasis c;
    c.pos = target + dir * static_cast<float>(dist);
    c.fwd = normalize(target - c.pos);
    c.right = normalize(cross(c.fwd, Vec3{0, 1, 0}));
    if (length(c.right) < 1e-6f) c.right = {1, 0, 0};
    c.up = cross(c.right, c.fwd);
    c.tan_half = std::tan(v.value("fov_deg", 45.0) * kPi / 360.0);
    return c;
}

// Rasterise every mesh node into measurement buffers. This is the
// pixel-code core: every pixel knows its depth, normal, uv, world
// position and exactly which node/face/material placed it.
Buffers rasterise(const Scene& s, const json& view, int w, int h) {
    Buffers b;
    b.w = w;
    b.h = h;
    size_t n = static_cast<size_t>(w) * h;
    b.depth.assign(n, -1);
    b.back_depth.assign(n, -1);
    b.normal.assign(n, Vec3{0, 0, 0});
    b.world.assign(n, Vec3{0, 0, 0});
    b.uv.assign(n, Vec2{0, 0});
    b.node.assign(n, -1);
    b.face.assign(n, -1);
    b.material.assign(n, -1);
    b.has_uv.assign(n, 0);
    b.camera = view;
    CamBasis cam = cam_basis(view);
    double aspect = static_cast<double>(w) / h;

    for (int ni : mesh_nodes(s)) {
        const Node& node = s.nodes[static_cast<size_t>(ni)];
        const Mesh& m = s.meshes[static_cast<size_t>(node.mesh)];
        Mat4 wm = s.world_matrix(ni);
        // Triangulate in fan order; corner_attr is 3 per triangle.
        int tri = 0;
        for (const Face& f : m.faces) {
            for (size_t k = 1; k + 1 < f.v.size(); ++k, ++tri) {
                uint32_t idx[3] = {f.v[0], f.v[k], f.v[k + 1]};
                Vec3 wp[3];
                bool bad = false;
                for (int c = 0; c < 3; ++c) {
                    if (idx[c] >= m.positions.size()) { bad = true; break; }
                    wp[c] = transform_point(wm, m.positions[idx[c]]);
                }
                if (bad) continue;
                Vec3 fn = normalize(cross(wp[1] - wp[0], wp[2] - wp[0]));
                double sx[3], sy[3], dep[3];
                bool behind = false;
                for (int c = 0; c < 3; ++c) {
                    Vec3 rel = wp[c] - cam.pos;
                    dep[c] = dot(rel, cam.fwd);
                    if (dep[c] <= 1e-6) { behind = true; break; }
                    sx[c] = (dot(rel, cam.right) / (dep[c] * cam.tan_half * aspect) * 0.5 + 0.5) * w;
                    sy[c] = (0.5 - dot(rel, cam.up) / (dep[c] * cam.tan_half) * 0.5) * h;
                }
                if (behind) continue;
                double minx = std::max(0.0, std::floor(std::min({sx[0], sx[1], sx[2]})));
                double maxx = std::min(w - 1.0, std::ceil(std::max({sx[0], sx[1], sx[2]})));
                double miny = std::max(0.0, std::floor(std::min({sy[0], sy[1], sy[2]})));
                double maxy = std::min(h - 1.0, std::ceil(std::max({sy[0], sy[1], sy[2]})));
                double denom = (sy[1] - sy[2]) * (sx[0] - sx[2]) +
                               (sx[2] - sx[1]) * (sy[0] - sy[2]);
                if (std::abs(denom) < 1e-12) continue;
                for (int y = static_cast<int>(miny); y <= static_cast<int>(maxy); ++y)
                    for (int x = static_cast<int>(minx); x <= static_cast<int>(maxx); ++x) {
                        double px = x + 0.5, py = y + 0.5;
                        double l0 = ((sy[1] - sy[2]) * (px - sx[2]) +
                                     (sx[2] - sx[1]) * (py - sy[2])) / denom;
                        double l1 = ((sy[2] - sy[0]) * (px - sx[2]) +
                                     (sx[0] - sx[2]) * (py - sy[2])) / denom;
                        double l2 = 1 - l0 - l1;
                        if (l0 < 0 || l1 < 0 || l2 < 0) continue;
                        // Perspective-correct interpolation via 1/depth.
                        double iw = l0 / dep[0] + l1 / dep[1] + l2 / dep[2];
                        double d = 1.0 / iw;
                        double w0 = l0 / dep[0] * d, w1 = l1 / dep[1] * d,
                               w2 = l2 / dep[2] * d;
                        size_t pi = static_cast<size_t>(y) * w + x;
                        if (d > b.back_depth[pi]) b.back_depth[pi] = d;
                        if (b.depth[pi] >= 0 && d >= b.depth[pi]) continue;
                        b.depth[pi] = d;
                        b.node[pi] = ni;
                        b.face[pi] = tri;
                        b.material[pi] = node.material;
                        b.world[pi] = wp[0] * static_cast<float>(w0) +
                                      wp[1] * static_cast<float>(w1) +
                                      wp[2] * static_cast<float>(w2);
                        Vec3 nrm = fn;
                        Vec2 uv{0, 0};
                        bool huv = false;
                        if (m.corner_attr.size() >= static_cast<size_t>(tri) * 3 + 3) {
                            const CornerAttr* ca = &m.corner_attr[static_cast<size_t>(tri) * 3];
                            if (ca[0].has_normal && ca[1].has_normal && ca[2].has_normal)
                                nrm = normalize(ca[0].n * static_cast<float>(w0) +
                                                ca[1].n * static_cast<float>(w1) +
                                                ca[2].n * static_cast<float>(w2));
                            if (ca[0].has_uv && ca[1].has_uv && ca[2].has_uv) {
                                uv = {static_cast<float>(ca[0].uv.x * w0 + ca[1].uv.x * w1 +
                                                         ca[2].uv.x * w2),
                                      static_cast<float>(ca[0].uv.y * w0 + ca[1].uv.y * w1 +
                                                         ca[2].uv.y * w2)};
                                huv = true;
                            }
                        }
                        b.normal[pi] = nrm;
                        b.uv[pi] = uv;
                        b.has_uv[pi] = huv ? 1 : 0;
                    }
            }
        }
    }
    return b;
}

std::string fnv_hex(const std::vector<uint8_t>& bytes) {
    uint64_t h = 1469598103934665603ULL;
    for (uint8_t c : bytes) { h ^= c; h *= 1099511628211ULL; }
    char buf[32];
    std::snprintf(buf, sizeof buf, "fnv1a:%016llx",
                  static_cast<unsigned long long>(h));
    return buf;
}

struct LensFrame {
    Buffers b;
    Preview img;
    json view;
    int covered = 0;
};

// Common lens entry: resolve view (op overrides merge over stored
// viewport without persisting), rasterise, prepare image canvas.
bool lens_frame(Scene& s, const json& op, const char* lens_name, LensFrame& fr,
                std::string& err) {
    if (mesh_nodes(s).empty()) {
        err = std::string(lens_name) + ": no mesh geometry in the scene";
        return false;
    }
    fr.view = viewport_ro(s);
    for (const char* k : {"azimuth_deg", "elevation_deg", "distance", "fov_deg"})
        if (op.contains(k) && op[k].is_number()) fr.view[k] = op[k];
    if (op.contains("target") && op["target"].is_array()) fr.view["target"] = op["target"];
    if (op.contains("preset") && op["preset"].is_string()) {
        std::string p = op["preset"].get<std::string>();
        if (p == "front") { fr.view["azimuth_deg"] = 0.0; fr.view["elevation_deg"] = 0.0; }
        else if (p == "side") { fr.view["azimuth_deg"] = 90.0; fr.view["elevation_deg"] = 0.0; }
        else if (p == "back") { fr.view["azimuth_deg"] = 180.0; fr.view["elevation_deg"] = 0.0; }
        else if (p == "top") { fr.view["azimuth_deg"] = 0.0; fr.view["elevation_deg"] = 89.0; }
        else if (p == "three_quarter") { fr.view["azimuth_deg"] = 35.0; fr.view["elevation_deg"] = 20.0; }
        else { err = std::string(lens_name) + ": unknown preset '" + p + "'"; return false; }
    }
    clamp_view(fr.view);
    int w = static_cast<int>(num(op, "width", 256));
    int h = static_cast<int>(num(op, "height", 256));
    w = std::max(16, std::min(2048, w));
    h = std::max(16, std::min(2048, h));
    fr.b = rasterise(s, fr.view, w, h);
    fr.img.w = w;
    fr.img.h = h;
    fr.img.rgba.assign(static_cast<size_t>(w) * h * 4, 0);
    for (size_t i = 0; i < fr.b.depth.size(); ++i) {
        fr.img.rgba[i * 4 + 3] = 255;
        if (fr.b.depth[i] >= 0) ++fr.covered;
    }
    return true;
}

void set_px(Preview& img, size_t i, int r, int g, int b) {
    img.rgba[i * 4] = static_cast<uint8_t>(std::max(0, std::min(255, r)));
    img.rgba[i * 4 + 1] = static_cast<uint8_t>(std::max(0, std::min(255, g)));
    img.rgba[i * 4 + 2] = static_cast<uint8_t>(std::max(0, std::min(255, b)));
    img.rgba[i * 4 + 3] = 255;
}

// Finish a lens: write PNG when path given, hash always, record in
// provenance when storing, set active lens in viewport.
LensResult lens_finish(Scene& s, const json& op, const char* lens_name, LensFrame& fr,
                       json measurements, json missing = json::array()) {
    LensResult r;
    std::string path = str(op, "path");
    std::string hash = fnv_hex(fr.img.rgba);
    if (!path.empty()) {
        std::string err;
        if (!write_png(fr.img, path, err)) return fail(std::string(lens_name) + ": " + err);
    }
    r.data = {{"lens", lens_name},
              {"width", fr.img.w},
              {"height", fr.img.h},
              {"covered_pixels", fr.covered},
              {"coverage_fraction",
               (fr.img.w > 0 && fr.img.h > 0) ? static_cast<double>(fr.covered) / (fr.img.w * fr.img.h) : 0},
              {"image_hash", hash},
              {"camera", fr.view},
              {"measurements", measurements},
              {"missing_data", missing}};
    if (!path.empty()) r.data["path"] = path;
    if (store_wanted(op)) {
        json& v = viewport(s);
        v["lens"] = lens_name;
        json& arr = s.provenance.lens_records;
        if (!arr.is_array()) arr = json::array();
        json rec = {{"index", static_cast<int>(arr.size())},
                    {"lens", lens_name},
                    {"camera", fr.view},
                    {"image_hash", hash},
                    {"measurements", measurements},
                    {"missing_data", missing}};
        arr.push_back(rec);
        r.data["record_index"] = rec["index"];
    }
    r.message = std::string(lens_name) + ": " + std::to_string(fr.covered) + " covered px, " +
                hash;
    return r;
}

double depth_range(const Buffers& b, double& lo, double& hi) {
    lo = 1e30; hi = -1e30;
    for (double d : b.depth)
        if (d >= 0) { lo = std::min(lo, d); hi = std::max(hi, d); }
    return hi >= lo ? hi - lo : 0;
}
// Adjacent-pixel normal discontinuity (radians) at pixel i vs right/down.
double normal_jump(const Buffers& b, int x, int y) {
    size_t i = static_cast<size_t>(y) * b.w + x;
    if (b.depth[i] < 0) return 0;
    double worst = 0;
    const int dx[2] = {1, 0}, dy[2] = {0, 1};
    for (int k = 0; k < 2; ++k) {
        int nx = x + dx[k], ny = y + dy[k];
        if (nx >= b.w || ny >= b.h) continue;
        size_t j = static_cast<size_t>(ny) * b.w + nx;
        if (b.depth[j] < 0) continue;
        double c = std::max(-1.0, std::min(1.0, static_cast<double>(dot(b.normal[i], b.normal[j]))));
        worst = std::max(worst, std::acos(c));
    }
    return worst;
}

}  // namespace

// --- live camera ------------------------------------------------------------

LensResult view_orbit_op(Scene& s, const json& op) {
    json& v = viewport(s);
    v["azimuth_deg"] = v.value("azimuth_deg", 35.0) + num(op, "azimuth_deg", num(op, "d_azimuth", 15.0));
    v["elevation_deg"] = v.value("elevation_deg", 20.0) + num(op, "elevation_deg", num(op, "d_elevation", 0.0));
    clamp_view(v);
    return view_result("view_orbit", v);
}
LensResult view_spin_op(Scene& s, const json& op) {
    json& v = viewport(s);
    v["azimuth_deg"] = v.value("azimuth_deg", 35.0) + num(op, "degrees", 45.0);
    clamp_view(v);
    return view_result("view_spin", v);
}
LensResult view_pan_op(Scene& s, const json& op) {
    json& v = viewport(s);
    CamBasis cam = cam_basis(v);
    double scale = v.value("distance", 6.0) * 0.01;
    Vec3 delta = cam.right * static_cast<float>(num(op, "dx", 0) * scale) +
                 cam.up * static_cast<float>(num(op, "dy", 0) * scale);
    json t = v["target"];
    v["target"] = {t[0].get<double>() + delta.x, t[1].get<double>() + delta.y,
                   t[2].get<double>() + delta.z};
    return view_result("view_pan", v);
}
LensResult view_zoom_op(Scene& s, const json& op) {
    json& v = viewport(s);
    if (op.contains("distance") && op["distance"].is_number())
        v["distance"] = op["distance"].get<double>();
    else
        v["distance"] = v.value("distance", 6.0) * num(op, "factor", 0.8);
    if (op.contains("fov_deg") && op["fov_deg"].is_number()) v["fov_deg"] = op["fov_deg"];
    clamp_view(v);
    return view_result("view_zoom", v);
}
LensResult view_preset_op(Scene& s, const json& op) {
    std::string p = str(op, "preset", str(op, "name", "three_quarter"));
    json& v = viewport(s);
    if (p == "front") { v["azimuth_deg"] = 0.0; v["elevation_deg"] = 0.0; }
    else if (p == "side") { v["azimuth_deg"] = 90.0; v["elevation_deg"] = 0.0; }
    else if (p == "back") { v["azimuth_deg"] = 180.0; v["elevation_deg"] = 0.0; }
    else if (p == "top") { v["azimuth_deg"] = 0.0; v["elevation_deg"] = 89.0; }
    else if (p == "three_quarter") { v["azimuth_deg"] = 35.0; v["elevation_deg"] = 20.0; }
    else return fail("view_preset: unknown preset '" + p +
                     "' (front|side|back|top|three_quarter)");
    clamp_view(v);
    return view_result("view_preset", v, {{"preset", p}});
}
LensResult view_save_op(Scene& s, const json& op) {
    std::string name = str(op, "name");
    if (name.empty()) return fail("view_save: 'name' is required");
    json& v = viewport(s);
    if (!v.contains("saved_views") || !v["saved_views"].is_object())
        v["saved_views"] = json::object();
    json saved = v;
    saved.erase("saved_views");
    v["saved_views"][name] = saved;
    return view_result("view_save", v, {{"saved", name}});
}
LensResult view_recall_op(Scene& s, const json& op) {
    std::string name = str(op, "name");
    json& v = viewport(s);
    if (!v.contains("saved_views") || !v["saved_views"].contains(name))
        return fail("view_recall: no saved view named '" + name + "'");
    json saved_views = v["saved_views"];
    v = v["saved_views"][name];
    v["saved_views"] = saved_views;
    clamp_view(v);
    return view_result("view_recall", v, {{"recalled", name}});
}
LensResult view_focus_op(Scene& s, const json& op) {
    std::string name = str(op, "target", str(op, "name"));
    int ni = name.empty() ? -1 : s.find_node(name);
    if (ni < 0 || s.nodes[static_cast<size_t>(ni)].mesh < 0)
        return fail("view_focus: no mesh node named '" + name + "'");
    const Mesh& m = s.meshes[static_cast<size_t>(s.nodes[static_cast<size_t>(ni)].mesh)];
    Mat4 wm = s.world_matrix(ni);
    double lo[3] = {1e30, 1e30, 1e30}, hi[3] = {-1e30, -1e30, -1e30};
    for (const Vec3& p : m.positions) {
        Vec3 wp = transform_point(wm, p);
        const double c[3] = {wp.x, wp.y, wp.z};
        for (int a = 0; a < 3; ++a) { lo[a] = std::min(lo[a], c[a]); hi[a] = std::max(hi[a], c[a]); }
    }
    json& v = viewport(s);
    v["target"] = {(lo[0] + hi[0]) / 2, (lo[1] + hi[1]) / 2, (lo[2] + hi[2]) / 2};
    double diag = std::sqrt(std::pow(hi[0] - lo[0], 2) + std::pow(hi[1] - lo[1], 2) +
                            std::pow(hi[2] - lo[2], 2));
    v["distance"] = std::max(0.1, diag * 1.6);
    clamp_view(v);
    return view_result("view_focus", v, {{"focused", name}, {"part_diagonal", diag}});
}
LensResult view_turntable_op(Scene& s, const json& op) {
    // Scrub: set azimuth from a 0..1 turntable position (or degrees),
    // returning the frame index within a full turn at `frames` steps.
    json& v = viewport(s);
    int frames = std::max(1, static_cast<int>(num(op, "frames", 36)));
    double t = num(op, "t", -1);
    if (t >= 0) v["azimuth_deg"] = std::fmod(t, 1.0) * 360.0;
    else v["azimuth_deg"] = v.value("azimuth_deg", 0.0) + 360.0 / frames;
    clamp_view(v);
    int frame = static_cast<int>(std::floor(v.value("azimuth_deg", 0.0) / 360.0 * frames)) % frames;
    return view_result("view_turntable", v, {{"frame", frame}, {"frames", frames}});
}
LensResult view_state_op(Scene& s, const json& op) {
    (void)op;
    json v = viewport_ro(s);
    json extra = {{"lens_records", s.provenance.lens_records.is_array()
                                        ? static_cast<int>(s.provenance.lens_records.size())
                                        : 0}};
    return view_result("view_state", v, extra);
}

// --- lenses -----------------------------------------------------------------

LensResult lens_contour_op(Scene& s, const json& op) {
    LensFrame fr;
    std::string err;
    if (!lens_frame(s, op, "lens_contour", fr, err)) return fail(err);
    double lo, hi;
    double range = depth_range(fr.b, lo, hi);
    int bands = std::max(2, std::min(64, static_cast<int>(num(op, "bands", 12))));
    double jump_thresh = num(op, "flow_break_deg", 35.0) * kPi / 180.0;
    int contour_px = 0, silhouette_px = 0, flow_break_px = 0;
    for (int y = 0; y < fr.b.h; ++y)
        for (int x = 0; x < fr.b.w; ++x) {
            size_t i = static_cast<size_t>(y) * fr.b.w + x;
            if (fr.b.depth[i] < 0) { set_px(fr.img, i, 24, 24, 28); continue; }
            double t = range > 0 ? (fr.b.depth[i] - lo) / range : 0;
            int band = static_cast<int>(t * bands);
            bool edge = false, sil = false;
            const int dx[2] = {1, 0}, dy[2] = {0, 1};
            for (int k = 0; k < 2; ++k) {
                int nx = x + dx[k], ny = y + dy[k];
                if (nx >= fr.b.w || ny >= fr.b.h) { sil = true; continue; }
                size_t j = static_cast<size_t>(ny) * fr.b.w + nx;
                if (fr.b.depth[j] < 0) sil = true;
                else if (range > 0 &&
                         static_cast<int>((fr.b.depth[j] - lo) / range * bands) != band)
                    edge = true;
            }
            double jump = normal_jump(fr.b, x, y);
            bool flow_break = jump > jump_thresh;
            if (flow_break) ++flow_break_px;
            if (sil) ++silhouette_px;
            if (edge || sil) ++contour_px;
            if (flow_break) set_px(fr.img, i, 255, 40, 40);
            else if (sil) set_px(fr.img, i, 255, 220, 60);
            else if (edge) set_px(fr.img, i, 240, 240, 240);
            else {
                int g = 60 + static_cast<int>(120 * (1 - t));
                set_px(fr.img, i, g / 2, g, g);
            }
        }
    json meas = {{"bands", bands},
                 {"depth_min", lo}, {"depth_max", hi},
                 {"contour_pixels", contour_px},
                 {"silhouette_pixels", silhouette_px},
                 {"flow_break_pixels", flow_break_px},
                 {"flow_break_fraction", fr.covered ? static_cast<double>(flow_break_px) / fr.covered : 0},
                 {"flow_break_threshold_deg", jump_thresh * 180.0 / kPi},
                 {"formula", "iso-depth bands over measured depth range; flow break = "
                             "adjacent-pixel normal jump above threshold (red)"}};
    return lens_finish(s, op, "lens_contour", fr, meas);
}

LensResult lens_depth_op(Scene& s, const json& op) {
    LensFrame fr;
    std::string err;
    if (!lens_frame(s, op, "lens_depth", fr, err)) return fail(err);
    double lo, hi;
    double range = depth_range(fr.b, lo, hi);
    double sum = 0;
    json hist = json::array();
    int bins[8] = {0};
    for (size_t i = 0; i < fr.b.depth.size(); ++i) {
        if (fr.b.depth[i] < 0) { set_px(fr.img, i, 16, 16, 20); continue; }
        double t = range > 0 ? (fr.b.depth[i] - lo) / range : 0;
        sum += fr.b.depth[i];
        bins[std::min(7, static_cast<int>(t * 8))]++;
        int g = static_cast<int>(255 * (1 - t));
        set_px(fr.img, i, g, g, g);
    }
    for (int b : bins) hist.push_back(b);
    json meas = {{"depth_min", lo}, {"depth_max", hi}, {"depth_range", range},
                 {"depth_mean", fr.covered ? sum / fr.covered : 0},
                 {"histogram_8", hist},
                 {"formula", "per-pixel distance along view forward from camera; "
                             "near = bright"}};
    return lens_finish(s, op, "lens_depth", fr, meas);
}

LensResult lens_linework_op(Scene& s, const json& op) {
    LensFrame fr;
    std::string err;
    if (!lens_frame(s, op, "lens_linework", fr, err)) return fail(err);
    double sharp_thresh = num(op, "sharp_deg", 60.0) * kPi / 180.0;
    int edge_px = 0, sharp_px = 0, part_px = 0;
    for (int y = 0; y < fr.b.h; ++y)
        for (int x = 0; x < fr.b.w; ++x) {
            size_t i = static_cast<size_t>(y) * fr.b.w + x;
            if (fr.b.depth[i] < 0) { set_px(fr.img, i, 245, 245, 245); continue; }
            bool edge = false, part = false;
            const int dx[2] = {1, 0}, dy[2] = {0, 1};
            for (int k = 0; k < 2; ++k) {
                int nx = x + dx[k], ny = y + dy[k];
                if (nx >= fr.b.w || ny >= fr.b.h) { edge = true; continue; }
                size_t j = static_cast<size_t>(ny) * fr.b.w + nx;
                if (fr.b.depth[j] < 0) edge = true;
                else {
                    if (fr.b.face[j] != fr.b.face[i] || fr.b.node[j] != fr.b.node[i]) edge = true;
                    if (fr.b.node[j] != fr.b.node[i]) part = true;
                }
            }
            bool sharp = normal_jump(fr.b, x, y) > sharp_thresh;
            if (edge) ++edge_px;
            if (sharp) ++sharp_px;
            if (part) ++part_px;
            if (sharp) set_px(fr.img, i, 220, 30, 30);
            else if (part) set_px(fr.img, i, 30, 80, 220);
            else if (edge) set_px(fr.img, i, 40, 40, 40);
            else set_px(fr.img, i, 210, 215, 220);
        }
    json meas = {{"edge_pixels", edge_px},
                 {"sharp_edge_pixels", sharp_px},
                 {"part_boundary_pixels", part_px},
                 {"sharp_threshold_deg", sharp_thresh * 180.0 / kPi},
                 {"formula", "face/node id changes in the id buffers; sharp = adjacent "
                             "normal jump above threshold (red), part boundary blue"}};
    return lens_finish(s, op, "lens_linework", fr, meas);
}

LensResult lens_normal_op(Scene& s, const json& op) {
    LensFrame fr;
    std::string err;
    if (!lens_frame(s, op, "lens_normal", fr, err)) return fail(err);
    double jump_thresh = num(op, "discontinuity_deg", 35.0) * kPi / 180.0;
    int disc_px = 0;
    Vec3 mean{0, 0, 0};
    for (int y = 0; y < fr.b.h; ++y)
        for (int x = 0; x < fr.b.w; ++x) {
            size_t i = static_cast<size_t>(y) * fr.b.w + x;
            if (fr.b.depth[i] < 0) { set_px(fr.img, i, 0, 0, 0); continue; }
            Vec3 n = fr.b.normal[i];
            mean += n;
            if (normal_jump(fr.b, x, y) > jump_thresh) ++disc_px;
            set_px(fr.img, i, static_cast<int>((n.x * 0.5 + 0.5) * 255),
                   static_cast<int>((n.y * 0.5 + 0.5) * 255),
                   static_cast<int>((n.z * 0.5 + 0.5) * 255));
        }
    if (fr.covered) mean = mean / static_cast<float>(fr.covered);
    json meas = {{"mean_normal", {mean.x, mean.y, mean.z}},
                 {"discontinuity_pixels", disc_px},
                 {"discontinuity_fraction", fr.covered ? static_cast<double>(disc_px) / fr.covered : 0},
                 {"discontinuity_threshold_deg", jump_thresh * 180.0 / kPi},
                 {"formula", "world normal mapped rgb=(n*0.5+0.5); discontinuity = "
                             "adjacent normal jump above threshold"}};
    return lens_finish(s, op, "lens_normal", fr, meas);
}

LensResult lens_uv_op(Scene& s, const json& op) {
    LensFrame fr;
    std::string err;
    if (!lens_frame(s, op, "lens_uv", fr, err)) return fail(err);
    json missing = json::array();
    std::set<int> no_uv_nodes;
    int uv_px = 0;
    double stretch_sum = 0, stretch_max = 0;
    int stretch_n = 0;
    for (int y = 0; y < fr.b.h; ++y)
        for (int x = 0; x < fr.b.w; ++x) {
            size_t i = static_cast<size_t>(y) * fr.b.w + x;
            if (fr.b.depth[i] < 0) { set_px(fr.img, i, 20, 20, 24); continue; }
            if (!fr.b.has_uv[i]) {
                no_uv_nodes.insert(fr.b.node[i]);
                set_px(fr.img, i, 200, 40, 200);
                continue;
            }
            ++uv_px;
            // Stretch: uv change per world-unit change to right neighbour.
            double stretch = 0;
            if (x + 1 < fr.b.w) {
                size_t j = i + 1;
                if (fr.b.depth[j] >= 0 && fr.b.has_uv[j] && fr.b.node[j] == fr.b.node[i]) {
                    double duv = std::hypot(fr.b.uv[j].x - fr.b.uv[i].x,
                                            fr.b.uv[j].y - fr.b.uv[i].y);
                    double dw = length(fr.b.world[j] - fr.b.world[i]);
                    if (dw > 1e-9) { stretch = duv / dw; stretch_sum += stretch; ++stretch_n; stretch_max = std::max(stretch_max, stretch); }
                }
            }
            int check = (static_cast<int>(std::floor(fr.b.uv[i].x * 8)) +
                         static_cast<int>(std::floor(fr.b.uv[i].y * 8))) % 2;
            int base = check ? 230 : 90;
            int heat = static_cast<int>(std::min(255.0, stretch * 60));
            set_px(fr.img, i, std::max(base, heat), base, base);
        }
    for (int ni : no_uv_nodes)
        missing.push_back("mesh '" + s.nodes[static_cast<size_t>(ni)].name +
                          "' has no UVs (magenta); uv stretch unmeasurable there");
    json meas = {{"uv_pixels", uv_px},
                 {"uv_coverage_fraction", fr.covered ? static_cast<double>(uv_px) / fr.covered : 0},
                 {"stretch_mean_uv_per_world", stretch_n ? stretch_sum / stretch_n : 0},
                 {"stretch_max_uv_per_world", stretch_max},
                 {"formula", "checker at 8 cells per uv unit; stretch = |dUV|/|dWorld| "
                             "between adjacent pixels, red heat"}};
    return lens_finish(s, op, "lens_uv", fr, meas, missing);
}

LensResult lens_material_op(Scene& s, const json& op) {
    std::string channel = str(op, "channel", "albedo");
    if (channel != "albedo" && channel != "roughness" && channel != "occlusion" &&
        channel != "emissive" && channel != "metallic")
        return fail("lens_material: unknown channel '" + channel +
                    "' (albedo|roughness|occlusion|emissive|metallic)");
    LensFrame fr;
    std::string err;
    if (!lens_frame(s, op, "lens_material", fr, err)) return fail(err);
    json missing = json::array();
    std::map<int, int> per_material;
    std::set<int> no_tex;
    double sum = 0;
    for (size_t i = 0; i < fr.b.depth.size(); ++i) {
        if (fr.b.depth[i] < 0) { set_px(fr.img, i, 18, 18, 22); continue; }
        int mi = fr.b.material[i];
        per_material[mi]++;
        Material def;
        const Material& mat = (mi >= 0 && mi < static_cast<int>(s.materials.size()))
                                  ? s.materials[static_cast<size_t>(mi)] : def;
        if (channel == "albedo") {
            if (mat.tex_base_color < 0) no_tex.insert(mi);
            sum += (mat.albedo.x + mat.albedo.y + mat.albedo.z) / 3;
            set_px(fr.img, i, static_cast<int>(mat.albedo.x * 255),
                   static_cast<int>(mat.albedo.y * 255),
                   static_cast<int>(mat.albedo.z * 255));
        } else {
            double v = channel == "roughness" ? mat.roughness
                       : channel == "metallic" ? mat.metallic
                       : channel == "emissive" ? mat.emission
                                               : mat.occlusion_strength;
            int tex = channel == "roughness" || channel == "metallic"
                          ? mat.tex_metallic_roughness
                          : channel == "emissive" ? mat.tex_emissive : mat.tex_occlusion;
            if (tex < 0) no_tex.insert(mi);
            sum += v;
            int g = static_cast<int>(std::max(0.0, std::min(1.0, v)) * 255);
            set_px(fr.img, i, g, g, g);
        }
    }
    json rows = json::array();
    for (auto& kv : per_material) {
        std::string name = kv.first >= 0 && kv.first < static_cast<int>(s.materials.size())
                               ? s.materials[static_cast<size_t>(kv.first)].name
                               : "(default)";
        rows.push_back({{"material", name}, {"pixels", kv.second}});
        if (no_tex.count(kv.first))
            missing.push_back("material '" + name + "' has no " + channel +
                              " texture; flat material value shown");
    }
    json meas = {{"channel", channel},
                 {"channel_mean", fr.covered ? sum / fr.covered : 0},
                 {"per_material", rows},
                 {"formula", "flat unshaded channel value per pixel from material-id "
                             "buffer; texture presence named, texel sampling is "
                             "lens_uv/render territory"}};
    return lens_finish(s, op, "lens_material", fr, meas, missing);
}

LensResult lens_section_op(Scene& s, const json& op) {
    std::string axis_name = str(op, "axis", "y");
    int axis = axis_name == "x" ? 0 : axis_name == "z" ? 2 : 1;
    if (axis_name != "x" && axis_name != "y" && axis_name != "z")
        return fail("lens_section: axis must be x|y|z");
    double lo3[3], hi3[3];
    if (!scene_bounds(s, lo3, hi3)) return fail("lens_section: no mesh geometry");
    double at = num(op, "at", (lo3[axis] + hi3[axis]) / 2);
    // Collect triangle-plane intersection segments in world space.
    struct Seg { double a[2], b[2]; };
    std::vector<Seg> segs;
    int u = (axis + 1) % 3, w = (axis + 2) % 3;
    for (int ni : mesh_nodes(s)) {
        const Mesh& m = s.meshes[static_cast<size_t>(s.nodes[static_cast<size_t>(ni)].mesh)];
        Mat4 wm = s.world_matrix(ni);
        for (const Face& f : m.faces)
            for (size_t k = 1; k + 1 < f.v.size(); ++k) {
                uint32_t idx[3] = {f.v[0], f.v[k], f.v[k + 1]};
                Vec3 wp[3];
                bool bad = false;
                for (int c = 0; c < 3; ++c) {
                    if (idx[c] >= m.positions.size()) { bad = true; break; }
                    wp[c] = transform_point(wm, m.positions[idx[c]]);
                }
                if (bad) continue;
                double pts[3][2];
                int np = 0;
                for (int e = 0; e < 3; ++e) {
                    Vec3 A = wp[e], B = wp[(e + 1) % 3];
                    double ca[3] = {A.x, A.y, A.z}, cb[3] = {B.x, B.y, B.z};
                    double da = ca[axis] - at, db = cb[axis] - at;
                    if ((da < 0 && db < 0) || (da > 0 && db > 0) || da == db) continue;
                    double t = da / (da - db);
                    if (np < 3) {
                        pts[np][0] = ca[u] + (cb[u] - ca[u]) * t;
                        pts[np][1] = ca[w] + (cb[w] - ca[w]) * t;
                        ++np;
                    }
                }
                if (np >= 2) segs.push_back({{pts[0][0], pts[0][1]}, {pts[1][0], pts[1][1]}});
            }
    }
    LensFrame fr;
    std::string err;
    if (!lens_frame(s, op, "lens_section", fr, err)) return fail(err);
    // Draw segments fitted to bounds in the section plane.
    double plo[2] = {lo3[u], lo3[w]}, phi[2] = {hi3[u], hi3[w]};
    double span = std::max(phi[0] - plo[0], phi[1] - plo[1]);
    if (span <= 0) span = 1;
    for (size_t i = 0; i < fr.img.rgba.size() / 4; ++i) set_px(fr.img, i, 24, 26, 32);
    double slo[2] = {1e30, 1e30}, shi[2] = {-1e30, -1e30};
    double perimeter = 0;
    auto plot = [&](double px, double py) {
        int x = static_cast<int>((px - plo[0]) / span * (fr.img.w - 1));
        int y = fr.img.h - 1 - static_cast<int>((py - plo[1]) / span * (fr.img.h - 1));
        if (x >= 0 && x < fr.img.w && y >= 0 && y < fr.img.h)
            set_px(fr.img, static_cast<size_t>(y) * fr.img.w + x, 255, 200, 60);
    };
    for (const Seg& sg : segs) {
        perimeter += std::hypot(sg.b[0] - sg.a[0], sg.b[1] - sg.a[1]);
        for (int c = 0; c < 2; ++c) {
            slo[c] = std::min({slo[c], sg.a[c], sg.b[c]});
            shi[c] = std::max({shi[c], sg.a[c], sg.b[c]});
        }
        int steps = 64;
        for (int t = 0; t <= steps; ++t)
            plot(sg.a[0] + (sg.b[0] - sg.a[0]) * t / steps,
                 sg.a[1] + (sg.b[1] - sg.a[1]) * t / steps);
    }
    json missing = json::array();
    if (segs.empty())
        missing.push_back("section plane at " + axis_name + "=" + std::to_string(at) +
                          " intersects no geometry");
    json meas = {{"axis", axis_name}, {"at", at},
                 {"segments", static_cast<int>(segs.size())},
                 {"perimeter", perimeter},
                 {"section_width", segs.empty() ? 0 : shi[0] - slo[0]},
                 {"section_height", segs.empty() ? 0 : shi[1] - slo[1]},
                 {"formula", "exact triangle-plane intersection segments; width/height "
                             "are section extents in the plane axes"}};
    if (op.contains("observations") && op["observations"].is_object() && !segs.empty()) {
        json rows = json::array();
        double measured_ratio = (shi[1] - slo[1]) > 0
                                    ? (shi[0] - slo[0]) / (shi[1] - slo[1]) : 0;
        if (op["observations"].contains("width_height_ratio")) {
            double target = op["observations"]["width_height_ratio"].get<double>();
            rows.push_back({{"ratio", "width_height_ratio"},
                            {"measured", measured_ratio},
                            {"target", target},
                            {"relative_error", target != 0
                                                   ? std::abs(measured_ratio - target) / std::abs(target)
                                                   : 0}});
        }
        meas["observation_rows"] = rows;
    }
    return lens_finish(s, op, "lens_section", fr, meas, missing);
}

LensResult lens_ghost_op(Scene& s, const json& op) {
    std::string ref_path = str(op, "reference", str(op, "path_ref"));
    if (ref_path.empty())
        return fail("lens_ghost: 'reference' PNG path is required (no reference, "
                    "no ghost — named refusal, not a blank image)");
    std::ifstream f(ref_path, std::ios::binary);
    if (!f) return fail("lens_ghost: cannot open reference '" + ref_path + "'");
    std::vector<uint8_t> bytes((std::istreambuf_iterator<char>(f)),
                               std::istreambuf_iterator<char>());
    int rw = 0, rh = 0;
    std::vector<uint8_t> rgba;
    std::string derr;
    if (!decode_png_rgba(bytes, rw, rh, rgba, derr))
        return fail("lens_ghost: reference decode failed: " + derr);
    LensFrame fr;
    std::string err;
    if (!lens_frame(s, op, "lens_ghost", fr, err)) return fail(err);
    // Segment reference: background = corner pixel colour; foreground
    // differs by > threshold (same convention as beauty_critique).
    double thresh = num(op, "segment_threshold", 0.08);
    int inter = 0, uni = 0, only_model = 0, only_ref = 0;
    for (int y = 0; y < fr.b.h; ++y)
        for (int x = 0; x < fr.b.w; ++x) {
            size_t i = static_cast<size_t>(y) * fr.b.w + x;
            int rx = x * rw / fr.b.w, ry = y * rh / fr.b.h;
            size_t ri = (static_cast<size_t>(ry) * rw + rx) * 4;
            double dr = std::abs(rgba[ri] - rgba[0]) / 255.0;
            double dg = std::abs(rgba[ri + 1] - rgba[1]) / 255.0;
            double db = std::abs(rgba[ri + 2] - rgba[2]) / 255.0;
            bool ref_fg = (dr + dg + db) / 3 > thresh;
            bool model_fg = fr.b.depth[i] >= 0;
            if (model_fg && ref_fg) { ++inter; set_px(fr.img, i, 70, 200, 90); }
            else if (model_fg) { ++only_model; set_px(fr.img, i, 240, 160, 40); }
            else if (ref_fg) { ++only_ref; set_px(fr.img, i, 60, 120, 240); }
            else set_px(fr.img, i, 22, 22, 26);
            if (model_fg || ref_fg) ++uni;
        }
    json meas = {{"reference", ref_path},
                 {"silhouette_iou", uni ? static_cast<double>(inter) / uni : 0},
                 {"intersection_pixels", inter},
                 {"only_model_pixels", only_model},
                 {"only_reference_pixels", only_ref},
                 {"formula", "model silhouette from depth buffer vs reference "
                             "segmented against its corner colour; green=both, "
                             "orange=model only, blue=reference only"}};
    return lens_finish(s, op, "lens_ghost", fr, meas);
}

LensResult lens_curvature_op(Scene& s, const json& op) {
    LensFrame fr;
    std::string err;
    if (!lens_frame(s, op, "lens_curvature", fr, err)) return fail(err);
    // Per-pixel curvature proxy: normal jump magnitude (radians per
    // pixel), exact from the normal buffer.
    double sum = 0, mx = 0;
    int hot = 0;
    double hot_thresh = num(op, "hot_deg", 30.0) * kPi / 180.0;
    for (int y = 0; y < fr.b.h; ++y)
        for (int x = 0; x < fr.b.w; ++x) {
            size_t i = static_cast<size_t>(y) * fr.b.w + x;
            if (fr.b.depth[i] < 0) { set_px(fr.img, i, 18, 18, 22); continue; }
            double j = normal_jump(fr.b, x, y);
            sum += j;
            mx = std::max(mx, j);
            if (j > hot_thresh) ++hot;
            double t = std::min(1.0, j / (kPi / 2));
            set_px(fr.img, i, static_cast<int>(255 * t),
                   static_cast<int>(200 * (1 - t)), static_cast<int>(120 * (1 - t)));
        }
    json meas = {{"curvature_mean_deg_per_px",
                  fr.covered ? sum / fr.covered * 180.0 / kPi : 0},
                 {"curvature_max_deg_per_px", mx * 180.0 / kPi},
                 {"hot_pixels", hot},
                 {"hot_threshold_deg", hot_thresh * 180.0 / kPi},
                 {"formula", "adjacent-pixel normal jump magnitude from the normal "
                             "buffer (screen-space curvature proxy, resolution-bound)"}};
    return lens_finish(s, op, "lens_curvature", fr, meas);
}

LensResult lens_thickness_op(Scene& s, const json& op) {
    LensFrame fr;
    std::string err;
    if (!lens_frame(s, op, "lens_thickness", fr, err)) return fail(err);
    double thin_thresh = num(op, "thin_below", 0.05);
    double sum = 0, mn = 1e30, mx = 0;
    int thin = 0, measured = 0;
    for (size_t i = 0; i < fr.b.depth.size(); ++i) {
        if (fr.b.depth[i] < 0) { set_px(fr.img, i, 18, 18, 22); continue; }
        double t = fr.b.back_depth[i] - fr.b.depth[i];
        ++measured;
        sum += t;
        mn = std::min(mn, t);
        mx = std::max(mx, t);
        if (t < thin_thresh) ++thin;
        double f = mx > 0 ? std::min(1.0, t / 2.0) : 0;
        if (t < thin_thresh) set_px(fr.img, i, 255, 40, 40);
        else set_px(fr.img, i, static_cast<int>(60 + 140 * f),
                    static_cast<int>(120 + 100 * f), 200);
    }
    json meas = {{"thickness_mean", measured ? sum / measured : 0},
                 {"thickness_min", measured ? mn : 0},
                 {"thickness_max", mx},
                 {"thin_pixels", thin},
                 {"thin_threshold", thin_thresh},
                 {"formula", "back_depth - front_depth along view rays (view-axis "
                             "solidity; oblique walls read thicker, named limit)"}};
    return lens_finish(s, op, "lens_thickness", fr, meas);
}

// --- pixel-code measurement ---------------------------------------------------

LensResult pixel_measure_op(Scene& s, const json& op) {
    LensFrame fr;
    std::string err;
    if (!lens_frame(s, op, "pixel_measure", fr, err)) return fail(err);
    double lo, hi;
    depth_range(fr.b, lo, hi);
    std::map<int, int> per_node;
    std::set<int> faces;
    int uv_px = 0;
    for (size_t i = 0; i < fr.b.depth.size(); ++i) {
        if (fr.b.depth[i] < 0) continue;
        per_node[fr.b.node[i]]++;
        faces.insert(fr.b.node[i] * 100000000 + fr.b.face[i]);
        if (fr.b.has_uv[i]) ++uv_px;
    }
    json rows = json::array();
    for (auto& kv : per_node)
        rows.push_back({{"node", s.nodes[static_cast<size_t>(kv.first)].name},
                        {"pixels", kv.second},
                        {"fraction", fr.covered ? static_cast<double>(kv.second) / fr.covered : 0}});
    LensResult r;
    r.data = {{"width", fr.img.w}, {"height", fr.img.h},
              {"covered_pixels", fr.covered},
              {"coverage_fraction", static_cast<double>(fr.covered) / (fr.img.w * fr.img.h)},
              {"depth_min", lo}, {"depth_max", hi},
              {"visible_faces", static_cast<int>(faces.size())},
              {"uv_pixels", uv_px},
              {"per_node", rows},
              {"camera", fr.view},
              {"formula", "exact counts over depth/normal/id/uv buffers; every pixel "
                          "traceable via pixel_pick"}};
    if (op.contains("x") && op.contains("y")) {
        int x = static_cast<int>(num(op, "x", 0)), y = static_cast<int>(num(op, "y", 0));
        json pick_op = op;
        pick_op["x"] = x; pick_op["y"] = y;
        LensResult p = pixel_pick_op(s, pick_op);
        r.data["sample"] = p.data;
    }
    r.message = "pixel_measure: " + std::to_string(fr.covered) + " covered px, " +
                std::to_string(faces.size()) + " visible faces";
    return r;
}

LensResult pixel_pick_op(Scene& s, const json& op) {
    LensFrame fr;
    std::string err;
    if (!lens_frame(s, op, "pixel_pick", fr, err)) return fail(err);
    int x = static_cast<int>(num(op, "x", fr.img.w / 2));
    int y = static_cast<int>(num(op, "y", fr.img.h / 2));
    if (x < 0 || x >= fr.img.w || y < 0 || y >= fr.img.h)
        return fail("pixel_pick: pixel (" + std::to_string(x) + "," + std::to_string(y) +
                    ") outside " + std::to_string(fr.img.w) + "x" +
                    std::to_string(fr.img.h) + " frame");
    size_t i = static_cast<size_t>(y) * fr.img.w + x;
    LensResult r;
    if (fr.b.depth[i] < 0) {
        r.data = {{"x", x}, {"y", y}, {"hit", false}, {"camera", fr.view}};
        r.message = "pixel_pick: background pixel, no geometry placed it";
        return r;
    }
    int ni = fr.b.node[i];
    std::string mat_name = "(default)";
    if (fr.b.material[i] >= 0 && fr.b.material[i] < static_cast<int>(s.materials.size()))
        mat_name = s.materials[static_cast<size_t>(fr.b.material[i])].name;
    r.data = {{"x", x}, {"y", y}, {"hit", true},
              {"node", s.nodes[static_cast<size_t>(ni)].name},
              {"mesh", s.meshes[static_cast<size_t>(s.nodes[static_cast<size_t>(ni)].mesh)].name},
              {"face", fr.b.face[i]},
              {"material", mat_name},
              {"depth", fr.b.depth[i]},
              {"world", {fr.b.world[i].x, fr.b.world[i].y, fr.b.world[i].z}},
              {"normal", {fr.b.normal[i].x, fr.b.normal[i].y, fr.b.normal[i].z}},
              {"has_uv", static_cast<bool>(fr.b.has_uv[i])},
              {"camera", fr.view}};
    if (fr.b.has_uv[i]) r.data["uv"] = {fr.b.uv[i].x, fr.b.uv[i].y};
    r.message = "pixel_pick: " + s.nodes[static_cast<size_t>(ni)].name + " face " +
                std::to_string(fr.b.face[i]) + " depth " + std::to_string(fr.b.depth[i]);
    return r;
}

}  // namespace kiln
