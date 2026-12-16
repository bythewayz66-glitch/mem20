#include "vegetation.hpp"

#include "scene.hpp"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <map>
#include <set>
#include <utility>

namespace kiln {
namespace {

using nlohmann::json;

VegetationResult fail(const std::string& m) {
    VegetationResult r;
    r.ok = false;
    r.message = m;
    return r;
}
VegetationResult ok(json data, const std::string& m = "") {
    VegetationResult r;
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
std::string lower(std::string s) {
    for (char& c : s)
        if (c >= 'A' && c <= 'Z') c = static_cast<char>(c - 'A' + 'a');
    return s;
}
Vec3 vec3_of(const json& op, const char* k, Vec3 d) {
    if (!op.contains(k) || !op[k].is_array() || op[k].size() < 3) return d;
    return Vec3{static_cast<float>(op[k][0].get<double>()),
                static_cast<float>(op[k][1].get<double>()),
                static_cast<float>(op[k][2].get<double>())};
}
json vec3_json(Vec3 v) { return json::array({v.x, v.y, v.z}); }
const double kPi = 3.141592653589793;
double rad(double deg) { return deg * kPi / 180.0; }
double deg(double r) { return r * 180.0 / kPi; }
double vlen(Vec3 v) { return std::sqrt(static_cast<double>(dot(v, v))); }
Vec3 vnorm(Vec3 v) {
    double l = vlen(v);
    return l > 1e-12 ? v / static_cast<float>(l) : Vec3{0, 1, 0};
}
double angle_between_deg(Vec3 a, Vec3 b) {
    double c = clampd(dot(vnorm(a), vnorm(b)), -1.0, 1.0);
    return deg(std::acos(c));
}

// --- declared species model --------------------------------------------------
// Stated constants, not botanical measurements: branch_angle_deg
// is the species' typical child-branch divergence from its
// parent, phyllotaxis_deg the azimuth step between siblings
// (137.5 golden-angle spiral for most, 180 opposite for vine),
// taper/length_ratio shape the recursion, water_need is the
// moisture optimum on a 0..1 declared scale, max_height and
// growth_rate give the height curve h = max*(1-exp(-rate*age)),
// root_ratio is expected root spread over canopy radius,
// leaf_density is estimated leaves per metre of terminal branch,
// shade_tolerance (v8 slice 2, declared) is the fraction of the
// sky hemisphere the species can lose and still grow at full
// rate: light_factor = clamp(sky / (1 - shade_tolerance)).
struct SpeciesDef {
    const char* name;
    const char* leaf_type;  // deciduous | evergreen | succulent
    double branch_angle_deg;
    double phyllotaxis_deg;
    double taper;
    double length_ratio;
    double water_need;
    double max_height;
    double growth_rate;
    double root_ratio;
    double leaf_density;
    double shade_tolerance;
    const char* biomes;  // comma-separated allowed biomes
};
const SpeciesDef kSpecies[] = {
    {"oak", "deciduous", 45, 137.5, 0.72, 0.78, 0.55, 18, 0.08, 0.9, 220, 0.35,
     "temperate,forest,meadow"},
    {"pine", "evergreen", 55, 137.5, 0.68, 0.72, 0.40, 24, 0.07, 0.8, 400, 0.15,
     "boreal,mountain,temperate,forest"},
    {"birch", "deciduous", 40, 137.5, 0.70, 0.80, 0.60, 16, 0.10, 0.85, 260, 0.20,
     "boreal,temperate,forest"},
    {"willow", "deciduous", 35, 137.5, 0.74, 0.82, 0.85, 14, 0.11, 1.0, 300, 0.30,
     "wetland,riverbank,temperate"},
    {"palm", "evergreen", 65, 137.5, 0.60, 0.65, 0.65, 20, 0.09, 0.7, 90, 0.10,
     "tropical,coastal"},
    {"cactus", "succulent", 30, 137.5, 0.80, 0.60, 0.15, 6, 0.05, 1.4, 0, 0.05,
     "desert"},
    {"shrub", "deciduous", 50, 137.5, 0.75, 0.75, 0.50, 3, 0.16, 1.1, 350, 0.50,
     "temperate,meadow,forest,coastal"},
    {"vine", "deciduous", 60, 180.0, 0.78, 0.85, 0.60, 8, 0.14, 0.6, 180, 0.55,
     "forest,temperate,tropical"},
};
const SpeciesDef* species_def(const std::string& name) {
    const std::string n = lower(name);
    for (const auto& s : kSpecies)
        if (n == s.name) return &s;
    return nullptr;
}
std::string species_names() {
    std::string s;
    for (const auto& sp : kSpecies) {
        if (!s.empty()) s += ", ";
        s += sp.name;
    }
    return s;
}
std::vector<std::string> split_csv(const std::string& s) {
    std::vector<std::string> out;
    size_t i = 0;
    while (i < s.size()) {
        size_t j = s.find(',', i);
        if (j == std::string::npos) j = s.size();
        out.push_back(s.substr(i, j - i));
        i = j + 1;
    }
    return out;
}
bool biome_allowed(const SpeciesDef& sp, const std::string& biome) {
    for (const auto& b : split_csv(sp.biomes))
        if (b == lower(biome)) return true;
    return false;
}
bool known_biome(const std::string& biome) {
    static const char* kBiomes[] = {"temperate", "forest", "meadow",
                                    "boreal",    "mountain", "wetland",
                                    "riverbank", "tropical", "coastal",
                                    "desert"};
    for (const char* b : kBiomes)
        if (lower(biome) == b) return true;
    return false;
}
bool known_season(const std::string& season) {
    const std::string s = lower(season);
    return s == "spring" || s == "summer" || s == "autumn" || s == "winter";
}
// Declared seasonal leaf-fraction table per leaf type.
double leaf_fraction(const SpeciesDef& sp, const std::string& season) {
    const std::string s = lower(season);
    const std::string t = sp.leaf_type;
    if (t == "succulent") return 1.0;
    if (t == "evergreen") {
        if (s == "spring") return 0.9;
        if (s == "summer") return 1.0;
        if (s == "autumn") return 0.95;
        return 0.85;
    }
    if (s == "spring") return 0.6;
    if (s == "summer") return 1.0;
    if (s == "autumn") return 0.45;
    return 0.0;
}
std::string season_colour(const SpeciesDef& sp, const std::string& season) {
    const std::string s = lower(season);
    if (std::string(sp.leaf_type) == "succulent") return "green";
    if (std::string(sp.leaf_type) == "evergreen") return "dark_green";
    if (s == "spring") return "fresh_green";
    if (s == "summer") return "green";
    if (s == "autumn") return "amber";
    return "bare";
}
double expected_height(const SpeciesDef& sp, double age_years) {
    return sp.max_height * (1.0 - std::exp(-sp.growth_rate * age_years));
}
double wilt_index(const SpeciesDef& sp, double moisture) {
    return clampd(std::fabs(moisture - sp.water_need) / 0.5, 0.0, 1.0);
}

VegetationPlant* find_plant(Scene& s, const json& op, std::string& err) {
    std::string name = str(op, "plant");
    if (name.empty()) name = str(op, "name");
    if (name.empty()) name = str(op, "target");
    if (name.empty()) {
        if (s.vegetation_plants.size() == 1)
            return &s.vegetation_plants.front();
        err = "name the plant (plant=...)";
        return nullptr;
    }
    for (auto& p : s.vegetation_plants)
        if (p.name == name) return &p;
    err = "no plant named '" + name + "'";
    return nullptr;
}

// Deterministic LCG so a seed always grows the same plant.
struct Rng {
    uint64_t state;
    explicit Rng(int seed)
        : state(static_cast<uint64_t>(seed) * 2654435761ull + 12345ull) {}
    double next() {
        state = state * 6364136223846793005ull + 1442695040888963407ull;
        return static_cast<double>((state >> 33) & 0x7fffffff) /
               static_cast<double>(0x80000000);
    }
    double range(double lo, double hi) { return lo + (hi - lo) * next(); }
};

// --- geometry sync -----------------------------------------------------------
// Branch/root nodes are cylinders along the segment; leaf nodes
// are spheres at terminal branch ends. Node transform for a
// segment: midpoint, euler [polar, azimuth, 0] mapping +Y onto
// the segment direction (euler_xyz is Z*Y*X, so Rx(polar) then
// Ry(azimuth) sends Y to (sin(polar)sin(az), cos(polar),
// sin(polar)cos(az))).
void set_segment_node(Node& n, Vec3 start, Vec3 end, double radius) {
    Vec3 d = end - start;
    double len = std::max(vlen(d), 1e-6);
    Vec3 dir = d / static_cast<float>(len);
    double polar = deg(std::acos(clampd(dir.y, -1.0, 1.0)));
    double azimuth = deg(std::atan2(dir.x, dir.z));
    n.translation = (start + end) * 0.5f;
    n.rotation_deg = Vec3{static_cast<float>(polar),
                          static_cast<float>(azimuth), 0};
    n.scale = Vec3{1, 1, 1};
    (void)radius;
}
void remove_plant_nodes(Scene& s, VegetationPlant& p) {
    for (auto& b : p.branches) {
        if (!b.node.empty()) {
            int idx = s.find_node(b.node);
            if (idx >= 0) s.remove_node_at(idx);
            b.node.clear();
        }
        if (!b.leaf_node.empty()) {
            int idx = s.find_node(b.leaf_node);
            if (idx >= 0) s.remove_node_at(idx);
            b.leaf_node.clear();
        }
    }
    for (auto& r : p.roots) {
        if (!r.node.empty()) {
            int idx = s.find_node(r.node);
            if (idx >= 0) s.remove_node_at(idx);
            r.node.clear();
        }
    }
}
std::string add_segment_node(Scene& s, const std::string& base, Vec3 start,
                             Vec3 end, double radius) {
    double len = std::max(vlen(end - start), 0.01);
    Mesh mesh = make_primitive(
        PrimType::Cylinder,
        Vec3{static_cast<float>(2 * radius), static_cast<float>(len),
             static_cast<float>(2 * radius)},
        8);
    mesh.name = base + "_mesh";
    s.meshes.push_back(std::move(mesh));
    Node n;
    n.name = s.unique_name(base);
    n.type = NodeType::Mesh;
    n.mesh = static_cast<int>(s.meshes.size()) - 1;
    set_segment_node(n, start, end, radius);
    std::string name = n.name;
    s.add_node(n);
    return name;
}
// Rebuild every node from stored segments (after repairs that
// moved geometry). Leaf nodes follow the seasonal fraction and
// the thin factor.
void sync_plant_nodes(Scene& s, VegetationPlant& p) {
    const SpeciesDef* sp = species_def(p.species);
    double lf = sp ? leaf_fraction(*sp, p.season) : 1.0;
    remove_plant_nodes(s, p);
    for (size_t i = 0; i < p.branches.size(); ++i) {
        Branch& b = p.branches[i];
        b.node = add_segment_node(
            s, p.name + "_branch_" + std::to_string(i), b.start, b.end,
            b.radius);
        bool terminal = true;
        for (const auto& o : p.branches)
            if (o.parent == static_cast<int>(i)) terminal = false;
        if (terminal && b.state == "alive" && lf > 0.05 &&
            b.leaf_count > 0) {
            double len = std::max(vlen(b.end - b.start), 0.05);
            float r = static_cast<float>(
                std::max(0.08, 0.32 * len * std::sqrt(lf) *
                                   p.leaf_thin_factor));
            Mesh mesh = make_primitive(PrimType::Sphere,
                                       Vec3{2 * r, 2 * r, 2 * r}, 12);
            mesh.name = p.name + "_leaf_mesh_" + std::to_string(i);
            s.meshes.push_back(std::move(mesh));
            Node n;
            n.name = s.unique_name(p.name + "_leaf_" + std::to_string(i));
            n.type = NodeType::Mesh;
            n.mesh = static_cast<int>(s.meshes.size()) - 1;
            n.translation = b.end;
            b.leaf_node = n.name;
            s.add_node(n);
        }
    }
    for (size_t i = 0; i < p.roots.size(); ++i) {
        RootSeg& r = p.roots[i];
        r.node = add_segment_node(s, p.name + "_root_" + std::to_string(i),
                                  r.start, r.end, r.radius);
    }
}

// --- growth ------------------------------------------------------------------
// Seeded recursion: children diverge from the parent direction
// by the species branch angle (plus declared bias and small
// seeded jitter) at azimuth steps of the species phyllotaxis
// angle (plus declared bias). Terminal branches carry estimated
// leaf counts; low health kills a deterministic share of them.
void grow_plant(Scene& s, VegetationPlant& p) {
    const SpeciesDef* sp = species_def(p.species);
    if (!sp) return;
    remove_plant_nodes(s, p);
    p.branches.clear();
    p.roots.clear();
    Rng rng(p.seed);
    double height = std::max(expected_height(*sp, p.age_years), 0.2);
    double trunk_len = height * 0.45;
    double trunk_radius = std::max(0.02, height * 0.03);
    Branch trunk;
    trunk.parent = -1;
    trunk.depth = 0;
    trunk.start = p.position;
    trunk.end = p.position + Vec3{0, static_cast<float>(trunk_len), 0};
    trunk.radius = trunk_radius;
    p.branches.push_back(trunk);
    // Breadth-first expansion to grow_depth.
    for (size_t i = 0; i < p.branches.size(); ++i) {
        Branch parent = p.branches[i];
        if (parent.depth >= p.grow_depth) continue;
        Vec3 pdir = vnorm(parent.end - parent.start);
        Vec3 helper = std::fabs(pdir.y) < 0.9f ? Vec3{0, 1, 0}
                                               : Vec3{1, 0, 0};
        Vec3 u = vnorm(cross(helper, pdir));
        Vec3 v = cross(pdir, u);
        double base_az = rng.range(0, 360);
        for (int k = 0; k < p.branching; ++k) {
            double az = base_az +
                        k * (sp->phyllotaxis_deg + p.phyllotaxis_bias_deg);
            double ang = sp->branch_angle_deg + p.angle_bias_deg +
                         rng.range(-4, 4);
            ang = clampd(ang, 2, 120);
            double len = vlen(parent.end - parent.start) *
                         sp->length_ratio * rng.range(0.9, 1.1);
            Vec3 dir = pdir * static_cast<float>(std::cos(rad(ang))) +
                       (u * static_cast<float>(std::cos(rad(az))) +
                        v * static_cast<float>(std::sin(rad(az)))) *
                           static_cast<float>(std::sin(rad(ang)));
            Branch b;
            b.parent = static_cast<int>(i);
            b.depth = parent.depth + 1;
            b.start = parent.end;
            b.end = parent.end + vnorm(dir) * static_cast<float>(len);
            b.radius = std::max(0.008, parent.radius * sp->taper /
                                           std::sqrt(p.branching) * 1.4);
            b.azimuth_deg = az;
            p.branches.push_back(b);
        }
    }
    double lf = leaf_fraction(*sp, p.season);
    for (size_t i = 0; i < p.branches.size(); ++i) {
        Branch& b = p.branches[i];
        bool terminal = b.depth >= p.grow_depth;
        if (!terminal) continue;
        double len = vlen(b.end - b.start);
        b.leaf_count = static_cast<int>(std::llround(
            sp->leaf_density * len * lf * p.health * p.leaf_thin_factor));
        // Deterministic dieback: unhealthy plants lose terminals.
        double roll = rng.next();
        if (roll < (1.0 - p.health) * 0.6) {
            b.state = "dead";
            b.leaf_count = 0;
        }
    }
    // Roots: primary spreaders angled down-out, one child each.
    double canopy_r = 0;
    for (const auto& b : p.branches)
        canopy_r = std::max(
            canopy_r, std::hypot(static_cast<double>(b.end.x - p.position.x),
                                 static_cast<double>(b.end.z - p.position.z)));
    double root_spread = std::max(0.2, canopy_r * sp->root_ratio);
    int primaries = 8;
    for (int k = 0; k < primaries; ++k) {
        double az = rad(k * 360.0 / primaries + rng.range(-10, 10));
        // Primary + child (0.4x) horizontal reach totals root_spread.
        double len = root_spread / 1.4 * rng.range(0.85, 1.0);
        RootSeg r;
        r.parent = -1;
        r.depth = 0;
        r.start = p.position;
        r.end = p.position +
                Vec3{static_cast<float>(std::cos(az) * len), 
                     static_cast<float>(-0.45 * len),
                     static_cast<float>(std::sin(az) * len)};
        r.radius = std::max(0.01, trunk_radius * 0.45);
        p.roots.push_back(r);
        RootSeg child;
        child.parent = static_cast<int>(p.roots.size()) - 1;
        child.depth = 1;
        child.start = r.end;
        child.end = r.end + Vec3{static_cast<float>(std::cos(az) * len * 0.4),
                                 static_cast<float>(-0.3 * len),
                                 static_cast<float>(std::sin(az) * len * 0.4)};
        child.radius = r.radius * 0.6;
        p.roots.push_back(child);
    }
    p.grown = true;
    sync_plant_nodes(s, p);
}

// --- measurements ------------------------------------------------------------
double plant_height(const VegetationPlant& p) {
    double h = 0;
    for (const auto& b : p.branches)
        h = std::max(h, static_cast<double>(b.end.y - p.position.y));
    return h;
}
double canopy_radius(const VegetationPlant& p) {
    double r = 0;
    for (const auto& b : p.branches)
        r = std::max(r, std::hypot(static_cast<double>(b.end.x - p.position.x),
                                   static_cast<double>(b.end.z - p.position.z)));
    return r;
}
double root_spread(const VegetationPlant& p) {
    double r = 0;
    for (const auto& root : p.roots)
        r = std::max(r, std::hypot(
                            static_cast<double>(root.end.x - p.position.x),
                            static_cast<double>(root.end.z - p.position.z)));
    return r;
}
int terminal_count(const VegetationPlant& p) {
    int n = 0;
    for (size_t i = 0; i < p.branches.size(); ++i) {
        bool terminal = true;
        for (const auto& o : p.branches)
            if (o.parent == static_cast<int>(i)) terminal = false;
        if (terminal) ++n;
    }
    return n;
}
int dead_count(const VegetationPlant& p) {
    int n = 0;
    for (const auto& b : p.branches)
        if (b.state == "dead") ++n;
    return n;
}
long total_leaves(const VegetationPlant& p) {
    long n = 0;
    for (const auto& b : p.branches) n += b.leaf_count;
    return n;
}
// Mean absolute branch-angle deviation from the species target
// over non-trunk branches, plus the worst offenders.
struct AngleStats {
    double mean_deg = 0;
    double mean_dev = 0;
    double max_dev = 0;
    int measured = 0;
    json outliers = json::array();
};
AngleStats angle_stats(const VegetationPlant& p, const SpeciesDef& sp) {
    AngleStats st;
    double sum = 0, dev_sum = 0;
    for (size_t i = 0; i < p.branches.size(); ++i) {
        const Branch& b = p.branches[i];
        if (b.parent < 0) continue;
        const Branch& parent = p.branches[static_cast<size_t>(b.parent)];
        double ang = angle_between_deg(b.end - b.start,
                                       parent.end - parent.start);
        double dev = std::fabs(ang - sp.branch_angle_deg);
        sum += ang;
        dev_sum += dev;
        st.max_dev = std::max(st.max_dev, dev);
        ++st.measured;
        if (dev > 15.0)
            st.outliers.push_back({{"branch", static_cast<int>(i)},
                                   {"angle_deg", ang},
                                   {"deviation_deg", dev}});
    }
    if (st.measured > 0) {
        st.mean_deg = sum / st.measured;
        st.mean_dev = dev_sum / st.measured;
    }
    return st;
}
// Phyllotaxis: within each sibling group sorted by azimuth, the
// step between consecutive azimuths should equal the species
// divergence. Reports mean absolute step deviation.
struct PhylloStats {
    double mean_step = 0;
    double mean_dev = 0;
    double max_dev = 0;
    int groups = 0;
    int steps = 0;
};
PhylloStats phyllo_stats(const VegetationPlant& p, const SpeciesDef& sp) {
    PhylloStats st;
    std::map<int, std::vector<double>> by_parent;
    for (const auto& b : p.branches)
        if (b.parent >= 0) by_parent[b.parent].push_back(b.azimuth_deg);
    double step_sum = 0, dev_sum = 0;
    for (auto& kv : by_parent) {
        auto& azs = kv.second;
        if (azs.size() < 2) continue;
        std::sort(azs.begin(), azs.end());
        ++st.groups;
        for (size_t i = 1; i < azs.size(); ++i) {
            double step = azs[i] - azs[i - 1];
            step_sum += step;
            double dev = std::fabs(step - sp.phyllotaxis_deg);
            dev_sum += dev;
            st.max_dev = std::max(st.max_dev, dev);
            ++st.steps;
        }
    }
    if (st.steps > 0) {
        st.mean_step = step_sum / st.steps;
        st.mean_dev = dev_sum / st.steps;
    }
    return st;
}
// Segment-segment minimum distance (standard closest-point).
double seg_seg_dist(Vec3 p1, Vec3 q1, Vec3 p2, Vec3 q2) {
    Vec3 d1 = q1 - p1, d2 = q2 - p2, r = p1 - p2;
    double a = dot(d1, d1), e = dot(d2, d2), f = dot(d2, r);
    double s, t;
    if (a <= 1e-12 && e <= 1e-12) return vlen(r);
    if (a <= 1e-12) {
        s = 0;
        t = clampd(f / e, 0, 1);
    } else {
        double c = dot(d1, r);
        if (e <= 1e-12) {
            t = 0;
            s = clampd(-c / a, 0, 1);
        } else {
            double b = dot(d1, d2), denom = a * e - b * b;
            s = denom > 1e-12 ? clampd((b * f - c * e) / denom, 0, 1) : 0;
            t = (b * s + f) / e;
            if (t < 0) {
                t = 0;
                s = clampd(-c / a, 0, 1);
            } else if (t > 1) {
                t = 1;
                s = clampd((b - c) / a, 0, 1);
            }
        }
    }
    Vec3 c1 = p1 + d1 * static_cast<float>(s);
    Vec3 c2 = p2 + d2 * static_cast<float>(t);
    return vlen(c1 - c2);
}
bool share_endpoint(const Branch& a, const Branch& b) {
    auto near = [](Vec3 x, Vec3 y) { return vlen(x - y) < 1e-5; };
    return near(a.start, b.start) || near(a.start, b.end) ||
           near(a.end, b.start) || near(a.end, b.end);
}
json crossing_pairs(const VegetationPlant& p) {
    json pairs = json::array();
    for (size_t i = 0; i < p.branches.size(); ++i) {
        for (size_t j = i + 1; j < p.branches.size(); ++j) {
            const Branch& a = p.branches[i];
            const Branch& b = p.branches[j];
            if (a.parent == static_cast<int>(j) ||
                b.parent == static_cast<int>(i))
                continue;
            if (share_endpoint(a, b)) continue;
            double d = seg_seg_dist(a.start, a.end, b.start, b.end);
            if (d < a.radius + b.radius)
                pairs.push_back({{"branch_a", static_cast<int>(i)},
                                 {"branch_b", static_cast<int>(j)},
                                 {"distance", d},
                                 {"radius_sum", a.radius + b.radius}});
        }
    }
    return pairs;
}
json plant_summary(const VegetationPlant& p) {
    const SpeciesDef* sp = species_def(p.species);
    return {{"plant", p.name},
            {"species", p.species},
            {"biome", p.biome},
            {"season", p.season},
            {"position", vec3_json(p.position)},
            {"age_years", p.age_years},
            {"health", p.health},
            {"moisture", p.moisture},
            {"wilt_index", sp ? wilt_index(*sp, p.moisture) : 0},
            {"grown", p.grown},
            {"branches", static_cast<int>(p.branches.size())},
            {"roots", static_cast<int>(p.roots.size())},
            {"height", plant_height(p)},
            {"canopy_radius", canopy_radius(p)},
            {"dead_branches", dead_count(p)},
            {"estimated_leaves", total_leaves(p)}};
}
json audit_issues(const Scene& s, const VegetationPlant& p) {
    json issues = json::array();
    const SpeciesDef* sp = species_def(p.species);
    if (!sp) {
        issues.push_back({{"issue", "unknown_species"},
                          {"species", p.species}});
        return issues;
    }
    if (!p.grown || p.branches.empty())
        issues.push_back({{"issue", "not_grown"}});
    if (!biome_allowed(*sp, p.biome))
        issues.push_back({{"issue", "biome_mismatch"},
                          {"species", p.species},
                          {"biome", p.biome},
                          {"allowed", split_csv(sp->biomes)}});
    double wilt = wilt_index(*sp, p.moisture);
    if (wilt > 0.5)
        issues.push_back({{"issue", "wilt_risk"},
                          {"wilt_index", wilt},
                          {"moisture", p.moisture},
                          {"water_need", sp->water_need}});
    if (p.health < 0.4)
        issues.push_back({{"issue", "poor_health"}, {"health", p.health}});
    int terminals = terminal_count(p);
    if (terminals > 0 &&
        static_cast<double>(dead_count(p)) / terminals > 0.2)
        issues.push_back(
            {{"issue", "excess_dead_branches"},
             {"dead", dead_count(p)},
             {"terminals", terminals}});
    if (!p.branches.empty()) {
        AngleStats as = angle_stats(p, *sp);
        if (as.measured > 0 && as.mean_dev > 12.0)
            issues.push_back({{"issue", "branch_angle_deviation"},
                              {"mean_deviation_deg", as.mean_dev},
                              {"target_deg", sp->branch_angle_deg}});
        PhylloStats ps = phyllo_stats(p, *sp);
        if (ps.steps > 0 && ps.mean_dev > 20.0)
            issues.push_back({{"issue", "phyllotaxis_deviation"},
                              {"mean_deviation_deg", ps.mean_dev},
                              {"target_deg", sp->phyllotaxis_deg}});
        json crossings = crossing_pairs(p);
        if (!crossings.empty())
            issues.push_back({{"issue", "crossing_branches"},
                              {"pairs", static_cast<int>(crossings.size())}});
        double cr = canopy_radius(p);
        if (cr > 0.05 && !p.roots.empty()) {
            double ratio = root_spread(p) / cr;
            if (std::fabs(ratio - sp->root_ratio) / sp->root_ratio > 0.45)
                issues.push_back({{"issue", "root_shoot_imbalance"},
                                  {"root_shoot_ratio", ratio},
                                  {"target", sp->root_ratio}});
        }
        double lf = leaf_fraction(*sp, p.season);
        int leaf_nodes = 0;
        for (const auto& b : p.branches)
            if (!b.leaf_node.empty()) ++leaf_nodes;
        if (lf <= 0.05 && leaf_nodes > 0)
            issues.push_back({{"issue", "leaves_in_bare_season"},
                              {"season", p.season},
                              {"leaf_nodes", leaf_nodes}});
        for (const auto& b : p.branches)
            if (!b.node.empty() && s.find_node(b.node) < 0)
                issues.push_back({{"issue", "branch_node_missing"},
                                  {"node", b.node}});
    }
    return issues;
}
double audit_score(const Scene& s, const VegetationPlant& p) {
    return clampd(1.0 - 0.15 * static_cast<double>(audit_issues(s, p).size()),
                  0.0, 1.0);
}

}  // namespace

// --- serialization -----------------------------------------------------------

json vegetation_plants_to_json(const std::vector<VegetationPlant>& plants) {
    json arr = json::array();
    for (const auto& p : plants) {
        json branches = json::array();
        for (const auto& b : p.branches)
            branches.push_back({{"parent", b.parent},
                                {"depth", b.depth},
                                {"start", vec3_json(b.start)},
                                {"end", vec3_json(b.end)},
                                {"radius", b.radius},
                                {"azimuth_deg", b.azimuth_deg},
                                {"leaf_count", b.leaf_count},
                                {"state", b.state},
                                {"node", b.node},
                                {"leaf_node", b.leaf_node}});
        json roots = json::array();
        for (const auto& r : p.roots)
            roots.push_back({{"parent", r.parent},
                             {"depth", r.depth},
                             {"start", vec3_json(r.start)},
                             {"end", vec3_json(r.end)},
                             {"radius", r.radius},
                             {"node", r.node}});
        arr.push_back({{"name", p.name},
                       {"species", p.species},
                       {"biome", p.biome},
                       {"season", p.season},
                       {"position", vec3_json(p.position)},
                       {"age_years", p.age_years},
                       {"health", p.health},
                       {"moisture", p.moisture},
                       {"seed", p.seed},
                       {"grow_depth", p.grow_depth},
                       {"branching", p.branching},
                       {"angle_bias_deg", p.angle_bias_deg},
                       {"phyllotaxis_bias_deg", p.phyllotaxis_bias_deg},
                       {"leaf_thin_factor", p.leaf_thin_factor},
                       {"grown", p.grown},
                       {"branches", branches},
                       {"roots", roots}});
    }
    return arr;
}

void vegetation_plants_from_json(const json& j,
                                 std::vector<VegetationPlant>& plants) {
    plants.clear();
    if (!j.is_array()) return;
    for (const auto& e : j) {
        if (!e.is_object() || !e.contains("name")) continue;
        VegetationPlant p;
        p.name = e.value("name", "");
        p.species = e.value("species", "oak");
        p.biome = e.value("biome", "temperate");
        p.season = e.value("season", "summer");
        p.position = vec3_of(e, "position", Vec3{0, 0, 0});
        p.age_years = e.value("age_years", 10.0);
        p.health = e.value("health", 0.9);
        p.moisture = e.value("moisture", 0.55);
        p.seed = e.value("seed", 1);
        p.grow_depth = e.value("grow_depth", 3);
        p.branching = e.value("branching", 3);
        p.angle_bias_deg = e.value("angle_bias_deg", 0.0);
        p.phyllotaxis_bias_deg = e.value("phyllotaxis_bias_deg", 0.0);
        p.leaf_thin_factor = e.value("leaf_thin_factor", 1.0);
        p.grown = e.value("grown", false);
        if (e.contains("branches") && e["branches"].is_array())
            for (const auto& bj : e["branches"]) {
                Branch b;
                b.parent = bj.value("parent", -1);
                b.depth = bj.value("depth", 0);
                b.start = vec3_of(bj, "start", Vec3{0, 0, 0});
                b.end = vec3_of(bj, "end", Vec3{0, 0, 0});
                b.radius = bj.value("radius", 0.05);
                b.azimuth_deg = bj.value("azimuth_deg", 0.0);
                b.leaf_count = bj.value("leaf_count", 0);
                b.state = bj.value("state", "alive");
                b.node = bj.value("node", "");
                b.leaf_node = bj.value("leaf_node", "");
                p.branches.push_back(b);
            }
        if (e.contains("roots") && e["roots"].is_array())
            for (const auto& rj : e["roots"]) {
                RootSeg r;
                r.parent = rj.value("parent", -1);
                r.depth = rj.value("depth", 0);
                r.start = vec3_of(rj, "start", Vec3{0, 0, 0});
                r.end = vec3_of(rj, "end", Vec3{0, 0, 0});
                r.radius = rj.value("radius", 0.04);
                r.node = rj.value("node", "");
                p.roots.push_back(r);
            }
        plants.push_back(std::move(p));
    }
}

// --- read-only ops -----------------------------------------------------------

VegetationResult vegetation_list_op(Scene& s, const json&) {
    json plants = json::array();
    for (const auto& p : s.vegetation_plants)
        plants.push_back(plant_summary(p));
    return ok({{"plants", plants},
               {"count", static_cast<int>(s.vegetation_plants.size())},
               {"species_model", species_names()}});
}

VegetationResult vegetation_inspect_op(Scene& s, const json& op) {
    std::string err;
    VegetationPlant* p = find_plant(s, op, err);
    if (!p) return fail(err);
    const SpeciesDef* sp = species_def(p->species);
    json data = plant_summary(*p);
    if (sp) {
        data["species_model"] = {
            {"leaf_type", sp->leaf_type},
            {"branch_angle_deg", sp->branch_angle_deg},
            {"phyllotaxis_deg", sp->phyllotaxis_deg},
            {"water_need", sp->water_need},
            {"max_height", sp->max_height},
            {"shade_tolerance", sp->shade_tolerance},
            {"allowed_biomes", split_csv(sp->biomes)}};
        data["expected_height"] = expected_height(*sp, p->age_years);
        data["leaf_fraction"] = leaf_fraction(*sp, p->season);
        data["season_colour"] = season_colour(*sp, p->season);
    }
    data["terminals"] = terminal_count(*p);
    data["root_spread"] = root_spread(*p);
    data["angle_bias_deg"] = p->angle_bias_deg;
    data["phyllotaxis_bias_deg"] = p->phyllotaxis_bias_deg;
    data["model_note"] =
        "declared species model; leaf counts are analytic estimates";
    return ok(data);
}

VegetationResult growth_model_report_op(Scene& s, const json& op) {
    std::string err;
    VegetationPlant* p = find_plant(s, op, err);
    if (!p) return fail(err);
    const SpeciesDef* sp = species_def(p->species);
    if (!sp) return fail("unknown species '" + p->species + "'");
    double expected = expected_height(*sp, p->age_years);
    double actual = plant_height(*p);
    return ok({{"plant", p->name},
               {"species", p->species},
               {"age_years", p->age_years},
               {"expected_height", expected},
               {"actual_height", actual},
               {"height_ratio", expected > 0 ? actual / expected : 0},
               {"max_height", sp->max_height},
            {"shade_tolerance", sp->shade_tolerance},
               {"growth_rate", sp->growth_rate},
               {"curve", "h = max_height*(1-exp(-growth_rate*age))"},
               {"branches", static_cast<int>(p->branches.size())},
               {"grow_depth", p->grow_depth},
               {"branching", p->branching}});
}

VegetationResult branch_structure_report_op(Scene& s, const json& op) {
    std::string err;
    VegetationPlant* p = find_plant(s, op, err);
    if (!p) return fail(err);
    std::map<int, int> by_depth;
    double total_len = 0, max_len = 0, taper_sum = 0;
    int taper_n = 0;
    for (const auto& b : p->branches) {
        by_depth[b.depth]++;
        double len = vlen(b.end - b.start);
        total_len += len;
        max_len = std::max(max_len, len);
        if (b.parent >= 0) {
            double pr = p->branches[static_cast<size_t>(b.parent)].radius;
            if (pr > 0) {
                taper_sum += b.radius / pr;
                ++taper_n;
            }
        }
    }
    json depths = json::array();
    for (const auto& kv : by_depth)
        depths.push_back({{"depth", kv.first}, {"branches", kv.second}});
    return ok({{"plant", p->name},
               {"branches", static_cast<int>(p->branches.size())},
               {"by_depth", depths},
               {"terminals", terminal_count(*p)},
               {"dead_branches", dead_count(*p)},
               {"total_branch_length", total_len},
               {"max_branch_length", max_len},
               {"mean_taper_ratio", taper_n ? taper_sum / taper_n : 0},
               {"height", plant_height(*p)}});
}

VegetationResult branch_angle_report_op(Scene& s, const json& op) {
    std::string err;
    VegetationPlant* p = find_plant(s, op, err);
    if (!p) return fail(err);
    const SpeciesDef* sp = species_def(p->species);
    if (!sp) return fail("unknown species '" + p->species + "'");
    AngleStats st = angle_stats(*p, *sp);
    return ok({{"plant", p->name},
               {"species", p->species},
               {"target_angle_deg", sp->branch_angle_deg},
               {"mean_angle_deg", st.mean_deg},
               {"mean_deviation_deg", st.mean_dev},
               {"max_deviation_deg", st.max_dev},
               {"measured_branches", st.measured},
               {"outliers", st.outliers},
               {"natural", st.measured > 0 && st.mean_dev <= 12.0}});
}

VegetationResult phyllotaxis_report_op(Scene& s, const json& op) {
    std::string err;
    VegetationPlant* p = find_plant(s, op, err);
    if (!p) return fail(err);
    const SpeciesDef* sp = species_def(p->species);
    if (!sp) return fail("unknown species '" + p->species + "'");
    PhylloStats st = phyllo_stats(*p, *sp);
    return ok({{"plant", p->name},
               {"species", p->species},
               {"target_divergence_deg", sp->phyllotaxis_deg},
               {"mean_step_deg", st.mean_step},
               {"mean_deviation_deg", st.mean_dev},
               {"max_deviation_deg", st.max_dev},
               {"sibling_groups", st.groups},
               {"steps_measured", st.steps},
               {"natural", st.steps > 0 && st.mean_dev <= 20.0},
               {"model_note",
                "azimuth steps in parent-local frame at growth time"}});
}

VegetationResult canopy_report_op(Scene& s, const json& op) {
    std::string err;
    VegetationPlant* p = find_plant(s, op, err);
    if (!p) return fail(err);
    const SpeciesDef* sp = species_def(p->species);
    double r = canopy_radius(*p);
    double h = plant_height(*p);
    double area = kPi * r * r;
    long leaves = total_leaves(*p);
    int leaf_nodes = 0;
    for (const auto& b : p->branches)
        if (!b.leaf_node.empty()) ++leaf_nodes;
    return ok({{"plant", p->name},
               {"canopy_radius", r},
               {"canopy_diameter", 2 * r},
               {"canopy_area", area},
               {"height", h},
               {"canopy_volume_estimate", area * h * 0.4},
               {"estimated_leaves", leaves},
               {"leaf_area_index_estimate",
                area > 0 ? leaves * 0.004 / area : 0},
               {"leaf_cluster_nodes", leaf_nodes},
               {"leaf_fraction",
                sp ? leaf_fraction(*sp, p->season) : 0},
               {"season", p->season},
               {"model_note",
                "leaf area assumes 0.004 m2 per estimated leaf"}});
}

VegetationResult root_structure_report_op(Scene& s, const json& op) {
    std::string err;
    VegetationPlant* p = find_plant(s, op, err);
    if (!p) return fail(err);
    const SpeciesDef* sp = species_def(p->species);
    double spread = root_spread(*p);
    double cr = canopy_radius(*p);
    double depth = 0, total_len = 0;
    for (const auto& r : p->roots) {
        depth = std::max(depth, static_cast<double>(p->position.y - r.end.y));
        total_len += vlen(r.end - r.start);
    }
    double ratio = cr > 0.05 ? spread / cr : 0;
    return ok({{"plant", p->name},
               {"root_segments", static_cast<int>(p->roots.size())},
               {"root_spread", spread},
               {"root_depth", depth},
               {"total_root_length", total_len},
               {"canopy_radius", cr},
               {"root_shoot_ratio", ratio},
               {"target_root_shoot_ratio", sp ? sp->root_ratio : 0},
               {"balanced",
                sp && cr > 0.05 &&
                    std::fabs(ratio - sp->root_ratio) / sp->root_ratio <= 0.45}});
}

VegetationResult seasonal_state_report_op(Scene& s, const json& op) {
    std::string err;
    VegetationPlant* p = find_plant(s, op, err);
    if (!p) return fail(err);
    const SpeciesDef* sp = species_def(p->species);
    if (!sp) return fail("unknown species '" + p->species + "'");
    double lf = leaf_fraction(*sp, p->season);
    int leaf_nodes = 0;
    for (const auto& b : p->branches)
        if (!b.leaf_node.empty()) ++leaf_nodes;
    json table = json::object();
    for (const char* season : {"spring", "summer", "autumn", "winter"})
        table[season] = leaf_fraction(*sp, season);
    return ok({{"plant", p->name},
               {"species", p->species},
               {"leaf_type", sp->leaf_type},
               {"season", p->season},
               {"leaf_fraction", lf},
               {"season_colour", season_colour(*sp, p->season)},
               {"leaf_cluster_nodes", leaf_nodes},
               {"estimated_leaves", total_leaves(*p)},
               {"consistent", lf > 0.05 || leaf_nodes == 0},
               {"leaf_fraction_table", table}});
}

VegetationResult plant_health_report_op(Scene& s, const json& op) {
    std::string err;
    VegetationPlant* p = find_plant(s, op, err);
    if (!p) return fail(err);
    const SpeciesDef* sp = species_def(p->species);
    if (!sp) return fail("unknown species '" + p->species + "'");
    double wilt = wilt_index(*sp, p->moisture);
    int terminals = terminal_count(*p);
    double dead_frac =
        terminals ? static_cast<double>(dead_count(*p)) / terminals : 0;
    std::string verdict = p->health >= 0.75   ? "thriving"
                          : p->health >= 0.5  ? "stressed"
                          : p->health >= 0.3  ? "declining"
                                              : "critical";
    return ok({{"plant", p->name},
               {"health", p->health},
               {"verdict", verdict},
               {"moisture", p->moisture},
               {"water_need", sp->water_need},
               {"wilt_index", wilt},
               {"dead_terminal_fraction", dead_frac},
               {"age_years", p->age_years}});
}

VegetationResult growth_rate_report_op(Scene& s, const json& op) {
    std::string err;
    VegetationPlant* p = find_plant(s, op, err);
    if (!p) return fail(err);
    const SpeciesDef* sp = species_def(p->species);
    if (!sp) return fail("unknown species '" + p->species + "'");
    double expected = expected_height(*sp, p->age_years);
    double actual = plant_height(*p);
    double ratio = expected > 0 ? actual / expected : 0;
    std::string verdict = !p->grown        ? "not_grown"
                          : ratio < 0.7    ? "stunted"
                          : ratio > 1.3    ? "overgrown"
                                           : "on_curve";
    double yearly = sp->max_height * sp->growth_rate *
                    std::exp(-sp->growth_rate * p->age_years);
    return ok({{"plant", p->name},
               {"age_years", p->age_years},
               {"expected_height", expected},
               {"actual_height", actual},
               {"height_ratio", ratio},
               {"verdict", verdict},
               {"expected_growth_per_year", yearly}});
}

VegetationResult biome_fit_report_op(Scene& s, const json& op) {
    std::string err;
    VegetationPlant* p = find_plant(s, op, err);
    if (!p) return fail(err);
    const SpeciesDef* sp = species_def(p->species);
    if (!sp) return fail("unknown species '" + p->species + "'");
    bool allowed = biome_allowed(*sp, p->biome);
    double moisture_fit = 1.0 - wilt_index(*sp, p->moisture);
    double score = (allowed ? 0.6 : 0.0) + 0.4 * moisture_fit;
    return ok({{"plant", p->name},
               {"species", p->species},
               {"biome", p->biome},
               {"allowed_biomes", split_csv(sp->biomes)},
               {"biome_allowed", allowed},
               {"moisture_fit", moisture_fit},
               {"fit_score", score},
               {"plausible", allowed && moisture_fit >= 0.5}});
}

VegetationResult vegetation_spacing_report_op(Scene& s, const json& op) {
    std::string err;
    VegetationPlant* p = find_plant(s, op, err);
    if (!p) return fail(err);
    double my_r = canopy_radius(*p);
    json neighbours = json::array();
    double min_gap = 1e9;
    int overlaps = 0;
    for (const auto& o : s.vegetation_plants) {
        if (o.name == p->name) continue;
        double d = std::hypot(
            static_cast<double>(o.position.x - p->position.x),
            static_cast<double>(o.position.z - p->position.z));
        double gap = d - (my_r + canopy_radius(o));
        min_gap = std::min(min_gap, gap);
        if (gap < 0) ++overlaps;
        neighbours.push_back({{"plant", o.name},
                              {"distance", d},
                              {"canopy_gap", gap},
                              {"overlapping", gap < 0}});
    }
    return ok({{"plant", p->name},
               {"canopy_radius", my_r},
               {"neighbours", neighbours},
               {"overlapping_canopies", overlaps},
               {"min_canopy_gap", neighbours.empty() ? 0 : min_gap}});
}

VegetationResult light_competition_report_op(Scene& s, const json& op) {
    std::string err;
    VegetationPlant* p = find_plant(s, op, err);
    if (!p) return fail(err);
    double my_r = canopy_radius(*p);
    double my_h = plant_height(*p);
    json rivals = json::array();
    double worst_shade = 0;
    for (const auto& o : s.vegetation_plants) {
        if (o.name == p->name) continue;
        double d = std::hypot(
            static_cast<double>(o.position.x - p->position.x),
            static_cast<double>(o.position.z - p->position.z));
        double other_r = canopy_radius(o);
        double overlap = std::max(0.0, my_r + other_r - d);
        double shade = 0;
        if (overlap > 0 && my_r > 0) {
            double height_factor =
                clampd(plant_height(o) / std::max(my_h, 0.01), 0, 1.5) / 1.5;
            shade = clampd(overlap / (2 * my_r), 0, 1) * height_factor;
        }
        worst_shade = std::max(worst_shade, shade);
        if (overlap > 0)
            rivals.push_back({{"plant", o.name},
                              {"distance", d},
                              {"canopy_overlap", overlap},
                              {"shade_fraction_estimate", shade}});
    }
    return ok({{"plant", p->name},
               {"height", my_h},
               {"canopy_radius", my_r},
               {"rivals", rivals},
               {"worst_shade_fraction", worst_shade},
               {"light_starved", worst_shade > 0.35},
               {"model_note",
                "analytic circle-overlap shade estimate, no sun path"}});
}

VegetationResult pruning_need_report_op(Scene& s, const json& op) {
    std::string err;
    VegetationPlant* p = find_plant(s, op, err);
    if (!p) return fail(err);
    json dead = json::array(), overlong = json::array();
    for (size_t i = 0; i < p->branches.size(); ++i) {
        const Branch& b = p->branches[i];
        if (b.state == "dead") dead.push_back(static_cast<int>(i));
        if (b.parent >= 0) {
            double plen = vlen(p->branches[static_cast<size_t>(b.parent)].end -
                               p->branches[static_cast<size_t>(b.parent)].start);
            double len = vlen(b.end - b.start);
            if (plen > 0 && len > plen * 1.05)
                overlong.push_back({{"branch", static_cast<int>(i)},
                                    {"length", len},
                                    {"parent_length", plen}});
        }
    }
    json crossings = crossing_pairs(*p);
    return ok({{"plant", p->name},
               {"dead_branches", dead},
               {"overlong_branches", overlong},
               {"crossing_pairs", crossings},
               {"prune_candidates",
                static_cast<int>(dead.size() + overlong.size() +
                                 crossings.size())}});
}

VegetationResult branch_crossing_report_op(Scene& s, const json& op) {
    std::string err;
    VegetationPlant* p = find_plant(s, op, err);
    if (!p) return fail(err);
    json pairs = crossing_pairs(*p);
    return ok({{"plant", p->name},
               {"crossing_pairs", pairs},
               {"crossings", static_cast<int>(pairs.size())},
               {"clean", pairs.empty()},
               {"model_note",
                "non-adjacent segments closer than summed radii"}});
}

VegetationResult vegetation_audit_op(Scene& s, const json& op) {
    std::string err;
    VegetationPlant* p = find_plant(s, op, err);
    if (!p) return fail(err);
    json issues = audit_issues(s, *p);
    return ok({{"plant", p->name},
               {"issues", issues},
               {"issue_count", static_cast<int>(issues.size())},
               {"score", audit_score(s, *p)}});
}

VegetationResult vegetation_gate_op(Scene& s, const json& op) {
    std::string err;
    VegetationPlant* p = find_plant(s, op, err);
    if (!p) return fail(err);
    double threshold = num(op, "threshold", 0.85);
    json issues = audit_issues(s, *p);
    double score = audit_score(s, *p);
    return ok({{"plant", p->name},
               {"score", score},
               {"threshold", threshold},
               {"pass", score >= threshold},
               {"issues", issues}});
}

// --- mutating helpers --------------------------------------------------------
// Descendant indices of a branch (including itself), breadth order.
static std::vector<int> veg_subtree(const VegetationPlant& p, int root) {
    std::vector<int> out{root};
    for (size_t i = 0; i < out.size(); ++i)
        for (size_t j = 0; j < p.branches.size(); ++j)
            if (p.branches[j].parent == out[i])
                out.push_back(static_cast<int>(j));
    return out;
}
// Rodrigues rotation of a point around an axis through `origin`.
static Vec3 veg_rotate_point(Vec3 point, Vec3 origin, Vec3 axis,
                             double angle_deg) {
    Vec3 k = vnorm(axis);
    Vec3 v = point - origin;
    double c = std::cos(rad(angle_deg)), sn = std::sin(rad(angle_deg));
    Vec3 rotated = v * static_cast<float>(c) +
                   cross(k, v) * static_cast<float>(sn) +
                   k * static_cast<float>(dot(k, v) * (1 - c));
    return origin + rotated;
}
// Remove branch subtrees whose roots are in `roots`; reindex parents.
static int veg_prune_subtrees(Scene& s, VegetationPlant& p,
                              const std::set<int>& roots) {
    std::set<int> remove;
    for (int r : roots)
        for (int idx : veg_subtree(p, r)) remove.insert(idx);
    if (remove.empty()) return 0;
    remove_plant_nodes(s, p);
    std::map<int, int> remap;
    std::vector<Branch> kept;
    for (size_t i = 0; i < p.branches.size(); ++i) {
        if (remove.count(static_cast<int>(i))) continue;
        remap[static_cast<int>(i)] = static_cast<int>(kept.size());
        kept.push_back(p.branches[i]);
    }
    for (auto& b : kept)
        if (b.parent >= 0) b.parent = remap[b.parent];
    int removed = static_cast<int>(remove.size());
    p.branches = std::move(kept);
    sync_plant_nodes(s, p);
    return removed;
}
static int veg_fix_angles(Scene& s, VegetationPlant& p,
                          const SpeciesDef& sp) {
    int fixed = 0;
    // Parents before children so children follow corrected ends.
    for (size_t i = 0; i < p.branches.size(); ++i) {
        Branch& b = p.branches[i];
        if (b.parent < 0) continue;
        const Branch& parent = p.branches[static_cast<size_t>(b.parent)];
        Vec3 pdir = vnorm(parent.end - parent.start);
        Vec3 bdir = vnorm(b.end - b.start);
        double ang = angle_between_deg(bdir, pdir);
        if (std::fabs(ang - sp.branch_angle_deg) <= 8.0) continue;
        Vec3 perp = bdir - pdir * static_cast<float>(dot(bdir, pdir));
        if (vlen(perp) < 1e-6) continue;
        perp = vnorm(perp);
        double len = vlen(b.end - b.start);
        Vec3 new_dir =
            pdir * static_cast<float>(std::cos(rad(sp.branch_angle_deg))) +
            perp * static_cast<float>(std::sin(rad(sp.branch_angle_deg)));
        Vec3 new_end = b.start + new_dir * static_cast<float>(len);
        Vec3 delta = new_end - b.end;
        b.end = new_end;
        for (int idx : veg_subtree(p, static_cast<int>(i))) {
            if (idx == static_cast<int>(i)) continue;
            Branch& d = p.branches[static_cast<size_t>(idx)];
            d.start += delta;
            d.end += delta;
        }
        ++fixed;
    }
    if (fixed > 0) {
        p.angle_bias_deg = 0;
        sync_plant_nodes(s, p);
    }
    return fixed;
}
static int veg_fix_phyllotaxis(Scene& s, VegetationPlant& p,
                               const SpeciesDef& sp) {
    int fixed = 0;
    std::map<int, std::vector<int>> by_parent;
    for (size_t i = 0; i < p.branches.size(); ++i)
        if (p.branches[i].parent >= 0)
            by_parent[p.branches[i].parent].push_back(static_cast<int>(i));
    for (auto& kv : by_parent) {
        auto& kids = kv.second;
        if (kids.size() < 2) continue;
        std::sort(kids.begin(), kids.end(), [&](int a, int b) {
            return p.branches[static_cast<size_t>(a)].azimuth_deg <
                   p.branches[static_cast<size_t>(b)].azimuth_deg;
        });
        const Branch& parent = p.branches[static_cast<size_t>(kv.first)];
        Vec3 axis = parent.end - parent.start;
        double first = p.branches[static_cast<size_t>(kids[0])].azimuth_deg;
        for (size_t k = 1; k < kids.size(); ++k) {
            Branch& b = p.branches[static_cast<size_t>(kids[k])];
            double target = first + static_cast<double>(k) * sp.phyllotaxis_deg;
            double delta = target - b.azimuth_deg;
            if (std::fabs(delta) <= 5.0) continue;
            Vec3 origin = b.start;
            for (int idx : veg_subtree(p, kids[k])) {
                Branch& d = p.branches[static_cast<size_t>(idx)];
                if (idx != kids[k])
                    d.start = veg_rotate_point(d.start, origin, axis, delta);
                d.end = veg_rotate_point(d.end, origin, axis, delta);
            }
            b.azimuth_deg = target;
            ++fixed;
        }
    }
    if (fixed > 0) {
        p.phyllotaxis_bias_deg = 0;
        sync_plant_nodes(s, p);
    }
    return fixed;
}

// --- mutating ops ------------------------------------------------------------

VegetationResult vegetation_declare_op(Scene& s, const json& op) {
    std::string name = str(op, "name");
    if (name.empty()) name = str(op, "plant");
    if (name.empty()) return fail("vegetation_declare needs name=...");
    for (const auto& p : s.vegetation_plants)
        if (p.name == name) return fail("plant '" + name + "' already exists");
    std::string species = lower(str(op, "species", "oak"));
    const SpeciesDef* sp = species_def(species);
    if (!sp)
        return fail("unknown species '" + species + "' (known: " +
                    species_names() + ")");
    std::string biome = lower(str(op, "biome", "temperate"));
    if (!known_biome(biome)) return fail("unknown biome '" + biome + "'");
    std::string season = lower(str(op, "season", "summer"));
    if (!known_season(season)) return fail("unknown season '" + season + "'");
    VegetationPlant p;
    p.name = name;
    p.species = species;
    p.biome = biome;
    p.season = season;
    p.position = vec3_of(op, "position", Vec3{0, 0, 0});
    p.age_years = clampd(num(op, "age_years", 10), 0.1, 500);
    p.health = clampd(num(op, "health", 0.9), 0, 1);
    p.moisture = clampd(num(op, "moisture", sp->water_need), 0, 1);
    p.seed = static_cast<int>(num(op, "seed", 1));
    p.grow_depth = static_cast<int>(clampd(num(op, "grow_depth", 3), 1, 5));
    p.branching = static_cast<int>(clampd(num(op, "branching", 3), 1, 5));
    p.angle_bias_deg = num(op, "angle_bias_deg", 0);
    p.phyllotaxis_bias_deg = num(op, "phyllotaxis_bias_deg", 0);
    s.vegetation_plants.push_back(p);
    json data = plant_summary(s.vegetation_plants.back());
    data["biome_allowed"] = biome_allowed(*sp, biome);
    if (!biome_allowed(*sp, biome))
        data["warning"] = species + " does not belong in " + biome +
                          " (allowed: " + std::string(sp->biomes) + ")";
    return ok(data, "declared plant " + name);
}

VegetationResult vegetation_remove_op(Scene& s, const json& op) {
    std::string err;
    VegetationPlant* p = find_plant(s, op, err);
    if (!p) return fail(err);
    std::string name = p->name;
    remove_plant_nodes(s, *p);
    s.vegetation_plants.erase(
        std::remove_if(s.vegetation_plants.begin(), s.vegetation_plants.end(),
                       [&](const VegetationPlant& o) { return o.name == name; }),
        s.vegetation_plants.end());
    return ok({{"removed", name},
               {"plants", static_cast<int>(s.vegetation_plants.size())}});
}

VegetationResult vegetation_copy_op(Scene& s, const json& op) {
    std::string err;
    VegetationPlant* p = find_plant(s, op, err);
    if (!p) return fail(err);
    std::string name = str(op, "new_name");
    if (name.empty()) name = str(op, "copy_name");
    if (name.empty()) return fail("vegetation_copy needs new_name=...");
    for (const auto& o : s.vegetation_plants)
        if (o.name == name) return fail("plant '" + name + "' already exists");
    VegetationPlant copy = *p;
    copy.name = name;
    Vec3 offset = vec3_of(op, "offset", Vec3{5, 0, 0});
    copy.position += offset;
    for (auto& b : copy.branches) {
        b.start += offset;
        b.end += offset;
        b.node.clear();
        b.leaf_node.clear();
    }
    for (auto& r : copy.roots) {
        r.start += offset;
        r.end += offset;
        r.node.clear();
    }
    s.vegetation_plants.push_back(copy);
    VegetationPlant& placed = s.vegetation_plants.back();
    if (placed.grown) sync_plant_nodes(s, placed);
    return ok(plant_summary(placed), "copied plant to " + name);
}

VegetationResult vegetation_grow_op(Scene& s, const json& op) {
    std::string err;
    VegetationPlant* p = find_plant(s, op, err);
    if (!p) return fail(err);
    if (op.contains("grow_depth"))
        p->grow_depth = static_cast<int>(clampd(num(op, "grow_depth", 3), 1, 5));
    if (op.contains("branching"))
        p->branching = static_cast<int>(clampd(num(op, "branching", 3), 1, 5));
    if (op.contains("seed")) p->seed = static_cast<int>(num(op, "seed", 1));
    grow_plant(s, *p);
    const SpeciesDef* sp = species_def(p->species);
    AngleStats as = sp ? angle_stats(*p, *sp) : AngleStats{};
    return ok({{"plant", p->name},
               {"branches", static_cast<int>(p->branches.size())},
               {"roots", static_cast<int>(p->roots.size())},
               {"terminals", terminal_count(*p)},
               {"height", plant_height(*p)},
               {"canopy_radius", canopy_radius(*p)},
               {"estimated_leaves", total_leaves(*p)},
               {"mean_angle_deviation_deg", as.mean_dev},
               {"dead_branches", dead_count(*p)}});
}

VegetationResult vegetation_age_advance_op(Scene& s, const json& op) {
    std::string err;
    VegetationPlant* p = find_plant(s, op, err);
    if (!p) return fail(err);
    const SpeciesDef* sp = species_def(p->species);
    if (!sp) return fail("unknown species '" + p->species + "'");
    double years = clampd(num(op, "years", 1), 0, 100);
    double age_before = p->age_years;
    double health_before = p->health;
    double height_before = plant_height(*p);
    double wilt = wilt_index(*sp, p->moisture);
    p->age_years += years;
    double delta = wilt <= 0.3 ? 0.02 * years
                               : -0.08 * wilt * years;
    p->health = clampd(p->health + delta, 0.02, 1.0);
    if (p->grown) grow_plant(s, *p);
    return ok({{"plant", p->name},
               {"age_before", age_before},
               {"age_after", p->age_years},
               {"health_before", health_before},
               {"health_after", p->health},
               {"height_before", height_before},
               {"height_after", plant_height(*p)},
               {"wilt_index", wilt}});
}

VegetationResult season_set_op(Scene& s, const json& op) {
    std::string err;
    VegetationPlant* p = find_plant(s, op, err);
    if (!p) return fail(err);
    const SpeciesDef* sp = species_def(p->species);
    if (!sp) return fail("unknown species '" + p->species + "'");
    std::string season = lower(str(op, "season"));
    if (!known_season(season)) return fail("unknown season '" + season + "'");
    std::string before = p->season;
    double lf_before = leaf_fraction(*sp, before);
    p->season = season;
    double lf_after = leaf_fraction(*sp, season);
    // Leaf counts follow the seasonal fraction; nodes resync.
    if (p->grown) {
        for (auto& b : p->branches) {
            bool terminal = true;
            for (const auto& o : p->branches)
                if (o.parent == static_cast<int>(&b - &p->branches[0]))
                    terminal = false;
            if (terminal && b.state == "alive")
                b.leaf_count = static_cast<int>(std::llround(
                    sp->leaf_density * vlen(b.end - b.start) * lf_after *
                    p->health * p->leaf_thin_factor));
        }
        sync_plant_nodes(s, *p);
    }
    int leaf_nodes = 0;
    for (const auto& b : p->branches)
        if (!b.leaf_node.empty()) ++leaf_nodes;
    return ok({{"plant", p->name},
               {"season_before", before},
               {"season_after", season},
               {"leaf_fraction_before", lf_before},
               {"leaf_fraction_after", lf_after},
               {"season_colour", season_colour(*sp, season)},
               {"leaf_cluster_nodes", leaf_nodes},
               {"estimated_leaves", total_leaves(*p)}});
}

VegetationResult moisture_set_op(Scene& s, const json& op) {
    std::string err;
    VegetationPlant* p = find_plant(s, op, err);
    if (!p) return fail(err);
    const SpeciesDef* sp = species_def(p->species);
    if (!sp) return fail("unknown species '" + p->species + "'");
    double before = p->moisture;
    double wilt_before = wilt_index(*sp, before);
    p->moisture = clampd(num(op, "moisture", sp->water_need), 0, 1);
    return ok({{"plant", p->name},
               {"moisture_before", before},
               {"moisture_after", p->moisture},
               {"water_need", sp->water_need},
               {"wilt_before", wilt_before},
               {"wilt_after", wilt_index(*sp, p->moisture)}});
}

VegetationResult vegetation_prune_op(Scene& s, const json& op) {
    std::string err;
    VegetationPlant* p = find_plant(s, op, err);
    if (!p) return fail(err);
    std::string mode = lower(str(op, "mode", "dead"));
    int branches_before = static_cast<int>(p->branches.size());
    std::set<int> roots;
    if (mode == "dead") {
        for (size_t i = 0; i < p->branches.size(); ++i)
            if (p->branches[i].state == "dead" && p->branches[i].parent >= 0)
                roots.insert(static_cast<int>(i));
    } else if (mode == "crossing") {
        for (const auto& pair : crossing_pairs(*p))
            roots.insert(pair.value("branch_b", -1));
        roots.erase(-1);
        roots.erase(0);
    } else if (mode == "overlong") {
        for (size_t i = 0; i < p->branches.size(); ++i) {
            const Branch& b = p->branches[i];
            if (b.parent < 0) continue;
            double plen = vlen(p->branches[static_cast<size_t>(b.parent)].end -
                               p->branches[static_cast<size_t>(b.parent)].start);
            if (plen > 0 && vlen(b.end - b.start) > plen * 1.05)
                roots.insert(static_cast<int>(i));
        }
    } else if (mode == "branch") {
        int idx = static_cast<int>(num(op, "branch", -1));
        if (idx <= 0 || idx >= static_cast<int>(p->branches.size()))
            return fail("vegetation_prune branch= must name a non-trunk branch");
        roots.insert(idx);
    } else {
        return fail("unknown prune mode '" + mode +
                    "' (dead|crossing|overlong|branch)");
    }
    int removed = veg_prune_subtrees(s, *p, roots);
    return ok({{"plant", p->name},
               {"mode", mode},
               {"branches_before", branches_before},
               {"branches_after", static_cast<int>(p->branches.size())},
               {"removed_branches", removed},
               {"dead_branches_after", dead_count(*p)},
               {"crossings_after",
                static_cast<int>(crossing_pairs(*p).size())}});
}

VegetationResult branch_angle_repair_op(Scene& s, const json& op) {
    std::string err;
    VegetationPlant* p = find_plant(s, op, err);
    if (!p) return fail(err);
    const SpeciesDef* sp = species_def(p->species);
    if (!sp) return fail("unknown species '" + p->species + "'");
    double before = angle_stats(*p, *sp).mean_dev;
    int fixed = veg_fix_angles(s, *p, *sp);
    double after = angle_stats(*p, *sp).mean_dev;
    return ok({{"plant", p->name},
               {"target_angle_deg", sp->branch_angle_deg},
               {"mean_deviation_before_deg", before},
               {"mean_deviation_after_deg", after},
               {"branches_corrected", fixed}});
}

VegetationResult phyllotaxis_repair_op(Scene& s, const json& op) {
    std::string err;
    VegetationPlant* p = find_plant(s, op, err);
    if (!p) return fail(err);
    const SpeciesDef* sp = species_def(p->species);
    if (!sp) return fail("unknown species '" + p->species + "'");
    double before = phyllo_stats(*p, *sp).mean_dev;
    int fixed = veg_fix_phyllotaxis(s, *p, *sp);
    double after = phyllo_stats(*p, *sp).mean_dev;
    return ok({{"plant", p->name},
               {"target_divergence_deg", sp->phyllotaxis_deg},
               {"mean_deviation_before_deg", before},
               {"mean_deviation_after_deg", after},
               {"branches_rotated", fixed}});
}

VegetationResult canopy_thin_op(Scene& s, const json& op) {
    std::string err;
    VegetationPlant* p = find_plant(s, op, err);
    if (!p) return fail(err);
    double factor = clampd(num(op, "factor", 0.6), 0.05, 1.0);
    long leaves_before = total_leaves(*p);
    double thin_before = p->leaf_thin_factor;
    p->leaf_thin_factor = clampd(p->leaf_thin_factor * factor, 0.02, 1.0);
    for (auto& b : p->branches)
        b.leaf_count = static_cast<int>(std::llround(b.leaf_count * factor));
    if (p->grown) sync_plant_nodes(s, *p);
    return ok({{"plant", p->name},
               {"thin_factor_before", thin_before},
               {"thin_factor_after", p->leaf_thin_factor},
               {"estimated_leaves_before", leaves_before},
               {"estimated_leaves_after", total_leaves(*p)}});
}

VegetationResult root_extend_op(Scene& s, const json& op) {
    std::string err;
    VegetationPlant* p = find_plant(s, op, err);
    if (!p) return fail(err);
    const SpeciesDef* sp = species_def(p->species);
    if (!sp) return fail("unknown species '" + p->species + "'");
    double cr = canopy_radius(*p);
    if (cr <= 0.05 || p->roots.empty())
        return fail("plant has no grown canopy/roots to balance");
    double target_ratio = num(op, "target_ratio", sp->root_ratio);
    double spread_before = root_spread(*p);
    double ratio_before = spread_before / cr;
    double wanted = target_ratio * cr;
    double scale = spread_before > 0.01 ? wanted / spread_before : 1.0;
    scale = clampd(scale, 0.3, 3.0);
    for (auto& r : p->roots) {
        Vec3 rel_start = r.start - p->position;
        Vec3 rel_end = r.end - p->position;
        r.start = p->position +
                  Vec3{rel_start.x * static_cast<float>(scale), rel_start.y,
                       rel_start.z * static_cast<float>(scale)};
        r.end = p->position +
                Vec3{rel_end.x * static_cast<float>(scale), rel_end.y,
                     rel_end.z * static_cast<float>(scale)};
    }
    sync_plant_nodes(s, *p);
    return ok({{"plant", p->name},
               {"root_spread_before", spread_before},
               {"root_spread_after", root_spread(*p)},
               {"root_shoot_before", ratio_before},
               {"root_shoot_after", root_spread(*p) / cr},
               {"target_ratio", target_ratio}});
}

VegetationResult vegetation_transplant_op(Scene& s, const json& op) {
    std::string err;
    VegetationPlant* p = find_plant(s, op, err);
    if (!p) return fail(err);
    const SpeciesDef* sp = species_def(p->species);
    if (!sp) return fail("unknown species '" + p->species + "'");
    std::string biome = lower(str(op, "biome", p->biome));
    if (!known_biome(biome)) return fail("unknown biome '" + biome + "'");
    Vec3 dest = vec3_of(op, "position", p->position);
    bool fit_before = biome_allowed(*sp, p->biome);
    std::string biome_before = p->biome;
    Vec3 delta = dest - p->position;
    p->position = dest;
    p->biome = biome;
    for (auto& b : p->branches) {
        b.start += delta;
        b.end += delta;
    }
    for (auto& r : p->roots) {
        r.start += delta;
        r.end += delta;
    }
    if (p->grown) sync_plant_nodes(s, *p);
    return ok({{"plant", p->name},
               {"biome_before", biome_before},
               {"biome_after", biome},
               {"biome_fit_before", fit_before},
               {"biome_fit_after", biome_allowed(*sp, biome)},
               {"position", vec3_json(p->position)}});
}

VegetationResult vegetation_tend_op(Scene& s, const json& op) {
    std::string err;
    VegetationPlant* p = find_plant(s, op, err);
    if (!p) return fail(err);
    const SpeciesDef* sp = species_def(p->species);
    if (!sp) return fail("unknown species '" + p->species + "'");
    double health_before = p->health;
    double wilt_before = wilt_index(*sp, p->moisture);
    p->moisture = sp->water_need;
    p->health = clampd(p->health + 0.25, 0, 1);
    return ok({{"plant", p->name},
               {"health_before", health_before},
               {"health_after", p->health},
               {"wilt_before", wilt_before},
               {"wilt_after", wilt_index(*sp, p->moisture)},
               {"moisture_after", p->moisture},
               {"note", "watered to species optimum; dead branches "
                        "still need pruning"}});
}

VegetationResult vegetation_grove_plant_op(Scene& s, const json& op) {
    std::string prefix = str(op, "prefix", "Grove");
    std::string species = lower(str(op, "species", "oak"));
    const SpeciesDef* sp = species_def(species);
    if (!sp)
        return fail("unknown species '" + species + "' (known: " +
                    species_names() + ")");
    std::string biome = lower(str(op, "biome", "temperate"));
    if (!known_biome(biome)) return fail("unknown biome '" + biome + "'");
    if (!biome_allowed(*sp, biome))
        return fail(species + " does not belong in " + biome +
                    " (allowed: " + std::string(sp->biomes) +
                    "); grove refused, nothing planted");
    std::string season = lower(str(op, "season", "summer"));
    if (!known_season(season)) return fail("unknown season '" + season + "'");
    int count = static_cast<int>(clampd(num(op, "count", 6), 1, 40));
    double radius = clampd(num(op, "radius", 20), 1, 500);
    double min_spacing = clampd(num(op, "min_spacing", 6), 0.5, 100);
    Vec3 centre = vec3_of(op, "position", Vec3{0, 0, 0});
    int seed = static_cast<int>(num(op, "seed", 3));
    Rng rng(seed);
    std::vector<Vec3> spots;
    for (int tries = 0; tries < count * 200 &&
                        static_cast<int>(spots.size()) < count;
         ++tries) {
        double a = rng.range(0, 2 * kPi);
        double r = radius * std::sqrt(rng.next());
        Vec3 spot{centre.x + static_cast<float>(std::cos(a) * r), centre.y,
                  centre.z + static_cast<float>(std::sin(a) * r)};
        bool clear = true;
        for (const auto& o : spots)
            if (std::hypot(static_cast<double>(spot.x - o.x),
                           static_cast<double>(spot.z - o.z)) < min_spacing)
                clear = false;
        if (clear) spots.push_back(spot);
    }
    if (spots.empty())
        return fail("no spot satisfied min_spacing in the grove radius");
    json planted = json::array();
    for (size_t i = 0; i < spots.size(); ++i) {
        VegetationPlant p;
        p.name = s.unique_name(prefix + "_" + std::to_string(i + 1));
        p.species = species;
        p.biome = biome;
        p.season = season;
        p.position = spots[i];
        p.age_years = clampd(num(op, "age_years", 12), 0.1, 500);
        p.health = clampd(num(op, "health", 0.9), 0, 1);
        p.moisture = clampd(num(op, "moisture", sp->water_need), 0, 1);
        p.seed = seed + static_cast<int>(i) * 17;
        s.vegetation_plants.push_back(p);
        grow_plant(s, s.vegetation_plants.back());
        planted.push_back(s.vegetation_plants.back().name);
    }
    double actual_min = 1e9;
    for (size_t i = 0; i < spots.size(); ++i)
        for (size_t j = i + 1; j < spots.size(); ++j)
            actual_min = std::min(
                actual_min,
                std::hypot(static_cast<double>(spots[i].x - spots[j].x),
                           static_cast<double>(spots[i].z - spots[j].z)));
    return ok({{"planted", planted},
               {"count", static_cast<int>(spots.size())},
               {"requested", count},
               {"species", species},
               {"biome", biome},
               {"min_spacing_requested", min_spacing},
               {"min_spacing_actual", spots.size() > 1 ? actual_min : 0}});
}

// --- v8 slice 2: vegetation feedback -------------------------------------
// Growth responds to MEASURED light/space. Sky visibility is
// raycast from each alive terminal branch end over a
// cosine-weighted golden-spiral hemisphere against real scene
// triangles (own ray-triangle code, same method as the v7
// daylight slice in architecture.cpp, which does not export its
// raycaster). The plant's own branch/leaf/root nodes are
// excluded; other plants and all other scene geometry block.
// Crowding is the measured segment-segment distance to the
// nearest other-plant branch. The response — light_factor from
// measured sky vs declared species shade_tolerance,
// space_factor from measured crowding over a declared crowding
// radius, phototropism bend toward the mean unblocked-ray
// direction at declared strength, suppression below declared
// thresholds with declared leaf loss — is stated, not
// botanical. Deterministic: fixed sample spiral, sorted
// blocker tie-break, no RNG.
namespace {

// Declared share of the species height-curve increment
// allocated to one terminal's extension length per step.
const double kTerminalElongationShare = 0.35;

struct VegTri {
    Vec3 a, b, c;
};
struct VegNodeTris {
    std::string name;
    Vec3 lo{0, 0, 0}, hi{0, 0, 0};
    std::vector<VegTri> tris;
};
using VegSoup = std::vector<VegNodeTris>;

// World-space triangles grouped by node with an AABB per node
// for ray rejection. Built fresh per measurement batch so a
// step always raycasts current geometry.
VegSoup veg_build_soup(Scene& s) {
    VegSoup soup;
    for (size_t ni = 0; ni < s.nodes.size(); ++ni) {
        const Node& n = s.nodes[ni];
        if (n.mesh < 0 || n.mesh >= static_cast<int>(s.meshes.size()))
            continue;
        const Mesh& m = s.meshes[static_cast<size_t>(n.mesh)];
        Mat4 wm = s.world_matrix(static_cast<int>(ni));
        VegNodeTris nt;
        nt.name = n.name;
        bool first = true;
        for (const Face& f : m.faces) {
            for (size_t k = 2; k < f.v.size(); ++k) {
                if (f.v[0] >= m.positions.size() ||
                    f.v[k - 1] >= m.positions.size() ||
                    f.v[k] >= m.positions.size())
                    continue;
                VegTri tri{transform_point(wm, m.positions[f.v[0]]),
                           transform_point(wm, m.positions[f.v[k - 1]]),
                           transform_point(wm, m.positions[f.v[k]])};
                for (Vec3 v : {tri.a, tri.b, tri.c}) {
                    if (first) {
                        nt.lo = v;
                        nt.hi = v;
                        first = false;
                    } else {
                        nt.lo.x = std::min(nt.lo.x, v.x);
                        nt.lo.y = std::min(nt.lo.y, v.y);
                        nt.lo.z = std::min(nt.lo.z, v.z);
                        nt.hi.x = std::max(nt.hi.x, v.x);
                        nt.hi.y = std::max(nt.hi.y, v.y);
                        nt.hi.z = std::max(nt.hi.z, v.z);
                    }
                }
                nt.tris.push_back(tri);
            }
        }
        if (!nt.tris.empty()) soup.push_back(std::move(nt));
    }
    return soup;
}
bool veg_ray_aabb(Vec3 o, Vec3 d, Vec3 lo, Vec3 hi) {
    double tmin = 0, tmax = 1e18;
    const double ov[3] = {o.x, o.y, o.z};
    const double dv[3] = {d.x, d.y, d.z};
    const double lov[3] = {lo.x, lo.y, lo.z};
    const double hiv[3] = {hi.x, hi.y, hi.z};
    for (int i = 0; i < 3; ++i) {
        if (std::fabs(dv[i]) < 1e-12) {
            if (ov[i] < lov[i] || ov[i] > hiv[i]) return false;
        } else {
            double t1 = (lov[i] - ov[i]) / dv[i];
            double t2 = (hiv[i] - ov[i]) / dv[i];
            if (t1 > t2) std::swap(t1, t2);
            tmin = std::max(tmin, t1);
            tmax = std::min(tmax, t2);
            if (tmin > tmax) return false;
        }
    }
    return true;
}
// Moller-Trumbore, double-sided (leaf spheres block from
// inside too — a terminal inside a neighbour's canopy is
// shaded, measured as such).
bool veg_ray_tri(Vec3 o, Vec3 d, const VegTri& tri, double& t) {
    Vec3 e1 = tri.b - tri.a, e2 = tri.c - tri.a;
    Vec3 p = cross(d, e2);
    double det = dot(e1, p);
    if (std::fabs(det) < 1e-12) return false;
    double inv = 1.0 / det;
    Vec3 sv = o - tri.a;
    double u = dot(sv, p) * inv;
    if (u < -1e-9 || u > 1 + 1e-9) return false;
    Vec3 q = cross(sv, e1);
    double v = dot(d, q) * inv;
    if (v < -1e-9 || u + v > 1 + 1e-9) return false;
    t = dot(e2, q) * inv;
    return t > 1e-4;
}
std::set<std::string> veg_own_nodes(const VegetationPlant& p) {
    std::set<std::string> ex;
    for (const auto& b : p.branches) {
        if (!b.node.empty()) ex.insert(b.node);
        if (!b.leaf_node.empty()) ex.insert(b.leaf_node);
    }
    for (const auto& r : p.roots)
        if (!r.node.empty()) ex.insert(r.node);
    return ex;
}
std::vector<int> veg_alive_terminals(const VegetationPlant& p) {
    std::vector<int> out;
    for (size_t i = 0; i < p.branches.size(); ++i) {
        if (p.branches[i].state != "alive") continue;
        bool terminal = true;
        for (const auto& o : p.branches)
            if (o.parent == static_cast<int>(i)) terminal = false;
        if (terminal) out.push_back(static_cast<int>(i));
    }
    return out;
}

struct TerminalLight {
    int branch = -1;
    double sky = 0;              // measured visible-sky fraction
    std::string blocker;         // main blocker node, "" if none
    int blocked_rays = 0;
    Vec3 open_dir{0, 1, 0};      // mean unblocked-ray direction
    double crowd_dist = -1;      // -1: no other plant
    std::string nearest_plant;
    int nearest_branch = -1;
};

std::vector<TerminalLight> veg_measure(Scene& s, const VegetationPlant& p,
                                       const VegSoup& soup, int samples) {
    std::set<std::string> exclude = veg_own_nodes(p);
    std::vector<TerminalLight> out;
    const double golden = 2.399963229728653;
    for (int bi : veg_alive_terminals(p)) {
        const Branch& b = p.branches[static_cast<size_t>(bi)];
        TerminalLight m;
        m.branch = bi;
        Vec3 origin = b.end + Vec3{0, 0.02f, 0};
        double weighted = 0, total = 0;
        Vec3 open_sum{0, 0, 0};
        double open_weight = 0;
        std::map<std::string, int> blockers;
        for (int i = 0; i < samples; ++i) {
            double u = (i + 0.5) / samples;  // cos(theta) in (0,1]
            double r = std::sqrt(std::max(0.0, 1 - u * u));
            double phi = i * golden;
            Vec3 d{static_cast<float>(r * std::cos(phi)),
                   static_cast<float>(u),
                   static_cast<float>(r * std::sin(phi))};
            d = vnorm(d);
            double w = u;  // cosine weight vs horizontal plane
            total += w;
            double best = 1e18;
            std::string hit;
            for (const auto& nt : soup) {
                if (exclude.count(nt.name)) continue;
                if (!veg_ray_aabb(origin, d, nt.lo, nt.hi)) continue;
                for (const auto& tri : nt.tris) {
                    double t;
                    if (veg_ray_tri(origin, d, tri, t) && t < best) {
                        best = t;
                        hit = nt.name;
                    }
                }
            }
            if (best > 1e17) {
                weighted += w;
                open_sum += d * static_cast<float>(w);
                open_weight += w;
            } else {
                blockers[hit]++;
                ++m.blocked_rays;
            }
        }
        m.sky = total > 0 ? weighted / total : 0;
        if (open_weight > 1e-12) m.open_dir = vnorm(open_sum);
        int best_count = 0;
        for (const auto& kv : blockers)
            if (kv.second > best_count) {
                best_count = kv.second;
                m.blocker = kv.first;
            }
        for (const auto& o : s.vegetation_plants) {
            if (o.name == p.name) continue;
            for (size_t j = 0; j < o.branches.size(); ++j) {
                double d = seg_seg_dist(b.start, b.end, o.branches[j].start,
                                        o.branches[j].end);
                if (m.crowd_dist < 0 || d < m.crowd_dist) {
                    m.crowd_dist = d;
                    m.nearest_plant = o.name;
                    m.nearest_branch = static_cast<int>(j);
                }
            }
        }
        out.push_back(m);
    }
    return out;
}

struct GrowthParams {
    int steps = 1;
    double years_per_step = 1;
    int samples = 128;
    double shade_threshold = 0.25;
    double crowding_radius = 0;  // 0 = auto (declared, per plant)
    double crowding_threshold = 0.25;
    double phototropism = 0.35;
    double suppressed_leaf_loss = 0.5;
};

// Refuse-don't-clamp on every declared bound except samples,
// which clamps to 16..1024 as stated in the op contract.
bool veg_parse_params(const json& op, bool mutating, GrowthParams& gp,
                      std::string& err) {
    gp.samples = static_cast<int>(clampd(num(op, "samples", 128), 16, 1024));
    gp.shade_threshold = num(op, "shade_threshold", 0.25);
    if (gp.shade_threshold < 0 || gp.shade_threshold > 1) {
        err = "shade_threshold " + std::to_string(gp.shade_threshold) +
              " outside 0..1";
        return false;
    }
    if (op.contains("crowding_radius")) {
        gp.crowding_radius = num(op, "crowding_radius", 0);
        if (gp.crowding_radius <= 0) {
            err = "crowding_radius must be > 0";
            return false;
        }
    }
    if (!mutating) return true;
    double steps = num(op, "steps", 1);
    if (steps < 1 || steps > 50 || steps != std::floor(steps)) {
        err = "steps " + std::to_string(steps) + " outside 1..50";
        return false;
    }
    gp.steps = static_cast<int>(steps);
    gp.years_per_step = num(op, "years_per_step", 1);
    if (gp.years_per_step <= 0 || gp.years_per_step > 50) {
        err = "years_per_step " + std::to_string(gp.years_per_step) +
              " outside (0, 50]";
        return false;
    }
    gp.crowding_threshold = num(op, "crowding_threshold", 0.25);
    if (gp.crowding_threshold < 0 || gp.crowding_threshold > 1) {
        err = "crowding_threshold outside 0..1";
        return false;
    }
    gp.phototropism = num(op, "phototropism", 0.35);
    if (gp.phototropism < 0 || gp.phototropism > 1) {
        err = "phototropism outside 0..1";
        return false;
    }
    gp.suppressed_leaf_loss = num(op, "suppressed_leaf_loss", 0.5);
    if (gp.suppressed_leaf_loss < 0 || gp.suppressed_leaf_loss > 1) {
        err = "suppressed_leaf_loss outside 0..1";
        return false;
    }
    return true;
}
// Declared auto radius: half the measured canopy radius,
// floored so saplings still feel neighbours.
double veg_crowding_radius(const VegetationPlant& p,
                           const GrowthParams& gp) {
    if (gp.crowding_radius > 0) return gp.crowding_radius;
    return std::max(0.5, 0.5 * canopy_radius(p));
}
double veg_light_factor(const SpeciesDef& sp, double sky) {
    return clampd(sky / (1.0 - sp.shade_tolerance), 0, 1);
}
double veg_space_factor(const TerminalLight& m, double crowd_radius) {
    if (m.crowd_dist < 0) return 1;
    return clampd(m.crowd_dist / crowd_radius, 0, 1);
}
const char* kFeedbackModel =
    "measured visible-sky fraction (cosine-weighted golden-"
    "spiral hemisphere raycast vs real scene triangles, own "
    "plant excluded) + measured crowding distance, answered by "
    "declared species shade_tolerance / crowding radius / "
    "phototropism / suppression thresholds; not a botanical "
    "simulation";
bool veg_check_grown(const VegetationPlant& p, std::string& err) {
    if (!p.grown || p.branches.empty()) {
        err = "plant '" + p.name + "' is not grown (vegetation_grow first)";
        return false;
    }
    if (veg_alive_terminals(p).empty()) {
        err = "plant '" + p.name + "' has no alive terminal branches";
        return false;
    }
    return true;
}
json veg_measure_summary(const std::vector<TerminalLight>& ms,
                         double shade_threshold, double crowd_radius) {
    double sky_sum = 0, sky_min = 1;
    int shaded = 0, crowded = 0;
    double min_crowd = -1;
    std::map<std::string, int> blockers;
    for (const auto& m : ms) {
        sky_sum += m.sky;
        sky_min = std::min(sky_min, m.sky);
        if (m.sky < shade_threshold) ++shaded;
        if (m.crowd_dist >= 0) {
            if (m.crowd_dist < crowd_radius) ++crowded;
            if (min_crowd < 0 || m.crowd_dist < min_crowd)
                min_crowd = m.crowd_dist;
        }
        if (!m.blocker.empty()) blockers[m.blocker] += m.blocked_rays;
    }
    std::string main_blocker;
    int best = 0;
    for (const auto& kv : blockers)
        if (kv.second > best) {
            best = kv.second;
            main_blocker = kv.first;
        }
    json out = {{"terminals", static_cast<int>(ms.size())},
                {"mean_sky_fraction",
                 ms.empty() ? 0 : sky_sum / static_cast<double>(ms.size())},
                {"min_sky_fraction", ms.empty() ? 0 : sky_min},
                {"shaded_terminals", shaded},
                {"crowded_terminals", crowded},
                {"main_blocker", main_blocker.empty()
                                     ? json(nullptr)
                                     : json(main_blocker)}};
    out["min_crowding_distance"] =
        min_crowd < 0 ? json(nullptr) : json(min_crowd);
    return out;
}

struct StepOutcome {
    int extended = 0;
    int suppressed = 0;
    double extension_sum = 0;
    double bend_sum_deg = 0;
    json suppressed_list = json::array();
};

// Apply one growth step to one plant from measurements taken
// BEFORE any plant moved this step. Age advances here; node
// sync is the caller's job (after every plant has moved).
StepOutcome veg_apply_step(VegetationPlant& p,
                           const std::vector<TerminalLight>& ms,
                           const GrowthParams& gp, int step_index) {
    StepOutcome out;
    const SpeciesDef* sp = species_def(p.species);
    double crowd_radius = veg_crowding_radius(p, gp);
    // Base elongation from the species height curve derivative
    // dh/dage = max_height*growth_rate*exp(-growth_rate*age),
    // declared terminal share of the increment.
    double base = sp->max_height * sp->growth_rate *
                  std::exp(-sp->growth_rate * p.age_years) *
                  gp.years_per_step * kTerminalElongationShare;
    double lf = leaf_fraction(*sp, p.season);
    for (const auto& m : ms) {
        Branch& b = p.branches[static_cast<size_t>(m.branch)];
        double light = veg_light_factor(*sp, m.sky);
        double space = veg_space_factor(m, crowd_radius);
        bool shade_suppressed = m.sky < gp.shade_threshold;
        bool crowd_suppressed =
            m.crowd_dist >= 0 && space < gp.crowding_threshold;
        if (shade_suppressed || crowd_suppressed) {
            // Named by the dominant measured limiter.
            const char* reason =
                (crowd_suppressed && space <= light) ? "crowding" : "shade";
            int leaves_before = b.leaf_count;
            b.leaf_count = static_cast<int>(std::llround(
                b.leaf_count * (1.0 - gp.suppressed_leaf_loss)));
            ++out.suppressed;
            json entry = {{"step", step_index},
                          {"plant", p.name},
                          {"branch", m.branch},
                          {"reason", reason},
                          {"sky_fraction", m.sky},
                          {"light_factor", light},
                          {"space_factor", space},
                          {"leaves_before", leaves_before},
                          {"leaves_after", b.leaf_count}};
            entry["crowding_distance"] =
                m.crowd_dist < 0 ? json(nullptr) : json(m.crowd_dist);
            entry["nearest_plant"] = m.nearest_plant.empty()
                                         ? json(nullptr)
                                         : json(m.nearest_plant);
            entry["main_blocker"] =
                m.blocker.empty() ? json(nullptr) : json(m.blocker);
            out.suppressed_list.push_back(entry);
            continue;
        }
        double elongation = base * light * space;
        Vec3 dir_old = vnorm(b.end - b.start);
        Vec3 dir_new = dir_old;
        if (gp.phototropism > 0 && vlen(m.open_dir) > 1e-9)
            dir_new = vnorm(dir_old *
                                static_cast<float>(1.0 - gp.phototropism) +
                            m.open_dir *
                                static_cast<float>(gp.phototropism));
        out.bend_sum_deg += angle_between_deg(dir_old, dir_new);
        b.end += dir_new * static_cast<float>(elongation);
        double new_len = vlen(b.end - b.start);
        // Leaf count recomputed from new length * measured sky.
        b.leaf_count = static_cast<int>(std::llround(
            sp->leaf_density * new_len * lf * p.health *
            p.leaf_thin_factor * m.sky));
        ++out.extended;
        out.extension_sum += elongation;
    }
    p.age_years += gp.years_per_step;
    return out;
}
json veg_plant_before(const VegetationPlant& p) {
    return {{"height", plant_height(p)},
            {"canopy_radius", canopy_radius(p)},
            {"estimated_leaves", total_leaves(p)},
            {"age_years", p.age_years}};
}

}  // namespace

VegetationResult vegetation_light_report_op(Scene& s, const json& op) {
    std::string err;
    VegetationPlant* p = find_plant(s, op, err);
    if (!p) return fail(err);
    GrowthParams gp;
    if (!veg_parse_params(op, false, gp, err)) return fail(err);
    if (!veg_check_grown(*p, err)) return fail(err);
    const SpeciesDef* sp = species_def(p->species);
    if (!sp) return fail("unknown species '" + p->species + "'");
    VegSoup soup = veg_build_soup(s);
    auto ms = veg_measure(s, *p, soup, gp.samples);
    double crowd_radius = veg_crowding_radius(*p, gp);
    json terminals = json::array();
    for (const auto& m : ms) {
        const Branch& b = p->branches[static_cast<size_t>(m.branch)];
        json entry = {{"branch", m.branch},
                      {"end", vec3_json(b.end)},
                      {"sky_fraction", m.sky},
                      {"light_factor", veg_light_factor(*sp, m.sky)},
                      {"blocked_rays", m.blocked_rays},
                      {"samples", gp.samples},
                      {"space_factor", veg_space_factor(m, crowd_radius)},
                      {"shaded", m.sky < gp.shade_threshold},
                      {"crowded", m.crowd_dist >= 0 &&
                                      m.crowd_dist < crowd_radius}};
        entry["main_blocker"] =
            m.blocker.empty() ? json(nullptr) : json(m.blocker);
        entry["crowding_distance"] =
            m.crowd_dist < 0 ? json(nullptr) : json(m.crowd_dist);
        entry["nearest_plant"] = m.nearest_plant.empty()
                                     ? json(nullptr)
                                     : json(m.nearest_plant);
        entry["nearest_branch"] = m.nearest_branch < 0
                                      ? json(nullptr)
                                      : json(m.nearest_branch);
        terminals.push_back(entry);
    }
    json data = veg_measure_summary(ms, gp.shade_threshold, crowd_radius);
    data["plant"] = p->name;
    data["species"] = p->species;
    data["shade_tolerance_declared"] = sp->shade_tolerance;
    data["shade_threshold"] = gp.shade_threshold;
    data["crowding_radius"] = crowd_radius;
    data["crowding_radius_declared"] = gp.crowding_radius > 0;
    data["samples"] = gp.samples;
    data["terminals_detail"] = terminals;
    data["model"] = kFeedbackModel;
    return ok(data);
}

VegetationResult vegetation_growth_step_op(Scene& s, const json& op) {
    std::string err;
    VegetationPlant* p = find_plant(s, op, err);
    if (!p) return fail(err);
    GrowthParams gp;
    if (!veg_parse_params(op, true, gp, err)) return fail(err);
    if (!veg_check_grown(*p, err)) return fail(err);
    const SpeciesDef* sp = species_def(p->species);
    if (!sp) return fail("unknown species '" + p->species + "'");
    json before = veg_plant_before(*p);
    double mean_sky_before = 0, mean_sky_after = 0;
    int extended = 0, suppressed = 0;
    double extension_sum = 0, bend_sum = 0;
    json suppressed_list = json::array();
    json per_step = json::array();
    for (int step = 0; step < gp.steps; ++step) {
        VegSoup soup = veg_build_soup(s);
        auto ms = veg_measure(s, *p, soup, gp.samples);
        double sky_sum = 0;
        for (const auto& m : ms) sky_sum += m.sky;
        double mean_sky =
            ms.empty() ? 0 : sky_sum / static_cast<double>(ms.size());
        if (step == 0) mean_sky_before = mean_sky;
        StepOutcome out = veg_apply_step(*p, ms, gp, step);
        // Sync after each step so the next step raycasts the
        // geometry this step actually produced.
        sync_plant_nodes(s, *p);
        extended += out.extended;
        suppressed += out.suppressed;
        extension_sum += out.extension_sum;
        bend_sum += out.bend_sum_deg;
        for (const auto& e : out.suppressed_list)
            suppressed_list.push_back(e);
        per_step.push_back({{"step", step},
                            {"mean_sky_fraction", mean_sky},
                            {"extended", out.extended},
                            {"suppressed", out.suppressed},
                            {"extension_total", out.extension_sum}});
    }
    {
        VegSoup soup = veg_build_soup(s);
        auto ms = veg_measure(s, *p, soup, gp.samples);
        double sky_sum = 0;
        for (const auto& m : ms) sky_sum += m.sky;
        mean_sky_after =
            ms.empty() ? 0 : sky_sum / static_cast<double>(ms.size());
    }
    json after = veg_plant_before(*p);
    before["mean_sky_fraction"] = mean_sky_before;
    after["mean_sky_fraction"] = mean_sky_after;
    return ok({{"plant", p->name},
               {"species", p->species},
               {"shade_tolerance_declared", sp->shade_tolerance},
               {"steps", gp.steps},
               {"years_per_step", gp.years_per_step},
               {"samples", gp.samples},
               {"shade_threshold", gp.shade_threshold},
               {"crowding_threshold", gp.crowding_threshold},
               {"phototropism_declared", gp.phototropism},
               {"before", before},
               {"after", after},
               {"extended_terminals", extended},
               {"suppressed_terminals", suppressed},
               {"suppressed", suppressed_list},
               {"extension_total", extension_sum},
               {"mean_extension",
                extended ? extension_sum / extended : 0},
               {"mean_bend_deg", extended ? bend_sum / extended : 0},
               {"per_step", per_step},
               {"model", kFeedbackModel}},
              "growth step applied to " + p->name);
}

VegetationResult vegetation_grove_growth_step_op(Scene& s, const json& op) {
    if (s.vegetation_plants.empty())
        return fail("no plants declared (vegetation_declare first)");
    GrowthParams gp;
    std::string err;
    if (!veg_parse_params(op, true, gp, err)) return fail(err);
    // Validate every plant before mutating any.
    for (const auto& p : s.vegetation_plants) {
        if (!veg_check_grown(p, err)) return fail(err);
        if (!species_def(p.species))
            return fail("unknown species '" + p.species + "'");
    }
    struct PlantRun {
        json before;
        double mean_sky_before = 0;
        int extended = 0, suppressed = 0;
        double extension_sum = 0, bend_sum = 0;
        json suppressed_list = json::array();
    };
    std::vector<PlantRun> runs(s.vegetation_plants.size());
    for (size_t i = 0; i < s.vegetation_plants.size(); ++i)
        runs[i].before = veg_plant_before(s.vegetation_plants[i]);
    json per_step = json::array();
    for (int step = 0; step < gp.steps; ++step) {
        // Fair competition: measure every plant against the
        // same scene before moving any of them.
        VegSoup soup = veg_build_soup(s);
        std::vector<std::vector<TerminalLight>> all;
        for (const auto& p : s.vegetation_plants)
            all.push_back(veg_measure(s, p, soup, gp.samples));
        json step_plants = json::array();
        for (size_t i = 0; i < s.vegetation_plants.size(); ++i) {
            VegetationPlant& p = s.vegetation_plants[i];
            double sky_sum = 0;
            for (const auto& m : all[i]) sky_sum += m.sky;
            double mean_sky = all[i].empty()
                                  ? 0
                                  : sky_sum /
                                        static_cast<double>(all[i].size());
            if (step == 0) runs[i].mean_sky_before = mean_sky;
            StepOutcome out = veg_apply_step(p, all[i], gp, step);
            runs[i].extended += out.extended;
            runs[i].suppressed += out.suppressed;
            runs[i].extension_sum += out.extension_sum;
            runs[i].bend_sum += out.bend_sum_deg;
            for (const auto& e : out.suppressed_list)
                runs[i].suppressed_list.push_back(e);
            step_plants.push_back({{"plant", p.name},
                                   {"mean_sky_fraction", mean_sky},
                                   {"extended", out.extended},
                                   {"suppressed", out.suppressed},
                                   {"extension_total", out.extension_sum}});
        }
        for (auto& p : s.vegetation_plants) sync_plant_nodes(s, p);
        per_step.push_back({{"step", step}, {"plants", step_plants}});
    }
    VegSoup soup = veg_build_soup(s);
    json plants = json::array();
    int extended = 0, suppressed = 0;
    for (size_t i = 0; i < s.vegetation_plants.size(); ++i) {
        VegetationPlant& p = s.vegetation_plants[i];
        auto ms = veg_measure(s, p, soup, gp.samples);
        double sky_sum = 0;
        for (const auto& m : ms) sky_sum += m.sky;
        json before = runs[i].before;
        before["mean_sky_fraction"] = runs[i].mean_sky_before;
        json after = veg_plant_before(p);
        after["mean_sky_fraction"] =
            ms.empty() ? 0 : sky_sum / static_cast<double>(ms.size());
        extended += runs[i].extended;
        suppressed += runs[i].suppressed;
        plants.push_back(
            {{"plant", p.name},
             {"species", p.species},
             {"before", before},
             {"after", after},
             {"extended_terminals", runs[i].extended},
             {"suppressed_terminals", runs[i].suppressed},
             {"suppressed", runs[i].suppressed_list},
             {"extension_total", runs[i].extension_sum},
             {"mean_extension", runs[i].extended
                                    ? runs[i].extension_sum /
                                          runs[i].extended
                                    : 0},
             {"mean_bend_deg",
              runs[i].extended ? runs[i].bend_sum / runs[i].extended : 0}});
    }
    return ok({{"plants", plants},
               {"plant_count", static_cast<int>(plants.size())},
               {"steps", gp.steps},
               {"years_per_step", gp.years_per_step},
               {"samples", gp.samples},
               {"shade_threshold", gp.shade_threshold},
               {"crowding_threshold", gp.crowding_threshold},
               {"phototropism_declared", gp.phototropism},
               {"extended_terminals", extended},
               {"suppressed_terminals", suppressed},
               {"per_step", per_step},
               {"model", kFeedbackModel}},
              "grove growth step applied");
}

VegetationResult vegetation_repair_pass_op(Scene& s, const json& op) {
    std::string err;
    VegetationPlant* p = find_plant(s, op, err);
    if (!p) return fail(err);
    const SpeciesDef* sp = species_def(p->species);
    if (!sp) return fail("unknown species '" + p->species + "'");
    json issues_before = audit_issues(s, *p);
    double score_before = audit_score(s, *p);
    double angle_before = angle_stats(*p, *sp).mean_dev;
    double phyllo_before = phyllo_stats(*p, *sp).mean_dev;
    // Prune dead, correct angles and phyllotaxis, water to optimum.
    std::set<int> dead;
    for (size_t i = 0; i < p->branches.size(); ++i)
        if (p->branches[i].state == "dead" && p->branches[i].parent >= 0)
            dead.insert(static_cast<int>(i));
    int pruned = veg_prune_subtrees(s, *p, dead);
    int angles_fixed = veg_fix_angles(s, *p, *sp);
    int phyllo_fixed = veg_fix_phyllotaxis(s, *p, *sp);
    if (wilt_index(*sp, p->moisture) > 0.5) p->moisture = sp->water_need;
    if (p->health < 0.4) p->health = 0.4;
    json issues_after = audit_issues(s, *p);
    return ok({{"plant", p->name},
               {"issues_before", issues_before},
               {"issues_after", issues_after},
               {"score_before", score_before},
               {"score_after", audit_score(s, *p)},
               {"pruned_branches", pruned},
               {"angles_corrected", angles_fixed},
               {"phyllotaxis_rotated", phyllo_fixed},
               {"angle_deviation_before_deg", angle_before},
               {"angle_deviation_after_deg",
                angle_stats(*p, *sp).mean_dev},
               {"phyllotaxis_deviation_before_deg", phyllo_before},
               {"phyllotaxis_deviation_after_deg",
                phyllo_stats(*p, *sp).mean_dev}});
}

}  // namespace kiln
