# Kilnz changelog

## v5 slice 3 — agent protocol depth + domain verification (Dec 12, 2026, unreleased)

Session handoff/resume/digest, open transaction groups
(begin/apply/commit/rollback/status), conflict-detecting
idempotency with receipt chain, capability negotiation verdicts,
work queue with per-step verdicts, presence heartbeat + touch
conflicts, and check/gate/repair verification triads for rigging,
animation, material, physics (spec-based) and sequencer.
31 new own-design ops, 562 → 593 (AI-only 292 → 323 of 1,000).
Acceptance: two-agent scripted session in
`tests/test_v5_protocol.py` (rollback digest-identical, idempotent
replay identical, one injected defect per domain repaired).

## v5 slice 1 — lens viewport (Dec 12, 2026, unreleased)

Live viewport camera (10 `view_*` ops, state persisted in
provenance), ten measurement lenses (`lens_contour/depth/linework/
normal/uv/material/section/ghost/curvature/thickness`, image +
buffer-exact measurements, deterministic), pixel-code measurement
(`pixel_measure`/`pixel_pick`), critique defects name their lens.
22 new own-design ops, 540 → 562 (AI-only 270 → 292 of 1,000).
Acceptance: zebra-body flow-break pixels 100 → 0 in 3 lens-guided
iterations (`tests/test_v5_lenses.py`).

## 4.5.0.dev0 — unreleased (v4.5 in progress, Dec 11, 2026)

Package version corrected from the stale 1.5.0 (v1.5 release, Dec 8,
2026) to a dev version of the in-progress v4.5. The 4.5.0 release bump
happens on publish day, after the remaining v4.5 slices — see docs/INSTALL.md.

v4.5 so far (540 ops at slice 8; 562 after v5 slice 1):

- Slice 1: Kilnz v4.0 merged to main; voxel-shell retopo regression
  (#545) fixed at root.
- Slice 2: kernel ops `normal_strength`, `material_merge`,
  `slot_clear`; every formerly-unfixable Family F gate code now
  repairs and re-validates.
- Slice 3: FBX centimetre-unit import fixed, FBX animation import,
  evaluated-modifier export, shape keys carried to LODs.
- Slice 4: QEM decimator face inversion fixed at root (zero flipped
  faces, autorepair a no-op), LOD UV seam smear reduced, graph
  transform nodes renamed `mesh_translate`/`mesh_rotate`/`mesh_scale`.
- Slice 5: path tracer samples normal/occlusion/emissive textures,
  physics contact-manifold stacking, sequencer audio muxed into AVI,
  camera roll solved in tracking.
- Slice 6: real CPU neural inference behind Family L
  (`gen_neural_status`, `gen_neural_generate`; LCM_Dreamshaper_v7,
  MIT, ONNX Runtime; weights fetched separately, hash-verified,
  refusals by name, no procedural fallback).
- Slice 7: Kilnz CI (gates + full suite + wheel + installer jobs,
  closing the #546 gap), prebuilt platform wheel bundling the engine,
  curl one-liner installer, discovery-first agent skill shipped in
  package and repo, install docs. Not yet published: PyPI upload and
  the install domain wait on Jesse's explicit go-ahead.
- Slice 8: beauty (swapped ahead of Stripe) — visual critique loop
  (`beauty_critique`, `beauty_form`, `beauty_compare`),
  geometry-driven wear (`beauty_wear`), neural-as-clay finishing
  (`beauty_finish_texture`), fixed-rig presentation
  (`beauty_present`); fixed 5-brief benchmark mean beauty score
  0.706 → 0.821 after one named-fix iteration.

## 1.5.0 — Dec 8, 2026

Textures (five slots), FBX/OBJ/GLB export parity, full rigging,
lighting, LODs. 144 ops.
