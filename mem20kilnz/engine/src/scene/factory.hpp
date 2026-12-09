#pragma once

// P17 slice 1 — the brief-to-catalogue factory loop (v3.0).
//
// Family L built the routing/gating/verifying/proving LAYER a neural
// generation step sits on; this module is the PIPELINE ITSELF built
// on that layer, plus Families A, B, E, F and J. It does not rebuild
// any of it. The factory loop is VISION.md §4 "The autonomous asset
// factory": an inbox of asset needs becomes builds, gated,
// catalogued and priced, with the prompt and ops recorded per asset
// so any asset can be reproduced, varied or audited; every build's
// fidelity verdict, divergence and gate result feeds back into the
// grounded context (`kilnz_ground`) the next build starts from; and
// a Kilnz scene drives the video engine through Family L's GP-Buffer
// path, so an asset becomes a shot, not just a file.
//
// What this is NOT, stated the same way Families A–L state their
// limits:
//
// - There is no neural model, no VAE, no diffusion checkpoint and
//   no GPU on this host. The factory never generates with a model.
//   A request that names a neural provider/model goes through the
//   Family L machinery (provider registry, hardware preflight,
//   licence gate, worker dispatch) and the neural stage is recorded
//   as `assigned` or `waiting_for_worker`, never `done`. The
//   Kilnz-native seeded generation (Family E) is what builds the
//   geometry, on the same pipeline, gated the same way. A neural
//   input, when a worker ever delivers one, arrives as a starting
//   mesh in this pipeline — budgeted, validated, textured, rigged,
//   LOD'd — never as a separate magic path that bypasses the gate.
// - The factory does NOT duplicate Family J's request queue. Its
//   `fulfil` builds the brief itself, which would double-build
//   inside a pipeline that runs its own multi-stage build, so the
//   factory keeps its own inbox (it has to: the queue cannot hold
//   constraints, budget, target engine or price). It DOES reuse
//   Family J's quota machinery (`mem_quota` check before the build,
//   consume after with measured triangles) and its catalogue,
//   braid, lifecycle and release-bundle ops, and Family L's
//   provider/preflight/licence/worker/cost/quarantine/video
//   machinery, all driven through the real dispatcher.
// - `kilnz_ground` is a record of measured past outcomes, never
//   invented scores. Every adjustment it causes (candidate count,
//   seed list) is a documented deterministic rule over those
//   measurements, and the adjustment actually applied is recorded
//   on the request, so a build is auditable against the ground it
//   started from.
// - Pricing is caller-supplied (`price_usd` on the request) plus a
//   measured cost (`cost_usd` from `gen_cost_estimate` against the
//   registry rate table, only when a provider/model is named and
//   registered). With no provider there is no cost basis, and the
//   record says so with a null cost instead of inventing a rate.
//
// Read-only split: a factory op is read-only unless it stores state
// in Scene::factory or writes meshes to the live scene. Read-only:
// factory_queue, factory_status, factory_ground, factory_cost,
// factory_report. factory_video writes a video file but also stores
// the artifact record on the request, so it mutates.
// factory_neural submits a dispatch job, so it mutates. A storing
// op that fails writes nothing, so its undo entry is popped by the
// dispatcher.

#include <nlohmann/json.hpp>
#include <string>
#include <vector>

namespace kiln {

struct Scene;
struct Document;

/// Factory state, stored on the Scene like IntentState,
/// ProvenanceState, ProtocolState, GenState, MemState, UxState and
/// GenPipeState: serialized in scene JSON so save/load, undo and the
/// journal round-trip it. Everything is JSON, like ProtocolState
/// and GenState, so there is exactly one codec.
struct FactoryState {
    /// Asset requests: id -> {"id", "brief", "source",
    /// "target_engine", "constraints": {"max_tris",
    /// "max_materials", "max_textures"}, "budget": {"max_tris",
    /// "price_usd"}, "provider", "model", "status", "stages":
    /// [{"stage", "verdict", "detail", "tick"}], "verdicts": {...},
    /// "asset", "catalogue", "bundle_id", "price_usd",
    /// "cost_usd", "neural": {...}, "ground_applied": {...},
    /// "attempts", "created_tick", "finished_tick"}. Status is
    /// "queued", "running", "shipped", "quarantined", "failed" or
    /// "cancelled".
    nlohmann::json requests = nlohmann::json::object();
    /// kilnz_ground: {"builds", "sum_fidelity",
    /// "sum_divergence", "gate_passes", "by_shape": {word:
    /// {"builds", "sum_fidelity", "sum_divergence",
    /// "gate_passes", "last_best_seed", "last_fidelity"}}}.
    /// Means are computed on read; nothing here is a guess.
    nlohmann::json ground = nlohmann::json::object();
    /// Monotonic sequence for ids and logical ticks inside this
    /// state. Bumped by every storing op, never reset.
    int seq = 0;
};

nlohmann::json factory_state_to_json(const FactoryState& f);
void factory_state_from_json(const nlohmann::json& j, FactoryState& f);

/// Result of one factory op: ok/message plus structured data.
/// ops.cpp converts this into an OpResult; the factory module never
/// touches the dispatcher, so it cannot create an op-surface drift
/// on its own.
struct FactoryResult {
    bool ok = true;
    std::string message;
    nlohmann::json data = nlohmann::json::object();
};

// P17.1 — factory_submit: validate a brief (it must compile to at
// least one object clause) and enqueue an asset request with its
// constraints, budget, target engine and optional neural
// provider/model. Mutating.
FactoryResult factory_submit_op(Document& doc, const nlohmann::json& op);
// P17.2 — factory_queue: the inbox in submission order, with the
// next queued request named. Read-only.
FactoryResult factory_queue_op(const Scene& scene, const nlohmann::json& op);
// P17.3 — factory_run: run one request through the full pipeline —
// preflight + licence + neural dispatch (gated, never done),
// intent compile, seeded generation, self-verification, gate,
// catalogue + braid + provenance stamp, priced release bundle —
// then feed the measured outcome back into kilnz_ground. A failed
// gate quarantines instead of shipping. Mutating.
FactoryResult factory_run_op(Document& doc, const nlohmann::json& op);
// P17.4 — factory_status: one request with every stage verdict.
// Read-only.
FactoryResult factory_status_op(const Scene& scene, const nlohmann::json& op);
// P17.5 — factory_ground: the kilnz_ground record with means
// computed from measured builds. Read-only.
FactoryResult factory_ground_op(const Scene& scene, const nlohmann::json& op);
// P17.6 — factory_video: film a shipped asset through Family L's
// novel-view video path (orbit camera path + MJPEG AVI) and record
// the artifact with lineage. Mutating (stores the artifact record).
FactoryResult factory_video_op(Document& doc, const nlohmann::json& op);
// P17.7 — factory_neural: run the neural stage gate for a request
// on its own — provider lookup, hardware preflight, licence gate,
// worker dispatch — and record the job status. Assigned or
// waiting_for_worker, never done. Mutating (submits a job).
FactoryResult factory_neural_op(Document& doc, const nlohmann::json& op);
// P17.8 — factory_cost: price a request from the registry rate
// table before running it. Read-only; null cost with the reason
// when no provider is named.
FactoryResult factory_cost_op(const Scene& scene, const nlohmann::json& op);
// P17.9 — factory_cancel: cancel a queued request. Mutating.
FactoryResult factory_cancel_op(Scene& scene, const nlohmann::json& op);
// P17.10 — factory_report: counts by status, measured build
// aggregates, shipped bundles with prices. Read-only.
FactoryResult factory_report_op(const Scene& scene, const nlohmann::json& op);

}  // namespace kiln
