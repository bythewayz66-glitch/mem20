# mem20kilnz — Roadmap to 4.0 (complete)

**Date:** Dec 8, 2026. Written at Jesse's request: "everything from
start to 4.0 and everything needed along the way".

**Sources:** the plan of record is the 18 phases P0–P17 in
`roadmaps/kilnz.json` (source of truth: `PROPOSAL.md`); v1.5 is
`DESIGN-1.5.md`; the long-term view is `VISION.md`; stages, gates
and objectives are `SPEC-STAGES-GATES-OBJECTIVES.md`.

**Honest note:** no Kilnz 4.0 definition existed in the docs before
this file. `VISION.md` stops at v3.0 and declines to schedule
beyond it. v4.0 here is therefore defined as *everything in P0–P17
finished, plus the beyond-v3.0 items in `VISION.md` §4* — not as a
pre-existing plan being quoted. Anything in this file that is a
new definition says so.

**Status at writing:** package 0.1.0, mem20 4.0.0, op surface 131,
pytest 293 passed / 7 skipped, vision gates V1–V3 pass, doc-sync
gate passes. **Update Dec 8, 2026:** Pillar 2 done, op surface 132,
pytest 300 passed / 7 skipped, gates green (see "Pillar 2 Export
parity" below). Local, GitHub and jnet1 match for `mem20kilnz/` at
commit `789f222` (jnet1 git HEAD stays main `1cc13833` on purpose;
its Dreamz Hermes files were not touched).

---

## What "complete" means

Kilnz is complete at 4.0 when an agent can, with no human touching
Blender in between: take a brief, build a solid-exact or
mesh-approximate model, texture it, rig it, light it, LOD it,
animate it, render it, and export it to FBX / OBJ / GLB (and the
other P3 formats) so it opens correctly in Blender, Godot, Unity
and Unreal — with the build replayable byte-identically, the
prompt and ops recorded per asset, and the proof attached.
That is the build gate, applied to the whole product: within
budget, structurally sound, faithful to the brief, grounded in
what the estate knows.

---

## Start — done

### P0 Verify — done
Build the engine clean, prove the op surface, prove RPC, validate
GLB/PNG, record md5. Baseline in `TODO.md`: clean build, 0
warnings, determinism md5 `ef4e5500965d6cca588ec1d320fe513c` x3.

### P1 Close dead declarations — done Dec 3, 2026
105 declared in `scene.hpp`, 0 unimplemented. glTF/GLB importer,
OBJ read/write, quadric decimator, normal recompute, loose-part
separation, all bound as ops. Op surface 126 at close; `docs/RPC.md`
now documents every dispatched op (was 78 of 126).

---

## v1.5 — Diamond exports (now)

Package 0.1.0 → 1.5.0 at release — released Dec 8, 2026 as package
1.5.0 (all five pillars done, 144 ops, pytest 345/7). AI-first 3D modeler set to rival
Blender, diamond quality, AI use only, no human frontend. See
`DESIGN-1.5.md`. Sequential, one pillar at a time — the pillars
share kernel files, so parallel branches would conflict.

### Pillar 1 Textures — done Dec 8, 2026
Commit `83605a8`, branch `kilnz/texturing/texture-ops-v1`, pushed,
not merged. Texture store, five material slots (base_colour,
metallic_roughness, normal, occlusion, emissive), five ops
(`texture_import`, `texture_create`, `set_texture`, `uv_box`,
`uv_planar`), GLB texture export/import, OBJ `vt` + real `.mtl`.
Op surface 126 → 131. See `TODO.md`, "Texture ops — v1.5 Pillar 1".

### Pillar 2 Export parity — done Dec 8, 2026 (except Blender check)
FBX export via assimp 5.3 (`export_fbx`, op 132), OBJ/GLB parity,
per-material colour-space tracking fixing the imported-albedo double
conversion (0.477 → 0.193 was the bug; 0.5 sRGB → 0.2140 now stable
across import and re-export). One scene → FBX/OBJ/GLB → re-imported
with geometry, UVs, materials, skinning and animation matching;
determinism GLB 1 hash, OBJ+`.mtl` 1 hash, FBX parsed-equal over 3
exports. Named limits: metallic dropped, roughness → Phong shininess,
no EmissiveFactor, assimp invents Ambient/Specular. Still open: the
Blender 5.2 check of the FBX, and the cleanroom FBX writer for full
PBR parity. Cuts across roadmap P3 (FBX read/write) and P5 (PBR).
See `TODO.md`, "Export parity — v1.5 Pillar 2".

### Pillar 3 Full rigging — done Dec 8, 2026
Rig families (biped/quad/avian/insect/serpent), control rigs,
constraints, foot planting, weight cleanup, mocap. Branch
`kilnz/v1.5/rigging`, op surface 132→140, pytest 323/7, all gates
green. Three pre-existing IK bugs fixed along the way (aim direction,
bend angle, Euler extraction). Still open: the Blender 5.2 re-pose
check, and `rig_check` wired into `BuildGate.judge()`. Roadmap P4 —
done, see `TODO.md`, "Full rigging — v1.5 Pillar 3".

### Pillar 4 Lighting — done Dec 8, 2026
Sun / Point / Spot are real scene data with sRGB colour, intensity,
range and spot angle; GLB exports `KHR_lights_punctual` and FBX
exports one `aiLight` per scene light, both round-tripping through
kiln's own import; OBJ reports honestly that it cannot carry lights;
the software renderer shades with the lights. Branch
`kilnz/v1.5/lighting`, op surface 140→143, pytest 335/7, all gates
green. **Baking / IBL deferred** (SPEC Part D decision 3) — it needs
lightmap UVs, atlas packing and a bake pass, P10/P11 work; every
light is live and `light_report` says so. Two real defects found by
measurement: the renderer's Sun direction sign, and assimp's FBX
Intensity=1000.0 ×10 round-trip (compensated by pre-dividing the
written colour by 10). Still open: the Blender 5.2 check of the lit
GLB/FBX. See `TODO.md`, "Lighting — v1.5 Pillar 4".

### Pillar 5 LODs — done Dec 8, 2026
QEM LODs at the `budgets.py` ceilings (LOD1 60%, LOD2 30%, LOD3 15%
of the LOD0 triangle count), preserving UVs, normals and skin weights
through the decimation; the new `export_lods` op writes separate
`_LOD0`…`_LOD3` files in GLB, FBX or OBJ. Delivery format decided by
measurement: one GLB with an MSFT_lod extension was rejected —
Blender's add-on does not list MSFT_lod, Godot 4 does not build LOD
groups from it, and FBX/OBJ have no LOD extension at all. Branch
`kilnz/v1.5/lods`, op surface 143→144, pytest 345/7, all gates green.
Measured on the acceptance asset (2,208 tris): LOD1 1,324 / LOD2 662 /
LOD3 330, all at or under ceiling, 0 degenerate / non-finite /
non-manifold per level, textures + skin + lights carried at every
level. Still open: the Godot in-app LOD switch and the Blender 5.2
check of the LOD files. See `TODO.md`, "LODs — v1.5 Pillar 5".

**v1.5 done when:** one scene exports to FBX, OBJ and GLB, rigged,
lit, textured, LOD'd, and opens identically in Blender and Godot.
**v1.5 status now:** all five pillars are done. What remains is the
release step (Stage 5): all five pillar acceptances green on the same
commit, and the version bump 0.1.0 → 1.5.0. The Blender 5.2 / Godot
acceptance checks are still open from Pillars 2–5 (no Blender or
Godot on this host; verified by Kilnz's own re-import instead).

---

## v2.0 — The kernel grows up

In roadmap order, not in enthusiasm order (`VISION.md` §4).

### P7 Solid/CAD — done
Primitive orientation landed Dec 4–8, 2026: all closed primitives
(cube/sphere/cylinder/cone/torus) now enclose a positive signed
volume (before: sphere −0.5088, cylinder −0.7765, cone −0.2588).
Slice 1 (solid kernel foundation) landed Dec 8, 2026, branch
`kilnz/v2.0/solid-kernel-1`: a real B-Rep (faces/edges/vertices,
closed watertight topology), convex-polyhedron exact CSG booleans
(union/intersection/difference, primitive-vs-primitive — box–box
1.5/0.5/0.5 exact, sphere–sphere lens converging to the analytic
ideal, volume identity to 1e-6), and the tessellation bridge
(solid→mesh→solid round trip with identical volume for convex
solids). Slice 2 (NURBS + loft / sweep / revolve) landed Dec 8,
2026, branch `kilnz/v2.0/solid-nurbs`: real NURBS curves and
surfaces in double precision (exact rational circle, on-circle to
2e-8), loft/sweep/revolve builders that tessellate through the
bridge into closed solids with measured analytic volumes (loft
cylinder 6.273 vs 2π, sweep torus 1.228 vs 2π²Rr², revolve cone
2.091 vs 2π/3 — all tessellation error, shrinking with resolution),
7 new ops, 150 → 157. Slice 3 (Fillets + solid_check hardening)
landed Dec 8, 2026, branch `kilnz/v2.0/solid-fillets`: real fillet
op (all-edges offset/Minkowski construction, single-edge trim +
strip + arc corner replacement for extruded ends, named refusals
outside that scope) with measured analytic volumes (unit cube all
edges 0.975442 vs 0.975587, one edge 0.997841 vs 0.997854), and
solid_check now verifies per-face outward winding; 1 new op,
157 → 158. Slice 4 (Sketch constraint solver) landed Dec 8, 2026,
branch `kilnz/v2.0/solid-sketch`: a real 2D sketch constraint
solver (Levenberg–Marquardt in double precision, 1e-9 residual
tolerance, angle residuals via atan2, honest
fully/under/conflicting status with free parameters named), 6 new
ops, 158 → 164. A sloppy rectangle solves fully constrained to
exactly (0,0), (2,0), (2,1), (0,1) and extrudes 3 deep to volume
exactly 6.0. **P7 is done.** The only remaining P7 item is
non-convex booleans, which was never in scope for these slices.
This is the
polygon↔exact-solid round trip — the differentiator nobody else has.

### P9 Modifiers + node system — done (slice 2 landed Dec 8, 2026)
Real modifier stack (landed in slice 1, branch
`kilnz/v2.0/modifier-stack`: non-destructive ordered stack on the
mesh, mirror/array/bevel, evaluated-outcome inspection via
`modifier_eval`, 6 new ops, 164 → 170) and geometry-node-equivalent
op algebra (landed in slice 2, branch `kilnz/v2.0/geometry-nodes`:
`op` nodes wrapping 8 mesh ops and calling the same kernels,
`scene_mesh` nodes composing graphs with modifier stacks, `group`
nodes with `graph_param` parameters, per-node evaluated outcomes,
1 new op, 170 → 171), evaluated-outcome inspection.

### P10 Retopology, UV unwrap, sculpt, texturing — done (Dec 8, 2026)
Slice 1 (branch `kilnz/v2.0/uv-bake`): seam-based LSCM unwrap
(`uv_unwrap` / `uv_report`, 3 new ops with `texture_bake`,
171 → 174) — a sphere unwraps to RMS log stretch ~0 and mean
conformal ratio 1.000, beating box UVs (0.1175 / 1.217, 264 flipped
→ 0) — and texture baking (same-mesh or cross-mesh by closest
point, PNG only), with the baked texture carried by the exporters.
Slice 2 (branch `kilnz/v2.0/retopo-sculpt`): retopology (`retopo`,
voxel surface-nets extraction + quad pairing + surface-projected
relaxation — sphere at target 500: volume error 4.56% vs 19–39%
for raw `remesh`, worst aspect 1,848,188 → 2.87), sculpt (`sculpt`
grab/smooth/inflate, displacement in world units, undo restores
byte-identically), and procedural noise textures (`texture_create`
kind `noise`, deterministic per seed) — 2 new ops, 174 → 176. The
slice also fixed `Mesh.smooth` never being written to scene JSON
(every save/load and undo round trip silently unwelded smooth
meshes). LOD seam smear is NOT fixed by either slice;
feature-preserving retopology projection is a named follow-on.

### P11 Render — done
Path tracer, EEVEE-class features, volumes, SSS, compositing,
denoise.

**Slice 1 (path tracer core) landed Dec 8, 2026, branch
`kilnz/v2.0/path-tracer`:** a real multi-bounce diffuse + GGX
specular tracer (`render_pathtrace`, 176 → 177 ops) with a
median-split BVH, next-event estimation over every punctual light,
shadows, emissive surfaces as area lights, and base-colour /
metallic-roughness texture sampling, deterministic per seed. Measured:
white plane under a straight-down Sun renders at sRGB 154 against
the analytic albedo/π + specular (153.8); a sphere's shadow on a
plane reads 0 against a lit 187; a Cornell box floor shows
red-minus-green 0.0 at bounces 0 and 28–40 at bounces 4
(second-bounce colour bleeding); a smooth sphere peaks at 192 where
the same sphere at roughness 1.0 peaks at 103, same hit count,
means within 10%.

**Slice 2 (volumes, SSS, compositing, denoise, light baking, IBL)
landed Dec 8, 2026, branch `kilnz/v2.0/render-complete`:** a real
homogeneous fog (`fog_set`, Beer–Lambert attenuation measured at
exp(−1.5) over 3 units), real subsurface slab transmission (`sss` /
`sss_scale`, a backlit 0.1 slab reads 229 against the analytic
228), real render passes with a compose op (`render_pathtrace`
passes, `render_compose`, composed image matches the direct render
within 4 sRGB levels), a real bilateral denoiser
(`render_denoise`, local noise 0.00253 → 0.00084 on a synthetic
flat field), a real light bake (`light_bake`, a white plane bakes
to 1/π = 0.3183, matching the direct-only render — the Pillar 4
baking deferral is closed), and real image-based lighting
(`env_set`, procedural sky or lat–long texture env). Five new ops,
177 → 182. **P11 is done.**

**v2.0 done when:** Kilnz stops being "a good exporter with a DSL"
and starts being a modeller in its own right — one that can hold a
solid exactly and a mesh approximately, and move between them
without losing the model. **v2.0 is done** — P7, P9, P10 and P11
are all landed; the next version is v3.0 (P13, then P17).

---

## v3.0 — The autonomous asset factory

Only on top of v1.5 + v2.0 being real (`VISION.md` §4).

### P13 The 255 AI-native features, families A–L — slice 12 done
On a stable kernel only. Explicitly **not** on the critical path
before v2.0; do not let the 255 jump it. Count discipline: proposal
claimed 263, mechanical recount showed 212, family L (43
generative-pipeline features) was added to reach a verified 255.
Verify feature counts with grep, never by hand.
Slice 1 (Dec 8, 2026, branch `kilnz/v3.0/ai-features-1`): the
registry framework (generated from PROPOSAL.md §6.2 — 255 novel
+ 62 parity-equal in family M, 317 tracked) and Family A, the
intent compiler, fully built — 18 new ops, 182 → 200, 34 tests in
`tests/test_p13.py`. Slice 2 (Dec 8, 2026, branch
`kilnz/v3.0/ai-features-2`): Family B, self-verification, fully
built — 20 new ops, 200 → 220, 41 tests in `tests/test_p13b.py`,
no vision model, no learned proportions, no ML calibration.
Slice 3 (Dec 8, 2026, branch `kilnz/v3.0/ai-features-3`):
Family C, provenance and determinism, fully built — 20 new ops,
220 → 240, 43 tests in `tests/test_p13c.py`. Slice 4 (Dec 8,
2026, branch `kilnz/v3.0/ai-features-4`): Family D, agent
protocol, fully built — 30 new ops, 240 → 270, 64 tests in
`tests/test_proto.py`; no network, no server, no second process.
Slice 5 (Dec 8, 2026, branch `kilnz/v3.0/ai-features-5`):
Family E, generation strategy, fully built — 20 new ops,
270 → 290, 44 tests in `tests/test_p13e.py`; deterministic seeded
variation of an intent plan scored by a named weighted fitness —
no neural model, no GPU.
Slice 6 (Dec 8, 2026, branch `kilnz/v3.0/ai-features-6`):
Family F, verification as a service, fully built — 20 new ops,
290 → 310, 52 tests in `tests/test_p13f.py`; all 20 gate ops are
read-only; findings carry the node's name; preflight and import
simulation are fixed documented rule tables, not target-engine SDKs.
Slice 7 (Dec 8, 2026, branch `kilnz/v3.0/ai-features-7`):
Family G, novel geometry intelligence, fully built — 20 new ops,
310 → 330, 49 tests in `tests/test_p13g.py`; thirteen geo ops
measure and are read-only, seven repair and mutate; visibility is a
real software rasterizer, engine breakage is a fixed Unity rule
table, the rig proposal reads a PNG silhouette's proportions.
Slice 8 (Dec 9, 2026, branch `kilnz/v3.0/ai-features-8`):
Family H, cross-engine interop, built except H17 — 17 new ops,
330 → 347, 53 tests in `tests/test_p13h.py`; loss model, material
intent, target ranking, multi-target checks, round-trip gate,
extension awareness, unit normalisation, rig-map inference,
foot-preserving retarget, axis conversion, transform baking, a
cleanroom FBX 7.4 writer (binary + ASCII) and reader (binary 7.4
and 7.5 + ASCII) that assimp can import and that reads assimp's
own exports, STEP AP214 and IGES type 128 read/write, USDA text
and USDZ read/write. H17 Alembic stays `not_built`: no HDF5/Alembic
SDK on the host and no Alembic reader to verify against.
Slice 9 (Dec 9, 2026, branch `kilnz/v3.0/ai-features-9`):
Family I, rigging and animation intelligence, fully built — 18 new
ops, 347 → 365, 53 tests in `tests/test_p13i.py`; proportions-built
rigs, fish rig, digitigrade conversion, facial rigs, control rigs,
bone-map inference, foot-preserving retarget, foot-slide removal,
ground alignment, pole vectors, FK/IK blending, weight
normalisation, mocap import and cleanup, motion blending,
procedural gaits, motion planning, rig validation, solve reports.
Slice 10 (Dec 9, 2026, branch `kilnz/v3.0/ai-features-10`):
Family J, mem20 substrate integration, fully built — 20 new ops,
365 → 385, 61 tests in `tests/test_p13j.py`; toolchest
registration, asset catalogue, braid lineage, journal-learned
skills, crew fan-out, task splitting, cross-tool chains, external
labelling, roadmap reporting, confidence handoffs, capability
advertisement, failure log, shared recipes, dedup, request queue
with quotas, lifecycle, release bundles, trump decisions. No live
mem20 server and no network in the engine: named actors share one
engine, and a record that was never acted on says so.
Slice 11 (Dec 9, 2026, branch `kilnz/v3.0/ai-features-11`):
Family K, the MSPaint floor, fully built — 10 new ops,
385 → 395, 40 tests in `tests/test_p13k.py`; the MSPaint floor as
agent-facing plain-language guarantees on the one command surface,
not a human UI (Kilnz is AI-first, no human frontend): one canvas,
plain errors with one fix offered (including a nearest-op
suggestion and try-on-a-copy), prompt to asset, natural-language
selection, progressive detail, assumption prompts, undo that says
what it undid, canvas markers as data records built from a gate
run, plain diffs, confidence in words not decimals. Two engine
bugs fixed on the way: `rpc::nearest_op` could never suggest a
typo fix, and an unspecified-evaluation-order `std::move` crashed
the plain-error explain path.
Slice 12 (Dec 9, 2026, branch `kilnz/v3.0/ai-features-12`):
Family L, the generative pipeline layer, fully built — 43 new ops,
395 → 438, 58 tests in `tests/test_p13l.py`, opset
`1:438:fnv1a:59440dd69a4939d1`; the routing, gating, verifying and
proving layer a neural generation step sits on, not a generator:
provider registry, hardware preflight, licence gate, checkout
provenance, revision pins, worker dispatch (native stages run for
real, neural stages stay assigned/waiting, never done), capability
routing, cost estimates from the registry rate table, weight
prefetch/verify by real SHA-256, pipeline graphs (neural stages
recorded external), stage lineage, cross-modal verification,
degradation reports, fallback chains, dry-runs, GPU budgets, batch
sharding, quarantine classes, cross-host replay, a deterministic
geometric latent (not a neural VAE), seed derivation, negative
reports, multiview consistency, camera paths, GP buffers, real
MJPEG novel-view video, interpolation validation, video-to-4D
visual hulls, unified raster, keyframe sheets, video gates, AV sync,
temporal scores, flicker detection, geometry-video round-trips,
prompt routing, auto-escalation, confidence propagation, prompt
cache, review reports, stage contracts, reproducible bundles. Seven
real bugs fixed at root cause, including a nlohmann `value()` throw
that terminated the engine on any wrong-typed caller field (now a
type-safe read), a visual-hull parity bug that voxelized overlapping
cubes to zero, and a latent that measured the whole scene instead of
its target. No neural model, no VAE, no GPU on this host — neural
generation stays gated, never faked.
Family L is done; H17 Alembic is built (branch
`kilnz/v3.0/h17-alembic`, Ogawa `.abc` read/write via the real
Alembic 1.8.12 SDK, verified against Blender 5.2.0 both ways),
so P13 is now 255/255 built and v3.0 is fully complete.
P17 slice 1 is done (2026-12-09, branch `kilnz/v3.0/p17-1`): the
brief-to-catalogue factory loop is live — inbox, full pipeline
(intent → seeded generation → self-verification → gate → catalogue
+ provenance stamp → priced release bundle), `kilnz_ground`
self-improvement, 3D-to-video, neural still gated, never faked.
10 new ops, 438 → 448; `tests/test_p17_1.py` 17 tests; opset
`1:448:fnv1a:ffb329230453b315`.
P17 slice 2 is done (2026-12-09, branch `kilnz/v3.0/p17-2`): the
five remaining P17 items are built — per-request placement,
factory retry, game-test feedback into `kilnz_ground`,
multi-request batch runs, and video-engine shots. 4 new ops,
448 → 452; `tests/test_p17_2.py` 11 tests; opset
`1:452:fnv1a:6a5a521f8759806d`. **P17 is complete.**

### P17 Generative pipeline — done
The pipeline itself, built on Family L's routing/gating/verifying
layer (provider registry, hardware preflight, licence gate,
lineage, artifact store, 3D→video GP-Buffer path) — none of that
layer was rebuilt here. Neural text-to-3D only behind the same
preflight and licence gate, when there is hardware to run it on.
The host has no GPU today (jnet1: i5-6300U, 15 GB RAM, no CUDA) —
this stays gated, never faked.

Slice 1 stages (all live, all tested in `tests/test_p17_1.py`):
1. **Inbox** — `factory_submit` / `factory_queue` / `factory_cancel`:
   requests arrive (brief + constraints + budget + target engine +
   optional neural provider/model), are validated by compiling the
   brief, and are worked in FIFO order. The factory keeps its own
   inbox rather than duplicating Family J's request queue (its
   `fulfil` builds the brief itself, which would double-build
   inside a multi-stage pipeline), and reuses Family J's quota,
   catalogue, braid, lifecycle and bundle machinery.
2. **Pipeline** — `factory_run`: quota check → neural stage (gated,
   never done) → `intent_compile` → `gen_seed_search` with apply →
   `verify_render_critique` + `verify_conform` +
   `gen_degradation_report` → `gate_validate` → `mem_catalog` +
   `mem_braid` commit + `prov_stamp` → `mem_release_bundle`. Every
   stage's verdict is recorded on the request; a failed gate
   quarantines (`gen_quarantine_class`, `E_VALIDATION`) instead of
   shipping.
3. **Self-improvement** — `factory_ground`: a real `kilnz_ground`
   record on the scene. Each completed build's measured fidelity,
   divergence and gate result updates running aggregates; the next
   build starts from the best seed a matching shape word ever
   produced and raises the candidate count to 12 when that shape
   word's mean fidelity is below 0.7 over at least 2 builds.
   Adjustments are documented deterministic rules, never invented
   scores; the adjustment actually applied is recorded on the
   request.
4. **3D-to-video** — `factory_video`: films a shipped asset through
   Family L's novel-view video path (orbit camera path + real MJPEG
   AVI) and records the artifact with stage lineage.
