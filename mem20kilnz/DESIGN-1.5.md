# mem20kilnz — Design Spec v1.5

**Status:** Locked by Jesse, Dec 7, 2026 ~23:53 MST.
**Scope:** `mem20kilnz/` only, plus `mcp/tools/kilnz_tools.py` and `roadmaps/kilnz.json`.
**Out of scope:** every other mem20 subsystem, except through the published
interfaces in `TEAM.md` §4.
**Version baseline:** package `0.1.0`, mem20 `4.0.0`, live op surface 126 ops
(`TODO.md`, P1 closure; `README.md` still says 103 — stale, fix with this spec).

## 1. Vision

An AI-first 3D modeler set to rival Blender — not a Blender clone.

Blender wins on human hands. Kilnz wins on agents: one brief in, one
shippable asset out, with proof. The agent is the primary user. There is
**no human frontend in v1.5**. No editor UI, no manual modelling surface,
no human tweaking tools. That is a decision, not a deferral.

Blender 5.2, measured in `roadmaps/kilnz.json`: 2,010 operators, 77
categories, 102 shader nodes, 274 geometry nodes. Kilnz does not rival
Blender by op count. It rivals it where an asset is judged — export
fidelity, rig, look — and beats it on agent throughput, provenance and
repeatability.

## 2. Diamond quality

Diamond is measurable, not a vibe. A v1.5 asset is diamond only if all of
these hold:

- No flat-colour-only models. Every material carries a real PBR set.
- No dropped UVs, no dropped textures, no dropped rig, no dropped animation
  on any export path.
- No stray Camera or Sun in any export. No washed-out colours.
- Every export opens clean in Blender 5.2 and in Godot, looks the same in
  both, and replays byte-identically from its op journal.
- 0 degenerate faces, 0 non-manifold edges, 0 non-finite vertices, on every
  LOD, measured with `tests/mesh_metrics.py`, not claimed.
- Within its family budget (`mem20kilnz/budgets.py`): triangles, texture
  edge (hero 2048, normal/modular 1024, small 512), and naming prefixes
  (`SM_`, `SK_`, `M_`, `T_`, `PF_`, `A_`).

A claim without a command and its output is not a pass. That is the
`TEAM.md` rule and it governs v1.5.

## 3. Baseline — verified Dec 7, 2026

Checked against live code, not docs:

- Material is only `name / albedo (sRGB) / roughness / metallic / emission`
  (`engine/src/scene/scene.hpp`). There is **no texture slot**.
- The DSL has **no texture op**. A fresh DSL build is flat colour per part.
- GLB import preserves UVs and geometry, but **discards** `baseColorTexture`,
  `normalTexture` and other texture links — only factors are kept.
- FBX import exists via assimp (18 of 19 real files, per `TODO.md`). There
  is **no FBX export**.
- OBJ export writes `v` / `vn` / `f v//` only: **no `vt`, no `.mtl` file**,
  despite writing `usemtl`. OBJ import parses `vt`; the export loses it.
- Rigging exists and works at a basic level: `skin`, two-bone IK, `parent`,
  pose, animation clips, `retarget`. No rig families, control rigs,
  constraints, foot planting, weight cleanup, or mocap.
- Sun and Point lights exist in the scene. The GLB exporter **skips Camera
  and Light nodes entirely**, so lighting does not export at all.
- The `lod` op builds LODs in memory and `budgets.py` defines LOD1–3 at
  60% / 30% / 15% of the LOD0 ceiling. The exporter writes **LOD0 only**.
- ZCorpse (Godot) is the testbed. Its first Kilnz use was Dec 7, 2026.

### Foundation fix — already landed

PR #525, `fix/kilnz-exporter-defects`, commit `438f49f`, **merged
Dec 7, 2026 ~21:37 MST, merge commit `1b462bd`**, all checks green.
It stops the default Camera and Sun leaking into every GLB and converts
DSL sRGB colours to linear on export. v1.5 builds on top of it.

Known limitation carried forward from that PR: the exporter converts every
material as if sRGB. Materials imported from glTF are already linear in the
scene, so an import-then-re-export round-trips darker until the scene
tracks per-material colour space. v1.5 must fix that with per-material
colour-space tracking, not by documenting around it.

