#include "destruction.hpp"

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

DestructionResult fail(const std::string& m) {
    DestructionResult r;
    r.ok = false;
    r.message = m;
    return r;
}
DestructionResult ok(json data, const std::string& m = "") {
    DestructionResult r;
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
double vec_length(Vec3 v) {
    return std::sqrt(static_cast<double>(v.x) * v.x +
                     static_cast<double>(v.y) * v.y +
                     static_cast<double>(v.z) * v.z);
}

// --- declared material model -------------------------------------------------
// Stated constants, not perception or lab measurements: toughness
// scales how much declared energy a body absorbs before integrity
// falls, density gives mass from volume, cell_cv_target is the
// expected coefficient of variation of fracture-cell volumes
// (glass shatters into many uneven shards; metal tears into few,
// comparatively even pieces), default_cells is the partition size
// at unit fracture energy.
struct MaterialDef {
    const char* name;
    double toughness;
    double density;
    double cell_cv_target;
    int default_cells;
};
const MaterialDef kMaterials[] = {
    {"glass", 0.20, 2500, 0.90, 64},   {"ceramic", 0.35, 2400, 0.80, 48},
    {"ice", 0.25, 917, 0.85, 56},      {"stone", 0.80, 2600, 0.60, 32},
    {"concrete", 0.70, 2400, 0.65, 36},{"wood", 1.00, 600, 0.55, 24},
    {"metal", 2.50, 7800, 0.40, 12},
};
const MaterialDef* material_def(const std::string& name) {
    const std::string n = lower(name);
    for (const auto& m : kMaterials)
        if (n == m.name) return &m;
    return nullptr;
}
std::string material_names() {
    std::string s;
    for (const auto& m : kMaterials) {
        if (!s.empty()) s += ", ";
        s += m.name;
    }
    return s;
}

DestructionBody* find_body(Scene& s, const json& op, std::string& err) {
    std::string name = str(op, "body");
    if (name.empty()) name = str(op, "name");
    if (name.empty()) name = str(op, "target");
    if (name.empty()) {
        if (s.destruction_bodies.size() == 1)
            return &s.destruction_bodies.front();
        err = "name the destruction body (body=...)";
        return nullptr;
    }
    for (auto& b : s.destruction_bodies)
        if (b.name == name) return &b;
    err = "no destruction body named '" + name + "'";
    return nullptr;
}
const DestructionBody* find_body_const(const Scene& s,
                                       const std::string& name) {
    for (const auto& b : s.destruction_bodies)
        if (b.name == name) return &b;
    return nullptr;
}

// Target node centre and bounding size; falls back to unit cube at
// origin when the target node is gone (reports still work).
void target_bounds(const Scene& s, const DestructionBody& b, Vec3& centre,
                   Vec3& size) {
    centre = Vec3{0, 0.5f, 0};
    size = Vec3{1, 1, 1};
    const Node* n = s.node_by_name(b.target);
    if (!n) return;
    centre = n->translation;
    if (n->mesh >= 0 && n->mesh < static_cast<int>(s.meshes.size())) {
        const Mesh& m = s.meshes[static_cast<size_t>(n->mesh)];
        if (!m.positions.empty()) {
            Vec3 lo = m.positions[0], hi = m.positions[0];
            for (Vec3 p : m.positions) {
                lo.x = std::min(lo.x, p.x); lo.y = std::min(lo.y, p.y);
                lo.z = std::min(lo.z, p.z); hi.x = std::max(hi.x, p.x);
                hi.y = std::max(hi.y, p.y); hi.z = std::max(hi.z, p.z);
            }
            size = Vec3{std::max(0.01f, (hi.x - lo.x) * std::fabs(n->scale.x)),
                        std::max(0.01f, (hi.y - lo.y) * std::fabs(n->scale.y)),
                        std::max(0.01f, (hi.z - lo.z) * std::fabs(n->scale.z))};
            centre = Vec3{n->translation.x + (lo.x + hi.x) * 0.5f * n->scale.x,
                          n->translation.y + (lo.y + hi.y) * 0.5f * n->scale.y,
                          n->translation.z + (lo.z + hi.z) * 0.5f * n->scale.z};
        }
    }
}

double mass_of(const DestructionBody& b) { return b.density * b.volume; }
double frac_in_state(const DestructionBody& b, const std::string& state) {
    double f = 0;
    for (const auto& c : b.cells)
        if (c.state == state) f += c.volume_frac;
    return f;
}
int count_in_state(const DestructionBody& b, const std::string& state) {
    int n = 0;
    for (const auto& c : b.cells)
        if (c.state == state) ++n;
    return n;
}
double debris_volume(const DestructionBody& b) {
    double v = 0;
    for (const auto& d : b.debris) v += d.volume;
    return v;
}

// Deterministic LCG so a seed always partitions the same way.
struct Rng {
    uint64_t state;
    explicit Rng(int seed)
        : state(static_cast<uint64_t>(seed) * 2654435761ull + 12345ull) {}
    double next() {
        state = state * 6364136223846793005ull + 1442695040888963407ull;
        return static_cast<double>((state >> 33) & 0x7fffffff) /
               static_cast<double>(0x80000000);
    }
};

json body_summary(const DestructionBody& b) {
    return {{"body", b.name},
            {"target", b.target},
            {"material", b.material},
            {"integrity", b.integrity},
            {"volume", b.volume},
            {"mass", mass_of(b)},
            {"grounded", b.grounded},
            {"collapsed", b.collapsed},
            {"collapse_order", b.collapse_order},
            {"cells", static_cast<int>(b.cells.size())},
            {"cracked_frac", frac_in_state(b, "cracked")},
            {"detached_frac", frac_in_state(b, "detached")},
            {"debris_pieces", static_cast<int>(b.debris.size())},
            {"debris_volume", debris_volume(b)},
            {"supports", b.supports},
            {"damage_events", static_cast<int>(b.events.size())}};
}

// Support-graph helpers. supports lists bodies holding this one up.
bool reaches_ground(const Scene& s, const DestructionBody& b,
                    std::set<std::string>& seen) {
    if (b.grounded) return true;
    if (!seen.insert(b.name).second) return false;
    for (const auto& sup : b.supports) {
        const DestructionBody* sb = find_body_const(s, sup);
        if (sb && reaches_ground(s, *sb, seen)) return true;
    }
    return false;
}
// Mass resting on `name`: every body that (transitively) lists it
// as a support, each counted once.
double load_on(const Scene& s, const std::string& name) {
    double total = 0;
    std::set<std::string> counted;
    std::vector<std::string> frontier{name};
    while (!frontier.empty()) {
        std::string cur = frontier.back();
        frontier.pop_back();
        for (const auto& b : s.destruction_bodies) {
            if (counted.count(b.name)) continue;
            for (const auto& sup : b.supports) {
                if (sup == cur) {
                    counted.insert(b.name);
                    total += mass_of(b);
                    frontier.push_back(b.name);
                    break;
                }
            }
        }
    }
    return total;
}
// Sequence violations: a supported body ordered before (or without)
// a supporter that must fall first for it to fall at all.
json sequence_violations(const Scene& s) {
    json out = json::array();
    for (const auto& b : s.destruction_bodies) {
        for (const auto& sup : b.supports) {
            const DestructionBody* sb = find_body_const(s, sup);
            if (!sb) {
                out.push_back({{"body", b.name},
                               {"support", sup},
                               {"problem", "support body does not exist"}});
            } else if (b.collapse_order >= 0 && sb->collapse_order >= 0 &&
                       b.collapse_order < sb->collapse_order) {
                out.push_back(
                    {{"body", b.name},
                     {"support", sup},
                     {"problem", "collapses before its support"},
                     {"body_order", b.collapse_order},
                     {"support_order", sb->collapse_order}});
            }
        }
    }
    return out;
}

void remove_debris_nodes(Scene& s, DestructionBody& b) {
    for (const auto& d : b.debris) {
        int idx = s.find_node(d.node);
        if (idx >= 0) s.remove_node_at(idx);
    }
}

// Spawn debris for detached cells that have none yet. Returns the
// number spawned. Pieces are real cube nodes sized by volume.
int spawn_missing_debris(Scene& s, DestructionBody& b, double speed) {
    std::set<int> covered;
    for (const auto& d : b.debris) covered.insert(d.cell);
    Vec3 centre, size;
    target_bounds(s, b, centre, size);
    int spawned = 0;
    for (int i = 0; i < static_cast<int>(b.cells.size()); ++i) {
        const FractureCell& c = b.cells[static_cast<size_t>(i)];
        if (c.state != "detached" || covered.count(i)) continue;
        double vol = c.volume_frac * b.volume;
        float edge = static_cast<float>(std::cbrt(std::max(vol, 1e-9)));
        Mesh mesh = make_primitive(PrimType::Cube,
                                   Vec3{edge, edge, edge}, 1);
        mesh.name = b.name + "_debris_mesh_" + std::to_string(i);
        s.meshes.push_back(std::move(mesh));
        Node n;
        n.name = s.unique_name(b.name + "_debris_" + std::to_string(i));
        n.type = NodeType::Mesh;
        n.mesh = static_cast<int>(s.meshes.size()) - 1;
        n.translation = c.center;
        Vec3 out = c.center - centre;
        double len = vec_length(out);
        Vec3 dir = len > 1e-6 ? out / static_cast<float>(len)
                              : Vec3{0, 1, 0};
        DebrisPiece d;
        d.node = n.name;
        d.volume = vol;
        d.velocity = Vec3{dir.x * static_cast<float>(speed),
                          std::fabs(dir.y) * static_cast<float>(speed) +
                              static_cast<float>(speed * 0.5),
                          dir.z * static_cast<float>(speed)};
        d.rest = c.center;
        d.settled = false;
        d.cell = i;
        s.add_node(n);
        b.debris.push_back(d);
        ++spawned;
    }
    return spawned;
}

// Analytic ballistic settle to y = half-edge. Returns pieces settled.
int settle_debris(Scene& s, DestructionBody& b, double gravity) {
    int settled = 0;
    for (auto& d : b.debris) {
        if (d.settled) continue;
        Node* n = s.node_by_name(d.node);
        Vec3 p = n ? n->translation : d.rest;
        double half = 0.5 * std::cbrt(std::max(d.volume, 1e-9));
        double drop = std::max(0.0, static_cast<double>(p.y) - half);
        double vy = d.velocity.y;
        double t = (vy + std::sqrt(vy * vy + 2.0 * gravity * drop)) / gravity;
        d.rest = Vec3{p.x + d.velocity.x * static_cast<float>(t),
                      static_cast<float>(half),
                      p.z + d.velocity.z * static_cast<float>(t)};
        d.velocity = Vec3{0, 0, 0};
        d.settled = true;
        if (n) n->translation = d.rest;
        ++settled;
    }
    return settled;
}

json audit_issues(const Scene& s, const DestructionBody& b) {
    json issues = json::array();
    double detached_vol = frac_in_state(b, "detached") * b.volume;
    double dvol = debris_volume(b);
    if (b.cells.empty() && b.integrity < 0.999)
        issues.push_back({{"issue", "damaged_without_fracture_cells"},
                          {"integrity", b.integrity}});
    if (detached_vol > 1e-9 &&
        std::fabs(dvol - detached_vol) / detached_vol > 0.05)
        issues.push_back({{"issue", "debris_volume_not_conserved"},
                          {"detached_volume", detached_vol},
                          {"debris_volume", dvol},
                          {"error_frac", std::fabs(dvol - detached_vol) /
                                             detached_vol}});
    int airborne = 0;
    double max_speed = 0;
    for (const auto& d : b.debris) {
        if (!d.settled) ++airborne;
        max_speed = std::max(max_speed, vec_length(d.velocity));
        if (s.find_node(d.node) < 0)
            issues.push_back({{"issue", "debris_node_missing"},
                              {"node", d.node}});
    }
    if (airborne > 0)
        issues.push_back({{"issue", "airborne_debris"}, {"pieces", airborne}});
    if (max_speed > 30.0)
        issues.push_back({{"issue", "implausible_debris_speed"},
                          {"max_speed", max_speed},
                          {"cap", 30.0}});
    std::set<std::string> seen;
    if (!reaches_ground(s, b, seen))
        issues.push_back({{"issue", "no_load_path_to_ground"}});
    for (const auto& v : sequence_violations(s))
        if (v.value("body", "") == b.name)
            issues.push_back({{"issue", "collapse_sequence_violation"},
                              {"detail", v}});
    if (b.integrity <= 0.05 && !b.collapsed &&
        frac_in_state(b, "detached") < 0.5)
        issues.push_back({{"issue", "integrity_exhausted_not_collapsed"},
                          {"integrity", b.integrity}});
    return issues;
}

}  // namespace

