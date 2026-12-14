// v5 slice 3 — agent protocol depth + per-domain verification.
// See agentops.hpp for what existed and what this fills.

#include "agentops.hpp"

#include "../core/rpc.hpp"
#include "../ops/ops.hpp"
#include "proto.hpp"
#include "scene.hpp"

#include <algorithm>
#include <cmath>
#include <set>

namespace kiln {
namespace {

AgentResult fail(const std::string& m) {
    AgentResult r;
    r.ok = false;
    r.message = m;
    return r;
}

AgentResult ok_data(nlohmann::json data) {
    AgentResult r;
    r.data = std::move(data);
    return r;
}

std::string str_of(const nlohmann::json& j, const char* k,
                   const std::string& d = {}) {
    if (j.is_object() && j.contains(k) && j[k].is_string())
        return j[k].get<std::string>();
    return d;
}

std::string kind_of(const nlohmann::json& op) { return str_of(op, "op"); }

/// FNV-1a 64 over a string, hex. Same family as the opset hash.
std::string fnv_hex(const std::string& s) {
    uint64_t h = 1469598103934665603ULL;
    for (unsigned char c : s) {
        h ^= c;
        h *= 1099511628211ULL;
    }
    char buf[17];
    std::snprintf(buf, sizeof(buf), "%016llx",
                  static_cast<unsigned long long>(h));
    return buf;
}

/// The v5 state object, with its sub-stores created on first use.
nlohmann::json& v5(Document& doc) {
    nlohmann::json& v = doc.scene.protocol.v5;
    if (!v.is_object()) v = nlohmann::json::object();
    if (!v.contains("handoffs")) v["handoffs"] = nlohmann::json::array();
    if (!v.contains("txns")) v["txns"] = nlohmann::json::array();
    if (!v.contains("idem")) v["idem"] = nlohmann::json::object();
    if (!v.contains("idem_chain")) v["idem_chain"] = nlohmann::json::array();
    if (!v.contains("work")) v["work"] = nlohmann::json::array();
    if (!v.contains("presence")) v["presence"] = nlohmann::json::object();
    if (!v.contains("counters")) v["counters"] = nlohmann::json::object();
    return v;
}

const nlohmann::json& v5c(const Document& doc) {
    return doc.scene.protocol.v5;
}

int next_id(Document& doc, const char* counter) {
    nlohmann::json& c = v5(doc)["counters"];
    const int n = c.value(counter, 1);
    c[counter] = n + 1;
    return n;
}

/// Scene digest: hash of the canonical scene JSON with protocol
/// stripped (protocol holds the digest's own records; including it
/// would make the digest change by being recorded).
std::string scene_digest(const Scene& s) {
    nlohmann::json j = scene_to_json(s);
    j.erase("protocol");
    return "fnv1a:" + fnv_hex(j.dump());
}

std::string journal_head_hash(const Document& doc) {
    std::string acc;
    for (const auto& e : doc.journal) acc += e.dump();
    return "fnv1a:" + fnv_hex(acc);
}

nlohmann::json digest_of(const Document& doc) {
    const Scene& s = doc.scene;
    int open_txns = 0, queued = 0;
    const nlohmann::json& v = v5c(doc);
    if (v.is_object() && v.contains("txns"))
        for (const auto& t : v["txns"])
            if (t.value("status", std::string()) == "open") ++open_txns;
    if (v.is_object() && v.contains("work"))
        for (const auto& w : v["work"])
            if (w.value("status", std::string()) == "queued" ||
                w.value("status", std::string()) == "running")
                ++queued;
    return {{"scene_digest", scene_digest(s)},
            {"journal_head", journal_head_hash(doc)},
            {"journal_len", static_cast<int>(doc.journal.size())},
            {"tick", s.protocol.tick},
            {"opset", "1:" + std::to_string(rpc::op_count()) + ":" +
                          protocol_opset_hash()},
            {"nodes", static_cast<int>(s.nodes.size())},
            {"meshes", static_cast<int>(s.meshes.size())},
            {"clips", static_cast<int>(s.clips.size())},
            {"materials", static_cast<int>(s.materials.size())},
            {"open_txns", open_txns},
            {"queued_work", queued},
            {"branch", s.protocol.current_branch}};
}

/// Touch set of one op: identity-field string values, recursing
/// into wrapper arrays. Same conservative rule as collab.
void touches_of(const nlohmann::json& op, std::set<std::string>& out) {
    if (!op.is_object()) return;
    for (const char* k : {"target", "name", "mesh", "object", "node",
                          "parent", "child"})
        if (op.contains(k) && op[k].is_string())
            out.insert(op[k].get<std::string>());
    for (const char* k : {"ops", "steps"})
        if (op.contains(k) && op[k].is_array())
            for (const auto& inner : op[k]) {
                if (inner.is_object() && inner.contains("op") &&
                    inner["op"].is_object())
                    touches_of(inner["op"], out);
                else
                    touches_of(inner, out);
            }
    if (op.contains("inner") && op["inner"].is_object())
        touches_of(op["inner"], out);
}

struct JournalSuppress {
    Document& doc;
    explicit JournalSuppress(Document& d) : doc(d) { ++doc.journal_suppress; }
    ~JournalSuppress() { --doc.journal_suppress; }
};

void inherit_context(nlohmann::json& inner, const nlohmann::json& outer) {
    if (!inner.contains("actor") && outer.contains("actor"))
        inner["actor"] = outer["actor"];
    if (!inner.contains("session") && outer.contains("session"))
        inner["session"] = outer["session"];
}

nlohmann::json* find_by_id(nlohmann::json& arr, const std::string& id) {
    for (auto& e : arr)
        if (e.is_object() && e.value("id", std::string()) == id) return &e;
    return nullptr;
}

}  // namespace

// ---------------------------------------------------------------------------
// Sessions
// ---------------------------------------------------------------------------

AgentResult session_digest_op(const Document& doc, const nlohmann::json&) {
    return ok_data({{"digest", digest_of(doc)}});
}

AgentResult session_handoff_op(Document& doc, const nlohmann::json& op) {
    const std::string from = str_of(op, "actor", str_of(op, "from"));
    if (from.empty())
        return fail("session_handoff: missing 'actor' (who is handing off)");
    const std::string id = "handoff-" + std::to_string(next_id(doc, "handoff"));
    nlohmann::json rec = {{"id", id},
                          {"from", from},
                          {"to", str_of(op, "to")},
                          {"note", str_of(op, "note")},
                          {"status", "open"},
                          {"digest", digest_of(doc)}};
    v5(doc)["handoffs"].push_back(rec);
    return ok_data({{"handoff", rec}, {"mutated", true}});
}

AgentResult session_resume_op(Document& doc, const nlohmann::json& op) {
    const std::string id = str_of(op, "id");
    const std::string actor = str_of(op, "actor", str_of(op, "to"));
    if (id.empty() || actor.empty())
        return fail("session_resume: needs 'id' and 'actor'");
    nlohmann::json* rec = find_by_id(v5(doc)["handoffs"], id);
    if (!rec) return fail("session_resume: unknown handoff '" + id + "'");
    if (rec->value("status", std::string()) != "open")
        return fail("session_resume: handoff '" + id + "' is " +
                    rec->value("status", std::string()) + ", not open");
    const std::string want_to = rec->value("to", std::string());
    if (!want_to.empty() && want_to != actor)
        return fail("session_resume: handoff '" + id + "' is addressed to '" +
                    want_to + "', not '" + actor + "'");
    const nlohmann::json now = digest_of(doc);
    const nlohmann::json& then = (*rec)["digest"];
    nlohmann::json mismatches = nlohmann::json::array();
    // Gate on scene + opset. journal_head/journal_len/tick are in the
    // digest for inspection but advance by the handoff/resume ops
    // themselves, so gating on them would refuse every honest resume.
    for (const char* k : {"scene_digest", "opset"})
        if (then.value(k, nlohmann::json()) != now.value(k, nlohmann::json()))
            mismatches.push_back(
                {{"field", k},
                 {"handoff", then.value(k, nlohmann::json())},
                 {"live", now.value(k, nlohmann::json())}});
    const bool force = op.value("force", false);
    if (!mismatches.empty() && !force) {
        AgentResult r = fail(
            "session_resume: live state does not match handoff '" + id +
            "' digest (" + std::to_string(mismatches.size()) +
            " field(s) differ; pass force:true to resume anyway)");
        r.data["mismatches"] = mismatches;
        r.data["mutated"] = false;
        return r;
    }
    (*rec)["status"] = "resumed";
    (*rec)["resumed_by"] = actor;
    (*rec)["forced"] = force && !mismatches.empty();
    return ok_data({{"handoff", *rec},
                    {"digest", now},
                    {"mismatches", mismatches},
                    {"verified", mismatches.empty()},
                    {"mutated", true}});
}

// ---------------------------------------------------------------------------
// Open transaction groups
// ---------------------------------------------------------------------------

AgentResult txn_begin_op(Document& doc, const nlohmann::json& op) {
    const std::string actor = str_of(op, "actor");
    if (actor.empty()) return fail("txn_begin: missing 'actor'");
    for (const auto& t : v5(doc)["txns"])
        if (t.value("status", std::string()) == "open" &&
            t.value("actor", std::string()) == actor)
            return fail("txn_begin: actor '" + actor +
                        "' already has open transaction '" +
                        t.value("id", std::string()) +
                        "' (commit or roll it back first)");
    const std::string id = "txn-" + std::to_string(next_id(doc, "txn"));
    nlohmann::json snap = scene_to_json(doc.scene);
    snap.erase("protocol");
    nlohmann::json rec = {{"id", id},
                          {"actor", actor},
                          {"label", str_of(op, "label")},
                          {"status", "open"},
                          {"applied", 0},
                          {"touches", nlohmann::json::array()},
                          {"begin_digest", scene_digest(doc.scene)},
                          {"begin_tick", doc.scene.protocol.tick},
                          {"snapshot", snap}};
    v5(doc)["txns"].push_back(rec);
    nlohmann::json pub = rec;
    pub.erase("snapshot");
    return ok_data({{"txn", pub}, {"mutated", true}});
}

namespace {
nlohmann::json* open_txn(Document& doc, const nlohmann::json& op,
                         std::string& err, const char* who) {
    const std::string id = str_of(op, "id");
    const std::string actor = str_of(op, "actor");
    if (id.empty()) {
        err = std::string(who) + ": missing 'id'";
        return nullptr;
    }
    nlohmann::json* rec = find_by_id(v5(doc)["txns"], id);
    if (!rec) {
        err = std::string(who) + ": unknown transaction '" + id + "'";
        return nullptr;
    }
    if (rec->value("status", std::string()) != "open") {
        err = std::string(who) + ": transaction '" + id + "' is " +
              rec->value("status", std::string()) + ", not open";
        return nullptr;
    }
    if (!actor.empty() && actor != rec->value("actor", std::string())) {
        err = std::string(who) + ": transaction '" + id + "' belongs to '" +
              rec->value("actor", std::string()) + "', not '" + actor + "'";
        return nullptr;
    }
    return rec;
}
}  // namespace

AgentResult txn_apply_op(Document& doc, const nlohmann::json& op) {
    std::string err;
    nlohmann::json* rec = open_txn(doc, op, err, "txn_apply");
    if (!rec) return fail(err);
    if (!op.contains("ops") || !op["ops"].is_array() || op["ops"].empty())
        return fail("txn_apply: missing non-empty 'ops' array");
    nlohmann::json verdicts = nlohmann::json::array();
    std::set<std::string> touches;
    for (const auto& t : (*rec)["touches"])
        if (t.is_string()) touches.insert(t.get<std::string>());
    int applied = 0;
    {
        JournalSuppress silence(doc);
        for (size_t i = 0; i < op["ops"].size(); ++i) {
            nlohmann::json inner = op["ops"][i];
            if (!inner.is_object() || kind_of(inner).empty()) {
                verdicts.push_back({{"index", static_cast<int>(i)},
                                    {"ok", false},
                                    {"message", "op is not an object with 'op'"}});
                break;
            }
            if (kind_of(inner).rfind("txn_", 0) == 0) {
                verdicts.push_back(
                    {{"index", static_cast<int>(i)},
                     {"kind", kind_of(inner)},
                     {"ok", false},
                     {"message", "transaction ops cannot nest inside txn_apply"}});
                break;
            }
            inherit_context(inner, op);
            if (!inner.contains("actor"))
                inner["actor"] = rec->value("actor", std::string());
            OpResult r = apply_op(doc, inner);
            verdicts.push_back({{"index", static_cast<int>(i)},
                                {"kind", kind_of(inner)},
                                {"ok", r.ok},
                                {"message", r.message}});
            if (!r.ok) break;
            ++applied;
            touches_of(inner, touches);
        }
    }
    // Re-find: inner ops may have rebuilt protocol state via undo
    // snapshots; the record must be written to the live copy.
    rec = find_by_id(v5(doc)["txns"], str_of(op, "id"));
    if (!rec) return fail("txn_apply: transaction record lost during apply");
    (*rec)["applied"] = rec->value("applied", 0) + applied;
    (*rec)["touches"] = nlohmann::json::array();
    for (const auto& t : touches) (*rec)["touches"].push_back(t);
    const bool all_ok = applied == static_cast<int>(op["ops"].size());
    AgentResult out = ok_data({{"id", str_of(op, "id")},
                               {"applied", applied},
                               {"verdicts", verdicts},
                               {"status", "open"},
                               {"mutated", applied > 0}});
    if (!all_ok) {
        out.ok = false;
        out.message =
            "txn_apply: stopped at first failure; transaction stays open "
            "with " +
            std::to_string(applied) +
            " op(s) applied (txn_rollback discards them)";
    }
    return out;
}

AgentResult txn_commit_op(Document& doc, const nlohmann::json& op) {
    std::string err;
    nlohmann::json* rec = open_txn(doc, op, err, "txn_commit");
    if (!rec) return fail(err);
    (*rec)["status"] = "committed";
    (*rec)["commit_digest"] = scene_digest(doc.scene);
    (*rec).erase("snapshot");
    return ok_data({{"txn", *rec}, {"mutated", true}});
}

AgentResult txn_rollback_op(Document& doc, const nlohmann::json& op) {
    std::string err;
    nlohmann::json* rec = open_txn(doc, op, err, "txn_rollback");
    if (!rec) return fail(err);
    const nlohmann::json snap = (*rec)["snapshot"];
    const int discarded = rec->value("applied", 0);
    const std::string begin_digest = rec->value("begin_digest", std::string());
    ProtocolState saved = doc.scene.protocol;
    if (!scene_from_json(snap, doc.scene))
        return fail("txn_rollback: snapshot did not parse; scene untouched");
    doc.scene.protocol = saved;
    rec = find_by_id(v5(doc)["txns"], str_of(op, "id"));
    (*rec)["status"] = "rolled_back";
    (*rec).erase("snapshot");
    const std::string now = scene_digest(doc.scene);
    return ok_data({{"txn", *rec},
                    {"discarded_ops", discarded},
                    {"digest_restored", now == begin_digest},
                    {"scene_digest", now},
                    {"mutated", true}});
}

AgentResult txn_status_op(const Document& doc, const nlohmann::json& op) {
    nlohmann::json list = nlohmann::json::array();
    const std::string id = str_of(op, "id");
    const nlohmann::json& v = v5c(doc);
    if (v.is_object() && v.contains("txns"))
        for (const auto& t : v["txns"]) {
            if (!id.empty() && t.value("id", std::string()) != id) continue;
            nlohmann::json pub = t;
            pub.erase("snapshot");
            list.push_back(pub);
        }
    if (!id.empty() && list.empty())
        return fail("txn_status: unknown transaction '" + id + "'");
    return ok_data({{"txns", list}, {"count", static_cast<int>(list.size())}});
}

// ---------------------------------------------------------------------------
// Idempotency with conflict detection + receipt chain
// ---------------------------------------------------------------------------

AgentResult idem_apply_op(Document& doc, const nlohmann::json& op) {
    const std::string key = str_of(op, "key");
    if (key.empty()) return fail("idem_apply: missing 'key'");
    if (!op.contains("inner") || !op["inner"].is_object())
        return fail("idem_apply: missing 'inner' object");
    nlohmann::json inner = op["inner"];
    inherit_context(inner, op);
    const std::string op_hash = "fnv1a:" + fnv_hex(inner.dump());
    nlohmann::json& store = v5(doc)["idem"];
    if (store.contains(key)) {
        const nlohmann::json& stored = store[key];
        if (stored.value("op_hash", std::string()) != op_hash) {
            AgentResult r = fail(
                "idem_apply: key '" + key +
                "' was already used for a different op (stored " +
                stored.value("op_hash", std::string()) + ", given " + op_hash +
                "); refusing to replay or overwrite");
            r.data["conflict"] = true;
            r.data["mutated"] = false;
            return r;
        }
        return ok_data({{"duplicate", true},
                        {"applied", false},
                        {"key", key},
                        {"receipt", stored["receipt"]},
                        {"result", stored["result"]},
                        {"mutated", false}});
    }
    OpResult r;
    {
        JournalSuppress silence(doc);
        r = apply_op(doc, inner);
    }
    if (!r.ok) {
        AgentResult out = fail(r.message);
        out.data["applied"] = false;
        out.data["mutated"] = false;
        return out;
    }
    nlohmann::json& chain = v5(doc)["idem_chain"];
    const std::string prev =
        chain.empty() ? "fnv1a:0000000000000000"
                      : chain.back().value("receipt_hash", std::string());
    nlohmann::json receipt = {{"key", key},
                              {"op_hash", op_hash},
                              {"prev_receipt_hash", prev},
                              {"scene_digest", scene_digest(doc.scene)},
                              {"tick", doc.scene.protocol.tick},
                              {"journal_len",
                               static_cast<int>(doc.journal.size())}};
    receipt["receipt_hash"] =
        "fnv1a:" + fnv_hex(prev + key + op_hash +
                           receipt["scene_digest"].get<std::string>());
    nlohmann::json result = {{"ok", r.ok},
                             {"message", r.message},
                             {"data", r.data}};
    v5(doc)["idem"][key] = {{"op_hash", op_hash},
                            {"receipt", receipt},
                            {"result", result}};
    v5(doc)["idem_chain"].push_back(receipt);
    return ok_data({{"duplicate", false},
                    {"applied", true},
                    {"key", key},
                    {"receipt", receipt},
                    {"result", result},
                    {"mutated", true}});
}

AgentResult idem_receipt_op(const Document& doc, const nlohmann::json& op) {
    const nlohmann::json& v = v5c(doc);
    const std::string key = str_of(op, "key");
    nlohmann::json chain = nlohmann::json::array();
    bool chain_ok = true;
    std::string prev = "fnv1a:0000000000000000";
    if (v.is_object() && v.contains("idem_chain"))
        for (const auto& rec : v["idem_chain"]) {
            if (rec.value("prev_receipt_hash", std::string()) != prev)
                chain_ok = false;
            const std::string expect =
                "fnv1a:" + fnv_hex(prev + rec.value("key", std::string()) +
                                   rec.value("op_hash", std::string()) +
                                   rec.value("scene_digest", std::string()));
            if (expect != rec.value("receipt_hash", std::string()))
                chain_ok = false;
            prev = rec.value("receipt_hash", std::string());
            chain.push_back(rec);
        }
    if (!key.empty()) {
        if (!v.is_object() || !v.contains("idem") || !v["idem"].contains(key))
            return fail("idem_receipt: unknown key '" + key + "'");
        return ok_data({{"key", key},
                        {"receipt", v["idem"][key]["receipt"]},
                        {"chain_ok", chain_ok},
                        {"chain_len", static_cast<int>(chain.size())}});
    }
    return ok_data({{"chain", chain},
                    {"chain_ok", chain_ok},
                    {"chain_len", static_cast<int>(chain.size())}});
}

// ---------------------------------------------------------------------------
// Capability negotiation
// ---------------------------------------------------------------------------

AgentResult cap_negotiate_op(const Document& doc, const nlohmann::json& op) {
    static const std::map<std::string, std::vector<std::string>> kDomains = {
        {"protocol", {"session_", "txn_", "idem_", "cap_", "work_",
                      "presence_", "touch_", "proto_", "collab_"}},
        {"verification", {"verify_", "gate_", "lens_"}},
        {"rigging", {"rig_", "skin", "bone", "constraint_"}},
        {"animation", {"anim_", "clip", "curve_", "nla_", "driver_"}},
        {"material", {"material", "shader_", "pbr_", "texture", "color"}},
        {"physics", {"physics_"}},
        {"sequencer", {"seq_", "track_"}},
        {"geometry", {"create", "mesh_", "solid_", "nurbs", "sculpt"}},
        {"export", {"export_", "interop_"}},
        {"neural", {"gen_neural", "beauty_finish"}},
    };
    const std::vector<std::string>& names = rpc::op_names();
    auto has_op = [&](const std::string& n) {
        return std::find(names.begin(), names.end(), n) != names.end();
    };
    nlohmann::json missing_ops = nlohmann::json::array();
    nlohmann::json suggestions = nlohmann::json::array();
    int want_ops = 0;
    if (op.contains("ops") && op["ops"].is_array())
        for (const auto& w : op["ops"]) {
            if (!w.is_string()) continue;
            ++want_ops;
            const std::string n = w.get<std::string>();
            if (!has_op(n)) {
                missing_ops.push_back(n);
                const std::string near = rpc::nearest_op(n);
                if (!near.empty())
                    suggestions.push_back({{"wanted", n}, {"nearest", near}});
            }
        }
    nlohmann::json domains = nlohmann::json::object();
    nlohmann::json missing_domains = nlohmann::json::array();
    if (op.contains("domains") && op["domains"].is_array())
        for (const auto& d : op["domains"]) {
            if (!d.is_string()) continue;
            const std::string name = d.get<std::string>();
            auto it = kDomains.find(name);
            if (it == kDomains.end()) {
                missing_domains.push_back(name);
                domains[name] = {{"supported", false}, {"ops", 0}};
                continue;
            }
            int count = 0;
            for (const std::string& n : names)
                for (const std::string& p : it->second)
                    if (n.rfind(p, 0) == 0 || n == p) {
                        ++count;
                        break;
                    }
            domains[name] = {{"supported", count > 0}, {"ops", count}};
            if (count == 0) missing_domains.push_back(name);
        }
    const bool required = op.value("required", true);
    std::string verdict = "proceed";
    if (!missing_ops.empty() || !missing_domains.empty())
        verdict = required ? "blocked" : "degraded";
    (void)doc;
    return ok_data({{"verdict", verdict},
                    {"opset", "1:" + std::to_string(names.size()) + ":" +
                                  protocol_opset_hash()},
                    {"wanted_ops", want_ops},
                    {"missing_ops", missing_ops},
                    {"suggestions", suggestions},
                    {"domains", domains},
                    {"missing_domains", missing_domains}});
}

// ---------------------------------------------------------------------------
// Work queue
// ---------------------------------------------------------------------------

AgentResult work_submit_op(Document& doc, const nlohmann::json& op) {
    const std::string actor = str_of(op, "actor");
    if (actor.empty()) return fail("work_submit: missing 'actor'");
    if (!op.contains("steps") || !op["steps"].is_array() || op["steps"].empty())
        return fail("work_submit: missing non-empty 'steps' array");
    nlohmann::json steps = nlohmann::json::array();
    for (size_t i = 0; i < op["steps"].size(); ++i) {
        const nlohmann::json& s = op["steps"][i];
        nlohmann::json inner = s.is_object() && s.contains("op") &&
                                       s["op"].is_object()
                                   ? s["op"]
                                   : s;
        if (!inner.is_object() || kind_of(inner).empty())
            return fail("work_submit: step " + std::to_string(i) +
                        " is not an op object");
        if (!rpc::is_op_name(kind_of(inner)))
            return fail("work_submit: step " + std::to_string(i) +
                        " names unknown op '" + kind_of(inner) + "'");
        steps.push_back({{"index", static_cast<int>(i)},
                         {"op", inner},
                         {"label", str_of(s, "label", kind_of(inner))},
                         {"status", "pending"},
                         {"verdict", nullptr}});
    }
    const std::string id = "work-" + std::to_string(next_id(doc, "work"));
    nlohmann::json rec = {{"id", id},
                          {"actor", actor},
                          {"label", str_of(op, "label")},
                          {"status", "queued"},
                          {"steps", steps}};
    v5(doc)["work"].push_back(rec);
    return ok_data({{"work", rec}, {"mutated", true}});
}

AgentResult work_run_op(Document& doc, const nlohmann::json& op) {
    const std::string id = str_of(op, "id");
    if (id.empty()) return fail("work_run: missing 'id'");
    nlohmann::json* rec = find_by_id(v5(doc)["work"], id);
    if (!rec) return fail("work_run: unknown work '" + id + "'");
    if (rec->value("status", std::string()) == "done")
        return fail("work_run: work '" + id + "' is already done");
    const int limit = op.value("limit", 0);  // 0 = all remaining
    // Copy steps out: inner ops may rebuild protocol state.
    nlohmann::json steps = (*rec)["steps"];
    const std::string actor = rec->value("actor", std::string());
    int ran = 0;
    bool stopped = false;
    {
        JournalSuppress silence(doc);
        for (auto& step : steps) {
            if (step.value("status", std::string()) != "pending") continue;
            if (limit > 0 && ran >= limit) break;
            nlohmann::json inner = step["op"];
            inherit_context(inner, op);
            if (!inner.contains("actor")) inner["actor"] = actor;
            OpResult r = apply_op(doc, inner);
            step["status"] = r.ok ? "done" : "failed";
            step["verdict"] = {{"ok", r.ok}, {"message", r.message}};
            ++ran;
            if (!r.ok) {
                stopped = true;
                break;
            }
        }
    }
    rec = find_by_id(v5(doc)["work"], id);
    if (!rec) return fail("work_run: work record lost during run");
    (*rec)["steps"] = steps;
    int pending = 0, failed = 0, done = 0;
    for (const auto& s : steps) {
        const std::string st = s.value("status", std::string());
        if (st == "pending") ++pending;
        else if (st == "failed") ++failed;
        else if (st == "done") ++done;
    }
    (*rec)["status"] =
        pending == 0 ? (failed ? "failed" : "done") : "running";
    AgentResult out = ok_data({{"work", *rec},
                               {"ran", ran},
                               {"done", done},
                               {"failed", failed},
                               {"pending", pending},
                               {"stopped_on_failure", stopped},
                               {"mutated", ran > 0}});
    if (stopped) {
        out.ok = false;
        out.message = "work_run: stopped on failed step; " +
                      std::to_string(pending) + " step(s) still pending";
    }
    return out;
}

AgentResult work_status_op(const Document& doc, const nlohmann::json& op) {
    const std::string id = str_of(op, "id");
    nlohmann::json list = nlohmann::json::array();
    const nlohmann::json& v = v5c(doc);
    if (v.is_object() && v.contains("work"))
        for (const auto& w : v["work"]) {
            if (!id.empty() && w.value("id", std::string()) != id) continue;
            list.push_back(w);
        }
    if (!id.empty() && list.empty())
        return fail("work_status: unknown work '" + id + "'");
    return ok_data({{"work", list}, {"count", static_cast<int>(list.size())}});
}

// ---------------------------------------------------------------------------
// Presence heartbeat + touch conflicts
// ---------------------------------------------------------------------------

namespace {
nlohmann::json conflicts_for(const Document& doc, const std::string& actor,
                             const std::set<std::string>& objects) {
    nlohmann::json conflicts = nlohmann::json::array();
    const nlohmann::json& v = v5c(doc);
    if (!v.is_object()) return conflicts;
    if (v.contains("presence"))
        for (auto it = v["presence"].begin(); it != v["presence"].end(); ++it) {
            if (it.key() == actor) continue;
            for (const auto& o : it.value().value("intent",
                                                  nlohmann::json::array()))
                if (o.is_string() && objects.count(o.get<std::string>()))
                    conflicts.push_back({{"object", o.get<std::string>()},
                                         {"with", it.key()},
                                         {"kind", "presence_intent"}});
        }
    if (v.contains("txns"))
        for (const auto& t : v["txns"]) {
            if (t.value("status", std::string()) != "open") continue;
            if (t.value("actor", std::string()) == actor) continue;
            for (const auto& o : t.value("touches", nlohmann::json::array()))
                if (o.is_string() && objects.count(o.get<std::string>()))
                    conflicts.push_back(
                        {{"object", o.get<std::string>()},
                         {"with", t.value("actor", std::string())},
                         {"kind", "open_transaction"},
                         {"txn", t.value("id", std::string())}});
        }
    return conflicts;
}

std::set<std::string> objects_of(const nlohmann::json& op) {
    std::set<std::string> out;
    if (op.contains("objects") && op["objects"].is_array())
        for (const auto& o : op["objects"])
            if (o.is_string()) out.insert(o.get<std::string>());
    if (op.contains("intent") && op["intent"].is_array())
        for (const auto& o : op["intent"])
            if (o.is_string()) out.insert(o.get<std::string>());
    return out;
}
}  // namespace

AgentResult presence_heartbeat_op(Document& doc, const nlohmann::json& op) {
    const std::string actor = str_of(op, "actor");
    if (actor.empty()) return fail("presence_heartbeat: missing 'actor'");
    const std::set<std::string> intent = objects_of(op);
    nlohmann::json conflicts = conflicts_for(doc, actor, intent);
    nlohmann::json intent_arr = nlohmann::json::array();
    for (const auto& o : intent) intent_arr.push_back(o);
    v5(doc)["presence"][actor] = {
        {"actor", actor},
        {"tick", doc.scene.protocol.tick},
        {"intent", intent_arr},
        {"note", str_of(op, "note")}};
    nlohmann::json present = nlohmann::json::array();
    for (auto it = v5(doc)["presence"].begin();
         it != v5(doc)["presence"].end(); ++it)
        present.push_back(it.value());
    return ok_data({{"present", present},
                    {"conflicts", conflicts},
                    {"conflict_count", static_cast<int>(conflicts.size())},
                    {"mutated", true}});
}

AgentResult touch_conflicts_op(const Document& doc, const nlohmann::json& op) {
    const std::string actor = str_of(op, "actor");
    std::set<std::string> objects = objects_of(op);
    if (op.contains("ops") && op["ops"].is_array())
        touches_of(op, objects);
    if (objects.empty())
        return fail("touch_conflicts: pass 'objects' or 'ops' to check");
    nlohmann::json conflicts = conflicts_for(doc, actor, objects);
    nlohmann::json objs = nlohmann::json::array();
    for (const auto& o : objects) objs.push_back(o);
    return ok_data({{"objects", objs},
                    {"conflicts", conflicts},
                    {"conflict_count", static_cast<int>(conflicts.size())},
                    {"clear", conflicts.empty()}});
}

// ---------------------------------------------------------------------------
// Per-domain verification triads
// ---------------------------------------------------------------------------

namespace {

struct Finding {
    std::string code, severity, subject, message, fix_op, lens;
    bool fixable = false;
};

nlohmann::json findings_json(const std::vector<Finding>& fs) {
    nlohmann::json out = nlohmann::json::array();
    for (const auto& f : fs)
        out.push_back({{"code", f.code},
                       {"severity", f.severity},
                       {"subject", f.subject},
                       {"message", f.message},
                       {"fix_op", f.fix_op},
                       {"fixable", f.fixable},
                       {"lens", f.lens}});
    return out;
}

AgentResult check_result(const char* domain, const std::vector<Finding>& fs,
                         nlohmann::json measured) {
    int errors = 0, warnings = 0;
    for (const auto& f : fs)
        (f.severity == "error" ? errors : warnings)++;
    return ok_data({{"domain", domain},
                    {"findings", findings_json(fs)},
                    {"errors", errors},
                    {"warnings", warnings},
                    {"measured", measured}});
}

AgentResult gate_result(const char* domain, const std::vector<Finding>& fs,
                        const nlohmann::json& op, nlohmann::json measured) {
    int errors = 0, warnings = 0;
    for (const auto& f : fs)
        (f.severity == "error" ? errors : warnings)++;
    const int max_errors = op.value("max_errors", 0);
    const int max_warnings = op.value("max_warnings", 0);
    const bool pass = errors <= max_errors && warnings <= max_warnings;
    return ok_data({{"domain", domain},
                    {"verdict", pass ? "pass" : "fail"},
                    {"errors", errors},
                    {"warnings", warnings},
                    {"max_errors", max_errors},
                    {"max_warnings", max_warnings},
                    {"findings", findings_json(fs)},
                    {"measured", measured}});
}

bool finite3(const Vec3& v) {
    return std::isfinite(v.x) && std::isfinite(v.y) && std::isfinite(v.z);
}

double clampd(double v, double lo, double hi) {
    return std::max(lo, std::min(hi, v));
}

// --- Rigging ---------------------------------------------------------------

std::vector<Finding> rig_findings(const Scene& s, nlohmann::json& measured) {
    std::vector<Finding> fs;
    int bones = 0, skinned_meshes = 0, bad_weight_verts = 0;
    for (size_t i = 0; i < s.nodes.size(); ++i) {
        const Node& n = s.nodes[i];
        if (n.type != NodeType::Bone) continue;
        ++bones;
        if (n.parent >= static_cast<int>(s.nodes.size()))
            fs.push_back({"rig_parent_range", "error", n.name,
                          "parent index out of range", "verify_rig_repair",
                          "lens_linework", true});
        else if (n.parent >= 0 &&
                 s.nodes[static_cast<size_t>(n.parent)].type != NodeType::Bone)
            fs.push_back({"rig_parent_not_bone", "error", n.name,
                          "parent is not a bone node", "verify_rig_repair",
                          "lens_linework", true});
        // Cycle walk, bounded.
        std::set<int> seen;
        int p = static_cast<int>(i);
        bool cycle = false;
        while (p >= 0 && p < static_cast<int>(s.nodes.size())) {
            if (!seen.insert(p).second) { cycle = true; break; }
            p = s.nodes[static_cast<size_t>(p)].parent;
        }
        if (cycle)
            fs.push_back({"rig_parent_cycle", "error", n.name,
                          "bone parent chain cycles", "verify_rig_repair",
                          "lens_linework", true});
        if (!(n.bone_length > 0) || !std::isfinite(n.bone_length))
            fs.push_back({"rig_bone_length", "warning", n.name,
                          "bone_length is not positive", "verify_rig_repair",
                          "lens_linework", true});
        if (!finite3(n.translation) || !finite3(n.rotation_deg))
            fs.push_back({"rig_non_finite", "error", n.name,
                          "bone transform is non-finite", "", "lens_linework",
                          false});
    }
    for (const Mesh& m : s.meshes) {
        if (m.skin.empty()) continue;
        ++skinned_meshes;
        if (m.skin.size() != m.positions.size())
            fs.push_back({"rig_skin_count", "error", m.name,
                          "skin entries != position count", "",
                          "lens_linework", false});
        if (!m.inv_bind.empty() && m.inv_bind.size() != m.joints.size())
            fs.push_back({"rig_inv_bind_count", "error", m.name,
                          "inv_bind count != joint count", "",
                          "lens_linework", false});
        for (int j : m.joints)
            if (j < 0 || j >= static_cast<int>(s.nodes.size()))
                fs.push_back({"rig_joint_range", "error", m.name,
                              "joint index out of range", "",
                              "lens_linework", false});
        int bad = 0, unweighted = 0, neg = 0;
        for (const SkinVert& sv : m.skin) {
            double sum = 0;
            for (int k = 0; k < 4; ++k) {
                sum += sv.w[k];
                if (sv.w[k] < 0) ++neg;
                if (sv.w[k] > 0 &&
                    sv.j[k] >= static_cast<int>(m.joints.size()))
                    ++bad;
            }
            if (sum <= 1e-6) ++unweighted;
            else if (std::abs(sum - 1.0) > 1e-3) ++bad_weight_verts;
        }
        if (bad)
            fs.push_back({"rig_skin_joint_range", "error", m.name,
                          std::to_string(bad) +
                              " weighted slot(s) name a joint the mesh "
                              "does not have",
                          "verify_rig_repair", "lens_linework", true});
        if (unweighted)
            fs.push_back({"rig_unweighted_verts", "error", m.name,
                          std::to_string(unweighted) +
                              " vert(s) have zero total skin weight",
                          "verify_rig_repair", "lens_linework", true});
        if (neg)
            fs.push_back({"rig_negative_weights", "error", m.name,
                          std::to_string(neg) + " negative skin weight(s)",
                          "verify_rig_repair", "lens_linework", true});
    }
    if (bad_weight_verts)
        fs.push_back({"rig_weight_sum", "warning", "scene",
                      std::to_string(bad_weight_verts) +
                          " vert(s) have skin weights not summing to 1",
                      "verify_rig_repair", "lens_linework", true});
    for (const Constraint& c : s.constraints) {
        if (s.find_node(c.target) < 0 || s.find_node(c.source) < 0)
            fs.push_back({"rig_constraint_dangling", "error", c.name,
                          "constraint target or source node is missing",
                          "verify_rig_repair", "lens_linework", true});
        if (c.weight < 0 || c.weight > 1)
            fs.push_back({"rig_constraint_weight", "warning", c.name,
                          "constraint weight outside [0,1]",
                          "verify_rig_repair", "lens_linework", true});
    }
    measured = {{"bones", bones},
                {"skinned_meshes", skinned_meshes},
                {"constraints", static_cast<int>(s.constraints.size())}};
    return fs;
}

// --- Animation -------------------------------------------------------------

std::vector<Finding> anim_findings(const Scene& s, nlohmann::json& measured) {
    std::vector<Finding> fs;
    int tracks = 0, keys = 0;
    for (const Clip& clip : s.clips) {
        if (!(clip.fps > 0) || !std::isfinite(clip.fps))
            fs.push_back({"anim_fps", "error", clip.name,
                          "clip fps is not positive", "verify_anim_repair",
                          "lens_contour", true});
        if (clip.tracks.empty())
            fs.push_back({"anim_empty_clip", "warning", clip.name,
                          "clip has no tracks", "", "lens_contour", false});
        for (const Track& t : clip.tracks) {
            ++tracks;
            keys += static_cast<int>(t.keys.size());
            if (t.keys.empty()) {
                fs.push_back({"anim_empty_track", "warning",
                              clip.name + "/" + t.node, "track has no keys",
                              "verify_anim_repair", "lens_contour", true});
                continue;
            }
            if (s.find_node(t.node) < 0)
                fs.push_back({"anim_track_node_missing", "error",
                              clip.name + "/" + t.node,
                              "track node does not exist",
                              "verify_anim_repair", "lens_contour", true});
            for (size_t i = 0; i < t.keys.size(); ++i) {
                const Keyframe& k = t.keys[i];
                if (!finite3(k.value))
                    fs.push_back({"anim_non_finite_key", "error",
                                  clip.name + "/" + t.node,
                                  "key value is non-finite", "",
                                  "lens_contour", false});
                if (t.channel == Channel::Scale &&
                    (k.value.x == 0 || k.value.y == 0 || k.value.z == 0))
                    fs.push_back({"anim_zero_scale_key", "warning",
                                  clip.name + "/" + t.node,
                                  "scale key has a zero component",
                                  "verify_anim_repair", "lens_contour", true});
                if (i > 0 && t.keys[i - 1].frame > k.frame)
                    fs.push_back({"anim_keys_unsorted", "error",
                                  clip.name + "/" + t.node,
                                  "keys are not sorted by frame",
                                  "verify_anim_repair", "lens_contour", true});
                if (i > 0 && t.keys[i - 1].frame == k.frame)
                    fs.push_back({"anim_duplicate_frame", "warning",
                                  clip.name + "/" + t.node,
                                  "two keys share frame " +
                                      std::to_string(k.frame),
                                  "verify_anim_repair", "lens_contour", true});
            }
        }
    }
    if (s.active_clip >= static_cast<int>(s.clips.size()))
        fs.push_back({"anim_active_clip_range", "error", "scene",
                      "active_clip index out of range",
                      "verify_anim_repair", "lens_contour", true});
    for (const NlaStrip& st : s.nla_strips) {
        if (s.find_clip(st.clip) < 0)
            fs.push_back({"anim_nla_clip_missing", "error", st.name,
                          "NLA strip clip does not exist",
                          "verify_anim_repair", "lens_contour", true});
        if (!(st.repeat > 0))
            fs.push_back({"anim_nla_repeat", "error", st.name,
                          "NLA repeat is not positive",
                          "verify_anim_repair", "lens_contour", true});
        if (st.weight < 0 || st.weight > 1 || st.fade_in < 0 ||
            st.fade_out < 0)
            fs.push_back({"anim_nla_blend_range", "warning", st.name,
                          "NLA weight/fade outside valid range",
                          "verify_anim_repair", "lens_contour", true});
    }
    for (const Driver& d : s.drivers)
        if (s.find_node(d.source_node) < 0 || s.find_node(d.target_node) < 0)
            fs.push_back({"anim_driver_dangling", "error", d.name,
                          "driver source or target node is missing",
                          "verify_anim_repair", "lens_contour", true});
    measured = {{"clips", static_cast<int>(s.clips.size())},
                {"tracks", tracks},
                {"keys", keys},
                {"nla_strips", static_cast<int>(s.nla_strips.size())},
                {"drivers", static_cast<int>(s.drivers.size())}};
    return fs;
}

// --- Material --------------------------------------------------------------

std::vector<Finding> material_findings(const Scene& s,
                                       nlohmann::json& measured) {
    std::vector<Finding> fs;
    std::set<std::string> names;
    std::set<int> used;
    for (const Node& n : s.nodes)
        if (n.material >= 0) used.insert(n.material);
    for (size_t i = 0; i < s.materials.size(); ++i) {
        const Material& m = s.materials[i];
        if (!names.insert(m.name).second)
            fs.push_back({"material_duplicate_name", "warning", m.name,
                          "duplicate material name", "", "lens_material",
                          false});
        auto range = [&](const char* code, double v, double lo, double hi,
                         const char* what) {
            if (!std::isfinite(v) || v < lo || v > hi)
                fs.push_back({code, "error", m.name,
                              std::string(what) + " outside [" +
                                  std::to_string(lo) + "," +
                                  std::to_string(hi) + "]",
                              "verify_material_repair", "lens_material",
                              true});
        };
        range("material_albedo_range", m.albedo.x, 0, 1, "albedo.r");
        range("material_albedo_range", m.albedo.y, 0, 1, "albedo.g");
        range("material_albedo_range", m.albedo.z, 0, 1, "albedo.b");
        range("material_roughness_range", m.roughness, 0, 1, "roughness");
        range("material_metallic_range", m.metallic, 0, 1, "metallic");
        range("material_opacity_range", m.opacity, 0, 1, "opacity");
        range("material_sss_range", m.sss, 0, 1, "sss");
        range("material_occlusion_range", m.occlusion_strength, 0, 1,
              "occlusion_strength");
        range("material_transmission_range", m.transmission, 0, 1,
              "transmission");
        range("material_ior_range", m.ior, 1, 3, "ior");
        range("material_specular_range", m.specular_factor, 0, 1,
              "specular_factor");
        if (m.emission < 0 || !std::isfinite(m.emission))
            fs.push_back({"material_emission_range", "error", m.name,
                          "emission is negative or non-finite",
                          "verify_material_repair", "lens_material", true});
        if (m.alpha_mode == Material::AlphaMode::Mask &&
            !(m.alpha_cutoff > 0 && m.alpha_cutoff < 1))
            fs.push_back({"material_alpha_cutoff", "error", m.name,
                          "mask alpha_cutoff outside (0,1)",
                          "verify_material_repair", "lens_material", true});
        if (!(m.normal_scale > 0) || !std::isfinite(m.normal_scale))
            fs.push_back({"material_normal_scale", "warning", m.name,
                          "normal_scale is not positive",
                          "verify_material_repair", "lens_material", true});
        const int slots[5] = {m.tex_base_color, m.tex_metallic_roughness,
                              m.tex_normal, m.tex_occlusion, m.tex_emissive};
        for (int t : slots)
            if (t >= static_cast<int>(s.textures.size()))
                fs.push_back({"material_tex_slot_range", "error", m.name,
                              "texture slot index out of range",
                              "verify_material_repair", "lens_material",
                              true});
        if (!used.count(static_cast<int>(i)))
            fs.push_back({"material_unused", "warning", m.name,
                          "material is not assigned to any node", "",
                          "lens_material", false});
    }
    for (const Node& n : s.nodes)
        if (n.material >= static_cast<int>(s.materials.size()))
            fs.push_back({"material_node_index_range", "error", n.name,
                          "node material index out of range",
                          "verify_material_repair", "lens_material", true});
    for (const Texture& t : s.textures)
        if (t.bytes.empty())
            fs.push_back({"material_texture_empty", "warning", t.name,
                          "texture has no bytes", "", "lens_material",
                          false});
    measured = {{"materials", static_cast<int>(s.materials.size())},
                {"textures", static_cast<int>(s.textures.size())},
                {"used_materials", static_cast<int>(used.size())}};
    return fs;
}

// --- Physics (spec-based; scene stores no bodies) --------------------------

nlohmann::json physics_spec_of(const Document& doc, const nlohmann::json& op) {
    if (op.contains("spec") && op["spec"].is_object()) return op["spec"];
    const nlohmann::json& v = v5c(doc);
    if (v.is_object() && v.contains("physics_spec")) return v["physics_spec"];
    return nlohmann::json::object();
}

std::vector<Finding> physics_findings(const nlohmann::json& spec,
                                      nlohmann::json& measured) {
    std::vector<Finding> fs;
    const double dt = spec.value("dt", 1.0 / 60.0);
    if (!(dt > 0) || dt > 0.1)
        fs.push_back({"physics_dt", "error", "spec",
                      "dt outside (0, 0.1] seconds", "verify_physics_repair",
                      "lens_depth", true});
    const int steps = spec.value("steps", 0);
    if (steps < 0)
        fs.push_back({"physics_steps", "error", "spec", "steps is negative",
                      "verify_physics_repair", "lens_depth", true});
    nlohmann::json bodies = spec.value("bodies", nlohmann::json::array());
    if (!bodies.is_array() || bodies.empty())
        fs.push_back({"physics_no_bodies", "warning", "spec",
                      "spec has no bodies", "", "lens_depth", false});
    std::set<std::string> names;
    struct Sphere { std::string name; double x, y, z, r; };
    std::vector<Sphere> spheres;
    if (bodies.is_array())
        for (const auto& b : bodies) {
            if (!b.is_object()) continue;
            const std::string name = str_of(b, "name", "(unnamed)");
            if (!names.insert(name).second)
                fs.push_back({"physics_duplicate_body", "error", name,
                              "duplicate body name", "verify_physics_repair",
                              "lens_depth", true});
            const bool is_static = b.value("static", false);
            const double mass = b.value("mass", 1.0);
            if (!is_static && !(mass > 0))
                fs.push_back({"physics_mass", "error", name,
                              "dynamic body mass is not positive",
                              "verify_physics_repair", "lens_depth", true});
            const double rest = b.value("restitution", 0.5);
            const double fric = b.value("friction", 0.5);
            if (rest < 0 || rest > 1 || fric < 0 || fric > 1)
                fs.push_back({"physics_contact_range", "warning", name,
                              "restitution/friction outside [0,1]",
                              "verify_physics_repair", "lens_depth", true});
            const double radius = b.value("radius", 0.5);
            if (str_of(b, "shape", "sphere") == "sphere" && !(radius > 0))
                fs.push_back({"physics_radius", "error", name,
                              "sphere radius is not positive",
                              "verify_physics_repair", "lens_depth", true});
            nlohmann::json pos = b.value("position", nlohmann::json::array());
            if (pos.is_array() && pos.size() == 3 && radius > 0)
                spheres.push_back({name, pos[0].get<double>(),
                                   pos[1].get<double>(), pos[2].get<double>(),
                                   radius});
        }
    int overlaps = 0;
    for (size_t i = 0; i < spheres.size(); ++i)
        for (size_t j = i + 1; j < spheres.size(); ++j) {
            const double dx = spheres[i].x - spheres[j].x;
            const double dy = spheres[i].y - spheres[j].y;
            const double dz = spheres[i].z - spheres[j].z;
            const double d = std::sqrt(dx * dx + dy * dy + dz * dz);
            if (d < spheres[i].r + spheres[j].r - 1e-9) {
                ++overlaps;
                fs.push_back({"physics_initial_overlap", "warning",
                              spheres[i].name + "/" + spheres[j].name,
                              "spheres interpenetrate at t=0 by " +
                                  std::to_string(spheres[i].r + spheres[j].r - d),
                              "", "lens_depth", false});
            }
        }
    measured = {{"bodies", bodies.is_array()
                                ? static_cast<int>(bodies.size()) : 0},
                {"dt", dt},
                {"steps", steps},
                {"initial_overlaps", overlaps}};
    return fs;
}

// --- Sequencer -------------------------------------------------------------

std::vector<Finding> seq_findings(const Scene& s, nlohmann::json& measured) {
    std::vector<Finding> fs;
    const nlohmann::json& cfg = s.seq.config;
    if (cfg.value("fps", 24) <= 0 || cfg.value("width", 320) <= 0 ||
        cfg.value("height", 180) <= 0)
        fs.push_back({"seq_config", "error", "config",
                      "fps/width/height not positive", "verify_seq_repair",
                      "", true});
    struct Span { std::string name; int channel, start, end; };
    std::vector<Span> spans;
    int max_end = 0;
    for (const auto& st : s.seq.strips) {
        if (!st.is_object()) continue;
        const std::string name = str_of(st, "name", "(unnamed)");
        const int start = st.value("start", 1);
        const int duration = st.value("duration", 0);
        if (start < 1)
            fs.push_back({"seq_start", "error", name,
                          "strip start before frame 1", "verify_seq_repair",
                          "", true});
        if (duration <= 0)
            fs.push_back({"seq_duration", "error", name,
                          "strip duration is not positive",
                          "verify_seq_repair", "", true});
        if (!(st.value("speed", 1.0) > 0))
            fs.push_back({"seq_speed", "error", name,
                          "strip speed is not positive", "verify_seq_repair",
                          "", true});
        const double opacity = st.value("opacity", 1.0);
        if (opacity < 0 || opacity > 1)
            fs.push_back({"seq_opacity", "warning", name,
                          "strip opacity outside [0,1]",
                          "verify_seq_repair", "", true});
        if (st.value("fade_in", 0) > duration ||
            st.value("fade_out", 0) > duration)
            fs.push_back({"seq_fade", "warning", name,
                          "fade longer than strip duration",
                          "verify_seq_repair", "", true});
        const std::string camera = str_of(st, "camera");
        if (!camera.empty() && s.find_node(camera) < 0)
            fs.push_back({"seq_camera_missing", "error", name,
                          "strip camera node does not exist",
                          "verify_seq_repair", "", true});
        spans.push_back({name, st.value("channel", 0), start,
                         start + std::max(duration, 0)});
        max_end = std::max(max_end, start + std::max(duration, 0));
    }
    int overlaps = 0;
    for (size_t i = 0; i < spans.size(); ++i)
        for (size_t j = i + 1; j < spans.size(); ++j)
            if (spans[i].channel == spans[j].channel &&
                spans[i].start < spans[j].end &&
                spans[j].start < spans[i].end) {
                ++overlaps;
                fs.push_back({"seq_overlap", "warning",
                              spans[i].name + "/" + spans[j].name,
                              "strips overlap on channel " +
                                  std::to_string(spans[i].channel),
                              "", "", false});
            }
    measured = {{"strips", static_cast<int>(s.seq.strips.size())},
                {"timeline_frames", max_end},
                {"same_channel_overlaps", overlaps}};
    return fs;
}

AgentResult repair_result(const char* domain, int before_errors,
                          int before_warnings, const std::vector<Finding>& after,
                          nlohmann::json repairs, nlohmann::json measured) {
    int errors = 0, warnings = 0;
    for (const auto& f : after)
        (f.severity == "error" ? errors : warnings)++;
    return ok_data({{"domain", domain},
                    {"repairs", repairs},
                    {"repair_count", static_cast<int>(repairs.size())},
                    {"before", {{"errors", before_errors},
                                {"warnings", before_warnings}}},
                    {"after", {{"errors", errors}, {"warnings", warnings}}},
                    {"remaining", findings_json(after)},
                    {"measured", measured},
                    {"mutated", !repairs.empty()}});
}

void count_fw(const std::vector<Finding>& fs, int& e, int& w) {
    e = w = 0;
    for (const auto& f : fs) (f.severity == "error" ? e : w)++;
}

}  // namespace

AgentResult verify_rig_check_op(const Document& doc, const nlohmann::json&) {
    nlohmann::json m;
    return check_result("rigging", rig_findings(doc.scene, m), m);
}
AgentResult verify_rig_gate_op(const Document& doc, const nlohmann::json& op) {
    nlohmann::json m;
    return gate_result("rigging", rig_findings(doc.scene, m), op, m);
}
AgentResult verify_rig_repair_op(Document& doc, const nlohmann::json&) {
    Scene& s = doc.scene;
    nlohmann::json m;
    int be, bw;
    count_fw(rig_findings(s, m), be, bw);
    nlohmann::json repairs = nlohmann::json::array();
    for (size_t i = 0; i < s.nodes.size(); ++i) {
        Node& n = s.nodes[i];
        if (n.type != NodeType::Bone) continue;
        if (n.parent >= static_cast<int>(s.nodes.size()) ||
            (n.parent >= 0 &&
             s.nodes[static_cast<size_t>(n.parent)].type != NodeType::Bone)) {
            repairs.push_back("detached bone '" + n.name +
                              "' from invalid parent");
            n.parent = -1;
        }
        std::set<int> seen;
        int p = static_cast<int>(i);
        bool cycle = false;
        while (p >= 0 && p < static_cast<int>(s.nodes.size())) {
            if (!seen.insert(p).second) { cycle = true; break; }
            p = s.nodes[static_cast<size_t>(p)].parent;
        }
        if (cycle) {
            repairs.push_back("broke parent cycle at bone '" + n.name + "'");
            n.parent = -1;
        }
        if (!(n.bone_length > 0) || !std::isfinite(n.bone_length)) {
            n.bone_length = 0.2f;
            repairs.push_back("set bone_length 0.2 on '" + n.name + "'");
        }
    }
    for (Mesh& mesh : s.meshes) {
        int fixed = 0;
        for (SkinVert& sv : mesh.skin) {
            double sum = 0;
            bool changed = false;
            for (int k = 0; k < 4; ++k) {
                if (sv.w[k] < 0) { sv.w[k] = 0; changed = true; }
                if (sv.w[k] > 0 &&
                    sv.j[k] >= static_cast<int>(mesh.joints.size())) {
                    sv.w[k] = 0;
                    changed = true;
                }
                sum += sv.w[k];
            }
            if (sum <= 1e-6) {
                if (!mesh.joints.empty()) {
                    sv.j[0] = 0;
                    sv.w[0] = 1;
                    changed = true;
                }
            } else if (std::abs(sum - 1.0) > 1e-3) {
                for (int k = 0; k < 4; ++k)
                    sv.w[k] = static_cast<float>(sv.w[k] / sum);
                changed = true;
            }
            if (changed) ++fixed;
        }
        if (fixed)
            repairs.push_back("renormalised/repaired skin weights on " +
                              std::to_string(fixed) + " vert(s) of '" +
                              mesh.name + "'");
    }
    std::vector<Constraint> kept;
    for (Constraint c : s.constraints) {
        if (s.find_node(c.target) < 0 || s.find_node(c.source) < 0) {
            repairs.push_back("removed dangling constraint '" + c.name + "'");
            continue;
        }
        if (c.weight < 0 || c.weight > 1) {
            c.weight = static_cast<float>(clampd(c.weight, 0, 1));
            repairs.push_back("clamped constraint weight on '" + c.name + "'");
        }
        kept.push_back(c);
    }
    s.constraints = kept;
    return repair_result("rigging", be, bw, rig_findings(s, m), repairs, m);
}

AgentResult verify_anim_check_op(const Document& doc, const nlohmann::json&) {
    nlohmann::json m;
    return check_result("animation", anim_findings(doc.scene, m), m);
}
AgentResult verify_anim_gate_op(const Document& doc,
                                const nlohmann::json& op) {
    nlohmann::json m;
    return gate_result("animation", anim_findings(doc.scene, m), op, m);
}
AgentResult verify_anim_repair_op(Document& doc, const nlohmann::json&) {
    Scene& s = doc.scene;
    nlohmann::json m;
    int be, bw;
    count_fw(anim_findings(s, m), be, bw);
    nlohmann::json repairs = nlohmann::json::array();
    for (Clip& clip : s.clips) {
        if (!(clip.fps > 0) || !std::isfinite(clip.fps)) {
            clip.fps = 24.0f;
            repairs.push_back("set fps 24 on clip '" + clip.name + "'");
        }
        std::vector<Track> kept;
        for (Track t : clip.tracks) {
            if (t.keys.empty()) {
                repairs.push_back("removed empty track '" + clip.name + "/" +
                                  t.node + "'");
                continue;
            }
            if (s.find_node(t.node) < 0) {
                repairs.push_back("removed track for missing node '" +
                                  clip.name + "/" + t.node + "'");
                continue;
            }
            std::stable_sort(t.keys.begin(), t.keys.end(),
                             [](const Keyframe& a, const Keyframe& b) {
                                 return a.frame < b.frame;
                             });
            std::vector<Keyframe> dedup;
            for (const Keyframe& k : t.keys) {
                if (!dedup.empty() && dedup.back().frame == k.frame) {
                    dedup.back() = k;
                    repairs.push_back("kept last key at duplicate frame " +
                                      std::to_string(k.frame) + " on '" +
                                      clip.name + "/" + t.node + "'");
                } else {
                    dedup.push_back(k);
                }
            }
            t.keys = dedup;
            if (t.channel == Channel::Scale)
                for (Keyframe& k : t.keys) {
                    float* comps[3] = {&k.value.x, &k.value.y, &k.value.z};
                    for (float* c : comps)
                        if (*c == 0) {
                            *c = 0.001f;
                            repairs.push_back(
                                "lifted zero scale component to 0.001 on '" +
                                clip.name + "/" + t.node + "'");
                        }
                }
            kept.push_back(t);
        }
        clip.tracks = kept;
    }
    if (s.active_clip >= static_cast<int>(s.clips.size())) {
        s.active_clip = s.clips.empty() ? -1 : 0;
        repairs.push_back("reset active_clip into range");
    }
    std::vector<NlaStrip> kept_strips;
    for (NlaStrip st : s.nla_strips) {
        if (s.find_clip(st.clip) < 0) {
            repairs.push_back("removed NLA strip '" + st.name +
                              "' with missing clip");
            continue;
        }
        if (!(st.repeat > 0)) {
            st.repeat = 1.0;
            repairs.push_back("set repeat 1 on NLA strip '" + st.name + "'");
        }
        const double w = clampd(st.weight, 0, 1);
        if (w != st.weight || st.fade_in < 0 || st.fade_out < 0) {
            st.weight = w;
            st.fade_in = std::max(st.fade_in, 0);
            st.fade_out = std::max(st.fade_out, 0);
            repairs.push_back("clamped NLA blend on '" + st.name + "'");
        }
        kept_strips.push_back(st);
    }
    s.nla_strips = kept_strips;
    std::vector<Driver> kept_drivers;
    for (const Driver& d : s.drivers) {
        if (s.find_node(d.source_node) < 0 || s.find_node(d.target_node) < 0) {
            repairs.push_back("removed dangling driver '" + d.name + "'");
            continue;
        }
        kept_drivers.push_back(d);
    }
    s.drivers = kept_drivers;
    return repair_result("animation", be, bw, anim_findings(s, m), repairs, m);
}

AgentResult verify_material_check_op(const Document& doc,
                                     const nlohmann::json&) {
    nlohmann::json m;
    return check_result("material", material_findings(doc.scene, m), m);
}
AgentResult verify_material_gate_op(const Document& doc,
                                    const nlohmann::json& op) {
    nlohmann::json m;
    return gate_result("material", material_findings(doc.scene, m), op, m);
}
AgentResult verify_material_repair_op(Document& doc, const nlohmann::json&) {
    Scene& s = doc.scene;
    nlohmann::json m;
    int be, bw;
    count_fw(material_findings(s, m), be, bw);
    nlohmann::json repairs = nlohmann::json::array();
    for (Material& mat : s.materials) {
        bool changed = false;
        auto cl = [&](float& v, float lo, float hi) {
            const float nv = std::isfinite(v)
                                 ? static_cast<float>(clampd(v, lo, hi))
                                 : lo;
            if (nv != v) { v = nv; changed = true; }
        };
        cl(mat.albedo.x, 0, 1); cl(mat.albedo.y, 0, 1); cl(mat.albedo.z, 0, 1);
        cl(mat.roughness, 0, 1); cl(mat.metallic, 0, 1);
        cl(mat.opacity, 0, 1); cl(mat.sss, 0, 1);
        cl(mat.occlusion_strength, 0, 1);
        cl(mat.transmission, 0, 1); cl(mat.ior, 1, 3);
        cl(mat.specular_factor, 0, 1);
        if (mat.emission < 0 || !std::isfinite(mat.emission)) {
            mat.emission = 0;
            changed = true;
        }
        if (mat.alpha_mode == Material::AlphaMode::Mask &&
            !(mat.alpha_cutoff > 0 && mat.alpha_cutoff < 1)) {
            mat.alpha_cutoff = 0.5f;
            changed = true;
        }
        if (!(mat.normal_scale > 0) || !std::isfinite(mat.normal_scale)) {
            mat.normal_scale = 1.0f;
            changed = true;
        }
        int* slots[5] = {&mat.tex_base_color, &mat.tex_metallic_roughness,
                         &mat.tex_normal, &mat.tex_occlusion,
                         &mat.tex_emissive};
        for (int* t : slots)
            if (*t >= static_cast<int>(s.textures.size())) {
                *t = -1;
                changed = true;
            }
        if (changed)
            repairs.push_back("clamped/cleared invalid fields on material '" +
                              mat.name + "'");
    }
    for (Node& n : s.nodes)
        if (n.material >= static_cast<int>(s.materials.size())) {
            n.material = -1;
            repairs.push_back("cleared out-of-range material index on node '" +
                              n.name + "'");
        }
    return repair_result("material", be, bw, material_findings(s, m), repairs,
                         m);
}

AgentResult verify_physics_check_op(const Document& doc,
                                    const nlohmann::json& op) {
    nlohmann::json m;
    return check_result("physics", physics_findings(physics_spec_of(doc, op), m),
                        m);
}
AgentResult verify_physics_gate_op(const Document& doc,
                                   const nlohmann::json& op) {
    nlohmann::json m;
    return gate_result("physics", physics_findings(physics_spec_of(doc, op), m),
                       op, m);
}
AgentResult verify_physics_repair_op(Document& doc, const nlohmann::json& op) {
    nlohmann::json spec = physics_spec_of(doc, op);
    nlohmann::json m;
    int be, bw;
    count_fw(physics_findings(spec, m), be, bw);
    nlohmann::json repairs = nlohmann::json::array();
    const double dt = spec.value("dt", 1.0 / 60.0);
    if (!(dt > 0) || dt > 0.1) {
        spec["dt"] = 1.0 / 60.0;
        repairs.push_back("set dt to 1/60");
    }
    if (spec.value("steps", 0) < 0) {
        spec["steps"] = 0;
        repairs.push_back("set steps to 0");
    }
    if (spec.contains("bodies") && spec["bodies"].is_array()) {
        std::set<std::string> names;
        for (auto& b : spec["bodies"]) {
            if (!b.is_object()) continue;
            std::string name = str_of(b, "name", "(unnamed)");
            if (!names.insert(name).second) {
                int suffix = 2;
                while (names.count(name + "_" + std::to_string(suffix)))
                    ++suffix;
                const std::string renamed = name + "_" + std::to_string(suffix);
                names.insert(renamed);
                b["name"] = renamed;
                repairs.push_back("renamed duplicate body '" + name + "' to '" +
                                  renamed + "'");
                name = renamed;
            }
            if (!b.value("static", false) && !(b.value("mass", 1.0) > 0)) {
                b["mass"] = 1.0;
                repairs.push_back("set mass 1 on body '" + name + "'");
            }
            for (const char* k : {"restitution", "friction"}) {
                const double v = b.value(k, 0.5);
                if (v < 0 || v > 1) {
                    b[k] = clampd(v, 0, 1);
                    repairs.push_back(std::string("clamped ") + k +
                                      " on body '" + name + "'");
                }
            }
            if (str_of(b, "shape", "sphere") == "sphere" &&
                !(b.value("radius", 0.5) > 0)) {
                b["radius"] = 0.5;
                repairs.push_back("set radius 0.5 on body '" + name + "'");
            }
        }
    }
    v5(doc)["physics_spec"] = spec;
    AgentResult out =
        repair_result("physics", be, bw, physics_findings(spec, m), repairs, m);
    out.data["spec"] = spec;
    out.data["mutated"] = true;  // corrected spec is stored either way
    return out;
}

AgentResult verify_seq_check_op(const Document& doc, const nlohmann::json&) {
    nlohmann::json m;
    return check_result("sequencer", seq_findings(doc.scene, m), m);
}
AgentResult verify_seq_gate_op(const Document& doc, const nlohmann::json& op) {
    nlohmann::json m;
    return gate_result("sequencer", seq_findings(doc.scene, m), op, m);
}
AgentResult verify_seq_repair_op(Document& doc, const nlohmann::json&) {
    Scene& s = doc.scene;
    nlohmann::json m;
    int be, bw;
    count_fw(seq_findings(s, m), be, bw);
    nlohmann::json repairs = nlohmann::json::array();
    nlohmann::json& cfg = s.seq.config;
    if (cfg.value("fps", 24) <= 0) { cfg["fps"] = 24; repairs.push_back("set seq fps 24"); }
    if (cfg.value("width", 320) <= 0) { cfg["width"] = 320; repairs.push_back("set seq width 320"); }
    if (cfg.value("height", 180) <= 0) { cfg["height"] = 180; repairs.push_back("set seq height 180"); }
    for (auto& st : s.seq.strips) {
        if (!st.is_object()) continue;
        const std::string name = str_of(st, "name", "(unnamed)");
        bool changed = false;
        if (st.value("start", 1) < 1) { st["start"] = 1; changed = true; }
        if (st.value("duration", 0) <= 0) { st["duration"] = 1; changed = true; }
        if (!(st.value("speed", 1.0) > 0)) { st["speed"] = 1.0; changed = true; }
        const double opacity = st.value("opacity", 1.0);
        if (opacity < 0 || opacity > 1) {
            st["opacity"] = clampd(opacity, 0, 1);
            changed = true;
        }
        const int duration = st.value("duration", 1);
        if (st.value("fade_in", 0) > duration) {
            st["fade_in"] = duration;
            changed = true;
        }
        if (st.value("fade_out", 0) > duration) {
            st["fade_out"] = duration;
            changed = true;
        }
        const std::string camera = str_of(st, "camera");
        if (!camera.empty() && s.find_node(camera) < 0) {
            st.erase("camera");
            changed = true;
        }
        if (changed)
            repairs.push_back("repaired strip '" + name +
                              "' (start/duration/speed/opacity/fade/camera)");
    }
    return repair_result("sequencer", be, bw, seq_findings(s, m), repairs, m);
}

}  // namespace kiln
