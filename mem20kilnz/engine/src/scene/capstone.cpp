#include "capstone.hpp"

#include "scene.hpp"

#include <algorithm>
#include <cmath>
#include <map>
#include <set>
#include <utility>

namespace kiln {
namespace {

using nlohmann::json;

CapstoneResult fail(const std::string& m) {
    CapstoneResult r;
    r.ok = false;
    r.message = m;
    return r;
}
CapstoneResult ok(json data, const std::string& m = "") {
    CapstoneResult r;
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
json str_array(const std::vector<std::string>& v) {
    json a = json::array();
    for (const auto& s : v) a.push_back(s);
    return a;
}

// The measured metric vocabulary. Golden baselines may only pin
// these; anything else refuses by name so a typo cannot become a
// silently-unchecked baseline.
const std::vector<std::string>& metric_names() {
    static const std::vector<std::string> names = {
        "nodes", "mesh_nodes", "cameras", "lights", "bones",
        "meshes", "vertices", "faces", "triangles", "materials",
        "textures", "clips", "shape_keys", "lods",
        "uv_mesh_frac", "smooth_mesh_frac", "degenerate_faces",
        "nonmanifold_edges", "boundary_edges", "duplicate_names",
        "orphan_meshes", "unmaterialed_frac", "bbox_diag",
        "bbox_volume"};
    return names;
}
bool known_metric(const std::string& m) {
    const auto& n = metric_names();
    return std::find(n.begin(), n.end(), m) != n.end();
}

// Measure the live scene. Topology counts come from face vertex
// lists; the bounding box applies node translation+scale to mesh
// positions (rotation not applied — stated in the header).
std::map<std::string, double> measure(const Scene& s) {
    std::map<std::string, double> m;
    double mesh_nodes = 0, cameras = 0, lights = 0, bones = 0;
    double unmaterialed = 0;
    std::map<std::string, int> name_count;
    std::set<int> referenced;
    for (const auto& n : s.nodes) {
        name_count[n.name]++;
        switch (n.type) {
            case NodeType::Mesh:
                mesh_nodes++;
                if (n.mesh >= 0) referenced.insert(n.mesh);
                if (n.material < 0) unmaterialed++;
                break;
            case NodeType::Camera: cameras++; break;
            case NodeType::Light: lights++; break;
            case NodeType::Bone: bones++; break;
            case NodeType::Empty: break;
        }
    }
    double dup = 0;
    for (const auto& kv : name_count)
        if (kv.second > 1) dup += kv.second - 1;
    double verts = 0, faces = 0, tris = 0, shapes = 0, lods = 0;
    double uv = 0, smooth = 0, degenerate = 0;
    double nonmanifold = 0, boundary = 0;
    for (const auto& mesh : s.meshes) {
        verts += static_cast<double>(mesh.positions.size());
        faces += static_cast<double>(mesh.faces.size());
        tris += static_cast<double>(mesh.indices.size()) / 3.0;
        shapes += static_cast<double>(mesh.shapes.size());
        lods += static_cast<double>(mesh.lods.size());
        if (mesh.has_uv) uv++;
        if (mesh.smooth) smooth++;
        std::map<std::pair<uint32_t, uint32_t>, int> edge_use;
        for (const auto& f : mesh.faces) {
            std::set<uint32_t> uniq(f.v.begin(), f.v.end());
            if (f.v.size() < 3 || uniq.size() != f.v.size()) degenerate++;
            for (size_t i = 0; i < f.v.size(); ++i) {
                uint32_t a = f.v[i], b = f.v[(i + 1) % f.v.size()];
                if (a == b) continue;
                edge_use[{std::min(a, b), std::max(a, b)}]++;
            }
        }
        for (const auto& kv : edge_use) {
            if (kv.second > 2) nonmanifold++;
            else if (kv.second == 1) boundary++;
        }
    }
    double orphans = 0;
    for (size_t i = 0; i < s.meshes.size(); ++i)
        if (!referenced.count(static_cast<int>(i))) orphans++;
    bool have_box = false;
    double lo[3] = {0, 0, 0}, hi[3] = {0, 0, 0};
    for (const auto& n : s.nodes) {
        if (n.type != NodeType::Mesh || n.mesh < 0 ||
            n.mesh >= static_cast<int>(s.meshes.size()))
            continue;
        const Mesh& mesh = s.meshes[static_cast<size_t>(n.mesh)];
        for (const auto& p : mesh.positions) {
            double w[3] = {n.translation.x + p.x * n.scale.x,
                           n.translation.y + p.y * n.scale.y,
                           n.translation.z + p.z * n.scale.z};
            if (!have_box) {
                for (int i = 0; i < 3; ++i) lo[i] = hi[i] = w[i];
                have_box = true;
            } else {
                for (int i = 0; i < 3; ++i) {
                    lo[i] = std::min(lo[i], w[i]);
                    hi[i] = std::max(hi[i], w[i]);
                }
            }
        }
    }
    double diag = 0, volume = 0;
    if (have_box) {
        double d[3] = {hi[0] - lo[0], hi[1] - lo[1], hi[2] - lo[2]};
        diag = std::sqrt(d[0] * d[0] + d[1] * d[1] + d[2] * d[2]);
        volume = d[0] * d[1] * d[2];
    }
    double mesh_total = static_cast<double>(s.meshes.size());
    m["nodes"] = static_cast<double>(s.nodes.size());
    m["mesh_nodes"] = mesh_nodes;
    m["cameras"] = cameras;
    m["lights"] = lights;
    m["bones"] = bones;
    m["meshes"] = mesh_total;
    m["vertices"] = verts;
    m["faces"] = faces;
    m["triangles"] = tris;
    m["materials"] = static_cast<double>(s.materials.size());
    m["textures"] = static_cast<double>(s.textures.size());
    m["clips"] = static_cast<double>(s.clips.size());
    m["shape_keys"] = shapes;
    m["lods"] = lods;
    m["uv_mesh_frac"] = mesh_total > 0 ? uv / mesh_total : 0;
    m["smooth_mesh_frac"] = mesh_total > 0 ? smooth / mesh_total : 0;
    m["degenerate_faces"] = degenerate;
    m["nonmanifold_edges"] = nonmanifold;
    m["boundary_edges"] = boundary;
    m["duplicate_names"] = dup;
    m["orphan_meshes"] = orphans;
    m["unmaterialed_frac"] = mesh_nodes > 0 ? unmaterialed / mesh_nodes : 0;
    m["bbox_diag"] = diag;
    m["bbox_volume"] = volume;
    return m;
}

struct ScoreParts {
    double topology = 0, completeness = 0, hygiene = 0, presence = 0;
    double score = 0;
};
// Stated formula: .35 topology + .30 completeness + .20 hygiene
// + .15 presence. Each part is 0..1 from measured metrics.
ScoreParts score_of(const std::map<std::string, double>& m) {
    ScoreParts p;
    double faces = m.at("faces");
    p.topology = faces > 0
        ? 1.0 - std::min(1.0, (m.at("degenerate_faces") +
                               m.at("nonmanifold_edges")) / faces)
        : 0.0;
    p.completeness = m.at("meshes") > 0
        ? 0.5 * m.at("uv_mesh_frac") +
              0.5 * (1.0 - m.at("unmaterialed_frac"))
        : 0.0;
    double denom = std::max(1.0, m.at("nodes") + m.at("meshes"));
    p.hygiene = 1.0 - std::min(1.0, (m.at("duplicate_names") +
                                     m.at("orphan_meshes")) / denom);
    p.presence = ((m.at("mesh_nodes") > 0 ? 1 : 0) +
                  (m.at("cameras") > 0 ? 1 : 0) +
                  (m.at("lights") > 0 ? 1 : 0)) / 3.0;
    p.score = 0.35 * p.topology + 0.30 * p.completeness +
              0.20 * p.hygiene + 0.15 * p.presence;
    return p;
}
json score_json(const ScoreParts& p) {
    return {{"score", p.score},
            {"topology", p.topology},
            {"completeness", p.completeness},
            {"hygiene", p.hygiene},
            {"presence", p.presence},
            {"formula", "0.35*topology+0.30*completeness+"
                        "0.20*hygiene+0.15*presence"}};
}
json metrics_json(const std::map<std::string, double>& m) {
    json j = json::object();
    for (const auto& kv : m) j[kv.first] = kv.second;
    return j;
}

GoldenModel* find_golden(Scene& s, const std::string& name) {
    for (auto& g : s.capstone.goldens)
        if (g.name == name) return &g;
    return nullptr;
}
std::string golden_name_of(const json& op) {
    std::string n = str(op, "golden");
    if (n.empty()) n = str(op, "name");
    if (n.empty()) n = str(op, "target");
    return n;
}
GoldenModel* need_golden(Scene& s, const json& op, std::string& err) {
    std::string n = golden_name_of(op);
    if (n.empty()) {
        if (s.capstone.goldens.size() == 1)
            return &s.capstone.goldens.front();
        err = "name the golden model (golden=...)";
        return nullptr;
    }
    GoldenModel* g = find_golden(s, n);
    if (!g) err = "unknown golden model '" + n + "'";
    return g;
}
bool waiver_active(const Scene& s, const std::string& golden,
                   const std::string& metric) {
    for (const auto& w : s.capstone.waivers)
        if (w.golden == golden && w.metric == metric &&
            s.capstone.tick <= w.expires_tick)
            return true;
    return false;
}

struct DriftRow {
    std::string metric;
    double golden = 0, current = 0, delta = 0, allowed = 0;
    bool drifted = false, waived = false;
};
std::vector<DriftRow> compare(const Scene& s, const GoldenModel& g,
                              const std::map<std::string, double>& cur) {
    std::vector<DriftRow> rows;
    for (const auto& kv : g.metrics) {
        DriftRow r;
        r.metric = kv.first;
        r.golden = kv.second;
        auto it = cur.find(kv.first);
        r.current = it == cur.end() ? 0 : it->second;
        r.delta = r.current - r.golden;
        double tol = 0.05;
        auto tt = g.tolerances.find(kv.first);
        if (tt != g.tolerances.end()) tol = tt->second;
        r.allowed = tol * std::max(1.0, std::fabs(r.golden));
        r.drifted = std::fabs(r.delta) > r.allowed;
        r.waived = r.drifted && waiver_active(s, g.name, kv.first);
        rows.push_back(r);
    }
    return rows;
}
json drift_json(const std::vector<DriftRow>& rows, bool only_drifted) {
    json a = json::array();
    for (const auto& r : rows) {
        if (only_drifted && !r.drifted) continue;
        a.push_back({{"metric", r.metric},
                     {"golden", r.golden},
                     {"current", r.current},
                     {"delta", r.delta},
                     {"allowed", r.allowed},
                     {"drifted", r.drifted},
                     {"waived", r.waived},
                     {"severity", r.allowed > 0
                                      ? std::fabs(r.delta) / r.allowed
                                      : 0.0}});
    }
    return a;
}
int unwaived_drift(const std::vector<DriftRow>& rows) {
    int n = 0;
    for (const auto& r : rows)
        if (r.drifted && !r.waived) n++;
    return n;
}
std::vector<std::string> budget_violations(
    const GoldenModel& g, const std::map<std::string, double>& cur) {
    std::vector<std::string> out;
    for (const auto& kv : g.budgets) {
        auto it = cur.find(kv.first);
        double v = it == cur.end() ? 0 : it->second;
        std::string dir = "max";
        auto d = g.budget_dir.find(kv.first);
        if (d != g.budget_dir.end()) dir = d->second;
        if ((dir == "max" && v > kv.second) ||
            (dir == "min" && v < kv.second))
            out.push_back(kv.first);
    }
    return out;
}

// Cross-family presence: every declared family the scene can
// carry, counted from live state.
std::vector<std::pair<std::string, double>> families(const Scene& s) {
    return {
        {"geometry", static_cast<double>(s.meshes.size())},
        {"materials", static_cast<double>(s.materials.size())},
        {"textures", static_cast<double>(s.textures.size())},
        {"animation", static_cast<double>(s.clips.size())},
        {"solids", static_cast<double>(s.solids.size())},
        {"curves", static_cast<double>(s.curves.size())},
        {"sketches", static_cast<double>(s.sketches.size())},
        {"detail_fields", static_cast<double>(s.detail_fields.size())},
        {"declared_intents",
         static_cast<double>(s.declared_intents.size())},
        {"groom_fields", static_cast<double>(s.groom_fields.size())},
        {"cloth_bodies", static_cast<double>(s.cloth_bodies.size())},
        {"audio_tracks", static_cast<double>(s.audio_tracks.size())},
        {"destruction_bodies",
         static_cast<double>(s.destruction_bodies.size())},
        {"vegetation_plants",
         static_cast<double>(s.vegetation_plants.size())},
        {"architecture_buildings",
         static_cast<double>(s.architecture_buildings.size())},
        {"water_bodies", static_cast<double>(s.water_bodies.size())},
        {"crew_tasks", static_cast<double>(s.teamwork.tasks.size())},
    };
}

std::vector<std::string> audit_issues(Scene& s, const json& op,
                                      GoldenModel** golden_out) {
    std::vector<std::string> issues;
    auto cur = measure(s);
    ScoreParts p = score_of(cur);
    double threshold = num(op, "threshold", 0.7);
    std::string err;
    GoldenModel* g = need_golden(s, op, err);
    if (golden_out) *golden_out = g;
    if (!g) {
        issues.push_back("no_golden_baseline");
    } else {
        auto rows = compare(s, *g, cur);
        if (unwaived_drift(rows) > 0) issues.push_back("unwaived_drift");
        if (!budget_violations(*g, cur).empty())
            issues.push_back("budget_violations");
        bool ran = false;
        for (const auto& r : s.capstone.runs)
            if (r.golden == g->name) ran = true;
        if (!ran) issues.push_back("no_quality_run_recorded");
    }
    if (p.score < threshold) issues.push_back("score_below_threshold");
    if (cur["duplicate_names"] > 0) issues.push_back("duplicate_names");
    if (cur["orphan_meshes"] > 0) issues.push_back("orphan_meshes");
    if (cur["degenerate_faces"] > 0) issues.push_back("degenerate_faces");
    if (cur["nonmanifold_edges"] > 0)
        issues.push_back("nonmanifold_edges");
    for (const auto& w : s.capstone.waivers)
        if (s.capstone.tick > w.expires_tick) {
            issues.push_back("expired_waivers");
            break;
        }
    return issues;
}

int dedupe_names(Scene& s) {
    std::map<std::string, int> seen;
    int renamed = 0;
    for (auto& n : s.nodes) {
        int k = ++seen[n.name];
        if (k > 1) {
            std::string base = n.name;
            std::string cand = base + "." + std::to_string(k - 1);
            while (seen.count(cand)) cand += ".1";
            seen[cand] = 1;
            n.name = cand;
            renamed++;
        }
    }
    return renamed;
}
int prune_orphans(Scene& s) {
    std::set<int> referenced;
    for (const auto& n : s.nodes)
        if (n.type == NodeType::Mesh && n.mesh >= 0)
            referenced.insert(n.mesh);
    std::map<int, int> remap;
    std::vector<Mesh> kept;
    for (size_t i = 0; i < s.meshes.size(); ++i) {
        if (referenced.count(static_cast<int>(i))) {
            remap[static_cast<int>(i)] = static_cast<int>(kept.size());
            kept.push_back(std::move(s.meshes[i]));
        }
    }
    int removed = static_cast<int>(s.meshes.size() - kept.size());
    s.meshes = std::move(kept);
    for (auto& n : s.nodes) {
        auto it = remap.find(n.mesh);
        if (it != remap.end()) n.mesh = it->second;
    }
    return removed;
}
int assign_materials(Scene& s) {
    if (s.materials.empty()) return -1;
    int assigned = 0;
    for (auto& n : s.nodes)
        if (n.type == NodeType::Mesh && n.material < 0) {
            n.material = 0;
            assigned++;
        }
    return assigned;
}

}  // namespace

nlohmann::json capstone_to_json(const CapstoneState& st) {
    json j;
    j["tick"] = st.tick;
    j["goldens"] = json::array();
    for (const auto& g : st.goldens) {
        json gj = {{"name", g.name},
                   {"created_by", g.created_by},
                   {"note", g.note},
                   {"metrics", metrics_json(g.metrics)},
                   {"score_at_pin", g.score_at_pin},
                   {"version", g.version},
                   {"pinned_tick", g.pinned_tick}};
        gj["tolerances"] = metrics_json(g.tolerances);
        gj["budgets"] = metrics_json(g.budgets);
        gj["budget_dir"] = json::object();
        for (const auto& kv : g.budget_dir)
            gj["budget_dir"][kv.first] = kv.second;
        j["goldens"].push_back(gj);
    }
    j["runs"] = json::array();
    for (const auto& r : st.runs)
        j["runs"].push_back({{"golden", r.golden},
                             {"tick", r.tick},
                             {"score", r.score},
                             {"drift_count", r.drift_count},
                             {"verdict", r.verdict}});
    j["waivers"] = json::array();
    for (const auto& w : st.waivers)
        j["waivers"].push_back({{"golden", w.golden},
                                {"metric", w.metric},
                                {"reason", w.reason},
                                {"granted_by", w.granted_by},
                                {"granted_tick", w.granted_tick},
                                {"expires_tick", w.expires_tick}});
    j["releases"] = json::array();
    for (const auto& r : st.releases)
        j["releases"].push_back({{"name", r.name},
                                 {"golden", r.golden},
                                 {"tick", r.tick},
                                 {"score", r.score},
                                 {"verdict", r.verdict},
                                 {"blockers", r.blockers}});
    return j;
}

void capstone_from_json(const nlohmann::json& j, CapstoneState& st) {
    st = CapstoneState{};
    if (!j.is_object()) return;
    if (j.contains("tick") && j["tick"].is_number())
        st.tick = j["tick"].get<long>();
    auto read_map = [](const json& src, std::map<std::string, double>& dst) {
        if (!src.is_object()) return;
        for (auto it = src.begin(); it != src.end(); ++it)
            if (it.value().is_number() && known_metric(it.key()))
                dst[it.key()] = it.value().get<double>();
    };
    if (j.contains("goldens") && j["goldens"].is_array())
        for (const auto& gj : j["goldens"]) {
            if (!gj.is_object() || !gj.contains("name")) continue;
            GoldenModel g;
            g.name = gj.value("name", "");
            g.created_by = gj.value("created_by", "");
            g.note = gj.value("note", "");
            if (gj.contains("metrics")) read_map(gj["metrics"], g.metrics);
            if (gj.contains("tolerances"))
                read_map(gj["tolerances"], g.tolerances);
            if (gj.contains("budgets")) read_map(gj["budgets"], g.budgets);
            if (gj.contains("budget_dir") && gj["budget_dir"].is_object())
                for (auto it = gj["budget_dir"].begin();
                     it != gj["budget_dir"].end(); ++it)
                    if (it.value().is_string())
                        g.budget_dir[it.key()] =
                            it.value().get<std::string>();
            g.score_at_pin = gj.value("score_at_pin", 0.0);
            g.version = gj.value("version", 1);
            g.pinned_tick = gj.value("pinned_tick", 0L);
            if (!g.name.empty()) st.goldens.push_back(g);
        }
    if (j.contains("runs") && j["runs"].is_array())
        for (const auto& rj : j["runs"]) {
            if (!rj.is_object()) continue;
            QualityRun r;
            r.golden = rj.value("golden", "");
            r.tick = rj.value("tick", 0L);
            r.score = rj.value("score", 0.0);
            r.drift_count = rj.value("drift_count", 0);
            r.verdict = rj.value("verdict", "");
            st.runs.push_back(r);
        }
    if (j.contains("waivers") && j["waivers"].is_array())
        for (const auto& wj : j["waivers"]) {
            if (!wj.is_object()) continue;
            QualityWaiver w;
            w.golden = wj.value("golden", "");
            w.metric = wj.value("metric", "");
            w.reason = wj.value("reason", "");
            w.granted_by = wj.value("granted_by", "");
            w.granted_tick = wj.value("granted_tick", 0L);
            w.expires_tick = wj.value("expires_tick", 0L);
            st.waivers.push_back(w);
        }
    if (j.contains("releases") && j["releases"].is_array())
        for (const auto& rj : j["releases"]) {
            if (!rj.is_object()) continue;
            ReleaseCandidate r;
            r.name = rj.value("name", "");
            r.golden = rj.value("golden", "");
            r.tick = rj.value("tick", 0L);
            r.score = rj.value("score", 0.0);
            r.verdict = rj.value("verdict", "");
            r.blockers = rj.value("blockers", 0);
            st.releases.push_back(r);
        }
}

// ---- read-only ----

CapstoneResult golden_list_op(Scene& s, const json&) {
    json a = json::array();
    for (const auto& g : s.capstone.goldens)
        a.push_back({{"name", g.name},
                     {"version", g.version},
                     {"metrics", static_cast<int>(g.metrics.size())},
                     {"score_at_pin", g.score_at_pin},
                     {"pinned_tick", g.pinned_tick}});
    return ok({{"goldens", a},
               {"count", static_cast<int>(s.capstone.goldens.size())},
               {"tick", s.capstone.tick}});
}

CapstoneResult golden_inspect_op(Scene& s, const json& op) {
    std::string err;
    GoldenModel* g = need_golden(s, op, err);
    if (!g) return fail(err);
    json budgets = json::object();
    for (const auto& kv : g->budgets) {
        std::string dir = "max";
        auto d = g->budget_dir.find(kv.first);
        if (d != g->budget_dir.end()) dir = d->second;
        budgets[kv.first] = {{"limit", kv.second}, {"direction", dir}};
    }
    return ok({{"name", g->name},
               {"created_by", g->created_by},
               {"note", g->note},
               {"version", g->version},
               {"metrics", metrics_json(g->metrics)},
               {"tolerances", metrics_json(g->tolerances)},
               {"budgets", budgets},
               {"score_at_pin", g->score_at_pin},
               {"pinned_tick", g->pinned_tick},
               {"age_ticks", s.capstone.tick - g->pinned_tick}});
}

CapstoneResult golden_compare_report_op(Scene& s, const json& op) {
    std::string err;
    GoldenModel* g = need_golden(s, op, err);
    if (!g) return fail(err);
    auto cur = measure(s);
    auto rows = compare(s, *g, cur);
    int drifted = 0;
    for (const auto& r : rows)
        if (r.drifted) drifted++;
    return ok({{"golden", g->name},
               {"version", g->version},
               {"metrics_compared", static_cast<int>(rows.size())},
               {"drifted", drifted},
               {"unwaived_drift", unwaived_drift(rows)},
               {"within_tolerance", unwaived_drift(rows) == 0},
               {"rows", drift_json(rows, false)}});
}

CapstoneResult golden_drift_report_op(Scene& s, const json& op) {
    std::string err;
    GoldenModel* g = need_golden(s, op, err);
    if (!g) return fail(err);
    auto cur = measure(s);
    auto rows = compare(s, *g, cur);
    std::vector<std::string> names;
    double worst = 0;
    std::string worst_metric;
    for (const auto& r : rows)
        if (r.drifted && !r.waived) {
            names.push_back(r.metric);
            double sev = r.allowed > 0
                             ? std::fabs(r.delta) / r.allowed : 0;
            if (sev > worst) { worst = sev; worst_metric = r.metric; }
        }
    return ok({{"golden", g->name},
               {"drifted_metrics", str_array(names)},
               {"unwaived_drift", unwaived_drift(rows)},
               {"worst_metric", worst_metric},
               {"worst_severity", worst},
               {"rows", drift_json(rows, true)}});
}

CapstoneResult quality_score_report_op(Scene& s, const json&) {
    auto cur = measure(s);
    ScoreParts p = score_of(cur);
    json d = score_json(p);
    d["metrics"] = metrics_json(cur);
    return ok(d);
}

CapstoneResult quality_family_rollup_report_op(Scene& s, const json&) {
    auto fam = families(s);
    json a = json::array();
    int present = 0;
    for (const auto& kv : fam) {
        if (kv.second > 0) present++;
        a.push_back({{"family", kv.first},
                     {"count", kv.second},
                     {"present", kv.second > 0}});
    }
    auto cur = measure(s);
    return ok({{"families", a},
               {"families_present", present},
               {"families_known", static_cast<int>(fam.size())},
               {"coverage", fam.empty() ? 0.0
                                        : static_cast<double>(present) /
                                              fam.size()},
               {"score", score_of(cur).score}});
}

CapstoneResult quality_trend_report_op(Scene& s, const json& op) {
    std::string name = golden_name_of(op);
    std::vector<const QualityRun*> runs;
    for (const auto& r : s.capstone.runs)
        if (name.empty() || r.golden == name) runs.push_back(&r);
    json a = json::array();
    for (const auto* r : runs)
        a.push_back({{"golden", r->golden},
                     {"tick", r->tick},
                     {"score", r->score},
                     {"drift_count", r->drift_count},
                     {"verdict", r->verdict}});
    double first = runs.empty() ? 0 : runs.front()->score;
    double last = runs.empty() ? 0 : runs.back()->score;
    double slope = 0;
    if (runs.size() >= 2) {
        double n = runs.size(), sx = 0, sy = 0, sxx = 0, sxy = 0;
        for (size_t i = 0; i < runs.size(); ++i) {
            sx += i; sy += runs[i]->score;
            sxx += static_cast<double>(i * i);
            sxy += static_cast<double>(i) * runs[i]->score;
        }
        double den = n * sxx - sx * sx;
        if (den != 0) slope = (n * sxy - sx * sy) / den;
    }
    std::string direction = runs.size() < 2 ? "insufficient_runs"
        : slope > 0.001 ? "improving"
        : slope < -0.001 ? "regressing" : "flat";
    return ok({{"runs", a},
               {"run_count", static_cast<int>(runs.size())},
               {"first_score", first},
               {"last_score", last},
               {"delta", last - first},
               {"slope_per_run", slope},
               {"direction", direction}});
}

CapstoneResult quality_regression_report_op(Scene& s, const json& op) {
    std::string err;
    GoldenModel* g = need_golden(s, op, err);
    if (!g) return fail(err);
    auto cur = measure(s);
    double score = score_of(cur).score;
    auto rows = compare(s, *g, cur);
    const QualityRun* prev = nullptr;
    for (const auto& r : s.capstone.runs)
        if (r.golden == g->name) prev = &r;
    double prev_score = prev ? prev->score : g->score_at_pin;
    return ok({{"golden", g->name},
               {"current_score", score},
               {"previous_score", prev_score},
               {"score_delta", score - prev_score},
               {"regressed", score < prev_score - 0.001 ||
                                 unwaived_drift(rows) > 0},
               {"unwaived_drift", unwaived_drift(rows)},
               {"drifted_metrics", drift_json(rows, true)}});
}

CapstoneResult quality_budget_report_op(Scene& s, const json& op) {
    std::string err;
    GoldenModel* g = need_golden(s, op, err);
    if (!g) return fail(err);
    auto cur = measure(s);
    auto viol = budget_violations(*g, cur);
    json a = json::array();
    for (const auto& kv : g->budgets) {
        std::string dir = "max";
        auto d = g->budget_dir.find(kv.first);
        if (d != g->budget_dir.end()) dir = d->second;
        double v = cur.count(kv.first) ? cur[kv.first] : 0;
        a.push_back({{"metric", kv.first},
                     {"limit", kv.second},
                     {"direction", dir},
                     {"current", v},
                     {"headroom", dir == "max" ? kv.second - v
                                               : v - kv.second},
                     {"violated", std::find(viol.begin(), viol.end(),
                                            kv.first) != viol.end()}});
    }
    return ok({{"golden", g->name},
               {"budgets", a},
               {"violations", str_array(viol)},
               {"within_budget", viol.empty()}});
}

CapstoneResult release_readiness_report_op(Scene& s, const json& op) {
    GoldenModel* g = nullptr;
    auto issues = audit_issues(s, op, &g);
    auto cur = measure(s);
    return ok({{"golden", g ? g->name : ""},
               {"verdict", issues.empty() ? "ready" : "blocked"},
               {"blockers", str_array(issues)},
               {"blocker_count", static_cast<int>(issues.size())},
               {"score", score_of(cur).score},
               {"threshold", num(op, "threshold", 0.7)}});
}

CapstoneResult quality_coverage_report_op(Scene& s, const json&) {
    auto fam = families(s);
    std::vector<std::string> present, absent;
    for (const auto& kv : fam)
        (kv.second > 0 ? present : absent).push_back(kv.first);
    return ok({{"present", str_array(present)},
               {"absent", str_array(absent)},
               {"coverage", fam.empty() ? 0.0
                                        : static_cast<double>(
                                              present.size()) /
                                              fam.size()}});
}

CapstoneResult golden_staleness_report_op(Scene& s, const json& op) {
    std::string err;
    GoldenModel* g = need_golden(s, op, err);
    if (!g) return fail(err);
    auto cur = measure(s);
    auto rows = compare(s, *g, cur);
    long age = s.capstone.tick - g->pinned_tick;
    long max_age = static_cast<long>(num(op, "max_age_ticks", 500));
    return ok({{"golden", g->name},
               {"version", g->version},
               {"age_ticks", age},
               {"max_age_ticks", max_age},
               {"stale", age > max_age || unwaived_drift(rows) > 0},
               {"unwaived_drift", unwaived_drift(rows)}});
}

CapstoneResult quality_waiver_report_op(Scene& s, const json&) {
    json a = json::array();
    int active = 0, expired = 0;
    for (const auto& w : s.capstone.waivers) {
        bool act = s.capstone.tick <= w.expires_tick;
        act ? active++ : expired++;
        a.push_back({{"golden", w.golden},
                     {"metric", w.metric},
                     {"reason", w.reason},
                     {"granted_by", w.granted_by},
                     {"granted_tick", w.granted_tick},
                     {"expires_tick", w.expires_tick},
                     {"active", act}});
    }
    return ok({{"waivers", a}, {"active", active}, {"expired", expired},
               {"tick", s.capstone.tick}});
}

CapstoneResult quality_outlier_report_op(Scene& s, const json& op) {
    double ratio_limit = num(op, "ratio", 3.0);
    std::vector<double> face_counts;
    for (const auto& m : s.meshes)
        face_counts.push_back(static_cast<double>(m.faces.size()));
    double median = 0;
    if (!face_counts.empty()) {
        auto sorted = face_counts;
        std::sort(sorted.begin(), sorted.end());
        median = sorted[sorted.size() / 2];
    }
    json a = json::array();
    for (const auto& m : s.meshes) {
        double f = static_cast<double>(m.faces.size());
        double ratio = median > 0 ? f / median : 0;
        if (median > 0 && (ratio > ratio_limit || ratio < 1.0 / ratio_limit))
            a.push_back({{"mesh", m.name},
                         {"faces", f},
                         {"median_faces", median},
                         {"ratio", ratio}});
    }
    double smin = 0, smax = 0;
    bool first = true;
    for (const auto& n : s.nodes) {
        double sc = std::max({std::fabs(n.scale.x), std::fabs(n.scale.y),
                              std::fabs(n.scale.z)});
        if (first) { smin = smax = sc; first = false; }
        smin = std::min(smin, sc);
        smax = std::max(smax, sc);
    }
    return ok({{"mesh_outliers", a},
               {"outlier_count", static_cast<int>(a.size())},
               {"median_faces", median},
               {"scale_min", smin},
               {"scale_max", smax},
               {"scale_ratio", smin > 0 ? smax / smin : 0.0}});
}

CapstoneResult quality_consistency_report_op(Scene& s, const json&) {
    std::map<std::string, int> name_count;
    std::vector<std::string> unmaterialed, empty_nodes;
    for (const auto& n : s.nodes) {
        name_count[n.name]++;
        if (n.type == NodeType::Mesh && n.material < 0)
            unmaterialed.push_back(n.name);
        if (n.type == NodeType::Empty) empty_nodes.push_back(n.name);
    }
    std::vector<std::string> dups;
    for (const auto& kv : name_count)
        if (kv.second > 1) dups.push_back(kv.first);
    auto cur = measure(s);
    return ok({{"duplicate_names", str_array(dups)},
               {"unmaterialed_nodes", str_array(unmaterialed)},
               {"empty_nodes", str_array(empty_nodes)},
               {"orphan_meshes", cur["orphan_meshes"]},
               {"consistent", dups.empty() && unmaterialed.empty() &&
                                  cur["orphan_meshes"] == 0}});
}

CapstoneResult quality_evidence_report_op(Scene& s, const json&) {
    bool has_golden = !s.capstone.goldens.empty();
    bool has_run = !s.capstone.runs.empty();
    bool has_release = !s.capstone.releases.empty();
    bool waivers_reasoned = true;
    for (const auto& w : s.capstone.waivers)
        if (w.reason.empty()) waivers_reasoned = false;
    int have = (has_golden ? 1 : 0) + (has_run ? 1 : 0) +
               (has_release ? 1 : 0) + (waivers_reasoned ? 1 : 0);
    return ok({{"goldens", static_cast<int>(s.capstone.goldens.size())},
               {"runs", static_cast<int>(s.capstone.runs.size())},
               {"waivers", static_cast<int>(s.capstone.waivers.size())},
               {"releases",
                static_cast<int>(s.capstone.releases.size())},
               {"has_golden", has_golden},
               {"has_run", has_run},
               {"has_release_candidate", has_release},
               {"waivers_reasoned", waivers_reasoned},
               {"completeness", have / 4.0}});
}

CapstoneResult capstone_audit_op(Scene& s, const json& op) {
    GoldenModel* g = nullptr;
    auto issues = audit_issues(s, op, &g);
    auto cur = measure(s);
    return ok({{"golden", g ? g->name : ""},
               {"issues", str_array(issues)},
               {"issue_count", static_cast<int>(issues.size())},
               {"clean", issues.empty()},
               {"score", score_of(cur).score}});
}

CapstoneResult capstone_gate_op(Scene& s, const json& op) {
    GoldenModel* g = nullptr;
    auto issues = audit_issues(s, op, &g);
    auto cur = measure(s);
    double score = score_of(cur).score;
    double gate = clampd(score - 0.1 * issues.size(), 0, 1);
    return ok({{"golden", g ? g->name : ""},
               {"pass", issues.empty()},
               {"gate_score", gate},
               {"score", score},
               {"issues", str_array(issues)}});
}

// ---- mutating ----

CapstoneResult golden_declare_op(Scene& s, const json& op) {
    std::string name = golden_name_of(op);
    if (name.empty()) return fail("name the golden model (name=...)");
    if (find_golden(s, name))
        return fail("golden model '" + name + "' already exists");
    double tol = num(op, "tolerance", 0.05);
    if (tol < 0 || tol > 1)
        return fail("tolerance must be within 0..1");
    s.capstone.tick++;
    GoldenModel g;
    g.name = name;
    g.created_by = str(op, "created_by", str(op, "agent"));
    g.note = str(op, "note");
    g.metrics = measure(s);
    for (const auto& kv : g.metrics) g.tolerances[kv.first] = tol;
    g.score_at_pin = score_of(g.metrics).score;
    g.pinned_tick = s.capstone.tick;
    s.capstone.goldens.push_back(g);
    return ok({{"name", name},
               {"version", 1},
               {"metrics_pinned", static_cast<int>(g.metrics.size())},
               {"score_at_pin", g.score_at_pin},
               {"tolerance", tol},
               {"metrics", metrics_json(g.metrics)}});
}

CapstoneResult golden_declare_from_metrics_op(Scene& s, const json& op) {
    std::string name = golden_name_of(op);
    if (name.empty()) return fail("name the golden model (name=...)");
    if (find_golden(s, name))
        return fail("golden model '" + name + "' already exists");
    if (!op.contains("metrics") || !op["metrics"].is_object() ||
        op["metrics"].empty())
        return fail("metrics object required (declared baseline)");
    double tol = num(op, "tolerance", 0.05);
    if (tol < 0 || tol > 1)
        return fail("tolerance must be within 0..1");
    GoldenModel g;
    g.name = name;
    g.created_by = str(op, "created_by", str(op, "agent"));
    g.note = str(op, "note", "declared baseline");
    for (auto it = op["metrics"].begin(); it != op["metrics"].end();
         ++it) {
        if (!known_metric(it.key()))
            return fail("unknown metric '" + it.key() + "'");
        if (!it.value().is_number())
            return fail("metric '" + it.key() + "' must be numeric");
        g.metrics[it.key()] = it.value().get<double>();
        g.tolerances[it.key()] = tol;
    }
    s.capstone.tick++;
    // Score the declared baseline on the metrics it carries;
    // absent metrics read as zero in the stated formula.
    auto full = measure(s);
    for (auto& kv : full) kv.second = 0;
    for (const auto& kv : g.metrics) full[kv.first] = kv.second;
    g.score_at_pin = score_of(full).score;
    g.pinned_tick = s.capstone.tick;
    s.capstone.goldens.push_back(g);
    return ok({{"name", name},
               {"metrics_pinned", static_cast<int>(g.metrics.size())},
               {"score_at_pin", g.score_at_pin},
               {"declared", true}});
}

CapstoneResult golden_remove_op(Scene& s, const json& op) {
    std::string err;
    GoldenModel* g = need_golden(s, op, err);
    if (!g) return fail(err);
    std::string name = g->name;
    s.capstone.tick++;
    auto& v = s.capstone.goldens;
    v.erase(std::remove_if(v.begin(), v.end(),
                           [&](const GoldenModel& x) {
                               return x.name == name;
                           }),
            v.end());
    return ok({{"removed", name},
               {"goldens", static_cast<int>(v.size())}});
}

CapstoneResult golden_copy_op(Scene& s, const json& op) {
    std::string err;
    GoldenModel* g = need_golden(s, op, err);
    if (!g) return fail(err);
    std::string to = str(op, "to", str(op, "new_name"));
    if (to.empty()) return fail("name the copy (to=...)");
    if (find_golden(s, to))
        return fail("golden model '" + to + "' already exists");
    s.capstone.tick++;
    GoldenModel copy = *g;
    copy.name = to;
    copy.pinned_tick = s.capstone.tick;
    s.capstone.goldens.push_back(copy);
    return ok({{"copied_from", g->name}, {"name", to},
               {"version", copy.version}});
}

CapstoneResult golden_repin_op(Scene& s, const json& op) {
    std::string err;
    GoldenModel* g = need_golden(s, op, err);
    if (!g) return fail(err);
    s.capstone.tick++;
    auto before = compare(s, *g, measure(s));
    g->metrics = measure(s);
    for (const auto& kv : g->metrics)
        if (!g->tolerances.count(kv.first))
            g->tolerances[kv.first] = 0.05;
    g->score_at_pin = score_of(g->metrics).score;
    g->version++;
    g->pinned_tick = s.capstone.tick;
    return ok({{"golden", g->name},
               {"version", g->version},
               {"drift_accepted", unwaived_drift(before)},
               {"score_at_pin", g->score_at_pin}});
}

CapstoneResult golden_accept_drift_op(Scene& s, const json& op) {
    std::string err;
    GoldenModel* g = need_golden(s, op, err);
    if (!g) return fail(err);
    s.capstone.tick++;
    auto cur = measure(s);
    auto rows = compare(s, *g, cur);
    std::vector<std::string> accepted;
    for (const auto& r : rows)
        if (r.drifted) {
            g->metrics[r.metric] = r.current;
            accepted.push_back(r.metric);
        }
    if (!accepted.empty()) {
        g->version++;
        g->pinned_tick = s.capstone.tick;
        auto full = measure(s);
        g->score_at_pin = score_of(full).score;
    }
    return ok({{"golden", g->name},
               {"accepted", str_array(accepted)},
               {"accepted_count", static_cast<int>(accepted.size())},
               {"version", g->version}});
}

CapstoneResult golden_tolerance_set_op(Scene& s, const json& op) {
    std::string err;
    GoldenModel* g = need_golden(s, op, err);
    if (!g) return fail(err);
    double tol = num(op, "tolerance", -1);
    if (tol < 0 || tol > 1)
        return fail("tolerance must be within 0..1");
    std::string metric = str(op, "metric");
    if (!metric.empty() && !known_metric(metric))
        return fail("unknown metric '" + metric + "'");
    s.capstone.tick++;
    int set = 0;
    if (metric.empty()) {
        for (auto& kv : g->tolerances) { kv.second = tol; set++; }
    } else {
        g->tolerances[metric] = tol;
        set = 1;
    }
    return ok({{"golden", g->name}, {"tolerance", tol},
               {"metrics_set", set}});
}

CapstoneResult quality_budget_set_op(Scene& s, const json& op) {
    std::string err;
    GoldenModel* g = need_golden(s, op, err);
    if (!g) return fail(err);
    std::string metric = str(op, "metric");
    if (!known_metric(metric))
        return fail("unknown metric '" + metric + "'");
    if (!op.contains("limit") || !op["limit"].is_number())
        return fail("numeric limit required");
    std::string dir = str(op, "direction", "max");
    if (dir != "max" && dir != "min")
        return fail("unknown budget direction '" + dir + "'");
    s.capstone.tick++;
    g->budgets[metric] = op["limit"].get<double>();
    g->budget_dir[metric] = dir;
    auto cur = measure(s);
    return ok({{"golden", g->name},
               {"metric", metric},
               {"limit", g->budgets[metric]},
               {"direction", dir},
               {"current", cur[metric]},
               {"violated", !budget_violations(*g, cur).empty() &&
                                std::find(budget_violations(*g, cur)
                                              .begin(),
                                          budget_violations(*g, cur)
                                              .end(),
                                          metric) !=
                                    budget_violations(*g, cur).end()}});
}

CapstoneResult quality_run_record_op(Scene& s, const json& op) {
    std::string err;
    GoldenModel* g = need_golden(s, op, err);
    if (!g) return fail(err);
    s.capstone.tick++;
    auto cur = measure(s);
    double score = score_of(cur).score;
    auto rows = compare(s, *g, cur);
    int drift = unwaived_drift(rows);
    double threshold = num(op, "threshold", 0.7);
    QualityRun r;
    r.golden = g->name;
    r.tick = s.capstone.tick;
    r.score = score;
    r.drift_count = drift;
    r.verdict = (drift == 0 && score >= threshold) ? "pass" : "fail";
    s.capstone.runs.push_back(r);
    return ok({{"golden", r.golden},
               {"tick", r.tick},
               {"score", score},
               {"drift_count", drift},
               {"verdict", r.verdict},
               {"runs", static_cast<int>(s.capstone.runs.size())}});
}

CapstoneResult quality_waiver_grant_op(Scene& s, const json& op) {
    std::string err;
    GoldenModel* g = need_golden(s, op, err);
    if (!g) return fail(err);
    std::string metric = str(op, "metric");
    if (!known_metric(metric))
        return fail("unknown metric '" + metric + "'");
    std::string reason = str(op, "reason");
    if (reason.empty())
        return fail("waiver requires a reason (reason=...)");
    long ttl = static_cast<long>(num(op, "ttl_ticks", 100));
    if (ttl < 0) return fail("ttl_ticks must be >= 0");
    s.capstone.tick++;
    QualityWaiver w;
    w.golden = g->name;
    w.metric = metric;
    w.reason = reason;
    w.granted_by = str(op, "granted_by", str(op, "agent"));
    w.granted_tick = s.capstone.tick;
    w.expires_tick = s.capstone.tick + ttl;
    s.capstone.waivers.push_back(w);
    return ok({{"golden", w.golden},
               {"metric", metric},
               {"expires_tick", w.expires_tick},
               {"active", true}});
}

CapstoneResult quality_waiver_revoke_op(Scene& s, const json& op) {
    std::string err;
    GoldenModel* g = need_golden(s, op, err);
    if (!g) return fail(err);
    std::string metric = str(op, "metric");
    auto& v = s.capstone.waivers;
    size_t before = v.size();
    v.erase(std::remove_if(v.begin(), v.end(),
                           [&](const QualityWaiver& w) {
                               return w.golden == g->name &&
                                      (metric.empty() ||
                                       w.metric == metric);
                           }),
            v.end());
    if (v.size() == before)
        return fail("no waiver to revoke for golden '" + g->name + "'" +
                    (metric.empty() ? "" : " metric '" + metric + "'"));
    s.capstone.tick++;
    return ok({{"golden", g->name},
               {"revoked", static_cast<int>(before - v.size())}});
}

CapstoneResult release_candidate_declare_op(Scene& s, const json& op) {
    std::string name = str(op, "release", str(op, "candidate"));
    if (name.empty() && op.contains("name") &&
        golden_name_of(op) != str(op, "name"))
        name = str(op, "name");
    if (name.empty()) name = str(op, "name");
    // name= is the candidate when golden= names the baseline;
    // with only name= and one golden, name is the candidate.
    std::string err;
    json gop = op;
    if (!op.contains("golden") && s.capstone.goldens.size() == 1)
        gop.erase("name");
    GoldenModel* g = need_golden(s, gop, err);
    if (!g) return fail(err);
    if (name.empty() || name == g->name)
        return fail("name the release candidate (release=...)");
    for (const auto& r : s.capstone.releases)
        if (r.name == name)
            return fail("release candidate '" + name +
                        "' already exists");
    s.capstone.tick++;
    auto issues = audit_issues(s, gop, nullptr);
    ReleaseCandidate r;
    r.name = name;
    r.golden = g->name;
    r.tick = s.capstone.tick;
    r.score = score_of(measure(s)).score;
    r.blockers = static_cast<int>(issues.size());
    r.verdict = issues.empty() ? "ready" : "blocked";
    s.capstone.releases.push_back(r);
    return ok({{"release", r.name},
               {"golden", r.golden},
               {"verdict", r.verdict},
               {"blockers", str_array(issues)},
               {"score", r.score}});
}

CapstoneResult quality_name_repair_op(Scene& s, const json&) {
    s.capstone.tick++;
    double before = measure(s)["duplicate_names"];
    int renamed = dedupe_names(s);
    return ok({{"renamed", renamed},
               {"duplicate_names_before", before},
               {"duplicate_names_after",
                measure(s)["duplicate_names"]}});
}

CapstoneResult quality_orphan_prune_op(Scene& s, const json&) {
    s.capstone.tick++;
    double before = measure(s)["orphan_meshes"];
    int removed = prune_orphans(s);
    return ok({{"pruned", removed},
               {"orphan_meshes_before", before},
               {"orphan_meshes_after", measure(s)["orphan_meshes"]},
               {"meshes", static_cast<int>(s.meshes.size())}});
}

CapstoneResult quality_material_repair_op(Scene& s, const json&) {
    if (s.materials.empty())
        return fail("no material exists to assign");
    s.capstone.tick++;
    double before = measure(s)["unmaterialed_frac"];
    int assigned = assign_materials(s);
    return ok({{"assigned", assigned},
               {"material", s.materials.front().name},
               {"unmaterialed_frac_before", before},
               {"unmaterialed_frac_after",
                measure(s)["unmaterialed_frac"]}});
}

CapstoneResult capstone_repair_pass_op(Scene& s, const json& op) {
    s.capstone.tick++;
    auto before_m = measure(s);
    double score_before = score_of(before_m).score;
    int renamed = dedupe_names(s);
    int pruned = prune_orphans(s);
    int assigned = assign_materials(s);
    if (assigned < 0) assigned = 0;
    auto after_m = measure(s);
    double score_after = score_of(after_m).score;
    GoldenModel* g = nullptr;
    auto issues = audit_issues(s, op, &g);
    return ok({{"renamed", renamed},
               {"orphans_pruned", pruned},
               {"materials_assigned", assigned},
               {"score_before", score_before},
               {"score_after", score_after},
               {"duplicate_names_after", after_m["duplicate_names"]},
               {"orphan_meshes_after", after_m["orphan_meshes"]},
               {"unmaterialed_frac_after",
                after_m["unmaterialed_frac"]},
               {"remaining_issues", str_array(issues)}});
}

}  // namespace kiln
