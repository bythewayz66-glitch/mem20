// v5 slice 9 — provenance depth + collaboration merge. See lineage.hpp.

#include "lineage.hpp"

#include "../ops/ops.hpp"
#include "declared.hpp"
#include "prov.hpp"
#include "scene.hpp"

#include <algorithm>
#include <cmath>
#include <map>
#include <set>

namespace kiln {
namespace {

using nlohmann::json;

LineageResult fail(const std::string& msg) {
    LineageResult r;
    r.ok = false;
    r.message = msg;
    return r;
}

LineageResult ok(const std::string& msg, json data) {
    LineageResult r;
    r.ok = true;
    r.message = msg;
    r.data = std::move(data);
    return r;
}

std::string str_param(const json& op, const char* key,
                      const std::string& dflt = "") {
    if (op.contains(key) && op[key].is_string())
        return op[key].get<std::string>();
    return dflt;
}

int int_param(const json& op, const char* key, int dflt) {
    if (op.contains(key) && op[key].is_number())
        return static_cast<int>(op[key].get<double>());
    return dflt;
}

bool bool_param(const json& op, const char* key, bool dflt) {
    if (op.contains(key) && op[key].is_boolean())
        return op[key].get<bool>();
    return dflt;
}

std::string actor_of_op(const json& op) {
    std::string a = str_param(op, "actor");
    return a.empty() ? "unknown" : a;
}

// --- scene JSON helpers ----------------------------------------------------

// A snapshot/branch scene: full scene JSON with provenance and
// protocol state stripped, so snapshots never nest inside themselves
// and hashes compare model state, not bookkeeping.
json stripped_scene_json(const Scene& s) {
    json j = scene_to_json(s);
    j.erase("provenance");
    j.erase("protocol");
    return j;
}

json& lineage_state(Scene& s) {
    json& lin = s.provenance.lineage;
    if (!lin.is_object()) lin = json::object();
    if (!lin.contains("snapshots") || !lin["snapshots"].is_object())
        lin["snapshots"] = json::object();
    if (!lin.contains("merges") || !lin["merges"].is_array())
        lin["merges"] = json::array();
    if (!lin.contains("audits") || !lin["audits"].is_array())
        lin["audits"] = json::array();
    if (!lin.contains("pending_merge")) lin["pending_merge"] = nullptr;
    if (!lin.contains("current_branch") ||
        !lin["current_branch"].is_string())
        lin["current_branch"] = "main";
    return lin;
}

const json& lineage_state_ro(const Scene& s) {
    static const json kEmpty = json::object();
    return s.provenance.lineage.is_object() ? s.provenance.lineage : kEmpty;
}

// Resolve a snapshot/branch name (or "live") to its scene JSON.
bool resolve_scene(Document& doc, const std::string& name, json& out,
                   std::string& err) {
    if (name.empty() || name == "live") {
        out = stripped_scene_json(doc.scene);
        return true;
    }
    const json& lin = lineage_state_ro(doc.scene);
    if (lin.contains("snapshots") && lin["snapshots"].is_object() &&
        lin["snapshots"].contains(name)) {
        const json& snap = lin["snapshots"][name];
        if (snap.contains("scene") && snap["scene"].is_object()) {
            out = snap["scene"];
            return true;
        }
        err = "snapshot '" + name + "' has no stored scene";
        return false;
    }
    err = "unknown snapshot/branch '" + name +
          "' (snapshot_list names what exists; 'live' is the live scene)";
    return false;
}

// One part of a scene JSON: a node plus the mesh/material it
// references, resolved by index into named objects.
struct Part {
    std::string name;
    json node = json::object();
    json mesh;      // null when the node has no mesh
    json material;  // null when the node has no material
    std::string mesh_name;
    std::string material_name;
    std::string parent_name;
};

std::map<std::string, Part> parts_of(const json& scene) {
    std::map<std::string, Part> out;
    std::vector<std::string> node_names;
    if (scene.contains("nodes") && scene["nodes"].is_array())
        for (const auto& n : scene["nodes"])
            node_names.push_back(n.value("name", std::string()));
    auto named_at = [](const json& arr, int idx, json& obj,
                       std::string& name) {
        obj = nullptr;
        name.clear();
        if (arr.is_array() && idx >= 0 &&
            idx < static_cast<int>(arr.size())) {
            obj = arr[static_cast<size_t>(idx)];
            name = obj.value("name", std::string());
        }
    };
    if (!scene.contains("nodes") || !scene["nodes"].is_array()) return out;
    for (const auto& n : scene["nodes"]) {
        Part p;
        p.name = n.value("name", std::string());
        if (p.name.empty()) continue;
        p.node = n;
        named_at(scene.value("meshes", json::array()),
                 n.value("mesh", -1), p.mesh, p.mesh_name);
        named_at(scene.value("materials", json::array()),
                 n.value("material", -1), p.material, p.material_name);
        int parent = n.value("parent", -1);
        if (parent >= 0 && parent < static_cast<int>(node_names.size()))
            p.parent_name = node_names[static_cast<size_t>(parent)];
        out[p.name] = std::move(p);
    }
    return out;
}

// The mergeable/diffable fields of a part. Geometry excludes the UV
// corner data so a UV-only edit is not a geometry conflict, and the
// material field carries assignment + properties together.
json part_field(const Part& p, const std::string& field) {
    if (field == "geometry") {
        if (p.mesh.is_null()) return nullptr;
        json g = p.mesh;
        g.erase("corner_attr");
        g.erase("uv_seams");
        return g;
    }
    if (field == "uv") {
        if (p.mesh.is_null()) return nullptr;
        json u = json::object();
        u["corner_attr"] = p.mesh.value("corner_attr", json(nullptr));
        u["uv_seams"] = p.mesh.value("uv_seams", json(nullptr));
        return u;
    }
    if (field == "transform") {
        json t = json::object();
        t["translation"] = p.node.value("translation", json(nullptr));
        t["rotation_deg"] = p.node.value("rotation_deg", json(nullptr));
        t["scale"] = p.node.value("scale", json(nullptr));
        t["parent"] = p.parent_name;
        return t;
    }
    if (field == "material") {
        json m = json::object();
        m["name"] = p.material_name;
        m["props"] = p.material;
        return m;
    }
    // "node": everything else on the node (type, light, pose, ...).
    json n = p.node;
    for (const char* k : {"translation", "rotation_deg", "scale", "parent",
                          "mesh", "material", "id", "name"})
        n.erase(k);
    return n;
}

const std::vector<std::string>& part_fields() {
    static const std::vector<std::string> kFields = {
        "geometry", "uv", "transform", "material", "node"};
    return kFields;
}

struct PartMeasure {
    int verts = 0;
    int faces = 0;
    double dims[3] = {0, 0, 0};
    double centroid[3] = {0, 0, 0};
    bool has_mesh = false;
};

PartMeasure measure_part(const Part& p) {
    PartMeasure m;
    if (p.mesh.is_null()) return m;
    m.has_mesh = true;
    const json& pos = p.mesh.value("positions", json::array());
    if (pos.is_array()) {
        m.verts = static_cast<int>(pos.size());
        double lo[3] = {1e30, 1e30, 1e30}, hi[3] = {-1e30, -1e30, -1e30};
        double sum[3] = {0, 0, 0};
        for (const auto& v : pos) {
            if (!v.is_array() || v.size() < 3) continue;
            for (int i = 0; i < 3; ++i) {
                double c = v[static_cast<size_t>(i)].get<double>();
                lo[i] = std::min(lo[i], c);
                hi[i] = std::max(hi[i], c);
                sum[i] += c;
            }
        }
        if (m.verts > 0)
            for (int i = 0; i < 3; ++i) {
                m.dims[i] = hi[i] - lo[i];
                m.centroid[i] = sum[i] / m.verts;
            }
    }
    const json& faces = p.mesh.value("faces", json::array());
    if (faces.is_array()) m.faces = static_cast<int>(faces.size());
    return m;
}

double vec3_dist(const json& a, const json& b) {
    if (!a.is_array() || !b.is_array() || a.size() < 3 || b.size() < 3)
        return -1;
    double d = 0;
    for (int i = 0; i < 3; ++i) {
        double delta = a[static_cast<size_t>(i)].get<double>() -
                       b[static_cast<size_t>(i)].get<double>();
        d += delta * delta;
    }
    return std::sqrt(d);
}

// Measured delta between two versions of one part field, for diff
// and conflict reports. Numbers, not adjectives.
json field_delta(const Part& a, const Part& b, const std::string& field) {
    json d = json::object();
    if (field == "geometry" || field == "uv") {
        PartMeasure ma = measure_part(a), mb = measure_part(b);
        d["verts_before"] = ma.verts;
        d["verts_after"] = mb.verts;
        d["faces_before"] = ma.faces;
        d["faces_after"] = mb.faces;
        json dims = json::array();
        double centroid_move = 0;
        for (int i = 0; i < 3; ++i) {
            dims.push_back(mb.dims[i] - ma.dims[i]);
            double c = mb.centroid[i] - ma.centroid[i];
            centroid_move += c * c;
        }
        d["bbox_dims_delta"] = dims;
        d["centroid_move"] = std::sqrt(centroid_move);
    } else if (field == "transform") {
        d["translation_move"] = vec3_dist(
            a.node.value("translation", json(nullptr)),
            b.node.value("translation", json(nullptr)));
        d["rotation_delta_deg"] = vec3_dist(
            a.node.value("rotation_deg", json(nullptr)),
            b.node.value("rotation_deg", json(nullptr)));
        d["scale_before"] = a.node.value("scale", json(nullptr));
        d["scale_after"] = b.node.value("scale", json(nullptr));
        if (a.parent_name != b.parent_name) {
            d["parent_before"] = a.parent_name;
            d["parent_after"] = b.parent_name;
        }
    } else if (field == "material") {
        d["material_before"] = a.material_name;
        d["material_after"] = b.material_name;
        if (!a.material.is_null() && !b.material.is_null()) {
            d["albedo_distance"] = vec3_dist(
                a.material.value("albedo", json(nullptr)),
                b.material.value("albedo", json(nullptr)));
            d["roughness_before"] = a.material.value("roughness", -1.0);
            d["roughness_after"] = b.material.value("roughness", -1.0);
            d["metallic_before"] = a.material.value("metallic", -1.0);
            d["metallic_after"] = b.material.value("metallic", -1.0);
            d["transmission_before"] =
                a.material.value("transmission", 0.0);
            d["transmission_after"] = b.material.value("transmission", 0.0);
        }
    }
    return d;
}

// Semantic diff between two scene JSONs.
json diff_scenes(const json& a, const json& b) {
    auto pa = parts_of(a);
    auto pb = parts_of(b);
    json added = json::array(), removed = json::array(),
         changed = json::array();
    for (const auto& [name, part] : pb)
        if (!pa.count(name)) added.push_back(name);
    for (const auto& [name, part] : pa) {
        auto it = pb.find(name);
        if (it == pb.end()) {
            removed.push_back(name);
            continue;
        }
        json fields = json::array();
        for (const std::string& f : part_fields()) {
            if (part_field(part, f) != part_field(it->second, f)) {
                json entry = {{"field", f},
                              {"delta", field_delta(part, it->second, f)}};
                fields.push_back(entry);
            }
        }
        if (!fields.empty())
            changed.push_back({{"part", name}, {"fields", fields}});
    }
    // Materials by name (including unassigned ones).
    auto mats = [](const json& s) {
        std::map<std::string, json> m;
        if (s.contains("materials") && s["materials"].is_array())
            for (const auto& mat : s["materials"])
                m[mat.value("name", std::string())] = mat;
        return m;
    };
    auto ma = mats(a), mb = mats(b);
    json mat_added = json::array(), mat_removed = json::array(),
         mat_changed = json::array();
    for (const auto& [name, mat] : mb)
        if (!ma.count(name)) mat_added.push_back(name);
    for (const auto& [name, mat] : ma) {
        auto it = mb.find(name);
        if (it == mb.end()) mat_removed.push_back(name);
        else if (it->second != mat) mat_changed.push_back(name);
    }
    json out = json::object();
    out["identical"] = added.empty() && removed.empty() &&
                       changed.empty() && mat_added.empty() &&
                       mat_removed.empty() && mat_changed.empty();
    out["parts_added"] = added;
    out["parts_removed"] = removed;
    out["parts_changed"] = changed;
    out["materials_added"] = mat_added;
    out["materials_removed"] = mat_removed;
    out["materials_changed"] = mat_changed;
    out["summary"] = {{"parts_added", added.size()},
                      {"parts_removed", removed.size()},
                      {"parts_changed", changed.size()},
                      {"materials_changed", mat_changed.size()}};
    return out;
}

// --- journal helpers ---------------------------------------------------------

std::string entry_kind(const json& entry) {
    if (entry.is_object() && entry.contains("op") &&
        entry["op"].is_object())
        return entry["op"].value("op", std::string());
    return "";
}

std::string entry_actor(const json& entry) {
    if (entry.is_object() && entry.contains("actor") &&
        entry["actor"].is_string())
        return entry["actor"].get<std::string>();
    if (entry.is_object() && entry.contains("op") &&
        entry["op"].is_object())
        return actor_of_op(entry["op"]);
    return "unknown";
}

bool json_mentions(const json& j, const std::string& needle) {
    if (j.is_string()) return j.get<std::string>() == needle;
    if (j.is_array()) {
        for (const auto& v : j)
            if (json_mentions(v, needle)) return true;
    } else if (j.is_object()) {
        for (auto it = j.begin(); it != j.end(); ++it)
            if (json_mentions(it.value(), needle)) return true;
    }
    return false;
}

bool entry_mentions(const json& entry, const std::string& name) {
    return entry.is_object() && entry.contains("op") &&
           json_mentions(entry["op"], name);
}

json entry_summary(const json& entry, size_t index) {
    json s = {{"index", index},
              {"op", entry_kind(entry)},
              {"actor", entry_actor(entry)},
              {"ok", entry.value("ok", false)},
              {"mutated", entry.value("mutated", false)}};
    std::string target;
    if (entry.contains("op") && entry["op"].is_object()) {
        for (const char* k : {"target", "name", "mesh", "part"})
            if (entry["op"].contains(k) && entry["op"][k].is_string()) {
                target = entry["op"][k].get<std::string>();
                break;
            }
        if (entry["op"].contains("reason") &&
            entry["op"]["reason"].is_string())
            s["reason"] = entry["op"]["reason"];
    }
    if (!target.empty()) s["target"] = target;
    std::string msg = entry.value("message", std::string());
    if (msg.size() > 160) msg = msg.substr(0, 160) + "...";
    s["message"] = msg;
    return s;
}

int clamp_limit(const json& op, int dflt = 20) {
    int limit = int_param(op, "limit", dflt);
    return std::max(1, std::min(100, limit));
}

}  // namespace

// --- provenance queries ------------------------------------------------------

LineageResult provenance_query_op(Document& doc, const json& op) {
    std::string actor = str_param(op, "actor");
    std::string kind = str_param(op, "op_kind");
    if (kind.empty()) kind = str_param(op, "kind");
    std::string target = str_param(op, "target");
    bool mutated_only = bool_param(op, "mutated_only", false);
    bool ok_only = bool_param(op, "ok_only", false);
    int limit = clamp_limit(op);
    int offset = std::max(0, int_param(op, "offset", 0));
    json matches = json::array();
    size_t total = 0;
    for (size_t i = 0; i < doc.journal.size(); ++i) {
        const json& e = doc.journal[i];
        if (!actor.empty() && entry_actor(e) != actor) continue;
        if (!kind.empty() && entry_kind(e) != kind) continue;
        if (!target.empty() && !entry_mentions(e, target)) continue;
        if (mutated_only && !e.value("mutated", false)) continue;
        if (ok_only && !e.value("ok", false)) continue;
        if (total >= static_cast<size_t>(offset) &&
            matches.size() < static_cast<size_t>(limit))
            matches.push_back(entry_summary(e, i));
        ++total;
    }
    return ok("provenance query: " + std::to_string(total) +
                  " matching journal entries",
              {{"total", total},
               {"returned", matches.size()},
               {"offset", offset},
               {"limit", limit},
               {"journal_entries", doc.journal.size()},
               {"entries", matches}});
}

LineageResult provenance_timeline_op(Document& doc, const json& op) {
    int bucket = std::max(1, std::min(1000, int_param(op, "bucket", 25)));
    json buckets = json::array();
    for (size_t start = 0; start < doc.journal.size();
         start += static_cast<size_t>(bucket)) {
        size_t end = std::min(doc.journal.size(),
                              start + static_cast<size_t>(bucket));
        std::set<std::string> actors;
        std::map<std::string, int> kinds;
        int mutated = 0, failed = 0;
        for (size_t i = start; i < end; ++i) {
            const json& e = doc.journal[i];
            actors.insert(entry_actor(e));
            kinds[entry_kind(e)]++;
            if (e.value("mutated", false)) ++mutated;
            if (!e.value("ok", false)) ++failed;
        }
        std::string top_kind;
        int top_count = 0;
        for (const auto& [k, c] : kinds)
            if (c > top_count) { top_kind = k; top_count = c; }
        buckets.push_back(
            {{"from", start},
             {"to", end - 1},
             {"entries", end - start},
             {"mutating", mutated},
             {"failed", failed},
             {"actors", json(std::vector<std::string>(actors.begin(),
                                                      actors.end()))},
             {"top_op", top_kind},
             {"top_op_count", top_count}});
        if (buckets.size() >= 100) break;
    }
    return ok("provenance timeline over " +
                  std::to_string(doc.journal.size()) + " journal entries",
              {{"journal_entries", doc.journal.size()},
               {"bucket_size", bucket},
               {"buckets", buckets},
               {"truncated", doc.journal.size() >
                                 buckets.size() *
                                     static_cast<size_t>(bucket)}});
}

LineageResult part_history_op(Document& doc, const json& op) {
    std::string part = str_param(op, "part");
    if (part.empty()) part = str_param(op, "target");
    if (part.empty())
        return fail("part_history needs \"part\": the part name to trace");
    int limit = clamp_limit(op, 50);
    json entries = json::array();
    size_t total = 0;
    long first = -1, last_mutating = -1;
    std::set<std::string> actors;
    for (size_t i = 0; i < doc.journal.size(); ++i) {
        const json& e = doc.journal[i];
        if (!entry_mentions(e, part)) continue;
        if (first < 0) first = static_cast<long>(i);
        if (e.value("mutated", false) && e.value("ok", false))
            last_mutating = static_cast<long>(i);
        actors.insert(entry_actor(e));
        if (entries.size() < static_cast<size_t>(limit))
            entries.push_back(entry_summary(e, i));
        ++total;
    }
    json annotations = json::array();
    for (const auto& a : doc.scene.provenance.annotations)
        if (a.is_object() && a.value("target", std::string()) == part)
            annotations.push_back(a);
    bool exists = false;
    for (const auto& n : doc.scene.nodes)
        if (n.name == part) exists = true;
    return ok("history of part '" + part + "': " +
                  std::to_string(total) + " journal entries mention it",
              {{"part", part},
               {"exists_in_scene", exists},
               {"total_mentions", total},
               {"first_mention", first},
               {"last_mutating", last_mutating},
               {"actors", json(std::vector<std::string>(actors.begin(),
                                                        actors.end()))},
               {"annotations", annotations},
               {"entries", entries}});
}

LineageResult actor_report_op(Document& doc, const json& op) {
    std::string only = str_param(op, "actor");
    struct Agg {
        int entries = 0, mutating = 0, failed = 0;
        std::map<std::string, int> kinds;
        std::set<std::string> targets;
        long first = -1, last = -1;
    };
    std::map<std::string, Agg> by_actor;
    for (size_t i = 0; i < doc.journal.size(); ++i) {
        const json& e = doc.journal[i];
        std::string actor = entry_actor(e);
        if (!only.empty() && actor != only) continue;
        Agg& a = by_actor[actor];
        if (a.first < 0) a.first = static_cast<long>(i);
        a.last = static_cast<long>(i);
        a.entries++;
        if (e.value("mutated", false)) a.mutating++;
        if (!e.value("ok", false)) a.failed++;
        a.kinds[entry_kind(e)]++;
        if (e.contains("op") && e["op"].is_object())
            for (const char* k : {"target", "name", "mesh", "part"})
                if (e["op"].contains(k) && e["op"][k].is_string())
                    a.targets.insert(e["op"][k].get<std::string>());
    }
    json actors = json::array();
    for (const auto& [name, a] : by_actor) {
        std::vector<std::pair<std::string, int>> kinds(a.kinds.begin(),
                                                       a.kinds.end());
        std::sort(kinds.begin(), kinds.end(),
                  [](const auto& x, const auto& y) {
                      return x.second > y.second;
                  });
        json top = json::array();
        for (size_t i = 0; i < kinds.size() && i < 5; ++i)
            top.push_back({{"op", kinds[i].first},
                           {"count", kinds[i].second}});
        actors.push_back(
            {{"actor", name},
             {"entries", a.entries},
             {"mutating", a.mutating},
             {"failed", a.failed},
             {"first_entry", a.first},
             {"last_entry", a.last},
             {"parts_touched",
              json(std::vector<std::string>(a.targets.begin(),
                                            a.targets.end()))},
             {"top_ops", top}});
    }
    return ok("actor report over " +
                  std::to_string(doc.journal.size()) + " journal entries",
              {{"journal_entries", doc.journal.size()},
               {"actors", actors}});
}

LineageResult provenance_why_op(Document& doc, const json& op) {
    std::string part = str_param(op, "part");
    if (part.empty()) part = str_param(op, "target");
    int index = int_param(op, "journal_index", -1);
    json out = json::object();
    if (index >= 0) {
        if (index >= static_cast<int>(doc.journal.size()))
            return fail("journal_index " + std::to_string(index) +
                        " out of range (journal has " +
                        std::to_string(doc.journal.size()) + " entries)");
        out["entry"] = entry_summary(doc.journal[static_cast<size_t>(index)],
                                     static_cast<size_t>(index));
        out["op"] = doc.journal[static_cast<size_t>(index)].value(
            "op", json::object());
    }
    if (!part.empty()) {
        long created = -1, last_change = -1;
        for (size_t i = 0; i < doc.journal.size(); ++i) {
            const json& e = doc.journal[i];
            if (!entry_mentions(e, part)) continue;
            if (created < 0 && e.value("ok", false) &&
                e.value("mutated", false))
                created = static_cast<long>(i);
            if (e.value("ok", false) && e.value("mutated", false))
                last_change = static_cast<long>(i);
        }
        out["part"] = part;
        out["created_by_entry"] =
            created >= 0
                ? entry_summary(doc.journal[static_cast<size_t>(created)],
                                static_cast<size_t>(created))
                : json(nullptr);
        out["last_changed_by_entry"] =
            last_change >= 0
                ? entry_summary(
                      doc.journal[static_cast<size_t>(last_change)],
                      static_cast<size_t>(last_change))
                : json(nullptr);
    }
    if (index < 0 && part.empty())
        return fail("provenance_why needs \"part\" or \"journal_index\"");
    json annotations = json::array();
    for (const auto& a : doc.scene.provenance.annotations) {
        if (!a.is_object()) continue;
        if (index >= 0 && a.value("journal_index", -1) == index)
            annotations.push_back(a);
        else if (!part.empty() &&
                 a.value("target", std::string()) == part)
            annotations.push_back(a);
    }
    out["annotations"] = annotations;
    out["annotated"] = !annotations.empty();
    return ok("provenance why: " +
                  std::to_string(annotations.size()) + " annotation(s)",
              out);
}

LineageResult provenance_chain_op(Document& doc, const json& op) {
    // Hash chain over journal entries: each link folds the previous
    // head with the entry's op/verdict/actor, so any edited or
    // dropped entry changes the head. Recomputed from scratch here;
    // "expected" lets a caller verify against a recorded head.
    std::string head = "fnv1a:0000000000000000";
    size_t mutating = 0, excluded = 0;
    for (size_t i = 0; i < doc.journal.size(); ++i) {
        const json& e = doc.journal[i];
        // The chain query itself journals; excluding it keeps the
        // head stable across verification calls (self-reference).
        if (entry_kind(e) == "provenance_chain") {
            ++excluded;
            continue;
        }
        json link = {{"prev", head},
                     {"index", i},
                     {"op", e.value("op", json::object())},
                     {"ok", e.value("ok", false)},
                     {"mutated", e.value("mutated", false)},
                     {"actor", entry_actor(e)}};
        head = prov_content_hash(link);
        if (e.value("mutated", false)) ++mutating;
    }
    std::string expected = str_param(op, "expected");
    json out = {{"journal_entries", doc.journal.size()},
                {"excluded_self_queries", excluded},
                {"mutating_entries", mutating},
                {"chain_head", head},
                {"annotations",
                 doc.scene.provenance.annotations.size()}};
    if (!expected.empty()) {
        out["expected"] = expected;
        out["matches"] = expected == head;
    }
    return ok("provenance chain head " + head, out);
}

LineageResult provenance_annotate_op(Document& doc, const json& op) {
    std::string actor = str_param(op, "actor");
    std::string reason = str_param(op, "reason");
    std::string part = str_param(op, "part");
    if (part.empty()) part = str_param(op, "target");
    int index = int_param(op, "journal_index", -1);
    if (actor.empty())
        return fail("provenance_annotate needs \"actor\": who is "
                    "recording this reason");
    if (reason.empty())
        return fail("provenance_annotate needs \"reason\": why the "
                    "change was made");
    if (index < 0 && part.empty())
        return fail("provenance_annotate needs \"journal_index\" or "
                    "\"part\" to attach the reason to");
    if (index >= static_cast<int>(doc.journal.size()))
        return fail("journal_index " + std::to_string(index) +
                    " out of range (journal has " +
                    std::to_string(doc.journal.size()) + " entries)");
    json ann = {{"journal_index", index},
                {"actor", actor},
                {"reason", reason},
                {"target", part}};
    doc.scene.provenance.annotations.push_back(ann);
    return ok("annotation recorded by " + actor,
              {{"annotation", ann},
               {"annotations_total",
                doc.scene.provenance.annotations.size()}});
}

namespace {

// Store a snapshot of the live scene under `name`.
LineageResult store_snapshot(Document& doc, const json& op,
                             const std::string& name, bool is_branch) {
    if (name.empty())
        return fail(std::string(is_branch ? "branch_scene" : "snapshot_create") +
                    " needs \"name\"");
    if (name == "live")
        return fail("'live' is reserved for the live scene; pick "
                    "another snapshot name");
    json& lin = lineage_state(doc.scene);
    bool exists = lin["snapshots"].contains(name);
    if (exists && !bool_param(op, "overwrite", false))
        return fail("snapshot/branch '" + name +
                    "' already exists (\"overwrite\": true replaces it)");
    json scene = stripped_scene_json(doc.scene);
    std::string hash = prov_content_hash(scene);
    json snap = {{"scene", scene},
                 {"hash", hash},
                 {"branch", is_branch},
                 {"actor", actor_of_op(op)},
                 {"reason", str_param(op, "reason")},
                 {"parent", str_param(op, "parent",
                                      lin.value("current_branch",
                                                std::string("main")))},
                 {"journal_len", doc.journal.size()},
                 {"parts", parts_of(scene).size()}};
    lin["snapshots"][name] = snap;
    return ok(std::string(is_branch ? "branch" : "snapshot") + " '" + name +
                  "' stored (" + std::to_string(snap["parts"].get<size_t>()) +
                  " parts, hash " + hash + ")",
              {{"name", name},
               {"branch", is_branch},
               {"hash", hash},
               {"parts", snap["parts"]},
               {"journal_len", doc.journal.size()},
               {"replaced", exists}});
}

json snapshot_summary(const std::string& name, const json& snap) {
    return {{"name", name},
            {"branch", snap.value("branch", false)},
            {"hash", snap.value("hash", std::string())},
            {"actor", snap.value("actor", std::string())},
            {"reason", snap.value("reason", std::string())},
            {"parent", snap.value("parent", std::string())},
            {"journal_len", snap.value("journal_len", 0)},
            {"parts", snap.value("parts", 0)}};
}

// Restore a stored snapshot into the live scene, preserving the
// live provenance/protocol state (snapshots strip both).
bool restore_snapshot(Document& doc, const std::string& name,
                      std::string& err) {
    json scene;
    if (!resolve_scene(doc, name, scene, err)) return false;
    ProvenanceState prov = doc.scene.provenance;
    ProtocolState proto = doc.scene.protocol;
    json scene_copy = scene;
    if (!scene_from_json(scene_copy, doc.scene)) {
        err = "snapshot '" + name + "' failed to load";
        return false;
    }
    doc.scene.provenance = prov;
    doc.scene.protocol = proto;
    return true;
}

// Blend two JSON values numerically where defined.
bool json_blend(const json& a, const json& b, json& out) {
    if (a.is_number() && b.is_number()) {
        out = (a.get<double>() + b.get<double>()) / 2.0;
        return true;
    }
    if (a.is_array() && b.is_array() && a.size() == b.size()) {
        out = json::array();
        for (size_t i = 0; i < a.size(); ++i) {
            json v;
            if (!json_blend(a[i], b[i], v)) return false;
            out.push_back(v);
        }
        return true;
    }
    if (a.is_object() && b.is_object()) {
        out = a;
        for (auto it = b.begin(); it != b.end(); ++it) {
            if (out.contains(it.key())) {
                json v;
                if (json_blend(out[it.key()], it.value(), v))
                    out[it.key()] = v;
                // Non-numeric differing fields keep the left value;
                // the caller reports the blend as partial.
            } else {
                out[it.key()] = it.value();
            }
        }
        return true;
    }
    if (a == b) {
        out = a;
        return true;
    }
    return false;
}

struct MergeOutcome {
    json merged;                 // scene JSON (stripped form)
    json conflicts = json::array();
    json decisions = json::array();
    int auto_merged = 0;
    int resolved = 0;
};

// Three-way semantic merge. `resolutions` maps "Part.field" (or
// "Part", or "*") to "left"|"right"|"blend". Unresolved conflicts
// are reported and the merged scene is still built (conflicted
// fields take the left value provisionally) so preview can measure
// it; the caller must not apply while conflicts remain unresolved.
MergeOutcome merge_three_way(const json& base, const json& left,
                             const json& right, const json& resolutions) {
    MergeOutcome out;
    auto pb = parts_of(base), pl = parts_of(left), pr = parts_of(right);
    // Part order: base order, then left additions, then right.
    std::vector<std::string> order;
    std::set<std::string> seen;
    for (const json* s : {&base, &left, &right})
        if (s->contains("nodes") && s->at("nodes").is_array())
            for (const auto& n : s->at("nodes")) {
                std::string name = n.value("name", std::string());
                if (!name.empty() && !seen.count(name)) {
                    seen.insert(name);
                    order.push_back(name);
                }
            }

    auto resolution_for = [&](const std::string& part,
                              const std::string& field) -> std::string {
        for (const std::string& key :
             {part + "." + field, part, std::string("*")})
            if (resolutions.is_object() && resolutions.contains(key) &&
                resolutions[key].is_string())
                return resolutions[key].get<std::string>();
        return "";
    };

    struct MergedPart {
        Part part;
        bool present = false;
    };
    std::map<std::string, MergedPart> merged_parts;

    for (const std::string& name : order) {
        bool in_b = pb.count(name), in_l = pl.count(name),
             in_r = pr.count(name);
        auto whole = [](const Part& p) {
            json w = json::object();
            for (const std::string& f : part_fields())
                w[f] = part_field(p, f);
            return w;
        };
        if (in_b && !in_l && !in_r) continue;  // deleted both sides
        if (!in_b && in_l && !in_r) {          // added left
            merged_parts[name] = {pl[name], true};
            out.decisions.push_back({{"part", name},
                                     {"action", "added_left"}});
            out.auto_merged++;
            continue;
        }
        if (!in_b && !in_l && in_r) {          // added right
            merged_parts[name] = {pr[name], true};
            out.decisions.push_back({{"part", name},
                                     {"action", "added_right"}});
            out.auto_merged++;
            continue;
        }
        if (in_b && in_l && !in_r) {           // deleted right
            if (whole(pb[name]) == whole(pl[name])) {
                out.decisions.push_back({{"part", name},
                                         {"action", "deleted_right"}});
                out.auto_merged++;
                continue;
            }
            std::string res = resolution_for(name, "deleted");
            if (res == "left") {
                merged_parts[name] = {pl[name], true};
                out.resolved++;
            } else if (res == "right") {
                out.resolved++;
            } else {
                out.conflicts.push_back(
                    {{"part", name},
                     {"field", "deleted"},
                     {"kind", "delete_vs_modify"},
                     {"deleted_by", "right"},
                     {"modified_by", "left"},
                     {"delta", field_delta(pb[name], pl[name],
                                           "geometry")}});
                merged_parts[name] = {pl[name], true};
            }
            continue;
        }
        if (in_b && !in_l && in_r) {           // deleted left
            if (whole(pb[name]) == whole(pr[name])) {
                out.decisions.push_back({{"part", name},
                                         {"action", "deleted_left"}});
                out.auto_merged++;
                continue;
            }
            std::string res = resolution_for(name, "deleted");
            if (res == "right") {
                merged_parts[name] = {pr[name], true};
                out.resolved++;
            } else if (res == "left") {
                out.resolved++;
            } else {
                out.conflicts.push_back(
                    {{"part", name},
                     {"field", "deleted"},
                     {"kind", "delete_vs_modify"},
                     {"deleted_by", "left"},
                     {"modified_by", "right"},
                     {"delta", field_delta(pb[name], pr[name],
                                           "geometry")}});
                merged_parts[name] = {pr[name], true};
            }
            continue;
        }
        // Present on both sides (with or without base): field merge.
        Part mp;
        mp.name = name;
        // Start from the left part; fields below overwrite.
        mp = pl[name];
        bool part_conflict = false;
        for (const std::string& field : part_fields()) {
            json fb = in_b ? part_field(pb[name], field) : json(nullptr);
            json fl = part_field(pl[name], field);
            json fr = part_field(pr[name], field);
            const Part* source = nullptr;  // side whose field wins
            json blended;
            bool use_blend = false;
            if (fl == fr) {
                source = &pl[name];
            } else if (in_b && fl == fb) {
                source = &pr[name];
                out.auto_merged++;
            } else if (in_b && fr == fb) {
                source = &pl[name];
                out.auto_merged++;
            } else {
                std::string res = resolution_for(name, field);
                if (res == "left") {
                    source = &pl[name];
                    out.resolved++;
                } else if (res == "right") {
                    source = &pr[name];
                    out.resolved++;
                } else if (res == "blend" &&
                           json_blend(fl, fr, blended)) {
                    use_blend = true;
                    out.resolved++;
                } else {
                    part_conflict = true;
                    json conflict = {{"part", name},
                                     {"field", field},
                                     {"kind", in_b ? "both_modified"
                                                   : "added_both"}};
                    if (in_b)
                        conflict["delta_left"] =
                            field_delta(pb[name], pl[name], field);
                    conflict["delta_right"] =
                        field_delta(in_b ? pb[name] : pl[name], pr[name],
                                    field);
                    if (res == "blend")
                        conflict["blend_refused"] =
                            "blend is undefined for this field shape "
                            "(numeric fields, or geometry at equal "
                            "vertex count); resolve left or right";
                    out.conflicts.push_back(conflict);
                    source = &pl[name];  // provisional
                }
            }
            // Apply the winning field onto the merged part.
            if (field == "geometry") {
                if (use_blend) {
                    json mesh = pl[name].mesh;
                    if (!mesh.is_null() && blended.is_object() &&
                        blended.contains("positions"))
                        mesh["positions"] = blended["positions"];
                    mp.mesh = mesh;
                    mp.mesh_name = pl[name].mesh_name;
                } else if (source) {
                    json uv_keep = part_field(mp, "uv");
                    mp.mesh = source->mesh;
                    mp.mesh_name = source->mesh_name;
                    if (!mp.mesh.is_null()) {
                        mp.mesh["corner_attr"] = uv_keep["corner_attr"];
                        mp.mesh["uv_seams"] = uv_keep["uv_seams"];
                    }
                }
            } else if (field == "uv") {
                json uv = use_blend ? blended : part_field(*source, "uv");
                if (!mp.mesh.is_null() && uv.is_object()) {
                    mp.mesh["corner_attr"] = uv["corner_attr"];
                    mp.mesh["uv_seams"] = uv["uv_seams"];
                }
            } else if (field == "transform") {
                json t = use_blend ? blended
                                   : part_field(*source, "transform");
                mp.node["translation"] = t["translation"];
                mp.node["rotation_deg"] = t["rotation_deg"];
                mp.node["scale"] = t["scale"];
                mp.parent_name = t.value("parent", std::string());
            } else if (field == "material") {
                if (use_blend) {
                    json mat = pl[name].material;
                    if (!mat.is_null() && blended.is_object() &&
                        blended.contains("props") &&
                        blended["props"].is_object())
                        mat = blended["props"];
                    mp.material = mat;
                    mp.material_name = pl[name].material_name;
                } else if (source) {
                    mp.material = source->material;
                    mp.material_name = source->material_name;
                }
            } else if (field == "node") {
                if (source) {
                    json keep_t = part_field(mp, "transform");
                    mp.node = source->node;
                    mp.node["translation"] = keep_t["translation"];
                    mp.node["rotation_deg"] = keep_t["rotation_deg"];
                    mp.node["scale"] = keep_t["scale"];
                }
            }
        }
        (void)part_conflict;
        merged_parts[name] = {mp, true};
    }

    // Build the merged scene JSON. Start from base for top-level
    // keys, three-way whole-key for everything except the part
    // arrays handled above.
    json merged = base;
    std::set<std::string> keys;
    for (const json* s : {&base, &left, &right})
        for (auto it = s->begin(); it != s->end(); ++it)
            keys.insert(it.key());
    for (const std::string& key : keys) {
        if (key == "nodes" || key == "meshes" || key == "materials")
            continue;
        json vb = base.value(key, json(nullptr));
        json vl = left.value(key, json(nullptr));
        json vr = right.value(key, json(nullptr));
        if (vl == vr) {
            if (!vl.is_null()) merged[key] = vl;
        } else if (vl == vb) {
            if (!vr.is_null()) merged[key] = vr; else merged.erase(key);
            out.auto_merged++;
        } else if (vr == vb) {
            if (!vl.is_null()) merged[key] = vl; else merged.erase(key);
            out.auto_merged++;
        } else {
            std::string res = resolution_for("scene", key);
            if (res == "right") {
                merged[key] = vr;
                out.resolved++;
            } else if (res == "left") {
                merged[key] = vl;
                out.resolved++;
            } else {
                out.conflicts.push_back(
                    {{"part", "scene"},
                     {"field", key},
                     {"kind", "both_modified"},
                     {"note", "top-level scene key changed on both "
                              "sides; resolve scene." +
                                  key + " left or right"}});
                merged[key] = vl;
            }
        }
    }

    // Nodes/meshes/materials arrays from merged parts, indices
    // remapped by name.
    json nodes = json::array(), meshes = json::array(),
         materials = json::array();
    std::map<std::string, int> mesh_index, material_index, node_index;
    for (const std::string& name : order) {
        auto it = merged_parts.find(name);
        if (it == merged_parts.end() || !it->second.present) continue;
        node_index[name] = static_cast<int>(nodes.size());
        nodes.push_back(it->second.part.node);
    }
    for (auto& node : nodes) {
        std::string name = node.value("name", std::string());
        const Part& p = merged_parts[name].part;
        node["name"] = name;
        auto pit = node_index.find(p.parent_name);
        node["parent"] = pit == node_index.end() ? -1 : pit->second;
        if (!p.mesh.is_null()) {
            // Mesh names are not unique (every sphere is "Sphere"):
            // identity is content. Identical meshes share one entry;
            // same-named different meshes both survive.
            std::string key = prov_content_hash(p.mesh);
            auto mit = mesh_index.find(key);
            if (mit == mesh_index.end()) {
                mesh_index[key] = static_cast<int>(meshes.size());
                meshes.push_back(p.mesh);
                node["mesh"] = mesh_index[key];
            } else {
                node["mesh"] = mit->second;
            }
        } else {
            node["mesh"] = -1;
        }
        if (!p.material.is_null()) {
            std::string key = prov_content_hash(p.material);
            auto mit = material_index.find(key);
            if (mit == material_index.end()) {
                material_index[key] =
                    static_cast<int>(materials.size());
                materials.push_back(p.material);
                node["material"] = material_index[key];
            } else {
                node["material"] = mit->second;
            }
        } else {
            node["material"] = -1;
        }
    }
    // Unassigned meshes/materials (referenced by no part on any
    // side): identity is content hash, since names repeat. An entry
    // present in base and dropped on one side while unchanged on
    // the other is deleted; additions from either side survive.
    auto merge_unassigned = [&](const char* key, json& arr) {
        auto unassigned = [&](const json& s) {
            std::set<std::string> referenced;
            auto parts = parts_of(s);
            for (const auto& [pname, part] : parts) {
                const json& v =
                    std::string(key) == "meshes" ? part.mesh : part.material;
                if (!v.is_null()) referenced.insert(prov_content_hash(v));
            }
            std::map<std::string, json> m;
            if (s.contains(key) && s[key].is_array())
                for (const auto& v : s[key]) {
                    std::string h = prov_content_hash(v);
                    if (!referenced.count(h)) m[h] = v;
                }
            return m;
        };
        auto mb = unassigned(base), ml = unassigned(left),
             mr = unassigned(right);
        std::set<std::string> present;
        for (const auto& v : arr) present.insert(prov_content_hash(v));
        std::set<std::string> hashes;
        for (const auto& [h, v] : mb) hashes.insert(h);
        for (const auto& [h, v] : ml) hashes.insert(h);
        for (const auto& [h, v] : mr) hashes.insert(h);
        for (const std::string& h : hashes) {
            if (present.count(h)) continue;
            bool in_b = mb.count(h), in_l = ml.count(h), in_r = mr.count(h);
            bool keep = (in_l && in_r) || (!in_b && (in_l || in_r));
            if (!keep) continue;  // deleted on one side, or base-only
            arr.push_back(in_l ? ml[h] : mr[h]);
        }
    };
    merge_unassigned("meshes", meshes);
    merge_unassigned("materials", materials);

    merged["nodes"] = nodes;
    merged["meshes"] = meshes;
    merged["materials"] = materials;
    out.merged = merged;
    return out;
}

bool apply_merged_scene(Document& doc, const json& merged,
                        std::string& err) {
    ProvenanceState prov = doc.scene.provenance;
    ProtocolState proto = doc.scene.protocol;
    json copy = merged;
    if (!scene_from_json(copy, doc.scene)) {
        err = "merged scene failed to load";
        return false;
    }
    doc.scene.provenance = prov;
    doc.scene.protocol = proto;
    return true;
}

struct MergeInputs {
    std::string base_name, left_name, right_name;
    json base, left, right;
};

bool merge_inputs(Document& doc, const json& op, MergeInputs& in,
                  std::string& err) {
    in.base_name = str_param(op, "base");
    in.left_name = str_param(op, "left");
    in.right_name = str_param(op, "right", "live");
    if (in.base_name.empty() || in.left_name.empty()) {
        err = "merge needs \"base\" and \"left\" snapshot/branch names "
              "(\"right\" defaults to \"live\")";
        return false;
    }
    return resolve_scene(doc, in.base_name, in.base, err) &&
           resolve_scene(doc, in.left_name, in.left, err) &&
           resolve_scene(doc, in.right_name, in.right, err);
}

json merge_report(const MergeInputs& in, const MergeOutcome& mo,
                  bool applied) {
    return {{"base", in.base_name},
            {"left", in.left_name},
            {"right", in.right_name},
            {"applied", applied},
            {"auto_merged_fields", mo.auto_merged},
            {"resolved_conflicts", mo.resolved},
            {"conflicts", mo.conflicts},
            {"conflict_count", mo.conflicts.size()},
            {"decisions", mo.decisions},
            {"merged_parts", parts_of(mo.merged).size()},
            {"merged_hash", prov_content_hash(mo.merged)}};
}

}  // namespace

// --- snapshots, branches, diff ----------------------------------------------

LineageResult snapshot_create_op(Document& doc, const json& op) {
    return store_snapshot(doc, op, str_param(op, "name"), false);
}

LineageResult branch_scene_op(Document& doc, const json& op) {
    return store_snapshot(doc, op, str_param(op, "name"), true);
}

LineageResult snapshot_list_op(Document& doc, const json& op) {
    const json& lin = lineage_state_ro(doc.scene);
    json list = json::array();
    if (lin.contains("snapshots") && lin["snapshots"].is_object())
        for (auto it = lin["snapshots"].begin();
             it != lin["snapshots"].end(); ++it)
            if (!bool_param(op, "branches_only", false) ||
                it.value().value("branch", false))
                list.push_back(snapshot_summary(it.key(), it.value()));
    return ok(std::to_string(list.size()) + " snapshot(s)/branch(es)",
              {{"current_branch",
                lin.value("current_branch", std::string("main"))},
               {"snapshots", list}});
}

LineageResult branch_list_op(Document& doc, const json& op) {
    json sub = op;
    sub["branches_only"] = true;
    LineageResult r = snapshot_list_op(doc, sub);
    r.data["branches"] = r.data["snapshots"];
    r.data.erase("snapshots");
    return r;
}

LineageResult snapshot_inspect_op(Document& doc, const json& op) {
    std::string name = str_param(op, "name");
    const json& lin = lineage_state_ro(doc.scene);
    if (!lin.contains("snapshots") || !lin["snapshots"].is_object() ||
        !lin["snapshots"].contains(name))
        return fail("unknown snapshot/branch '" + name + "'");
    const json& snap = lin["snapshots"][name];
    json scene = snap.value("scene", json::object());
    json parts = json::array();
    for (const auto& [pname, part] : parts_of(scene)) {
        PartMeasure m = measure_part(part);
        parts.push_back({{"part", pname},
                         {"verts", m.verts},
                         {"faces", m.faces},
                         {"material", part.material_name}});
    }
    json out = snapshot_summary(name, snap);
    out["part_list"] = parts;
    out["hash_verified"] =
        snap.value("hash", std::string()) == prov_content_hash(scene);
    return ok("snapshot '" + name + "' inspected", out);
}

LineageResult snapshot_restore_op(Document& doc, const json& op) {
    std::string name = str_param(op, "name");
    std::string err;
    json before = stripped_scene_json(doc.scene);
    if (!restore_snapshot(doc, name, err)) return fail(err);
    json after = stripped_scene_json(doc.scene);
    return ok("scene restored from snapshot '" + name + "'",
              {{"name", name},
               {"hash_before", prov_content_hash(before)},
               {"hash_after", prov_content_hash(after)},
               {"diff", diff_scenes(before, after)}});
}

LineageResult branch_checkout_op(Document& doc, const json& op) {
    std::string name = str_param(op, "name");
    const json& lin = lineage_state_ro(doc.scene);
    if (!lin.contains("snapshots") || !lin["snapshots"].is_object() ||
        !lin["snapshots"].contains(name))
        return fail("unknown branch '" + name + "'");
    if (!lin["snapshots"][name].value("branch", false))
        return fail("'" + name +
                    "' is a snapshot, not a branch (snapshot_restore "
                    "loads it; branch_scene creates branches)");
    std::string err;
    if (!restore_snapshot(doc, name, err)) return fail(err);
    lineage_state(doc.scene)["current_branch"] = name;
    return ok("checked out branch '" + name + "'",
              {{"current_branch", name},
               {"hash", prov_content_hash(stripped_scene_json(doc.scene))}});
}

LineageResult snapshot_remove_op(Document& doc, const json& op) {
    std::string name = str_param(op, "name");
    json& lin = lineage_state(doc.scene);
    if (!lin["snapshots"].contains(name))
        return fail("unknown snapshot/branch '" + name + "'");
    lin["snapshots"].erase(name);
    return ok("snapshot '" + name + "' removed",
              {{"name", name},
               {"remaining", lin["snapshots"].size()}});
}

LineageResult branch_delete_op(Document& doc, const json& op) {
    std::string name = str_param(op, "name");
    json& lin = lineage_state(doc.scene);
    if (!lin["snapshots"].contains(name))
        return fail("unknown branch '" + name + "'");
    if (!lin["snapshots"][name].value("branch", false))
        return fail("'" + name + "' is a snapshot, not a branch "
                                  "(snapshot_remove deletes it)");
    if (lin.value("current_branch", std::string()) == name)
        return fail("branch '" + name +
                    "' is checked out; branch_checkout another branch "
                    "before deleting it");
    lin["snapshots"].erase(name);
    return ok("branch '" + name + "' deleted",
              {{"name", name},
               {"remaining", lin["snapshots"].size()}});
}

LineageResult snapshot_rename_op(Document& doc, const json& op) {
    std::string from = str_param(op, "name");
    std::string to = str_param(op, "to");
    if (to.empty()) to = str_param(op, "new_name");
    json& lin = lineage_state(doc.scene);
    if (!lin["snapshots"].contains(from))
        return fail("unknown snapshot/branch '" + from + "'");
    if (to.empty() || to == "live")
        return fail("snapshot_rename needs a new \"to\" name ('live' "
                    "is reserved)");
    if (lin["snapshots"].contains(to))
        return fail("snapshot/branch '" + to + "' already exists");
    lin["snapshots"][to] = lin["snapshots"][from];
    lin["snapshots"].erase(from);
    if (lin.value("current_branch", std::string()) == from)
        lin["current_branch"] = to;
    return ok("renamed '" + from + "' to '" + to + "'",
              {{"from", from}, {"to", to}});
}

LineageResult scene_diff_op(Document& doc, const json& op) {
    std::string from = str_param(op, "from");
    std::string to = str_param(op, "to", "live");
    json a, b;
    std::string err;
    if (!resolve_scene(doc, from, a, err)) return fail(err);
    if (!resolve_scene(doc, to, b, err)) return fail(err);
    json out = diff_scenes(a, b);
    out["from"] = from.empty() ? "live" : from;
    out["to"] = to;
    out["from_hash"] = prov_content_hash(a);
    out["to_hash"] = prov_content_hash(b);
    return ok("scene diff " + out["from"].get<std::string>() + " -> " +
                  to,
              out);
}

LineageResult snapshot_compare_op(Document& doc, const json& op) {
    json sub = op;
    if (!sub.contains("from") && sub.contains("a")) sub["from"] = sub["a"];
    if (!sub.contains("to") && sub.contains("b")) sub["to"] = sub["b"];
    return scene_diff_op(doc, sub);
}

LineageResult history_diff_op(Document& doc, const json& op) {
    std::string from = str_param(op, "from");
    std::string to = str_param(op, "to");
    json out = json::object();
    size_t range_from = 0, range_to = doc.journal.size();
    if (!from.empty() || !to.empty()) {
        json a, b;
        std::string err;
        if (!resolve_scene(doc, from, a, err)) return fail(err);
        if (!resolve_scene(doc, to.empty() ? "live" : to, b, err))
            return fail(err);
        out["scene_diff"] = diff_scenes(a, b);
        const json& lin = lineage_state_ro(doc.scene);
        auto journal_len_of = [&](const std::string& name) -> size_t {
            if (name.empty() || name == "live") return doc.journal.size();
            if (lin.contains("snapshots") &&
                lin["snapshots"].contains(name))
                return lin["snapshots"][name].value("journal_len",
                                                    size_t(0));
            return doc.journal.size();
        };
        range_from = journal_len_of(from);
        range_to = journal_len_of(to);
        if (range_from > range_to) std::swap(range_from, range_to);
    } else {
        range_from = static_cast<size_t>(
            std::max(0, int_param(op, "from_index", 0)));
        range_to = static_cast<size_t>(std::max(
            0, int_param(op, "to_index",
                         static_cast<int>(doc.journal.size()))));
    }
    range_to = std::min(range_to, doc.journal.size());
    range_from = std::min(range_from, range_to);
    int limit = clamp_limit(op, 50);
    json entries = json::array();
    std::map<std::string, int> actors, kinds;
    std::set<std::string> parts_touched;
    int mutating = 0;
    for (size_t i = range_from; i < range_to; ++i) {
        const json& e = doc.journal[i];
        actors[entry_actor(e)]++;
        kinds[entry_kind(e)]++;
        if (e.value("mutated", false)) ++mutating;
        if (e.contains("op") && e["op"].is_object())
            for (const char* k : {"target", "name", "mesh", "part"})
                if (e["op"].contains(k) && e["op"][k].is_string())
                    parts_touched.insert(e["op"][k].get<std::string>());
        if (entries.size() < static_cast<size_t>(limit))
            entries.push_back(entry_summary(e, i));
    }
    out["from"] = from;
    out["to"] = to;
    out["journal_range"] = {{"from", range_from}, {"to", range_to}};
    out["entries_in_range"] = range_to - range_from;
    out["mutating"] = mutating;
    out["actors"] = actors;
    out["ops_by_kind"] = kinds;
    out["parts_touched"] =
        json(std::vector<std::string>(parts_touched.begin(),
                                      parts_touched.end()));
    out["entries"] = entries;
    return ok("history diff over journal [" +
                  std::to_string(range_from) + ", " +
                  std::to_string(range_to) + ")",
              out);
}

// --- merge -------------------------------------------------------------------

LineageResult merge_preview_op(Document& doc, const json& op) {
    MergeInputs in;
    std::string err;
    if (!merge_inputs(doc, op, in, err)) return fail(err);
    json resolutions = op.value("resolutions", json::object());
    MergeOutcome mo = merge_three_way(in.base, in.left, in.right,
                                      resolutions);
    json report = merge_report(in, mo, false);
    report["clean"] = mo.conflicts.empty();
    report["left_diff"] = diff_scenes(in.base, in.left)["summary"];
    report["right_diff"] = diff_scenes(in.base, in.right)["summary"];
    return ok(mo.conflicts.empty()
                  ? "merge preview: clean, no conflicts"
                  : "merge preview: " +
                        std::to_string(mo.conflicts.size()) +
                        " conflict(s) need resolution",
              report);
}

LineageResult merge_scenes_op(Document& doc, const json& op) {
    MergeInputs in;
    std::string err;
    if (!merge_inputs(doc, op, in, err)) return fail(err);
    json resolutions = op.value("resolutions", json::object());
    MergeOutcome mo = merge_three_way(in.base, in.left, in.right,
                                      resolutions);
    json& lin = lineage_state(doc.scene);
    if (!mo.conflicts.empty()) {
        // Never apply a conflicted merge silently: store it pending
        // with the inputs, so merge_resolve can finish it.
        lin["pending_merge"] = {{"base", in.base_name},
                                {"left", in.left_name},
                                {"right", in.right_name},
                                {"resolutions", resolutions},
                                {"actor", actor_of_op(op)},
                                {"conflicts", mo.conflicts}};
        json report = merge_report(in, mo, false);
        report["pending"] = true;
        report["next"] =
            "merge_resolve with resolutions {\"Part.field\": "
            "\"left\"|\"right\"|\"blend\"}, or merge_abort";
        return ok("merge held pending: " +
                      std::to_string(mo.conflicts.size()) +
                      " unresolved conflict(s); scene unchanged",
                  report);
    }
    json before = stripped_scene_json(doc.scene);
    if (!apply_merged_scene(doc, mo.merged, err)) return fail(err);
    lin = lineage_state(doc.scene);
    json record = merge_report(in, mo, true);
    record["actor"] = actor_of_op(op);
    record["reason"] = str_param(op, "reason");
    record["journal_len"] = doc.journal.size();
    lin["merges"].push_back(record);
    lin["pending_merge"] = nullptr;
    record["diff_from_before"] =
        diff_scenes(before, stripped_scene_json(doc.scene))["summary"];
    return ok("merged " + in.left_name + " + " + in.right_name +
                  " onto base " + in.base_name + " (" +
                  std::to_string(mo.auto_merged) +
                  " auto-merged fields, " +
                  std::to_string(mo.resolved) + " resolved conflicts)",
              record);
}

LineageResult merge_resolve_op(Document& doc, const json& op) {
    json& lin = lineage_state(doc.scene);
    if (lin["pending_merge"].is_null())
        return fail("no pending merge to resolve (merge_scenes stores "
                    "one when conflicts remain)");
    json pending = lin["pending_merge"];
    json sub = op;
    sub["base"] = pending.value("base", std::string());
    sub["left"] = pending.value("left", std::string());
    sub["right"] = pending.value("right", std::string());
    json resolutions = pending.value("resolutions", json::object());
    if (op.contains("resolutions") && op["resolutions"].is_object())
        for (auto it = op["resolutions"].begin();
             it != op["resolutions"].end(); ++it)
            resolutions[it.key()] = it.value();
    sub["resolutions"] = resolutions;
    return merge_scenes_op(doc, sub);
}

LineageResult merge_abort_op(Document& doc, const json& op) {
    (void)op;
    json& lin = lineage_state(doc.scene);
    if (lin["pending_merge"].is_null())
        return fail("no pending merge to abort");
    json pending = lin["pending_merge"];
    lin["pending_merge"] = nullptr;
    return ok("pending merge aborted; scene unchanged",
              {{"aborted", pending}});
}

LineageResult merge_history_op(Document& doc, const json& op) {
    const json& lin = lineage_state_ro(doc.scene);
    json merges = lin.value("merges", json::array());
    int limit = clamp_limit(op, 20);
    json out = json::array();
    for (size_t i = merges.size();
         i-- > 0 && out.size() < static_cast<size_t>(limit);)
        out.push_back(merges[i]);
    return ok(std::to_string(merges.size()) + " completed merge(s)",
              {{"total", merges.size()},
               {"merges", out},
               {"pending", lin.value("pending_merge", json(nullptr))}});
}

// --- replay + audit ------------------------------------------------------------

LineageResult replay_verify_op(Document& doc, const json& op) {
    static const std::set<std::string> kSkip = {
        "export_obj", "export_fbx", "export_glb", "export_lods",
        "verify_evidence", "verify_contact_sheet", "render_pathtrace",
        "render_denoise", "replay_verify", "audit_record"};
    Document fresh;
    std::vector<std::string> skipped;
    std::vector<json> read_only_failures;
    size_t replayed = 0;
    for (size_t i = 0; i < doc.journal.size(); ++i) {
        const json& e = doc.journal[i];
        if (!e.is_object() || !e.value("ok", false)) continue;
        std::string kind = entry_kind(e);
        if (kSkip.count(kind)) {
            skipped.push_back(kind);
            continue;
        }
        OpResult r = apply_op(fresh, e["op"]);
        if (!r.ok) {
            if (e.value("mutated", false)) {
                return ok("replay drift: mutating journal entry " +
                              std::to_string(i) + " (" + kind +
                              ") failed on replay: " + r.message,
                          {{"exact", false},
                           {"drift_at", i},
                           {"drift_op", kind},
                           {"drift_message", r.message},
                           {"replayed", replayed},
                           {"skipped", skipped}});
            }
            read_only_failures.push_back(
                {{"index", i}, {"op", kind}, {"message", r.message}});
            continue;
        }
        ++replayed;
    }
    json live = stripped_scene_json(doc.scene);
    json replayed_scene = stripped_scene_json(fresh.scene);
    std::string live_hash = prov_content_hash(live);
    std::string replay_hash = prov_content_hash(replayed_scene);
    bool exact = live_hash == replay_hash;
    json out = {{"exact", exact},
                {"live_hash", live_hash},
                {"replay_hash", replay_hash},
                {"journal_entries", doc.journal.size()},
                {"replayed", replayed},
                {"skipped", skipped},
                {"read_only_failures", read_only_failures},
                {"excluded_from_hash",
                 "provenance and protocol state (bookkeeping, not "
                 "model state)"}};
    if (!exact) out["drift"] = diff_scenes(replayed_scene, live);
    (void)op;
    return ok(exact ? "replay exact: journal rebuilds the live scene "
                      "hash-for-hash"
                    : "replay drift: rebuilt scene differs from live "
                      "(drift named in data)",
              out);
}

namespace {

json build_audit(Document& doc, const json& op) {
    json live = stripped_scene_json(doc.scene);
    auto parts = parts_of(live);
    long faces = 0, verts = 0;
    std::set<std::string> materials_used;
    int transmissive = 0;
    for (const auto& [name, part] : parts) {
        PartMeasure m = measure_part(part);
        faces += m.faces;
        verts += m.verts;
        if (!part.material_name.empty())
            materials_used.insert(part.material_name);
        if (!part.material.is_null() &&
            part.material.value("transmission", 0.0) > 0)
            ++transmissive;
    }
    std::set<std::string> actors;
    size_t mutating = 0;
    for (const auto& e : doc.journal) {
        actors.insert(entry_actor(e));
        if (e.value("mutated", false)) ++mutating;
    }
    const json& lin = lineage_state_ro(doc.scene);
    size_t snapshots = 0, branches = 0;
    if (lin.contains("snapshots") && lin["snapshots"].is_object())
        for (auto it = lin["snapshots"].begin();
             it != lin["snapshots"].end(); ++it) {
            ++snapshots;
            if (it.value().value("branch", false)) ++branches;
        }
    json checks = json::array();
    auto check = [&](const std::string& name, bool pass,
                     const std::string& detail) {
        checks.push_back(
            {{"check", name}, {"pass", pass}, {"detail", detail}});
    };
    check("provenance_present", !doc.journal.empty(),
          std::to_string(doc.journal.size()) + " journal entries, " +
              std::to_string(actors.size()) + " actor(s)");
    check("annotations_present",
          !doc.scene.provenance.annotations.empty(),
          std::to_string(doc.scene.provenance.annotations.size()) +
              " annotation(s) recording why changes were made");
    // Intent conformance, when an intent is declared.
    json intent = json::object();
    if (!doc.scene.declared_intents.empty()) {
        DeclaredResult r = intent_check_op(
            doc.scene,
            {{"op", "intent_check"},
             {"intent", doc.scene.declared_intents.front().name}});
        intent["declared"] = doc.scene.declared_intents.size();
        intent["name"] = doc.scene.declared_intents.front().name;
        intent["check_ok"] = r.ok;
        if (r.data.is_object()) {
            intent["score"] = r.data.value("score", -1.0);
            intent["passed"] = r.data.value("passed", 0);
            intent["total"] = r.data.value("total", 0);
        }
        check("intent_conformant",
              r.ok && intent.value("score", 0.0) >= 1.0,
              "intent '" + intent["name"].get<std::string>() +
                  "' score " +
                  std::to_string(intent.value("score", -1.0)));
    } else {
        intent["declared"] = 0;
        check("intent_conformant", false,
              "no declared intent (intent_declare states what the "
              "model should be)");
    }
    bool pending = lin.contains("pending_merge") &&
                   !lin["pending_merge"].is_null();
    check("no_pending_merge_conflicts", !pending,
          pending ? "a merge is held pending conflict resolution"
                  : "no unresolved merge conflicts");
    json replay = json::object();
    if (bool_param(op, "replay", true)) {
        LineageResult r = replay_verify_op(doc, op);
        replay = r.data;
        check("replay_exact", r.data.value("exact", false),
              r.message);
    } else {
        replay["skipped"] = true;
    }
    int passed = 0;
    for (const auto& c : checks)
        if (c.value("pass", false)) ++passed;
    json out = json::object();
    out["scene"] = doc.scene.name;
    out["scene_hash"] = prov_content_hash(live);
    out["parts"] = parts.size();
    out["verts"] = verts;
    out["faces"] = faces;
    out["materials_used"] = materials_used.size();
    out["transmissive_parts"] = transmissive;
    out["detail_fields"] = doc.scene.detail_fields.size();
    out["journal_entries"] = doc.journal.size();
    out["mutating_entries"] = mutating;
    out["actors"] =
        json(std::vector<std::string>(actors.begin(), actors.end()));
    out["annotations"] = doc.scene.provenance.annotations.size();
    out["snapshots"] = snapshots;
    out["branches"] = branches;
    out["current_branch"] =
        lin.value("current_branch", std::string("main"));
    out["merges_completed"] =
        lin.value("merges", json::array()).size();
    out["pending_merge"] = pending;
    out["intent"] = intent;
    out["replay"] = replay;
    out["checks"] = checks;
    out["score"] = checks.empty()
                       ? 0.0
                       : static_cast<double>(passed) /
                             static_cast<double>(checks.size());
    out["passed"] = passed;
    out["total_checks"] = checks.size();
    return out;
}

}  // namespace

LineageResult audit_model_op(Document& doc, const json& op) {
    json audit = build_audit(doc, op);
    return ok("audit: " + std::to_string(audit["passed"].get<int>()) +
                  "/" +
                  std::to_string(audit["total_checks"].get<int>()) +
                  " checks pass",
              audit);
}

LineageResult audit_record_op(Document& doc, const json& op) {
    json audit = build_audit(doc, op);
    audit["actor"] = actor_of_op(op);
    audit["reason"] = str_param(op, "reason");
    audit["journal_len"] = doc.journal.size();
    json& lin = lineage_state(doc.scene);
    lin["audits"].push_back(audit);
    audit["audits_total"] = lin["audits"].size();
    return ok("audit recorded (" +
                  std::to_string(audit["passed"].get<int>()) + "/" +
                  std::to_string(audit["total_checks"].get<int>()) +
                  " checks pass)",
              audit);
}

}  // namespace kiln