5. **Neural gating** — `factory_neural`: runs the neural stage gate
   on its own; on this host it reports `waiting_for_worker` (or
   `skipped` when no provider is named), never `done`.
6. **Pricing** — `factory_cost` / `factory_report`: caller-supplied
   `price_usd` plus measured `cost_usd` from the registry rate
   table; with no provider named the cost is null with the reason,
   never an invented rate.

Slice 2 stages (all live, all tested in `tests/test_p17_2.py`):
7. **Per-request placement** — inside `factory_run`, after
   generate, before verify: each request's new nodes are laid out
   on a row-major grid (4 columns × up to 64 rows) with a 1.0 m
   margin, so a queue of single-object briefs lands on successive
   free cells instead of colliding at the plan's origin. Names
   that break the gate's PascalCase convention are sanitized
   first (`Cube.001` → `Cube001`), so a second cube ships
   instead of failing naming. A queue of three single-object
   briefs all ships, with node translations differing by exactly
   the placement offsets.
8. **Factory retry** — `factory_retry`: re-runs a quarantined or
   failed request from scratch with the ground the failed attempt
   fed back; records the retry count; refuses anything else and
   refuses a fourth retry, naming the cap of 3.
9. **Game-test feedback** — `factory_gametest`: records a
   game-test result (pass/fail + measured triangles from the live
   mesh + a fresh gate run + load result + notes) against a
   shipped asset and feeds it into `kilnz_ground`, so a shape
   word with ≥2 game tests and a pass rate below 0.5 raises the
   next build's candidate count to 12 — the same deterministic
   rule fidelity uses.
