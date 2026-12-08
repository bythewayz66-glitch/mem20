// Retopology: voxel extraction + quad cleanup + surface-projected
// relaxation. See retopo.hpp for why this is a pipeline stage on top of
// `remesh` rather than a rename of it.

#include "retopo.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <limits>
#include <unordered_map>
#include <unordered_set>
#include <vector>

namespace kiln {
namespace {

// ---------------------------------------------------------------------------
// Closest point on a triangle (Ericson 5.1.5, double precision: the
// projection is what keeps the relaxed mesh on the source surface, so a
// float rounding error here would be a volume error there).
// ---------------------------------------------------------------------------

Vec3 closest_point_triangle(Vec3 p, Vec3 a, Vec3 b, Vec3 c) {
    const Vec3 ab = b - a, ac = c - a, ap = p - a;
    const double d1 = dot(ab, ap), d2 = dot(ac, ap);
    if (d1 <= 0.0 && d2 <= 0.0) return a;
    const Vec3 bp = p - b;
    const double d3 = dot(ab, bp), d4 = dot(ac, bp);
    if (d3 >= 0.0 && d4 <= d3) return b;
    const double vc = d1 * d4 - d3 * d2;
    if (vc <= 0.0 && d1 >= 0.0 && d3 <= 0.0) {
        const double v = d1 / (d1 - d3);
        return a + ab * static_cast<float>(v);
    }
    const Vec3 cp = p - c;
    const double d5 = dot(ab, cp), d6 = dot(ac, cp);
    if (d6 >= 0.0 && d5 <= d6) return c;
    const double vb = d5 * d2 - d1 * d6;
    if (vb <= 0.0 && d2 >= 0.0 && d6 <= 0.0) {
        const double w = d2 / (d2 - d6);
        return a + ac * static_cast<float>(w);
    }
    const double va = d3 * d6 - d5 * d4;
    if (va <= 0.0 && (d4 - d3) >= 0.0 && (d5 - d6) >= 0.0) {
        const double w = (d4 - d3) / ((d4 - d3) + (d5 - d6));
        return b + (c - b) * static_cast<float>(w);
    }
    const double denom = 1.0 / (va + vb + vc);
    const double v = vb * denom, w = vc * denom;
    return a + ab * static_cast<float>(v) + ac * static_cast<float>(w);
}

// ---------------------------------------------------------------------------
// Uniform grid over the source triangles, so closest-point queries during
// relaxation are fast. The grid can only speed the lookup up, never change
// its answer: a query expands shell by shell until the best distance found
// is closer than any point outside the searched cube could be, and falls
// back to brute force when the shells run out. Triangles are visited in
// stored order and a tie keeps the first, so the answer is deterministic.
// ---------------------------------------------------------------------------

struct TriGrid {
    Vec3 lo{0, 0, 0};
    float cell = 1.0f;
    int nx = 0, ny = 0, nz = 0;
    std::vector<std::vector<int>> cells;  // triangle indices per cell
    const Mesh* mesh = nullptr;
    /// Flattened triangles in stored (fan) order, so a grid index resolves
    /// in O(1) instead of re-scanning the faces on every lookup.
    std::vector<std::array<uint32_t, 3>> tris;

    int cell_index(int i, int j, int k) const { return (k * ny + j) * nx + i; }

