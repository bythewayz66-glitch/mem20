#include "declared.hpp"
#include "scene.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <map>
#include <set>

namespace kiln {
namespace {

using nlohmann::json;

DeclaredResult fail(const std::string& msg) {
    DeclaredResult r;
    r.ok = false;
    r.message = msg;
    r.data = json::object();
    return r;
}
DeclaredResult ok(const std::string& msg, json data) {
    DeclaredResult r;
    r.ok = true;
    r.message = msg;
    r.data = std::move(data);
    return r;
}

bool is_num(const json& j) { return j.is_number(); }
double num(const json& j, double dflt) {
    return j.is_number() ? j.get<double>() : dflt;
}
std::string str(const json& j, const std::string& dflt = "") {
    return j.is_string() ? j.get<std::string>() : dflt;
}
bool vec3_json(const json& j, double out[3]) {
    if (!j.is_array() || j.size() != 3) return false;
    for (int i = 0; i < 3; ++i) {
        if (!j[i].is_number()) return false;
        out[i] = j[i].get<double>();
    }
    return true;
}
json arr3(double a, double b, double c) { return json::array({a, b, c}); }
int axis_index(const std::string& a) {
    if (a == "x") return 0;
    if (a == "y") return 1;
    if (a == "z") return 2;
    return -1;
}
const char* axis_name(int i) { return i == 0 ? "x" : (i == 1 ? "y" : "z"); }

DeclaredIntent* find_intent(Scene& s, const std::string& name) {
    for (auto& d : s.declared_intents)
        if (d.name == name) return &d;
    return nullptr;
}
/// Resolve the intent an op names: explicit `intent`/`name`, else the
/// only declared intent, else a named refusal.
DeclaredIntent* resolve(Scene& s, const json& op, std::string& err) {
    std::string name = str(op.value("intent", json()), "");
    if (name.empty()) name = str(op.value("name", json()), "");
    if (name.empty()) {
        if (s.declared_intents.size() == 1) return &s.declared_intents[0];
        err = s.declared_intents.empty()
                  ? "no intent declared (intent_declare first)"
                  : "multiple intents declared; name one with `intent`";
        return nullptr;
    }
    DeclaredIntent* d = find_intent(s, name);
    if (!d) err = "no declared intent named '" + name + "'";
    return d;
}
// ---------- validation ----------

bool valid_shape(const std::string& s) {
    static const std::set<std::string> k = {"cube", "plane", "sphere",
                                            "cylinder", "cone", "torus"};
    return k.count(s) > 0;
}

/// Validate one section set. Returns "" or a named refusal. Unknown
/// keys inside entries are refused: a typo'd constraint that silently
/// does nothing is exactly what declared intent exists to prevent.
std::string validate_sections(const json& parts, const json& proportions,
                              const json& materials, const json& style,
                              const json& quality) {
    if (!parts.is_array()) return "parts must be an array";
    std::set<std::string> part_names;
    for (const auto& p : parts) {
        if (!p.is_object()) return "each part must be an object";
        std::string n = str(p.value("name", json()), "");
        if (n.empty()) return "each part needs a non-empty name";
        if (!part_names.insert(n).second)
            return "duplicate part name '" + n + "'";
        for (auto it = p.begin(); it != p.end(); ++it) {
            static const std::set<std::string> k = {
                "name", "shape", "size", "material", "required",
                "translation", "tolerance"};
            if (!k.count(it.key()))
                return "part '" + n + "': unknown key '" + it.key() + "'";
        }
        if (p.contains("shape") && !valid_shape(str(p["shape"], "")))
            return "part '" + n + "': shape must be cube|plane|sphere|"
                   "cylinder|cone|torus";
        double v[3];
        if (p.contains("size") &&
            (!vec3_json(p["size"], v) || v[0] <= 0 || v[1] <= 0 || v[2] <= 0))
            return "part '" + n + "': size must be [x,y,z] all > 0";
        if (p.contains("translation") && !vec3_json(p["translation"], v))
            return "part '" + n + "': translation must be [x,y,z]";
        if (p.contains("tolerance") &&
            (!is_num(p["tolerance"]) || num(p["tolerance"], 0) <= 0 ||
             num(p["tolerance"], 0) > 1))
            return "part '" + n + "': tolerance must be in (0,1]";
    }
    if (!proportions.is_array()) return "proportions must be an array";
    std::set<std::string> prop_names;
    for (const auto& p : proportions) {
        if (!p.is_object()) return "each proportion must be an object";
        std::string n = str(p.value("name", json()), "");
        if (n.empty()) return "each proportion needs a non-empty name";
        if (!prop_names.insert(n).second)
            return "duplicate proportion name '" + n + "'";
        for (auto it = p.begin(); it != p.end(); ++it) {
            static const std::set<std::string> k = {
                "name", "part", "axis", "reference", "reference_axis",
                "ratio", "tolerance"};
            if (!k.count(it.key()))
                return "proportion '" + n + "': unknown key '" + it.key() +
                       "'";
        }
        if (str(p.value("part", json()), "").empty())
            return "proportion '" + n + "': needs part";
        if (axis_index(str(p.value("axis", json("y")), "y")) < 0)
            return "proportion '" + n + "': axis must be x|y|z";
        if (p.contains("reference_axis") &&
            axis_index(str(p["reference_axis"], "")) < 0)
            return "proportion '" + n + "': reference_axis must be x|y|z";
        if (!is_num(p.value("ratio", json())) ||
            num(p.value("ratio", json()), 0) <= 0)
            return "proportion '" + n + "': ratio must be a number > 0";
        if (p.contains("tolerance") &&
            (!is_num(p["tolerance"]) || num(p["tolerance"], 0) <= 0 ||
             num(p["tolerance"], 0) > 1))
            return "proportion '" + n + "': tolerance must be in (0,1]";
    }
    if (!materials.is_array()) return "materials must be an array";
    for (const auto& m : materials) {
        if (!m.is_object()) return "each material target must be an object";
        std::string part = str(m.value("part", json()), "");
        if (part.empty()) return "each material target needs part";
        for (auto it = m.begin(); it != m.end(); ++it) {
            static const std::set<std::string> k = {
                "part", "material", "albedo", "roughness", "metallic",
                "transmission", "opacity", "tolerance"};
            if (!k.count(it.key()))
                return "material target for '" + part + "': unknown key '" +
                       it.key() + "'";
        }
        double v[3];
        if (m.contains("albedo")) {
            if (!vec3_json(m["albedo"], v))
                return "material target for '" + part +
                       "': albedo must be [r,g,b]";
            for (double c : v)
                if (c < 0 || c > 1)
                    return "material target for '" + part +
                           "': albedo channels must be 0..1";
        }
        for (const char* f : {"roughness", "metallic", "transmission",
                              "opacity"}) {
            if (m.contains(f) &&
                (!is_num(m[f]) || num(m[f], -1) < 0 || num(m[f], 2) > 1))
                return "material target for '" + part + "': " + f +
                       " must be 0..1";
        }
    }
    if (!style.is_object()) return "style must be an object";
    for (auto it = style.begin(); it != style.end(); ++it) {
        static const std::set<std::string> k = {
            "palette", "roughness", "metallic", "transmission",
            "detail_density", "fingerprint", "tolerance"};
        if (!k.count(it.key())) return "style: unknown key '" + it.key() + "'";
    }
    if (style.contains("palette")) {
        if (!style["palette"].is_array() || style["palette"].empty())
            return "style.palette must be a non-empty array of [r,g,b]";
        for (const auto& c : style["palette"]) {
            double v[3];
            if (!vec3_json(c, v)) return "style.palette entries must be [r,g,b]";
            for (double x : v)
                if (x < 0 || x > 1)
                    return "style.palette channels must be 0..1";
        }
    }
    for (const char* f : {"roughness", "metallic", "transmission"}) {
        if (style.contains(f) &&
            (!is_num(style[f]) || num(style[f], -1) < 0 || num(style[f], 2) > 1))
            return std::string("style.") + f + " must be 0..1";
    }
    if (!quality.is_object()) return "quality must be an object";
    for (auto it = quality.begin(); it != quality.end(); ++it) {
        static const std::set<std::string> k = {
            "max_triangles", "min_triangles", "min_parts", "max_parts",
            "min_detail_fields", "max_materials"};
        if (!k.count(it.key()))
            return "quality: unknown key '" + it.key() + "'";
        if (!is_num(it.value()) || num(it.value(), -1) < 0)
            return "quality." + it.key() + " must be a number >= 0";
    }
    return "";
}

json intent_summary(const DeclaredIntent& d) {
    return {{"name", d.name},
            {"subject", d.subject},
            {"version", d.version},
            {"parts", d.parts.size()},
            {"proportions", d.proportions.size()},
            {"material_targets", d.materials.size()},
            {"has_style", !d.style.empty()},
            {"has_quality", !d.quality.empty()},
            {"has_plan", !d.plan.empty()}};
}

json intent_full(const DeclaredIntent& d) {
    json j = intent_summary(d);
    j["parts_detail"] = d.parts;
    j["proportions_detail"] = d.proportions;
    j["materials_detail"] = d.materials;
    j["style"] = d.style;
    j["quality"] = d.quality;
    return j;
}

// ---------- live measurement ----------

struct PartMeasure {
    bool exists = false;
    bool is_mesh = false;
    int node = -1;
    double dims[3] = {0, 0, 0};
    double center[3] = {0, 0, 0};
    double area = 0;
    long triangles = 0;
    int material = -1;
};

PartMeasure measure_part(const Scene& s, const std::string& name) {
    PartMeasure out;
    int ni = s.find_node(name);
    if (ni < 0) return out;
    out.exists = true;
    out.node = ni;
    const Node& n = s.nodes[static_cast<size_t>(ni)];
    out.material = n.material;
    if (n.type != NodeType::Mesh || n.mesh < 0 ||
        n.mesh >= static_cast<int>(s.meshes.size()))
        return out;
    out.is_mesh = true;
    const Mesh& m = s.meshes[static_cast<size_t>(n.mesh)];
    Mat4 world = s.world_matrix(ni);
    bool first = true;
    double mn[3] = {0, 0, 0}, mx[3] = {0, 0, 0};
    std::vector<Vec3> wp;
    wp.reserve(m.positions.size());
    for (const Vec3& q : m.positions) {
        Vec3 p = transform_point(world, q);
        wp.push_back(p);
        double c[3] = {p.x, p.y, p.z};
        for (int i = 0; i < 3; ++i) {
            if (first) mn[i] = mx[i] = c[i];
            mn[i] = std::min(mn[i], c[i]);
            mx[i] = std::max(mx[i], c[i]);
        }
        first = false;
    }
    for (int i = 0; i < 3; ++i) {
        out.dims[i] = mx[i] - mn[i];
        out.center[i] = (mx[i] + mn[i]) / 2;
    }
    for (const Face& f : m.faces) {
        if (f.v.size() < 3) continue;
        for (size_t t = 1; t + 1 < f.v.size(); ++t) {
            uint32_t a = f.v[0], b = f.v[t], c = f.v[t + 1];
            if (a >= wp.size() || b >= wp.size() || c >= wp.size()) continue;
            out.area += 0.5 * length(cross(wp[b] - wp[a], wp[c] - wp[a]));
            ++out.triangles;
        }
    }
    return out;
}

std::vector<std::string> mesh_part_names(const Scene& s) {
    std::vector<std::string> out;
    for (const Node& n : s.nodes)
        if (n.type == NodeType::Mesh && n.mesh >= 0) out.push_back(n.name);
    return out;
}

const Material* part_material(const Scene& s, const PartMeasure& pm) {
    if (pm.material < 0 ||
        pm.material >= static_cast<int>(s.materials.size()))
        return nullptr;
    return &s.materials[static_cast<size_t>(pm.material)];
}

double color_dist(const double a[3], Vec3 b) {
    double dr = a[0] - b.x, dg = a[1] - b.y, db = a[2] - b.z;
    return std::sqrt(dr * dr + dg * dg + db * db);
}

// ---------- constraint evaluation ----------

struct Eval {
    json constraints = json::array();
    int passed = 0;
    int total = 0;
    double score = 1.0;
};

void add_constraint(Eval& e, const std::string& kind,
                    const std::string& name, bool pass, json measured,
                    json target, double deviation,
                    const std::string& detail) {
    e.constraints.push_back({{"kind", kind},
                             {"name", name},
                             {"pass", pass},
                             {"measured", std::move(measured)},
                             {"target", std::move(target)},
                             {"deviation", deviation},
                             {"detail", detail}});
    ++e.total;
    if (pass) ++e.passed;
}

Eval evaluate(const Scene& s, const DeclaredIntent& d) {
    Eval e;
    // Parts: existence + declared size.
    for (const auto& p : d.parts) {
        std::string name = str(p["name"], "");
        bool required = p.value("required", true);
        PartMeasure pm = measure_part(s, name);
        if (!pm.exists || !pm.is_mesh) {
            if (required)
                add_constraint(e, "part", name, false, nullptr,
                               str(p.value("shape", json()), "present"), 1.0,
                               pm.exists ? "node exists but is not a mesh"
                                         : "declared part is missing");
            continue;
        }
        add_constraint(e, "part", name, true,
                       arr3(pm.dims[0], pm.dims[1], pm.dims[2]), "present",
                       0.0, "part present");
        double want[3];
        if (p.contains("size") && vec3_json(p["size"], want)) {
            double tol = num(p.value("tolerance", json()), 0.10);
            double worst = 0;
            for (int i = 0; i < 3; ++i)
                worst = std::max(worst,
                                 std::fabs(pm.dims[i] - want[i]) / want[i]);
            add_constraint(e, "part_size", name, worst <= tol,
                           arr3(pm.dims[0], pm.dims[1], pm.dims[2]),
                           arr3(want[0], want[1], want[2]), worst,
                           "worst axis relative size deviation");
        }
    }
    // Proportions: part axis / reference axis vs declared ratio.
    for (const auto& p : d.proportions) {
        std::string name = str(p["name"], "");
        std::string part = str(p["part"], "");
        int ax = axis_index(str(p.value("axis", json("y")), "y"));
        std::string ref = str(p.value("reference", json()), "");
        int rax = axis_index(str(p.value("reference_axis", json()), ""));
        if (rax < 0) rax = ax;
        double ratio = num(p["ratio"], 0);
        double tol = num(p.value("tolerance", json()), 0.05);
        PartMeasure pm = measure_part(s, part);
        double ref_dim = 0;
        std::string ref_label = ref;
        if (!ref.empty()) {
            PartMeasure rm = measure_part(s, ref);
            if (rm.exists && rm.is_mesh) ref_dim = rm.dims[rax];
        } else {
            // No reference part: ratio is against the whole-model extent
            // on the reference axis.
            ref_label = "<model>";
            bool first = true;
            double mn = 0, mx = 0;
            for (const std::string& n : mesh_part_names(s)) {
                PartMeasure q = measure_part(s, n);
                double lo = q.center[rax] - q.dims[rax] / 2;
                double hi = q.center[rax] + q.dims[rax] / 2;
                if (first) { mn = lo; mx = hi; first = false; }
                mn = std::min(mn, lo);
                mx = std::max(mx, hi);
            }
            ref_dim = mx - mn;
        }
        if (!pm.exists || !pm.is_mesh || ref_dim <= 0) {
            add_constraint(e, "proportion", name, false, nullptr, ratio, 1.0,
                           !pm.exists ? "part '" + part + "' missing"
                                      : "reference '" + ref_label +
                                            "' missing or zero extent");
            continue;
        }
        double measured = pm.dims[ax] / ref_dim;
        double dev = std::fabs(measured - ratio) / ratio;
        add_constraint(e, "proportion", name, dev <= tol, measured, ratio,
                       dev,
                       part + "." + axis_name(ax) + " / " + ref_label + "." +
                           axis_name(rax));
    }
    // Material targets.
    for (const auto& m : d.materials) {
        std::string part = str(m["part"], "");
        double tol = num(m.value("tolerance", json()), 0.08);
        PartMeasure pm = measure_part(s, part);
        const Material* mat = part_material(s, pm);
        if (!pm.exists || !mat) {
            add_constraint(e, "material", part, false, nullptr, "material",
                           1.0,
                           pm.exists ? "part has no material"
                                     : "part missing");
            continue;
        }
        if (m.contains("material")) {
            std::string want = str(m["material"], "");
            add_constraint(e, "material_name", part, mat->name == want,
                           mat->name, want, mat->name == want ? 0.0 : 1.0,
                           "material name");
        }
        double want[3];
        if (m.contains("albedo") && vec3_json(m["albedo"], want)) {
            double dist = color_dist(want, mat->albedo);
            add_constraint(e, "material_albedo", part, dist <= tol,
                           arr3(mat->albedo.x, mat->albedo.y, mat->albedo.z),
                           arr3(want[0], want[1], want[2]), dist,
                           "albedo colour distance");
        }
        struct Field { const char* key; double value; };
        const Field fields[] = {{"roughness", mat->roughness},
                                {"metallic", mat->metallic},
                                {"transmission", mat->transmission},
                                {"opacity", mat->opacity}};
        for (const Field& f : fields) {
            if (!m.contains(f.key)) continue;
            double target = num(m[f.key], 0);
            double dev = std::fabs(f.value - target);
            add_constraint(e, std::string("material_") + f.key, part,
                           dev <= std::max(tol, 0.10), f.value, target, dev,
                           std::string(f.key) + " deviation");
        }
    }
    // Style: palette proximity + finish means over mesh parts.
    if (!d.style.empty()) {
        auto names = mesh_part_names(s);
        if (names.empty()) {
            add_constraint(e, "style", d.name, false, nullptr, "styled model",
                           1.0, "scene has no mesh parts to style");
        } else {
            double tol = num(d.style.value("tolerance", json()), 0.15);
            if (d.style.contains("palette")) {
                double sum = 0;
                int counted = 0;
                for (const std::string& n : names) {
                    const Material* mat =
                        part_material(s, measure_part(s, n));
                    if (!mat) continue;
                    double best = 1e9;
                    for (const auto& c : d.style["palette"]) {
                        double v[3];
                        if (vec3_json(c, v))
                            best = std::min(best, color_dist(v, mat->albedo));
                    }
                    sum += best;
                    ++counted;
                }
                double mean = counted ? sum / counted : 1.0;
                add_constraint(e, "style_palette", d.name, mean <= tol, mean,
                               tol, mean,
                               "mean nearest-palette colour distance");
            }
            struct Field { const char* key; int which; };
            const Field fields[] = {{"roughness", 0},
                                    {"metallic", 1},
                                    {"transmission", 2}};
            for (const Field& f : fields) {
                if (!d.style.contains(f.key)) continue;
                double sum = 0;
                int counted = 0;
                for (const std::string& n : names) {
                    const Material* mat =
                        part_material(s, measure_part(s, n));
                    if (!mat) continue;
                    sum += f.which == 0   ? mat->roughness
                           : f.which == 1 ? mat->metallic
                                          : mat->transmission;
                    ++counted;
                }
                double mean = counted ? sum / counted : 0;
                double target = num(d.style[f.key], 0);
                double dev = std::fabs(mean - target);
                add_constraint(e, std::string("style_") + f.key, d.name,
                               dev <= std::max(tol, 0.10), mean, target, dev,
                               std::string("mean ") + f.key + " deviation");
            }
        }
    }
    // Quality targets.
    if (!d.quality.empty()) {
        auto names = mesh_part_names(s);
        long tris = 0;
        std::set<int> mats;
        for (const std::string& n : names) {
            PartMeasure pm = measure_part(s, n);
            tris += pm.triangles;
            if (pm.material >= 0) mats.insert(pm.material);
        }
        auto qcheck = [&](const char* key, double measured, bool is_max) {
            if (!d.quality.contains(key)) return;
            double target = num(d.quality[key], 0);
            bool pass = is_max ? measured <= target : measured >= target;
            double dev = target > 0
                             ? std::fabs(measured - target) / target
                             : (pass ? 0.0 : 1.0);
            add_constraint(e, "quality", key, pass, measured, target, dev,
                           is_max ? "must be <=" : "must be >=");
        };
        qcheck("max_triangles", static_cast<double>(tris), true);
        qcheck("min_triangles", static_cast<double>(tris), false);
        qcheck("min_parts", static_cast<double>(names.size()), false);
        qcheck("max_parts", static_cast<double>(names.size()), true);
        qcheck("min_detail_fields",
               static_cast<double>(s.detail_fields.size()), false);
        qcheck("max_materials", static_cast<double>(mats.size()), true);
    }
    e.score = e.total ? static_cast<double>(e.passed) / e.total : 1.0;
    return e;
}

json eval_json(const DeclaredIntent& d, const Eval& e) {
    return {{"intent", d.name},
            {"version", d.version},
            {"score", e.score},
            {"passed", e.passed},
            {"total", e.total},
            {"pass", e.passed == e.total},
            {"constraints", e.constraints}};
}

// ---------- style fingerprint ----------

/// Named style vector measured from the live scene (optionally a part
/// subset). Components are documented in RPC.md; compare uses plain
/// Euclidean distance over them.
json fingerprint(const Scene& s, const std::vector<std::string>& subset,
                 std::string& err) {
    auto names = subset.empty() ? mesh_part_names(s) : subset;
    if (names.empty()) {
        err = "style fingerprint needs at least one mesh part";
        return json();
    }
    double pal[3] = {0, 0, 0};
    double rough = 0, metal = 0, trans = 0, opac = 0;
    int counted = 0;
    double mn[3] = {0, 0, 0}, mx[3] = {0, 0, 0};
    bool first = true;
    long tris = 0;
    double area = 0;
    std::vector<std::array<double, 3>> colors;
    for (const std::string& n : names) {
        PartMeasure pm = measure_part(s, n);
        if (!pm.exists || !pm.is_mesh) {
            err = "part '" + n + "' missing or not a mesh";
            return json();
        }
        tris += pm.triangles;
        area += pm.area;
        for (int i = 0; i < 3; ++i) {
            double lo = pm.center[i] - pm.dims[i] / 2;
            double hi = pm.center[i] + pm.dims[i] / 2;
            if (first) { mn[i] = lo; mx[i] = hi; }
            mn[i] = std::min(mn[i], lo);
            mx[i] = std::max(mx[i], hi);
        }
        first = false;
        const Material* mat = part_material(s, pm);
        if (mat) {
            pal[0] += mat->albedo.x;
            pal[1] += mat->albedo.y;
            pal[2] += mat->albedo.z;
            colors.push_back({mat->albedo.x, mat->albedo.y, mat->albedo.z});
            rough += mat->roughness;
            metal += mat->metallic;
            trans += mat->transmission;
            opac += mat->opacity;
            ++counted;
        }
    }
    if (!counted) {
        err = "no part carries a material to fingerprint";
        return json();
    }
    for (double& c : pal) c /= counted;
    double spread = 0;
    for (const auto& c : colors) {
        double d0 = c[0] - pal[0], d1 = c[1] - pal[1], d2 = c[2] - pal[2];
        spread += std::sqrt(d0 * d0 + d1 * d1 + d2 * d2);
    }
    spread /= counted;
    double ext[3] = {mx[0] - mn[0], mx[1] - mn[1], mx[2] - mn[2]};
    double base = std::max(ext[0], 1e-9);
    json comp = {{"palette_r", pal[0]},
                 {"palette_g", pal[1]},
                 {"palette_b", pal[2]},
                 {"palette_spread", spread},
                 {"roughness", rough / counted},
                 {"metallic", metal / counted},
                 {"transmission", trans / counted},
                 {"opacity", opac / counted},
                 {"aspect_yx", std::min(ext[1] / base, 4.0) / 4.0},
                 {"aspect_zx", std::min(ext[2] / base, 4.0) / 4.0},
                 {"part_count", std::min<double>(names.size(), 20) / 20.0},
                 {"tri_density",
                  area > 0 ? std::min(std::log10(1.0 + tris / area) / 3.0,
                                      1.0)
                           : 0.0},
                 {"detail_fields",
                  std::min<double>(s.detail_fields.size(), 8) / 8.0}};
    return {{"components", comp},
            {"parts", names.size()},
            {"triangles", tris},
            {"palette_centroid", arr3(pal[0], pal[1], pal[2])},
            {"extents", arr3(ext[0], ext[1], ext[2])}};
}

json compare_fingerprints(const json& a, const json& b) {
    json diffs = json::object();
    double sum = 0;
    int n = 0;
    for (auto it = a["components"].begin(); it != a["components"].end();
         ++it) {
        if (!b["components"].contains(it.key())) continue;
        double d = it.value().get<double>() -
                   b["components"][it.key()].get<double>();
        diffs[it.key()] = d;
        sum += d * d;
        ++n;
    }
    double dist = std::sqrt(sum);
    return {{"distance", dist},
            {"similarity", 1.0 / (1.0 + dist)},
            {"components_compared", n},
            {"component_diffs", diffs}};
}

// ---------- gaps / completeness ----------

json gaps_of(const DeclaredIntent& d) {
    json gaps = json::array();
    std::set<std::string> declared;
    for (const auto& p : d.parts) declared.insert(str(p["name"], ""));
    std::set<std::string> mat_parts;
    for (const auto& m : d.materials) mat_parts.insert(str(m["part"], ""));
    for (const auto& p : d.parts) {
        std::string n = str(p["name"], "");
        if (!p.contains("shape"))
            gaps.push_back({{"kind", "part_no_shape"},
                            {"name", n},
                            {"detail", "no shape declared; plan cannot "
                                       "create this part"}});
        if (!p.contains("size"))
            gaps.push_back({{"kind", "part_no_size"},
                            {"name", n},
                            {"detail", "no size declared; proportion and "
                                       "size checks are weaker"}});
        if (!mat_parts.count(n) && !p.contains("material"))
            gaps.push_back({{"kind", "part_no_material"},
                            {"name", n},
                            {"detail", "no material target for this part"}});
    }
    for (const auto& p : d.proportions) {
        std::string ref = str(p.value("reference", json()), "");
        if (!ref.empty() && !declared.count(ref))
            gaps.push_back({{"kind", "proportion_undeclared_reference"},
                            {"name", str(p["name"], "")},
                            {"detail", "reference part '" + ref +
                                           "' is not a declared part"}});
        if (!declared.count(str(p["part"], "")))
            gaps.push_back({{"kind", "proportion_undeclared_part"},
                            {"name", str(p["name"], "")},
                            {"detail", "part '" + str(p["part"], "") +
                                           "' is not a declared part"}});
    }
    for (const auto& m : d.materials) {
        if (!declared.count(str(m["part"], "")))
            gaps.push_back({{"kind", "material_undeclared_part"},
                            {"name", str(m["part"], "")},
                            {"detail", "material target names an "
                                       "undeclared part"}});
        if (!m.contains("albedo") && !m.contains("material") &&
            !m.contains("roughness") && !m.contains("metallic") &&
            !m.contains("transmission") && !m.contains("opacity"))
            gaps.push_back({{"kind", "material_empty_target"},
                            {"name", str(m["part"], "")},
                            {"detail", "material target constrains nothing"}});
    }
    if (d.style.empty())
        gaps.push_back({{"kind", "no_style"},
                        {"name", d.name},
                        {"detail", "no style constraints declared"}});
    if (d.quality.empty())
        gaps.push_back({{"kind", "no_quality"},
                        {"name", d.name},
                        {"detail", "no quality targets declared"}});
    if (d.parts.empty())
        gaps.push_back({{"kind", "no_parts"},
                        {"name", d.name},
                        {"detail", "no parts declared; intent is "
                                   "unbuildable as stated"}});
    return gaps;
}

void bump(DeclaredIntent& d, const std::vector<std::string>& changed) {
    ++d.version;
    json c = json::array();
    for (const auto& x : changed) c.push_back(x);
    d.history.push_back({{"version", d.version}, {"changed", c}});
    d.plan = json::object();  // a changed declaration invalidates the plan
}

}  // namespace

// ---------- serialization ----------

nlohmann::json declared_intents_to_json(
    const std::vector<DeclaredIntent>& intents) {
    json out = json::array();
    for (const auto& d : intents) {
        out.push_back({{"name", d.name},
                       {"subject", d.subject},
                       {"version", d.version},
                       {"parts", d.parts},
                       {"proportions", d.proportions},
                       {"materials", d.materials},
                       {"style", d.style},
                       {"quality", d.quality},
                       {"plan", d.plan},
                       {"history", d.history}});
    }
    return out;
}

void declared_intents_from_json(const nlohmann::json& j,
                                std::vector<DeclaredIntent>& intents) {
    intents.clear();
    if (!j.is_array()) return;
    for (const auto& e : j) {
        if (!e.is_object()) continue;
        DeclaredIntent d;
        d.name = str(e.value("name", json()), "");
        if (d.name.empty() || std::any_of(intents.begin(), intents.end(), [&](const DeclaredIntent& x){ return x.name == d.name; })) continue;
        d.subject = str(e.value("subject", json()), "");
        d.version = static_cast<int>(num(e.value("version", json()), 1));
        if (d.version < 1) continue;
        d.parts = e.value("parts", json::array());
        d.proportions = e.value("proportions", json::array());
        d.materials = e.value("materials", json::array());
        d.style = e.value("style", json::object());
        d.quality = e.value("quality", json::object());
        if (!validate_sections(d.parts, d.proportions, d.materials, d.style,
                               d.quality)
                 .empty())
            continue;  // invalid entry dropped, never repaired
        d.plan = e.value("plan", json::object());
        if (!d.plan.is_object()) d.plan = json::object();
        d.history = e.value("history", json::array());
        if (!d.history.is_array()) d.history = json::array();
        intents.push_back(std::move(d));
    }
}



// ---------- ops: declare / inspect / amend ----------

DeclaredResult intent_declare_op(Scene& s, const nlohmann::json& op) {
    std::string name = str(op.value("name", json()), "");
    if (name.empty()) return fail("intent_declare: needs name");
    bool replace = op.value("replace", false);
    if (find_intent(s, name) && !replace)
        return fail("intent_declare: intent '" + name +
                    "' already declared (replace:true to overwrite)");
    DeclaredIntent d;
    d.name = name;
    d.subject = str(op.value("subject", json()), "");
    d.parts = op.value("parts", json::array());
    d.proportions = op.value("proportions", json::array());
    d.materials = op.value("materials", json::array());
    d.style = op.value("style", json::object());
    d.quality = op.value("quality", json::object());
    std::string err = validate_sections(d.parts, d.proportions, d.materials,
                                        d.style, d.quality);
    if (!err.empty()) return fail("intent_declare: " + err);
    d.history.push_back({{"version", 1}, {"changed", {"declared"}}});
    if (DeclaredIntent* old = find_intent(s, name)) {
        d.version = old->version + 1;
        d.history = old->history;
        d.history.push_back({{"version", d.version},
                             {"changed", {"redeclared"}}});
        *old = d;
    } else {
        s.declared_intents.push_back(d);
    }
    const DeclaredIntent& stored = *find_intent(s, name);
    json data = intent_summary(stored);
    data["gaps"] = gaps_of(stored);
    return ok("declared intent " + name, data);
}

DeclaredResult intent_inspect_op(Scene& s, const nlohmann::json& op) {
    std::string err;
    const DeclaredIntent* d = resolve(s, op, err);
    if (!d) return fail("intent_inspect: " + err);
    return ok("intent " + d->name, intent_full(*d));
}

DeclaredResult intent_list_op(Scene& s, const nlohmann::json& op) {
    (void)op;
    json list = json::array();
    for (const auto& d : s.declared_intents) list.push_back(intent_summary(d));
    return ok("declared intents",
              {{"count", list.size()}, {"intents", list}});
}

DeclaredResult intent_remove_op(Scene& s, const nlohmann::json& op) {
    std::string err;
    DeclaredIntent* d = resolve(s, op, err);
    if (!d) return fail("intent_remove: " + err);
    std::string name = d->name;
    s.declared_intents.erase(
        std::remove_if(s.declared_intents.begin(), s.declared_intents.end(),
                       [&](const DeclaredIntent& x) { return x.name == name; }),
        s.declared_intents.end());
    return ok("removed intent " + name, {{"removed", name}});
}

DeclaredResult intent_history_op(Scene& s, const nlohmann::json& op) {
    std::string err;
    const DeclaredIntent* d = resolve(s, op, err);
    if (!d) return fail("intent_history: " + err);
    return ok("intent history",
              {{"intent", d->name},
               {"version", d->version},
               {"history", d->history}});
}

DeclaredResult intent_validate_op(Scene& s, const nlohmann::json& op) {
    std::string err;
    const DeclaredIntent* d = resolve(s, op, err);
    if (!d) return fail("intent_validate: " + err);
    json gaps = gaps_of(*d);
    // Completeness: declared sections present, weighted by buildability.
    double score = 0;
    if (!d->parts.empty()) score += 0.4;
    if (!d->proportions.empty()) score += 0.2;
    if (!d->materials.empty()) score += 0.2;
    if (!d->style.empty()) score += 0.1;
    if (!d->quality.empty()) score += 0.1;
    bool buildable = !d->parts.empty();
    for (const auto& p : d->parts)
        if (!p.contains("shape")) buildable = false;
    return ok("intent validation",
              {{"intent", d->name},
               {"version", d->version},
               {"buildable", buildable},
               {"completeness", score},
               {"gap_count", gaps.size()},
               {"gaps", gaps}});
}

DeclaredResult intent_amend_op(Scene& s, const nlohmann::json& op) {
    std::string err;
    DeclaredIntent* d = resolve(s, op, err);
    if (!d) return fail("intent_amend: " + err);
    json parts = op.contains("parts") ? op["parts"] : d->parts;
    json proportions =
        op.contains("proportions") ? op["proportions"] : d->proportions;
    json materials = op.contains("materials") ? op["materials"] : d->materials;
    json style = op.contains("style") ? op["style"] : d->style;
    json quality = op.contains("quality") ? op["quality"] : d->quality;
    std::string verr =
        validate_sections(parts, proportions, materials, style, quality);
    if (!verr.empty()) return fail("intent_amend: " + verr);
    std::vector<std::string> changed;
    if (op.contains("parts")) { d->parts = parts; changed.push_back("parts"); }
    if (op.contains("proportions")) {
        d->proportions = proportions;
        changed.push_back("proportions");
    }
    if (op.contains("materials")) {
        d->materials = materials;
        changed.push_back("materials");
    }
    if (op.contains("style")) { d->style = style; changed.push_back("style"); }
    if (op.contains("quality")) {
        d->quality = quality;
        changed.push_back("quality");
    }
    if (op.contains("subject")) {
        d->subject = str(op["subject"], d->subject);
        changed.push_back("subject");
    }
    if (changed.empty())
        return fail("intent_amend: nothing to amend (pass parts, "
                    "proportions, materials, style, quality, or subject)");
    bump(*d, changed);
    json data = intent_summary(*d);
    data["changed"] = changed;
    data["gaps"] = gaps_of(*d);
    return ok("amended intent " + d->name, data);
}

// ---------- ops: plan ----------

DeclaredResult plan_build_op(Scene& s, const nlohmann::json& op) {
    std::string err;
    DeclaredIntent* d = resolve(s, op, err);
    if (!d) return fail("plan_build: " + err);
    if (d->parts.empty())
        return fail("plan_build: intent '" + d->name +
                    "' declares no parts; nothing to plan");
    json steps = json::array();
    json gaps = gaps_of(*d);
    int seq = 0;
    auto step_id = [&]() { return "s" + std::to_string(++seq); };
    std::map<std::string, std::string> part_step;
    std::map<std::string, json> mat_by_part;
    for (const auto& m : d->materials) mat_by_part[str(m["part"], "")] = m;
    for (const auto& p : d->parts) {
        std::string name = str(p["name"], "");
        PartMeasure pm = measure_part(s, name);
        if (pm.exists && pm.is_mesh) {
            std::string id = step_id();
            part_step[name] = id;
            steps.push_back(
                {{"id", id},
                 {"action", "verify_part"},
                 {"covers", {"part:" + name}},
                 {"op", {{"op", "intent_part_report"},
                         {"intent", d->name}}},
                 {"expect", {{"part", name},
                             {"present", true},
                             {"dims", arr3(pm.dims[0], pm.dims[1],
                                           pm.dims[2])}}},
                 {"depends_on", json::array()}});
            continue;
        }
        if (!p.contains("shape")) continue;  // named in gaps
        std::string id = step_id();
        part_step[name] = id;
        json create = {{"op", "create"},
                       {"primitive", str(p["shape"], "cube")},
                       {"name", name}};
        double v[3];
        json expect = {{"part", name}, {"present", true}};
        if (p.contains("size") && vec3_json(p["size"], v)) {
            create["size"] = arr3(v[0], v[1], v[2]);
            expect["dims"] = arr3(v[0], v[1], v[2]);
        }
        if (p.contains("translation") && vec3_json(p["translation"], v))
            create["translation"] = arr3(v[0], v[1], v[2]);
        auto mit = mat_by_part.find(name);
        if (mit != mat_by_part.end() && mit->second.contains("albedo") &&
            vec3_json(mit->second["albedo"], v))
            create["albedo"] = arr3(v[0], v[1], v[2]);
        steps.push_back({{"id", id},
                         {"action", "create_part"},
                         {"covers", {"part:" + name}},
                         {"op", create},
                         {"expect", expect},
                         {"depends_on", json::array()}});
    }
    for (const auto& m : d->materials) {
        std::string part = str(m["part"], "");
        json set = {{"op", "set_material"}, {"target", part}};
        json expect = {{"part", part}};
        double v[3];
        bool any = false;
        if (m.contains("albedo") && vec3_json(m["albedo"], v)) {
            set["albedo"] = arr3(v[0], v[1], v[2]);
            expect["albedo"] = arr3(v[0], v[1], v[2]);
            any = true;
        }
        for (const char* f : {"roughness", "metallic", "transmission",
                              "opacity"}) {
            if (m.contains(f)) {
                set[f] = num(m[f], 0);
                expect[f] = num(m[f], 0);
                any = true;
            }
        }
        if (!any) continue;  // empty target named in gaps
        json deps = json::array();
        if (part_step.count(part)) deps.push_back(part_step[part]);
        steps.push_back({{"id", step_id()},
                         {"action", "set_material"},
                         {"covers", {"material:" + part}},
                         {"op", set},
                         {"expect", expect},
                         {"depends_on", deps}});
    }
    for (const auto& p : d->proportions) {
        std::string part = str(p["part"], "");
        std::string ref = str(p.value("reference", json()), "");
        json deps = json::array();
        if (part_step.count(part)) deps.push_back(part_step[part]);
        if (!ref.empty() && part_step.count(ref))
            deps.push_back(part_step[ref]);
        steps.push_back(
            {{"id", step_id()},
             {"action", "proportion_correct"},
             {"covers", {"proportion:" + str(p["name"], "")}},
             {"op", {{"op", "proportion_correct"},
                     {"intent", d->name},
                     {"proportion", str(p["name"], "")}}},
             {"expect", {{"proportion", str(p["name"], "")},
                         {"ratio", num(p["ratio"], 0)},
                         {"tolerance",
                          num(p.value("tolerance", json()), 0.05)}}},
             {"depends_on", deps}});
    }
    if (!d->style.empty()) {
        json deps = json::array();
        for (const auto& kv : part_step) deps.push_back(kv.second);
        steps.push_back({{"id", step_id()},
                         {"action", "style_match"},
                         {"covers", {"style"}},
                         {"op", {{"op", "style_match"}, {"intent", d->name}}},
                         {"expect", {{"style", d->style}}},
                         {"depends_on", deps}});
    }
    {
        json deps = json::array();
        for (const auto& st : steps) deps.push_back(st["id"]);
        steps.push_back({{"id", step_id()},
                         {"action", "intent_gate"},
                         {"covers", {"quality", "gate"}},
                         {"op", {{"op", "intent_gate"}, {"intent", d->name}}},
                         {"expect", {{"pass", true}, {"score", 1.0}}},
                         {"depends_on", deps}});
    }
    d->plan = {{"intent", d->name},
               {"version", d->version},
               {"steps", steps},
               {"gaps", gaps},
               {"step_count", steps.size()}};
    return ok("plan built for " + d->name, d->plan);
}

DeclaredResult plan_inspect_op(Scene& s, const nlohmann::json& op) {
    std::string err;
    const DeclaredIntent* d = resolve(s, op, err);
    if (!d) return fail("plan_inspect: " + err);
    if (d->plan.empty())
        return fail("plan_inspect: no plan built for '" + d->name +
                    "' (plan_build first)");
    return ok("plan for " + d->name, d->plan);
}

DeclaredResult plan_next_op(Scene& s, const nlohmann::json& op) {
    std::string err;
    const DeclaredIntent* d = resolve(s, op, err);
    if (!d) return fail("plan_next: " + err);
    if (d->plan.empty())
        return fail("plan_next: no plan built for '" + d->name +
                    "' (plan_build first)");
    std::set<std::string> done;
    if (op.contains("completed")) {
        if (!op["completed"].is_array())
            return fail("plan_next: completed must be an array of step ids");
        for (const auto& c : op["completed"]) done.insert(str(c, ""));
    }
    json ready = json::array(), blocked = json::array();
    for (const auto& st : d->plan["steps"]) {
        std::string id = str(st["id"], "");
        if (done.count(id)) continue;
        bool ok_deps = true;
        for (const auto& dep : st["depends_on"])
            if (!done.count(str(dep, ""))) ok_deps = false;
        (ok_deps ? ready : blocked).push_back(st);
    }
    return ok("next plan steps",
              {{"intent", d->name},
               {"completed", done.size()},
               {"ready", ready},
               {"blocked_count", blocked.size()},
               {"done", ready.empty() && blocked.empty()}});
}

DeclaredResult plan_coverage_op(Scene& s, const nlohmann::json& op) {
    std::string err;
    const DeclaredIntent* d = resolve(s, op, err);
    if (!d) return fail("plan_coverage: " + err);
    if (d->plan.empty())
        return fail("plan_coverage: no plan built for '" + d->name +
                    "' (plan_build first)");
    std::set<std::string> covered;
    for (const auto& st : d->plan["steps"])
        for (const auto& c : st["covers"]) covered.insert(str(c, ""));
    json want = json::array();
    for (const auto& p : d->parts)
        want.push_back("part:" + str(p["name"], ""));
    for (const auto& m : d->materials)
        want.push_back("material:" + str(m["part"], ""));
    for (const auto& p : d->proportions)
        want.push_back("proportion:" + str(p["name"], ""));
    if (!d->style.empty()) want.push_back("style");
    if (!d->quality.empty()) want.push_back("quality");
    json missing = json::array();
    int hit = 0;
    for (const auto& w : want) {
        if (covered.count(str(w, ""))) ++hit;
        else missing.push_back(w);
    }
    double cov = want.empty() ? 1.0
                               : static_cast<double>(hit) / want.size();
    return ok("plan coverage",
              {{"intent", d->name},
               {"coverage", cov},
               {"covered", hit},
               {"total", want.size()},
               {"uncovered", missing},
               {"gaps", d->plan.value("gaps", json::array())}});
}

// ---------- ops: check / diff / gate / score ----------

DeclaredResult intent_check_op(Scene& s, const nlohmann::json& op) {
    std::string err;
    const DeclaredIntent* d = resolve(s, op, err);
    if (!d) return fail("intent_check: " + err);
    return ok("intent check", eval_json(*d, evaluate(s, *d)));
}

DeclaredResult intent_diff_op(Scene& s, const nlohmann::json& op) {
    std::string err;
    const DeclaredIntent* d = resolve(s, op, err);
    if (!d) return fail("intent_diff: " + err);
    Eval e = evaluate(s, *d);
    json diffs = json::array();
    for (const auto& c : e.constraints)
        if (!c["pass"].get<bool>()) diffs.push_back(c);
    std::sort(diffs.begin(), diffs.end(),
              [](const json& a, const json& b) {
                  return a["deviation"].get<double>() >
                         b["deviation"].get<double>();
              });
    return ok("intent diff",
              {{"intent", d->name},
               {"version", d->version},
               {"score", e.score},
               {"failing", diffs.size()},
               {"diffs", diffs}});
}

DeclaredResult intent_gate_op(Scene& s, const nlohmann::json& op) {
    std::string err;
    const DeclaredIntent* d = resolve(s, op, err);
    if (!d) return fail("intent_gate: " + err);
    double min_score = num(op.value("min_score", json()), 1.0);
    if (min_score < 0 || min_score > 1)
        return fail("intent_gate: min_score must be 0..1");
    Eval e = evaluate(s, *d);
    json data = eval_json(*d, e);
    data["min_score"] = min_score;
    data["pass"] = e.score >= min_score;
    return ok(e.score >= min_score ? "intent gate pass"
                                   : "intent gate fail",
              data);
}

DeclaredResult intent_score_op(Scene& s, const nlohmann::json& op) {
    std::string err;
    const DeclaredIntent* d = resolve(s, op, err);
    if (!d) return fail("intent_score: " + err);
    Eval e = evaluate(s, *d);
    std::map<std::string, std::pair<int, int>> by_kind;
    double dev_sum = 0;
    for (const auto& c : e.constraints) {
        auto& slot = by_kind[str(c["kind"], "")];
        ++slot.second;
        if (c["pass"].get<bool>()) ++slot.first;
        dev_sum += std::min(c["deviation"].get<double>(), 1.0);
    }
    json kinds = json::object();
    for (const auto& kv : by_kind)
        kinds[kv.first] = {{"passed", kv.second.first},
                           {"total", kv.second.second},
                           {"score", kv.second.second
                                         ? static_cast<double>(
                                               kv.second.first) /
                                               kv.second.second
                                         : 1.0}};
    return ok("intent score",
              {{"intent", d->name},
               {"version", d->version},
               {"score", e.score},
               {"passed", e.passed},
               {"total", e.total},
               {"mean_deviation",
                e.total ? dev_sum / e.total : 0.0},
               {"by_kind", kinds}});
}

// ---------- ops: proportions ----------

DeclaredResult proportion_target_set_op(Scene& s, const nlohmann::json& op) {
    std::string err;
    DeclaredIntent* d = resolve(s, op, err);
    if (!d) return fail("proportion_target_set: " + err);
    json entry = json::object();
    for (const char* k : {"name", "part", "axis", "reference",
                          "reference_axis", "ratio", "tolerance"})
        if (op.contains(k)) entry[k] = op[k];
    if (str(entry.value("name", json()), "").empty())
        return fail("proportion_target_set: needs name");
    json props = d->proportions;
    bool replaced = false;
    for (auto& p : props)
        if (str(p["name"], "") == str(entry["name"], "")) {
            p = entry;
            replaced = true;
        }
    if (!replaced) props.push_back(entry);
    std::string verr = validate_sections(d->parts, props, d->materials,
                                         d->style, d->quality);
    if (!verr.empty()) return fail("proportion_target_set: " + verr);
    d->proportions = props;
    bump(*d, {"proportions"});
    return ok("proportion target set",
              {{"intent", d->name},
               {"version", d->version},
               {"proportion", entry},
               {"replaced", replaced}});
}

json proportion_rows(const Scene& s, const DeclaredIntent& d,
                     const std::string& only) {
    Eval e = evaluate(s, d);
    json rows = json::array();
    for (const auto& c : e.constraints) {
        if (str(c["kind"], "") != "proportion") continue;
        if (!only.empty() && str(c["name"], "") != only) continue;
        rows.push_back(c);
    }
    return rows;
}

DeclaredResult proportion_report_op(Scene& s, const nlohmann::json& op) {
    std::string err;
    const DeclaredIntent* d = resolve(s, op, err);
    if (!d) return fail("proportion_report: " + err);
    std::string only = str(op.value("proportion", json()), "");
    json rows = proportion_rows(s, *d, only);
    if (!only.empty() && rows.empty())
        return fail("proportion_report: no proportion named '" + only + "'");
    int passed = 0;
    for (const auto& r : rows)
        if (r["pass"].get<bool>()) ++passed;
    return ok("proportion report",
              {{"intent", d->name},
               {"passed", passed},
               {"total", rows.size()},
               {"proportions", rows}});
}

/// Scale one part along one axis so its proportion hits the target.
/// Returns false with a named reason when it cannot.
bool correct_one(Scene& s, const DeclaredIntent& d, const json& p,
                 json& record, std::string& err) {
    std::string part = str(p["part"], "");
    int ax = axis_index(str(p.value("axis", json("y")), "y"));
    std::string ref = str(p.value("reference", json()), "");
    int rax = axis_index(str(p.value("reference_axis", json()), ""));
    if (rax < 0) rax = ax;
    double ratio = num(p["ratio"], 0);
    PartMeasure pm = measure_part(s, part);
    if (!pm.exists || !pm.is_mesh) {
        err = "part '" + part + "' missing";
        return false;
    }
    double ref_dim = 0;
    if (!ref.empty()) {
        PartMeasure rm = measure_part(s, ref);
        if (!rm.exists || !rm.is_mesh) {
            err = "reference '" + ref + "' missing";
            return false;
        }
        ref_dim = rm.dims[rax];
    } else {
        bool first = true;
        double mn = 0, mx = 0;
        for (const std::string& n : mesh_part_names(s)) {
            PartMeasure q = measure_part(s, n);
            double lo = q.center[rax] - q.dims[rax] / 2;
            double hi = q.center[rax] + q.dims[rax] / 2;
            if (first) { mn = lo; mx = hi; first = false; }
            mn = std::min(mn, lo);
            mx = std::max(mx, hi);
        }
        ref_dim = mx - mn;
    }
    if (ref_dim <= 0 || pm.dims[ax] <= 0) {
        err = "zero extent on proportion '" + str(p["name"], "") + "'";
        return false;
    }
    double before = pm.dims[ax] / ref_dim;
    double factor = (ratio * ref_dim) / pm.dims[ax];
    Node& node = s.nodes[static_cast<size_t>(pm.node)];
    float* scale_axis = ax == 0 ? &node.scale.x
                        : ax == 1 ? &node.scale.y
                                  : &node.scale.z;
    *scale_axis = static_cast<float>(*scale_axis * factor);
    PartMeasure after_pm = measure_part(s, part);
    double after = after_pm.dims[ax] / ref_dim;
    record = {{"proportion", str(p["name"], "")},
              {"part", part},
              {"axis", axis_name(ax)},
              {"target_ratio", ratio},
              {"before_ratio", before},
              {"after_ratio", after},
              {"scale_factor", factor},
              {"before_deviation", std::fabs(before - ratio) / ratio},
              {"after_deviation", std::fabs(after - ratio) / ratio}};
    (void)d;
    return true;
}

DeclaredResult proportion_correct_op(Scene& s, const nlohmann::json& op) {
    std::string err;
    DeclaredIntent* d = resolve(s, op, err);
    if (!d) return fail("proportion_correct: " + err);
    std::string only = str(op.value("proportion", json()), "");
    json records = json::array(), refused = json::array();
    for (const auto& p : d->proportions) {
        if (!only.empty() && str(p["name"], "") != only) continue;
        json rec;
        std::string rerr;
        if (correct_one(s, *d, p, rec, rerr)) records.push_back(rec);
        else refused.push_back({{"proportion", str(p["name"], "")},
                                {"reason", rerr}});
    }
    if (!only.empty() && records.empty() && refused.empty())
        return fail("proportion_correct: no proportion named '" + only + "'");
    if (records.empty())
        return fail("proportion_correct: nothing corrected (" +
                    (refused.empty()
                         ? std::string("no proportions declared")
                         : str(refused[0]["reason"], "")) +
                    ")");
    return ok("proportions corrected",
              {{"intent", d->name},
               {"corrected", records},
               {"refused", refused},
               {"note", "axis scale applied to node scale; a rotated "
                        "part's world AABB responds approximately and "
                        "after_ratio is the measured truth"}});
}

// ---------- ops: style ----------

std::vector<std::string> subset_of(const json& op) {
    std::vector<std::string> out;
    if (op.contains("parts") && op["parts"].is_array())
        for (const auto& p : op["parts"]) out.push_back(str(p, ""));
    return out;
}

DeclaredResult style_fingerprint_op(Scene& s, const nlohmann::json& op) {
    std::string err;
    json fp = fingerprint(s, subset_of(op), err);
    if (fp.is_null()) return fail("style_fingerprint: " + err);
    return ok("style fingerprint", fp);
}

DeclaredResult style_compare_op(Scene& s, const nlohmann::json& op) {
    std::string err;
    json a;
    if (op.contains("a") && op["a"].is_object() &&
        op["a"].contains("components")) {
        a = op["a"];
    } else {
        a = fingerprint(s, subset_of(op), err);
        if (a.is_null()) return fail("style_compare: " + err);
    }
    json b;
    if (op.contains("b") && op["b"].is_object() &&
        op["b"].contains("components")) {
        b = op["b"];
    } else if (op.contains("intent") || op.contains("name")) {
        const DeclaredIntent* d = resolve(s, op, err);
        if (!d) return fail("style_compare: " + err);
        if (!d->style.contains("fingerprint"))
            return fail("style_compare: intent '" + d->name +
                        "' has no captured fingerprint (style_capture "
                        "first, or pass b)");
        b = d->style["fingerprint"];
    } else {
        return fail("style_compare: pass b (a fingerprint) or intent "
                    "with a captured fingerprint");
    }
    json cmp = compare_fingerprints(a, b);
    cmp["a"] = a;
    cmp["b"] = b;
    double max_dist = num(op.value("max_distance", json()), 0.25);
    cmp["max_distance"] = max_dist;
    cmp["match"] = cmp["distance"].get<double>() <= max_dist;
    return ok("style compare", cmp);
}

DeclaredResult style_capture_op(Scene& s, const nlohmann::json& op) {
    std::string err;
    DeclaredIntent* d = resolve(s, op, err);
    if (!d) return fail("style_capture: " + err);
    json fp = fingerprint(s, subset_of(op), err);
    if (fp.is_null()) return fail("style_capture: " + err);
    d->style["fingerprint"] = fp;
    // Mirror the headline finish numbers into the style constraints so
    // intent_check grades against the captured look too.
    d->style["palette"] = json::array({fp["palette_centroid"]});
    d->style["roughness"] = fp["components"]["roughness"];
    d->style["metallic"] = fp["components"]["metallic"];
    d->style["transmission"] = fp["components"]["transmission"];
    bump(*d, {"style"});
    return ok("style captured into " + d->name,
              {{"intent", d->name},
               {"version", d->version},
               {"fingerprint", fp}});
}

/// Clone a part's material if shared, so a style/material repair on
/// one part never recolours its siblings silently.
int own_material(Scene& s, int node_idx) {
    Node& n = s.nodes[static_cast<size_t>(node_idx)];
    if (n.material < 0 ||
        n.material >= static_cast<int>(s.materials.size())) {
        Material m;
        m.name = n.name + "Mat";
        s.materials.push_back(m);
        n.material = static_cast<int>(s.materials.size()) - 1;
        return n.material;
    }
    int users = 0;
    for (const Node& o : s.nodes)
        if (o.material == n.material) ++users;
    if (users > 1) {
        Material copy = s.materials[static_cast<size_t>(n.material)];
        copy.name = n.name + "Mat";
        s.materials.push_back(copy);
        n.material = static_cast<int>(s.materials.size()) - 1;
    }
    return n.material;
}

DeclaredResult style_match_op(Scene& s, const nlohmann::json& op) {
    std::string err;
    DeclaredIntent* d = resolve(s, op, err);
    if (!d) return fail("style_match: " + err);
    if (d->style.empty())
        return fail("style_match: intent '" + d->name +
                    "' declares no style");
    double strength = num(op.value("strength", json()), 1.0);
    if (strength <= 0 || strength > 1)
        return fail("style_match: strength must be in (0,1]");
    json before_fp = fingerprint(s, {}, err);
    if (before_fp.is_null()) return fail("style_match: " + err);
    json actions = json::array();
    for (const std::string& name : mesh_part_names(s)) {
        PartMeasure pm = measure_part(s, name);
        int mi = own_material(s, pm.node);
        Material& mat = s.materials[static_cast<size_t>(mi)];
        json act = {{"part", name}};
        if (d->style.contains("palette")) {
            double best[3] = {0, 0, 0};
            double best_dist = 1e9;
            for (const auto& c : d->style["palette"]) {
                double v[3];
                if (vec3_json(c, v)) {
                    double dist = color_dist(v, mat.albedo);
                    if (dist < best_dist) {
                        best_dist = dist;
                        best[0] = v[0]; best[1] = v[1]; best[2] = v[2];
                    }
                }
            }
            act["albedo_before"] =
                arr3(mat.albedo.x, mat.albedo.y, mat.albedo.z);
            mat.albedo.x = static_cast<float>(
                mat.albedo.x + (best[0] - mat.albedo.x) * strength);
            mat.albedo.y = static_cast<float>(
                mat.albedo.y + (best[1] - mat.albedo.y) * strength);
            mat.albedo.z = static_cast<float>(
                mat.albedo.z + (best[2] - mat.albedo.z) * strength);
            act["albedo_after"] =
                arr3(mat.albedo.x, mat.albedo.y, mat.albedo.z);
        }
        auto blend = [&](const char* key, float& field) {
            if (!d->style.contains(key)) return;
            double target = num(d->style[key], field);
            act[std::string(key) + "_before"] = field;
            field = static_cast<float>(field + (target - field) * strength);
            act[std::string(key) + "_after"] = field;
        };
        blend("roughness", mat.roughness);
        blend("metallic", mat.metallic);
        blend("transmission", mat.transmission);
        actions.push_back(act);
    }
    std::string err2;
    json after_fp = fingerprint(s, {}, err2);
    json data = {{"intent", d->name},
                 {"strength", strength},
                 {"actions", actions},
                 {"fingerprint_before", before_fp},
                 {"fingerprint_after", after_fp}};
    if (d->style.contains("fingerprint")) {
        data["distance_before"] =
            compare_fingerprints(before_fp, d->style["fingerprint"])["distance"];
        data["distance_after"] =
            compare_fingerprints(after_fp, d->style["fingerprint"])["distance"];
    }
    return ok("style matched toward " + d->name, data);
}

// ---------- ops: reports ----------

DeclaredResult intent_part_report_op(Scene& s, const nlohmann::json& op) {
    std::string err;
    const DeclaredIntent* d = resolve(s, op, err);
    if (!d) return fail("intent_part_report: " + err);
    json rows = json::array();
    std::set<std::string> declared;
    for (const auto& p : d->parts) {
        std::string name = str(p["name"], "");
        declared.insert(name);
        PartMeasure pm = measure_part(s, name);
        json row = {{"name", name},
                    {"declared_shape", str(p.value("shape", json()), "")},
                    {"required", p.value("required", true)},
                    {"present", pm.exists && pm.is_mesh}};
        if (pm.exists && pm.is_mesh) {
            row["dims"] = arr3(pm.dims[0], pm.dims[1], pm.dims[2]);
            row["center"] = arr3(pm.center[0], pm.center[1], pm.center[2]);
            row["triangles"] = pm.triangles;
            row["area"] = pm.area;
        }
        if (p.contains("size")) row["declared_size"] = p["size"];
        rows.push_back(row);
    }
    json extra = json::array();
    for (const std::string& n : mesh_part_names(s))
        if (!declared.count(n)) extra.push_back(n);
    return ok("intent part report",
              {{"intent", d->name},
               {"parts", rows},
               {"undeclared_parts", extra}});
}

DeclaredResult intent_material_report_op(Scene& s, const nlohmann::json& op) {
    std::string err;
    const DeclaredIntent* d = resolve(s, op, err);
    if (!d) return fail("intent_material_report: " + err);
    json rows = json::array();
    for (const auto& m : d->materials) {
        std::string part = str(m["part"], "");
        PartMeasure pm = measure_part(s, part);
        const Material* mat = part_material(s, pm);
        json row = {{"part", part}, {"target", m}, {"present", mat != nullptr}};
        if (mat) {
            row["measured"] = {
                {"material", mat->name},
                {"albedo", arr3(mat->albedo.x, mat->albedo.y, mat->albedo.z)},
                {"roughness", mat->roughness},
                {"metallic", mat->metallic},
                {"transmission", mat->transmission},
                {"opacity", mat->opacity}};
            double v[3];
            if (m.contains("albedo") && vec3_json(m["albedo"], v))
                row["albedo_distance"] = color_dist(v, mat->albedo);
        }
        rows.push_back(row);
    }
    return ok("intent material report",
              {{"intent", d->name}, {"materials", rows}});
}

DeclaredResult intent_quality_report_op(Scene& s, const nlohmann::json& op) {
    std::string err;
    const DeclaredIntent* d = resolve(s, op, err);
    if (!d) return fail("intent_quality_report: " + err);
    auto names = mesh_part_names(s);
    long tris = 0;
    double area = 0;
    std::set<int> mats;
    for (const std::string& n : names) {
        PartMeasure pm = measure_part(s, n);
        tris += pm.triangles;
        area += pm.area;
        if (pm.material >= 0) mats.insert(pm.material);
    }
    Eval e = evaluate(s, *d);
    json qrows = json::array();
    for (const auto& c : e.constraints)
        if (str(c["kind"], "") == "quality") qrows.push_back(c);
    return ok("intent quality report",
              {{"intent", d->name},
               {"measured", {{"triangles", tris},
                             {"parts", names.size()},
                             {"materials", mats.size()},
                             {"detail_fields", s.detail_fields.size()},
                             {"surface_area", area}}},
               {"targets", d->quality},
               {"checks", qrows}});
}

// ---------- ops: repair / preset / audit ----------

DeclaredResult intent_repair_pass_op(Scene& s, const nlohmann::json& op) {
    std::string err;
    DeclaredIntent* d = resolve(s, op, err);
    if (!d) return fail("intent_repair_pass: " + err);
    Eval before = evaluate(s, *d);
    json actions = json::array(), refused = json::array();
    std::map<std::string, json> mat_by_part;
    for (const auto& m : d->materials) mat_by_part[str(m["part"], "")] = m;
    // 1. Create missing declared parts that carry a shape.
    for (const auto& p : d->parts) {
        std::string name = str(p["name"], "");
        PartMeasure pm = measure_part(s, name);
        if (pm.exists && pm.is_mesh) continue;
        if (pm.exists) {
            refused.push_back({{"action", "create_part"},
                               {"name", name},
                               {"reason", "node exists but is not a mesh"}});
            continue;
        }
        if (!p.contains("shape")) {
            refused.push_back({{"action", "create_part"},
                               {"name", name},
                               {"reason", "no shape declared"}});
            continue;
        }
        PrimType prim;
        if (!parse_prim(str(p["shape"], ""), prim)) {
            refused.push_back({{"action", "create_part"},
                               {"name", name},
                               {"reason", "unknown shape"}});
            continue;
        }
        double v[3] = {1, 1, 1};
        if (p.contains("size")) vec3_json(p["size"], v);
        Mesh mesh = make_primitive(
            prim, Vec3{static_cast<float>(v[0]), static_cast<float>(v[1]),
                       static_cast<float>(v[2])},
            24);
        mesh.name = name;
        mesh.smooth = prim == PrimType::Sphere ||
                      prim == PrimType::Cylinder ||
                      prim == PrimType::Cone || prim == PrimType::Torus;
        s.meshes.push_back(std::move(mesh));
        Material mat;
        mat.name = name + "Mat";
        auto mit = mat_by_part.find(name);
        double av[3];
        if (mit != mat_by_part.end() && mit->second.contains("albedo") &&
            vec3_json(mit->second["albedo"], av))
            mat.albedo = Vec3{static_cast<float>(av[0]),
                              static_cast<float>(av[1]),
                              static_cast<float>(av[2])};
        s.materials.push_back(mat);
        Node n;
        n.type = NodeType::Mesh;
        n.name = name;
        n.mesh = static_cast<int>(s.meshes.size()) - 1;
        n.material = static_cast<int>(s.materials.size()) - 1;
        if (p.contains("translation") && vec3_json(p["translation"], v))
            n.translation = Vec3{static_cast<float>(v[0]),
                                 static_cast<float>(v[1]),
                                 static_cast<float>(v[2])};
        s.add_node(n);
        actions.push_back({{"action", "create_part"}, {"name", name}});
    }
    // 2. Material targets onto existing parts (own-material clone).
    for (const auto& m : d->materials) {
        std::string part = str(m["part"], "");
        PartMeasure pm = measure_part(s, part);
        if (!pm.exists || !pm.is_mesh) {
            refused.push_back({{"action", "set_material"},
                               {"name", part},
                               {"reason", "part missing"}});
            continue;
        }
        int mi = own_material(s, pm.node);
        Material& mat = s.materials[static_cast<size_t>(mi)];
        double v[3];
        if (m.contains("albedo") && vec3_json(m["albedo"], v))
            mat.albedo = Vec3{static_cast<float>(v[0]),
                              static_cast<float>(v[1]),
                              static_cast<float>(v[2])};
        if (m.contains("roughness"))
            mat.roughness = static_cast<float>(num(m["roughness"], mat.roughness));
        if (m.contains("metallic"))
            mat.metallic = static_cast<float>(num(m["metallic"], mat.metallic));
        if (m.contains("transmission"))
            mat.transmission =
                static_cast<float>(num(m["transmission"], mat.transmission));
        if (m.contains("opacity"))
            mat.opacity = static_cast<float>(num(m["opacity"], mat.opacity));
        if (m.contains("material")) mat.name = str(m["material"], mat.name);
        actions.push_back({{"action", "set_material"}, {"name", part}});
    }
    // 2b. Declared part sizes: scale each axis to the declared dims.
    for (const auto& p : d->parts) {
        if (!p.contains("size")) continue;
        std::string name = str(p["name"], "");
        double want[3];
        if (!vec3_json(p["size"], want)) continue;
        PartMeasure pm = measure_part(s, name);
        if (!pm.exists || !pm.is_mesh) continue;
        double tol = num(p.value("tolerance", json()), 0.10);
        double worst = 0;
        for (int i = 0; i < 3; ++i)
            worst = std::max(worst, std::fabs(pm.dims[i] - want[i]) / want[i]);
        if (worst <= tol) continue;
        Node& node = s.nodes[static_cast<size_t>(pm.node)];
        float* axes[3] = {&node.scale.x, &node.scale.y, &node.scale.z};
        json before = arr3(pm.dims[0], pm.dims[1], pm.dims[2]);
        for (int i = 0; i < 3; ++i)
            if (pm.dims[i] > 0)
                *axes[i] = static_cast<float>(*axes[i] * want[i] / pm.dims[i]);
        PartMeasure after_pm = measure_part(s, name);
        actions.push_back(
            {{"action", "part_size_correct"},
             {"name", name},
             {"before_dims", before},
             {"after_dims", arr3(after_pm.dims[0], after_pm.dims[1],
                                 after_pm.dims[2])},
             {"target_dims", arr3(want[0], want[1], want[2])}});
    }
    // 3. Proportions.
    for (const auto& p : d->proportions) {
        json rec;
        std::string rerr;
        if (correct_one(s, *d, p, rec, rerr)) {
            rec["action"] = "proportion_correct";
            actions.push_back(rec);
        } else {
            refused.push_back({{"action", "proportion_correct"},
                               {"name", str(p["name"], "")},
                               {"reason", rerr}});
        }
    }
    // 4. Style finish toward the declaration.
    if (!d->style.empty()) {
        DeclaredResult sm = style_match_op(
            s, json{{"intent", d->name}, {"strength", 1.0}});
        if (sm.ok)
            actions.push_back({{"action", "style_match"}, {"name", d->name}});
        else
            refused.push_back({{"action", "style_match"},
                               {"name", d->name},
                               {"reason", sm.message}});
    }
    Eval after = evaluate(s, *d);
    return ok("intent repair pass",
              {{"intent", d->name},
               {"before", {{"score", before.score},
                           {"passed", before.passed},
                           {"total", before.total}}},
               {"after", {{"score", after.score},
                          {"passed", after.passed},
                          {"total", after.total}}},
               {"actions", actions},
               {"refused", refused}});
}

DeclaredResult intent_preset_apply_op(Scene& s, const nlohmann::json& op) {
    std::string preset = str(op.value("preset", json()), "");
    std::string name = str(op.value("name", json()), "");
    if (name.empty()) name = preset;
    json decl;
    if (preset == "creature") {
        decl = {{"name", name},
                {"subject", "creature"},
                {"parts",
                 {{{"name", "Body"}, {"shape", "sphere"},
                   {"size", {2.2, 1.6, 1.4}}, {"translation", {0, 1.6, 0}}},
                  {{"name", "Head"}, {"shape", "sphere"},
                   {"size", {0.7, 0.55, 0.5}},
                   {"translation", {1.7, 2.3, 0}}},
                  {{"name", "LegFL"}, {"shape", "cylinder"},
                   {"size", {0.35, 1.2, 0.35}},
                   {"translation", {0.8, 0.6, 0.45}}},
                  {{"name", "LegFR"}, {"shape", "cylinder"},
                   {"size", {0.35, 1.2, 0.35}},
                   {"translation", {0.8, 0.6, -0.45}}},
                  {{"name", "LegBL"}, {"shape", "cylinder"},
                   {"size", {0.35, 1.2, 0.35}},
                   {"translation", {-0.8, 0.6, 0.45}}},
                  {{"name", "LegBR"}, {"shape", "cylinder"},
                   {"size", {0.35, 1.2, 0.35}},
                   {"translation", {-0.8, 0.6, -0.45}}}}},
                {"proportions",
                 {{{"name", "head_body"}, {"part", "Head"}, {"axis", "y"},
                   {"reference", "Body"}, {"reference_axis", "y"},
                   {"ratio", 0.344}, {"tolerance", 0.08}},
                  {{"name", "leg_body"}, {"part", "LegFL"}, {"axis", "y"},
                   {"reference", "Body"}, {"reference_axis", "y"},
                   {"ratio", 0.75}, {"tolerance", 0.08}}}},
                {"materials",
                 {{{"part", "Body"}, {"albedo", {0.72, 0.55, 0.35}},
                   {"roughness", 0.8}},
                  {{"part", "Head"}, {"albedo", {0.72, 0.55, 0.35}},
                   {"roughness", 0.8}}}},
                {"style", {{"palette", {{0.72, 0.55, 0.35}}},
                           {"roughness", 0.8}}},
                {"quality", {{"min_parts", 6}, {"max_triangles", 200000}}}};
    } else if (preset == "vehicle") {
        decl = {{"name", name},
                {"subject", "vehicle"},
                {"parts",
                 {{{"name", "Hull"}, {"shape", "cube"},
                   {"size", {4.0, 1.0, 1.8}}, {"translation", {0, 0.9, 0}}},
                  {{"name", "Cabin"}, {"shape", "cube"},
                   {"size", {2.0, 0.8, 1.6}}, {"translation", {-0.2, 1.8, 0}}},
                  {{"name", "WheelFL"}, {"shape", "cylinder"},
                   {"size", {0.7, 0.7, 0.3}},
                   {"translation", {1.4, 0.35, 0.9}}},
                  {{"name", "WheelFR"}, {"shape", "cylinder"},
                   {"size", {0.7, 0.7, 0.3}},
                   {"translation", {1.4, 0.35, -0.9}}},
                  {{"name", "WheelBL"}, {"shape", "cylinder"},
                   {"size", {0.7, 0.7, 0.3}},
                   {"translation", {-1.4, 0.35, 0.9}}},
                  {{"name", "WheelBR"}, {"shape", "cylinder"},
                   {"size", {0.7, 0.7, 0.3}},
                   {"translation", {-1.4, 0.35, -0.9}}}}},
                {"proportions",
                 {{{"name", "cabin_hull"}, {"part", "Cabin"}, {"axis", "x"},
                   {"reference", "Hull"}, {"reference_axis", "x"},
                   {"ratio", 0.5}, {"tolerance", 0.08}}}},
                {"materials",
                 {{{"part", "Hull"}, {"albedo", {0.65, 0.12, 0.10}},
                   {"roughness", 0.35}, {"metallic", 0.6}}}},
                {"style", {{"palette", {{0.65, 0.12, 0.10}, {0.1, 0.1, 0.1}}},
                           {"roughness", 0.4}}},
                {"quality", {{"min_parts", 6}, {"max_triangles", 200000}}}};
    } else if (preset == "prop") {
        decl = {{"name", name},
                {"subject", "prop"},
                {"parts",
                 {{{"name", "Base"}, {"shape", "cylinder"},
                   {"size", {0.8, 0.15, 0.8}}, {"translation", {0, 0.075, 0}}},
                  {{"name", "Stem"}, {"shape", "cylinder"},
                   {"size", {0.12, 0.9, 0.12}},
                   {"translation", {0, 0.6, 0}}},
                  {{"name", "Top"}, {"shape", "sphere"},
                   {"size", {0.55, 0.55, 0.55}},
                   {"translation", {0, 1.3, 0}}}}},
                {"proportions",
                 {{{"name", "top_base"}, {"part", "Top"}, {"axis", "x"},
                   {"reference", "Base"}, {"reference_axis", "x"},
                   {"ratio", 0.6875}, {"tolerance", 0.08}}}},
                {"materials",
                 {{{"part", "Top"}, {"albedo", {0.85, 0.65, 0.20}},
                   {"roughness", 0.3}, {"metallic", 0.8}}}},
                {"style", {{"palette", {{0.85, 0.65, 0.20}}},
                           {"roughness", 0.35}}},
                {"quality", {{"min_parts", 3}, {"max_triangles", 100000}}}};
    } else {
        return fail("intent_preset_apply: preset must be "
                    "creature|vehicle|prop");
    }
    decl["replace"] = op.value("replace", false);
    DeclaredResult r = intent_declare_op(s, decl);
    if (r.ok) r.data["preset"] = preset;
    return r;
}

DeclaredResult intent_audit_op(Scene& s, const nlohmann::json& op) {
    std::string err;
    const DeclaredIntent* d = resolve(s, op, err);
    if (!d) return fail("intent_audit: " + err);
    DeclaredResult val = intent_validate_op(s, op);
    Eval e = evaluate(s, *d);
    json data = {{"intent", d->name},
                 {"version", d->version},
                 {"validation", val.data},
                 {"check", eval_json(*d, e)}};
    if (!d->plan.empty()) {
        DeclaredResult cov = plan_coverage_op(s, op);
        data["plan_coverage"] = cov.data;
    } else {
        data["plan_coverage"] = nullptr;
    }
    if (d->style.contains("fingerprint")) {
        std::string ferr;
        json fp = fingerprint(s, {}, ferr);
        data["style_distance"] =
            fp.is_null() ? json(nullptr)
                         : compare_fingerprints(fp, d->style["fingerprint"]);
    }
    return ok("intent audit", data);
}

}  // namespace kiln
