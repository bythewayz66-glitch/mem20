#pragma once

#include "../scene/scene.hpp"

#include <nlohmann/json.hpp>
#include <string>
#include <vector>

namespace kiln {

struct OpResult {
    bool ok = true;
    std::string message;
    nlohmann::json data = nlohmann::json::object();
};

struct Document {
    Scene scene;
    std::vector<nlohmann::json> undo;
    std::vector<nlohmann::json> redo;
    /// Zero means unlimited: the P16 agent floor requires undo to be
    /// total, all the way back to the start of the session.
    int max_undo = 0;

    /// Every op that was applied, in order, with its verdict. This is the
    /// provenance record: a client cannot otherwise see which ops a language
    /// model produced on its own, because those never pass through the RPC
    /// layer as separate calls.
    std::vector<nlohmann::json> journal;
    /// Zero means unlimited, for the same P16 reason as max_undo: a
    /// handed-off session must not silently lose its early record.
    int max_journal = 0;

    /// Monotonic count of push_undo calls. The apply_op wrapper
    /// counts the logical tick from it: a mutating op pushes exactly
    /// once, a read-only op never pushes, and a failed op's entry is
    /// popped — so tick advances once per successfully applied
    /// mutating op. Never decremented; restored with a saved session.
    uint64_t undo_seq = 0;

    /// While non-zero, apply_op does not append journal entries.
    /// Protocol wrappers (transaction, idempotency, partial failure,
    /// checkpoint/job steps, dep_resolve, plan apply) apply their
    /// inner ops through apply_op, and the wrapper's own journal
    /// entry is the record of the whole batch: journaling the inners
    /// as well makes a replay apply them twice (once inside the
    /// wrapper, once as standalone entries), so proto_status's replay
    /// check fails after any batch. The branch log is unaffected —
    /// protocol_note_applied still notes every leaf op, which is what
    /// a merge replays.
    int journal_suppress = 0;

    void push_undo();
    bool undo_once();
    bool redo_once();
    void reset();
    /// Append one journal entry. The entry stamps the op's actor
    /// (when it carries one) and whether it mutated the scene, so
    /// the collaborative layer can attribute work and tell read-only
    /// entries from edits without re-deriving either.
    void record(const nlohmann::json& op, const OpResult& r, bool mutated);

    /// The whole session as one JSON document: the scene plus a
    /// `_session` record holding undo, redo, journal and undo_seq.
    /// This is the P16 handoff form — another agent opening it in a
    /// fresh engine loses no session state.
    nlohmann::json session_to_json() const;
    /// Restore a session document produced by session_to_json.
    /// Validates everything before touching this Document; on failure
    /// returns false with `err` named and the live session untouched.
    bool restore_session_json(const nlohmann::json& j, std::string& err);
};

/// Save/load the whole session (scene + undo/redo/journal/tick).
/// load_document also accepts a plain scene JSON with no `_session`
/// record: that loads undoably into the live session, as `open`
/// always has.
bool save_document(const Document& doc, const std::string& path, std::string& err);
bool load_document(Document& doc, const std::string& path, std::string& err,
                   bool* session_restored = nullptr);

OpResult apply_op_impl(Document& doc, const nlohmann::json& op);
OpResult apply_op(Document& doc, const nlohmann::json& op);
OpResult apply_ops(Document& doc, const nlohmann::json& ops);

int ensure_default_camera(Scene& s);
// No ensure_default_sun: a light exists only if an agent or an import
// put it there (v1.5 Pillar 4). The old helper injected a default Sun
// into any lightless scene; it had no callers and was removed rather
// than left as a trap for the next exporter.

}  // namespace kiln