## 4. The five pillars

All five are in scope for v1.5. Jesse confirmed "all v1.5 pillars"
Dec 7, 2026 ~23:53 MST. Order is sequential, one branch at a time —
the pillars share the same kernel files (`scene.hpp`, `ops.cpp`,
`gltf.cpp`), so parallel branches would conflict.

### Pillar 1 — Textures (in progress)

Branch: `kilnz/texturing/texture-ops-v1`, off `438f49f`.

- Scene texture storage: name, MIME (`image/png` / `image/jpeg`),
  embedded bytes, source path if imported, real width/height, with
  scene-JSON save/load.
- Material texture slots: base colour, metallic-roughness, normal,
  occlusion, emissive (texture index, -1 = none), plus texcoord set.
- New dispatched ops, each with a DSL verb and a `docs/RPC.md` line,
  keeping `tests/check_op_sync.py` green:
  `texture_import`, `set_texture`, `texture_create`
  (procedural checker / gradient, real PNG bytes in memory),
  `uv_box`, `uv_planar`.
- `texture_import` validates the file header and parses real dimensions
  from PNG IHDR / JPEG SOF, and enforces the `budgets.py` texture cap.
- GLB export emits `images` / `bufferViews` / `samplers` / `textures`
  and links them on the material. Colour textures are sRGB, data
  textures are linear — imported textures must not be double-converted.
- OBJ export writes `vt` and `f v/vt/vn`, plus a real `.mtl` with
  `map_Kd` / `map_Bump` and the texture files.
- GLB import preserves `baseColorTexture` (and normal /
  metallic-roughness where present) instead of discarding them.

Acceptance: create cube → `uv_box` → `texture_create` checker →
`set_texture` → export GLB → parse the GLB JSON in a test and assert
`baseColorTexture` and `TEXCOORD_0` are present; re-import the GLB and
assert the texture survives; OBJ export asserts `vt` lines and a `.mtl`
with `map_Kd`. Same build exported 3x is byte-identical.

### Pillar 2 — Exports: FBX / OBJ / GLB

- All three export the **same** model: same geometry, same materials,
  same rig, same animation. A difference between formats is a bug,
  not a format quirk, unless the format itself cannot carry the data —
  in which case the gap is named in the export report.
- FBX export is new work. Route decided at the start of the pillar
  and recorded here (Dec 8, 2026, measured with standalone probes
  against assimp 5.3.1): **assimp-based, shipped.** The exporter
  carries geometry, UVs, normals, skinning, diffuse colour, the
  embedded diffuse texture and animation curves. It does not carry
  PBR faithfully: metallic is dropped (no FBX/Phong slot), roughness
  is mapped to Phong shininess, the emissive colour is in the file
  but assimp writes no EmissiveFactor, and assimp invents Ambient /
  Specular (0.2, 0.2, 0.2). The export report names all of that.
  A cleanroom FBX writer for full PBR parity is scoped as the
  follow-on (roughly 1,500–2,500 lines of new C++ plus a Blender
  pass), not built in this pillar. Do not claim FBX export until a
  file it writes opens in Blender with geometry, materials, rig and
  animation intact — that Blender check is **still open** (no Blender
  on this host); the file is verified to the file level and through
  assimp's re-import only.
- OBJ is completed in Pillar 1 (UVs + `.mtl`); this pillar adds the
  cross-format parity test that exports one scene to all three formats
  and compares geometry, UVs, materials, joints and clips.
- GLB: LOD and lighting hooks from Pillars 4–5 land here as export
  behaviour, not as separate formats.

Acceptance: one scene exported to FBX, OBJ and GLB; each re-imported
into Blender 5.2 with no errors; mesh counts, triangle counts, UV
presence, material count, joint count and clip count match across all
three, within the named limits of each format.

### Pillar 3 — Full rigging

