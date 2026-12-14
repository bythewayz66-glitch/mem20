#include "world.hpp"

#include "scene.hpp"

#include <algorithm>
#include <cmath>
#include <functional>
#include <map>
#include <queue>
#include <set>
#include <utility>

namespace kiln {
namespace {

using nlohmann::json;
constexpr double kPi = 3.14159265358979323846;

WorldResult fail(const std::string& m) {
    WorldResult r;
    r.ok = false;
    r.message = m;
    return r;
}
WorldResult ok(json data, const std::string& m = "") {
    WorldResult r;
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
double clampd(double v, double lo, double hi) {
    return std::max(lo, std::min(hi, v));
}
bool ranged(const char* k, double lo, double hi, double v, std::string& err) {
    if (!(v >= lo && v <= hi)) {
        err = std::string(k) + " must be in [" + std::to_string(lo) + "," +
              std::to_string(hi) + "]";
        return false;
    }
    return true;
}

// Deterministic RNG + value noise (stated model; same seed, same world).
struct Rng {
    uint64_t s;
    explicit Rng(uint64_t seed) : s(seed ? seed : 0x9e3779b97f4a7c15ULL) {}
    uint64_t next() {
        s ^= s << 13; s ^= s >> 7; s ^= s << 17;
        return s;
    }
    double unit() { return (next() >> 11) * (1.0 / 9007199254740992.0); }
    double range(double lo, double hi) { return lo + (hi - lo) * unit(); }
};
double hash2(int64_t seed, int64_t x, int64_t z) {
    uint64_t h = static_cast<uint64_t>(seed) * 0x9e3779b97f4a7c15ULL;
    h ^= static_cast<uint64_t>(x + 0x100000001b3LL) * 0xbf58476d1ce4e5b9ULL;
    h ^= static_cast<uint64_t>(z - 0x100000001b3LL) * 0x94d049bb133111ebULL;
    h ^= h >> 29; h *= 0xbf58476d1ce4e5b9ULL; h ^= h >> 32;
    return (h >> 11) * (1.0 / 9007199254740992.0);
}
double value_noise(int64_t seed, double x, double z) {
    const int64_t ix = static_cast<int64_t>(std::floor(x));
    const int64_t iz = static_cast<int64_t>(std::floor(z));
    const double fx = x - ix, fz = z - iz;
    const double sx = fx * fx * (3 - 2 * fx), sz = fz * fz * (3 - 2 * fz);
    const double a = hash2(seed, ix, iz), b = hash2(seed, ix + 1, iz);
    const double c = hash2(seed, ix, iz + 1), d = hash2(seed, ix + 1, iz + 1);
    return a + (b - a) * sx + (c - a) * sz + (a - b - c + d) * sx * sz;
}
double fbm(int64_t seed, double x, double z, int octaves, double persistence) {
    double sum = 0, amp = 1, norm = 0, freq = 1;
    for (int i = 0; i < octaves; ++i) {
        sum += amp * value_noise(seed + i * 101, x * freq, z * freq);
        norm += amp;
        amp *= persistence;
        freq *= 2.03;
    }
    return norm > 0 ? sum / norm : 0.5;
}

// --- scene helpers -------------------------------------------------------

struct TerrainRef {
    int node = -1, mesh = -1;
    std::string name;
    Vec3 origin{0, 0, 0};
    double min_x = 0, max_x = 0, min_z = 0, max_z = 0;
    double min_y = 0, max_y = 0;
};

bool resolve_terrain(Scene& s, const json& op, TerrainRef& out,
                     std::string& err) {
    std::string name = str(op, "terrain", str(op, "target", "Terrain"));
    int ni = s.find_node(name);
    if (ni < 0) {  // fall back to first Terrain* mesh node
        for (size_t i = 0; i < s.nodes.size(); ++i)
            if (s.nodes[i].type == NodeType::Mesh &&
                s.nodes[i].name.rfind("Terrain", 0) == 0) {
                ni = static_cast<int>(i);
                break;
            }
    }
    if (ni < 0) { err = "terrain node '" + name + "' not found"; return false; }
    const Node& n = s.nodes[static_cast<size_t>(ni)];
    if (n.mesh < 0 || n.mesh >= static_cast<int>(s.meshes.size())) {
        err = "terrain node '" + n.name + "' has no mesh";
        return false;
    }
    out.node = ni;
    out.mesh = n.mesh;
    out.name = n.name;
    out.origin = n.translation;
    const Mesh& m = s.meshes[static_cast<size_t>(n.mesh)];
    if (m.positions.empty() || m.faces.empty()) {
        err = "terrain mesh '" + n.name + "' is empty";
        return false;
    }
    out.min_x = out.max_x = m.positions[0].x + n.translation.x;
    out.min_z = out.max_z = m.positions[0].z + n.translation.z;
    out.min_y = out.max_y = m.positions[0].y + n.translation.y;
    for (const Vec3& p : m.positions) {
        out.min_x = std::min(out.min_x, double(p.x) + n.translation.x);
        out.max_x = std::max(out.max_x, double(p.x) + n.translation.x);
        out.min_z = std::min(out.min_z, double(p.z) + n.translation.z);
        out.max_z = std::max(out.max_z, double(p.z) + n.translation.z);
        out.min_y = std::min(out.min_y, double(p.y) + n.translation.y);
        out.max_y = std::max(out.max_y, double(p.y) + n.translation.y);
    }
    return true;
}

// Height + slope at world XZ by barycentric interpolation over the
// terrain triangles' XZ projection. False outside the terrain.
bool sample_terrain(Scene& s, const TerrainRef& t, double x, double z,
                    double& height, double& slope_deg) {
    const Mesh& m = s.meshes[static_cast<size_t>(t.mesh)];
    for (const Face& f : m.faces) {
        if (f.v.size() < 3) continue;
        for (size_t k = 1; k + 1 < f.v.size(); ++k) {
            const Vec3 a = m.positions[f.v[0]] + t.origin;
            const Vec3 b = m.positions[f.v[k]] + t.origin;
            const Vec3 c = m.positions[f.v[k + 1]] + t.origin;
            const double den = (b.z - c.z) * (a.x - c.x) +
                               (c.x - b.x) * (a.z - c.z);
            if (std::abs(den) < 1e-12) continue;
            const double wa = ((b.z - c.z) * (x - c.x) +
                               (c.x - b.x) * (z - c.z)) / den;
            const double wb = ((c.z - a.z) * (x - c.x) +
                               (a.x - c.x) * (z - c.z)) / den;
            const double wc = 1.0 - wa - wb;
            if (wa < -1e-9 || wb < -1e-9 || wc < -1e-9) continue;
            height = wa * a.y + wb * b.y + wc * c.y;
            const Vec3 nrm = cross(b - a, c - a);
            const double len = length(nrm);
            slope_deg = len > 0
                ? std::acos(clampd(std::abs(nrm.y) / len, 0, 1)) * 180 / kPi
                : 0;
            return true;
        }
    }
    return false;
}

// Moisture proxy (stated): value noise blended with low-elevation
// preference, normalized by the terrain's own height range.
double moisture_at(const TerrainRef& t, double x, double z, double height) {
    const double span = std::max(1e-6, t.max_y - t.min_y);
    const double low = 1.0 - clampd((height - t.min_y) / span, 0, 1);
    const double n = fbm(777, x * 0.05, z * 0.05, 3, 0.5);
    return clampd(0.55 * n + 0.45 * low, 0, 1);
}

struct ScatterItem {
    int node = -1;
    std::string name, set, species;
    Vec3 pos{0, 0, 0};
    double scale = 1;
};
bool parse_scatter_name(const std::string& name, std::string& set,
                        std::string& species) {
    if (name.rfind("Scatter_", 0) != 0) return false;
    const size_t a = 8;
    const size_t b = name.find('_', a);
    if (b == std::string::npos) return false;
    const size_t c = name.rfind('_');
    if (c <= b) return false;
    set = name.substr(a, b - a);
    species = name.substr(b + 1, c - b - 1);
    return !set.empty() && !species.empty();
}
std::vector<ScatterItem> scatter_items(Scene& s, const std::string& set) {
    std::vector<ScatterItem> out;
    for (size_t i = 0; i < s.nodes.size(); ++i) {
        std::string st, sp;
        if (!parse_scatter_name(s.nodes[i].name, st, sp)) continue;
        if (!set.empty() && st != set) continue;
        ScatterItem it;
        it.node = static_cast<int>(i);
        it.name = s.nodes[i].name;
        it.set = st;
        it.species = sp;
        it.pos = s.nodes[i].translation;
        it.scale = s.nodes[i].scale.x;
        out.push_back(it);
    }
    return out;
}
std::string set_of(const json& op) { return str(op, "set", "World"); }

struct Rules {
    double max_slope = 35, min_height = -1e9, max_height = 1e9;
    double min_spacing = 0, moisture_min = 0, moisture_max = 1;
};
Rules rules_of(const json& op) {
    Rules r;
    r.max_slope = num(op, "max_slope_deg", 35);
    r.min_height = num(op, "min_height", -1e9);
    r.max_height = num(op, "max_height", 1e9);
    r.min_spacing = num(op, "min_spacing", 0);
    r.moisture_min = num(op, "moisture_min", 0);
    r.moisture_max = num(op, "moisture_max", 1);
    return r;
}
// Returns violation reasons for one item (empty = conforming).
std::vector<std::string> item_violations(Scene& s, const TerrainRef& t,
                                         const ScatterItem& it,
                                         const Rules& r,
                                         const std::vector<ScatterItem>& all) {
    std::vector<std::string> v;
    double h = 0, slope = 0;
    if (!sample_terrain(s, t, it.pos.x, it.pos.z, h, slope)) {
        v.push_back("off_terrain");
        return v;
    }
    if (slope > r.max_slope) v.push_back("slope");
    if (h < r.min_height) v.push_back("below_min_height");
    if (h > r.max_height) v.push_back("above_max_height");
    const double mo = moisture_at(t, it.pos.x, it.pos.z, h);
    if (mo < r.moisture_min) v.push_back("too_dry");
    if (mo > r.moisture_max) v.push_back("too_wet");
    if (std::abs(it.pos.y - h) > 0.5) v.push_back("floating_or_buried");
    if (r.min_spacing > 0) {
        for (const ScatterItem& o : all) {
            if (o.node == it.node) continue;
            const double dx = o.pos.x - it.pos.x, dz = o.pos.z - it.pos.z;
            if (dx * dx + dz * dz < r.min_spacing * r.min_spacing) {
                v.push_back("spacing");
                break;
            }
        }
    }
    return v;
}
json conformance(Scene& s, const TerrainRef& t, const std::string& set,
                 const Rules& r) {
    const auto items = scatter_items(s, set);
    json violations = json::array();
    std::map<std::string, int> by_reason, by_species;
    int bad = 0;
    for (const ScatterItem& it : items) {
        by_species[it.species]++;
        const auto v = item_violations(s, t, it, r, items);
        if (!v.empty()) {
            ++bad;
            for (const std::string& reason : v) by_reason[reason]++;
            if (violations.size() < 50) {
                json reasons = json::array();
                for (const std::string& reason : v) reasons.push_back(reason);
                violations.push_back({{"node", it.name},
                                      {"species", it.species},
                                      {"reasons", reasons}});
            }
        }
    }
    json species = json::object();
    for (const auto& kv : by_species) species[kv.first] = kv.second;
    json reasons = json::object();
    for (const auto& kv : by_reason) reasons[kv.first] = kv.second;
    const int total = static_cast<int>(items.size());
    return {{"set", set},
            {"total", total},
            {"conforming", total - bad},
            {"violating", bad},
            {"conformance", total ? double(total - bad) / total : 1.0},
            {"by_species", species},
            {"by_reason", reasons},
            {"violations", violations}};
}

struct Biome {
    std::vector<std::string> species;
    std::vector<Vec3> palette;
    double density_min = 0, density_max = 1e9;  // instances per 100 m^2
    double max_slope = 35;
};
bool biome_preset(const std::string& name, Biome& b) {
    if (name == "alpine") {
        b.species = {"pine", "rock", "grass"};
        b.palette = {{0.16f, 0.32f, 0.18f}, {0.45f, 0.46f, 0.48f},
                     {0.35f, 0.48f, 0.25f}, {0.85f, 0.87f, 0.90f}};
        b.density_min = 0.5; b.density_max = 60; b.max_slope = 40;
    } else if (name == "desert") {
        b.species = {"cactus", "rock", "dead_tree", "grass"};
        b.palette = {{0.76f, 0.62f, 0.38f}, {0.55f, 0.42f, 0.30f},
                     {0.30f, 0.45f, 0.28f}, {0.62f, 0.55f, 0.45f}};
        b.density_min = 0.2; b.density_max = 25; b.max_slope = 30;
    } else if (name == "forest") {
        b.species = {"pine", "oak", "bush", "grass", "rock"};
        b.palette = {{0.14f, 0.30f, 0.16f}, {0.22f, 0.42f, 0.20f},
                     {0.32f, 0.24f, 0.16f}, {0.40f, 0.52f, 0.28f}};
        b.density_min = 2; b.density_max = 120; b.max_slope = 35;
    } else if (name == "coast") {
        b.species = {"palm", "grass", "rock", "bush"};
        b.palette = {{0.82f, 0.72f, 0.50f}, {0.25f, 0.50f, 0.30f},
                     {0.30f, 0.55f, 0.60f}, {0.55f, 0.52f, 0.48f}};
        b.density_min = 0.5; b.density_max = 60; b.max_slope = 25;
    } else if (name == "tundra") {
        b.species = {"grass", "rock", "bush"};
        b.palette = {{0.55f, 0.52f, 0.38f}, {0.48f, 0.48f, 0.50f},
                     {0.80f, 0.82f, 0.85f}, {0.38f, 0.42f, 0.30f}};
        b.density_min = 0.5; b.density_max = 40; b.max_slope = 30;
    } else if (name == "swamp") {
        b.species = {"dead_tree", "grass", "bush", "oak"};
        b.palette = {{0.25f, 0.32f, 0.20f}, {0.35f, 0.30f, 0.22f},
                     {0.20f, 0.28f, 0.24f}, {0.45f, 0.48f, 0.30f}};
        b.density_min = 1; b.density_max = 80; b.max_slope = 15;
    } else {
        return false;
    }
    return true;
}
Vec3 species_color(const std::string& sp) {
    if (sp == "pine") return {0.16f, 0.32f, 0.18f};
    if (sp == "oak") return {0.22f, 0.42f, 0.20f};
    if (sp == "palm") return {0.25f, 0.50f, 0.30f};
    if (sp == "bush") return {0.30f, 0.45f, 0.24f};
    if (sp == "grass") return {0.40f, 0.52f, 0.28f};
    if (sp == "rock") return {0.45f, 0.46f, 0.48f};
    if (sp == "cactus") return {0.30f, 0.45f, 0.28f};
    if (sp == "dead_tree") return {0.45f, 0.38f, 0.30f};
    return {0.5f, 0.5f, 0.5f};
}
bool valid_species(const std::string& sp) {
    static const char* k[] = {"pine", "oak", "palm", "bush", "grass",
                              "rock", "cactus", "dead_tree"};
    for (const char* s : k) if (sp == s) return true;
    return false;
}

void add_cone(Mesh& m, double cx, double cy, double cz, double r, double h,
              int seg) {
    const uint32_t base = static_cast<uint32_t>(m.positions.size());
    for (int i = 0; i < seg; ++i) {
        const double a = 2 * kPi * i / seg;
        m.positions.push_back({static_cast<float>(cx + r * std::cos(a)),
                               static_cast<float>(cy),
                               static_cast<float>(cz + r * std::sin(a))});
    }
    m.positions.push_back({static_cast<float>(cx), static_cast<float>(cy + h),
                           static_cast<float>(cz)});
    m.positions.push_back({static_cast<float>(cx), static_cast<float>(cy),
                           static_cast<float>(cz)});
    const uint32_t apex = base + seg, center = base + seg + 1;
    for (int i = 0; i < seg; ++i) {
        const uint32_t a = base + i, b = base + (i + 1) % seg;
        m.faces.push_back(Face{{a, b, apex}});
        m.faces.push_back(Face{{b, a, center}});
    }
}
void add_cylinder(Mesh& m, double cx, double cy, double cz, double r,
                  double h, int seg) {
    const uint32_t base = static_cast<uint32_t>(m.positions.size());
    for (int i = 0; i < seg; ++i) {
        const double a = 2 * kPi * i / seg;
        m.positions.push_back({static_cast<float>(cx + r * std::cos(a)),
                               static_cast<float>(cy),
                               static_cast<float>(cz + r * std::sin(a))});
        m.positions.push_back({static_cast<float>(cx + r * std::cos(a)),
                               static_cast<float>(cy + h),
                               static_cast<float>(cz + r * std::sin(a))});
    }
    for (int i = 0; i < seg; ++i) {
        const uint32_t a = base + 2 * i, b = base + 2 * ((i + 1) % seg);
        m.faces.push_back(Face{{a, b, b + 1, a + 1}});
    }
}
void add_sphere(Mesh& m, double cx, double cy, double cz, double r,
                double squash, int seg, int rings) {
    const uint32_t base = static_cast<uint32_t>(m.positions.size());
    for (int j = 0; j <= rings; ++j) {
        const double phi = kPi * j / rings;
        for (int i = 0; i < seg; ++i) {
            const double th = 2 * kPi * i / seg;
            m.positions.push_back(
                {static_cast<float>(cx + r * std::sin(phi) * std::cos(th)),
                 static_cast<float>(cy + r * squash * std::cos(phi)),
                 static_cast<float>(cz + r * std::sin(phi) * std::sin(th))});
        }
    }
    for (int j = 0; j < rings; ++j)
        for (int i = 0; i < seg; ++i) {
            const uint32_t a = base + j * seg + i;
            const uint32_t b = base + j * seg + (i + 1) % seg;
            m.faces.push_back(Face{{a, b, b + seg, a + seg}});
        }
}
Mesh species_mesh(const std::string& sp) {
    Mesh m;
    m.name = "Species_" + sp;
    if (sp == "pine") {
        add_cylinder(m, 0, 0, 0, 0.09, 0.7, 6);
        add_cone(m, 0, 0.5, 0, 0.75, 1.6, 8);
        add_cone(m, 0, 1.4, 0, 0.5, 1.3, 8);
    } else if (sp == "oak") {
        add_cylinder(m, 0, 0, 0, 0.14, 1.1, 7);
        add_sphere(m, 0, 1.9, 0, 1.0, 0.85, 10, 6);
    } else if (sp == "palm") {
        add_cylinder(m, 0, 0, 0, 0.09, 2.2, 6);
        for (int i = 0; i < 6; ++i) {
            const double a = 2 * kPi * i / 6;
            add_cone(m, 0.7 * std::cos(a), 2.0, 0.7 * std::sin(a), 0.28, 0.5, 5);
        }
    } else if (sp == "bush") {
        add_sphere(m, 0, 0.45, 0, 0.55, 0.8, 9, 5);
    } else if (sp == "grass") {
        add_cone(m, 0, 0, 0, 0.22, 0.55, 6);
        add_cone(m, 0.15, 0, 0.1, 0.15, 0.4, 5);
    } else if (sp == "rock") {
        add_sphere(m, 0, 0.3, 0, 0.55, 0.65, 7, 4);
    } else if (sp == "cactus") {
        add_cylinder(m, 0, 0, 0, 0.22, 1.6, 8);
        add_cylinder(m, 0.42, 0.7, 0, 0.13, 0.7, 7);
        add_cylinder(m, -0.42, 0.95, 0, 0.13, 0.55, 7);
    } else {  // dead_tree
        add_cylinder(m, 0, 0, 0, 0.11, 1.8, 6);
        add_cone(m, 0.35, 1.2, 0, 0.07, 0.9, 5);
        add_cone(m, -0.3, 1.45, 0.1, 0.06, 0.7, 5);
    }
    mesh_sync_render(m);
    return m;
}
int species_mesh_index(Scene& s, const std::string& sp) {
    const std::string name = "Species_" + sp;
    for (size_t i = 0; i < s.meshes.size(); ++i)
        if (s.meshes[i].name == name) return static_cast<int>(i);
    s.meshes.push_back(species_mesh(sp));
    return static_cast<int>(s.meshes.size()) - 1;
}
int species_material_index(Scene& s, const std::string& sp) {
    const std::string name = "SpeciesMat_" + sp;
    for (size_t i = 0; i < s.materials.size(); ++i)
        if (s.materials[i].name == name) return static_cast<int>(i);
    Material mat;
    mat.name = name;
    mat.albedo = species_color(sp);
    mat.roughness = 0.9f;
    s.materials.push_back(mat);
    return static_cast<int>(s.materials.size()) - 1;
}

struct TerrainStats {
    double area = 0, mean_y = 0, mean_slope = 0, max_slope = 0;
    double steep_fraction = 0, roughness = 0;
    std::vector<double> slopes;
};
TerrainStats terrain_stats(Scene& s, const TerrainRef& t) {
    TerrainStats st;
    const Mesh& m = s.meshes[static_cast<size_t>(t.mesh)];
    double area_sum = 0, y_sum = 0, slope_sum = 0, steep = 0;
    for (const Face& f : m.faces) {
        if (f.v.size() < 3) continue;
        for (size_t k = 1; k + 1 < f.v.size(); ++k) {
            const Vec3 a = m.positions[f.v[0]];
            const Vec3 b = m.positions[f.v[k]];
            const Vec3 c = m.positions[f.v[k + 1]];
            const Vec3 nrm = cross(b - a, c - a);
            const double area = 0.5 * length(nrm);
            if (area <= 0) continue;
            const double slope =
                std::acos(clampd(std::abs(nrm.y) / (2 * area), 0, 1)) *
                180 / kPi;
            st.slopes.push_back(slope);
            area_sum += area;
            y_sum += area * (a.y + b.y + c.y) / 3;
            slope_sum += area * slope;
            st.max_slope = std::max(st.max_slope, slope);
            if (slope > 35) steep += area;
        }
    }
    st.area = area_sum;
    if (area_sum > 0) {
        st.mean_y = y_sum / area_sum + t.origin.y;
        st.mean_slope = slope_sum / area_sum;
        st.steep_fraction = steep / area_sum;
    }
    // Roughness: mean absolute height deviation from a coarse grid mean.
    const int g = 16;
    double dev = 0;
    int cnt = 0;
    for (int j = 0; j < g; ++j)
        for (int i = 0; i < g; ++i) {
            const double x = t.min_x + (t.max_x - t.min_x) * (i + 0.5) / g;
            const double z = t.min_z + (t.max_z - t.min_z) * (j + 0.5) / g;
            double h = 0, sl = 0;
            if (sample_terrain(s, t, x, z, h, sl)) {
                dev += std::abs(h - st.mean_y);
                ++cnt;
            }
        }
    st.roughness = cnt ? dev / cnt : 0;
    return st;
}
json terrain_json(Scene& s, const TerrainRef& t) {
    const TerrainStats st = terrain_stats(s, t);
    const Mesh& m = s.meshes[static_cast<size_t>(t.mesh)];
    return {{"terrain", t.name},
            {"vertices", static_cast<int>(m.positions.size())},
            {"faces", static_cast<int>(m.faces.size())},
            {"size_x", t.max_x - t.min_x},
            {"size_z", t.max_z - t.min_z},
            {"min_height", t.min_y},
            {"max_height", t.max_y},
            {"relief", t.max_y - t.min_y},
            {"mean_height", st.mean_y},
            {"surface_area", st.area},
            {"mean_slope_deg", st.mean_slope},
            {"max_slope_deg", st.max_slope},
            {"steep_fraction_over_35deg", st.steep_fraction},
            {"roughness_mad", st.roughness}};
}
double percentile(std::vector<double> v, double q) {
    if (v.empty()) return 0;
    std::sort(v.begin(), v.end());
    const size_t i = static_cast<size_t>(
        clampd(q, 0, 1) * static_cast<double>(v.size() - 1));
    return v[i];
}

}  // namespace
// --- terrain -------------------------------------------------------------

WorldResult terrain_generate_op(Scene& s, const json& op) {
    const std::string name = str(op, "name", "Terrain");
    if (s.find_node(name) >= 0)
        return fail("node '" + name + "' already exists; remove it first");
    const std::string feature = str(op, "feature", "hills");
    if (feature != "hills" && feature != "ridge" && feature != "valley" &&
        feature != "crater" && feature != "plateau" && feature != "dunes")
        return fail("unknown feature '" + feature +
                    "' (hills|ridge|valley|crater|plateau|dunes)");
    std::string err;
    const double size = num(op, "size", 60);
    const int res = static_cast<int>(num(op, "resolution", 64));
    const double amplitude = num(op, "amplitude", 6);
    const double roughness = num(op, "roughness", 0.5);
    const int64_t seed = static_cast<int64_t>(num(op, "seed", 1));
    if (!ranged("size", 4, 2000, size, err) ||
        !ranged("resolution", 8, 256, res, err) ||
        !ranged("amplitude", 0, 500, amplitude, err) ||
        !ranged("roughness", 0, 1, roughness, err))
        return fail(err);
    const int octaves = 2 + static_cast<int>(std::round(roughness * 5));
    const double persistence = 0.35 + roughness * 0.4;
    Mesh mesh;
    mesh.name = name;
    mesh.smooth = true;
    for (int j = 0; j <= res; ++j)
        for (int i = 0; i <= res; ++i) {
            const double u = double(i) / res, v = double(j) / res;
            const double x = (u - 0.5) * size, z = (v - 0.5) * size;
            double h = fbm(seed, u * 6, v * 6, octaves, persistence) - 0.5;
            if (feature == "ridge")
                h = 1.0 - std::abs(2 * fbm(seed, u * 5, v * 5, octaves,
                                           persistence) - 1) - 0.5;
            else if (feature == "valley")
                h = h * 0.6 + std::pow(std::abs(u - 0.5) * 2, 2) * 0.8 - 0.3;
            else if (feature == "crater") {
                const double r = std::hypot(u - 0.5, v - 0.5) * 2;
                h = h * 0.4 + std::exp(-std::pow((r - 0.55) / 0.13, 2)) * 0.9 -
                    std::exp(-std::pow(r / 0.4, 2)) * 0.5;
            } else if (feature == "plateau") {
                const double r = std::hypot(u - 0.5, v - 0.5) * 2;
                h = h * 0.25 + clampd((0.75 - r) / 0.25, 0, 1) * 0.9 - 0.2;
            } else if (feature == "dunes")
                h = std::sin((u * 3 + fbm(seed, u * 3, v * 3, 3, 0.5) * 1.5) *
                             2 * kPi) * 0.35 + h * 0.3;
            // Edge falloff so the world meets its border calmly.
            const double edge = clampd(
                std::min(std::min(u, 1 - u), std::min(v, 1 - v)) / 0.08, 0, 1);
            h *= 0.25 + 0.75 * edge;
            mesh.positions.push_back({static_cast<float>(x),
                                      static_cast<float>(h * amplitude),
                                      static_cast<float>(z)});
        }
    for (int j = 0; j < res; ++j)
        for (int i = 0; i < res; ++i) {
            const uint32_t a = static_cast<uint32_t>(j * (res + 1) + i);
            const uint32_t b = a + 1, c = a + res + 1, d = c + 1;
            mesh.faces.push_back(Face{{a, c, b}});
            mesh.faces.push_back(Face{{b, c, d}});
        }
    mesh.corner_attr.assign(mesh.faces.size() * 3, CornerAttr{});
    for (size_t fi = 0; fi < mesh.faces.size(); ++fi)
        for (size_t k = 0; k < 3; ++k) {
            const Vec3& p = mesh.positions[mesh.faces[fi].v[k]];
            CornerAttr& ca = mesh.corner_attr[fi * 3 + k];
            ca.uv = {p.x / static_cast<float>(size) + 0.5f,
                     p.z / static_cast<float>(size) + 0.5f};
            ca.has_uv = true;
            ca.has_normal = false;
        }
    mesh_sync_render(mesh);
    s.meshes.push_back(std::move(mesh));
    Material mat;
    mat.name = name + "Mat";
    mat.albedo = Vec3{0.42f, 0.50f, 0.34f};
    mat.roughness = 0.95f;
    s.materials.push_back(mat);
    Node n;
    n.type = NodeType::Mesh;
    n.name = name;
    n.mesh = static_cast<int>(s.meshes.size()) - 1;
    n.material = static_cast<int>(s.materials.size()) - 1;
    s.add_node(n);
    TerrainRef t;
    if (!resolve_terrain(s, json{{"terrain", name}}, t, err))
        return fail(err);
    json data = terrain_json(s, t);
    data["feature"] = feature;
    data["seed"] = seed;
    data["resolution"] = res;
    return ok(data, "terrain '" + name + "' generated (" + feature + ")");
}

WorldResult terrain_measure_op(Scene& s, const json& op) {
    TerrainRef t;
    std::string err;
    if (!resolve_terrain(s, op, t, err)) return fail(err);
    return ok(terrain_json(s, t));
}
WorldResult terrain_slope_report_op(Scene& s, const json& op) {
    TerrainRef t;
    std::string err;
    if (!resolve_terrain(s, op, t, err)) return fail(err);
    const TerrainStats st = terrain_stats(s, t);
    json hist = json::object();
    const double edges[] = {0, 10, 20, 30, 45, 60, 90.1};
    for (int b = 0; b < 6; ++b) {
        int cnt = 0;
        for (double sl : st.slopes)
            if (sl >= edges[b] && sl < edges[b + 1]) ++cnt;
        hist[std::to_string(static_cast<int>(edges[b])) + "-" +
             std::to_string(static_cast<int>(edges[b + 1]))] =
            st.slopes.empty() ? 0.0 : double(cnt) / st.slopes.size();
    }
    return ok({{"terrain", t.name},
               {"mean_slope_deg", st.mean_slope},
               {"max_slope_deg", st.max_slope},
               {"p50_slope_deg", percentile(st.slopes, 0.5)},
               {"p90_slope_deg", percentile(st.slopes, 0.9)},
               {"steep_fraction_over_35deg", st.steep_fraction},
               {"walkable_fraction_under_20deg",
                st.slopes.empty()
                    ? 0.0
                    : double(std::count_if(st.slopes.begin(), st.slopes.end(),
                                           [](double v) { return v < 20; })) /
                          st.slopes.size()},
               {"histogram", hist}});
}
WorldResult terrain_elevation_report_op(Scene& s, const json& op) {
    TerrainRef t;
    std::string err;
    if (!resolve_terrain(s, op, t, err)) return fail(err);
    const Mesh& m = s.meshes[static_cast<size_t>(t.mesh)];
    std::vector<double> ys;
    for (const Vec3& p : m.positions) ys.push_back(p.y + t.origin.y);
    const double water = num(op, "water_level", t.min_y + 0.15 * (t.max_y - t.min_y));
    int below = 0;
    for (double y : ys) if (y < water) ++below;
    return ok({{"terrain", t.name},
               {"min_height", t.min_y},
               {"max_height", t.max_y},
               {"relief", t.max_y - t.min_y},
               {"p10_height", percentile(ys, 0.1)},
               {"p50_height", percentile(ys, 0.5)},
               {"p90_height", percentile(ys, 0.9)},
               {"water_level", water},
               {"below_water_fraction",
                ys.empty() ? 0.0 : double(below) / ys.size()}});
}
WorldResult terrain_erosion_report_op(Scene& s, const json& op) {
    TerrainRef t;
    std::string err;
    if (!resolve_terrain(s, op, t, err)) return fail(err);
    const double talus = num(op, "talus_deg", 35);
    if (!ranged("talus_deg", 5, 80, talus, err)) return fail(err);
    const Mesh& m = s.meshes[static_cast<size_t>(t.mesh)];
    std::set<std::pair<uint32_t, uint32_t>> edges;
    for (const Face& f : m.faces)
        for (size_t k = 0; k < f.v.size(); ++k) {
            uint32_t a = f.v[k], b = f.v[(k + 1) % f.v.size()];
            if (a > b) std::swap(a, b);
            edges.insert({a, b});
        }
    int over = 0;
    double excess = 0;
    for (const auto& e : edges) {
        const Vec3 a = m.positions[e.first], b = m.positions[e.second];
        const double run = std::hypot(b.x - a.x, b.z - a.z);
        if (run < 1e-9) continue;
        const double ang = std::atan2(std::abs(b.y - a.y), run) * 180 / kPi;
        if (ang > talus) { ++over; excess += ang - talus; }
    }
    return ok({{"terrain", t.name},
               {"talus_deg", talus},
               {"edges", static_cast<int>(edges.size())},
               {"edges_over_talus", over},
               {"susceptible_fraction",
                edges.empty() ? 0.0 : double(over) / edges.size()},
               {"mean_excess_deg", over ? excess / over : 0.0},
               {"model", "thermal-erosion susceptibility: edge angle past "
                         "talus; not hydraulic erosion"}});
}
WorldResult terrain_water_report_op(Scene& s, const json& op) {
    TerrainRef t;
    std::string err;
    if (!resolve_terrain(s, op, t, err)) return fail(err);
    const int g = static_cast<int>(num(op, "grid", 48));
    if (!ranged("grid", 8, 128, g, err)) return fail(err);
    std::vector<double> h(static_cast<size_t>(g) * g, 1e18);
    for (int j = 0; j < g; ++j)
        for (int i = 0; i < g; ++i) {
            const double x = t.min_x + (t.max_x - t.min_x) * i / (g - 1);
            const double z = t.min_z + (t.max_z - t.min_z) * j / (g - 1);
            double hh = 0, sl = 0;
            if (sample_terrain(s, t, x, z, hh, sl))
                h[static_cast<size_t>(j) * g + i] = hh;
        }
    // D8: each cell drains to its lowest neighbour; accumulate in
    // descending-height order. Sinks are cells with no lower neighbour
    // that are not on the border.
    std::vector<int> order(static_cast<size_t>(g) * g);
    for (size_t i = 0; i < order.size(); ++i) order[i] = static_cast<int>(i);
    std::sort(order.begin(), order.end(),
              [&](int a, int b) { return h[a] > h[b]; });
    std::vector<double> acc(static_cast<size_t>(g) * g, 1.0);
    int sinks = 0, drained_to_border = 0;
    const int dx[8] = {1, -1, 0, 0, 1, 1, -1, -1};
    const int dz[8] = {0, 0, 1, -1, 1, -1, 1, -1};
    for (int idx : order) {
        if (h[idx] > 1e17) continue;
        const int i = idx % g, j = idx / g;
        int best = -1;
        double best_h = h[idx];
        for (int d = 0; d < 8; ++d) {
            const int ni = i + dx[d], nj = j + dz[d];
            if (ni < 0 || nj < 0 || ni >= g || nj >= g) continue;
            const int nidx = nj * g + ni;
            if (h[nidx] < best_h) { best_h = h[nidx]; best = nidx; }
        }
        const bool border = i == 0 || j == 0 || i == g - 1 || j == g - 1;
        if (best < 0) {
            if (!border) ++sinks;
            else drained_to_border += static_cast<int>(acc[idx]);
        } else {
            acc[best] += acc[idx];
        }
    }
    double max_acc = 0;
    for (double a : acc) max_acc = std::max(max_acc, a);
    return ok({{"terrain", t.name},
               {"grid", g},
               {"sinks", sinks},
               {"max_flow_accumulation_cells", max_acc},
               {"channel_cells_over_5pct",
                static_cast<int>(std::count_if(
                    acc.begin(), acc.end(),
                    [&](double a) { return a > 0.05 * g * g; }))},
               {"model", "D8 flow accumulation on sampled grid; moisture "
                         "proxy is separate and stated in scatter rules"}});
}

WorldResult terrain_erode_op(Scene& s, const json& op) {
    TerrainRef t;
    std::string err;
    if (!resolve_terrain(s, op, t, err)) return fail(err);
    const int iterations = static_cast<int>(num(op, "iterations", 20));
    const double talus = num(op, "talus_deg", 35);
    const double rate = num(op, "rate", 0.5);
    if (!ranged("iterations", 1, 500, iterations, err) ||
        !ranged("talus_deg", 5, 80, talus, err) ||
        !ranged("rate", 0.01, 1, rate, err))
        return fail(err);
    const json before = terrain_json(s, t);
    Mesh& m = s.meshes[static_cast<size_t>(t.mesh)];
    std::set<std::pair<uint32_t, uint32_t>> edges;
    for (const Face& f : m.faces)
        for (size_t k = 0; k < f.v.size(); ++k) {
            uint32_t a = f.v[k], b = f.v[(k + 1) % f.v.size()];
            if (a > b) std::swap(a, b);
            edges.insert({a, b});
        }
    const double tan_talus = std::tan(talus * kPi / 180);
    double moved = 0;
    for (int it = 0; it < iterations; ++it) {
        std::vector<double> delta(m.positions.size(), 0);
        for (const auto& e : edges) {
            Vec3& a = m.positions[e.first];
            Vec3& b = m.positions[e.second];
            const double run = std::hypot(b.x - a.x, b.z - a.z);
            if (run < 1e-9) continue;
            const double dh = a.y - b.y;
            const double excess = std::abs(dh) - tan_talus * run;
            if (excess <= 0) continue;
            const double move = 0.5 * excess * rate;
            if (dh > 0) { delta[e.first] -= move; delta[e.second] += move; }
            else { delta[e.first] += move; delta[e.second] -= move; }
            moved += move;
        }
        for (size_t i = 0; i < m.positions.size(); ++i)
            m.positions[i].y += static_cast<float>(delta[i]);
    }
    mesh_sync_render(m);
    TerrainRef t2;
    resolve_terrain(s, json{{"terrain", t.name}}, t2, err);
    return ok({{"terrain", t.name},
               {"iterations", iterations},
               {"material_moved", moved},
               {"before", before},
               {"after", terrain_json(s, t2)}});
}
WorldResult terrain_smooth_op(Scene& s, const json& op) {
    TerrainRef t;
    std::string err;
    if (!resolve_terrain(s, op, t, err)) return fail(err);
    const int iterations = static_cast<int>(num(op, "iterations", 3));
    const double strength = num(op, "strength", 0.5);
    if (!ranged("iterations", 1, 100, iterations, err) ||
        !ranged("strength", 0.01, 1, strength, err))
        return fail(err);
    const json before = terrain_json(s, t);
    Mesh& m = s.meshes[static_cast<size_t>(t.mesh)];
    std::vector<std::vector<uint32_t>> adj(m.positions.size());
    std::set<std::pair<uint32_t, uint32_t>> edges;
    for (const Face& f : m.faces)
        for (size_t k = 0; k < f.v.size(); ++k) {
            uint32_t a = f.v[k], b = f.v[(k + 1) % f.v.size()];
            if (a > b) std::swap(a, b);
            if (edges.insert({a, b}).second) {
                adj[a].push_back(b);
                adj[b].push_back(a);
            }
        }
    for (int it = 0; it < iterations; ++it) {
        std::vector<float> ys(m.positions.size());
        for (size_t i = 0; i < m.positions.size(); ++i) {
            if (adj[i].empty()) { ys[i] = m.positions[i].y; continue; }
            double sum = 0;
            for (uint32_t nb : adj[i]) sum += m.positions[nb].y;
            ys[i] = static_cast<float>(
                m.positions[i].y +
                strength * (sum / adj[i].size() - m.positions[i].y));
        }
        for (size_t i = 0; i < m.positions.size(); ++i)
            m.positions[i].y = ys[i];
    }
    mesh_sync_render(m);
    TerrainRef t2;
    resolve_terrain(s, json{{"terrain", t.name}}, t2, err);
    return ok({{"terrain", t.name},
               {"before", before},
               {"after", terrain_json(s, t2)}});
}
WorldResult terrain_area_op(Scene& s, const json& op, bool flatten) {
    TerrainRef t;
    std::string err;
    if (!resolve_terrain(s, op, t, err)) return fail(err);
    if (!op.contains("center") || !op["center"].is_array() ||
        op["center"].size() < 2)
        return fail("center [x,z] required");
    const double cx = op["center"][0].get<double>();
    const double cz = op["center"][1].get<double>();
    const double radius = num(op, "radius", 8);
    if (!ranged("radius", 0.5, 1000, radius, err)) return fail(err);
    double center_h = 0, sl = 0;
    if (!sample_terrain(s, t, cx, cz, center_h, sl))
        return fail("center is off the terrain");
    const double target = flatten ? num(op, "height", center_h)
                                  : num(op, "amount", 2);
    const json before = terrain_json(s, t);
    Mesh& m = s.meshes[static_cast<size_t>(t.mesh)];
    int touched = 0;
    for (Vec3& p : m.positions) {
        const double d = std::hypot(p.x + t.origin.x - cx,
                                    p.z + t.origin.z - cz);
        if (d > radius) continue;
        const double w = 0.5 + 0.5 * std::cos(kPi * d / radius);
        if (flatten)
            p.y += static_cast<float>(
                w * ((target - t.origin.y) - p.y));
        else
            p.y += static_cast<float>(w * target);
        ++touched;
    }
    mesh_sync_render(m);
    TerrainRef t2;
    resolve_terrain(s, json{{"terrain", t.name}}, t2, err);
    return ok({{"terrain", t.name},
               {"vertices_touched", touched},
               {"before", before},
               {"after", terrain_json(s, t2)}});
}
WorldResult terrain_flatten_area_op(Scene& s, const json& op) {
    return terrain_area_op(s, op, true);
}
WorldResult terrain_raise_area_op(Scene& s, const json& op) {
    return terrain_area_op(s, op, false);
}
// --- scatter -------------------------------------------------------------

WorldResult scatter_apply_op(Scene& s, const json& op) {
    TerrainRef t;
    std::string err;
    if (!resolve_terrain(s, op, t, err)) return fail(err);
    const std::string set = set_of(op);
    const std::string species = str(op, "species", "pine");
    if (!valid_species(species))
        return fail("unknown species '" + species +
                    "' (pine|oak|palm|bush|grass|rock|cactus|dead_tree)");
    const int count = static_cast<int>(num(op, "count", 100));
    const double cluster = num(op, "cluster", 0);
    const double scale_min = num(op, "scale_min", 0.8);
    const double scale_max = num(op, "scale_max", 1.4);
    const int64_t seed = static_cast<int64_t>(num(op, "seed", 1));
    if (!ranged("count", 1, 2000, count, err) ||
        !ranged("cluster", 0, 1, cluster, err) ||
        !ranged("scale_min", 0.05, 20, scale_min, err) ||
        !ranged("scale_max", scale_min, 20, scale_max, err))
        return fail(err);
    const Rules rules = rules_of(op);
    const auto existing = scatter_items(s, set);
    int start_index = 0;
    for (const ScatterItem& it : existing)
        if (it.species == species) ++start_index;
    Rng rng(static_cast<uint64_t>(seed) * 2654435761ULL + 97);
    // Cluster centres for clustered placement.
    std::vector<std::pair<double, double>> centres;
    const int n_centres = std::max(1, count / 12);
    for (int i = 0; i < n_centres; ++i)
        centres.push_back({rng.range(t.min_x, t.max_x),
                           rng.range(t.min_z, t.max_z)});
    std::vector<Vec3> placed;
    for (const ScatterItem& it : existing) placed.push_back(it.pos);
    const int mesh_idx = species_mesh_index(s, species);
    const int mat_idx = species_material_index(s, species);
    int made = 0, attempts = 0;
    const int max_attempts = count * 60;
    while (made < count && attempts < max_attempts) {
        ++attempts;
        double x, z;
        if (cluster > 0 && rng.unit() < cluster) {
            const auto& c = centres[static_cast<size_t>(
                rng.unit() * centres.size()) % centres.size()];
            const double spread = (t.max_x - t.min_x) * 0.06;
            x = c.first + (rng.unit() + rng.unit() - 1) * spread;
            z = c.second + (rng.unit() + rng.unit() - 1) * spread;
        } else {
            x = rng.range(t.min_x, t.max_x);
            z = rng.range(t.min_z, t.max_z);
        }
        double h = 0, slope = 0;
        if (!sample_terrain(s, t, x, z, h, slope)) continue;
        if (slope > rules.max_slope) continue;
        if (h < rules.min_height || h > rules.max_height) continue;
        const double mo = moisture_at(t, x, z, h);
        if (mo < rules.moisture_min || mo > rules.moisture_max) continue;
        bool spaced = true;
        if (rules.min_spacing > 0)
            for (const Vec3& p : placed) {
                const double dx = p.x - x, dz = p.z - z;
                if (dx * dx + dz * dz <
                    rules.min_spacing * rules.min_spacing) {
                    spaced = false;
                    break;
                }
            }
        if (!spaced) continue;
        Node n;
        n.type = NodeType::Mesh;
        n.name = "Scatter_" + set + "_" + species + "_" +
                 std::to_string(start_index + made);
        n.mesh = mesh_idx;
        n.material = mat_idx;
        n.translation = {static_cast<float>(x), static_cast<float>(h),
                         static_cast<float>(z)};
        const double sc = rng.range(scale_min, scale_max);
        n.scale = {static_cast<float>(sc), static_cast<float>(sc),
                   static_cast<float>(sc)};
        n.rotation_deg = {0, static_cast<float>(rng.range(0, 360)), 0};
        s.add_node(n);
        placed.push_back(n.translation);
        ++made;
    }
    json data = conformance(s, t, set, rules);
    data["species"] = species;
    data["placed"] = made;
    data["requested"] = count;
    data["attempts"] = attempts;
    if (made < count)
        data["shortfall_reason"] =
            "rules rejected candidates; placed what conforms, never "
            "forced a violation to reach count";
    return ok(data, "scattered " + std::to_string(made) + " " + species);
}
WorldResult scatter_remove_op(Scene& s, const json& op) {
    const std::string set = set_of(op);
    const std::string species = str(op, "species");
    int removed = 0;
    for (int i = static_cast<int>(s.nodes.size()) - 1; i >= 0; --i) {
        std::string st, sp;
        if (!parse_scatter_name(s.nodes[static_cast<size_t>(i)].name, st, sp))
            continue;
        if (st != set) continue;
        if (!species.empty() && sp != species) continue;
        s.nodes.erase(s.nodes.begin() + i);
        ++removed;
    }
    return ok({{"set", set}, {"removed", removed}});
}
WorldResult scatter_conformance_report_op(Scene& s, const json& op) {
    TerrainRef t;
    std::string err;
    if (!resolve_terrain(s, op, t, err)) return fail(err);
    return ok(conformance(s, t, set_of(op), rules_of(op)));
}
WorldResult scatter_density_report_op(Scene& s, const json& op) {
    TerrainRef t;
    std::string err;
    if (!resolve_terrain(s, op, t, err)) return fail(err);
    const auto items = scatter_items(s, set_of(op));
    const double area = (t.max_x - t.min_x) * (t.max_z - t.min_z);
    std::map<std::string, int> by_species;
    for (const ScatterItem& it : items) by_species[it.species]++;
    json species = json::object();
    for (const auto& kv : by_species)
        species[kv.first] = {{"count", kv.second},
                             {"per_100m2", area > 0 ? kv.second * 100 / area : 0}};
    // Quadrant balance.
    int quad[4] = {0, 0, 0, 0};
    const double mx = (t.min_x + t.max_x) / 2, mz = (t.min_z + t.max_z) / 2;
    for (const ScatterItem& it : items)
        quad[(it.pos.x > mx ? 1 : 0) + (it.pos.z > mz ? 2 : 0)]++;
    return ok({{"set", set_of(op)},
               {"total", static_cast<int>(items.size())},
               {"terrain_area_m2", area},
               {"per_100m2", area > 0 ? items.size() * 100 / area : 0},
               {"by_species", species},
               {"quadrants", {quad[0], quad[1], quad[2], quad[3]}}});
}
WorldResult scatter_spacing_report_op(Scene& s, const json& op) {
    const auto items = scatter_items(s, set_of(op));
    if (items.size() < 2)
        return fail("set '" + set_of(op) + "' has fewer than 2 instances");
    std::vector<double> nn;
    std::string closest_a, closest_b;
    double closest = 1e18;
    for (size_t i = 0; i < items.size(); ++i) {
        double best = 1e18;
        for (size_t j = 0; j < items.size(); ++j) {
            if (i == j) continue;
            const double d = std::hypot(items[i].pos.x - items[j].pos.x,
                                        items[i].pos.z - items[j].pos.z);
            best = std::min(best, d);
            if (d < closest) {
                closest = d;
                closest_a = items[i].name;
                closest_b = items[j].name;
            }
        }
        nn.push_back(best);
    }
    double mean = 0;
    for (double d : nn) mean += d;
    mean /= nn.size();
    double var = 0;
    for (double d : nn) var += (d - mean) * (d - mean);
    const double sd = std::sqrt(var / nn.size());
    return ok({{"set", set_of(op)},
               {"total", static_cast<int>(items.size())},
               {"nearest_neighbour_mean", mean},
               {"nearest_neighbour_p10", percentile(nn, 0.1)},
               {"nearest_neighbour_cv", mean > 0 ? sd / mean : 0},
               {"closest_pair", {closest_a, closest_b}},
               {"closest_distance", closest},
               {"clustering_read",
                mean > 0 && sd / mean > 0.8
                    ? "clustered"
                    : (mean > 0 && sd / mean < 0.35 ? "regular" : "mixed")}});
}
WorldResult scatter_repair_op(Scene& s, const json& op) {
    TerrainRef t;
    std::string err;
    if (!resolve_terrain(s, op, t, err)) return fail(err);
    const std::string set = set_of(op);
    const Rules rules = rules_of(op);
    const json before = conformance(s, t, set, rules);
    Rng rng(static_cast<uint64_t>(num(op, "seed", 7)) * 40503ULL + 11);
    int moved = 0, removed = 0;
    // Iterate by name; node indices shift only on removal.
    std::vector<std::string> names;
    for (const ScatterItem& it : scatter_items(s, set)) names.push_back(it.name);
    for (const std::string& name : names) {
        const int ni = s.find_node(name);
        if (ni < 0) continue;
        const auto items = scatter_items(s, set);
        ScatterItem self;
        bool found = false;
        for (const ScatterItem& it : items)
            if (it.name == name) { self = it; found = true; }
        if (!found) continue;
        if (item_violations(s, t, self, rules, items).empty()) continue;
        bool placed_ok = false;
        for (int attempt = 0; attempt < 400 && !placed_ok; ++attempt) {
            const double x = rng.range(t.min_x, t.max_x);
            const double z = rng.range(t.min_z, t.max_z);
            double h = 0, slope = 0;
            if (!sample_terrain(s, t, x, z, h, slope)) continue;
            ScatterItem cand = self;
            cand.pos = {static_cast<float>(x), static_cast<float>(h),
                        static_cast<float>(z)};
            if (!item_violations(s, t, cand, rules, items).empty()) continue;
            s.nodes[static_cast<size_t>(ni)].translation = cand.pos;
            placed_ok = true;
            ++moved;
        }
        if (!placed_ok) {
            s.nodes.erase(s.nodes.begin() + ni);
            ++removed;
        }
    }
    json data = conformance(s, t, set, rules);
    data["before"] = before;
    data["moved"] = moved;
    data["removed_unplaceable"] = removed;
    return ok(data, "scatter repaired: " + std::to_string(moved) +
                        " moved, " + std::to_string(removed) + " removed");
}
WorldResult scatter_thin_op(Scene& s, const json& op) {
    const std::string set = set_of(op);
    std::string err;
    const double fraction = num(op, "fraction", 0.25);
    if (!ranged("fraction", 0, 1, fraction, err)) return fail(err);
    const auto items = scatter_items(s, set);
    if (items.empty()) return fail("set '" + set + "' is empty");
    // Thin the most crowded first: smallest nearest-neighbour distance.
    std::vector<std::pair<double, std::string>> scored;
    for (size_t i = 0; i < items.size(); ++i) {
        double best = 1e18;
        for (size_t j = 0; j < items.size(); ++j) {
            if (i == j) continue;
            best = std::min(best, double(std::hypot(
                                      items[i].pos.x - items[j].pos.x,
                                      items[i].pos.z - items[j].pos.z)));
        }
        scored.push_back({best, items[i].name});
    }
    std::sort(scored.begin(), scored.end());
    const int target = static_cast<int>(std::round(items.size() * fraction));
    int removed = 0;
    for (int i = 0; i < target && i < static_cast<int>(scored.size()); ++i) {
        const int ni = s.find_node(scored[static_cast<size_t>(i)].second);
        if (ni >= 0) {
            s.nodes.erase(s.nodes.begin() + ni);
            ++removed;
        }
    }
    return ok({{"set", set},
               {"before", static_cast<int>(items.size())},
               {"removed", removed},
               {"after", static_cast<int>(items.size()) - removed},
               {"strategy", "most crowded first (smallest nearest "
                            "neighbour distance)"}});
}

// --- biome ---------------------------------------------------------------

json biome_report(Scene& s, const TerrainRef& t, const std::string& set,
                  const std::string& biome_name, const Biome& b) {
    const auto items = scatter_items(s, set);
    const double area = (t.max_x - t.min_x) * (t.max_z - t.min_z);
    const double density = area > 0 ? items.size() * 100 / area : 0;
    json violations = json::array();
    std::map<std::string, int> by_species;
    int species_bad = 0, palette_bad = 0;
    double palette_dist_sum = 0;
    for (const ScatterItem& it : items) {
        by_species[it.species]++;
        const bool allowed =
            std::find(b.species.begin(), b.species.end(), it.species) !=
            b.species.end();
        if (!allowed) {
            ++species_bad;
            if (violations.size() < 50)
                violations.push_back({{"node", it.name},
                                      {"species", it.species},
                                      {"reason", "species_not_in_biome"}});
        }
        const Node& n = s.nodes[static_cast<size_t>(it.node)];
        if (n.material >= 0 &&
            n.material < static_cast<int>(s.materials.size())) {
            const Vec3 alb = s.materials[static_cast<size_t>(n.material)].albedo;
            double best = 1e18;
            for (const Vec3& p : b.palette)
                best = std::min(best, double(length(alb - p)));
            palette_dist_sum += best;
            if (best > 0.35) ++palette_bad;
        }
    }
    json findings = json::array();
    if (density < b.density_min) findings.push_back("density_below_biome_min");
    if (density > b.density_max) findings.push_back("density_above_biome_max");
    const int total = static_cast<int>(items.size());
    const double score =
        total ? clampd(1.0 - double(species_bad + palette_bad) /
                                 (2.0 * total) -
                           (findings.empty() ? 0 : 0.15),
                       0, 1)
              : 1.0;
    json species = json::object();
    for (const auto& kv : by_species) species[kv.first] = kv.second;
    return {{"biome", biome_name},
            {"set", set},
            {"total", total},
            {"by_species", species},
            {"species_violations", species_bad},
            {"palette_violations", palette_bad},
            {"mean_palette_distance",
             total ? palette_dist_sum / total : 0.0},
            {"density_per_100m2", density},
            {"density_range", {b.density_min, b.density_max}},
            {"findings", findings},
            {"violations", violations},
            {"consistency_score", score}};
}
bool resolve_biome(const json& op, std::string& name, Biome& b,
                   std::string& err) {
    name = str(op, "biome", "forest");
    if (!biome_preset(name, b)) {
        err = "unknown biome '" + name +
              "' (alpine|desert|forest|coast|tundra|swamp)";
        return false;
    }
    return true;
}
WorldResult biome_consistency_report_op(Scene& s, const json& op) {
    TerrainRef t;
    std::string err;
    Biome b;
    std::string name;
    if (!resolve_terrain(s, op, t, err) || !resolve_biome(op, name, b, err))
        return fail(err);
    return ok(biome_report(s, t, set_of(op), name, b));
}
WorldResult biome_palette_report_op(Scene& s, const json& op) {
    std::string err, name;
    Biome b;
    if (!resolve_biome(op, name, b, err)) return fail(err);
    json palette = json::array();
    for (const Vec3& p : b.palette) palette.push_back({p.x, p.y, p.z});
    json species = json::array();
    for (const std::string& sp : b.species) species.push_back(sp);
    json mats = json::array();
    for (const Material& m : s.materials) {
        if (m.name.rfind("SpeciesMat_", 0) != 0) continue;
        double best = 1e18;
        for (const Vec3& p : b.palette)
            best = std::min(best, double(length(m.albedo - p)));
        mats.push_back({{"material", m.name},
                        {"albedo", {m.albedo.x, m.albedo.y, m.albedo.z}},
                        {"nearest_palette_distance", best},
                        {"in_palette", best <= 0.35}});
    }
    return ok({{"biome", name},
               {"allowed_species", species},
               {"palette", palette},
               {"density_range_per_100m2", {b.density_min, b.density_max}},
               {"max_slope_deg", b.max_slope},
               {"species_materials", mats}});
}
WorldResult biome_repair_op(Scene& s, const json& op) {
    TerrainRef t;
    std::string err;
    Biome b;
    std::string name;
    if (!resolve_terrain(s, op, t, err) || !resolve_biome(op, name, b, err))
        return fail(err);
    const std::string set = set_of(op);
    const json before = biome_report(s, t, set, name, b);
    int removed = 0;
    for (int i = static_cast<int>(s.nodes.size()) - 1; i >= 0; --i) {
        std::string st, sp;
        if (!parse_scatter_name(s.nodes[static_cast<size_t>(i)].name, st, sp))
            continue;
        if (st != set) continue;
        if (std::find(b.species.begin(), b.species.end(), sp) ==
            b.species.end()) {
            s.nodes.erase(s.nodes.begin() + i);
            ++removed;
        }
    }
    // Recolour species materials outside the palette to nearest palette.
    int recoloured = 0;
    for (Material& m : s.materials) {
        if (m.name.rfind("SpeciesMat_", 0) != 0) continue;
        double best = 1e18;
        Vec3 nearest = m.albedo;
        for (const Vec3& p : b.palette) {
            const double d = length(m.albedo - p);
            if (d < best) { best = d; nearest = p; }
        }
        if (best > 0.35) {
            m.albedo = nearest;
            ++recoloured;
        }
    }
    json data = biome_report(s, t, set, name, b);
    data["before"] = before;
    data["removed_species_violations"] = removed;
    data["materials_recoloured"] = recoloured;
    return ok(data, "biome repaired for '" + name + "'");
}
// --- paths & landmarks ---------------------------------------------------

struct PathInfo {
    int node = -1, mesh = -1;
    std::string name;
    std::vector<Vec3> centre;  // world centreline points
};
bool resolve_path(Scene& s, const json& op, PathInfo& out, std::string& err) {
    std::string name = str(op, "path", str(op, "target", "Path_Main"));
    int ni = s.find_node(name);
    if (ni < 0)
        for (size_t i = 0; i < s.nodes.size(); ++i)
            if (s.nodes[i].name.rfind("Path_", 0) == 0) {
                ni = static_cast<int>(i);
                break;
            }
    if (ni < 0) { err = "path node '" + name + "' not found"; return false; }
    const Node& n = s.nodes[static_cast<size_t>(ni)];
    if (n.mesh < 0 || n.mesh >= static_cast<int>(s.meshes.size())) {
        err = "path node '" + n.name + "' has no mesh";
        return false;
    }
    out.node = ni;
    out.mesh = n.mesh;
    out.name = n.name;
    const Mesh& m = s.meshes[static_cast<size_t>(n.mesh)];
    // Ribbon vertices are stored in left/right pairs per centreline point.
    for (size_t i = 0; i + 1 < m.positions.size(); i += 2) {
        const Vec3 a = m.positions[i] + n.translation;
        const Vec3 b = m.positions[i + 1] + n.translation;
        out.centre.push_back((a + b) * 0.5f);
    }
    if (out.centre.size() < 2) {
        err = "path '" + n.name + "' has no centreline";
        return false;
    }
    return true;
}
json path_grade_json(const PathInfo& p, double max_grade) {
    double length = 0, worst = 0, rise = 0;
    int over = 0;
    for (size_t i = 1; i < p.centre.size(); ++i) {
        const double run = std::hypot(p.centre[i].x - p.centre[i - 1].x,
                                      p.centre[i].z - p.centre[i - 1].z);
        const double dy = p.centre[i].y - p.centre[i - 1].y;
        length += std::hypot(run, dy);
        rise += std::abs(dy);
        const double grade = run > 1e-9 ? std::abs(dy) / run : 0;
        worst = std::max(worst, grade);
        if (grade > max_grade) ++over;
    }
    const double straight = std::hypot(
        p.centre.back().x - p.centre.front().x,
        p.centre.back().z - p.centre.front().z);
    return {{"path", p.name},
            {"points", static_cast<int>(p.centre.size())},
            {"length", length},
            {"straight_distance", straight},
            {"detour_ratio", straight > 0 ? length / straight : 1.0},
            {"total_rise", rise},
            {"max_grade", worst},
            {"grade_limit", max_grade},
            {"segments_over_limit", over},
            {"within_grade_limit", over == 0},
            {"start", {p.centre.front().x, p.centre.front().y,
                       p.centre.front().z}},
            {"end", {p.centre.back().x, p.centre.back().y,
                     p.centre.back().z}}};
}
WorldResult path_lay_op(Scene& s, const json& op) {
    TerrainRef t;
    std::string err;
    if (!resolve_terrain(s, op, t, err)) return fail(err);
    const std::string name = str(op, "name", "Path_Main");
    if (s.find_node(name) >= 0)
        return fail("node '" + name + "' already exists; remove it first");
    if (!op.contains("from") || !op["from"].is_array() ||
        op["from"].size() < 2 || !op.contains("to") ||
        !op["to"].is_array() || op["to"].size() < 2)
        return fail("from [x,z] and to [x,z] required");
    const double fx = op["from"][0].get<double>();
    const double fz = op["from"][1].get<double>();
    const double tx = op["to"][0].get<double>();
    const double tz = op["to"][1].get<double>();
    const double width = num(op, "width", 2.0);
    const double max_grade = num(op, "max_grade", 0.25);
    const int g = static_cast<int>(num(op, "grid", 72));
    if (!ranged("width", 0.2, 50, width, err) ||
        !ranged("max_grade", 0.01, 2, max_grade, err) ||
        !ranged("grid", 16, 160, g, err))
        return fail(err);
    double fh = 0, th = 0, sl = 0;
    if (!sample_terrain(s, t, fx, fz, fh, sl))
        return fail("from point is off the terrain");
    if (!sample_terrain(s, t, tx, tz, th, sl))
        return fail("to point is off the terrain");
    // A* over sampled grid; cost punishes grade past the limit hard.
    std::vector<double> h(static_cast<size_t>(g) * g, 1e18);
    for (int j = 0; j < g; ++j)
        for (int i = 0; i < g; ++i) {
            const double x = t.min_x + (t.max_x - t.min_x) * i / (g - 1);
            const double z = t.min_z + (t.max_z - t.min_z) * j / (g - 1);
            double hh = 0;
            if (sample_terrain(s, t, x, z, hh, sl))
                h[static_cast<size_t>(j) * g + i] = hh;
        }
    auto cell_of = [&](double x, double z) {
        const int i = static_cast<int>(std::round(
            (x - t.min_x) / (t.max_x - t.min_x) * (g - 1)));
        const int j = static_cast<int>(std::round(
            (z - t.min_z) / (t.max_z - t.min_z) * (g - 1)));
        return std::pair<int, int>{static_cast<int>(clampd(i, 0, g - 1)),
                                   static_cast<int>(clampd(j, 0, g - 1))};
    };
    const auto start = cell_of(fx, fz), goal = cell_of(tx, tz);
    const double cell_x = (t.max_x - t.min_x) / (g - 1);
    const double cell_z = (t.max_z - t.min_z) / (g - 1);
    const int N = g * g;
    std::vector<double> dist(N, 1e18);
    std::vector<int> prev(N, -1);
    std::vector<char> settled(N, 0);
    using NodeCost = std::pair<double, int>;
    std::priority_queue<NodeCost, std::vector<NodeCost>,
                        std::greater<NodeCost>> pq;
    const int s_idx = start.second * g + start.first;
    const int g_idx = goal.second * g + goal.first;
    dist[s_idx] = 0;
    pq.push({0, s_idx});
    const int dx[8] = {1, -1, 0, 0, 1, 1, -1, -1};
    const int dz[8] = {0, 0, 1, -1, 1, -1, 1, -1};
    while (!pq.empty()) {
        const auto [f, idx] = pq.top();
        (void)f;  // f-score; g-score lives in dist[]
        pq.pop();
        if (settled[idx]) continue;
        settled[idx] = 1;
        if (idx == g_idx) break;
        const int i = idx % g, j = idx / g;
        for (int dir = 0; dir < 8; ++dir) {
            const int ni = i + dx[dir], nj = j + dz[dir];
            if (ni < 0 || nj < 0 || ni >= g || nj >= g) continue;
            const int nidx = nj * g + ni;
            if (h[nidx] > 1e17) continue;
            const double run = std::hypot(dx[dir] * cell_x, dz[dir] * cell_z);
            const double grade = std::abs(h[nidx] - h[idx]) / run;
            double cost = run * (1 + 4 * grade);
            if (grade > max_grade)
                cost += run * 40 * (grade - max_grade);
            if (dist[idx] + cost < dist[nidx]) {
                dist[nidx] = dist[idx] + cost;
                prev[nidx] = idx;
                const double heur = std::hypot((goal.first - ni) * cell_x,
                                               (goal.second - nj) * cell_z);
                pq.push({dist[nidx] + heur, nidx});
            }
        }
    }
    if (dist[g_idx] > 1e17)
        return fail("no path found across the terrain grid");
    std::vector<std::pair<double, double>> pts;
    for (int idx = g_idx; idx >= 0; idx = prev[idx]) {
        const int i = idx % g, j = idx / g;
        pts.push_back({t.min_x + (t.max_x - t.min_x) * i / (g - 1),
                       t.min_z + (t.max_z - t.min_z) * j / (g - 1)});
        if (idx == s_idx) break;
    }
    std::reverse(pts.begin(), pts.end());
    pts.front() = {fx, fz};
    pts.back() = {tx, tz};
    // Centreline smoothing (XZ), heights resampled from terrain.
    for (int pass = 0; pass < 2; ++pass) {
        std::vector<std::pair<double, double>> sm = pts;
        for (size_t i = 1; i + 1 < pts.size(); ++i) {
            sm[i].first = (pts[i - 1].first + 2 * pts[i].first +
                           pts[i + 1].first) / 4;
            sm[i].second = (pts[i - 1].second + 2 * pts[i].second +
                            pts[i + 1].second) / 4;
        }
        pts = sm;
    }
    Mesh mesh;
    mesh.name = name;
    const double lift = num(op, "lift", 0.05);
    for (size_t i = 0; i < pts.size(); ++i) {
        const size_t a = i ? i - 1 : i;
        const size_t b = i + 1 < pts.size() ? i + 1 : i;
        double dirx = pts[b].first - pts[a].first;
        double dirz = pts[b].second - pts[a].second;
        const double dl = std::hypot(dirx, dirz);
        if (dl > 0) { dirx /= dl; dirz /= dl; }
        const double px = -dirz * width / 2, pz = dirx * width / 2;
        for (int side = -1; side <= 1; side += 2) {
            const double x = pts[i].first + side * px;
            const double z = pts[i].second + side * pz;
            double hh = 0;
            if (!sample_terrain(s, t, x, z, hh, sl))
                sample_terrain(s, t, pts[i].first, pts[i].second, hh, sl);
            mesh.positions.push_back({static_cast<float>(x),
                                      static_cast<float>(hh + lift),
                                      static_cast<float>(z)});
        }
    }
    for (size_t i = 0; i + 1 < pts.size(); ++i) {
        const uint32_t a = static_cast<uint32_t>(2 * i);
        mesh.faces.push_back(Face{{a, a + 2, a + 1}});
        mesh.faces.push_back(Face{{a + 1, a + 2, a + 3}});
    }
    mesh.corner_attr.assign(mesh.faces.size() * 3, CornerAttr{});
    for (size_t fi = 0; fi < mesh.faces.size(); ++fi)
        for (size_t k = 0; k < 3; ++k) {
            const Vec3& p = mesh.positions[mesh.faces[fi].v[k]];
            CornerAttr& ca = mesh.corner_attr[fi * 3 + k];
            ca.uv = {p.x * 0.1f, p.z * 0.1f};
            ca.has_uv = true;
            ca.has_normal = false;
        }
    mesh_sync_render(mesh);
    s.meshes.push_back(std::move(mesh));
    Material mat;
    mat.name = name + "Mat";
    mat.albedo = Vec3{0.55f, 0.48f, 0.38f};
    mat.roughness = 1.0f;
    s.materials.push_back(mat);
    Node n;
    n.type = NodeType::Mesh;
    n.name = name;
    n.mesh = static_cast<int>(s.meshes.size()) - 1;
    n.material = static_cast<int>(s.materials.size()) - 1;
    s.add_node(n);
    PathInfo p;
    if (!resolve_path(s, json{{"path", name}}, p, err)) return fail(err);
    json data = path_grade_json(p, max_grade);
    data["terrain"] = t.name;
    data["width"] = width;
    data["model"] = "A* over sampled grid, grade past limit penalized "
                    "40x; grade measured on the built ribbon";
    return ok(data, "path '" + name + "' laid");
}
WorldResult path_grade_report_op(Scene& s, const json& op) {
    PathInfo p;
    std::string err;
    if (!resolve_path(s, op, p, err)) return fail(err);
    return ok(path_grade_json(p, num(op, "max_grade", 0.25)));
}
WorldResult path_grade_repair_op(Scene& s, const json& op) {
    PathInfo p;
    std::string err;
    if (!resolve_path(s, op, p, err)) return fail(err);
    const double max_grade = num(op, "max_grade", 0.25);
    if (!ranged("max_grade", 0.01, 2, max_grade, err)) return fail(err);
    const json before = path_grade_json(p, max_grade);
    Mesh& m = s.meshes[static_cast<size_t>(p.mesh)];
    const Node& node = s.nodes[static_cast<size_t>(p.node)];
    // Grade-limit centreline heights iteratively (forward/backward
    // clamping), then shift each ribbon pair by the centre delta.
    std::vector<double> ys;
    for (const Vec3& c : p.centre) ys.push_back(c.y);
    for (int pass = 0; pass < 60; ++pass) {
        bool changed = false;
        for (size_t i = 1; i < ys.size(); ++i) {
            const double run = std::hypot(p.centre[i].x - p.centre[i - 1].x,
                                          p.centre[i].z - p.centre[i - 1].z);
            const double allowed = max_grade * 0.999 * run;
            if (ys[i] - ys[i - 1] > allowed) {
                ys[i] = ys[i - 1] + allowed;
                changed = true;
            } else if (ys[i - 1] - ys[i] > allowed) {
                ys[i] = ys[i - 1] - allowed;
                changed = true;
            }
        }
        for (size_t i = ys.size() - 1; i-- > 0;) {
            const double run = std::hypot(p.centre[i + 1].x - p.centre[i].x,
                                          p.centre[i + 1].z - p.centre[i].z);
            const double allowed = max_grade * 0.999 * run;
            if (ys[i] - ys[i + 1] > allowed) {
                ys[i] = ys[i + 1] + allowed;
                changed = true;
            } else if (ys[i + 1] - ys[i] > allowed) {
                ys[i] = ys[i + 1] - allowed;
                changed = true;
            }
        }
        if (!changed) break;
    }
    double max_dev = 0;
    for (size_t i = 0; i < ys.size(); ++i) {
        const double delta = ys[i] - p.centre[i].y;
        max_dev = std::max(max_dev, std::abs(delta));
        m.positions[2 * i].y += static_cast<float>(delta);
        m.positions[2 * i + 1].y += static_cast<float>(delta);
    }
    (void)node;
    mesh_sync_render(m);
    PathInfo p2;
    resolve_path(s, json{{"path", p.name}}, p2, err);
    json data = path_grade_json(p2, max_grade);
    data["before"] = before;
    data["max_height_deviation_from_terrain"] = max_dev;
    data["model"] = "centreline grade-limited; deviation from terrain "
                    "reported, cut/fill is the honest cost";
    return ok(data, "path grade repaired");
}
WorldResult path_connectivity_report_op(Scene& s, const json& op) {
    const double tol = num(op, "tolerance", 6.0);
    struct End { std::string name; Vec3 pos; };
    std::vector<End> ends;
    json paths = json::array();
    for (size_t i = 0; i < s.nodes.size(); ++i) {
        if (s.nodes[i].name.rfind("Path_", 0) != 0) continue;
        PathInfo p;
        std::string err;
        if (!resolve_path(s, json{{"path", s.nodes[i].name}}, p, err))
            continue;
        paths.push_back(p.name);
        ends.push_back({p.name + ":start", p.centre.front()});
        ends.push_back({p.name + ":end", p.centre.back()});
    }
    json landmarks = json::array();
    for (const Node& n : s.nodes)
        if (n.name.rfind("Landmark_", 0) == 0) {
            landmarks.push_back(n.name);
            ends.push_back({n.name, n.translation});
        }
    if (ends.empty())
        return fail("no paths or landmarks in scene");
    // Union-find over endpoints within tolerance (XZ).
    std::vector<int> parent(ends.size());
    for (size_t i = 0; i < ends.size(); ++i) parent[i] = static_cast<int>(i);
    std::function<int(int)> find = [&](int a) {
        return parent[a] == a ? a : parent[a] = find(parent[a]);
    };
    for (size_t i = 0; i < ends.size(); ++i)
        for (size_t j = i + 1; j < ends.size(); ++j) {
            const double d = std::hypot(ends[i].pos.x - ends[j].pos.x,
                                        ends[i].pos.z - ends[j].pos.z);
            if (d <= tol) parent[find(static_cast<int>(i))] =
                              find(static_cast<int>(j));
        }
    std::map<int, json> comps;
    for (size_t i = 0; i < ends.size(); ++i)
        comps[find(static_cast<int>(i))].push_back(ends[i].name);
    json components = json::array();
    for (const auto& kv : comps) components.push_back(kv.second);
    return ok({{"paths", paths},
               {"landmarks", landmarks},
               {"tolerance", tol},
               {"components", components},
               {"component_count", static_cast<int>(components.size())},
               {"fully_connected", components.size() == 1}});
}
WorldResult landmark_place_op(Scene& s, const json& op) {
    TerrainRef t;
    std::string err;
    if (!resolve_terrain(s, op, t, err)) return fail(err);
    const std::string kind = str(op, "kind", "tower");
    if (kind != "tower" && kind != "arch" && kind != "obelisk" &&
        kind != "shrine")
        return fail("unknown landmark kind '" + kind +
                    "' (tower|arch|obelisk|shrine)");
    const std::string name = "Landmark_" + str(op, "name", kind);
    if (s.find_node(name) >= 0)
        return fail("node '" + name + "' already exists");
    if (!op.contains("at") || !op["at"].is_array() || op["at"].size() < 2)
        return fail("at [x,z] required");
    const double x = op["at"][0].get<double>();
    const double z = op["at"][1].get<double>();
    const double height = num(op, "height", 8);
    if (!ranged("height", 0.5, 200, height, err)) return fail(err);
    double h = 0, sl = 0;
    if (!sample_terrain(s, t, x, z, h, sl))
        return fail("landmark position is off the terrain");
    Mesh mesh;
    mesh.name = name;
    if (kind == "tower") {
        add_cylinder(mesh, 0, 0, 0, height * 0.16, height * 0.8, 10);
        add_cone(mesh, 0, height * 0.8, 0, height * 0.22, height * 0.3, 10);
    } else if (kind == "arch") {
        add_cylinder(mesh, -height * 0.3, 0, 0, height * 0.08, height * 0.8, 8);
        add_cylinder(mesh, height * 0.3, 0, 0, height * 0.08, height * 0.8, 8);
        add_cylinder(mesh, 0, height * 0.8, 0, height * 0.09, height * 0.2, 8);
    } else if (kind == "obelisk") {
        add_cone(mesh, 0, 0, 0, height * 0.14, height, 4);
    } else {
        add_cylinder(mesh, 0, 0, 0, height * 0.35, height * 0.25, 8);
        add_cone(mesh, 0, height * 0.25, 0, height * 0.45, height * 0.55, 8);
    }
    mesh_sync_render(mesh);
    s.meshes.push_back(std::move(mesh));
    Material mat;
    mat.name = name + "Mat";
    mat.albedo = Vec3{0.72f, 0.68f, 0.60f};
    mat.roughness = 0.85f;
    s.materials.push_back(mat);
    Node n;
    n.type = NodeType::Mesh;
    n.name = name;
    n.mesh = static_cast<int>(s.meshes.size()) - 1;
    n.material = static_cast<int>(s.materials.size()) - 1;
    n.translation = {static_cast<float>(x), static_cast<float>(h),
                     static_cast<float>(z)};
    s.add_node(n);
    return ok({{"landmark", name},
               {"kind", kind},
               {"at", {x, h, z}},
               {"height", height},
               {"terrain_slope_deg", sl}});
}
WorldResult landmark_remove_op(Scene& s, const json& op) {
    const std::string name = "Landmark_" + str(op, "name");
    const int ni = s.find_node(name);
    if (ni < 0) return fail("landmark '" + name + "' not found");
    s.nodes.erase(s.nodes.begin() + ni);
    return ok({{"removed", name}});
}

// --- world composition / audit / gate ------------------------------------

std::vector<const Node*> landmarks_of(Scene& s) {
    std::vector<const Node*> out;
    for (const Node& n : s.nodes)
        if (n.name.rfind("Landmark_", 0) == 0) out.push_back(&n);
    return out;
}
WorldResult world_composition_report_op(Scene& s, const json& op) {
    TerrainRef t;
    std::string err;
    if (!resolve_terrain(s, op, t, err)) return fail(err);
    const auto items = scatter_items(s, set_of(op));
    const auto marks = landmarks_of(s);
    double cx = 0, cz = 0;
    for (const ScatterItem& it : items) { cx += it.pos.x; cz += it.pos.z; }
    if (!items.empty()) { cx /= items.size(); cz /= items.size(); }
    const double mx = (t.min_x + t.max_x) / 2, mz = (t.min_z + t.max_z) / 2;
    const double diag = std::hypot(t.max_x - t.min_x, t.max_z - t.min_z);
    json hierarchy = json::array();
    std::vector<std::pair<double, std::string>> heights;
    for (const Node* n : marks) {
        double top = n->translation.y;
        if (n->mesh >= 0 && n->mesh < static_cast<int>(s.meshes.size()))
            for (const Vec3& p : s.meshes[static_cast<size_t>(n->mesh)].positions)
                top = std::max(top, double(p.y) + n->translation.y);
        heights.push_back({top - t.min_y, n->name});
    }
    std::sort(heights.rbegin(), heights.rend());
    for (const auto& kv : heights)
        hierarchy.push_back({{"landmark", kv.second},
                             {"height_above_terrain_min", kv.first}});
    json findings = json::array();
    if (marks.empty()) findings.push_back("no_landmark_focal_point");
    if (items.empty()) findings.push_back("no_scatter");
    const double balance = diag > 0 && !items.empty()
        ? std::hypot(cx - mx, cz - mz) / diag : 0;
    if (balance > 0.25) findings.push_back("scatter_centroid_off_centre");
    return ok({{"terrain", t.name},
               {"scatter_total", static_cast<int>(items.size())},
               {"landmarks", static_cast<int>(marks.size())},
               {"focal_hierarchy", hierarchy},
               {"scatter_centroid", {cx, cz}},
               {"balance_offset_fraction", balance},
               {"findings", findings}});
}
WorldResult world_sightline_report_op(Scene& s, const json& op) {
    TerrainRef t;
    std::string err;
    if (!resolve_terrain(s, op, t, err)) return fail(err);
    if (!op.contains("from") || !op["from"].is_array() ||
        op["from"].size() < 2)
        return fail("from [x,z] required (eye height sampled from terrain "
                    "+ eye_height)");
    const double fx = op["from"][0].get<double>();
    const double fz = op["from"][1].get<double>();
    const double eye = num(op, "eye_height", 1.7);
    double fh = 0, sl = 0;
    if (!sample_terrain(s, t, fx, fz, fh, sl))
        return fail("from point is off the terrain");
    const double eye_y = fh + eye;
    json lines = json::array();
    int visible = 0;
    for (const Node* n : landmarks_of(s)) {
        double top = n->translation.y;
        if (n->mesh >= 0 && n->mesh < static_cast<int>(s.meshes.size()))
            for (const Vec3& p : s.meshes[static_cast<size_t>(n->mesh)].positions)
                top = std::max(top, double(p.y) + n->translation.y);
        const double dist = std::hypot(n->translation.x - fx,
                                       n->translation.z - fz);
        double clearance = 1e18;
        const int steps = 64;
        for (int i = 1; i < steps; ++i) {
            const double u = double(i) / steps;
            const double x = fx + (n->translation.x - fx) * u;
            const double z = fz + (n->translation.z - fz) * u;
            double h = 0;
            if (!sample_terrain(s, t, x, z, h, sl)) continue;
            const double ray_y = eye_y + (top - eye_y) * u;
            clearance = std::min(clearance, ray_y - h);
        }
        const bool vis = clearance > 0;
        if (vis) ++visible;
        lines.push_back({{"landmark", n->name},
                         {"distance", dist},
                         {"top_height", top},
                         {"min_clearance", clearance},
                         {"visible", vis}});
    }
    return ok({{"from", {fx, eye_y, fz}},
               {"sightlines", lines},
               {"visible_landmarks", visible},
               {"total_landmarks", static_cast<int>(lines.size())},
               {"model", "terrain occlusion sampled along eye-to-top ray; "
                         "scatter occlusion not modelled"}});
}
WorldResult world_scale_report_op(Scene& s, const json& op) {
    TerrainRef t;
    std::string err;
    if (!resolve_terrain(s, op, t, err)) return fail(err);
    const auto items = scatter_items(s, set_of(op));
    std::map<std::string, std::vector<double>> by_species;
    for (const ScatterItem& it : items) by_species[it.species].push_back(it.scale);
    json species = json::object();
    json findings = json::array();
    for (const auto& kv : by_species) {
        double mean = 0;
        for (double v : kv.second) mean += v;
        mean /= kv.second.size();
        double var = 0;
        for (double v : kv.second) var += (v - mean) * (v - mean);
        const double cv = mean > 0
            ? std::sqrt(var / kv.second.size()) / mean : 0;
        species[kv.first] = {{"count", static_cast<int>(kv.second.size())},
                             {"mean_scale", mean},
                             {"scale_cv", cv}};
        if (cv > 0.6) findings.push_back("scale_variance_high:" + kv.first);
    }
    const double relief = t.max_y - t.min_y;
    double tallest = 0;
    for (const Node* n : landmarks_of(s))
        if (n->mesh >= 0 && n->mesh < static_cast<int>(s.meshes.size()))
            for (const Vec3& p : s.meshes[static_cast<size_t>(n->mesh)].positions)
                tallest = std::max(tallest, double(p.y));
    if (relief > 0 && tallest > relief)
        findings.push_back("landmark_taller_than_terrain_relief");
    return ok({{"terrain", t.name},
               {"terrain_relief", relief},
               {"tallest_landmark", tallest},
               {"by_species", species},
               {"findings", findings}});
}
WorldResult world_compare_op(Scene& s, const json& op) {
    TerrainRef a, b;
    std::string err;
    json opa = op, opb = op;
    opa["terrain"] = str(op, "terrain", "Terrain");
    opb["terrain"] = str(op, "other", "");
    if (str(op, "other").empty())
        return fail("other terrain name required");
    if (!resolve_terrain(s, opa, a, err) ||
        !resolve_terrain(s, opb, b, err))
        return fail(err);
    const json ja = terrain_json(s, a), jb = terrain_json(s, b);
    return ok({{"a", ja},
               {"b", jb},
               {"relief_delta", jb["relief"].get<double>() -
                                    ja["relief"].get<double>()},
               {"mean_slope_delta", jb["mean_slope_deg"].get<double>() -
                                        ja["mean_slope_deg"].get<double>()},
               {"roughness_delta", jb["roughness_mad"].get<double>() -
                                       ja["roughness_mad"].get<double>()}});
}
json world_audit_json(Scene& s, const json& op, std::string& err) {
    TerrainRef t;
    if (!resolve_terrain(s, op, t, err)) return json();
    const std::string set = set_of(op);
    Rules rules = rules_of(op);
    Biome b;
    std::string biome_name;
    const bool has_biome = op.contains("biome");
    if (has_biome) {
        if (!resolve_biome(op, biome_name, b, err)) return json();
        if (!op.contains("max_slope_deg")) rules.max_slope = b.max_slope;
    }
    json conf = conformance(s, t, set, rules);
    json out = {{"terrain", terrain_json(s, t)},
                {"scatter", conf}};
    double score = conf["conformance"].get<double>();
    int parts = 1;
    if (has_biome) {
        json bio = biome_report(s, t, set, biome_name, b);
        score += bio["consistency_score"].get<double>();
        ++parts;
        out["biome"] = bio;
    }
    PathInfo p;
    std::string perr;
    if (resolve_path(s, op, p, perr)) {
        json grade = path_grade_json(p, num(op, "max_grade", 0.25));
        score += grade["within_grade_limit"].get<bool>() ? 1.0 : 0.4;
        ++parts;
        out["path"] = grade;
    }
    out["world_score"] = score / parts;
    return out;
}
WorldResult world_audit_op(Scene& s, const json& op) {
    std::string err;
    json data = world_audit_json(s, op, err);
    if (data.is_null()) return fail(err);
    return ok(data);
}
WorldResult world_gate_op(Scene& s, const json& op) {
    std::string err;
    json data = world_audit_json(s, op, err);
    if (data.is_null()) return fail(err);
    const double min_score = num(op, "min_score", 0.9);
    const double score = data["world_score"].get<double>();
    data["min_score"] = min_score;
    const bool pass = score >= min_score;
    data["pass"] = pass;
    return ok(data, pass ? "world gate pass" : "world gate FAIL");
}
WorldResult world_preset_apply_op(Scene& s, const json& op) {
    const std::string preset = str(op, "preset", str(op, "biome", "forest"));
    Biome b;
    if (!biome_preset(preset, b))
        return fail("unknown preset '" + preset +
                    "' (alpine|desert|forest|coast|tundra|swamp)");
    const std::string set = set_of(op);
    const int64_t seed = static_cast<int64_t>(num(op, "seed", 1));
    json steps = json::array();
    if (s.find_node("Terrain") < 0) {
        json top = {{"op", "terrain_generate"},
                    {"name", "Terrain"},
                    {"seed", seed},
                    {"size", num(op, "size", 60)},
                    {"amplitude", preset == "alpine" ? 14.0
                                    : preset == "desert" ? 4.0 : 7.0},
                    {"feature", preset == "desert" ? "dunes"
                                : preset == "coast" ? "valley" : "hills"},
                    {"roughness", preset == "alpine" ? 0.8 : 0.5}};
        WorldResult r = terrain_generate_op(s, top);
        if (!r.ok) return r;
        steps.push_back({{"step", "terrain"}, {"data", r.data}});
    }
    const int per_species = static_cast<int>(num(op, "per_species", 60));
    for (size_t i = 0; i < b.species.size(); ++i) {
        json sop = {{"op", "scatter_apply"},
                    {"set", set},
                    {"species", b.species[i]},
                    {"count", per_species},
                    {"seed", seed + static_cast<int64_t>(i) * 13},
                    {"max_slope_deg", b.max_slope},
                    {"min_spacing", num(op, "min_spacing", 1.2)},
                    {"cluster", 0.5}};
        WorldResult r = scatter_apply_op(s, sop);
        if (!r.ok) return r;
        steps.push_back({{"step", "scatter:" + b.species[i]},
                         {"placed", r.data["placed"]}});
    }
    TerrainRef t;
    std::string err;
    if (!resolve_terrain(s, op, t, err)) return fail(err);
    if (s.find_node("Landmark_" + preset) < 0) {
        json lop = {{"op", "landmark_place"},
                    {"name", preset},
                    {"kind", preset == "desert" ? "obelisk" : "tower"},
                    {"at", {(t.min_x + t.max_x) / 2 + 6,
                            (t.min_z + t.max_z) / 2 - 4}},
                    {"height", 9}};
        WorldResult r = landmark_place_op(s, lop);
        if (r.ok) steps.push_back({{"step", "landmark"}, {"data", r.data}});
    }
    if (s.find_node("Path_Main") < 0) {
        json pop = {{"op", "path_lay"},
                    {"name", "Path_Main"},
                    {"from", {t.min_x + 3, (t.min_z + t.max_z) / 2}},
                    {"to", {t.max_x - 3, (t.min_z + t.max_z) / 2}},
                    {"max_grade", num(op, "max_grade", 0.25)}};
        WorldResult r = path_lay_op(s, pop);
        if (r.ok) steps.push_back({{"step", "path"}, {"data", r.data}});
    }
    json audit_op = op;
    audit_op["biome"] = preset;
    json audit = world_audit_json(s, audit_op, err);
    return ok({{"preset", preset}, {"steps", steps}, {"audit", audit}},
              "world preset '" + preset + "' applied");
}
WorldResult world_repair_pass_op(Scene& s, const json& op) {
    std::string err;
    json before = world_audit_json(s, op, err);
    if (before.is_null()) return fail(err);
    json actions = json::array();
    {
        WorldResult r = scatter_repair_op(s, op);
        if (r.ok) actions.push_back({{"action", "scatter_repair"},
                                     {"moved", r.data["moved"]},
                                     {"removed", r.data["removed_unplaceable"]}});
    }
    if (op.contains("biome")) {
        WorldResult r = biome_repair_op(s, op);
        if (r.ok) actions.push_back(
            {{"action", "biome_repair"},
             {"removed", r.data["removed_species_violations"]},
             {"recoloured", r.data["materials_recoloured"]}});
    }
    {
        PathInfo p;
        std::string perr;
        if (resolve_path(s, op, p, perr)) {
            json grade = path_grade_json(p, num(op, "max_grade", 0.25));
            if (!grade["within_grade_limit"].get<bool>()) {
                WorldResult r = path_grade_repair_op(s, op);
                if (r.ok) actions.push_back({{"action", "path_grade_repair"},
                                             {"max_grade_after",
                                              r.data["max_grade"]}});
            }
        }
    }
    json after = world_audit_json(s, op, err);
    return ok({{"before", before}, {"actions", actions}, {"after", after}},
              "world repair pass complete");
}

}  // namespace kiln
