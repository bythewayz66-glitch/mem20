// Sculpt brushes: grab / smooth / inflate. See sculpt.hpp.

#include "sculpt.hpp"

#include <algorithm>
#include <cmath>
#include <vector>

namespace kiln {
namespace {

/// Brush falloff: 1 at the centre, 0 at the radius, C1 at the boundary.
float falloff(float d, float radius) {
    const float t = 1.0f - (d / radius) * (d / radius);
    return t * t;
}

/// Recompute the stored corner normals after the positions moved, so the
/// render mesh does not keep normals that belong to the old shape. UVs are
/// untouched. A smooth mesh gets per-position vertex normals; a flat mesh
/// gets per-face normals. A corner array that no longer lines up with the
/// triangulated faces is dropped by mesh_sync_render anyway, so this only
/// touches arrays that are still valid.
void refresh_corner_normals(Mesh& m) {
    size_t tri_total = 0;
    for (const Face& f : m.faces)
        if (f.v.size() >= 3) tri_total += f.v.size() - 2;
    if (m.corner_attr.size() != tri_total * 3) return;
    const std::vector<Vec3> vn = m.smooth ? vertex_normals(m) : std::vector<Vec3>{};
    size_t tri_index = 0;
    for (int fi = 0; fi < static_cast<int>(m.faces.size()); ++fi) {
        const Face& f = m.faces[fi];
        if (f.v.size() < 3) continue;
        const Vec3 fn = face_normal(m, fi);
        for (size_t i = 1; i + 1 < f.v.size(); ++i) {
            const uint32_t tri[3] = {f.v[0], f.v[i], f.v[i + 1]};
            for (int k = 0; k < 3; ++k) {
                Vec3 n = fn;
                if (m.smooth && tri[k] < vn.size()) n = vn[tri[k]];
                m.corner_attr[tri_index * 3 + static_cast<size_t>(k)].n = n;
            }
            ++tri_index;
        }
    }
}

}  // namespace

bool sculpt_mesh(Mesh& m, const std::string& brush, Vec3 center, float radius,
                 float strength, Vec3 direction, int iterations, SculptReport& rep) {
    rep = SculptReport{};
    if (m.positions.empty()) {
        rep.error = "the mesh has no vertices";
        return false;
    }
    if (brush != "grab" && brush != "smooth" && brush != "inflate") {
        rep.error = "unknown brush '" + brush + "'; known: grab, smooth, inflate";
        return false;
    }
    if (!(radius > 0.0f) || !std::isfinite(radius)) {
        rep.error = "radius must be positive, got " + std::to_string(radius);
        return false;
    }
    if (brush == "smooth") {
        if (!(strength > 0.0f) || strength > 1.0f) {
            rep.error = "smooth strength must be in (0, 1], got " + std::to_string(strength);
            return false;
        }
        if (iterations < 1 || iterations > 8) {
            rep.error = "smooth iterations must be 1..8, got " + std::to_string(iterations);
            return false;
        }
    } else if (!std::isfinite(strength)) {
        rep.error = "strength must be finite, got " + std::to_string(strength);
        return false;
    }
    Vec3 dir{0, 0, 0};
    if (brush == "grab") {
        if (length(direction) < 1e-9f) {
            rep.error = "grab needs a non-zero direction";
            return false;
        }
        dir = normalize(direction);
    }

    const std::vector<Vec3> before = m.positions;
    std::vector<Vec3> normals;
    if (brush == "inflate") {
        mesh_sync_render(m);
        normals = vertex_normals(m);
        if (normals.size() != m.positions.size()) {
            rep.error = "could not compute vertex normals";
            return false;
        }
    }

    // Which vertices the brush touches, with their falloff weight. The
    // weight is computed once from the original positions, so a grab that
    // moves a vertex does not change whether it is in the brush.
    std::vector<float> weight(m.positions.size(), 0.0f);
    for (size_t i = 0; i < m.positions.size(); ++i) {
        const float d = length(m.positions[i] - center);
        if (d < radius) weight[i] = falloff(d, radius);
    }

    if (brush == "grab") {
        for (size_t i = 0; i < m.positions.size(); ++i)
            if (weight[i] > 0.0f) m.positions[i] = m.positions[i] + dir * (strength * weight[i]);
    } else if (brush == "inflate") {
        for (size_t i = 0; i < m.positions.size(); ++i)
            if (weight[i] > 0.0f)
                m.positions[i] = m.positions[i] + normals[i] * (strength * weight[i]);
    } else {
        // Smooth: face-adjacency lists in deterministic (sorted) order,
        // Jacobi passes on a snapshot so the result does not depend on
        // vertex order.
        std::vector<std::vector<uint32_t>> adj(m.positions.size());
        for (const Face& f : m.faces) {
            for (size_t t = 0; t < f.v.size(); ++t) {
                const uint32_t a = f.v[t], b = f.v[(t + 1) % f.v.size()];
                if (a < m.positions.size() && b < m.positions.size() && a != b) {
                    adj[a].push_back(b);
                    adj[b].push_back(a);
                }
            }
        }
        for (auto& list : adj) {
            std::sort(list.begin(), list.end());
            list.erase(std::unique(list.begin(), list.end()), list.end());
        }
        std::vector<Vec3> cur = m.positions, next = m.positions;
        for (int it = 0; it < iterations; ++it) {
            for (size_t i = 0; i < cur.size(); ++i) {
                if (weight[i] <= 0.0f || adj[i].empty()) {
                    next[i] = cur[i];
                    continue;
                }
                Vec3 avg{0, 0, 0};
                for (uint32_t nb : adj[i]) avg += cur[nb];
                avg = avg / static_cast<float>(adj[i].size());
                next[i] = cur[i] + (avg - cur[i]) * (strength * weight[i]);
            }
            cur.swap(next);
        }
        m.positions = cur;
    }

    double max_disp = 0.0, sum_disp = 0.0;
    int affected = 0;
    for (size_t i = 0; i < m.positions.size(); ++i) {
        if (weight[i] <= 0.0f) continue;
        const Vec3 p = m.positions[i];
        if (!std::isfinite(p.x) || !std::isfinite(p.y) || !std::isfinite(p.z)) {
            m.positions = before;
            rep.error = "sculpt produced a non-finite vertex; the mesh is unchanged";
            return false;
        }
        const double d = length(p - before[i]);
        max_disp = std::max(max_disp, d);
        sum_disp += d;
        ++affected;
    }
    rep.affected = affected;
    rep.max_displacement = max_disp;
    rep.mean_displacement = affected > 0 ? sum_disp / affected : 0.0;

    refresh_corner_normals(m);
    mesh_sync_render(m);
    const MeshStats ms = mesh_stats(m);
    rep.boundary_edges = ms.boundary_edges;
    rep.nonmanifold_edges = ms.nonmanifold_edges;
    // Reported, not enforced: a sculpt only moves positions, so an open
    // mesh stays open and a closed one stays closed; the caller decides
    // whether that matters. Non-finite vertices were already refused above.
    rep.watertight = ms.watertight() && ms.non_finite == 0;
    rep.ok = true;
    return true;
}

}  // namespace kiln
