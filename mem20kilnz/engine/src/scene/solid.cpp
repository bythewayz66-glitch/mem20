#include "solid.hpp"

#include "scene.hpp"

#include <algorithm>
#include <cmath>
#include <functional>
#include <map>
#include <set>
#include <unordered_map>

// ---------------------------------------------------------------------------
// Double-precision helpers. The kernel stores Vec3 as float, but a boolean
// is decided by plane distances and edge/plane crossings: doing that
// arithmetic in float loses the exactness the op claims. All boolean math
// here runs in double and is cast back to float only when the result is
// stored. Welding (1e-6 world units) absorbs the cast.
// ---------------------------------------------------------------------------
namespace kiln {
namespace {

struct D3 {
    double x = 0, y = 0, z = 0;
};

D3 d3(Vec3 v) { return {v.x, v.y, v.z}; }
Vec3 f3(D3 v) { return {static_cast<float>(v.x), static_cast<float>(v.y), static_cast<float>(v.z)}; }
D3 operator+(D3 a, D3 b) { return {a.x + b.x, a.y + b.y, a.z + b.z}; }
D3 operator-(D3 a, D3 b) { return {a.x - b.x, a.y - b.y, a.z - b.z}; }
D3 operator*(D3 a, double s) { return {a.x * s, a.y * s, a.z * s}; }
double dot(D3 a, D3 b) { return a.x * b.x + a.y * b.y + a.z * b.z; }
D3 cross(D3 a, D3 b) {
    return {a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x};
}
double len(D3 a) { return std::sqrt(dot(a, a)); }
D3 norm(D3 a) {
    double l = len(a);
    return l > 0 ? a * (1.0 / l) : D3{0, 0, 1};
}

constexpr double kEps = 1e-7;   // plane-distance tolerance (world units)
constexpr double kWeld = 1e-6;  // vertex welding tolerance (world units)
constexpr double kArea = 1e-12; // degenerate-triangle area floor

struct Plane {
    D3 n{0, 0, 1};  // outward unit normal
    double d = 0;   // n.p + d = 0; inside is n.p + d <= 0
};

double plane_dist(const Plane& p, D3 v) { return dot(p.n, v) + p.d; }

/// Outward plane of a solid face, from its first three non-collinear
/// vertices. False when the face has no usable triangle.
bool face_plane(const Solid& s, const SolidFace& f, Plane& out) {
    if (f.v.size() < 3) return false;
    // Use the best-conditioned triple, not the first one: the first
    // three vertices of a face can be nearly collinear (three points
    // along an intersection curve), and then the plane from them is
    // dominated by float noise -- a genuinely planar face fails the
    // planarity test with a phantom deviation of ~0.02. The triple
    // with the largest cross product defines the face's plane.
    const size_t n = f.v.size();
    double best = 0;
    D3 best_n{0, 0, 0};
    D3 best_a{0, 0, 0};
    for (size_t i = 0; i < n; ++i) {
        const D3 a = d3(s.verts[f.v[i]]);
        const D3 b = d3(s.verts[f.v[(i + 1) % n]]);
        const D3 c = d3(s.verts[f.v[(i + 2) % n]]);
        const D3 cr = cross(b - a, c - a);
        const double l = len(cr);
        if (l > best) {
            best = l;
            best_n = cr;
            best_a = a;
        }
    }
    if (best < 1e-14) return false;
    out.n = best_n * (1.0 / best);
    out.d = -dot(out.n, best_a);
    return true;
}

std::vector<Plane> solid_planes(const Solid& s) {
    std::vector<Plane> ps;
    for (const SolidFace& f : s.faces) {
        Plane p;
        if (face_plane(s, f, p)) ps.push_back(p);
    }
    return ps;
}

double tri_area(D3 a, D3 b, D3 c) { return 0.5 * len(cross(b - a, c - a)); }

/// One triangle of a solid's surface, carrying the outward normal of
/// the face it came from. The normal survives every split, because
/// classification needs to know which side of the fragment is
/// material: a fragment is classified by sampling just outside and
/// just inside it along this normal.
struct Tri {
    D3 a, b, c;
    D3 n{0, 0, 1};
};

double point_seg_dist(D3 p, D3 a, D3 b, double& t_out);

/// --- Segment-based splitting -------------------------------------------
/// Why segments, not planes: splitting a triangle by every plane it
/// straddles multiplies fragments combinatorially -- a sphere
/// triangle near the intersection curve straddles a dozen planes,
/// and each split doubles the pieces, so a sphere-vs-sphere boolean
/// blew past 65536 fragments. The intersection of the two surfaces
/// is what actually separates inside from outside, so split along
/// that instead: the intersection segment of each overlapping
/// triangle pair, grouped into chains, each chain cutting its
/// triangle into pieces that lie entirely inside or outside the
/// other solid. A triangle near the curve meets only a handful of
/// segments, so the piece count stays small.

/// Barycentric inside test for a point in a triangle's plane, tolerant.
bool point_in_tri(D3 p, const Tri& t) {
    const D3 v0 = t.b - t.a, v1 = t.c - t.a, v2 = p - t.a;
    const double d00 = dot(v0, v0), d01 = dot(v0, v1), d11 = dot(v1, v1);
    const double d20 = dot(v2, v0), d21 = dot(v2, v1);
    const double den = d00 * d11 - d01 * d01;
    if (std::fabs(den) < 1e-18) return false;
    const double u = (d11 * d20 - d01 * d21) / den;
    const double v = (d00 * d21 - d01 * d20) / den;
    return u >= -1e-9 && v >= -1e-9 && u + v <= 1.0 + 1e-9;
}

/// Intersection segment of two triangles, or false when they do not
/// meet in a segment (disjoint, touching at a point, or coplanar).
/// Coplanar pairs are skipped on purpose: where the two surfaces lie
/// in the same plane over the same area, the coincident-patch logic
/// in solid_boolean owns that patch, and no segment is needed to
/// separate inside from outside there. Candidates are the points
/// where one triangle's edges cross the other's plane and land
/// inside the other triangle; the segment is the extreme pair along
/// the line where the two planes meet.
bool tri_tri_segment(const Tri& t, const Tri& u, D3& p, D3& q) {
    const D3 n1 = norm(cross(t.b - t.a, t.c - t.a));
    const D3 n2 = norm(cross(u.b - u.a, u.c - u.a));
    if (len(n1) < 1e-12 || len(n2) < 1e-12) return false;
    if (std::fabs(std::fabs(dot(n1, n2)) - 1.0) < 1e-12) return false;
    const Plane pt{n1, -dot(n1, t.a)};
    const Plane pu{n2, -dot(n2, u.a)};
    const D3 dir = norm(cross(n1, n2));
    std::vector<D3> cand;
    auto add_crossings = [&](const Tri& src, const Plane& pl, const Tri& inside) {
        const D3 vs[3] = {src.a, src.b, src.c};
        for (int e = 0; e < 3; ++e) {
            const D3 a = vs[e], b = vs[(e + 1) % 3];
            const double da = plane_dist(pl, a), db = plane_dist(pl, b);
            if (std::fabs(da) <= 1e-9) {
                if (point_in_tri(a, inside)) cand.push_back(a);
            }
            if ((da < -1e-9 && db > 1e-9) || (da > 1e-9 && db < -1e-9)) {
                const double tt = da / (da - db);
                const D3 x = a + (b - a) * tt;
                if (point_in_tri(x, inside)) cand.push_back(x);
            }
        }
    };
    add_crossings(t, pu, u);
    add_crossings(u, pt, t);
    std::vector<D3> pts;
    for (const D3& c : cand) {
        bool dup = false;
        for (const D3& o : pts)
            if (len(c - o) <= 1e-9) {
                dup = true;
                break;
            }
        if (!dup) pts.push_back(c);
    }
    if (pts.size() < 2) return false;
    std::sort(pts.begin(), pts.end(),
              [&](const D3& a, const D3& b) { return dot(dir, a) < dot(dir, b); });
    p = pts.front();
    q = pts.back();
    return len(q - p) > 1e-9;
}

/// One piece of a split triangle: vertices in order, plus the source
/// triangle's normal (classification samples along it).
struct Poly {
    std::vector<D3> v;
    D3 n{0, 0, 1};
};

double poly_area(const std::vector<D3>& poly) {
    D3 s{0, 0, 0};
    for (size_t i = 0; i < poly.size(); ++i)
        s = s + cross(poly[i], poly[(i + 1) % poly.size()]);
    return 0.5 * len(s);
}

/// Triangulate a simple polygon (convex or not) by ear clipping.
/// A fan is NOT enough here: a chain cut can leave a piece with a
/// reflex vertex where the chain meets the boundary, and fanning
/// such a piece from its first vertex produces triangles that cover
/// area outside the piece -- duplicated, overlapping faces in the
/// boolean result. Ear clipping only ever emits triangles inside
/// the polygon. Projects to 2D in the polygon's plane first; the
/// pieces are small (a handful of vertices), so the O(n^2) scan is
/// cheap.
void triangulate_poly(const std::vector<D3>& poly, const D3& n, std::vector<Tri>& out) {
    if (poly.size() < 3) return;
    if (poly.size() == 3) {
        const Tri t{poly[0], poly[1], poly[2], n};
        if (tri_area(t.a, t.b, t.c) > kArea) out.push_back(t);
        return;
    }
    // 2D basis in the polygon's plane.
    D3 u = poly[1] - poly[0];
    if (len(u) < 1e-12) u = poly[2] - poly[0];
    u = norm(u);
    const D3 v = norm(cross(n, u));
    struct P2 {
        double x, y;
    };
    std::vector<P2> pts;
    for (const D3& p : poly) pts.push_back({dot(p, u), dot(p, v)});
    auto cross2 = [](const P2& a, const P2& b, const P2& c) {
        return (b.x - a.x) * (c.y - a.y) - (b.y - a.y) * (c.x - a.x);
    };
    // Signed area; reverse to CCW in 2D if needed.
    double area2 = 0;
    for (size_t i = 0; i < pts.size(); ++i) {
        const P2& a = pts[i];
        const P2& b = pts[(i + 1) % pts.size()];
        area2 += a.x * b.y - b.x * a.y;
    }
    std::vector<D3> verts = poly;
    std::vector<P2> xy = pts;
    if (area2 < 0) {
        std::reverse(verts.begin(), verts.end());
        std::reverse(xy.begin(), xy.end());
    }
    auto point_in_tri2 = [&](const P2& p, const P2& a, const P2& b, const P2& c) {
        // Inside OR on an edge blocks the ear: a vertex lying exactly
        // on the ear's diagonal (chain points along a straight
        // intersection curve do this constantly) otherwise lets the
        // clip overlap the neighbouring piece. A point coincident
        // with an ear vertex (a bridge endpoint in a holed piece)
        // does not block.
        auto near = [](const P2& p, const P2& q) {
            return std::fabs(p.x - q.x) < 1e-12 && std::fabs(p.y - q.y) < 1e-12;
        };
        if (near(p, a) || near(p, b) || near(p, c)) return false;
        const double d0 = cross2(p, a, b), d1 = cross2(p, b, c), d2 = cross2(p, c, a);
        return d0 >= -1e-12 && d1 >= -1e-12 && d2 >= -1e-12;
    };
    std::vector<int> idx(verts.size());
    for (size_t i = 0; i < idx.size(); ++i) idx[i] = static_cast<int>(i);
    // Prune collinear vertices lying between their neighbours
    // (chain points along a straight edge): they carry no area, and
    // leaving them in stalls ear clipping. The T-junction splitter
    // reintroduces them where the other side needs them.
    auto prune_collinear = [&]() {
        bool changed = true;
        while (changed && idx.size() > 3) {
            changed = false;
            for (size_t k = 0; k < idx.size(); ++k) {
                const P2& a = xy[static_cast<size_t>(idx[(k + idx.size() - 1) % idx.size()])];
                const P2& b = xy[static_cast<size_t>(idx[k])];
                const P2& c = xy[static_cast<size_t>(idx[(k + 1) % idx.size()])];
                if (std::fabs(cross2(a, b, c)) > 1e-12) continue;
                const double dot = (b.x - a.x) * (b.x - c.x) +
                                   (b.y - a.y) * (b.y - c.y);
                if (dot <= 0) {
                    idx.erase(idx.begin() + static_cast<long>(k));
                    changed = true;
                    break;
                }
            }
        }
    };
    prune_collinear();
    while (idx.size() > 3) {
        bool clipped = false;
        for (size_t k = 0; k < idx.size(); ++k) {
            const int ia = idx[(k + idx.size() - 1) % idx.size()];
            const int ib = idx[k];
            const int ic = idx[(k + 1) % idx.size()];
            // Convex corner?
            if (cross2(xy[static_cast<size_t>(ia)], xy[static_cast<size_t>(ib)],
                       xy[static_cast<size_t>(ic)]) <= 1e-12)
                continue;
            bool blocked = false;
            for (size_t j = 0; j < idx.size(); ++j) {
                const int io = idx[j];
                if (io == ia || io == ib || io == ic) continue;
                if (point_in_tri2(xy[static_cast<size_t>(io)], xy[static_cast<size_t>(ia)],
                                  xy[static_cast<size_t>(ib)],
                                  xy[static_cast<size_t>(ic)])) {
                    blocked = true;
                    break;
                }
            }
            // The ear diagonal must lie inside the remaining polygon:
            // a convex corner with no vertex inside the ear can still
            // have its diagonal crossing the boundary of a weakly
            // simple piece (bridged hole, collinear chain points),
            // and clipping it overlaps the neighbouring piece —
            // measured as non-manifold edges along a torus/box
            // intersection curve (v4.0 slice 12).
            if (!blocked) {
                const P2& pa = xy[static_cast<size_t>(ia)];
                const P2& pc = xy[static_cast<size_t>(ic)];
                for (size_t j = 0; j < idx.size() && !blocked; ++j) {
                    const int ie0 = idx[j];
                    const int ie1 = idx[(j + 1) % idx.size()];
                    if (ie0 == ia || ie0 == ic || ie1 == ia || ie1 == ic)
                        continue;
                    const P2& pe0 = xy[static_cast<size_t>(ie0)];
                    const P2& pe1 = xy[static_cast<size_t>(ie1)];
                    const double d1 = cross2(pa, pc, pe0);
                    const double d2 = cross2(pa, pc, pe1);
                    const double d3 = cross2(pe0, pe1, pa);
                    const double d4 = cross2(pe0, pe1, pc);
                    if (((d1 > 1e-12 && d2 < -1e-12) ||
                         (d1 < -1e-12 && d2 > 1e-12)) &&
                        ((d3 > 1e-12 && d4 < -1e-12) ||
                         (d3 < -1e-12 && d4 > 1e-12)))
                        blocked = true;
                }
                if (!blocked) {
                    // Diagonal midpoint inside the remaining polygon?
                    const double mx = (pa.x + pc.x) * 0.5;
                    const double my = (pa.y + pc.y) * 0.5;
                    bool inside = false;
                    for (size_t j = 0, jj = idx.size() - 1; j < idx.size();
                         jj = j++) {
                        const P2& pi = xy[static_cast<size_t>(idx[j])];
                        const P2& pj = xy[static_cast<size_t>(idx[jj])];
                        if ((pi.y > my) != (pj.y > my) &&
                            mx < (pj.x - pi.x) * (my - pi.y) / (pj.y - pi.y) +
                                     pi.x)
                            inside = !inside;
                    }
                    if (!inside) blocked = true;
                }
            }
            if (blocked) continue;
            const Tri t{verts[static_cast<size_t>(ia)], verts[static_cast<size_t>(ib)],
                        verts[static_cast<size_t>(ic)], n};
            if (tri_area(t.a, t.b, t.c) > kArea) out.push_back(t);
            idx.erase(idx.begin() + static_cast<long>(k));
            clipped = true;
            break;
        }
        if (!clipped) {
            // Ear clipping stalled. Prune collinear remainder
            // vertices and retry before any fan: fanning a
            // non-convex remainder covers ground outside the piece.
            const size_t before = idx.size();
            prune_collinear();
            if (idx.size() != before) continue;
            // Last resort: fan the REMAINING polygon only. Fanning
            // the whole original polygon on top of the ears already
            // emitted duplicates the piece's surface, which is
            // exactly how a loft/box union came out non-manifold
            // along the intersection curve (v4.0 slice 12).
            for (size_t i = 1; i + 1 < idx.size(); ++i) {
                const Tri t{verts[static_cast<size_t>(idx[0])],
                            verts[static_cast<size_t>(idx[i])],
                            verts[static_cast<size_t>(idx[i + 1])], n};
                if (tri_area(t.a, t.b, t.c) > kArea) out.push_back(t);
            }
            return;
        }
    }
    const Tri t{verts[static_cast<size_t>(idx[0])], verts[static_cast<size_t>(idx[1])],
                verts[static_cast<size_t>(idx[2])], n};
    if (tri_area(t.a, t.b, t.c) > kArea) out.push_back(t);
}

/// Group segments into maximal chains (polylines). Endpoints are
/// welded within 1e-6: the same geometric point is computed two ways
/// (one side's edge crossing the other's plane, and the reverse),
/// and the two floats differ by rounding. Open chains (endpoints on
/// the triangle boundary) and closed loops (a whole intersection
/// curve inside one face — a torus tube poking through a box face)
/// are returned separately; both split the triangle (v4.0 slice
/// 12). A vertex where more than two segments meet (a star: a
/// vertex of one solid lying exactly in a face of the other) is
/// still refused with an error, not silently mishandled.
bool build_chains(const std::vector<std::pair<D3, D3>>& segs,
                  std::vector<std::vector<D3>>& chains,
                  std::vector<std::vector<D3>>& loops, std::string& err) {
    std::vector<D3> nodes;
    auto node_id = [&](D3 p) -> int {
        for (size_t i = 0; i < nodes.size(); ++i)
            if (len(p - nodes[i]) <= 1e-6) return static_cast<int>(i);
        nodes.push_back(p);
        return static_cast<int>(nodes.size()) - 1;
    };
    struct Edge {
        int a, b;
    };
    std::vector<Edge> edges;
    std::vector<std::vector<int>> adj;
    for (const auto& s : segs) {
        const int a = node_id(s.first), b = node_id(s.second);
        if (a == b) continue;
        const int ei = static_cast<int>(edges.size());
        edges.push_back({a, b});
        if (static_cast<int>(adj.size()) <= std::max(a, b))
            adj.resize(static_cast<size_t>(std::max(a, b)) + 1);
        adj[static_cast<size_t>(a)].push_back(ei);
        adj[static_cast<size_t>(b)].push_back(ei);
    }
    for (size_t i = 0; i < adj.size(); ++i) {
        if (adj[i].size() > 2) {
            err = "boolean: intersection segments meet in a star (a vertex of one "
                  "solid lies in a face of the other with more than two incident "
                  "segments); refusing rather than guessing the topology";
            return false;
        }
    }
    std::vector<char> used(edges.size(), 0);
    for (size_t start = 0; start < adj.size(); ++start) {
        if (adj[start].size() != 1) continue;
        std::vector<D3> chain;
        int cur = static_cast<int>(start);
        int prev_edge = -1;
        chain.push_back(nodes[cur]);
        while (true) {
            int next_edge = -1;
            for (int ei : adj[static_cast<size_t>(cur)])
                if (ei != prev_edge && !used[static_cast<size_t>(ei)]) {
                    next_edge = ei;
                    break;
                }
            if (next_edge < 0) break;
            used[static_cast<size_t>(next_edge)] = 1;
            const Edge& e = edges[static_cast<size_t>(next_edge)];
            cur = e.a == cur ? e.b : e.a;
            chain.push_back(nodes[static_cast<size_t>(cur)]);
            prev_edge = next_edge;
            if (adj[static_cast<size_t>(cur)].size() == 1) break;
        }
        if (chain.size() >= 2) chains.push_back(chain);
    }
    // Whatever remains is closed loops: every node on a remaining
    // edge has degree 2 (stars were refused above, open chains are
    // consumed), so walk each cycle once.
    for (size_t ei = 0; ei < edges.size(); ++ei) {
        if (used[ei]) continue;
        std::vector<D3> loop;
        int cur = edges[ei].a;
        int prev_edge = -1;
        while (true) {
            loop.push_back(nodes[static_cast<size_t>(cur)]);
            int next_edge = -1;
            for (int e2 : adj[static_cast<size_t>(cur)])
                if (e2 != prev_edge && !used[static_cast<size_t>(e2)]) {
                    next_edge = e2;
                    break;
                }
            if (next_edge < 0) break;
            used[static_cast<size_t>(next_edge)] = 1;
            const Edge& e = edges[static_cast<size_t>(next_edge)];
            cur = e.a == cur ? e.b : e.a;
            prev_edge = next_edge;
            if (cur == edges[ei].a) break;
        }
        if (loop.size() >= 3) {
            loops.push_back(loop);
        } else {
            err = "boolean: intersection segments form a degenerate loop "
                  "inside a face; refusing rather than guessing the topology";
            return false;
        }
    }
    return true;
}

/// Insert point p into a polygon's boundary if it lies on an edge
/// (within 1e-6), snapping it onto the edge so the piece stays
/// exactly on the boundary. Returns the vertex index, or -1 when p
/// is not on the boundary.
int insert_boundary_point(std::vector<D3>& poly, D3 p) {
    for (size_t i = 0; i < poly.size(); ++i)
        if (len(p - poly[i]) <= 1e-6) return static_cast<int>(i);
    for (size_t i = 0; i < poly.size(); ++i) {
        const D3 a = poly[i], b = poly[(i + 1) % poly.size()];
        double tt = 0;
        if (point_seg_dist(p, a, b, tt) <= 1e-6 && tt > 1e-9 && tt < 1.0 - 1e-9) {
            poly.insert(poly.begin() + static_cast<long>(i) + 1, a + (b - a) * tt);
            return static_cast<int>(i) + 1;
        }
    }
    return -1;
}

/// Is point p on this polygon's boundary (a vertex, or on an edge)?
bool point_on_poly_boundary(const std::vector<D3>& poly, D3 p) {
    for (size_t i = 0; i < poly.size(); ++i)
        if (len(p - poly[i]) <= 1e-6) return true;
    for (size_t i = 0; i < poly.size(); ++i) {
        double tt = 0;
        if (point_seg_dist(p, poly[i], poly[(i + 1) % poly.size()], tt) <= 1e-6) return true;
    }
    return false;
}

/// Split a polygon along a polyline chain whose endpoints lie on the
/// polygon's boundary, into the two polygons on either side of the
/// chain. Both keep the polygon's winding.
bool split_poly_by_chain(const std::vector<D3>& poly, const std::vector<D3>& chain,
                         std::vector<D3>& o1, std::vector<D3>& o2) {
    if (chain.size() < 2) return false;
    std::vector<D3> work = poly;
    // Insert both endpoints first, then find their indices: inserting
    // the second endpoint shifts the array, so an index taken before
    // the second insertion points at the wrong vertex.
    if (insert_boundary_point(work, chain.front()) < 0) return false;
    if (insert_boundary_point(work, chain.back()) < 0) return false;
    auto find_vertex = [&](D3 p) {
        int best = -1;
        double bd = 1e-6;
        for (size_t i = 0; i < work.size(); ++i) {
            const double d = len(p - work[i]);
            if (d <= bd) {
                bd = d;
                best = static_cast<int>(i);
            }
        }
        return best;
    };
    const int i0 = find_vertex(chain.front());
    const int i1 = find_vertex(chain.back());
    if (i0 < 0 || i1 < 0 || i0 == i1) return false;
    const size_t n = work.size();
    std::vector<D3> arc_a, arc_b;
    for (size_t j = static_cast<size_t>(i0);; j = (j + 1) % n) {
        arc_a.push_back(work[j]);
        if (j == static_cast<size_t>(i1)) break;
    }
    for (size_t j = static_cast<size_t>(i1);; j = (j + 1) % n) {
        arc_b.push_back(work[j]);
        if (j == static_cast<size_t>(i0)) break;
    }
    o1 = arc_a;
    for (size_t k = chain.size() - 1; k >= 2; --k) o1.push_back(chain[k - 1]);
    o2 = arc_b;
    for (size_t k = 1; k + 1 < chain.size(); ++k) o2.push_back(chain[k]);
    return true;
}

/// Split a polygon along a chain, returning all resulting pieces. A
/// chain that touches the polygon's boundary at an interior point is
/// broken there first: the part of the chain that runs along the
/// boundary does not cut anything, and the remaining parts are
/// applied as separate cuts. Without this, the split produces a
/// polygon whose boundary runs out along the boundary edge and back
/// again (a doubled-back "slit"), and ear-clipping that polygon
/// emits triangles outside the piece -- duplicated, overlapping
/// faces in the boolean result. A chain whose endpoints are not both
/// on this polygon returns false, so the caller can try another piece.
bool split_poly_by_chain_all(const std::vector<D3>& poly, const std::vector<D3>& chain,
                             std::vector<std::vector<D3>>& out) {
    for (size_t k = 1; k + 1 < chain.size(); ++k) {
        if (point_on_poly_boundary(poly, chain[k])) {
            std::vector<D3> first(chain.begin(), chain.begin() + static_cast<long>(k) + 1);
            std::vector<D3> second(chain.begin() + static_cast<long>(k), chain.end());
            std::vector<std::vector<D3>> mid;
            if (!split_poly_by_chain_all(poly, first, mid)) return false;
            out.clear();
            bool any = false;
            for (const auto& m : mid) {
                std::vector<std::vector<D3>> sub;
                if (split_poly_by_chain_all(m, second, sub)) {
                    any = true;
                    out.insert(out.end(), sub.begin(), sub.end());
                } else {
                    out.push_back(m);
                }
            }
            if (!any) return false;
            return true;
        }
    }
    std::vector<D3> o1, o2;
    if (!split_poly_by_chain(poly, chain, o1, o2)) return false;
    out = {o1, o2};
    return true;
}

/// Split a polygon by a closed loop lying inside it (a whole
/// intersection curve inside one face): the inside piece is the
/// loop itself, the outside piece is the polygon with a hole,
/// expressed as one weakly-simple polygon by bridging the loop to
/// the outer boundary (bridge edge traversed both ways). Ear
/// clipping triangulates the bridged polygon; the bridge vertices
/// appear twice and the weld below rejoins them. The loop is
/// oriented to match the polygon for the inside piece and reversed
/// in the bridge, so both pieces keep the polygon's winding.
bool split_poly_by_loop(const std::vector<D3>& poly,
                        const std::vector<D3>& loop_in, D3 normal,
                        std::vector<D3>& inside, std::vector<D3>& outside) {
    if (poly.size() < 3 || loop_in.size() < 3) return false;
    std::vector<D3> loop = loop_in;
    auto signed_area = [&](const std::vector<D3>& p) {
        D3 n{0, 0, 0};
        for (size_t i = 0; i < p.size(); ++i)
            n = n + cross(p[i], p[(i + 1) % p.size()]);
        return dot(n, normal);
    };
    if (signed_area(loop) * signed_area(poly) < 0)
        std::reverse(loop.begin(), loop.end());
    inside = loop;
    // Bridge from the closest outer/loop vertex pair.
    size_t bi = 0, bj = 0;
    double best = 1e300;
    for (size_t i = 0; i < poly.size(); ++i)
        for (size_t j = 0; j < loop.size(); ++j) {
            const double d = len(poly[i] - loop[j]);
            if (d < best) {
                best = d;
                bi = i;
                bj = j;
            }
        }
    outside.clear();
    for (size_t i = 0; i <= bi; ++i) outside.push_back(poly[i]);
    // Loop reversed (hole boundary), starting and ending at bj.
    for (size_t k = 0; k < loop.size(); ++k)
        outside.push_back(loop[(bj + loop.size() - k) % loop.size()]);
    outside.push_back(loop[bj]);
    outside.push_back(poly[bi]);
    for (size_t i = bi + 1; i < poly.size(); ++i) outside.push_back(poly[i]);
    return true;
}

/// Is a point inside a planar polygon (projected ray cast)?
bool point_in_poly(D3 p, const std::vector<D3>& poly, D3 normal) {
    D3 u = poly[1] - poly[0];
    if (len(u) < 1e-12) u = poly[2] - poly[0];
    u = norm(u);
    const D3 v = norm(cross(normal, u));
    const double px = dot(p, u), py = dot(p, v);
    bool inside = false;
    for (size_t i = 0, j = poly.size() - 1; i < poly.size(); j = i++) {
        const double xi = dot(poly[i], u), yi = dot(poly[i], v);
        const double xj = dot(poly[j], u), yj = dot(poly[j], v);
        if ((yi > py) != (yj > py) &&
            px < (xj - xi) * (py - yi) / (yj - yi) + xi)
            inside = !inside;
    }
    return inside;
}

/// Split every triangle of one side along its intersection segments
/// with the other side's triangles. A triangle with no segments is
/// kept whole; a triangle the chains cut is replaced by its pieces,
/// each lying entirely inside or outside the other solid. The
/// broad phase is an AABB overlap test per triangle pair.
bool split_by_segments(const std::vector<Tri>& tris, const std::vector<Tri>& other,
                       std::vector<Poly>& out, std::string& err) {
    struct Box {
        D3 lo, hi;
    };
    std::vector<Box> oboxes;
    oboxes.reserve(other.size());
    for (const Tri& u : other) {
        Box b{u.a, u.a};
        for (const D3* v : {&u.b, &u.c}) {
            b.lo.x = std::min(b.lo.x, v->x);
            b.lo.y = std::min(b.lo.y, v->y);
            b.lo.z = std::min(b.lo.z, v->z);
            b.hi.x = std::max(b.hi.x, v->x);
            b.hi.y = std::max(b.hi.y, v->y);
            b.hi.z = std::max(b.hi.z, v->z);
        }
        oboxes.push_back(b);
    }
    for (const Tri& t : tris) {
        D3 tlo = t.a, thi = t.a;
        for (const D3* v : {&t.b, &t.c}) {
            tlo.x = std::min(tlo.x, v->x);
            tlo.y = std::min(tlo.y, v->y);
            tlo.z = std::min(tlo.z, v->z);
            thi.x = std::max(thi.x, v->x);
            thi.y = std::max(thi.y, v->y);
            thi.z = std::max(thi.z, v->z);
        }
        std::vector<std::pair<D3, D3>> segs;
        for (size_t j = 0; j < other.size(); ++j) {
            const Box& b = oboxes[j];
            if (b.lo.x > thi.x + 1e-9 || b.hi.x < tlo.x - 1e-9 || b.lo.y > thi.y + 1e-9 ||
                b.hi.y < tlo.y - 1e-9 || b.lo.z > thi.z + 1e-9 || b.hi.z < tlo.z - 1e-9)
                continue;
            D3 p, q;
            if (tri_tri_segment(t, other[j], p, q)) segs.push_back({p, q});
        }
        // Dedupe segments: the same intersection segment is computed
        // once per triangle of the other solid that contains it, and
        // a segment lying on a shared edge of two adjacent triangles
        // is computed twice. Left in, the duplicate makes its two
        // endpoints degree-2 nodes, which build_chains reads as a
        // closed loop.
        {
            std::vector<std::pair<D3, D3>> uniq;
            for (const auto& s : segs) {
                bool dup = false;
                for (const auto& o : uniq) {
                    const bool fwd = len(s.first - o.first) <= 1e-6 && len(s.second - o.second) <= 1e-6;
                    const bool rev = len(s.first - o.second) <= 1e-6 && len(s.second - o.first) <= 1e-6;
                    if (fwd || rev) {
                        dup = true;
                        break;
                    }
                }
                if (!dup) uniq.push_back(s);
            }
            segs.swap(uniq);
        }
        if (segs.empty()) {
            out.push_back(Poly{{t.a, t.b, t.c}, t.n});
            continue;
        }
        std::vector<std::vector<D3>> chains, loops;
        if (!build_chains(segs, chains, loops, err)) return false;
        std::vector<std::vector<D3>> pieces = {{t.a, t.b, t.c}};
        for (const auto& chain : chains) {
            bool split = false;
            for (size_t pi = 0; pi < pieces.size(); ++pi) {
                std::vector<std::vector<D3>> sub;
                if (split_poly_by_chain_all(pieces[pi], chain, sub)) {
                    pieces[pi] = sub[0];
                    for (size_t s = 1; s < sub.size(); ++s) pieces.push_back(sub[s]);
                    split = true;
                    break;
                }
            }
            if (!split) {
                err = "boolean: an intersection chain does not lie on one piece "
                      "of a triangle; the two surfaces meet in a configuration "
                      "the splitter does not handle";
                return false;
            }
        }
        for (const auto& loop : loops) {
            bool split = false;
            for (size_t pi = 0; pi < pieces.size(); ++pi) {
                if (!point_in_poly(loop[0], pieces[pi], t.n)) continue;
                std::vector<D3> inside, outside;
                if (!split_poly_by_loop(pieces[pi], loop, t.n, inside, outside))
                    continue;
                pieces[pi] = outside;
                pieces.push_back(inside);
                split = true;
                break;
            }
            if (!split) {
                err = "boolean: an intersection loop does not lie inside one "
                      "piece of a triangle; the two surfaces meet in a "
                      "configuration the splitter does not handle";
                return false;
            }
        }
        for (const auto& pc : pieces)
            if (poly_area(pc) > kArea) out.push_back(Poly{pc, t.n});
    }
    return true;
}


/// --- Surface queries over a triangle soup (v4.0 slice 12) -------------
/// The manufacture-grade kernel classifies boolean fragments against
/// the other solid's actual surface, not against its face planes:
/// plane classification is exactly the convexity assumption that
/// refused every non-convex operand. A small BVH over the operand's
/// triangles serves ray-parity inside tests, closest-surface queries
/// (coincident-patch ownership) and the manufacture check's wall
/// thickness rays, so dense NURBS tessellations stay fast.

struct TriBvh {
    struct Node {
        D3 lo{0, 0, 0}, hi{0, 0, 0};
        int left = -1, right = -1;  // child node indices; -1 = leaf
        int start = 0, count = 0;   // leaf range into `order`
    };
    std::vector<Tri> tris;
    std::vector<int> order;
    std::vector<Node> nodes;
    D3 lo{0, 0, 0}, hi{0, 0, 0};

