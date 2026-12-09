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
    int max_undo = 80;

    /// Every op that was applied, in order, with its verdict. This is the
    /// provenance record: a client cannot otherwise see which ops a language
    /// model produced on its own, because those never pass through the RPC
    /// layer as separate calls.
    std::vector<nlohmann::json> journal;
    int max_journal = 4096;

    /// Monotonic count of push_undo calls. The apply_op wrapper
    /// counts the logical tick from it: a mutating op pushes exactly
    /// once, a read-only op never pushes, and a failed op's entry is
    /// popped — so tick advances once per successfully applied
    /// mutating op even when the undo stack is at its cap (where its
    /// size does not grow). Never decremented, never reset.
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
    void record(const nlohmann::json& op, const OpResult& r);
};

OpResult apply_op_impl(Document& doc, const nlohmann::json& op);
OpResult apply_op(Document& doc, const nlohmann::json& op);
OpResult apply_ops(Document& doc, const nlohmann::json& ops);

int ensure_default_camera(Scene& s);
// No ensure_default_sun: a light exists only if an agent or an import
// put it there (v1.5 Pillar 4). The old helper injected a default Sun
// into any lightless scene; it had no callers and was removed rather
// than left as a trap for the next exporter.

}  // namespace kiln
