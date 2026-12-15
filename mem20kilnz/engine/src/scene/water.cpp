#include "water.hpp"

#include "scene.hpp"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <utility>

namespace kiln {
namespace {

using nlohmann::json;
constexpr double kPi = 3.14159265358979323846;
constexpr double kGravity = 9.81;

WaterResult fail(const std::string& m) {
    WaterResult r;
    r.ok = false;
    r.message = m;
    return r;
}
WaterResult ok(json data, const std::string& m = "") {
    WaterResult r;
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

// --- declared kind model -----------------------------------------------------
// Stated constants, not hydrology: typical wave amplitude and
// wavelength, mean flow speed, base foam coverage, clarity and
// tide range for the kind.
struct KindDef {
    const char* name;
    double wave_amp, wave_length, flow_speed, foam_base, clarity, tide_amp;
};
const KindDef kKinds[] = {
    {"pond",      0.02, 2.0,  0.00, 0.010, 0.80, 0.00},
    {"lake",      0.08, 6.0,  0.05, 0.030, 0.70, 0.05},
    {"river",     0.05, 3.0,  0.80, 0.080, 0.50, 0.00},
    {"ocean",     0.35, 18.0, 0.30, 0.120, 0.85, 0.80},
    {"pool",      0.01, 1.0,  0.00, 0.005, 0.95, 0.00},
    {"waterfall", 0.15, 2.0,  1.50, 0.350, 0.60, 0.00},
    {"marsh",     0.02, 2.0,  0.02, 0.050, 0.30, 0.10},
};
const KindDef* kind_def(const std::string& name) {
    const std::string n = lower(name);
    for (const auto& k : kKinds)
        if (n == k.name) return &k;
    return nullptr;
}
std::string kind_names() {
    std::string s;
    for (const auto& k : kKinds) {
        if (!s.empty()) s += ", ";
        s += k.name;
    }
    return s;
}

double surface_area(const WaterBody& b) { return b.width * b.depth; }
double steepness(const WaterBody& b) {
    return b.wave_length > 0 ? b.wave_amp / b.wave_length : 0;
}
// Breaking threshold for the stated model: real gravity waves
// break near height/wavelength 0.14, i.e. amplitude/wavelength
// ~0.07 here; we name it, not simulate it.
constexpr double kBreakingSteepness = 0.07;
double expected_foam(const WaterBody& b) {
    if (b.foam_target >= 0) return clampd(b.foam_target, 0, 0.9);
    const KindDef* k = kind_def(b.kind);
    double base = k ? k->foam_base : 0.03;
    double extra = std::max(0.0, steepness(b) - 0.03) * 2.0;
    return clampd(base + extra, 0, 0.6);
}
constexpr double kFoamPatchRadius = 0.5;
double foam_patch_area() { return kPi * kFoamPatchRadius * kFoamPatchRadius; }
double foam_coverage(const WaterBody& b) {
    double a = surface_area(b);
    return a > 0 ? static_cast<double>(b.foam_nodes.size()) *
                       foam_patch_area() / a
                 : 0;
}
double tide_level_now(const WaterBody& b) {
    return b.level + b.tide_amp * std::sin(b.tide_phase);
}

WaterBody* find_body(Scene& s, const json& op, std::string& err) {
    std::string name = str(op, "water");
    if (name.empty()) name = str(op, "body");
    if (name.empty()) name = str(op, "name");
    if (name.empty()) name = str(op, "target");
    if (name.empty()) {
        if (s.water_bodies.size() == 1) return &s.water_bodies.front();
        err = "name the water body (water=...)";
        return nullptr;
    }
    for (auto& b : s.water_bodies)
        if (b.name == name) return &b;
    err = "no water body named '" + name + "'";
    return nullptr;
}

struct Rng {
    uint64_t state;
    explicit Rng(int seed)
        : state(static_cast<uint64_t>(seed) * 2654435761ull + 999331ull) {}
    double next() {
        state = state * 6364136223846793005ull + 1442695040888963407ull;
        return static_cast<double>((state >> 33) & 0x7fffffff) /
               static_cast<double>(0x80000000);
    }
    double range(double lo, double hi) { return lo + (hi - lo) * next(); }
};

// --- geometry sync -----------------------------------------------------------
// Surface is a real plane node at the mean level; foam patches
// are flattened spheres; splash markers and ripple rings are
// torus/sphere nodes. The scene shows what the numbers say.
std::string add_prim(Scene& s, const std::string& base, PrimType type,
                     Vec3 centre, Vec3 size, int segments = 16) {
    Mesh mesh = make_primitive(type, size, segments);
    mesh.name = base + "_mesh";
    s.meshes.push_back(std::move(mesh));
    Node n;
    n.name = s.unique_name(base);
    n.type = NodeType::Mesh;
    n.mesh = static_cast<int>(s.meshes.size()) - 1;
    n.translation = centre;
    std::string name = n.name;
    s.add_node(n);
    return name;
}
void remove_node_named(Scene& s, std::string& name) {
    if (!name.empty()) {
        int idx = s.find_node(name);
        if (idx >= 0) s.remove_node_at(idx);
        name.clear();
    }
}
void remove_body_nodes(Scene& s, WaterBody& b) {
    for (auto& n : b.surface_nodes) remove_node_named(s, n);
    b.surface_nodes.clear();
    for (auto& n : b.foam_nodes) remove_node_named(s, n);
    b.foam_nodes.clear();
    for (auto& e : b.splashes) remove_node_named(s, e.node);
    for (auto& e : b.ripples) remove_node_named(s, e.node);
}
void sync_surface_level(Scene& s, WaterBody& b) {
    for (const auto& name : b.surface_nodes) {
        int idx = s.find_node(name);
        if (idx >= 0)
            s.nodes[static_cast<size_t>(idx)].translation.y =
                static_cast<float>(b.level);
    }
    for (const auto& name : b.foam_nodes) {
        int idx = s.find_node(name);
        if (idx >= 0)
            s.nodes[static_cast<size_t>(idx)].translation.y =
                static_cast<float>(b.level + 0.02);
    }
}
void rebuild_foam(Scene& s, WaterBody& b) {
    for (auto& n : b.foam_nodes) remove_node_named(s, n);
    b.foam_nodes.clear();
    double target = expected_foam(b);
    int count = static_cast<int>(std::llround(
        target * surface_area(b) / foam_patch_area()));
    count = std::max(0, std::min(count, 400));
    Rng rng(b.seed * 7 + 13);
    for (int i = 0; i < count; ++i) {
        double x = b.position.x + rng.range(-b.width / 2, b.width / 2);
        double z = b.position.z + rng.range(-b.depth / 2, b.depth / 2);
        b.foam_nodes.push_back(add_prim(
            s, b.name + "_foam", PrimType::Sphere,
            Vec3{static_cast<float>(x), static_cast<float>(b.level + 0.02),
                 static_cast<float>(z)},
            Vec3{static_cast<float>(2 * kFoamPatchRadius), 0.04f,
                 static_cast<float>(2 * kFoamPatchRadius)},
            10));
    }
}
void generate_surface(Scene& s, WaterBody& b) {
    for (auto& n : b.surface_nodes) remove_node_named(s, n);
    b.surface_nodes.clear();
    b.surface_nodes.push_back(add_prim(
        s, b.name + "_surface", PrimType::Plane,
        Vec3{b.position.x, static_cast<float>(b.level), b.position.z},
        Vec3{static_cast<float>(b.width), 1,
             static_cast<float>(b.depth)},
        1));
    rebuild_foam(s, b);
    b.generated = true;
}

json body_summary(const WaterBody& b) {
    return json{{"name", b.name},
                {"kind", b.kind},
                {"width", b.width},
                {"depth", b.depth},
                {"level", b.level},
                {"target_level", b.target_level},
                {"wave_amp", b.wave_amp},
                {"wave_length", b.wave_length},
                {"steepness", steepness(b)},
                {"flow_speed", b.flow_speed},
                {"foam_coverage", foam_coverage(b)},
                {"expected_foam", expected_foam(b)},
                {"clarity", b.clarity},
                {"tide_amp", b.tide_amp},
                {"generated", b.generated},
                {"surface_nodes", b.surface_nodes.size()},
                {"foam_nodes", b.foam_nodes.size()},
                {"splashes", b.splashes.size()},
                {"ripples", b.ripples.size()}};
}

// Analytic flow field: uniform current plus a declared
// divergence source/sink term. Sampled on a grid; divergence is
// measured numerically from the samples, not echoed back.
void flow_at(const WaterBody& b, double x, double z, double& vx,
             double& vz) {
    double dir = b.flow_dir_deg * kPi / 180.0;
    vx = b.flow_speed * std::cos(dir);
    vz = b.flow_speed * std::sin(dir);
    // Rotational shear (divergence-free) so the field is not a
    // constant: speed eases toward the banks.
    double across = b.depth > 0 ? (z - b.position.z) / (b.depth / 2) : 0;
    double ease = 1.0 - 0.4 * clampd(across * across, 0, 1);
    vx *= ease;
    vz *= ease;
    // Declared source/sink: radial outflow proportional to
    // divergence — this is what flow_repair removes.
    vx += b.flow_divergence * (x - b.position.x) / std::max(1.0, b.width);
    vz += b.flow_divergence * (z - b.position.z) / std::max(1.0, b.depth);
}
double measured_divergence(const WaterBody& b) {
    const int n = 9;
    double total = 0;
    int samples = 0;
    double hx = b.width / n, hz = b.depth / n;
    for (int i = 1; i < n - 1; ++i) {
        for (int j = 1; j < n - 1; ++j) {
            double x = b.position.x - b.width / 2 + hx * i;
            double z = b.position.z - b.depth / 2 + hz * j;
            double vxp, vzp, vxm, vzm, tmp;
            flow_at(b, x + hx, z, vxp, tmp);
            flow_at(b, x - hx, z, vxm, tmp);
            flow_at(b, x, z + hz, tmp, vzp);
            flow_at(b, x, z - hz, tmp, vzm);
            total += (vxp - vxm) / (2 * hx) + (vzp - vzm) / (2 * hz);
            ++samples;
        }
    }
    return samples ? total / samples : 0;
}

json audit_issues(const WaterBody& b) {
    json issues = json::array();
    if (!b.generated) issues.push_back("not_generated");
    if (std::abs(b.level - b.target_level) > 0.05)
        issues.push_back("waterline_off_target");
    if (steepness(b) > kBreakingSteepness &&
        foam_coverage(b) < expected_foam(b) * 0.5)
        issues.push_back("breaking_waves_unfoamed");
    if (b.generated &&
        std::abs(foam_coverage(b) - expected_foam(b)) >
            std::max(0.03, expected_foam(b) * 0.6))
        issues.push_back("foam_coverage_off");
    if (std::abs(measured_divergence(b)) > 0.01)
        issues.push_back("flow_divergent");
    const KindDef* k = kind_def(b.kind);
    if (k && k->flow_speed > 0.2 && b.flow_speed < 0.05)
        issues.push_back("current_missing_for_kind");
    if (b.level + b.tide_amp > b.bank_height)
        issues.push_back("tide_overtops_bank");
    for (const auto& e : b.splashes)
        if (e.speed > 12) issues.push_back("splash_implausible:" + e.name);
    if (b.clarity < 0 || b.clarity > 1)
        issues.push_back("clarity_out_of_range");
    return issues;
}

}  // namespace

// --- serialization -----------------------------------------------------------

json water_bodies_to_json(const std::vector<WaterBody>& bodies) {
    json arr = json::array();
    for (const auto& b : bodies) {
        json j;
        j["name"] = b.name;
        j["kind"] = b.kind;
        j["position"] = json::array({b.position.x, b.position.y, b.position.z});
        j["width"] = b.width;
        j["depth"] = b.depth;
        j["level"] = b.level;
        j["target_level"] = b.target_level;
        j["bank_height"] = b.bank_height;
        j["water_depth"] = b.water_depth;
        j["wave_amp"] = b.wave_amp;
        j["wave_length"] = b.wave_length;
        j["wave_dir_deg"] = b.wave_dir_deg;
        j["flow_speed"] = b.flow_speed;
        j["flow_dir_deg"] = b.flow_dir_deg;
        j["flow_divergence"] = b.flow_divergence;
        j["foam_target"] = b.foam_target;
        j["clarity"] = b.clarity;
        j["tide_amp"] = b.tide_amp;
        j["tide_phase"] = b.tide_phase;
        j["seed"] = b.seed;
        j["generated"] = b.generated;
        j["surface_nodes"] = b.surface_nodes;
        j["foam_nodes"] = b.foam_nodes;
        j["splashes"] = json::array();
        for (const auto& e : b.splashes)
            j["splashes"].push_back(json{{"name", e.name}, {"x", e.x},
                                         {"z", e.z}, {"speed", e.speed},
                                         {"angle_deg", e.angle_deg},
                                         {"droplets", e.droplets},
                                         {"node", e.node}});
        j["ripples"] = json::array();
        for (const auto& e : b.ripples)
            j["ripples"].push_back(json{{"name", e.name}, {"x", e.x},
                                        {"z", e.z},
                                        {"amplitude", e.amplitude},
                                        {"radius", e.radius},
                                        {"node", e.node}});
        arr.push_back(j);
    }
    return arr;
}

void water_bodies_from_json(const json& j, std::vector<WaterBody>& bodies) {
    bodies.clear();
    if (!j.is_array()) return;
    for (const auto& e : j) {
        WaterBody b;
        b.name = e.value("name", std::string());
        b.kind = e.value("kind", std::string("lake"));
        if (e.contains("position") && e["position"].is_array() &&
            e["position"].size() >= 3)
            b.position = Vec3{e["position"][0].get<float>(),
                              e["position"][1].get<float>(),
                              e["position"][2].get<float>()};
        b.width = e.value("width", 20.0);
        b.depth = e.value("depth", 14.0);
        b.level = e.value("level", 0.0);
        b.target_level = e.value("target_level", b.level);
        b.bank_height = e.value("bank_height", 1.2);
        b.water_depth = e.value("water_depth", 2.0);
        b.wave_amp = e.value("wave_amp", 0.08);
        b.wave_length = e.value("wave_length", 6.0);
        b.wave_dir_deg = e.value("wave_dir_deg", 0.0);
        b.flow_speed = e.value("flow_speed", 0.05);
        b.flow_dir_deg = e.value("flow_dir_deg", 0.0);
        b.flow_divergence = e.value("flow_divergence", 0.0);
        b.foam_target = e.value("foam_target", -1.0);
        b.clarity = e.value("clarity", 0.7);
        b.tide_amp = e.value("tide_amp", 0.05);
        b.tide_phase = e.value("tide_phase", 0.0);
        b.seed = e.value("seed", 1);
        b.generated = e.value("generated", false);
        if (e.contains("surface_nodes") && e["surface_nodes"].is_array())
            for (const auto& n : e["surface_nodes"])
                b.surface_nodes.push_back(n.get<std::string>());
        if (e.contains("foam_nodes") && e["foam_nodes"].is_array())
            for (const auto& n : e["foam_nodes"])
                b.foam_nodes.push_back(n.get<std::string>());
        if (e.contains("splashes") && e["splashes"].is_array())
            for (const auto& se : e["splashes"]) {
                WaterSplash sp;
                sp.name = se.value("name", std::string());
                sp.x = se.value("x", 0.0);
                sp.z = se.value("z", 0.0);
                sp.speed = se.value("speed", 3.0);
                sp.angle_deg = se.value("angle_deg", 60.0);
                sp.droplets = se.value("droplets", 24);
                sp.node = se.value("node", std::string());
                b.splashes.push_back(sp);
            }
        if (e.contains("ripples") && e["ripples"].is_array())
            for (const auto& re : e["ripples"]) {
                WaterRipple rp;
                rp.name = re.value("name", std::string());
                rp.x = re.value("x", 0.0);
                rp.z = re.value("z", 0.0);
                rp.amplitude = re.value("amplitude", 0.05);
                rp.radius = re.value("radius", 1.0);
                rp.node = re.value("node", std::string());
                b.ripples.push_back(rp);
            }
        bodies.push_back(std::move(b));
    }
}

// --- read-only ops -----------------------------------------------------------

WaterResult water_body_list_op(Scene& s, const json& op) {
    (void)op;
    json arr = json::array();
    for (const auto& b : s.water_bodies) arr.push_back(body_summary(b));
    return ok(json{{"bodies", arr}, {"count", arr.size()}});
}

WaterResult water_body_inspect_op(Scene& s, const json& op) {
    std::string err;
    WaterBody* b = find_body(s, op, err);
    if (!b) return fail(err);
    json d = body_summary(*b);
    d["bank_height"] = b->bank_height;
    d["water_depth"] = b->water_depth;
    d["wave_dir_deg"] = b->wave_dir_deg;
    d["flow_dir_deg"] = b->flow_dir_deg;
    d["flow_divergence"] = b->flow_divergence;
    d["tide_phase"] = b->tide_phase;
    d["seed"] = b->seed;
    d["model"] = "declared kind model; analytic waves/flow, no fluid "
                 "simulation";
    return ok(d);
}

WaterResult waterline_report_op(Scene& s, const json& op) {
    std::string err;
    WaterBody* b = find_body(s, op, err);
    if (!b) return fail(err);
    double off = b->level - b->target_level;
    return ok(json{{"water", b->name},
                   {"level", b->level},
                   {"target_level", b->target_level},
                   {"offset", off},
                   {"abs_offset", std::abs(off)},
                   {"on_target", std::abs(off) <= 0.05},
                   {"crest_level", b->level + b->wave_amp},
                   {"trough_level", b->level - b->wave_amp},
                   {"bank_height", b->bank_height},
                   {"freeboard_to_bank", b->bank_height - b->level}});
}

WaterResult water_surface_report_op(Scene& s, const json& op) {
    std::string err;
    WaterBody* b = find_body(s, op, err);
    if (!b) return fail(err);
    return ok(json{{"water", b->name},
                   {"area", surface_area(*b)},
                   {"width", b->width},
                   {"depth", b->depth},
                   {"generated", b->generated},
                   {"surface_nodes", b->surface_nodes.size()},
                   {"rms_height", b->wave_amp / std::sqrt(2.0)},
                   {"roughness", steepness(*b)},
                   {"foam_coverage", foam_coverage(*b)},
                   {"model", "flat plane at mean level; roughness is "
                             "wave steepness, not displaced geometry"}});
}

WaterResult wave_spectrum_report_op(Scene& s, const json& op) {
    std::string err;
    WaterBody* b = find_body(s, op, err);
    if (!b) return fail(err);
    const KindDef* k = kind_def(b->kind);
    double st = steepness(*b);
    // Deep-water dispersion, stated model: c = sqrt(g*L/2pi).
    double celerity = std::sqrt(kGravity * b->wave_length / (2 * kPi));
    return ok(json{{"water", b->name},
                   {"kind", b->kind},
                   {"wave_amp", b->wave_amp},
                   {"wave_length", b->wave_length},
                   {"wave_dir_deg", b->wave_dir_deg},
                   {"steepness", st},
                   {"breaking", st > kBreakingSteepness},
                   {"breaking_threshold", kBreakingSteepness},
                   {"celerity", celerity},
                   {"period_s", b->wave_length / std::max(0.01, celerity)},
                   {"kind_typical_amp", k ? k->wave_amp : 0},
                   {"amp_vs_kind", k && k->wave_amp > 0
                                        ? b->wave_amp / k->wave_amp
                                        : 0}});
}

WaterResult foam_coverage_report_op(Scene& s, const json& op) {
    std::string err;
    WaterBody* b = find_body(s, op, err);
    if (!b) return fail(err);
    double cov = foam_coverage(*b), exp = expected_foam(*b);
    return ok(json{{"water", b->name},
                   {"foam_coverage", cov},
                   {"expected_foam", exp},
                   {"coverage_error", cov - exp},
                   {"foam_patches", b->foam_nodes.size()},
                   {"foam_sound",
                    std::abs(cov - exp) <= std::max(0.03, exp * 0.6)},
                   {"model", "expected = kind base + breaking-steepness "
                             "term; coverage measured from patch nodes"}});
}

WaterResult flow_field_report_op(Scene& s, const json& op) {
    std::string err;
    WaterBody* b = find_body(s, op, err);
    if (!b) return fail(err);
    double div = measured_divergence(*b);
    double vx, vz;
    flow_at(*b, b->position.x, b->position.z, vx, vz);
    return ok(json{{"water", b->name},
                   {"flow_speed", b->flow_speed},
                   {"flow_dir_deg", b->flow_dir_deg},
                   {"centre_velocity", json::array({vx, vz})},
                   {"measured_divergence", div},
                   {"declared_divergence", b->flow_divergence},
                   {"divergence_free", std::abs(div) <= 0.01},
                   {"model", "analytic field sampled 9x9; divergence by "
                             "central differences"}});
}

WaterResult current_report_op(Scene& s, const json& op) {
    std::string err;
    WaterBody* b = find_body(s, op, err);
    if (!b) return fail(err);
    const KindDef* k = kind_def(b->kind);
    double typical = k ? k->flow_speed : 0;
    bool present = typical <= 0.2 || b->flow_speed >= 0.05;
    // Transit time across the extent along the flow direction.
    double dir = b->flow_dir_deg * kPi / 180.0;
    double along = std::abs(std::cos(dir)) * b->width +
                   std::abs(std::sin(dir)) * b->depth;
    return ok(json{{"water", b->name},
                   {"kind", b->kind},
                   {"flow_speed", b->flow_speed},
                   {"kind_typical_speed", typical},
                   {"current_present", present},
                   {"transit_time_s",
                    b->flow_speed > 0.001 ? along / b->flow_speed : 0},
                   {"discharge_proxy",
                    b->flow_speed * b->water_depth *
                        (std::abs(std::cos(dir)) * b->depth +
                         std::abs(std::sin(dir)) * b->width)}});
}

WaterResult splash_report_op(Scene& s, const json& op) {
    std::string err;
    WaterBody* b = find_body(s, op, err);
    if (!b) return fail(err);
    json arr = json::array();
    bool all_plausible = true;
    for (const auto& e : b->splashes) {
        double a = e.angle_deg * kPi / 180.0;
        double vy = e.speed * std::sin(a);
        double max_h = vy * vy / (2 * kGravity);
        double range = e.speed * e.speed * std::sin(2 * a) / kGravity;
        bool plausible = e.speed <= 12 && max_h <= 8;
        all_plausible = all_plausible && plausible;
        arr.push_back(json{{"name", e.name},
                           {"speed", e.speed},
                           {"angle_deg", e.angle_deg},
                           {"droplets", e.droplets},
                           {"max_height", max_h},
                           {"range", range},
                           {"flight_time_s", 2 * vy / kGravity},
                           {"plausible", plausible}});
    }
    return ok(json{{"water", b->name},
                   {"splashes", arr},
                   {"count", arr.size()},
                   {"all_plausible", all_plausible},
                   {"model", "ballistic droplets, g=9.81; plausible = "
                             "speed<=12 and apex<=8"}});
}

WaterResult buoyancy_report_op(Scene& s, const json& op) {
    std::string err;
    WaterBody* b = find_body(s, op, err);
    if (!b) return fail(err);
    double density = num(op, "density", 600);   // kg/m^3 of the floater
    double height = num(op, "height", 1.0);     // floater height
    double frac = clampd(density / 1000.0, 0, 1.5);
    bool floats = density < 1000;
    return ok(json{{"water", b->name},
                   {"density", density},
                   {"height", height},
                   {"floats", floats},
                   {"submerged_fraction", frac},
                   {"draft", floats ? frac * height : height},
                   {"freeboard", floats ? (1 - frac) * height : 0},
                   {"waterline_y",
                    b->level + (floats ? (1 - frac) * height : 0)},
                   {"model", "Archimedes on declared density vs water "
                             "1000 kg/m^3; box floater"}});
}

WaterResult waterline_contact_report_op(Scene& s, const json& op) {
    std::string err;
    WaterBody* b = find_body(s, op, err);
    if (!b) return fail(err);
    double oy = num(op, "object_y", b->level);       // object centre height
    double oh = num(op, "object_height", 1.0);
    double bottom = oy - oh / 2, top = oy + oh / 2;
    double submerged = clampd((b->level - bottom) / std::max(0.001, oh), 0, 1);
    return ok(json{{"water", b->name},
                   {"level", b->level},
                   {"object_bottom", bottom},
                   {"object_top", top},
                   {"submerged_fraction", submerged},
                   {"touching_waterline", bottom < b->level && top > b->level},
                   {"wet_band_height",
                    clampd(b->level + b->wave_amp - bottom, 0, oh)}});
}

WaterResult shoreline_report_op(Scene& s, const json& op) {
    std::string err;
    WaterBody* b = find_body(s, op, err);
    if (!b) return fail(err);
    double perim = 2 * (b->width + b->depth);
    return ok(json{{"water", b->name},
                   {"perimeter", perim},
                   {"area", surface_area(*b)},
                   {"perimeter_area_ratio", perim / surface_area(*b)},
                   {"foam_edge_length", perim * foam_coverage(*b)},
                   {"freeboard_to_bank", b->bank_height - b->level},
                   {"model", "rectangular extent shoreline; foam edge = "
                             "perimeter x coverage"}});
}

WaterResult water_clarity_report_op(Scene& s, const json& op) {
    std::string err;
    WaterBody* b = find_body(s, op, err);
    if (!b) return fail(err);
    double k = (1 - clampd(b->clarity, 0, 1)) * 2.0;  // attenuation /unit
    double vis = k > 0.001 ? -std::log(0.05) / k : 999.0;
    return ok(json{{"water", b->name},
                   {"clarity", b->clarity},
                   {"attenuation_per_unit", k},
                   {"visibility_depth", std::min(vis, 999.0)},
                   {"transmittance_at_depth",
                    std::exp(-k * b->water_depth)},
                   {"bottom_visible", vis >= b->water_depth},
                   {"model", "Beer-Lambert, k=(1-clarity)*2; visibility "
                             "at 5% transmittance"}});
}

WaterResult tide_report_op(Scene& s, const json& op) {
    std::string err;
    WaterBody* b = find_body(s, op, err);
    if (!b) return fail(err);
    double now = tide_level_now(*b);
    double high = b->level + b->tide_amp;
    return ok(json{{"water", b->name},
                   {"level", b->level},
                   {"tide_amp", b->tide_amp},
                   {"tide_phase", b->tide_phase},
                   {"level_now", now},
                   {"high_tide_level", high},
                   {"low_tide_level", b->level - b->tide_amp},
                   {"bank_height", b->bank_height},
                   {"overtops_bank", high > b->bank_height},
                   {"margin_at_high_tide", b->bank_height - high}});
}

WaterResult water_volume_report_op(Scene& s, const json& op) {
    std::string err;
    WaterBody* b = find_body(s, op, err);
    if (!b) return fail(err);
    double vol = surface_area(*b) * b->water_depth;
    return ok(json{{"water", b->name},
                   {"area", surface_area(*b)},
                   {"mean_depth", b->water_depth},
                   {"volume", vol},
                   {"mass_kg_proxy", vol * 1000},
                   {"model", "rectangular extent x declared mean depth"}});
}

WaterResult ripple_report_op(Scene& s, const json& op) {
    std::string err;
    WaterBody* b = find_body(s, op, err);
    if (!b) return fail(err);
    json arr = json::array();
    for (const auto& e : b->ripples) {
        double decayed = e.amplitude * std::exp(-e.radius / 5.0);
        arr.push_back(json{{"name", e.name},
                           {"amplitude", e.amplitude},
                           {"radius", e.radius},
                           {"decayed_amplitude", decayed},
                           {"visible", decayed > 0.005}});
    }
    return ok(json{{"water", b->name},
                   {"ripples", arr},
                   {"count", arr.size()},
                   {"model", "amplitude decays exp(-radius/5)"}});
}

WaterResult water_audit_op(Scene& s, const json& op) {
    std::string err;
    WaterBody* b = find_body(s, op, err);
    if (!b) return fail(err);
    json issues = audit_issues(*b);
    return ok(json{{"water", b->name},
                   {"issues", issues},
                   {"issue_count", issues.size()},
                   {"sound", issues.empty()}});
}

WaterResult water_gate_op(Scene& s, const json& op) {
    std::string err;
    WaterBody* b = find_body(s, op, err);
    if (!b) return fail(err);
    json issues = audit_issues(*b);
    double score = clampd(1.0 - 0.2 * static_cast<double>(issues.size()), 0, 1);
    return ok(json{{"water", b->name},
                   {"score", score},
                   {"pass", issues.empty()},
                   {"issues", issues}});
}

// --- mutating ops ------------------------------------------------------------

WaterResult water_body_declare_op(Scene& s, const json& op) {
    std::string name = str(op, "name");
    if (name.empty()) name = str(op, "water");
    if (name.empty()) return fail("name the water body (name=...)");
    for (const auto& b : s.water_bodies)
        if (b.name == name) return fail("water body '" + name + "' exists");
    std::string kind = lower(str(op, "kind", "lake"));
    const KindDef* k = kind_def(kind);
    if (!k)
        return fail("unknown water kind '" + kind + "' (known: " +
                    kind_names() + ")");
    WaterBody b;
    b.name = name;
    b.kind = kind;
    b.position = vec3_of(op, "position", Vec3{0, 0, 0});
    b.width = num(op, "width", 20);
    b.depth = num(op, "depth", 14);
    if (b.width <= 0 || b.depth <= 0)
        return fail("width and depth must be positive");
    b.level = num(op, "level", 0);
    b.target_level = num(op, "target_level", b.level);
    b.bank_height = num(op, "bank_height", b.level + 1.2);
    b.water_depth = num(op, "water_depth", 2);
    b.wave_amp = num(op, "wave_amp", k->wave_amp);
    b.wave_length = num(op, "wave_length", k->wave_length);
    b.wave_dir_deg = num(op, "wave_dir_deg", 0);
    b.flow_speed = num(op, "flow_speed", k->flow_speed);
    b.flow_dir_deg = num(op, "flow_dir_deg", 0);
    b.flow_divergence = num(op, "flow_divergence", 0);
    b.foam_target = num(op, "foam_target", -1);
    b.clarity = num(op, "clarity", k->clarity);
    b.tide_amp = num(op, "tide_amp", k->tide_amp);
    b.tide_phase = num(op, "tide_phase", 0);
    b.seed = static_cast<int>(num(op, "seed", 1));
    s.water_bodies.push_back(std::move(b));
    return ok(body_summary(s.water_bodies.back()));
}

WaterResult water_body_remove_op(Scene& s, const json& op) {
    std::string err;
    WaterBody* b = find_body(s, op, err);
    if (!b) return fail(err);
    std::string name = b->name;
    remove_body_nodes(s, *b);
    s.water_bodies.erase(
        std::remove_if(s.water_bodies.begin(), s.water_bodies.end(),
                       [&](const WaterBody& x) { return x.name == name; }),
        s.water_bodies.end());
    return ok(json{{"removed", name}, {"count", s.water_bodies.size()}});
}

WaterResult water_body_copy_op(Scene& s, const json& op) {
    std::string err;
    WaterBody* b = find_body(s, op, err);
    if (!b) return fail(err);
    std::string name = str(op, "new_name");
    if (name.empty()) name = b->name + "_copy";
    for (const auto& x : s.water_bodies)
        if (x.name == name) return fail("water body '" + name + "' exists");
    WaterBody copy = *b;
    copy.name = name;
    copy.position = vec3_of(op, "position", copy.position);
    copy.generated = false;
    copy.surface_nodes.clear();
    copy.foam_nodes.clear();
    for (auto& e : copy.splashes) e.node.clear();
    for (auto& e : copy.ripples) e.node.clear();
    s.water_bodies.push_back(std::move(copy));
    return ok(body_summary(s.water_bodies.back()));
}

WaterResult water_surface_generate_op(Scene& s, const json& op) {
    std::string err;
    WaterBody* b = find_body(s, op, err);
    if (!b) return fail(err);
    generate_surface(s, *b);
    json d = body_summary(*b);
    d["area"] = surface_area(*b);
    return ok(d);
}

WaterResult water_level_set_op(Scene& s, const json& op) {
    std::string err;
    WaterBody* b = find_body(s, op, err);
    if (!b) return fail(err);
    double before = b->level;
    b->level = num(op, "level", b->level);
    if (op.contains("target_level"))
        b->target_level = num(op, "target_level", b->target_level);
    sync_surface_level(s, *b);
    return ok(json{{"water", b->name},
                   {"level_before", before},
                   {"level", b->level},
                   {"target_level", b->target_level},
                   {"offset", b->level - b->target_level}});
}

WaterResult wave_preset_apply_op(Scene& s, const json& op) {
    std::string err;
    WaterBody* b = find_body(s, op, err);
    if (!b) return fail(err);
    std::string preset = lower(str(op, "preset", "calm"));
    double mult;
    if (preset == "calm") mult = 0.5;
    else if (preset == "chop") mult = 1.5;
    else if (preset == "swell") mult = 2.5;
    else if (preset == "storm") mult = 6.0;
    else return fail("unknown wave preset '" + preset +
                     "' (known: calm, chop, swell, storm)");
    const KindDef* k = kind_def(b->kind);
    double before_amp = b->wave_amp, before_steep = steepness(*b);
    b->wave_amp = (k ? k->wave_amp : 0.08) * mult;
    if (op.contains("wave_dir_deg"))
        b->wave_dir_deg = num(op, "wave_dir_deg", b->wave_dir_deg);
    return ok(json{{"water", b->name},
                   {"preset", preset},
                   {"wave_amp_before", before_amp},
                   {"wave_amp", b->wave_amp},
                   {"steepness_before", before_steep},
                   {"steepness", steepness(*b)},
                   {"breaking", steepness(*b) > kBreakingSteepness},
                   {"expected_foam", expected_foam(*b)}});
}

WaterResult flow_field_set_op(Scene& s, const json& op) {
    std::string err;
    WaterBody* b = find_body(s, op, err);
    if (!b) return fail(err);
    double before_div = measured_divergence(*b);
    if (op.contains("flow_speed"))
        b->flow_speed = num(op, "flow_speed", b->flow_speed);
    if (op.contains("flow_dir_deg"))
        b->flow_dir_deg = num(op, "flow_dir_deg", b->flow_dir_deg);
    if (op.contains("flow_divergence"))
        b->flow_divergence = num(op, "flow_divergence", b->flow_divergence);
    return ok(json{{"water", b->name},
                   {"flow_speed", b->flow_speed},
                   {"flow_dir_deg", b->flow_dir_deg},
                   {"divergence_before", before_div},
                   {"measured_divergence", measured_divergence(*b)}});
}

WaterResult foam_apply_op(Scene& s, const json& op) {
    std::string err;
    WaterBody* b = find_body(s, op, err);
    if (!b) return fail(err);
    if (op.contains("foam_target"))
        b->foam_target = num(op, "foam_target", b->foam_target);
    double before = foam_coverage(*b);
    if (!b->generated) generate_surface(s, *b);
    else rebuild_foam(s, *b);
    return ok(json{{"water", b->name},
                   {"coverage_before", before},
                   {"foam_coverage", foam_coverage(*b)},
                   {"expected_foam", expected_foam(*b)},
                   {"foam_patches", b->foam_nodes.size()}});
}

WaterResult splash_emit_op(Scene& s, const json& op) {
    std::string err;
    WaterBody* b = find_body(s, op, err);
    if (!b) return fail(err);
    WaterSplash e;
    e.name = str(op, "splash", b->name + "_splash" +
                                   std::to_string(b->splashes.size() + 1));
    e.x = num(op, "x", b->position.x);
    e.z = num(op, "z", b->position.z);
    e.speed = num(op, "speed", 3);
    e.angle_deg = num(op, "angle_deg", 60);
    e.droplets = static_cast<int>(num(op, "droplets", 24));
    if (e.speed < 0) return fail("splash speed must be >= 0");
    double a = e.angle_deg * kPi / 180.0;
    double vy = e.speed * std::sin(a);
    double max_h = vy * vy / (2 * kGravity);
    e.node = add_prim(s, e.name, PrimType::Sphere,
                      Vec3{static_cast<float>(e.x),
                           static_cast<float>(b->level + max_h),
                           static_cast<float>(e.z)},
                      Vec3{0.3f, 0.3f, 0.3f}, 10);
    b->splashes.push_back(e);
    return ok(json{{"water", b->name},
                   {"splash", e.name},
                   {"speed", e.speed},
                   {"max_height", max_h},
                   {"range", e.speed * e.speed * std::sin(2 * a) / kGravity},
                   {"plausible", e.speed <= 12 && max_h <= 8},
                   {"count", b->splashes.size()}});
}

WaterResult ripple_emit_op(Scene& s, const json& op) {
    std::string err;
    WaterBody* b = find_body(s, op, err);
    if (!b) return fail(err);
    WaterRipple e;
    e.name = str(op, "ripple", b->name + "_ripple" +
                                   std::to_string(b->ripples.size() + 1));
    e.x = num(op, "x", b->position.x);
    e.z = num(op, "z", b->position.z);
    e.amplitude = num(op, "amplitude", 0.05);
    e.radius = num(op, "radius", 1);
    e.node = add_prim(s, e.name, PrimType::Torus,
                      Vec3{static_cast<float>(e.x),
                           static_cast<float>(b->level + 0.01),
                           static_cast<float>(e.z)},
                      Vec3{static_cast<float>(2 * e.radius), 0.05f,
                           static_cast<float>(2 * e.radius)},
                      24);
    b->ripples.push_back(e);
    return ok(json{{"water", b->name},
                   {"ripple", e.name},
                   {"amplitude", e.amplitude},
                   {"radius", e.radius},
                   {"decayed_amplitude",
                    e.amplitude * std::exp(-e.radius / 5.0)},
                   {"count", b->ripples.size()}});
}

WaterResult tide_set_op(Scene& s, const json& op) {
    std::string err;
    WaterBody* b = find_body(s, op, err);
    if (!b) return fail(err);
    if (op.contains("tide_amp")) b->tide_amp = num(op, "tide_amp", b->tide_amp);
    if (op.contains("tide_phase"))
        b->tide_phase = num(op, "tide_phase", b->tide_phase);
    return ok(json{{"water", b->name},
                   {"tide_amp", b->tide_amp},
                   {"tide_phase", b->tide_phase},
                   {"level_now", tide_level_now(*b)},
                   {"high_tide_level", b->level + b->tide_amp},
                   {"overtops_bank", b->level + b->tide_amp > b->bank_height}});
}

WaterResult waterline_repair_op(Scene& s, const json& op) {
    std::string err;
    WaterBody* b = find_body(s, op, err);
    if (!b) return fail(err);
    double before = b->level - b->target_level;
    b->level = b->target_level;
    sync_surface_level(s, *b);
    return ok(json{{"water", b->name},
                   {"offset_before", before},
                   {"offset_after", b->level - b->target_level},
                   {"level", b->level}});
}

WaterResult foam_repair_op(Scene& s, const json& op) {
    std::string err;
    WaterBody* b = find_body(s, op, err);
    if (!b) return fail(err);
    double before = foam_coverage(*b);
    if (!b->generated) generate_surface(s, *b);
    else rebuild_foam(s, *b);
    return ok(json{{"water", b->name},
                   {"coverage_before", before},
                   {"foam_coverage", foam_coverage(*b)},
                   {"expected_foam", expected_foam(*b)},
                   {"foam_patches", b->foam_nodes.size()}});
}

WaterResult flow_repair_op(Scene& s, const json& op) {
    std::string err;
    WaterBody* b = find_body(s, op, err);
    if (!b) return fail(err);
    double before = measured_divergence(*b);
    b->flow_divergence = 0;
    const KindDef* k = kind_def(b->kind);
    if (k && k->flow_speed > 0.2 && b->flow_speed < 0.05)
        b->flow_speed = k->flow_speed;
    return ok(json{{"water", b->name},
                   {"divergence_before", before},
                   {"measured_divergence", measured_divergence(*b)},
                   {"flow_speed", b->flow_speed},
                   {"divergence_free",
                    std::abs(measured_divergence(*b)) <= 0.01}});
}

WaterResult water_calm_op(Scene& s, const json& op) {
    std::string err;
    WaterBody* b = find_body(s, op, err);
    if (!b) return fail(err);
    double before_amp = b->wave_amp, before_steep = steepness(*b);
    double target_steep = num(op, "target_steepness", 0.04);
    if (steepness(*b) > target_steep)
        b->wave_amp = target_steep * b->wave_length;
    if (b->generated) rebuild_foam(s, *b);
    return ok(json{{"water", b->name},
                   {"wave_amp_before", before_amp},
                   {"wave_amp", b->wave_amp},
                   {"steepness_before", before_steep},
                   {"steepness", steepness(*b)},
                   {"breaking", steepness(*b) > kBreakingSteepness}});
}

WaterResult water_repair_pass_op(Scene& s, const json& op) {
    std::string err;
    WaterBody* b = find_body(s, op, err);
    if (!b) return fail(err);
    json before = audit_issues(*b);
    if (!b->generated) generate_surface(s, *b);
    b->level = b->target_level;
    sync_surface_level(s, *b);
    b->flow_divergence = 0;
    const KindDef* k = kind_def(b->kind);
    if (k && k->flow_speed > 0.2 && b->flow_speed < 0.05)
        b->flow_speed = k->flow_speed;
    if (steepness(*b) > kBreakingSteepness)
        b->wave_amp = 0.04 * b->wave_length;
    if (b->level + b->tide_amp > b->bank_height)
        b->tide_amp = std::max(0.0, b->bank_height - b->level);
    b->clarity = clampd(b->clarity, 0, 1);
    rebuild_foam(s, *b);
    json after = audit_issues(*b);
    double score = clampd(1.0 - 0.2 * static_cast<double>(after.size()), 0, 1);
    return ok(json{{"water", b->name},
                   {"issues_before", before},
                   {"issues_after", after},
                   {"score", score},
                   {"pass", after.empty()}});
}

}  // namespace kiln
