# mem20kilnz

A cleanroom, agent-first 3D subsystem for mem20: a C++ geometry kernel driven
over JSON-RPC, wrapped in a Python package with budgets, a read-only glTF
validator, and a CLI that turns a written brief into a real asset.

There is no human frontend. The caller is an agent — AI use only
(Jesse, Dec 7, 2026). Preview PNGs exist only as agent verification,
not as a human canvas.

## Install

One command, download and install, working Kilnz:

    pipx install mem20kilnz
    kiln doctor

Second front door, same package underneath:
`curl -fsSL https://kilnz.mem20.com/install.sh | sh`.

**Not yet published (Dec 11, 2026):** the package is not on PyPI and
kilnz.mem20.com is not live — both wait on Jesse's explicit go-ahead.
The wheel (prebuilt engine binary + bundled native libraries, Linux
x86_64 glibc >= 2.35), the checksum-verifying installer, and CI proving
both on clean machines are built and tested; see
[docs/INSTALL.md](docs/INSTALL.md) for the honest platform matrix,
source install, and the publish-day checklist. The discovery-first
agent skill ships in the package and at `skills/kilnz/SKILL.md`.

## What is actually implemented

Everything below is exercised by the test suite or the CLI in this repo. It is
not a roadmap.

- **573 ops** on the C++ kernel, with an automated drift guard
  (`tests/check_op_sync.py`) that fails if the advertised list and the
  dispatcher ever disagree.
- **glTF 2.0 / GLB import and export.** Geometry (positions, indices) round-trips
  without loss. 17 fixtures are covered; malformed files are rejected with a
  reason rather than crashing.
- **OBJ import and export.** Export writes `vt` lines, faces as `v/vt/vn`,
  and a real `.mtl` with `map_Kd` / `map_Bump` / `map_Ke` pointing at the
  texture files written alongside; import keeps the per-corner UVs and
  normals the file carried.
- **FBX export (new in v1.5 Pillar 2) and import, both via assimp 5.3.**
  Export (`export_fbx`) writes geometry, UVs, normals, skinning, diffuse
  colour, the embedded diffuse texture and animation curves (FBX 7.5
  binary). The export report names what the format cannot carry:
  metallic is dropped (no FBX/Phong slot), roughness is mapped to Phong
  shininess, the emissive colour is in the file but assimp writes no
  EmissiveFactor, and assimp invents Ambient/Specular (0.2, 0.2, 0.2).
  Import reads bones and skin weights back (joints, inverse-bind
  matrices, per-position weights). Full PBR parity needs a cleanroom
  FBX writer — scoped as the follow-on, not built here. The FBX file
  has not yet been opened in Blender 5.2; that verification is still
  open (no Blender on this host).
- **Textures.** Materials carry base-colour, metallic-roughness, normal,
  occlusion and emissive slots over a scene texture store (encoded PNG/JPEG
  bytes with real width/height read from the file header, checked against
  the `budgets.py` texture cap for the role). Five ops: `texture_import`,
  `texture_create` (checker / gradient PNG generated in memory),
  `set_texture`, `uv_box`, `uv_planar`. The GLB exporter links all five
  slots and the GLB importer preserves them, byte-identically.
- **Node-graph shading (v4.0 P5).** A material shader graph, distinct from
  the P9 op graph: `value` / `color` / `texture` / `mix` / `math` /
  `normal_map` nodes feeding one `output` node, evaluated demand-driven
  with cycle detection that names the node and the path. Eleven ops
  (`shader_create` … `shader_apply`, `pbr_check`), each with a DSL verb.
  An output socket the graph never touched keeps the base material's
  value; out-of-range factors are refused, never clamped. A graph
  produces exactly the material the equivalent `set_material` sequence
  produces — asserted field-for-field in `tests/test_shader_graph.py`.
- **Full glTF 2.0 core PBR (v4.0 P5).** Materials hold opacity and alpha
  mode (opaque / mask / blend with cutoff), double-sided, normal scale
  and occlusion strength alongside the five texture slots. The GLB
  exporter writes `alphaMode` / `alphaCutoff` / `doubleSided` /
  `normalTexture.scale` / `occlusionTexture.strength` only when they
  differ from the spec defaults, so a material that never set them
  exports exactly as before; the importer reads them back.
  `pbr_check` validates every material against the core rules and
  reports what the exporter will write; KHR_materials_* extensions are
  reported as not held, never claimed. FBX and OBJ do not carry the new
  fields. Blender 5.2.0 reads the exported material back as BLEND /
  backface-culling off / metallic 0.7 / roughness 0.35 / normal-map
  strength 2.0 (measured Dec 10, 2026).
- **Animation, all of it (v4.0 P6).** Clips of per-channel f-curves
  (step/linear/bezier, tangents) with easing on every segment — the
  analytic sine/quad/cubic/quart/expo/circ/back/bounce/elastic
  in/out/inout curves, measured by `ease_eval` — plus `curve_report` /
  `curve_edit` (delete, move, retime with collision refusal, set
  value/interp/ease/tangents). Drivers compute one channel component
  from another by a named expression, cycle-refused, evaluated in
  dependency order. NLA strips layer clips over the active clip with
  repeat, weight, fades and replace/additive blending. `anim_bake`
  samples the whole stack (optionally with drivers) into a plain
  linear clip — how easing/NLA/drivers reach glTF, which carries none
  of them; loss prediction names all three until baked.
  `motion_path` keys a node or rig root along an arc-length
  Catmull-Rom spline at constant speed, facing travel. Thirteen ops,
  each with a DSL verb. Procedural gaits and goal motion plans are
  Family I (`rig_procedural_gait`, `rig_motion_plan`).
- **Curves, text, metaballs, volumes, clouds (v4.0 P8).** NURBS
  curves/surfaces with loft/sweep/revolve (P7) and homogeneous fog
  (P11) already existed; this slice built the gaps. `text_create`
  extrudes a string from a real TrueType font file on the host —
  cleanroom glyf/cmap/hmtx/kern reader, quadratic outlines
  flattened, triangulated with holes, watertight — with measured
  advance/cap height/volume; no font is vendored and a missing
  font is refused by name (kern-table kerning only, no GPOS, no
  hinting, no CFF). Metaballs are an implicit field with compact
  support (Wyvill polynomial, negative strength carves),
  evaluable analytically (`metaball_field`) and polygonized by
  scalar-field surface nets (`metaball_polygonize`, volume
  measured against the analytic iso-sphere). Clouds are bounded
  heterogeneous volumes — fBm value-noise extinction in a box
  with edge falloff — rendered by the path tracer via delta
  tracking, with shadow transmittance (Sun included) by
  deterministic optical-depth quadrature; a constant-density
  cloud reproduces Beer-Lambert exactly, which is how the tests
  measure extinction. `curve_measure` reports NURBS arc length
  and bounds; `curve_mesh` builds a capped bevel tube along a
  curve with parallel-transport frames. Ten ops, each with a DSL
  verb, measured in `tests/test_p8_curves_text.py`.