**Done Dec 8, 2026** (branch `kilnz/v1.5/rigging`, op surface 132→140,
pytest 323/7, all gates green; see `TODO.md`, "Full rigging — v1.5
Pillar 3"). The floor below was the starting state; three pre-existing
IK bugs were fixed along the way (`aim_bone` aimed +X instead of the
child direction, `ik_two_bone` measured the bend angle from the old
direction instead of the target line, `mat_to_euler_xyz` mis-extracted
compound rotations). Still open: the Blender 5.2 re-pose check in the
acceptance below — verified through Kilnz's own GLB/FBX re-import
instead (19 bones, 16 animation channels).

Starting state was the floor: `skin`, two-bone IK, `parent`, pose, clips,
`retarget`.

- Rig families: biped, quadruped, avian, insect, serpent — real
  skeletons with named bones, not a single generic chain.
- Control rigs, constraints, foot planting, weight cleanup.
  Skin weights sum to 1 on every vertex, or the build fails.
- Mocap-ready: clips import and retarget by bone name, with a report
  of dropped tracks.
- Rigging is part of the build gate: a skinned asset that fails the
  weight or joint check is unshippable, not shippable-with-a-warning.

Acceptance: a biped built from a brief, skinned, posed with two-bone
IK, exported to GLB and FBX, re-imported into Blender, and posed again
there with the same joints driving the same mesh.

### Pillar 4 — Lighting

- Lighting exports properly: `KHR_lights_punctual` in GLB, the
  equivalent light rig in FBX. A light authored in Kilnz arrives in
  Blender and Godot as a light, with type, colour and intensity.
- Sun / Point / Spot, with intensity in real units and colour in sRGB
  on input, linear on export — the same colour-space discipline as
  Pillar 1.
- Baked and IBL options are a defined follow-on inside this pillar,
  not a silent omission: if baking is not built, the spec says so and
  the export report says which lights are live vs. baked.
- The old defect must not return: no default Camera or Sun is ever
  injected into a scene or an export. A light exists only if an agent
  or an import put it there.

Acceptance: a scene with a Sun and a Point light exports to GLB;
Blender shows both lights with matching type, colour and intensity;
Godot imports the same file and the preview render matches the
Kilnz preview within the documented tolerance.

**Status — done Dec 8, 2026** (branch `kilnz/v1.5/lighting`, op
surface 140→143, `tests/test_lighting.py` 12 tests, full suite
335 passed / 7 skipped, all gates green). Sun / Point / Spot are
real scene data (`LightType` gained Spot; `light_range`,
`light_angle_deg` on the node; scene JSON carries them). GLB
exports `KHR_lights_punctual` (directional / point / spot, linear
colour, intensity, range, spot inner cone at 0.75× outer) and
re-imports it; FBX exports one `aiLight` per scene light and
re-imports it; OBJ reports honestly that it cannot carry lights.
**Baking / IBL: deferred, not faked** (SPEC Part D decision 3):
baking needs lightmap UVs, atlas packing and a bake pass — P10/P11
work, not buildable honestly in this slice — so `light_report`
states every light is live (`baked: false`) and names the deferral.
Two real defects found by measurement while building this pillar:
the renderer's Sun direction had the wrong sign (a cube with a Sun
rendered darker than with no lights; fixed by negating the travel
direction), and assimp's FBX exporter writes a constant Intensity
of 1000.0 while its importer applies Colour × Intensity / 100, so
the written colour is pre-divided by 10 (see `TODO.md`, "Lighting —
v1.5 Pillar 4"). Still open: the Blender 5.2 check of the lit
GLB/FBX (no Blender on this host) and the Godot preview match.

### Pillar 5 — LODs

**Done Dec 8, 2026** (branch `kilnz/v1.5/lods`, op surface 143→144,
pytest 345/7, all gates green; see `TODO.md`, "LODs — v1.5 Pillar 5").
With it, v1.5 is complete except the release step (Stage 5: version
bump 0.1.0 → 1.5.0).

**Delivery format — decided at the start of this pillar, by
measurement:** separate files (`_LOD0` … `_LOD3`), one per format,
written by the new `export_lods` op. The alternative — one GLB with
a named LOD extension (MSFT_lod) — was rejected on evidence, not
taste: glTF core has no LOD concept; Blender's glTF add-on (4.4 /
5.1 manuals) does not list MSFT_lod among its supported extensions;
Godot 4 does not build LOD groups from MSFT_lod on import (it
generates its own LODs with meshoptimizer, and hand-made LODs are
used as separate nodes with visibility ranges); FBX and OBJ have no
LOD extension at all. Separate files are the only format that works
the same way in Blender, Godot, FBX, OBJ and GLB — and the only one
verifiable on this host by re-import. A single-file MSFT_lod export
was not built alongside: two half-done deliveries are worse than one
real one. `export_lods` returns a report per level (file, triangles,
ceiling, fraction, `has_uv`, `skinned`, `lights`, `dropped`).

