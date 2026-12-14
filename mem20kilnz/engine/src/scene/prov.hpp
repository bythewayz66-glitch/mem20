#pragma once

// Family C — Provenance and determinism (P13 slice 3, v3.0).
//
// Assets that can rebuild themselves, byte for byte. Every op here
// measures or records something about where an asset came from and
// whether it can be rebuilt — a seed, a recipe, a stamp, a lineage
// chain — and reports the measurement with its verdict, instead of
// asking the agent to believe a claim.
//
// What this is NOT, stated the same way Families A and B state their
// limits:
//
// - There is no vision model, no learned model and no neural
//   anything in this module. Lineage is derived by replaying the
//   recorded op journal and diffing geometry; the recipe is the
//   journal itself; minimisation is greedy replay-and-compare.
// - Content addressing here is FNV-1a over the canonical JSON dump
//   (nlohmann objects sort their keys, so the dump is canonical).
//   It is a kiln-local content hash, NOT the braid's BLAKE3 `br`
//   CID: the engine has no BLAKE3 and no Ed25519, so it cannot mint
//   a braid node. `prov_braid_commit` builds the commit record the
//   braid bridge accepts (`braid_payload`, exactly what
//   `braid_bridge.commit_fact("kilnz-lineage", ...)` takes) and
//   keeps the hash chain in the scene; the signed submission is the
//   Python layer's job (`mem20kilnz.braid.submit_lineage_commit`),
//   which reports honestly when the braid extension is not built.
//   Nothing here claims a braid CID it did not get back.
// - `prov_cross_machine` verifies the *conditions* for
//   cross-machine determinism (fixed seed, no absolute paths, no
//   timestamps, replay-identical) — it does not run on another
//   machine, and it says so in its data.
// - Vertex lineage (C09) is exact for order-preserving ops and
//   index-based best effort after a remeshing op reindexes the
//   vertices; the op result states the method and names any mesh
//   whose lineage went through a remap. The per-mesh edit chain
//   (C14) is the exact record — which journal ops touched the mesh
//   — and the two ops complement each other by design.
// - Origin (C20) is derived from the journal: created by an intent
//   plan step or a direct agent op is `generated`; created by an
//   import op is `imported`; created by an op whose actor is
//   `human` is `authored`. An explicit override is recorded with
//   actor and reason and wins over the derivation.
//
// Read-only split: every prov op is read-only except the seven that
// store state — `prov_seed` (sets the seed), `prov_recipe` (sets the
// embed flag), `prov_stamp` with `store`, `prov_change_journal`
// with `annotate`, `prov_tamper_detect` with `store`, `prov_braid_commit`
// (appends to the commit chain) and `prov_honest_origin` with an
// override. Those seven push undo like any other mutating op; the
// rest push nothing.

#include <nlohmann/json.hpp>
#include <string>
#include <vector>

