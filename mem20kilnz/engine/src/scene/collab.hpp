#pragma once

// Beyond v3.0 (v4.0 slice 10) — Collaborative agent modelling via
// shared journal. ROADMAP-4.0.md, from VISION.md §4: "two agents
// building one scene through the same journal, with conflicts as
// first-class data."
//
// What already existed before this slice, and is NOT rebuilt here:
// Family D agent protocol (named actors, sessions, locks, leases,
// receipts, forks with merge-by-replay, checkpoints, transactions),
// Family C provenance (journal replay, lineage), Family J mem20
// substrate (crew fanout, request queue), and the P16 whole-session
// save/open (scene + undo/redo/journal/tick in one document). The
// journal itself already records every applied op in order.
//
// The genuine gap was modelling TOGETHER in one scene: an actor
// could apply ops directly (serialized by the single engine, with
// no notion of what state their work was based on) or fork a whole
// branch and merge it back by name replay (which can mis-resolve
// and detects no conflicts). Nothing let two actors edit one scene
// concurrently against a shared journal head, nothing detected
// that two actors had touched the same object, there was no
// presence, and undo was global — one actor undoing clobbered
// every actor's later work.
//
// This module builds that layer on the journal:
// - Presence: collab_join / collab_leave register actors on the
//   scene; collab_presence reports who is present and each actor's
//   last journaled action, plus the journal head (length + hash)
//   an actor bases new work on.
// - Submission against a head: collab_submit takes an actor, the
//   journal length their batch was based on (base), and an op
//   batch. base == head is a fast-forward. base < head is a merge:
//   the engine computes the touch set of every mutating journal
//   entry since base and of the batch; disjoint touch sets merge
//   (the batch applies on top, in journal order — the one
//   deterministic merge order), intersecting touch sets refuse
//   with every conflict named (object, intervening entry, actor,
//   op). A refused submission is journaled with its conflict
//   record in the entry data, so conflicts are first-class data
//   readable back through collab_log, not just an error string.
// - Per-actor undo: collab_undo reverts one actor's submission by
//   replaying the journal with that submission skipped. It refuses
//   — naming the dependent entry — when anything since touched the
//   same objects, so one actor's undo never clobbers another's
//   work. The journal stays append-only; the undo is itself a
//   journaled op, and a full replay reproduces it exactly.
// - Reconstruction: collab_replay replays the journal into a fresh
//   Document and compares the full scene JSON byte-for-byte with
//   the live scene. The shared journal alone is the scene's
//   history, and this op proves it or names the first difference.
//
// Transport, stated exactly: there is no network, no server and no
// second process here, the same limit Family D states. Actors
// share one engine through the same RPC channel; "concurrent"
// means batches authored against the same journal head and
// submitted in some order — the engine serializes submissions in
// arrival order, which is the journal order, and detects conflicts
// against everything that landed after each batch's base. A real
// multi-process transport would move these same submissions over a
// wire; the merge/conflict/undo semantics here are the part that
// had to exist first, and no sync beyond this engine is claimed.
//
// Touch sets are name-based and conservative: an op's touched
// objects are the string values of its identity fields (target,
// name, mesh, object, node, parent, child), recursing into wrapper
// op arrays. An op with no identity field, an index-based target,
// or a scene-wide kind (new/undo/redo) touches the whole scene and
// conflicts with everything. Read-only journal entries touch
// nothing (the journal now stamps each entry with its actor and
// whether it mutated). The cost of conservatism is a refused merge
// that a smarter analysis would allow; the refusal names the
// object, so the actor can rebase and resubmit. The cost of the
// opposite error — a silent overwrite — is the one this layer
// exists to prevent.
//
// Read-only split: collab_presence, collab_log and collab_replay
// read. collab_join, collab_leave, collab_submit and collab_undo
// store state or change the scene and mutate; a refused submission
// or undo writes nothing (its conflict record lives in the journal
// entry, which is append-only history, not scene state). The three
// read ops are the one exception to "every op is journaled": they
// read the journal itself, so journaling them would move the head
// under every actor who checks it and grow the log by being read.

#include <nlohmann/json.hpp>
#include <string>

namespace kiln {

struct Scene;
struct Document;

/// Collaborative-modelling state, stored on the Scene like
/// ProtocolState: serialized in scene JSON so save/load, undo and
/// the journal round-trip it. Everything here is a pure function
/// of the journaled collab ops, so a journal replay reproduces it
/// exactly — collab_replay's byte comparison covers this state.
/// - actors: {name: {"status": "present"|"left",
///   "joined_tick": n, "joins": n}}
/// - submissions: [{"id", "actor", "base", "touches": [names] or
///   ["*"], "ops": count, "undone": bool}] in submission order.
///   Only replay-stable fields are stored: journal indices and
///   head lengths differ under replay (file-writing and failed
///   entries are skipped), so they are reported in op results and
///   journal entry data, never stored here.
/// - next_submission: id counter, starts at 1.
struct CollabState {
    nlohmann::json actors = nlohmann::json::object();
    nlohmann::json submissions = nlohmann::json::array();
    int next_submission = 1;
};

nlohmann::json collab_to_json(const CollabState& st);
void collab_from_json(const nlohmann::json& j, CollabState& st);

/// Result of one collab op: ok/message plus structured data.
/// ops.cpp converts it to OpResult, like SeqResult/P15Result.
struct CollabResult {
    bool ok = true;
    std::string message;
    nlohmann::json data = nlohmann::json::object();
};

CollabResult collab_join_op(Document& doc, const nlohmann::json& op);
CollabResult collab_leave_op(Document& doc, const nlohmann::json& op);
CollabResult collab_presence_op(const Document& doc, const nlohmann::json& op);
CollabResult collab_submit_op(Document& doc, const nlohmann::json& op);
CollabResult collab_undo_op(Document& doc, const nlohmann::json& op);
CollabResult collab_log_op(const Document& doc, const nlohmann::json& op);
CollabResult collab_replay_op(const Document& doc, const nlohmann::json& op);

}  // namespace kiln
