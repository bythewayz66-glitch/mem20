#pragma once

// Family K — the MSPaint floor (P13 slice 11, v3.0).
//
// The proposal calls each of these a measured interaction guarantee:
// one surface with zero modes, errors in plain sentences with one fix
// offered, one prompt box with one visible result, natural-language
// selection, simple by default with full depth one step away, a
// plain-language assumption check before building, undo that says
// what it undid in words, error markers on the canvas itself, "show
// me what changed" in plain language, and confidence in words, not
// decimals.
//
// What this is, and what it is NOT — stated the same way Families
// A–J state their limits:
//
// - Kilnz is AI-first and has no human frontend (Jesse, Dec 7,
//   2026; vision gate V2). There is no human canvas in this engine,
//   no pixels, no GUI code, and no new human-UI dependency. Family
//   K is therefore implemented as guarantees on the one command
//   surface an agent actually uses: the JSON-RPC / DSL / intent
//   surface that all funnels into apply_op. "Single canvas" means
//   that surface; "zero modes" means no build op branches on the
//   editor mode. The P16 human acceptance floor is a separate open
//   decision (it conflicts with the AI-only decision); Family K
//   does not settle it, and this module does not build a human UI
//   under the cover of a UX family.
// - A "canvas marker" is a data record anchored to a node in the
//   scene (node name + 3D anchor + severity + plain message),
//   stored in Scene::ux and serialized in scene JSON. Nothing in
//   this engine draws it. A consumer that renders the scene —
//   Blender, Godot, a future Kilnz renderer — reads the markers
//   and draws them; the engine only guarantees the markers are
//   real, anchored to live nodes, and removable.
// - Plain-language errors are rewrites of real dispatcher errors
//   through a documented pattern table built from the error strings
//   the engine actually produces. An error with no known pattern is
//   reported verbatim with the one fix that always applies
//   (name the op you ran and what you were trying to do), never
//   paraphrased into a prettier lie.
// - "One prompt box, one visible result" builds through the Family
//   A intent compiler and applies the plan atomically: the plan is
//   validated on a scratch copy of the scene first, and a failure
//   partway through restores the scene instead of leaving half an
//   asset. A brief with no buildable object is refused with the
//   compiler's own plain question, never guessed.
// - Natural-language selection scores live scene measurements
//   (mesh name, measured roundness from bounds and triangle count,
//   material colour dominance, measured size, measured position)
//   against the words in the phrase. A tie at the top score is
//   refused with both candidates named, never resolved by a coin
//   flip; a phrase that matches nothing fails naming what the
//   scene actually holds.
// - Confidence in words is a rendering of verify_confidence's
//   measured numbers through fixed bands. The numbers stay in the
//   returned data for audit, but the message itself carries no
//   decimals: the words are the interface, the numbers are the
//   receipt.
// - Undo narration diffs the live scene against the last undo
//   snapshot (a full scene JSON) and then performs the undo. The
//   diff is the same differ ux_plain_diff uses, so the narration
//   and the diff can never disagree about what changed.
//
// Read-only split: a ux op is read-only unless it stores state in
// Scene::ux, writes meshes to the live scene, or performs an undo.
// Read-only: ux_single_canvas, ux_plain_errors, ux_nl_select
// (selection only, like the `select` op), ux_progressive,
// ux_assumption_prompt, ux_plain_diff, ux_plain_confidence.
// ux_explain_undo performs the undo but must NOT push an undo entry
// first (like the `undo` op itself, it is listed read-only in the
// dispatcher's mutates computation so the stack it reads is the
// real one). ux_canvas_markers mutates on add/clear/from_gate and
// is read-only on list. ux_prompt_to_asset always mutates.

#include <nlohmann/json.hpp>
#include <string>
#include <vector>

