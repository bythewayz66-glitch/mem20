// Family F — Verification as a service (P13 slice 6, v3.0).
//
// The gate other tools call. See gate.hpp for the limits of what
// this is and is not. Every check measures the live scene; a
// threshold is a named default the caller can override, never a
// hidden constant.

#include "gate.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <map>
#include <set>
#include <tuple>

#include "../core/math.hpp"
#include "scene.hpp"
#include "texture.hpp"

namespace kiln {
namespace {

// ---------------------------------------------------------------------------
// Small helpers
// ---------------------------------------------------------------------------

double clamp01(double v) { return v < 0.0 ? 0.0 : (v > 1.0 ? 1.0 : v); }

bool json_bool(const nlohmann::json& j, const char* key, bool def = false) {
    return j.contains(key) && j[key].is_boolean() ? j[key].get<bool>() : def;
}

std::string json_str(const nlohmann::json& j, const char* key, const std::string& def = "") {
    return j.contains(key) && j[key].is_string() ? j[key].get<std::string>() : def;
}

GateResult ok_result(const std::string& message, nlohmann::json data) {
    GateResult r;
    r.ok = true;
    r.message = message;
    r.data = std::move(data);
    return r;
}

GateResult fail_result(const std::string& message) {
    GateResult r;
    r.ok = false;
    r.message = message;
    return r;
}

/// Indices of mesh nodes, in scene order.
std::vector<int> mesh_nodes(const Scene& s) {
    std::vector<int> out;
    for (int i = 0; i < static_cast<int>(s.nodes.size()); ++i) {
        const Node& n = s.nodes[i];
        if (n.type == NodeType::Mesh && n.mesh >= 0 &&
            n.mesh < static_cast<int>(s.meshes.size()))
            out.push_back(i);
    }
    return out;
}

/// The agent-facing identifier of a mesh: its node name, unique
/// in the scene and the name ops address via "target". Mesh names
/// come from the primitive ("Cube") and repeat across nodes, so they
/// cannot identify a finding.
std::string mesh_label(const Scene& s, int ni) { return s.nodes[ni].name; }

int mesh_triangle_count(const Mesh& m) {
    int tris = 0;
    for (const auto& f : m.faces) tris += static_cast<int>(f.v.size()) - 2;
    return tris;
}

int mesh_quad_count(const Mesh& m) {
    int quads = 0;
    for (const auto& f : m.faces)
        if (f.v.size() == 4) ++quads;
    return quads;
}

double tri_area(Vec3 a, Vec3 b, Vec3 c) {
    Vec3 ab = b - a, ac = c - a;
    Vec3 cr{ab.y * ac.z - ab.z * ac.y, ab.z * ac.x - ab.x * ac.z,
            ab.x * ac.y - ab.y * ac.x};
    return 0.5 * std::sqrt(cr.x * cr.x + cr.y * cr.y + cr.z * cr.z);
}

/// One triangulated face, with its source face index and corner
/// attribute indices (three per triangle, fan order, matching
/// CornerAttr layout). A face with fewer than 3 vertices contributes
/// nothing; a face whose indices run past the position array is
/// reported as degenerate by the caller, never dereferenced here.
struct Tri {
    int face = -1;
    uint32_t v[3] = {0, 0, 0};
    int attr = -1;  // index of the first of 3 CornerAttr entries, or -1
};

std::vector<Tri> triangulate(const Mesh& m) {
    std::vector<Tri> out;
    int attr_base = 0;
    for (int fi = 0; fi < static_cast<int>(m.faces.size()); ++fi) {
        const Face& f = m.faces[fi];
        int ntris = static_cast<int>(f.v.size()) - 2;
        if (ntris <= 0) {
            attr_base += std::max(0, ntris);
            continue;
        }
        bool idx_ok = true;
        for (uint32_t vi : f.v)
            if (vi >= m.positions.size()) idx_ok = false;
        if (idx_ok) {
            for (int i = 1; i + 1 < static_cast<int>(f.v.size()); ++i) {
                Tri t;
                t.face = fi;
                t.v[0] = f.v[0];
                t.v[1] = f.v[i];
                t.v[2] = f.v[i + 1];
                t.attr = (3 * attr_base + 3 * (i - 1) + 3 <=
                              static_cast<int>(m.corner_attr.size()))
                             ? 3 * attr_base + 3 * (i - 1)
                             : -1;
                out.push_back(t);
            }
        }
        attr_base += ntris;
    }
    return out;
}

/// World-space positions of one mesh node.
std::vector<Vec3> world_positions(const Scene& s, int node_index) {
    const Node& n = s.nodes[node_index];
    const Mesh& m = s.meshes[n.mesh];
    Mat4 w = s.world_matrix(node_index);
    std::vector<Vec3> out;
    out.reserve(m.positions.size());
    for (const Vec3& p : m.positions) out.push_back(transform_point(w, p));
    return out;
}

void bounds_of(const std::vector<Vec3>& pts, double lo[3], double hi[3]) {
    lo[0] = lo[1] = lo[2] = 1e30;
    hi[0] = hi[1] = hi[2] = -1e30;
    for (const Vec3& p : pts) {
        lo[0] = std::min(lo[0], static_cast<double>(p.x));
        lo[1] = std::min(lo[1], static_cast<double>(p.y));
        lo[2] = std::min(lo[2], static_cast<double>(p.z));
        hi[0] = std::max(hi[0], static_cast<double>(p.x));
        hi[1] = std::max(hi[1], static_cast<double>(p.y));
        hi[2] = std::max(hi[2], static_cast<double>(p.z));
    }
    if (pts.empty()) lo[0] = lo[1] = lo[2] = hi[0] = hi[1] = hi[2] = 0.0;
}

double bbox_diag(const double lo[3], const double hi[3]) {
    double dx = hi[0] - lo[0], dy = hi[1] - lo[1], dz = hi[2] - lo[2];
    return std::sqrt(dx * dx + dy * dy + dz * dz);
}

bool aabb_overlap(const double alo[3], const double ahi[3], const double blo[3],
                  const double bhi[3]) {
    for (int a = 0; a < 3; ++a)
        if (ahi[a] < blo[a] || bhi[a] < alo[a]) return false;
    return true;
}

// ---------------------------------------------------------------------------
// Findings
// ---------------------------------------------------------------------------

struct GateFinding {
    std::string code;
    std::string severity;  // "fail" | "warn" | "info"
    std::string mesh;
    std::string message;
    nlohmann::json location = nlohmann::json::object();
};

nlohmann::json finding_json(const GateFinding& f) {
    nlohmann::json j = {{"code", f.code},
                        {"severity", f.severity},
                        {"mesh", f.mesh},
                        {"message", f.message},
                        {"location", f.location}};
    return j;
}

int count_severity(const std::vector<GateFinding>& fs, const char* sev) {
    int n = 0;
    for (const auto& f : fs)
        if (f.severity == sev) ++n;
    return n;
}

// ---------------------------------------------------------------------------
// Budgets and thresholds (named defaults, overridable per call)
// ---------------------------------------------------------------------------

struct GateBudgets {
    int max_tris_per_mesh = 65535;
    int max_total_tris = 1000000;
    int max_materials = 16;
    int max_textures = 32;
    int max_texture_px = 4096;
    double max_texture_memory_mb = 256.0;
    int max_draw_calls = 512;
    int max_slots_per_material = 5;
    // LOD ceilings, mirroring budgets.py: LOD1 60%, LOD2 30%, LOD3 15%.
    double lod_ceiling[3] = {0.6, 0.3, 0.15};
    double texel_cv_warn = 0.5;   // coefficient of variation that warns
    double texel_cv_fail = 1.0;   // ... and that fails
    double normal_weak_deg = 2.0;   // mean deviation under this: wasted map
    double normal_strong_deg = 45.0;  // mean deviation over this: too strong
    double scale_outlier_factor = 10.0;  // bbox diag vs median
    int shader_warn_variants = 256;
    int shader_fail_variants = 1024;
};

GateBudgets parse_budgets(const nlohmann::json& op) {
    GateBudgets b;
    const nlohmann::json* src = &op;
    nlohmann::json empty;
    if (op.contains("budgets") && op["budgets"].is_object()) src = &op["budgets"];
    auto geti = [&](const char* key, int cur) {
        return src->contains(key) && (*src)[key].is_number_integer()
                   ? (*src)[key].get<int>()
                   : cur;
    };
    auto getd = [&](const char* key, double cur) {
        return src->contains(key) && (*src)[key].is_number() ? (*src)[key].get<double>()
                                                              : cur;
    };
    b.max_tris_per_mesh = geti("max_tris_per_mesh", b.max_tris_per_mesh);
    b.max_total_tris = geti("max_total_tris", b.max_total_tris);
    b.max_materials = geti("max_materials", b.max_materials);
    b.max_textures = geti("max_textures", b.max_textures);
    b.max_texture_px = geti("max_texture_px", b.max_texture_px);
    b.max_texture_memory_mb = getd("max_texture_memory_mb", b.max_texture_memory_mb);
    b.max_draw_calls = geti("max_draw_calls", b.max_draw_calls);
    b.max_slots_per_material = geti("max_slots_per_material", b.max_slots_per_material);
    b.texel_cv_warn = getd("texel_cv_warn", b.texel_cv_warn);
    b.texel_cv_fail = getd("texel_cv_fail", b.texel_cv_fail);
    b.normal_weak_deg = getd("normal_weak_deg", b.normal_weak_deg);
    b.normal_strong_deg = getd("normal_strong_deg", b.normal_strong_deg);
    b.scale_outlier_factor = getd("scale_outlier_factor", b.scale_outlier_factor);
    b.shader_warn_variants = geti("shader_warn_variants", b.shader_warn_variants);
    b.shader_fail_variants = geti("shader_fail_variants", b.shader_fail_variants);
    return b;
}

nlohmann::json budgets_json(const GateBudgets& b) {
    return {{"max_tris_per_mesh", b.max_tris_per_mesh},
            {"max_total_tris", b.max_total_tris},
            {"max_materials", b.max_materials},
            {"max_textures", b.max_textures},
            {"max_texture_px", b.max_texture_px},
            {"max_texture_memory_mb", b.max_texture_memory_mb},
            {"max_draw_calls", b.max_draw_calls},
            {"max_slots_per_material", b.max_slots_per_material},
            {"texel_cv_warn", b.texel_cv_warn},
            {"texel_cv_fail", b.texel_cv_fail},
            {"normal_weak_deg", b.normal_weak_deg},
            {"normal_strong_deg", b.normal_strong_deg},
            {"scale_outlier_factor", b.scale_outlier_factor},
            {"shader_warn_variants", b.shader_warn_variants},
            {"shader_fail_variants", b.shader_fail_variants}};
}

/// Resolve an optional "mesh" filter: node name, mesh name, or node
/// index. Empty filter matches every mesh node. Returns false with a
/// message when the filter names nothing.
bool resolve_mesh_filter(const Scene& s, const nlohmann::json& op,
                         std::vector<int>& out, std::string& err) {
    std::vector<int> all = mesh_nodes(s);
    if (!op.contains("mesh") || op["mesh"].is_null()) {
        out = all;
        return true;
    }
    if (op["mesh"].is_number_integer()) {
        int idx = op["mesh"].get<int>();
        if (idx < 0 || idx >= static_cast<int>(s.nodes.size()) ||
            s.nodes[idx].type != NodeType::Mesh || s.nodes[idx].mesh < 0) {
            err = "no mesh node at index " + std::to_string(idx);
            return false;
        }
        out = {idx};
        return true;
    }
    if (op["mesh"].is_string()) {
        std::string name = op["mesh"].get<std::string>();
        for (int ni : all) {
            if (s.nodes[ni].name == name || s.meshes[s.nodes[ni].mesh].name == name) {
                out = {ni};
                return true;
            }
        }
        err = "no mesh named '" + name + "'";
        return false;
    }
    err = "mesh must be a node name, a mesh name, or a node index";
    return false;
}

bool is_proxy_name(const std::string& name) {
    return name.rfind("COL_", 0) == 0 || name.rfind("UCX_", 0) == 0;
}

/// Naming convention, documented in RPC.md: PascalCase names made of
/// letters, digits and underscores, starting with an uppercase
/// letter, no spaces. Applies to meshes, nodes, materials and
/// textures alike.
bool name_ok(const std::string& name) {
    if (name.empty()) return false;
    unsigned char c0 = static_cast<unsigned char>(name[0]);
    if (c0 < 'A' || c0 > 'Z') return false;
    for (size_t i = 1; i < name.size(); ++i) {
        unsigned char c = static_cast<unsigned char>(name[i]);
        bool ok = (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
                  (c >= '0' && c <= '9') || c == '_';
        if (!ok) return false;
    }
    return true;
}

std::string sanitize_name(const std::string& name) {
    std::string out;
    for (char ch : name) {
        unsigned char c = static_cast<unsigned char>(ch);
        bool ok = (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
                  (c >= '0' && c <= '9') || c == '_';
        if (ok) out.push_back(ch);
    }
    if (out.empty()) out = "Asset";
    if (out[0] >= 'a' && out[0] <= 'z') out[0] = static_cast<char>(out[0] - 'a' + 'A');
    if (out[0] < 'A' || out[0] > 'Z') out = "Asset_" + out;
    return out;
}

// ---------------------------------------------------------------------------
// Per-check measurements. Each returns its findings; the op wrappers
// below add the per-check detail payloads.
// ---------------------------------------------------------------------------

/// Edge census: map from unordered vertex pair to the faces using it.
struct EdgeInfo {
    int count = 0;
    std::vector<int> faces;
};

std::map<std::pair<uint32_t, uint32_t>, EdgeInfo> edge_census(const Mesh& m) {
    std::map<std::pair<uint32_t, uint32_t>, EdgeInfo> census;
    for (int fi = 0; fi < static_cast<int>(m.faces.size()); ++fi) {
        const Face& f = m.faces[fi];
        for (size_t i = 0; i < f.v.size(); ++i) {
            uint32_t a = f.v[i], b = f.v[(i + 1) % f.v.size()];
            if (a > b) std::swap(a, b);
            EdgeInfo& e = census[{a, b}];
            e.count += 1;
            e.faces.push_back(fi);
        }
    }
    return census;
}

std::vector<GateFinding> check_topology(const Scene& s, const std::vector<int>& nodes) {
    std::vector<GateFinding> out;
    for (int ni : nodes) {
        const Mesh& m = s.meshes[s.nodes[ni].mesh];
        const std::string name = mesh_label(s, ni);
        MeshStats st = mesh_stats(m);
        if (st.boundary_edges > 0) {
            out.push_back({"holes", "fail", name,
                           std::to_string(st.boundary_edges) +
                               " boundary edges: the surface is open",
                           {{"boundary_edges", st.boundary_edges}}});
        }
        if (st.nonmanifold_edges > 0) {
            out.push_back({"nonmanifold_edge", "fail", name,
                           std::to_string(st.nonmanifold_edges) +
                               " edges shared by more than two faces",
                           {{"nonmanifold_edges", st.nonmanifold_edges}}});
        }
        if (st.degenerate_faces > 0) {
            out.push_back({"degenerate_face", "fail", name,
                           std::to_string(st.degenerate_faces) + " zero-area faces",
                           {{"degenerate_faces", st.degenerate_faces}}});
        }
        if (st.non_finite > 0) {
            out.push_back({"non_finite", "fail", name,
                           std::to_string(st.non_finite) +
                               " vertices with NaN or infinite coordinates",
                           {{"non_finite", st.non_finite}}});
        }
        if (st.signed_volume < -1e-9) {
            out.push_back({"inverted_winding", "fail", name,
                           "negative signed volume: faces wind inward",
                           {{"signed_volume", st.signed_volume}}});
        }
    }
    return out;
}

std::vector<GateFinding> check_budgets(const Scene& s, const std::vector<int>& nodes,
                                       const GateBudgets& b) {
    std::vector<GateFinding> out;
    int total_tris = 0;
    for (int ni : nodes) {
        const Mesh& m = s.meshes[s.nodes[ni].mesh];
        const std::string name = mesh_label(s, ni);
        int tris = mesh_triangle_count(m);
        total_tris += tris;
        if (tris > b.max_tris_per_mesh) {
            out.push_back({"over_budget_tris", "fail", name,
                           std::to_string(tris) + " triangles exceeds per-mesh budget " +
                               std::to_string(b.max_tris_per_mesh),
                           {{"triangles", tris},
                            {"limit", b.max_tris_per_mesh}}});
        }
    }
    if (total_tris > b.max_total_tris) {
        out.push_back({"over_budget_tris", "fail", "",
                       std::to_string(total_tris) + " total triangles exceeds budget " +
                           std::to_string(b.max_total_tris),
                       {{"triangles", total_tris}, {"limit", b.max_total_tris}}});
    }
    if (static_cast<int>(s.materials.size()) > b.max_materials) {
        out.push_back({"over_budget_materials", "fail", "",
                       std::to_string(s.materials.size()) +
                           " materials exceeds budget " +
                           std::to_string(b.max_materials),
                       {{"materials", static_cast<int>(s.materials.size())},
                        {"limit", b.max_materials}}});
    }
    if (static_cast<int>(s.textures.size()) > b.max_textures) {
        out.push_back({"over_budget_textures", "fail", "",
                       std::to_string(s.textures.size()) +
                           " textures exceeds budget " + std::to_string(b.max_textures),
                       {{"textures", static_cast<int>(s.textures.size())},
                        {"limit", b.max_textures}}});
    }
    double total_mem_mb = 0.0;
    for (const auto& t : s.textures) {
        int longest = std::max(t.width, t.height);
        if (longest > b.max_texture_px) {
            out.push_back({"texture_too_large", "fail", t.name,
                           "longest edge " + std::to_string(longest) + "px exceeds budget " +
                               std::to_string(b.max_texture_px) + "px",
                           {{"width", t.width},
                            {"height", t.height},
                            {"limit", b.max_texture_px}}});
        }
        // Stored bytes plus a 4/3 mip-chain factor.
        total_mem_mb += static_cast<double>(t.bytes.size()) * 4.0 / 3.0 / 1e6;
    }
    if (total_mem_mb > b.max_texture_memory_mb) {
        out.push_back({"texture_memory_over", "fail", "",
                       "texture memory " + std::to_string(total_mem_mb) +
                           " MB exceeds budget " +
                           std::to_string(b.max_texture_memory_mb) + " MB",
                       {{"memory_mb", total_mem_mb},
                        {"limit", b.max_texture_memory_mb}}});
    }
    return out;
}

std::vector<GateFinding> check_material_slots(const Scene& s, const GateBudgets& b) {
    std::vector<GateFinding> out;
    for (const auto& mat : s.materials) {
        int slots = 0;
        if (mat.tex_base_color >= 0) ++slots;
        if (mat.tex_metallic_roughness >= 0) ++slots;
        if (mat.tex_normal >= 0) ++slots;
        if (mat.tex_occlusion >= 0) ++slots;
        if (mat.tex_emissive >= 0) ++slots;
        if (slots > b.max_slots_per_material) {
            out.push_back({"material_slots_over", "fail", mat.name,
                           std::to_string(slots) + " texture slots exceeds budget " +
                               std::to_string(b.max_slots_per_material),
                           {{"slots", slots}, {"limit", b.max_slots_per_material}}});
        }
    }
    return out;
}

/// UV overlap: a 16x16 grid over UV space; a face overlaps when it
/// shares a cell with another face. The cell test uses the face's UV
/// bounding box, which is conservative — a face is reported only
/// when its box actually shares a cell, and the heatmap shows the
/// measured counts so the report can be argued with.
std::vector<GateFinding> check_uv(const Scene& s, const std::vector<int>& nodes,
                                  nlohmann::json& detail) {
    std::vector<GateFinding> out;
    detail = nlohmann::json::array();
    const int grid = 16;
    for (int ni : nodes) {
        const Mesh& m = s.meshes[s.nodes[ni].mesh];
        const std::string name = mesh_label(s, ni);
        std::vector<Tri> tris = triangulate(m);
        std::vector<std::vector<int>> cells(grid * grid);
        int faces_with_uv = 0;
        int out_of_range = 0;
        int tri_id = 0;
        for (const Tri& t : tris) {
            ++tri_id;
            if (t.attr < 0) continue;
            Vec2 uv[3];
            bool has = true;
            for (int k = 0; k < 3; ++k) {
                const CornerAttr& ca = m.corner_attr[t.attr + k];
                if (!ca.has_uv) has = false;
                uv[k] = ca.uv;
            }
            if (!has) continue;
            ++faces_with_uv;
            double ulo = 1e30, uhi = -1e30, vlo = 1e30, vhi = -1e30;
            for (int k = 0; k < 3; ++k) {
                ulo = std::min(ulo, static_cast<double>(uv[k].x));
                uhi = std::max(uhi, static_cast<double>(uv[k].x));
                vlo = std::min(vlo, static_cast<double>(uv[k].y));
                vhi = std::max(vhi, static_cast<double>(uv[k].y));
            }
            if (ulo < 0.0 || uhi > 1.0 || vlo < 0.0 || vhi > 1.0) ++out_of_range;
            int cu0 = std::max(0, std::min(grid - 1, static_cast<int>(std::floor(ulo * grid))));
            int cu1 = std::max(0, std::min(grid - 1, static_cast<int>(std::floor(uhi * grid))));
            int cv0 = std::max(0, std::min(grid - 1, static_cast<int>(std::floor(vlo * grid))));
            int cv1 = std::max(0, std::min(grid - 1, static_cast<int>(std::floor(vhi * grid))));
            for (int cu = cu0; cu <= cu1; ++cu)
                for (int cv = cv0; cv <= cv1; ++cv) cells[cv * grid + cu].push_back(tri_id);
        }
        std::set<int> overlapping_faces;
        nlohmann::json heatmap = nlohmann::json::array();
        int hottest = 0;
        for (int c = 0; c < grid * grid; ++c) {
            heatmap.push_back(static_cast<int>(cells[c].size()));
            hottest = std::max(hottest, static_cast<int>(cells[c].size()));
            if (cells[c].size() > 1)
                for (int f : cells[c]) overlapping_faces.insert(f);
        }
        double fraction = faces_with_uv > 0
                              ? static_cast<double>(overlapping_faces.size()) / faces_with_uv
                              : 0.0;
        nlohmann::json entry = {{"mesh", name},
                                {"faces_with_uv", faces_with_uv},
                                {"overlap_triangles",
                                 static_cast<int>(overlapping_faces.size())},
                                {"overlap_fraction", fraction},
                                {"hottest_cell", hottest},
                                {"out_of_range_faces", out_of_range},
                                {"heatmap", heatmap}};
        detail.push_back(entry);
        if (faces_with_uv == 0) {
            out.push_back({"no_uvs", "info", name, "mesh has no UVs to check",
                           {{"faces_with_uv", 0}}});
        } else {
            if (fraction > 0.0) {
                out.push_back({"uv_overlap", "warn", name,
                               std::to_string(overlapping_faces.size()) + " of " +
                                   std::to_string(faces_with_uv) +
                                   " UV triangles share a heatmap cell",
                               {{"overlap_fraction", fraction},
                                {"overlap_triangles",
                                 static_cast<int>(overlapping_faces.size())}}});
            }
            if (out_of_range > 0) {
                out.push_back({"uv_out_of_range", "warn", name,
                               std::to_string(out_of_range) +
                                   " faces have UVs outside [0, 1]",
                               {{"out_of_range_faces", out_of_range}}});
            }
        }
    }
    return out;
}

/// Texel density per face: sqrt(uv_area * texel_count / world_area),
/// in texels per world unit, using the mesh node's base-colour
/// texture. The report is the mean / stddev / min / max and the
/// coefficient of variation; faces further than 2x from the mean
/// (or under 0.5x) are listed as outliers.
std::vector<GateFinding> check_texel(const Scene& s, const std::vector<int>& nodes,
                                     const GateBudgets& b, nlohmann::json& detail) {
    std::vector<GateFinding> out;
    detail = nlohmann::json::array();
    for (int ni : nodes) {
        const Node& n = s.nodes[ni];
        const Mesh& m = s.meshes[n.mesh];
        const std::string name = mesh_label(s, ni);
        double tex_w = 0, tex_h = 0;
        std::string tex_name;
        if (n.material >= 0 && n.material < static_cast<int>(s.materials.size())) {
            const Material& mat = s.materials[n.material];
            if (mat.tex_base_color >= 0 &&
                mat.tex_base_color < static_cast<int>(s.textures.size())) {
                const Texture& t = s.textures[mat.tex_base_color];
                tex_w = t.width;
                tex_h = t.height;
                tex_name = t.name;
            }
        }
        std::vector<Tri> tris = triangulate(m);
        std::vector<double> densities;
        std::vector<int> density_faces;
        int faces_without_texture = 0;
        for (const Tri& t : tris) {
            if (t.attr < 0) continue;
            bool has = true;
            Vec2 uv[3];
            for (int k = 0; k < 3; ++k) {
                const CornerAttr& ca = m.corner_attr[t.attr + k];
                if (!ca.has_uv) has = false;
                uv[k] = ca.uv;
            }
            if (!has) continue;
            if (tex_w <= 0 || tex_h <= 0) {
                ++faces_without_texture;
                continue;
            }
            double uv_area = std::abs((uv[1].x - uv[0].x) * (uv[2].y - uv[0].y) -
                                      (uv[2].x - uv[0].x) * (uv[1].y - uv[0].y)) *
                             0.5;
            double world_area = tri_area(m.positions[t.v[0]], m.positions[t.v[1]],
                                         m.positions[t.v[2]]);
            if (world_area <= 1e-12 || uv_area <= 0.0) continue;
            densities.push_back(std::sqrt(uv_area * tex_w * tex_h / world_area));
            density_faces.push_back(t.face);
        }
        nlohmann::json entry = {{"mesh", name},
                                {"texture", tex_name},
                                {"faces_measured", static_cast<int>(densities.size())},
                                {"faces_without_texture", faces_without_texture}};
        if (densities.empty()) {
            entry["density"] = nullptr;
            detail.push_back(entry);
            out.push_back({"no_texel_density", "info", name,
                           "no face has both UVs and a base-colour texture to measure",
                           {{"faces_without_texture", faces_without_texture}}});
            continue;
        }
        double mean = 0.0;
        for (double d : densities) mean += d;
        mean /= densities.size();
        double var = 0.0, mn = densities[0], mx = densities[0];
        for (double d : densities) {
            var += (d - mean) * (d - mean);
            mn = std::min(mn, d);
            mx = std::max(mx, d);
        }
        double stddev = std::sqrt(var / densities.size());
        double cv = mean > 0.0 ? stddev / mean : 0.0;
        nlohmann::json outliers = nlohmann::json::array();
        for (size_t i = 0; i < densities.size(); ++i) {
            if (densities[i] > 2.0 * mean || densities[i] < 0.5 * mean) {
                outliers.push_back({{"face", density_faces[i]},
                                    {"density", densities[i]},
                                    {"ratio", mean > 0.0 ? densities[i] / mean : 0.0}});
                if (outliers.size() >= 20) break;
            }
        }
        entry["density"] = {{"mean", mean},
                            {"stddev", stddev},
                            {"min", mn},
                            {"max", mx},
                            {"cv", cv},
                            {"outliers", outliers}};
        detail.push_back(entry);
        if (cv > b.texel_cv_fail) {
            out.push_back({"texel_density_variance", "fail", name,
                           "texel-density coefficient of variation " +
                               std::to_string(cv) + " exceeds " +
                               std::to_string(b.texel_cv_fail),
                           {{"cv", cv}, {"mean", mean}}});
        } else if (cv > b.texel_cv_warn) {
            out.push_back({"texel_density_variance", "warn", name,
                           "texel-density coefficient of variation " +
                               std::to_string(cv) + " exceeds " +
                               std::to_string(b.texel_cv_warn),
                           {{"cv", cv}, {"mean", mean}}});
        }
    }
    return out;
}

/// Normal-map strength: decode the PNG normal map and measure the
/// mean angular deviation of its texel normals from flat (0, 0, 1),
/// with the material's normal_scale applied to the tangent-space XY
/// (glTF normalTexture.scale semantics, v4.5) — the strength a
/// renderer actually applies, so the `normal_strength` repair the
/// gate names re-validates under the same numbers. The raw map
/// measurement rides along as `map_mean_deg`. A nearly flat effective
/// map is a wasted texture; a wildly tilted one is a strength error.
/// JPEG normal maps are refused (kiln has no JPEG decoder) and
/// reported, never silently skipped.
std::vector<GateFinding> check_normal(const Scene& s, const std::vector<int>& nodes,
                                      const GateBudgets& b, nlohmann::json& detail) {
    std::vector<GateFinding> out;
    detail = nlohmann::json::array();
    for (int ni : nodes) {
        const Node& n = s.nodes[ni];
        const std::string name = mesh_label(s, ni);
        const Texture* tex = nullptr;
        const Material* material = nullptr;
        if (n.material >= 0 && n.material < static_cast<int>(s.materials.size())) {
            const Material& mat = s.materials[n.material];
            material = &mat;
            if (mat.tex_normal >= 0 && mat.tex_normal < static_cast<int>(s.textures.size()))
                tex = &s.textures[mat.tex_normal];
        }
        nlohmann::json entry = {{"mesh", name}};
        if (tex == nullptr) {
            entry["texture"] = nullptr;
            detail.push_back(entry);
            out.push_back({"no_normal_map", "info", name, "mesh has no normal map",
                           nlohmann::json::object()});
            continue;
        }
        entry["texture"] = tex->name;
        if (tex->mime_type == "image/jpeg") {
            entry["strength"] = nullptr;
            detail.push_back(entry);
            out.push_back({"normal_map_unreadable", "info", name,
                           "normal map '" + tex->name +
                               "' is JPEG, which kiln cannot decode; strength not measured",
                           {{"texture", tex->name}}});
            continue;
        }
        const double scale = material != nullptr ? material->normal_scale : 1.0;
        NormalStrength eff, raw;
        std::string err;
        if (!measure_normal_strength(tex->bytes, scale, eff, err) ||
            !measure_normal_strength(tex->bytes, 1.0, raw, err)) {
            entry["strength"] = nullptr;
            detail.push_back(entry);
            out.push_back({"normal_map_unreadable", "warn", name,
                           "normal map '" + tex->name + "' is unreadable: " + err,
                           {{"texture", tex->name}}});
            continue;
        }
        const double mean_deg = eff.mean_deg;
        entry["strength"] = {{"mean_deg", mean_deg},
                             {"p95_deg", eff.p95_deg},
                             {"max_deg", eff.max_deg},
                             {"map_mean_deg", raw.mean_deg},
                             {"normal_scale", scale}};
        detail.push_back(entry);
        const nlohmann::json location = {
            {"mean_deg", mean_deg},
            {"map_mean_deg", raw.mean_deg},
            {"normal_scale", scale},
            {"material", material != nullptr ? material->name : std::string()}};
        if (mean_deg < b.normal_weak_deg) {
            out.push_back({"normal_strength", "warn", name,
                           "normal map effective mean deviation " +
                               std::to_string(mean_deg) + " deg is under " +
                               std::to_string(b.normal_weak_deg) +
                               " deg: the map is nearly flat",
                           location});
        } else if (mean_deg > b.normal_strong_deg) {
            out.push_back({"normal_strength", "warn", name,
                           "normal map effective mean deviation " +
                               std::to_string(mean_deg) + " deg exceeds " +
                               std::to_string(b.normal_strong_deg) + " deg",
                           location});
        }
    }
    return out;
}

std::vector<GateFinding> check_lod(const Scene& s, const std::vector<int>& nodes,
                                   const GateBudgets& b, nlohmann::json& detail) {
    std::vector<GateFinding> out;
    detail = nlohmann::json::array();
    for (int ni : nodes) {
        const Mesh& m = s.meshes[s.nodes[ni].mesh];
        const std::string name = mesh_label(s, ni);
        nlohmann::json entry = {{"mesh", name}};
        if (m.lods.empty()) {
            entry["levels"] = nlohmann::json::array();
            detail.push_back(entry);
            out.push_back({"no_lods", "info", name, "mesh has no LOD levels",
                           nlohmann::json::object()});
            continue;
        }
        int base_tris = mesh_triangle_count(m);
        nlohmann::json levels = nlohmann::json::array();
        int prev = base_tris;
        for (size_t li = 0; li < m.lods.size(); ++li) {
            const LodLevel& lvl = m.lods[li];
            int tris = 0;
            for (const auto& f : lvl.faces) tris += static_cast<int>(f.v.size()) - 2;
            double ratio = base_tris > 0 ? static_cast<double>(tris) / base_tris : 0.0;
            // Validate the level as a mesh in its own right.
            Mesh tmp;
            tmp.positions = lvl.positions;
            tmp.faces = lvl.faces;
            MeshStats st = mesh_stats(tmp);
            bool valid = st.degenerate_faces == 0 && st.non_finite == 0;
            nlohmann::json lv = {{"level", static_cast<int>(li) + 1},
                                 {"triangles", tris},
                                 {"ratio", ratio},
                                 {"valid", valid},
                                 {"degenerate_faces", st.degenerate_faces},
                                 {"non_finite", st.non_finite}};
            if (li < 3) lv["ceiling"] = b.lod_ceiling[li];
            levels.push_back(lv);
            if (tris >= prev) {
                out.push_back({"lod_not_reducing", "fail", name,
                               "LOD" + std::to_string(li + 1) + " has " +
                                   std::to_string(tris) + " triangles, not fewer than the " +
                                   std::to_string(prev) + " before it",
                               {{"level", static_cast<int>(li) + 1},
                                {"triangles", tris},
                                {"previous", prev}}});
            }
            if (li < 3 && ratio > b.lod_ceiling[li]) {
                out.push_back({"lod_over_ceiling", "fail", name,
                               "LOD" + std::to_string(li + 1) + " ratio " +
                                   std::to_string(ratio) + " exceeds ceiling " +
                                   std::to_string(b.lod_ceiling[li]),
                               {{"level", static_cast<int>(li) + 1},
                                {"ratio", ratio},
                                {"ceiling", b.lod_ceiling[li]}}});
            }
            if (!valid) {
                out.push_back({"lod_invalid", "fail", name,
                               "LOD" + std::to_string(li + 1) + " has " +
                                   std::to_string(st.degenerate_faces) +
                                   " degenerate faces and " +
                                   std::to_string(st.non_finite) + " non-finite vertices",
                               {{"level", static_cast<int>(li) + 1},
                                {"degenerate_faces", st.degenerate_faces},
                                {"non_finite", st.non_finite}}});
            }
            prev = tris;
        }
        entry["levels"] = levels;
        entry["base_triangles"] = base_tris;
        detail.push_back(entry);
    }
    return out;
}

std::vector<GateFinding> check_collision(const Scene& s, const std::vector<int>& nodes,
                                        bool require_collision, nlohmann::json& detail) {
    std::vector<GateFinding> out;
    detail = nlohmann::json::array();
    std::vector<int> proxies;
    std::vector<int> visuals;
    for (int ni : nodes) {
        if (is_proxy_name(s.nodes[ni].name)) proxies.push_back(ni);
        else visuals.push_back(ni);
    }
    for (int vi : visuals) {
        const std::string vname = mesh_label(s, vi);
        std::vector<Vec3> vpts = world_positions(s, vi);
        double vlo[3], vhi[3];
        bounds_of(vpts, vlo, vhi);
        double vdiag = bbox_diag(vlo, vhi);
        double tol = 0.01 * vdiag;
        std::string proxy_name;
        bool enclosed = false;
        for (int pi : proxies) {
            std::vector<Vec3> ppts = world_positions(s, pi);
            double plo[3], phi[3];
            bounds_of(ppts, plo, phi);
            bool contains = true;
            for (int a = 0; a < 3; ++a)
                if (plo[a] > vlo[a] + tol || phi[a] < vhi[a] - tol) contains = false;
            if (contains) {
                enclosed = true;
                proxy_name = s.nodes[pi].name;
                break;
            }
        }
        nlohmann::json entry = {{"mesh", vname},
                                {"proxy", proxy_name.empty() ? nullptr : nlohmann::json(proxy_name)},
                                {"enclosed", enclosed}};
        detail.push_back(entry);
        if (proxy_name.empty() && !proxies.empty()) {
            out.push_back({"collision_not_enclosing", "fail", vname,
                           "no collision proxy encloses the visual mesh",
                           nlohmann::json::object()});
        } else if (proxies.empty()) {
            out.push_back({"collision_missing", require_collision ? "fail" : "warn", vname,
                           "no collision proxy (COL_ / UCX_ mesh) in the scene",
                           nlohmann::json::object()});
        }
    }
    // Proxies with no visual mesh are orphans, not errors. A proxy is
    // associated with a visual mesh when it encloses it, or when its name
    // is COL_<visual> / UCX_<visual> for that mesh: a too-small proxy
    // fails to enclose, but it is not an orphan — it has an intended mesh.
    for (int pi : proxies) {
        bool used = false;
        for (const auto& e : detail) {
            if (e.contains("proxy") && e["proxy"].is_string() &&
                e["proxy"].get<std::string>() == s.nodes[pi].name)
                used = true;
        }
        if (!used) {
            for (int vi : visuals) {
                const std::string vn = s.nodes[vi].name;
                if (s.nodes[pi].name == "COL_" + vn || s.nodes[pi].name == "UCX_" + vn)
                    used = true;
            }
        }
        if (!used) {
            out.push_back({"collision_orphan", "info", s.nodes[pi].name,
                           "collision proxy encloses no visual mesh",
                           nlohmann::json::object()});
        }
    }
    return out;
}

std::vector<GateFinding> check_scale(const Scene& s, const std::vector<int>& nodes,
                                     const GateBudgets& b, nlohmann::json& detail) {
    std::vector<GateFinding> out;
    detail = nlohmann::json::array();
    std::vector<double> diags;
    for (int ni : nodes) {
        std::vector<Vec3> pts = world_positions(s, ni);
        double lo[3], hi[3];
        bounds_of(pts, lo, hi);
        double d = bbox_diag(lo, hi);
        diags.push_back(d);
        detail.push_back({{"mesh", mesh_label(s, ni)}, {"diagonal", d}});
    }
    if (diags.size() < 2) return out;
    std::vector<double> sorted = diags;
    std::sort(sorted.begin(), sorted.end());
    double median = sorted.size() % 2 == 1
                        ? sorted[sorted.size() / 2]
                        : 0.5 * (sorted[sorted.size() / 2 - 1] + sorted[sorted.size() / 2]);
    for (size_t i = 0; i < diags.size(); ++i) {
        if (median <= 0.0) continue;
        double ratio = diags[i] / median;
        if (ratio > b.scale_outlier_factor || ratio < 1.0 / b.scale_outlier_factor) {
            out.push_back({"scale_outlier", "warn", mesh_label(s, nodes[i]),
                           "bounding diagonal " + std::to_string(diags[i]) + " is " +
                               std::to_string(ratio) + "x the scene median " +
                               std::to_string(median),
                           {{"diagonal", diags[i]},
                            {"median", median},
                            {"ratio", ratio}}});
        }
    }
    return out;
}

std::vector<GateFinding> check_naming(const Scene& s) {
    std::vector<GateFinding> out;
    auto check_one = [&](const std::string& kind, const std::string& name) {
        if (!name_ok(name)) {
            out.push_back({"naming_violation", "fail", name,
                           kind + " name '" + name +
                               "' breaks the convention: PascalCase letters, digits and "
                               "underscores, starting with an uppercase letter",
                           {{"kind", kind}, {"name", name}}});
        }
    };
    for (const auto& n : s.nodes) check_one("node", n.name);
    for (const auto& m : s.meshes) check_one("mesh", m.name);
    for (const auto& mat : s.materials) check_one("material", mat.name);
    for (const auto& t : s.textures) check_one("texture", t.name);
    return out;
}

/// Segment-triangle intersection (Moller-Trumbore on the segment,
/// t in [0, 1], barycentric u, v >= 0 and u + v <= 1). Coplanar
/// segments return false: the test has no answer for them, and the
/// gate says so instead of guessing.
bool segment_hits_triangle(Vec3 p0, Vec3 p1, Vec3 a, Vec3 b, Vec3 c) {
    Vec3 dir = p1 - p0;
    Vec3 e1 = b - a, e2 = c - a;
    Vec3 pv{dir.y * e2.z - dir.z * e2.y, dir.z * e2.x - dir.x * e2.z,
            dir.x * e2.y - dir.y * e2.x};
    double det = e1.x * pv.x + e1.y * pv.y + e1.z * pv.z;
    if (std::abs(det) < 1e-12) return false;
    double inv = 1.0 / det;
    Vec3 tv = p0 - a;
    double u = (tv.x * pv.x + tv.y * pv.y + tv.z * pv.z) * inv;
    if (u < -1e-9 || u > 1.0 + 1e-9) return false;
    Vec3 qv{tv.y * e1.z - tv.z * e1.y, tv.z * e1.x - tv.x * e1.z,
            tv.x * e1.y - tv.y * e1.x};
    double v = (dir.x * qv.x + dir.y * qv.y + dir.z * qv.z) * inv;
    if (v < -1e-9 || u + v > 1.0 + 1e-9) return false;
    double t = (e2.x * qv.x + e2.y * qv.y + e2.z * qv.z) * inv;
    return t >= -1e-9 && t <= 1.0 + 1e-9;
}

bool tris_interpenetrate(const std::vector<Vec3>& a, const std::vector<Vec3>& b) {
    for (int e = 0; e < 3; ++e)
        if (segment_hits_triangle(a[e], a[(e + 1) % 3], b[0], b[1], b[2])) return true;
    for (int e = 0; e < 3; ++e)
        if (segment_hits_triangle(b[e], b[(e + 1) % 3], a[0], a[1], a[2])) return true;
    return false;
}

std::vector<GateFinding> check_interpenetration(const Scene& s,
                                               const std::vector<int>& nodes,
                                               nlohmann::json& detail) {
    std::vector<GateFinding> out;
    detail = nlohmann::json::array();
    const long kPairCap = 200000;  // triangle-product cap per mesh pair
    for (size_t i = 0; i < nodes.size(); ++i) {
        for (size_t j = i + 1; j < nodes.size(); ++j) {
            const Mesh& ma = s.meshes[s.nodes[nodes[i]].mesh];
            const Mesh& mb = s.meshes[s.nodes[nodes[j]].mesh];
            std::string an = mesh_label(s, nodes[i]), bn = mesh_label(s, nodes[j]);
            std::vector<Vec3> pa = world_positions(s, nodes[i]);
            std::vector<Vec3> pb = world_positions(s, nodes[j]);
            double alo[3], ahi[3], blo[3], bhi[3];
            bounds_of(pa, alo, ahi);
            bounds_of(pb, blo, bhi);
            nlohmann::json entry = {{"a", an}, {"b", bn}};
            if (!aabb_overlap(alo, ahi, blo, bhi)) {
                entry["intersecting_triangles"] = nlohmann::json::array();
                entry["checked"] = true;
                detail.push_back(entry);
                continue;
            }
            std::vector<Tri> ta = triangulate(ma);
            std::vector<Tri> tb = triangulate(mb);
            long product = static_cast<long>(ta.size()) * static_cast<long>(tb.size());
            if (product > kPairCap) {
                entry["checked"] = false;
                entry["reason"] = "triangle product " + std::to_string(product) +
                                  " exceeds cap " + std::to_string(kPairCap);
                detail.push_back(entry);
                out.push_back({"interpenetration_not_checked", "info", an,
                               "mesh pair '" + an + "' / '" + bn +
                                   "' skipped: too many triangle pairs to test",
                               {{"a", an}, {"b", bn}, {"triangle_product", product}}});
                continue;
            }
            nlohmann::json pairs = nlohmann::json::array();
            // Least-penetration axis of the AABB overlap, for the fix.
            double overlap[3] = {std::min(ahi[0], bhi[0]) - std::max(alo[0], blo[0]),
                                 std::min(ahi[1], bhi[1]) - std::max(alo[1], blo[1]),
                                 std::min(ahi[2], bhi[2]) - std::max(alo[2], blo[2])};
            int axis = 0;
            for (int a = 1; a < 3; ++a)
                if (overlap[a] < overlap[axis]) axis = a;
            for (const Tri& x : ta) {
                Vec3 xa[3] = {pa[x.v[0]], pa[x.v[1]], pa[x.v[2]]};
                double xlo[3], xhi[3];
                bounds_of({xa[0], xa[1], xa[2]}, xlo, xhi);
                for (const Tri& y : tb) {
                    Vec3 yb[3] = {pb[y.v[0]], pb[y.v[1]], pb[y.v[2]]};
                    double ylo[3], yhi[3];
                    bounds_of({yb[0], yb[1], yb[2]}, ylo, yhi);
                    if (!aabb_overlap(xlo, xhi, ylo, yhi)) continue;
                    if (tris_interpenetrate({xa[0], xa[1], xa[2]}, {yb[0], yb[1], yb[2]})) {
                        pairs.push_back({{"a_face", x.face}, {"b_face", y.face}});
                        if (pairs.size() >= 50) break;
                    }
                }
                if (pairs.size() >= 50) break;
            }
            entry["checked"] = true;
            entry["intersecting_triangles"] = pairs;
            entry["push_out_axis"] = axis;
            entry["push_out_distance"] = overlap[axis];
            // Push A away from B along the least-penetration axis:
            // the sign is the sign of the centroid difference, measured.
            double ca = 0.0, cb = 0.0;
            for (const Vec3& p : pa) ca += axis == 0 ? p.x : (axis == 1 ? p.y : p.z);
            for (const Vec3& p : pb) cb += axis == 0 ? p.x : (axis == 1 ? p.y : p.z);
            ca /= std::max<size_t>(pa.size(), 1);
            cb /= std::max<size_t>(pb.size(), 1);
            entry["push_out_sign"] = ca >= cb ? 1.0 : -1.0;
            detail.push_back(entry);
            if (!pairs.empty()) {
                out.push_back({"interpenetration", "fail", an,
                               std::to_string(pairs.size()) +
                                   " intersecting triangle pairs between '" + an + "' and '" +
                                   bn + "'",
                               {{"a", an},
                                {"b", bn},
                                {"pairs", static_cast<int>(pairs.size())},
                                {"push_out_axis", axis},
                                {"push_out_distance", overlap[axis]},
                                {"push_out_sign", ca >= cb ? 1.0 : -1.0}}});
            }
        }
    }
    return out;
}

/// Fully-buried meshes (#584): a part built entirely inside another
/// (the duck's white neck ring inside its breast) is invisible in
/// every render, and interpenetration counts never said so — a
/// buried mesh may not even intersect the surface hiding it. A mesh
/// is reported when its AABB sits inside another's and every sampled
/// vertex (plus centroid) tests inside that mesh by ray parity.
/// Warn, not fail: buried masses are a legitimate sculpting
/// technique (the zebra's barrel), but the agent must be told.
std::vector<GateFinding> check_buried(const Scene& s,
                                      const std::vector<int>& nodes,
                                      nlohmann::json& detail) {
    std::vector<GateFinding> out;
    detail = nlohmann::json::array();
    const size_t n = nodes.size();
    std::vector<std::vector<Vec3>> world(n);
    std::vector<std::array<double, 3>> lo(n), hi(n);
    for (size_t i = 0; i < n; ++i) {
        world[i] = world_positions(s, nodes[i]);
        double l[3], h[3];
        bounds_of(world[i], l, h);
        lo[i] = {l[0], l[1], l[2]};
        hi[i] = {h[0], h[1], h[2]};
    }
    for (size_t i = 0; i < n; ++i) {
        if (world[i].empty()) continue;
        for (size_t j = 0; j < n; ++j) {
            if (i == j || world[j].empty()) continue;
            bool aabb_inside = true;
            for (int a = 0; a < 3; ++a)
                if (lo[i][a] < lo[j][a] - 1e-9 || hi[i][a] > hi[j][a] + 1e-9)
                    aabb_inside = false;
            if (!aabb_inside) continue;
            // Identical bounds: twins, not burial.
            bool same = true;
            for (int a = 0; a < 3; ++a)
                if (std::abs(lo[i][a] - lo[j][a]) > 1e-9 ||
                    std::abs(hi[i][a] - hi[j][a]) > 1e-9)
                    same = false;
            if (same) continue;
            const Mesh& mb = s.meshes[s.nodes[nodes[j]].mesh];
            std::vector<Tri> tb = triangulate(mb);
            if (tb.empty() || tb.size() > 200000) continue;
            auto inside = [&](Vec3 p) {
                // Slightly off-axis ray: an axis ray through a sphere
                // equator hits shared edges/vertices and parity
                // miscounts (measured: buried sphere read outside).
                const Vec3 far{p.x + 1e4f, p.y + 137.0f, p.z + 71.0f};
                int hits = 0;
                for (const Tri& t : tb)
                    if (segment_hits_triangle(p, far, world[j][t.v[0]],
                                              world[j][t.v[1]],
                                              world[j][t.v[2]]))
                        ++hits;
                return hits % 2 == 1;
            };
            std::vector<Vec3> samples;
            const size_t stride =
                std::max<size_t>(1, world[i].size() / 64);
            for (size_t v = 0; v < world[i].size(); v += stride)
                samples.push_back(world[i][v]);
            Vec3 centroid{0, 0, 0};
            for (const Vec3& p : world[i]) centroid += p;
            samples.push_back(centroid / float(world[i].size()));
            bool all_inside = true;
            for (const Vec3& p : samples)
                if (!inside(p)) {
                    all_inside = false;
                    break;
                }
            if (!all_inside) continue;
            // Shortest exit: push A's AABB out of B's along one axis.
            int axis = 0;
            double dist = 1e30, sign = 1.0;
            for (int a = 0; a < 3; ++a) {
                const double out_hi = hi[j][a] - lo[i][a];
                const double out_lo = hi[i][a] - lo[j][a];
                if (out_hi < dist) {
                    dist = out_hi;
                    axis = a;
                    sign = 1.0;
                }
                if (out_lo < dist) {
                    dist = out_lo;
                    axis = a;
                    sign = -1.0;
                }
            }
            const std::string an = mesh_label(s, nodes[i]);
            const std::string bn = mesh_label(s, nodes[j]);
            detail.push_back({{"buried", an},
                              {"inside", bn},
                              {"samples", static_cast<int>(samples.size())},
                              {"push_out_axis", axis},
                              {"push_out_distance", dist},
                              {"push_out_sign", sign}});
            out.push_back({"buried_mesh", "warn", an,
                           "mesh '" + an + "' is fully inside '" + bn +
                               "' (" + std::to_string(samples.size()) +
                               " sampled points all inside); it is invisible "
                               "in renders until moved out or the outer mesh "
                               "is cut",
                           {{"buried", an},
                            {"inside", bn},
                            {"samples", static_cast<int>(samples.size())},
                            {"push_out_axis", axis},
                            {"push_out_distance", dist},
                            {"push_out_sign", sign}}});
            break;  // one container named per buried mesh
        }
    }
    return out;
}

// ---------------------------------------------------------------------------
// Target-engine tables (F04/F05). Fixed, documented rule tables over
// measured scene values — no target-engine SDK and no engine install
// on this host. The tables are in docs/RPC.md as well as here.
// ---------------------------------------------------------------------------

struct TargetRules {
    std::string name;
    int max_verts = 65535;      // 0 = no per-mesh vertex limit
    int max_texture_px = 8192;
    bool needs_collision = false;
    bool needs_lightmap_uv = false;
    std::string axis_convert;
    std::string material_map;
    double scale_factor = 1.0;
    std::string scale_note;
};

TargetRules target_rules(const std::string& target) {
    TargetRules r;
    r.name = target;
    if (target == "unity") {
        r.max_verts = 65535;  // 16-bit index buffers
        r.axis_convert = "Z-up to Y-up, -90deg X rotation applied on import";
        r.material_map = "Kilnz PBR -> Unity Lit/Standard";
        r.scale_factor = 1.0;
        r.scale_note = "metres in, metres out";
    } else if (target == "godot") {
        r.max_verts = 0;  // 32-bit indices: no 65k limit
        r.axis_convert = "none: glTF is Y-up natively";
        r.material_map = "Kilnz PBR -> Godot StandardMaterial3D";
        r.scale_factor = 1.0;
        r.scale_note = "metres in, metres out";
    } else {  // unreal
        r.max_verts = 0;  // 32-bit indices: no 65k limit
        r.needs_collision = true;
        r.needs_lightmap_uv = true;
        r.axis_convert = "Y-up to Z-up";
        r.material_map = "Kilnz PBR -> Unreal Material (manual conversion)";
        r.scale_factor = 100.0;
        r.scale_note = "metres to centimetres on import";
    }
    return r;
}

// ---------------------------------------------------------------------------
// The fix table (F20). Maps a finding code to the op that fixes it.
// Codes with no fixing op in the kernel are listed under
// `unfixable` with the reason, following verify_repair_plan — never
// given a made-up op.
// ---------------------------------------------------------------------------

struct FixEntry {
    bool fixable = false;
    std::string fix_op;
    nlohmann::json fix_params = nlohmann::json::object();
    std::string reason;
};

FixEntry fix_for(const GateFinding& f, const Scene& s, const GateBudgets& b) {
    const std::string& code = f.code;
    const std::string& mesh = f.mesh;
    if (code == "holes") return {true, "fill", {{"target", mesh}}, ""};
    if (code == "nonmanifold_edge") return {true, "remesh", {{"target", mesh}}, ""};
    if (code == "degenerate_face")
        return {true, "weld_distance", {{"target", mesh}, {"distance", 0.0001}}, ""};
    if (code == "inverted_winding") return {true, "flip_normals", {{"target", mesh}}, ""};
    if (code == "over_budget_tris") {
        double limit = f.location.value("limit", 0.0);
        double tris = f.location.value("triangles", 0.0);
        double ratio = tris > 0.0 ? clamp01(limit / tris) : 0.5;
        if (mesh.empty()) return {true, "decimate", {{"ratio", ratio}}, ""};
        return {true, "decimate", {{"target", mesh}, {"ratio", ratio}}, ""};
    }
    if (code == "texture_too_large" || code == "texture_memory_over") {
        int size = 1024;
        if (f.location.contains("limit")) size = f.location.value("limit", 1024);
        return {true, "texture_bake", {{"target", mesh}, {"size", size}}, ""};
    }
    if (code == "uv_overlap" || code == "uv_out_of_range" ||
        code == "texel_density_variance")
        return {true, "uv_unwrap", {{"target", mesh}, {"seams", "auto"}}, ""};
    if (code == "lod_not_reducing" || code == "lod_over_ceiling" || code == "lod_invalid")
        return {true, "lod", {{"target", mesh}}, ""};
    if (code == "collision_missing") {
        // A box proxy sized to the visual mesh's bounds.
        double lo[3] = {0, 0, 0}, hi[3] = {1, 1, 1};
        for (int ni : mesh_nodes(s)) {
            if (s.nodes[ni].name == mesh) {
                std::vector<Vec3> pts = world_positions(s, ni);
                bounds_of(pts, lo, hi);
                break;
            }
        }
        nlohmann::json size = {hi[0] - lo[0], hi[1] - lo[1], hi[2] - lo[2]};
        nlohmann::json tr = {(lo[0] + hi[0]) / 2.0, (lo[1] + hi[1]) / 2.0,
                             (lo[2] + hi[2]) / 2.0};
        return {true, "create",
                {{"primitive", "box"}, {"name", "COL_" + mesh}, {"size", size},
                 {"translation", tr}},
                ""};
    }
    if (code == "collision_not_enclosing") {
        return {true, "scale", {{"target", mesh}, {"scale", {1.1, 1.1, 1.1}}}, ""};
    }
    if (code == "collision_orphan") return {true, "delete", {{"target", mesh}}, ""};
    if (code == "scale_outlier") {
        double ratio = f.location.value("ratio", 1.0);
        double factor = ratio != 0.0 ? 1.0 / ratio : 1.0;
        return {true, "scale", {{"target", mesh}, {"scale", {factor, factor, factor}}}, ""};
    }
    if (code == "naming_violation") {
        return {true, "rename", {{"target", mesh}, {"to", sanitize_name(mesh)}}, ""};
    }
    if (code == "interpenetration") {
        int axis = f.location.value("push_out_axis", 0);
        double dist = f.location.value("push_out_distance", 0.0);
        double sign = f.location.value("push_out_sign", 1.0);
        nlohmann::json tr = {0.0, 0.0, 0.0};
        tr[axis] = sign * (dist + 0.01);
        return {true, "translate", {{"target", mesh}, {"delta", tr}}, ""};
    }
    if (code == "buried_mesh") {
        int axis = f.location.value("push_out_axis", 0);
        double dist = f.location.value("push_out_distance", 0.0);
        double sign = f.location.value("push_out_sign", 1.0);
        nlohmann::json tr = {0.0, 0.0, 0.0};
        tr[axis] = sign * (dist + 0.01);
        return {true, "translate", {{"target", mesh}, {"delta", tr}}, ""};
    }
    if (code == "vertex_limit") {
        double limit = f.location.value("limit", 65535.0);
        double verts = f.location.value("verts", 0.0);
        double ratio = verts > 0.0 ? clamp01(limit / verts) : 0.5;
        return {true, "decimate", {{"target", mesh}, {"ratio", ratio}}, ""};
    }
    if (code == "rig_bad_weight_sum" || code == "rig_zero_weight")
        return {true, "weight_cleanup",
                {{"target", mesh}, {"mode", "normalise"}},
                ""};
    if (code == "rig_bad_joint")
        return {false, "", {},
                "no op drops weight slots naming a joint that does not exist; "
                "the skin must be re-authored"};
    if (code == "rig_unbound_bones")
        return {false, "", {},
                "informational: unbound bones are a rigging smell, not a broken "
                "mesh; bind them to a skinned mesh or remove them"};
    // v4.5 kernel ops: normal_strength, material_merge and slot_clear
    // close the codes that used to be unfixable here. Each mapping
    // names a repair that measurably moves the finding toward the
    // budget; where one application is not enough (counts over by
    // more than one), re-running gate_fixable names the next step.
    if (code == "normal_strength") {
        const double mean_deg = f.location.value("mean_deg", 0.0);
        const double map_mean = f.location.value("map_mean_deg", mean_deg);
        const double scale = f.location.value("normal_scale", 1.0);
        if (map_mean <= 0.0 || mean_deg <= 0.0)
            return {false, "", {},
                    "the normal map is flat (mean deviation 0 deg); scaling "
                    "cannot create detail that is not in the map"};
        const double target = 0.5 * (b.normal_weak_deg + b.normal_strong_deg);
        const double approx = scale * std::tan(target * 3.141592653589793 / 180.0) /
                              std::tan(mean_deg * 3.141592653589793 / 180.0);
        if (approx > kMaxSolvedNormalScale)
            return {false, "", {},
                    "reaching " + std::to_string(target) + " deg from a " +
                        std::to_string(map_mean) + " deg map needs normal_scale ~" +
                        std::to_string(approx) + ", over the honest cap of " +
                        std::to_string(kMaxSolvedNormalScale) +
                        "; the map is too flat to strengthen by scaling"};
        // Exact reachability, measured on the map itself: texels
        // pointing into the surface (nz < 0) pin the effective mean
        // at a floor no scale crosses (a checkerboard used as a
        // normal map floors at 45 deg), so naming the repair then
        // would be a made-up fix.
        for (const Node& n : s.nodes) {
            if (n.name != mesh || n.material < 0 ||
                n.material >= static_cast<int>(s.materials.size()))
                continue;
            const Material& mat = s.materials[static_cast<size_t>(n.material)];
            if (mat.tex_normal < 0 ||
                mat.tex_normal >= static_cast<int>(s.textures.size()))
                break;
            const Texture& tex = s.textures[static_cast<size_t>(mat.tex_normal)];
            NormalStrength floor_ns, ceil_ns;
            std::string err;
            if (measure_normal_strength(tex.bytes, 1e-6, floor_ns, err) &&
                floor_ns.mean_deg > target)
                return {false, "", {},
                        "even at normal_scale ~0 the effective mean deviation "
                        "of '" +
                            tex.name + "' is " + std::to_string(floor_ns.mean_deg) +
                            " deg (texels pointing into the surface cannot be "
                            "scaled flat); scaling cannot bring it into the " +
                            std::to_string(b.normal_weak_deg) + "-" +
                            std::to_string(b.normal_strong_deg) + " deg band"};
            if (measure_normal_strength(tex.bytes, kMaxSolvedNormalScale, ceil_ns,
                                        err) &&
                ceil_ns.mean_deg < target)
                return {false, "", {},
                        "even at the honest normal_scale cap of " +
                            std::to_string(kMaxSolvedNormalScale) +
                            " the effective mean deviation of '" + tex.name +
                            "' is only " + std::to_string(ceil_ns.mean_deg) +
                            " deg; the map is too flat to strengthen by scaling"};
            break;
        }
        return {true, "normal_strength",
                {{"target", mesh}, {"target_mean_deg", target}}, ""};
    }
    if (code == "material_slots_over") {
        // Clear the least structural slot first: emissive, then
        // occlusion, metallic_roughness, normal, base_color last.
        for (const Material& mat : s.materials) {
            if (mat.name != mesh) continue;
            const std::pair<const char*, int> slots[5] = {
                {"emissive", mat.tex_emissive},
                {"occlusion", mat.tex_occlusion},
                {"metallic_roughness", mat.tex_metallic_roughness},
                {"normal", mat.tex_normal},
                {"base_color", mat.tex_base_color}};
            for (const auto& [slot, ti] : slots)
                if (ti >= 0)
                    return {true, "slot_clear",
                            {{"material", mat.name}, {"slot", slot}}, ""};
        }
        return {false, "", {},
                "material '" + mesh + "' has no texture slot left to clear"};
    }
    if (code == "over_budget_materials") {
        if (s.materials.size() < 2)
            return {false, "", {},
                    "the budget allows fewer than one material; merging cannot "
                    "go below a single material"};
        // Merge the least-used material into the most-used one: the
        // fewest nodes change appearance, deterministically.
        std::vector<int> users(s.materials.size(), 0);
        for (const Node& n : s.nodes)
            if (n.material >= 0 && n.material < static_cast<int>(users.size()))
                ++users[static_cast<size_t>(n.material)];
        int into = 0, from = -1;
        for (size_t i = 1; i < users.size(); ++i)
            if (users[i] > users[static_cast<size_t>(into)]) into = static_cast<int>(i);
        for (size_t i = 0; i < users.size(); ++i) {
            if (static_cast<int>(i) == into) continue;
            if (from < 0 || users[i] < users[static_cast<size_t>(from)])
                from = static_cast<int>(i);
        }
        return {true, "material_merge",
                {{"into", s.materials[static_cast<size_t>(into)].name},
                 {"from", s.materials[static_cast<size_t>(from)].name}},
                ""};
    }
    if (code == "over_budget_textures") {
        // slot_clear drops a texture left unreferenced, so clearing
        // the only slot that references a texture reduces the store
        // count by one. Shared or already-unreferenced textures
        // cannot be dropped that way.
        std::map<int, int> refs;
        for (const Material& mat : s.materials)
            for (int ti : {mat.tex_base_color, mat.tex_metallic_roughness,
                           mat.tex_normal, mat.tex_occlusion, mat.tex_emissive})
                if (ti >= 0) ++refs[ti];
        for (size_t ti = 0; ti < s.textures.size(); ++ti) {
            if (refs[static_cast<int>(ti)] != 1) continue;
            for (const Material& mat : s.materials) {
                const std::pair<const char*, int> slots[5] = {
                    {"base_color", mat.tex_base_color},
                    {"metallic_roughness", mat.tex_metallic_roughness},
                    {"normal", mat.tex_normal},
                    {"occlusion", mat.tex_occlusion},
                    {"emissive", mat.tex_emissive}};
                for (const auto& [slot, idx] : slots)
                    if (idx == static_cast<int>(ti))
                        return {true, "slot_clear",
                                {{"material", mat.name}, {"slot", slot}}, ""};
            }
        }
        return {false, "", {},
                "no texture is referenced by exactly one slot, so slot_clear "
                "cannot drop one from the store; shared textures must be "
                "unshared first and unreferenced textures have no slot to clear"};
    }
    if (code == "shader_variant_explosion") {
        // Variants are 2^n over the feature union; clearing the only
        // slot that contributes a feature halves the estimate.
        const char* slot_names[5] = {"base_color", "metallic_roughness", "normal",
                                     "occlusion", "emissive"};
        for (int k = 0; k < 5; ++k) {
            int contributors = 0;
            const Material* only = nullptr;
            for (const Material& mat : s.materials) {
                const int slots[5] = {mat.tex_base_color, mat.tex_metallic_roughness,
                                      mat.tex_normal, mat.tex_occlusion,
                                      mat.tex_emissive};
                if (slots[k] >= 0) {
                    ++contributors;
                    only = &mat;
                }
            }
            if (contributors == 1 && only != nullptr)
                return {true, "slot_clear",
                        {{"material", only->name}, {"slot", slot_names[k]}}, ""};
        }
        return {false, "", {},
                "every shader feature is contributed by more than one slot, so "
                "no single slot_clear reduces the variant estimate"};
    }
    if (code == "non_finite")
        return {false, "", {},
                "no op repairs NaN/infinite vertices; the mesh must be rebuilt from its "
                "source"};
    return {false, "", {}, "no fixing op is known for this finding code"};
}

// ---------------------------------------------------------------------------
// The full gate suite (F01/F03/F20 share it).
// ---------------------------------------------------------------------------

// Rig check (v4.0 P4): the `rig_check` op's verdict, as gate findings,
// one finding per skinned mesh so the fix op can name its target. Only
// runs when the scene has a skinned mesh — a rig with no skin yet is a
// work in progress, not a failed asset, and a scene with no rig at all
// has nothing to check. Broken weights fail the gate; bones bound to no
// skinned mesh warn, because an unbound bone is a rigging smell, not a
// broken mesh. The thresholds are rig_check's own (weights sum to 1
// within 1e-3, a weight counts when > 1e-6); the per-mesh counts here
// must stay in sync with it.
std::vector<GateFinding> check_rig(const Scene& s, nlohmann::json& detail) {
    std::vector<GateFinding> out;
    RigCheck rep;
    (void)rig_check(s, &rep);
    detail = {{"meshes", rep.meshes},
              {"verts", rep.verts},
              {"bad_sum", rep.bad_sum},
              {"zero_weight", rep.zero_weight},
              {"bad_joint", rep.bad_joint},
              {"unbound_bones", rep.unbound_bones}};
    if (rep.meshes == 0) return out;
    for (int ni : mesh_nodes(s)) {
        const Mesh& m = s.meshes[s.nodes[ni].mesh];
        if (m.skin.empty() || m.joints.empty()) continue;
        const std::string name = mesh_label(s, ni);
        int bad_sum = 0, zero_weight = 0, bad_joint = 0;
        for (size_t i = 0; i < m.skin.size() && i < m.positions.size(); ++i) {
            const SkinVert& sv = m.skin[i];
            float sum = 0.0f;
            bool any = false;
            for (int k = 0; k < 4; ++k) {
                sum += sv.w[k];
                if (sv.w[k] > 1e-6f) {
                    any = true;
                    if (sv.j[k] >= m.joints.size()) ++bad_joint;
                }
            }
            if (!any) ++zero_weight;
            if (std::fabs(sum - 1.0f) > 1e-3f) ++bad_sum;
        }
        if (bad_sum > 0) {
            out.push_back({"rig_bad_weight_sum", "fail", name,
                           std::to_string(bad_sum) +
                               " skinned vertices whose weights do not sum to 1",
                           {{"bad_sum", bad_sum}}});
        }
        if (zero_weight > 0) {
            out.push_back({"rig_zero_weight", "fail", name,
                           std::to_string(zero_weight) +
                               " skinned vertices with no weight at all",
                           {{"zero_weight", zero_weight}}});
        }
        if (bad_joint > 0) {
            out.push_back({"rig_bad_joint", "fail", name,
                           std::to_string(bad_joint) +
                               " weight slots naming a joint that does not exist",
                           {{"bad_joint", bad_joint}}});
        }
    }
    if (rep.unbound_bones > 0) {
        out.push_back({"rig_unbound_bones", "warn", "",
                       std::to_string(rep.unbound_bones) +
                           " bones bound to no skinned mesh",
                       {{"unbound_bones", rep.unbound_bones}}});
    }
    return out;
}

std::vector<GateFinding> gate_run_all(const Scene& s, const std::vector<int>& nodes,
                                      const GateBudgets& b, bool require_collision,
                                      nlohmann::json& detail) {
    std::vector<GateFinding> out;
    auto add = [&](std::vector<GateFinding> fs) {
        out.insert(out.end(), fs.begin(), fs.end());
    };
    add(check_topology(s, nodes));
    add(check_budgets(s, nodes, b));
    add(check_material_slots(s, b));
    nlohmann::json uv_detail, texel_detail, normal_detail, lod_detail, col_detail,
        scale_detail, inter_detail, rig_detail, buried_detail;
    add(check_uv(s, nodes, uv_detail));
    add(check_texel(s, nodes, b, texel_detail));
    add(check_normal(s, nodes, b, normal_detail));
    add(check_lod(s, nodes, b, lod_detail));
    add(check_collision(s, nodes, require_collision, col_detail));
    add(check_scale(s, nodes, b, scale_detail));
    add(check_naming(s));
    add(check_interpenetration(s, nodes, inter_detail));
    add(check_buried(s, nodes, buried_detail));
    add(check_rig(s, rig_detail));
    detail = {{"uv", uv_detail},
              {"texel_density", texel_detail},
              {"normal_strength", normal_detail},
              {"lod", lod_detail},
              {"collision", col_detail},
              {"scale", scale_detail},
              {"interpenetration", inter_detail},
              {"buried", buried_detail},
              {"rig", rig_detail}};
    return out;
}

nlohmann::json findings_json(const std::vector<GateFinding>& fs) {
    nlohmann::json arr = nlohmann::json::array();
    for (const auto& f : fs) arr.push_back(finding_json(f));
    return arr;
}

bool require_meshes(const Scene& s, GateResult& fail_out) {
    if (mesh_nodes(s).empty()) {
        fail_out = fail_result("gate: no mesh geometry in the scene");
        return false;
    }
    return true;
}

}  // namespace

// ---------------------------------------------------------------------------
// F01 — gate_validate
// ---------------------------------------------------------------------------

GateResult gate_validate_op(const Scene& scene, const nlohmann::json& op) {
    GateResult early;
    if (!require_meshes(scene, early)) return early;
    GateBudgets b = parse_budgets(op);
    bool require_collision = json_bool(op, "require_collision", false);
    std::vector<int> nodes;
    std::string err;
    if (!resolve_mesh_filter(scene, op, nodes, err))
        return fail_result("gate_validate: " + err);
    nlohmann::json detail;
    std::vector<GateFinding> fs = gate_run_all(scene, nodes, b, require_collision, detail);
    int fails = count_severity(fs, "fail");
    int warns = count_severity(fs, "warn");
    int infos = count_severity(fs, "info");
    return ok_result(fails == 0 ? "gate passed" : "gate failed",
                     {{"verdict", fails == 0 ? "pass" : "fail"},
                      {"passed", fails == 0},
                      {"findings", findings_json(fs)},
                      {"counts", {{"fail", fails}, {"warn", warns}, {"info", infos}}},
                      {"budgets", budgets_json(b)}});
}

// ---------------------------------------------------------------------------
// F02 — gate_budget
// ---------------------------------------------------------------------------

GateResult gate_budget_op(const Scene& scene, const nlohmann::json& op) {
    GateBudgets b = parse_budgets(op);
    std::vector<int> nodes;
    std::string err;
    if (!resolve_mesh_filter(scene, op, nodes, err))
        return fail_result("gate_budget: " + err);
    nlohmann::json checks = nlohmann::json::array();
    auto add_check = [&](const std::string& name, double measured, double limit) {
        bool pass = measured <= limit;
        checks.push_back({{"budget", name},
                          {"measured", measured},
                          {"limit", limit},
                          {"pass", pass}});
        return pass;
    };
    bool all_pass = true;
    int total_tris = 0;
    for (int ni : nodes) total_tris += mesh_triangle_count(scene.meshes[scene.nodes[ni].mesh]);
    all_pass &= add_check("max_total_tris", total_tris, b.max_total_tris);
    for (int ni : nodes) {
        const Mesh& m = scene.meshes[scene.nodes[ni].mesh];
        all_pass &= add_check("max_tris_per_mesh:" + mesh_label(scene, ni),
                              mesh_triangle_count(m), b.max_tris_per_mesh);
    }
    all_pass &= add_check("max_materials", static_cast<double>(scene.materials.size()),
                          b.max_materials);
    all_pass &= add_check("max_textures", static_cast<double>(scene.textures.size()),
                          b.max_textures);
    int longest = 0;
    double mem_mb = 0.0;
    for (const auto& t : scene.textures) {
        longest = std::max(longest, std::max(t.width, t.height));
        mem_mb += static_cast<double>(t.bytes.size()) * 4.0 / 3.0 / 1e6;
    }
    all_pass &= add_check("max_texture_px", longest, b.max_texture_px);
    all_pass &= add_check("max_texture_memory_mb", mem_mb, b.max_texture_memory_mb);
    int draw_calls = static_cast<int>(nodes.size());
    all_pass &= add_check("max_draw_calls", draw_calls, b.max_draw_calls);
    return ok_result(all_pass ? "all budgets pass" : "budget exceeded",
                     {{"verdict", all_pass ? "pass" : "fail"},
                      {"passed", all_pass},
                      {"budgets", checks},
                      {"limits", budgets_json(b)}});
}

// ---------------------------------------------------------------------------
// F03 — gate_report
// ---------------------------------------------------------------------------

GateResult gate_report_op(const Scene& scene, const nlohmann::json& op) {
    GateResult early;
    if (!require_meshes(scene, early)) return early;
    GateBudgets b = parse_budgets(op);
    bool require_collision = json_bool(op, "require_collision", false);
    std::vector<int> nodes;
    std::string err;
    if (!resolve_mesh_filter(scene, op, nodes, err))
        return fail_result("gate_report: " + err);
    nlohmann::json detail;
    std::vector<GateFinding> fs = gate_run_all(scene, nodes, b, require_collision, detail);
    int fails = count_severity(fs, "fail");
    int warns = count_severity(fs, "warn");
    int infos = count_severity(fs, "info");
    // Group findings by check for the machine-readable report.
    std::map<std::string, nlohmann::json> by_check;
    for (const auto& f : fs) {
        if (!by_check.count(f.code))
            by_check[f.code] = {{"check", f.code}, {"findings", nlohmann::json::array()}};
        by_check[f.code]["findings"].push_back(finding_json(f));
    }
    nlohmann::json checks = nlohmann::json::array();
    for (auto& kv : by_check) {
        kv.second["status"] = "fail";
        checks.push_back(kv.second);
    }
    return ok_result(fails == 0 ? "gate passed" : "gate failed",
                     {{"schema", "kiln-gate-report/1"},
                      {"verdict", fails == 0 ? "pass" : "fail"},
                      {"summary",
                       {{"findings", static_cast<int>(fs.size())},
                        {"fails", fails},
                        {"warns", warns},
                        {"infos", infos}}},
                      {"checks", checks},
                      {"findings", findings_json(fs)},
                      {"detail", detail},
                      {"budgets", budgets_json(b)}});
}

// ---------------------------------------------------------------------------
// F04 — gate_preflight
// ---------------------------------------------------------------------------

GateResult gate_preflight_op(const Scene& scene, const nlohmann::json& op) {
    GateResult early;
    if (!require_meshes(scene, early)) return early;
    std::string target = json_str(op, "target", "unity");
    if (target != "unity" && target != "godot" && target != "unreal")
        return fail_result("gate_preflight: target must be unity, godot or unreal, not '" +
                           target + "'");
    TargetRules r = target_rules(target);
    std::vector<int> nodes = mesh_nodes(scene);
    int max_verts = 0, total_tris = 0, quads = 0;
    bool any_no_uv = false, any_lods = false, any_proxy = false;
    double lo[3] = {1e30, 1e30, 1e30}, hi[3] = {-1e30, -1e30, -1e30};
    for (int ni : nodes) {
        const Mesh& m = scene.meshes[scene.nodes[ni].mesh];
        max_verts = std::max(max_verts, static_cast<int>(m.positions.size()));
        total_tris += mesh_triangle_count(m);
        quads += mesh_quad_count(m);
        // Collision proxies are never rendered, so they are exempt
        // from the lightmap-UV requirement.
        if (!m.has_uv && !is_proxy_name(scene.nodes[ni].name)) any_no_uv = true;
        if (!m.lods.empty()) any_lods = true;
        if (is_proxy_name(scene.nodes[ni].name)) any_proxy = true;
        std::vector<Vec3> pts = world_positions(scene, ni);
        double mlo[3], mhi[3];
        bounds_of(pts, mlo, mhi);
        for (int a = 0; a < 3; ++a) {
            lo[a] = std::min(lo[a], mlo[a]);
            hi[a] = std::max(hi[a], mhi[a]);
        }
    }
    double diag = bbox_diag(lo, hi);
    int max_dim = 0;
    for (const auto& t : scene.textures) max_dim = std::max(max_dim, std::max(t.width, t.height));
    nlohmann::json checks = nlohmann::json::array();
    auto push = [&](const std::string& check, const std::string& status,
                    const std::string& detail_msg, nlohmann::json loc = {}) {
        checks.push_back({{"check", check}, {"status", status}, {"detail", detail_msg},
                          {"location", loc}});
    };
    if (r.max_verts > 0) {
        if (max_verts > r.max_verts) {
            push("vertex_limit", "fail",
                 "largest mesh has " + std::to_string(max_verts) +
                     " vertices; the target's 16-bit index limit is " +
                     std::to_string(r.max_verts),
                 {{"verts", max_verts}, {"limit", r.max_verts}});
        } else {
            push("vertex_limit", "pass",
                 "largest mesh has " + std::to_string(max_verts) + " vertices, under " +
                     std::to_string(r.max_verts),
                 {{"verts", max_verts}, {"limit", r.max_verts}});
        }
    } else {
        push("vertex_limit", "pass",
             "no per-mesh vertex limit on this target (32-bit indices)",
             {{"verts", max_verts}});
    }
    if (max_dim > r.max_texture_px) {
        push("texture_size", "fail",
             "largest texture edge is " + std::to_string(max_dim) + "px, over " +
                 std::to_string(r.max_texture_px) + "px",
             {{"max_dimension", max_dim}, {"limit", r.max_texture_px}});
    } else {
        push("texture_size", "pass",
             "largest texture edge is " + std::to_string(max_dim) + "px",
             {{"max_dimension", max_dim}});
    }
    if (diag < 0.01 || diag > 10000.0) {
        push("scale_range", "warn",
             "scene diagonal " + std::to_string(diag) +
                 " world units is outside the 0.01-10000 band; check the scene is in metres",
             {{"diagonal", diag}});
    } else {
        push("scale_range", "pass",
             "scene diagonal " + std::to_string(diag) + " world units",
             {{"diagonal", diag}});
    }
    if (quads > 0) {
        push("triangulate_quads", "info",
             std::to_string(quads) + " quads will be triangulated on import",
             {{"quads", quads}});
    } else {
        push("triangulate_quads", "pass", "no quads to triangulate", {{"quads", 0}});
    }
    push("axis_convert", "info", r.axis_convert);
    push("material_mapping", "info", r.material_map);
    push("scale", "info", r.scale_note + " (factor " + std::to_string(r.scale_factor) + ")",
         {{"factor", r.scale_factor}});
    if (r.needs_collision) {
        if (!any_proxy) {
            push("collision", "fail",
                 "no COL_ / UCX_ collision proxy: this target needs one per visual mesh");
        } else {
            push("collision", "pass", "collision proxy present");
        }
    }
    if (r.needs_lightmap_uv) {
        if (any_no_uv) {
            push("lightmap_uv", "fail",
                 "a mesh has no UVs: this target requires a lightmap UV channel");
        } else {
            push("lightmap_uv", "pass", "every mesh has UVs");
        }
    } else if (any_no_uv) {
        push("lightmap_uv", "warn",
             "a mesh has no UVs: the target generates lightmap UVs on import; author UVs "
             "for control");
    }
    if (!any_lods) {
        push("lod", "info", "no LOD levels: add them for distance scaling");
    } else {
        push("lod", "pass", "LOD levels present");
    }
    bool failed = false;
    for (const auto& c : checks)
        if (c.value("status", "") == "fail") failed = true;
    return ok_result(failed ? "preflight failed" : "preflight passed",
                     {{"target", target},
                      {"verdict", failed ? "fail" : "pass"},
                      {"checks", checks},
                      {"measured",
                       {{"max_verts", max_verts},
                        {"triangles", total_tris},
                        {"quads", quads},
                        {"scene_diagonal", diag},
                        {"max_texture_dimension", max_dim}}}});
}

// ---------------------------------------------------------------------------
// F05 — gate_import_sim
// ---------------------------------------------------------------------------

GateResult gate_import_sim_op(const Scene& scene, const nlohmann::json& op) {
    GateResult early;
    if (!require_meshes(scene, early)) return early;
    std::string target = json_str(op, "target", "unity");
    if (target != "unity" && target != "godot" && target != "unreal")
        return fail_result("gate_import_sim: target must be unity, godot or unreal, not '" +
                           target + "'");
    TargetRules r = target_rules(target);
    std::vector<int> nodes = mesh_nodes(scene);
    int quads = 0;
    bool any_no_uv = false, any_proxy = false;
    nlohmann::json splits = nlohmann::json::array();
    for (int ni : nodes) {
        const Mesh& m = scene.meshes[scene.nodes[ni].mesh];
        quads += mesh_quad_count(m);
        if (!m.has_uv) any_no_uv = true;
        if (is_proxy_name(scene.nodes[ni].name)) any_proxy = true;
        if (r.max_verts > 0 && static_cast<int>(m.positions.size()) > r.max_verts) {
            int parts = (static_cast<int>(m.positions.size()) + r.max_verts - 1) / r.max_verts;
            splits.push_back({{"mesh", mesh_label(scene, ni)},
                              {"verts", static_cast<int>(m.positions.size())},
                              {"parts", parts}});
        }
    }
    nlohmann::json predictions = {{"triangulate_quads", quads},
                                 {"axis_convert", r.axis_convert},
                                 {"scale_factor", r.scale_factor},
                                 {"scale_note", r.scale_note},
                                 {"material_map", r.material_map},
                                 {"vertex_split", splits},
                                 {"texture_flip_y", target == "unity"},
                                 {"lightmap_uv", any_no_uv ? "generated on import"
                                                          : "kept from source"},
                                 {"collision", any_proxy ? "COL_ / UCX_ meshes used"
                                                        : "auto-convex generated"}};
    return ok_result("import simulated for " + target,
                     {{"target", target}, {"predictions", predictions}});
}

// ---------------------------------------------------------------------------
// F06 — gate_perf_predict
// ---------------------------------------------------------------------------

GateResult gate_perf_predict_op(const Scene& scene, const nlohmann::json& op) {
    GateResult early;
    if (!require_meshes(scene, early)) return early;
    std::vector<int> nodes = mesh_nodes(scene);
    int tris = 0, verts = 0;
    for (int ni : nodes) {
        const Mesh& m = scene.meshes[scene.nodes[ni].mesh];
        tris += mesh_triangle_count(m);
        verts += static_cast<int>(m.positions.size());
    }
    // One draw call per mesh node (one material per node); texture
    // memory is stored bytes plus a 4/3 mip-chain factor; a vertex
    // is budgeted at 32 bytes (position + normal + uv + tangent).
    int draw_calls = static_cast<int>(nodes.size());
    double tex_mb = 0.0;
    for (const auto& t : scene.textures)
        tex_mb += static_cast<double>(t.bytes.size()) * 4.0 / 3.0 / 1e6;
    double vert_mb = verts * 32.0 / 1e6;
    double total_mb = tex_mb + vert_mb;
    nlohmann::json est = {{"draw_calls", draw_calls},
                          {"triangles", tris},
                          {"vertices", verts},
                          {"texture_memory_mb", tex_mb},
                          {"vertex_memory_mb", vert_mb},
                          {"total_estimated_mb", total_mb},
                          {"model", "1 draw call per mesh node; 32 bytes per vertex; "
                                    "texture bytes x 4/3 for mipmaps"}};
    nlohmann::json out = {{"estimates", est}};
    if (op.contains("budgets") || op.contains("max_draw_calls") ||
        op.contains("max_total_tris") || op.contains("max_texture_memory_mb")) {
        GateBudgets b = parse_budgets(op);
        bool pass = draw_calls <= b.max_draw_calls && tris <= b.max_total_tris &&
                    tex_mb <= b.max_texture_memory_mb;
        out["budgets"] = {{"draw_calls", {{"measured", draw_calls},
                                          {"limit", b.max_draw_calls},
                                          {"pass", draw_calls <= b.max_draw_calls}}},
                          {"triangles", {{"measured", tris},
                                        {"limit", b.max_total_tris},
                                        {"pass", tris <= b.max_total_tris}}},
                          {"texture_memory_mb", {{"measured", tex_mb},
                                                {"limit", b.max_texture_memory_mb},
                                                {"pass", tex_mb <= b.max_texture_memory_mb}}}};
        out["verdict"] = pass ? "pass" : "fail";
    }
    return ok_result("performance predicted", out);
}

// ---------------------------------------------------------------------------
// F07 — gate_texture_budget
// ---------------------------------------------------------------------------

GateResult gate_texture_budget_op(const Scene& scene, const nlohmann::json& op) {
    GateBudgets b = parse_budgets(op);
    nlohmann::json textures = nlohmann::json::array();
    double total_mb = 0.0;
    bool all_pass = true;
    for (const auto& t : scene.textures) {
        double mb = static_cast<double>(t.bytes.size()) * 4.0 / 3.0 / 1e6;
        total_mb += mb;
        int longest = std::max(t.width, t.height);
        bool pass = longest <= b.max_texture_px;
        all_pass &= pass;
        textures.push_back({{"name", t.name},
                            {"width", t.width},
                            {"height", t.height},
                            {"bytes", static_cast<int>(t.bytes.size())},
                            {"mip_bytes", static_cast<int>(t.bytes.size() * 4 / 3)},
                            {"memory_mb", mb},
                            {"longest_edge_ok", pass}});
    }
    bool count_ok = static_cast<int>(scene.textures.size()) <= b.max_textures;
    bool mem_ok = total_mb <= b.max_texture_memory_mb;
    all_pass &= count_ok && mem_ok;
    return ok_result(all_pass ? "texture budget passes" : "texture budget exceeded",
                     {{"verdict", all_pass ? "pass" : "fail"},
                      {"textures", textures},
                      {"total",
                       {{"count", static_cast<int>(scene.textures.size())},
                        {"count_limit", b.max_textures},
                        {"memory_mb", total_mb},
                        {"memory_limit_mb", b.max_texture_memory_mb},
                        {"count_ok", count_ok},
                        {"memory_ok", mem_ok}}},
                      {"max_texture_px", b.max_texture_px}});
}

// ---------------------------------------------------------------------------
// F08 — gate_shader_variants
// ---------------------------------------------------------------------------

GateResult gate_shader_variants_op(const Scene& scene, const nlohmann::json& op) {
    GateBudgets b = parse_budgets(op);
    std::set<std::string> features;
    nlohmann::json per_material = nlohmann::json::array();
    std::set<std::string> signatures;
    bool any_skinned = false;
    for (int ni : mesh_nodes(scene)) {
        const Mesh& m = scene.meshes[scene.nodes[ni].mesh];
        if (!m.skin.empty()) any_skinned = true;
    }
    if (any_skinned) features.insert("skinned");
    for (const auto& mat : scene.materials) {
        std::vector<std::string> used;
        if (mat.tex_base_color >= 0) used.push_back("base_color_texture");
        if (mat.tex_normal >= 0) used.push_back("normal_map");
        if (mat.tex_metallic_roughness >= 0) used.push_back("metallic_roughness_map");
        if (mat.tex_occlusion >= 0) used.push_back("occlusion_map");
        if (mat.tex_emissive >= 0) used.push_back("emissive_map");
        if (mat.sss > 0.0f) used.push_back("sss");
        for (const auto& u : used) features.insert(u);
        std::string sig;
        for (const auto& u : used) {
            if (!sig.empty()) sig += "+";
            sig += u;
        }
        signatures.insert(sig);
        per_material.push_back({{"material", mat.name}, {"features", used}});
    }
    if (any_skinned) signatures.insert("skinned");
    // Worst case: every combination of the binary features used
    // anywhere is compiled, so 2^n variants.
    int n = static_cast<int>(features.size());
    long estimated = 1L << std::min(n, 30);
    std::string verdict = "pass";
    if (estimated > b.shader_fail_variants) verdict = "fail";
    else if (estimated > b.shader_warn_variants) verdict = "warn";
    nlohmann::json feats = nlohmann::json::array();
    for (const auto& f : features) feats.push_back(f);
    return ok_result("shader variants estimated: " + std::to_string(estimated),
                     {{"features_used", feats},
                      {"estimated_variants", estimated},
                      {"distinct_combinations", static_cast<int>(signatures.size())},
                      {"per_material", per_material},
                      {"model", "worst case 2^n over the n binary features used anywhere"},
                      {"warn_at", b.shader_warn_variants},
                      {"fail_at", b.shader_fail_variants},
                      {"verdict", verdict}});
}

// ---------------------------------------------------------------------------
// F09 — gate_lod_chain
// ---------------------------------------------------------------------------

GateResult gate_lod_chain_op(const Scene& scene, const nlohmann::json& op) {
    GateResult early;
    if (!require_meshes(scene, early)) return early;
    GateBudgets b = parse_budgets(op);
    std::vector<int> nodes;
    std::string err;
    if (!resolve_mesh_filter(scene, op, nodes, err))
        return fail_result("gate_lod_chain: " + err);
    nlohmann::json detail;
    std::vector<GateFinding> fs = check_lod(scene, nodes, b, detail);
    int fails = count_severity(fs, "fail");
    return ok_result(fails == 0 ? "LOD chain valid" : "LOD chain invalid",
                     {{"verdict", fails == 0 ? "pass" : "fail"},
                      {"meshes", detail},
                      {"findings", findings_json(fs)}});
}

// ---------------------------------------------------------------------------
// F10 — gate_collision_proxy
// ---------------------------------------------------------------------------

GateResult gate_collision_proxy_op(const Scene& scene, const nlohmann::json& op) {
    GateResult early;
    if (!require_meshes(scene, early)) return early;
    bool require_collision = json_bool(op, "require_collision", false);
    std::vector<int> nodes;
    std::string err;
    if (!resolve_mesh_filter(scene, op, nodes, err))
        return fail_result("gate_collision_proxy: " + err);
    nlohmann::json detail;
    std::vector<GateFinding> fs = check_collision(scene, nodes, require_collision, detail);
    int fails = count_severity(fs, "fail");
    return ok_result(fails == 0 ? "collision proxies enclose the visuals"
                                : "collision proxy problems",
                     {{"verdict", fails == 0 ? "pass" : "fail"},
                      {"meshes", detail},
                      {"findings", findings_json(fs)}});
}

// ---------------------------------------------------------------------------
// F11 — gate_material_count
// ---------------------------------------------------------------------------

GateResult gate_material_count_op(const Scene& scene, const nlohmann::json& op) {
    GateBudgets b = parse_budgets(op);
    nlohmann::json materials = nlohmann::json::array();
    for (const auto& mat : scene.materials) {
        int slots = 0;
        if (mat.tex_base_color >= 0) ++slots;
        if (mat.tex_metallic_roughness >= 0) ++slots;
        if (mat.tex_normal >= 0) ++slots;
        if (mat.tex_occlusion >= 0) ++slots;
        if (mat.tex_emissive >= 0) ++slots;
        materials.push_back({{"material", mat.name}, {"slots", slots}});
    }
    std::vector<GateFinding> fs;
    if (static_cast<int>(scene.materials.size()) > b.max_materials) {
        fs.push_back({"over_budget_materials", "fail", "",
                      std::to_string(scene.materials.size()) + " materials exceeds budget " +
                          std::to_string(b.max_materials),
                      {{"materials", static_cast<int>(scene.materials.size())},
                       {"limit", b.max_materials}}});
    }
    std::vector<GateFinding> slot_fs = check_material_slots(scene, b);
    fs.insert(fs.end(), slot_fs.begin(), slot_fs.end());
    int fails = count_severity(fs, "fail");
    return ok_result(fails == 0 ? "material count within budget" : "material budget exceeded",
                     {{"verdict", fails == 0 ? "pass" : "fail"},
                      {"materials", materials},
                      {"count", static_cast<int>(scene.materials.size())},
                      {"limit", b.max_materials},
                      {"max_slots_per_material", b.max_slots_per_material},
                      {"findings", findings_json(fs)}});
}

// ---------------------------------------------------------------------------
// F12 — gate_uv_overlap
// ---------------------------------------------------------------------------

GateResult gate_uv_overlap_op(const Scene& scene, const nlohmann::json& op) {
    GateResult early;
    if (!require_meshes(scene, early)) return early;
    std::vector<int> nodes;
    std::string err;
    if (!resolve_mesh_filter(scene, op, nodes, err))
        return fail_result("gate_uv_overlap: " + err);
    nlohmann::json detail;
    std::vector<GateFinding> fs = check_uv(scene, nodes, detail);
    int fails = count_severity(fs, "fail");
    return ok_result("UV overlap measured",
                     {{"verdict", fails == 0 ? "pass" : "fail"},
                      {"meshes", detail},
                      {"findings", findings_json(fs)},
                      {"grid", 16}});
}

// ---------------------------------------------------------------------------
// F13 — gate_texel_density
// ---------------------------------------------------------------------------

GateResult gate_texel_density_op(const Scene& scene, const nlohmann::json& op) {
    GateResult early;
    if (!require_meshes(scene, early)) return early;
    GateBudgets b = parse_budgets(op);
    std::vector<int> nodes;
    std::string err;
    if (!resolve_mesh_filter(scene, op, nodes, err))
        return fail_result("gate_texel_density: " + err);
    nlohmann::json detail;
    std::vector<GateFinding> fs = check_texel(scene, nodes, b, detail);
    int fails = count_severity(fs, "fail");
    return ok_result("texel density measured",
                     {{"verdict", fails == 0 ? "pass" : "fail"},
                      {"meshes", detail},
                      {"findings", findings_json(fs)},
                      {"thresholds",
                       {{"cv_warn", b.texel_cv_warn}, {"cv_fail", b.texel_cv_fail}}}});
}

// ---------------------------------------------------------------------------
// F14 — gate_normal_strength
// ---------------------------------------------------------------------------

GateResult gate_normal_strength_op(const Scene& scene, const nlohmann::json& op) {
    GateResult early;
    if (!require_meshes(scene, early)) return early;
    GateBudgets b = parse_budgets(op);
    std::vector<int> nodes;
    std::string err;
    if (!resolve_mesh_filter(scene, op, nodes, err))
        return fail_result("gate_normal_strength: " + err);
    nlohmann::json detail;
    std::vector<GateFinding> fs = check_normal(scene, nodes, b, detail);
    int fails = count_severity(fs, "fail");
    return ok_result("normal-map strength measured",
                     {{"verdict", fails == 0 ? "pass" : "fail"},
                      {"meshes", detail},
                      {"findings", findings_json(fs)},
                      {"thresholds",
                       {{"weak_deg", b.normal_weak_deg},
                        {"strong_deg", b.normal_strong_deg}}}});
}

// ---------------------------------------------------------------------------
// F15 — gate_nonmanifold
// ---------------------------------------------------------------------------

GateResult gate_nonmanifold_op(const Scene& scene, const nlohmann::json& op) {
    GateResult early;
    if (!require_meshes(scene, early)) return early;
    std::vector<int> nodes;
    std::string err;
    if (!resolve_mesh_filter(scene, op, nodes, err))
        return fail_result("gate_nonmanifold: " + err);
    std::vector<GateFinding> fs;
    nlohmann::json meshes = nlohmann::json::array();
    for (int ni : nodes) {
        const Mesh& m = scene.meshes[scene.nodes[ni].mesh];
        const std::string name = mesh_label(scene, ni);
        auto census = edge_census(m);
        nlohmann::json edges = nlohmann::json::array();
        int total = 0;
        for (const auto& kv : census) {
            if (kv.second.count <= 2) continue;
            ++total;
            if (static_cast<int>(edges.size()) < 20) {
                Vec3 a = m.positions[kv.first.first];
                Vec3 b = m.positions[kv.first.second];
                edges.push_back({{"a", {a.x, a.y, a.z}},
                                 {"b", {b.x, b.y, b.z}},
                                 {"faces", kv.second.count},
                                 {"face_indices", kv.second.faces}});
            }
        }
        meshes.push_back({{"mesh", name},
                          {"nonmanifold_edges", total},
                          {"locations", edges}});
        if (total > 0) {
            fs.push_back({"nonmanifold_edge", "fail", name,
                          std::to_string(total) + " edges shared by more than two faces",
                          {{"nonmanifold_edges", total}}});
        }
    }
    int fails = count_severity(fs, "fail");
    return ok_result(fails == 0 ? "no non-manifold edges" : "non-manifold edges found",
                     {{"verdict", fails == 0 ? "pass" : "fail"},
                      {"meshes", meshes},
                      {"findings", findings_json(fs)}});
}

// ---------------------------------------------------------------------------
// F16 — gate_degenerate
// ---------------------------------------------------------------------------

GateResult gate_degenerate_op(const Scene& scene, const nlohmann::json& op) {
    GateResult early;
    if (!require_meshes(scene, early)) return early;
    std::vector<int> nodes;
    std::string err;
    if (!resolve_mesh_filter(scene, op, nodes, err))
        return fail_result("gate_degenerate: " + err);
    std::vector<GateFinding> fs;
    nlohmann::json meshes = nlohmann::json::array();
    for (int ni : nodes) {
        const Mesh& m = scene.meshes[scene.nodes[ni].mesh];
        const std::string name = mesh_label(scene, ni);
        nlohmann::json faces = nlohmann::json::array();
        nlohmann::json dupes = nlohmann::json::array();
        nlohmann::json nonfinite = nlohmann::json::array();
        std::vector<Tri> tris = triangulate(m);
        int degen = 0;
        for (const Tri& t : tris) {
            double area = tri_area(m.positions[t.v[0]], m.positions[t.v[1]], m.positions[t.v[2]]);
            if (area < 1e-12) {
                ++degen;
                if (static_cast<int>(faces.size()) < 20) faces.push_back(t.face);
            }
        }
        // Duplicate vertices: same quantised position, different index.
        std::map<std::tuple<int, int, int>, int> seen;
        for (size_t vi = 0; vi < m.positions.size(); ++vi) {
            const Vec3& p = m.positions[vi];
            if (!std::isfinite(p.x) || !std::isfinite(p.y) || !std::isfinite(p.z)) {
                if (static_cast<int>(nonfinite.size()) < 20)
                    nonfinite.push_back(static_cast<int>(vi));
                continue;
            }
            auto key = std::make_tuple(static_cast<int>(std::round(p.x * 1e6)),
                                       static_cast<int>(std::round(p.y * 1e6)),
                                       static_cast<int>(std::round(p.z * 1e6)));
            auto it = seen.find(key);
            if (it == seen.end()) {
                seen[key] = static_cast<int>(vi);
            } else if (static_cast<int>(dupes.size()) < 20) {
                dupes.push_back({{"vertex", static_cast<int>(vi)},
                                 {"duplicate_of", it->second}});
            }
        }
        meshes.push_back({{"mesh", name},
                          {"degenerate_faces", degen},
                          {"degenerate_face_indices", faces},
                          {"duplicate_vertices", dupes},
                          {"non_finite_vertices", nonfinite}});
        if (degen > 0) {
            fs.push_back({"degenerate_face", "fail", name,
                          std::to_string(degen) + " zero-area faces",
                          {{"degenerate_faces", degen}}});
        }
        if (!nonfinite.empty()) {
            fs.push_back({"non_finite", "fail", name,
                          std::to_string(nonfinite.size()) +
                              " vertices with NaN or infinite coordinates",
                          {{"non_finite", static_cast<int>(nonfinite.size())}}});
        }
        if (!dupes.empty()) {
            fs.push_back({"duplicate_vertices", "warn", name,
                          "duplicate vertices found; weld to merge them",
                          {{"count", static_cast<int>(dupes.size())}}});
        }
    }
    int fails = count_severity(fs, "fail");
    return ok_result(fails == 0 ? "no degenerate geometry" : "degenerate geometry found",
                     {{"verdict", fails == 0 ? "pass" : "fail"},
                      {"meshes", meshes},
                      {"findings", findings_json(fs)}});
}

// ---------------------------------------------------------------------------
// F17 — gate_scale_consistency
// ---------------------------------------------------------------------------

GateResult gate_scale_consistency_op(const Scene& scene, const nlohmann::json& op) {
    GateResult early;
    if (!require_meshes(scene, early)) return early;
    GateBudgets b = parse_budgets(op);
    std::vector<int> nodes;
    std::string err;
    if (!resolve_mesh_filter(scene, op, nodes, err))
        return fail_result("gate_scale_consistency: " + err);
    nlohmann::json detail;
    std::vector<GateFinding> fs = check_scale(scene, nodes, b, detail);
    int fails = count_severity(fs, "fail");
    return ok_result("scale coherence measured",
                     {{"verdict", fails == 0 ? "pass" : "fail"},
                      {"meshes", detail},
                      {"findings", findings_json(fs)},
                      {"outlier_factor", b.scale_outlier_factor}});
}

// ---------------------------------------------------------------------------
// F18 — gate_naming
// ---------------------------------------------------------------------------

GateResult gate_naming_op(const Scene& scene, const nlohmann::json& op) {
    (void)op;
    std::vector<GateFinding> fs = check_naming(scene);
    int fails = count_severity(fs, "fail");
    return ok_result(fails == 0 ? "all names conform" : "naming violations found",
                     {{"verdict", fails == 0 ? "pass" : "fail"},
                      {"convention", "PascalCase letters, digits and underscores, "
                                     "starting with an uppercase letter, no spaces"},
                      {"violations", findings_json(fs)},
                      {"findings", findings_json(fs)}});
}

// ---------------------------------------------------------------------------
// F19 — gate_interpenetration
// ---------------------------------------------------------------------------

GateResult gate_interpenetration_op(const Scene& scene, const nlohmann::json& op) {
    GateResult early;
    if (!require_meshes(scene, early)) return early;
    std::vector<int> nodes;
    std::string err;
    if (!resolve_mesh_filter(scene, op, nodes, err))
        return fail_result("gate_interpenetration: " + err);
    nlohmann::json detail;
    std::vector<GateFinding> fs = check_interpenetration(scene, nodes, detail);
    int fails = count_severity(fs, "fail");
    return ok_result(fails == 0 ? "no interpenetration" : "interpenetration found",
                     {{"verdict", fails == 0 ? "pass" : "fail"},
                      {"pairs", detail},
                      {"findings", findings_json(fs)}});
}

// ---------------------------------------------------------------------------
// F20 — gate_fixable
// ---------------------------------------------------------------------------

GateResult gate_fixable_op(const Scene& scene, const nlohmann::json& op) {
    GateResult early;
    if (!require_meshes(scene, early)) return early;
    GateBudgets b = parse_budgets(op);
    bool require_collision = json_bool(op, "require_collision", false);
    std::vector<int> nodes;
    std::string err;
    if (!resolve_mesh_filter(scene, op, nodes, err))
        return fail_result("gate_fixable: " + err);
    nlohmann::json detail;
    std::vector<GateFinding> fs = gate_run_all(scene, nodes, b, require_collision, detail);
    nlohmann::json fixable = nlohmann::json::array();
    nlohmann::json unfixable = nlohmann::json::array();
    for (const auto& f : fs) {
        FixEntry fix = fix_for(f, scene, b);
        nlohmann::json j = finding_json(f);
        if (fix.fixable) {
            j["fix_op"] = fix.fix_op;
            j["fix_params"] = fix.fix_params;
            fixable.push_back(j);
        } else {
            j["fix_op"] = nullptr;
            j["reason"] = fix.reason;
            unfixable.push_back(j);
        }
    }
    return ok_result(std::to_string(fixable.size()) + " fixable findings, " +
                         std::to_string(unfixable.size()) + " unfixable",
                     {{"fixable", fixable},
                      {"unfixable", unfixable},
                      {"counts", {{"fixable", static_cast<int>(fixable.size())},
                                  {"unfixable", static_cast<int>(unfixable.size())},
                                  {"total", static_cast<int>(fs.size())}}}});
}

}  // namespace kiln
