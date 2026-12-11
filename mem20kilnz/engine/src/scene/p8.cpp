#include "p8.hpp"

#include "nurbs.hpp"
#include "scene.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <fstream>
#include <map>
#include <utility>

namespace kiln {
namespace {

bool finite_f(float x) { return std::isfinite(x); }
bool finite_v(Vec3 v) { return finite_f(v.x) && finite_f(v.y) && finite_f(v.z); }

float comp(Vec3 v, int i) { return i == 0 ? v.x : (i == 1 ? v.y : v.z); }
}  // namespace

// ---------------------------------------------------------------------------
// Metaballs
// ---------------------------------------------------------------------------

bool metaball_validate(const MetaballSet& set, std::string& err) {
    if (set.name.empty()) {
        err = "metaball set needs a name";
        return false;
    }
    if (!finite_f(set.threshold) || set.threshold <= 0.0f) {
        err = "threshold must be positive and finite, got " +
              std::to_string(set.threshold);
        return false;
    }
    if (set.balls.empty()) {
        err = "metaball set '" + set.name + "' has no balls";
        return false;
    }
    for (size_t i = 0; i < set.balls.size(); ++i) {
        const Metaball& b = set.balls[i];
        if (!finite_v(b.center)) {
            err = "ball " + std::to_string(i) + " centre is not finite";
            return false;
        }
        if (!finite_f(b.radius) || b.radius <= 0.0f) {
            err = "ball " + std::to_string(i) + " radius must be positive, got " +
                  std::to_string(b.radius);
            return false;
        }
        if (!finite_f(b.strength) || b.strength == 0.0f) {
            err = "ball " + std::to_string(i) +
                  " strength must be finite and non-zero";
            return false;
        }
    }
    return true;
}

double metaball_field(const MetaballSet& set, Vec3 p) {
    double sum = 0.0;
    for (const Metaball& b : set.balls) {
        const double dx = double(p.x) - b.center.x;
        const double dy = double(p.y) - b.center.y;
        const double dz = double(p.z) - b.center.z;
        const double r = b.radius;
        const double q = (dx * dx + dy * dy + dz * dz) / (r * r);
        if (q >= 1.0) continue;
        const double w = 1.0 - q;
        sum += double(b.strength) * w * w;
    }
    return sum;
}

Vec3 metaball_gradient(const MetaballSet& set, Vec3 p) {
    double gx = 0.0, gy = 0.0, gz = 0.0;
    for (const Metaball& b : set.balls) {
        const double dx = double(p.x) - b.center.x;
        const double dy = double(p.y) - b.center.y;
        const double dz = double(p.z) - b.center.z;
        const double r = b.radius;
        const double q = (dx * dx + dy * dy + dz * dz) / (r * r);
        if (q >= 1.0) continue;
        // d/dp [s (1-q)^2] = s * 2 (1-q) * (-2 (p-c) / r^2)
        const double k = -4.0 * double(b.strength) * (1.0 - q) / (r * r);
        gx += k * dx;
        gy += k * dy;
        gz += k * dz;
    }
    return {float(gx), float(gy), float(gz)};
}

bool metaball_bounds(const MetaballSet& set, Vec3& lo, Vec3& hi) {
    bool any = false;
    for (const Metaball& b : set.balls) {
        if (b.strength <= 0.0f) continue;
        const Vec3 blo{b.center.x - b.radius, b.center.y - b.radius,
                       b.center.z - b.radius};
        const Vec3 bhi{b.center.x + b.radius, b.center.y + b.radius,
                       b.center.z + b.radius};
        if (!any) {
            lo = blo;
            hi = bhi;
            any = true;
        } else {
            lo.x = std::min(lo.x, blo.x);
            lo.y = std::min(lo.y, blo.y);
            lo.z = std::min(lo.z, blo.z);
            hi.x = std::max(hi.x, bhi.x);
            hi.y = std::max(hi.y, bhi.y);
            hi.z = std::max(hi.z, bhi.z);
        }
    }
    return any;
}

bool metaball_polygonize(const MetaballSet& set, int resolution, Mesh& out,
                         bool& clipped, std::string& err) {
    clipped = false;
    Vec3 lo, hi;
    if (!metaball_bounds(set, lo, hi)) {
        err = "metaball set '" + set.name +
              "' has no positive ball, so it has no isosurface";
        return false;
    }
    resolution = std::clamp(resolution, 8, 192);
    const Vec3 ext = hi - lo;
    const float longest = std::max({ext.x, ext.y, ext.z});
    if (!(longest > 0.0f)) {
        err = "metaball bounds are degenerate";
        return false;
    }
    // One cell of padding on every side so the surface never sits
    // on the grid boundary unless a negative ball pushes it there.
    const float cell = longest / float(resolution);
    lo = lo - Vec3{cell, cell, cell};
    hi = hi + Vec3{cell, cell, cell};
    const Vec3 span = hi - lo;
    int n[3];
    for (int a = 0; a < 3; ++a)
        n[a] = std::max(3, int(std::ceil(comp(span, a) / cell)) + 1);
    const float h[3] = {span.x / float(n[0] - 1), span.y / float(n[1] - 1),
                        span.z / float(n[2] - 1)};

    // Sample the scalar field on the grid corners.
    const size_t total = size_t(n[0]) * n[1] * n[2];
    std::vector<float> field(total);
    auto idx = [&](int i, int j, int k) {
        return (size_t(k) * n[1] + j) * n[0] + i;
    };
    auto corner = [&](int i, int j, int k) {
        return Vec3{lo.x + h[0] * i, lo.y + h[1] * j, lo.z + h[2] * k};
    };
    double fmax = -1e300;
    for (int k = 0; k < n[2]; ++k)
        for (int j = 0; j < n[1]; ++j)
            for (int i = 0; i < n[0]; ++i) {
                const double f = metaball_field(set, corner(i, j, k));
                field[idx(i, j, k)] = float(f);
                fmax = std::max(fmax, f);
            }
    if (fmax < set.threshold) {
        err = "metaball field peaks at " + std::to_string(fmax) +
              ", below the threshold " + std::to_string(set.threshold) +
              ": no isosurface exists";
        return false;
    }
    auto inside = [&](int i, int j, int k) {
        return field[idx(i, j, k)] >= set.threshold;
    };

    // One vertex per sign-changing cell, at the mean of the
    // interpolated edge crossings (the scalar field locates the
    // crossing along each edge, unlike the binary voxel nets).
    const int cx = n[0] - 1, cy = n[1] - 1, cz = n[2] - 1;
    auto cidx = [&](int i, int j, int k) {
        return (size_t(k) * cy + j) * cx + i;
    };
    static const int kEdge[12][2] = {{0, 1}, {2, 3}, {4, 5}, {6, 7},
                                     {0, 2}, {1, 3}, {4, 6}, {5, 7},
                                     {0, 4}, {1, 5}, {2, 6}, {3, 7}};
    std::vector<int> cell_vertex(size_t(cx) * cy * cz, -1);
    std::vector<Vec3> positions;
    for (int k = 0; k < cz; ++k)
        for (int j = 0; j < cy; ++j)
            for (int i = 0; i < cx; ++i) {
                bool s[8];
                float fv[8];
                int mask = 0;
                for (int c = 0; c < 8; ++c) {
                    const int ii = i + ((c >> 0) & 1);
                    const int jj = j + ((c >> 1) & 1);
                    const int kk = k + ((c >> 2) & 1);
                    s[c] = inside(ii, jj, kk);
                    fv[c] = field[idx(ii, jj, kk)];
                    if (s[c]) mask |= 1 << c;
                }
                if (mask == 0 || mask == 255) continue;
                if (i == 0 || j == 0 || k == 0 || i == cx - 1 || j == cy - 1 ||
                    k == cz - 1)
                    clipped = true;
                Vec3 sum{0, 0, 0};
                int cnt = 0;
                for (const auto& e : kEdge) {
                    if (s[e[0]] == s[e[1]]) continue;
                    const Vec3 a = corner(i + ((e[0] >> 0) & 1),
                                          j + ((e[0] >> 1) & 1),
                                          k + ((e[0] >> 2) & 1));
                    const Vec3 b = corner(i + ((e[1] >> 0) & 1),
                                          j + ((e[1] >> 1) & 1),
                                          k + ((e[1] >> 2) & 1));
                    const float fa = fv[e[0]], fb = fv[e[1]];
                    const float t = (fb != fa)
                                        ? (set.threshold - fa) / (fb - fa)
                                        : 0.5f;
                    sum += a + (b - a) * std::clamp(t, 0.0f, 1.0f);
                    ++cnt;
                }
                if (cnt == 0) continue;
                cell_vertex[cidx(i, j, k)] = int(positions.size());
                positions.push_back(sum / float(cnt));
            }
    if (positions.empty()) {
        err = "metaball polygonization found no surface cells";
        return false;
    }

    // Quads between the four cells around each sign-changing grid
    // edge. Winding is decided against the field gradient at the
    // edge midpoint: the outward normal points down-gradient
    // (field decreases outward), so a quad whose normal agrees
    // with -gradient is kept, the other flipped. Measuring beats
    // hand-reasoning the cyclic order per axis (the voxel nets
    // learned that the hard way: one axis wound backwards leaves
    // the mesh watertight but cancels the signed volume).
    std::vector<Face> faces;
    auto quad = [&](const int cell[4], Vec3 edge_mid) {
        Vec3 v[4];
        for (int t = 0; t < 4; ++t) {
            if (cell[t] < 0) return;
            v[t] = positions[size_t(cell[t])];
        }
        const Vec3 nrm = cross(v[1] - v[0], v[3] - v[0]);
        const Vec3 outward = metaball_gradient(set, edge_mid) * -1.0f;
        const bool flip = dot(nrm, outward) < 0.0f;
        const uint32_t a = uint32_t(cell[0]), b = uint32_t(cell[1]);
        const uint32_t c = uint32_t(cell[2]), d = uint32_t(cell[3]);
        if (a == b || b == c || c == d || d == a) return;
        if (flip) {
            faces.push_back(Face{{a, c, b}});
            faces.push_back(Face{{a, d, c}});
        } else {
            faces.push_back(Face{{a, b, c}});
            faces.push_back(Face{{a, c, d}});
        }
    };
    for (int k = 1; k < cz; ++k)
        for (int j = 1; j < cy; ++j)
            for (int i = 0; i < cx; ++i) {
                if (inside(i, j, k) == inside(i + 1, j, k)) continue;
                const int c[4] = {cell_vertex[cidx(i, j, k)],
                                  cell_vertex[cidx(i, j - 1, k)],
                                  cell_vertex[cidx(i, j - 1, k - 1)],
                                  cell_vertex[cidx(i, j, k - 1)]};
                quad(c, (corner(i, j, k) + corner(i + 1, j, k)) * 0.5f);
            }
    for (int k = 1; k < cz; ++k)
        for (int j = 0; j < cy; ++j)
            for (int i = 1; i < cx; ++i) {
                if (inside(i, j, k) == inside(i, j + 1, k)) continue;
                const int c[4] = {cell_vertex[cidx(i, j, k)],
                                  cell_vertex[cidx(i, j, k - 1)],
                                  cell_vertex[cidx(i - 1, j, k - 1)],
                                  cell_vertex[cidx(i - 1, j, k)]};
                quad(c, (corner(i, j, k) + corner(i, j + 1, k)) * 0.5f);
            }
    for (int k = 0; k < cz; ++k)
        for (int j = 1; j < cy; ++j)
            for (int i = 1; i < cx; ++i) {
                if (inside(i, j, k) == inside(i, j, k + 1)) continue;
                const int c[4] = {cell_vertex[cidx(i, j, k)],
                                  cell_vertex[cidx(i - 1, j, k)],
                                  cell_vertex[cidx(i - 1, j - 1, k)],
                                  cell_vertex[cidx(i, j - 1, k)]};
                quad(c, (corner(i, j, k) + corner(i, j, k + 1)) * 0.5f);
            }
    if (faces.size() < 4) {
        err = "metaball polygonization produced too few faces";
        return false;
    }
    out = Mesh{};
    out.positions = std::move(positions);
    out.faces = std::move(faces);
    out.smooth = true;
    mesh_sync_render(out);
    return true;
}

// ---------------------------------------------------------------------------
// Clouds (bounded heterogeneous volumes)
// ---------------------------------------------------------------------------

namespace {

/// Deterministic integer hash of a lattice point and seed, in
/// [0, 1). Splitmix-style finalizer over the combined coordinates:
/// the same lattice point always hashes the same, on any host, so
/// a cloud replays byte-identically.
float lattice_hash(int x, int y, int z, int seed) {
    uint64_t h = uint64_t(uint32_t(x)) * 0x9E3779B97F4A7C15ull;
    h ^= uint64_t(uint32_t(y)) * 0xC2B2AE3D27D4EB4Full;
    h ^= uint64_t(uint32_t(z)) * 0x165667B19E3779F9ull;
    h ^= uint64_t(uint32_t(seed)) * 0x85EBCA77C2B2AE63ull;
    h ^= h >> 29;
    h *= 0xBF58476D1CE4E5B9ull;
    h ^= h >> 32;
    return float(h >> 40) * (1.0f / 16777216.0f);
}

float smooth01(float t) {
    t = std::clamp(t, 0.0f, 1.0f);
    return t * t * (3.0f - 2.0f * t);
}

/// Trilinear value noise with smoothstep interpolation, in [0, 1).
float value_noise_3d(Vec3 p, int seed) {
    const int ix = int(std::floor(p.x));
    const int iy = int(std::floor(p.y));
    const int iz = int(std::floor(p.z));
    const float fx = smooth01(p.x - ix);
    const float fy = smooth01(p.y - iy);
    const float fz = smooth01(p.z - iz);
    float v[8];
    for (int c = 0; c < 8; ++c)
        v[c] = lattice_hash(ix + ((c >> 0) & 1), iy + ((c >> 1) & 1),
                            iz + ((c >> 2) & 1), seed);
    const float x00 = v[0] + (v[1] - v[0]) * fx;
    const float x10 = v[2] + (v[3] - v[2]) * fx;
    const float x01 = v[4] + (v[5] - v[4]) * fx;
    const float x11 = v[6] + (v[7] - v[6]) * fx;
    const float y0 = x00 + (x10 - x00) * fy;
    const float y1 = x01 + (x11 - x01) * fy;
    return y0 + (y1 - y0) * fz;
}

/// fBm value noise in [0, 1): octaves at doubling frequency,
/// halving amplitude, normalized by the amplitude sum.
float fbm_3d(Vec3 p, int octaves, int seed) {
    float sum = 0.0f, amp = 0.5f, norm = 0.0f;
    Vec3 q = p;
    for (int o = 0; o < octaves; ++o) {
        sum += amp * value_noise_3d(q, seed + o * 977);
        norm += amp;
        amp *= 0.5f;
        q = q * 2.03f;
    }
    return norm > 0.0f ? sum / norm : 0.0f;
}

}  // namespace

bool cloud_validate(const CloudVolume& c, std::string& err) {
    if (c.name.empty()) {
        err = "cloud needs a name";
        return false;
    }
    if (!finite_v(c.center) || !finite_v(c.size)) {
        err = "cloud '" + c.name + "' centre/size is not finite";
        return false;
    }
    if (c.size.x <= 0.0f || c.size.y <= 0.0f || c.size.z <= 0.0f) {
        err = "cloud '" + c.name + "' size must be positive on every axis";
        return false;
    }
    if (!finite_f(c.density) || c.density < 0.0f) {
        err = "cloud density must be non-negative and finite";
        return false;
    }
    for (int a = 0; a < 3; ++a) {
        const float v = comp(c.albedo, a);
        if (!finite_f(v) || v < 0.0f || v > 1.0f) {
            err = "cloud albedo components must be in [0, 1]";
            return false;
        }
    }
    if (!finite_f(c.g) || c.g <= -1.0f || c.g >= 1.0f) {
        err = "cloud g must be in (-1, 1)";
        return false;
    }
    if (!finite_f(c.noise) || c.noise < 0.0f || c.noise > 1.0f) {
        err = "cloud noise amount must be in [0, 1]";
        return false;
    }
    if (!finite_f(c.coverage) || c.coverage < 0.0f || c.coverage >= 1.0f) {
        err = "cloud coverage must be in [0, 1)";
        return false;
    }
    if (!finite_f(c.frequency) || c.frequency <= 0.0f) {
        err = "cloud frequency must be positive";
        return false;
    }
    if (c.octaves < 1 || c.octaves > 8) {
        err = "cloud octaves must be 1..8";
        return false;
    }
    if (!finite_f(c.falloff) || c.falloff < 0.0f || c.falloff > 1.0f) {
        err = "cloud falloff must be in [0, 1]";
        return false;
    }
    return true;
}

float cloud_density(const CloudVolume& c, Vec3 p) {
    const Vec3 half = c.size * 0.5f;
    const Vec3 local = p - c.center;
    float shape = 1.0f;
    for (int a = 0; a < 3; ++a) {
        const float d = std::fabs(comp(local, a));
        const float he = comp(half, a);
        if (d > he) return 0.0f;
        if (c.falloff > 0.0f) {
            // Fade over the outer `falloff` fraction of the
            // half-extent: 1 in the core, 0 at the face.
            const float edge = 1.0f - d / he;  // 1 centre, 0 face
            shape *= smooth01(edge / c.falloff);
        }
    }
    if (c.noise > 0.0f) {
        const Vec3 q = (p - c.center) * c.frequency +
                       Vec3{float(c.seed % 97), float((c.seed / 97) % 89),
                            float((c.seed / 8641) % 83)};
        float n = fbm_3d(q, c.octaves, c.seed);
        // Coverage remap: only the part of the noise range above
        // the coverage floor survives, renormalized to [0, 1].
        n = std::clamp((n - c.coverage) / (1.0f - c.coverage), 0.0f, 1.0f);
        shape *= (1.0f - c.noise) + c.noise * n;
    }
    return c.density * shape;
}

bool cloud_ray_interval(const CloudVolume& c, Vec3 o, Vec3 d, float tmax,
                        float& t0, float& t1) {
    t0 = 0.0f;
    t1 = tmax;
    const Vec3 half = c.size * 0.5f;
    for (int a = 0; a < 3; ++a) {
        const float lo = comp(c.center, a) - comp(half, a);
        const float hi = comp(c.center, a) + comp(half, a);
        const float oa = comp(o, a), da = comp(d, a);
        if (std::fabs(da) < 1e-12f) {
            if (oa < lo || oa > hi) return false;
            continue;
        }
        float ta = (lo - oa) / da;
        float tb = (hi - oa) / da;
        if (ta > tb) std::swap(ta, tb);
        t0 = std::max(t0, ta);
        t1 = std::min(t1, tb);
        if (t1 <= t0) return false;
    }
    return t1 > t0;
}

float cloud_optical_depth(const CloudVolume& c, Vec3 o, Vec3 d, float tmax,
                          int steps) {
    float t0, t1;
    if (!cloud_ray_interval(c, o, d, tmax, t0, t1)) return 0.0f;
    steps = std::clamp(steps, 1, 4096);
    const float dt = (t1 - t0) / float(steps);
    double tau = 0.0;
    for (int i = 0; i < steps; ++i) {
        const float t = t0 + (float(i) + 0.5f) * dt;
        tau += double(cloud_density(c, o + d * t)) * dt;
    }
    return float(tau);
}

double cloud_mean_density(const CloudVolume& c, int grid) {
    grid = std::clamp(grid, 2, 128);
    const Vec3 half = c.size * 0.5f;
    double sum = 0.0;
    for (int k = 0; k < grid; ++k)
        for (int j = 0; j < grid; ++j)
            for (int i = 0; i < grid; ++i) {
                const Vec3 p{c.center.x - half.x +
                                 c.size.x * (float(i) + 0.5f) / grid,
                             c.center.y - half.y +
                                 c.size.y * (float(j) + 0.5f) / grid,
                             c.center.z - half.z +
                                 c.size.z * (float(k) + 0.5f) / grid};
                sum += cloud_density(c, p);
            }
    return sum / (double(grid) * grid * grid);
}

// ---------------------------------------------------------------------------
// Text: cleanroom TrueType reader + extruded glyph mesh
// ---------------------------------------------------------------------------

namespace {

struct TtfReader {
    std::vector<uint8_t> data;
    std::map<std::string, std::pair<size_t, size_t>> tables;  // tag -> off,len
    int units_per_em = 0;
    int num_glyphs = 0;
    int num_h_metrics = 0;
    int index_to_loc_format = 0;
    int ascender = 0, descender = 0, line_gap = 0;