// --- serialization -----------------------------------------------------------

json destruction_bodies_to_json(const std::vector<DestructionBody>& bodies) {
    json arr = json::array();
    for (const auto& b : bodies) {
        json cells = json::array();
        for (const auto& c : b.cells)
            cells.push_back({{"center", vec3_json(c.center)},
                             {"volume_frac", c.volume_frac},
                             {"state", c.state}});
        json debris = json::array();
        for (const auto& d : b.debris)
            debris.push_back({{"node", d.node},
                              {"volume", d.volume},
                              {"velocity", vec3_json(d.velocity)},
                              {"rest", vec3_json(d.rest)},
                              {"settled", d.settled},
                              {"cell", d.cell}});
        json events = json::array();
        for (const auto& e : b.events)
            events.push_back({{"kind", e.kind},
                              {"magnitude", e.magnitude},
                              {"at", vec3_json(e.at)},
                              {"integrity_before", e.integrity_before},
                              {"integrity_after", e.integrity_after}});
        arr.push_back({{"name", b.name},
                       {"target", b.target},
                       {"material", b.material},
                       {"toughness", b.toughness},
                       {"density", b.density},
                       {"volume", b.volume},
                       {"integrity", b.integrity},
                       {"grounded", b.grounded},
                       {"collapsed", b.collapsed},
                       {"collapse_order", b.collapse_order},
                       {"seed", b.seed},
                       {"cells", cells},
                       {"debris", debris},
                       {"supports", b.supports},
                       {"events", events}});
    }
    return arr;
}

