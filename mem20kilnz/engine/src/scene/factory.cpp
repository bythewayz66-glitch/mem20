// P17 slice 1 — the brief-to-catalogue factory loop.
//
// The factory drives the real ops through the real dispatcher
// (apply_op), the same way Family L's pipeline graph and Family J's
// cross-tool chains do: intent_compile, gen_seed_search,
// verify_render_critique, verify_conform, gen_degradation_report,
// gate_validate, gen_quarantine_class, mem_catalog, mem_braid,
// prov_stamp, mem_release_bundle, mem_quota, gen_hardware_preflight,
// gen_licence_gate, gen_worker_dispatch, gen_cost_estimate,
// gen_camera_path, gen_novelview_video and gen_stage_lineage. No
// stage is re-implemented here; the factory is the loop that runs
// them in order, records every stage's verdict on the request, and
// feeds the measured outcome back into kilnz_ground.
//
// Atomicity discipline (same as Family L's apply_atomic and Family
// J's mem_apply_plan_atomic): the build stages run with the journal
// suppressed and the scene snapshotted, so a hard failure restores
// the pre-run scene and the request is marked failed instead of
// leaving a half-built asset. The whole run is journal-suppressed:
// the wrapper's own journal entry is the record of the batch, and
// journaling the inners as well would make a replay apply them
// twice. Inner undo entries are trimmed on every exit path, so one
// factory run is one undo step. A failed GATE is not a hard
// failure: the built asset stays in the scene, quarantined, and the
// request is marked quarantined with the gate findings named.

#include "factory.hpp"

#include "../ops/ops.hpp"
#include "intent.hpp"
#include "scene.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <fstream>
#include <set>