- **Physics (v4.0 P12).** Collision-proxy gate checks, motion plans
  and clip machinery already existed; this slice built the dynamics.
  Five ops, each with a DSL verb, fixed-step deterministic CPU
  simulation in double precision: `physics_rigid` (spheres and
  oriented boxes with inertia, restitution and Coulomb friction;
  sphere-sphere, sphere-box, box-box SAT and plane contacts;
  distance-rod and spring constraints), `physics_cloth` (PBD grid,
  structural/shear/bend constraints, plane/sphere colliders),
  `physics_soft` (PBD mesh-edge constraints plus a volume/pressure
  constraint), `physics_particles` (seeded emitter, cone spread,
  lifetime, drag, plane bounce; same seed replays bit-identically)
  and `physics_field` (analytic gravity/wind/wind-drag/drag/vortex/
  attractor accelerations, shared by every solver). Simulations are
  pure functions of their spec and bake into the scene on request:
  rigid bodies and particles to location/rotation/scale clip
  tracks, cloth and soft bodies to shape keys plus a morph-weights
  clip — both ship in a GLB (morph targets and a weights channel,
  new in this slice). Measured against analytic results in
  `tests/test_p12_physics.py`: free fall exact under velocity
  Verlet, bounce rebound at e^2 of the drop, pendulum period
  2*pi*sqrt(L/g), elastic collision velocity exchange, cloth
  constraint error and collider clearance, soft volume recovery,
  particle alive-count arithmetic. (v4.5 slice 5: box-box
  contacts build a clipped manifold and the solver is accumulated
  sequential impulses — stacks rest stably; still no mesh-mesh
  collision.)
- **Sequencer + motion tracking (v4.0 P14).** NLA strips, drivers,
  easing, `anim_bake`, Family L keyframe sheets/GP buffers/MJPEG
  video and `factory_shot` already existed; this slice built the
  shot timeline and the tracker. Eight ops, each with a DSL verb:
  `seq_config`/`seq_add`/`seq_remove` place scene/color/image
  strips on channels with in/out points, speed and fade ramps
  (a crossfade is a higher-channel strip fading in over the one
  beneath); `seq_report` is the exact cut list (placed ranges,
  mapped scene in/out, top-strip runs, gaps, same-channel
  overlaps, and an honest "audio: none"); `seq_render` renders
  the timeline to MJPEG AVI and/or PNG frames with exact frame
  counts and a deterministic hash. `track_points` tracks feature
  points across rendered scene frames or supplied PNG files by
  colour Lucas-Kanade verified with colour NCC (global NCC search
  as recovery); `track_camera` solves the camera by
  Levenberg-Marquardt PnP over the renderer's exact projection
  and can bake the solve to a camera node + clip;
  `track_validate` measures drift and solve error against a known
  camera path. Measured on synthetic footage (24 frames,
  320x180, six interior points on textured faces, camera swing
  eye (4,2,6.5) to (-4,2,6.5)): mean drift 0.27 px, max 0.97 px,
  0 lost; camera from tracked points mean eye error 0.08 m,
  forward error 0.54 degrees, reprojection RMS 0.19 px; solver
  fed exact projections recovers the eye to 0.007 m mean. The
  software preview now samples base-colour PNG textures
  (perspective-correct UVs), so sequencer scene strips and
  tracking footage show the texture the path tracer already saw.
  Named limits: image strips are nearest-neighbour
  stretched PNG only; geometric corners and occluded points
  drift badly under template tracking (measured, in TODO.md) —
  track textured surface points.
- **FreeCAD tail (v4.0 P15).** STEP/IGES, the sketch solver, the
  solid kernel, geometry-intelligence measures and character
  rigging already existed; this slice built the remaining tail.
  Twelve ops, each with a DSL verb: `draft_create`/`draft_add`/
  `draft_report`/`draft_export` (named 2D entity sets on a plane —
  line/rectangle/circle/arc/polyline/dimension/annotation,
  dimensions measured from endpoints, SVG/DXF export);
  `cam_toolpath` (2.5D profile/pocket/drill, tool-radius offset,
  stepdown passes, millimetre G-code with feed/spindle recorded,
  cut length and time estimate measured; no machine controlled);
  `robot_create`/`robot_fk`/`robot_ik` (serial kinematic chain,
  exact FK, damped-least-squares IK with joint limits and
  measured end-effector error, position only);
  `bim_element`/`bim_report` (parametric wall with real opening
  cutouts, slab, column, beam as mesh nodes with analytic
  quantities checked against measured mesh volume);
  `inspect_deviation` (closest-surface deviation vs a reference:
  max/RMS/signed/within-tolerance); `measure_query`
  (distance/angle/length/area/volume). Measured: pocket tool
  centre stays inset by the tool radius, 2-link IK error
  4.4e-14 m in 6 iterations, wall-with-two-openings analytic
  volume 2.892 vs mesh 2.8920001, translated-cube deviation
  max 0.01 / RMS 0.01/sqrt(2) / 50% within 0.005. Named limits:
  no draft constraint solver (that is the P7 sketch), no CAM
  post-processor dialect beyond plain linear G-code, no robot
  orientation targets, no IFC export.
- **Agent-only acceptance floor (v4.0 P16).** Jesse redefined the
  MSPaint floor on Dec 11, 2026: the eight criteria in
  `PROPOSAL.md` §5 judged by an agent through the protocol, not a
  human at a canvas. `tools/p16_acceptance.py` is the judge — it
  drives the real binary over JSON-RPC, counts interactions, and
  reports each criterion separately with measured evidence (2
  interactions to a finished GLB; no banned vocabulary on the
  default path; prompt and explicit paths byte-identical; 85
  mutations undone with narration; a mid-task session handed to a
  fresh engine with scene, markers, journal and undo intact).
  Building it fixed three real gaps: plain-error fixes that offered
  alternatives and an unmatched fallback that repeated raw jargon,
  an 80-snapshot undo cap (undo and journal are now unlimited),
  and save writing the scene only — save now writes the whole
  session (`_session`: undo, redo, journal, tick) and open restores
  it exactly; a plain scene JSON still loads undoably. No new ops.