void destruction_bodies_from_json(const json& j,
                                  std::vector<DestructionBody>& bodies) {
    bodies.clear();
    if (!j.is_array()) return;
    for (const auto& e : j) {
        if (!e.is_object() || !e.contains("name")) continue;
        DestructionBody b;
        b.name = e.value("name", "");
        b.target = e.value("target", "");
        b.material = e.value("material", "stone");
        b.toughness = e.value("toughness", 0.8);
        b.density = e.value("density", 2600.0);
        b.volume = e.value("volume", 1.0);
        b.integrity = e.value("integrity", 1.0);
        b.grounded = e.value("grounded", true);
        b.collapsed = e.value("collapsed", false);
        b.collapse_order = e.value("collapse_order", -1);
        b.seed = e.value("seed", 1);
        if (e.contains("cells") && e["cells"].is_array())
            for (const auto& c : e["cells"]) {
                FractureCell cell;
                cell.center = vec3_of(c, "center", Vec3{0, 0, 0});
                cell.volume_frac = c.value("volume_frac", 0.0);
                cell.state = c.value("state", "intact");
                b.cells.push_back(cell);
            }
        if (e.contains("debris") && e["debris"].is_array())
            for (const auto& d : e["debris"]) {
                DebrisPiece piece;
                piece.node = d.value("node", "");
                piece.volume = d.value("volume", 0.0);
                piece.velocity = vec3_of(d, "velocity", Vec3{0, 0, 0});
                piece.rest = vec3_of(d, "rest", Vec3{0, 0, 0});
                piece.settled = d.value("settled", false);
                piece.cell = d.value("cell", -1);
                b.debris.push_back(piece);
            }
        if (e.contains("supports") && e["supports"].is_array())
            for (const auto& sup : e["supports"])
                if (sup.is_string()) b.supports.push_back(sup.get<std::string>());
        if (e.contains("events") && e["events"].is_array())
            for (const auto& ev : e["events"]) {
                DamageEvent event;
                event.kind = ev.value("kind", "");
                event.magnitude = ev.value("magnitude", 0.0);
                event.at = vec3_of(ev, "at", Vec3{0, 0, 0});
                event.integrity_before = ev.value("integrity_before", 1.0);
                event.integrity_after = ev.value("integrity_after", 1.0);
                b.events.push_back(event);
            }
        bodies.push_back(std::move(b));
    }
}

// --- read-only ops -----------------------------------------------------------

DestructionResult destruction_body_list_op(Scene& s, const json&) {
    json arr = json::array();
    for (const auto& b : s.destruction_bodies) arr.push_back(body_summary(b));
    return ok({{"bodies", arr},
               {"count", static_cast<int>(s.destruction_bodies.size())}});
}

DestructionResult destruction_body_inspect_op(Scene& s, const json& op) {
    std::string err;
    DestructionBody* b = find_body(s, op, err);
    if (!b) return fail(err);
    json data = body_summary(*b);
    data["toughness"] = b->toughness;
    data["density"] = b->density;
    data["seed"] = b->seed;
    data["target_exists"] = s.find_node(b->target) >= 0;
    return ok(data);
}

DestructionResult fracture_pattern_report_op(Scene& s, const json& op) {
    std::string err;
    DestructionBody* b = find_body(s, op, err);
    if (!b) return fail(err);
    if (b->cells.empty())
        return fail("body '" + b->name +
                    "' has no fracture cells; run fracture_generate first");
    double mean = 0, largest = 0, smallest = 1e30, sum = 0;
    for (const auto& c : b->cells) {
        sum += c.volume_frac;
        largest = std::max(largest, c.volume_frac);
        smallest = std::min(smallest, c.volume_frac);
    }
    mean = sum / static_cast<double>(b->cells.size());
    double var = 0;
    for (const auto& c : b->cells)
        var += (c.volume_frac - mean) * (c.volume_frac - mean);
    double sd = std::sqrt(var / static_cast<double>(b->cells.size()));
    double cv = mean > 0 ? sd / mean : 0;
    const MaterialDef* m = material_def(b->material);
    double target_cv = m ? m->cell_cv_target : 0.6;
    return ok({{"body", b->name},
               {"material", b->material},
               {"cells", static_cast<int>(b->cells.size())},
               {"volume_frac_sum", sum},
               {"largest_frac", largest},
               {"smallest_frac", smallest},
               {"mean_frac", mean},
               {"cell_cv", cv},
               {"material_cv_target", target_cv},
               {"cv_error", std::fabs(cv - target_cv)},
               {"intact", count_in_state(*b, "intact")},
               {"cracked", count_in_state(*b, "cracked")},
               {"detached", count_in_state(*b, "detached")},
               {"model", "seeded partition of bounding volume; "
                         "material constants are a stated model"}});
}

DestructionResult damage_state_report_op(Scene& s, const json& op) {
    std::string err;
    DestructionBody* b = find_body(s, op, err);
    if (!b) return fail(err);
    std::string state = b->collapsed          ? "collapsed"
                        : b->integrity > 0.9  ? "pristine"
                        : b->integrity > 0.6  ? "damaged"
                        : b->integrity > 0.3  ? "failing"
                                              : "critical";
    return ok({{"body", b->name},
               {"state", state},
               {"integrity", b->integrity},
               {"collapsed", b->collapsed},
               {"cracked_frac", frac_in_state(*b, "cracked")},
               {"detached_frac", frac_in_state(*b, "detached")},
               {"intact_frac", frac_in_state(*b, "intact")},
               {"damage_events", static_cast<int>(b->events.size())}});
}