    TriBvh() = default;
    explicit TriBvh(const std::vector<Tri>& t) { build(t); }

    void build(const std::vector<Tri>& t) {
        tris = t;
        order.resize(tris.size());
        for (size_t i = 0; i < tris.size(); ++i) order[i] = static_cast<int>(i);
        nodes.clear();
        if (!tris.empty()) build_node(0, static_cast<int>(tris.size()));
        if (!nodes.empty()) {
            lo = nodes[0].lo;
            hi = nodes[0].hi;
        }
    }

    int build_node(int start, int count) {
        const int ni = static_cast<int>(nodes.size());
        nodes.push_back(Node());
        D3 nlo = tris[order[start]].a, nhi = nlo;
        D3 clo = nlo, chi = nlo;
        for (int i = start; i < start + count; ++i) {
            const Tri& t = tris[order[i]];
            const D3 c = (t.a + t.b + t.c) * (1.0 / 3.0);
            for (const D3* v : {&t.a, &t.b, &t.c}) {
                nlo.x = std::min(nlo.x, v->x);
                nlo.y = std::min(nlo.y, v->y);
                nlo.z = std::min(nlo.z, v->z);
                nhi.x = std::max(nhi.x, v->x);
                nhi.y = std::max(nhi.y, v->y);
                nhi.z = std::max(nhi.z, v->z);
            }
            clo.x = std::min(clo.x, c.x);
            clo.y = std::min(clo.y, c.y);
            clo.z = std::min(clo.z, c.z);
            chi.x = std::max(chi.x, c.x);
            chi.y = std::max(chi.y, c.y);
            chi.z = std::max(chi.z, c.z);
        }
        nodes[ni].lo = nlo;
        nodes[ni].hi = nhi;
        nodes[ni].start = start;
        nodes[ni].count = count;
        if (count <= 8) return ni;
        const D3 ext = chi - clo;
        const int axis = (ext.x >= ext.y && ext.x >= ext.z) ? 0 : (ext.y >= ext.z ? 1 : 2);
        const double span = axis == 0 ? ext.x : axis == 1 ? ext.y : ext.z;
        if (span < 1e-15) return ni;
        const int mid = start + count / 2;
        std::nth_element(order.begin() + start, order.begin() + mid,
                         order.begin() + start + count, [&](int i, int j) {
                             const Tri& a = tris[i];
                             const Tri& b = tris[j];
                             const double ca = axis == 0 ? a.a.x + a.b.x + a.c.x
                                               : axis == 1 ? a.a.y + a.b.y + a.c.y
                                                           : a.a.z + a.b.z + a.c.z;
                             const double cb = axis == 0 ? b.a.x + b.b.x + b.c.x
                                               : axis == 1 ? b.a.y + b.b.y + b.c.y
                                                           : b.a.z + b.b.z + b.c.z;
                             return ca < cb;
                         });
        const int left = build_node(start, mid - start);
        const int right = build_node(mid, start + count - mid);
        nodes[ni].left = left;
        nodes[ni].right = right;
        nodes[ni].count = 0;
        return ni;
    }