- LOD0–3 actually ship, at the budgeted fractions (100 / 60 / 30 /
  15% of the LOD0 triangle count — counted in triangles, not faces:
  a quad face is two triangles, and counting faces would let a quad
  mesh ship a level at twice its ceiling).
- LODs are built with the QEM decimator, which is the measured
  default (clustering lost 20–79% volume; see `failures.md`).
  Each level is decimated from the original mesh, not chained from
  the previous level, so every level independently meets its own
  ceiling. Measured on the acceptance asset (sphere subdivided
  twice, 2,208 triangles): LOD1 1,324 (60%), LOD2 662 (30%),
  LOD3 330 (15%, ceiling 331).
- UVs, materials and skinning survive decimation, or the LOD is
  rejected with the reason. A LOD that silently drops its texture is
  not a LOD. This required real work, not a flag: the old
  `build_lods` welded vertices and stored positions + faces only
  (no UVs, no skin), and no exporter read `mesh.lods` at all — every
  level exported LOD0's 2,208 triangles. `decimate_qem` now carries
  per-vertex UVs, normals and skin weights through every collapse
  (UVs averaged, skin weights merged per joint and renormalised to
  1) and rebuilds the corner attributes at compaction; the old
  version dropped UVs outright and left `skin` indexed by dead
  vertices. Measured: TEXCOORD_0 + baseColorTexture + JOINTS_0 /
  WEIGHTS_0 present at every level, weights sum to 1 (max deviation
  0.0), UV deviation vs the nearest same-position original UV is
  mean 0.010 / 0.022 / 0.035 at LOD1/2/3 (max 0.50 / 0.45 / 0.40 at
  the box-projection seams, where two charts' UVs are averaged).
  Lights travel with every level (GLB `KHR_lights_punctual`, FBX
  aiLight; OBJ honestly cannot carry them, named in the report).
- Per-level `mesh_metrics.py`: 0 degenerate, 0 non-finite,
  0 non-manifold, 0 out-of-range at every level. LOD0 itself measures
  240 boundary edges on the acceptance asset (the source sphere's
  render-mesh seams — a plain export measures the same 240), while
  LOD1–3 measure 0; the LODs are watertight where LOD0 is not.
  Volume drift vs LOD0: LOD1 −0.55%, LOD2 −3.9%, LOD3 −20.2% —
  QEM holds shape at 60% and 30% and facets at 15%; no volume bound
  is claimed for LOD3.
- The `lod` op, the budget check and the export are one path, not
  three: `check_triangles(family, triangles, lod)` in `budgets.py`
  is the ceiling the exporter must meet. A level that cannot reach
  its ceiling fails with the reason (a 12-triangle cube cannot make
  a 1-triangle LOD3, and the op says so instead of shipping it).

Acceptance: one asset exported at LOD0–3; triangle counts at or under
each ceiling; per-level `mesh_metrics.py` clean; Godot switches LODs
without a visible pop beyond the documented screen-size thresholds.

Acceptance status: the export, ceiling, metrics, UV/skin/light
carriage and determinism (GLB + OBJ byte-identical across runs at
every level) are all verified by `tests/test_lods.py` (10 tests).
Still open: the Godot in-app LOD switch check (no Godot on this
host; the report documents that Godot uses hand-made LODs as
separate nodes with visibility ranges) and the Blender 5.2 check
of the LOD files (no Blender on this host; verified through Kilnz's
own re-import and assimp's).

## 5. Agent-only interface

In: JSON-RPC 2.0 over stdio, the kiln DSL, English intent, LLM, the MCP
tools (`kilnz_status`, `kilnz_ground`, `kilnz_gate`, `kilnz_budget`),
the CLI brief-to-asset path, the op journal, `replay` / `reproduce`,
and `describe` — the text view an agent uses to check its own work.

Out: no editor UI, no manual modelling surface, no human tweaking
tools. Preview PNGs stay, but only as agent verification, not as a
human canvas. `engine/src/gui/` is not a v1.5 deliverable; the render
seat becomes verification only.

Every new capability enters through the one dispatcher (`apply_op`)
plus a DSL verb plus a doc line. Never a side door. That is `TEAM.md`
rule 4 and it is a v1.5 gate, not a guideline.

## 6. Gates

Per change: `check_op_sync.py` green; full pytest suite green against
the real binary; determinism check (same scene → byte-identical GLB);
`mesh_metrics.py` clean on every exported asset.

Per pillar: the pillar acceptance above, run end to end, with commands
and verbatim outputs in the PR body. A pillar is not closed on a
claim, and a partial pillar ships as partial, named as partial
(`TEAM.md` rule 8).

Per release (v1.5): all five pillar acceptances green on the same
commit; `roadmaps/kilnz.json` and `TODO.md` updated in the same change
that closes each pillar; `README.md` claims only what is verified —
the 103-vs-126 staleness is fixed as part of v1.5, not left.

## 7. Non-goals for v1.5

- No human frontend (see §5).
- No neural text-to-3D. The host has no GPU (jnet1: i5-6300U, 15 GB
  RAM, Intel HD 520). Neural generation stays hardware-gated and
  must fail preflight loudly, per the roadmap. v1.5 is geometry,
  materials, rig, light and LOD — all CPU-real.
- No B-Rep / exact-solid kernel. That is roadmap P7, in progress
  separately (primitive orientation landed Dec 4, 2026); v1.5 does not
  block on it and does not claim it.
- No modifiers system, no render path tracer. Those are P9 and P11.
- No FBX import change beyond what Pillars 1–2 need. Import already
  works via assimp.

## 8. Vision gates (Jesse, Dec 7, 2026)

The three warnings in `VISION.md` §3 are gates, not intentions.
They run as `python3 mem20kilnz/tests/check_vision_gates.py` and are
specified in full in `SPEC-STAGES-GATES-OBJECTIVES.md` Part B:

- **V1 — No rebranding Blender.** Chasing Blender's 2,010 ops is
  just rebranding Blender (Jesse, Dec 8, 2026) — Kilnz does not
  want that. Kilnz may end up with 2k, 3k or 4k ops, but they will
  be of our own design, not copies of Blender's. No doc states
  op-count parity or a Blender clone as a goal; dispatched ops
  without a DSL verb ≤ 42. Op count is not capped.
- **V2 — No human frontend creeping back.** `gui/` is exactly
  `gui.cpp` + `gui.hpp`; `gui.cpp` ≤ 800 lines (748 at baseline);
  no new human-UI dependency. The CMake Vulkan + ImGui frontend
  found Dec 8, 2026 is grandfathered and frozen, not a deliverable.
- **V3 — No fake quality.** 0 TODO/FIXME/XXX in code;
  `check_op_sync.py` green; live textured-cube export proof —
  byte-identical twice, `baseColorTexture` + `TEXCOORD_0`, no
  Camera/Sun.

Verified Dec 8, 2026: **OK — vision gates pass.**

## 9. Known limitations to carry, not hide

- Per-material colour-space tracking (see §3). Until it lands, an
  import-then-re-export round-trip darkens. DSL-authored models are
  unaffected.
- Booleans are voxel, not exact (4.9–16.1% volume error; sphere
  difference is non-manifold). Pinned in `TODO.md` / `CONFWORK.md`.
- No morph-target / shape-key animation export; no easing beyond
  bezier; no constraint-driven animation baked into clips.
  All recorded in `TODO.md` under Animation.
- No procedural textures or displacement images in the node graph
  yet; `displace` is value-noise only.
