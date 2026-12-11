// Beyond v3.0 (v4.0 slice 10) — Collaborative agent modelling via
// shared journal. See collab.hpp for the stated limits and the
// transport honesty note. The module is organised in the same shape
// as proto/seq: a CollabState on the Scene, one
// CollabResult-returning function per op, and no contact with the
// dispatcher — ops.cpp owns the single conversion point. Batch
// application and journal replay mirror proto.cpp's
// apply_batch_atomic / replay_journal (both file-local there), with
// two differences stated where they happen: replay seeds skipped
// entries verbatim so journal indices and submission bases
// reproduce exactly, and submission batches refuse nested collab
// ops.

#include "collab.hpp"

#include "../ops/ops.hpp"
#include "prov.hpp"
#include "scene.hpp"

#include <algorithm>
#include <map>
#include <set>

namespace kiln {
namespace {

CollabResult fail(const std::string& m) {
    CollabResult r;
    r.ok = false;
    r.message = m;
    return r;
}

CollabResult fail_data(const std::string& m, nlohmann::json data) {
    CollabResult r;
    r.ok = false;
    r.message = m;
    r.data = std::move(data);
    return r;
}

CollabResult ok_data(const std::string& m, nlohmann::json data) {
    CollabResult r;
    r.ok = true;
    r.message = m;
    r.data = std::move(data);
    return r;
}

/// Type-safe string field: nlohmann value() throws when the stored
/// type differs, so every field read goes through contains+is_string
/// (the Family L hostile-input lesson).
std::string str_field(const nlohmann::json& j, const char* key) {
    if (j.is_object() && j.contains(key) && j[key].is_string())
        return j[key].get<std::string>();
    return "";
}

bool bool_field(const nlohmann::json& j, const char* key) {
    return j.is_object() && j.contains(key) && j[key].is_boolean() &&
           j[key].get<bool>();
}

int int_field(const nlohmann::json& j, const char* key, int fallback) {
    return j.is_object() && j.contains(key) && j[key].is_number_integer()
               ? j[key].get<int>()
               : fallback;
}

std::string kind_of(const nlohmann::json& op) { return str_field(op, "op"); }

bool is_collab_op(const std::string& kind) {
    return kind.rfind("collab_", 0) == 0;
}

/// File-writing ops, mirrored from proto.cpp: replay skips them
/// (they change no scene state) and seeds their journal entries
/// verbatim so indices reproduce.
bool is_file_writing_op(const std::string& kind) {
    static const std::set<std::string> kFileOps = {
        "export_obj", "export_fbx", "export_glb", "export_lods",
        "verify_evidence", "verify_contact_sheet",
        "render_pathtrace", "render_denoise",
    };
    return kFileOps.count(kind) != 0;
}

/// A valid actor name: a non-empty string without whitespace, at
/// most 64 characters. Actor names are attribution, not auth —
/// this only keeps the journal readable and presence unambiguous.
bool valid_actor(const std::string& actor) {
    if (actor.empty() || actor.size() > 64) return false;
    for (char c : actor)
        if (c == ' ' || c == '\t' || c == '\n' || c == '\r') return false;
    return true;
}

std::string require_actor(const nlohmann::json& op, const char* kind,
                          CollabResult& err) {
    const std::string actor = str_field(op, "actor");
    if (!valid_actor(actor)) {
        err = fail(std::string(kind) +
                   ": 'actor' must be a non-empty name without whitespace "
                   "(join first with collab_join)");
        return "";
    }
    return actor;
}

bool actor_present(const Scene& s, const std::string& actor) {
    const nlohmann::json& actors = s.collab.actors;
    return actors.is_object() && actors.contains(actor) &&
           str_field(actors[actor], "status") == "present";
}

// ---------------------------------------------------------------------------
// Touch sets: which named objects an op may change.
// ---------------------------------------------------------------------------

struct TouchSet {
    bool scene_wide = false;
    std::set<std::string> names;