    void build(const Mesh& m) {
        mesh = &m;
        tris.clear();
        for (const Face& f : m.faces)
            for (size_t t = 1; t + 1 < f.v.size(); ++t)
                tris.push_back({f.v[0], f.v[t], f.v[t + 1]});
        if (m.positions.empty()) return;
        Vec3 bmin = m.positions[0], bmax = m.positions[0];
        double mean_edge = 0.0;
        int edges = 0;
        for (const Vec3& p : m.positions) {
            bmin.x = std::min(bmin.x, p.x);
            bmin.y = std::min(bmin.y, p.y);
            bmin.z = std::min(bmin.z, p.z);
            bmax.x = std::max(bmax.x, p.x);
            bmax.y = std::max(bmax.y, p.y);
            bmax.z = std::max(bmax.z, p.z);
        }
        for (const Face& f : m.faces) {
            for (size_t t = 0; t + 1 < f.v.size(); ++t) {
                const Vec3& a = m.positions[f.v[0]];
                const Vec3& b = m.positions[f.v[t]];
                const Vec3& c = m.positions[f.v[t + 1]];
                mean_edge += length(b - a) + length(c - b) + length(a - c);
                edges += 3;
            }
        }
        const double diag = length(bmax - bmin);
        // Two mean edge lengths per cell: fine enough that a query rarely
        // leaves its own cell, coarse enough that a triangle spans few cells.
        cell = static_cast<float>(edges > 0 ? std::max(2.0 * mean_edge / edges, diag / 256.0)
                                            : diag / 64.0);
        if (!(cell > 0.0f)) cell = 1.0f;
        nx = std::max(1, static_cast<int>(std::ceil((bmax.x - bmin.x) / cell)) + 1);
        ny = std::max(1, static_cast<int>(std::ceil((bmax.y - bmin.y) / cell)) + 1);
        nz = std::max(1, static_cast<int>(std::ceil((bmax.z - bmin.z) / cell)) + 1);
        lo = bmin;
        cells.assign(static_cast<size_t>(nx) * ny * nz, {});
        auto cell_of = [&](float x, float y, float z, int& i, int& j, int& k) {
            i = std::max(0, std::min(nx - 1, static_cast<int>(std::floor((x - lo.x) / cell))));
            j = std::max(0, std::min(ny - 1, static_cast<int>(std::floor((y - lo.y) / cell))));
            k = std::max(0, std::min(nz - 1, static_cast<int>(std::floor((z - lo.z) / cell))));
        };
        for (int ti = 0; ti < static_cast<int>(tris.size()); ++ti) {
            const Vec3& a = m.positions[tris[static_cast<size_t>(ti)][0]];
            const Vec3& b = m.positions[tris[static_cast<size_t>(ti)][1]];
            const Vec3& c = m.positions[tris[static_cast<size_t>(ti)][2]];
            const Vec3 tmin{std::min(a.x, std::min(b.x, c.x)),
                            std::min(a.y, std::min(b.y, c.y)),
                            std::min(a.z, std::min(b.z, c.z))};
            const Vec3 tmax{std::max(a.x, std::max(b.x, c.x)),
                            std::max(a.y, std::max(b.y, c.y)),
                            std::max(a.z, std::max(b.z, c.z))};
            int i0, j0, k0, i1, j1, k1;
            cell_of(tmin.x, tmin.y, tmin.z, i0, j0, k0);
            cell_of(tmax.x, tmax.y, tmax.z, i1, j1, k1);
            for (int k = k0; k <= k1; ++k)
                for (int j = j0; j <= j1; ++j)
                    for (int i = i0; i <= i1; ++i)
                        cells[static_cast<size_t>(cell_index(i, j, k))].push_back(ti);
        }
    }