DestructionResult debris_budget_report_op(Scene& s, const json& op) {
    std::string err;
    DestructionBody* b = find_body(s, op, err);
    if (!b) return fail(err);
    double detached_vol = frac_in_state(*b, "detached") * b->volume;
    double dvol = debris_volume(*b);
    double budget = num(op, "budget", 200);
    return ok({{"body", b->name},
               {"debris_pieces", static_cast<int>(b->debris.size())},
               {"budget", budget},
               {"over_budget", static_cast<double>(b->debris.size()) > budget},
               {"detached_volume", detached_vol},
               {"debris_volume", dvol},
               {"conservation_error_frac",
                detached_vol > 1e-9
                    ? std::fabs(dvol - detached_vol) / detached_vol
                    : 0.0},
               {"conserved", detached_vol <= 1e-9 ||
                                 std::fabs(dvol - detached_vol) /
                                         detached_vol <=
                                     0.05}});
}

DestructionResult debris_coverage_report_op(Scene& s, const json& op) {
    std::string err;
    DestructionBody* b = find_body(s, op, err);
    if (!b) return fail(err);
    Vec3 centre, size;
    target_bounds(s, *b, centre, size);
    double footprint = std::max(0.01, static_cast<double>(size.x) * size.z);
    double max_r = 0, sum_r = 0;
    int settled = 0;
    for (const auto& d : b->debris) {
        const Node* n = s.node_by_name(d.node);
        Vec3 p = n ? n->translation : d.rest;
        double r = std::sqrt(std::pow(p.x - centre.x, 2) +
                             std::pow(p.z - centre.z, 2));
        max_r = std::max(max_r, r);
        sum_r += r;
        if (d.settled) ++settled;
    }
    int n = static_cast<int>(b->debris.size());
    return ok({{"body", b->name},
               {"debris_pieces", n},
               {"settled", settled},
               {"settled_frac", n ? static_cast<double>(settled) / n : 1.0},
               {"max_spread_radius", max_r},
               {"mean_spread_radius", n ? sum_r / n : 0.0},
               {"footprint_area", footprint},
               {"spread_to_footprint",
                footprint > 0 ? (3.14159265358979 * max_r * max_r) / footprint
                              : 0.0}});
}

DestructionResult structural_integrity_report_op(Scene& s, const json& op) {
    json arr = json::array();
    int unsupported = 0;
    for (const auto& b : s.destruction_bodies) {
        std::set<std::string> seen;
        bool grounded_path = reaches_ground(s, b, seen);
        if (!grounded_path) ++unsupported;
        arr.push_back({{"body", b.name},
                       {"grounded", b.grounded},
                       {"supports", b.supports},
                       {"load_path_to_ground", grounded_path},
                       {"integrity", b.integrity},
                       {"load_carried", load_on(s, b.name)},
                       {"mass", mass_of(b)}});
    }
    (void)op;
    return ok({{"bodies", arr},
               {"unsupported", unsupported},
               {"sequence_violations", sequence_violations(s)}});
}

DestructionResult collapse_sequence_report_op(Scene& s, const json&) {
    json arr = json::array();
    std::vector<const DestructionBody*> ordered;
    for (const auto& b : s.destruction_bodies) ordered.push_back(&b);
    std::sort(ordered.begin(), ordered.end(),
              [](const DestructionBody* a, const DestructionBody* b) {
                  return a->collapse_order < b->collapse_order;
              });
    for (const auto* b : ordered)
        arr.push_back({{"body", b->name},
                       {"collapse_order", b->collapse_order},
                       {"collapsed", b->collapsed},
                       {"integrity", b->integrity}});
    json violations = sequence_violations(s);
    return ok({{"sequence", arr},
               {"violations", violations},
               {"valid", violations.empty()}});
}

DestructionResult collapse_prediction_report_op(Scene& s, const json&) {
    // Predicted order: lowest (integrity - load stress) falls first.
    // Load stress is carried mass relative to own mass, capped.
    struct Row { std::string name; double score; double integrity;
                 double stress; };
    std::vector<Row> rows;
    for (const auto& b : s.destruction_bodies) {
        double stress = clampd(load_on(s, b.name) /
                                   std::max(1.0, mass_of(b)) * 0.25,
                               0.0, 0.5);
        rows.push_back({b.name, b.integrity - stress, b.integrity, stress});
    }
    std::sort(rows.begin(), rows.end(),
              [](const Row& a, const Row& b) { return a.score < b.score; });
    json arr = json::array();
    for (int i = 0; i < static_cast<int>(rows.size()); ++i)
        arr.push_back({{"predicted_order", i},
                       {"body", rows[static_cast<size_t>(i)].name},
                       {"score", rows[static_cast<size_t>(i)].score},
                       {"integrity", rows[static_cast<size_t>(i)].integrity},
                       {"load_stress", rows[static_cast<size_t>(i)].stress}});
    return ok({{"predicted_sequence", arr},
               {"model", "score = integrity - capped load stress; "
                         "lowest falls first (stated model)"}});
}

DestructionResult impact_energy_report_op(Scene& s, const json& op) {
    std::string err;
    DestructionBody* b = find_body(s, op, err);
    if (!b) return fail(err);
    double total = 0, worst = 0;
    for (const auto& e : b->events) {
        total += e.magnitude;
        worst = std::max(worst, e.magnitude);
    }
    double capacity = b->toughness * 100.0;
    return ok({{"body", b->name},
               {"material", b->material},
               {"toughness", b->toughness},
               {"energy_capacity", capacity},
               {"total_energy_absorbed", total},
               {"worst_event", worst},
               {"margin", capacity - total},
               {"integrity", b->integrity},
               {"model", "capacity = toughness x 100 abstract units"}});
}