namespace kiln {

struct Scene;
struct Mesh;
struct Document;

/// Provenance state, stored on the Scene like IntentState: serialized
/// in scene JSON so save/load, undo and the journal round-trip it.
/// An entry that fails validation on load is dropped, never silently
/// repaired.
struct ProvenanceState {
    bool has_seed = false;
    uint64_t seed = 0;
    /// C02: embed the op journal in GLB extras on export.
    bool embed_recipe = false;
    bool has_stamp = false;
    nlohmann::json stamp = nlohmann::json::object();
    /// C11: explicit annotations against journal indices:
    /// [{"journal_index", n, "actor", s, "reason", s, "target", s}].
    nlohmann::json annotations = nlohmann::json::array();
    bool has_manifest = false;
    /// C13 baseline manifest: {"version", "meshes", "recipe_hash",
    /// "spec_hash"} as built by provenance_manifest().
    nlohmann::json manifest = nlohmann::json::object();
    /// C17 commit chain: [{"feature", "content", "content_hash",
    /// "parent", "message", "spec_hash"}]. The chain head is the last
    /// element; a commit's parent is the previous commit's
    /// content_hash, or "" for the first commit.
    nlohmann::json commits = nlohmann::json::array();
    /// C20 explicit origin overrides: mesh name ->
    /// {"origin", "actor", "reason"}.
    nlohmann::json origin_overrides = nlohmann::json::object();
    /// v4.5 slice 8 beauty records: structured critique / wear /
    /// finish / present / compare records appended by the beauty ops,
    /// in iteration order. The critique history ships with the asset.
    nlohmann::json beauty_records = nlohmann::json::array();
    /// v5 slice 1 lens viewport: live camera state (target, azimuth,
    /// elevation, distance, fov, active lens, saved views) and the
    /// lens measurement records. Serialized with the scene so the
    /// agent's eyes persist across sculpt ops and save/load; every
    /// lens record carries its camera parameters, so any view is
    /// reproducible from the record.
    nlohmann::json viewport = nlohmann::json::object();
    nlohmann::json lens_records = nlohmann::json::array();
    /// v5 slice 9 lineage/collaboration state: named snapshots and
    /// branches (scene JSON with provenance/protocol stripped),
    /// pending + completed three-way merges, recorded audits.
    /// {"snapshots": {name: {...}}, "merges": [...],
    ///  "pending_merge": {...}|null, "audits": [...],
    ///  "current_branch": s}
    nlohmann::json lineage = nlohmann::json::object();
};

nlohmann::json provenance_to_json(const ProvenanceState& st);
void provenance_from_json(const nlohmann::json& j, ProvenanceState& st);

/// FNV-1a over the canonical JSON dump, as "fnv1a:<16 hex digits>".
/// nlohmann objects sort their keys, so dump() is canonical for the
/// same logical value. Used for spec hashes, recipe hashes, op-set
/// hashes and commit CIDs alike.
std::string prov_content_hash(const nlohmann::json& value);

/// FNV-1a over the quantised position bits and the face indices: the
/// same scheme as the verify module's geometry hash, re-implemented
/// here so this module does not reach into another module's locals.
uint64_t prov_geometry_hash(const Mesh& m);

/// Manifest of the live scene: per-mesh name, geometry hash, faces
/// and volume, plus the recipe hash of the journal and the spec hash
/// of the stored intent spec (empty when there is none). The same
/// shape is embedded in GLB extras next to the recipe, stored by
/// prov_tamper_detect, and compared by prov_rebuild_verify.
nlohmann::json provenance_manifest(const Scene& scene,
                                   const std::vector<nlohmann::json>& journal);

/// What the GLB exporter embeds under asset.extras.kiln: seed (when
/// set), stamp (when stored), recipe (when embed_recipe is on, from
/// the journal passed in — nullptr means "no journal available") and
/// the commit chain (when non-empty), plus the manifest of the scene
/// as exported. Null when there is nothing to embed, so the
/// no-provenance export path stays byte-identical.
nlohmann::json provenance_export_json(const Scene& scene,
                                      const std::vector<nlohmann::json>* journal);

/// Result of one prov op: ok/message plus structured data. ops.cpp
/// converts this into an OpResult; the prov module never touches the
/// dispatcher, so it cannot create an op-surface drift on its own.
struct ProvResult {
    bool ok = true;
    std::string message;
    nlohmann::json data = nlohmann::json::object();
};

// C01 — set or report the generation seed (mutating when a seed is given).
ProvResult prov_seed_op(Scene& scene, const nlohmann::json& op);
// C02 — return the recipe (the op journal) and set the embed flag
// (mutating when "embed" is given).
ProvResult prov_recipe_op(Scene& scene, const nlohmann::json& op,
                          const std::vector<nlohmann::json>& journal);
// C03 — rebuild an asset from its own embedded recipe: from a GLB
// file's extras, or from the live journal when no path is given.
ProvResult prov_replay_op(Scene& scene, const nlohmann::json& op,
                          const std::vector<nlohmann::json>& journal);
// C04 — spec hash + engine version + op-set version (mutating with
// "store": true).
ProvResult prov_stamp_op(Scene& scene, const nlohmann::json& op);
// C05 — capture engine build, flags and platform.
ProvResult prov_environment_op(const nlohmann::json& op);
// C06 — draws from an independent deterministic RNG stream per asset.
ProvResult prov_rng_isolation_op(Scene& scene, const nlohmann::json& op);
// C07 — verify two builds are byte-identical: two files, or two
// replays of the live journal.
ProvResult prov_determinism_check_op(Scene& scene, const nlohmann::json& op,
                                     const std::vector<nlohmann::json>& journal);
// C08 — verify the conditions for cross-machine determinism.
ProvResult prov_cross_machine_op(Scene& scene, const nlohmann::json& op,
                                 const std::vector<nlohmann::json>& journal);
// C09 — trace which op produced which vertex, by replay-diff.
ProvResult prov_vertex_lineage_op(const std::vector<nlohmann::json>& journal);
// C10 — prompt -> op -> node -> mesh, as a graph.
ProvResult prov_scene_graph_lineage_op(const Scene& scene,
                                       const std::vector<nlohmann::json>& journal);
// C11 — attributed change log; "annotate" records actor + reason
// against a journal index (mutating).
ProvResult prov_change_journal_op(Scene& scene, const nlohmann::json& op,
                                  const std::vector<nlohmann::json>& journal);
// C12 — full reproducible-build check: replay the journal, export,
// compare bytes with a reference file (or a fresh export).
ProvResult prov_rebuild_verify_op(Scene& scene, const nlohmann::json& op,
                                  const std::vector<nlohmann::json>& journal);
// C13 — detect catalog or recipe tampering against a stored or
// file baseline manifest ("store": true stores it — mutating).
ProvResult prov_tamper_detect_op(Scene& scene, const nlohmann::json& op,
                                 const std::vector<nlohmann::json>& journal);
// C14 — follow provenance across later edits: the per-mesh op chain.
ProvResult prov_lineage_through_edit_op(const Scene& scene, const nlohmann::json& op,
                                        const std::vector<nlohmann::json>& journal);
// C15 — diff a scene against its own history, meaningfully.
ProvResult prov_semantic_diff_op(Scene& scene, const nlohmann::json& op,
                                 const std::vector<nlohmann::json>& journal);
// C16 — separate what the human changed from what the agent did.
ProvResult prov_intent_diff_op(const Scene& scene, const nlohmann::json& op,
                               const std::vector<nlohmann::json>& journal);
// C17 — content-addressed lineage commit (mutating); "verify": true
// re-derives the whole chain instead of appending.
ProvResult prov_braid_commit_op(Scene& scene, const nlohmann::json& op,
                                const std::vector<nlohmann::json>& journal);
// C18 — verify a recipe runs on another machine (no absolute paths,
// no timestamps, no unseeded randomness).
ProvResult prov_recipe_portable_op(const std::vector<nlohmann::json>& journal);
// C19 — reduce an op journal to the smallest reproducing set.
ProvResult prov_recipe_minimize_op(const std::vector<nlohmann::json>& journal);
// C20 — mark generated vs authored vs imported, always; an explicit
// override records actor + reason (mutating).
ProvResult prov_honest_origin_op(Scene& scene, const nlohmann::json& op,
                                 const std::vector<nlohmann::json>& journal);

}  // namespace kiln
