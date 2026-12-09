// Family J — mem20 substrate integration (P13 slice 10, v3.0).
//
// See mem.hpp for the stated limits. The module works on the live
// Scene/Document through the same public kernel functions the older
// families use (intent_parse_brief, intent_plan_from_spec, apply_op,
// prov_content_hash, protocol_classify_error, p13_features,
// rpc::op_names); it adds substrate records on top, never a second
// scene model or a pretend network call.

#include "mem.hpp"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <fstream>
#include <map>
#include <set>
#include <sstream>

#include "../core/rpc.hpp"
#include "../ops/ops.hpp"
#include "intent.hpp"
#include "p13_registry.hpp"
#include "prov.hpp"
#include "scene.hpp"

namespace kiln {
namespace {

// ---------------------------------------------------------------------------
// Small helpers
// ---------------------------------------------------------------------------

std::string jstr(const nlohmann::json& j, const char* key, const std::string& def = "") {
    return j.contains(key) && j[key].is_string() ? j[key].get<std::string>() : def;
}

bool jbool(const nlohmann::json& j, const char* key, bool def) {
    return j.contains(key) && j[key].is_boolean() ? j[key].get<bool>() : def;
}

int jint(const nlohmann::json& j, const char* key, int def) {
    return j.contains(key) && j[key].is_number_integer() ? j[key].get<int>() : def;
}

MemResult fail_result(const std::string& message) {
    MemResult r;
    r.ok = false;
    r.message = message;
    return r;
}

MemResult ok_result(const std::string& message, nlohmann::json data) {
    MemResult r;
    r.ok = true;
    r.message = message;
    r.data = std::move(data);
    return r;
}

/// Monotonic logical sequence inside the substrate state: bumped by
/// every storing op, so ids and ticks are ordered and deterministic.
int next_seq(MemState& m) { return ++m.seq; }

int mesh_triangle_count(const Mesh& m) {
    int tris = 0;
    for (const auto& f : m.faces) tris += static_cast<int>(f.v.size()) - 2;
    return tris;
}

int scene_triangle_count(const Scene& s) {
    int total = 0;
    for (const auto& m : s.meshes) total += mesh_triangle_count(m);
    return total;
}

/// Canonical content hash of one mesh: name, positions and faces,
/// through the same kiln-local FNV-1a hash Family C uses. Two
/// meshes with identical geometry and name hash identically; a
/// rename or any vertex move changes the hash.
std::string mesh_content_hash(const Mesh& m) {
    nlohmann::json canon;
    canon["name"] = m.name;
    nlohmann::json pos = nlohmann::json::array();
    for (const auto& p : m.positions) pos.push_back({p.x, p.y, p.z});
    canon["positions"] = pos;
    nlohmann::json faces = nlohmann::json::array();
    for (const auto& f : m.faces) faces.push_back(f.v);
    canon["faces"] = faces;
    return prov_content_hash(canon);
}

/// Find a mesh by its node's name. Mesh names repeat across nodes
/// (every cube's mesh is "Cube") and a deleted node's mesh can
/// outlive the node, so only a live node identifies one mesh.
const Mesh* find_mesh(const Scene& s, const std::string& name) {
    for (const auto& n : s.nodes) {
        if (n.type == NodeType::Mesh && n.name == name && n.mesh >= 0 &&
            n.mesh < static_cast<int>(s.meshes.size()))
            return &s.meshes[static_cast<size_t>(n.mesh)];
    }
    return nullptr;
}

/// Live op-set version, the same "1:<count>:<hash>" string
/// proto_opset_version reports, so the toolchest and the
/// advertisement can never disagree with the dispatcher.
std::string live_opset_version() {
    const std::vector<std::string>& names = rpc::op_names();
    return "1:" + std::to_string(names.size()) + ":" + protocol_opset_hash();
}

/// Per-family built/total from the live P13 registry.
nlohmann::json registry_families() {
    std::map<std::string, nlohmann::json> by_family;
    int novel_built = 0, novel_total = 0, parity_built = 0, parity_total = 0;
    for (const auto& f : p13_features()) {
        std::string fam(f.family);
        if (!by_family.count(fam)) by_family[fam] = {{"built", 0}, {"total", 0}};
        by_family[fam]["total"] = by_family[fam].value("total", 0) + 1;
        if (std::string(f.status) == "built") {
            by_family[fam]["built"] = by_family[fam].value("built", 0) + 1;
            if (f.novel) ++novel_built;
            else ++parity_built;
        }
        if (f.novel) ++novel_total;
        else ++parity_total;
    }
    nlohmann::json out;
    for (auto& kv : by_family) out[kv.first] = kv.second;
    out["novel_built"] = novel_built;
    out["novel_total"] = novel_total;
    out["parity_built"] = parity_built;
    out["parity_total"] = parity_total;
    return out;
}

// ---------------------------------------------------------------------------
// Atomic plan apply (Family E's pattern, re-implemented locally:
// snapshot scene JSON + undo/journal sizes, journal-suppressed
// inner applies, collapse the inner undo entries into the
// wrapper's on success, restore the snapshot and truncate
// journal/undo on failure)
// ---------------------------------------------------------------------------

struct MemJournalSuppress {
    explicit MemJournalSuppress(Document& d) : doc(d) { ++doc.journal_suppress; }
    ~MemJournalSuppress() { --doc.journal_suppress; }
    Document& doc;
};

struct ApplyOutcome {
    bool ok = false;
    std::string error;
    nlohmann::json journal = nlohmann::json::array();
};

ApplyOutcome mem_apply_plan_atomic(Document& doc, const nlohmann::json& steps) {
    ApplyOutcome out;
    const std::string snapshot = scene_to_json(doc.scene).dump();
    const size_t saved_undo = doc.undo.size();
    const size_t saved_journal = doc.journal.size();
    {
        MemJournalSuppress guard(doc);
        for (const auto& step : steps) {
            if (!step.is_object()) continue;
            nlohmann::json call = step;
            if (!call.contains("op")) continue;
            OpResult r = apply_op(doc, call);
            if (!r.ok) {
                nlohmann::json empty;
                scene_from_json(nlohmann::json::parse(snapshot), doc.scene);
                doc.undo.resize(saved_undo);
                doc.journal.resize(saved_journal);
                out.error = r.message;
                return out;
            }
            nlohmann::json entry;
            entry["op"] = call.value("op", "");
            entry["ok"] = true;
            out.journal.push_back(entry);
        }
    }
    if (doc.undo.size() > saved_undo) doc.undo.resize(saved_undo);
    out.ok = true;
    return out;
}

/// Compile a brief through the Family A intent plan and return its
/// steps, or fail with the reason. An empty plan is a failure, not
/// an empty success.
bool brief_plan_steps(const Scene& s, const std::string& brief, nlohmann::json& steps,
                      std::string& error) {
    nlohmann::json spec = intent_parse_brief(brief);
    if (!spec.contains("clauses") || spec["clauses"].empty()) {
        error = "brief produced no object clauses";
        return false;
    }
    nlohmann::json plan_obj = intent_plan_from_spec(s, spec);
    steps = plan_obj.value("steps", nlohmann::json::array());
    if (steps.empty()) {
        error = "intent plan is empty";
        return false;
    }
    return true;
}

/// Names of the live scene's nodes, as a set, for spotting what a
/// plan apply added.
std::set<std::string> node_names(const Scene& s) {
    std::set<std::string> names;
    for (const auto& n : s.nodes) names.insert(n.name);
    return names;
}

}  // namespace

// ---------------------------------------------------------------------------
// State codec
// ---------------------------------------------------------------------------

nlohmann::json mem_state_to_json(const MemState& m) {
    nlohmann::json j;
    j["toolchest"] = m.toolchest;
    j["catalog"] = m.catalog;
    j["braid"] = m.braid;
    j["skills"] = m.skills;
    j["crews"] = m.crews;
    j["tasks"] = m.tasks;
    j["chains"] = m.chains;
    j["labels"] = m.labels;
    j["failures"] = m.failures;
    j["handoffs"] = m.handoffs;
    j["advertisement"] = m.advertisement;
    j["recipes"] = m.recipes;
    j["requests"] = m.requests;
    j["quotas"] = m.quotas;
    j["lifecycle"] = m.lifecycle;
    j["bundles"] = m.bundles;
    j["trumps"] = m.trumps;
    j["seq"] = m.seq;
    return j;
}

void mem_state_from_json(const nlohmann::json& j, MemState& m) {
    if (!j.is_object()) return;
    auto obj = [&](const char* k, nlohmann::json& dst) {
        if (j.contains(k) && j[k].is_object()) dst = j[k];
    };
    auto arr = [&](const char* k, nlohmann::json& dst) {
        if (j.contains(k) && j[k].is_array()) dst = j[k];
    };
    obj("toolchest", m.toolchest);
    obj("catalog", m.catalog);
    arr("braid", m.braid);
    obj("skills", m.skills);
    obj("crews", m.crews);
    obj("tasks", m.tasks);
    arr("chains", m.chains);
    obj("labels", m.labels);
    arr("failures", m.failures);
    arr("handoffs", m.handoffs);
    obj("advertisement", m.advertisement);
    obj("recipes", m.recipes);
    obj("requests", m.requests);
    obj("quotas", m.quotas);
    obj("lifecycle", m.lifecycle);
    obj("bundles", m.bundles);
    obj("trumps", m.trumps);
    if (j.contains("seq") && j["seq"].is_number_integer()) m.seq = j["seq"].get<int>();
}

// ---------------------------------------------------------------------------
// J01 mem_toolchest
// ---------------------------------------------------------------------------

MemResult mem_toolchest_op(Scene& scene, const nlohmann::json& op) {
    const std::string action = jstr(op, "action", "status");
    if (action != "register" && action != "status")
        return fail_result("mem_toolchest: action must be 'register' or 'status'");
    if (action == "status") {
        if (scene.mem.toolchest.empty())
            return ok_result("kilnz is not registered in the toolchest",
                             {{"registered", false}});
        nlohmann::json data = scene.mem.toolchest;
        data["registered"] = true;
        return ok_result("kilnz is registered in the toolchest", data);
    }
    const int tick = next_seq(scene.mem);
    nlohmann::json rec;
    rec["registered"] = true;
    rec["name"] = "kilnz";
    rec["version"] = live_opset_version();
    rec["ops"] = static_cast<int>(rpc::op_names().size());
    rec["families"] = registry_families();
    rec["hardware"] = "cpu-only, no GPU on this host";
    rec["formats"] = {"glb", "fbx", "obj"};
    rec["tick"] = tick;
    scene.mem.toolchest = rec;
    return ok_result("kilnz registered in the toolchest: " +
                         std::to_string(rpc::op_names().size()) + " ops",
                     rec);
}

// ---------------------------------------------------------------------------
// J02 mem_catalog
// ---------------------------------------------------------------------------

MemResult mem_catalog_op(Scene& scene, const nlohmann::json& op) {
    const std::string action = jstr(op, "action", "list");
    if (action == "list") {
        nlohmann::json entries = nlohmann::json::array();
        for (auto it = scene.mem.catalog.begin(); it != scene.mem.catalog.end(); ++it) {
            nlohmann::json e = it.value();
            e["name"] = it.key();
            entries.push_back(e);
        }
        return ok_result("catalogue holds " + std::to_string(entries.size()) + " asset(s)",
                         {{"count", static_cast<int>(entries.size())}, {"assets", entries}});
    }
    if (action == "get") {
        const std::string name = jstr(op, "name");
        if (name.empty()) return fail_result("mem_catalog: 'name' is required for get");
        if (!scene.mem.catalog.contains(name))
            return fail_result("mem_catalog: no catalogued asset named '" + name + "'");
        nlohmann::json e = scene.mem.catalog[name];
        e["name"] = name;
        return ok_result("catalogued asset '" + name + "'", e);
    }
    if (action == "remove") {
        const std::string name = jstr(op, "name");
        if (name.empty()) return fail_result("mem_catalog: 'name' is required for remove");
        if (!scene.mem.catalog.contains(name))
            return fail_result("mem_catalog: no catalogued asset named '" + name + "'");
        scene.mem.catalog.erase(name);
        if (scene.mem.lifecycle.contains(name)) scene.mem.lifecycle.erase(name);
        return ok_result("removed '" + name + "' from the catalogue",
                         {{"name", name}, {"count", static_cast<int>(scene.mem.catalog.size())}});
    }
    if (action != "add")
        return fail_result("mem_catalog: action must be 'add', 'get', 'list' or 'remove'");
    const std::string target = jstr(op, "target");
    if (target.empty()) return fail_result("mem_catalog: 'target' (mesh to catalogue) is required");
    // The catalogue name defaults to the mesh's node name.
    std::string name = jstr(op, "name");
    if (name.empty()) name = target;
    const Mesh* mesh = find_mesh(scene, target);
    if (!mesh) return fail_result("mem_catalog: no mesh named '" + target + "'");
    const std::string origin = jstr(op, "origin", "native");
    if (origin != "native" && origin != "external")
        return fail_result("mem_catalog: origin must be 'native' or 'external'");
    std::string tool;
    if (origin == "external") {
        tool = jstr(op, "tool");
        if (tool.empty())
            return fail_result("mem_catalog: an external asset must name its 'tool'");
    }
    const int tick = next_seq(scene.mem);
    nlohmann::json entry;
    entry["kind"] = "mesh";
    entry["target"] = target;
    entry["hash"] = mesh_content_hash(*mesh);
    entry["triangles"] = mesh_triangle_count(*mesh);
    entry["state"] = "draft";
    entry["owner"] = jstr(op, "owner", "kilnz");
    entry["origin"] = origin;
    entry["created_tick"] = tick;
    if (!jstr(op, "recipe").empty()) entry["recipe"] = jstr(op, "recipe");
    scene.mem.catalog[name] = entry;
    scene.mem.lifecycle[name] = {
        {"state", "draft"},
        {"history", nlohmann::json::array({{{"state", "draft"},
                                            {"tick", tick},
                                            {"by", "mem_catalog"},
                                            {"note", "catalogued"}}})}};
    if (origin == "external") {
        scene.mem.labels[name] = {{"origin", "external"},
                                  {"tool", tool},
                                  {"note", "catalogued as external output from " + tool},
                                  {"tick", tick}};
    }
    nlohmann::json data = entry;
    data["name"] = name;
    return ok_result("catalogued '" + name + "' (" +
                         std::to_string(entry.value("triangles", 0)) + " triangles, " + origin + ")",
                     data);
}

// ---------------------------------------------------------------------------
// J03 mem_braid
// ---------------------------------------------------------------------------

MemResult mem_braid_op(Scene& scene, const nlohmann::json& op) {
    const std::string action = jstr(op, "action", "list");
    if (action == "list") {
        return ok_result("braid chain holds " + std::to_string(scene.mem.braid.size()) +
                             " commit(s)",
                         {{"count", static_cast<int>(scene.mem.braid.size())},
                          {"commits", scene.mem.braid},
                          {"head", scene.mem.braid.empty()
                                       ? std::string("")
                                       : scene.mem.braid.back().value("id", std::string(""))}});
    }
    if (action == "verify") {
        nlohmann::json results = nlohmann::json::array();
        std::string expected_parent;
        bool all_ok = true;
        for (const auto& c : scene.mem.braid) {
            nlohmann::json r;
            r["id"] = c.value("id", std::string(""));
            const std::string asset = c.value("asset", std::string(""));
            const std::string parent = c.value("parent", std::string(""));
            bool ok = parent == expected_parent &&
                      c.value("id", std::string("")) == c.value("content_hash", std::string(""));
            std::string reason = "parent linkage and id match the stored content hash";
            if (!ok) {
                reason = "chain broken: parent or id does not match";
            } else if (asset != "<scene>") {
                const Mesh* mesh = find_mesh(scene, asset);
                if (!mesh) {
                    ok = false;
                    reason = "asset '" + asset + "' is gone from the scene; cannot recompute";
                } else if (mesh_content_hash(*mesh) != c.value("content_hash", std::string(""))) {
                    ok = false;
                    reason = "live mesh hash differs from the committed hash";
                } else {
                    reason = "recomputed live mesh hash matches the commit";
                }
            }
            r["verified"] = ok;
            r["reason"] = reason;
            if (!ok) all_ok = false;
            results.push_back(r);
            expected_parent = c.value("id", std::string(""));
        }
        return ok_result(all_ok ? "braid chain verifies: " +
                                      std::to_string(results.size()) + " commit(s) intact"
                                : "braid chain FAILED verification",
                         {{"verified", all_ok},
                          {"count", static_cast<int>(results.size())},
                          {"commits", results}});
    }
    if (action != "commit")
        return fail_result("mem_braid: action must be 'commit', 'list' or 'verify'");
    const std::string asset = jstr(op, "asset");
    const std::string message = jstr(op, "message", "");
    std::string content_hash;
    if (asset.empty() || asset == "<scene>") {
        content_hash = prov_content_hash(scene_to_json(scene));
    } else {
        const Mesh* mesh = find_mesh(scene, asset);
        if (!mesh) return fail_result("mem_braid: no mesh named '" + asset + "'");
        content_hash = mesh_content_hash(*mesh);
    }
    const std::string parent =
        scene.mem.braid.empty() ? std::string("") : scene.mem.braid.back().value("id", std::string(""));
    const int tick = next_seq(scene.mem);
    nlohmann::json commit;
    commit["id"] = content_hash;
    commit["parent"] = parent;
    commit["message"] = message;
    commit["asset"] = asset.empty() ? std::string("<scene>") : asset;
    commit["content_hash"] = content_hash;
    commit["tick"] = tick;
    scene.mem.braid.push_back(commit);
    return ok_result("braid commit " + content_hash.substr(0, 16) + " recorded" +
                         (parent.empty() ? " (chain root)" : " (parent " + parent.substr(0, 16) + ")"),
                     commit);
}

// ---------------------------------------------------------------------------
// J04 mem_skill_capture
// ---------------------------------------------------------------------------

MemResult mem_skill_capture_op(Document& doc, const nlohmann::json& op) {
    Scene& scene = doc.scene;
    const std::string action = jstr(op, "action", "list");
    if (action == "list") {
        nlohmann::json names = nlohmann::json::array();
        for (auto it = scene.mem.skills.begin(); it != scene.mem.skills.end(); ++it)
            names.push_back(it.key());
        return ok_result("learned skills: " + std::to_string(names.size()),
                         {{"count", static_cast<int>(names.size())}, {"skills", names}});
    }
    if (action == "get") {
        const std::string name = jstr(op, "name");
        if (name.empty()) return fail_result("mem_skill_capture: 'name' is required for get");
        if (!scene.mem.skills.contains(name))
            return fail_result("mem_skill_capture: no learned skill named '" + name + "'");
        nlohmann::json data = scene.mem.skills[name];
        data["name"] = name;
        return ok_result("learned skill '" + name + "'", data);
    }
    if (action == "run") {
        const std::string name = jstr(op, "name");
        if (name.empty()) return fail_result("mem_skill_capture: 'name' is required for run");
        if (!scene.mem.skills.contains(name))
            return fail_result("mem_skill_capture: no learned skill named '" + name + "'");
        const nlohmann::json steps = scene.mem.skills[name].value("steps", nlohmann::json::array());
        ApplyOutcome applied = mem_apply_plan_atomic(doc, steps);
        if (!applied.ok)
            return fail_result("mem_skill_capture: skill '" + name + "' failed to run: " +
                               applied.error);
        const int tick = next_seq(scene.mem);
        scene.mem.skills[name]["uses"] = scene.mem.skills[name].value("uses", 0) + 1;
        scene.mem.skills[name]["last_run_tick"] = tick;
        return ok_result("skill '" + name + "' ran: " +
                             std::to_string(steps.size()) + " step(s) applied",
                         {{"name", name},
                          {"steps", static_cast<int>(steps.size())},
                          {"uses", scene.mem.skills[name].value("uses", 0)},
                          {"tick", tick}});
    }
    if (action != "capture")
        return fail_result("mem_skill_capture: action must be 'capture', 'run', 'get' or 'list'");
    const std::string name = jstr(op, "name");
    if (name.empty()) return fail_result("mem_skill_capture: 'name' is required for capture");
    if (scene.mem.skills.contains(name))
        return fail_result("mem_skill_capture: a skill named '" + name + "' already exists");
    // The journal is the only honest source: a skill is the ops that
    // actually ran, in order, with failures excluded.
    std::vector<nlohmann::json> succeeded;
    for (const auto& entry : doc.journal)
        if (entry.value("ok", false) && entry.contains("op") && entry["op"].is_object())
            succeeded.push_back(entry["op"]);
    const int count = jint(op, "count", static_cast<int>(succeeded.size()));
    if (count <= 0) return fail_result("mem_skill_capture: journal holds no successful ops to learn from");
    if (count > static_cast<int>(succeeded.size()))
        return fail_result("mem_skill_capture: journal holds only " +
                           std::to_string(succeeded.size()) + " successful op(s), asked for " +
                           std::to_string(count));
    nlohmann::json steps = nlohmann::json::array();
    for (int i = static_cast<int>(succeeded.size()) - count; i < static_cast<int>(succeeded.size()); ++i)
        steps.push_back(succeeded[static_cast<size_t>(i)]);
    const int tick = next_seq(scene.mem);
    scene.mem.skills[name] = {{"steps", steps},
                              {"source", "journal"},
                              {"uses", 0},
                              {"created_tick", tick},
                              {"last_run_tick", 0}};
    return ok_result("learned skill '" + name + "' from " + std::to_string(count) +
                         " journal op(s)",
                     {{"name", name}, {"steps", count}, {"tick", tick}});
}

// ---------------------------------------------------------------------------
// J05 mem_crew_fanout
// ---------------------------------------------------------------------------

MemResult mem_crew_fanout_op(Document& doc, const nlohmann::json& op) {
    Scene& scene = doc.scene;
    const std::string action = jstr(op, "action", "run");
    if (action == "list") {
        nlohmann::json names = nlohmann::json::array();
        for (auto it = scene.mem.crews.begin(); it != scene.mem.crews.end(); ++it)
            names.push_back(it.key());
        return ok_result("crew fan-outs: " + std::to_string(names.size()),
                         {{"count", static_cast<int>(names.size())}, {"crews", names}});
    }
    if (action != "run")
        return fail_result("mem_crew_fanout: action must be 'run' or 'list'");
    const std::string name = jstr(op, "name", "crew-" + std::to_string(scene.mem.seq + 1));
    if (!op.contains("members") || !op["members"].is_array() || op["members"].empty())
        return fail_result("mem_crew_fanout: 'members' (array of agent names) is required");
    if (!op.contains("briefs") || !op["briefs"].is_array() || op["briefs"].empty())
        return fail_result("mem_crew_fanout: 'briefs' (array of briefs) is required");
    std::vector<std::string> members;
    for (const auto& m : op["members"]) {
        if (!m.is_string() || m.get<std::string>().empty())
            return fail_result("mem_crew_fanout: every member must be a non-empty agent name");
        members.push_back(m.get<std::string>());
    }
    std::vector<std::string> briefs;
    for (const auto& b : op["briefs"]) {
        if (!b.is_string())
            return fail_result("mem_crew_fanout: every brief must be a string");
        // An empty brief is not a client error here: it flows to the
        // member's build and fails there, reported per member.
        briefs.push_back(b.get<std::string>());
    }
    if (scene.mem.crews.contains(name))
        return fail_result("mem_crew_fanout: a fan-out named '" + name + "' already exists");
    nlohmann::json results = nlohmann::json::array();
    int built = 0;
    for (size_t i = 0; i < briefs.size(); ++i) {
        const std::string member = members[i % members.size()];
        nlohmann::json steps;
        std::string error;
        nlohmann::json result;
        result["member"] = member;
        result["brief"] = briefs[i];
        if (!brief_plan_steps(scene, briefs[i], steps, error)) {
            result["status"] = "failed";
            result["reason"] = error;
            results.push_back(result);
            continue;
        }
        const std::set<std::string> before = node_names(scene);
        ApplyOutcome applied = mem_apply_plan_atomic(doc, steps);
        if (!applied.ok) {
            result["status"] = "failed";
            result["reason"] = applied.error;
            results.push_back(result);
            continue;
        }
        // Prefix the member's name onto every mesh the plan added,
        // so the crew's work stays attributable in the scene.
        nlohmann::json meshes = nlohmann::json::array();
        int tris = 0;
        for (auto& node : scene.nodes) {
            if (node.type != NodeType::Mesh || before.count(node.name)) continue;
            std::string prefixed = member + "_" + node.name;
            if (scene.find_node(prefixed) < 0) node.name = prefixed;
            meshes.push_back(node.name);
            if (node.mesh >= 0 && node.mesh < static_cast<int>(scene.meshes.size()))
                tris += mesh_triangle_count(scene.meshes[static_cast<size_t>(node.mesh)]);
        }
        result["status"] = "built";
        result["meshes"] = meshes;
        result["triangles"] = tris;
        ++built;
        results.push_back(result);
    }
    const int tick = next_seq(scene.mem);
    scene.mem.crews[name] = {{"members", op["members"]},
                             {"briefs", op["briefs"]},
                             {"results", results},
                             {"created_tick", tick}};
    return ok_result("crew fan-out '" + name + "': " + std::to_string(built) + " of " +
                         std::to_string(briefs.size()) + " brief(s) built across " +
                         std::to_string(members.size()) + " member(s) (sequential in this engine)",
                     {{"name", name},
                      {"built", built},
                      {"total", static_cast<int>(briefs.size())},
                      {"members", static_cast<int>(members.size())},
                      {"results", results},
                      {"tick", tick}});
}

// ---------------------------------------------------------------------------
// J06 mem_task_split
// ---------------------------------------------------------------------------

MemResult mem_task_split_op(Scene& scene, const nlohmann::json& op) {
    const std::string action = jstr(op, "action", "split");
    if (action == "list") {
        nlohmann::json tasks = nlohmann::json::array();
        for (auto it = scene.mem.tasks.begin(); it != scene.mem.tasks.end(); ++it) {
            nlohmann::json t = it.value();
            t["id"] = it.key();
            tasks.push_back(t);
        }
        return ok_result("split tasks: " + std::to_string(tasks.size()),
                         {{"count", static_cast<int>(tasks.size())}, {"tasks", tasks}});
    }
    if (action != "split")
        return fail_result("mem_task_split: action must be 'split' or 'list'");
    const std::string brief = jstr(op, "brief");
    if (brief.empty()) return fail_result("mem_task_split: 'brief' is required");
    std::vector<std::string> agents;
    if (op.contains("agents") && op["agents"].is_array()) {
        for (const auto& a : op["agents"])
            if (a.is_string() && !a.get<std::string>().empty()) agents.push_back(a.get<std::string>());
    }
    if (agents.empty()) agents.push_back("kilnz");
    nlohmann::json steps;
    std::string error;
    if (!brief_plan_steps(scene, brief, steps, error))
        return fail_result("mem_task_split: " + error);
    // A step depends on the latest earlier task that created a node
    // it references (target / parent / name). Steps that reference
    // nothing new depend on nothing.
    std::map<std::string, std::string> created_by;
    nlohmann::json made = nlohmann::json::array();
    const int tick = next_seq(scene.mem);
    for (size_t i = 0; i < steps.size(); ++i) {
        const nlohmann::json& step = steps[i];
        std::set<std::string> deps;
        for (const char* field : {"target", "parent", "name"}) {
            if (step.contains(field) && step[field].is_string()) {
                auto it = created_by.find(step[field].get<std::string>());
                if (it != created_by.end()) deps.insert(it->second);
            }
        }
        const std::string id = "task-" + std::to_string(scene.mem.seq + 1 + static_cast<int>(i));
        nlohmann::json task;
        task["brief"] = brief;
        task["status"] = "pending";
        task["assignee"] = agents[i % agents.size()];
        task["depends_on"] = nlohmann::json::array();
        for (const auto& d : deps) task["depends_on"].push_back(d);
        task["step"] = step;
        task["result"] = nullptr;
        task["created_tick"] = tick;
        scene.mem.tasks[id] = task;
        nlohmann::json t = task;
        t["id"] = id;
        made.push_back(t);
        // The step's own created node, if it names one, is created
        // by this task for later steps to depend on.
        if (step.contains("name") && step["name"].is_string() &&
            jstr(step, "op") == "create")
            created_by[step["name"].get<std::string>()] = id;
        if (step.contains("target") && step["target"].is_string() &&
            jstr(step, "op") == "create")
            created_by[step["target"].get<std::string>()] = id;
    }
    scene.mem.seq += static_cast<int>(steps.size());
    return ok_result("split '" + brief + "' into " + std::to_string(steps.size()) +
                         " task(s) across " + std::to_string(agents.size()) + " agent(s)",
                     {{"count", static_cast<int>(steps.size())}, {"tasks", made}, {"tick", tick}});
}

// ---------------------------------------------------------------------------
// J07 mem_cross_tool
// ---------------------------------------------------------------------------

MemResult mem_cross_tool_op(Document& doc, const nlohmann::json& op) {
    Scene& scene = doc.scene;
    if (!op.contains("steps") || !op["steps"].is_array() || op["steps"].empty())
        return fail_result("mem_cross_tool: 'steps' (array of {tool, op}) is required");
    const std::string id = "chain-" + std::to_string(scene.mem.seq + 1);
    nlohmann::json done = nlohmann::json::array();
    // Atomic like a transaction: a failed Kilnz step restores the
    // scene snapshot instead of leaving the earlier steps applied.
    const std::string snapshot = scene_to_json(scene).dump();
    const size_t saved_undo = doc.undo.size();
    const size_t saved_journal = doc.journal.size();
    std::string failure;
    {
        MemJournalSuppress guard(doc);
        for (const auto& step : op["steps"]) {
            nlohmann::json rec;
            if (!step.is_object() || !step.contains("tool") || !step["tool"].is_string()) {
                rec = {{"tool", ""}, {"status", "failed"}, {"note", "step names no tool"}};
                done.push_back(rec);
                failure = "mem_cross_tool: every step must name a 'tool'";
                break;
            }
            const std::string tool = step["tool"].get<std::string>();
            rec["tool"] = tool;
            if (tool != "kilnz") {
                // An external step is recorded, never executed and
                // never reported as Kilnz output.
                rec["status"] = "external";
                rec["note"] = "owned by " + tool + "; not executed by kiln";
                if (step.contains("op")) rec["op"] = step["op"];
                done.push_back(rec);
                continue;
            }
            if (!step.contains("op") || !step["op"].is_object()) {
                rec["status"] = "failed";
                rec["note"] = "kilnz step carries no op object";
                done.push_back(rec);
                failure = "mem_cross_tool: a kilnz step must carry an 'op' object";
                break;
            }
            OpResult r = apply_op(doc, step["op"]);
            rec["op"] = step["op"];
            rec["status"] = r.ok ? "done" : "failed";
            rec["note"] = r.message;
            done.push_back(rec);
            if (!r.ok) {
                failure = "mem_cross_tool: kilnz step failed: " + r.message;
                break;
            }
        }
    }
    if (!failure.empty()) {
        nlohmann::json empty;
        scene_from_json(nlohmann::json::parse(snapshot), doc.scene);
        doc.undo.resize(saved_undo);
        doc.journal.resize(saved_journal);
        return fail_result(failure);
    }
    // Collapse the inner undo entries into the wrapper's entry.
    if (doc.undo.size() > saved_undo) doc.undo.resize(saved_undo);
    const int tick = next_seq(scene.mem);
    scene.mem.chains.push_back({{"id", id}, {"steps", done}, {"created_tick", tick}});
    int external = 0;
    for (const auto& s : done)
        if (s.value("status", "") == "external") ++external;
    return ok_result("cross-tool chain '" + id + "': " + std::to_string(done.size()) +
                         " step(s), " + std::to_string(external) + " external (not executed)",
                     {{"id", id}, {"steps", done}, {"tick", tick}});
}

// ---------------------------------------------------------------------------
// J08 mem_fallback_label
// ---------------------------------------------------------------------------

MemResult mem_fallback_label_op(Scene& scene, const nlohmann::json& op) {
    const std::string action = jstr(op, "action", "list");
    if (action == "list") {
        nlohmann::json labels = nlohmann::json::array();
        for (auto it = scene.mem.labels.begin(); it != scene.mem.labels.end(); ++it) {
            nlohmann::json l = it.value();
            l["output"] = it.key();
            labels.push_back(l);
        }
        return ok_result("external-output labels: " + std::to_string(labels.size()),
                         {{"count", static_cast<int>(labels.size())}, {"labels", labels}});
    }
    if (action == "get" || action == "check") {
        const std::string output = jstr(op, "output");
        if (output.empty()) return fail_result("mem_fallback_label: 'output' is required");
        if (!scene.mem.labels.contains(output))
            return ok_result("output '" + output + "' carries no external label",
                             {{"output", output}, {"labelled", false}, {"origin", "native"}});
        nlohmann::json data = scene.mem.labels[output];
        data["output"] = output;
        data["labelled"] = true;
        return ok_result("output '" + output + "' is labelled external (" +
                             data.value("tool", std::string("")) + ")",
                         data);
    }
    if (action != "add")
        return fail_result("mem_fallback_label: action must be 'add', 'get', 'check' or 'list'");
    const std::string output = jstr(op, "output");
    const std::string tool = jstr(op, "tool");
    if (output.empty()) return fail_result("mem_fallback_label: 'output' is required");
    if (tool.empty()) return fail_result("mem_fallback_label: 'tool' is required");
    const int tick = next_seq(scene.mem);
    scene.mem.labels[output] = {{"origin", "external"},
                                {"tool", tool},
                                {"note", jstr(op, "note", "produced by " + tool + ", not by kiln")},
                                {"tick", tick}};
    return ok_result("labelled '" + output + "' as external output from " + tool,
                     {{"output", output}, {"tool", tool}, {"tick", tick}});
}

// ---------------------------------------------------------------------------
// J09 mem_roadmap_report
// ---------------------------------------------------------------------------

MemResult mem_roadmap_report_op(const Scene& scene, const nlohmann::json& op) {
    (void)scene;
    (void)op;
    nlohmann::json fams = registry_families();
    const int novel_built = fams.value("novel_built", 0);
    const int novel_total = fams.value("novel_total", 0);
    nlohmann::json families = nlohmann::json::object();
    for (auto it = fams.begin(); it != fams.end(); ++it) {
        if (it.key().size() == 1 && it.key()[0] >= 'A' && it.key()[0] <= 'M')
            families[it.key()] = it.value();
    }
    return ok_result("P13: " + std::to_string(novel_built) + " of " +
                         std::to_string(novel_total) + " novel features built",
                     {{"novel_built", novel_built},
                      {"novel_total", novel_total},
                      {"parity_built", fams.value("parity_built", 0)},
                      {"parity_total", fams.value("parity_total", 0)},
                      {"families", families},
                      {"ops", static_cast<int>(rpc::op_names().size())},
                      {"opset", live_opset_version()},
                      {"milestone", "v3.0 building"},
                      {"phases",
                       "P13 in progress in this engine; P17 has not started; "
                       "phases beyond P13 are not in the engine and are "
                       "reported as not-in-engine, not guessed"}});
}

// ---------------------------------------------------------------------------
// J10 mem_confidence_handoff
// ---------------------------------------------------------------------------

MemResult mem_confidence_handoff_op(Scene& scene, const nlohmann::json& op) {
    const std::string action = jstr(op, "action", "list");
    if (action == "list") {
        return ok_result("confidence handoffs: " + std::to_string(scene.mem.handoffs.size()),
                         {{"count", static_cast<int>(scene.mem.handoffs.size())},
                          {"handoffs", scene.mem.handoffs}});
    }
    if (action == "get") {
        const std::string id = jstr(op, "id");
        if (id.empty()) return fail_result("mem_confidence_handoff: 'id' is required for get");
        for (const auto& h : scene.mem.handoffs)
            if (h.value("id", std::string("")) == id) return ok_result("handoff '" + id + "'", h);
        return fail_result("mem_confidence_handoff: no handoff with id '" + id + "'");
    }
    if (action != "send")
        return fail_result("mem_confidence_handoff: action must be 'send', 'get' or 'list'");
    const std::string from = jstr(op, "from");
    const std::string to = jstr(op, "to");
    const std::string payload = jstr(op, "payload");
    if (from.empty() || to.empty())
        return fail_result("mem_confidence_handoff: 'from' and 'to' agents are required");
    if (!op.contains("confidence") || !op["confidence"].is_number())
        return fail_result("mem_confidence_handoff: 'confidence' (0-1) is required");
    if (!op.contains("uncertainty") || !op["uncertainty"].is_number())
        return fail_result("mem_confidence_handoff: 'uncertainty' (0-1) is required");
    const double confidence = op["confidence"].get<double>();
    const double uncertainty = op["uncertainty"].get<double>();
    if (confidence < 0.0 || confidence > 1.0)
        return fail_result("mem_confidence_handoff: confidence must be between 0 and 1");
    if (uncertainty < 0.0 || uncertainty > 1.0)
        return fail_result("mem_confidence_handoff: uncertainty must be between 0 and 1");
    const int tick = next_seq(scene.mem);
    const std::string id = "handoff-" + std::to_string(tick);
    nlohmann::json h;
    h["id"] = id;
    h["from"] = from;
    h["to"] = to;
    h["confidence"] = confidence;
    h["uncertainty"] = uncertainty;
    h["payload"] = payload;
    h["tick"] = tick;
    scene.mem.handoffs.push_back(h);
    return ok_result("handoff '" + id + "' sent: " + from + " -> " + to + " (confidence " +
                         std::to_string(confidence) + ", uncertainty " +
                         std::to_string(uncertainty) + ")",
                     h);
}

// ---------------------------------------------------------------------------
// J11 mem_capability_advertise
// ---------------------------------------------------------------------------

MemResult mem_capability_advertise_op(Scene& scene, const nlohmann::json& op) {
    (void)op;
    const int tick = next_seq(scene.mem);
    nlohmann::json ad;
    ad["name"] = "kilnz";
    ad["version"] = live_opset_version();
    ad["ops"] = static_cast<int>(rpc::op_names().size());
    ad["families"] = registry_families();
    ad["hardware"] = "cpu-only, no GPU on this host";
    ad["formats"] = {"glb", "fbx", "obj"};
    ad["tick"] = tick;
    scene.mem.advertisement = ad;
    return ok_result("advertised kilnz capabilities: " +
                         std::to_string(rpc::op_names().size()) + " ops, " +
                         std::to_string(ad["families"].value("novel_built", 0)) +
                         " novel P13 features built",
                     ad);
}

// ---------------------------------------------------------------------------
// J12 mem_failure_log
// ---------------------------------------------------------------------------

MemResult mem_failure_log_op(Scene& scene, const nlohmann::json& op) {
    const std::string action = jstr(op, "action", "list");
    if (action == "list") {
        return ok_result("failures logged: " + std::to_string(scene.mem.failures.size()),
                         {{"count", static_cast<int>(scene.mem.failures.size())},
                          {"failures", scene.mem.failures}});
    }
    if (action == "export") {
        const std::string path = jstr(op, "path");
        if (path.empty()) return fail_result("mem_failure_log: 'path' is required for export");
        std::ofstream out(path, std::ios::binary);
        if (!out) return fail_result("mem_failure_log: cannot write " + path);
        const std::string text = scene.mem.failures.dump(2);
        out << text;
        out.close();
        if (!out) return fail_result("mem_failure_log: failed writing " + path);
        return ok_result("exported " + std::to_string(scene.mem.failures.size()) +
                             " failure(s) to " + path + " (" + std::to_string(text.size()) +
                             " bytes)",
                         {{"path", path},
                          {"count", static_cast<int>(scene.mem.failures.size())},
                          {"bytes", static_cast<int>(text.size())}});
    }
    if (action != "log")
        return fail_result("mem_failure_log: action must be 'log', 'list' or 'export'");
    const std::string message = jstr(op, "message");
    if (message.empty()) return fail_result("mem_failure_log: 'message' is required");
    // Classify with the Family D error taxonomy, so the failure
    // carries its class, retryability and fix op from the start.
    nlohmann::json classification = protocol_classify_error(message);
    const int tick = next_seq(scene.mem);
    nlohmann::json entry;
    entry["tick"] = tick;
    entry["agent"] = jstr(op, "agent", "kilnz");
    entry["failed_op"] = jstr(op, "failed_op", "");
    entry["class"] = classification.value("class", std::string("internal"));
    entry["code"] = classification.value("code", std::string("E_INTERNAL"));
    entry["retryable"] = classification.value("retryable", false);
    entry["fix_op"] = classification.value("fix_op", std::string("proto_status"));
    entry["message"] = message;
    scene.mem.failures.push_back(entry);
    return ok_result("logged failure (" + entry.value("code", std::string("")) + "): " + message,
                     entry);
}

// ---------------------------------------------------------------------------
// J13 mem_recipe_share
// ---------------------------------------------------------------------------

MemResult mem_recipe_share_op(Document& doc, const nlohmann::json& op) {
    Scene& scene = doc.scene;
    const std::string action = jstr(op, "action", "list");
    if (action == "list") {
        nlohmann::json recipes = nlohmann::json::array();
        for (auto it = scene.mem.recipes.begin(); it != scene.mem.recipes.end(); ++it) {
            nlohmann::json r = it.value();
            r["id"] = it.key();
            recipes.push_back(r);
        }
        return ok_result("shared recipes: " + std::to_string(recipes.size()),
                         {{"count", static_cast<int>(recipes.size())}, {"recipes", recipes}});
    }
    if (action == "fetch") {
        const std::string id = jstr(op, "id");
        if (id.empty()) return fail_result("mem_recipe_share: 'id' is required for fetch");
        if (!scene.mem.recipes.contains(id))
            return fail_result("mem_recipe_share: no shared recipe with id '" + id + "'");
        scene.mem.recipes[id]["uses"] = scene.mem.recipes[id].value("uses", 0) + 1;
        nlohmann::json data = scene.mem.recipes[id];
        data["id"] = id;
        return ok_result("fetched recipe '" + id + "' (shared by " +
                             data.value("owner", std::string("")) + ")",
                         data);
    }
    if (action != "share")
        return fail_result("mem_recipe_share: action must be 'share', 'fetch' or 'list'");
    const std::string brief = jstr(op, "brief");
    if (brief.empty()) return fail_result("mem_recipe_share: 'brief' is required");
    nlohmann::json steps;
    if (op.contains("ops") && op["ops"].is_array()) {
        steps = op["ops"];
    } else if (jbool(op, "from_journal", false)) {
        steps = nlohmann::json::array();
        for (const auto& entry : doc.journal)
            if (entry.value("ok", false) && entry.contains("op") && entry["op"].is_object())
                steps.push_back(entry["op"]);
    } else {
        return fail_result("mem_recipe_share: share needs 'ops' or 'from_journal': true");
    }
    if (steps.empty())
        return fail_result("mem_recipe_share: the recipe has no ops to share");
    for (const auto& step : steps) {
        if (!step.is_object() || !step.contains("op") || !step["op"].is_string())
            return fail_result("mem_recipe_share: every recipe step must be an op object");
    }
    const std::string id = jstr(op, "id", "recipe-" + std::to_string(scene.mem.seq + 1));
    if (scene.mem.recipes.contains(id))
        return fail_result("mem_recipe_share: a recipe with id '" + id + "' already exists");
    const int tick = next_seq(scene.mem);
    scene.mem.recipes[id] = {{"brief", brief},
                             {"ops", steps},
                             {"owner", jstr(op, "owner", "kilnz")},
                             {"shared", true},
                             {"uses", 0},
                             {"created_tick", tick}};
    return ok_result("shared recipe '" + id + "': '" + brief + "' as " +
                         std::to_string(steps.size()) + " op(s)",
                     {{"id", id}, {"steps", static_cast<int>(steps.size())}, {"tick", tick}});
}

// ---------------------------------------------------------------------------
// J14 mem_dedup
// ---------------------------------------------------------------------------

MemResult mem_dedup_op(Scene& scene, const nlohmann::json& op) {
    const std::string action = jstr(op, "action", "report");
    // Group catalogued assets by content hash. The first entry by
    // creation tick keeps the asset; the rest are its duplicates.
    std::map<std::string, std::vector<std::string>> by_hash;
    for (auto it = scene.mem.catalog.begin(); it != scene.mem.catalog.end(); ++it)
        by_hash[it.value().value("hash", std::string(""))].push_back(it.key());
    nlohmann::json groups = nlohmann::json::array();
    int duplicate_count = 0;
    for (auto& kv : by_hash) {
        if (kv.second.size() < 2) continue;
        std::sort(kv.second.begin(), kv.second.end(), [&](const std::string& a, const std::string& b) {
            return scene.mem.catalog[a].value("created_tick", 0) <
                   scene.mem.catalog[b].value("created_tick", 0);
        });
        nlohmann::json g;
        g["hash"] = kv.first;
        g["kept"] = kv.second.front();
        nlohmann::json dups = nlohmann::json::array();
        for (size_t i = 1; i < kv.second.size(); ++i) dups.push_back(kv.second[i]);
        g["duplicates"] = dups;
        duplicate_count += static_cast<int>(kv.second.size()) - 1;
        groups.push_back(g);
    }
    if (action == "report") {
        return ok_result("dedup scan: " + std::to_string(groups.size()) +
                             " duplicate group(s), " + std::to_string(duplicate_count) +
                             " duplicate asset(s)",
                         {{"groups", groups},
                          {"group_count", static_cast<int>(groups.size())},
                          {"duplicate_count", duplicate_count}});
    }
    if (action != "mark")
        return fail_result("mem_dedup: action must be 'report' or 'mark'");
    for (const auto& g : groups) {
        const std::string kept = g.value("kept", std::string(""));
        for (const auto& d : g["duplicates"])
            scene.mem.catalog[d.get<std::string>()]["duplicate_of"] = kept;
    }
    return ok_result("marked " + std::to_string(duplicate_count) +
                         " duplicate asset(s) across " + std::to_string(groups.size()) +
                         " group(s); the first catalogued entry of each group is kept",
                     {{"groups", groups},
                      {"group_count", static_cast<int>(groups.size())},
                      {"duplicate_count", duplicate_count}});
}

// ---------------------------------------------------------------------------
// J15 mem_request_queue
// ---------------------------------------------------------------------------

/// Round-robin fair order over queued requests: group by agent in
/// submission order, then interleave one per agent per round, so a
/// single agent's burst cannot starve the queue.
std::vector<std::string> fair_queue_order(const MemState& m) {
    std::map<std::string, std::vector<std::string>> by_agent;
    std::vector<std::string> agents;
    for (auto it = m.requests.begin(); it != m.requests.end(); ++it) {
        if (it.value().value("status", std::string("")) != "queued") continue;
        const std::string agent = it.value().value("agent", std::string(""));
        if (!by_agent.count(agent)) agents.push_back(agent);
        by_agent[agent].push_back(it.key());
    }
    for (auto& kv : by_agent)
        std::sort(kv.second.begin(), kv.second.end(), [&](const std::string& a, const std::string& b) {
            return m.requests[a].value("created_tick", 0) < m.requests[b].value("created_tick", 0);
        });
    std::vector<std::string> order;
    size_t round = 0;
    bool added = true;
    while (added) {
        added = false;
        for (const auto& agent : agents) {
            const auto& list = by_agent[agent];
            if (round < list.size()) {
                order.push_back(list[round]);
                added = true;
            }
        }
        ++round;
    }
    return order;
}

MemResult mem_request_queue_op(Document& doc, const nlohmann::json& op) {
    Scene& scene = doc.scene;
    const std::string action = jstr(op, "action", "list");
    if (action == "list") {
        const std::vector<std::string> order = fair_queue_order(scene.mem);
        nlohmann::json requests = nlohmann::json::array();
        for (auto it = scene.mem.requests.begin(); it != scene.mem.requests.end(); ++it) {
            nlohmann::json r = it.value();
            r["id"] = it.key();
            requests.push_back(r);
        }
        nlohmann::json next = nullptr;
        if (!order.empty()) next = order.front();
        return ok_result("request queue: " + std::to_string(order.size()) +
                             " queued, next is " + (next.is_null() ? "none" : next.get<std::string>()),
                         {{"queued", static_cast<int>(order.size())},
                          {"next", next},
                          {"fair_order", order},
                          {"requests", requests}});
    }
    if (action == "get") {
        const std::string id = jstr(op, "id");
        if (id.empty()) return fail_result("mem_request_queue: 'id' is required for get");
        if (!scene.mem.requests.contains(id))
            return fail_result("mem_request_queue: no request with id '" + id + "'");
        nlohmann::json data = scene.mem.requests[id];
        data["id"] = id;
        return ok_result("request '" + id + "'", data);
    }
    if (action == "submit") {
        const std::string agent = jstr(op, "agent");
        const std::string brief = jstr(op, "brief");
        if (agent.empty()) return fail_result("mem_request_queue: 'agent' is required");
        if (brief.empty()) return fail_result("mem_request_queue: 'brief' is required");
        const std::string priority = jstr(op, "priority", "normal");
        if (priority != "low" && priority != "normal" && priority != "high" &&
            priority != "urgent")
            return fail_result("mem_request_queue: priority must be low, normal, high or urgent");
        const int tick = next_seq(scene.mem);
        const std::string id = "req-" + std::to_string(tick);
        scene.mem.requests[id] = {{"agent", agent},
                                  {"brief", brief},
                                  {"status", "queued"},
                                  {"asset", nullptr},
                                  {"reason", ""},
                                  {"priority", priority},
                                  {"created_tick", tick},
                                  {"fulfilled_tick", 0}};
        return ok_result("request '" + id + "' queued from " + agent + ": '" + brief + "'",
                         {{"id", id}, {"tick", tick}});
    }
    if (action == "claim") {
        const std::string id = jstr(op, "id");
        const std::string agent = jstr(op, "agent", "kilnz");
        if (id.empty()) return fail_result("mem_request_queue: 'id' is required for claim");
        if (!scene.mem.requests.contains(id))
            return fail_result("mem_request_queue: no request with id '" + id + "'");
        if (scene.mem.requests[id].value("status", std::string("")) != "queued")
            return fail_result("mem_request_queue: request '" + id + "' is not queued (status " +
                               scene.mem.requests[id].value("status", std::string("")) + ")");
        scene.mem.requests[id]["status"] = "claimed";
        scene.mem.requests[id]["claimed_by"] = agent;
        return ok_result("request '" + id + "' claimed by " + agent, {{"id", id}});
    }
    if (action == "refuse") {
        const std::string id = jstr(op, "id");
        const std::string reason = jstr(op, "reason");
        if (id.empty()) return fail_result("mem_request_queue: 'id' is required for refuse");
        if (!scene.mem.requests.contains(id))
            return fail_result("mem_request_queue: no request with id '" + id + "'");
        const std::string status = scene.mem.requests[id].value("status", std::string(""));
        if (status != "queued" && status != "claimed")
            return fail_result("mem_request_queue: request '" + id + "' is already " + status);
        if (reason.empty()) return fail_result("mem_request_queue: 'reason' is required for refuse");
        scene.mem.requests[id]["status"] = "refused";
        scene.mem.requests[id]["reason"] = reason;
        return ok_result("request '" + id + "' refused: " + reason, {{"id", id}});
    }
    if (action != "fulfil")
        return fail_result("mem_request_queue: action must be 'submit', 'list', 'get', "
                           "'claim', 'fulfil' or 'refuse'");
    const std::string id = jstr(op, "id");
    if (id.empty()) return fail_result("mem_request_queue: 'id' is required for fulfil");
    if (!scene.mem.requests.contains(id))
        return fail_result("mem_request_queue: no request with id '" + id + "'");
    nlohmann::json& req = scene.mem.requests[id];
    const std::string status = req.value("status", std::string(""));
    if (status != "queued" && status != "claimed")
        return fail_result("mem_request_queue: request '" + id + "' is already " + status);
    const std::string agent = req.value("agent", std::string(""));
    const std::string brief = req.value("brief", std::string(""));
    nlohmann::json steps;
    std::string error;
    if (!brief_plan_steps(scene, brief, steps, error))
        return fail_result("mem_request_queue: request '" + id + "' cannot be built: " + error);
    // Measure on a fresh Document first, so the quota decision is
    // made before anything touches the live scene: an over-quota
    // fulfil is refused with the numbers named, and usage is
    // consumed only by a successful fulfil.
    Document probe;
    ApplyOutcome probe_build = mem_apply_plan_atomic(probe, steps);
    if (!probe_build.ok)
        return fail_result("mem_request_queue: request '" + id + "' failed to build: " +
                           probe_build.error);
    int probe_tris = scene_triangle_count(probe.scene);
    std::string probe_asset;
    for (const auto& node : probe.scene.nodes) {
        if (node.type == NodeType::Mesh) {
            probe_asset = node.name;
            break;
        }
    }
    if (probe_asset.empty())
        return fail_result("mem_request_queue: the brief built no mesh to fulfil with");
    // Quota is enforced here, at fulfil time, not at submit.
    if (scene.mem.quotas.contains(agent)) {
        const nlohmann::json& q = scene.mem.quotas[agent];
        const int max_assets = q.value("max_assets", 0);
        const int max_tris = q.value("max_triangles", 0);
        if (max_assets > 0 && q.value("used_assets", 0) + 1 > max_assets)
            return fail_result("mem_request_queue: agent '" + agent + "' is over its asset quota (" +
                               std::to_string(q.value("used_assets", 0)) + " of " +
                               std::to_string(max_assets) + " used)");
        if (max_tris > 0 && q.value("used_triangles", 0) + probe_tris > max_tris)
            return fail_result("mem_request_queue: fulfilling '" + id + "' would exceed agent '" +
                               agent + "'s triangle quota (" +
                               std::to_string(q.value("used_triangles", 0) + probe_tris) +
                               " of " + std::to_string(max_tris) + " used)");
    }
    const std::set<std::string> before = node_names(scene);
    ApplyOutcome applied = mem_apply_plan_atomic(doc, steps);
    if (!applied.ok)
        return fail_result("mem_request_queue: request '" + id + "' failed to build: " +
                           applied.error);
    // The fulfilled asset is the first mesh the plan added; it is
    // catalogued, put in draft lifecycle, and labelled native.
    std::string asset;
    int tris = 0;
    for (const auto& node : scene.nodes) {
        if (node.type != NodeType::Mesh || before.count(node.name)) continue;
        if (asset.empty()) asset = node.name;
        if (node.mesh >= 0 && node.mesh < static_cast<int>(scene.meshes.size()))
            tris += mesh_triangle_count(scene.meshes[static_cast<size_t>(node.mesh)]);
    }
    if (asset.empty())
        return fail_result("mem_request_queue: the brief built no mesh to fulfil with");
    const int tick = next_seq(scene.mem);
    req["status"] = "fulfilled";
    req["asset"] = asset;
    req["fulfilled_tick"] = tick;
    const Mesh* mesh = find_mesh(scene, asset);
    if (mesh) {
        scene.mem.catalog[asset] = {{"kind", "mesh"},
                                    {"target", asset},
                                    {"hash", mesh_content_hash(*mesh)},
                                    {"triangles", mesh_triangle_count(*mesh)},
                                    {"state", "draft"},
                                    {"owner", agent},
                                    {"origin", "native"},
                                    {"created_tick", tick},
                                    {"recipe", "request:" + id}};
        scene.mem.lifecycle[asset] = {
            {"state", "draft"},
            {"history", nlohmann::json::array({{{"state", "draft"},
                                                {"tick", tick},
                                                {"by", "mem_request_queue"},
                                                {"note", "fulfilled " + id}}})}};
    }
    if (scene.mem.quotas.contains(agent)) {
        scene.mem.quotas[agent]["used_assets"] =
            scene.mem.quotas[agent].value("used_assets", 0) + 1;
        scene.mem.quotas[agent]["used_triangles"] =
            scene.mem.quotas[agent].value("used_triangles", 0) + tris;
    }
    return ok_result("request '" + id + "' fulfilled for " + agent + ": '" + asset + "' (" +
                         std::to_string(tris) + " triangles)",
                     {{"id", id}, {"asset", asset}, {"triangles", tris}, {"tick", tick}});
}

// ---------------------------------------------------------------------------
// J16 mem_request_protocol
// ---------------------------------------------------------------------------

MemResult mem_request_protocol_op(const Scene& scene, const nlohmann::json& op) {
    (void)scene;
    if (!op.contains("request") || !op["request"].is_object())
        return fail_result("mem_request_protocol: 'request' (object) is required to validate");
    const nlohmann::json& req = op["request"];
    nlohmann::json errors = nlohmann::json::array();
    if (!req.contains("agent") || !req["agent"].is_string() || req["agent"].get<std::string>().empty())
        errors.push_back("agent: required, non-empty string");
    if (!req.contains("brief") || !req["brief"].is_string() || req["brief"].get<std::string>().empty())
        errors.push_back("brief: required, non-empty string");
    if (req.contains("priority")) {
        if (!req["priority"].is_string())
            errors.push_back("priority: must be a string (low, normal, high, urgent)");
        else {
            const std::string p = req["priority"].get<std::string>();
            if (p != "low" && p != "normal" && p != "high" && p != "urgent")
                errors.push_back("priority: '" + p + "' is not low, normal, high or urgent");
        }
    }
    if (req.contains("asset_type") && (!req["asset_type"].is_string() ||
                                       req["asset_type"].get<std::string>().empty()))
        errors.push_back("asset_type: must be a non-empty string when given");
    if (req.contains("budget")) {
        if (!req["budget"].is_object())
            errors.push_back("budget: must be an object {max_tris, max_assets}");
        else {
            if (req["budget"].contains("max_tris") &&
                (!req["budget"]["max_tris"].is_number_integer() ||
                 req["budget"]["max_tris"].get<int>() <= 0))
                errors.push_back("budget.max_tris: must be a positive integer when given");
            if (req["budget"].contains("max_assets") &&
                (!req["budget"]["max_assets"].is_number_integer() ||
                 req["budget"]["max_assets"].get<int>() <= 0))
                errors.push_back("budget.max_assets: must be a positive integer when given");
        }
    }
    // Unknown fields are refused, not ignored: a request the queue
    // cannot understand must not slip through silently.
    for (auto it = req.begin(); it != req.end(); ++it) {
        const std::string key = it.key();
        if (key != "agent" && key != "brief" && key != "priority" && key != "asset_type" &&
            key != "budget")
            errors.push_back(key + ": unknown field");
    }
    const bool valid = errors.empty();
    return ok_result(valid ? "request is valid against the asset-request schema"
                           : "request is invalid: " + std::to_string(errors.size()) +
                                 " problem(s)",
                     {{"valid", valid}, {"errors", errors}});
}

// ---------------------------------------------------------------------------
// J17 mem_quota
// ---------------------------------------------------------------------------

MemResult mem_quota_op(Scene& scene, const nlohmann::json& op) {
    const std::string action = jstr(op, "action", "get");
    if (action == "list") {
        nlohmann::json quotas = nlohmann::json::array();
        for (auto it = scene.mem.quotas.begin(); it != scene.mem.quotas.end(); ++it) {
            nlohmann::json q = it.value();
            q["agent"] = it.key();
            quotas.push_back(q);
        }
        return ok_result("quotas: " + std::to_string(quotas.size()) + " agent(s)",
                         {{"count", static_cast<int>(quotas.size())}, {"quotas", quotas}});
    }
    const std::string agent = jstr(op, "agent");
    if (agent.empty()) return fail_result("mem_quota: 'agent' is required");
    if (action == "set") {
        const int max_assets = jint(op, "max_assets", -1);
        const int max_tris = jint(op, "max_triangles", -1);
        if (max_assets < 0 && max_tris < 0)
            return fail_result("mem_quota: set needs 'max_assets' and/or 'max_triangles' (>= 0; 0 is unlimited)");
        if (!scene.mem.quotas.contains(agent))
            scene.mem.quotas[agent] = {{"max_assets", 0}, {"max_triangles", 0},
                                       {"used_assets", 0}, {"used_triangles", 0}};
        if (max_assets >= 0) scene.mem.quotas[agent]["max_assets"] = max_assets;
        if (max_tris >= 0) scene.mem.quotas[agent]["max_triangles"] = max_tris;
        nlohmann::json data = scene.mem.quotas[agent];
        data["agent"] = agent;
        return ok_result("quota set for '" + agent + "'", data);
    }
    if (action == "consume") {
        if (!scene.mem.quotas.contains(agent))
            return fail_result("mem_quota: no quota set for '" + agent + "' (set one first)");
        const int assets = jint(op, "assets", 0);
        const int tris = jint(op, "triangles", 0);
        if (assets < 0 || tris < 0)
            return fail_result("mem_quota: consume needs non-negative 'assets'/'triangles'");
        nlohmann::json& q = scene.mem.quotas[agent];
        if (q.value("max_assets", 0) > 0 &&
            q.value("used_assets", 0) + assets > q.value("max_assets", 0))
            return fail_result("mem_quota: '" + agent + "' would exceed its asset quota");
        if (q.value("max_triangles", 0) > 0 &&
            q.value("used_triangles", 0) + tris > q.value("max_triangles", 0))
            return fail_result("mem_quota: '" + agent + "' would exceed its triangle quota");
        q["used_assets"] = q.value("used_assets", 0) + assets;
        q["used_triangles"] = q.value("used_triangles", 0) + tris;
        nlohmann::json data = q;
        data["agent"] = agent;
        data["remaining_assets"] = q.value("max_assets", 0) == 0
                                       ? -1
                                       : q.value("max_assets", 0) - q.value("used_assets", 0);
        data["remaining_triangles"] = q.value("max_triangles", 0) == 0
                                          ? -1
                                          : q.value("max_triangles", 0) - q.value("used_triangles", 0);
        return ok_result("consumed " + std::to_string(assets) + " asset(s), " +
                             std::to_string(tris) + " triangle(s) for '" + agent + "'",
                         data);
    }
    if (action == "get" || action == "check") {
        if (!scene.mem.quotas.contains(agent))
            return ok_result("no quota set for '" + agent + "' (unlimited)",
                             {{"agent", agent}, {"limited", false}});
        nlohmann::json q = scene.mem.quotas[agent];
        const int assets = jint(op, "assets", 0);
        const int tris = jint(op, "triangles", 0);
        const bool allowed =
            (q.value("max_assets", 0) == 0 ||
             q.value("used_assets", 0) + assets <= q.value("max_assets", 0)) &&
            (q.value("max_triangles", 0) == 0 ||
             q.value("used_triangles", 0) + tris <= q.value("max_triangles", 0));
        q["agent"] = agent;
        q["limited"] = true;
        q["remaining_assets"] = q.value("max_assets", 0) == 0
                                    ? -1
                                    : q.value("max_assets", 0) - q.value("used_assets", 0);
        q["remaining_triangles"] = q.value("max_triangles", 0) == 0
                                       ? -1
                                       : q.value("max_triangles", 0) - q.value("used_triangles", 0);
        q["allowed"] = allowed;
        return ok_result(allowed ? "within quota for '" + agent + "'"
                                 : "'" + agent + "' would exceed quota",
                         q);
    }
    return fail_result("mem_quota: action must be 'set', 'get', 'check', 'consume' or 'list'");
}

// ---------------------------------------------------------------------------
// J18 mem_lifecycle
// ---------------------------------------------------------------------------

MemResult mem_lifecycle_op(Scene& scene, const nlohmann::json& op) {
    const std::string action = jstr(op, "action", "list");
    if (action == "list") {
        nlohmann::json assets = nlohmann::json::array();
        for (auto it = scene.mem.lifecycle.begin(); it != scene.mem.lifecycle.end(); ++it) {
            nlohmann::json l = it.value();
            l["asset"] = it.key();
            assets.push_back(l);
        }
        return ok_result("lifecycle states: " + std::to_string(assets.size()) + " asset(s)",
                         {{"count", static_cast<int>(assets.size())}, {"assets", assets}});
    }
    if (action == "get") {
        const std::string asset = jstr(op, "asset");
        if (asset.empty()) return fail_result("mem_lifecycle: 'asset' is required for get");
        if (!scene.mem.lifecycle.contains(asset))
            return fail_result("mem_lifecycle: no lifecycle record for '" + asset + "'");
        nlohmann::json data = scene.mem.lifecycle[asset];
        data["asset"] = asset;
        return ok_result("lifecycle for '" + asset + "': " +
                             data.value("state", std::string("")),
                         data);
    }
    if (action != "transition")
        return fail_result("mem_lifecycle: action must be 'transition', 'get' or 'list'");
    const std::string asset = jstr(op, "asset");
    const std::string to = jstr(op, "to");
    if (asset.empty()) return fail_result("mem_lifecycle: 'asset' is required");
    if (to.empty()) return fail_result("mem_lifecycle: 'to' state is required");
    static const std::map<std::string, std::vector<std::string>> kAllowed = {
        {"draft", {"review", "archived"}},
        {"review", {"published", "draft"}},
        {"published", {"archived"}},
        {"archived", {"draft"}},
    };
    if (!kAllowed.count(to))
        return fail_result("mem_lifecycle: unknown state '" + to +
                           "' (draft, review, published, archived)");
    if (!scene.mem.lifecycle.contains(asset)) {
        if (!scene.mem.catalog.contains(asset))
            return fail_result("mem_lifecycle: no lifecycle record or catalogued asset named '" +
                               asset + "'");
        const int tick0 = next_seq(scene.mem);
        scene.mem.lifecycle[asset] = {
            {"state", "draft"},
            {"history", nlohmann::json::array({{{"state", "draft"},
                                                {"tick", tick0},
                                                {"by", "mem_lifecycle"},
                                                {"note", "record created"}}})}};
    }
    const std::string from = scene.mem.lifecycle[asset].value("state", std::string("draft"));
    const auto& allowed = kAllowed.at(from);
    if (std::find(allowed.begin(), allowed.end(), to) == allowed.end()) {
        std::string list;
        for (size_t i = 0; i < allowed.size(); ++i) {
            if (i) list += ", ";
            list += allowed[i];
        }
        return fail_result("mem_lifecycle: cannot move '" + asset + "' from " + from + " to " +
                           to + " (allowed: " + list + ")");
    }
    const int tick = next_seq(scene.mem);
    scene.mem.lifecycle[asset]["state"] = to;
    scene.mem.lifecycle[asset]["history"].push_back({{"state", to},
                                                     {"tick", tick},
                                                     {"by", jstr(op, "by", "kilnz")},
                                                     {"note", jstr(op, "note", "")}});
    if (scene.mem.catalog.contains(asset)) scene.mem.catalog[asset]["state"] = to;
    return ok_result("'" + asset + "' moved " + from + " -> " + to,
                     {{"asset", asset}, {"from", from}, {"to", to}, {"tick", tick}});
}

// ---------------------------------------------------------------------------
// J19 mem_release_bundle
// ---------------------------------------------------------------------------

MemResult mem_release_bundle_op(Scene& scene, const nlohmann::json& op) {
    const std::string action = jstr(op, "action", "list");
    if (action == "list") {
        nlohmann::json bundles = nlohmann::json::array();
        for (auto it = scene.mem.bundles.begin(); it != scene.mem.bundles.end(); ++it) {
            nlohmann::json b = it.value();
            b["id"] = it.key();
            bundles.push_back(b);
        }
        return ok_result("release bundles: " + std::to_string(bundles.size()),
                         {{"count", static_cast<int>(bundles.size())}, {"bundles", bundles}});
    }
    if (action == "verify") {
        const std::string id = jstr(op, "id");
        if (id.empty()) return fail_result("mem_release_bundle: 'id' is required for verify");
        if (!scene.mem.bundles.contains(id))
            return fail_result("mem_release_bundle: no bundle with id '" + id + "'");
        const nlohmann::json& bundle = scene.mem.bundles[id];
        nlohmann::json manifest = bundle.value("manifest", nlohmann::json::object());
        const std::string recomputed = prov_content_hash(manifest);
        bool ok = recomputed == bundle.value("manifest_hash", std::string(""));
        std::string reason = ok ? "manifest hash recomputes" : "manifest hash mismatch";
        nlohmann::json assets = nlohmann::json::array();
        for (const auto& a : bundle.value("assets", nlohmann::json::array())) {
            const std::string name = a.value("name", std::string(""));
            nlohmann::json ar;
            ar["name"] = name;
            // The live lookup uses the node name the asset was
            // catalogued from, which can differ from the catalogue
            // name (e.g. catalogue name "ball" for node "Ball").
            const Mesh* mesh = find_mesh(scene, a.value("target", name));
            if (!mesh) {
                ar["live"] = false;
                ar["reason"] = "asset is gone from the scene";
                ok = false;
                if (reason == "manifest hash recomputes") reason = "an asset is gone from the scene";
            } else if (mesh_content_hash(*mesh) != a.value("hash", std::string(""))) {
                ar["live"] = false;
                ar["reason"] = "live mesh hash differs from the bundled hash";
                ok = false;
                if (reason == "manifest hash recomputes") reason = "a bundled asset changed";
            } else {
                ar["live"] = true;
                ar["reason"] = "live hash matches the bundle";
            }
            assets.push_back(ar);
        }
        return ok_result(ok ? "bundle '" + id + "' verifies"
                            : "bundle '" + id + "' FAILED verification: " + reason,
                         {{"id", id}, {"verified", ok}, {"reason", reason}, {"assets", assets}});
    }
    if (action != "create")
        return fail_result("mem_release_bundle: action must be 'create', 'list' or 'verify'");
    if (!op.contains("assets") || !op["assets"].is_array() || op["assets"].empty())
        return fail_result("mem_release_bundle: 'assets' (array of catalogued names) is required");
    nlohmann::json manifest_assets = nlohmann::json::array();
    for (const auto& a : op["assets"]) {
        if (!a.is_string())
            return fail_result("mem_release_bundle: every asset must be a catalogued name");
        const std::string name = a.get<std::string>();
        if (!scene.mem.catalog.contains(name))
            return fail_result("mem_release_bundle: '" + name + "' is not in the catalogue");
        nlohmann::json entry = scene.mem.catalog[name];
        entry["name"] = name;
        manifest_assets.push_back(entry);
    }
    const int tick = next_seq(scene.mem);
    const std::string id = jstr(op, "id", "bundle-" + std::to_string(tick));
    if (scene.mem.bundles.contains(id))
        return fail_result("mem_release_bundle: a bundle with id '" + id + "' already exists");
    nlohmann::json manifest;
    manifest["id"] = id;
    manifest["assets"] = manifest_assets;
    manifest["provenance"] = {{"opset", live_opset_version()},
                              {"created_tick", tick},
                              {"tool", "kilnz"}};
    const std::string hash = prov_content_hash(manifest);
    scene.mem.bundles[id] = {{"assets", manifest_assets},
                             {"manifest", manifest},
                             {"manifest_hash", hash},
                             {"provenance", manifest["provenance"]},
                             {"created_tick", tick}};
    nlohmann::json data = scene.mem.bundles[id];
    data["id"] = id;
    if (op.contains("path") && op["path"].is_string() && !op["path"].get<std::string>().empty()) {
        const std::string path = op["path"].get<std::string>();
        std::ofstream out(path, std::ios::binary);
        if (!out) return fail_result("mem_release_bundle: cannot write " + path);
        const std::string text = manifest.dump(2);
        out << text;
        out.close();
        if (!out) return fail_result("mem_release_bundle: failed writing " + path);
        data["path"] = path;
        data["bytes"] = static_cast<int>(text.size());
    }
    return ok_result("release bundle '" + id + "' created: " +
                         std::to_string(manifest_assets.size()) + " asset(s), manifest " +
                         hash.substr(0, 16),
                     data);
}

// ---------------------------------------------------------------------------
// J20 mem_trump
// ---------------------------------------------------------------------------

MemResult mem_trump_op(Scene& scene, const nlohmann::json& op) {
    const std::string action = jstr(op, "action", "list");
    if (action == "list") {
        nlohmann::json decisions = nlohmann::json::array();
        for (auto it = scene.mem.trumps.begin(); it != scene.mem.trumps.end(); ++it) {
            nlohmann::json d = it.value();
            d["task"] = it.key();
            decisions.push_back(d);
        }
        return ok_result("trump decisions: " + std::to_string(decisions.size()),
                         {{"count", static_cast<int>(decisions.size())}, {"decisions", decisions}});
    }
    if (action == "get") {
        const std::string task = jstr(op, "task");
        if (task.empty()) return fail_result("mem_trump: 'task' is required for get");
        if (!scene.mem.trumps.contains(task))
            return ok_result("no trump decision recorded for '" + task + "'",
                             {{"task", task}, {"decided", false}});
        nlohmann::json data = scene.mem.trumps[task];
        data["task"] = task;
        data["decided"] = true;
        return ok_result("trump decision for '" + task + "': " +
                             data.value("decision", std::string("")),
                         data);
    }
    if (action != "decide")
        return fail_result("mem_trump: action must be 'decide', 'get' or 'list'");
    const std::string task = jstr(op, "task");
    const std::string decision = jstr(op, "decision");
    const std::string reason = jstr(op, "reason");
    if (task.empty()) return fail_result("mem_trump: 'task' is required");
    if (decision != "native" && decision != "delegated")
        return fail_result("mem_trump: 'decision' must be 'native' or 'delegated'");
    if (reason.empty()) return fail_result("mem_trump: 'reason' is required");
    const int tick = next_seq(scene.mem);
    if (scene.mem.trumps.contains(task) && !jbool(op, "override", false)) {
        const std::string existing = scene.mem.trumps[task].value("decision", std::string(""));
        return fail_result("mem_trump: '" + task + "' is already decided (" + existing +
                           "); pass 'override': true with a new reason to change it");
    }
    nlohmann::json entry;
    entry["decision"] = decision;
    entry["reason"] = reason;
    entry["tick"] = tick;
    entry["agent"] = jstr(op, "agent", "kilnz");
    entry["history"] = nlohmann::json::array();
    if (scene.mem.trumps.contains(task)) {
        nlohmann::json old = scene.mem.trumps[task];
        old.erase("history");
        entry["history"] = scene.mem.trumps[task].value("history", nlohmann::json::array());
        entry["history"].push_back(old);
    }
    scene.mem.trumps[task] = entry;
    return ok_result("trump decision for '" + task + "': " + decision + " (" + reason + ")" +
                         (jbool(op, "override", false) ? " [override of an earlier decision]" : ""),
                     {{"task", task}, {"decision", decision}, {"tick", tick}});
}

}  // namespace kiln