    static bool ray_box(D3 o, D3 d, D3 lo, D3 hi, double tmax) {
        double tmin = 0.0;
        const double ov[3] = {o.x, o.y, o.z};
        const double dv[3] = {d.x, d.y, d.z};
        const double lov[3] = {lo.x, lo.y, lo.z};
        const double hiv[3] = {hi.x, hi.y, hi.z};
        for (int i = 0; i < 3; ++i) {
            if (std::fabs(dv[i]) < 1e-15) {
                if (ov[i] < lov[i] || ov[i] > hiv[i]) return false;
                continue;
            }
            double t0 = (lov[i] - ov[i]) / dv[i];
            double t1 = (hiv[i] - ov[i]) / dv[i];
            if (t0 > t1) std::swap(t0, t1);
            tmin = std::max(tmin, t0);
            tmax = std::min(tmax, t1);
            if (tmin > tmax) return false;
        }
        return true;
    }

    /// Möller–Trumbore, both windings. On hit returns t along the
    /// (unit) direction and the barycentric coordinates.
    static bool ray_tri(D3 o, D3 d, const Tri& t, double& t_out, double& u_out,
                        double& v_out) {
        const D3 e1 = t.b - t.a, e2 = t.c - t.a;
        const D3 p = cross(d, e2);
        const double det = dot(e1, p);
        if (std::fabs(det) < 1e-15) return false;
        const double inv = 1.0 / det;
        const D3 s = o - t.a;
        const double u = dot(s, p) * inv;
        if (u < -1e-12 || u > 1.0 + 1e-12) return false;
        const D3 q = cross(s, e1);
        const double v = dot(d, q) * inv;
        if (v < -1e-12 || u + v > 1.0 + 1e-12) return false;
        const double tt = dot(e2, q) * inv;
        if (tt <= 1e-9) return false;
        t_out = tt;
        u_out = u;
        v_out = v;
        return true;
    }

    /// Count surface crossings along a ray. `degenerate` is set when
    /// a crossing lands on a triangle edge or vertex, where parity
    /// is ambiguous — the caller retries with another direction.
    int ray_crossings(D3 o, D3 d, bool& degenerate) const {
        degenerate = false;
        if (nodes.empty()) return 0;
        int hits = 0;
        std::vector<int> stack{0};
        while (!stack.empty()) {
            const int ni = stack.back();
            stack.pop_back();
            const Node& n = nodes[ni];
            if (!ray_box(o, d, n.lo, n.hi, 1e30)) continue;
            if (n.left >= 0) {
                stack.push_back(n.left);
                stack.push_back(n.right);
                continue;
            }
            for (int i = n.start; i < n.start + n.count; ++i) {
                double t, u, v;
                if (!ray_tri(o, d, tris[order[i]], t, u, v)) continue;
                const double w = 1.0 - u - v;
                if (std::min(u, std::min(v, w)) < 1e-9) degenerate = true;
                ++hits;
            }
        }
        return hits;
    }

    /// Nearest surface hit along a ray with t > tmin, or -1.
    double ray_first_hit(D3 o, D3 d, double tmin) const {
        if (nodes.empty()) return -1.0;
        double best = -1.0;
        std::vector<int> stack{0};
        while (!stack.empty()) {
            const int ni = stack.back();
            stack.pop_back();
            const Node& n = nodes[ni];
            if (!ray_box(o, d, n.lo, n.hi, best > 0 ? best : 1e30)) continue;
            if (n.left >= 0) {
                stack.push_back(n.left);
                stack.push_back(n.right);
                continue;
            }
            for (int i = n.start; i < n.start + n.count; ++i) {
                double t, u, v;
                if (!ray_tri(o, d, tris[order[i]], t, u, v)) continue;
                if (t <= tmin) continue;
                if (best < 0 || t < best) best = t;
            }
        }
        return best;
    }

    static D3 closest_on_tri(D3 p, const Tri& t) {
        // Ericson's closest-point-on-triangle (Real-Time Collision
        // Detection), in double precision.
        const D3 ab = t.b - t.a, ac = t.c - t.a, ap = p - t.a;
        const double d1 = dot(ab, ap), d2 = dot(ac, ap);
        if (d1 <= 0 && d2 <= 0) return t.a;
        const D3 bp = p - t.b;
        const double d3 = dot(ab, bp), d4 = dot(ac, bp);
        if (d3 >= 0 && d4 <= d3) return t.b;
        const double vc = d1 * d4 - d3 * d2;
        if (vc <= 0 && d1 >= 0 && d3 <= 0) {
            const double v = d1 / (d1 - d3);
            return t.a + ab * v;
        }
        const D3 cp = p - t.c;
        const double d5 = dot(ab, cp), d6 = dot(ac, cp);
        if (d6 >= 0 && d5 <= d6) return t.c;
        const double vb = d5 * d2 - d1 * d6;
        if (vb <= 0 && d2 >= 0 && d6 <= 0) {
            const double w = d2 / (d2 - d6);
            return t.a + ac * w;
        }
        const double va = d3 * d6 - d5 * d4;
        if (va <= 0 && (d4 - d3) >= 0 && (d5 - d6) >= 0) {
            const double w = (d4 - d3) / ((d4 - d3) + (d5 - d6));
            return t.b + (t.c - t.b) * w;
        }
        const double den = 1.0 / (va + vb + vc);
        const double v = vb * den, w = vc * den;
        return t.a + ab * v + ac * w;
    }