- **Collaborative agent modelling (beyond v3.0).** Several named
  actors build one scene through the shared journal
  (`collab_join`/`collab_leave`/`collab_presence` for who is in
  the scene and what they last did; `collab_submit` for an op
  batch authored against a journal head — disjoint touch sets
  merge in journal order, same-object conflicts refuse with every
  conflicting entry named and the refusal journaled as data;
  `collab_undo` reverts one actor's submission by journal
  reconstruction without clobbering another's, refusing over
  dependent work; `collab_log`/`collab_replay` read the journal
  and rebuild the scene from it alone, byte-identical). Actors
  share one engine over RPC — no network server, no
  multi-process sync claimed. 7 ops, 514 → 521.
- **Public asset marketplace (beyond v3.0), provenance as
  product.** `market_list` snapshots a node's subtree as GLB
  bytes frozen at listing time, SHA-256 hashes them, and records
  seller, title, tags, licence, price, the Family C provenance
  manifest (per-mesh geometry hashes + recipe hash) and the
  Family F gate verdict measured at listing time.
  `market_search`/`market_listing` discover listings and inspect
  provenance; `market_acquire` verifies payload and manifest
  hashes against the listing before granting a licence and
  appending to the ledger (optionally writing the delivered
  GLB); `market_verify` checks delivered bytes against a listing
  so tampering fails by name; `market_delist` withdraws a
  listing (seller only); `market_ledger` reports transactions
  and per-actor totals. Price is recorded data only — no payment
  rail is connected, no money moves, and every result states
  settlement as "not settled — no payment rail connected";
  whether it becomes a real-money shop is Jesse's master
  decision. Skinned assets and snapshots over 64 MiB are refused
  by name; animation is not carried in the snapshot. 7 ops,
  521 → 528.
- **Manufacture-grade solid kernel (beyond v3.0, completes
  v4.0).** Booleans are exact on any valid closed solid, convex
  or not: each split piece is classified against the other
  solid's actual surface (BVH ray parity, exact winding-number
  fallback), so torus, L-bracket and NURBS-derived solids
  (loft/sweep/revolve at full density) union/intersect/
  difference with the volume identity exact on the tessellated
  operands (torus/box union 1.330004 + intersect 0.114096 =
  torus 0.444100 + box 1.0; loft at nu=64/nv=32 + box union
  6.317225). `solid_create` accepts torus; `solid_from_mesh`
  accepts any closed mesh; an invalid operand or result is
  refused with the defect named, never stored wrong. Fillets
  remain convex-only and refuse non-convex input by name.
  `solid_manufacture_check` answers "can this part be made"
  with measured evidence: watertight/manifold defects named,
  enclosed voids with void volume, separate bodies,
  self-intersections located, sampled minimum wall thickness
  (inward ray from every surface centroid; sample count and
  method reported — a sampled minimum, not a proof), overhang
  area against a build direction with base-plate area
  separate, held tolerances (smallest edge/face, worst
  planarity deviation), and a pass/fail verdict against caller
  thresholds (`min_wall`, `max_overhang_fraction`,
  `overhang_angle`, `build_dir`, `allow_voids`). 1 op,
  528 → 529. Evidence in `tests/test_manufacture_kernel.py`.
- **Kernel material repairs (v4.5 slice 2).** `normal_strength`,
  `material_merge` and `slot_clear` close the three Family F gate
  codes that used to be honestly unfixable. The gate now measures
  effective normal strength (map texels with the material's
  `normal_scale` applied, glTF semantics), and `normal_strength`
  solves the scale from the map to a target mean deviation using
  the same measurement — a flat map, or one whose texels point
  into the surface, is refused with the measured floor named.
  `material_merge` consolidates two materials (`into` wins every
  scalar; empty slots adopt `from`'s textures; nodes reassigned;
  orphaned textures dropped and reported). `slot_clear` empties a
  texture slot and drops a texture left unreferenced.
  `gate_fixable` now names real repairs for `normal_strength`,
  `over_budget_materials`, `over_budget_textures`,
  `shader_variant_explosion` and `material_slots_over`. 3 ops,
  529 → 532. Evidence in `tests/test_kernel_ops.py`.
- **Import/export fixes (v4.5 slice 3).** FBX import converts by
  the file's declared `UnitScaleFactor` (centimetres per unit):
  Blender files declare 1.0 and now land in metres instead of
  100x too far out, kiln files declare 100 (metres) and round-trip
  unchanged, and the conversion is stated in the import result
  (`unit_scale_factor`, `metres_per_unit`). `import_fbx` also
  imports animation clips (position/rotation/scale node channels)
  through the same core as `mocap_import` instead of dropping
  them; mesh/morph channels and unmatched track nodes are named
  in `dropped_attributes`. Exporters (GLB/FBX/OBJ and the LOD
  files) write the evaluated modifier stack, with applied
  modifiers named in the result (`applied_modifiers`) and
  evaluation losses (skin, shape keys, corner UVs on modified
  meshes) named in `dropped`; the base mesh in the scene is
  unchanged. Shape keys decimate with the mesh through the QEM
  collapse mapping, so LOD GLB files carry morph targets, and
  GLB import reads morph targets back as shape keys. No new ops
  (532). Evidence in `tests/test_v45_import_export.py`.
- **Geometry fixes (v4.5 slice 4).** QEM decimation no longer
  inverts faces: the flip guard now tests every surviving incident
  face (it used to test only the two faces that die in the collapse),
  anchored against the carried vertex normals so gradual rotation
  cannot accumulate into a flip, and the duplicate hole-fan
  retriangulation is gone. A 32-segment sphere's LOD1/2/3 went from
  51/50/39 flipped faces to 0/0/0 with ceilings exact, so
  `geo_lod_autorepair` is a no-op on those cases. Collapse cost is
  seam-aware and cross-chart UVs are never averaged: acceptance-asset
  LOD UV deviation max fell from 0.50/0.45/0.40 to 0.0811 at every
  level. Graph transform nodes are renamed `mesh_translate` /
  `mesh_rotate` / `mesh_scale` (they bake into vertices; the
  `translate`/`rotate`/`scale` ops move a scene node) with the old
  names as canonicalised aliases. No new ops (532). Evidence in
  `tests/test_v45_geometry.py`.
