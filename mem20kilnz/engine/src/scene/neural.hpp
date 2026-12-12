#pragma once

// Family L neural backend — real CPU inference (v4.5 slice 6).
//
// Jesse's decision, Dec 11 2026: small REAL CPU inference behind the
// Family L interface — a distilled model genuinely generating output
// on this hardware, slow and low-res acceptable, labelled honestly,
// so a GPU backend later is a swap behind the same ops. Absolutely
// no fake generation: no procedural output dressed as neural, no
// canned assets, no simulated inference, and no silent fallback —
// every failure (backend not built, weights missing, hash mismatch,
// insufficient memory, timeout) is a named refusal.
//
// Model: SimianLuo/LCM_Dreamshaper_v7 at revision
// a85df6a8bd976cdd08b4fd8f3b73f229c9e54df5, MIT licence (model card
// licence field, checked Dec 11 2026). Latent Consistency Model
// distilled from DreamShaper 7 (Stable Diffusion 1.5 architecture):
// CLIP text encoder + UNet + VAE decoder, first-party ONNX exports
// in the model repo, fp32. Weights are NOT in git (4.1 GB): they
// are fetched into a cache directory by tools/fetch_neural.py,
// which verifies pinned SHA-256 hashes before anything runs, and
// gen_neural_generate re-verifies every weight file's hash before
// generating, so provenance is content-addressed, not asserted.
//
// Runtime: ONNX Runtime 1.20.1 CPU (MIT), prebuilt linux-x64
// tarball fetched by the same tool into
// engine/third_party/onnxruntime (gitignored). The Makefile links
// it only when present and defines KILNZ_NEURAL; without it the
// engine builds exactly as before and the neural ops refuse by
// name. A GPU execution provider later changes session options in
// neural.cpp and nothing at the op surface.
//
// What generation is: text-to-image (texture) via the LCM
// scheduler (ported from the model repo's lcm_scheduler.py, MIT):
// scaled-linear betas, LCM timestep schedule over 50 origin steps,
// boundary-condition scalings, epsilon prediction, classifier-free
// guidance against the negative prompt (author's inference.py uses
// guidance 8.0, 4 steps), VAE decode with the SD 0.18215 latent
// scale. CLIP byte-level BPE tokenization is implemented here from
// the model's own vocab.json/merges.txt. Initial and per-step noise
// come from a seeded splitmix64/Box-Muller stream, so the same
// seed, prompt, size, steps, guidance, thread count and weights
// reproduce byte-identical PNG output on the same host.
//
// Limits, stated not hidden: fp32 CPU inference is slow (measured
// latency is reported in every result); resolution is capped at
// 512x512; there is no safety checker (the author's pipeline has
// one; this backend does not run it and says so in provenance);
// text-to-3D is not claimed — the output is an image/texture file
// plus a provenance record in Scene::genpipe.

#include "genpipe.hpp"

namespace kiln {

// Read-only: backend built?, runtime version, model identity and
// licence, cache location, per-file weight presence/size and (with
// "verify": true) SHA-256 match against the pinned hashes.
GenPipeResult gen_neural_status_op(const Scene& scene, const nlohmann::json& op);

// Mutating (stores job/provenance/lineage records in
// Scene::genpipe): run real CPU diffusion inference and write a
// PNG. Refuses by name when the backend is not built, weights are
// missing or hash-mismatched, memory is insufficient, or the
// timeout is exceeded. Never falls back to procedural output.
GenPipeResult gen_neural_generate_op(Scene& scene, const nlohmann::json& op);

}  // namespace kiln
