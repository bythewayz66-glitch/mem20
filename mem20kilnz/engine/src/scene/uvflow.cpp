#include "uvflow.hpp"

#include "scene.hpp"
#include "texture.hpp"
#include "unwrap.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <functional>
#include <map>
#include <set>
#include <unordered_map>
#include <utility>

namespace kiln {
namespace {

using nlohmann::json;
constexpr double kPi = 3.14159265358979323846;

UvFlowResult fail(const std::string& m) {
    UvFlowResult r;
    r.ok = false;
    r.message = m;
    return r;
}
UvFlowResult ok(json data, const std::string& m = "") {
    UvFlowResult r;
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
bool boolean(const json& op, const char* k, bool d) {
    return op.contains(k) && op[k].is_boolean() ? op[k].get<bool>() : d;
}
std::set<std::string> name_set(const json& op, const char* k) {
    std::set<std::string> out;
    if (op.contains(k) && op[k].is_array())
        for (const auto& v : op[k])
            if (v.is_string()) out.insert(v.get<std::string>());
    return out;
}
double clampd(double v, double lo, double hi) {
    return v < lo ? lo : (v > hi ? hi : v);
}
double fract(double x) { return x - std::floor(x); }
// Wrap a UV delta to [-0.5, 0.5]: textures repeat every 1.0, so an
// offset of 0.98 is a pattern break of -0.02, not 0.98.
double wrap_delta(double x) { return x - std::round(x); }
int axis_of(const std::string& s) {
    if (s == "x") return 0;
    if (s == "y") return 1;
    if (s == "z") return 2;
    return -1;
}
Vec3 axis_vec(int a) {
    return a == 0 ? Vec3{1, 0, 0} : (a == 1 ? Vec3{0, 1, 0} : Vec3{0, 0, 1});
}
double comp(Vec3 v, int a) { return a == 0 ? v.x : (a == 1 ? v.y : v.z); }
json vec_json(Vec3 v) { return {v.x, v.y, v.z}; }
json uv_json(Vec2 v) { return {v.x, v.y}; }

// One mesh node lifted into world space with its corner UVs.
// tuv[tri][corner] mirrors corner_attr[tri*3+corner] exactly (fan
// triangulation order), so write-back is a straight copy.
struct UvPart {
    int node = -1;
    int mesh = -1;
    int material = -1;
    std::string name;
    Mat4 world;
    std::vector<Vec3> wp;                        // world positions
    std::vector<std::array<uint32_t, 3>> tris;   // fan triangles
    std::vector<int> tri_face;
    std::vector<std::array<Vec2, 3>> tuv;        // corner UVs
    std::vector<std::vector<uint32_t>> adj;      // edge adjacency
    bool has_uv = false;
    bool dirty = false;
};

struct LoadOpts {
    bool honour_target = true;
    bool require_uv = true;      // drop parts without UVs (named)
    bool for_mutation = false;   // shared-mesh refusal, protect list
};

bool load_parts(Scene& s, const json& op, std::vector<UvPart>& parts,
                std::vector<std::string>& skipped_no_uv, std::string& err,
                const LoadOpts& opts) {
    std::string target = opts.honour_target ? str(op, "target") : "";
    std::set<std::string> protect =
        opts.for_mutation ? name_set(op, "protect") : std::set<std::string>{};
    bool target_found = target.empty();
    std::map<int, std::string> mesh_owner;
    for (int i = 0; i < static_cast<int>(s.nodes.size()); ++i) {
        const Node& n = s.nodes[static_cast<size_t>(i)];
        if (n.type != NodeType::Mesh || n.mesh < 0 ||
            n.mesh >= static_cast<int>(s.meshes.size()))
            continue;
        if (!target.empty() && n.name == target) target_found = true;
        if (!target.empty() && n.name != target) continue;
        if (protect.count(n.name)) continue;
        const Mesh& m = s.meshes[static_cast<size_t>(n.mesh)];
        if (m.positions.empty() || m.faces.empty()) continue;
        UvPart p;
        p.node = i;
        p.mesh = n.mesh;
        p.material = n.material;
        p.name = n.name;
        p.world = s.world_matrix(i);
        p.wp.reserve(m.positions.size());
        for (const Vec3& q : m.positions)
            p.wp.push_back(transform_point(p.world, q));
        p.adj.assign(m.positions.size(), {});
        std::set<std::pair<uint32_t, uint32_t>> edges;
        for (int fi = 0; fi < static_cast<int>(m.faces.size()); ++fi) {
            const Face& f = m.faces[static_cast<size_t>(fi)];
            if (f.v.size() < 3) continue;
            for (size_t k = 1; k + 1 < f.v.size(); ++k) {
                uint32_t a = f.v[0], b = f.v[k], c = f.v[k + 1];
                if (a >= m.positions.size() || b >= m.positions.size() ||
                    c >= m.positions.size())
                    continue;
                p.tris.push_back({a, b, c});
                p.tri_face.push_back(fi);
            }
            for (size_t k = 0; k < f.v.size(); ++k) {
                uint32_t a = f.v[k], b = f.v[(k + 1) % f.v.size()];
                if (a >= m.positions.size() || b >= m.positions.size() ||
                    a == b)
                    continue;
                if (edges.insert({std::min(a, b), std::max(a, b)}).second) {
                    p.adj[a].push_back(b);
                    p.adj[b].push_back(a);
                }
            }
        }
        // Corner UVs exist only when corner_attr matches the fan
        // triangulation exactly; anything else is stale data and is
        // reported as no UVs, never read as if it were current.
        if (m.has_uv && m.corner_attr.size() == p.tris.size() * 3 &&
            !p.tris.empty()) {
            p.has_uv = true;
            p.tuv.resize(p.tris.size());
            for (size_t t = 0; t < p.tris.size(); ++t)
                for (int c = 0; c < 3; ++c)
                    p.tuv[t][c] = m.corner_attr[t * 3 + c].uv;
        }
        if (opts.require_uv && !p.has_uv) {
            skipped_no_uv.push_back(p.name);
            continue;
        }
        if (opts.for_mutation) {
            auto it = mesh_owner.find(p.mesh);
            if (it != mesh_owner.end()) {
                err = "mesh is shared by nodes '" + it->second + "' and '" +
                      p.name +
                      "' — one UV field cannot serve two placements; "
                      "duplicate the mesh or target one node";
                return false;
            }
            mesh_owner[p.mesh] = p.name;
        }
        parts.push_back(std::move(p));
    }
    if (!target_found) {
        err = "target '" + target + "' is not a mesh node in the scene";
        return false;
    }
    if (parts.empty()) {
        if (!skipped_no_uv.empty())
            err = "no part carries UVs (without UVs: " +
                  skipped_no_uv.front() +
                  (skipped_no_uv.size() > 1
                       ? " and " +
                             std::to_string(skipped_no_uv.size() - 1) +
                             " more"
                       : "") +
                  ") — run uv_box, uv_unwrap or uv_unify_field first";
        else
            err = target.empty() ? "no mesh parts in the scene"
                                 : "target '" + target + "' has no geometry";
        return false;
    }
    return true;
}

void write_back(Scene& s, UvPart& p) {
    if (!p.dirty) return;
    Mesh& m = s.meshes[static_cast<size_t>(p.mesh)];
    if (m.corner_attr.size() != p.tris.size() * 3) {
        // Field ops can author UVs on a mesh that had none: build
        // corner attributes with placeholder normals flagged as
        // unauthored, the #584 convention, so shading still derives
        // normals from the smooth flag.
        m.corner_attr.assign(p.tris.size() * 3, CornerAttr{});
        for (auto& ca : m.corner_attr) {
            ca.has_normal = false;
            ca.has_uv = true;
        }
    }
    for (size_t t = 0; t < p.tris.size(); ++t)
        for (int c = 0; c < 3; ++c) {
            CornerAttr& ca = m.corner_attr[t * 3 + c];
            ca.uv = p.tuv[t][c];
            ca.has_uv = true;
        }
    m.has_uv = true;
    mesh_sync_render(m);
    p.dirty = false;
}
void write_all(Scene& s, std::vector<UvPart>& parts) {
    for (UvPart& p : parts) write_back(s, p);
}

double diagonal_of(const std::vector<UvPart>& parts) {
    double lo[3] = {0, 0, 0}, hi[3] = {0, 0, 0};
    bool any = false;
    for (const UvPart& p : parts)
        for (const Vec3& q : p.wp) {
            const double c[3] = {q.x, q.y, q.z};
            if (!any) {
                for (int a = 0; a < 3; ++a) lo[a] = hi[a] = c[a];
                any = true;
            } else
                for (int a = 0; a < 3; ++a) {
                    lo[a] = std::min(lo[a], c[a]);
                    hi[a] = std::max(hi[a], c[a]);
                }
        }
    double d = 0;
    for (int a = 0; a < 3; ++a) d += (hi[a] - lo[a]) * (hi[a] - lo[a]);
    return std::sqrt(d);
}

// Per-triangle UV Jacobian in world space. Tu = gradient of u over
// the surface (direction and rate at which u grows), Tv likewise.
// density_ratio = uv_area / world_area = |Tu x Tv|.
struct TriJac {
    Vec3 tu{0, 0, 0}, tv{0, 0, 0};
    double world_area = 0;
    double uv_area = 0;        // signed
    double density_ratio = 0;  // |uv_area| / world_area
    double anisotropy = 1;     // sigma_max / sigma_min, >= 1
    bool degenerate = false;
};

TriJac tri_jacobian(const UvPart& p, size_t t) {
    TriJac j;
    const auto& tri = p.tris[t];
    Vec3 p0 = p.wp[tri[0]], p1 = p.wp[tri[1]], p2 = p.wp[tri[2]];
    Vec3 e1 = p1 - p0, e2 = p2 - p0;
    Vec3 n = cross(e1, e2);
    double n2 = dot(n, n);
    j.world_area = 0.5 * std::sqrt(n2);
    Vec2 q0 = p.tuv[t][0], q1 = p.tuv[t][1], q2 = p.tuv[t][2];
    double du1 = q1.x - q0.x, dv1 = q1.y - q0.y;
    double du2 = q2.x - q0.x, dv2 = q2.y - q0.y;
    j.uv_area = 0.5 * (du1 * dv2 - du2 * dv1);
    if (n2 < 1e-20 || j.world_area < 1e-14) {
        j.degenerate = true;
        return j;
    }
    // Dual-basis gradients: Tu.e1 = du1, Tu.e2 = du2, Tu ⟂ n.
    Vec3 ne1 = cross(n, e1), ne2 = cross(n, e2);
    j.tu = (ne1 * static_cast<float>(du2) - ne2 * static_cast<float>(du1)) /
           static_cast<float>(n2);
    j.tv = (ne1 * static_cast<float>(dv2) - ne2 * static_cast<float>(dv1)) /
           static_cast<float>(n2);
    j.density_ratio = std::abs(j.uv_area) / j.world_area;
    double guu = dot(j.tu, j.tu), gvv = dot(j.tv, j.tv),
           guv = dot(j.tu, j.tv);
    double tr = guu + gvv, det = guu * gvv - guv * guv;
    double disc = std::sqrt(std::max(0.0, tr * tr / 4 - det));
    double lmax = tr / 2 + disc, lmin = std::max(1e-18, tr / 2 - disc);
    j.anisotropy = std::sqrt(lmax / lmin);
    if (std::abs(j.uv_area) < 1e-14) j.degenerate = true;
    return j;
}

// Per-position mean UV (corners averaged) and mean Tu. A position
// whose corners disagree is on an internal UV seam; the spread is
// reported by island/mirror checks, the mean is what seam pairing
// compares across parts.
struct VertUv {
    std::vector<Vec2> uv;
    std::vector<Vec3> tu;
    std::vector<char> seen;
};
VertUv vertex_uvs(const UvPart& p) {
    VertUv v;
    v.uv.assign(p.wp.size(), Vec2{0, 0});
    v.tu.assign(p.wp.size(), Vec3{0, 0, 0});
    v.seen.assign(p.wp.size(), 0);
    std::vector<double> wsum(p.wp.size(), 0);
    std::vector<double> cnt(p.wp.size(), 0);
    for (size_t t = 0; t < p.tris.size(); ++t) {
        TriJac j = tri_jacobian(p, t);
        for (int c = 0; c < 3; ++c) {
            uint32_t vi = p.tris[t][c];
            v.uv[vi].x += p.tuv[t][c].x;
            v.uv[vi].y += p.tuv[t][c].y;
            cnt[vi] += 1;
            v.tu[vi] += j.tu * static_cast<float>(j.world_area);
            wsum[vi] += j.world_area;
            v.seen[vi] = 1;
        }
    }
    for (size_t i = 0; i < p.wp.size(); ++i) {
        if (cnt[i] > 0) {
            v.uv[i].x = static_cast<float>(v.uv[i].x / cnt[i]);
            v.uv[i].y = static_cast<float>(v.uv[i].y / cnt[i]);
        }
        if (wsum[i] > 0) v.tu[i] = v.tu[i] / static_cast<float>(wsum[i]);
    }
    return v;
}

// Point-in-mesh parity (ray +X), same convention as refine: buried
// vertices are not a visible seam.
bool point_inside(const UvPart& p, Vec3 q) {
    int crossings = 0;
    for (const auto& t : p.tris) {
        Vec3 a = p.wp[t[0]], b = p.wp[t[1]], c = p.wp[t[2]];
        Vec3 e1 = b - a, e2 = c - a;
        Vec3 pv{0, -e2.z, e2.y};
        double det = dot(e1, pv);
        if (std::abs(det) < 1e-14) continue;
        double inv = 1.0 / det;
        Vec3 tv = q - a;
        double u = dot(tv, pv) * inv;
        if (u < 0 || u > 1) continue;
        Vec3 qv = cross(tv, e1);
        double v = qv.x * inv;
        if (v < 0 || u + v > 1) continue;
        double dist = dot(e2, qv) * inv;
        if (dist > 1e-9) ++crossings;
    }
    return crossings % 2 == 1;
}

struct SeamPair {
    int pa = -1, pb = -1;
    uint32_t va = 0, vb = 0;
    double dist = 0;
};

// Nearest cross-part vertex pairs within radius, deduplicated,
// buried vertices excluded. This is the seam sample every flow
// metric and repair shares, so before/after numbers are comparable.
std::vector<SeamPair> seam_pairs(const std::vector<UvPart>& parts,
                                 double radius, bool include_buried) {
    std::vector<SeamPair> out;
    if (parts.size() < 2 || radius <= 0) return out;
    double cell = radius;
    std::unordered_map<long long, std::vector<std::pair<int, uint32_t>>> grid;
    auto key = [](int x, int y, int z) {
        return (static_cast<long long>(x + 8192) << 42) |
               (static_cast<long long>(y + 8192) << 21) |
               static_cast<long long>(z + 8192);
    };
    for (int pi = 0; pi < static_cast<int>(parts.size()); ++pi)
        for (uint32_t i = 0; i < parts[pi].wp.size(); ++i) {
            Vec3 q = parts[pi].wp[i];
            grid[key(static_cast<int>(std::floor(q.x / cell)),
                     static_cast<int>(std::floor(q.y / cell)),
                     static_cast<int>(std::floor(q.z / cell)))]
                .push_back({pi, i});
        }
    std::set<std::array<long long, 4>> seen;
    for (int pi = 0; pi < static_cast<int>(parts.size()); ++pi) {
        for (uint32_t i = 0; i < parts[pi].wp.size(); ++i) {
            Vec3 q = parts[pi].wp[i];
            int cx = static_cast<int>(std::floor(q.x / cell));
            int cy = static_cast<int>(std::floor(q.y / cell));
            int cz = static_cast<int>(std::floor(q.z / cell));
            int best_part = -1;
            uint32_t best_idx = 0;
            double best = radius;
            for (int x = cx - 1; x <= cx + 1; ++x)
                for (int y = cy - 1; y <= cy + 1; ++y)
                    for (int z = cz - 1; z <= cz + 1; ++z) {
                        auto it = grid.find(key(x, y, z));
                        if (it == grid.end()) continue;
                        for (const auto& cand : it->second) {
                            if (cand.first == pi) continue;
                            double d = length(
                                parts[cand.first].wp[cand.second] - q);
                            if (d <= best) {
                                best = d;
                                best_part = cand.first;
                                best_idx = cand.second;
                            }
                        }
                    }
            if (best_part < 0) continue;
            if (!include_buried &&
                point_inside(parts[static_cast<size_t>(best_part)], q))
                continue;
            std::array<long long, 4> k = {pi, i, best_part, best_idx};
            std::array<long long, 4> kr = {best_part, best_idx, pi, i};
            if (seen.count(k) || seen.count(kr)) continue;
            seen.insert(k);
            SeamPair sp;
            sp.pa = pi;
            sp.va = i;
            sp.pb = best_part;
            sp.vb = best_idx;
            sp.dist = best;
            out.push_back(sp);
        }
    }
    return out;
}

struct FlowStats {
    int pairs = 0;
    double mean_offset = 0;      // wrapped UV offset magnitude
    double max_offset = 0;
    double mean_angle_deg = 0;   // Tu direction break
    double mean_phase = 0;       // circular phase delta, cycles
    double max_phase = 0;
    int phase_breaks = 0;        // pairs over tolerance
};

FlowStats flow_stats(const std::vector<UvPart>& parts,
                     const std::vector<SeamPair>& pairs, double repeats,
                     const std::string& phase_axis, double phase_tol) {
    FlowStats st;
    std::vector<VertUv> vuv;
    for (const UvPart& p : parts) vuv.push_back(vertex_uvs(p));
    double off_sum = 0, ang_sum = 0, phase_sum = 0;
    int ang_n = 0;
    for (const SeamPair& sp : pairs) {
        Vec2 a = vuv[sp.pa].uv[sp.va], b = vuv[sp.pb].uv[sp.vb];
        double du = wrap_delta(b.x - a.x), dv = wrap_delta(b.y - a.y);
        double off = std::sqrt(du * du + dv * dv);
        off_sum += off;
        st.max_offset = std::max(st.max_offset, off);
        Vec3 ta = vuv[sp.pa].tu[sp.va], tb = vuv[sp.pb].tu[sp.vb];
        double la = length(ta), lb = length(tb);
        if (la > 1e-9 && lb > 1e-9) {
            double c = clampd(dot(ta, tb) / (la * lb), -1, 1);
            ang_sum += std::acos(c) * 180.0 / kPi;
            ++ang_n;
        }
        double coord_a = phase_axis == "v" ? a.y : a.x;
        double coord_b = phase_axis == "v" ? b.y : b.x;
        double dphase = std::abs(wrap_delta((coord_b - coord_a) * repeats));
        phase_sum += dphase;
        st.max_phase = std::max(st.max_phase, dphase);
        if (dphase > phase_tol) ++st.phase_breaks;
    }
    st.pairs = static_cast<int>(pairs.size());
    if (st.pairs) {
        st.mean_offset = off_sum / st.pairs;
        st.mean_phase = phase_sum / st.pairs;
    }
    if (ang_n) st.mean_angle_deg = ang_sum / ang_n;
    return st;
}

json flow_json(const FlowStats& st) {
    return {{"seam_pairs", st.pairs},
            {"mean_uv_offset", st.mean_offset},
            {"max_uv_offset", st.max_offset},
            {"mean_direction_break_deg", st.mean_angle_deg},
            {"mean_phase_delta_cycles", st.mean_phase},
            {"max_phase_delta_cycles", st.max_phase},
            {"phase_breaks", st.phase_breaks}};
}

double seam_radius(const json& op, const std::vector<UvPart>& parts) {
    return num(op, "radius", diagonal_of(parts) * 0.05);
}

// Per-part texel density at a texture size: px per world unit,
// sqrt(uv_area/world_area) * size, area-weighted over triangles.
struct DensityStats {
    double mean = 0, min = 0, max = 0;
    double world_area = 0, uv_area = 0;
    int degenerate = 0;
};
DensityStats density_stats(const UvPart& p, double tex_size) {
    DensityStats d;
    double wsum = 0, dsum = 0;
    bool first = true;
    for (size_t t = 0; t < p.tris.size(); ++t) {
        TriJac j = tri_jacobian(p, t);
        d.world_area += j.world_area;
        d.uv_area += std::abs(j.uv_area);
        if (j.degenerate) {
            ++d.degenerate;
            continue;
        }
        double dens = tex_size * std::sqrt(j.density_ratio);
        dsum += dens * j.world_area;
        wsum += j.world_area;
        if (first) {
            d.min = d.max = dens;
            first = false;
        } else {
            d.min = std::min(d.min, dens);
            d.max = std::max(d.max, dens);
        }
    }
    if (wsum > 0) d.mean = dsum / wsum;
    return d;
}

// Texture resolution + PNG sampling, same bilinear repeat-wrap
// convention as the preview renderer (software.cpp sample_base_tex)
// so a probe reports the colour the render will actually show.
struct Sampler {
    bool ok = false;
    bool analytic = false;  // stripe pattern instead of image
    std::string name;
    int w = 0, h = 0;
    std::vector<uint8_t> rgba;
    // analytic stripes
    double repeats = 8, duty = 0.5;
    std::string axis = "u";
    Vec3 col_a{0.92f, 0.92f, 0.92f}, col_b{0.08f, 0.08f, 0.08f};

    Vec3 sample(Vec2 uv) const {
        if (analytic) {
            double c = axis == "v" ? uv.y : uv.x;
            double ph = fract(c * repeats);
            return ph < duty ? col_a : col_b;
        }
        auto wrap = [](float x) {
            float f = std::fmod(x, 1.0f);
            return f < 0.0f ? f + 1.0f : f;
        };
        auto texel = [&](int x, int y) {
            x = ((x % w) + w) % w;
            y = ((y % h) + h) % h;
            size_t i = (static_cast<size_t>(y) * w + x) * 4;
            return Vec3{rgba[i] / 255.0f, rgba[i + 1] / 255.0f,
                        rgba[i + 2] / 255.0f};
        };
        float fx = wrap(uv.x) * w - 0.5f;
        float fy = wrap(uv.y) * h - 0.5f;
        int x0 = static_cast<int>(std::floor(fx));
        int y0 = static_cast<int>(std::floor(fy));
        float tx = fx - x0, ty = fy - y0;
        return lerp(lerp(texel(x0, y0), texel(x0 + 1, y0), tx),
                    lerp(texel(x0, y0 + 1), texel(x0 + 1, y0 + 1), tx), ty);
    }
};

bool parse_colour(const json& v, Vec3& out) {
    if (!v.is_array() || v.size() < 3) return false;
    for (int i = 0; i < 3; ++i)
        if (!v[i].is_number()) return false;
    out = {v[0].get<float>(), v[1].get<float>(), v[2].get<float>()};
    return true;
}

// Resolve the sampler for an op: explicit pattern, named texture,
// or the base-colour texture of the target/first textured part.
bool resolve_sampler(Scene& s, const json& op,
                     const std::vector<UvPart>& parts, Sampler& out,
                     std::string& err) {
    if (boolean(op, "use_pattern", false) || op.contains("pattern")) {
        json pat = op.contains("pattern") && op["pattern"].is_object()
                       ? op["pattern"]
                       : json::object();
        out.analytic = true;
        out.ok = true;
        out.name = "pattern:stripes";
        out.repeats = num(pat, "repeats", num(op, "repeats", 8));
        out.duty = clampd(num(pat, "duty", num(op, "duty", 0.5)), 0.01, 0.99);
        out.axis = str(pat, "axis", str(op, "axis", "u"));
        if (pat.contains("colors") && pat["colors"].is_array() &&
            pat["colors"].size() >= 2) {
            parse_colour(pat["colors"][0], out.col_a);
            parse_colour(pat["colors"][1], out.col_b);
        }
        if (out.repeats <= 0) {
            err = "pattern repeats must be > 0";
            return false;
        }
        return true;
    }
    int ti = -1;
    std::string want = str(op, "texture");
    if (!want.empty()) {
        for (int i = 0; i < static_cast<int>(s.textures.size()); ++i)
            if (s.textures[static_cast<size_t>(i)].name == want) ti = i;
        if (ti < 0) {
            err = "texture '" + want + "' is not in the scene store";
            return false;
        }
    } else {
        std::string slot = str(op, "slot", "base_color");
        for (const UvPart& p : parts) {
            if (p.material < 0 ||
                p.material >= static_cast<int>(s.materials.size()))
                continue;
            int idx = material_texture_slot(
                s.materials[static_cast<size_t>(p.material)], slot);
            if (idx >= 0) {
                ti = idx;
                break;
            }
        }
        if (ti < 0) {
            err = "no " + slot +
                  " texture on any part and no texture named — assign "
                  "one (set_texture / pattern_texture_create) or pass "
                  "pattern:{repeats,axis} for an analytic stripe field";
            return false;
        }
    }
    const Texture& tex = s.textures[static_cast<size_t>(ti)];
    if (tex.mime_type != "image/png") {
        err = "texture '" + tex.name + "' is " + tex.mime_type +
              " — kiln has no JPEG decoder, so it cannot be sampled "
              "honestly; import a PNG or pass a pattern";
        return false;
    }
    std::string derr;
    if (!decode_png_rgba(tex.bytes, out.w, out.h, out.rgba, derr)) {
        err = "texture '" + tex.name + "' does not decode: " + derr;
        return false;
    }
    out.ok = true;
    out.name = tex.name;
    return true;
}

double colour_distance(Vec3 a, Vec3 b) {
    Vec3 d = a - b;
    return std::sqrt(dot(d, d) / 3.0);  // RMS channel difference 0..1
}

struct ContrastStats {
    int pairs = 0;
    double mean = 0, max = 0;
    int visible = 0;  // pairs over threshold
};
ContrastStats contrast_stats(const std::vector<UvPart>& parts,
                             const std::vector<SeamPair>& pairs,
                             const Sampler& sampler, double threshold) {
    ContrastStats cs;
    std::vector<VertUv> vuv;
    for (const UvPart& p : parts) vuv.push_back(vertex_uvs(p));
    double sum = 0;
    for (const SeamPair& sp : pairs) {
        Vec3 ca = sampler.sample(vuv[sp.pa].uv[sp.va]);
        Vec3 cb = sampler.sample(vuv[sp.pb].uv[sp.vb]);
        double d = colour_distance(ca, cb);
        sum += d;
        cs.max = std::max(cs.max, d);
        if (d > threshold) ++cs.visible;
    }
    cs.pairs = static_cast<int>(pairs.size());
    if (cs.pairs) cs.mean = sum / cs.pairs;
    return cs;
}

json skipped_json(const std::vector<std::string>& skipped) {
    json a = json::array();
    for (const auto& n : skipped) a.push_back(n);
    return a;
}

// Load helper for the common shapes, with op-prefixed refusals.
bool load_or_err(Scene& s, const json& op, const char* name,
                 std::vector<UvPart>& parts,
                 std::vector<std::string>& skipped, std::string& err,
                 LoadOpts opts) {
    if (!load_parts(s, op, parts, skipped, err, opts)) {
        err = std::string(name) + ": " + err;
        return false;
    }
    return true;
}
bool need_two(const std::vector<UvPart>& parts, const char* name,
              const char* what, std::string& err) {
    if (parts.size() >= 2) return true;
    err = std::string(name) + ": only one mesh part with UVs — " + what;
    return false;
}
bool need_pairs(const std::vector<SeamPair>& pairs, const char* name,
                double radius, std::string& err) {
    if (!pairs.empty()) return true;
    err = std::string(name) +
          ": no cross-part vertex pairs within radius " +
          std::to_string(radius) +
          " — parts do not touch; increase radius or move parts "
          "together first";
    return false;
}

}  // namespace

// ------------------------------------------------------------------
// Read-only measurement
// ------------------------------------------------------------------

UvFlowResult uv_flow_report_op(Scene& s, const json& op) {
    std::vector<UvPart> parts;
    std::vector<std::string> skipped;
    std::string err;
    LoadOpts opts;
    opts.honour_target = false;
    if (!load_or_err(s, op, "uv_flow_report", parts, skipped, err, opts))
        return fail(err);
    if (!need_two(parts, "uv_flow_report",
                  "no part-boundary seam exists to measure", err))
        return fail(err);
    double radius = seam_radius(op, parts);
    if (radius <= 0) return fail("uv_flow_report: radius must be > 0");
    double repeats = num(op, "repeats", 8);
    std::string phase_axis = str(op, "axis", "u");
    auto pairs = seam_pairs(parts, radius, boolean(op, "include_buried", false));
    FlowStats st = flow_stats(parts, pairs, repeats, phase_axis,
                              num(op, "phase_tolerance", 0.125));
    // Per part-pair breakdown, worst mean offset first.
    std::vector<VertUv> vuv;
    for (const UvPart& p : parts) vuv.push_back(vertex_uvs(p));
    struct Agg { int n = 0; double off = 0, phase = 0; };
    std::map<std::pair<std::string, std::string>, Agg> by_pair;
    for (const SeamPair& sp : pairs) {
        auto key = std::minmax(parts[sp.pa].name, parts[sp.pb].name);
        Vec2 a = vuv[sp.pa].uv[sp.va], b = vuv[sp.pb].uv[sp.vb];
        double du = wrap_delta(b.x - a.x), dv = wrap_delta(b.y - a.y);
        Agg& g = by_pair[{key.first, key.second}];
        ++g.n;
        g.off += std::sqrt(du * du + dv * dv);
        double ca = phase_axis == "v" ? a.y : a.x;
        double cb = phase_axis == "v" ? b.y : b.x;
        g.phase += std::abs(wrap_delta((cb - ca) * repeats));
    }
    json rows = json::array();
    std::vector<std::pair<double, json>> ranked;
    for (const auto& kv : by_pair) {
        json row = {{"parts", {kv.first.first, kv.first.second}},
                    {"seam_pairs", kv.second.n},
                    {"mean_uv_offset", kv.second.off / kv.second.n},
                    {"mean_phase_delta_cycles",
                     kv.second.phase / kv.second.n}};
        ranked.push_back({kv.second.off / kv.second.n, row});
    }
    std::sort(ranked.begin(), ranked.end(),
              [](const auto& a, const auto& b) { return a.first > b.first; });
    for (auto& r : ranked) rows.push_back(r.second);
    json d = flow_json(st);
    d["parts"] = static_cast<int>(parts.size());
    d["radius"] = radius;
    d["repeats"] = repeats;
    d["phase_axis"] = phase_axis;
    d["by_part_pair"] = rows;
    d["skipped_no_uv"] = skipped_json(skipped);
    d["formula"] =
        "nearest cross-part vertex pairs within radius (buried "
        "excluded); offset is the repeat-wrapped UV delta magnitude, "
        "direction break the angle between per-vertex mean grad(u), "
        "phase delta the circular stripe-phase difference in cycles";
    d["fix_ops"] = {"uv_stitch_field", "uv_phase_align",
                    "uv_continuity_solve", "uv_repair_pass"};
    return ok(d, "UV flow measured across part seams");
}

UvFlowResult uv_flow_seams_op(Scene& s, const json& op) {
    std::vector<UvPart> parts;
    std::vector<std::string> skipped;
    std::string err;
    LoadOpts opts;
    opts.honour_target = false;
    if (!load_or_err(s, op, "uv_flow_seams", parts, skipped, err, opts))
        return fail(err);
    if (!need_two(parts, "uv_flow_seams", "no seam exists to list", err))
        return fail(err);
    double radius = seam_radius(op, parts);
    if (radius <= 0) return fail("uv_flow_seams: radius must be > 0");
    int limit = static_cast<int>(num(op, "limit", 20));
    if (limit < 1 || limit > 500)
        return fail("uv_flow_seams: limit must be 1..500");
    double repeats = num(op, "repeats", 8);
    auto pairs = seam_pairs(parts, radius, boolean(op, "include_buried", false));
    std::vector<VertUv> vuv;
    for (const UvPart& p : parts) vuv.push_back(vertex_uvs(p));
    struct Row { double off; json j; };
    std::vector<Row> rows;
    for (const SeamPair& sp : pairs) {
        Vec2 a = vuv[sp.pa].uv[sp.va], b = vuv[sp.pb].uv[sp.vb];
        double du = wrap_delta(b.x - a.x), dv = wrap_delta(b.y - a.y);
        double off = std::sqrt(du * du + dv * dv);
        rows.push_back({off,
                        {{"parts", {parts[sp.pa].name, parts[sp.pb].name}},
                         {"position", vec_json(parts[sp.pa].wp[sp.va])},
                         {"distance", sp.dist},
                         {"uv_a", uv_json(a)},
                         {"uv_b", uv_json(b)},
                         {"uv_offset", off},
                         {"phase_delta_cycles",
                          std::abs(wrap_delta((b.x - a.x) * repeats))}}});
    }
    std::sort(rows.begin(), rows.end(),
              [](const Row& a, const Row& b) { return a.off > b.off; });
    json worst = json::array();
    for (int i = 0; i < limit && i < static_cast<int>(rows.size()); ++i)
        worst.push_back(rows[static_cast<size_t>(i)].j);
    return ok({{"seam_pairs", static_cast<int>(pairs.size())},
               {"radius", radius},
               {"worst", worst},
               {"skipped_no_uv", skipped_json(skipped)}},
              "worst seam pairs ranked by UV offset");
}

UvFlowResult uv_density_report_op(Scene& s, const json& op) {
    std::vector<UvPart> parts;
    std::vector<std::string> skipped;
    std::string err;
    LoadOpts opts;
    if (!load_or_err(s, op, "uv_density_report", parts, skipped, err, opts))
        return fail(err);
    double tex_size = num(op, "texture_size", 1024);
    if (tex_size <= 0)
        return fail("uv_density_report: texture_size must be > 0");
    json rows = json::array();
    std::vector<double> means;
    for (const UvPart& p : parts) {
        DensityStats d = density_stats(p, tex_size);
        means.push_back(d.mean);
        rows.push_back({{"part", p.name},
                        {"texel_density_px_per_unit", d.mean},
                        {"min", d.min},
                        {"max", d.max},
                        {"world_area", d.world_area},
                        {"uv_area", d.uv_area},
                        {"degenerate_uv_triangles", d.degenerate}});
    }
    std::vector<double> sorted = means;
    std::sort(sorted.begin(), sorted.end());
    double median = sorted.empty() ? 0 : sorted[sorted.size() / 2];
    double spread = (sorted.empty() || sorted.front() <= 0)
                        ? 0
                        : sorted.back() / sorted.front();
    json outliers = json::array();
    double tol = num(op, "outlier_ratio", 1.5);
    for (size_t i = 0; i < parts.size(); ++i)
        if (median > 0 && (means[i] > median * tol || means[i] < median / tol))
            outliers.push_back({{"part", parts[i].name},
                                {"texel_density_px_per_unit", means[i]},
                                {"ratio_to_median", means[i] / median}});
    return ok({{"texture_size", tex_size},
               {"parts", rows},
               {"median_density", median},
               {"spread_ratio", spread},
               {"outliers", outliers},
               {"skipped_no_uv", skipped_json(skipped)},
               {"formula",
                "area-weighted texture_size*sqrt(uv_area/world_area) "
                "per triangle; spread is max/min part mean"},
               {"fix_ops", {"uv_density_equalize", "uv_density_set"}}},
              "texel density measured per part");
}

UvFlowResult uv_direction_report_op(Scene& s, const json& op) {
    std::vector<UvPart> parts;
    std::vector<std::string> skipped;
    std::string err;
    LoadOpts opts;
    if (!load_or_err(s, op, "uv_direction_report", parts, skipped, err, opts))
        return fail(err);
    json rows = json::array();
    for (const UvPart& p : parts) {
        double wsum = 0;
        double align_u[3] = {0, 0, 0}, align_v[3] = {0, 0, 0};
        Vec3 mean_tu{0, 0, 0}, mean_tv{0, 0, 0};
        double coh_u = 0, coh_v = 0;
        for (size_t t = 0; t < p.tris.size(); ++t) {
            TriJac j = tri_jacobian(p, t);
            if (j.degenerate) continue;
            double w = j.world_area;
            wsum += w;
            Vec3 hu = normalize(j.tu), hv = normalize(j.tv);
            for (int a = 0; a < 3; ++a) {
                align_u[a] += w * std::abs(comp(hu, a));
                align_v[a] += w * std::abs(comp(hv, a));
            }
            mean_tu += hu * static_cast<float>(w);
            mean_tv += hv * static_cast<float>(w);
        }
        if (wsum > 0) {
            coh_u = length(mean_tu) / wsum;
            coh_v = length(mean_tv) / wsum;
            for (int a = 0; a < 3; ++a) {
                align_u[a] /= wsum;
                align_v[a] /= wsum;
            }
        }
        int dom_u = 0, dom_v = 0;
        for (int a = 1; a < 3; ++a) {
            if (align_u[a] > align_u[dom_u]) dom_u = a;
            if (align_v[a] > align_v[dom_v]) dom_v = a;
        }
        const char* names[3] = {"x", "y", "z"};
        rows.push_back(
            {{"part", p.name},
             {"grad_u_axis_alignment",
              {{"x", align_u[0]}, {"y", align_u[1]}, {"z", align_u[2]}}},
             {"grad_v_axis_alignment",
              {{"x", align_v[0]}, {"y", align_v[1]}, {"z", align_v[2]}}},
             {"dominant_grad_u_axis", names[dom_u]},
             {"dominant_grad_v_axis", names[dom_v]},
             {"grad_u_coherence", coh_u},
             {"grad_v_coherence", coh_v},
             {"mean_grad_u_dir",
              coh_u > 1e-6 ? vec_json(normalize(mean_tu)) : json(nullptr)},
             {"mean_grad_v_dir",
              coh_v > 1e-6 ? vec_json(normalize(mean_tv)) : json(nullptr)}});
    }
    return ok({{"parts", rows},
               {"skipped_no_uv", skipped_json(skipped)},
               {"formula",
                "area-weighted mean |cos| between grad(u)/grad(v) and "
                "each world axis; coherence is |mean unit gradient| "
                "(1 = one direction everywhere, 0 = wraps/cancels). "
                "Stripe phase varies along grad of the phase axis: "
                "for stripes wrapping a leg, grad(u) should align "
                "with the leg axis"},
               {"fix_ops", {"uv_direction_align", "uv_wrap_axis"}}},
              "texture direction measured per part");
}

UvFlowResult uv_seam_visibility_op(Scene& s, const json& op) {
    std::vector<UvPart> parts;
    std::vector<std::string> skipped;
    std::string err;
    LoadOpts opts;
    opts.honour_target = false;
    if (!load_or_err(s, op, "uv_seam_visibility", parts, skipped, err, opts))
        return fail(err);
    if (!need_two(parts, "uv_seam_visibility", "no seam to score", err))
        return fail(err);
    Sampler sampler;
    if (!resolve_sampler(s, op, parts, sampler, err))
        return fail("uv_seam_visibility: " + err);
    double radius = seam_radius(op, parts);
    if (radius <= 0) return fail("uv_seam_visibility: radius must be > 0");
    double threshold = num(op, "threshold", 0.25);
    auto pairs = seam_pairs(parts, radius, boolean(op, "include_buried", false));
    ContrastStats cs = contrast_stats(parts, pairs, sampler, threshold);
    // Rank part pairs by mean contrast, worst first.
    std::vector<VertUv> vuv;
    for (const UvPart& p : parts) vuv.push_back(vertex_uvs(p));
    struct Agg { int n = 0; double sum = 0, mx = 0; };
    std::map<std::pair<std::string, std::string>, Agg> by_pair;
    for (const SeamPair& sp : pairs) {
        double d = colour_distance(sampler.sample(vuv[sp.pa].uv[sp.va]),
                                   sampler.sample(vuv[sp.pb].uv[sp.vb]));
        auto key = std::minmax(parts[sp.pa].name, parts[sp.pb].name);
        Agg& g = by_pair[{key.first, key.second}];
        ++g.n;
        g.sum += d;
        g.mx = std::max(g.mx, d);
    }
    std::vector<std::pair<double, json>> ranked;
    for (const auto& kv : by_pair)
        ranked.push_back({kv.second.sum / kv.second.n,
                          {{"parts", {kv.first.first, kv.first.second}},
                           {"seam_pairs", kv.second.n},
                           {"mean_contrast", kv.second.sum / kv.second.n},
                           {"max_contrast", kv.second.mx}}});
    std::sort(ranked.begin(), ranked.end(),
              [](const auto& a, const auto& b) { return a.first > b.first; });
    json rows = json::array();
    for (auto& r : ranked) rows.push_back(r.second);
    return ok({{"texture", sampler.name},
               {"seam_pairs", cs.pairs},
               {"mean_contrast", cs.mean},
               {"max_contrast", cs.max},
               {"visible_pairs", cs.visible},
               {"threshold", threshold},
               {"by_part_pair", rows},
               {"skipped_no_uv", skipped_json(skipped)},
               {"formula",
                "RMS channel difference between the texture colours "
                "sampled at the two sides of each seam pair (renderer "
                "bilinear repeat-wrap convention)"},
               {"fix_ops", {"uv_seam_hide", "uv_stitch_field",
                            "uv_phase_align"}}},
              "seam visibility scored under the texture");
}

UvFlowResult pattern_flow_check_op(Scene& s, const json& op) {
    std::vector<UvPart> parts;
    std::vector<std::string> skipped;
    std::string err;
    LoadOpts opts;
    opts.honour_target = false;
    if (!load_or_err(s, op, "pattern_flow_check", parts, skipped, err, opts))
        return fail(err);
    double repeats = num(op, "repeats", 8);
    if (repeats <= 0) return fail("pattern_flow_check: repeats must be > 0");
    std::string axis = str(op, "axis", "u");
    if (axis != "u" && axis != "v")
        return fail("pattern_flow_check: axis must be 'u' or 'v'");
    if (!need_two(parts, "pattern_flow_check", "no seam to check", err))
        return fail(err);
    double tol = num(op, "tolerance", 0.125);
    double radius = seam_radius(op, parts);
    if (radius <= 0) return fail("pattern_flow_check: radius must be > 0");
    auto pairs = seam_pairs(parts, radius, boolean(op, "include_buried", false));
    if (!need_pairs(pairs, "pattern_flow_check", radius, err)) return fail(err);
    FlowStats st = flow_stats(parts, pairs, repeats, axis, tol);
    json d = flow_json(st);
    d["repeats"] = repeats;
    d["axis"] = axis;
    d["tolerance_cycles"] = tol;
    d["break_fraction"] =
        st.pairs ? static_cast<double>(st.phase_breaks) / st.pairs : 0;
    d["verdict"] = st.phase_breaks == 0 ? "continuous" : "broken";
    d["skipped_no_uv"] = skipped_json(skipped);
    d["formula"] =
        "phase = fract(coord*repeats) per seam side; delta is the "
        "circular distance in cycles (0.5 = exactly out of phase); "
        "a pair breaks when delta exceeds tolerance";
    d["fix_ops"] = {"uv_phase_align", "uv_stitch_field", "uv_repair_pass"};
    return ok(d, "stripe phase continuity measured");
}

UvFlowResult texture_probe_op(Scene& s, const json& op) {
    std::vector<UvPart> parts;
    std::vector<std::string> skipped;
    std::string err;
    LoadOpts opts;
    // UV-list probing needs no geometry; surface probing does.
    bool uv_mode = op.contains("uvs") && op["uvs"].is_array();
    if (!uv_mode) {
        if (!load_or_err(s, op, "texture_probe", parts, skipped, err, opts))
            return fail(err);
    } else {
        // Still load for texture resolution by material when possible.
        std::string lerr;
        LoadOpts lo;
        load_parts(s, op, parts, skipped, lerr, lo);
    }
    Sampler sampler;
    if (!resolve_sampler(s, op, parts, sampler, err))
        return fail("texture_probe: " + err);
    json probes = json::array();
    if (uv_mode) {
        if (op["uvs"].empty() || op["uvs"].size() > 1000)
            return fail("texture_probe: uvs must hold 1..1000 [u,v] pairs");
        for (const auto& e : op["uvs"]) {
            if (!e.is_array() || e.size() < 2 || !e[0].is_number() ||
                !e[1].is_number())
                return fail("texture_probe: each uvs entry must be [u,v] numbers");
            Vec2 uv{e[0].get<float>(), e[1].get<float>()};
            Vec3 c = sampler.sample(uv);
            probes.push_back({{"uv", uv_json(uv)},
                              {"colour", vec_json(c)},
                              {"luminance", 0.2126 * c.x + 0.7152 * c.y +
                                                0.0722 * c.z}});
        }
        return ok({{"texture", sampler.name}, {"probes", probes}},
                  "texture sampled at the given UVs");
    }
    if (!op.contains("points") || !op["points"].is_array() ||
        op["points"].empty() || op["points"].size() > 1000)
        return fail("texture_probe: pass uvs:[[u,v]...] or "
                    "points:[[x,y,z]...] (1..1000)");
    for (const auto& e : op["points"]) {
        if (!e.is_array() || e.size() < 3)
            return fail("texture_probe: each points entry must be [x,y,z]");
        Vec3 q{e[0].get<float>(), e[1].get<float>(), e[2].get<float>()};
        // Closest triangle across parts, barycentric UV there.
        double best = 1e30;
        int best_part = -1;
        size_t best_tri = 0;
        double best_bary[3] = {1, 0, 0};
        for (int pi = 0; pi < static_cast<int>(parts.size()); ++pi) {
            const UvPart& p = parts[static_cast<size_t>(pi)];
            for (size_t t = 0; t < p.tris.size(); ++t) {
                Vec3 a = p.wp[p.tris[t][0]], b = p.wp[p.tris[t][1]],
                     c = p.wp[p.tris[t][2]];
                Vec3 ab = b - a, ac = c - a, aq = q - a;
                double d1 = dot(ab, aq), d2 = dot(ac, aq);
                double bary[3];
                Vec3 closest;
                if (d1 <= 0 && d2 <= 0) {
                    bary[0] = 1; bary[1] = bary[2] = 0; closest = a;
                } else {
                    Vec3 bq = q - b;
                    double d3 = dot(ab, bq), d4 = dot(ac, bq);
                    if (d3 >= 0 && d4 <= d3) {
                        bary[0] = 0; bary[1] = 1; bary[2] = 0; closest = b;
                    } else {
                        double vc = d1 * d4 - d3 * d2;
                        if (vc <= 0 && d1 >= 0 && d3 <= 0) {
                            double v = d1 / (d1 - d3);
                            bary[0] = 1 - v; bary[1] = v; bary[2] = 0;
                            closest = a + ab * static_cast<float>(v);
                        } else {
                            Vec3 cq = q - c;
                            double d5 = dot(ab, cq), d6 = dot(ac, cq);
                            if (d6 >= 0 && d5 <= d6) {
                                bary[0] = 0; bary[1] = 0; bary[2] = 1;
                                closest = c;
                            } else {
                                double vb = d5 * d2 - d1 * d6;
                                if (vb <= 0 && d2 >= 0 && d6 <= 0) {
                                    double w = d2 / (d2 - d6);
                                    bary[0] = 1 - w; bary[1] = 0; bary[2] = w;
                                    closest = a + ac * static_cast<float>(w);
                                } else {
                                    double va = d3 * d6 - d5 * d4;
                                    if (va <= 0 && (d4 - d3) >= 0 &&
                                        (d5 - d6) >= 0) {
                                        double w = (d4 - d3) /
                                                   ((d4 - d3) + (d5 - d6));
                                        bary[0] = 0; bary[1] = 1 - w;
                                        bary[2] = w;
                                        closest = b + (c - b) *
                                                          static_cast<float>(w);
                                    } else {
                                        double denom = 1.0 / (va + vb + vc);
                                        double v = vb * denom, w = vc * denom;
                                        bary[0] = 1 - v - w; bary[1] = v;
                                        bary[2] = w;
                                        closest = a + ab * static_cast<float>(v) +
                                                  ac * static_cast<float>(w);
                                    }
                                }
                            }
                        }
                    }
                }
                double dist = length(q - closest);
                if (dist < best) {
                    best = dist;
                    best_part = pi;
                    best_tri = t;
                    best_bary[0] = bary[0];
                    best_bary[1] = bary[1];
                    best_bary[2] = bary[2];
                }
            }
        }
        const UvPart& p = parts[static_cast<size_t>(best_part)];
        Vec2 uv{0, 0};
        for (int c = 0; c < 3; ++c) {
            uv.x += static_cast<float>(best_bary[c]) * p.tuv[best_tri][c].x;
            uv.y += static_cast<float>(best_bary[c]) * p.tuv[best_tri][c].y;
        }
        Vec3 col = sampler.sample(uv);
        probes.push_back({{"point", vec_json(q)},
                          {"part", p.name},
                          {"face", p.tri_face[best_tri]},
                          {"distance_to_surface", best},
                          {"uv", uv_json(uv)},
                          {"colour", vec_json(col)},
                          {"luminance", 0.2126 * col.x + 0.7152 * col.y +
                                            0.0722 * col.z}});
    }
    return ok({{"texture", sampler.name},
               {"probes", probes},
               {"skipped_no_uv", skipped_json(skipped)}},
              "texture sampled at surface points");
}

UvFlowResult texture_surface_report_op(Scene& s, const json& op) {
    std::vector<UvPart> parts;
    std::vector<std::string> skipped;
    std::string err;
    LoadOpts opts;
    if (!load_or_err(s, op, "texture_surface_report", parts, skipped, err,
                     opts))
        return fail(err);
    Sampler sampler;
    if (!resolve_sampler(s, op, parts, sampler, err))
        return fail("texture_surface_report: " + err);
    double dark_below = num(op, "dark_below", 0.25);
    json rows = json::array();
    for (const UvPart& p : parts) {
        double wsum = 0, dark = 0, lum_sum = 0, lum2 = 0;
        Vec3 mean{0, 0, 0};
        for (size_t t = 0; t < p.tris.size(); ++t) {
            TriJac j = tri_jacobian(p, t);
            Vec2 uv{(p.tuv[t][0].x + p.tuv[t][1].x + p.tuv[t][2].x) / 3,
                    (p.tuv[t][0].y + p.tuv[t][1].y + p.tuv[t][2].y) / 3};
            Vec3 c = sampler.sample(uv);
            double lum = 0.2126 * c.x + 0.7152 * c.y + 0.0722 * c.z;
            double w = j.world_area;
            wsum += w;
            mean += c * static_cast<float>(w);
            lum_sum += lum * w;
            lum2 += lum * lum * w;
            if (lum < dark_below) dark += w;
        }
        double mean_lum = wsum > 0 ? lum_sum / wsum : 0;
        double var = wsum > 0 ? std::max(0.0, lum2 / wsum - mean_lum * mean_lum)
                              : 0;
        rows.push_back({{"part", p.name},
                        {"mean_colour",
                         wsum > 0 ? vec_json(mean / static_cast<float>(wsum))
                                  : json(nullptr)},
                        {"mean_luminance", mean_lum},
                        {"luminance_std", std::sqrt(var)},
                        {"dark_area_fraction", wsum > 0 ? dark / wsum : 0},
                        {"world_area", wsum}});
    }
    return ok({{"texture", sampler.name},
               {"dark_below", dark_below},
               {"parts", rows},
               {"skipped_no_uv", skipped_json(skipped)},
               {"formula",
                "texture sampled at each triangle centroid UV, "
                "area-weighted; dark fraction is surface area whose "
                "sampled luminance is below dark_below"}},
              "sampled surface colour measured per part");
}

UvFlowResult uv_atlas_report_op(Scene& s, const json& op) {
    std::vector<UvPart> parts;
    std::vector<std::string> skipped;
    std::string err;
    LoadOpts opts;
    opts.honour_target = false;
    if (!load_or_err(s, op, "uv_atlas_report", parts, skipped, err, opts))
        return fail(err);
    int grid = static_cast<int>(num(op, "grid", 64));
    if (grid < 8 || grid > 512)
        return fail("uv_atlas_report: grid must be 8..512");
    json rows = json::array();
    std::vector<std::vector<char>> owner(
        static_cast<size_t>(grid),
        std::vector<char>(static_cast<size_t>(grid), 0));
    std::vector<std::vector<char>> multi(
        static_cast<size_t>(grid),
        std::vector<char>(static_cast<size_t>(grid), 0));
    double total_uv_area = 0;
    for (int pi = 0; pi < static_cast<int>(parts.size()); ++pi) {
        const UvPart& p = parts[static_cast<size_t>(pi)];
        double lo[2] = {1e30, 1e30}, hi[2] = {-1e30, -1e30};
        double area = 0;
        for (size_t t = 0; t < p.tris.size(); ++t) {
            TriJac j = tri_jacobian(p, t);
            area += std::abs(j.uv_area);
            for (int c = 0; c < 3; ++c) {
                lo[0] = std::min(lo[0], static_cast<double>(p.tuv[t][c].x));
                lo[1] = std::min(lo[1], static_cast<double>(p.tuv[t][c].y));
                hi[0] = std::max(hi[0], static_cast<double>(p.tuv[t][c].x));
                hi[1] = std::max(hi[1], static_cast<double>(p.tuv[t][c].y));
            }
            // Rasterise the UV triangle into the ownership grid.
            double tlo[2] = {1e30, 1e30}, thi[2] = {-1e30, -1e30};
            for (int c = 0; c < 3; ++c) {
                tlo[0] = std::min(tlo[0], static_cast<double>(p.tuv[t][c].x));
                tlo[1] = std::min(tlo[1], static_cast<double>(p.tuv[t][c].y));
                thi[0] = std::max(thi[0], static_cast<double>(p.tuv[t][c].x));
                thi[1] = std::max(thi[1], static_cast<double>(p.tuv[t][c].y));
            }
            int gx0 = std::max(0, static_cast<int>(std::floor(tlo[0] * grid)));
            int gx1 = std::min(grid - 1,
                               static_cast<int>(std::floor(thi[0] * grid)));
            int gy0 = std::max(0, static_cast<int>(std::floor(tlo[1] * grid)));
            int gy1 = std::min(grid - 1,
                               static_cast<int>(std::floor(thi[1] * grid)));
            Vec2 a = p.tuv[t][0], b = p.tuv[t][1], c2 = p.tuv[t][2];
            double denom = (b.y - c2.y) * (a.x - c2.x) +
                           (c2.x - b.x) * (a.y - c2.y);
            if (std::abs(denom) < 1e-14) continue;
            for (int gy = gy0; gy <= gy1; ++gy)
                for (int gx = gx0; gx <= gx1; ++gx) {
                    double px = (gx + 0.5) / grid, py = (gy + 0.5) / grid;
                    double w0 = ((b.y - c2.y) * (px - c2.x) +
                                 (c2.x - b.x) * (py - c2.y)) / denom;
                    double w1 = ((c2.y - a.y) * (px - c2.x) +
                                 (a.x - c2.x) * (py - c2.y)) / denom;
                    double w2 = 1 - w0 - w1;
                    if (w0 < 0 || w1 < 0 || w2 < 0) continue;
                    char& own = owner[static_cast<size_t>(gy)]
                                     [static_cast<size_t>(gx)];
                    if (own != 0 && own != static_cast<char>(pi + 1))
                        multi[static_cast<size_t>(gy)]
                             [static_cast<size_t>(gx)] = 1;
                    own = static_cast<char>(pi + 1);
                }
        }
        total_uv_area += area;
        rows.push_back({{"part", p.name},
                        {"uv_bounds", {{"min", {lo[0], lo[1]}},
                                       {"max", {hi[0], hi[1]}}}},
                        {"uv_area", area},
                        {"outside_unit_square",
                         lo[0] < 0 || lo[1] < 0 || hi[0] > 1 || hi[1] > 1}});
    }
    long covered = 0, overlapped = 0;
    for (int y = 0; y < grid; ++y)
        for (int x = 0; x < grid; ++x) {
            if (owner[static_cast<size_t>(y)][static_cast<size_t>(x)])
                ++covered;
            if (multi[static_cast<size_t>(y)][static_cast<size_t>(x)])
                ++overlapped;
        }
    double cells = static_cast<double>(grid) * grid;
    return ok({{"grid", grid},
               {"parts", rows},
               {"coverage_fraction", covered / cells},
               {"overlap_fraction", overlapped / cells},
               {"total_uv_area", total_uv_area},
               {"skipped_no_uv", skipped_json(skipped)},
               {"formula",
                "UV triangles rasterised into a grid over [0,1]^2; "
                "coverage is claimed cells, overlap cells claimed by "
                "2+ parts (shared texels = parts painting each other)"},
               {"fix_ops", {"uv_atlas_pack"}}},
              "cross-part atlas occupancy measured");
}

UvFlowResult uv_worst_triangles_op(Scene& s, const json& op) {
    std::vector<UvPart> parts;
    std::vector<std::string> skipped;
    std::string err;
    LoadOpts opts;
    if (!load_or_err(s, op, "uv_worst_triangles", parts, skipped, err, opts))
        return fail(err);
    int limit = static_cast<int>(num(op, "limit", 20));
    if (limit < 1 || limit > 500)
        return fail("uv_worst_triangles: limit must be 1..500");
    struct Row { double score; json j; };
    std::vector<Row> rows;
    int flipped = 0, degenerate = 0;
    double aniso_sum = 0, area_sum = 0;
    for (const UvPart& p : parts) {
        DensityStats pd = density_stats(p, 1.0);
        double mean_ratio = pd.world_area > 0
                                ? pd.uv_area / pd.world_area
                                : 0;
        for (size_t t = 0; t < p.tris.size(); ++t) {
            TriJac j = tri_jacobian(p, t);
            if (j.uv_area < 0) ++flipped;
            if (j.degenerate) ++degenerate;
            aniso_sum += j.anisotropy * j.world_area;
            area_sum += j.world_area;
            double log_stretch =
                (mean_ratio > 0 && j.density_ratio > 0)
                    ? std::abs(std::log(j.density_ratio / mean_ratio))
                    : 0;
            double score = std::log(j.anisotropy) + log_stretch +
                           (j.uv_area < 0 ? 2.0 : 0.0) +
                           (j.degenerate ? 4.0 : 0.0);
            Vec3 centroid{0, 0, 0};
            for (int c = 0; c < 3; ++c) centroid += p.wp[p.tris[t][c]];
            centroid = centroid / 3.0f;
            rows.push_back(
                {score,
                 {{"part", p.name},
                  {"face", p.tri_face[t]},
                  {"centroid", vec_json(centroid)},
                  {"anisotropy", j.anisotropy},
                  {"log_area_stretch", log_stretch},
                  {"flipped", j.uv_area < 0},
                  {"degenerate_uv", j.degenerate},
                  {"world_area", j.world_area}}});
        }
    }
    std::sort(rows.begin(), rows.end(),
              [](const Row& a, const Row& b) { return a.score > b.score; });
    json worst = json::array();
    for (int i = 0; i < limit && i < static_cast<int>(rows.size()); ++i)
        worst.push_back(rows[static_cast<size_t>(i)].j);
    return ok({{"triangles", static_cast<int>(rows.size())},
               {"flipped", flipped},
               {"degenerate_uv", degenerate},
               {"mean_anisotropy", area_sum > 0 ? aniso_sum / area_sum : 0},
               {"worst", worst},
               {"skipped_no_uv", skipped_json(skipped)},
               {"formula",
                "score = log(anisotropy) + |log(density ratio / part "
                "mean)| + 2 if flipped + 4 if degenerate; anisotropy "
                "is sigma_max/sigma_min of the UV Jacobian"}},
              "worst UV triangles ranked");
}

UvFlowResult uv_mirror_check_op(Scene& s, const json& op) {
    std::vector<UvPart> parts;
    std::vector<std::string> skipped;
    std::string err;
    LoadOpts opts;
    opts.honour_target = false;
    if (!load_or_err(s, op, "uv_mirror_check", parts, skipped, err, opts))
        return fail(err);
    int axis = axis_of(str(op, "axis", "z"));
    if (axis < 0) return fail("uv_mirror_check: axis must be x, y or z");
    double plane = num(op, "plane", 0);
    double tol = num(op, "tolerance", diagonal_of(parts) * 0.02);
    if (tol <= 0) return fail("uv_mirror_check: tolerance must be > 0");
    // All vertices with mean UV, hashed for mirrored lookup.
    struct V { Vec3 p; Vec2 uv; std::string part; };
    std::vector<V> verts;
    for (const UvPart& p : parts) {
        VertUv vuv = vertex_uvs(p);
        for (size_t i = 0; i < p.wp.size(); ++i)
            if (vuv.seen[i]) verts.push_back({p.wp[i], vuv.uv[i], p.name});
    }
    double cell = tol;
    std::unordered_map<long long, std::vector<int>> grid;
    auto key = [](int x, int y, int z) {
        return (static_cast<long long>(x + 8192) << 42) |
               (static_cast<long long>(y + 8192) << 21) |
               static_cast<long long>(z + 8192);
    };
    for (int i = 0; i < static_cast<int>(verts.size()); ++i) {
        Vec3 q = verts[static_cast<size_t>(i)].p;
        grid[key(static_cast<int>(std::floor(q.x / cell)),
                 static_cast<int>(std::floor(q.y / cell)),
                 static_cast<int>(std::floor(q.z / cell)))]
            .push_back(i);
    }
    int matched = 0, unmatched = 0;
    double delta_sum = 0, delta_max = 0, mirror_u_sum = 0;
    for (const V& v : verts) {
        Vec3 q = v.p;
        double c = comp(q, axis);
        if (axis == 0) q.x = static_cast<float>(2 * plane - c);
        else if (axis == 1) q.y = static_cast<float>(2 * plane - c);
        else q.z = static_cast<float>(2 * plane - c);
        int cx = static_cast<int>(std::floor(q.x / cell));
        int cy = static_cast<int>(std::floor(q.y / cell));
        int cz = static_cast<int>(std::floor(q.z / cell));
        int best = -1;
        double best_d = tol;
        for (int x = cx - 1; x <= cx + 1; ++x)
            for (int y = cy - 1; y <= cy + 1; ++y)
                for (int z = cz - 1; z <= cz + 1; ++z) {
                    auto it = grid.find(key(x, y, z));
                    if (it == grid.end()) continue;
                    for (int idx : it->second) {
                        double d = length(verts[static_cast<size_t>(idx)].p - q);
                        if (d <= best_d) {
                            best_d = d;
                            best = idx;
                        }
                    }
                }
        if (best < 0) {
            ++unmatched;
            continue;
        }
        ++matched;
        Vec2 other = verts[static_cast<size_t>(best)].uv;
        double du = wrap_delta(other.x - v.uv.x);
        double dv = wrap_delta(other.y - v.uv.y);
        double delta = std::sqrt(du * du + dv * dv);
        delta_sum += delta;
        delta_max = std::max(delta_max, delta);
        // Mirrored-U convention: u' = 1-u across the plane.
        mirror_u_sum += std::abs(wrap_delta(other.x - (1.0 - v.uv.x)));
    }
    const char* names[3] = {"x", "y", "z"};
    return ok({{"axis", names[axis]},
               {"plane", plane},
               {"vertices", static_cast<int>(verts.size())},
               {"matched", matched},
               {"unmatched", unmatched},
               {"mean_uv_delta", matched ? delta_sum / matched : 0},
               {"max_uv_delta", delta_max},
               {"mean_mirrored_u_delta",
                matched ? mirror_u_sum / matched : 0},
               {"skipped_no_uv", skipped_json(skipped)},
               {"formula",
                "each vertex mirrored across the plane, nearest "
                "counterpart within tolerance; delta is the wrapped "
                "UV difference (0 = UV field symmetric as-is), "
                "mirrored_u_delta tests the u'=1-u convention"}},
              "UV mirror symmetry measured");
}

UvFlowResult uv_island_report_op(Scene& s, const json& op) {
    std::vector<UvPart> parts;
    std::vector<std::string> skipped;
    std::string err;
    LoadOpts opts;
    if (!load_or_err(s, op, "uv_island_report", parts, skipped, err, opts))
        return fail(err);
    json rows = json::array();
    int total_islands = 0;
    for (const UvPart& p : parts) {
        // Islands: triangles joined across edges whose shared
        // vertices carry identical corner UVs on both sides.
        int nt = static_cast<int>(p.tris.size());
        std::vector<int> parent(static_cast<size_t>(nt));
        for (int i = 0; i < nt; ++i) parent[static_cast<size_t>(i)] = i;
        std::function<int(int)> find = [&](int x) {
            int r = x;
            while (parent[static_cast<size_t>(r)] != r)
                r = parent[static_cast<size_t>(r)];
            while (parent[static_cast<size_t>(x)] != r) {
                int nxt = parent[static_cast<size_t>(x)];
                parent[static_cast<size_t>(x)] = r;
                x = nxt;
            }
            return r;
        };
        // edge -> (tri, corner_of_a, corner_of_b)
        std::map<std::pair<uint32_t, uint32_t>,
                 std::vector<std::array<int, 3>>>
            edge_tris;
        for (int t = 0; t < nt; ++t)
            for (int c = 0; c < 3; ++c) {
                uint32_t a = p.tris[static_cast<size_t>(t)][c];
                uint32_t b = p.tris[static_cast<size_t>(t)][(c + 1) % 3];
                auto k = std::minmax(a, b);
                int ca = (a == k.first) ? c : (c + 1) % 3;
                int cb = (a == k.first) ? (c + 1) % 3 : c;
                edge_tris[{k.first, k.second}].push_back({t, ca, cb});
            }
        int seam_edges = 0;
        for (const auto& kv : edge_tris) {
            if (kv.second.size() != 2) continue;
            const auto& e0 = kv.second[0];
            const auto& e1 = kv.second[1];
            Vec2 a0 = p.tuv[static_cast<size_t>(e0[0])][e0[1]];
            Vec2 b0 = p.tuv[static_cast<size_t>(e0[0])][e0[2]];
            Vec2 a1 = p.tuv[static_cast<size_t>(e1[0])][e1[1]];
            Vec2 b1 = p.tuv[static_cast<size_t>(e1[0])][e1[2]];
            auto same = [](Vec2 x, Vec2 y) {
                return std::abs(x.x - y.x) < 1e-6 &&
                       std::abs(x.y - y.y) < 1e-6;
            };
            if (same(a0, a1) && same(b0, b1)) {
                int r0 = find(e0[0]), r1 = find(e1[0]);
                if (r0 != r1) parent[static_cast<size_t>(r0)] = r1;
            } else {
                ++seam_edges;
            }
        }
        std::map<int, int> island_tris;
        std::map<int, double> island_area;
        for (int t = 0; t < nt; ++t) {
            int r = find(t);
            ++island_tris[r];
            island_area[r] +=
                std::abs(tri_jacobian(p, static_cast<size_t>(t)).uv_area);
        }
        std::vector<std::pair<int, double>> islands;
        for (const auto& kv : island_tris)
            islands.push_back({kv.second, island_area[kv.first]});
        std::sort(islands.begin(), islands.end(),
                  [](const auto& a, const auto& b) { return a.first > b.first; });
        json island_rows = json::array();
        for (size_t i = 0; i < islands.size() && i < 20; ++i)
            island_rows.push_back({{"triangles", islands[i].first},
                                   {"uv_area", islands[i].second}});
        total_islands += static_cast<int>(islands.size());
        rows.push_back({{"part", p.name},
                        {"islands", static_cast<int>(islands.size())},
                        {"seam_edges", seam_edges},
                        {"largest", island_rows}});
    }
    return ok({{"total_islands", total_islands},
               {"parts", rows},
               {"skipped_no_uv", skipped_json(skipped)},
               {"formula",
                "triangles joined across edges where both sides assign "
                "identical UVs to the shared vertices; every other "
                "shared edge is a UV seam edge"}},
              "UV islands counted per part");
}

UvFlowResult uv_texel_footprint_op(Scene& s, const json& op) {
    std::vector<UvPart> parts;
    std::vector<std::string> skipped;
    std::string err;
    LoadOpts opts;
    if (!load_or_err(s, op, "uv_texel_footprint", parts, skipped, err, opts))
        return fail(err);
    double tex_size = num(op, "texture_size", 1024);
    if (tex_size <= 0)
        return fail("uv_texel_footprint: texture_size must be > 0");
    json rows = json::array();
    for (const UvPart& p : parts) {
        double wsum = 0, fu = 0, fv = 0, fu_max = 0, fv_max = 0;
        double aniso_sum = 0;
        for (size_t t = 0; t < p.tris.size(); ++t) {
            TriJac j = tri_jacobian(p, t);
            if (j.degenerate) continue;
            double w = j.world_area;
            double du = length(j.tu) > 1e-12
                            ? 1.0 / (tex_size * length(j.tu))
                            : 0;
            double dv = length(j.tv) > 1e-12
                            ? 1.0 / (tex_size * length(j.tv))
                            : 0;
            fu += du * w;
            fv += dv * w;
            fu_max = std::max(fu_max, du);
            fv_max = std::max(fv_max, dv);
            aniso_sum += j.anisotropy * w;
            wsum += w;
        }
        rows.push_back({{"part", p.name},
                        {"texel_world_size_u", wsum > 0 ? fu / wsum : 0},
                        {"texel_world_size_v", wsum > 0 ? fv / wsum : 0},
                        {"max_texel_world_size_u", fu_max},
                        {"max_texel_world_size_v", fv_max},
                        {"mean_anisotropy",
                         wsum > 0 ? aniso_sum / wsum : 0}});
    }
    return ok({{"texture_size", tex_size},
               {"parts", rows},
               {"skipped_no_uv", skipped_json(skipped)},
               {"formula",
                "world distance covered by one texel along grad(u) / "
                "grad(v): 1/(texture_size*|grad|), area-weighted; "
                "u/v mismatch is directional blur the agent can see "
                "as a number"}},
              "texel footprint measured per part");
}

UvFlowResult uv_seam_gate_op(Scene& s, const json& op) {
    std::vector<UvPart> parts;
    std::vector<std::string> skipped;
    std::string err;
    LoadOpts opts;
    opts.honour_target = false;
    if (!load_or_err(s, op, "uv_seam_gate", parts, skipped, err, opts))
        return fail(err);
    if (!need_two(parts, "uv_seam_gate", "no seam to gate", err))
        return fail(err);
    double repeats = num(op, "repeats", 8);
    double radius = seam_radius(op, parts);
    if (radius <= 0) return fail("uv_seam_gate: radius must be > 0");
    auto pairs = seam_pairs(parts, radius, boolean(op, "include_buried", false));
    FlowStats st = flow_stats(parts, pairs, repeats, str(op, "axis", "u"),
                              num(op, "phase_tolerance", 0.125));
    double max_offset = num(op, "max_mean_offset", 0.05);
    double max_phase = num(op, "max_mean_phase", 0.125);
    double max_density_spread = num(op, "max_density_spread", 2.0);
    double tex_size = num(op, "texture_size", 1024);
    std::vector<double> densities;
    for (const UvPart& p : parts)
        densities.push_back(density_stats(p, tex_size).mean);
    double dmin = *std::min_element(densities.begin(), densities.end());
    double dmax = *std::max_element(densities.begin(), densities.end());
    double spread = dmin > 0 ? dmax / dmin : 0;
    json findings = json::array();
    auto finding = [&](bool bad, const char* code, double value,
                       double limit, const char* fix) {
        findings.push_back({{"code", code},
                            {"ok", !bad},
                            {"value", value},
                            {"limit", limit},
                            {"fix_op", fix}});
    };
    finding(st.pairs == 0, "seam_pairs_present", st.pairs, 1,
            "uv_flow_report");
    finding(st.mean_offset > max_offset, "mean_uv_offset", st.mean_offset,
            max_offset, "uv_stitch_field");
    finding(st.mean_phase > max_phase, "mean_phase_delta", st.mean_phase,
            max_phase, "uv_phase_align");
    finding(spread > max_density_spread, "density_spread", spread,
            max_density_spread, "uv_density_equalize");
    bool pass = true;
    for (const auto& f : findings)
        if (!f["ok"].get<bool>()) pass = false;
    json d = flow_json(st);
    d["pass"] = pass;
    d["density_spread"] = spread;
    d["findings"] = findings;
    d["skipped_no_uv"] = skipped_json(skipped);
    return ok(d, pass ? "UV seam gate passed" : "UV seam gate failed");
}

// ------------------------------------------------------------------
// Mutating ops: bounded, deterministic, before/after measured
// ------------------------------------------------------------------
namespace {

void ensure_tuv(UvPart& p) {
    if (p.tuv.size() != p.tris.size())
        p.tuv.assign(p.tris.size(), {Vec2{0, 0}, Vec2{0, 0}, Vec2{0, 0}});
}

// Load for mutation without letting `protect` silently drop parts
// from the measurement; each op decides what protect means and
// names it in the result.
bool load_mutation(Scene& s, const json& op, const char* name,
                   std::vector<UvPart>& parts,
                   std::vector<std::string>& skipped, std::string& err,
                   bool honour_target, bool require_uv) {
    json clean = op;
    clean.erase("protect");
    LoadOpts opts;
    opts.honour_target = honour_target;
    opts.require_uv = require_uv;
    opts.for_mutation = true;
    return load_or_err(s, clean, name, parts, skipped, err, opts);
}

Vec2 uv_centroid(const UvPart& p) {
    double u = 0, v = 0;
    size_t n = 0;
    for (const auto& t : p.tuv)
        for (int c = 0; c < 3; ++c) {
            u += t[c].x;
            v += t[c].y;
            ++n;
        }
    if (!n) return {0.5f, 0.5f};
    return {static_cast<float>(u / n), static_cast<float>(v / n)};
}

void offset_part(UvPart& p, double du, double dv) {
    ensure_tuv(p);
    for (auto& t : p.tuv)
        for (int c = 0; c < 3; ++c) {
            t[c].x = static_cast<float>(t[c].x + du);
            t[c].y = static_cast<float>(t[c].y + dv);
        }
    p.dirty = true;
}

double density_spread(const std::vector<UvPart>& parts, double tex_size) {
    double lo = 1e30, hi = 0;
    for (const UvPart& p : parts) {
        double d = density_stats(p, tex_size).mean;
        if (d > 0) {
            lo = std::min(lo, d);
            hi = std::max(hi, d);
        }
    }
    return (hi > 0 && lo < 1e29) ? hi / lo : 0;
}

int anchor_index(const std::vector<UvPart>& parts, const json& op,
                 std::string& err, const char* name) {
    std::string want = str(op, "anchor");
    if (!want.empty()) {
        for (int i = 0; i < static_cast<int>(parts.size()); ++i)
            if (parts[static_cast<size_t>(i)].name == want) return i;
        err = std::string(name) + ": anchor '" + want +
              "' is not a part with UVs";
        return -1;
    }
    int best = 0;
    double best_area = -1;
    for (int i = 0; i < static_cast<int>(parts.size()); ++i) {
        double a = density_stats(parts[static_cast<size_t>(i)], 1.0).world_area;
        if (a > best_area) {
            best_area = a;
            best = i;
        }
    }
    return best;
}

}  // namespace

UvFlowResult uv_unify_field_op(Scene& s, const json& op) {
    std::vector<UvPart> parts;
    std::vector<std::string> skipped;
    std::string err;
    if (!load_mutation(s, op, "uv_unify_field", parts, skipped, err, true,
                       false))
        return fail(err);
    int axis = axis_of(str(op, "axis", "z"));
    if (axis < 0)
        return fail("uv_unify_field: axis must be x, y or z (the field "
                    "plane normal)");
    int ua = (axis + 1) % 3, va = (axis + 2) % 3;
    // Centre and extent over all parts (protected included in the
    // field definition, excluded from writing).
    double lo[3] = {1e30, 1e30, 1e30}, hi[3] = {-1e30, -1e30, -1e30};
    for (const UvPart& p : parts)
        for (const Vec3& q : p.wp)
            for (int a = 0; a < 3; ++a) {
                lo[a] = std::min(lo[a], comp(q, a));
                hi[a] = std::max(hi[a], comp(q, a));
            }
    double extent_u = std::max(1e-9, hi[ua] - lo[ua]);
    double scale = num(op, "scale", 0);
    if (scale == 0) scale = num(op, "repeats", 1) / extent_u;
    if (scale <= 0) return fail("uv_unify_field: scale must be > 0");
    double radius = seam_radius(op, parts);
    auto pairs_before = seam_pairs(parts, radius, false);
    FlowStats before = flow_stats(parts, pairs_before, num(op, "repeats", 8),
                                  str(op, "phase_axis", "u"), 0.125);
    std::set<std::string> protect = name_set(op, "protect");
    json written = json::array(), held = json::array();
    for (UvPart& p : parts) {
        if (protect.count(p.name)) {
            held.push_back(p.name);
            continue;
        }
        ensure_tuv(p);
        for (size_t t = 0; t < p.tris.size(); ++t)
            for (int c = 0; c < 3; ++c) {
                Vec3 q = p.wp[p.tris[t][c]];
                p.tuv[t][c] = {
                    static_cast<float>((comp(q, ua) - (lo[ua] + hi[ua]) / 2) *
                                           scale +
                                       0.5),
                    static_cast<float>((comp(q, va) - (lo[va] + hi[va]) / 2) *
                                           scale +
                                       0.5)};
            }
        p.dirty = true;
        written.push_back(p.name);
    }
    auto pairs_after = seam_pairs(parts, radius, false);
    FlowStats after = flow_stats(parts, pairs_after, num(op, "repeats", 8),
                                 str(op, "phase_axis", "u"), 0.125);
    write_all(s, parts);
    const char* names[3] = {"x", "y", "z"};
    return ok({{"axis", names[axis]},
               {"uv_axes", {names[ua], names[va]}},
               {"scale_uv_per_unit", scale},
               {"parts_written", written},
               {"protected", held},
               {"before", flow_json(before)},
               {"after", flow_json(after)},
               {"formula",
                "uv = (world coord - centre)*scale + 0.5 on the two "
                "axes perpendicular to the field normal: one "
                "continuous field, so seam offset is bounded by "
                "pair distance * scale by construction. Layout is "
                "replaced, not preserved — that is the trade"}},
              "one continuous UV field written over all parts");
}

UvFlowResult uv_stitch_field_op(Scene& s, const json& op) {
    std::vector<UvPart> parts;
    std::vector<std::string> skipped;
    std::string err;
    if (!load_mutation(s, op, "uv_stitch_field", parts, skipped, err, false,
                       true))
        return fail(err);
    if (!need_two(parts, "uv_stitch_field", "nothing to stitch", err))
        return fail(err);
    double radius = seam_radius(op, parts);
    if (radius <= 0) return fail("uv_stitch_field: radius must be > 0");
    auto pairs = seam_pairs(parts, radius, boolean(op, "include_buried", false));
    if (!need_pairs(pairs, "uv_stitch_field", radius, err)) return fail(err);
    int anchor = anchor_index(parts, op, err, "uv_stitch_field");
    if (anchor < 0) return fail(err);
    double repeats = num(op, "repeats", 8);
    FlowStats before = flow_stats(parts, pairs, repeats, "u", 0.125);
    std::vector<VertUv> vuv;
    for (const UvPart& p : parts) vuv.push_back(vertex_uvs(p));
    int np = static_cast<int>(parts.size());
    std::vector<std::array<double, 2>> off(static_cast<size_t>(np), {0, 0});
    std::vector<char> touched(static_cast<size_t>(np), 0);
    touched[static_cast<size_t>(anchor)] = 1;
    // Gauss-Seidel on the pair graph: off_b - off_a should equal
    // -wrap_delta(uv_b - uv_a). Anchor fixed at zero.
    for (int iter = 0; iter < 500; ++iter) {
        double max_change = 0;
        for (int pi = 0; pi < np; ++pi) {
            if (pi == anchor) continue;
            double su = 0, sv = 0;
            int n = 0;
            for (const SeamPair& sp : pairs) {
                if (sp.pa == pi) {
                    Vec2 a = vuv[sp.pa].uv[sp.va], b = vuv[sp.pb].uv[sp.vb];
                    su += off[sp.pb][0] + wrap_delta(b.x - a.x);
                    sv += off[sp.pb][1] + wrap_delta(b.y - a.y);
                    ++n;
                } else if (sp.pb == pi) {
                    Vec2 a = vuv[sp.pa].uv[sp.va], b = vuv[sp.pb].uv[sp.vb];
                    su += off[sp.pa][0] - wrap_delta(b.x - a.x);
                    sv += off[sp.pa][1] - wrap_delta(b.y - a.y);
                    ++n;
                }
            }
            if (!n) continue;
            touched[static_cast<size_t>(pi)] = 1;
            double nu = su / n, nv = sv / n;
            max_change = std::max(
                max_change,
                std::abs(nu - off[static_cast<size_t>(pi)][0]) +
                    std::abs(nv - off[static_cast<size_t>(pi)][1]));
            off[static_cast<size_t>(pi)] = {nu, nv};
        }
        if (max_change < 1e-10) break;
    }
    json rows = json::array(), disconnected = json::array();
    for (int pi = 0; pi < np; ++pi) {
        if (!touched[static_cast<size_t>(pi)]) {
            disconnected.push_back(parts[static_cast<size_t>(pi)].name);
            continue;
        }
        if (pi != anchor)
            offset_part(parts[static_cast<size_t>(pi)],
                        off[static_cast<size_t>(pi)][0],
                        off[static_cast<size_t>(pi)][1]);
        rows.push_back({{"part", parts[static_cast<size_t>(pi)].name},
                        {"offset", {off[static_cast<size_t>(pi)][0],
                                    off[static_cast<size_t>(pi)][1]}}});
    }
    FlowStats after = flow_stats(parts, pairs, repeats, "u", 0.125);
    write_all(s, parts);
    return ok({{"anchor", parts[static_cast<size_t>(anchor)].name},
               {"offsets", rows},
               {"disconnected_parts", disconnected},
               {"skipped_no_uv", skipped_json(skipped)},
               {"before", flow_json(before)},
               {"after", flow_json(after)},
               {"formula",
                "per-part UV offsets least-squares over seam pairs "
                "(Gauss-Seidel on the pair graph, anchor fixed); "
                "layout inside each part is untouched"}},
              "UV field stitched across part seams");
}

UvFlowResult uv_continuity_solve_op(Scene& s, const json& op) {
    std::vector<UvPart> parts;
    std::vector<std::string> skipped;
    std::string err;
    if (!load_mutation(s, op, "uv_continuity_solve", parts, skipped, err,
                       false, true))
        return fail(err);
    if (!need_two(parts, "uv_continuity_solve", "nothing to solve", err))
        return fail(err);
    double radius = seam_radius(op, parts);
    if (radius <= 0) return fail("uv_continuity_solve: radius must be > 0");
    auto pairs = seam_pairs(parts, radius, boolean(op, "include_buried", false));
    if (!need_pairs(pairs, "uv_continuity_solve", radius, err))
        return fail(err);
    int anchor = anchor_index(parts, op, err, "uv_continuity_solve");
    if (anchor < 0) return fail(err);
    double reg = num(op, "regularization", 0.05);
    if (reg < 0) return fail("uv_continuity_solve: regularization must be >= 0");
    int rounds = static_cast<int>(num(op, "rounds", 8));
    if (rounds < 1 || rounds > 100)
        return fail("uv_continuity_solve: rounds must be 1..100");
    double repeats = num(op, "repeats", 8);
    FlowStats before = flow_stats(parts, pairs, repeats, "u", 0.125);
    std::vector<VertUv> vuv;
    for (const UvPart& p : parts) vuv.push_back(vertex_uvs(p));
    int np = static_cast<int>(parts.size());
    // Affine per part: [a b; c d] * uv + [tx ty], identity at start.
    struct Affine { double a = 1, b = 0, c = 0, d = 1, tx = 0, ty = 0; };
    std::vector<Affine> aff(static_cast<size_t>(np));
    auto apply_aff = [](const Affine& A, Vec2 q) {
        return Vec2{static_cast<float>(A.a * q.x + A.b * q.y + A.tx),
                    static_cast<float>(A.c * q.x + A.d * q.y + A.ty)};
    };
    std::set<std::string> refused;
    for (int round = 0; round < rounds; ++round) {
        for (int pi = 0; pi < np; ++pi) {
            if (pi == anchor) continue;
            // Constraints: A_pi * uv_pi(vertex) ~= current uv of the
            // counterpart, branch-chosen near the current value.
            double m[3][3] = {};
            double ru[3] = {}, rv[3] = {};
            int n = 0;
            for (const SeamPair& sp : pairs) {
                Vec2 mine, other;
                if (sp.pa == pi) {
                    mine = vuv[sp.pa].uv[sp.va];
                    other = apply_aff(aff[static_cast<size_t>(sp.pb)],
                                      vuv[sp.pb].uv[sp.vb]);
                } else if (sp.pb == pi) {
                    mine = vuv[sp.pb].uv[sp.vb];
                    other = apply_aff(aff[static_cast<size_t>(sp.pa)],
                                      vuv[sp.pa].uv[sp.va]);
                } else {
                    continue;
                }
                Vec2 cur = apply_aff(aff[static_cast<size_t>(pi)], mine);
                double tu = cur.x + wrap_delta(other.x - cur.x);
                double tv = cur.y + wrap_delta(other.y - cur.y);
                double row[3] = {mine.x, mine.y, 1.0};
                for (int i = 0; i < 3; ++i) {
                    for (int k = 0; k < 3; ++k) m[i][k] += row[i] * row[k];
                    ru[i] += row[i] * tu;
                    rv[i] += row[i] * tv;
                }
                ++n;
            }
            if (!n) continue;
            double lambda = reg * n;
            for (int i = 0; i < 3; ++i) m[i][i] += lambda;
            ru[0] += lambda * 1.0;  // identity row for u
            rv[1] += lambda * 1.0;  // identity row for v
            // Solve 3x3 by Gaussian elimination, two right sides.
            double aug[3][5];
            for (int i = 0; i < 3; ++i) {
                for (int k = 0; k < 3; ++k) aug[i][k] = m[i][k];
                aug[i][3] = ru[i];
                aug[i][4] = rv[i];
            }
            bool singular = false;
            for (int col = 0; col < 3 && !singular; ++col) {
                int piv = col;
                for (int r = col + 1; r < 3; ++r)
                    if (std::abs(aug[r][col]) > std::abs(aug[piv][col]))
                        piv = r;
                if (std::abs(aug[piv][col]) < 1e-12) {
                    singular = true;
                    break;
                }
                if (piv != col)
                    for (int k = 0; k < 5; ++k)
                        std::swap(aug[piv][k], aug[col][k]);
                for (int r = 0; r < 3; ++r) {
                    if (r == col) continue;
                    double f = aug[r][col] / aug[col][col];
                    for (int k = col; k < 5; ++k) aug[r][k] -= f * aug[col][k];
                }
            }
            if (singular) {
                refused.insert(parts[static_cast<size_t>(pi)].name +
                               " (singular constraint system)");
                continue;
            }
            Affine next;
            next.a = aug[0][3] / aug[0][0];
            next.b = aug[1][3] / aug[1][1];
            next.tx = aug[2][3] / aug[2][2];
            next.c = aug[0][4] / aug[0][0];
            next.d = aug[1][4] / aug[1][1];
            next.ty = aug[2][4] / aug[2][2];
            double det = next.a * next.d - next.b * next.c;
            if (std::abs(det) < 0.05 || std::abs(det) > 20) {
                refused.insert(parts[static_cast<size_t>(pi)].name +
                               " (affine determinant " +
                               std::to_string(det) +
                               " outside 0.05..20, layout would collapse)");
                continue;
            }
            aff[static_cast<size_t>(pi)] = next;
        }
    }
    json rows = json::array();
    for (int pi = 0; pi < np; ++pi) {
        UvPart& p = parts[static_cast<size_t>(pi)];
        const Affine& A = aff[static_cast<size_t>(pi)];
        ensure_tuv(p);
        for (auto& t : p.tuv)
            for (int c = 0; c < 3; ++c) t[c] = apply_aff(A, t[c]);
        p.dirty = true;
        rows.push_back({{"part", p.name},
                        {"affine", {A.a, A.b, A.c, A.d, A.tx, A.ty}},
                        {"determinant", A.a * A.d - A.b * A.c}});
    }
    FlowStats after = flow_stats(parts, pairs, repeats, "u", 0.125);
    write_all(s, parts);
    json refused_json = json::array();
    for (const auto& r : refused) refused_json.push_back(r);
    return ok({{"anchor", parts[static_cast<size_t>(anchor)].name},
               {"rounds", rounds},
               {"regularization", reg},
               {"affines", rows},
               {"refused_parts", refused_json},
               {"skipped_no_uv", skipped_json(skipped)},
               {"before", flow_json(before)},
               {"after", flow_json(after)},
               {"formula",
                "per-part affine UV correction least-squares over "
                "seam pairs, regularised toward identity, iterated; "
                "stronger than offset stitching, bounded by the "
                "determinant guard"}},
              "UV continuity solved per part");
}

UvFlowResult uv_phase_align_op(Scene& s, const json& op) {
    std::vector<UvPart> parts;
    std::vector<std::string> skipped;
    std::string err;
    if (!load_mutation(s, op, "uv_phase_align", parts, skipped, err, false,
                       true))
        return fail(err);
    if (!need_two(parts, "uv_phase_align", "no seam phase to align", err))
        return fail(err);
    double repeats = num(op, "repeats", 8);
    if (repeats <= 0) return fail("uv_phase_align: repeats must be > 0");
    std::string axis = str(op, "axis", "u");
    if (axis != "u" && axis != "v")
        return fail("uv_phase_align: axis must be 'u' or 'v'");
    double radius = seam_radius(op, parts);
    if (radius <= 0) return fail("uv_phase_align: radius must be > 0");
    auto pairs = seam_pairs(parts, radius, boolean(op, "include_buried", false));
    if (!need_pairs(pairs, "uv_phase_align", radius, err)) return fail(err);
    int anchor = anchor_index(parts, op, err, "uv_phase_align");
    if (anchor < 0) return fail(err);
    FlowStats before = flow_stats(parts, pairs, repeats, axis, 0.125);
    std::vector<VertUv> vuv;
    for (const UvPart& p : parts) vuv.push_back(vertex_uvs(p));
    auto coord = [&](Vec2 q) { return axis == "v" ? q.y : q.x; };
    int np = static_cast<int>(parts.size());
    std::vector<double> shift(static_cast<size_t>(np), 0);  // cycles
    for (int iter = 0; iter < 500; ++iter) {
        double max_change = 0;
        for (int pi = 0; pi < np; ++pi) {
            if (pi == anchor) continue;
            double sum = 0;
            int n = 0;
            for (const SeamPair& sp : pairs) {
                double est;
                if (sp.pa == pi) {
                    double d = wrap_delta((coord(vuv[sp.pb].uv[sp.vb]) -
                                           coord(vuv[sp.pa].uv[sp.va])) *
                                          repeats);
                    est = shift[static_cast<size_t>(sp.pb)] + d;
                } else if (sp.pb == pi) {
                    double d = wrap_delta((coord(vuv[sp.pb].uv[sp.vb]) -
                                           coord(vuv[sp.pa].uv[sp.va])) *
                                          repeats);
                    est = shift[static_cast<size_t>(sp.pa)] - d;
                } else {
                    continue;
                }
                // Nearest branch to the current shift.
                est += std::round(shift[static_cast<size_t>(pi)] - est);
                sum += est;
                ++n;
            }
            if (!n) continue;
            double next = sum / n;
            max_change = std::max(
                max_change, std::abs(next - shift[static_cast<size_t>(pi)]));
            shift[static_cast<size_t>(pi)] = next;
        }
        if (max_change < 1e-12) break;
    }
    json rows = json::array();
    for (int pi = 0; pi < np; ++pi) {
        double off = shift[static_cast<size_t>(pi)] / repeats;
        if (pi != anchor && off != 0)
            offset_part(parts[static_cast<size_t>(pi)],
                        axis == "u" ? off : 0, axis == "v" ? off : 0);
        rows.push_back({{"part", parts[static_cast<size_t>(pi)].name},
                        {"phase_shift_cycles",
                         shift[static_cast<size_t>(pi)]},
                        {"uv_offset", off}});
    }
    FlowStats after = flow_stats(parts, pairs, repeats, axis, 0.125);
    write_all(s, parts);
    return ok({{"anchor", parts[static_cast<size_t>(anchor)].name},
               {"repeats", repeats},
               {"axis", axis},
               {"shifts", rows},
               {"skipped_no_uv", skipped_json(skipped)},
               {"before", flow_json(before)},
               {"after", flow_json(after)},
               {"formula",
                "per-part phase shifts (cycles) least-squares over "
                "seam pairs on the circle, anchor fixed; only the "
                "phase axis moves, by at most half a stripe period "
                "from the branch choice"}},
              "stripe phase aligned across seams");
}

UvFlowResult uv_direction_align_op(Scene& s, const json& op) {
    std::vector<UvPart> parts;
    std::vector<std::string> skipped;
    std::string err;
    if (!load_mutation(s, op, "uv_direction_align", parts, skipped, err,
                       true, true))
        return fail(err);
    int axis = axis_of(str(op, "axis", "y"));
    if (axis < 0) return fail("uv_direction_align: axis must be x, y or z");
    std::string phase_axis = str(op, "phase_axis", "u");
    if (phase_axis != "u" && phase_axis != "v")
        return fail("uv_direction_align: phase_axis must be 'u' or 'v'");
    double strength = num(op, "strength", 1.0);
    if (strength <= 0 || strength > 1)
        return fail("uv_direction_align: strength must be in (0,1]");
    Vec3 dir = axis_vec(axis);
    std::set<std::string> protect = name_set(op, "protect");
    auto alignment = [&](const UvPart& p) {
        double wsum = 0, sum = 0;
        for (size_t t = 0; t < p.tris.size(); ++t) {
            TriJac j = tri_jacobian(p, t);
            if (j.degenerate) continue;
            Vec3 g = phase_axis == "u" ? j.tu : j.tv;
            double l = length(g);
            if (l < 1e-12) continue;
            sum += j.world_area * std::abs(dot(g, dir)) / l;
            wsum += j.world_area;
        }
        return wsum > 0 ? sum / wsum : 0.0;
    };
    json rows = json::array(), refused = json::array();
    int done = 0;
    for (UvPart& p : parts) {
        if (protect.count(p.name)) {
            refused.push_back(p.name + " (protected)");
            continue;
        }
        double wsum = 0;
        Vec3 mean_tu{0, 0, 0}, mean_tv{0, 0, 0};
        for (size_t t = 0; t < p.tris.size(); ++t) {
            TriJac j = tri_jacobian(p, t);
            if (j.degenerate) continue;
            mean_tu += j.tu * static_cast<float>(j.world_area);
            mean_tv += j.tv * static_cast<float>(j.world_area);
            wsum += j.world_area;
        }
        if (wsum > 0) {
            mean_tu = mean_tu / static_cast<float>(wsum);
            mean_tv = mean_tv / static_cast<float>(wsum);
        }
        double before = alignment(p);
        double theta;
        if (phase_axis == "u")
            theta = std::atan2(-dot(mean_tv, dir), dot(mean_tu, dir));
        else
            theta = std::atan2(dot(mean_tu, dir), dot(mean_tv, dir));
        if (std::abs(dot(mean_tu, dir)) < 1e-12 &&
            std::abs(dot(mean_tv, dir)) < 1e-12) {
            refused.push_back(
                p.name +
                " (mean texture gradient has no component along the "
                "axis — direction is undefined, e.g. a closed wrap "
                "seen from its own axis; use uv_wrap_axis)");
            continue;
        }
        theta *= strength;
        Vec2 c = uv_centroid(p);
        double cs = std::cos(theta), sn = std::sin(theta);
        ensure_tuv(p);
        for (auto& t : p.tuv)
            for (int k = 0; k < 3; ++k) {
                double du = t[k].x - c.x, dv = t[k].y - c.y;
                t[k] = {static_cast<float>(c.x + cs * du - sn * dv),
                        static_cast<float>(c.y + sn * du + cs * dv)};
            }
        p.dirty = true;
        ++done;
        rows.push_back({{"part", p.name},
                        {"rotation_deg", theta * 180.0 / kPi},
                        {"alignment_before", before},
                        {"alignment_after", alignment(p)}});
    }
    if (!done)
        return fail("uv_direction_align: no part could be aligned — " +
                    (refused.empty() ? std::string("no parts")
                                     : refused[0].get<std::string>()));
    write_all(s, parts);
    const char* names[3] = {"x", "y", "z"};
    return ok({{"axis", names[axis]},
               {"phase_axis", phase_axis},
               {"parts", rows},
               {"refused_parts", refused},
               {"skipped_no_uv", skipped_json(skipped)},
               {"formula",
                "UV rotation about the part centroid chosen so the "
                "mean grad(phase_axis) aligns with the world axis; "
                "alignment is area-weighted mean |cos| per triangle "
                "(1 = phase varies exactly along the axis, stripes "
                "wrap around it)"}},
              "texture direction aligned to the axis");
}

UvFlowResult uv_wrap_axis_op(Scene& s, const json& op) {
    std::vector<UvPart> parts;
    std::vector<std::string> skipped;
    std::string err;
    if (!load_mutation(s, op, "uv_wrap_axis", parts, skipped, err, true,
                       false))
        return fail(err);
    Vec3 dir;
    if (op.contains("direction") && op["direction"].is_array() &&
        op["direction"].size() >= 3) {
        dir = {op["direction"][0].get<float>(),
               op["direction"][1].get<float>(),
               op["direction"][2].get<float>()};
        if (length(dir) < 1e-9)
            return fail("uv_wrap_axis: direction must be non-zero");
        dir = normalize(dir);
    } else {
        int axis = axis_of(str(op, "axis", "y"));
        if (axis < 0)
            return fail("uv_wrap_axis: axis must be x, y or z, or pass "
                        "direction [x,y,z]");
        dir = axis_vec(axis);
    }
    double repeats_u = num(op, "repeats_u", 1);
    if (repeats_u <= 0) return fail("uv_wrap_axis: repeats_u must be > 0");
    double seam_deg = num(op, "seam_angle_deg", 180);
    std::set<std::string> protect = name_set(op, "protect");
    // Deterministic basis perpendicular to dir.
    Vec3 helper = std::abs(dir.y) < 0.9f ? Vec3{0, 1, 0} : Vec3{1, 0, 0};
    Vec3 e1 = normalize(cross(dir, helper));
    Vec3 e2 = cross(dir, e1);
    json rows = json::array();
    int done = 0;
    for (UvPart& p : parts) {
        if (protect.count(p.name)) continue;
        Vec3 centre{0, 0, 0};
        double lo = 1e30, hi = -1e30;
        for (const Vec3& q : p.wp) {
            centre += q;
            double along = dot(q, dir);
            lo = std::min(lo, along);
            hi = std::max(hi, along);
        }
        centre = centre / static_cast<float>(p.wp.size());
        Vec3 origin = centre;
        if (op.contains("origin") && op["origin"].is_array() &&
            op["origin"].size() >= 3)
            origin = {op["origin"][0].get<float>(),
                      op["origin"][1].get<float>(),
                      op["origin"][2].get<float>()};
        double extent = std::max(1e-9, hi - lo);
        double scale_v = num(op, "scale_v", 0);
        if (scale_v == 0) scale_v = num(op, "repeats_v", 1) / extent;
        if (scale_v <= 0) return fail("uv_wrap_axis: scale_v must be > 0");
        double align_before = 0;
        {
            double wsum = 0, sum = 0;
            for (size_t t = 0; t < p.tris.size(); ++t) {
                if (!p.has_uv) break;
                TriJac j = tri_jacobian(p, t);
                if (j.degenerate) continue;
                double l = length(j.tv);
                if (l < 1e-12) continue;
                sum += j.world_area * std::abs(dot(j.tv, dir)) / l;
                wsum += j.world_area;
            }
            align_before = wsum > 0 ? sum / wsum : 0;
        }
        ensure_tuv(p);
        for (size_t t = 0; t < p.tris.size(); ++t)
            for (int c = 0; c < 3; ++c) {
                Vec3 rel = p.wp[p.tris[t][c]] - origin;
                double ang = std::atan2(dot(rel, e2), dot(rel, e1));
                double u = fract((ang - seam_deg * kPi / 180.0) /
                                     (2 * kPi) * repeats_u +
                                 0.5 * repeats_u);
                double v = dot(rel, dir) * scale_v + 0.5;
                p.tuv[t][c] = {static_cast<float>(u),
                               static_cast<float>(v)};
            }
        p.dirty = true;
        ++done;
        int seam_tris = 0;
        double wsum = 0, sum = 0;
        for (size_t t = 0; t < p.tris.size(); ++t) {
            double du = std::abs(p.tuv[t][1].x - p.tuv[t][0].x);
            du = std::max(du, static_cast<double>(std::abs(p.tuv[t][2].x - p.tuv[t][0].x)));
            if (du > 0.5 * repeats_u) ++seam_tris;
            TriJac j = tri_jacobian(p, t);
            if (j.degenerate) continue;
            double l = length(j.tv);
            if (l < 1e-12) continue;
            sum += j.world_area * std::abs(dot(j.tv, dir)) / l;
            wsum += j.world_area;
        }
        rows.push_back({{"part", p.name},
                        {"origin", vec_json(origin)},
                        {"scale_v", scale_v},
                        {"grad_v_alignment_before", align_before},
                        {"grad_v_alignment_after",
                         wsum > 0 ? sum / wsum : 0},
                        {"wrap_seam_triangles", seam_tris}});
    }
    if (!done) return fail("uv_wrap_axis: every part is protected");
    write_all(s, parts);
    return ok({{"direction", vec_json(dir)},
               {"repeats_u", repeats_u},
               {"seam_angle_deg", seam_deg},
               {"parts", rows},
               {"formula",
                "u = azimuth around the axis (repeats_u turns), "
                "v = distance along the axis * scale_v + 0.5: "
                "constant-v stripe bands wrap around the part "
                "instead of running along it; the u discontinuity "
                "sits at seam_angle_deg, triangles crossing it are "
                "counted, not hidden"}},
              "cylindrical UV wrap written");
}

UvFlowResult uv_sphere_field_op(Scene& s, const json& op) {
    std::vector<UvPart> parts;
    std::vector<std::string> skipped;
    std::string err;
    if (!load_mutation(s, op, "uv_sphere_field", parts, skipped, err, true,
                       false))
        return fail(err);
    int axis = axis_of(str(op, "axis", "y"));
    if (axis < 0) return fail("uv_sphere_field: axis must be x, y or z");
    double repeats_u = num(op, "repeats_u", 1);
    if (repeats_u <= 0) return fail("uv_sphere_field: repeats_u must be > 0");
    Vec3 pole = axis_vec(axis);
    Vec3 helper = std::abs(pole.y) < 0.9f ? Vec3{0, 1, 0} : Vec3{1, 0, 0};
    Vec3 e1 = normalize(cross(pole, helper));
    Vec3 e2 = cross(pole, e1);
    Vec3 centre{0, 0, 0};
    size_t nv = 0;
    for (const UvPart& p : parts)
        for (const Vec3& q : p.wp) {
            centre += q;
            ++nv;
        }
    if (nv) centre = centre / static_cast<float>(nv);
    if (op.contains("centre") && op["centre"].is_array() &&
        op["centre"].size() >= 3)
        centre = {op["centre"][0].get<float>(), op["centre"][1].get<float>(),
                  op["centre"][2].get<float>()};
    std::set<std::string> protect = name_set(op, "protect");
    json written = json::array();
    int pole_tris = 0, seam_tris = 0;
    for (UvPart& p : parts) {
        if (protect.count(p.name)) continue;
        ensure_tuv(p);
        for (size_t t = 0; t < p.tris.size(); ++t) {
            bool near_pole = false;
            for (int c = 0; c < 3; ++c) {
                Vec3 rel = p.wp[p.tris[t][c]] - centre;
                double r = length(rel);
                Vec3 d = r > 1e-12 ? rel / static_cast<float>(r)
                                    : pole;
                double polar = std::acos(clampd(dot(d, pole), -1, 1));
                if (polar < 0.05 || polar > kPi - 0.05) near_pole = true;
                double az = std::atan2(dot(d, e2), dot(d, e1));
                double u = fract((az / (2 * kPi) + 0.5) * repeats_u);
                double v = polar / kPi;
                p.tuv[t][c] = {static_cast<float>(u),
                               static_cast<float>(v)};
            }
            if (near_pole) ++pole_tris;
            double du = std::abs(p.tuv[t][1].x - p.tuv[t][0].x);
            du = std::max(du, static_cast<double>(std::abs(p.tuv[t][2].x - p.tuv[t][0].x)));
            if (du > 0.5 * repeats_u) ++seam_tris;
        }
        p.dirty = true;
        written.push_back(p.name);
    }
    if (written.empty())
        return fail("uv_sphere_field: every part is protected");
    double radius = seam_radius(op, parts);
    auto pairs = seam_pairs(parts, radius, false);
    FlowStats after = flow_stats(parts, pairs, num(op, "repeats", 8), "u",
                                 0.125);
    write_all(s, parts);
    const char* names[3] = {"x", "y", "z"};
    return ok({{"axis", names[axis]},
               {"centre", vec_json(centre)},
               {"repeats_u", repeats_u},
               {"parts_written", written},
               {"pole_triangles", pole_tris},
               {"wrap_seam_triangles", seam_tris},
               {"after", flow_json(after)},
               {"formula",
                "u = azimuth around the polar axis through the "
                "centre, v = polar angle / pi: one spherical field "
                "over all parts; pole pinch and the azimuth seam "
                "are counted, not hidden"}},
              "spherical UV field written");
}

namespace {

UvFlowResult scale_to_density(Scene& s, const json& op, const char* name,
                              bool absolute) {
    std::vector<UvPart> parts;
    std::vector<std::string> skipped;
    std::string err;
    if (!load_mutation(s, op, name, parts, skipped, err, absolute, true))
        return fail(err);
    double tex_size = num(op, "texture_size", 1024);
    if (tex_size <= 0)
        return fail(std::string(name) + ": texture_size must be > 0");
    double max_factor = num(op, "max_factor", absolute ? 16 : 4);
    if (max_factor < 1)
        return fail(std::string(name) + ": max_factor must be >= 1");
    std::vector<double> current;
    for (const UvPart& p : parts)
        current.push_back(density_stats(p, tex_size).mean);
    double target = num(op, "target_density", 0);
    if (absolute && target <= 0)
        return fail("uv_density_set: target_density (px per world unit) "
                    "is required and must be > 0");
    if (!absolute && target <= 0) {
        std::vector<double> sorted = current;
        std::sort(sorted.begin(), sorted.end());
        target = sorted[sorted.size() / 2];
    }
    if (target <= 0)
        return fail(std::string(name) +
                    ": measured density is zero — UVs are degenerate");
    double spread_before = density_spread(parts, tex_size);
    std::set<std::string> protect = name_set(op, "protect");
    json rows = json::array(), clamped = json::array();
    int done = 0;
    for (size_t i = 0; i < parts.size(); ++i) {
        UvPart& p = parts[i];
        if (protect.count(p.name) || current[i] <= 0) {
            rows.push_back({{"part", p.name},
                            {"density_before", current[i]},
                            {"density_after", current[i]},
                            {"scale_factor", 1.0},
                            {"held", true}});
            continue;
        }
        double factor = target / current[i];
        double applied = clampd(factor, 1.0 / max_factor, max_factor);
        if (applied != factor) clamped.push_back(p.name);
        Vec2 c = uv_centroid(p);
        ensure_tuv(p);
        for (auto& t : p.tuv)
            for (int k = 0; k < 3; ++k)
                t[k] = {static_cast<float>(c.x + (t[k].x - c.x) * applied),
                        static_cast<float>(c.y + (t[k].y - c.y) * applied)};
        p.dirty = true;
        ++done;
        rows.push_back({{"part", p.name},
                        {"density_before", current[i]},
                        {"density_after",
                         density_stats(p, tex_size).mean},
                        {"scale_factor", applied}});
    }
    if (!done)
        return fail(std::string(name) +
                    ": no part could be scaled (protected or "
                    "degenerate UVs)");
    double spread_after = density_spread(parts, tex_size);
    write_all(s, parts);
    return ok({{"texture_size", tex_size},
               {"target_density", target},
               {"max_factor", max_factor},
               {"parts", rows},
               {"clamped_parts", clamped},
               {"spread_before", spread_before},
               {"spread_after", spread_after},
               {"skipped_no_uv", skipped_json(skipped)},
               {"formula",
                "UVs scaled about the part centroid by "
                "target/current density, clamped to max_factor; "
                "clamped parts are named, their density honestly "
                "does not reach target"}},
              absolute ? "texel density set" : "texel density equalized");
}

}  // namespace

UvFlowResult uv_density_equalize_op(Scene& s, const json& op) {
    return scale_to_density(s, op, "uv_density_equalize", false);
}
UvFlowResult uv_density_set_op(Scene& s, const json& op) {
    return scale_to_density(s, op, "uv_density_set", true);
}

UvFlowResult uv_relax_field_op(Scene& s, const json& op) {
    std::vector<UvPart> parts;
    std::vector<std::string> skipped;
    std::string err;
    if (!load_mutation(s, op, "uv_relax_field", parts, skipped, err, false,
                       true))
        return fail(err);
    int iterations = static_cast<int>(num(op, "iterations", 20));
    double strength = num(op, "strength", 0.5);
    double seam_weight = num(op, "seam_weight", 2.0);
    if (iterations < 1 || iterations > 500)
        return fail("uv_relax_field: iterations must be 1..500");
    if (strength <= 0 || strength > 1)
        return fail("uv_relax_field: strength must be in (0,1]");
    if (seam_weight < 0)
        return fail("uv_relax_field: seam_weight must be >= 0");
    double radius = seam_radius(op, parts);
    if (radius <= 0) return fail("uv_relax_field: radius must be > 0");
    auto pairs = seam_pairs(parts, radius, boolean(op, "include_buried", false));
    double repeats = num(op, "repeats", 8);
    FlowStats before = flow_stats(parts, pairs, repeats, "u", 0.125);
    std::set<std::string> protect = name_set(op, "protect");
    // Per-position UV variables.
    std::vector<std::vector<Vec2>> var(parts.size());
    int internal_seams = 0;
    for (size_t pi = 0; pi < parts.size(); ++pi) {
        VertUv vuv = vertex_uvs(parts[pi]);
        var[pi] = vuv.uv;
        std::vector<double> spread(parts[pi].wp.size(), 0);
        for (size_t t = 0; t < parts[pi].tris.size(); ++t)
            for (int c = 0; c < 3; ++c) {
                uint32_t vi = parts[pi].tris[t][c];
                double d = std::abs(parts[pi].tuv[t][c].x - vuv.uv[vi].x) +
                           std::abs(parts[pi].tuv[t][c].y - vuv.uv[vi].y);
                spread[vi] = std::max(spread[vi], d);
            }
        for (double d : spread)
            if (d > 1e-6) ++internal_seams;
    }
    // Cross-part links per vertex.
    std::vector<std::vector<std::vector<std::pair<int, uint32_t>>>> links(
        parts.size());
    for (size_t pi = 0; pi < parts.size(); ++pi)
        links[pi].assign(parts[pi].wp.size(), {});
    for (const SeamPair& sp : pairs) {
        links[static_cast<size_t>(sp.pa)][sp.va].push_back({sp.pb, sp.vb});
        links[static_cast<size_t>(sp.pb)][sp.vb].push_back({sp.pa, sp.va});
    }
    auto anisotropy_mean = [&]() {
        double wsum = 0, sum = 0;
        for (const UvPart& p : parts)
            for (size_t t = 0; t < p.tris.size(); ++t) {
                TriJac j = tri_jacobian(p, t);
                if (j.degenerate) continue;
                sum += j.anisotropy * j.world_area;
                wsum += j.world_area;
            }
        return wsum > 0 ? sum / wsum : 0.0;
    };
    double aniso_before = anisotropy_mean();
    for (int iter = 0; iter < iterations; ++iter) {
        std::vector<std::vector<Vec2>> next = var;
        for (size_t pi = 0; pi < parts.size(); ++pi) {
            if (protect.count(parts[pi].name)) continue;
            for (size_t vi = 0; vi < parts[pi].wp.size(); ++vi) {
                double su = 0, sv = 0, wsum = 0;
                Vec2 cur = var[pi][vi];
                for (uint32_t nb : parts[pi].adj[vi]) {
                    Vec2 q = var[pi][nb];
                    // Branch-choice: neighbours across a wrap seam
                    // pull by the wrapped delta, not across the atlas.
                    su += cur.x + wrap_delta(q.x - cur.x);
                    sv += cur.y + wrap_delta(q.y - cur.y);
                    wsum += 1;
                }
                for (const auto& link : links[pi][vi]) {
                    Vec2 q = var[static_cast<size_t>(link.first)][link.second];
                    su += seam_weight * (cur.x + wrap_delta(q.x - cur.x));
                    sv += seam_weight * (cur.y + wrap_delta(q.y - cur.y));
                    wsum += seam_weight;
                }
                if (wsum <= 0) continue;
                next[pi][vi] = {
                    static_cast<float>(cur.x + strength * (su / wsum - cur.x)),
                    static_cast<float>(cur.y +
                                       strength * (sv / wsum - cur.y))};
            }
        }
        var = std::move(next);
    }
    for (size_t pi = 0; pi < parts.size(); ++pi) {
        if (protect.count(parts[pi].name)) continue;
        UvPart& p = parts[pi];
        ensure_tuv(p);
        for (size_t t = 0; t < p.tris.size(); ++t)
            for (int c = 0; c < 3; ++c)
                p.tuv[t][c] = var[pi][p.tris[t][c]];
        p.dirty = true;
    }
    FlowStats after = flow_stats(parts, pairs, repeats, "u", 0.125);
    double aniso_after = anisotropy_mean();
    write_all(s, parts);
    return ok({{"iterations", iterations},
               {"strength", strength},
               {"seam_weight", seam_weight},
               {"seam_pairs", static_cast<int>(pairs.size())},
               {"internal_seam_vertices_merged", internal_seams},
               {"mean_anisotropy_before", aniso_before},
               {"mean_anisotropy_after", aniso_after},
               {"skipped_no_uv", skipped_json(skipped)},
               {"before", flow_json(before)},
               {"after", flow_json(after)},
               {"formula",
                "Laplacian relaxation of per-position UVs: same-part "
                "neighbours weight 1, seam counterparts seam_weight, "
                "wrap-aware deltas. Writing per-position UVs merges "
                "internal UV seams (counted); protected parts are "
                "anchors, not moved"}},
              "UV field relaxed across seams");
}

UvFlowResult uv_seam_hide_op(Scene& s, const json& op) {
    std::string target = str(op, "target");
    if (target.empty())
        return fail("uv_seam_hide: target part is required — the op "
                    "searches offsets for one part against its "
                    "neighbours");
    std::vector<UvPart> parts;
    std::vector<std::string> skipped;
    std::string err;
    if (!load_mutation(s, op, "uv_seam_hide", parts, skipped, err, false,
                       true))
        return fail(err);
    int ti = -1;
    for (int i = 0; i < static_cast<int>(parts.size()); ++i)
        if (parts[static_cast<size_t>(i)].name == target) ti = i;
    if (ti < 0)
        return fail("uv_seam_hide: target '" + target +
                    "' is not a part with UVs");
    Sampler sampler;
    if (!resolve_sampler(s, op, parts, sampler, err))
        return fail("uv_seam_hide: " + err);
    int steps = static_cast<int>(num(op, "steps", 8));
    if (steps < 2 || steps > 64)
        return fail("uv_seam_hide: steps must be 2..64");
    double radius = seam_radius(op, parts);
    if (radius <= 0) return fail("uv_seam_hide: radius must be > 0");
    auto pairs = seam_pairs(parts, radius, boolean(op, "include_buried", false));
    std::vector<SeamPair> mine;
    for (const SeamPair& sp : pairs)
        if (sp.pa == ti || sp.pb == ti) mine.push_back(sp);
    if (mine.empty())
        return fail("uv_seam_hide: target '" + target +
                    "' has no seam pairs within radius — nothing to hide");
    std::vector<VertUv> vuv;
    for (const UvPart& p : parts) vuv.push_back(vertex_uvs(p));
    auto score = [&](double du, double dv) {
        double sum = 0;
        for (const SeamPair& sp : mine) {
            Vec2 a = vuv[sp.pa].uv[sp.va], b = vuv[sp.pb].uv[sp.vb];
            if (sp.pa == ti) {
                a.x = static_cast<float>(a.x + du);
                a.y = static_cast<float>(a.y + dv);
            } else {
                b.x = static_cast<float>(b.x + du);
                b.y = static_cast<float>(b.y + dv);
            }
            sum += colour_distance(sampler.sample(a), sampler.sample(b));
        }
        return sum / static_cast<double>(mine.size());
    };
    double before = score(0, 0);
    double best = before, best_du = 0, best_dv = 0;
    for (int i = 0; i < steps; ++i)
        for (int k = 0; k < steps; ++k) {
            double du = static_cast<double>(i) / steps;
            double dv = static_cast<double>(k) / steps;
            double sc = score(du, dv);
            if (sc < best) {
                best = sc;
                best_du = du;
                best_dv = dv;
            }
        }
    offset_part(parts[static_cast<size_t>(ti)], best_du, best_dv);
    write_all(s, parts);
    return ok({{"target", target},
               {"texture", sampler.name},
               {"steps", steps},
               {"candidates_tried", steps * steps},
               {"seam_pairs", static_cast<int>(mine.size())},
               {"offset", {best_du, best_dv}},
               {"mean_contrast_before", before},
               {"mean_contrast_after", best},
               {"formula",
                "grid search over unit-square UV offsets for the "
                "target part, scoring mean seam contrast under the "
                "actual texture; layout and density untouched"}},
              "seam hidden by offset search");
}

UvFlowResult uv_atlas_pack_op(Scene& s, const json& op) {
    std::vector<UvPart> parts;
    std::vector<std::string> skipped;
    std::string err;
    if (!load_mutation(s, op, "uv_atlas_pack", parts, skipped, err, false,
                       true))
        return fail(err);
    double padding = num(op, "padding", 0.01);
    if (padding < 0 || padding > 0.25)
        return fail("uv_atlas_pack: padding must be 0..0.25");
    struct Box {
        int part;
        double lo_u, lo_v, w, h;
    };
    std::vector<Box> boxes;
    for (int pi = 0; pi < static_cast<int>(parts.size()); ++pi) {
        const UvPart& p = parts[static_cast<size_t>(pi)];
        double lo_u = 1e30, lo_v = 1e30, hi_u = -1e30, hi_v = -1e30;
        for (const auto& t : p.tuv)
            for (int c = 0; c < 3; ++c) {
                lo_u = std::min(lo_u, static_cast<double>(t[c].x));
                lo_v = std::min(lo_v, static_cast<double>(t[c].y));
                hi_u = std::max(hi_u, static_cast<double>(t[c].x));
                hi_v = std::max(hi_v, static_cast<double>(t[c].y));
            }
        boxes.push_back({pi, lo_u, lo_v, std::max(1e-9, hi_u - lo_u),
                         std::max(1e-9, hi_v - lo_v)});
    }
    auto overlap_area = [&]() {
        double total = 0;
        for (size_t i = 0; i < boxes.size(); ++i)
            for (size_t k = i + 1; k < boxes.size(); ++k) {
                double ou = std::min(boxes[i].lo_u + boxes[i].w,
                                     boxes[k].lo_u + boxes[k].w) -
                            std::max(boxes[i].lo_u, boxes[k].lo_u);
                double ov = std::min(boxes[i].lo_v + boxes[i].h,
                                     boxes[k].lo_v + boxes[k].h) -
                            std::max(boxes[i].lo_v, boxes[k].lo_v);
                if (ou > 0 && ov > 0) total += ou * ov;
            }
        return total;
    };
    double overlap_before = overlap_area();
    // Shelf pack, tallest first, one uniform scale for all parts so
    // relative texel density survives the pack.
    std::vector<Box> sorted = boxes;
    std::sort(sorted.begin(), sorted.end(),
              [](const Box& a, const Box& b) { return a.h > b.h; });
    double scale = 1.0;
    std::map<int, std::pair<double, double>> placement;
    bool fits = false;
    for (int attempt = 0; attempt < 200 && !fits; ++attempt) {
        placement.clear();
        double x = padding, y = padding, shelf_h = 0;
        fits = true;
        for (const Box& b : sorted) {
            double w = b.w * scale, h = b.h * scale;
            if (w + 2 * padding > 1 || h + 2 * padding > 1) {
                fits = false;
                break;
            }
            if (x + w + padding > 1) {
                x = padding;
                y += shelf_h + padding;
                shelf_h = 0;
            }
            if (y + h + padding > 1) {
                fits = false;
                break;
            }
            placement[b.part] = {x, y};
            x += w + padding;
            shelf_h = std::max(shelf_h, h);
        }
        if (!fits) scale *= 0.95;
    }
    if (!fits)
        return fail("uv_atlas_pack: parts do not fit [0,1]^2 even at "
                    "scale " +
                    std::to_string(scale));
    json rows = json::array();
    double covered = 0;
    for (const Box& b : boxes) {
        UvPart& p = parts[static_cast<size_t>(b.part)];
        auto pos = placement[b.part];
        ensure_tuv(p);
        for (auto& t : p.tuv)
            for (int c = 0; c < 3; ++c)
                t[c] = {static_cast<float>(pos.first +
                                           (t[c].x - b.lo_u) * scale),
                        static_cast<float>(pos.second +
                                           (t[c].y - b.lo_v) * scale)};
        p.dirty = true;
        covered += b.w * b.h * scale * scale;
        rows.push_back({{"part", p.name},
                        {"placed_at", {pos.first, pos.second}},
                        {"size", {b.w * scale, b.h * scale}}});
    }
    // Recompute bounds overlap after placement.
    for (Box& b : boxes) {
        auto pos = placement[b.part];
        b.lo_u = pos.first;
        b.lo_v = pos.second;
        b.w *= scale;
        b.h *= scale;
    }
    double overlap_after = overlap_area();
    write_all(s, parts);
    return ok({{"scale", scale},
               {"padding", padding},
               {"parts", rows},
               {"bounds_coverage_fraction", covered},
               {"bounds_overlap_before", overlap_before},
               {"bounds_overlap_after", overlap_after},
               {"skipped_no_uv", skipped_json(skipped)},
               {"formula",
                "shelf packing of per-part UV bounds, tallest first, "
                "one uniform scale (relative texel density "
                "preserved); islands inside a part keep their "
                "relative layout — see uv_island_report for "
                "fragmentation this does not fix"}},
              "part UVs packed into the atlas");
}

UvFlowResult pattern_texture_create_op(Scene& s, const json& op) {
    std::string kind = str(op, "kind", "stripes");
    if (kind != "stripes" && kind != "dots" && kind != "grid")
        return fail("pattern_texture_create: unknown kind '" + kind +
                    "'; known: stripes, dots, grid");
    int size = static_cast<int>(num(op, "size", 512));
    if (size < 8 || size > 2048)
        return fail("pattern_texture_create: size must be 8..2048");
    double repeats = num(op, "repeats", 8);
    if (repeats <= 0 || repeats > 256)
        return fail("pattern_texture_create: repeats must be in (0,256]");
    double duty = num(op, "duty", 0.5);
    if (duty <= 0 || duty >= 1)
        return fail("pattern_texture_create: duty must be in (0,1)");
    double softness = num(op, "softness", 0.02);
    if (softness < 0 || softness > 0.5)
        return fail("pattern_texture_create: softness must be 0..0.5");
    std::string axis = str(op, "axis", "u");
    if (axis != "u" && axis != "v")
        return fail("pattern_texture_create: axis must be 'u' or 'v'");
    Vec3 col_a{0.92f, 0.92f, 0.92f}, col_b{0.08f, 0.08f, 0.08f};
    if (op.contains("colors") && op["colors"].is_array() &&
        op["colors"].size() >= 2) {
        if (!parse_colour(op["colors"][0], col_a) ||
            !parse_colour(op["colors"][1], col_b))
            return fail("pattern_texture_create: colors must be "
                        "[[r,g,b],[r,g,b]]");
    }
    auto smooth = [](double x) {
        x = clampd(x, 0, 1);
        return x * x * (3 - 2 * x);
    };
    // t in [0,1]: 0 = colour A region, 1 = colour B region.
    auto stripe_t = [&](double phase) {
        double ph = fract(phase);
        if (softness <= 0) return ph < duty ? 0.0 : 1.0;
        double d = ph < duty ? std::min(ph, duty - ph)
                             : -std::min(ph - duty, 1 - ph);
        return smooth(0.5 - d / (2 * softness));
    };
    std::vector<uint8_t> rgba(static_cast<size_t>(size) * size * 4);
    double lum_sum = 0;
    long dark = 0;
    for (int y = 0; y < size; ++y)
        for (int x = 0; x < size; ++x) {
            double u = (x + 0.5) / size, v = (y + 0.5) / size;
            double t;
            if (kind == "stripes") {
                t = stripe_t((axis == "u" ? u : v) * repeats);
            } else if (kind == "grid") {
                t = std::max(stripe_t(u * repeats), stripe_t(v * repeats));
            } else {  // dots
                double cu = fract(u * repeats) - 0.5;
                double cv = fract(v * repeats) - 0.5;
                double r = std::sqrt(cu * cu + cv * cv);
                double edge = duty / 2;
                t = softness <= 0
                        ? (r < edge ? 0.0 : 1.0)
                        : smooth(0.5 + (r - edge) / (2 * softness));
            }
            Vec3 c = lerp(col_a, col_b, static_cast<float>(t));
            size_t i = (static_cast<size_t>(y) * size + x) * 4;
            rgba[i] = static_cast<uint8_t>(clampd(c.x, 0, 1) * 255);
            rgba[i + 1] = static_cast<uint8_t>(clampd(c.y, 0, 1) * 255);
            rgba[i + 2] = static_cast<uint8_t>(clampd(c.z, 0, 1) * 255);
            rgba[i + 3] = 255;
            double lum = 0.2126 * c.x + 0.7152 * c.y + 0.0722 * c.z;
            lum_sum += lum;
            if (lum < 0.25) ++dark;
        }
    std::vector<uint8_t> png;
    std::string err;
    if (!encode_png_rgba(size, size, rgba, png, err))
        return fail("pattern_texture_create: PNG encode failed: " + err);
    std::string want = str(op, "name", "T_Pattern");
    std::string name = want;
    for (int suffix = 2;; ++suffix) {
        bool taken = false;
        for (const Texture& t : s.textures)
            if (t.name == name) taken = true;
        if (!taken) break;
        name = want + "-" + std::to_string(suffix);
    }
    Texture tex;
    tex.name = name;
    tex.mime_type = "image/png";
    tex.bytes = std::move(png);
    tex.width = size;
    tex.height = size;
    s.textures.push_back(std::move(tex));
    int ti = static_cast<int>(s.textures.size()) - 1;
    json d = {{"texture", ti},
              {"name", name},
              {"kind", kind},
              {"size", size},
              {"repeats", repeats},
              {"duty", duty},
              {"axis", axis},
              {"mean_luminance",
               lum_sum / (static_cast<double>(size) * size)},
              {"dark_fraction",
               static_cast<double>(dark) /
                   (static_cast<double>(size) * size)}};
    std::string target = str(op, "target");
    std::string material_name = str(op, "material");
    if (!target.empty() || !material_name.empty()) {
        int mi = -1;
        if (!material_name.empty()) {
            for (int i = 0; i < static_cast<int>(s.materials.size()); ++i)
                if (s.materials[static_cast<size_t>(i)].name == material_name)
                    mi = i;
            if (mi < 0) {
                Material m;
                m.name = material_name;
                s.materials.push_back(m);
                mi = static_cast<int>(s.materials.size()) - 1;
            }
        } else {
            int ni = s.find_node(target);
            if (ni < 0)
                return fail("pattern_texture_create: target '" + target +
                            "' is not a node (texture '" + name +
                            "' was still created)");
            Node& n = s.nodes[static_cast<size_t>(ni)];
            if (n.material < 0) {
                Material m;
                m.name = "M_" + target;
                s.materials.push_back(m);
                n.material = static_cast<int>(s.materials.size()) - 1;
            }
            mi = n.material;
        }
        std::string slot = str(op, "slot", "base_color");
        if (!set_material_texture_slot(
                s.materials[static_cast<size_t>(mi)], slot, ti, 0))
            return fail("pattern_texture_create: unknown texture slot '" +
                        slot + "' (texture '" + name +
                        "' was still created)");
        d["slot"] = texture_slot_canonical(slot);
        d["material"] = s.materials[static_cast<size_t>(mi)].name;
        json warnings = json::array();
        for (const Node& n : s.nodes) {
            if (n.material != mi || n.type != NodeType::Mesh || n.mesh < 0 ||
                n.mesh >= static_cast<int>(s.meshes.size()))
                continue;
            if (!s.meshes[static_cast<size_t>(n.mesh)].has_uv)
                warnings.push_back("node '" + n.name +
                                   "' has no UVs — pattern would sample "
                                   "one texel everywhere");
        }
        d["warnings"] = warnings;
    }
    return ok(d, "pattern texture '" + name + "' created");
}

UvFlowResult uv_repair_pass_op(Scene& s, const json& op) {
    double repeats = num(op, "repeats", 8);
    std::string axis = str(op, "axis", "u");
    double tex_size = num(op, "texture_size", 1024);
    // Composite before metrics.
    auto composite = [&]() -> json {
        std::vector<UvPart> parts;
        std::vector<std::string> skipped;
        std::string err;
        LoadOpts opts;
        opts.honour_target = false;
        if (!load_parts(s, op, parts, skipped, err, opts))
            return {{"error", err}};
        double radius = seam_radius(op, parts);
        auto pairs = seam_pairs(parts, radius, false);
        FlowStats st = flow_stats(parts, pairs, repeats, axis, 0.125);
        json d = flow_json(st);
        d["density_spread"] = density_spread(parts, tex_size);
        d["parts"] = static_cast<int>(parts.size());
        return d;
    };
    json before = composite();
    if (before.contains("error"))
        return fail("uv_repair_pass: " + before["error"].get<std::string>());
    json steps = json::array();
    int ok_steps = 0;
    auto run_step = [&](const char* name, UvFlowResult r) {
        json row = {{"op", name}, {"ok", r.ok}};
        if (r.ok) {
            ++ok_steps;
            if (r.data.contains("before")) row["before"] = r.data["before"];
            if (r.data.contains("after")) row["after"] = r.data["after"];
            if (r.data.contains("spread_before"))
                row["spread_before"] = r.data["spread_before"];
            if (r.data.contains("spread_after"))
                row["spread_after"] = r.data["spread_after"];
        } else {
            row["refusal"] = r.message;
        }
        steps.push_back(row);
    };
    json base = op;
    base.erase("target");
    run_step("uv_stitch_field", uv_stitch_field_op(s, base));
    run_step("uv_phase_align", uv_phase_align_op(s, base));
    if (boolean(op, "equalize_density", true))
        run_step("uv_density_equalize", uv_density_equalize_op(s, base));
    json relax_op = base;
    if (!relax_op.contains("iterations")) relax_op["iterations"] = 20;
    if (!relax_op.contains("strength")) relax_op["strength"] = 0.5;
    run_step("uv_relax_field", uv_relax_field_op(s, relax_op));
    if (!ok_steps)
        return fail("uv_repair_pass: every step refused — first: " +
                    steps[0]["refusal"].get<std::string>());
    json after = composite();
    return ok({{"steps", steps},
               {"before", before},
               {"after", after},
               {"formula",
                "stitch offsets, align stripe phase, equalize texel "
                "density, relax the field across seams; composite "
                "metrics measured on the same seam sample before "
                "and after, step refusals recorded not hidden"}},
              "UV repair pass complete");
}

}  // namespace kiln