    Vec3 closest(Vec3 p) const {
        const Mesh& m = *mesh;
        auto consider = [&](int ti, double& best2, Vec3& best) {
            const auto& t = tris[static_cast<size_t>(ti)];
            const Vec3 q = closest_point_triangle(p, m.positions[t[0]], m.positions[t[1]],
                                                  m.positions[t[2]]);
            const double d2 = static_cast<double>(dot(q - p, q - p));
            if (d2 < best2) {
                best2 = d2;
                best = q;
            }
        };
        double best2 = std::numeric_limits<double>::infinity();
        Vec3 best = p;
        if (cells.empty()) {
            for (int ti = 0; ti < static_cast<int>(tris.size()); ++ti)
                consider(ti, best2, best);
            return best;
        }
        int ci = std::max(0, std::min(nx - 1, static_cast<int>(std::floor((p.x - lo.x) / cell))));
        int cj = std::max(0, std::min(ny - 1, static_cast<int>(std::floor((p.y - lo.y) / cell))));
        int ck = std::max(0, std::min(nz - 1, static_cast<int>(std::floor((p.z - lo.z) / cell))));
        std::unordered_set<int> seen;
        const int max_shell = std::max({nx, ny, nz}) + 1;
        for (int r = 0; r <= max_shell; ++r) {
            for (int k = std::max(0, ck - r); k <= std::min(nz - 1, ck + r); ++k)
                for (int j = std::max(0, cj - r); j <= std::min(ny - 1, cj + r); ++j)
                    for (int i = std::max(0, ci - r); i <= std::min(nx - 1, ci + r); ++i) {
                        if (r > 0) {
                            const int di = std::abs(i - ci), dj = std::abs(j - cj),
                                      dk = std::abs(k - ck);
                            if (std::max({di, dj, dk}) != r) continue;
                        }
                        for (int ti : cells[static_cast<size_t>(cell_index(i, j, k))])
                            if (seen.insert(ti).second) consider(ti, best2, best);
                    }
            // The stop check goes AFTER the shell is searched, not before:
            // after shell r the searched region is the cube of Chebyshev
            // radius r around p's cell, and any point outside it is at
            // least r*cell away — so once the best is closer than that, no
            // unsearched triangle can beat it. Checking before the search
            // stops one shell early: a point in the next shell can be
            // closer than r*cell when p sits near a cell face, and the
            // projection then lands on a too-far point, leaving the vertex
            // inset from the source surface.
            if (best2 <= static_cast<double>(r) * cell * static_cast<double>(r) * cell) break;
        }
        if (!std::isfinite(best2)) {
            for (int ti = 0; ti < static_cast<int>(tris.size()); ++ti)
                consider(ti, best2, best);
        }
        return best;
    }
};

// ---------------------------------------------------------------------------
// Quad planarity: distance of the 4th vertex from the plane of the first
// three, as a fraction of the quad's mean edge length. A surface-nets quad
// is a grid cell face, so it is planar when the surface is flat there and
// warped where the surface curves through the cell.
// ---------------------------------------------------------------------------

double quad_planarity(const Mesh& m, const Face& f) {
    const Vec3& v0 = m.positions[f.v[0]];
    const Vec3& v1 = m.positions[f.v[1]];
    const Vec3& v2 = m.positions[f.v[2]];
    const Vec3& v3 = m.positions[f.v[3]];
    const Vec3 n = cross(v1 - v0, v2 - v0);
    const double nl = length(n);
    if (nl < 1e-12) return 1.0;  // degenerate: split it
    const double dist = std::abs(static_cast<double>(dot(v3 - v0, n)) / nl);
    const double mean_edge =
        (length(v1 - v0) + length(v2 - v1) + length(v3 - v2) + length(v0 - v3)) / 4.0;
    if (mean_edge < 1e-12) return 1.0;
    return dist / mean_edge;
}

/// A quad is convex when every successive edge pair turns the same way
/// around the quad normal. A non-convex quad is left alone: splitting it
/// along either diagonal would put a triangle outside the quad.
bool quad_convex(const Mesh& m, const Face& f) {
    const Vec3& v0 = m.positions[f.v[0]];
    const Vec3& v1 = m.positions[f.v[1]];
    const Vec3& v2 = m.positions[f.v[2]];
    const Vec3& v3 = m.positions[f.v[3]];
    const Vec3 n = normalize(cross(v1 - v0, v2 - v0));
    if (length(n) < 0.5f) return false;
    const Vec3 e0 = v1 - v0, e1 = v2 - v1, e2 = v3 - v2, e3 = v0 - v3;
    const double c0 = dot(cross(e0, e1), n), c1 = dot(cross(e1, e2), n),
                 c2 = dot(cross(e2, e3), n), c3 = dot(cross(e3, e0), n);
    return c0 > 0.0 && c1 > 0.0 && c2 > 0.0 && c3 > 0.0;
}

/// Pair adjacent triangles back into quads. The voxel extractor's `quad`
/// helper emits two triangles per surface-nets quad, so the extraction
/// output is all triangles even where the surface is flat: pairing is
/// what makes the retopology quad-dominant instead of just a re-extraction.
///
/// Two triangles sharing an edge (u, v) pair into the quad (u, q, v, p),
/// where p is the third vertex of the triangle holding the directed edge
/// u -> v and q the third vertex of the triangle holding v -> u. That
/// order is the quad's boundary (u -> q, q -> v, v -> p, p -> u), so the
/// fan triangulation reproduces both triangles exactly, with their
/// original winding. A pair is formed only when the quad is near-planar
/// (4th-vertex plane distance / mean edge <= max_planarity) and convex;
/// a warped or non-convex pair stays two triangles. Edges are visited in
/// sorted order and a triangle pairs at most once, so the result is
/// deterministic. Returns the number of quads formed, and the worst
/// planarity among them.
int pair_triangles_to_quads(Mesh& m, double max_planarity, double& max_formed) {
    max_formed = 0.0;
    // Directed edge (a -> b) -> (triangle index, third vertex).
    std::unordered_map<uint64_t, std::pair<int, uint32_t>> dir_edge;
    auto key = [](uint32_t a, uint32_t b) {
        return (static_cast<uint64_t>(a) << 32) | b;
    };
    std::vector<int> tri_of_face(m.faces.size(), -1);
    int ntri = 0;
    for (size_t fi = 0; fi < m.faces.size(); ++fi) {
        const Face& f = m.faces[fi];
        if (f.v.size() != 3) continue;
        tri_of_face[fi] = ntri++;
        for (int e = 0; e < 3; ++e) {
            const uint32_t a = f.v[static_cast<size_t>(e)];
            const uint32_t b = f.v[static_cast<size_t>((e + 1) % 3)];
            const uint32_t c = f.v[static_cast<size_t>((e + 2) % 3)];
            dir_edge[key(a, b)] = {tri_of_face[fi], c};
        }
    }
    // Undirected edges in sorted order, for a deterministic greedy pass.
    std::vector<std::pair<uint32_t, uint32_t>> edges;
    edges.reserve(dir_edge.size());
    for (const auto& kv : dir_edge) {
        const uint32_t a = static_cast<uint32_t>(kv.first >> 32);
        const uint32_t b = static_cast<uint32_t>(kv.first & 0xffffffffu);
        if (a < b) edges.emplace_back(a, b);
    }
    std::sort(edges.begin(), edges.end());
    std::vector<char> paired(ntri, 0);
    std::vector<Face> quads;
    int formed = 0;
    for (const auto& e : edges) {
        const uint32_t u = e.first, v = e.second;
        auto it_uv = dir_edge.find(key(u, v));
        auto it_vu = dir_edge.find(key(v, u));
        if (it_uv == dir_edge.end() || it_vu == dir_edge.end()) continue;
        const int t1 = it_uv->second.first, t2 = it_vu->second.first;
        if (paired[static_cast<size_t>(t1)] || paired[static_cast<size_t>(t2)]) continue;
        const uint32_t p = it_uv->second.second;
        const uint32_t q = it_vu->second.second;
        if (p == q) continue;
        const Face quad{{u, q, v, p}};
        // Both source triangles must be non-degenerate, and the quad
        // near-planar and convex, or the pair is not formed.
        const auto tri_area = [&](uint32_t a, uint32_t b, uint32_t c) {
            return 0.5 * length(cross(m.positions[b] - m.positions[a],
                                      m.positions[c] - m.positions[a]));
        };
        if (tri_area(u, v, p) <= 1e-12 || tri_area(v, u, q) <= 1e-12) continue;
        const double pl = quad_planarity(m, quad);
        if (pl > max_planarity) continue;
        if (!quad_convex(m, quad)) continue;
        paired[static_cast<size_t>(t1)] = 1;
        paired[static_cast<size_t>(t2)] = 1;
        max_formed = std::max(max_formed, pl);
        quads.push_back(quad);
        ++formed;
    }
    if (formed == 0) return 0;
    // Remove the paired triangles' faces (by triangle index) and append
    // the quads. Non-triangle faces pass through untouched.
    std::vector<Face> out;
    out.reserve(m.faces.size());
    for (size_t fi = 0; fi < m.faces.size(); ++fi) {
        if (tri_of_face[fi] >= 0 && paired[static_cast<size_t>(tri_of_face[fi])]) continue;
        out.push_back(m.faces[fi]);
    }
    for (const Face& q : quads) out.push_back(q);
    m.faces = std::move(out);
    return formed;
}

/// Two Jacobi iterations of Laplacian smoothing (factor 0.5), each vertex
/// projected back onto the source surface afterwards. Topology never
/// changes, so watertightness cannot break; the projection is what keeps
/// the volume from drifting while the smoothing improves triangle shape.
void relax_onto_surface(Mesh& m, const Mesh& source) {
    const size_t nv = m.positions.size();
    std::vector<std::vector<uint32_t>> adj(nv);
    for (const Face& f : m.faces) {
        for (size_t t = 0; t < f.v.size(); ++t) {
            const uint32_t a = f.v[t], b = f.v[(t + 1) % f.v.size()];
            if (a < nv && b < nv && a != b) {
                adj[a].push_back(b);
                adj[b].push_back(a);
            }
        }
    }
    for (auto& list : adj) {
        std::sort(list.begin(), list.end());
        list.erase(std::unique(list.begin(), list.end()), list.end());
    }
    TriGrid grid;
    grid.build(source);
    std::vector<Vec3> next(nv);
    for (int iter = 0; iter < 2; ++iter) {
        for (size_t i = 0; i < nv; ++i) {
            if (adj[i].empty()) {
                next[i] = m.positions[i];
                continue;
            }
            Vec3 avg{0, 0, 0};
            for (uint32_t nb : adj[i]) avg += m.positions[nb];
            avg = avg / static_cast<float>(adj[i].size());
            next[i] = m.positions[i] + (avg - m.positions[i]) * 0.5f;
        }
        for (size_t i = 0; i < nv; ++i) next[i] = grid.closest(next[i]);
        m.positions = next;
    }
    mesh_sync_render(m);
}

}  // namespace

double worst_triangle_aspect(const Mesh& m) {
    double worst = 0.0;
    for (const Face& f : m.faces) {
        if (f.v.size() < 3) continue;
        for (size_t t = 1; t + 1 < f.v.size(); ++t) {
            const Vec3& a = m.positions[f.v[0]];
            const Vec3& b = m.positions[f.v[t]];
            const Vec3& c = m.positions[f.v[t + 1]];
            const double e0 = length(b - a), e1 = length(c - b), e2 = length(a - c);
            const double lo = std::min({e0, e1, e2});
            const double hi = std::max({e0, e1, e2});
            if (lo < 1e-12) continue;  // degenerate: counted elsewhere
            worst = std::max(worst, hi / lo);
        }
    }
    return worst;
}

bool retopo_mesh(const Mesh& in, Mesh& out, long long target, double max_planarity,
                 RetopoReport& rep) {
    rep = RetopoReport{};
    rep.faces_target = target;
    if (in.faces.empty()) {
        rep.error = "the mesh has no faces";
        return false;
    }
    if (target < 8) {
        rep.error = "target must be at least 8 triangles, got " + std::to_string(target);
        return false;
    }
    if (!(max_planarity > 0.0) || max_planarity > 0.5) {
        rep.error = "max_planarity must be in (0, 0.5]";
        return false;
    }
    const MeshStats in_stats = mesh_stats(in);
    rep.faces_before = in_stats.faces;
    rep.volume_before = std::abs(in_stats.signed_volume);
    if (!in_stats.watertight() || in_stats.non_finite > 0) {
        rep.error = "the input is not a closed surface: " +
                    std::to_string(in_stats.boundary_edges) + " boundary edges, " +
                    std::to_string(in_stats.nonmanifold_edges) +
                    " non-manifold edges, " + std::to_string(in_stats.non_finite) +
                    " non-finite vertices";
        return false;
    }

    // Face count rises monotonically with resolution, so a bisection finds
    // the closest setting; the search is bounded to 7 steps so a large mesh
    // cannot make this unbounded. The count compared is the triangulated
    // count (mesh_stats), because the target is in triangles and a
    // surface-nets face is usually a quad.
    Mesh best;
    int best_res = 0;
    long long best_err = -1;
    int lo = 6, hi = 192;
    for (int step = 0; step < 7 && lo <= hi; ++step) {
        const int mid = (lo + hi) / 2;
        Mesh probe;
        if (!remesh_mesh(in, probe, mid)) break;
        const long long tris = mesh_stats(probe).faces;
        const long long err = std::llabs(tris - target);
        // Keep the best probe seen, not the last: the bisection's final
        // step can land further from the target than an earlier one.
        if (best_err < 0 || err < best_err) {
            best = std::move(probe);
            best_res = mid;
            best_err = err;
        }
        if (best_err == 0) break;
        if (tris < target) lo = mid + 1;
        else hi = mid - 1;
    }
    if (best.faces.empty()) {
        rep.error = "could not extract a surface. The input must be a closed surface.";
        return false;
    }
    rep.resolution = best_res;
    rep.worst_aspect_before = worst_triangle_aspect(best);

    // Triangle pairing into quads, then relaxation. Pairing does not
    // change the triangulated count; relaxation moves positions only.
    // Neither changes the topology, so watertightness cannot break here.
    double max_formed = 0.0;
    const int quads_formed = pair_triangles_to_quads(best, max_planarity, max_formed);
    rep.quads_paired = quads_formed;
    rep.max_planarity_after = max_formed;
    relax_onto_surface(best, in);

    best.name = in.name;
    mesh_sync_render(best);
    const MeshStats ms = mesh_stats(best);
    rep.tris_after = ms.faces;
    rep.volume_after = std::abs(ms.signed_volume);
    rep.volume_error_pct = rep.volume_before > 0.0
                               ? std::abs(rep.volume_after - rep.volume_before) /
                                     rep.volume_before * 100.0
                               : 0.0;
    rep.boundary_edges = ms.boundary_edges;
    rep.nonmanifold_edges = ms.nonmanifold_edges;
    rep.degenerate_faces = ms.degenerate_faces;
    rep.watertight = ms.watertight() && ms.non_finite == 0;
    rep.worst_aspect_after = worst_triangle_aspect(best);
    for (const Face& f : best.faces)
        if (f.v.size() == 4) ++rep.quads_after;
    const long long tris = rep.tris_after - 2 * rep.quads_after;
    rep.quad_ratio = (rep.quads_after + tris) > 0
                         ? static_cast<double>(rep.quads_after) /
                               static_cast<double>(rep.quads_after + tris)
                         : 0.0;
    if (!rep.watertight) {
        rep.error = "retopology produced a mesh that is not watertight: " +
                    std::to_string(rep.boundary_edges) + " boundary and " +
                    std::to_string(rep.nonmanifold_edges) + " non-manifold edges";
        return false;
    }
    out = std::move(best);
    rep.ok = true;
    return true;
}

}  // namespace kiln