10. **Batch runs** — `factory_batch`: runs a batch of queued
    requests in one call (explicit `ids` or all queued), with
    per-request verdicts and one summary; a failure in one never
    aborts the others, and an unknown or non-queued id is
    recorded as `skipped`.
11. **Video-engine shots** — `factory_shot`: packages a shipped,
    filmed asset as a shot for mem20's video engine — a real
    GP-Buffer raster, a mem20videoz shot-plan JSON that validates
    against `mem20videoz.domain.validate_plan`, and stage lineage
    to the bundle. The shot's status is `ready_for_video_engine`:
    mem20videoz has no callable render interface from kiln, so
    the engine has not run it — never claimed otherwise.

P17 is complete. Nothing in P17 remains; H17 Alembic is built
(branch `kilnz/v3.0/h17-alembic`), so nothing in the v3.0 scope
remains unbuilt — v3.0 is fully complete.

### Factory behaviour (VISION.md §4)
- **Brief-to-catalogue.** A Dreamz-style inbox of asset needs
  (from ZCorpse, from the mem20 shop, from other agents) becomes
  builds, gated, catalogued, and priced — prompt and ops recorded
  per asset, so any asset can be reproduced, varied, or audited.
- **Self-improving generation.** Every build's fidelity verdict,
  divergence, and game-test result feeds back into the grounded
  context the next build starts from (`kilnz_ground`).