namespace kiln {

struct Scene;
struct Document;

/// MSPaint-floor state, stored on the Scene like IntentState,
/// ProvenanceState, ProtocolState, GenState and MemState:
/// serialized in scene JSON so save/load, undo and the journal
/// round-trip it. Everything is JSON, so there is exactly one
/// codec.
struct UxState {
    /// Canvas markers: [{"id", "target", "anchor": [x, y, z],
    /// "severity", "message", "code", "tick"}]. "target" is a live
    /// node name; "anchor" is the node's translation, or the mesh
    /// centroid when the target is a mesh node. "code" is empty
    /// for hand-added markers and the gate finding code for
    /// markers made by from_gate.
    nlohmann::json markers = nlohmann::json::array();
    /// Monotonic sequence for marker ids. Bumped by every storing
    /// op, never reset.
    int seq = 0;
};

nlohmann::json ux_state_to_json(const UxState& u);
void ux_state_from_json(const nlohmann::json& j, UxState& u);

/// Result of one ux op: ok/message plus structured data. ops.cpp
/// converts this into an OpResult; the ux module never touches the
/// dispatcher, so it cannot create an op-surface drift on its own.
struct UxResult {
    bool ok = true;
    std::string message;
    nlohmann::json data = nlohmann::json::object();
};

// K01 — everything on one surface, zero modes: report the single
// command surface, its entry points, and the current editor mode
// with what it actually affects. Read-only.
UxResult ux_single_canvas_op(const Scene& scene, const nlohmann::json& op);
// K02 — every error in a plain sentence with one fix offered:
// rewrite a raw error string, try an op on a scratch copy of the
// scene and plain-language the outcome, or list the pattern
// table. The op to try travels under "try_op" (not "op", which is
// the dispatch key). Read-only (try runs on a copy, never the live
// scene).
UxResult ux_plain_errors_op(Document& doc, const nlohmann::json& op);
// K03 — one prompt box, one visible result: compile a brief and
// apply its plan atomically, returning the single built asset.
// Mutating.
UxResult ux_prompt_to_asset_op(Document& doc, const nlohmann::json& op);
// K04 — natural-language selection: "pick the round thing".
// Scores live measurements against the words; sets the scene
// selection like the `select` op. Read-only (selection only).
UxResult ux_nl_select_op(Scene& scene, const nlohmann::json& op);
// K05 — simple by default, full depth one step away: a one-sentence
// summary per asset, or the full measured breakdown of one asset.
// Read-only.
UxResult ux_progressive_op(const Scene& scene, const nlohmann::json& op);
// K06 — plain-language assumption check before building: the
// intent compiler's assumptions reworded as questions with their
// defaults. Read-only. (Scene& because intent_assumptions_op takes
// Scene&; the op itself stores nothing.)
UxResult ux_assumption_prompt_op(Scene& scene, const nlohmann::json& op);
// K07 — undo that says what it undid, in words: diff against the
// last undo snapshot, perform the undo, narrate it. Performs the
// undo; listed read-only in the dispatcher so no undo entry is
// pushed first.
UxResult ux_explain_undo_op(Document& doc, const nlohmann::json& op);
// K08 — visual error markers on the canvas itself: markers as data
// records anchored to live nodes; add, list, clear, or build them
// from a gate_validate run. Mutating except on list.
UxResult ux_canvas_markers_op(Scene& scene, const nlohmann::json& op);
// K09 — "show me what changed" in plain language: diff the live
// scene against the last undo snapshot, or two given scene JSON
// snapshots. Read-only.
UxResult ux_plain_diff_op(Document& doc, const nlohmann::json& op);
// K10 — confidence shown in words, not decimals: the measured
// verify_confidence numbers rendered through fixed word bands.
// The message carries no decimals; the numbers stay in the data
// for audit. Read-only. (Scene& because verify_confidence_op
// takes Scene&; the op itself stores nothing.)
UxResult ux_plain_confidence_op(Scene& scene, const nlohmann::json& op);

}  // namespace kiln