- **Render/physics/sequencer/tracking gaps (v4.5 slice 5).** The
  path tracer samples normal, occlusion and emissive textures
  (was base colour + metallic-roughness): emissive map replaces
  albedo in the emission term (black map + emission 1 renders
  black; red map renders red), occlusion attenuates indirect
  light only — black map under sky darkens the floor, under a Sun
  alone it matches the control (glTF semantics) — and the normal
  map perturbs shading through the UV-gradient tangent frame
  scaled by `normal_scale`. Box-box contacts build a manifold by
  incident-face clipping and the rigid solver is accumulated
  sequential impulses with resting-contact damping: a 5-box stack
  (6 s at 240 Hz) rests at stacked heights within 3 mm, speeds
  ≤0.04 m/s, rotation ≤0.5°; an offset stack holds too. The
  sequencer has audio strips: WAV (PCM 8/16/24/32 + float,
  1–2 channels) placed sample-accurately on the frame grid with
  gain, source offset and per-sample fades, mixed and muxed into
  the AVI as a PCM stream and/or written as a WAV sidecar, peak
  and clipped count reported. Camera roll is represented
  (`rotation_deg.z`, both renderers) and solved: synthetic
  footage at 20° roll recovers roll to 0.00° from exact
  projections and 0.22° from tracked points, drift unchanged.
  No new ops (532). Evidence in
  `tests/test_v45_render_physics_seq_track.py`.
- **Real CPU neural inference (v4.5 slice 6).** Jesse's call,
  Dec 11 2026: small real inference behind Family L, no fake
  generation. `gen_neural_generate` runs LCM_Dreamshaper_v7
  (SimianLuo, MIT licence, pinned revision) diffusion on CPU via
  ONNX Runtime 1.20.1 — CLIP BPE tokenization, LCM scheduler with
  guidance w-embedding, VAE decode — writing a PNG texture/image
  plus provenance (model revision, per-file weight SHA-256, seed,
  steps, guidance, timesteps, measured latency) in genpipe state.
  Weights (4.1 GB) and the runtime are fetched by
  `tools/fetch_neural.py` into a cache/gitignored directory, never
  committed; every weight hash is re-verified before generation.
  Without backend or weights the op refuses by name — no
  procedural fallback, no safety checker (stated in results).
  Same seed reproduces byte-identical output. Measured on this
  host under heavy contention (load ~6-10, 1.5 shared CPUs):
  128x128, 2 LCM steps, guidance 8.0 in 344 s (peak RSS 3.05 GB);
  defaults 256x256, 4 steps in 219 s (peak RSS 3.72 GB);
  output stddev 39.3, 232 distinct values, visually a rusty
  metal texture for that prompt. 2 new ops, 532 → 534. Evidence
  in `tests/test_v45_neural.py` (generation bounded to 128x128,
  2 steps; skips with reason named when weights/backend absent).
