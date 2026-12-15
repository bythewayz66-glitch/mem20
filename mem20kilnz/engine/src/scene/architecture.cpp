#include "architecture.hpp"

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

ArchitectureResult fail(const std::string& m) {
    ArchitectureResult r;
    r.ok = false;
    r.message = m;
    return r;
}
ArchitectureResult ok(json data, const std::string& m = "") {
    ArchitectureResult r;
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

// --- declared style model ----------------------------------------------------
// Stated constants, not building codes: wd_ratio is the style's
// typical width/depth, hw_ratio height/width, window_ratio the
// glazed share of facade area, floor_height the typical storey,
// program the comma-separated room purposes the use expects.
struct StyleDef {
    const char* name;
    const char* use;
    double wd_ratio, hw_ratio, window_ratio, floor_height;
    int min_floors, max_floors;
    const char* program;
};
const StyleDef kStyles[] = {
    {"cottage", "residential", 1.25, 0.55, 0.18, 2.8, 1, 2,
     "living,kitchen,bedroom,bath,hall"},
    {"townhouse", "residential", 0.8, 1.1, 0.22, 3.0, 2, 4,
     "living,kitchen,bedroom,bath,hall"},
    {"warehouse", "industrial", 1.8, 0.35, 0.08, 4.5, 1, 2,
     "storage,office,hall"},
    {"workshop", "industrial", 1.4, 0.45, 0.15, 3.6, 1, 2,
     "workshop,storage,office,hall"},
    {"office_block", "commercial", 1.5, 0.9, 0.35, 3.2, 2, 8,
     "office,meeting,hall,bath"},
    {"barn", "agricultural", 1.6, 0.5, 0.05, 4.0, 1, 2, "storage,hall"},
};
const StyleDef* style_def(const std::string& name) {
    const std::string n = lower(name);
    for (const auto& s : kStyles)
        if (n == s.name) return &s;
    return nullptr;
}
std::string style_names() {
    std::string s;
    for (const auto& st : kStyles) {
        if (!s.empty()) s += ", ";
        s += st.name;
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
bool known_use(const std::string& u) {
    const std::string n = lower(u);
    return n == "residential" || n == "commercial" || n == "industrial" ||
           n == "civic" || n == "agricultural";
}
bool known_roof(const std::string& r) {
    const std::string n = lower(r);
    return n == "flat" || n == "gable" || n == "hip";
}
bool known_wall(const std::string& w) {
    const std::string n = lower(w);
    return n == "north" || n == "south" || n == "east" || n == "west" ||
           n == "interior";
}
bool known_purpose(const std::string& p) {
    static const char* kP[] = {"living", "kitchen", "bedroom", "bath",
                               "hall",   "office",  "storage", "workshop",
                               "meeting", "retail", "studio"};
    for (const char* x : kP)
        if (lower(p) == x) return true;
    return false;
}
double wall_length(const ArchBuilding& b, const std::string& wall) {
    return (wall == "east" || wall == "west") ? b.depth : b.width;
}
double building_height(const ArchBuilding& b) {
    double roof = b.roof == "flat" ? 0.3 : std::min(b.width, b.depth) * 0.25;
    return b.floors * b.floor_height + roof;
}
double facade_area(const ArchBuilding& b) {
    return 2 * (b.width + b.depth) * b.floors * b.floor_height;
}
double window_area(const ArchBuilding& b) {
    double a = 0;
    for (const auto& o : b.openings)
        if (o.kind == "window" && o.wall != "interior")
            a += o.width * o.height;
    return a;
}
double window_ratio(const ArchBuilding& b) {
    double fa = facade_area(b);
    return fa > 0 ? window_area(b) / fa : 0;
}
double target_window_ratio(const ArchBuilding& b) {
    if (b.intent_window_ratio > 0) return b.intent_window_ratio;
    const StyleDef* st = style_def(b.style);
    return st ? st->window_ratio : 0.15;
}

ArchBuilding* find_building(Scene& s, const json& op, std::string& err) {
    std::string name = str(op, "building");
    if (name.empty()) name = str(op, "name");
    if (name.empty()) name = str(op, "target");
    if (name.empty()) {
        if (s.architecture_buildings.size() == 1)
            return &s.architecture_buildings.front();
        err = "name the building (building=...)";
        return nullptr;
    }
    for (auto& b : s.architecture_buildings)
        if (b.name == name) return &b;
    err = "no building named '" + name + "'";
    return nullptr;
}

// Deterministic LCG so a seed always jitters the same facade.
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
// Every declared element is a real box node: slabs, walls, roof
// pieces, room inlays, opening frames, kit modules. Openings are
// inset frames proud of the wall, not boolean-cut holes.
std::string add_box(Scene& s, const std::string& base, Vec3 centre,
                    Vec3 size, double rot_z_deg = 0) {
    Mesh mesh = make_primitive(PrimType::Cube, size, 1);
    mesh.name = base + "_mesh";
    s.meshes.push_back(std::move(mesh));
    Node n;
    n.name = s.unique_name(base);
    n.type = NodeType::Mesh;
    n.mesh = static_cast<int>(s.meshes.size()) - 1;
    n.translation = centre;
    n.rotation_deg = Vec3{0, 0, static_cast<float>(rot_z_deg)};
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
void remove_building_nodes(Scene& s, ArchBuilding& b) {
    for (auto& n : b.shell_nodes) remove_node_named(s, n);
    b.shell_nodes.clear();
    for (auto& r : b.rooms) remove_node_named(s, r.node);
    for (auto& o : b.openings) remove_node_named(s, o.node);
    for (auto& m : b.modules) remove_node_named(s, m.node);
}
Vec3 opening_centre(const ArchBuilding& b, const ArchOpening& o) {
    double y = b.position.y + o.floor * b.floor_height + o.sill +
               o.height / 2;
    if (o.wall == "south")
        return Vec3{static_cast<float>(b.position.x + o.offset),
                    static_cast<float>(y),
                    static_cast<float>(b.position.z - 0.06)};
    if (o.wall == "north")
        return Vec3{static_cast<float>(b.position.x + o.offset),
                    static_cast<float>(y),
                    static_cast<float>(b.position.z + b.depth + 0.06)};
    if (o.wall == "west")
        return Vec3{static_cast<float>(b.position.x - 0.06),
                    static_cast<float>(y),
                    static_cast<float>(b.position.z + o.offset)};
    if (o.wall == "east")
        return Vec3{static_cast<float>(b.position.x + b.width + 0.06),
                    static_cast<float>(y),
                    static_cast<float>(b.position.z + o.offset)};
    return Vec3{static_cast<float>(b.position.x + o.offset),
                static_cast<float>(y),
                static_cast<float>(b.position.z + b.depth / 2)};
}
void sync_building_nodes(Scene& s, ArchBuilding& b) {
    remove_building_nodes(s, b);
    const double t = 0.2;  // wall thickness
    for (int f = 0; f < b.floors; ++f) {
        double y0 = b.position.y + f * b.floor_height;
        b.shell_nodes.push_back(add_box(
            s, b.name + "_slab_" + std::to_string(f),
            Vec3{static_cast<float>(b.position.x + b.width / 2),
                 static_cast<float>(y0 + 0.05),
                 static_cast<float>(b.position.z + b.depth / 2)},
            Vec3{static_cast<float>(b.width), 0.1f,
                 static_cast<float>(b.depth)}));
        double yc = y0 + b.floor_height / 2;
        b.shell_nodes.push_back(add_box(
            s, b.name + "_wall_south_" + std::to_string(f),
            Vec3{static_cast<float>(b.position.x + b.width / 2),
                 static_cast<float>(yc), static_cast<float>(b.position.z)},
            Vec3{static_cast<float>(b.width),
                 static_cast<float>(b.floor_height),
                 static_cast<float>(t)}));
        b.shell_nodes.push_back(add_box(
            s, b.name + "_wall_north_" + std::to_string(f),
            Vec3{static_cast<float>(b.position.x + b.width / 2),
                 static_cast<float>(yc),
                 static_cast<float>(b.position.z + b.depth)},
            Vec3{static_cast<float>(b.width),
                 static_cast<float>(b.floor_height),
                 static_cast<float>(t)}));
        b.shell_nodes.push_back(add_box(
            s, b.name + "_wall_west_" + std::to_string(f),
            Vec3{static_cast<float>(b.position.x),
                 static_cast<float>(yc),
                 static_cast<float>(b.position.z + b.depth / 2)},
            Vec3{static_cast<float>(t),
                 static_cast<float>(b.floor_height),
                 static_cast<float>(b.depth)}));
        b.shell_nodes.push_back(add_box(
            s, b.name + "_wall_east_" + std::to_string(f),
            Vec3{static_cast<float>(b.position.x + b.width),
                 static_cast<float>(yc),
                 static_cast<float>(b.position.z + b.depth / 2)},
            Vec3{static_cast<float>(t),
                 static_cast<float>(b.floor_height),
                 static_cast<float>(b.depth)}));
    }
    double top = b.position.y + b.floors * b.floor_height;
    if (b.roof == "flat") {
        b.shell_nodes.push_back(add_box(
            s, b.name + "_roof",
            Vec3{static_cast<float>(b.position.x + b.width / 2),
                 static_cast<float>(top + 0.15),
                 static_cast<float>(b.position.z + b.depth / 2)},
            Vec3{static_cast<float>(b.width + 0.4), 0.3f,
                 static_cast<float>(b.depth + 0.4)}));
    } else {
        double rise = std::min(b.width, b.depth) * 0.25;
        double slope_len = std::sqrt(std::pow(b.depth / 2, 2) + rise * rise);
        double ang = std::atan2(rise, b.depth / 2) * 180.0 / 3.141592653589793;
        b.shell_nodes.push_back(add_box(
            s, b.name + "_roof_south",
            Vec3{static_cast<float>(b.position.x + b.width / 2),
                 static_cast<float>(top + rise / 2),
                 static_cast<float>(b.position.z + b.depth / 4)},
            Vec3{static_cast<float>(b.width + 0.4), 0.12f,
                 static_cast<float>(slope_len)},
            0));
        (void)ang;
        b.shell_nodes.push_back(add_box(
            s, b.name + "_roof_north",
            Vec3{static_cast<float>(b.position.x + b.width / 2),
                 static_cast<float>(top + rise / 2),
                 static_cast<float>(b.position.z + 3 * b.depth / 4)},
            Vec3{static_cast<float>(b.width + 0.4), 0.12f,
                 static_cast<float>(slope_len)},
            0));
    }
    for (size_t i = 0; i < b.rooms.size(); ++i) {
        ArchRoom& r = b.rooms[i];
        r.node = add_box(
            s, b.name + "_room_" + r.name,
            Vec3{static_cast<float>(b.position.x + r.x + r.w / 2),
                 static_cast<float>(b.position.y +
                                    r.floor * b.floor_height + 0.16),
                 static_cast<float>(b.position.z + r.z + r.d / 2)},
            Vec3{static_cast<float>(std::max(r.w - 0.1, 0.1)), 0.06f,
                 static_cast<float>(std::max(r.d - 0.1, 0.1))});
    }
    for (size_t i = 0; i < b.openings.size(); ++i) {
        ArchOpening& o = b.openings[i];
        bool side = (o.wall == "east" || o.wall == "west");
        o.node = add_box(
            s, b.name + "_opening_" + o.name, opening_centre(b, o),
            side ? Vec3{0.08f, static_cast<float>(o.height),
                        static_cast<float>(o.width)}
                 : Vec3{static_cast<float>(o.width),
                        static_cast<float>(o.height), 0.08f});
    }
    for (size_t i = 0; i < b.modules.size(); ++i) {
        ArchModule& m = b.modules[i];
        m.node = add_box(
            s, b.name + "_module_" + std::to_string(i),
            Vec3{static_cast<float>(b.position.x + m.x + m.w / 2),
                 static_cast<float>(b.position.y +
                                    m.floor * b.floor_height + m.h / 2),
                 static_cast<float>(b.position.z + m.z + m.d / 2)},
            Vec3{static_cast<float>(m.w), static_cast<float>(m.h),
                 static_cast<float>(m.d)});
    }
}

// --- generation --------------------------------------------------------------
// Default program: a hall strip along the south edge plus rooms
// partitioned across the rest, purposes cycling the style program.
// Default openings: one south door, windows in an even rhythm on
// every exterior wall (facade_jitter plants measurable unevenness).
void generate_building(Scene& s, ArchBuilding& b) {
    const StyleDef* st = style_def(b.style);
    std::vector<std::string> program =
        st ? split_csv(st->program) : std::vector<std::string>{"living"};
    if (b.rooms.empty()) {
        for (int f = 0; f < b.floors; ++f) {
            ArchRoom hall;
            hall.name = "hall_" + std::to_string(f);
            hall.purpose = "hall";
            hall.floor = f;
            hall.x = 0; hall.z = 0; hall.w = b.width; hall.d = 1.6;
            b.rooms.push_back(hall);
            std::vector<std::string> rest;
            for (const auto& p : program)
                if (p != "hall") rest.push_back(p);
            if (rest.empty()) rest.push_back("storage");
            int cols = static_cast<int>(rest.size());
            double rw = b.width / cols;
            for (int c = 0; c < cols; ++c) {
                ArchRoom r;
                r.name = rest[static_cast<size_t>(c)] + "_" +
                         std::to_string(f);
                r.purpose = rest[static_cast<size_t>(c)];
                r.floor = f;
                r.x = c * rw; r.z = 1.6; r.w = rw; r.d = b.depth - 1.6;
                b.rooms.push_back(r);
            }
        }
    }
    if (b.openings.empty()) {
        Rng rng(b.seed);
        ArchOpening door;
        door.name = "main_door";
        door.kind = "door"; door.wall = "south"; door.floor = 0;
        door.offset = b.width / 2; door.width = 1.0; door.height = 2.1;
        door.sill = 0; door.room = "hall_0";
        b.openings.push_back(door);
        const char* walls[] = {"south", "north", "east", "west"};
        for (int f = 0; f < b.floors; ++f)
            for (const char* wall : walls) {
                double len = wall_length(b, wall);
                int n = std::max(1, static_cast<int>(std::llround(len / 3.0)));
                for (int i = 0; i < n; ++i) {
                    ArchOpening o;
                    o.name = std::string("win_") + wall + "_" +
                             std::to_string(f) + "_" + std::to_string(i);
                    o.kind = "window"; o.wall = wall; o.floor = f;
                    o.offset = len * (i + 1) / (n + 1) +
                               rng.range(-b.facade_jitter, b.facade_jitter);
                    o.width = 1.4; o.height = 1.5; o.sill = 0.9;
                    b.openings.push_back(o);
                }
            }
    }
    // Scale default window width so the generated facade lands
    // near the style/intent window ratio instead of overshooting
    // low-glazing styles.
    int win_count = 0;
    for (const auto& o : b.openings)
        if (o.kind == "window") ++win_count;
    if (win_count > 0) {
        double desired = target_window_ratio(b) * facade_area(b);
        double w = clampd(desired / (win_count * 1.5), 0.4, 2.0);
        for (auto& o : b.openings)
            if (o.kind == "window" && o.name.rfind("win_", 0) == 0)
                o.width = w;
    }
    b.generated = true;
    sync_building_nodes(s, b);
}

// --- measurements ------------------------------------------------------------
json room_json(const ArchRoom& r) {
    return {{"room", r.name}, {"purpose", r.purpose}, {"floor", r.floor},
            {"x", r.x}, {"z", r.z}, {"w", r.w}, {"d", r.d},
            {"area", r.w * r.d}, {"node", r.node}};
}
json opening_json(const ArchOpening& o) {
    return {{"opening", o.name}, {"kind", o.kind}, {"wall", o.wall},
            {"room", o.room}, {"floor", o.floor}, {"offset", o.offset},
            {"width", o.width}, {"height", o.height}, {"sill", o.sill},
            {"node", o.node}};
}
json building_summary(const ArchBuilding& b) {
    int doors = 0, windows = 0;
    for (const auto& o : b.openings)
        (o.kind == "door" ? doors : windows)++;
    return {{"building", b.name}, {"style", b.style}, {"use", b.use},
            {"roof", b.roof}, {"position", vec3_json(b.position)},
            {"width", b.width}, {"depth", b.depth},
            {"floors", b.floors}, {"floor_height", b.floor_height},
            {"height", building_height(b)},
            {"footprint_area", b.width * b.depth},
            {"total_area", b.width * b.depth * b.floors},
            {"generated", b.generated},
            {"rooms", static_cast<int>(b.rooms.size())},
            {"doors", doors}, {"windows", windows},
            {"modules", static_cast<int>(b.modules.size())},
            {"window_ratio", window_ratio(b)},
            {"shell_nodes", static_cast<int>(b.shell_nodes.size())}};
}
bool rects_overlap(const ArchRoom& a, const ArchRoom& b) {
    return a.floor == b.floor && a.x < b.x + b.w - 1e-9 &&
           b.x < a.x + a.w - 1e-9 && a.z < b.z + b.d - 1e-9 &&
           b.z < a.z + a.d - 1e-9;
}
bool rects_touch(const ArchRoom& a, const ArchRoom& b) {
    if (a.floor != b.floor) return false;
    bool x_touch = std::fabs(a.x + a.w - b.x) < 0.05 ||
                   std::fabs(b.x + b.w - a.x) < 0.05;
    bool z_touch = std::fabs(a.z + a.d - b.z) < 0.05 ||
                   std::fabs(b.z + b.d - a.z) < 0.05;
    bool x_over = a.x < b.x + b.w && b.x < a.x + a.w;
    bool z_over = a.z < b.z + b.d && b.z < a.z + a.d;
    return (x_touch && z_over) || (z_touch && x_over) ||
           rects_overlap(a, b);
}
// Reachability over the room graph: seed from rooms holding an
// exterior door (or halls on floor 0), walk touching rooms and
// same-purpose halls between floors (the stair proxy).
std::set<std::string> reachable_rooms(const ArchBuilding& b) {
    std::set<std::string> seen;
    std::vector<const ArchRoom*> queue;
    auto seed = [&](const ArchRoom& r) {
        if (!seen.count(r.name)) { seen.insert(r.name); queue.push_back(&r); }
    };
    for (const auto& o : b.openings)
        if (o.kind == "door" && o.wall != "interior")
            for (const auto& r : b.rooms)
                if (r.name == o.room) seed(r);
    if (seen.empty())
        for (const auto& r : b.rooms)
            if (r.purpose == "hall" && r.floor == 0) seed(r);
    while (!queue.empty()) {
        const ArchRoom* cur = queue.back();
        queue.pop_back();
        for (const auto& r : b.rooms) {
            if (seen.count(r.name)) continue;
            bool stair = cur->purpose == "hall" && r.purpose == "hall" &&
                         std::abs(cur->floor - r.floor) == 1;
            if (rects_touch(*cur, r) || stair) seed(r);
        }
    }
    return seen;
}
json unreachable_rooms(const ArchBuilding& b) {
    auto seen = reachable_rooms(b);
    json out = json::array();
    for (const auto& r : b.rooms)
        if (!seen.count(r.name)) out.push_back(r.name);
    return out;
}
// Facade rhythm: per exterior wall+floor, window offsets should
// be evenly spaced; report spacing coefficient of variation.
struct RhythmStats {
    double worst_cv = 0, mean_cv = 0;
    int groups = 0, windows = 0;
    json detail = json::array();
};
RhythmStats rhythm_stats(const ArchBuilding& b) {
    RhythmStats st;
    std::map<std::string, std::vector<double>> groups;
    for (const auto& o : b.openings)
        if (o.kind == "window" && o.wall != "interior") {
            groups[o.wall + "_" + std::to_string(o.floor)].push_back(o.offset);
            ++st.windows;
        }
    double cv_sum = 0;
    for (auto& kv : groups) {
        auto& offs = kv.second;
        if (offs.size() < 2) continue;
        std::sort(offs.begin(), offs.end());
        std::vector<double> gaps;
        for (size_t i = 1; i < offs.size(); ++i)
            gaps.push_back(offs[i] - offs[i - 1]);
        double mean = 0;
        for (double g : gaps) mean += g;
        mean /= static_cast<double>(gaps.size());
        double var = 0;
        for (double g : gaps) var += (g - mean) * (g - mean);
        var /= static_cast<double>(gaps.size());
        double cv = mean > 0 ? std::sqrt(var) / mean : 0;
        cv_sum += cv;
        st.worst_cv = std::max(st.worst_cv, cv);
        ++st.groups;
        st.detail.push_back({{"group", kv.first},
                             {"windows", static_cast<int>(offs.size())},
                             {"mean_spacing", mean},
                             {"spacing_cv", cv}});
    }
    if (st.groups > 0) st.mean_cv = cv_sum / st.groups;
    return st;
}
double snap_error(const ArchBuilding& b, const ArchModule& m) {
    auto err = [&](double v) {
        double q = std::round(v / b.module_size) * b.module_size;
        return std::fabs(v - q);
    };
    // Position and panel length snap to the kit grid; panel
    // thickness (the short dimension) is exempt by design.
    return std::max({err(m.x), err(m.z), err(std::max(m.w, m.d))});
}
json audit_issues(const ArchBuilding& b) {
    json issues = json::array();
    const StyleDef* st = style_def(b.style);
    if (!st) {
        issues.push_back({{"issue", "unknown_style"}, {"style", b.style}});
        return issues;
    }
    if (!b.generated)
        issues.push_back({{"issue", "not_generated"}});
    if (b.floors < st->min_floors || b.floors > st->max_floors)
        issues.push_back({{"issue", "floors_out_of_style_range"},
                          {"floors", b.floors},
                          {"min", st->min_floors}, {"max", st->max_floors}});
    double wd = b.depth > 0 ? b.width / b.depth : 0;
    if (std::fabs(wd - st->wd_ratio) / st->wd_ratio > 0.45)
        issues.push_back({{"issue", "proportion_off_style"},
                          {"width_depth_ratio", wd},
                          {"target", st->wd_ratio}});
    double wr = window_ratio(b), twr = target_window_ratio(b);
    if (b.generated && std::fabs(wr - twr) / twr > 0.6)
        issues.push_back({{"issue", "window_ratio_off_target"},
                          {"window_ratio", wr}, {"target", twr}});
    int doors = 0;
    for (const auto& o : b.openings)
        if (o.kind == "door" && o.wall != "interior") ++doors;
    if (b.generated && doors == 0)
        issues.push_back({{"issue", "no_exterior_door"}});
    for (size_t i = 0; i < b.rooms.size(); ++i) {
        const ArchRoom& r = b.rooms[i];
        if (r.x < -1e-9 || r.z < -1e-9 || r.x + r.w > b.width + 1e-9 ||
            r.z + r.d > b.depth + 1e-9 || r.floor < 0 || r.floor >= b.floors)
            issues.push_back({{"issue", "room_out_of_bounds"},
                              {"room", r.name}});
        for (size_t j = i + 1; j < b.rooms.size(); ++j)
            if (rects_overlap(r, b.rooms[j]) &&
                r.purpose != "hall" && b.rooms[j].purpose != "hall")
                issues.push_back({{"issue", "rooms_overlap"},
                                  {"room_a", r.name},
                                  {"room_b", b.rooms[j].name}});
    }
    json un = unreachable_rooms(b);
    if (b.generated && !un.empty())
        issues.push_back({{"issue", "rooms_unreachable"}, {"rooms", un}});
    RhythmStats rs = rhythm_stats(b);
    if (rs.worst_cv > 0.25)
        issues.push_back({{"issue", "facade_rhythm_uneven"},
                          {"worst_spacing_cv", rs.worst_cv}});
    for (size_t i = 0; i < b.modules.size(); ++i)
        if (snap_error(b, b.modules[i]) > 0.05)
            issues.push_back({{"issue", "module_off_grid"},
                              {"module", static_cast<int>(i)},
                              {"snap_error", snap_error(b, b.modules[i])}});
    if (b.intent_max_height > 0 && building_height(b) > b.intent_max_height)
        issues.push_back({{"issue", "over_intent_max_height"},
                          {"height", building_height(b)},
                          {"max", b.intent_max_height}});
    return issues;
}
double audit_score(const ArchBuilding& b) {
    json issues = audit_issues(b);
    return clampd(1.0 - 0.15 * static_cast<double>(issues.size()), 0, 1);
}

}  // namespace

json architecture_buildings_to_json(
    const std::vector<ArchBuilding>& buildings) {
    json arr = json::array();
    for (const auto& b : buildings) {
        json rooms = json::array(), openings = json::array(),
             modules = json::array();
        for (const auto& r : b.rooms)
            rooms.push_back({{"name", r.name}, {"purpose", r.purpose},
                             {"floor", r.floor}, {"x", r.x}, {"z", r.z},
                             {"w", r.w}, {"d", r.d}, {"node", r.node}});
        for (const auto& o : b.openings)
            openings.push_back({{"name", o.name}, {"kind", o.kind},
                                {"wall", o.wall}, {"room", o.room},
                                {"floor", o.floor}, {"offset", o.offset},
                                {"width", o.width}, {"height", o.height},
                                {"sill", o.sill}, {"node", o.node}});
        for (const auto& m : b.modules)
            modules.push_back({{"kind", m.kind}, {"floor", m.floor},
                               {"x", m.x}, {"z", m.z}, {"w", m.w},
                               {"d", m.d}, {"h", m.h}, {"node", m.node}});
        arr.push_back({{"name", b.name}, {"style", b.style},
                       {"use", b.use}, {"roof", b.roof},
                       {"position", vec3_json(b.position)},
                       {"width", b.width}, {"depth", b.depth},
                       {"floor_height", b.floor_height},
                       {"floors", b.floors}, {"seed", b.seed},
                       {"module_size", b.module_size},
                       {"facade_jitter", b.facade_jitter},
                       {"generated", b.generated},
                       {"intent_area", b.intent_area},
                       {"intent_rooms", b.intent_rooms},
                       {"intent_window_ratio", b.intent_window_ratio},
                       {"intent_max_height", b.intent_max_height},
                       {"rooms", rooms}, {"openings", openings},
                       {"modules", modules},
                       {"shell_nodes", b.shell_nodes}});
    }
    return arr;
}

void architecture_buildings_from_json(
    const json& j, std::vector<ArchBuilding>& buildings) {
    buildings.clear();
    if (!j.is_array()) return;
    for (const auto& e : j) {
        if (!e.is_object() || !e.contains("name")) continue;
        ArchBuilding b;
        b.name = e.value("name", "");
        b.style = e.value("style", "cottage");
        b.use = e.value("use", "residential");
        b.roof = e.value("roof", "gable");
        b.position = vec3_of(e, "position", Vec3{0, 0, 0});
        b.width = e.value("width", 10.0);
        b.depth = e.value("depth", 8.0);
        b.floor_height = e.value("floor_height", 3.0);
        b.floors = e.value("floors", 2);
        b.seed = e.value("seed", 1);
        b.module_size = e.value("module_size", 1.0);
        b.facade_jitter = e.value("facade_jitter", 0.0);
        b.generated = e.value("generated", false);
        b.intent_area = e.value("intent_area", 0.0);
        b.intent_rooms = e.value("intent_rooms", 0);
        b.intent_window_ratio = e.value("intent_window_ratio", 0.0);
        b.intent_max_height = e.value("intent_max_height", 0.0);
        if (e.contains("rooms") && e["rooms"].is_array())
            for (const auto& rj : e["rooms"]) {
                ArchRoom r;
                r.name = rj.value("name", "");
                r.purpose = rj.value("purpose", "living");
                r.floor = rj.value("floor", 0);
                r.x = rj.value("x", 0.0); r.z = rj.value("z", 0.0);
                r.w = rj.value("w", 3.0); r.d = rj.value("d", 3.0);
                r.node = rj.value("node", "");
                b.rooms.push_back(r);
            }
        if (e.contains("openings") && e["openings"].is_array())
            for (const auto& oj : e["openings"]) {
                ArchOpening o;
                o.name = oj.value("name", "");
                o.kind = oj.value("kind", "window");
                o.wall = oj.value("wall", "south");
                o.room = oj.value("room", "");
                o.floor = oj.value("floor", 0);
                o.offset = oj.value("offset", 0.0);
                o.width = oj.value("width", 1.2);
                o.height = oj.value("height", 1.4);
                o.sill = oj.value("sill", 0.9);
                o.node = oj.value("node", "");
                b.openings.push_back(o);
            }
        if (e.contains("modules") && e["modules"].is_array())
            for (const auto& mj : e["modules"]) {
                ArchModule m;
                m.kind = mj.value("kind", "wall_panel");
                m.floor = mj.value("floor", 0);
                m.x = mj.value("x", 0.0); m.z = mj.value("z", 0.0);
                m.w = mj.value("w", 1.0); m.d = mj.value("d", 0.2);
                m.h = mj.value("h", 3.0);
                m.node = mj.value("node", "");
                b.modules.push_back(m);
            }
        if (e.contains("shell_nodes") && e["shell_nodes"].is_array())
            for (const auto& n : e["shell_nodes"])
                if (n.is_string()) b.shell_nodes.push_back(n.get<std::string>());
        buildings.push_back(b);
    }
}

namespace {
#define FIND_B()                                                     \
    std::string err;                                                 \
    ArchBuilding* b = find_building(s, op, err);                     \
    if (!b) return fail(err)
}  // namespace

ArchitectureResult building_list_op(Scene& s, const json& op) {
    (void)op;
    json arr = json::array();
    for (const auto& b : s.architecture_buildings)
        arr.push_back(building_summary(b));
    return ok({{"buildings", arr},
               {"count", static_cast<int>(arr.size())},
               {"styles", style_names()}});
}
ArchitectureResult building_inspect_op(Scene& s, const json& op) {
    FIND_B();
    json rooms = json::array(), openings = json::array();
    for (const auto& r : b->rooms) rooms.push_back(room_json(r));
    for (const auto& o : b->openings) openings.push_back(opening_json(o));
    json d = building_summary(*b);
    d["room_list"] = rooms;
    d["opening_list"] = openings;
    d["intent"] = {{"area", b->intent_area}, {"rooms", b->intent_rooms},
                   {"window_ratio", b->intent_window_ratio},
                   {"max_height", b->intent_max_height}};
    d["module_size"] = b->module_size;
    return ok(d);
}
ArchitectureResult building_intent_report_op(Scene& s, const json& op) {
    FIND_B();
    double area = b->width * b->depth * b->floors;
    json checks = json::array();
    auto check = [&](const char* name, double actual, double target,
                     double tol) {
        if (target <= 0) return;
        double dev = std::fabs(actual - target) / target;
        checks.push_back({{"check", name}, {"actual", actual},
                          {"target", target}, {"deviation_frac", dev},
                          {"met", dev <= tol}});
    };
    check("area", area, b->intent_area, 0.15);
    check("rooms", static_cast<double>(b->rooms.size()),
          b->intent_rooms, 0.01);
    check("window_ratio", window_ratio(*b), target_window_ratio(*b), 0.6);
    bool height_met = b->intent_max_height <= 0 ||
                      building_height(*b) <= b->intent_max_height;
    checks.push_back({{"check", "max_height"},
                      {"actual", building_height(*b)},
                      {"target", b->intent_max_height},
                      {"met", height_met}});
    bool all = true;
    for (const auto& c : checks)
        if (!c["met"].get<bool>()) all = false;
    return ok({{"building", b->name}, {"checks", checks},
               {"intent_met", all}, {"total_area", area},
               {"height", building_height(*b)}});
}
ArchitectureResult building_proportion_report_op(Scene& s, const json& op) {
    FIND_B();
    const StyleDef* st = style_def(b->style);
    if (!st) return fail("unknown style '" + b->style + "'");
    double wd = b->width / b->depth;
    double hw = building_height(*b) / b->width;
    return ok({{"building", b->name}, {"style", b->style},
               {"width_depth_ratio", wd}, {"target_width_depth", st->wd_ratio},
               {"width_depth_deviation_frac",
                std::fabs(wd - st->wd_ratio) / st->wd_ratio},
               {"height_width_ratio", hw}, {"target_height_width", st->hw_ratio},
               {"height_width_deviation_frac",
                std::fabs(hw - st->hw_ratio) / st->hw_ratio},
               {"floor_height", b->floor_height},
               {"target_floor_height", st->floor_height},
               {"proportioned",
                std::fabs(wd - st->wd_ratio) / st->wd_ratio <= 0.45}});
}
ArchitectureResult floor_plan_report_op(Scene& s, const json& op) {
    FIND_B();
    json floors = json::array();
    double footprint = b->width * b->depth;
    for (int f = 0; f < b->floors; ++f) {
        double room_area = 0;
        int n = 0;
        for (const auto& r : b->rooms)
            if (r.floor == f) { room_area += r.w * r.d; ++n; }
        floors.push_back({{"floor", f}, {"rooms", n},
                          {"room_area", room_area},
                          {"footprint_area", footprint},
                          {"coverage_frac",
                           footprint > 0 ? room_area / footprint : 0}});
    }
    json overlaps = json::array(), oob = json::array();
    for (size_t i = 0; i < b->rooms.size(); ++i) {
        const ArchRoom& r = b->rooms[i];
        if (r.x < 0 || r.z < 0 || r.x + r.w > b->width ||
            r.z + r.d > b->depth || r.floor < 0 || r.floor >= b->floors)
            oob.push_back(r.name);
        for (size_t j = i + 1; j < b->rooms.size(); ++j)
            if (rects_overlap(r, b->rooms[j]))
                overlaps.push_back({{"room_a", r.name},
                                    {"room_b", b->rooms[j].name}});
    }
    return ok({{"building", b->name}, {"floors", floors},
               {"overlaps", overlaps}, {"out_of_bounds", oob},
               {"plan_sound", overlaps.empty() && oob.empty()}});
}
ArchitectureResult room_program_report_op(Scene& s, const json& op) {
    FIND_B();
    const StyleDef* st = style_def(b->style);
    if (!st) return fail("unknown style '" + b->style + "'");
    std::set<std::string> have;
    for (const auto& r : b->rooms) have.insert(r.purpose);
    json missing = json::array(), present = json::array();
    for (const auto& p : split_csv(st->program))
        (have.count(p) ? present : missing).push_back(p);
    return ok({{"building", b->name}, {"style", b->style},
               {"program", split_csv(st->program)},
               {"present", present}, {"missing", missing},
               {"program_complete", missing.empty()}});
}
ArchitectureResult circulation_report_op(Scene& s, const json& op) {
    FIND_B();
    auto seen = reachable_rooms(*b);
    json un = unreachable_rooms(*b);
    int halls = 0;
    for (const auto& r : b->rooms)
        if (r.purpose == "hall") ++halls;
    return ok({{"building", b->name},
               {"rooms", static_cast<int>(b->rooms.size())},
               {"reachable", static_cast<int>(seen.size())},
               {"unreachable", un}, {"halls", halls},
               {"circulation_sound", un.empty() && !b->rooms.empty()},
               {"model", "room-touch graph seeded from exterior doors; "
                         "halls between floors are the stair proxy"}});
}
ArchitectureResult egress_report_op(Scene& s, const json& op) {
    FIND_B();
    std::vector<const ArchOpening*> doors;
    for (const auto& o : b->openings)
        if (o.kind == "door" && o.wall != "interior") doors.push_back(&o);
    json per_room = json::array();
    double worst = 0;
    for (const auto& r : b->rooms) {
        double best = -1;
        double cx = r.x + r.w / 2, cz = r.z + r.d / 2;
        for (const ArchOpening* d : doors) {
            double dx = 0, dz = 0;
            if (d->wall == "south") { dx = d->offset; dz = 0; }
            else if (d->wall == "north") { dx = d->offset; dz = b->depth; }
            else if (d->wall == "west") { dx = 0; dz = d->offset; }
            else { dx = b->width; dz = d->offset; }
            double dist = std::fabs(cx - dx) + std::fabs(cz - dz) +
                          std::abs(r.floor - d->floor) * b->floor_height;
            if (best < 0 || dist < best) best = dist;
        }
        if (best > worst) worst = best;
        per_room.push_back({{"room", r.name}, {"egress_distance", best}});
    }
    return ok({{"building", b->name},
               {"exterior_doors", static_cast<int>(doors.size())},
               {"worst_egress_distance", doors.empty() ? -1 : worst},
               {"per_room", per_room},
               {"egress_sound", !doors.empty() && worst <= 45},
               {"model", "room-centre to door Manhattan distance plus "
                         "floor drop; stated proxy, not a code review"}});
}
ArchitectureResult opening_report_op(Scene& s, const json& op) {
    FIND_B();
    int doors = 0, windows = 0;
    json narrow = json::array(), misaligned = json::array();
    for (const auto& o : b->openings) {
        if (o.kind == "door") {
            ++doors;
            if (o.width < 0.8) narrow.push_back(o.name);
        } else ++windows;
        double len = wall_length(*b, o.wall);
        if (o.wall != "interior" &&
            (o.offset - o.width / 2 < 0 || o.offset + o.width / 2 > len ||
             o.sill + o.height > b->floor_height))
            misaligned.push_back(o.name);
    }
    return ok({{"building", b->name}, {"doors", doors},
               {"windows", windows}, {"window_area", window_area(*b)},
               {"facade_area", facade_area(*b)},
               {"window_ratio", window_ratio(*b)},
               {"target_window_ratio", target_window_ratio(*b)},
               {"narrow_doors", narrow}, {"out_of_wall", misaligned}});
}
// --- v7 slice 1: measured daylight -------------------------------------------
// Raycast sky-visibility and direct-sun occlusion from openings
// against real scene triangles. Sun position is a stated
// astronomical model (declination/hour-angle from declared
// latitude, day-of-year, solar time); occlusion is measured.
struct DVec { double x, y, z; };
DVec dsub(DVec a, DVec b) { return {a.x-b.x, a.y-b.y, a.z-b.z}; }
double ddot(DVec a, DVec b) { return a.x*b.x + a.y*b.y + a.z*b.z; }
DVec dcross(DVec a, DVec b) {
    return {a.y*b.z-a.z*b.y, a.z*b.x-a.x*b.z, a.x*b.y-a.y*b.x};
}
double dlen(DVec a) { return std::sqrt(ddot(a, a)); }
DVec dnorm(DVec a) { double l = dlen(a); return l > 0 ? DVec{a.x/l, a.y/l, a.z/l} : a; }
bool ray_tri(DVec o, DVec d, DVec a, DVec b, DVec c, double& t) {
    DVec e1 = dsub(b, a), e2 = dsub(c, a);
    DVec p = dcross(d, e2);
    double det = ddot(e1, p);
    if (std::fabs(det) < 1e-12) return false;
    double inv = 1.0 / det;
    DVec s = dsub(o, a);
    double u = ddot(s, p) * inv;
    if (u < -1e-9 || u > 1 + 1e-9) return false;
    DVec q = dcross(s, e1);
    double v = ddot(d, q) * inv;
    if (v < -1e-9 || u + v > 1 + 1e-9) return false;
    t = ddot(e2, q) * inv;
    return t > 1e-4;
}
// Nearest hit distance against every mesh node except excluded
// names (the building's own shell/openings/rooms/modules).
double raycast_scene(Scene& s, DVec o, DVec d,
                     const std::set<std::string>& exclude,
                     std::string* hit_node) {
    double best = 1e18;
    for (size_t ni = 0; ni < s.nodes.size(); ++ni) {
        const Node& n = s.nodes[ni];
        if (n.mesh < 0 || n.mesh >= static_cast<int>(s.meshes.size()))
            continue;
        if (exclude.count(n.name)) continue;
        const Mesh& m = s.meshes[n.mesh];
        Mat4 wm = s.world_matrix(static_cast<int>(ni));
        for (const Face& f : m.faces) {
            for (size_t k = 2; k < f.v.size(); ++k) {
                if (f.v[0] >= m.positions.size() ||
                    f.v[k-1] >= m.positions.size() ||
                    f.v[k] >= m.positions.size()) continue;
                auto wp = [&](uint32_t vi) {
                    Vec3 p = transform_point(wm, m.positions[vi]);
                    return DVec{p.x, p.y, p.z};
                };
                double t;
                if (ray_tri(o, d, wp(f.v[0]), wp(f.v[k-1]), wp(f.v[k]), t) &&
                    t < best) {
                    best = t;
                    if (hit_node) *hit_node = n.name;
                }
            }
        }
    }
    return best;
}
std::set<std::string> own_nodes(const ArchBuilding& b) {
    std::set<std::string> ex(b.shell_nodes.begin(), b.shell_nodes.end());
    for (const auto& r : b.rooms) ex.insert(r.node);
    for (const auto& o : b.openings) ex.insert(o.node);
    for (const auto& m : b.modules) ex.insert(m.node);
    return ex;
}
DVec opening_normal(const ArchOpening& o) {
    if (o.wall == "south") return {0, 0, -1};
    if (o.wall == "north") return {0, 0, 1};
    if (o.wall == "west") return {-1, 0, 0};
    if (o.wall == "east") return {1, 0, 0};
    return {0, 1, 0};
}
// Visible-sky fraction: cosine-weighted hemisphere rays about the
// outward normal (deterministic golden-spiral samples).
double sky_fraction(Scene& s, const ArchBuilding& b,
                    const ArchOpening& o, int samples,
                    std::string* worst_blocker) {
    Vec3 c = opening_centre(b, o);
    DVec n = opening_normal(o);
    DVec origin{c.x + n.x * 0.15, c.y + n.y * 0.15, c.z + n.z * 0.15};
    DVec tangent = dnorm(dcross(n, std::fabs(n.y) > 0.9 ? DVec{1,0,0} : DVec{0,1,0}));
    DVec bitan = dcross(n, tangent);
    auto ex = own_nodes(b);
    double weighted = 0, total = 0;
    std::map<std::string, int> blockers;
    const double golden = 2.399963229728653;
    for (int i = 0; i < samples; ++i) {
        double u = (i + 0.5) / samples;          // cos(theta) in (0,1]
        double r = std::sqrt(std::max(0.0, 1 - u * u));
        double phi = i * golden;
        DVec d{n.x*u + (tangent.x*std::cos(phi) + bitan.x*std::sin(phi))*r,
               n.y*u + (tangent.y*std::cos(phi) + bitan.y*std::sin(phi))*r,
               n.z*u + (tangent.z*std::cos(phi) + bitan.z*std::sin(phi))*r};
        d = dnorm(d);
        if (d.y < -0.02) continue;  // below horizon: not sky
        double w = u;               // cosine weight vs opening plane
        total += w;
        std::string hit;
        double t = raycast_scene(s, origin, d, ex, &hit);
        if (t > 1e17) weighted += w;
        else blockers[hit]++;
    }
    if (worst_blocker && !blockers.empty()) {
        auto it = std::max_element(blockers.begin(), blockers.end(),
            [](auto& a, auto& b2) { return a.second < b2.second; });
        *worst_blocker = it->first;
    }
    return total > 0 ? weighted / total : 0;
}
// Stated astronomical model: declination + hour angle.
// Axes: +x east, +z south (so north wall faces -z... buildings
// declare south at position.z, north at +depth; sun azimuth is
// measured accordingly and labelled).
struct SunPos { double altitude_deg, azimuth_deg; DVec dir; };
SunPos sun_position(double latitude_deg, double day_of_year,
                    double solar_hour) {
    const double pi = 3.141592653589793;
    double decl = -23.44 * std::cos(2 * pi * (day_of_year + 10) / 365.0);
    double lat = latitude_deg * pi / 180, dec = decl * pi / 180;
    double ha = (solar_hour - 12) * 15 * pi / 180;
    double sin_alt = std::sin(lat)*std::sin(dec) +
                     std::cos(lat)*std::cos(dec)*std::cos(ha);
    double alt = std::asin(clampd(sin_alt, -1, 1));
    double cos_az = (std::sin(dec) - std::sin(alt)*std::sin(lat)) /
                    std::max(1e-9, std::cos(alt)*std::cos(lat));
    double az = std::acos(clampd(cos_az, -1, 1));  // from north, morning
    if (solar_hour > 12) az = 2 * pi - az;
    // Direction TO the sun: north = +z in building convention.
    DVec dir{std::sin(az)*std::cos(alt), std::sin(alt),
             std::cos(az)*std::cos(alt)};
    return {alt * 180 / pi, az * 180 / pi, dnorm(dir)};
}
ArchitectureResult daylight_report_op(Scene& s, const json& op) {
    FIND_B();
    int samples = static_cast<int>(num(op, "samples", 128));
    samples = std::max(16, std::min(1024, samples));
    json per_room = json::array();
    double worst = 1e9, worst_sky = 1e9;
    for (const auto& r : b->rooms) {
        double glazed = 0, sky_weighted = 0;
        for (const auto& o : b->openings)
            if (o.kind == "window" && o.room == r.name) {
                glazed += o.width * o.height;
                sky_weighted += o.width * o.height *
                                sky_fraction(s, *b, o, samples, nullptr);
            }
        for (const auto& o : b->openings) {
            if (o.kind != "window" || !o.room.empty() ||
                o.floor != r.floor || o.wall == "interior")
                continue;
            bool behind = false;
            if (o.wall == "south") behind = r.z < 0.1;
            if (o.wall == "north") behind = r.z + r.d > b->depth - 0.1;
            if (o.wall == "west") behind = r.x < 0.1;
            if (o.wall == "east") behind = r.x + r.w > b->width - 0.1;
            if (behind) {
                glazed += o.width * o.height * 0.5;
                sky_weighted += o.width * o.height * 0.5 *
                                sky_fraction(s, *b, o, samples, nullptr);
            }
        }
        double ratio = r.w * r.d > 0 ? glazed / (r.w * r.d) : 0;
        double sky = glazed > 0 ? sky_weighted / glazed : 0;
        if (r.purpose != "hall" && r.purpose != "storage") {
            worst = std::min(worst, ratio);
            if (glazed > 0) worst_sky = std::min(worst_sky, sky);
        }
        per_room.push_back({{"room", r.name}, {"glazed_area", glazed},
                            {"floor_area", r.w * r.d},
                            {"daylight_ratio", ratio},
                            {"visible_sky_fraction", sky},
                            {"effective_daylight_ratio", ratio * sky}});
    }
    return ok({{"building", b->name}, {"per_room", per_room},
               {"worst_daylight_ratio", worst > 1e8 ? 0 : worst},
               {"worst_visible_sky_fraction", worst_sky > 1e8 ? 0 : worst_sky},
               {"samples_per_opening", samples},
               {"model", "raycast visible-sky fraction per opening "
                         "(cosine-weighted hemisphere vs real scene "
                         "triangles) times glazed/floor ratio; no "
                         "interreflection, no glazing transmittance"}});
}
ArchitectureResult sky_visibility_report_op(Scene& s, const json& op) {
    FIND_B();
    int samples = static_cast<int>(num(op, "samples", 256));
    samples = std::max(16, std::min(2048, samples));
    json per = json::array();
    double worst = 1e9;
    std::string worst_name;
    for (const auto& o : b->openings) {
        if (o.wall == "interior") continue;
        std::string blocker;
        double f = sky_fraction(s, *b, o, samples, &blocker);
        if (f < worst) { worst = f; worst_name = o.name; }
        per.push_back({{"opening", o.name}, {"kind", o.kind},
                       {"wall", o.wall}, {"floor", o.floor},
                       {"visible_sky_fraction", f},
                       {"main_blocker", blocker}});
    }
    return ok({{"building", b->name}, {"per_opening", per},
               {"worst_opening", worst_name},
               {"worst_visible_sky_fraction", worst > 1e8 ? 0 : worst},
               {"samples_per_opening", samples},
               {"model", "cosine-weighted hemisphere raycast vs real "
                         "scene triangles; own shell excluded"}});
}
ArchitectureResult sun_path_report_op(Scene& s, const json& op) {
    (void)s;
    double lat = num(op, "latitude_deg", 37.27);
    double day = num(op, "day_of_year", 172);
    if (lat < -90 || lat > 90)
        return fail("latitude_deg out of range [-90, 90]");
    if (day < 1 || day > 366)
        return fail("day_of_year out of range [1, 366]");
    json hours = json::array();
    double sunrise = -1, sunset = -1, noon_alt = -90;
    for (double h = 0; h <= 24.001; h += 0.5) {
        SunPos sp = sun_position(lat, day, h);
        if (sp.altitude_deg > 0 && sunrise < 0) sunrise = h;
        if (sp.altitude_deg > 0) sunset = h;
        noon_alt = std::max(noon_alt, sp.altitude_deg);
        hours.push_back({{"solar_hour", h},
                         {"altitude_deg", sp.altitude_deg},
                         {"azimuth_deg", sp.azimuth_deg}});
    }
    return ok({{"latitude_deg", lat}, {"day_of_year", day},
               {"sunrise_hour", sunrise}, {"sunset_hour", sunset},
               {"day_length_hours",
                sunrise >= 0 ? sunset - sunrise : 0},
               {"max_altitude_deg", noon_alt}, {"path", hours},
               {"model", "stated astronomical model: declination + "
                         "hour angle, solar time, no equation-of-time "
                         "or refraction correction"}});
}
ArchitectureResult direct_sun_report_op(Scene& s, const json& op) {
    FIND_B();
    double lat = num(op, "latitude_deg", 37.27);
    double day = num(op, "day_of_year", 172);
    if (lat < -90 || lat > 90)
        return fail("latitude_deg out of range [-90, 90]");
    if (day < 1 || day > 366)
        return fail("day_of_year out of range [1, 366]");
    auto ex = own_nodes(*b);
    json per = json::array();
    double worst_hours = 1e9;
    for (const auto& o : b->openings) {
        if (o.kind != "window" || o.wall == "interior") continue;
        Vec3 c = opening_centre(*b, o);
        DVec n = opening_normal(o);
        DVec origin{c.x + n.x * 0.15, c.y + n.y * 0.15,
                    c.z + n.z * 0.15};
        double lit = 0, facing = 0;
        for (double h = 4; h <= 20.001; h += 0.25) {
            SunPos sp = sun_position(lat, day, h);
            if (sp.altitude_deg <= 0) continue;
            if (ddot(n, sp.dir) <= 0) continue;
            facing += 0.25;
            if (raycast_scene(s, origin, sp.dir, ex, nullptr) > 1e17)
                lit += 0.25;
        }
        worst_hours = std::min(worst_hours, lit);
        per.push_back({{"opening", o.name}, {"wall", o.wall},
                       {"floor", o.floor},
                       {"direct_sun_hours", lit},
                       {"sun_facing_hours", facing}});
    }
    return ok({{"building", b->name}, {"latitude_deg", lat},
               {"day_of_year", day}, {"per_opening", per},
               {"worst_direct_sun_hours",
                worst_hours > 1e8 ? 0 : worst_hours},
               {"model", "sun position stated astronomical model; "
                         "occlusion raycast vs real scene triangles "
                         "every 15 solar minutes"}});
}
ArchitectureResult ventilation_proxy_report_op(Scene& s, const json& op) {
    FIND_B();
    std::set<std::string> walls;
    double open_area = 0;
    for (const auto& o : b->openings)
        if (o.wall != "interior") {
            walls.insert(o.wall);
            open_area += o.width * o.height;
        }
    bool cross = (walls.count("north") && walls.count("south")) ||
                 (walls.count("east") && walls.count("west"));
    double volume = b->width * b->depth * b->floors * b->floor_height;
    return ok({{"building", b->name},
               {"walls_with_openings",
                std::vector<std::string>(walls.begin(), walls.end())},
               {"cross_ventilation", cross},
               {"opening_area", open_area},
               {"opening_to_volume", volume > 0 ? open_area / volume : 0},
               {"model", "opposite-wall openings plus area/volume; "
                         "stated proxy, no airflow simulation"}});
}
ArchitectureResult structural_grid_report_op(Scene& s, const json& op) {
    FIND_B();
    int cols_x = std::max(1, static_cast<int>(std::llround(
                                 b->width / (b->module_size * 3))));
    int cols_z = std::max(1, static_cast<int>(std::llround(
                                 b->depth / (b->module_size * 3))));
    double span_x = b->width / cols_x, span_z = b->depth / cols_z;
    int columns = 0;
    for (const auto& m : b->modules)
        if (m.kind == "column") ++columns;
    return ok({{"building", b->name}, {"module_size", b->module_size},
               {"grid_bays_x", cols_x}, {"grid_bays_z", cols_z},
               {"span_x", span_x}, {"span_z", span_z},
               {"max_span", std::max(span_x, span_z)},
               {"columns_placed", columns},
               {"span_sound", std::max(span_x, span_z) <= 9},
               {"model", "declared 3-module structural bay; span is a "
                         "stated proxy, not engineering"}});
}
ArchitectureResult facade_rhythm_report_op(Scene& s, const json& op) {
    FIND_B();
    RhythmStats rs = rhythm_stats(*b);
    return ok({{"building", b->name}, {"windows", rs.windows},
               {"groups", rs.groups}, {"mean_spacing_cv", rs.mean_cv},
               {"worst_spacing_cv", rs.worst_cv}, {"detail", rs.detail},
               {"rhythm_even", rs.worst_cv <= 0.25}});
}
ArchitectureResult interior_exterior_report_op(Scene& s, const json& op) {
    FIND_B();
    json orphan = json::array();
    for (const auto& o : b->openings) {
        if (o.wall == "interior") continue;
        bool backed = false;
        for (const auto& r : b->rooms) {
            if (r.floor != o.floor) continue;
            if (o.wall == "south" && r.z < 0.1 &&
                o.offset >= r.x && o.offset <= r.x + r.w) backed = true;
            if (o.wall == "north" && r.z + r.d > b->depth - 0.1 &&
                o.offset >= r.x && o.offset <= r.x + r.w) backed = true;
            if (o.wall == "west" && r.x < 0.1 &&
                o.offset >= r.z && o.offset <= r.z + r.d) backed = true;
            if (o.wall == "east" && r.x + r.w > b->width - 0.1 &&
                o.offset >= r.z && o.offset <= r.z + r.d) backed = true;
        }
        if (!backed) orphan.push_back(o.name);
    }
    double room_area = 0;
    for (const auto& r : b->rooms) room_area += r.w * r.d;
    double total = b->width * b->depth * b->floors;
    return ok({{"building", b->name},
               {"orphan_openings", orphan},
               {"room_area", room_area}, {"total_area", total},
               {"interior_coverage_frac", total > 0 ? room_area / total : 0},
               {"consistent", orphan.empty()}});
}
ArchitectureResult modular_kit_report_op(Scene& s, const json& op) {
    FIND_B();
    std::map<std::string, int> kinds;
    double worst = 0, sum = 0;
    json off = json::array();
    for (size_t i = 0; i < b->modules.size(); ++i) {
        kinds[b->modules[i].kind]++;
        double e = snap_error(*b, b->modules[i]);
        worst = std::max(worst, e);
        sum += e;
        if (e > 0.05)
            off.push_back({{"module", static_cast<int>(i)},
                           {"kind", b->modules[i].kind},
                           {"snap_error", e}});
    }
    json kind_json = json::object();
    for (const auto& kv : kinds) kind_json[kv.first] = kv.second;
    return ok({{"building", b->name},
               {"modules", static_cast<int>(b->modules.size())},
               {"kinds", kind_json}, {"module_size", b->module_size},
               {"worst_snap_error", worst},
               {"mean_snap_error",
                b->modules.empty() ? 0 : sum / b->modules.size()},
               {"off_grid", off}, {"kit_sound", off.empty()}});
}
ArchitectureResult clearance_report_op(Scene& s, const json& op) {
    FIND_B();
    json tight = json::array();
    double min_dim = 1e9;
    for (const auto& r : b->rooms) {
        double m = std::min(r.w, r.d);
        min_dim = std::min(min_dim, m);
        if (m < 1.2 && r.purpose != "hall")
            tight.push_back({{"room", r.name}, {"min_dimension", m}});
    }
    return ok({{"building", b->name},
               {"floor_height", b->floor_height},
               {"ceiling_clear", b->floor_height >= 2.4},
               {"min_room_dimension", min_dim > 1e8 ? 0 : min_dim},
               {"tight_rooms", tight},
               {"clearance_sound",
                b->floor_height >= 2.4 && tight.empty()}});
}
ArchitectureResult building_audit_op(Scene& s, const json& op) {
    FIND_B();
    json issues = audit_issues(*b);
    return ok({{"building", b->name}, {"issues", issues},
               {"issue_count", static_cast<int>(issues.size())},
               {"score", audit_score(*b)}});
}
ArchitectureResult building_gate_op(Scene& s, const json& op) {
    FIND_B();
    json issues = audit_issues(*b);
    double score = audit_score(*b);
    return ok({{"building", b->name}, {"pass", issues.empty()},
               {"score", score}, {"issues", issues}});
}

ArchitectureResult building_declare_op(Scene& s, const json& op) {
    std::string name = str(op, "name");
    if (name.empty()) name = str(op, "building");
    if (name.empty()) return fail("name the building (name=...)");
    for (const auto& b : s.architecture_buildings)
        if (b.name == name) return fail("building '" + name + "' exists");
    ArchBuilding b;
    b.name = name;
    b.style = lower(str(op, "style", "cottage"));
    const StyleDef* st = style_def(b.style);
    if (!st)
        return fail("unknown style '" + b.style + "' (known: " +
                    style_names() + ")");
    b.use = lower(str(op, "use", st->use));
    if (!known_use(b.use)) return fail("unknown use '" + b.use + "'");
    b.roof = lower(str(op, "roof", "gable"));
    if (!known_roof(b.roof))
        return fail("unknown roof '" + b.roof + "' (flat/gable/hip)");
    b.position = vec3_of(op, "position", Vec3{0, 0, 0});
    b.width = num(op, "width", 10);
    b.depth = num(op, "depth", b.width / st->wd_ratio);
    b.floors = static_cast<int>(num(op, "floors", st->min_floors));
    b.floor_height = num(op, "floor_height", st->floor_height);
    b.seed = static_cast<int>(num(op, "seed", 1));
    b.module_size = num(op, "module_size", 1.0);
    b.facade_jitter = num(op, "facade_jitter", 0);
    b.intent_area = num(op, "intent_area", 0);
    b.intent_rooms = static_cast<int>(num(op, "intent_rooms", 0));
    b.intent_window_ratio = num(op, "intent_window_ratio", 0);
    b.intent_max_height = num(op, "intent_max_height", 0);
    if (b.width <= 0 || b.depth <= 0 || b.floors < 1 || b.floors > 40 ||
        b.floor_height <= 0 || b.module_size <= 0)
        return fail("width/depth/floors/floor_height/module_size "
                    "must be positive (floors 1..40)");
    s.architecture_buildings.push_back(b);
    return ok(building_summary(s.architecture_buildings.back()),
              "declared building " + name);
}
ArchitectureResult building_remove_op(Scene& s, const json& op) {
    FIND_B();
    std::string name = b->name;
    remove_building_nodes(s, *b);
    s.architecture_buildings.erase(
        s.architecture_buildings.begin() +
        (b - s.architecture_buildings.data()));
    return ok({{"removed", name}}, "removed building " + name);
}
ArchitectureResult building_copy_op(Scene& s, const json& op) {
    FIND_B();
    std::string new_name = str(op, "new_name");
    if (new_name.empty()) new_name = b->name + "_copy";
    for (const auto& o : s.architecture_buildings)
        if (o.name == new_name) return fail("building '" + new_name + "' exists");
    ArchBuilding copy = *b;
    copy.name = new_name;
    copy.position = vec3_of(op, "position",
                            b->position + Vec3{static_cast<float>(b->width + 4), 0, 0});
    copy.shell_nodes.clear();
    for (auto& r : copy.rooms) r.node.clear();
    for (auto& o : copy.openings) o.node.clear();
    for (auto& m : copy.modules) m.node.clear();
    s.architecture_buildings.push_back(copy);
    ArchBuilding& placed = s.architecture_buildings.back();
    if (placed.generated) sync_building_nodes(s, placed);
    return ok(building_summary(placed), "copied to " + new_name);
}
ArchitectureResult building_generate_op(Scene& s, const json& op) {
    FIND_B();
    generate_building(s, *b);
    json d = building_summary(*b);
    d["score"] = audit_score(*b);
    d["issues"] = audit_issues(*b);
    return ok(d, "generated building " + b->name);
}
ArchitectureResult building_intent_set_op(Scene& s, const json& op) {
    FIND_B();
    if (op.contains("intent_area")) b->intent_area = num(op, "intent_area", 0);
    if (op.contains("intent_rooms"))
        b->intent_rooms = static_cast<int>(num(op, "intent_rooms", 0));
    if (op.contains("intent_window_ratio"))
        b->intent_window_ratio = num(op, "intent_window_ratio", 0);
    if (op.contains("intent_max_height"))
        b->intent_max_height = num(op, "intent_max_height", 0);
    return building_intent_report_op(s, op);
}
ArchitectureResult room_add_op(Scene& s, const json& op) {
    FIND_B();
    ArchRoom r;
    r.name = str(op, "room");
    if (r.name.empty()) r.name = str(op, "room_name");
    if (r.name.empty()) return fail("name the room (room=...)");
    for (const auto& o : b->rooms)
        if (o.name == r.name) return fail("room '" + r.name + "' exists");
    r.purpose = lower(str(op, "purpose", "living"));
    if (!known_purpose(r.purpose))
        return fail("unknown purpose '" + r.purpose + "'");
    r.floor = static_cast<int>(num(op, "floor", 0));
    r.x = num(op, "x", 0); r.z = num(op, "z", 0);
    r.w = num(op, "w", 3); r.d = num(op, "d", 3);
    if (r.w <= 0 || r.d <= 0) return fail("room w/d must be positive");
    b->rooms.push_back(r);
    if (b->generated) sync_building_nodes(s, *b);
    return ok(room_json(b->rooms.back()), "added room " + r.name);
}
ArchitectureResult room_remove_op(Scene& s, const json& op) {
    FIND_B();
    std::string room = str(op, "room");
    for (size_t i = 0; i < b->rooms.size(); ++i)
        if (b->rooms[i].name == room) {
            remove_node_named(s, b->rooms[i].node);
            b->rooms.erase(b->rooms.begin() + static_cast<long>(i));
            return ok({{"removed", room}}, "removed room " + room);
        }
    return fail("no room named '" + room + "'");
}
ArchitectureResult opening_add_op(Scene& s, const json& op) {
    FIND_B();
    ArchOpening o;
    o.name = str(op, "opening");
    if (o.name.empty()) o.name = str(op, "opening_name");
    if (o.name.empty())
        o.name = "opening_" + std::to_string(b->openings.size());
    for (const auto& e : b->openings)
        if (e.name == o.name) return fail("opening '" + o.name + "' exists");
    o.kind = lower(str(op, "kind", "window"));
    if (o.kind != "door" && o.kind != "window")
        return fail("unknown opening kind '" + o.kind + "' (door/window)");
    o.wall = lower(str(op, "wall", "south"));
    if (!known_wall(o.wall)) return fail("unknown wall '" + o.wall + "'");
    o.room = str(op, "room");
    o.floor = static_cast<int>(num(op, "floor", 0));
    o.offset = num(op, "offset", wall_length(*b, o.wall) / 2);
    o.width = num(op, "width", o.kind == "door" ? 1.0 : 1.4);
    o.height = num(op, "height", o.kind == "door" ? 2.1 : 1.5);
    o.sill = num(op, "sill", o.kind == "door" ? 0 : 0.9);
    if (o.width <= 0 || o.height <= 0)
        return fail("opening width/height must be positive");
    b->openings.push_back(o);
    if (b->generated) sync_building_nodes(s, *b);
    return ok(opening_json(b->openings.back()), "added opening " + o.name);
}
ArchitectureResult opening_remove_op(Scene& s, const json& op) {
    FIND_B();
    std::string opening = str(op, "opening");
    for (size_t i = 0; i < b->openings.size(); ++i)
        if (b->openings[i].name == opening) {
            remove_node_named(s, b->openings[i].node);
            b->openings.erase(b->openings.begin() + static_cast<long>(i));
            return ok({{"removed", opening}}, "removed opening " + opening);
        }
    return fail("no opening named '" + opening + "'");
}
ArchitectureResult modular_kit_apply_op(Scene& s, const json& op) {
    FIND_B();
    double before = 0;
    for (const auto& m : b->modules) before = std::max(before, snap_error(*b, m));
    b->modules.clear();
    // Wall panels along south/north, columns on the structural
    // grid, floor slabs per bay — all snapped to module_size.
    double ms = b->module_size;
    auto snap = [&](double v) { return std::round(v / ms) * ms; };
    for (int f = 0; f < b->floors; ++f) {
        for (double x = 0; x + ms <= b->width + 1e-9; x += ms) {
            ArchModule p;
            p.kind = "wall_panel"; p.floor = f;
            p.x = snap(x); p.z = 0; p.w = ms; p.d = 0.2;
            p.h = b->floor_height;
            b->modules.push_back(p);
            ArchModule q = p;
            q.z = snap(b->depth - 0.2);
            b->modules.push_back(q);
        }
        int bays_x = std::max(1, static_cast<int>(std::llround(b->width / (ms * 3))));
        int bays_z = std::max(1, static_cast<int>(std::llround(b->depth / (ms * 3))));
        for (int i = 0; i <= bays_x; ++i)
            for (int j = 0; j <= bays_z; ++j) {
                ArchModule c;
                c.kind = "column"; c.floor = f;
                c.x = snap(i * b->width / bays_x - 0.15);
                c.z = snap(j * b->depth / bays_z - 0.15);
                c.w = ms; c.d = ms; c.h = b->floor_height;
                b->modules.push_back(c);
            }
    }
    if (b->generated) sync_building_nodes(s, *b);
    json d = modular_kit_report_op(s, op).data;
    d["worst_snap_error_before"] = before;
    return ok(d, "applied modular kit to " + b->name);
}
ArchitectureResult proportion_repair_op(Scene& s, const json& op) {
    FIND_B();
    const StyleDef* st = style_def(b->style);
    if (!st) return fail("unknown style '" + b->style + "'");
    double before = b->width / b->depth;
    double area = b->width * b->depth;
    b->width = std::sqrt(area * st->wd_ratio);
    b->depth = area / b->width;
    // Rooms/openings were laid out on the old footprint; clear
    // them so regeneration lays out honestly on the new one.
    b->rooms.clear();
    b->openings.clear();
    b->modules.clear();
    if (b->generated) generate_building(s, *b);
    return ok({{"building", b->name},
               {"width_depth_before", before},
               {"width_depth_after", b->width / b->depth},
               {"target", st->wd_ratio}, {"width", b->width},
               {"depth", b->depth}, {"score", audit_score(*b)}},
              "repaired proportions of " + b->name);
}
ArchitectureResult circulation_repair_op(Scene& s, const json& op) {
    FIND_B();
    json before = unreachable_rooms(*b);
    int doors_before = 0;
    for (const auto& o : b->openings)
        if (o.kind == "door" && o.wall != "interior") ++doors_before;
    if (doors_before == 0) {
        ArchOpening door;
        door.name = "main_door";
        door.kind = "door"; door.wall = "south"; door.floor = 0;
        door.offset = b->width / 2; door.width = 1.0; door.height = 2.1;
        for (const auto& r : b->rooms)
            if (r.purpose == "hall" && r.floor == 0) door.room = r.name;
        b->openings.push_back(door);
    }
    // Add a hall on any floor that lacks one, spanning the south
    // strip so its rooms touch it.
    for (int f = 0; f < b->floors; ++f) {
        bool has_hall = false;
        for (const auto& r : b->rooms)
            if (r.purpose == "hall" && r.floor == f) has_hall = true;
        if (!has_hall) {
            ArchRoom hall;
            hall.name = "hall_" + std::to_string(f);
            hall.purpose = "hall"; hall.floor = f;
            hall.x = 0; hall.z = 0; hall.w = b->width; hall.d = 1.6;
            b->rooms.push_back(hall);
        }
    }
    if (b->generated) sync_building_nodes(s, *b);
    return ok({{"building", b->name}, {"unreachable_before", before},
               {"unreachable_after", unreachable_rooms(*b)},
               {"exterior_doors_before", doors_before},
               {"score", audit_score(*b)}},
              "repaired circulation of " + b->name);
}
ArchitectureResult opening_repair_op(Scene& s, const json& op) {
    FIND_B();
    double before = window_ratio(*b);
    double target = target_window_ratio(*b);
    int added = 0, removed = 0;
    // Clamp out-of-wall openings back inside their wall.
    for (auto& o : b->openings) {
        if (o.wall == "interior") continue;
        double len = wall_length(*b, o.wall);
        o.offset = clampd(o.offset, o.width / 2, len - o.width / 2);
        o.sill = clampd(o.sill, 0, std::max(0.0, b->floor_height - o.height));
    }
    while (window_ratio(*b) < target * 0.8 && added < 200) {
        ArchOpening o;
        o.name = "win_repair_" + std::to_string(b->openings.size());
        o.kind = "window";
        o.wall = added % 2 == 0 ? "south" : "north";
        o.floor = added % std::max(1, b->floors);
        double len = wall_length(*b, o.wall);
        o.offset = len * ((added % 5) + 1) / 6.0;
        o.width = 1.6; o.height = 1.8; o.sill = 0.8;
        b->openings.push_back(o);
        ++added;
    }
    while (window_ratio(*b) > target * 1.6) {
        bool dropped = false;
        for (size_t i = b->openings.size(); i-- > 0;)
            if (b->openings[i].kind == "window") {
                b->openings.erase(b->openings.begin() +
                                  static_cast<long>(i));
                ++removed;
                dropped = true;
                break;
            }
        if (!dropped) break;
    }
    if (b->generated) sync_building_nodes(s, *b);
    return ok({{"building", b->name}, {"window_ratio_before", before},
               {"window_ratio_after", window_ratio(*b)},
               {"target", target}, {"windows_added", added},
               {"windows_removed", removed}, {"score", audit_score(*b)}},
              "repaired openings of " + b->name);
}
ArchitectureResult facade_rhythm_repair_op(Scene& s, const json& op) {
    FIND_B();
    RhythmStats before = rhythm_stats(*b);
    std::map<std::string, std::vector<ArchOpening*>> groups;
    for (auto& o : b->openings)
        if (o.kind == "window" && o.wall != "interior")
            groups[o.wall + "_" + std::to_string(o.floor)].push_back(&o);
    int respaced = 0;
    for (auto& kv : groups) {
        auto& wins = kv.second;
        std::sort(wins.begin(), wins.end(),
                  [](const ArchOpening* a, const ArchOpening* c) {
                      return a->offset < c->offset;
                  });
        double len = wall_length(*b, wins.front()->wall);
        for (size_t i = 0; i < wins.size(); ++i) {
            wins[i]->offset = len * (i + 1) / (wins.size() + 1);
            ++respaced;
        }
    }
    b->facade_jitter = 0;
    if (b->generated) sync_building_nodes(s, *b);
    RhythmStats after = rhythm_stats(*b);
    return ok({{"building", b->name},
               {"worst_spacing_cv_before", before.worst_cv},
               {"worst_spacing_cv_after", after.worst_cv},
               {"windows_respaced", respaced},
               {"score", audit_score(*b)}},
              "repaired facade rhythm of " + b->name);
}
ArchitectureResult building_rescale_op(Scene& s, const json& op) {
    FIND_B();
    double factor = num(op, "factor", 1.0);
    if (factor <= 0) return fail("factor must be positive");
    double area_before = b->width * b->depth * b->floors;
    b->width *= factor;
    b->depth *= factor;
    for (auto& r : b->rooms) {
        r.x *= factor; r.z *= factor; r.w *= factor; r.d *= factor;
    }
    for (auto& o : b->openings) o.offset *= factor;
    for (auto& m : b->modules) {
        m.x *= factor; m.z *= factor; m.w *= factor; m.d *= factor;
    }
    if (b->generated) sync_building_nodes(s, *b);
    return ok({{"building", b->name}, {"factor", factor},
               {"area_before", area_before},
               {"area_after", b->width * b->depth * b->floors},
               {"width", b->width}, {"depth", b->depth}},
              "rescaled " + b->name);
}
ArchitectureResult building_repair_pass_op(Scene& s, const json& op) {
    FIND_B();
    double score_before = audit_score(*b);
    json issues_before = audit_issues(*b);
    if (!b->generated) generate_building(s, *b);
    proportion_repair_op(s, op);
    circulation_repair_op(s, op);
    opening_repair_op(s, op);
    facade_rhythm_repair_op(s, op);
    modular_kit_apply_op(s, op);
    return ok({{"building", b->name}, {"score_before", score_before},
               {"score_after", audit_score(*b)},
               {"issues_before", issues_before},
               {"issues_after", audit_issues(*b)}},
              "repair pass on " + b->name);
}

}  // namespace kiln
