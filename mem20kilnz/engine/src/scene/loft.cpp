#include "loft.hpp"

#include "nurbs.hpp"
#include "p8.hpp"
#include "scene.hpp"
#include "solid.hpp"

#include <algorithm>
#include <cmath>
#include <map>
#include <utility>
#include <vector>

namespace kiln {
namespace {

using nlohmann::json;

LoftResult fail(const std::string& m) {
    LoftResult r;
    r.ok = false;
    r.message = m;
    return r;
}
LoftResult ok(json data, const std::string& m = "") {
    LoftResult r;
    r.ok = true;
    r.message = m;
    r.data = std::move(data);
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

struct D3 {
    double x = 0, y = 0, z = 0;
    D3() = default;
    D3(Vec3 v) : x(v.x), y(v.y), z(v.z) {}
    D3(double a, double b, double c) : x(a), y(b), z(c) {}
    D3 operator+(D3 o) const { return {x + o.x, y + o.y, z + o.z}; }
    D3 operator-(D3 o) const { return {x - o.x, y - o.y, z - o.z}; }
    D3 operator*(double s) const { return {x * s, y * s, z * s}; }
    Vec3 to_vec3() const {
        return {static_cast<float>(x), static_cast<float>(y),
                static_cast<float>(z)};
    }
};
double dot(D3 a, D3 b) { return a.x * b.x + a.y * b.y + a.z * b.z; }
D3 cross(D3 a, D3 b) {
    return {a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z,
            a.x * b.y - a.y * b.x};
}
double len(D3 a) { return std::sqrt(dot(a, a)); }
D3 unit(D3 a) {
    double l = len(a);
    return l > 0 ? a * (1.0 / l) : D3{};
}
json j3(D3 v) { return json::array({v.x, v.y, v.z}); }
const double kPi = 3.14159265358979323846;

const NurbsCurve* curve_ptr(const Scene& s, const std::string& name) {
    for (const auto& c : s.curves)
        if (c.name == name) return &c;
    return nullptr;
}

// ---------------------------------------------------------------------------
// Profile measurement
// ---------------------------------------------------------------------------

struct ProfileInfo {
    std::string name;
    bool closed = false;
    D3 center;             // centroid of sampled points
    D3 normal;             // Newell normal (unit; zero if degenerate)
    double mean_radius = 0;
    double max_radius = 0;
    std::vector<D3> ring;  // samples (seam duplicate excluded if closed)
};

ProfileInfo measure_profile(const NurbsCurve& c, int samples) {
    ProfileInfo info;
    info.name = c.name;
    info.closed = c.closed;
    const double u0 = nurbs_curve_u_min(c), u1 = nurbs_curve_u_max(c);
    const int n = c.closed ? samples : samples + 1;
    for (int i = 0; i < n; ++i) {
        const double u = c.closed
                             ? u0 + (u1 - u0) * double(i) / double(samples)
                             : u0 + (u1 - u0) * double(i) / double(samples);
        info.ring.emplace_back(nurbs_curve_point(c, u));
    }
    D3 sum;
    for (const D3& p : info.ring) sum = sum + p;
    info.center = sum * (1.0 / double(info.ring.size()));
    double rsum = 0;
    for (const D3& p : info.ring) {
        const double r = len(p - info.center);
        rsum += r;
        info.max_radius = std::max(info.max_radius, r);
    }
    info.mean_radius = rsum / double(info.ring.size());
    // Newell normal over the ring (closed wrap for closed profiles).
    D3 nw;
    const size_t m = info.ring.size();
    const size_t edges = c.closed ? m : m - 1;
    for (size_t i = 0; i < edges; ++i) {
        const D3 a = info.ring[i] - info.center;
        const D3 b = info.ring[(i + 1) % m] - info.center;
        nw = nw + cross(a, b);
    }
    info.normal = unit(nw);
    return info;
}

struct PairMeasure {
    double twist_deg = 0;
    bool twist_valid = false;
    double aligned_rms = 0;    // index-aligned relative-ring RMS
    int best_shift = 0;        // cyclic shift of ring samples
    double best_shift_rms = 0;
};

PairMeasure measure_pair(const ProfileInfo& a, const ProfileInfo& b, D3 axis) {
    PairMeasure pm;
    const size_t n = std::min(a.ring.size(), b.ring.size());
    if (n == 0) return pm;
    auto rel = [](const ProfileInfo& p, size_t i) {
        return p.ring[i] - p.center;
    };
    double ss = 0;
    for (size_t i = 0; i < n; ++i) {
        const D3 d = rel(a, i) - rel(b, i);
        ss += dot(d, d);
    }
    pm.aligned_rms = std::sqrt(ss / double(n));
    pm.best_shift_rms = pm.aligned_rms;
    if (a.closed && b.closed && a.ring.size() == b.ring.size()) {
        for (size_t s = 1; s < n; ++s) {
            double s2 = 0;
            for (size_t i = 0; i < n; ++i) {
                const D3 d = rel(a, i) - rel(b, (i + s) % n);
                s2 += dot(d, d);
            }
            const double rms = std::sqrt(s2 / double(n));
            if (rms < pm.best_shift_rms) {
                pm.best_shift_rms = rms;
                pm.best_shift = static_cast<int>(s);
            }
        }
    }
    // Start-point phase twist about the loft axis.
    if (len(axis) > 0) {
        D3 va = rel(a, 0), vb = rel(b, 0);
        va = va - axis * dot(va, axis);
        vb = vb - axis * dot(vb, axis);
        if (len(va) > 1e-9 && len(vb) > 1e-9) {
            va = unit(va);
            vb = unit(vb);
            pm.twist_deg =
                std::atan2(dot(cross(va, vb), axis), dot(va, vb)) * 180.0 / kPi;
            pm.twist_valid = true;
        }
    }
    return pm;
}

// Segment vs triangle, interior crossing only (shared-edge touches
// excluded by the barycentric/t margins).
bool segment_crosses_tri(D3 p0, D3 p1, D3 a, D3 b, D3 c, D3& hit) {
    const D3 e1 = b - a, e2 = c - a, d = p1 - p0;
    const D3 pv = cross(d, e2);
    const double det = dot(e1, pv);
    if (std::fabs(det) < 1e-14) return false;  // parallel / coplanar
    const double inv = 1.0 / det;
    const D3 tv = p0 - a;
    // Barycentric margins are ~0: a reversed-profile loft pinches
    // through a grid line, so crossings land exactly on triangle
    // edges. Shared-vertex pairs are already excluded by the
    // caller, so edge touches here are real self-intersections.
    const double u = dot(tv, pv) * inv;
    if (u < -1e-10 || u > 1.0 + 1e-10) return false;
    const D3 qv = cross(tv, e1);
    const double v = dot(d, qv) * inv;
    if (v < -1e-10 || u + v > 1.0 + 1e-10) return false;
    const double t = dot(e2, qv) * inv;
    if (t <= 1e-9 || t >= 1.0 - 1e-9) return false;
    hit = p0 + d * t;
    return true;
}

struct SelfHits {
    int pairs = 0;
    std::vector<D3> points;
};

SelfHits mesh_self_intersections(const Mesh& m) {
    SelfHits out;
    struct Tri {
        D3 p[3];
        uint32_t v[3];
        D3 lo, hi;
    };
    std::vector<Tri> tris;
    for (const Face& f : m.faces) {
        if (f.v.size() < 3) continue;
        for (size_t k = 1; k + 1 < f.v.size(); ++k) {
            Tri t;
            t.v[0] = f.v[0];
            t.v[1] = f.v[k];
            t.v[2] = f.v[k + 1];
            for (int i = 0; i < 3; ++i) t.p[i] = D3(m.positions[t.v[i]]);
            t.lo = t.hi = t.p[0];
            for (int i = 1; i < 3; ++i) {
                t.lo.x = std::min(t.lo.x, t.p[i].x);
                t.lo.y = std::min(t.lo.y, t.p[i].y);
                t.lo.z = std::min(t.lo.z, t.p[i].z);
                t.hi.x = std::max(t.hi.x, t.p[i].x);
                t.hi.y = std::max(t.hi.y, t.p[i].y);
                t.hi.z = std::max(t.hi.z, t.p[i].z);
            }
            tris.push_back(t);
        }
    }
    for (size_t i = 0; i < tris.size(); ++i) {
        for (size_t j = i + 1; j < tris.size(); ++j) {
            const Tri& A = tris[i];
            const Tri& B = tris[j];
            bool shared = false;
            for (int a = 0; a < 3 && !shared; ++a)
                for (int b = 0; b < 3; ++b)
                    if (A.v[a] == B.v[b]) shared = true;
            if (shared) continue;
            if (A.hi.x < B.lo.x || B.hi.x < A.lo.x || A.hi.y < B.lo.y ||
                B.hi.y < A.lo.y || A.hi.z < B.lo.z || B.hi.z < A.lo.z)
                continue;
            D3 hit;
            bool crossed = false;
            for (int e = 0; e < 3 && !crossed; ++e)
                crossed = segment_crosses_tri(A.p[e], A.p[(e + 1) % 3], B.p[0],
                                              B.p[1], B.p[2], hit);
            for (int e = 0; e < 3 && !crossed; ++e)
                crossed = segment_crosses_tri(B.p[e], B.p[(e + 1) % 3], A.p[0],
                                              A.p[1], A.p[2], hit);
            if (crossed) {
                out.pairs++;
                if (out.points.size() < 8) out.points.push_back(hit);
            }
        }
    }
    return out;
}

double mesh_area(const Mesh& m) {
    double area = 0;
    for (const Face& f : m.faces) {
        if (f.v.size() < 3) continue;
        const D3 a(m.positions[f.v[0]]);
        for (size_t k = 1; k + 1 < f.v.size(); ++k)
            area += 0.5 * len(cross(D3(m.positions[f.v[k]]) - a,
                                    D3(m.positions[f.v[k + 1]]) - a));
    }
    return area;
}

double mesh_signed_volume(const Mesh& m) {
    double v = 0;
    for (const Face& f : m.faces) {
        if (f.v.size() < 3) continue;
        const D3 a(m.positions[f.v[0]]);
        for (size_t k = 1; k + 1 < f.v.size(); ++k)
            v += dot(a, cross(D3(m.positions[f.v[k]]),
                              D3(m.positions[f.v[k + 1]]))) /
                 6.0;
    }
    return v;
}

void mesh_bbox(const Mesh& m, D3& lo, D3& hi) {
    lo = hi = m.positions.empty() ? D3{} : D3(m.positions[0]);
    for (const Vec3& p : m.positions) {
        lo.x = std::min(lo.x, double(p.x));
        lo.y = std::min(lo.y, double(p.y));
        lo.z = std::min(lo.z, double(p.z));
        hi.x = std::max(hi.x, double(p.x));
        hi.y = std::max(hi.y, double(p.y));
        hi.z = std::max(hi.z, double(p.z));
    }
}

// ---------------------------------------------------------------------------
// Loft audit core (shared by audit / repair / loft op result)
// ---------------------------------------------------------------------------

struct LoftAudit {
    bool built = false;
    std::string build_error;
    NurbsSurface surface;
    std::vector<ProfileInfo> infos;
    D3 axis;
    double axis_length = 0;
    std::vector<double> off_axis;
    std::vector<double> deviation_max;
    std::vector<double> deviation_rms;
    double max_deviation = 0;
    std::vector<PairMeasure> pairs;
    double max_abs_twist_deg = 0;
    std::vector<std::string> defects;
    bool cappable = false;
    std::string no_solid_reason;
    bool solid_built = false;
    std::string solid_error;
    double volume = 0;
    double area = 0;
    D3 bbox_lo, bbox_hi;
    int triangles = 0;
    SelfHits self_hits;
    int nonmanifold_edges = 0;
};

LoftAudit audit_loft(const std::vector<NurbsCurve>& profiles, int samples,
                     int nu, int nv, double twist_tol_deg, bool tessellate) {
    LoftAudit au;
    for (const NurbsCurve& p : profiles)
        au.infos.push_back(measure_profile(p, samples));
    const D3 span = au.infos.back().center - au.infos.front().center;
    au.axis_length = len(span);
    au.axis = unit(span);
    for (const ProfileInfo& info : au.infos) {
        double off = 0;
        if (au.axis_length > 0) {
            const D3 rel = info.center - au.infos.front().center;
            off = len(rel - au.axis * dot(rel, au.axis));
        }
        au.off_axis.push_back(off);
    }
    if (au.axis_length <= 1e-9)
        au.defects.push_back(
            "degenerate_axis: first and last profile centres coincide, "
            "loft direction undefined");
    std::vector<const NurbsCurve*> ptrs;
    for (const NurbsCurve& p : profiles) ptrs.push_back(&p);
    std::string err;
    if (!nurbs_loft_surface(ptrs, au.surface, err)) {
        au.build_error = err;
        au.defects.push_back("loft_build_failed: " + err);
        return au;
    }
    au.built = true;
    // Deviation: surface at the interpolation v of each profile vs
    // the declared profile, sampled in u.
    const double vmin = nurbs_surface_v_min(au.surface);
    const double vmax = nurbs_surface_v_max(au.surface);
    const size_t m = profiles.size();
    for (size_t i = 0; i < m; ++i) {
        const double v = vmin + (vmax - vmin) * double(i) / double(m - 1);
        const NurbsCurve& c = profiles[i];
        const double u0 = nurbs_curve_u_min(c), u1 = nurbs_curve_u_max(c);
        double mx = 0, ss = 0;
        for (int k = 0; k < samples; ++k) {
            const double u = u0 + (u1 - u0) * double(k) / double(samples - 1);
            const D3 on_profile(nurbs_curve_point(c, u));
            const D3 on_surface(nurbs_surface_point(au.surface, u, v));
            const double d = len(on_profile - on_surface);
            mx = std::max(mx, d);
            ss += d * d;
        }
        au.deviation_max.push_back(mx);
        au.deviation_rms.push_back(std::sqrt(ss / double(samples)));
        au.max_deviation = std::max(au.max_deviation, mx);
    }
    for (size_t i = 1; i < m; ++i) {
        PairMeasure pm = measure_pair(au.infos[i - 1], au.infos[i], au.axis);
        if (pm.twist_valid)
            au.max_abs_twist_deg =
                std::max(au.max_abs_twist_deg, std::fabs(pm.twist_deg));
        au.pairs.push_back(pm);
        if (pm.twist_valid && std::fabs(pm.twist_deg) > twist_tol_deg)
            au.defects.push_back(
                "twisted_correspondence: profile '" + au.infos[i].name +
                "' start point is twisted " +
                std::to_string(pm.twist_deg) + " deg from '" +
                au.infos[i - 1].name + "' (tolerance " +
                std::to_string(twist_tol_deg) + " deg)");
        if (au.infos[i].closed && au.infos[i - 1].closed &&
            len(au.infos[i].normal) > 0 && len(au.infos[i - 1].normal) > 0 &&
            dot(au.infos[i].normal, au.infos[i - 1].normal) < 0)
            au.defects.push_back("reversed_orientation: profile '" +
                                 au.infos[i].name +
                                 "' winds opposite to '" +
                                 au.infos[i - 1].name + "'");
    }
    std::string cap_err;
    au.cappable = true;
    for (const NurbsCurve& p : profiles)
        if (!nurbs_profile_cappable(p, cap_err)) {
            au.cappable = false;
            au.no_solid_reason = cap_err;
            break;
        }
    if (tessellate) {
        Mesh mesh;
        if (au.cappable) {
            Solid solid;
            Mesh capped;
            std::string serr;
            if (nurbs_surface_to_solid(
                    au.surface, nu, nv, true,
                    nurbs_curve_centroid(profiles.front()), true,
                    nurbs_curve_centroid(profiles.back()), false, {}, false, {},
                    solid, capped, serr)) {
                au.solid_built = true;
                au.volume = solid_stats(solid).volume;
                mesh = capped;
            } else {
                au.solid_error = serr;
                au.defects.push_back("solid_build_failed: " + serr);
                nurbs_surface_tessellate(au.surface, nu, nv, mesh);
            }
        } else {
            nurbs_surface_tessellate(au.surface, nu, nv, mesh);
        }
        au.area = mesh_area(mesh);
        au.triangles = static_cast<int>(mesh.faces.size());
        mesh_bbox(mesh, au.bbox_lo, au.bbox_hi);
        au.self_hits = mesh_self_intersections(mesh);
        {
            // A reversed-profile loft pinches through a line: the
            // sheets touch along welded vertices instead of crossing
            // triangle interiors, which shows up as non-manifold
            // edges, not crossing pairs. Count both.
            std::map<std::pair<uint32_t, uint32_t>, int> edge_count;
            for (const Face& f : mesh.faces) {
                if (f.v.size() < 3) continue;
                for (size_t k = 0; k < f.v.size(); ++k) {
                    uint32_t a = f.v[k], b = f.v[(k + 1) % f.v.size()];
                    if (a > b) std::swap(a, b);
                    edge_count[{a, b}]++;
                }
            }
            for (const auto& [edge, count] : edge_count)
                if (count > 2) au.nonmanifold_edges++;
            if (au.nonmanifold_edges > 0)
                au.defects.push_back(
                    "nonmanifold_tessellation: " +
                    std::to_string(au.nonmanifold_edges) +
                    " edges shared by >2 triangles (pinched or "
                    "self-touching loft)");
        }
        if (au.self_hits.pairs > 0)
            au.defects.push_back(
                "self_intersection: " +
                std::to_string(au.self_hits.pairs) +
                " tessellation triangle pairs cross (nu=" +
                std::to_string(nu) + ", nv=" + std::to_string(nv) + ")");
    }
    return au;
}

json audit_json(const LoftAudit& au, int samples, int nu, int nv,
                double twist_tol_deg) {
    json profiles = json::array();
    for (size_t i = 0; i < au.infos.size(); ++i) {
        const ProfileInfo& info = au.infos[i];
        json row = {{"name", info.name},
                    {"closed", info.closed},
                    {"center", j3(info.center)},
                    {"off_axis_offset", au.off_axis[i]},
                    {"mean_radius", info.mean_radius},
                    {"max_radius", info.max_radius},
                    {"normal", j3(info.normal)},
                    {"normal_dot_axis",
                     len(au.axis) > 0 ? dot(info.normal, au.axis) : 0.0}};
        if (i < au.deviation_max.size()) {
            row["deviation_max"] = au.deviation_max[i];
            row["deviation_rms"] = au.deviation_rms[i];
        }
        profiles.push_back(row);
    }
    json pairs = json::array();
    for (size_t i = 0; i < au.pairs.size(); ++i) {
        const PairMeasure& pm = au.pairs[i];
        pairs.push_back(
            {{"from", au.infos[i].name},
             {"to", au.infos[i + 1].name},
             {"twist_deg", pm.twist_valid ? json(pm.twist_deg) : json(nullptr)},
             {"correspondence_rms", pm.aligned_rms},
             {"best_cyclic_shift_samples", pm.best_shift},
             {"best_cyclic_shift_rms", pm.best_shift_rms}});
    }
    json defects = json::array();
    for (const std::string& d : au.defects) defects.push_back(d);
    json hits = json::array();
    for (const D3& p : au.self_hits.points) hits.push_back(j3(p));
    json out = {{"profiles", profiles},
                {"pairs", pairs},
                {"axis", j3(au.axis)},
                {"axis_length", au.axis_length},
                {"max_off_axis_offset",
                 au.off_axis.empty()
                     ? 0.0
                     : *std::max_element(au.off_axis.begin(), au.off_axis.end())},
                {"max_profile_deviation", au.max_deviation},
                {"max_abs_twist_deg", au.max_abs_twist_deg},
                {"twist_tol_deg", twist_tol_deg},
                {"samples_per_profile", samples},
                {"tessellation", {{"nu", nu}, {"nv", nv}}},
                {"cappable", au.cappable},
                {"solid_built", au.solid_built},
                {"volume", au.solid_built ? json(au.volume) : json(nullptr)},
                {"surface_area", au.area},
                {"triangles", au.triangles},
                {"bbox_min", j3(au.bbox_lo)},
                {"bbox_max", j3(au.bbox_hi)},
                {"self_intersection_pairs", au.self_hits.pairs},
                {"nonmanifold_edges", au.nonmanifold_edges},
                {"self_intersection_points", hits},
                {"defects", defects},
                {"verdict", au.defects.empty() ? "pass" : "fail"},
                {"model",
                 "deviation/twist measured on samples of the exact "
                 "NURBS evaluation; self-intersection counted on the "
                 "tessellation (coplanar overlaps not counted); "
                 "volume/area are the tessellated solid/mesh"}};
    if (!au.no_solid_reason.empty())
        out["no_solid_reason"] = au.no_solid_reason;
    if (!au.solid_error.empty()) out["solid_error"] = au.solid_error;
    if (!au.build_error.empty()) out["build_error"] = au.build_error;
    return out;
}

bool parse_profiles(const Scene& s, const json& op, const char* verb,
                    std::vector<NurbsCurve>& profiles, std::string& err) {
    if (!op.contains("profiles") || !op["profiles"].is_array() ||
        op["profiles"].size() < 2) {
        err = std::string(verb) +
              ": 'profiles' is required (a list of at least two curve names)";
        return false;
    }
    if (op["profiles"].size() > 64) {
        err = std::string(verb) + ": at most 64 profiles per loft, got " +
              std::to_string(op["profiles"].size());
        return false;
    }
    for (const auto& pj : op["profiles"]) {
        if (!pj.is_string()) {
            err = std::string(verb) + ": profile names must be strings";
            return false;
        }
        const NurbsCurve* c = curve_ptr(s, pj.get<std::string>());
        if (!c) {
            err = std::string(verb) + ": no curve '" + pj.get<std::string>() + "'";
            return false;
        }
        profiles.push_back(*c);
    }
    return true;
}

bool parse_resolution(const json& op, const char* verb, int& samples, int& nu,
                      int& nv, double& twist_tol, std::string& err) {
    samples = static_cast<int>(num(op, "samples", 128));
    nu = static_cast<int>(num(op, "nu", 48));
    nv = static_cast<int>(num(op, "nv", 24));
    twist_tol = num(op, "twist_tol_deg", 5.0);
    if (samples < 16 || samples > 1024) {
        err = std::string(verb) + ": samples must be 16..1024, got " +
              std::to_string(samples);
        return false;
    }
    if (nu < 4 || nu > 256 || nv < 2 || nv > 256) {
        err = std::string(verb) + ": nu must be 4..256 and nv 2..256, got nu=" +
              std::to_string(nu) + " nv=" + std::to_string(nv);
        return false;
    }
    if (!(twist_tol >= 0 && twist_tol <= 180)) {
        err = std::string(verb) + ": twist_tol_deg must be 0..180, got " +
              std::to_string(twist_tol);
        return false;
    }
    return true;
}

void add_mesh_node(Scene& s, Mesh mesh, const std::string& node_name) {
    mesh.name = node_name;
    s.meshes.push_back(std::move(mesh));
    Material mat;
    mat.name = node_name + "Mat";
    s.materials.push_back(mat);
    Node n;
    n.type = NodeType::Mesh;
    n.name = node_name;
    n.mesh = static_cast<int>(s.meshes.size()) - 1;
    n.material = static_cast<int>(s.materials.size()) - 1;
    s.selection = s.add_node(n);
}

bool name_taken(const Scene& s, const std::string& name) {
    if (find_surface(s, name) >= 0) return true;
    for (const Solid& solid : s.solids)
        if (solid.name == name) return true;
    return s.find_node(name) >= 0;
}

// ---------------------------------------------------------------------------
// Repair candidates
// ---------------------------------------------------------------------------

// Distinct control points of a closed profile (seam duplicate dropped).
std::vector<Vec3> distinct_points(const NurbsCurve& c) {
    std::vector<Vec3> pts = c.points;
    if (c.closed && pts.size() > 1 &&
        len(D3(pts.front()) - D3(pts.back())) <= 1e-9)
        pts.pop_back();
    return pts;
}

// Candidate transform of a profile: optional reversal, then cyclic
// shift of distinct control points by `shift` (closed only). Knots
// are kept (reversed knots must match the reference for the
// candidate to stay loft-compatible; checked by the caller).
NurbsCurve transform_profile(const NurbsCurve& c, bool reversed, int shift) {
    NurbsCurve out = c;
    if (reversed) {
        std::reverse(out.points.begin(), out.points.end());
        std::reverse(out.weights.begin(), out.weights.end());
        const double lo = out.knots.front(), hi = out.knots.back();
        std::vector<double> rk(out.knots.size());
        for (size_t i = 0; i < out.knots.size(); ++i)
            rk[i] = lo + hi - out.knots[out.knots.size() - 1 - i];
        out.knots = rk;
    }
    if (shift != 0 && out.closed) {
        std::vector<Vec3> pts = distinct_points(out);
        std::vector<double> ws = out.weights;
        if (ws.size() == pts.size() + 1) ws.pop_back();
        const int n = static_cast<int>(pts.size());
        const int s = ((shift % n) + n) % n;
        std::vector<Vec3> sp;
        std::vector<double> sw;
        for (int i = 0; i < n; ++i) {
            sp.push_back(pts[static_cast<size_t>((i + s) % n)]);
            sw.push_back(ws[static_cast<size_t>((i + s) % n)]);
        }
        sp.push_back(sp.front());
        sw.push_back(sw.front());
        out.points = sp;
        out.weights = sw;
    }
    return out;
}

bool compatible_with(const NurbsCurve& c, const NurbsCurve& ref) {
    if (c.degree != ref.degree || c.points.size() != ref.points.size() ||
        c.knots.size() != ref.knots.size() ||
        c.weights.size() != ref.weights.size())
        return false;
    for (size_t i = 0; i < c.knots.size(); ++i)
        if (std::fabs(c.knots[i] - ref.knots[i]) > 1e-9) return false;
    for (size_t i = 0; i < c.weights.size(); ++i)
        if (std::fabs(c.weights[i] - ref.weights[i]) > 1e-9) return false;
    return true;
}

// Max distance from candidate samples to the original sampled ring
// (nearest sample): a geometry-preserving transform stays ~0.
double geometry_deviation(const NurbsCurve& cand, const ProfileInfo& orig,
                          int samples) {
    const ProfileInfo ci = measure_profile(cand, samples);
    double worst = 0;
    for (const D3& p : ci.ring) {
        double best = 1e300;
        for (const D3& q : orig.ring) best = std::min(best, len(p - q));
        worst = std::max(worst, best);
    }
    return worst;
}

// Normalised control-vector RMS between two profiles: relative
// vectors scaled by each profile's RMS radius, so a frustum's
// smaller ring still aligns by direction.
double control_rms(const NurbsCurve& a, const NurbsCurve& b) {
    const std::vector<Vec3> pa = distinct_points(a);
    const std::vector<Vec3> pb = distinct_points(b);
    const size_t n = std::min(pa.size(), pb.size());
    if (n == 0) return 1e300;
    auto centroid = [](const std::vector<Vec3>& pts) {
        D3 sum;
        for (const Vec3& p : pts) sum = sum + D3(p);
        return sum * (1.0 / double(pts.size()));
    };
    const D3 ca = centroid(pa), cb = centroid(pb);
    double ra = 0, rb = 0;
    for (size_t i = 0; i < n; ++i) {
        ra += dot(D3(pa[i]) - ca, D3(pa[i]) - ca);
        rb += dot(D3(pb[i]) - cb, D3(pb[i]) - cb);
    }
    ra = std::sqrt(ra / double(n));
    rb = std::sqrt(rb / double(n));
    if (ra <= 0 || rb <= 0) return 1e300;
    double ss = 0;
    for (size_t i = 0; i < n; ++i) {
        const D3 d = (D3(pa[i]) - ca) * (1.0 / ra) - (D3(pb[i]) - cb) * (1.0 / rb);
        ss += dot(d, d);
    }
    return std::sqrt(ss / double(n));
}

}  // namespace

json loft_profile_measurements(const std::vector<NurbsCurve>& profiles) {
    if (profiles.size() < 2) return json::object();
    const LoftAudit au = audit_loft(profiles, 64, 4, 2, 5.0, false);
    json centers = json::array();
    for (const ProfileInfo& info : au.infos) centers.push_back(j3(info.center));
    return {{"profile_centers", centers},
            {"max_off_axis_offset",
             au.off_axis.empty()
                 ? 0.0
                 : *std::max_element(au.off_axis.begin(), au.off_axis.end())},
            {"max_twist_deg", au.max_abs_twist_deg},
            {"max_profile_deviation", au.max_deviation}};
}

LoftResult loft_audit_report_op(const Scene& s, const json& op) {
    std::vector<NurbsCurve> profiles;
    std::string err;
    if (!parse_profiles(s, op, "loft_audit_report", profiles, err))
        return fail(err);
    int samples, nu, nv;
    double twist_tol;
    if (!parse_resolution(op, "loft_audit_report", samples, nu, nv, twist_tol,
                          err))
        return fail(err);
    const LoftAudit au = audit_loft(profiles, samples, nu, nv, twist_tol, true);
    json data = audit_json(au, samples, nu, nv, twist_tol);
    return ok(data,
              "loft_audit_report: " + std::to_string(profiles.size()) +
                  " profiles, max deviation " +
                  std::to_string(au.max_deviation) + ", max twist " +
                  std::to_string(au.max_abs_twist_deg) + " deg, verdict " +
                  (au.defects.empty() ? "pass" : "fail") + " (" +
                  std::to_string(au.defects.size()) + " defects)");
}

LoftResult loft_repair_pass_op(Scene& s, const json& op) {
    std::vector<NurbsCurve> profiles;
    std::string err;
    if (!parse_profiles(s, op, "loft_repair_pass", profiles, err))
        return fail(err);
    int samples, nu, nv;
    double twist_tol;
    if (!parse_resolution(op, "loft_repair_pass", samples, nu, nv, twist_tol,
                          err))
        return fail(err);
    const std::string name = str(op, "name", "LoftRepaired");
    if (name.empty()) return fail("loft_repair_pass: 'name' must not be empty");
    if (name_taken(s, name))
        return fail("loft_repair_pass: a surface, solid or node named '" + name +
                    "' already exists");
    const LoftAudit before =
        audit_loft(profiles, samples, nu, nv, twist_tol, true);
    if (!before.built)
        return fail("loft_repair_pass: " + before.build_error);
    if (before.axis_length <= 1e-9)
        return fail("loft_repair_pass: first and last profile centres "
                    "coincide; loft direction undefined, nothing to repair "
                    "against");

    std::vector<NurbsCurve> repaired;
    repaired.push_back(profiles[0]);
    json actions = json::array();
    actions.push_back({{"profile", profiles[0].name},
                       {"action", "reference"},
                       {"shift", 0},
                       {"reversed", false}});
    for (size_t i = 1; i < profiles.size(); ++i) {
        const NurbsCurve& orig = profiles[i];
        const ProfileInfo orig_info = measure_profile(orig, samples);
        const double geom_tol = 1e-4 + 1e-4 * orig_info.mean_radius;
        const int distinct = static_cast<int>(distinct_points(orig).size());
        double best_rms = 1e300;
        NurbsCurve best = orig;
        int best_shift = 0;
        bool best_reversed = false;
        double best_geom = 0;
        const double rms_before = control_rms(repaired.back(), orig);
        for (int rev = 0; rev <= 1; ++rev) {
            const int shifts = orig.closed ? distinct : 1;
            for (int shift = 0; shift < shifts; ++shift) {
                NurbsCurve cand =
                    transform_profile(orig, rev == 1, shift);
                if (!compatible_with(cand, profiles[0])) continue;
                const double geom =
                    geometry_deviation(cand, orig_info, samples);
                if (geom > geom_tol) continue;
                const double rms = control_rms(repaired.back(), cand);
                if (rms < best_rms - 1e-12) {
                    best_rms = rms;
                    best = cand;
                    best_shift = shift;
                    best_reversed = rev == 1;
                    best_geom = geom;
                }
            }
        }
        if (best_rms >= 1e299)
            return fail("loft_repair_pass: no geometry-preserving "
                        "correspondence transform for profile '" +
                        orig.name +
                        "' (shift/reversal would distort it or break loft "
                        "compatibility); scene untouched");
        repaired.push_back(best);
        actions.push_back(
            {{"profile", orig.name},
             {"action", (best_shift == 0 && !best_reversed)
                            ? "unchanged"
                            : "correspondence_repaired"},
             {"shift", best_shift},
             {"reversed", best_reversed},
             {"control_rms_before", rms_before},
             {"control_rms_after", best_rms},
             {"geometry_deviation", best_geom}});
    }

    const LoftAudit after =
        audit_loft(repaired, samples, nu, nv, twist_tol, true);
    if (!after.built) return fail("loft_repair_pass: " + after.build_error);
    // Build the solid in memory first: a refusal leaves the scene
    // untouched (the existing loft op stores the surface first).
    Solid solid;
    Mesh capped;
    bool have_solid = false;
    if (after.cappable) {
        std::string serr;
        if (!nurbs_surface_to_solid(
                after.surface, nu, nv, true,
                nurbs_curve_centroid(repaired.front()), true,
                nurbs_curve_centroid(repaired.back()), false, {}, false, {},
                solid, capped, serr))
            return fail("loft_repair_pass: repaired loft does not close: " +
                        serr + "; scene untouched");
        have_solid = true;
    }
    NurbsSurface surf = after.surface;
    surf.name = name;
    s.surfaces.push_back(surf);
    double volume = 0;
    int triangles = 0;
    if (have_solid) {
        solid.name = name;
        volume = solid_stats(solid).volume;
        s.solids.push_back(solid);
        triangles = static_cast<int>(capped.faces.size());
        add_mesh_node(s, capped, name);
    }
    json data = audit_json(after, samples, nu, nv, twist_tol);
    data["name"] = name;
    data["surface"] = name;
    data["solid"] = have_solid ? json(name) : json(nullptr);
    if (have_solid) {
        data["volume"] = volume;
        data["triangles"] = triangles;
    }
    data["actions"] = actions;
    data["before"] = {{"max_abs_twist_deg", before.max_abs_twist_deg},
                      {"max_profile_deviation", before.max_deviation},
                      {"self_intersection_pairs", before.self_hits.pairs},
                      {"nonmanifold_edges", before.nonmanifold_edges},
                      {"volume", before.solid_built ? json(before.volume)
                                                     : json(nullptr)},
                      {"defects", before.defects}};
    data["after"] = {{"max_abs_twist_deg", after.max_abs_twist_deg},
                     {"max_profile_deviation", after.max_deviation},
                     {"self_intersection_pairs", after.self_hits.pairs},
                     {"nonmanifold_edges", after.nonmanifold_edges},
                     {"defects", after.defects}};
    return ok(data, "loft_repair_pass '" + name + "': twist " +
                        std::to_string(before.max_abs_twist_deg) + " -> " +
                        std::to_string(after.max_abs_twist_deg) +
                        " deg, self-intersections " +
                        std::to_string(before.self_hits.pairs) + " -> " +
                        std::to_string(after.self_hits.pairs) +
                        (have_solid
                             ? ", solid volume " + std::to_string(volume)
                             : ", surface only: " + after.no_solid_reason));
}

// ---------------------------------------------------------------------------
// Tube sweep
// ---------------------------------------------------------------------------

LoftResult tube_sweep_solve_op(Scene& s, const json& op) {
    std::string curve_name = str(op, "curve");
    if (curve_name.empty()) curve_name = str(op, "path_curve");
    if (curve_name.empty()) curve_name = str(op, "target");
    const NurbsCurve* curve = curve_ptr(s, curve_name);
    if (!curve)
        return fail("tube_sweep_solve: no curve '" + curve_name + "'");
    const std::string name = str(op, "name", curve_name + "_tube");
    if (name.empty()) return fail("tube_sweep_solve: 'name' must not be empty");
    if (name_taken(s, name))
        return fail("tube_sweep_solve: a surface, solid or node named '" +
                    name + "' already exists");
    const double radius = num(op, "radius", 0.1);
    const double radius_end = num(op, "radius_end", radius);
    const int sides = static_cast<int>(num(op, "sides", 24));
    const int stations = static_cast<int>(num(op, "stations", 64));
    const bool allow_self = boolean(op, "allow_self_intersection", false);
    if (!(radius > 0) || !std::isfinite(radius))
        return fail("tube_sweep_solve: radius must be positive, got " +
                    std::to_string(radius));
    if (!(radius_end > 0) || !std::isfinite(radius_end))
        return fail("tube_sweep_solve: radius_end must be positive, got " +
                    std::to_string(radius_end));
    if (sides < 3 || sides > 128)
        return fail("tube_sweep_solve: sides must be 3..128, got " +
                    std::to_string(sides));
    if (stations < 2 || stations > 1024)
        return fail("tube_sweep_solve: stations must be 2..1024, got " +
                    std::to_string(stations));
    if (curve->closed && std::fabs(radius_end - radius) > 1e-12)
        return fail("tube_sweep_solve: closed path '" + curve_name +
                    "' cannot taper (radius_end != radius leaves a seam "
                    "step); use constant radius");

    // Dense samples for arc-length stations and curvature.
    const int dense_n = 8192;
    const double u0 = nurbs_curve_u_min(*curve);
    const double u1 = nurbs_curve_u_max(*curve);
    std::vector<D3> dense;
    std::vector<double> dense_u;
    std::vector<double> cum;
    dense.reserve(dense_n);
    for (int i = 0; i < dense_n; ++i) {
        const double u = u0 + (u1 - u0) * double(i) / double(dense_n - 1);
        dense.emplace_back(nurbs_curve_point(*curve, u));
        dense_u.push_back(u);
        cum.push_back(i == 0 ? 0.0
                             : cum.back() + len(dense.back() - dense[dense.size() - 2]));
    }
    const double length = curve_arc_length(*curve);
    if (!(length > 0))
        return fail("tube_sweep_solve: curve '" + curve_name +
                    "' has zero length");
    // Minimum radius of curvature from dense triples.
    double min_rc = 0;
    {
        // 512 samples, not the dense 8192: positions are float, and
        // circumcircle curvature of near-coincident triples is
        // rounding noise (a r=2 circle measured 1.64 at 8192).
        std::vector<D3> pts;
        for (int i = 0; i < 512; ++i) {
            const double u = u0 + (u1 - u0) * double(i) / 511.0;
            pts.emplace_back(nurbs_curve_point(*curve, u));
        }
        if (curve->closed && pts.size() > 2 && len(pts.front() - pts.back()) < 1e-9)
            pts.pop_back();
        const int n = static_cast<int>(pts.size());
        double max_k = 0;
        const int begin = curve->closed ? 0 : 1;
        const int end = curve->closed ? n : n - 1;
        for (int i = begin; i < end; ++i) {
            const D3 a = pts[static_cast<size_t>((i - 1 + n) % n)];
            const D3 b = pts[static_cast<size_t>(i)];
            const D3 c = pts[static_cast<size_t>((i + 1) % n)];
            const double lab = len(b - a), lbc = len(c - b), lac = len(c - a);
            if (lab < 1e-12 || lbc < 1e-12 || lac < 1e-12) continue;
            const double k = 2.0 * len(cross(b - a, c - b)) / (lab * lbc * lac);
            max_k = std::max(max_k, k);
        }
        min_rc = max_k > 0 ? 1.0 / max_k : 0.0;
    }
    const double max_radius = std::max(radius, radius_end);
    const bool self_risk = min_rc > 0 && max_radius >= min_rc;
    if (self_risk && !allow_self)
        return fail("tube_sweep_solve: radius " + std::to_string(max_radius) +
                    " >= min radius of curvature " + std::to_string(min_rc) +
                    " of '" + curve_name +
                    "'; the tube would self-intersect (pass "
                    "allow_self_intersection to build it anyway)");

    // Arc-length stations with parallel-transport frames.
    const int rings = stations;
    std::vector<D3> centers, tangents, normals;
    {
        size_t seg = 1;
        for (int i = 0; i < rings; ++i) {
            const double frac = curve->closed
                                    ? double(i) / double(rings)
                                    : double(i) / double(rings - 1);
            const double target = cum.back() * frac;
            while (seg + 1 < cum.size() && cum[seg] < target) seg++;
            const double span = cum[seg] - cum[seg - 1];
            const double t = span > 0 ? (target - cum[seg - 1]) / span : 0.0;
            centers.push_back(dense[seg - 1] + (dense[seg] - dense[seg - 1]) * t);
            const double u = dense_u[seg - 1] +
                             (dense_u[seg] - dense_u[seg - 1]) * t;
            D3 tan(nurbs_curve_tangent(*curve, u));
            if (len(tan) < 1e-9) tan = unit(dense[seg] - dense[seg - 1]);
            if (len(tan) < 1e-9)
                return fail("tube_sweep_solve: path '" + curve_name +
                            "' has a zero tangent at station " +
                            std::to_string(i) + " (cusp); frame undefined");
            tangents.push_back(unit(tan));
        }
    }
    auto transport = [](D3 n, D3 t_prev, D3 t_cur) {
        const D3 axis = cross(t_prev, t_cur);
        const double sin_a = len(axis);
        const double cos_a = std::max(-1.0, std::min(1.0, dot(t_prev, t_cur)));
        D3 out = n;
        if (sin_a > 1e-12) {
            const D3 ax = axis * (1.0 / sin_a);
            out = n * cos_a + cross(ax, n) * sin_a +
                  ax * (dot(ax, n) * (1.0 - cos_a));
        }
        return unit(out - t_cur * dot(out, t_cur));
    };
    {
        const D3 t0 = tangents[0];
        const D3 seed = std::fabs(t0.y) > 0.9 ? D3{1, 0, 0} : D3{0, 1, 0};
        normals.push_back(unit(seed - t0 * dot(seed, t0)));
        for (int i = 1; i < rings; ++i)
            normals.push_back(transport(normals.back(), tangents[size_t(i - 1)],
                                        tangents[size_t(i)]));
    }
    // Residual frame twist: actual normal vs parallel-transported
    // prediction, signed about the tangent. ~0 by construction;
    // measured, not assumed. Closure holonomy on closed paths is
    // the wrap-step residual.
    double twist_total = 0, twist_max = 0, normal_turn_total = 0;
    const int steps = curve->closed ? rings : rings - 1;
    double closure_twist = 0;
    for (int i = 0; i < steps; ++i) {
        const int j = (i + 1) % rings;
        const D3 predicted = transport(normals[size_t(i)], tangents[size_t(i)],
                                       tangents[size_t(j)]);
        const D3 actual = normals[size_t(j)];
        const double ang =
            std::atan2(dot(cross(predicted, actual), tangents[size_t(j)]),
                       dot(predicted, actual)) *
            180.0 / kPi;
        twist_total += ang;
        twist_max = std::max(twist_max, std::fabs(ang));
        if (curve->closed && j == 0) closure_twist = ang;
        const double turn = std::acos(std::max(
                                -1.0, std::min(1.0, dot(normals[size_t(i)], actual)))) *
                            180.0 / kPi;
        normal_turn_total += turn;
    }

    Mesh mesh;
    double radius_dev_max = 0, radius_measured_min = 1e300,
           radius_measured_max = 0;
    std::vector<double> ring_radius;
    for (int i = 0; i < rings; ++i) {
        const double frac = curve->closed ? double(i) / double(rings)
                                          : double(i) / double(rings - 1);
        const double r = radius + (radius_end - radius) * frac;
        ring_radius.push_back(r);
        const D3 binormal = unit(cross(tangents[size_t(i)], normals[size_t(i)]));
        double rmin = 1e300, rmax = 0;
        for (int j = 0; j < sides; ++j) {
            const double a = 2.0 * kPi * double(j) / double(sides);
            const D3 dir = normals[size_t(i)] * std::cos(a) +
                           binormal * std::sin(a);
            const D3 p = centers[size_t(i)] + dir * r;
            mesh.positions.push_back(p.to_vec3());
            const double measured = len(D3(mesh.positions.back()) - centers[size_t(i)]);
            rmin = std::min(rmin, measured);
            rmax = std::max(rmax, measured);
            radius_dev_max = std::max(radius_dev_max, std::fabs(measured - r));
        }
        radius_measured_min = std::min(radius_measured_min, rmin);
        radius_measured_max = std::max(radius_measured_max, rmax);
    }
    auto ring_vert = [&](int ring, int j) {
        return uint32_t(ring * sides + ((j % sides) + sides) % sides);
    };
    const int ring_pairs = curve->closed ? rings : rings - 1;
    for (int i = 0; i < ring_pairs; ++i) {
        const int i2 = (i + 1) % rings;
        for (int j = 0; j < sides; ++j) {
            const uint32_t a = ring_vert(i, j);
            const uint32_t b = ring_vert(i, j + 1);
            const uint32_t c = ring_vert(i2, j + 1);
            const uint32_t d = ring_vert(i2, j);
            mesh.faces.push_back(Face{{a, b, c}});
            mesh.faces.push_back(Face{{a, c, d}});
        }
    }
    if (!curve->closed) {
        const uint32_t cap0 = uint32_t(mesh.positions.size());
        mesh.positions.push_back(centers.front().to_vec3());
        const uint32_t cap1 = uint32_t(mesh.positions.size());
        mesh.positions.push_back(centers.back().to_vec3());
        for (int j = 0; j < sides; ++j) {
            mesh.faces.push_back(Face{{cap0, ring_vert(0, j + 1), ring_vert(0, j)}});
            mesh.faces.push_back(
                Face{{cap1, ring_vert(rings - 1, j), ring_vert(rings - 1, j + 1)}});
        }
    }
    mesh.smooth = true;
    mesh_sync_render(mesh);

    const double volume = std::fabs(mesh_signed_volume(mesh));
    const double area = mesh_area(mesh);
    // Analytic expectations (stated): exact for constant radius on
    // any path (Weyl tube formulas, caps added for open paths);
    // tapered curved paths use the straight-frustum formulas at
    // measured length as the stated approximation.
    const double r0 = radius, r1 = radius_end;
    const double analytic_volume =
        kPi * length * (r0 * r0 + r0 * r1 + r1 * r1) / 3.0;
    double analytic_area =
        kPi * (r0 + r1) * std::sqrt(length * length + (r1 - r0) * (r1 - r0));
    if (!curve->closed) analytic_area += kPi * (r0 * r0 + r1 * r1);
    const double poly_a0 = 0.5 * sides * r0 * r0 * std::sin(2.0 * kPi / sides);
    const double poly_a1 = 0.5 * sides * r1 * r1 * std::sin(2.0 * kPi / sides);
    const double polygon_volume =
        length / 3.0 * (poly_a0 + poly_a1 + std::sqrt(poly_a0 * poly_a1));

    Solid solid;
    std::string serr;
    if (!solid_from_closed_mesh(mesh, solid, serr))
        return fail("tube_sweep_solve: tube does not close: " + serr +
                    "; scene untouched");
    solid.name = name;
    const double solid_volume = solid_stats(solid).volume;
    s.solids.push_back(solid);
    const int triangles = static_cast<int>(mesh.faces.size());
    D3 lo, hi;
    mesh_bbox(mesh, lo, hi);
    add_mesh_node(s, mesh, name);

    json defects = json::array();
    if (self_risk)
        defects.push_back("self_intersection_risk: radius " +
                          std::to_string(max_radius) +
                          " >= min radius of curvature " +
                          std::to_string(min_rc) +
                          " (built under allow_self_intersection)");
    json data = {{"name", name},
                 {"curve", curve_name},
                 {"closed_path", curve->closed},
                 {"radius", radius},
                 {"radius_end", radius_end},
                 {"sides", sides},
                 {"stations", stations},
                 {"length", length},
                 {"measured_radius_min", radius_measured_min},
                 {"measured_radius_max", radius_measured_max},
                 {"radius_deviation_max", radius_dev_max},
                 {"frame_twist_total_deg", twist_total},
                 {"frame_twist_max_step_deg", twist_max},
                 {"closure_twist_deg",
                  curve->closed ? json(closure_twist) : json(nullptr)},
                 {"normal_turn_total_deg", normal_turn_total},
                 {"min_radius_of_curvature", min_rc},
                 {"radius_headroom", min_rc > 0 ? json(min_rc - max_radius)
                                                 : json(nullptr)},
                 {"volume", volume},
                 {"solid_volume", solid_volume},
                 {"analytic_volume", analytic_volume},
                 {"volume_ratio", analytic_volume > 0
                                      ? volume / analytic_volume
                                      : 0.0},
                 {"polygon_volume_expected", polygon_volume},
                 {"surface_area", area},
                 {"analytic_area", analytic_area},
                 {"area_ratio", analytic_area > 0 ? area / analytic_area : 0.0},
                 {"triangles", triangles},
                 {"bbox_min", j3(lo)},
                 {"bbox_max", j3(hi)},
                 {"defects", defects},
                 {"model",
                  "arc-length stations, parallel-transport frames; "
                  "measured radius/twist/volume/area from the built "
                  "mesh; analytic volume/area exact for constant "
                  "radius (Weyl), straight-frustum approximation "
                  "stated for tapered curved paths; polygon volume "
                  "is the straight polygonal-cross-section exact "
                  "value"}};
    return ok(data, "tube_sweep_solve '" + name + "': length " +
                        std::to_string(length) + ", volume " +
                        std::to_string(volume) + " vs analytic " +
                        std::to_string(analytic_volume) + " (ratio " +
                        std::to_string(data["volume_ratio"].get<double>()) +
                        "), frame twist " + std::to_string(twist_total) +
                        " deg");
}

}  // namespace kiln