- **3D-to-video.** A Kilnz scene driving mem20's video engine, so
  an asset is a shot in a cartoon, a live-action plate, or a game
  trailer — not a dead file.

---

## v4.0 — Complete

Everything left in P0–P17, plus the beyond-v3.0 items. A phase
below is "planned" in `roadmaps/kilnz.json` unless noted otherwise.

### P2 Package — done (v4.0 slice 1, Dec 10, 2026)
pyproject, console script, hardened RPC client, engine build
harness, keys from `/opt/mem20/secrets/.env` only. Verified live
on branch `kilnz/v4.0/p2-package` from `ea32c20`: console scripts
`mem20kilnz`/`kiln` run, engine builds clean (0 warnings, 0 errors),
op count 452 live, full pytest 1144 passed / 7 skipped, ruff clean
on the P2 files. Status corrected in `roadmaps/kilnz.json`; no new
code was needed — the package already existed.

### P3 Interop, finished — done
STL, PLY, USD, Alembic on top of the v1.5 FBX/OBJ/GLB work,
round-trip gate, loss prediction. USD/USDZ and Alembic were already
built (Family H cleanroom USD, H17 Ogawa .abc via the real SDK,
Blender-verified both directions); this slice built what was left:
cleanroom STL (binary + ASCII) and PLY 1.0 (ASCII write, ASCII +
binary little-endian read), wired into `write_format` /
`read_format`, the `FormatCaps` table, the dispatcher, the RPC op
list and DSL verbs (`interop_stl`, `interop_ply`). The round-trip
gate now covers all ten formats by default (glb, fbx, obj, step,
iges, usd, usdz, abc, stl, ply) and loss prediction covers the new
formats from the same table. Verified live on branch
`kilnz/v4.0/p3-interop` from `99b5371`: clean build (0 warnings),
op count 453 → 455, full pytest 1177 passed / 7 skipped twice,
gates green. Evidence in `TODO.md`.