DestructionResult fracture_plausibility_report_op(Scene& s, const json& op) {
    std::string err;
    DestructionBody* b = find_body(s, op, err);
    if (!b) return fail(err);
    const MaterialDef* m = material_def(b->material);
    json problems = json::array();
    double cv = 0;
    if (!b->cells.empty()) {
        double mean = 1.0 / static_cast<double>(b->cells.size());
        double var = 0;
        for (const auto& c : b->cells)
            var += (c.volume_frac - mean) * (c.volume_frac - mean);
        cv = std::sqrt(var / static_cast<double>(b->cells.size())) / mean;
        if (m && std::fabs(cv - m->cell_cv_target) > 0.35)
            problems.push_back(
                {{"problem", "cell size spread wrong for material"},
                 {"cell_cv", cv},
                 {"material_cv_target", m->cell_cv_target}});
        if (m && b->material == "metal" &&
            static_cast<int>(b->cells.size()) > 40)
            problems.push_back(
                {{"problem", "metal shattering like glass"},
                 {"cells", static_cast<int>(b->cells.size())}});
        if (m && b->material == "glass" &&
            static_cast<int>(b->cells.size()) < 16)
            problems.push_back(
                {{"problem", "glass breaking into too few shards"},
                 {"cells", static_cast<int>(b->cells.size())}});
    } else if (b->integrity < 0.999) {
        problems.push_back({{"problem", "damaged with no fracture cells"}});
    }
    return ok({{"body", b->name},
               {"material", b->material},
               {"cells", static_cast<int>(b->cells.size())},
               {"cell_cv", cv},
               {"plausible", problems.empty()},
               {"problems", problems}});
}

DestructionResult debris_velocity_report_op(Scene& s, const json& op) {
    std::string err;
    DestructionBody* b = find_body(s, op, err);
    if (!b) return fail(err);
    double cap = num(op, "speed_cap", 30.0);
    double max_speed = 0, kinetic = 0;
    int airborne = 0, over_cap = 0;
    for (const auto& d : b->debris) {
        double v = vec_length(d.velocity);
        max_speed = std::max(max_speed, v);
        kinetic += 0.5 * b->density * d.volume * v * v;
        if (!d.settled) ++airborne;
        if (v > cap) ++over_cap;
    }
    return ok({{"body", b->name},
               {"debris_pieces", static_cast<int>(b->debris.size())},
               {"airborne", airborne},
               {"max_speed", max_speed},
               {"speed_cap", cap},
               {"over_cap", over_cap},
               {"kinetic_energy", kinetic}});
}

DestructionResult damage_history_report_op(Scene& s, const json& op) {
    std::string err;
    DestructionBody* b = find_body(s, op, err);
    if (!b) return fail(err);
    json events = json::array();
    std::map<std::string, double> by_kind;
    for (const auto& e : b->events) {
        by_kind[e.kind] += e.magnitude;
        events.push_back({{"kind", e.kind},
                          {"magnitude", e.magnitude},
                          {"at", vec3_json(e.at)},
                          {"integrity_before", e.integrity_before},
                          {"integrity_after", e.integrity_after}});
    }
    std::string dominant;
    double best = -1;
    for (const auto& kv : by_kind)
        if (kv.second > best) { best = kv.second; dominant = kv.first; }
    return ok({{"body", b->name},
               {"events", events},
               {"event_count", static_cast<int>(b->events.size())},
               {"dominant_kind", dominant}});
}

DestructionResult support_load_report_op(Scene& s, const json& op) {
    std::string err;
    DestructionBody* b = find_body(s, op, err);
    if (!b) return fail(err);
    double load = load_on(s, b->name);
    json supported = json::array();
    for (const auto& other : s.destruction_bodies)
        for (const auto& sup : other.supports)
            if (sup == b->name)
                supported.push_back({{"body", other.name},
                                     {"mass", mass_of(other)}});
    return ok({{"body", b->name},
               {"mass", mass_of(*b)},
               {"load_carried", load},
               {"load_ratio", load / std::max(1.0, mass_of(*b))},
               {"directly_supported", supported},
               {"integrity", b->integrity}});
}

DestructionResult destruction_audit_op(Scene& s, const json& op) {
    std::string name = str(op, "body");
    if (name.empty()) name = str(op, "name");
    json arr = json::array();
    int total = 0;
    for (const auto& b : s.destruction_bodies) {
        if (!name.empty() && b.name != name) continue;
        json issues = audit_issues(s, b);
        total += static_cast<int>(issues.size());
        arr.push_back({{"body", b.name}, {"issues", issues}});
    }
    return ok({{"bodies", arr}, {"issue_count", total}});
}

DestructionResult destruction_gate_op(Scene& s, const json& op) {
    double min_integrity = num(op, "min_integrity", 0.0);
    double max_airborne = num(op, "max_airborne", 0.0);
    json failures = json::array();
    for (const auto& b : s.destruction_bodies) {
        if (!b.collapsed && b.integrity < min_integrity)
            failures.push_back({{"body", b.name},
                                {"failure", "integrity below gate"},
                                {"integrity", b.integrity},
                                {"min_integrity", min_integrity}});
        int airborne = 0;
        for (const auto& d : b.debris)
            if (!d.settled) ++airborne;
        if (airborne > max_airborne)
            failures.push_back({{"body", b.name},
                                {"failure", "airborne debris above gate"},
                                {"airborne", airborne}});
        for (const auto& issue : audit_issues(s, b))
            failures.push_back({{"body", b.name},
                                {"failure", issue.value("issue", "")}});
    }
    return ok({{"pass", failures.empty()}, {"failures", failures}});
}

DestructionResult reset_readiness_report_op(Scene& s, const json& op) {
    std::string err;
    DestructionBody* b = find_body(s, op, err);
    if (!b) return fail(err);
    double detached_vol = frac_in_state(*b, "detached") * b->volume;
    double dvol = debris_volume(*b);
    return ok({{"body", b->name},
               {"integrity", b->integrity},
               {"collapsed", b->collapsed},
               {"detached_volume", detached_vol},
               {"debris_volume_present", dvol},
               {"missing_volume", std::max(0.0, detached_vol - dvol)},
               {"debris_nodes_to_remove",
                static_cast<int>(b->debris.size())},
               {"events_to_clear", static_cast<int>(b->events.size())},
               {"resettable", s.find_node(b->target) >= 0}});
}

DestructionResult dynamics_stability_report_op(Scene& s, const json& op) {
    std::string err;
    DestructionBody* b = find_body(s, op, err);
    if (!b) return fail(err);
    int airborne = 0, settled = 0, missing_nodes = 0;
    double max_speed = 0;
    for (const auto& d : b->debris) {
        if (d.settled) ++settled; else ++airborne;
        max_speed = std::max(max_speed, vec_length(d.velocity));
        if (s.find_node(d.node) < 0) ++missing_nodes;
    }
    // Closest settled pair: interpenetration proxy.
    double closest = -1;
    for (size_t i = 0; i < b->debris.size(); ++i)
        for (size_t j = i + 1; j < b->debris.size(); ++j) {
            double dist = vec_length(b->debris[i].rest - b->debris[j].rest);
            if (closest < 0 || dist < closest) closest = dist;
        }
    return ok({{"body", b->name},
               {"debris_pieces", static_cast<int>(b->debris.size())},
               {"settled", settled},
               {"airborne", airborne},
               {"max_speed", max_speed},
               {"missing_nodes", missing_nodes},
               {"closest_pair_distance", closest},
               {"stable", airborne == 0 && max_speed < 1e-6 &&
                              missing_nodes == 0}});
}