    /// Closest surface point; returns its distance and the triangle
    /// index (into `tris`), or -1 when the soup is empty.
    double closest(D3 p, D3& point_out, int& tri_out) const {
        tri_out = -1;
        if (nodes.empty()) return -1.0;
        double best2 = 1e300;
        std::vector<int> stack{0};
        while (!stack.empty()) {
            const int ni = stack.back();
            stack.pop_back();
            const Node& n = nodes[ni];
            // Squared distance to the node box: prune when it cannot
            // beat the current best.
            double d2 = 0;
            const double pv[3] = {p.x, p.y, p.z};
            const double lov[3] = {n.lo.x, n.lo.y, n.lo.z};
            const double hiv[3] = {n.hi.x, n.hi.y, n.hi.z};
            for (int i = 0; i < 3; ++i) {
                const double dd = pv[i] < lov[i] ? lov[i] - pv[i]
                                  : pv[i] > hiv[i] ? pv[i] - hiv[i]
                                                   : 0.0;
                d2 += dd * dd;
            }
            if (d2 > best2) continue;
            if (n.left >= 0) {
                stack.push_back(n.left);
                stack.push_back(n.right);
                continue;
            }
            for (int i = n.start; i < n.start + n.count; ++i) {
                const int ti = order[i];
                const D3 c = closest_on_tri(p, tris[ti]);
                const double cd2 = dot(p - c, p - c);
                if (cd2 < best2) {
                    best2 = cd2;
                    point_out = c;
                    tri_out = ti;
                }
            }
        }
        return std::sqrt(best2);
    }
};

/// Exact generalized winding number: 1 inside a closed outward
/// surface, 0 outside, fractional on the surface itself. Slow
/// (every triangle, one atan2 each) but unambiguous, so it is the
/// fallback when every ray direction crosses an edge exactly.
double winding_number(D3 p, const std::vector<Tri>& tris) {
    double sum = 0.0;
    for (const Tri& t : tris) {
        const D3 a = t.a - p, b = t.b - p, c = t.c - p;
        const double la = len(a), lb = len(b), lc = len(c);
        if (la < 1e-15 || lb < 1e-15 || lc < 1e-15) continue;
        const double num = dot(a, cross(b, c));
        const double den = la * lb * lc + dot(a, b) * lc + dot(b, c) * la +
                           dot(c, a) * lb;
        sum += 2.0 * std::atan2(num, den);
    }
    return sum / (4.0 * 3.14159265358979323846);
}

/// Is a point inside the closed surface? Ray parity over the BVH
/// with a handful of irrational-ish directions (an axis-aligned ray
/// through a tessellated surface hits edges constantly); a crossing
/// exactly on an edge makes that direction ambiguous and the next
/// is tried. If every direction is ambiguous, the exact winding
/// number decides. Points inside an enclosed void are outside the
/// material, which is the answer the boolean needs.
bool point_in_solid(D3 p, const TriBvh& bvh) {
    if (bvh.tris.empty()) return false;
    if (p.x < bvh.lo.x - 1e-9 || p.x > bvh.hi.x + 1e-9 || p.y < bvh.lo.y - 1e-9 ||
        p.y > bvh.hi.y + 1e-9 || p.z < bvh.lo.z - 1e-9 || p.z > bvh.hi.z + 1e-9)
        return false;
    static const D3 dirs[] = {
        norm(D3{1.0, 0.3713906763541037, 0.5293048575618712}),
        norm(D3{0.4142135623730951, 1.0, 0.7320508075688772}),
        norm(D3{0.6180339887498949, 0.2360679774997898, 1.0}),
        norm(D3{-1.0, 0.4494897427831781, 0.3162277660168379}),
        norm(D3{0.5773502691896258, -1.0, 0.4472135954999579}),
        norm(D3{0.2672612419124244, 0.5345224838248488, -1.0}),
    };
    for (const D3& d : dirs) {
        bool degenerate = false;
        const int hits = bvh.ray_crossings(p, d, degenerate);
        if (!degenerate) return (hits % 2) == 1;
    }
    return winding_number(p, bvh.tris) > 0.5;
}

/// True when every turn of the polygon agrees with the outward
/// normal (collinear turns allowed): the face is convex and a fan
/// triangulates it exactly.
bool face_is_convex(const std::vector<D3>& verts,
                    const std::vector<uint32_t>& face, D3 normal) {
    const size_t n = face.size();
    for (size_t i = 0; i < n; ++i) {
        const D3 p0 = verts[face[i]];
        const D3 p1 = verts[face[(i + 1) % n]];
        const D3 p2 = verts[face[(i + 2) % n]];
        if (dot(cross(p1 - p0, p2 - p1), normal) < -1e-12) return false;
    }
    return true;
}

/// Triangulate one planar polygonal face (by vertex index). A fan
/// is exact for a convex face and wrong for a non-convex one — it
/// covers area outside the face — so convex faces fan (the kernel's
/// original path, bit-for-bit) and non-convex faces ear-clip.
/// Returns false only for a face that cannot be triangulated
/// (degenerate), which solid_check already refuses.
bool ear_clip_face(const std::vector<D3>& verts,
                   const std::vector<uint32_t>& face, D3 normal,
                   std::vector<std::array<uint32_t, 3>>& out) {
    if (face.size() < 3) return false;
    if (face.size() == 3) {
        out.push_back({face[0], face[1], face[2]});
        return true;
    }
    if (face_is_convex(verts, face, normal)) {
        for (size_t i = 1; i + 1 < face.size(); ++i)
            out.push_back({face[0], face[i], face[i + 1]});
        return true;
    }
    D3 u = verts[face[1]] - verts[face[0]];
    if (len(u) < 1e-12) u = verts[face[2]] - verts[face[0]];
    u = norm(u);
    const D3 v = norm(cross(normal, u));
    struct P2 {
        double x, y;
    };
    std::vector<P2> xy;
    for (uint32_t vi : face) xy.push_back({dot(verts[vi], u), dot(verts[vi], v)});
    double area2 = 0;
    for (size_t i = 0; i < xy.size(); ++i) {
        const P2& a = xy[i];
        const P2& b = xy[(i + 1) % xy.size()];
        area2 += a.x * b.y - b.x * a.y;
    }
    std::vector<uint32_t> idx(face.size());
    for (size_t i = 0; i < idx.size(); ++i) idx[i] = static_cast<uint32_t>(i);
    if (area2 < 0) std::reverse(idx.begin(), idx.end());
    auto cross2 = [](const P2& a, const P2& b, const P2& c) {
        return (b.x - a.x) * (c.y - a.y) - (b.y - a.y) * (c.x - a.x);
    };
    auto point_in_tri2 = [&](const P2& p, const P2& a, const P2& b, const P2& c) {
        return cross2(p, a, b) > 1e-12 && cross2(p, b, c) > 1e-12 &&
               cross2(p, c, a) > 1e-12;
    };
    while (idx.size() > 3) {
        bool clipped = false;
        for (size_t k = 0; k < idx.size(); ++k) {
            const uint32_t ia = idx[(k + idx.size() - 1) % idx.size()];
            const uint32_t ib = idx[k];
            const uint32_t ic = idx[(k + 1) % idx.size()];
            if (cross2(xy[ia], xy[ib], xy[ic]) <= 1e-12) continue;
            bool blocked = false;
            for (uint32_t io : idx) {
                if (io == ia || io == ib || io == ic) continue;
                if (point_in_tri2(xy[io], xy[ia], xy[ib], xy[ic])) {
                    blocked = true;
                    break;
                }
            }
            if (blocked) continue;
            out.push_back({face[ia], face[ib], face[ic]});
            idx.erase(idx.begin() + static_cast<long>(k));
            clipped = true;
            break;
        }
        if (!clipped) {
            // Stalled on collinear points: fan the remaining polygon
            // rather than dropping the face (see triangulate_poly).
            for (size_t i = 1; i + 1 < idx.size(); ++i)
                out.push_back({face[idx[0]], face[idx[i]], face[idx[i + 1]]});
            return true;
        }
    }
    out.push_back({face[idx[0]], face[idx[1]], face[idx[2]]});
    return true;
}

/// Triangulate every face of a solid (ear-clipped, so non-convex
/// faces triangulate inside themselves). Each triangle carries its
/// face's outward normal: classification samples along it, so a
/// wrong normal classifies backwards.
std::vector<Tri> solid_triangles(const Solid& s) {
    std::vector<D3> verts;
    verts.reserve(s.verts.size());
    for (const Vec3& v : s.verts) verts.push_back(d3(v));
    std::vector<Tri> tris;
    for (const SolidFace& f : s.faces) {
        if (f.v.size() < 3) continue;
        const D3 n = d3(f.normal);
        std::vector<std::array<uint32_t, 3>> ft;
        if (!ear_clip_face(verts, f.v, n, ft)) continue;
        for (const auto& t : ft) {
            const Tri tri{verts[t[0]], verts[t[1]], verts[t[2]], n};
            if (tri_area(tri.a, tri.b, tri.c) > kArea) tris.push_back(tri);
        }
    }
    return tris;
}

D3 tri_centroid(const Tri& t) { return (t.a + t.b + t.c) * (1.0 / 3.0); }

/// Weld vertices within kWeld, merging by a 1e-6 grid with neighbour
/// search. Points computed from the same edge and plane are
/// bit-identical and land in the same cell; points computed two
/// different ways (the two sides of a boolean) land within kWeld.
struct WeldKey {
    long long x, y, z;
    bool operator==(const WeldKey& o) const { return x == o.x && y == o.y && z == o.z; }
};
struct WeldHash {
    size_t operator()(const WeldKey& k) const {
        size_t h = std::hash<long long>{}(k.x * 73856093LL ^ k.y * 19349663LL ^ k.z * 83492791LL);
        return h;
    }
};

std::vector<D3> weld_verts(const std::vector<D3>& in, std::vector<uint32_t>& remap) {
    std::vector<D3> out;
    std::unordered_map<WeldKey, std::vector<uint32_t>, WeldHash> grid;
    remap.assign(in.size(), 0);
    for (size_t i = 0; i < in.size(); ++i) {
        const D3& p = in[i];
        const long long cx = static_cast<long long>(std::floor(p.x / kWeld));
        const long long cy = static_cast<long long>(std::floor(p.y / kWeld));
        const long long cz = static_cast<long long>(std::floor(p.z / kWeld));
        uint32_t found = UINT32_MAX;
        for (long long dx = -1; dx <= 1 && found == UINT32_MAX; ++dx)
            for (long long dy = -1; dy <= 1 && found == UINT32_MAX; ++dy)
                for (long long dz = -1; dz <= 1 && found == UINT32_MAX; ++dz) {
                    auto it = grid.find(WeldKey{cx + dx, cy + dy, cz + dz});
                    if (it == grid.end()) continue;
                    for (uint32_t cand : it->second) {
                        if (len(p - out[cand]) <= kWeld) {
                            found = cand;
                            break;
                        }
                    }
                }
        if (found == UINT32_MAX) {
            found = static_cast<uint32_t>(out.size());
            out.push_back(p);
            grid[WeldKey{cx, cy, cz}].push_back(found);
        }
        remap[i] = found;
    }
    return out;
}

double point_seg_dist(D3 p, D3 a, D3 b, double& t_out) {
    const D3 ab = b - a;
    const double l2 = dot(ab, ab);
    double t = l2 > 0 ? dot(p - a, ab) / l2 : 0.0;
    t = std::max(0.0, std::min(1.0, t));
    t_out = t;
    return len(p - (a + ab * t));
}

/// Split triangle edges that a vertex lies on (a T-junction: one
/// side created the vertex, the other side's edge passes through
/// it). Without this the two sides of a boolean share no edge and
/// the result measures as an open surface.
///
/// Worklist form (v4.0 slice 12): the earlier pass-based version
/// fixed one junction per triangle per pass with a 20-pass cap, so
/// a dense NURBS tessellation — a lofted cylinder at the default
/// nv=32, whose stacked rows put dozens of vertices along one box
/// edge — never converged. Here every triangle is queued, split
/// children are re-queued immediately (a vertex can lie on the new
/// diagonal even when it lay on no original edge), and candidate
/// vertices come from a uniform grid over the triangle's bounds
/// instead of a scan of every vertex. Splitting creates no new
/// vertices, so a triangle once clean stays clean and the queue
/// drains; the split cap is a runaway guard, not a convergence
/// budget.
bool split_t_junctions(std::vector<std::array<uint32_t, 3>>& tris,
                       const std::vector<D3>& verts) {
    if (tris.empty() || verts.empty()) return true;
    D3 lo = verts[0], hi = verts[0];
    for (const D3& v : verts) {
        lo.x = std::min(lo.x, v.x);
        lo.y = std::min(lo.y, v.y);
        lo.z = std::min(lo.z, v.z);
        hi.x = std::max(hi.x, v.x);
        hi.y = std::max(hi.y, v.y);
        hi.z = std::max(hi.z, v.z);
    }
    const double diag = len(hi - lo);
    const double cell = std::max(diag / 128.0, 1e-9);
    auto cell_key = [&](D3 p) {
        return std::array<long long, 3>{
            static_cast<long long>(std::floor((p.x - lo.x) / cell)),
            static_cast<long long>(std::floor((p.y - lo.y) / cell)),
            static_cast<long long>(std::floor((p.z - lo.z) / cell))};
    };
    struct KeyHash {
        size_t operator()(const std::array<long long, 3>& k) const {
            return std::hash<long long>{}(k[0] * 73856093LL ^ k[1] * 19349663LL ^
                                          k[2] * 83492791LL);
        }
    };
    std::unordered_map<std::array<long long, 3>, std::vector<uint32_t>, KeyHash> grid;
    for (size_t i = 0; i < verts.size(); ++i)
        grid[cell_key(verts[i])].push_back(static_cast<uint32_t>(i));

    std::vector<int> queue;
    std::vector<char> inqueue;
    for (size_t i = 0; i < tris.size(); ++i) queue.push_back(static_cast<int>(i));
    inqueue.assign(tris.size(), 1);
    size_t head = 0;
    long long splits = 0;
    const long long kMaxSplits = 1000000;
    while (head < queue.size()) {
        const int ti = queue[head++];
        inqueue[ti] = 0;
        const auto t = tris[ti];
        // Candidate vertices: grid cells overlapping the triangle's
        // bounds (a vertex on an edge lies inside those bounds).
        D3 tlo = verts[t[0]], thi = verts[t[0]];
        for (int e = 1; e < 3; ++e) {
            const D3& v = verts[t[e]];
            tlo.x = std::min(tlo.x, v.x);
            tlo.y = std::min(tlo.y, v.y);
            tlo.z = std::min(tlo.z, v.z);
            thi.x = std::max(thi.x, v.x);
            thi.y = std::max(thi.y, v.y);
            thi.z = std::max(thi.z, v.z);
        }
        const auto klo = cell_key(tlo - D3{kWeld, kWeld, kWeld});
        const auto khi = cell_key(thi + D3{kWeld, kWeld, kWeld});
        bool split = false;
        for (long long cx = klo[0]; cx <= khi[0] && !split; ++cx)
            for (long long cy = klo[1]; cy <= khi[1] && !split; ++cy)
                for (long long cz = klo[2]; cz <= khi[2] && !split; ++cz) {
                    auto it = grid.find({cx, cy, cz});
                    if (it == grid.end()) continue;
                    for (uint32_t v : it->second) {
                        if (v == t[0] || v == t[1] || v == t[2]) continue;
                        for (int e = 0; e < 3; ++e) {
                            const uint32_t a = t[e], b = t[(e + 1) % 3],
                                           c = t[(e + 2) % 3];
                            double tt = 0;
                            const double d =
                                point_seg_dist(verts[v], verts[a], verts[b], tt);
                            // On-edge means on the edge, not merely
                            // near it: a vertex 2e-6 from an edge but
                            // across it (an intersection-curve point
                            // beside a triangulation diagonal) split
                            // as a T-junction overlaps the ear on
                            // the other side and makes the result
                            // non-manifold along the curve — measured
                            // on a torus/box union (v4.0 slice 12).
                            // Genuine T-junctions are exact by
                            // construction (segment endpoints on
                            // triangle edges, pruned collinear
                            // points), so the tolerance is tight.
                            if (d <= 1e-9 && tt > 1e-6 && tt < 1.0 - 1e-6) {
                                tris[ti] = {a, v, c};
                                tris.push_back({v, b, c});
                                inqueue.push_back(0);
                                const int child =
                                    static_cast<int>(tris.size()) - 1;
                                if (!inqueue[ti]) {
                                    queue.push_back(ti);
                                    inqueue[ti] = 1;
                                }
                                queue.push_back(child);
                                inqueue[child] = 1;
                                split = true;
                                if (++splits > kMaxSplits) return false;
                                break;
                            }
                        }
                        if (split) break;
                    }
                }
    }
    return true;
}

/// Merge coplanar adjacent triangles into larger convex polygons.
/// Best effort: triangles that cannot merge stay triangles, which is
/// still a valid B-Rep. Restores clean box faces (6 quads) after a
/// box boolean instead of leaving 12 triangles.
void merge_coplanar(Solid& s) {
    // One merge per pass: erasing a face shifts every later index,
    // so the edge map is rebuilt after each merge. The pass count is
    // generous on purpose -- a box boolean needs dozens of merges
    // to get from triangles back to 6 faces, and an 8-pass cap left
    // the union at 36 faces. Each pass is cheap (tens of edges).
    int merge_count = 0;
    for (int pass = 0; pass < 1000; ++pass) {
        // Edge -> faces using it.
        std::map<std::pair<uint32_t, uint32_t>, std::vector<int>> edge_faces;
        for (int fi = 0; fi < static_cast<int>(s.faces.size()); ++fi) {
            const auto& f = s.faces[fi];
            for (size_t i = 0; i < f.v.size(); ++i) {
                uint32_t a = f.v[i], b = f.v[(i + 1) % f.v.size()];
                if (a > b) std::swap(a, b);
                edge_faces[{a, b}].push_back(fi);
            }
        }
        bool merged = false;
        for (const auto& kv : edge_faces) {
            if (kv.second.size() != 2) continue;
            const int f1 = kv.second[0], f2 = kv.second[1];
            if (f1 == f2) continue;
            const SolidFace& a = s.faces[f1];
            const SolidFace& b = s.faces[f2];
            // Coplanar: same normal and same plane offset.
            if (dot(d3(a.normal), d3(b.normal)) < 1.0 - 1e-9) continue;
            const D3 pa = d3(s.verts[a.v[0]]);
            const D3 pb = d3(s.verts[b.v[0]]);
            if (std::fabs(dot(d3(a.normal), pa - pb)) > 1e-7) continue;
            // Shared edge, in opposite directions in the two faces.
            uint32_t ea = kv.first.first, eb = kv.first.second;
            // Build the merged vertex loop: a's loop the long way
            // round from ea to eb (not the shared edge), then b's
            // loop the long way round from eb back to ea. The long
            // way is the direction that does NOT step straight from
            // `from` to `to`; taking the short way round reverses
            // the merged face's winding.
            auto long_path = [&](const SolidFace& f, uint32_t from, uint32_t to) {
                std::vector<uint32_t> out;
                size_t i = 0;
                while (f.v[i] != from) i = (i + 1) % f.v.size();
                const size_t n = f.v.size();
                const bool fwd = f.v[(i + 1) % n] != to;
                size_t j = i;
                do {
                    out.push_back(f.v[j]);
                    j = fwd ? (j + 1) % n : (j + n - 1) % n;
                } while (f.v[j] != to);
                out.push_back(to);
                return out;
            };
            // a contains ea->eb or eb->ea; b contains the opposite.
            // The merged loop must follow a's winding on a's part and
            // b's winding on b's part, or it comes out reversed and
            // the convexity check (which tests turns against the
            // outward normal) rejects every merge. Whichever face
            // has the shared edge running eb->ea contributes its
            // path from ea to eb, and the other contributes its path
            // from eb back to ea.
            size_t ia = 0;
            while (a.v[ia] != ea) ia = (ia + 1) % a.v.size();
            const bool a_fwd = a.v[(ia + 1) % a.v.size()] == eb;
            const std::vector<uint32_t> first =
                a_fwd ? long_path(b, ea, eb) : long_path(a, ea, eb);
            const std::vector<uint32_t> second =
                a_fwd ? long_path(a, eb, ea) : long_path(b, eb, ea);
            std::vector<uint32_t> merged_loop = first;
            // second runs from eb back to ea; append its interior vertices.
            for (size_t k = 1; k + 1 < second.size(); ++k) merged_loop.push_back(second[k]);
            if (merged_loop.size() < 3 || merged_loop.size() > 12) continue;
            // Convexity: every consecutive turn must have the same sign
            // as the face normal (collinear turns allowed).
            bool convex = true;
            const D3 n = d3(a.normal);
            for (size_t i = 0; i < merged_loop.size(); ++i) {
                const D3 p0 = d3(s.verts[merged_loop[i]]);
                const D3 p1 = d3(s.verts[merged_loop[(i + 1) % merged_loop.size()]]);
                const D3 p2 = d3(s.verts[merged_loop[(i + 2) % merged_loop.size()]]);
                if (dot(cross(p1 - p0, p2 - p1), n) < -1e-9) {
                    convex = false;
                    break;
                }
            }
            if (!convex) continue;
            // Planarity of the merged loop, checked on the actual
            // vertices -- not on the stored normals. The stored
            // normal of a previously merged face is stale (kept from
            // its first merge), and the normal/offset checks above
            // can pass two faces whose planes only meet at the shared
            // edge: on a curved surface that merges a sliver into a
            // real face and produces a bent polygon. A merged face
            // that is not planar to 1e-7 is not merged at all.
            // The merged loop's own Newell normal decides: it must
            // agree with the faces being merged. A loop whose
            // winding disagrees (a nearly degenerate sliver merge
            // can produce one, with every turn inside the convexity
            // tolerance) is not merged at all — storing a normal
            // flipped to match the operands on a backwards loop is
            // exactly what the hardened solid_check rejects
            // (measured on torus/box intersect and difference,
            // v4.0 slice 12).
            D3 merged_n{0, 0, 0};
            for (size_t i = 0; i < merged_loop.size(); ++i) {
                const D3 p0 = d3(s.verts[merged_loop[i]]);
                const D3 p1 =
                    d3(s.verts[merged_loop[(i + 1) % merged_loop.size()]]);
                merged_n = merged_n + cross(p0, p1);
            }
            if (len(merged_n) < 1e-14) continue;
            merged_n = merged_n * (1.0 / len(merged_n));
            if (dot(merged_n, d3(a.normal)) <= 0) continue;
            {
                const D3 p0 = d3(s.verts[merged_loop[0]]);
                bool planar = true;
                for (uint32_t vi : merged_loop)
                    if (std::fabs(dot(merged_n, d3(s.verts[vi]) - p0)) > 1e-7)
                        planar = false;
                if (!planar) continue;
            }
            SolidFace nf;
            nf.v = merged_loop;
            nf.normal = f3(merged_n);
            // Replace f1, erase f2 (higher index first to keep indices valid).
            const int hi = std::max(f1, f2), lo = std::min(f1, f2);
            s.faces[lo] = nf;
            s.faces.erase(s.faces.begin() + hi);
            merged = true;
            ++merge_count;
            break;
        }
        if (!merged) break;
    }
}

std::string fmt(double v) {
    char buf[64];
    std::snprintf(buf, sizeof(buf), "%.6f", v);
    return buf;
}

std::string lower_str(std::string s) {
    for (char& c : s) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return s;
}

}  // namespace

double solid_volume(const Solid& s) {
    double v = 0.0;
    for (const SolidFace& f : s.faces) {
        if (f.v.size() < 3) continue;
        const D3 a = d3(s.verts[f.v[0]]);
        for (size_t i = 1; i + 1 < f.v.size(); ++i)
            v += dot(a, cross(d3(s.verts[f.v[i]]), d3(s.verts[f.v[i + 1]]))) / 6.0;
    }
    return v;
}

SolidStats solid_stats(const Solid& s) {
    SolidStats st;
    st.verts = static_cast<int>(s.verts.size());
    st.faces = static_cast<int>(s.faces.size());
    std::map<std::pair<uint32_t, uint32_t>, int> edges;
    for (const SolidFace& f : s.faces) {
        if (f.v.size() < 3) {
            ++st.degenerate_faces;
            continue;
        }
        // Newell area: exact for a planar polygon of any shape. A
        // fan sum of unsigned triangle areas overstates a non-convex
        // face (the fan covers ground outside it).
        D3 nrm{0, 0, 0};
        for (size_t i = 0; i < f.v.size(); ++i)
            nrm = nrm + cross(d3(s.verts[f.v[i]]),
                              d3(s.verts[f.v[(i + 1) % f.v.size()]]));
        const double area = 0.5 * len(nrm);
        st.surface_area += area;
        if (area <= kArea) ++st.degenerate_faces;
        for (size_t i = 0; i < f.v.size(); ++i) {
            uint32_t u = f.v[i], w = f.v[(i + 1) % f.v.size()];
            if (u > w) std::swap(u, w);
            ++edges[{u, w}];
        }
    }
    st.volume = solid_volume(s);
    st.edges = static_cast<int>(edges.size());
    for (const auto& kv : edges) {
        if (kv.second == 1) ++st.boundary_edges;
        else if (kv.second > 2) ++st.nonmanifold_edges;
    }
    st.watertight = st.boundary_edges == 0 && st.nonmanifold_edges == 0;
    return st;
}

bool solid_check(const Solid& s, SolidStats& st, std::string& err) {
    st = solid_stats(s);
    if (s.verts.empty() || s.faces.empty()) {
        err = "solid is empty (no vertices or no faces)";
        return false;
    }
    if (!st.watertight) {
        err = "solid is not watertight: " + std::to_string(st.boundary_edges) +
              " boundary edges, " + std::to_string(st.nonmanifold_edges) + " non-manifold edges";
        return false;
    }
    if (st.degenerate_faces > 0) {
        err = "solid has " + std::to_string(st.degenerate_faces) + " degenerate faces";
        return false;
    }
    if (st.volume <= 1e-12) {
        err = "solid volume is not positive (" + fmt(st.volume) + "); winding may be inward";
        return false;
    }
    // Every face planar, with a unit outward normal.
    for (size_t fi = 0; fi < s.faces.size(); ++fi) {
        const SolidFace& f = s.faces[fi];
        Plane p;
        if (!face_plane(s, f, p)) {
            err = "face " + std::to_string(fi) + " has no usable triangle (degenerate)";
            return false;
        }
        for (uint32_t vi : f.v) {
            if (std::fabs(plane_dist(p, d3(s.verts[vi]))) > 1e-5) {
                err = "face " + std::to_string(fi) + " is not planar";
                return false;
            }
        }
        if (std::fabs(len(d3(f.normal)) - 1.0) > 1e-4) {
            err = "face " + std::to_string(fi) + " normal is not unit length";
            return false;
        }
    }
    // Per-face outward winding (v2.0 P7 slice 3 hardening). The checks
    // above cannot see a mixed-orientation solid: one face wound
    // inward still leaves a positive global volume (its neighbours
    // dominate the sum) and a watertight edge map, which is exactly
    // how the slice-2 cap-winding bug survived until a volume test
    // caught it. Two independent tests close that hole:
    // (a) Edge-direction consistency. On a closed oriented manifold
    // every edge is traversed in opposite directions by its two
    // incident faces. A face wound inward traverses its edges the
    // same way its neighbours do, so the edge fails the test. This
    // needs no convexity assumption and catches any flipped face
    // or flipped set of faces short of the whole solid (which the
    // volume test already catches).
    // (b) Stored normal vs winding. The normal is derived from the
    // winding by every producer (mesh_to_solid, the boolean, the
    // fillet builders), so a stored normal that disagrees with the
    // winding's Newell normal is corruption, not a convention.
    {
        struct DirEdge {
            int face;
            uint32_t from, to;
        };
        std::map<std::pair<uint32_t, uint32_t>, std::vector<DirEdge>> directed;
        for (size_t fi = 0; fi < s.faces.size(); ++fi) {
            const SolidFace& f = s.faces[fi];
            for (size_t i = 0; i < f.v.size(); ++i) {
                const uint32_t a = f.v[i], b = f.v[(i + 1) % f.v.size()];
                const auto key = a < b ? std::make_pair(a, b) : std::make_pair(b, a);
                directed[key].push_back(DirEdge{static_cast<int>(fi), a, b});
            }
        }
        for (const auto& kv : directed) {
            if (kv.second.size() != 2) continue;  // watertightness already ruled on this
            const DirEdge& e0 = kv.second[0];
            const DirEdge& e1 = kv.second[1];
            if (e0.from == e1.from && e0.to == e1.to) {
                err = "face " + std::to_string(e1.face) + " is wound inward: edge (" +
                      std::to_string(kv.first.first) + ", " +
                      std::to_string(kv.first.second) +
                      ") is traversed the same way by faces " + std::to_string(e0.face) +
                      " and " + std::to_string(e1.face);
                return false;
            }
        }
        for (size_t fi = 0; fi < s.faces.size(); ++fi) {
            const SolidFace& f = s.faces[fi];
            D3 n{0, 0, 0};
            for (size_t i = 0; i < f.v.size(); ++i) {
                const D3 a = d3(s.verts[f.v[i]]);
                const D3 b = d3(s.verts[f.v[(i + 1) % f.v.size()]]);
                n = n + cross(a, b);
            }
            if (len(n) < 1e-14) {
                err = "face " + std::to_string(fi) + " has no winding normal (degenerate)";
                return false;
            }
            if (dot(norm(n), d3(f.normal)) <= 1e-9) {
                err = "face " + std::to_string(fi) +
                      " normal disagrees with its winding (stored normal points inward)";
                return false;
            }
        }
    }
    // (c) For a convex solid, each face's outward normal must point
    // away from the solid's centroid. This is a second, independent
    // per-face outward test; it is only valid when the solid is
    // convex (a concave face can legitimately point at the centroid),
    // so it runs only when solid_is_convex holds.
    {
        std::string cerr;
        if (solid_is_convex(s, cerr)) {
            D3 centroid{0, 0, 0};
            for (const Vec3& v : s.verts) centroid = centroid + d3(v);
            centroid = centroid * (1.0 / static_cast<double>(s.verts.size()));
            for (size_t fi = 0; fi < s.faces.size(); ++fi) {
                const SolidFace& f = s.faces[fi];
                D3 fc{0, 0, 0};
                for (uint32_t vi : f.v) fc = fc + d3(s.verts[vi]);
                fc = fc * (1.0 / static_cast<double>(f.v.size()));
                if (dot(d3(f.normal), fc - centroid) <= 1e-9) {
                    err = "face " + std::to_string(fi) +
                          " normal does not point away from the solid centroid "
                          "(face wound inward on a convex solid)";
                    return false;
                }
            }
        }
    }
    return true;
}

bool solid_is_convex(const Solid& s, std::string& err) {
    const std::vector<Plane> planes = solid_planes(s);
    if (planes.size() != s.faces.size()) {
        err = "solid has a face with no usable plane";
        return false;
    }
    for (size_t fi = 0; fi < s.faces.size(); ++fi) {
        for (size_t vi = 0; vi < s.verts.size(); ++vi) {
            if (plane_dist(planes[fi], d3(s.verts[vi])) > 1e-5) {
                err = "solid is not convex: vertex " + std::to_string(vi) +
                      " lies outside the plane of face " + std::to_string(fi);
                return false;
            }
        }
    }
    return true;
}

static bool mesh_to_solid(const Mesh& m, Solid& out, std::string& err, bool check_convex) {
    const MeshStats st = mesh_stats(m);
    if (m.positions.empty() || m.faces.empty()) {
        err = "mesh has no geometry";
        return false;
    }
    if (st.boundary_edges != 0 || st.nonmanifold_edges != 0) {
        err = "mesh is not closed: " + std::to_string(st.boundary_edges) +
              " boundary edges, " + std::to_string(st.nonmanifold_edges) + " non-manifold edges";
        return false;
    }
    out.verts = m.positions;
    out.faces.clear();
    for (const Face& f : m.faces) {
        if (f.v.size() < 3) continue;
        // Zero-area faces carry no surface and are dropped, not
        // refused: tessellating a solid whose face has collinear
        // consecutive vertices emits degenerate ear triangles, and
        // the round trip solid -> mesh -> solid must not fail on
        // them (measured on a drilled L-bracket, v4.0 slice 12).
        // The closedness check above and solid_check below still
        // validate what remains.
        {
            D3 n{0, 0, 0};
            for (size_t i = 0; i < f.v.size(); ++i) {
                const D3 a = d3(m.positions[f.v[i]]);
                const D3 b = d3(m.positions[f.v[(i + 1) % f.v.size()]]);
                n = n + cross(a, b);
            }
            if (len(n) * 0.5 <= kArea) continue;
        }
        SolidFace sf;
        sf.v = f.v;
        // Normal from the winding, as stored: the Newell normal over
        // the whole polygon, not the first triangle. A polygon whose
        // first three vertices are nearly collinear (the tessellated
        // lens has one) gets a ~1e-10 noise normal from the first
        // triangle, which the hardened solid_check then rightly
        // rejects as disagreeing with the winding. The Newell normal
        // is the winding's normal for the whole face.
        D3 n{0, 0, 0};
        for (size_t i = 0; i < f.v.size(); ++i) {
            const D3 a = d3(m.positions[f.v[i]]);
            const D3 b = d3(m.positions[f.v[(i + 1) % f.v.size()]]);
            n = n + cross(a, b);
        }
        if (len(n) < 1e-14) {
            const D3 a = d3(m.positions[f.v[0]]);
            const D3 b = d3(m.positions[f.v[1]]);
            const D3 c = d3(m.positions[f.v[2]]);
            n = cross(b - a, c - a);
        }
        sf.normal = f3(norm(n));
        out.faces.push_back(sf);
    }
    if (solid_volume(out) < 0) {
        // Inward winding is an orientation fix, not a topology repair:
        // reverse every face, exactly as make_primitive's finish() does.
        for (SolidFace& f : out.faces) {
            std::reverse(f.v.begin(), f.v.end());
            f.normal = f.normal * -1.0f;
        }
    }
    if (solid_volume(out) <= 1e-12) {
        err = "mesh encloses no volume (flat or degenerate)";
        return false;
    }
    SolidStats sst;
    if (!solid_check(out, sst, err)) return false;
    if (check_convex && !solid_is_convex(out, err)) return false;
    return true;
}

bool solid_from_mesh(const Mesh& m, Solid& out, std::string& err) {
    out.name = m.name;
    // No convexity requirement since v4.0 slice 12: the boolean
    // classifies against the actual surface, so a closed non-convex
    // mesh (a torus, an L-bracket) is a first-class solid.
    return mesh_to_solid(m, out, err, false);
}

bool solid_from_closed_mesh(const Mesh& m, Solid& out, std::string& err) {
    out.name = m.name;
    return mesh_to_solid(m, out, err, false);
}

bool solid_from_primitive(int prim, Vec3 size, int segments, Solid& out, std::string& err) {
    if (prim < 0 || prim > 5) {
        err = "unknown primitive";
        return false;
    }
    const PrimType pt = static_cast<PrimType>(prim);
    if (pt == PrimType::Plane) {
        err = "solid_from_primitive: a plane encloses no volume, so it cannot be a solid";
        return false;
    }
    if (segments < 3) {
        err = "solid_from_primitive: segments must be at least 3, got " + std::to_string(segments);
        return false;
    }
    Mesh m = make_primitive(pt, size, segments);
    out.name = m.name;
    // The torus is not convex and no longer needs to be (v4.0 slice
    // 12); the other primitives are convex by construction and still
    // run the check so a generator regression fails here instead of
    // inside a boolean.
    return mesh_to_solid(m, out, err, pt != PrimType::Torus);
}

Mesh solid_to_mesh(const Solid& s) {
    Mesh m;
    m.name = s.name;
    m.positions = s.verts;
    // Ear-clipped triangles, not the raw polygons: a non-convex face
    // fanned by the render path would cover area outside the part.
    std::vector<D3> verts;
    verts.reserve(s.verts.size());
    for (const Vec3& v : s.verts) verts.push_back(d3(v));
    for (const SolidFace& f : s.faces) {
        if (f.v.size() < 3) continue;
        // Convex faces stay polygons (the original bridge, unchanged);
        // only a non-convex face needs ear-clipping, because the
        // render path fans polygons and a fan covers ground outside
        // a non-convex face.
        if (face_is_convex(verts, f.v, d3(f.normal))) {
            Face mf;
            mf.v = f.v;
            m.faces.push_back(mf);
            continue;
        }
        std::vector<std::array<uint32_t, 3>> ft;
        if (!ear_clip_face(verts, f.v, d3(f.normal), ft)) {
            Face mf;
            mf.v = f.v;
            m.faces.push_back(mf);
            continue;
        }
        for (const auto& t : ft) {
            Face mf;
            mf.v = {t[0], t[1], t[2]};
            m.faces.push_back(mf);
        }
    }
    m.smooth = false;
    mesh_sync_render(m);
    return m;
}

bool parse_solid_bool_op(const std::string& s, SolidBoolOp& out) {
    const std::string k = lower_str(s);
    if (k == "union" || k == "unite" || k == "add") {
        out = SolidBoolOp::Union;
        return true;
    }
    if (k == "intersect" || k == "intersection") {
        out = SolidBoolOp::Intersect;
        return true;
    }
    if (k == "difference" || k == "subtract" || k == "minus") {
        out = SolidBoolOp::Difference;
        return true;
    }
    return false;
}

bool solid_boolean(const Solid& a, const Solid& b, SolidBoolOp mode, Solid& out,
                   std::string& err) {
    // Operands must be valid closed solids — convex or not (v4.0
    // slice 12). An invalid operand is refused with its defect
    // named; classifying fragments against a broken surface would
    // produce a confident wrong answer.
    {
        SolidStats st;
        std::string verr;
        if (!solid_check(a, st, verr)) {
            err = "boolean: first operand '" + a.name +
                  "' is not a valid closed solid: " + verr;
            return false;
        }
        if (!solid_check(b, st, verr)) {
            err = "boolean: second operand '" + b.name +
                  "' is not a valid closed solid: " + verr;
            return false;
        }
    }
    // Triangulate both operands (ear-clipped; faces may be
    // non-convex polygons). Every triangle carries its face's
    // outward normal: classification samples along it, so a wrong
    // normal classifies backwards.
    std::vector<Tri> ta = solid_triangles(a);
    std::vector<Tri> tb = solid_triangles(b);
    // BVHs over the unsplit surfaces: classification and
    // coincident-patch ownership test against the operand as built,
    // not against its split fragments.
    const TriBvh bvh_a(ta);
    const TriBvh bvh_b(tb);
    // Split each side along its intersection segments with the other
    // side. After this, every piece lies entirely inside or entirely
    // outside the other solid, so classification by offset sample is
    // exact, not approximate. The pieces are polygons (a cut triangle
    // is a quad or pentagon, not two triangles); fan-triangulate them
    // back for the welding below, keeping the source normal.
    std::vector<Poly> pa_polys, pb_polys;
    if (!split_by_segments(ta, tb, pa_polys, err)) return false;
    if (!split_by_segments(tb, ta, pb_polys, err)) return false;
    // Keep fragments grouped by split piece: classification is per
    // piece, not per fragment (below).
    auto to_pieces = [](const std::vector<Poly>& polys) {
        std::vector<std::vector<Tri>> pieces;
        for (const Poly& p : polys) {
            if (p.v.size() < 3) continue;
            std::vector<Tri> tris;
            triangulate_poly(p.v, p.n, tris);
            if (!tris.empty()) pieces.push_back(std::move(tris));
        }
        return pieces;
    };
    const std::vector<std::vector<Tri>> pa_pieces = to_pieces(pa_polys);
    const std::vector<std::vector<Tri>> pb_pieces = to_pieces(pb_polys);
    const char* mode_name = mode == SolidBoolOp::Union    ? "union"
                            : mode == SolidBoolOp::Intersect ? "intersection"
                                                             : "difference";
    // Classification by fragment position against the other solid's
    // actual surface (v4.0 slice 12). After splitting, every
    // fragment lies entirely inside or entirely outside the other
    // solid, so its centroid decides — except a fragment lying
    // exactly ON the other surface (a coincident patch), whose
    // centroid is on the boundary and needs the ownership rule
    // below. The earlier offset-sample classification (centroid +/-
    // normal * 1e-4) misread thin fragments along the intersection
    // curve: a sliver whose centroid sits within 1e-4 of the other
    // surface samples across it, both sides keep their strip, and
    // the result is non-manifold along the curve — measured on a
    // lofted cylinder unioned with a box at any row density.
    //
    // Coincident patches: where the two surfaces lie in the same
    // plane over the same area, neither side's position test owns
    // the patch, so ownership breaks the tie: the patch is kept
    // from A only, never from B. "Exactly on" is measured against
    // the other solid's surface itself: the fragment centroid
    // within welding distance of the closest surface point, with
    // the fragment normal parallel to that surface's normal there.
    // A fragment merely touching the other solid along an edge has
    // its centroid off the surface or its normal at an angle, and
    // is classified by position like any other.
    //
    // For a coincident A fragment the normal direction decides:
    // same direction as B's surface means the patch is result
    // boundary for union/intersection and interior (dropped) for
    // difference; opposite direction (solids touching face to face)
    // means the patch is interior for union/intersection and
    // boundary for difference.
    enum class FragClass { Inside, Outside, CoincidentSame, CoincidentOpposite };
    auto classify = [&](const Tri& t, const TriBvh& other) {
        D3 c = tri_centroid(t);
        D3 closest;
        int tri_idx = -1;
        double dist = other.closest(c, closest, tri_idx);
        if (tri_idx >= 0 && dist <= 1e-6 &&
            std::fabs(dot(t.n, other.tris[tri_idx].n)) > 1.0 - 1e-6) {
            return dot(t.n, other.tris[tri_idx].n) > 0
                       ? FragClass::CoincidentSame
                       : FragClass::CoincidentOpposite;
        }
        if (dist <= 1e-6) {
            // Centroid essentially on the intersection curve (a
            // sliver fragment): move the sample toward the vertex
            // farthest from the other surface, staying inside the
            // fragment, until it is measurably off the surface.
            const D3 vs[3] = {t.a, t.b, t.c};
            D3 far = vs[0];
            double far_dist = -1;
            for (const D3& v : vs) {
                D3 cp;
                int ti = -1;
                const double d = other.closest(v, cp, ti);
                if (d > far_dist) {
                    far_dist = d;
                    far = v;
                }
            }
            for (int i = 0; i < 8 && dist <= 1e-6; ++i) {
                c = c + (far - c) * 0.5;
                dist = other.closest(c, closest, tri_idx);
            }
        }
        return point_in_solid(c, other) ? FragClass::Inside
                                        : FragClass::Outside;
    };
    // Classify each split piece once, by its largest fragment's
    // centroid, and keep or drop the whole piece. Per-fragment
    // classification misreads sliver ears along the intersection
    // curve: an ear whose vertices lie on the curve can have its
    // centroid across the other solid's facet plane even though
    // the piece it came from lies entirely on one side — measured
    // on a torus/box union, where one such ear survived from the
    // inside piece and made the result non-manifold along the
    // curve (v4.0 slice 12). The piece is the unit the splitter
    // proved lies on one side; the largest fragment's centroid is
    // the sample farthest from that proof's boundary.
    auto piece_class = [&](const std::vector<Tri>& piece,
                           const TriBvh& other) {
        const Tri* largest = &piece[0];
        double best = -1;
        for (const Tri& t : piece) {
            const double a = tri_area(t.a, t.b, t.c);
            if (a > best) {
                best = a;
                largest = &t;
            }
        }
        return classify(*largest, other);
    };
    std::vector<Tri> kept_a, kept_b;
    for (const std::vector<Tri>& piece : pa_pieces) {
        const FragClass fc = piece_class(piece, bvh_b);
        bool keep = false;
        switch (fc) {
            case FragClass::Inside:
                keep = mode == SolidBoolOp::Intersect;
                break;
            case FragClass::Outside:
                keep = mode != SolidBoolOp::Intersect;
                break;
            case FragClass::CoincidentSame:
                keep = mode != SolidBoolOp::Difference;
                break;
            case FragClass::CoincidentOpposite:
                keep = mode == SolidBoolOp::Difference;
                break;
        }
        if (keep)
            for (const Tri& t : piece) kept_a.push_back(t);
    }
    for (const std::vector<Tri>& piece : pb_pieces) {
        const FragClass fc = piece_class(piece, bvh_a);
        // Coincident B fragments are never kept: A owns the patch.
        if (fc == FragClass::CoincidentSame ||
            fc == FragClass::CoincidentOpposite)
            continue;
        const bool keep = mode == SolidBoolOp::Intersect
                              ? fc == FragClass::Inside
                              : mode == SolidBoolOp::Difference
                                    ? fc == FragClass::Inside
                                    : fc == FragClass::Outside;
        if (keep)
            for (const Tri& t : piece) kept_b.push_back(t);
    }
    std::vector<Tri> kept = kept_a;
    for (const Tri& t : kept_b) {
        if (mode == SolidBoolOp::Difference) kept.push_back(Tri{t.a, t.c, t.b, t.n * -1.0});
        else kept.push_back(t);
    }
    if (kept.empty()) {
        err = std::string("boolean ") + mode_name +
              ": empty result (operands are disjoint, or only touch)";
        return false;
    }
    // Weld vertices, then drop exact duplicate triangles (coincident
    // surfaces kept from both sides, e.g. the intersection of two
    // identical boxes). Coincident surfaces triangulated differently
    // are NOT deduped: that case fails validation below, honestly.
    std::vector<D3> all;
    for (const Tri& t : kept) {
        all.push_back(t.a);
        all.push_back(t.b);
        all.push_back(t.c);
    }
    std::vector<uint32_t> remap;
    std::vector<D3> verts = weld_verts(all, remap);
    std::vector<std::array<uint32_t, 3>> tris;
    for (size_t i = 0; i < kept.size(); ++i) {
        const std::array<uint32_t, 3> t{remap[3 * i], remap[3 * i + 1], remap[3 * i + 2]};
        if (t[0] == t[1] || t[1] == t[2] || t[0] == t[2]) continue;
        tris.push_back(t);
    }
    {
        std::set<std::array<uint32_t, 3>> seen;
        std::vector<std::array<uint32_t, 3>> uniq;
        for (auto t : tris) {
            auto key = t;
            std::sort(key.begin(), key.end());
            if (seen.insert(key).second) uniq.push_back(t);
        }
        tris.swap(uniq);
    }
    if (!split_t_junctions(tris, verts)) {
        err = std::string("boolean ") + mode_name + ": T-junction splitting did not converge";
        return false;
    }
    // Drop degenerate triangles left by the splitting.
    std::vector<std::array<uint32_t, 3>> clean;
    for (const auto& t : tris) {
        if (tri_area(verts[t[0]], verts[t[1]], verts[t[2]]) > kArea) clean.push_back(t);
    }
    tris.swap(clean);
    // Cancel exact duplicate triangles of opposite orientation:
    // overlapping piece triangulations along a collinear diagonal
    // can emit the same triangle from both sides (measured on an
    // L-bracket drilled by an axis-aligned box, where the notch
    // diagonal produced the invalid triangle twice, once each way,
    // and every edge it touched came out non-manifold). A pair of
    // opposite copies covers no net surface; cancelling both is
    // the only manifold reading. Same-orientation duplicates were
    // already deduped above, before T-junction splitting.
    {
        std::map<std::array<uint32_t, 3>, std::vector<size_t>> by_verts;
        for (size_t i = 0; i < tris.size(); ++i) {
            std::array<uint32_t, 3> key = tris[i];
            std::sort(key.begin(), key.end());
            by_verts[key].push_back(i);
        }
        std::vector<char> cancel(tris.size(), 0);
        auto parity = [](const std::array<uint32_t, 3>& t) {
            // Permutation parity of t relative to sorted order.
            int inv = 0;
            for (int i = 0; i < 3; ++i)
                for (int j = i + 1; j < 3; ++j)
                    if (t[i] > t[j]) ++inv;
            return inv % 2;
        };
        for (const auto& kv : by_verts) {
            if (kv.second.size() < 2) continue;
            std::vector<size_t> even, odd;
            for (size_t i : kv.second)
                (parity(tris[i]) ? odd : even).push_back(i);
            const size_t pairs = std::min(even.size(), odd.size());
            for (size_t k = 0; k < pairs; ++k) {
                cancel[even[k]] = 1;
                cancel[odd[k]] = 1;
            }
        }
        std::vector<std::array<uint32_t, 3>> kept_tris;
        for (size_t i = 0; i < tris.size(); ++i)
            if (!cancel[i]) kept_tris.push_back(tris[i]);
        tris.swap(kept_tris);
    }
    // Remove duplicate sliver ears: a triangle whose edge counts are
    // (1, >=3, >=3) cannot belong to a closed manifold — its two shared
    // edges already have their two owners, and its third edge is a
    // triangulation diagonal. It arises where an intersection-curve
    // point lies almost exactly on the diagonal of the neighbouring
    // piece: one side triangulates the sliver between curve and
    // diagonal as an ear, the other side covers the same ground
    // across the diagonal. Removing the ear leaves every edge with
    // exactly two owners; keeping it leaves the result non-manifold
    // along the curve — measured on torus/box booleans in all three
    // modes (v4.0 slice 12). Repeat: removing one ear can expose
    // the next.
    for (;;) {
        std::map<std::pair<uint32_t, uint32_t>, int> edge_count;
        for (const auto& t : tris)
            for (int e = 0; e < 3; ++e) {
                uint32_t u = t[e], w = t[(e + 1) % 3];
                if (u > w) std::swap(u, w);
                ++edge_count[{u, w}];
            }
        bool removed = false;
        for (size_t i = 0; i < tris.size(); ++i) {
            int counts[3];
            for (int e = 0; e < 3; ++e) {
                uint32_t u = tris[i][e], w = tris[i][(e + 1) % 3];
                if (u > w) std::swap(u, w);
                counts[e] = edge_count[{u, w}];
            }
            std::sort(counts, counts + 3);
            if (counts[0] == 1 && counts[1] >= 3 && counts[2] >= 3) {
                tris.erase(tris.begin() + static_cast<long>(i));
                removed = true;
                break;
            }
        }
        if (!removed) break;
    }
    // Fill single-triangle boundary holes: three boundary edges
    // forming a cycle are a missing triangle (the mirror of the
    // duplicate ear — one side's ear was dropped as a duplicate
    // while the other side never covered the ground; measured on a
    // cylinder drilled through a cube). The fill is wound opposite
    // to the directed boundary edges around it, so it joins the
    // surface consistently. Larger holes are left alone: the
    // result then fails validation with the defect named.
    for (;;) {
        std::map<std::pair<uint32_t, uint32_t>, int> edge_count;
        std::map<std::pair<uint32_t, uint32_t>, std::pair<uint32_t, uint32_t>>
            directed;
        for (const auto& t : tris)
            for (int e = 0; e < 3; ++e) {
                uint32_t u = t[e], w = t[(e + 1) % 3];
                std::pair<uint32_t, uint32_t> key =
                    u < w ? std::make_pair(u, w) : std::make_pair(w, u);
                ++edge_count[key];
                directed[key] = {u, w};
            }
        // Boundary adjacency: vertex -> boundary neighbours.
        std::map<uint32_t, std::vector<uint32_t>> adj;
        for (const auto& kv : edge_count)
            if (kv.second == 1) {
                adj[kv.first.first].push_back(kv.first.second);
                adj[kv.first.second].push_back(kv.first.first);
            }
        bool filled = false;
        for (const auto& kv : adj) {
            const uint32_t a = kv.first;
            for (uint32_t b : kv.second) {
                if (b <= a) continue;
                for (uint32_t c : adj[b]) {
                    if (c <= b) continue;
                    auto it = edge_count.find({a, c});
                    if (it == edge_count.end() || it->second != 1) continue;
                    // Cycle a-b-c: wind opposite the directed
                    // boundary edge a->b (or b->a).
                    const auto dab = directed[{a, b}];
                    std::array<uint32_t, 3> tri;
                    if (dab.first == a)
                        tri = {b, a, c};
                    else
                        tri = {a, b, c};
                    tris.push_back(tri);
                    filled = true;
                    break;
                }
                if (filled) break;
            }
            if (filled) break;
        }
        if (!filled) break;
    }
    if (tris.empty()) {
        err = std::string("boolean ") + mode_name + ": empty result after cleanup";
        return false;
    }
    out.name = a.name;
    out.verts.clear();
    for (const D3& v : verts) out.verts.push_back(f3(v));
    out.faces.clear();
    for (const auto& t : tris) {
        SolidFace f;
        f.v = {t[0], t[1], t[2]};
        // Normal from the float vertices actually stored, not the
        // double working copies: a sliver triangle along the
        // intersection curve can flip its winding under the float
        // cast, and a normal computed before the cast then points
        // inward on the stored face — measured on torus/box
        // intersect and difference (v4.0 slice 12).
        const D3 a = d3(out.verts[t[0]]);
        const D3 n = cross(d3(out.verts[t[1]]) - a, d3(out.verts[t[2]]) - a);
        f.normal = f3(norm(n));
        out.faces.push_back(f);
    }
    merge_coplanar(out);
    SolidStats st;
    if (!solid_check(out, st, err)) {
        err = std::string("boolean ") + mode_name + " produced an invalid solid: " + err;
        return false;
    }
    return true;
}

/// --- Fillets (v2.0 P7 slice 3) ------------------------------------------
/// Two constructions, both validated by the hardened solid_check
/// before anything is returned. All geometry here is double
/// precision; the cast back to float happens only in
/// polygons_to_solid, exactly like the boolean's weld step.

D3 slerp_dir(D3 a, D3 b, double t) {
    const double c = std::max(-1.0, std::min(1.0, dot(a, b)));
    const double ang = std::acos(c);
    if (ang < 1e-12) return a;
    const double s = std::sin(ang);
    return (a * std::sin((1.0 - t) * ang) + b * std::sin(t * ang)) * (1.0 / s);
}

/// Sutherland-Hodgman clip of a polygon against one plane, keeping
/// the side plane_dist <= 1e-9.
std::vector<D3> clip_poly_plane(const std::vector<D3>& poly, const Plane& p) {
    std::vector<D3> out;
    if (poly.empty()) return out;
    const size_t n = poly.size();
    for (size_t i = 0; i < n; ++i) {
        const D3 cur = poly[i];
        const D3 nxt = poly[(i + 1) % n];
        const double dc = plane_dist(p, cur), dn = plane_dist(p, nxt);
        const bool cin = dc <= 1e-9, nin = dn <= 1e-9;
        if (cin) out.push_back(cur);
        if (cin != nin) {
            const double t = dc / (dc - dn);
            out.push_back(cur + (nxt - cur) * t);
        }
    }
    return out;
}

double poly_area_d3(const std::vector<D3>& poly) {
    D3 s{0, 0, 0};
    for (size_t i = 0; i < poly.size(); ++i)
        s = s + cross(poly[i], poly[(i + 1) % poly.size()]);
    return 0.5 * len(s);
}

D3 newell_normal_d3(const std::vector<D3>& poly) {
    D3 n{0, 0, 0};
    for (size_t i = 0; i < poly.size(); ++i)
        n = n + cross(poly[i], poly[(i + 1) % poly.size()]);
    return n;
}

/// Flip a polygon's winding when its Newell normal points against
/// the intended outward direction. Every generated face goes through
/// this, so shared edges are traversed oppositely by construction
/// instead of by luck: two outward faces sharing an edge always
/// traverse it in opposite directions, which is what the hardened
/// solid_check verifies.
void orient_poly(std::vector<D3>& poly, D3 hint) {
    if (dot(newell_normal_d3(poly), hint) < 0) std::reverse(poly.begin(), poly.end());
}

/// Build a Solid from double-precision polygons plus one outward
/// hint per polygon. Drops near-zero-area polygons, welds vertices,
/// derives each stored normal from the oriented winding, and runs
/// the hardened solid_check: a fillet that is not a valid closed
/// solid is never returned.
bool polygons_to_solid(const std::vector<std::vector<D3>>& polys,
                       const std::vector<D3>& hints, Solid& out, std::string& err) {
    std::vector<std::vector<D3>> oriented;
    for (size_t i = 0; i < polys.size(); ++i) {
        if (polys[i].size() < 3) continue;
        if (poly_area_d3(polys[i]) <= kArea) continue;
        std::vector<D3> p = polys[i];
        orient_poly(p, hints[i]);
        oriented.push_back(p);
    }
    if (oriented.size() < 4) {
        err = "fillet: the result has fewer than 4 faces";
        return false;
    }
    std::vector<D3> all;
    for (const auto& p : oriented)
        for (const D3& v : p) all.push_back(v);
    std::vector<uint32_t> remap;
    std::vector<D3> verts = weld_verts(all, remap);
    out.verts.clear();
    for (const D3& v : verts) out.verts.push_back(f3(v));
    out.faces.clear();
    size_t k = 0;
    for (const auto& p : oriented) {
        SolidFace f;
        for (size_t i = 0; i < p.size(); ++i) f.v.push_back(remap[k + i]);
        k += p.size();
        const D3 n = newell_normal_d3(p);
        if (len(n) < 1e-14) {
            err = "fillet: a generated face has no winding normal";
            return false;
        }
        f.normal = f3(norm(n));
        out.faces.push_back(f);
    }
    SolidStats st;
    if (!solid_check(out, st, err)) {
        err = "fillet: the result failed validation: " + err;
        return false;
    }
    return true;
}

bool solid_fillet_all(const Solid& s, double radius, int segments,
                      Solid& out, std::string& err) {
    if (radius <= 0) {
        err = "fillet: radius must be positive, got " + fmt(radius);
        return false;
    }
    if (segments < 1) {
        err = "fillet: segments must be at least 1, got " + std::to_string(segments);
        return false;
    }
    SolidStats st0;
    if (!solid_check(s, st0, err)) {
        err = "fillet: the input solid is not valid: " + err;
        return false;
    }
    std::string cerr;
    if (!solid_is_convex(s, cerr)) {
        err = "fillet: the input solid is not convex: " + cerr;
        return false;
    }
    // Face planes (outward normals, from the winding).
    std::vector<Plane> planes;
    for (const SolidFace& f : s.faces) {
        Plane p;
        if (!face_plane(s, f, p)) {
            err = "fillet: a face has no usable plane";
            return false;
        }
        planes.push_back(p);
    }
    // Erode: each face translated inward by `radius` along its
    // normal, then clipped against every other face's eroded plane.
    // The eroded solid is the intersection of the eroded half-spaces,
    // so each of its faces is exactly one translated original face
    // clipped by the rest.
    struct EFace {
        std::vector<D3> poly;
        D3 n;
    };
    std::vector<EFace> eroded;
    for (size_t i = 0; i < s.faces.size(); ++i) {
        std::vector<D3> poly;
        for (uint32_t vi : s.faces[i].v) poly.push_back(d3(s.verts[vi]) - planes[i].n * radius);
        for (size_t j = 0; j < s.faces.size(); ++j) {
            if (j == i) continue;
            const Plane ep{planes[j].n, planes[j].d + radius};
            poly = clip_poly_plane(poly, ep);
            if (poly.size() < 3) break;
        }
        if (poly.size() < 3) continue;
        if (poly_area_d3(poly) <= kArea) continue;
        eroded.push_back(EFace{poly, planes[i].n});
    }
    if (eroded.size() < 4) {
        err = "fillet: radius " + fmt(radius) +
              " is too large: the solid erodes to fewer than 4 faces "
              "(opposite faces meet before the fillet can round them)";
        return false;
    }
    double evol = 0.0;
    for (const EFace& f : eroded) {
        const D3 a = f.poly[0];
        for (size_t i = 1; i + 1 < f.poly.size(); ++i)
            evol += dot(a, cross(f.poly[i], f.poly[i + 1])) / 6.0;
    }
    if (evol <= 1e-12) {
        err = "fillet: radius " + fmt(radius) +
              " is too large: the solid erodes to no volume";
        return false;
    }
    // Weld the eroded vertices so every construction below shares
    // the same doubles: a flat face's corner, a cylinder's endpoint
    // and a sphere patch's vertex are the same point, computed once.
    std::vector<D3> all;
    for (const EFace& f : eroded)
        for (const D3& v : f.poly) all.push_back(v);
    std::vector<uint32_t> remap;
    std::vector<D3> everts = weld_verts(all, remap);
    std::vector<std::vector<uint32_t>> efaces;
    {
        size_t k = 0;
        for (const EFace& f : eroded) {
            std::vector<uint32_t> idx;
            for (size_t i = 0; i < f.poly.size(); ++i) idx.push_back(remap[k + i]);
            k += f.poly.size();
            efaces.push_back(idx);
        }
    }
    // Edge -> faces, and vertex -> faces, of the eroded solid.
    std::map<std::pair<uint32_t, uint32_t>, std::vector<int>> edge_faces;
    std::map<uint32_t, std::vector<int>> vert_faces;
    for (size_t fi = 0; fi < efaces.size(); ++fi) {
        const auto& idx = efaces[fi];
        for (size_t i = 0; i < idx.size(); ++i) {
            const uint32_t a = idx[i], b = idx[(i + 1) % idx.size()];
            const auto key = a < b ? std::make_pair(a, b) : std::make_pair(b, a);
            edge_faces[key].push_back(static_cast<int>(fi));
            vert_faces[a].push_back(static_cast<int>(fi));
        }
    }
    for (const auto& kv : edge_faces) {
        if (kv.second.size() != 2) {
            err = "fillet: the eroded solid is not manifold at an edge "
                  "(erosion produced a non-manifold edge)";
            return false;
        }
    }
    // Result polygons + outward hints.
    std::vector<std::vector<D3>> polys;
    std::vector<D3> hints;
    // Flat faces: eroded faces offset back out by `radius`.
    for (size_t fi = 0; fi < eroded.size(); ++fi) {
        std::vector<D3> poly;
        for (uint32_t vi : efaces[fi]) poly.push_back(everts[vi] + eroded[fi].n * radius);
        polys.push_back(poly);
        hints.push_back(eroded[fi].n);
    }
    // Cylindrical strips: one per eroded edge, arc from the first
    // face's normal to the second's.
    for (const auto& kv : edge_faces) {
        const int f1 = kv.second[0], f2 = kv.second[1];
        const D3 n1 = eroded[static_cast<size_t>(f1)].n;
        const D3 n2 = eroded[static_cast<size_t>(f2)].n;
        if (dot(n1, n2) > 1.0 - 1e-9) continue;  // coplanar: no round to add
        const D3 a = everts[kv.first.first], b = everts[kv.first.second];
        for (int j = 0; j < segments; ++j) {
            const D3 u0 = slerp_dir(n1, n2, static_cast<double>(j) / segments);
            const D3 u1 = slerp_dir(n1, n2, static_cast<double>(j + 1) / segments);
            polys.push_back({a + u0 * radius, b + u0 * radius, b + u1 * radius,
                             a + u1 * radius});
            hints.push_back(norm(u0 + u1));
        }
    }
    // Spherical patches: one per eroded vertex, over the normal cone
    // of its incident faces. Gnomonic projection onto the tangent
    // plane at the cone's centre turns the spherical polygon into a
    // planar one (great circles stay straight), so the existing ear
    // clipper triangulates it; each triangle is then subdivided on
    // the sphere.
    for (const auto& kv : vert_faces) {
        const uint32_t vi = kv.first;
        std::vector<int> inc = kv.second;
        std::sort(inc.begin(), inc.end());
        inc.erase(std::unique(inc.begin(), inc.end()), inc.end());
        if (inc.size() < 3) {
            err = "fillet: an eroded vertex has fewer than 3 incident faces";
            return false;
        }
        std::vector<D3> ns;
        for (int fi : inc) ns.push_back(eroded[static_cast<size_t>(fi)].n);
        D3 c{0, 0, 0};
        for (const D3& n : ns) c = c + n;
        if (len(c) < 1e-12) {
            err = "fillet: the face normals at a vertex cancel out; "
                  "the spherical corner cannot be built";
            return false;
        }
        c = norm(c);
        for (const D3& n : ns) {
            if (dot(n, c) <= 1e-9) {
                err = "fillet: a vertex normal cone is too wide to "
                      "project; the spherical corner cannot be built";
                return false;
            }
        }
        // Cyclic order around c.
        D3 t1 = ns[0] - c * dot(ns[0], c);
        if (len(t1) < 1e-12) t1 = D3{1, 0, 0};
        t1 = norm(t1);
        const D3 t2 = norm(cross(c, t1));
        std::vector<std::pair<double, D3>> ordered;
        for (const D3& n : ns) {
            const D3 d = n - c * dot(n, c);
            ordered.push_back({std::atan2(dot(d, t2), dot(d, t1)), n});
        }
        std::sort(ordered.begin(), ordered.end(),
                  [](const auto& a, const auto& b) { return a.first < b.first; });
        std::vector<D3> proj;
        for (const auto& o : ordered) proj.push_back(o.second * (1.0 / dot(o.second, c)));
        std::vector<Tri> tris;
        triangulate_poly(proj, c, tris);
        const D3 v = everts[vi];
        for (const Tri& t : tris) {
            const D3 da = norm(t.a), db = norm(t.b), dc = norm(t.c);
            // Subdivide the spherical triangle into segments^2 small
            // triangles by a slerp grid. The boundary edges must use
            // exactly the same points as the cylinder strips (slerp
            // between the face normals), or the patch rim and the
            // strip side will miss each other by more than the weld
            // tolerance and the solid will not be watertight:
            // P(0,j) is slerp(da,db), P(i,0) is slerp(da,dc), and
            // P(i,w-i) is slerp(db,dc). A normalised linear
            // interpolation would trace the same arcs at a different
            // parametrisation and fail to meet the strips.
            auto P = [&](int i, int j) {
                const double w = static_cast<double>(segments);
                const double fi = static_cast<double>(i) / w;
                const D3 e1 = slerp_dir(da, dc, fi);
                const D3 e2 = slerp_dir(db, dc, fi);
                const double fj = (w - i) > 0 ? static_cast<double>(j) / (w - i) : 0.0;
                return slerp_dir(e1, e2, fj);
            };
            for (int i = 0; i < segments; ++i) {
                for (int j = 0; j < segments - i; ++j) {
                    const D3 p00 = P(i, j), p10 = P(i + 1, j), p01 = P(i, j + 1);
                    polys.push_back({v + p00 * radius, v + p10 * radius, v + p01 * radius});
                    hints.push_back(norm((p00 + p10 + p01) * (1.0 / 3.0)));
                    if (j + 1 < segments - i) {
                        const D3 p11 = P(i + 1, j + 1);
                        polys.push_back({v + p10 * radius, v + p11 * radius, v + p01 * radius});
                        hints.push_back(norm((p10 + p11 + p01) * (1.0 / 3.0)));
                    }
                }
            }
        }
    }
    out.name = s.name;
    return polygons_to_solid(polys, hints, out, err);
}

bool solid_fillet_edge(const Solid& s, uint32_t va, uint32_t vb, double radius,
                       int segments, Solid& out, std::string& err) {
    if (radius <= 0) {
        err = "fillet: radius must be positive, got " + fmt(radius);
        return false;
    }
    if (segments < 1) {
        err = "fillet: segments must be at least 1, got " + std::to_string(segments);
        return false;
    }
    SolidStats st0;
    if (!solid_check(s, st0, err)) {
        err = "fillet: the input solid is not valid: " + err;
        return false;
    }
    std::string cerr;
    if (!solid_is_convex(s, cerr)) {
        err = "fillet: the input solid is not convex: " + cerr;
        return false;
    }
    if (va >= s.verts.size() || vb >= s.verts.size() || va == vb) {
        err = "fillet: edge vertices are out of range";
        return false;
    }
    // The edge's two faces, and the edge geometry.
    std::vector<int> efaces;
    for (size_t fi = 0; fi < s.faces.size(); ++fi) {
        const auto& v = s.faces[fi].v;
        for (size_t i = 0; i < v.size(); ++i) {
            if ((v[i] == va && v[(i + 1) % v.size()] == vb) ||
                (v[i] == vb && v[(i + 1) % v.size()] == va)) {
                efaces.push_back(static_cast<int>(fi));
                break;
            }
        }
    }
    if (efaces.size() != 2) {
        err = "fillet: vertices " + std::to_string(va) + " and " + std::to_string(vb) +
              " do not share exactly one edge (found " + std::to_string(efaces.size()) +
              " faces using it)";
        return false;
    }
    const int f1 = efaces[0], f2 = efaces[1];
    const D3 n1 = d3(s.faces[static_cast<size_t>(f1)].normal);
    const D3 n2 = d3(s.faces[static_cast<size_t>(f2)].normal);
    const double cosphi = std::max(-1.0, std::min(1.0, dot(n1, n2)));
    const double phi = std::acos(cosphi);  // angle between outward normals
    if (phi < 1e-6) {
        err = "fillet: the two faces of the edge are coplanar; there is nothing to round";
        return false;
    }
    const double alpha = M_PI - phi;  // interior dihedral angle
    const double t = radius / std::tan(alpha / 2.0);   // tangent distance along each face
    const D3 v0 = d3(s.verts[va]), v1 = d3(s.verts[vb]);
    const D3 e = norm(v1 - v0);
    const double edge_len = len(v1 - v0);
    // In-face directions from the edge toward each face's interior,
    // from the face centroid: m_i is perpendicular to the edge and
    // lies in the face plane.
    auto in_face_dir = [&](int fi) {
        D3 c{0, 0, 0};
        for (uint32_t vi : s.faces[static_cast<size_t>(fi)].v) c = c + d3(s.verts[vi]);
        c = c * (1.0 / static_cast<double>(s.faces[static_cast<size_t>(fi)].v.size()));
        D3 m = c - v0;
        m = m - e * dot(m, e);
        return norm(m);
    };
    const D3 m1 = in_face_dir(f1), m2 = in_face_dir(f2);
    // The fillet cylinder's axis runs through the centres C0, C1 at
    // the two ends, offset from the edge toward the interior along
    // the dihedral bisector by d = r / sin(alpha/2). The strip and
    // the arc are built from C, not from the edge endpoints: the arc
    // point C + r*u is the tangent point on the face when u is one
    // of the face normals, and the arc bulges toward the edge from
    // the centre, inside the solid. Building the arc from the edge
    // endpoint instead would put it outside the solid.
    const D3 bis = norm((n1 + n2) * -1.0);
    const double d = radius / std::sin(alpha / 2.0);
    const D3 cen[2] = {v0 + bis * d, v1 + bis * d};
    // Tangent points, from the centres: tp is C + r*n_k, which is
    // the same point as V + m_k*t, but expressed so the strip
    // endpoints, the arc endpoints and the trim reference exactly
    // the same doubles.
    const D3 tp[2][2] = {{cen[0] + n1 * radius, cen[0] + n2 * radius},
                         {cen[1] + n1 * radius, cen[1] + n2 * radius}};
    // Pre-checks, per end: each tangent point must lie on a straight
    // side edge of its face incident at the endpoint, and the tangent
    // distance must fit inside that edge. A curved rim fails here,
    // with the reason, instead of leaving a gap. The side-edge
    // neighbour vertex is recorded for the end-face surgery below.
    uint32_t side_w[2][2] = {{0, 0}, {0, 0}};
    for (int end = 0; end < 2; ++end) {
        const uint32_t vv = end == 0 ? va : vb;
        const D3 vp = end == 0 ? v0 : v1;
        for (int k = 0; k < 2; ++k) {
            const int fi = k == 0 ? f1 : f2;
            const D3 mk = k == 0 ? m1 : m2;
            bool on_edge = false;
            double edge_len_k = 0.0;
            for (size_t i = 0; i < s.faces[static_cast<size_t>(fi)].v.size(); ++i) {
                const uint32_t a = s.faces[static_cast<size_t>(fi)].v[i];
                const uint32_t b = s.faces[static_cast<size_t>(fi)].v[(i + 1) % s.faces[static_cast<size_t>(fi)].v.size()];
                if (a != vv && b != vv) continue;
                const uint32_t w = a == vv ? b : a;
                const D3 wv = d3(s.verts[w]);
                const D3 dir = norm(wv - vp);
                if (dot(dir, mk) < 1.0 - 1e-6) continue;
                on_edge = true;
                edge_len_k = len(wv - vp);
                side_w[end][k] = w;
                break;
            }
            if (!on_edge) {
                err = "fillet: the tangent point on face " + std::to_string(fi) +
                      " at vertex " + std::to_string(vv) +
                      " does not lie on a straight side edge of that face "
                      "(a curved rim cannot be closed); single-edge fillet "
                      "needs straight side edges at the endpoints";
                return false;
            }
            if (t > edge_len_k + 1e-9) {
                err = "fillet: radius " + fmt(radius) + " is too large: the tangent point "
                      "would pass the next vertex on face " + std::to_string(fi) +
                      " (tangent distance " + fmt(t) + " > side edge " + fmt(edge_len_k) + ")";
                return false;
            }
        }
    }
    (void)edge_len;
    // End-face surgery (v2.0 P7 slice 3 scope). At each end the
    // fillet is closed by the third face at that vertex, whose
    // corner is replaced by the arc chain [T1, arc..., T2]. That is
    // only correct when the end is simple and extruded: exactly
    // three faces meet at the vertex (F1, F2 and one end face G),
    // and G's plane is the plane perpendicular to the edge at the
    // vertex, so the arc points lie in G's plane and G stays planar.
    // A non-simple vertex, or an end face that is not perpendicular
    // to the edge (the fillet would run out along the adjacent
    // faces), is refused with the reason, not built wrong.
    int end_face[2] = {-1, -1};
    for (int end = 0; end < 2; ++end) {
        const uint32_t vv = end == 0 ? va : vb;
        std::vector<int> incident;
        for (size_t fi = 0; fi < s.faces.size(); ++fi) {
            const auto& v = s.faces[fi].v;
            if (std::find(v.begin(), v.end(), vv) == v.end()) continue;
            if (static_cast<int>(fi) == f1 || static_cast<int>(fi) == f2) continue;
            incident.push_back(static_cast<int>(fi));
        }
        if (incident.size() != 1) {
            err = "fillet: vertex " + std::to_string(vv) + " at the end of the edge has " +
                  std::to_string(incident.size() + 2) +
                  " incident faces, not 3; single-edge fillet needs a simple end vertex";
            return false;
        }
        const int g = incident[0];
        const D3 ng = d3(s.faces[static_cast<size_t>(g)].normal);
        if (std::fabs(dot(ng, e)) < 1.0 - 1e-9) {
            err = "fillet: the end face at vertex " + std::to_string(vv) +
                  " is not perpendicular to the edge (its normal is not along the edge); "
                  "single-edge fillet needs an extruded end, and a fillet that runs out "
                  "along the adjacent faces is not built in this slice";
            return false;
        }
        end_face[end] = g;
    }
    // Trim the two adjacent faces by their tangent lines: clip each
    // face polygon by the plane through its tangent line, normal m_i,
    // keeping the side away from the edge.
    std::vector<std::vector<D3>> face_polys(s.faces.size());
    for (size_t fi = 0; fi < s.faces.size(); ++fi)
        for (uint32_t vi : s.faces[fi].v) face_polys[fi].push_back(d3(s.verts[vi]));
    {
        // clip_poly_plane keeps plane_dist <= 0, so the plane normal
        // must point TOWARD the edge (the side being cut away): the
        // kept side is then the face away from the edge.
        const Plane p1{m1 * -1.0, dot(m1, tp[0][0])};
        face_polys[static_cast<size_t>(f1)] = clip_poly_plane(face_polys[static_cast<size_t>(f1)], p1);
        const Plane p2{m2 * -1.0, dot(m2, tp[0][1])};
        face_polys[static_cast<size_t>(f2)] = clip_poly_plane(face_polys[static_cast<size_t>(f2)], p2);
        if (face_polys[static_cast<size_t>(f1)].size() < 3 ||
            face_polys[static_cast<size_t>(f2)].size() < 3) {
            err = "fillet: trimming the adjacent faces by the tangent lines "
                  "left fewer than 3 vertices";
            return false;
        }
    }
    // Replace the corner of each end face by the arc chain. The arc
    // lies inside the triangle [V, T1, T2] (its midpoint is closer
    // to V than the chord), so the replaced polygon stays simple.
    for (int end = 0; end < 2; ++end) {
        const D3 vp = end == 0 ? v0 : v1;
        const int g = end_face[end];
        std::vector<D3>& poly = face_polys[static_cast<size_t>(g)];
        size_t vi = poly.size();
        for (size_t i = 0; i < poly.size(); ++i)
            if (len(poly[i] - vp) < 1e-9) {
                vi = i;
                break;
            }
        if (vi == poly.size()) {
            err = "fillet: the end face at vertex " + std::to_string(end == 0 ? va : vb) +
                  " does not contain that vertex";
            return false;
        }
        const D3 prev = poly[(vi + poly.size() - 1) % poly.size()];
        const D3 next = poly[(vi + 1) % poly.size()];
        const D3 w1p = d3(s.verts[side_w[end][0]]);
        const D3 w2p = d3(s.verts[side_w[end][1]]);
        std::vector<D3> chain;
        if (len(prev - w1p) < 1e-9 && len(next - w2p) < 1e-9) {
            chain.push_back(tp[end][0]);
            for (int j = 1; j < segments; ++j)
                chain.push_back(cen[end] + slerp_dir(n1, n2, static_cast<double>(j) / segments) * radius);
            chain.push_back(tp[end][1]);
        } else if (len(prev - w2p) < 1e-9 && len(next - w1p) < 1e-9) {
            chain.push_back(tp[end][1]);
            for (int j = segments - 1; j >= 1; --j)
                chain.push_back(cen[end] + slerp_dir(n1, n2, static_cast<double>(j) / segments) * radius);
            chain.push_back(tp[end][0]);
        } else {
            err = "fillet: the end face at vertex " + std::to_string(end == 0 ? va : vb) +
                  " does not have the two side-edge neighbours around that vertex";
            return false;
        }
        std::vector<D3> rebuilt;
        for (size_t i = 0; i < poly.size(); ++i) {
            if (i == vi) {
                for (const D3& p : chain) rebuilt.push_back(p);
            } else {
                rebuilt.push_back(poly[i]);
            }
        }
        poly = rebuilt;
    }
    // Result polygons + hints: the trimmed faces, the end faces with
    // their corners replaced by the arc, and the cylindrical strip
    // from the centres C0, C1.
    std::vector<std::vector<D3>> polys;
    std::vector<D3> hints;
    for (size_t fi = 0; fi < face_polys.size(); ++fi) {
        polys.push_back(face_polys[fi]);
        hints.push_back(d3(s.faces[fi].normal));
    }
    for (int j = 0; j < segments; ++j) {
        const D3 u0 = slerp_dir(n1, n2, static_cast<double>(j) / segments);
        const D3 u1 = slerp_dir(n1, n2, static_cast<double>(j + 1) / segments);
        polys.push_back({cen[0] + u0 * radius, cen[1] + u0 * radius, cen[1] + u1 * radius,
                         cen[0] + u1 * radius});
        hints.push_back(norm(u0 + u1));
    }
    out.name = s.name;
    return polygons_to_solid(polys, hints, out, err);
}

/// --- Manufacture check (v4.0 slice 12) ---------------------------------
/// One measured report over a part given as vertices + polygonal
/// faces (a Solid directly, or a Mesh through the same path). See
/// solid.hpp for what each number means and how it is sampled.
namespace {

ManufactureReport manufacture_report(const std::vector<D3>& verts,
                                     const std::vector<std::vector<uint32_t>>& faces,
                                     const ManufactureThresholds& th) {
    ManufactureReport rep;
    if (verts.empty() || faces.empty()) {
        rep.defects.push_back("part has no geometry (no vertices or no faces)");
        rep.passed = false;
        return rep;
    }
    // Bounds.
    D3 lo = verts[0], hi = verts[0];
    for (const D3& v : verts) {
        lo.x = std::min(lo.x, v.x);
        lo.y = std::min(lo.y, v.y);
        lo.z = std::min(lo.z, v.z);
        hi.x = std::max(hi.x, v.x);
        hi.y = std::max(hi.y, v.y);
        hi.z = std::max(hi.z, v.z);
    }
    rep.bbox_min = f3(lo);
    rep.bbox_max = f3(hi);
    const double diag = len(hi - lo);

    // Edge map, face areas, planarity, smallest edge/face.
    std::map<std::pair<uint32_t, uint32_t>, std::vector<int>> edge_faces;
    rep.min_edge_length = 1e300;
    rep.min_face_area = 1e300;
    std::vector<D3> face_normals(faces.size(), D3{0, 0, 1});
    Solid probe;
    probe.verts.reserve(verts.size());
    for (const D3& v : verts) probe.verts.push_back(f3(v));
    for (size_t fi = 0; fi < faces.size(); ++fi) {
        const auto& f = faces[fi];
        if (f.size() < 3) {
            ++rep.degenerate_faces;
            continue;
        }
        D3 nrm{0, 0, 0};
        for (size_t i = 0; i < f.size(); ++i) {
            const uint32_t a = f[i], b = f[(i + 1) % f.size()];
            nrm = nrm + cross(verts[a], verts[b]);
            rep.min_edge_length =
                std::min(rep.min_edge_length, len(verts[b] - verts[a]));
            const auto key = a < b ? std::make_pair(a, b) : std::make_pair(b, a);
            edge_faces[key].push_back(static_cast<int>(fi));
        }
        const double area = 0.5 * len(nrm);
        rep.surface_area += area;
        rep.min_face_area = std::min(rep.min_face_area, area);
        if (area <= kArea) ++rep.degenerate_faces;
        if (len(nrm) > 1e-14) face_normals[fi] = norm(nrm);
        // Planarity: worst vertex distance from the face plane.
        Plane p;
        SolidFace sf;
        sf.v = f;
        if (face_plane(probe, sf, p)) {
            for (uint32_t vi : f)
                rep.max_planarity_deviation = std::max(
                    rep.max_planarity_deviation, std::fabs(plane_dist(p, verts[vi])));
        }
    }
    for (const auto& kv : edge_faces) {
        if (kv.second.size() == 1) ++rep.boundary_edges;
        else if (kv.second.size() > 2) ++rep.nonmanifold_edges;
    }
    rep.watertight = rep.boundary_edges == 0 && rep.nonmanifold_edges == 0;

    // Triangulate (ear-clipped) with vertex identity kept, for
    // shells, self-intersection and ray sampling.
    struct IdTri {
        std::array<uint32_t, 3> v;
        int face;
    };
    std::vector<IdTri> idtris;
    std::vector<Tri> tris;
    for (size_t fi = 0; fi < faces.size(); ++fi) {
        if (faces[fi].size() < 3) continue;
        std::vector<std::array<uint32_t, 3>> ft;
        if (!ear_clip_face(verts, faces[fi], face_normals[fi], ft)) continue;
        for (const auto& t : ft) {
            const Tri tri{verts[t[0]], verts[t[1]], verts[t[2]], face_normals[fi]};
            if (tri_area(tri.a, tri.b, tri.c) <= kArea) continue;
            idtris.push_back(IdTri{t, static_cast<int>(fi)});
            tris.push_back(tri);
        }
    }
    rep.triangles = static_cast<int>(tris.size());

    // Shells: faces connected through shared edges (union-find).
    std::vector<int> parent(faces.size());
    for (size_t i = 0; i < faces.size(); ++i) parent[i] = static_cast<int>(i);
    std::function<int(int)> find_root = [&](int x) {
        return parent[x] == x ? x : parent[x] = find_root(parent[x]);
    };
    for (const auto& kv : edge_faces) {
        for (size_t i = 1; i < kv.second.size(); ++i) {
            const int ra = find_root(kv.second[0]), rb = find_root(kv.second[i]);
            if (ra != rb) parent[ra] = rb;
        }
    }
    std::map<int, double> shell_volume;
    for (const IdTri& t : idtris) {
        const int root = find_root(t.face);
        shell_volume[root] +=
            dot(verts[t.v[0]], cross(verts[t.v[1]], verts[t.v[2]])) / 6.0;
    }
    rep.shells = static_cast<int>(shell_volume.size());
    rep.volume = 0.0;
    int outer_shells = 0;
    for (const auto& kv : shell_volume) {
        rep.volume += kv.second;
        if (kv.second > 0) {
            ++outer_shells;
        } else if (kv.second < 0) {
            ++rep.void_shells;
            rep.void_volume += -kv.second;
        }
    }
    // A single shell wound inward is not a void, it is an inverted
    // part: reclassify so the defect names the real problem.
    const bool inverted = rep.shells == 1 && rep.void_shells == 1;
    if (inverted) {
        rep.void_shells = 0;
        rep.void_volume = 0.0;
    }

    // Self-intersections: triangle pairs crossing without sharing a
    // vertex. Candidates from a uniform grid over triangle bounds.
    {
        const double cell = std::max(diag / 64.0, 1e-9);
        auto cell_of = [&](double x, double base) {
            return static_cast<long long>(std::floor((x - base) / cell));
        };
        struct KeyHash {
            size_t operator()(const std::array<long long, 3>& k) const {
                return std::hash<long long>{}(k[0] * 73856093LL ^ k[1] * 19349663LL ^
                                              k[2] * 83492791LL);
            }
        };
        std::unordered_map<std::array<long long, 3>, std::vector<int>, KeyHash> grid;
        for (size_t i = 0; i < tris.size(); ++i) {
            D3 tlo = tris[i].a, thi = tris[i].a;
            for (const D3* v : {&tris[i].b, &tris[i].c}) {
                tlo.x = std::min(tlo.x, v->x);
                tlo.y = std::min(tlo.y, v->y);
                tlo.z = std::min(tlo.z, v->z);
                thi.x = std::max(thi.x, v->x);
                thi.y = std::max(thi.y, v->y);
                thi.z = std::max(thi.z, v->z);
            }
            for (long long cx = cell_of(tlo.x, lo.x); cx <= cell_of(thi.x, lo.x); ++cx)
                for (long long cy = cell_of(tlo.y, lo.y); cy <= cell_of(thi.y, lo.y); ++cy)
                    for (long long cz = cell_of(tlo.z, lo.z); cz <= cell_of(thi.z, lo.z); ++cz)
                        grid[{cx, cy, cz}].push_back(static_cast<int>(i));
        }
        std::set<long long> seen_pairs;
        for (const auto& kv : grid) {
            const auto& cell_tris = kv.second;
            for (size_t i = 0; i < cell_tris.size(); ++i) {
                for (size_t j = i + 1; j < cell_tris.size(); ++j) {
                    const int a = cell_tris[i], b = cell_tris[j];
                    const long long key =
                        static_cast<long long>(std::min(a, b)) * 100000000LL +
                        std::max(a, b);
                    if (!seen_pairs.insert(key).second) continue;
                    bool shared = false;
                    for (uint32_t va : idtris[a].v)
                        for (uint32_t vb : idtris[b].v)
                            if (va == vb) shared = true;
                    if (shared) continue;
                    D3 p, q;
                    if (tri_tri_segment(tris[a], tris[b], p, q)) {
                        ++rep.self_intersections;
                        if (rep.self_intersection_points.size() < 5)
                            rep.self_intersection_points.push_back(f3((p + q) * 0.5));
                    }
                }
            }
        }
    }

    // Wall thickness + overhang, sampled per surface triangle.
    const TriBvh bvh(tris);
    const D3 up = norm(d3(th.build_dir));
    const double cos_limit =
        std::cos(th.overhang_angle_deg * 3.14159265358979323846 / 180.0);
    double min_proj = 1e300;
    for (const D3& v : verts) min_proj = std::min(min_proj, dot(v, up));
    std::vector<double> thicknesses;
    int missed_rays = 0;
    for (const Tri& t : tris) {
        const double area = tri_area(t.a, t.b, t.c);
        const D3 n = norm(cross(t.b - t.a, t.c - t.a));
        const D3 centroid = tri_centroid(t);
        const double facing = dot(n, up);
        if (facing < -cos_limit) {
            if (dot(centroid, up) <= min_proj + 1e-6 * std::max(diag, 1.0))
                rep.base_area += area;
            else
                rep.overhang_area += area;
        }
        // Inward ray from just inside the surface to the first exit.
        const D3 origin = centroid - n * 1e-6;
        const double hit = bvh.ray_first_hit(origin, n * -1.0, 1e-7);
        if (hit > 0) {
            const double thickness = hit + 1e-6;
            thicknesses.push_back(thickness);
            if (rep.wall_samples == 0 || thickness < rep.min_wall_thickness) {
                rep.min_wall_thickness = thickness;
                rep.min_wall_at = f3(centroid);
            }
            ++rep.wall_samples;
        } else {
            ++missed_rays;
        }
    }
    if (!thicknesses.empty()) {
        std::vector<double> sorted = thicknesses;
        std::sort(sorted.begin(), sorted.end());
        rep.median_wall_thickness = sorted[sorted.size() / 2];
    }
    rep.overhang_fraction =
        rep.surface_area > 0 ? rep.overhang_area / rep.surface_area : 0.0;
    if (rep.min_edge_length > 1e299) rep.min_edge_length = 0.0;
    if (rep.min_face_area > 1e299) rep.min_face_area = 0.0;

    // Verdict: every failure named.
    if (!rep.watertight)
        rep.defects.push_back("not watertight: " +
                              std::to_string(rep.boundary_edges) +
                              " boundary edges, " +
                              std::to_string(rep.nonmanifold_edges) +
                              " non-manifold edges");
    if (rep.degenerate_faces > 0)
        rep.defects.push_back(std::to_string(rep.degenerate_faces) +
                              " degenerate faces");
    if (inverted)
        rep.defects.push_back(
            "surface is wound inward (negative enclosed volume); "
            "inside and outside are swapped");
    else if (rep.volume <= 1e-12)
        rep.defects.push_back("encloses no positive volume (" + fmt(rep.volume) + ")");
    if (outer_shells > 1)
        rep.defects.push_back("part is " + std::to_string(outer_shells) +
                              " separate bodies, not one connected part");
    if (rep.void_shells > 0 && !th.allow_voids)
        rep.defects.push_back(std::to_string(rep.void_shells) +
                              " enclosed void(s), total void volume " +
                              fmt(rep.void_volume) +
                              " — a trapped cavity cannot be manufactured "
                              "or inspected");
    if (rep.self_intersections > 0) {
        std::string where;
        if (!rep.self_intersection_points.empty()) {
            const Vec3& p = rep.self_intersection_points[0];
            where = " (first at " + fmt(p.x) + ", " + fmt(p.y) + ", " + fmt(p.z) + ")";
        }
        rep.defects.push_back(std::to_string(rep.self_intersections) +
                              " self-intersecting triangle pairs" + where);
    }
    if (missed_rays > 0 && rep.watertight)
        rep.defects.push_back("wall sampling: " + std::to_string(missed_rays) +
                              " inward rays found no exit surface");
    if (th.min_wall > 0 && rep.wall_samples > 0 &&
        rep.min_wall_thickness < th.min_wall)
        rep.defects.push_back(
            "minimum wall thickness " + fmt(rep.min_wall_thickness) + " at (" +
            fmt(rep.min_wall_at.x) + ", " + fmt(rep.min_wall_at.y) + ", " +
            fmt(rep.min_wall_at.z) + ") is below the required " +
            fmt(th.min_wall) + " (sampled at " +
            std::to_string(rep.wall_samples) + " surface centroids)");
    if (th.max_overhang_fraction >= 0 &&
        rep.overhang_fraction > th.max_overhang_fraction)
        rep.defects.push_back(
            "overhang fraction " + fmt(rep.overhang_fraction) +
            " exceeds the allowed " + fmt(th.max_overhang_fraction) +
            " (downward area steeper than " + fmt(th.overhang_angle_deg) +
            " degrees from vertical against the build direction)");
    rep.passed = rep.defects.empty();
    return rep;
}

}  // namespace

ManufactureReport solid_manufacture_check(const Solid& s,
                                          const ManufactureThresholds& th) {
    std::vector<D3> verts;
    verts.reserve(s.verts.size());
    for (const Vec3& v : s.verts) verts.push_back(d3(v));
    std::vector<std::vector<uint32_t>> faces;
    faces.reserve(s.faces.size());
    for (const SolidFace& f : s.faces) faces.push_back(f.v);
    return manufacture_report(verts, faces, th);
}

ManufactureReport mesh_manufacture_check(const Mesh& m,
                                         const ManufactureThresholds& th) {
    std::vector<D3> verts;
    verts.reserve(m.positions.size());
    for (const Vec3& v : m.positions) verts.push_back(d3(v));
    std::vector<std::vector<uint32_t>> faces;
    faces.reserve(m.faces.size());
    for (const Face& f : m.faces) faces.push_back(f.v);
    return manufacture_report(verts, faces, th);
}

int find_solid(const Scene& s, const std::string& name) {
    const std::string k = lower_str(name);
    for (size_t i = 0; i < s.solids.size(); ++i)
        if (lower_str(s.solids[i].name) == k) return static_cast<int>(i);
    return -1;
}

}  // namespace kiln