namespace kiln {
namespace {

// ---------------------------------------------------------------------------
// Small helpers (same file-local pattern as the sibling modules)
// ---------------------------------------------------------------------------

std::string fstr(const nlohmann::json& j, const char* key, const std::string& def = "") {
    return j.contains(key) && j[key].is_string() ? j[key].get<std::string>() : def;
}

double fnum(const nlohmann::json& j, const char* key, double def = 0.0) {
    return j.contains(key) && j[key].is_number() ? j[key].get<double>() : def;
}

int fint(const nlohmann::json& j, const char* key, int def = 0) {
    if (j.contains(key) && j[key].is_number_integer()) return j[key].get<int>();
    if (j.contains(key) && j[key].is_number_unsigned())
        return static_cast<int>(j[key].get<unsigned>());
    return def;
}

bool fbool(const nlohmann::json& j, const char* key, bool def = false) {
    return j.contains(key) && j[key].is_boolean() ? j[key].get<bool>() : def;
}

bool fhas(const nlohmann::json& j, const char* key) { return j.contains(key); }

FactoryResult fail_result(const std::string& message) {
    FactoryResult r;
    r.ok = false;
    r.message = message;
    return r;
}

FactoryResult ok_result(const std::string& message, nlohmann::json data) {
    FactoryResult r;
    r.ok = true;
    r.message = message;
    r.data = std::move(data);
    return r;
}

int next_seq(FactoryState& f) { return ++f.seq; }

int mesh_triangle_count(const Mesh& m) {
    int tris = 0;
    for (const auto& f : m.faces) tris += static_cast<int>(f.v.size()) - 2;
    return tris;
}

/// Live mesh node names, in scene order. Mesh names repeat across
/// nodes, so the node name is the identity (same rule as
/// mem_catalog's find_mesh).
std::vector<std::string> mesh_node_names(const Scene& s) {
    std::vector<std::string> out;
    for (const auto& n : s.nodes)
        if (n.type == NodeType::Mesh) out.push_back(n.name);
    return out;
}

/// Find a mesh by its live node's name. Null when the node is gone.
const Mesh* find_mesh(const Scene& s, const std::string& name) {
    for (const auto& n : s.nodes) {
        if (n.type == NodeType::Mesh && n.name == name && n.mesh >= 0 &&
            n.mesh < static_cast<int>(s.meshes.size()))
            return &s.meshes[static_cast<size_t>(n.mesh)];
    }
    return nullptr;
}

/// The gate's naming convention, replicated here so the factory can
/// fix a name before the gate ever sees it (gate.cpp's name_ok /
/// sanitize_name — PascalCase letters, digits and underscores,
/// starting with an uppercase letter). The factory does not change
/// the convention; it applies it. Changing the convention itself is
/// a kernel decision, not a factory one.
bool factory_name_ok(const std::string& name) {
    if (name.empty()) return false;
    unsigned char c0 = static_cast<unsigned char>(name[0]);
    if (c0 < 'A' || c0 > 'Z') return false;
    for (size_t i = 1; i < name.size(); ++i) {
        unsigned char c = static_cast<unsigned char>(name[i]);
        bool ok = (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
                  (c >= '0' && c <= '9') || c == '_';
        if (!ok) return false;
    }
    return true;
}

std::string factory_sanitize_name(const std::string& name) {
    std::string out;
    for (char ch : name) {
        unsigned char c = static_cast<unsigned char>(ch);
        bool ok = (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
                  (c >= '0' && c <= '9') || c == '_';
        if (ok) out.push_back(ch);
    }
    if (out.empty()) out = "Asset";
    if (out[0] >= 'a' && out[0] <= 'z') out[0] = static_cast<char>(out[0] - 'a' + 'A');
    if (out[0] < 'A' || out[0] > 'Z') out = "Asset_" + out;
    return out;
}

/// World-space bounds of one mesh node (positions through the node
/// world matrix). False when the node has no mesh or no positions.
bool node_world_bounds(const Scene& s, int node_index, double lo[3], double hi[3]) {
    const Node& n = s.nodes[node_index];
    if (n.type != NodeType::Mesh || n.mesh < 0 ||
        n.mesh >= static_cast<int>(s.meshes.size()))
        return false;
    const Mesh& m = s.meshes[static_cast<size_t>(n.mesh)];
    if (m.positions.empty()) return false;
    Mat4 w = s.world_matrix(node_index);
    bool first = true;
    for (const Vec3& p : m.positions) {
        Vec3 q = transform_point(w, p);
        if (first) {
            lo[0] = hi[0] = q.x;
            lo[1] = hi[1] = q.y;
            lo[2] = hi[2] = q.z;
            first = false;
        } else {
            lo[0] = std::min(lo[0], static_cast<double>(q.x));
            hi[0] = std::max(hi[0], static_cast<double>(q.x));
            lo[1] = std::min(lo[1], static_cast<double>(q.y));
            hi[1] = std::max(hi[1], static_cast<double>(q.y));
            lo[2] = std::min(lo[2], static_cast<double>(q.z));
            hi[2] = std::max(hi[2], static_cast<double>(q.z));
        }
    }
    return true;
}

bool aabbs_overlap(const double alo[3], const double ahi[3], const double blo[3],
                   const double bhi[3], double gap) {
    for (int a = 0; a < 3; ++a)
        if (alo[a] - gap > bhi[a] || blo[a] - gap > ahi[a]) return false;
    return true;
}

/// Per-request placement: lay a freshly built group out on a grid
/// so successive requests in one shared scene do not land on each
/// other and get quarantined for interpenetration. The grid step
/// comes from the group's own world bounds plus a 1 m margin, so a
/// big asset gets big cells and a small asset gets small ones.
/// Cells are tried row-major (4 columns, up to 64 rows) and the
/// first cell whose shifted group bounds clear every other mesh
/// node's world bounds wins; when no cell is free the group is
/// placed right of everything in the scene, which always clears
/// because nothing extends past the scene's max x. Deterministic:
/// the same scene state always yields the same cell. Returns the
/// offset, the cell, and whether the fallback was used.
struct Placement {
    double offset[3] = {0, 0, 0};
    int col = 0;
    int row = 0;
    bool fallback = false;
};

Placement place_group(const Scene& s, const std::vector<int>& group_nodes) {
    Placement out;
    double glo[3] = {0, 0, 0}, ghi[3] = {0, 0, 0};
    bool have_group = false;
    for (int ni : group_nodes) {
        double lo[3], hi[3];
        if (!node_world_bounds(s, ni, lo, hi)) continue;
        if (!have_group) {
            for (int a = 0; a < 3; ++a) {
                glo[a] = lo[a];
                ghi[a] = hi[a];
            }
            have_group = true;
        } else {
            for (int a = 0; a < 3; ++a) {
                glo[a] = std::min(glo[a], lo[a]);
                ghi[a] = std::max(ghi[a], hi[a]);
            }
        }
    }
    if (!have_group) return out;
    std::set<int> group_set(group_nodes.begin(), group_nodes.end());
    std::vector<std::array<double, 6>> others;
    double scene_max_x = glo[0];
    for (int i = 0; i < static_cast<int>(s.nodes.size()); ++i) {
        if (group_set.count(i)) continue;
        double lo[3], hi[3];
        if (!node_world_bounds(s, i, lo, hi)) continue;
        others.push_back({lo[0], lo[1], lo[2], hi[0], hi[1], hi[2]});
        scene_max_x = std::max(scene_max_x, hi[0]);
    }
    const double step_x = std::max(1.0, (ghi[0] - glo[0]) + 1.0);
    const double step_z = std::max(1.0, (ghi[2] - glo[2]) + 1.0);
    const double gap = 0.02;
    for (int row = 0; row < 64; ++row) {
        for (int col = 0; col < 4; ++col) {
            const double ox = col * step_x;
            const double oz = row * step_z;
            const double clo[3] = {glo[0] + ox, glo[1], glo[2] + oz};
            const double chi[3] = {ghi[0] + ox, ghi[1], ghi[2] + oz};
            bool clear = true;
            for (const auto& o : others) {
                if (aabbs_overlap(clo, chi, &o[0], &o[3], gap)) {
                    clear = false;
                    break;
                }
            }
            if (clear) {
                out.offset[0] = ox;
                out.offset[1] = 0;
                out.offset[2] = oz;
                out.col = col;
                out.row = row;
                return out;
            }
        }
    }
    out.offset[0] = (scene_max_x + 1.0) - glo[0];
    out.offset[1] = 0;
    out.offset[2] = 0;
    out.fallback = true;
    return out;
}

/// While non-zero, apply_op does not append journal entries. The
/// factory's own journal entry is the record of the whole run; the
/// inners are leaves of that batch, not standalone entries.
struct JournalSuppress {
    explicit JournalSuppress(Document& d) : doc(d) { ++doc.journal_suppress; }
    ~JournalSuppress() { --doc.journal_suppress; }
    Document& doc;
};

/// The target engines the factory knows how to validate for. A
/// fixed documented table, not a guess: gate_preflight and
/// gate_import_sim use the same engine names.
bool known_engine(const std::string& e) {
    static const std::set<std::string> kEngines = {"godot", "unity", "blender", "unreal",
                                                   "generic"};
    return kEngines.count(e) > 0;
}

/// Shape words of a brief's spec clauses, in clause order.
std::vector<std::string> spec_shape_words(const nlohmann::json& spec) {
    std::vector<std::string> out;
    if (!spec.contains("clauses") || !spec["clauses"].is_array()) return out;
    for (const auto& c : spec["clauses"]) {
        if (!c.is_object()) continue;
        if (c.value("kind", std::string("")) != "object") continue;
        if (c.contains("shape") && c["shape"].is_string())
            out.push_back(c["shape"].get<std::string>());
    }
    return out;
}

/// Ensure the ground record exists with zeroed aggregates.
void ensure_ground(FactoryState& f) {
    if (!f.ground.is_object()) f.ground = nlohmann::json::object();
    if (!f.ground.contains("builds")) f.ground["builds"] = 0;
    if (!f.ground.contains("sum_fidelity")) f.ground["sum_fidelity"] = 0.0;
    if (!f.ground.contains("sum_divergence")) f.ground["sum_divergence"] = 0.0;
    if (!f.ground.contains("gate_passes")) f.ground["gate_passes"] = 0;
    if (!f.ground.contains("game_tests")) f.ground["game_tests"] = 0;
    if (!f.ground.contains("game_passes")) f.ground["game_passes"] = 0;
    if (!f.ground.contains("by_shape")) f.ground["by_shape"] = nlohmann::json::object();
}

void ensure_shape_ground(nlohmann::json& by_shape, const std::string& word) {
    if (!by_shape.contains(word))
        by_shape[word] = {{"builds", 0},
                          {"sum_fidelity", 0.0},
                          {"sum_divergence", 0.0},
                          {"gate_passes", 0},
                          {"game_tests", 0},
                          {"game_passes", 0},
                          {"last_best_seed", nullptr},
                          {"last_fidelity", nullptr}};
}

/// Ground with means computed from the stored sums. Null means
/// when there are no builds yet — never a made-up 0.0.
nlohmann::json ground_json(const FactoryState& f) {
    nlohmann::json out = nlohmann::json::object();
    const int builds = f.ground.value("builds", 0);
    out["builds"] = builds;
    out["mean_fidelity"] =
        builds > 0 ? nlohmann::json(f.ground.value("sum_fidelity", 0.0) / builds)
                   : nlohmann::json(nullptr);
    out["mean_divergence"] =
        builds > 0 ? nlohmann::json(f.ground.value("sum_divergence", 0.0) / builds)
                   : nlohmann::json(nullptr);
    out["gate_pass_rate"] =
        builds > 0 ? nlohmann::json(static_cast<double>(f.ground.value("gate_passes", 0)) / builds)
                   : nlohmann::json(nullptr);
    const int game_tests = f.ground.value("game_tests", 0);
    out["game_tests"] = game_tests;
    out["game_pass_rate"] =
        game_tests > 0
            ? nlohmann::json(static_cast<double>(f.ground.value("game_passes", 0)) / game_tests)
            : nlohmann::json(nullptr);
    nlohmann::json by_shape = nlohmann::json::object();
    if (f.ground.contains("by_shape") && f.ground["by_shape"].is_object()) {
        for (auto it = f.ground["by_shape"].begin(); it != f.ground["by_shape"].end(); ++it) {
            const int b = it.value().value("builds", 0);
            nlohmann::json e = it.value();
            e["mean_fidelity"] =
                b > 0 ? nlohmann::json(it.value().value("sum_fidelity", 0.0) / b)
                      : nlohmann::json(nullptr);
            e["mean_divergence"] =
                b > 0 ? nlohmann::json(it.value().value("sum_divergence", 0.0) / b)
                      : nlohmann::json(nullptr);
            e["gate_pass_rate"] = b > 0
                                      ? nlohmann::json(static_cast<double>(
                                                           it.value().value("gate_passes", 0)) /
                                                       b)
                                      : nlohmann::json(nullptr);
            const int gt = it.value().value("game_tests", 0);
            e["game_tests"] = gt;
            e["game_pass_rate"] =
                gt > 0 ? nlohmann::json(static_cast<double>(it.value().value("game_passes", 0)) /
                                        gt)
                       : nlohmann::json(nullptr);
            by_shape[it.key()] = e;
        }
    }
    out["by_shape"] = by_shape;
    return out;
}

/// The ground adjustments for the next build of this brief, by the
/// documented rules over measured past outcomes:
/// - candidate count 8, or 12 when any shape word in the brief has
///   at least 2 past builds with mean fidelity below 0.7;
/// - candidate count 12 also when any shape word in the brief has
///   at least 2 recorded game tests with a pass rate below 0.5 —
///   the game said the asset did not play, so the next build tries
///   more candidates before shipping;
/// - seed list starts from the best seed a matching shape word ever
///   produced, then 0..count-1, deduplicated.
/// The "reasons" list names every rule that fired, so a build is
/// auditable against the ground it started from.
nlohmann::json ground_adjustments(const FactoryState& f, const std::vector<std::string>& words) {
    int count = 8;
    nlohmann::json seeds = nlohmann::json::array();
    nlohmann::json reasons = nlohmann::json::array();
    std::set<int> seen;
    if (f.ground.contains("by_shape") && f.ground["by_shape"].is_object()) {
        for (const auto& w : words) {
            if (!f.ground["by_shape"].contains(w)) continue;
            const auto& e = f.ground["by_shape"][w];
            const int b = e.value("builds", 0);
            if (b >= 2 && e.value("sum_fidelity", 0.0) / b < 0.7) {
                count = 12;
                reasons.push_back("mean fidelity " +
                                  std::to_string(e.value("sum_fidelity", 0.0) / b) + " < 0.7 for '" +
                                  w + "' over " + std::to_string(b) + " builds");
            }
            const int gt = e.value("game_tests", 0);
            if (gt >= 2 &&
                static_cast<double>(e.value("game_passes", 0)) / gt < 0.5) {
                count = 12;
                reasons.push_back("game-test pass rate " +
                                  std::to_string(static_cast<double>(
                                                     e.value("game_passes", 0)) /
                                                 gt) +
                                  " < 0.5 for '" + w + "' over " + std::to_string(gt) +
                                  " game tests");
            }
            if (e.contains("last_best_seed") && e["last_best_seed"].is_number_integer()) {
                int s = e["last_best_seed"].get<int>();
                if (!seen.count(s)) {
                    seen.insert(s);
                    seeds.push_back(s);
                }
            }
        }
    }
    for (int i = 0; static_cast<int>(seeds.size()) < count; ++i) {
        if (!seen.count(i)) {
            seen.insert(i);
            seeds.push_back(i);
        }
    }
    return {{"candidate_count", count}, {"seeds", seeds}, {"reasons", reasons}};
}

/// Record one pipeline stage on the request and in its verdicts.
void record_stage(nlohmann::json& req, FactoryState& f, const std::string& stage,
                  const std::string& verdict, const nlohmann::json& detail) {
    nlohmann::json entry = {{"stage", stage},
                            {"verdict", verdict},
                            {"detail", detail},
                            {"attempt", req.value("attempts", 0)},
                            {"tick", ++f.seq}};
    req["stages"].push_back(entry);
    req["verdicts"][stage] = detail;
}

/// Update kilnz_ground from one completed build's measured outcome.
/// Fidelity is the verify_conform score, divergence is the
/// degradation share (dropped / total spec features), gate is 1/0.
/// Every number here was measured by a real op this run.
void update_ground(FactoryState& f, const std::vector<std::string>& words, double fidelity,
                   double divergence, bool gate_pass, int best_seed) {
    ensure_ground(f);
    f.ground["builds"] = f.ground.value("builds", 0) + 1;
    f.ground["sum_fidelity"] = f.ground.value("sum_fidelity", 0.0) + fidelity;
    f.ground["sum_divergence"] = f.ground.value("sum_divergence", 0.0) + divergence;
    f.ground["gate_passes"] = f.ground.value("gate_passes", 0) + (gate_pass ? 1 : 0);
    for (const auto& w : words) {
        ensure_shape_ground(f.ground["by_shape"], w);
        auto& e = f.ground["by_shape"][w];
        e["builds"] = e.value("builds", 0) + 1;
        e["sum_fidelity"] = e.value("sum_fidelity", 0.0) + fidelity;
        e["sum_divergence"] = e.value("sum_divergence", 0.0) + divergence;
        e["gate_passes"] = e.value("gate_passes", 0) + (gate_pass ? 1 : 0);
        e["last_best_seed"] = best_seed;
        e["last_fidelity"] = fidelity;
    }
}

/// Update kilnz_ground from one game-test result. The pass/fail is
/// the game's own verdict as reported; the counts are what the
/// next build's ground rule reads. A game test is not a build, so
/// it never touches the build aggregates — only the game-test ones.
void update_ground_gametest(FactoryState& f, const std::vector<std::string>& words,
                            bool passed) {
    ensure_ground(f);
    f.ground["game_tests"] = f.ground.value("game_tests", 0) + 1;
    f.ground["game_passes"] = f.ground.value("game_passes", 0) + (passed ? 1 : 0);
    for (const auto& w : words) {
        ensure_shape_ground(f.ground["by_shape"], w);
        auto& e = f.ground["by_shape"][w];
        e["game_tests"] = e.value("game_tests", 0) + 1;
        e["game_passes"] = e.value("game_passes", 0) + (passed ? 1 : 0);
    }
}

/// Look a registered model up in Scene::genpipe. Returns false with
/// the reason when the provider or model is not registered.
bool find_registered_model(const Scene& scene, const std::string& provider,
                           const std::string& model, nlohmann::json& model_out,
                           std::string& reason) {
    if (!scene.genpipe.providers.contains(provider)) {
        reason = "provider '" + provider + "' is not registered";
        return false;
    }
    const auto& p = scene.genpipe.providers[provider];
    if (p.contains("models") && p["models"].is_array()) {
        for (const auto& m : p["models"]) {
            if (m.is_object() && m.value("name", std::string("")) == model) {
                model_out = m;
                return true;
            }
        }
    }
    reason = "model '" + model + "' is not registered under provider '" + provider + "'";
    return false;
}

/// Run the neural stage gate for a request: preflight, licence,
/// worker dispatch. The neural stage is recorded as assigned or
/// waiting_for_worker, never done; a refusal or a missing provider
/// is recorded with the reason and the native pipeline continues.
/// Returns the neural record.
nlohmann::json run_neural_stage(Document& doc, FactoryState&, nlohmann::json& req) {
    Scene& scene = doc.scene;
    const std::string provider = req.value("provider", std::string(""));
    const std::string model = req.value("model", std::string(""));
    const std::string brief = req.value("brief", std::string(""));
    if (provider.empty() && model.empty())
        return {{"status", "skipped"},
                {"reason", "no neural provider named; Kilnz-native seeded generation builds "
                           "the asset"}};
    if (provider.empty() || model.empty())
        return {{"status", "refused"},
                {"reason", "a neural stage needs both 'provider' and 'model'"}};
    nlohmann::json model_rec;
    std::string reason;
    if (!find_registered_model(scene, provider, model, model_rec, reason))
        return {{"status", "refused"}, {"reason", reason}};
    const double vram = model_rec.value("vram_gb", 0.0);
    OpResult pre = apply_op(doc, {{"op", "gen_hardware_preflight"}, {"min_vram_gb", vram}});
    if (!pre.ok) return {{"status", "refused"}, {"reason", "preflight error: " + pre.message}};
    if (!pre.data.value("pass", false)) {
        std::string missing;
        for (const auto& m : pre.data.value("missing", nlohmann::json::array())) {
            if (!missing.empty()) missing += "; ";
            missing += m.get<std::string>();
        }
        return {{"status", "waiting_for_worker"},
                {"reason", "hardware preflight failed: " + missing}};
    }
    OpResult lic = apply_op(doc, {{"op", "gen_licence_gate"},
                                  {"provider", provider},
                                  {"model", model},
                                  {"commercial", fbool(req["budget"], "commercial", false)},
                                  {"revenue_usd", fnum(req["budget"], "revenue_usd", 0.0)}});
    if (!lic.ok) return {{"status", "refused"}, {"reason", "licence gate error: " + lic.message}};
    if (lic.data.value("verdict", std::string("")) == "refuse")
        return {{"status", "refused"},
                {"reason", "licence gate refused: " + lic.data.value("reason", std::string(""))}};
    OpResult sub = apply_op(doc, {{"op", "gen_worker_dispatch"},
                                  {"action", "submit"},
                                  {"provider", provider},
                                  {"model", model},
                                  {"prompt", brief},
                                  {"stage", "text-to-3d"}});
    if (!sub.ok) return {{"status", "refused"}, {"reason", "job submit failed: " + sub.message}};
    const std::string job_id = sub.data.value("job", nlohmann::json::object())
                                   .value("id", std::string(""));
    OpResult dis = apply_op(doc, {{"op", "gen_worker_dispatch"},
                                  {"action", "dispatch"},
                                  {"id", job_id},
                                  {"min_vram_gb", vram}});
    if (!dis.ok) return {{"status", "refused"}, {"reason", "job dispatch failed: " + dis.message}};
    nlohmann::json job = dis.data.value("job", nlohmann::json::object());
    return {{"status", job.value("status", std::string("waiting_for_worker"))},
            {"job_id", job_id},
            {"worker", job.value("worker", std::string(""))},
            {"reason", job.value("reason", std::string(""))}};
}

/// Requests in submission (created_tick) order. nlohmann objects
/// sort keys alphabetically, so the map order is not the queue.
std::vector<std::pair<std::string, nlohmann::json>> ordered_requests(const FactoryState& f) {
    std::vector<std::pair<std::string, nlohmann::json>> out;
    for (auto it = f.requests.begin(); it != f.requests.end(); ++it)
        out.push_back({it.key(), it.value()});
    std::sort(out.begin(), out.end(), [](const auto& a, const auto& b) {
        return a.second.value("created_tick", 0) < b.second.value("created_tick", 0);
    });
    return out;
}

}  // namespace

// ---------------------------------------------------------------------------
// State codec
// ---------------------------------------------------------------------------

nlohmann::json factory_state_to_json(const FactoryState& f) {
    // Emit the normalized ground record that from_json produces, so a
    // save/load round trip is byte-stable instead of gaining defaults.
    FactoryState normalized = f;
    ensure_ground(normalized);
    return {{"requests", normalized.requests},
            {"ground", normalized.ground},
            {"seq", normalized.seq}};
}

void factory_state_from_json(const nlohmann::json& j, FactoryState& f) {
    f = FactoryState{};
    if (j.contains("requests") && j["requests"].is_object()) f.requests = j["requests"];
    if (j.contains("ground") && j["ground"].is_object()) f.ground = j["ground"];
    if (j.contains("seq") && j["seq"].is_number_integer()) f.seq = j["seq"].get<int>();
    ensure_ground(f);
}

// ---------------------------------------------------------------------------
// P17.1 — factory_submit
// ---------------------------------------------------------------------------

FactoryResult factory_submit_op(Document& doc, const nlohmann::json& op) {
    FactoryState& f = doc.scene.factory;
    const std::string brief = fstr(op, "brief");
    if (brief.empty()) return fail_result("factory_submit: 'brief' is required");
    // Validation only: the brief must compile to at least one object
    // clause. The questions are reported, never answered by guessing.
    nlohmann::json spec = intent_parse_brief(brief);
    int objects = 0;
    for (const auto& c : spec.value("clauses", nlohmann::json::array()))
        if (c.value("kind", std::string("")) == "object") ++objects;
    if (objects == 0) {
        std::string qs;
        for (const auto& q : spec.value("questions", nlohmann::json::array())) {
            if (!qs.empty()) qs += " ";
            qs += q.get<std::string>();
        }
        return fail_result("factory_submit: no buildable object in the brief. " + qs);
    }
    const std::string target = fstr(op, "target_engine", "generic");
    if (!known_engine(target))
        return fail_result("factory_submit: unknown target engine '" + target +
                           "' (godot, unity, blender, unreal, generic)");
    nlohmann::json constraints = nlohmann::json::object();
    if (fhas(op, "constraints") && op["constraints"].is_object()) {
        for (const char* key : {"max_tris", "max_materials", "max_textures"}) {
            if (op["constraints"].contains(key)) {
                if (!op["constraints"][key].is_number_integer() ||
                    op["constraints"][key].get<int>() < 0)
                    return fail_result(std::string("factory_submit: constraints.") + key +
                                       " must be a non-negative integer");
                constraints[key] = op["constraints"][key].get<int>();
            }
        }
    }
    nlohmann::json budget = nlohmann::json::object();
    const int max_tris = constraints.value("max_tris", 0);
    budget["max_tris"] = max_tris;
    if (fhas(op, "price_usd")) {
        if (!op["price_usd"].is_number() || op["price_usd"].get<double>() < 0)
            return fail_result("factory_submit: 'price_usd' must be a non-negative number");
        budget["price_usd"] = op["price_usd"].get<double>();
    } else {
        budget["price_usd"] = 0.0;
    }
    if (fhas(op, "commercial")) budget["commercial"] = fbool(op, "commercial", false);
    if (fhas(op, "revenue_usd")) budget["revenue_usd"] = fnum(op, "revenue_usd", 0.0);
    const std::string provider = fstr(op, "provider");
    const std::string model = fstr(op, "model");
    if (!provider.empty() || !model.empty()) {
        if (provider.empty() || model.empty())
            return fail_result("factory_submit: a neural stage needs both 'provider' and "
                               "'model'");
        nlohmann::json model_rec;
        std::string reason;
        if (!find_registered_model(doc.scene, provider, model, model_rec, reason))
            return fail_result("factory_submit: " + reason);
    }
    const int tick = next_seq(f);
    const std::string id = "fac-" + std::to_string(tick);
    nlohmann::json req;
    req["id"] = id;
    req["brief"] = brief;
    req["source"] = fstr(op, "source", "unknown");
    req["target_engine"] = target;
    req["constraints"] = constraints;
    req["budget"] = budget;
    req["provider"] = provider;
    req["model"] = model;
    req["status"] = "queued";
    req["stages"] = nlohmann::json::array();
    req["verdicts"] = nlohmann::json::object();
    req["asset"] = nullptr;
    req["catalogue"] = nullptr;
    req["bundle_id"] = nullptr;
    req["price_usd"] = budget["price_usd"];
    req["cost_usd"] = nullptr;
    req["neural"] = nullptr;
    req["ground_applied"] = nullptr;
    req["attempts"] = 0;
    req["retries"] = 0;
    req["placement"] = nullptr;
    req["game_tests"] = nlohmann::json::array();
    req["shot"] = nullptr;
    req["created_tick"] = tick;
    req["finished_tick"] = 0;
    f.requests[id] = req;
    return ok_result("request '" + id + "' queued: '" + brief + "' for " + target,
                     {{"id", id}, {"request", req}});
}

// ---------------------------------------------------------------------------
// P17.2 — factory_queue
// ---------------------------------------------------------------------------

FactoryResult factory_queue_op(const Scene& scene, const nlohmann::json& op) {
    (void)op;
    const FactoryState& f = scene.factory;
    nlohmann::json list = nlohmann::json::array();
    std::string next;
    for (const auto& [key, req] : ordered_requests(f)) {
        nlohmann::json e = req;
        e["id"] = key;
        list.push_back(e);
        if (next.empty() && req.value("status", std::string("")) == "queued") next = key;
    }
    return ok_result("factory inbox: " + std::to_string(list.size()) + " request(s), next is " +
                         (next.empty() ? "none" : next),
                     {{"count", static_cast<int>(list.size())},
                      {"next", next.empty() ? nlohmann::json(nullptr) : nlohmann::json(next)},
                      {"requests", list}});
}

// ---------------------------------------------------------------------------
// P17.3 — factory_run
// ---------------------------------------------------------------------------

namespace {

// The pipeline body. The caller holds the journal-suppression guard
// for the whole run, so the wrapper's own journal entry is the
// record of the batch. Every exit path trims the inner undo entries,
// so one factory run is one undo step.
FactoryResult run_request(Document& doc, const std::string& id) {
    const std::string snapshot = scene_to_json(doc.scene).dump();
    const size_t saved_undo = doc.undo.size();
    const size_t saved_journal = doc.journal.size();
    auto trim_undo = [&]() {
        if (doc.undo.size() > saved_undo) doc.undo.resize(saved_undo);
    };
    // Hard failure: restore the pre-run scene, then mark the request
    // failed on the restored state. The reference into the old state
    // dangles after the restore, so the request is re-fetched.
    auto hard_fail = [&](const std::string& stage, const std::string& reason) {
        scene_from_json(nlohmann::json::parse(snapshot), doc.scene);
        trim_undo();
        doc.journal.resize(saved_journal);
        FactoryState& fr = doc.scene.factory;
        nlohmann::json& r = fr.requests[id];
        r["status"] = "failed";
        r["finished_tick"] = ++fr.seq;
        record_stage(r, fr, stage, "failed", {{"reason", reason}});
        return fail_result("factory_run: " + reason);
    };

    FactoryState& f = doc.scene.factory;
    nlohmann::json& req = f.requests[id];
    const std::string brief = req.value("brief", std::string(""));
    const std::string source = req.value("source", std::string("unknown"));
    const std::string target = req.value("target_engine", std::string("generic"));
    const int budget_tris = req["budget"].value("max_tris", 0);
    req["status"] = "running";
    req["attempts"] = req.value("attempts", 0) + 1;

    // Stage 0 — quota (Family J). Refused before any work is done;
    // the request stays queued so it can run after the quota is
    // raised. The check measures against the budget cap.
    {
        OpResult q = apply_op(doc, {{"op", "mem_quota"},
                                    {"action", "check"},
                                    {"agent", source},
                                    {"assets", 1},
                                    {"triangles", budget_tris}});
        if (!q.ok) return hard_fail("quota", "quota check failed: " + q.message);
        if (q.data.value("limited", false) && !q.data.value("allowed", true)) {
            record_stage(req, f, "quota", "refused",
                         {{"reason", "agent '" + source + "' would exceed its quota"},
                          {"remaining_assets", q.data.value("remaining_assets", -1)},
                          {"remaining_triangles", q.data.value("remaining_triangles", -1)}});
            req["status"] = "queued";
            trim_undo();
            return fail_result("factory_run: agent '" + source + "' would exceed its quota");
        }
        record_stage(req, f, "quota",
                     q.data.value("limited", false) ? "checked" : "unlimited",
                     {{"limited", q.data.value("limited", false)},
                      {"remaining_assets", q.data.value("remaining_assets", -1)},
                      {"remaining_triangles", q.data.value("remaining_triangles", -1)}});
    }

    // Stage 1 — neural (Family L). Gated, never done; a refusal or
    // a missing worker is recorded and the native pipeline
    // continues. The neural stage is an optional starting mesh, not
    // a blocker.
    {
        nlohmann::json neural = run_neural_stage(doc, f, req);
        req["neural"] = neural;
        record_stage(req, f, "neural", neural.value("status", std::string("")),
                     neural);
    }

    // Stage 2 — intent (Family A). The brief is compiled and the
    // plan stored on Scene::intent for the stages after it.
    nlohmann::json spec;
    {
        OpResult c = apply_op(doc, {{"op", "intent_compile"}, {"brief", brief}});
        if (!c.ok) return hard_fail("intent", c.message);
        spec = c.data.value("spec", nlohmann::json::object());
        record_stage(req, f, "intent", "compiled",
                     {{"steps", static_cast<int>(
                                    c.data.value("plan", nlohmann::json::object())
                                        .value("steps", nlohmann::json::array())
                                        .size())}});
    }
    const std::vector<std::string> words = spec_shape_words(spec);

    // Stage 3 — seeded generation (Family E), with the ground
    // adjustments for this brief applied and recorded. The stage
    // verdict is recorded after placement (stage 3b), so it names
    // the placed asset with its measured triangle count.
    int best_seed = -1;
    double best_fitness = 0.0;
    std::string asset;
    int asset_tris = 0;
    int candidate_count = 0;
    int requested_candidates = 0;
    std::vector<std::string> new_nodes;
    {
        nlohmann::json adj = ground_adjustments(f, words);
        req["ground_applied"] = adj;
        requested_candidates = adj.value("candidate_count", 0);
        const std::vector<std::string> before = mesh_node_names(doc.scene);
        OpResult g = apply_op(doc, {{"op", "gen_seed_search"},
                                    {"brief", brief},
                                    {"seeds", adj["seeds"]},
                                    {"count", adj["candidate_count"]},
                                    {"max_tris", budget_tris},
                                    {"apply", true}});
        if (!g.ok) return hard_fail("generate", g.message);
        if (!g.data.value("applied", false))
            return hard_fail("generate", "seed search built no candidate to apply");
        best_seed = g.data.value("applied_seed", -1);
        best_fitness = g.data.value("best_fitness", 0.0);
        candidate_count = static_cast<int>(
            g.data.value("candidates", nlohmann::json::array()).size());
        const std::vector<std::string> after = mesh_node_names(doc.scene);
        std::set<std::string> had(before.begin(), before.end());
        for (const auto& n : after) {
            if (!had.count(n)) new_nodes.push_back(n);
        }
        if (new_nodes.empty())
            return hard_fail("generate", "seed search applied but no new mesh node appeared");
    }

    // Stage 3b — per-request placement. Every request builds at
    // the plan's origin, so without this a queue of single-object
    // briefs lands on one spot and the second is quarantined for
    // interpenetration (slice 1 measured 50 intersecting triangle
    // pairs). The new group is laid out on the grid (see
    // place_group) and translated there as one unit, so a
    // multi-object brief keeps its relative layout. The engine
    // uniquifies a repeated name to `Cube.001`, which the gate's
    // naming convention rejects, so a new node whose name breaks
    // the convention is renamed to its sanitized form first (a
    // free name is kept verbatim by the rename op). Both steps run
    // before verify and the gate, so the gate judges the placed,
    // named asset — not the origin pile.
    {
        nlohmann::json renames = nlohmann::json::object();
        std::set<std::string> taken;
        for (const auto& n : doc.scene.nodes) taken.insert(n.name);
        std::vector<std::string> placed_names;
        for (const auto& old_name : new_nodes) {
            std::string cur = old_name;
            if (!factory_name_ok(cur)) {
                std::string base = factory_sanitize_name(cur);
                std::string cand = base;
                int suffix = 2;
                taken.erase(cur);
                while (taken.count(cand)) {
                    cand = base + "_" + std::to_string(suffix++);
                }
                OpResult rn = apply_op(doc, {{"op", "rename"},
                                             {"target", cur},
                                             {"to", cand}});
                if (!rn.ok) return hard_fail("placement", "rename failed: " + rn.message);
                taken.insert(cand);
                renames[cur] = cand;
                cur = cand;
            }
            placed_names.push_back(cur);
        }
        std::vector<int> group_idx;
        for (const auto& nm : placed_names) {
            for (int i = 0; i < static_cast<int>(doc.scene.nodes.size()); ++i) {
                if (doc.scene.nodes[i].name == nm &&
                    doc.scene.nodes[i].type == NodeType::Mesh) {
                    group_idx.push_back(i);
                    break;
                }
            }
        }
        if (group_idx.empty())
            return hard_fail("placement", "placed nodes vanished from the scene");
        Placement pl = place_group(doc.scene, group_idx);
        if (pl.offset[0] != 0 || pl.offset[1] != 0 || pl.offset[2] != 0) {
            nlohmann::json delta = {pl.offset[0], pl.offset[1], pl.offset[2]};
            for (const auto& nm : placed_names) {
                OpResult tr = apply_op(doc, {{"op", "translate"},
                                             {"target", nm},
                                             {"delta", delta}});
                if (!tr.ok) return hard_fail("placement", "translate failed: " + tr.message);
            }
        }
        asset = placed_names.front();
        const Mesh* m = find_mesh(doc.scene, asset);
        if (m) asset_tris = mesh_triangle_count(*m);
        req["asset"] = asset;
        req["placement"] = {{"cell", {pl.col, pl.row}},
                            {"offset", {pl.offset[0], pl.offset[1], pl.offset[2]}},
                            {"fallback", pl.fallback},
                            {"renamed", renames},
                            {"nodes", placed_names}};
        record_stage(req, f, "generate", "applied",
                     {{"best_seed", best_seed},
                      {"best_fitness", best_fitness},
                      {"asset", asset},
                      {"asset_triangles", asset_tris},
                      {"candidate_count", requested_candidates},
                      {"candidates", candidate_count}});
        record_stage(req, f, "placement", "placed",
                     {{"asset", asset},
                      {"asset_triangles", asset_tris},
                      {"cell", {pl.col, pl.row}},
                      {"offset", {pl.offset[0], pl.offset[1], pl.offset[2]}},
                      {"fallback", pl.fallback},
                      {"renamed", renames},
                      {"nodes", placed_names}});
    }

    // Quota consume (Family J) with the measured triangles. A
    // consume failure is a hard failure: the build is rolled back,
    // because a quota is a hard rule, not a warning.
    {
        OpResult q = apply_op(doc, {{"op", "mem_quota"},
                                    {"action", "check"},
                                    {"agent", source},
                                    {"assets", 1},
                                    {"triangles", asset_tris}});
        if (q.ok && q.data.value("limited", false)) {
            OpResult c = apply_op(doc, {{"op", "mem_quota"},
                                        {"action", "consume"},
                                        {"agent", source},
                                        {"assets", 1},
                                        {"triangles", asset_tris}});
            if (!c.ok) return hard_fail("quota", "quota consume failed: " + c.message);
            record_stage(req, f, "quota", "consumed",
                         {{"assets", 1}, {"triangles", asset_tris}});
        }
    }

    // Stage 4 — self-verification (Family B) and divergence
    // (Family L). Scores are measurements; the gate decides.
    double fidelity = 0.0;
    std::string fidelity_source = "verify_conform";
    double divergence = 0.0;
    {
        OpResult crit = apply_op(doc, {{"op", "verify_render_critique"}});
        if (!crit.ok) return hard_fail("verify", crit.message);
        const double critique_score = crit.data.value("score", 0.0);
        OpResult conf = apply_op(doc, {{"op", "verify_conform"}});
        double conform_score = -1.0;
        nlohmann::json conform_detail = nlohmann::json::object();
        if (conf.ok) {
            conform_score = conf.data.value("score", 0.0);
            conform_detail = {{"score", conform_score},
                              {"intent_score", conf.data.value("intent_score", 0.0)},
                              {"colour_score", conf.data.value("colour_score", 0.0)}};
        }
        OpResult deg = apply_op(doc, {{"op", "gen_degradation_report"}});
        if (!deg.ok) return hard_fail("verify", deg.message);
        const int dropped = deg.data.value("dropped_count", 0);
        const int kept = static_cast<int>(
            deg.data.value("kept", nlohmann::json::array()).size());
        divergence = (dropped + kept) > 0
                         ? static_cast<double>(dropped) / (dropped + kept)
                         : 0.0;
        if (conform_score >= 0.0) {
            fidelity = conform_score;
        } else {
            fidelity = critique_score;
            fidelity_source = "verify_render_critique";
        }
        record_stage(req, f, "verify", "measured",
                     {{"fidelity", fidelity},
                      {"fidelity_source", fidelity_source},
                      {"critique_score", critique_score},
                      {"conform", conform_detail},
                      {"divergence", divergence},
                      {"dropped", dropped},
                      {"kept", kept}});
    }

    // Stage 5 — gate (Family F). A failure quarantines the built
    // asset instead of shipping it, and the ground still learns
    // from the build.
    bool gate_pass = false;
    {
        nlohmann::json budgets = nlohmann::json::object();
        if (budget_tris > 0) budgets["max_total_tris"] = budget_tris;
        if (req["constraints"].value("max_materials", 0) > 0)
            budgets["max_materials"] = req["constraints"].value("max_materials", 0);
        if (req["constraints"].value("max_textures", 0) > 0)
            budgets["max_textures"] = req["constraints"].value("max_textures", 0);
        OpResult gv = apply_op(doc, {{"op", "gate_validate"}, {"budgets", budgets}});
        if (!gv.ok) return hard_fail("gate", gv.message);
        gate_pass = gv.data.value("passed", false);
        record_stage(req, f, "gate", gate_pass ? "pass" : "fail",
                     {{"verdict", gv.data.value("verdict", std::string(""))},
                      {"counts", gv.data.value("counts", nlohmann::json::object())},
                      {"findings", gv.data.value("findings", nlohmann::json::array())}});
        if (!gate_pass) {
            const int fails = gv.data.value("counts", nlohmann::json::object())
                                  .value("fail", 0);
            OpResult q = apply_op(doc, {{"op", "gen_quarantine_class"},
                                        {"action", "add"},
                                        {"class", "E_VALIDATION"},
                                        {"reason", "factory " + id + " gate failed: " +
                                                       std::to_string(fails) +
                                                       " failing finding(s)"},
                                        {"artifact", asset}});
            if (!q.ok) return hard_fail("gate", "quarantine failed: " + q.message);
            req["status"] = "quarantined";
            req["finished_tick"] = ++f.seq;
            update_ground(f, words, fidelity, divergence, false, best_seed);
            record_stage(req, f, "ground", "updated",
                         {{"fidelity", fidelity},
                          {"divergence", divergence},
                          {"gate_pass", false},
                          {"quarantine", q.data.value("quarantine", nlohmann::json::object())}});
            trim_undo();
            return ok_result("request '" + id + "' quarantined: gate failed with " +
                                 std::to_string(fails) + " failing finding(s)",
                             {{"id", id}, {"request", req}});
        }
    }

    // Stage 6 — catalogue + braid + provenance stamp (Families
    // J/C). The asset is now a catalogued, lineage-chained asset.
    {
        OpResult cat = apply_op(doc, {{"op", "mem_catalog"},
                                      {"action", "add"},
                                      {"target", asset},
                                      {"name", id}});
        if (!cat.ok) return hard_fail("catalogue", cat.message);
        req["catalogue"] = id;
        OpResult braid = apply_op(doc, {{"op", "mem_braid"},
                                        {"action", "commit"},
                                        {"asset", asset},
                                        {"message", "factory " + id + " shipped"}});
        if (!braid.ok) return hard_fail("catalogue", braid.message);
        OpResult stamp = apply_op(doc, {{"op", "prov_stamp"}, {"store", true}});
        if (!stamp.ok) return hard_fail("catalogue", stamp.message);
        record_stage(req, f, "catalogue", "catalogued",
                     {{"catalogue", id},
                      {"triangles", asset_tris},
                      {"braid_commit", braid.data.value("id", std::string(""))},
                      {"stamp", stamp.data}});
    }

    // Stage 7 — priced release bundle (Family J) with a measured
    // cost (Family L). The price is caller-supplied; the cost comes
    // from the registry rate table when a provider is named, and is
    // null with the reason when there is no cost basis.
    {
        nlohmann::json cost = nullptr;
        const std::string provider = req.value("provider", std::string(""));
        const std::string model = req.value("model", std::string(""));
        if (!provider.empty() && !model.empty()) {
            OpResult ce = apply_op(doc, {{"op", "gen_cost_estimate"},
                                         {"provider", provider},
                                         {"model", model},
                                         {"triangles", asset_tris},
                                         {"frames", 0}});
            if (ce.ok) {
                cost = ce.data.value("cost_usd", 0.0);
            } else {
                cost = nullptr;
            }
        }
        req["cost_usd"] = cost;
        OpResult bundle = apply_op(doc, {{"op", "mem_release_bundle"},
                                         {"action", "create"},
                                         {"assets", nlohmann::json::array({id})},
                                         {"id", "bundle-" + id}});
        if (!bundle.ok) return hard_fail("bundle", bundle.message);
        req["bundle_id"] = "bundle-" + id;
        record_stage(req, f, "bundle", "created",
                     {{"bundle_id", "bundle-" + id},
                      {"price_usd", req.value("price_usd", 0.0)},
                      {"cost_usd", cost},
                      {"manifest_hash",
                       bundle.data.value("manifest_hash", std::string(""))}});
    }

    req["status"] = "shipped";
    req["finished_tick"] = ++f.seq;
    update_ground(f, words, fidelity, divergence, true, best_seed);
    record_stage(req, f, "ground", "updated",
                 {{"fidelity", fidelity},
                  {"divergence", divergence},
                  {"gate_pass", true},
                  {"best_seed", best_seed}});
    trim_undo();
    return ok_result("request '" + id + "' shipped: '" + asset + "' as bundle-" + id,
                     {{"id", id}, {"request", req}});
}

}  // namespace

FactoryResult factory_run_op(Document& doc, const nlohmann::json& op) {
    FactoryState& f = doc.scene.factory;
    std::string id = fstr(op, "id");
    if (id.empty()) {
        for (const auto& [key, req] : ordered_requests(f)) {
            if (req.value("status", std::string("")) == "queued") {
                id = key;
                break;
            }
        }
        if (id.empty()) return fail_result("factory_run: no queued request to run");
    }
    if (!f.requests.contains(id))
        return fail_result("factory_run: no request '" + id + "'");
    if (f.requests[id].value("status", std::string("")) != "queued")
        return fail_result("factory_run: request '" + id + "' is " +
                           f.requests[id].value("status", std::string("")) +
                           ", only a queued request runs");
    // The whole run is journal-suppressed: the wrapper's own journal
    // entry is the record of the batch.
    JournalSuppress guard(doc);
    return run_request(doc, id);
}

// ---------------------------------------------------------------------------
// P17.4 — factory_status
// ---------------------------------------------------------------------------

FactoryResult factory_status_op(const Scene& scene, const nlohmann::json& op) {
    const std::string id = fstr(op, "id");
    if (id.empty()) return fail_result("factory_status: 'id' is required");
    if (!scene.factory.requests.contains(id))
        return fail_result("factory_status: no request '" + id + "'");
    nlohmann::json req = scene.factory.requests[id];
    req["id"] = id;
    return ok_result("request '" + id + "': " + req.value("status", std::string("")),
                     {{"id", id}, {"request", req}});
}

// ---------------------------------------------------------------------------
// P17.5 — factory_ground
// ---------------------------------------------------------------------------

FactoryResult factory_ground_op(const Scene& scene, const nlohmann::json& op) {
    (void)op;
    return ok_result("kilnz_ground: " +
                         std::to_string(scene.factory.ground.value("builds", 0)) +
                         " measured build(s)",
                     ground_json(scene.factory));
}

// ---------------------------------------------------------------------------
// P17.6 — factory_video
// ---------------------------------------------------------------------------

FactoryResult factory_video_op(Document& doc, const nlohmann::json& op) {
    FactoryState& f = doc.scene.factory;
    const std::string id = fstr(op, "id");
    if (id.empty()) return fail_result("factory_video: 'id' is required");
    if (!f.requests.contains(id))
        return fail_result("factory_video: no request '" + id + "'");
    nlohmann::json& req = f.requests[id];
    if (req.value("status", std::string("")) != "shipped")
        return fail_result("factory_video: request '" + id + "' is " +
                           req.value("status", std::string("")) +
                           "; only a shipped asset can be filmed");
    const std::string asset = req.value("asset", std::string(""));
    if (asset.empty() || !find_mesh(doc.scene, asset))
        return fail_result("factory_video: asset '" + asset + "' is no longer in the scene");
    const std::string path = fstr(op, "path");
    if (path.empty()) return fail_result("factory_video: 'path' for the AVI file is required");
    const int frames = std::max(2, std::min(240, fint(op, "frames", 24)));
    const int fps = std::max(1, std::min(60, fint(op, "fps", 12)));
    JournalSuppress guard(doc);
    const size_t saved_undo = doc.undo.size();
    const std::string path_name = "fac-video-" + id;
    OpResult orbit = apply_op(doc, {{"op", "gen_camera_path"},
                                    {"action", "orbit"},
                                    {"name", path_name},
                                    {"keyframes", 12}});
    if (!orbit.ok) {
        if (doc.undo.size() > saved_undo) doc.undo.resize(saved_undo);
        return fail_result("factory_video: orbit path failed: " + orbit.message);
    }
    OpResult vid = apply_op(doc, {{"op", "gen_novelview_video"},
                                  {"path", path},
                                  {"camera_path", path_name},
                                  {"frames", frames},
                                  {"fps", fps}});
    if (!vid.ok) {
        if (doc.undo.size() > saved_undo) doc.undo.resize(saved_undo);
        return fail_result("factory_video: " + vid.message);
    }
    nlohmann::json artifact = {{"path", vid.data.value("path", path)},
                               {"frames", vid.data.value("frames", frames)},
                               {"fps", vid.data.value("fps", fps)},
                               {"width", vid.data.value("width", 0)},
                               {"height", vid.data.value("height", 0)},
                               {"duration_s", vid.data.value("duration_s", 0.0)},
                               {"covered_frames", vid.data.value("covered_frames", 0)},
                               {"bytes", vid.data.value("bytes", 0)},
                               {"sha256", vid.data.value("sha256", std::string(""))},
                               {"codec", vid.data.value("codec", std::string(""))},
                               {"camera_path", path_name}};
    req["video"] = artifact;
    OpResult lin = apply_op(doc, {{"op", "gen_stage_lineage"},
                                  {"action", "record"},
                                  {"artifact", path},
                                  {"stage", "factory_video"},
                                  {"parent", req.value("bundle_id", std::string(""))}});
    if (!lin.ok) {
        if (doc.undo.size() > saved_undo) doc.undo.resize(saved_undo);
        return fail_result("factory_video: lineage failed: " + lin.message);
    }
    record_stage(req, f, "video", "filmed",
                 {{"path", path},
                  {"frames", vid.data.value("frames", frames)},
                  {"bytes", vid.data.value("bytes", 0)},
                  {"sha256", vid.data.value("sha256", std::string(""))}});
    if (doc.undo.size() > saved_undo) doc.undo.resize(saved_undo);
    return ok_result("request '" + id + "' filmed: " +
                         std::to_string(vid.data.value("frames", frames)) + " frames to " + path,
                     {{"id", id}, {"video", artifact}});
}

// ---------------------------------------------------------------------------
// P17.7 — factory_neural
// ---------------------------------------------------------------------------

FactoryResult factory_neural_op(Document& doc, const nlohmann::json& op) {
    FactoryState& f = doc.scene.factory;
    const std::string id = fstr(op, "id");
    if (id.empty()) return fail_result("factory_neural: 'id' is required");
    if (!f.requests.contains(id))
        return fail_result("factory_neural: no request '" + id + "'");
    nlohmann::json& req = f.requests[id];
    if (req.value("status", std::string("")) != "queued")
        return fail_result("factory_neural: request '" + id + "' is " +
                           req.value("status", std::string("")) +
                           "; the neural gate runs on a queued request");
    JournalSuppress guard(doc);
    const size_t saved_undo = doc.undo.size();
    nlohmann::json neural = run_neural_stage(doc, f, req);
    req["neural"] = neural;
    record_stage(req, f, "neural", neural.value("status", std::string("")), neural);
    if (doc.undo.size() > saved_undo) doc.undo.resize(saved_undo);
    return ok_result("neural stage for '" + id + "': " + neural.value("status", std::string("")),
                     {{"id", id}, {"neural", neural}});
}

// ---------------------------------------------------------------------------
// P17.8 — factory_cost
// ---------------------------------------------------------------------------

FactoryResult factory_cost_op(const Scene& scene, const nlohmann::json& op) {
    const std::string id = fstr(op, "id");
    if (id.empty()) return fail_result("factory_cost: 'id' is required");
    if (!scene.factory.requests.contains(id))
        return fail_result("factory_cost: no request '" + id + "'");
    const nlohmann::json& req = scene.factory.requests[id];
    const std::string provider = req.value("provider", std::string(""));
    const std::string model = req.value("model", std::string(""));
    const int tris = req["budget"].value("max_tris", 0);
    if (provider.empty() || model.empty())
        return ok_result("no cost basis: request '" + id + "' names no neural provider",
                         {{"id", id},
                          {"cost_usd", nullptr},
                          {"reason", "no provider/model named; no registry rate to price from"},
                          {"triangles", tris}});
    // Cost comes from the registry rate table, through the same
    // documented formula gen_cost_estimate reports. This op is
    // read-only, so it reads the registry directly instead of
    // applying the cost op (which would journal a query).
    double rate = -1.0;
    if (scene.genpipe.providers.contains(provider)) {
        const auto& p = scene.genpipe.providers[provider];
        if (p.contains("models") && p["models"].is_array()) {
            for (const auto& m : p["models"]) {
                if (m.is_object() && m.value("name", std::string("")) == model) {
                    rate = m.value("rate_usd_per_gpu_s", -1.0);
                    if (rate < 0) rate = p.value("rate_usd_per_gpu_s", -1.0);
                    break;
                }
            }
        }
    }
    if (rate < 0)
        return fail_result("factory_cost: provider '" + provider + "' / model '" + model +
                           "' has no rate in the registry");
    const double gpu_s = tris / 1000.0 * 0.6;
    return ok_result("cost estimate for '" + id + "': $" + std::to_string(gpu_s * rate),
                     {{"id", id},
                      {"provider", provider},
                      {"model", model},
                      {"triangles", tris},
                      {"frames", 0},
                      {"gpu_seconds", gpu_s},
                      {"rate_usd_per_gpu_s", rate},
                      {"cost_usd", gpu_s * rate},
                      {"formula", "gpu_seconds = triangles/1000*0.6 + frames*0.25; cost = "
                                  "gpu_seconds*rate"},
                      {"note", "estimate from the registry rate table, not a live price feed"}});
}

// ---------------------------------------------------------------------------
// P17.9 — factory_cancel
// ---------------------------------------------------------------------------

FactoryResult factory_cancel_op(Scene& scene, const nlohmann::json& op) {
    FactoryState& f = scene.factory;
    const std::string id = fstr(op, "id");
    if (id.empty()) return fail_result("factory_cancel: 'id' is required");
    if (!f.requests.contains(id))
        return fail_result("factory_cancel: no request '" + id + "'");
    nlohmann::json& req = f.requests[id];
    if (req.value("status", std::string("")) != "queued")
        return fail_result("factory_cancel: request '" + id + "' is " +
                           req.value("status", std::string("")) +
                           "; only a queued request can be cancelled");
    req["status"] = "cancelled";
    req["finished_tick"] = ++f.seq;
    record_stage(req, f, "cancel", "cancelled", nlohmann::json::object());
    return ok_result("request '" + id + "' cancelled", {{"id", id}, {"request", req}});
}

// ---------------------------------------------------------------------------
// P17.10 — factory_report
// ---------------------------------------------------------------------------

FactoryResult factory_report_op(const Scene& scene, const nlohmann::json& op) {
    (void)op;
    const FactoryState& f = scene.factory;
    nlohmann::json counts = nlohmann::json::object();
    nlohmann::json shipped = nlohmann::json::array();
    double total_price = 0.0;
    double total_cost = 0.0;
    int costed = 0;
    for (const auto& [key, req] : ordered_requests(f)) {
        const std::string status = req.value("status", std::string(""));
        counts[status] = counts.value(status, 0) + 1;
        if (status == "shipped") {
            nlohmann::json e = {{"id", key},
                                {"brief", req.value("brief", std::string(""))},
                                {"asset", req.value("asset", std::string(""))},
                                {"bundle_id", req.value("bundle_id", std::string(""))},
                                {"price_usd", req.value("price_usd", 0.0)},
                                {"cost_usd", req.value("cost_usd", nlohmann::json(nullptr))}};
            shipped.push_back(e);
            total_price += req.value("price_usd", 0.0);
            if (req.contains("cost_usd") && req["cost_usd"].is_number()) {
                total_cost += req["cost_usd"].get<double>();
                ++costed;
            }
        }
    }
    return ok_result("factory report: " + std::to_string(shipped.size()) + " shipped",
                     {{"counts", counts},
                      {"shipped", shipped},
                      {"total_price_usd", total_price},
                      {"total_cost_usd", total_cost},
                      {"costed_bundles", costed},
                      {"ground", ground_json(f)}});
}

// ---------------------------------------------------------------------------
// P17.11 — factory_retry
// ---------------------------------------------------------------------------

FactoryResult factory_retry_op(Document& doc, const nlohmann::json& op) {
    FactoryState& f = doc.scene.factory;
    const std::string id = fstr(op, "id");
    if (id.empty()) return fail_result("factory_retry: 'id' is required");
    if (!f.requests.contains(id))
        return fail_result("factory_retry: no request '" + id + "'");
    nlohmann::json& req = f.requests[id];
    const std::string status = req.value("status", std::string(""));
    if (status != "quarantined" && status != "failed")
        return fail_result("factory_retry: request '" + id + "' is " + status +
                           "; only a quarantined or failed request can be retried");
    const int retries = req.value("retries", 0);
    if (retries >= kMaxFactoryRetries)
        return fail_result("factory_retry: request '" + id + "' has been retried " +
                           std::to_string(kMaxFactoryRetries) +
                           " times (the factory cap); it stays " + status);
    // A retry is a fresh run: the request goes back to queued, the
    // retry is counted, and run_request picks up the ground the
    // failed attempt fed back — including any game-test outcomes
    // recorded since. The previous attempt's asset stays in the
    // scene, quarantined; placement lays the fresh build out on
    // the next free grid cell, so the retry cannot collide with
    // its own predecessor.
    req["retries"] = retries + 1;
    req["status"] = "queued";
    record_stage(req, f, "retry", "queued",
                 {{"retry", retries + 1},
                  {"max_retries", kMaxFactoryRetries},
                  {"previous_status", status}});
    JournalSuppress guard(doc);
    return run_request(doc, id);
}

// ---------------------------------------------------------------------------
// P17.12 — factory_gametest
// ---------------------------------------------------------------------------

FactoryResult factory_gametest_op(Document& doc, const nlohmann::json& op) {
    FactoryState& f = doc.scene.factory;
    const std::string id = fstr(op, "id");
    if (id.empty()) return fail_result("factory_gametest: 'id' is required");
    if (!f.requests.contains(id))
        return fail_result("factory_gametest: no request '" + id + "'");
    nlohmann::json& req = f.requests[id];
    if (req.value("status", std::string("")) != "shipped")
        return fail_result("factory_gametest: request '" + id + "' is " +
                           req.value("status", std::string("")) +
                           "; only a shipped asset can be game-tested");
    const std::string result = fstr(op, "result");
    if (result != "pass" && result != "fail")
        return fail_result("factory_gametest: 'result' must be 'pass' or 'fail'");
    const std::string asset = req.value("asset", std::string(""));
    const Mesh* m = asset.empty() ? nullptr : find_mesh(doc.scene, asset);
    if (!m)
        return fail_result("factory_gametest: asset '" + asset + "' is no longer in the scene");
    const int measured_tris = mesh_triangle_count(*m);
    // A caller-reported triangle count is recorded as reported and
    // compared against the measured count, never trusted over it:
    // the game may have LOD'd the mesh, so a mismatch is a fact to
    // record, not an error to refuse.
    nlohmann::json reported = nullptr;
    bool mismatch = false;
    if (op.contains("triangles")) {
        if (!op["triangles"].is_number_integer() || op["triangles"].get<int>() < 0)
            return fail_result("factory_gametest: 'triangles' must be a non-negative integer");
        reported = op["triangles"].get<int>();
        mismatch = reported.get<int>() != measured_tris;
    }
    // Measured: a fresh gate run over the live scene. The gate is
    // scene-wide, so the verdict is labelled as such — the game
    // loads the asset, kiln can only gate the scene it is in.
    OpResult gv = apply_op(doc, {{"op", "gate_validate"}});
    if (!gv.ok) return fail_result("factory_gametest: gate failed: " + gv.message);
    nlohmann::json finding_codes = nlohmann::json::array();
    for (const auto& fd : gv.data.value("findings", nlohmann::json::array())) {
        if (fd.is_object() && fd.contains("code"))
            finding_codes.push_back(fd["code"]);
    }
    const bool passed = result == "pass";
    // Shape words from the brief, recompiled deterministically, so
    // the ground update keys on the same words the build did.
    nlohmann::json spec = intent_parse_brief(req.value("brief", std::string("")));
    const std::vector<std::string> words = spec_shape_words(spec);
    update_ground_gametest(f, words, passed);
    nlohmann::json rec = {{"result", result},
                          {"passed", passed},
                          {"asset", asset},
                          {"triangles_measured", measured_tris},
                          {"triangles_reported", reported},
                          {"triangle_mismatch", mismatch},
                          {"gate_verdict", gv.data.value("verdict", std::string(""))},
                          {"gate_fail_count",
                           gv.data.value("counts", nlohmann::json::object()).value("fail", 0)},
                          {"gate_findings", finding_codes},
                          {"load", fstr(op, "load")},
                          {"notes", fstr(op, "notes")},
                          {"tick", ++f.seq}};
    req["game_tests"].push_back(rec);
    record_stage(req, f, "gametest", passed ? "pass" : "fail", rec);
    return ok_result("game test for '" + id + "': " + result + " (" + asset + ", " +
                         std::to_string(measured_tris) + " triangles measured, gate " +
                         gv.data.value("verdict", std::string("")) + ")",
                     {{"id", id}, {"game_test", rec}});
}

// ---------------------------------------------------------------------------
// P17.13 — factory_batch
// ---------------------------------------------------------------------------

FactoryResult factory_batch_op(Document& doc, const nlohmann::json& op) {
    FactoryState& f = doc.scene.factory;
    std::vector<std::string> ids;
    if (op.contains("ids")) {
        if (!op["ids"].is_array())
            return fail_result("factory_batch: 'ids' must be an array of request ids");
        for (const auto& v : op["ids"]) {
            if (!v.is_string())
                return fail_result("factory_batch: 'ids' must contain only strings");
            ids.push_back(v.get<std::string>());
        }
    } else {
        for (const auto& [key, req] : ordered_requests(f)) {
            if (req.value("status", std::string("")) == "queued") ids.push_back(key);
        }
    }
    if (ids.empty()) return fail_result("factory_batch: no queued request to run");
    // The whole batch is one undo step and one journal entry: the
    // guard holds for every run, and each run trims its own inner
    // undo entries. A hard failure inside one run restores that
    // run's snapshot and marks that request failed; the loop
    // continues with the next request.
    JournalSuppress guard(doc);
    nlohmann::json results = nlohmann::json::array();
    int shipped = 0, quarantined = 0, failed = 0, skipped = 0;
    for (const auto& id : ids) {
        if (!f.requests.contains(id)) {
            results.push_back({{"id", id},
                               {"status", "unknown"},
                               {"ok", false},
                               {"message", "no request '" + id + "'"}});
            ++skipped;
            continue;
        }
        const std::string status = f.requests[id].value("status", std::string(""));
        if (status != "queued") {
            results.push_back({{"id", id},
                               {"status", status},
                               {"ok", false},
                               {"message", "request '" + id + "' is " + status + ", not queued"}});
            ++skipped;
            continue;
        }
        FactoryResult r = run_request(doc, id);
        const std::string done = f.requests[id].value("status", std::string(""));
        results.push_back(
            {{"id", id}, {"status", done}, {"ok", r.ok}, {"message", r.message}});
        if (done == "shipped")
            ++shipped;
        else if (done == "quarantined")
            ++quarantined;
        else if (done == "failed")
            ++failed;
        else
            ++skipped;
    }
    nlohmann::json summary = {{"total", static_cast<int>(ids.size())},
                              {"shipped", shipped},
                              {"quarantined", quarantined},
                              {"failed", failed},
                              {"skipped", skipped}};
    return ok_result("factory batch: " + std::to_string(shipped) + " shipped, " +
                         std::to_string(quarantined) + " quarantined, " +
                         std::to_string(failed) + " failed, " + std::to_string(skipped) +
                         " skipped",
                     {{"results", results}, {"summary", summary}});
}

// ---------------------------------------------------------------------------
// P17.14 — factory_shot
// ---------------------------------------------------------------------------

FactoryResult factory_shot_op(Document& doc, const nlohmann::json& op) {
    FactoryState& f = doc.scene.factory;
    const std::string id = fstr(op, "id");
    if (id.empty()) return fail_result("factory_shot: 'id' is required");
    if (!f.requests.contains(id))
        return fail_result("factory_shot: no request '" + id + "'");
    nlohmann::json& req = f.requests[id];
    if (req.value("status", std::string("")) != "shipped")
        return fail_result("factory_shot: request '" + id + "' is " +
                           req.value("status", std::string("")) +
                           "; only a shipped asset can be packaged as a shot");
    if (!req.contains("video") || !req["video"].is_object())
        return fail_result("factory_shot: request '" + id +
                           "' has no filmed video; run factory_video first");
    const std::string path = fstr(op, "path");
    if (path.empty()) return fail_result("factory_shot: 'path' for the shot-plan JSON is required");
    const std::string asset = req.value("asset", std::string(""));
    if (asset.empty() || !find_mesh(doc.scene, asset))
        return fail_result("factory_shot: asset '" + asset + "' is no longer in the scene");
    const nlohmann::json video = req["video"];
    const std::string bundle = req.value("bundle_id", std::string(""));
    const std::string camera_path = video.value("camera_path", std::string(""));
    const int width = video.value("width", 320);
    const int height = video.value("height", 180);
    const int fps = video.value("fps", 12);
    const double duration = video.value("duration_s", 1.0);
    const std::string gpb_path = fstr(op, "gp_buffer_path", path + ".gpbuffer");
    JournalSuppress guard(doc);
    const size_t saved_undo = doc.undo.size();
    auto trim_undo = [&]() {
        if (doc.undo.size() > saved_undo) doc.undo.resize(saved_undo);
    };
    // GP-Buffer: a real raster of the live scene (colour, depth,
    // normals, opacity) for the video engine's 3D path. It
    // rasterizes the scene as it stands, so it is labelled with
    // the shot's asset rather than claimed to be the asset alone.
    OpResult gpb = apply_op(doc, {{"op", "gen_gp_buffer"},
                                  {"path", gpb_path},
                                  {"width", width},
                                  {"height", height}});
    if (!gpb.ok) {
        trim_undo();
        return fail_result("factory_shot: GP-Buffer failed: " + gpb.message);
    }
    // The shot plan: mem20videoz's shot-plan schema (title,
    // width/height/fps, scenes with a camera and 2D elements).
    // The video engine has no image element type — its own README
    // says the Kilnz frame reaches it as a still the renderer
    // pans/zooms, and that wiring is a later step — so the plan
    // carries the title card for the shot and the record below
    // carries the filmed video, the orbit camera path and the
    // GP-Buffer. The plan must validate against the schema; the
    // Python tests check that with the real validator.
    const std::string title = "Kilnz factory shot: " + req.value("brief", asset);
    nlohmann::json plan = {
        {"title", title},
        {"width", width},
        {"height", height},
        {"fps", fps},
        {"scenes",
         nlohmann::json::array(
             {{{"name", asset},
               {"duration_s", duration},
               {"background", "#0C0C0C"},
               {"camera", {{"zoom", {1.0, 1.15}}, {"pan", {0, 0, 0, 0}}}},
               {"elements",
                nlohmann::json::array(
                    {{{"type", "gradient"}, {"top", "#0C0C0C"}, {"bottom", "#2A1E12"}},
                     {{"type", "text"},
                      {"text", asset + " — " + bundle},
                      {"x", width / 2},
                      {"y", height - 20},
                      {"size", 28},
                      {"fill", "#DED6C4"},
                      {"font", "bold"}}})}}})}};
    std::ofstream out(path, std::ios::binary | std::ios::trunc);
    if (!out) {
        trim_undo();
        return fail_result("factory_shot: cannot write shot plan '" + path + "'");
    }
    out << plan.dump(2) << "\n";
    out.close();
    if (!out) {
        trim_undo();
        return fail_result("factory_shot: failed writing shot plan '" + path + "'");
    }
    OpResult lin = apply_op(doc, {{"op", "gen_stage_lineage"},
                                  {"action", "record"},
                                  {"artifact", path},
                                  {"stage", "factory_shot"},
                                  {"parent", bundle}});
    if (!lin.ok) {
        trim_undo();
        return fail_result("factory_shot: lineage failed: " + lin.message);
    }
    nlohmann::json shot = {
        {"path", path},
        {"status", "ready_for_video_engine"},
        {"engine", "mem20videoz"},
        {"asset", asset},
        {"bundle_id", bundle},
        {"camera_path", camera_path},
        {"gp_buffer",
         {{"path", gpb_path},
          {"bytes", gpb.data.value("bytes", 0)},
          {"covered_pixels", gpb.data.value("covered_pixels", 0)},
          {"coverage", gpb.data.value("coverage", 0.0)},
          {"mean_depth", gpb.data.value("mean_depth", 0.0)},
          {"channels", gpb.data.value("channels", nlohmann::json::array())}}},
        {"video", video},
        {"plan",
         {{"title", title},
          {"width", width},
          {"height", height},
          {"fps", fps},
          {"duration_s", duration},
          {"scenes", 1}}},
        {"note", "shot plan validates against mem20videoz's shot-plan schema; the video "
                 "engine has not run it"}};
    req["shot"] = shot;
    record_stage(req, f, "shot", "ready_for_video_engine",
                 {{"path", path}, {"gp_buffer", gpb_path}, {"camera_path", camera_path}});
    trim_undo();
    return ok_result("request '" + id + "' packaged as a video-engine shot: " + path,
                     {{"id", id}, {"shot", shot}});
}

}  // namespace kiln