// --- mutating ops ------------------------------------------------------------

DestructionResult destruction_body_declare_op(Scene& s, const json& op) {
    std::string name = str(op, "name");
    if (name.empty()) name = str(op, "body");
    std::string target = str(op, "target");
    if (target.empty()) target = name;
    if (name.empty()) return fail("destruction_body_declare needs name=...");
    if (find_body_const(s, name))
        return fail("destruction body '" + name + "' already exists");
    if (s.find_node(target) < 0)
        return fail("target node '" + target + "' does not exist");
    std::string material = lower(str(op, "material", "stone"));
    const MaterialDef* m = material_def(material);
    if (!m)
        return fail("unknown material '" + material + "'; known: " +
                    material_names());
    DestructionBody b;
    b.name = name;
    b.target = target;
    b.material = material;
    b.toughness = num(op, "toughness", m->toughness);
    b.density = num(op, "density", m->density);
    if (!(b.toughness > 0) || !(b.density > 0))
        return fail("toughness and density must be positive");
    Vec3 centre, size;
    DestructionBody probe;
    probe.target = target;
    target_bounds(s, probe, centre, size);
    double bbox_vol = static_cast<double>(size.x) * size.y * size.z;
    b.volume = num(op, "volume", bbox_vol);
    if (!(b.volume > 0)) return fail("volume must be positive");
    b.integrity = clampd(num(op, "integrity", 1.0), 0.0, 1.0);
    b.grounded = boolean(op, "grounded", true);
    b.seed = static_cast<int>(num(op, "seed", 1));
    if (op.contains("supports") && op["supports"].is_array())
        for (const auto& sup : op["supports"])
            if (sup.is_string()) b.supports.push_back(sup.get<std::string>());
    s.destruction_bodies.push_back(b);
    return ok(body_summary(s.destruction_bodies.back()),
              "declared destruction body " + name);
}

DestructionResult destruction_body_remove_op(Scene& s, const json& op) {
    std::string err;
    DestructionBody* b = find_body(s, op, err);
    if (!b) return fail(err);
    std::string name = b->name;
    remove_debris_nodes(s, *b);
    s.destruction_bodies.erase(
        std::remove_if(s.destruction_bodies.begin(),
                       s.destruction_bodies.end(),
                       [&](const DestructionBody& x) { return x.name == name; }),
        s.destruction_bodies.end());
    return ok({{"removed", name}});
}

DestructionResult destruction_body_copy_op(Scene& s, const json& op) {
    std::string err;
    DestructionBody* b = find_body(s, op, err);
    if (!b) return fail(err);
    std::string name = str(op, "new_name");
    if (name.empty()) name = str(op, "copy_name");
    if (name.empty()) name = b->name + "_copy";
    if (find_body_const(s, name))
        return fail("destruction body '" + name + "' already exists");
    DestructionBody copy = *b;
    copy.name = name;
    // Debris nodes belong to the original; the copy starts with the
    // same cells/events but no debris pieces of its own.
    copy.debris.clear();
    copy.collapse_order = -1;
    s.destruction_bodies.push_back(copy);
    return ok(body_summary(s.destruction_bodies.back()));
}

DestructionResult fracture_generate_op(Scene& s, const json& op) {
    std::string err;
    DestructionBody* b = find_body(s, op, err);
    if (!b) return fail(err);
    const MaterialDef* m = material_def(b->material);
    double energy = num(op, "energy", 1.0);
    if (!(energy > 0)) return fail("energy must be positive");
    int cells = static_cast<int>(num(
        op, "cells",
        m ? std::round(m->default_cells * std::sqrt(energy)) : 32));
    if (cells < 2 || cells > 512)
        return fail("cells must be in [2,512]");
    int seed = static_cast<int>(num(op, "seed", b->seed));
    b->seed = seed;
    remove_debris_nodes(s, *b);
    b->debris.clear();
    Vec3 centre, size;
    target_bounds(s, *b, centre, size);
    Rng rng(seed);
    // Weight exponent from the material's spread target: higher CV
    // target -> more uneven weights.
    double exponent = m ? 1.0 + m->cell_cv_target * 2.0 : 2.0;
    std::vector<double> weights;
    double total = 0;
    b->cells.clear();
    for (int i = 0; i < cells; ++i) {
        FractureCell c;
        c.center = Vec3{centre.x + (static_cast<float>(rng.next()) - 0.5f) *
                                        size.x,
                        centre.y + (static_cast<float>(rng.next()) - 0.5f) *
                                        size.y,
                        centre.z + (static_cast<float>(rng.next()) - 0.5f) *
                                        size.z};
        double w = std::pow(0.05 + rng.next(), exponent);
        weights.push_back(w);
        total += w;
        b->cells.push_back(c);
    }
    for (int i = 0; i < cells; ++i)
        b->cells[static_cast<size_t>(i)].volume_frac =
            weights[static_cast<size_t>(i)] / total;
    json report = fracture_pattern_report_op(s, op).data;
    report["energy"] = energy;
    report["seed"] = seed;
    return ok(report, "generated fracture partition for " + b->name);
}

DestructionResult fracture_refine_op(Scene& s, const json& op) {
    std::string err;
    DestructionBody* b = find_body(s, op, err);
    if (!b) return fail(err);
    if (b->cells.empty())
        return fail("body '" + b->name + "' has no fracture cells to refine");
    int splits = static_cast<int>(num(op, "splits", 1));
    if (splits < 1 || splits > 64) return fail("splits must be in [1,64]");
    int before = static_cast<int>(b->cells.size());
    for (int k = 0; k < splits; ++k) {
        int largest = 0;
        for (int i = 1; i < static_cast<int>(b->cells.size()); ++i)
            if (b->cells[static_cast<size_t>(i)].volume_frac >
                b->cells[static_cast<size_t>(largest)].volume_frac)
                largest = i;
        FractureCell& c = b->cells[static_cast<size_t>(largest)];
        FractureCell half = c;
        double offset = 0.25 * std::cbrt(c.volume_frac * b->volume);
        c.center.x -= static_cast<float>(offset);
        half.center.x += static_cast<float>(offset);
        c.volume_frac *= 0.5;
        half.volume_frac = c.volume_frac;
        b->cells.push_back(half);
    }
    return ok({{"body", b->name},
               {"cells_before", before},
               {"cells_after", static_cast<int>(b->cells.size())}});
}