- **Sculpt-build fixes (#584, Dec 12, 2026):** primitives and NURBS
  tessellation generate real UVs, so base-colour textures sample
  consistently in preview/path-trace renders (before: one texel
  everywhere — zebra white, axolotl black); renders and texture
  assignment warn by name when a texture cannot sample as authored;
  colour ops report tint/shared-material effects; smooth-before-weld
  no longer tears holes and weld is true-distance; the gate names
  fully buried meshes (`buried_mesh`); import gains `auto_weld`;
  LOD refusals name the target count. No new ops (534). Evidence in
  `tests/test_fix584.py`.
- **Beauty (v4.5 slice 8).** Jesse swapped beauty ahead of Stripe
  Dec 11 2026 ("no marketplace for models that aren't beautiful
  yet"). The axolotl loop encoded as six ops: `beauty_critique`
  (silhouette IoU vs reference turnaround views, colour histogram
  distance, proportion ratios vs measured observations, named
  defects with suggested ops, documented `beauty_score`, record in
  provenance), `beauty_form` (cross-section profiles, axis ratios,
  mirror IoU, detail density, sharp-edge census), `beauty_wear`
  (geometry-driven edge wear / cavity grime / scratches baked into
  base/roughness/normal/occlusion maps, seeded, edge-vs-face
  contrast measured), `beauty_finish_texture` (neural-as-clay
  finishing: seamless wrap cross-fade, palette harmonisation,
  denoise, resize — any input texture, neural refusal propagates by
  name), `beauty_present` (turntable/contact sheet under a fixed
  studio rig, deterministic, scene restored), `beauty_compare`
  (side-by-side verdict; no winner claimed without a reference).
  Fixed 5-brief benchmark (`tools/beauty_benchmark.py`): mean score
  0.706 → 0.821 after one named-fix iteration; fuel-barrel
  ZCorpse-style prop A/B 0.718 → 0.856. Meshy comparison not run
  (no API access/weights in repo; competitor numbers never
  fabricated). 6 new ops, 534 → 540. Evidence in
  `tests/test_v45_beauty.py`.
- **Reference library + OCR (v5 slice 2).** Jesse, Dec 12 2026:
  reference images and measurements stored where the agent accesses
  them live, out of active context but readily available. Eleven
  ops: `ref_subject_add`, `ref_view_add` (seven-view turnaround /
  texture reference indexed by subject/view/stage, path + SHA-256 +
  measured dimensions + provenance source/licence/measurer/date),
  `ref_measure_add` (structured ratio/angle/length/colour),
  `ref_palette_set`, `ref_query` (one view/measurement/palette,
  bounded answer, live file_status ok/missing/changed), `ref_list`
  (index only), `ref_brief` (assembles the beauty_critique/lens
  brief shape from stored evidence), `ref_verify` (re-hash every
  view file, name missing/changed), `ref_remove`, `ref_ocr_status`,
  `ref_ocr_ingest` (dimension labels from blueprint/spec images via
  tesseract, CPU-only; no backend = named refusal + manual
  `ref_measure_add` path, OCR never faked, raw recognised text
  returned for audit). Persisted in scene JSON. 11 new ops,
  540 → 551, all own-design. Evidence in `tests/test_v5_reflib.py`.
- **Lens viewport (v5 slice 1, Jesse Dec 12, 2026 — not AI-first,
  AI-only):** live camera ops (`view_orbit`/`view_pan`/`view_zoom`/
  `view_spin`/`view_preset`/`view_save`/`view_recall`/`view_focus`/
  `view_turntable`/`view_state`) with state persisted in provenance
  across sculpt ops; ten lenses (`lens_contour`, `lens_depth`,
  `lens_linework`, `lens_normal`, `lens_uv`, `lens_material`,
  `lens_section`, `lens_ghost`, `lens_curvature`, `lens_thickness`)
  each returning image + exact measurements from render buffers
  (depth/normal/id/uv/world — picture as code); `pixel_measure`/
  `pixel_pick` trace any pixel to the geometry that placed it.
  `beauty_critique` defects name their lens. Deterministic
  (byte-identical re-render, hash in result), missing data named.
  Acceptance: zebra-class body form flow-break pixels 100 → 0 in
  3 lens-guided iterations. 22 new own-design ops, 540 → 562
  (AI-only count 270 → 292 of Jesse's 1,000). Evidence in
  `tests/test_v5_lenses.py`.
- **Memory-bounded sessions (#581, Dec 12 2026).** Undo snapshots
  were full JSON DOMs of the whole scene per mutating op: RSS
  8 MB → 744 MB after 10 small loft solids, 3,058 MB after 20,
  OOM before 30. Snapshots are now structural deltas (full
  checkpoint every 64 entries) stored as zlib-compressed CBOR,
  spilling to a temp file past a RAM budget
  (`KILNZ_SNAPSHOT_RAM_MB`, default 256 MB); undo stays total,
  worst case it reads off disk. Journal payloads over 64 KB are
  replaced by a named truncation record (op and verdict kept
  whole). Session save streams instead of building one DOM.
  Measured after: 10 solids 39 MB, 30 solids 106 MB, 60 solids
  219 MB — linear in live scene size. Evidence in
  `tests/test_fix581_memory.py` (RSS ceiling soak in CI).
- **Mesh operations** including decimation, normals, booleans, remesh, smoothing,
  subdivision (loop, Catmull-Clark), wireframe, shrinkwrap, symmetrize, extrude,
  bevel, and per-vertex transform ops.
- **Rig operations** including two-bone inverse kinematics, parenting, skinning,
  and pose application. `rig_check` runs inside `gate_validate` whenever
  the scene has a skinned mesh (v4.0 P4): broken weight sums, zero-weight
  vertices and bad joint slots fail the gate, unbound bones warn, and
  `gate_fixable` names the `weight_cleanup` repair. A Blender 5.2.0
  re-pose check is in the suite (`tests/test_blender_repose.py`):
  posing bone B2 by 45° moved 527 of 1106 vertices (max 0.478 m), a
  full 19-bone biped posed at UpperArm.L moved 8 of 54 vertices (max
  0.222 m), and releasing either pose returned the mesh exactly
  (error 0.0). The biped case found a real bug — `skin` measured
  mesh-local vertices against world bone positions — fixed to world
  space in the same slice.
- **Lighting (new in v1.5 Pillar 4).** Sun / Point / Spot lights are real
  scene data — sRGB colour, intensity, range, and (for Spot) the cone
  angle — carried in scene JSON and exported to GLB via
  `KHR_lights_punctual` and to FBX as assimp lights (OBJ cannot carry
  lights, and the export says so). Three ops: `light_add`, `light_set`,
  `light_report` (which also reports per-format coverage; every
  light is live — baking into a texture is the separate `light_bake`
  op, v2.0 P11 slice 2). No default Sun is ever
  injected; a light exists only if an agent or an import put it there.
  The software renderer shades with the lights: a Sun brightens the
  scene, a red Point light tints it red, a Spot's cone direction
  matters. Measured FBX limits, named in the export report: range is
  not carried (assimp's `aiLight` has no range field), colour and
  intensity travel as one effective colour, and the written colour is
  pre-divided by 10 because assimp's FBX exporter writes a constant
  Intensity of 1000.0 while its importer applies Colour × Intensity /
  100 — without the division every re-imported light would be 10× too
  bright.
- **A natural-language and JSON-RPC agent surface.** The engine prefers, in
  order: literal JSON, the kiln DSL, a built-in English intent handler, then an
  LLM.
- **A provenance journal.** Every applied op is recorded with its verdict,
  including the ones a language model invents internally and which never arrive
  at the kernel.
- **Authored triangle budgets** per asset family, with detail tiers and LOD
  ceilings (`mem20kilnz/budgets.py`).
- **LODs that actually ship.** The `lod` op builds LOD1–3 with the QEM
  decimator at 60 / 30 / 15% of the LOD0 triangle count, preserving
  UVs, normals and skin weights through the decimation (the old
  version dropped UVs and left skin indexed by dead vertices). The
  `export_lods` op writes `_LOD0`…`_LOD3` files in GLB, FBX or OBJ —
  separate files, not a single GLB with an MSFT_lod extension, because
  Blender does not list MSFT_lod, Godot 4 does not build LOD groups
  from it, and FBX/OBJ have no LOD extension at all. Each level is
  measured on export: triangles at or under its ceiling, 0 degenerate
  / non-finite / non-manifold, textures, skin and lights carried (OBJ
  honestly cannot carry lights). A level that cannot reach its ceiling
  fails with the reason instead of shipping over budget.

## v1.5 — released Dec 8, 2026 (package 1.5.0)

AI-first 3D modeler set to rival Blender, diamond quality — see
`DESIGN-1.5.md` for the design, `VISION.md` for the long-term view,
and `SPEC-STAGES-GATES-OBJECTIVES.md` for every stage, gate and
objective with the command that proves it. Pillar 1 (textures) is
done: see the Texture ops section in `TODO.md`. Pillar 2 (export
parity: FBX/OBJ/GLB, per-material colour-space tracking) is done:
see the Pillar 2 section in `TODO.md` — one scene exports to all
three formats and re-imports with geometry, UVs, materials, skinning
and animation intact, except the named FBX limits above and the
still-open Blender 5.2 check. Pillar 3 (full rigging: rig families,
control rigs, constraints, foot planting, weight cleanup, mocap) is
done: see the Pillar 3 section in `TODO.md`. Pillar 4 (lighting:
Sun/Point/Spot export to GLB and FBX, renderer shading, baking
deferred with honest reporting) is done: see the Pillar 4 section in
`TODO.md`. PR #525 (no Camera/Sun in GLB, sRGB→linear colours) is
merged. Vision gates V1–V3 run as
`python3 mem20kilnz/tests/check_vision_gates.py`.

## v2.0 P7 slice 1 — solid kernel foundation (branch `kilnz/v2.0/solid-kernel-1`)

A real B-Rep solid in the kernel: faces/edges/vertices with closed,
watertight topology, convex-polyhedron exact CSG booleans (union,
intersection, difference), and a tessellation bridge — six new ops
(`solid_create`, `solid_boolean`, `solid_volume`, `solid_check`,
`solid_tessellate`, `solid_from_mesh`), 144 → 150 ops. Measured:
box–box union 1.5 / intersection 0.5 / difference 0.5 exact;
sphere–sphere lens 0.159173 at segments 32 (−2.7% vs the analytic
ideal, pure tessellation error) and 0.162497 at segments 64 (−0.69%);
the volume identity S1∪S2 = S1+S2−S1∩S2 holds to 1e-6. NURBS +
loft/sweep/revolve landed in P7 slice 2 (below); fillets and
`solid_check` hardening landed in P7 slice 3 (below); the sketch
constraint solver is the final P7 slice. See the P7 slice 1
section in `TODO.md` for the evidence, and `engine/docs/RPC.md`
for the op reference.

## v2.0 P7 slice 2 — NURBS + loft / sweep / revolve (branch `kilnz/v2.0/solid-nurbs`)

NURBS curves and surfaces as real kernel data, evaluated in double
precision by de Boor, plus loft, sweep and revolve builders that
tessellate through the slice-1 bridge into closed solids — seven new
ops (`nurbs_curve`, `nurbs_circle`, `nurbs_surface`, `nurbs_eval`,
`loft`, `sweep`, `revolve`), 150 → 157 ops. Measured: the exact
rational circle evaluates on the circle to 2e-8; loft of two r=1
circles 2 apart gives a cylinder of volume 6.273 vs 2π = 6.283
(−0.16%, converging with resolution: 6.122 at nu=16, 6.281 at
nu=128); sweep of an r=0.5 circle along a straight 3-long path
2.352 vs 0.75π (−0.16%); sweep torus (R=1, r=0.25) 1.228 vs
2π²Rr² = 1.234 (−0.45%); revolve cylinder 6.273 (−0.16%), cone
2.091 vs 2π/3 (−0.16%), torus 1.230 (−0.32%). Solid → mesh → solid
round-trips the loft cylinder with identical volume. Booleans on
NURBS-derived solids are out of scope for this slice — measured: a
lofted cylinder unions with a box at nv=2 but fails at the default
nv=32 (the slice-1 boolean's T-junction splitting does not converge
on the stacked-row triangulation); a torus is refused by the
convexity check. Fillets landed in P7 slice 3 (below); the sketch
constraint solver is the final P7 slice. See the P7 slice 2 section
in `TODO.md` for the evidence, and `engine/docs/RPC.md` for the op
reference.

## v2.0 P7 slice 3 — Fillets + solid_check hardening (branch `kilnz/v2.0/solid-fillets`)

A real fillet op (`solid_fillet`), 157 → 158 ops: all edges of a
convex solid rounded by the offset/Minkowski construction (erode by
r, then flat faces, slerp cylinder strips and slerp-subdivided
spherical patches), or one edge rounded by trimming its two faces
to their tangent lines and inserting a cylinder strip with the end
faces' corners replaced by the arc — the single-edge form only for
extruded ends, anything else refused with the reason named.
Measured (radius 0.1, segments 16): unit cube, all edges, 0.975442
vs analytic 0.975587 (−0.015%); box 2×1×1, all edges, 1.966808 vs
1.967003 (−0.010%); unit cube, one edge, 0.997841 vs 0.997854
(−0.0013%); all watertight, all converging with segment count.
`solid_check` now verifies per-face outward winding — a
mixed-orientation mesh with positive volume fails with "wound
inward" (the slice-2 cap-winding bug class, now caught at load and
at `solid_from_mesh`). See the P7 slice 3 section in `TODO.md` for
the evidence, and `engine/docs/RPC.md` for the op reference.

## v2.0 P7 slice 4 — Sketch constraint solver (branch `kilnz/v2.0/solid-sketch`)

The final P7 slice: a real 2D sketch constraint solver in the
kernel. A sketch is points, lines, circles and arcs plus
constraints (coincident, horizontal, vertical, parallel,
perpendicular, equal length, fixed distance, fixed point), solved
by Levenberg–Marquardt in double precision to a 1e-9 residual
tolerance (length constraints in world units, angle constraints
in radians, via atan2 so the solver must rotate rather than
stretch or collapse the geometry). The status is reported
honestly — fully constrained, under-constrained (with the
remaining degrees of freedom named), or conflicting (with the
worst constraint and its residual) — never faked. A sloppy
rectangle (corners off by up to 0.1) solves fully constrained to
exactly (0,0), (2,0), (2,1), (0,1) and extrudes 3 deep to volume
exactly 6.0 through the existing B-Rep path; a conflicting pair
(distance 2.0 and 3.0 on the same points) reports conflicting
with max residual ≈ 0.5; a single unconstrained line reports
under-constrained with dof 4. Six new ops, 158 → 164, each with a
dispatcher entry, a DSL verb and a `docs/RPC.md` row. **P7 is now
done** — the only remaining P7 item is non-convex booleans, which
was never in scope for these slices. See the P7 slice 4 section
in `TODO.md` for the evidence, and `engine/docs/RPC.md` for the
op reference.

## v2.0 P9 slice 1 — Modifier stack + mirror / array / bevel (branch `kilnz/v2.0/modifier-stack`)

The first P9 slice: a real modifier stack in the kernel. A stack is a
named, ordered, non-destructive list held on a mesh — the base mesh is
never touched by it; evaluation copies the base and applies the enabled
modifiers in order, and `modifier_apply` bakes the evaluated result
into the base. `modifier_eval` reports the geometry after the base and
after each modifier (verts, triangles, volume, bounds, watertight), so
an agent can see what each step did; `describe` lists the stack on
each mesh node. Six new ops, 164 → 170, each with a dispatcher entry,
a DSL verb and a `docs/RPC.md` row. Mirror is in mesh-local space —
mirroring a centred cube is the identity, and mirroring a cube with
its +x face deleted closes it (10 tris, volume 20/3, open → 12 tris,
volume exactly 8.0, watertight). Array x3 offset [2, 0, 0] gives 24
verts, 36 tris, volume 24.0. Bevel is a chamfer with the analytic
volume 8 − 12t² + (16/3)t³ on a 2×2×2 cube: t=0.12 → 7.836416,
t=0.5 → 17/3, both watertight. A lone-edge bevel leaves its two end
corners open (10 boundary edges) — the kernel's `bevel_edges` only
builds a corner fan with ≥ 3 offset verts, and the eval step reports
that honestly instead of hiding it. Stack order is measurable: array
then mirror gives 36 tris and volume 24.0, mirror then array gives 24
tris and volume 16.0. The geometry-node-equivalent op algebra is P9
slice 2, not this slice. See the P9 slice 1 section in `TODO.md` for
the evidence, and `engine/docs/RPC.md` for the op reference.

The second P9 slice: a geometry-node-equivalent op algebra in the
kernel, of Kilnz's own design — a node graph where each node is a
Kilnz op (or a composition of ops), not a copy of Blender's geometry
nodes. An `op` node wraps one of eight value-level mesh ops (mirror,
array, bevel, decimate, subdivide, solidify, extrude, inset) and
calls the same kernel the op calls, so the graph and the op sequence
it stands for produce the same mesh: same triangle counts through
the exported GLB, volumes agreeing to 1e-6 relative (the export is
float32). A `scene_mesh` node reads a scene mesh with its modifier
stack evaluated (`stack: 1`, the default) or the base mesh (`stack:
0`) — the graph/stack composition. A `group` node instantiates
another graph; its parameters are exposed with `graph_param` and
overridden per instance (count 3 → 5 on an arrayed cube: 36 → 60
tris, volume 24.0 → 40.0, the sub-graph itself untouched).
`graph_evaluate` reports one outcome row per node (mesh nodes:
verts, triangles, volume, bounds, watertight; value nodes: the
value; nodes on no path to the output: `evaluated: false`).
One new op, 170 → 171. A graph with a missing input, a cycle, an
unknown op, or an unset op socket is refused with the reason named,
never silently evaluated. See the P9 slice 2 section in `TODO.md`
for the evidence, and `engine/docs/RPC.md` for the op reference.

P10 slice 1 (Dec 8, 2026, branch `kilnz/v2.0/uv-bake`) closes the
two carried texturing gaps: seam-based UV unwrap and texture
baking. `uv_unwrap` is a real LSCM unwrap (least-squares conformal
maps, one chart at a time, solved in double precision by
preconditioned conjugate gradients) over explicit `[a, b]` seam
edges, `"auto"` seams (the complement of a dual spanning tree), or
`"none"`; seams are stored on the mesh so the unwrap reproduces,
and the op reports per-chart area stretch (RMS log stretch),
conformal ratio, flipped and degenerate counts, and overlap. On a
sphere it beats box UVs outright (RMS log stretch 0.1175 → ~0,
mean conformal ratio 1.217 → 1.000, 264 flipped triangles → 0).
`texture_bake` resamples a source texture through UV space — same
mesh, or a different mesh matched by closest point — into a new PNG
in the scene texture store, which the exporters then carry like any
other texture; JPEG sources are refused, because kiln has no JPEG
decoder. Three new ops, 171 → 174. See the P10 slice 1 section in
`TODO.md` for the evidence, including the two real bugs the slice
found and fixed (LSCM solved on split vertices, not per geometric
vertex; the render weld key xor-folded UVs) and what it does not
fix (LOD seam smear; retopology and sculpt are slice 2).

P10 slice 2 (Dec 8, 2026, branch `kilnz/v2.0/retopo-sculpt`) is the
final P10 slice: retopology, sculpt, and procedural noise textures.
`retopo` rebuilds a closed mesh at a target triangle count — voxel
surface-nets extraction by bisection over resolution, triangle
pairing back into near-planar convex quads, then surface-projected
Laplacian relaxation — and reports the measured volume error, quad
ratio, and worst triangle aspect before and after. It beats the raw
`remesh` extraction it stands on outright: a sphere at target 500
goes from 19–39% volume loss to 4.56% (target 3000: 3.06%), and the
relaxation fixes the extraction's sliver triangles (worst aspect
1,848,188 → 2.87). The residual error is honest and explained: the
source sphere's own facets sit inside the analytic sphere (facet
centres at 0.4957 of a 0.5 radius), so the retopo mesh is faithful
to the source, not to the ideal. `sculpt` is three real brushes —
`grab`, `smooth`, `inflate` — with a `(1-(d/r)^2)^2` falloff over a
stated radius and strength, reporting affected vertices and
max/mean displacement in world units (inflate at strength 0.1
moves the centre vertex 0.09979); only positions move, so topology
and watertightness cannot break, and a sculpt undoes cleanly.
`texture_create` gains a `noise` kind: deterministic 2D value-noise
fBm (`fbm`, `billow`, `ridged`; same seed → byte-identical PNG,
different seed → different bytes), carried in GLB exports as a
`baseColorTexture`. Two new ops, 174 → 176. The slice also fixed a
real pre-existing bug its undo test exposed: `Mesh.smooth` was
never written to scene JSON, so every save/load and undo round
trip silently turned a smooth sphere flat-shaded and it exported
as a 1,104-vertex triangle soup instead of 266 shared vertices.
P10 is done; v2.0 moves to P11 render. See the P10 slice 2 section
in `TODO.md` for the evidence.

P11 slice 1 lands the path tracer core: a real multi-bounce diffuse
+ GGX specular tracer (`render_pathtrace`, 176 → 177 ops) with
next-event estimation over every punctual light, shadows, emissive
surfaces as area lights, and base-colour / metallic-roughness texture
sampling, deterministic per seed. Measured: a white plane under a
straight-down Sun renders at sRGB 154 against the analytic
albedo/π + specular (153.8); a sphere's shadow on a plane reads 0
against a lit 187; a Cornell box floor shows red-minus-green 0.0 at
bounces 0 and 28–40 at bounces 4 (second-bounce colour bleeding);
a smooth sphere peaks at 192 where the same sphere at roughness 1.0
peaks at 103, with the same hit count and means within 10%. The
tracer is physically based where the preview is stylised (a Point
is colour×intensity/d², not the preview's 1/(1+0.1d²)). See the P11
slice 1 section in `TODO.md` for the evidence.

P11 slice 2 completes the render — and v2.0 with it: homogeneous
fog (`fog_set`, Beer–Lambert attenuation measured at exp(−1.5) over
3 units), subsurface slab transmission (`sss` / `sss_scale`, a
backlit 0.1 slab reads 229 against the analytic 228), render passes
with a compose op (`render_pathtrace` `passes`, `render_compose`,
composed image matches the direct render within 4 sRGB levels),
a bilateral denoiser (`render_denoise`, local noise 0.00253 →
0.00084 on a synthetic flat field), light baking (`light_bake`,
a white plane bakes to 1/π = 0.3183, matching the direct-only
render), and image-based lighting (`env_set`, a procedural sky or
a lat–long texture — a scene lit only by the sky renders
blue-dominant, the same scene with the env off renders black).
Five new ops, 177 → 182. See the P11 slice 2 section in `TODO.md`
for the evidence. v2.0 is complete; the next version is v3.0
(P13, then P17). P13 slice 1 is done: the 255-feature
registry (`p13_list` / `p13_status`, verified against PROPOSAL.md
§6.2 by grep — 255 novel + 62 parity-equal tracked separately) and
Family A, the intent compiler, fully built — 18 new ops, 182 → 200
(see the P13 slice 1 section in `TODO.md` for the evidence).
P13 slice 2 is done: Family B, self-verification, fully built —
20 new ops, 200 → 220, all measured in `tests/test_p13b.py`
(41 tests). P13 slice 3 is done: Family C, provenance and
determinism, fully built — 20 new ops, 220 → 240, all measured in
`tests/test_p13c.py` (43 tests), including the Family A
suite-ordering wart fix (a suite generated after the plan runs now
scores 10/10). P13 slice 4 is done: Family D, agent protocol,
fully built — 30 new ops, 240 → 270, all measured in
`tests/test_proto.py`. P13 slice 5 is done: Family E, generation
strategy, fully built — 20 new ops, 270 → 290, all measured in
`tests/test_p13e.py` (44 tests). P13 slice 6 is done: Family F, verification
as a service, fully built — 20 new ops, 290 → 310, all measured in
`tests/test_p13f.py` (52 tests). P13 slice 7 is done: Family G, novel geometry
intelligence, fully built — 20 new ops, 310 → 330, all measured in
`tests/test_p13g.py`. Novel built is 146 of 255; families H–L are
`not_built`; P17 has not started. P13 slice 8 is done: Family H, cross-engine
interop, built except H17 Alembic — 17 new ops, 330 → 347, all measured in
`tests/test_p13h.py`. Novel built is 163 of 255; H17 Alembic is `not_built`
(no HDF5/Alembic SDK on this host, no Alembic reader to verify against);
families I–L are `not_built`; P17 has not started. P13 slice 9 is done:
Family I, rigging and animation intelligence, fully built — 18 new ops,
347 → 365, all measured in `tests/test_p13i.py` (53 tests). Novel built is
181 of 255; families J–L are `not_built`; P17 has not started.

An asset is only shippable if it is *within budget*, *structurally sound*,
*faithful to its brief* and *grounded in what the estate already knows*. The
build gate is that seam, and it is wired into six other mem20 subsystems.

| subsystem | function actually called | what it decides |
|---|---|---|
| `memory_engine` | `memory.recall`, `memory.remember` | what the estate knows about this asset family; the build outcome is written back as `agent_generated` |
| `mem20crewz` | `guardrails.Guards.check_clearance` | may this build rest on these facts, or is it a guess with a manifest |
| `mem20verify` | `linters.ALL_CHECKS` (every check invoked) | is the emitted code structurally sound |
| `mem20dreamz` | `verdicts.fidelity_verdict`, `verdicts.divergence` | does the result still serve the brief, and how far did it move |
| `mem20corez` | `mlp.CharMLP.perplexity` | how far the result sits from the model's corpus |
| `mem20cliz` | `build_envelope`, `split_json_flag` | the fleet's shared `--json` envelope |

`BuildGate.prepare()` runs before a build; `BuildGate.judge()` runs after it.
`report.shippable` is `True` only when every subsystem that was asked actually
answered — a part that ran and returned `ok: False` makes the report
unshippable, and a part that was never run (a text-only build has no code to
lint) is marked `skipped` rather than counted as a pass.

### Runnable example

```python
import sys
sys.path.insert(0, "mem20kilnz")
sys.path.insert(0, ".")
from mem20kilnz import ecosystem

out = ecosystem.run_gate(
    "build the prop family mesh at the standard budget",
    "Built the prop family mesh at 4000 triangles.\n"
    "```python\ndef within(n):\n    return n <= 6000\n```\n",
    topic="kiln.readme",
)
print(out["shippable"], out["subsystems"])
```

Real output from that call:

```json
{
  "shippable": true,
  "subsystems": [
    "memory_engine",
    "mem20crewz",
    "mem20verify",
    "mem20dreamz",
    "mem20corez"
  ],
  "context": {
    "ok": true,
    "subsystem": "memory_engine",
    "count": 0,
    "rows": []
  },
  "veto": {
    "ok": true,
    "subsystem": "mem20crewz",
    "vetoed": false,
    "reason": "no fact_ids to veto-check",
    "offenders": [],
    "verdict": {
      "vetoed": false,
      "reason": "no fact_ids to veto-check"
    }
  },
  "lint": {
    "ok": true,
    "subsystem": "mem20verify",
    "checks": 4,
    "issues": [],
    "clean": true
  },
  "fidelity": {
    "ok": true,
    "subsystem": "mem20dreamz",
    "fidelity": 50,
    "summary": "lexical overlap with the brief",
    "divergence": 54.0,
    "novelty": 62.5
  },
  "surprise": {
    "ok": true,
    "subsystem": "mem20corez",
    "perplexity": 57.13324529408706,
    "params": 28337
  },
  "recorded": {}
}
```

### MCP surface

`mcp/tools/kilnz_tools.py` registers four tools on the mem20 MCP server:

- `kilnz_status` — is the kiln importable, and what does it wire to
- `kilnz_ground` — grounded context about an asset family before a build
- `kilnz_gate` — judge a build result before the asset ships
- `kilnz_budget` — check a triangle count against the authored budget table

### Tests

```bash
python3 -m pytest mem20kilnz/tests/test_ecosystem.py -q
# 13 passed
```

The tests assert on the value the *other* subsystem computed — a build recorded
through the gate is read back by the engine's own `recall` and labelled
`agent_generated`; the veto refuses a build on agent output and passes one on
user-stated facts; a known-bad snippet is caught by `identical-branches`; the
perplexity is a finite number from real matrix multiplication.

### Conformance

```bash
python3 scripts/renovation/conformance.py mem20kilnz
```