    bool ok_range(size_t off, size_t len) const {
        return off <= data.size() && len <= data.size() - off;
    }
    uint16_t u16(size_t off) const {
        return uint16_t((data[off] << 8) | data[off + 1]);
    }
    int16_t i16(size_t off) const { return int16_t(u16(off)); }
    uint32_t u32(size_t off) const {
        return (uint32_t(data[off]) << 24) | (uint32_t(data[off + 1]) << 16) |
               (uint32_t(data[off + 2]) << 8) | uint32_t(data[off + 3]);
    }
    bool table(const char* tag, size_t& off, size_t& len) const {
        auto it = tables.find(tag);
        if (it == tables.end()) return false;
        off = it->second.first;
        len = it->second.second;
        return ok_range(off, len);
    }
};

bool ttf_load(const std::string& path, TtfReader& r, std::string& err) {
    std::ifstream in(path, std::ios::binary);
    if (!in) {
        err = "cannot open font file '" + path + "'";
        return false;
    }
    r.data.assign(std::istreambuf_iterator<char>(in),
                  std::istreambuf_iterator<char>());
    if (r.data.size() < 12) {
        err = "font file '" + path + "' is too small to be TrueType";
        return false;
    }
    const uint32_t sfnt = r.u32(0);
    if (sfnt == 0x4F54544Fu) {  // 'OTTO' — CFF outlines, not glyf
        err = "font '" + path +
              "' is CFF/OpenType (OTTO); only TrueType glyf outlines "
              "are supported";
        return false;
    }
    if (sfnt != 0x00010000u && sfnt != 0x74727565u) {  // 1.0 or 'true'
        err = "font '" + path + "' is not a TrueType font (bad sfnt tag)";
        return false;
    }
    const int num_tables = r.u16(4);
    if (!r.ok_range(12, size_t(num_tables) * 16)) {
        err = "font '" + path + "' table directory is truncated";
        return false;
    }
    for (int i = 0; i < num_tables; ++i) {
        const size_t rec = 12 + size_t(i) * 16;
        std::string tag(reinterpret_cast<const char*>(&r.data[rec]), 4);
        r.tables[tag] = {r.u32(rec + 8), r.u32(rec + 12)};
    }
    size_t off, len;
    if (!r.table("head", off, len) || len < 54) {
        err = "font '" + path + "' has no usable head table";
        return false;
    }
    r.units_per_em = r.u16(off + 18);
    r.index_to_loc_format = r.i16(off + 50);
    if (r.units_per_em <= 0) {
        err = "font '" + path + "' unitsPerEm is not positive";
        return false;
    }
    if (!r.table("maxp", off, len) || len < 6) {
        err = "font '" + path + "' has no usable maxp table";
        return false;
    }
    r.num_glyphs = r.u16(off + 4);
    if (!r.table("hhea", off, len) || len < 36) {
        err = "font '" + path + "' has no usable hhea table";
        return false;
    }
    r.ascender = r.i16(off + 4);
    r.descender = r.i16(off + 6);
    r.line_gap = r.i16(off + 8);
    r.num_h_metrics = r.u16(off + 34);
    if (!r.table("glyf", off, len) || !r.table("loca", off, len) ||
        !r.table("cmap", off, len) || !r.table("hmtx", off, len)) {
        err = "font '" + path + "' lacks glyf/loca/cmap/hmtx tables";
        return false;
    }
    return true;
}

/// Codepoint -> glyph id via cmap format 12 (preferred) or 4.
/// Returns 0 (.notdef) when the font has no mapping.
int ttf_glyph_id(const TtfReader& r, uint32_t cp) {
    size_t off, len;
    if (!r.table("cmap", off, len) || len < 4) return 0;
    const int num = r.u16(off + 2);
    size_t best12 = 0, best4 = 0;
    bool have12 = false, have4 = false;
    for (int i = 0; i < num; ++i) {
        const size_t rec = off + 4 + size_t(i) * 8;
        if (!r.ok_range(rec, 8)) break;
        const uint32_t sub = r.u32(rec + 4);
        if (!r.ok_range(off + sub, 2)) continue;
        const int format = r.u16(off + sub);
        if (format == 12 && !have12) {
            best12 = off + sub;
            have12 = true;
        } else if (format == 4 && !have4) {
            best4 = off + sub;
            have4 = true;
        }
    }
    if (have12) {
        if (!r.ok_range(best12, 16)) return 0;
        const uint32_t groups = r.u32(best12 + 12);
        uint32_t lo = 0, hi = groups;
        while (lo < hi) {
            const uint32_t mid = (lo + hi) / 2;
            const size_t g = best12 + 16 + size_t(mid) * 12;
            if (!r.ok_range(g, 12)) return 0;
            const uint32_t start = r.u32(g), end = r.u32(g + 4);
            if (cp < start) hi = mid;
            else if (cp > end) lo = mid + 1;
            else return int(r.u32(g + 8) + (cp - start));
        }
        return 0;
    }
    if (have4 && cp <= 0xFFFF) {
        if (!r.ok_range(best4, 14)) return 0;
        const int seg_count = r.u16(best4 + 6) / 2;
        const size_t end_codes = best4 + 14;
        const size_t start_codes = end_codes + 2 * seg_count + 2;
        const size_t id_deltas = start_codes + 2 * seg_count;
        const size_t id_offsets = id_deltas + 2 * seg_count;
        for (int s = 0; s < seg_count; ++s) {
            if (!r.ok_range(end_codes + 2 * s, 2)) return 0;
            if (cp > r.u16(end_codes + 2 * s)) continue;
            if (!r.ok_range(start_codes + 2 * s, 2)) return 0;
            const uint32_t start = r.u16(start_codes + 2 * s);
            if (cp < start) return 0;
            const int16_t delta = r.i16(id_deltas + 2 * s);
            const uint16_t range_off = r.u16(id_offsets + 2 * s);
            if (range_off == 0) return int((cp + delta) & 0xFFFF);
            const size_t glyph_at =
                id_offsets + 2 * s + range_off + 2 * (cp - start);
            if (!r.ok_range(glyph_at, 2)) return 0;
            const uint16_t gid = r.u16(glyph_at);
            return gid == 0 ? 0 : int((gid + delta) & 0xFFFF);
        }
    }
    return 0;
}

int ttf_advance(const TtfReader& r, int gid) {
    size_t off, len;
    if (!r.table("hmtx", off, len)) return 0;
    const int idx = std::min(gid, r.num_h_metrics - 1);
    if (idx < 0 || !r.ok_range(off + size_t(idx) * 4, 2)) return 0;
    return r.u16(off + size_t(idx) * 4);
}

/// Kerning adjustment in font units from the kern table (format 0),
/// 0 when the font has no kern table or no pair. GPOS kerning is
/// not read; that limit is documented, not hidden.
int ttf_kern(const TtfReader& r, int left, int right) {
    size_t off, len;
    if (!r.table("kern", off, len) || len < 4) return 0;
    const int subtables = r.u16(off + 2);
    size_t at = off + 4;
    for (int s = 0; s < subtables; ++s) {
        if (!r.ok_range(at, 6)) return 0;
        const int sub_len = r.u16(at + 2);
        const int coverage = r.u16(at + 4);
        if ((coverage & 0xFF00) == 0 && (coverage & 1)) {  // format 0, horizontal
            if (!r.ok_range(at + 6, 8)) return 0;
            const int pairs = r.u16(at + 6);
            const uint32_t key = (uint32_t(left) << 16) | uint32_t(right);
            int lo = 0, hi = pairs;
            while (lo < hi) {
                const int mid = (lo + hi) / 2;
                const size_t rec = at + 14 + size_t(mid) * 6;
                if (!r.ok_range(rec, 6)) return 0;
                const uint32_t k = (uint32_t(r.u16(rec)) << 16) | r.u16(rec + 2);
                if (key < k) hi = mid;
                else if (key > k) lo = mid + 1;
                else return r.i16(rec + 4);
            }
            return 0;
        }
        at += size_t(sub_len);
    }
    return 0;
}

struct OutlinePoint {
    double x, y;
    bool on_curve;
};
using Contour = std::vector<OutlinePoint>;

/// Raw glyph outline (contours of on/off-curve points, font
/// units), resolving composite glyphs. Empty contours = a glyph
/// with no outline (space). False with the reason on a malformed
/// glyph or a composite form this reader does not implement.
bool ttf_glyph_outline(const TtfReader& r, int gid, std::vector<Contour>& out,
                       std::string& err, int depth = 0) {
    out.clear();
    if (gid < 0 || gid >= r.num_glyphs) {
        err = "glyph id " + std::to_string(gid) + " out of range";
        return false;
    }
    if (depth > 4) {
        err = "composite glyph nesting too deep at glyph " +
              std::to_string(gid);
        return false;
    }
    size_t loca_off, loca_len, glyf_off, glyf_len;
    if (!r.table("loca", loca_off, loca_len) ||
        !r.table("glyf", glyf_off, glyf_len)) {
        err = "font lacks loca/glyf";
        return false;
    }
    uint32_t g0, g1;
    if (r.index_to_loc_format == 0) {
        if (!r.ok_range(loca_off + size_t(gid) * 2, 4)) {
            err = "loca table truncated";
            return false;
        }
        g0 = uint32_t(r.u16(loca_off + size_t(gid) * 2)) * 2;
        g1 = uint32_t(r.u16(loca_off + size_t(gid + 1) * 2)) * 2;
    } else {
        if (!r.ok_range(loca_off + size_t(gid) * 4, 8)) {
            err = "loca table truncated";
            return false;
        }
        g0 = r.u32(loca_off + size_t(gid) * 4);
        g1 = r.u32(loca_off + size_t(gid + 1) * 4);
    }
    if (g0 == g1) return true;  // no outline (space and friends)
    const size_t base = glyf_off + g0;
    const size_t glen = g1 - g0;
    if (glen < 10 || !r.ok_range(base, glen)) {
        err = "glyph " + std::to_string(gid) + " data truncated";
        return false;
    }
    const int contours = r.i16(base);
    if (contours >= 0) {
        // Simple glyph.
        const size_t ends_at = base + 10;
        if (!r.ok_range(ends_at, size_t(contours) * 2 + 2)) {
            err = "glyph " + std::to_string(gid) + " contour table truncated";
            return false;
        }
        std::vector<int> ends;
        for (int i = 0; i < contours; ++i)
            ends.push_back(r.u16(ends_at + size_t(i) * 2));
        const int total_pts = contours > 0 ? ends.back() + 1 : 0;
        size_t at = ends_at + size_t(contours) * 2;
        const int instr_len = r.u16(at);
        at += 2 + size_t(instr_len);
        std::vector<uint8_t> flags;
        while (int(flags.size()) < total_pts) {
            if (!r.ok_range(at, 1)) {
                err = "glyph " + std::to_string(gid) + " flags truncated";
                return false;
            }
            const uint8_t f = r.data[at++];
            flags.push_back(f);
            if (f & 0x08) {  // repeat
                if (!r.ok_range(at, 1)) {
                    err = "glyph " + std::to_string(gid) + " flags truncated";
                    return false;
                }
                const int repeat = r.data[at++];
                for (int i = 0; i < repeat; ++i) flags.push_back(f);
            }
        }
        flags.resize(size_t(total_pts));
        std::vector<int> xs(total_pts), ys(total_pts);
        int x = 0;
        for (int i = 0; i < total_pts; ++i) {
            const uint8_t f = flags[size_t(i)];
            if (f & 0x02) {  // x-short
                if (!r.ok_range(at, 1)) {
                    err = "glyph coordinates truncated";
                    return false;
                }
                const int d = r.data[at++];
                x += (f & 0x10) ? d : -d;
            } else if (!(f & 0x10)) {
                if (!r.ok_range(at, 2)) {
                    err = "glyph coordinates truncated";
                    return false;
                }
                x += r.i16(at);
                at += 2;
            }
            xs[size_t(i)] = x;
        }
        int y = 0;
        for (int i = 0; i < total_pts; ++i) {
            const uint8_t f = flags[size_t(i)];
            if (f & 0x04) {  // y-short
                if (!r.ok_range(at, 1)) {
                    err = "glyph coordinates truncated";
                    return false;
                }
                const int d = r.data[at++];
                y += (f & 0x20) ? d : -d;
            } else if (!(f & 0x20)) {
                if (!r.ok_range(at, 2)) {
                    err = "glyph coordinates truncated";
                    return false;
                }
                y += r.i16(at);
                at += 2;
            }
            ys[size_t(i)] = y;
        }
        int start = 0;
        for (int c = 0; c < contours; ++c) {
            Contour contour;
            for (int i = start; i <= ends[size_t(c)]; ++i)
                contour.push_back({double(xs[size_t(i)]),
                                   double(ys[size_t(i)]),
                                   (flags[size_t(i)] & 0x01) != 0});
            out.push_back(std::move(contour));
            start = ends[size_t(c)] + 1;
        }
        return true;
    }
    // Composite glyph: components with xy offsets (and optional
    // scale). Point-matching components are refused by name.
    size_t at = base + 10;
    bool more = true;
    while (more) {
        if (!r.ok_range(at, 4)) {
            err = "composite glyph " + std::to_string(gid) + " truncated";
            return false;
        }
        const int comp_flags = r.u16(at);
        const int comp_gid = r.u16(at + 2);
        at += 4;
        double dx = 0, dy = 0;
        if (comp_flags & 0x0001) {  // args are words
            if (!r.ok_range(at, 4)) {
                err = "composite glyph truncated";
                return false;
            }
            if (comp_flags & 0x0002) {
                dx = r.i16(at);
                dy = r.i16(at + 2);
            }
            at += 4;
        } else {
            if (!r.ok_range(at, 2)) {
                err = "composite glyph truncated";
                return false;
            }
            if (comp_flags & 0x0002) {
                dx = int8_t(r.data[at]);
                dy = int8_t(r.data[at + 1]);
            }
            at += 2;
        }
        if (!(comp_flags & 0x0002)) {
            err = "composite glyph " + std::to_string(gid) +
                  " uses point-matching components, which this reader "
                  "does not implement";
            return false;
        }
        double sx = 1.0, sy = 1.0, s01 = 0.0, s10 = 0.0;
        auto f2dot14 = [&](size_t o) { return r.i16(o) / 16384.0; };
        if (comp_flags & 0x0008) {  // WE_HAVE_A_SCALE
            if (!r.ok_range(at, 2)) {
                err = "composite glyph truncated";
                return false;
            }
            sx = sy = f2dot14(at);
            at += 2;
        } else if (comp_flags & 0x0040) {  // X_AND_Y_SCALE
            if (!r.ok_range(at, 4)) {
                err = "composite glyph truncated";
                return false;
            }
            sx = f2dot14(at);
            sy = f2dot14(at + 2);
            at += 4;
        } else if (comp_flags & 0x0080) {  // TWO_BY_TWO
            if (!r.ok_range(at, 8)) {
                err = "composite glyph truncated";
                return false;
            }
            sx = f2dot14(at);
            s01 = f2dot14(at + 2);
            s10 = f2dot14(at + 4);
            sy = f2dot14(at + 6);
            at += 8;
        }
        std::vector<Contour> sub;
        if (!ttf_glyph_outline(r, comp_gid, sub, err, depth + 1)) return false;
        for (auto& contour : sub) {
            for (auto& p : contour) {
                const double nx = p.x * sx + p.y * s01 + dx;
                const double ny = p.x * s10 + p.y * sy + dy;
                p.x = nx;
                p.y = ny;
            }
            out.push_back(std::move(contour));
        }
        more = (comp_flags & 0x0020) != 0;  // MORE_COMPONENTS
    }
    return true;
}

struct Pt2 {
    double x, y;
};

double signed_area(const std::vector<Pt2>& poly) {
    double a = 0.0;
    for (size_t i = 0; i < poly.size(); ++i) {
        const Pt2& p = poly[i];
        const Pt2& q = poly[(i + 1) % poly.size()];
        a += p.x * q.y - q.x * p.y;
    }
    return a * 0.5;
}

bool point_in_polygon(Pt2 p, const std::vector<Pt2>& poly) {
    bool inside = false;
    for (size_t i = 0, j = poly.size() - 1; i < poly.size(); j = i++) {
        const Pt2& a = poly[i];
        const Pt2& b = poly[j];
        if ((a.y > p.y) != (b.y > p.y)) {
            const double x = a.x + (p.y - a.y) / (b.y - a.y) * (b.x - a.x);
            if (p.x < x) inside = !inside;
        }
    }
    return inside;
}

/// Flatten one contour's quadratic outline to a polygon. Implied
/// on-curve midpoints between consecutive off-curve points are
/// inserted per the TrueType rules; each quadratic segment is
/// subdivided until its control point is within `tol` of the chord.
std::vector<Pt2> flatten_contour(const Contour& contour, double tol) {
    std::vector<Pt2> out;
    const size_t n = contour.size();
    if (n == 0) return out;
    // Build the segment list: (start on-curve, control or none, end).
    struct Seg {
        Pt2 a, c, b;
        bool quad;
    };
    std::vector<Seg> segs;
    // Find a starting on-curve point (or implied midpoint).
    Pt2 start;
    size_t first = 0;
    if (contour[0].on_curve) {
        start = {contour[0].x, contour[0].y};
        first = 1;
    } else if (contour[n - 1].on_curve) {
        start = {contour[n - 1].x, contour[n - 1].y};
        first = 0;
    } else {
        start = {(contour[0].x + contour[n - 1].x) * 0.5,
                 (contour[0].y + contour[n - 1].y) * 0.5};
        first = 0;
    }
    Pt2 cur = start;
    for (size_t k = 0; k < n; ++k) {
        const OutlinePoint& p = contour[(first + k) % n];
        if (p.on_curve) {
            if (p.x != cur.x || p.y != cur.y)
                segs.push_back({cur, cur, {p.x, p.y}, false});
            cur = {p.x, p.y};
        } else {
            const OutlinePoint& q = contour[(first + k + 1) % n];
            Pt2 end;
            if (q.on_curve) {
                end = {q.x, q.y};
                ++k;  // consume q as the segment end
            } else {
                end = {(p.x + q.x) * 0.5, (p.y + q.y) * 0.5};
            }
            segs.push_back({cur, {p.x, p.y}, end, true});
            cur = end;
        }
    }
    auto subdivide = [&](Pt2 a, Pt2 c, Pt2 b, int depth, auto&& self) -> void {
        const double mx = (a.x + b.x) * 0.5, my = (a.y + b.y) * 0.5;
        const double dev = std::hypot(c.x - mx, c.y - my);
        if (dev <= tol || depth >= 12) {
            out.push_back(b);
            return;
        }
        const Pt2 ac{(a.x + c.x) * 0.5, (a.y + c.y) * 0.5};
        const Pt2 cb{(c.x + b.x) * 0.5, (c.y + b.y) * 0.5};
        const Pt2 mid{(ac.x + cb.x) * 0.5, (ac.y + cb.y) * 0.5};
        self(a, ac, mid, depth + 1, self);
        self(mid, cb, b, depth + 1, self);
    };
    out.push_back(start);
    for (const Seg& s : segs) {
        if (s.quad) subdivide(s.a, s.c, s.b, 0, subdivide);
        else out.push_back(s.b);
    }
    // Drop the closing duplicate and consecutive duplicates.
    std::vector<Pt2> clean;
    for (const Pt2& p : out) {
        if (!clean.empty() && std::hypot(p.x - clean.back().x,
                                         p.y - clean.back().y) < 1e-9)
            continue;
        clean.push_back(p);
    }
    if (clean.size() > 1 &&
        std::hypot(clean.front().x - clean.back().x,
                   clean.front().y - clean.back().y) < 1e-9)
        clean.pop_back();
    return clean;
}

double cross2(Pt2 a, Pt2 b, Pt2 c) {
    return (b.x - a.x) * (c.y - a.y) - (b.y - a.y) * (c.x - a.x);
}

bool point_in_triangle_strict(Pt2 p, Pt2 a, Pt2 b, Pt2 c) {
    const double d1 = cross2(a, b, p);
    const double d2 = cross2(b, c, p);
    const double d3 = cross2(c, a, p);
    const double eps = 1e-12;
    return d1 > eps && d2 > eps && d3 > eps;
}

/// Ear-clip a CCW polygon (possibly weakly simple after hole
/// bridging, with duplicated bridge vertices). Indices refer to
/// `poly`. False when no ear can be found (a malformed polygon),
/// never a partial triangulation.
bool ear_clip(const std::vector<Pt2>& poly,
              std::vector<std::array<int, 3>>& tris) {
    const int n = int(poly.size());
    if (n < 3) return false;
    std::vector<int> idx;
    for (int i = 0; i < n; ++i) idx.push_back(i);
    int guard = 0;
    while (idx.size() > 3) {
        bool clipped = false;
        const int m = int(idx.size());
        for (int i = 0; i < m; ++i) {
            const int ia = idx[(i + m - 1) % m];
            const int ib = idx[i];
            const int ic = idx[(i + 1) % m];
            const Pt2 a = poly[ia], b = poly[ib], c = poly[ic];
            if (cross2(a, b, c) <= 1e-12) continue;  // reflex or collinear
            bool ear = true;
            for (int j = 0; j < m; ++j) {
                const int ip = idx[j];
                if (ip == ia || ip == ib || ip == ic) continue;
                if (point_in_triangle_strict(poly[ip], a, b, c)) {
                    ear = false;
                    break;
                }
            }
            if (!ear) continue;
            tris.push_back({ia, ib, ic});
            idx.erase(idx.begin() + i);
            clipped = true;
            break;
        }
        if (!clipped) return false;
        if (++guard > n * n + 16) return false;
    }
    tris.push_back({idx[0], idx[1], idx[2]});
    return true;
}

/// Triangulate one glyph's flattened contours (outer loops with
/// holes, possibly several disjoint outers as in 'i' or '%').
/// Contours are classified by containment depth, holes bridged
/// into their outer loop, and each merged loop ear-clipped.
/// Output triangles index into `points`, which receives every
/// contour point in order. Winding is normalized: outers CCW,
/// holes CW, so front-face triangles face +Z.
bool triangulate_glyph(const std::vector<std::vector<Pt2>>& contours_in,
                       std::vector<Pt2>& points,
                       std::vector<std::array<int, 3>>& tris,
                       std::vector<std::vector<int>>& loops) {
    struct Loop {
        std::vector<Pt2> pts;
        int base = 0;       // index of pts[0] in `points`
        int depth = 0;      // containment depth
        double area = 0.0;
    };
    std::vector<Loop> ls;
    for (const auto& c : contours_in) {
        if (c.size() < 3) continue;
        Loop l;
        l.pts = c;
        l.area = signed_area(c);
        if (std::fabs(l.area) < 1e-9) continue;
        ls.push_back(std::move(l));
    }
    if (ls.empty()) return true;  // no outline: nothing to triangulate
    for (size_t i = 0; i < ls.size(); ++i)
        for (size_t j = 0; j < ls.size(); ++j) {
            if (i == j) continue;
            if (point_in_polygon(ls[i].pts[0], ls[j].pts)) ls[i].depth++;
        }
    // Normalize winding and register points.
    for (auto& l : ls) {
        const bool want_ccw = (l.depth % 2 == 0);
        if ((l.area > 0) != want_ccw) {
            std::reverse(l.pts.begin(), l.pts.end());
            l.area = -l.area;
        }
        l.base = int(points.size());
        for (const Pt2& p : l.pts) points.push_back(p);
        std::vector<int> loop_idx;
        for (size_t i = 0; i < l.pts.size(); ++i)
            loop_idx.push_back(l.base + int(i));
        loops.push_back(std::move(loop_idx));
    }
    // Group holes under their outer loop (the containing loop one
    // depth up with the smallest area).
    std::map<int, std::vector<int>> holes_of;
    for (size_t i = 0; i < ls.size(); ++i) {
        if (ls[i].depth % 2 == 0) continue;
        int best = -1;
        double best_area = 1e300;
        for (size_t j = 0; j < ls.size(); ++j) {
            if (ls[j].depth != ls[i].depth - 1) continue;
            if (!point_in_polygon(ls[i].pts[0], ls[j].pts)) continue;
            if (std::fabs(ls[j].area) < best_area) {
                best_area = std::fabs(ls[j].area);
                best = int(j);
            }
        }
        if (best < 0) return false;
        holes_of[best].push_back(int(i));
    }
    auto seg_intersects = [](Pt2 a, Pt2 b, Pt2 c, Pt2 d) {
        const double d1 = cross2(c, d, a), d2 = cross2(c, d, b);
        const double d3 = cross2(a, b, c), d4 = cross2(a, b, d);
        return ((d1 > 0) != (d2 > 0)) && ((d3 > 0) != (d4 > 0)) &&
               d1 != 0 && d2 != 0 && d3 != 0 && d4 != 0;
    };
    for (size_t oi = 0; oi < ls.size(); ++oi) {
        if (ls[oi].depth % 2 != 0) continue;
        // Merged polygon as indices into `points`.
        std::vector<int> poly;
        for (size_t i = 0; i < ls[oi].pts.size(); ++i)
            poly.push_back(ls[oi].base + int(i));
        auto holes = holes_of[int(oi)];
        // Bridge rightmost holes first (standard ordering keeps
        // later bridges from crossing earlier ones).
        std::sort(holes.begin(), holes.end(), [&](int a, int b) {
            double xa = -1e300, xb = -1e300;
            for (const Pt2& p : ls[size_t(a)].pts) xa = std::max(xa, p.x);
            for (const Pt2& p : ls[size_t(b)].pts) xb = std::max(xb, p.x);
            return xa > xb;
        });
        for (int hi : holes) {
            const Loop& hole = ls[size_t(hi)];
            // Hole bridge point: its rightmost vertex.
            int hm = 0;
            for (size_t i = 1; i < hole.pts.size(); ++i)
                if (hole.pts[i].x > hole.pts[size_t(hm)].x) hm = int(i);
            const Pt2 hp = hole.pts[size_t(hm)];
            // Nearest visible vertex of the current polygon: the
            // bridge segment must not cross any polygon edge or
            // any not-yet-bridged hole edge.
            int best_pos = -1;
            double best_dist = 1e300;
            for (size_t pi = 0; pi < poly.size(); ++pi) {
                const Pt2 vp = points[size_t(poly[pi])];
                const double dist = std::hypot(vp.x - hp.x, vp.y - hp.y);
                if (dist >= best_dist) continue;
                bool visible = true;
                for (size_t e = 0; e < poly.size() && visible; ++e) {
                    const Pt2 a = points[size_t(poly[e])];
                    const Pt2 b = points[size_t(poly[(e + 1) % poly.size()])];
                    if (seg_intersects(hp, vp, a, b)) visible = false;
                }
                for (int other : holes) {
                    if (other == hi || !visible) continue;
                    const Loop& oh = ls[size_t(other)];
                    for (size_t e = 0; e < oh.pts.size() && visible; ++e)
                        if (seg_intersects(hp, vp, oh.pts[e],
                                           oh.pts[(e + 1) % oh.pts.size()]))
                            visible = false;
                }
                if (visible) {
                    best_dist = dist;
                    best_pos = int(pi);
                }
            }
            if (best_pos < 0) return false;
            // Splice: ... V, H, hole loop..., H, V, ...
            std::vector<int> merged;
            for (int i = 0; i <= best_pos; ++i) merged.push_back(poly[size_t(i)]);
            for (size_t k = 0; k < hole.pts.size(); ++k)
                merged.push_back(hole.base +
                                 int((size_t(hm) + k) % hole.pts.size()));
            merged.push_back(hole.base + hm);
            merged.push_back(poly[size_t(best_pos)]);
            for (size_t i = size_t(best_pos) + 1; i < poly.size(); ++i)
                merged.push_back(poly[i]);
            poly = std::move(merged);
        }
        std::vector<Pt2> poly_pts;
        for (int id : poly) poly_pts.push_back(points[size_t(id)]);
        std::vector<std::array<int, 3>> local;
        if (!ear_clip(poly_pts, local)) return false;
        for (const auto& t : local)
            tris.push_back({poly[size_t(t[0])], poly[size_t(t[1])],
                            poly[size_t(t[2])]});
    }
    return true;
}

/// Decode UTF-8 to codepoints. False with the byte offset named
/// on invalid input — never a silent replacement character.
bool decode_utf8(const std::string& s, std::vector<uint32_t>& out,
                 std::string& err) {
    size_t i = 0;
    while (i < s.size()) {
        const uint8_t c = uint8_t(s[i]);
        uint32_t cp;
        size_t len;
        if (c < 0x80) {
            cp = c;
            len = 1;
        } else if ((c & 0xE0) == 0xC0) {
            cp = c & 0x1F;
            len = 2;
        } else if ((c & 0xF0) == 0xE0) {
            cp = c & 0x0F;
            len = 3;
        } else if ((c & 0xF8) == 0xF0) {
            cp = c & 0x07;
            len = 4;
        } else {
            err = "invalid UTF-8 at byte " + std::to_string(i);
            return false;
        }
        if (i + len > s.size()) {
            err = "truncated UTF-8 at byte " + std::to_string(i);
            return false;
        }
        for (size_t k = 1; k < len; ++k) {
            const uint8_t cc = uint8_t(s[i + k]);
            if ((cc & 0xC0) != 0x80) {
                err = "invalid UTF-8 continuation at byte " +
                      std::to_string(i + k);
                return false;
            }
            cp = (cp << 6) | (cc & 0x3F);
        }
        const uint32_t min_cp = len == 1 ? 0 : len == 2 ? 0x80 : len == 3 ? 0x800 : 0x10000;
        if (cp < min_cp || cp > 0x10FFFF || (cp >= 0xD800 && cp <= 0xDFFF)) {
            err = "invalid UTF-8 codepoint at byte " + std::to_string(i);
            return false;
        }
        out.push_back(cp);
        i += len;
    }
    return true;
}

}  // namespace

std::string text_default_font() {
    static const char* kCandidates[] = {
        "/usr/share/fonts/truetype/dejavu/DejaVuSans.ttf",
        "/usr/share/fonts/truetype/liberation/LiberationSans-Regular.ttf",
        "/usr/share/fonts/truetype/noto/NotoSans-Regular.ttf",
        "/usr/share/fonts/TTF/DejaVuSans.ttf",
        "/usr/share/fonts/dejavu/DejaVuSans.ttf",
    };
    for (const char* path : kCandidates) {
        std::ifstream in(path, std::ios::binary);
        if (in) return path;
    }
    return {};
}

bool text_build_mesh(const std::string& text, const std::string& font_path,
                     double size, double depth, Mesh& out, TextStats& stats,
                     std::string& err) {
    stats = TextStats{};
    if (text.empty()) {
        err = "text is empty";
        return false;
    }
    if (!(size > 0.0) || !std::isfinite(size)) {
        err = "text size must be positive, got " + std::to_string(size);
        return false;
    }
    if (!(depth > 0.0) || !std::isfinite(depth)) {
        err = "text depth must be positive, got " + std::to_string(depth);
        return false;
    }
    std::vector<uint32_t> cps;
    if (!decode_utf8(text, cps, err)) return false;
    for (uint32_t cp : cps) {
        if (cp < 0x20 && cp != '\n') {
            err = "control character U+" +
                  std::to_string(cp) +
                  " in text (only newline is supported)";
            return false;
        }
    }
    TtfReader font;
    if (!ttf_load(font_path, font, err)) return false;
    stats.font_path = font_path;
    const double scale = size / font.units_per_em;
    const double tol = font.units_per_em * 0.001;
    const double line_height =
        double(font.ascender - font.descender + font.line_gap) * scale;

    out = Mesh{};
    double pen_x = 0.0, baseline_y = 0.0, max_advance = 0.0;
    int prev_gid = -1;
    for (uint32_t cp : cps) {
        if (cp == '\n') {
            max_advance = std::max(max_advance, pen_x);
            pen_x = 0.0;
            baseline_y -= line_height;
            prev_gid = -1;
            continue;
        }
        const int gid = ttf_glyph_id(font, cp);
        if (gid == 0 && cp != 0) stats.missing++;
        stats.glyphs++;
        if (prev_gid >= 0)
            pen_x += ttf_kern(font, prev_gid, gid) * scale;
        std::vector<Contour> outline;
        if (!ttf_glyph_outline(font, gid, outline, err)) return false;
        if (!outline.empty()) {
            std::vector<std::vector<Pt2>> flat;
            for (const Contour& c : outline) {
                std::vector<Pt2> poly = flatten_contour(c, tol);
                if (poly.size() >= 3) flat.push_back(std::move(poly));
            }
            std::vector<Pt2> points;
            std::vector<std::array<int, 3>> tris;
            std::vector<std::vector<int>> loops;
            if (!triangulate_glyph(flat, points, tris, loops)) {
                err = "could not triangulate glyph for codepoint U+" +
                      std::to_string(cp);
                return false;
            }
            const uint32_t base = uint32_t(out.positions.size());
            const int npts = int(points.size());
            for (int i = 0; i < npts; ++i) {
                const float wx = float(pen_x + points[size_t(i)].x * scale);
                const float wy =
                    float(baseline_y + points[size_t(i)].y * scale);
                out.positions.push_back({wx, wy, 0.0f});
            }
            for (int i = 0; i < npts; ++i) {
                const float wx = float(pen_x + points[size_t(i)].x * scale);
                const float wy =
                    float(baseline_y + points[size_t(i)].y * scale);
                out.positions.push_back({wx, wy, float(depth)});
            }
            auto back = [&](int i) { return base + uint32_t(i); };
            auto front = [&](int i) { return base + uint32_t(npts + i); };
            for (const auto& t : tris) {
                out.faces.push_back(Face{{front(t[0]), front(t[1]), front(t[2])}});
                out.faces.push_back(Face{{back(t[0]), back(t[2]), back(t[1])}});
            }
            for (const auto& loop : loops) {
                const size_t m = loop.size();
                for (size_t e = 0; e < m; ++e) {
                    const int a = loop[e];
                    const int b = loop[(e + 1) % m];
                    out.faces.push_back(Face{{front(a), back(b), front(b)}});
                    out.faces.push_back(Face{{front(a), back(a), back(b)}});
                }
            }
        }
        pen_x += ttf_advance(font, gid) * scale;
        prev_gid = gid;
    }
    max_advance = std::max(max_advance, pen_x);
    if (out.positions.empty() || out.faces.empty()) {
        err = "text produced no geometry (only spaces?)";
        return false;
    }
    out.smooth = false;
    mesh_sync_render(out);
    const MeshStats ms = mesh_stats(out);
    stats.advance = max_advance;
    stats.triangles = int(out.faces.size());
    stats.volume = std::fabs(ms.signed_volume);
    stats.watertight = ms.watertight();
    bool have = false;
    for (const Vec3& p : out.positions) {
        if (!have) {
            stats.lo = stats.hi = p;
            have = true;
        } else {
            stats.lo.x = std::min(stats.lo.x, p.x);
            stats.lo.y = std::min(stats.lo.y, p.y);
            stats.lo.z = std::min(stats.lo.z, p.z);
            stats.hi.x = std::max(stats.hi.x, p.x);
            stats.hi.y = std::max(stats.hi.y, p.y);
            stats.hi.z = std::max(stats.hi.z, p.z);
        }
    }
    // Cap height from the 'H' glyph's outline top when present.
    stats.cap_height = size;
    const int h_gid = ttf_glyph_id(font, 'H');
    if (h_gid > 0) {
        std::vector<Contour> h_outline;
        std::string herr;
        if (ttf_glyph_outline(font, h_gid, h_outline, herr)) {
            double top = 0.0;
            for (const Contour& c : h_outline)
                for (const OutlinePoint& p : c) top = std::max(top, p.y);
            if (top > 0.0) stats.cap_height = top * scale;
        }
    }
    return true;
}

// ---------------------------------------------------------------------------
// Curve finishing
// ---------------------------------------------------------------------------

namespace {

/// Dense polyline sampling of a curve with cumulative arc length.
/// The parameter is sampled uniformly; `segments` is the sample
/// count. Points come from the exact de Boor evaluation, so the
/// polyline converges to the curve as segments grow.
struct CurvePolyline {
    std::vector<Vec3> pts;
    std::vector<double> cum;  // cumulative length at each point
    double length = 0.0;
};

CurvePolyline sample_curve(const NurbsCurve& c, int segments) {
    CurvePolyline pl;
    const double umin = nurbs_curve_u_min(c);
    const double umax = nurbs_curve_u_max(c);
    pl.pts.reserve(size_t(segments) + 1);
    pl.cum.reserve(size_t(segments) + 1);
    double acc = 0.0;
    for (int i = 0; i <= segments; ++i) {
        const double u = umin + (umax - umin) * double(i) / segments;
        const Vec3 p = nurbs_curve_point(c, u);
        if (i > 0) acc += length(p - pl.pts.back());
        pl.pts.push_back(p);
        pl.cum.push_back(acc);
    }
    pl.length = acc;
    return pl;
}

/// Point and unit tangent at arc length `s` along the polyline.
void polyline_at(const CurvePolyline& pl, double s, Vec3& pos, Vec3& tan) {
    const int n = int(pl.pts.size());
    if (s <= 0.0) {
        pos = pl.pts.front();
        tan = normalize(pl.pts[1] - pl.pts[0]);
        return;
    }
    if (s >= pl.length) {
        pos = pl.pts.back();
        tan = normalize(pl.pts[size_t(n - 1)] - pl.pts[size_t(n - 2)]);
        return;
    }
    int lo = 0, hi = n - 1;
    while (hi - lo > 1) {
        const int mid = (lo + hi) / 2;
        if (pl.cum[size_t(mid)] <= s) lo = mid;
        else hi = mid;
    }
    const double seg = pl.cum[size_t(hi)] - pl.cum[size_t(lo)];
    const double t = seg > 0.0 ? (s - pl.cum[size_t(lo)]) / seg : 0.0;
    pos = pl.pts[size_t(lo)] + (pl.pts[size_t(hi)] - pl.pts[size_t(lo)]) * float(t);
    tan = normalize(pl.pts[size_t(hi)] - pl.pts[size_t(lo)]);
}

}  // namespace

double curve_arc_length(const NurbsCurve& c) {
    // Double the sampling until the length stops moving: polyline
    // length converges quadratically, so the change between
    // doublings bounds the remaining error.
    double prev = sample_curve(c, 256).length;
    for (int seg = 512; seg <= 65536; seg *= 2) {
        const double cur = sample_curve(c, seg).length;
        if (std::fabs(cur - prev) <= 1e-9 * std::max(1.0, cur)) return cur;
        prev = cur;
    }
    return prev;
}

void curve_bounds(const NurbsCurve& c, Vec3& lo, Vec3& hi) {
    const int segments = 1024;
    const CurvePolyline pl = sample_curve(c, segments);
    lo = hi = pl.pts.front();
    for (const Vec3& p : pl.pts) {
        lo.x = std::min(lo.x, p.x);
        lo.y = std::min(lo.y, p.y);
        lo.z = std::min(lo.z, p.z);
        hi.x = std::max(hi.x, p.x);
        hi.y = std::max(hi.y, p.y);
        hi.z = std::max(hi.z, p.z);
    }
    // The true curve between two samples bulges past the chord;
    // measure that bulge at each segment midpoint and pad by the
    // largest, so the bounds contain the curve, not just its
    // samples. For a circle this is the sagitta, ~step^2/8r.
    const double umin = nurbs_curve_u_min(c);
    const double umax = nurbs_curve_u_max(c);
    double max_bulge = 0.0;
    for (int i = 0; i < segments; ++i) {
        const double u = umin + (umax - umin) * (i + 0.5) / segments;
        const Vec3 mid = nurbs_curve_point(c, u);
        const Vec3 chord =
            (pl.pts[size_t(i)] + pl.pts[size_t(i + 1)]) * 0.5f;
        max_bulge = std::max(max_bulge, double(length(mid - chord)));
        lo.x = std::min(lo.x, mid.x);
        lo.y = std::min(lo.y, mid.y);
        lo.z = std::min(lo.z, mid.z);
        hi.x = std::max(hi.x, mid.x);
        hi.y = std::max(hi.y, mid.y);
        hi.z = std::max(hi.z, mid.z);
    }
    const float pad = float(max_bulge);
    lo = lo - Vec3{pad, pad, pad};
    hi = hi + Vec3{pad, pad, pad};
}

bool curve_tube_mesh(const NurbsCurve& c, double radius, int sides,
                     int stations, Mesh& out, double& length_out,
                     std::string& err) {
    if (!(radius > 0.0) || !std::isfinite(radius)) {
        err = "curve tube radius must be positive, got " +
              std::to_string(radius);
        return false;
    }
    if (sides < 3 || sides > 128) {
        err = "curve tube sides must be 3..128, got " + std::to_string(sides);
        return false;
    }
    if (stations < 2 || stations > 4096) {
        err = "curve tube stations must be 2..4096, got " +
              std::to_string(stations);
        return false;
    }
    const CurvePolyline pl = sample_curve(c, 8192);
    length_out = pl.length;
    if (!(pl.length > 0.0)) {
        err = "curve '" + c.name + "' has zero length";
        return false;
    }
    const bool closed = c.closed;
    const int rings = closed ? stations : stations;
    // Station frames by parallel transport: start with any normal
    // perpendicular to the first tangent, then rotate it by the
    // rotation that takes each tangent to the next, so the tube
    // does not twist around the curve.
    std::vector<Vec3> centers;
    std::vector<Vec3> tangents;
    for (int i = 0; i < rings; ++i) {
        const double s = closed
                             ? pl.length * double(i) / rings
                             : pl.length * double(i) / (rings - 1);
        Vec3 pos, tan;
        polyline_at(pl, s, pos, tan);
        centers.push_back(pos);
        tangents.push_back(tan);
    }
    std::vector<Vec3> normals;
    {
        Vec3 t0 = tangents[0];
        Vec3 seed = std::fabs(t0.y) > 0.9f ? Vec3{1, 0, 0} : Vec3{0, 1, 0};
        Vec3 nrm = normalize(seed - t0 * dot(seed, t0));
        normals.push_back(nrm);
        for (int i = 1; i < rings; ++i) {
            const Vec3 t_prev = tangents[size_t(i - 1)];
            const Vec3 t_cur = tangents[size_t(i)];
            const Vec3 axis = cross(t_prev, t_cur);
            const float sin_a = length(axis);
            const float cos_a = std::clamp(dot(t_prev, t_cur), -1.0f, 1.0f);
            Vec3 n = normals.back();
            if (sin_a > 1e-8f) {
                const Vec3 ax = axis / sin_a;
                // Rodrigues rotation of n around ax by the tangent angle.
                n = n * cos_a + cross(ax, n) * sin_a +
                    ax * (dot(ax, n) * (1.0f - cos_a));
            }
            // Re-orthogonalize against the current tangent.
            n = normalize(n - t_cur * dot(n, t_cur));
            normals.push_back(n);
        }
    }
    out = Mesh{};
    const double two_pi = 6.283185307179586;
    for (int i = 0; i < rings; ++i) {
        const Vec3 binormal = cross(tangents[size_t(i)], normals[size_t(i)]);
        for (int j = 0; j < sides; ++j) {
            const double a = two_pi * double(j) / sides;
            const Vec3 dir = normals[size_t(i)] * float(std::cos(a)) +
                             binormal * float(std::sin(a));
            out.positions.push_back(centers[size_t(i)] + dir * float(radius));
        }
    }
    auto ring_vert = [&](int ring, int j) {
        return uint32_t(ring * sides + ((j % sides) + sides) % sides);
    };
    const int ring_pairs = closed ? rings : rings - 1;
    for (int i = 0; i < ring_pairs; ++i) {
        const int i2 = (i + 1) % rings;
        for (int j = 0; j < sides; ++j) {
            const uint32_t a = ring_vert(i, j);
            const uint32_t b = ring_vert(i, j + 1);
            const uint32_t cc = ring_vert(i2, j + 1);
            const uint32_t d = ring_vert(i2, j);
            out.faces.push_back(Face{{a, b, cc}});
            out.faces.push_back(Face{{a, cc, d}});
        }
    }
    if (!closed) {
        // Fan caps: centre vertex at each end, wound outward.
        const uint32_t cap0 = uint32_t(out.positions.size());
        out.positions.push_back(centers.front());
        const uint32_t cap1 = uint32_t(out.positions.size());
        out.positions.push_back(centers.back());
        for (int j = 0; j < sides; ++j) {
            out.faces.push_back(
                Face{{cap0, ring_vert(0, j + 1), ring_vert(0, j)}});
            out.faces.push_back(Face{{cap1, ring_vert(rings - 1, j),
                                      ring_vert(rings - 1, j + 1)}});
        }
    }
    out.smooth = true;
    mesh_sync_render(out);
    return true;
}

}  // namespace kiln