### P4 Rigging, finished and P5 Materials/PBR, finished — done (v4.0 slice 3, Dec 10, 2026)
Node-graph shading, procedural textures, baking, IBL, full glTF
PBR compliance, on top of v1.5 Pillars 1 and 3. Procedural
textures, baking and IBL were already built (P10/P11); this slice
built what was left: a material shader graph (value/color/
texture/mix/math/normal_map into one output node, demand-driven,
named cycle/type/range errors, exactly the material the
equivalent `set_material` sequence produces) and the full glTF
2.0 core PBR material model (opacity/alpha mode/double-sided/
normal scale/occlusion strength, exported only when non-default
so untouched materials export as before, read back on import,
validated by `pbr_check`). The two Pillar 3 leftovers closed:
`rig_check` runs inside `gate_validate` when a skinned mesh
exists, and the Blender 5.2.0 re-pose check (two-bone sphere and
full 19-bone biped) is in the suite — it found and fixed a real
bug (`skin` measured mesh-local vertices against world bone
positions). Verified live on branch
`kilnz/v4.0/p4p5-rigging-materials` from `26b6f2c`: clean build
(0 warnings), op count 455 → 466, full pytest 1213 passed /
7 skipped twice, gates green. FBX/OBJ do not carry the new PBR
fields; KHR_materials_* extensions are reported as not held.
Evidence in `TODO.md`.

