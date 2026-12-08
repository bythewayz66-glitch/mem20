#include "unwrap.hpp"

#include "texture.hpp"

#include <algorithm>
#include <cmath>
#include <map>
#include <queue>
#include <set>
#include <stb_image_write.h>

namespace kiln {
namespace {

using EdgeKey = std::pair<uint32_t, uint32_t>;

EdgeKey key_of(Edge e) { return {e.a, e.b}; }

/// Every mesh edge with the faces that use it. An edge with one face is a
/// boundary edge; with two it joins two faces; with more the mesh is
/// non-manifold there and no chart walk crosses it.
std::map<EdgeKey, std::vector<int>> edge_faces(const Mesh& m) {
    std::map<EdgeKey, std::vector<int>> out;
    for (int fi = 0; fi < static_cast<int>(m.faces.size()); ++fi) {
        const Face& f = m.faces[fi];
        for (size_t k = 0; k < f.v.size(); ++k) {
            const uint32_t a = f.v[k], b = f.v[(k + 1) % f.v.size()];
            if (a == b) continue;
            out[key_of(make_edge(a, b))].push_back(fi);
        }
    }
    return out;
}

/// Number of triangulated faces in the mesh, in fan order.
size_t tri_total(const Mesh& m) {
    size_t n = 0;
    for (const Face& f : m.faces)
        if (f.v.size() >= 3) n += f.v.size() - 2;
    return n;
}

double tri_area_3d(Vec3 a, Vec3 b, Vec3 c) {
    return 0.5 * static_cast<double>(length(cross(b - a, c - a)));
}

/// Signed UV area of a triangle: positive when the UV winding matches the
/// 3D winding, negative when the triangle is flipped in UV space.
double tri_area_uv(Vec2 a, Vec2 b, Vec2 c) {
    return 0.5 * (static_cast<double>(b.x - a.x) * static_cast<double>(c.y - a.y) -
                  static_cast<double>(c.x - a.x) * static_cast<double>(b.y - a.y));
}

/// Barycentric coordinates of `p` in the 2D triangle (a, b, c). False when
/// the triangle is degenerate in UV space.
bool barycentric_uv(Vec2 p, Vec2 a, Vec2 b, Vec2 c, double& w0, double& w1, double& w2) {
    const double d = static_cast<double>(b.x - a.x) * static_cast<double>(c.y - a.y) -
                     static_cast<double>(c.x - a.x) * static_cast<double>(b.y - a.y);
    if (std::fabs(d) < 1e-18) return false;
    const double px = static_cast<double>(p.x) - a.x, py = static_cast<double>(p.y) - a.y;
    w1 = (px * static_cast<double>(c.y - a.y) - py * static_cast<double>(c.x - a.x)) / d;
    w2 = (static_cast<double>(b.x - a.x) * py - static_cast<double>(b.y - a.y) * px) / d;
    w0 = 1.0 - w1 - w2;
    return true;
}

/// The UV seams the mesh already carries: an interior edge is a seam when
/// the two faces sharing it assign different UVs to a shared vertex. This
/// is the definition uv_quality uses, so a report on unwrapped UVs finds
/// exactly the seams the unwrap stored.
std::vector<Edge> uv_seams_from_uvs(const Mesh& m, const std::vector<UvTri>& tris) {
    // (face, vertex) -> UV, from the corner UVs.
    std::map<std::pair<int, uint32_t>, Vec2> at;
    for (const UvTri& t : tris)
        for (int c = 0; c < 3; ++c) at[{t.face, t.v[c]}] = t.uv[c];
    std::vector<Edge> seams;
    for (const auto& kv : edge_faces(m)) {
        if (kv.second.size() != 2) continue;
        const int f0 = kv.second[0], f1 = kv.second[1];
        bool seam = false;
        for (uint32_t v : {kv.first.first, kv.first.second}) {
            auto i0 = at.find({f0, v}), i1 = at.find({f1, v});
            if (i0 == at.end() || i1 == at.end()) continue;
            if (std::fabs(i0->second.x - i1->second.x) > 1e-6f ||
                std::fabs(i0->second.y - i1->second.y) > 1e-6f) {
                seam = true;
            }
        }
        if (seam) seams.push_back(make_edge(kv.first.first, kv.first.second));
    }
    return seams;
}

/// One chart's measured quality. `face_tris` maps face index -> the UV
/// triangles of that face, so a chart's faces are looked up, not scanned.
UvChartMetrics chart_metrics(const std::vector<UvTri>& tris,
                             const std::map<int, std::vector<int>>& face_tris,
                             const std::vector<int>& chart_faces, int chart_id) {
    UvChartMetrics r;
    r.chart = chart_id;
    double area3_total = 0.0, uv_area_total = 0.0;
    double stretch_num = 0.0;  // area-weighted sum of log(stretch)^2
    double conformal_num = 0.0;
    double conformal_area = 0.0;  // 3D area of the triangles that got a ratio
    // Overlap grid over the chart's UV bbox.
    double minu = 1e30, minv = 1e30, maxu = -1e30, maxv = -1e30;
    for (int fi : chart_faces) {
        auto it = face_tris.find(fi);
        if (it == face_tris.end()) continue;
        for (int ti : it->second) {
            const UvTri& t = tris[static_cast<size_t>(ti)];
            for (int c = 0; c < 3; ++c) {
                minu = std::min(minu, static_cast<double>(t.uv[c].x));
                minv = std::min(minv, static_cast<double>(t.uv[c].y));
                maxu = std::max(maxu, static_cast<double>(t.uv[c].x));
                maxv = std::max(maxv, static_cast<double>(t.uv[c].y));
            }
        }
    }
    int ntris = 0;
    for (int fi : chart_faces) {
        auto it = face_tris.find(fi);
        if (it == face_tris.end()) continue;
        ntris += static_cast<int>(it->second.size());
    }
    r.triangles = ntris;
    const int res = std::max(32, std::min(192, static_cast<int>(std::sqrt(ntris) * 4)));
    const double cw = (maxu - minu) > 1e-12 ? (maxu - minu) / res : 1.0;
    const double ch = (maxv - minv) > 1e-12 ? (maxv - minv) / res : 1.0;
    std::vector<int> owner(static_cast<size_t>(res) * res, -1);
    std::vector<char> overlapped(static_cast<size_t>(res) * res, 0);
    int claimed = 0;
    std::set<uint32_t> verts;
    for (int fi : chart_faces) {
        auto it = face_tris.find(fi);
        if (it == face_tris.end()) continue;
        for (int ti : it->second) {
            const UvTri& t = tris[static_cast<size_t>(ti)];
            for (int c = 0; c < 3; ++c) verts.insert(t.v[c]);
            const double a3 = tri_area_3d(t.p[0], t.p[1], t.p[2]);
            const double auv = tri_area_uv(t.uv[0], t.uv[1], t.uv[2]);
            if (auv < 0) r.flipped++;
            if (std::fabs(auv) <= 1e-14) r.degenerate_uv++;
            area3_total += a3;
            uv_area_total += std::fabs(auv);
            // Jacobian of the map local-2D -> UV, from the triangle's own
            // local coordinates, so the conformal ratio is measured in the
            // triangle's own plane rather than in a world axis.
            const Vec3 e1 = t.p[1] - t.p[0];
            const double L = static_cast<double>(length(e1));
            if (L > 1e-12 && a3 > 1e-14) {
                const Vec3 n1 = e1 / static_cast<float>(L);
                const Vec3 e2 = t.p[2] - t.p[0];
                const double a = static_cast<double>(dot(e2, n1));
                const double b = static_cast<double>(
                    length(e2 - n1 * static_cast<float>(a)));
                if (b > 1e-12) {
                    // J = [U1-U0, U2-U0] * [[b, -a], [0, L]] / (L*b)
                    const double du1x = t.uv[1].x - t.uv[0].x, du1y = t.uv[1].y - t.uv[0].y;
                    const double du2x = t.uv[2].x - t.uv[0].x, du2y = t.uv[2].y - t.uv[0].y;
                    const double inv = 1.0 / (L * b);
                    const double j00 = (du1x * b) * inv, j01 = (-du1x * a + du2x * L) * inv;
                    const double j10 = (du1y * b) * inv, j11 = (-du1y * a + du2y * L) * inv;
                    // Singular values from the eigenvalues of J^T J.
                    const double A = j00 * j00 + j10 * j10;
                    const double B = j00 * j01 + j10 * j11;
                    const double C = j01 * j01 + j11 * j11;
                    const double tr = A + C;
                    const double det = A * C - B * B;
                    const double disc = std::max(0.0, tr * tr / 4.0 - det);
                    const double lmax = tr / 2.0 + std::sqrt(disc);
                    const double lmin = std::max(0.0, tr / 2.0 - std::sqrt(disc));
                    if (lmin > 1e-24) {
                        const double ratio = std::sqrt(lmax / lmin);
                        conformal_num += ratio * a3;
                        conformal_area += a3;
                        r.max_conformal = std::max(r.max_conformal, ratio);
                    }
                }
            }
            // Overlap: mark the grid cells whose centre falls in this UV
            // triangle; a cell claimed by a second triangle is overlap.
            if (std::fabs(auv) > 1e-14) {
                double tu0 = t.uv[0].x, tu1 = t.uv[0].x, tv0 = t.uv[0].y, tv1 = t.uv[0].y;
                for (int c = 1; c < 3; ++c) {
                    tu0 = std::min(tu0, static_cast<double>(t.uv[c].x));
                    tu1 = std::max(tu1, static_cast<double>(t.uv[c].x));
                    tv0 = std::min(tv0, static_cast<double>(t.uv[c].y));
                    tv1 = std::max(tv1, static_cast<double>(t.uv[c].y));
                }
                const int cx0 = std::max(0, static_cast<int>((tu0 - minu) / cw));
                const int cx1 = std::min(res - 1, static_cast<int>((tu1 - minu) / cw));
                const int cy0 = std::max(0, static_cast<int>((tv0 - minv) / ch));
                const int cy1 = std::min(res - 1, static_cast<int>((tv1 - minv) / ch));
                for (int cy = cy0; cy <= cy1; ++cy) {
                    for (int cx = cx0; cx <= cx1; ++cx) {
                        const Vec2 centre{static_cast<float>(minu + (cx + 0.5) * cw),
                                          static_cast<float>(minv + (cy + 0.5) * ch)};
                        double w0, w1, w2;
                        if (!barycentric_uv(centre, t.uv[0], t.uv[1], t.uv[2], w0, w1, w2))
                            continue;
                        if (w0 < -1e-9 || w1 < -1e-9 || w2 < -1e-9) continue;
                        const size_t cell = static_cast<size_t>(cy) * res + cx;
                        if (owner[cell] < 0) {
                            owner[cell] = ti;
                            claimed++;
                        } else if (owner[cell] != ti) {
                            overlapped[cell] = 1;
                        }
                    }
                }
            }
        }
    }
    r.verts = static_cast<int>(verts.size());
    r.uv_area = uv_area_total;
    if (area3_total > 1e-14 && uv_area_total > 1e-14) {
        const double s_mean = uv_area_total / area3_total;
        // Second pass for the stretch moments, now that the mean is known.
        for (int fi : chart_faces) {
            auto it = face_tris.find(fi);
            if (it == face_tris.end()) continue;
            for (int ti : it->second) {
                const UvTri& t = tris[static_cast<size_t>(ti)];
                const double a3 = tri_area_3d(t.p[0], t.p[1], t.p[2]);
                const double auv = std::fabs(tri_area_uv(t.uv[0], t.uv[1], t.uv[2]));
                if (a3 <= 1e-14 || auv <= 1e-14) continue;
                const double ls = std::log((auv / a3) / s_mean);
                stretch_num += ls * ls * a3;
                r.max_log_stretch = std::max(r.max_log_stretch, std::fabs(ls));
            }
        }
        r.rms_log_stretch = std::sqrt(stretch_num / area3_total);
    }
    if (conformal_area > 1e-14) r.mean_conformal = conformal_num / conformal_area;
    int over = 0;
    for (char o : overlapped)
        if (o) over++;
    r.overlap_fraction = claimed > 0 ? static_cast<double>(over) / claimed : 0.0;
    return r;
}

}  // namespace

std::vector<UvTri> mesh_uv_triangles(const Mesh& m) {
    const size_t total = tri_total(m);
    if (total == 0 || m.corner_attr.size() != total * 3) return {};
    std::vector<UvTri> out;
    out.reserve(total);
    size_t ti = 0;
    for (int fi = 0; fi < static_cast<int>(m.faces.size()); ++fi) {
        const Face& f = m.faces[fi];
        if (f.v.size() < 3) continue;
        for (size_t k = 1; k + 1 < f.v.size(); ++k) {
            UvTri t;
            t.face = fi;
            t.tri = static_cast<int>(ti);
            const uint32_t v[3] = {f.v[0], f.v[k], f.v[k + 1]};
            for (int c = 0; c < 3; ++c) {
                t.v[c] = v[c];
                t.p[c] = m.positions[v[c]];
                t.uv[c] = m.corner_attr[ti * 3 + c].uv;
            }
            out.push_back(t);
            ++ti;
        }
    }
    return out;
}

std::vector<std::vector<int>> uv_charts(const Mesh& m, const std::vector<Edge>& seams) {
    std::set<EdgeKey> seam_set;
    for (const Edge& e : seams) seam_set.insert(key_of(e));
    const auto ef = edge_faces(m);
    std::vector<std::vector<int>> adj(m.faces.size());
    for (const auto& kv : ef) {
        if (seam_set.count(kv.first)) continue;
        if (kv.second.size() != 2) continue;
        adj[static_cast<size_t>(kv.second[0])].push_back(kv.second[1]);
        adj[static_cast<size_t>(kv.second[1])].push_back(kv.second[0]);
    }
    std::vector<char> seen(m.faces.size(), 0);
    std::vector<std::vector<int>> charts;
    for (int fi = 0; fi < static_cast<int>(m.faces.size()); ++fi) {
        if (m.faces[static_cast<size_t>(fi)].v.size() < 3 || seen[static_cast<size_t>(fi)])
            continue;
        std::vector<int> chart;
        std::queue<int> q;
        q.push(fi);
        seen[static_cast<size_t>(fi)] = 1;
        while (!q.empty()) {
            const int cur = q.front();
            q.pop();
            chart.push_back(cur);
            for (int nb : adj[static_cast<size_t>(cur)]) {
                if (!seen[static_cast<size_t>(nb)]) {
                    seen[static_cast<size_t>(nb)] = 1;
                    q.push(nb);
                }
            }
        }
        charts.push_back(std::move(chart));
    }
    return charts;
}

UvQuality uv_quality(const Mesh& m) {
    UvQuality q;
    if (!m.has_uv) {
        q.error = "mesh has no UVs";
        return q;
    }
    const std::vector<UvTri> tris = mesh_uv_triangles(m);
    if (tris.empty()) {
        q.error = "mesh has no usable UV triangles (corner attributes do not match the faces)";
        return q;
    }
    const std::vector<Edge> seams = uv_seams_from_uvs(m, tris);
    const std::vector<std::vector<int>> charts = uv_charts(m, seams);
    std::map<int, std::vector<int>> face_tris;
    for (const UvTri& t : tris) face_tris[t.face].push_back(t.tri);
    double area3_total = 0.0, uv_total = 0.0, over_w = 0.0;
    for (size_t ci = 0; ci < charts.size(); ++ci) {
        UvChartMetrics cm = chart_metrics(tris, face_tris, charts[ci], static_cast<int>(ci));
        q.triangles += cm.triangles;
        q.flipped += cm.flipped;
        q.degenerate_uv += cm.degenerate_uv;
        double ca3 = 0.0;
        for (int fi : charts[ci]) {
            auto it = face_tris.find(fi);
            if (it == face_tris.end()) continue;
            for (int ti : it->second) {
                const UvTri& t = tris[static_cast<size_t>(ti)];
                ca3 += tri_area_3d(t.p[0], t.p[1], t.p[2]);
            }
        }
        area3_total += ca3;
        uv_total += cm.uv_area;
        over_w += cm.overlap_fraction * cm.uv_area;
        q.mean_rms_log_stretch += cm.rms_log_stretch * ca3;
        q.mean_conformal += cm.mean_conformal * ca3;
        q.charts.push_back(cm);
    }
    // Totals are area-weighted means of the chart rows: the stretch and
    // conformal means by 3D area, the overlap fraction by UV area.
    q.overlap_fraction = uv_total > 1e-14 ? over_w / uv_total : 0.0;
    if (area3_total > 1e-14) {
        q.mean_rms_log_stretch /= area3_total;
        q.mean_conformal /= area3_total;
    }
    q.ok = true;
    return q;
}

std::vector<Edge> auto_uv_seams(const Mesh& m) {
    const auto ef = edge_faces(m);
    // Dual adjacency: face -> (neighbour face, shared edge key).
    std::vector<std::vector<std::pair<int, EdgeKey>>> adj(m.faces.size());
    for (const auto& kv : ef) {
        if (kv.second.size() != 2) continue;
        const int f0 = kv.second[0], f1 = kv.second[1];
        adj[static_cast<size_t>(f0)].push_back({f1, kv.first});
        adj[static_cast<size_t>(f1)].push_back({f0, kv.first});
    }
    std::set<EdgeKey> tree_edges;
    std::vector<char> seen(m.faces.size(), 0);
    for (int start = 0; start < static_cast<int>(m.faces.size()); ++start) {
        if (m.faces[static_cast<size_t>(start)].v.size() < 3 ||
            seen[static_cast<size_t>(start)])
            continue;
        std::queue<int> q;
        q.push(start);
        seen[static_cast<size_t>(start)] = 1;
        while (!q.empty()) {
            const int cur = q.front();
            q.pop();
            for (const auto& nb : adj[static_cast<size_t>(cur)]) {
                if (seen[static_cast<size_t>(nb.first)]) continue;
                seen[static_cast<size_t>(nb.first)] = 1;
                tree_edges.insert(nb.second);
                q.push(nb.first);
            }
        }
    }
    std::vector<Edge> seams;
    for (const auto& kv : ef) {
        if (kv.second.size() != 2) continue;  // boundary edges are cuts already
        if (!tree_edges.count(kv.first))
            seams.push_back(make_edge(kv.first.first, kv.first.second));
    }
    std::sort(seams.begin(), seams.end(), [](Edge a, Edge b) {
        return a.a < b.a || (a.a == b.a && a.b < b.b);
    });
    return seams;
}

// ---------------------------------------------------------------------------
// LSCM solve for one chart.
//
// The conformal energy is a sum of squared linear forms, one pair per
// triangle: with the triangle's local coordinates (0,0), (L,0), (a,b) and
// s = sqrt(2*L*b), the two rows are
//   row0: cu = (-b, b, 0)/s,   cv = (L-a, a, -L)/s
//   row1: cu = (a-L, -a, L)/s, cv = (-b, b, 0)/s
// so minimising ||A x||^2 over the free vertices is the normal-equation
// system A^T A x = -A^T A_pinned x_pinned, solved by preconditioned
// conjugate gradients with a matrix-free product (A and A^T applied on the
// fly, no sparse matrix assembled) and a Jacobi preconditioner from the
// diagonal of A^T A.
// ---------------------------------------------------------------------------

struct LscmTri {
    int idx[3];          // local vertex indices
    double cu[2][3];     // u coefficients, one row per energy condition
    double cv[2][3];     // v coefficients
    double lx[3], ly[3]; // local 2D coordinates (kept for the pin fallback)
};

struct LscmChart {
    std::vector<int> faces;
    // (face, global vertex) -> local vertex. Corners are welded only
    // across non-seam edges: the same geometric vertex gets a different
    // local vertex on each side of a seam, which is what a cut IS. Solving
    // with one UV per geometric vertex instead forces the map continuous
    // across the seam, so the chart behaves as a closed surface, the area
    // term of the LSCM energy vanishes identically (Stokes: no boundary),
    // and the minimiser collapses to a line (v = 0, u harmonic). That
    // collapse is what the first build of this solver produced on every
    // closed mesh, and the split is what fixes it.
    std::map<std::pair<int, uint32_t>, int> corner_local;
    std::vector<uint32_t> verts;  // local index -> a global vertex using it
    std::vector<LscmTri> tris;
    std::vector<std::vector<int>> adj;  // local vertex adjacency
};

bool build_lscm_chart(const Mesh& m, const std::vector<int>& faces,
                      const std::set<EdgeKey>& seam_set, LscmChart& ch, std::string& err) {
    ch.faces = faces;
    // Union-find over (face, vertex) incidences: two incidences of the same
    // vertex weld when their faces share a non-seam edge.
    std::map<std::pair<int, uint32_t>, int> node_of;
    std::vector<std::pair<int, uint32_t>> nodes;
    for (int fi : faces) {
        const Face& f = m.faces[static_cast<size_t>(fi)];
        for (uint32_t v : f.v) {
            const auto key = std::make_pair(fi, v);
            if (!node_of.count(key)) {
                node_of[key] = static_cast<int>(nodes.size());
                nodes.push_back(key);
            }
        }
    }
    std::vector<int> parent(nodes.size());
    for (size_t i = 0; i < parent.size(); ++i) parent[i] = static_cast<int>(i);
    std::function<int(int)> find = [&](int x) {
        while (parent[static_cast<size_t>(x)] != x) {
            parent[static_cast<size_t>(x)] = parent[static_cast<size_t>(parent[static_cast<size_t>(x)])];
            x = parent[static_cast<size_t>(x)];
        }
        return x;
    };
    auto unite = [&](int a, int b) {
        a = find(a);
        b = find(b);
        if (a != b) parent[static_cast<size_t>(a)] = b;
    };
    std::set<int> in_chart(faces.begin(), faces.end());
    for (const auto& kv : edge_faces(m)) {
        if (kv.second.size() != 2) continue;
        if (!in_chart.count(kv.second[0]) || !in_chart.count(kv.second[1])) continue;
        if (seam_set.count(kv.first)) continue;
        for (uint32_t v : {kv.first.first, kv.first.second}) {
            auto i0 = node_of.find({kv.second[0], v});
            auto i1 = node_of.find({kv.second[1], v});
            if (i0 != node_of.end() && i1 != node_of.end()) unite(i0->second, i1->second);
        }
    }
    std::map<int, int> root_local;
    for (size_t i = 0; i < nodes.size(); ++i) {
        const int root = find(static_cast<int>(i));
        auto it = root_local.find(root);
        if (it == root_local.end()) {
            const int li = static_cast<int>(ch.verts.size());
            root_local[root] = li;
            ch.verts.push_back(nodes[i].second);
            ch.corner_local[nodes[i]] = li;
        } else {
            ch.corner_local[nodes[i]] = it->second;
        }
    }
    ch.adj.assign(ch.verts.size(), {});
    for (int fi : faces) {
        const Face& f = m.faces[static_cast<size_t>(fi)];
        if (f.v.size() < 3) continue;
        for (size_t k = 0; k < f.v.size(); ++k) {
            const int a = ch.corner_local[{fi, f.v[k]}];
            const int b = ch.corner_local[{fi, f.v[(k + 1) % f.v.size()]}];
            if (a == b) continue;
            ch.adj[static_cast<size_t>(a)].push_back(b);
            ch.adj[static_cast<size_t>(b)].push_back(a);
        }
        for (size_t k = 1; k + 1 < f.v.size(); ++k) {
            const uint32_t gv[3] = {f.v[0], f.v[k], f.v[k + 1]};
            const Vec3 p0 = m.positions[gv[0]], p1 = m.positions[gv[1]],
                       p2 = m.positions[gv[2]];
            const Vec3 e1 = p1 - p0;
            const double L = static_cast<double>(length(e1));
            if (L < 1e-12) {
                err = "chart has a degenerate triangle (face " + std::to_string(fi) +
                      " has a zero-length edge)";
                return false;
            }
            const Vec3 n1 = e1 / static_cast<float>(L);
            const Vec3 e2 = p2 - p0;
            const double a = static_cast<double>(dot(e2, n1));
            const double b = static_cast<double>(length(e2 - n1 * static_cast<float>(a)));
            if (b < 1e-12) {
                err = "chart has a degenerate triangle (face " + std::to_string(fi) +
                      " is collinear)";
                return false;
            }
            const double s = std::sqrt(2.0 * L * b);
            LscmTri t;
            t.idx[0] = ch.corner_local[{fi, gv[0]}];
            t.idx[1] = ch.corner_local[{fi, gv[1]}];
            t.idx[2] = ch.corner_local[{fi, gv[2]}];
            t.lx[0] = 0.0; t.ly[0] = 0.0;
            t.lx[1] = L;   t.ly[1] = 0.0;
            t.lx[2] = a;   t.ly[2] = b;
            t.cu[0][0] = -b / s; t.cu[0][1] = b / s;  t.cu[0][2] = 0.0;
            t.cv[0][0] = (L - a) / s; t.cv[0][1] = a / s; t.cv[0][2] = -L / s;
            t.cu[1][0] = (a - L) / s; t.cu[1][1] = -a / s; t.cu[1][2] = L / s;
            t.cv[1][0] = -b / s; t.cv[1][1] = b / s;  t.cv[1][2] = 0.0;
            ch.tris.push_back(t);
        }
    }
    for (auto& nbrs : ch.adj) {
        std::sort(nbrs.begin(), nbrs.end());
        nbrs.erase(std::unique(nbrs.begin(), nbrs.end()), nbrs.end());
    }
    return true;
}

/// BFS distances in the chart's vertex adjacency, from `src`.
std::vector<int> bfs_distances(const LscmChart& ch, int src) {
    std::vector<int> dist(ch.verts.size(), -1);
    std::queue<int> q;
    q.push(src);
    dist[static_cast<size_t>(src)] = 0;
    while (!q.empty()) {
        const int cur = q.front();
        q.pop();
        for (int nb : ch.adj[static_cast<size_t>(cur)]) {
            if (dist[static_cast<size_t>(nb)] < 0) {
                dist[static_cast<size_t>(nb)] = dist[static_cast<size_t>(cur)] + 1;
                q.push(nb);
            }
        }
    }
    return dist;
}

struct LscmSolve {
    bool ok = false;
    std::string error;
    std::vector<Vec2> uv;  // per local vertex
    int iterations = 0;
    double residual = 0.0;
};

LscmSolve solve_lscm(const LscmChart& ch) {
    LscmSolve out;
    const int n = static_cast<int>(ch.verts.size());
    if (n < 3) {
        out.error = "chart has fewer than 3 vertices";
        return out;
    }
    // Pin the diameter endpoints: BFS from an arbitrary vertex, then BFS
    // from the farthest vertex found. Pinning two vertices kills the
    // similarity null space (translation, rotation, scale) of the
    // conformal energy, which is what makes the system solvable at all.
    std::vector<int> d0 = bfs_distances(ch, 0);
    int a = 0;
    for (int i = 0; i < n; ++i)
        if (d0[static_cast<size_t>(i)] > d0[static_cast<size_t>(a)]) a = i;
    std::vector<int> da = bfs_distances(ch, a);
    int b = a;
    for (int i = 0; i < n; ++i)
        if (da[static_cast<size_t>(i)] > da[static_cast<size_t>(b)]) b = i;
    if (a == b || da[static_cast<size_t>(b)] <= 0) {
        out.error = "chart is not connected";
        return out;
    }
    std::vector<int> free_of(n, -1);
    int nf = 0;
    for (int i = 0; i < n; ++i) {
        if (i == a || i == b) continue;
        free_of[static_cast<size_t>(i)] = nf++;
    }
    const int nu = 2 * nf;  // unknowns: (u, v) per free vertex
    // Pinned values: a at (0,0), b at (1,0).
    auto pinned_uv = [&](int li) -> Vec2 {
        if (li == a) return {0.0f, 0.0f};
        if (li == b) return {1.0f, 0.0f};
        return {0.0f, 0.0f};
    };
    // A applied to the free variables only (pinned contributions are zero
    // here; they move to the right-hand side instead).
    auto apply_a = [&](const std::vector<double>& x, std::vector<double>& rows) {
        rows.assign(ch.tris.size() * 2, 0.0);
        for (size_t t = 0; t < ch.tris.size(); ++t) {
            const LscmTri& tr = ch.tris[t];
            for (int r = 0; r < 2; ++r) {
                double v = 0.0;
                for (int k = 0; k < 3; ++k) {
                    const int f = free_of[static_cast<size_t>(tr.idx[k])];
                    if (f < 0) continue;
                    v += tr.cu[r][k] * x[static_cast<size_t>(2 * f)] +
                         tr.cv[r][k] * x[static_cast<size_t>(2 * f + 1)];
                }
                rows[2 * t + r] = v;
            }
        }
    };
    auto apply_at = [&](const std::vector<double>& rows, std::vector<double>& x) {
        x.assign(static_cast<size_t>(nu), 0.0);
        for (size_t t = 0; t < ch.tris.size(); ++t) {
            const LscmTri& tr = ch.tris[t];
            for (int r = 0; r < 2; ++r) {
                const double rv = rows[2 * t + r];
                if (rv == 0.0) continue;
                for (int k = 0; k < 3; ++k) {
                    const int f = free_of[static_cast<size_t>(tr.idx[k])];
                    if (f < 0) continue;
                    x[static_cast<size_t>(2 * f)] += tr.cu[r][k] * rv;
                    x[static_cast<size_t>(2 * f + 1)] += tr.cv[r][k] * rv;
                }
            }
        }
    };
    // Right-hand side: -A^T (A_pinned x_pinned).
    std::vector<double> rows_pinned(ch.tris.size() * 2, 0.0);
    for (size_t t = 0; t < ch.tris.size(); ++t) {
        const LscmTri& tr = ch.tris[t];
        for (int r = 0; r < 2; ++r) {
            double v = 0.0;
            for (int k = 0; k < 3; ++k) {
                const int li = tr.idx[k];
                if (li != a && li != b) continue;
                const Vec2 puv = pinned_uv(li);
                v += tr.cu[r][k] * puv.x + tr.cv[r][k] * puv.y;
            }
            rows_pinned[2 * t + r] = v;
        }
    }
    std::vector<double> rhs;
    apply_at(rows_pinned, rhs);
    for (double& v : rhs) v = -v;
    // Jacobi preconditioner: the diagonal of A^T A.
    std::vector<double> diag(static_cast<size_t>(nu), 0.0);
    for (const LscmTri& tr : ch.tris) {
        for (int r = 0; r < 2; ++r) {
            for (int k = 0; k < 3; ++k) {
                const int f = free_of[static_cast<size_t>(tr.idx[k])];
                if (f < 0) continue;
                diag[static_cast<size_t>(2 * f)] += tr.cu[r][k] * tr.cu[r][k];
                diag[static_cast<size_t>(2 * f + 1)] += tr.cv[r][k] * tr.cv[r][k];
            }
        }
    }
    for (double& d : diag)
        if (!(d > 0.0)) d = 1.0;  // a free vertex in no triangle keeps a unit diagonal
    auto matvec = [&](const std::vector<double>& x, std::vector<double>& y) {
        std::vector<double> rows;
        apply_a(x, rows);
        apply_at(rows, y);
    };
    // Preconditioned conjugate gradients on M x = rhs.
    std::vector<double> x(static_cast<size_t>(nu), 0.0);
    std::vector<double> rvec = rhs;
    std::vector<double> z(static_cast<size_t>(nu));
    for (int i = 0; i < nu; ++i) z[static_cast<size_t>(i)] = rvec[static_cast<size_t>(i)] / diag[static_cast<size_t>(i)];
    std::vector<double> p = z;
    double rz = 0.0;
    for (int i = 0; i < nu; ++i) rz += rvec[static_cast<size_t>(i)] * z[static_cast<size_t>(i)];
    double rhs_norm = 0.0;
    for (double v : rhs) rhs_norm += v * v;
    rhs_norm = std::sqrt(rhs_norm);
    const double tol = 1e-10 * std::max(rhs_norm, 1e-30);
    int it = 0;
    double res = rhs_norm;
    const int max_it = 2000;
    std::vector<double> mp;
    for (it = 0; it < max_it; ++it) {
        matvec(p, mp);
        double pmp = 0.0;
        for (int i = 0; i < nu; ++i) pmp += p[static_cast<size_t>(i)] * mp[static_cast<size_t>(i)];
        if (!(pmp > 0.0)) break;  // M is SPD on the free set; this never fires on a live chart
        const double alpha = rz / pmp;
        for (int i = 0; i < nu; ++i) {
            x[static_cast<size_t>(i)] += alpha * p[static_cast<size_t>(i)];
            rvec[static_cast<size_t>(i)] -= alpha * mp[static_cast<size_t>(i)];
        }
        res = 0.0;
        for (double v : rvec) res += v * v;
        res = std::sqrt(res);
        if (res <= tol) {
            ++it;
            break;
        }
        for (int i = 0; i < nu; ++i)
            z[static_cast<size_t>(i)] = rvec[static_cast<size_t>(i)] / diag[static_cast<size_t>(i)];
        double rz_new = 0.0;
        for (int i = 0; i < nu; ++i) rz_new += rvec[static_cast<size_t>(i)] * z[static_cast<size_t>(i)];
        const double beta = rz_new / rz;
        for (int i = 0; i < nu; ++i)
            p[static_cast<size_t>(i)] = z[static_cast<size_t>(i)] + beta * p[static_cast<size_t>(i)];
        rz = rz_new;
    }
    out.iterations = it;
    out.residual = rhs_norm > 0 ? res / rhs_norm : res;
    if (out.residual > 1e-6) {
        out.error = "LSCM did not converge (relative residual " +
                    std::to_string(out.residual) + " after " + std::to_string(it) +
                    " iterations)";
        return out;
    }
    out.uv.assign(static_cast<size_t>(n), {0.0f, 0.0f});
    out.uv[static_cast<size_t>(a)] = {0.0f, 0.0f};
    out.uv[static_cast<size_t>(b)] = {1.0f, 0.0f};
    for (int i = 0; i < n; ++i) {
        const int f = free_of[static_cast<size_t>(i)];
        if (f < 0) continue;
        out.uv[static_cast<size_t>(i)] = {static_cast<float>(x[static_cast<size_t>(2 * f)]),
                                          static_cast<float>(x[static_cast<size_t>(2 * f + 1)])};
    }
    // Normalise the chart to [0,1]^2 preserving aspect, so the packer works
    // in atlas units and the chart's scale is its own, not the pin distance.
    double minu = 1e30, minv = 1e30, maxu = -1e30, maxv = -1e30;
    for (const Vec2& uv : out.uv) {
        minu = std::min(minu, static_cast<double>(uv.x));
        minv = std::min(minv, static_cast<double>(uv.y));
        maxu = std::max(maxu, static_cast<double>(uv.x));
        maxv = std::max(maxv, static_cast<double>(uv.y));
    }
    const double span = std::max(maxu - minu, maxv - minv);
    if (!(span > 1e-12)) {
        out.error = "LSCM solved to a degenerate chart (all UVs at one point)";
        return out;
    }
    const float sc = static_cast<float>(1.0 / span);
    for (Vec2& uv : out.uv) {
        uv.x = static_cast<float>((uv.x - minu) * sc);
        uv.y = static_cast<float>((uv.y - minv) * sc);
    }
    out.ok = true;
    return out;
}

/// Does this chart touch the mesh boundary anywhere? A chart with no
/// boundary edge is a closed surface, which no conformal map can flatten
/// without a cut. A cut edge counts as a boundary even though both faces
/// sharing it sit in the same chart: the two sides of a cut are the two
/// sides of the disk boundary, so counting faces per edge cannot see it
/// (that miscount refused every auto-unwrap of a closed mesh).
bool chart_is_closed(const Mesh& m, const std::vector<int>& faces,
                     const std::map<EdgeKey, std::vector<int>>& ef,
                     const std::set<EdgeKey>& seam_set) {
    for (int fi : faces) {
        const Face& f = m.faces[static_cast<size_t>(fi)];
        for (size_t k = 0; k < f.v.size(); ++k) {
            const EdgeKey key = key_of(make_edge(f.v[k], f.v[(k + 1) % f.v.size()]));
            auto it = ef.find(key);
            if (it == ef.end()) continue;
            if (it->second.size() == 1) return false;  // mesh boundary edge
            if (seam_set.count(key)) return false;     // cut edge: the chart boundary
        }
    }
    return true;
}

UnwrapResult apply_uv_unwrap(Mesh& m, const std::vector<Edge>& seams, bool auto_seams,
                             double padding) {
    UnwrapResult out;
    if (m.positions.empty() || m.faces.empty()) {
        out.error = "mesh has no geometry";
        return out;
    }
    if (!(padding >= 0.0) || padding > 0.25) {
        out.error = "padding must be 0..0.25, got " + std::to_string(padding);
        return out;
    }
    const auto ef = edge_faces(m);
    std::vector<Edge> use_seams;
    if (auto_seams) {
        use_seams = auto_uv_seams(m);
    } else {
        std::set<EdgeKey> seen_keys;
        for (const Edge& e : seams) {
            if (e.a >= m.positions.size() || e.b >= m.positions.size()) {
                out.error = "seam edge (" + std::to_string(e.a) + ", " + std::to_string(e.b) +
                            ") names a vertex the mesh does not have";
                return out;
            }
            if (e.a == e.b) {
                out.error = "seam edge (" + std::to_string(e.a) + ", " + std::to_string(e.b) +
                            ") is degenerate";
                return out;
            }
            const EdgeKey key = key_of(e);
            if (ef.find(key) == ef.end()) {
                out.error = "seam edge (" + std::to_string(e.a) + ", " + std::to_string(e.b) +
                            ") is not an edge of the mesh";
                return out;
            }
            if (!seen_keys.insert(key).second) continue;
            use_seams.push_back(make_edge(e.a, e.b));
        }
        std::sort(use_seams.begin(), use_seams.end(), [](Edge a, Edge b) {
            return a.a < b.a || (a.a == b.a && a.b < b.b);
        });
    }
    const std::vector<std::vector<int>> charts = uv_charts(m, use_seams);
    if (charts.empty()) {
        out.error = "no faces to unwrap";
        return out;
    }
    // Solve every chart before touching the mesh, so a failure leaves the
    // old UVs untouched.
    struct SolvedChart {
        // (face, global vertex) -> chart UV. Keyed per corner, not per
        // vertex: the two sides of a seam share the vertex but not the UV.
        std::map<std::pair<int, uint32_t>, Vec2> uv_of;
        double w = 0.0, h = 0.0;  // normalised chart size (max(w, h) == 1)
    };
    std::vector<SolvedChart> solved;
    int cg_total = 0;
    double cg_worst = 0.0;
    std::set<EdgeKey> seam_set;
    for (const Edge& e : use_seams) seam_set.insert(key_of(e));
    for (size_t ci = 0; ci < charts.size(); ++ci) {
        if (chart_is_closed(m, charts[ci], ef, seam_set)) {
            out.error = "chart " + std::to_string(ci) + " is a closed surface with no "
                        "boundary; add seams to cut it open";
            return out;
        }
        LscmChart ch;
        std::string err;
        if (!build_lscm_chart(m, charts[ci], seam_set, ch, err)) {
            out.error = "chart " + std::to_string(ci) + ": " + err;
            return out;
        }
        LscmSolve s = solve_lscm(ch);
        if (!s.ok) {
            out.error = "chart " + std::to_string(ci) + ": " + s.error;
            return out;
        }
        cg_total += s.iterations;
        cg_worst = std::max(cg_worst, s.residual);
        SolvedChart sc;
        double minu = 1e30, minv = 1e30, maxu = -1e30, maxv = -1e30;
        for (const auto& kv : ch.corner_local) sc.uv_of[kv.first] = s.uv[static_cast<size_t>(kv.second)];
        for (size_t li = 0; li < ch.verts.size(); ++li) {
            minu = std::min(minu, static_cast<double>(s.uv[li].x));
            minv = std::min(minv, static_cast<double>(s.uv[li].y));
            maxu = std::max(maxu, static_cast<double>(s.uv[li].x));
            maxv = std::max(maxv, static_cast<double>(s.uv[li].y));
        }
        sc.w = maxu - minu;
        sc.h = maxv - minv;
        solved.push_back(std::move(sc));
    }
    // Shelf packing, tallest chart first. The fit scale is computed after
    // packing and applied to every chart, so the atlas always fits [0,1]^2.
    std::vector<int> order(solved.size());
    for (size_t i = 0; i < order.size(); ++i) order[i] = static_cast<int>(i);
    std::sort(order.begin(), order.end(), [&](int a, int b) {
        return solved[static_cast<size_t>(a)].h > solved[static_cast<size_t>(b)].h;
    });
    std::vector<Vec2> offset(solved.size(), {0, 0});
    double x = padding, y = padding, row_h = 0.0, packed_w = 0.0, packed_h = 0.0;
    for (int ci : order) {
        const SolvedChart& sc = solved[static_cast<size_t>(ci)];
        if (x + sc.w + padding > 1.0 && x > padding) {
            packed_w = std::max(packed_w, x);
            x = padding;
            y += row_h + padding;
            row_h = 0.0;
        }
        offset[static_cast<size_t>(ci)] = {static_cast<float>(x), static_cast<float>(y)};
        x += sc.w + padding;
        row_h = std::max(row_h, sc.h);
    }
    packed_w = std::max(packed_w, x);
    packed_h = y + row_h + padding;
    const double fit = std::min(1.0 / std::max(packed_w, 1e-9), 1.0 / std::max(packed_h, 1e-9));
    out.atlas_scale = fit;
    // Face -> chart index, for writing the corners.
    std::vector<int> chart_of(m.faces.size(), -1);
    for (size_t ci = 0; ci < charts.size(); ++ci)
        for (int fi : charts[ci]) chart_of[static_cast<size_t>(fi)] = static_cast<int>(ci);
    const std::vector<Vec3> smooth_n = m.smooth ? vertex_normals(m) : std::vector<Vec3>{};
    m.corner_attr.clear();
    for (int fi = 0; fi < static_cast<int>(m.faces.size()); ++fi) {
        const Face& f = m.faces[static_cast<size_t>(fi)];
        if (f.v.size() < 3) continue;
        const int ci = chart_of[static_cast<size_t>(fi)];
        if (ci < 0) continue;
        const SolvedChart& sc = solved[static_cast<size_t>(ci)];
        const Vec2 off = offset[static_cast<size_t>(ci)];
        const Vec3 fn = face_normal(m, fi);
        for (size_t k = 1; k + 1 < f.v.size(); ++k) {
            const uint32_t tri[3] = {f.v[0], f.v[k], f.v[k + 1]};
            for (uint32_t vi : tri) {
                auto it = sc.uv_of.find({fi, vi});
                if (it == sc.uv_of.end()) {
                    out.error = "internal error: face " + std::to_string(fi) + " vertex " +
                                std::to_string(vi) + " has no UV in its chart";
                    return out;
                }
                CornerAttr ca;
                ca.n = m.smooth && vi < smooth_n.size() ? smooth_n[vi] : fn;
                ca.uv = {static_cast<float>((it->second.x + off.x) * fit),
                         static_cast<float>((it->second.y + off.y) * fit)};
                ca.has_uv = true;
                m.corner_attr.push_back(ca);
            }
        }
    }
    if (m.corner_attr.empty()) {
        out.error = "unwrap produced no UVs";
        return out;
    }
    m.uv_seams = use_seams;
    mesh_sync_render(m);
    if (!m.has_uv) {
        out.error = "unwrap produced UVs the render mesh did not keep";
        return out;
    }
    out.quality = uv_quality(m);
    if (!out.quality.ok) {
        out.error = "unwrap wrote UVs that do not measure: " + out.quality.error;
        return out;
    }
    out.seam_edges = static_cast<int>(use_seams.size());
    out.cg_iterations = cg_total;
    out.cg_residual = cg_worst;
    out.ok = true;
    return out;
}

// ---------------------------------------------------------------------------
// Texture baking.
// ---------------------------------------------------------------------------

namespace {

/// Uniform grid over a mesh's UV triangles, so a texel finds its triangle
/// without scanning the whole mesh.
struct UvGrid {
    double minu = 0, minv = 0, cw = 1, ch = 1;
    int res = 64;
    std::vector<std::vector<int>> cells;  // tri indices per cell
};

UvGrid build_uv_grid(const std::vector<UvTri>& tris) {
    UvGrid g;
    double maxu = -1e30, maxv = -1e30;
    g.minu = 1e30;
    g.minv = 1e30;
    for (const UvTri& t : tris) {
        for (int c = 0; c < 3; ++c) {
            g.minu = std::min(g.minu, static_cast<double>(t.uv[c].x));
            g.minv = std::min(g.minv, static_cast<double>(t.uv[c].y));
            maxu = std::max(maxu, static_cast<double>(t.uv[c].x));
            maxv = std::max(maxv, static_cast<double>(t.uv[c].y));
        }
    }
    g.cw = (maxu - g.minu) > 1e-12 ? (maxu - g.minu) / g.res : 1.0;
    g.ch = (maxv - g.minv) > 1e-12 ? (maxv - g.minv) / g.res : 1.0;
    g.cells.assign(static_cast<size_t>(g.res) * g.res, {});
    for (const UvTri& t : tris) {
        double tu0 = t.uv[0].x, tu1 = t.uv[0].x, tv0 = t.uv[0].y, tv1 = t.uv[0].y;
        for (int c = 1; c < 3; ++c) {
            tu0 = std::min(tu0, static_cast<double>(t.uv[c].x));
            tu1 = std::max(tu1, static_cast<double>(t.uv[c].x));
            tv0 = std::min(tv0, static_cast<double>(t.uv[c].y));
            tv1 = std::max(tv1, static_cast<double>(t.uv[c].y));
        }
        const int cx0 = std::max(0, static_cast<int>((tu0 - g.minu) / g.cw) - 1);
        const int cx1 = std::min(g.res - 1, static_cast<int>((tu1 - g.minu) / g.cw) + 1);
        const int cy0 = std::max(0, static_cast<int>((tv0 - g.minv) / g.ch) - 1);
        const int cy1 = std::min(g.res - 1, static_cast<int>((tv1 - g.minv) / g.ch) + 1);
        for (int cy = cy0; cy <= cy1; ++cy)
            for (int cx = cx0; cx <= cx1; ++cx)
                g.cells[static_cast<size_t>(cy) * g.res + cx].push_back(t.tri);
    }
    return g;
}

/// Find the UV triangle containing `uv`, with barycentric weights. The
/// grid cell is expanded by one cell on each side when the triangle was
/// inserted, so a point on a shared edge is found by either neighbour.
bool lookup_uv(const UvGrid& g, const std::vector<UvTri>& tris, Vec2 uv, int& tri_out,
               double& w0, double& w1, double& w2) {
    const int cx = std::max(0, std::min(g.res - 1, static_cast<int>((uv.x - g.minu) / g.cw)));
    const int cy = std::max(0, std::min(g.res - 1, static_cast<int>((uv.y - g.minv) / g.ch)));
    for (int ti : g.cells[static_cast<size_t>(cy) * g.res + cx]) {
        const UvTri& t = tris[static_cast<size_t>(ti)];
        double a, b, c;
        if (!barycentric_uv(uv, t.uv[0], t.uv[1], t.uv[2], a, b, c)) continue;
        if (a < -1e-9 || b < -1e-9 || c < -1e-9) continue;
        tri_out = ti;
        w0 = a;
        w1 = b;
        w2 = c;
        return true;
    }
    return false;
}

/// Closest point on a triangle (Ericson, Real-Time Collision Detection
/// 5.1.5), with barycentric weights of the closest point.
double closest_on_tri(Vec3 p, Vec3 a, Vec3 b, Vec3 c, double& w0, double& w1, double& w2) {
    const Vec3 ab = b - a, ac = c - a, ap = p - a;
    const double d1 = static_cast<double>(dot(ab, ap)), d2 = static_cast<double>(dot(ac, ap));
    if (d1 <= 0.0 && d2 <= 0.0) {
        w0 = 1.0;
        w1 = w2 = 0.0;
        return static_cast<double>(dot(ap, ap));
    }
    const Vec3 bp = p - b;
    const double d3 = static_cast<double>(dot(ab, bp)), d4 = static_cast<double>(dot(ac, bp));
    if (d3 >= 0.0 && d4 <= d3) {
        w0 = 0.0;
        w1 = 1.0;
        w2 = 0.0;
        return static_cast<double>(dot(bp, bp));
    }
    const double vc = d1 * d4 - d3 * d2;
    if (vc <= 0.0 && d1 >= 0.0 && d3 <= 0.0) {
        const double v = d1 / (d1 - d3);
        w0 = 1.0 - v;
        w1 = v;
        w2 = 0.0;
        const Vec3 q = a + ab * static_cast<float>(v);
        return static_cast<double>(dot(p - q, p - q));
    }
    const Vec3 cp = p - c;
    const double d5 = static_cast<double>(dot(ab, cp)), d6 = static_cast<double>(dot(ac, cp));
    if (d6 >= 0.0 && d5 <= d6) {
        w0 = 0.0;
        w1 = 0.0;
        w2 = 1.0;
        return static_cast<double>(dot(cp, cp));
    }
    const double vb = d5 * d2 - d1 * d6;
    if (vb <= 0.0 && d2 >= 0.0 && d6 <= 0.0) {
        const double w = d2 / (d2 - d6);
        w0 = 1.0 - w;
        w1 = 0.0;
        w2 = w;
        const Vec3 q = a + ac * static_cast<float>(w);
        return static_cast<double>(dot(p - q, p - q));
    }
    const double va = d3 * d6 - d5 * d4;
    if (va <= 0.0 && (d4 - d3) >= 0.0 && (d5 - d6) >= 0.0) {
        const double w = (d4 - d3) / ((d4 - d3) + (d5 - d6));
        w0 = 0.0;
        w1 = 1.0 - w;
        w2 = w;
        const Vec3 q = b + (c - b) * static_cast<float>(w);
        return static_cast<double>(dot(p - q, p - q));
    }
    const double denom = 1.0 / (va + vb + vc);
    w1 = vb * denom;
    w2 = vc * denom;
    w0 = 1.0 - w1 - w2;
    const Vec3 q = a + ab * static_cast<float>(w1) + ac * static_cast<float>(w2);
    return static_cast<double>(dot(p - q, p - q));
}

/// Uniform 3D grid over the source mesh, so a surface point finds its
/// closest source triangle without scanning the whole mesh. A triangle
/// that would spill into too many cells is left out of the grid and the
/// query falls back to a brute-force scan, so the grid can only ever
/// speed the lookup up, never change its answer.
struct ClosestGrid {
    Vec3 lo{0, 0, 0};
    double cell = 1.0;
    int res = 32;
    std::vector<std::vector<int>> cells;
    bool usable = false;
};

ClosestGrid build_closest_grid(const std::vector<UvTri>& tris) {
    ClosestGrid g;
    Vec3 lo{1e30f, 1e30f, 1e30f}, hi{-1e30f, -1e30f, -1e30f};
    for (const UvTri& t : tris) {
        for (int c = 0; c < 3; ++c) {
            lo.x = std::min(lo.x, t.p[c].x);
            lo.y = std::min(lo.y, t.p[c].y);
            lo.z = std::min(lo.z, t.p[c].z);
            hi.x = std::max(hi.x, t.p[c].x);
            hi.y = std::max(hi.y, t.p[c].y);
            hi.z = std::max(hi.z, t.p[c].z);
        }
    }
    g.lo = lo;
    const double span = std::max({static_cast<double>(hi.x - lo.x),
                                  static_cast<double>(hi.y - lo.y),
                                  static_cast<double>(hi.z - lo.z)});
    if (!(span > 1e-12)) return g;
    g.cell = span / g.res;
    g.cells.assign(static_cast<size_t>(g.res) * g.res * g.res, {});
    size_t insertions = 0;
    for (const UvTri& t : tris) {
        Vec3 tlo = t.p[0], thi = t.p[0];
        for (int c = 1; c < 3; ++c) {
            tlo.x = std::min(tlo.x, t.p[c].x);
            tlo.y = std::min(tlo.y, t.p[c].y);
            tlo.z = std::min(tlo.z, t.p[c].z);
            thi.x = std::max(thi.x, t.p[c].x);
            thi.y = std::max(thi.y, t.p[c].y);
            thi.z = std::max(thi.z, t.p[c].z);
        }
        auto cell_of = [&](float v, float origin) {
            return std::max(0, std::min(g.res - 1, static_cast<int>((v - origin) / g.cell)));
        };
        const int x0 = cell_of(tlo.x, lo.x), x1 = cell_of(thi.x, lo.x);
        const int y0 = cell_of(tlo.y, lo.y), y1 = cell_of(thi.y, lo.y);
        const int z0 = cell_of(tlo.z, lo.z), z1 = cell_of(thi.z, lo.z);
        if ((x1 - x0 + 1) * (y1 - y0 + 1) * (z1 - z0 + 1) > 512) continue;
        for (int z = z0; z <= z1; ++z)
            for (int y = y0; y <= y1; ++y)
                for (int x = x0; x <= x1; ++x) {
                    g.cells[(static_cast<size_t>(z) * g.res + y) * g.res + x].push_back(t.tri);
                    insertions++;
                }
    }
    g.usable = insertions > 0;
    return g;
}

bool closest_on_mesh(const std::vector<UvTri>& tris, const ClosestGrid& g, Vec3 p,
                     int& tri_out, double& w0, double& w1, double& w2) {
    double best = 1e30;
    bool found = false;
    auto consider = [&](int ti) {
        const UvTri& t = tris[static_cast<size_t>(ti)];
        double a, b, c;
        const double d2 = closest_on_tri(p, t.p[0], t.p[1], t.p[2], a, b, c);
        if (d2 < best) {
            best = d2;
            tri_out = ti;
            w0 = a;
            w1 = b;
            w2 = c;
            found = true;
        }
    };
    if (g.usable) {
        auto cell_of = [&](float v, float origin) {
            return std::max(0, std::min(g.res - 1, static_cast<int>((v - origin) / g.cell)));
        };
        const int cx = cell_of(p.x, g.lo.x), cy = cell_of(p.y, g.lo.y),
                  cz = cell_of(p.z, g.lo.z);
        // Radius 1 covers any triangle whose bbox touches the point's
        // cell; radius 2 is the safety net for a point just outside the
        // mesh bounds. Anything further out falls through to brute force.
        for (int radius = 0; radius <= 2 && !found; ++radius) {
            for (int z = std::max(0, cz - radius); z <= std::min(g.res - 1, cz + radius); ++z)
                for (int y = std::max(0, cy - radius); y <= std::min(g.res - 1, cy + radius); ++y)
                    for (int x = std::max(0, cx - radius); x <= std::min(g.res - 1, cx + radius); ++x)
                        for (int ti : g.cells[(static_cast<size_t>(z) * g.res + y) * g.res + x])
                            consider(ti);
            if (found) return true;
        }
    }
    for (const UvTri& t : tris) consider(t.tri);
    return found;
}

/// Sample decoded RGBA pixels at (u, v) in glTF convention: (0,0) is the
/// top-left texel. Nearest takes the texel the point falls in; bilinear
/// blends the four neighbours with clamp-to-edge.
void sample_texture(const std::vector<uint8_t>& rgba, int w, int h, double u, double v,
                    bool bilinear, uint8_t out[4]) {
    if (bilinear) {
        const double fx = std::max(0.0, std::min(static_cast<double>(w - 1), u * (w - 1)));
        const double fy = std::max(0.0, std::min(static_cast<double>(h - 1), v * (h - 1)));
        const int x0 = static_cast<int>(fx), y0 = static_cast<int>(fy);
        const int x1 = std::min(x0 + 1, w - 1), y1 = std::min(y0 + 1, h - 1);
        const double tx = fx - x0, ty = fy - y0;
        for (int c = 0; c < 4; ++c) {
            const double v00 = rgba[(static_cast<size_t>(y0) * w + x0) * 4 + c];
            const double v10 = rgba[(static_cast<size_t>(y0) * w + x1) * 4 + c];
            const double v01 = rgba[(static_cast<size_t>(y1) * w + x0) * 4 + c];
            const double v11 = rgba[(static_cast<size_t>(y1) * w + x1) * 4 + c];
            const double val = (v00 * (1 - tx) + v10 * tx) * (1 - ty) +
                               (v01 * (1 - tx) + v11 * tx) * ty;
            out[c] = static_cast<uint8_t>(std::lround(std::max(0.0, std::min(255.0, val))));
        }
        return;
    }
    const int px = std::max(0, std::min(w - 1, static_cast<int>(u * w)));
    const int py = std::max(0, std::min(h - 1, static_cast<int>(v * h)));
    const size_t o = (static_cast<size_t>(py) * w + px) * 4;
    for (int c = 0; c < 4; ++c) out[c] = rgba[o + c];
}

}  // namespace

BakeResult bake_texture(const Mesh& target, const Mesh& source, const Texture& tex,
                        int size, bool bilinear) {
    BakeResult out;
    if (size < 1 || size > 2048) {
        out.error = "bake size must be 1..2048, got " + std::to_string(size);
        return out;
    }
    if (tex.mime_type != "image/png") {
        out.error = "baking needs a PNG source texture; '" + tex.name + "' is " +
                    tex.mime_type + " (JPEG decoding is not implemented)";
        return out;
    }
    if (!target.has_uv) {
        out.error = "target mesh '" + target.name + "' has no UVs";
        return out;
    }
    if (!source.has_uv) {
        out.error = "source mesh '" + source.name + "' has no UVs";
        return out;
    }
    const std::vector<UvTri> target_tris = mesh_uv_triangles(target);
    const std::vector<UvTri> source_tris = mesh_uv_triangles(source);
    if (target_tris.empty() || source_tris.empty()) {
        out.error = "bake needs usable UV triangles on both meshes";
        return out;
    }
    int sw = 0, sh = 0;
    std::vector<uint8_t> src_rgba;
    std::string err;
    if (!decode_png_rgba(tex.bytes, sw, sh, src_rgba, err)) {
        out.error = "source texture '" + tex.name + "' did not decode: " + err;
        return out;
    }
    const bool same_mesh = &target == &source;
    const UvGrid grid = build_uv_grid(target_tris);
    const ClosestGrid cgrid = same_mesh ? ClosestGrid{} : build_closest_grid(source_tris);
    std::vector<uint8_t> rgba(static_cast<size_t>(size) * size * 4, 0);
    int covered = 0;
    for (int y = 0; y < size; ++y) {
        for (int x = 0; x < size; ++x) {
            const Vec2 uv{static_cast<float>((x + 0.5) / size),
                          static_cast<float>((y + 0.5) / size)};
            int ti = -1;
            double w0 = 0, w1 = 0, w2 = 0;
            if (!lookup_uv(grid, target_tris, uv, ti, w0, w1, w2)) continue;
            const UvTri& t = target_tris[static_cast<size_t>(ti)];
            Vec2 src_uv{0, 0};
            if (same_mesh) {
                src_uv = {static_cast<float>(w0 * t.uv[0].x + w1 * t.uv[1].x + w2 * t.uv[2].x),
                          static_cast<float>(w0 * t.uv[0].y + w1 * t.uv[1].y + w2 * t.uv[2].y)};
            } else {
                const Vec3 p = t.p[0] * static_cast<float>(w0) +
                               t.p[1] * static_cast<float>(w1) +
                               t.p[2] * static_cast<float>(w2);
                int sti = -1;
                double a = 0, b = 0, c = 0;
                if (!closest_on_mesh(source_tris, cgrid, p, sti, a, b, c)) continue;
                const UvTri& st = source_tris[static_cast<size_t>(sti)];
                src_uv = {static_cast<float>(a * st.uv[0].x + b * st.uv[1].x + c * st.uv[2].x),
                          static_cast<float>(a * st.uv[0].y + b * st.uv[1].y + c * st.uv[2].y)};
            }
            uint8_t px[4] = {0, 0, 0, 0};
            sample_texture(src_rgba, sw, sh, src_uv.x, src_uv.y, bilinear, px);
            const size_t o = (static_cast<size_t>(y) * size + x) * 4;
            for (int c = 0; c < 4; ++c) rgba[o + c] = px[c];
            covered++;
        }
    }
    if (!encode_png_rgba(size, size, rgba, out.png, err)) {
        out.error = "baked texture did not encode: " + err;
        return out;
    }
    out.width = size;
    out.height = size;
    out.covered = static_cast<double>(covered) / (static_cast<double>(size) * size);
    out.sampled_texels = covered;
    out.source_texture = tex.name;
    out.ok = true;
    return out;
}

}  // namespace kiln

