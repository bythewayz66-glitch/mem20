#pragma once

// Family L — Generative pipeline layer (P13 slice 12, v3.0).
//
// Every item is about *routing, gating, verifying or proving* a neural
// generation step — the parts missing from every tutorial and every
// ComfyUI workflow. Blender has no generative layer at all, which is
// why this family is novel. Research basis in PROPOSAL.md §8.
//
// What this is NOT, stated the same way Families A–K state their
// limits:
//
// - Update (v4.5 slice 6, Jesse Dec 11 2026): there IS now a real
//   neural backend — gen_neural_generate runs LCM_Dreamshaper_v7
//   (MIT) diffusion inference on CPU via ONNX Runtime, behind this
//   family's registry/provenance/weight-verification discipline.
//   See neural.hpp for model identity, limits and refusals. The
//   rest of this family still does what it always did: everything
//   around the model: the provider
//   registry, the hardware preflight (measured against /proc and the
//   real device tree, so a GPU requirement fails with the reason
//   named), the licence gate (a documented table, not a legal
//   opinion), revision pins, cost estimates from the registry's own
//   rate table, weight integrity checks over real files (SHA-256,
//   implemented here because the engine has no SHA-256 anywhere
//   else), dispatch queues, fallback chains, dry-run plans, GPU
//   budgets, batch sharding across registered workers, quarantine
//   with a failure class, cross-host replay by re-running recorded
//   ops and comparing hashes, prompt caches, review reports, stage
//   contracts and reproducible bundles. A dispatched job whose
//   stage needs a neural backend other than the built-in CPU one
//   stays "waiting_for_worker" with the reason named; it is never
//   reported as generated. gen_neural_generate is the one op that
//   actually generates, and it refuses by name when the backend or
//   weights are absent — never a procedural fallback.
// - The Kilnz-native stages of a pipeline graph DO run: rendering a
//   turntable with the real software renderer, emitting a
//   Gaussian-primitive buffer from live geometry, a latent
//   round-trip over Kilnz's own deterministic geometric latent,
//   keyframe sheets from real renders. A stage naming a neural
//   backend is recorded as external and never executed, the same
//   discipline Family J uses for cross-tool chains.
// - The video ops render from Kilnz's own geometry. A novel-view
//   video is frames rendered along a camera path and packed into a
//   real MJPEG AVI (stb JPEG frames, written by this module — no
//   ffmpeg dependency, no shelling out). Frame interpolation is
//   validated against a directly rendered midpoint frame, with
//   motion vectors derived from projected vertex motion. Video-to-4D
//   is a visual hull carved from rendered silhouettes with a
//   marching-tetrahedra extraction, plus one Gaussian buffer per
//   frame — a mesh-plus-Gaussian hybrid, measured by per-frame
//   silhouette IoU against the source. The geometry-video
//   round-trip renders a turntable, reconstructs through that same
//   hull, and compares volume and IoU against the source asset.
// - The "latent" in gen_latent_roundtrip is Kilnz's deterministic
//   geometric latent (bounds, volume, area, centroid, quantised to
//   8 bits per component), NOT a neural VAE. No VAE exists on this
//   host, and the op says so in its result. The measurement —
//   encode, decode to a fitted box, volume and centroid error — is
//   real; the codec is Kilnz's own.
// - Licence data is caller-supplied in the registry. The gate's
//   built-in table covers only the licence ids it knows
//   (apache-2.0, mit, cc-by, cc-by-nc, cc-by-sa, proprietary-eval,
//   proprietary-commercial); an unknown licence id is refused with
//   the reason named, never assumed permissive.
// - Cost estimates come from the registry's rate table (USD per
//   GPU-second, caller-supplied at registration) and a documented
//   formula in gen_cost_estimate (base seconds per 1k triangles
//   plus per-frame seconds, both named in the result). They are
//   estimates, not a price feed, and the result says so.
//
// Read-only split: a genpipe op is read-only unless it stores state
// in Scene::genpipe or writes meshes to the live scene. Read-only:
// gen_neural_status, gen_hardware_preflight, gen_licence_gate (check), gen_capability_route,
// gen_cost_estimate, gen_cross_modal_verify, gen_degradation_report,
// gen_plan_dryrun, gen_latent_roundtrip, gen_seed_derive,
// gen_negative_report, gen_multiview_consistency, gen_gp_buffer,
// gen_novelview_video, gen_interp_validate, gen_unified_raster,
// gen_keyframe_sheet, gen_video_gate, gen_av_sync_verify,
// gen_temporal_score, gen_flicker_detect, gen_geometry_video_roundtrip,
// gen_prompt_route, gen_provider_registry (list/get),
// gen_revision_pin (check), gen_worker_dispatch (list/get),
// gen_gpu_budget (get/check/list), gen_pipeline_graph (list/get),
// gen_stage_lineage (trace/list), gen_checkout_provenance (list/get),
// gen_weight_verify, gen_quarantine_class (list),
// gen_cross_host_replay (list), gen_prompt_cache (get/list),
// gen_review_report (list), gen_stage_contract (check/list),
// gen_repro_bundle (list/verify), gen_confidence_propagate (get/list),
// gen_fallback_chain (list), gen_auto_escalate (list), gen_batch_shard
// (list), gen_camera_path (get/list/sample). Everything else stores
// state or mutates and pushes undo like any other mutating op. A
// storing op that fails writes nothing, so its undo entry is popped
// by the dispatcher.