DestructionResult damage_apply_op(Scene& s, const json& op) {
    std::string err;
    DestructionBody* b = find_body(s, op, err);
    if (!b) return fail(err);
    std::string kind = lower(str(op, "kind", "impact"));
    static const char* kKinds[] = {"impact", "blast", "heat", "fatigue",
                                   "crush"};
    bool known = false;
    for (const char* k : kKinds) known = known || kind == k;
    if (!known)
        return fail("unknown damage kind '" + kind +
                    "'; known: impact, blast, heat, fatigue, crush");
    double magnitude = num(op, "magnitude", 10.0);
    if (!(magnitude > 0)) return fail("magnitude must be positive");
    Vec3 centre, size;
    target_bounds(s, *b, centre, size);
    Vec3 at = vec3_of(op, "at", centre);
    double before = b->integrity;
    double capacity = b->toughness * 100.0;
    double loss = clampd(magnitude / capacity, 0.0, 1.0);
    b->integrity = clampd(b->integrity - loss, 0.0, 1.0);
    // Crack the nearest intact cells in proportion to the loss;
    // once integrity is critical, cracked cells detach.
    int cracked = 0, detached = 0;
    if (!b->cells.empty()) {
        std::vector<int> order(b->cells.size());
        for (int i = 0; i < static_cast<int>(order.size()); ++i)
            order[static_cast<size_t>(i)] = i;
        std::sort(order.begin(), order.end(), [&](int a, int c) {
            return vec_length(b->cells[static_cast<size_t>(a)].center - at) <
                   vec_length(b->cells[static_cast<size_t>(c)].center - at);
        });
        int to_crack = static_cast<int>(std::round(
            loss * static_cast<double>(b->cells.size())));
        for (int idx : order) {
            if (to_crack <= 0) break;
            FractureCell& c = b->cells[static_cast<size_t>(idx)];
            if (c.state == "intact") {
                c.state = "cracked";
                ++cracked;
                --to_crack;
            }
        }
        if (b->integrity < 0.35) {
            for (auto& c : b->cells)
                if (c.state == "cracked") {
                    c.state = "detached";
                    ++detached;
                }
        }
    }
    b->events.push_back(
        DamageEvent{kind, magnitude, at, before, b->integrity});
    return ok({{"body", b->name},
               {"kind", kind},
               {"magnitude", magnitude},
               {"integrity_before", before},
               {"integrity_after", b->integrity},
               {"cells_cracked", cracked},
               {"cells_detached", detached},
               {"detached_frac", frac_in_state(*b, "detached")}});
}

DestructionResult debris_spawn_op(Scene& s, const json& op) {
    std::string err;
    DestructionBody* b = find_body(s, op, err);
    if (!b) return fail(err);
    double speed = num(op, "speed", 2.0);
    if (speed < 0 || speed > 30.0)
        return fail("speed must be in [0,30] (plausibility cap)");
    int spawned = spawn_missing_debris(s, *b, speed);
    json budget = debris_budget_report_op(s, op).data;
    budget["spawned"] = spawned;
    return ok(budget);
}

DestructionResult debris_settle_op(Scene& s, const json& op) {
    std::string err;
    DestructionBody* b = find_body(s, op, err);
    if (!b) return fail(err);
    double gravity = num(op, "gravity", 9.81);
    if (!(gravity > 0)) return fail("gravity must be positive");
    int settled = settle_debris(s, *b, gravity);
    json coverage = debris_coverage_report_op(s, op).data;
    coverage["settled_now"] = settled;
    return ok(coverage);
}

DestructionResult debris_prune_op(Scene& s, const json& op) {
    std::string err;
    DestructionBody* b = find_body(s, op, err);
    if (!b) return fail(err);
    int budget = static_cast<int>(num(op, "budget", 50));
    if (budget < 0) return fail("budget must be >= 0");
    int before = static_cast<int>(b->debris.size());
    double vol_before = debris_volume(*b);
    while (static_cast<int>(b->debris.size()) > budget) {
        int smallest = 0;
        for (int i = 1; i < static_cast<int>(b->debris.size()); ++i)
            if (b->debris[static_cast<size_t>(i)].volume <
                b->debris[static_cast<size_t>(smallest)].volume)
                smallest = i;
        int idx = s.find_node(b->debris[static_cast<size_t>(smallest)].node);
        if (idx >= 0) s.remove_node_at(idx);
        b->debris.erase(b->debris.begin() + smallest);
    }
    return ok({{"body", b->name},
               {"pieces_before", before},
               {"pieces_after", static_cast<int>(b->debris.size())},
               {"volume_before", vol_before},
               {"volume_after", debris_volume(*b)},
               {"budget", budget}});
}

DestructionResult support_link_add_op(Scene& s, const json& op) {
    std::string err;
    DestructionBody* b = find_body(s, op, err);
    if (!b) return fail(err);
    std::string support = str(op, "support");
    if (support.empty()) return fail("support_link_add needs support=...");
    if (support == b->name) return fail("a body cannot support itself");
    if (!find_body_const(s, support))
        return fail("support body '" + support + "' does not exist");
    for (const auto& sup : b->supports)
        if (sup == support)
            return ok({{"body", b->name},
                       {"support", support},
                       {"already_linked", true}});
    b->supports.push_back(support);
    return ok({{"body", b->name},
               {"support", support},
               {"supports", b->supports}});
}

DestructionResult support_link_remove_op(Scene& s, const json& op) {
    std::string err;
    DestructionBody* b = find_body(s, op, err);
    if (!b) return fail(err);
    std::string support = str(op, "support");
    auto it = std::find(b->supports.begin(), b->supports.end(), support);
    if (it == b->supports.end())
        return fail("body '" + b->name + "' has no support '" + support + "'");
    b->supports.erase(it);
    return ok({{"body", b->name},
               {"removed_support", support},
               {"supports", b->supports}});
}