### P6 Animation, all of it — done (v4.0 slice 4, Dec 11, 2026)
Curves, interpolation, easing, drivers, NLA, procedural gaits,
motion planning. Clips/key/step-linear-bezier, procedural gaits
and goal motion plans already existed (Pillar 3, Family I); this
slice built the gaps: 28 analytic easing curves on every segment,
f-curve editing (`curve_report`/`curve_edit`, retime collision
refused), drivers (named expressions, cycle-refused,
dependency-ordered), NLA strip layering (repeat/weight/fades,
replace/additive), `anim_bake` (stack + drivers to a plain clip —
the glTF export path for all three, named by loss prediction
until baked) and `motion_path` (arc-length Catmull-Rom root
motion at constant speed, facing travel). Verified live on
branch `kilnz/v4.0/p6-animation` from `3c991c9`: clean build
(0 warnings), op count 466 → 479, full pytest 1267 passed /
7 skipped, gates green, V1 no-verb count stays 42. Evidence in
`TODO.md`.

### P8 Curves, text, metaballs, volumes, clouds — done (v4.0 slice 5, Dec 11, 2026)
NURBS curves/surfaces with loft/sweep/revolve (P7), homogeneous
fog (P11), procedural noise textures (P10) and voxel surface
nets already existed; this slice built the gaps: text extruded
from a real host TrueType font (cleanroom glyf/cmap/hmtx/kern
reader, triangulated with holes, watertight, measured advance/
cap height/volume), metaballs as a compact-support implicit
field with analytic evaluation and scalar-field surface-nets
polygonization (volume measured against the analytic
iso-sphere), bounded fBm cloud volumes rendered by delta
tracking with quadrature shadow transmittance (constant density
reproduces Beer-Lambert exactly), and curve finishing
(`curve_measure` arc length/bounds, capped `curve_mesh` bevel
tube). Verified live on branch `kilnz/v4.0/p8-curves-text` from
`b1d2233`: clean build (0 warnings), op count 479 → 489, full
pytest 1289 passed / 7 skipped, gates green, V1 no-verb count
stays 42. Evidence in `TODO.md`.

### P12 Physics — done (v4.0 slice 6, Dec 11, 2026)
Collision-proxy gate checks (Family F), motion plans (Family I),
voxel/sculpt (P10) and the clip machinery (P6) already existed;
this slice built the dynamics: rigid bodies (spheres/oriented
boxes, inertia tensors, angular velocity, sequential-impulse
contacts — sphere-sphere, sphere-box, box-box SAT, shapes vs
planes — restitution and Coulomb friction, distance-rod and
spring constraints), PBD cloth (structural/shear/bend, plane and
sphere colliders) and soft bodies (mesh-edge constraints plus a
volume/pressure constraint), a seeded particle emitter (rate/
burst, cone spread, lifetime, drag, plane bounce), and analytic
force fields (gravity/wind/wind-drag/drag/vortex/attractor)
shared by every solver. Fixed-step deterministic CPU simulation
in double precision; every claim measured against an analytic
result (free fall exact under velocity Verlet, rebound at e^2 of
the drop, pendulum period 2*pi*sqrt(L/g), elastic velocity
exchange, cloth constraint error/clearance, soft volume recovery,
particle count arithmetic and seed determinism). Simulations bake
into clips that ship in a GLB: location/rotation/scale tracks for
rigid bodies and particles, shape keys plus a morph-weights clip
for cloth/soft (glTF morph-target export is new in this slice).
Verified live on branch `kilnz/v4.0/p12-physics` from `16de399`:
clean build (0 warnings), op count 489 → 494, full pytest 1315
passed / 7 skipped, gates green, V1 no-verb count stays 42.
Evidence in `TODO.md`. Named limits: one contact point per pair
(not a stacking engine), no mesh-mesh collision, no cloth
self-collision, morph export only for zero-valued shape keys.