#include <cstdint>
#include <nlohmann/json.hpp>
#include <string>
#include <vector>

namespace kiln {

struct Scene;
struct Document;

/// Generative-pipeline state, stored on the Scene like IntentState,
/// ProvenanceState, ProtocolState, GenState and MemState: serialized
/// in scene JSON so save/load, undo and the journal round-trip it.
/// Everything is JSON, like ProtocolState and GenState, so there is
/// exactly one codec.
struct GenPipeState {
    /// Provider registry: name -> {"models": [{"name", "vram_gb",
    /// "licence", "formats": [...], "rate_usd_per_gpu_s",
    /// "modalities": [...]}], "licence", "vram_gb", "formats",
    /// "rate_usd_per_gpu_s", "region", "tick"}. Empty until
    /// gen_provider_registry register runs: the registry starts
    /// empty and every entry is caller-supplied, so no model fact
    /// is asserted that the caller did not provide.
    nlohmann::json providers = nlohmann::json::object();
    /// Revision pins: model -> {"revision", "checkpoint", "licence",
    /// "runtime", "tick"}.
    nlohmann::json pins = nlohmann::json::object();
    /// Weight files: name -> {"path", "sha256", "bytes", "status",
    /// "tick"}. Status is "cached" (file present, hash matches),
    /// "missing" or "mismatch".
    nlohmann::json weights = nlohmann::json::object();
    /// Registered workers: name -> {"vram_gb", "backends": [...],
    /// "status", "tick"}. Status is "idle", "busy" or "offline".
    nlohmann::json workers = nlohmann::json::object();
    /// Dispatched jobs: id -> {"provider", "model", "prompt",
    /// "stage", "status", "reason", "cost_usd", "gpu_seconds",
    /// "worker", "tick"}. Status is "queued", "assigned", "done"
    /// or "waiting_for_worker".
    nlohmann::json jobs = nlohmann::json::object();
    /// GPU budgets: scope -> {"max_gpu_seconds",
    /// "used_gpu_seconds"}.
    nlohmann::json budgets = nlohmann::json::object();
    /// Pipeline graphs: name -> {"stages": [{"name", "kind",
    /// "provider", "model", "inputs": [...], "outputs": [...]}],
    /// "runs": [{"tick", "stages": [{"name", "status", "note"}]}]}.
    nlohmann::json graphs = nlohmann::json::object();
    /// Stage lineage: [{"artifact", "stage", "parent", "tick"}].
    nlohmann::json lineage = nlohmann::json::array();
    /// Prompt cache: prompt hash -> {"prompt", "result", "uses",
    /// "tick"}.
    nlohmann::json cache = nlohmann::json::object();
    /// Repro bundles: id -> {"items": {...}, "manifest",
    /// "manifest_hash", "tick"}.
    nlohmann::json bundles = nlohmann::json::object();
    /// Camera paths: name -> {"keyframes": [{"eye": [x,y,z],
    /// "target": [x,y,z], "fov": deg}], "duration_s", "fps"}.
    nlohmann::json paths = nlohmann::json::object();
    /// Per-artifact confidence: id -> {"modalities": {name: value},
    /// "overall", "tick"}.
    nlohmann::json confidences = nlohmann::json::object();
    /// Quarantined generations: [{"id", "class", "reason",
    /// "artifact", "tick"}]. "class" is a Family D taxonomy code.
    nlohmann::json quarantine = nlohmann::json::array();
    /// Review reports: id -> {"artifact", "prompt", "provider",
    /// "model", "revision", "cost_usd", "gates", "lineage",
    /// "confidences", "tick"}.
    nlohmann::json reports = nlohmann::json::object();
    /// Stage contracts: stage -> {"inputs": [{"name", "type"}],
    /// "outputs": [{"name", "type"}]}.
    nlohmann::json contracts = nlohmann::json::object();
    /// Checkout provenance: artifact -> {"checkpoint", "revision",
    /// "licence", "runtime", "tick"}.
    nlohmann::json provenance = nlohmann::json::object();
    /// v5 slice 13 neural depth: structured generation briefs by
    /// name (palette/pattern/detail/contrast/saturation/tileable).
    nlohmann::json neural_briefs = nlohmann::json::object();
    /// v5 slice 13: variation sets by name — ranked candidates with
    /// scores, seeds and the recorded winner/selection.
    nlohmann::json neural_sets = nlohmann::json::object();
    /// v5 slice 13: neural gate verdicts by artifact path.
    nlohmann::json neural_gates = nlohmann::json::object();
    /// Monotonic sequence for ids and logical ticks inside this
    /// state. Bumped by every storing op, never reset.
    int seq = 0;
};

nlohmann::json genpipe_state_to_json(const GenPipeState& g);
void genpipe_state_from_json(const nlohmann::json& j, GenPipeState& g);

/// Result of one genpipe op: ok/message plus structured data.
/// ops.cpp converts this into an OpResult; the genpipe module never
/// touches the dispatcher, so it cannot create an op-surface drift
/// on its own.
struct GenPipeResult {
    bool ok = true;
    std::string message;
    nlohmann::json data = nlohmann::json::object();
};

// L01 — provider registry: register/list/get/remove a generation
// backend. Mutating on register/remove.
GenPipeResult gen_provider_registry_op(Scene& scene, const nlohmann::json& op);
// L02 — hardware preflight: measure this host (CPU, RAM, GPU
// presence) against a model's requirements. Read-only.
GenPipeResult gen_hardware_preflight_op(const Scene& scene, const nlohmann::json& op);
// L03 — licence gate: allow/warn/refuse a provider for a region
// and revenue band. Read-only on check.
GenPipeResult gen_licence_gate_op(const Scene& scene, const nlohmann::json& op);
// L04 — checkout provenance: record checkpoint/revision/licence/
// runtime per artifact. Mutating on record.
GenPipeResult gen_checkout_provenance_op(Scene& scene, const nlohmann::json& op);
// L05 — revision pin: pin a model revision; check verifies the
// live registry matches the pin. Mutating on pin.
GenPipeResult gen_revision_pin_op(Scene& scene, const nlohmann::json& op);
// L06 — worker dispatch: register workers, submit and dispatch
// jobs. Kilnz-native stages run for real; neural stages wait for
// a worker. Mutating.
GenPipeResult gen_worker_dispatch_op(Document& doc, const nlohmann::json& op);
// L07 — capability route: cheapest registered backend meeting the
// requirements. Read-only.
GenPipeResult gen_capability_route_op(const Scene& scene, const nlohmann::json& op);
// L08 — cost estimate: GPU-seconds and currency before spending,
// from the registry rate table and a documented formula.
// Read-only.
GenPipeResult gen_cost_estimate_op(const Scene& scene, const nlohmann::json& op);
// L09 — weight prefetch: check the local weights cache for a file
// and verify its hash; a missing file is reported missing, never
// downloaded by the engine. Mutating on check (stores the record).
GenPipeResult gen_weight_prefetch_op(Scene& scene, const nlohmann::json& op);
// L10 — pipeline graph: declare a multi-stage generation as one
// graph; run executes Kilnz-native stages for real and records
// neural stages as external. Mutating on declare/run.
GenPipeResult gen_pipeline_graph_op(Document& doc, const nlohmann::json& op);
// L11 — stage lineage: record an artifact's stage hop; trace
// returns the chain. Mutating on record.
GenPipeResult gen_stage_lineage_op(Scene& scene, const nlohmann::json& op);
// L12 — cross-modal verify: mesh vs prompt and vs source image,
// checked independently. Read-only.
GenPipeResult gen_cross_modal_verify_op(const Scene& scene, const nlohmann::json& op);
// L13 — degradation report: features the stored intent spec asked
// for that the scene does not have. Read-only.
GenPipeResult gen_degradation_report_op(const Scene& scene, const nlohmann::json& op);
// L14 — fallback chain: ordered providers; first available wins,
// every hop recorded with its reason. Read-only on list;
// resolving records nothing.
GenPipeResult gen_fallback_chain_op(const Scene& scene, const nlohmann::json& op);
// L15 — plan dry-run: full generation plan with cost and time,
// never applied. Read-only.
GenPipeResult gen_plan_dryrun_op(const Scene& scene, const nlohmann::json& op);
// L16 — GPU budget: hard ceiling on GPU-seconds per asset or
// batch. Mutating on set/consume.
GenPipeResult gen_gpu_budget_op(Scene& scene, const nlohmann::json& op);
// L17 — batch shard: split a batch across registered workers by
// capability. Mutating on split.
GenPipeResult gen_batch_shard_op(Scene& scene, const nlohmann::json& op);
// L18 — quarantine class: quarantine a failure with its Family D
// class attached. Mutating on add.
GenPipeResult gen_quarantine_class_op(Scene& scene, const nlohmann::json& op);
// L19 — cross-host replay: re-run recorded ops on this host and
// compare hashes; the origin host is recorded, never claimed to
// be this host. Mutating on record; list is read-only.
GenPipeResult gen_cross_host_replay_op(Document& doc, const nlohmann::json& op);
// L20 — weight verify: SHA-256 of a real file against the
// expected hash. Read-only.
GenPipeResult gen_weight_verify_op(const Scene& scene, const nlohmann::json& op);
// L21 — latent round-trip: encode a mesh into Kilnz's
// deterministic geometric latent, decode to a fitted box, measure
// volume and centroid error. Read-only. NOT a neural VAE.
GenPipeResult gen_latent_roundtrip_op(const Scene& scene, const nlohmann::json& op);
// L22 — seed derive: FNV-1a over the prompt, so the same brief
// is reproducible without storing the seed. Read-only.
GenPipeResult gen_seed_derive_op(const Scene& scene, const nlohmann::json& op);
// L23 — negative report: prove the negative prompt was honoured,
// or say it was not measurable. Read-only.
GenPipeResult gen_negative_report_op(const Scene& scene, const nlohmann::json& op);
// L24 — multiview consistency: silhouette IoU and colour
// agreement across rendered views. Read-only.
GenPipeResult gen_multiview_consistency_op(Scene& scene, const nlohmann::json& op);
// L25 — camera path: store keyframes; sample returns the pose at
// t; orbit synthesises a turntable path from a mesh. Mutating on
// create/orbit.
GenPipeResult gen_camera_path_op(Scene& scene, const nlohmann::json& op);
// L26 — GP buffer: colour, depth, normals and opacity rasterized
// from live geometry. Read-only; optional file export.
GenPipeResult gen_gp_buffer_op(const Scene& scene, const nlohmann::json& op);
// L27 — novel-view video: frames rendered along a camera path,
// packed into a real MJPEG AVI. Read-only (writes files only).
GenPipeResult gen_novelview_video_op(Scene& scene, const nlohmann::json& op);
// L28 — frame interpolation with motion-vector validation: warp
// frame A toward B with vertex-derived flow, compare against the
// directly rendered midpoint. Read-only.
GenPipeResult gen_interp_validate_op(Scene& scene, const nlohmann::json& op);
// L29 — video to 4D: visual-hull mesh carved from rendered
// silhouettes plus one Gaussian buffer per frame. Mutating (adds
// the hull mesh).
GenPipeResult gen_video_to_4d_op(Document& doc, const nlohmann::json& op);
// L30 — unified raster: one z-buffered pass over mesh triangles
// and Gaussian splats, correct occlusion and transparency.
// Read-only; optional PNG export.
GenPipeResult gen_unified_raster_op(const Scene& scene, const nlohmann::json& op);
// L31 — keyframe sheet: turntable views tiled into a contact
// sheet PNG. Read-only (writes a file only).
GenPipeResult gen_keyframe_sheet_op(Scene& scene, const nlohmann::json& op);
// L32 — video gate: duration, fps, resolution and codec budget
// enforcement over a supplied spec. Read-only.
GenPipeResult gen_video_gate_op(const Scene& scene, const nlohmann::json& op);
// L33 — AV sync verify: offset and jitter measured over supplied
// audio-event and video-frame timestamps. Read-only.
GenPipeResult gen_av_sync_verify_op(const Scene& scene, const nlohmann::json& op);
// L34 — temporal score: consistency across frames rendered along
// a camera path. Read-only.
GenPipeResult gen_temporal_score_op(Scene& scene, const nlohmann::json& op);
// L35 — flicker detect: per-pixel temporal variance across
// frames, with the worst region localised. Read-only.
GenPipeResult gen_flicker_detect_op(Scene& scene, const nlohmann::json& op);
// L36 — geometry-video round-trip: render a turntable, rebuild
// through the L29 hull, compare volume and IoU against the
// source. Read-only (reconstruction is scratch).
GenPipeResult gen_geometry_video_roundtrip_op(Scene& scene, const nlohmann::json& op);
// L37 — prompt route: choose a model from the prompt's
// characteristics over the registry. Read-only.
GenPipeResult gen_prompt_route_op(const Scene& scene, const nlohmann::json& op);
// L38 — auto escalate: when a gate fails, move to the next
// provider in the chain and record it. Mutating on escalate.
GenPipeResult gen_auto_escalate_op(Scene& scene, const nlohmann::json& op);
// L39 — confidence propagate: carry per-modality confidence
// downstream through stages. Mutating on record.
GenPipeResult gen_confidence_propagate_op(Scene& scene, const nlohmann::json& op);
// L40 — prompt cache: content-addressed prompt/result cache.
// Mutating on put; get/list read-only.
GenPipeResult gen_prompt_cache_op(Scene& scene, const nlohmann::json& op);
// L41 — review report: a human-reviewable generation report
// assembled from stored records. Mutating on create.
GenPipeResult gen_review_report_op(Scene& scene, const nlohmann::json& op);
// L42 — stage contract: declare input/output contracts and
// enforce them across a graph. Mutating on declare.
GenPipeResult gen_stage_contract_op(Scene& scene, const nlohmann::json& op);
// L43 — repro bundle: prompts, seeds, revisions, weight hashes
// and outputs as a reproducible bundle with a manifest hash.
// Mutating on create.
GenPipeResult gen_repro_bundle_op(Scene& scene, const nlohmann::json& op);

/// MJPEG AVI writer (Family L novel-view video), exported for the
/// P14 sequencer so there is one AVI writer in the engine. Frames
/// are packed RGB, w*h*3 bytes each; JPEG via stb, no ffmpeg.
///
/// Optional PCM audio (v4.5 slice 5): interleaved signed 16-bit
/// samples muxed as a second `auds` stream, one `01wb` chunk per
/// video frame (chunk boundaries at round(i * sample_rate / fps)
/// sample frames, so placement is sample-accurate against the
/// frame grid). Null audio writes the video-only file exactly as
/// before.
struct AviAudio {
    int sample_rate = 48000;
    int channels = 2;
    std::vector<int16_t> samples;  ///< interleaved by channel
};

bool write_mjpeg_avi(const std::string& path,
                     const std::vector<std::vector<uint8_t>>& frames_rgb,
                     int w, int h, int fps, std::string& err,
                     const AviAudio* audio = nullptr);

}  // namespace kiln