    bool intersects(const TouchSet& other) const {
        if (scene_wide || other.scene_wide) return true;
        for (const std::string& n : names)
            if (other.names.count(n)) return true;
        return false;
    }
    /// The shared names, for naming a conflict. Scene-wide on either
    /// side reports "*" plus any names the other side named.
    std::vector<std::string> shared_names(const TouchSet& other) const {
        std::vector<std::string> out;
        if (scene_wide || other.scene_wide) out.push_back("*");
        for (const std::string& n : names)
            if (other.names.count(n)) out.push_back(n);
        if (out.size() == 1 && out[0] == "*") {
            const TouchSet& named = scene_wide ? other : *this;
            for (const std::string& n : named.names) out.push_back(n);
        }
        return out;
    }
    nlohmann::json to_json() const {
        if (scene_wide) return nlohmann::json::array({"*"});
        nlohmann::json arr = nlohmann::json::array();
        for (const std::string& n : names) arr.push_back(n);
        return arr;
    }
};

/// Identity fields whose string value names the object an op acts
/// on, across the core modelling surface. Deliberately tight: ops
/// addressing other state (clips, textures, drafts, timelines)
/// through other fields find no identity here and fall back to
/// scene-wide — conservative, and the refusal names it.
const char* kIdentityFields[] = {"target", "name", "mesh", "object",
                                 "node",   "parent", "child"};

TouchSet touch_set_of_op(const nlohmann::json& op);

TouchSet touch_set_of_ops(const nlohmann::json& ops) {
    TouchSet out;
    if (!ops.is_array()) {
        out.scene_wide = true;
        return out;
    }
    for (const auto& inner : ops) {
        TouchSet t = touch_set_of_op(inner);
        if (t.scene_wide) out.scene_wide = true;
        out.names.insert(t.names.begin(), t.names.end());
    }
    return out;
}

TouchSet touch_set_of_op(const nlohmann::json& op) {
    TouchSet out;
    if (!op.is_object()) {
        out.scene_wide = true;
        return out;
    }
    const std::string kind = kind_of(op);
    // Scene-wide kinds: reset and the global undo/redo stacks move
    // every object at once. Presence ops touch no scene object.
    if (kind == "new" || kind == "undo" || kind == "redo" ||
        kind == "open" || kind == "load") {
        out.scene_wide = true;
        return out;
    }
    if (kind == "collab_join" || kind == "collab_leave" ||
        kind == "collab_presence" || kind == "collab_log" ||
        kind == "collab_replay") {
        return out;
    }
    // Wrapper ops carrying an inner op array touch the union of
    // their inners (proto_transaction, collab_submit, job/plan
    // creation, ...). An empty or malformed array is scene-wide:
    // what it would touch cannot be known from the record.
    if (op.contains("ops") && op["ops"].is_array() && !op["ops"].empty())
        return touch_set_of_ops(op["ops"]);
    if (op.contains("inner") && op["inner"].is_object())
        return touch_set_of_op(op["inner"]);
    for (const char* field : kIdentityFields) {
        if (!op.contains(field)) continue;
        const nlohmann::json& v = op[field];
        if (v.is_string() && !v.get<std::string>().empty()) {
            out.names.insert(v.get<std::string>());
        } else if (v.is_number()) {
            // An index-based target is positional: concurrent edits
            // renumber the scene, so it conflicts with everything.
            out.scene_wide = true;
            return out;
        }
    }
    if (out.names.empty()) out.scene_wide = true;
    return out;
}

/// Did this journal entry change the scene? Entries recorded since
/// this slice carry a "mutated" stamp from the apply_op wrapper.
/// Older entries have none: assume they mutated (conservative — a
/// read-only entry from an old session can cause a refused merge,
/// named in the refusal, never a silent overwrite).
bool entry_mutated(const nlohmann::json& entry) {
    if (entry.is_object() && entry.contains("mutated") &&
        entry["mutated"].is_boolean())
        return entry["mutated"].get<bool>();
    return true;
}

std::string entry_actor(const nlohmann::json& entry) {
    std::string actor = str_field(entry, "actor");
    if (actor.empty() && entry.is_object() && entry.contains("op"))
        actor = str_field(entry["op"], "actor");
    return actor;
}

/// Touch set of one journal entry. A collab_undo entry touches
/// exactly what the submission it reverted touched (looked up in
/// the registry); everything else derives from the op record.
TouchSet touch_set_of_entry(const Document& doc, const nlohmann::json& entry) {
    TouchSet out;
    if (!entry.is_object() || !entry.contains("op")) {
        out.scene_wide = true;
        return out;
    }
    const nlohmann::json& op = entry["op"];
    if (kind_of(op) == "collab_undo" && entry.contains("data") &&
        entry["data"].is_object() && entry["data"].contains("submission") &&
        entry["data"]["submission"].is_number_integer()) {
        const int id = entry["data"]["submission"].get<int>();
        for (const auto& sub : doc.scene.collab.submissions) {
            if (sub.is_object() && sub.contains("id") &&
                sub["id"].is_number_integer() && sub["id"].get<int>() == id &&
                sub.contains("touches") && sub["touches"].is_array()) {
                for (const auto& t : sub["touches"]) {
                    if (!t.is_string()) continue;
                    if (t.get<std::string>() == "*") out.scene_wide = true;
                    else out.names.insert(t.get<std::string>());
                }
                return out;
            }
        }
        out.scene_wide = true;
        return out;
    }
    return touch_set_of_op(op);
}

/// Hash of the first n journal entries: the head an actor pins
/// when basing work on it. FNV-1a via Family C's content hash —
/// kiln-local, like every other hash in the engine.
std::string journal_hash(const std::vector<nlohmann::json>& journal, size_t n) {
    nlohmann::json prefix = nlohmann::json::array();
    for (size_t i = 0; i < n && i < journal.size(); ++i)
        prefix.push_back(journal[i]);
    return prov_content_hash(prefix);
}

nlohmann::json head_json(const Document& doc) {
    return {{"length", static_cast<int>(doc.journal.size())},
            {"hash", journal_hash(doc.journal, doc.journal.size())},
            {"tick", doc.scene.protocol.tick}};
}

/// A working copy for prediction, mirrored from proto.cpp: scene
/// (with live protocol/collab state) plus journal.
Document clone_document(const Document& doc) {
    Document out;
    scene_from_json(scene_to_json(doc.scene), out.scene);
    out.journal = doc.journal;
    return out;
}

struct JournalSuppress {
    Document& doc;
    explicit JournalSuppress(Document& d) : doc(d) { ++doc.journal_suppress; }
    ~JournalSuppress() { --doc.journal_suppress; }
};

/// Replay journal entries into a fresh Document. Failed and
/// file-writing entries are seeded verbatim (not applied), so the
/// reconstructed journal has the same length and indices as the
/// original — submission bases and conflict scans reproduce
/// exactly. When skip_submission > 0, that submission's entry is
/// seeded but not applied: the per-actor undo reconstruction.
/// Submissions already undone (undone_ids) are seeded-not-applied
/// too, with their undo entries: their net effect is zero and
/// they may depend on the submission being removed, so replaying
/// them would fail on work already reverted. An undo entry whose
/// submission stands again after a redo is not in undone_ids and
/// replays normally. Returns false naming the entry that failed.
bool replay_entries(const std::vector<nlohmann::json>& journal,
                    int skip_submission, const std::set<int>& undone_ids,
                    Document& out, std::vector<std::string>& skipped,
                    std::string& err) {
    out.reset();
    for (size_t i = 0; i < journal.size(); ++i) {
        const nlohmann::json& entry = journal[i];
        if (!entry.is_object() || !entry.contains("op") ||
            !bool_field(entry, "ok")) {
            out.journal.push_back(entry);
            skipped.push_back("failed");
            continue;
        }
        const nlohmann::json& op = entry["op"];
        const std::string kind = kind_of(op);
        const bool is_skipped_submission =
            skip_submission > 0 &&
            (kind == "collab_submit" || kind == "collab_undo") &&
            entry.contains("data") && entry["data"].is_object() &&
            entry["data"].contains("submission") &&
            entry["data"]["submission"].is_number_integer() &&
            (entry["data"]["submission"].get<int>() == skip_submission ||
             undone_ids.count(entry["data"]["submission"].get<int>()) > 0);
        if (is_file_writing_op(kind) || is_skipped_submission) {
            out.journal.push_back(entry);
            skipped.push_back(kind);
            continue;
        }
        OpResult r = apply_op(out, op);
        if (!r.ok) {
            err = "replay failed at journal entry " + std::to_string(i) +
                  " (" + kind + "): " + r.message;
            return false;
        }
    }
    return true;
}

/// Is this journal entry's effect already reverted? A submission
/// that was undone, and the collab_undo entry that reverted it,
/// leave the scene as if the submission had not landed — neither
/// conflicts with a stale-based batch nor blocks an undo. (A redo
/// or a fresh submission re-applying the work is a new entry and
/// counts normally.)
bool entry_is_reverted(const Document& doc, const nlohmann::json& entry) {
    if (!entry.is_object() || !bool_field(entry, "ok") ||
        !entry.contains("op"))
        return false;
    const std::string kind = kind_of(entry["op"]);
    if (kind == "collab_undo") return true;
    if (kind != "collab_submit") return false;
    if (!entry.contains("data") || !entry["data"].is_object() ||
        !entry["data"].contains("submission") ||
        !entry["data"]["submission"].is_number_integer())
        return false;
    const int id = entry["data"]["submission"].get<int>();
    for (const auto& sub : doc.scene.collab.submissions)
        if (sub.is_object() && sub.contains("id") &&
            sub["id"].is_number_integer() && sub["id"].get<int>() == id)
            return bool_field(sub, "undone");
    return false;
}

const nlohmann::json* find_submission(const Scene& s, int id) {
    for (const auto& sub : s.collab.submissions)
        if (sub.is_object() && sub.contains("id") &&
            sub["id"].is_number_integer() && sub["id"].get<int>() == id)
            return &sub;
    return nullptr;
}

TouchSet submission_touches(const nlohmann::json& sub) {
    TouchSet out;
    if (sub.contains("touches") && sub["touches"].is_array()) {
        for (const auto& t : sub["touches"]) {
            if (!t.is_string()) continue;
            if (t.get<std::string>() == "*") out.scene_wide = true;
            else out.names.insert(t.get<std::string>());
        }
    }
    if (out.names.empty() && !out.scene_wide) out.scene_wide = true;
    return out;
}

}  // namespace

nlohmann::json collab_to_json(const CollabState& st) {
    return {{"actors", st.actors},
            {"submissions", st.submissions},
            {"next_submission", st.next_submission}};
}

void collab_from_json(const nlohmann::json& j, CollabState& st) {
    st = CollabState{};
    if (!j.is_object()) return;
    if (j.contains("actors") && j["actors"].is_object()) {
        for (auto it = j["actors"].begin(); it != j["actors"].end(); ++it) {
            const nlohmann::json& a = it.value();
            if (!a.is_object()) continue;
            const std::string status = str_field(a, "status");
            if (status != "present" && status != "left") continue;
            nlohmann::json clean = {{"status", status}};
            clean["joined_tick"] =
                a.contains("joined_tick") && a["joined_tick"].is_number_unsigned()
                    ? a["joined_tick"].get<uint64_t>()
                    : uint64_t{0};
            clean["joins"] = a.contains("joins") && a["joins"].is_number_integer()
                                 ? a["joins"].get<int>()
                                 : 1;
            st.actors[it.key()] = clean;
        }
    }
    if (j.contains("submissions") && j["submissions"].is_array()) {
        for (const auto& sub : j["submissions"]) {
            if (!sub.is_object() || !sub.contains("id") ||
                !sub["id"].is_number_integer() ||
                str_field(sub, "actor").empty())
                continue;
            nlohmann::json clean;
            clean["id"] = sub["id"].get<int>();
            clean["actor"] = str_field(sub, "actor");
            clean["base"] = sub.contains("base") && sub["base"].is_number_integer()
                                ? sub["base"].get<int>()
                                : 0;
            clean["touches"] = sub.contains("touches") && sub["touches"].is_array()
                                   ? sub["touches"]
                                   : nlohmann::json::array({"*"});
            clean["ops"] = sub.contains("ops") && sub["ops"].is_number_integer()
                               ? sub["ops"].get<int>()
                               : 0;
            clean["undone"] = sub.contains("undone") && sub["undone"].is_boolean()
                                  ? sub["undone"].get<bool>()
                                  : false;
            st.submissions.push_back(clean);
        }
    }
    if (j.contains("next_submission") &&
        j["next_submission"].is_number_integer() &&
        j["next_submission"].get<int>() >= 1)
        st.next_submission = j["next_submission"].get<int>();
    // The counter must stay ahead of every recorded id, whatever a
    // hand-edited save claims.
    for (const auto& sub : st.submissions)
        st.next_submission =
            std::max(st.next_submission, sub["id"].get<int>() + 1);
}

// ---------------------------------------------------------------------------
// Presence
// ---------------------------------------------------------------------------

CollabResult collab_join_op(Document& doc, const nlohmann::json& op) {
    CollabResult err;
    const std::string actor = require_actor(op, "collab_join", err);
    if (actor.empty()) return err;
    Scene& s = doc.scene;
    if (actor_present(s, actor)) {
        return ok_data(actor + " is already present",
                       {{"actor", actor},
                        {"already_present", true},
                        {"mutated", false},
                        {"head", head_json(doc)}});
    }
    nlohmann::json& rec = s.collab.actors[actor];
    const int joins =
        rec.is_object() && rec.contains("joins") && rec["joins"].is_number_integer()
            ? rec["joins"].get<int>() + 1
            : 1;
    rec = {{"status", "present"},
           {"joined_tick", s.protocol.tick},
           {"joins", joins}};
    return ok_data(actor + " joined the scene",
                   {{"actor", actor},
                    {"already_present", false},
                    {"joins", joins},
                    {"head", head_json(doc)}});
}

CollabResult collab_leave_op(Document& doc, const nlohmann::json& op) {
    CollabResult err;
    const std::string actor = require_actor(op, "collab_leave", err);
    if (actor.empty()) return err;
    Scene& s = doc.scene;
    if (!actor_present(s, actor))
        return fail("collab_leave: '" + actor +
                    "' is not present (join first with collab_join)");
    s.collab.actors[actor]["status"] = "left";
    return ok_data(actor + " left the scene",
                   {{"actor", actor}, {"head", head_json(doc)}});
}

CollabResult collab_presence_op(const Document& doc, const nlohmann::json& op) {
    (void)op;
    // Last action per actor, from the journal: the latest entry
    // attributed to them, whatever surface it came through.
    std::map<std::string, nlohmann::json> last_action;
    for (size_t i = 0; i < doc.journal.size(); ++i) {
        const nlohmann::json& entry = doc.journal[i];
        const std::string actor = entry_actor(entry);
        if (actor.empty()) continue;
        nlohmann::json rec = {{"journal_index", static_cast<int>(i)},
                              {"op", entry.contains("op") ? kind_of(entry["op"])
                                                          : std::string("")},
                              {"ok", bool_field(entry, "ok")}};
        if (entry.contains("data") && entry["data"].is_object() &&
            entry["data"].contains("submission"))
            rec["submission"] = entry["data"]["submission"];
        last_action[actor] = rec;
    }
    nlohmann::json actors = nlohmann::json::array();
    std::set<std::string> seen;
    const nlohmann::json& registered = doc.scene.collab.actors;
    if (registered.is_object()) {
        for (auto it = registered.begin(); it != registered.end(); ++it) {
            nlohmann::json rec = {{"actor", it.key()},
                                  {"status", str_field(it.value(), "status")},
                                  {"joined_tick",
                                   it.value().contains("joined_tick") &&
                                           it.value()["joined_tick"]
                                               .is_number_unsigned()
                                       ? it.value()["joined_tick"]
                                             .get<uint64_t>()
                                       : uint64_t{0}},
                                  {"joins", int_field(it.value(), "joins", 1)}};
            auto la = last_action.find(it.key());
            rec["last_action"] =
                la == last_action.end() ? nlohmann::json(nullptr) : la->second;
            actors.push_back(rec);
            seen.insert(it.key());
        }
    }
    // Actors seen in the journal but never joined: present in the
    // record, absent from the register. Named as such.
    for (const auto& kv : last_action) {
        if (seen.count(kv.first)) continue;
        actors.push_back({{"actor", kv.first},
                          {"status", "not_joined"},
                          {"last_action", kv.second}});
    }
    int present = 0;
    for (const auto& a : actors)
        if (str_field(a, "status") == "present") ++present;
    return ok_data(std::to_string(present) + " actor(s) present",
                   {{"actors", actors},
                    {"present", present},
                    {"head", head_json(doc)},
                    {"submissions",
                     static_cast<int>(doc.scene.collab.submissions.size())}});
}

// ---------------------------------------------------------------------------
// Submission against a journal head
// ---------------------------------------------------------------------------

CollabResult collab_submit_op(Document& doc, const nlohmann::json& op) {
    CollabResult err;
    const std::string actor = require_actor(op, "collab_submit", err);
    if (actor.empty()) return err;
    if (!actor_present(doc.scene, actor))
        return fail("collab_submit: '" + actor +
                    "' is not present (join first with collab_join)");
    if (!op.contains("ops") || !op["ops"].is_array() || op["ops"].empty())
        return fail("collab_submit: 'ops' must be a non-empty array of ops "
                    "(the batch authored against 'base')");
    if (!op.contains("base") || !op["base"].is_number_integer())
        return fail("collab_submit: 'base' must be the journal length the "
                    "batch was authored against (see collab_presence head)");
    const int64_t base = op["base"].get<int64_t>();
    const int64_t head = static_cast<int64_t>(doc.journal.size());
    if (base < 0 || base > head)
        return fail("collab_submit: base " + std::to_string(base) +
                    " is outside the journal (head is " +
                    std::to_string(head) + "); rebase on the current head "
                    "from collab_presence and resubmit");
    if (op.contains("base_hash")) {
        const std::string claimed = str_field(op, "base_hash");
        const std::string actual =
            journal_hash(doc.journal, static_cast<size_t>(base));
        if (claimed != actual)
            return fail("collab_submit: base_hash does not match this "
                        "journal at base " +
                        std::to_string(base) +
                        " — the batch was authored against a different "
                        "journal; rebase and resubmit");
    }
    const nlohmann::json& ops = op["ops"];
    for (size_t i = 0; i < ops.size(); ++i) {
        if (!ops[i].is_object() || kind_of(ops[i]).empty())
            return fail("collab_submit: ops[" + std::to_string(i) +
                        "] is not an op object");
        const std::string kind = kind_of(ops[i]);
        if (is_collab_op(kind))
            return fail("collab_submit: ops[" + std::to_string(i) + "] is " +
                        kind +
                        " — collab ops cannot nest inside a submission; "
                        "submit them as their own journal entries");
        const std::string inner_actor = str_field(ops[i], "actor");
        if (!inner_actor.empty() && inner_actor != actor)
            return fail("collab_submit: ops[" + std::to_string(i) +
                        "] is attributed to '" + inner_actor +
                        "' but submitted by '" + actor +
                        "' — an actor submits only their own work");
    }

    const TouchSet batch_touches = touch_set_of_ops(ops);

    // Conflict scan: every mutating entry that landed after the
    // batch's base. Disjoint touch sets merge; intersecting ones
    // refuse with each conflict named. "Merged" means mutating
    // work actually intervened — read-only entries since the base
    // are not a merge, they are just reads.
    nlohmann::json conflicts = nlohmann::json::array();
    bool intervening_mutation = false;
    for (int64_t i = base; i < head; ++i) {
        const nlohmann::json& entry = doc.journal[static_cast<size_t>(i)];
        if (!entry.is_object() || !bool_field(entry, "ok")) continue;
        if (!entry_mutated(entry)) continue;
        if (entry_is_reverted(doc, entry)) continue;
        TouchSet theirs = touch_set_of_entry(doc, entry);
        if (theirs.scene_wide || !theirs.names.empty())
            intervening_mutation = true;
        if (!batch_touches.intersects(theirs)) continue;
        nlohmann::json conflict = {
            {"journal_index", static_cast<int>(i)},
            {"actor", entry_actor(entry)},
            {"op", entry.contains("op") ? kind_of(entry["op"]) : std::string("")},
            {"objects", batch_touches.shared_names(theirs)}};
        if (entry.contains("data") && entry["data"].is_object() &&
            entry["data"].contains("submission"))
            conflict["submission"] = entry["data"]["submission"];
        conflicts.push_back(conflict);
    }
    if (!conflicts.empty()) {
        return fail_data(
            "collab_submit: " + std::to_string(conflicts.size()) +
                " conflict(s) with work that landed after base " +
                std::to_string(base) +
                " — nothing applied; rebase on head " + std::to_string(head) +
                " and resubmit",
            {{"merged", false},
             {"actor", actor},
             {"base", base},
             {"head", head},
             {"touches", batch_touches.to_json()},
             {"conflicts", conflicts}});
    }

    // Apply atomically, mirroring proto_transaction: validate the
    // whole batch on a clone first, then apply live journal-silent
    // with rollback, collapsing inner undo entries into the
    // caller's. The wrapper's journal entry is the record.
    {
        Document clone = clone_document(doc);
        for (size_t i = 0; i < ops.size(); ++i) {
            nlohmann::json inner = ops[i];
            inner["actor"] = actor;
            OpResult r = apply_op(clone, inner);
            if (!r.ok) {
                return fail_data(
                    "collab_submit: ops[" + std::to_string(i) + "] (" +
                        kind_of(ops[i]) + ") does not apply on the current "
                        "head: " +
                        r.message + " — nothing applied",
                    {{"merged", false},
                     {"actor", actor},
                     {"base", base},
                     {"head", head},
                     {"failed", {{"index", static_cast<int>(i)},
                                 {"kind", kind_of(ops[i])},
                                 {"message", r.message}}}});
            }
        }
    }
    const nlohmann::json snapshot = scene_to_json(doc.scene);
    const size_t journal_saved = doc.journal.size();
    const size_t undo_saved = doc.undo.size();
    int applied = 0;
    std::string apply_error;
    {
        JournalSuppress silence(doc);
        for (size_t i = 0; i < ops.size(); ++i) {
            nlohmann::json inner = ops[i];
            inner["actor"] = actor;
            OpResult r = apply_op(doc, inner);
            if (!r.ok) {
                apply_error = "ops[" + std::to_string(i) + "] (" +
                              kind_of(ops[i]) + "): " + r.message;
                break;
            }
            ++applied;
        }
    }
    if (!apply_error.empty()) {
        // Clone validation passed but live application failed: roll
        // the whole batch back and say so plainly.
        scene_from_json(snapshot, doc.scene);
        if (doc.journal.size() > journal_saved) doc.journal.resize(journal_saved);
        if (doc.undo.size() > undo_saved) doc.undo.resize(undo_saved);
        return fail("collab_submit: live application failed after clone "
                    "validation (" +
                    apply_error + ") — batch rolled back, nothing applied");
    }
    if (doc.undo.size() > undo_saved) doc.undo.resize(undo_saved);

    const int id = doc.scene.collab.next_submission++;
    doc.scene.collab.submissions.push_back(
        {{"id", id},
         {"actor", actor},
         {"base", base},
         {"touches", batch_touches.to_json()},
         {"ops", static_cast<int>(ops.size())},
         {"undone", false}});
    const bool merged = intervening_mutation;
    return ok_data(
        std::string(merged ? "merged " : "applied ") +
            std::to_string(applied) + " op(s) from " + actor +
            " as submission " + std::to_string(id),
        {{"merged", merged},
         {"submission", id},
         {"actor", actor},
         {"base", base},
         {"head_before", head},
         {"head_after", head + 1},
         {"applied", applied},
         {"touches", batch_touches.to_json()}});
}

// ---------------------------------------------------------------------------
// Per-actor undo
// ---------------------------------------------------------------------------

CollabResult collab_undo_op(Document& doc, const nlohmann::json& op) {
    CollabResult err;
    const std::string actor = require_actor(op, "collab_undo", err);
    if (actor.empty()) return err;
    if (!actor_present(doc.scene, actor))
        return fail("collab_undo: '" + actor +
                    "' is not present (join first with collab_join)");

    // Resolve the submission: explicit id, or the actor's latest
    // submission that has not been undone.
    int id = 0;
    if (op.contains("submission")) {
        if (!op["submission"].is_number_integer())
            return fail("collab_undo: 'submission' must be a submission id "
                        "from collab_submit or collab_log");
        id = op["submission"].get<int>();
    } else {
        for (const auto& sub : doc.scene.collab.submissions)
            if (str_field(sub, "actor") == actor &&
                !bool_field(sub, "undone"))
                id = sub["id"].get<int>();
        if (id == 0)
            return fail("collab_undo: '" + actor +
                        "' has no submission to undo");
    }
    const nlohmann::json* sub = find_submission(doc.scene, id);
    if (!sub)
        return fail("collab_undo: no submission " + std::to_string(id) +
                    " in this scene's record");
    if (str_field(*sub, "actor") != actor)
        return fail("collab_undo: submission " + std::to_string(id) +
                    " belongs to '" + str_field(*sub, "actor") +
                    "' — an actor undoes only their own work");
    if (bool_field(*sub, "undone"))
        return fail("collab_undo: submission " + std::to_string(id) +
                    " was already undone");
    const TouchSet touches = submission_touches(*sub);
    const int reverted_ops = int_field(*sub, "ops", 0);

    // Locate the submission in the journal. Without its entry the
    // scene cannot be reconstructed without it (a scene-only save
    // carries the registry but not the history).
    int64_t at = -1;
    for (size_t i = 0; i < doc.journal.size(); ++i) {
        const nlohmann::json& entry = doc.journal[i];
        if (entry.is_object() && bool_field(entry, "ok") &&
            entry.contains("op") && kind_of(entry["op"]) == "collab_submit" &&
            entry.contains("data") && entry["data"].is_object() &&
            entry["data"].contains("submission") &&
            entry["data"]["submission"].is_number_integer() &&
            entry["data"]["submission"].get<int>() == id)
            at = static_cast<int64_t>(i);
    }
    if (at < 0)
        return fail("collab_undo: submission " + std::to_string(id) +
                    " is in the registry but its journal entry is not in "
                    "this session's journal, so the scene cannot be "
                    "reconstructed without it");

    // Dependency scan: anything mutating since that touched the
    // same objects depends on this submission's result. Refuse
    // naming it — undoing would clobber that work.
    for (size_t i = static_cast<size_t>(at) + 1; i < doc.journal.size(); ++i) {
        const nlohmann::json& entry = doc.journal[i];
        if (!entry.is_object() || !bool_field(entry, "ok")) continue;
        if (!entry_mutated(entry)) continue;
        if (entry_is_reverted(doc, entry)) continue;
        TouchSet theirs = touch_set_of_entry(doc, entry);
        if (!touches.intersects(theirs)) continue;
        return fail_data(
            "collab_undo: submission " + std::to_string(id) +
                " cannot be undone — journal entry " + std::to_string(i) +
                " (" +
                (entry.contains("op") ? kind_of(entry["op"]) : std::string("")) +
                " by '" + entry_actor(entry) +
                "') touched the same objects since; undo that work first "
                "or leave this submission in place",
            {{"submission", id},
             {"actor", actor},
             {"blocked_by", {{"journal_index", static_cast<int>(i)},
                             {"actor", entry_actor(entry)},
                             {"op", entry.contains("op")
                                        ? kind_of(entry["op"])
                                        : std::string("")},
                             {"objects", touches.shared_names(theirs)}}}});
    }

    // Reconstruct: replay the journal with this submission skipped
    // (already-undone submissions skipped with it — see
    // replay_entries).
    std::set<int> undone_ids;
    for (const auto& s : doc.scene.collab.submissions)
        if (s.is_object() && s.contains("id") &&
            s["id"].is_number_integer() && bool_field(s, "undone"))
            undone_ids.insert(s["id"].get<int>());
    Document rebuilt;
    std::vector<std::string> skipped;
    std::string replay_err;
    if (!replay_entries(doc.journal, id, undone_ids, rebuilt, skipped,
                        replay_err))
        return fail("collab_undo: reconstruction without submission " +
                    std::to_string(id) + " failed (" + replay_err +
                    ") — scene untouched");

    // Swap the scene. The submission registry and id counter are
    // history, not geometry: the replay skipped the submission, so
    // its registry lacks the record — restore both from the live
    // state, then mark the submission undone. The logical tick
    // never goes backwards, so leases and locks keyed on it keep
    // their meaning.
    const uint64_t live_tick = doc.scene.protocol.tick;
    nlohmann::json registry = doc.scene.collab.submissions;
    const int next_id = doc.scene.collab.next_submission;
    doc.scene = std::move(rebuilt.scene);
    doc.scene.collab.submissions = registry;
    doc.scene.collab.next_submission = next_id;
    if (doc.scene.protocol.tick < live_tick)
        doc.scene.protocol.tick = live_tick;
    for (auto& rec : doc.scene.collab.submissions)
        if (rec.is_object() && rec.contains("id") &&
            rec["id"].is_number_integer() && rec["id"].get<int>() == id)
            rec["undone"] = true;

    return ok_data("undid submission " + std::to_string(id) + " by " + actor +
                       " (" + std::to_string(reverted_ops) + " op(s) reverted)",
                   {{"submission", id},
                    {"actor", actor},
                    {"reverted_ops", reverted_ops},
                    {"head_after",
                     static_cast<int>(doc.journal.size()) + 1}});
}

// ---------------------------------------------------------------------------
// The shared journal, read back
// ---------------------------------------------------------------------------

CollabResult collab_log_op(const Document& doc, const nlohmann::json& op) {
    int64_t since = 0;
    int64_t limit = 500;
    if (op.contains("since")) {
        if (!op["since"].is_number_integer() || op["since"].get<int64_t>() < 0)
            return fail("collab_log: 'since' must be a journal index >= 0");
        since = op["since"].get<int64_t>();
    }
    if (op.contains("limit")) {
        if (!op["limit"].is_number_integer() || op["limit"].get<int64_t>() < 1)
            return fail("collab_log: 'limit' must be >= 1");
        limit = op["limit"].get<int64_t>();
    }
    nlohmann::json entries = nlohmann::json::array();
    for (size_t i = static_cast<size_t>(since);
         i < doc.journal.size() &&
         static_cast<int64_t>(entries.size()) < limit;
         ++i) {
        const nlohmann::json& entry = doc.journal[i];
        nlohmann::json rec = {{"index", static_cast<int>(i)},
                              {"actor", entry_actor(entry)},
                              {"op", entry.contains("op")
                                         ? kind_of(entry["op"])
                                         : std::string("")},
                              {"ok", bool_field(entry, "ok")},
                              {"mutated", entry_mutated(entry)},
                              {"touches",
                               touch_set_of_entry(doc, entry).to_json()}};
        if (entry.contains("data") && entry["data"].is_object()) {
            if (entry["data"].contains("submission"))
                rec["submission"] = entry["data"]["submission"];
            if (entry["data"].contains("conflicts"))
                rec["conflicts"] = entry["data"]["conflicts"];
            if (entry["data"].contains("merged"))
                rec["merged"] = entry["data"]["merged"];
        }
        entries.push_back(rec);
    }
    return ok_data(std::to_string(entries.size()) + " journal entr(ies)",
                   {{"entries", entries},
                    {"total", static_cast<int>(doc.journal.size())},
                    {"head", head_json(doc)}});
}

CollabResult collab_replay_op(const Document& doc, const nlohmann::json& op) {
    (void)op;
    Document rebuilt;
    std::vector<std::string> skipped;
    std::string err;
    const std::string live_json = scene_to_json(doc.scene).dump();
    const std::string live_hash = prov_content_hash(scene_to_json(doc.scene));
    if (!replay_entries(doc.journal, 0, {}, rebuilt, skipped, err)) {
        return ok_data("journal replay failed: " + err,
                       {{"equal", false},
                        {"error", err},
                        {"entries", static_cast<int>(doc.journal.size())},
                        {"skipped", skipped},
                        {"live_hash", live_hash}});
    }
    const nlohmann::json rebuilt_json = scene_to_json(rebuilt.scene);
    const std::string rebuilt_dump = rebuilt_json.dump();
    const bool equal = rebuilt_dump == live_json;
    nlohmann::json data = {{"equal", equal},
                           {"entries", static_cast<int>(doc.journal.size())},
                           {"skipped", skipped},
                           {"live_hash", live_hash},
                           {"replay_hash", prov_content_hash(rebuilt_json)}};
    if (!equal) {
        // Name the first top-level scene key that differs, so the
        // divergence is a finding, not a shrug. A scene loaded from
        // a file and then edited diverges exactly here: the journal
        // holds the edits, not the load.
        const nlohmann::json live = scene_to_json(doc.scene);
        std::string first;
        for (auto it = live.begin(); it != live.end(); ++it) {
            if (!rebuilt_json.contains(it.key()) ||
                rebuilt_json[it.key()] != it.value()) {
                first = it.key();
                break;
            }
        }
        if (first.empty()) {
            for (auto it = rebuilt_json.begin(); it != rebuilt_json.end(); ++it)
                if (!live.contains(it.key())) {
                    first = it.key();
                    break;
                }
        }
        data["first_difference"] = first;
    }
    return ok_data(equal ? "journal replay reconstructs the live scene "
                           "byte-for-byte"
                         : "journal replay diverges from the live scene",
                   data);
}

}  // namespace kiln
