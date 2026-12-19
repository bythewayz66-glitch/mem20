# KILNZ — AI-Governed Team Charter

**Scope:** `mem20kilnz/` and its dependents (`mcp/tools/kilnz_tools.py`, `roadmaps/kilnz.json`).
**Out of scope:** every other mem20 subsystem. This team does not touch them except through the
published interfaces listed in §4.

**Governance model:** AI-governed. No human approval step in the delivery loop. The team owns
R&D, implementation, integration, product, project management, QA, new features and gap closure
end to end. Humans may observe and may file requests; they are not a gate.

---

## 1. What the product actually is (measured, not assumed)

| Fact | Value | Source |
|---|---|---|
| Kernel | C++17, `g++ -O2 -Wall -Wextra`, 0 warnings | `engine/Makefile`, TODO P0 |
| Op surface | **1590 ops**, one dispatcher (`apply_op`) | `engine/src/ops/ops.cpp` |
| Entry points | 4: literal JSON, kiln DSL, English intent, LLM | `engine/src/agent/agent.cpp` |
| Transport | JSON-RPC 2.0 over stdio | `engine/src/rpc/`, `docs/RPC.md` |
| Interchange | glTF 2.0 / GLB (import+export), OBJ (import+export), FBX (import+export) via assimp 5.3 — export drops metallic, maps roughness to Phong shininess, no EmissiveFactor; full PBR parity needs a cleanroom writer (v1.5 Pillar 2 follow-on) | `engine/src/io/` |
| Python package | `mem20kilnz` — pipeline, refine, replay, validate, catalogue, budgets, describe, ingest, ecosystem, rpc, secrets, cli, beauty | `mem20kilnz/mem20kilnz/` |
| MCP surface | `kilnz_status`, `kilnz_ground`, `kilnz_gate`, `kilnz_budget` | `mcp/tools/kilnz_tools.py` |
| Build gate | wires 6 subsystems: memory_engine, mem20crewz, mem20verify, mem20dreamz, mem20corez, mem20cliz | `mem20kilnz/ecosystem.py` |
| Roadmap | 18 phases, P0–P17 | `roadmaps/kilnz.json` |
| Tests | 68 test files under `mem20kilnz/tests/` | `tests/` |
| Packaging | Prebuilt platform wheel (engine binary + bundled native libs + agent skill), curl installer, Kilnz CI — built and clean-machine tested in CI, **not yet published** (PyPI + install domain await Jesse's go-ahead) | `tools/build_wheel.py`, `install.sh`, `.github/workflows/kilnz.yml`, `docs/INSTALL.md` |

**The invariant that governs everything:** the advertised op list, the dispatcher, the DSL verbs
and the docs must agree. `tests/check_op_sync.py` fails the build if they drift. No seat may
land a change that breaks this.

---

## 2. Seats

Five seats. A seat is a **responsibility boundary with a file-path ownership map**, not a job
title. Any agent may hold more than one seat; a seat may be reassigned by the Governor without
a human decision.

### S1 — Kernel & Geometry (R&D + implementation)
**Owns:** `engine/src/ops/ops.cpp`, `engine/src/scene/*` (`scene`, `mesh_ops`, `edit`,
`decimate_qem`, `voxel`, `nodegraph`, `rig`, `rig_ops`, `anim`), `engine/src/core/`.
**Mandate:** op correctness, geometric quality, new kernel capability.
**Hard gates:** `check_op_sync.py` green; `mesh_metrics.py` shows no new degenerate faces,
non-manifold edges or non-finite vertices; decimation stays watertight and hits the requested
ratio; determinism preserved (same scene → byte-identical GLB).
**Known debt it owns:** modifier stack landed (P9 slice 1: mirror/array/bevel, evaluated-outcome
inspection); geometry-node-equivalent op algebra landed (P9 slice 2: `op` nodes wrapping 8 mesh
ops, `scene_mesh` stack composition, `group` nodes + `graph_param`, per-node outcomes). The
graph-to-glTF export line in this debt list was stale: `graph_evaluate` materializes its result
as a scene mesh node, so the normal export path already carries it — verified by the slice-2
tests (evaluated graph exports byte-identical 3×). Seam-based UV unwrap + texture baking landed
(P10 slice 1: LSCM `uv_unwrap` / `uv_report`, `texture_bake`, real PNG decoder; also fixed
`uv_box` / `uv_planar` ignoring `target`, and the render weld key xor-folding UVs). Retopology,
sculpt and procedural noise textures landed (P10 slice 2: `retopo` with quad pairing and
surface-projected relaxation, `sculpt` grab/smooth/inflate, `texture_create` kind `noise`; also
fixed `Mesh.smooth` never being written to scene JSON, which silently unwelded every
save/load and undo round trip). P10 is done. Still not fixed: LOD seam smear (LOD levels
still use per-vertex UVs); the auto-seam tree cut makes spiky charts (an unwrapped sphere
covers 31% of its atlas — a diameter-path cut would pack tighter, P10 follow-on, not fixed
here); feature-preserving retopology projection (retopo chamfers sharp edges — the residual
volume error on a cube at target 300 is 16.10%, falling to 2.53% at target 3000); curve
nodes; animation easing beyond bezier, curve editor, morph targets and constraint-driven
animation all missing.

### S2 — Interop & Pipeline (integration)
**Owns:** `engine/src/io/*` (glTF, glTF import, OBJ, FBX, assimp), `mem20kilnz/pipeline.py`,
`ingest.py`, `refine.py`, `replay.py`, `catalogue.py`, `describe.py`, `budgets.py`, `validate.py`.
**Mandate:** round-trip fidelity, ingest path, budget enforcement, reproducibility.
**Hard gates:** glTF/GLB round-trip byte-lossless for geometry; 17/17 fixtures pass; malformed
files rejected with a reason, never a crash; `replay` reproduces a build byte-identically;
budget tiers (`blockout` / `standard` / `hero`) enforced in both directions.
**Known debt it owns:** ingest path incomplete (import → remesh → fix normals → validate →
catalogue); disk catalogue not recording prompt+ops per asset; poly/texture/material budgets from
`jairf-tech-budgets` not wired; naming-convention enforcement (`SM_` `SK_` `M_` `T_` `PF_` `A_`)
not implemented; example corpus beyond the regenerated set not audited for UV staleness.

### S3 — Agent Surface & Protocol (product/API)
**Owns:** `engine/src/agent/agent.cpp`, `engine/src/rpc/`, `mcp/tools/kilnz_tools.py`,
`mem20kilnz/cli.py`, `ecosystem.py`, `rpc.py`, `secrets.py`, `engine.py`, `docs/RPC.md`.
**Mandate:** the agent is the primary user. Every capability must be reachable by an agent
through all four entry points, and documented.
**Hard gates:** every new op bound in `ops.cpp` **and** given a DSL verb; `docs/RPC.md` matches
the live surface; MCP tools return structured JSON and degrade gracefully when the kiln is absent;
secrets only ever read from `/opt/mem20/secrets/.env`.
**Known debt it owns:** `flip_normals` live but undocumented; skills for driving KilNZ and for
the game production pipeline not written; `toolchest refresh` not run.

### S4 — Render verification (no editor, no UI)
**Owns:** `engine/src/render/software.cpp`, preview PNG generation,
`describe.py` output as the text-only agent's view of a model.
`engine/src/gui/gui.cpp` is frozen, not owned as a product surface:
the CMake Vulkan + ImGui frontend is grandfathered, capped by the
V2 vision gate (`gui.cpp` ≤ 800 lines, exactly two files in `gui/`),
and is not a v1.5 deliverable.
**Mandate:** there is no human frontend — AI use only (Jesse, Dec 7,
2026). S4 verifies: the render must be a faithful preview of the
exported asset.
**Hard gates:** preview PNG matches the exported GLB; `describe` output is accurate enough that a
text-only agent can do text-to-3D from it alone (world-space dimensions, per-part width and
thickness, containment, parentage, hue-derived colour names, proportions). The path tracer
landed in P11 slice 1 (`render_pathtrace`, `engine/src/render/pathtrace.cpp`): multi-bounce
diffuse + GGX specular tracing with shadows, deterministic per seed, measured against analytic
Lambertian / shadow / colour-bleed / specular cases — the tracer is physically based where the
preview is stylised (a Point is colour×intensity/d², not the preview's 1/(1+0.1d²)), so the two
renders are not expected to match pixel-for-pixel. P11 slice 2 completed the render — and v2.0
with it: homogeneous fog (`fog_set`), subsurface slab transmission (`sss` / `sss_scale`),
render passes with a compose op, a bilateral denoiser (`render_denoise`), light baking
(`light_bake`, which closes the Pillar 4 deferral), and image-based lighting (`env_set`) — five
new ops, 177 → 182, all measured in `tests/test_render2.py` (16 tests). Honestly still not
done in the render: normal/occlusion/emissive textures are not sampled; the env specular term
is an 8-tap cone sample, not a prefiltered env map; SSS is slab transmission, not a dipole
random walk; baking is direct light only; volumes are homogeneous only; denoise is a bilateral
filter, not a temporal or learning-based denoiser. See the P11 slice 2 section in `TODO.md`.
P13 slice 3 (v3.0) is done on branch `kilnz/v3.0/ai-features-3`: Family C,
provenance and determinism, fully built — 20 new ops, 220 → 240, all measured in
`tests/test_p13c.py` (43 tests). Lineage is derived by replaying the recorded op
journal and diffing geometry; the recipe is the journal itself; content hashes
are kiln-local FNV-1a, not braid BLAKE3 CIDs. See the P13 slice 3 section in
`TODO.md`.
P13 slice 4 (v3.0) is done on branch `kilnz/v3.0/ai-features-4`: Family D,
agent protocol, fully built — 30 new ops, 240 → 270, all measured in
`tests/test_proto.py` (64 tests). No network, no server, no second process —
multi-agent means named actors or session ids sharing one engine; time is a
logical tick; receipts are unsigned FNV-1a hash chains with signing as the
Python layer's job. See the P13 slice 4 section in `TODO.md`.
P13 slice 6 (v3.0) is done on branch `kilnz/v3.0/ai-features-6`: Family F,
verification as a service, fully built — 20 new ops, 290 → 310, all measured in
`tests/test_p13f.py` (52 tests). All 20 gate ops are read-only; findings carry
the node's name (unique, and what ops address via `target`); preflight and
import simulation are fixed documented rule tables, not target-engine SDKs.
See the P13 slice 6 section in `TODO.md`.
P13 slice 7 (v3.0) is done on branch `kilnz/v3.0/ai-features-7`: Family G,
novel geometry intelligence, fully built — 20 new ops, 310 → 330, all measured in
`tests/test_p13g.py`. Thirteen geo ops measure and are read-only; seven repair and
mutate. Visibility is a real software rasterizer (orthographic, 64x64, six axis
views, z-buffered); engine breakage is a fixed Unity rule table, not a Unity
install; the rig proposal reads a PNG silhouette's proportions, it does not see
a pose. See the P13 slice 7 section in `TODO.md`.
P13 slice 8 (v3.0) is done on branch `kilnz/v3.0/ai-features-8`: Family H,
cross-engine interop, built except H17 Alembic — 17 new ops, 330 → 347, all
measured in `tests/test_p13h.py`. Cleanroom FBX 7.4 reader/writer (binary and
ASCII, no assimp path), faceted STEP/IGES subset, USDA/USDZ read/write, and
intent-preserving conversion reporting; target-engine checks are fixed rule
tables, not engine installs; Draco/meshopt/KTX2 are detected and honestly
reported unsupported (no decoders in kiln). H17 Alembic was built later as
its own slice on branch `kilnz/v3.0/h17-alembic` (Ogawa `.abc` read/write
via the real Alembic 1.8.12 SDK, vendored under
`engine/third_party/alembic`) — see the H17 section in `TODO.md`.
P13 slice 9 (v3.0) is done on branch `kilnz/v3.0/ai-features-9`: Family I,
rigging and animation intelligence, fully built — 18 new ops, 347 → 365, all
measured in `tests/test_p13i.py` (53 tests). Proportions-built rigs,
digitigrade/plantigrade conversion with measured heel heights, facial rigs
from head-mesh bounds, control rigs, bone-map inference, foot-preserving
retarget, foot-slide removal, ground alignment, pole vectors, FK/IK
blending, weight normalisation, mocap import and cleanup, motion blending,
procedural gaits, motion planning, rig validation and solve reports — every
number measured from live world positions, clips and weights, never claimed.
See the P13 slice 9 section in `TODO.md`.
P13 slice 5 (v3.0) is done on branch `kilnz/v3.0/ai-features-5`: Family E,
generation strategy, fully built — 20 new ops, 270 → 290, all measured in
`tests/test_p13e.py` (44 tests). Deterministic seeded variation of an intent
plan, scored by a named weighted fitness (critique / conformance / budget /
novelty / style) — no neural model, no GPU: candidates build on fresh scenes
and only an explicit apply writes the winner live, atomically; quarantine
keeps the failed plan so it can be restored, never silently retried; style is
material parameters only, never reshaped geometry. See the P13 slice 5 section
in `TODO.md`.

P13 slice 1 (v3.0) is done on branch `kilnz/v3.0/ai-features-1`: the P13 registry
(generated from PROPOSAL.md §6.2 by `tools/gen_p13_registry.py` — 255 novel features
A–L plus 62 parity-equal in family M, 317 tracked) and Family A, the intent compiler,
fully built — 18 new ops, 182 → 200, all measured in `tests/test_p13.py` (34 tests).
Family A is a deterministic, rule-based compiler over a documented grammar, not a
language model: a brief becomes a typed spec and an executable op plan, and
`intent_conformance` scores the built asset against the brief clause by clause,
with the Document journal as provenance. See the P13 slice 1 section in `TODO.md`.
P13 slice 2 (v3.0) is done on branch `kilnz/v3.0/ai-features-2`: Family B,
self-verification, fully built — 20 new ops, 200 → 220, all measured in
`tests/test_p13b.py` (41 tests). Family B checks the asset against itself, its
brief and its own history with rule-based measurements only — no vision model,
no learned proportions, no ML calibration. `verify_render_critique` is the only
mutating verify op; the rest are read-only and push no undo step. See the P13
slice 2 section in `TODO.md`.
v4.0 slice 3 (P4 Rigging finished + P5 Materials/PBR finished) is done on
branch `kilnz/v4.0/p4p5-rigging-materials`: node-graph shading
(`engine/src/scene/shader.cpp` — value/color/texture/mix/math/normal_map
into one output node, demand-driven with named cycle errors) and the full
glTF 2.0 core PBR material model (opacity/alpha mode/double-sided/normal
scale/occlusion strength, exported only when non-default so untouched
materials export byte-identically), 11 new ops, 455 → 466, all measured in
`tests/test_shader_graph.py`, `tests/test_pbr.py` and
`tests/test_blender_repose.py`. `rig_check` now runs inside
`gate_validate` when a skinned mesh exists, and the Blender 5.2.0 re-pose
check closes the last Pillar 3 leftover (45° pose: 527/1106 verts moved,
max 0.478 m, return error 0.0). FBX/OBJ do not carry the new PBR fields;
KHR_materials_* extensions are reported as not held. See the v4.0 slice 3
section in `TODO.md`.
v4.0 slice 4 (P6 Animation, all of it) is done on branch
`kilnz/v4.0/p6-animation`: clips/key/interp, procedural gaits and goal
motion plans already existed (Pillar 3, Family I); built here are
easing on every segment (28 analytic curves, `ease_eval`), f-curve
editing (`curve_report`/`curve_edit`), drivers (named expressions,
cycle-refused, dependency-ordered), NLA strip layering (repeat,
weight, fades, replace/additive), `anim_bake` (stack/drivers to a
plain clip for glTF, which carries none of them) and `motion_path`
(arc-length Catmull-Rom root motion, facing travel), 13 new ops,
466 → 479, all measured in `tests/test_p6_animation.py`. See the
v4.0 slice 4 section in `TODO.md`.
v4.0 slice 5 (P8 Curves, text, metaballs, volumes, clouds) is
done on branch `kilnz/v4.0/p8-curves-text`: NURBS/loft/sweep/
revolve (P7) and homogeneous fog (P11) already existed; built
here are text from a real host TrueType font (cleanroom
glyf/cmap/hmtx/kern, extruded watertight), the metaball implicit
field with analytic evaluation and surface-nets polygonization,
bounded fBm cloud volumes in the path tracer (delta tracking,
quadrature shadow transmittance, Beer-Lambert exact at constant
density), and curve finishing (`curve_measure`, capped
`curve_mesh` tube), 10 new ops, 479 → 489, all measured in
`tests/test_p8_curves_text.py`. See the v4.0 slice 5 section in
`TODO.md`.
v4.0 slice 6 (P12 Physics) is done on branch
`kilnz/v4.0/p12-physics`: collision-proxy gates, motion plans and
clips already existed; built here are rigid body dynamics
(sphere/box, inertia, restitution/friction, SAT and plane
contacts, rod/spring constraints), PBD cloth and soft bodies
(volume/pressure constraint), a seeded particle emitter, analytic
force fields, and bake-to-clip for every solver (morph-target
weights for cloth/soft, new glTF morph export), 5 new ops,
489 → 494, all measured against analytic results in
`tests/test_p12_physics.py`. See the v4.0 slice 6 section in
`TODO.md`.
v4.0 slice 7 (P14 Sequencer + motion tracking) is done on branch
`kilnz/v4.0/p14-sequencer`: NLA/drivers/easing/`anim_bake`,
Family L sheets/GP/MJPEG/AV-sync and `factory_shot` already
existed; built here are the strip timeline (scene/color/image
strips on channels, in/out, speed, fades, exact cut list,
MJPEG/PNG render), colour KLT + colour NCC feature tracking over
rendered or PNG footage, LM PnP camera solve with bake-to-clip,
`track_validate` ground-truth measurement, and base-colour
texture sampling in the software preview renderer (the sequencer
and tracker render through it), 8 new ops, 494 → 502, measured
in `tests/test_p14_sequencer.py` (mean drift 0.27 px on synthetic
footage). See the v4.0 slice 7 section in `TODO.md`.
v4.0 slice 8 (P15 FreeCAD tail) is done on branch
`kilnz/v4.0/p15-freecad-tail`: STEP/IGES, sketch/solid kernel,
geometry measures and character rigging already existed; built
here are Draft (2D entities + measured dimensions, SVG/DXF),
Path/CAM (profile/pocket/drill toolpaths, mm G-code), Robot
(serial-chain FK + damped-least-squares IK), BIM (parametric
wall/slab/column/beam with quantities), Inspection
(closest-surface deviation) and Measure queries, 12 new ops,
502 → 514, measured in `tests/test_p15_freecad_tail.py`. See the
v4.0 slice 8 section in `TODO.md`.
v4.0 slice 9 (P16 MSPaint floor, agent-only) is done on branch
`kilnz/v4.0/p16-agent-floor`: Jesse redefined P16 on Dec 11, 2026
as an agent-only acceptance floor; `tools/p16_acceptance.py` judges
the eight PROPOSAL.md §5 criteria through the protocol, each
reported separately with its agent translation written beside it,
measured in `tests/test_p16_agent_floor.py`. Three gaps found by
the harness and fixed: plain-error alternatives/unmatched jargon,
the 80-snapshot undo cap (undo/journal now unlimited), and
scene-only save (save/open now carry the whole session). No new
ops; 514 and the opset are unchanged. See the v4.0 slice 9
section in `TODO.md`.
v4.0 slice 10 (beyond v3.0: collaborative agent modelling) is
done on branch `kilnz/v4.0/collab-journal`: named actors share
one scene through the journal — presence register, op batches
submitted against a journal head with name-based touch-set
conflict detection (refusals name every conflicting entry and
are journaled as first-class data), deterministic journal-order
merge, per-actor undo by journal reconstruction that refuses
over dependent work, and a replay that reconstructs the scene
from the journal alone, byte-identical. 7 new ops, 514 → 521,
measured in `tests/test_collab_journal.py`. Transport stated
plainly: actors share one engine over RPC; there is no network
server and no multi-process sync. See the v4.0 slice 10 section
in `TODO.md`.
v4.0 slice 11 (beyond v3.0: public asset marketplace, provenance
as product) is done on branch `kilnz/v4.0/asset-marketplace`:
listings snapshot a node's subtree as GLB bytes frozen at listing
time with a SHA-256 content hash, the Family C provenance
manifest and the Family F gate verdict recorded on the listing;
search/listing discovery, hash-verified acquisition that refuses
tampering by name, seller-only delisting, and an append-only
ledger with per-actor totals. 7 new ops, 521 → 528, measured in
`tests/test_marketplace.py`. Money boundary stated plainly:
price is recorded data, no payment rail is connected, no money
moves, settlement is reported not settled; a real-money shop is
Jesse's master decision. See the v4.0 slice 11 section in
`TODO.md`.
v4.0 slice 12 (beyond v3.0: manufacture-grade solid kernel —
the final piece of v4.0) is done on branch
`kilnz/v4.0/solid-kernel-manufacture`: booleans exact on any
valid closed solid, convex or not (piece classification
against the other solid's actual surface via BVH ray parity
with exact winding-number fallback; closed-loop intersection
splitting; worklist T-junction splitting), NURBS-derived
solids boolean at full density, `solid_create` accepts torus,
`solid_from_mesh` accepts any closed mesh, and
`solid_manufacture_check` reports watertight/manifold defects
named, enclosed voids, separate bodies, self-intersections
located, sampled minimum wall thickness with sample count and
method, overhang against a build direction, held tolerances,
and a verdict against caller thresholds. 1 new op, 528 → 529,
measured in `tests/test_manufacture_kernel.py`. Fillets remain
convex-only, refused by name. With this slice **v4.0 is
complete**: P0–P17 done plus all three beyond-v3.0 items. See
the v4.0 slice 12 section in `TODO.md`.
v4.5 slice 2 (kernel ops) is done on branch
`kilnz/v4.5/kernel-ops`: `normal_strength`, `material_merge`
and `slot_clear` close the three Family F codes that were
honestly unfixable for lack of a kernel op. The gate measures
effective normal strength (normal_scale applied), the solve
shares that measurement, and `gate_fixable` names real repairs
for `normal_strength`, `over_budget_materials`,
`over_budget_textures`, `shader_variant_explosion` and
`material_slots_over` — flat/inward-texel maps, sub-one
material budgets and undroppable textures stay unfixable with
the measured reason. 3 new ops, 529 → 532, measured in
`tests/test_kernel_ops.py`. See the v4.5 slice 2 section in
`TODO.md`.
v4.5 slice 3 (import/export fixes) is done on branch
`kilnz/v4.5/import-export-fixes`: FBX units convert by declared
UnitScaleFactor (Blender cm in, metres in scene; kiln declares
metres and round-trips unchanged), `import_fbx` imports
animation clips, exporters write the evaluated modifier stack
with applied/losses named, and shape keys ride QEM decimation
into LOD morph targets (GLB import reads morphs back). No new
ops; 532 stands. Measured in
`tests/test_v45_import_export.py`. See the v4.5 slice 3 section
in `TODO.md`.
v4.5 slice 4 (geometry fixes) is done on branch
`kilnz/v4.5/geometry-fixes`: QEM decimation inverts no faces on
the sphere cases (51/50/39 flipped at LOD1/2/3 before, 0/0/0
after, ceilings exact, autorepair a no-op), collapse cost is
seam-aware with no cross-chart UV averaging (LOD UV deviation max
0.50/0.45/0.40 → 0.0811), and graph transform nodes are
`mesh_translate`/`mesh_rotate`/`mesh_scale` with the old names as
canonicalised aliases. No new ops; 532 stands. Measured in
`tests/test_v45_geometry.py`. See the v4.5 slice 4 section in
`TODO.md`.
v4.5 slice 5 (render/physics/sequencer/tracking) is done on
branch `kilnz/v4.5/render-physics-seq-track`: path tracer
samples normal/occlusion/emissive textures (occlusion indirect
only, glTF semantics), box-box contact manifolds + accumulated
sequential impulses rest a 5-box stack stably, sequencer audio
strips mix WAV sample-accurately into the AVI (PCM) and/or a
WAV sidecar, and camera roll (`rotation_deg.z`) is rendered
and solved (0.22° from tracked points at 20° truth). No new
ops; 532 stands. Measured in
`tests/test_v45_render_physics_seq_track.py`. See the v4.5
slice 5 section in `TODO.md`.
v4.5 slice 6 (real CPU neural inference) is done on branch
`kilnz/v4.5/neural-cpu`: `gen_neural_generate` runs
LCM_Dreamshaper_v7 (MIT, pinned revision) diffusion on CPU via
ONNX Runtime behind Family L — CLIP BPE, LCM scheduler with
guidance w-embedding, VAE decode, provenance with per-file
weight SHA-256 recorded per generation; weights/runtime fetched
by `tools/fetch_neural.py`, never in git; refusal by name when
absent, no procedural fallback, no safety checker (stated).
`gen_neural_status` reports backend/model/cache state. 2 new
ops; 532 → 534. Measured in `tests/test_v45_neural.py`. See the
v4.5 slice 6 section in `TODO.md`.
v4.5 slice 8 (beauty, swapped ahead of Stripe by Jesse Dec 11
2026) is done on branch `kilnz/v4.5/beauty`: the critique loop
(`beauty_critique`/`beauty_form`/`beauty_compare`), geometry-driven
wear (`beauty_wear`), neural-as-clay finishing
(`beauty_finish_texture`), and fixed-rig presentation
(`beauty_present`), with structured records in provenance.
Fixed 5-brief benchmark mean 0.706 → 0.821 after one named-fix
iteration; Meshy comparison honestly not run (no access in repo).
6 new ops; 534 → 540, V1 no-verb count stays 42. Measured in
`tests/test_v45_beauty.py` + `tools/beauty_benchmark.py`. See the
v4.5 slice 8 section in `TODO.md`.
v5 slice 2 (reference library + OCR, Jesse Dec 12 2026) is done on
branch `kilnz/v5/reflib`: reference sets indexed by
subject/view/stage with provenance, bounded query ops, structured
measurements, `ref_brief` feeding critique/lenses, tesseract OCR
dimension extraction with named refusal when no backend. 11 new
ops; 540 → 551, V1 no-verb count stays 42. Measured in
`tests/test_v5_reflib.py`. See the v5 slice 2 section in `TODO.md`.

Issue #584 sculpt-build fixes are done on branch `kilnz/fix-584`
(base `0f66d2c`): primitive/NURBS UV generation, texture-sampling
warnings on render + assignment, colour tint/shared warnings,
coincident-group smooth + true-distance weld with hole counts,
gate `buried_mesh`, import `auto_weld`, LOD target guidance.
No new ops (534). Measured in `tests/test_fix584.py`; see the
#584 section in `TODO.md`.

v5 slice 1 (lens viewport, Jesse Dec 12, 2026: not AI-first,
AI-only; north star 1,000 ops Blender does not have) is done on
branch `kilnz/v5/lenses` (base `c1a309d`): live camera
(`view_*` ×10, state in provenance, persists across sculpt ops),
ten lenses (`lens_*` ×10, image + buffer-exact measurements,
deterministic, missing data named), pixel-code measurement
(`pixel_measure`/`pixel_pick`), critique defects name their lens.
Acceptance: zebra-body flow-break pixels 100 → 0 in 3 lens-guided
iterations. 22 new own-design ops; 540 → 562, AI-only 270 → 292,
V1 no-verb count stays 42. Measured in `tests/test_v5_lenses.py`.
See the v5 slice 1 section in `TODO.md`.

v5 slice 4 (model-quality refinement, Jesse Dec 12, 2026: "make
you better at making better models") is done on branch
`kilnz/v5/refine` (base `03d1672`): eight measured, bounded ops —
`refine_seam_report`/`refine_seam_blend`, `refine_contour_smooth`,
`refine_proportions`, `refine_symmetry`, `refine_fair`,
`refine_silhouette`, `refine_pass`. 562 → 570, AI-only 292 → 300,
V1 no-verb count stays 42. Measured in `tests/test_v5_refine.py`.
See the v5 slice 4 section in `TODO.md`.
v5 slice 3 (agent protocol depth + per-domain verification) is
built on branch `kilnz/v5/protocol` (base `03d1672`): session
handoff/resume/digest, open transaction groups, conflict-detecting
idempotency + receipt chain, capability negotiation, work queue
with per-step verdicts, presence heartbeat/touch conflicts, and
check/gate/repair triads for rigging/animation/material/physics/
sequencer. 31 new own-design ops; 562 → 593, AI-only 292 → 323,
V1 no-verb count stays 42. Measured in `tests/test_v5_protocol.py`.
See the v5 slice 3 section in `TODO.md`.

Fracture shards (v7 slice 2, real solvers): fracture stops being a stated partition — `fracture_generate` clips the target's real mesh by power-diagram (weighted Voronoi) bisector half-spaces, capping cuts, producing shard mesh nodes whose measured volumes sum to the target volume; `shard_report` audits conservation; debris from detached cells is the shard geometry (cube fallback labelled, copied bodies only); `fracture_refine` re-cuts. Material seed weights keep glass uneven/metal even. 1 new own-design op; 1273 → 1274, AI-only 1003 → 1004, V1 stays 42. FractureCell/DebrisPiece layout changed — clean rebuild on deploy. Measured in `tests/test_v7_shards.py`. See the v7 slice 2 section in `TODO.md`.

Heightfield water (v7 slice 3, real solvers): water stops being a stated
steepness model — a shallow-water heightfield simulation (linearised wave
equation, height + vertical velocity grid, celerity sqrt(g*depth),
CFL-clamped dt with substepping, reflecting Neumann banks, stated damping)
drives the surface mesh displacement; `splash_emit`/`ripple_emit` inject
zero-net-volume disturbances that propagate, reflect and decay measurably;
foam placement follows measured gradient steepness; `water_sim_step` /
`water_sim_report` expose energy, steep fraction and volume drift. Heightfield
only — no overturning waves, not a 3D solver; current/buoyancy/clarity/tide
remain stated models. 2 new own-design ops; 1274 → 1276, AI-only
1004 → 1006, V1 stays 42. WaterBody layout changed (sim grid) — clean
rebuild on deploy. Measured in `tests/test_v7_water_sim.py`. See the v7
slice 3 section in `TODO.md`.

Debris contact (v7 slice 4, real solvers): settling stops ending at
ballistic-to-plane — settled debris resolves against ground and itself.
Pieces are PCA oriented bounding boxes fitted to real world vertices
(conservative for shards, exact for cubes); position-based
dynamics (gravity substeps, contact friction damping) topples,
spreads and stacks dropped piles, Gauss-Seidel SAT MTV projection
split by inverse mass removes residual penetration, support drop
settles unsupported pieces. `debris_contact_report` /
`debris_contact_resolve` measure and repair contact count, max
penetration, pile height and supported fraction; settle/collapse/
repair-pass resolve automatically; audit names
`debris_interpenetration`. Positional only — no rotation or
restitution; a stacking solver, not rigid-body dynamics. 2 new
own-design ops; 1276 → 1278, AI-only 1006 → 1008, V1 stays 42. No
Scene layout change. Measured in `tests/test_v7_contact.py`. See the
v7 slice 4 section in `TODO.md`.

Rigging domain (v7 slice 5, first audit-domain slice): the Blender gap audit's rigging & animation domain filled with 17 native instruments, not Blender's tools — constraint calibration/stack health, pose-vs-rest and pose commitment with drift proof, IK reachability/singularity, sampled bone paths, breakdown synthesis, coverage by measured use, constraint/pose transfer with measured deltas, stretch ratios, composed audit/repair. Struck candidates (CRUD/collection/clipboard/toggle verbs) recorded in TODO.md. 17 new own-design ops; 1278 → 1295, AI-only 1008 → 1025, V1 stays 42. No Scene layout change. Measured in `tests/test_v7_rigdomain.py`. See the v7 slice 5 section in `TODO.md`.

Physics & simulation caches domain (v7 slice 6, second audit-domain slice): the audit's physics domain filled with 16 native instruments, not Blender's tools — hash-chained sim caches over the real solvers (debris/water/cloth) with measured staleness (source fingerprint), integrity scan, replay verification, frame diffing, memory budget/prune, repair by truncate-or-rebake; mass properties measured from the real mesh, momentum/energy from declared density × measured volume, solver-state and composed domain audit/repair. Cache-CRUD/toggle candidates struck as rebranding (TODO.md). 16 new own-design ops; 1295 → 1311, AI-only 1025 → 1041, V1 stays 42. Scene layout changed (sim_caches) — clean rebuild on deploy. Measured in `tests/test_v7_simcache.py`. See the v7 slice 6 section in `TODO.md`.

Mesh editing domain (v7 slice 7, third audit-domain slice): the audit's mesh editing domain filled with 18 native instruments, not Blender's tools — a named measured attribute layer (vertex/face/corner, serialized) declared from measured sources (curvature angle-defect, valence, height, radius, face area/aspect, explicit values), converted between domains with measured roundtrip loss, audited for staleness/non-finite values and repaired; topology census (Euler characteristic, components, boundary/nonmanifold/winding, genus only for a closed orientable manifold component); valence, face-quality, edge-length, island, symmetry, dihedral and normal-deviation measurement; quad pairing measured and reconstructed only above a quality gate; vertices split only across measured sharp edges; composed domain audit/repair. Primitives/modal edit verbs/mascot struck as rebranding or already covered (TODO.md). 18 new own-design ops; 1311 → 1329, AI-only 1041 → 1059, V1 stays 42. Mesh layout changed (Mesh::attributes) — clean rebuild on deploy. Measured in `tests/test_v7_meshdomain.py`. See the v7 slice 7 section in `TODO.md`.

Curves/text/metaballs domain (v7 slice 8, fourth audit-domain slice): the audit's curves/text/metaballs/volumes/clouds domain filled with 16 native instruments, not Blender's tools — curvature/cusp, knot continuity, self-intersection and parameterization measured on dense samples; tube radius audited against measured radius of curvature; arc-length resample, Laplacian fairing and gap-measured endpoint join (bad joins refused) with measured deviation; text layout/fit probes from the real font; metaball topology/blend measurement and threshold-solving to a declared volume; cloud integrated extinction; composed domain audit/repair. Drawing/selection/CRUD candidates struck as rebranding or already covered (TODO.md). 16 new own-design ops; 1329 → 1345, AI-only 1059 → 1075, V1 stays 42. No scene layout change. Measured in `tests/test_v7_curvedomain.py`. See the v7 slice 8 section in `TODO.md`.

Objects & transforms domain (v7 slice 9, fifth audit-domain slice): the audit's largest gap domain filled with 18 native instruments, not Blender's tools — transform health (zero/negative/non-uniform scale, world shear, mirroring) and hierarchy census (parent cycles named, cycle-safe composition; dangling/duplicate/invalid refs); real-vertex world bounds, AABB overlap/IoU/gap, placement audit vs declared ground/bounds/gap; origin offset, instance-sharing census with exact-duplicate geometry hashing, transform distance, subtree mass/centroid/area, naming audit; repairs preserve or prove the world transform — world-preserving reparent (shear refused), mirror-scale normalization with invariance proof, ground snap, bounds alignment, even distribution, mesh unsharing; composed domain audit/repair. Collection toggles/add-verbs/modal gestures struck as rebranding or already covered (TODO.md). 18 new own-design ops; 1345 → 1363, AI-only 1075 → 1093, V1 stays 42. No scene layout change. Measured in `tests/test_v7_objectdomain.py`. See the v7 slice 9 section in `TODO.md`.

Node graphs domain (v7 slice 10, sixth audit-domain slice): the audit's NEW node-graphs domain filled with 15 native instruments over Kilnz's two real graph systems (procedural op graph + material shader graph), not Blender's tools — topology census (reachability from output, dead nodes, depth, fan-out, cycles as named paths), socket audits predicting evaluation failures (dangling links, type mismatches, unset mesh inputs, unknown types), parameter-binding audit and group-dependency tree with recursion named, measured evaluation cost and work amplification, declared parameter sweep measuring output movement on copies (scene untouched), shader value-range judgement before apply; repairs prune dead nodes and drop bad links restoring literals, composed domain audit/repair over every graph. Zone/mask/group editor verbs, backdrop sampling, view layers, clipboard/selection state struck as rebranding or already covered (TODO.md). 15 new own-design ops; 1363 → 1378, AI-only 1093 → 1108, V1 stays 42. No scene layout change. Measured in `tests/test_v7_nodedomain.py`. See the v7 slice 10 section in `TODO.md`.

Animation depth domain (v7 slice 11, seventh audit-domain slice): the audit's animation-depth domain (73 real gaps) filled with 15 native instruments over stored clips/drivers/NLA strips, not Blender's tools — clip census and track-key audit (duplicate tracks/keys, unsorted keys, empty tracks, missing nodes, non-finite values), timing census, extrapolation measured outside the key range (clamped hold proven), driver-graph audit with clamp saturation measured over the timeline, NLA stack audit, channel coverage; structural key clean, track transfer/clip merge with conflicts named, declared-envelope keying (no audio decoded), strip/driver repair by disabling not deleting, composed domain audit/repair. Clipboard/selection/panel CRUD, handle gestures, keying-set/NLA editor verbs, f-modifier CRUD struck as rebranding or already covered (TODO.md). 15 new own-design ops; 1378 → 1393, AI-only 1108 → 1123, V1 stays 42. No scene layout change. Measured in `tests/test_v7_animdomain.py`. See the v7 slice 11 section in `TODO.md`.

Motion tracking & masking domain (v7 slice 12, eighth audit-domain slice): the audit's motion tracking & masking domain (26 real gaps) filled with 15 native instruments over stored track records and declared polygon masks, not Blender's tools — record census, per-track quality (lost fraction, score, jitter, weak named), per-frame coverage vs declared minimum, outlier steps vs track median, stabilization as median common-mode translation with residual jitter, bundle-cloud statistics, mask coverage (area/self-intersections; feather declared, not rendered); track clean, gap fill (filled marked), smoothing, track averaging, mask declare/transform with refusals, composed audit/repair. Tracking-object CRUD, stabilize toggles, marker gestures, clipboard/editor verbs struck as rebranding (TODO.md). 15 new own-design ops; 1393 → 1408, AI-only 1123 → 1138, V1 stays 42. SeqState masks member — layout change, clean rebuild. Measured in `tests/test_v7_trackingdomain.py`. See the v7 slice 12 section in `TODO.md`.

Materials, textures & rendering domain (v7 slice 13, ninth audit-domain slice): the audit's materials/textures/rendering domain (26 real gaps) filled with 15 native instruments over the stored material/texture stores, not Blender's tools — material/texture census (users, duplicates by parameter fingerprint / byte hash, unreferenced named), material compare, declared-UV texel sampling, histogram and tileability measurement on decoded PNG (JPEG named undecodable), energy report with stated approximation, render readiness without rendering; material transfer/variant synthesis (no clipboard), budget resize by area-average downscale, edge-crossfade tile repair with seam before/after, reference plane at the texture's real aspect, composed audit/repair (clamps, dangling-slot clears, exact-duplicate dedupe with users remapped; unreferenced named, not deleted). Clipboard/file-dialog/external-editor/bare-CRUD verbs struck as rebranding (TODO.md). 15 new own-design ops; 1408 → 1423, AI-only 1138 → 1153, V1 stays 42. No scene layout change. Measured in `tests/test_v7_materialdomain.py`. See the v7 slice 13 section in `TODO.md`.

Video sequencer + grease pencil domains (v7 slice 14, tenth audit-domain slice): the audit's video sequencer domain (32 real gaps) deepened over the existing strip timeline and grease pencil / 2D animation (28 gaps, new domain) filled with 16 native instruments, not Blender's tools — piecewise retiming with a solved linear speed-ramp transition the renderer honours, transition alpha/gain profile audit/solve, declared mask attach (binary compositing; feather declared, not rendered), strip picture transform sampled in compositing, render plan (aspect/letterbox/audio-grid/dangling refs, does not render), measured group shift refusing new same-channel overlaps, composed sequencer audit/repair; declared stroke records censused and geometry-measured (length/spacing/curvature/self-intersection/cap and fill area), breakdown synthesis by arc-length correspondence, Douglas-Peucker simplification with measured deviation, stroke repair (duplicates, clamps, small closed gaps; intersections named, not cut). Clipboard/playhead/mode-toggle/drawing-gesture/movie-codec candidates struck as rebranding or absent state (TODO.md). 16 new own-design ops; 1423 → 1439, AI-only 1153 → 1169, V1 stays 42. SeqState strokes member — layout change, clean rebuild. Measured in `tests/test_v7_seqdomain.py`. See the v7 slice 14 section in `TODO.md`.

Final domains (v7 slice 15, FINAL audit-domain slice): the audit's remaining new domains — sculpting (12 gaps), texture & vertex painting (8), text & scripting (26), extensions & add-ons (25), spreadsheet (4) — filled with 16 native instruments, not Blender's tools: cavity/convex masks declared from measured signed mean curvature (cotan Laplacian), mask extraction to a real new mesh, mask filtering, masked global mesh filtering (Taubin/Laplacian, volume change measured), pivot solving with rotation displacement measured, BVH acceleration audit verified ray-by-ray against brute force; declared paint layer (3-component attribute; Kilnz has no vertex colors, storage stated) with coverage audit, stencil projection and stroke solving; DSL script audit (unknown verbs named by line) and normalization with idempotence proved; capability manifest audit/repair against the live op surface (no storefront, nothing installed); attribute-table query with declared filter/sort/limit; composed final audit. Gesture/clipboard/editor-CRUD/storefront candidates struck as rebranding or absent state (TODO.md). 16 new own-design ops; 1439 → 1455, AI-only 1169 → 1185, V1 stays 42. No layout change, incremental deploy. Domain run slices 5–15 total +177 of the honest ~188 candidates. Measured in `tests/test_v7_finaldomain.py`. See the v7 slice 15 section in `TODO.md`.

Cloth self-collision (v8 slice 1, real solver): cloth_self_collision_report measures nonadjacent (graph distance > 2) vertex-vertex and vertex-triangle proximity against separation = 2*thickness (declared thickness model; hash-grid broad phase, sorted deterministic order), naming violating pairs, max penetration and the worst pair; cloth_self_collision_resolve separates layers by Gauss-Seidel position-based projection with pins, edge-length, ground and collider constraints, reporting before/after penetration and convergence honestly. cloth_drape_run projects self-collision inside its iterations by default (self_collision=false opts out), and cloth_gate/cloth_audit/cloth_quality_report/cloth_repair_pass carry the same measure (self_interpenetration finding). Proximity model, not continuous collision detection — a layer that tunneled fully through another is measured by current proximity, not path. 2 new own-design ops; 1455 → 1457, AI-only 1185 → 1187, V1 stays 42. No layout change, incremental deploy. Measured in `tests/test_v8_cloth_self.py`. See the v8 slice 1 section in `TODO.md`.

Vegetation feedback (v8 slice 2, real solver): vegetation_light_report raycasts measured visible-sky fraction per alive terminal (cosine-weighted golden-spiral hemisphere vs real scene triangles, own plant's nodes excluded, other plants and all geometry block, main blocker named) plus measured crowding distance to the nearest other-plant branch segment; vegetation_growth_step/vegetation_grove_growth_step elongate terminals by species height-curve base (declared terminal share 0.35) * light_factor (measured sky vs declared species shade_tolerance) * space_factor (measured crowding over declared/auto crowding radius), bend toward the mean unblocked-ray direction (phototropism, declared strength, measured bend reported), suppress terminals below declared shade/crowding thresholds by name and dominant reason with declared leaf loss, recompute leaf counts from new length * measured sky; grove steps measure every plant before moving any (fair competition), nodes synced after each step so the next step raycasts current geometry. Identical oak under a blocker box: mean sky 0.029 vs 1.0 open, 0/125 extensions vs 125/125 over 5 steps, height 12.855 flat vs 12.855 -> 13.598, leaves 12,095 -> 392 vs -> 15,928; crowded pair at 1 m all 75 terminal-steps suppressed by crowding vs spaced pair 0 suppressed, extension 13.389. Declared species response to measured occlusion — not a botanical simulation. 3 new own-design ops; 1457 -> 1460, AI-only 1187 -> 1190, V1 stays 42. No layout change (SpeciesDef is a stated-constant table), incremental deploy. Measured in `tests/test_v8_vegetation_feedback.py`. See the v8 slice 2 section in `TODO.md`.

Transmission optics (v8 slice 3, real solver): optics_trace_report traces one declared ray through every transmissive interface in the scene — medium stack for nested/overlapping bodies (enter/exit by surface facing, stack top is the current medium), Snell refraction at real triangle interfaces, exact unpolarized Fresnel per interface, Beer-Lambert over the measured segment path in each medium, TIR reflecting and continuing (bounded max_bounces 1..64), opaque stops and escape to background named, deviation/lateral shift measured; optics_deviation_report sweeps declared incidence angles at a target with analytic parallel-slab comparison where it applies and max measured-vs-analytic error; optics_focus_report sends a deterministic parallel grid bundle through a target and fits the escaped exit rays' least-squares focal point with focal-plane spread vs entry spread and concentration ratio (parallel exit rays named, no focal point invented). Geometric optics only: no dispersion, no polarization beyond unpolarized Fresnel, no roughness scatter in the trace, faceted triangles, closed meshes for the medium stack (open sheet = single thin interface). 3 new own-design ops; 1460 -> 1463, AI-only 1190 -> 1193, V1 stays 42. No layout change, incremental deploy. Measured in `tests/test_v8_transmission_optics.py`. See the v8 slice 3 section in `TODO.md`.

Rigging round 2 (v8 slice 5, audit domain): the re-audit's 23 remaining rigging candidates inspected in order against the v7 slice 5 surface; inverse-correction (no offset state on Kilnz constraints), IK add/clear (no IK constraint object), motion-path calculate/update/clear (no stored path state), stretchto/limitdistance reset (no such constraint types) and constraint/pose copy-paste-clear + bone-collection CRUD (struck in v7, stays struck) recorded in TODO.md. 16 native instruments deepen the territory: constraint_residual_report (real evaluator on a copy, driven-channel error before/after — weight-0 constraint leaves its full 0.588 residual, named), constraint_influence_report (each constraint alone, inert named by reason), constraint_dependency_audit (feedback/mutual/cycle paths named), constraint_bake_pass (bake onto pose, remove, removal drift 0 measured), rest_bind_audit/repair (inv_bind vs inverse(rest), palette vs identity; bind_mesh leaves joint_positions empty, measured and filled; rest move after bind stales all 19 joints at 0.1 deviation, repair to ~0), ik_solve_verify (real solver on a copy, tip error 1.4e-7, segment deviation 0, scene unposed), bone_axis_report (worst alignment 8.97° LowerLeg.L), bone_hierarchy_report (19 bones, 1 root, depth 6), pose_symmetry_report/repair (planted 40° asymmetry to ~0), bone_motion_census (total path 3.8 over 19 bones), pose_range_report, control_rig_audit (orphan named), bone_stretch_repair, rig_round2_audit. 16 new own-design ops; 1466 → 1482, AI-only 1196 → 1212, V1 stays 42. No layout change, incremental deploy. Measured in `tests/test_v8_rigging2.py`. See the v8 slice 5 section in `TODO.md`.

Objects & transforms round 2 (v8 slice 6, audit domain): the re-audit's 15 remaining strong+possible candidates inspected against the v7 slice 9 surface; collection exporter/importer add/remove, ocean_bake, curves hair/random add, paths_update_visible, shaderfx add/copy/remove, subdivision_set, collection holdout clear and forcefield toggle struck as CRUD/toggles/gestures or other domains' state, recorded in TODO.md. 15 native instruments: object_type_census_report, transform_inheritance_report (inherited mirror/shear with source named), object_dependency_report (dangling + orphan clip/driver/constraint refs), pivot_orientation_report (PCA principal axis vs pivot axes), object_proximity_report (nearest AABB gap, isolated named), object_alignment_audit (eigen collinear/coplanar + spacing CV), export_manifest_report (unique meshes/materials/textures, stated payload estimate, readiness issues), light_probe_coverage_report (declared probes, stated inverse-square/cone falloff), instance_realize_solve (shared meshes to single-user, bounds deviation 0), object_scale_bake_solve (scale into geometry, shared refused), transform_reset_solve (dry-run displacement measured), object_grid_snap_solve, object_copy_transform_solve, object_round2_audit, object_round2_repair_pass (realize + near-grid snap + optional scale bake). 15 new own-design ops; 1482 → 1497, AI-only 1212 → 1227, V1 stays 42. No layout change, incremental deploy. Measured in `tests/test_v8_objects2.py`. See the v8 slice 6 section in `TODO.md`.

Curves/text/metaballs round 2 (v8 slice 7, audit domain): the re-audit's 14 remaining strong+possible candidates inspected against the v7 slice 8 surface (16 ops) and v8 slice 4 loft/tube; convert_to/from_particle_system (groom owns strands), add_bezier/pen/curve.pen (drawing gestures), spline_type_set (NURBS continuity measured), lattice.make_regular (no lattice object; parameterization/resample own uniformity), curve.delete/curves.delete (selection CRUD), curves.sculptmode_toggle (modal UI) and curve.radius_set (no per-point radius storage; tube audit/sweep own radius safety) struck, recorded in TODO.md; make_segment/tilt_clear deepen as curve_close_solve (own measured gap/seam, bad closes refused) and curve_frame_report (parallel-transport holonomy + declared-twist closure mismatch, no stored tilt). 14 native instruments: curve_torsion_report (discrete torsion/planarity), curve_proximity_report (min + Hausdorff), curve_frame_report, text_wrap_report (greedy wrap measured per line, over-wide word named), text_depth_solve (depth for declared volume, rebuild-verified), metaball_surface_report (gradient-corrected area/sphericity), metaball_carve_report (negative-ball carved volume/components), cloud_transmittance_report (ray tau, exp(-tau)), curve_split_solve, curve_simplify_solve (Douglas-Peucker, deviation measured), curve_close_solve, metaball_centroid_solve, curve_round2_audit, curve_round2_repair_pass (close small gaps in place; declared-tau cloud scale only). 14 new own-design ops; 1497 → 1511, AI-only 1227 → 1241, V1 stays 42. No layout change, incremental deploy. Measured in `tests/test_v8_curves2.py`. See the v8 slice 7 section in `TODO.md`.
Animation + node graphs round 2 (v8 slice 8, audit domain): the re-audit's animation (6) and node-graphs (6) remainders inspected against the v7 slice 10/11 surfaces; simulation/repeat/closure zone placement, add_collection/add_zone/read_viewlayers, channels_ungroup, fmodifier_copy, sound_to_samples and actionclip_add struck as editor verbs or absent state, recorded in TODO.md. 15 native instruments: clip_bake_deviation_report/clip_adaptive_bake_solve (bake fidelity judged and solved to a declared tolerance), clip_reference_audit/clip_reference_replace_solve (clip users judged and swapped with counts), track_overshoot_report (bezier/ease segments named), nla_blend_sample_report (per-frame influences + blended values), driver_sensitivity_report (central-difference gain, clamp saturation, dead named), clip_time_reverse_solve (mirrored tangents/eases, step holds inserted, deviation measured), graph_output_sensitivity_report (exposed-param perturbation, inert named), graph_equivalence_report/graph_determinism_report (evaluated-copy deviation and hash identity), graph_scene_reference_audit (missing scene_mesh/group/texture targets), graph_instance_census_report (group usage/depth/recursion), shader_equivalence_report/shader_sensitivity_report. 15 new own-design ops; 1511 → 1526, AI-only 1241 → 1256, V1 stays 42. No layout change, incremental deploy. Measured in `tests/test_v8_animnodes2.py`. See the v8 slice 8 section in `TODO.md`.

Physics/caches + mesh round 2 (v8 slice 9, audit domain): the re-audit's physics/cache and mesh remainders inspected against the v7 slice 6/7 surfaces; dpaint/ptcache/fluid bake-free-add-remove-toggle verbs, primitive/triangulate/remove-doubles verbs, knife/rip/circularize gestures, colors_reverse/splitnormals/tris-to-quads as verbs struck as rebranding, already-owned, modal gestures or absent state (fluid guides/noise, dynamic-paint output layers), recorded in TODO.md. 16 native instruments: sim_cache_coverage_report (declared-expectation completeness + gaps), sim_cache_storage_estimate (measured projection, stated delta model), sim_cache_determinism_report (two bakes on scene copies, hash identity, scene untouched), sim_cache_temporal_report (interval RMS/jump/energy slope/settling), fluid_stage_audit (data/mesh/guides-absent/noise-proxy/cache stages), dynamic_paint_audit (gamut/gradient/seam), physics_round2_audit (duplicate/stale/gap/jump + invalidation plan, reclaimable bytes), rigidbody_keyframe_bake_solve (per-piece location tracks, deviation measured), mesh_corner_colour_audit (reversal deviation), mesh_split_normal_audit/mesh_split_normal_repair_solve (author/replace/clear/renormalize, before/after), mesh_knife_projection_audit (crossings, no cut), mesh_rip_seam_audit, mesh_duplicate_vertex_audit (weld safety judged before welding), mesh_circularize_deviation_report, mesh_round2_audit. 16 new own-design ops; 1526 → 1542, AI-only 1256 → 1272, V1 stays 42. No layout change, incremental deploy. Measured in `tests/test_v8_physmesh2.py`. See the v8 slice 9 section in `TODO.md`.

Tracking/masking + materials/rendering round 2 (v8 slice 10, audit domain): the re-audit's tracking/masking and materials/textures/rendering remainders inspected against the v7 slice 12/13 surfaces; bundles_to_mesh, mask.new/primitive_square_add, stabilize_2d_add/remove, mask.delete, add_marker, material.copy/paste/new, texture.new, image.project_apply/edit struck as create/CRUD/toggle/gesture/clipboard/external-editor verbs or already-owned territory, recorded in TODO.md. 16 native instruments: track_velocity_report (speed/accel peaks), track_gap_report (gap runs, longest named), track_drift_report (constant-velocity fit residuals vs declared tol), track_pair_report (distance stats, closest frame, approach rate), mask_overlap_report (declared-grid IoU beside exact areas), mask_point_report (signed edge distance), stabilization_solve (cumulative common-mode correction into a new record, jitter before/after), mask_simplify_solve (Douglas-Peucker, area deviation measured), material_palette_report (nearest/duplicate colours), material_slot_report (slot usage, dangling named), texture_mipmap_report (box-filter chain, mean/energy drift), texture_contrast_report (percentiles, RMS/Michelson, stops, entropy), render_cost_report (stated-model cost, drivers named), texture_blur_solve/texture_levels_solve (new named textures, before/after statistics), material_blend_synthesize (declared t, parameters measured). 16 new own-design ops; 1542 → 1558, AI-only 1272 → 1288, V1 stays 42. No layout change, incremental deploy. Measured in `tests/test_v8_trackmat2.py`. See the v8 slice 10 section in `TODO.md`.

Sequencer/grease-pencil round 2 + hair/grooming (v8 slice 11, audit domain): deepens v7 slice 14 seq/stroke and v5 slice 14 groom fields without resurrecting struck verbs; rendersize/caps/bake deepen as measured solves, particle dupliob_copy/refresh/remove, edited_clear and particle_system_remove_all struck (no particle-instance or edit-history state to audit), recorded in TODO.md. Hair instruments stand on real strand nodes by declared prefix (Dec 16 sculptor findings). 16 native instruments: seq_frame_stack_report (per-frame layer stack, composite alpha), seq_channel_load_report (utilization/gaps/overlaps), seq_audio_mix_report (peak gain bound, clip-risk frames), seq_gap_fill_solve (extend/pull measured), seq_rendersize_solve (config from image texture, distortion 1), stroke_layer_timing_report (exposure sheet holds), stroke_pressure_profile_report (arc-weighted thirds/taper), stroke_cap_solve (cap area delta), stroke_bake_transform_solve (declared transform into a stroke record), strand_census_report, strand_material_audit (duplicate params, reclaimable), strand_material_share_solve, hair_card_readiness_report (stated criteria, blockers counted), hair_card_material_solve (shared alpha-mask material, texture never invented), strand_density_report (root spacing/density), strand_detach_solve (batch world-preserved detach, shear refused all-or-nothing). 16 new own-design ops; 1558 → 1574, AI-only 1288 → 1304, V1 stays 42. No layout change, incremental deploy. Measured in `tests/test_v8_seqgp2.py`. See the v8 slice 11 section in `TODO.md`.

Remainder domains (v8 slice 12, audit domain): re-audit remainders outside v8 slices 5-11 (UV, sculpting, painting, spreadsheet, text & scripting, extensions, asset library, audio, file/scene) inspected against v7 slice 15; sculpt.optimize/set_persistent_base, paint.add_simple_uvs, paintcurve.new, extensions.package_* mark/show/obsolete, text.convert_whitespace, file.unpack_all/item, asset.tag_add/remove + assign_action, sound.bake_animation/unpack, uv.cylinder/cube/smart_project + uv.reset + uv.custom_region_set, scene.freestyle_linestyle_new struck as absent stored state, create/CRUD/toggle/storefront verbs, or already-owned measured territory, recorded in TODO.md. 16 native instruments: uv_projection_deviation_report (stated ideal projections), uv_region_fit_solve (affine region fit, aspect preserved), sculpt_base_drift_report (declared base displacement/volume/area), sculpt_symmetry_report/sculpt_symmetry_solve (exact mirrored matching, averaged pairs), paint_palette_report (distinct/entropy/nearest pair), paint_quantize_solve (levels, colour error), paint_layer_blend_solve (declared t), attribute_column_stats_report (per-component stats, stale/nonfinite named), attribute_outlier_report (Tukey/zscore fences), attribute_clamp_solve (declared range + fill), script_dependency_report (verb census vs live surface, nothing executed), capability_manifest_diff_report (ops/permissions diff, escalation + downgrade named), asset_tag_audit (declared tags vs live names, collisions), audio_frame_cache_report (per-frame peak/sum, clip frames), remainder_domain_audit (UV/layer/audio/embedded-texture census). 16 new own-design ops; 1574 → 1590, AI-only 1304 → 1320, V1 stays 42. No layout change, incremental deploy. Measured in `tests/test_v8_remainder.py`. See the v8 slice 12 section in `TODO.md`.

Capstone (v8 slice 13, Dec 16, 2026): v8 complete at **1590 ops, AI-only 1320** (+135 from v7: solvers +11, domain rounds +124, no padding). No capstone ops — none stood beyond existing verification instruments. Full sweep: build 0 warnings, op sync 1590, vision V1 42, doc sync 1320/1590, P16 8/8, verify_usage 836 steps 0 failures, pytest 1937 passed + 8 skipped, surface 602/147. Blender re-audit (`blender-gap-reaudit-v8.md` in goal files): real gaps 645 -> 537 -> **487**, equivalent 147, partial 1078, UI-only 786; Blender enumeration reused from Dec 15 (binary absent, stated), classifier validated exactly vs v7 re-audit. All 147 v7 candidates inspected in slices 5-12, struck recorded in TODO.md; remainder is solver depth, not another candidate pass. PyPI/Stripe timing still Jesse's.

Hair cards (v9 slice 1, depth run, Jesse approved start Dec 17, 2026): generation + alpha rendering deepening v8 slice 11 readiness/material. 3 native instruments: hair_card_generate_solve (declared guides -> tapered strips in one mesh node, count/area/width/taper measured, u-across/v-root-to-tip UVs), hair_card_uv_report (v-flow alignment, seam phase), hair_card_render_verify (coverage + transparent gaps counted in isolated renders vs forced-opaque footprint). Software renderer samples texture alpha now (mask discard sorting-free, blend composite scene-order stated); texture_create colours accept RGBA. Limits: flat strips, declared facing, no billboarding/per-strand shadow, path tracer alpha discard not yet. 3 new own-design ops; 1590 → 1593, AI-only 1320 → 1323, V1 stays 42. No layout change, incremental deploy. Measured in `tests/test_v9_haircards.py`. See the v9 slice 1 section in `TODO.md`.

Strand density cost (v9 slice 2, depth run, Jesse approved v9 Dec 17, 2026): batching + shared geometry deepening v8 slice 11 strand-node instruments and v9 slice 1 cards. 3 native instruments: strand_batch_solve (strand nodes merged into ONE mesh node, world transforms baked, geometry equivalence measured before/after — vertices/triangles/area/signed volume/world bbox; per-strand colour as the strand_color vertex attribute layer, stored data under one shared material, strand_index names the source ordinal; remove_sources deletes strand nodes, orphaned meshes/materials stay; materials vs budget), strand_cost_report (node-traversal vs geometry-traversal timed separately over repeats, labelled linear extrapolation curve to 350/1,000 strands batched vs unbatched, draw-call proxy, materials vs budget), strand_lod_solve (keep_fraction = clamp((reference_distance/distance)^2, min_keep, 1) unless declared, evenly spaced root stride merged into one batch node, silhouette deviation named as measured bbox/footprint change + dropped-root gap). Limits: batch strands share the shared material's non-albedo parameters (divergence refuses by name unless a shared material is named to override); per-strand edit after batching is a re-batch; Kilnz has no vertex colours, so strand_color is stored/serialized data, not shading; cost curve beyond the measured count is stated linear extrapolation; LOD silhouette is a geometric proxy, not a render; skinned/shape-key/modifier/LOD strand meshes refuse. 3 new own-design ops; 1593 → 1596, AI-only 1323 → 1326, V1 stays 42. No layout change, incremental deploy. Measured in `tests/test_v9_strandcost.py`. See the v9 slice 2 section in `TODO.md`.

Loft repair + tube-sweep (v8 slice 4, real solver, #579/#580): nurbs_circle_curve rotated centre+offset, moving the centre itself (x/y lofts collapsed coplanar) — fixed to rotate the offset then add the centre; nurbs_circle reports measured_center/center_error and loft reports measured profile_centers/max_off_axis_offset/max_twist_deg/max_profile_deviation (an offset profile bends the loft; volume alone cannot show it, Cavalieri). loft_audit_report measures deviation through declared profiles, correspondence twist, orientation, tessellation self-intersection, defects named; loft_repair_pass repairs twisted/reversed correspondence by geometry-preserving cyclic shift/reversal (distorting/incompatible candidates rejected, measured) building surface+solid+node, scene untouched on refusal; tube_sweep_solve sweeps a capped constant/tapered tube at arc-length stations with parallel-transport frames, measured radius/residual frame twist/closure holonomy, volume/area vs analytic (exact constant-radius Weyl; tapered-curved stated approximation), radius >= min radius of curvature refused unless allowed. 3 new own-design ops; 1463 -> 1466, AI-only 1193 -> 1196, V1 stays 42. No layout change, incremental deploy. Measured in `tests/test_v8_loft_tube.py`. See the v8 slice 4 section in `TODO.md`.

Daylight raycast (v7 slice 1, real solvers): daylight stops being a stated proxy — `daylight_report` (renamed from `daylight_proxy_report`) multiplies glazed/floor ratio by a raycast visible-sky fraction per opening (cosine-weighted hemisphere vs real scene triangles, own shell excluded, main blocker named in `sky_visibility_report`); `direct_sun_report` raycasts sun occlusion every 15 solar minutes; `sun_path_report` states the astronomical model (declination + hour angle, solar time). Ventilation remains a labelled proxy. 3 new own-design ops; 1270 → 1273, AI-only 1000 → 1003, V1 stays 42. No Scene layout change. Measured in `tests/test_v7_daylight.py`. See the v7 slice 1 section in `TODO.md`.

Delivery & accessibility (v6 slice 10, the last mile): platform budgets over a stated byte model, manifest checksum currency, licence/attribution obligations, filesystem-safe names, scale plausibility, alt-text coverage, colour-vision confusability, WCAG contrast and motion flash proxy, with repairs carrying before/after numbers. 44 new own-design ops; 1226 → 1270, AI-only 956 → 1000, V1 no-verb count stays 42. Measured in `tests/test_v6_delivery.py`. See the v6 slice 10 section in `TODO.md`.

Quality capstone (v6 slice 9): golden-model regression —
measured whole-model metrics pinned as a baseline with
per-metric tolerances (declared baselines from other releases
accepted, unknown metrics refuse by name), drift named metric
by metric with severity, waivers with required reasons and
tick expiry, metric budgets, recorded quality runs with
trend/regression against prior runs and the pin, cross-family
rollup/coverage, staleness/outlier/consistency/evidence
reports, release-readiness verdicts with named blockers,
audit/gate and hygiene repairs with before/after numbers.
Score is a stated weighted formula, not a perceptual
judgement; bbox applies translation+scale, not rotation. 34
new own-design ops; 1192 → 1226, AI-only 922 → 956, V1
no-verb count stays 42. Measured in
`tests/test_v6_capstone.py`. See the v6 slice 9 section in
`TODO.md`.

Agent collaboration round 2 (v6 slice 8): task decomposition
with dependencies/scope/priority/effort, work claiming under
expiring leases (logical tick; scope conflicts and unmet
dependencies refuse by name), completion requiring evidence,
review verdicts between agents (self-review refuses,
request_changes reopens), handoff packages, weighted consensus
(latest vote per voter, two-thirds bar), dependency/critical-
path, claim-conflict, lease, workload, ownership, blocked,
schedule, coverage, stale and quality reports, audit/gate and
repair pass with before/after numbers. Declared state judged by
stated rules; no process scheduling or messaging claimed. 34 new
own-design ops; 1158 → 1192, AI-only 888 → 922, V1 no-verb
count stays 42. Scene layout changed (`teamwork`) — clean
rebuild on deploy. Measured in `tests/test_v6_crew.py`. See
the v6 slice 8 section in `TODO.md`.

Water & fluids surface (v6 slice 7): declared water bodies
(pond/lake/river/ocean/pool/waterfall/marsh, stated
wave/flow/foam/clarity/tide model) generated into a real
surface plane node plus foam patch nodes; waterline, wave
steepness vs breaking threshold, foam coverage vs expectation,
flow divergence measured from the analytic field, current,
splash ballistics, buoyancy, shoreline, clarity, tide vs bank,
volume and ripples measured, waterline/foam/flow repairs,
water_calm and repair pass with before/after numbers,
audit/gate. Analytic models only, no fluid simulation. 34 new
own-design ops; 1124 → 1158, AI-only 854 → 888, V1 no-verb
count stays 42. Scene layout changed (`water_bodies`) — clean
rebuild on deploy. Measured in `tests/test_v6_water.py`. See
the v6 slice 7 section in `TODO.md`.

Architecture & hard-surface (v6 slice 6): declared buildings
(cottage/townhouse/warehouse/workshop/office_block/barn, stated
proportion/window-ratio/program model) generated from intent
into real slab/wall/roof/room/opening/module box nodes;
intent, proportions, floor plan, room program, circulation,
egress, openings, daylight (raycast since v7 slice 1)/ventilation proxy, structural
grid, facade rhythm, interior/exterior consistency and
modular-kit snap measured, proportion/circulation/opening/
facade-rhythm repairs and kit apply with before/after numbers,
audit/gate/repair pass. 34 new own-design ops; 1090 → 1124,
AI-only 820 → 854, V1 no-verb count stays 42. Scene layout
changed (`architecture_buildings`) — clean rebuild on deploy.
Measured in `tests/test_v6_architecture.py`. See the v6 slice 6
section in `TODO.md`.

Vegetation & organic growth (v6 slice 5): declared species
plants (oak/pine/birch/willow/palm/cactus/shrub/vine, stated
branch-angle/phyllotaxis/water-need/height-curve/biome model)
grown by seeded recursion into real branch/root/leaf-cluster
nodes; branch-angle and phyllotaxis deviation graded against the
species, canopy/root:shoot balance, seasonal leaf fraction,
wilt from moisture vs water need, per-plant biome fit, spacing
and light competition measured, prune/angle/phyllotaxis/thin/
root/transplant/tend repairs with before/after numbers, spaced
grove planting with biome-impossible groves refused, audit/gate/
repair pass. 34 new own-design ops; 1056 → 1090, AI-only
786 → 820, V1 no-verb count stays 42. Scene layout changed
(`vegetation_plants`) — clean rebuild on deploy. Measured in
`tests/test_v6_vegetation.py`. See the v6 slice 5 section in
`TODO.md`.

Destruction & dynamics quality (v6 slice 4): declared material
bodies (glass/ceramic/ice/stone/concrete/wood/metal, stated
toughness/density/cell-spread model) bound to target nodes,
seeded fracture cells (real shard meshes since v7 slice 2)
graded against the material, damage events
dropping integrity by energy over capacity with nearest cells
cracked/detached, shard debris nodes with volume-conservation
audit and ballistic settle, support load graph with unsupported
bodies named, collapse sequencing (supporters first) with
violations named and prediction by integrity minus load stress,
collapse_step, fracture repair/reset/repair pass with
before/after numbers, audit/gate. 34 new own-design ops;
1022 → 1056, AI-only 752 → 786, V1 no-verb count stays 42.
Scene layout changed (`destruction_bodies`) — clean rebuild on
deploy. Measured in `tests/test_v6_destruction.py`. See the v6
slice 4 section in `TODO.md`.

v5 slice 10 (verification round 2 + deformation quality) is
built on branch `kilnz-v5-slice10-deform` (base `22ab8b3`):
deep verification (per-bone influence, curve continuity/overshoot,
material energy conservation, mesh mass/inertia), deformation
measurement (posed-vs-rest volume/area/stretch, candy-wrapper
twist sections, pose stress test), skin weight audit/repair/
smooth/prune/transfer/mirror, correctives with gain searched
against measured volume. 28 new own-design ops; 752 → 780,
AI-only 482 → 510, V1 no-verb count stays 42. Measured in
`tests/test_v5_deform.py`. See the v5 slice 10 section in
`TODO.md`.

v5 slice 11 (manufacture / CAM) is built on branch
`kilnz-v5-slice11-cam` (base `d76bba3`): printer profiles
(fdm_0.4/fdm_0.6/fdm_0.25/resin, unit_mm conversion) driving
printability evidence per part, orientation search over 24 axis
rotations, support plan/generate/remove, layer slicing as data,
tolerance fit/repair, material/time estimates with stated models,
wall thicken/split/scale-to-fit/nest/drain-hole/repair pass with
before/after numbers. 28 new own-design ops; 780 → 808, AI-only
510 → 538, V1 no-verb count stays 42. Measured in
`tests/test_v5_cam.py`. See the v5 slice 11 section in `TODO.md`.

v5 slice 12 (interop verification + scene/lighting intelligence)
is built on branch `kilnz-v5-slice12-interop` (base `26ea563`):
measured round-trip loss per field (glb/fbx/obj, unnamed loss is
the failure bar), godot/blender/unreal engine profiles,
composition/focal/sight-line/scale measurement, lighting
coverage/contrast/shadow/score, three-point rig + design pass,
camera framing + shot-list checks, scene audit/gate/repair pass.
28 new own-design ops; 808 → 836, AI-only 538 → 566, V1 no-verb
count stays 42. Measured in `tests/test_v5_stage.py`. See the v5
slice 12 section in `TODO.md`.

v5 slice 13 (neural depth) is built on branch
`kilnz-v5-slice13-neural` (base `3440d93`): structured briefs
compiled deterministically and measured against produced images,
directed generation + variation sets through the real CPU backend
with named refusals propagated, classical style/inpaint repairs
labelled honestly, provenance/repro/audit, neural gate with
quarantine. 28 new own-design ops; 836 → 864, AI-only 566 → 594,
V1 no-verb count stays 42. GenPipeState gained neural_briefs/
neural_sets/neural_gates JSON fields — clean rebuild on deploy.
Measured in `tests/test_v5_neuraldepth.py`. See the v5 slice 13
section in `TODO.md`.

v5 slice 14 (hair, fur & grooming intelligence) is built on
branch `kilnz-v5-slice14-groom` (base `e5d55de`): groom fields
bind hair direction/length/density to parts (presets short/long
coat, mane, crest, feather fringe, undercoat), coverage/flow/
density-variance/bald-spot/direction-break measurement with named
defects, matted/wet/wind states as measured parameters, shell/fin
fur bake with silhouette softness vs smooth control, repairs with
before/after numbers. 28 new own-design ops; 864 → 892, AI-only
594 → 622, V1 no-verb count stays 42. Scene gained groom_fields —
clean rebuild on deploy. Measured in `tests/test_v5_groom.py`.
See the v5 slice 14 section in `TODO.md`.

v5 slice 15 (cloth & soft-body quality) is built on branch
`kilnz-v5-slice15-cloth` (base `6af0f77`): declared
cloth/soft/membrane bodies with rest-shape snapshots and presets,
stretch/shear/wrinkle measurement against rest, PBD drape on the
real mesh with convergence residual and named non-convergence
refusal, soft-body volume preservation, collision
clearance/repair with interpenetrating vertices named, membrane
tension/flutter scoring, gate/audit/repair with before/after
numbers. 28 new own-design ops; 892 → 920, AI-only 622 → 650,
V1 no-verb count stays 42. Scene gained cloth_bodies — clean
rebuild on deploy. Measured in `tests/test_v5_cloth.py`. See the
v5 slice 15 section in `TODO.md`.

**v6.0.0 (Dec 14, 2026, Jesse: "Bump version to 6 and lets plan
1-10"):** v5 complete — 15 slices, 920 ops, AI-only 650/1,000.
Version 6.0.0 in pyproject/`__init__.py`/engine `kEngineVersion`
(ping/initialize `engine_version`)/features.json; no new ops in
the bump. v6 slices 1-10 planned: animation depth,
environment/world, audio-reactive/performance,
destruction/dynamics quality, vegetation/organic growth,
architecture/hard-surface, water/fluids surface, agent
collaboration round 2, quality capstone, last mile to 1,000
(honest shortfall reported short). Publish day and marketplace
timing remain Jesse's calls. See the v6 section in `TODO.md`.

v6 slice 1 (animation depth) is built on branch
`kilnz-v6-slice1-anim` (base `553cf23`): motion quality measured
from sampled world positions — spacing evenness (metronome timing
named), arcs, velocity/acceleration/jerk, anticipation and
follow-through ratios measured and authored, foot contact intervals
and world-space slide with pinning repair, loop seams in position
and velocity with blend repair, timing charts/holds/retime, L/R
phase lag, retarget fidelity scored against source, smooth/arc/
spacing repairs, key reduction, sampled bake, mirror clip,
audit/gate/repair pass with before/after numbers. 34 new
own-design ops; 920 → 954, AI-only 650 → 684, V1 no-verb count
stays 42. No scene layout change (ops read/edit clips directly) —
incremental rebuild on deploy. Measured in
`tests/test_v6_motion.py`. See the v6 slice 1 section in `TODO.md`.

v6 slice 2 (environment & world building) is built on branch
`kilnz-v6-slice2-world` (base `d517fd5`): real heightfield terrain
from declared seed/feature/amplitude/roughness with slope,
elevation, thermal-erosion susceptibility and D8 drainage measured,
and erode/smooth/flatten/raise reshaping; rule-bound scatter
(slope/height/moisture-proxy/spacing/clustering) that never forces
a violation to reach count, graded on live geometry with violators
named; biome consistency (species/palette/density) with repair;
A* paths under a grade limit measured on the built ribbon;
landmarks, composition, sight lines, scale variance; preset
worlds, audit/gate/repair pass with before/after numbers. 34 new
own-design ops; 954 → 988, AI-only 684 → 718, V1 no-verb count
stays 42. No scene layout change (terrain/scatter/path/landmark
are ordinary mesh nodes) — incremental rebuild on deploy. Measured
in `tests/test_v6_world.py`. See the v6 slice 2 section in
`TODO.md`.

Audio-reactive & performance (v6 slice 3): declared phoneme/beat/
envelope/dialogue tracks as scene data (no transcription claimed),
real WAV RMS-envelope/onset analysis with named format refusals,
14-viseme shape keys + lip-sync bake/offset measurement/repair,
beat alignment with off-beat accents named and snapped, expression
presets graded for asymmetry/readability/conflict with repairs,
dialogue timing/overlap/reaction latency, envelope-driven motion
with measured correlation, audit/gate/repair pass. 34 new
own-design ops; 988 → 1022, AI-only 718 → 752, V1 no-verb count
stays 42. Scene layout changed (`audio_tracks`) — clean rebuild
on deploy. Measured in `tests/test_v6_audio.py`. See the v6
slice 3 section in `TODO.md`.

### S5 — QA, Release & Program (project + QA)
**Owns:** `mem20kilnz/tests/*`, `TODO.md`, `CONFWORK.md`, `failures.md`, `roadmaps/kilnz.json`,
`PROPOSAL.md`, `DESIGN-1.5.md`, `VISION.md`, `SPEC-STAGES-GATES-OBJECTIVES.md`,
`tests/check_vision_gates.py`, `tests/check_doc_sync.py`.
**Mandate:** the roadmap is the plan of record; `TODO.md` is the checkable evidence list; nothing
ships on an unverified claim.
**Hard gates:** full pytest suite green against the real binary; every `[x]` in `TODO.md` backed
by a reproducible command; `CONFORMANCE.md` contains verified facts only; `failures.md` records
rejected approaches with the measurement that rejected them; phase status in `roadmaps/kilnz.json`
updated in the same change that closes a phase.

### S0 — Governor (program lead)
Held by **Super Agent**. Not a sixth engineering seat — it is the decision function.
**Powers:** assign and reassign seats; set the active phase; call a stop on any change that
breaks a hard gate; declare a phase closed; open and close gaps.
**Duties:** keep the critical path moving (P0 verify → P1 close dead declarations + glTF/GLB
importer → P7 solid/CAD kernel → P9 modifiers + op algebra → P11 render). The 255 AI-native
features are explicitly **not** on the critical path and must not be allowed to jump it.

---

## 3. Operating rules (no human gate)

1. **Branch, don't block.** Work lands on `kilnz/<seat>/<slug>`. `main` is protected by
   two-agent review: a change merges when a second seat signs off against the hard gates.
   No human approval is required or waited for.
2. **Evidence or it didn't happen.** Every claim in a PR body cites a command and its output.
   "Should work" is not a merge reason.
3. **Gate before merge.** `check_op_sync.py`, the pytest suite, and the determinism check run on
   every change that touches the kernel or the op surface.
4. **One dispatcher.** New capability enters through `apply_op` plus a DSL verb plus a doc line.
   Never a side door.
5. **Scope guard.** A change that edits anything outside §1's file set is rejected by default.
   Cross-subsystem needs go through the published interfaces in §4, not by editing the neighbour.
6. **Failures are assets.** A rejected approach is written to `failures.md` with the measurement
   that rejected it. The QEM-vs-clustering decision is the model: clustering lost 20–79% volume,
   so QEM became the default and the reason is recorded.
7. **Self-escalation, not human escalation.** A blocked seat raises it to S0. S0 either reassigns
   the seat, narrows the scope, or records the gap in `TODO.md` as an open item with a reason.
   Nothing waits on a person.
8. **No silent scope narrowing.** If only part of a phase can be delivered, the delivered part
   ships and the remainder is written down as open. Never present partial as complete.
9. **Docs update with the change (Jesse, Dec 8, 2026).** Every change
   that alters behaviour, ops, budgets, scope or status must update
   the `.md` files it touches — `README.md`, `TODO.md`,
   `docs/RPC.md`, and `PROPOSAL.md` / `TEAM.md` / `VISION.md` /
   `DESIGN-1.5.md` / `SPEC-STAGES-GATES-OBJECTIVES.md` where they
   apply — in the same PR as the change, not afterwards. S5 rejects
   a PR with stale docs. The mechanical check is
   `tests/check_doc_sync.py`: it fails if the live op count, the
   counts in `README.md` / `TEAM.md` / `pyproject.toml`, or the
   v1.5 decision records disagree, and if any of the v1.5 spec
   files is missing. Builders do not finish a build or a change
   until the docs for it are updated and the doc-sync gate is green.

---

## 4. Interfaces this team may rely on (and must not edit)

| Subsystem | Function used | Decision it makes |
|---|---|---|
| `memory_engine` | `memory.recall`, `memory.remember` | what the estate knows about an asset family |
| `mem20crewz` | `guardrails.Guards.check_clearance` | may this build rest on these facts |
| `mem20verify` | `linters.ALL_CHECKS` | is the emitted code structurally sound |
| `mem20dreamz` | `verdicts.fidelity_verdict`, `verdicts.divergence` | does the result still serve the brief |
| `mem20corez` | `mlp.CharMLP.perplexity` | how far the result sits from the corpus |
| `mem20cliz` | `build_envelope`, `split_json_flag` | the fleet's shared `--json` envelope |

`BuildGate.prepare()` runs before a build; `BuildGate.judge()` runs after it.
`report.shippable` is `True` only when every subsystem that was asked actually answered. A part
that ran and returned `ok: False` makes the report unshippable; a part that was never run is
marked `skipped`, never counted as a pass.

---

## 5. Cadence

- **Per change:** gates → PR → second-seat review → merge.
- **Per phase:** S5 updates `roadmaps/kilnz.json` status and `TODO.md` evidence in the same PR
  that closes it; S0 declares the phase closed.
- **Per cycle:** S0 picks the next phase from the critical path, assigns the lead seat, and the
  other seats pick up the gaps that phase exposes.

---

**#581 memory fix (Dec 12, 2026):** undo snapshots are structural
deltas (checkpoint every 64) in compressed CBOR with disk spill
past `KILNZ_SNAPSHOT_RAM_MB`; RSS linear in live scene size
(60-solid soak 219 MB vs OOM before 30). Journal payloads capped
at 64 KB with named truncation. Evidence in TODO.md #581 section
and `tests/test_fix581_memory.py`.

## 6. Definition of done for the product

An asset is shippable only if it is **within budget**, **structurally sound**, **faithful to its
brief** and **grounded in what the estate already knows**. That is the build gate, and it is the
only definition of done this team uses.