DestructionResult collapse_sequence_set_op(Scene& s, const json& op) {
    // Explicit order array, or topo: supporters before supported,
    // ties by ascending integrity (weakest falls first).
    if (op.contains("order") && op["order"].is_array()) {
        int i = 0;
        for (const auto& e : op["order"]) {
            if (!e.is_string()) continue;
            std::string name = e.get<std::string>();
            bool found = false;
            for (auto& b : s.destruction_bodies)
                if (b.name == name) {
                    b.collapse_order = i++;
                    found = true;
                }
            if (!found)
                return fail("collapse order names unknown body '" + name + "'");
        }
    } else {
        std::vector<DestructionBody*> remaining;
        for (auto& b : s.destruction_bodies) remaining.push_back(&b);
        std::set<std::string> placed;
        int order = 0;
        while (!remaining.empty()) {
            DestructionBody* best = nullptr;
            for (auto* b : remaining) {
                bool ready = true;
                for (const auto& sup : b->supports)
                    if (find_body_const(s, sup) && !placed.count(sup))
                        ready = false;
                if (ready && (!best || b->integrity < best->integrity))
                    best = b;
            }
            if (!best)
                return fail("support graph has a cycle; cannot sequence");
            best->collapse_order = order++;
            placed.insert(best->name);
            remaining.erase(std::remove(remaining.begin(), remaining.end(),
                                        best),
                            remaining.end());
        }
    }
    return collapse_sequence_report_op(s, op);
}

DestructionResult collapse_step_op(Scene& s, const json& op) {
    // Collapse the lowest-ordered body not yet collapsed (or the
    // named one): integrity to zero, every cell detaches, debris
    // spawns and settles.
    DestructionBody* b = nullptr;
    std::string name = str(op, "body");
    if (name.empty()) name = str(op, "name");
    if (!name.empty()) {
        std::string err;
        b = find_body(s, op, err);
        if (!b) return fail(err);
    } else {
        for (auto& cand : s.destruction_bodies) {
            if (cand.collapsed) continue;
            if (!b || cand.collapse_order < b->collapse_order) b = &cand;
        }
        if (!b) return fail("no uncollapsed destruction body remains");
    }
    if (b->collapsed)
        return fail("body '" + b->name + "' has already collapsed");
    double before = b->integrity;
    b->integrity = 0.0;
    b->collapsed = true;
    for (auto& c : b->cells) c.state = "detached";
    int spawned = spawn_missing_debris(s, *b, num(op, "speed", 2.0));
    int settled = settle_debris(s, *b, num(op, "gravity", 9.81));
    return ok({{"body", b->name},
               {"integrity_before", before},
               {"integrity_after", 0.0},
               {"detached_frac", frac_in_state(*b, "detached")},
               {"debris_spawned", spawned},
               {"debris_settled", settled},
               {"debris_pieces", static_cast<int>(b->debris.size())}});
}

DestructionResult fracture_repair_op(Scene& s, const json& op) {
    std::string err;
    DestructionBody* b = find_body(s, op, err);
    if (!b) return fail(err);
    double fraction = clampd(num(op, "fraction", 1.0), 0.0, 1.0);
    double before = b->integrity;
    double detached_before = frac_in_state(*b, "detached");
    // Reattach detached cells (largest first) up to the fraction of
    // detached volume, then uncrack the same share of cracked.
    double budget = detached_before * fraction;
    std::vector<int> order(b->cells.size());
    for (int i = 0; i < static_cast<int>(order.size()); ++i)
        order[static_cast<size_t>(i)] = i;
    std::sort(order.begin(), order.end(), [&](int a, int c) {
        return b->cells[static_cast<size_t>(a)].volume_frac >
               b->cells[static_cast<size_t>(c)].volume_frac;
    });
    int reattached = 0;
    for (int idx : order) {
        FractureCell& c = b->cells[static_cast<size_t>(idx)];
        if (c.state == "detached" && c.volume_frac <= budget + 1e-12) {
            budget -= c.volume_frac;
            c.state = "cracked";
            ++reattached;
        }
    }
    int uncracked = 0;
    for (auto& c : b->cells)
        if (c.state == "cracked" &&
            uncracked < static_cast<int>(std::round(
                            fraction * count_in_state(*b, "cracked")))) {
            c.state = "intact";
            ++uncracked;
        }
    // Debris for reattached cells goes away with the repair.
    std::set<int> still_detached;
    for (int i = 0; i < static_cast<int>(b->cells.size()); ++i)
        if (b->cells[static_cast<size_t>(i)].state == "detached")
            still_detached.insert(i);
    std::vector<DebrisPiece> keep;
    for (const auto& d : b->debris) {
        if (still_detached.count(d.cell)) {
            keep.push_back(d);
        } else {
            int idx = s.find_node(d.node);
            if (idx >= 0) s.remove_node_at(idx);
        }
    }
    b->debris = keep;
    b->integrity = clampd(
        b->integrity + (1.0 - b->integrity) * fraction * 0.8, 0.0, 1.0);
    if (b->integrity > 0.05) b->collapsed = false;
    return ok({{"body", b->name},
               {"integrity_before", before},
               {"integrity_after", b->integrity},
               {"detached_frac_before", detached_before},
               {"detached_frac_after", frac_in_state(*b, "detached")},
               {"cells_reattached", reattached},
               {"cells_uncracked", uncracked}});
}

DestructionResult destruction_reset_op(Scene& s, const json& op) {
    std::string err;
    DestructionBody* b = find_body(s, op, err);
    if (!b) return fail(err);
    double before = b->integrity;
    int debris_removed = static_cast<int>(b->debris.size());
    int events_cleared = static_cast<int>(b->events.size());
    remove_debris_nodes(s, *b);
    b->debris.clear();
    for (auto& c : b->cells) c.state = "intact";
    b->integrity = 1.0;
    b->collapsed = false;
    b->events.clear();
    return ok({{"body", b->name},
               {"integrity_before", before},
               {"integrity_after", 1.0},
               {"debris_removed", debris_removed},
               {"events_cleared", events_cleared},
               {"cells_intact", count_in_state(*b, "intact")}});
}

DestructionResult destruction_repair_pass_op(Scene& s, const json& op) {
    json before = destruction_audit_op(s, json::object()).data;
    int spawned = 0, settled = 0;
    for (auto& b : s.destruction_bodies) {
        spawned += spawn_missing_debris(s, b, num(op, "speed", 2.0));
        settled += settle_debris(s, b, num(op, "gravity", 9.81));
    }
    DestructionResult seq = collapse_sequence_set_op(s, json::object());
    json after = destruction_audit_op(s, json::object()).data;
    return ok({{"issues_before", before.value("issue_count", 0)},
               {"issues_after", after.value("issue_count", 0)},
               {"debris_spawned", spawned},
               {"debris_settled", settled},
               {"sequence_valid", seq.ok},
               {"audit_after", after}});
}

}  // namespace kiln
