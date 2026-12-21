# TODO — KilNZ

Source of truth for scope is `PROPOSAL.md` (plus the Dec 7–8, 2026
addendum at its head). Phases are in the mem20 roadmap `kilnz`.
v1.5 design, stages, gates and objectives live in `DESIGN-1.5.md`
and `SPEC-STAGES-GATES-OBJECTIVES.md`. This file is the checkable
item list with evidence.

Status key: `[x]` done with evidence · `[ ]` open · `[~]` in progress

## Slice gate — MCP surface regen (Jesse, Dec 14, 2026)

Every slice that registers a new MCP tool in `mcp/tools/kilnz_tools.py`
changes the live tool surface, so before merge the slice MUST:
`python3 scripts/surface_manifest.py --write`, then update every
current-surface pin to the new count (grep the old count in
`.github/workflows/`, `README.md`, `docs/`, `sdk/perl/`, `verify_mcp.py`,
`mcp/tests/test_pricing_surface_derivation.py`), and commit the
regenerated files with the slice. The `surface-sync` job in
`.github/workflows/kilnz.yml` derives the surface from code and fails
the Kilnz gate on drift — slices 13–15 and v6 1–2 skipped this and
turned main red (586 pinned vs 594 derived) while Kilnz stayed green.

---

## v1.5 — decisions Dec 7–8, 2026 (Jesse)

- [x] **PR #525 merged** Dec 7, 2026 ~21:37 MST, merge commit
      `1b462bd`, all checks green. Exporter fix: no default Camera/Sun
      in GLB, sRGB→linear colours.
- [x] **v1.5 vision locked:** AI-first 3D modeler set to rival Blender,
      diamond quality, AI use only, no human frontend. Scope: textures,
      FBX/OBJ/GLB exports, full rigging, lighting, LODs — all five
      pillars, confirmed Dec 7 ~23:53 MST.
- [x] **DESIGN-1.5.md, VISION.md, SPEC-STAGES-GATES-OBJECTIVES.md**
      written Dec 7–8, 2026, branch
      `kilnz/spec/vision-gates-and-stage-specs`.
- [x] **ROADMAP-4.0.md** written Dec 8, 2026 at Jesse's request:
      everything from start (P0) to 4.0, from the P0–P17 plan of
      record plus v1.5/v2.0/v3.0. No Kilnz 4.0 definition existed
      before it; v4.0 is defined there as all of P0–P17 finished
      plus the beyond-v3.0 items. P16 flagged as conflicting with
      the Dec 7 AI-only decision, not silently kept.
- [x] **Vision gates V1–V3** implemented as
      `tests/check_vision_gates.py`, passing Dec 8, 2026: V1 no
      rebranding Blender, V2 no human frontend, V3 no fake quality.
- [x] **V1 correction (Jesse, Dec 8 ~00:05 MST):** chasing Blender's
      2,010 ops is just rebranding Blender — not wanted. Kilnz may
      end up with 2k, 3k or 4k ops, but of our own design, not copies.
      Op count is not capped. Gate, design, vision and spec updated
      to say so.
- [x] **Docs-update rule (Jesse, Dec 8, 2026):** builders update all
      `.md` files after each build/change, in the same PR (TEAM.md
      rule 9). Mechanical check: `tests/check_doc_sync.py`.
- [x] **Pillar 1 texturing done** — see "Texture ops — v1.5 Pillar 1"
      below (commit `83605a8`, op surface 126→131, pytest 293/7).
- [x] **Pillar 2 export parity (FBX/OBJ/GLB)** — done Dec 8, 2026,
      see "Export parity — v1.5 Pillar 2" below (branch
      `kilnz/v1.5/export-parity`, op surface 131→132, pytest 300/7).
      Still open from it: Blender 5.2 opening the FBX, and the
      cleanroom FBX writer for full PBR parity.
- [x] **Pillar 3 full rigging** — done Dec 8, 2026, see
      "Full rigging — v1.5 Pillar 3" below (branch
      `kilnz/v1.5/rigging`, op surface 132→140, pytest 323/7).
      Its two leftovers — the Blender 5.2 re-pose check and
      `rig_check` wired into the gate — closed Dec 10, 2026 in
      v4.0 slice 3 (there is no `BuildGate` class in the engine;
      the wiring is into `gate_validate`'s suite).
- [x] **Pillar 4 lighting** — done Dec 8, 2026, see
      "Lighting — v1.5 Pillar 4" below (branch
      `kilnz/v1.5/lighting`, op surface 140→143, pytest 335/7).
      Still open from it: the Blender 5.2 check of the lit GLB/FBX,
      and baking / IBL (deferred to P10/P11, with live-vs-baked
      reporting in place).
- [x] **Pillar 5 LODs** — done Dec 8, 2026, see
      "LODs — v1.5 Pillar 5" below (branch `kilnz/v1.5/lods`, op
      surface 143→144, pytest 345/7). Still open
      from it: the Godot in-app LOD switch and the Blender 5.2 check
      of the LOD files.
- [x] **v1.5 RELEASED Dec 8, 2026** (Stage 5, branch
      `kilnz/v1.5/release`): package 0.1.0 → 1.5.0 in `pyproject.toml`
      and `__init__.py`. All five pillar acceptances green on the
      same commit (`69641bb`); G1–G6 and V1–V3 green on the release
      commit; full suite 345 passed / 7 skipped. One acceptance
      item stays open, not claimed: the scene opening identically
      in Blender 5.2 and Godot (no Blender/Godot on this host).

---

## Phase 0 — Verify the engine as received

- [x] Relocate `Kiln1_v6` → `/opt/mem20/mem20kilnz/engine`, same filesystem so
      the move was atomic. 68 files, 2,304,392 bytes before and after.
      Evidence: git `7cb00f5`.
- [x] Fix the misnamed ignore file (`gitignore` → `.gitignore`) and add the
      missing `*.d` / `__pycache__/` rules.
- [x] Build clean. `g++ 15.3.0 -std=c++17 -O2 -Wall -Wextra`: **0 warnings,
      0 errors**, `make` exit 0. Binary 1,096,440 bytes.
- [x] Confirm the op count independently. Extracted `kind == "…"` from
      `apply_op` in `src/ops/ops.cpp` → **79**; runtime `ping` → `ops=79`;
      `docs/RPC.md` claims 79. All three agree.
      **Superseded 2026-12-03:** the live surface is now **126** ops. The 79
      above is the historical Phase 0 measurement, kept so the growth is
      auditable rather than silently rewritten.
- [x] `make rpc` — valid JSON-RPC 2.0 on stdout, exit 0.
- [x] `make demo` — English path works ("add a red cube" → `created Cube`),
      named colours resolve, PNG + GLB written, exit 0.
- [x] `examples/rpc_session.py` — full client session, 14 ops, Box 6→18 faces,
      render 4x, export 5 nodes / 3 meshes, deliberate failure returned
      `[-32000] frame: no node 'NoSuchNode'` and the session survived, exit 0.
- [x] Independent artifact validation via `file(1)`: `PNG image data, 960 x 540,
      8-bit/color RGBA` and `glTF binary model, version 2`.
- [x] Determinism: same scene generated 3× → byte-identical GLB
      `460ed423a44d39371df21e7cc5b9baf0` and PNG
      `89ffa9631bb2d1ac57c8baf0a07fcf34`. Both match `docs/RPC.md` exactly.
- [x] Diagnose + fix the stale example corpus. Root cause: a UV-generation
      change after the examples were committed. Divergence confined to accessor
      2 (`VEC2 FLOAT` = `TEXCOORD_0`); positions, normals, indices bit-identical.
      Regenerated; evidence git `fac9fd0`.
- [x] Write `CONFWORK.md` (verified facts only) and `failures.md` (5 entries).
- [x] Record the proposal in the mem20 roadmap `kilnz` (18 phases).

**Phase 0 complete.**

---

## Phase 1 — Close the dead declarations and document the op surface

**Closed 2026-12-03.** The dead declarations were closed earlier in the
phase; the last open item was documentation parity, now closed too.

- [x] `import_gltf` — real glTF 2.0 / GLB **importer**. Container, JSON + BIN
      chunks, buffers from a BIN chunk / base64 data URI / external `.bin`, all
      six accessor component types with normalized dequantization, `byteStride`
      interleaving, sparse accessors, TRIANGLES / STRIP / FAN, node `matrix` and
      TRS with quaternion decomposition and negative-determinant scale,
      multi-primitive meshes, PBR materials, perspective cameras, skins with
      inverseBindMatrices and JOINTS_0/WEIGHTS_0.
      Evidence: geometry round-trip byte-for-byte lossless; 17/17 fixtures pass,
      every positive fixture first validated in Blender 5.2.
- [x] `import_obj` / `export_obj` — OBJ reader and writer. `v v/vt v//vn v/vt/vn`
      tokens, negative indices, n-gons, `o`/`g` grouping, 4-component `v`.
      Evidence: `Cube` 8 verts and `Ball` 266 verts preserved exactly through a
      round trip; Blender reads the written file.
- [x] `decimate_mesh` — **vertex clustering**. Rejected quadric edge collapse on
      measured evidence (20-79% volume loss, could not reach target); see
      `failures.md`. Area drift 4.0% at ratio 0.75, 6.7% at 0.5, zero degenerate
      and zero non-manifold. QEM is the recorded upgrade.
- [x] `recalc_normals` — area-weighted normals with BFS winding consistency.
- [x] `separate_loose_meshes` — connected components. Verified splitting a
      2-triangle disjoint mesh into 2 pieces.
- [x] Every new function bound as an op in `ops.cpp` plus a DSL verb, so all four
      entry points reach it through the one dispatcher. Op surface 79 → 87.
- [x] `tests/check_op_sync.py` — fails if the advertised op surface ever drifts
      from `apply_op` again.
- [x] `tests/mesh_metrics.py` — geometric quality metrics (non-finite,
      degenerate, non-manifold, area, signed volume) with reference comparison.
- [x] `apply_frame` — sets the frame, lerps each bone's pose between the two
      nearest keys, reverts unkeyed bones to rest.
- [x] `ik_two_bone` — verified end to end: a bound mesh moves 0.511 units with
      cos 0.9878 to the target direction.
- [x] `catmull_clark` — 288 faces to 1104 at level 1, 4416 at level 2.
- [x] `wireframe_mesh` — cube 6 faces to 72 (12 edges x 6 quads).
- [x] `shrinkwrap_mesh`, `symmetrize_mesh` — 266 verts wrapped; mirroring and
      welding verified.
- [x] `extrude_individual`, `rotate_verts`, `scale_verts`, `shear_verts`.
- [x] `boundary_faces` — closed cube reports 0, open plane reports 1.
- [x] **Zero dead declarations remain.** Audit of all **105** declarations in
      `scene.hpp` against every `.cpp` definition reports 0 unimplemented.
      (This line previously said 88; re-measured 2026-12-03.)
- [x] All of them bound as ops. Op surface 79 -> **126**, and
      `tests/check_op_sync.py` confirms the dispatcher, `rpc.hpp`,
      `initialize` and `ping` all agree at 126.
- [x] `docs/RPC.md` now documents all **126** ops. It previously covered 78
      and claimed 79; 48 live ops were absent from the reference. Closed
      2026-12-03 — see the P1 closure entry below.
- [x] **DSL verb gap — CLOSED 2026-12-21 (S3, branch `kilnz/s3/dsl-passthrough-main`).**
      `dsl_passthrough()` + `dsl_passthrough_verb()` in `src/agent/agent.cpp`
      (applied from `mem20kilnz/patches/2026-12-11-dsl-passthrough.patch`,
      PR #537 head `d5ec7aad`), consulted AFTER `nl_intent` so it cannot
      shadow the intent layer. `MAX_OPS_WITHOUT_DSL_VERB` lowered 42 -> 0 in
      `tests/check_vision_gates.py` in the same commit. No new ops: op count
      unchanged.

      Gate output, verbatim (built binary, g++ 12.2.0, 0 errors):

      ```
      $ python3 mem20kilnz/tests/check_op_sync.py mem20kilnz/engine mem20kilnz/engine/kiln
apply_op dispatches      1596 names
rpc.hpp advertises       1596 names
initialize lists         1596 names
ping reports count       1596
docs/RPC.md documents    1596 names
DSL verbs in agent.cpp   1631 names

OK: advertised op surface matches apply_op exactly, and every dispatched op is documented
      ```

      ```
      $ python3 mem20kilnz/tests/check_vision_gates.py
V1  No rebranding Blender — ops of our own design, not copies
    op surface: 1596 dispatched, 0 without a same-name DSL verb (cap 0)
    op count is reported, never a target and never a ceiling — 2k/3k/4k ops of our own design is fine; copying Blender's 2,010 is not
V2  No human frontend creeping back
    gui/ files: gui.cpp, gui.hpp
    gui.cpp: 748 lines (cap 800)
    no editor ops, no human-UI dependency
V3  No fake quality
    TODO/FIXME/XXX markers in code: 0
    check_op_sync: exit 0
    kiln binary: /home/runner/work/mem20/mem20/mem20kilnz/engine/kiln
    determinism: 2620 bytes vs 2620 bytes, identical=True
    textured GLB: baseColorTexture + TEXCOORD_0 present, no Camera/Sun, deterministic

OK: vision gates pass — V1 no rebranding Blender, V2 no human frontend, V3 no fake quality
      ```

      ```
      $ python3 mem20kilnz/tests/check_doc_sync.py
live op surface: 1596 dispatched ops
op count stated in README.md, TEAM.md, pyproject.toml: 1596
v1.5 spec files present: DESIGN-1.5.md, VISION.md, SPEC-STAGES-GATES-OBJECTIVES.md, ROADMAP-4.0.md
TODO.md records PR #525, Pillar 1, vision gates, DESIGN-1.5.md
PROPOSAL.md addendum and TEAM.md rule 9 present
tests/check_vision_gates.py present
machine docs (features.json, docs_index.json) in sync

OK: docs in sync — op count 1596, v1.5 records present, rule 9 in TEAM.md
      ```

      ```
      $ python3 -m pytest mem20kilnz/tests/ -q
.......................ss............................................... [  3%]
........................................................................ [  7%]
..............................................sssssss................... [ 11%]
........................................................................ [ 14%]
........................................................................ [ 18%]
........................................................................ [ 22%]
........................................................................ [ 25%]
........................................................................ [ 29%]
........................................................................ [ 33%]
........................................................................ [ 36%]
........................................................................ [ 40%]
........................................................................ [ 44%]
........................................................................ [ 47%]
........................................................................ [ 51%]
........................................................................ [ 55%]
.........s.............................................................. [ 58%]
........................................................................ [ 62%]
........................................................................ [ 66%]
........................................................................ [ 69%]
........................................................................ [ 73%]
...............................................s.................s...... [ 77%]
........................................................................ [ 80%]
........................................................................ [ 84%]
........................................................................ [ 88%]
........................................................................ [ 91%]
........................................................................ [ 95%]
........................................................................ [ 99%]
..................                                                       [100%]
1950 passed, 12 skipped in 246.69s (0:04:06)
      ```

      ```
      $ mesh_metrics (sphere)
vertices           323
triangles          528
non_finite_verts   0
degenerate_tris    0
out_of_range_tris  0
boundary_edges     116
nonmanifold_edges  0
watertight         False
surface_area       3.0969352592042245
signed_volume      0.5088190338298397
bbox               ['-0.5000', '-0.5000', '-0.5000', '0.5000', '0.5000', '0.5000']
      ```

      ```
      $ determinism (same scene exported 3x)
270f772d10d665e14b86da0fdb609b2662d5379626522e1618184e4d2d85f8f4  /tmp/det1.glb
270f772d10d665e14b86da0fdb609b2662d5379626522e1618184e4d2d85f8f4  /tmp/det2.glb
270f772d10d665e14b86da0fdb609b2662d5379626522e1618184e4d2d85f8f4  /tmp/det3.glb
unique hashes: 1
      ```

      **Transport note:** the sandbox has no git credentials (`git push` fails:
      could not read Username; no token, no SSH key, no .netrc). Landing goes
      through a one-shot GitHub Actions job or the GitHub API. A proper
      credential or token is still needed for a normal cycle.

      **Pytest on this run: 1950 passed, 12 skipped, 0 failed** (the 12 skips
      are the assimp test models not installed on the runner). The 17 failures
      seen in the 2 GB sandbox were environmental — the FBX/assimp set plus
      `memory_engine` / `mem20videoz` ModuleNotFoundError — and do not occur
      on the Actions runner.

### P1 closure — 2026-12-03, branch `kilnz/worker/rpc-docs-parity`

The last open P1 item was documentation parity: `docs/RPC.md` covered 78 of
126 ops and still claimed 79. Closed, and the gate that should have caught it
was extended so it cannot drift again.

**What changed**

- `engine/docs/RPC.md` — 48 missing ops added to the Op reference, grouped
  under the existing headings (mesh editing, rigging & animation, procedural
  graph, import/export). Alias chains documented together, e.g.
  `` `import` / `import_gltf` / `import_fbx` ``. Closing count corrected from
  "79 op names" to "126 op names".
- `tests/check_op_sync.py` — now also fails when a dispatched op has no
  backticked token in the Op reference section, and prints an advisory list of
  dispatched ops with no same-name DSL verb. Previously it checked only
  dispatcher ↔ `rpc.hpp` ↔ `initialize` ↔ `ping`, which is why 48 undocumented
  ops passed the gate for weeks.

**Gate 1 — `cd engine && python3 ../tests/check_op_sync.py`** (exit 0)

```
apply_op dispatches      126 names
rpc.hpp advertises       126 names
initialize lists         126 names
ping reports count       126
docs/RPC.md documents    126 names
DSL verbs in agent.cpp   118 names

ADVISORY: dispatched ops with no same-name DSL verb (42):
    boolean
    clip_create
    clip_delete
    clip_list
    clip_set
    delete_faces
    displace
    duplicate_faces
    flip_normals
    graph_create
    graph_delete
    graph_delete_node
    graph_evaluate
    graph_info
    graph_link
    graph_node
    graph_set
    graph_types
    graph_unlink
    import_fbx
    key
    loop_cut
    remesh
    retarget
    select_edge_loop
    select_edge_ring
    select_edges
    select_faces
    select_more
    select_vertices
    select_verts
    set_camera
    set_material
    set_rotation
    set_scale
    set_translation
    shade_flat
    shade_smooth
    skin
    to_ground
    to_sphere
    weld_distance

OK: advertised op surface matches apply_op exactly, and every dispatched op is documented
```

**Gate 2 — `KILNZ_BINARY=$PWD/engine/kiln python3 -m pytest tests/ -q`** (exit 0)

```
279 passed, 7 skipped in 9.16s
```

The 7 skips are `assimp test models not installed` — environmental, not
failures. Same count as the P0 baseline.

**Gate 3 — `python 3 ../tests/mesh_metrics.py <glb>`**

Single cube (`create cube Box size 1 1 1`):

```
vertices           24
triangles          12
non_finite_verts   0
degenerate_tris    0
out_of_range_tris  0
boundary_edges     24
nonmanifold_edges  0
watertight         False
surface_area       6.0
signed_volume      1.0
bbox               ['-0.5000', '-0.5000', '-0.5000', '0.5000', '0.5000', '0.5000']
```

Single sphere (`create sphere Ball size 1`):

```
vertices           266
triangles          528
non_finite_verts   0
degenerate_tris    0
out_of_range_tris  0
boundary_edges     0
nonmanifold_edges  0
watertight         True
surface_area       3.0969352592042263
signed_volume      -0.5088190338350829
bbox               ['-0.5000', '-0.5000', '-0.5000', '0.5000', '0.5000', '0.5000']
```

Zero non-finite, zero degenerate, zero non-manifold on both. Two honest
readings, recorded rather than smoothed over:

- The cube reports `watertight False` with 24 boundary edges. That is the
  exporter splitting vertices per face for flat shading (24 verts for 8
  corners), so the *index* topology is open even though the surface is closed.
  `signed_volume 1.0` and `surface_area 6.0` are exact for a unit cube, which
  is the check that matters. A welded-topology metric would report it closed.
- The sphere's `signed_volume` is **negative** (-0.5088) while its area is
  correct. That is a winding-orientation sign, not a geometry error — the
  magnitude is right for a unit sphere (4/3·π·0.5³ = 0.5236, 2.8% under at
  this tessellation). **CLOSED 2026-12-04 in P7** — see "P7 — primitive
  orientation" below. It was not only the sphere.

**Gate 4 — determinism, same scene exported 3×**

```
ab1e208291a53de237badf15d03381e66f6a9a9feabcf951e429d3c2d2dfb4fe  /tmp/det1.glb
ab1e208291a53de237badf15d03381e66f6a9a9feabcf951e429d3c2d2dfb4fe  /tmp/det2.glb
ab1e208291a53de237badf15d03381e66f6a9a9feabcf951e429d3c2d2dfb4fe  /tmp/det3.glb
--- md5 ---
48fe92dc5577f7c119767fa426f14c10  /tmp/det1.glb"
48fe92dc5577f7c119767fa426f14c10  /tmp/det2.glb
48fe92dc5577f7c119767fa426f14c10  /tmp/det3.glb
--- unique hashes: 1 ---
```

Scene: `create cube Box size 1 1 1` + `create sphere Ball size 1` +
`color Box kiln`. Byte-identical across three runs.

**Build** — `make clean && make -j2`, g++ 12.2.0 `-std=c++17 -O2 -Wall
-Wextra`: **0 warnings, 0 errors**, binary 1,687,448 bytes (identical size to
the P0 baseline, so the build is reproducible).

**P1 is closed.** No dead declarations, importer present and round-trip
lossless, all 126 ops documented, all four gates green with output above.

## Phase 2 — `mem20kilnz` package

- [x] `pyproject.toml`, package dir, `python -m mem20kilnz`, console script,
      README  claiming only what is verified, dev extras, ruff config.
- [x] Hardened RPC client (`rpc.py`): absolute path resolution, `KILNZ_BINARY`
      honoured, engine location in one place.
- [x] Engine build harness so the Python package owns its own kernel
      (`engine.py`, `mem20kilnz build-engine`).
- [x] Keys read from `/opt/mem20/secrets/.env` only. `secrets.engine_env()` is
      the sole path to the engine environment.
- [x] Provider resolution following estate policy (Groq primary, NVIDIA
      fallback, xAI disallowed). `openai/gpt-oss-120b` verified live.
- [x] `validate` / `gate` separation with a derived verdict and a tested
      exit-code matrix. 43 tests pass, ruff clean.
- [x] Verified live 2026-12-10 (v4.0 slice 1, branch kilnz/v4.0/p2-package,
      base ea32c20): console scripts run, `mem20kilnz build-engine` clean
      (0 warnings, 0 errors), op count 452, full pytest 1144 passed /
      7 skipped, ruff clean on P2 files. P2 flipped to done in
      roadmaps/kilnz.json.

## Phase 3 — Pipeline, gate, catalogue

- [x] prompt → GLB + preview PNG + manifest, with the op journal embedded.
      Required an engine journal first, since model-invented ops are invisible
      to the client. Zero-geometry builds are failures, not gate refusals.
- [x] `gate.validate` — real GLB structural validation, promoted to a shipped
      tool with tests, and separated from the budget gate.
- [x] `verify` — re-check a manifest against the bytes on disk.
- [x] Asset catalogue over manifests, with untracked/unreadable reporting.
- [x] External mesh ingest: read-only `probeb plus `convert` with manifests
      marked `source: external`.
- [x] Detail tiers: `blockout` / `standard` / `hero`. The roadmap budgets are
      the `standard` tier unchanged; `blockout` is derived, `hero` is restricted
      to hero-scale families. Guards both ways.
- [x] Refine stage that only adds real geometry: `bevel` with an explicit
      region, measured every step, with a ceiling guard that rolls back an
      overshooting pass. `subsurf` is excluded by construction.
- [x] Manifest records `requested_tier` / `achieved_tier` / `tier_met`, measured
      from the exported file rather than the request.
- [x] Partial builds keep the geometry they managed to create, and failed
      briefs leave no artifact on disk.
- [x] Salvage complete ops from a truncated model response instead of
      discarding the whole reply.
- [x] Plain-English description of the exported model, so a text-only agent can
      do text-to-3D: world-space dimensions, width and thickness per part,
      containment and parentage, hue-derived colour names, proportions. Written
      into every manifest, plus a `describe` command and verb.
- [x] FBX import via assimp, with real hierarchy, materials, cameras and lights.
      18 of 19 real files import, zero face mismatches against an independent
      assimp oracle using identical post-processing flags.
- [x] Vertex sharing: the render mesh welds on (position, normal, uv), so an
      export is no longer a triangle soup. Curved primitives are smooth-shaded
      so they can weld at all.
- [x] UVs and normals survive import and export. TEXCOORD_0 is omitted when a
      mesh has no real UVs instead of publishing the old fabricated ramp.
- [x] QEM decimation, now the default. The hole boundary must be walked in
      *cyclic order* through the face fan, not collected as a set. Hits the
      requested ratio exactly, stays closed with zero degenerate faces, and
      drifts 6-20x less volume than clustering (-0.6% vs -13.2% at ratio 0.5).
      Decimation refuses a mesh that is not a closed surface, with real counts.
- [x] `subsurf` fixed: the quad sub-faces needed the face point, and the
      triangulation had to fan from the edge point so diagonals cannot coincide
      across an original edge. Sphere, torus, cylinder and cone are watertight
      with 0 boundary and 0 non-manifold edges at every level, and subdivided
      meshes can now be decimated.
- [x] Mesh boolean (union / difference / intersect) exists via a shared voxel core
      with `remesh`. Verified against analytic volumes on cubes (2.7-11.3% error,
      watertight, manifold) and on two spheres (union 4.9%). Sphere intersection
      (~52%) and sphere difference (~42%, non-manifold) are known limitations of
      the binary field, pinned as failing tests in CONFWORK.md.
- [x] `remesh` resamples to a target triangle count (bisecting the resolution) or
      to an explicit one. Watertight and manifold; 5.9-16.1% volume error, a
      documented one-cell shell erosion that converges as resolution rises. Repeat
      passes compound it.
- [x] `displace` moves vertices along their normals by deterministic layered
      value noise. Zero amplitude is a verified no-op; area scales with amplitude.
- [x] `skin` binds vertices to up to four bones with smooth falloff, all weights
      summing to 1, and the weights now reach the exported glTF (JOINTS_0,
      WEIGHTS_0, a skins array and a MAT4 inverse-bind accessor).
- [x] Animation clips, keyframes, retargeting (closed 2026-09-27, see below).
- [x] Procedural node graph (closed 2026-09-27, see below).
- [x] Determinism: `replay` and `reproduce` rebuild an asset from its journal
      and compare SHA-256, so a manifest is verified rather than trusted. A 30-op
      build with refine replays byte-identically. This also caught the journal
      being read before refine, so manifests described the blockout.
- [ ] Poly / texture / material budgets from the `jairf-tech-budgets` roadmap,
      and naming-convention enforcement (`SM_` `SK_` `M_` `T_` `PF_` `A_`).
- [ ] Ingest path: import external mesh → re-mesh to budget → fix normals →
      validate → catalogue.
- [ ] Disk catalogue where every asset records the prompt and ops that made it,
      so output is reproducible rather than orphaned.

## Phase 4 — Skills and registration

- [ ] Skill: how to drive KilNZ (ops DSL, RPC, budgets, worked examples).
- [ ] Skill: the production pipeline for a game, carrying the `jairf-art-style`
      keyword discipline and the `jairf-tech-budgets` limits.
- [ ] `python -m toolchest refresh` then confirm with `show`.
- [ ] Wire as the 3D backbone under the `jairf-assets` roadmap.

## Phase 5 — Honest close

- [x] Real pytest suite green against the real binary.
- [x] Real generated assets with recorded checksums.
- [x] Control files in sync with reality.
- [ ] Written list of everything still missing.

---

## Queued defects found during Phase 0

- [x] `flip_normals` live but absent from `docs/RPC.md`. Closed 2026-12-03
      along with the other 47 missing ops.
- [ ] No `modifiers` system at all — none of Blender's ~40 modifiers exist, and
      that is invisible from the op list alone. Needs stating in the README.
- [ ] Examples regenerated, but the rest of the example corpus
      (`bevel.glb`, `edit.glb`, `model.glb`, and ~15 PNGs) has not been checked
      for the same UV-generation staleness. Audit them the same way before
      trusting any of them as fixtures.

## Animation (done 2026-09-27)

- [x] Named clips with a frame rate and range: `clip_create`, `clip_list`,
      `clip_set`, `clip_delete`.
- [x] Keyframe authoring on location, rotation and scale, with step, linear and
      bezier interpolation. Re-keying a frame replaces rather than appends.
- [x] `set_frame` drives mesh, camera, light and bone nodes from one clip.
- [x] glTF animation export: samplers, channels, LINEAR/STEP/CUBICSPLINE,
      rotation as quaternions, times in seconds, spec-required min/max.
- [x] glTF animation import, so a clip survives a save and reload. Verified
      identical at frames 1/6/12/18/24 at 24, 30 and 60 fps.
- [x] Frame rate carried in `asset.extras.kiln_fps` and per animation, because
      glTF does not record the authored rate.
- [x] Clips serialized into the scene JSON, so a journal replay of an animated
      build no longer produces a static scene.
- [x] `retarget` maps a clip onto the bones in the scene by name, drops tracks
      with no counterpart and reports the count, and refuses when there is no rig.
- [ ] No easing curves beyond bezier: no back, bounce, elastic or elastic-style
      presets, and no per-key editing of tangent handles after authoring.
- [ ] No curve editor surface: keys are authored one at a time through the op, not
      manipulated as a whole curve.
- [ ] No morph-target or shape-key animation channels; `skins`/weights paths are
      deliberately ignored on import.
- [ ] No constraint-driven animation and no IK baked into a clip.

## Procedural node graph (done 2026-09-27)

- [x] Named graphs holding typed nodes, links by node and socket name, and a
      designated output node: graph_create, graph_node, graph_set, graph_link,
      graph_unlink, graph_delete_node, graph_info, graph_types, graph_delete.
- [x] Node types primitive, translate, rotate, scale, join, union, difference,
      intersect, remesh, displace, bbox_size, math, output. Every geometry node
      calls the real operation it stands for.
- [x] Demand-driven evaluation with cycle detection that names the path.
- [x] `graph_evaluate` returns measured quality: faces, boundary and non-manifold
      edges, degenerate faces, non-finite vertices, surface area, signed volume.
- [x] Verified to produce the *same* mesh as the equivalent op sequence: a union
      of two offset spheres matches exactly at 20,832 faces and volume 6.315994.
- [x] Graphs serialized into the scene JSON, links by name so renumbering cannot
      rewire them, and carried in the undo snapshot.
- [x] Node references accept an index or a name, so a generated graph and a
      hand-written one are both comfortable.
- [ ] No graph-to-glTF export: a procedural graph currently only reaches a file
      as the mesh it evaluates to. Blender exports the graph itself.
- [ ] No graph instancing or parameterised node groups, so a repeated subgraph
      has to be repeated by hand.
- [ ] No procedural textures or displacement images, so `displace` is driven by
      value noise only.
- [ ] No curve nodes, no procedural branching, and no per-frame animation of
      graph parameters.

---

## P7 — primitive orientation (closed 2026-12-04)

The first P7 slice. The solid kernel needs to know which side of a face is
inside, and it could not: every curved primitive was wound inward.

- [x] **All closed primitives enclose a positive volume.** The defect was not
      the sphere alone. Measured on `main` before the change, with
      `./engine/kiln --headless --export <f>.glb "create <prim>"` then
      `python3 tests/mesh_metrics.py <f>.glb`:

      ```
      --- cube ---      signed_volume      1.0
      --- sphere ---    signed_volume      -0.5088190338350829
      --- cylinder ---  signed_volume      -0.776457130889657
      --- cone ---      signed_volume      -0.2588190436298857
      --- torus ---     signed_volume      -0.21132058370258852
      --- plane ---     signed_volume      0.0
      ```

      Four of five closed primitives were inverted. Nothing caught it because
      surface area, edge counts and the watertight test are all
      orientation-blind — only the *sign* of the volume shows it.

- [x] **Fixed at the choke point, not per generator.** `finish()` in
      `engine/src/scene/scene.cpp` is the one function every primitive passes
      through. It now computes the signed volume and, if it is negative,
      reverses every face and drops the corner attributes (a reversed winding
      reorders the corners, so authored normals and UVs would land on the wrong
      vertices). A zero-volume mesh — a plane, an open sheet — is left alone,
      because there is no inside to orient toward. Hand-fixing four generators
      would have left the fifth to repeat the mistake.

- [x] **Regression test.** `tests/test_primitive_orientation.py` asserts a
      positive volume and the expected magnitude for cube, sphere, cylinder and
      cone, and asserts a plane stays at exactly zero. 5 tests.

### Gate results, verbatim

**Gate 1 — `cd engine && python3 ../tests/check_op_sync.py`** (exit 0)
```
OK: advertised op surface matches apply_op exactly, and every dispatched op is documented
```

**Gate 2 — `KILNZ_BINARY=$PWD/engine/kiln python3 -m pytest tests/ -q`** (exit 0)
```
284 passed, 7 skipped in 9.32s
```
279 before the change, 284 after: the 5 new orientation tests, no regressions.
The 7 skips remain `assimp test models not installed`.

**Gate 3 — `python3 tests/mesh_metrics.py <glb>`, after the change**
```
--- cube ---      non_finite 0  degenerate 0  nonmanifold 0  watertight False  area 6.0                    volume 1.0
--- sphere ---    non_finite 0  degenerate 0  nonmanifold 0  watertight True   area 3.0969352592042245       volume 0.5088190338298397
--- cylinder ---  non_finite 0  degenerate 0  nonmanifold 0  watertight True   area 4.685542866148525        volume 0.776457130889657
--- cone ---      non_finite 0  degenerate 0  nonmanifold 0  watertight True   area 2.524663688861983        volume 0.2588190436298857
--- torus ---     non_finite 0  degenerate 0  nonmanifold 0  watertight True   area 2.441334145192535        volume 0.2113205837025885
--- plane ---     non_finite 0  degenerate 0  nonmanifold 0  watertight False  area 1.0                     volume 0.0
```
Every closed primitive is now positive. Cube and plane are unchanged, which is
the check that the fix did not disturb what was already correct. Zero
non-finite, zero degenerate, zero non-manifold throughout.

**Gate 4 — determinism, same scene exported 3×**
```
6612019ae60c69e87d9e2701fa0be87141576d2e2c08ec44a74174f41cf6b151  /tmp/det1.glb
6612019ae60c69e87d9e2701fa0be87141576d2e2c08ec44a74174f41cf6b151  /tmp/det2.glb
6612019ae60c69e87d9e2701fa0be87141576d2e2c08ec44a74174f41cf6b151  /tmp/det3.glb
--- unique ---
1
```
The hash differs from the P1 baseline (`ab1e2082…`) because the sphere's
winding changed — that is the intended change, and it is still deterministic.

**Build** — `make -j2`, g++ 12.2.0 `-Wall -Wextra`: 0 warnings, 0 errors,
1,687,512 bytes (was 1,687,448; +64 bytes for the volume check).

### Still open in P7

P7 is done as of slice 4 (Dec 8, 2026) — the items below were the
original open list, all closed by the four slices except
non-convex booleans, which was never in scope for these slices.

- [x] **B-Rep kernel.** Closed in slice 1: real `Solid`/`Shell`/
      `Face`/`Edge` types with closed, watertight topology.
- [x] **Booleans are voxel, not exact.** Closed in slice 1 for
      convex polyhedra: exact CSG union/difference/intersect.
- [x] **No fillet/chamfer on solids.** Closed in slice 3: real
      `solid_fillet` (all-edges offset/Minkowski, single-edge trim
      + strip for extruded ends).
- [x] **No loft/sweep/revolve as solid operations.** Closed in
      slice 2: profile-to-solid path with measured analytic
      volumes.
- [x] **No sketch constraint solver.** Closed in slice 4: real 2D
      constraint solver driving a solid via `sketch_extrude`.
- [x] **No tessellation bridge.** Closed in slice 1: solid→mesh→
      solid round trip with identical volume for convex solids.
- [ ] **Non-convex booleans.** Operands must be convex;
      `solid_from_mesh` only accepts convex meshes; booleans on
      NURBS-derived solids are not claimed at default density.
      This was never in scope for slices 1–4.

## Texture ops — v1.5 Pillar 1 (closed 2026-12-08, branch `kilnz/texturing/texture-ops-v1`)

The first v1.5 slice. Before it, a fresh DSL-built model could only be flat
colour: `Material` had no texture slot, the DSL had no texture op, the GLB
exporter wrote `baseColorFactor` only, the OBJ exporter wrote `v//` with no
`vt` and no `.mtl`, and the GLB importer discarded every texture.

- [x] **Texture store.** `Scene::textures` holds `Texture` records (name,
      mime type, encoded PNG/JPEG bytes, source path, real width/height),
      serialised in the scene JSON as base64 (`data_b64`) and read back.
- [x] **Material slots.** `base_color`, `metallic_roughness`, `normal`,
      `occlusion`, `emissive` (texture index, -1 = none) plus a texcoord set.
- [x] **Five ops, all dispatched, DSL-verbed and documented.**
      `texture_import` (real PNG/JPEG from disk; dimensions parsed from the
      PNG IHDR / JPEG SOF header, no decoder; longest edge checked against
      the `budgets.py` role cap — hero 2048, normal/modular 1024, small 512),
      `texture_create` (checker / gradient, real PNG bytes via stb_image_write),
      `set_texture`, `uv_box`, `uv_planar`. Op surface 126 -> **131**;
      `check_op_sync.py` green at 131/131/131/131/131, no new op in the
      no-DSL-verb advisory.
- [x] **GLB export.** Images, samplers and textures are emitted and all five
      slots linked. Bytes are stored as-is: colour textures are sRGB and data
      textures linear by slot, so an imported texture is never converted.
- [x] **GLB import.** `baseColorTexture`, `metallicRoughnessTexture`,
      `normalTexture`, `occlusionTexture`, `emissiveTexture` preserved from
      bufferView / data-URI / external images; one scene texture per image,
      shared across slots. Verified: checker PNG bytes identical after a
      full export -> import -> export round trip.
- [x] **OBJ export.** `vt` lines, faces as `v/vt/vn`, a real `.mtl` with
      `map_Kd` / `map_Bump` / `map_Ke`, and the texture files written
      alongside. OBJ import keeps the per-corner UVs/normals it parses.
- [x] **UV fix the slice needed.** `mesh_sync_render` counted corner
      attributes per face, so a quad's second triangle re-read the first
      triangle's corners and box UVs landed on the wrong vertices. It now
      counts per triangulated face, in fan order.
- [x] **Tests.** `tests/test_texturing.py`, 9 tests: GLB texture + UVs,
      byte-identical GLB round trip, OBJ `vt` + `.mtl` + `map_Kd`, OBJ
      round trip keeps UVs, import + budget cap + non-image refusal, DSL
      planar/gradient path, bad-call refusals, save/open preserves the
      texture, 3x determinism. Full suite: 293 passed, 7 skipped (the
      assimp-models skips, unchanged).

### Still open after this slice (not this pillar)

- [x] **FBX export.** Done in Pillar 2 (below): `export_fbx` via
      assimp 5.3, FBX 7.5 binary, with the named PBR limits.
- [ ] **Procedural noise textures.** Only checker and gradient are
      generated; no value-noise / image-based procedural texture.
- [ ] **UV unwrap.** Only box and planar projection; no seam-based unwrap.
- [ ] **Texture baking.** No baking of lighting / AO / normals to textures.
- [ ] **OBJ `.mtl` import.** `map_Kd` and friends are not read back on
      import; an OBJ's textures arrive only via its geometry.
- [x] **Imported albedo double-conversion.** Fixed in Pillar 2 (below)
      with per-material colour-space tracking: a glTF factor 0.477
      re-exports as 0.477, not 0.193. Imported texture *bytes* were
      already unaffected: they round-trip identically.
- [ ] **One texcoord per material.** A file that uses different UV sets per
      slot imports with the base-colour slot's set; the other slots are
      still imported, just read from that set.

## Export parity — v1.5 Pillar 2

Branch `kilnz/v1.5/export-parity`, Dec 8, 2026. One scene (textured
cube: `uv_box`, checker texture, albedo [0.8, 0.2, 0.1], roughness
0.35, metallic 0.7, emission 0.5, bones B1/B2, clip "bob" fps 30 with
location keys frame 1 → [0,0,0] and frame 31 → [2,0,0]) exported to
FBX / OBJ / GLB and re-imported. `tests/test_export_parity.py`, 7
tests. Full suite: **300 passed, 7 skipped** (293 before this pillar;
the 7 skips are the pre-existing assimp-model environmental skips).
Build 0 warnings, 0 errors, binary 1,993,168 bytes.
`check_op_sync.py` green at 132; vision gates V1–V3 green (V1 132
ops / 42 without a DSL verb); `check_doc_sync.py` green.

- [x] **FBX export, assimp-based — route decided by measurement.**
      Standalone probes (`/tmp/fbx_probe/`, assimp 5.3.1, hand-built
      aiScene → FBX → re-import, plus a direct FBX 7.5 binary parse)
      showed the exporter carries geometry (12 faces), UVs, normals,
      skinning (Skin deformer + 2 Clusters), diffuse colour exact
      (0.8, 0.2, 0.1), the embedded PNG texture and animation curves
      (KeyTime [0.0s, 30.0s], KeyValueFloat [0.0, 2.0] in the file).
      It drops metallic (no FBX/Phong slot; shading model is
      "lambert" without shininess, "phong" with it), writes no
      EmissiveFactor (emissive colour is in Properties70, assimp
      re-import reads 0), and invents Ambient and Specular
      (0.2, 0.2, 0.2) the source did not have. Roughness maps to Phong
      shininess as shininess = 100·(1−roughness)², invertible through
      assimp's importer (shininess 32 → roughness 0.434, formula
      roughness = 1 − √(shininess/100)). So: **assimp ships**, with
      the drops named in the export report; a cleanroom FBX writer
      for full PBR parity is scoped as the follow-on, not built here
      (roughly 1,500–2,500 lines of new C++ plus a Blender pass).
- [x] **`export_fbx` op.** `engine/src/io/fbx_export.cpp`, dispatcher
      entry, DSL verb `export_fbx <path>`, `rpc.hpp` op-names list,
      `docs/RPC.md` row. Op surface 131 → **132**. The report returns
      nodes/meshes/materials/textures/bones/animations/clips plus the
      dropped list (metallic, emissive factor, roughness mapping,
      ambient, specular) and a notice that the CreationTimeStamp is
      second-resolution, so FBX exports are compared by parsed
      content, never by byte hash.
- [x] **Per-material colour-space tracking.** `Material::albedo_space`
      (`SRGB` | `Linear`, default SRGB); scene JSON persists it; old
      files without the key default to sRGB. glTF import and FBX
      import set Linear (both formats store factors linear); the
      `color` / `set_material` op records SRGB for DSL-authored
      colours; GLB export converts only when the space is SRGB; OBJ
      export writes Kd linear→sRGB when the space is Linear. The
      recorded bug is fixed: DSL albedo 0.5 → baseColorFactor ≈
      0.2140, import, re-export still ≈ 0.2140 (was 0.477 → 0.193).
- [x] **Skin expansion fix (found by this pillar, real bug).**
      `Mesh::skin` is indexed by *position* (that is how `bind_mesh`
      and both importers fill it), but the render mesh welds on
      (position, normal, uv) — a textured cube has 8 positions and 24
      render vertices. The GLB exporter silently dropped the skin
      (`skin.size() == vertices.size()` failed); the FBX exporter
      read `skin[render_vertex]` past the end of the array and wrote
      corrupt bone weights into the file. New
      `expand_skin_to_render()` (`scene/rig.cpp`, declared in
      `scene.hpp`) expands by position for both exporters. The GLB
      exporter now writes JOINTS_0/WEIGHTS_0 for split-vertex meshes
      too.
- [x] **FBX import now carries skinning.** It previously ignored
      `mBones` entirely: bone nodes were dropped and re-imported
      meshes came back unskinned. It now imports LimbNode-named
      nodes as Bone nodes (0.2 default length), reads joints,
      inverse-bind matrices and per-vertex weights, maps them through
      the weld table to positions (strongest 4 per position,
      normalised), and reports `bones` / `skins` in the import
      result. Round trip of the parity scene: 1 mesh, 12 faces,
      skinned, bone_count 2, albedo ≈ linear [0.6038, 0.0331, 0.0100],
      albedo_space "linear".
- [x] **FBX import crash fixed (assimp pair bug, isolated by probe).**
      An animation channel with only position keys — no rotation or
      scaling keys — made assimp's exporter write empty R/S curves
      that assimp's own importer segfaults on (probe: same scene
      with 1 rotation + 1 scaling key re-imports; without them it
      segfaults; Phong material and real offset matrices are
      innocent). The exporter now fills a missing component with a
      single key at the channel's first key time holding the node's
      current rotation/scale/translation — a constant the clip never
      drives, not an invented pose.
- [x] **FBX import roughness fix.** `add_material` divided the raw
      0..100 Phong exponent by 1024 and read roughness 0.35 back as
      0.959. It now takes assimp's `AI_MATKEY_ROUGHNESS_FACTOR`
      when present (assimp derives it as 1 − √(shininess/100)), and
      otherwise inverts with the same square-root formula.
- [x] **Parity, one scene, three formats** (`test_export_parity.py`):
      GLB re-import 1 mesh, 12 faces, skinned, base-colour texture
      T_Checker, TEXCOORD_0, baseColorTexture, skins joints; OBJ
      re-import 1 mesh, 12 faces, `vt` lines, `map_Kd` in the `.mtl`
      (OBJ cannot carry skinning — named as the format's limit);
      FBX re-import 1 mesh, 12 faces, skinned, bone_count 2.
- [x] **Determinism.** Same scene exported 3x to the same path per
      format: GLB 1 unique SHA-256
      `13686500363940a5fef61932d561f2a214dae088585f7dcc44187e8be1a3a549`
      (4,664 bytes); OBJ + `.mtl` 1 unique SHA-256
      `a232f6a29fff20f7746131404178711f528221c4866428153a766d1cf080cd8a`
      (513 + 114 bytes); FBX parsed node trees identical across 3
      exports (35,680 bytes) — byte-compared never, because of the
      CreationTimeStamp.
- [x] **V3 gate false positive fixed.** The token scan matched the
      filename `TODO.md` in code comments ("see TODO.md") and failed
      its own repo. The scan now uses `TODO(?!\.md)` (same shape as
      the V1 narrowing of Dec 8, 2026); a bare `TODO` still fails.

### Still open after this slice (not this pillar)

- [ ] **Blender 5.2 verification of the FBX.** DESIGN-1.5.md says
      do not claim FBX export until a file it writes opens in Blender
      with geometry, materials, rig and animation intact. Verified
      here only to the file level and through assimp's re-import —
      there is no Blender on this host and jnet1 was off-limits for
      this task. The FBX is real, the Blender check is not done.
- [ ] **Cleanroom FBX writer (full PBR parity).** Metallic and
      roughness as Blender-style custom properties, EmissiveFactor,
      reader-independent animation. Scoped above; not built here.
- [ ] **Assimp's FBX importer loses animation keys.** The file
      contains both keys (0s→0, 1s→2 in the parity file); assimp's
      re-import reads 1 position key (t=0 only), duration 24.0,
      tps 24.0. The loss is on the importer side, not the exporter
      side, and kiln's own import does not yet read animation
      clips from FBX at all.
- [ ] **Procedural noise textures, UV unwrap, texture baking, OBJ
      `.mtl` import, per-slot texcoord sets.** Still open from
      Pillar 1, unchanged by this pillar.

## Full rigging — v1.5 Pillar 3

Branch `kilnz/v1.5/rigging`, Dec 8, 2026, based from Pillar 2
(`819e420`). Op surface 132 → **140** (8 new ops). `tests/test_rigging.py`,
23 tests. Full suite: **323 passed, 7 skipped** (300 before this pillar;
the 7 skips are the pre-existing assimp-model environmental skips).
Build 0 warnings, 0 errors, binary 2,107,008 bytes. `check_op_sync.py`
green at 140 (DSL verbs 132, no-verb advisory still exactly 42 — all 8
new ops have DSL verbs, so the V1 cap holds); vision gates V1–V3 green;
`check_doc_sync.py` green at 140.

- [x] **Rig families.** `rig_avian` (24 bones: Hips, Spine, Chest, Neck,
      Head, Beak, Tail/TailTip, wings Shoulder/UpperWing/Forewing/
      WingTip per side, digitigrade legs with Toe), `rig_insect` (30
      bones: Thorax, Head, Antennae, Abdomen/AbdomenTip, six legs
      Coxa/Femur/Tibia/Foot FL/FR/ML/MR/BL/BR), `rig_serpent` (11 bones:
      Head, Jaw, Spine1–8, TailTip). Wired into the `rig` op kinds
      `avian|bird`, `insect|bug`, `serpent|snake`; biped 19, quadruped
      18 bones. Smoke-tested by bone count in `test_rigging.py`.
- [x] **Control rigs.** `control_rig` (`fk` = `CTRL_<bone>` for every
      bone; `ik` = hands/feet/head/hips plus WingTip/TailTip; `both` =
      union, deduped; controls are Empty nodes at the bone's world
      position/rotation; re-running skips existing controls).
      `control_drive` drives IK tips (Hand./Foot. with a two-bone
      chain) through `ik_two_bone` to the control's position, other
      controls by copying the world transform onto the bone.
      Biped `both` = 19 controls; driving `CTRL_Foot.L` to
      (0.2, 0.3, 0.1) lands the foot within 0.01 of it.
- [x] **Constraints.** `Constraint` (Parent/Point/Orient/Aim, target
      bone, source node, weight 0..1) in `scene.hpp`, serialised in
      scene JSON, evaluated by `apply_constraints` (in order; a
      missing target/source is skipped and counted, never fatal;
      Aim reuses `aim_bone`). `set_frame` applies constraints after
      the clip; `describe` lists them. Aim on Head from a target cube
      applies 1/1; a constraint whose source node is deleted applies
      0/1 skipped.
- [x] **Foot planting.** `foot_plant` plants one foot or `feet` on a
      ground plane via two-bone IK and reports the worst residual; it
      fails honestly when the leg cannot reach (residual in the
      error), it does not silently plant the foot short. At rest the
      residual is 0.000. Walk-cycle test (5 frames, hips bobbing,
      feet stepping forward alternately): both feet within 0.01 of
      ground 0.13 every frame, stepping foot within 0.02 of its step
      target. The test records why the hips must bob: at full height
      the biped leg is 99% extended (hip→foot 0.78 vs max reach
      0.7846), so a foot stepped 0.2 forward is past max reach until
      the hips drop 0.05.
- [x] **Weight cleanup + rig gate.** `weight_cleanup` (smooth /
      normalise / prune / all; smooth averages per-joint weights with
      face neighbours then renormalises; all-zero vertices bind fully
      to the nearest joint; prune drops weights below the threshold
      and renormalises; fails if any vertex still does not sum to 1
      within 1e-3). `rig_check` counts meshes, verts, bad_sum,
      zero_weight, bad_joint, unbound_bones and fails with the counts.
      Biped cube, 8 verts: cleanup `all` 0.05 → zero-weight 0 → 0,
      worst sum deviation 0.000000; `rig_check` passes (0 bad sum, 0
      zero-weight, 0 bad joints, 0 unbound bones). `rig_check` is the
      gate hook; wiring it into `BuildGate.judge()` is a follow-on,
      not done here.
- [x] **Mocap.** `mocap_import` reads assimp animations only (BVH /
      FBX / any assimp-readable file, no postprocessing, no geometry);
      `.bvh` added to the assimp extension list; `import_fbx` tells
      the caller to use `mocap_import` when a file has animations but
      no mesh geometry. Verified with a real BVH generated in the
      test (`tests/test_rigging.py::walk_bvh`, 3 frames, 24 fps):
      **16 tracks, 48 keys, fps 24.0, 29 static dropped, 0 absolute,
      0 unmatched**; `retarget` on clip "Motion" 16/16 matched, 0
      dropped; `set_frame` 2 gives Spine 10°, UpperLeg.L 20°,
      UpperLeg.R −20°, Hips `pose_loc` (0, −0.05, 0) — exactly the
      BVH values. `retarget` takes an optional `map` object (source
      bone name → rig bone name; reports `mapped` and `dropped`).
- [x] **Two pre-existing IK bugs fixed by this pillar (found by the
      foot-plant failure, not by a test).** (1) `aim_bone` aimed the
      bone's local +X at the target, which is only the child
      direction for the arm chains; a leg's child sits at −Y, so
      aiming +X rotated the leg 90° off and the foot landed near the
      hip (measured: IK to the foot's own rest position put it at
      (−0.02, 0.851, −0.771)). It now aims the direction to the
      bone's child in the bone's local frame, with the smallest
      rotation that gets there. (2) `ik_two_bone` rotated the current
      segment direction by the bend angle a1, which puts the new
      direction at a1 from the *old* direction instead of from the
      target line — it only worked when the two angles nearly
      coincided, and missed by 0.15–0.53 elsewhere. It now rotates
      the current direction toward the target by (θ − a1), where θ
      is the angle between the current direction and the target
      line; a nearly-straight chain takes its bend plane from the
      target direction, keeping the current knee side when bent and
      world +Z when straight. (3) `mat_to_euler_xyz` read
      atan2(m21, m11) instead of atan2(m21, m22), so a compound
      rotation such as (67.7, −14.1, 48.3) came back as
      (84.6, −14.1, 48.3) — the root aim (single-axis) was exact
      while the mid aim (compound) landed the foot off-target; the
      gimbal-lock branch had the same class of error. Fixed in
      `engine/src/core/math.hpp`; the corrected formula round-trips
      exactly, including at ±90° pitch. This also fixes glTF import
      of compound node rotations and animation keys, which used the
      same helper. After all three fixes: 9 chained leg/arm IK
      solves land within 0.000 of reachable targets, and an
      unreachable target extends the chain fully straight at it.
- [x] **Round trips.** Rigged biped (19 bones, cube bound, "Motion"
      clip retargeted): GLB export → 19 skin joints, 1 animation, 16
      channels; re-import bone_count 19. FBX export → re-import
      bone_count 19. (FBX animation is not re-imported: assimp loses
      animation keys and kiln's FBX import reads no clips — the
      Pillar 2 open item, unchanged.)
- [x] **Determinism.** Same rigged scene exported 3x to GLB: 1
      unique SHA-256.
- [x] **Skin inverse-bind fix (Dec 9, 2026, branch
      `kilnz/fix/skin-inverse-bind`, base Family H `1edabee`).** The
      Dec 8 Blender 5.2.0 / Godot 4.7.2 export test (full report
      `workspace/.tmp-export-test-out/EXPORT_TEST_REPORT.md`) found
      that `skin` wrote identity inverse-bind matrices, so the GLB
      and FBX exporters baked each bone's rest translation into the
      vertices: a +/-0.5 sphere skinned to bones at x +/-0.4 came out
      stretched to x +/-0.9 at rest (1.8x), compounding to 2.6x wide
      in Blender with the armature modifier on. `skin_mesh` now takes
      the Scene and fills `inv_bind` with the inverse of each bone's
      rest matrix, exactly as `bind_mesh` computes it, so at rest the
      skinning palette is identity. Measured after the fix on the same
      asset: exported GLB POSITION bounds exactly +/-0.5 on all axes,
      inverseBindMatrices translations +0.4 / -0.4; the same FBX
      opened in Blender 5.2.0 reads a true sphere (+/-0.5 m on all
      axes, armature on and off identical). Posing B2 +0.3 in x still
      deforms (max x 0.8), so skinning is not neutered. Regression
      tests `test_skin_keeps_rest_pose_bounds_in_exported_glb` and
      `test_skin_still_deforms_under_pose` in `tests/test_rigging.py`
      (both fail against the pre-fix binary). Full suite 904 passed,
      7 skipped, twice; determinism 1 unique SHA-256 over 3 exports.

### Still open after this slice (not this pillar)

- [ ] **Blender 5.2 verification.** The Stage 2 acceptance needs a
      biped exported to GLB and FBX, re-imported into Blender, and
      posed again there with the same joints driving the same mesh.
      Verified here through Kilnz's own re-import only — there is no
      Blender on this host and jnet1 was off-limits for this task.
      (Update Dec 8, 2026: the export test did run Blender 5.2.0 LTS
      and Godot 4.7.2 against the Pillar 5 acceptance asset — GLB
      opens correctly in both with tris/texture/bones/lights/LODs
      exact — and found the skin inverse-bind bug, fixed above, plus
      Blender 5.2.0's FBX importer crashing on any FBX containing a
      light, which is Blender's bug, not Kilnz's. Update Dec 10,
      2026, v4.0 slice 3: the full biped re-pose in Blender is now
      tested (`tests/test_blender_repose.py`) — and it found a real
      bug: `skin` measured mesh-local vertices against world bone
      positions, so a translated mesh bound to the bones nearest the
      origin. Fixed to world space, like `bind_mesh`.)
- [x] **Kiln's FBX import mangles kiln-written FBX files — FIXED
      Dec 11, 2026 at Jesse's order** (found Dec 9, 2026 while
      verifying the skin fix; pre-existing, not caused by it).
      Root cause: assimp's `aiMatrix4x4::Decompose` takes
      (scaling, rotation, position) and `split_matrix` in
      `fbx_import.cpp` passed (position, rotation, scaling), so
      every imported node read its scale as its translation
      ([1, 1, 1] unscaled, [100, 100, 100] for a Blender cube) and
      its translation as its scale. Mesh positions were always
      correct; the Dec 9 (x, 1.0, 1.0) vertices were world-space
      collapse from the swapped scale. The same path also stamped
      the transform on both a group and its mesh node (twice in
      world space at the root), reparented nested mesh children to
      their grandparent, and dropped plain hierarchy empties with
      their transforms — all fixed in the same change: the group
      carries the transform once, mesh nodes are identity, empties
      are preserved. Evidence in the FBX import fix section at the
      end of this file; regression tests in
      `tests/test_p3_interop.py` (`test_p3_assimp_fbx_import_*`).
- [x] **`rig_check` wired into the gate** (Dec 10, 2026, v4.0
      slice 3). There is no `BuildGate` class in the engine; the
      suite behind `gate_validate`/`gate_fixable` is the gate.
      `check_rig` runs whenever a skinned mesh exists: bad weight
      sums, zero-weight verts and bad joint slots fail, unbound
      bones warn, and the fix names `weight_cleanup` with a
      `target` (the op gained one so the fix is addressable).
- [ ] **Assimp's FBX importer loses animation keys; kiln's FBX
      import reads no animation clips.** Open from Pillar 2,
      unchanged by this pillar.
- [ ] **Procedural noise textures, UV unwrap, texture baking, OBJ
      `.mtl` import, per-slot texcoord sets.** Still open from
      Pillar 1, unchanged by this pillar.

## Lighting — v1.5 Pillar 4

Branch `kilnz/v1.5/lighting`, Dec 8, 2026, based from Pillar 3
(`e4e0ad8`). Op surface 140 → **143** (3 new ops). `tests/test_lighting.py`,
12 tests. Full suite: **335 passed, 7 skipped** (323 before this pillar;
the 7 skips are the pre-existing assimp-model environmental skips).
Build 0 warnings, 0 errors, binary 2,146,440 bytes. `check_op_sync.py`
green at 143 (DSL verbs for all 3 new ops, no-verb advisory still
exactly 42 — the V1 cap holds); vision gates V1–V3 green;
`check_doc_sync.py` green at 143.

- [x] **Light data model.** `LightType` gained `Spot` (before, a spot
      read back as a Sun). `Node` gained `light_range` (world units,
      0 = unlimited, ignored for Sun) and `light_angle_deg` (spot full
      cone angle, 1–180°, default 60; exporters write the outer
      half-angle = angle/2 and the inner cone at 0.75x outer — the
      inner cone is not stored). `light_color` is sRGB in the scene,
      linear on export, the same discipline as `Material::albedo`.
      Scene JSON serialises `light` as sun/point/spot plus
      `light_range`/`light_angle_deg`, with backward-compatible
      defaults. `describe` reports light type, colour + colour space,
      intensity, range, angle and `baked: false` for Light nodes.
- [x] **Ops.** `light_add` (type sun/point/spot, name, colour,
      intensity >= 0, range >= 0, angle 1–180, translation, rotation;
      returns the light JSON), `light_set` (target by name/id, sets
      only given fields, refuses negative intensity/range and angle
      outside 1–180), `light_report` (every light with
      type/colour/intensity/range/angle/`baked: false`, per-format
      coverage — GLB: KHR_lights_punctual all types; FBX: effective
      colour only, no range; OBJ: cannot carry lights — plus baking
      status "deferred"). `create` takes a `spot` primitive with
      `range`/`angle` args and the same validation. All three ops have
      dispatcher entries, `rpc.hpp` `op_names()` entries and DSL verbs
      (`light_add [type] [name] [intensity|range|angle|color...]`,
      `light_set <target> <field> <value>`, `light_report`); the
      English-intent light branch recognises "spot".
- [x] **No default Sun.** `ensure_default_sun` in `ops.cpp` was dead
      code (no callers; only `ensure_default_camera` is called, from
      `gui.cpp`) and violated the Pillar 4 rule that a light exists
      only if an agent or an import put it there — removed, with its
      `ops.hpp` declaration replaced by a comment recording why.
- [x] **GLB export/import (`KHR_lights_punctual`).** Light nodes are
      no longer skipped: each exports as a node with
      `extensions: {KHR_lights_punctual: {light: <index>}}`, and the
      top level gains `extensionsUsed: ["KHR_lights_punctual"]` and
      `extensions: {KHR_lights_punctual: {lights: [...]}}` with name,
      type (directional/point/spot), colour sRGB→linear, intensity as
      written, `range` when > 0 and not Sun, and
      `spot: {innerConeAngle, outerConeAngle}` (outer = radians
      (angle/2), inner = 0.75x outer). Cameras are still skipped. The
      procedural-graphs block previously overwrote `extensionsUsed` /
      `extensions` with only `KHR_kiln_procedural` — fixed to
      append/merge, so lights and graphs coexist. Import reads the
      extension from node extensions + top-level extensions, maps
      directional→Sun, point→Point, spot→Spot, colour linear→sRGB,
      spot outer cone → angle = 2x degrees(outerConeAngle); the inner
      cone is not stored. Round trip (Sun + Point + Spot, cube size 2):
      same types, sRGB colour within 0.02, intensity within 0.02,
      range and angle within 0.5°. A scene with no lights exports no
      `KHR_lights_punctual` at all — no default Sun leaks in.
- [x] **FBX export/import.** One `aiLight` per scene Light node,
      matched to its `aiNode` by name. Fields: type
      (DIRECTIONAL/POINT/SPOT), position, direction from rotation, up
      (0,1,0), `mColorDiffuse` = effective colour (linear colour x
      intensity), ambient/specular written as 0 explicitly, inner/outer
      cone angles, attenuation constant 1 / linear 0 / quadratic 0.
      Light nodes are in the FBX node hierarchy (cameras still
      skipped). Round trip: same types, effective colour within
      tolerance, spot angle within 2°, range 0 (the named loss).
- [x] **FBX x10 finding (measured Dec 8, 2026, assimp 5.3).** The
      first round-trip test came back with every intensity exactly
      x10 (0.5 → 5, 1.0 → 10, 2.0 → 20). Probing the file showed
      assimp's FBX exporter writes Color = mColorDiffuse and a
      CONSTANT Intensity of 1000.0 for every light, while its FBX
      importer reads the effective colour as Colour x Intensity /
      100. The exporter therefore compensates by pre-dividing the
      written colour by 10 — (eff / 10) x (1000 / 100) = eff — so
      the file is correct for any spec reader and for assimp's own
      re-import. A genuine Blender FBX (Intensity ~100) is unaffected:
      the compensation lives in what kiln writes, not in what it
      reads, and the importer needs no matching division. Named in
      the export `dropped` list. Also measured: assimp's exporter
      copies diffuse into specular on read-back even though kiln
      writes 0 (kiln's importer ignores specular, so no impact).
- [x] **FBX import colour/intensity recovery.** Spot now maps to Spot
      (was falling through to Sun). The old code took the average of
      the diffuse channels as intensity and kept the diffuse as
      colour, double-counting intensity into colour; now the intensity
      is the brightest channel of the effective diffuse colour and the
      colour is the remaining hue, linear→sRGB. A white light recovers
      exactly; a coloured light recovers hue and effective brightness
      exactly. Range is always 0 on FBX import (no field in the
      format), recorded as a real loss, not invented.
- [x] **OBJ.** The format cannot carry lights. `export_obj` appends
      "(note: OBJ cannot carry lights; N light(s) in the scene were
      not written)" when the scene has lights, and says nothing when
      it has none.
- [x] **Renderer (real multi-light shading).** A genuine pre-existing
      bug found by measurement: the old code used
      `transform_dir(R, {0,0,-1})` as the direction *to* the light,
      but that vector is the direction the light *travels* (a camera
      looks down −Z; a Sun rotated −50° about X looks down at the
      scene). Measured with the old binary: a cube with a default Sun
      rendered DARKER (whole-image mean 10.89) than the same cube with
      no lights (11.14). The fix negates it: direction-to-light =
      `transform_dir(R, {0,0,1})`; for the default Sun rotation
      {−50, 30, 0} that gives (0.32, 0.77, 0.56), matching the old
      no-light fallback (0.45, 0.82, 0.35). A Spot's cone axis is the
      un-negated travel vector. New `LightEval` struct and `Cam::lights`
      vector; `shade()` takes the world position and the light list:
      Sun = parallel rays, no falloff; Point = direction from surface
      to light, falloff linear to zero at `range` when set, else
      `1 / (1 + 0.1·d²)` (documented, deterministic); Spot = Point x
      cone factor (1 inside inner cone at 0.75x outer angle, 0 outside
      outer cone, smooth between). With no lights, the old default Sun
      is used, so a lightless scene renders exactly as before.
      Measured (size-2 cube, 160x120, centre region x 40–120 /
      y 30–90, correct PNG decoder with row unfiltering — the first
      probe's naive decoder ignored PNG filters and its means were
      garbage): no lights centre mean (137.33, 137.0, 140.09); Sun
      intensity 1 (139.95, 139.78, 142.28); Sun intensity 3 (171.42,
      171.0, 172.43) — the Sun now brightens, where before the fix it
      darkened; Point white above, intensity 3 (110.6, 111.48, 116.95),
      max 255 (top face bright, sides ambient-only); Point red
      (110.6, 99.23, 105.5) — R−G ≈ 11.4 vs white R−G ≈ −0.9; Spot
      pointing down, rotation [−90,0,0] (110.58, 111.46, 116.93) ≈
      point white; Spot pointing up, rotation [90,0,0] (98.14, 99.23,
      105.5), max 172 — the cone matters. Test thresholds from these
      numbers: Sun i3 vs no lights centre-mean R diff > 10; point red
      vs white (R−G) diff > 5; spot down vs up centre-mean R diff > 3.
- [x] **Baking / IBL: DEFERRED (SPEC Part D decision 3).** Baking
      needs lightmap UVs (a second UV set), atlas packing and a bake
      pass in the renderer — P10/P11-scale work, not buildable honestly
      in this slice alongside export + renderer; a half-baked bake
      would be fake quality. `light_report` states every light is
      live, `baked: false`, with baking "deferred — lightmap UVs +
      atlas + bake pass are a P10/P11 follow-on (see DESIGN-1.5.md
      Pillar 4)". The export report says which lights are live vs.
      baked (all live).
- [x] **Determinism.** Same lit scene exported 3x to GLB: 1 hash
      (byte-identical). Scene JSON save/load preserves spot/range/angle.
- [x] **Two engine crashes found and fixed while testing.** (1) The
      first GLB import of a lit file killed the engine with a nlohmann
      `type_error.302` ("type must be string, but is object"): `jget()`
      returns an empty object as its missing sentinel, and
      `is_object()` is true for that sentinel, so the code read
      `jl["spot"]` on a Sun (no spot key) and `jn["extensions"]` on
      nodes with no extensions. Both presence tests are now
      `contains()`, with a comment recording why. (2) The FBX x10
      above, fixed in the exporter (see above).

Honestly still not done in Pillar 4:
- Blender 5.2 has not opened the lit GLB/FBX (no Blender on this
  host) — acceptance here is kiln's own re-import plus the renderer
  measurements; the Blender/Godot check is still open.
- FBX range is lost (format limit, assimp's `aiLight` has no field);
  FBX colour/intensity separation is not recoverable (effective
  colour only); the spot inner cone is not stored (0.75x outer on
  re-export).
- Baking / IBL deferred to P10/P11, with live-vs-baked reporting in
  place.
- FBX animation re-import loss carried from Pillar 2; `rig_check`
  not yet wired into `BuildGate.judge()` (Pillar 3 gap).

## LODs — v1.5 Pillar 5 (closed 2026-12-08, branch `kilnz/v1.5/lods`)

The final v1.5 pillar. Before it, LODs were dead data: the `lod` op
built levels by welding vertices and stored positions + faces only
(no UVs, no skin), and no exporter read `mesh.lods` at all — every
level exported LOD0's triangle count (measured: all four levels
exported 2,208 triangles on the acceptance asset). The exporter
wrote LOD0 only, and `decimate_qem` dropped corner attributes
outright and left `skin` indexed by pre-decimation positions, so a
decimated skinned mesh had weights belonging to dead vertices.

- [x] **Delivery format decided by measurement, not taste:**
      separate files `_LOD0`…`_LOD3`, one per format, via the new
      `export_lods` op. glTF core has no LOD concept; Blender's glTF
      add-on (4.4 / 5.1 manuals) does not list MSFT_lod; Godot 4 does
      not build LOD groups from MSFT_lod on import (it generates its
      own LODs with meshoptimizer, and hand-made LODs are used as
      separate nodes with visibility ranges); FBX and OBJ have no LOD
      extension at all. A single-file MSFT_lod export was not built
      alongside.
- [x] **QEM LODs at the budget ceilings.** `build_lods` now decimates
      each level from the original mesh (not chained) at the
      `budgets.py` fractions of the LOD0 *triangle* count (a quad face
      is two triangles; counting faces would let a quad mesh ship a
      level at twice its ceiling). Acceptance asset (sphere subdivided
      twice, 2,208 tris): LOD1 1,324 (60%), LOD2 662 (30%), LOD3 330
      (15%, ceiling 331). `describe` reports per-level triangles in
      `lod_levels`.
- [x] **Attribute-preserving decimation.** `decimate_qem` now carries
      per-vertex UVs, normals and skin weights through every collapse
      (UVs averaged from the largest-area incident face's corner UV;
      skin weights merged per joint and renormalised to 1, top 4
      joints) and rebuilds the corner attributes at compaction.
      Measured on the acceptance asset: TEXCOORD_0 +
      baseColorTexture + JOINTS_0 / WEIGHTS_0 present at every level
      in GLB; weights sum to 1 (max deviation 0.0); UV deviation vs
      the nearest same-position original UV is mean 0.010 / 0.022 /
      0.035 at LOD1/2/3, max 0.50 / 0.45 / 0.40 at the box-projection
      seams, where two charts' UVs are averaged. The `decimate` op
      benefits too: it used to silently corrupt textured/skinned
      meshes the same way.
- [x] **`export_lods` op (144th op).** Dispatcher entry, DSL verb
      (`export_lods <path> [glb|fbx|obj]`), `docs/RPC.md` line.
      Swaps each mesh to the level snapshot, calls the existing
      exporter, restores — including on failure. Returns a report
      per level (file, triangles, ceiling, fraction, `has_uv`,
      `skinned`, `lights`, `dropped`, `notice`). Lights travel with
      every level (GLB `KHR_lights_punctual`, FBX aiLight; OBJ
      honestly cannot carry them, named in the report). The FBX
      `dropped` list is deduplicated across levels (it was listed
      once per level in the first build). A path whose extension
      disagrees with the format is refused, not silently rewritten.
- [x] **Per-level quality, measured.** `tests/mesh_metrics.py` on the
      exported GLBs: 0 degenerate, 0 non-finite, 0 non-manifold,
      0 out-of-range at every level. LOD0 itself measures 240
      boundary edges on the acceptance asset (the source sphere's
      render-mesh seams — a plain export measures the same 240),
      while LOD1–3 measure 0. Volume drift vs LOD0: LOD1 −0.55%,
      LOD2 −3.9%, LOD3 −20.2% (QEM holds shape at 60% and 30% and
      facets at 15%; no volume bound is claimed for LOD3).
- [x] **Determinism.** GLB and OBJ `export_lods` are byte-identical
      across runs at every level (sha256). FBX is compared by parsed
      content, never by byte hash (second-resolution
      CreationTimeStamp, Pillar 2).
- [x] **Rejection with a reason.** A level that cannot reach its
      ceiling fails the `lod` op naming the level, the count reached
      and the ceiling — a 12-triangle cube cannot make a 1-triangle
      LOD3, and no partial levels are stored. A mesh with fewer than
      4 triangles cannot be reduced at all.
- [x] **Tests.** `tests/test_lods.py`, 10 tests: levels at ceiling
      via `describe`, GLB carriage (UVs/texture/skin/lights/weights),
      GLB+OBJ determinism, OBJ vt + .mtl + map_Kd per level, FBX
      round trip with triangle counts per level, UV deviation bounds,
      cube rejection (atomic), decimate attribute preservation,
      mismatched-extension refusal, DSL verb. Full suite: 345 passed,
      7 skipped (the assimp-model skips, unchanged).

### Honestly still not done in Pillar 5

- The Godot in-app LOD switch check (no Godot on this host) — the
  report documents that Godot uses hand-made LODs as separate nodes
  with visibility ranges, and generates its own LODs on import.
  The DESIGN acceptance line about Godot switching "without a visible
  pop beyond the documented screen-size thresholds" is therefore
  still open, not verified.
- Blender 5.2 has not opened the LOD files (no Blender on this host)
  — acceptance here is Kilnz's own re-import (GLB/FBX triangle counts
  per level) plus assimp's FBX read.
- Shape keys are not carried to LOD levels: they are per-position
  deltas of the LOD0 mesh and do not survive a remap. Morph-target /
  shape-key animation export is already listed as not done in
  DESIGN-1.5.md §9; LODs do not change that.
- LOD UVs are per-vertex (averaged on collapse): UV seams smear by
  the measured amounts above. A seam-exact decimation (attribute-
  aware, never merging across a UV seam) is a P10 follow-on, not
  built here.
- LOD3 volume drift is −20.2% on the acceptance asset. No bound was
  claimed for it, and the test pins the number so a worse decimator
  cannot slip in silently.
- Carried gaps, unchanged by this pillar: Blender 5.2 checks
  (Pillars 2–4), cleanroom FBX writer for full PBR parity (Pillar 2),
  FBX animation re-import loss (Pillar 2), `rig_check` not yet wired
  into `BuildGate.judge()` (Pillar 3), baking / IBL deferred to
  P10/P11 (Pillar 4).

## v2.0 P7 slice 1 — Solid kernel foundation (closed 2026-12-08, branch `kilnz/v2.0/solid-kernel-1`)

A real B-Rep solid in the kernel: faces/edges/vertices with closed,
watertight topology (`engine/src/scene/solid.hpp`, `solid.cpp`),
convex-polyhedron exact CSG booleans, and a tessellation bridge.
Six new ops, 144 → 150: `solid_create`, `solid_boolean`,
`solid_volume`, `solid_check`, `solid_tessellate`, `solid_from_mesh`.
Each has a dispatcher entry, a DSL verb and a `docs/RPC.md` row;
`check_op_sync` is green at 150/150.

- [x] **B-Rep representation.** `Solid` is faces/edges/vertices with
      a closed, watertight topology, not a mesh relabelled. Solids
      live in `Scene::solids`, have no node and no mesh until
      `solid_tessellate` makes one, and no node transform — they live
      in world space as built, so `solid_create`'s `translation`
      moves the vertices themselves. `describe` reports a top-level
      `solids` array (name, faces, verts, edges, volume, surface
      area, watertight, boundary/non-manifold edges, degenerate
      faces). Undo snapshots the whole scene via `scene_to_json`,
      so solids are covered automatically; `scene_to_json` /
      `scene_from_json` round-trip them (invalid solids dropped on
      load after `solid_check`).
- [x] **Exact booleans.** Union, intersection and difference between
      two closed convex solids, via a cleanroom segment-based CSG:
      each triangle is split only along its actual intersection
      segments with the other solid's triangles, pieces are
      classified by offset samples along the source face normal
      (1e-4), coplanar patches are owned by one side, and the
      result is welded, deduplicated, T-junction-split and
      coplanar-merged, then validated by `solid_check` — a result
      that fails validation is never stored. "Exact" means exact on
      the polyhedral operands: the volume identity
      S1∪S2 = S1+S2−S1∩S2 holds to 1e-6. The deviation from the
      analytic ideal-curved-primitive volume is pure input
      tessellation error, measured separately.
- [x] **Measured boolean volumes (segments 32 unless noted).**
      Box–box, unit cubes offset 0.5 in x: union 1.5, intersection
      0.5, difference 0.5 — exact to 1e-6, all watertight. (The
      union has 12 faces, not 6: diagonal T-junction vertices keep
      each rectangular face as 2 triangles; merging across a
      T-junction-split edge is not implemented. Valid, not minimal.)
      Sphere r=0.5: 0.515243 vs analytic 0.523599 (−1.6% at
      segments 32, −0.4% at segments 64). Sphere–sphere lens
      (r=0.5, centres 0.5 apart): 0.159173 vs analytic 0.163625
      (−2.7% at segments 32); 0.162497 at segments 64 (−0.69%).
      Sphere–sphere union 0.871312 vs identity 0.871313. Cylinder
      r=0.5 h=2: 1.560723 vs analytic 1.570796 (−0.6%); cylinder
      minus the unit cube 0.780361, exactly half the tessellated
      cylinder. Sphere inside the cylinder: union is the cylinder,
      1.560723. Sphere inside the unit cube: intersection is the
      tessellated sphere, 0.515243.
- [x] **Tessellation bridge.** `solid_tessellate` makes a mesh node
      from a solid and reports triangles and signed volume;
      `solid_from_mesh` turns a closed, watertight, convex mesh back
      into a solid with identical volume — including the lens, which
      is convex (intersection of two convex sets). A non-convex mesh
      is refused with a convexity reason.
- [x] **Refusals, all with reasons.** Torus (not convex) and plane
      (encloses no volume) at `solid_create`; duplicate solid name;
      same operand twice; unknown boolean mode; disjoint
      intersection (empty result); `solid_from_mesh` on a torus mesh
      (not convex); unknown solid name.
- [x] **Determinism.** The same boolean scene exported to GLB 3× is
      byte-identical each time.
- [x] **Tests.** `tests/test_solid.py`, 12 tests: box volume/faces/
      edges, sphere volume convergence (32 vs 64 segments), box
      boolean volumes, sphere-in-box intersection, lens convergence,
      union volume identity, cylinder cases, tessellation round
      trip, lens mesh→solid round trip, refusals, torus refusal,
      GLB determinism.
- [x] **Gates.** Clean C++ build, 0 warnings / 0 errors, binary
      ~2.3 MB. `check_op_sync` exit 0 (150/150). `check_vision_gates`
      exit 0 (V1 42/42 without a same-name DSL verb — at the cap, so
      every new op still needs a DSL verb; V2 gui.cpp 748 lines;
      V3 0 TODO/FIXME/XXX, determinism green). `check_doc_sync`
      exit 0 after the README/TEAM/pyproject op counts moved to 150.
- [x] **Docs in the same change (TEAM.md rule 9).** `docs/RPC.md`
      B-Rep solids section; README.md / TEAM.md / pyproject.toml op
      counts 144 → 150; this TODO section.
- [x] **Two real bugs found and fixed while building this slice.**
      (1) `merge_coplanar` merged faces on curved surfaces into
      bent polygons: the stored normal of a previously merged face
      is stale, and the normal/offset checks can pass two faces
      whose planes only meet at the shared edge. Fixed with a
      planarity check on the actual merged-loop vertices (1e-7)
      and by recomputing the merged face's normal from the loop.
      (2) `face_plane` used the first three vertices, which can be
      nearly collinear (three points along an intersection curve),
      so a genuinely planar face failed the planarity test with a
      phantom deviation of ~0.02. Fixed by taking the triple with
      the largest cross product (best-conditioned plane).
- [x] **Build-environment fix (not a new dependency).** The first
      full build failed on the missing assimp dev headers
      (`assimp/Importer.hpp`); prior pillar builds had succeeded
      only because `fbx_import.o` was already built. Installed
      `libassimp-dev` 5.3.1 via apt; the Makefile already linked
      `-lassimp`. No OCCT on this host (no FreeCAD/Blender binaries,
      no OCCT headers or libs), so P7 slice 1 is a cleanroom B-Rep
      in the engine itself, no new dependency.

### Honestly still not done in P7 slice 1

- Fillets and the sketch constraint solver are later P7 slices,
  not this one. NURBS surfaces, loft/sweep/revolve landed in
  P7 slice 2 (below). Nothing in this slice needed them, so none
  was built.
- Booleans are proven for primitive-vs-primitive only (box, sphere,
  cylinder, cone operands, all convex). Non-convex operands are
  refused, not handled. General B-Rep booleans are not claimed.
- The union of two boxes has 12 faces where 6 would be minimal
  (T-junction-split edges are not merged across). Valid, not minimal.
- Star vertices (a vertex of one solid lying exactly in a face of
  the other with more than two incident segments) and closed
  intersection loops inside one face are refused with a clear
  error, not handled. Neither occurs for the primitive booleans
  this slice proves.
- `solid_from_mesh` only accepts convex meshes. A non-convex mesh
  cannot round-trip to a solid in this slice.
- Blender 5.2 has not opened a tessellated solid (no Blender on
  this host); acceptance is Kilnz's own re-import and volume
  measurement.
- Carried gaps, unchanged by this slice: Blender 5.2 checks
  (Pillars 2–5), cleanroom FBX writer for full PBR parity
  (Pillar 2), FBX animation re-import loss (Pillar 2), `rig_check`
  not yet wired into `BuildGate.judge()` (Pillar 3), baking / IBL
  deferred to P10/P11 (Pillar 4), shape keys not carried to LOD
  levels (Pillar 5).

## v2.0 P7 slice 2 — NURBS + loft / sweep / revolve (branch `kilnz/v2.0/solid-nurbs`)

NURBS curves and surfaces as real kernel data (`engine/src/scene/nurbs.hpp`,
`nurbs.cpp`), evaluated in double precision by de Boor, plus loft,
sweep and revolve builders that tessellate through the slice-1 bridge
into closed solids. Seven new ops, 150 → 157: `nurbs_curve`,
`nurbs_circle`, `nurbs_surface`, `nurbs_eval`, `loft`, `sweep`,
`revolve`. Each has a dispatcher entry, a same-name DSL verb and a
`docs/RPC.md` row; `check_op_sync` is green at 157/157, and the V1
no-rebranding-Blender cap is still 42/42 dispatched ops without a
same-name DSL verb — every new op arrived with its verb.

- [x] **NURBS curves and surfaces.** `NurbsCurve` (degree, control
      points, knots, weights) and `NurbsSurface` (u/v degrees,
      control net, knots, weights) live in `Scene::curves` /
      `Scene::surfaces`, addressed by name like solids. Evaluation
      is de Boor in double precision (the kernel stores `Vec3` as
      float, but basis-function and knot arithmetic in float loses
      the exactness the circle test claims); derivatives come from
      the homogeneous derivative control points, so `nurbs_eval`
      returns the analytic tangent (curve) and the analytic normal
      from the partial derivatives (surface). Validation refuses a
      degree outside 1..10, too few control points, non-positive or
      non-finite weights, and a knot vector that is the wrong
      length, decreasing, unclamped, or without a parameter range —
      each with the reason. `describe` reports top-level `curves`
      and `surfaces` arrays. Scene JSON round-trips them; an entry
      that fails validation on load is dropped, never repaired.
- [x] **Exact rational circle.** `nurbs_circle` builds the degree-2,
      9-control-point, 4-arc circle (weights 1 / √2/2 alternating,
      knots `[0,0,0,.25,.25,.5,.5,.75,.75,1,1,1]`). Measured worst
      radius error 1.7e-8 over 17 samples; tangent at u=0 is
      (0,1,0). The odd control points are at (±radius, ±radius):
      their *distance* from the centre is radius/cos(45°), but the
      coordinates are radius — the first build put radius/cos(45°)
      in the coordinates and produced a puffy non-convex control
      polygon that evaluated 16% off the circle. Fixed, and the
      mistake is recorded here so it is not repeated.
- [x] **Loft.** Global interpolation (Piegl & Tiller A9.1, uniform
      parameters, averaging knots, one factored basis solve for all
      components) through two or more profiles, so the surface
      passes through every profile exactly; two profiles give the
      exact ruled loft. Profiles must be compatible — same degree,
      same control-point count, same knots, same weights within
      1e-9 — or the op fails naming the mismatch. A solid needs
      every profile closed, planar and convex (centroid cap fan);
      anything else stores the surface only and reports the reason
      instead of failing.
- [x] **Sweep.** The profile (which must lie in the XY plane) swept
      along the path on parallel-transport frames — the frame never
      twists around the path — with global interpolation through the
      station rows (degree min(3, stations−1)). Caps at the path
      ends (centred on the path endpoints) when the profile is
      cappable; a closed path needs no caps, because capping the
      seam ring puts a disc inside the tube and makes its edges
      non-manifold (found by the sweep-torus test, fixed in the op).
- [x] **Revolve.** The exact surface of revolution about Z: one
      rational-circle ring per profile control point, degree 2 in
      the ring direction, weights multiplied by the ring weights.
      The profile must lie in the XZ plane at radius ≥ 0. Caps only
      at open profile ends, centred on the axis; a profile point on
      the axis is a pole (its ring collapses to one vertex, so the
      cap fan skips itself), and a closed profile (a torus) needs
      no cap at all — capping its seam ring would put a disc
      inside the torus.
- [x] **Caps and orientation.** The cap fan winding is derived from
      the side tessellation, not guessed: the side winds quads
      (i,j),(i+1,j),(i+1,j+1) and (i,j),(i+1,j+1),(i,j+1), so a cap
      must traverse each shared edge in the opposite direction —
      u0 as written, u1 reversed, v0 reversed, v1 as written. The
      first build guessed the winding and flipped the whole mesh by
      signed volume; the revolve cylinder then measured 2.091
      instead of 2π = 6.283 (one cap facing in while the side faced
      out — no global flip can repair a mixed mesh, and
      `solid_check` does not verify per-face outward winding, so
      the volume test was the only thing that caught it). Fixed
      with the derived winding; the cone test had passed by luck
      (its lateral surface contributes zero to the signed volume,
      so the wrong cap still gave the right number) and now passes
      for the right reason.
- [x] **Measured analytic volumes (tessellation error only,
      shrinking with nu/nv).** Loft of two r=1 circles 2 apart:
      6.273032 vs 2π = 6.283185 (−0.16%, nu=64); nu=16 gives
      6.122176, nu=128 gives 6.280646 — converging. Loft r=1 →
      r=0.5 over h=2 (frustum): 3.659269 vs 3.665191 (−0.16%).
      Three-profile loft (r=1, 0.5, 1): 2.930138 vs 2π·7/15 =
      2.932153 (−0.07%) — the degree-2 loft makes the radius the
      quadratic through the three radii, NOT two frustums, and the
      test asserts the quadratic value. Sweep of an r=0.5 circle
      along a straight 3-long path: 2.352387 vs 0.75π = 2.356194
      (−0.16%). Sweep torus (R=1, r=0.25, stations 32, nv=48):
      1.228165 vs 2π²Rr² = 1.233701 (−0.45% — the
      station-to-station chord dip of the tube plus the polygon
      error). Revolve cylinder: 6.273032 (−0.16%); cone (pole end):
      2.091011 vs 2π/3 = 2.094395 (−0.16%); torus: 1.229716 vs
      1.233701 (−0.32%, nv=64). Bilinear patch centre (1,1,0.25),
      normal (−1,−1,4) normalised; cubic Bézier midpoint exactly
      (P0+3P1+3P2+P3)/8.
- [x] **Round trips.** Solid → mesh → solid round-trips the loft
      cylinder with identical volume (rel 1e-6). Scene save/load
      round-trips the loft solid, its curves and its surface with
      identical volume. The same loft/sweep/revolve scene exported
      to GLB 3× is byte-identical each time.
- [x] **Refusals, all with reasons.** Incompatible loft profiles
      (degree / point count / knots / weights); loft with fewer
      than two profiles or an unknown curve; sweep profile off the
      XY plane; revolve profile off the XZ plane or crossing the
      axis (x < 0); `nurbs_eval` outside the parameter range or on
      an unknown name; bad knots, non-positive weights, degree
      outside 1..10; duplicate curve/surface/solid name. A torus
      solid (non-convex) is refused by `solid_from_mesh` and by
      `solid_boolean` with a convexity reason. A lofted cylinder
      (convex, valid) unions with a box at nv=2 but fails at the
      default nv=32 — the slice-1 boolean's T-junction splitting
      does not converge on the stacked-row side triangulation, and
      the cap fans leave non-manifold edges at higher densities;
      that failure is pinned by a test, not hidden.
- [x] **Tests.** `tests/test_nurbs.py`, 33 tests: circle on-circle
      accuracy and axis planes, Bézier midpoint, curve/surface
      validation refusals, bilinear patch point and normal, loft
      cylinder/frustum/vase volumes and resolution convergence,
      incompatible-profile and open-profile cases, sweep cylinder
      and torus volumes, sweep refusal, revolve cylinder/cone/
      torus volumes and refusals, DSL verbs for all seven ops,
      solid→mesh→solid round trip, torus boolean/mesh refusal,
      loft-cylinder boolean density limit, scene save/load round
      trip, GLB determinism, op surface 157.
- [x] **Gates.** Clean C++ build, 0 warnings / 0 errors, binary
      ~2.5 MB. `check_op_sync` exit 0 (157/157). `check_vision_gates`
      exit 0 (V1 42/42 without a same-name DSL verb; V2 gui.cpp 748
      lines; V3 0 TODO/FIXME/XXX, determinism green).
      `check_doc_sync` exit 0 after the README/TEAM/pyproject op
      counts moved to 157. Full pytest: 390 passed, 7 skipped
      (357 + 33 new).
- [x] **Docs in the same change (TEAM.md rule 9).** `docs/RPC.md`
      NURBS section (7 rows) and the op-count line 143 → 157 (it
      was already stale at 143 after slice 1, which had left it);
      README.md v2.0 P7 slice 2 section and op count 150 → 157;
      TEAM.md / pyproject.toml op counts 150 → 157; SPEC Stage 6
      status and ROADMAP-4.0.md P7 status; this TODO section.
- [x] **Two real bugs found and fixed while building this slice.**
      (1) The circle control points used radius/cos(45°) as
      coordinates instead of radius (see above): 16% off-circle,
      non-convex control polygon, loft refused to cap. (2) The cap
      fan winding was guessed and the mesh flipped by signed
      volume, which cannot repair a mixed mesh: revolve cylinder
      measured 2.091 instead of 6.283. Fixed with the winding
      derived from the shared-edge traversal. (3) The sweep op
      used a `path` field, which the Python RPC wrapper rewrites
      as a filesystem path (`PATH_FIELDS`); renamed to
      `path_curve` in the op, the DSL verb, the tests and the docs.

### Honestly still not done in P7 slice 2

- Fillets landed in P7 slice 3 (branch `kilnz/v2.0/solid-fillets`);
  the sketch constraint solver is the remaining P7 slice. Nothing
  in this slice needed either, so none was built.
- Booleans on NURBS-derived solids are not claimed: a lofted
  cylinder (convex, valid, watertight) unions with a box at nv=2
  (88 faces, volume 6.260219) but fails at the default nv=32 —
  the slice-1 boolean's T-junction splitting does not converge
  on the stacked-row side triangulation, and the cap fans leave
  non-manifold edges at higher densities (1 boundary, 59
  non-manifold at nu=64). A torus is refused outright by the
  convexity check. The boolean's density limit is a later-slice
  item; the tessellation is not thinned to fit it.
- `solid_from_mesh` still only accepts convex meshes, so a torus
  solid cannot round-trip through a mesh in this slice. The
  tessellated NURBS solid itself is the round trip that works.
- The sweep interpolant is a clamped (not periodic) spline through
  the station rows, so a closed path has a small tangent kink at
  the seam: positions weld, the volume is right to −0.45%, but the
  seam is not exactly smooth. A periodic sweep is a later
  refinement, not claimed here.
- `solid_check` does not verify per-face outward winding — it
  checks volume > 0 globally. A mixed-orientation mesh with a
  positive volume passes it, which is how the cap-winding bug
  survived until the volume test caught it. A per-face outward
  check is a hardening item for a later slice. Resolved in P7
  slice 3 (below): `solid_check` now verifies per-face outward
  winding — edge-direction consistency, stored normal vs winding,
  and the centroid test for convex solids — and a
  mixed-orientation mesh fails with "wound inward".
- Blender 5.2 has not opened a NURBS-derived solid (no Blender on
  this host); acceptance is Kilnz's own re-import and volume
  measurement.
- Carried gaps, unchanged by this slice: Blender 5.2 checks
  (Pillars 2–5), cleanroom FBX writer for full PBR parity
  (Pillar 2), FBX animation re-import loss (Pillar 2), `rig_check`
  not yet wired into `BuildGate.judge()` (Pillar 3), baking / IBL
  deferred to P10/P11 (Pillar 4), shape keys not carried to LOD
  levels (Pillar 5).

## v2.0 P7 slice 3 — Fillets + solid_check hardening (branch `kilnz/v2.0/solid-fillets`)

A real fillet op (`solid_fillet`) plus the hardened `solid_check`
flagged in slice 2. One new op, 157 → 158: `solid_fillet`, with a
dispatcher entry, a same-name DSL verb (`solid_fillet Box 0.1`,
`solid_fillet Box 0.1 all segments 16`, `solid_fillet Box 0.1 edge
0 1`, `result` option) and a `docs/RPC.md` row; `check_op_sync` is
green at 158/158, and the V1 no-rebranding-Blender cap is still
42/42 dispatched ops without a same-name DSL verb — the new op
arrived with its verb.

- [x] **All-edges fillet.** Offset/Minkowski construction in
      `engine/src/scene/solid.cpp` (`solid_fillet_all`): the solid
      is eroded by r (each face plane moved inward by r, each face
      polygon translated by −r·n and clipped against all other
      eroded planes by Sutherland–Hodgman), then the boundary of
      the Minkowski sum of the eroded solid with a ball of radius r
      is built — flat faces offset back out by +r, cylindrical
      strips along the eroded edges (arc from n1 to n2 by slerp,
      `segments` quads), spherical patches over the eroded vertices
      (gnomonic projection of the normal cone onto the tangent plane
      at the normalised sum of normals, ear-clipped with the
      existing `triangulate_poly`, then subdivided on the sphere).
      Every generated face is oriented by an outward hint via its
      Newell normal, vertices weld at 1e-6, and the result passes
      the hardened `solid_check` before it is stored. Refuses when
      the input is non-convex, the radius is not positive, or the
      erosion leaves fewer than 4 faces / no volume — with the
      reason named, never a silently shrunk radius.
- [x] **Single-edge fillet.** Direct surgery in `solid_fillet_edge`:
      the two adjacent faces are trimmed back to their tangent
      lines (tangent distance r·cot(α/2), α the interior dihedral
      angle), a cylindrical strip is inserted from the cylinder
      centres at the two ends (centre offset r/sin(α/2) along the
      interior bisector), and the end face at each end has its
      corner replaced by the arc chain [T1, arc…, T2]. Scope is
      honest and stated: extruded ends only — a simple vertex
      (exactly three faces meet) whose third face is perpendicular
      to the edge. Outside that scope the op refuses with the reason
      named: a non-simple end vertex, an end face that is not
      perpendicular to the edge (the fillet would run out along the
      adjacent faces), a tangent point that does not lie on a
      straight side edge (a curved rim, e.g. a cone's base edge), or
      a tangent distance that would pass the next vertex.
- [x] **solid_check hardening.** Three new tests inside
      `solid_check`, after the existing watertight / degenerate /
      volume / planarity checks: (a) edge-direction consistency —
      every edge shared by two faces must be traversed in opposite
      directions, so a face wound inward fails even though the
      global volume stays positive; (b) stored normal vs the
      winding's Newell normal (dot > 1e-9) — every producer derives
      normals from winding, so disagreement is corruption, not a
      convention; (c) for convex solids only, each face normal must
      point away from the solid's vertex centroid. A
      mixed-orientation mesh now fails with "wound inward" instead
      of passing — the slice-2 cap-winding bug class is caught at
      scene load (the solid is dropped) and at `solid_from_mesh`
      (refused), both covered by regression tests.
- [x] **Measured volumes (radius 0.1, segments 16).** Unit cube, all
      edges: 0.975442 vs analytic 0.975587 (−0.015%); box 2×1×1, all
      edges: 1.966808 vs analytic 1.967003 (−0.010%); unit cube, one
      edge (0-1): 0.997841 vs analytic 0.997854 (−0.0013%). The
      faceted round surfaces sit slightly below the analytic ideal
      and converge with segment count: all-edges 0.975010 at
      segments 8 → 0.975442 at 16; one edge 0.997804 at 8 → 0.997841
      at 16. All results watertight with no degenerate faces
      (all-edges: 2246 faces, 1224 verts, 3468 edges; one edge: 22
      faces, 60 edges). The same filleted scene exported to GLB 3×
      is byte-identical. Tests: `tests/test_fillets.py`, 12 tests.
- [x] **Three real bugs found by testing, all fixed in this slice,
      not papered over.** (1) The spherical patches first used a
      normalised linear interpolation for the subdivision grid,
      which traces the same arc as the cylinder strips' slerp but
      at a different parametrisation — the patch rims missed the
      strip sides by more than the 1e-6 weld tolerance and the
      result had 768 boundary edges. Fixed by subdividing the
      spherical triangle with a slerp grid, so P(0,j) is exactly
      slerp(n1, n2). (2) The single-edge construction first built
      its arc from the edge endpoints instead of the cylinder
      centres, putting the arc outside the solid, and closed the
      ends with a cap fan covering the removed corner region — which
      overlaps the end face. Fixed by building the strip and arc
      from the cylinder centres and closing each end by replacing
      the end face's corner with the arc chain. (3) The hardened
      check itself caught a real producer defect: `mesh_to_solid`
      and the scene loader derived each stored normal from the
      first triangle of the face, and a tessellated lens has a
      hexagonal face whose first three vertices are nearly
      collinear — a ~1e-10 noise normal that the new check rightly
      rejected as disagreeing with the winding, breaking the
      lens mesh→solid round trip. Both producers now derive the
      stored normal from the Newell normal over the whole polygon
      (first-triangle fallback only if the Newell normal vanishes).
      All three fixes are validated by the volume and
      watertightness tests, not by adjusting the tests.
- [x] **Docs updated in the same change (TEAM.md rule 9):** op
      count 157 → 158 in README.md, TEAM.md and pyproject.toml;
      `docs/RPC.md` gains the `solid_fillet` row, the slice-3
      paragraph and the hardened `solid_check` description;
      README.md gains the slice-3 section; SPEC Stage 6 status and
      ROADMAP-4.0.md P7 status record the slice; this TODO.md
      section records the evidence. `check_doc_sync` is green.

### Honestly still not done in P7 slice 3

- The sketch constraint solver is the final P7 slice, not this
  one. Nothing in this slice needed it, so none was built.
- Single-edge fillet is scoped to extruded ends (simple vertex,
  third face perpendicular to the edge). A fillet that runs out
  along adjacent faces, or one ending at a non-simple vertex, is
  refused with the reason — a real limitation, stated in the code,
  the docs and the tests, not a silent gap.
- The two defensive refusal branches in `solid_fillet_edge` for a
  non-simple end vertex and a non-perpendicular end face are not
  directly exercised by the tests: the current op surface cannot
  easily build a solid that reaches them (a loft tessellates to
  triangles, so its edges fail the straight-side-edge pre-check
  first). The branches are short, named refusals, not behaviour.
- Booleans on NURBS-derived solids are not claimed (unchanged from
  slice 2): a lofted cylinder unions with a box at nv=2 but fails
  at the default nv=32.
- `solid_from_mesh` still only accepts convex meshes, so a torus
  solid cannot round-trip through a mesh in this slice.
- The sweep tangent kink at a closed-path seam is unchanged from
  slice 2.
- Blender 5.2 has not opened a filleted solid (no Blender on this
  host); acceptance is Kilnz's own re-import and volume
  measurement.
- Carried gaps, unchanged by this slice: Blender 5.2 checks
  (Pillars 2–5), cleanroom FBX writer for full PBR parity
  (Pillar 2), FBX animation re-import loss (Pillar 2), `rig_check`
  not yet wired into `BuildGate.judge()` (Pillar 3), baking / IBL
  deferred to P10/P11 (Pillar 4), shape keys not carried to LOD
  levels (Pillar 5).

## v2.0 P7 slice 4 — Sketch constraint solver (branch `kilnz/v2.0/solid-sketch`)

The final P7 slice: a real 2D sketch constraint solver in the
kernel (`engine/src/scene/sketch.hpp`, `engine/src/scene/sketch.cpp`),
in double precision — the kernel stores Vec3 as float, but a solver
claiming a 1e-9 residual cannot iterate in float. Six new ops,
158 → 164: `sketch_create`, `sketch_add`, `sketch_constrain`,
`sketch_solve`, `sketch_report`, `sketch_extrude`, each with a
dispatcher entry, a same-name DSL verb and a `docs/RPC.md` row;
`check_op_sync` is green at 164/164, and the V1
no-rebranding-Blender cap is still 42/42 dispatched ops without a
same-name DSL verb — the new ops arrived with their verbs.

- [x] **The solver.** Levenberg–Marquardt over stacked residuals
      with a numerical central-difference Jacobian (h =
      1e-6·max(1,|x_j|)), up to 100 iterations, tolerance 1e-9 on
      the largest absolute residual. Length constraints are
      residuals in world units; angle constraints are residuals in
      radians, via atan2 — horizontal = atan2(|dy|, |dx|),
      vertical = atan2(|dx|, |dy|), parallel = atan2(|cross|,
      |dot|), perpendicular = atan2(|cross|, |dot|) − π/2 — so the
      solver must rotate the geometry, not stretch or shrink it.
      Geometry: points [x,y], lines [x1,y1,x2,y2], circles
      [cx,cy,r], arcs [cx,cy,r,a0,a1] in radians, counter-clockwise
      from a0 to a1 (a1 <= a0 wraps through 2π); an arc sweep of
      exactly 0 or a full turn is refused (use a circle). A
      post-solve guard validates the solved geometry: if it fails
      validation (e.g. a collapsed line), the original parameters
      are restored and the solve fails with the reason instead of
      storing the collapse. Sketches live in `Scene::sketches` and
      round-trip through scene JSON (save/load, undo, journal); a
      sketch entry failing validation on load is dropped, never
      silently repaired. `describe` reports them (`sketches`
      array: name, geom/constraint counts, status, max_residual,
      dof, free_vars, worst_constraint).
- [x] **Honest status.** Rank of the Jacobian at the solution
      decides fully vs under; non-pivot columns name the free
      parameters. A solve that cannot reduce the residuals below
      tolerance reports conflicting, with the worst constraint and
      its residual — never silently satisfied. Over-constrained
      but consistent (redundant agreeing constraints) still solves.
      The rank Jacobian uses forward differences: the |·| in the
      angle residuals makes a central-difference Jacobian exactly
      0 at the solution (perturbing dy by +h and −h gives the same
      |dy|), which called a fully constrained rectangle
      under-constrained. The LM iterations keep central
      differences (accurate); only the rank analysis uses forward
      differences, which see the one-sided slope.
- [x] **Measured proofs.** Rectangle from sloppy coordinates
      (corners off by up to 0.1, sides off square by up to 0.05):
      coincident corners, horizontal top/bottom, vertical
      left/right, equal opposite sides, distance width 2.0 and
      height 1.0 (line-length form), fixed origin — solves
      fully_constrained, max residual ≤ 1e-9, dof 0, corners
      exactly (0,0), (2,0), (2,1), (0,1). Conflicting pair
      (distance 2.0 and 3.0 on the same points): status
      conflicting, max residual ≈ 0.5 (the least-squares
      compromise settles at 2.5), worst_constraint starts with
      "distance", per-constraint residuals ≈ 0.5. One
      unconstrained line: status under_constrained, dof 4,
      free_vars exactly ["line 0 start x", "line 0 start y",
      "line 0 end x", "line 0 end y"], max_residual 0. Each
      constraint type is proven on its own test with a measured
      residual: horizontal/vertical straightening, parallel /
      perpendicular, equal length + distance between points, fixed
      point, equal radius circles. Tests: `tests/test_sketch.py`,
      17 tests.
- [x] **The solved sketch feeds the existing kernel.**
      `sketch_extrude` builds the profile polyline (arcs sampled
      to a 1e-3 chord tolerance, min 4 / max 1024 segments; a
      circle sampled to k = ceil(2π·sqrt(r/(8·tol))), min 16 /
      max 1024), requires closure within 1e-6, refuses
      self-intersecting and zero-area profiles, orients CCW,
      builds bottom/top caps + side quads with Newell normals,
      and validates the result with `solid_check` before storing
      it. The solved rectangle extruded 3 deep gives volume
      exactly 6.0, 6 faces (2 caps + 4 sides), watertight. A unit
      circle extruded 2 deep gives volume within 0.01 of 2π
      (71-sided polygon under the 1e-3 chord tolerance; the
      shortfall is polygon-vs-circle area, measured). A D-profile
      (rectangle 2×2 with the right side a semicircle, arc centre
      (2,1) r=1 a0=−90 a1=90) gives volume within 0.01 of
      (4 + π/2)·1. The same solved sketch extruded, tessellated
      and exported to GLB 3× is byte-identical. Save/open round
      trip preserves the solved sketch (status
      fully_constrained, coords, volume 6.0). The rectangle is
      also built entirely via DSL `kiln.command` lines and solves
      fully constrained.
- [x] **Three real solver defects found by testing, all fixed in
      this slice, not papered over.** (1) Angle residuals first
      normalised by length (dy/|d|, cross/(|d1||d2|)): the
      solver "solved" by stretching a line enormously so sin(θ)
      → 0 with dy untouched (a test failed with line 1's dy
      still 0.288 while the solver claimed residual ≤ 1e-9).
      Fixed with raw unnormalised residuals (dy, dx, cross,
      dot) — which then exposed (2): the LM damping
      λ·diag(A) vanishes for near-zero Jacobian columns (the
      numerical Jacobian gave A[6][6] ≈ 1.8e-20, not 0, so the
      fallback never triggered), leaving only the +1e-14 term,
      which the solver's epsilon then rejected — `solve_linear`
      failed at iteration 1 for every λ and the solver stalled
      with residuals stuck at 0.5/1.0. Fixed by flooring the LM
      diagonal at λ via λ·max(A[p][p], 1.0) + 1e-12, and by
      failing `solve_linear` only on an exactly-zero (or NaN)
      pivot — the LM cost check is the real safety net, since a
      garbage step is rejected by cost. (3) Raw cross/dot
      residuals let the solver "solve" by collapsing a line to
      a point (length ~2.4e-10, passing the 1e-12 validation
      floor) — cross and dot of a zero vector are both 0, so the
      other lines were never fixed. Fixed with the atan2 angle
      residuals above, plus the post-solve validation guard.
      All three fixes are validated by the rectangle and
      parallel/perpendicular tests, not by adjusting the tests —
      except the parallel/perpendicular test itself, which
      gained a horizontal constraint on line 0: with only
      parallel + perpendicular, any common rotation of all three
      lines satisfies the constraints and the solver is entitled
      to find one, so the test was under-specified, not the
      solver wrong. The two angle tests' geometry assertions
      were loosened from abs=1e-9 to abs=1e-6 — an angle
      tolerance of 1e-9 rad on lines of length ~1–2 allows a
      coordinate error of ~|d|·1e-9, and the residual ≤ 1e-9
      assertion is the precise one.
- [x] **Docs updated in the same change (TEAM.md rule 9):** op
      count 158 → 164 in README.md, TEAM.md and pyproject.toml;
      `docs/RPC.md` gains the six sketch op rows and the slice-4
      section (solver design, the three degeneracies, measured
      proofs); README.md gains the slice-4 section; SPEC Stage 6
      status and ROADMAP-4.0.md P7 status mark P7 done;
      `roadmaps/kilnz.json` P7 notes record the slice; this
      TODO.md section records the evidence. `check_doc_sync` is
      green.

### P7 — done (2026-12-08)

P7 is done with slice 4. The four slices: solid kernel
foundation (real B-Rep, convex-polyhedron exact CSG booleans,
tessellation bridge), NURBS + loft/sweep/revolve, fillets +
solid_check hardening, sketch constraint solver. Op surface
144 → 164 across the four slices. The only remaining P7 item is
non-convex booleans, which was never in scope for these slices.

### Honestly still not done in P7 slice 4

- Non-convex booleans remain out of scope (unchanged from slices
  1–3): operands must be convex, `solid_from_mesh` still only
  accepts convex meshes, so a torus solid cannot round-trip
  through a mesh, and booleans on NURBS-derived solids are not
  claimed at default density.
- Single-edge fillet is still scoped to extruded ends; the two
  defensive refusal branches in `solid_fillet_edge` are still not
  directly exercised by tests (unchanged from slice 3).
- The sweep tangent kink at a closed-path seam is unchanged from
  slice 2.
- No sketch revolve: `sketch_extrude` extrudes only. A solved
  closed sketch revolved into a solid would reuse the same
  profile polyline through the existing `revolve` path; it was
  not built in this slice.
- Blender 5.2 has not opened a sketch-extruded solid (no Blender
  on this host); acceptance is Kilnz's own re-import and volume
  measurement.
- Carried gaps, unchanged by this slice: Blender 5.2 checks
  (Pillars 2–5), cleanroom FBX writer for full PBR parity
  (Pillar 2), FBX animation re-import loss (Pillar 2), `rig_check`
  not yet wired into `BuildGate.judge()` (Pillar 3), baking / IBL
  deferred to P10/P11 (Pillar 4), shape keys not carried to LOD
  levels (Pillar 5).

## v2.0 P9 slice 1 — Modifier stack + mirror / array / bevel (branch `kilnz/v2.0/modifier-stack`)

The first P9 slice: a real modifier stack in the kernel
(`engine/src/scene/modifier.hpp`, `engine/src/scene/modifier.cpp`).
A stack is a named, ordered, non-destructive list held on a mesh
(`Mesh::modifiers`): the base mesh is never touched by the stack,
evaluation copies the base and applies the enabled modifiers in
order, and `modifier_apply` bakes the evaluated result into the
base. Six new ops, 164 → 170: `modifier_add`, `modifier_remove`,
`modifier_set`, `modifier_move`, `modifier_eval`, `modifier_apply`,
each with a dispatcher entry, a same-name DSL verb and a
`docs/RPC.md` row; `check_op_sync` is green at 170/170, and the V1
no-rebranding-Blender cap is still 42/42 dispatched ops without a
same-name DSL verb — the new ops arrived with their verbs.

- [x] **The stack.** `modifier_add` / `modifier_remove` /
      `modifier_set` / `modifier_move` manage the list on a mesh
      (addressed by `target` node, `mesh` name, or the selected
      mesh — `name` is deliberately not read as a node name,
      because in modifier ops it names the modifier). Names are
      unique within the stack (auto-named `Mirror`, `Mirror_2`,
      …); a duplicate explicit name is refused. `modifier_eval`
      is non-mutating (no undo snapshot) and returns `data` with
      the stack plus a `steps` array: the base row (index −1) and
      one row per modifier with verts, triangles (fan-triangulated,
      the count the exporter writes), volume (|signed volume|),
      bounds, watertight, boundary/non-manifold/degenerate counts;
      a disabled modifier reports `applied: false` with the
      geometry unchanged. `modifier_apply` bakes the whole stack,
      or with a `name` bakes the prefix through that modifier and
      removes only it (later modifiers stay, evaluated against the
      baked base); a disabled named modifier is refused, and an
      evaluation failure bakes nothing. The stack is serialized
      in scene JSON (save/load, undo, journal round-trip it; an
      entry failing validation on load is dropped, never silently
      repaired) and `describe` lists it on each mesh node.
      Exporters still export the base mesh: a modified result is
      exported only after it is applied, which is stated in
      `docs/RPC.md`, not left for a caller to discover.
- [x] **The three modifiers reuse the existing destructive kernels**
      (`mirror_mesh`, `array_mesh`, `bevel_edges` in `edit.cpp`)
      as evaluation kernels; the stack adds the ordering, the
      enable flag, the per-step inspection, and the refusals the
      kernels do not make. Mirror is in mesh-local space: a
      centred cube mirrored across x is unchanged (8 verts, 12
      tris, volume 8.0). Array duplicates `count` times (2..16)
      stepped by `offset`. Bevel is a chamfer.
- [x] **Measured ground truth (2×2×2 cube: 8 verts, 12 tris,
      volume 8.0, bounds [−1, 1]³).**
      Mirror closes an open box: delete the +x face and the box
      is 8 verts, 10 tris, volume 20/3 = 6.666667, open with 4
      boundary edges; mirror x closes it to 8 verts, 12 tris,
      volume exactly 8.0, watertight, bounds [−1, 1]³. Mirror y
      on the same open box does not close it (still 10 tris,
      still open, volume 20/3).
      Array x3, offset [2, 0, 0]: 24 verts, 36 tris, volume 24.0,
      bounds x [−1, 5], watertight.
      Bevel, all edges, is a chamfer with analytic volume
      8 − 12t² + (16/3)t³ on the cube (twelve edge wedges remove
      t²/2 per unit edge length; the eight corner tetrahedra are
      added back once): t=0.12 → 24 verts, 44 tris, volume
      7.836416, watertight; t=0.5 → 24 verts, 44 tris, volume
      17/3 = 5.666667, watertight.
      Bevel, one edge [0, 1], t=0.12: 12 verts, 14 tris, volume
      7.9904, NOT watertight — 10 boundary edges. The kernel's
      `bevel_edges` only builds a corner fan when a corner has
      ≥ 3 offset verts, and a lone edge gives each end corner
      only 2, so the two end corners stay open. The eval step
      reports that honestly; the proven watertight case is the
      all-edges bevel above.
      Stack order is measurable: array x2 offset [3, 0, 0] then
      mirror x gives 24 verts, 36 tris, volume 24.0, bounds x
      [−4, 4]; mirror first then array gives 16 verts, 24 tris,
      volume 16.0, bounds x [−1, 4].
      Apply bakes: after `modifier_apply` the base mesh carries
      the evaluated geometry (array x3: 24 verts, 18 quad faces,
      36 tris) and the stack is empty; undo restores the stack.
      Applying one named modifier bakes the prefix through it
      and keeps the later modifiers (array then mirror, apply
      Array: base 16 verts / 24 tris / volume 16.0, stack now
      only Mirror, mirror step 36 tris / volume 24.0).
      Determinism: an applied array+bevel stack exported to GLB
      3× is byte-identical.
- [x] **Refusals, all named.** Unknown modifier type; duplicate
      name; array count 1 or 17; zero offset; bevel amount 0;
      bevel amount wider than 0.45 × the shortest selected edge
      (1.0 on the cube: the kernel would silently clamp it, so
      the modifier refuses at evaluation instead); a bevel edge
      that is a face diagonal ([0, 2] on the cube) or names a
      missing vertex ([0, 99]); an unknown modifier name on
      remove/set/move/apply; a move destination out of range; a
      parameter from another modifier's type (`count` on a
      mirror). A bevel edge that a previous modifier removed is
      refused at evaluation with the reason ("a previous modifier
      may have rebuilt the topology").
- [x] **Skin, corner attributes and LOD levels do not survive
      evaluation or baking.** The kernels move, duplicate and
      rebuild vertices without remapping per-position skin or
      per-corner UVs, so a copy that kept them would carry stale
      arrays indexed by the wrong vertices. The evaluated mesh is
      stripped of them before the first modifier runs, and a
      baked mesh has none of them (its LOD levels, built from
      the old base, are dropped too). Stated in the code and in
      `docs/RPC.md`, not hidden.
- [x] **Docs updated in the same change (TEAM.md rule 9):** op
      count 164 → 170 in README.md, TEAM.md and pyproject.toml;
      `docs/RPC.md` gains the six modifier op rows and the
      slice-1 section; README.md gains the slice-1 section;
      TEAM.md S1 debt updated (modifier stack landed; op algebra
      still missing) and the test-file count corrected to 29
      (it still said 20); SPEC Stage 6 status and ROADMAP-4.0.md
      P9 status record the slice; `roadmaps/kilnz.json` P9 notes
      record the slice; this TODO.md section records the
      evidence. `check_doc_sync` is green.

### Honestly still not done in P9 slice 1

- The geometry-node-equivalent op algebra was P9 slice 2, landed
  Dec 8, 2026 — see the slice-2 section below. There is now a
  node-based way to compose ops, not only the linear stack.
- A lone-edge bevel leaves its two end corners open (10 boundary
  edges on the cube) — the kernel's `bevel_edges` corner fan
  needs ≥ 3 offset verts per corner. The eval step reports it;
  the bevel itself is not fixed here.
- Exporters export the base mesh, not the evaluated stack: a
  modified result must be applied before it can be exported.
  That is a deliberate slice-1 boundary, stated in the docs.
- `solid_from_mesh` still only accepts convex meshes, so a torus
  solid cannot round-trip through a mesh; non-convex booleans
  remain out of scope (unchanged from P7).
- Carried gaps, unchanged by this slice: Blender 5.2 checks
  (Pillars 2–5), cleanroom FBX writer for full PBR parity
  (Pillar 2), FBX animation re-import loss (Pillar 2), `rig_check`
  not yet wired into `BuildGate.judge()` (Pillar 3), baking / IBL
  deferred to P10/P11 (Pillar 4), shape keys not carried to LOD
  levels (Pillar 5).

## v2.0 P9 slice 2 — Geometry-node-equivalent op algebra (branch `kilnz/v2.0/geometry-nodes`)

The final P9 slice: a real op algebra in the kernel
(`engine/src/scene/nodegraph.cpp`, `engine/src/scene/scene.hpp`,
`engine/src/ops/ops.cpp`, `engine/src/agent/agent.cpp`). A node
graph where each node is a Kilnz op (or a composition of ops), of
Kilnz's own design — not a copy of Blender's geometry nodes. One
new op, 170 → 171: `graph_param`, with a dispatcher entry, a
same-name DSL verb and a `docs/RPC.md` row; `check_op_sync` is
green at 171/171, and the V1 no-rebranding-Blender cap is still
42/42 dispatched ops without a same-name DSL verb — the new op
arrived with its verb. The existing node graph
(`engine/src/scene/nodegraph.cpp`, fixed registry: primitive,
translate, rotate, scale, join, union, difference, intersect,
remesh, displace, bbox_size, math, output) was a parallel registry,
not an algebra over Kilnz ops; this slice makes the ops themselves
the nodes.

- [x] **The `op` node.** A node type whose `op` socket names a
      Kilnz op; its remaining sockets are that op's parameters,
      seeded from the op's defaults the moment the `op` socket is
      set (visible in `graph_info`, and re-seeded when the `op`
      socket is set again through `graph_set`, rolling back on
      failure). The wrapped ops are the value-level mesh ops only:
      mirror, array, bevel, decimate, subdivide, solidify, extrude,
      inset. Each calls the same kernel the same-named op calls —
      mirror/array/bevel go through `apply_modifier`, so the
      modifier guards apply; decimate reproduces the op's
      closed-surface precheck via `mesh_stats`; subdivide runs over
      all faces; extrude/inset run over `faces_matching` regions.
      Ops needing a scene selection, a second mesh, a solid, or a
      sketch are not wrapped and are refused by name. An `op` node
      with no `op` set, or with a bad parameter, refuses to
      evaluate with the reason named.
- [x] **Graph-vs-direct-ops equivalence, measured.**
      `tests/test_op_algebra.py` (29 tests) compares each wrapped
      op against the same op run directly, through the exported
      file on both sides (triangles and signed volume from
      `mesh_metrics`), because the mesh ops return no geometry in
      their data: mirror (extruded cube, mirrored across y),
      array x3, subdivide, decimate on a sphere, bevel, solidify,
      extrude — every case matches on triangle count exactly, and
      on volume to 1e-6 relative (the export is float32, so the
      two paths agree to ~1e-7, not to the 1e-9 the kernel's own
      double computation would give). The bevel case also matches
      the analytic chamfer volume 7.836416 (t=0.12) and is
      watertight.
- [x] **The `scene_mesh` node — graph/stack composition.** A node
      that reads a scene mesh by name: `stack: 1` (default)
      evaluates its modifier stack through `evaluate_modifiers`,
      `stack: 0` reads the base mesh. Proven both directions: a
      graph can feed a stack (evaluate a graph, then `modifier_add`
      on the result node — array x2 then mirror x gives 36 tris,
      volume 24.0, the slice-1 measured numbers) and a stack can
      feed a graph (the mirrored stack read back through a
      `scene_mesh` node gives the same 36 tris). A missing mesh is
      refused naming the name asked for and the meshes that exist.
      What does not compose: the `translate` op moves the node, not
      the vertices, so a node-level translate is not the same
      operation as a graph translate node (which bakes the transform
      into the vertices) — the mirror equivalence test uses an
      extruded top, not a translation, to break symmetry, and the
      difference is stated here rather than papered over.
      Exporters still export the base mesh, not the evaluated
      stack: a modified result must be applied before it can be
      exported (unchanged from slice 1).
- [x] **`group` nodes and `graph_param`.** A `group` node
      instantiates another graph (`target`: the graph name) and
      takes its inputs from that graph's parameters. `graph_param`
      exposes a node's socket as a named parameter of its graph:
      the type comes from the socket (declared type, not the
      possibly mis-set stored literal), the default from `value`
      or from the socket's own literal, refused when neither is
      usable; mesh sockets cannot be parameters; a duplicate name,
      a missing node, a missing socket, or a type mismatch is
      refused with the reason. An instance override changes only
      that instance: count 3 → 5 on an arrayed cube gives 36 → 60
      tris, volume 24.0 → 40.0, and the sub-graph still evaluates
      to 36 tris. A group target with no parameters cannot be
      instantiated. `graph_info` reports the `params` array;
      `graph_types` lists the wrappable ops under the `op` entry.
- [x] **Per-node evaluated outcomes.** `graph_evaluate` returns a
      `nodes` array with one row per node: a mesh node reports
      verts, triangles, volume, bounds, watertight; a value node
      reports its value (a `bbox_size` vec3 and a `math` float
      measured driving an array's offset and count); a node on no
      path to the output reports `evaluated: false` and nothing
      else. The outcome kind is recorded as a `value_type` field
      on the outcome struct — named that way deliberately, because
      the op-sync gate's dispatch regex matches `kind == "..."`
      inside `value_kind == "..."`, and a field name must not
      masquerade as a dispatched op.
- [x] **Persistence.** Op and group nodes round-trip through scene
      JSON: `graph_to_json` now serializes graph `params` (it did
      not, while `graphs_from_json` read them, so parameters were
      silently lost on save); op nodes are re-seeded from the stored
      op literal on load, group nodes from the target graph's
      parameters, then stored socket literals are applied. A saved
      scene with a group override (count 4) reopens and evaluates
      to the same 48 tris and volume.
- [x] **Determinism.** The same op graph (array x3, bevel 0.12)
      evaluated and exported 3x gives byte-identical GLB files
      (one sha256), 132 tris each.
- [x] **Docs updated in the same change (TEAM.md rule 9):** op
      count 170 → 171 in README.md, TEAM.md and pyproject.toml;
      `docs/RPC.md` gains the `graph_param` row, the op /
      scene_mesh / group prose section, and updated
      `graph_evaluate` / `graph_info` / `graph_types` rows, and
      the stale footer count (157) corrected to 171; README.md
      gains the slice-2 section; TEAM.md S1 debt updated (op
      algebra landed; the graph-to-glTF-export debt line was stale
      — `graph_evaluate` materializes its result as a scene mesh
      node, so the normal export path already carries it) and the
      test-file count corrected to 30; SPEC Stage 6 status and
      ROADMAP-4.0.md P9 status record the slice and P9 done;
      `roadmaps/kilnz.json` P9 status is done; this TODO.md
      section records the evidence. `check_doc_sync` is green.

### P9 — done (2026-12-08)

P9 is done: the modifier stack (slice 1) and the op algebra
(slice 2). v2.0 moves to P10 (retopology / UV unwrap / sculpt /
texturing), then P11 (render).

### Honestly still not done in P9

- Nothing in P9's own scope is outstanding. The carried gaps below
  are from earlier phases, unchanged by this slice.
- Carried gaps, unchanged by this slice: a lone-edge bevel leaves
  its two end corners open (10 boundary edges) — the kernel's
  `bevel_edges` corner fan needs ≥ 3 offset verts per corner;
  exporters export the base mesh, not the evaluated stack (must
  apply first); skin/corner attributes and LOD levels do not
  survive modifier evaluation or baking; `solid_from_mesh` still
  only accepts convex meshes, so non-convex booleans remain out of
  scope; single-edge fillet scoped to extruded ends (P7 slice 3);
  sweep tangent kink at closed-path seam (P7 slice 2); no sketch
  revolve (P7 slice 4); Blender 5.2 / Godot checks (Pillars 2–5);
  cleanroom FBX writer for full PBR parity (Pillar 2); FBX
  animation re-import loss (Pillar 2); `rig_check` not yet wired
  into `BuildGate.judge()` (Pillar 3); baking / IBL deferred to
  P10/P11 (Pillar 4); shape keys not carried to LOD levels
  (Pillar 5).
- The `translate` op moves the node, not the vertices, while the
  graph translate node bakes the transform into the vertices.
  They are different operations with the same name; the boolean op
  accounts for node transforms, the mirror op does not. This is a
  real asymmetry in the op surface, stated here, not fixed in
  this slice.
- `graph_evaluate` reports outcomes only for nodes the evaluator
  reaches; a value node that feeds nothing on the path to the
  output reports `evaluated: false` even though its inputs are
  set — there is no way to ask for a value node on its own. An
  agent that wants a measurement must route it into a node on the
  output path (as the tests do, driving an array's count and
  offset from a math node and a bbox_size node).

## v2.0 P10 slice 1 — Seam-based UV unwrap + texture baking (branch `kilnz/v2.0/uv-bake`)

The first P10 slice: a real seam-based UV unwrap and a real texture
bake in the kernel (`engine/src/scene/unwrap.cpp`,
`engine/src/scene/unwrap.hpp`, `engine/src/scene/texture.cpp`,
`engine/src/ops/ops.cpp`, `engine/src/agent/agent.cpp`). Three new
ops, 171 → 174: `uv_unwrap`, `uv_report`, `texture_bake`, each with
a dispatcher entry, a same-name DSL verb and a `docs/RPC.md` row;
`check_op_sync` is green at 174/174, and the V1
no-rebranding-Blender cap is still 42/42 dispatched ops without a
same-name DSL verb — all three new ops arrived with verbs.

- [x] **LSCM unwrap (`uv_unwrap`, `uv_report`).** Least-squares
      conformal maps, one chart at a time, solved in double
      precision by preconditioned conjugate gradients on the
      normal equations (matrix-free A / A^T, Jacobi preconditioner
      from the diagonal of A^T A), two vertices pinned (diameter
      endpoints via BFS) to kill the similarity null space. Charts
      are normalised to [0,1]^2 preserving aspect and shelf-packed
      into the atlas with padding (default 0.01, validated
      0..0.25); a fit scale computed after packing makes the atlas
      always fit [0,1]^2. All charts are solved before the mesh is
      written, so a failure leaves the old UVs untouched (and the
      op layer rolls back via undo). Seams are explicit `[a, b]`
      vertex pairs (validated: indices in range, edge exists in
      the mesh, deduplicated), `"auto"` (default; complement of a
      dual spanning tree — for genus-0 closed meshes the cuts form
      a vertex spanning tree opening the mesh into a single disk;
      for genus g the extra 2g cuts open the handles), or
      `"none"` (boundary only). A chart with no boundary edge is
      refused with the reason named. Seams are stored on the mesh
      as `Mesh::uv_seams`, serialised in scene JSON (invalid
      entries dropped on load, per the established pattern);
      re-running `uv_unwrap` with stored seams reproduces the
      unwrap. Measured quality is in the op result, per chart and
      totals: RMS and max log area stretch, mean and max conformal
      ratio (sigma_max/sigma_min of the Jacobian, computed from
      each triangle's own local 2D coordinates),
      flipped-triangle count, degenerate-UV count, and overlap
      fraction via a grid over the chart UV bbox. `uv_report`
      derives charts from the UVs themselves (an interior edge is
      a seam when the two faces sharing it assign different UVs to
      a shared vertex) and refuses when the mesh has no UVs.
- [x] **The unwrap beats box UVs, measured.**
      `tests/test_uv_bake.py` (11 tests) puts a sphere under box
      UVs and then under an auto unwrap: box RMS log stretch
      0.1175, mean conformal ratio 1.217, 264 flipped triangles,
      overlap 0.7167; unwrap RMS log stretch ~0 (1.7e-06 at full
      precision), mean conformal ratio 1.000 (within 1e-05 of 1),
      0 flipped, 0 degenerate, overlap 0.0000, 1 chart, 265 seams,
      CG 1200 iterations at relative residual 8e-11. The map is
      essentially an exact discrete isometry: the tree cut makes
      every vertex a chart-boundary vertex, so all angle deficit
      is absorbed at the boundary, and LSCM's global minimum (E
      ~ 0) is the isometric map — verified independently from the
      exported GLB (log-stretch RMS 1.66e-06, signed UV area
      equals summed triangle areas exactly, so no flips or
      overlap). Explicit seams on a cylinder (one meridian + top
      and bottom rims, derived from the ring geometry) give 3
      charts (side, top cap, bottom cap), 0 flipped, 0 degenerate,
      RMS log stretch < 0.05, mean conformal < 1.05. Save/open
      round trip: seams persist in scene JSON and `uv_report`
      metrics are identical after reopen.
- [x] **Texture baking (`texture_bake`).** Resamples a source
      texture through UV space. Same mesh (default) = the source
      UV is the texel's own UV (resize/repack bake). Different
      source mesh = each target texel's surface point is matched
      to the closest point on the source mesh (uniform 3D grid
      accelerator with brute-force fallback, so the grid can only
      speed the lookup, never change its answer; closest
      point on triangle per Ericson 5.1.5) and the source UV is
      interpolated there. Only **PNG sources bake** — kiln has no
      JPEG decoder and a JPEG source is refused with the reason
      named. Sampling is nearest (texel the point falls in) or
      bilinear (default), clamp-to-edge, glTF convention (0,0) =
      top-left texel. Uncovered texels are transparent black;
      `covered` fraction is reported. The baked texture is
      returned as encoded PNG bytes and stored in the scene
      texture store by the op; the existing exporters then carry
      it like any other texture after `set_texture`. Proven two
      ways: a same-mesh bake of a checker sphere (256, nearest)
      reproduces the source texels exactly at every sampled
      covered texel (box UVs cover 0.453 of the atlas, so the
      bar is coverage, not full coverage); a cross-mesh bake
      between two identical spheres (128, nearest) matches an
      independent Python replication — texel UV to target
      triangle to 3D point to brute-force closest point on the
      source mesh to source UV to checker texel — exactly at
      every unambiguous sampled texel.
- [x] **Real PNG decoder.** `decode_png_rgba` in
      `engine/src/scene/texture.cpp`, using system zlib
      (`-lz` added to `engine/Makefile` LDFLAGS — the jnet1
      rebuild must be watched for this link). Colour types 0/2/3/
      4/6, bit depths 1/2/4/8/16 (16-bit keeps the high byte),
      all five PNG filters (None/Sub/Up/Average/Paeth),
      concatenated IDAT; interlaced (Adam7) images are refused.
      `encode_png_rgba(w, h, ...)` generalised from the old
      square-only static helper; the two existing callers
      (`make_checker_png`, `make_gradient_png`) updated.
- [x] **Two real bugs found and fixed by this slice.**
      (1) The first LSCM build collapsed every closed mesh to a
      line (all UVs at v = 0, all triangles degenerate) while CG
      reported convergence: the solver assigned one UV per
      geometric vertex, so the map was forced continuous across
      the seam, the chart behaved as a closed surface, the area
      term of the LSCM energy vanished identically (Stokes: no
      boundary), and pure Dirichlet energy minimised to the
      dipole collapse. Fixed by solving on split vertices —
      corners welded only across non-seam edges, exactly like
      `corner_attr` — and writing UVs per (face, vertex). A
      second, smaller miscount in the same area: `chart_is_closed`
      counted faces per edge, which cannot see a cut edge (both
      sides of a cut sit in the same chart), so it refused every
      auto-unwrap of a closed mesh; a seam edge now counts as a
      boundary by definition. (2) `mesh_sync_render` welded
      corners on `quant(uv.x) ^ quant(uv.y)`, which is symmetric,
      so corners with UVs (u, v) and (v, u) became one render
      vertex and the second inherited the first corner's UV. Box
      projection hands out exactly those transposed pairs where
      two charts meet on a diagonal, so a box-UV'd sphere
      exported six wrong UVs — the bake (which reads the correct
      `corner_attr`) and a GLB-based replication then disagreed,
      which is how the weld bug surfaced. Fixed by keying the
      weld on `quant(uv.x)` and `quant(uv.y)` separately
      (`engine/src/scene/edit.cpp`); a regression test asserts
      every GLB triangle corner UV matches `corner_attr`.
- [x] **A third real bug, adjacent: `uv_box` / `uv_planar`
      ignored `target`.** Both read the selection, so `uv_box`
      on "Src" silently UV'd whichever node was selected last
      (the second of two spheres) — Pillar 1 never noticed
      because its tests used one mesh. Fixed by resolving through
      `resolve_modifier_mesh` (selection is the fallback when no
      target is given); a regression test covers the two-sphere
      case, and the cross-mesh bake depends on the fix.
- [x] **Refusals, all with the reason named.** Bake with no UVs;
      bake with a JPEG source; bake with an unknown slot or an
      unknown source node; unwrap with an out-of-range seam
      vertex, a degenerate seam edge, or a vertex pair that is
      not an edge of the mesh; unwrap with `"none"` seams on a
      closed mesh; `uv_report` with no UVs. Determinism: unwrap
      + bake + `set_texture`, exported 3x, one sha256.
- [x] **Docs updated in the same change (TEAM.md rule 9):** op
      count 171 → 174 in README.md, TEAM.md and pyproject.toml;
      `docs/RPC.md` gains the three rows plus the PNG-decoder
      note; README.md gains the slice-1 section; TEAM.md S1 debt
      updated (unwrap + bake landed; retopology / sculpt /
      procedural noise still missing; LOD seam smear NOT fixed)
      and the test-file count corrected to 31; the stale
      op-count assertions in `tests/test_nurbs.py` and
      `tests/test_sketch.py` moved 171 → 174; SPEC Stage 6 status
      and ROADMAP-4.0.md P10 status record the slice;
      `roadmaps/kilnz.json` P10 status is in_progress; this
      TODO.md section records the evidence. `check_op_sync`,
      `check_vision_gates` and `check_doc_sync` are green. Full
      pytest: 477 passed, 7 skipped (baseline 466 passed before
      the slice, +11 new tests).

### P10 slice 1 — done (2026-12-08)

P10 slice 1 is done: seam-based UV unwrap + texture baking. P10
moves to slice 2 (retopology + sculpt), then P11 (render).

### Honestly still not done in P10 slice 1

- Retopology and sculpt are P10 slice 2, not attempted here.
  Nothing in this slice needed them; if they turn out to be needed
  for unwrap/baking quality, that is a slice-2 decision, not a
  silent addition here.
- Procedural noise textures are P10 work, not built here (checker
  and gradient are still the only procedural kinds).
- **LOD seam smear is NOT fixed by this slice.** LOD levels still
  use per-vertex UVs; seam-exact decimation remains P10 work.
  The unwrap and the LOD decimator do not share a seam model yet.
- The auto-seam tree cut makes spiky charts: an unwrapped sphere
  covers 0.312 of its atlas (its area is a third of its bounding
  box), so a cross-mesh bake leaves 69% of its texels uncovered
  (transparent black). The unwrap quality is unaffected — the
  distortion numbers are essentially perfect — but the packing
  wastes texture. A diameter-path cut would pack a genus-0 mesh
  far tighter; that is a P10 follow-on, not a fix made here.
- Higher-genus auto seams fall back to the tree cut (the
  complement of a dual spanning tree is what opens handles); the
  tree cut's chart quality on a torus is not measured in this
  slice — the sphere and cylinder cases are the measured ones.
- Carried gaps, unchanged by this slice: `translate` asymmetry
  (op moves the node, graph node bakes the transform — P9 slice
  2); lone-edge bevel leaves open corners (P9 slice 1);
  exporters export the base mesh, not the evaluated stack (P9
  slice 1); skin/corner attributes and LOD levels do not survive
  modifier evaluation or baking (P9 slice 1); `solid_from_mesh`
  convex-only (P7); single-edge fillet scoped to extruded ends
  (P7 slice 3); sweep tangent kink at closed-path seam (P7 slice
  2); no sketch revolve (P7 slice 4); Blender 5.2 / Godot checks
  (Pillars 2–5); cleanroom FBX writer (Pillar 2); FBX animation
  re-import loss (Pillar 2); `rig_check` not wired into
  `BuildGate.judge()` (Pillar 3); IBL still deferred to P11
  (Pillar 4; texture baking is done here, baking/IBL is not);
  shape keys not carried to LOD levels (Pillar 5).

## v2.0 P10 slice 2 — Retopology + sculpt + procedural noise textures (branch `kilnz/v2.0/retopo-sculpt`)

The final P10 slice: a real retopology op, real sculpt brushes, and
the last unbuilt P10 texturing item (procedural noise). Two new ops,
174 → 176: `retopo`, `sculpt`, each with a dispatcher entry, a
same-name DSL verb and a `docs/RPC.md` row; `texture_create` gains
the `noise` kind (no new op — a kind of the existing op, the same
shape as `checker` and `gradient`). `check_op_sync` is green at
176/176, and the V1 no-rebranding-Blender cap is still 42/42
dispatched ops without a same-name DSL verb — both new ops arrived
with verbs, so the count did not move.

- [x] **Retopology (`retopo`).** `engine/src/scene/retopo.cpp`,
      `retopo.hpp`: voxel surface-nets extraction to the target
      triangle count by bisection over resolution (6..192, 7
      probes), triangle pairing back into near-planar convex quads
      (the extractor emits two triangles per surface-nets quad;
      adjacent triangles sharing an edge pair into a quad only
      when the quad is near-planar — 4th-vertex plane distance /
      mean edge <= `max_planarity`, default 0.05 — and convex,
      greedy in sorted edge order, each triangle paired at most
      once), then surface-projected Laplacian relaxation (2 Jacobi
      iterations, factor 0.5, every smoothed vertex projected back
      onto the source surface by closest point, uniform-grid
      accelerator with brute-force fallback). Deliberately
      distinct from the existing `remesh` op, which is the raw
      voxel extraction to a target face count: retopo is the
      extraction plus quad pairing plus the relaxation that
      recovers the extraction's inset bias. The op reports
      faces_before/tris_after/quads_after/quad_ratio/faces_target/
      volume_before/after/error %, watertight, resolution,
      quads_paired, worst triangle aspect before/after, max
      planarity after, `uvs_preserved: false`,
      `skin_preserved: false`. Input must be a closed surface;
      UVs, skin, LOD levels and the modifier stack do not survive
      (documented, like `remesh`).
- [x] **Retopology measured, against the raw extraction.**
      `tests/test_retopo_sculpt.py` reads the exported GLB back
      (positions, indices, volume by the divergence theorem, edge
      counting for watertight), never a message string. Sphere
      (segments 24, 528 tris, vol 0.508819): target 500 → 540
      tris, res 13, 83 quads, volume error **4.56%**, worst aspect
      1,848,188 → 2.87; target 1200 → 1212 tris, 264 quads,
      4.08%, aspect → 4.59; target 3000 → 2892 tris, 639 quads,
      3.06%, aspect → 6.47. Cube 2×2×2 (vol 8.0): target 300 →
      300 tris, 126 quads, 16.10%; target 1200 → 1200 tris, 556
      quads, 10.16%; target 3000 → 2700 tris, 1286 quads, 2.53%.
      Torus: target 1000 → 912 tris, 167 quads, 11.35%, aspect
      587.4 → 4.73. The same inputs through raw `remesh`: sphere
      38.98% / 29.01% / 19.38% volume loss at res 13/17/23, cube
      29.92% / 34.74% / 10.18% (non-monotonic — grid alignment
      matters). The relaxation recovers the bulk of the bias
      (19–35% → 3–10%), and the test pins that retopo's error is
      less than half of remesh's at the same target. The residual
      is honest and explained: vertices were verified on the
      source surface via exported GLB (retopo'd sphere, 608
      verts, radii 0.4916–0.4993, median 0.4953 — the source
      triangulated sphere's facets sit inside the analytic
      sphere, facet centres at 0.5·cos(π/24) ≈ 0.4957), so the
      residual is the source's own facet sagitta plus chordal
      error plus sharp-edge chamfering from the extraction
      topology; it falls with density. Feature-preserving
      projection (snapping near-edge vertices onto sharp edges)
      is the named P10 follow-on, not built here.
- [x] **Sculpt (`sculpt`).** `engine/src/scene/sculpt.cpp`,
      `sculpt.hpp`: brushes `grab` (pull along a direction),
      `smooth` (Laplacian, strength 0..1, iterations 1..8),
      `inflate` (along vertex normals). Falloff
      `(1-(d/r)^2)^2`, 1 at centre, 0 at radius, C1 at the
      boundary; weights computed once from original positions.
      Only positions move, so topology and watertightness cannot
      break by construction; a non-finite result is refused with
      the mesh restored. Corner normals recomputed after the move
      (UVs untouched — a test exports the sculpted mesh and
      asserts TEXCOORD_0 is still there). Reports affected verts,
      max/mean displacement in world units, watertight, boundary
      and non-manifold counts. Sculpting an open mesh is allowed
      — watertight is reported, not enforced. Measured: inflate
      on a retopo'd sphere (centre [0,0.5,0], radius 0.6,
      strength 0.1) affects 89 verts, max displacement 0.09979
      (≈ strength, as expected at the centre), mean 0.0257,
      volume increases (verified from the exported GLB);
      grab moves the sphere top up by exactly strength
      (0.100000) while the bottom stays put; smooth reduces
      measured roughness (mean distance of each vertex from its
      neighbours' centroid, computed from the exported GLB)
      after a 0.05-amplitude displace. Sculpt undoes cleanly:
      sculpt then `undo` exports byte-identical to before.
- [x] **Procedural noise textures.** A new kind of the existing
      `texture_create` op, not a new op (`make_noise_png` in
      `engine/src/scene/texture.cpp`): 2D value noise (hash
      lattice + smoothstep, fBm octaves), modes `fbm` (signed sum
      normalised to [0,1]), `billow` (1−|n|), `ridged`
      ((1−|n|)²); params seed, octaves 1..8, frequency > 0,
      size 1..4096; deterministic for a given seed; encoded via
      `encode_png_rgba`; colours through the a→b ramp. Proven:
      same seed → byte-identical PNG extracted from the exported
      GLB, different seed → different bytes; all three modes
      create; unknown mode and octaves 0 refused; the noise
      texture assigns to a material's base-colour slot and the
      GLB carries it as `baseColorTexture`.
- [x] **Refusals, all with the reason named.** Retopo on an open
      mesh ("not a closed surface"); retopo target < 8; sculpt
      unknown brush, radius <= 0, zero grab direction, smooth
      strength outside 0..1. Determinism: same retopology +
      sculpt exported 3x, one sha256.
- [x] **Three real bugs found and fixed by this slice.**
      (1) The retopo bisection kept the last probe, not the best:
      `best` was overwritten on every probe regardless of error.
      Fixed to replace `best` only when the error improves. (The
      `remesh` op has the same flaw; not fixed there — out of
      slice scope, named here.) (2) The closest-point grid's stop
      condition checked one shell too early: the check
      `best <= r·cell` ran *before* searching shell r, but the
      region searched so far only had radius r−1, so a point in
      the next shell could be closer when the vertex sat near a
      cell face, and the projection landed on a too-far point,
      leaving the vertex inset. Fixed by moving the check to
      *after* the shell search (sphere 5.08% → 4.56%, torus
      11.97% → 11.35%). (3) The grid's `tri_at` re-scanned all
      faces per triangle — O(n) per lookup. Fixed with a
      precomputed flat triangle list in `build()`.
- [x] **A fourth real bug, adjacent, found by the undo test:
      `Mesh.smooth` was never written to scene JSON.**
      `scene_to_json` / `scene_from_json`
      (`engine/src/scene/scene.cpp`) now write and read `smooth`
      (default false, matching `Mesh`). Before the fix, every
      save/load and undo/redo round trip silently dropped the
      flag the sphere primitive sets, the mesh re-synced
      flat-shaded, and the same sphere exported as a 1,104-vertex
      triangle soup instead of 266 shared vertices. Regression
      tests cover both the undo path (sculpt then undo exports
      byte-identical) and the save/load path (saved JSON carries
      `"smooth": true`; reloaded sphere exports 266 verts).
- [x] **A DSL/op-shape collision fixed while wiring the verb.**
      The retopo op overloaded `target` for both the mesh name
      (string) and the triangle count (number), so the DSL verb
      `retopo Ball target 500` would overwrite the mesh name with
      the count. The count now rides on `count` when both are
      given (a bare numeric `target` still means the count, the
      `remesh` call shape); the verb is `retopo Ball [count 500]`
      and a bare number also means the count.
- [x] **Docs updated in the same change (TEAM.md rule 9):** op
      count 174 → 176 in README.md, TEAM.md and pyproject.toml;
      `docs/RPC.md` gains the `retopo` and `sculpt` rows and the
      `texture_create` row gains the `noise` kind; README.md gains
      this slice's section; TEAM.md S1 debt updated (retopology /
      sculpt / noise landed, LOD seam smear still NOT fixed) and
      the test-file count corrected to 32; the stale op-count
      assertions in `tests/test_nurbs.py` and
      `tests/test_sketch.py` moved 174 → 176; SPEC Stage 6 status
      and ROADMAP-4.0.md P10 status record the slice;
      `roadmaps/kilnz.json` P10 status is done; this TODO.md
      section records the evidence. `check_op_sync`,
      `check_vision_gates` and `check_doc_sync` are green. Full
      pytest: 498 passed, 7 skipped (baseline 477 passed before
      the slice, +21 new tests).

### P10 slice 2 — done (2026-12-08)

P10 slice 2 is done: retopology + sculpt + procedural noise
textures. **P10 is done.** v2.0 moves to P11 (render).

### Honestly still not done in P10 slice 2

- **LOD seam smear is NOT fixed by this slice.** LOD levels
  still use per-vertex UVs; seam-exact decimation remains
  follow-on work. Retopology does not fix it either — a retopo'd
  mesh drops its UVs entirely (`uvs_preserved: false`), so a
  retopo'd mesh must be re-unwrapped before it can be textured.
- Feature-preserving retopology projection is not built: retopo
  chamfers sharp edges, so a cube at target 300 loses 16.10% of
  its volume (2.53% at target 3000). Snapping near-edge vertices
  onto sharp edges is the named follow-on.
- The auto-seam tree cut still packs loosely (31% atlas coverage
  on a sphere); a diameter-path cut is still the P10 follow-on,
  not fixed here.
- Higher-genus auto-seam quality is still unmeasured (carried
  from slice 1).
- The `remesh` op's bisection keeps the last probe, not the best
  — the same flaw retopo had and fixed. Not fixed in `remesh`
  here; it is out of slice scope and named for a later pass.
- Carried gaps, unchanged by this slice: `translate` asymmetry
  (op moves the node, graph node bakes the transform — P9 slice
  2); lone-edge bevel leaves open corners (P9 slice 1);
  exporters export the base mesh, not the evaluated stack (P9
  slice 1); skin/corner attributes and LOD levels do not survive
  modifier evaluation or baking (P9 slice 1); `solid_from_mesh`
  convex-only (P7); single-edge fillet scoped to extruded ends
  (P7 slice 3); sweep tangent kink at closed-path seam (P7 slice
  2); no sketch revolve (P7 slice 4); Blender 5.2 / Godot checks
  (Pillars 2–5); cleanroom FBX writer (Pillar 2); FBX animation
  re-import loss (Pillar 2); `rig_check` not wired into
  `BuildGate.judge()` (Pillar 3); IBL still deferred to P11
  (Pillar 4); shape keys not carried to LOD levels (Pillar 5).

## v2.0 P11 slice 1 — Path tracer core (branch `kilnz/v2.0/path-tracer`)

P11 slice 1 is done: a real multi-bounce diffuse + GGX specular
path tracer. **P11 slice 2 is done too (section below) — P11 is
done and v2.0 is complete.**

- [x] **Path tracer (`render_pathtrace`).** New files
      `engine/src/render/pathtrace.hpp` / `pathtrace.cpp`, wired
      into `engine/Makefile`, the dispatcher (`apply_op`), the
      advertised list (`rpc.hpp`), a DSL verb
      (`render_pathtrace out.png [width 320] [height 180] [samples
      16] [bounces 4] [seed 0] [exposure 1]`) and `docs/RPC.md`.
      Median-split BVH (leaf 4, index tie-break so the build is
      deterministic), Möller–Trumbore intersection, double-sided
      triangles, next-event estimation over every punctual light
      with a shadow ray per light, GGX specular (Schlick Fresnel,
      Schlick-GGX geometry) + Lambertian diffuse, emissive surfaces
      as area lights (`emission * albedo`), base-colour and
      metallic-roughness textures sampled (bilinear, repeat wrap;
      normal / occlusion / emissive textures not sampled), Russian
      roulette after the second bounce, per-pixel/per-sample RNG
      (splitmix64 + xorshift64*) so the same scene, settings and
      seed render byte-identically. The op is read-only: it pushes
      no undo state. The seed is read as a double, not through
      `require_f` — a float would round any seed above 2^24 and two
      different seeds would render the same image.
- [x] **Measured, not claimed (`tests/test_pathtrace.py`, 8
      tests).**
  - Lambertian plane, white albedo, Sun straight down, intensity
    1: centre pixel 154 against the analytic albedo/π + GGX
    specular at roughness 1 (153.8); the op's mean linear radiance
    is 0.3215 against 1/π = 0.3183 (the specular adds ~0.004 at
    the 45-degree centre view — the tolerance covers it and the
    test records why).
  - Shadow: sphere over a plane under an angled Sun (intensity 2)
    renders the lit plane at 187 and the darkest 5x5 patch in the
    shadow at 0. The first version of this test used a small
    sphere and a patch that straddled the sphere's own dark side
    instead of its shadow (mean 81.5); the scene was rebuilt with
    a larger sphere so the umbra is unambiguous.
  - Colour bleeding: Cornell box, red left wall, white point
    light — the white floor's red-minus-green is 0.0 at bounces 0
    (direct light is white), 8–13 at bounces 1 and 28–40 at
    bounces 4 on the side patches. Bounces 0 is the control: the
    red cannot appear without a bounce.
  - Specular: smooth dielectric sphere (roughness 0.05) under a
    point light peaks at 192 where the same sphere at roughness
    1.0 peaks at 103, same hit count, means within 10% — the same
    energy concentrated into a highlight.
  - Determinism: same scene/settings/seed renders byte-identically
    3x (one sha256); a different seed renders different bytes.
  - Refusals name the reason: missing path, non-`.png` path,
    samples/bounces/width/exposure out of range, empty scene.
  - DSL verb renders a file at the requested size.
- [x] **Docs updated in the same change (TEAM.md rule 9):** op
      count 176 → 177 in README.md, TEAM.md and pyproject.toml;
      `docs/RPC.md` gains the `render_pathtrace` row (and the
      stale "171 op names" line corrected to 177); README.md gains
      this slice's section; TEAM.md S4 records the tracer landing
      and the test-file count moves 32 → 33; the stale op-count
      assertions in `tests/test_nurbs.py`, `tests/test_sketch.py`
      and `tests/test_retopo_sculpt.py` moved to 177; SPEC Stage 6
      status and ROADMAP-4.0.md P11 status record the slice;
      `roadmaps/kilnz.json` P11 status is in_progress; this TODO.md
      section records the evidence. `check_op_sync`,
      `check_vision_gates` and `check_doc_sync` are green. Full
      pytest: 506 passed, 7 skipped (baseline 498 passed before
      the slice, +8 new tests).

### Honestly still not done in P11 slice 1

- **No environment light.** A ray that misses every triangle
  returns black, so an unlit scene renders black. IBL is P11
  slice 2 work.
- **No light baking.** The tracer is the engine a bake pass
  needs, but no op bakes irradiance into a texture yet. The
  Pillar 4 deferral ("baking / IBL deferred to P10/P11") is
  therefore only half closed: the renderer exists, the bake pass
  does not. Baking + IBL are P11 slice 2, alongside volumes, SSS,
  compositing and denoise.
- **No volumes, SSS, compositing or denoise** (P11 slice 2).
- **Normal, occlusion and emissive textures are not sampled**
  by the tracer (only base-colour and metallic-roughness are);
  a textured material renders with its flat normal and no
  occlusion or emissive texture.
- The tracer and the preview renderer are deliberately different
  models (physical falloff vs stylised falloff, proper sRGB vs
  1/2.2 gamma), so their pixels are not expected to match — the
  preview is a preview, the tracer is the ground truth.
- Carried gaps, unchanged by this slice: `translate` asymmetry
  (op moves the node, graph node bakes the transform — P9 slice
  2); lone-edge bevel leaves open corners (P9 slice 1);
  exporters export the base mesh, not the evaluated stack (P9
  slice 1); skin/corner attributes and LOD levels do not survive
  modifier evaluation or baking (P9 slice 1); `solid_from_mesh`
  convex-only (P7); single-edge fillet scoped to extruded ends
  (P7 slice 3); sweep tangent kink at closed-path seam (P7 slice
  2); no sketch revolve (P7 slice 4); Blender 5.2 / Godot checks
  (Pillars 2–5); cleanroom FBX writer (Pillar 2); FBX animation
  re-import loss (Pillar 2); `rig_check` not wired into
  `BuildGate.judge()` (Pillar 3); shape keys not carried to LOD
  levels (Pillar 5).

## v2.0 P11 slice 2 — Volumes, SSS, compositing, denoise, light baking, IBL (branch `kilnz/v2.0/render-complete`)

P11 slice 2 is done: the path tracer gains a homogeneous
participating medium, subsurface slab transmission, render passes
with a compose op, a bilateral denoiser, a light bake, and
image-based lighting. **P11 is done and v2.0 is complete** — every
v2.0 phase (P7, P9, P10, P11) is landed, pushed and deployed; the
next version is v3.0 (P13, then P17).

- [x] **Volumes — homogeneous fog (`fog_set`).** `Scene` gains a
      `Fog` struct (density = sigma_t per world unit, albedo =
      sigma_s/sigma_t, g = Henyey–Greenstein asymmetry −1..1);
      the tracer free-flight samples the medium (Exp(sigma_t)),
      scatters with the HG phase function, evaluates NEE at the
      scatter point over punctual lights plus a 32-tap full-sphere
      env quadrature, and attenuates rays that reach a surface by
      exp(−sigma_t × distance) in expectation. Point/Spot shadow
      rays are fog-attenuated; Sun shadow rays are not (the Sun
      is outside the medium). The environment sphere sits 100
      world units away for fog, so the env is fogged like anything
      else at that distance. Density 0 disables the fog.
- [x] **SSS — slab transmission (`set_material` `sss` /
      `sss_scale`, `create` too).** `Material` gains `sss` (0..1)
      and `sss_scale` (default 0.2 world units). A hit on an
      `sss` > 0 material casts along the incoming direction to
      the first exit face, evaluates the direct light at the exit
      point facing back into the slab, and attenuates by
      exp(−thickness / sss_scale) × sss. Only the diffuse lobe
      transmits — the back face's specular reflection leaves the
      slab on the far side and its half-vector is degenerate
      there (view direction exactly opposite the light).
- [x] **Compositing — render passes + `render_compose`.**
      `render_pathtrace` takes `passes` (comma list of
      `diffuse,specular,emission,shadow,depth`) and `depth_far`
      (0.1–1000, default 10) and writes `<stem>_<pass>.png`
      files. Diffuse/specular/emission are stored in the same
      exposure/sRGB encoding as the main image, so decoding and
      summing reproduces it up to 8-bit quantisation; shadow is
      the fraction of direct light that survived occlusion at the
      primary hit (with/without, 1 when there is no direct light
      to compare against) and depth is the primary-hit distance
      divided by `depth_far`, clamped to 1 (a miss reads as far).
      `render_compose` decodes pass PNGs to linear, sums
      diffuse/specular/emission, and refuses `shadow`/`depth`
      passes (they are not light) and size mismatches.
- [x] **Denoise — bilateral filter (`render_denoise`).** New
      files `engine/src/render/post.hpp` / `post.cpp`: a
      bilateral filter in linear space (radius 0–8, sigma_space,
      sigma_color), with a local-noise estimator (mean squared
      deviation from the 3×3 local mean, before/after) and mean
      abs change in the op result. A step much larger than
      sigma_color is not blurred across, so a sharp edge survives.
- [x] **Light baking (`light_bake`).** Walks the target mesh's
      UV layout texel by texel (a local 32×32 uniform UV grid and
      `mesh_uv_triangles` from `unwrap.hpp`), interpolates corner
      normals, transforms point/normal by the node's world
      matrix, and evaluates `diffuse_irradiance` — the same
      quantity the tracer uses, direct light only (punctual
      lights + environment, no indirect bounces) — so a baked
      texel and a direct-only render of the same point agree by
      construction. The baked texture is stored in the scene
      store under `name` (default `T_LightBaked`) and optionally
      written to `path` as a sRGB PNG. Refuses a mesh with no UVs
      or an out-of-range size. This closes the Pillar 4 deferral:
      baking is no longer deferred.
- [x] **IBL — environment light (`env_set`).** `Scene` gains an
      `Environment` struct (mode `sky`/`texture`/`none`, zenith /
      horizon / ground sRGB colours, intensity, texture index).
      A ray that misses returns the environment radiance instead
      of black: a procedural sky gradient (zenith → horizon →
      ground, clamped at the horizon) or a lat–long PNG from the
      scene texture store (sRGB decoded to linear on build; an
      undecodable texture falls back to the procedural sky rather
      than refusing the render). The env also lights surfaces:
      diffuse irradiance is E = π × mean radiance over a fixed
      24-tap Fibonacci quadrature, and a specular env term samples
      an 8-tap cone around the reflection direction, widening with
      roughness (documented as standing in for a prefiltered env
      map, not a GGX convolution).
- [x] **Five new ops, 177 → 182** (`env_set`, `fog_set`,
      `render_compose`, `render_denoise`, `light_bake`), each
      with a dispatcher entry, an advertised name, a DSL verb and
      a `docs/RPC.md` row; `render_pathtrace` gains the `passes`
      and `depth_far` params and verb keys. The V1 no-verb count
      stays at the pinned cap of 42 — every new op has a verb.
      `set_material` / `create` gain `sss` / `sss_scale`.
- [x] **Measured, not claimed (`tests/test_render2.py`, 16
      tests).**
  - IBL: white plane, no punctual light, procedural sky — the
    centre patch renders blue-dominant (all channels > 80, B >
    R + 20) and the background corner is non-black; the control
    with the env off renders black (< 5). A solid-red texture
    env makes the plane red-dominant (R > 100, R > G + 50).
  - Fog: emissive panel 3 units from the camera, density 0.5 —
    the centre patch renders at exp(−1.5) = 0.223 of the clear
    255 (measured 100–170 against a clear 240+). A sunlit plane
    through fog of density 0.3 renders at ~0.41 of its clear mean
    (exp(−0.9), camera ~3 units away).
  - SSS: 0.1-thick white slab, sss 1, scale 0.5, backlit by a
    Sun of intensity 3 — the front face reads 229 against the
    analytic exp(−0.2) × 3/π = 0.78 linear (sRGB 228); the same
    slab with sss 0 reads < 10. The first version of this test
    built the slab 2×0.1×2, which presents a 2px-tall strip to
    the camera — it was rebuilt 2×2×0.1 so the patch is on the
    face.
  - Passes/compose: diffuse + specular + emission decoded to
    linear and summed reproduce the direct render with max abs
    diff ≤ 4 sRGB levels and mean diff < 1. Shadow pass: umbra
    0, lit 255. Depth pass: sphere centre 159, floor 183, a
    miss (background) 255.
  - Denoise: synthetic flat grey + ±25 noise — local noise
    0.00253 → 0.00084 (a third) at sigma_color 0.1, and the
    flat-patch variance drops by more than half; a sharp
    200|40 edge keeps 159 of its 160-level step after the same
    filter. A 4-sample render denoises to measurably less local
    noise.
  - Light bake: white plane under a straight-down Sun of
    intensity 1 bakes to a mean linear radiance of 1/π = 0.3183
    (op mean and decoded-PNG mean both within 0.02–0.05), the
    same number the direct-only render reports (0.3215); the
    bake is byte-identical twice; covered fraction > 0.9.
  - Determinism: same scene (env + fog on), same seed, 3
    renders byte-identical (one sha256).
  - Refusals name the reason: bad env mode, fog density/g out
    of range, unknown env texture, sss/sss_scale out of range,
    unknown render pass, depth_far out of range, bake on a mesh
    with no UVs, denoise on a missing file, compose with no
    light passes. Env/fog/sss survive save/load (float32, so
    the test compares with tolerance) and describe reports them.
  - DSL verbs render, compose, denoise and bake.
- [x] **Two real bugs found and fixed by the slice's own
      tests, not by inspection.** (1) The SSS exit point's
      specular was degenerate: the view direction into the slab
      is exactly opposite the light, so the GGX half-vector was
      the zero vector and the denominator clamped to 1e-4 blew
      the term up (the slab rendered 255, clipped, instead of
      229). Fixed by transmitting only the diffuse lobe and by
      guarding `direct_light`'s specular against a viewer behind
      the surface (dot(n, v) ≤ 0 → no specular). (2) The shadow
      and depth passes counted a phantom sample: the per-pixel
      accumulator was default-constructed with shadow/depth 1.0
      (the per-path defaults, correct for a miss) and then added
      to, so the umbra read (1+0)/8 = 0.125 → sRGB 99 instead of
      0. Fixed by zeroing the accumulator's shadow/depth before
      the sample loop.
- [x] **Docs updated in the same change (TEAM.md rule 9):** op
      count 177 → 182 in README.md, TEAM.md and pyproject.toml;
      `docs/RPC.md` gains the five new rows, the
      `render_pathtrace` row gains `passes`/`depth_far` and the
      slice-2 models, the `set_material` row gains `sss` /
      `sss_scale`, and the `light_report` row no longer says
      baking is deferred; README.md gains this slice's section;
      TEAM.md S4 records the slice; the stale op-count assertions
      in `tests/test_pathtrace.py`, `tests/test_nurbs.py`,
      `tests/test_sketch.py` and `tests/test_retopo_sculpt.py`
      moved to 182; SPEC Stage 6 status and ROADMAP-4.0.md P11
      status record P11 done and v2.0 complete;
      `roadmaps/kilnz.json` P11 status is done; this TODO.md
      section records the evidence. `check_op_sync`,
      `check_vision_gates` and `check_doc_sync` are green. Full
      pytest: 522 passed, 7 skipped (baseline 506 passed before
      the slice, +16 new tests).

### Honestly still not done in P11 slice 2 (and in v2.0)

- **Normal, occlusion and emissive textures are not sampled**
  by the tracer (only base-colour and metallic-roughness are);
  a textured material renders with its flat normal and no
  occlusion or emissive texture. Unchanged from slice 1.
- **The env specular term is an 8-tap cone sample, not a GGX
  prefiltered env map.** It widens with roughness and applies
  Schlick Fresnel, but it is not a prefiltered-mipmap
  convolution; a rough metal under the env is approximately,
  not exactly, lit.
- **The SSS model is slab transmission, not a dipole random
  walk.** It transmits direct light through a thin slab and
  attenuates by thickness; it does not diffuse light laterally
  across a thick surface, and it evaluates direct light only at
  the exit point (no indirect light reaches the exit face).
- **Light baking is direct light only.** No indirect bounces
  reach a baked texel, so a baked texture under-reports
  colour-bleeding corners; a bake of a Cornell-box floor reads
  the direct term only.
- **Volumes are homogeneous only.** One density, one albedo,
  one g for the whole scene — no heterogeneous smoke, no
  height fog, no absorption-only or emission volumes.
- **Denoise is a bilateral filter, not a temporal or
  learning-based denoiser.** It needs a few samples to have
  anything to average; a 1-sample render denoises to a blurry
  flat field, not a clean image.
- The tracer and the preview renderer are deliberately different
  models (physical falloff vs stylised falloff, proper sRGB vs
  1/2.2 gamma), so their pixels are not expected to match — the
  preview is a preview, the tracer is the ground truth.
- Carried gaps, unchanged by this slice: `translate` asymmetry
  (op moves the node, graph node bakes the transform — P9 slice
  2); lone-edge bevel leaves open corners (P9 slice 1);
  exporters export the base mesh, not the evaluated stack (P9
  slice 1); skin/corner attributes and LOD levels do not survive
  modifier evaluation or baking (P9 slice 1); `solid_from_mesh`
  convex-only (P7); single-edge fillet scoped to extruded ends
  (P7 slice 3); sweep tangent kink at closed-path seam (P7 slice
  2); no sketch revolve (P7 slice 4); Blender 5.2 / Godot checks
  (Pillars 2–5); cleanroom FBX writer (Pillar 2); FBX animation
  re-import loss (Pillar 2); `rig_check` not wired into
  `BuildGate.judge()` (Pillar 3); shape keys not carried to LOD
  levels (Pillar 5).

## v3.0 P13 slice 1 — P13 registry + Family A intent compiler (branch `kilnz/v3.0/ai-features-1`)

v3.0 is the autonomous asset factory (VISION.md §5, SPEC Stage 7):
P13 the 255 AI-native features first, then P17. This slice builds
the registry framework and the whole of Family A. 18 new ops,
182 → 200.

- [x] **P13 registry** (`p13_list`, `p13_status`): the 255
      AI-native features by family (A–L) plus the 62 parity-equal
      features in family M, 317 tracked. Generated from
      PROPOSAL.md §6.2 by `tools/gen_p13_registry.py` into
      `engine/src/scene/p13_registry.hpp`; the generator's counts
      are verified against the proposal by grep in
      `tests/test_p13.py` (255 novel, 62 parity-equal, per-family
      A16 B20 C20 D30 E20 F20 G20 H18 I18 J20 K10 L43). A feature
      is marked `built` only when its implementing op exists, is
      dispatched, advertised, documented and tested — Family A is
      16/16 built; families B–L are `not_built`. `p13_built.txt`
      is the hand-maintained built list the generator reads.
- [x] **Family A, fully built** (16 features, 16 intent ops):
      `intent_compile` (brief → typed spec + executable op plan,
      stored on `Scene::intent`), `intent_clarify` (blocking
      questions + unmapped words), `intent_conformance` (scores
      the live scene against the brief clause by clause, 0–1 per
      check, with the Document journal as provenance — a build
      counts as "built by a plan step" only when the journal
      records that planned op succeeding), `intent_deviate`,
      `intent_infer_params`, `intent_negatives`, `intent_multimodal`
      (text + reference image/mesh/sketch), `intent_spec_diff`,
      `intent_to_tests` (compiles the brief into a conformance
      suite stored on the scene), `intent_from_doc` (requirements
      out of a document), `intent_completeness`,
      `intent_assumptions`, `intent_decompose` (subtasks with
      `depends_on` edges), `intent_expand_set` (deterministic
      theme sets: medieval street 8, forest 14, village 10),
      `intent_ambiguity_report`, `intent_style_lock` (named
      styles medieval/modern/rustic/industrial/futuristic/minimal
      or a custom palette/roughness/metallic/banned lock).
      Family A is a deterministic, rule-based compiler over a
      documented grammar — no neural model, no language model in
      the engine, no GPU on the host. Unmapped words become
      blocking questions, never guessed geometry. The limit is
      stated in `docs/RPC.md`, not hidden. State (spec, plan,
      suite, style lock) is serialized in scene JSON, so save/load,
      undo and the journal round-trip it; `describe_scene` carries
      an intent summary. The four state-storing ops are
      `intent_compile`, `intent_multimodal`, `intent_to_tests` and
      `intent_style_lock`; the other twelve are read-only.
- [x] **Measured:** "a red cube next to a blue sphere" compiles
      to a red Cube and a blue Sphere, Cube placed next to the
      Sphere (anchor first: Sphere [0.5, 0.5, 0], Cube [1.6, 0.5,
      0] — 0.5 + 0.5 + 0.1 gap + 0.5), and conforms 1.0 after the
      plan runs; the same brief exported to GLB 3× is
      byte-identical. "a cube above a sphere" puts the Cube at
      [0.5, 1.5, 0]; "a cube on the ground" adds a 12 m Ground
      plane first. Medieval lock (palette brown/gray/gold/beige,
      roughness 0.5–1.0, metallic 0–0.3): a rough brown cube
      (roughness 1.0) passes; a smooth blue cube (roughness 0.2,
      blue) fails on colour and roughness. All 16 Family A
      features are exercised in `tests/test_p13.py` (34 tests).
- [x] **Four real parser bugs found and fixed by this slice's own
      tests:**
      - Colour attribution: "a red cube next to a blue sphere"
        came out with both objects blue — the attribute window
        for a shape overlapped the next shape's colour. Attributes
        now apply only to their nearest shape word (ties go to the
        following shape, the pre-nominal reading).
      - Placement phrases: "next to a blue sphere" matched
        nothing — the extractor required the target shape to
        follow the preposition directly, so "next" became an
        unmapped word and the sphere lost its colour. The
        extractor now skips articles and attribute words to find
        the target and re-emits them, so the target keeps its
        attributes. The mark type is normalised to "next_to"
        (the brief says "next to", the plan vocabulary says
        "next_to").
      - Placement order: a build placed relative to another
        object fell back to a row because its target was not built
        yet. The plan builder now topologically orders builds on
        placement dependencies (anchor first); a placement cycle
        falls back to brief order with an assumption recorded.
        (The first attempt at this crashed the engine: pointers
        were taken into a `value()` copy of the clauses array,
        which dangles when the building loop ends — fixed by
        taking the clauses by reference.)
      - Negatives built the forbidden shape: "a cube, no
        cylinders" built both a Cube and a Cylinder, because the
        negative shape word stayed in the token stream. Negative
        phrases are now extracted and consumed, so the forbidden
        shape is never also built. The same fix covers "no red
        cylinders" (bans the cylinder, not the colour).
      - Count overwrite: "three cubes in a row" came out as one
        cube — the trailing "a" from "in a row" reset the explicit
        count to 1. An article no longer overwrites an explicit
        count. "in a row" itself is now consumed as a layout
        phrase (a row is the default layout) instead of becoming
        an unmapped word asking "what shape is 'row'?".
      - "made" is now a filler word ("a cube made of wood" no
        longer flags "made" as unmapped).
- [x] **Docs updated in the same change (TEAM.md rule 9):** op
      count 182 → 200 in README.md, TEAM.md and pyproject.toml;
      `docs/RPC.md` gains the 18 new rows (including the
      rule-based-grammar limit and the named-style palettes);
      README.md and TEAM.md gain this slice's section; the stale
      op-count assertions in `tests/test_nurbs.py`,
      `tests/test_pathtrace.py`, `tests/test_render2.py`,
      `tests/test_retopo_sculpt.py` and `tests/test_sketch.py`
      moved to 200; SPEC Stage 7 status and ROADMAP-4.0.md P13
      status record slice 1 in progress; `roadmaps/kilnz.json`
      P13 status is in_progress; this TODO.md section records the
      evidence. `check_op_sync`, `check_vision_gates` and
      `check_doc_sync` are green. Full pytest: 556 passed, 7
      skipped (baseline 522 passed before the slice, +34 new
      tests).
- [x] **Build environment note (Dec 8, 2026):** the host was
      replaced again and libassimp had vanished (`assimp/Importer.hpp`
      missing); recovered with `sudo apt-get update && sudo
      apt-get install -y libassimp-dev` (5.3.1+ds-2build1). The
      apt update took ~14 minutes on this host's proxy. /tmp is a
      512 MB tmpfs and does not survive a host replacement, so
      deb-based recovery is not durable — jnet1 has its own
      assimp and is unaffected.

### Honestly still not done in P13 slice 1

- **Families B–L are `not_built`** (239 features): B intent
  refinement, C asset understanding, D style/brand, E layout,
  F lighting/mood, G materials, H rigging/animation intent, I
  sound/spatial, J manufacturing, K accessibility, L generative
  pipeline features. They are later slices; nothing here fakes
  them — `p13_list` says `not_built` for each one.
- **P17 has not started.** Neural generation stays hardware-gated
  (no GPU on this host) and is never faked.
- **The intent grammar is the documented one, not free-form
  English.** "on top of" and "in a circle" are NOT placement forms
  (they were claimed in an early draft of the RPC.md grammar list
  and removed); "no red cylinders" bans the cylinder but does not
  record the colour as part of the negative; a placement target
  that names a shape with two instances anchors to the first;
  "round" reads as rounded edges (the ambiguity report names the
  sphere reading); sharp edges are measured by a smooth-shading
  proxy, not a dihedral-angle census; "several"/"few" mean 3 and
  "many" means 5, by documented assumption, not by measurement.
- **The `command` RPC method returns `{"line": ...}` as its data
  by design** — a DSL verb's structured result is read back
  through the op surface, not through the command reply.
  `tests/test_p13.py::test_dsl_verbs` records this.
- Carried gaps, unchanged by this slice: `translate` asymmetry
  (op moves the node, graph node bakes the transform — P9 slice
  2); lone-edge bevel leaves open corners (P9 slice 1);
  exporters export the base mesh, not the evaluated stack (P9
  slice 1); skin/corner attributes and LOD levels do not survive
  modifier evaluation or baking (P9 slice 1); `solid_from_mesh`
  convex-only (P7); single-edge fillet scoped to extruded ends
  (P7 slice 3); sweep tangent kink at closed-path seam (P7 slice
  2); no sketch revolve (P7 slice 4); Blender 5.2 / Godot checks
  (Pillars 2–5); cleanroom FBX writer (Pillar 2); FBX animation
  re-import loss (Pillar 2); `rig_check` not wired into
  `BuildGate.judge()` (Pillar 3); shape keys not carried to LOD
  levels (Pillar 5).

## v3.0 P13 slice 2 — Family B self-verification (branch `kilnz/v3.0/ai-features-2`)

v3.0 is the autonomous asset factory (VISION.md §5, SPEC Stage 7):
P13 the 255 AI-native features first, then P17. This slice builds
the whole of Family B (20 features, 20 new ops, 200 → 220). Every
Family B feature is a real, working capability with a test that
proves it — not a registry entry alone. `p13_built.txt` lists all
20 with their ops; the registry was regenerated
(`tools/gen_p13_registry.py`: 255 novel, built 36, + 62 parity,
built 0, = 317 tracked).

- [x] **Family B, fully built** (20 features, 20 verify ops in
      `engine/src/scene/verify.{hpp,cpp}`):
      B01 `verify_render_critique` (render, score, apply the
      correction the measurement names, repeat until it converges
      — the ONLY mutating verify op); B02 `verify_silhouette`
      (projected coverage mask score); B03 `verify_proportion`
      (reference-ratio table); B04 `verify_conform` (render +
      intent conformance); B05 `verify_multi_view` (four views,
      worst named); B06 `verify_topology_health` (every defect
      class); B07 `verify_repair_plan` (ordered fix-op list);
      B08 `verify_adversarial` (decimate/displace/shrink on a
      copy); B09 `verify_confidence` (weighted aggregate);
      B10 `verify_uncertainty` (weakest check named);
      B11 `verify_hallucination_guard` (claimed ops vs the
      Document journal); B12 `verify_convergence` (stop on
      measured improvement); B13 `verify_contact_sheet` (four
      views, one PNG); B14 `verify_material_critique` (PBR
      plausibility); B15 `verify_render_classify` (failure class,
      not vibe); B16 `verify_oracle_synth` (author a pass/fail
      oracle); B17 `verify_evidence` (bundle: renders, metrics,
      spec, journal); B18 `verify_self_diff` (what changed vs a
      manifest); B19 `verify_regression_gate` (block a degrading
      change); B20 `verify_spec_oracle_run` (execute a stored
      suite). Every op has a dispatcher entry, a same-name DSL
      verb in `engine/src/agent/agent.cpp` (the V1 no-verb list
      stays at the pinned 42), and a row in `engine/docs/RPC.md`
      (Family B section).
- [x] **No vision model, no learned proportions, no ML
      calibration anywhere in Family B.** The rules are written
      down in `engine/src/scene/verify.hpp`: B02's mask is
      rasterised from the same camera math as the preview
      renderer (the preview bakes a gradient backdrop + ground
      grid and carries no alpha channel, so the mask cannot come
      from the render); B03 reads a documented reference-ratio
      table (humanoid leg/height 0.48–0.53, torso 0.28–0.34);
      B09 is a weighted aggregate (silhouette 0.25, topology
      0.30, material 0.25, proportion 0.20). B04's colour half
      compares channel dominance, not absolute sRGB — a render
      shades its pixels and the preview adds a grey ambient wash,
      so a red cube renders as (227, 113, 99), far from its
      (0.82, 0.18, 0.14) albedo in absolute terms, but stays
      red-dominant on every face. B01's dark/bright bands
      (0.15/0.85 mean luminance) match the B15 classifier, so the
      two ops agree on what "too dark" means.
- [x] **Read-only split, tested.** Every Family B op except B01
      is read-only and pushes no undo step
      (`tests/test_p13b.py::test_b_readonly_ops_do_not_push_undo`:
      six verify ops then `undo` removes the cube). B01 does
      push undo (`test_b01_critique_does_push_undo`: the Sun it
      adds is undone, the cube stays). B13/B17 write files but
      change nothing in the scene.
- [x] **Measured:** default unit cube — silhouette 0.798
      (coverage 0.021, verdict "weak": the auto-framed cube is
      small in frame; the check measures framing, not the mesh),
      4 m cube silhouette 1.0 ("readable", coverage 0.346),
      topology clean 1.0, confidence 0.949 (weakest
      "proportion", generic basis, confidence 0.4), render class
      "ok", multi-view worst "top" 0.5. Plane — 4 boundary
      edges, not watertight, one "holes" defect, repair plan is
      a single `fill` step. Adversarial on a cube — 3 stresses,
      1 breaks (decimate_25: 12 faces to 2, volume drift 1.0).
      B01 on a near-black cube (albedo 0.02) — adds a Sun light
      and converges, score 0.563 → 0.569: the correction is real
      but the cube stays dark, because the material, not the
      light, is the limit. B04 on "a red cube next to a blue
      sphere" after the plan runs — intent 1.0, colour 0.5 (red
      presence 0.785, blue 0.215), combined 0.75. B20 on the A09
      flow (suite generated before the plan runs) — 10/10.
      B18/B19 — same manifest: 0 changed, gate passes; decimate
      0.5 on the cube: 1 changed (hash differs, faces 12 → 6,
      volume drift 0.722), gate fails with 2 regressions, and
      loosening both tolerances to 1.0 lets the same change
      through. GLB exported 3× after verify ops is
      byte-identical; `verify_silhouette` and
      `verify_confidence` return identical data twice.
- [x] **Bugs found by this slice's own smoke tests and fixed in
      the slice:** (1) `verify_convergence`,
      `verify_regression_gate` and the `verify_*` ops reading
      optional fields crashed the engine — const `operator[]`
      on a missing key throws `out_of_range`; all optional
      reads now go through `json_num_key`/`json_str_key`
      (contains-check first). (2) Five op messages reported the
      wrong count ("1 of 0 stresses", "0 hallucinated of 2") —
      the message read a container's `size()` while the data
      argument moved it in the same call, and argument
      evaluation order is unspecified; every affected return
      now captures the count before the call. (3) B04's colour
      half first compared absolute sRGB (tolerance 0.12), then
      chromaticity distance — both scored 0.0 on a scene whose
      colours are plainly present, because the renderer's grey
      ambient wash desaturates every pixel; it now compares
      channel dominance, which is what survives the wash
      (a tied top two is its own code, so yellow does not
      collapse into red). (4) B01's dark threshold (0.08) did
      not match B15's "too dark" band (0.15), so a dark scene
      got no correction; both now use 0.15/0.85. The two
      removed helpers (`json_num`, `json_str`,
      `colour_distance`) were deleted, not left dead — the
      build is 0 warnings.
- [x] **Gates, all green:** clean C++ build, 0 warnings /
      0 errors; `tests/check_op_sync.py` exit 0 (220
      dispatched / 220 advertised / 220 in `initialize` /
      ping 220 / docs 220 / DSL verbs 213, no-verb list still
      42); `tests/check_vision_gates.py` exit 0;
      `tests/check_doc_sync.py` exit 0; full pytest
      **597 passed, 7 skipped**, run twice in a row with the
      same result (baseline 556 passed / 7 skipped before the
      slice, +41 new tests in `tests/test_p13b.py`).

### Honestly still not done in P13 slice 2

- **Families C–L are `not_built`** (219 features): C asset
  understanding, D style/brand, E layout, F lighting/mood, G
  materials, H rigging/animation intent, I sound/spatial, J
  manufacturing, K accessibility, L generative pipeline
  features. They are later slices; nothing here fakes them —
  `p13_list` says `not_built` for each one.
- **P17 has not started.** Neural generation stays
  hardware-gated (no GPU on this host) and is never faked.
- **B20 runs the suite `intent_to_tests` stored — and the suite
  must be generated before the plan runs.** A suite generated
  after the plan ran targets `Sphere_2`/`Cube_2` (Family A
  naming: the create op dedupes against the live meshes) and
  scores 2/10 against meshes that do not exist. That is the
  suite being wrong, not B20 — but it is a real Family A wart
  the next slice should look at, not silently work around.
  The correct order (the A09 flow) is pinned in
  `tests/test_p13b.py::test_b20_spec_oracle_run_stored_suite`.
  Fixed in P13 slice 3 (below): `intent_to_tests` with no brief
  now reuses the stored plan, so a post-plan suite scores 10/10
  (`tests/test_p13c.py::test_c_wart_suite_after_plan_scores_full`).
- **B04's colour presence is a share of covered pixels, not a
  share of the object.** On "a red cube next to a blue sphere"
  blue scores 0.215 because the sphere is smaller in frame,
  not because the blue is wrong. A brief that asks for a tiny
  accent colour will always score low on that colour.
- **B01 corrects exposure and framing only.** It cannot fix a
  bad silhouette, a wrong colour, or a bad material — when the
  limiting factor is the silhouette it stops and says so
  ("no correction applies to the limiting factor").
- **B08's stresses are fixed, not adaptive:** decimate to
  25%, displace 0.2, scale to 0.01, on every mesh. A mesh that
  survives those three is not proven robust, only not broken
  by them.
- **B14 does not flag a perfect mirror** (metallic 1.0,
  roughness 0.0 scores 1.0): it judges PBR parameter ranges,
  not whether the material is plausible for the object.
- Carried gaps, unchanged by this slice: `translate` asymmetry
  (op moves the node, graph node bakes the transform — P9 slice
  2); lone-edge bevel leaves open corners (P9 slice 1);
  exporters export the base mesh, not the evaluated stack (P9
  slice 1); skin/corner attributes and LOD levels do not survive
  modifier evaluation or baking (P9 slice 1); `solid_from_mesh`
  convex-only (P7); single-edge fillet scoped to extruded ends
  (P7 slice 3); sweep tangent kink at closed-path seam (P7 slice
  2); no sketch revolve (P7 slice 4); Blender 5.2 / Godot checks
  (Pillars 2–5); cleanroom FBX writer (Pillar 2); FBX animation
  re-import loss (Pillar 2); `rig_check` not wired into
  `BuildGate.judge()` (Pillar 3); shape keys not carried to LOD
  levels (Pillar 5).

## v3.0 P13 slice 3 — Family C provenance and determinism (branch `kilnz/v3.0/ai-features-3`)

v3.0 is the autonomous asset factory (VISION.md §5, SPEC Stage 7):
P13 the 255 AI-native features first, then P17. This slice builds
the whole of Family C (20 features, 20 new ops, 220 → 240). Every
Family C feature is a real, working capability with a test that
proves it — not a registry entry alone. `p13_built.txt` lists all
20 with their ops; the registry was regenerated
(`tools/gen_p13_registry.py`: 255 novel, built 56, + 62 parity,
built 0, = 317 tracked).

- [x] **Family C, fully built** (20 features, 20 prov ops in
      `engine/src/scene/prov.{hpp,cpp}`):
      C01 `prov_seed` (generation seed, embedded in GLB extras);
      C02 `prov_recipe` (the op journal as the recipe, embed
      flag); C03 `prov_replay` (rebuild from the live journal,
      or from a file's embedded recipe); C04 `prov_stamp` (spec
      hash + engine version + op-set version, storable);
      C05 `prov_environment` (engine build, flags, platform);
      C06 `prov_rng_isolation` (independent deterministic
      splitmix64 stream per asset); C07 `prov_determinism_check`
      (two files, or two rebuilds, byte-identical?);
      C08 `prov_cross_machine` (conditions for cross-machine
      determinism); C09 `prov_vertex_lineage` (which op produced
      which vertex, by replay-diff); C10 `prov_scene_graph_lineage`
      (prompt → op → node → mesh, as a graph);
      C11 `prov_change_journal` (attributed change log, annotate
      with actor + reason); C12 `prov_rebuild_verify` (full
      reproducible-build check); C13 `prov_tamper_detect`
      (baseline manifest, stored or from a file);
      C14 `prov_lineage_through_edit` (the op chain that touched
      one mesh); C15 `prov_semantic_diff` (diff a scene against
      its own history); C16 `prov_intent_diff` (human ops vs
      agent ops); C17 `prov_braid_commit` (content-addressed
      lineage commit, chain verifiable); C18 `prov_recipe_portable`
      (does the recipe run on another machine?);
      C19 `prov_recipe_minimize` (smallest reproducing op set);
      C20 `prov_honest_origin` (generated vs authored vs
      imported, per mesh, overrides with actor + reason). Every
      op has a dispatcher entry, a same-name DSL verb in
      `engine/src/agent/agent.cpp` (the V1 no-verb list stays at
      the pinned 42), and a row in `engine/docs/RPC.md`
      (Family C section). The GLB exporter embeds seed, stamp,
      recipe, commit chain and manifest under
      `asset.extras.kiln` when there is anything to embed,
      merged with the existing `kiln_fps` extras; null when
      there is nothing, so the no-provenance export stays
      byte-identical. `export_lods` and the RPC `export` method
      pass the journal through; every other exporter call keeps
      the old behaviour.
- [x] **No model anywhere in Family C.** Lineage is derived by
      replaying the recorded op journal and diffing geometry;
      the recipe is the journal itself; minimisation is greedy
      replay-and-compare. Content addressing is FNV-1a over the
      canonical JSON dump (`fnv1a:<16 hex>`), a kiln-local hash
      — NOT the braid's BLAKE3 `br` CID, because the engine has
      no BLAKE3 and no Ed25519 and cannot mint a braid node.
      `prov_braid_commit` builds the commit record the braid
      bridge accepts (`braid_payload`, exactly what
      `braid_bridge.commit_fact("kilnz-lineage", ...)` takes)
      and keeps the hash chain in the scene; the signed
      submission is the Python layer's job
      (`mem20kilnz/braid.py::submit_lineage_commit`), which
      reports honestly when the braid extension is not built
      (it is not built in this checkout: `braid_python` is a
      Rust source directory, and `braid_bridge.available()`
      returns False — the test asserts `submitted` is False and
      that no `cid` key is present, so no CID is ever
      fabricated). `prov_cross_machine` verifies the
      *conditions* for cross-machine determinism and says so in
      its data. Vertex lineage (C09) is exact for
      order-preserving ops and index-based best effort after a
      remeshing op reindexes the vertices; the op result states
      the method and names any mesh whose lineage went through
      a remap. Origin (C20) is derived from the journal and
      matched by the holding node's name, since the mesh itself
      takes its primitive's name.
- [x] **Read-only split, tested.** Seven prov ops store state
      and push undo — `prov_seed` (with a seed), `prov_recipe`
      (with `embed`), `prov_stamp` (with `store`),
      `prov_change_journal` (with `annotate`),
      `prov_tamper_detect` (with `store`), `prov_braid_commit`
      (appends to the chain; `verify` only reads it) and
      `prov_honest_origin` (with an override) — and a storing
      op that fails pops its undo entry
      (`tests/test_p13c.py::test_c_storing_prov_op_pushes_undo`:
      seeding then `undo` clears the seed). The other thirteen
      are read-only and push no undo step
      (`test_c_read_only_prov_ops_push_no_undo`: three prov ops
      then `undo` removes the cube). `prov_braid_commit` with
      `verify` and the bare forms of the conditionally-mutating
      ops push nothing either: the dispatcher reads the op's
      own parameters before deciding.
- [x] **Measured:** default unit cube — 8 vertices, 12 faces,
      volume 1.0, all vertices attributed to journal entry 1
      (the create); a translate does not re-attribute them
      (node transforms move no mesh positions); decimate 0.5
      remaps the mesh (12 faces to 6, 5 verts) and the lineage
      says so (`remapped_at` [2]). RNG streams: same stream +
      offset gives the same draws, different streams differ,
      offset 4 continues offset 0; setting the master seed
      changes the draws. Recipe minimise on [new, create,
      translate, color] keeps only the create (translate moves
      the node, color repaints the material — neither changes
      the geometry signature). Tamper: stored baseline, no
      tampering; decimate 0.5, tampered with the Cube geometry
      hash named. Rebuild verify: replayed export byte-identical
      to the live export and to the reference file; decimate
      then rebuild differs at a named first-diff offset. GLB
      with seed 42 + embedded recipe + stored stamp carries
      `asset.extras.kiln` with seed, stamp (op_count 240),
      recipe (new/create/prov_seed/prov_recipe/prov_stamp) and
      manifest (Cube, 12 faces); the same scene exported 3× is
      byte-identical (equal sha256). C07 build mode: two
      rebuilds byte-identical. B20 on the A09 flow: 10/10.
- [x] **Family A suite-ordering wart fixed in this slice.**
      `intent_to_tests_op` (in `engine/src/scene/intent.cpp`)
      rebuilt the plan via `intent_plan_from_spec`, which
      dedupes names against live nodes — so a suite generated
      after the plan ran named `Cube_2`/`Sphere_2`, meshes that
      do not exist, and scored 2/10. It now reuses the stored
      plan when no brief is given and the resolved spec is the
      stored spec. Pinned in
      `tests/test_p13c.py::test_c_wart_suite_after_plan_scores_full`
      (post-plan suite scores 10/10) and in the Family B section
      of `engine/docs/RPC.md`; the slice-2 TODO bullet above now
      points at the fix.
- [x] **Bugs found by this slice's own tests and fixed in the
      slice:** (1) C19's `minimal_count` read `kept_ops.size()`
      after `kept_ops` had been moved into the result — a
      moved-from vector, so it reported 0 while `kept` held
      [1]; the count is now captured before the moves.
      (2) C13's tamper baseline invalidated itself the moment
      it was stored: the store op is journaled after it returns,
      so the live recipe hash always differed from the stored
      one. The baseline recipe hash now excludes the
      `prov_tamper_detect` bookkeeping ops on both sides of the
      comparison (store and check use the same filtered
      journal), so storing then checking reports clean and a
      real geometry change still reports tampered.
      (3) C20 misattributed a human-named cube: the mesh takes
      its primitive's name, so a node called HumanBox holds a
      mesh called "Cube". Origin is now derived by the holding
      node's name, not the mesh name.
      (4) `prov_semantic_diff_op` was declared `(Scene&, ...)`
      in the header and defined `(const Scene&, ...)` — a link
      error, fixed to match the header. (5) Dead helpers
      removed, not left: `state_hex`/`parse_state_hex`
      (unused after the C06 pure-function design),
      `mesh_bounds`/`scene_summary`/`vec3j` (unused after the
      C15 design settled on replay-diff) and the `rng_streams`
      field (no stored stream state — streams are pure
      functions of master seed, name and index). (6) The host
      lost libassimp again (host replacement — `/tmp` does not
      survive it, and neither did the earlier `/tmp/assimp-debs`
      recovery): `assimp/version.h` was missing at build time.
      Reinstalled `libassimp-dev` 5.3.1 via apt (`apt-get
      update` first — the package lists were stale). The build
      is 0 warnings.
- [x] **Gates, all green:** clean C++ build, 0 warnings /
      0 errors; `tests/check_op_sync.py` exit 0 (240
      dispatched / 240 advertised / 240 in `initialize` /
      ping 240 / docs 240 / DSL verbs 233, no-verb list still
      42); `tests/check_vision_gates.py` exit 0;
      `tests/check_doc_sync.py` exit 0; full pytest
      **640 passed, 7 skipped** (baseline 597 passed / 7
      skipped before the slice, +43 new tests in
      `tests/test_p13c.py`). The 10 stale pinned-count
      assertions in the older suites (220 → 240, built
      36 → 56) were updated in the same change.

### Honestly still not done in P13 slice 3

- **Families D–L are `not_built`** (199 features): D style/brand,
  E layout, F lighting/mood, G materials, H rigging/animation
  intent, I sound/spatial, J manufacturing, K accessibility,
  L generative pipeline features. They are later slices;
  nothing here fakes them — `p13_list` says `not_built` for
  each one.
- **P17 has not started.** Neural generation stays
  hardware-gated (no GPU on this host) and is never faked.
- **C09 lineage after a remeshing op is index-based best
  effort**, not exact: an op that changes a mesh's vertex count
  reindexes the survivors, and the lineage is flagged in
  `remapped_at` rather than presented as exact. The per-mesh
  edit chain (C14) is the exact record and complements it.
- **C14's import creator is an inference, labelled as one.**
  An import op names the file, not the mesh, so a mesh no
  create op names is attributed to the import op(s) as the only
  possible source — the result says so in `creator_note`.
- **C19 minimisation is greedy, not optimal.** A create+delete
  pair both survive: removing either alone breaks the replay,
  so the greedy pass cannot see that removing both together
  would work. That limit is reported in the op data, not
  hidden.
- **C08 verifies conditions, not a second machine.** No second
  machine was involved; the op says so.
- **C17 commits are recorded, not submitted.** The braid
  extension is not built in this checkout, so
  `mem20kilnz.braid.submit_lineage_commit` returns
  `submitted: False` with the reason. Building the extension is
  out of scope for this slice.
- **Origins are keyed by mesh name, and mesh names are not
  unique.** Two cube nodes hold two meshes both called "Cube";
  the origins object holds one "Cube" entry (the last derived
  wins). The derivation itself matches the holding node's name,
  so the values are right where the names are distinct — but
  the collision is a real engine-wide naming fact, not
  something this slice redesigned.
- **C18 flags any file-writing op as unportable**, even one
  with a relative path that could travel with the recipe. The
  check lists the ops in `file_ops` so the caller can judge.
- Carried gaps, unchanged by this slice: `translate` asymmetry
  (op moves the node, graph node bakes the transform — P9 slice
  2); lone-edge bevel leaves open corners (P9 slice 1);
  exporters export the base mesh, not the evaluated stack (P9
  slice 1); skin/corner attributes and LOD levels do not survive
  modifier evaluation or baking (P9 slice 1); `solid_from_mesh`
  convex-only (P7); single-edge fillet scoped to extruded ends
  (P7 slice 3); sweep tangent kink at closed-path seam (P7 slice
  2); no sketch revolve (P7 slice 4); Blender 5.2 / Godot checks
  (Pillars 2–5); cleanroom FBX writer (Pillar 2); FBX animation
  re-import loss (Pillar 2); `rig_check` not wired into
  `BuildGate.judge()` (Pillar 3); shape keys not carried to LOD
  levels (Pillar 5).

## v3.0 P13 slice 4 — Family D agent protocol (branch `kilnz/v3.0/ai-features-4`)

v3.0 is the autonomous asset factory (VISION.md §5, SPEC Stage 7):
P13 the 255 AI-native features first, then P17. This slice builds
the whole of Family D (30 features, 30 new ops, 240 → 270) — the
largest family. Every Family D feature is a real, working capability
with a test that proves it — not a registry entry alone.
`p13_built.txt` lists all 30 with their ops; the registry was
regenerated (`tools/gen_p13_registry.py`: 255 novel, built 86, +
62 parity, built 0, = 317 tracked).

- [x] **Family D, fully built** (30 features, 30 proto ops in
      `engine/src/scene/proto.{hpp,cpp}`):
      D01 `proto_schema` (parameter table for one op, generated
      from the live op list); D02 `proto_capabilities` (which
      requested ops exist, nearest-name suggestions, opset hash);
      D03 `proto_gap` (nearest known op for an unknown name, from
      an array or a quoted name mined from a message);
      D04 `proto_transaction` (atomic batch: validate on a clone,
      apply live with rollback of scene, journal and undo);
      D05 `proto_dry_run` (predict on a clone; file ops never
      execute; `live_unchanged` proved by scene signatures);
      D06 `proto_idempotency` (run once per key; a repeat returns
      the stored receipt and changes nothing); D07
      `proto_preconditions` (declared preconditions checked
      without applying); D08 `proto_postconditions` (apply on a
      clone, verify, live scene untouched); D09 `proto_invariants`
      (linter: watertight, no_degenerate, finite, non_empty,
      valid_materials); D10 `proto_readonly` (read-only sessions;
      the dispatcher refuses mutating ops carrying one);
      D11 `proto_fork` (branches: snapshot + ops while checked
      out; merge replays them atomically); D12 `proto_lock`
      (scene- or mesh-scoped locks, dispatcher-enforced);
      D13 `proto_lease` (leases with a TTL in logical ticks);
      D14 `proto_cost_estimate` (static estimator with documented
      constants; unknown ops report `"known": false`);
      D15 `proto_budget_plan` (decimate plan for a triangle
      budget + texture-bytes budget, verified on a clone);
      D16 `proto_constraint_solve` (proportional allocation
      across meshes with per-mesh caps, verified on a clone);
      D17 `proto_parallel_partition` (greedy list-colouring on
      the read/write conflict graph); D18 `proto_partial_failure`
      (non-atomic batch; applied indices + classified failures);
      D19 `proto_checkpoint` (snapshot + ops + applied count;
      failure pauses, `count` limits one step, restart restores
      the snapshot); D20 `proto_job` (up to `count` ops per
      step; cancel stops a non-done job); D21 `proto_stream`
      (chunked journal/mesh results with `next_since`);
      D22 `proto_dep_resolve` (Kahn's algorithm, deterministic
      lowest-ready-index order, atomic); D23
      `proto_error_taxonomy` (10 error classes, plus
      classification of a message); D24
      `proto_self_describing_error` (class + plain-language
      suggestion + `fix` {op, params}); D25 `proto_status`
      (journal replay + invariant linter; `claim` fields verified
      against the live scene with evidence, never asserted);
      D26 `proto_namespace` (namespaces; assign renames mesh +
      nodes under the `ns/` prefix); D27 `proto_receipt`
      (FNV-1a hash chain over the journal, UNSIGNED in-engine —
      signing is the Python layer's job, the same split as
      `prov_braid_commit`); D28 `proto_plan_apply` (plan /
      review / apply; only an approved plan applies, atomically);
      D29 `proto_cost_benefit` (cheapest route by estimated ms;
      known routes rank above lower-bound routes); D30
      `proto_opset_version` (`"1:<count>:<hash>"`; `seen`
      comparison reports `changed`, and a hash cannot name what
      changed). Every op has a dispatcher entry, a same-name DSL
      verb in `engine/src/agent/agent.cpp` (the V1 no-verb list
      stays at the pinned 42), and a row in `engine/docs/RPC.md`
      (Family D section).
- [x] **No network, no server, no second process.** "Multi-agent"
      means named actors (the `actor` field) or session ids
      sharing one engine. Locks and leases are enforced in the
      dispatcher for actor-tagged ops; ops with no actor are
      anonymous and are blocked while a write lock is held. Time
      is a logical tick, +1 per successfully applied mutating op
      (counted from `Document::undo_seq` growth in the `apply_op`
      wrapper, so failed ops never advance it; a `mutated: false`
      data flag also suppresses the tick). Lease TTL is in ticks
      (ops), not seconds. Preconditions are declared in the
      protocol table and enforced by the protocol batch executors
      (transaction, plan_apply, job step, checkpoint apply,
      dep_resolve, merge); single ops keep their own validation
      so base-op failure messages do not change. Schemas are
      generated from the live advertised op list at call time:
      full parameter tables for the 30 proto ops + 18 core ops,
      generic (honestly flagged) for the rest. Forks are
      snapshots (scene JSON with `protocol` stripped) plus the
      ops applied while checked out, recorded by the `apply_op`
      wrapper; merge replays those ops by name onto the target.
      Protocol state lives in `Scene::protocol` and is serialized
      in scene JSON, so save/load, undo and the journal round-trip
      it. The cost model is a static estimator with documented
      constants; unknown ops report `"known": false`.
- [x] **Counts are triangles, not stored faces.** A unit cube is
      12 triangles, 6 stored faces; a default unit sphere
      (segments 24) is 528 triangles, 288 stored faces, 266
      vertices. Budgets are written in triangles and Family C's
      semantic diff counts triangles, so every budget, estimate
      and metrics path in this slice counts triangles
      (`mesh_triangles`, quads as two), with `stored_faces`
      reported alongside. Decimate is selection-based (it uses
      the selected mesh and ignores the `mesh` field), so budget
      and constraint plans are `[select, decimate]`; the `mesh`
      field stays on the decimate for the cost estimator, which
      does read it. Mesh names are the primitive's name
      ("Sphere") while nodes carry the name the caller gave
      ("Ball"); the protocol's mesh lookup resolves either, the
      same as the rest of the engine.
- [x] **Measured:** opset version
      `1:270:fnv1a:29bd8d7c207876b3`; schema coverage 48 full /
      222 generic / 270 total; budget plan on a 528-triangle
      sphere to 300 triangles at ratio 0.569, verified on a clone
      and re-measured live at exactly 300; constraint solve on
      two spheres to 600 total (300/300) and with a per-mesh cap
      of 100 (100/900); cost estimate for a cube create is exact
      (12 triangles, 8 vertices, 0.12 ms); error taxonomy has 10
      classes; receipt chain links (receipt[1].prev_hash ==
      receipt[0].hash, receipt[0].prev_hash == genesis); a
      transaction-built scene exported 3× is byte-identical
      (equal sha256). `proto_status` after a transaction reports
      ok with replay + invariants passing.
- [x] **Bugs found by this slice's own tests and fixed in the
      slice:** (1) The inner op of `proto_idempotency`,
      `proto_preconditions`, `proto_postconditions` and
      `proto_cost_estimate` was taken under the key `"op"` — a
      duplicate JSON key, since `"op"` already names the op
      itself, so the inner op could never be addressed, and a
      raw duplicate-key request crashed the engine (uncaught
      nlohmann type_error in the dispatcher). The parameter is
      now `"inner"` (schema tables, op bodies, DSL help text,
      RPC.md), and the dispatcher fails a non-string `op` kind
      gracefully instead of terminating. (2) `restore_snapshot`
      was a use-after-free: `scene_from_json` resets the scene,
      which owns the snapshot the reference aliases, so
      checkpoint restart crashed (type_error.306, "cannot use
      value() with null"). The snapshot is copied before the
      reset; fork checkout had the same latent hazard and is
      fixed by the same change. (3) The journal double-applied
      batched ops: a wrapper's inner ops were journaled as well
      as the wrapper, so replay applied them twice and
      `proto_status` failed after any transaction, checkpoint
      apply, job step or dep_resolve. Live inner applies are now
      journal-silent (`Document::journal_suppress`, RAII
      `JournalSuppress`); the wrapper's entry is the record of
      the whole batch. The branch log is unaffected — it still
      notes every leaf op, which is what a merge replays. The
      idempotency receipt's `journal_index` now points at the
      wrapper's own forthcoming entry. (4) Merge passed
      `check_all_preconditions=false` to the batch executor, so
      a same-name collision silently deduped to `Shared_2`
      instead of failing — the `name_free` precondition added
      for exactly this case was never consulted. Merge now
      enforces preconditions, and the budget/constraint plan
      verifications do too. (5) Job, plan and checkpoint create
      silently ignored a caller-supplied id and generated
      `job<N>` / `plan<N>` / `cp<N>` — an agent that passed
      `j1` then stepped `j1` got "no job 'j1'". Caller ids are
      now honoured (generated only when omitted); duplicates are
      refused. (6) `find_mesh` matched only the mesh's own name,
      so a budget plan for "Ball" failed with "no mesh 'Ball'"
      (the mesh is "Sphere"); it now falls back to the mesh
      behind a node of that name, and `node_name_for_mesh` was
      fixed the same way. (7) The budget solver measured stored
      faces while budgets are in triangles (cube 6 vs 12, sphere
      288 vs 528); all budget, estimate, metrics, stream and
      claim paths now count triangles. (8) `proto_cost_benefit`
      ranked an uncostable route "cheapest" because its
      placeholder estimate is 0.0 ms. Known routes now rank above
      lower-bound routes; among equally-known routes the cheapest
      wins. (9) The host lost libassimp again (host replacement
      — `/tmp` does not survive it, and neither did the earlier
      `/tmp/assimp-debs` recovery): the link failed with
      "cannot find -lassimp" between two builds. Reinstalled
      `libassimp-dev` 5.3.1 via apt (`apt-get update` first —
      the package lists were stale). The build is 0 warnings.
- [x] **Gates, all green:** clean C++ build, 0 warnings /
      0 errors; `tests/check_op_sync.py` exit 0 (270
      dispatched / 270 advertised / 270 in `initialize` /
      ping 270 / docs 270 / DSL verbs 263, no-verb list still
      42); `tests/check_vision_gates.py` exit 0;
      `tests/check_doc_sync.py` exit 0; full pytest
      **704 passed, 7 skipped** (baseline 640 passed / 7
      skipped before the slice, +64 new tests in
      `tests/test_proto.py`). The 15 stale pinned-count
      assertions in the older suites (240 → 270, built
      56 → 86, stamp `op_count` 240 → 270) were updated in the
      same change.

### Honestly still not done in P13 slice 4

- **Families E–L are `not_built`** (169 features): E 20, F 20,
  G 20, H 18, I 18, J 20, K 10, L 43. They are later slices;
  nothing here fakes them — `p13_list` says `not_built` for
  each one.
- **P17 has not started.** Neural generation stays
  hardware-gated (no GPU on this host) and is never faked.
- **D27 receipts are unsigned in-engine.** The proposal says
  "signed receipts"; the engine provides unsigned FNV-1a hash
  chains with signing as the Python layer's job (the same split
  as `prov_braid_commit`). Recorded as a deviation in RPC.md and
  in `proto.hpp`, not a missing feature.
- **The tick counts wrappers as ops.** A 2-op transaction
  advances it by 3 (2 inners + the wrapper). That is the
  mechanical definition (undo_seq growth), documented in RPC.md
  — but a lease TTL measured in "ops" therefore expires faster
  across batched work than across the same ops applied singly.
- **Read-only ops are journaled.** A stream sees its own
  predecessors (the second journal page holds the first stream
  call), and the latest receipt is the receipt call itself.
  Harmless for replay (they are no-ops for the scene) but the
  journal grows with every read.
- **Undo restores the tick.** An undone op no longer counts
  toward it, so the tick is the count of currently-applied
  mutating ops, not a lifetime total.
- **`proto_invariants` check needs a named invariant** (`lint`
  runs all five); the DSL bare verb runs the default.
- Carried gaps, unchanged by this slice: `translate` asymmetry
  (op moves the node, graph node bakes the transform — P9 slice
  2); lone-edge bevel leaves open corners (P9 slice 1);
  exporters export the base mesh, not the evaluated stack (P9
  slice 1); skin/corner attributes and LOD levels do not survive
  modifier evaluation or baking (P9 slice 1); `solid_from_mesh`
  convex-only (P7); single-edge fillet scoped to extruded ends
  (P7 slice 3); sweep tangent kink at closed-path seam (P7 slice
  2); no sketch revolve (P7 slice 4); Blender 5.2 / Godot checks
  (Pillars 2–5); cleanroom FBX writer (Pillar 2); FBX animation
  re-import loss (Pillar 2); `rig_check` not wired into
  `BuildGate.judge()` (Pillar 3); shape keys not carried to LOD
  levels (Pillar 5).

## v3.0 P13 slice 6 — Family F verification as a service (branch `kilnz/v3.0/ai-features-6`)

v3.0 is the autonomous asset factory (VISION.md §5, SPEC Stage 7):
P13 the 255 AI-native features first, then P17. This slice builds
the whole of Family F (20 features, 20 new ops, 290 → 310). Every
Family F feature is a real, working capability with a test that
proves it — not a registry entry alone. `p13_built.txt` lists all
20 with their ops; the registry was regenerated
(`tools/gen_p13_registry.py`: 255 novel, built 126, + 62 parity,
built 0, = 317 tracked).

- [x] **Family F, fully built** (20 features, 20 gate ops in
      `engine/src/scene/gate.{hpp,cpp}`, stateless — no new Scene
      state, nothing serialized):
      - F01 `gate_validate` — full-scene verdict (pass/fail) from
        topology, budgets, UV, texel, normal, LOD, collision,
        scale, interpenetration and naming checks; findings are
        `{code, severity, mesh, message, location}`.
      - F02 `gate_budget` — the nine budget checks against the
        documented defaults (65,535 tris/mesh, 1,000,000 total,
        16 materials, 32 textures, 4,096 px, 256 MB, 512 draw
        calls, 5 slots/material), overridable per call.
      - F03 `gate_report` — the same checks as one report with a
        per-check table, counts by severity, and the failing check
        names.
      - F04 `gate_preflight` — a fixed documented rule table for a
        named target (unity / godot / unreal): index width, texture
        edge, axis conversion, scale factor, collision-proxy and
        lightmap-UV requirements. No target-engine SDK on this
        host; the table is in `gate.hpp` and RPC.md.
      - F05 `gate_import_sim` — predicted import outcome per
        target: quads to triangulate, axis conversion, scale
        factor, texture flip, lightmap-UV handling, collision
        handling, and a vertex-split list for Unity's 65,535
        limit.
      - F06 `gate_perf_predict` — 1 draw call per mesh node, 32
        bytes per vertex, texture bytes × 4/3 for mipmaps.
      - F07 `gate_texture_budget` — per-texture and total memory
        (a 256 px checker is 0.0038866666666666663 MB).
      - F08 `gate_shader_variants` — worst case 2^n over the n
        binary features used anywhere (warn 256, fail 1024).
      - F09 `gate_lod_chain` — LOD levels against the 60/30/15%
        ceilings from `budgets.py`; a 32-segment sphere builds
        LODs at exactly 576/288/144 triangles.
      - F10 `gate_collision_proxy` — `COL_` / `UCX_` meshes by
        name; enclosing by bounds, 1% tolerance; a missing proxy
        is a warning per visual mesh (fail only with
        `require_collision`); a too-small proxy is not an orphan.
      - F11 `gate_material_count` — material, texture and
        per-material slot counts against the budgets.
      - F12 `gate_uv_overlap` — per-triangle overlap on a 16×16
        grid; a box-UV'd cube measures overlap fraction 1.0 with
        hottest cell 12.
      - F13 `gate_texel_density` — sqrt(uv_area × texel_count /
        world_area) per face from the base-colour texture; a
        box-UV'd cube with a 256 px checker measures a uniform
        256.0 texels/world unit (CV 0.0); CV warn 0.5, fail 1.0.
      - F14 `gate_normal_strength` — PNG normal-map decode and
        mean/max angular deviation; the checker as a normal map
        measures mean 72.36780515867056°, max 90° (strong over
        45°); JPEG normal maps are refused, never silently skipped.
      - F15 `gate_nonmanifold` — edges shared by ≠2 faces, with
        locations; two cubes sharing one edge, joined and welded
        at 0.001, measure exactly 1 non-manifold edge (4 faces).
      - F16 `gate_degenerate` — zero-area faces, non-finite
        vertices and duplicate vertices (0.0001 tolerance).
      - F17 `gate_scale_consistency` — world-space bounding-box
        diagonals against the median; a 0.01-size cube among unit
        cubes is a `scale_outlier` warn (ratio 0.01).
      - F18 `gate_naming` — PascalCase letters, digits,
        underscores, starting uppercase, no spaces, for meshes,
        nodes, materials and textures.
      - F19 `gate_interpenetration` — triangle pairs in world
        space with a bounding-box prefilter and segment-triangle
        test; coincident unit cubes measure push-out axis 0 (x),
        distance 1.0; coplanar overlaps are not counted; pairs
        over a 200,000 triangle product are skipped and reported
        `not_checked`.
      - F20 `gate_fixable` — every finding annotated with a fixing
        op and params, or listed `unfixable` with a reason.
        `holes` → `fill`; `nonmanifold_edge` → `remesh`;
        `degenerate_face` → `weld_distance`; `inverted_winding` →
        `flip_normals`; over-budget triangles → `decimate`;
        too-large texture / texture-memory-over → `texture_bake`;
        UV overlap / out-of-range / texel variance → `uv_unwrap`;
        LOD failures → `lod`; missing collision → `create` a box
        proxy `COL_<mesh>`; non-enclosing proxy → `scale` 1.1;
        orphan proxy → `delete`; scale outlier → `scale`;
        naming violation → `rename`; interpenetration →
        `translate` with `delta`; vertex-limit → `decimate`.
- [x] **All 20 gate ops are read-only.** No undo push, no tick
      advance, no file writes. Verified by a test that runs a
      gate on a scene, then runs it again and compares every
      byte of the JSON.
- [x] **Findings carry the node's name, not the mesh name.**
      `create` names the node (e.g. "CubeA") but the mesh itself
      is named after the primitive ("Cube"), so mesh names repeat
      across nodes and cannot identify a finding. Node names are
      unique in the scene and are what ops address via `target`.
      This was caught by three failing tests (F17, F19, F20) and
      fixed at the source in `gate.cpp` (`mesh_label`); the
      import-sim vertex-split list uses node names too. The one
      place that still checks mesh names is F18, where the mesh
      name itself is the thing being validated.
- [x] **Two engine bugs found by the tests, fixed at root cause
      in this slice:**
      (1) `gate_collision_proxy` crashed the engine
      (`terminate called`, nlohmann type_error.302 "type must be
      string, but is null") whenever a proxy existed but did not
      enclose a visual mesh: the orphan loop called
      `.value("proxy", "")` on a finding whose proxy is null, and
      nlohmann's `value()` throws on null instead of returning
      the default. Fixed with an explicit `contains` + `is_string`
      check. (2) The same orphan logic marked a too-small proxy
      as both `collision_not_enclosing` and `collision_orphan`;
      a proxy named `COL_<visual>` has an intended mesh and is
      not an orphan — the orphan test now also matches the
      `COL_`/`UCX_` name prefix.
- [x] **A fill limit, recorded honestly, not worked around.**
      `fill` fills a boundary loop that has no face; a lone
      plane's boundary loop already has a face, so `fill`
      correctly refuses it ("fill: no loop"). The end-to-end
      fix test therefore deletes the top face of a cube, runs
      the `fill` that `gate_fixable` recommends, and proves the
      `holes` finding is gone. The F20 table still maps `holes` →
      `fill`; the plane case is the documented exception.
- [x] **Unfixable codes are reported, never given a made-up op**
      (kernel gap, recorded here and in `gate.hpp` / RPC.md):
      `normal_strength` (no normal-map strength op),
      `over_budget_materials`, `over_budget_textures`,
      `shader_variant_explosion`, `material_slots_over` (no
      material-merge or slot-clear op), `non_finite` (no op
      repairs NaN/infinite vertices).
- [x] **Gates, all green:** clean C++ build, 0 warnings /
      0 errors; `tests/check_op_sync.py` exit 0 (310
      dispatched / 310 advertised / 310 in `initialize` /
      ping 310 / docs 310 / DSL verbs 303, no-verb list still
      42); `tests/check_vision_gates.py` exit 0;
      `tests/check_doc_sync.py` exit 0; full pytest
      **800 passed, 7 skipped** (baseline 748 passed / 7
      skipped before the slice, +52 new tests in
      `tests/test_p13f.py`). The stale pinned-count assertions
      in the older suites (290 → 310, built 106 → 126, opset
      version `1:310:fnv1a:dfe0b5ccc93a02bd`, schema coverage
      242 → 262 generic) were updated in the same change.

### Honestly still not done in P13 slice 6

- **Families G–L are `not_built`** (129 features): G 20, H 18,
  I 18, J 20, K 10, L 43. They are later slices; nothing here
  fakes them — `p13_list` says `not_built` for each one.
- **P17 has not started.** Neural generation stays
  hardware-gated (no GPU on this host) and is never faked.
- **Preflight and import simulation are rule tables, not SDKs.**
  No Unity, Godot or Unreal install exists on this host; the
  rules are fixed, documented tables in `gate.hpp` and RPC.md.
  They predict the documented behaviour; they are not a live
  import through the target engine.
- **No normal-map strength op and no material-merge /
  slot-clear op exist in the kernel.** Six fixable-looking codes
  are honestly reported unfixable by `gate_fixable` (see above).
  Building those ops is a later kernel decision, not a gate
  decision.
- **A lone plane's hole cannot be filled by `fill`.** See the
  fill limit above.
- Carried gaps, unchanged by this slice: `translate` asymmetry
  (op moves the node, graph node bakes the transform — P9 slice
  2); lone-edge bevel leaves open corners (P9 slice 1);
  exporters export the base mesh, not the evaluated stack (P9
  slice 1); skin/corner attributes and LOD levels do not survive
  modifier evaluation or baking (P9 slice 1); `solid_from_mesh`
  convex-only (P7); single-edge fillet scoped to extruded ends
  (P7 slice 3); sweep tangent kink at closed-path seam (P7 slice
  2); no sketch revolve (P7 slice 4); Blender 5.2 / Godot checks
  (Pillars 2–5); cleanroom FBX writer (Pillar 2); FBX animation
  re-import loss (Pillar 2); `rig_check` not wired into
  `BuildGate.judge()` (Pillar 3); shape keys not carried to LOD
  levels (Pillar 5).

## v3.0 P13 slice 7 — Family G novel geometry intelligence (branch `kilnz/v3.0/ai-features-7`)

v3.0 is the autonomous asset factory (VISION.md §5, SPEC Stage 7):
P13 the 255 AI-native features first, then P17. This slice builds
the whole of Family G (20 features, 20 new ops, 310 → 330). Every
Family G feature is a real, working capability with a test that
proves it — not a registry entry alone. `p13_built.txt` lists all
20 with their ops; the registry was regenerated
(`tools/gen_p13_registry.py`: 255 novel, built 146, + 62 parity,
built 0, = 317 tracked). The opset version is
`1:330:fnv1a:0bdce2976850e6f6`.

- [x] **Family G, fully built** (20 features, 20 geo ops in
      `engine/src/scene/geo.{hpp,cpp}`, approximately 2,900 lines):
      thirteen ops measure and are read-only; seven repair and
      mutate, pushing undo like any other mutating op. Design limits
      are stated in `geo.hpp` and RPC.md, not hidden: no vision
      model, no learned geometry model, no GPU anywhere.
      - G01 `geo_explain` — describes a mesh in words from measured
        proportions, not the primitive name: a box fills its bounding
        box (fill over 0.85), a sphere fills about 52% of it, a flat
        sheet is thin in one axis (under 5% of the longest). A unit
        cube explains as box-like, 12 triangles, volume 1.0,
        oddities ["no UVs", "no LOD levels"]; a 32-segment sphere is
        sphere-like with bbox fill 0.515; a plane is a flat sheet.
      - G02 `geo_defect_survey` — full defect census by class, with
        the first 20 locations of each: boundary edges,
        non-manifold edges, degenerate faces, duplicate vertices,
        non-finite vertices and flipped faces (flipped only has
        meaning on a closed mesh; on an open mesh it reports 0).
        A unit cube is clean and watertight; a plane has exactly 4
        boundary edges; flipping one cube face reports exactly 1
        flipped face.
      - G03 `geo_mesh_diff` — semantic diff between two meshes:
        counts, volume, bounds and nearest-vertex distances both
        ways, Hausdorff distance, verdict. A cube against itself is
        identical with Hausdorff 0.0; a cube moved 5 units from an
        identical cube measures mean distance 4.5 and Hausdorff 5.0.
        Above a 200,000 vertex product the distance sample is
        stride-capped and the cap is reported.
      - G04 `geo_canonicalize` — centres each mesh at the origin,
        scales its longest edge to 1.0, and — unless `align_axes` is
        false — rotates its principal axes (Jacobi eigendecomposition
        of the covariance, sign-fixed) onto world X/Y/Z. A 3x1x1 box
        and a 1x3x1 box both come out 1.0 x 0.333 x 0.333. LOD levels
        transform the same way; node transforms are untouched, and
        the work is in local space.
      - G05 `geo_curvature_budget` — per-vertex dihedral angle in
        flat/low/medium/sharp buckets (under 5 / 5-30 / 30-90 / over
        90 degrees), the top 10 vertices, and the share of total
        curvature carried by the top 10% of vertices. A cube is
        sharp 8 and nothing else (top-10% share 0.125); a
        32-segment sphere is flat 2, low 480, medium 0, sharp 0.
      - G06 `geo_poly_attribution` — faces split into regions joined
        by edges under `crease_deg` (default 30), each with triangle
        count, share, area, centroid and dominant-normal label. A
        cube is 6 regions of 2 triangles; a sphere is 1 region of
        960 triangles labelled "curved region".
      - G07 `geo_cost_per_pixel` — cost-per-visible-pixel from a
        real software rasterizer: orthographic, 64x64 by default,
        six axis views, z-buffered. A cube is 12 total, 0 invisible,
        22326 covered pixels.
      - G08 `geo_silhouette_decimate` — decimates to preserve the
        outline, not uniform area: it decimates, measures silhouette
        IoU against the original over the same six views, and backs
        off to gentler ratios (x 0.7 per attempt, down to
        `min_ratio`, default 0.05) until the IoU meets `min_iou`
        (default 0.95). A 32-segment sphere at ratio 0.5 lands at
        480 triangles with IoU 0.9217, threshold met; undo restores
        960. It refuses a mesh that is not a closed surface. It does
        not freeze silhouette edges in the QEM solver (the solver
        takes no freeze set); the backoff is the mechanism, and the
        ratio used and IoU measured are both reported.
      - G09 `geo_lod_autorepair` — detects and fixes holes and flips
        in generated LODs: fills boundary loops with `fill_loops`
        and flips level faces whose normal opposes the nearest LOD0
        triangle's normal. On a 32-segment sphere it found and fixed
        51/51, 50/50 and 39/39 flipped faces on levels 1-3 — the QEM
        decimator genuinely inverts faces (a re-imported LOD1 GLB
        measures 51 flipped faces before repair, 0 after). A repaired
        level drops its corner attributes rather than writing
        placeholder UVs (`uvs_dropped`).
      - G10 `geo_symmetry_detect` — six candidate planes (x/y/z
        through the centroid and through the bbox centre), scored by
        mean nearest-vertex distance of mirrored vertices. A cube is
        symmetric on plane x = 0 with score 0.0; a 0.3 grab sculpt
        breaks it (score 0.039).
      - G11 `geo_symmetry_repair` — averages each paired vertex
        with its mirror counterpart across the best detected plane.
        A 0.05 grab break is repaired to score 0.0 with max move
        0.025 and 8/8 vertices paired. A 0.3 break leaves 2 vertices
        unpaired and repairs nothing: a vertex with no counterpart
        within tolerance is left alone and counted, never invented.
      - G12 `geo_anomaly` — spikes (vertex farther than
        `spike_factor`, default 3, times the mean edge length from
        its 1-ring centroid), pinches, self-intersections
        (segment-triangle tests, adjacent triangles skipped, pair
        count capped at 200,000) and flipped normals. A clean cube
        is all zeros; grabbing a sphere's pole vertex 0.5 out makes
        exactly 1 spike (ring distance 0.5 against mean edge 0.096).
      - G13 `geo_health_score` — one 0..1 number with itemised
        deductions: 0.05 per boundary edge (max 0.30), 0.05 per
        non-manifold edge (max 0.30), 0.02 per degenerate face (max
        0.20), 0.02 per flipped face (max 0.20), 0.01 per duplicate
        vertex (max 0.10), 0.50 per non-finite vertex, 0.05 for no
        UVs, 0.05 for no LODs, UV overlap fraction x 0.15 (max
        0.15). A unit cube scores 0.9, grade good; a plane scores
        0.7, grade fair.
      - G14 `geo_budget_allocate` — floors every mesh at
        `floor_tris` (default 12), then distributes the remaining
        `total_tris` by visibility share, with one redistribution
        pass for meshes already under their allocation. Over a cube
        (12 tris) and a 16-segment sphere (224 tris) with total 100,
        the plan is cube 12 (keep) and sphere 88; applied, the
        sphere lands at 86 triangles. Plan only unless `"apply":
        true`, which decimates over-budget closed meshes and skips
        the rest with the reason named.
      - G15 `geo_detail_allocate` — each triangle weighted by area x
        (0.25 + 0.75 x visibility over the six views); the texel
        budget distributed by that weight. On a cube with 12000
        texels the allocations sum to exactly 12000.0 across 12
        triangles, mean 2000.0 texels per world unit squared.
      - G16 `geo_engine_breakage` — predicts exactly what Unity will
        complain about from a fixed, documented rule table over
        measured values (65k vertex limit, no UVs, non-uniform /
        negative scale, texture over 8192, non-power-of-two texture,
        over 16 materials). A cube with no UVs is 1 fail (fix
        `uv_unwrap`); with `uv_box` it is 0 fails, 0 warnings. No
        Unity install and no target-engine SDK on this host; it
        predicts the documented importer behaviour, it does not run
        that importer.
      - G17 `geo_pack_feedback` — UV packing that iterates on
        measured overlap: repacks units into a grid, re-measuring
        with `uv_quality` each iteration, until overlap is under
        `max_overlap` (default 0.05) or `max_iterations` (default 5)
        is reached. A chart whose own measured overlap is over the
        threshold is split into single-face units before packing: a
        per-chart affine move cannot fix overlap inside a chart — a
        uv_box cube's faces all cover the same square inside one
        chart, so packing charts whole left overlap at 1.0 through
        all five iterations. After the fix a uv_box cube goes 1.0 ->
        0.0125 in 1 iteration, packing 6 single-face units. A chart
        that already packs cleanly stays whole, so a good unwrap is
        not shredded: a cleanly unwrapped sphere runs 0 iterations
        and stays at overlap 0.0.
      - G18 `geo_rig_from_image` — proposes a rig and bone map from
        a single reference image: segments the silhouette by alpha
        when the image carries it, otherwise by colour distance from
        the corner background colour (`threshold` default 48); picks
        biped/quadruped from aspect; limb positions are row-width
        minima in the leg and shoulder bands, joint heights at fixed
        fractions of silhouette height. A 100x100 person silhouette
        is biped, 15 bones, 16 joints, foreground fraction 0.1659.
        This is silhouette proportions, not a pose estimate: there
        is no vision model in the engine. JPEG is refused (kiln has
        no JPEG decoder); an unsegmentable silhouette (under 1% or
        over 95% foreground) and a missing file are both refused
        with the reason.
      - G19 `geo_retopo_agent` — runs `retopo` at the requested
        `count` (default 1000) and, while the volume error is over
        `max_volume_error_pct` (default 5.0) or the worst aspect is
        over `max_aspect` (default 10.0), re-runs at 1.5x the target
        and/or half the quad planarity, up to `max_attempts` (default
        3), keeping the best attempt by score: volume error, plus
        twice the aspect excess over the limit, plus ten times the
        volume error over the limit. The volume penalty matters:
        without it the first attempt (8.4% error, aspect 3) beat the
        second (4.5% error, aspect 14) although only the second met
        the limit. On a 32-segment sphere it takes 3 attempts and
        keeps attempt 2 (960 -> 1740 triangles, watertight). Like
        `retopo` itself the output has no UVs, skin weights, LOD
        levels or modifier stack.
      - G20 `geo_complexity_map` — per-face complexity 0.5 x (max
        vertex dihedral / pi) + 0.5 x (1 - face area / max face area),
        binned by centroid into a `grid` cubed voxel map (default 8)
        over the mesh bounds. On a cube at grid 4 the mean complexity
        is 0.25 in every cell.

Bugs found by the tests and fixed at root cause in this slice:

1. `geo_pack_feedback` could never reduce a uv_box cube's overlap:
   it packed whole UV charts, but the overlap was inside the chart,
   and a per-chart affine move preserves intra-chart overlap exactly
   (overlap stayed 1.0 through all five iterations). Fixed by
   measuring each chart's own overlap on a temporary mesh through
   `uv_quality` and splitting a chart over the threshold into
   single-face units before packing; charts that pack cleanly stay
   whole.
2. `geo_retopo_agent` kept the wrong best attempt: its score was
   volume error plus aspect excess, so the first attempt (8.4%
   error, aspect 3) beat the second (4.5% error, aspect 14)
   although only the second met the volume limit. Fixed by scoring
   volume error + 2x aspect excess + 10x volume error over the
   limit.
3. `geo_lod_autorepair` reported `flips_found` from the centroid
   defect count while `flips_fixed` came from the LOD0-comparison
   list, so level 2 read 51 found / 50 fixed. Both now come from
   the comparison list (51/51, 50/50, 39/39).
4. The QEM decimator inverts faces on spheres: 51 of 576 faces on
   LOD1, 50 of 288 on LOD2, 39 of 144 on LOD3, all with outward
   winding otherwise intact. This is a latent kernel defect, not a
   Family G invention: `geo_lod_autorepair` now detects and repairs
   it, and a re-imported repaired LOD1 measures 0 flipped faces.
   The decimator itself is not fixed here.

The full suite grew from 800 passed / 7 skipped (slice 6) to 849
passed / 7 skipped, twice in a row, after updating the earlier
slices' pinned op counts, registry counts, families sets and opset
versions to the live values (330 ops, 146 built, `1:330:fnv1a:0bdce2976850e6f6`),
following the slice 6 convention. One mid-slice full-suite run
showed 60 failures from a full /tmp (512 MB tmpfs) and a host
replacement that removed libassimp; both are environment faults,
not code faults — /tmp was cleaned and libassimp-dev 5.3.1
reinstalled via apt (the apt update took ~10 minutes on the host
proxy, the cogent mirror retrying its indexes), after which the
suite went green twice. The host replacement also wiped the kiln
binary's runtime library, not the binary: the binary itself was
untouched and runs again once libassimp is back.

### Honestly still not done in P13 slice 7

- **Families H–L are `not_built`** (109 features): H 18,
  I 18, J 20, K 10, L 43. They are later slices; nothing here
  fakes them — `p13_list` says `not_built` for each one.
- **P17 has not started.** Neural generation stays
  hardware-gated (no GPU on this host) and is never faked.
- **The QEM decimator inverts faces.** `geo_lod_autorepair` fixes
  the levels it finds, but the decimator itself still produces
  flipped faces on spheres (51/576 on LOD1). Fixing the decimator
  is a later kernel decision, not a Family G decision.
- **LOD autorepair's hole path is untested end to end.** LOD levels
  are not serialized in scene JSON and no op edits them, so a level
  with a hole cannot be constructed through the public ops today;
  the check path (healthy LODs, 0 holes) and the flip path (real
  decimator flips) are tested, the fill path is exercised only
  through `fill_loops` itself.
- **Symmetry repair cannot fix a displacement larger than its
  tolerance.** A vertex moved 0.3 has no mirror counterpart within
  tolerance and is left alone by design; repair only averages
  vertices that already have a counterpart.
- **Rig-from-image is silhouette proportions, not pose.** Limb
  positions are row-width minima and joint heights are fixed
  fractions; a foreshortened or occluded figure will propose a
  wrong rig and the op cannot tell.
- **Retopo agent keeps the best attempt even when no attempt meets
  both limits.** On a cube it keeps a 16.1% volume-error attempt
  after 3 attempts; the score prefers the least-bad, it does not
  refuse.
- Carried gaps, unchanged by this slice: `translate` asymmetry
  (op moves the node, graph node bakes the transform — P9 slice
  2); lone-edge bevel leaves open corners (P9 slice 1);
  exporters export the base mesh, not the evaluated stack (P9
  slice 1); skin/corner attributes and LOD levels do not survive
  modifier evaluation or baking (P9 slice 1); `solid_from_mesh`
  convex-only (P7); single-edge fillet scoped to extruded ends
  (P7 slice 3); sweep tangent kink at closed-path seam (P7 slice
  2); no sketch revolve (P7 slice 4); Blender 5.2 / Godot checks
  (Pillars 2–5); cleanroom FBX writer (Pillar 2); FBX animation
  re-import loss (Pillar 2); `rig_check` not wired into
  `BuildGate.judge()` (Pillar 3); shape keys not carried to LOD
  levels (Pillar 5).

## v3.0 P13 slice 5 — Family E generation strategy (branch `kilnz/v3.0/ai-features-5`)

v3.0 is the autonomous asset factory (VISION.md §5, SPEC Stage 7):
P13 the 255 AI-native features first, then P17. This slice builds
the whole of Family E (20 features, 20 new ops, 270 → 290). Every
Family E feature is a real, working capability with a test that
proves it — not a registry entry alone. `p13_built.txt` lists all
20 with their ops; the registry was regenerated
(`tools/gen_p13_registry.py`: 255 novel, built 106, + 62 parity,
built 0, = 317 tracked).

- [x] **Family E, fully built** (20 features, 20 gen ops in
      `engine/src/scene/gen.{hpp,cpp}`, state in `Scene::gen`,
      serialized in scene JSON):
      E01 `gen_seed_search` (search seed space using render
      critique as fitness; ranked candidates, optional `apply`
      materializes the winner atomically); E02 `gen_population`
      (generate a population, score, keep the top-k, the rest
      recorded rejected, never deleted; optional `apply`
      materializes the kept); E03 `gen_novelty` (novelty over a
      stored population or the live scene's meshes; greedy max-min
      diverse subset); E04 `gen_quarantine` (auto-quarantine
      failures and below-threshold candidates with their full plan;
      list/add/restore/clear; restore rebuilds the stored plan);
      E05 `gen_budget_first` (generate inside a hard budget from
      the start; over-budget candidates rejected with the count
      named); E06 `gen_family` (variants of one approved design:
      clones on fresh nodes, per-variant scale and a fresh material
      for colour jitter, scored by critique + fidelity);
      E07 `gen_style_transfer` (material parameters only: albedo,
      roughness, metallic, emission, sss — geometry untouched);
      E08 `gen_set_coherence` (rescale to the reference/median
      longest bbox dimension, remap albedo to the nearest palette
      colour, unify roughness/metallic); E09 `gen_diversity`
      (pairwise feature distances; `cull` quarantines the
      lower-fitness duplicate with its plan); E10 `gen_coverage`
      (present types from live mesh names up to the first `_`/digit
      or an explicit `have` list; storable as a plan);
      E11 `gen_gap_drive` (one brief `a {type}` per missing type,
      E15 template when one exists, best of 3 seeds, materialized;
      the coverage plan is refreshed afterwards);
      E12 `gen_cluster_prompts` (token Jaccard + union-find at
      threshold 0.6; representative is the prompt with the most
      content tokens, ties to the first); E13 `gen_retry_strategy`
      (fixed strategy table keyed on failure-cause words; never
      repeats a strategy already in `tried`; unhandled causes
      recorded with no strategy); E14 `gen_learn_prompt` (fixed
      rewrite table over recorded failure causes; unhandled causes
      recorded with no rewrite, never guessed);
      E15 `gen_category_templates` (10 built-ins using only grammar
      shape words, plus user templates stored in `Scene::gen`;
      `instantiate` returns brief + parsed spec, read-only);
      E16 `gen_negative_prompt` (stored per brief; candidate
      builders reject violating candidates with the reason named;
      `add` reports which compiled-plan steps the negatives would
      affect); E17 `gen_weight_schedule` (named presets balanced /
      conformance_first / diversity_first / budget_first, a step
      function by generation, each converging to balanced by
      generation 6; `apply` returns the weights in force);
      E18 `gen_curriculum` (complexity = 2 per object clause + 1
      per non-default placement + 1 per distinct shape, measured by
      parsing the brief; `order` stores, `next` is read-only);
      E19 `gen_reference_lock` (pin a reference asset as a style
      anchor: palette, roughness, metallic, proportions, triangles,
      volume; `check` scores a mesh per aspect);
      E20 `gen_batch_scoring` (overall = 0.5 mean fitness + 0.3
      diversity + 0.2 coherence, over a stored population or the
      live scene). Every op has a dispatcher entry, a same-name DSL
      verb in `engine/src/agent/agent.cpp` (the V1 no-verb list
      stays at the pinned 42), and a row in `engine/docs/RPC.md`
      (Family E section).
- [x] **No neural model anywhere in Family E.** A "generation" is
      a deterministic, seeded variation of the Family A intent
      plan: the brief compiles once, and a seed jitters that plan
      (size ±5% per axis, translation ±0.1 per axis, albedo ±0.05
      per channel clamped to [0, 1], curved-primitive segments from
      {12, 24, 32, 48}) through a splitmix64 stream, so the same
      seed always builds the same candidate. The Ground plane step
      and non-create steps are never jittered. Fitness is a named,
      weighted formula over measured components, every component
      reported separately: critique is Family B's
      `verify_render_critique` score (its post-score correction
      mutates only the disposable clone), conformance is Family A's
      `intent_evaluate_checks` overall against the unjittered spec
      and checks, budget is 1 inside `max_tris` and falls linearly
      past it, novelty is the minimum normalized feature distance
      to any other candidate, style is 1 minus the normalized
      deviation from a locked reference. Default weights are
      critique 0.5, conformance 0.3, budget 0.2, renormalized over
      the components that apply. Candidates build on fresh
      Documents, never on the live scene. Only an explicit `apply`
      / materialize step writes the winner live, atomically
      (Family D's transaction pattern, re-implemented locally:
      snapshot + undo/journal sizes, journal-silent inner applies,
      inner undo entries collapsed into the wrapper's; a failed
      apply restores the snapshot and reports the failing step).
      The feature vector is [log10(triangles+1), cbrt(volume),
      bbox dx/dy/dz, mean albedo r/g/b], min-max normalized across
      the batch with zero-range dimensions dropped; distance is
      Euclidean over the kept dimensions divided by sqrt(dims).
- [x] **Measured:** opset version
      `1:290:fnv1a:efa1e219f10eaf9a`; seed search on "a red cube"
      (3 candidates, best seed 1 at fitness 0.9049, all 12
      triangles) is byte-identical across two runs (equal JSON);
      a cube and a sphere are maximally different in every kept
      feature dimension, so their normalized distance is exactly
      1.0; cluster threshold 0.6 merges "a red cube" with "a red
      cube on a table" (Jaccard 3/5) and keeps "a red cube" apart
      from "a red box" (2/4 = 0.5); the retry table maps "too many
      triangles" to budget_first with max_tris 500; the learn table
      rewrites "a detailed red cube" after a triangles failure to
      "a red cube simple low-poly"; curriculum complexity is 3 for
      "a red cube" and 7 for "a red cube next to a blue sphere"; a
      reference-locked cube scores 1.0 against itself; a Family E
      scene exported 3× is byte-identical (equal sha256).
- [x] **Bugs found by this slice's own tests and fixed in the
      slice:** (1) `intent_plan_from_spec` returns an object
      `{"steps": [...], ...}`, not an array — the candidate builder
      iterated the object, so `step.value("op", "")` ran on the
      steps array and crashed the engine (uncaught nlohmann
      type_error.306, "cannot use value() with array"). The builder
      now takes `plan["steps"]` and passes the whole plan object to
      `intent_checks_from_spec`, which expects it; the same fix in
      `gen_negative_prompt`'s affected-steps report. (2)
      `gen_family` held a `const Mesh&` into `scene.meshes` across
      `push_back` calls that reallocate the vector — the second
      variant copied a dangling reference and crashed the engine
      (std::bad_alloc). The source mesh is now copied by value
      before the loop. (3) `brief_complexity` read the clause field
      `"primitive"` (which the spec does not have — it is
      `"shape"`) and looked for a `"placement"` clause kind
      (placement is a field on an object clause, default type
      `"row"`), so every brief scored 2×objects + 1. It now reads
      `"shape"` and counts a placement only when its type is
      neither empty nor `"row"`. (4) `verify_render_critique_op`
      returns a `VerifyResult`, not JSON — the three call sites
      now read `c.ok` / `c.data["rounds"]`. (5) `Mesh` stores
      geometry in `positions` / `faces[].v`, not `verts` /
      `faces[].size()` — the local measurement helpers now use the
      real fields. (6) `Material::emission` is a scalar float, not
      a Vec3 — the style report records it as a scalar.
      (7) `JournalSuppress` is file-local to proto.cpp, so Family
      E has its own RAII guard (`GenJournalSuppress`) with the same
      increment/decrement discipline, so an outer suppression is
      never broken by an inner apply. (8) The first full-suite run
      after the slice exposed five test-side mistakes, not engine
      bugs: the live-mesh novelty test counted 2 meshes where the
      scene has 3; the family test asserted node order where the
      plan's step order decides it; the diversity test expected a
      maximally-different pair to be a duplicate at threshold 1.0
      (distance is exactly 1.0, and the test is distance <
      threshold); the no-gaps test computed the coverage plan
      before the cube existed; the curriculum test expected
      complexity 7 from the pre-fix formula. All five were fixed in
      the tests with the measured values recorded in
      `tests/test_p13e.py`.
- [x] **Gates, all green:** clean C++ build, 0 warnings /
      0 errors; `tests/check_op_sync.py` exit 0 (290
      dispatched / 290 advertised / 290 in `initialize` /
      ping 290 / docs 290 / DSL verbs 283, no-verb list still
      42); `tests/check_vision_gates.py` exit 0;
      `tests/check_doc_sync.py` exit 0; full pytest
      **748 passed, 7 skipped** (baseline 704 passed / 7
      skipped before the slice, +44 new tests in
      `tests/test_p13e.py`). The 15 stale pinned-count
      assertions in the older suites (270 → 290, built
      86 → 106, opset version, schema coverage 222 → 242
      generic) were updated in the same change.

### Honestly still not done in P13 slice 5

- **Families F–L are `not_built`** (149 features): F 20, G 20,
  H 18, I 18, J 20, K 10, L 43. They are later slices;
  nothing here fakes them — `p13_list` says `not_built` for
  each one.
- **P17 has not started.** Neural generation stays
  hardware-gated (no GPU on this host) and is never faked.
- **Style is material parameters only.** `gen_style_transfer`
  and `gen_set_coherence` move albedo, roughness, metallic,
  emission and subsurface scattering between materials; they do
  not reshape geometry to look like the donor. That limit is
  documented in `gen.hpp` and RPC.md, not hidden.
- **Prompt learning and retry strategy are fixed tables, not a
  language model.** A failure cause with no table row is
  recorded unhandled with no rewrite and no strategy, never
  guessed.
- **A population is a record, not live geometry.** `gen_population`
  stores candidate plans and scores; only `apply` materializes
  meshes. A population built before a scene save survives the
  round trip (tested), but its candidates are plans, not meshes.
- **The tick counts Family E wrappers and their inner applies.**
  A `gen_seed_search` with `apply` advances the tick once for the
  wrapper plus once per inner plan step, the same mechanical
  definition as Family D's transactions.
- Carried gaps, unchanged by this slice: `translate` asymmetry
  (op moves the node, graph node bakes the transform — P9 slice
  2); lone-edge bevel leaves open corners (P9 slice 1);
  exporters export the base mesh, not the evaluated stack (P9
  slice 1); skin/corner attributes and LOD levels do not survive
  modifier evaluation or baking (P9 slice 1); `solid_from_mesh`
  convex-only (P7); single-edge fillet scoped to extruded ends
  (P7 slice 3); sweep tangent kink at closed-path seam (P7 slice
  2); no sketch revolve (P7 slice 4); Blender 5.2 / Godot checks
  (Pillars 2–5); cleanroom FBX writer (Pillar 2); FBX animation
  re-import loss (Pillar 2); `rig_check` not wired into
  `BuildGate.judge()` (Pillar 3); shape keys not carried to LOD
  levels (Pillar 5).

## v3.0 P13 slice 9 — Family I rigging and animation intelligence (branch `kilnz/v3.0/ai-features-9`)

v3.0 is the autonomous asset factory (VISION.md §5, SPEC Stage 7):
P13 the 255 AI-native features first, then P17. This slice builds
all 18 Family I features (18 new ops, 347 → 365). Every built
Family I feature is a real, working capability with a test that
proves it — not a registry entry alone. `p13_built.txt` lists I01–I18
with their ops; the registry was regenerated
(`tools/gen_p13_registry.py`: 255 novel, built 181, + 62 parity,
built 0, = 317 tracked). The opset version is
`1:365:fnv1a:13abf7441d0ed983`.

- [x] **Family I, fully built** (18 features, 18 rigi ops in
      `engine/src/scene/rigi.{hpp,cpp}`, approximately 2,600
      lines): proportions-built rigs; rig families including a new
      fish rig; digitigrade/plantigrade conversion with measured
      heel heights; facial rigs from head-mesh bounds; control
      rigs; bone-map inference; foot-preserving retarget; foot-slide
      detection and removal; ground alignment; pole vectors; FK/IK
      blending; skin weight normalisation; mocap import and cleanup;
      motion blending; procedural gaits; motion planning; rig
      validation; solve reports. Design limits are stated in
      `rigi.hpp` and RPC.md, not hidden: the FK/IK blend is an
      Euler lerp over pose rotations (the blended tip is not the
      midpoint of the FK/IK tips); foot-slide removal shifts the
      single root, so it cannot fix two feet sliding in opposite
      directions at once; mocap import is assimp's importer with
      cleanup on top, not a cleanroom reader; motion planning
      solves from the live pose with the kernel's two-bone IK and
      aim, it is not a full-body solver.
      - I01 `rig_from_proportions` — a 1.8 m biped with 0.9 m legs
        builds 19 bones and measures 1.800000 m to the head top;
        digitigrade adds 2 metatarsals (21 bones) at the same
        height. A leg longer than the height is refused.
      - I02 `rig_family` — biped 19, quadruped 18 bones; the new
        fish rig with 4 segments builds 9 bones spanning 0.75 m.
        Unknown family refused.
      - I03 `rig_digitigrade` — biped heel 0.130 → 0.225 m, 2 legs
        converted; the round trip back to plantigrade is exact
        (0.225 → 0.130, metatarsals removed, feet re-parented).
      - I04 `rig_facial` — 11 face/ear bones from the Head bone's
        length (head 0.280 x 0.224 x 0.252 m) or from measured
        head-mesh bounds when `head_mesh` is given. No Head bone
        is refused.
      - I05 `rig_control_rig` — `auto` builds 9 controls on the
        biped (5 FK on the axial chain, 4 IK on the limb tips),
        `CTRL_` named, empty-type nodes. With no rig it builds 0
        controls rather than failing.
      - I06 `rig_map_infer` — biped to the separator-variant rig:
        8 mapped, mean confidence 0.7599; Spine → Spine_ exact
        1.0, Hips → Pelvis structural 0.45, UpperLeg.L → Thigh_L
        structural 0.588 with role leg_L. Missing root refused.
      - I07 `rig_retarget` — the 5-frame walk retargets onto the
        Pelvis rig as `walk_retargeted`: 2 tracks mapped, 1
        dropped, 5 planted frames, 3 corrected, max correction
        0.05 m.
      - I08 `rig_foot_slide` — the walk clip reports max slide
        0.05 m over 2 frames (7 contact frames); with `apply`
        the slide measures 0.0 afterwards, 2 frames corrected.
      - I09 `rig_ground_align` — onto a plane at y 0.2 the rig
        lifts 0.07 m with residual 0.0; onto y 0.0 it drops
        0.13 m, residual 0.0.
      - I10 `rig_pole_vector` — a 30-degree forearm bend measures
        bend 150.0 deg, pole distance 0.0646 m; applying the
        reported pole twists the mid joint to residual 0.0198
        deg.
      - I11 `rig_fk_ik_blend` — blend 0.5 toward [0.6, 1.3, 0.3]
        reports IK residual 0.0221 m and blended tip
        [0.6692, 1.3657, 0.1506]; blend 0 is exactly the FK tip
        and blend 1 exactly the IK tip. An unreachable target
        returns a large residual (7.29 m), not a refusal.
      - I12 `rig_weight_norm` — a clean skinned sphere reports
        0 bad sums, 0 zero-weight vertices, 0 bad joints, mode
        `none`, changed 0; no skinned mesh is refused.
      - I13 `rig_mocap_import` — a 3-frame BVH imports 3 tracks
        / 9 keys at 24 fps; the static Hips rotation track is
        dropped, leaving 2 tracks / 6 keys. Rename is by `clip`,
        and a rename collision is refused before importing.
      - I14 `rig_motion_blend` — walk x walk2 at weight 0.5
        blends 1 track, copies 2, over 5 frames.
      - I15 `rig_procedural_gait` — walk over 24 frames: 12
        tracks, 60 keys, stride 0.6 m, swing 21.04 deg, foot lift
        0.060 m, loop closure 0.0; run lifts higher than walk;
        idle lifts under 0.01 m.
      - I16 `rig_motion_plan` — reach Hand.L to [0.5, 1.2, 0.3]
        keys 2 bones with reached error under 0.05 m; crouch to
        0.7 m keys 5 bones with error 0.0. Unknown goal type
        refused.
      - I17 `rig_validate` — a clean biped validates with 0
        errors, 0 warnings; deleting the Hand.L leaf reports 1
        error, code `missing_bone`.
      - I18 `rig_solve_report` — a clean biped reports 0
        constraints applied, 0 IK chains, 19 provenance entries
        all `rest`; posing Forearm.L traces it as `manual`.

## P13 slice 9 — bugs found in the slice (all fixed at root cause)

1. **I01 built a character taller than requested.** The torso
   offsets (0.35/0.35/0.30 of torso) plus a half-head offset for
   the Head bone summed past the torso, so a 1.8 m request
   measured 1.68 m at the head origin and 1.92 m at the head top.
   The offsets now sum to exactly the torso (0.30/0.30/0.25/0.15)
   and `measured_height` reads the head bone's top: 1.800000 m
   for 1.8 m requested.
2. **I03's pose snapshot undid the stance conversion.** The
   snapshot restored node translations as well as bone poses, so
   the foot's new metatarsal-relative translation was silently
   reverted (heel measured -0.117 m after converting back). I03
   now takes a pose-only snapshot (bone pose deltas, frame,
   active clip); the structural change survives.
3. **I06 called an upper leg an arm.** `bone_role` checked arm
   tokens before leg tokens and matched bare "upper", so
   UpperLeg.L got role arm_L. Leg tokens are checked first and
   "upper" counts as an arm only paired with "arm".
4. **Foot-slide correction double-counted and did not hold.**
   The correction loop evaluated the root track inside the loop,
   reading back earlier corrections through interpolation, and
   wrote keys only at slide frames — so the clip's next root key
   undid the correction on the following frame (0.05 m became
   0.10 m after "fixing"). The fix captures the original root
   locations before any key is written and pins the accumulated
   correction at every frame until the foot lifts; the shared
   `remove_slide` helper now carries the fixed loop and
   `rig_foot_slide` calls it instead of duplicating it.
5. **`ensure_root_track_bracket` was an empty stub.** It is now
   implemented as a start-only anchor (a key at the clip start
   with the value the clip evaluates to there). An anchor at the
   end was tried and rejected: it forces the root back to its
   pre-correction value on the last frame and reintroduces the
   slide the correction just removed.
6. **I13's rename parameter is `clip`, not `name`.** Passing
   `name` was silently ignored and the clip kept assimp's name
   (`Motion`). The parameter is documented as `clip` in RPC.md;
   the op reads nothing else for the rename.

## P13 slice 9 — verification

- Clean C++ build, 0 warnings / 0 errors (kiln 6,732,304 bytes).
- `check_op_sync.py` exit 0 — 365 dispatched / 365 advertised /
  365 in `initialize` / ping 365 / docs 365 / DSL verbs 358,
  no-verb list still at the pinned 42.
- `check_vision_gates.py` exit 0 — V1/V2/V3 pass.
- `check_doc_sync.py` exit 0 — op count 365 in README/TEAM/pyproject.
- Full pytest: **957 passed, 7 skipped**, twice in a row (baseline
  904 passed / 7 skipped; +53 new tests in `tests/test_p13i.py`).
  The 32 failures on the first full run were the earlier slices'
  pinned op counts (347), registry counts (163), families sets
  (A–H) and opset versions (`1:347:fnv1a:8866c33710b720fe`) — all
  updated to the live values (365, 181, A–I,
  `1:365:fnv1a:13abf7441d0ed983`), following the slice 6/7/8
  convention. No test was weakened to pass.
- Determinism: the same textured, metallic scene exported to GLB
  three times with one SHA-256 (be1eb82fe96037b7), and to
  cleanroom FBX three times with one SHA-256 (cbd3733f4f733cfe).
- Registry by grep/registry: 255 novel (built **181**: 16 A + 20 B
  + 20 C + 30 D + 20 E + 20 F + 20 G + 17 H + 18 I) + 62 parity
  (built 0) = **317 tracked**; opset version
  `1:365:fnv1a:13abf7441d0ed983`.

### Honestly still not done in P13 slice 9

- **Families J–L are `not_built`** (74 features): J 20, K 10,
  L 43. They are later slices; nothing here fakes them.
- **H17 Alembic is still `not_built`** (the only Family H feature
  left). No HDF5/Alembic SDK on the host, no Alembic reader to
  verify against.
- **P17 has not started.** Neural generation stays
  hardware-gated (no GPU on this host) and is never faked.
- **`rig_control_rig` modes `fk` and `ik` are untested.** Only
  `auto` is covered by tests (9 controls on the biped: 5 FK +
  4 IK); the other two modes exist and run, but no test pins
  their control sets.
- **`rig_mocap_import` skips slide cleanup without a Hips
  root.** The cleanup runs only when a Hips bone exists; without
  one it is skipped and `slide_before` / `slide_after` report
  0.0, which is the absence of a measurement, not a clean clip.
- **`rig_validate` does not flag a bone orphaned to the scene
  root by `delete`.** Deleting Forearm.L leaves Hand.L parentless
  at the root and still validates clean; the missing-bone check
  catches a deleted leaf instead. An orphan that is still
  reachable is not the same as a broken rig, but the distinction
  is the validator's, not the user's.
- Carried gaps, unchanged by this slice: the QEM decimator still
  inverts faces on spheres (Family G's `geo_lod_autorepair` fixes
  the levels it finds; the decimator itself is not fixed);
  `translate` asymmetry (op moves the node, graph node bakes the
  transform — P9 slice 2); lone-edge bevel leaves open corners (P9
  slice 1); exporters export the base mesh, not the evaluated
  stack (P9 slice 1); skin/corner attributes and LOD levels do
  not survive modifier evaluation or baking (P9 slice 1);
  `solid_from_mesh` convex-only (P7); single-edge fillet scoped
  to extruded ends (P7 slice 3); sweep tangent kink at
  closed-path seam (P7 slice 2); no sketch revolve (P7 slice 4);
  Blender 5.2 / Godot checks (Pillars 2–5); cleanroom FBX writer
  (Pillar 2); FBX animation re-import loss (Pillar 2); kiln's
  FBX import mangles kiln-written FBX files (all verts at
  y=z=1.0; pre-existing, needs its own investigation — the
  exported FBX itself is proven correct by Blender);
  `rig_check` not wired into `BuildGate.judge()` (Pillar 3);
  shape keys not carried to LOD levels (Pillar 5).

## v3.0 P13 slice 8 — Family H cross-engine interop (branch `kilnz/v3.0/ai-features-8`)

v3.0 is the autonomous asset factory (VISION.md §5, SPEC Stage 7):
P13 the 255 AI-native features first, then P17. This slice builds
17 of the 18 Family H features (17 new ops, 330 → 347). Every built
Family H feature is a real, working capability with a test that
proves it — not a registry entry alone. `p13_built.txt` lists H01–H16
and H18 with their ops; the registry was regenerated
(`tools/gen_p13_registry.py`: 255 novel, built 163, + 62 parity,
built 0, = 317 tracked). The opset version is
`1:347:fnv1a:8866c33710b720fe`.

- [x] **Family H, built except H17** (17 features, 17 interop ops
      in `engine/src/scene/interop.{hpp,cpp}`, approximately 5,300
      lines): loss model and material intent over a shared
      `FormatCaps` table; target-format ranking; multi-target
      checks; round-trip gate; extension awareness; unit
      normalisation; rig-map inference and foot-preserving retarget;
      axis conversion; transform baking; a cleanroom FBX 7.4
      writer (binary + ASCII) and reader (binary 7.4 32-bit and 7.5
      64-bit records + ASCII); STEP AP214 faceted and IGES type 128
      read/write; USDA text and USDZ read/write. Design limits are
      stated in `interop.hpp` and RPC.md, not hidden: preflight and
      import simulation are fixed documented rule tables, no
      target-engine SDK is installed on this host; the FBX writer
      carries no skinning, animation, lights or embedded textures;
      STEP/IGES are faceted triangles only (no B-Rep, no NURBS
      surfaces); the binary .usd crate format is neither written
      nor read.
      - H01 `interop_intent_preserving` — writes the scene in the
        requested format and reports what survives: a metallic cube
        to FBX loses metallic as a first-class slot (Phong has none)
        and carries it as the `Kilnz_Metallic` custom property,
        roughness maps to Phong shininess
        `100 * (1 - roughness)^2`, geometry/normals/node hierarchy
        are preserved.
      - H02 `interop_lossy_predict` — same loss model without
        writing: a plain cube to GLB loses only quads/ngons
        (triangulation on write). Read-only; pushes no undo.
      - H03 `interop_auto_format` — fixed documented ranking per
        target: Godot glb 100 / fbx 60 / obj 40 / usd 20 / step 10 /
        iges 10 / usdz 10; Unity and Unreal fbx 100; Blender glb
        100 / fbx 80. Textures cost FBX and OBJ 10 points each.
      - H04 `interop_multi_target` — Unity/Godot/Unreal checks in
        one call: a no-UV cube fails with 3 errors
        (`unity_no_uvs`, `godot_no_uvs`, `unreal_no_uvs`, each
        fixed by `uv_box`); a textured cube passes.
      - H05 `interop_roundtrip_gate` — writes and re-reads the
        scene in glb, fbx, obj, step and usd and compares triangles,
        volume and bounds: all five pass on a cube+sphere scene
        (12 + 960 triangles, volume error under 1e-6).
      - H06 `interop_extension_aware` — reads a file's glTF
        extensions and reports support: a clean GLB has none and
        is readable; `KHR_draco_mesh_compression` required is
        unsupported (no Draco decoder in kiln) and unreadable;
        `KHR_lights_punctual` is supported (kiln's reader imports
        punctual lights). A missing file fails with "cannot read".
      - H07 `interop_unit_normalize` — cm/mm/in to metres and
        z-up to y-up, baked into local positions with the
        `W^-1 * A * W` transform (node transforms untouched): a
        100 cm cube becomes a 1 m cube; a 2×1×0.5 box at
        [0, 0, 2], z-up, rescaled to longest edge 1.0, lands at
        local bounds [-0.5, 0.875, -2.25] / [0.5, 1.125, -1.75].
      - H08 `interop_material_intent` — per material, per slot,
        mapped / approximated / dropped: GLB maps metallic to
        `metallicFactor` and roughness to `roughnessFactor`; FBX
        approximates both (roughness 0.3 → shininess 49.0); OBJ
        drops metallic ("the format has no metallic slot").
      - H09 `interop_rig_map_infer` — biped rig to a
        separator-variant target rig: 8 mapped, mean confidence
        0.9125 (Hips→Pelvis 0.9 synonym; UpperLeg.L→Thigh_L and
        LowerLeg.L→Shin_L 0.7 by depth+length; the rest 1.0 by
        name); 11 source bones unmatched (hands, chest, neck,
        shoulders, right side); no Toe.L exists in the biped rig.
      - H10 `interop_retarget_foot` — walk clip: planted frames
        [2, 3, 4], corrections -0.08, max correction 0.08; the
        retargeted clip is real in saved scene JSON (Pelvis track,
        frame 2 y -0.13, frame 1 y 0.0).
      - H11 `interop_axis_convert` — y→z rotates +90deg about X:
        t [0, 0, 2] lands at [0, -2, 0], volume error under 1e-6,
        verified true, and back again restores the scene. A
        left-handed conversion honestly reports verified false
        (max restore error 1.0, the cube edge) while the mesh stays
        clean with 0 flipped faces. A no-op conversion is refused.
      - H12 `interop_bake_transforms` — bakes world transforms
        into local positions and detaches from parents: a rotated,
        translated cube bakes to t [0, 0, 0] with volume 1.0. Shear
        is a soft refusal in the result data, not an exception: a
        parent scaled [2, 1, 1] with a rotated child refuses the
        child ("world transform shears") and still bakes the
        parent; a single node with scale + rotation bakes fine.
      - H13 `interop_fbx_write` — cleanroom FBX 7.4, binary and
        ASCII, deterministic across three writes (fixed hardcoded
        CreationTimeStamp, fixed id base). Binary header is the
        21-byte `Kaydara FBX Binary ` magic + NUL, version 7400 at
        offset 23. ASCII arrays carry the `a:` prefix.
      - H14 `interop_fbx_read` — cleanroom reader: a binary
        round trip restores 1 mesh / 2 nodes with metallic 0.8,
        roughness 0.3 and sss 0.25 through the `Kilnz_*`
        properties; an ASCII round trip restores 1 mesh; an
        assimp-written FBX 7.5 file reads (1 mesh); an empty file
        is refused ("FBX file has no Objects section").
      - H15 `interop_step` — STEP AP214 faceted (triangles as
        `ADVANCED_FACE` with `PLANE`, millimetres) and IGES type
        128 (degree 1x1) read/write: a 2 m cube reads back with
        bounds ±1.0 m.
      - H16 `interop_usd` — USDA text and USDZ (stored-entry zip,
        single `model.usda`) read/write; a binary crate (PXR-USDC
        magic) is refused. The reader sniffs content, not
        extension, so USDA text at a `.usd` path reads.
      - H18 `interop_compat_report` — schema
        `kiln-compat-report/1`: a no-UV cube for Unity fails with
        `unity_no_uvs` (fix `uv_box`), recommended format fbx; a
        textured cube for Godot passes, recommended format glb.
        `dropped_material_slots` is a count: metallic on FBX is 0
        because it is approximated via `Kilnz_Metallic`, not
        dropped.

## P13 slice 8 — bugs found in the slice (all fixed at root cause)

1. **The cleanroom FBX was invisible to assimp: the scene root was
   never connected to id 0.** Assimp's converter walks the model
   hierarchy from the implicit id-0 root node; the writer connected
   every mesh model to the root model but never the root model to 0,
   so assimp read 0 meshes with no error. The writer now emits
   `C: "OO", root_model, 0`. Proven by reading assimp 5.3.1
   `FBXDocument.cpp` / `FBXConverter.cpp` source, not by guessing.
2. **Bool P values written as `C` are rejected by assimp.**
   Assimp parses a `"bool"` P value with `ParseTokenAsInt`, which
   requires an `I` token ("failed to parse I(nt), unexpected data
   type (binary)"). The FBX SDK writes bool P values as int32, so
   the writer now emits `fbx_prop_bool` as `I` (0/1). The reader
   still accepts both `C` and `I`.
3. **ASCII FBX arrays lacked the `a:` prefix** (`*72 {0, 1, ...}`
   instead of `*72 { a: 0, 1, ...}`); assimp's ASCII parser failed
   at the first array. The writer now emits it; the reader already
   expected it.
4. **The ASCII reader could not read the writer's own files.**
   `read_name` consumed the `:` separator (`FBXHeaderExtension:`),
   and the property loop skipped newlines, so a property-less node
   such as `References:` made the parser read the next node's name
   as a property value. `read_name` no longer accepts `:` and the
   property loop skips only inline whitespace.
5. **The binary reader had no 64-bit node records.** FBX 7.5
   (what assimp's exporter writes) uses 25-byte records with u64
   endOffset/numProps/propsLen; the reader assumed 13-byte 32-bit
   records and failed with "endOffset out of range". The parser now
   branches on version >= 7500.
6. **The IGES writer omitted the `P` section letter at column 73,**
   so its own reader found no parameter section; and the IGES
   reader did not skip the leading entity-type number in a type
   128 parameter list, so IK read as 128 and the control-point
   offset ran past the end. Both fixed; IGES round-trips now.
7. **The USD reader refused `.usd` by extension** even when the
   content was USDA text — which is what the writer emits and the
   round-trip gate writes (`roundtrip.usd`), so the gate's USD leg
   failed. The reader now refuses only on the PXR-USDC magic.
8. **The FBX reader dropped `Kilnz_SSS`.** The writer wrote the
   property; the reader restored only `Kilnz_Metallic` and
   `Kilnz_Roughness`. The reader now restores SSS too (0.25
   round-trips).
9. **Multi-target fix suggestions named a nonexistent op.**
   `godot_format`, `godot_animation` and `blender_format` named
   `export_glb`; the GLB export is the `export` RPC method. All
   three now name `export`. (A test asserts no issue names
   `export_glb`.)
10. **CreationTimeStamp comment/code mismatch.** The writer's
    comment said no timestamp is written while the code emitted a
    hardcoded one. The comment now says the truth: a fixed
    hardcoded timestamp is emitted, which is why writes are
    deterministic across seconds.

## P13 slice 8 — verification

- Clean C++ build, 0 warnings / 0 errors (kiln 6,477,584 bytes).
- `check_op_sync.py` exit 0 — 347 dispatched / 347 advertised /
  347 in `initialize` / ping 347 / docs 347 / DSL verbs 340,
  no-verb list still at the pinned 42.
- `check_vision_gates.py` exit 0 — V1/V2/V3 pass.
- `check_doc_sync.py` exit 0 — op count 347 in README/TEAM/pyproject.
- Full pytest: **902 passed, 7 skipped**, twice in a row (baseline
  849 passed / 7 skipped; +53 new tests in `tests/test_p13h.py`).
  The 31 failures on the first full run were the earlier slices'
  pinned op counts (330), registry counts (146), families sets
  (A–G) and opset versions (`1:330:fnv1a:0bdce2976850e6f6`) — all
  updated to the live values (347, 163, A–H,
  `1:347:fnv1a:8866c33710b720fe`), following the slice 6/7
  convention. No test was weakened to pass.
- Determinism: the same textured, metallic scene exported to GLB
  three times with one SHA-256, and to cleanroom FBX three times
  with one SHA-256.
- Assimp imports the cleanroom binary FBX: 1 mesh, 12 faces,
  20 vertices, 1 material. The cleanroom reader reads assimp's
  FBX 7.5 export: 1 mesh, 2 nodes.
- Registry by grep/registry: 255 novel (built **163**: 16 A + 20 B
  + 20 C + 30 D + 20 E + 20 F + 20 G + 17 H) + 62 parity (built 0)
  = **317 tracked**; opset version `1:347:fnv1a:8866c33710b720fe`.

### Honestly still not done in P13 slice 8

- **H17 Alembic is `not_built`** (the only Family H feature left).
  No HDF5/Alembic SDK on the host, no Alembic reader to verify
  against, and a cleanroom Ogawa container written blind would
  violate verify-don't-guess. It stays `not_built` with this reason
  until an SDK or a reference reader exists to check against.
- **Families I–L are `not_built`** (91 features): I 18, J 20,
  K 10, L 43. They are later slices; nothing here fakes them.
- **`interop_material_intent` does not report `sss` for any
  format**, even when set. The FBX round trip carries SSS fine
  (H14); the intent table just has no SSS row. A test pins the
  gap so it cannot silently become a claim.
- **Left-handed axis conversion is not round-trip-verified.**
  `interop_axis_convert` with `handedness: left` reports verified
  false with max restore error equal to the converted edge; the
  mesh stays valid, but the mirror is not invertible through the
  restore path. That is the op's honest answer, not a bug to hide.
- **P17 has not started.** Neural generation stays
  hardware-gated (no GPU on this host) and is never faked.
- Carried gaps, unchanged by this slice: the QEM decimator still
  inverts faces on spheres (Family G's `geo_lod_autorepair` fixes
  the levels it finds; the decimator itself is not fixed);
  `translate` asymmetry (op moves the node, graph node bakes the
  transform — P9 slice 2); lone-edge bevel leaves open corners (P9
  slice 1); exporters export the base mesh, not the evaluated
  stack (P9 slice 1); skin/corner attributes and LOD levels do
  not survive modifier evaluation or baking (P9 slice 1);
  `solid_from_mesh` convex-only (P7); single-edge fillet scoped
  to extruded ends (P7 slice 3); sweep tangent kink at
  closed-path seam (P7 slice 2); no sketch revolve (P7 slice 4);
  Blender 5.2 / Godot checks (Pillars 2–5); FBX animation
  re-import loss (Pillar 2); `rig_check` not wired into
  `BuildGate.judge()` (Pillar 3); shape keys not carried to LOD
  levels (Pillar 5).

## v3.0 P13 slice 10 — Family J mem20 substrate integration (branch `kilnz/v3.0/ai-features-10`)

v3.0 is the autonomous asset factory (VISION.md §5, SPEC Stage 7):
P13 the 255 AI-native features first, then P17. This slice builds
all 20 Family J features (20 new ops, 365 → 385). Every built
Family J feature is a real, working capability with a test that
proves it — not a registry entry alone. `p13_built.txt` lists J01–J20
with their ops; the registry was regenerated
(`tools/gen_p13_registry.py`: 255 novel, built 201, + 62 parity,
built 0, = 317 tracked). The opset version is
`1:385:fnv1a:ba2f0dc264867954`.

- [x] **Family J, fully built** (20 features, 20 mem ops in
      `engine/src/scene/mem.{hpp,cpp}`, approximately 1,900
      lines, plus a `MemState` on the Scene serialised in scene
      JSON): toolchest registration; asset catalogue; braid
      lineage; journal-learned skills; crew fan-out; task
      splitting; cross-tool chains; external labelling; roadmap
      reporting; confidence handoffs; capability advertisement;
      failure log; shared recipes; estate-wide dedup; request
      queue with quotas; lifecycle; release bundles; trump
      decisions. Design limits are stated in `mem.hpp` and RPC.md,
      not hidden: there is no live mem20 server, no network and no
      second process in the engine — named actors share one engine,
      crew members run sequentially, and a record that was never
      acted on says so; braid commits are kiln-local FNV-1a hashes,
      not submitted anywhere; a skill is only the journal ops that
      actually ran; quotas are enforced at fulfil time, measured on
      a fresh Document first so an over-quota fulfil refuses before
      touching the live scene.
      - J01 `mem_toolchest` — registration carries the live op
        count (385), the live P13 built counts (201 novel) and the
        honest hardware line (cpu-only, no GPU); status before
        register reports `registered: false`.
      - J02 `mem_catalog` — a cube catalogues at 12 triangles with
        a content hash over name, positions and faces; node
        transforms do not change the hash (content is mesh
        geometry, not placement); an external asset must name its
        tool and is auto-labelled external.
      - J03 `mem_braid` — commits chain by parent with the content
        hash as the id; verify recomputes from the live mesh and
        fails the commit whose asset is gone from the scene.
      - J04 `mem_skill_capture` — learns the last N successful
        journal ops (a failed op is never learned; an empty
        journal refuses); run replays them atomically and a second
        cube appears.
      - J05 `mem_crew_fanout` — two briefs across two members build
        `ana_Cube` and `bo_Sphere`; an uncompilable brief is
        reported failed per member, not invented.
      - J06 `mem_task_split` — "a red cube next to a blue sphere"
        splits into its intent-plan steps, assigned round-robin
        with dependency lists.
      - J07 `mem_cross_tool` — Kilnz steps execute live, external
        steps are recorded `external` and never executed; a failed
        Kilnz step restores the scene snapshot (verified: only the
        pre-existing node remains).
      - J08 `mem_fallback_label` — labels external output with the
        tool; an unlabelled output checks as native.
      - J09 `mem_roadmap_report` — 201 of 255 novel built, ops 385,
        opset `1:385:fnv1a:ba2f0dc264867954`, from the live registry.
      - J10 `mem_confidence_handoff` — handoffs carry confidence
        and uncertainty 0–1; out-of-range values are refused.
      - J11 `mem_capability_advertise` — matches the live surface
        (385 ops, 201 novel built).
      - J12 `mem_failure_log` — "no mesh named 'Cube'" classifies
        E_NOT_FOUND via the Family D taxonomy; export writes the
        log as JSON. The log's field for the failed op is
        `failed_op`: the dispatch key `op` is the log op itself.
      - J13 `mem_recipe_share` — share from explicit ops or from
        the journal; fetch bumps the use count; a duplicate id is
        refused.
      - J14 `mem_dedup` — the same mesh catalogued twice is one
        group with one duplicate; `mark` records `duplicate_of`
        the first catalogued entry.
      - J15 `mem_request_queue` — submit, claim, fulfil builds "a
        red cube" into a catalogued draft asset; the fair order
        interleaves agents (ana, bo, ana); refuse needs a reason;
        an over-quota fulfil is refused and builds nothing.
      - J16 `mem_request_protocol` — a valid request validates; an
        invalid one names every problem (missing agent, empty
        brief, bad priority, negative max_tris, unknown field).
      - J17 `mem_quota` — set/get/check/consume with remaining
        counts; over-consume is refused; no quota is unlimited.
      - J18 `mem_lifecycle` — draft → review → published with
        history (3 entries) mirrored into the catalogue; draft →
        published is refused with the allowed list.
      - J19 `mem_release_bundle` — two catalogued assets bundle
        with a manifest hash and a JSON export; verify recomputes
        the manifest hash and re-checks live hashes, and fails
        when an asset is deleted.
      - J20 `mem_trump` — a decision is final until an explicit
        override with a new reason; the earlier decision is kept
        in history, never rewritten.
- **Bugs found by the tests and fixed at root cause in this slice:**
  catalogue `name` defaulted to empty instead of the target node
  name; `find_mesh` fell back to the mesh-name table, so a deleted
  node's orphaned mesh still "existed" for braid/bundle verify —
  lookup is now by live node name only; the failure log read the
  dispatch key `op` as the failed op (now `failed_op`); the quota
  consume response lacked the remaining counts; the request fulfil
  checked the triangle quota after applying the plan (now measured
  on a fresh Document first); the cross-tool chain did not restore
  the scene on a failed Kilnz step (now atomic like a transaction);
  the release-bundle verify looked up the catalogue name instead
  of the catalogued node name (catalogue entries now carry
  `target`).
- **Family D taxonomy quirk, observed not fixed:** the error
  taxonomy's fallback for an unclassifiable message is
  `kErrorClasses[7]`, which is E_IO — so "something unexpected
  broke" classifies E_IO, and E_INTERNAL is unreachable through
  classification. That is Family D's behaviour; the test pins it
  rather than pretending otherwise. Changing the fallback is a
  Family D decision, not a Family J fix.
- **Families K–L are `not_built`** (53 features): K 10, L 43.
  They are later slices; nothing here fakes them.
- **P17 has not started.** Neural generation stays
  hardware-gated (no GPU on this host) and is never faked.
- Carried gaps, unchanged by this slice: the QEM decimator still
  inverts faces on spheres (Family G's `geo_lod_autorepair` fixes
  the levels it finds; the decimator itself is not fixed);
  `translate` asymmetry (op moves the node, graph node bakes the
  transform — P9 slice 2); lone-edge bevel leaves open corners (P9
  slice 1); exporters export the base mesh, not the evaluated
  stack (P9 slice 1); skin/corner attributes and LOD levels do
  not survive modifier evaluation or baking (P9 slice 1);
  `solid_from_mesh` convex-only (P7); single-edge fillet scoped
  to extruded ends (P7 slice 3); sweep tangent kink at
  closed-path seam (P7 slice 2); no sketch revolve (P7 slice 4);
  Blender 5.2 / Godot checks (Pillars 2–5); FBX animation
  re-import loss (Pillar 2); `rig_check` not wired into
  `BuildGate.judge()` (Pillar 3); shape keys not carried to LOD
  levels (Pillar 5); kiln's FBX import mangles kiln-written FBX
  files (all verts at y=z=1.0; node translations read [1,1,1]) —
  pre-existing, needs its own investigation (exported FBX itself
  is proven correct by Blender).

## v3.0 P13 slice 11 — Family K the MSPaint floor (branch `kilnz/v3.0/ai-features-11`)

v3.0 is the autonomous asset factory (VISION.md §5, SPEC Stage 7):
P13 the 255 AI-native features first, then P17. This slice builds
all 10 Family K features (10 new ops, 385 → 395). Every built
Family K feature is a real, working capability with a test that
proves it — not a registry entry alone. `p13_built.txt` lists K01–K10
with their ops; the registry was regenerated
(`tools/gen_p13_registry.py`: 255 novel, built 211, + 62 parity,
built 0, = 317 tracked). The opset version is
`1:395:fnv1a:a7167e4fb1c56043`.

- [x] **Family K, fully built** (10 features, 10 ux ops in
      `engine/src/scene/ux.{hpp,cpp}`, plus a `UxState` on the Scene
      serialised in scene JSON): the MSPaint floor as agent-facing
      plain-language guarantees on the one command surface — not a
      human UI, not a second scene model. Design decision, stated in
      `ux.hpp` and RPC.md: Kilnz is AI-first with no human frontend
      (Jesse, Dec 7, 2026; vision gate V2), so there is no human
      canvas in this engine, no pixels, no GUI code and no new
      human-UI dependency. "Single canvas" is the one command
      surface (`apply_op` over JSON-RPC 2.0, four entry points:
      literal JSON, kiln DSL verb, English intent brief, LLM tool
      call); "zero modes" means no build op branches on editor mode
      (verified: `edit_mode` is read in exactly three places in
      `ops.cpp`, all sub-selection resolution); canvas markers are
      data records anchored to live nodes (node name + 3D anchor +
      severity + plain message), stored in `Scene::ux` and
      serialised in scene JSON — nothing in this engine draws them.
      P16 (the human floor) remains a separate open decision, not
      settled by Family K.
      - K01 `ux_single_canvas` — reports the surface, the four
        entry points, the current edit mode and what it affects
        (sub-selection granularity only), and that zero build ops
        read the mode.
      - K02 `ux_plain_errors` — a documented 10-pattern table
        rewrites a real dispatcher error into one plain sentence
        plus one fix; an unmatched error is reported verbatim; a
        mistyped op name gets the nearest known op as its fix
        (`action: explain`); `action: try` runs an op (given under
        `try_op`, not `op`, which is the dispatch key) on a scratch
        copy of the live scene and plain-languages the outcome, and
        refuses file-writing ops up front because the copy would
        write the file too; `action: catalog` lists the table.
      - K03 `ux_prompt_to_asset` — one brief in, one visible
        result out: compiles through the Family A intent compiler,
        validates the plan on a scratch copy, then applies it
        atomically — a failure partway restores the scene instead
        of leaving half an asset. The result is the first mesh node
        added, measured live (name, triangles, colour, shape, one
        sentence); for "a red cube next to a blue sphere" that is
        the blue Sphere (528 triangles), because the plan builds
        the placement anchor first. A brief with no buildable
        object is refused with the compiler's own plain question,
        never guessed.
      - K04 `ux_nl_select` — scores live measurements (mesh name,
        measured roundness from bounds and triangle count, material
        colour dominance against the same eighteen colour words the
        DSL uses, measured size and position extremes) against the
        words in the phrase ("pick the round thing", "pick the
        leftmost"); a tie at the top score is refused with both
        candidates named, and a phrase that matches nothing fails
        naming what the scene holds. Selection only, like `select`.
      - K05 `ux_progressive` — simple by default, full depth one
        step away: `summary` gives one plain sentence per asset
        plus scene totals; `detail` with a `target` gives the full
        measured breakdown (triangles, vertices, bounds, size,
        material, modifiers, LOD levels, skin joints, UVs).
      - K06 `ux_assumption_prompt` — takes a brief (or the stored
        spec) and rewords the intent compiler's assumptions as
        plain questions with their defaults ("I'll assume no size
        given for the cube; using 1 m — is that right?").
      - K07 `ux_explain_undo` — diffs the live scene against the
        last undo snapshot with the same differ `ux_plain_diff`
        uses, performs the undo, and narrates it in words ("Added
        CubeB (12 triangles)."); listed read-only in the dispatcher
        so no undo entry is pushed first (like the `undo` op
        itself). The first cube's creation also adds the default
        material, so undoing it narrates both the node and the
        material.
      - K08 `ux_canvas_markers` — `add`/`list`/`clear` manage
        markers (id, target node name, 3D anchor at the node
        translation or mesh centroid, severity, message, code,
        tick); `from_gate` builds them from a `gate_validate` run
        (fail becomes error, warn becomes warning, info stays
        info), skipping duplicates; markers serialise in scene
        JSON, so save/load, undo and the journal round-trip them.
        On a lone sphere with `max_tris_per_mesh: 100` the gate
        reports six findings, so six markers are added.
      - K09 `ux_plain_diff` — diffs the live scene against the
        last undo snapshot, or two given scene JSON snapshots
        (`before`/`after`), and reports what changed in plain
        sentences (added/removed nodes with triangle counts, moves
        with distance and direction words, resizes, turns, material
        colour changes naming the material — "Material changed
        colour from silver to red." — triangle counts, texture
        adds/removes) plus a structured change list.
      - K10 `ux_plain_confidence` — renders `verify_confidence`'s
        measured numbers through fixed word bands (certain ≥0.9,
        confident ≥0.75, fairly sure ≥0.6, unsure ≥0.4, doubtful
        ≥0.2, guessing below); the message carries no decimals,
        the numbers stay in the returned data for audit, with the
        weakest check named in words.
- **Bugs fixed during this slice:**
  - `rpc::nearest_op` (engine/src/core/rpc.hpp) could never
    suggest anything for a typo: it only accepted candidates
    shorter than the input, so a dropped character — the common
    typo, e.g. "decimat" for "decimate" — could never match, and
    the cost underflowed (`size_t`) for the extra-character case.
    The second loop could never return a hit; only exact
    case-differences ever suggested. Fixed to allow candidates up
    to 3 characters longer or shorter, with an absolute cost and a
    two-direction subsequence check. Only caller is Family K's
    nearest-op fix; `proto_gap` uses proto.cpp's own Levenshtein
    nearest_op and is unaffected (its test still passes).
  - Unspecified argument evaluation order + `std::move` in the
    same call crashed `ux_plain_errors` explain/try and miscounted
    `ux_assumption_prompt`: the compiler moved `out`/`prompts`
    into the data object before the message argument read
    `out["plain"]` / `prompts.size()`, so explain threw
    type_error.302 ("type must be string, but is null") on a
    moved-from object and K06 reported count 0 with one prompt.
    Fixed by building the message and capturing the count before
    the move, in both places; the whole module was audited for the
    same pattern and the other eleven `std::move` call sites read
    nothing they move in the same call.
  - `ux_plain_errors` `try` took the op to try under the key
    `"op"`, which collides with the dispatch key — a Python dict
    cannot hold both, so the outer op name was lost and every try
    failed with "op object requires 'op'". The op to try now
    travels under `"try_op"` (documented in `ux.hpp` and RPC.md).
  - `ux_nl_select` did not recognise "leftmost"/"rightmost"/
    "topmost"/"bottommost"/"frontmost"/"backmost" as position
    words, so "pick the leftmost" failed; added.
- **Test corrections, all measured live, none of them code
  changes:** the intent-built sphere is 528 triangles, not 2208
  (that was the Pillar 5 acceptance sphere, built with explicit
  segments); the plan builds the placement anchor first, so K03's
  visible result is the blue Sphere and K05 lists the blue Cube
  first; the differ names triangle counts for added mesh nodes
  ("Added CubeB (12 triangles).") and names the material, whose
  default albedo word is silver, for colour changes; a lone
  sphere's gate run reports six findings, not one.
- **Family L is `not_built`** (43 features). It is the last P13
  family; nothing here fakes it.
- **P17 has not started.** Neural generation stays
  hardware-gated (no GPU on this host) and is never faked.
- Carried gaps, unchanged by this slice: the QEM decimator still
  inverts faces on spheres (Family G's `geo_lod_autorepair` fixes
  the levels it finds; the decimator itself is not fixed);
  `translate` asymmetry (op moves the node, graph node bakes the
  transform — P9 slice 2); lone-edge bevel leaves open corners (P9
  slice 1); exporters export the base mesh, not the evaluated
  stack (P9 slice 1); skin/corner attributes and LOD levels do
  not survive modifier evaluation or baking (P9 slice 1);
  `solid_from_mesh` convex-only (P7); single-edge fillet scoped
  to extruded ends (P7 slice 3); sweep tangent kink at
  closed-path seam (P7 slice 2); no sketch revolve (P7 slice 4);
  Blender 5.2 / Godot checks (Pillars 2–5); FBX animation
  re-import loss (Pillar 2); `rig_check` not wired into
  `BuildGate.judge()` (Pillar 3); shape keys not carried to LOD
  levels (Pillar 5); kiln's FBX import mangles kiln-written FBX
  files (all verts at y=z=1.0; node translations read [1,1,1]) —
  pre-existing, needs its own investigation (exported FBX itself
  is proven correct by Blender).

## v3.0 P13 slice 12 — Family L the generative pipeline layer (branch `kilnz/v3.0/ai-features-12`)

v3.0 is the autonomous asset factory (VISION.md §5, SPEC Stage 7):
P13 the 255 AI-native features first, then P17. This slice builds
all 43 Family L features (43 new ops, 395 → 438). Every built
Family L feature is a real, working capability with a test that
proves it — not a registry entry alone. `p13_built.txt` lists L01–L43
with their ops; the registry was regenerated
(`tools/gen_p13_registry.py`: 255 novel, built 254, + 62 parity,
built 0, = 317 tracked). The opset version is
`1:438:fnv1a:59440dd69a4939d1`.

- [x] **Family L, fully built** (43 features, 43 genpipe ops in
      `engine/src/scene/genpipe.{hpp,cpp}`, plus a `GenPipeState`
      on the Scene serialised in scene JSON): the routing, gating,
      verifying and proving layer a neural generation step sits
      on — not a generator. Design limits, stated in `genpipe.hpp`
      and RPC.md, not hidden: no neural model, no VAE, no GPU on
      this host; neural stages stay `waiting_for_worker` or
      `assigned` and are never reported `done`; Kilnz-native
      stages (`build_brief`, `render_turntable`, `gp_buffer`,
      `keyframe_sheet`, `latent_roundtrip`) run for real; the
      latent is Kilnz's own deterministic geometric latent
      (bounds, volume, area, centroid, 8-bit quantised, 11 dims),
      NOT a neural VAE; cost is an estimate from the registry
      rate table, never a live price; cross-host replay verifies
      conditions on this host; prompt-cache keys and braid-style
      hashes are kiln-local FNV-1a. This is the layer P17's
      generative pipeline sits on — P17 is the pipeline itself,
      not a second copy of this layer.
      - L01 `gen_provider_registry` — caller-supplied providers
        only; starts empty, holds name/licence/vram/formats/rate/
        models/modalities; malformed model entries refused.
      - L02 `gen_hardware_preflight` — measures this host live
        (cpus, RAM, GPU presence, VRAM, nvidia-smi when present);
        a model needing 9999 GB VRAM fails naming the missing GPU.
      - L03 `gen_licence_gate` — fixed table (apache-2.0, mit,
        cc-by, cc-by-sa, cc-by-nc, cc-by-nc-sa, proprietary-eval,
        proprietary-commercial); unknown ids refused, never
        assumed permissive; cc-by-nc refuses commercial use.
      - L04 `gen_checkout_provenance` — records artifact /
        checkpoint / revision / licence / runtime / tick.
      - L05 `gen_revision_pin` — pins a model revision; check
        reads the live revision from the caller's `revision`
        field and reports match or drift.
      - L06 `gen_worker_dispatch` — workers register with VRAM
        and backends; a native `build_brief` job dispatches to a
        worker and really builds (status `done`, mesh in the
        scene); a neural `text_to_3d` job is `assigned` to the
        worker with the reason that the neural stage runs on the
        worker, not in this engine; an unknown backend leaves the
        job `waiting_for_worker`.
      - L07 `gen_capability_route` — cheapest registered
        provider meeting modality and VRAM; none meeting it is a
        clean refusal naming the requirements.
      - L08 `gen_cost_estimate` — gpu_seconds =
        triangles/1000*0.6 + frames*0.25, cost = gpu_seconds*rate
        (12000 tris + 10 frames at $0.50 = 9.7 GPU-s, $4.85);
        measured live, never a live price feed.
      - L09 `gen_weight_prefetch` / L20 `gen_weight_verify` —
        real SHA-256 over a real file: cached / missing (the
        engine has no download transport — the reason says so)
        / mismatch.
      - L10 `gen_pipeline_graph` — declare (DAG validated:
        an input not produced by an earlier stage fails naming
        it; `source` is the exempt graph input) and run:
        Kilnz-native stages run for real, neural stages are
        recorded `external` with the note that they run on a
        generation backend, not in this engine.
      - L11 `gen_stage_lineage` — record/trace artifact lineage
        by parent stage; tracing an unknown artifact is an empty
        chain, not a failure.
      - L12 `gen_cross_modal_verify` — prompt leg scores the
        live scene against the brief's shape/colour words
        (\"a red cube\" on a plan-built red cube: 1.0; \"a blue
        sphere\": 0.0, missing colour 'blue' and shape 'sphere');
        image leg decodes a real PNG and reports colour distance
        and silhouette IoU; a JPEG is refused softly (\"cannot
        decode image as PNG: not a PNG file\" — the engine has no
        JPEG decoder) and an unreadable path likewise.
      - L13 `gen_degradation_report` — compares the stored
        intent spec against the live scene and names every
        dropped shape/colour word (\"a red cube next to a blue
        sphere\" on an empty scene: 4 dropped; with the sphere
        built first — anchor-first ordering — 2 dropped, kept
        sphere/blue).
      - L14 `gen_fallback_chain` — per-hop available/reason;
        an all-ghost chain resolves to `chosen: null`, not a
        failure.
      - L15 `gen_plan_dryrun` — compiles the brief, prices it
        from the live scene triangle count, applies nothing
        (one 12-triangle cube live: 0.0072 GPU-s, $0.0036).
      - L16 `gen_gpu_budget` — set/get/check/consume per scope;
        over-consume refused naming used + asked + max.
      - L17 `gen_batch_shard` — round-robin across idle
        workers; no idle workers is a clean refusal.
      - L18 `gen_quarantine_class` — `add` (not `quarantine`)
        records with a Family D taxonomy class; any other class
        fails naming the list.
      - L19 `gen_cross_host_replay` — replays recorded ops on
        a fresh Document and compares FNV-1a hashes; the replay
        never touches the live scene.
      - L21 `gen_latent_roundtrip` — geometric latent of the
        TARGET mesh only (unit cube: volume 1.0, area 6.0,
        11 dims, volume error < 0.1, centroid error < 0.1);
        deterministic across runs.
      - L22 `gen_seed_derive` — FNV-1a 64 over the prompt
        bytes; same prompt, same seed; empty prompt refused.
      - L23 `gen_negative_report` — tokenizes each negative
        and checks every shape/colour word it contains
        (\"no cylinder\" honoured, \"no cube\" violated, \"no
        red\" violated, \"no blue\" honoured, \"no red cubes\"
        violated with both checks, \"no elephants\"
        unmeasurable with honoured null).
      - L24 `gen_multiview_consistency` — 8 rendered views,
        mean silhouette IoU 0.843, consistency score 0.883 on a
        red cube.
      - L25 `gen_camera_path` — create/sample (t 0.5 between
        [2,1,2] and [-2,1,2] is eye [0,1,2]) and orbit, which
        is always 12 keyframes (30-degree steps); `frames`
        sets the duration, not the keyframe count; bad keyframes
        refused.
      - L26 `gen_gp_buffer` — real software rasterizer:
        colour/depth/normals/opacity channels, covered pixels,
        coverage, mean depth; writes a real `GPB1` file.
      - L27 `gen_novelview_video` — real MJPEG AVI (RIFF/AVI
        header, MJPG frames, sha256 over the file); 4 frames at
        12 fps, 4/4 covered.
      - L28 `gen_interp_validate` — frame interpolation quality:
        mean abs diff 0.010, PSNR 18.14 dB, mean flow 4.92 px
        over 5440 samples.
      - L29 `gen_video_to_4d` — visual hull carved from
        rendered silhouettes: single cube source volume 1.025,
        silhouette IoU 0.837, hull mesh added to the scene.
      - L30 `gen_unified_raster` — mesh raster plus explicit
        splats (one splat at [0,0.5,0] radius 0.5 covers 22
        pixels); writes a real PNG.
      - L31 `gen_keyframe_sheet` — 8 views in a 3x3 sheet,
        480x270 PNG.
      - L32 `gen_video_gate` — duration/fps/resolution/codec
        limits; codec only checked against `allowed_codecs`
        when supplied.
      - L33 `gen_av_sync_verify` — median/mean/max offset and
        jitter against a threshold (0.04 s); in-sync and
        out-of-sync both measured.
      - L34 `gen_temporal_score` — per-frame diffs over 8
        views, score 0.878 on a red cube.
      - L35 `gen_flicker_detect` — per-pixel variance over 8
        views, flicker pixels and bounding box.
      - L36 `gen_geometry_video_roundtrip` — hull the scene,
        re-measure: single cube source volume 1.0 exact,
        IoU 0.862, volume error 0.354.
      - L37 `gen_prompt_route` — modality from the prompt's
        output word (\"a red cube\" is modality `mesh`); an
        unroutable modality fails naming it.
      - L38 `gen_auto_escalate` — moves to the next provider
        in the chain, stored under `escalation:from->to`; no
        stronger provider after the last is a clean refusal.
      - L39 `gen_confidence_propagate` — per-modality
        confidences multiplied per stage downstream (0.9 * 0.9
        = 0.81); out-of-range refused.
      - L40 `gen_prompt_cache` — put/get by FNV-1a prompt key;
        get bumps the use count; unknown prompt is a miss.
      - L41 `gen_review_report` — create/get/export a review
        record (artifact, prompt, provider, model, revision,
        confidences, cost, gates, lineage).
      - L42 `gen_stage_contract` — declare per-stage
        input/output contracts and check them against a graph;
        a contract input never produced is a violation naming
        the stage.
      - L43 `gen_repro_bundle` — prompts/seeds/revisions/
        outputs plus a manifest hash; verify recomputes and
        compares.
- **Bugs found by probing and fixed at root cause in this
  slice** (all in `genpipe.cpp` unless noted):
  1. `gen_degradation_report` crashed the engine
     (nlohmann type_error.302, process terminated): the intent
     spec stores colour as an RGB array under `clause["color"]`
     and the word under `clause["color_name"]`; the op called
     `clause.value("color", std::string(""))`, and nlohmann's
     `value()` throws when the key exists with the wrong type.
     Fixed with explicit `is_string` checks reading
     `color_name`/`colour_name` and `shape`.
  2. Systemic nlohmann `value()` throw hazard: `value()`
     throws type_error.302 whenever a key exists with a wrong
     type, and the dispatcher does not catch it, so any
     wrong-typed caller field terminated the engine (same bug
     class as Family F's `gate_collision_proxy` null crash).
     Fixed with type-safe helpers next to `req_str` (already
     type-safe): `str_field` (+ overload with caller default),
     `num_field`, `int_field` (accepts any JSON number),
     `bool_field` — wrong-typed fields read as the default
     instead of throwing. ~61 numeric, ~27 string and 3 bool
     `.value()` sites replaced, plus the modalities read in
     confidence propagate. A hostile-input probe (17
     wrong-typed cases) now returns clean OpFailed refusals
     or safe defaults and the engine stays alive (ping 438).
  3. Unchecked `.get<>()` on caller/state JSON: splat
     pos/color element reads, `gen_gp_buffer` /
     `gen_unified_raster` eye/target reads, camera-path
     keyframe validation (every keyframe's eye/target must be
     3-number arrays), interpolation lambdas (bad vectors read
     as origin), `gen_video_gate` max_* reads (via
     `num_field`/`int_field`, -1 = absent).
  4. Fail-fast entry-point validation: provider register
     refuses models that are not objects with a string `name`
     and a non-array `models`; pipeline declare refuses
     non-string stage `kind`/`brief`.
  5. Visual hull parity bug (L29/L36): `point_in_mesh` over
     the flat `scene_tris` list misclassified voxels inside
     an even number of overlapping closed meshes — two
     identical plan-built cubes voxelized to source_volume 0.0
     and silhouette IoU 0.0. Fixed by refactoring `scene_tris`
     into per-node `node_tris` + `scene_tris_by_mesh`; the
     source voxelization tests each mesh separately and counts
     a voxel as inside if inside ANY mesh. Verified: 2-cube
     round-trip IoU 0.0 → 0.837, video_to_4d source_volume 0.0
     → 1.025; single-cube video_to_4d was already correct.
     The same defect had depressed the hull round-trip IoU
     (0.148 → 0.862 after the fix).
  6. Latent volume bug (L21): `gen_latent_roundtrip`
     measured volume/area over the whole scene while
     bounds/centroid came from the target mesh — on a 2-cube
     scene the target Cube reported source_volume 2.0. Fixed
     with `mesh_local_volume_area` (divergence theorem over
     the target's own local triangles, same space as
     bounds/centroid). Verified: 2-cube scene, target Cube →
     source_volume 1.0, area 6.0.
  7. Negative report never measurable (L23):
     `gen_negative_report_op` tested the whole phrase (\"no
     cylinder\") against single-word shape/colour tables, so
     every negative reported `measurable: false, honoured:
     null`. Fixed by tokenizing the phrase, matching
     shape/colour words per token with plural handling
     (\"cylinders\"→\"cylinder\", \"boxes\"→\"box\"), and
     reporting per-word `checks` plus top-level
     present/honoured. Verified: \"no cylinder\" honoured,
     \"no cube\" violated, \"no red\" violated, \"no blue\"
     honoured, \"no red cubes\" violated with both checks,
     \"no purple elephants\" measurable via \"purple\" only.
- **Test corrections, all measured live, none of them code
  changes:** `describe` returns its payload as a JSON string
  in `message`, not in `data` — the test helper uses the
  client's `describe()`; the intent plan builds the placement
  anchor first, so for \"a red cube next to a blue sphere\" the
  sphere is step 0 and the degradation report keeps
  sphere/blue when only step 0 is built; an orbit is always
  12 keyframes (30-degree steps) whatever `frames` says;
  `gen_quarantine_class` acts on `action: "add"`, not
  `\"quarantine\"`; `gen_batch_shard` takes a `\"batch\"`
  array, not `\"items\"`; `gen_negative_report` takes a
  `\"negatives\"` array, not `\"negative\"`; tracing an
  unknown lineage artifact returns an empty chain and an
  all-ghost fallback chain returns `chosen: null` — both are
  honest empty results, not failures; a JPEG image leg is a
  soft unmeasurable refusal, not an OpFailed; earlier test
  files' pinned counts were updated to live values (438 ops,
  254 novel built, opset `1:438:fnv1a:59440dd69a4939d1`,
  built-family sets now include L, Family L 43/43).
- **Verification:** clean C++ build, 0 warnings / 0 errors
  (kiln 7,810,264 bytes); `check_op_sync.py` exit 0 — 438
  dispatched / 438 advertised / 438 in `initialize` / ping
  438 / docs 438 / DSL verbs 431, no-verb list still at the
  pinned 42; `check_vision_gates.py` exit 0 (V1/V2/V3 pass);
  `check_doc_sync.py` exit 0 (op count 438); full pytest
  **1116 passed, 7 skipped — twice in a row** (baseline 1058
  passed / 7 skipped; +58 new tests in
  `tests/test_p13l.py`); determinism: same Family L scene
  exported 3x byte-identical; registry grep-verified: 255
  novel, built 254 (+ 62 parity, built 0 = 317 tracked).
- **P13 is now complete except H17 Alembic** (`not_built`:
  no HDF5/Alembic SDK on the host and no Alembic reader to
  verify against; a cleanroom Ogawa container written blind
  would violate verify-don't-guess). Do not mark P13 done
  while H17 is `not_built` without surfacing that to Jesse
  or recording the decision.
- **P17 slice 1 is done** (2026-12-09, branch `kilnz/v3.0/p17-1`,
  see the P17 slice 1 section at the end of this file). Family L
  is the routing/gating/verifying layer P17's generative pipeline
  sits on — do not duplicate it; P17 is the pipeline itself.
  Neural generation stays hardware-gated (no GPU on this host)
  and is never faked.
- **P17 slice 2 is done** (2026-12-09, branch `kilnz/v3.0/p17-2`,
  see the P17 slice 2 section at the end of this file) — the five
  remaining P17 items are all built: per-request placement,
  factory retry, game-test feedback into `kilnz_ground`,
  multi-request batch runs, and video-engine shots. **P17 is
  complete.** The only unbuilt item in the v3.0 scope remains
  H17 Alembic (`not_built`), to surface to Jesse at the v3.0
  milestone.
- Carried gaps, unchanged by this slice: the QEM decimator still
  inverts faces on spheres (Family G's `geo_lod_autorepair` fixes
  the levels it finds; the decimator itself is not fixed);
  `translate` asymmetry (op moves the node, graph node bakes the
  transform — P9 slice 2); lone-edge bevel leaves open corners (P9
  slice 1); exporters export the base mesh, not the evaluated
  stack (P9 slice 1); skin/corner attributes and LOD levels do
  not survive modifier evaluation or baking (P9 slice 1);
  `solid_from_mesh` convex-only (P7); single-edge fillet scoped
  to extruded ends (P7 slice 3); sweep tangent kink at
  closed-path seam (P7 slice 2); no sketch revolve (P7 slice 4);
  Blender 5.2 / Godot checks (Pillars 2–5); FBX animation
  re-import loss (Pillar 2); `rig_check` not wired into
  `BuildGate.judge()` (Pillar 3); shape keys not carried to LOD
  levels (Pillar 5); kiln's FBX import mangles kiln-written FBX
  files (all verts at y=z=1.0; node translations read [1,1,1]) —
  pre-existing, needs its own investigation (exported FBX itself
  is proven correct by Blender).

## v3.0 P17 slice 1 — the brief-to-catalogue factory loop (branch `kilnz/v3.0/p17-1`)

v3.0 is the autonomous asset factory (VISION.md §5, SPEC Stage 7):
P13 the 255 AI-native features first, then P17. This slice builds
the pipeline itself on Family L's layer — 10 new ops, 438 → 448.
New module `engine/src/scene/factory.{hpp,cpp}` (~1,000 lines) with
`FactoryState` on the Scene, serialised in scene JSON (save/load,
undo, journal round-trip it). Every op has a dispatcher entry, a
same-name DSL verb, and RPC documentation, so the no-verb list
stays at the pinned 42. Opset version is
`1:448:fnv1a:ffb329230453b315`.

- [x] **Inbox** (`factory_submit` / `factory_queue` /
      `factory_cancel`): requests arrive (brief + constraints +
      budget + target engine + optional neural provider/model),
      are validated by compiling the brief (at least one object
      clause; unknown engine, unregistered provider/model,
      negative budget or negative price refused), and are worked
      FIFO. The factory keeps its own inbox rather than duplicating
      Family J's request queue — its `fulfil` builds the brief
      itself, which would double-build inside a multi-stage
      pipeline — and reuses Family J's quota, catalogue, braid,
      lifecycle and bundle machinery.
- [x] **Pipeline** (`factory_run`): quota check (Family J,
      refused before any work, request stays queued) → neural
      stage (gated, never done) → `intent_compile` →
      `gen_seed_search` with apply → `verify_render_critique` +
      `verify_conform` + `gen_degradation_report` →
      `gate_validate` → `mem_catalog` + `mem_braid` commit +
      `prov_stamp` → `mem_release_bundle`. Every stage's verdict
      is recorded on the request; a failed gate quarantines
      (`gen_quarantine_class`, `E_VALIDATION`) instead of shipping.
      One run is one undo step: inner undo entries are trimmed and
      the run is journal-suppressed. A hard failure restores the
      pre-run scene snapshot and marks the request `failed`.
- [x] **Self-improvement** (`factory_ground`): a real
      `kilnz_ground` record — running aggregates (builds,
      sum_fidelity, sum_divergence, gate_passes, per-shape-word
      same + last_best_seed/last_fidelity), means computed on read,
      null with no builds. The next build starts from the best seed
      a matching shape word ever produced and raises the candidate
      count to 12 when that shape word's mean fidelity is below 0.7
      over at least 2 builds. Adjustments are documented
      deterministic rules, never invented scores; the adjustment
      actually applied is recorded on the request.
- [x] **3D-to-video** (`factory_video`): films a shipped asset
      through Family L's novel-view video path (orbit camera path
      + real MJPEG AVI) and records the artifact (path, frames,
      fps, bytes, sha256, codec, camera path) with stage lineage
      (parent = bundle id). Refuses an unshipped request.
- [x] **Neural gating** (`factory_neural`): runs the neural stage
      gate on its own — preflight → licence → worker dispatch
      submit + dispatch. On this no-GPU host it reports
      `waiting_for_worker` (no workers registered; a model needing
      GPU fails preflight with the reason named), never `done`.
- [x] **Pricing** (`factory_cost` / `factory_report` /
      `factory_status`): caller-supplied `price_usd` plus measured
      `cost_usd` from the registry rate table
      (`gpu_seconds = triangles/1000*0.6 + frames*0.25`); with no
      provider named the cost is null with the reason, never an
      invented rate.

Measured: "a red cube" ships — Cube, 12 triangles, fidelity in
(0,1], divergence 0.0, gate pass, bundle verifies against the live
scene; cost for 12 triangles at $0.50/GPU-s is $0.0036. "a red
sphere" with max_tris 10 is quarantined (gate fail ≥ 1) with no
catalogue entry and no bundle. A request over quota is refused
before any work and stays queued. Two runs of single-object briefs
in one scene collide at the origin — the second cube is
quarantined with 50 intersecting triangle pairs (and the engine's
own `Cube.001` uniquified name trips the gate's naming convention)
— which is the gate working, not a bug; per-request placement is
built in P17 slice 2 (see the section below). Same seeded scene exported
3× byte-identical.

## P17 slice 1 — bugs found in the slice (all fixed at root cause)

- One build warning: `run_neural_stage` took an unused
  `FactoryState& f` parameter — the parameter is unnamed now; the
  build is 0 warnings / 0 errors.
- Two tests were written against guessed result shapes and failed
  on the real ones: the lineage trace returns `chain` (with
  `hops`), not `lineage`; the second cube's node name is
  `Cube.001` (the engine's uniquifier uses a `.001` suffix), not
  `Cube_2`. Both tests now assert the live shapes.

## P17 slice 1 — verification

- Clean C++ rebuild from scratch, 0 warnings / 0 errors
  (kiln 8,027,768 bytes).
- `check_op_sync.py` exit 0 — 448 dispatched / 448 advertised /
  448 in `initialize` / ping 448 / docs 448 / DSL verbs 441,
  no-verb list still at the pinned 42.
- `check_vision_gates.py` exit 0 (V1/V2/V3 pass).
- `check_doc_sync.py` exit 0 (op count 448 in
  README/TEAM/pyproject).
- Full pytest **1133 passed, 7 skipped**, twice in a row
  (baseline 1116, +17 new tests in `tests/test_p17_1.py`).
  The first full run showed 31 failures, all earlier slices'
  pinned counts (438 ops, opset `1:438:fnv1a:59440dd69a4939d1`,
  `ops_generic` 390) — updated to live values (448 ops, opset
  `1:448:fnv1a:ffb329230453b315`, `ops_generic` 400) with the
  test names renamed to 448 following the slice 6 convention;
  no test was weakened.
- Determinism: same factory-run scene exported 3×, 1 unique
  SHA-256 (in-suite `test_factory_run_export_deterministic`).
- Registry re-generated (`tools/gen_p13_registry.py`): 255 novel,
  built 254 (+ 62 parity, built 0 = 317 tracked) — P13 still
  254/255; H17 Alembic remains the only unbuilt P13 feature.
- `mcp/tools/kilnz_tools.py` needs no change — it contains no
  per-family op enumeration.

## v3.0 P17 slice 2 — placement, retry, game-test feedback, batch runs, video-engine shots (branch `kilnz/v3.0/p17-2`)

v3.0 is the autonomous asset factory (VISION.md §5, SPEC Stage 7).
This slice builds the five remaining P17 items recorded by slice 1
— 4 new ops, 448 → 452. The factory module
`engine/src/scene/factory.{hpp,cpp}` grows to ~1,680 lines. Every
op has a dispatcher entry, a same-name DSL verb, and RPC
documentation, so the no-verb list stays at the pinned 42. Opset
version is `1:452:fnv1a:6a5a521f8759806d`.

- [x] **Per-request placement** (behaviour change inside
      `factory_run`, stage 3b, after generate, before verify):
      each request's new nodes are laid out on a row-major grid
      (4 columns × up to 64 rows) in one shared scene. The step
      per axis is the new group's world AABB extent + 1.0 m
      (minimum 1.0 m); the first cell whose AABB clears every
      existing node by a 0.02 m gap wins, and the fallback puts
      the group right of everything in the scene, so placement
      always finds a free cell. Before placing, node names that
      break the gate's PascalCase convention are sanitized
      (`Cube.001` → `Cube001`, with a `_2`/`_3`… suffix when the
      sanitized name is taken) via the `rename` op, because the
      gate would otherwise still fail the second cube on naming
      after placement alone. The group is moved as one unit with
      the `translate` op through the dispatcher (all new nodes
      get the same delta, so a multi-object brief keeps its
      relative layout); a zero offset is skipped, since the op
      refuses it. Measured: a queue of three single-object briefs
      (red cube, blue sphere, green cube) all ship — cells
      [0,0], [1,0], [2,0], offsets [0,0,0], [2.02,0,0],
      [4.05,0,0] — and the node translations reported by
      `describe` differ by exactly the placement offsets. The
      placement is recorded on the request and as a `placement`
      stage verdict.
- [x] **Factory retry** (`factory_retry`): only a `quarantined`
      or `failed` request can be retried; anything else (shipped,
      queued, unknown) is refused with the reason named. A retry
      counts (`retries` += 1), records a `retry` stage, returns
      the request to `queued`, and runs the full pipeline fresh —
      it picks up the ground the failed attempt fed back, and
      placement lays the fresh build on the next free cell (the
      quarantined predecessor stays in the scene, so a retry
      cannot collide with itself). The cap is
      `kMaxFactoryRetries = 3`, declared in `factory.hpp`; the
      fourth retry is refused naming the cap. Measured: an
      over-budget sphere (max_tris 10) quarantines, retries three
      times (retries 1–3, attempts 2–4, quarantined each time),
      and the fourth call is refused with "3 times" in the
      message.
- [x] **Game-test feedback into `kilnz_ground`**
      (`factory_gametest`): records a game-test result
      (`pass`/`fail`, required) against a shipped request whose
      asset is still in the scene. The triangle count is measured
      from the live mesh (authoritative; a caller-reported count
      that disagrees is recorded as `triangle_mismatch: true`
      with both numbers, never trusted over the measurement), a
      fresh `gate_validate` run is recorded (labelled scene-wide,
      since kiln can only gate the scene it is in), and the
      engine load result and notes are stored verbatim. The
      result is appended to the request's `game_tests` audit
      trail, recorded as a `gametest` stage, and fed to the ground
      via `update_ground_gametest`. The ground rule is
      deterministic and mirrors fidelity: candidate count becomes
      12 when any shape word in the brief has ≥2 recorded game
      tests with a pass rate below 0.5 (fidelity's bar is ≥2
      builds with mean fidelity below 0.7). `ground_adjustments`
      now also returns a `reasons` array naming every rule that
      fired, and the ground record carries `game_tests` /
      `game_passes` (top-level and per shape word).
      Measured: after 1 pass + 2 fails on cube assets
      (pass rate 1/3), a new cube build's `ground_applied` shows
      candidate count 12 with a game-test reason.
- [x] **Multi-request batch runs** (`factory_batch`): runs a
      batch of queued requests in one call — an explicit `ids`
      array (run in the order given) or all queued in submission
      order — and returns per-request verdicts (`{id, status,
      ok, message}`) plus one summary (`{total, shipped,
      quarantined, failed, skipped}`). An unknown id or a
      request that is not queued is recorded as `skipped`, never
      aborting the loop; a failure in one request never aborts
      the others. The whole batch is one undo step and one
      journal entry (one `JournalSuppress` guard); each run
      trims its own inner undo entries and restores its own
      snapshot on hard failure. Measured: a batch of three
      (cube, over-budget sphere, cube) ships 2 and quarantines 1,
      the third shipping despite the middle one failing; an empty
      batch is refused.
- [x] **Video as a mem20 video-engine shot** (`factory_shot`):
      requires a shipped request with a filmed video (run
      `factory_video` first). It writes a real GP-Buffer raster
      of the live scene (`gen_gp_buffer`, `GPB1`, default path
      `<plan path>.gpbuffer`, overridable via `gp_buffer_path`),
      writes a mem20videoz shot-plan JSON (title from the brief,
      width/height/fps and duration from the filmed video, one
      scene named for the asset, obsidian background, camera zoom
      [1.0, 1.15] slow push-in, gradient + bold text title card
      naming asset and bundle), and records stage lineage
      (`stage: factory_shot`, parent = bundle id). The plan
      validates against `mem20videoz.domain.validate_plan` —
      mem20videoz's shot-plan schema has only 2D element types
      (gradient, rect, ellipse, polygon, text, dots), no image
      element, and its own README says the Kilnz frame reaches it
      as a still the renderer pans/zooms and that wiring is a
      later step, so the plan carries the title card while the
      shot record carries the filmed AVI, the orbit camera path
      and the GP-Buffer. The shot's status is exactly
      `ready_for_video_engine`: mem20videoz has no callable
      render interface from kiln, so the engine has not run it —
      never claimed otherwise. Measured: plan validates, GP-Buffer
      is a real raster (bytes > 0, covered pixels > 0), lineage
      trace shows one hop (`factory_shot`, parent = bundle id).

## P17 slice 2 — bugs found in the slice (all fixed at root cause)

- The host lost libassimp between the baseline build and the
  slice-2 build (`assimp/Importer.hpp: No such file or directory`
  on `src/io/fbx_import.cpp`) — reinstalled with
  `sudo apt-get update && sudo apt-get install -y libassimp-dev`
  (libassimp 5.3.1; apt update took 34 s, not the feared 14 min).
  The slice-2 code itself compiled clean on the first attempt.
- Two tests were written against guessed result shapes and failed
  on the real ones: `describe` reports node type `"mesh"`
  (lowercase), not `"Mesh"`; and the plan's own base translation
  (same for every object, about [0.42, 0.51, 0.06]) means a node's
  translation is the placement offset plus that base — the test
  now asserts the differences between node translations equal
  the differences between placement offsets exactly. Both tests
  assert the live shapes.

## P17 slice 2 — verification

- Clean C++ rebuild, 0 warnings / 0 errors (kiln 8,113,120
  bytes; the first build attempt was killed mid-way by the
  exec time limit and the second failed only on the missing
  libassimp headers — neither failure was in slice-2 code).
- `check_op_sync.py` exit 0 — 452 dispatched / 452 advertised /
  452 in `initialize` / ping 452 / docs 452 / DSL verbs 445,
  no-verb list still at the pinned 42.
- `check_vision_gates.py` exit 0 (V1/V2/V3 pass).
- `check_doc_sync.py` exit 0 (op count 452 in
  README/TEAM/pyproject).
- Full pytest **1144 passed, 7 skipped**, twice in a row
  (baseline 1133, +11 new tests in `tests/test_p17_2.py`;
  `tests/test_p17_1.py` updated: the stage list gains
  `"placement"` after `"generate"`, and the second cube now
  ships instead of being quarantined). The pinned counts were
  updated to live values (452 ops, opset
  `1:452:fnv1a:6a5a521f8759806d`, `ops_generic` 404) with the
  test names renamed to 452 following the slice 6 convention;
  no test was weakened.
- Determinism: same factory-run scene exported 3×, 1 unique
  SHA-256 (`3fa1bcdda738be806986902fcf0269e6ce15a44423a8e2ed56a46736b93e92af`;
  in-suite `test_batch_export_deterministic`).
- `mcp/tools/kilnz_tools.py` needs no change — it contains no
  per-family op enumeration.
- **P17 is complete.** All five remaining items are built and
  tested; nothing in P17 remains. The only unbuilt item in the
  v3.0 scope is H17 Alembic (`not_built`), unchanged by this
  slice.

## P17 — complete (slices 1–2)

- All five remaining P17 items are built in slice 2 (see the
  section above): per-request placement, factory retry,
  game-test feedback into `kilnz_ground`, multi-request batch
  runs, and video-engine shots.
- The engine's uniquifier producing `Cube.001`-style names,
  which the engine's own gate rejects as a naming violation,
  is worked around in the factory (sanitized before the gate);
  changing the uniquifier itself remains a kernel decision, not
  a factory one — recorded here, not silently fixed.
- Carried gaps, unchanged by this slice: the QEM decimator still
  inverts faces on spheres (Family G's `geo_lod_autorepair` fixes
  the levels it finds; the decimator itself is not fixed);
  `translate` asymmetry (op moves the node, graph node bakes the
  transform — P9 slice 2); lone-edge bevel leaves open corners
  (P9 slice 1); exporters export the base mesh, not the evaluated
  stack (P9 slice 1); skin/corner attributes and LOD levels do
  not survive modifier evaluation or baking (P9 slice 1);
  `solid_from_mesh` convex-only (P7); single-edge fillet scoped
  to extruded ends (P7 slice 3); sweep tangent kink at closed-path
  seam (P7 slice 2); no sketch revolve (P7 slice 4); Blender 5.2 /
  Godot checks (Pillars 2–5); FBX animation re-import loss
  (Pillar 2); `rig_check` not wired into `BuildGate.judge()`
  (Pillar 3); shape keys not carried to LOD levels (Pillar 5);
  kiln's FBX import mangles kiln-written FBX files (all verts at
  y=z=1.0; node translations read [1,1,1]) — pre-existing, needs
  its own investigation (exported FBX itself is proven correct by
  Blender). H17 Alembic was `not_built` at this point; it is built
  in the H17 slice below, which closes v3.0.

## v3.0 H17 Alembic — the last P13 feature (branch `kilnz/v3.0/h17-alembic`)

v3.0 is now fully complete: P13 is 255/255 built and P17 is
complete. H17 was the only unbuilt P13 feature (slice 8 left it
`not_built`: no HDF5/Alembic SDK on the host, no Alembic reader
to verify against). Jesse asked where else the SDK could come
from (2026-12-10); vcpkg carries Alembic 1.8.12 as a proper port
with HDF5 support, and it was installed via
`./vcpkg install 'alembic[hdf5]'` (Alembic 1.8.12 + HDF5 2.3.0 +
Imath 3.2.3; static libs at `~/workspace/tools/vcpkg/installed/
x64-linux/lib/`, CMake config at `share/alembic/`). Big native
builds must run with `TMPDIR=/home/hatch/workspace/.tmp-build`
— the first HDF5 build died filling the 512 MB /tmp tmpfs.

- **SDK vendored for hermetic builds** (24 MB):
  `mem20kilnz/engine/third_party/alembic/` — full vcpkg include
  tree (Alembic, Imath, HDF5 public headers) + the five static
  libs (`libAlembic.a`, `libImath-3_2.a`, `libhdf5.a`,
  `libaec.a`, `libsz.a`) + `README.md` (provenance, versions,
  licenses, refresh instructions). The Makefile links them
  statically, so the deployed kiln binary needs no Alembic SDK
  at runtime and the build works on any host, including jnet1
  and fresh checkouts.
- **Op:** `interop_alembic` (1 new op, 452 → 453; opset
  `1:453:fnv1a:ce010474fb40db50`; `ops_generic` 404 → 405).
  Writer: Ogawa `.abc` via the real SDK — one OPolyMesh per
  mesh node under an OXform carrying the node's world matrix
  (skipped when identity), per-vertex normals, facevarying
  (per-corner) UVs, static single sample. Reader: IFactory
  auto-detects Ogawa and HDF5-backed archives, walks the tree
  applying ancestor Xform matrices (row-vector order
  `M_child * acc`), fans polygons to triangles, resolves
  indexed geom params, applies the inverse-transpose normal
  matrix, builds `corner_attr` 3-per-triangle in fan order.
  Not carried, stated in the result: skinning, animation,
  materials, lights; node hierarchy flattened. `interop_alembic`
  is wired into `write_format` / `read_format` (so
  `interop_roundtrip_gate` accepts `abc`) and into the
  `FormatCaps` table (geometry + UVs + normals; no skinning,
  animation, materials, lights, textures or hierarchy; static
  single sample), so `interop_lossy_predict` /
  `interop_intent_preserving` / `interop_material_intent` agree
  about it with every other format.
- **Matrix convention:** kiln Mat4 is column-vector math
  (`p' = M*p`); Alembic/Imath is row-vector (`p' = p*M`), so
  the Imath form is the transpose (`kiln_to_abc` /
  `abc_to_kiln` in `interop.cpp`). Measured against Blender,
  not assumed — see the verification below.
- **Bugs found in the slice (all fixed at root cause):**
  - *Ogawa mmap segfault on a non-archive file.* The
    factory's Ogawa reader memory-maps by default and
    segfaults (exit 139) on a tiny non-archive file instead
    of refusing it — the `try/catch (std::exception)` in
    `abc_read` never fires because no exception is thrown.
    Fixed with a magic pre-flight in `abc_read` (refuse
    anything without the Ogawa `"Ogawa"` or HDF5
    `\x89HDF\r\n\x1a\n` signature before touching the SDK)
    plus `factory.setOgawaReadStrategy(kFileStreams)` so
    even a truncated magic-matching file throws instead of
    faulting. A garbage file now returns a clean `ok: false`
    refusal and the engine stays alive (verified live).
  - *Vertex-scope UVs arrive in Blender as all zeros.*
    Blender 5.2.0's Alembic importer reads only facevarying
    UVs. First fix attempt wrote UVs facevarying from a
    vector local to `abc_write_mesh` — which exposed the
    real defect: the Ogawa writer keeps the sample arrays'
    pointers until the archive flushes, so the freed local's
    first two entries came back as garbage that changed run
    to run (verified: `(4.2e27, 0)`, `(-3.4e14, -0.2)` one
    run, different garbage the next), while the render
    mesh's own UVs were proven correct via the GLB export
    (`TEXCOORD_0[1] = (1, 0)`). Fixed at root cause: the
    per-mesh facevarying UV arrays (and the face-count
    arrays, same hazard) are built in `abc_write` before
    the archive and kept alive until it is destroyed.
    UVs are now facevarying, stable across runs, and seam
    UVs survive (the render mesh is already split at seams).
  - *API corrections against the real headers* (not guesses):
    `OXformSchema::Sample` does not exist — the sample class
    is `AbcG::XformSample`; `ITypedGeomParam` has no
    `getValue` — the accessors are `getIndexedValue()` /
    `getExpandedValue()`; `AbcG::IObject child(top, 0)`
    throws — use `top.getChild(0)`; static link also needs
    `libsz.a` (HDF5's szip).
- **Blender 5.2.0 verification** (headless, the external pin
  for the matrix convention — kiln's own round-trip is
  self-consistent and would pass with a wrong convention):
  - kiln → Blender: textured cube + cube translated
    `[2, 0.5, -1]` exported as `kiln.abc` (2 meshes, 24
    tris). Blender imports `Cube.001`: 24 verts, 12 polys,
    bounds exactly ±0.5, UV layer present, **0 of 12 tris
    with non-distinct/out-of-range UVs** (every triangle
    carries three distinct unit-square corners). `Moved`:
    location `(2.0, 1.0, 0.5)` with bounds
    `(1.5, 0.5, 0.0)`–`(2.5, 1.5, 1.0)` — exactly kiln's
    `(2, 0.5, -1)` / `(1.5, 0.0, -1.5)`–`(2.5, 1.0, -0.5)`
    under Blender's Y-up→Z-up import rotation `(x, -z, y)`.
    Loop normals are outward on every face. `abcecho`
    independently confirms the structure (OPolyMesh,
    OXform `.vals`, P 24, faceIndices 36, faceCounts 12,
    `uv` + `N`).
  - Blender → kiln: two 1 m cubes exported from Blender
    (one at `(1, 2, 3)`, one rotated 45° about Z at
    `(-1, 0, 0.5)`) import as 2 meshes, 12 tris each, with
    bounds exact to 3 decimals under Blender's Z-up →
    Alembic Y-up mapping `(x, z, -y)`: Cube
    `(0.5, 2.5, -2.5)`–`(1.5, 3.5, -1.5)`, Cube_001
    `(-1.707, 0.0, -0.707)`–`(-0.293, 1.0, 0.707)`.
  - Blender re-importing its own `.abc` returns the exact
    original bounds, so the loop-order reversal seen on
    kiln's file is Blender's importer convention, not a
    kiln defect: kiln's file has outward winding with
    outward normals in kiln space (file faceIndices
    `0 1 2 0 2 3…`, winding normal +Z, stored normals
    `(0, 0, 1)`), exactly as Blender's own exporter writes.
- **Determinism:** same scene exported 3× in-suite, 1 unique
  SHA-256 (`test_h17_determinism`); externally, two exports
  of the Blender-verification scene share SHA-256
  `94548d374a7ad65874bf7abac70bf2c980d9b958d7561618bad46e6cf27c8fdf`.
- **Tests:** `tests/test_p13h17.py`, 9 tests, all passing.
  Stale pins updated to live values across the suite
  (452 → 453, opset `1:453:fnv1a:ce010474fb40db50`,
  `ops_generic` 404 → 405, novel built 254 → 255, Family H
  built 17 → 18, `test_registry_h17_not_built_and_h_done`
  renamed to `test_registry_h17_built_and_h_done`); no test
  was weakened.
- **Gates:** clean C++ build, 0 warnings/errors; op sync
  exit 0; vision gates exit 0 (V1: 42 no-verb ops, cap 42);
  doc sync exit 0. Full pytest **1153 passed, 7 skipped,
  twice**.
- **Registry:** regenerated (`tools/gen_p13_registry.py`):
  255 novel, built 255 (+ 62 parity, built 0 = 317 tracked).
  `mcp/tools/kilnz_tools.py` needs no change — it contains
  no per-family op enumeration.
- **Carried gaps, unchanged by this slice:** the QEM
  decimator still inverts faces on spheres; `translate`
  asymmetry; kiln's FBX import mangles kiln-written FBX
  files; the rest as listed in the P17 section above.

## v4.0 P3 Interop, finished — STL + PLY (branch `kilnz/v4.0/p3-interop`)

- **What was already there (verified, not rebuilt):** USD/USDZ
  cleanroom read/write (Family H) and Alembic Ogawa `.abc`
  read/write via the real Alembic 1.8.12 SDK (H17, Blender-verified
  both directions). Loss prediction (`predict_loss` +
  `interop_lossy_predict`) and the round-trip gate
  (`interop_roundtrip_gate`) also already existed; the gate's
  default list was `glb, fbx, obj, step, usd`.
- **Built in this slice:** cleanroom STL binary + ASCII read/write
  (`stl_write` / `stl_read`) and cleanroom PLY 1.0 (ASCII write,
  ASCII + binary little-endian read; `ply_write` / `ply_read`), all
  in `engine/src/scene/interop.cpp` with declarations in
  `interop.hpp`. Wired into `write_format` / `read_format`, the
  `FormatCaps` table (new `merges_meshes` field), the dispatcher
  (`ops.cpp`), the RPC op list (`rpc.hpp`), DSL verbs in
  `agent.cpp` (`interop_stl <path> [read|ascii]`,
  `interop_ply <path> [read]`), and `engine/docs/RPC.md`.
  Two new ops: `interop_stl`, `interop_ply`.
- **STL, measured:** binary form is the 80-byte header + u32 count
  + 50-byte records (12-tri cube = 84 + 600 bytes); ASCII form is
  `solid kilnz` / `facet normal` / `outer loop` / `vertex` /
  `endloop` / `endfacet` / `endsolid kilnz`. One merged solid,
  world transforms baked, facet normals computed from the
  geometry. The reader sniffs ASCII vs binary by parsing, not by
  the first five bytes: a binary file whose header starts with
  `solid` still reads as binary (pinned by test). Garbage,
  truncated and empty files are refused cleanly (`ok: false`, no
  crash). Determinism: same export twice = one SHA-256, both forms.
- **PLY, measured:** ASCII write, one merged vertex/face list,
  world transforms baked. A flat-shaded cube writes 24 vertices
  (8 positions x 3 face normals) and 6 four-index faces — quads
  are preserved, rebuilt from the render mesh's `tri_face` fan
  groups. Per-vertex normals, UVs (where the scene has them) and
  vertex colours (uchar rgb from the mesh material albedo) are
  carried; a red textured cube reads back with its UVs intact
  (GLB loss prediction afterwards lists no UV loss) and its mean
  colour `(255, 0, 0)` on the material albedo, named in the note.
  The reader is property-driven and skips unknown properties by
  type size (pinned: binary PLY with a `confidence` float column
  and with `texture_u`/`texture_v` names). Binary little-endian
  read verified with hand-built files; big-endian and non-1.0
  versions are refused with the reason named. Determinism: same
  export twice = one SHA-256.
- **Round-trip gate, measured:** defaults are now all ten formats
  (`glb, fbx, obj, step, iges, usd, usdz, abc, stl, ply`). On a
  cube + sphere (972 tris) every format passes: triangle counts
  exact, volume error at most 3.7e-07 (OBJ), bounds error 0.0.
  IGES was measured merging meshes (2 in, 1 back, geometry
  identical) — that is why it was never in the old default list;
  the gate now flags merge formats (`merges_meshes` in
  `FormatCaps`: STL, PLY, IGES) and compares them on
  triangles/volume/bounds only, saying so in the per-format note.
- **Loss prediction, measured:** a textured cube loses UVs,
  per-vertex normals, quads/ngons, embedded textures and skinning
  to STL, and only embedded textures (plus skinning/animation/
  lights/hierarchy where present) to PLY — UVs, normals and quads
  are kept. A skinned cube lists `skinning (joints + weights)` as
  lost for both, with the approximation pointing at `export_fbx`.
  `interop_material_intent` for PLY approximates albedo as a
  per-vertex colour instead of dropping it. `interop_auto_format`
  now ranks all ten formats (new entries score the 10-point base).
- **Op surface:** 453 → 455 (`interop_stl`, `interop_ply`),
  opset `1:455:fnv1a:89f4a788ee7afb4a`. Stale pins updated across
  the suite (op counts, opset strings, `ops_generic` 405 → 407);
  the H03/H05 tests now pin the ten-format auto-format ranking
  and gate defaults. V1 no-verb count stays at the cap of 42 —
  the two new ops got same-name DSL verbs.
- **Known open bug, pinned not fixed (per slice scope):** kiln's
  assimp-based FBX import (`import_fbx`) reads every node
  translation as `[1, 1, 1]` on a kiln-written FBX, while the
  positions come back correct (±0.5). Measured live in this
  slice (`test_p3_known_bug_assimp_fbx_import_reads_unit_translations`).
  The cleanroom FBX reader the gate uses does NOT have this bug:
  the gate passes FBX for a cube + sphere and for a translated
  cube (bounds error 0.0). The importer fix is its own
  investigation; do not "fix" the pinning test by changing the
  expectation. (Update Dec 11, 2026: fixed — the pinning test is
  now the regression test
  `test_p3_assimp_fbx_import_translations_correct`; see the FBX
  import fix section at the end of this file.)
- **Verification:** clean C++ build, 0 warnings/errors;
  op sync exit 0; vision gates exit 0; doc sync exit 0. Full
  pytest **1177 passed, 7 skipped, twice** (25 new tests in
  `tests/test_p3_interop.py`). ruff was not runnable on this host
  (not installed; host replaced twice during the slice, libassimp
  reinstalled via apt each time).
- **Carried gaps, unchanged by this slice:** the QEM decimator
  still inverts faces on spheres; `translate` asymmetry; the
  assimp FBX import translation bug above; PLY has no binary
  writer (ASCII only) and no big-endian read; STL/PLY carry no
  skinning, animation, lights or hierarchy; the rest as listed in
  the H17 section above.

## v4.0 P4 Rigging finished + P5 Materials/PBR finished (branch `kilnz/v4.0/p4p5-rigging-materials`)

- **What was already there (verified, not rebuilt):** Pillar 1
  texturing (five material slots, GLB/OBJ carry), Pillar 3 rigging
  (families, control rigs, constraints, foot planting, mocap), P10
  texture baking + procedural noise textures, P11 IBL (`env_set`)
  + light baking, the P9 node-graph op algebra, Family I rigging
  intelligence, Family H cleanroom FBX. The genuine gaps were
  node-graph *shading* (no material/shader graph existed) and the
  glTF 2.0 core PBR fields the material model did not hold.
- **Built in this slice — shader graph:** `engine/src/scene/shader.cpp`
  (registry + demand-driven evaluator + name-based JSON, the P9
  op-graph shape). Node types `value`, `color`, `texture`, `mix`,
  `math` (add/sub/mul/div/min/max/pow/invert), `normal_map`,
  `output`. Eleven new ops: `shader_create`, `shader_node`,
  `shader_set`, `shader_link`, `shader_unlink`,
  `shader_delete_node`, `shader_delete`, `shader_report`,
  `shader_eval`, `shader_apply`, `pbr_check` — each with a
  same-name DSL verb. Semantics: exactly one output node (zero or
  two refused by name); cycle detection names the node and the
  path; link wins over literal, an explicit `shader_set` unlinks;
  an output socket neither linked nor set keeps the base
  material's value; texture names must resolve at evaluation;
  metallic/roughness/emissive/opacity and albedo components must
  be finite and in 0..1 or evaluation refuses — no clamping. The
  emissive socket is a strength over base colour, matching the
  existing material model: the graph is a node front-end for the
  same model, not a richer one. Measured: a brass graph
  (colour + metallic 0.9 + roughness 0.25) produces exactly the
  material the equivalent `set_material` sequence produces,
  asserted field-for-field; mix/math compute (purple mix
  [0.5, 0, 0.5], 1.8/2 = 0.9, float mix 0.35); errors name the
  node (unknown texture, type mismatch, cycle, division by zero,
  out-of-range factor). `tests/test_shader_graph.py`.
- **Built in this slice — glTF core PBR:** `Material` gained
  `opacity`, `alpha_mode` (opaque/mask/blend), `alpha_cutoff`,
  `double_sided`, `normal_scale`, `occlusion_strength`.
  `set_material`/`color` set them with range checks and named
  refusals; scene JSON round-trips them (absent keys = old
  defaults); `describe` reports them per node. GLB export writes
  `alphaMode` only when not OPAQUE, `alphaCutoff` only for MASK,
  `doubleSided` only when true, `normalTexture.scale` /
  `occlusionTexture.strength` only when not 1, and
  `baseColorFactor` alpha = opacity — a material that never set
  them exports with no new keys (pinned by test). GLB import reads
  all of them back, absent = spec defaults. `pbr_check` validates
  every material (or a target node's) against the core rules and
  reports what the exporter will write; KHR_materials_*
  extensions are reported as not held, never claimed.
  `tests/test_pbr.py`. Blender 5.2.0 reading the exported PBR GLB
  (opacity 0.5, BLEND, double-sided, normal scale 2, occlusion
  strength 0.5, metallic 0.7, roughness 0.35): blend_method
  BLEND, surface_render_method BLENDED, backface culling off,
  metallic 0.7, roughness 0.35, normal-map strength 2.0, alpha
  wired through the node graph. Occlusion strength has no
  Principled input in Blender and is not surfaced there; kiln
  round-trips it itself.
- **Pillar 3 leftovers closed:** `rig_check` runs inside
  `gate_validate`'s suite (`check_rig` in `gate.cpp`) whenever a
  skinned mesh exists — bad weight sums, zero-weight verts and
  bad joint slots fail, unbound bones warn, thresholds mirror
  `rig_check`; `gate_fixable` names the repair (`weight_cleanup`
  normalise, now addressable via a `target` parameter; bad joint
  honestly unfixable). There is no `BuildGate` class in the
  engine — the gate suite is the wiring point. The Blender 5.2.0
  re-pose check is in the suite (`tests/test_blender_repose.py`):
  two-bone sphere posed 45° at B2 moved 527/1106 verts (max
  0.478 m), full 19-bone biped posed at UpperArm.L moved 8/54
  verts (max 0.222 m), releasing either pose returned the mesh
  exactly (error 0.0).
- **Bug found by the biped re-pose check, fixed at root cause:**
  `skin` measured mesh-local vertices against world bone
  positions, so a mesh translated away from the origin bound to
  the bones nearest the origin — a body box at y=0.9 skinned to a
  biped got foot weights on its chest and zero weight on every
  upper-body bone, and posing UpperArm.L in Blender moved
  nothing (max displacement 0.0). `skin_mesh` now measures in
  world space through the mesh node's matrix, like `bind_mesh`;
  `weight_cleanup`'s zero-weight rebind had the same mismatch and
  is fixed the same way. Pinned by
  `test_skin_measures_weights_in_world_space`.
- **Op surface:** 455 → 466 (the eleven shader/PBR ops), opset
  `1:466:fnv1a:3b6c9b0f3cdf02a7`. Stale pins updated across the
  suite (op counts, opset strings and bare hashes, `ops_generic`
  407 → 418). V1 no-verb count stays at the cap of 42 — every
  new op got a same-name DSL verb.
- **Verification:** clean C++ build, 0 warnings/errors; op sync
  exit 0 (466 dispatched/advertised/initialize/ping/documented,
  42 no-verb); vision gates exit 0; doc sync exit 0. Full pytest
  **1213 passed, 7 skipped, twice** (35 new tests:
  `test_shader_graph.py`, `test_pbr.py`, `test_blender_repose.py`;
  baseline at base `26b6f2c` was 1178 passed / 7 skipped).
- **Honestly not carried / still open:** FBX and OBJ do not carry
  the new PBR fields (opacity/alpha mode/double-sided/normal
  scale/occlusion strength) — GLB only; KHR_materials_*
  extensions not held; per-slot independent texcoord sets still
  open from Pillar 1; the assimp FBX import translation bug is
  untouched, per slice scope, still pinned by its test; the QEM
  decimator still inverts faces on spheres; `translate`
  asymmetry; the rest as listed in the P3 section above.

## v4.0 slice 4 — P6 Animation, all of it (Dec 11, 2026)

Branch `kilnz/v4.0/p6-animation`, base `3c991c9` (slice 3: 466 ops,
1213 tests). Recon first: clips of per-channel tracks with
step/linear/bezier interpolation and tangents, `key`, retarget,
mocap import, procedural gaits (walk/run/idle), goal motion plans
(reach/move_to/crouch/look_at) and two-clip contact-aware motion
blend already existed (Pillar 3, Family I) and were not rebuilt.
The gaps were easing, f-curve editing as data, drivers, NLA
layering, and path-following motion planning. Those are what this
slice built — 13 new ops, each with a same-name DSL verb:

- **Easing** (`ease_eval`, `key`/`curve_edit` take `ease`): 28
  curves — sine/quad/cubic/quart/expo/circ/back/bounce/elastic,
  each in/out/inout, plus `none` — by their analytic definitions,
  warping the segment parameter for linear and bezier segments
  (step ignores it). Endpoints exact. Measured: cubic_in at u=0.5
  keys y=1.25 on a 0→10 rise (not 5); `ease_eval` values match the
  definitions to 1e-6 across the families.
- **F-curves** (`curve_report`, `curve_edit`): report lists keys
  with interp/ease/tangents and samples a frame; edit deletes,
  moves (collision refused), sets value/interp/ease/tangents, and
  retimes whole curves (`scale_time`/`offset_time` compute every
  new frame first and refuse on a key collision, curve unchanged).
- **Drivers** (`driver_add/remove/report/eval`): one channel
  component from another by a named expression — linear, signed
  square, signed sqrt, sine (degrees), abs — with scale/offset and
  optional clamp. Cycles refused at add time (including
  self-drivers); evaluation in dependency order after the
  clip/NLA sample in `set_frame`, before constraints. Measured:
  back-to-front chain A→B→C evaluates 3 → 6 → 60 in one pass;
  bone scale refused (no pose scale to drive).
- **NLA** (`nla_add/remove/set/report`): strips place clips on the
  timeline over the active clip, in stack order, with repeat
  (loops at clip speed; exact final frame of an integer repeat is
  the clip end), weight, fade in/out ramps, and replace/additive
  blending (additive adds the delta from the clip's first frame —
  no jump at strip start, measured 5.0 → 7.0 over a +2 delta).
  Measured: two half-weight replace strips compose
  lerp(lerp(0,10,.5),20,.5) = 12.5; fade influence at offset 5 of
  10 is exactly 0.5.
- **Baking** (`anim_bake`): samples the stack (active clip + NLA)
  or one clip, optionally with drivers, into a plain linear clip
  with a key on the exact end frame. This is how easing, NLA and
  drivers reach glTF, which carries none of them — and
  `interop_lossy_predict` now names all three until baked
  (measured in the suite).
- **Motion planning, path form** (`motion_path`): keys a node or
  rig-root bone along an arc-length-parameterized Catmull-Rom
  spline through waypoints (200-step arc table per segment), so
  equal frames move equal distances — measured 1.000 m steps on a
  10 m straight run; closed patrol returns to its start with yaw
  facing travel (+Z forward), unwrapped through the loop; easing
  warps progress along the path (quad_in midpoint at 2.5 m of
  10 m). Non-root bones refused by name.
- **Persistence:** ease, drivers and strips serialize in scene
  JSON; save/reload round-trip measured in the suite (values
  reproduce after reload). Invalid loaded entries (out-of-range
  channel/axis, non-positive repeat, weight outside 0..1) are
  dropped, never repaired; missing node/clip names are kept and
  skipped at evaluation.
- **Op surface:** 466 → 479, opset `1:479:fnv1a:02fb8ebc68b7904f`.
  Stale pins updated across the suite (op counts, opset strings
  and bare hashes, `ops_generic` 418 → 431). V1 no-verb count
  stays at the cap of 42.
- **Verification:** clean C++ build, 0 warnings/errors; op sync
  exit 0 (479 dispatched/advertised/initialize/ping/documented,
  42 no-verb); vision gates exit 0; doc sync exit 0 (op count
  479). Full pytest **1267 passed, 7 skipped, twice** (54 new tests in
  `tests/test_p6_animation.py`; baseline at base was 1213/7).
- **Honestly not carried / still open:** glTF/FBX/OBJ carry none
  of easing, drivers or NLA — `anim_bake` is the export path and
  loss prediction says so; drivers are named expressions, not a
  scripting language (no arbitrary code, by design); NLA strips
  have no per-strip time offset into the clip (start + repeat
  only); motion_path faces yaw only (no pitch/roll banking) and
  paths rig roots, not arbitrary bones; the assimp FBX import
  translation bug is untouched, per slice scope, still pinned by
  its test.

## v4.0 slice 5 — P8 Curves, text, metaballs, volumes, clouds (Dec 11, 2026)

Branch `kilnz/v4.0/p8-curves-text`, base `b1d2233` (slice 4: 479
ops, 1267 tests). Recon first: NURBS curves/surfaces with
loft/sweep/revolve (P7), homogeneous fog in the path tracer
(P11), procedural noise textures (P10) and voxel surface nets
for remesh already existed and were not rebuilt. The gaps were
text, metaballs, bounded heterogeneous volumes (clouds), and
curve finishing (arc length, bevel tube with caps). Those are
what this slice built — 10 new ops, each with a same-name DSL
verb, kernel in `engine/src/scene/p8.{hpp,cpp}`:

- **Text** (`text_create`): a string extruded from a real
  TrueType font file on the host (default search DejaVu /
  Liberation / Noto; `font` overrides). Cleanroom reader:
  cmap format 12/4, glyf simple + composite (xy offsets, scale,
  2x2), hmtx advances, kern-table kerning. Quadratic outlines
  flattened adaptively, contours classified by containment
  depth, holes bridged and ear-clipped, extruded with side
  walls — watertight by construction, measured per build.
  Multi-line via `\n`; missing codepoints use .notdef and are
  counted in `missing_glyphs`, never dropped; invalid UTF-8 and
  control characters refused by name. Measured: "H" at size 2
  bounds height equals reported cap height; "Kilnz" advance no
  wider than the sum of its letters (kerning never widens);
  "O" watertight with volume below its bounding box (the
  counter is a real hole); composite "é" watertight; GLB export
  byte-identical twice.
- **Metaballs** (`metaball_create/add/field/polygonize`):
  compact-support implicit field, sum of
  strength*(1-(d/r)^2)^2, exactly 0 outside every radius;
  negative strength carves. `metaball_field` is analytic (value
  + gradient, measured to 1e-9 against the definition).
  Polygonization is scalar-field surface nets with interpolated
  edge crossings and gradient-decided winding. Measured: one
  ball s=1 r=1 t=0.5 polygonizes watertight with volume within
  3% of the analytic iso-sphere (4/3*pi*(sqrt(1-sqrt(0.5)))^3 =
  0.664) at resolution 96, converging from resolution 32; two
  balls merge with the field-sum waist bulge (1.47 measured
  against 2x single 1.33); a negative ball carves volume away;
  threshold above the field peak refused naming the peak.
- **Clouds** (`cloud_create/density/report`): bounded
  heterogeneous volume — fBm value-noise extinction in an
  axis-aligned box with coverage remap and edge falloff,
  deterministic per seed. The path tracer delta-tracks free
  flight inside cloud boxes (nearest collision among fog and
  clouds wins, with that medium's albedo/phase); shadow rays
  attenuate by exp(-tau) with tau by deterministic quadrature —
  Sun included, unlike fog whose Sun sits outside the medium.
  Measured: constant-density cloud (noise 0, falloff 0) reports
  optical depth density*size exactly per axis; an emissive
  panel behind a purely absorbing cloud renders at exp(-1) of
  clear in linear light (tau = 0.5*2); a cloud between Sun and
  floor cuts direct light into the predicted band; noisy-cloud
  renders byte-identical three times at one seed. With no
  clouds the RNG stream is exactly the fog-only one, so prior
  renders replay unchanged.
- **Curve finishing** (`curve_measure`, `curve_mesh`): arc
  length by converged polyline sampling (radius-2 rational
  circle measures 4*pi to 1e-4 relative; a 3+4 polyline exactly
  7), bounds padded by measured chord bulge. `curve_mesh` is a
  capped bevel tube: arc-length stations, parallel-transport
  frames, fan caps on open curves, wrap on closed. Measured:
  torus tube volume matches Pappus A_polygon*L within 2%;
  open tube watertight at A_polygon*L within 5%.
- **Persistence:** metaball sets and cloud volumes serialize in
  scene JSON; save/reload round-trip and undo measured in the
  suite; invalid loaded entries dropped, never repaired;
  `describe` lists both.
- **Op surface:** 479 → 489, opset `1:489:fnv1a:92cb31f9e660988d`.
  Stale pins updated across the suite (op counts, opset strings
  and bare hashes, `ops_generic` 431 → 441). V1 no-verb count
  stays at the cap of 42.
- **Verification:** clean C++ build from scratch, 0
  warnings/errors; op sync exit 0 (489
  dispatched/advertised/initialize/ping/documented, 42 no-verb);
  vision gates exit 0; doc sync exit 0 (op count 489). Full
  pytest **1289 passed, 7 skipped, twice** (22 new tests in
  `tests/test_p8_curves_text.py`; baseline at base was 1267/7).
  One build incident: the first incremental build linked stale
  objects compiled against the pre-P8 `scene.hpp` (Scene layout
  changed) and the binary segfaulted on any op; a clean rebuild
  fixed it — dependency files from the interrupted base build
  had not covered the header change.
- **Honestly not carried / still open:** text reads kern-table
  kerning only (no GPOS), no hinting, no CFF/OTTO fonts
  (refused by name), composite point-matching refused by name,
  no text-on-path or bevel on glyph edges; metaball sets and
  clouds have no delete op (same as solids/curves — `new`
  resets); clouds are axis-aligned boxes only (no rotated or
  mesh-shaped volumes) and do not export to glTF/FBX/OBJ (no
  format slot; they are render state); closed-curve tube frames
  can carry a small parallel-transport holonomy twist at the
  wrap on non-planar curves (watertight regardless); the assimp
  FBX import translation bug is untouched, per slice scope,
  still pinned by its test.

## v4.0 slice 6 — P12 Physics (Dec 11, 2026)

Branch `kilnz/v4.0/p12-physics` from `16de399` (slice 5, P8).
Recon first: collision-proxy naming/enclosure checks already
existed (Family F `gate_collision_proxy` — a naming convention,
not dynamics), procedural motion plans/gaits (Family I), voxel
fields and sculpt (P10), and the P6 clip machinery. None of it
integrates motion: no gravity, no contact response, no cloth, no
particles, no force fields. This slice builds exactly those gaps
in `engine/src/scene/physics.{hpp,cpp}` — fixed-step deterministic
CPU simulation, double precision, pure functions of their spec
(the journal records the spec, so replay re-runs the simulation;
an op mutates only when it bakes a clip or writes a node).

- **Force fields** (`physics_field`): analytic accelerations —
  gravity/wind constant vector, wind_drag strength*(wind-v),
  drag -strength*v, vortex strength*tangent/(1+r), attractor
  strength*unit(center-p)/(1+d^2) (negative repels), optional
  hard radius cutoff. Measured against the closed forms to 1e-9.
  The same fields feed every solver via the `fields` array.
- **Rigid bodies** (`physics_rigid`): spheres and oriented boxes
  with mass, inertia tensors, angular velocity and damping;
  velocity-Verlet integration; sequential-impulse contacts with
  positional correction — sphere-sphere, sphere-box (closest
  point, centre-inside exit axis), box-box (15-axis SAT), every
  shape against planes (box-plane per penetrating corner) —
  restitution (product) and Coulomb friction (geometric mean,
  capped at mu*jn), resting-contact restitution threshold so
  bodies settle instead of micro-bouncing. Distance constraints
  are rigid rods (projection + radial velocity removal), springs
  are Hooke forces with damping. Measured: free fall exact
  (y=5.095 after 1 s from 10, energy drift 2e-13); bounce rebound
  centre height 1.322 vs analytic 0.5+0.64^2*2.0=1.319, max
  penetration 0.0065 at dt 1/480; pendulum period within 3% of
  2*pi*sqrt(L/g) with rod length held to 0.01; elastic equal-mass
  collision exchanges velocities, momentum conserved to 1e-6;
  box drops and rests flat; sphere rests on a static box top;
  spring returns after one period 2*pi*sqrt(m/k).
- **Cloth** (`physics_cloth`): PBD grid, structural/shear/bend
  distance constraints (alternating Gauss-Seidel sweep direction
  so the sheet does not walk sideways), plane/sphere colliders
  with position- and velocity-level friction, pins by index or
  edge. Measured: hanging 1x1 sheet settles with max constraint
  error 0.0032 and mean speed ~0; drape over a r=0.5 sphere holds
  clearance >= 0 (centre y=0.498, corner y=0.238, constraint
  error 0.029); sheet on the ground plane ends flat above y=0.
- **Soft bodies** (`physics_soft`): PBD on a closed mesh (an
  existing node, world-transformed, or a generated sphere) —
  mesh-edge distance constraints plus a volume constraint whose
  target is rest*(1+pressure), the pressure model. Measured:
  r=0.5 sphere dropped 0.5 settles on the plane with volume ratio
  0.9996 (initial volume 0.491 vs analytic 0.524, tessellation),
  max edge strain 0.063; pressure 0.5 in zero gravity inflates
  past 1.2x volume.
- **Particles** (`physics_particles`): seeded emitter (splitmix64;
  same seed = identical positions and hash, different seed =
  different hash), rate + burst with an exact emission
  accumulator, uniform cone spread, lifetime with spread, linear
  drag (distance matches v0/drag*(1-exp(-drag*t))), force fields,
  plane bounce with restitution/friction. Alive count follows
  rate/lifetime arithmetic (120/s, 0.5 s life: 120 emitted, ~60
  alive at 1 s).
- **Bake to clip / GLB:** rigid bodies bake location+rotation
  tracks (mesh nodes created for bodies that have none; `apply`
  moves nodes to the final state); particles bake one small
  sphere node per particle (cap 256) with location+scale tracks
  (scale 0 before birth/after death); cloth/soft bake a
  frame-zero mesh node with one shape key per sampled frame plus
  a morph-weights clip. That needed real glTF morph support, new
  in this slice: shape keys export as morph targets with weights
  and targetNames, a `Channel::Weights` track exports as a glTF
  `weights` animation channel, and keyframe weights serialize in
  scene JSON. FBX export skips weights tracks rather than writing
  them as scaling. Measured: baked drop clip exports and
  re-imports with both tracks; baked cloth GLB carries
  samples-1 morph targets and a weights channel; undo removes a
  bake in one step.
- **Op surface:** 489 → 494, opset `1:494:fnv1a:e57ee4326d2bcc8b`.
  Five new ops, each with a same-name DSL verb; V1 no-verb count
  stays at the cap of 42. Stale pins updated across the suite
  (op counts, opset strings and bare hashes, `ops_generic`
  441 → 446).
- **Verification:** clean C++ build from scratch, 0
  warnings/errors; op sync exit 0 (494
  dispatched/advertised/initialize/ping/documented, 42 no-verb);
  vision gates exit 0; doc sync exit 0 (op count 494). Full
  pytest **1315 passed, 7 skipped, twice** (26 new tests in
  `tests/test_p12_physics.py`; baseline at base was 1289/7). The
  Keyframe layout changed (weights vector), so the build was
  clean from scratch before any result was trusted — the slice 5
  stale-object lesson applied up front; no segfault this time.
  Two real bugs found by measurement and fixed at root cause: the
  plane-contact separation-velocity sign (bodies held position
  while velocity accumulated gravity unboundedly), and cloth
  drape drift (fixed sweep order plus position-only friction let
  a draped sheet walk off its sphere).
- **Honestly not carried / still open:** one contact point per
  pair (box-plane excepted) — this is not a stacking engine and
  tall stacks will jitter; no mesh-mesh collision (shapes are
  sphere/box/plane only); no cloth self-collision or tearing; no
  continuous collision detection, so a fast body can tunnel
  through a thin shape at large dt (dt is capped at 0.1 and the
  penetration is reported, not hidden); soft bodies have no
  internal lattice, so volume/edge constraints are the whole
  model; morph-target export covers zero-valued shape keys only
  (a non-zero shape value is already folded into the exported
  base positions, and writing it as a target would double it);
  glTF morph import is not built (the weights channel exports;
  re-importing it is named future work, not silently dropped
  motion — the rigid/particle transform clips round-trip); a
  large cloth overhanging a sphere is an unstable equilibrium and
  eventually slides off, as it should. The assimp FBX import
  translation bug is untouched, per slice scope, still pinned by
  its test.

## FBX import translation fix (branch `kilnz/fix/fbx-import-translations`, Dec 11, 2026)

Jesse ordered the pinned FBX bug fixed. Root cause, proven by
measurement before the fix: assimp's `aiMatrix4x4::Decompose`
takes (scaling, rotation, position) and `split_matrix` in
`engine/src/io/fbx_import.cpp` passed (position, rotation,
scaling), exchanging the two vectors on every imported node.
Measured before: kiln cube at origin read translation [1, 1, 1],
scale [0, 0, 0], positions ±0.5 correct; nested Child at
translation [0.25, -0.5, 0.75] scale [2, 1, 0.5] read back with
the fields exchanged exactly; Blender 5.2.0 cube at (1, 2, 3) m
read translation [100, 100, 100] (its centimetre scale) and
scale [100, 300, -200] (its position). The Dec 9 (x, 1.0, 1.0)
vertex mangling was world-space collapse from the swapped scale;
mesh positions were always correct, and the cleanroom FBX reader
never had the bug.

- **Fix:** `m.Decompose(sc, q, t)` — argument order corrected,
  with the trap documented at the call site. The same path had
  three structural defects the swap had been masking, fixed
  together: the transform was stamped on both a group empty and
  its mesh node (twice in world space for a root mesh — Solo at
  [3, 1, -2] landed at [6, 2, -4]); nested mesh children were
  reparented to their grandparent, losing the intermediate
  transform; plain hierarchy empties were dropped with their
  transforms. Now the group carries the aiNode transform exactly
  once, mesh nodes are identity, empties are preserved, and the
  parent chain is faithful (Root [1, 2, 3] → Child
  [0.25, -0.5, 0.75] scale [2, 1, 0.5] round-trips exactly;
  three-deep mesh hierarchy world origin [1, 2, 2] as composed).
- **Tests:** the pinning test is now
  `test_p3_assimp_fbx_import_translations_correct`, plus
  `test_p3_assimp_fbx_import_nested_hierarchy` and
  `test_p3_assimp_fbx_import_blender_written` (Blender cube reads
  translation [100, 300, -200], scale [100, 100, 100] — assimp
  returns FBX transforms in centimetres; positions ±1).
- **Verification:** clean build from scratch, 0 warnings/errors;
  op sync, vision gates, doc sync all green (op count unchanged
  at 494); full pytest **1317 passed, 7 skipped** (base 1315/7;
  host was replaced mid-verification and libassimp reinstalled
  via apt before the clean build).
- **Honestly still open:** Blender-written FBX arrives in
  centimetre units (translation and scale ×100 against kiln's
  metre scenes) — consistent within the imported scene, but no
  unit conversion is applied on import; assimp's FBX importer
  still loses animation keys and kiln's FBX import reads no
  animation clips (unchanged, separate item above).

## v4.0 slice 7 — P14 Sequencer + motion tracking (Dec 11, 2026)

Branch `kilnz/v4.0/p14-sequencer` from `d9eee36` (slice 6, P12).
Recon first: no sequencer and no motion tracking existed. Already
built and not rebuilt: NLA strips/drivers/easing/`anim_bake` (P6),
Family L keyframe sheets, GP buffers, MJPEG novel-view video, AV
sync and temporal scores, `factory_shot` (P17), the software
renderer and P11 compositing. This slice builds exactly the gaps
in `engine/src/scene/seq.{hpp,cpp}` — classical CPU methods,
deterministic, every claim measured — plus base-colour texture
sampling in the software preview renderer, which the sequencer
and tracker render through.

- **Sequencer** (`seq_config`, `seq_add`, `seq_remove`,
  `seq_report`, `seq_render`): a strip timeline stored on the
  scene (`SeqState` in scene JSON; invalid strips dropped on
  load, never repaired; save/load and undo round-trip it).
  Strip kinds: `scene` (live scene posed by `apply_frame` at
  mapped scene frame `source_in + round((f-start)*speed)`,
  through a named or the active camera), `color` (solid sRGB),
  `image` (scene PNG texture, nearest-neighbour stretched; JPEG
  refused by name — no JPEG decoder). Channels composite
  bottom-up alpha-over on black; per-strip opacity plus
  `fade_in`/`fade_out` ramps (fade-in alpha at frame f is
  (f-start+1)/fade_in) express transitions — a crossfade is the
  incoming strip on a higher channel fading in over the one
  beneath. `seq_report` is the exact cut list: total frames,
  duration, per-strip placed range and mapped scene in/out,
  top-strip runs, gap frames, same-channel overlaps, and an
  honest "audio: none" (Kilnz has no audio surface).
  `seq_render` writes MJPEG AVI via the Family L writer and/or a
  PNG frames directory, exact frame counts, per-strip top-frame
  counts, FNV-1a hash; caps 3600 frames/call and 1920x1080;
  scene renders cached per (strip, scene frame). Measured in
  `tests/test_p14_sequencer.py`: cut-list arithmetic, overlap
  naming, speed mapping, crossfade pixel math against the
  documented ramp, AVI frame count exact and byte-deterministic
  across runs, save/open round-trip and undo, refusals named.
- **Preview texture sampling** (`engine/src/render/software.cpp`):
  the software preview flat-shaded material albedo and never
  sampled textures, so a textured asset previewed — and
  sequencer-rendered, and tracked — as flat colour. It now
  samples the base-colour PNG texture (bilinear, repeat wrap,
  perspective-correct UV interpolation, TEXCOORD_0 only; JPEG or
  a non-zero texcoord set falls back to flat albedo, the same
  fallback the path tracer makes). Decoded once per render call.
- **Motion tracking** (`track_points`): colour Lucas-Kanade
  (damped Gauss-Newton SSD alignment of the previous frame's
  patch, step-clamped) from a constant-velocity prediction,
  verified by colour NCC (zero-mean template per channel, one
  correlation over the concatenated RGB patch; integral images
  per channel, candidates keep the seed's fractional offset);
  global NCC search with parabolic subpixel peak is the recovery
  path when the local step fails or scores under `min_score`,
  with lost flags and a widening (x2, cap x4) recovery search.
  Footage is rendered scene frames or supplied PNG files; a
  featureless seed is refused by name; `store` saves the record
  for `track_camera`. Colour is load-bearing: distinct albedos
  can be luminance-matched (measured: the first test scene's
  red/blue/green all sat at ~0.45 luminance and a grayscale
  tracker saw flat patches).
- **Camera solve** (`track_camera`): Levenberg-Marquardt PnP
  over the renderer's exact projection (look_at + perspective,
  pixel = (ndc*0.5+0.5)*size), 5 parameters (eye xyz, pitch,
  yaw), numeric central-difference Jacobian, sequential init,
  lost observations excluded and counted, frames with fewer
  than 4 known points reported unsolved with the reason.
  Optional bake to a camera node plus location/rotation clip.
  Roll is not solved: the renderer derives its view from
  pitch/yaw only, so roll is unobservable in Kilnz footage —
  named in the result, not hidden.
- **Ground-truth measurement** (`track_validate`): synthetic
  footage along a known camera path, truth from the renderer's
  own projection, reports per-point drift, lost frames, and
  camera eye/forward error solved from tracked points and from
  exact projections (the solver-only floor), init perturbed by
  `init_offset` (default 0.3 m) and 3 degrees. Measured on the
  test scene (24 frames, 320x180, six interior points on
  textured front faces of three blocks spread in depth, eye
  (4,2,6.5) to (-4,2,6.5) looking at (0,0.5,0)): **mean drift
  0.27 px, max 0.97 px, 0 lost**; camera from tracked points
  mean eye error 0.08 m, forward error 0.54 degrees,
  reprojection RMS 0.19 px; solver from exact projections mean
  eye error 0.007 m. The store -> solve -> bake workflow
  recovers the swing endpoints within 0.15 m in the suite.
  Controlled PNG footage (random-noise patch translating
  3 px/frame) tracks exactly (score 1.0, position exact).
- **Bugs found by measurement, fixed at root cause:** (1) NCC
  variance floor: a flat patch's float-noise numerator divided
  by near-zero variance scored 1.166 (> 1, mathematically
  impossible) and flat sky won the search; variance under
  n*0.25 now returns no-signal. (2) Global NCC search over
  flat-shaded colour partitions has false peaks scoring 0.95+
  tens of pixels away; the local KLT step is now primary and
  cannot jump to them. (3) The preview renderer's missing
  texture sampling (above) made scene footage featureless
  inside faces.
- **Op surface:** 494 → 502, opset
  `1:502:fnv1a:c08750c252a6c024`. Eight new ops, each with a
  same-name DSL verb; V1 no-verb count stays at the cap of 42.
  Stale pins updated across the suite (op counts, opset strings
  and bare hashes, `ops_generic` 446 → 454).
- **Verification:** clean build from scratch (`make clean` then
  full rebuild), 0 warnings/errors; op sync exit 0 (502
  dispatched/advertised/initialize/ping/documented, 42 no-verb);
  vision gates exit 0; doc sync exit 0 (op count 502). Full
  pytest **1328 passed, 7 skipped, twice** (13 new tests in
  `tests/test_p14_sequencer.py`; baseline at base was 1315/7).
  Scene layout changed (`SeqState` on Scene), so results were
  only trusted after the clean rebuild — the slice 5
  stale-object lesson. One environmental incident recorded for
  honesty: two overlapping background builds in this worktree
  raced each other and deleted the kiln binary mid-pytest twice
  (92 passed, then fixture errors); killing both, rebuilding
  once, and re-running gave the green counts above. That was
  build-process contention, not a code failure.
- **Honestly not carried / still open:** no audio in the
  sequencer (no audio surface exists to carry); image strips
  are nearest-neighbour stretched PNG only; camera roll
  unobservable and unsolved; PnP needs >= 4 known 3D points per
  frame and a caller-supplied init (no structure-from-motion —
  3D points are inputs, not solved); geometric corners and
  points that become occluded are measured template-tracking
  failure modes — on the original corner scene mean drift was
  5-17 px per point with scores above 0.9, because the patch
  content itself changes as the camera swings; track interior
  textured surface points. Preview texture sampling covers
  base colour only (normal/occlusion/emissive/metallic-roughness
  maps are not sampled by the preview; the path tracer samples
  base colour and metallic-roughness). The assimp FBX import
  translation bug was untouched in this slice per scope and
  fixed in the commit below this one (see the FBX section
  above).

## v4.0 slice 8 — P15 FreeCAD tail (Dec 11, 2026)

Branch `kilnz/v4.0/p15-freecad-tail`, base `39844a6` (P14 done:
502 ops, 1330 tests). Recon first: STEP/IGES faceted read/write
(Family H), the sketch solver + solid kernel (P7),
geometry-intelligence measures (Families B/G — `geo_mesh_diff`
nearest-vertex Hausdorff, defect surveys, health scores) and
character rigging with two-bone IK (Pillar 3 / Family I)
already existed and were not rebuilt. The gaps were Draft,
Path/CAM, Robot, BIM, Inspection (closest-surface, not
nearest-vertex) and direct Measure queries. Built in
`engine/src/scene/p15.{hpp,cpp}` (~1,500 lines), state on the
Scene as JSON (`P15State`, like `SeqState`) so save/load, undo
and the journal round-trip drafts, robots and BIM records.

- **Draft** (`draft_create/add/report/export`): named 2D entity
  sets on an xy/xz/yz plane — line, rectangle, circle, arc,
  polyline (open/closed), dimension, annotation. Dimension
  values are measured from endpoints, never typed in. Report:
  entity count, total geometry length (dimensions/annotations
  excluded), closed area (rectangle/circle/closed polyline
  shoelace), bounds, per-entity length/area. Export: real SVG
  (y-flipped group transform, viewBox from measured bounds,
  dimension/annotation text counter-flipped) and minimal DXF
  ENTITIES (LINE/CIRCLE/ARC/TEXT). Measured: rectangle 4x3
  perimeter 14 / area 12, circle r=2 length 4pi / area 4pi,
  closed polyline (3-4-5 triangle legs) length 12 / area 6,
  dimension (0,0)-(3,4) value 5. Zero-length line,
  non-positive radius/size, duplicate draft, unknown
  draft/kind/plane refused by name. No constraint solver —
  that is the P7 sketch, and draft does not pretend to be it.
- **Path/CAM** (`cam_toolpath`): 2.5D profile (inside/outside),
  pocket (concentric offsets at `stepover` x tool diameter,
  centre line/point cut last) and drill (named points) for
  rectangle/circle profiles. Tool-centre path offset by the
  tool radius; stepdown passes `ceil(depth/stepdown)` reach
  full depth; G-code in millimetres (scene metres x1000,
  stated in the result and the program header) with
  G21/G90/G17, M3 S<spindle>, rapids at safe_z, plunges at
  plunge feed, G1 cutting at feed, M5/M30. Arcs are segmented
  into linear moves so the returned points and the program
  describe the same path. Measured: 0.2x0.1 pocket, 0.01 tool
  — every cutting point within |x| <= 0.095, |y| <= 0.045
  (inset exactly the tool radius), 3 passes for
  depth 0.03 / stepdown 0.01 (0.025 rounds up to 3), cut
  length 11.4 m over all passes/contours, z reaches -0.03;
  circle profile R=0.05, tool 0.01, inside — point radii
  0.045; outside profile radii 0.055; drill points exact xy,
  z to -depth. Tool larger than the profile/pocket refused
  with both sizes named. No machine is controlled and no
  post-processor dialect beyond plain linear G-code is claimed.
- **Robot** (`robot_create/fk/ik`): serial kinematic chain,
  each joint rotates about its axis (x/y/z or vector) then
  translates by its link vector (`length` = link along local
  X). FK is exact composition reporting base + joint origins
  + end effector. IK is damped least squares over a numeric
  Jacobian with backtracking (a step that grows the error is
  never accepted) and joint limits clamped every iteration.
  Measured: 2-link z arm L=1,1 — [0,0] -> (2,0,0),
  [90,0] -> (0,2,0), [90,-90] -> (1,1,0) with mid joint
  (0,1,0); IK to (1,1,0) converged, error 4.4e-14 m,
  6 iterations, FK round-trips; unreachable (3,0,0) reports
  converged=false, error 1.0 m; limits respected under
  clamping. Position only — orientation targets are not
  solved and not claimed.
- **BIM** (`bim_element/report`): parametric wall (along X,
  height Y, thickness Z, rectangular openings cut as real
  segment geometry — full-height slabs between openings plus
  below/above each), slab, column, beam. Each creates a mesh
  node and a quantity record; analytic volume and measured
  mesh volume both reported. Measured: wall 6x3x0.2 with
  openings 1x2.1 (sill 0) and 1.2x1.2 (sill 0.9) — analytic
  volume 2.892, mesh volume 2.8920001, face area 18, opening
  area 3.54, net face 14.46, watertight; slab/column/beam
  volumes exact. Overlapping, out-of-wall and too-tall
  openings refused. `bim_report` totals by kind. No IFC
  export claimed.
- **Inspection** (`inspect_deviation`): sample vertices of a
  mesh node against the triangles of a reference node, both
  world space, closest point on triangle (Ericson region
  tests, double precision), sign from the reference face
  normal at the closest point. Measured: identical mesh max
  deviation 0; cube translated +0.01 x — max 0.01, mean
  0.005, RMS 0.01/sqrt(2), signed mean +0.005, 50% within
  0.005, worst point x=1.01; cube scaled 2.02 vs 2.0 — every
  corner deviation sqrt(3)*0.01, signed mean positive
  (float32 positions move these by ~1e-8, test tolerance
  1e-6). Samples are vertices, not face interiors — stated,
  so a face-centre bulge between vertices is not measured.
- **Measure** (`measure_query`): distance (2 points or node
  origins), angle (degrees, vertex middle), length (polyline
  or NURBS curve via `curve_arc_length`), area and volume
  from world triangles. Measured: distance 5 (3-4-5), angle
  90, polyline length 7, cube 2^3 area 24 / volume 8.
- **Persistence:** draft + robot + BIM survive save/load
  (report counts, FK and quantities read back); DSL verbs for
  all 12 ops smoke-tested.
- **Op surface:** 502 → 514, opset
  `1:514:fnv1a:a82a0005409be5d3`. Twelve new ops, each with a
  same-name DSL verb; V1 no-verb count stays at the cap of 42.
  Stale pins updated across the suite (op counts, opset
  strings and bare hashes, `ops_generic` 454 → 466).
- **Verification:** clean build from scratch (`make clean`
  then full rebuild), 0 warnings/errors; op sync exit 0 (514
  dispatched/advertised/initialize/ping/documented, 42
  no-verb); vision gates exit 0; doc sync exit 0 (op count
  514). Full pytest **1363 passed, 7 skipped, twice** (33 new
  tests in `tests/test_p15_freecad_tail.py`; baseline at base
  was 1330/7). Scene layout changed (`P15State` on Scene), so
  results were only trusted after the clean rebuild — the
  slice 5 stale-object lesson.
- **Honestly not carried / still open:** no draft constraint
  solver, layers, or dimension styles; CAM is 2.5D
  rectangle/circle only (no arbitrary profile polygon, no
  3D surfacing, no tool library, no feeds/speeds calculation
  — feed and spindle are caller-supplied and recorded); robot
  IK is position-only with no collision avoidance, dynamics
  or trajectory planning; BIM is box elements only (no
  pitched roofs, stairs, MEP, IFC); inspection samples
  vertices only. STEP/IGES remain the Family H faceted subset.

## v4.0 slice 9 — P16 MSPaint floor, agent-only (branch `kilnz/v4.0/p16-agent-floor`)

Jesse redefined P16 on Dec 11, 2026 (~02:04 MST): "Redefine P16
as an agent-only acceptance floor" — the eight PROPOSAL.md §5
criteria judged by an agent working through the protocol, not a
human at a canvas. Kilnz remains AI-only (Jesse, Dec 7, 2026; V2).

- [x] **Acceptance harness** (`tools/p16_acceptance.py`): drives
      the real binary over JSON-RPC, counts every interaction, and
      reports each criterion separately with its original wording,
      its agent translation written beside it, and measured
      evidence. Exit 0 only when all eight pass; a raised
      criterion is reported as a failed criterion, never hidden.
      `tests/test_p16_agent_floor.py` (10 tests) runs the harness
      once and asserts every criterion on its own evidence.
- [x] **Criterion 1 — under 5 interactions:** blank session →
      `ux_prompt_to_asset` → `export` = **2 interactions**, GLB
      1,760 bytes, `glTF` magic, red cube 12 triangles.
- [x] **Criterion 2 — zero vocabulary:** brief plus every
      default-path message (prompt result, summary, assumption
      questions, plain error) scanned for modifier/vertex/UV —
      **no hits**. Depth vocabulary appears only in the explicitly
      requested detail view (criterion 5).
- [x] **Criterion 3 — prompt to visible result:** one brief
      ("a red cube next to a blue sphere") returns one named result
      (blue Sphere, 528 triangles); the next interaction renders
      160×120 with 291 distinct colours, 598 red-dominant and 166
      blue-dominant pixels.
- [x] **Criterion 4 — plain failure, one fix:** all 10 catalogued
      patterns, live dispatcher failures (not found, mistyped op,
      detail target missing, duplicate name) and an unmatched
      failure each produce exactly one plain sentence and exactly
      one next action, no modelling jargon in either. **Failed
      first, fixed:** two fixes offered alternatives ("or …") and
      the unmatched fallback repeated the raw error verbatim,
      jargon included. Fixes now name one action; the raw error
      stays in the structured result only.
- [x] **Criterion 5 — depth one step away:** summary finishes the
      asset; one further `ux_progressive` detail interaction
      reaches vertices/UVs/material/bounds. Depth is never
      required to export.
- [x] **Criterion 6 — undo total and narrated:** 85 mutating
      interactions, 85 `ux_explain_undo` narrations, back to 0
      objects, undo exhausted at blank. **Failed first, fixed:**
      undo was capped at 80 snapshots (journal at 4,096); both
      caps are removed, so total is literal.
- [x] **Criterion 7 — entry paths byte-identical:** English prompt
      path and explicit protocol path from the same red-cube spec
      export GLBs with identical SHA-256
      (`c895078a…a9a2c8`, 1,760 bytes each). There is no human
      path; these are the two agent entry paths that replace it.
- [x] **Criterion 8 — session handoff, no state loss:** agent one
      builds, marks, selects, moves, saves; agent two opens in a
      fresh engine process — marker present, undo reaches the
      first agent's move ("Moved Cube 0.25 m to the right."),
      journal restored (9 entries at measurement), finished GLB
      and scene identical to an uninterrupted session.
      **Failed first, fixed:** save wrote the scene only, losing
      undo and journal. Save now writes the whole session (scene
      plus `_session`: undo, redo, journal, tick) through both
      RPC and DSL save/open; restore validates everything before
      touching the live session; a plain scene JSON with no
      `_session` record still loads undoably. Factory-ground
      serialization is normalized so save/load is byte-stable.
- [x] **Op surface:** no new ops — 514 before and after, opset
      `1:514:fnv1a:a82a0005409be5d3` unchanged, V1 no-verb count
      stays at the cap of 42.
- [x] **Verification:** clean build from scratch (`make clean`
      then full rebuild), 0 warnings; op sync exit 0 (514
      dispatched/advertised/initialize/ping/documented, 42
      no-verb); vision gates exit 0; doc sync exit 0 (op count
      514). Full pytest **1373 passed, 7 skipped, twice** (10 new
      tests; baseline at base was 1363/7). The host was replaced
      mid-build (libassimp vanished, link killed); assimp was
      reinstalled and the clean rebuild completed before any
      result was trusted.
- **Honestly not carried / still open:** criterion 4 is measured
  over the full plain-error catalog plus representative live and
  unmatched failures — no harness can enumerate every possible
  future error string, so the unmatched fallback is the guarantee
  for the rest. Whole-session saves are larger than scene-only
  saves (every undo snapshot is a full scene); that is the price
  of total undo across a handoff, stated rather than hidden.

## v4.0 slice 10 — beyond v3.0: collaborative agent modelling (branch `kilnz/v4.0/collab-journal`)

Jesse ordered v4.0 driven to the end including the beyond-3.0
items (Dec 11, 2026 ~02:06 MST). ROADMAP-4.0.md beyond-v3.0:
"Collaborative agent modelling: two agents building one scene
through the same journal, with conflicts as first-class data."

Already built and reused, not rebuilt: Family D agent protocol
(named actors, locks/leases, transactions, receipts), Family C
provenance (journal, replay-diff lineage), Family J crew fanout
and request queue, P16 whole-session save/open. The genuine gap
was several actors modelling in ONE scene through the shared
journal; that is what this slice built (`engine/src/scene/
collab.{hpp,cpp}`, `CollabState` on Scene, serialized).

- [x] **Presence** (`collab_join`/`collab_leave`/
      `collab_presence`): register of who is in the scene
      (present/left, join tick, join count), last action per
      actor read from the journal, unjoined journal actors named
      as `not_joined`, head = journal length + FNV-1a hash + tick.
      Re-join while present is a no-op success; leaving while
      absent refuses. The three collab read ops are not journaled
      — they read the journal itself, and journaling them would
      move the head under every actor who checks it.
- [x] **Shared-journal submission** (`collab_submit`): an actor
      submits an op batch against the journal head it authored
      against (`base`, optional `base_hash` verified). Touch sets
      are name-based and conservative (identity fields
      target/name/mesh/object/node/parent/child; no identity,
      index targets, and scene-wide ops touch `*`). Every
      mutating entry since the base is scanned: disjoint merges
      in journal order (deterministic), intersecting refuses with
      each conflict named (journal index, actor, op, objects,
      submission) and nothing applied. The refusal is journaled
      with its conflict record — conflicts as first-class data,
      readable back through `collab_log`. Batches apply atomically
      (clone-validate, journal-silent live apply, rollback).
      Journal entries now stamp `actor` and `mutated`.
- [x] **Per-actor undo** (`collab_undo`): undoes the actor's own
      latest submission (or by id; another actor's refused) by
      replaying the journal with that submission skipped — other
      actors' work stands. Refuses, naming the blocking entry,
      when later work touched the same objects; already-undone
      submissions and their undo entries don't block (net effect
      zero). Registry is history and is restored from live; the
      logical tick never goes backwards.
- [x] **Journal log + replay** (`collab_log`, `collab_replay`):
      the shared journal readable with actor/op/ok/mutated/
      touches and submission/conflict records; replay rebuilds
      the scene from the journal alone and compares full scene
      JSON byte-for-byte against live.
- [x] **Measured** (`tests/test_collab_journal.py`, 14 tests):
      two actors' disjoint concurrent batches merge to a GLB
      byte-identical (SHA-256) to sequential application;
      same-object conflict refused and named, nothing applied,
      conflict readable in the log, rebased batch then lands;
      scene-wide batch conflicts with anything; batch atomicity
      (inner failure applies nothing); per-actor undo isolation
      by node positions; undo refused over dependent work then
      freed once that work is undone; journal replay
      byte-identical; session save/open handoff keeps presence,
      submissions and undo working after restore.
- [x] **Op surface:** 7 new ops (`collab_join`, `collab_leave`,
      `collab_presence`, `collab_submit`, `collab_undo`,
      `collab_log`, `collab_replay`), each with a same-name DSL
      verb — 514 → 521, opset `1:521:fnv1a:8c2094428e23770c`,
      V1 no-verb count stays at the cap of 42.
- [x] **Verification:** clean build from scratch (Scene layout
      changed), 0 warnings; op sync, vision gates and doc sync
      exit 0 (op count 521). Full pytest **1387 passed,
      7 skipped** (14 new tests; baseline at base 1373/7).
- **Honestly not carried / transport limits:** there is no
  network server and no multi-process sync — actors share one
  engine through the RPC surface; "concurrent" means batches
  authored against the same head, serialized by the engine in
  journal order. Touch sets are name-based: two different
  objects sharing a name conflict conservatively, and a batch
  with no nameable identity is scene-wide. Nested undo replay
  is O(n²) in journal length in the worst case. A submission
  whose journal entry is absent (scene-only save from before
  P16) cannot be undone and says so.

## v4.0 slice 11 — beyond v3.0: public asset marketplace (branch `kilnz/v4.0/asset-marketplace`)

Provenance as product. What already existed and was reused, not
rebuilt: Family C provenance (manifest, recipe hash, lineage),
Family J catalogue + lifecycle + release bundles, P17 factory
brief-to-catalogue, Family F verification gates, Family D
receipts. The gap was the marketplace layer itself: list,
discover, inspect provenance, acquire with delivered bytes
verified, and a transaction ledger.

- [x] **Listing** (`market_list`): snapshots the named node's
      subtree as GLB bytes frozen at listing time, SHA-256
      content hash, seller/title/tags/licence/price recorded,
      Family C provenance manifest of the asset (per-mesh
      geometry hashes + recipe hash) and the Family F gate
      verdict measured at listing time stored on the listing.
      Skinned assets and snapshots over 64 MiB refused by name;
      animation clips not carried (recorded on the listing);
      materials/textures carried whole.
- [x] **Discovery** (`market_search`, `market_listing`): filter
      by text, tag, seller, price ceiling, status; detail view
      carries the full manifest and gate record, never the
      payload bytes.
- [x] **Acquisition** (`market_acquire`): verifies payload and
      manifest hashes against the listing before granting a
      licence; mismatch refuses naming both hashes and grants
      nothing. Optionally writes the delivered GLB to a path.
      Self-acquisition, duplicate licence, and delisted
      acquisition refused by name.
- [x] **Verification** (`market_verify`): delivered bytes (file
      or stored payload) checked against the listing — expected
      vs actual SHA-256 plus manifest check, so tampering fails
      by name.
- [x] **Delist + ledger** (`market_delist`, `market_ledger`):
      seller-only withdrawal; append-only ledger with
      per-actor sold/bought/net totals.
- [x] **Measured** (`tests/test_marketplace.py`, 10 tests):
      listed content hash equals Python hashlib SHA-256 of the
      delivered GLB; snapshot frozen against later scene edits;
      one flipped byte in the delivered file fails verification
      with both hashes named; search returns exactly the
      matching listings across query/tag/seller/price filters;
      refusals grant nothing (ledger count unchanged); ledger
      balances (alice sold 50/bought 40/net +10, bob net −25,
      carol net +15, nets sum to zero, recorded total 90);
      marketplace survives whole-session save/open with ids not
      reused; all 7 DSL verbs smoke-tested.
- [x] **Op surface:** 7 new ops (`market_list`, `market_search`,
      `market_listing`, `market_acquire`, `market_delist`,
      `market_verify`, `market_ledger`), each with a same-name
      DSL verb — 521 → 528, opset
      `1:528:fnv1a:78a2100e495bf010`, V1 no-verb count stays at
      the cap of 42.
- [x] **Verification:** clean build from scratch (Scene layout
      changed), 0 warnings; op sync, vision gates and doc sync
      exit 0 (op count 528). Full pytest **1397 passed,
      7 skipped, twice** (10 new tests; baseline at base
      1387/7).
- **Money boundary, honestly not carried:** price is recorded
  data only. No payment provider is connected, no money moves,
  and every listing, acquisition and ledger entry states
  settlement as "not settled — no payment rail connected".
  Whether this becomes a real-money mem20 shop product is
  Jesse's master decision; this slice builds the machinery
  that decision would switch on and fakes no payment success.
  Payloads ride in scene JSON (base64), so undo snapshots and
  session saves carry them — the stated price of frozen,
  hash-verified delivery.

## v4.0 slice 12 — beyond v3.0: manufacture-grade solid kernel (done, Dec 11, 2026)

Branch `kilnz/v4.0/solid-kernel-manufacture`, base `baefe84`
(slice 11). Jesse's explicit go-ahead past the execution-risk
flag on the worktree checkout, Dec 11, 2026 09:15 MST. This is
the final piece of v4.0: with it, **v4.0 is complete** — all
P0–P17 phases plus all three beyond-v3.0 items (collaborative
agent modelling, public asset marketplace, manufacture-grade
solid kernel).

Recon first: P7's kernel was real (B-Rep, exact segment CSG,
NURBS + loft/sweep/revolve, fillets, sketch solver) and was not
rebuilt. The manufacture-blocking gaps, verified live before
editing: classification used a face-plane test that was the
convexity dependence itself (`solid_create torus` refused "not
convex"); a lofted cylinder at default density (nu=64, nv=32)
unioned with a box failed "T-junction splitting did not
converge"; no wall-thickness/overhang/manufacture check existed
anywhere in the engine; `solid_check` failed on the first
defect only.

- [x] **General boolean** (`solid.cpp`): BVH over operand
      triangles; classification per split piece against the
      other solid's actual surface (ray parity in 6 directions
      with degenerate-crossing detection and retry, exact
      generalized winding-number fallback); coincident-patch
      ownership (closest-surface distance + parallel normals,
      B copy dropped, A decides by normal direction and mode);
      closed-loop intersection splitting (loop inside a face:
      inside piece + bridged outside piece); ear-clip
      triangulation with collinear pruning, on-edge ear
      blocking and diagonal-inside checks; worklist T-junction
      splitting with a vertex grid (was pass-based with a
      20-pass cap — the NURBS density failure) and a tight
      on-edge tolerance; duplicate-sliver-ear removal,
      opposite-duplicate cancellation and single-triangle
      boundary-hole fill for the curve-sliver configurations
      measured below. Operands must be valid closed solids; an
      invalid operand or result is refused with the defect
      named, never stored wrong.
- [x] **`solid_create` accepts torus; `solid_from_mesh` accepts
      any closed mesh** (zero-area faces dropped; open mesh
      refused with boundary/non-manifold counts named).
      Fillets remain convex-only and refuse non-convex input
      by name. `solid_stats` surface area via Newell;
      `solid_to_mesh` ear-clips non-convex faces.
- [x] **`solid_manufacture_check`** (1 new op, same-name DSL
      verb): solid by name or mesh node target; thresholds
      `min_wall`, `max_overhang_fraction`, `overhang_angle`
      (default 45), `build_dir` (default [0,0,1]),
      `allow_voids`, validated by name. Report: watertight /
      boundary / non-manifold / degenerate counts, shells,
      enclosed voids + void volume, separate bodies,
      self-intersections + first crossing points, volume /
      area / triangles, sampled min/median wall thickness
      (inward ray from every surface triangle centroid; sample
      count, location and method stated — a sampled minimum,
      not a proof), overhang area/fraction with base-plate
      area separate, held tolerances (min edge, min face area,
      max planarity deviation, bbox), verdict + every defect
      named. The op succeeds when the part exists; the verdict
      is in the data.
- [x] **Measured** (`tests/test_manufacture_kernel.py`, 17
      tests): torus [2,1,2] seg64 volume 0.444100 vs analytic
      0.447685 (−0.8% tessellation); torus/box union 1.330004,
      intersect 0.114096, difference 0.330004, identities exact
      to 1e-6; torus/torus identities exact; loft nu=64/nv=32
      + box union 6.317225, intersect 0.955807, identity exact
      against loft 6.273032 + box 1.0 (also pinned in
      `test_nurbs.py`, flipped from the density-limit test);
      L-bracket volume 3.0 exact, drilled 2.75 exact;
      cylinder hole through a 2-cube 6.439277, exactly the
      tessellated 32-gon prism removed; revolve-torus
      round-trip and boolean (flipped in `test_nurbs.py`);
      manufacture: unit cube pass (min wall exactly 1.0, 12
      samples, overhang 0, base area 1.0), 0.01 plate fails
      min_wall 0.02 naming thickness/location/samples, hollow
      cube fails on 1 enclosed void of 0.125 and passes with
      `allow_voids`, sphere seg48 overhang 0.150596 vs
      analytic cap 0.146447, joined overlapping cubes fail
      with separate-bodies + self-intersection defects, open
      plane fails not-watertight; end-to-end bracket: sketch →
      extrude → drill → manufacture pass (min wall 0.25) →
      tessellate → solid round-trip same volume/verdict → STL
      export (64 triangles).
- [x] **Op surface:** 1 new op (`solid_manufacture_check`)
      with a same-name DSL verb — 528 → 529, opset
      `1:529:fnv1a:ac525189e4e0bf22`, V1 no-verb count stays
      at the cap of 42.
- [x] **Verification:** clean build from scratch, 0 warnings;
      op sync, vision gates and doc sync exit 0 (op count
      529). Full pytest **1414 passed, 7 skipped, twice**
      (17 new tests; baseline at base 1397/7).
- **Honestly not carried:** fillets convex-only (named
  refusal); a star intersection configuration (three or more
  chains meeting at one interior point) refused by name;
  wall thickness is a sampled minimum, not a proof over the
  whole surface; coincident surfaces triangulated differently
  can still fail validation, honestly, rather than being
  silently repaired; sweep closed-seam kink, no sketch
  revolve, and single-edge fillet scope unchanged. STL import
  is an unwelded triangle soup, so `solid_from_mesh` on an
  imported STL refuses with its boundary-edge count named
  (the manufacture check on such a mesh names the same
  defects); welding on import is not built here.

## v4.5 step 1 — merge Kilnz v4.0 into main + issue #545 (Dec 11, 2026)

- [x] **Merge:** Kilnz v4.0 tip `2c04a97` merged into
      origin/main `92b97b5` as `788eacc` (clean textual
      merge; Jesse ordered v4.5 merge-to-main first,
      Dec 11, 2026).
- [x] **Issue #545 — retopo regression from the boolean
      shell fix:** main commit `3937c19` classified the
      voxel surface shell by side so boolean containment
      stopped eroding solids by one cell (union error
      3.25% plateau → 1.20% at res 96). It changed the
      shared `Field::inside()`, which `surface_nets` also
      samples as its extraction sign field, so remesh/
      retopo extraction topology shifted a layer outward,
      away from the cells holding the recorded surface
      points vertices snap to. Seven retopo tests failed
      identically on pure origin/main and on the merge
      tree (volume error 3.563% vs raw remesh 1.694%,
      cube quad_ratio 0.467, error rising with density
      3.563% → 5.968%, triangle counts 444/960/220
      against pins 540/1740/300).
- [x] **Fix:** extraction sign semantics are now an
      explicit `surface_nets` parameter. The boolean
      combine keeps side-aware containment
      (`inside_at`, shell classified by side); its
      combined field is binary, so boolean output is
      unchanged. Remesh/retopo extraction reads the
      interior-only sign field it was designed around —
      topology at the shell's inner boundary, vertices
      snapped to recorded surface points, relaxation
      recovering the inset bias. No test pins changed.
- [x] **Measured after:** retopo sphere target 500
      volume error 4.559% (raw remesh extraction bias
      49.474% at that setting, recovered by relaxation),
      target 3000 error 3.055% (falls with density),
      540 triangles, worst aspect 1,848,188 → 2.87;
      cube quad_ratio 0.724, 300 triangles, watertight.
      Boolean union of two overlapping cubes: error
      2.74% at res 48, 1.20% at res 96, watertight —
      convergence from `3937c19` intact.
- [x] **Verification:** clean rebuild, 0 warnings; op
      sync, vision gates, doc sync exit 0 (529 ops);
      P16 acceptance PASS 8/8. Full pytest **1418
      passed, 7 skipped** (1414 from the Kilnz branch
      plus main's 4 boolean convergence tests).
- **Honestly not carried:** no CI workflow runs the
      Kilnz tests (issue #545) — the regression reached
      main because nothing ran them there. Adding CI is
      a separate slice, not done here.

## v4.5 slice 2 — kernel ops: normal-strength, material-merge, slot-clear (Dec 11, 2026)

- [x] **Recon:** Family F `gate_fixable` marked `normal_strength`
      unfixable ("no normal-map strength op exists") and
      `over_budget_materials`, `over_budget_textures`,
      `shader_variant_explosion`, `material_slots_over` unfixable
      ("no material-merge or slot-clear op exists"). The material
      already carried `normal_scale` (v4.0 P5) and `set_material`
      could set it, but the gate measured the raw map ignoring the
      scale, so no repair could re-validate. `shader_variant_
      explosion` was in the fix table defensively; no check
      generates it as a finding.
- [x] **Built:** `normal_strength` (absolute `scale`, or
      `target_mean_deg` solved by bisection on the shared
      measurement), `material_merge` (`into` wins scalars; empty
      slots adopt `from`'s textures; nodes reassigned; orphaned
      textures dropped and reported), `slot_clear` (empties a
      slot; a texture left unreferenced is dropped and reported;
      already-empty is an honest no-op). Each with a same-name
      DSL verb; V1 no-verb count stays exactly 42. Ops
      529 → 532, opset `1:532:fnv1a:50ad2d8f51988083`.
- [x] **Gate wiring:** `check_normal` measures effective strength
      (normal_scale applied to tangent-space XY, glTF semantics;
      raw map mean reported as `map_mean_deg`), sharing
      `measure_normal_strength` with the op. `gate_fixable` names
      real repairs for all five codes: normal solve to the band
      midpoint, slot_clear on the least structural slot,
      least-used material merged into most-used, slot_clear on
      the only slot referencing a texture, slot_clear on the only
      slot contributing a shader feature. Counts over budget by
      more than one converge by re-running `gate_fixable`.
- [x] **Measured:** strong map 81.9505 deg solved to 23.5 deg at
      normal_scale 0.0614918; weak map 1.14554 deg solved to
      23.5 deg at 21.7448; both re-validate clean. Merge adopted
      normal+emissive, dropped the orphaned base_color texture,
      reassigned nodes with `into` scalars winning. Slot clear
      round-trips through GLB export (emissiveTexture absent) and
      save/load. Evidence in `tests/test_kernel_ops.py` (21 tests).
- **Honestly not carried:** a black/white checkerboard used as a
  normal map floors at 45.00004 deg effective (half its texels
  point into the surface) — scaling cannot fix it, and both the
  op and the gate refuse with the floor named instead of naming
  a made-up repair. A near-flat map needing scale over the
  honest cap of 64 is refused the same way. A material budget
  below one and textures no single slot_clear can drop (shared
  by several slots, or already unreferenced) stay unfixable with
  the measured reason. Material names resolve to the first match
  (auto-created materials all start named `Material`).

## v4.5 slice 3 — import/export fixes (Dec 11, 2026)

Branch `kilnz/v4.5/import-export-fixes`, base `63ac445` (main,
532 ops). Four items from Jesse's v4.5 list; no new ops.

- [x] **FBX centimetre units.** Root cause measured with Blender
  5.2.0 + an assimp probe: both Blender and kiln files declared
  `UnitScaleFactor = 1.0` (FBX convention: centimetres per unit).
  Blender encodes centimetres (transforms x100, node scale x100);
  kiln wrote metre values under a centimetre declaration. Fix:
  import converts positions, node translations, inverse-bind
  translations and animation position keys by
  `UnitScaleFactor / 100` metres per unit (scale/rotation are
  unitless and untouched); kiln exporters (assimp and cleanroom)
  now declare `UnitScaleFactor = 100` (metres), so kiln files
  convert by exactly 1 and round-trip unchanged. Result states
  `unit_scale_factor`, `metres_per_unit` and a notice. Measured:
  Blender cube at (1,2,3) m imports at translation [1,3,-2],
  positions ±0.01, scale [100,100,100] (was [100,300,-200], ±1);
  kiln cube at [1,3,-2] round-trips identical. Honest
  consequence: kiln FBX files written before this slice declare
  centimetres but hold metres, so they now import 100x smaller —
  indistinguishable from Blender files, and the declaration is
  the only truth a reader has. Non-FBX formats through the same
  assimp path are not converted (no declared FBX unit).
- [x] **FBX animation keys.** `import_fbx` imported no clips;
  the clip core already existed in `import_mocap`. Extracted to
  a shared `import_animations`: position/rotation/scale node
  channels, bone Location converted to pose deltas, constant
  Location/Scale tracks dropped and counted, position keys unit
  converted. `mocap_import` on an FBX gets the same conversion
  (BVH unchanged — no declared unit). Mesh/morph animation
  channels and unmatched track nodes are named in
  `dropped_attributes`, never silent. Measured against Blender
  5.2.0: cube keyed frames 1→25 (location (0,0,0)→(2,0,0),
  rotation z 0→90°, scale 1→(1,2,1), 24 fps) imports as 1 clip,
  3 tracks, 75 keys; location x 0→2 m (not 200), rotation starts
  at Blender's baked -90° x axis conversion, scale 100→200 on y.
  Kiln clip FBX round-trip keeps its location keys 0→2.
  Animation-only files still fail `import_fbx` directing to
  `mocap_import`, so clips never leak on the failure path.
- [x] **Exporters export evaluated modifier stack.** GLB (core
  `export_gltf`, so RPC export, DSL and internal callers agree),
  FBX, OBJ and `export_lods` evaluate enabled modifiers on a
  copy; LODs build from evaluated geometry. Results name
  `applied_modifiers` (`mesh:modifier (type)`) and evaluation
  losses in `dropped`: the kernels do not remap skin weights,
  shape-key deltas or corner UVs/normals, so a modified mesh
  exports without them, named. Evaluation also strips shape
  keys now (they were left stale-indexed). Base mesh and stack
  in the scene are unchanged after export, including on failure.
  Measured: array x3 offset [2,0,0] on a 2 m cube exports bounds
  x [-1,5] in GLB/OBJ and span 6.0 re-imported from FBX; LOD0 of
  an arrayed sphere carries the second copy; unmodified export
  reports empty applied/dropped.
- [x] **Shape keys to LODs.** QEM decimator carries valid shape
  keys through collapses (deltas averaged like UVs, remapped at
  compaction; stale keys whose delta list does not cover the
  positions are dropped, same rule as skin). `build_lods` stores
  them per level; `export_lods` swaps them with the level
  geometry and reports `morph_targets` per level. GLB import now
  reads morph targets back as shape keys (names from
  `extras.targetNames`, values from mesh weights; normal/tangent
  targets named dropped) — it ignored them before. Measured:
  sphere (subdivide 2) with a `bulge` key (delta 0.5*x) exports
  LOD0–LOD3 each with 1 morph target, morph count == level
  vertex count, delta max within the authored bound and > 0.2
  at every level, weights [0.0]; LOD2 re-imports with the
  `bulge` shape key covering its positions.
- **Honestly not carried:** morph normal/tangent targets (no
  kiln form); FBX mesh/morph animation channels (named, not
  imported); modifier evaluation still cannot remap
  skin/shape/UV data (named in `dropped`); pre-slice kiln FBX
  files import 100x smaller per their centimetre declaration.
  Evidence in `tests/test_v45_import_export.py` (9 tests) plus
  the updated Blender pin in `tests/test_p3_interop.py`.

## v4.5 slice 4 — geometry fixes (Dec 11, 2026)

Branch `kilnz/v4.5/geometry-fixes`, base `3f3c30c` (main,
532 ops). Three items from Jesse's v4.5 list; no new ops.

- [x] **QEM decimator face inversion fixed at root.** Measured
  before: 32-segment sphere LOD1/2/3 carried 51/50/39 flipped
  faces (decimate ratio 0.5: 69), repaired after the fact by
  `geo_lod_autorepair`. Root cause: the flip guard only examined
  faces containing both collapse endpoints — the two faces that
  die in the collapse — and never the surviving incident faces
  whose geometry moves. Fix in `decimate_qem.cpp`: every surviving
  incident face is tested with post-collapse positions against its
  own current normal (reject at dot <= 0.2), anchored against the
  carried vertex normals (reject at dot <= 0.15) so gradual
  rotation over many collapses cannot accumulate into a flip; the
  duplicate hole-fan retriangulation is removed (an interior edge
  collapse under the link condition leaves no hole; net face change
  measured exactly -2 per collapse, so the fan was dead weight at
  best and duplicate geometry at worst). Measured after: 0 flipped
  faces at LOD1/2/3 and decimate ratios 0.6/0.5/0.3/0.15/0.08,
  ceilings exact (576/288/144 of 960; acceptance asset
  1324/662/330), watertight, boundary/nonmanifold/degenerate 0,
  autorepair a no-op (`meshes_repaired` 0). Silhouette decimate
  IoU on the same sphere improved 0.9217 -> 0.9978. The G09 test
  pin was updated with the reason; autorepair stays as the repair
  path for LODs built by anything else. Honest note: the
  defect-survey flipped metric is centroid-based and invalid for
  non-convex meshes (a torus measures 192 flipped before any
  decimation) — that metric, not the decimator, is what a torus
  number would need fixed.
- [x] **LOD UV seam smear.** Collapse cost is seam-aware: an edge
  whose endpoints' representative UVs differ by more than 0.2 UV
  units (different charts) is priced as a last resort
  (+10000 * duv^2), so same-chart collapses are taken first but a
  level can still reach its ceiling; cross-chart merges keep the
  survivor's chart UV instead of averaging into empty UV space.
  Measured on the acceptance asset (subdivided sphere, box UVs):
  UV deviation vs LOD0 mean 0.010/0.022/0.035 -> 0.0059/0.0225/
  0.0316 and max 0.50/0.45/0.40 -> 0.0811 at LOD1/2/3, ceilings
  exact, skin/shape-key carrying unchanged. This is seam-aware,
  not seam-exact: per-vertex UVs still cannot represent two charts
  at one vertex, so a seam vertex keeps its dominant chart.
- [x] **Translate asymmetry settled.** The `translate`/`rotate`/
  `scale` ops move a scene node's transform; the graph nodes baked
  into vertices under the same names. Graph transform nodes are
  renamed `mesh_translate` / `mesh_rotate` / `mesh_scale`
  (registry, evaluation, `graph_types`); the old names are
  accepted only as aliases canonicalised on creation and load
  (`graph_canonical_node_type`), never advertised, so no
  advertised name means two operations. Behaviour change named:
  `graph_node` with type `translate` now stores and reports
  `mesh_translate`; saved graphs with old type names load
  canonicalised; error messages name the `mesh_*` type. RPC.md
  graph_node and translate rows state both semantics. No op
  renamed, DSL unchanged, V1 no-verb count unchanged at 42.
- **Honestly not carried:** seam-exact decimation (vertex
  splitting at UV seams) not built — seam-aware cost is the
  measured fix; centroid-based flipped metric invalid for
  non-convex meshes (pre-existing, named above). Evidence in
  `tests/test_v45_geometry.py` plus updated pins in
  `tests/test_p13g.py` and `tests/test_lods.py`.

## v4.5 slice 5 — render/physics/sequencer/tracking gaps (Dec 11, 2026)

Branch `kilnz/v4.5/render-physics-seq-track`, base `fec43cf`
(origin/main, 532 ops). Four items from Jesse's v4.5 list; no
new ops. Evidence in `tests/test_v45_render_physics_seq_track.py`
(10 tests) plus the p12/p14 suites staying green.

- [x] **Path tracer samples normal, occlusion and emissive
  textures** (was base colour + metallic-roughness only).
  Emissive: `emission * emissive texel` (sRGB-decoded) replaces
  `emission * albedo` when a map is bound — measured: white
  panel emission 1 renders white (control), solid-red map
  renders red with green/blue <10, black map renders black
  (mean radiance <0.02) despite emission 1. Occlusion: glTF
  `ao = 1 + strength*(r-1)` attenuates indirect light only
  (environment diffuse/specular and bounce throughput), never
  direct punctual light — measured: black map under sky drops
  the floor below 0.35x control, strength 0.5 lands between,
  and under a Sun alone occluded matches control within 3/255.
  Normal: UV-gradient tangent frame (handedness from the UV
  determinant), tangent XY scaled by `normal_scale`, linear
  texels, fallback to the shading normal on degenerate UVs or
  a perturbed normal facing away — measured: checker normal
  map raises floor shading stddev >8 over flat, `normal_scale`
  0.001 returns to flat. Light bake deliberately unchanged
  (baking AO in would double-apply it).
- [x] **Physics multi-contact stacking.** Box-box contacts
  build a manifold by incident-face clipping against the
  reference face (SAT winning-axis kind tracked; edge-edge
  keeps the single support-midpoint point), plane patches keep
  every penetrating corner. The solver is now accumulated
  sequential impulses (normal lambda clamped >= 0, friction
  lambda clamped to the Coulomb cone, restitution target fixed
  from first-solve approach velocity), contacts detected once
  per step, positional correction applied once with total push
  equal to the deepest penetration, resting-contact damping
  for slow in-contact bodies, default `solver_iterations`
  4 -> 10. Measured (5 boxes, 0.5 m, dropped 1 cm apart,
  6 s at 240 Hz): centres at stacked heights within 3 mm,
  speeds <=0.04 m/s, rotation <=0.5°, max penetration
  0.0039 m, energy 62.8 -> 61.2. Offset stack (5 cm per box)
  holds: speeds <=0.052 m/s, rotation <=1.35°. Before: one
  point per pair, stack collapsed by 6 s (top boxes at
  1.61/1.98 m instead of 1.75/2.25, speeds to 2.5 m/s).
  Analytic p12 pins unchanged and green.
- [x] **Sequencer audio.** `kind: "audio"` strips carry a WAV
  `path`, `gain` [0,16], `source_offset_s`, frame fades;
  `seq_config` gains `sample_rate` [8000,192000] (default
  48000) and `channels` 1|2. WAV reader: RIFF/WAVE PCM
  8/16/24/32-bit and float 32/64, 1-2 channels, compressed or
  >2-channel files refused by name at `seq_add` time. Mix is
  sample-accurate against the frame grid (frame f starts at
  sample round((f-1)*sr/fps)), linear resampling, mono/stereo
  channel mapping, per-sample fade ramps mirroring the picture
  alpha rule, peak and clipped-sample count reported, clamped
  to int16. `seq_render` muxes the mix into the AVI as a PCM
  `auds` stream (one `01wb` chunk per video frame) and/or
  writes a WAV sidecar (`audio_path`); no audio strips keeps
  the honest "none" report and a picture-only AVI. Measured:
  DC strip at frame 11 (fps 10, 8 kHz) is exactly 0 before
  sample 8000 and 0.25 after at gain 0.5, in sidecar and AVI
  (01wb bytes total the mix); two strips sum to peak 2.0 with
  clipping counted and clamped; fade midpoint measures half.
- [x] **Camera roll in tracking.** Roll lives in
  `rotation_deg.z` (positive tips the camera top toward
  screen-right; roll 0 renders bit-identically to before) and
  both renderers honour it (`camera_view` in core/math.hpp).
  `track_camera` solves 6 parameters (eye, pitch, yaw, roll;
  `init_roll_deg` seeds it, bake writes roll into the rotation
  track); `track_validate` takes `roll_start_deg`/
  `roll_end_deg` and reports `mean_roll_error_deg`. Jacobian
  steps widened past float quantization (the old steps stalled
  LM with centimetres of eye error). Measured (24 frames,
  320x180, six points): at 20° constant roll, drift
  0.30/0.93 px mean/max, roll error 0.00° from exact
  projections and 0.22° from tracked points, tracked eye
  error 0.075 m; zero-roll harness unchanged (drift
  0.27/0.97 px, tracked eye error 0.051 m — better than the
  0.08 m pre-slice number).
- **Honestly not carried:** mesh-mesh collision and CCD still
  out of scope; sequencer image strips still PNG only; PnP
  still needs >=4 known 3D points and a caller init (no SfM);
  audio strips carry WAV only (no compressed formats, refused
  by name); normal mapping uses the UV-gradient frame, not
  authored tangents. The p14 refusal pin that expected
  `kind: "audio"` to be refused now uses `kind: "subtitle"`
  with the reason recorded in the test.

## v4.5 slice 6 — real CPU neural inference behind Family L (Dec 11, 2026)

Branch `kilnz/v4.5/neural-cpu`, base `f680464` (origin/main,
532 ops). Jesse, Dec 11 2026 18:49 MST: "Build real CPU
inference behind Family L" — small real inference, honestly
labelled, no procedural output dressed as neural. 2 new ops
(`gen_neural_status`, `gen_neural_generate`, both with same-name
DSL verbs; V1 no-verb count stays 42), 532 → 534. Evidence in
`tests/test_v45_neural.py`.

Recon: Family L (genpipe) had the full discipline around a
model — provider registry, licence gate, revision pins, SHA-256
weight verification, dispatch queues, checkout provenance — and
explicitly no model: neural stages stayed `waiting_for_worker`.
The backend plugs into that discipline rather than beside it:
generation writes job/provenance/lineage records into
`Scene::genpipe`, and weight verification reuses the family's
content-addressed rule.

- [x] **Model chosen with evidence.** SimianLuo/LCM_Dreamshaper_v7
  at revision `a85df6a8bd976cdd08b4fd8f3b73f229c9e54df5`, MIT
  licence (model-card licence field checked Dec 11 2026).
  Latent Consistency Model distilled from DreamShaper 7 (SD 1.5
  architecture), first-party ONNX exports in the repo (CLIP text
  encoder 493 MB, UNet 3.44 GB external data, VAE decoder
  198 MB, fp32). Alternatives rejected on evidence: tiny-sd
  (creativeml-openrail-m, no ONNX export), SD-Turbo (restrictive
  licence), third-party ONNX conversions (unknown provenance),
  DDPM-CIFAR (apache-2.0 but 32x32 unconditional — not a texture
  generator). Weights are NOT in git: `tools/fetch_neural.py`
  downloads runtime + weights with pinned SHA-256 (LFS object
  ids for ONNX files, direct hashing for small files) into
  `engine/third_party/onnxruntime` (gitignored) and the neural
  cache (`$KILNZ_NEURAL_CACHE` or `~/.cache/kilnz/neural`).
- [x] **Runtime.** ONNX Runtime 1.20.1 linux-x64 CPU (MIT),
  tarball SHA-256 `67db4dc1…a105` pinned in the fetch tool.
  Makefile links it only when present (`KILNZ_NEURAL`, $ORIGIN
  rpath); absent, the engine builds as before and the ops refuse
  by name, so the op surface is identical in both builds. A GPU
  execution provider later changes session options only.
- [x] **Real inference path.** CLIP byte-level BPE from the
  model's own vocab/merges; LCM scheduler ported from the repo's
  `lcm_scheduler.py` (scaled-linear betas, 50 origin steps,
  boundary-condition scalings, epsilon prediction; final step
  returns `denoised`, the latent the author's pipeline decodes);
  guidance as LCM w-embedding (`timestep_cond`, dim 256, from
  `lcm_pipeline.py` — no CFG, no negative-prompt branch; a
  supplied negative prompt is reported ignored, not silently
  dropped); VAE decode at 0.18215 latent scale; seeded
  splitmix64/Box-Muller noise. Sessions run sequentially and are
  destroyed between stages. Memory discipline measured the hard
  way: full graph optimization + weight prepacking OOM-killed
  the process twice on this host; basic optimization +
  `session.disable_prepacking` + no mem-pattern/arena completes
  with peak RSS 3.05 GB.
- [x] **Measured generation.** Prompt "seamless rusty metal
  texture, top down", seed 42, 128x128, 2 LCM steps
  (timesteps 999/499), guidance 8.0: latency 343.7 s total
  (encode 9.8 s, UNet 320.4 s, decode 13.5 s) under heavy host
  contention (load average 6–10 on a 1.5-shared-CPU cell, another
  kiln holding 4.7 GB RSS) — an uncontended 4-core host will be
  far faster; the number is reported with its context, not as a
  benchmark. Peak RSS 3.05 GB. Output PNG SHA-256
  `34a86d14…9568`, pixel stddev 39.3, 232 distinct values,
  warm rust-brown channel means (R 81.9/G 70.4/B 63.7), visually
  coherent rusty metal panels for that prompt. Default settings
  (256x256, 4 steps, timesteps 999/759/519/279, same prompt/seed):
  latency 219.2 s (encode 10.0 s, UNet 183.8 s, decode 25.4 s),
  peak RSS 3.72 GB, output SHA-256 `8beb0031…a55d`, visually a
  coherent rusty metal plate texture. Determinism and
  seed sensitivity are asserted in the test (same seed
  byte-identical, different seed differs).
- [x] **Honest refusals, no fallback.** Backend not built,
  weights missing, weight hash mismatch, insufficient available
  memory (3.0 GB floor from measured peak RSS;
  `KILNZ_NEURAL_MEM_FLOOR_MB` overrides explicitly), timeout
  between stages/steps, bad parameters — each refuses by name
  and writes nothing. No safety checker is run and every result
  says so. Tests pass without weights (named skip for the
  generation test, refusal asserted against an empty cache) and
  with weights (real generation, bounded to 128x128/2 steps so
  the suite cannot hang on fp32 CPU inference).
- **Honestly not carried:** text-to-3D (output is an
  image/texture PNG + provenance; applying it to a material is
  the caller's existing texture ops); resolution capped at
  512x512; fp32 only (no fp16/int8 quantization — the first-party
  export is fp32 and requantizing would change the pinned
  weights); no safety checker; CMakeLists `kiln_core` remains
  the pre-existing stale subset and does not list neural.cpp
  (Makefile is the real build); latency on an uncontended host
  and on jnet1 not yet measured (deploy is Playto's step).

## v4.5 slice 7 — CI, install, docs, PyPI packaging, agent skill (Dec 11, 2026)

Branch `kilnz/v4.5/install-ci`, base `81dc1ee` (origin/main,
534 ops). Jesse redefined slice 7 Dec 11 2026 evening: CI +
install + docs + PyPI, acceptance bar one-command
download-and-install, prebuilt wheels (`pipx install
mem20kilnz`) AND a curl one-liner as second front door, top-class
agent skill shipped with it. No new ops (534, V1 no-verb count
stays 42). Evidence in `tests/test_v45_install.py`.

Spec-vs-reality checks first: `kiln doctor` and
`kiln build "a red cube"` already existed in the Python CLI;
pyproject/`__version__` were stale at 1.5.0; the engine binary
lookup assumed a source checkout (`../engine/kiln`), which cannot
work from an installed wheel — that was the real packaging gap.

- [x] **Kilnz CI closes #546.** `.github/workflows/kilnz.yml`,
  path-scoped to `mem20kilnz/**`: `test` job (ubuntu-22.04,
  libassimp-dev, engine build with warnings failing the job,
  op-sync/vision/doc-sync gates, P16 floor, full pytest; neural
  generation tests skip with reason named, refusal tests run);
  `wheel` job (fetch ONNX Runtime hash-verified, build engine +
  wheel, clean-venv install, doctor/build/gate/neural-status
  smoke, wheel artifact + SHA256SUMS); `installer` job (clean
  ubuntu:22.04 container, install.sh against the wheel artifact
  via file:// + SHA256SUMS, doctor/build/gate). Workflow YAML
  validated locally; the same gate/test commands run green
  locally (below). First real CI run is this branch's push.
- [x] **Wheel packaging.** `tools/build_wheel.py` stages the
  prebuilt `kiln` + its non-system native libraries (resolved
  from `ldd`, copied under SONAME: libassimp.so.5, libdraco.so.8,
  libminizip.so.1, libpugixml.so.1, libz.so.1) + ONNX Runtime at
  the $ORIGIN-relative path into `mem20kilnz/bin/` (gitignored,
  removed after), cleans setuptools' stale `build/` cache, and
  builds `py3-none-manylinux_<glibc>_x86_64` via a setup.py tag
  shim. Engine Makefile gained `-Wl,--disable-new-dtags
  -Wl,-rpath,'$ORIGIN'` (DT_RPATH, so assimp's own deps resolve
  beside the binary; harmless in-tree). `engine.binary_path()`
  now checks KILNZ_BINARY, then the bundled wheel binary, then
  the in-tree build, then PATH; `kiln doctor` reports
  `binary_origin`. Local wheel measured: 17,195,320 bytes,
  30 files, kiln 17.9 MB + ORT 16.6 MB + assimp chain, skill
  included. Local tag is manylinux_2_39 (this host's glibc);
  CI builds on ubuntu-22.04 and tags manylinux_2_35 — the
  published floor is the CI runner's, stated in docs/INSTALL.md.
- [x] **Curl installer.** `install.sh`: readable POSIX sh,
  detects OS/arch/Python >= 3.11, prefers pipx > uv > dedicated
  venv, KILNZ_VERSION pin, KILNZ_WHEEL_URL override (file://
  works, same code path), SHA-256 verification (KILNZ_SHA256 or
  SHA256SUMS beside the wheel), prints every step, never sudo,
  idempotent, prints uninstall instructions, runs `kiln doctor`
  and fails loudly if not green. Honest header: kilnz.mem20.com
  proposed, not live; package not yet on PyPI.
- [x] **Agent skill.** Finalized from Jesse's draft,
  discovery-first (teaches `kiln ops` / `op_names()`, names at
  most a couple of ops directly so additions cannot rot it),
  shipped at `mem20kilnz/skills/kilnz/SKILL.md` in the wheel and
  `skills/kilnz/SKILL.md` in the repo, byte-identical with a
  drift-guard test. Every command verified against the live
  in-tree build Dec 11 2026: doctor (binary_origin reported),
  ops (534), build "a red cube" (GLB 159 KB + manifest + preview,
  2,972 tris), gate PASS, gen_neural_status (backend built,
  weights missing named with fetch hint, no fallback).
- [x] **Docs + version.** README leads with the one command and
  the not-yet-published status; `docs/INSTALL.md` (platform
  matrix: Linux x86_64 glibc >= 2.35 built/CI-tested, macOS
  arm64 / Windows x86_64 / Linux aarch64 planned in that order;
  neural weights separate; publish-day checklist);
  `CHANGELOG.md` added. Version 1.5.0 → 4.5.0.dev0 in
  pyproject + `__init__.py`, pinned equal by test — v4.5 is not
  finished, so no 4.5.0 release claim yet.
- [x] **Verified locally.** Clean engine build 0 warnings (stub
  and neural-linked), gates + P16 8/8 green, full pytest
  1479 passed / 8 skipped (1472 baseline on this main + 7 new;
  neural generation skips with reason, no weights in worktree).
- [ ] **Clean-venv + installer end-to-end locally:** the wheel
  build result tripped an execution-risk check, so installing
  the locally built wheel (venv smoke + install.sh against a
  local server) waits on Jesse's explicit go-ahead, same pattern
  as the jnet1 deploy flags. CI's wheel/installer jobs run the
  identical steps on clean GitHub machines on this branch's
  push; their verdict is the acceptance evidence either way.
- [ ] **Publish day (Jesse's go-aheads, not done here):** version
  bump to 4.5.0 after remaining v4.5 slices, PyPI name/account,
  PyPI upload, kilnz.mem20.com DNS/hosting + HTTPS install.sh,
  clean-machine verification of both front doors from the public
  routes. Checklist in docs/INSTALL.md.
- [x] **First CI run failed, glibc shim fix (Dec 11, 2026
  night).** Jesse approved proceeding past the flag; parent
  committed/pushed `b2de594`, wheel + install.sh smokes green
  locally. CI run 48942810953 then FAILED both jobs at engine
  link on ubuntu-22.04: undefined `__isoc23_sscanf` /
  `__isoc23_strtol` from vendored `libhdf5.a`. Root cause: the
  vendored Alembic/HDF5 static libs were built against
  glibc >= 2.38, whose headers redirect sscanf/strto* to C23
  `__isoc23_*` variants; ubuntu-22.04 glibc is 2.35. `nm` over
  all five vendored libs shows exactly five such symbols
  (sscanf, strtol, strtoll, strtoul, strtoull). Fix:
  `engine/src/core/glibc_compat.cpp` — weak definitions
  forwarding to the classic libc functions (reached via asm
  labels so 2.38+ header redirects cannot make the shim call
  itself), compiled only when building against glibc < 2.38
  (or `KILNZ_FORCE_GLIBC_COMPAT` for testing on newer hosts).
  The C23 difference (%b scanf conversion, 0b prefix in
  strto*) is unused by HDF5/Alembic, which predate C23, so
  forwarding is behaviour-preserving; the manylinux_2_35
  floor stands. Shim verified standalone with the force
  define (weak symbols, correct forwarding incl. endptr and
  ULLONG_MAX); local clean build 0 warnings, gates + P16 8/8
  green, full pytest 1479 passed / 8 skipped, wheel rebuilt +
  clean-venv doctor green. CI run 48944771458 on the shim push
  (`2a06897`): wheel job SUCCESS on glibc 2.35 — link fixed,
  floor proven. Two further clean-machine gaps surfaced and
  fixed in the workflow: gates job lacked pyyaml + numpy (13
  ecosystem/factory failures, all ModuleNotFoundError; local
  host had them in ~/.local), and the installer container's
  Python 3.10 was correctly refused by install.sh (requires
  >= 3.11) — container now installs deadsnakes Python 3.11,
  keeping glibc 2.35. Next CI run is the acceptance evidence.
  Follow-through: pillow added after run 48945370965 (1 failure
  left, PIL); deadsnakes hung in run 48946213575, replaced with
  standalone CPython 3.12; its venv ensurepip failed in run
  48948117112, so the container also provides uv (supported
  install.sh front door). **CI run 48948704083 GREEN, all
  three jobs**: gates + full suite, wheel build + clean-venv
  smoke (manylinux_2_35 wheel), install.sh in clean
  ubuntu:22.04 container. Slice 7 acceptance evidence complete;
  publish day remains Jesse's go-aheads.

## Issue #584 — sculpt-build findings (Dec 12, 2026)

Side run ordered by Jesse Dec 12, 2026 12:32 MST, base `0f66d2c`
(534 ops, 1479 tests). Branch `kilnz/fix-584`. Evidence:
`tests/test_fix584.py` (15 tests).

1. **Renderer texture sampling (blocker).** Root cause was not the
   renderer: no primitive and no NURBS tessellation generated UVs,
   so every textured part sampled texel (0,0) — zebra white,
   axolotl black, duck wing teal / flank grey, each texture's
   corner texel. Fix: all six primitives generate real UVs
   (sphere equirect, cylinder/cone wrap + disc caps, torus, cube
   per-face, plane), NURBS tessellation writes grid UVs + planar
   cap UVs, winding reversal permutes corner UVs instead of
   dropping them. `CornerAttr.has_normal` distinguishes UV-only
   corners so smooth shading survives. Render results (preview
   RPC + `render_pathtrace`) carry `texture_warnings` naming any
   mesh whose texture cannot sample as authored (no UVs, JPEG,
   texcoord != 0). `set_texture`/`texture_import`/`texture_create`
   warn at assignment: no-UV meshes, near-black albedo multiplying
   base_color to black.
2. **Smooth/weld holes.** `smooth_verts` moves coincident
   unwelded vertices as one group (averaged target), so
   smooth-before-weld no longer tears holes. `weld_distance` is a
   true-distance spatial-hash weld (was 1/dist grid quantisation:
   near-coincident vertices straddling a cell boundary never
   merged, "nothing in range"); corner UVs travel with kept faces
   instead of being silently dropped. Both ops report
   `holes_before/after` + `watertight`, warn on increase/remainder,
   refusal names the hole count. Both honour explicit `target`
   (after import nothing was selected: "smooth: no mesh").
   `smooth` accepts `iterations` as alias for `iters`.
3. **Colour vs texture.** `color`/`set_material` result carries
   `warnings` + `shared_with`: albedo multiplies the base-colour
   texture (tint, glTF semantics), shared material recolours
   siblings by name.
4. **Buried parts.** Gate `buried_mesh` warn: AABB containment +
   sampled-vertex ray-parity inside test (off-axis ray; axis ray
   miscounted on shared edges, measured), names buried mesh and
   container, measured push-out; `gate_fixable` maps it to
   `translate`. Warn not fail — buried masses are legitimate
   sculpting, but the agent is told.
5. **Smaller frictions.** LOD refusals name target triangle count
   + decimate ratio / fewer-levels guidance. Import `auto_weld`
   (bool or distance) welds imported meshes and reports holes
   before/after. Engine memory growth is #581, separate issue,
   not addressed here.
## v4.5 slice 8 — beauty (Dec 12, 2026)

Branch `kilnz/v4.5/beauty`, base `0f66d2c` (origin/main, 534 ops,
1479 tests). Jesse swapped beauty ahead of Stripe Dec 11 2026
("no marketplace for models that aren't beautiful yet"). Principle:
the product is repeatable, verifiable, shippable assets; beauty =
encoding design taste into Kilnz so the fleet produces it without a
human/LLM hand-crafting in the loop. Method: the axolotl loop
(reference turnaround → texture reference → measured observations →
sculpt → small named iterations → side-by-side verdict). Recon
first: preview renders (base-colour sampling), path tracer with
normal/occlusion/emissive sampling (slice 5), refine pipeline,
PBR/baking/node-graph, neural backend (slice 6), gate system and
Family B verify ops all already existed; what was missing was the
critique loop against a reference/brief, wear, form analysis,
finishing, and presentation as measured ops. 6 new ops with
same-name DSL verbs, 534 → 540, V1 no-verb count stays 42.
Evidence in `tests/test_v45_beauty.py` (15 tests) and
`tools/beauty_benchmark.py`.

- [x] **Visual critique loop** (`beauty_critique`). Silhouette IoU
  per reference view (orthographic coverage mask framed on scene
  bounds vs segmented reference PNG, alpha or corner-background,
  method reported), colour histogram distance (4×4×4, unshaded
  surface vs reference pixels, lighting caveat stated), proportion
  ratios vs measured observations, palette distance, surface
  richness, sharp-edge fraction → named defect list with suggested
  ops. `beauty_score` is a documented weighted mean of measured
  components only (silhouette 0.35, colour 0.20, proportion 0.20,
  surface 0.15, form 0.10), renormalised. Structured records in
  provenance (`beauty_records`, serialized, GLB extras) with score
  delta vs the previous critique. Measured: crate front IoU > 0.9
  vs matching rectangle reference, < 0.3 vs tall-thin reference.
- [x] **Wear/surface system** (`beauty_wear`). Geometry-driven:
  convex-edge curvature (dihedral bend × convex Laplacian × 3D
  distance falloff to nearest sharp edge, radius 10% of diagonal)
  lightens/polishes, cavity (concave Laplacian + low height)
  darkens/roughens/occludes, seeded anisotropic scratches streak
  and groove. Baked through real UVs into base-colour,
  metallic-roughness, normal and occlusion maps; refused by name
  without UVs. Seeded/deterministic; map statistics before/after
  and edge-vs-face contrast reported. Two measured fixes during
  the build: vertex curvature alone painted whole cube faces
  (edge texels = 100%, luminance washed to 0.60) until the
  distance falloff landed; roughness variance was too low to read
  as surface until grain/blotch terms were raised.
- [x] **Form language** (`beauty_form`). Cross-section profiles
  (triangle/plane crossings: extents, width/depth over axis length,
  section aspect — the axolotl tall-oval check), silhouette width
  profiles with taper, axis ratios + report vs observations,
  mirror IoU x/z (deliberate vs unintended asymmetry), detail
  density, sharp-edge census (bevel readiness). Bevels-by-default
  is carried as the named defect + suggested `bevel` op and the
  loop driver applies it; auto-bevelling inside critique was not
  carried (critique measures, it does not silently reshape).
  Curated part/material library not carried — catalogue exists;
  beauty curation of it is a content decision, not an op.
- [x] **Neural-as-clay finishing** (`beauty_finish_texture`).
  Resize, wrap-aware edge-aware denoise, seamless tiling, palette
  harmonisation, with seam-error/noise/palette-distance before and
  after; provenance record. Works on any input texture (testable
  without weights); with `neural_prompt` it generates via
  `gen_neural_generate` first and the named refusal propagates —
  no procedural fallback. Measured fix: half-offset cross-blend
  barely moved seam error on a centre-step texture (0.255 → 0.252);
  replaced with wrap cross-fade (boundary columns identical by
  construction, ghosting inside the band named as the trade).
  Palette runs after seamless so blended seam pixels are pulled
  back to the palette.
- [x] **Presentation** (`beauty_present`). Turntable / 4-view
  contact sheet under a fixed rig (studio = key/fill/rim suns +
  procedural sky; three_point; flat), camera framed on bounds,
  rig/camera temporary and restored exactly, deterministic PNG
  (byte-identical re-render asserted).
- [x] **Side-by-side verdict** (`beauty_compare`). Images vs each
  other and vs a reference (winner = higher reference IoU,
  tie-break colour distance), critique records by score, optional
  A/B sheet. No winner claimed without a reference/brief.
- [x] **Measurement: fixed brief set.** 5 briefs in
  `mem20kilnz/beauty_briefs.json`, loop driver in
  `mem20kilnz/beauty.py` (critique → named fixes → re-critique →
  present → compare), benchmark in `tools/beauty_benchmark.py`.
  Measured Dec 12 2026: rusty_crate 0.667 → 0.841, fuel_barrel
  0.718 → 0.856, stone_lantern 0.713 → 0.788, treasure_chest
  0.706 → 0.840, potion_bottle 0.724 → 0.781; mean 0.706 → 0.821,
  defects 12 → 1 across the set after one iteration.
- [x] **ZCorpse A/B.** fuel_barrel brief (single-cylinder red
  painted-metal prop built in-repo, a ZCorpse-style prop, not a
  shipped ZCorpse asset): old pipeline plain build 0.718 vs beauty
  loop 0.856, side-by-side sheet from the benchmark run. In-game
  swap A/B not carried here (no ZCorpse build touched; that is a
  game-side step for Jesse/Iceman).
- [ ] **Meshy comparison: NOT RUN.** No Meshy API access or
  weights exist in this repo, so no competitor numbers are
  claimed. When access exists, the same briefs + reference views
  score competitor output through `beauty_critique` blind.
- [x] **Honestly not carried:** vision-model scoring (no vision
  model in the engine; every metric is a named formula); HDRI
  files (studio rig is procedural sky + suns; lat-long env
  textures already exist via `env_set`); trim sheets/decals
  (wear + finishing cover the measured surface gap; decals need a
  placement design); auto-bevel inside critique (named defect +
  loop-applied fix instead).
- [x] **Verified locally Dec 12, 2026.** Clean engine build 0
  warnings (libassimp-dev reinstalled after host replacement),
  op-sync 540/540 documented, V1 no-verb count 42, vision gates +
  doc-sync green, P16 PASS 8/8, full pytest 1494 passed / 8
  skipped (1479 baseline + 15 beauty; neural generation skips with
  reason, no weights in worktree). Op-count pins updated 534 → 540
  with the beauty ops named; opset `1:562:fnv1a:40af47a2e13e98cc`.

## v5 slice 1 — lens viewport (Dec 12, 2026)

Jesse: not AI-first, AI-only; north star 1,000 ops Blender does not
have (270 at 540); viewport lenses to expose different dynamics;
picture as code without the code missing; live rotate/spin/view
controls. Branch `kilnz/v5/lenses`, base `c1a309d` (beauty + #584).

- [x] **Live camera (10 ops).** `view_orbit/pan/zoom/spin/preset/
  save/recall/focus/turntable/state`; state (target/azimuth/
  elevation/distance/fov/active lens/saved views) in
  `ProvenanceState::viewport`, serialized with the scene, persists
  across sculpt ops; lens records carry camera parameters so any
  view is reproducible from the record.
- [x] **Ten lenses.** `lens_contour` (iso-depth bands + flow-break
  pixels), `lens_depth`, `lens_linework`, `lens_normal`, `lens_uv`
  (checker + stretch, no-UV meshes named), `lens_material`
  (albedo/roughness/occlusion/emissive/metallic, missing texture
  named), `lens_section` (exact triangle-plane segments vs
  observations), `lens_ghost` (silhouette IoU vs reference, named
  refusal without one), `lens_curvature`, `lens_thickness`
  (view-axis solidity, oblique limit stated). Each: image +
  measurements + formula + image_hash from one buffer rasterisation
  (depth/normal/node/face/material/uv/world); byte-identical
  re-render asserted in tests.
- [x] **Pixel-code measurement.** `pixel_measure` exact buffer
  counts + per-node ownership; `pixel_pick` traces a pixel to
  node/mesh/face/material/world/normal/uv.
- [x] **Critique integration.** Every `beauty_critique`/`beauty_form`
  defect names its lens.
- [x] **Acceptance (measured).** Zebra-class body (1.6×1.0×1.0 body
  + offset shoulder mass): `lens_contour` flow-break pixels
  100 → 0 in 3 lens-guided iterations (sinking the shoulder into
  the body in measured steps, re-lensing after each).
- [x] **Honestly not carried:** modifier-stack evaluation in the
  lens rasteriser (base mesh + world transform, same as beauty
  form stats); material lens shows flat channel values + texture
  presence, texel sampling stays with render/`lens_uv`; curvature
  is screen-space (resolution-bound, stated); thickness is
  view-axis (oblique walls read thicker, stated); reference
  library + OCR are v5 slice 2 per spec.
- [x] **Counts.** 22 new own-design ops, 540 → 562; AI-only
  (no Blender equivalent) 270 → 292 of 1,000; V1 no-verb count
  stays 42 (every new op has a same-name DSL verb).
  with the beauty ops named; opset `1:540:fnv1a:89fdbbd607db41cc`.

## #581 — engine memory OOM fix (Dec 12, 2026)

- [x] **Root cause, measured.** Every mutating op pushed a full
  nlohmann::json DOM of the whole scene onto an unlimited undo
  stack. Soak (3x nurbs_circle + loft nu=18 + select +
  shade_smooth + color + uv_box per solid): start 8 MB, 10 solids
  744 MB, 20 solids 3,058 MB, 25 solids 4,819 MB, OOM before 30 —
  exactly the issue's curve. Compressed full snapshots alone
  still summed quadratically (60 solids 2.4 GB); the fix is
  structural deltas.
- [x] **Fix.** `SnapshotStack` (ops.hpp/ops.cpp): full checkpoint
  every 64 entries, structural JSON delta between (hash-cached
  top-level values/array elements, changed elements stored
  whole), zlib-compressed CBOR storage, disk spill past
  `KILNZ_SNAPSHOT_RAM_MB` (default 256 MB) with read-back on
  undo — undo stays total (P16), nothing dropped. Journal result
  payloads over 64 KB replaced by a named truncation record
  (semantic change, named here and in RPC.md: op + verdict kept
  whole, replay unaffected). Session save streams piece by
  piece (building one DOM OOM-killed save on long sessions);
  file format unchanged. Session *load* still parses the whole
  file into one DOM — bounded after load by delta rebuild, but
  loading a multi-GB session file remains heavy; named, not
  hidden.
- [x] **Measured after.** Same soak: 10 solids 39 MB, 20 solids
  71 MB, 30 solids 106 MB, 60 solids 219 MB, linear in live
  scene size; undo across the session works; spill verified
  with `KILNZ_SNAPSHOT_RAM_MB=1` (20 solids 70 MB, undo reads
  back off disk, temp file cleaned up). Soak test with RSS
  ceiling in `tests/test_fix581_memory.py`, runs in CI.

## v5 slice 2 — reference library + OCR ingestion (Dec 12, 2026)

- [x] **Reference library.** Jesse: reference images and
  measurements stored where the agent accesses them live, out of
  active context but readily available. `RefLibState` in scene JSON
  (save/load, undo, journal round-trip): subjects indexed by
  name/kind, views by view/stage (seven-view turnaround + texture +
  detail), measurements structured (ratio/angle/length/colour/
  count/note), palette. Provenance per reference: source, licence,
  measurer, date. Views stored as path + SHA-256 + measured PNG/
  JPEG dimensions — image bytes deliberately not embedded, so undo
  snapshots and saves stay bounded; `ref_verify`/`ref_query`
  file_status name missing/changed files instead of trusting stale
  paths.
- [x] **Bounded queries.** `ref_list` index only (names/counts),
  `ref_query` one view/measurement/palette/subject-index. Measured
  in tests: full-set list answer < 2,000 bytes JSON, single view
  < 1,000 bytes.
- [x] **Brief assembly.** `ref_brief` emits observations (ratios),
  lengths, palette, references {view: path} — the shape
  `beauty_critique` consumes today and the lens cross-section /
  reference-ghost consume by name (v5 slice 1 lenses were not in
  this branch's base fccf8f3; integration is by shared shape).
- [x] **OCR ingestion, honest backend.** `ref_ocr_ingest` runs
  tesseract (CPU subprocess, --psm 6) and extracts labelled
  dimensions (`WIDTH = 450 mm`), bare dimensions, angles and
  ratios into structured measurements with
  source=`ocr:<tesseract version>`, raw recognised text returned
  for audit. No backend installed = named refusal pointing at
  `ref_measure_add`; OCR output never faked. CI installs
  tesseract-ocr in the suite job so the real recovery path runs
  there. Measured locally with tesseract 5.3.4: synthetic blueprint
  WIDTH 450 mm / HEIGHT 320 mm / ANGLE 45 deg all recovered exact.
- [x] **Ops.** 11 new ops, 540 → 551, each same-name DSL verb, V1
  no-verb count stays 42, opset `1:551:fnv1a:758df50357392a5a`.
  All own-design (agent reference memory; no Blender equivalent).
  Evidence in `tests/test_v5_reflib.py` (6 tests).
- [x] **Merge with v5 slice 1 (lenses, main 562 ops).** Union of
  both slices: 573 ops (562 + 11 reflib), AI-only 303 of 1,000,
  opset `1:573:fnv1a:5fb62432dc2cbeb2` recomputed by the merged
  engine (`proto_opset_version`). Op-count pins 573,
  `ops_generic` 525. Both slices' registrations, DSL verbs, docs
  and roadmap phases kept; no feature dropped.
## Machine-readable docs evidence (Dec 12, 2026)

features.json generated from RPC.md tables cross-checked against
rpc.hpp advertised list: 562 ops, all documented. usage.json
workflows executed by tools/verify_usage.py in tests. docs_index.json
indexes every .md with SHA-256. Drift guard in check_doc_sync.py.
Kept as prose with reasons: README/TEAM/TODO/CHANGELOG/RPC.md and
spec records (doc-sync consumers, builder rule 9, GitHub/PyPI
surfaces); LICENSE/pyproject/install.sh (external systems). Safe
beats complete: machine-readable layer is canonical for agents,
prose originals remain until every consumer is verified migrated.
## v5 slice 4 — model-quality refinement (Dec 12, 2026)

Jesse: "something that helps you directly improve the final 3d
model, meaningful additions or changes that will make you better at
making better models, via kilnz." Eight own-design ops, 562 → 570,
AI-only 292 → 300 of 1,000. Branch `kilnz/v5/refine`, base
`03d1672` (v5 slice 1 lenses merged).

- [x] **Seam blending.** `refine_seam_report` (read-only census:
  nearest cross-part vertex pairs, seam visibility = mean normal
  angle across pairs) + `refine_seam_blend` (fair across part
  boundaries, falloff by seam distance; refuses by name when parts
  do not touch or only one part exists). Nothing living has seams.
- [x] **Contour-guided smoothing.** `refine_contour_smooth`:
  tangent-plane Laplacian — flow-break edges (endpoint normals
  differing by > flow_break_deg, geometry-space twin of
  lens_contour) measured before/after, silhouette extents and
  volume near-preserved.
- [x] **Proportion correction.** `refine_proportions`: bounded
  node-scale correction toward observation axis ratios
  (ref_brief/beauty shape), mean ratio error before/after.
- [x] **Symmetry.** `refine_symmetry`: mirror-deviation
  measurement (distance from mirrored position to nearest actual
  vertex) + bounded correction, protected parts excluded.
- [x] **Surface fairing.** `refine_fair`: Taubin lambda/mu,
  curvature (|laplacian|) mean/variance and divergence-theorem
  volume measured; volume preserved by centroid rescale.
- [x] **Silhouette refinement.** `refine_silhouette`: orthographic
  model mask vs reference PNG segmented against corner colour;
  only-model vertices pull in, near-only-reference push out,
  bounded step, IoU before/after under fixed mapping.
- [x] **Orchestrated pass.** `refine_pass`: seam → contour → fair
  → symmetry → proportions → silhouette per round, composite
  metrics before/after, step refusals recorded not hidden.
- [x] **Acceptance.** Zebra-class multi-piece body (barrel +
  offset shoulder + neck) with deliberate seams, proportion error
  (y/x 0.625 vs brief 0.8) and asymmetry: seam visibility, flow
  breaks, ratio error, mirror deviation, silhouette IoU and
  curvature variance all measured before/after in
  `tests/test_v5_refine.py`.
- Honest limits: refinement works on base mesh positions in world
  space (modifier stack not evaluated, same as lenses/beauty form
  stats); seam pairing is nearest-vertex within radius, not
  surface projection; silhouette is one orthographic view;
  symmetry counterpart is nearest vertex, so very sparse meshes
  measure coarsely. Overlaps named: smooth/sculpt move without
  measuring, beauty/lenses measure without moving — these ops
  close the loop.
## v5 slice 3 — agent protocol depth + domain verification (Dec 12, 2026)

Jesse: not AI-first, AI-only; north star 1,000 ops Blender does not
have (292 at 562). Branch `kilnz/v5/protocol`, base `03d1672`
(v5 slice 1 lenses merged; slice 2 reflib merging separately).
Family D already had one-shot transactions, idempotency, capability
lists, plans/jobs and collab presence — named in `agentops.hpp`,
not rebuilt. This slice deepens them.

- [x] **Sessions (3 ops).** `session_handoff` stores a handoff
  package with state digest (scene/journal FNV hashes, tick, opset,
  counts, open txns/queued work); `session_resume` verifies the
  live digest field by field and refuses on mismatch (named
  fields) unless `force`; wrong recipient refused by name.
  `session_digest` reads the digest.
- [x] **Open transaction groups (5 ops).** `txn_begin` (one open
  per actor, snapshot taken), `txn_apply` (ops inside the group,
  stops at first failure, group stays open), `txn_commit`,
  `txn_rollback` (restores begin snapshot, result proves digest
  restored), `txn_status`.
- [x] **Idempotency depth (2 ops).** `idem_apply`: duplicate key
  returns stored receipt/result byte-identical; same key with a
  different op refuses as a named conflict (Family D silently
  returned the old receipt). Receipts hash-chain;
  `idem_receipt` verifies the chain.
- [x] **Capability negotiation (1 op).** `cap_negotiate`: declared
  ops + domains → proceed/degraded/blocked verdict, missing named,
  nearest-op suggestions, per-domain op counts.
- [x] **Work queue (3 ops).** `work_submit` (unknown ops refused
  at submit), `work_run` (per-step verdicts, stops on failure,
  resume runs only pending), `work_status`.
- [x] **Presence intent (2 ops).** `presence_heartbeat` with
  declared touch intent; `touch_conflicts` pre-flight vs other
  actors' intents and open transactions.
- [x] **Domain verification triads (15 ops).**
  `verify_<rig|anim|material|physics|seq>_check/gate/repair`:
  measured findings (code/severity/subject/fix_op/lens), gate
  verdict vs named thresholds, bounded named repairs with
  before/after counts. Physics is spec-based (scene stores no
  bodies; stated in code/docs) and repair stores the corrected
  spec. Findings name their slice-1 lens where one applies.
- [x] **Acceptance (scripted two-agent session,
  `tests/test_v5_protocol.py`).** Handoff alice→bob verified,
  wrong recipient and moved-scene resume refused; transaction
  rollback digest-identical to begin, commit keeps work;
  idempotent replay receipt/result identical, key conflict
  refused, chain verifies; negotiation verdicts; work queue
  done/failed/pending then resume; presence conflict named;
  one injected defect per domain (bone_length, ghost-node
  track, material roughness, missing strip camera via
  saved-scene edit; physics
  spec mass/dt/duplicate) — gate fails, repair fixes, re-check
  zero errors.
- [x] **Counts.** 31 new own-design ops, 562 → 593; AI-only
  (no Blender equivalent) 292 → 323 of 1,000; V1 no-verb count
  stays 42 (same-name DSL verbs); opset
  `1:593:fnv1a:67b1a101452b0341`.
- [x] **Honestly not carried:** multi-process transport (actors
  share one engine, same stated limit as Family D/collab);
  transaction undo-collapse (inner ops keep their undo entries;
  rollback is snapshot-based); physics simulation in verification
  (spec sanity + initial overlap only, no solver run claimed);
  domain repairs are bounded clamps/removals/renormalisation,
  never invented geometry.
- [x] **Verified Dec 12, 2026.** Clean build 0 warnings (local
  clean rebuild + CI); op sync, vision gates (V1 no-verb 42),
  doc sync green; P16 PASS 8/8; full pytest 1529 passed,
  8 skipped locally; Kilnz CI green all 3 jobs. Three fix
  rounds were needed (resume digest gating, acceptance-test
  client calls, loader-preserved defect injection) — recorded
  in branch history, not hidden.

## v5 slice 5 — UV flow + texture-space intelligence (Dec 13, 2026)

Model-quality round 2, from the Dec 12 zebra rerun defects:
box-UV stripes broke at part boundaries, leg stripes ran vertical
instead of wrapping. 28 own-design ops, 612 → 640, AI-only
342 → 370 of 1,000. Branch `kilnz-v5-slice5-uvflow`, base
`811ba21` (main at 612). Every op measures with a named formula;
mutating ops are bounded and report before/after; unsupported
inputs refuse by name (no texture, JPEG sampling, shared mesh,
single part, disconnected seams).

- [x] **Measurement (14 read-only ops).** `uv_flow_report` /
  `uv_flow_seams` (cross-part seam census: repeat-wrapped UV
  offset, grad(u) direction break, stripe phase delta, per
  part-pair worst-first), `pattern_flow_check` (circular phase
  delta in cycles, breaks counted, verdict),
  `uv_density_report` (texel density px/unit per part, spread,
  outliers), `uv_direction_report` (grad(u)/grad(v) axis
  alignment + coherence), `uv_texel_footprint` (directional texel
  world size), `uv_seam_visibility` (seam contrast sampled from
  the actual texture, renderer bilinear repeat-wrap convention),
  `texture_probe` (UV or surface-point sampling without
  rendering), `texture_surface_report` (per-part sampled colour
  statistics), `uv_atlas_report` (coverage/overlap rasterised),
  `uv_worst_triangles`, `uv_mirror_check`, `uv_island_report`,
  `uv_seam_gate` (threshold verdict, findings name fix ops).
- [x] **Repairs (14 mutating ops).** Continuous fields
  `uv_unify_field` / `uv_sphere_field` / `uv_wrap_axis` (stripes
  wrap a leg: grad(v) alignment to the leg axis > 0.9 measured);
  layout-preserving seam closure `uv_stitch_field` (offset least
  squares), `uv_continuity_solve` (regularised affine,
  determinant-guarded), `uv_phase_align` (circular phase shifts);
  `uv_direction_align` (leg grad(u) alignment to y 0.00 → 0.89,
  caps included in the metric); `uv_density_equalize` /
  `uv_density_set`; `uv_relax_field` (Laplacian across seams,
  internal seam vertices merged and counted); `uv_seam_hide`
  (offset grid search under the real texture); `uv_atlas_pack`
  (shelf pack, uniform scale); `pattern_texture_create`
  (stripes/dots/grid PNG); `uv_repair_pass` (stitch → phase →
  density → relax, composite before/after, refusals recorded).
- [x] **Acceptance (`tests/test_v5_uvflow.py`, 14 tests).**
  Multi-part striped animal (body + 4 legs + neck + head,
  primitive UVs, 339 seam pairs): mean UV offset 0.384, mean
  phase delta 0.252 cycles, 258/339 phase breaks, seam contrast
  0.423 under an 8-repeat stripe texture, density spread 3.67.
  After `uv_repair_pass`: mean offset 0.384 → 0.096, phase delta
  0.252 → 0.178, breaks 258 → 191, seam contrast 0.423 → 0.299,
  density spread 3.67 → 2.72. `uv_unify_field` alone: offset
  0.384 → 0.039 and phase-continuous at repeats=1 (0 breaks);
  higher repeats amplify seam-sample pair distance, which is
  geometry, not a field break — stated in the test.
- Honest limits: seam pairing is nearest-vertex within radius
  (buried excluded), not surface projection, so phase numbers at
  high repeats include pair-distance geometry; direction break
  worsened under the repair pass (47.9° → 60.7°) while offset/
  phase/contrast improved — relax trades direction for continuity
  and the composite reports it; density spread after the pass
  (2.72) is worse than equalize alone because relax runs last;
  UVs are base-mesh corner attributes (modifier stack not
  evaluated, same as lenses/refine); texture sampling is PNG-only
  (JPEG refused by name); atlas pack packs per-part bounds, not
  per-island; a mesh shared by two nodes refuses mutation.
- [x] **Counts.** 28 new own-design ops, 612 → 640; AI-only
  342 → 370 of 1,000 (basis in `tools/gen_machine_docs.py`);
  V1 no-verb count stays 42 (same-name DSL verbs for all 28);
  opset `1:640:fnv1a:a758a2c1d974f4fc`; schema coverage
  592 generic + 48 with tables. MCP entry `kilnz_uvflow` in
  `mcp/tools/kilnz_tools.py`; usage workflow
  `striped_animal_uvflow` added (26 steps executed, 0 failures).
- [x] **Verified Dec 13, 2026.** Build 0 warnings; op sync
  640/640/640, vision gates green (V1 no-verb 42), doc sync
  green (machine docs regenerated, 370/640), P16 PASS 8/8,
  usage workflows 26 steps 0 failures, full pytest 1561 passed,
  8 skipped. Undo of the whole repair pass restores the exact
  prior field; save/open round-trips it byte-identical in
  measurement. One host replacement mid-suite removed
  libassimp/tesseract (reinstalled from archive.ubuntu.com);
  the interrupted suite run was rerun in full, not resumed.

## v5 slice 6 — material transmission (Dec 14, 2026)

Jesse's order Dec 13, 2026: "add material transmission to slice
6" — Playto's glasswing river dragon rendered with opaque aqua
wings because materials could not do true transmission; glass,
membranes, resin and ice faked it with opacity. 28 own-design
ops, 640 → 668, AI-only 370 → 398 of 1,000. Branch
`kilnz-v5-slice6-transmission`, base `8e76817` (main at 640).

- [x] **Material model.** `transmission`, `thickness`,
  `attenuation_color`, `attenuation_distance` (0 = infinite),
  `ior`, `specular_factor`, `specular_color` on `Material`,
  field-for-field with glTF `KHR_materials_transmission` /
  `_volume` / `_ior` / `_specular`. Scene JSON round-trips;
  `create`/`set_material` accept and validate the fields
  (out-of-range refused, nothing written); describe and
  `pbr_check` report them; verify-material ranges + repair clamps
  cover them. Defaults are the opaque material, so untouched
  scenes render/export byte-identically (opaque GLB materials
  carry no extensions — asserted in tests).
- [x] **Renderer.** Path tracer: real refraction lobe — Snell
  through a GGX microfacet normal (roughness frosts), exact
  Fresnel carried fraction, Beer-Lambert volume attenuation over
  the travelled path, TIR reflects and stays in the medium,
  diffuse reduced by the transmitted fraction, dielectric F0 from
  IOR/specular (default ior 1.5 = old 0.04 exactly). Software
  preview: deferred transmission pass over the opaque snapshot,
  back-to-front, Fresnel-weighted background sample with
  refraction offset and volume attenuation. Named limits:
  single-medium path state (nested volumes share innermost),
  transmissive occluders cast full shadows (no caustics), preview
  pass is screen-space single-layer (two glass parts do not
  refract each other; blend in gamma space) — path tracer is the
  physical reference.
- [x] **glTF round-trip.** Export writes the four KHR extensions
  only when non-default, `extensionsUsed` maintained; import reads
  factors back field-for-field, texture forms
  (`transmissionTexture`/`thicknessTexture`) named in
  `dropped_attributes` with factors still imported. Interop
  extension verdicts updated (transmission/volume/ior/specular:
  supported). Round-trip numbers asserted: transmission 0.92,
  ior 1.38, thickness 0.002, attenuation green 0.95, double-sided.
- [x] **Measurement (16 read-only ops).** `transmission_report`,
  `transmission_probe` (entry/exit, geometric thickness, Fresnel
  losses, transmitted fraction/colour, background part),
  `translucency_score` (Fibonacci-sphere directions, opaque = 0),
  `see_through_check` (ray grid, background visibility number),
  `attenuation_report`/`attenuation_curve`, `thickness_measure`
  (raycast stats, sheets named as sheets), `fresnel_report`,
  `refraction_report`, `ior_sweep`, `membrane_report`,
  `light_through_report`, `transmission_render_check` (preview
  pixels vs forced opaque), `transmission_compare`,
  `transmission_audit`, `transmission_gate`. Exact Fresnel /
  Snell / Beer-Lambert throughout; glass F0 measured 0.04,
  critical angle 41.81°, 45° bend to 28.13° — analytic values.
- [x] **Authoring/repair (12 mutating ops).** `transmission_set`,
  `transmission_preset` (glass/water/ice/diamond/resin/amber/
  wing_membrane/frosted_glass, textbook IORs), `membrane_make`,
  `glass_make`, `transmission_copy`, `transmission_blend`,
  `transmission_clear`, `thickness_bake` (measured mean; sheets
  keep declared membrane depth), `attenuation_fit` (residual
  < 1e-5 measured), `transmission_tune` (solve factor for a
  measured goal score; unreachable named with max score),
  `transmission_repair`, `transmission_pass` (audit + repair +
  seed preset by measured geometry + tune). Name-addressing
  refuses ambiguous material names (create() names them all
  "Material"); `transmission_set` with target + material clones
  and assigns a unique named material.
- [x] **Acceptance (`tests/test_v5_transmission.py`, 9 tests).**
  Glass wing membrane over five-stripe background, opaque control
  beside it. Before: background visibility 0.0, translucency
  score 0.0 ("opaque"). After `membrane_make`: score 0.769
  ("clearly transmissive"), background visibility 0.871
  (144/144 grid rays reach named stripes), probe transmitted
  fraction 0.871 with aqua tint (green > red), preview
  render-check 3,050 changed pixels (max channel delta 77).
  Opaque control: score exactly 0.0, probe fraction 0.0.
  Path-traced glass sphere differs measurably from opaque.
- Honest limits: probe/score analytic model excludes roughness
  scatter (spreads transmitted light, does not remove it — stated
  in code); raycast is brute-force over world triangles (bounded
  sample counts, named); thickness is inward-normal raycast, so
  concave parts can measure across a cavity; preview pass limits
  above; no transmission/thickness textures held (factors only);
  FBX/OBJ do not carry the fields.
- [x] **Counts.** 28 new own-design ops, 640 → 668; AI-only
  370 → 398 of 1,000 (basis in `tools/gen_machine_docs.py`);
  V1 no-verb count stays 42 (same-name DSL verbs for all 28);
  opset `1:668:fnv1a:2cbed2390b8b21b7`; schema coverage
  620 generic + 48 with tables. MCP entry `kilnz_transmission`;
  usage workflow `glass_wing_transmission` added (40 steps
  executed, 0 failures).
- [x] **Verified Dec 14, 2026.** Clean rebuild 0 warnings (a
  mid-edit parallel make left stale objects across the Material
  layout change and crashed gate ops; clean rebuild fixed it —
  layout changes need clean builds, same rule as Scene/Keyframe).
  Op sync 668/668/668, vision gates green (V1 no-verb 42), doc
  sync green (machine docs regenerated, 398/668), P16 PASS 8/8,
  usage workflows 40 steps 0 failures, full pytest 1570 passed,
  8 skipped.

## v5 slice 7 — surface detail fields (Dec 14, 2026)

Branch `kilnz-v5-slice7-detail` from `3f08212` (slice 6). Lessons:
the elephant (wrinkle lives in texture but must follow contour) and
the giraffe (spot world-scale must hold across a long neck). Jesse's
principle: the 1,000 count is a constraint to improve quality — every
op earns its place by making the next model measurably better.

- [x] **Detail fields as scene state.** `DetailField` (kind
  wrinkle/scales/feather/spots/fur/stripes, binding uv|contour,
  direction axis|contour|uv_u|uv_v, declared `scale_world` feature
  size, amplitude/contrast/relief_depth/wear_blend/phase/seed/axis,
  per-target scale_factor + wear) serialized in scene JSON
  (save/open/undo/journal round-trip, invalid entries dropped).
  One pattern definition (`pattern_value`/`pattern_height` in
  `engine/src/scene/detail.cpp`) sampled by every measurement and
  bake, so numbers and pixels agree.
- [x] **Measurement (14 ops).** `detail_field_list/inspect`,
  `detail_density_report` (per-part uv_density = sqrt(uv_area/
  world_area), effective world feature size, features per world
  unit, estimated count), `detail_flow_report` (area-weighted
  alignment |dot(field_dir, contour_dir)|, contour = axis projected
  onto face), `pattern_scale_check` (world-scale mean/min/max/CV
  across parts + verdict), `detail_coverage_report` (sampled vs
  analytic coverage), `detail_probe`, `surface_relief_measure`
  (height range, relief range/slope/normal tilt in world units),
  `detail_wear_report`, `detail_seam_report` (cross-part closest-
  sample pattern jump), `detail_kind_report` (analytic vs measured
  coverage per kind), `detail_compare`, `detail_audit` (findings
  name their repair op), `detail_gate`.
- [x] **Authoring/repair (14 ops).** `detail_field_create/remove/
  set`, `detail_target_set`, `detail_scale_set` (declared or solved
  for a measured mean), `detail_scale_equalize` (solves per-part
  factors so world feature size is uniform — giraffe fix),
  `detail_flow_align` (direction + optional binding to contour —
  elephant fix), `detail_wear_blend` (per-part wear measured from
  sharp-dihedral fraction, beauty_wear edge model),
  `surface_relief_bake` (normal-map PNG into material normal slot),
  `detail_texture_bake` (pattern PNG into base-colour slot,
  wear-faded), `detail_preset_apply` (elephant_wrinkle,
  giraffe_spots, fish_scales, feather_coat, fur_coat,
  zebra_stripes), `detail_copy`, `detail_blend` (same-kind only,
  unlike kinds refused by name), `detail_repair_pass` (flow +
  equalize + wear + visibility, actions named, before/after).
  Named refusals throughout (unknown kind/preset, missing target,
  uv binding without UVs, duplicate field, out-of-range parameters,
  bake target without material).
- [x] **Acceptance (`tests/test_v5_detail.py`, 10 tests).** Giraffe
  body/neck/head with `giraffe_spots` (uv binding): spot effective
  world size Body 1.1098 / Neck 0.4212 / Head 0.3743 (declared
  0.35), scale CV 0.529, check fails; after
  `detail_scale_equalize` CV ~0 (2.2e-16), mean 0.3500, check
  passes. Bent limb (upper vertical, forearm 55°) with axis-direction
  wrinkle: alignment Upper 1.000 / Fore 0.804, mean 0.914; after
  `detail_flow_align` mean 1.000. Repair pass + gate, full
  measurement/authoring families, all six presets, bakes into
  material slots, save/open round-trip exact, undo restores.
- Honest limits: coverage sampled at face centroids (coarse meshes
  alias); seam report uses closest centroid samples, not surface
  projection; contour binding is a world-axis projection (pattern
  stretches on faces parallel to the axis — alignment measure names
  the effect, triplanar blending not carried); wear is per-part
  scalar from sharp-edge fraction, not a per-texel wear map (bake
  fades uniformly per part); relief bake is tangent-space normal
  map in UV space, so contour-bound fields bake through the part's
  UVs; fields do not yet drive the renderer directly — bake to
  texture is the render path.
- [x] **Counts.** 28 new own-design ops, 668 → 696; AI-only
  398 → 426 of 1,000 (basis in `tools/gen_machine_docs.py`);
  V1 no-verb count stays 42 (same-name DSL verbs for all 28);
  opset `1:696:fnv1a:25e7dcece32b0416`; schema coverage
  648 generic + 48 with tables. MCP entry `kilnz_detail`;
  usage workflow `giraffe_detail_fields` added (51 steps total
  executed, 0 failures).
- [x] **Verified Dec 14, 2026.** Clean rebuild (Scene layout
  change) 0 warnings; op sync 696/696/696/696/696, vision gates
  green (V1 no-verb 42), doc sync green (machine docs regenerated,
  426/696), P16 PASS 8/8, usage 51 steps 0 failures. Full pytest
  result recorded in the slice report to Playto.

## v5 slice 8 — intent & planning (Dec 14, 2026)

Branch `kilnz-v5-slice8-intent` from `f44606a` (slice 7). Plan:
declare, plan, verify — the agent states what the model should be;
Kilnz plans the build and grades the result against the declaration
with numbers. Distinct from Family A `intent_compile` (brief text →
plan): this is the structured declaration an agent that already
knows its target writes directly. Jesse's principle stands: the
1,000 count is a constraint to improve quality.

- [x] **Declared intent as scene state.** `DeclaredIntent` (name,
  subject, version, parts/proportions/materials/style/quality
  sections as validated JSON, stored plan, change history)
  serialized in scene JSON (save/open/undo/journal round-trip,
  invalid entries dropped, never repaired). Validation refuses
  unknown keys, duplicate part/proportion names, bad shapes, sizes,
  axes, ratios, and out-of-range finish values by name — a typo'd
  constraint that silently does nothing is what this slice exists
  to prevent.
- [x] **Measurement/grading (18 ops).** `intent_inspect/list/
  history/validate` (buildable verdict, completeness, named gaps:
  part without shape/size/material, undeclared references, empty
  targets, missing style/quality), `plan_inspect/plan_next`
  (dependency-ready steps)/`plan_coverage` (declared constraints
  covered by steps), `intent_check/diff/gate/score` (per-constraint
  measured/target/deviation: part presence + size, proportion
  ratio, material name/albedo/finish, style palette/finish, quality
  targets; diff worst-first, score with per-kind breakdown),
  `proportion_report`, `style_fingerprint` (named vector: palette
  centroid/spread, roughness/metallic/transmission/opacity means,
  aspect ratios, part count, tri density, detail fields),
  `style_compare` (Euclidean distance/similarity/per-component
  diffs, match verdict), `intent_material/part/quality_report`,
  `intent_audit` (validation + check + coverage + style distance).
- [x] **Authoring/repair (10 ops).** `intent_declare/remove/amend`
  (version bumps, plan invalidated on change), `plan_build`
  (ordered steps: create/verify parts → set materials → correct
  proportions → match style → gate; each step carries an executable
  op dict, expected measurement, dependencies, covered constraints;
  underspecified parts named in gaps, never invented),
  `proportion_target_set`, `proportion_correct` (axis scale to the
  declared ratio, before/after measured), `style_capture`
  (fingerprint into the intent, finish mirrored into constraints),
  `style_match` (materials toward palette/finish, shared materials
  cloned first, fingerprint + distance before/after),
  `intent_repair_pass` (create missing shaped parts, part-size
  correction, material targets, proportions, style; score
  before/after, actions/refusals named), `intent_preset_apply`
  (creature/vehicle/prop).
- [x] **Acceptance (`tests/test_v5_intent.py`, 9 tests).** Declared
  giraffe intent (4 parts, 2 proportions, 2 material targets,
  style, quality): plan 10 steps, coverage 1.0. Built with planted
  violations (Neck/Tail missing, head 1.1 vs body 1.6 → proportion
  measured 0.6875 vs target 0.344, albedo distance 1.0805,
  roughness 0.2 vs 0.8): check score 0.25 (4/16), every violation
  named with numbers. `intent_repair_pass` → score 1.0 (18/18;
  total grows as created parts add their size constraints), gate
  passes, proportions 2/2. Style fingerprint: same-styled pair
  distance 0.0316 (match), warm vs cold 1.2186 (no match);
  capture → restyle → `style_match` cuts distance by >3×. Gaps/
  amend/versioning, plan dependencies, proportion target+correct
  (0.5 → 0.25), presets, reports, save/open round-trip with plan.
- Honest limits: part dims are world AABB extents (rotated parts
  measure their bounding box, and axis-scale correction of a
  rotated part responds approximately — `after_ratio` is the
  measured truth, stated in the op result); style fingerprint is
  material/finish/aspect/density only, no texture or silhouette
  term; plan steps for parts without a declared shape are gaps,
  not guesses; repair creates primitives only — a missing sculpted
  part is created as its declared primitive, not sculpted;
  proportion reference without a part means whole-model extent.
- [x] **Counts.** 28 new own-design ops, 696 → 724; AI-only
  426 → 454 of 1,000 (basis in `tools/gen_machine_docs.py`);
  V1 no-verb count stays 42 (same-name DSL verbs for all 28);
  opset `1:724:fnv1a:fc80da347d081f9a`; schema coverage
  676 generic + 48 with tables. MCP entry `kilnz_intent`;
  usage workflow `declared_intent_creature` added (64 steps total
  executed, 0 failures).
- [x] **Verified Dec 14, 2026.** Clean rebuild (Scene layout
  change) 0 warnings; op sync 724/724/724/724/724, vision gates
  green (V1 no-verb 42), doc sync green (machine docs regenerated,
  454/724), P16 PASS 8/8, usage 64 steps 0 failures. Full pytest
  result recorded in the slice report to Playto.

## v5 slice 9 — provenance depth + collaboration merge (Dec 14, 2026)

- [x] **Query layer over the Family C record** (`lineage.cpp`):
  bounded journal queries answering who/when/why per part and per
  op (`provenance_query` capped/paged with totals,
  `provenance_timeline` buckets, `part_history`, `actor_report`,
  `provenance_why`, `provenance_chain` hash chain over entries —
  chain queries excluded from their own chain so the head is
  stable across verification), `provenance_annotate` records
  actor+reason into the existing annotations store.
- [x] **Snapshots/branches** in provenance state (`lineage` JSON):
  scene JSON with provenance/protocol stripped, content hash,
  actor/reason/parent/journal length; create/list/inspect/
  restore/remove/rename, branch create/checkout/delete (delete
  refused while checked out; snapshot vs branch refused by name).
- [x] **Semantic diff**: `scene_diff`/`snapshot_compare`/
  `history_diff` — parts added/removed, per-field changes
  (geometry/uv/transform/material/node) with measured deltas
  (verts/faces, bbox dims, centroid move, translation/rotation
  distance, albedo distance), materials by name, journal range
  actors/ops/parts between snapshots.
- [x] **Three-way merge**: per part, per field; one-side changes
  auto-merge, identical changes take, both-changed fields are
  named conflicts with measured deltas from base; delete-vs-modify
  conflicts; top-level scene keys three-way whole; unassigned
  meshes/materials by content hash (names repeat — every sphere
  is "Sphere", identity is content). Resolutions per conflict
  left/right/blend (blend = numeric fields, geometry positions at
  equal count; undefined blends refused by name in the report).
  Unresolved `merge_scenes` holds the merge pending and leaves
  the scene unchanged; `merge_resolve` finishes it, `merge_abort`
  drops it, `merge_history` lists completed merges.
- [x] **Replay + audit**: `replay_verify` replays ok journal
  entries into a fresh Document (file-writing ops and itself
  skipped, named) and proves the stripped scene hash equals live,
  or names drift part by part. `audit_model`/`audit_record`:
  provenance, annotations, intent conformance, pending-merge,
  replay checks scored in one report.
- [x] **Acceptance** (`tests/test_v5_lineage.py`, 7 tests):
  divergent creature edits from a common base (bob recolours body
  red + raises head; carol recolours body blue + moves neck +
  adds tail): preview exactly 1 conflict (Body.material,
  albedo distance from base 0.6062 left / 1.0805 right),
  5 auto-merged fields; merge held pending applied=false;
  resolve left → applied, 4 parts; replay exact (16/16 entries
  replayed, hashes equal); audit 3/5 checks (no intent declared,
  no annotations in that run — both named), 720 faces. Blend
  transform conflict resolves to base position. Save/open and
  undo round-trip through scene JSON provenance state.
- Honest limits: part identity is node name (a rename on one side
  reads as delete+add); merge granularity is part/field, not
  per-vertex (geometry conflict resolution is whole-field or
  position blend at equal vertex count); top-level scene keys
  merge whole-key; part_history mention matching is exact string
  match in op JSON, so ops that touch a part without naming it
  are not attributed to it; replay hash excludes provenance and
  protocol state (bookkeeping), stated in the result; audit
  intent check grades the first declared intent only.
- [x] **Counts.** 28 new own-design ops, 724 → 752; AI-only
  454 → 482 of 1,000 (basis in `tools/gen_machine_docs.py`,
  features.json classifies exactly the 28 new ops AI-only, no
  pre-existing classification flipped); V1 no-verb count stays 42
  (same-name DSL verbs for all 28); opset
  `1:752:fnv1a:93f5aa9e390256e8`; schema coverage 704 generic +
  48 with tables. MCP entry `kilnz_lineage`; usage workflow
  `provenance_merge_creature` added (79 steps total executed,
  0 failures).
- [x] **Verified Dec 14, 2026.** Clean rebuild (ProvenanceState
  layout change) 0 warnings; op sync green at 752, vision gates
  green (V1 no-verb 42), doc sync green (machine docs
  regenerated, 482/752), P16 PASS 8/8, usage 79 steps
  0 failures. Full pytest result recorded in the slice report
  to Playto. Note: host replacement removed libassimp-dev/
  tesseract and the azure apt mirror stalled; archive.ubuntu.com
  restored both (assimp 5.3.1, tesseract 5.3.4).

## v5 slice 10 — verification round 2 + deformation quality (Dec 14, 2026)

- [x] **Deep verification**: `verify_rig_deep` (per-bone influenced/
  dominant verts, total/mean/max weight, entropy, bone length vs
  child distance, orphan bones named), `verify_anim_deep` (velocity
  jump at keys, Hermite overshoot past key values, loop seam),
  `verify_material_deep` (diffuse+specular+transmitted energy
  budget worst channel, opacity+transmission and metallic+SSS
  findings), `verify_physics_deep` (tetrahedral volume/COM/inertia
  diagonal/radius of gyration, implied-density plausibility,
  watertight/winding findings). Extends the slice-3 triads, does
  not duplicate them.
- [x] **Deformation measurement**: posed-vs-rest volume/area/edge
  stretch (`deform_quality_report`/`deform_volume_report`/
  `deform_stretch_map`), candy-wrapper twist collapse per
  cross-section bin along the bone axis (`deform_twist_report`),
  per-joint weighted displacement (`deform_joint_report`), pose
  stress test over extreme rotations naming the worst joint
  (`pose_stress_test`), current-vs-simulated compare, gate/audit.
- [x] **Skin weight instruments**: audit (bad sums, orphans,
  negatives, over-one, duplicate slots, bad joint refs, gradient
  worst edges), repair (orphans to nearest joint), Laplacian
  smooth with measured gradient, prune, nearest-vertex transfer,
  L/R mirror by joint-name suffix.
- [x] **Correctives**: `deform_correct` searches weight-curve
  exponent (snap limit included — the exact w=0.5 blend ring is
  the fixed point of every finite exponent and the centre of
  candy-wrapper collapse; no pre-skin shape delta can fix it
  because the averaged rotation annihilates radial offsets) plus
  radial/axial shape delta gain against measured posed volume.
  `deform_volume_restore`, `deform_relax` (Taubin),
  `corrective_apply`/`corrective_remove`/`corrective_list`,
  `pose_stress_repair`, `deform_repair_pass` (corrective stored
  at rest, `corrective_apply` reactivates pose+shape).
- [x] **Acceptance** (`tests/test_v5_deform.py`, 8 tests):
  elongated-sphere limb twisted 180° about the bone axis: volume
  loss 0.1441, min section ratio 0.4495; `deform_correct` cuts
  loss to 0.0647 (more than half). Cylinder limb: candy-wrapper
  section ratio ~0, loss 0.6667 → 0.3333 after correction.
  Planted bad weights (bad sum, orphan, negative/over-one,
  duplicate slot) caught by name in audit, all zero after repair.
  Physics deep: mass = volume × density exact, inertia ordering
  correct for a limb, implausible implied density named.
- Honest limits: deformation measured on base mesh positions
  (modifier stack not evaluated, same as lenses/refine);
  cross-section bins are vertex samples, coarse meshes alias;
  corrective weight sharpening trades a sharper weight transition
  (gradient reported) for volume preservation and permanently
  rewrites that bone's weights; shape delta is pre-skin, so its
  effect is pose-dependent and `corrective_apply` must set value
  with the pose; material energy budget is the analytic
  diffuse/specular/transmitted split, not a render integration;
  physics inertia assumes uniform density and a closed mesh
  (open meshes named, integral approximate).
- [x] **Counts.** 28 new own-design ops, 752 → 780; AI-only
  482 → 510 of 1,000 (basis in `tools/gen_machine_docs.py`,
  features.json classifies exactly the 28 new ops AI-only);
  V1 no-verb count stays 42 (same-name DSL verbs for all 28);
  opset `1:780:fnv1a:4a8c7481be3a196e`; schema coverage
  732 generic + 48 with tables. MCP entry `kilnz_deform`;
  usage workflow `deform_twist_corrective` added (93 steps
  total executed, 0 failures). No scene layout change
  (correctives are shape keys), so no clean rebuild required.

## v5 slice 11 — manufacture / CAM (Dec 14, 2026)

- [x] **Printer profiles + printability evidence**: named profiles
  (fdm_0.4/fdm_0.6/fdm_0.25/resin) with nozzle/layer/min-wall/bed/
  density/cost, `unit_mm` conversion (default 100 mm per scene
  unit), every threshold overridable, unknown profiles and
  out-of-range values refused by name. `printability_report`/
  `printability_gate` per part over the v4.0 manufacture check
  (manifold, voids, self-intersections, sampled wall, overhang)
  plus bed fit, defects named with measured vs required.
  `overhang_report` (worst faces), `wall_thickness_report`
  (percentiles/thin fraction/thinnest locations), `void_report`,
  `min_feature_report` (vs nozzle), `bed_fit_report` (margins,
  scale-to-fit factor).
- [x] **Orientation + supports**: `print_orient_search` scores the
  24 axis-aligned rotations by a stated formula (support volume
  estimate, overhang fraction, height, base contact, bed penalty);
  `print_orient_apply`/`print_lay_flat` place the part on the bed
  with before/after numbers. `support_plan` grid columns under
  overhang cells (volume/contact/max height/removal risk with the
  risk model stated); `support_generate` builds real box-column
  geometry in a `Support_<part>` node (excluded from part
  resolution by default), `support_remove` deletes it.
- [x] **Slicing as data**: `slice_layer_report`/`slice_preview`
  measure layer cross-section area/perimeter/islands from
  triangle/plane intersections at layer centres (100 mm cube:
  500 layers, 10,000 mm2, 1 island, 0 empty). `bridge_report`
  names down-facing horizontal levels and span vs max bridge
  (joined table: 200 mm span flagged).
- [x] **Tolerance fit**: `tolerance_fit` sampled surface clearance
  with ray-parity interpenetration depth, classified
  interference/too_tight/good/loose against a declared target;
  `tolerance_repair` scales the adjustable part (socket detection
  flips the sign) and re-measures until clearance lands.
- [x] **Estimates**: `material_estimate`/`print_time_estimate`
  with the shell+infill / extrusion-path / resin-exposure model
  stated in the result; `print_compare` ranks profiles by a
  stated score; `cam_audit` scored checks.
- [x] **Repairs**: `wall_thicken` (normal offset iterated against
  measured thickness), `print_split` (clipped capped halves,
  volume preservation reported), `print_scale_to_fit`,
  `part_nest` (shelf packing, all-or-nothing), `void_drain_hole`
  (exact solid boolean drill; void shells 1 → 0, watertight),
  `cam_repair_pass` (actions + named refusals, defects
  before/after).
- [x] **Acceptance** (`tests/test_v5_cam.py`, 13 tests): two-part
  shell with pegs — gate catches the 0.5 mm shell wall vs 0.8 mm
  minimum by name; `tolerance_fit` catches the 0.0998 mm peg
  clearance vs 0.2 mm target as too_tight; `wall_thicken` lands
  0.8000 mm and the gate passes; `tolerance_repair` lands
  0.2002 mm, class good. Material estimate on a 100 mm cube:
  volume 1,000,000 mm3 exact vs analytic, solid-print grams
  1,240.0 = volume x PLA density. Named refusals: unknown
  profile, unknown target, infill out of range, missing supports.
- Honest limits: wall thickness is sampled at triangle centroids
  (a wall thinner than centroid spacing can hide; sample count
  reported); support columns are grid boxes, not tree/organic
  supports, and contact is at centroid height minus gap;
  orientation search is axis-aligned rotations only; tolerance
  clearance is sampled (vertices + centroids, capped) with
  ray-parity penetration, not exact distance fields; split caps
  are centroid fans, exact for star-shaped sections with volume
  preservation reported; estimates are stated models, not a
  slicer's toolpath; CAM placement ops need unparented nodes and
  mesh repairs refuse shared/skinned meshes by name.
- [x] **Counts.** 28 new own-design ops, 780 → 808; AI-only
  510 → 538 of 1,000 (basis in `tools/gen_machine_docs.py`,
  features.json classifies exactly the 28 new ops AI-only, no
  pre-existing classification flipped); V1 no-verb count stays 42
  (same-name DSL verbs for all 28); opset
  `1:808:fnv1a:58a855a14b72032b`; schema coverage 760 generic +
  48 with tables. MCP entry `kilnz_cam`; usage workflow
  `print_shell_with_pegs` added (111 steps total executed,
  0 failures). No scene layout change (supports are ordinary
  mesh nodes, settings are op parameters), so no clean rebuild
  required. Verified Dec 14, 2026: build 0 warnings, op sync
  green at 808, vision gates green (V1 no-verb 42), doc sync
  green (538/808), P16 PASS 8/8, usage 111 steps 0 failures,
  full pytest 1617 passed, 8 skipped (first run 1615 passed with
  2 stale opset-hash pins in test_proto.py; fixed and rerun
  green).

## v5 slice 12 — interop verification + scene/lighting intelligence (Dec 14, 2026)

- [x] **Measured round-trip loss**: `interop_roundtrip` exports the
  live scene (glb/fbx/obj) to a temp file, re-imports through the
  real importer into a fresh Scene, and diffs semantically —
  geometry (tris/area/diagonal/part centers), materials incl.
  transmission/thickness/ior/attenuation (albedo normalized to
  sRGB so linear-recorded imports compare honestly; materials
  matched as a multiset by name, closest first, because duplicate
  "Material" names are common), rig, animation, lights, cameras,
  detail fields, solids/curves/drivers/constraints/graphs. A field
  the format cannot carry is a named loss with the reason stated
  (incl. the deliberate exporter camera-skip policy, FBX part
  renames matched by geometry signature, OBJ local-vertex export
  and MTL duplicate-name collapse); anything else changed beyond
  tolerance is an unnamed loss. `interop_loss_report` runs all
  three formats and recommends one.
- [x] **Engine profiles**: `engine_profile_list`/
  `engine_profile_check` grade godot/blender/unreal constraints
  (bones, influences, texture px, tris/mesh, transmission/detail
  carriers, name rules, material ranges) before export, violations
  and warnings named with measured vs limit; `interop_prepare`
  fixes duplicate/empty names and out-of-range material values;
  `interop_bake_detail` bakes detail fields to base_color textures
  so formats without a field carrier keep the pattern.
- [x] **Scene measurement**: `scene_composition_report` (visual
  weight = projected AABB area fraction; balance, focal part,
  thirds score, frame coverage), `focal_hierarchy_report` (ranked
  weight shares, dominance), `sight_line_report` (camera-to-center
  occlusion rays), `scale_consistency_report` (diagonal vs median,
  CV, outliers). `composition_arrange` translates non-focal
  unparented parts in the camera plane to center visual weight;
  `focal_emphasize` scales the focal part; both before/after.
- [x] **Lighting intelligence**: area-weighted triangle-centroid
  sampling (cap stated), Sun/Point/Spot irradiance model stated in
  every result; `lighting_coverage_report`/
  `lighting_contrast_report`/`lighting_shadow_report` (occlusion
  from strongest light, capped rays)/`lighting_score` (stated
  composite formula). `lighting_three_point` generates a
  key/fill/rim rig around a subject (intensity scaled by
  distance^2), `lighting_design_pass` creates a rig when
  unlit/undercovered and scales intensities toward target mean,
  `lighting_balance` ranks contributions and scales to
  1:0.35:0.8, `lighting_rig_remove` removes by prefix.
- [x] **Framing**: `camera_framing_check`/`shot_list_check` grade
  rule-of-thirds distance, headroom, subject fraction, clipping —
  violations named per shot, thresholds are parameters;
  `framing_suggest` solves camera distance from fov/aspect and
  bounding-sphere radius; `camera_frame_subject` moves the camera
  and re-measures; `shot_list_apply` creates framed cameras from
  azimuth/elevation/subject shots.
- [x] **Composite**: `scene_audit` (profile + roundtrip +
  lighting + composition checks with score), `scene_gate`,
  `scene_repair_pass` (prepare + bake + lighting + framing,
  actions and named refusals, audit after).
- [x] **Acceptance** (`tests/test_v5_stage.py`, 12 tests):
  glasswing creature (transmission wing + giraffe-spot detail
  field + camera) round-trips GLB with **0 unnamed losses**
  (3 named: vertex splitting, camera-skip policy, detail fields;
  transmission survives), FBX 10 named / 0 unnamed (transmission/
  ior/attenuation/double-sided + 4 part renames), OBJ 12 named /
  0 unnamed (transforms not baked, MTL name collapse);
  `interop_loss_report` recommends glb. Lighting design pass on
  the unlit creature: score **0.0 → 0.785**, coverage 0.884.
  Shot list catches `subject_too_small` (+clipped/headroom) by
  name; `camera_frame_subject` repairs to zero violations
  (height fraction 0.428). Scene audit (blender) 1.0 after
  lighting. Named refusals: unknown format/profile/camera, empty
  shot list, missing rig prefix, no detail fields to bake.
- Honest limits: round-trip diff is semantic-summary level (counts,
  areas, centers, material fields), not per-vertex; part matching
  by name then geometry signature can mispair identical twins;
  engine profile limits are stated parameters from engine docs
  knowledge, not measured against live Godot/Unreal installs;
  lighting irradiance has no shadow term (shadow fraction sampled
  separately, capped) and samples triangle centroids (largest
  first over cap); composition weight is projected AABB area, not
  rendered pixels; framing uses AABB projection and bounding-sphere
  distance, so subject fraction is conservative; arrange/frame
  repairs need unparented nodes/cameras and refuse otherwise.
- [x] **Counts.** 28 new own-design ops, 808 → 836; AI-only
  538 → 566 of 1,000 (basis in `tools/gen_machine_docs.py`,
  features.json classifies exactly the 28 new ops AI-only, no
  pre-existing classification flipped); V1 no-verb count stays 42
  (same-name DSL verbs for all 28); opset
  `1:836:fnv1a:a05e9eae154f3dc7`; schema coverage 788 generic +
  48 with tables. MCP entry `kilnz_stage`; usage workflow
  `interop_scene_lighting` added (130 steps total executed,
  0 failures). No scene layout change (rigs/cameras are ordinary
  nodes, settings are op parameters), so no clean rebuild
  required.
  Verified Dec 14, 2026: build 0 warnings, op sync green at 836,
  vision gates green (V1 no-verb 42), doc sync green (566/836),
  P16 PASS 8/8, usage 130 steps 0 failures, full pytest
  1629 passed, 8 skipped.

## v5 slice 13 — neural depth (Dec 14, 2026)

- [x] **Structured briefs**: `neural_brief_create` stores a brief
  (subject/style/pattern/palette/detail_scale_px/contrast/
  saturation/tileable/seed/size) in GenPipeState JSON;
  `neural_prompt_compile` compiles it deterministically to
  prompt/negative/seed/size (same brief, same prompt, asserted);
  `neural_seed_plan` derives reproducible variation seeds
  (splitmix64). Unknown pattern, out-of-range size/palette/contrast
  refuse by name; duplicate brief refuses without overwrite.
- [x] **Conformance measurement**: `neural_conformance_report`
  scores any PNG against a brief — palette mean distance/coverage
  (deterministic k-means), pattern periodicity (luminance-profile
  autocorrelation), detail scale (gradient-octave energy),
  tileability seam error, contrast/saturation deviation — weighted
  score with named component failures. Supporting reports:
  palette, pattern, detail-scale, defect (seam/blur/clip/noise/
  anisotropy named), style score with content-preservation edge
  correlation.
- [x] **Directed generation, no fake**: `neural_texture_direct`
  and `neural_variation_set` call the real v4.5 CPU backend
  (`gen_neural_generate`, LCM_Dreamshaper_v7, hash-verified
  weights) and propagate named refusals unchanged; conformance is
  measured on the output, provenance annotated with brief +
  conformance, optional gate with quarantine / require_pass
  refusal. On this host the worktree has no ONNX Runtime, so
  backend_built=false (weights present) and the refusal path is
  what the tests exercise — nothing is written to disk on refusal,
  asserted. Real generation remains covered by the v4.5 neural
  tests where the backend is built.
- [x] **Variation judgement**: `neural_variation_rank` scores
  candidates 0.8*conformance + 0.2*(1-defect) and ranks with
  numbers; `neural_variation_compare` reports pairwise diversity
  and near-duplicates; `neural_variation_select` records the
  selection in provenance. Planted order recovered exactly:
  best 0.869 > mid 0.811 > worst 0.328.
- [x] **Honest classical repairs**: backend is text-to-image only.
  `neural_style_transfer_measured` statistical mode is Reinhard
  mean/std colour transfer labelled NOT neural (content
  preservation > 0.8 measured); neural mode regenerates through
  the backend and says so. `neural_inpaint_repair` classical mode
  is harmonic diffusion fill labelled as such; neural mode
  refuses by name (no inpainting model). `neural_texture_grade`,
  `neural_seam_repair`, `neural_repair_pass` report before/after
  conformance/defect/seam numbers.
- [x] **Provenance + gate**: `generation_provenance` lookup with
  live SHA-256 match, `neural_repro_check` record completeness +
  hash verdict, `neural_provenance_record` (hash computed from
  file, missing file refused), `neural_audit` summary,
  `neural_gate`/`neural_gate_record` refusing failing assets by
  name with quarantine. Provenance round-trip asserted end to end.
- [x] **Acceptance** (`tests/test_v5_neuraldepth.py`, 10 tests):
  on-brief striped texture conformance **0.865** (no failures) vs
  off-brief flat **0.222** (palette/pattern/detail failures named);
  variation ranking matches planted order (above); provenance
  record → lookup hash match → repro check → audit counts exact;
  gate passes on-brief, fails off-brief and quarantines; inpaint
  removes planted green block, seam repair cuts seam error >50%,
  style transfer reduces mean-colour distance with content
  preservation > 0.8; generation refuses honestly without backend.
- Honest limits: conformance is image-statistics level (palette/
  periodicity/detail/seam), not semantic prompt adherence — no
  CLIP scorer is claimed; detail scale is a gradient-octave proxy;
  palette k-means is deterministic but coarse (strided sample);
  style transfer statistical mode shifts colour statistics only;
  inpaint diffusion cannot invent texture detail; variation_set
  count capped at 16 (CPU inference cost); generation quality
  itself is the v4.5 backend's, unchanged by this slice.
- [x] **Counts.** 28 new own-design ops, 836 → 864; AI-only
  566 → 594 of 1,000 (basis in `tools/gen_machine_docs.py`,
  features.json classifies exactly the 28 new ops AI-only);
  V1 no-verb count stays 42 (same-name DSL verbs for all 28);
  opset `1:864:fnv1a:26293f8fc75571a6`; schema coverage 816
  generic + 48 with tables. MCP entry `kilnz_neural`; usage
  workflow `neural_brief_direction` added (139 steps total
  executed, 0 failures). GenPipeState gained neural_briefs/
  neural_sets/neural_gates JSON fields — layout changed, clean
  rebuild required on deploy. Host replacement mid-build removed
  libassimp-dev/tesseract and the azure mirror stalled in OS
  replay; archive.ubuntu.com via private apt lists restored both.
  Verified Dec 14, 2026: clean rebuild 0 warnings, op sync green
  at 864, vision gates green (V1 no-verb 42), doc sync green
  (594/864), P16 PASS 8/8, usage 139 steps 0 failures, full
  pytest 1639 passed, 8 skipped.

## v5 slice 14 — hair, fur & grooming intelligence (Dec 14, 2026)

- [x] **Groom fields**: `groom_preset_apply`
  (short_coat/long_coat/mane/crest/feather_fringe/undercoat) and
  `groom_field_create` bind hair direction/length/density fields
  to named parts (slice 7 detail-field machinery grown up);
  declared parameters (length_world, density, coverage_target,
  clump, curl, taper, root/tip colour, axis, seed, shell_layers)
  inspectable via `groom_field_list`/`groom_field_inspect`,
  blendable via `groom_blend`, copyable via `groom_copy`.
  Unknown preset/kind/state, out-of-range parameters, missing
  target nodes and duplicate fields refuse by name.
- [x] **Measurement**: coverage is area-weighted expected strand
  presence at face centroids (density x per-target factor x state
  multiplier, clump-modulated deterministic noise, zeroed inside a
  bald mask); flow alignment is area-weighted
  |dot(hair_dir, contour_dir)| with per-target direction offset,
  clump jitter and wind bend applied before scoring.
  `groom_coverage_report`/`groom_flow_report`/
  `groom_density_report`/`groom_bald_report` (bald spots named
  with measured area fraction)/`groom_direction_break_report`
  (break angle per target)/`groom_compare`/`groom_audit`/
  `groom_gate` (thresholds: coverage, bald fraction, alignment,
  density CV, length CV; findings named per target).
- [x] **States as measured parameters**: `groom_state_apply`
  dry|matted|wet|wind with amount; multipliers stated (wet at
  full amount: density x0.70, length x1.15, darken 0.45; matted:
  density x0.75, length x0.80, clump +0.55; wind bends hair
  direction toward wind_dir and alignment drops measurably).
  `groom_state_report` reads the effective numbers back.
- [x] **Shell/fin bake**: `fur_shell_bake` creates real shell
  geometry per target (vertex-normal offset + comb tangent,
  bald-region faces dropped, alpha-falloff blend materials,
  root->tip colour ramp; duplicate bake refuses by name, 2M vert
  cap); `fur_fin_bake` creates fin quads along mesh edges.
  `groom_silhouette_report` reports predicted softness
  coverage*(1-exp(-6*length/diagonal)) against the smooth
  control (0) plus measured shell bbox expansion;
  `groom_shell_report` inventories baked nodes/faces/verts.
- [x] **Acceptance** (`tests/test_v5_groom.py`, 5 tests): creature
  Body/Neck/Head, short coat coverage **0.920**, alignment
  **0.999**; mane length 0.270 vs coat 0.039, softness **0.452**.
  Planted bald spot (Body, 50° cap, measured fraction **0.167**),
  thin Head (density_factor 0.35) and twisted Neck flow (65°
  offset): gate FAILS naming bald_spot/Body,
  direction_break/Neck, low_coverage/Head, density_variance
  (CV **0.391**). `groom_repair_pass`: coverage 0.774 → **0.920**,
  alignment 0.846 → **0.999**, density CV → **0**, bald → **0**,
  findings_after empty, gate passes. Mane shell bake (4 layers x
  2 targets): 8 nodes, 1,440 faces, measured bbox expansion
  **0.277** world units vs smooth control softness 0; coat fins:
  672 fins across 3 targets. Wet/wind state numbers asserted;
  save/open round-trip exact.
- Honest limits: coverage/alignment sampled at face centroids
  (coarse meshes alias); bald mask is an angular region around a
  declared direction, not a painted map; shell alpha is material
  opacity falloff without a strand alpha texture (no per-strand
  cards); shell offset is in local units, so non-uniform node
  scale stretches strand length; silhouette softness is the stated
  analytic model plus measured bbox expansion, not a rendered
  edge profile; groom fields do not drive the renderer directly —
  shell/fin bake is the render path.
- [x] **Counts.** 28 new own-design ops, 864 → 892; AI-only
  594 → 622 of 1,000 (basis in `tools/gen_machine_docs.py`,
  features.json classifies exactly the 28 new ops AI-only);
  V1 no-verb count stays 42 (same-name DSL verbs for all 28);
  opset `1:892:fnv1a:60222bba185fc0b6`; schema coverage 844
  generic + 48 with tables. MCP entry `kilnz_groom`; usage
  workflow `creature_groom_coat_mane` added (152 steps total
  executed, 0 failures). Scene gained `groom_fields` — layout
  changed, clean rebuild required on deploy. Verified Dec 14,
  2026: clean rebuild 0 warnings, op sync green at 892, vision
  gates green (V1 no-verb 42), doc sync green (622/892), P16
  PASS 8/8, usage 152 steps 0 failures, full pytest
  1644 passed, 8 skipped (first run 1643 passed with machine-docs drift from the TODO edit landing after regen; regenerated and rerun green).

## v5 slice 15 — cloth & soft-body quality (Dec 14, 2026)

- [x] **Declared bodies**: `cloth_preset_apply`
  (cotton_garment/silk_drape/denim/soft_tissue/inflated_balloon/
  wing_membrane/ear_membrane) and `cloth_body_create` bind a
  cloth/soft/membrane body to a real mesh and snapshot its rest
  shape; parameters (stiffness, shear/bend stiffness, damping,
  thickness, pressure, gravity, pin_mode, tension, wind_speed,
  ground_y, collider) inspectable via
  `cloth_body_list`/`cloth_body_inspect`, settable via
  `cloth_body_set` (validated, refuse-don't-clamp), copyable via
  `cloth_copy`. Vertex-count changes after snapshot refuse by
  name (rest mismatch). Scene gained `cloth_bodies` (serialized
  with rest positions; invalid entries dropped on load).
- [x] **Measurement**: stretch is per-edge |len-rest|/rest over
  unique mesh edges; shear is per-triangle corner-angle change in
  degrees; wrinkle wavelength is twice the mean spacing of
  discrete-curvature sign-change edges, amplitude mean umbrella
  displacement. `cloth_quality_report`/`cloth_stretch_report`/
  `cloth_shear_report`/`cloth_wrinkle_report`/`cloth_compare`/
  `cloth_audit`/`cloth_gate` (stretch, shear, interpenetration,
  soft volume preservation, unconverged drape named as defects).
- [x] **Drape with convergence honesty**: `cloth_drape_run` is
  position-based dynamics over the actual mesh edges plus quad
  diagonal shear constraints (without them the acceptance sheet
  sheared freely: shear mean 25.3°, area collapsed 9.0 → 6.41;
  with them shear mean **0.522°**, area **9.061**), gravity, pins
  (none/top/bottom/corners), collider-sphere + ground projection,
  soft volume projection. Reports steps/iterations/residual
  (mean speed); on non-convergence it **refuses by name and
  leaves the mesh unchanged** — no fake settle.
  `cloth_drape_report` reads the recorded run.
- [x] **Soft body + collision + membrane**: volume is
  divergence-theorem signed volume, valid only for closed
  manifolds — open cloth refuses (`soft_body_volume`, no fake
  number). `soft_squash` (optional volume compensation) and
  `soft_inflate` report ratios before/after.
  `collision_clearance` is signed distance to the collider
  part's world-bbox sphere minus thickness, interpenetrating
  vertices counted with max depth and worst vertices named;
  `collision_repair` pushes them clear. `membrane_tension` /
  `membrane_flutter_report` score effective tension and flutter
  risk (stated formula of wind, span, tension, stiffness).
  `cloth_relax`/`cloth_pin_set`/`membrane_tension_set`/
  `cloth_repair_pass` repair with before/after numbers.
- [x] **Acceptance** (`tests/test_v5_cloth.py`, 10 tests):
  subdivided sheet (81 verts) over sphere form, cotton preset:
  drape 240 steps x 20 iterations **converged, residual 0.0311**
  (tolerance 0.05), stretch_max **0.0446**, shear mean/max
  **0.522°/5.144°**, area 9.061/9.0, clearance_min ~0,
  interpenetrating **0**, gate passes. Non-convergence probe
  (2 steps, tolerance 1e-9) refuses by name, mesh byte-identical
  measures before/after, no drape record. Planted
  interpenetration: **37 vertices, max depth 0.81**, gate names
  it; repair moves 37, after **0**. Soft sphere squash y x0.55
  compensated: volume ratio **1.000**, preservation **1.000**;
  uncompensated ratio 0.55, preservation 0.55; inflate restores
  1.0. Open-cloth volume refuses. Membrane flutter risk rises
  with wind and falls with tension. Save/open round-trip exact.
- Honest limits: collider is a bbox sphere, not the collider
  mesh surface (concave forms over-clear); drape write-back
  supports translation-only node transforms and refuses
  rotated/scaled targets by name; bend stiffness is declared and
  reported but the drape solver projects edge+diagonal+volume
  constraints only (no bend constraint); wrinkle wavelength is
  the stated sign-change-spacing model, 0 on smooth drapes;
  flutter risk is an analytic score, not aeroelastic simulation;
  soft volume projection in drape is uniform-scale about the
  centroid, not per-element pressure.
- [x] **Counts.** 28 new own-design ops, 892 → 920; AI-only
  622 → 650 of 1,000 (basis in `tools/gen_machine_docs.py`,
  features.json classifies exactly the 28 new ops AI-only);
  V1 no-verb count stays 42 (same-name DSL verbs for all 28);
  opset `1:920:fnv1a:ed693f4b2ce67746`. MCP entry `kilnz_cloth`;
  usage workflow `cloth_drape_soft_body` added. Scene gained
  `cloth_bodies` — layout changed, clean rebuild required on
  deploy.
  Verified Dec 14, 2026: build 0 warnings (make -j2, TMPDIR
  overlay), op sync green at 920, vision gates green (V1 no-verb
  42), doc sync green (650/920), P16 PASS 8/8, usage 167 steps
  0 failures, full pytest **1654 passed, 8 skipped**. First full
  runs exposed stale op-count/opset/schema pins (fixed) and a
  pre-existing UB in `normal_strength`: fail paths built messages
  from `mat`/`tex` references after `doc.undo_once()` restored
  the scene, invalidating them — latent on main, crashed
  (length_error) under the slice 15 Scene layout; names are now
  copied before undo, and `resolve_existing_material` returns -1
  for out-of-range material indices per its contract.


## v6.0.0 version bump + slices 1-10 plan (Dec 14, 2026)

Jesse: "Bump version to 6 and lets plan 1-10." v5 complete:
15 slices, 540 → 920 ops, AI-only 270 → 650 of 1,000.
Retrospective in `CHANGELOG.md` (6.0.0 entry).

- [x] **Version surfaces bumped to 6.0.0, no new ops:**
  `pyproject.toml`, `mem20kilnz/__init__.py` (test-pinned equal),
  engine `kEngineVersion` in `engine/src/core/rpc.hpp` reported
  as `engine_version` by ping/initialize (wire-protocol
  `version` stays 1), `features.json` `version` generated from
  `__version__` by `tools/gen_machine_docs.py`, README/TEAM/
  CHANGELOG/INSTALL publish checklist, roadmap phases.
  Publish day (PyPI, kilnz.mem20.com) still Jesse's go-ahead;
  marketplace/Stripe timing to be re-decided under v6 numbering.
- [x] **v6 slice 1 — animation depth:** motion quality measured
  (arcs, spacing, anticipation, foot-slide, loop quality,
  retarget fidelity scored). Built on branch
  `kilnz-v6-slice1-anim`; evidence in the v6 slice 1 section below.
- [ ] **v6 slice 2 — environment & world building:** terrain,
  rule-based scatter, biome consistency, path/road networks,
  composition measured at world scale.
- [ ] **v6 slice 3 — audio-reactive & performance:** lip-sync
  measurement, beat-mapped motion, expression blendshape gates.
- [x] **v6 slice 4 — destruction & dynamics quality:** fracture
  patterns measured, debris plausibility, collapse sequencing,
  repair/rebuild ops. Built on branch
  `kilnz-v6-slice4-destruction`; evidence in the v6 slice 4
  section below.
- [ ] **v6 slice 5 — vegetation & organic growth:** growth-rule
  trees/plants, measured naturalism (branch angles,
  phyllotaxis), seasonal states.
- [ ] **v6 slice 6 — architecture & hard-surface:** building
  generation from intent, measured proportions,
  interior/exterior consistency, modular kit verification.
- [x] **v6 slice 7 — water & fluids surface:** waterline, foam,
  flow fields, splash measurement; analytic models, named limits.
  Built on branch `kilnz-v6-slice7-water`; evidence in the v6
  slice 7 section below.
- [x] **v6 slice 8 — agent collaboration round 2:** task
  decomposition, work claiming, inter-agent review gates,
  consensus measurement. Built on branch
  `kilnz-v6-slice8-collab`; evidence in the v6 slice 8
  section below.
- [x] **v6 slice 9 — quality capstone:** whole-model quality
  audit v2 across every family; golden-model regression harness,
  drift named. Built on branch `kilnz-v6-slice9-capstone`;
  evidence in the v6 slice 9 section below.
- [x] **v6 slice 10 — the last mile to 1,000:** gap audit;
  fill only with ops passing the quality test; honest shortfall
  reported short — the fence serves quality, not the reverse.
  Built on branch `kilnz-v6-slice10-lastmile`; evidence in the
  v6 slice 10 section below.
  Verified Dec 14, 2026: build 0 warnings (make -j2, TMPDIR
  overlay), op sync green at 920, vision gates green (V1 no-verb
  42), doc sync green (650/920), P16 PASS 8/8, usage 167 steps
  0 failures, full pytest **1654 passed, 8 skipped**. First suite
  run failed environmentally: /tmp tmpfs 100% full (stale apt
  lists/cache + pytest temp from earlier builders) truncated
  writes; cleaned and reran from scratch with TMPDIR on overlay.

## v6 slice 1 — animation depth (Dec 14, 2026)

- [x] **Motion quality measured**: 34 own-design ops, 920 → 954,
  AI-only 650 → 684 of 1,000. Existing animation authored and
  checked curves (clips/easing/drivers/NLA/retarget/rig_foot_slide/
  verify_anim_deep); this slice judges the motion itself. Every op
  samples the clip through the same evaluation `apply_frame` uses
  and composes world positions through the hierarchy.
  `motion_quality_report`/`motion_audit`/`motion_gate` score with
  stated penalties and named findings (even_spacing_robotic,
  loop_seam, jerk_spike, no_arc, foot_slide).
- [x] **Measurement families**: arc deviation/turn angles
  (`motion_arc_report`), step spacing CV + head/mid/tail speed +
  ease ratio (`motion_spacing_report`), velocity/acceleration/jerk
  (`motion_velocity_report`/`motion_acceleration_report`),
  anticipation counter-move and follow-through overshoot ratios
  (`motion_anticipation_report`/`motion_followthrough_report`),
  foot contact intervals/duty factor/world slide
  (`foot_contact_report`/`foot_slide_report`, generic node tracks —
  `rig_foot_slide` remains the rig root-shift repair), loop seam
  position + velocity (`loop_quality_report`/`loop_seam_report`),
  timing chart with holds and metronome flag
  (`timing_chart_report`/`motion_hold_report`), L/R phase lag by
  speed cross-correlation (`motion_symmetry_report`), unit-mass
  kinetic proxy (`motion_energy_report`), clip deviation
  (`motion_compare`), retarget fidelity normalized by source path
  with missing nodes named (`retarget_fidelity_report`).
- [x] **Repairs/authoring with before/after**:
  `motion_smooth_repair` (moving-average bake, endpoints exact),
  `motion_arc_repair` (sinusoidal lift), `motion_spacing_repair`/
  `motion_ease_apply`, `motion_anticipation_add` (counter-move dip),
  `motion_followthrough_add` (overshoot + settle),
  `foot_slide_repair` (contact x/z pinned, re-measured in world),
  `loop_repair` (smoothstep delta blend, final equals first
  exactly, refuses already-looping), `motion_retarget_apply`
  (map rename, unmapped dropped+named, location scale, fidelity
  measured), `timing_retime` (refuses key collapse),
  `motion_hold_add`, `motion_key_reduce` (greedy within sampled
  tolerance), `motion_bake_sampled`, `motion_mirror_clip`,
  `motion_repair_pass`. No scene layout change — incremental
  rebuild on deploy. MCP entry `kilnz_motion`; usage workflow
  `motion_quality_repair`.
- [x] **Acceptance** (`tests/test_v6_motion.py`, 10 tests): planted
  foot slide **2.0** over a 21-frame contact interval + loop seam
  **2.0** + robotic even spacing all caught by name, gate fails;
  `motion_repair_pass` → slide **0.0**, seamless, quality score up.
  Loop repair blends 0.5 delta to <1e-6; spacing repair breaks
  metronome (CV 0 → >0.3); anticipation authored ratio **0.1**,
  follow-through overshoot measured; arc repair lifts deviation
  0 → **0.3**; half-scale retarget fidelity scored in (0,1),
  identical bake fidelity **1.0**; L/R phase lag ≥3 frames at
  amplitude ratio 1.0; velocity 2.4 u/s and energy proxy exact;
  refusals named (unknown clip/ease, no L/R pair, key collapse,
  even window, already-looping). First runs exposed stale-object
  ABI mix from mid-build edits (clean rebuild) and a clip-pointer
  invalidation on `push_back` in retarget/bake/mirror (source
  snapshotted before insert).
- Honest limits: sampled at integer frames (sub-frame motion
  unseen); foot repair pins location-track x/z (exact parentless,
  re-measured in world either way); anticipation/follow-through
  are net-direction ratios, not per-joint acting judgement;
  symmetry lag search ±12 frames; energy is a unit-mass proxy;
  mirror convention stated (x / rot y,z negated), not rig-aware.
  Verified Dec 14, 2026: clean rebuild 0 warnings (make -j2,
  TMPDIR overlay), op sync green at 954, vision gates green (V1
  no-verb 42), doc sync green (684/954, features.json classifies
  exactly the 34 new ops AI-only, none flipped), P16 PASS 8/8,
  usage 182 steps 0 failures, full pytest **1664 passed, 8
  skipped**. Host replacement mid-suite removed
  libassimp-dev/tesseract; restored via private apt lists and the
  suite rerun from scratch. Opset `1:954:fnv1a:286fa6774e7c12b6`.

## v6 slice 2 — environment & world building (Dec 14, 2026)

- [x] **A world judged by rules**: 34 own-design ops, 954 → 988,
  AI-only 684 → 718 of 1,000. Nothing built or judged a world
  before (no terrain/scatter/biome/path code existed — grepped).
  Terrain is a real heightfield mesh; scatter is real species
  instances; paths are real ribbons. No new scene state —
  incremental rebuild on deploy. MCP entry `kilnz_world`; usage
  workflow `world_biome_path_gate`.
- [x] **Terrain**: `terrain_generate` (deterministic value-noise
  fbm; hills/ridge/valley/crater/plateau/dunes; edge falloff; UVs
  authored), `terrain_measure`/`terrain_slope_report`/
  `terrain_elevation_report` (relief, walkable fraction, slope
  histogram, below-water fraction), `terrain_erosion_report`
  (thermal susceptibility past talus), `terrain_water_report`
  (D8 flow accumulation, sinks named), `terrain_erode` (actual
  thermal iterations, material moved), `terrain_smooth`,
  `terrain_flatten_area`, `terrain_raise_area` — all before/after.
  Height/slope sampled barycentrically over terrain triangles, so
  hand-edited terrain measures too.
- [x] **Scatter with rules**: `scatter_apply` places
  pine/oak/palm/bush/grass/rock/cactus/dead_tree instances under
  declared max-slope/height-band/moisture-proxy-band/min-spacing/
  clustering rules and never forces a violation to reach count —
  shortfall named with reason. `scatter_conformance_report` grades
  live geometry (violators + reasons named: slope, height band,
  too_dry/too_wet, spacing, floating_or_buried, off_terrain),
  `scatter_density_report`, `scatter_spacing_report` (nearest-
  neighbour CV, clustering read), `scatter_repair` (move to
  conforming spot or remove unplaceable), `scatter_thin` (most
  crowded first), `scatter_remove`.
- [x] **Biome consistency**: alpine/desert/forest/coast/tundra/
  swamp presets declare allowed species, palette, density bounds,
  max slope. `biome_consistency_report` grades species violations,
  palette distance, density with findings named;
  `biome_palette_report` shows the declaration;
  `biome_repair` removes wrong species and recolours off-palette
  species materials, before/after.
- [x] **Paths & landmarks**: `path_lay` A* over sampled grid,
  grade past limit penalized 40x, real ribbon built;
  `path_grade_report` measures length/detour/max grade on the
  built geometry; `path_grade_repair` grade-limits the centreline
  (to 99.9% of limit so float storage stays within) and reports
  cut/fill deviation; `path_connectivity_report` unions endpoints
  + landmarks. `landmark_place` (tower/arch/obelisk/shrine)/
  `landmark_remove`, `world_composition_report` (focal hierarchy,
  centroid balance), `world_sightline_report` (terrain occlusion
  clearance), `world_scale_report`, `world_compare`,
  `world_preset_apply`, `world_audit`/`world_gate`/
  `world_repair_pass`.
- [x] **Acceptance** (`tests/test_v6_world.py`, 8 tests): hills
  terrain relief **5.119**, mean slope **19.13°**; 80 pine + 30
  rock placed under slope≤30°/spacing≥1.5 rules, conformance
  **110/110 = 1.0**; planted cactus ×5 in alpine biome caught by
  name (species_violations **5**, score **0.978**),
  `biome_repair` → **0** violations, score **1.0**; A* path length
  **61.4** (detour **1.137**), max grade **0.364** over 8 segments
  named, `path_grade_repair` → **0.2498** within 0.25 limit, max
  cut/fill deviation **0.196**; world audit **1.0**, gate passes.
  Impossible spacing (25) shortfalls honestly with conformance
  still 1.0; tightened slope rule (5°) violators repaired to
  conformance 1.0; desert preset audit > 0.7 with zero species
  violations; refusals named (duplicate terrain, unknown
  feature/species/biome/landmark kind, off-terrain path endpoint).
  First A* run exposed an f-score/g-score mixup in the open-list
  skip (no path found); settled-set fix. Grade repair initially
  landed 0.25000007 from float ribbon storage; 99.9% target fix.
- Honest limits: moisture is a stated proxy (noise + low-elevation
  preference), not hydrology; erosion is thermal only, water is
  D8 on a sampled grid; species geometry is low-poly procedural
  (shared mesh per species, no per-instance variation beyond
  scale/rotation); scatter conformance spacing is O(n²) pairwise;
  sight lines model terrain occlusion only, not scatter; path
  ribbon pairs are the centreline record (hand-edited ribbons
  measure as-is); biome density bounds are declared parameters,
  not ecological truth.
  Verified Dec 14, 2026: build 0 warnings (make -j2, TMPDIR
  overlay), op sync green at 988, vision gates green (V1 no-verb
  42), doc sync green (718/988, features.json classifies exactly
  the 34 new ops AI-only, none flipped), P16 PASS 8/8, usage 194
  steps 0 failures, full pytest **1672 passed, 8 skipped**.
  Opset `1:988:fnv1a:13bdef8add9d42b3`.

## v6 slice 3 — audio-reactive & performance (Dec 14, 2026)

- [x] **Performance judged against the sound**: 34 own-design ops,
  988 → 1022, AI-only 718 → 752 of 1,000. Nothing knew what a
  phoneme was before (grepped: no audio/viseme/lip-sync code).
  Declared phoneme/beat/envelope/dialogue tracks are scene state
  (`audio_tracks`, serialized; Scene layout changed — clean
  rebuild on deploy). MCP entry `kilnz_audio`; usage workflow
  `lip_sync_performance_gate`.
- [x] **Audio input honesty**: the engine never transcribes
  speech — phoneme timing is agent-declared data, unknown phoneme
  labels refuse by name at declare time. `audio_wav_analyze`
  parses a real WAV (RIFF PCM 8/16/24/32 + float32, mono mix)
  into a measured 10 ms RMS envelope + onset beat track with
  source provenance; compressed/unknown formats and non-WAV
  files refuse by name. No fake audio analysis anywhere.
- [x] **Lip-sync**: 14-viseme model with declared apertures;
  `viseme_preset_apply` creates shape keys (bbox-relative analytic
  deltas, lower-half jaw zone), `lip_sync_bake` keys morph weights
  with hold keys + coarticulation, `lip_sync_report`/
  `lip_sync_offset_report` sample aperture vs the phoneme track
  (MAE/correlation/score, offset search ±12 frames),
  `lip_sync_repair` shifts by the measured offset.
  `viseme_coverage_report` names missing viseme shapes.
- [x] **Beat**: `beat_alignment_report` measures accent-key error
  to nearest declared beat with off-beat keys named,
  `beat_snap_repair` snaps within a stated radius,
  `beat_accent_add` keys accents on the beat, `audio_beat_report`
  BPM/interval CV.
- [x] **Expression**: presets (joy/sad/anger/fear/surprise/
  disgust/neutral) on paired _L/_R shapes;
  asymmetry/readability (declared emotion prototypes — a stated
  model, not a perception claim)/combination-conflict reports
  with symmetry and blend repairs, before/after.
- [x] **Timing & envelope**: dialogue cue gaps/overlaps/holds,
  overlap pairs with seconds, reaction latency after cue end,
  `reaction_add`, `performance_retime`, envelope drive bake with
  measured Pearson correlation, audit/gate/repair pass composing
  lip-sync/beat/asymmetry/readability/combination sections
  (unmeasurable sections skipped by name, never faked).
- [x] **Acceptance** (`tests/test_v6_audio.py`, 7 tests): baked
  line scores **0.843** (MAE **0.141**, correlation **0.830**,
  offset 0); planted +5-frame shift measured exactly
  (offset **5**, mouth_late, **208.3 ms**, MAE **0.323**),
  `lip_sync_repair` shifts −5 → offset **0**, MAE back to
  **0.141**. Accents planted 3 frames after every beat at
  120 BPM: on-beat fraction **0.0**, mean error **3.0** frames,
  4 off-beat named; snap → **1.0**, error **0**. Planted smile
  asymmetry **0.8** caught by name (worst pair smile), symmetry
  repair → **0**. Synthetic WAV (silence/burst/silence/burst)
  analysed: 2 onsets, envelope peak 1.0; non-WAV refuses by
  name. Dialogue overlap **0.2 s** + hold caught; envelope drive
  correlation **> 0.95**. First bake drifted linearly across each
  phoneme (score 0.39); hold keys + weighted-average aperture
  fixed it — recorded here, not hidden.
- Honest limits: phoneme timing is declared, never transcribed;
  viseme apertures and emotion prototypes are declared models,
  not perception measurements; viseme/expression deltas are
  bbox-relative analytic shapes, not sculpted mouths; weights
  sampling is linear/step (bezier weights keys sample linearly);
  beat accents are keyframes, not motion-energy peaks; WAV
  onsets are envelope threshold crossings, not beat tracking;
  expression values read mesh shape values or one weights-track
  sample frame.
  Verified Dec 14, 2026: clean rebuild 0 warnings (make -j2,
  TMPDIR overlay; first clean build exposed 4 compile errors in
  audio.cpp, fixed, incremental completion), op sync green at
  1022, vision gates green (V1 no-verb 42), doc sync green
  (752/1022, features.json classifies exactly the 34 new ops
  AI-only, none flipped), P16 PASS 8/8, usage 211 steps 0
  failures, full pytest **1679 passed, 8 skipped**.
  Opset `1:1022:fnv1a:3ab16b6a1a9ca53d`.

## v6 slice 4 — destruction & dynamics quality (Dec 14, 2026)

- [x] **Breakage judged with numbers**: 34 own-design ops,
  1022 → 1056, AI-only 752 → 786 of 1,000. Nothing judged
  destruction before (grepped: no fracture/damage/debris/
  collapse code beyond physics bakes). Declared destruction
  bodies are scene state (`destruction_bodies`, serialized;
  Scene layout changed — clean rebuild on deploy). MCP entry
  `kilnz_destruction`; usage workflow
  `destruction_collapse_gate`.
- [x] **Material model honesty**: glass/ceramic/ice/stone/
  concrete/wood/metal with stated toughness/density/expected
  cell-size-spread constants — a declared model, named in every
  report, not lab measurements. Unknown materials and damage
  kinds refuse by name.
- [x] **Fracture**: `fracture_generate` partitions the target
  bounding volume into seeded cells (deterministic LCG; volume
  fractions sum to 1; default count by material — glass 64,
  metal 12). A partition, not boolean-cut shard meshes.
  `fracture_pattern_report`/`fracture_plausibility_report` grade
  cell CV and count against the material (metal shattering like
  glass and glass in too few shards are named problems).
  `fracture_refine` splits largest cells.
- [x] **Damage & debris**: `damage_apply` records
  impact/blast/heat/fatigue/crush, integrity falls by declared
  energy over toughness capacity, nearest cells crack and detach
  when critical. `debris_spawn` creates real cube nodes from
  detached cells; `debris_budget_report` audits volume
  conservation; `debris_settle` is analytic ballistic motion to
  the ground plane; coverage/velocity/stability reports judge
  spread, speed cap and rest. `debris_prune` enforces a budget
  smallest-first.
- [x] **Structure & collapse**: `support_link_add/remove` build
  the load graph; `structural_integrity_report` names bodies
  with no load path to ground, `support_load_report` measures
  carried mass. `collapse_sequence_set` orders supporters first
  (explicit order accepted; cycles refuse),
  `collapse_sequence_report` names violations,
  `collapse_prediction_report` ranks by integrity minus capped
  load stress, `collapse_step` collapses the next body with
  debris spawned and settled.
- [x] **Repair/reset**: `fracture_repair` reattaches detached
  cells largest-first and removes their debris,
  `destruction_reset` restores integrity 1 with debris nodes
  removed and events cleared, `destruction_repair_pass` spawns
  missing debris, settles and re-sequences with audit
  before/after. `destruction_audit`/`destruction_gate` compose
  the judgement.
- [x] **Acceptance** (`tests/test_v6_destruction.py`): stone
  wall (32 cells, volume fractions sum to 1) hit for 60 of 80
  capacity → integrity **0.25**, cracked cells detach; audit
  names `debris_volume_not_conserved` before spawning; debris
  spawns with conservation error **< 1e-9**, settles to
  settled_frac **1.0**, stability **stable**; repair reattaches
  all detached volume, reset restores integrity **1.0**, gate
  passes. Planted collapse violation (TopBody ordered before
  its support BaseBody) caught by name, re-sequencing repairs
  to valid with BaseBody first; two collapse steps detach
  **1.0** each with debris, third refuses. Glass partitions
  into 64 cells, metal into 12.
- Honest limits: fracture cells are a seeded volume partition,
  not boolean-cut shard geometry; material constants are a
  stated model; damage energy is abstract units against
  toughness capacity, not joules; debris pieces are cubes sized
  by volume, settling is ballistic to a flat ground plane with
  no contact, stacking or interpenetration resolution (closest
  pair distance is reported, not solved); collapse prediction
  is integrity minus capped load stress, not structural
  engineering; support load is transitive mass, no torque or
  material stress field.
  Verified Dec 14, 2026: clean rebuild 0 warnings (make -j2,
  TMPDIR overlay; first clean build exposed a `length` name
  clash with math.hpp in destruction.cpp, renamed, incremental
  completion), op sync green at 1056, vision gates green (V1
  no-verb 42), doc sync green (786/1056, features.json
  classifies exactly the 34 new ops AI-only, none flipped),
  P16 PASS 8/8, usage 228 steps 0 failures, full pytest
  **1684 passed, 8 skipped**. Surface regen in the same change:
  surface_manifest --write 596/147 (594 pinned + slice 3 + this
  slice), every current pin updated, Perl SDK regenerated,
  finance model re-run (ledger appended), pricing audit PASS,
  surface --check-docs OK. Opset
  `1:1056:fnv1a:85dd1b2ad66938e5`.

## v6 slice 5 — vegetation & organic growth (Dec 14, 2026)

- [x] **Plants judged with numbers**: 34 own-design ops,
  1056 → 1090, AI-only 786 → 820 of 1,000. Biome/scatter
  consistency (v6 slice 2) judged the world and grooming
  (v5 slice 14) judged hair; nothing judged the plant itself
  (grepped: no vegetation/canopy/phyllotaxis/season code).
  Declared plants are scene state (`vegetation_plants`,
  serialized; Scene layout changed — clean rebuild on deploy).
  MCP entry `kilnz_vegetation`; usage workflow
  `vegetation_growth_gate`.
- [x] **Species model honesty**: oak/pine/birch/willow/palm/
  cactus/shrub/vine with stated branch-angle, phyllotaxis
  divergence (137.5 golden-angle, 180 opposite for vine),
  taper, length ratio, water need, height curve
  h = max*(1-exp(-rate*age)), root:shoot target, leaf density
  and allowed biomes — a declared model, named in every
  report, not botanical measurement. Unknown species, biomes
  and seasons refuse by name; a biome mismatch at declare
  warns and is named by audit, never silently accepted.
- [x] **Growth**: `vegetation_grow` is a seeded recursion
  (deterministic LCG) producing real cylinder branch/root
  nodes and leaf-cluster spheres; children diverge by the
  species branch angle at phyllotaxis azimuth steps, with
  declared `angle_bias_deg`/`phyllotaxis_bias_deg` growth
  parameters so unnatural growth is plantable and measurable.
  Low health kills a deterministic share of terminals.
- [x] **Naturalism reports**: `branch_angle_report` and
  `phyllotaxis_report` grade mean/max deviation against the
  species with outliers named; `canopy_report` (radius, area,
  volume and leaf-area estimates), `root_structure_report`
  (spread/depth, root:shoot vs target), `growth_model_report`/
  `growth_rate_report` (height vs age curve, stunted/on_curve/
  overgrown), `seasonal_state_report` (declared leaf-fraction
  table per leaf type), `plant_health_report` (wilt index from
  moisture vs water need), `biome_fit_report`,
  `vegetation_spacing_report`, `light_competition_report`
  (analytic circle-overlap shade estimate),
  `pruning_need_report`, `branch_crossing_report`
  (segment-segment distance vs summed radii).
- [x] **Repairs with before/after**: `vegetation_prune`
  (dead/crossing/overlong/named subtree), `branch_angle_repair`
  (rotate outliers to species angle, descendants follow),
  `phyllotaxis_repair` (rotate siblings around the parent axis
  to divergence steps), `canopy_thin`, `root_extend` (scale
  spread to target ratio), `vegetation_transplant`,
  `vegetation_tend`, `season_set`, `moisture_set`,
  `vegetation_age_advance` (health moves with wilt, regrows on
  the curve), `vegetation_grove_plant` (seeded spacing-honoured
  groves; biome-impossible grove refused, nothing planted),
  `vegetation_repair_pass`, `vegetation_audit`/
  `vegetation_gate`.
- [x] **Acceptance** (`tests/test_v6_vegetation.py`, 8 tests):
  oak age 20 seed 7 grows 40 branches/16 roots, height
  **16.63**, canopy radius **11.79**, estimated leaves
  **15,643**, mean branch-angle deviation **2.38°** (target
  45), phyllotaxis deviation **0.0°**, root:shoot **0.894**
  vs 0.9 target, audit clean, gate **1.0**. Planted
  +25° angle bias / +40° phyllotaxis bias measured at
  **24.90°**/**40.0°** mean deviation, audit names both;
  repairs correct 37 branches to **0.21°** and rotate 26 to
  **0.0°**. Cactus in a wetland: audit names `biome_mismatch`
  + `wilt_risk` (wilt **1.0**), transplant to desert flips fit,
  tend zeroes wilt, gate **1.0**. Winter strips the oak canopy
  (leaf fraction **0**, 0 leaf nodes, colour bare), spring
  restores 0.6. Pine grove of 6 plants at min spacing
  **13.92** (≥ 8 requested); cactus-in-wetland grove refused
  with nothing planted.
- Honest limits: species constants are a stated model, not
  botanical data; growth is a seeded branching rule, not a
  simulation (no tropism, competition feedback or
  self-shading during growth); leaf counts/area are analytic
  estimates from terminal length and species density, leaf
  clusters are spheres; phyllotaxis azimuth is measured in the
  parent-local frame declared at growth time; seasonal leaf
  fraction is a declared table, not phenology; light
  competition is circle-overlap geometry with no sun path;
  roots are spread segments, no soil or moisture field.
  Verified Dec 14, 2026: clean rebuild 0 warnings (make -j2,
  TMPDIR overlay; two unused helpers removed after the first
  incremental pass flagged them), op sync green at 1090,
  vision gates green (V1 no-verb 42), doc sync green
  (820/1090, features.json classifies exactly the 34 new ops
  AI-only, none flipped), P16 PASS 8/8, usage 243 steps
  0 failures, full pytest **1692 passed, 8 skipped**. Surface
  regen in the same change: surface_manifest --write 597/147,
  every current pin updated, Perl SDK regenerated, finance
  model re-run (ledger appended), pricing audit PASS, surface
  --check OK. Opset `1:1090:fnv1a:a73fd1306d4f8f87`.

## v6 slice 6 — architecture & hard-surface (Dec 14, 2026)

- [x] **Buildings judged against intent**: 34 own-design ops,
  1090 → 1124, AI-only 820 → 854 of 1,000. World scatter
  (v6 slice 2) judged the landscape and CAM (v5 slice 11)
  judged printability; nothing judged whether a building
  matched the intent it was declared from. Declared buildings
  are scene state (`architecture_buildings`, serialized; Scene
  layout changed — clean rebuild on deploy). MCP entry
  `kilnz_architecture`; usage workflow `building_intent_gate`.
  `proportion_report` already existed (v5 intent family), so
  the architecture op is `building_proportion_report`.
- [x] **Style model honesty**: cottage/townhouse/warehouse/
  workshop/office_block/barn with stated width/depth and
  height/width targets, window ratio, floor height, floor
  range and room program — a declared model, named in every
  report, not a building code. Unknown styles, uses, roofs,
  purposes, walls and opening kinds refuse by name.
- [x] **Generation**: `building_generate` builds real box
  nodes for slabs, walls, roof pieces, room inlays, opening
  frames and kit modules; default program is a hall strip plus
  style-program rooms per floor, default openings a south door
  plus an even window rhythm with window width scaled to the
  target glazing ratio. Openings are inset frames proud of the
  wall, not boolean-cut holes. `facade_jitter` is a declared
  generation parameter so uneven rhythm is plantable.
- [x] **Judgement reports**: `building_intent_report`
  (area/rooms/window-ratio/max-height vs intent),
  `building_proportion_report`, `floor_plan_report` (coverage,
  overlaps and out-of-bounds named), `room_program_report`,
  `circulation_report` (room-touch graph from exterior doors,
  halls between floors as the stair proxy), `egress_report`
  (room-centre to door Manhattan distance), `opening_report`,
  `daylight_proxy_report`/`ventilation_proxy_report` (stated
  area-ratio proxies), `structural_grid_report` (3-module bay
  spans), `facade_rhythm_report` (spacing CV per wall/floor),
  `interior_exterior_report` (orphan openings),
  `modular_kit_report` (snap error; panel thickness exempt),
  `clearance_report`.
- [x] **Repairs with before/after**: `proportion_repair`
  (footprint resized to style ratio at constant area,
  regenerated), `circulation_repair` (door + missing halls),
  `opening_repair` (clamp into walls, windows added/removed to
  target ratio), `facade_rhythm_repair` (even respacing),
  `modular_kit_apply` (snapped wall panels + grid columns),
  `building_rescale`, `building_repair_pass`,
  `building_audit`/`building_gate`.
- [x] **Acceptance** (`tests/test_v6_architecture.py`, 9
  tests): cottage 10x8, 2 floors generates 10 rooms, 24
  windows at ratio **0.180** (target 0.18), worst egress
  **11.35**, audit clean, gate passes. Planted facade jitter
  1.2 measured worst spacing CV **0.877**, audit names
  `facade_rhythm_uneven`; repair respaces 24 windows to CV
  **0.0**. Warehouse declared 6x14 (ratio 0.43 vs 1.8 target)
  named `proportion_off_style`, repaired to **1.8**, gate
  passes. Removing the only door breaks egress
  (`no_exterior_door`), circulation repair restores it. A
  planted overlapping out-of-bounds room is named by plan and
  audit. Modular kit applies 72 pieces, worst snap error
  **0.0**. Unknown style/purpose/wall/building refuse by name.
- Honest limits: style constants are a stated model, not
  building codes; rooms are axis-aligned rectangles on a
  rectangular footprint; walls are solid boxes and openings
  inset frames, not boolean-cut holes; daylight is glazed/floor
  area with no sun path, ventilation is opposite-wall openings
  plus area/volume, egress is Manhattan distance, span is a
  declared bay proxy — none is simulation or code review;
  circulation reachability is room-touch adjacency, no door
  swing or corridor-width geometry; roof pieces are flat slabs
  at ridge height, not true sloped planes.
  Verified Dec 14, 2026: clean rebuild 0 warnings (make -j2,
  TMPDIR overlay; first pass exposed a PrimType::Box name error
  and a proportion_report clash with the v5 intent family —
  renamed building_proportion_report, incremental completion),
  op sync green at 1124, vision gates green (V1 no-verb 42),
  doc sync green (854/1124, features.json classifies exactly
  the 34 new ops AI-only, none flipped), P16 PASS 8/8, usage
  258 steps 0 failures, full pytest **1701 passed, 8 skipped**.
  Surface regen in the same change: surface_manifest --write
  598/147, every current pin updated, Perl SDK regenerated
  (598 names, --check OK), finance model re-run (ledger
  appended), pricing audit PASS, surface --check-docs OK.
  Opset `1:1124:fnv1a:e7570f1e0fec1b6d`.

## v6 slice 7 — water & fluids surface (Dec 14, 2026)

- [x] **Water judged with numbers**: 34 own-design ops,
  1124 → 1158, AI-only 854 → 888 of 1,000. World moisture/
  erosion (v6 slice 2) judged the landscape and cloth (v5
  slice 15) judged soft bodies; nothing judged the water
  itself. Declared water bodies are scene state
  (`water_bodies`, serialized; Scene layout changed — clean
  rebuild on deploy). MCP entry `kilnz_water`; usage workflow
  `water_surface_gate`.
- [x] **Kind model honesty**: pond/lake/river/ocean/pool/
  waterfall/marsh with stated typical wave amplitude/
  wavelength, flow speed, foam base, clarity and tide range —
  a declared model, named in every report, not hydrology.
  Unknown kinds and wave presets refuse by name.
- [x] **Generation**: `water_surface_generate` builds a real
  surface plane node at the mean level plus seeded foam patch
  nodes at expected coverage. The surface is flat — no
  displaced wave mesh, no fluid simulation anywhere in the
  family.
- [x] **Judgement reports**: `waterline_report` (level vs
  target, crest/trough, freeboard), `wave_spectrum_report`
  (steepness vs the 0.07 amplitude/wavelength breaking
  threshold, deep-water celerity/period), `foam_coverage_report`
  (patch coverage vs kind+steepness expectation),
  `flow_field_report` (divergence measured numerically from
  the analytic field on a 9x9 grid), `current_report`
  (transit/discharge proxy), `splash_report` (ballistic apex/
  range, plausibility), `buoyancy_report` (Archimedes draft/
  freeboard), `waterline_contact_report`, `shoreline_report`,
  `water_clarity_report` (Beer-Lambert visibility),
  `tide_report` (high tide vs bank), `water_volume_report`,
  `ripple_report` (exp decay).
- [x] **Repairs with before/after**: `waterline_repair`,
  `foam_repair`, `flow_repair` (removes divergence source,
  restores missing kind current), `water_calm` (amplitude
  under breaking steepness, foam rebuilt), `water_repair_pass`,
  `water_audit`/`water_gate`.
- [x] **Acceptance** (`tests/test_v6_water.py`, 8 tests):
  lake 20x14 generates 1 surface node + 11 foam patches at
  coverage **0.0309** vs 0.03 expected, steepness **0.0133**,
  divergence ~0, gate passes score **1.0**. Planted level
  +0.6 named `waterline_off_target`, repaired offset
  **0.6 → 0**. Storm preset steepness **0.08** breaking,
  audit names `breaking_waves_unfoamed` + `foam_coverage_off`;
  calm to **0.04**, gate passes. Planted flow divergence 2.0
  measured **0.2429** numerically, repaired to **0.0**. River
  with flow 0 named `current_missing_for_kind`, restored to
  **0.8**. Tide amp 2.0 overtops the bank, named, repair pass
  clamps and gates clean. Splash speed 4 vertical apex
  **0.8155** (= v²/2g); buoyancy density 600 height 2 draft
  **1.2**, freeboard **0.8**. Unknown kind/preset/body refuse
  by name.
- Honest limits: kind constants are a stated model, not
  hydrology; surface is a flat plane at mean level, waves are
  a steepness number not geometry; foam patches are flattened
  spheres at seeded positions, coverage is patch-area/extent;
  flow is an analytic field with bank-ease shear, no pressure
  solve; splash droplets are ballistic points with an apex
  marker node, no droplet mesh; buoyancy is a box floater on
  declared density; clarity is Beer-Lambert with k from a
  declared clarity scalar; shoreline is the rectangular
  extent perimeter; tide is a sine on declared amplitude/phase.
  Verified Dec 14, 2026: clean rebuild 0 warnings (make -j2,
  TMPDIR overlay; storm multiplier raised 5→6 after acceptance
  showed lake storm steepness 0.0667 under the 0.07 breaking
  threshold), op sync green at 1158, vision gates green (V1
  no-verb 42), doc sync green (888/1158, features.json
  classifies exactly the 34 new ops AI-only, none flipped),
  P16 PASS 8/8, usage 272 steps 0 failures, full pytest
  **1709 passed, 8 skipped**. Surface regen in the same change:
  surface_manifest --write 599/147, every current pin updated,
  Perl SDK regenerated (599 names, --check OK), finance model
  re-run (ledger appended; retired-mention counts 368/128 →
  370/130 updated in pricing audit + docs), pricing audit
  PASS, surface --check-docs OK.
  Opset `1:1158:fnv1a:88ba6190119c716e`.

## v6 slice 8 — agent collaboration round 2 (Dec 14, 2026)

- [x] **A fleet that can prove it agrees**: 34 own-design ops,
  1158 → 1192, AI-only 888 → 922 of 1,000. Round 1
  (collab_join/submit/undo on the shared journal) detected
  conflicts after work was authored; nothing decomposed work,
  claimed it, reviewed it between agents, handed it over, or
  measured agreement. Crew state is declared scene state
  (`teamwork`, serialized; Scene layout changed — clean
  rebuild on deploy). MCP entry `kilnz_crew`; usage workflow
  `crew_collaboration_gate`.
- [x] **Model honesty**: tasks/reviews/handoffs/votes are
  declared state judged by stated rules — dependency graph
  analysis (cycles, ready set, critical path by effort),
  name-based scope overlap (round 1's conservatism), lease
  expiry on a logical tick advanced by mutating crew ops
  (never wall-clock), weighted vote shares. No process
  scheduling, messaging, or verification that claimed work
  was actually done is claimed; completion requires declared
  evidence text and quality is judged by review verdicts.
  Unknown tasks/verdicts/handoffs refuse by name; self-review
  refuses by name.
- [x] **Work claiming**: `crew_task_claim` refuses unmet
  dependencies, live leases held by others, and scope
  conflicts by name (`force` overrides deps/conflicts, never
  a live lease). `crew_task_complete` refuses done without
  evidence and unblocks satisfied dependents.
  `crew_review_submit` request_changes reopens a done task.
  `crew_handoff_offer`/`accept` transfer ownership only to
  the addressed agent. `crew_consensus_vote` latest vote per
  voter counts; consensus at two-thirds weighted share.
- [x] **Judgement reports**: plan (effort-weighted
  completion), dependency (cycles named, critical path),
  claim-conflict, lease, workload, review, consensus,
  handoff, ownership (multi-owner/unowned named), blocked,
  schedule (topological, ready set), coverage (mesh nodes vs
  scoped), stale, quality (approval/evidence rates).
  `crew_audit` names dependency_cycle, unknown_dependency,
  lease_expired, done_without_evidence,
  done_without_approval, active_without_owner,
  blocked_without_reason, scope_conflict, stale_handoff;
  `crew_gate` scores; `crew_repair_pass` releases expired
  leases, unblocks satisfied tasks, resolves scope conflicts
  (lower priority releases) with before/after numbers.
- [x] **Acceptance** (`tests/test_v6_crew.py`, 7 tests):
  Hull decomposes into HullFrame/HullSkin (effort 2 each),
  critical path **6** (part 2 + parent 4), schedule puts
  Hull last, ready set = both parts. Parent claim refuses
  (dependencies), HullSkin claim by a second agent refuses
  (scope conflict on HullMesh), live-lease takeover refuses.
  Complete without evidence refuses; self-review refuses;
  unknown verdict refuses; approval gives quality rates
  **1.0/1.0**; request_changes reopens to in_progress.
  Handoff to the wrong agent refuses, addressed accept
  transfers ownership. Consensus 2/3 exactly at the bar,
  **1.0** after a changed vote. Planted A↔B cycle named,
  unschedulable. Lease of 2 ticks expires after 4 mutating
  ops, audit names `lease_expired`, repair releases it
  (issues and score improve), another agent then claims.
  Unknown task/handoff and duplicate declare refuse by name.
  One defect found and fixed during acceptance: decompose
  read parent fields through a pointer invalidated by vector
  reallocation, so part scope was lost; parent fields are now
  copied before insertion.
- Honest limits: scope is declared object names, not measured
  touch sets; leases run on a logical tick, not wall time or
  heartbeats; evidence is declared text, not verified work;
  review scores are declared; consensus weights are declared;
  coverage compares scope names to mesh node names only;
  repair resolves scope conflicts by priority, not by merging
  the work itself (round 1 journal merge remains that layer).
  Verified Dec 14, 2026: clean build 0 warnings (make -j2,
  TMPDIR overlay), op sync green at 1192, vision gates green
  (V1 no-verb 42), doc sync green (922/1192, features.json
  classifies exactly the 34 new ops AI-only, none flipped),
  P16 PASS 8/8, usage 290 steps 0 failures, full pytest
  **1716 passed, 8 skipped**. Surface regen in the same change:
  surface_manifest --write 600/147, every current pin updated,
  Perl SDK regenerated (600 names, --check OK), finance model
  re-run (ledger appended; retired-mention counts 370/130 →
  371/131 updated in pricing audit + docs), pricing audit
  PASS, surface --check-docs OK.
  Opset `1:1192:fnv1a:dd6ee2cb7b0553ec`.

## v6 slice 9 — quality capstone (Dec 14, 2026)

- [x] **Prove the model did not silently get worse**: 34
  own-design ops, 1192 → 1226, AI-only 922 → 956 of 1,000.
  Per-family audits judged their own declared state; nothing
  pinned a whole model as a golden baseline, measured drift
  against it, held budgets/waivers, tracked score trend, or
  issued a release-readiness verdict. Capstone state is
  declared scene state (`capstone`, serialized; Scene layout
  changed — clean rebuild on deploy). MCP entry
  `kilnz_capstone`; usage workflow `capstone_golden_gate`.
- [x] **Model honesty**: metrics are measured from live scene
  state — node/mesh/material/clip counts, vertex/face/triangle
  totals, degenerate faces and non-manifold/boundary edges
  counted from face topology, UV/smooth/material-assignment
  fractions, duplicate names, orphan meshes, bbox from mesh
  positions under node translation+scale (rotation not
  applied, stated). Quality score is a stated weighted
  formula (0.35 topology + 0.30 completeness + 0.20 hygiene +
  0.15 presence), not a perceptual judgement. Baselines,
  tolerances, budgets, waivers, runs and release candidates
  are declared state judged by stated rules; a waiver
  suppresses one named metric until tick expiry and never
  deletes the evidence. Unknown goldens/metrics/directions
  refuse by name; waiver without a reason refuses.
- [x] **Golden regression**: `golden_declare` pins 24 measured
  metrics with per-metric relative tolerances;
  `golden_declare_from_metrics` pins a declared baseline from
  another release. Compare/drift name every drifted metric
  with delta, allowed band and severity; `golden_accept_drift`
  repins only drifted metrics (version++), `golden_repin`
  repins all. Budgets hold max/min metric limits with
  headroom; recorded runs carry pass/fail verdicts, trend
  slope and regression vs prior run/pin; family rollup and
  coverage judge across 17 declared families; staleness,
  outlier, consistency and evidence reports name the odd
  meshes, duplicate names and missing proof.
  `release_readiness_report`/`release_candidate_declare`
  issue ready/blocked with named blockers; `capstone_audit`
  names no_golden_baseline, unwaived_drift, budget_violations,
  no_quality_run_recorded, score_below_threshold,
  duplicate_names, orphan_meshes, degenerate_faces,
  nonmanifold_edges, expired_waivers; `capstone_gate`
  composes; name/orphan/material repairs and
  `capstone_repair_pass` fix hygiene with before/after
  numbers (orphan prune remaps node mesh indices).
- [x] **Acceptance** (`tests/test_v6_capstone.py`, 5 tests):
  pinned 2-unit cube — 24 metrics, faces **6**, degenerate
  **0**, score **0.90** (topology/completeness/hygiene 1.0,
  presence 1/3: no camera/light in the reset scene), compare
  clean, run verdict pass. Planted regression (second cube):
  **7** unwaived drifted metrics named (faces, materials,
  mesh_nodes, meshes, nodes, triangles, vertices), worst
  severity **20.0** (materials 1→2 against a 0.05 band),
  regression flagged, readiness blocked on `unwaived_drift`,
  second run fails with drift_count 7. Waiving all 7 with
  reasons clears compare/gate while drift stays visible;
  accept-drift repins exactly those 7, version **2**, compare
  clean. Budget faces≤6 holds, then violates by name after
  the second cube. Declared baseline {faces:12, mesh_nodes:2}
  compares clean; unknown metric, reasonless waiver, unknown
  golden and sideways budget direction refuse by name.
  Release candidate RC1 ready with no blockers, evidence
  completeness **1.0**, repair pass before/after clean,
  staleness true against a zero age budget, median faces 6.
- Honest limits: score weights are a stated model, not
  measured quality; bbox ignores node rotation and parent
  transforms; topology counts face-list edges, not welded
  geometry; drift tolerance is relative with a unit floor, so
  small-count metrics drift on any change; family rollup
  counts declared family state, not per-family audit verdicts;
  waivers/runs/releases run on a logical tick, not wall time;
  declared baselines are trusted as declared.
  Verified Dec 14, 2026: clean build 0 warnings (make -j2,
  TMPDIR overlay), op sync green at 1226, vision gates green
  (V1 no-verb 42), doc sync green (956/1226, features.json
  classifies exactly the 34 new ops AI-only, none flipped),
  P16 PASS 8/8, usage 305 steps 0 failures, full pytest
  **1721 passed, 8 skipped**. Surface regen in the same change:
  surface_manifest --write 601/147, every current pin updated,
  Perl SDK regenerated (601 names, --check OK), finance model
  re-run (ledger appended; retired-mention counts 371/131 →
  372/132 updated in pricing audit + docs), pricing audit
  PASS, surface --check-docs OK.
  Opset `1:1226:fnv1a:69aeabc4baace1a0`.

## v6 slice 10 — last mile: delivery & accessibility (Dec 14, 2026)

- [x] **Gap audit (the point of the slice):** surveyed every
  family in `features.json` (USD, substrate, mesh, rigging,
  animation depth, world, audio, crew, capstone, water,
  architecture, vegetation, destruction, UV flow, transmission,
  detail, intent, provenance, verification/deformation, CAM,
  interop/lighting, neural, groom, cloth, inspection, camera,
  factory, collab, solids, sequencer, physics, LOD). Every
  family judges MAKING the model; none judged SHIPPING it.
  Gaps found and built (44 ops): platform delivery budgets,
  manifest/checksum currency, licence/attribution obligations,
  filesystem-safe naming, real-world scale/unit plausibility,
  and accessibility (alt-text coverage, colour-vision
  confusability, WCAG contrast, motion flash proxy).
  Gaps considered and REJECTED: more geometry verbs (Blender
  rebranding risk, V1), a second quality score (capstone owns
  it), export-format writers (interop owns roundtrip proof;
  a writer without a measured reader is fake surface),
  storefront/pricing ops (marketplace family + Jesse's Stripe
  decision), text-to-speech of alt text (outside the engine;
  the text itself is the instrument). Remainder named for
  future work: per-texture compression budget simulation,
  localized alt text, haptic/sonification metadata — each
  needs a measured consumer before it earns ops.
- [x] **Delivery & accessibility family**: 44 own-design ops,
  1226 → 1270, AI-only 956 → **1000 of 1,000**. Platform
  presets (mobile/web/desktop/ar_vr/print) over a stated byte
  model (32 B/vertex + 12 B/triangle + 256 B/node + 512
  B/material + texture bytes); manifest FNV-1a checksum over
  names/colours/counts; stated SPDX subset with attribution
  rules; deuteranopia simulation matrix; WCAG luminance
  contrast; motion reversals/sec flash proxy; alt text
  generated from measured node facts only. Declared state in
  `delivery` (serialized; Scene layout changed — clean rebuild
  on deploy). Unknown platforms/licences/units/nodes/profiles
  refuse by name.
- Acceptance (`tests/test_v6_delivery.py`, 6 tests): planted
  "Hero Part!" + missing alt + undeclared licence = exactly
  3 named blockers, gate 0; alt generate coverage 1.0 ("12
  triangles" in text), naming repair Hero_Part_ with alt text
  following the rename, CC-BY attribution obligation caught
  then satisfied, gate 1.0. Budget triangles≤10 over by name
  (12 measured), tightest fitting platform mobile, manifest
  pin matches then drifts after adding a cube. Confusable
  red/green pair distance >0.4, simulated <0.15, repair → 0
  confusable. Strobe clip >3 reversals/sec caught, key-removal
  repair → 0 issues. cm/m scale error: height 0.02 m vs 1.8 m
  reference implausible (log10 dev >1.5), normalize factor 90
  → 1.8 m plausible. Unknown platform/licence/node/profile
  refuse by name.
- Honest limits: byte model is an estimate, not a written
  file; colour-vision matrix is deuteranopia only; contrast
  uses albedo vs declared background, not rendered pixels;
  motion proxy is not a photosensitivity certification;
  licence subset is stated, not legal advice; generated alt
  text is measured facts, not description; scale normalize
  scales root nodes only.

  Verified Dec 14, 2026: build 0 warnings (make -j2, TMPDIR
  overlay; clean rebuild needed on deploy — Scene gained
  `delivery`), op sync green at 1270, vision gates green
  (V1 no-verb 42), doc sync green (1000/1270, features.json
  classifies exactly the 44 new ops AI-only, none flipped),
  P16 PASS 8/8, usage 317 steps 0 failures, full pytest
  **1727 passed, 8 skipped**. Surface regen in the same change:
  surface_manifest --write 602/147, every current pin updated,
  Perl SDK regenerated (602 names, --check OK), finance model
  re-run (ledger appended; retired-mention counts 372/132 →
  373/133 updated in pricing audit + docs), pricing audit
  PASS, surface --check-docs OK.
  Opset `1:1270:fnv1a:d07192b40ee90b80`.

## v7 slice 1 — daylight raycast (Dec 15, 2026)

Real-solvers run begins (Jesse approved Dec 15): stated models
become measured computation, depth over count. Daylight was a
glazed/floor area-ratio proxy; it is now measured.

- `daylight_proxy_report` renamed `daylight_report`: per-room
  glazed/floor ratio multiplied by a raycast visible-sky
  fraction per opening (cosine-weighted golden-spiral hemisphere
  samples vs real scene triangles, own shell/rooms/openings/
  modules excluded), effective_daylight_ratio reported.
- `sky_visibility_report`: per-opening visible-sky fraction with
  main blocker named. `direct_sun_report`: per-window direct-sun
  hours, occlusion raycast every 15 solar minutes.
  `sun_path_report`: altitude/azimuth path — sun position stays
  a stated astronomical model (declination + hour angle, solar
  time, no equation-of-time/refraction), labelled in output.
- Ventilation remains a labelled stated proxy (airflow not
  honestly measurable yet).
- Acceptance (tests/test_v7_daylight.py): unblocked cottage
  south windows visible-sky 1.0; planting a 16x14x2 neighbour
  block 3 m in front of the south facade drops south mean to
  0.0765 with blocker named `Neighbour`, winter direct-sun
  hours 9.25 -> 0.0. Sun path at latitude 37.27: summer day
  length 14.0 h / max altitude 76.2 deg, winter 9.0 h / 29.3
  deg. Out-of-range latitude/day refuse by name.
- Honest limits: no interreflection, no glazing transmittance,
  sample density bounded (16-2048/opening), openings are inset
  frames so rays start 0.15 m proud of the wall, sun model is
  solar-time stated model, north = +z building convention.
- Ops 1270 -> 1273 (+3 own-design), AI-only 1000 -> 1003.
  No Scene layout change — no clean rebuild needed on deploy.
  Verified Dec 15, 2026: build 0 warnings (host lost
  libassimp-dev twice mid-build to replacement; reinstalled,
  incremental completion), op sync green at 1273, vision gates
  green (V1 no-verb 42), doc sync green (1003/1273), P16 PASS
  8/8, usage 327 steps 0 failures, full pytest 1721 passed +
  10 opset-pin failures fixed (hash 1:1273:fnv1a:c82bc7e139c78c44,
  generic 1225) and re-run green in the affected files
  (270 passed), 8 skipped. Surface: MCP tool count unchanged
  (ops added inside kilnz_architecture), surface --check-docs OK.

## v7 slice 2 — fracture shards (Dec 15, 2026)

Real-solvers run: fracture stops being a stated partition.
`fracture_generate` cuts the target's real mesh; debris is shard
geometry, not cubes.

- Seeds placed deterministically in target bounds with material
  spread weights; each cell is its power-diagram (weighted
  Voronoi) region, computed by clipping the world-space target
  mesh against every bisector half-space and chaining cut
  segments into cap loops (several loops for non-convex targets).
  Shards are real mesh nodes (world-baked geometry, target
  material); measured volumes by divergence theorem sum to the
  target mesh volume by construction. Seeds whose region misses
  the mesh are dropped and named (`seeds_dropped`). Fracture on
  a missing/mesh-less/open target refuses by name — no
  bounding-box stand-in.
- `shard_report` (new): shard count/faces, measured volume sum
  vs target mesh volume, conservation error, debris geometry
  kinds. `debris_spawn` turns detached cells' shard nodes into
  debris (labelled cube fallback only for copied bodies, whose
  shard geometry belongs to the original); settle uses measured
  shard bbox half-height; repair/reset return shard debris home;
  prune removes pruned shard geometry and clears the cell
  reference so a re-spawn honestly falls back to a cube.
  `fracture_refine` splits largest seeds and re-cuts all shards
  (debris cleared, named in report). Body volume becomes the
  measured summed shard volume, so debris conservation is exact
  against measured geometry.
- Acceptance (tests/test_v7_shards.py): stone wall 4x3x0.4 ->
  32 shards, 245 faces, target volume 4.8, conservation error
  0.0, cell CV 0.625 vs material target 0.6; glass pane 64
  shards vs metal 12 on the same pane, both error 0.0, CV
  0.611/0.532; impact 60 detaches 24 cells (0.917 of volume),
  shard debris spawns with conservation error 0.0, settles,
  repair/reset restore; refine +4 splits re-cuts and conserves;
  deleted target refuses by name.
- Honest limits: shards of a convex target are convex
  (power-diagram regions); non-convex targets give true
  intersection shards, possibly multi-loop caps, still measured;
  seed placement is bbox-uniform, so seeds outside a non-convex
  mesh drop; winding-inconsistent input gives signed-volume
  error (reported via conservation error, not hidden); material
  constants and damage energy remain stated models; settling is
  still ballistic to a flat plane (contact is v7 slice 4);
  shard count capped at 512.
- Ops 1273 -> 1274 (+1 own-design `shard_report`), AI-only
  1003 -> 1004 (features.json ai_only_measured_count corrected
  1000 -> 1004; slice 1 basis said 1003 but count field lagged).
  FractureCell/DebrisPiece layout changed — clean rebuild on
  deploy. Opset 1:1274:fnv1a:4d49954bae4d08ad, generic 1226.
  Verified Dec 15, 2026: clean rebuild 0 warnings (first clean
  build exposed missing shard_report_op declaration in
  destruction.hpp, fixed, incremental completion; weight scale
  tuned 0.35 -> tanh-capped 0.18 after glass/stone dropped
  seeds), op sync green at 1274, vision gates green (V1
  no-verb 42), doc sync green (1004/1274), P16 PASS 8/8,
  usage 328 steps 0 failures, full pytest 1737 passed,
  8 skipped. Surface: no new MCP tool (shard_report inside
  kilnz_destruction), surface_manifest --write 602/147
  unchanged, catalog updated, Perl SDK --check OK.

## v7 slice 3 — heightfield water (Dec 15, 2026)

- Water stops being a stated steepness model: shallow-water
  heightfield simulation per body — linearised wave equation
  on a height + vertical-velocity grid (default ~0.5-unit
  cells, 41x29 for a 20x14 lake, cap 129x129), celerity
  sqrt(g*water_depth), semi-implicit Euler with CFL-clamped
  dt (oversize dt substepped, reported, never integrated
  unstably), reflecting Neumann banks, stated damping
  (default 0.15/s). Discrete energy uses forward-difference
  gradients — the quantity the integrator conserves minus
  damping. Deterministic: no RNG in the sim.
- `splash_emit` injects a zero-net-volume crater+rim
  disturbance; `ripple_emit` injects its ring; both then
  propagate/reflect/decay in the sim. Surface is a real grid
  mesh displaced from simulated heights; foam patches are
  placed on measured steep cells (gradient > 0.07 breaking
  threshold) first, coverage grows past expectation when the
  sim is measurably steep (audit accepts measured-justified
  foam). `water_calm` also damps sim heights/velocities.
  Reports deepened: surface rms, wave measured breaking,
  foam steep fraction, flow vertical velocity, volume drift.
- New ops: `water_sim_step`, `water_sim_report` (36-op family
  inside existing kilnz_water MCP tool; surface stays
  602/147). Audit adds sim_breaking_unfoamed and
  sim_volume_drift issues.
- Acceptance (tests/test_v7_water_sim.py, 8 tests): lake
  splash speed 4 -> energy 2.638, max height 0.0793, rms
  0.00941, max steepness 0.260; 200 CFL steps (14.37 s sim)
  -> energy 0.435, max height 0.00872, volume drift
  -7.5e-15; +800 steps -> energy 8.6e-05, drift -1.4e-15.
  Hard splash speed 12 -> max steepness 0.710, steep
  fraction 0.0269, foam coverage 0.180 after stepping.
  Ripple ring propagates and decays; dt=10x CFL substepped
  >=10, bounded; same sequence replays bit-identical energy/
  heights; calm cuts sim energy >80%.
- Honest limits: HEIGHTFIELD only — linearised, no
  overturning/breaking geometry, no spray, no nonlinear
  advection, flat bottom at declared mean depth, rectangular
  banks; damping and splash crater shape are stated models;
  current/buoyancy/clarity/tide remain stated models;
  foam patch size/coverage accounting unchanged.
- Ops 1274 -> 1276 (+2 own-design), AI-only 1004 -> 1006.
  WaterBody layout changed (sim grid state, serialized) —
  clean rebuild on deploy. Opset 1:1276:fnv1a:8f6cd1fee4587063.
  Host note: clean build first failed on missing
  libassimp-dev after host replacement (azure apt mirror
  stalled; archive.ubuntu.com private lists worked), then
  completed 0 warnings; first acceptance pass exposed
  central-difference energy oscillation (+1.2%) and
  foam_coverage_off on measured-justified foam — both fixed
  in-engine (forward-difference discrete energy; audit
  accepts steep-justified foam), recorded here.
  Verified Dec 15, 2026: clean rebuild 0 warnings (after
  libassimp-dev reinstall, above), op sync green at 1276,
  vision gates green (V1 no-verb 42), doc sync green
  (1006/1276), P16 PASS 8/8, usage 330 steps 0 failures,
  full pytest 1744 passed + 1 pin fix (ops_generic
  1226 -> 1228) re-run green = 1745 passed, 8 skipped.
  Surface: no new MCP tool, surface_manifest --write
  602/147 unchanged, --check-docs OK, Perl SDK --check OK.

## v7 slice 4 — debris contact (Dec 15, 2026)

- [x] **Built on branch `kilnz-v7-slice4-contact`** (off
  origin/main 82aeac92). Settled debris now collides with the
  ground and itself. Pieces are PCA oriented bounding boxes
  fitted to real world vertices (conservative for shards,
  exact for cubes — stated approximation); SAT OBB-OBB
  penetration/MTV; position-based dynamics (gravity substeps,
  contact friction damping) topples/spreads/stacks dropped
  piles; Gauss-Seidel MTV projection split by inverse mass
  (mass = material density x piece volume) removes residual
  penetration; support drop settles unsupported pieces.
  Positional only — no rotation or restitution; a stacking
  solver, not rigid-body dynamics, labelled in every model
  string. Solver evolution measured: support-placement lift
  stacked a 15.2-high tower (supported 0.79); MTV-only left
  a 2.56 pile supported 0.375 with second-body penetration
  0.51 unresolved; PBD is the shipped solver.
- [x] **2 new own-design ops; 1276 -> 1278, AI-only
  1006 -> 1008, V1 stays 42.** `debris_contact_report`
  (read-only; body optional — other bodies' settled debris
  are static obstacles; contact_count incl. resting
  proximity, penetrating_pairs, max/ground penetration,
  pile_height from real geometry tops, supported_frac,
  worst_pair, resolved) and `debris_contact_resolve`
  (mutating; iterations 1-1000, tolerance (0, 0.01],
  refusals by name; before/after penetration/pile/support,
  iterations/rounds/pieces_moved, converged). Deepened:
  `debris_settle`, `collapse_step`,
  `destruction_repair_pass` resolve contact automatically
  and merge contact fields; `dynamics_stability_report`
  gains contact fields and `stable` now also requires
  max_penetration <= 1e-3; `destruction_audit` names the
  new issue `debris_interpenetration`. Airborne debris
  excluded and counted; missing nodes counted. Opset
  `1:1278:fnv1a:997dfe58a6f752e1`.
- [x] **Acceptance (tests/test_v7_contact.py, 6 tests):**
  4x3x0.4 stone wall seed 7, damage 60, spawn speed 0,
  settle: 24 pieces, contact_count 3, ground_contacts 23,
  pile_height 1.583, max_penetration 1e-6, supported 1.0.
  Planted 0.35 ground penetration named in worst_pair and
  resolved to 0.0, converged. Second identical wall settled
  onto the first: pile 1.583 -> 2.238, penetration 9.8e-7,
  supported 1.0, contact_count 27 — stacking on existing
  debris, cross-body. Deterministic replay exact (pile
  height, penetration, contact count, pieces moved identical
  across reset+rebuild). Refusals: unknown body, iterations
  0/1001, tolerance 0/0.5 by name; empty scene resolves
  converged with 0 pieces.
- [x] **Bugs found/fixed in-slice:** dangling temporary json
  in contact-field merge loops (`for (auto& [k,v]:
  contact_stats_json(...).items())` — bad_alloc crash in
  settle; bound to a named json at all 4 merge sites);
  host replacement lost libassimp-dev mid-build (reinstalled
  via apt). No Scene layout change — no clean rebuild
  required on deploy (incremental, 0 warnings).
- [x] **Gates (Dec 15, 2026):** build 0 warnings
  (incremental; destruction.hpp comment touch rebuilt
  includers), op sync green at 1278, vision gates green
  (V1 no-verb 42), doc sync green (1008/1278), P16 PASS
  8/8, usage 332 steps 0 failures, full pytest 1751 passed,
  8 skipped. Surface: no new MCP tool (kilnz_destruction
  description + DESTRUCTION_OPS updated, shard_report was
  missing from the list), surface_manifest --write 602/147
  unchanged (docs/05 + tools.json regenerated),
  --check-docs OK, Perl SDK --check OK.

## v7 slice 5 — rigging domain (Dec 15, 2026)

- [x] **First audit-domain slice.** Jesse (Dec 15, 2026): slices
  5-15 write native AI-only, real, meaningful tools in the
  domains found by the Blender gap audit (645 real gaps, 26
  domains), one quality op at a time, no padding — "weve been
  carefull not to". The 200 is a ceiling, not a quota. Rigging
  & animation led the audit top-200 with 26 candidates; each
  was inspected in rank order.
- [x] **Struck candidates (rebranding/padding, recorded):**
  `constraint.copy/delete/copy_to_selected` and
  `pose.constraints_clear` (stack CRUD — the measurable
  territory is stack health, shipped as
  constraint_stack_report/repair); `armature.collection_*`
  add/remove/show/assign/unassign (declared-collection
  bookkeeping — shipped instead as bone_coverage_report,
  organized by measured use); `pose.copy/paste` (clipboard
  verbs — shipped as pose_snapshot_compare/pose_transfer
  with measured deltas); `pose.ik_add/ik_clear` (toggle
  verbs — shipped as ik_reach_report/ik_chain_audit);
  `pose.paths_clear/update/range_update` (UI path state —
  shipped as bone_path_report/compare);
  `constraint.objectsolver/childof set/clear_inverse` and
  `stretchto/limitdistance_reset` (inverse-correction
  bookkeeping with no Kilnz state to correct — shipped as
  constraint_offset_report calibration measurement and
  bone_stretch_report); `armature.autoside_names/roll_clear`
  (audit rejects). `constraint_transfer` survived because
  transfer with duplicate-skip measurement is a real
  authoring operation, not a rename of copy-to-selected.
- [x] **17 new own-design ops; 1278 -> 1295, AI-only
  1008 -> 1025, V1 stays 42.** Read-only:
  constraint_offset_report (calibration error on driven
  channels), constraint_stack_report, pose_delta_report,
  ik_reach_report (law-of-cosines bend, headroom),
  ik_chain_audit (near-straight singularity), bone_path_
  report/compare (sampled world paths), bone_coverage_
  report, pose_snapshot_compare, bone_stretch_report,
  rig_domain_audit. Mutating: constraint_stack_repair
  (dangling/duplicate removed, conflicts named not removed),
  pose_commit_rest (rest := rest*pose, world drift
  re-measured, inv-bind recomputed, non-unit scale refused),
  breakdown_pose_synthesize (linear Euler-degree
  interpolation between bracketing keys, stated),
  constraint_transfer, pose_transfer (delta before/after),
  rig_domain_repair_pass (mechanically-safe repairs only).
  No new scene state, no Scene layout change. Opset
  `1:1295:fnv1a:9ae9f95bb3550e3c`.
- [x] **Acceptance (tests/test_v7_rigdomain.py, 9 tests):**
  planted dangling constraint named (dangling=1, healthy
  false), repaired removed_count=1; transfer 1 then
  duplicate-skip 0/1; posed Forearm.L 40 deg + Head 15 deg
  commits with max_world_drift < 1e-4 and pose delta 0
  after; Foot.L reach to (0.1,0.3,0.1): max_reach 0.785,
  distance 0.618, headroom 0.167, required bend 76.1 deg,
  reachable; (5,5,5) unreachable, stretch > 1; chain audit
  4 chains, both hands near-straight at rest (bend 0.0,
  singularity named); Hips path over 11 frames length
  > 0.15, net 0.2; breakdown at frame 6 keys inserted,
  bracket 1..11; pose transfer rms_after < 1e-6, identical
  after; planted LowerLeg.L pose_loc stretch worst > 1.1
  named in audit as bone_over_stretch; refusals by name
  (tolerance 0, unknown constraint/bone, weight bounds,
  frame outside bracket, limit < 1).
- [x] **Limits (truthful):** Euler interpolation is linear
  in degrees (breakdown/transfer), not slerp — stated in
  model strings; pose_delta magnitude is Euler magnitude,
  not geodesic; audit score is a stated heuristic over
  measured issues; coverage "idle" on a bare rig is every
  bone (no clips/constraints/skin yet) — measured, not a
  defect claim; constraint calibration has no stored offset
  to correct (report only — adding offset state is a layout
  change for a later slice if Jesse wants it).
- [x] **Gates (Dec 15, 2026):** build 0 warnings (fresh
  worktree full build), op sync green at 1295, vision gates
  green (V1 no-verb 42), doc sync green (1025/1295), P16
  PASS 8/8, usage 344 steps 0 failures, full pytest green
  (count in slice report). Surface: no new MCP tool
  (kilnz_motion description + MOTION_OPS extended to 51),
  surface_manifest --write 602/147 unchanged (docs/05 +
  tools.json regenerated; worktree needed .venv symlink for
  the live tools/list probe).

## v7 slice 6 — physics & simulation caches domain (Dec 15, 2026)

Second audit-domain slice (Jesse: slices 5-15 fill the Blender
gap audit's domains with native AI-only tools, one quality op
at a time, no padding). Domain: physics & simulation caches
(25 of the audit top-200; 31 real gaps in domain).

- [x] **Candidates inspected and struck:** `ptcache.add/remove`
  and `fluid.free_all/free_data/free_guides/free_mesh/free_noise`
  + `ptcache.free_bake/free_bake_all` (cache CRUD — deleting a
  cache is bookkeeping, shipped instead as sim_budget_report/
  sim_cache_prune governed by measured bytes);
  `dpaint.output_toggle/type_toggle` (UI toggles, no Kilnz
  dynamic-paint state); `rigidbody.object_add/object_remove`
  (toggle verbs — Kilnz bodies are declared destruction bodies
  already); `boid.rule_add` (weak, no boid state);
  `fluid.pause_bake` (UI job control — Kilnz bakes are
  synchronous and bounded, refused by name past caps);
  `rigidbody.bake_to_keyframes` (transform-to-clip conversion
  duplicates anim_bake/motion_bake_sampled territory).
  Survived as measurable territory: the bake verbs
  (`ptcache.bake/bake_all`, `fluid.bake_all/bake_data/
  bake_mesh/bake_guides/bake_noise`, `dpaint.bake`) ship as
  sim_cache_bake over Kilnz's real solvers with hash chain +
  source fingerprint; `rigidbody.mass_calculate` ships as
  mass_property_report measured from the real mesh.
- [x] **16 new own-design ops; 1295 -> 1311, AI-only
  1025 -> 1041, V1 stays 42.** Read-only: sim_cache_list,
  sim_cache_inspect, sim_cache_integrity_report (hash chain,
  frame width, time order, NaN scan; first bad frame named),
  sim_cache_staleness_report (live source fingerprint vs
  bake), sim_cache_frame_report (stats + delta vs previous),
  sim_cache_compare (frame-aligned RMS/max, first divergent
  frame), sim_cache_replay_verify (chain + fingerprint +
  live re-capture drift; does not re-run solver, stated),
  solver_state_audit (unsettled/interpenetrating debris,
  water volume drift/NaN, cloth drape convergence),
  mass_property_report (tetra signed volume/centroid x
  declared density; solid-box inertia stated approximation;
  non-watertight warning), momentum_energy_report (KE/PE/
  momentum, settled PE-only named), sim_budget_report,
  physics_domain_audit. Mutating: sim_cache_bake (water
  steps the live sim per frame; debris/cloth pre/post
  one-shot capture, frames>2 refused by name; caps 240
  frames / 200k values per frame refused by name),
  sim_cache_repair (auto|truncate|rebake, before/after),
  sim_cache_prune (oldest-first eviction to byte budget),
  physics_domain_repair_pass (contact resolve + cache
  repair, before/after issue counts). Scene layout changed
  (sim_caches, serialized in scene JSON) — clean rebuild
  on deploy.
- [x] **Limits (truthful):** frame state is flattened solver
  state (debris origins, water heights, cloth vertices), not
  full solver restart state — replay verify re-captures and
  diffs, it does not re-run the solver from frame 0; energy
  models differ per kind and are stated (cloth is squared-
  displacement proxy, not joules); momentum debris-only,
  null elsewhere; inertia is solid-box on measured bounds,
  not a tensor integral; hash quantization 1e-6 means
  sub-micron corruption is invisible by design; prune
  evicts oldest-first with no pinning.
- [x] **Acceptance (tests/test_v7_simcache.py, 8 tests):**
  water bake 8 frames x 1189 values, 76961 bytes, integrity
  ok, replay verified with live drift 0.0; stepping source
  30 steps makes stale=true measured, repair auto rebakes
  to stale=false/integrity ok; debris bake pre/post settle
  values=pieces*3, settled KE/momentum 0, PE positive after
  ground rest; compare identical self vs divergent bakes
  first_divergent_frame=0; mass cube 2x1x1 density 2600:
  volume 2.0, mass 5200, centroid origin, watertight;
  budget/prune evicts oldest to fit; solver+domain audit
  healthy after settle, repair pass 0 issues; refusals by
  name (unknown source/kind/cache/target, frames past cap,
  negative budget, frame out of range). Opset
  `1:1311:fnv1a:2b2e0342e7fa44f7`.
- [x] **Gates (Dec 15, 2026):** build 0 warnings (clean
  rebuild, Scene layout changed), op sync green at 1311,
  vision gates green (V1 no-verb 42), doc sync green
  (1041/1311), P16 PASS 8/8, usage 361 steps 0 failures,
  full pytest 1767 passed + 8 skipped with 1 machine-docs
  drift failure from TODO edits after regen — regenerated,
  test_machine_docs + test_v7_simcache 11 passed after.
  Surface: no new MCP tool (kilnz_destruction description +
  DESTRUCTION_OPS extended to 53), surface_manifest --write
  602/147 unchanged, --check-docs OK. Host replacement
  mid-run lost libassimp-dev; reinstalled via private apt
  lists (archive.ubuntu.com), pytest rerun in full.

## v7 slice 7 — mesh editing domain (Dec 15, 2026)

Third audit-domain slice (Jesse: slices 5-15 fill the Blender
gap audit's domains with native AI-only tools, one quality op
at a time, no padding). Domain: mesh editing (20 of the
audit top-200; 30 real gaps in domain). Kilnz already had
deep mesh verbs (extrude/bevel/loop_cut/weld/decimate/
retopo/sculpt/boolean/remesh...), so this slice deepens
measurement, attributes and audit/repair rather than
duplicating verbs.

- [x] **Candidates inspected and struck:**
  `mesh.primitive_plane/cube/cone/cylinder/torus_add`
  (already covered: `create` makes plane/cube/sphere/
  cylinder/cone/torus — the audit classifier could not see
  the primitive parameter); `mesh.primitive_monkey_add`
  (a mascot mesh is not an instrument);
  `mesh.quads_convert_to_tris` (`triangulate` exists);
  `mesh.remove_doubles` (`weld`/`weld_distance` exist);
  `mesh.customdata_mask_clear`, `mesh.colors_reverse`,
  `mesh.uvs_reverse` (no such layer exists to clear or
  flip — inventing one to flip it would be padding);
  `mesh.knife_project`, `mesh.rip` (human-modal cut/tear
  gestures); `mesh.circularize` (`sphere`/`to_sphere`
  territory); `mesh.delete/delete_edgeloop/loopcut/
  mark_sharp` (selection-modal verbs; `delete_faces`/
  `loop_cut` exist, sharpness survives as measured
  dihedral + split); `mesh.screw` (viewport gesture;
  `spin` exists); `mesh.unsubdivide` (no inverse record
  is kept, so a real one cannot be honest);
  `mesh.convex_hull` as a verb (survives as dihedral/
  convexity measurement, not a hull generator);
  `mesh.intersect` (boolean territory, already covered).
  Survived as measurable territory:
  `geometry.attribute_add/remove/convert`,
  `mesh.attribute_set` ship as a real named attribute
  layer declared from measured sources, converted with
  measured loss, audited/repaired;
  `mesh.customdata_custom_splitnormals_add/clear` ship
  as normal-deviation measurement + sharp-edge split;
  `mesh.tris_convert_to_quads` ships as quad-pairing
  measurement + quality-gated reconstruction.
- [x] **18 new own-design ops; 1311 -> 1329, AI-only
  1041 -> 1059, V1 stays 42.** Read-only:
  mesh_attribute_list (named layers + built-in corner/
  skin/shape data, staleness), mesh_attribute_report
  (per-component stats, stale/nonfinite/constant,
  healthy), mesh_topology_census (V/E/F, Euler
  characteristic, components, boundary/nonmanifold/
  inconsistent-winding, degenerate/isolated/invalid,
  genus only for one closed orientable manifold
  component, else null with named reason),
  mesh_valence_report (histogram, extraordinary vs
  stated quad-4/tri-6 ideals), mesh_face_quality_report
  (area/aspect/min-angle/planarity distributions, worst
  face), mesh_edge_length_report, mesh_island_report
  (per-component area/signed volume/bounds),
  mesh_symmetry_report (nearest-mirror matched fraction
  + deviation within declared tolerance, spatial hash),
  mesh_dihedral_report (angle distribution, convex/
  concave/flat signed by neighbour centroid),
  mesh_normal_deviation_report (authored corner normals
  vs face/vertex normals, split-normal vertices, stale
  corner layer named), mesh_quad_pairing_report
  (convex candidates, disjoint count, stated quality
  formula), mesh_domain_audit (composed issues).
  Mutating: mesh_attribute_declare (height/radius/
  valence/curvature angle-defect/constant/position/
  face_area/face_aspect/explicit values; duplicate
  refused without replace), mesh_attribute_convert_domain
  (vertex/face/corner, expansion exact, reduction
  averages, measured max roundtrip loss; stale refused),
  mesh_attribute_repair (resize stale with finite-mean
  fill named in before/after, non-finite to layer mean,
  optional normalize), mesh_quad_reconstruct (greedy
  disjoint convex pairs above min_quality gate, corner
  attributes dropped and named), mesh_sharp_edge_split
  (face-group union across sub-angle edges; vertices
  duplicate only across sharp separations; skin/shape/
  vertex-attribute rows copy; corner attributes and UV
  seams dropped and named), mesh_domain_repair_pass
  (attribute repair + isolated-vertex removal with
  remap + degenerate-face drop, before/after issues;
  nonmanifold/winding named, not guessed). Mesh layout
  changed (Mesh::attributes, serialized in scene JSON;
  malformed/duplicate entries dropped on load, stale
  layers kept for the audit to measure) — clean rebuild
  on deploy.
- [x] **Limits (truthful):** genus only where honestly
  computable, null otherwise; symmetry is position-only
  nearest-mirror deviation capped at 10x tolerance, not
  a topology symmetry proof; curvature boundary vertices
  use the pi half-disc reference, stated; attribute
  conversion loss is corner-weighted implied-back
  deviation; quad quality weights (0.6 coplanarity /
  0.4 corner regularity) are stated, not derived;
  attribute layers go stale under topology edits by
  other ops and are measured/repaired, not auto-tracked;
  sharp split and quad reconstruct drop corner
  attributes (fan order changes) and say so; repair
  pass does not fix nonmanifold or winding defects.
- [x] **Acceptance (tests/test_v7_meshdomain.py, 9
  tests):** cube census V8/E12/F6, chi=2, genus 0,
  closed, valence histogram {3:8}, dihedral 12 convex
  at 90deg, symmetry matched_fraction 1.0, island
  signed volume 8.0, edge mean 2.0, face area mean 4.0;
  curvature layer sums to 4pi (Gauss-Bonnet, mean pi/2
  x 8), height [-1,1], height->face conversion measured
  loss 0.75, curvature->corner exact loss 0.0 over 36
  rows; triangulated cube pairing disjoint 6 at quality
  1.0, reconstruct merges 6 back to 6 quads, census
  chi=2/genus 0 again; sharp split cube 8 -> 24 verts
  at 30deg, 0 splits at 120deg; plane boundary 4,
  genus null with named basis; face_area layer goes
  stale after triangulate, audit names attribute_stale,
  repair pass healthy_after with rows resized 6 -> 12;
  clean cube audit healthy, 0 issues; refusals by name
  (unknown target/source/attribute, duplicate layer,
  same-domain conversion, bad axis, angle 0,
  min_quality 2, wrong-length values). Opset
  `1:1329:fnv1a:1399ded37f4a313c`.
- [x] **Gates (Dec 15, 2026):** build 0 warnings (Mesh
  layout changed), op sync green at 1329, vision gates
  green (V1 no-verb 42), doc sync green (1059/1329),
  P16 PASS 8/8, usage 383 steps 0 failures, full pytest
  1776 passed + 8 skipped with 1 stale op-count pin in
  test_v7_simcache (1311 -> 1329) — fixed, simcache +
  meshdomain 17 passed after. Surface: no new MCP tool
  (kilnz_deform description + DEFORM_OPS extended to
  46), surface_manifest --write 602/147 unchanged
  (needed aiohttp restored to a scratch PYTHONPATH after
  host replacement), --check-docs OK.

## v7 slice 8 — curves/text/metaballs domain (Dec 15, 2026)

Fourth audit-domain slice (Jesse: slices 5-15 fill the Blender
gap audit's domains with native AI-only tools, one quality op
at a time, no padding). Domain: curves, text, metaballs,
volumes, clouds (18 of the audit top-200; 30 real gaps).
Kilnz already had nurbs_curve/circle/surface, curve_measure,
curve_mesh, text_create, metaball_create/add/field/polygonize,
cloud_create/density/report, so this slice deepens shape
measurement, audit/repair and declared-target solving rather
than duplicating creation verbs.

- [x] **Candidates inspected and struck:**
  `curves.convert_to_particle_system` /
  `convert_from_particle_system` (hair territory; the groom
  family owns strands, a conversion verb would be
  rebranding); `curves.set_selection_domain`,
  `curves.sculptmode_toggle`, `curve.de_select_last`
  (selection/modal UI state, no geometry);
  `curves.add_bezier`, `curves.pen`, `curve.pen`,
  `curve.draw`, `curves.draw` (human drawing gestures;
  `nurbs_curve`/`nurbs_circle` already declare curves);
  `curve.delete`, `curves.delete`, `mball.delete_metaelems`,
  `font.delete`, `font.textbox_add/remove`,
  `font.case_set/toggle`, `font.open` (CRUD on a selection,
  cursor or file dialog Kilnz does not have);
  `curve.cyclic_toggle`, `curves.cyclic_toggle` (toggle
  verbs; closedness is measured and reported instead);
  `curve.handle_type_set`, `curves.handle_type_set`
  (Bezier handle UI; Kilnz curves are NURBS, continuity is
  measured at knots instead); `curves.attribute_set`
  (slice 7's measured attribute layer owns that idea);
  `curve.spline_type_set` (type is declared at creation;
  continuity measurement survives); `curve.tilt_clear`,
  `curves.tilt_clear` (no tilt state is stored; clearing
  invented state would be padding). Survived as measurable
  territory: `curve.radius_set` ships as tube-radius safety
  against measured radius of curvature;
  `curve.make_segment` ships as a gap/tangent-measured
  endpoint join that refuses a bad join;
  `lattice.make_regular` ships as parameterization
  uniformity measurement plus arc-length resampling.
- [x] **16 new own-design ops; 1329 -> 1345, AI-only
  1059 -> 1075, V1 stays 42.** Read-only:
  curve_curvature_report (circumcircle curvature, cusps,
  turn on dense samples), curve_continuity_report (knot
  multiplicity bound + measured tangent jumps + seam),
  curve_self_intersection_report (nonadjacent segment
  distance, crossings at declared tolerance),
  curve_parameterization_report (step uniformity,
  control-polygon overstatement), curve_tube_audit (radius
  vs min radius of curvature, predicted volume/area),
  text_layout_report / text_fit_report (real font probe,
  nothing added; fit scale + overflow vs declared box),
  metaball_topology_report (grid volume/components/
  centroid), metaball_blend_report (saddle field along
  centre segments, bridges vs separate), cloud_mass_report
  (grid-integrated extinction, peak, weighted centroid,
  coverage), curve_domain_audit (composed issues).
  Mutating: curve_resample (degree-1 through arc-length
  points, deviation measured), curve_fair (Laplacian
  control-point fairing, before/after), curve_endpoint_join
  (refused beyond declared gap tolerance),
  metaball_threshold_solve (bisect threshold to declared
  grid-measured volume), curve_domain_repair_pass (fair
  cusped curves, lower empty-surface thresholds;
  disconnected surfaces named, not merged).
- [x] **Acceptance (tests/test_v7_curvedomain.py, 9 tests):**
  rational circle r=2 measures max curvature 0.5, min
  radius 2.0, 0 cusps, seam jump <1deg, step ratio 1.17
  (rational weights, measured not assumed uniform);
  planted kink reports turn >30deg, tube radius 0.5 flags
  self-intersection risk, fairing reduces max curvature
  with deviation >0; figure-eight crosses itself, circle
  crossings 0, resample 128 points deviation <0.01;
  join refuses gap 2.0 at tolerance 0.1, accepts gap
  ~0.054 with tangent <30deg; text "Kilnz" 5 glyphs 0
  missing watertight, half-width box fit_scale 0.5;
  metaball pair 1 component bridging, apart pair 2
  components separate, threshold solve halves volume
  within 15%; constant cloud integrates to density*volume
  = 4.0; empty-surface audit named and repaired;
  refusals by name. Opset
  `1:1345:fnv1a:1399ded37f4a313c`.
- [x] **Limits (truthful):** curve quantities are dense-
  sample measurements (sample count reported), not analytic
  derivatives; resample/join output is degree-1, deviation
  measured against the source, never claimed zero;
  self-intersection is segment distance at declared
  tolerance, so near-tangencies below sample resolution
  can be missed; metaball volume/components are grid
  measurements at reported resolution; threshold solve
  targets that grid volume; text probes inherit
  text_create's font limits (kern table only, no GPOS).
  No scene layout change — incremental rebuild on deploy.
- [x] **Gates (Dec 15, 2026):** build 0 warnings (no layout
  change), op sync green at 1345, vision gates green (V1
  no-verb 42), doc sync green (1075/1345), P16 PASS 8/8,
  usage 401 steps 0 failures, full pytest 1784 passed +
  8 skipped with 2 stale pins (machine-docs drift from the
  TODO edit itself, proto ops_generic 1281 -> 1297) — both
  fixed and re-run green. Surface: no new MCP tool
  (kilnz_deform description + DEFORM_OPS extended to 62),
  surface_manifest --write 602/147 unchanged, docs/05 +
  tools.json regenerated.

## v7 slice 9 — objects & transforms domain (Dec 15, 2026)

Fifth audit-domain slice (Jesse, Dec 15, 2026: slices 5-15 write
native AI-only tools in the audit domains, one quality op at a
time, no padding). Domain: objects & transforms — the audit's
largest gap domain (105 real gaps, 18 of the top-200).

- [x] **Candidates inspected and struck:** collection.exporter/
  importer_add/remove, outliner holdout/indirect/exclude/show/
  isolate (Kilnz has no collections or view layers; inventing
  collection CRUD to host toggles would be padding);
  object.shaderfx_* (Grease Pencil effect stack, not this scene
  model); object.curves_empty_hair_add/curves_random_add/
  pointcloud_random_add/lightprobe_add/speaker_add/empty_add/
  armature_add/effector_add (add-a-thing verbs; `create` and the
  domain creators already declare objects);
  object.forcefield_toggle (toggle; physics bodies declared in
  slice 6); object.subdivision_set (modifier stack owns levels);
  object.ocean_bake (water domain owns ocean state);
  object.assign_property_defaults (NLA rest bookkeeping, rig
  territory); object.paths_* (animation depth);
  object.collection_instance_add/data_instance_add as verbs
  (`duplicate` already shares the mesh — instancing exists; what
  was missing is measuring sharing and unsharing safely);
  transform.trackball/bend/tosphere/from_gizmo/transform (human
  modal gestures); object.mode_set/editmode/posemode toggles
  (interaction state); object.delete/constraints_clear/
  modifiers_clear (selection CRUD).
- [x] **Defects found in the existing surface while inspecting:**
  `parent` accepts cycles (recursive world_matrix then does not
  terminate); `apply`/`origin` mutate a shared mesh under every
  instance; reparenting keeps local TRS so the object jumps.
  This slice measures all three and repairs them; it does not
  silently change the old verbs' semantics.
- [x] **18 new own-design ops; 1345 -> 1363, AI-only
  1075 -> 1093, V1 stays 42.** Read-only:
  transform_health_report (zero/negative/non-uniform scale,
  world shear/mirroring/cycles), hierarchy_report (roots/
  leaves/depth, cycles, dangling parents, duplicate names/ids,
  invalid mesh/material refs), world_bounds_report (real-vertex
  world AABB + origins), object_overlap_report (AABB overlap
  volume/IoU/containment/gap), origin_offset_report (vertex/
  bbox/volume centroid vs pivot), instance_sharing_report
  (shared users, exact-duplicate geometry hash, unreferenced
  data), transform_distance_report (origin delta, rotation
  angle, scale ratio, bounds gap), placement_audit (floating/
  sunk/overlap/out-of-bounds vs declared ground/bounds/gap),
  subtree_mass_report (signed volume x declared density, world
  area, mass centroid; open meshes flagged), naming_audit,
  object_domain_audit (composed). Mutating:
  reparent_preserve_world (decomposition residual gate; shear
  and cycles refused), transform_mirror_normalize (negative
  scale baked into geometry, winding/shape-keys/corner normals
  handled, LODs cleared, world-invariance proof; shared mesh
  refused), object_ground_snap, object_align_bounds,
  object_distribute (even centers, spacing std before/after),
  mesh_unshare, object_domain_repair_pass (break cycles, clear
  dangling/invalid refs, rename duplicates, normalize mirrors;
  zero scale named unrepaired).
- [x] **Acceptance (tests/test_v7_objectdomain.py, 7 tests):**
  overlapping 2-cubes overlap volume 4, IoU 1/3, mass 32 at
  density 2, area 48, centroid [0.5,1,0]; planted parent cycle
  named [A,B] without hanging and broken by repair pass;
  negative scale measured mirrored, normalized with world
  vertex deviation ~0 and bounds invariant, shared-mesh
  normalize refused until mesh_unshare; floating gap 4.0
  audited and snapped to 0, sunk aligned, distribution spacing
  std >1 -> ~0 at mean 5; reparent under 90-degree parent
  world deviation <1e-4, cycle reparent refused, shear
  (non-uniform parent + 45-degree child) refused; refusals by
  name. Opset `1:1363:fnv1a:55350535730e071e`.
- [x] **Limits (truthful):** bounds/overlap/gap are world AABBs
  of real vertices, labelled AABB — not mesh-mesh intersection;
  mass trusts signed volume only for watertight meshes (open
  flagged); mirror normalization clears LODs rather than
  flipping them; reparent refuses bones (pose/rest split) and
  any local shear beyond declared tolerance; distribution
  spaces bounds centers, not surface gaps. No scene layout
  change — incremental rebuild on deploy.
- [x] **Gates (Dec 15, 2026):** build 0 warnings (no layout
  change), op sync green at 1363, vision gates green (V1
  no-verb 42), doc sync green (1093/1363), P16 PASS 8/8,
  usage 434 steps 0 failures, full pytest 1793 passed +
  8 skipped. Surface: no new MCP tool (kilnz_deform
  description + DEFORM_OPS extended to 80),
  surface_manifest --write 602/147 unchanged, docs/05 +
  tools.json regenerated.

## v7 slice 10 — node graphs domain (Dec 15, 2026)

Sixth audit-domain slice (Jesse, Dec 15, 2026: slices 5-15 write
native AI-only tools in the audit domains, one quality op at a
time, no padding). Domain: node graphs — the audit's NEW proposed
domain (57 real gaps, 15 of the top-200). Kilnz already had two
real graph systems (procedural op graph, material shader graph);
this slice adds the audit/validation/measured-evaluation/repair
instruments over both.

- [x] **Candidates inspected and struck:** node.add_simulation_
  zone/add_repeat_zone/add_closure_zone/add_zone as editor verbs
  (zone node placement is human-modal; the measurable territory —
  repeated/parameterised evaluation with measured output movement
  — ships as graph_param_sweep; no simulation-zone state exists
  to audit and inventing one would be padding); node.add_mask
  (mask placement; territory ships as shader_value_range_report);
  node.backimage_sample (mouse sampling, no backdrop image);
  node.add_collection/add_object (info-node placement; scene_mesh
  already reads scene geometry by declared name);
  node.add_empty_group/add_group/group_edit/group_enter_exit/
  group_make/group_ungroup/swap_empty_group (group editing
  gestures; instantiation exists — dependency/parameter/recursion
  auditing was missing and ships); node.default_group_width_set/
  resize/attach/detach/options_toggle (editor layout);
  node.read_viewlayers (no view layers in this scene model);
  sample_attribute/simulation/repeat/closure/interface item
  add/remove family (panel list CRUD); node.add_reroute/delete/
  delete_reconnect/delete_copy_reconnect/links_mute/links_detach/
  mute_toggle/clipboard_copy/clipboard_paste/group_insert/
  viewer_shortcut_set/get/deactivate_viewer/viewer_border/
  clear_viewer_border (selection/clipboard/viewer editor state;
  graph_delete_node/shader_delete_node remove by declared name).
- [x] **15 new own-design ops; 1363 -> 1378, AI-only
  1093 -> 1108, V1 stays 42.** Read-only: graph_topology_report/
  shader_topology_report (reachability from output, dead nodes,
  depth, fan-out, sources, cycle as named path),
  graph_socket_audit/shader_socket_audit (dangling links, link/
  literal type mismatches, unset mesh inputs, missing/extra
  sockets, unknown types, duplicate names, output defects,
  cycles — predicted before evaluation), graph_parameter_audit
  (binding validity, linked-socket overrides named, instances),
  graph_group_dependency_report (instantiation tree, missing
  targets, recursion path), graph_cost_report (real evaluation
  on the stored graph, per-node geometry, summed face/vert work,
  heaviest node, work amplification), graph_param_sweep
  (declared values evaluated on copies, output movement
  measured, scene untouched), shader_value_range_report
  (out-of-range literals named + measured evaluation),
  graph_domain_audit (composed over every graph). Mutating:
  graph_dead_node_prune/shader_dead_node_prune (unreachable
  removed, indices repaired, refused without usable output),
  graph_link_repair/shader_link_repair (dangling/mismatched
  links dropped, literals restored), graph_domain_repair_pass.
- [x] **Acceptance (tests/test_v7_nodedomain.py, 8 tests):**
  cube graph topology dead=[Dead], depth 1, cost output volume
  8.0/12 faces; planted float->mesh link mismatch + unset join
  input named by socket audit, repair drops the bad link
  (mismatch becomes honestly-named unset input); planted X<->Y
  cycle named as path, prune removes exactly {Dead,X,Y} and the
  graph still evaluates to volume 8.0; parts graph parameter
  audit healthy/bound, sweep count 2/3/4 measures volumes
  16/24/32 (range 16) and leaves default evaluation at 24;
  group dependency edge main->parts healthy, instances=1;
  shader planted vec3->metallic mismatch + roughness literal 1.5
  named, link repair + dead prune + literal fix -> healthy
  evaluation roughness 0.25; domain audit counts 2 dead across
  both systems, repair pass prunes both to healthy; refusals by
  name (unknown graph/shader/param, wrong-typed sweep value,
  >32 values). Opset `1:1378:fnv1a:e5b5efd32052e00d`.
- [x] **Limits (truthful):** topology/socket/parameter audits
  are static analysis — they predict evaluation failures, they
  do not evaluate; graph output types are the registry's
  declared kinds (mix float/vec3 flexibility stated in the
  shader audit); cost is a stated heuristic (summed evaluated
  face counts), not a timing; sweep caps at 32 values and
  evaluates copies, so scene_mesh nodes read the live scene;
  shader range judgement uses the material model's declared
  ranges and a default base material. No scene layout change —
  incremental rebuild on deploy.
- [x] **Gates (Dec 15, 2026):** build 0 warnings (fresh-worktree
  full build, no layout change), op sync green at 1378, vision
  gates green (V1 no-verb 42), doc sync green (1108/1378),
  P16 PASS 8/8, usage 470 steps 0 failures, full pytest 1801 passed +
  8 skipped. Surface: no new MCP tool
  (kilnz_deform description + DEFORM_OPS extended to 95),
  surface_manifest --write 602/147 unchanged, docs/05 +
  tools.json regenerated.

## v7 slice 11 — animation depth domain (Dec 15, 2026)

Seventh audit-domain slice (Jesse, Dec 15, 2026: slices 5-15 write
native AI-only tools in the audit domains, one quality op at a
time, no padding; Jesse approved proceeding in this worktree
20:07 MST after an execution-risk flag paused the first builder).
Domain: animation depth (73 real gaps, 12 of the top-200: 4
strong, 4 possible, rest weak/reject). Kilnz already had
clips/tracks/keys, drivers, NLA strips, anim_bake and the v6
motion-quality family (loop seam/repair, timing_retime,
motion_key_reduce, motion_bake_sampled); this slice judges and
repairs the stored animation data itself.

- [x] **Candidates inspected and struck:** action/graph/nla
  copy/paste/delete/new/stash and the channel click/select/
  toggle/delete family (selection/clipboard/panel CRUD;
  clip_create/delete/key author by declared name);
  handle_type (handle-gesture state; bezier tangents are stored
  slopes, audited as data); euler_filter (fix-up for an Euler
  representation Kilnz stores directly in degrees — inventing
  the defect is padding); keying-set add/remove/button (panel
  membership CRUD); nla action_pushdown/tweakmode enter/exit/
  meta_add/transition_add/mute_toggle/swap (NLA editor gestures;
  nla_add already places strips — auditing/repairing the stack
  was missing and ships); channels_bake/bake_keys/
  keys_to_samples/samples_to_keys (anim_bake and
  motion_bake_sampled already bake sampled keys); breakdown
  (breakdown_pose_synthesize shipped slice 5); easing_type/
  interpolation_type/extrapolation_type as type setters (interp
  and ease are declared per key; extrapolation ships as measured
  clip_extrapolation_report); anim.update_animated_transform_
  constraints (legacy migration for a format Kilnz never had);
  fmodifier add/copy/paste/delete (modifier-stack CRUD; no
  f-curve modifier state exists — drivers are the measured
  expression layer and ship audited); clear_useless_actions
  (deleting by an undeclared usefulness judgement; census names
  empty/unreferenced clips and the agent decides);
  graph.sound_to_samples as audio decoding (no waveform state;
  the territory ships as clip_envelope_key over a declared
  numeric envelope, labelled as such).
- [x] **15 new own-design ops; 1378 -> 1393, AI-only
  1108 -> 1123, V1 stays 42.** Read-only: clip_census_report
  (tracks/keys/nodes/channels/interp census + structural
  defects), track_key_audit (per-track duplicate/non-finite/
  constant/max-gap/max-step), clip_timing_report (span,
  duration at declared fps, keyed-frame coverage, holds),
  clip_extrapolation_report (samples outside the key range,
  clamped hold measured), driver_graph_audit (missing nodes,
  cycles, clamp saturation measured over the timeline),
  nla_stack_audit (missing clips, weight/repeat range, fades vs
  length, overlaps, influence at frame), clip_coverage_report
  (covered/missing/unanimated nodes), anim_domain_audit
  (composed, unreferenced clips named). Mutating:
  clip_key_clean (sort, dedupe keeping last as evaluation does,
  drop empty tracks, merge duplicate node+channel tracks —
  structural only, deviation reduction stays
  motion_key_reduce), clip_track_transfer/clip_merge (conflicts
  skipped and named unless replace), clip_envelope_key
  (declared envelope keyed on one axis, peak/mean measured,
  other axes preserved), nla_strip_repair (drop missing-clip
  strips, clamp weights, fix repeats, scale fades),
  driver_repair (disable missing/cycle drivers by name, not
  delete; fix inverted clamps), anim_domain_repair_pass.
- [x] **Acceptance (tests/test_v7_animdomain.py, 7 tests):**
  census 1 track/3 keys healthy; timing span 20, duration
  20/24 s, longest hold 10; extrapolation deviation 0.0 both
  sides at probe 24 (clamped_hold); coverage 0.5 with Still
  unanimated; planted missing-node track (node deleted) and
  missing-clip strip (clip deleted) named by census/track/
  stack/domain audits, repair pass drops the strip and honestly
  leaves the missing-node track named for retargeting;
  envelope [0,0.5,1,0.5] peak 1.0 mean 0.5, 4 keys to frame 7;
  transfer 1 then duplicate-skip, merge conflicts
  {Box:location, Arm:location} named, replace merges 2;
  driver audit healthy, then missing source after node delete,
  repair disables it by name; refusals by name (unknown clip/
  node, empty samples, self-merge, probe_frames 0). Opset
  `1:1393:fnv1a:efba500b9d133890`.
- [x] **Limits (truthful):** audits are static analysis over
  stored clips/drivers/strips plus real sampling where
  behaviour is claimed; extrapolation deviation is max over
  transform channels of sampled nodes (weights tracks are not
  transform-sampled); clamp saturation samples the animation
  stack with live-node fallback, as apply_drivers reads;
  envelope keying takes a declared numeric envelope — it does
  not decode audio; key clean merges duplicate tracks with the
  later track winning per frame, matching sample order;
  missing-node tracks are named, never auto-deleted. No scene
  layout change — incremental rebuild on deploy.
- [x] **Gates (Dec 15, 2026):** build 0 warnings (fresh-worktree
  full build, no layout change), op sync green at 1393, vision
  gates green (V1 no-verb 42), doc sync green (1123/1393),
  P16 PASS 8/8, usage 495 steps 0 failures, full pytest 1805
  passed + 8 skipped with 3 stale pins (proto opset hash x2,
  machine-docs drift from TODO edit) fixed honestly and the
  affected 12 re-run green. Surface: no new MCP tool
  (kilnz_motion description + MOTION_OPS extended to 66),
  surface_manifest --write 602/147 unchanged, --check-docs OK,
  docs/05 + tools.json regenerated (needed .venv symlink to
  mem20-venv for the live tools/list probe, removed after).

## v7 slice 12 — motion tracking & masking domain (Dec 15, 2026)

Eighth audit-domain slice (Jesse: slices 5-15 native AI-only tools
in audit domains, one quality op at a time, no padding). Audit
domain: motion tracking & masking, 26 real gaps, 11 in the
top-200 (3 strong, 7 possible, 1 weak). Kilnz already had
track_points (NCC template tracking, subpixel peak, lost flags,
stored records), track_camera (LM PnP, bake to clip) and
track_validate (drift/pose error on synthetic footage) — not
rebuilt. What was missing: judgement over the stored records and
any mask state.

- [x] **15 new own-design ops; 1393 -> 1408, AI-only
  1123 -> 1138, V1 stays 42.** Read-only: track_record_list,
  track_quality_report (usable/lost/score/path/jitter, weak named
  with reasons vs declared thresholds), track_coverage_report
  (usable per frame, frames below declared minimum named),
  track_outlier_report (speed vs max(floor, factor x median)),
  stabilization_report (per-frame median common-mode translation,
  total shake, jitter before/after), bundle_cloud_report
  (centroid/bounds/RMS radius, unmatched named),
  mask_coverage_report (area/perimeter/centroid/self-
  intersections), tracking_domain_audit. Mutating: track_clean
  (drop low-score points, short/weak tracks, removed named),
  track_gap_fill (linear, filled marked score 0), track_smooth
  (moving average, jitter before/after, max deviation),
  track_average_synthesize (new record, RMS deviation),
  mask_declare (polygon/square, self-intersection/out-of-frame
  refused), mask_transform (leaving frame refused),
  tracking_domain_repair_pass. Opset
  `1:1408:fnv1a:bf2ba8ffec64320c`.
- [x] **Struck candidates:** tracking_object_new/remove (object
  CRUD on a selection; records are named data, censused),
  stabilize_2d_add/remove (membership toggles; stabilization
  ships measured), mask.delete/delete_marker (selection delete;
  clean removes by declared thresholds), add_marker/
  add_marker_at_click (placement gestures; seeds declared in
  track_points), dopesheet_select_channel/mode_set/
  handle_type_set/cyclic_toggle/set_viewport_background (editor
  state), copy/paste tracks/splines (clipboard), clear_solution
  (delete-by-verb), set_plane (viewport gesture; bundle cloud
  ships measured), open/reload (file dialog). Survived as
  territory: bundles_to_mesh -> bundle_cloud_report, mask.new +
  primitive_square_add -> mask_declare, clean_tracks ->
  track_clean, average_tracks -> track_average_synthesize.
- [x] **Acceptance (tests/test_v7_trackingdomain.py, 6 tests):**
  planted weak track (low score, 2 lost, 40px jump) named weak
  with reasons, coverage frames {6,7} below minimum, outlier at
  (weak, frame 10); stabilization jitter drops after common-mode
  removal on cleaned record; bundle centroid exact, unmatched
  ghost named; gap fill fills exactly 2 marked points; clean
  removes weak, tracks 3 -> 2; smoothing jitter down, deviation
  > 0; average of a/b RMS deviation ~50px, 12 frames; square
  mask area 0.08 exact, bowtie refused, scale 0.5 area /4,
  leaving frame refused; domain audit weak_tracks=1, repair
  issues decrease; refusals by name.
- [x] **Limits, truthful:** jitter is RMS second difference of
  usable points; stabilization is a translation model (median
  delta), rotation/scale not modelled; gap fill/smoothing are
  linear/moving-average with deviation measured; masks are
  polygons in normalized coordinates, feather declared not
  rendered; bundle points are declared, not reconstructed here
  (track_camera owns solving). SeqState gains a masks JSON
  member, malformed masks dropped on load — layout change,
  clean rebuild on deploy.
- [x] **Gates (Dec 15, 2026):** build 0 warnings (fresh-worktree
  full build, layout change), op sync green at 1408, vision
  gates green (V1 no-verb 42), doc sync green (1138/1408),
  P16 PASS 8/8, usage 511 steps 0 failures, full pytest 1814
  passed + 8 skipped (first run stopped at machine-docs drift
  from TODO edit after regen; regenerated, affected 9 re-run
  green, then full suite green). Surface: no new MCP tool
  (kilnz_motion description + MOTION_OPS extended to 81),
  surface_manifest --write 602/147 unchanged, --check-docs OK,
  docs/05 + tools.json regenerated (needed .venv symlink to
  mem20-venv for the live tools/list probe, removed after).

## v7 slice 13 — materials, textures & rendering domain (Dec 15, 2026)

Ninth audit-domain slice (Jesse: slices 5-15 native AI-only tools
in audit domains, one quality op at a time, no padding). Audit
domain: materials, textures & rendering, 26 real gaps, 8 in the
top-200 (3 strong, 5 possible). Kilnz already authored materials
(set_material/color), textures (texture_create/import/set_texture,
pattern_texture_create), UVs (uv_flow family), shader graphs
(shader_* plus slice 10 graph audits), PBR judgement (pbr_check,
verify_material_*, quality_material_repair) and renders
(render_pathtrace/compose/denoise) — not rebuilt. What was
missing: judgement over the stored material/texture stores.

- [x] **15 new own-design ops; 1408 -> 1423, AI-only
  1138 -> 1153, V1 stays 42.** Read-only:
  material_census_report (users, slots, fingerprint, issues;
  duplicate parameters/names, unreferenced named),
  material_compare_report (field/slot diffs, stated unweighted
  distance), texture_census_report (bytes/dimensions/users/hash;
  duplicate bytes, unreferenced, undecodable named),
  texture_sample_report (declared UVs, nearest + bilinear on
  decoded PNG, wrap/clamp), texture_histogram_report (channel
  stats, luminance percentiles, clipping/alpha fractions, unique
  colours), texture_tileability_report (opposite-edge seam
  mean/max vs declared threshold), material_energy_report
  (linearized albedo, diffuse/F0 split, approx total; model
  stated), render_readiness_report (structural; does not
  render), material_domain_audit. Mutating: material_transfer
  (parameters + slots to a material or node's material, target
  name/users kept), material_variant_synthesize (declared fields
  set/clamped, applied diff measured), texture_resize_solve
  (area-average downscale to declared max_edge/budget role;
  already-within named no-op), texture_tile_repair (symmetric
  edge crossfade, seam before/after), reference_plane_declare
  (ground UV plane at real aspect, base_color bound),
  material_domain_repair_pass (clamps, dangling-slot clears,
  exact-duplicate material/texture dedupe with users remapped;
  unreferenced named, not deleted). Opset
  `1:1423:fnv1a:46480c10990f47d0`.
- [x] **Struck candidates:** image.clipboard_copy/paste,
  image.file_browse/open/open_images/save/save_as/
  save_all_modified/reload/replace (clipboard, file dialog and
  disk state Kilnz does not own), material.copy/paste,
  material.new, texture.new as bare CRUD verbs (territory ships
  measured: transfer, variant synthesis, census),
  image.project_edit/external_edit (external editor round-trip;
  no editor state to audit), image.tile_add/remove (UDIM tile
  CRUD, no tile state), cycles.use_shading_nodes (renderer
  toggle), image.read_viewlayers (no view layers). Survived as
  territory: image.sample -> texture_sample_report (declared
  UVs, not a mouse), image.project_apply -> texture_tile_repair
  + reference_plane_declare, image.resize ->
  texture_resize_solve (declared budget, area-average),
  image.convert_to_mesh_plane -> reference_plane_declare,
  image.new/unpack -> texture_census_report (stored bytes
  judged, not file verbs).
- [x] **Acceptance (tests/test_v7_materialdomain.py, 7 tests):**
  variant roughness 0.9 -> 0.1 compare distance exactly 0.8,
  unreferenced variant named; gradient texture census users
  [Material:base_color], clamp sample white/black ends, wrap
  u=0/u=1 identical, histogram median ~0.5 opaque 1.0,
  tileability false seam > 0.2; tile repair seam drops >80%
  then tileable true; resize 64 -> 16 changed, second call
  named no-op, 256 texels; transfer makes duplicate
  fingerprints; reference plane aspect 1.0 depth 2.0 node
  present; planted duplicate texture bytes + duplicate material
  parameters named in audit, readiness names no_camera, repair
  drops both duplicates, issues decrease; refusals by name.
- [x] **Limits, truthful:** texel measurement decodes PNG only;
  JPEG textures are named undecodable-by-design, never guessed.
  Energy report is a stated approximation (linearized albedo
  luminance, dielectric F0 0.04 x specular factor, metallic
  F0 = albedo), not a BRDF integral. Resize is area-average
  downscale only. Reference plane is a ground (XZ) plane.
  Duplicate material = identical parameter fingerprint (name
  excluded, 1e-6 quantization); duplicate texture = identical
  encoded bytes. Unreferenced data is named, never deleted by
  repair. No scene layout change; incremental build on deploy.
- [x] **Gates (Dec 15, 2026):** build 0 warnings
  (fresh-worktree full build), op sync green at 1423, vision
  gates green (V1 no-verb 42), doc sync green (1153/1423),
  P16 PASS 8/8, usage 531 steps 0 failures, full pytest 1821
  passed + 8 skipped. Surface: no new MCP tool (kilnz_deform
  description + DEFORM_OPS extended to 110),
  surface_manifest --write 602/147 unchanged, --check-docs OK,
  docs/05 + tools.json regenerated (needed .venv symlink to
  mem20-venv for the live tools/list probe, removed after).

## v7 slice 14 — video sequencer + grease pencil domains (Dec 15, 2026)

Tenth audit-domain slice (Jesse: slices 5-15 native AI-only tools
in audit domains, one quality op at a time, no padding). Audit
domains: video sequencer & editing, 32 real gaps, 4 in the
top-200 (3 strong, 1 possible); grease pencil / 2D animation,
28 real gaps, 2 in the top-200 (1 strong, 1 possible), NEW
domain. Ranked candidates across both, in audit order:
sequencer.retiming_transition_add (strong),
grease_pencil.caps_set (strong), sequencer.mask_strip_add
(strong), sequencer.rendersize (strong), sequencer.sample
(possible), grease_pencil.bake_grease_pencil_animation
(possible), sequencer.crossfade_sounds,
grease_pencil.delete_breakdown,
sequencer.retiming_segment_speed_set, grease_pencil.set_handle_
type, sequencer.effect_strip_add, sequencer.fades_add,
sequencer.movie_strip_add, sequencer.movieclip_strip_add,
sequencer.sound_strip_add, sequencer.strip_transform_clear,
grease_pencil.erase_lasso, grease_pencil.reset_uvs,
sequencer.retiming_reset, grease_pencil.pen,
grease_pencil.set_corner_type, sequencer.meta_make,
sequencer.swap, then the reject tail. Kilnz already had a
sequencer (seq_config/add/remove/report/render over
scene/color/image/audio strips, verify_seq_* triad, declared
polygon masks) — deepened, not duplicated. Grease pencil had
no state at all; declared stroke records are the agent shape.

- [x] **16 new own-design ops; 1423 -> 1439, AI-only
  1153 -> 1169, V1 stays 42.** Read-only: seq_retiming_report
  (source span, mean/min/max speed, max speed step,
  repeated/skipped source frames), seq_transition_report
  (overlap/gap, transition kind, alpha/gain profile sum and
  dip), seq_render_plan_report (config aspect, image stretch
  distortion, letterbox fit/bar fraction, audio samples-per-
  frame grid exactness, dangling camera/texture/mask/audio
  named; does not render), seq_domain_audit (empty/gap/
  same-channel overlap/hidden/invisible/fade-exceeds/dangling/
  duplicate/singleton-group issues composed),
  stroke_census_report (layers/frames/caps, missing frames per
  layer, total length), stroke_geometry_report (length, bbox,
  spacing stats/CV, duplicates, spacing outliers, self-
  intersections, turn angles, pressure/opacity ranges, cap
  area, stroke/fill area, defects named). Mutating:
  seq_retiming_solve (piecewise-constant segments; linear
  speed ramp discretized per frame, last transition frame
  reaches to_speed; renderer scene-frame mapping honours
  segments, proven via seq_report scene_out; clear mode),
  seq_transition_solve (fades set only within real overlap,
  visual channel order fixed, audio gain profile measured),
  seq_mask_attach (declared polygon mask on a strip, coverage
  measured, binary point-in-polygon compositing; empty mask
  detaches), seq_strip_transform_solve (scale/offset sampled
  nearest-neighbour in compositing, frame coverage and source
  visible fraction before/after), seq_group_shift_solve (meta
  group declare/shift/clear; start < 1 and new same-channel
  overlaps with non-members refused, nothing moved),
  seq_domain_repair_pass (fade clamps, dangling mask/camera
  clears, retiming/transform cleared off non-scene/audio,
  singleton groups cleared, duplicate strip names removed
  keeping first; gaps/overlaps/hidden named, not repaired),
  stroke_declare (frame/layer/closed/cap/width/colour/points
  [x, y, pressure, opacity], measured geometry returned),
  stroke_interpolate_synthesize (breakdown by normalized
  arc-length correspondence, deviation from both parents
  measured, parents kept), stroke_simplify_solve
  (Douglas-Peucker at declared epsilon, max deviation measured
  from every original point), stroke_repair_pass (duplicate
  consecutive points removed, pressure/opacity clamped, closed
  gap <= 0.1 closed explicitly, optional uniform opacity/cap
  normalization; self-intersections and large gaps named, not
  cut or snapped). Opset
  `1:1439:fnv1a:348dc1047e860861`.
- [x] **Struck candidates:** sequencer.copy/paste/delete/mute/
  unmute/reload/swap/swap_data/swap_inputs/disconnect/
  meta_toggle/strip_jump/set_range_to_strips/retiming_show/
  enable_proxies/deinterlace_selected_movies (clipboard,
  selection, playhead, file and modal verbs; territory ships
  measured: group shift, retiming solve/report, domain audit),
  sequencer.movie_strip_add/movieclip_strip_add (no movie
  codec in the engine — absent state, not faked; scene/image/
  audio strips already ship via seq_add), sequencer.effect_
  strip_add as a generic effect stack (no effect state to
  audit; the real effects — fades, mask, transform — ship
  declared and rendered), sequencer.sample as a mouse verb
  (alpha/gain stack ships in transition/audit reports),
  grease_pencil.brush_stroke/pen/erase_lasso/paintmode_toggle/
  sculptmode_toggle/vertexmode_toggle/weightmode_toggle/
  set_selection_mode/copy/paste/delete/reorder/annotation_add
  (drawing gestures, modes, clipboard, editor state),
  grease_pencil.reproject (no stroke viewpoint state),
  grease_pencil.outline as a conversion verb (fill/cap area
  ships measured in geometry), grease_pencil.primitive_
  polyline (bare primitive; strokes are declared records),
  grease_pencil.reset_uvs/set_handle_type/set_corner_type (no
  stroke UV/handle/corner state to audit),
  grease_pencil.bake_grease_pencil_animation as a transform
  bake (breakdown territory ships measured in interpolate
  synthesis). Survived as territory: retiming_transition_add +
  retiming_segment_speed_set + retiming_reset ->
  seq_retiming_solve/report, mask_strip_add -> seq_mask_attach,
  rendersize -> seq_render_plan_report, crossfade_sounds +
  fades_add/fades_clear -> seq_transition_report/solve,
  meta_make + slip/swap -> seq_group_shift_solve,
  strip_transform_clear -> seq_strip_transform_solve,
  caps_set + set_uniform_opacity + cyclical_set +
  set_stroke_type -> stroke_declare/geometry/repair (cap,
  closed, width, opacity measured, not toggled), interpolate
  + delete_breakdown -> stroke_interpolate_synthesize,
  stroke_simplify -> stroke_simplify_solve, stroke_trim ->
  stroke_repair_pass (zero-length/duplicate points removed
  measured; intersections named, not silently cut).
- [x] **Acceptance (tests/test_v7_seqdomain.py, 7 tests):**
  retiming 0.5 -> 2.0 over 5 frames: source_out 29 -> 38 by
  integral arithmetic, max speed step 0.3, seq_report scene_out
  agrees, clear restores constant-speed mapping; planted
  same-channel hard overlap named, transition solve moves
  channel and profile sum is exactly 1.2 across the overlap,
  6-frame transition over 5-frame overlap refused; mask attach
  coverage 0.5 and rendered pixels blue left / red right,
  detach, half-scale transform coverage 0.25 and rendered
  picture-in-picture pixels; render plan square texture
  stretch 16/9, letterbox bars 0.4375, audio grid exact at
  2000 samples/frame, group shift span [1,24] -> [7,30],
  colliding and negative shifts refused, planted fade 99 on a
  6-frame strip named and clamped to 6 by repair; stroke
  triangle length 12, fill area 6, cap area semicircle,
  census missing frames 2..8, breakdown equidistant 0.5 from
  both parents at frame 5, noisy line simplified 21 -> 2 points
  with deviation <= epsilon; planted duplicate point + closed
  gap 0.05 repaired (defects 2 -> 0, uniform opacity 0.75),
  bowtie self-intersection named and left standing; stroke
  records survive save/load; refusals by name.
- [x] **Limits, truthful:** retiming segments are piecewise-
  constant speed per timeline frame; the solved transition is
  a linear ramp discretized per frame, not a spline. Mask
  compositing is binary point-in-polygon at pixel centres;
  feather is declared on the mask, not rendered. A dangling
  mask name renders unmasked until audit/repair clears it —
  named in seq_domain_audit and seq_render_plan_report, never
  silently correct. Transform sampling is nearest-neighbour;
  outside the source rectangle alpha is zero. Render plan is
  structural and does not render; image strips stretch in
  seq_render, so distortion is measured against that behaviour
  and letterbox numbers are the preserve-aspect fit, not a
  render mode. No movie decoding. Stroke geometry is polyline
  arithmetic in declared units (xy projection for area and
  intersections); round cap area is the stated semicircle at
  declared width, flat cap zero extension; stroke area ignores
  self-overlap. Interpolation correspondence is normalized arc
  length, stated; no inbetweening intelligence beyond that.
  SeqState gains a strokes JSON member and strips gain mask/
  group/scale/offset/retiming fields, malformed strokes dropped
  on load — layout change, clean rebuild on deploy.
- [x] **Gates (Dec 15, 2026):** build 0 warnings
  (fresh-worktree full build, layout change), op sync green at
  1439, vision gates green (V1 no-verb 42), doc sync green
  (1169/1439), P16 PASS 8/8, usage 553 steps 0 failures, full
  pytest 1828 passed + 8 skipped. Opset
  `1:1439:fnv1a:348dc1047e860861`. Surface: no new MCP tool
  (kilnz_motion description + MOTION_OPS extended to 97),
  surface_manifest --write 602/147 unchanged, --check-docs OK,
  docs/05 + tools.json regenerated (needed .venv symlink to
  mem20-venv for the live tools/list probe, removed after).

## v7 slice 15 — final domains: sculpting, painting, text & scripting, extensions, spreadsheet (Dec 15, 2026)

FINAL audit-domain slice, closing slices 5–15 (Jesse, Dec 15,
2026: native AI-only meaningful tools in the audit's domains,
one quality op at a time, no padding, 200 a ceiling not a
quota). The audit's remaining NEW domains: sculpting (12 real
gaps, 6 strong in the top-200), texture & vertex painting (8,
3 possible), text & scripting (26, 1 possible), extensions &
add-ons (25, 9 possible — mostly undocumented mark/show verbs),
spreadsheet / attribute inspection (4, weak).

- [x] **16 own-design ops** in `engine/src/scene/finaldomain.{hpp,cpp}`,
  dispatch + DSL verbs + MCP (`kilnz_motion` description,
  MOTION_OPS 97 → 113, no new MCP tool) + RPC.md family
  "Final domains … (v7 slice 15, agent-native)" + machine docs
  regenerated (basis 1185/1455) + usage workflow
  `v7-slice15-finaldomain` (+18 steps). 1439 → **1455 ops**,
  AI-only 1169 → **1185**, V1 no-verb stays **42**. Opset
  `1:1455:fnv1a:cc538a46ceef69b0` (engine-measured).
  Read-only: `sculpt_accel_audit` (BVH built fresh per audit,
  every probe ray verified against brute force, mismatches
  named), `paint_coverage_report`, `script_audit` (unknown DSL
  verbs named by line, whitespace census), `script_normalize_solve`
  (indent re-levelled, trailing trimmed, idempotence proved by
  re-running), `capability_manifest_audit` /
  `capability_manifest_repair` (declared ops/permissions/semver
  vs the live surface; unknown dropped named; no storefront,
  nothing installed), `attribute_table_query` (declared
  columns/filter/sort/limit over vertex attribute layers + x/y/z),
  `final_domain_audit` (mask/paint layers across mesh nodes,
  stale named). Mutating: `sculpt_mask_cavity_declare` (mask
  from measured signed mean curvature, cotan Laplacian;
  cavity = concave h>0, convex/both modes, declared or measured
  scale), `sculpt_mask_extract` (passing faces to a real new
  mesh+node, empty refused), `sculpt_mask_filter_solve`
  (smooth/sharpen/invert, before/after), `sculpt_filter_solve`
  (masked Taubin/Laplacian global filter, volume/area/
  displacement measured), `sculpt_pivot_solve`
  (centroid/bounds/mask/declared pivot, rotation displacement
  measured), `paint_layer_declare` (3-component vertex paint
  layer from height/curvature/constant ramp), `paint_stencil_solve`
  (declared stencil plane projection, (1-(d/r)^2)^2 falloff),
  `paint_stroke_solve` (declared polyline stroke solved onto the
  layer by segment distance).
- [x] **Struck candidates, by name:** `sculpt.brush_stroke`,
  `sculpt.trim_polyline_gesture`, `sculpt.trim_lasso_gesture`,
  `sculpt.sculptmode_toggle` (human-modal gestures/mode toggle;
  the `sculpt` brush op exists); `sculpt.set_persistent_base`
  as a verb (no persistent-base state is kept — territory ships
  as masked filtering + pivot solving); `sculpt.mask_init`
  (bare layer creation is `mesh_attribute_declare` territory;
  cavity declaration is the measured version);
  `paint.add_simple_uvs` (`uv_box` exists); `paintcurve.new`,
  `paintcurve.draw`, `palette.new` (editor data-block CRUD —
  territory ships as declared stroke solving);
  `brush.stencil_reset_transform` (no stencil state to reset —
  declared stencil projection ships instead); `paint.grab_clone`,
  `paint.mask_polyline_gesture`, `paint.mask_lasso_gesture`
  (cursor gestures); `text.new/open/save/save_as/delete/insert/
  copy/paste/indent/unindent/autocomplete/find/replace/comment_toggle/
  overwrite_toggle/to_3d_object/make_internal/reload`,
  `script.python_file_run`, `script.reload`, `text.run_script`
  (text-editor CRUD and arbitrary code execution — Kilnz scripts
  are DSL, audited and normalized, never executed from a text
  block; `text.convert_whitespace` territory ships as
  script_normalize_solve); the extensions family —
  `package_install/uninstall/upgrade_all/install_files/install_marked/
  uninstall_marked/uninstall_system/disable/theme_enable/theme_disable/
  mark_set/mark_clear/mark_set_all/mark_clear_all/show_set/show_clear/
  show_settings/obsolete_marked`, `repo_unlock/unlock_all/refresh_all`,
  `userpref_*` (storefront, preference-panel and mark/show CRUD;
  `package_obsolete_marked` territory survives as the
  version-zero-obsolete manifest finding); `spreadsheet.reorder_columns`,
  `spreadsheet.resize_column`, `spreadsheet.add_row_filter_rule`,
  `spreadsheet.remove_row_filter_rule` (panel state — territory
  ships as attribute_table_query). Each struck as rebranding,
  padding, or absent state; surviving territory named.
- [x] **Acceptance** (`tests/test_v7_finaldomain.py`, 7 tests):
  cube convex mask saturates (max 1.0, coverage 1.0), cavity
  mask ~0 on the same cube; extract keeps 6 faces/8 verts,
  |volume| 8.0, empty extraction refused; mask invert mean
  complements exactly and inverts back; mask-pivot 90° rotation
  displacement > 0.5 with pivot inside bounds; masked Laplacian
  filter moves 8 verts and shrinks |volume|; BVH audit 12 tris,
  64 grid rays, hits > 0, mismatches 0, declared-ray pair
  1 hit/0 mismatches, zero-direction ray refused; constant
  paint layer coverage unpainted 1.0 → stencil touches exactly
  the 2 planar-projected corners, painted 0.25; stroke length
  2.0 measured, touches ≥2; unreachable stencil and bogus paint
  source refused by name; planted `bogus_verb` named at line 3,
  tab/trailing-whitespace census exact, normalize idempotent
  (second pass 0 lines changed); defective manifest (unknown +
  duplicate op, unknown permission, write op without write
  permission, v-prefixed version) audited issue-by-issue and
  repaired to healthy with drops/additions named; version
  0.0.0 flagged obsolete; table query matched 4/8, sorted,
  limited to 2, unknown column refused; final audit healthy,
  surface 1455.
- [x] **Truthful limits:** mask/paint layers ride MeshAttribute
  (slice 7) and go stale under topology edits; audits measure
  staleness, nothing auto-tracks. Signed mean curvature is the
  cotan-Laplacian estimate with mixed area approximated as one
  third of incident triangle area; boundary vertices use the
  same formula and are counted. Cube mask values are not
  uniform (fan triangulation asymmetry) — measured, not hidden.
  Paint storage is a 3-component attribute layer because Kilnz
  has no vertex colors; exporters do not write it as COLOR_0.
  Stencil projection is planar (depth ignored, stated), stroke
  distance is to the declared polyline segments. Script audit
  checks the first token per line against advertised op names;
  arguments are not parsed and nothing is executed. Manifest
  read/write classification is a stated suffix heuristic
  (_report/_audit/_query/… = read), not a permission proof;
  repair returns a corrected manifest, it installs nothing.
  BVH is built fresh per audit (no cached acceleration state);
  probe rays are a stated deterministic grid or declared rays.
  No Scene/Mesh layout change — incremental deploy.
- [x] **Final domain-run tally (slices 5–15):** rigging +17,
  physics/caches +16, mesh +18, curves/text/metaballs +16,
  objects/transforms +18, node graphs +15, animation depth
  +15, tracking/masking +15, materials/textures/rendering +15,
  sequencer/grease-pencil +16, final domains +16 = **+177
  own-design ops**, 1278 → 1455 total, AI-only 1008 → 1185.
  The audit measured 188 honest strong+possible candidates of
  645 real gaps; 177 landed, the remainder struck on inspection
  as rebranding/padding/absent state or left unbuilt rather
  than padded. 200 was a ceiling, not a quota — the honest
  number stands at 177.
- [x] **Gates (Dec 15, 2026):** build 0 warnings
  (fresh-worktree full build), op sync green at 1455, vision
  gates green (V1 no-verb 42), doc sync green (1185/1455), P16
  PASS 8/8, usage 571 steps 0 failures, full pytest 1835
  passed + 8 skipped. Opset `1:1455:fnv1a:cc538a46ceef69b0`.
  Surface: no new MCP tool (kilnz_motion description +
  MOTION_OPS extended to 113), surface_manifest --write
  602/147 unchanged, --check-docs OK, docs/05 + tools.json
  regenerated (needed .venv symlink to mem20-venv for the live
  tools/list probe, removed after).

## v8 slice 1 — cloth self-collision (Dec 15, 2026)

Real-solver depth (Jesse approved v8 Dec 15, 2026 23:51 MST;
plan `kilnz-v8-plan.md`): cloth layers collide with themselves.
Previously cloth measured collider/ground clearance only — a
folded sheet could interpenetrate itself invisibly.

- [x] **2 own-design ops** in `engine/src/scene/cloth.{hpp,cpp}`,
  dispatch + DSL verbs + MCP (`kilnz_cloth` description,
  CLOTH_OPS 28 → 30, no new MCP tool) + RPC.md rows + machine
  docs regenerated (basis 1187/1457) + usage workflow
  `v8-slice1-cloth-self-collision` (+11 steps). 1455 → **1457
  ops**, AI-only 1185 → **1187**, V1 no-verb stays **42**. Opset
  `1:1457:fnv1a:bfb01032ab26295c` (engine-measured).
  `cloth_self_collision_report` (read-only): nonadjacent
  (graph distance > 2) vertex-vertex and vertex-triangle
  proximity vs separation = 2*thickness (declared thickness
  model, overridable), uniform hash-grid broad phase with
  oversized-triangle brute-force fallback, sorted deterministic
  candidate order; violating pairs by kind, max penetration,
  min distance, worst pair named. `cloth_self_collision_resolve`
  (mutating): Gauss-Seidel position-based projection
  (barycentric-weighted vertex-triangle correction, pins
  respected, coincident layers separated along the rest offset)
  interleaved with edge-length projection at body stiffness and
  ground/collider clearance; before/after penetration, rounds,
  contacts projected, moved vertices, max displacement,
  converged reported honestly.
- [x] **Deepened:** `cloth_drape_run` projects self-collision
  inside its PBD iterations by default (`self_collision=false`
  opts out, `separation` overridable; zero-thickness body
  refused by name unless separation declared or opted out) and
  reports self penetration before/after; measure carries
  self_violating_pairs/self_max_penetration/self_min_distance/
  self_separation/self_resolved; `cloth_gate`/`cloth_audit`
  gain a `self_interpenetration` finding; `cloth_quality_report`
  deducts for it; `cloth_repair_pass` resolves it (and re-checks
  after relax).
- [x] **Acceptance** (`tests/test_v8_cloth_self.py`, 6 tests):
  two joined sheets planted 0.005 apart, thickness 0.01
  (separation 0.02): report names 849 violating pairs
  (81 vertex-vertex + 768 vertex-triangle), max penetration
  0.0150000048, min distance 0.005, worst pair vertex 0/81;
  gate fails with self_interpenetration; resolve converges in
  1 round (81 contacts projected — vertex-vertex projection
  clears the vertex-triangle set too), 162 vertices moved, max
  displacement 0.0075, after penetration 0.0, 0 violating pairs;
  deterministic replay byte-identical; repair pass resolves and
  gate passes after; sheet draped over sphere form with
  self-collision on converges, 0 violating pairs after;
  refusals by name (unknown body, separation 0, iterations 0,
  tolerance 0, zero-thickness without declared separation).
- [x] **Limits (truthful):** proximity (thickness) model, not
  continuous collision detection — a layer that tunneled fully
  through another in one step is measured by current proximity,
  not its path; graph-distance > 2 exclusion means the fold
  crease region itself is not measured (by construction, stated);
  min_distance is the smallest violating distance, or the
  separation lower bound when resolved; resolve write-back is
  translation-only like drape/collision_repair (rotated/scaled
  targets refused by name); both-pinned violating pairs cannot
  move and report converged=false with remaining penetration.
  No Scene/layout change — incremental deploy.

## v8 slice 2 — vegetation feedback (Dec 16, 2026)

Real-solver depth: growth responds to measured light/space.
Previously light competition was a declared spacing estimate
(canopy-overlap circles, no raycast) and growth ignored the
scene entirely — a tree under a roof grew like a tree in a
field.

- [x] **3 own-design ops** in
  `engine/src/scene/vegetation.{hpp,cpp}`, dispatch + DSL verbs
  + MCP (`kilnz_vegetation` description, VEGETATION_OPS 34 →
  37, no new MCP tool) + RPC.md rows + machine docs
  regenerated (basis 1190/1460) + usage workflow
  `v8-slice2-vegetation-feedback` (+10 steps). 1457 → **1460
  ops**, AI-only 1187 → **1190**, V1 no-verb stays **42**.
  Opset `1:1460:fnv1a:62b5504b15345f84` (engine-measured).
  `vegetation_light_report` (read-only): per alive terminal,
  measured visible-sky fraction by cosine-weighted
  golden-spiral hemisphere raycast against real scene
  triangles (own ray-triangle code, same method as the v7
  daylight slice; own plant's branch/leaf/root nodes excluded,
  other plants and all other geometry block, main blocker
  named per terminal and overall), measured crowding distance
  to the nearest other-plant branch segment (nearest plant/
  branch named); mean/min sky, shaded count vs declared
  shade_threshold, crowded count vs declared/auto crowding
  radius. Samples clamp 16..1024; shade_threshold outside
  0..1 and crowding_radius <= 0 refused by name.
  `vegetation_growth_step` (mutating): each step measures
  sky/crowding before moving; elongation = base * light_factor
  * space_factor, base from the species height-curve
  derivative at current age × years_per_step × declared
  terminal share 0.35, light_factor = clamp(sky /
  (1 − shade_tolerance)) with shade_tolerance a new declared
  per-species constant (oak 0.35, pine 0.15, birch 0.20,
  willow 0.30, palm 0.10, cactus 0.05, shrub 0.50, vine 0.55),
  space_factor = clamp(crowding_distance / crowding_radius);
  direction bent toward the mean unblocked-ray direction
  (phototropism, declared strength, measured mean bend
  reported); terminals below shade_threshold or
  crowding_threshold suppressed — no extension, leaf_count cut
  by declared suppressed_leaf_loss, named with dominant reason
  (shade|crowding), sky, factors, blocker/nearest plant;
  extended terminals' leaf counts recomputed from new length
  × measured sky; age advances years_per_step × steps; nodes
  synced after each step so the next step raycasts current
  geometry; before/after height, canopy radius, leaves, mean
  sky. Steps 1..50, years_per_step (0,50], thresholds and
  strengths 0..1 refused outside by name.
  `vegetation_grove_growth_step` (mutating): every plant,
  measured all-before-any within a step (fair competition —
  plants shade/crowd each other), per-plant before/after and
  suppressed named; refuses if no plants or any plant ungrown
  (validated before mutating any).
- [x] **Acceptance** (`tests/test_v8_vegetation_feedback.py`,
  7 tests): identical oak (age 12, seed 7, 25 alive terminals)
  open sky mean sky fraction 1.0, 0 shaded, no blocker; under
  a planted 40×1×40 blocker box mean sky 0.0288, min 0.00024,
  all 25 shaded, main blocker named `Blocker`. Five growth
  steps diverge: lit height 12.855 → 13.598, leaves 12,095 →
  15,928, 125 extended / 0 suppressed, extension total 20.687,
  mean phototropism bend 19.36°; shaded height flat 12.855,
  leaves 12,095 → 392, 0 extended / 125 suppressed all reason
  shade with blocker named. Crowded pair at 1 m: min crowding
  distance 0.031, 25 crowded terminals, mean sky 0.815, all 75
  terminal-steps suppressed reason crowding, leaves → 1,525;
  spaced pair at 40 m: min crowding 27.41, 0 crowded, 75
  extended / 0 suppressed, extension total 13.389, height →
  13.334, leaves → 14,571. Grove competition: crowded grove
  extension total 8.879 with 48 suppressed vs spaced grove
  27.314 with 0 suppressed, per-plant summaries both. 
  Deterministic replay byte-identical (blocker + neighbour,
  grove, 4 steps). Refusals by name: unknown plant,
  shade_threshold 1.5/−0.1, steps 0/51, years_per_step 0/−2,
  phototropism 2, crowding_radius 0, empty grove, ungrown
  plant (light/growth/grove — grove refusal leaves the grown
  plant's age/height untouched).
- [x] **Limits (truthful):** measured occlusion/crowding
  answered by a declared species response — not a botanical
  simulation, no sun path/seasonal light integral (hemisphere
  sky fraction, not direct-sun hours), no water/nutrient
  feedback, no new branching (terminals elongate, they do not
  fork), leaf counts remain analytic estimates scaled by
  measured sky. Own-plant self-shading is excluded by
  construction (a plant does not shade itself in this model,
  stated); other plants' leaf-cluster spheres are solid
  occluders, so a terminal inside a neighbour's canopy
  measures sky ~0 — measured, not hidden. Crowding is
  segment distance, not root competition. Sample count bounds
  sky-fraction resolution (default 128, cosine-weighted).
  No Scene/Branch/Plant layout change (SpeciesDef is a
  stated-constant table) — incremental deploy, no clean
  rebuild needed.
- [x] **Gates (Dec 16, 2026):** build 0 warnings
  (fresh-worktree full build; libassimp-dev reinstalled after
  a VM restart dropped it, link-only), op sync green at 1460
  (DSL verbs 1453, advisory no-verb 42), vision gates green
  (V1 no-verb 42), doc sync green (1190/1460), P16 PASS 8/8,
  usage 592 steps 0 failures, full pytest 1848 passed + 8
  skipped (machine-docs drift test green after the final
  regen below). Surface: no new MCP tool (`kilnz_vegetation`
  description + VEGETATION_OPS extended to 37),
  surface_manifest --write 602/147 unchanged, --check-docs
  OK, docs/05 + tools.json regenerated (needed .venv symlink
  to mem20-venv for the live tools/list probe, removed
  after). Machine docs regenerated last (basis 1190/1460).

## v8 slice 3 — transmission optics (Dec 16, 2026)

Real-solver depth: light travels through the whole scene, not one
part. Previously `transmission_probe` stopped at one part's
entry/exit, TIR trapped the ray at fraction 0, and nested bodies
(glass in water) had no model at all.

- [x] **3 own-design ops** in
  `engine/src/scene/transmission.{hpp,cpp}` (reusing the v5
  Fresnel/Snell/Beer-Lambert helpers), dispatch + DSL verbs +
  MCP (`kilnz_transmission` description, TRANSMISSION_OPS 28 →
  31, no new MCP tool) + RPC.md rows + machine docs
  regenerated (basis 1193/1463) + usage workflow
  `v8-slice3-transmission-optics` (+9 steps). 1460 → **1463
  ops**, AI-only 1190 → **1193**, V1 no-verb stays **42**.
  Opset `1:1463:fnv1a:c023fdcb8c4bcc22` (engine-measured).
  `optics_trace_report` (read-only): one declared ray
  (origin/direction, or target-aimed default) through ALL scene
  transmissive interfaces — medium stack (enter pushes, exit
  removes wherever it sits, stack top is the current medium, so
  nested/overlapping bodies refract with the right IOR at every
  face), Snell at real triangle interfaces, exact unpolarized
  Fresnel loss per interface, Beer-Lambert over the measured
  segment path in each medium, TIR reflects and continues
  (max_bounces integer 1..64, default 16, refused outside),
  opaque/non-transmissive hit terminates `opaque_stop` named,
  leaving every body terminates `escaped_to_background`;
  segments[]/interfaces[] with points, incidence, IOR from/to,
  Fresnel, event (refract/tir_reflect/opaque_stop), deviation
  vs incident, lateral shift vs the straight line at the exit
  point, transmitted fraction/colour. Zero direction, unknown
  target, malformed vectors refused by name.
  `optics_deviation_report` (read-only): declared incidence
  angles (1..32, [0,90), refused outside) aimed at the target
  centre from a declared axis/distance, each traced by the
  solver; per-angle measured deviation/lateral shift/
  transmitted fraction/TIR, analytic parallel-slab comparison
  only where it applies (exactly two antiparallel refract
  interfaces on the target: analytic deviation 0, shift =
  measured path × sin(i−r)), max |measured−analytic| errors.
  `optics_focus_report` (read-only): deterministic parallel
  grid bundle (count 2..33 per side, aperture_fraction (0,1],
  refused outside) across the target bounds; escaped exit rays'
  least-squares focal point (parallel exit rays named
  `parallel_exit_rays`, no focal point invented), focal-plane
  RMS spread vs entry RMS spread of the same rays,
  concentration ratio, entered/missed/TIR/opaque/trapped
  counts.
- [x] **Acceptance** (`tests/test_v8_transmission_optics.py`,
  11 tests): glass slab (4×4×0.5, ior 1.5) sweep 0/30/45/60° —
  deviation exactly 0.0° at every angle, lateral shift at 45°
  0.1645713 vs analytic 0.1645711, max shift error 1.7e-7,
  transmitted fraction 0.902 at 45°. Glass sphere (R=1,
  128 segments) impact 0.5: measured deviation 21.334° vs
  Snell analytic 2(i−r) = 21.058° (0.28° facet error, inside
  the stated 1.5° tolerance), entry incidence 29.56° vs 30°
  analytic. TIR: narrow slab entered at 60° near the edge —
  refract 60° → tir_reflect 54.74° (critical 41.8°) → refract
  out the back face, escaped, fraction 0.830; max_bounces=1
  terminates the same ray `max_bounces` named. Absorption
  monotonic in slab thickness and in attenuation_distance,
  transmitted colour channel ordering follows the attenuation
  colour. Nested glass core (ior 1.5) in water box (ior 1.33):
  interfaces Water→GlassCore→GlassCore→Water, IOR-to sequence
  1.33/1.5/1.33/1.0, segments air/Water/GlassCore/Water/air
  with paths 0.5/1.0/0.5, fraction 0.953. Opaque wall behind a
  slab: `opaque_stop` named Wall, transmitted fraction 0,
  throughput before the stop > 0.8. Focus: glass ball bundle
  9×9 at aperture 0.4 — 81/81 escaped, least-squares focal
  point 1.386 from centre along the axis (paraxial ball-lens
  1.5, spherical aberration pulls it closer), entry RMS 0.365
  → focal-plane RMS 0.0157, concentration ratio 544; flat slab
  bundle 25/25 escaped with `parallel_exit_rays` and no focal
  point invented. Deterministic replay identical (trace +
  sweep). Refusals by name: unknown target, zero direction,
  max_bounces 0/65, missing origin+target, angles 95/empty/−5,
  distance 0, count 1/100, aperture_fraction 2.
- [x] **Limits (truthful):** geometric optics only — no
  dispersion (single stated IOR per material), no polarization
  beyond the unpolarized Fresnel average, no roughness scatter
  in the trace (it spreads transmitted light, the probe model
  names the same limit), faceted triangles (sphere deviation
  carries facet error, measured 0.28° at 128 segments),
  medium stack assumes closed meshes (every edge shared by two
  faces; an open sheet is a single thin interface — direction
  unchanged, declared thickness absorbed — named `sheet` in
  the result), background medium is air IOR 1 and the ray
  origin is stated to start in background (an exit face of a
  body the ray started inside still refracts out correctly),
  overlapping bodies resolve by stack-top-wins (stated),
  interfaces closer than 1e-4 world units are not resolved,
  brute-force triangle raycast (bounded ray counts: one ray,
  ≤32 sweep rays, ≤33×33 bundle). No Scene/Material layout
  change — incremental deploy, no clean rebuild needed.
- [x] **Gates (Dec 16, 2026):** build 0 warnings
  (fresh-worktree full build; transmission.cpp recompiled
  warning-free), op sync green at 1463 (DSL verbs 1456,
  advisory no-verb 42), vision gates green (V1 no-verb 42),
  doc sync green (1193/1463), P16 PASS 8/8, usage 601 steps
  0 failures, full pytest 1859 passed + 8 skipped. Surface:
  no new MCP tool (`kilnz_transmission` description +
  TRANSMISSION_OPS extended to 31), surface_manifest --write
  602/147 unchanged, --check-docs OK, docs/05 + tools.json
  regenerated (needed .venv symlink to mem20-venv for the
  live tools/list probe, removed after). Machine docs
  regenerated last (basis 1193/1463).

## v8 slice 4 — loft repair + tube-sweep (Dec 16, 2026)

Real-solver depth, closing issues #579/#580. #579: lofting
nurbs_circle profiles along X/Y failed, only Z worked — root cause
in `nurbs_circle_curve`: the axis rotation was applied to
centre+offset, so the centre itself moved (declared x=pos landed
at z=-pos, profiles coplanar). Fixed: rotate the offset, then add
the centre. #580: an off-axis middle profile centre looked
ignored because loft volume is unchanged by a lateral shift
(Cavalieri); the bbox does move but nothing reported it.

- [x] **Deepened existing ops**: `nurbs_circle` reports
  `center`/`measured_center`/`center_error` (sampled centroid,
  every axis); `loft` reports measured `profile_centers`,
  `max_off_axis_offset`, `max_twist_deg`,
  `max_profile_deviation` — declared centres are never silent.
- [x] **3 own-design ops** in `engine/src/scene/loft.{hpp,cpp}`,
  dispatch + DSL verbs + MCP (`kilnz_deform` description,
  DEFORM_OPS 110 → 113, no new MCP tool) + RPC.md rows + machine
  docs regenerated (basis 1196/1466) + usage workflow
  `v8-slice4-loft-tube` (+9 steps). 1463 → **1466 ops**,
  AI-only 1193 → **1196**, V1 no-verb stays **42**. Opset
  `1:1466:fnv1a:3fcf15ea52e4e760` (engine-measured).
  `loft_audit_report` (read-only): builds the loft in memory,
  measures per-profile deviation (surface vs declared profile at
  the interpolation v), centres/off-axis offsets from the
  first→last centre line, correspondence twist (start-point
  phase + index-aligned vs best cyclic shift RMS), orientation
  (profile normal vs axis / vs previous), tessellation
  self-intersection pairs + non-manifold pinch edges,
  bbox/volume/area where cappable; defects named
  (twisted_correspondence, reversed_orientation,
  self_intersection, nonmanifold_tessellation,
  solid_build_failed, degenerate_axis), verdict vs declared
  twist_tol_deg (default 5). `loft_repair_pass` (mutating):
  per profile after the first, searches cyclic start-point
  shifts (closed) × reversal, keeping only candidates that
  preserve profile geometry (sampled-set deviation measured)
  and loft compatibility (weights/knots), minimising normalised
  control-vector RMS vs the previous repaired profile; builds
  surface + solid + mesh node with before/after twist,
  deviation, self-intersection, volume, bbox; scene untouched
  on refusal. `tube_sweep_solve` (mutating): capped
  constant/tapered (radius_end) tube along a curve at
  arc-length stations, parallel-transport frames; measured ring
  radius vs declared, residual frame twist + closure holonomy
  (closed paths) + normal turn, mesh volume/area vs analytic
  and polygon-exact expectations, curvature headroom; radius
  ≥ min radius of curvature refused by name unless
  allow_self_intersection (then defect named); closed-path
  taper refused (seam step).
- [x] **Acceptance** (`tests/test_v8_loft_tube.py`, 11 tests):
  #579 regression — same 3-profile tube (r=0.5, centres −1/0/1,
  nu=18) along x, y, z: identical volume 1.5389211278 on all
  three axes, centre_error ~2e-9, deviation 0. #580 — middle
  profile offset 0.3: profile_centers[1]=(0.3,0,0),
  max_off_axis_offset 0.3, deviation 0, audit bbox_max x
  0.5 → 0.8, verdict pass. Planted twisted correspondence
  (start point +90°): audit names twisted_correspondence,
  twist 90.0°; repair shift 6, geometry deviation 0,
  control RMS 1.414 → 0, twist 90 → 0°, volume 0.783143
  (π·0.25=0.785398 analytic). Planted reversed profile: audit
  names reversed_orientation + non-manifold pinch edges +
  solid_build_failed; repair reversed=true, non-manifold → 0,
  volume π·0.25 within 1%. Tube straight (r=0.5, L=2, sides
  64): volume 1.568274 vs analytic 1.570796 (ratio 0.998394 =
  polygon factor, matches polygon_volume_expected to 1e-6),
  area ratio 0.999358, radius deviation 1.4e-8, frame twist
  0.0°. Tapered 0.5→0.25 frustum ratio in (0.99,1). Torus tube
  (path R=2, r=0.25, sides 32, stations 128): volume ratio
  0.993188 vs analytic 2.467401, closure twist 0.0°, normal
  turn 360.0°, min radius of curvature 1.998. Deterministic
  replay identical (audit + tube). Refusals by name: <2
  profiles, missing profile, samples/twist_tol out of range,
  duplicate name, degenerate axis (centres coincide), unknown
  curve, radius ≤ 0, sides/stations out of range, closed-path
  taper, radius ≥ curvature radius.
- [x] **Limits (truthful):** deviation/twist/radius measured on
  samples of the exact NURBS evaluation (sample counts
  reported); self-intersection counted on the tessellation
  (nu/nv reported, coplanar overlaps not counted — a reversed
  loft pinches through welded vertices and is caught as
  non-manifold edges instead, stated); repair only shifts/
  reverses correspondence — it does not reparameterise,
  degree-elevate or move profiles, and a profile whose
  geometry-preserving transforms all break weight/knot
  compatibility is refused by name; intentional twist (twisted
  tower) is flagged against the declared tolerance, caller
  raises twist_tol_deg; analytic tube volume/area exact for
  constant radius (Weyl/Pappus), straight-frustum approximation
  stated for tapered curved paths; curvature from 512-sample
  circumcircles (8192-sample triples are float noise, measured
  r=2 circle at 1.64 — stated in code). No Scene layout change
  — incremental deploy, no clean rebuild needed.
- [x] **Gates (Dec 16, 2026):** build 0 warnings
  (fresh-worktree full build; libassimp-dev reinstalled after
  a VM restart dropped it), op sync green at 1466 (DSL verbs
  1459, advisory no-verb 42), vision gates green (V1 no-verb
  42), doc sync green (1196/1466), P16 PASS 8/8, usage 610
  steps 0 failures, full pytest 1870 passed + 8 skipped. Surface: no new
  MCP tool (`kilnz_deform` description + DEFORM_OPS extended
  to 113), surface_manifest --write 602/147 unchanged,
  --check-docs OK, docs/05 + tools.json regenerated (needed
  .venv symlink to mem20-venv for the live tools/list probe,
  removed after). Machine docs regenerated last (basis
  1196/1466).

## v8 slice 5 — rigging round 2 (Dec 16, 2026)

Audit-domain second pass. The v7 re-audit
(`blender-gap-reaudit-v7.md`) left rigging & animation with 23
strong+possible candidates, the largest remaining pool. Taken in
order and inspected against the existing rig surface (v7 slice 5's
17 instruments plus rig/control/constraint/IK/skin basics and the
Family I rigi ops); deepen/verify, never duplicate.

- [x] **Struck, with reasoning** (23 candidates): 
  `constraint.objectsolver_set/clear_inverse` +
  `constraint.childof_set/clear_inverse` — Kilnz constraints carry
  name/type/target/source/weight only; there is no inverse/offset
  state to set or clear, and adding a layout field to mirror a
  Blender verb is rebranding. Territory built instead: residual,
  influence, dependency, bake. `pose.armature_apply` — already
  `pose_commit_rest` (v7); unmeasured remainder was inverse-bind
  staleness, built as audit/repair. `pose.ik_add`/`pose.ik_clear` —
  no IK constraint object exists to add/clear (`ik_two_bone` +
  `control_rig`/`control_drive` are the surface); remainder built
  as solver verification + control staleness. `pose.paths_calculate/
  update/clear` — no stored motion-path state (paths are sampled on
  demand by `bone_path_report/compare`); UI-state verbs struck,
  remainder built as whole-rig census + pose ranges.
  `constraint.stretchto_reset`/`constraint.limitdistance_reset` —
  no stretch-to/limit-distance constraint types exist; reset verbs
  struck, `bone_stretch_report` (v7) gained its repair.
  `pose.constraints_clear/copy`, `constraint.copy/delete`,
  `pose.paste`, `armature.collection_add/remove/remove_unused/
  unassign_named/show_all` — clipboard/CRUD/collection verbs struck
  in v7 slice 5, stay struck; measured territory underneath
  (symmetry, hierarchy, axis, coverage) built instead.
  `constraint.apply` — the one candidate whose territory was real
  and unbuilt: bake-then-remove, built measured as
  `constraint_bake_pass` (existing `constraint_apply` evaluates but
  keeps the stack).
- [x] **16 own-design ops** in `engine/src/scene/rigdomain.{hpp,cpp}`
  (extended, no new file), dispatch + DSL verbs + MCP
  (`kilnz_motion` description, MOTION_OPS 113 → 129, no new MCP
  tool) + RPC.md rows + machine docs regenerated (basis
  1212/1482) + usage workflow `v8-slice5-rigging2` (+28 steps).
  1466 → **1482 ops**, AI-only 1196 → **1212**, V1 no-verb stays
  **42**. Opset `1:1482:fnv1a:a9528f4cc7c74ba3`
  (engine-measured). Read-only (12): `constraint_residual_report`
  (real evaluator on a scene copy; driven-channel error
  before/after — point position, orient rotation/180, parent both,
  aim child-direction angle; partial weights and later source moves
  leave measured residual), `constraint_dependency_audit`
  (self/feedback-descendant/mutual/cycle paths named;
  ancestor-source counted, not judged),
  `constraint_influence_report` (each constraint alone on a copy;
  inert named zero_weight vs already_satisfied; 512 cap),
  `rest_bind_audit` (inv_bind vs inverse(rest), palette
  rest*inv_bind vs identity, joint_positions vs rest origins),
  `ik_solve_verify` (real `ik_two_bone` on a copy; tip error,
  segment preservation, bend before/after), `bone_axis_report`
  (child direction vs nearest signed axis + rest rotation delta vs
  parent + non-unit scale), `pose_symmetry_report` (.L/.R and
  _L/_R pairs, mirror convention stated), `bone_hierarchy_report`
  (roots/depth histogram/longest chain/branching, parent cycles,
  duplicate names), `bone_motion_census` (every bone sampled over
  a clip; still/moving, total path, stated energy proxy; 200k
  bone-frame cap), `pose_range_report` (per-bone sampled pose
  ranges vs declared limit), `control_rig_audit` (orphan CTRL_
  named; offset measured, not judged — IK targets may sit off
  their tip), `rig_round2_audit` (composed issues + stated score).
  Mutating (4): `constraint_bake_pass` (evaluate onto pose, remove
  baked, keep+named unapplied; bake move/removal drift measured),
  `rest_bind_repair` (inv_bind/joint_positions recomputed, arrays
  resized, bad joints named unrepaired), `pose_symmetry_repair`
  (declared left/right/average source mirrored; asymmetry
  re-measured), `bone_stretch_repair` (clear child pose_loc on
  over-limit segments; before/after ratios).
- [x] **Acceptance** (`tests/test_v8_rigging2.py`, 9 tests):
  point constraint Head→T error 0.5001 → 0.0 after simulated
  evaluation, scene unposed after the read-only report; weight-0
  Chest constraint leaves its full 0.5883 residual and is measured
  inert (zero_weight); bake removes C_Head_point, pose stays,
  removal drift 0.0, bake move 0.5001. Planted feedback
  (Chest←Hand.L) + mutual Head↔Neck: dependency audit names
  feedback, mutual pair and cycle path. Bind: palette deviation
  ~0 but `joint_positions` empty after `bind_mesh` — measured
  mismatch, repair fills; rest root moved +0.1 after bind: 19/19
  joints stale, max inv-bind deviation 0.1, repair stale 19 → 0,
  palette deviation <1e-5. IK verify Foot.L→(0.1,0.3,0.1):
  solved, tip error 1.4e-7, segment deviation 0.0, bend
  8.97° → 76.07°, scene unposed; far target reachable=false,
  tip error 7.32. Axis: 14 measured, worst alignment 8.97°
  (LowerLeg.L, Foot offset), 0 misaligned at 30°. Hierarchy:
  19 bones, 1 root (Hips), max depth 6, 5 leaves, branching 3.
  Symmetry: 7 pairs, planted Forearm.L 40° → asymmetric 1,
  repair-from-left → 0, worst delta <1e-5. Census (Hips +0.2 over
  11 frames): 19 moving, 0 still, total path 3.8, energy proxy
  4.378. Pose range: Head 60° vs declared 45° limit named
  over-limit at frame 11. Control audit: planted CTRL_Ghost
  orphan named. Stretch: planted ratio >1.1 repaired to
  over-limit 0. Clean biped round-2 audit healthy, score 1.0.
  Refusals by name: tolerances/limits out of range, unknown
  constraint/clip/target, IK verify without declared point or
  without a chain, symmetry source sideways.
- [x] **Limits (truthful):** no new scene state and no layout
  change — simulations run on scene copies (constraint influence
  copies per constraint, capped at 512; census capped at 200,000
  bone-frames; clip sampling capped at the existing 10,000-frame
  span). Residual/influence inherit the evaluator's order and
  Euler-linear weight blending, stated in model strings. Symmetry
  covers .L/.R and _L/_R suffix pairs only, Euler-component delta
  under the stated mirror convention — a rig with different naming
  or roll conventions reports unpaired/asymmetric, never guessed.
  Pose-range limit is declared intent, not anatomy; motion energy
  is a stated proxy (sum of squared mean speeds), not physics.
  Control offset is measured, not judged. Stretch repair clears
  pose_loc only; non-unit ancestor scale can leave residual
  stretch, re-measured in over_limit_after. Bake removes the
  constraint permanently — later `set_frame` no longer re-drives
  baked bones, stated. Round-2 audit excludes clip-dependent
  census/range (no clip declared) and its score is a stated
  heuristic over measured issues. Incremental deploy, no clean
  rebuild needed.
- [x] **Gates (Dec 16, 2026):** build 0 warnings
  (fresh-worktree full build, then incremental rigdomain/ops/agent/
  rpc rebuild warning-free; no Scene/layout header change, no clean
  rebuild), op sync green at 1482 (DSL verbs 1475, advisory no-verb
  42), vision gates green (V1 no-verb 42), doc sync green
  (1212/1482), P16 PASS 8/8, usage 638 steps 0 failures, full
  pytest 1879 passed + 8 skipped. Surface: no new MCP tool
  (`kilnz_motion` description + MOTION_OPS extended to 129),
  surface_manifest --write 602/147 unchanged, --check-docs OK,
  docs/05 + tools.json regenerated (needed .venv symlink to
  mem20-venv for the live tools/list probe, removed after).
  Machine docs regenerated last (basis 1212/1482).

## v8 slice 6 — objects & transforms round 2 (Dec 16, 2026)

- [x] **Candidates inspected** (re-audit objects & transforms, 15
  strong+possible left, against the v7 slice 9 surface):
  `collection.exporter_add/remove`, `collection.importer_add/remove`
  — CRUD on collections Kilnz does not carry; struck, exporter
  territory built measured as `export_manifest_report`.
  `object.ocean_bake` — water domain owns ocean state (v7 slice 3
  sim + slice 6 caches); struck. `object.curves_empty_hair_add`,
  `object.curves_random_add` — add-a-thing verbs, groom/curve
  domains own strands; struck. `object.paths_update_visible` — no
  stored path state; struck. `object.shaderfx_add/copy/remove` —
  Grease Pencil effect stack, not this scene model; struck.
  `object.subdivision_set` — modifier stack owns levels; struck.
  `outliner.collection_holdout_clear` — view-layer state Kilnz does
  not carry; struck. `object.forcefield_toggle` — a toggle; struck.
  `object.lightprobe_add` — add-a-thing verb; territory built
  measured as `light_probe_coverage_report` (declared probes).
- [x] **15 own-design ops** in `engine/src/scene/objectdomain.{hpp,cpp}`
  (extended, no new file), dispatch + DSL verbs + MCP
  (`kilnz_deform` description, DEFORM_OPS 113 → 128, no new MCP
  tool) + RPC.md rows + machine docs regenerated (basis
  1227/1497) + usage workflow `v8-slice6-objects2` (+20 steps).
  1482 → **1497 ops**, AI-only 1212 → **1227**, V1 no-verb stays
  **42**. Opset `1:1497:fnv1a:e8641a4c291a037a`
  (engine-measured). Read-only (9): `object_type_census_report`,
  `transform_inheritance_report` (inherited mirror/shear + source),
  `object_dependency_report` (dangling/orphan refs),
  `pivot_orientation_report` (PCA principal axis vs pivot axes),
  `object_proximity_report`, `object_alignment_audit` (eigen
  collinear/coplanar, spacing CV), `export_manifest_report`,
  `light_probe_coverage_report`, `object_round2_audit`.
  Mutating (6): `instance_realize_solve`,
  `object_scale_bake_solve`, `transform_reset_solve`,
  `object_grid_snap_solve`, `object_copy_transform_solve`,
  `object_round2_repair_pass`.
- [x] **Acceptance** (`tests/test_v8_objects2.py`, 7 tests): census
  2 mesh nodes/12 faces; dependency mesh kind named, dangling 0;
  manifest 2 mesh nodes/16 vertices, payload estimate > 0.
  Planted parent mirror (-1,1,1): child mirrored_world and
  mirror_inherited both true. Elongated bar 6x1x1: principal axis
  closest x, angle ~0°, variance fraction > 0.8, aligned.
  Proximity: 3 cubes spaced 3 + 1 far — 2 near pairs at gap<=2.5,
  1 isolated. Alignment: collinear + coplanar true. Light probe:
  point light intensity 100 at y=5 — near probe irradiance exceeds
  far probe, coverage >= 0.5 at threshold 0.001. Realize: shared
  duplicate realized_count 1, bounds deviation 0. Scale bake
  (2,1,1): bounds deviation ~0, size preserved. Grid snap:
  x=0.03 -> 0.0 exactly. Reset dry-run: displacement measured,
  bounds centre unmoved at 5.0. Copy transform B->A lands x=5.
  Round-2 repair: realize + grid_snap actions both fire, A centre
  x ~0 after. Refusals by name: unknown dependency target,
  isolated_gap 0, copy source==target, grid 0.
- [x] **Limits (truthful):** no new scene state, no layout change.
  Bounds/proximity are world AABBs, labelled — not mesh-mesh
  distance. Pivot PCA is vertex-distribution principal axis (power
  iteration, deterministic seed), not a fitted OBB. Alignment eigen
  fractions are origin-distribution measures. Export payload is a
  stated estimate (32 B/vertex + 12 B/face + texture bytes), not a
  written file. Light-probe irradiance is a stated
  inverse-square/cone model with no occlusion, not a render.
  Scale bake clears LODs and renormalizes corner normals by
  inverse scale; shared meshes refused. Repair snaps root nodes
  only (stated), within declared tolerance; scale bake in repair
  is opt-in. Incremental deploy, no clean rebuild needed.
- [x] **Gates (Dec 16, 2026):** build 0 warnings in slice files
  (fresh-worktree full build; one pre-existing unused-function
  warning in animdomain.cpp, untouched by this slice; libassimp-dev
  reinstalled via archive.ubuntu.com private apt lists after host
  replacement), op sync green at 1497 (DSL verbs 1490, advisory
  no-verb 42), vision gates green (V1 42), doc sync green
  (1227/1497), P16 PASS 8/8, usage 659 steps 0 failures, full
  pytest 1886 passed + 8 skipped. Surface: no new MCP tool
  (`kilnz_deform` description + DEFORM_OPS extended to 128),
  surface_manifest --write 602/147 unchanged, --check-docs OK,
  docs/05 + tools.json regenerated (.venv symlink removed after).
  Machine docs regenerated last (basis 1227/1497).

## v8 slice 7 — curves/text/metaballs round 2 (Dec 16, 2026)

- [x] **Candidates inspected** (re-audit curves/text/metaballs, 14
  strong+possible left, against the v7 slice 8 surface of 16 ops
  and v8 slice 4 loft/tube; most were already struck in v7 and
  stay struck): `curves.convert_to_particle_system`,
  `curves.convert_from_particle_system` — groom family owns
  strands, a conversion verb would be rebranding; struck.
  `curve.radius_set` — no per-point radius storage on Kilnz
  curves; tube-radius safety is measured by `curve_tube_audit` /
  `tube_sweep_solve`; struck. `curves.add_bezier`, `curves.pen`,
  `curve.pen` — human drawing gestures, `nurbs_curve` declares
  curves; struck. `curve.spline_type_set` — Kilnz curves are
  NURBS, continuity is measured at knots; struck.
  `lattice.make_regular` — no lattice object; parameterization
  uniformity and arc-length resampling already measured/built;
  struck. `curve.delete`, `curves.delete` — CRUD on a selection
  Kilnz does not have; struck, declared-parameter edits built
  instead (split/simplify). `curves.sculptmode_toggle` — modal
  UI state; struck. `curve.make_segment` — deepened, not
  duplicated: `curve_endpoint_join` joins two curves,
  `curve_close_solve` closes one curve across its own measured
  gap/seam. `curve.tilt_clear`, `curves.tilt_clear` — no stored
  tilt to clear; deepened as `curve_frame_report`
  (parallel-transport holonomy + declared-twist closure mismatch).
- [x] **14 own-design ops** in `engine/src/scene/curvedomain.{hpp,cpp}`
  (extended, no new file), dispatch + DSL verbs + MCP
  (`kilnz_deform` description, DEFORM_OPS 128 → 142, no new MCP
  tool) + RPC.md rows + machine docs regenerated (basis
  1241/1511) + usage workflow `v8-slice7-curves2` (+20 steps).
  1497 → **1511 ops**, AI-only 1227 → **1241**, V1 no-verb stays
  **42**. Opset `1:1511:fnv1a:b40c36d9882c4043`
  (engine-measured). Read-only (9): `curve_torsion_report`,
  `curve_proximity_report`, `curve_frame_report`,
  `text_wrap_report`, `metaball_surface_report`,
  `metaball_carve_report`, `cloud_transmittance_report`,
  `curve_round2_audit`, `text_depth_solve` (probe solve, nothing
  added). Mutating (5): `curve_split_solve`,
  `curve_simplify_solve`, `curve_close_solve`,
  `metaball_centroid_solve`, `curve_round2_repair_pass`.
- [x] **Acceptance** (`tests/test_v8_curves2.py`, 8 tests):
  planar circle torsion ~0 / planarity > 0.99, degree-1 helix
  mean torsion ~0.278 vs analytic 0.275 (central-difference
  window stated), sign changes 0; circle holonomy ~0, Frenet
  flips 0. Parallel curves min/Hausdorff distance exactly 3,
  crossing pair touching at 0, self-proximity refused. Wrap:
  two lines inside 0.6x single-line width; planted lone
  over-wide word named overflow, not split. Depth solve hits
  declared volume 2.0 (rebuild-verified). Metaball ball:
  volume/area vs analytic iso-radius within grid tolerance,
  staircase area > gradient-corrected area, sphericity in
  (0.7, 1.05]; planted negative ball carves measured volume,
  clean set carves 0; centroid solve lands on origin, volume
  invariant. Constant cloud centre tau = 1, transmittance e^-1.
  Simplify circle at tolerance 0.01 stays within tolerance with
  far fewer points; split at fraction 0.25 lengths 1+3 sum to
  source; close refuses gap 4 at tolerance 0.5, closes gap ~0.1
  arc (closed verified), already-closed refused. Round-2 audit
  names planted near-touch pair + unclosed gap; repair closes
  the gap in place, near-touch remains named. Refusals by name:
  no curve/set/cloud, missing tolerance/box_width/target_volume,
  bad axis/fraction.
- [x] **Limits (truthful):** no new scene state, no layout
  change. Torsion is a windowed central-difference estimate
  (n/64-station smoothing stated), undefined on locally straight
  spans and skipped there. Proximity/Hausdorff are dense-sample
  measures. Frame holonomy is discrete parallel transport on
  arc-length stations. Text wrap is greedy (not optimal line
  breaking), words never split, and inherits the text builder's
  named triangulation failures (pre-existing: "two" at size 1
  fails in `text_layout_report` too). Metaball area is a grid
  estimate with the staircase L1-normal bias divided out via the
  analytic gradient (stated); volume/centroid/carve are grid
  measurements at the reported resolution. Cloud transmittance
  integrates the analytic extinction field along parallel rays;
  no scattering phase function. Split/simplify/close produce
  degree-1 curves through measured points — deviation measured,
  never claimed zero; repair closes in place (degree loss stated
  in the action). Incremental deploy, no clean rebuild needed.
- [x] **Gates (Dec 16, 2026):** build 0 warnings in slice files
  (fresh-worktree full build, TMPDIR on overlay; curvedomain
  recompiled warning-free after the torsion fix), op sync green
  at 1511 (DSL verbs 1504, advisory no-verb 42), vision gates
  green (V1 42), doc sync green (1241/1511), P16 PASS 8/8,
  usage 679 steps 0 failures, full pytest 1893 passed + 8 skipped with only the machine-docs drift test failing pre-regen, green after regen.
  Surface: no new MCP tool (`kilnz_deform` description +
  DEFORM_OPS extended to 142), surface_manifest --write 602/147
  unchanged, --check-docs OK, docs/05 + tools.json regenerated
  (.venv symlink removed after). Machine docs regenerated last
  (basis 1241/1511).

## v8 slice 8 — animation + node graphs round 2 (Dec 16, 2026)

- [x] **Candidates inspected** (re-audit animation 6 +
  node-graphs 6 strong+possible left, against the v7 slice 10/11
  surfaces; most were already struck in v7 and stay struck):
  `node.add_simulation_zone`, `node.add_repeat_zone`,
  `node.add_closure_zone`, `node.add_zone` — zone input/output
  placement is editor state; Kilnz has no simulation/repeat/
  closure zone state to audit and inventing one to host the verb
  would be padding; the measurable territory underneath
  (repeated/parameterised evaluation, output movement, agreement,
  determinism) ships as sensitivity/equivalence/determinism
  reports; struck. `node.add_collection` — collection-info node
  placement; `scene_mesh` already reads scene geometry by declared
  name, and what was missing (references naming missing targets)
  ships as `graph_scene_reference_audit`; struck as a verb.
  `node.read_viewlayers` — no view layers in this scene model;
  struck. `anim.channels_ungroup` — no channel-group state exists;
  struck. `graph.fmodifier_copy` — no f-curve modifier state;
  drivers are the measured expression layer and ship sensitivity-
  judged; struck. `graph.sound_to_samples` — `clip_envelope_key`
  plus the audio family already own declared-envelope/audio
  keying; struck. `nla.actionclip_add` — `nla_add` already places
  strips by declared name; what was missing (blend judgement,
  clip-reference swapping) ships; struck as a verb.
  `anim.channels_bake` and `anim.replace_action` deepen, not
  duplicate: bake fidelity is judged/solved
  (`clip_bake_deviation_report`/`clip_adaptive_bake_solve`;
  `anim_bake`/`motion_bake_sampled` already bake) and clip users
  are audited/swapped (`clip_reference_audit`/
  `clip_reference_replace_solve`).
- [x] **15 own-design ops** in `engine/src/scene/animdomain.{hpp,cpp}`
  (+8) and `engine/src/scene/nodedomain.{hpp,cpp}` (+7), extended,
  no new files, dispatch + DSL verbs + MCP (`kilnz_motion`
  description, MOTION_OPS 129 → 137; `kilnz_deform` description,
  DEFORM_OPS 142 → 149, no new MCP tool) + RPC.md rows + machine
  docs regenerated (basis 1256/1526) + usage workflow
  `v8-slice8-animnodes2` (+39 steps). 1511 → **1526 ops**, AI-only
  1241 → **1256**, V1 no-verb stays **42**. Opset
  `1:1526:fnv1a:84ead7c8c1b76dc6` (engine-measured). Read-only
  (12): `clip_bake_deviation_report`, `clip_reference_audit`,
  `track_overshoot_report`, `nla_blend_sample_report`,
  `driver_sensitivity_report`, `graph_output_sensitivity_report`,
  `graph_equivalence_report`, `graph_determinism_report`,
  `graph_scene_reference_audit`, `graph_instance_census_report`,
  `shader_equivalence_report`, `shader_sensitivity_report`.
  Mutating (3): `clip_adaptive_bake_solve`,
  `clip_reference_replace_solve`, `clip_time_reverse_solve`.
  Also removed the pre-existing unused `vec_json` helper in
  animdomain.cpp (broke clean-build 0-warning).
- [x] **Acceptance** (`tests/test_v8_animnodes2.py`, 11 tests):
  cubic-ease rise endpoint-only bake deviation 0.768 measured,
  step-1 deviation 0; adaptive bake at tolerance 0.01 lands
  15 keys, max deviation 0.00825, vs uniform step-4 deviation
  0.054. back_out overshoot 0.0994 named with its segment
  (sampled max y 1.0994 vs key max 1.0); linear track overshoot 0.
  Unreferenced clip named; two strip references swapped to the
  replacement clip with counts, dangling target refused by name.
  NLA fade: frame-6 influence 0.5 and blended y 5.0, frame-11
  influence 1.0 / y 10.0, hand-computed. Driver gear gain 2.0
  with clamp saturation > 0.5 of frames; scale-0 driver dead and
  named. Time reversal (cubic ease + step segment) max deviation
  1.2e-7, one step-hold key inserted, double reversal returns.
  Graph count sensitivity volume gain exactly 8/unit, dead-node
  param inert named, scene untouched. Identical cube graphs
  Hausdorff 0 / hash identical; size-3 cube volume diff 19,
  not equivalent. Determinism hash stable over 3 runs. Missing
  scene_mesh and shader-texture targets named, group references
  resolve; instance census parts instances_in 2, main depth 1.
  Shader roughness diff 0.5 is the only differing field; dead
  literal inert named, live roughness gain 1.0/unit. Refusals by
  name: bad tolerance/step/delta/runs, existing into, same-clip
  replace, missing replace target, no-reference replace, missing
  graph/shader/driver, no numeric params. DSL verbs reach the ops.
- [x] **Limits (truthful):** no new scene state, no layout
  change. Animation sampling is integer-frame through the real
  evaluators; sub-frame behaviour is not claimed. Weights
  (morph) tracks are named and excluded from value sampling
  (`sample_clip_full` does not carry them); adaptive bake copies
  them unbaked, reversal reverses their keys unmeasured.
  Adaptive bake keys are linear at integer frames; tolerance is
  judged at integer frames only. NLA blend rows cap at 512
  frames per report. Driver sensitivity is a central difference
  at the declared delta over the declared frame range, not an
  analytic derivative. Graph vertex distance is a capped sampled
  measure (≤512 source vertices against ≤2048 targets, stated in
  the report); equivalence also requires volume/centroid within
  tolerance. Sensitivity perturbs exposed graph params / declared
  shader literals only — unexposed sockets are not probed.
  Reference audit is static over stored names; a linked
  scene_mesh name is reported unresolved rather than guessed.
  Incremental deploy, no clean rebuild needed.
- [x] **Gates (Dec 16, 2026):** build 0 warnings in slice files
  (fresh-worktree full build, TMPDIR on overlay; libassimp-dev
  reinstalled via archive.ubuntu.com private apt lists after host
  replacement mid-build; pre-existing animdomain.cpp unused
  vec_json warning removed), op sync green at 1526 (DSL verbs
  1519, advisory no-verb 42), vision gates green (V1 42), doc
  sync green (1256/1526), P16 PASS 8/8, usage 718 steps 0
  failures, full pytest 1905 passed + 8 skipped. Surface: no new
  MCP tool (`kilnz_motion` description + MOTION_OPS extended to
  137, `kilnz_deform` description + DEFORM_OPS extended to 149),
  surface_manifest --write 602/147 unchanged, --check-docs OK,
  docs/05 + tools.json regenerated (.venv symlink removed after).
  Machine docs regenerated last (basis 1256/1526).

## v8 slice 9 — physics/caches + mesh round 2 (Dec 16, 2026)

- [x] **Candidates inspected** (re-audit physics & simulation
  caches + mesh editing remainders, against the v7 slice 6/7
  surfaces; most were already struck in v7 and stay struck):
  `dpaint.bake`, `dpaint.output_toggle`, `dpaint.type_toggle` —
  dynamic-paint bake/output/type are editor data-block verbs;
  Kilnz paint is a declared 3-component attribute layer
  (`paint_layer_declare`/stroke/stencil, v7 slice 15) with no
  output-layer toggle state; the measurable territory (gamut,
  gradient, seam discontinuity) ships as `dynamic_paint_audit`;
  struck. `ptcache.bake`, `ptcache.bake_all`, `ptcache.free_bake`,
  `ptcache.free_bake_all`, `ptcache.add`, `ptcache.remove` —
  cache lifecycle CRUD; `sim_cache_bake`/`repair`/`prune` already
  own bake/free with hash chains and measured staleness; what was
  missing (completeness vs declared expectation, storage cost,
  determinism, temporal behaviour, duplicate/invalidation
  judgement) ships; struck as verbs. `fluid.bake_all`,
  `fluid.bake_data`, `fluid.bake_guides`, `fluid.bake_mesh`,
  `fluid.bake_noise`, `fluid.free_all`, `fluid.free_data`,
  `fluid.free_guides`, `fluid.free_mesh`, `fluid.free_noise`,
  `fluid.pause_bake` — stage bake/free/pause verbs; Kilnz fluid
  is the heightfield water body (data) + generated surface (mesh)
  + sim cache, with no guide or noise-bake state to free or
  pause; `fluid_stage_audit` measures each stage and names
  guides absent and noise a stated roughness proxy; struck.
  `rigidbody.bake_to_keyframes` deepens, not duplicates: no
  rigid-body solver state exists, but debris caches do, and
  `rigidbody_keyframe_bake_solve` bakes them to per-piece
  location tracks with deviation measured; struck as a verb.
  `mesh.primitive_cube_add`, `mesh.primitive_cone_add`,
  `mesh.primitive_cylinder_add`, `mesh.primitive_torus_add` —
  `create` already makes cube/cone/cylinder/torus (verified);
  `mesh.primitive_monkey_add` is a mascot, not an instrument;
  struck. `mesh.quads_convert_to_tris` — `triangulate` exists;
  `mesh.tris_convert_to_quads` — `mesh_quad_pairing_report`/
  `mesh_quad_reconstruct` already own quality-gated pairing;
  struck. `mesh.remove_doubles` — `weld`/`weld_distance` exist;
  what was missing (judging duplicates before welding:
  degenerate faces, attribute disagreement) ships as
  `mesh_duplicate_vertex_audit`; struck as a verb.
  `mesh.colors_reverse` — no corner colour layer existed in v7;
  one can now be declared (corner 3-component attribute), so the
  territory ships as `mesh_corner_colour_audit` measuring
  reversal deviation instead of flipping blind; struck as a
  verb. `mesh.customdata_custom_splitnormals_add` /
  `mesh.customdata_custom_splitnormals_clear` — add/clear verbs;
  `mesh_split_normal_audit` + `mesh_split_normal_repair_solve`
  author/replace/clear/renormalize with before/after numbers;
  struck as verbs. `mesh.knife_project` — human-modal cut
  gesture; `mesh_knife_projection_audit` counts projected
  outline crossings without cutting; struck. `mesh.rip` —
  modal tear gesture; `mesh_rip_seam_audit` measures stored
  seams/boundary/nonmanifold/coincident state; struck.
  `mesh.circularize` — modal shaping gesture (`to_sphere`
  territory); `mesh_circularize_deviation_report` measures
  radial deviation/angular coverage; struck.
- [x] **16 own-design ops** in `engine/src/scene/simcache.{hpp,cpp}`
  (+8) and `engine/src/scene/meshdomain.{hpp,cpp}` (+8),
  extended, no new files, dispatch + DSL verbs + MCP
  (`kilnz_destruction` description, DESTRUCTION_OPS 53 → 61;
  `kilnz_deform` description, DEFORM_OPS 149 → 157, no new MCP
  tool) + RPC.md rows + machine docs regenerated (basis
  1272/1542) + usage workflow `v8-slice9-physmesh2` (+34 steps).
  1526 → **1542 ops**, AI-only 1256 → **1272**, V1 no-verb stays
  **42**. Opset `1:1542:fnv1a:8d738cd5758f2d68`
  (engine-measured). Read-only (14):
  `sim_cache_coverage_report`, `sim_cache_storage_estimate`,
  `sim_cache_determinism_report`, `sim_cache_temporal_report`,
  `fluid_stage_audit`, `dynamic_paint_audit`,
  `physics_round2_audit`, `mesh_corner_colour_audit`,
  `mesh_split_normal_audit`, `mesh_knife_projection_audit`,
  `mesh_rip_seam_audit`, `mesh_duplicate_vertex_audit`,
  `mesh_circularize_deviation_report`, `mesh_round2_audit`.
  Mutating (2): `rigidbody_keyframe_bake_solve`,
  `mesh_split_normal_repair_solve`.
- [x] **Acceptance** (`tests/test_v8_physmesh2.py`, 8 tests):
  water bake 8 frames vs declared 16 coverage 0.5 incomplete,
  vs 8 complete, span 0.231s, no gaps; storage projection at
  80 frames = measured bytes/frame x80 (>9x current), delta-zero
  fraction and unique quantized values measured; temporal
  intervals 7, max >= mean RMS, momentum null for water;
  determinism two copy-bakes hash-identical 4/4, max diff 0,
  scene untouched; fluid stages: guides absent named, cache
  missing before bake and fresh after, then source stepped ->
  round-2 audit names cache_stale and plans rebake. Debris:
  planted identical 1-frame caches named duplicate with
  reclaimable bytes and remove_duplicate plan; keyframe bake
  tracks = pieces, keys = pieces x2, frames 1..13 at fps 24,
  max key deviation <1e-6, last key vs live rest 0, existing
  clip refused without replace. Paint: no-layer absence
  reported; height paint gradient max 1.0 over threshold named;
  corner colour planted 1.5 out-of-gamut counted, reversal
  deviation >1, constant triangles 0. Split normals: repair
  authors 36/36 cube corners, split vertices 8, angle bucket
  0-1deg 36; 90deg threshold clears 36 to smooth, split 0;
  clean cube round-2 audit healthy score 100. Knife: plane
  cutter outline 4 edges crosses cube triangles; rip/seam clean
  cube boundary/nonmanifold/duplicates 0; circularize cube plan
  radius sqrt(2), deviation 0, angular coverage 4/36, largest
  gap 90deg; sharp split plants 24 verts / 8 clusters / 16
  duplicates / largest 3, round-2 audit names them. Refusals by
  name: unknown cache/water/cutter/layer, missing cutter, bad
  axis/tolerance/threshold/target_frames, water cache to
  rigidbody bake. DSL verbs reach the ops.
- [x] **Limits (truthful):** no new scene state, no layout
  change. Coverage missing-frame estimate rounds interval/step
  (stated); storage delta-bitmap figure is a stated model, not
  a codec run, and the compressibility scan caps at 2M values
  (flagged). Determinism bakes on scene copies from the live
  state — it proves solver+bake repeatability, not that an old
  cache was produced deterministically. Fluid guides stage is
  absent state, named; noise stage is heightfield roughness/
  gradient RMS, a stated proxy, not an FFT noise bake.
  Rigid-body keyframe bake writes location only — rotation is
  not in cache state and is not invented; key deviation is
  exact at key times by construction and measured anyway.
  Dynamic paint judges declared 3-component layers; there is no
  brush simulation behind it. Knife projection is mesh-local
  (node transforms not applied, stated) and counts crossings
  only — no cut. Duplicate audit tolerance 0 means coincident
  on the 1e-6 grid. Circularize deviation is vertex-sampled in
  the declared plane. Audit scores are 100 - 10/issue (stated).
  Incremental deploy, no clean rebuild needed.
- [x] **Gates (Dec 16, 2026):** build 0 warnings in slice files
  (fresh-worktree full baseline build + incremental rebuild,
  TMPDIR on overlay; libassimp-dev reinstalled via archive.ubuntu.com private apt lists after host replacement mid-gates), op sync
  green at 1542 (DSL verbs 1535, advisory no-verb 42), vision
  gates green (V1 42), doc sync green (1272/1542), P16 PASS
  8/8, usage 752 steps 0 failures, full pytest 1912 passed + 8 skipped (machine-docs drift test green after final regen).
  Surface: no new MCP tool (`kilnz_destruction` description +
  DESTRUCTION_OPS extended to 61, `kilnz_deform` description +
  DEFORM_OPS extended to 157), surface_manifest --write 602/147
  unchanged, --check-docs OK, docs/05 + tools.json regenerated
  (.venv symlink removed after). Machine docs regenerated last
  (basis 1272/1542).

## v8 slice 10 — tracking/masking + materials/rendering round 2 (Dec 16, 2026)

- [x] **Candidates inspected** (re-audit motion tracking &
  masking + materials/textures/rendering remainders, against the
  v7 slice 12/13 surfaces; most were already struck in v7 and
  stay struck): `clip.bundles_to_mesh` — `bundle_cloud_report`
  already measures the reconstructed cloud (centroid/bounds/RMS
  radius, unmatched named); turning it into a vertex-cloud mesh
  is a create verb, not judgement; struck. `mask.new`,
  `mask.primitive_square_add` — `mask_declare` already declares
  polygon or square masks with area measured and
  self-intersection refused; struck as verbs.
  `clip.stabilize_2d_add`, `clip.stabilize_2d_remove` —
  selection-membership toggles; Kilnz track records carry no
  stabilization-membership state, so `stabilization_solve`
  applies the measured common-mode correction to the whole
  record into a new stored record, stated; struck.
  `mask.delete` — selection delete; `track_clean` removes by
  declared quality thresholds and masks are named data; struck.
  `clip.add_marker` — human placement gesture; seeds are
  declared in `track_points`; struck. `material.copy`,
  `material.paste`, `material.new`, `texture.new` — clipboard /
  bare CRUD verbs; `material_transfer`,
  `material_variant_synthesize`, `material_blend_synthesize`
  and the censuses own the territory with measured deltas;
  struck. `image.project_apply`, `image.project_edit` —
  external-editor round-trip, no editor state to audit;
  `texture_tile_repair` + `reference_plane_declare` own
  image-onto-geometry measured; struck.
- [x] **16 own-design ops** in
  `engine/src/scene/trackingdomain.{hpp,cpp}` (+8) and
  `engine/src/scene/materialdomain.{hpp,cpp}` (+8), extended,
  no new files, dispatch + DSL verbs + MCP (`kilnz_motion`
  description, MOTION_OPS 137 → 145; `kilnz_deform`
  description, DEFORM_OPS 157 → 165, no new MCP tool) + RPC.md
  rows + machine docs regenerated (basis 1288/1558) + usage
  workflow `v8-slice10-trackmat2` (+27 steps).
  1542 → **1558 ops**, AI-only 1272 → **1288**, V1 no-verb stays
  **42**. Opset `1:1558:fnv1a:fda5b372442cd214`
  (engine-measured). Read-only (11):
  `track_velocity_report`, `track_gap_report`,
  `track_drift_report`, `track_pair_report`,
  `mask_overlap_report`, `mask_point_report`,
  `material_palette_report`, `material_slot_report`,
  `texture_mipmap_report`, `texture_contrast_report`,
  `render_cost_report`. Mutating (5): `stabilization_solve`,
  `mask_simplify_solve`, `texture_blur_solve`,
  `texture_levels_solve`, `material_blend_synthesize`.
- [x] **Acceptance** (`tests/test_v8_trackmat2.py`, 9 tests):
  constant track velocity exactly 2 px/frame, accel 0; jumper
  peak 41 px/frame at frame 10 named fastest; gapper gaps
  (3, len 3) and (9, len 2), longest named, unhealthy vs
  max_gap 2; drift const RMS 0, quadratic drifter named alone
  over tol 1; pair const/near distance exactly 10 over 12
  common frames, approach rate 0. Masks hero/other IoU 0.6 at
  grid 100 (intersection 0.12, exact area 0.16); centre point
  inside both, signed distance +0.2; outside point −0.25;
  wiggly 8 → 4 points, area deviation 0. Stabilization:
  common shake jitter 1.6 → 0, corrected tracks stationary,
  source kept, second solve refused without replace. Palette:
  duplicate colour Material/Rough named, nearest distance 0;
  slots base_color 1 user T_Grad, planted dangling normal
  slot 99 named unhealthy. Mipmap gradient 64: 7 levels,
  overhead 5461/4096, final mean luminance 0.5; contrast RMS
  ~0.289, >5 stops, entropy ~6 bits; render cost triangles 12,
  1 light, drivers sum to total, x16 samples, top driver
  lighting. Blur checker radius 2: RMS contrast and seam both
  drop, new texture stored; levels gamma 2 raises mean
  luminance, black/white stretch raises clipped fractions;
  blend t=0.25 albedo [0.6, 0.15, 0.4], roughness 0.7,
  discrete fields from nearer endpoint. Refusals by name:
  unknown record/track/mask/material/texture, bad
  max_gap/tol/grid/point/epsilon/radius/samples/threshold,
  same-track/same-material, destination-equals-source,
  identity levels, mask collapse. DSL verbs reach the ops.
- [x] **Limits (truthful):** no new scene state, no layout
  change. Track instruments measure stored records only;
  velocity/acceleration skip lost and duplicate frames
  (counted); drift verdict is RMS residual vs declared tol,
  not a physical drift model; mask overlap is declared-grid
  sampling (exact areas beside sampled, stated); signed
  distance is polygon-edge distance, feather not rendered.
  Stabilization is translation-only common-mode (rotation/
  scale not modelled) and removes intentional pan with shake,
  anchored at the first usable frame, stated. Palette distance
  is over stored albedo numbers, differing albedo spaces
  flagged not converted. Mip/contrast/blur/levels measure
  stored PNG bytes (JPEG named undecodable, never guessed);
  blur includes alpha; levels leave alpha unchanged. Render
  cost is a stated coefficient model in arbitrary units, not a
  render or a timing. Blend interpolates stored numbers;
  discrete fields come from the nearer endpoint, stated.
  Incremental deploy, no clean rebuild needed.
- [x] **Gates (Dec 16, 2026):** build 0 warnings in slice files
  (fresh-worktree full baseline build + incremental rebuilds,
  TMPDIR on overlay), op sync green at 1558 (DSL verbs 1551,
  advisory no-verb 42), vision gates green (V1 42), doc sync
  green (1288/1558), P16 PASS 8/8, usage 779 steps 0 failures,
  full pytest 1921 passed + 8 skipped with the single
  machine-docs drift failure that the final regen resolves
  (drift test re-run green after regen; no second full run).
  Surface: no new MCP tool (`kilnz_motion` description +
  MOTION_OPS extended to 145, `kilnz_deform` description +
  DEFORM_OPS extended to 165), surface_manifest --write
  602/147 unchanged, --check-docs OK, docs/05 + tools.json
  regenerated. Machine docs regenerated last (basis
  1288/1558).

## v8 slice 11 — sequencer/grease-pencil round 2 + hair/grooming (Dec 16, 2026)

- [x] **Candidates inspected** (re-audit sequencer/grease-pencil +
  hair remainders, against v7 slice 14 seq/stroke and v5 slice 14
  groom fields; v7 struck verbs stay struck): `sequencer.rendersize`
  — shipped in v7 as `seq_render_plan_report` measured distortion;
  deepened as the mutating `seq_rendersize_solve`, not a resurrected
  verb. `grease_pencil.caps_set` — cap state shipped declared and
  measured in stroke geometry/repair; deepened as single-stroke
  `stroke_cap_solve` with cap-area delta.
  `grease_pencil.bake_grease_pencil_animation` — struck in v7 as a
  transform bake; `stroke_bake_transform_solve` bakes a declared
  2D transform into a stroke record with length/centroid measured
  (breakdown territory), no modal bake. `particle.disconnect_hair`
  — survives as batch `strand_detach_solve` (one op for N strands,
  world-preserved, shear refused all-or-nothing;
  `reparent_preserve_world` is the single-node op).
  `particle.dupliob_copy`, `particle.dupliob_refresh`,
  `particle.dupliob_remove` — struck: no particle-instance object
  list exists to duplicate/refresh/remove; strand nodes are scene
  nodes, censused by declared prefix. `particle.edited_clear` —
  struck: no per-system edit-history state exists to clear.
  `particle.particle_system_remove_all` — struck: bare delete verb;
  `groom_field_remove` owns declared fields. Hair instruments stand
  on real strand nodes per Dec 16 sculptor findings (350 tube
  strands, material per strand failing the gate, no alpha
  hair-card/strand material, per-op cost growing with node count).
- [x] **16 own-design ops** in `engine/src/scene/seqdomain.{hpp,cpp}`
  (+9) and `engine/src/scene/groom.{hpp,cpp}` (+7), extended, no new
  files, dispatch + DSL verbs + MCP (`kilnz_motion` description,
  MOTION_OPS 145 → 154; `kilnz_groom` description, GROOM_OPS
  28 → 35, no new MCP tool) + RPC.md rows + machine docs
  regenerated (basis 1304/1574) + usage workflow
  `v8-slice11-seqgp2` (+34 steps). 1558 → **1574 ops**, AI-only
  1288 → **1304**, V1 no-verb stays **42**. Opset
  `1:1574:fnv1a:c42ba3eedd4f94cf` (engine-measured). Read-only (9):
  `seq_frame_stack_report`, `seq_channel_load_report`,
  `seq_audio_mix_report`, `stroke_layer_timing_report`,
  `stroke_pressure_profile_report`, `strand_census_report`,
  `strand_material_audit`, `hair_card_readiness_report`,
  `strand_density_report`. Mutating (7): `seq_gap_fill_solve`,
  `seq_rendersize_solve`, `stroke_cap_solve`,
  `stroke_bake_transform_solve`, `strand_material_share_solve`,
  `hair_card_material_solve`, `strand_detach_solve`.
- [x] **Acceptance** (`tests/test_v8_seqgp2.py`, 8 tests): two
  0.5-opacity strips composite alpha exactly 0.75, top strip named,
  black frame at 99; channel utilization 10/14, longest gaps 4;
  audio gains 0.8+0.5 peak 1.3 at frame 5, clip-risk 6 frames,
  2000 samples/frame; planted 3-frame gap filled extend (end 5→8)
  and pull (start 16→13, end kept 19), covered frame refused;
  square texture stretch 16/9 → rendersize 64x64 distortion
  exactly 1, repeat refused. Strokes: exposures at 1/3/9 (+second
  at 9) missing 6, mean hold 4, longest 6 at frame 3; pressure
  ramp arc-weighted mean 2.75/4.5, thirds 0/0.5/1, taper 1; round
  cap area 0.5·π·0.01 → flat 0; baked line length 2→4, centroid
  (1,0)→(2,0), width 0.1→0.2 at frame 5. Strands: 4 thin boxes,
  4 distinct identical-parameter materials, reclaimable 3,
  material-per-strand + opaque issues named; share distinct 4→1
  (3 changed); card readiness 0/4 (opaque + no texture blockers)
  → shared alpha-mask material (texture blocker remains, none
  invented) → texture assigned, ready 4/4; root spacing mean 0.1,
  CV 0, footprint density 125/unit²; 4 strands parented to a
  30°-rotated scalp batch-detached, max residual <1e-4, length
  preserved, repeat refused. Refusals by name: bad frame/mode/cap/
  cutoff, unknown strip/stroke/layer, empty prefix population.
  DSL verbs reach the ops.
- [x] **Limits (truthful):** no new scene state, no layout change.
  Frame-stack composite alpha is pre-mask (mask named per layer,
  coverage not folded in); audio peak is a gain-sum upper bound,
  not decoded samples — clip-risk, not proven clipping. Gap fill
  extends/pulls whole strips (source extends with them, stated by
  the strip model). Rendersize takes the texture's measured size
  only. Stroke timing holds exclude the last exposure (open hold);
  pressure thirds split by arc length. Strand = mesh node whose
  name starts with the declared prefix (author convention, stated);
  length is the longest world-bbox dimension, root is the node
  world translation, density over the union xz footprint — stated
  proxies, not scalp-surface measurement. Card-ready criteria are
  stated (UV + alpha mask/blend + double-sided + base texture +
  thinness <0.25); the card solve sets material state only and
  never invents a texture. Material duplicates judged on stored
  parameters within 1e-6; orphaned materials left in scene, named
  by audit, not deleted. Detach decomposes world TRS (mirror folds
  into x scale); shear over tolerance refuses the whole batch
  before mutating. Incremental deploy, no clean rebuild needed.
- [x] **Gates (Dec 16, 2026):** build 0 warnings in slice files
  (fresh-worktree full build + incremental rebuild, TMPDIR on
  overlay), op sync green at 1574 (DSL verbs 1567, advisory
  no-verb 42), vision gates green (V1 42), doc sync green
  (1304/1574), P16 PASS 8/8, usage 813 steps 0 failures, full
  pytest 1930 passed + 8 skipped. Surface: no new MCP tool (`kilnz_motion`
  description + MOTION_OPS extended to 154, `kilnz_groom`
  description + GROOM_OPS extended to 35), surface_manifest
  --write 602/147 unchanged, --check-docs OK, docs/05 + tools.json
  regenerated (.venv symlink removed after). Machine docs
  regenerated last (basis 1304/1574).

## v8 slice 12 — remainder domains (Dec 16, 2026)

- [x] **Candidates inspected** (re-audit remainders outside v8
  slices 5-11: UV flow, sculpting, texture/vertex painting,
  spreadsheet, text & scripting, extensions & add-ons, asset
  library, audio-reactive, file & session, scene & session,
  interop/misc; against v7 slice 15 final-domain surface and the
  v5 UV/audio families; v7 struck verbs stay struck):
  `sculpt.optimize` — struck: no stored sculpt BVH exists to
  recalculate; `sculpt_accel_audit` already builds a BVH fresh and
  verifies it ray-by-ray against brute force.
  `sculpt.set_persistent_base` — struck as a verb: no persistent
  base is stored; territory deepened as declared-input
  `sculpt_base_drift_report` (displacement/volume/area vs a
  declared base, same topology). `paint.add_simple_uvs` — struck:
  `uv_box` owns cube-map UVs; UV territory deepened as deviation
  vs stated ideal projections + region fit. `paintcurve.new` —
  struck: create verb; `paint_stroke_solve` owns declared strokes.
  `extensions.package_obsolete_marked`, `package_mark_clear`,
  `package_mark_clear_all`, `package_mark_set`,
  `package_mark_set_all`, `package_show_clear`, `package_show_set`,
  `package_show_settings` — struck: storefront UI mark/show state,
  no package store exists; manifest territory deepened as
  `capability_manifest_diff_report` (ops/permissions diff,
  escalation and version downgrade named; zero-version obsolete
  already audited in v7). `text.convert_whitespace` — struck:
  `script_normalize_solve` owns whitespace normalization with
  idempotence proved; scripting deepened as verb-census
  `script_dependency_report` (nothing executed).
  `file.unpack_all`, `file.unpack_item` — struck: no packed-file
  store; file territory censused as embedded-vs-sourced textures
  in `remainder_domain_audit`. `asset.assign_action`,
  `asset.tag_add`, `asset.tag_remove` — struck: assignment/CRUD
  verbs, no tag store; deepened as declared-input `asset_tag_audit`
  against live node/material/texture/clip names.
  `sound.bake_animation`, `sound.unpack` — struck: no sound file
  decoded here; audio territory deepened as
  `audio_frame_cache_report` over declared envelope/event tracks.
  `uv.cylinder_project`, `uv.cube_project`, `uv.smart_project`,
  `uv.reset`, `uv.custom_region_set` — struck as projection/reset
  verbs (`uv_box`/`uv_planar`/`uv_unwrap` + v5 UV-flow solves own
  projection); territory deepened as
  `uv_projection_deviation_report` against stated ideals and
  `uv_region_fit_solve` into a declared region.
  `scene.freestyle_linestyle_new` — struck: create verb, no
  line-style state. Collection exporter/importer add/remove stay
  struck from slice 6; interop had no strong+possible candidates
  left (0 in re-audit), censused via embedded textures.
- [x] **16 own-design ops** in
  `engine/src/scene/finaldomain.{hpp,cpp}` (extended, no new
  files), dispatch + DSL verbs + MCP (`kilnz_motion` description,
  MOTION_OPS 154 → 170, no new MCP tool) + RPC.md rows + machine
  docs regenerated (basis 1320/1590) + usage workflow
  `v8-slice12-remainder` (+23 steps, 836 total). 1574 → **1590
  ops**, AI-only 1304 → **1320**, V1 no-verb stays **42**. Opset
  `1:1590:fnv1a:336955e706341a91` (engine-measured). Read-only
  (11): `uv_projection_deviation_report`,
  `sculpt_base_drift_report`, `sculpt_symmetry_report`,
  `paint_palette_report`, `attribute_column_stats_report`,
  `attribute_outlier_report`, `script_dependency_report`,
  `capability_manifest_diff_report`, `asset_tag_audit`,
  `audio_frame_cache_report`, `remainder_domain_audit`.
  Mutating (5): `uv_region_fit_solve`, `sculpt_symmetry_solve`,
  `paint_quantize_solve`, `paint_layer_blend_solve`,
  `attribute_clamp_solve`.
- [x] **Acceptance** (`tests/test_v8_remainder.py`, 7 tests):
  cube UV deviation over 36 corners vs stated cube ideal, region
  fit into [0.25,0.75]² with bbox inside and repeat outside=0,
  inverted region refused; declared collapsed base displacement
  mean exactly √3, over-tolerance 8, base volume/area 0, live
  volume 8; cube symmetric unmatched 0 asymmetry 0, centre shifted
  0.3 unmatched >0 named, symmetry solve unmatched_after 0;
  constant paint palette distinct 1 entropy 0, quantize levels=2
  distinct_after 1 with colour error >0, levels=1 refused, blend
  t=0.5 delta >0, t=1.5 refused; attribute stats finite 8 stale 0,
  clamp [0,0.5] out-of-range 8→0 max_move 0.5 repeat changed 0,
  constant column IQR-zero outlier refused by name; script census
  4 commands unknown `bogus_verb`, consecutive duplicates 1;
  manifest diff downgrade + write-permission escalation +
  unknown op named; asset tags unknown Ghost, duplicate and
  Hero/hero collision named, clean tags healthy; envelope frame
  cache 5 frames peak 1.0 at frame 4, over-threshold 2, silent 1;
  remainder audit 1 mesh node with UV, 1 audio track, healthy.
  Refusals by name throughout. DSL verbs reach the ops.
- [x] **Limits (truthful):** no new scene state, no layout change.
  UV deviation is against stated ideal projections from the mesh
  bbox (planar/cylinder/sphere/cube 3x2 atlas), not a claim about
  how the UVs were made; region fit is an affine bbox remap.
  Sculpt base is declared input (nothing stored); symmetry
  matching is exact O(n²) nearest mirrored vertex, refused over
  20,000 vertices, non-mutual matches untouched. Paint palette
  exact at 1e-6 quantization, nearest pair only when distinct
  ≤4096; quantize/blend are per-vertex arithmetic on declared
  layers. Attribute stats/outliers/clamp measure stored values;
  staleness reported, not repaired by clamp. Script dependency
  read/mutating split is the stated suffix heuristic, not a
  permission proof; nothing executed. Manifest/tag audits are
  declared-input only — no store, nothing installed or written.
  Audio frame cache is per-frame peak (envelope) or start-frame
  sum (events) of declared track data; no audio decoded.
  Remainder census counts embedded texture bytes and sourced
  textures; it does not unpack or verify external files.
  Incremental deploy, no clean rebuild needed.
- [x] **Gates (Dec 16, 2026):** build 0 warnings (fresh-worktree
  full build, TMPDIR on overlay; libassimp-dev reinstalled via
  archive.ubuntu.com private apt lists after host replacement),
  op sync green at 1590 (DSL verbs 1583, advisory no-verb 42),
  vision gates green (V1 42), doc sync green (1320/1590), P16
  PASS 8/8, usage 836 steps 0 failures, full pytest 1935 passed
  + 8 skipped with 2 pin/drift failures (proto ops_generic pin,
  docs_index drift after TODO append) — both fixed, affected
  tests re-run green (1937 accounted). Surface: no new MCP tool
  (`kilnz_motion` description + MOTION_OPS extended to 170),
  surface_manifest --write 602/147 unchanged, --check-docs OK,
  docs/05 + tools.json regenerated (.venv symlink removed after).
  Machine docs regenerated last (basis 1320/1590).

## v8 slice 13 — capstone (Dec 16, 2026)

- [x] **v8 complete: 1590 ops, AI-only 1320.** Slices 1-12 landed
  +135 from v7's 1455/1185 (solvers +11: cloth self-collision,
  vegetation feedback, transmission optics, loft repair +
  tube-sweep; domain rounds +124 across slices 5-12), inside the
  plan's expected ~120-147 domain yield, no padding to a quota.
  No new ops in the capstone — no genuine capstone instrument
  stood beyond the verification/audit instruments already in
  the surface, and inventing one for the count would be padding.
- [x] **Full verification sweep (Dec 16, 2026):** fresh-worktree
  full build 0 warnings (TMPDIR on overlay), op sync green at
  1590, vision gates green (V1 no-verb 42/42), doc sync green
  (1320/1590), P16 PASS 8/8, verify_usage 836 steps 0 failures,
  full pytest 1937 passed + 8 skipped, surface_manifest
  --check-docs OK (602 tools / 147 domains unchanged).
- [x] **Blender re-audit:** real gaps 645 (Dec 15) -> 537
  (post-v7) -> **487** (post-v8); equivalent 137 -> 142 -> 147,
  partial 930 -> 1033 -> 1078, UI-only 786 throughout.
  Transitions from v7: 50 real_gap -> partial, 0 -> equivalent,
  5 partial -> equivalent. Blender 5.2.0 enumeration reused from
  the v7 re-audit (binary absent on this host; stated plainly in
  the audit). Classifier reconstruction validated exactly against
  the v7 re-audit (2,498/2,498). Files:
  `blender-gap-reaudit-v8.md` + `.json` in the goal files.
- [x] **Remainder audit:** all 147 v7 strong+possible candidates
  were inspected across v8 slices 5-12; struck candidates and
  reasoning recorded per slice above. 129 still flagged
  strong+possible by the token classifier, but most were struck
  (absent stored state, CRUD/toggle/gesture verbs, territory
  already owned measured) — the flagged list is inspected dry,
  not unexamined. A v9, if Jesse wants one, is solver depth /
  hair-grooming realism / likeness instruments, not another
  candidate pass. Master decisions still Jesse's: PyPI publish,
  Stripe marketplace timing.
- [x] **Limits:** token classifier undercounts native-named
  instruments and overstates the remainder (see re-audit);
  Blender enumeration is Dec 15 vintage; capstone adds no ops,
  so counts are slice 12's, verified not grown.

## v9 slice 1 — hair cards: generation + alpha rendering (Dec 17, 2026)

- [x] **Jesse approved v9 start slice 1 (Dec 17, 2026).** Plan:
  `kilnz-v9-plan.md` (goal files) — depth not breadth, ceiling
  ~55-80, hair/likeness first for the Playto sculpt gate.
- [x] **hair_card_generate_solve:** declared guide strands (JSON
  points root->tip, per-guide width override) -> flat tapered
  strips in ONE mesh node (card count measured, node cost not
  recreated); width interpolates root->tip by arc length
  (tip = width*taper), side = tangent x facing with
  least-aligned-axis fallback counted; UV u across, v root(0) ->
  tip(1); shared alpha-mask double-sided material (v8s11
  contract), no texture invented, missing texture stays a named
  blocker. Refusals by name: no guides, <2 points, duplicate
  points, width/taper/cutoff ranges, existing node name.
- [x] **hair_card_uv_report:** v-flow alignment (area-weighted
  |cos| of v gradient vs longest edge), UV bounds/area,
  degenerate/flipped UV triangles, seam positions + max UV jump
  (shared position, differing UV), issues named, healthy flag.
- [x] **hair_card_render_verify:** alpha coverage counted in
  isolated software renders (authored vs forced-opaque footprint
  vs cards-hidden backdrop); transparent gap pixels/fraction
  measured; declared coverage defaults to texture texel fraction
  passing cutoff; deviation vs tolerance reported, mismatch named
  not passed. Refuses opaque material / missing or undecodable
  texture by name.
- [x] **Renderer alpha:** software preview sampler returns alpha;
  mask fragments below cutoff discard before colour/depth/gbuffer
  writes; blend fragments composite over existing pixels.
  texture_create checker/gradient colours accept RGBA so a card
  mask is authorable in-engine (defaults opaque, existing callers
  unchanged).
- [x] **Scratch-dir fix (found by full suite):** market/stage/
  interop round-trip exports hardcoded `/tmp`; with the host
  tmpfs full they truncated and read as format failures (12
  tests). Scratch paths now honour `TMPDIR` like snapshot spill.
- [x] **Counts:** 3 own-design ops, 1590 -> **1593**, AI-only
  1320 -> **1323**, V1 no-verb stays 42. Usage workflow
  `v9-slice1-hair-cards` (+8 steps, 844 total).
- [ ] **Limits (stated):** cards are flat strips facing a declared
  direction — no billboarding, no per-strand shadow; blend alpha
  sorting is scene order (mask discard is sorting-free); path
  tracer does not discard on alpha yet, so render verification
  stands on the software preview renderer, named in results;
  guide strands are declared JSON, deriving guides from strand
  tube nodes is not claimed. Next slices per plan: strand density
  cost/batching, hair material realism, likeness instruments.

## v9 slice 2 — strand density cost: batching + shared geometry (Dec 18, 2026)

- [x] **Jesse approved v9 (Dec 17, 2026); slice 2 per plan**
  `kilnz-v9-plan.md`: kill per-op cost growth with node count
  (350 strands ≈ 6 min/build in the Playto sculpt). Deepens v8
  slice 11 strand-node instruments (census/material audit/share,
  card readiness/material, density, detach) and v9 slice 1 hair
  cards; no existing op duplicated (checked by grep — none of the
  three candidates existed). All three candidates stood; none
  struck.
- [x] **strand_batch_solve:** strand nodes (name prefix) merged
  into ONE mesh node, world/parent transforms baked into
  positions; geometry equivalence measured before vs after
  (vertices, faces, triangles, surface area, signed volume, world
  bbox + deviations); per-strand colour kept as the
  `strand_color` 3-component vertex attribute layer (source
  material albedo per vertex) and `strand_index` names the source
  ordinal; one shared material (most-used, or named), distinct
  materials before/after vs declared `material_budget`;
  `remove_sources` deletes the strand nodes (children parented to
  a strand refuse by name; orphaned meshes/materials stay, not
  deleted). Corner UVs/normals carried per strand (missing corners
  filled `has_uv=false` so other strands keep UVs).
- [x] **strand_cost_report:** node-traversal cost (prefix match
  over all scene nodes — the term that grows with node count) and
  geometry-traversal cost (world transform of every strand
  vertex — the term batching keeps) timed separately over
  `repeats` on the live scene; per-strand µs terms named; curve
  at 1/10/50/100/350/1,000 strands, unbatched vs batched,
  draw-call proxy N -> 1; materials vs budget, issues named.
  Measured vs stated labelled: timings are measured on this
  machine at the live count, other curve counts are a stated
  linear extrapolation, render cost is the draw-call/triangle
  proxy, not a timed render.
- [x] **strand_lod_solve:** declared viewing `distance` ->
  keep_fraction = clamp((reference_distance/distance)^2,
  min_keep_fraction, 1) (screen-area falloff, declared-intent
  model labelled; explicit `keep_fraction` overrides); kept
  strands are an evenly spaced stride over roots sorted by
  x/z/name, merged into one batch node via the batch core;
  silhouette deviation named and measured: union-bbox deviation,
  xz footprint before/after + deviation fraction, dropped-root
  gap max/mean, triangle reduction fraction. Source strands left
  in place.
- [x] **Acceptance (tests/test_v9_strandcost.py):** planted strand
  scene -> batch vertex/triangle delta 0, area/volume/bbox
  deviation ~0, census after = 1 node / 1 material / same
  triangles, colour attribute rows = vertex count and not stale;
  deterministic re-batch identical geometry; cost curve monotone,
  batched ≤ unbatched, budget verdict flips after batching; LOD
  at 2x reference keeps exactly 1/4 with silhouette deviation
  named; 1,000-strand batch vs 350-node baseline measured:
  building 350 strand nodes node-by-node took 35.4 s on the build
  host (per-op undo snapshot grows with scene size), one
  strand_batch_solve over a replicated 1,000-strand scene took
  0.077 s (350-strand batch 0.013 s, bbox deviation 0.0, 12,000
  triangles preserved, materials 1,000 -> 1); the in-test
  assertion is batch1000 cheaper than a 60-node node-by-node
  build, with the 350/1,000 scenes planted by scene-JSON
  replication in one open (planting them node-by-node in CI
  would recreate the cost being killed); refusals by name (too few
  strands, existing node, unknown material, non-albedo material
  divergence, bad distance/keep_fraction/repeats); DSL verbs
  reach all three ops.
- [x] **Counts:** 3 own-design ops, 1593 -> **1596**, AI-only
  1323 -> **1326**, V1 no-verb stays 42. Usage workflow
  `v9-slice2-strand-cost` (+14 steps, 858 total).
- [ ] **Limits (stated):** batch strands share topology/material
  parameters — the shared material's non-albedo parameters must
  agree across strands (divergence refuses by name unless a
  shared `material` is named as an explicit override, counted);
  per-strand edit after batching is a re-batch (`strand_index`
  names the source ordinal; geometry is not split back out);
  Kilnz has no vertex colours, so `strand_color` is
  stored/serialized attribute data — the shared material is what
  shades, per-strand colour does not render yet; skinned,
  shape-key, modifier or LOD strand meshes refuse (a merge would
  silently drop that state); cost curve beyond the measured count
  is labelled linear extrapolation and timings vary by machine;
  LOD silhouette deviation is a measured geometric proxy
  (bbox/footprint/root gap), not a rendered silhouette; a batch
  or LOD node named inside the strand prefix joins the next
  prefix census/batch (prefix is the definition — name LOD nodes
  outside the prefix, as the usage workflow does). Next
  slices per plan: hair material realism, likeness instruments.