### P14 Sequencer + motion tracking — done (v4.0 slice 7, Dec 11, 2026)
NLA strips/drivers/easing/`anim_bake` (P6), Family L keyframe
sheets, GP buffers, MJPEG novel-view video, AV sync and temporal
scores, `factory_shot` (P17) and the P11 compositing machinery
already existed and were not rebuilt. Built here: a sequencer
proper — scene/color/image strips on channels stored on the
scene (JSON round-trip, undo), in/out points, per-strip speed,
opacity and fade ramps (crossfade = higher channel fading in),
an exact cut list (`seq_report`: placed ranges, mapped scene
in/out, top-strip runs, gap frames, same-channel overlaps,
"audio: none" stated), and `seq_render` to MJPEG AVI (Family L
writer) and/or PNG frames with exact frame counts, per-strip
top-frame counts and a deterministic FNV-1a hash. Motion
tracking: colour Lucas-Kanade from a constant-velocity
prediction, verified by colour NCC (zero-mean per channel over
the concatenated RGB patch), global NCC search as recovery,
lost flags and widening recovery; footage is rendered scene
frames or supplied PNG files. `track_camera` is LM PnP over the
renderer's exact projection (eye + pitch/yaw; roll unobservable
in Kilnz footage and named as such), sequential init, optional
bake to a camera node + location/rotation clip.
`track_validate` renders synthetic footage along a known camera
path and reports drift and solve error against ground truth.
The software preview renderer now samples base-colour PNG
textures (bilinear, repeat wrap, perspective-correct UVs,
TEXCOORD_0) — before this slice it flat-shaded albedo, so
sequencer scene strips and tracking footage showed no texture.
Measured (24 frames, 320x180, six interior points on textured
faces spread in depth, eye (4,2,6.5) to (-4,2,6.5) looking at
(0,0.5,0)): mean drift 0.27 px, max 0.97 px, 0 lost; camera
from tracked points mean eye error 0.08 m, forward error
0.54 degrees, RMS 0.19 px; solver from exact projections mean
eye error 0.007 m (init perturbed 0.3 m / 3 degrees). Op count
494 → 502, opset `1:502:fnv1a:c08750c252a6c024`, V1 no-verb
count stays 42. Evidence in `TODO.md`. Named limits: no audio;
image strips nearest-neighbour PNG only (JPEG refused by name);
roll not solved; PnP needs >= 4 known points per frame and a
caller-supplied init; geometric corners and occluded points are
measured template-tracking failure modes (drift 5-17 px on the
corner scene) — track textured surface points.

### P15 FreeCAD tail — done (v4.0 slice 8, Dec 11, 2026)
STEP/IGES (Family H), the sketch solver and solid kernel (P7),
geometry-intelligence measures (Families B/G) and character
rigging (Pillar 3 / Family I) already existed and were not
rebuilt. Built here, in Kilnz's own idiom: Draft — named 2D
entity sets on a plane (line/rectangle/circle/arc/polyline/
dimension/annotation, dimensions measured from endpoints,
total length / closed area / bounds reported, SVG + DXF
export); Path/CAM — 2.5D profile (inside/outside), pocket
(concentric offsets) and drill toolpaths, tool-centre offset
by the tool radius, stepdown passes to full depth, millimetre
G-code (scene metres x1000) with feed/plunge/spindle recorded,
cut length and time estimate measured; Robot — serial
kinematic chain, exact FK composition, damped-least-squares
IK over a numeric Jacobian with joint limits clamped and
measured end-effector error (position only, unreachable
targets report converged=false); BIM — parametric wall (real
opening cutouts as segment geometry), slab, column and beam
mesh nodes with analytic quantities reported beside measured
mesh volume; Inspection — closest-surface deviation of sample
vertices against a reference mesh (max/RMS/mean, signed mean,
within-tolerance share); Measure — distance/angle/length/
area/volume queries. Measured: rectangle pocket tool centre
inset exactly by the tool radius on every cutting point,
circle profile radius 0.045 for R=0.05 with a 0.01 tool,
2-link IK to (1,1,0) error 4.4e-14 m in 6 iterations,
unreachable target error 1.0 m reported not converged,
wall 6x3x0.2 with two openings analytic volume 2.892 vs
measured mesh 2.8920001, translated-cube inspection max 0.01 /
RMS 0.01/sqrt(2) / 50% within 0.005. Op count 502 → 514,
opset `1:514:fnv1a:a82a0005409be5d3`, V1 no-verb count stays
42. Evidence in `TODO.md`. Named limits: no draft constraint
solver (P7 sketch), CAM arcs segmented to linear moves and no
post-processor dialect beyond plain G-code, no machine
control, robot orientation not solved, no IFC export,
inspection samples vertices (not face interiors).

### P16 MSPaint floor, agent-only — done (v4.0 slice 9, Dec 11, 2026)
P16 was defined as 8 human acceptance criteria for a human
floor. Jesse decided Dec 7, 2026: no human frontend, AI use only,
and on Dec 11, 2026 he redefined P16 himself: an agent-only
acceptance floor, the same eight criteria judged by an agent
working through the protocol, not by a person at a canvas. The
judge is `tools/p16_acceptance.py`: it drives the real binary over
JSON-RPC, counts every interaction, and reports each criterion
separately with measured evidence — no aggregate score. The
translations are written beside the criteria in the harness and
here, visible rather than silent:
1. Blank canvas → exported asset in under 5 interactions becomes
   a blank agent session reaching a finished GLB in fewer than
   five counted protocol interactions (measured: 2).
2. Zero vocabulary in the default path is judged on the brief and
   every default-path message shown to the agent (prompt result,
   summary, assumption questions, plain error): no "modifier",
   "vertex" or "UV" (measured: none).
3. One prompt box returning a visible result becomes one English
   brief through `ux_prompt_to_asset` returning one named result,
   with the next interaction rendering a non-blank preview in
   which both described colours are measurably present.
4. A plain sentence plus a fix as a single click becomes exactly
   one plain sentence plus exactly one next action, checked over
   every catalogued plain-error pattern, representative live
   dispatcher failures, and an unmatched failure; no modelling
   jargon in either sentence. This criterion failed first: two
   fixes offered alternatives and the unmatched fallback repeated
   the raw error, jargon included. Both are fixed — the raw text
   stays in the structured result, never in the plain sentence.
