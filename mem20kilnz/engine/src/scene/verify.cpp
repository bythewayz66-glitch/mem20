// Family B — Self-verification (P13 slice 2, v3.0). See verify.hpp for
// the design and the stated limits (no vision model, no learned
// proportions, confidence is a weighted aggregate of measured checks).

#include "verify.hpp"

#include "../core/math.hpp"
#include "../render/software.hpp"
#include "intent.hpp"
#include "scene.hpp"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <queue>
#include <set>
#include <sstream>
#include <string>
#include <utility>

namespace kiln {
namespace {

double clamp01(double v) { return v < 0 ? 0 : (v > 1 ? 1 : v); }

std::string lower_copy(std::string s) {
    for (char& c : s) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return s;
}

bool json_is_number(const nlohmann::json& j) {
    return j.is_number_integer() || j.is_number_unsigned() || j.is_number_float();
}

/// Read an optional named field without throwing when it is absent:
/// const operator[] on a missing key throws out_of_range, so the
/// contains check has to come first.
double json_num_key(const nlohmann::json& obj, const char* key, double dflt) {
    return (obj.is_object() && obj.contains(key) && json_is_number(obj[key]))
               ? obj[key].get<double>()
               : dflt;
}

std::string json_str_key(const nlohmann::json& obj, const char* key,
                         const std::string& dflt) {
    return (obj.is_object() && obj.contains(key) && obj[key].is_string())
               ? obj[key].get<std::string>()
               : dflt;
}

// --- scene helpers -------------------------------------------------------

/// Indices of the nodes that carry a mesh.
std::vector<int> mesh_nodes(const Scene& s) {
    std::vector<int> out;
    for (int i = 0; i < static_cast<int>(s.nodes.size()); ++i)
        if (s.nodes[i].type == NodeType::Mesh && s.nodes[i].mesh >= 0 &&
            s.nodes[i].mesh < static_cast<int>(s.meshes.size()))
            out.push_back(i);
    return out;
}

/// World-space bounds of one mesh node (positions through the node world
/// matrix, node scale included). False when the mesh has no positions.
bool node_bounds(const Scene& s, int node_idx, double lo[3], double hi[3]) {
    const Node& n = s.nodes[node_idx];
    const Mesh& m = s.meshes[n.mesh];
    if (m.positions.empty()) return false;
    Mat4 w = s.world_matrix(node_idx);
    for (int a = 0; a < 3; ++a) {
        lo[a] = 1e30;
        hi[a] = -1e30;
    }
    for (const Vec3& p : m.positions) {
        Vec3 wp = transform_point(w, p);
        lo[0] = std::min(lo[0], static_cast<double>(wp.x));
        lo[1] = std::min(lo[1], static_cast<double>(wp.y));
        lo[2] = std::min(lo[2], static_cast<double>(wp.z));
        hi[0] = std::max(hi[0], static_cast<double>(wp.x));
        hi[1] = std::max(hi[1], static_cast<double>(wp.y));
        hi[2] = std::max(hi[2], static_cast<double>(wp.z));
    }
    return true;
}

/// World-space bounds of every mesh node. False when the scene has no
/// mesh geometry at all.
bool scene_bounds(const Scene& s, double lo[3], double hi[3]) {
    bool any = false;
    for (int i : mesh_nodes(s)) {
        double l[3], h[3];
        if (!node_bounds(s, i, l, h)) continue;
        if (!any) {
            for (int a = 0; a < 3; ++a) {
                lo[a] = l[a];
                hi[a] = h[a];
            }
            any = true;
        } else {
            for (int a = 0; a < 3; ++a) {
                lo[a] = std::min(lo[a], l[a]);
                hi[a] = std::max(hi[a], h[a]);
            }
        }
    }
    return any;
}

/// FNV-1a over the quantised position bits and the face indices: a
/// geometry fingerprint that changes when any vertex moves or any face
/// is re-indexed, and stays put when only a name or a material changes.
uint64_t geometry_hash(const Mesh& m) {
    uint64_t h = 1469598103934665603ULL;
    auto mix = [&h](uint64_t v) {
        h ^= v;
        h *= 1099511628211ULL;
    };
    for (const Vec3& p : m.positions) {
        for (float c : {p.x, p.y, p.z}) {
            uint32_t bits = 0;
            float q = std::round(c * 1000000.0f) / 1000000.0f;
            std::memcpy(&bits, &q, 4);
            mix(bits);
        }
    }
    for (const Face& f : m.faces)
        for (uint32_t v : f.v) mix(v);
    return h;
}

nlohmann::json mesh_stats_json(const Mesh& m) {
    MeshStats st = mesh_stats(m);
    return {{"name", m.name},
            {"faces", st.faces},
            {"verts", st.verts},
            {"boundary_edges", st.boundary_edges},
            {"nonmanifold_edges", st.nonmanifold_edges},
            {"degenerate_faces", st.degenerate_faces},
            {"non_finite", st.non_finite},
            {"area", st.surface_area},
            {"volume", st.signed_volume},
            {"watertight", st.watertight()},
            {"geometry_hash", std::to_string(geometry_hash(m))}};
}

// --- camera --------------------------------------------------------------

/// The camera the preview renderer would use, mirrored from
/// make_cam in render/software.cpp: the active camera node when there
/// is one, else an auto-frame of the mesh-node translations. The
/// mirror is deliberate — the silhouette mask must be the mask the
/// preview sees, so both read the same eye/center/fov.
struct VerifyCam {
    Vec3 eye{4.2f, 2.8f, 5.4f};
    Vec3 center{0, 0.4f, 0};
    float fov = 50.0f;
};

VerifyCam verify_camera(const Scene& s) {
    VerifyCam c;
    int ci = s.active_camera;
    if (ci >= 0 && ci < static_cast<int>(s.nodes.size()) && s.nodes[ci].type == NodeType::Camera) {
        const Node& n = s.nodes[ci];
        c.eye = n.translation;
        c.center = c.eye + camera_forward(n.rotation_deg);
        c.fov = n.fov_deg;
        return c;
    }
    double lo[3], hi[3];
    bool any = false;
    for (int i : mesh_nodes(s)) {
        const Node& n = s.nodes[i];
        if (!any) {
            lo[0] = hi[0] = n.translation.x;
            lo[1] = hi[1] = n.translation.y;
            lo[2] = hi[2] = n.translation.z;
            any = true;
        } else {
            lo[0] = std::min(lo[0], static_cast<double>(n.translation.x));
            lo[1] = std::min(lo[1], static_cast<double>(n.translation.y));
            lo[2] = std::min(lo[2], static_cast<double>(n.translation.z));
            hi[0] = std::max(hi[0], static_cast<double>(n.translation.x));
            hi[1] = std::max(hi[1], static_cast<double>(n.translation.y));
            hi[2] = std::max(hi[2], static_cast<double>(n.translation.z));
        }
    }
    if (any) c.center = Vec3{static_cast<float>((lo[0] + hi[0]) * 0.5),
                             static_cast<float>((lo[1] + hi[1]) * 0.5),
                             static_cast<float>((lo[2] + hi[2]) * 0.5)};
    c.eye = c.center + Vec3{4.2f, 2.6f, 5.2f};
    return c;
}

/// Temporarily re-aims the scene camera and restores it on destruction,
/// so multi-view ops render from other angles without leaving the scene
/// changed. The whole node list is saved, so a camera created because
/// none existed is removed again too.
struct CameraGuard {
    Scene& s;
    std::vector<Node> saved_nodes;
    int saved_active;
    explicit CameraGuard(Scene& sc) : s(sc), saved_nodes(sc.nodes), saved_active(sc.active_camera) {}
    ~CameraGuard() {
        s.nodes = saved_nodes;
        s.active_camera = saved_active;
    }
    CameraGuard(const CameraGuard&) = delete;
    CameraGuard& operator=(const CameraGuard&) = delete;
    /// Aim the (created if needed) camera at `center` from `eye`.
    void aim(const Vec3& eye, const Vec3& center, float fov) {
        int ci = -1;
        for (int i = 0; i < static_cast<int>(s.nodes.size()); ++i)
            if (s.nodes[i].type == NodeType::Camera) {
                ci = i;
                break;
            }
        if (ci < 0) {
            Node cam;
            cam.type = NodeType::Camera;
            cam.name = "Camera";
            ci = s.add_node(cam);
        }
        s.nodes[ci].translation = eye;
        s.nodes[ci].rotation_deg = camera_euler_from_forward(center - eye);
        s.nodes[ci].fov_deg = fov;
        s.active_camera = ci;
    }
};

// --- silhouette rasterizer -----------------------------------------------

/// Project a world point to screen space with the same view/projection
/// the preview renderer uses. False when behind the camera or outside
/// the depth range the renderer accepts.
bool project_point(const Mat4& vp, const Vec3& p, int w, int h, double& sx, double& sy) {
    Vec4 c = mul(vp, Vec4{p, 1});
    if (c.w <= 1e-5f) return false;
    double ndc_x = c.x / c.w;
    double ndc_y = c.y / c.w;
    double ndc_z = c.z / c.w;
    if (ndc_z <= -1.2 || ndc_z >= 1.2) return false;
    sx = (ndc_x * 0.5 + 0.5) * w;
    sy = (1.0 - (ndc_y * 0.5 + 0.5)) * h;
    return true;
}

/// The projected coverage mask of every mesh in the scene: 1 where a
/// triangle covers the pixel, 0 elsewhere. This is the asset's alpha
/// channel, computed by projection because the preview bakes a gradient
/// backdrop and a ground grid and carries no alpha to read it from.
/// Double-sided: a triangle covers its pixels whichever way it faces.
std::vector<uint8_t> silhouette_mask(const Scene& s, int w, int h) {
    std::vector<uint8_t> mask(static_cast<size_t>(w) * h, 0);
    VerifyCam cam = verify_camera(s);
    Mat4 view = look_at(cam.eye, cam.center, {0, 1, 0});
    Mat4 proj = perspective(cam.fov, static_cast<float>(w) / h, 0.05f, 200.0f);
    Mat4 vp = mul(proj, view);
    for (int ni : mesh_nodes(s)) {
        const Node& n = s.nodes[ni];
        const Mesh& m = s.meshes[n.mesh];
        Mat4 wm = s.world_matrix(ni);
        std::vector<Vec3> wp(m.positions.size());
        for (size_t i = 0; i < m.positions.size(); ++i) wp[i] = transform_point(wm, m.positions[i]);
        for (const Face& f : m.faces) {
            if (f.v.size() < 3) continue;
            for (size_t t = 1; t + 1 < f.v.size(); ++t) {
                uint32_t idx[3] = {f.v[0], f.v[t], f.v[t + 1]};
                double sx[3], sy[3];
                bool ok = true;
                for (int k = 0; k < 3; ++k) {
                    if (idx[k] >= wp.size() || !project_point(vp, wp[idx[k]], w, h, sx[k], sy[k])) {
                        ok = false;
                        break;
                    }
                }
                if (!ok) continue;
                double area2 = (sx[1] - sx[0]) * (sy[2] - sy[0]) - (sx[2] - sx[0]) * (sy[1] - sy[0]);
                if (std::abs(area2) < 1e-9) continue;
                int x0 = std::max(0, static_cast<int>(std::floor(std::min({sx[0], sx[1], sx[2]}))));
                int x1 = std::min(w - 1, static_cast<int>(std::ceil(std::max({sx[0], sx[1], sx[2]}))));
                int y0 = std::max(0, static_cast<int>(std::floor(std::min({sy[0], sy[1], sy[2]}))));
                int y1 = std::min(h - 1, static_cast<int>(std::ceil(std::max({sy[0], sy[1], sy[2]}))));
                for (int y = y0; y <= y1; ++y) {
                    for (int x = x0; x <= x1; ++x) {
                        double px = x + 0.5, py = y + 0.5;
                        double e0 = (sx[1] - sx[0]) * (py - sy[0]) - (sy[1] - sy[0]) * (px - sx[0]);
                        double e1 = (sx[2] - sx[1]) * (py - sy[1]) - (sy[2] - sy[1]) * (px - sx[1]);
                        double e2 = (sx[0] - sx[2]) * (py - sy[2]) - (sy[0] - sy[2]) * (px - sx[2]);
                        bool inside = area2 > 0 ? (e0 >= 0 && e1 >= 0 && e2 >= 0)
                                                : (e0 <= 0 && e1 <= 0 && e2 <= 0);
                        if (inside) mask[static_cast<size_t>(y) * w + x] = 1;
                    }
                }
            }
        }
    }
    return mask;
}

struct SilhouetteMetrics {
    double coverage = 0;
    int components = 0;
    double hull_ratio = 0;
    int holes = 0;
    double score = 0;
};

/// Monotone-chain convex hull area over the covered pixel centres.
double hull_area(const std::vector<std::pair<double, double>>& pts) {
    if (pts.size() < 3) return 0;
    std::vector<std::pair<double, double>> p = pts;
    std::sort(p.begin(), p.end());
    p.erase(std::unique(p.begin(), p.end()), p.end());
    if (p.size() < 3) return 0;
    auto cross = [](const std::pair<double, double>& o, const std::pair<double, double>& a,
                    const std::pair<double, double>& b) {
        return (a.first - o.first) * (b.second - o.second) -
               (a.second - o.second) * (b.first - o.first);
    };
    std::vector<std::pair<double, double>> lower, upper;
    for (const auto& q : p) {
        while (lower.size() >= 2 && cross(lower[lower.size() - 2], lower.back(), q) <= 0)
            lower.pop_back();
        lower.push_back(q);
    }
    for (auto it = p.rbegin(); it != p.rend(); ++it) {
        while (upper.size() >= 2 && cross(upper[upper.size() - 2], upper.back(), *it) <= 0)
            upper.pop_back();
        upper.push_back(*it);
    }
    std::vector<std::pair<double, double>> hull = lower;
    hull.insert(hull.end(), upper.begin() + 1, upper.end() - 1);
    double area = 0;
    for (size_t i = 0; i < hull.size(); ++i) {
        size_t j = (i + 1) % hull.size();
        area += hull[i].first * hull[j].second - hull[j].first * hull[i].second;
    }
    return std::abs(area) * 0.5;
}

SilhouetteMetrics silhouette_metrics(const std::vector<uint8_t>& mask, int w, int h) {
    SilhouetteMetrics m;
    int covered = 0;
    std::vector<std::pair<double, double>> pts;
    for (int y = 0; y < h; ++y)
        for (int x = 0; x < w; ++x)
            if (mask[static_cast<size_t>(y) * w + x]) {
                ++covered;
                pts.emplace_back(x + 0.5, y + 0.5);
            }
    m.coverage = static_cast<double>(covered) / (w * h);
    if (covered == 0) return m;
    // Connected components of the mask (4-neighbour flood fill).
    std::vector<char> seen(static_cast<size_t>(w) * h, 0);
    const int dx[4] = {1, -1, 0, 0};
    const int dy[4] = {0, 0, 1, -1};
    for (int y = 0; y < h; ++y) {
        for (int x = 0; x < w; ++x) {
            size_t i = static_cast<size_t>(y) * w + x;
            if (!mask[i] || seen[i]) continue;
            ++m.components;
            std::queue<size_t> q;
            q.push(i);
            seen[i] = 1;
            while (!q.empty()) {
                size_t cur = q.front();
                q.pop();
                int cx = static_cast<int>(cur % static_cast<size_t>(w));
                int cy = static_cast<int>(cur / static_cast<size_t>(w));
                for (int d = 0; d < 4; ++d) {
                    int nx = cx + dx[d], ny = cy + dy[d];
                    if (nx < 0 || nx >= w || ny < 0 || ny >= h) continue;
                    size_t ni = static_cast<size_t>(ny) * w + nx;
                    if (mask[ni] && !seen[ni]) {
                        seen[ni] = 1;
                        q.push(ni);
                    }
                }
            }
        }
    }
    // Holes: background components that do not touch the frame border.
    std::vector<char> bg_seen(static_cast<size_t>(w) * h, 0);
    for (int y = 0; y < h; ++y) {
        for (int x = 0; x < w; ++x) {
            size_t i = static_cast<size_t>(y) * w + x;
            if (mask[i] || bg_seen[i]) continue;
            bool touches_border = false;
            std::queue<size_t> q;
            q.push(i);
            bg_seen[i] = 1;
            while (!q.empty()) {
                size_t cur = q.front();
                q.pop();
                int cx = static_cast<int>(cur % static_cast<size_t>(w));
                int cy = static_cast<int>(cur / static_cast<size_t>(w));
                if (cx == 0 || cx == w - 1 || cy == 0 || cy == h - 1) touches_border = true;
                for (int d = 0; d < 4; ++d) {
                    int nx = cx + dx[d], ny = cy + dy[d];
                    if (nx < 0 || nx >= w || ny < 0 || ny >= h) continue;
                    size_t ni = static_cast<size_t>(ny) * w + nx;
                    if (!mask[ni] && !bg_seen[ni]) {
                        bg_seen[ni] = 1;
                        q.push(ni);
                    }
                }
            }
            if (!touches_border) ++m.holes;
        }
    }
    double ha = hull_area(pts);
    m.hull_ratio = ha > 0 ? static_cast<double>(covered) / ha : 0;
    if (m.hull_ratio > 1) m.hull_ratio = 1;
    // Readability score, documented weights: coverage in the readable
    // band [0.05, 0.70] is worth 0.35; a single connected silhouette
    // 0.30; hull fullness 0.20; no holes 0.15.
    double cov_term = 0;
    if (m.coverage >= 0.05 && m.coverage <= 0.70) cov_term = 1;
    else if (m.coverage < 0.05) cov_term = m.coverage / 0.05;
    else cov_term = std::max(0.0, 1.0 - (m.coverage - 0.70) / 0.30);
    double comp_term = m.components <= 1 ? 1.0 : 1.0 / m.components;
    double hole_term = m.holes == 0 ? 1.0 : 1.0 / (1.0 + m.holes);
    m.score = clamp01(0.35 * cov_term + 0.30 * comp_term + 0.20 * m.hull_ratio + 0.15 * hole_term);
    return m;
}

// --- render statistics ---------------------------------------------------

struct RenderStats {
    double mean_lum = 0;      ///< mean linear luminance over covered pixels
    double covered_mean = 0;  ///< mean sRGB grey over covered pixels
    double stddev = 0;
    double crushed = 0;  ///< fraction of covered pixels < 5 (sRGB grey)
    double blown = 0;    ///< fraction of covered pixels > 250 (sRGB grey)
    int covered_px = 0;
};

RenderStats render_stats(const Preview& img, const std::vector<uint8_t>& mask) {
    RenderStats st;
    int n = img.w * img.h;
    double sum = 0, sum2 = 0;
    int crushed = 0, blown = 0;
    for (int i = 0; i < n; ++i) {
        if (i < static_cast<int>(mask.size()) && !mask[i]) continue;
        ++st.covered_px;
        double r = img.rgba[static_cast<size_t>(i) * 4] / 255.0;
        double g = img.rgba[static_cast<size_t>(i) * 4 + 1] / 255.0;
        double b = img.rgba[static_cast<size_t>(i) * 4 + 2] / 255.0;
        double grey = (r + g + b) / 3.0;
        double lum = 0.2126 * r + 0.7152 * g + 0.0722 * b;
        sum += lum;
        sum2 += lum * lum;
        if (grey * 255.0 < 5) ++crushed;
        if (grey * 255.0 > 250) ++blown;
    }
    if (st.covered_px > 0) {
        st.mean_lum = sum / st.covered_px;
        st.covered_mean = st.mean_lum;
        double var = sum2 / st.covered_px - st.mean_lum * st.mean_lum;
        st.stddev = std::sqrt(std::max(0.0, var));
        st.crushed = static_cast<double>(crushed) / st.covered_px;
        st.blown = static_cast<double>(blown) / st.covered_px;
    }
    return st;
}

/// Exposure term: 1 when the covered mean luminance sits at the 0.40
/// target, falling to 0 at 0 or at 0.80 and above.
double exposure_term(double mean_lum) {
    return clamp01(1.0 - std::abs(mean_lum - 0.40) / 0.40);
}

VerifyResult fail_result(const std::string& m) { return {false, m, nlohmann::json::object()}; }

VerifyResult ok_result(const std::string& m, nlohmann::json data) {
    return {true, m, std::move(data)};
}

/// The topology census every verify op that needs it reads: per-mesh
/// stats plus the defect list (holes, non-manifold, degenerate,
/// non-finite, inverted winding).
nlohmann::json topology_json(const Scene& s) {
    nlohmann::json meshes = nlohmann::json::array();
    nlohmann::json defects = nlohmann::json::array();
    int total_boundary = 0, total_nonmanifold = 0, total_degenerate = 0, total_nonfinite = 0;
    for (int ni : mesh_nodes(s)) {
        const Mesh& m = s.meshes[s.nodes[ni].mesh];
        MeshStats st = mesh_stats(m);
        meshes.push_back(mesh_stats_json(m));
        total_boundary += st.boundary_edges;
        total_nonmanifold += st.nonmanifold_edges;
        total_degenerate += st.degenerate_faces;
        total_nonfinite += st.non_finite;
        if (st.boundary_edges > 0)
            defects.push_back({{"mesh", m.name},
                               {"defect", "holes"},
                               {"count", st.boundary_edges},
                               {"detail", "boundary edges: the surface is open"}});
        if (st.nonmanifold_edges > 0)
            defects.push_back({{"mesh", m.name},
                               {"defect", "non_manifold"},
                               {"count", st.nonmanifold_edges},
                               {"detail", "edges shared by more than two faces"}});
        if (st.degenerate_faces > 0)
            defects.push_back({{"mesh", m.name},
                               {"defect", "degenerate_faces"},
                               {"count", st.degenerate_faces},
                               {"detail", "zero-area faces"}});
        if (st.non_finite > 0)
            defects.push_back({{"mesh", m.name},
                               {"defect", "non_finite"},
                               {"count", st.non_finite},
                               {"detail", "vertices with NaN or infinite coordinates"}});
        if (st.signed_volume < -1e-9)
            defects.push_back({{"mesh", m.name},
                               {"defect", "inverted_winding"},
                               {"count", 1},
                               {"detail", "negative signed volume: faces wind inward"}});
    }
    return {{"meshes", std::move(meshes)},
            {"defects", std::move(defects)},
            {"total_boundary_edges", total_boundary},
            {"total_nonmanifold_edges", total_nonmanifold},
            {"total_degenerate_faces", total_degenerate},
            {"total_non_finite", total_nonfinite}};
}

double topology_score(const nlohmann::json& topo) {
    int defects = static_cast<int>(topo["defects"].size());
    if (defects == 0) return 1.0;
    return clamp01(1.0 - 0.25 * defects);
}

/// Colours the stored brief asks for, as sRGB triples: object clauses
/// with a non-null "color". Empty when no brief is stored.
std::vector<std::array<double, 3>> brief_colours(const Scene& s) {
    std::vector<std::array<double, 3>> out;
    if (!s.intent.has_spec) return out;
    for (const auto& c : s.intent.spec.value("clauses", nlohmann::json::array())) {
        if (c.value("kind", "") != "object") continue;
        if (!c.contains("color") || c["color"].is_null() || !c["color"].is_array() ||
            c["color"].size() < 3)
            continue;
        out.push_back({c["color"][0].get<double>(), c["color"][1].get<double>(),
                       c["color"][2].get<double>()});
    }
    return out;
}

/// Fraction of covered pixels carrying the asked colour. A render
/// shades its pixels and the preview renderer adds a grey ambient
/// wash, so neither absolute sRGB nor chromaticity distance survives:
/// a red cube renders as (227, 113, 99), far from its (0.82, 0.18,
/// 0.14) albedo in both. What survives is channel order — the red
/// cube is still red-dominant on every face — so a pixel counts when
/// its dominant channel (leading the runner-up by at least `tol` of
/// the channel sum) is the want's dominant channel. An achromatic
/// want (no dominant channel) matches pixels with no dominant channel
/// whose mean luminance is within 0.2 of the want's. Near-black
/// pixels carry no hue and never count, so a black render cannot
/// fake a colour match.
double colour_presence(const Preview& img, const std::vector<uint8_t>& mask,
                       const std::array<double, 3>& want, double tol) {
    // Channel-dominance code of a colour: 0/1/2 for a single channel
    // leading the runner-up by at least `margin` of the channel sum;
    // 3/4/5 when the top two tie (r&g, r&b, g&b) and both lead the
    // third by that margin; -1 when there is no dominance (grey, or
    // near-black). A tied top two is its own code, so yellow (r&g)
    // does not collapse into red.
    auto dominant = [](const std::array<double, 3>& c, double margin) {
        double sum = c[0] + c[1] + c[2];
        if (sum < 0.05) return -1;
        std::array<int, 3> idx = {0, 1, 2};
        std::sort(idx.begin(), idx.end(),
                  [&](int a, int b) { return c[a] > c[b]; });
        double top = c[idx[0]], second = c[idx[1]], third = c[idx[2]];
        double bar = margin * sum;
        if (top - second >= bar) return idx[0];
        if (second - third >= bar) {
            int a = std::min(idx[0], idx[1]), b = std::max(idx[0], idx[1]);
            return a == 0 && b == 1 ? 3 : (a == 0 && b == 2 ? 4 : 5);
        }
        return -1;
    };
    int want_dom = dominant(want, tol);
    double want_mean = (want[0] + want[1] + want[2]) / 3.0;
    int n = img.w * img.h, hit = 0, covered = 0;
    for (int i = 0; i < n; ++i) {
        if (i < static_cast<int>(mask.size()) && !mask[i]) continue;
        ++covered;
        std::array<double, 3> px = {img.rgba[static_cast<size_t>(i) * 4] / 255.0,
                                    img.rgba[static_cast<size_t>(i) * 4 + 1] / 255.0,
                                    img.rgba[static_cast<size_t>(i) * 4 + 2] / 255.0};
        int px_dom = dominant(px, tol);
        if (want_dom >= 0) {
            if (px_dom == want_dom) ++hit;
        } else {
            double px_mean = (px[0] + px[1] + px[2]) / 3.0;
            if (px_dom < 0 && std::abs(px_mean - want_mean) <= 0.2) ++hit;
        }
    }
    return covered > 0 ? static_cast<double>(hit) / covered : 0;
}

bool read_json_file(const std::string& path, nlohmann::json& out, std::string& err) {
    std::ifstream f(path);
    if (!f) {
        err = "cannot read " + path;
        return false;
    }
    try {
        f >> out;
    } catch (const std::exception& e) {
        err = std::string("cannot parse ") + path + ": " + e.what();
        return false;
    }
    return true;
}

bool write_text_file(const std::string& path, const std::string& text, std::string& err) {
    std::ofstream f(path, std::ios::binary);
    if (!f) {
        err = "cannot write " + path;
        return false;
    }
    f << text;
    if (!f) {
        err = "write failed for " + path;
        return false;
    }
    return true;
}

/// One render + score, the unit B01 iterates: exposure from the covered
/// pixels, silhouette from the projected mask.
double critique_score(const Scene& s, int w, int h, double& mean_lum, double& sil_score) {
    Preview img = render_preview(s, w, h, 1);
    std::vector<uint8_t> mask = silhouette_mask(s, w, h);
    RenderStats st = render_stats(img, mask);
    SilhouetteMetrics sm = silhouette_metrics(mask, w, h);
    mean_lum = st.mean_lum;
    sil_score = sm.score;
    return clamp01(0.5 * exposure_term(st.mean_lum) + 0.5 * sm.score);
}

}  // namespace

// --- the ops ---------------------------------------------------------------

// B02 — silhouette readability from the projected coverage mask.
VerifyResult verify_silhouette_op(const Scene& scene, const nlohmann::json& op) {
    if (mesh_nodes(scene).empty())
        return fail_result("verify_silhouette: no mesh geometry in the scene");
    int w = 160, h = 90;
    if (op.contains("width") && json_is_number(op["width"]))
        w = static_cast<int>(op["width"].get<double>());
    if (op.contains("height") && json_is_number(op["height"]))
        h = static_cast<int>(op["height"].get<double>());
    if (w < 16 || w > 640 || h < 16 || h > 640)
        return fail_result("verify_silhouette: width/height must be 16..640");
    std::vector<uint8_t> mask = silhouette_mask(scene, w, h);
    SilhouetteMetrics m = silhouette_metrics(mask, w, h);
    std::string verdict = m.score >= 0.8 ? "readable"
                          : m.score >= 0.5 ? "weak"
                                           : "unreadable";
    return ok_result("silhouette score " + std::to_string(m.score) + " (" + verdict + ")",
                     {{"coverage", m.coverage},
                      {"components", m.components},
                      {"hull_ratio", m.hull_ratio},
                      {"holes", m.holes},
                      {"score", m.score},
                      {"verdict", verdict},
                      {"width", w},
                      {"height", h}});
}

// B03 — proportion plausibility against the reference-ratio table.
//
// The table is documented, not learned: a humanoid rig is measured
// leg/height 0.48–0.53, torso/height 0.28–0.34, head/height 0.12–0.14
// (the proportions the biped rig is authored to); a stored brief
// contributes its stated sizes; otherwise a mesh is checked for
// degenerate aspects (any axis under 2% of the longest). The basis
// used is reported, so a "generic" score is never mistaken for a
// humanoid one.
VerifyResult verify_proportion_op(const Scene& scene, const nlohmann::json& op) {
    (void)op;
    if (mesh_nodes(scene).empty())
        return fail_result("verify_proportion: no mesh geometry in the scene");
    nlohmann::json checks = nlohmann::json::array();
    std::string basis = "generic";
    double total = 0;
    int count = 0;
    auto add_check = [&](const std::string& name, double score, const std::string& reason) {
        checks.push_back({{"name", name}, {"score", clamp01(score)}, {"reason", reason}});
        total += clamp01(score);
        ++count;
    };
    // Humanoid rig, when one is present: named bone nodes. Bone
    // translations are parent-local, so heights are read from the world
    // matrices, not from the raw translations.
    auto bone_world_y = [&](const Node* n) {
        int idx = static_cast<int>(n - scene.nodes.data());
        Mat4 w = scene.world_matrix(idx);
        return static_cast<double>(w.at(1, 3));
    };
    const Node* hips = nullptr;
    const Node* head = nullptr;
    const Node* foot_l = nullptr;
    const Node* chest = nullptr;
    for (const Node& n : scene.nodes) {
        if (n.type != NodeType::Bone) continue;
        if (n.name == "Hips") hips = &n;
        if (n.name == "Head") head = &n;
        if (n.name == "Foot.L") foot_l = &n;
        if (n.name == "Chest") chest = &n;
    }
    if (hips && head && foot_l) {
        basis = "rig";
        double height = std::abs(bone_world_y(head) - bone_world_y(foot_l));
        if (height > 1e-6) {
            double leg = std::abs(bone_world_y(hips) - bone_world_y(foot_l));
            double leg_ratio = leg / height;
            double leg_score = leg_ratio >= 0.48 && leg_ratio <= 0.53
                                   ? 1.0
                                   : clamp01(1.0 - std::abs(leg_ratio - 0.505) / 0.10);
            add_check("leg_ratio", leg_score,
                      "leg/height " + std::to_string(leg_ratio) + " (reference 0.48-0.53)");
            if (chest) {
                double torso = std::abs(bone_world_y(chest) - bone_world_y(hips));
                double torso_ratio = torso / height;
                double torso_score = torso_ratio >= 0.28 && torso_ratio <= 0.34
                                         ? 1.0
                                         : clamp01(1.0 - std::abs(torso_ratio - 0.31) / 0.10);
                add_check("torso_ratio", torso_score,
                          "torso/height " + std::to_string(torso_ratio) +
                              " (reference 0.28-0.34)");
            }
        }
    }
    // Brief-stated proportions, when a brief is stored: measured bbox
    // aspect against the size clauses.
    if (scene.intent.has_spec) {
        for (const auto& c : scene.intent.spec.value("clauses", nlohmann::json::array())) {
            if (c.value("kind", "") != "object") continue;
            if (!c.contains("size") || !c["size"].is_array() || c["size"].size() < 3) continue;
            std::string name = c.value("name", c.value("shape", ""));
            const Node* n = nullptr;
            for (const Node& node : scene.nodes)
                if (node.type == NodeType::Mesh && node.name == name) {
                    n = &node;
                    break;
                }
            if (!n) continue;
            basis = basis == "generic" ? "brief" : basis + "+brief";
            double lo[3], hi[3];
            if (!node_bounds(scene, static_cast<int>(n - scene.nodes.data()), lo, hi)) continue;
            // node_bounds is world-space (scale already applied), and
            // the brief's sizes are world sizes, so no scale factor.
            double worst = 0;
            for (int a = 0; a < 3; ++a) {
                double exp = c["size"][a].get<double>();
                double got = hi[a] - lo[a];
                double err = exp > 0 ? std::abs(got - exp) / exp : std::abs(got - exp);
                worst = std::max(worst, err);
            }
            add_check("proportion:" + name, clamp01(1.0 - worst),
                      "worst axis differs from the brief by " + std::to_string(worst * 100.0) + "%");
        }
    }
    // Generic degenerate-aspect check: always runs, so a scene with no
    // rig and no brief still gets a measured answer.
    double lo[3], hi[3];
    if (scene_bounds(scene, lo, hi)) {
        double ext[3] = {hi[0] - lo[0], hi[1] - lo[1], hi[2] - lo[2]};
        double longest = std::max({ext[0], ext[1], ext[2]});
        double shortest = std::min({ext[0], ext[1], ext[2]});
        double thin = longest > 1e-9 ? shortest / longest : 0;
        add_check("aspect", thin >= 0.02 ? 1.0 : clamp01(thin / 0.02),
                  "thinnest axis is " + std::to_string(thin * 100.0) + "% of the longest");
    }
    double score = count > 0 ? total / count : 0;
    return ok_result("proportion score " + std::to_string(score) + " (" + basis + ")",
                     {{"basis", basis}, {"checks", std::move(checks)}, {"score", score}});
}

// B06 — topology defect census.
VerifyResult verify_topology_health_op(const Scene& scene, const nlohmann::json& op) {
    (void)op;
    if (mesh_nodes(scene).empty())
        return fail_result("verify_topology_health: no mesh geometry in the scene");
    nlohmann::json topo = topology_json(scene);
    double score = topology_score(topo);
    std::string verdict = score >= 1.0 ? "clean" : (score >= 0.5 ? "defects" : "broken");
    topo["score"] = score;
    topo["verdict"] = verdict;
    return ok_result("topology " + verdict + " (score " + std::to_string(score) + ")",
                     std::move(topo));
}

// B07 — ordered fix-op list for the detected defects. Every fix names
// a real op that exists; a defect with no fix op is listed under
// "unfixable" with the reason, never given a made-up op. Order is by
// severity: winding first (it changes every measurement downstream),
// then holes, then degenerate faces, then non-manifold rebuilds.
VerifyResult verify_repair_plan_op(const Scene& scene, const nlohmann::json& op) {
    (void)op;
    if (mesh_nodes(scene).empty())
        return fail_result("verify_repair_plan: no mesh geometry in the scene");
    nlohmann::json topo = topology_json(scene);
    nlohmann::json steps = nlohmann::json::array();
    nlohmann::json unfixable = nlohmann::json::array();
    int step = 1;
    for (const auto& d : topo["defects"]) {
        std::string defect = d.value("defect", "");
        std::string mesh = d.value("mesh", "");
        if (defect == "inverted_winding") {
            steps.push_back({{"step", step++},
                             {"defect", defect},
                             {"mesh", mesh},
                             {"op", "flip_normals"},
                             {"params", {{"target", mesh}}},
                             {"why", "negative signed volume: faces wind inward"}});
        } else if (defect == "holes") {
            steps.push_back({{"step", step++},
                             {"defect", defect},
                             {"mesh", mesh},
                             {"op", "fill"},
                             {"params", {{"target", mesh}}},
                             {"why", std::to_string(d.value("count", 0)) +
                                        " boundary edges: fill the open loops"}});
        } else if (defect == "degenerate_faces") {
            steps.push_back({{"step", step++},
                             {"defect", defect},
                             {"mesh", mesh},
                             {"op", "weld_distance"},
                             {"params", {{"target", mesh}, {"distance", 0.0001}}},
                             {"why", "merge coincident vertices so zero-area faces collapse"}});
        } else if (defect == "non_manifold") {
            steps.push_back({{"step", step++},
                             {"defect", defect},
                             {"mesh", mesh},
                             {"op", "remesh"},
                             {"params", {{"target", mesh}}},
                             {"why", "rebuild the surface manifold at the current face count"}});
        } else if (defect == "non_finite") {
            unfixable.push_back({{"defect", defect},
                                 {"mesh", mesh},
                                 {"count", d.value("count", 0)},
                                 {"reason", "no op repairs NaN/infinite vertices; the mesh "
                                           "must be rebuilt from its source"}});
        }
    }
    // Capture the counts before the return: the data argument moves
    // `steps` and `unfixable`, and argument evaluation order is
    // unspecified, so reading their sizes inside the message is a
    // use-after-move.
    int n_steps = static_cast<int>(steps.size());
    int n_unfixable = static_cast<int>(unfixable.size());
    return ok_result(std::to_string(n_steps) + " repair steps, " +
                         std::to_string(n_unfixable) + " unfixable defects",
                     {{"steps", std::move(steps)},
                      {"unfixable", std::move(unfixable)},
                      {"defects", topo["defects"]}});
}

// B15 — classify render failures by class, not by vibe. Classes are
// checked in priority order against measured numbers: empty, too_dark,
// blown_out, low_contrast, framing, ok. The measurements are returned
// alongside the class, so the classification can be argued with.
VerifyResult verify_render_classify_op(Scene& scene, const nlohmann::json& op) {
    (void)op;
    if (mesh_nodes(scene).empty())
        return fail_result("verify_render_classify: no mesh geometry in the scene");
    Preview img = render_preview(scene, 160, 90, 1);
    std::vector<uint8_t> mask = silhouette_mask(scene, 160, 90);
    RenderStats st = render_stats(img, mask);
    SilhouetteMetrics sm = silhouette_metrics(mask, 160, 90);
    std::string cls = "ok";
    std::string reason = "render is within all thresholds";
    if (sm.coverage < 0.005) {
        cls = "empty";
        reason = "silhouette covers under 0.5% of the frame: nothing visible";
    } else if (st.mean_lum < 0.05) {
        cls = "too_dark";
        reason = "covered mean luminance " + std::to_string(st.mean_lum) + " is under 0.05";
    } else if (st.blown > 0.5) {
        cls = "blown_out";
        reason = "over half the covered pixels are above 250";
    } else if (st.stddev < 0.02) {
        cls = "low_contrast";
        reason = "covered luminance stddev " + std::to_string(st.stddev) + " is under 0.02";
    } else if (sm.coverage < 0.02 || sm.coverage > 0.95) {
        cls = "framing";
        reason = "silhouette coverage " + std::to_string(sm.coverage) +
                 " is outside the 0.02-0.95 framing band";
    }
    return ok_result("render class: " + cls,
                     {{"class", cls},
                      {"reason", reason},
                      {"coverage", sm.coverage},
                      {"mean_luminance", st.mean_lum},
                      {"stddev", st.stddev},
                      {"crushed", st.crushed},
                      {"blown", st.blown},
                      {"covered_pixels", st.covered_px}});
}

// B01 — render, score, correct, repeat to convergence. The only
// mutating verify op: corrections are real scene edits (light intensity
// up/down, a Sun added when there is no light at all, camera distance
// and aim). The loop stops on measured improvement below epsilon, on
// a score at or above 0.95, or after max_rounds — never on a guess.
VerifyResult verify_render_critique_op(Scene& scene, const nlohmann::json& op) {
    if (mesh_nodes(scene).empty())
        return fail_result("verify_render_critique: no mesh geometry in the scene");
    int max_rounds = 4;
    if (op.contains("max_rounds") && json_is_number(op["max_rounds"]))
        max_rounds = static_cast<int>(op["max_rounds"].get<double>());
    if (max_rounds < 1 || max_rounds > 12)
        return fail_result("verify_render_critique: max_rounds must be 1..12");
    const double epsilon = 0.02;
    nlohmann::json rounds = nlohmann::json::array();
    nlohmann::json corrections = nlohmann::json::array();
    double prev_score = -1;
    double score = 0;
    bool converged = false;
    for (int round = 0; round < max_rounds; ++round) {
        double mean_lum = 0, sil = 0;
        score = critique_score(scene, 160, 90, mean_lum, sil);
        double improvement = prev_score < 0 ? 0 : score - prev_score;
        rounds.push_back({{"round", round},
                          {"score", score},
                          {"mean_luminance", mean_lum},
                          {"silhouette", sil},
                          {"improvement", improvement}});
        if (score >= 0.95) {
            converged = true;
            break;
        }
        if (prev_score >= 0 && improvement < epsilon) {
            converged = true;
            break;
        }
        prev_score = score;
        // Pick the correction from the measurement, not from a hunch.
        // The dark/bright bands match the B15 render classifier so the
        // two ops agree on what "too dark" and "too bright" mean.
        std::string correction;
        if (mean_lum < 0.15) {
            // Too dark: raise the Sun, or add one when there is no light.
            int sun = -1;
            for (int i = 0; i < static_cast<int>(scene.nodes.size()); ++i)
                if (scene.nodes[i].type == NodeType::Light &&
                    scene.nodes[i].light == LightType::Sun) {
                    sun = i;
                    break;
                }
            if (sun >= 0) {
                scene.nodes[sun].light_intensity =
                    std::min(8.0f, scene.nodes[sun].light_intensity * 2.0f);
                correction = "raised Sun intensity to " +
                             std::to_string(scene.nodes[sun].light_intensity);
            } else {
                Node n;
                n.type = NodeType::Light;
                n.name = "Sun";
                n.light = LightType::Sun;
                n.translation = {0, 3, 0};
                n.rotation_deg = {-50, 30, 0};
                n.light_intensity = 1.0f;
                scene.add_node(n);
                correction = "added a Sun light (there was none)";
            }
        } else if (mean_lum > 0.85) {
            int sun = -1;
            for (int i = 0; i < static_cast<int>(scene.nodes.size()); ++i)
                if (scene.nodes[i].type == NodeType::Light &&
                    scene.nodes[i].light == LightType::Sun) {
                    sun = i;
                    break;
                }
            if (sun >= 0) {
                scene.nodes[sun].light_intensity =
                    std::max(0.05f, scene.nodes[sun].light_intensity * 0.5f);
                correction = "lowered Sun intensity to " +
                             std::to_string(scene.nodes[sun].light_intensity);
            } else {
                correction = "none: overexposed but no Sun to dim";
            }
        } else {
            // Exposure is fine; fix framing from the silhouette.
            std::vector<uint8_t> mask = silhouette_mask(scene, 160, 90);
            SilhouetteMetrics sm = silhouette_metrics(mask, 160, 90);
            VerifyCam cam = verify_camera(scene);
            if (sm.coverage < 0.02 || sm.coverage > 0.95) {
                double factor = sm.coverage < 0.02 ? 0.7 : 1.4;
                Vec3 dir = cam.eye - cam.center;
                Vec3 eye = cam.center + dir * static_cast<float>(factor);
                // Direct scene edit (this op is mutating): move the
                // camera, or create one when there is none.
                int ci = -1;
                for (int i = 0; i < static_cast<int>(scene.nodes.size()); ++i)
                    if (scene.nodes[i].type == NodeType::Camera) {
                        ci = i;
                        break;
                    }
                if (ci < 0) {
                    Node cnode;
                    cnode.type = NodeType::Camera;
                    cnode.name = "Camera";
                    ci = scene.add_node(cnode);
                }
                scene.nodes[ci].translation = eye;
                scene.nodes[ci].rotation_deg = camera_euler_from_forward(cam.center - eye);
                scene.nodes[ci].fov_deg = cam.fov;
                scene.active_camera = ci;
                correction = "moved camera " + std::string(factor < 1 ? "closer" : "further") +
                             " (coverage " + std::to_string(sm.coverage) + ")";
            } else {
                correction = "none: exposure and framing are fine, silhouette is the limit";
                rounds.back()["stop_reason"] = "no correction applies to the limiting factor";
                break;
            }
        }
        corrections.push_back(correction);
        if (correction.rfind("none:", 0) == 0) break;
    }
    return ok_result("render critique: score " + std::to_string(score) +
                         (converged ? " (converged)" : " (max rounds reached)"),
                     {{"score", score},
                      {"converged", converged},
                      {"rounds", std::move(rounds)},
                      {"corrections", std::move(corrections)}});
}

// B04 — does the render match the words. Two measured halves: the
// intent conformance score (geometry, from Family A) and the
// colour-presence score (the brief's colours actually visible in the
// render, over the silhouette pixels). Combined 50/50; both halves
// are reported, so a good geometry score never hides a missing colour.
VerifyResult verify_conform_op(Scene& scene, const nlohmann::json& op,
                               const std::vector<nlohmann::json>& journal) {
    (void)op;
    if (!scene.intent.has_spec)
        return fail_result("verify_conform: no stored brief — run intent_compile first");
    if (mesh_nodes(scene).empty())
        return fail_result("verify_conform: no mesh geometry in the scene");
    nlohmann::json checks = intent_checks_from_spec(scene, scene.intent.spec,
                                                    scene.intent.plan, scene.intent.style);
    nlohmann::json evaluated = intent_evaluate_checks(scene, journal, checks);
    double intent_score = evaluated.value("overall", 0.0);
    nlohmann::json evaluated_checks = evaluated.value("checks", nlohmann::json::array());
    Preview img = render_preview(scene, 160, 90, 1);
    std::vector<uint8_t> mask = silhouette_mask(scene, 160, 90);
    nlohmann::json colours = nlohmann::json::array();
    double colour_total = 0;
    int colour_count = 0;
    for (const auto& want : brief_colours(scene)) {
        double presence = colour_presence(img, mask, want, 0.08);
        colours.push_back({{"expected", {want[0], want[1], want[2]}},
                           {"presence", presence}});
        colour_total += presence;
        ++colour_count;
    }
    double colour_score = colour_count > 0 ? colour_total / colour_count : 1.0;
    double combined = clamp01(0.5 * intent_score + 0.5 * colour_score);
    return ok_result("render matches the words: " + std::to_string(combined),
                     {{"score", combined},
                      {"intent_score", intent_score},
                      {"colour_score", colour_score},
                      {"colours", std::move(colours)},
                      {"checks", std::move(evaluated_checks)}});
}

// B05 — critique across front / side / three-quarter / top. Each view
// is rendered through the temporarily re-aimed camera (restored by
// the guard), and scored the same way as the single-view critique.
VerifyResult verify_multi_view_op(Scene& scene, const nlohmann::json& op) {
    (void)op;
    if (mesh_nodes(scene).empty())
        return fail_result("verify_multi_view: no mesh geometry in the scene");
    double lo[3], hi[3];
    if (!scene_bounds(scene, lo, hi))
        return fail_result("verify_multi_view: no mesh geometry in the scene");
    Vec3 center{static_cast<float>((lo[0] + hi[0]) * 0.5),
                static_cast<float>((lo[1] + hi[1]) * 0.5),
                static_cast<float>((lo[2] + hi[2]) * 0.5)};
    double extent = std::max({hi[0] - lo[0], hi[1] - lo[1], hi[2] - lo[2]});
    double d = std::max(1.0, extent * 2.2 + 1.0);
    const std::pair<const char*, Vec3> views[4] = {
        {"front", center + Vec3{0, static_cast<float>(0.15 * d), static_cast<float>(d)}},
        {"side", center + Vec3{static_cast<float>(d), static_cast<float>(0.15 * d), 0}},
        {"three_quarter",
         center + Vec3{static_cast<float>(0.7 * d), static_cast<float>(0.4 * d),
                       static_cast<float>(0.7 * d)}},
        {"top", center + Vec3{0, static_cast<float>(d), 0.01f}},
    };
    nlohmann::json out = nlohmann::json::array();
    double worst = 1;
    std::string worst_view;
    {
        CameraGuard guard(scene);
        for (const auto& [name, eye] : views) {
            guard.aim(eye, center, 50.0f);
            Preview img = render_preview(scene, 160, 90, 1);
            std::vector<uint8_t> mask = silhouette_mask(scene, 160, 90);
            RenderStats st = render_stats(img, mask);
            SilhouetteMetrics sm = silhouette_metrics(mask, 160, 90);
            double score = clamp01(0.5 * exposure_term(st.mean_lum) + 0.5 * sm.score);
            out.push_back({{"view", name},
                           {"coverage", sm.coverage},
                           {"mean_luminance", st.mean_lum},
                           {"silhouette", sm.score},
                           {"score", score}});
            if (score < worst) {
                worst = score;
                worst_view = name;
            }
        }
    }
    return ok_result("worst view: " + worst_view + " (" + std::to_string(worst) + ")",
                     {{"views", std::move(out)},
                      {"worst_view", worst_view},
                      {"worst_score", worst}});
}

// B13 — multi-angle sheet for one-shot review: the four B05 views in
// a 2x2 grid, written as one PNG. Writes a file; the scene is
// unchanged (the camera guard restores the camera).
VerifyResult verify_contact_sheet_op(Scene& scene, const nlohmann::json& op) {
    std::string path = json_str_key(op, "path", "");
    if (path.empty()) return fail_result("verify_contact_sheet needs 'path'");
    if (path.size() < 4 || path.substr(path.size() - 4) != ".png")
        return fail_result("verify_contact_sheet: path must end in '.png', got '" + path + "'");
    if (mesh_nodes(scene).empty())
        return fail_result("verify_contact_sheet: no mesh geometry in the scene");
    double lo[3], hi[3];
    if (!scene_bounds(scene, lo, hi))
        return fail_result("verify_contact_sheet: no mesh geometry in the scene");
    Vec3 center{static_cast<float>((lo[0] + hi[0]) * 0.5),
                static_cast<float>((lo[1] + hi[1]) * 0.5),
                static_cast<float>((lo[2] + hi[2]) * 0.5)};
    double extent = std::max({hi[0] - lo[0], hi[1] - lo[1], hi[2] - lo[2]});
    double d = std::max(1.0, extent * 2.2 + 1.0);
    const std::pair<const char*, Vec3> views[4] = {
        {"front", center + Vec3{0, static_cast<float>(0.15 * d), static_cast<float>(d)}},
        {"side", center + Vec3{static_cast<float>(d), static_cast<float>(0.15 * d), 0}},
        {"three_quarter",
         center + Vec3{static_cast<float>(0.7 * d), static_cast<float>(0.4 * d),
                       static_cast<float>(0.7 * d)}},
        {"top", center + Vec3{0, static_cast<float>(d), 0.01f}},
    };
    const int cw = 160, ch = 90;
    Preview sheet;
    sheet.w = cw * 2;
    sheet.h = ch * 2;
    sheet.rgba.assign(static_cast<size_t>(sheet.w) * sheet.h * 4, 0);
    {
        CameraGuard guard(scene);
        for (int v = 0; v < 4; ++v) {
            guard.aim(views[v].second, center, 50.0f);
            Preview img = render_preview(scene, cw, ch, 1);
            int ox = (v % 2) * cw, oy = (v / 2) * ch;
            for (int y = 0; y < ch; ++y)
                for (int x = 0; x < cw; ++x) {
                    size_t src = (static_cast<size_t>(y) * cw + x) * 4;
                    size_t dst = (static_cast<size_t>(oy + y) * sheet.w + (ox + x)) * 4;
                    for (int c = 0; c < 4; ++c) sheet.rgba[dst + c] = img.rgba[src + c];
                }
        }
    }
    std::vector<uint8_t> png;
    std::string err;
    if (!encode_png(sheet, png, err)) return fail_result("verify_contact_sheet: " + err);
    if (!write_text_file(path, std::string(png.begin(), png.end()), err))
        return fail_result("verify_contact_sheet: " + err);
    return ok_result("contact sheet written to " + path,
                     {{"path", path},
                      {"width", sheet.w},
                      {"height", sheet.h},
                      {"views", {"front", "side", "three_quarter", "top"}}});
}

// B14 — judge PBR plausibility from parameters and renders. Parameter
// checks (roughness/metallic in range, albedo not crushed or blown,
// texture dimensions inside the role caps) plus render checks
// (crushed/blown pixel fractions over the silhouette). A material
// fails a check only on a measured value.
VerifyResult verify_material_critique_op(Scene& scene, const nlohmann::json& op) {
    (void)op;
    if (scene.materials.empty())
        return fail_result("verify_material_critique: no materials in the scene");
    nlohmann::json mats = nlohmann::json::array();
    double total = 0;
    int count = 0;
    for (const Material& mat : scene.materials) {
        nlohmann::json issues = nlohmann::json::array();
        double lum = 0.2126 * mat.albedo.x + 0.7152 * mat.albedo.y + 0.0722 * mat.albedo.z;
        if (lum < 0.02) issues.push_back("albedo near black (luminance " + std::to_string(lum) +
                                         "): renders as a hole");
        if (lum > 0.98) issues.push_back("albedo near white (luminance " + std::to_string(lum) +
                                         "): no shading range left");
        if (mat.roughness < 0 || mat.roughness > 1)
            issues.push_back("roughness " + std::to_string(mat.roughness) + " outside [0, 1]");
        if (mat.metallic < 0 || mat.metallic > 1)
            issues.push_back("metallic " + std::to_string(mat.metallic) + " outside [0, 1]");
        if (mat.metallic > 0.9 && mat.roughness > 0.9)
            issues.push_back("metallic and rough at once: a metal that scatters like cloth");
        if (mat.emission > 0 && mat.tex_emissive < 0 && lum < 0.05)
            issues.push_back("emissive with a near-black albedo: the glow has no colour");
        for (int slot : {mat.tex_base_color, mat.tex_metallic_roughness, mat.tex_normal,
                         mat.tex_occlusion, mat.tex_emissive}) {
            if (slot < 0 || slot >= static_cast<int>(scene.textures.size())) continue;
            const Texture& t = scene.textures[slot];
            int longest = std::max(t.width, t.height);
            if (longest > 2048)
                issues.push_back("texture '" + t.name + "' is " + std::to_string(longest) +
                                 "px on its longest edge, over the 2048 hero cap");
        }
        double score = clamp01(1.0 - 0.25 * static_cast<double>(issues.size()));
        total += score;
        ++count;
        mats.push_back({{"name", mat.name},
                        {"albedo", {mat.albedo.x, mat.albedo.y, mat.albedo.z}},
                        {"roughness", mat.roughness},
                        {"metallic", mat.metallic},
                        {"emission", mat.emission},
                        {"issues", std::move(issues)},
                        {"score", score}});
    }
    double render_crushed = 0, render_blown = 0;
    if (!mesh_nodes(scene).empty()) {
        Preview img = render_preview(scene, 160, 90, 1);
        std::vector<uint8_t> mask = silhouette_mask(scene, 160, 90);
        RenderStats st = render_stats(img, mask);
        render_crushed = st.crushed;
        render_blown = st.blown;
    }
    double score = count > 0 ? total / count : 0;
    if (render_crushed > 0.5 || render_blown > 0.5) score = std::min(score, 0.5);
    return ok_result("material critique score " + std::to_string(score),
                     {{"materials", std::move(mats)},
                      {"score", score},
                      {"render_crushed", render_crushed},
                      {"render_blown", render_blown}});
}

// B08 — try to break your own asset and report what broke. Every
// stress runs on a copy of the mesh, so the scene is never damaged
// by the test: decimate to 25%, displace by 0.2, shrink to 1% scale.
// A stress "breaks" the asset when it loses watertightness, gains
// non-manifold edges or degenerate faces, or drifts in volume by
// more than 25%.
VerifyResult verify_adversarial_op(const Scene& scene, const nlohmann::json& op) {
    (void)op;
    if (mesh_nodes(scene).empty())
        return fail_result("verify_adversarial: no mesh geometry in the scene");
    nlohmann::json stresses = nlohmann::json::array();
    int broke = 0;
    for (int ni : mesh_nodes(scene)) {
        const Mesh& src = scene.meshes[scene.nodes[ni].mesh];
        MeshStats before = mesh_stats(src);
        // Decimate to 25% of the faces.
        {
            Mesh m = src;
            bool ok = decimate_qem(m, 0.25f, 100000);
            MeshStats after = mesh_stats(m);
            double drift = std::abs(before.signed_volume) > 1e-9
                               ? std::abs(after.signed_volume - before.signed_volume) /
                                     std::abs(before.signed_volume)
                               : 0;
            bool is_broken = !ok || !after.watertight() || drift > 0.25;
            if (is_broken) ++broke;
            stresses.push_back({{"mesh", src.name},
                                {"stress", "decimate_25"},
                                {"watertight_before", before.watertight()},
                                {"watertight_after", after.watertight()},
                                {"volume_drift", drift},
                                {"faces_after", after.faces},
                                {"broke", is_broken}});
        }
        // Displace along normals by 0.2 world units.
        {
            Mesh m = src;
            displace_mesh(m, 0.2f, 1.0f, 7, 3, true);
            MeshStats after = mesh_stats(m);
            double drift = std::abs(before.signed_volume) > 1e-9
                               ? std::abs(after.signed_volume - before.signed_volume) /
                                     std::abs(before.signed_volume)
                               : 0;
            bool is_broken = !after.watertight() || after.non_finite > 0 || drift > 0.25;
            if (is_broken) ++broke;
            stresses.push_back({{"mesh", src.name},
                                {"stress", "displace_0.2"},
                                {"watertight_before", before.watertight()},
                                {"watertight_after", after.watertight()},
                                {"volume_drift", drift},
                                {"non_finite_after", after.non_finite},
                                {"broke", is_broken}});
        }
        // Shrink to 1% scale: numerical robustness at tiny sizes.
        {
            Mesh m = src;
            for (Vec3& p : m.positions) p = p * 0.01f;
            MeshStats after = mesh_stats(m);
            bool is_broken = !after.watertight() || after.non_finite > 0 ||
                             after.degenerate_faces > before.degenerate_faces;
            if (is_broken) ++broke;
            stresses.push_back({{"mesh", src.name},
                                {"stress", "scale_0.01"},
                                {"watertight_before", before.watertight()},
                                {"watertight_after", after.watertight()},
                                {"degenerate_after", after.degenerate_faces},
                                {"non_finite_after", after.non_finite},
                                {"broke", is_broken}});
        }
    }
    // Capture the count before the return: the data argument moves
    // `stresses`, and argument evaluation order is unspecified, so
    // reading stresses.size() inside the message is a use-after-move.
    int n_stresses = static_cast<int>(stresses.size());
    return ok_result(std::to_string(broke) + " of " + std::to_string(n_stresses) +
                         " stresses broke the asset",
                     {{"stresses", std::move(stresses)}, {"broke", broke}});
}

// Shared confidence computation for B09/B10: the measured checks and
// how much each one is trusted. Weights are documented: silhouette
// 0.25, topology 0.30, material 0.25, proportion 0.20. A check that
// cannot be measured (no rig and no brief for proportion) still
// scores, but at low confidence.
struct ConfidenceCheck {
    std::string name;
    double score = 0;
    double weight = 0;
    double confidence = 0;
    std::string reason;
};

std::vector<ConfidenceCheck> confidence_checks(Scene& scene) {
    std::vector<ConfidenceCheck> out;
    std::vector<uint8_t> mask;
    SilhouetteMetrics sm;
    if (!mesh_nodes(scene).empty()) {
        mask = silhouette_mask(scene, 160, 90);
        sm = silhouette_metrics(mask, 160, 90);
    }
    out.push_back({"silhouette", sm.score, 0.25, mask.empty() ? 0.0 : 0.9,
                   mask.empty() ? "no mesh geometry to silhouette"
                                : "projected coverage mask, " + std::to_string(sm.components) +
                                      " components"});
    nlohmann::json topo = topology_json(scene);
    out.push_back({"topology", topology_score(topo), 0.30, 1.0,
                   std::to_string(topo["defects"].size()) + " defect classes"});
    VerifyResult mat = verify_material_critique_op(scene, nlohmann::json::object());
    double mat_score = mat.ok ? mat.data.value("score", 0.0) : 0.0;
    out.push_back({"material", mat_score, 0.25, scene.materials.empty() ? 0.0 : 0.9,
                   scene.materials.empty() ? "no materials in the scene"
                                           : "PBR parameter and render checks"});
    VerifyResult prop = verify_proportion_op(scene, nlohmann::json::object());
    double prop_score = prop.ok ? prop.data.value("score", 0.0) : 0.0;
    std::string basis = prop.ok ? prop.data.value("basis", std::string("generic")) : "none";
    double prop_conf = basis == "rig" ? 0.9 : (basis == "brief" || basis == "rig+brief" ? 0.7 : 0.4);
    out.push_back({"proportion", prop_score, 0.20, prop_conf,
                   "basis " + basis + ": reference-ratio table, not a learned model"});
    return out;
}

// B09 — calibrated per-asset confidence with reasons. "Calibrated"
// here means a weighted aggregate of the measured checks with
// documented weights — it says how much the measurements agree, not
// what a learned model believes.
VerifyResult verify_confidence_op(Scene& scene, const nlohmann::json& op) {
    (void)op;
    if (mesh_nodes(scene).empty())
        return fail_result("verify_confidence: no mesh geometry in the scene");
    std::vector<ConfidenceCheck> checks = confidence_checks(scene);
    nlohmann::json arr = nlohmann::json::array();
    double total = 0, wsum = 0;
    for (const auto& c : checks) {
        arr.push_back({{"name", c.name},
                       {"score", c.score},
                       {"weight", c.weight},
                       {"confidence", c.confidence},
                       {"reason", c.reason}});
        total += c.score * c.weight;
        wsum += c.weight;
    }
    double confidence = wsum > 0 ? total / wsum : 0;
    return ok_result("confidence " + std::to_string(confidence),
                     {{"confidence", confidence}, {"checks", std::move(arr)}});
}

// B10 — surface the uncertainty honestly: the aggregate confidence,
// the weakest check by confidence, and the per-check confidences, so
// "I am 60% sure this matches" is a number with a named reason.
VerifyResult verify_uncertainty_op(Scene& scene, const nlohmann::json& op) {
    (void)op;
    if (mesh_nodes(scene).empty())
        return fail_result("verify_uncertainty: no mesh geometry in the scene");
    std::vector<ConfidenceCheck> checks = confidence_checks(scene);
    nlohmann::json arr = nlohmann::json::array();
    double total = 0, wsum = 0;
    std::string weakest;
    double weakest_conf = 2;
    for (const auto& c : checks) {
        arr.push_back({{"name", c.name},
                       {"score", c.score},
                       {"weight", c.weight},
                       {"confidence", c.confidence},
                       {"reason", c.reason}});
        total += c.score * c.weight;
        wsum += c.weight;
        if (c.confidence < weakest_conf) {
            weakest_conf = c.confidence;
            weakest = c.name;
        }
    }
    double confidence = wsum > 0 ? total / wsum : 0;
    return ok_result("confidence " + std::to_string(confidence) + "; weakest: " + weakest,
                     {{"confidence", confidence},
                      {"weakest", weakest},
                      {"weakest_confidence", weakest_conf},
                      {"checks", std::move(arr)}});
}

// B11 — detect ops the agent claimed but did not apply. `claimed` is
// an array of op dicts (or plain op names). Each claim is matched
// against the Document journal: same op kind, and the same target
// name when the claim names one. A claim with no successful journal
// entry is a hallucination; a claim whose op ran and failed is
// reported as failed, not as applied.
VerifyResult verify_hallucination_guard_op(const Scene& scene, const nlohmann::json& op,
                                           const std::vector<nlohmann::json>& journal) {
    if (!op.contains("claimed") || !op["claimed"].is_array())
        return fail_result("verify_hallucination_guard needs 'claimed': an array of op "
                           "dicts or op names the agent claims to have applied");
    nlohmann::json applied = nlohmann::json::array();
    nlohmann::json hallucinated = nlohmann::json::array();
    nlohmann::json failed = nlohmann::json::array();
    for (const auto& claim : op["claimed"]) {
        std::string kind;
        std::string target;
        if (claim.is_string()) {
            kind = claim.get<std::string>();
        } else if (claim.is_object() && claim.contains("op")) {
            kind = claim["op"].get<std::string>();
            for (const char* key : {"name", "target", "primitive", "mesh"}) {
                if (claim.contains(key) && claim[key].is_string()) {
                    target = claim[key].get<std::string>();
                    break;
                }
            }
        } else {
            hallucinated.push_back({{"claim", claim}, {"reason", "not an op dict or name"}});
            continue;
        }
        bool seen_ok = false, seen_fail = false;
        for (const auto& entry : journal) {
            if (!entry.contains("op") || !entry["op"].is_object()) continue;
            const auto& jop = entry["op"];
            if (jop.value("op", "") != kind) continue;
            if (!target.empty()) {
                std::string jtarget;
                for (const char* key : {"name", "target", "primitive", "mesh"}) {
                    if (jop.contains(key) && jop[key].is_string()) {
                        jtarget = jop[key].get<std::string>();
                        break;
                    }
                }
                // A create claims its primitive as the shape, not the
                // node name: "create cube Box" is the op for node Box.
                if (jtarget != target && jop.value("primitive", "") != target) continue;
            }
            if (entry.value("ok", false)) seen_ok = true;
            else seen_fail = true;
        }
        // A claimed create is also applied when the node it names is
        // in the scene, even if the journal was reset since.
        bool node_present = false;
        if (!target.empty())
            for (const Node& n : scene.nodes)
                if (n.name == target) node_present = true;
        if (seen_ok || node_present) {
            applied.push_back({{"op", kind}, {"target", target}});
        } else if (seen_fail) {
            failed.push_back({{"op", kind},
                              {"target", target},
                              {"reason", "the op ran and failed"}});
        } else {
            hallucinated.push_back({{"op", kind},
                                    {"target", target},
                                    {"reason", "no successful journal entry and no such node"}});
        }
    }
    int total = static_cast<int>(op["claimed"].size());
    // Capture the count before the return: the data argument moves
    // `hallucinated`, and argument evaluation order is unspecified.
    int n_hallucinated = static_cast<int>(hallucinated.size());
    return ok_result(std::to_string(n_hallucinated) + " hallucinated of " +
                         std::to_string(total) + " claimed ops",
                     {{"claimed", total},
                      {"applied", std::move(applied)},
                      {"hallucinated", std::move(hallucinated)},
                      {"failed", std::move(failed)}});
}

// B12 — stop iterating on measured improvement, not a guess. `scores`
// is the measured per-iteration score series; the decision is the
// slope of the last two improvements against `epsilon` (default
// 0.02). A series that is still improving by more than epsilon says
// continue; a flat or falling series says stop, with the reason.
VerifyResult verify_convergence_op(const nlohmann::json& op) {
    if (!op.contains("scores") || !op["scores"].is_array() || op["scores"].size() < 2)
        return fail_result("verify_convergence needs 'scores': at least two measured "
                           "per-iteration scores");
    std::vector<double> scores;
    for (const auto& s : op["scores"]) {
        if (!json_is_number(s))
            return fail_result("verify_convergence: every score must be a number");
        scores.push_back(s.get<double>());
    }
    double epsilon = json_num_key(op, "epsilon", 0.02);
    if (epsilon < 0 || epsilon > 1)
        return fail_result("verify_convergence: epsilon must be 0..1");
    double last = scores[scores.size() - 1] - scores[scores.size() - 2];
    double prev = scores.size() >= 3 ? scores[scores.size() - 2] - scores[scores.size() - 3]
                                     : last;
    double slope = (last + prev) / (scores.size() >= 3 ? 2.0 : 1.0);
    bool stop = last < epsilon;
    std::string reason;
    if (stop)
        reason = "last improvement " + std::to_string(last) + " is below epsilon " +
                 std::to_string(epsilon) + ": stop";
    else
        reason = "last improvement " + std::to_string(last) + " is above epsilon " +
                 std::to_string(epsilon) + ": continue";
    return ok_result(reason,
                     {{"decision", stop ? "stop" : "continue"},
                      {"last_improvement", last},
                      {"mean_recent_improvement", slope},
                      {"epsilon", epsilon},
                      {"scores", op["scores"]}});
}

// B16 — author the pass/fail oracle for a new asset type. The oracle
// is a checks suite in the vocabulary `verify_spec_oracle_run`
// executes (exists/size/count), with reference dimensions per type
// and the role names a built asset must bind to. The oracle is
// returned, not stored: binding it to an asset is the caller's job,
// and an unbound oracle honestly scores 0 on its exists checks.
VerifyResult verify_oracle_synth_op(const nlohmann::json& op) {
    std::string type = lower_copy(json_str_key(op, "type", ""));
    if (type.empty()) return fail_result("verify_oracle_synth needs 'type'");
    nlohmann::json checks = nlohmann::json::array();
    auto exists = [&](const std::string& target, const std::string& shape) {
        checks.push_back({{"kind", "exists"},
                          {"target", target},
                          {"shape", shape},
                          {"description", target + " must exist"}});
    };
    auto size = [&](const std::string& target, double x, double y, double z, double tol) {
        checks.push_back({{"kind", "size"},
                          {"target", target},
                          {"expected", {x, y, z}},
                          {"tolerance", tol},
                          {"description", target + " must measure " + std::to_string(x) + "x" +
                                              std::to_string(y) + "x" + std::to_string(z) +
                                              " m"}});
    };
    auto count = [&](const std::string& target, int n) {
        // The count check counts live instances named <target>,
        // <target>_2, ... — the target is the instance base name.
        checks.push_back({{"kind", "count"},
                          {"target", target},
                          {"expected", n},
                          {"planned", n},
                          {"description", std::to_string(n) + " instances of " + target +
                                              " expected"}});
    };
    if (type == "chair") {
        exists("Seat", "cube");
        exists("Back", "cube");
        exists("Leg", "cube");
        count("Leg", 4);
        size("Seat", 0.5, 0.05, 0.5, 0.10);
        size("Back", 0.5, 0.6, 0.05, 0.10);
    } else if (type == "table") {
        exists("Top", "cube");
        exists("Leg", "cube");
        count("Leg", 4);
        size("Top", 1.2, 0.05, 0.8, 0.10);
    } else if (type == "character") {
        exists("Head", "sphere");
        exists("Torso", "cube");
        exists("Leg.L", "cube");
        exists("Leg.R", "cube");
        size("Head", 0.25, 0.25, 0.25, 0.15);
    } else if (type == "vehicle") {
        exists("Body", "cube");
        exists("Wheel", "cylinder");
        count("Wheel", 4);
        size("Body", 2.0, 0.6, 1.0, 0.10);
    } else if (type == "prop") {
        exists("Prop", "cube");
        size("Prop", 0.5, 0.5, 0.5, 0.20);
    } else if (type == "building") {
        exists("Walls", "cube");
        exists("Roof", "cube");
        size("Walls", 4.0, 3.0, 4.0, 0.10);
    } else {
        return fail_result("verify_oracle_synth: unknown type '" + type +
                           "' (chair, table, character, vehicle, prop, building)");
    }
    nlohmann::json oracle = {{"type", type},
                             {"checks", std::move(checks)},
                             {"note", "role names must match node names when the oracle runs; "
                                      "an unbound oracle scores 0 on its exists checks"}};
    // Capture the count before the return: the data argument moves
    // `oracle`, and argument evaluation order is unspecified.
    int n_checks = static_cast<int>(oracle["checks"].size());
    return ok_result("oracle authored for '" + type + "' (" +
                         std::to_string(n_checks) + " checks)",
                     {{"oracle", std::move(oracle)}});
}

// --- evidence manifest (B17/B18/B19 share this format) -------------------
//
// A manifest is the measured state of an asset at one moment: mesh
// stats with geometry hashes, render and silhouette numbers, the
// topology census, the intent conformance overall when a brief is
// stored, and the op journal. B17 writes one; B18 diffs the live
// scene against one; B19 blocks when the diff is a regression.
nlohmann::json evidence_manifest(const Scene& scene,
                                const std::vector<nlohmann::json>& journal) {
    nlohmann::json meshes = nlohmann::json::array();
    for (int ni : mesh_nodes(scene)) {
        const Mesh& m = scene.meshes[scene.nodes[ni].mesh];
        meshes.push_back(mesh_stats_json(m));
    }
    nlohmann::json manifest = nlohmann::json::object();
    manifest["version"] = 1;
    manifest["meshes"] = std::move(meshes);
    manifest["topology"] = topology_json(scene);
    if (!mesh_nodes(scene).empty()) {
        Preview img = render_preview(scene, 160, 90, 1);
        std::vector<uint8_t> mask = silhouette_mask(scene, 160, 90);
        RenderStats st = render_stats(img, mask);
        SilhouetteMetrics sm = silhouette_metrics(mask, 160, 90);
        manifest["render"] = {{"mean_luminance", st.mean_lum},
                              {"stddev", st.stddev},
                              {"crushed", st.crushed},
                              {"blown", st.blown},
                              {"covered_pixels", st.covered_px}};
        manifest["silhouette"] = {{"coverage", sm.coverage},
                                  {"components", sm.components},
                                  {"hull_ratio", sm.hull_ratio},
                                  {"holes", sm.holes},
                                  {"score", sm.score}};
    }
    if (scene.intent.has_spec) {
        nlohmann::json checks = intent_checks_from_spec(scene, scene.intent.spec,
                                                        scene.intent.plan, scene.intent.style);
        nlohmann::json evaluated = intent_evaluate_checks(scene, journal, checks);
        manifest["conformance"] = evaluated.value("overall", 0.0);
        manifest["brief"] = scene.intent.brief;
    }
    nlohmann::json journal_summary = nlohmann::json::array();
    for (const auto& entry : journal) {
        if (!entry.contains("op") || !entry["op"].is_object()) continue;
        journal_summary.push_back({{"op", entry["op"].value("op", "")},
                                   {"ok", entry.value("ok", false)}});
    }
    manifest["journal"] = std::move(journal_summary);
    return manifest;
}

/// Diff the live scene against a manifest: per mesh, same / changed /
// added / removed, with the geometry hash and the volume drift.
nlohmann::json diff_against_manifest(const Scene& scene, const nlohmann::json& manifest) {
    nlohmann::json out = nlohmann::json::array();
    std::map<std::string, nlohmann::json> base;
    if (manifest.contains("meshes") && manifest["meshes"].is_array())
        for (const auto& m : manifest["meshes"])
            if (m.contains("name")) base[m["name"].get<std::string>()] = m;
    std::set<std::string> live_names;
    for (int ni : mesh_nodes(scene)) {
        const Mesh& m = scene.meshes[scene.nodes[ni].mesh];
        live_names.insert(m.name);
        MeshStats st = mesh_stats(m);
        auto it = base.find(m.name);
        if (it == base.end()) {
            out.push_back({{"name", m.name},
                           {"status", "added"},
                           {"faces", st.faces},
                           {"volume", st.signed_volume}});
            continue;
        }
        bool hash_same = it->second.value("geometry_hash", std::string("")) ==
                         std::to_string(geometry_hash(m));
        double base_vol = it->second.value("volume", 0.0);
        double drift = std::abs(base_vol) > 1e-9
                           ? std::abs(st.signed_volume - base_vol) / std::abs(base_vol)
                           : std::abs(st.signed_volume - base_vol);
        int base_faces = it->second.value("faces", 0);
        bool watertight_before = it->second.value("watertight", true);
        out.push_back({{"name", m.name},
                       {"status", hash_same ? "same" : "changed"},
                       {"hash_match", hash_same},
                       {"volume_drift", drift},
                       {"faces", st.faces},
                       {"faces_before", base_faces},
                       {"watertight", st.watertight()},
                       {"watertight_before", watertight_before},
                       {"boundary_edges", st.boundary_edges},
                       {"boundary_edges_before", it->second.value("boundary_edges", 0)},
                       {"nonmanifold_edges", st.nonmanifold_edges},
                       {"nonmanifold_edges_before", it->second.value("nonmanifold_edges", 0)}});
    }
    for (const auto& [name, m] : base) {
        if (!live_names.count(name))
            out.push_back({{"name", name}, {"status", "removed"}});
    }
    return out;
}

// B17 — bundle renders, metrics, spec and op journal per asset. Writes
// <dir>/preview.png, <dir>/contact_sheet.png and <dir>/manifest.json;
// the manifest is the baseline B18 and B19 read. Writes files; the
// scene itself is unchanged.
VerifyResult verify_evidence_op(Scene& scene, const nlohmann::json& op,
                                const std::vector<nlohmann::json>& journal) {
    std::string dir = json_str_key(op, "dir", "");
    if (dir.empty()) return fail_result("verify_evidence needs 'dir'");
    if (mesh_nodes(scene).empty())
        return fail_result("verify_evidence: no mesh geometry in the scene");
    std::error_code ec;
    std::filesystem::create_directories(dir, ec);
    if (ec) return fail_result("verify_evidence: cannot create " + dir + ": " + ec.message());
    std::string err;
    Preview img = render_preview(scene, 320, 180, 1);
    std::string preview_path = dir + "/preview.png";
    if (!write_png(img, preview_path, err)) return fail_result("verify_evidence: " + err);
    VerifyResult sheet = verify_contact_sheet_op(scene, {{"path", dir + "/contact_sheet.png"}});
    if (!sheet.ok) return fail_result("verify_evidence: " + sheet.message);
    nlohmann::json manifest = evidence_manifest(scene, journal);
    manifest["files"] = {"preview.png", "contact_sheet.png", "manifest.json"};
    if (!write_text_file(dir + "/manifest.json", manifest.dump(2), err))
        return fail_result("verify_evidence: " + err);
    return ok_result("evidence bundle written to " + dir,
                     {{"dir", dir},
                      {"manifest", dir + "/manifest.json"},
                      {"meshes", manifest["meshes"].size()},
                      {"journal_entries", manifest["journal"].size()}});
}

// B18 — detect unintended geometry change between builds: diff the
// live scene against a B17 manifest. A mesh is "changed" when its
// geometry hash differs; the volume drift and the face counts are
// reported alongside, so a change is measured, not just flagged.
VerifyResult verify_self_diff_op(const Scene& scene, const nlohmann::json& op) {
    std::string baseline = json_str_key(op, "baseline", "");
    if (baseline.empty())
        return fail_result("verify_self_diff needs 'baseline': a manifest.json from "
                           "verify_evidence");
    nlohmann::json manifest;
    std::string err;
    if (!read_json_file(baseline, manifest, err)) return fail_result("verify_self_diff: " + err);
    nlohmann::json diff = diff_against_manifest(scene, manifest);
    int changed = 0, added = 0, removed = 0;
    for (const auto& d : diff) {
        std::string st = d.value("status", "");
        if (st == "changed") ++changed;
        if (st == "added") ++added;
        if (st == "removed") ++removed;
    }
    return ok_result(std::to_string(changed) + " changed, " + std::to_string(added) +
                         " added, " + std::to_string(removed) + " removed",
                     {{"changed", changed},
                      {"added", added},
                      {"removed", removed},
                      {"meshes", std::move(diff)}});
}

// B19 — block a change that degrades a known-good asset. The baseline
// is a B17 manifest; a mesh is a regression when it loses
// watertightness, gains boundary or non-manifold edges, drifts in
// volume past `volume_tolerance` (default 0.01), or loses more than
// `faces_tolerance` of its faces (default 0.05). A regression fails
// the op — that is the gate working, not an error — and the data
// names every regression so the caller can fix it.
VerifyResult verify_regression_gate_op(const Scene& scene, const nlohmann::json& op) {
    std::string baseline = json_str_key(op, "baseline", "");
    if (baseline.empty())
        return fail_result("verify_regression_gate needs 'baseline': a manifest.json from "
                           "verify_evidence");
    double vol_tol = json_num_key(op, "volume_tolerance", 0.01);
    double faces_tol = json_num_key(op, "faces_tolerance", 0.05);
    if (vol_tol < 0 || vol_tol > 1 || faces_tol < 0 || faces_tol > 1)
        return fail_result("verify_regression_gate: tolerances must be 0..1");
    nlohmann::json manifest;
    std::string err;
    if (!read_json_file(baseline, manifest, err))
        return fail_result("verify_regression_gate: " + err);
    nlohmann::json diff = diff_against_manifest(scene, manifest);
    nlohmann::json regressions = nlohmann::json::array();
    for (const auto& d : diff) {
        std::string status = d.value("status", "");
        std::string name = d.value("name", "");
        if (status == "removed") {
            regressions.push_back({{"mesh", name}, {"reason", "mesh removed since the baseline"}});
            continue;
        }
        if (status != "changed" && status != "same") continue;
        if (d.value("watertight_before", true) && !d.value("watertight", true))
            regressions.push_back({{"mesh", name}, {"reason", "lost watertightness"}});
        if (d.value("boundary_edges", 0) > d.value("boundary_edges_before", 0))
            regressions.push_back({{"mesh", name},
                                   {"reason", "boundary edges rose from " +
                                                  std::to_string(d.value("boundary_edges_before", 0)) +
                                                  " to " + std::to_string(d.value("boundary_edges", 0))}});
        if (d.value("nonmanifold_edges", 0) > d.value("nonmanifold_edges_before", 0))
            regressions.push_back({{"mesh", name},
                                   {"reason", "non-manifold edges rose from " +
                                                  std::to_string(d.value("nonmanifold_edges_before", 0)) +
                                                  " to " + std::to_string(d.value("nonmanifold_edges", 0))}});
        if (d.value("volume_drift", 0.0) > vol_tol)
            regressions.push_back({{"mesh", name},
                                   {"reason", "volume drifted " +
                                                  std::to_string(d.value("volume_drift", 0.0) * 100.0) +
                                                  "% (tolerance " +
                                                  std::to_string(vol_tol * 100.0) + "%)"}});
        int faces_before = d.value("faces_before", 0);
        int faces = d.value("faces", 0);
        if (faces_before > 0 &&
            static_cast<double>(faces_before - faces) / faces_before > faces_tol)
            regressions.push_back({{"mesh", name},
                                   {"reason", "faces fell from " + std::to_string(faces_before) +
                                                  " to " + std::to_string(faces) + " (tolerance " +
                                                  std::to_string(faces_tol * 100.0) + "%)"}});
    }
    if (!regressions.empty()) {
        // Capture the count before the return: the data argument moves
        // `regressions`, and argument evaluation order is unspecified.
        int n_regressions = static_cast<int>(regressions.size());
        return {false,
                "regression gate: " + std::to_string(n_regressions) + " regression(s)",
                {{"regressions", std::move(regressions)}, {"meshes", std::move(diff)}}};
    }    return ok_result("regression gate: no regressions against the baseline",
                     {{"regressions", std::move(regressions)}, {"meshes", std::move(diff)}});
}

// B20 — execute a compiled conformance suite and report. The suite
// comes from `suite` (an inline {"checks": [...]}, e.g. a B16 oracle)
// or, when omitted, from the stored Family A suite. Each check
// reports its measured value, score and reason; the overall is the
// mean. A check passes at 0.99 or above.
VerifyResult verify_spec_oracle_run_op(Scene& scene, const nlohmann::json& op,
                                      const std::vector<nlohmann::json>& journal) {
    nlohmann::json checks;
    if (op.contains("suite")) {
        if (!op["suite"].is_object() || !op["suite"].contains("checks") ||
            !op["suite"]["checks"].is_array())
            return fail_result("verify_spec_oracle_run: 'suite' must be {\"checks\": [...]}");
        checks = op["suite"]["checks"];
    } else if (op.contains("oracle")) {
        if (!op["oracle"].is_object() || !op["oracle"].contains("checks") ||
            !op["oracle"]["checks"].is_array())
            return fail_result("verify_spec_oracle_run: 'oracle' must be {\"checks\": [...]}");
        checks = op["oracle"]["checks"];
    } else {
        if (!scene.intent.has_suite)
            return fail_result("verify_spec_oracle_run: no stored suite — run intent_to_tests "
                               "first, or pass a suite");
        checks = scene.intent.suite.value("checks", nlohmann::json::array());
    }
    nlohmann::json evaluated = intent_evaluate_checks(scene, journal, checks);
    nlohmann::json results = evaluated.value("checks", nlohmann::json::array());
    int passed = 0;
    for (const auto& c : results)
        if (c.value("score", 0.0) >= 0.99) ++passed;
    double overall = evaluated.value("overall", 0.0);
    // Capture the total before the return: the data argument moves
    // `results`, and argument evaluation order is unspecified.
    int total = static_cast<int>(results.size());
    return ok_result(std::to_string(passed) + " of " + std::to_string(total) +
                         " checks passed (overall " + std::to_string(overall) + ")",
                     {{"passed", passed},
                      {"total", total},
                      {"overall", overall},
                      {"checks", std::move(results)}});
}

}  // namespace kiln