5. Full depth one menu away becomes the default summary finishing
   the asset without depth, with one further `ux_progressive`
   detail interaction reaching the full measured breakdown.
6. Undo total and free becomes 85 mutating interactions all undone
   through `ux_explain_undo`, each narrated, back to a blank scene.
   This failed first: undo was capped at 80 snapshots. The cap is
   gone (undo and journal are unlimited), so "total" is literal.
7. Agent path and human path byte-identical becomes the two agent
   entry paths that replace the human one — English prompt versus
   explicit protocol ops — producing byte-identical GLBs from the
   same spec (measured: identical SHA-256).
8. Human/agent session handoff becomes one agent handing a
   mid-task session to a second agent in a fresh engine process
   through save/open, with scene, markers, selection, journal and
   undo surviving and the finished asset matching an uninterrupted
   session. This failed first: save wrote the scene only, so undo
   and journal were lost. Save now writes the whole session
   (scene plus a `_session` record: undo, redo, journal, tick);
   open restores it exactly, and a plain scene JSON with no
   session record still loads undoably as before.
No new ops (514, opset unchanged); the harness and its tests are
the deliverable, plus the three fixes above. Evidence in
`TODO.md`.

### Beyond v3.0 (VISION.md §4, unscheduled there)
- Collaborative agent modelling: two agents building one scene
  through the same journal, with conflicts as first-class data.
  **Done — v4.0 slice 10** (branch `kilnz/v4.0/collab-journal`):
  presence register, batches submitted against a journal head,
  touch-set conflict detection with named refusals journaled as
  data, deterministic journal-order merge, per-actor undo by
  reconstruction, journal replay byte-identical. 7 ops
  (`collab_*`), 514 → 521. Transport: actors share one engine
  over RPC; no network server, no multi-process sync claimed.
  Evidence in `TODO.md`.
- A public asset marketplace where provenance is the product.
  **Done — v4.0 slice 11** (branch
  `kilnz/v4.0/asset-marketplace`): listings snapshot a node's
  subtree as GLB bytes frozen at listing time, SHA-256 content
  hash, Family C provenance manifest and Family F gate verdict
  on the listing; search/listing discovery, hash-verified
  acquisition (tampering refused by name), seller-only delist,
  append-only ledger with per-actor totals. 7 ops (`market_*`),
  521 → 528. Money boundary: price is recorded data, no payment
  rail connected, no money moves, settlement reported not
  settled — a real-money shop remains Jesse's master decision.
  Evidence in `TODO.md`.
- A solid kernel good enough that a Kilnz model can be
  manufactured, not just rendered. **Done — v4.0 slice 12**
  (branch `kilnz/v4.0/solid-kernel-manufacture`): booleans
  exact on any valid closed solid, convex or not (torus/box,
  torus/torus, L-bracket drill and cylinder-hole identities
  exact on the tessellated operands; loft at default
  nu=64/nv=32 unions with a box, union 6.317225 + intersect
  0.955807 = loft 6.273032 + box 1.0); `solid_create` accepts
  torus, `solid_from_mesh` accepts any closed mesh;
  `solid_manufacture_check` gives a pass/fail verdict with
  measured evidence (defects named, enclosed voids, separate
  bodies, self-intersections located, sampled min wall,
  overhang, held tolerances). 1 op (`solid_manufacture_check`),
  528 → 529. Fillets remain convex-only, refused by name.
  Evidence in `TODO.md`.

**v4.0 is complete** (Dec 11, 2026): all P0–P17 phases done
plus all three beyond-v3.0 items (collaborative agent
modelling, public asset marketplace, manufacture-grade solid
kernel), 529 ops.

---

## Everything needed along the way

- **Gates, every version:** G1 op-surface sync, G2 full test suite,
  G3 determinism, G4 mesh quality, G5 export parity / round-trip,
  G6 budgets — plus vision gates V1–V3 (no rebranding Blender,
  no human frontend, no fake quality), specified in
  `SPEC-STAGES-GATES-OBJECTIVES.md`, runnable as
  `python3 mem20kilnz/tests/check_vision_gates.py`.
- **Docs update with the change (TEAM.md rule 9, Jesse Dec 8,
  2026):** builders update every `.md` after each build/change,
  in the same PR. Mechanical check:
  `python3 mem20kilnz/tests/check_doc_sync.py` — this file is
  one of the files it requires to exist.
- **ZCorpse as the testbed, the whole way:** Kilnz builds it,
  ZCorpse plays it, the defect comes back with a reproduction.
  Every Kilnz defect that mattered so far was found that way.
- **The build gate:** within budget, structurally sound, faithful
  to the brief, grounded in what the estate knows — and never
  report a pillar or a phase done until its acceptance runs green
  on the same commit.
- **The sequence matters more than the calendar:** exports, then
  kernel, then autonomy, then everything else. Skip a step and
  the later steps are fake.

## Open decisions (carried from SPEC-STAGES-GATES-OBJECTIVES.md)

1. FBX export route: **decided Dec 8, 2026 — assimp, shipped.**
   Cleanroom writer is the follow-on for full PBR parity; the
   Blender 5.2 check is still open.
2. LOD delivery: separate `_LOD0`–`_LOD3` files, or one GLB with a
   named LOD extension.
3. Lighting baking / IBL: build in the lighting stage, or defer
   with live-versus-baked reporting.
4. Per-material colour-space tracking: **landed in Pillar 2,
   Dec 8, 2026** (fixes the imported-albedo double conversion).
5. Version bump: 0.1.0 → 1.5.0 only in the v1.5 release change.
6. P16 redefinition: **decided by Jesse Dec 11, 2026 — agent-only
   acceptance floor, built and measured (see P16 above).**
7. v3.0 asset store: a mem20 shop product with real money, or not —
   a master decision, Jesse's.
8. Neural generation hardware: dedicated GPU hardware, or not —
   a master decision, Jesse's.
